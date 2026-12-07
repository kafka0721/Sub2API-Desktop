#include "ui/MainWindow.h"

#include "ui/ChannelPage.h"
#include "ui/MonitorPage.h"
#include "ui/PassphraseDialog.h"
#include "ui/PolicyPage.h"
#include "ui/ReportPage.h"

#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QVBoxLayout>

namespace sub2api {

MainWindow::MainWindow(DatabaseManager* db, MasterCipher* cipher, GatewayServer* server, QWidget* parent)
    : QMainWindow(parent), db_(db), cipher_(cipher), server_(server) {
    setWindowTitle(QStringLiteral("Sub2API Desktop — 大模型 API 网关与用量计费管理台"));
    resize(1340, 840);
    setMinimumSize(1080, 680);

    const QString savedTheme = db_->getSetting(QStringLiteral("ui_theme"), QStringLiteral("light"));
    theme_ = (savedTheme == QLatin1String("dark")) ? AppTheme::Dark : AppTheme::Light;
    ThemeManager::applyTheme(qApp, theme_);

    setupUi();

    connect(server_, &GatewayServer::requestLogged, monitorPage_, &MonitorPage::onNewRequestLogged);
    connect(server_, &GatewayServer::requestLogged, this, [this](const RequestLog&) { updateTopStatusBadges(); });
    connect(server_, &GatewayServer::gatewayStateChanged, this, [this](bool, quint16) { updateTopStatusBadges(); });
    connect(server_, &GatewayServer::runtimeStatsUpdated, this, &MainWindow::updateTopStatusBadges);

    connect(channelPage_, &ChannelPage::channelsChanged, this, [this]() {
        monitorPage_->refreshModelOptions();
        monitorPage_->refreshChannelCards();
        policyPage_->reloadFromDb();
        reportPage_->refreshReport();
        updateTopStatusBadges();
    });
    connect(policyPage_, &PolicyPage::configApplied, this, &MainWindow::onConfigApplied);

    startGatewayWithCurrentConfig(true);
    switchPage(0);
    updateTopStatusBadges();
}

MainWindow::~MainWindow() {
    if (server_) {
        server_->stopGateway();
    }
    if (cipher_) {
        cipher_->lock();
    }
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    central->setObjectName(QStringLiteral("CentralCanvas"));
    auto* mainHBox = new QHBoxLayout(central);
    mainHBox->setContentsMargins(0, 0, 0, 0);
    mainHBox->setSpacing(0);

    // ===== 1. 左侧 Sub2API 风格导航栏 =====
    auto* sidebar = new QFrame(central);
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(226);
    auto* sideLay = new QVBoxLayout(sidebar);
    sideLay->setContentsMargins(14, 18, 14, 14);
    sideLay->setSpacing(6);

    auto* brandBox = new QWidget(sidebar);
    auto* brandLay = new QVBoxLayout(brandBox);
    brandLay->setContentsMargins(8, 0, 8, 16);
    brandLay->setSpacing(3);

    auto* brandTitle = new QLabel(QStringLiteral("◆ Sub2API"), brandBox);
    brandTitle->setObjectName(QStringLiteral("BrandTitle"));
    auto* brandSub = new QLabel(QStringLiteral("大模型 API 网关与用量计费台"), brandBox);
    brandSub->setObjectName(QStringLiteral("BrandSubtitle"));
    brandLay->addWidget(brandTitle);
    brandLay->addWidget(brandSub);
    sideLay->addWidget(brandBox);

    struct NavItem { QString title; int idx; };
    const QVector<NavItem> items = {
        {QStringLiteral("◉  实时监控与流水"), 0},
        {QStringLiteral("◈  渠道与单价配置"), 1},
        {QStringLiteral("◎  限流与路由策略"), 2},
        {QStringLiteral("▤  用量与费用报表"), 3}
    };
    for (const auto& it : items) {
        auto* btn = new QPushButton(it.title, sidebar);
        btn->setProperty("class", "NavButton");
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, idx = it.idx]() { switchPage(idx); });
        sideLay->addWidget(btn);
        navButtons_.append(btn);
    }

    sideLay->addStretch();

    auto* footer = new QLabel(QStringLiteral("C++17 · Qt 6 Widgets\nSQLite 3 · Qt Charts\nOpenAI 兼容本地网关"), sidebar);
    footer->setObjectName(QStringLiteral("SidebarFooter"));
    sideLay->addWidget(footer);

    mainHBox->addWidget(sidebar);

    // ===== 2. 右侧主内容区（顶部全局状态条 + 堆栈视图） =====
    auto* rightContainer = new QWidget(central);
    auto* rightVBox = new QVBoxLayout(rightContainer);
    rightVBox->setContentsMargins(0, 0, 0, 0);
    rightVBox->setSpacing(0);

    // 顶部状态栏
    auto* topBar = new QFrame(rightContainer);
    topBar->setObjectName(QStringLiteral("TopBar"));
    topBar->setFixedHeight(60);
    auto* topLay = new QHBoxLayout(topBar);
    topLay->setContentsMargins(20, 0, 20, 0);
    topLay->setSpacing(10);

    pageTitleLabel_ = new QLabel(QStringLiteral("实时监控与请求流水"), topBar);
    pageTitleLabel_->setObjectName(QStringLiteral("PageTitle"));

    listenBadge_ = new QLabel(QStringLiteral("网关未启动"), topBar);
    listenBadge_->setProperty("class", "BadgeNeutral");
    listenBadge_->setFixedHeight(28);

    modeBadge_ = new QLabel(QStringLiteral("降级模式 · 内置模拟后端"), topBar);
    modeBadge_->setProperty("class", "BadgeWarning");
    modeBadge_->setFixedHeight(28);

    gatewayToggleBtn_ = new QPushButton(QStringLiteral("停止网关"), topBar);
    vaultToggleBtn_ = new QPushButton(QStringLiteral("锁定密钥库"), topBar);
    themeToggleBtn_ = new QPushButton(theme_ == AppTheme::Dark ? QStringLiteral("浅色模式") : QStringLiteral("深色模式"), topBar);

    topLay->addWidget(pageTitleLabel_);
    topLay->addStretch();
    topLay->addWidget(listenBadge_);
    topLay->addWidget(modeBadge_);
    topLay->addWidget(gatewayToggleBtn_);
    topLay->addWidget(vaultToggleBtn_);
    topLay->addWidget(themeToggleBtn_);
    rightVBox->addWidget(topBar);

    // 4 大核心视图
    stack_ = new QStackedWidget(rightContainer);
    monitorPage_ = new MonitorPage(db_, server_, stack_);
    channelPage_ = new ChannelPage(db_, cipher_, server_, stack_);
    policyPage_ = new PolicyPage(db_, server_, stack_);
    reportPage_ = new ReportPage(db_, stack_);
    reportPage_->setChartTheme(theme_);

    stack_->addWidget(monitorPage_);
    stack_->addWidget(channelPage_);
    stack_->addWidget(policyPage_);
    stack_->addWidget(reportPage_);
    rightVBox->addWidget(stack_, 1);

    mainHBox->addWidget(rightContainer, 1);
    setCentralWidget(central);

    statusBarDbLabel_ = new QLabel(this);
    statusBar()->addPermanentWidget(statusBarDbLabel_);

    connect(gatewayToggleBtn_, &QPushButton::clicked, this, &MainWindow::onToggleGateway);
    connect(themeToggleBtn_, &QPushButton::clicked, this, &MainWindow::onToggleTheme);
    connect(vaultToggleBtn_, &QPushButton::clicked, this, &MainWindow::onLockOrUnlockVault);
}

void MainWindow::bringToFront() {
    showNormal();
    raise();
    activateWindow();
}

void MainWindow::switchPage(int index) {
    if (index < 0 || index >= stack_->count()) return;
    stack_->setCurrentIndex(index);

    static const QStringList kTitles = {
        QStringLiteral("实时监控与请求流水"),
        QStringLiteral("渠道与模型单价配置"),
        QStringLiteral("限流、路由与降级策略"),
        QStringLiteral("用量与费用统计报表")
    };
    pageTitleLabel_->setText(kTitles.value(index));

    for (int i = 0; i < navButtons_.size(); ++i) {
        navButtons_[i]->setProperty("active", i == index);
        navButtons_[i]->style()->unpolish(navButtons_[i]);
        navButtons_[i]->style()->polish(navButtons_[i]);
    }

    if (index == 0) monitorPage_->refreshAll();
    else if (index == 1) channelPage_->refreshAll();
    else if (index == 2) policyPage_->reloadFromDb();
    else if (index == 3) reportPage_->refreshReport();
}

void MainWindow::startGatewayWithCurrentConfig(bool showErrorDialog) {
    const GatewayConfig cfg = db_->loadGatewayConfig();
    QString err;
    if (!server_->startGateway(cfg, err)) {
        if (showErrorDialog) {
            QMessageBox::warning(this, QStringLiteral("网关端口监听失败"), err);
        }
    }
    updateTopStatusBadges();
}

void MainWindow::onToggleGateway() {
    if (server_->isRunning()) {
        server_->stopGateway();
    } else {
        startGatewayWithCurrentConfig(true);
    }
    updateTopStatusBadges();
}

void MainWindow::onToggleTheme() {
    theme_ = (theme_ == AppTheme::Light) ? AppTheme::Dark : AppTheme::Light;
    ThemeManager::applyTheme(qApp, theme_);
    themeToggleBtn_->setText(theme_ == AppTheme::Dark ? QStringLiteral("浅色模式") : QStringLiteral("深色模式"));
    reportPage_->setChartTheme(theme_);

    QString err;
    db_->setSetting(QStringLiteral("ui_theme"),
                    theme_ == AppTheme::Dark ? QStringLiteral("dark") : QStringLiteral("light"),
                    err);
    switchPage(stack_->currentIndex());
    updateTopStatusBadges();
}

void MainWindow::onLockOrUnlockVault() {
    if (cipher_->isUnlocked()) {
        cipher_->lock();
        QMessageBox::information(this, QStringLiteral("密钥库已锁定"),
                                 QStringLiteral("内存中的派生主密钥已通过 SecureZeroMemory 安全擦除。\n如需调用真实加密渠道或编辑密钥，请点击“解锁密钥库”。"));
    } else {
        PassphraseDialog dlg(db_, cipher_, false, this);
        dlg.exec();
    }
    updateTopStatusBadges();
}

void MainWindow::onConfigApplied(const GatewayConfig& config, bool portChanged) {
    if (portChanged && server_->isRunning()) {
        QString err;
        if (!server_->startGateway(config, err)) {
            QMessageBox::warning(this, QStringLiteral("端口重绑失败"), err);
        }
    } else {
        server_->updateConfig(config);
    }
    monitorPage_->refreshChannelCards();
    updateTopStatusBadges();
}

void MainWindow::updateTopStatusBadges() {
    auto repolish = [](QWidget* w) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    };

    if (server_->isRunning()) {
        const GatewayConfig cfg = server_->currentConfig();
        listenBadge_->setText(QStringLiteral("● 运行中 · http://%1:%2").arg(cfg.bindHost).arg(server_->serverPort()));
        listenBadge_->setProperty("class", "BadgeSuccess");
        gatewayToggleBtn_->setText(QStringLiteral("停止网关"));
    } else {
        listenBadge_->setText(QStringLiteral("○ 网关已停止"));
        listenBadge_->setProperty("class", "BadgeDanger");
        gatewayToggleBtn_->setText(QStringLiteral("启动网关"));
    }
    repolish(listenBadge_);

    if (server_->isDegradedModeActive()) {
        modeBadge_->setText(QStringLiteral("⚠ 降级模式 · 内置模拟后端"));
        modeBadge_->setProperty("class", "BadgeWarning");
    } else {
        modeBadge_->setText(QStringLiteral("● 在线代理模式"));
        modeBadge_->setProperty("class", "BadgeSuccess");
    }
    repolish(modeBadge_);

    vaultToggleBtn_->setText(cipher_->isUnlocked() ? QStringLiteral("锁定密钥库") : QStringLiteral("解锁密钥库"));

    if (db_ && db_->isOpen()) {
        statusBarDbLabel_->setText(
            QStringLiteral("SQLite: %1  |  原始流水: %2 条  |  密钥库: %3")
                .arg(db_->databasePath())
                .arg(db_->totalRequestLogCount())
                .arg(cipher_->isUnlocked() ? QStringLiteral("已解锁") : QStringLiteral("已锁定(内存已清零)")));
    }
}

} // namespace sub2api
