#pragma once

#include "core/Models.h"

#include <QMutex>
#include <QWaitCondition>
#include <chrono>

namespace sub2api {

enum class AcquireResult {
    AllowedImmediately,
    AllowedAfterWait,
    Rejected
};

// 惰性计算的线程安全令牌桶（无需为每个桶单独开定时器）
// 核心原理：在互斥锁内根据 (now - lastRefill_) * rate 按需补充令牌
class TokenBucket {
public:
    TokenBucket(double ratePerSec = 10.0, double capacity = 20.0);

    void reconfigure(double ratePerSec, double capacity);

    // 申请 1 个令牌；支持直接拒绝（Reject）或限期排队等待（Queue）
    AcquireResult acquire(OverflowPolicy policy, int maxWaitMs);

    // 当下一级桶拒绝时归还已扣减的令牌（避免浪费全局额度）
    void refund(double tokens = 1.0);

    // 获取当前桶状态快照（供 UI 卡片展示）
    TokenBucketSnapshot snapshot();

    // 停止等待（用于服务关闭时唤醒所有排队线程）
    void cancelWaiters();

private:
    void refillLocked(std::chrono::steady_clock::time_point now);

    QMutex mutex_;
    QWaitCondition cv_;
    double ratePerSec_ = 10.0;
    double capacity_ = 20.0;
    double tokens_ = 20.0;
    std::chrono::steady_clock::time_point lastRefill_;
    bool cancelled_ = false;

    qint64 totalAllowed_ = 0;
    qint64 totalQueued_ = 0;
    qint64 totalRejected_ = 0;
};

} // namespace sub2api
