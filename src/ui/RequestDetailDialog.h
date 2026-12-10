#pragma once

#include "core/Models.h"

#include <QDialog>

namespace sub2api {

// 请求详情可追溯可复核弹窗：展示单次调用的输入摘要、输出结果、路由策略、重试次数、token 估算来源与错误信息
class RequestDetailDialog : public QDialog {
    Q_OBJECT
public:
    explicit RequestDetailDialog(const RequestLog& log, QWidget* parent = nullptr);
};

} // namespace sub2api
