#include "core/SingleInstanceGuard.h"

#include <QLocalSocket>

namespace sub2api {

SingleInstanceGuard::SingleInstanceGuard(const QString& serverName, QObject* parent)
    : QObject(parent), serverName_(serverName) {
    connect(&server_, &QLocalServer::newConnection, this, &SingleInstanceGuard::onNewConnection);
}

SingleInstanceGuard::~SingleInstanceGuard() {
    if (server_.isListening()) {
        server_.close();
    }
}

bool SingleInstanceGuard::tryLockOrNotifyExisting() {
    // 尝试连接已有实例
    QLocalSocket probe;
    probe.connectToServer(serverName_, QIODevice::WriteOnly);
    if (probe.waitForConnected(250)) {
        probe.write("ACTIVATE\n");
        probe.flush();
        probe.waitForBytesWritten(250);
        probe.disconnectFromServer();
        return false;
    }

    // 清理异常退出残留的命名管道 / Socket 文件
    QLocalServer::removeServer(serverName_);
    return server_.listen(serverName_);
}

void SingleInstanceGuard::onNewConnection() {
    while (auto* client = server_.nextPendingConnection()) {
        client->waitForReadyRead(100);
        client->readAll();
        client->disconnectFromServer();
        client->deleteLater();
        emit secondInstanceActivated();
    }
}

} // namespace sub2api
