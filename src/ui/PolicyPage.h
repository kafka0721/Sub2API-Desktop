#pragma once

#include "core/Models.h"
#include "db/DatabaseManager.h"
#include "gateway/GatewayServer.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace sub2api {

// 限流、路由、重试与降级策略配置页
class PolicyPage : public QWidget {
    Q_OBJECT
public:
    PolicyPage(DatabaseManager* db, GatewayServer* server, QWidget* parent = nullptr);

public slots:
    void reloadFromDb();

signals:
    void configApplied(const sub2api::GatewayConfig& config, bool portChanged);

private slots:
    void onSaveAndApply();
    void onRouteStrategyChanged();

private:
    void setupUi();

    DatabaseManager* db_ = nullptr;
    GatewayServer* server_ = nullptr;

    // 网关与路由
    QLineEdit* bindHostEdit_ = nullptr;
    QSpinBox* portSpin_ = nullptr;
    QSpinBox* threadsSpin_ = nullptr;
    QComboBox* strategyCombo_ = nullptr;
    QComboBox* specifiedChannelCombo_ = nullptr;

    // 全局限流令牌桶
    QDoubleSpinBox* globalRpsSpin_ = nullptr;
    QSpinBox* globalBurstSpin_ = nullptr;
    QComboBox* overflowCombo_ = nullptr;
    QSpinBox* maxQueueWaitSpin_ = nullptr;

    // 超时与指数退避重试
    QSpinBox* timeoutSpin_ = nullptr;
    QSpinBox* maxRetriesSpin_ = nullptr;
    QSpinBox* initialBackoffSpin_ = nullptr;
    QSpinBox* cooldownSecSpin_ = nullptr;

    // 降级模拟后端
    QCheckBox* forceMockCheck_ = nullptr;
    QCheckBox* autoFallbackCheck_ = nullptr;
    QSpinBox* mockLatencySpin_ = nullptr;
    QSpinBox* mockFailurePctSpin_ = nullptr;

    QLabel* saveFeedbackLabel_ = nullptr;
};

} // namespace sub2api
