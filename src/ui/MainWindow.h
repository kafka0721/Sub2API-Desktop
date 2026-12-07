#pragma once

#include "core/Models.h"
#include "core/SecureCrypto.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"
#include "ui/ThemeManager.h"

#include <QMainWindow>
#include <QVector>

class QLabel;
class QPushButton;
class QStackedWidget;

namespace sub2api {

class MonitorPage;
class ChannelPage;
class PolicyPage;
class ReportPage;

// 主窗口：Sub2API 风格左侧深色导航栏 + 顶部全局状态条 + 4 大功能视图
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(DatabaseManager* db, MasterCipher* cipher, GatewayServer* server, QWidget* parent = nullptr);
    ~MainWindow() override;

public slots:
    void bringToFront();

private slots:
    void switchPage(int index);
    void onToggleGateway();
    void onToggleTheme();
    void onLockOrUnlockVault();
    void onConfigApplied(const sub2api::GatewayConfig& config, bool portChanged);
    void updateTopStatusBadges();

private:
    void setupUi();
    void startGatewayWithCurrentConfig(bool showErrorDialog);

    DatabaseManager* db_ = nullptr;
    MasterCipher* cipher_ = nullptr;
    GatewayServer* server_ = nullptr;
    AppTheme theme_ = AppTheme::Light;

    QVector<QPushButton*> navButtons_;
    QLabel* pageTitleLabel_ = nullptr;
    QLabel* listenBadge_ = nullptr;
    QLabel* modeBadge_ = nullptr;
    QPushButton* gatewayToggleBtn_ = nullptr;
    QPushButton* themeToggleBtn_ = nullptr;
    QPushButton* vaultToggleBtn_ = nullptr;

    QStackedWidget* stack_ = nullptr;
    MonitorPage* monitorPage_ = nullptr;
    ChannelPage* channelPage_ = nullptr;
    PolicyPage* policyPage_ = nullptr;
    ReportPage* reportPage_ = nullptr;

    QLabel* statusBarDbLabel_ = nullptr;
};

} // namespace sub2api
