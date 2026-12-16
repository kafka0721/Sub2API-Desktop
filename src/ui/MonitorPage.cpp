#include "ui/MonitorPage.h"

#include "ui/RequestDetailDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace sub2api {

MonitorPage::MonitorPage(DatabaseManager* db, GatewayServer* server, QWidget* parent)
    : QWidget(parent), db_(db), server_(server), loadTester_(new LoadTester(this)) {
    setupUi();

    connect(loadTester_, &LoadTester::progressChanged, this, &MonitorPage::onBenchmarkProgress);
    connect(loadTester_, &LoadTester::benchmarkFinished, this, &MonitorPage::onBenchmarkFinished);

    cardRefreshTimer_ = new QTimer(this);
    cardRefreshTimer_->setInterval(1000);
    connect(cardRefreshTimer_, &QTimer::timeout, this, &MonitorPage::refreshChannelCards);
    cardRefreshTimer_->start();

    refreshAll();
}

void MonitorPage::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(14);

    // 1. 顶部 4 个 Sub2API 风格 KPI 概览卡片
    auto* kpiRow = new QHBoxLayout();
    kpiRow->setSpacing(12);

    auto makeKpiCard = [&](const QString& label, const QString& accentColor, QLabel*& valueOut) {
        auto* card = new QFrame(this);
        card->setProperty("class", "Card");
        auto* lay = new QVBoxLayout(card);
        lay->setContentsMargins(16, 14, 16, 14);
        lay->setSpacing(4);

        auto* top = new QHBoxLayout();
        auto* lbl = new QLabel(label, card);
        lbl->setProperty("class", "KpiLabel");
        auto* dot = new QLabel(QStringLiteral("●"), card);
        dot->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(accentColor));
        top->addWidget(lbl);
        top->addStretch();
        top->addWidget(dot);

        valueOut = new QLabel(QStringLiteral("0"), card);
        valueOut->setProperty("class", "KpiValue");

        lay->addLayout(top);
        lay->addWidget(valueOut);
        kpiRow->addWidget(card, 1);
    };

    makeKpiCard(QStringLiteral("今日请求总数"), QStringLiteral("#0D9488"), kpiTodayReqs_);
    makeKpiCard(QStringLiteral("今日成功率"),   QStringLiteral("#10B981"), kpiSuccessRate_);
    makeKpiCard(QStringLiteral("今日总 Token"), QStringLiteral("#3B82F6"), kpiTodayTokens_);
    makeKpiCard(QStringLiteral("今日预估费用"), QStringLiteral("#F59E0B"), kpiTodayCost_);
    root->addLayout(kpiRow);

    // 2. 快捷测试与 50 并发压测卡片
    auto* testCard = new QFrame(this);
    testCard->setProperty("class", "Card");
    auto* testVBox = new QVBoxLayout(testCard);
    testVBox->setContentsMargins(14, 12, 14, 12);
    testVBox->setSpacing(8);

    auto* testRow = new QHBoxLayout();
    testRow->setSpacing(10);

    modelCombo_ = new QComboBox(testCard);
    modelCombo_->setEditable(true);
    modelCombo_->setMinimumWidth(180);

    promptInput_ = new QLineEdit(testCard);
    promptInput_->setPlaceholderText(QStringLiteral("输入测试消息，一键通过本地网关发起 OpenAI 兼容调用..."));
    promptInput_->setText(QStringLiteral("请用一句话介绍大模型 API 网关中令牌桶限流的作用。"));

    streamCheck_ = new QCheckBox(QStringLiteral("SSE 流式"), testCard);
    streamCheck_->setChecked(true);

    sendBtn_ = new QPushButton(QStringLiteral("发送测试请求"), testCard);
    sendBtn_->setProperty("class", "PrimaryButton");

    benchBtn_ = new QPushButton(QStringLiteral("50 并发压测"), testCard);
    benchBtn_->setProperty("class", "SoftButton");

    testRow->addWidget(new QLabel(QStringLiteral("模型:"), testCard));
    testRow->addWidget(modelCombo_);
    testRow->addWidget(promptInput_, 1);
    testRow->addWidget(streamCheck_);
    testRow->addWidget(sendBtn_);
    testRow->addWidget(benchBtn_);
    testVBox->addLayout(testRow);

    benchSummaryLabel_ = new QLabel(QStringLiteral("提示：双击下方任意一条请求流水可查看完整输入/输出摘要、重试次数与 Token 估算来源。"), testCard);
    benchSummaryLabel_->setProperty("class", "MutedText");
    testVBox->addWidget(benchSummaryLabel_);
    root->addWidget(testCard);

    // 3. 主体左右分栏：左侧实时请求流水表 + 右侧渠道状态卡片
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);

    // 左侧卡片：实时请求流水
    auto* feedCard = new QFrame(splitter);
    feedCard->setProperty("class", "Card");
    auto* feedLay = new QVBoxLayout(feedCard);
    feedLay->setContentsMargins(14, 14, 14, 14);
    feedLay->setSpacing(10);

    auto* feedHeader = new QHBoxLayout();
    auto* feedTitle = new QLabel(QStringLiteral("实时请求流水"), feedCard);
    feedTitle->setProperty("class", "CardTitle");
    feedHeader->addWidget(feedTitle);
    feedHeader->addStretch();

    statusFilterCombo_ = new QComboBox(feedCard);
    statusFilterCombo_->addItem(QStringLiteral("全部状态"), -1);
    statusFilterCombo_->addItem(QStringLiteral("仅成功"), 1);
    statusFilterCombo_->addItem(QStringLiteral("仅失败/限流"), 0);
    statusFilterCombo_->setMinimumWidth(110);

    keywordFilterEdit_ = new QLineEdit(feedCard);
    keywordFilterEdit_->setPlaceholderText(QStringLiteral("搜索模型 / 渠道 / 摘要..."));
    keywordFilterEdit_->setMaximumWidth(200);

    auto* refreshBtn = new QPushButton(QStringLiteral("刷新"), feedCard);
    feedHeader->addWidget(statusFilterCombo_);
    feedHeader->addWidget(keywordFilterEdit_);
    feedHeader->addWidget(refreshBtn);
    feedLay->addLayout(feedHeader);

    logTable_ = new QTableWidget(0, 9, feedCard);
    logTable_->setHorizontalHeaderLabels({
        QStringLiteral("时间"), QStringLiteral("渠道"), QStringLiteral("模型"),
        QStringLiteral("状态"), QStringLiteral("Token (来源)"), QStringLiteral("费用($)"),
        QStringLiteral("耗时"), QStringLiteral("重试/模式"), QStringLiteral("输入摘要")
    });
    logTable_->setAlternatingRowColors(true);
    logTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    logTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    logTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    logTable_->verticalHeader()->setVisible(false);
    logTable_->horizontalHeader()->setStretchLastSection(true);
    logTable_->setColumnWidth(0, 138);
    logTable_->setColumnWidth(1, 130);
    logTable_->setColumnWidth(2, 115);
    logTable_->setColumnWidth(3, 68);
    logTable_->setColumnWidth(4, 118);
    logTable_->setColumnWidth(5, 76);
    logTable_->setColumnWidth(6, 68);
    logTable_->setColumnWidth(7, 102);
    feedLay->addWidget(logTable_, 1);

    // 右侧卡片：渠道实时状态卡片列表
    auto* rightCard = new QFrame(splitter);
    rightCard->setProperty("class", "Card");
    rightCard->setMinimumWidth(300);
    rightCard->setMaximumWidth(400);
    auto* rightLay = new QVBoxLayout(rightCard);
    rightLay->setContentsMargins(14, 14, 14, 14);
    rightLay->setSpacing(10);

    auto* rightTitle = new QLabel(QStringLiteral("渠道状态与令牌桶实时视图"), rightCard);
    rightTitle->setProperty("class", "CardTitle");
    rightLay->addWidget(rightTitle);

    globalBucketLabel_ = new QLabel(QStringLiteral("全局令牌桶：加载中..."), rightCard);
    globalBucketLabel_->setProperty("class", "MutedText");
    rightLay->addWidget(globalBucketLabel_);

    auto* scrollArea = new QScrollArea(rightCard);
    scrollArea->setWidgetResizable(true);
    scrollArea->viewport()->setStyleSheet(QStringLiteral("background: transparent;"));
    cardsContainer_ = new QWidget(scrollArea);
    cardsContainer_->setStyleSheet(QStringLiteral("background: transparent;"));
    cardsLayout_ = new QVBoxLayout(cardsContainer_);
    cardsLayout_->setContentsMargins(0, 0, 4, 0);
    cardsLayout_->setSpacing(10);
    cardsLayout_->addStretch();
    scrollArea->setWidget(cardsContainer_);
    rightLay->addWidget(scrollArea, 1);

    splitter->addWidget(feedCard);
    splitter->addWidget(rightCard);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);
    root->addWidget(splitter, 1);

    connect(sendBtn_, &QPushButton::clicked, this, &MonitorPage::onQuickSendClicked);
    connect(benchBtn_, &QPushButton::clicked, this, &MonitorPage::onBenchmarkClicked);
    connect(refreshBtn, &QPushButton::clicked, this, &MonitorPage::refreshAll);
    connect(statusFilterCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MonitorPage::refreshTableFromDb);
    connect(keywordFilterEdit_, &QLineEdit::textChanged, this, &MonitorPage::refreshTableFromDb);
    connect(logTable_, &QTableWidget::cellDoubleClicked, this, &MonitorPage::onTableRowDoubleClicked);
}

void MonitorPage::refreshAll() {
    refreshModelOptions();
    refreshKpiCards();
    refreshTableFromDb();
    refreshChannelCards();
}

void MonitorPage::refreshModelOptions() {
    if (!db_ || !db_->isOpen() || !modelCombo_) return;

    const QString prevText = modelCombo_->currentText().trimmed();
    QStringList orderedModels;
    QSet<QString> seen;

    const QVector<Channel> channels = db_->listChannels(false); // 已按 priority DESC, id ASC 排序
    // 优先把“已启用渠道”配置的模型排在前面，再补充未启用渠道的模型
    for (int pass = 0; pass < 2; ++pass) {
        const bool wantEnabled = (pass == 0);
        for (const Channel& ch : channels) {
            if (ch.enabled != wantEnabled) continue;
            for (const QString& m : ch.models) {
                const QString tm = m.trimmed();
                if (!tm.isEmpty() && !seen.contains(tm)) {
                    seen.insert(tm);
                    orderedModels.append(tm);
                }
            }
        }
    }

    // 同时补充模型单价表中出现但渠道列表未列出的模型名
    for (const ModelPrice& mp : db_->listModelPrices(0)) {
        const QString tm = mp.modelName.trimmed();
        if (!tm.isEmpty() && !seen.contains(tm)) {
            seen.insert(tm);
            orderedModels.append(tm);
        }
    }

    if (orderedModels.isEmpty()) {
        orderedModels.append(QStringLiteral("mock-gpt-4o"));
    }

    modelCombo_->blockSignals(true);
    modelCombo_->clear();
    modelCombo_->addItems(orderedModels);
    if (!prevText.isEmpty()) {
        const int idx = modelCombo_->findText(prevText);
        if (idx >= 0) {
            modelCombo_->setCurrentIndex(idx);
        } else {
            modelCombo_->setEditText(prevText);
        }
    } else {
        modelCombo_->setCurrentIndex(0);
    }
    modelCombo_->blockSignals(false);
}

void MonitorPage::refreshKpiCards() {
    if (!db_ || !db_->isOpen()) return;
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    const QVector<UsageDailyRow> rows = db_->queryUsageDaily(today, today, 0);

    qint64 totalReqs = 0, successReqs = 0, totalTokens = 0;
    double totalCost = 0.0;
    for (const auto& r : rows) {
        totalReqs += r.requestCount;
        successReqs += r.successCount;
        totalTokens += r.totalTokens;
        totalCost += r.totalCostUsd;
    }

    kpiTodayReqs_->setText(QString::number(totalReqs));
    const double rate = totalReqs > 0 ? (static_cast<double>(successReqs) * 100.0 / static_cast<double>(totalReqs)) : 100.0;
    kpiSuccessRate_->setText(QStringLiteral("%1%").arg(QString::number(rate, 'f', 1)));
    kpiTodayTokens_->setText(QString::number(totalTokens));
    kpiTodayCost_->setText(QStringLiteral("$%1").arg(QString::number(totalCost, 'f', 5)));
}

void MonitorPage::appendOrReloadRow(const RequestLog& log, bool prepend) {
    const int row = prepend ? 0 : logTable_->rowCount();
    logTable_->insertRow(row);

    auto setItem = [&](int col, const QString& text, Qt::Alignment align = Qt::AlignVCenter | Qt::AlignLeft) {
        auto* item = new QTableWidgetItem(text);
        item->setTextAlignment(align);
        if (col == 0) {
            item->setData(Qt::UserRole, log.id);
        }
        logTable_->setItem(row, col, item);
        return item;
    };

    setItem(0, log.createdAt);
    setItem(1, log.channelName);
    setItem(2, log.modelName);

    auto* statusItem = setItem(3, QString::number(log.statusCode), Qt::AlignCenter);
    if (log.success) {
        statusItem->setForeground(QColor(QStringLiteral("#15803D")));
    } else if (log.statusCode == 429) {
        statusItem->setForeground(QColor(QStringLiteral("#D97706")));
    } else {
        statusItem->setForeground(QColor(QStringLiteral("#E11D48")));
    }

    const QString srcTag = (log.tokenSource == QLatin1String("usage")) ? QStringLiteral("usage")
                           : (log.tokenSource == QLatin1String("estimated") ? QStringLiteral("估算") : QStringLiteral("-"));
    setItem(4, QStringLiteral("%1 (%2)").arg(log.totalTokens).arg(srcTag), Qt::AlignVCenter | Qt::AlignRight);
    setItem(5, QString::number(log.costUsd, 'f', 6), Qt::AlignVCenter | Qt::AlignRight);
    setItem(6, QStringLiteral("%1 ms").arg(log.latencyMs), Qt::AlignVCenter | Qt::AlignRight);

    QString modeTag = log.isStream ? QStringLiteral("流式") : QStringLiteral("普通");
    if (log.isDegraded) modeTag += QStringLiteral("·降级");
    if (log.retryCount > 0) modeTag += QStringLiteral("·重%1").arg(log.retryCount);
    setItem(7, modeTag, Qt::AlignCenter);

    const QString summary = log.success ? log.inputSummary
                                        : (log.errorMessage.isEmpty() ? log.inputSummary : QStringLiteral("[错误] ") + log.errorMessage);
    setItem(8, summary);
}

void MonitorPage::refreshTableFromDb() {
    if (!db_ || !db_->isOpen()) return;
    const int successFilter = statusFilterCombo_->currentData().toInt();
    const QString keyword = keywordFilterEdit_->text();
    const QVector<RequestLog> logs = db_->listRequestLogs(150, 0, successFilter, keyword);

    logTable_->setRowCount(0);
    for (const RequestLog& l : logs) {
        appendOrReloadRow(l, false);
    }
}

void MonitorPage::onNewRequestLogged(const RequestLog& log) {
    refreshKpiCards();

    const int successFilter = statusFilterCombo_->currentData().toInt();
    const QString kw = keywordFilterEdit_->text().trimmed();
    const bool matchesFilter = (successFilter == -1 || (successFilter == 1) == log.success) &&
                               (kw.isEmpty() || log.modelName.contains(kw, Qt::CaseInsensitive) ||
                                log.channelName.contains(kw, Qt::CaseInsensitive) ||
                                log.inputSummary.contains(kw, Qt::CaseInsensitive) ||
                                log.errorMessage.contains(kw, Qt::CaseInsensitive));
    if (matchesFilter) {
        appendOrReloadRow(log, true);
        while (logTable_->rowCount() > 200) {
            logTable_->removeRow(logTable_->rowCount() - 1);
        }
    }
    refreshChannelCards();
}

void MonitorPage::refreshChannelCards() {
    if (!server_) return;

    const TokenBucketSnapshot gb = server_->globalBucketSnapshot();
    globalBucketLabel_->setText(
        QStringLiteral("全局令牌桶：%1 / %2（速率 %3/s · 放行 %4 · 排队 %5 · 拒绝 %6）")
            .arg(QString::number(gb.availableTokens, 'f', 1))
            .arg(QString::number(gb.capacity, 'f', 0))
            .arg(QString::number(gb.refillRatePerSec, 'f', 1))
            .arg(gb.totalAllowed)
            .arg(gb.totalQueued)
            .arg(gb.totalRejected));

    // 清理旧卡片
    while (cardsLayout_->count() > 1) {
        QLayoutItem* item = cardsLayout_->takeAt(0);
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }

    const QVector<ChannelRuntimeCard> cards = server_->channelRuntimeCards();
    if (cards.isEmpty()) {
        auto* emptyLbl = new QLabel(QStringLiteral("暂无配置渠道，当前请求将走内置模拟降级后端。"), cardsContainer_);
        emptyLbl->setWordWrap(true);
        emptyLbl->setProperty("class", "MutedText");
        cardsLayout_->insertWidget(0, emptyLbl);
        return;
    }

    int insertIdx = 0;
    for (const ChannelRuntimeCard& c : cards) {
        auto* box = new QFrame(cardsContainer_);
        box->setProperty("class", "SubCard");
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(6);

        auto* top = new QHBoxLayout();
        auto* nameLbl = new QLabel(c.name, box);
        nameLbl->setStyleSheet(QStringLiteral("font-weight: 700; font-size: 13px;"));
        top->addWidget(nameLbl);
        top->addStretch();

        QString badgeText = QStringLiteral("健康");
        QString badgeCls = QStringLiteral("BadgeSuccess");
        if (c.healthStatus == QLatin1String("disabled")) {
            badgeText = QStringLiteral("已禁用");
            badgeCls = QStringLiteral("BadgeNeutral");
        } else if (c.healthStatus == QLatin1String("cooldown")) {
            badgeText = QStringLiteral("冷却 %1s").arg(c.cooldownRemainingSec);
            badgeCls = QStringLiteral("BadgeDanger");
        } else if (c.healthStatus == QLatin1String("degraded")) {
            badgeText = QStringLiteral("模拟降级");
            badgeCls = QStringLiteral("BadgeWarning");
        }
        auto* badge = new QLabel(badgeText, box);
        badge->setProperty("class", badgeCls);
        top->addWidget(badge);
        v->addLayout(top);

        auto* urlLbl = new QLabel(QStringLiteral("%1  |  密钥: %2").arg(c.baseUrl, c.keyMask), box);
        urlLbl->setProperty("class", "MutedText");
        v->addWidget(urlLbl);

        auto* bar = new QProgressBar(box);
        const int cap = std::max(1, static_cast<int>(std::round(c.bucket.capacity)));
        const int avail = std::clamp(static_cast<int>(std::round(c.bucket.availableTokens)), 0, cap);
        bar->setRange(0, cap);
        bar->setValue(avail);
        bar->setTextVisible(false);
        bar->setFixedHeight(8);
        v->addWidget(bar);

        auto* statLbl = new QLabel(
            QStringLiteral("令牌 %1/%2 (%3/s)  ·  成功 %4 / 失败 %5  ·  均耗 %6ms")
                .arg(QString::number(c.bucket.availableTokens, 'f', 1))
                .arg(cap)
                .arg(QString::number(c.bucket.refillRatePerSec, 'f', 1))
                .arg(c.sessionSuccess)
                .arg(c.sessionFailure)
                .arg(QString::number(c.avgLatencyMs, 'f', 0)),
            box);
        statLbl->setProperty("class", "MutedText");
        v->addWidget(statLbl);

        cardsLayout_->insertWidget(insertIdx++, box);
    }
}

void MonitorPage::onQuickSendClicked() {
    if (!server_ || !server_->isRunning()) {
        QMessageBox::warning(this, QStringLiteral("网关未启动"), QStringLiteral("请先点击顶部“启动网关”按钮监听本地端口。"));
        return;
    }

    const GatewayConfig cfg = server_->currentConfig();
    const QString urlStr = QStringLiteral("http://%1:%2/v1/chat/completions")
                               .arg(cfg.bindHost == QLatin1String("0.0.0.0") ? QStringLiteral("127.0.0.1") : cfg.bindHost)
                               .arg(cfg.listenPort);

    QJsonObject msg;
    msg.insert(QStringLiteral("role"), QStringLiteral("user"));
    msg.insert(QStringLiteral("content"), promptInput_->text().trimmed());
    QJsonArray msgs;
    msgs.append(msg);

    QJsonObject payload;
    payload.insert(QStringLiteral("model"), modelCombo_->currentText().trimmed());
    payload.insert(QStringLiteral("stream"), streamCheck_->isChecked());
    payload.insert(QStringLiteral("messages"), msgs);

    sendBtn_->setEnabled(false);
    benchSummaryLabel_->setText(QStringLiteral("正在异步发送测试请求至 %1 ...（界面保持流畅可操作）").arg(urlStr));

    auto* nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(urlStr)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply* reply = nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));

    connect(reply, &QNetworkReply::finished, this, [this, nam, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        nam->deleteLater();
        sendBtn_->setEnabled(true);

        if (code >= 200 && code < 300) {
            benchSummaryLabel_->setText(
                QStringLiteral("测试调用成功（HTTP %1，响应字节 %2 B）— 已实时落库并更新流水表，双击首行可查看完整回包摘要。")
                    .arg(code)
                    .arg(body.size()));
        } else {
            benchSummaryLabel_->setText(
                QStringLiteral("测试调用返回 HTTP %1：%2（已记录到流水表，双击首行查看详情）")
                    .arg(code)
                    .arg(body.isEmpty() ? errStr : QString::fromUtf8(body.left(120))));
        }
    });
}

void MonitorPage::onBenchmarkClicked() {
    if (!server_ || !server_->isRunning()) {
        QMessageBox::warning(this, QStringLiteral("网关未启动"), QStringLiteral("请先启动网关后再执行并发压测。"));
        return;
    }
    if (loadTester_->isRunning()) {
        loadTester_->cancel();
        return;
    }

    const GatewayConfig cfg = server_->currentConfig();
    const QString host = (cfg.bindHost == QLatin1String("0.0.0.0")) ? QStringLiteral("127.0.0.1") : cfg.bindHost;
    benchBtn_->setText(QStringLiteral("停止压测"));
    benchSummaryLabel_->setText(QStringLiteral("正在启动 50 并发压测（共 50 个并发请求）..."));
    loadTester_->startBenchmark(host, cfg.listenPort, modelCombo_->currentText().trimmed(), 50, 50, false);
}

void MonitorPage::onBenchmarkProgress(int done, int total) {
    benchSummaryLabel_->setText(QStringLiteral("50 并发压测进行中：%1 / %2 ...").arg(done).arg(total));
}

void MonitorPage::onBenchmarkFinished(const BenchmarkResult& r) {
    benchBtn_->setText(QStringLiteral("50 并发压测"));
    benchSummaryLabel_->setText(
        QStringLiteral("50 并发压测完成 | 总耗时 %1 ms | 吞吐 %2 req/s | 成功 %3 / 限流(429) %4 / 错误 %5 | 延迟 均值 %6ms · P50 %7ms · P95 %8ms · P99 %9ms")
            .arg(r.elapsedMs)
            .arg(QString::number(r.qps, 'f', 1))
            .arg(r.successCount)
            .arg(r.rateLimitedCount)
            .arg(r.errorCount)
            .arg(QString::number(r.avgLatencyMs, 'f', 1))
            .arg(r.p50LatencyMs)
            .arg(r.p95LatencyMs)
            .arg(r.p99LatencyMs));
    refreshAll();
}

void MonitorPage::onTableRowDoubleClicked(int row, int) {
    if (!db_ || row < 0) return;
    QTableWidgetItem* first = logTable_->item(row, 0);
    if (!first) return;
    const qint64 id = first->data(Qt::UserRole).toLongLong();
    RequestLog log;
    if (db_->getRequestLogById(id, log)) {
        RequestDetailDialog dlg(log, this);
        dlg.exec();
    }
}

} // namespace sub2api
