#pragma once

#include <QJsonObject>
#include <QString>

namespace sub2api {

struct TokenUsageResult {
    int promptTokens = 0;
    int completionTokens = 0;
    int totalTokens = 0;
    QString source = QStringLiteral("estimated"); // "usage" 或 "estimated"
};

class TokenEstimator {
public:
    // 按中英文混合字符估算 token（中文约 1.5 字/token，ASCII 约 4 字符/token）
    static int estimateTextTokens(const QString& text);

    // 优先提取上游 JSON 中的 usage 字段，缺失时自动回退按字符数估算并标注来源
    static TokenUsageResult extractOrEstimate(const QJsonObject& responseJson,
                                              const QString& inputText,
                                              const QString& outputText);

    // 根据每百万 token 单价计算费用（USD）
    static double calculateCostUsd(int promptTokens, int completionTokens,
                                   double inputPricePer1M, double outputPricePer1M);
};

} // namespace sub2api
