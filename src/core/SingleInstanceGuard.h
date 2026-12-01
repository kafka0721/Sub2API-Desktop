#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>

namespace sub2api {

// 基于本地命名管道 / Unix Socket 的进程单实例检测与激活守护
class SingleInstanceGuard : public QObject {
    Q_OBJECT
public:
    explicit SingleInstanceGuard(const QString& serverName, QObject* parent = nullptr);
    ~SingleInstanceGuard() override;

    // 尝试成为主实例；若已有实例运行，则发送激活信号并返回 false
    bool tryLockOrNotifyExisting();

signals:
    void secondInstanceActivated();

private slots:
    void onNewConnection();

private:
    QString serverName_;
    QLocalServer server_;
};

} // namespace sub2api
