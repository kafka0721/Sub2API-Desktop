#pragma once

#include "core/Models.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"
#include "gateway/LoadTester.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTableWidget;
class QTimer;
class QVBoxLayout;

namespace sub2api {

// 主界面：顶部 KPI 卡片 + 快捷测试/50并发压测栏 + 左侧实时请求流水表 + 右侧渠道状态卡片
class MonitorPage : public QWidget {
    Q_OBJECT
public:
    MonitorPage(DatabaseManager* db, GatewayServer* server, QWidget* parent = nullptr);

public slots:
    void refreshAll();
    void onNewRequestLogged(const sub2api::RequestLog& log);
    void refreshChannelCards();
    void refreshModelOptions();

private slots:
    void onQuickSendClicked();
    void onBenchmarkClicked();
    void onBenchmarkProgress(int done, int total);
    void onBenchmarkFinished(const sub2api::BenchmarkResult& result);
    void onTableRowDoubleClicked(int row, int column);
    void refreshTableFromDb();

private:
    void setupUi();
    void appendOrReloadRow(const RequestLog& log, bool prepend);
    void refreshKpiCards();

    DatabaseManager* db_ = nullptr;
    GatewayServer* server_ = nullptr;
    LoadTester* loadTester_ = nullptr;
    QTimer* cardRefreshTimer_ = nullptr;

    // 顶部 KPI 卡片
    QLabel* kpiTodayReqs_ = nullptr;
    QLabel* kpiSuccessRate_ = nullptr;
    QLabel* kpiTodayTokens_ = nullptr;
    QLabel* kpiTodayCost_ = nullptr;

    // 快捷请求与并发压测栏
    QLineEdit* promptInput_ = nullptr;
    QComboBox* modelCombo_ = nullptr;
    QCheckBox* streamCheck_ = nullptr;
    QPushButton* sendBtn_ = nullptr;
    QPushButton* benchBtn_ = nullptr;
    QLabel* benchSummaryLabel_ = nullptr;

    // 筛选与实时请求流水表
    QComboBox* statusFilterCombo_ = nullptr;
    QLineEdit* keywordFilterEdit_ = nullptr;
    QTableWidget* logTable_ = nullptr;

    // 右侧渠道状态卡片容器
    QLabel* globalBucketLabel_ = nullptr;
    QWidget* cardsContainer_ = nullptr;
    QVBoxLayout* cardsLayout_ = nullptr;
};

} // namespace sub2api
