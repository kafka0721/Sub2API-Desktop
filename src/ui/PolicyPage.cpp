#include "ui/PolicyPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace sub2api {

PolicyPage::PolicyPage(DatabaseManager* db, GatewayServer* server, QWidget* parent)
    : QWidget(parent), db_(db), server_(server) {
    setupUi();
    reloadFromDb();
}

void PolicyPage::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(14);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(14);

    auto makeCard = [&](const QString& title, const QString& subtitle, QFormLayout*& formOut) {
        auto* card = new QFrame(this);
        card->setProperty("class", "Card");
        auto* v = new QVBoxLayout(card);
        v->setContentsMargins(18, 16, 18, 16);
        v->setSpacing(10);

        auto* t = new QLabel(title, card);
        t->setProperty("class", "CardTitle");
        auto* sub = new QLabel(subtitle, card);
        sub->setWordWrap(true);
        sub->setProperty("class", "MutedText");
        v->addWidget(t);
        v->addWidget(sub);

        formOut = new QFormLayout();
        formOut->setSpacing(10);
        v->addLayout(formOut);
        v->addStretch();
        return card;
    };

    // 卡片 1：本地网关监听与路由策略
    QFormLayout* netForm = nullptr;
    auto* netCard = makeCard(
        QStringLiteral("1. 本地监听与路由调度策略"),
        QStringLiteral("基于 QTcpServer + QThreadPool 并发接入 OpenAI 兼容请求，支持指定渠道、轮询与按优先级故障转移。"),
        netForm);

    bindHostEdit_ = new QLineEdit(netCard);
    portSpin_ = new QSpinBox(netCard);
    portSpin_->setRange(1024, 65535);
    threadsSpin_ = new QSpinBox(netCard);
    threadsSpin_->setRange(2, 64);

    strategyCombo_ = new QComboBox(netCard);
    strategyCombo_->addItem(QStringLiteral("故障转移（按优先级自动切换）"), static_cast<int>(RouteStrategy::Failover));
    strategyCombo_->addItem(QStringLiteral("轮询调度（Round-Robin）"), static_cast<int>(RouteStrategy::RoundRobin));
    strategyCombo_->addItem(QStringLiteral("指定单一渠道"), static_cast<int>(RouteStrategy::Specified));

    specifiedChannelCombo_ = new QComboBox(netCard);

    netForm->addRow(QStringLiteral("绑定地址:"), bindHostEdit_);
    netForm->addRow(QStringLiteral("监听端口:"), portSpin_);
    netForm->addRow(QStringLiteral("工作线程池大小:"), threadsSpin_);
    netForm->addRow(QStringLiteral("路由策略:"), strategyCombo_);
    netForm->addRow(QStringLiteral("指定目标渠道:"), specifiedChannelCombo_);

    // 卡片 2：两级令牌桶限流策略
    QFormLayout* rateForm = nullptr;
    auto* rateCard = makeCard(
        QStringLiteral("2. 两级惰性令牌桶限流（全局 + 单渠道）"),
        QStringLiteral("采用“上次补充时刻 + 速率”在互斥锁内惰性补充令牌，无需每桶开定时器；单渠道速率可在渠道页单独设置。"),
        rateForm);

    globalRpsSpin_ = new QDoubleSpinBox(rateCard);
    globalRpsSpin_->setRange(0.5, 500.0);
    globalRpsSpin_->setDecimals(1);

    globalBurstSpin_ = new QSpinBox(rateCard);
    globalBurstSpin_->setRange(1, 1000);

    overflowCombo_ = new QComboBox(rateCard);
    overflowCombo_->addItem(QStringLiteral("排队等待（超时后返回 429）"), static_cast<int>(OverflowPolicy::Queue));
    overflowCombo_->addItem(QStringLiteral("超限立即拒绝（返回 429）"), static_cast<int>(OverflowPolicy::Reject));

    maxQueueWaitSpin_ = new QSpinBox(rateCard);
    maxQueueWaitSpin_->setRange(100, 30000);
    maxQueueWaitSpin_->setSingleStep(500);
    maxQueueWaitSpin_->setSuffix(QStringLiteral(" ms"));

    rateForm->addRow(QStringLiteral("全局补充速率 (RPS):"), globalRpsSpin_);
    rateForm->addRow(QStringLiteral("全局桶容量 (Burst):"), globalBurstSpin_);
    rateForm->addRow(QStringLiteral("超限处理行为:"), overflowCombo_);
    rateForm->addRow(QStringLiteral("最大排队等待:"), maxQueueWaitSpin_);

    // 卡片 3：超时与指数退避重试
    QFormLayout* retryForm = nullptr;
    auto* retryCard = makeCard(
        QStringLiteral("3. 超时控制与指数退避重试"),
        QStringLiteral("严格遵循：仅对网络故障、超时与 5xx 进行指数退避重试，4xx 客户端/鉴权错误绝不重试；每次重试次数均落库。"),
        retryForm);

    timeoutSpin_ = new QSpinBox(retryCard);
    timeoutSpin_->setRange(1000, 120000);
    timeoutSpin_->setSingleStep(1000);
    timeoutSpin_->setSuffix(QStringLiteral(" ms"));

    maxRetriesSpin_ = new QSpinBox(retryCard);
    maxRetriesSpin_->setRange(0, 5);

    initialBackoffSpin_ = new QSpinBox(retryCard);
    initialBackoffSpin_->setRange(50, 5000);
    initialBackoffSpin_->setSingleStep(100);
    initialBackoffSpin_->setSuffix(QStringLiteral(" ms"));

    cooldownSecSpin_ = new QSpinBox(retryCard);
    cooldownSecSpin_->setRange(0, 300);
    cooldownSecSpin_->setSuffix(QStringLiteral(" 秒"));

    retryForm->addRow(QStringLiteral("上游连接/读取超时:"), timeoutSpin_);
    retryForm->addRow(QStringLiteral("单渠道最大重试次数:"), maxRetriesSpin_);
    retryForm->addRow(QStringLiteral("退避基准间隔:"), initialBackoffSpin_);
    retryForm->addRow(QStringLiteral("失败渠道冷却时长:"), cooldownSecSpin_);

    // 卡片 4：降级模拟后端配置（离线/无密钥现场演示）
    QFormLayout* mockForm = nullptr;
    auto* mockCard = makeCard(
        QStringLiteral("4. 无网/无密钥降级方案（内置模拟后端）"),
        QStringLiteral("开启强制降级或移除真实密钥/断网时，自动切换至内置模拟后端（支持流式与按字数估算 Token），可注入故障率演示重试。"),
        mockForm);

    forceMockCheck_ = new QCheckBox(QStringLiteral("强制启用降级模拟模式（全部请求走内置模拟后端）"), mockCard);
    autoFallbackCheck_ = new QCheckBox(QStringLiteral("上游全部不可用/断网时自动降级到模拟后端"), mockCard);

    mockLatencySpin_ = new QSpinBox(mockCard);
    mockLatencySpin_->setRange(0, 5000);
    mockLatencySpin_->setSingleStep(50);
    mockLatencySpin_->setSuffix(QStringLiteral(" ms"));

    mockFailurePctSpin_ = new QSpinBox(mockCard);
    mockFailurePctSpin_->setRange(0, 100);
    mockFailurePctSpin_->setSuffix(QStringLiteral(" %"));

    mockForm->addRow(QString(), forceMockCheck_);
    mockForm->addRow(QString(), autoFallbackCheck_);
    mockForm->addRow(QStringLiteral("模拟响应延迟:"), mockLatencySpin_);
    mockForm->addRow(QStringLiteral("模拟 503 故障注入率:"), mockFailurePctSpin_);

    grid->addWidget(netCard, 0, 0);
    grid->addWidget(rateCard, 0, 1);
    grid->addWidget(retryCard, 1, 0);
    grid->addWidget(mockCard, 1, 1);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    root->addLayout(grid, 1);

    // 底部操作栏
    auto* bottomCard = new QFrame(this);
    bottomCard->setProperty("class", "Card");
    auto* botLay = new QHBoxLayout(bottomCard);
    botLay->setContentsMargins(16, 12, 16, 12);

    saveFeedbackLabel_ = new QLabel(QStringLiteral("修改后点击右侧“保存并立即生效”，限流/路由策略热更新无需重启程序（仅修改端口会自动重绑）。"), bottomCard);
    saveFeedbackLabel_->setProperty("class", "MutedText");

    auto* resetBtn = new QPushButton(QStringLiteral("恢复已保存配置"), bottomCard);
    auto* saveBtn = new QPushButton(QStringLiteral("保存并立即生效"), bottomCard);
    saveBtn->setProperty("class", "PrimaryButton");

    botLay->addWidget(saveFeedbackLabel_, 1);
    botLay->addWidget(resetBtn);
    botLay->addWidget(saveBtn);
    root->addWidget(bottomCard);

    connect(strategyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PolicyPage::onRouteStrategyChanged);
    connect(resetBtn, &QPushButton::clicked, this, &PolicyPage::reloadFromDb);
    connect(saveBtn, &QPushButton::clicked, this, &PolicyPage::onSaveAndApply);
}

void PolicyPage::reloadFromDb() {
    if (!db_ || !db_->isOpen()) return;
    const GatewayConfig cfg = db_->loadGatewayConfig();

    bindHostEdit_->setText(cfg.bindHost);
    portSpin_->setValue(cfg.listenPort);
    threadsSpin_->setValue(cfg.maxWorkerThreads);

    const int sIdx = strategyCombo_->findData(static_cast<int>(cfg.routeStrategy));
    strategyCombo_->setCurrentIndex(sIdx >= 0 ? sIdx : 0);

    specifiedChannelCombo_->clear();
    const QVector<Channel> channels = db_->listChannels(false);
    int spIdx = 0;
    for (int i = 0; i < channels.size(); ++i) {
        specifiedChannelCombo_->addItem(channels[i].name, channels[i].id);
        if (channels[i].id == cfg.specifiedChannelId) spIdx = i;
    }
    if (!channels.isEmpty()) specifiedChannelCombo_->setCurrentIndex(spIdx);
    onRouteStrategyChanged();

    globalRpsSpin_->setValue(cfg.globalRateLimitRps);
    globalBurstSpin_->setValue(cfg.globalRateLimitBurst);
    const int oIdx = overflowCombo_->findData(static_cast<int>(cfg.overflowPolicy));
    overflowCombo_->setCurrentIndex(oIdx >= 0 ? oIdx : 0);
    maxQueueWaitSpin_->setValue(cfg.maxQueueWaitMs);

    timeoutSpin_->setValue(cfg.timeoutMs);
    maxRetriesSpin_->setValue(cfg.maxRetries);
    initialBackoffSpin_->setValue(cfg.initialBackoffMs);
    cooldownSecSpin_->setValue(cfg.cooldownSeconds);

    forceMockCheck_->setChecked(cfg.forceDegradedMock);
    autoFallbackCheck_->setChecked(cfg.autoFallbackToMock);
    mockLatencySpin_->setValue(cfg.mockLatencyMs);
    mockFailurePctSpin_->setValue(cfg.mockFailurePercent);
}

void PolicyPage::onRouteStrategyChanged() {
    const auto st = static_cast<RouteStrategy>(strategyCombo_->currentData().toInt());
    specifiedChannelCombo_->setEnabled(st == RouteStrategy::Specified);
}

void PolicyPage::onSaveAndApply() {
    if (!db_ || !db_->isOpen()) return;
    const GatewayConfig oldCfg = server_ ? server_->currentConfig() : db_->loadGatewayConfig();

    GatewayConfig cfg;
    cfg.bindHost = bindHostEdit_->text().trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : bindHostEdit_->text().trimmed();
    cfg.listenPort = static_cast<quint16>(portSpin_->value());
    cfg.maxWorkerThreads = threadsSpin_->value();
    cfg.routeStrategy = static_cast<RouteStrategy>(strategyCombo_->currentData().toInt());
    cfg.specifiedChannelId = specifiedChannelCombo_->currentData().toLongLong();
    cfg.globalRateLimitRps = globalRpsSpin_->value();
    cfg.globalRateLimitBurst = globalBurstSpin_->value();
    cfg.overflowPolicy = static_cast<OverflowPolicy>(overflowCombo_->currentData().toInt());
    cfg.maxQueueWaitMs = maxQueueWaitSpin_->value();
    cfg.timeoutMs = timeoutSpin_->value();
    cfg.maxRetries = maxRetriesSpin_->value();
    cfg.initialBackoffMs = initialBackoffSpin_->value();
    cfg.cooldownSeconds = cooldownSecSpin_->value();
    cfg.forceDegradedMock = forceMockCheck_->isChecked();
    cfg.autoFallbackToMock = autoFallbackCheck_->isChecked();
    cfg.mockLatencyMs = mockLatencySpin_->value();
    cfg.mockFailurePercent = mockFailurePctSpin_->value();

    QString err;
    if (!db_->saveGatewayConfig(cfg, err)) {
        QMessageBox::critical(this, QStringLiteral("保存配置失败"), err);
        return;
    }

    const bool portChanged = (cfg.listenPort != oldCfg.listenPort || cfg.bindHost != oldCfg.bindHost);
    saveFeedbackLabel_->setText(QStringLiteral("策略配置已保存到 SQLite 并立即生效！"));
    emit configApplied(cfg, portChanged);
}

} // namespace sub2api
