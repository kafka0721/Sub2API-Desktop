#pragma once

#include "core/Models.h"
#include "core/SecureCrypto.h"
#include "core/TokenBucket.h"
#include "db/DatabaseManager.h"

#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QTcpServer>
#include <QThreadPool>
#include <atomic>
#include <memory>

namespace sub2api {

// 多线程本地 OpenAI 兼容 API 网关服务
// OS 机制覆盖：QTcpServer 套接字监听 + QThreadPool 并发处理 + 两级惰性令牌桶 + 内存密钥擦除 + 端口占用检测
class GatewayServer : public QTcpServer {
    Q_OBJECT
public:
    GatewayServer(DatabaseManager* db, MasterCipher* cipher, QObject* parent = nullptr);
    ~GatewayServer() override;

    // 启动监听（含端口占用检测与明确错误提示）
    bool startGateway(const GatewayConfig& config, QString& outError);
    void stopGateway();
    bool isRunning() const { return isListening(); }

    // 热更新网关策略与渠道缓存/令牌桶
    void updateConfig(const GatewayConfig& config);
    GatewayConfig currentConfig() const;
    void reloadChannelsFromDb();

    // 查询当前是否处于降级模拟模式（强制降级或无启用的真实 HTTP 渠道）
    bool isDegradedModeActive() const;

    // 实时运行态快照（供主界面右侧渠道状态卡片和全局状态条刷新）
    TokenBucketSnapshot globalBucketSnapshot() const;
    QVector<ChannelRuntimeCard> channelRuntimeCards() const;

    // 供工作线程调用的内部请求处理入口
    void processClientDescriptor(qintptr socketDescriptor);

signals:
    void requestLogged(const sub2api::RequestLog& log);
    void gatewayStateChanged(bool running, quint16 port);
    void runtimeStatsUpdated();

protected:
    void incomingConnection(qintptr socketDescriptor) override;

private:
    struct ChannelRuntimeState {
        Channel channel;
        std::shared_ptr<TokenBucket> bucket;
        qint64 cooldownUntilMs = 0;
        qint64 sessionSuccess = 0;
        qint64 sessionFailure = 0;
        qint64 sessionLatencySumMs = 0;
    };

    QVector<Channel> selectCandidateChannels(const QString& modelName, const GatewayConfig& cfg);
    std::shared_ptr<TokenBucket> channelBucket(qint64 channelId);
    void markChannelResult(qint64 channelId, bool success, qint64 latencyMs, int cooldownSec);
    void persistAndNotify(RequestLog& log);

    DatabaseManager* db_ = nullptr;
    MasterCipher* cipher_ = nullptr;
    QThreadPool threadPool_;

    mutable QMutex stateMutex_;
    GatewayConfig config_;
    std::shared_ptr<TokenBucket> globalBucket_;
    QHash<qint64, std::shared_ptr<ChannelRuntimeState>> channels_;
    std::atomic<quint64> roundRobinCounter_{0};
};

} // namespace sub2api
