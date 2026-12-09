#include "db/DatabaseManager.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QSqlError>
#include <QSqlQuery>
#include <QTextStream>
#include <QThread>
#include <QUuid>

namespace sub2api {

namespace {
// Qt 6 中默认构造的 QString() 为 isNull()==true，绑定到 SQLite 会变成 SQL NULL 而违反 NOT NULL 约束
inline QString nonNull(const QString& s) {
    return s.isNull() ? QStringLiteral("") : s;
}
} // namespace

std::atomic<quint64> DatabaseManager::s_nextInstanceId{1};

DatabaseManager::DatabaseManager()
    : instanceId_(s_nextInstanceId.fetch_add(1)) {}

DatabaseManager::~DatabaseManager() {
    close();
}

QString DatabaseManager::embeddedSchemaSql() {
    return QStringLiteral(R"SQL(
PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;

CREATE TABLE IF NOT EXISTS channel (
    id                  INTEGER PRIMARY KEY AUTOINCREMENT,
    name                TEXT    NOT NULL UNIQUE,
    base_url            TEXT    NOT NULL,
    api_key_cipher      TEXT    NOT NULL,
    api_key_mask        TEXT    NOT NULL,
    models              TEXT    NOT NULL DEFAULT '',
    priority            INTEGER NOT NULL DEFAULT 10,
    rate_limit_rps      REAL    NOT NULL DEFAULT 5.0,
    rate_limit_burst    INTEGER NOT NULL DEFAULT 10,
    enabled             INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0, 1)),
    health_status       TEXT    NOT NULL DEFAULT 'healthy' CHECK (health_status IN ('healthy', 'degraded', 'cooldown')),
    cooldown_until      TEXT    NOT NULL DEFAULT '',
    created_at          TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    updated_at          TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime'))
);

CREATE INDEX IF NOT EXISTS idx_channel_enabled_priority
    ON channel (enabled, priority DESC, id ASC);

CREATE TABLE IF NOT EXISTS model_price (
    id                      INTEGER PRIMARY KEY AUTOINCREMENT,
    channel_id              INTEGER NOT NULL,
    model_name              TEXT    NOT NULL,
    input_price_per_1m      REAL    NOT NULL DEFAULT 0.0 CHECK (input_price_per_1m >= 0.0),
    output_price_per_1m     REAL    NOT NULL DEFAULT 0.0 CHECK (output_price_per_1m >= 0.0),
    currency                TEXT    NOT NULL DEFAULT 'USD',
    updated_at              TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    UNIQUE (channel_id, model_name),
    FOREIGN KEY (channel_id) REFERENCES channel (id) ON DELETE CASCADE ON UPDATE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_model_price_channel_model
    ON model_price (channel_id, model_name);

CREATE TABLE IF NOT EXISTS request_log (
    id                  INTEGER PRIMARY KEY AUTOINCREMENT,
    request_uid         TEXT    NOT NULL UNIQUE,
    created_at          TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    channel_id          INTEGER,
    channel_name        TEXT    NOT NULL DEFAULT '',
    model_name          TEXT    NOT NULL DEFAULT '',
    route_strategy      TEXT    NOT NULL DEFAULT 'round_robin',
    is_stream           INTEGER NOT NULL DEFAULT 0 CHECK (is_stream IN (0, 1)),
    is_degraded         INTEGER NOT NULL DEFAULT 0 CHECK (is_degraded IN (0, 1)),
    status_code         INTEGER NOT NULL DEFAULT 0,
    success             INTEGER NOT NULL DEFAULT 0 CHECK (success IN (0, 1)),
    retry_count         INTEGER NOT NULL DEFAULT 0 CHECK (retry_count >= 0),
    latency_ms          INTEGER NOT NULL DEFAULT 0 CHECK (latency_ms >= 0),
    prompt_tokens       INTEGER NOT NULL DEFAULT 0 CHECK (prompt_tokens >= 0),
    completion_tokens   INTEGER NOT NULL DEFAULT 0 CHECK (completion_tokens >= 0),
    total_tokens        INTEGER NOT NULL DEFAULT 0 CHECK (total_tokens >= 0),
    token_source        TEXT    NOT NULL DEFAULT 'estimated' CHECK (token_source IN ('usage', 'estimated', 'none')),
    cost_usd            REAL    NOT NULL DEFAULT 0.0 CHECK (cost_usd >= 0.0),
    input_summary       TEXT    NOT NULL DEFAULT '',
    output_summary      TEXT    NOT NULL DEFAULT '',
    error_message       TEXT    NOT NULL DEFAULT '',
    FOREIGN KEY (channel_id) REFERENCES channel (id) ON DELETE SET NULL ON UPDATE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_request_log_created_channel
    ON request_log (created_at DESC, channel_id);

CREATE INDEX IF NOT EXISTS idx_request_log_status_created
    ON request_log (success, created_at DESC);

CREATE TABLE IF NOT EXISTS usage_daily (
    id                      INTEGER PRIMARY KEY AUTOINCREMENT,
    stat_date               TEXT    NOT NULL,
    channel_id              INTEGER NOT NULL DEFAULT 0,
    channel_name            TEXT    NOT NULL DEFAULT '',
    model_name              TEXT    NOT NULL DEFAULT '',
    request_count           INTEGER NOT NULL DEFAULT 0 CHECK (request_count >= 0),
    success_count           INTEGER NOT NULL DEFAULT 0 CHECK (success_count >= 0),
    failure_count           INTEGER NOT NULL DEFAULT 0 CHECK (failure_count >= 0),
    prompt_tokens           INTEGER NOT NULL DEFAULT 0 CHECK (prompt_tokens >= 0),
    completion_tokens       INTEGER NOT NULL DEFAULT 0 CHECK (completion_tokens >= 0),
    total_tokens            INTEGER NOT NULL DEFAULT 0 CHECK (total_tokens >= 0),
    total_cost_usd          REAL    NOT NULL DEFAULT 0.0 CHECK (total_cost_usd >= 0.0),
    total_latency_ms        INTEGER NOT NULL DEFAULT 0 CHECK (total_latency_ms >= 0),
    updated_at              TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    UNIQUE (stat_date, channel_id, model_name)
);

CREATE INDEX IF NOT EXISTS idx_usage_daily_date_channel
    ON usage_daily (stat_date, channel_id);

CREATE TABLE IF NOT EXISTS app_setting (
    key         TEXT PRIMARY KEY,
    value       TEXT NOT NULL,
    updated_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime'))
);
)SQL");
}

QSqlDatabase DatabaseManager::threadDb() const {
    const auto tid = reinterpret_cast<quintptr>(QThread::currentThreadId());
    const QString connName = QStringLiteral("sub2api_db_%1_%2").arg(instanceId_).arg(tid);

    if (QSqlDatabase::contains(connName)) {
        QSqlDatabase existing = QSqlDatabase::database(connName);
        if (existing.isOpen()) {
            return existing;
        }
    }

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
    db.setDatabaseName(dbPath_);
    if (db.open()) {
        QSqlQuery pragma(db);
        pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON;"));
        pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL;"));
        pragma.exec(QStringLiteral("PRAGMA synchronous = NORMAL;"));
        pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000;"));
        QMutexLocker regLocker(&connRegistryMutex_);
        openConnectionNames_.insert(connName);
    }
    return db;
}

bool DatabaseManager::executeSqlScript(QSqlDatabase& db, const QString& sqlText, QString& outError) {
    // 过滤整行注释并按分号拆分执行
    QString cleaned;
    const QStringList lines = sqlText.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines) {
        QString line = rawLine;
        const int commentIdx = line.indexOf(QStringLiteral("--"));
        if (commentIdx >= 0) {
            line = line.left(commentIdx);
        }
        if (!line.trimmed().isEmpty()) {
            cleaned.append(line).append(QLatin1Char('\n'));
        }
    }

    const QStringList statements = cleaned.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    QSqlQuery q(db);
    for (const QString& rawStmt : statements) {
        const QString stmt = rawStmt.trimmed();
        if (stmt.isEmpty()) continue;
        if (!q.exec(stmt)) {
            outError = QStringLiteral("执行 SQL 失败: %1 | 语句: %2")
                           .arg(q.lastError().text(), stmt.left(120));
            return false;
        }
    }
    return true;
}

bool DatabaseManager::open(const QString& dbFilePath, const QString& schemaSqlPath, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    close();

    QFileInfo fi(dbFilePath);
    if (!fi.dir().exists()) {
        fi.dir().mkpath(QStringLiteral("."));
    }
    dbPath_ = dbFilePath;

    QSqlDatabase db = threadDb();
    if (!db.isOpen()) {
        outError = QStringLiteral("无法打开 SQLite 数据库 %1: %2").arg(dbPath_, db.lastError().text());
        return false;
    }

    QString schemaSql;
    if (!schemaSqlPath.isEmpty() && QFile::exists(schemaSqlPath)) {
        QFile f(schemaSqlPath);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            schemaSql = QString::fromUtf8(f.readAll());
        }
    }
    if (schemaSql.trimmed().isEmpty()) {
        schemaSql = embeddedSchemaSql();
    }

    if (!executeSqlScript(db, schemaSql, outError)) {
        return false;
    }

    opened_ = true;
    return true;
}

void DatabaseManager::close() {
    QMutexLocker locker(&writeMutex_);
    QSet<QString> names;
    {
        QMutexLocker regLocker(&connRegistryMutex_);
        names = openConnectionNames_;
        openConnectionNames_.clear();
    }
    const auto selfTid = reinterpret_cast<quintptr>(QThread::currentThreadId());
    const QString selfName = QStringLiteral("sub2api_db_%1_%2").arg(instanceId_).arg(selfTid);
    for (const QString& name : names) {
        if (QSqlDatabase::contains(name)) {
            if (name == selfName) {
                QSqlDatabase db = QSqlDatabase::database(name, false);
                if (db.isOpen()) db.close();
            }
            QSqlDatabase::removeDatabase(name);
        }
    }
    opened_ = false;
}

bool DatabaseManager::seedInitialDataIfEmpty(const MasterCipher& cipher, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;
    if (!listChannels(false).isEmpty()) return true;

    QSqlDatabase db = threadDb();
    if (!db.transaction()) {
        outError = db.lastError().text();
        return false;
    }

    auto insertDemoChannel = [&](const QString& name, const QString& url, const QString& plainKey,
                                 const QStringList& models, int priority, double rps, int burst, bool enabled) -> qint64 {
        QString cipherText;
        QString encErr;
        if (!plainKey.isEmpty() && !cipher.encryptSecret(plainKey, cipherText, encErr)) {
            outError = encErr;
            return -1;
        }
        const QString mask = MasterCipher::maskApiKey(plainKey);

        QSqlQuery q(db);
        q.prepare(QStringLiteral(
            "INSERT INTO channel (name, base_url, api_key_cipher, api_key_mask, models, priority, "
            "rate_limit_rps, rate_limit_burst, enabled, health_status) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 'healthy')"));
        q.addBindValue(nonNull(name));
        q.addBindValue(nonNull(url));
        q.addBindValue(nonNull(cipherText));
        q.addBindValue(nonNull(mask));
        q.addBindValue(nonNull(models.join(QLatin1Char(','))));
        q.addBindValue(priority);
        q.addBindValue(rps);
        q.addBindValue(burst);
        q.addBindValue(enabled ? 1 : 0);
        if (!q.exec()) {
            outError = q.lastError().text();
            return -1;
        }
        return q.lastInsertId().toLongLong();
    };

    auto insertPrice = [&](qint64 cid, const QString& model, double inP, double outP) -> bool {
        QSqlQuery q(db);
        q.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO model_price (channel_id, model_name, input_price_per_1m, output_price_per_1m, currency) "
            "VALUES (?, ?, ?, ?, 'USD')"));
        q.addBindValue(cid);
        q.addBindValue(model);
        q.addBindValue(inP);
        q.addBindValue(outP);
        if (!q.exec()) {
            outError = q.lastError().text();
            return false;
        }
        return true;
    };

    // 渠道 1：对接本地已部署的 Docker Sub2API（默认关闭，填入 Key 后启用即可做真实代理）
    const qint64 c1 = insertDemoChannel(
        QStringLiteral("本地 Sub2API 上游"),
        QStringLiteral("http://localhost:8080/v1"),
        QString(),
        {QStringLiteral("gpt-4o-mini"), QStringLiteral("gpt-5.5"), QStringLiteral("claude-3.7-sonnet")},
        30, 8.0, 16, false);
    if (c1 < 0) { db.rollback(); return false; }

    // 渠道 2 & 3：内置模拟通道，支持断网离线完整演示轮询、故障转移、两级限流与记账
    const qint64 c2 = insertDemoChannel(
        QStringLiteral("内置模拟通道-主"),
        QStringLiteral("mock://local?latency=60"),
        QStringLiteral("sk-mock-primary-demo-key-9f2c"),
        {QStringLiteral("gpt-4o-mini"), QStringLiteral("gpt-5.5"), QStringLiteral("mock-gpt-4o")},
        20, 12.0, 24, true);
    if (c2 < 0) { db.rollback(); return false; }

    const qint64 c3 = insertDemoChannel(
        QStringLiteral("内置模拟通道-备"),
        QStringLiteral("mock://local?latency=90"),
        QStringLiteral("sk-mock-backup-demo-key-7a4e"),
        {QStringLiteral("gpt-4o-mini"), QStringLiteral("gpt-5.5"), QStringLiteral("mock-gpt-4o")},
        10, 10.0, 20, true);
    if (c3 < 0) { db.rollback(); return false; }

    bool ok = true;
    ok = ok && insertPrice(c1, QStringLiteral("gpt-4o-mini"), 0.15, 0.60);
    ok = ok && insertPrice(c1, QStringLiteral("gpt-5.5"), 2.50, 10.00);
    ok = ok && insertPrice(c1, QStringLiteral("claude-3.7-sonnet"), 3.00, 15.00);
    ok = ok && insertPrice(c2, QStringLiteral("gpt-4o-mini"), 0.15, 0.60);
    ok = ok && insertPrice(c2, QStringLiteral("gpt-5.5"), 2.50, 10.00);
    ok = ok && insertPrice(c2, QStringLiteral("mock-gpt-4o"), 0.15, 0.60);
    ok = ok && insertPrice(c3, QStringLiteral("gpt-4o-mini"), 0.20, 0.80);
    ok = ok && insertPrice(c3, QStringLiteral("gpt-5.5"), 2.50, 10.00);
    ok = ok && insertPrice(c3, QStringLiteral("mock-gpt-4o"), 0.20, 0.80);
    if (!ok) { db.rollback(); return false; }

    // 插入近 4 天演示日聚合数据，让报表页首次打开即有趋势图与柱状图
    QSqlQuery seedQ(db);
    struct SeedDaily { int dayOffset; qint64 cid; QString cname; QString model; int req; int okCnt; int failCnt; int pTok; int cTok; double cost; int lat; };
    const QVector<SeedDaily> seeds = {
        {-4, c1, QStringLiteral("本地 Sub2API 上游"), QStringLiteral("gpt-4o-mini"), 28, 27, 1, 11200, 16800, 0.01176, 15400},
        {-3, c2, QStringLiteral("内置模拟通道-主"),   QStringLiteral("mock-gpt-4o"), 36, 35, 1, 14400, 21600, 0.01512, 2340},
        {-3, c1, QStringLiteral("本地 Sub2API 上游"), QStringLiteral("gpt-5.5"),     16, 15, 1,  9800, 13400, 0.15850, 19200},
        {-2, c2, QStringLiteral("内置模拟通道-主"),   QStringLiteral("gpt-4o-mini"), 48, 46, 2, 19200, 28800, 0.02016, 3120},
        {-2, c3, QStringLiteral("内置模拟通道-备"),   QStringLiteral("mock-gpt-4o"), 22, 21, 1,  8800, 13200, 0.01232, 2090},
        {-1, c1, QStringLiteral("本地 Sub2API 上游"), QStringLiteral("claude-3.7-sonnet"), 14, 14, 0, 10200, 14600, 0.24960, 17800},
        {-1, c2, QStringLiteral("内置模拟通道-主"),   QStringLiteral("gpt-4o-mini"), 54, 52, 2, 21600, 32400, 0.02268, 3510}
    };
    seedQ.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO usage_daily "
        "(stat_date, channel_id, channel_name, model_name, request_count, success_count, failure_count, "
        "prompt_tokens, completion_tokens, total_tokens, total_cost_usd, total_latency_ms) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    for (const auto& s : seeds) {
        seedQ.addBindValue(QDate::currentDate().addDays(s.dayOffset).toString(Qt::ISODate));
        seedQ.addBindValue(s.cid);
        seedQ.addBindValue(s.cname);
        seedQ.addBindValue(s.model);
        seedQ.addBindValue(s.req);
        seedQ.addBindValue(s.okCnt);
        seedQ.addBindValue(s.failCnt);
        seedQ.addBindValue(s.pTok);
        seedQ.addBindValue(s.cTok);
        seedQ.addBindValue(s.pTok + s.cTok);
        seedQ.addBindValue(s.cost);
        seedQ.addBindValue(s.lat);
        if (!seedQ.exec()) {
            outError = seedQ.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (!db.commit()) {
        outError = db.lastError().text();
        return false;
    }
    return true;
}

QString DatabaseManager::getSetting(const QString& key, const QString& defaultValue) const {
    if (!opened_) return defaultValue;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT value FROM app_setting WHERE key = ?"));
    q.addBindValue(key);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return defaultValue;
}

bool DatabaseManager::setSetting(const QString& key, const QString& value, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO app_setting (key, value, updated_at) "
        "VALUES (?, ?, strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')) "
        "ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at"));
    q.addBindValue(nonNull(key));
    q.addBindValue(nonNull(value));
    if (!q.exec()) {
        outError = q.lastError().text();
        return false;
    }
    return true;
}

GatewayConfig DatabaseManager::loadGatewayConfig() const {
    GatewayConfig cfg;
    const QString raw = getSetting(QStringLiteral("gateway_config"));
    if (raw.isEmpty()) return cfg;

    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isObject()) return cfg;
    const QJsonObject o = doc.object();

    cfg.bindHost = o.value(QStringLiteral("bind_host")).toString(cfg.bindHost);
    cfg.listenPort = static_cast<quint16>(o.value(QStringLiteral("listen_port")).toInt(cfg.listenPort));
    cfg.maxWorkerThreads = o.value(QStringLiteral("max_worker_threads")).toInt(cfg.maxWorkerThreads);
    cfg.routeStrategy = routeStrategyFromString(o.value(QStringLiteral("route_strategy")).toString());
    cfg.specifiedChannelId = o.value(QStringLiteral("specified_channel_id")).toVariant().toLongLong();
    cfg.globalRateLimitRps = o.value(QStringLiteral("global_rps")).toDouble(cfg.globalRateLimitRps);
    cfg.globalRateLimitBurst = o.value(QStringLiteral("global_burst")).toInt(cfg.globalRateLimitBurst);
    cfg.overflowPolicy = o.value(QStringLiteral("overflow_policy")).toString() == QLatin1String("reject")
                             ? OverflowPolicy::Reject : OverflowPolicy::Queue;
    cfg.maxQueueWaitMs = o.value(QStringLiteral("max_queue_wait_ms")).toInt(cfg.maxQueueWaitMs);
    cfg.timeoutMs = o.value(QStringLiteral("timeout_ms")).toInt(cfg.timeoutMs);
    cfg.maxRetries = o.value(QStringLiteral("max_retries")).toInt(cfg.maxRetries);
    cfg.initialBackoffMs = o.value(QStringLiteral("initial_backoff_ms")).toInt(cfg.initialBackoffMs);
    cfg.cooldownSeconds = o.value(QStringLiteral("cooldown_seconds")).toInt(cfg.cooldownSeconds);
    cfg.forceDegradedMock = o.value(QStringLiteral("force_degraded_mock")).toBool(cfg.forceDegradedMock);
    cfg.autoFallbackToMock = o.value(QStringLiteral("auto_fallback_to_mock")).toBool(cfg.autoFallbackToMock);
    cfg.mockLatencyMs = o.value(QStringLiteral("mock_latency_ms")).toInt(cfg.mockLatencyMs);
    cfg.mockFailurePercent = o.value(QStringLiteral("mock_failure_percent")).toInt(cfg.mockFailurePercent);
    return cfg;
}

bool DatabaseManager::saveGatewayConfig(const GatewayConfig& cfg, QString& outError) {
    QJsonObject o;
    o.insert(QStringLiteral("bind_host"), cfg.bindHost);
    o.insert(QStringLiteral("listen_port"), static_cast<int>(cfg.listenPort));
    o.insert(QStringLiteral("max_worker_threads"), cfg.maxWorkerThreads);
    o.insert(QStringLiteral("route_strategy"), routeStrategyToString(cfg.routeStrategy));
    o.insert(QStringLiteral("specified_channel_id"), cfg.specifiedChannelId);
    o.insert(QStringLiteral("global_rps"), cfg.globalRateLimitRps);
    o.insert(QStringLiteral("global_burst"), cfg.globalRateLimitBurst);
    o.insert(QStringLiteral("overflow_policy"),
             cfg.overflowPolicy == OverflowPolicy::Reject ? QStringLiteral("reject") : QStringLiteral("queue"));
    o.insert(QStringLiteral("max_queue_wait_ms"), cfg.maxQueueWaitMs);
    o.insert(QStringLiteral("timeout_ms"), cfg.timeoutMs);
    o.insert(QStringLiteral("max_retries"), cfg.maxRetries);
    o.insert(QStringLiteral("initial_backoff_ms"), cfg.initialBackoffMs);
    o.insert(QStringLiteral("cooldown_seconds"), cfg.cooldownSeconds);
    o.insert(QStringLiteral("force_degraded_mock"), cfg.forceDegradedMock);
    o.insert(QStringLiteral("auto_fallback_to_mock"), cfg.autoFallbackToMock);
    o.insert(QStringLiteral("mock_latency_ms"), cfg.mockLatencyMs);
    o.insert(QStringLiteral("mock_failure_percent"), cfg.mockFailurePercent);
    return setSetting(QStringLiteral("gateway_config"),
                      QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)),
                      outError);
}

static Channel readChannelFromQuery(const QSqlQuery& q) {
    Channel c;
    c.id = q.value(0).toLongLong();
    c.name = q.value(1).toString();
    c.baseUrl = q.value(2).toString();
    c.apiKeyCipher = q.value(3).toString();
    c.apiKeyMask = q.value(4).toString();
    const QString modelsStr = q.value(5).toString();
    for (const QString& m : modelsStr.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString trimmed = m.trimmed();
        if (!trimmed.isEmpty()) c.models.append(trimmed);
    }
    c.priority = q.value(6).toInt();
    c.rateLimitRps = q.value(7).toDouble();
    c.rateLimitBurst = q.value(8).toInt();
    c.enabled = q.value(9).toInt() != 0;
    c.healthStatus = q.value(10).toString();
    c.cooldownUntil = q.value(11).toString();
    c.createdAt = q.value(12).toString();
    c.updatedAt = q.value(13).toString();
    return c;
}

QVector<Channel> DatabaseManager::listChannels(bool onlyEnabled) const {
    QVector<Channel> result;
    if (!opened_) return result;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    QString sql = QStringLiteral(
        "SELECT id, name, base_url, api_key_cipher, api_key_mask, models, priority, "
        "rate_limit_rps, rate_limit_burst, enabled, health_status, cooldown_until, created_at, updated_at "
        "FROM channel ");
    if (onlyEnabled) {
        sql += QStringLiteral("WHERE enabled = 1 ");
    }
    sql += QStringLiteral("ORDER BY priority DESC, id ASC");
    if (q.exec(sql)) {
        while (q.next()) {
            result.append(readChannelFromQuery(q));
        }
    }
    return result;
}

bool DatabaseManager::getChannel(qint64 id, Channel& outChannel) const {
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, name, base_url, api_key_cipher, api_key_mask, models, priority, "
        "rate_limit_rps, rate_limit_burst, enabled, health_status, cooldown_until, created_at, updated_at "
        "FROM channel WHERE id = ?"));
    q.addBindValue(id);
    if (q.exec() && q.next()) {
        outChannel = readChannelFromQuery(q);
        return true;
    }
    return false;
}

bool DatabaseManager::saveChannel(Channel& channel, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);

    if (channel.id <= 0) {
        q.prepare(QStringLiteral(
            "INSERT INTO channel (name, base_url, api_key_cipher, api_key_mask, models, priority, "
            "rate_limit_rps, rate_limit_burst, enabled, health_status) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 'healthy')"));
        q.addBindValue(nonNull(channel.name.trimmed()));
        q.addBindValue(nonNull(channel.baseUrl.trimmed()));
        q.addBindValue(nonNull(channel.apiKeyCipher));
        q.addBindValue(nonNull(channel.apiKeyMask));
        q.addBindValue(nonNull(channel.models.join(QLatin1Char(','))));
        q.addBindValue(channel.priority);
        q.addBindValue(channel.rateLimitRps);
        q.addBindValue(channel.rateLimitBurst);
        q.addBindValue(channel.enabled ? 1 : 0);
        if (!q.exec()) {
            outError = q.lastError().text();
            return false;
        }
        channel.id = q.lastInsertId().toLongLong();
        return true;
    }

    q.prepare(QStringLiteral(
        "UPDATE channel SET name=?, base_url=?, api_key_cipher=?, api_key_mask=?, models=?, "
        "priority=?, rate_limit_rps=?, rate_limit_burst=?, enabled=?, "
        "updated_at=strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime') WHERE id=?"));
    q.addBindValue(nonNull(channel.name.trimmed()));
    q.addBindValue(nonNull(channel.baseUrl.trimmed()));
    q.addBindValue(nonNull(channel.apiKeyCipher));
    q.addBindValue(nonNull(channel.apiKeyMask));
    q.addBindValue(nonNull(channel.models.join(QLatin1Char(','))));
    q.addBindValue(channel.priority);
    q.addBindValue(channel.rateLimitRps);
    q.addBindValue(channel.rateLimitBurst);
    q.addBindValue(channel.enabled ? 1 : 0);
    q.addBindValue(channel.id);
    if (!q.exec()) {
        outError = q.lastError().text();
        return false;
    }
    return true;
}

bool DatabaseManager::deleteChannel(qint64 id, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM channel WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        outError = q.lastError().text();
        return false;
    }
    return true;
}

bool DatabaseManager::updateChannelHealth(qint64 id, const QString& healthStatus, const QString& cooldownUntil) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_ || id <= 0) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE channel SET health_status=?, cooldown_until=?, "
        "updated_at=strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime') WHERE id=?"));
    q.addBindValue(nonNull(healthStatus));
    q.addBindValue(nonNull(cooldownUntil));
    q.addBindValue(id);
    return q.exec();
}

QVector<ModelPrice> DatabaseManager::listModelPrices(qint64 channelIdFilter) const {
    QVector<ModelPrice> out;
    if (!opened_) return out;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    QString sql = QStringLiteral(
        "SELECT mp.id, mp.channel_id, c.name, mp.model_name, mp.input_price_per_1m, "
        "mp.output_price_per_1m, mp.currency, mp.updated_at "
        "FROM model_price mp "
        "INNER JOIN channel c ON mp.channel_id = c.id ");
    if (channelIdFilter > 0) {
        sql += QStringLiteral("WHERE mp.channel_id = ? ");
    }
    sql += QStringLiteral("ORDER BY c.priority DESC, mp.model_name ASC");
    q.prepare(sql);
    if (channelIdFilter > 0) q.addBindValue(channelIdFilter);
    if (q.exec()) {
        while (q.next()) {
            ModelPrice mp;
            mp.id = q.value(0).toLongLong();
            mp.channelId = q.value(1).toLongLong();
            mp.channelName = q.value(2).toString();
            mp.modelName = q.value(3).toString();
            mp.inputPricePer1M = q.value(4).toDouble();
            mp.outputPricePer1M = q.value(5).toDouble();
            mp.currency = q.value(6).toString();
            mp.updatedAt = q.value(7).toString();
            out.append(mp);
        }
    }
    return out;
}

bool DatabaseManager::saveModelPrice(ModelPrice& price, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO model_price (channel_id, model_name, input_price_per_1m, output_price_per_1m, currency, updated_at) "
        "VALUES (?, ?, ?, ?, ?, strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')) "
        "ON CONFLICT(channel_id, model_name) DO UPDATE SET "
        "input_price_per_1m = excluded.input_price_per_1m, "
        "output_price_per_1m = excluded.output_price_per_1m, "
        "currency = excluded.currency, "
        "updated_at = excluded.updated_at"));
    q.addBindValue(price.channelId);
    q.addBindValue(price.modelName.trimmed());
    q.addBindValue(price.inputPricePer1M);
    q.addBindValue(price.outputPricePer1M);
    q.addBindValue(price.currency.isEmpty() ? QStringLiteral("USD") : price.currency);
    if (!q.exec()) {
        outError = q.lastError().text();
        return false;
    }
    if (price.id <= 0) {
        price.id = q.lastInsertId().toLongLong();
    }
    return true;
}

bool DatabaseManager::deleteModelPrice(qint64 id, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM model_price WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        outError = q.lastError().text();
        return false;
    }
    return true;
}

bool DatabaseManager::findModelPrice(qint64 channelId, const QString& modelName, ModelPrice& outPrice) const {
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, channel_id, model_name, input_price_per_1m, output_price_per_1m, currency, updated_at "
        "FROM model_price WHERE channel_id = ? AND model_name = ? LIMIT 1"));
    q.addBindValue(channelId);
    q.addBindValue(modelName);
    if (q.exec() && q.next()) {
        outPrice.id = q.value(0).toLongLong();
        outPrice.channelId = q.value(1).toLongLong();
        outPrice.modelName = q.value(2).toString();
        outPrice.inputPricePer1M = q.value(3).toDouble();
        outPrice.outputPricePer1M = q.value(4).toDouble();
        outPrice.currency = q.value(5).toString();
        outPrice.updatedAt = q.value(6).toString();
        return true;
    }
    return false;
}

bool DatabaseManager::recordRequestAndAggregate(RequestLog& log, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    if (!opened_) return false;

    if (log.requestUid.isEmpty()) {
        log.requestUid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    if (log.createdAt.isEmpty()) {
        log.createdAt = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    const QString statDate = log.createdAt.left(10);

    QSqlDatabase db = threadDb();
    if (!db.transaction()) {
        outError = QStringLiteral("开启事务失败: %1").arg(db.lastError().text());
        return false;
    }

    // 1. 写入请求流水表 (request_log)
    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO request_log "
        "(request_uid, created_at, channel_id, channel_name, model_name, route_strategy, "
        "is_stream, is_degraded, status_code, success, retry_count, latency_ms, "
        "prompt_tokens, completion_tokens, total_tokens, token_source, cost_usd, "
        "input_summary, output_summary, error_message) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    ins.addBindValue(nonNull(log.requestUid));
    ins.addBindValue(nonNull(log.createdAt));
    if (log.channelId > 0) {
        ins.addBindValue(log.channelId);
    } else {
        ins.addBindValue(QVariant(QMetaType(QMetaType::LongLong)));
    }
    ins.addBindValue(nonNull(log.channelName));
    ins.addBindValue(nonNull(log.modelName));
    ins.addBindValue(log.routeStrategy.isEmpty() ? QStringLiteral("round_robin") : log.routeStrategy);
    ins.addBindValue(log.isStream ? 1 : 0);
    ins.addBindValue(log.isDegraded ? 1 : 0);
    ins.addBindValue(log.statusCode);
    ins.addBindValue(log.success ? 1 : 0);
    ins.addBindValue(log.retryCount);
    ins.addBindValue(log.latencyMs);
    ins.addBindValue(log.promptTokens);
    ins.addBindValue(log.completionTokens);
    ins.addBindValue(log.totalTokens);
    ins.addBindValue(log.tokenSource.isEmpty() ? QStringLiteral("estimated") : log.tokenSource);
    ins.addBindValue(log.costUsd);
    ins.addBindValue(nonNull(log.inputSummary));
    ins.addBindValue(nonNull(log.outputSummary));
    ins.addBindValue(nonNull(log.errorMessage));

    if (!ins.exec()) {
        outError = QStringLiteral("写入 request_log 失败: %1").arg(ins.lastError().text());
        db.rollback();
        return false;
    }
    log.id = ins.lastInsertId().toLongLong();

    // 2. 同一事务内原子更新日用量聚合表 (usage_daily)
    QSqlQuery agg(db);
    agg.prepare(QStringLiteral(
        "INSERT INTO usage_daily "
        "(stat_date, channel_id, channel_name, model_name, request_count, success_count, failure_count, "
        "prompt_tokens, completion_tokens, total_tokens, total_cost_usd, total_latency_ms, updated_at) "
        "VALUES (?, ?, ?, ?, 1, ?, ?, ?, ?, ?, ?, ?, strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')) "
        "ON CONFLICT(stat_date, channel_id, model_name) DO UPDATE SET "
        "channel_name      = excluded.channel_name, "
        "request_count     = usage_daily.request_count + 1, "
        "success_count     = usage_daily.success_count + excluded.success_count, "
        "failure_count     = usage_daily.failure_count + excluded.failure_count, "
        "prompt_tokens     = usage_daily.prompt_tokens + excluded.prompt_tokens, "
        "completion_tokens = usage_daily.completion_tokens + excluded.completion_tokens, "
        "total_tokens      = usage_daily.total_tokens + excluded.total_tokens, "
        "total_cost_usd    = usage_daily.total_cost_usd + excluded.total_cost_usd, "
        "total_latency_ms  = usage_daily.total_latency_ms + excluded.total_latency_ms, "
        "updated_at        = excluded.updated_at"));
    agg.addBindValue(statDate);
    agg.addBindValue(log.channelId > 0 ? log.channelId : 0);
    agg.addBindValue(log.channelName.isEmpty() ? QStringLiteral("未分配渠道") : log.channelName);
    agg.addBindValue(log.modelName.isEmpty() ? QStringLiteral("unknown") : log.modelName);
    agg.addBindValue(log.success ? 1 : 0);
    agg.addBindValue(log.success ? 0 : 1);
    agg.addBindValue(log.promptTokens);
    agg.addBindValue(log.completionTokens);
    agg.addBindValue(log.totalTokens);
    agg.addBindValue(log.costUsd);
    agg.addBindValue(log.latencyMs);

    if (!agg.exec()) {
        outError = QStringLiteral("更新 usage_daily 失败: %1").arg(agg.lastError().text());
        db.rollback();
        return false;
    }

    if (!db.commit()) {
        outError = QStringLiteral("提交事务失败: %1").arg(db.lastError().text());
        return false;
    }
    return true;
}

static RequestLog readLogFromQuery(const QSqlQuery& q) {
    RequestLog r;
    r.id = q.value(0).toLongLong();
    r.requestUid = q.value(1).toString();
    r.createdAt = q.value(2).toString();
    r.channelId = q.value(3).isNull() ? 0 : q.value(3).toLongLong();
    r.channelName = q.value(4).toString();
    r.modelName = q.value(5).toString();
    r.routeStrategy = q.value(6).toString();
    r.isStream = q.value(7).toInt() != 0;
    r.isDegraded = q.value(8).toInt() != 0;
    r.statusCode = q.value(9).toInt();
    r.success = q.value(10).toInt() != 0;
    r.retryCount = q.value(11).toInt();
    r.latencyMs = q.value(12).toLongLong();
    r.promptTokens = q.value(13).toInt();
    r.completionTokens = q.value(14).toInt();
    r.totalTokens = q.value(15).toInt();
    r.tokenSource = q.value(16).toString();
    r.costUsd = q.value(17).toDouble();
    r.inputSummary = q.value(18).toString();
    r.outputSummary = q.value(19).toString();
    r.errorMessage = q.value(20).toString();
    return r;
}

QVector<RequestLog> DatabaseManager::listRequestLogs(int limit,
                                                     qint64 channelIdFilter,
                                                     int successFilter,
                                                     const QString& keyword) const {
    QVector<RequestLog> out;
    if (!opened_) return out;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);

    QString sql = QStringLiteral(
        "SELECT id, request_uid, created_at, channel_id, channel_name, model_name, route_strategy, "
        "is_stream, is_degraded, status_code, success, retry_count, latency_ms, "
        "prompt_tokens, completion_tokens, total_tokens, token_source, cost_usd, "
        "input_summary, output_summary, error_message "
        "FROM request_log WHERE 1=1 ");
    if (channelIdFilter > 0) sql += QStringLiteral("AND channel_id = ? ");
    if (successFilter == 0 || successFilter == 1) sql += QStringLiteral("AND success = ? ");
    if (!keyword.trimmed().isEmpty()) {
        sql += QStringLiteral("AND (model_name LIKE ? OR channel_name LIKE ? OR input_summary LIKE ? OR error_message LIKE ?) ");
    }
    sql += QStringLiteral("ORDER BY created_at DESC, id DESC LIMIT ?");

    q.prepare(sql);
    if (channelIdFilter > 0) q.addBindValue(channelIdFilter);
    if (successFilter == 0 || successFilter == 1) q.addBindValue(successFilter);
    if (!keyword.trimmed().isEmpty()) {
        const QString pattern = QLatin1Char('%') + keyword.trimmed() + QLatin1Char('%');
        q.addBindValue(pattern);
        q.addBindValue(pattern);
        q.addBindValue(pattern);
        q.addBindValue(pattern);
    }
    q.addBindValue(limit);

    if (q.exec()) {
        while (q.next()) {
            out.append(readLogFromQuery(q));
        }
    }
    return out;
}

bool DatabaseManager::getRequestLogById(qint64 id, RequestLog& outLog) const {
    if (!opened_) return false;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, request_uid, created_at, channel_id, channel_name, model_name, route_strategy, "
        "is_stream, is_degraded, status_code, success, retry_count, latency_ms, "
        "prompt_tokens, completion_tokens, total_tokens, token_source, cost_usd, "
        "input_summary, output_summary, error_message "
        "FROM request_log WHERE id = ?"));
    q.addBindValue(id);
    if (q.exec() && q.next()) {
        outLog = readLogFromQuery(q);
        return true;
    }
    return false;
}

qint64 DatabaseManager::totalRequestLogCount() const {
    if (!opened_) return 0;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM request_log")) && q.next()) {
        return q.value(0).toLongLong();
    }
    return 0;
}

QVector<UsageDailyRow> DatabaseManager::queryUsageDaily(const QString& fromDate,
                                                        const QString& toDate,
                                                        qint64 channelIdFilter) const {
    QVector<UsageDailyRow> out;
    if (!opened_) return out;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);

    // 多表左外连接：实时同步未删除渠道的当前名称，同时兼容已删除渠道的历史聚合记录
    QString sql = QStringLiteral(
        "SELECT u.stat_date, u.channel_id, COALESCE(c.name, u.channel_name), u.model_name, "
        "u.request_count, u.success_count, u.failure_count, "
        "u.prompt_tokens, u.completion_tokens, u.total_tokens, u.total_cost_usd, u.total_latency_ms "
        "FROM usage_daily u "
        "LEFT JOIN channel c ON u.channel_id = c.id "
        "WHERE u.stat_date >= ? AND u.stat_date <= ? ");
    if (channelIdFilter > 0) {
        sql += QStringLiteral("AND u.channel_id = ? ");
    }
    sql += QStringLiteral("ORDER BY u.stat_date DESC, u.total_cost_usd DESC");

    q.prepare(sql);
    q.addBindValue(fromDate);
    q.addBindValue(toDate);
    if (channelIdFilter > 0) q.addBindValue(channelIdFilter);

    if (q.exec()) {
        while (q.next()) {
            UsageDailyRow row;
            row.statDate = q.value(0).toString();
            row.channelId = q.value(1).toLongLong();
            row.channelName = q.value(2).toString();
            row.modelName = q.value(3).toString();
            row.requestCount = q.value(4).toLongLong();
            row.successCount = q.value(5).toLongLong();
            row.failureCount = q.value(6).toLongLong();
            row.promptTokens = q.value(7).toLongLong();
            row.completionTokens = q.value(8).toLongLong();
            row.totalTokens = q.value(9).toLongLong();
            row.totalCostUsd = q.value(10).toDouble();
            row.totalLatencyMs = q.value(11).toLongLong();
            out.append(row);
        }
    }
    return out;
}

QVector<DailyTrendPoint> DatabaseManager::queryDailyTrends(const QString& fromDate, const QString& toDate) const {
    QVector<DailyTrendPoint> out;
    if (!opened_) return out;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT stat_date, SUM(request_count), SUM(failure_count), SUM(total_tokens), SUM(total_cost_usd) "
        "FROM usage_daily WHERE stat_date >= ? AND stat_date <= ? "
        "GROUP BY stat_date ORDER BY stat_date ASC"));
    q.addBindValue(fromDate);
    q.addBindValue(toDate);
    if (q.exec()) {
        while (q.next()) {
            DailyTrendPoint p;
            p.statDate = q.value(0).toString();
            p.requestCount = q.value(1).toLongLong();
            p.failureCount = q.value(2).toLongLong();
            p.totalTokens = q.value(3).toLongLong();
            p.totalCostUsd = q.value(4).toDouble();
            out.append(p);
        }
    }
    return out;
}

QVector<GroupedUsageStat> DatabaseManager::queryGroupedUsage(const QString& fromDate,
                                                             const QString& toDate,
                                                             bool groupByModel) const {
    QVector<GroupedUsageStat> out;
    if (!opened_) return out;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);

    const QString sql = groupByModel
        ? QStringLiteral(
              "SELECT u.model_name, SUM(u.request_count), SUM(u.failure_count), SUM(u.total_tokens), SUM(u.total_cost_usd) "
              "FROM usage_daily u WHERE u.stat_date >= ? AND u.stat_date <= ? "
              "GROUP BY u.model_name ORDER BY SUM(u.request_count) DESC")
        : QStringLiteral(
              "SELECT COALESCE(c.name, u.channel_name) AS grp, SUM(u.request_count), SUM(u.failure_count), "
              "SUM(u.total_tokens), SUM(u.total_cost_usd) "
              "FROM usage_daily u LEFT JOIN channel c ON u.channel_id = c.id "
              "WHERE u.stat_date >= ? AND u.stat_date <= ? "
              "GROUP BY grp ORDER BY SUM(u.request_count) DESC");

    q.prepare(sql);
    q.addBindValue(fromDate);
    q.addBindValue(toDate);
    if (q.exec()) {
        while (q.next()) {
            GroupedUsageStat s;
            s.groupName = q.value(0).toString();
            s.requestCount = q.value(1).toLongLong();
            s.failureCount = q.value(2).toLongLong();
            s.totalTokens = q.value(3).toLongLong();
            s.totalCostUsd = q.value(4).toDouble();
            out.append(s);
        }
    }
    return out;
}

bool DatabaseManager::purgeOldRequestLogsInBatches(int retainDays, int batchSize, int& outDeletedRows, QString& outError) {
    QMutexLocker locker(&writeMutex_);
    outDeletedRows = 0;
    if (!opened_) return false;
    if (batchSize <= 0) batchSize = 500;

    const QString cutoff = QDateTime::currentDateTime()
                               .addDays(-retainDays)
                               .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QSqlDatabase db = threadDb();

    while (true) {
        if (!db.transaction()) {
            outError = db.lastError().text();
            return false;
        }
        QSqlQuery q(db);
        q.prepare(QStringLiteral(
            "DELETE FROM request_log WHERE id IN ("
            "  SELECT id FROM request_log WHERE created_at < ? ORDER BY id ASC LIMIT ?"
            ")"));
        q.addBindValue(cutoff);
        q.addBindValue(batchSize);
        if (!q.exec()) {
            outError = q.lastError().text();
            db.rollback();
            return false;
        }
        const int affected = q.numRowsAffected();
        if (!db.commit()) {
            outError = db.lastError().text();
            return false;
        }
        if (affected <= 0) break;
        outDeletedRows += affected;
        if (affected < batchSize) break;
    }
    return true;
}

static QString escapeCsvField(const QString& value) {
    QString v = value;
    v.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    if (v.contains(QLatin1Char(',')) || v.contains(QLatin1Char('"')) || v.contains(QLatin1Char('\n'))) {
        return QLatin1Char('"') + v + QLatin1Char('"');
    }
    return v;
}

bool DatabaseManager::exportUsageReportCsv(const QString& csvFilePath,
                                           const QString& fromDate,
                                           const QString& toDate,
                                           qint64 channelIdFilter,
                                           QString& outError) const {
    const QVector<UsageDailyRow> rows = queryUsageDaily(fromDate, toDate, channelIdFilter);
    QFile file(csvFilePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        outError = QStringLiteral("无法写入 CSV 文件: %1").arg(file.errorString());
        return false;
    }

    // 写入 UTF-8 BOM 确保 Windows Excel 直接打开中文不乱码
    file.write("\xEF\xBB\xBF", 3);

    QTextStream ts(&file);
    ts << QStringLiteral("日期,渠道名称,模型名称,调用次数,成功次数,失败次数,失败率(%),输入Token,输出Token,总Token,估算费用(USD),平均耗时(ms)\r\n");
    for (const auto& r : rows) {
        ts << escapeCsvField(r.statDate) << ','
           << escapeCsvField(r.channelName) << ','
           << escapeCsvField(r.modelName) << ','
           << r.requestCount << ','
           << r.successCount << ','
           << r.failureCount << ','
           << QString::number(r.failureRate(), 'f', 2) << ','
           << r.promptTokens << ','
           << r.completionTokens << ','
           << r.totalTokens << ','
           << QString::number(r.totalCostUsd, 'f', 6) << ','
           << QString::number(r.avgLatencyMs(), 'f', 1) << "\r\n";
    }
    file.close();
    return true;
}

} // namespace sub2api
