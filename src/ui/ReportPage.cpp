#include "ui/ReportPage.h"

#include <QComboBox>
#include <QDate>
#include <QDateEdit>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtCharts/QBarCategoryAxis>
#include <QtCharts/QBarSeries>
#include <QtCharts/QBarSet>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>
#include <algorithm>

namespace sub2api {

namespace {

// 支持数值正确排序的表格项
class NumericTableItem : public QTableWidgetItem {
public:
    NumericTableItem(const QString& text, double sortVal)
        : QTableWidgetItem(text), sortVal_(sortVal) {}

    bool operator<(const QTableWidgetItem& other) const override {
        const auto* o = dynamic_cast<const NumericTableItem*>(&other);
        if (o) return sortVal_ < o->sortVal_;
        return QTableWidgetItem::operator<(other);
    }

private:
    double sortVal_ = 0.0;
};

} // namespace

ReportPage::ReportPage(DatabaseManager* db, QWidget* parent)
    : QWidget(parent), db_(db) {
    setupUi();
    refreshReport();
}

void ReportPage::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(14);

    // 1. 顶部筛选与工具栏卡片
    auto* filterCard = new QFrame(this);
    filterCard->setProperty("class", "Card");
    auto* fLay = new QHBoxLayout(filterCard);
    fLay->setContentsMargins(14, 10, 14, 10);
    fLay->setSpacing(8);

    fromDateEdit_ = new QDateEdit(QDate::currentDate().addDays(-6), filterCard);
    fromDateEdit_->setCalendarPopup(true);
    fromDateEdit_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    toDateEdit_ = new QDateEdit(QDate::currentDate(), filterCard);
    toDateEdit_->setCalendarPopup(true);
    toDateEdit_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    auto* todayBtn = new QPushButton(QStringLiteral("今天"), filterCard);
    auto* d7Btn = new QPushButton(QStringLiteral("近 7 天"), filterCard);
    auto* d30Btn = new QPushButton(QStringLiteral("近 30 天"), filterCard);

    channelFilterCombo_ = new QComboBox(filterCard);
    channelFilterCombo_->setMinimumWidth(145);

    auto* queryBtn = new QPushButton(QStringLiteral("查询"), filterCard);
    queryBtn->setProperty("class", "PrimaryButton");

    auto* exportBtn = new QPushButton(QStringLiteral("导出 CSV"), filterCard);
    exportBtn->setProperty("class", "SoftButton");

    auto* purgeBtn = new QPushButton(QStringLiteral("清理旧日志"), filterCard);

    fLay->addWidget(new QLabel(QStringLiteral("区间:"), filterCard));
    fLay->addWidget(fromDateEdit_);
    fLay->addWidget(new QLabel(QStringLiteral("至"), filterCard));
    fLay->addWidget(toDateEdit_);
    fLay->addWidget(todayBtn);
    fLay->addWidget(d7Btn);
    fLay->addWidget(d30Btn);
    fLay->addWidget(new QLabel(QStringLiteral("渠道:"), filterCard));
    fLay->addWidget(channelFilterCombo_);
    fLay->addWidget(queryBtn);
    fLay->addStretch();
    fLay->addWidget(exportBtn);
    fLay->addWidget(purgeBtn);
    root->addWidget(filterCard);

    // 2. 汇总 KPI 卡片行
    auto* kpiRow = new QHBoxLayout();
    kpiRow->setSpacing(12);
    auto addKpi = [&](const QString& label, QLabel*& valLbl) {
        auto* c = new QFrame(this);
        c->setProperty("class", "Card");
        auto* v = new QVBoxLayout(c);
        v->setContentsMargins(16, 12, 16, 12);
        auto* l = new QLabel(label, c);
        l->setProperty("class", "KpiLabel");
        valLbl = new QLabel(QStringLiteral("0"), c);
        valLbl->setProperty("class", "KpiValue");
        v->addWidget(l);
        v->addWidget(valLbl);
        kpiRow->addWidget(c, 1);
    };
    addKpi(QStringLiteral("区间调用总次数"), sumReqsLabel_);
    addKpi(QStringLiteral("区间总 Token 量"), sumTokensLabel_);
    addKpi(QStringLiteral("区间估算总费用"), sumCostLabel_);
    addKpi(QStringLiteral("区间平均失败率"), sumFailRateLabel_);
    root->addLayout(kpiRow);

    // 3. 双图表区（Qt Charts：左侧趋势折线图 + 右侧渠道/模型对比柱状图）
    auto* chartsRow = new QHBoxLayout();
    chartsRow->setSpacing(12);

    auto* lineCard = new QFrame(this);
    lineCard->setProperty("class", "Card");
    auto* lineLay = new QVBoxLayout(lineCard);
    lineLay->setContentsMargins(12, 10, 12, 10);
    auto* lineTop = new QHBoxLayout();
    auto* lineTitle = new QLabel(QStringLiteral("每日趋势折线图"), lineCard);
    lineTitle->setProperty("class", "CardTitle");
    lineMetricCombo_ = new QComboBox(lineCard);
    lineMetricCombo_->addItem(QStringLiteral("调用次数 (次)"), 0);
    lineMetricCombo_->addItem(QStringLiteral("总 Token 量"), 1);
    lineMetricCombo_->addItem(QStringLiteral("估算费用 (USD)"), 2);
    lineTop->addWidget(lineTitle);
    lineTop->addStretch();
    lineTop->addWidget(lineMetricCombo_);
    lineLay->addLayout(lineTop);

    lineChartView_ = new QChartView(lineCard);
    lineChartView_->setRenderHint(QPainter::Antialiasing);
    lineChartView_->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    lineChartView_->setMinimumHeight(230);
    lineLay->addWidget(lineChartView_, 1);

    auto* barCard = new QFrame(this);
    barCard->setProperty("class", "Card");
    auto* barLay = new QVBoxLayout(barCard);
    barLay->setContentsMargins(12, 10, 12, 10);
    auto* barTop = new QHBoxLayout();
    auto* barTitle = new QLabel(QStringLiteral("分组对比柱状图"), barCard);
    barTitle->setProperty("class", "CardTitle");
    barGroupCombo_ = new QComboBox(barCard);
    barGroupCombo_->addItem(QStringLiteral("按渠道对比"), 0);
    barGroupCombo_->addItem(QStringLiteral("按模型对比"), 1);
    barTop->addWidget(barTitle);
    barTop->addStretch();
    barTop->addWidget(barGroupCombo_);
    barLay->addLayout(barTop);

    barChartView_ = new QChartView(barCard);
    barChartView_->setRenderHint(QPainter::Antialiasing);
    barChartView_->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    barChartView_->setMinimumHeight(230);
    barLay->addWidget(barChartView_, 1);

    chartsRow->addWidget(lineCard, 1);
    chartsRow->addWidget(barCard, 1);
    root->addLayout(chartsRow, 2);

    // 4. 可排序日聚合明细表
    auto* tableCard = new QFrame(this);
    tableCard->setProperty("class", "Card");
    auto* tLay = new QVBoxLayout(tableCard);
    tLay->setContentsMargins(14, 12, 14, 12);
    auto* tTitle = new QLabel(QStringLiteral("日用量与费用明细表（点击表头可按任意列排序，来源于 usage_daily 长期聚合表）"), tableCard);
    tTitle->setProperty("class", "CardTitle");
    tLay->addWidget(tTitle);

    reportTable_ = new QTableWidget(0, 9, tableCard);
    reportTable_->setHorizontalHeaderLabels({
        QStringLiteral("日期"), QStringLiteral("渠道"), QStringLiteral("模型"),
        QStringLiteral("调用次数"), QStringLiteral("失败次数"), QStringLiteral("失败率(%)"),
        QStringLiteral("输入/输出 Token"), QStringLiteral("总 Token"), QStringLiteral("估算费用($)")
    });
    reportTable_->setAlternatingRowColors(true);
    reportTable_->setSortingEnabled(true);
    reportTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    reportTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    reportTable_->verticalHeader()->setVisible(false);
    reportTable_->horizontalHeader()->setStretchLastSection(true);
    reportTable_->setColumnWidth(0, 100);
    reportTable_->setColumnWidth(1, 155);
    reportTable_->setColumnWidth(2, 140);
    reportTable_->setColumnWidth(3, 85);
    reportTable_->setColumnWidth(4, 85);
    reportTable_->setColumnWidth(5, 90);
    reportTable_->setColumnWidth(6, 145);
    reportTable_->setColumnWidth(7, 100);
    tLay->addWidget(reportTable_, 1);
    root->addWidget(tableCard, 2);

    connect(todayBtn, &QPushButton::clicked, this, &ReportPage::onQuickRangeToday);
    connect(d7Btn, &QPushButton::clicked, this, &ReportPage::onQuickRange7Days);
    connect(d30Btn, &QPushButton::clicked, this, &ReportPage::onQuickRange30Days);
    connect(queryBtn, &QPushButton::clicked, this, &ReportPage::refreshReport);
    connect(exportBtn, &QPushButton::clicked, this, &ReportPage::onExportCsv);
    connect(purgeBtn, &QPushButton::clicked, this, &ReportPage::onPurgeLogs);
    connect(lineMetricCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ReportPage::refreshReport);
    connect(barGroupCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ReportPage::refreshReport);
}

void ReportPage::reloadChannelFilter() {
    const qint64 prev = channelFilterCombo_->currentData().toLongLong();
    channelFilterCombo_->blockSignals(true);
    channelFilterCombo_->clear();
    channelFilterCombo_->addItem(QStringLiteral("全部渠道"), 0);
    if (db_ && db_->isOpen()) {
        for (const Channel& c : db_->listChannels(false)) {
            channelFilterCombo_->addItem(c.name, c.id);
        }
    }
    const int idx = channelFilterCombo_->findData(prev);
    channelFilterCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
    channelFilterCombo_->blockSignals(false);
}

void ReportPage::setChartTheme(AppTheme theme) {
    currentTheme_ = theme;
    refreshReport();
}

void ReportPage::refreshReport() {
    if (!db_ || !db_->isOpen()) return;
    reloadChannelFilter();

    const QString fromStr = fromDateEdit_->date().toString(Qt::ISODate);
    const QString toStr = toDateEdit_->date().toString(Qt::ISODate);
    const qint64 chFilter = channelFilterCombo_->currentData().toLongLong();

    const QVector<UsageDailyRow> rows = db_->queryUsageDaily(fromStr, toStr, chFilter);
    qint64 totalReqs = 0, totalFail = 0, totalTokens = 0;
    double totalCost = 0.0;

    reportTable_->setSortingEnabled(false);
    reportTable_->setRowCount(0);
    for (const UsageDailyRow& r : rows) {
        totalReqs += r.requestCount;
        totalFail += r.failureCount;
        totalTokens += r.totalTokens;
        totalCost += r.totalCostUsd;

        const int row = reportTable_->rowCount();
        reportTable_->insertRow(row);
        reportTable_->setItem(row, 0, new QTableWidgetItem(r.statDate));
        reportTable_->setItem(row, 1, new QTableWidgetItem(r.channelName));
        reportTable_->setItem(row, 2, new QTableWidgetItem(r.modelName));

        auto* reqIt = new NumericTableItem(QString::number(r.requestCount), static_cast<double>(r.requestCount));
        reqIt->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        reportTable_->setItem(row, 3, reqIt);

        auto* failIt = new NumericTableItem(QString::number(r.failureCount), static_cast<double>(r.failureCount));
        failIt->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        reportTable_->setItem(row, 4, failIt);

        auto* rateIt = new NumericTableItem(QString::number(r.failureRate(), 'f', 2), r.failureRate());
        rateIt->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        reportTable_->setItem(row, 5, rateIt);

        auto* ioIt = new NumericTableItem(
            QStringLiteral("%1 / %2").arg(r.promptTokens).arg(r.completionTokens),
            static_cast<double>(r.promptTokens + r.completionTokens));
        ioIt->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        reportTable_->setItem(row, 6, ioIt);

        auto* tokIt = new NumericTableItem(QString::number(r.totalTokens), static_cast<double>(r.totalTokens));
        tokIt->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        reportTable_->setItem(row, 7, tokIt);

        auto* costIt = new NumericTableItem(QString::number(r.totalCostUsd, 'f', 6), r.totalCostUsd);
        costIt->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        reportTable_->setItem(row, 8, costIt);
    }
    reportTable_->setSortingEnabled(true);

    sumReqsLabel_->setText(QString::number(totalReqs));
    sumTokensLabel_->setText(QString::number(totalTokens));
    sumCostLabel_->setText(QStringLiteral("$%1").arg(QString::number(totalCost, 'f', 5)));
    const double failRate = totalReqs > 0 ? (static_cast<double>(totalFail) * 100.0 / static_cast<double>(totalReqs)) : 0.0;
    sumFailRateLabel_->setText(QStringLiteral("%1%").arg(QString::number(failRate, 'f', 2)));

    rebuildLineChart(db_->queryDailyTrends(fromStr, toStr));
    rebuildBarChart(db_->queryGroupedUsage(fromStr, toStr, barGroupCombo_->currentData().toInt() == 1));
}

void ReportPage::rebuildLineChart(const QVector<DailyTrendPoint>& points) {
    auto* chart = new QChart();
    const bool dark = (currentTheme_ == AppTheme::Dark);
    chart->setBackgroundVisible(false);
    chart->setMargins(QMargins(4, 4, 4, 4));
    chart->legend()->setVisible(true);
    chart->legend()->setAlignment(Qt::AlignBottom);
    chart->legend()->setLabelColor(dark ? QColor("#CBD5E1") : QColor("#334155"));

    const int metric = lineMetricCombo_->currentData().toInt();
    auto* series = new QLineSeries(chart);
    series->setColor(QColor(QStringLiteral("#0D9488")));
    QPen pen = series->pen();
    pen.setWidth(2);
    series->setPen(pen);
    series->setPointsVisible(true);

    QString yTitle;
    if (metric == 0) {
        series->setName(QStringLiteral("日调用次数"));
        yTitle = QStringLiteral("次");
    } else if (metric == 1) {
        series->setName(QStringLiteral("日总 Token"));
        yTitle = QStringLiteral("Tokens");
    } else {
        series->setName(QStringLiteral("日估算费用 (USD)"));
        yTitle = QStringLiteral("USD ($)");
    }

    QStringList categories;
    double maxVal = 1.0;
    for (int i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        categories.append(p.statDate.mid(5)); // MM-DD
        double val = (metric == 0) ? static_cast<double>(p.requestCount)
                     : (metric == 1 ? static_cast<double>(p.totalTokens) : p.totalCostUsd);
        series->append(i, val);
        maxVal = std::max(maxVal, val);
    }

    chart->addSeries(series);

    auto* axisX = new QBarCategoryAxis(chart);
    axisX->append(categories.isEmpty() ? QStringList{QStringLiteral("暂无数据")} : categories);
    axisX->setLabelsColor(dark ? QColor("#94A3B8") : QColor("#475569"));
    axisX->setGridLineColor(dark ? QColor("#334155") : QColor("#E2E8F0"));
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    auto* axisY = new QValueAxis(chart);
    axisY->setTitleText(yTitle);
    axisY->setTitleBrush(dark ? QColor("#94A3B8") : QColor("#475569"));
    axisY->setLabelsColor(dark ? QColor("#94A3B8") : QColor("#475569"));
    axisY->setGridLineColor(dark ? QColor("#334155") : QColor("#E2E8F0"));
    axisY->setRange(0.0, maxVal * 1.2);
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);

    QChart* old = lineChartView_->chart();
    lineChartView_->setChart(chart);
    if (old) old->deleteLater();
}

void ReportPage::rebuildBarChart(const QVector<GroupedUsageStat>& groups) {
    auto* chart = new QChart();
    const bool dark = (currentTheme_ == AppTheme::Dark);
    chart->setBackgroundVisible(false);
    chart->setMargins(QMargins(4, 4, 4, 4));
    chart->legend()->setVisible(true);
    chart->legend()->setAlignment(Qt::AlignBottom);
    chart->legend()->setLabelColor(dark ? QColor("#CBD5E1") : QColor("#334155"));

    auto* okSet = new QBarSet(QStringLiteral("成功次数"));
    okSet->setColor(QColor(QStringLiteral("#0D9488")));
    auto* failSet = new QBarSet(QStringLiteral("失败次数"));
    failSet->setColor(QColor(QStringLiteral("#F43F5E")));

    QStringList cats;
    double maxVal = 1.0;
    const int limit = std::min(static_cast<int>(groups.size()), 8);
    for (int i = 0; i < limit; ++i) {
        const auto& g = groups[i];
        QString label = g.groupName;
        if (label.size() > 14) label = label.left(13) + QStringLiteral("…");
        cats.append(label);
        const qint64 okCnt = std::max<qint64>(0, g.requestCount - g.failureCount);
        *okSet << static_cast<double>(okCnt);
        *failSet << static_cast<double>(g.failureCount);
        maxVal = std::max(maxVal, static_cast<double>(std::max(okCnt, g.failureCount)));
    }

    auto* series = new QBarSeries(chart);
    series->append(okSet);
    series->append(failSet);
    chart->addSeries(series);

    auto* axisX = new QBarCategoryAxis(chart);
    axisX->append(cats.isEmpty() ? QStringList{QStringLiteral("暂无数据")} : cats);
    axisX->setLabelsColor(dark ? QColor("#94A3B8") : QColor("#475569"));
    axisX->setGridLineColor(dark ? QColor("#334155") : QColor("#E2E8F0"));
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    auto* axisY = new QValueAxis(chart);
    axisY->setTitleText(QStringLiteral("次数"));
    axisY->setTitleBrush(dark ? QColor("#94A3B8") : QColor("#475569"));
    axisY->setLabelsColor(dark ? QColor("#94A3B8") : QColor("#475569"));
    axisY->setGridLineColor(dark ? QColor("#334155") : QColor("#E2E8F0"));
    axisY->setRange(0.0, maxVal * 1.25);
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);

    QChart* old = barChartView_->chart();
    barChartView_->setChart(chart);
    if (old) old->deleteLater();
}

void ReportPage::onQuickRangeToday() {
    const QDate today = QDate::currentDate();
    fromDateEdit_->setDate(today);
    toDateEdit_->setDate(today);
    refreshReport();
}

void ReportPage::onQuickRange7Days() {
    const QDate today = QDate::currentDate();
    fromDateEdit_->setDate(today.addDays(-6));
    toDateEdit_->setDate(today);
    refreshReport();
}

void ReportPage::onQuickRange30Days() {
    const QDate today = QDate::currentDate();
    fromDateEdit_->setDate(today.addDays(-29));
    toDateEdit_->setDate(today);
    refreshReport();
}

void ReportPage::onExportCsv() {
    const QString defaultName = QStringLiteral("sub2api_usage_%1_to_%2.csv")
                                    .arg(fromDateEdit_->date().toString(Qt::ISODate),
                                         toDateEdit_->date().toString(Qt::ISODate));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出用量计费 CSV 报表"), defaultName, QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) return;

    QString err;
    if (db_->exportUsageReportCsv(path,
                                  fromDateEdit_->date().toString(Qt::ISODate),
                                  toDateEdit_->date().toString(Qt::ISODate),
                                  channelFilterCombo_->currentData().toLongLong(),
                                  err)) {
        QMessageBox::information(this, QStringLiteral("导出成功"),
                                 QStringLiteral("报表已导出（UTF-8 BOM 编码，可直接用 Excel 打开）：\n%1").arg(path));
    } else {
        QMessageBox::critical(this, QStringLiteral("导出失败"), err);
    }
}

void ReportPage::onPurgeLogs() {
    bool ok = false;
    const int days = QInputDialog::getInt(
        this,
        QStringLiteral("分批清理历史原始日志"),
        QStringLiteral("保留最近多少天的 request_log 原始明细？（日聚合表 usage_daily 将永久保留）"),
        7, 0, 365, 1, &ok);
    if (!ok) return;

    int deleted = 0;
    QString err;
    if (db_->purgeOldRequestLogsInBatches(days, 500, deleted, err)) {
        QMessageBox::information(this, QStringLiteral("清理完成"),
                                 QStringLiteral("已按 500 条/事务分批清理 %1 条历史原始请求日志，日聚合报表数据未受影响。").arg(deleted));
    } else {
        QMessageBox::critical(this, QStringLiteral("清理失败"), err);
    }
}

} // namespace sub2api
