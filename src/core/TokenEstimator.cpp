#include "core/TokenEstimator.h"

#include <QJsonValue>
#include <algorithm>
#include <cmath>

namespace sub2api {

int TokenEstimator::estimateTextTokens(const QString& text) {
    if (text.isEmpty()) return 0;
    double weighted = 0.0;
    for (const QChar& ch : text) {
        const ushort code = ch.unicode();
        if (code >= 0x4E00 && code <= 0x9FFF) {
            weighted += 0.68; // 汉字约 0.65~0.7 token
        } else if (code > 127) {
            weighted += 0.75;
        } else {
            weighted += 0.25; // 英文/数字/标点约 4 字符 1 token
        }
    }
    return std::max(1, static_cast<int>(std::ceil(weighted)));
}

TokenUsageResult TokenEstimator::extractOrEstimate(const QJsonObject& responseJson,
                                                   const QString& inputText,
                                                   const QString& outputText) {
    TokenUsageResult res;
    if (responseJson.contains(QStringLiteral("usage")) && responseJson.value(QStringLiteral("usage")).isObject()) {
        const QJsonObject usage = responseJson.value(QStringLiteral("usage")).toObject();
        int prompt = usage.value(QStringLiteral("prompt_tokens")).toInt(-1);
        if (prompt < 0) prompt = usage.value(QStringLiteral("input_tokens")).toInt(-1);

        int completion = usage.value(QStringLiteral("completion_tokens")).toInt(-1);
        if (completion < 0) completion = usage.value(QStringLiteral("output_tokens")).toInt(-1);

        int total = usage.value(QStringLiteral("total_tokens")).toInt(-1);

        if (prompt >= 0 && completion >= 0) {
            res.promptTokens = prompt;
            res.completionTokens = completion;
            res.totalTokens = (total >= 0) ? total : (prompt + completion);
            res.source = QStringLiteral("usage");
            return res;
        }
    }

    res.promptTokens = estimateTextTokens(inputText);
    res.completionTokens = estimateTextTokens(outputText);
    res.totalTokens = res.promptTokens + res.completionTokens;
    res.source = QStringLiteral("estimated");
    return res;
}

double TokenEstimator::calculateCostUsd(int promptTokens, int completionTokens,
                                        double inputPricePer1M, double outputPricePer1M) {
    const double inCost = (static_cast<double>(std::max(0, promptTokens)) / 1000000.0) * std::max(0.0, inputPricePer1M);
    const double outCost = (static_cast<double>(std::max(0, completionTokens)) / 1000000.0) * std::max(0.0, outputPricePer1M);
    return inCost + outCost;
}

} // namespace sub2api
