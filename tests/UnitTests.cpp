#include "core/Models.h"
#include "core/SecureCrypto.h"
#include "core/TokenBucket.h"
#include "core/TokenEstimator.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"
#include "gateway/HttpParser.h"
#include "gateway/LoadTester.h"

#include <QDate>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>

using namespace sub2api;

class Sub2ApiUnitTests : public QObject {
    Q_OBJECT

private slots:
    void testCryptoRoundtripTamperAndMask() {
        QCOMPARE(MasterCipher::maskApiKey(QStringLiteral("sk-1234567890abcdef")), QStringLiteral("sk-1****cdef"));
        QCOMPARE(MasterCipher::maskApiKey(QStringLiteral("short")), QStringLiteral("****"));
        QCOMPARE(MasterCipher::maskApiKey(QString()), QStringLiteral("(未配置)"));

        MasterCipher cipher;
        const QString verifier = cipher.initializeWithPassphrase(QStringLiteral("MasterPass#2026"));
        QVERIFY(cipher.isUnlocked());

        QString enc;
        QString err;
        QVERIFY(cipher.encryptSecret(QStringLiteral("sk-live-secret-99887766"), enc, err));
        QVERIFY(enc.startsWith(QStringLiteral("v1:")));
        QVERIFY(!enc.contains(QStringLiteral("sk-live-secret")));

        // 使用正确主口令重新解锁并解密
        MasterCipher cipher2;
        QVERIFY(!cipher2.unlockWithPassphrase(QStringLiteral("wrongpass"), verifier));
        QVERIFY(cipher2.unlockWithPassphrase(QStringLiteral("MasterPass#2026"), verifier));

        SecureString plain;
        QVERIFY(cipher2.decryptSecret(enc, plain, err));
        QCOMPARE(QString::fromUtf8(plain.c_str()), QStringLiteral("sk-live-secret-99887766"));

        // 篡改密文应触发 HMAC 完整性校验失败
        QString tampered = enc;
        tampered[tampered.size() - 1] = (tampered.back() == QLatin1Char('a')) ? QLatin1Char('b') : QLatin1Char('a');
        SecureString tamperedOut;
        QVERIFY(!cipher2.decryptSecret(tampered, tamperedOut, err));
        QVERIFY(tamperedOut.empty());

        // 锁定后应清零密钥并拒绝加解密
        cipher2.lock();
        QVERIFY(!cipher2.isUnlocked());
        QVERIFY(!cipher2.decryptSecret(enc, tamperedOut, err));
    }

    void testLazyTokenBucketRejectAndQueue() {
        TokenBucket bucket(10.0, 2.0); // 10 rps, 容量 2
        QCOMPARE(bucket.acquire(OverflowPolicy::Reject, 0), AcquireResult::AllowedImmediately);
        QCOMPARE(bucket.acquire(OverflowPolicy::Reject, 0), AcquireResult::AllowedImmediately);
        // 第 3 次超限立即拒绝
        QCOMPARE(bucket.acquire(OverflowPolicy::Reject, 0), AcquireResult::Rejected);

        // 排队模式等待 ~100ms 惰性补充后放行
        QCOMPARE(bucket.acquire(OverflowPolicy::Queue, 500), AcquireResult::AllowedAfterWait);
        const TokenBucketSnapshot snap = bucket.snapshot();
        QCOMPARE(snap.totalAllowed, 3);
        QCOMPARE(snap.totalQueued, 1);
        QCOMPARE(snap.totalRejected, 1);
    }

    void testHttpParserContentLengthAndChunked() {
        const QByteArray rawNormal =
            "POST /v1/chat/completions HTTP/1.1\r\n"
            "Host: 127.0.0.1:18080\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: 47\r\n\r\n"
            "{\"model\":\"gpt-4o-mini\",\"messages\":[{\"role\":\"user\"}]}";
        HttpRequest req;
        QString err;
        // Content-Length=47 比 body 少一点时只读前 47 字节
        QCOMPARE(HttpParser::tryParseRequest(rawNormal, req, err), 1);
        QCOMPARE(req.method, QStringLiteral("POST"));
        QCOMPARE(req.path, QStringLiteral("/v1/chat/completions"));

        const QByteArray rawChunked =
            "POST /v1/chat/completions HTTP/1.1\r\n"
            "Host: localhost\r\n"
            "Transfer-Encoding: chunked\r\n\r\n"
            "13\r\n{\"model\":\"gpt-5.5\",\r\n"
            "E\r\n\"stream\":true}\r\n"
            "0\r\n\r\n";
        HttpRequest chunkedReq;
        QCOMPARE(HttpParser::tryParseRequest(rawChunked, chunkedReq, err), 1);
        const OpenAiRequestMeta meta = HttpParser::extractOpenAiMeta(chunkedReq.body);
        QVERIFY(meta.validJson);
        QCOMPARE(meta.model, QStringLiteral("gpt-5.5"));
        QVERIFY(meta.isStream);
    }

    void testTokenEstimatorUsageVsFallback() {
        QJsonObject withUsage;
        QJsonObject u;
        u.insert(QStringLiteral("prompt_tokens"), 120);
        u.insert(QStringLiteral("completion_tokens"), 80);
        u.insert(QStringLiteral("total_tokens"), 200);
        withUsage.insert(QStringLiteral("usage"), u);

        const TokenUsageResult r1 = TokenEstimator::extractOrEstimate(withUsage, QStringLiteral("hi"), QStringLiteral("hello"));
        QCOMPARE(r1.source, QStringLiteral("usage"));
        QCOMPARE(r1.totalTokens, 200);

        const TokenUsageResult r2 = TokenEstimator::extractOrEstimate(QJsonObject{}, QStringLiteral("你好世界测试输入"), QStringLiteral("hello world response"));
        QCOMPARE(r2.source, QStringLiteral("estimated"));
        QVERIFY(r2.promptTokens > 0);
        QVERIFY(r2.completionTokens > 0);
        QCOMPARE(r2.totalTokens, r2.promptTokens + r2.completionTokens);
    }

    void testDatabaseSchemaTransactionsPurgeAndCsv() {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());

        DatabaseManager db;
        QString err;
        const QString dbPath = tmpDir.filePath(QStringLiteral("test.db"));
        QVERIFY2(db.open(dbPath, QString(), err), qPrintable(err));

        MasterCipher cipher;
        cipher.initializeWithPassphrase(QStringLiteral("UnitTestPass"));

        Channel ch;
        ch.name = QStringLiteral("测试渠道A");
        ch.baseUrl = QStringLiteral("mock://local");
        QVERIFY(cipher.encryptSecret(QStringLiteral("sk-test-abcdef123456"), ch.apiKeyCipher, err));
        ch.apiKeyMask = MasterCipher::maskApiKey(QStringLiteral("sk-test-abcdef123456"));
        ch.models = {QStringLiteral("gpt-4o-mini")};
        QVERIFY2(db.saveChannel(ch, err), qPrintable(err));
        QVERIFY(ch.id > 0);

        ModelPrice mp;
        mp.channelId = ch.id;
        mp.modelName = QStringLiteral("gpt-4o-mini");
        mp.inputPricePer1M = 0.15;
        mp.outputPricePer1M = 0.60;
        QVERIFY2(db.saveModelPrice(mp, err), qPrintable(err));

        // 事务写入日志 + 原子更新日聚合
        RequestLog oldLog;
        oldLog.createdAt = QDateTime::currentDateTime().addDays(-10).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        oldLog.channelId = ch.id;
        oldLog.channelName = ch.name;
        oldLog.modelName = QStringLiteral("gpt-4o-mini");
        oldLog.statusCode = 200;
        oldLog.success = true;
        oldLog.promptTokens = 100;
        oldLog.completionTokens = 200;
        oldLog.totalTokens = 300;
        oldLog.costUsd = 0.000135;
        QVERIFY2(db.recordRequestAndAggregate(oldLog, err), qPrintable(err));

        // 导出 CSV 验证 UTF-8 BOM
        const QString csvPath = tmpDir.filePath(QStringLiteral("report.csv"));
        const QString fromDate = QDate::currentDate().addDays(-15).toString(Qt::ISODate);
        const QString toDate = QDate::currentDate().toString(Qt::ISODate);
        QVERIFY2(db.exportUsageReportCsv(csvPath, fromDate, toDate, 0, err), qPrintable(err));
        QFile csvFile(csvPath);
        QVERIFY(csvFile.open(QIODevice::ReadOnly));
        const QByteArray csvBytes = csvFile.readAll();
        QVERIFY(csvBytes.startsWith("\xEF\xBB\xBF"));
        QVERIFY(csvBytes.contains("gpt-4o-mini"));

        // 分批清理 7 天前原始日志，并确认 usage_daily 长期聚合仍保留
        int deleted = 0;
        QVERIFY2(db.purgeOldRequestLogsInBatches(7, 100, deleted, err), qPrintable(err));
        QCOMPARE(deleted, 1);
        QCOMPARE(db.totalRequestLogCount(), 0);
        const QVector<UsageDailyRow> dailyRows = db.queryUsageDaily(fromDate, toDate, 0);
        QCOMPARE(dailyRows.size(), 1);
        QCOMPARE(dailyRows[0].requestCount, 1);

        // 删除渠道验证 model_price 外键级联删除
        QVERIFY2(db.deleteChannel(ch.id, err), qPrintable(err));
        QCOMPARE(db.listModelPrices(0).size(), 0);
    }

    void testGatewayEndToEndMockStreamRateLimitFailoverAnd50Concurrency() {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());

        DatabaseManager db;
        QString err;
        QVERIFY2(db.open(tmpDir.filePath(QStringLiteral("gw.db")), QString(), err), qPrintable(err));

        MasterCipher cipher;
        cipher.initializeWithPassphrase(QStringLiteral("GatewayTestPass"));

        // 渠道1：100% 故障模拟渠道（高优先级），用于验证故障转移到渠道2
        Channel badCh;
        badCh.name = QStringLiteral("故障渠道");
        badCh.baseUrl = QStringLiteral("mock://local?latency=5&fail_rate=100");
        badCh.apiKeyMask = QStringLiteral("sk-f****0001");
        badCh.models = {QStringLiteral("gpt-4o-mini")};
        badCh.priority = 30;
        badCh.rateLimitRps = 100.0;
        badCh.rateLimitBurst = 100;
        badCh.enabled = true;
        QVERIFY(db.saveChannel(badCh, err));

        // 渠道2：健康模拟渠道（次优先级），接管故障转移流量
        Channel okCh;
        okCh.name = QStringLiteral("健康备渠");
        okCh.baseUrl = QStringLiteral("mock://local?latency=10&fail_rate=0");
        okCh.apiKeyMask = QStringLiteral("sk-o****0002");
        okCh.models = {QStringLiteral("gpt-4o-mini")};
        okCh.priority = 10;
        okCh.rateLimitRps = 200.0;
        okCh.rateLimitBurst = 200;
        okCh.enabled = true;
        QVERIFY(db.saveChannel(okCh, err));

        GatewayServer server(&db, &cipher);
        GatewayConfig cfg;
        cfg.bindHost = QStringLiteral("127.0.0.1");
        cfg.listenPort = 0; // 让操作系统分配空闲随机端口避免测试冲突
        cfg.routeStrategy = RouteStrategy::Failover;
        cfg.maxRetries = 1;
        cfg.initialBackoffMs = 20;
        cfg.globalRateLimitRps = 200.0;
        cfg.globalRateLimitBurst = 200;
        cfg.maxWorkerThreads = 16;
        QVERIFY2(server.startGateway(cfg, err), qPrintable(err));
        const quint16 port = server.serverPort();
        QVERIFY(port > 0);

        // 1. 测试非流式故障转移（badCh 503 重试失败后自动切到 okCh 返回 200）
        QNetworkAccessManager nam;
        auto postChat = [&](bool stream) -> QPair<int, QByteArray> {
            QJsonObject msg{{QStringLiteral("role"), QStringLiteral("user")},
                            {QStringLiteral("content"), QStringLiteral("测试故障转移与流式转发")}};
            QJsonObject body{{QStringLiteral("model"), QStringLiteral("gpt-4o-mini")},
                             {QStringLiteral("stream"), stream},
                             {QStringLiteral("messages"), QJsonArray{msg}}};
            QNetworkRequest req{QUrl(QStringLiteral("http://127.0.0.1:%1/v1/chat/completions").arg(port))};
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
            QNetworkReply* reply = nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
            QEventLoop loop;
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray data = reply->readAll();
            reply->deleteLater();
            return {status, data};
        };

        auto [s1, d1] = postChat(false);
        QCOMPARE(s1, 200);
        QVERIFY(d1.contains("chat.completion"));

        // 2. 测试 SSE 流式转发（验证完整流式内容未被首块截断且含 [DONE]）
        auto [s2, d2] = postChat(true);
        QCOMPARE(s2, 200);
        QVERIFY(d2.contains("data: [DONE]"));
        QVERIFY(d2.contains("Token"));

        // 3. 测试 50 并发压测
        LoadTester tester;
        BenchmarkResult benchRes;
        QEventLoop benchLoop;
        QObject::connect(&tester, &LoadTester::benchmarkFinished, &benchLoop, [&](const BenchmarkResult& r) {
            benchRes = r;
            benchLoop.quit();
        });
        tester.startBenchmark(QStringLiteral("127.0.0.1"), port, QStringLiteral("gpt-4o-mini"), 50, 50, false);
        benchLoop.exec();

        QCOMPARE(benchRes.totalRequests, 50);
        QCOMPARE(benchRes.successCount, 50);
        QVERIFY(benchRes.qps > 0.0);

        // 4. 测试限流拒绝 (429)
        cfg.globalRateLimitRps = 0.5;
        cfg.globalRateLimitBurst = 1;
        cfg.overflowPolicy = OverflowPolicy::Reject;
        server.updateConfig(cfg);
        auto [rOk, _1] = postChat(false);
        auto [r429, _2] = postChat(false);
        QCOMPARE(rOk, 200);
        QCOMPARE(r429, 429);

        // 确认所有调用（含 429）均已落库
        QVERIFY(db.totalRequestLogCount() >= 54);
        server.stopGateway();
    }
};

QTEST_MAIN(Sub2ApiUnitTests)
#include "UnitTests.moc"
