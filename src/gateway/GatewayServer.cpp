#include "gateway/GatewayServer.h"

#include "core/TokenEstimator.h"
#include "gateway/HttpParser.h"
#include "gateway/MockBackend.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRunnable>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <algorithm>

namespace sub2api {

namespace {

class ClientRequestTask : public QRunnable {
public:
    ClientRequestTask(GatewayServer* server, qintptr descriptor)
        : server_(server), descriptor_(descriptor) {
        setAutoDelete(true);
    }

    void run() override {
        if (server_) {
            server_->processClientDescriptor(descriptor_);
        }
    }

private:
    GatewayServer* server_;
    qintptr descriptor_;
};

QByteArray buildErrorJson(const QString& message, const QString& type = QStringLiteral("gateway_error")) {
    QJsonObject inner;
    inner.insert(QStringLiteral("message"), message);
    inner.insert(QStringLiteral("type"), type);
    QJsonObject root;
    root.insert(QStringLiteral("error"), inner);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QString joinUrlPath(const QString& baseUrl, const QString& reqPath) {
    QString base = baseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);

    QString suffix = reqPath;
    if (!suffix.startsWith(QLatin1Char('/'))) suffix.prepend(QLatin1Char('/'));

    // 避免 baseUrl 以 /v1 结尾同时 reqPath 以 /v1/ 开头时出现 /v1/v1/...
    if (base.endsWith(QStringLiteral("/v1")) && suffix.startsWith(QStringLiteral("/v1/"))) {
        suffix = suffix.mid(3);
    }
    return base + suffix;
}

bool isMockUrl(const QString& url) {
    return url.trimmed().startsWith(QStringLiteral("mock://"), Qt::CaseInsensitive);
}

} // namespace

GatewayServer::GatewayServer(DatabaseManager* db, MasterCipher* cipher, QObject* parent)
    : QTcpServer(parent),
      db_(db),
      cipher_(cipher),
      globalBucket_(std::make_shared<TokenBucket>(20.0, 40.0)) {
    threadPool_.setMaxThreadCount(16);
}

GatewayServer::~GatewayServer() {
    stopGateway();
}

bool GatewayServer::startGateway(const GatewayConfig& config, QString& outError) {
    stopGateway();
    updateConfig(config);
    reloadChannelsFromDb();

    QHostAddress bindAddr(config.bindHost);
    if (bindAddr.isNull()) {
        bindAddr = QHostAddress::LocalHost;
    }

    // 端口占用显式检测
    if (!listen(bindAddr, config.listenPort)) {
        const QString reason = errorString();
        if (serverError() == QAbstractSocket::AddressInUseError) {
            outError = QStringLiteral("端口 %1 已被其他进程占用，请在“限流与路由策略”页更换监听端口后重试。（底层详情：%2）")
                           .arg(config.listenPort)
                           .arg(reason);
        } else {
            outError = QStringLiteral("无法监听 %1:%2：%3")
                           .arg(config.bindHost)
                           .arg(config.listenPort)
                           .arg(reason);
        }
        return false;
    }

    emit gatewayStateChanged(true, serverPort());
    return true;
}

void GatewayServer::stopGateway() {
    if (isListening()) {
        close();
    }
    {
        QMutexLocker locker(&stateMutex_);
        if (globalBucket_) globalBucket_->cancelWaiters();
        for (auto& st : channels_) {
            if (st && st->bucket) st->bucket->cancelWaiters();
        }
    }
    threadPool_.waitForDone(3000);
    emit gatewayStateChanged(false, 0);
}

void GatewayServer::updateConfig(const GatewayConfig& config) {
    {
        QMutexLocker locker(&stateMutex_);
        config_ = config;
        globalBucket_->reconfigure(config.globalRateLimitRps, static_cast<double>(config.globalRateLimitBurst));
    }
    threadPool_.setMaxThreadCount(std::clamp(config.maxWorkerThreads, 2, 64));
    emit runtimeStatsUpdated();
}

GatewayConfig GatewayServer::currentConfig() const {
    QMutexLocker locker(&stateMutex_);
    return config_;
}

void GatewayServer::reloadChannelsFromDb() {
    if (!db_ || !db_->isOpen()) return;
    const QVector<Channel> dbChannels = db_->listChannels(false);

    {
        QMutexLocker locker(&stateMutex_);
        QHash<qint64, std::shared_ptr<ChannelRuntimeState>> nextMap;
        for (const Channel& c : dbChannels) {
            auto existing = channels_.value(c.id);
            if (existing) {
                existing->channel = c;
                existing->bucket->reconfigure(c.rateLimitRps, static_cast<double>(c.rateLimitBurst));
                nextMap.insert(c.id, existing);
            } else {
                auto st = std::make_shared<ChannelRuntimeState>();
                st->channel = c;
                st->bucket = std::make_shared<TokenBucket>(c.rateLimitRps, static_cast<double>(c.rateLimitBurst));
                nextMap.insert(c.id, st);
            }
        }
        channels_ = std::move(nextMap);
    }
    emit runtimeStatsUpdated();
}

bool GatewayServer::isDegradedModeActive() const {
    QMutexLocker locker(&stateMutex_);
    if (config_.forceDegradedMock) return true;

    bool hasRealHttpChannel = false;
    for (const auto& st : channels_) {
        if (st && st->channel.enabled && !isMockUrl(st->channel.baseUrl) && !st->channel.apiKeyCipher.isEmpty()) {
            hasRealHttpChannel = true;
            break;
        }
    }
    return !hasRealHttpChannel;
}

TokenBucketSnapshot GatewayServer::globalBucketSnapshot() const {
    QMutexLocker locker(&stateMutex_);
    return globalBucket_ ? globalBucket_->snapshot() : TokenBucketSnapshot{};
}

QVector<ChannelRuntimeCard> GatewayServer::channelRuntimeCards() const {
    QVector<ChannelRuntimeCard> cards;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    QMutexLocker locker(&stateMutex_);
    QVector<std::shared_ptr<ChannelRuntimeState>> ordered = channels_.values().toVector();
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        if (a->channel.priority != b->channel.priority) {
            return a->channel.priority > b->channel.priority;
        }
        return a->channel.id < b->channel.id;
    });

    for (const auto& st : ordered) {
        ChannelRuntimeCard card;
        card.channelId = st->channel.id;
        card.name = st->channel.name;
        card.baseUrl = st->channel.baseUrl;
        card.keyMask = st->channel.apiKeyMask;
        card.enabled = st->channel.enabled;
        card.bucket = st->bucket ? st->bucket->snapshot() : TokenBucketSnapshot{};
        card.sessionSuccess = st->sessionSuccess;
        card.sessionFailure = st->sessionFailure;
        const qint64 total = st->sessionSuccess + st->sessionFailure;
        card.avgLatencyMs = total > 0 ? (static_cast<double>(st->sessionLatencySumMs) / static_cast<double>(total)) : 0.0;

        if (!st->channel.enabled) {
            card.healthStatus = QStringLiteral("disabled");
        } else if (st->cooldownUntilMs > nowMs) {
            card.healthStatus = QStringLiteral("cooldown");
            card.cooldownRemainingSec = static_cast<int>((st->cooldownUntilMs - nowMs + 999) / 1000);
        } else if (isMockUrl(st->channel.baseUrl)) {
            card.healthStatus = QStringLiteral("degraded");
        } else {
            card.healthStatus = QStringLiteral("healthy");
        }
        cards.append(card);
    }
    return cards;
}

void GatewayServer::incomingConnection(qintptr socketDescriptor) {
    // 将新连接句柄直接交由线程池工作线程接管，主线程零阻塞
    threadPool_.start(new ClientRequestTask(this, socketDescriptor));
}

QVector<Channel> GatewayServer::selectCandidateChannels(const QString& modelName, const GatewayConfig& cfg) {
    QVector<Channel> enabledList;
    QVector<Channel> healthyList;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    {
        QMutexLocker locker(&stateMutex_);
        QVector<std::shared_ptr<ChannelRuntimeState>> states = channels_.values().toVector();
        std::sort(states.begin(), states.end(), [](const auto& a, const auto& b) {
            if (a->channel.priority != b->channel.priority) return a->channel.priority > b->channel.priority;
            return a->channel.id < b->channel.id;
        });

        for (const auto& st : states) {
            if (!st || !st->channel.enabled) continue;
            // 若渠道配置了模型白名单，则优先匹配包含该模型的渠道
            if (!modelName.isEmpty() && !st->channel.models.isEmpty() && !st->channel.models.contains(modelName)) {
                continue;
            }
            enabledList.append(st->channel);
            if (st->cooldownUntilMs <= nowMs) {
                healthyList.append(st->channel);
            }
        }

        // 若按模型名过滤后为空，则回退到所有已启用渠道（便于演示通用代理）
        if (enabledList.isEmpty()) {
            for (const auto& st : states) {
                if (!st || !st->channel.enabled) continue;
                enabledList.append(st->channel);
                if (st->cooldownUntilMs <= nowMs) {
                    healthyList.append(st->channel);
                }
            }
        }
    }

    QVector<Channel> pool = healthyList.isEmpty() ? enabledList : healthyList;
    if (pool.isEmpty()) return pool;

    if (cfg.routeStrategy == RouteStrategy::Specified && cfg.specifiedChannelId > 0) {
        for (const Channel& c : enabledList) {
            if (c.id == cfg.specifiedChannelId) {
                return {c};
            }
        }
        return {pool.first()};
    }

    if (cfg.routeStrategy == RouteStrategy::RoundRobin) {
        const quint64 idx = roundRobinCounter_.fetch_add(1) % static_cast<quint64>(pool.size());
        QVector<Channel> rotated;
        rotated.reserve(pool.size());
        for (int i = 0; i < pool.size(); ++i) {
            rotated.append(pool[(static_cast<int>(idx) + i) % pool.size()]);
        }
        return rotated;
    }

    // Failover：已按 priority DESC, id ASC 排好序
    return pool;
}

std::shared_ptr<TokenBucket> GatewayServer::channelBucket(qint64 channelId) {
    QMutexLocker locker(&stateMutex_);
    auto st = channels_.value(channelId);
    return st ? st->bucket : nullptr;
}

void GatewayServer::markChannelResult(qint64 channelId, bool success, qint64 latencyMs, int cooldownSec) {
    if (channelId <= 0) return;
    QString healthStr = QStringLiteral("healthy");
    QString cooldownStr;

    {
        QMutexLocker locker(&stateMutex_);
        auto st = channels_.value(channelId);
        if (!st) return;
        st->sessionLatencySumMs += std::max<qint64>(0, latencyMs);
        if (success) {
            ++st->sessionSuccess;
            st->cooldownUntilMs = 0;
            healthStr = isMockUrl(st->channel.baseUrl) ? QStringLiteral("degraded") : QStringLiteral("healthy");
        } else {
            ++st->sessionFailure;
            if (cooldownSec > 0) {
                st->cooldownUntilMs = QDateTime::currentMSecsSinceEpoch() + static_cast<qint64>(cooldownSec) * 1000;
                healthStr = QStringLiteral("cooldown");
                cooldownStr = QDateTime::fromMSecsSinceEpoch(st->cooldownUntilMs)
                                  .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
            }
        }
    }

    if (db_) {
        db_->updateChannelHealth(channelId, healthStr, cooldownStr);
    }
    emit runtimeStatsUpdated();
}

void GatewayServer::persistAndNotify(RequestLog& log) {
    if (db_) {
        QString dbErr;
        db_->recordRequestAndAggregate(log, dbErr);
    }
    emit requestLogged(log);
    emit runtimeStatsUpdated();
}

void GatewayServer::processClientDescriptor(qintptr socketDescriptor) {
    QTcpSocket clientSocket;
    if (!clientSocket.setSocketDescriptor(socketDescriptor)) {
        return;
    }

    QElapsedTimer totalTimer;
    totalTimer.start();
    const GatewayConfig cfg = currentConfig();

    HttpRequest req;
    QString parseErr;
    if (!HttpParser::readHttpRequest(clientSocket, std::min(cfg.timeoutMs, 15000), req, parseErr)) {
        const QByteArray resp = HttpParser::buildJsonResponse(400, buildErrorJson(parseErr, QStringLiteral("invalid_request")));
        clientSocket.write(resp);
        clientSocket.waitForBytesWritten(2000);
        clientSocket.disconnectFromHost();
        return;
    }

    // 处理 CORS 预检请求
    if (req.method == QLatin1String("OPTIONS")) {
        QMap<QString, QString> corsHeaders;
        corsHeaders.insert(QStringLiteral("Access-Control-Allow-Methods"), QStringLiteral("GET, POST, OPTIONS"));
        corsHeaders.insert(QStringLiteral("Access-Control-Allow-Headers"), QStringLiteral("Authorization, Content-Type"));
        clientSocket.write(HttpParser::buildJsonResponse(204, {}, corsHeaders));
        clientSocket.waitForBytesWritten(2000);
        clientSocket.disconnectFromHost();
        return;
    }

    // 健康检查接口
    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/health")) {
        QJsonObject h;
        h.insert(QStringLiteral("status"), QStringLiteral("ok"));
        h.insert(QStringLiteral("degraded_mode"), isDegradedModeActive());
        h.insert(QStringLiteral("route_strategy"), routeStrategyToString(cfg.routeStrategy));
        clientSocket.write(HttpParser::buildJsonResponse(200, QJsonDocument(h).toJson(QJsonDocument::Compact)));
        clientSocket.waitForBytesWritten(2000);
        clientSocket.disconnectFromHost();
        return;
    }

    // OpenAI 模型列表接口
    if (req.method == QLatin1String("GET") && req.path == QLatin1String("/v1/models")) {
        QSet<QString> modelSet;
        modelSet.insert(QStringLiteral("mock-gpt-4o"));
        for (const Channel& c : db_->listChannels(true)) {
            for (const QString& m : c.models) modelSet.insert(m);
        }
        QJsonArray arr;
        for (const QString& m : modelSet) {
            QJsonObject mo;
            mo.insert(QStringLiteral("id"), m);
            mo.insert(QStringLiteral("object"), QStringLiteral("model"));
            mo.insert(QStringLiteral("owned_by"), QStringLiteral("sub2api-desktop"));
            arr.append(mo);
        }
        QJsonObject root;
        root.insert(QStringLiteral("object"), QStringLiteral("list"));
        root.insert(QStringLiteral("data"), arr);
        clientSocket.write(HttpParser::buildJsonResponse(200, QJsonDocument(root).toJson(QJsonDocument::Compact)));
        clientSocket.waitForBytesWritten(2000);
        clientSocket.disconnectFromHost();
        return;
    }

    // OpenAI 兼容推理请求转发主流程
    const OpenAiRequestMeta meta = HttpParser::extractOpenAiMeta(req.body);

    RequestLog log;
    log.requestUid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    log.createdAt = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    log.modelName = meta.model.isEmpty() ? QStringLiteral("gpt-4o-mini") : meta.model;
    log.routeStrategy = routeStrategyToString(cfg.routeStrategy);
    log.isStream = meta.isStream;
    log.inputSummary = meta.inputSummary;

    // 1. 第一级限流：全局令牌桶
    const AcquireResult globalAcq = globalBucket_->acquire(cfg.overflowPolicy, cfg.maxQueueWaitMs);
    if (globalAcq == AcquireResult::Rejected) {
        log.channelName = QStringLiteral("全局限流器");
        log.statusCode = 429;
        log.success = false;
        log.tokenSource = QStringLiteral("none");
        log.latencyMs = totalTimer.elapsed();
        log.errorMessage = QStringLiteral("触发全局令牌桶限流（超限策略：%1）")
                               .arg(cfg.overflowPolicy == OverflowPolicy::Reject ? QStringLiteral("直接拒绝") : QStringLiteral("排队超时拒绝"));
        persistAndNotify(log);

        QMap<QString, QString> hdr;
        hdr.insert(QStringLiteral("Retry-After"), QStringLiteral("1"));
        clientSocket.write(HttpParser::buildJsonResponse(429, buildErrorJson(log.errorMessage, QStringLiteral("rate_limit_exceeded")), hdr));
        clientSocket.waitForBytesWritten(2000);
        clientSocket.disconnectFromHost();
        return;
    }

    // 辅助函数：直接执行降级内置 Mock 后端并完成落库
    auto executeDegradedMock = [&](qint64 cid, const QString& cname, int latencyMs, int failPct, const QString& note) -> bool {
        log.channelId = cid;
        log.channelName = cname;
        log.isDegraded = true;

        bool headersSent = false;
        auto sseWriter = [&](const QByteArray& chunk) -> bool {
            if (!headersSent) {
                QMap<QString, QString> h;
                h.insert(QStringLiteral("X-Sub2API-Degraded"), QStringLiteral("true"));
                h.insert(QStringLiteral("X-Sub2API-Channel"), cname);
                clientSocket.write(HttpParser::buildSseResponseHeaders(200, h));
                headersSent = true;
            }
            if (clientSocket.state() != QAbstractSocket::ConnectedState) return false;
            if (clientSocket.write(chunk) < 0) return false;
            clientSocket.flush();
            while (clientSocket.bytesToWrite() > 0) {
                if (!clientSocket.waitForBytesWritten(3000)) return false;
            }
            return clientSocket.state() == QAbstractSocket::ConnectedState;
        };

        std::function<bool(const QByteArray&)> writer;
        if (meta.isStream) writer = sseWriter;
        MockOutcome m = MockBackend::execute(meta, cname, latencyMs, failPct, writer);
        log.statusCode = m.statusCode;
        log.success = (m.statusCode >= 200 && m.statusCode < 300);
        if (!log.success) {
            log.errorMessage = m.errorMessage;
            return false;
        }

        if (!meta.isStream) {
            QMap<QString, QString> h;
            h.insert(QStringLiteral("X-Sub2API-Degraded"), QStringLiteral("true"));
            h.insert(QStringLiteral("X-Sub2API-Channel"), cname);
            clientSocket.write(HttpParser::buildJsonResponse(m.statusCode, m.responseBody, h));
            clientSocket.waitForBytesWritten(3000);
        }

        QString outSummary;
        QString outFull;
        QJsonObject usageRoot;
        HttpParser::extractOutputAndUsage(m.responseBody, meta.isStream, outSummary, outFull, usageRoot);
        const TokenUsageResult tok = TokenEstimator::extractOrEstimate(usageRoot, meta.fullInputText, outFull);
        log.promptTokens = tok.promptTokens;
        log.completionTokens = tok.completionTokens;
        log.totalTokens = tok.totalTokens;
        log.tokenSource = tok.source;
        log.outputSummary = outSummary;
        if (!note.isEmpty()) log.errorMessage = note;

        ModelPrice price;
        if (cid > 0 && db_->findModelPrice(cid, log.modelName, price)) {
            log.costUsd = TokenEstimator::calculateCostUsd(tok.promptTokens, tok.completionTokens,
                                                           price.inputPricePer1M, price.outputPricePer1M);
        } else {
            // 默认参考单价（$0.15 / $0.60 per 1M）
            log.costUsd = TokenEstimator::calculateCostUsd(tok.promptTokens, tok.completionTokens, 0.15, 0.60);
        }
        return true;
    };

    // 2. 选择候选渠道；若强制降级或无可用渠道则走内置模拟后端
    const QVector<Channel> candidates = cfg.forceDegradedMock
                                            ? QVector<Channel>{}
                                            : selectCandidateChannels(log.modelName, cfg);

    if (candidates.isEmpty()) {
        int attempt = 0;
        bool ok = false;
        while (attempt <= cfg.maxRetries) {
            if (attempt > 0) {
                const int backoff = cfg.initialBackoffMs * (1 << (attempt - 1));
                QThread::msleep(static_cast<unsigned long>(std::min(backoff, 4000)));
            }
            ok = executeDegradedMock(0, QStringLiteral("内置模拟后端 (降级模式)"),
                                     cfg.mockLatencyMs, cfg.mockFailurePercent,
                                     cfg.forceDegradedMock ? QStringLiteral("已手动开启降级模拟模式") : QStringLiteral("无可用在线渠道，自动降级至内置模拟后端"));
            if (ok) break;
            ++log.retryCount;
            ++attempt;
        }
        if (!ok) {
            log.tokenSource = QStringLiteral("none");
            clientSocket.write(HttpParser::buildJsonResponse(log.statusCode > 0 ? log.statusCode : 503,
                                                             buildErrorJson(log.errorMessage)));
            clientSocket.waitForBytesWritten(2000);
        }
        log.latencyMs = totalTimer.elapsed();
        persistAndNotify(log);
        clientSocket.disconnectFromHost();
        return;
    }

    // 3. 逐候选渠道执行转发（支持指定/轮询/故障转移 + 单渠道限流 + 指数退避重试）
    bool handled = false;
    bool clientStreamAlreadyStarted = false;
    QString lastError;
    int lastStatusCode = 502;
    bool allRateLimited = true;

    const int maxChannelTries = (cfg.routeStrategy == RouteStrategy::Failover)
                                    ? candidates.size()
                                    : 1;

    for (int cIdx = 0; cIdx < maxChannelTries && !handled; ++cIdx) {
        const Channel& ch = candidates[cIdx];

        // 第二级限流：单渠道令牌桶
        auto chBucket = channelBucket(ch.id);
        if (chBucket) {
            const AcquireResult chAcq = chBucket->acquire(cfg.overflowPolicy, cfg.maxQueueWaitMs);
            if (chAcq == AcquireResult::Rejected) {
                lastStatusCode = 429;
                lastError = QStringLiteral("渠道 [%1] 触发单渠道令牌桶限流").arg(ch.name);
                log.channelId = ch.id;
                log.channelName = ch.name;
                continue;
            }
        }
        allRateLimited = false;

        // 针对当前渠道的指数退避重试循环（4xx 不重试！）
        for (int attempt = 0; attempt <= cfg.maxRetries; ++attempt) {
            if (attempt > 0) {
                ++log.retryCount;
                const int backoff = cfg.initialBackoffMs * (1 << (attempt - 1));
                QThread::msleep(static_cast<unsigned long>(std::min(backoff, 5000)));
            }

            QElapsedTimer attemptTimer;
            attemptTimer.start();

            // 3A. 本地模拟渠道 (mock://...)
            if (isMockUrl(ch.baseUrl)) {
                QUrl mockUrl(ch.baseUrl);
                QUrlQuery query(mockUrl);
                const int lat = query.hasQueryItem(QStringLiteral("latency"))
                                    ? query.queryItemValue(QStringLiteral("latency")).toInt()
                                    : cfg.mockLatencyMs;
                const int failPct = query.hasQueryItem(QStringLiteral("fail_rate"))
                                        ? query.queryItemValue(QStringLiteral("fail_rate")).toInt()
                                        : cfg.mockFailurePercent;

                if (executeDegradedMock(ch.id, ch.name, lat, failPct, QString())) {
                    markChannelResult(ch.id, true, attemptTimer.elapsed(), 0);
                    handled = true;
                    break;
                } else {
                    lastStatusCode = log.statusCode;
                    lastError = log.errorMessage;
                    markChannelResult(ch.id, false, attemptTimer.elapsed(), cfg.cooldownSeconds);
                    continue; // 503 允许重试
                }
            }

            // 3B. 真实 HTTP / HTTPS 上游转发（使用工作线程局部 QNetworkAccessManager 支持连接复用与 SSE 流式转发）
            SecureString decryptedKey;
            if (!ch.apiKeyCipher.isEmpty()) {
                QString decErr;
                if (!cipher_ || !cipher_->decryptSecret(ch.apiKeyCipher, decryptedKey, decErr)) {
                    lastStatusCode = 500;
                    lastError = QStringLiteral("渠道 [%1] 密钥解密失败: %2").arg(ch.name, decErr);
                    log.channelId = ch.id;
                    log.channelName = ch.name;
                    break; // 密钥损坏不重试当前渠道
                }
            }

            const QString targetUrl = joinUrlPath(ch.baseUrl, req.path);
            QNetworkRequest netReq{QUrl(targetUrl)};
            netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
            netReq.setRawHeader("Accept", meta.isStream ? "text/event-stream" : "application/json");
            if (!decryptedKey.empty()) {
                QByteArray authHeader;
                authHeader.reserve(7 + static_cast<int>(decryptedKey.size()));
                authHeader.append("Bearer ");
                authHeader.append(decryptedKey.c_str(), static_cast<int>(decryptedKey.size()));
                netReq.setRawHeader("Authorization", authHeader);
                secureZeroMemory(authHeader.data(), static_cast<std::size_t>(authHeader.size()));
            }
            // 立即擦除明文密钥内存，最小化生命周期
            decryptedKey.clear();

            QNetworkAccessManager nam;
            QNetworkReply* reply = nullptr;
            if (req.method == QLatin1String("POST")) {
                reply = nam.post(netReq, req.body);
            } else {
                reply = nam.get(netReq);
            }

            QEventLoop loop;
            QTimer timeoutTimer;
            timeoutTimer.setSingleShot(true);
            bool timedOut = false;

            QByteArray accumulatedBody;
            bool upstreamSseHeadersSent = false;
            int httpStatus = 0;

            QObject::connect(&timeoutTimer, &QTimer::timeout, &loop, [&]() {
                timedOut = true;
                if (reply) reply->abort();
            });

            QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&]() {
                // 收到数据时重置读取超时，防止长流式生成被误杀
                timeoutTimer.start(cfg.timeoutMs);
                httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QByteArray chunk = reply->readAll();
                if (chunk.isEmpty()) return;
                accumulatedBody.append(chunk);

                // 流式响应且上游已返回 200 时，实时将 SSE 片段透传给客户端
                if (meta.isStream && httpStatus >= 200 && httpStatus < 300) {
                    if (!upstreamSseHeadersSent) {
                        QMap<QString, QString> h;
                        h.insert(QStringLiteral("X-Sub2API-Channel"), ch.name);
                        clientSocket.write(HttpParser::buildSseResponseHeaders(httpStatus, h));
                        upstreamSseHeadersSent = true;
                        clientStreamAlreadyStarted = true;
                    }
                    clientSocket.write(chunk);
                    clientSocket.flush();
                    while (clientSocket.bytesToWrite() > 0) {
                        if (!clientSocket.waitForBytesWritten(3000)) break;
                    }
                }
            });

            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

            timeoutTimer.start(cfg.timeoutMs);
            loop.exec();
            timeoutTimer.stop();

            httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray tail = reply->readAll();
            if (!tail.isEmpty()) {
                accumulatedBody.append(tail);
                if (upstreamSseHeadersSent) {
                    clientSocket.write(tail);
                    clientSocket.flush();
                    clientSocket.waitForBytesWritten(3000);
                }
            }
            const auto netErr = reply->error();
            const QString netErrStr = reply->errorString();
            reply->deleteLater();

            log.channelId = ch.id;
            log.channelName = ch.name;

            if (!timedOut && httpStatus >= 200 && httpStatus < 300) {
                if (!upstreamSseHeadersSent) {
                    QMap<QString, QString> h;
                    h.insert(QStringLiteral("X-Sub2API-Channel"), ch.name);
                    clientSocket.write(HttpParser::buildJsonResponse(httpStatus, accumulatedBody, h));
                    clientSocket.waitForBytesWritten(3000);
                }

                QString outSummary;
                QString outFull;
                QJsonObject usageRoot;
                HttpParser::extractOutputAndUsage(accumulatedBody, meta.isStream, outSummary, outFull, usageRoot);
                const TokenUsageResult tok = TokenEstimator::extractOrEstimate(usageRoot, meta.fullInputText, outFull);

                log.statusCode = httpStatus;
                log.success = true;
                log.isDegraded = false;
                log.promptTokens = tok.promptTokens;
                log.completionTokens = tok.completionTokens;
                log.totalTokens = tok.totalTokens;
                log.tokenSource = tok.source;
                log.outputSummary = outSummary;

                ModelPrice price;
                if (db_->findModelPrice(ch.id, log.modelName, price)) {
                    log.costUsd = TokenEstimator::calculateCostUsd(tok.promptTokens, tok.completionTokens,
                                                                   price.inputPricePer1M, price.outputPricePer1M);
                }
                markChannelResult(ch.id, true, attemptTimer.elapsed(), 0);
                handled = true;
                break;
            }

            // 失败分支处理
            if (timedOut) {
                lastStatusCode = 504;
                lastError = QStringLiteral("上游渠道 [%1] 请求超时（>%2 ms）").arg(ch.name).arg(cfg.timeoutMs);
            } else if (httpStatus > 0) {
                lastStatusCode = httpStatus;
                lastError = QStringLiteral("上游渠道 [%1] 返回 HTTP %2: %3")
                                .arg(ch.name)
                                .arg(httpStatus)
                                .arg(QString::fromUtf8(accumulatedBody.left(200)));
            } else {
                lastStatusCode = 502;
                lastError = QStringLiteral("连接上游渠道 [%1] 失败: %2 (code=%3)")
                                .arg(ch.name, netErrStr)
                                .arg(static_cast<int>(netErr));
            }

            // 规则：4xx 客户端错误（鉴权/参数/配额错）不重试！
            if (lastStatusCode >= 400 && lastStatusCode < 500) {
                markChannelResult(ch.id, false, attemptTimer.elapsed(), 0);
                if (!clientStreamAlreadyStarted) {
                    clientSocket.write(HttpParser::buildJsonResponse(
                        lastStatusCode,
                        accumulatedBody.isEmpty() ? buildErrorJson(lastError) : accumulatedBody));
                    clientSocket.waitForBytesWritten(2000);
                }
                log.statusCode = lastStatusCode;
                log.success = false;
                log.tokenSource = QStringLiteral("none");
                log.errorMessage = lastError;
                handled = true;
                break;
            }

            // 5xx 或网络超时：标记渠道冷却并继续重试/故障转移
            markChannelResult(ch.id, false, attemptTimer.elapsed(), cfg.cooldownSeconds);
            if (clientStreamAlreadyStarted) {
                log.statusCode = lastStatusCode;
                log.success = false;
                log.errorMessage = lastError;
                handled = true;
                break;
            }
        }
    }

    // 若全部渠道都因限流被拒，归还全局令牌（避免重复扣减）
    if (!handled && allRateLimited) {
        globalBucket_->refund(1.0);
    }

    // 4. 所有真实渠道均失败且开启自动降级时（非 429 限流），回退到本地模拟后端
    if (!handled && !allRateLimited && cfg.autoFallbackToMock && !clientStreamAlreadyStarted) {
        const bool mockOk = executeDegradedMock(
            0, QStringLiteral("内置模拟后端 (故障降级)"),
            cfg.mockLatencyMs, 0,
            QStringLiteral("上游均不可用，已自动降级（原错误：%1）").arg(lastError));
        if (mockOk) {
            handled = true;
        }
    }

    if (!handled && !clientStreamAlreadyStarted) {
        log.statusCode = lastStatusCode;
        log.success = false;
        log.tokenSource = QStringLiteral("none");
        log.errorMessage = lastError.isEmpty() ? QStringLiteral("无可用上游渠道处理请求") : lastError;
        clientSocket.write(HttpParser::buildJsonResponse(lastStatusCode, buildErrorJson(log.errorMessage)));
        clientSocket.waitForBytesWritten(2000);
    }

    log.latencyMs = totalTimer.elapsed();
    persistAndNotify(log);
    clientSocket.disconnectFromHost();
}

} // namespace sub2api
