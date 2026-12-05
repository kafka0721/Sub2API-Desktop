#include "gateway/HttpParser.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <algorithm>

namespace sub2api {

int HttpParser::decodeChunkedBody(const QByteArray& raw, QByteArray& outDecoded) {
    outDecoded.clear();
    int pos = 0;
    const int n = raw.size();
    while (pos < n) {
        const int lineEnd = raw.indexOf("\r\n", pos);
        if (lineEnd < 0) return 0; // 需要更多数据

        QByteArray sizeHex = raw.mid(pos, lineEnd - pos).trimmed();
        const int semi = sizeHex.indexOf(';');
        if (semi >= 0) sizeHex = sizeHex.left(semi).trimmed();

        bool ok = false;
        const int chunkSize = sizeHex.toInt(&ok, 16);
        if (!ok || chunkSize < 0) return -1;

        pos = lineEnd + 2;
        if (chunkSize == 0) {
            // 末尾 CRLF（或可选 trailer + CRLF）
            if (pos + 2 <= n && raw.mid(pos, 2) == "\r\n") {
                return 1;
            }
            const int endTrailer = raw.indexOf("\r\n\r\n", pos);
            return (endTrailer >= 0) ? 1 : 0;
        }

        if (pos + chunkSize + 2 > n) return 0; // chunk 不完整
        outDecoded.append(raw.constData() + pos, chunkSize);
        pos += chunkSize;
        if (raw.mid(pos, 2) != "\r\n") return -1;
        pos += 2;
    }
    return 0;
}

int HttpParser::tryParseRequest(const QByteArray& buffer, HttpRequest& outReq, QString& outError) {
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (buffer.size() > 65536) {
            outError = QStringLiteral("HTTP 请求头超过 64KB 上限");
            return -1;
        }
        return 0;
    }

    const QByteArray headerBlock = buffer.left(headerEnd);
    const QList<QByteArray> lines = headerBlock.split('\n');
    if (lines.isEmpty()) {
        outError = QStringLiteral("空 HTTP 请求");
        return -1;
    }

    const QByteArray requestLine = lines[0].trimmed();
    const QList<QByteArray> parts = requestLine.split(' ');
    if (parts.size() < 3) {
        outError = QStringLiteral("非法 HTTP 请求行: %1").arg(QString::fromUtf8(requestLine));
        return -1;
    }

    outReq = HttpRequest{};
    outReq.method = QString::fromLatin1(parts[0]).toUpper();
    outReq.target = QString::fromUtf8(parts[1]);
    outReq.httpVersion = QString::fromLatin1(parts[2]);

    const int qIdx = outReq.target.indexOf(QLatin1Char('?'));
    outReq.path = (qIdx >= 0) ? outReq.target.left(qIdx) : outReq.target;

    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        if (line.isEmpty()) continue;
        const int colon = line.indexOf(':');
        if (colon <= 0) continue;
        const QString key = QString::fromLatin1(line.left(colon)).trimmed().toLower();
        const QString val = QString::fromUtf8(line.mid(colon + 1)).trimmed();
        outReq.headers.insert(key, val);
    }

    const QByteArray rawBody = buffer.mid(headerEnd + 4);
    const QString te = outReq.header(QStringLiteral("transfer-encoding")).toLower();
    if (te.contains(QLatin1String("chunked"))) {
        QByteArray decoded;
        const int rc = decodeChunkedBody(rawBody, decoded);
        if (rc < 0) {
            outError = QStringLiteral("非法 Chunked 请求体编码");
            return -1;
        }
        if (rc == 0) return 0;
        outReq.body = decoded;
        return 1;
    }

    const QString clStr = outReq.header(QStringLiteral("content-length"));
    if (!clStr.isEmpty()) {
        bool ok = false;
        const qint64 contentLen = clStr.toLongLong(&ok);
        if (!ok || contentLen < 0 || contentLen > 16 * 1024 * 1024) {
            outError = QStringLiteral("非法 Content-Length: %1").arg(clStr);
            return -1;
        }
        if (rawBody.size() < contentLen) {
            return 0;
        }
        outReq.body = rawBody.left(static_cast<int>(contentLen));
        return 1;
    }

    outReq.body = rawBody;
    return 1;
}

bool HttpParser::readHttpRequest(QTcpSocket& socket, int timeoutMs, HttpRequest& outReq, QString& outError) {
    QByteArray buffer;
    QElapsedTimer timer;
    timer.start();

    while (timer.elapsed() < timeoutMs) {
        if (socket.bytesAvailable() > 0) {
            buffer.append(socket.readAll());
            const int rc = tryParseRequest(buffer, outReq, outError);
            if (rc == 1) return true;
            if (rc < 0) return false;
        }
        const int remaining = std::max(50, timeoutMs - static_cast<int>(timer.elapsed()));
        if (!socket.waitForReadyRead(std::min(remaining, 1000))) {
            if (socket.state() != QAbstractSocket::ConnectedState && buffer.isEmpty()) {
                outError = QStringLiteral("客户端连接提前关闭");
                return false;
            }
            if (socket.state() != QAbstractSocket::ConnectedState && !buffer.isEmpty()) {
                const int rc = tryParseRequest(buffer, outReq, outError);
                return rc == 1;
            }
        }
    }
    outError = QStringLiteral("读取客户端 HTTP 请求超时");
    return false;
}

static QString truncateSummary(const QString& text, int maxChars = 240) {
    QString normalized = text;
    normalized.replace(QLatin1Char('\r'), QLatin1Char(' '));
    normalized.replace(QLatin1Char('\n'), QLatin1Char(' '));
    normalized = normalized.simplified();
    if (normalized.size() > maxChars) {
        return normalized.left(maxChars) + QStringLiteral("...");
    }
    return normalized;
}

OpenAiRequestMeta HttpParser::extractOpenAiMeta(const QByteArray& body) {
    OpenAiRequestMeta meta;
    if (body.trimmed().isEmpty()) return meta;

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        meta.fullInputText = QString::fromUtf8(body);
        meta.inputSummary = truncateSummary(meta.fullInputText);
        return meta;
    }

    meta.validJson = true;
    meta.json = doc.object();
    meta.model = meta.json.value(QStringLiteral("model")).toString(QStringLiteral("gpt-4o-mini"));
    meta.isStream = meta.json.value(QStringLiteral("stream")).toBool(false);

    QStringList fragments;
    if (meta.json.contains(QStringLiteral("messages")) && meta.json.value(QStringLiteral("messages")).isArray()) {
        const QJsonArray msgs = meta.json.value(QStringLiteral("messages")).toArray();
        for (const QJsonValue& item : msgs) {
            if (!item.isObject()) continue;
            const QJsonObject msgObj = item.toObject();
            const QString role = msgObj.value(QStringLiteral("role")).toString();
            const QJsonValue contentVal = msgObj.value(QStringLiteral("content"));
            QString contentStr;
            if (contentVal.isString()) {
                contentStr = contentVal.toString();
            } else if (contentVal.isArray()) {
                QStringList sub;
                for (const QJsonValue& part : contentVal.toArray()) {
                    if (part.isObject() && part.toObject().contains(QStringLiteral("text"))) {
                        sub.append(part.toObject().value(QStringLiteral("text")).toString());
                    }
                }
                contentStr = sub.join(QLatin1Char(' '));
            }
            if (!contentStr.isEmpty()) {
                fragments.append(QStringLiteral("[%1] %2").arg(role, contentStr));
            }
        }
    } else if (meta.json.contains(QStringLiteral("input"))) {
        const QJsonValue inVal = meta.json.value(QStringLiteral("input"));
        if (inVal.isString()) {
            fragments.append(inVal.toString());
        } else {
            fragments.append(QString::fromUtf8(QJsonDocument(meta.json).toJson(QJsonDocument::Compact)));
        }
    } else if (meta.json.contains(QStringLiteral("prompt"))) {
        fragments.append(meta.json.value(QStringLiteral("prompt")).toString());
    }

    meta.fullInputText = fragments.join(QStringLiteral("\n"));
    if (meta.fullInputText.isEmpty()) {
        meta.fullInputText = QString::fromUtf8(body.left(1024));
    }
    meta.inputSummary = truncateSummary(meta.fullInputText);
    return meta;
}

QByteArray HttpParser::reasonPhrase(int statusCode) {
    switch (statusCode) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default:  return "Status";
    }
}

QByteArray HttpParser::buildJsonResponse(int statusCode, const QByteArray& jsonBody,
                                         const QMap<QString, QString>& extraHeaders) {
    QByteArray resp;
    resp.append("HTTP/1.1 ");
    resp.append(QByteArray::number(statusCode));
    resp.append(' ');
    resp.append(reasonPhrase(statusCode));
    resp.append("\r\n");
    resp.append("Content-Type: application/json; charset=utf-8\r\n");
    resp.append("Content-Length: ");
    resp.append(QByteArray::number(jsonBody.size()));
    resp.append("\r\n");
    resp.append("Access-Control-Allow-Origin: *\r\n");
    resp.append("Connection: close\r\n");
    for (auto it = extraHeaders.constBegin(); it != extraHeaders.constEnd(); ++it) {
        resp.append(it.key().toLatin1());
        resp.append(": ");
        resp.append(it.value().toUtf8());
        resp.append("\r\n");
    }
    resp.append("\r\n");
    resp.append(jsonBody);
    return resp;
}

QByteArray HttpParser::buildSseResponseHeaders(int statusCode, const QMap<QString, QString>& extraHeaders) {
    QByteArray resp;
    resp.append("HTTP/1.1 ");
    resp.append(QByteArray::number(statusCode));
    resp.append(' ');
    resp.append(reasonPhrase(statusCode));
    resp.append("\r\n");
    resp.append("Content-Type: text/event-stream; charset=utf-8\r\n");
    resp.append("Cache-Control: no-cache\r\n");
    resp.append("Access-Control-Allow-Origin: *\r\n");
    resp.append("Connection: close\r\n");
    for (auto it = extraHeaders.constBegin(); it != extraHeaders.constEnd(); ++it) {
        resp.append(it.key().toLatin1());
        resp.append(": ");
        resp.append(it.value().toUtf8());
        resp.append("\r\n");
    }
    resp.append("\r\n");
    return resp;
}

void HttpParser::extractOutputAndUsage(const QByteArray& responseData,
                                       bool isSse,
                                       QString& outOutputSummary,
                                       QString& outFullOutputText,
                                       QJsonObject& outUsageRoot) {
    outOutputSummary.clear();
    outFullOutputText.clear();
    outUsageRoot = QJsonObject{};

    if (!isSse) {
        const QJsonDocument doc = QJsonDocument::fromJson(responseData);
        if (doc.isObject()) {
            const QJsonObject root = doc.object();
            if (root.contains(QStringLiteral("usage")) && root.value(QStringLiteral("usage")).isObject()) {
                outUsageRoot.insert(QStringLiteral("usage"), root.value(QStringLiteral("usage")).toObject());
            }
            if (root.contains(QStringLiteral("choices")) && root.value(QStringLiteral("choices")).isArray()) {
                const QJsonArray choices = root.value(QStringLiteral("choices")).toArray();
                if (!choices.isEmpty() && choices[0].isObject()) {
                    const QJsonObject c0 = choices[0].toObject();
                    if (c0.contains(QStringLiteral("message")) && c0.value(QStringLiteral("message")).isObject()) {
                        outFullOutputText = c0.value(QStringLiteral("message")).toObject().value(QStringLiteral("content")).toString();
                    } else if (c0.contains(QStringLiteral("text"))) {
                        outFullOutputText = c0.value(QStringLiteral("text")).toString();
                    }
                }
            } else if (root.contains(QStringLiteral("output_text"))) {
                outFullOutputText = root.value(QStringLiteral("output_text")).toString();
            }
        }
        if (outFullOutputText.isEmpty()) {
            outFullOutputText = QString::fromUtf8(responseData.left(1024));
        }
        outOutputSummary = truncateSummary(outFullOutputText);
        return;
    }

    // 解析 SSE 流（data: {...}）
    QString assembled;
    const QList<QByteArray> lines = responseData.split('\n');
    for (const QByteArray& rawLine : lines) {
        QByteArray line = rawLine.trimmed();
        if (!line.startsWith("data:")) continue;
        QByteArray payload = line.mid(5).trimmed();
        if (payload.isEmpty() || payload == "[DONE]") continue;

        const QJsonDocument doc = QJsonDocument::fromJson(payload);
        if (!doc.isObject()) continue;
        const QJsonObject chunkObj = doc.object();
        if (chunkObj.contains(QStringLiteral("usage")) && chunkObj.value(QStringLiteral("usage")).isObject()) {
            outUsageRoot.insert(QStringLiteral("usage"), chunkObj.value(QStringLiteral("usage")).toObject());
        }
        if (chunkObj.contains(QStringLiteral("choices")) && chunkObj.value(QStringLiteral("choices")).isArray()) {
            const QJsonArray choices = chunkObj.value(QStringLiteral("choices")).toArray();
            if (!choices.isEmpty() && choices[0].isObject()) {
                const QJsonObject delta = choices[0].toObject().value(QStringLiteral("delta")).toObject();
                assembled.append(delta.value(QStringLiteral("content")).toString());
            }
        }
    }
    outFullOutputText = assembled;
    outOutputSummary = truncateSummary(assembled);
}

} // namespace sub2api
