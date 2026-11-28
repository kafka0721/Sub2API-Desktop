#pragma once

#include <QDate>
#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>
#include <cstdint>

namespace sub2api {

enum class RouteStrategy {
    Specified = 0,   // 指定渠道
    RoundRobin = 1,  // 轮询
    Failover = 2     // 故障转移（按优先级依次尝试）
};

enum class OverflowPolicy {
    Reject = 0,  // 超限直接拒绝（返回 HTTP 429）
    Queue = 1    // 超限排队等待（超时后返回 HTTP 429）
};

inline QString routeStrategyToString(RouteStrategy s) {
    switch (s) {
        case RouteStrategy::Specified:  return QStringLiteral("specified");
        case RouteStrategy::RoundRobin: return QStringLiteral("round_robin");
        case RouteStrategy::Failover:   return QStringLiteral("failover");
    }
    return QStringLiteral("round_robin");
}

inline RouteStrategy routeStrategyFromString(const QString& s) {
    if (s == QLatin1String("specified")) return RouteStrategy::Specified;
    if (s == QLatin1String("failover"))  return RouteStrategy::Failover;
    return RouteStrategy::RoundRobin;
}

inline QString routeStrategyDisplayName(RouteStrategy s) {
    switch (s) {
        case RouteStrategy::Specified:  return QStringLiteral("指定渠道");
        case RouteStrategy::RoundRobin: return QStringLiteral("轮询调度");
        case RouteStrategy::Failover:   return QStringLiteral("故障转移");
    }
    return QStringLiteral("轮询调度");
}

struct Channel {
    qint64 id = 0;
    QString name;
    QString baseUrl;
    QString apiKeyCipher;   // 加密密文，绝不明文存库
    QString apiKeyMask;     // 前四后四掩码，用于界面与日志展示
    QStringList models;
    int priority = 10;
    double rateLimitRps = 5.0;
    int rateLimitBurst = 10;
    bool enabled = true;
    QString healthStatus = QStringLiteral("healthy"); // healthy / degraded / cooldown
    QString cooldownUntil;
    QString createdAt;
    QString updatedAt;
};

struct ModelPrice {
    qint64 id = 0;
    qint64 channelId = 0;
    QString channelName;
    QString modelName;
    double inputPricePer1M = 0.0;
    double outputPricePer1M = 0.0;
    QString currency = QStringLiteral("USD");
    QString updatedAt;
};

struct RequestLog {
    qint64 id = 0;
    QString requestUid;
    QString createdAt;
    qint64 channelId = 0;
    QString channelName;
    QString modelName;
    QString routeStrategy;
    bool isStream = false;
    bool isDegraded = false;
    int statusCode = 0;
    bool success = false;
    int retryCount = 0;
    qint64 latencyMs = 0;
    int promptTokens = 0;
    int completionTokens = 0;
    int totalTokens = 0;
    QString tokenSource = QStringLiteral("estimated"); // usage / estimated / none
    double costUsd = 0.0;
    QString inputSummary;
    QString outputSummary;
    QString errorMessage;
};

struct UsageDailyRow {
    QString statDate;
    qint64 channelId = 0;
    QString channelName;
    QString modelName;
    qint64 requestCount = 0;
    qint64 successCount = 0;
    qint64 failureCount = 0;
    qint64 promptTokens = 0;
    qint64 completionTokens = 0;
    qint64 totalTokens = 0;
    double totalCostUsd = 0.0;
    qint64 totalLatencyMs = 0;

    double failureRate() const {
        return requestCount > 0 ? (static_cast<double>(failureCount) * 100.0 / static_cast<double>(requestCount)) : 0.0;
    }
    double avgLatencyMs() const {
        return requestCount > 0 ? (static_cast<double>(totalLatencyMs) / static_cast<double>(requestCount)) : 0.0;
    }
};

struct DailyTrendPoint {
    QString statDate;
    qint64 requestCount = 0;
    qint64 failureCount = 0;
    qint64 totalTokens = 0;
    double totalCostUsd = 0.0;
};

struct GroupedUsageStat {
    QString groupName; // 渠道名或模型名
    qint64 requestCount = 0;
    qint64 failureCount = 0;
    qint64 totalTokens = 0;
    double totalCostUsd = 0.0;
};

struct GatewayConfig {
    QString bindHost = QStringLiteral("127.0.0.1");
    quint16 listenPort = 18080;
    int maxWorkerThreads = 16;

    // 路由策略
    RouteStrategy routeStrategy = RouteStrategy::Failover;
    qint64 specifiedChannelId = 0;

    // 全局令牌桶
    double globalRateLimitRps = 20.0;
    int globalRateLimitBurst = 40;
    OverflowPolicy overflowPolicy = OverflowPolicy::Queue;
    int maxQueueWaitMs = 3000;

    // 超时与指数退避重试
    int timeoutMs = 30000;
    int maxRetries = 2;
    int initialBackoffMs = 300;
    int cooldownSeconds = 15;

    // 降级模拟后端配置
    bool forceDegradedMock = false;
    bool autoFallbackToMock = true;
    int mockLatencyMs = 80;
    int mockFailurePercent = 0; // 0-100，用于现场离线演示重试与故障转移
};

struct TokenBucketSnapshot {
    double availableTokens = 0.0;
    double capacity = 0.0;
    double refillRatePerSec = 0.0;
    qint64 totalAllowed = 0;
    qint64 totalQueued = 0;
    qint64 totalRejected = 0;
};

struct ChannelRuntimeCard {
    qint64 channelId = 0;
    QString name;
    QString baseUrl;
    QString keyMask;
    bool enabled = true;
    QString healthStatus = QStringLiteral("healthy");
    int cooldownRemainingSec = 0;
    TokenBucketSnapshot bucket;
    qint64 sessionSuccess = 0;
    qint64 sessionFailure = 0;
    double avgLatencyMs = 0.0;
};

struct BenchmarkResult {
    int concurrency = 0;
    int totalRequests = 0;
    int successCount = 0;
    int rateLimitedCount = 0;
    int errorCount = 0;
    qint64 elapsedMs = 0;
    double qps = 0.0;
    double avgLatencyMs = 0.0;
    qint64 p50LatencyMs = 0;
    qint64 p95LatencyMs = 0;
    qint64 p99LatencyMs = 0;
    qint64 maxLatencyMs = 0;
};

} // namespace sub2api

Q_DECLARE_METATYPE(sub2api::RequestLog)
Q_DECLARE_METATYPE(sub2api::ChannelRuntimeCard)
Q_DECLARE_METATYPE(sub2api::BenchmarkResult)
