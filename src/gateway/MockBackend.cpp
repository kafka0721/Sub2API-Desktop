#include "gateway/MockBackend.h"

#include "core/TokenEstimator.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QThread>
#include <QUuid>
#include <algorithm>

namespace sub2api {

MockOutcome MockBackend::execute(const OpenAiRequestMeta& reqMeta,
                                 const QString& channelName,
                                 int latencyMs,
                                 int failurePercent,
                                 const std::function<bool(const QByteArray&)>& sseChunkWriter) {
    MockOutcome out;
    const int delay = std::clamp(latencyMs, 0, 10000);

    // 可配置模拟上游 503 故障，用于离线现场演示指数退避重试与故障转移
    if (failurePercent > 0) {
        const int roll = QRandomGenerator::global()->bounded(100);
        if (roll < failurePercent) {
            if (delay > 0) QThread::msleep(static_cast<unsigned long>(std::min(delay, 200)));
            out.statusCode = 503;
            out.errorMessage = QStringLiteral("模拟上游服务临时不可用 (Mock 503 故障注入)");
            QJsonObject errObj;
            QJsonObject inner;
            inner.insert(QStringLiteral("message"), out.errorMessage);
            inner.insert(QStringLiteral("type"), QStringLiteral("mock_upstream_unavailable"));
            errObj.insert(QStringLiteral("error"), inner);
            out.responseBody = QJsonDocument(errObj).toJson(QJsonDocument::Compact);
            return out;
        }
    }

    const QString model = reqMeta.model.isEmpty() ? QStringLiteral("mock-gpt-4o") : reqMeta.model;
    const QString promptPreview = reqMeta.inputSummary.isEmpty()
                                      ? QStringLiteral("空请求")
                                      : reqMeta.inputSummary.left(80);
    const QString replyText = QStringLiteral(
        "[降级模拟后端 · %1] 已通过本地网关收到模型 %2 请求（输入摘要：“%3”）。"
        "当前处于离线/无密钥降级演示模式，系统已完成令牌桶限流、路由调度与按字符数 Token 估算记账。")
                                  .arg(channelName, model, promptPreview);

    const QString completionId = QStringLiteral("chatcmpl-mock-") +
                                 QUuid::createUuid().toString(QUuid::Id128).left(12);
    const qint64 createdTs = QDateTime::currentSecsSinceEpoch();

    out.statusCode = 200;
    out.outputText = replyText;

    if (!reqMeta.isStream) {
        if (delay > 0) QThread::msleep(static_cast<unsigned long>(delay));

        QJsonObject msg;
        msg.insert(QStringLiteral("role"), QStringLiteral("assistant"));
        msg.insert(QStringLiteral("content"), replyText);

        QJsonObject choice;
        choice.insert(QStringLiteral("index"), 0);
        choice.insert(QStringLiteral("message"), msg);
        choice.insert(QStringLiteral("finish_reason"), QStringLiteral("stop"));

        QJsonArray choices;
        choices.append(choice);

        QJsonObject root;
        root.insert(QStringLiteral("id"), completionId);
        root.insert(QStringLiteral("object"), QStringLiteral("chat.completion"));
        root.insert(QStringLiteral("created"), createdTs);
        root.insert(QStringLiteral("model"), model);
        root.insert(QStringLiteral("choices"), choices);
        root.insert(QStringLiteral("degraded_mock"), true);
        // 刻意不填服务端 usage，使网关按字符数估算并标注 token_source = "estimated"（严格对应指导书要求）

        out.responseBody = QJsonDocument(root).toJson(QJsonDocument::Compact);
        return out;
    }

    // 流式 SSE 分块模拟输出
    const int chunkChars = 12;
    const int totalChunks = static_cast<int>(std::max<qsizetype>(1, (replyText.size() + chunkChars - 1) / chunkChars));
    const int perChunkDelay = (delay > 0) ? std::max(5, delay / totalChunks) : 5;

    QByteArray sseAll;
    for (int pos = 0; pos < replyText.size(); pos += chunkChars) {
        const QString piece = replyText.mid(pos, chunkChars);
        QJsonObject delta;
        if (pos == 0) delta.insert(QStringLiteral("role"), QStringLiteral("assistant"));
        delta.insert(QStringLiteral("content"), piece);

        QJsonObject choice;
        choice.insert(QStringLiteral("index"), 0);
        choice.insert(QStringLiteral("delta"), delta);
        choice.insert(QStringLiteral("finish_reason"), QJsonValue::Null);

        QJsonArray choices;
        choices.append(choice);

        QJsonObject chunk;
        chunk.insert(QStringLiteral("id"), completionId);
        chunk.insert(QStringLiteral("object"), QStringLiteral("chat.completion.chunk"));
        chunk.insert(QStringLiteral("created"), createdTs);
        chunk.insert(QStringLiteral("model"), model);
        chunk.insert(QStringLiteral("choices"), choices);

        const QByteArray frame = "data: " + QJsonDocument(chunk).toJson(QJsonDocument::Compact) + "\n\n";
        sseAll.append(frame);
        if (sseChunkWriter && !sseChunkWriter(frame)) {
            out.errorMessage = QStringLiteral("客户端提前断开 SSE 流连接");
            break;
        }
        QThread::msleep(static_cast<unsigned long>(perChunkDelay));
    }

    // 结束帧
    {
        QJsonObject choice;
        choice.insert(QStringLiteral("index"), 0);
        choice.insert(QStringLiteral("delta"), QJsonObject{});
        choice.insert(QStringLiteral("finish_reason"), QStringLiteral("stop"));
        QJsonArray choices;
        choices.append(choice);

        QJsonObject endChunk;
        endChunk.insert(QStringLiteral("id"), completionId);
        endChunk.insert(QStringLiteral("object"), QStringLiteral("chat.completion.chunk"));
        endChunk.insert(QStringLiteral("created"), createdTs);
        endChunk.insert(QStringLiteral("model"), model);
        endChunk.insert(QStringLiteral("choices"), choices);

        const QByteArray endFrame = "data: " + QJsonDocument(endChunk).toJson(QJsonDocument::Compact) + "\n\n"
                                    + "data: [DONE]\n\n";
        sseAll.append(endFrame);
        if (sseChunkWriter) sseChunkWriter(endFrame);
    }

    out.responseBody = sseAll;
    return out;
}

} // namespace sub2api
