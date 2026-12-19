#include "gateway/LoadTester.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVector>
#include <algorithm>
#include <memory>

namespace sub2api {

LoadTester::LoadTester(QObject* parent) : QObject(parent) {}

LoadTester::~LoadTester() {
    cancel();
}

void LoadTester::cancel() {
    cancelled_.store(true);
}

void LoadTester::startBenchmark(const QString& host,
                                quint16 port,
                                const QString& model,
                                int concurrency,
                                int totalRequests,
                                bool streamMode) {
    if (running_.exchange(true)) return;
    cancelled_.store(false);

    const int conc = std::clamp(concurrency, 1, 100);
    const int total = std::clamp(totalRequests, 1, 500);
    const QString urlStr = QStringLiteral("http://%1:%2/v1/chat/completions").arg(host).arg(port);

    QThread* driver = QThread::create([this, urlStr, model, conc, total, streamMode]() {
        QElapsedTimer totalTimer;
        totalTimer.start();

        struct SharedState {
            QMutex mutex;
            QVector<qint64> latencies;
            std::atomic<int> nextIndex{0};
            std::atomic<int> completed{0};
            std::atomic<int> success{0};
            std::atomic<int> rateLimited{0};
            std::atomic<int> errors{0};
        };
        auto shared = std::make_shared<SharedState>();
        shared->latencies.reserve(total);

        QThreadPool pool;
        pool.setMaxThreadCount(conc);

        for (int w = 0; w < conc; ++w) {
            pool.start([this, shared, urlStr, model, total, streamMode]() {
                QNetworkAccessManager nam;
                while (!cancelled_.load()) {
                    const int idx = shared->nextIndex.fetch_add(1);
                    if (idx >= total) break;

                    QJsonObject msg;
                    msg.insert(QStringLiteral("role"), QStringLiteral("user"));
                    msg.insert(QStringLiteral("content"),
                               QStringLiteral("并发压测请求 #%1：请简要回复确认网关连通性。").arg(idx + 1));
                    QJsonArray msgs;
                    msgs.append(msg);

                    QJsonObject body;
                    body.insert(QStringLiteral("model"), model);
                    body.insert(QStringLiteral("stream"), streamMode);
                    body.insert(QStringLiteral("messages"), msgs);

                    QNetworkRequest req{QUrl(urlStr)};
                    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));

                    QElapsedTimer reqTimer;
                    reqTimer.start();
                    QNetworkReply* reply = nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));

                    QEventLoop loop;
                    QTimer timer;
                    timer.setSingleShot(true);
                    QObject::connect(&timer, &QTimer::timeout, reply, &QNetworkReply::abort);
                    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
                    timer.start(25000);
                    loop.exec();
                    timer.stop();

                    const qint64 lat = reqTimer.elapsed();
                    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                    reply->readAll();
                    reply->deleteLater();

                    if (status >= 200 && status < 300) {
                        shared->success.fetch_add(1);
                    } else if (status == 429) {
                        shared->rateLimited.fetch_add(1);
                    } else {
                        shared->errors.fetch_add(1);
                    }

                    {
                        QMutexLocker locker(&shared->mutex);
                        shared->latencies.append(lat);
                    }
                    const int done = shared->completed.fetch_add(1) + 1;
                    emit progressChanged(done, total);
                }
            });
        }

        pool.waitForDone();

        BenchmarkResult res;
        res.concurrency = conc;
        res.totalRequests = shared->completed.load();
        res.successCount = shared->success.load();
        res.rateLimitedCount = shared->rateLimited.load();
        res.errorCount = shared->errors.load();
        res.elapsedMs = std::max<qint64>(1, totalTimer.elapsed());
        res.qps = (static_cast<double>(res.totalRequests) * 1000.0) / static_cast<double>(res.elapsedMs);

        auto lats = shared->latencies;
        if (!lats.isEmpty()) {
            std::sort(lats.begin(), lats.end());
            qint64 sum = 0;
            for (qint64 v : lats) sum += v;
            res.avgLatencyMs = static_cast<double>(sum) / static_cast<double>(lats.size());
            auto percentile = [&](double p) -> qint64 {
                const int idx = std::clamp(static_cast<int>(p * static_cast<double>(lats.size() - 1)), 0, static_cast<int>(lats.size() - 1));
                return lats[idx];
            };
            res.p50LatencyMs = percentile(0.50);
            res.p95LatencyMs = percentile(0.95);
            res.p99LatencyMs = percentile(0.99);
            res.maxLatencyMs = lats.back();
        }

        running_.store(false);
        emit benchmarkFinished(res);
    });

    connect(driver, &QThread::finished, driver, &QObject::deleteLater);
    driver->start();
}

} // namespace sub2api
