#pragma once

#include "core/Models.h"
#include "core/SecureCrypto.h"

#include <QMutex>
#include <QRecursiveMutex>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QVector>
#include <atomic>

namespace sub2api {

class DatabaseManager {
public:
    DatabaseManager();
    ~DatabaseManager();

    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    // 打开 SQLite 数据库并执行建表脚本（支持传入外部 schema.sql 路径）
    bool open(const QString& dbFilePath, const QString& schemaSqlPath, QString& outError);
    void close();
    bool isOpen() const { return opened_; }
    QString databasePath() const { return dbPath_; }

    // 首次启动写入演示渠道、单价与少量历史日聚合数据
    bool seedInitialDataIfEmpty(const MasterCipher& cipher, QString& outError);

    // 系统配置键值对 (app_setting)
    QString getSetting(const QString& key, const QString& defaultValue = QString()) const;
    bool setSetting(const QString& key, const QString& value, QString& outError);

    GatewayConfig loadGatewayConfig() const;
    bool saveGatewayConfig(const GatewayConfig& cfg, QString& outError);

    // 渠道 CRUD (channel)
    QVector<Channel> listChannels(bool onlyEnabled = false) const;
    bool getChannel(qint64 id, Channel& outChannel) const;
    bool saveChannel(Channel& channel, QString& outError);
    bool deleteChannel(qint64 id, QString& outError);
    bool updateChannelHealth(qint64 id, const QString& healthStatus, const QString& cooldownUntil);

    // 模型单价 CRUD (model_price, 与 channel 外键关联)
    QVector<ModelPrice> listModelPrices(qint64 channelIdFilter = 0) const;
    bool saveModelPrice(ModelPrice& price, QString& outError);
    bool deleteModelPrice(qint64 id, QString& outError);
    bool findModelPrice(qint64 channelId, const QString& modelName, ModelPrice& outPrice) const;

    // 显式事务：同时写入请求流水 (request_log) 与更新日用量聚合表 (usage_daily)
    bool recordRequestAndAggregate(RequestLog& log, QString& outError);

    // 请求流水查询（支持多条件过滤，利用 (created_at, channel_id) 复合索引）
    QVector<RequestLog> listRequestLogs(int limit = 200,
                                        qint64 channelIdFilter = 0,
                                        int successFilter = -1, // -1 全部, 1 成功, 0 失败
                                        const QString& keyword = QString()) const;
    bool getRequestLogById(qint64 id, RequestLog& outLog) const;
    qint64 totalRequestLogCount() const;

    // 报表多表关联与分组聚合查询
    QVector<UsageDailyRow> queryUsageDaily(const QString& fromDate,
                                           const QString& toDate,
                                           qint64 channelIdFilter = 0) const;
    QVector<DailyTrendPoint> queryDailyTrends(const QString& fromDate, const QString& toDate) const;
    QVector<GroupedUsageStat> queryGroupedUsage(const QString& fromDate,
                                                const QString& toDate,
                                                bool groupByModel) const;

    // 原始日志分批清理（每批包裹独立显式事务，长期保留 usage_daily 聚合表）
    bool purgeOldRequestLogsInBatches(int retainDays, int batchSize, int& outDeletedRows, QString& outError);

    // 导出 UTF-8 BOM CSV 报表（兼容 Excel 中文无乱码）
    bool exportUsageReportCsv(const QString& csvFilePath,
                              const QString& fromDate,
                              const QString& toDate,
                              qint64 channelIdFilter,
                              QString& outError) const;

private:
    QSqlDatabase threadDb() const;
    bool executeSqlScript(QSqlDatabase& db, const QString& sqlText, QString& outError);
    static QString embeddedSchemaSql();

    QString dbPath_;
    bool opened_ = false;
    quint64 instanceId_ = 0;

    mutable QRecursiveMutex writeMutex_;
    mutable QMutex connRegistryMutex_;
    mutable QSet<QString> openConnectionNames_;

    static std::atomic<quint64> s_nextInstanceId;
};

} // namespace sub2api
