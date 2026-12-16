#pragma once

#include "core/Models.h"
#include "core/SecureCrypto.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"

#include <QWidget>

class QTableWidget;

namespace sub2api {

// 渠道配置与模型单价管理页
class ChannelPage : public QWidget {
    Q_OBJECT
public:
    ChannelPage(DatabaseManager* db, MasterCipher* cipher, GatewayServer* server, QWidget* parent = nullptr);

public slots:
    void refreshAll();

signals:
    void channelsChanged();

private slots:
    void onAddChannel();
    void onEditChannel();
    void onDeleteChannel();
    void onToggleEnabled();
    void onTestChannel();

    void onAddPrice();
    void onEditPrice();
    void onDeletePrice();

private:
    void setupUi();
    void refreshChannelTable();
    void refreshPriceTable();
    qint64 selectedChannelId() const;
    qint64 selectedPriceId() const;
    bool openChannelEditor(Channel& ch, bool isNew);
    bool openPriceEditor(ModelPrice& mp, bool isNew);

    DatabaseManager* db_ = nullptr;
    MasterCipher* cipher_ = nullptr;
    GatewayServer* server_ = nullptr;

    QTableWidget* channelTable_ = nullptr;
    QTableWidget* priceTable_ = nullptr;
};

} // namespace sub2api
