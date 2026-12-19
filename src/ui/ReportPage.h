#pragma once

#include "db/DatabaseManager.h"
#include "ui/ThemeManager.h"

#include <QWidget>

class QChartView;
class QComboBox;
class QDateEdit;
class QLabel;
class QTableWidget;

namespace sub2api {

// 用量与费用报表看板：日期区间选择 + Qt Charts 折线图与柱状图 + 可排序明细表 + CSV 导出 + 日志分批清理
class ReportPage : public QWidget {
    Q_OBJECT
public:
    explicit ReportPage(DatabaseManager* db, QWidget* parent = nullptr);

public slots:
    void refreshReport();
    void setChartTheme(AppTheme theme);

private slots:
    void onQuickRangeToday();
    void onQuickRange7Days();
    void onQuickRange30Days();
    void onExportCsv();
    void onPurgeLogs();

private:
    void setupUi();
    void reloadChannelFilter();
    void rebuildLineChart(const QVector<DailyTrendPoint>& points);
    void rebuildBarChart(const QVector<GroupedUsageStat>& groups);

    DatabaseManager* db_ = nullptr;
    AppTheme currentTheme_ = AppTheme::Light;

    QDateEdit* fromDateEdit_ = nullptr;
    QDateEdit* toDateEdit_ = nullptr;
    QComboBox* channelFilterCombo_ = nullptr;
    QComboBox* lineMetricCombo_ = nullptr;
    QComboBox* barGroupCombo_ = nullptr;

    QLabel* sumReqsLabel_ = nullptr;
    QLabel* sumTokensLabel_ = nullptr;
    QLabel* sumCostLabel_ = nullptr;
    QLabel* sumFailRateLabel_ = nullptr;

    QChartView* lineChartView_ = nullptr;
    QChartView* barChartView_ = nullptr;
    QTableWidget* reportTable_ = nullptr;
};

} // namespace sub2api
