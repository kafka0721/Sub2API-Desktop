#include "ui/RequestDetailDialog.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace sub2api {

RequestDetailDialog::RequestDetailDialog(const RequestLog& log, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("请求可追溯详情 #%1").arg(log.id));
    setMinimumSize(640, 520);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 20, 20, 20);
    root->setSpacing(12);

    // 顶部概览
    auto* topRow = new QHBoxLayout();
    auto* title = new QLabel(QStringLiteral("请求追踪 ID: %1").arg(log.requestUid), this);
    title->setStyleSheet(QStringLiteral("font-weight: 700; font-size: 14px;"));
    topRow->addWidget(title);
    topRow->addStretch();

    auto* badge = new QLabel(
        log.success ? QStringLiteral("HTTP %1 · 成功").arg(log.statusCode)
                    : QStringLiteral("HTTP %1 · 失败").arg(log.statusCode),
        this);
    badge->setProperty("class", log.success ? "BadgeSuccess" : (log.statusCode == 429 ? "BadgeWarning" : "BadgeDanger"));
    topRow->addWidget(badge);

    if (log.isDegraded) {
        auto* deg = new QLabel(QStringLiteral("降级模拟"), this);
        deg->setProperty("class", "BadgeWarning");
        topRow->addWidget(deg);
    }
    root->addLayout(topRow);

    // 元数据卡片
    auto* metaCard = new QFrame(this);
    metaCard->setProperty("class", "Card");
    auto* grid = new QGridLayout(metaCard);
    grid->setContentsMargins(14, 12, 14, 12);
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(8);

    auto addKv = [&](int r, int c, const QString& k, const QString& v) {
        auto* kl = new QLabel(k, metaCard);
        kl->setProperty("class", "MutedText");
        auto* vl = new QLabel(v, metaCard);
        vl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(kl, r, c * 2);
        grid->addWidget(vl, r, c * 2 + 1);
    };

    const QString sourceText = (log.tokenSource == QLatin1String("usage"))
                                   ? QStringLiteral("服务端 usage 字段")
                                   : (log.tokenSource == QLatin1String("estimated")
                                          ? QStringLiteral("字符数估算 (estimated)")
                                          : QStringLiteral("无计量 (none)"));

    addKv(0, 0, QStringLiteral("请求时间"), log.createdAt);
    addKv(0, 1, QStringLiteral("命中渠道"), log.channelName);
    addKv(1, 0, QStringLiteral("目标模型"), log.modelName);
    addKv(1, 1, QStringLiteral("路由策略"), routeStrategyDisplayName(routeStrategyFromString(log.routeStrategy)));
    addKv(2, 0, QStringLiteral("响应方式"), log.isStream ? QStringLiteral("SSE 流式转发") : QStringLiteral("标准 JSON"));
    addKv(2, 1, QStringLiteral("耗时 / 重试"), QStringLiteral("%1 ms / 重试 %2 次").arg(log.latencyMs).arg(log.retryCount));
    addKv(3, 0, QStringLiteral("Token 统计"),
          QStringLiteral("输入 %1 + 输出 %2 = 总计 %3").arg(log.promptTokens).arg(log.completionTokens).arg(log.totalTokens));
    addKv(3, 1, QStringLiteral("Token 来源"), sourceText);
    addKv(4, 0, QStringLiteral("估算费用"), QStringLiteral("$%1 USD").arg(QString::number(log.costUsd, 'f', 6)));
    addKv(4, 1, QStringLiteral("数据库记录 ID"), QString::number(log.id));

    root->addWidget(metaCard);

    auto addTextSection = [&](const QString& label, const QString& content, int maxH) {
        auto* lbl = new QLabel(label, this);
        lbl->setProperty("class", "CardTitle");
        root->addWidget(lbl);
        auto* edit = new QPlainTextEdit(this);
        edit->setReadOnly(true);
        edit->setPlainText(content.isEmpty() ? QStringLiteral("(空)") : content);
        edit->setMaximumHeight(maxH);
        root->addWidget(edit);
    };

    addTextSection(QStringLiteral("输入内容摘要（Prompt Summary）"), log.inputSummary, 90);
    addTextSection(QStringLiteral("模型输出摘要（Output Summary）"), log.outputSummary, 110);
    if (!log.errorMessage.isEmpty()) {
        addTextSection(QStringLiteral("错误与降级备注（Error / Fallback Trace）"), log.errorMessage, 80);
    }

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    closeBtn->setProperty("class", "PrimaryButton");
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);
}

} // namespace sub2api
