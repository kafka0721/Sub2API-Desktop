#pragma once

#include "core/Models.h"

#include <QObject>
#include <QString>
#include <atomic>

namespace sub2api {

// 并发压测器：用于一键测试 50 并发请求下的吞吐 (QPS) 与 P50/P95/P99 延迟（对应表 15 加分项）
class LoadTester : public QObject {
    Q_OBJECT
public:
    explicit LoadTester(QObject* parent = nullptr);
    ~LoadTester() override;

    bool isRunning() const { return running_.load(); }

    void startBenchmark(const QString& host,
                        quint16 port,
                        const QString& model,
                        int concurrency,
                        int totalRequests,
                        bool streamMode = false);
    void cancel();

signals:
    void progressChanged(int completed, int total);
    void benchmarkFinished(const sub2api::BenchmarkResult& result);

private:
    std::atomic<bool> running_{false};
    std::atomic<bool> cancelled_{false};
};

} // namespace sub2api
