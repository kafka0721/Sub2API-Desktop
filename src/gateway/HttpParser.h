#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QTcpSocket>

namespace sub2api {

struct HttpRequest {
    QString method;
    QString target;       // 如 /v1/chat/completions?foo=bar
    QString path;         // 去除 query 后的路径
    QString httpVersion;
    QMap<QString, QString> headers; // 小写 header key -> value
    QByteArray body;

    QString header(const QString& lowerKey, const QString& defaultVal = QString()) const {
        return headers.value(lowerKey.toLower(), defaultVal);
    }
};

struct OpenAiRequestMeta {
    QString model;
    bool isStream = false;
    QString inputSummary;
    QString fullInputText;
    QJsonObject json;
    bool validJson = false;
};

class HttpParser {
public:
    // 从原始字节流解析 HTTP/1.1 请求（支持 Content-Length 与 Transfer-Encoding: chunked）
    // 返回值：1=解析完成，0=数据不完整需继续读取，-1=格式非法
    static int tryParseRequest(const QByteArray& buffer, HttpRequest& outReq, QString& outError);

    // 从已连接套接字带超时读取完整 HTTP 请求
    static bool readHttpRequest(QTcpSocket& socket, int timeoutMs, HttpRequest& outReq, QString& outError);

    // 解析 OpenAI 兼容 JSON 请求体，提取模型、是否流式、输入摘要
    static OpenAiRequestMeta extractOpenAiMeta(const QByteArray& body);

    // 构造标准 HTTP/1.1 JSON 响应
    static QByteArray buildJsonResponse(int statusCode, const QByteArray& jsonBody,
                                        const QMap<QString, QString>& extraHeaders = {});

    // 构造 SSE 流式响应头
    static QByteArray buildSseResponseHeaders(int statusCode = 200,
                                              const QMap<QString, QString>& extraHeaders = {});

    // HTTP 状态短语
    static QByteArray reasonPhrase(int statusCode);

    // 解码 HTTP chunked 编码主体：1=完成，0=未完，-1=非法
    static int decodeChunkedBody(const QByteArray& raw, QByteArray& outDecoded);

    // 从普通 JSON 或 SSE 文本流中提取模型输出摘要与最终 usage 对象
    static void extractOutputAndUsage(const QByteArray& responseData,
                                      bool isSse,
                                      QString& outOutputSummary,
                                      QString& outFullOutputText,
                                      QJsonObject& outUsageRoot);
};

} // namespace sub2api
