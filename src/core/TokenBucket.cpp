#include "core/TokenBucket.h"

#include <QMutexLocker>
#include <algorithm>
#include <cmath>

namespace sub2api {

TokenBucket::TokenBucket(double ratePerSec, double capacity)
    : ratePerSec_(std::max(0.1, ratePerSec)),
      capacity_(std::max(1.0, capacity)),
      tokens_(std::max(1.0, capacity)),
      lastRefill_(std::chrono::steady_clock::now()) {}

void TokenBucket::reconfigure(double ratePerSec, double capacity) {
    QMutexLocker locker(&mutex_);
    auto now = std::chrono::steady_clock::now();
    refillLocked(now);
    ratePerSec_ = std::max(0.1, ratePerSec);
    capacity_ = std::max(1.0, capacity);
    tokens_ = std::min(tokens_, capacity_);
    cancelled_ = false;
    cv_.wakeAll();
}

void TokenBucket::refillLocked(std::chrono::steady_clock::time_point now) {
    const double elapsedSec = std::chrono::duration<double>(now - lastRefill_).count();
    if (elapsedSec > 0.0) {
        tokens_ = std::min(capacity_, tokens_ + elapsedSec * ratePerSec_);
        lastRefill_ = now;
    }
}

AcquireResult TokenBucket::acquire(OverflowPolicy policy, int maxWaitMs) {
    QMutexLocker locker(&mutex_);
    auto now = std::chrono::steady_clock::now();
    refillLocked(now);

    if (tokens_ >= 1.0) {
        tokens_ -= 1.0;
        ++totalAllowed_;
        return AcquireResult::AllowedImmediately;
    }

    if (policy == OverflowPolicy::Reject || maxWaitMs <= 0) {
        ++totalRejected_;
        return AcquireResult::Rejected;
    }

    const auto deadline = now + std::chrono::milliseconds(maxWaitMs);
    while (!cancelled_) {
        now = std::chrono::steady_clock::now();
        refillLocked(now);

        if (tokens_ >= 1.0) {
            tokens_ -= 1.0;
            ++totalAllowed_;
            ++totalQueued_;
            return AcquireResult::AllowedAfterWait;
        }

        if (now >= deadline) {
            ++totalRejected_;
            return AcquireResult::Rejected;
        }

        const double deficit = 1.0 - tokens_;
        const auto neededMs = static_cast<qint64>(std::ceil((deficit / ratePerSec_) * 1000.0));
        const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const unsigned long sleepMs = static_cast<unsigned long>(std::clamp<qint64>(std::min(neededMs, remainingMs), 5, 250));
        cv_.wait(&mutex_, sleepMs);
    }

    ++totalRejected_;
    return AcquireResult::Rejected;
}

void TokenBucket::refund(double tokens) {
    QMutexLocker locker(&mutex_);
    refillLocked(std::chrono::steady_clock::now());
    tokens_ = std::min(capacity_, tokens_ + std::max(0.0, tokens));
    if (totalAllowed_ > 0) --totalAllowed_;
    cv_.wakeOne();
}

TokenBucketSnapshot TokenBucket::snapshot() {
    QMutexLocker locker(&mutex_);
    refillLocked(std::chrono::steady_clock::now());
    TokenBucketSnapshot s;
    s.availableTokens = tokens_;
    s.capacity = capacity_;
    s.refillRatePerSec = ratePerSec_;
    s.totalAllowed = totalAllowed_;
    s.totalQueued = totalQueued_;
    s.totalRejected = totalRejected_;
    return s;
}

void TokenBucket::cancelWaiters() {
    QMutexLocker locker(&mutex_);
    cancelled_ = true;
    cv_.wakeAll();
}

} // namespace sub2api
