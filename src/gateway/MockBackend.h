#pragma once

#include "gateway/HttpParser.h"

#include <QByteArray>
#include <QString>
#include <functional>

namespace sub2api {

struct MockOutcome {
    int statusCode = 200;
    QByteArray responseBody; // 非流式为 JSON，流式为完整 SSE 文本
    QString outputText;
    QString errorMessage;
    bool includeUsageField = false; // 默认不写 usage 字段或按配置，演示按字符估算 token
};

// 内置模拟后端（用于无真实密钥/断网时的降级模式演示，支持非流式 JSON 与流式 SSE）
class MockBackend {
public:
    static MockOutcome execute(const OpenAiRequestMeta& reqMeta,
                               const QString& channelName,
                               int latencyMs,
                               int failurePercent,
                               const std::function<bool(const QByteArray&)>& sseChunkWriter = nullptr);
};

} // namespace sub2api
