#pragma once

// pet_core · 共享策略配置、范围档位与时间阈值（C++17、仅标准库）

#include "types.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace petcore {

// ---------------------------------------------------------------------------
// 忙碌移动范围档位（key 与 Native dock_prefs.txt 完全兼容）
// ---------------------------------------------------------------------------
enum class MoveRange : int { Small = 0, Medium = 1, Large = 2, Fullscreen = 3 };

inline const char* moveRangeKey(MoveRange r) {
    switch (r) {
        case MoveRange::Small: return "small";
        case MoveRange::Large: return "large";
        case MoveRange::Fullscreen: return "fullscreen";
        default: return "medium";
    }
}
inline MoveRange parseMoveRange(const std::string& v) {
    if (v == "small") return MoveRange::Small;
    if (v == "large") return MoveRange::Large;
    if (v == "fullscreen") return MoveRange::Fullscreen;
    return MoveRange::Medium;
}
inline int moveRangeIndex(MoveRange r) { return static_cast<int>(r); }
inline MoveRange moveRangeFromIndex(int i) {
    if (i <= 0) return MoveRange::Small;
    if (i == 2) return MoveRange::Large;
    if (i >= 3) return MoveRange::Fullscreen;
    return MoveRange::Medium;
}

// ---------------------------------------------------------------------------
// 策略默认常量（Native 为准；宿主可自带持久化字段，但复用这些默认值）
// ---------------------------------------------------------------------------
inline constexpr bool kDefaultSleepAutoWake = true;
inline constexpr bool kDefaultSourceEnabled = true;
inline constexpr double kDefaultSleepAfterSec = 60.0;
inline constexpr double kDefaultSleepWakeMinSec = 60.0;
inline constexpr double kDefaultSleepWakeMaxSec = 600.0;
inline constexpr double kDefaultBusyGapSec = 3.0;
inline constexpr double kDefaultBusyOrientSec = 0.6;
inline constexpr double kDefaultBusyGraceSec = 3.0;

inline constexpr double kSleepAfterMinSec = 0.05;
inline constexpr double kSleepAfterMaxSec = 86400.0;
inline constexpr double kSleepWakeMinFloorSec = 0.01;
inline constexpr double kBusyGapMinSec = 0.0;
inline constexpr double kBusyGapMaxSec = 3600.0;
inline constexpr double kBusyOrientMinSec = 0.0;
inline constexpr double kBusyOrientMaxSec = 60.0;

struct PolicyConfig {
    MoveRange busyMoveRange = MoveRange::Medium;
    bool sleepAutoWake = kDefaultSleepAutoWake;
    bool opencodeEnabled = kDefaultSourceEnabled;
    bool qoderEnabled = kDefaultSourceEnabled;
    bool dshEnabled = kDefaultSourceEnabled;
    double sleepAfterSec = kDefaultSleepAfterSec;
    double sleepWakeMinSec = kDefaultSleepWakeMinSec;
    double sleepWakeMaxSec = kDefaultSleepWakeMaxSec;
    double busyGapSec = kDefaultBusyGapSec;
    double busyOrientSec = kDefaultBusyOrientSec;
    double busyGraceSec = kDefaultBusyGraceSec;

    static PolicyConfig defaults() { return PolicyConfig{}; }

    void normalize() {
        sleepAfterSec = std::clamp(sleepAfterSec, kSleepAfterMinSec, kSleepAfterMaxSec);
        sleepWakeMinSec = std::max(kSleepWakeMinFloorSec, sleepWakeMinSec);
        sleepWakeMaxSec = std::max(kSleepWakeMinFloorSec, sleepWakeMaxSec);
        if (sleepWakeMaxSec < sleepWakeMinSec) std::swap(sleepWakeMaxSec, sleepWakeMinSec);
        busyGapSec = std::clamp(busyGapSec, kBusyGapMinSec, kBusyGapMaxSec);
        busyOrientSec = std::clamp(busyOrientSec, kBusyOrientMinSec, kBusyOrientMaxSec);
        busyGraceSec = std::max(0.0, busyGraceSec);
    }
};

// ---------------------------------------------------------------------------
// 共享时间 / 阈值常量（Native 行为为准）
// ---------------------------------------------------------------------------
inline constexpr double kRightHoldYarnSec = 0.25;
inline constexpr double kYarnHoldMinSec = 1.2;
inline constexpr double kYarnHoldMaxSec = 1.8;
inline constexpr double kYarnFadeSec = 0.95;
inline constexpr double kGrabDistScale = 34.0;
inline constexpr double kRightHoldMaxSec = 0.0; // 0 = 不自动取消（默认）
inline constexpr double kRollTailLeadSec = 0.35;
inline constexpr double kRollMaxRate = 1800.0;

// 追球代理 / grab 判定
inline constexpr double kYarnChaseBaseSpeed = 660.0;
inline constexpr double kYarnChaseBaseScale = 0.78;
inline constexpr double kYarnArriveEps = 0.05;
inline constexpr double kYarnProxyMaxStep = 145.0;

// 步态阈值：Native TUNE_RUN_ON=185；walk 安全限速留余量取 168
inline constexpr double kRunOnSpeed = 185.0;
inline constexpr double kWalkSafeSpeed = 168.0;

// 自然醒延迟（毫秒），min/max 为秒；顺序与容错同旧实现。
inline double sleepWakeDelayMs(Rng& rng, double minSec, double maxSec) {
    if (maxSec < minSec) std::swap(minSec, maxSec);
    minSec = std::max(0.001, minSec);
    maxSec = std::max(minSec, maxSec);
    return rng.range(minSec, maxSec) * 1000.0;
}

} // namespace petcore
