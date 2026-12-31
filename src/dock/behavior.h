#pragma once

// CatCursor-Native · 停靠模式纯逻辑：池子/洗牌袋、范围与速度公式、目标与去程曲线采样、睡眠与点击规则。
// 不含任何全局/时钟状态，随机数与时间全部外部注入，便于 --dock-self-test 确定性验证。

#include "dock.h"
#include "prefs.h"
#include "../cat_clips.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cat {
namespace dock {

// ---------------------------------------------------------------------------
// 随机数：xorshift32（可注入种子）
// ---------------------------------------------------------------------------
struct Rng {
    uint32_t s = 0x9e3779b9u;
    explicit Rng(uint32_t seed = 0x9e3779b9u) { reseed(seed); }
    void reseed(uint32_t seed) { s = seed ? seed : 0x9e3779b9u; }
    uint32_t next() {
        uint32_t x = s;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s = x ? x : 0x9e3779b9u;
        return s;
    }
    double unit() { return static_cast<double>(next() & 0xFFFFFFu) / 16777216.0; }
    double range(double a, double b) { return a + (b - a) * unit(); }
    int pick(int n) { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<uint32_t>(n)); }
};

// ---------------------------------------------------------------------------
// 动作池
// ---------------------------------------------------------------------------
enum class MoveKind : int { Walk = 0, Run, Roll, Yarn, PounceWiggle, WallStretch };
enum class ReturnKind : int { Walk = 0, Run, Roll };

enum class PoolId : int {
    Walk = 0, Run, Roll, Yarn, PounceWiggle, WallStretch,
    PawLeft, PawRight, PawBoth, SpinFall, Purr360, Loading,
    HeadShake, GroomPaw, TailChase, BigStretch,
    Count
};
inline constexpr int kBusyPoolSize = 16;

inline const char* poolName(int id) {
    static const char* kNames[kBusyPoolSize] = {
        "walk", "run", "roll", "yarn", "PounceWiggle", "WallStretch",
        "pawLeft", "pawRight", "pawBoth", "spinFall", "purr360", "loading",
        "HeadShake", "GroomPaw", "TailChase", "BigStretch"
    };
    return (id >= 0 && id < kBusyPoolSize) ? kNames[id] : "";
}
inline const char* moveKindName(MoveKind k) {
    switch (k) {
        case MoveKind::Walk: return "walk";
        case MoveKind::Run: return "run";
        case MoveKind::Roll: return "roll";
        case MoveKind::Yarn: return "yarn";
        case MoveKind::PounceWiggle: return "PounceWiggle";
        case MoveKind::WallStretch: return "WallStretch";
    }
    return "walk";
}
inline const char* returnKindName(ReturnKind k) {
    switch (k) {
        case ReturnKind::Walk: return "walk";
        case ReturnKind::Run: return "run";
        case ReturnKind::Roll: return "roll";
    }
    return "walk";
}
inline bool isMovePoolId(int id) { return id >= 0 && id < 6; }
inline bool poolIdToMoveKind(int id, MoveKind& out) {
    switch (id) {
        case 0: out = MoveKind::Walk; return true;
        case 1: out = MoveKind::Run; return true;
        case 2: out = MoveKind::Roll; return true;
        case 3: out = MoveKind::Yarn; return true;
        case 4: out = MoveKind::PounceWiggle; return true;
        case 5: out = MoveKind::WallStretch; return true;
        default: return false;
    }
}
inline bool poolIdToClip(int id, cat::ClipId& out) {
    switch (id) {
        case 6: out = cat::ClipId::PawLeft; return true;
        case 7: out = cat::ClipId::PawRight; return true;
        case 8: out = cat::ClipId::PawBoth; return true;
        case 9: out = cat::ClipId::SpinFall; return true;
        case 10: out = cat::ClipId::Purr360; return true;
        case 11: out = cat::ClipId::Loading; return true;
        case 12: out = cat::ClipId::HeadShake; return true;
        case 13: out = cat::ClipId::GroomPaw; return true;
        case 14: out = cat::ClipId::TailChase; return true;
        case 15: out = cat::ClipId::BigStretch; return true;
        default: return false;
    }
}

// 均匀洗牌袋：每 16 次抽完所有项各一次，且跨轮不连续重复。
struct BusyBag {
    std::array<int, kBusyPoolSize> bag{};
    int size = 0;
    int last = -1;
    int refills = 0;

    void reset() { size = 0; last = -1; refills = 0; }
    void refill(Rng& rng) {
        for (int i = 0; i < kBusyPoolSize; ++i) bag[static_cast<size_t>(i)] = i;
        for (int i = kBusyPoolSize; i > 1; --i) {
            int j = rng.pick(i);
            std::swap(bag[static_cast<size_t>(i - 1)], bag[static_cast<size_t>(j)]);
        }
        size = kBusyPoolSize;
        ++refills;
        if (size > 1 && bag[static_cast<size_t>(size - 1)] == last) {
            std::swap(bag[static_cast<size_t>(size - 1)], bag[static_cast<size_t>(size - 2)]);
        }
    }
    int next(Rng& rng) {
        if (size <= 0) refill(rng);
        int v = bag[static_cast<size_t>(--size)];
        last = v;
        return v;
    }
};

inline ReturnKind randomReturnKind(Rng& rng) {
    return static_cast<ReturnKind>(rng.pick(3));
}

// 猫身点击判定（不含拖动）
enum class ClickDecision { Ignore, Wake, RandomOnce };
inline ClickDecision decideCatClick(bool sleepingOrLieDown, bool waking, bool busy,
                                    bool moveActive, bool rightYarnActive, bool dragging) {
    if (waking) return ClickDecision::Ignore;
    if (sleepingOrLieDown) return ClickDecision::Wake;
    if (busy) return ClickDecision::Ignore;
    if (moveActive || rightYarnActive || dragging) return ClickDecision::Ignore;
    return ClickDecision::RandomOnce;
}

// ---------------------------------------------------------------------------
// 忙碌移动范围 / 速度 / 时长公式
// ---------------------------------------------------------------------------
struct RangeSpec {
    MoveRange tier = MoveRange::Medium;
    double R = 468.0;     // 最大半径（DIP）；fullscreen 时无意义
    bool fullscreen = false;
};

inline RangeSpec rangeFor(MoveRange tier, double workW, double workH) {
    RangeSpec s;
    s.tier = tier;
    const double M = std::min(workW, workH);
    switch (tier) {
        case MoveRange::Small: s.R = std::min(260.0, 0.25 * M); break;
        case MoveRange::Large: s.R = 0.70 * M; break;
        case MoveRange::Fullscreen: s.R = 0.0; s.fullscreen = true; break;
        default: s.R = std::min(480.0, 0.45 * M); break;
    }
    return s;
}
inline double minTargetDistance(const RangeSpec& s) {
    if (s.fullscreen) return 140.0;
    return std::min(140.0, 0.6 * s.R);
}
inline double pounceMinDistance(const RangeSpec& s) {
    if (!s.fullscreen && s.R < 180.0) return 0.75 * s.R;
    return std::max(minTargetDistance(s), 180.0);
}
inline double minTargetDistanceFor(const RangeSpec& s, bool pounce) {
    return pounce ? pounceMinDistance(s) : minTargetDistance(s);
}

inline double capRunFor(MoveRange tier) {
    switch (tier) {
        case MoveRange::Large: return 320.0;
        case MoveRange::Fullscreen: return 440.0;
        default: return 230.0;
    }
}
inline double capRollFor(MoveRange tier) {
    switch (tier) {
        case MoveRange::Large: return 260.0;
        case MoveRange::Fullscreen: return 280.0;
        default: return 230.0;
    }
}

inline double walkCruiseSpeed(double lengthDip) { return std::clamp(lengthDip * 0.5, 110.0, 140.0); }
inline double runCruiseSpeed(double lengthDip, MoveRange tier) {
    return std::clamp(lengthDip * 0.5, 205.0, capRunFor(tier));
}
inline double rollCruiseSpeed(double lengthDip, MoveRange tier) {
    return std::clamp(lengthDip * 0.5, 160.0, capRollFor(tier));
}
inline double pounceCruiseSpeed(double lengthDip, MoveRange tier) {
    return std::clamp(lengthDip * 0.5, 230.0, capRunFor(tier));
}
inline double wallCruiseSpeed(double lengthDip, MoveRange tier) {
    return std::clamp(lengthDip * 0.5, 205.0, capRunFor(tier));
}
inline double returnCruiseSpeed(ReturnKind kind, double lengthDip, MoveRange tier) {
    switch (kind) {
        case ReturnKind::Run: return runCruiseSpeed(lengthDip, tier);
        case ReturnKind::Roll: return rollCruiseSpeed(lengthDip, tier);
        default: return walkCruiseSpeed(lengthDip);
    }
}

// CC4W-35 非对称速度曲线（起步 0.58V、前 30% 平滑加速、35% 巡航、后 35% 减到 0.12V）
inline double moveSpeedAvgFactor() {
    constexpr double s0 = 0.58, s1 = 0.12, a = 0.30, b = 0.65;
    return a * (s0 + 1.0) * 0.5 + (b - a) + (1.0 - b) * (1.0 + s1) * 0.5;
}
inline double moveProgressFactor(double u) {
    constexpr double s0 = 0.58, s1 = 0.12, a = 0.30, b = 0.65;
    const double uc = std::clamp(u, 0.0, 1.0);
    const double avg = moveSpeedAvgFactor();
    double dist = 0.0;
    if (uc < a) {
        const double x = uc / a;
        dist = a * (s0 * x + (1.0 - s0) * (x * x * x - 0.5 * x * x * x * x));
    } else if (uc <= b) {
        dist = a * (s0 + 1.0) * 0.5 + (uc - a);
    } else {
        const double z = 1.0 - b;
        const double x = std::min(1.0, (uc - b) / z);
        dist = a * (s0 + 1.0) * 0.5 + (b - a) + z * (x - (1.0 - s1) * (x * x * x - 0.5 * x * x * x * x));
    }
    return std::clamp(dist / avg, 0.0, 1.0);
}
inline double moveLegDurationSec(double lengthDip, double cruiseDipPerSec) {
    return std::max(0.05, lengthDip / (std::max(1.0, cruiseDipPerSec) * moveSpeedAvgFactor()));
}
// Native TUNE_RUN_ON=185 以控制器步态速度（rq_*TA）计；不同屏幕方向的换算系数约 1.28–2.46。
// walk 需保持 <185（不进入 Run），故按当前屏幕切向方向保守限速（水平 ~131、垂直 ~68 DIP/s）。
inline double walkSafeScreenSpeed(Vec2 dir, double scale) {
    if (!(scale > 0.0)) scale = 0.78;
    double l = len(dir);
    if (l < 1e-9) return 131.0;
    const double dx = dir.x / l, dy = dir.y / l;
    const double wx = dx, wy = dy / kCatDV;
    const double W = std::hypot(wx, wy);
    const double q = std::atan2(wx, wy);
    const double TA = std::hypot(std::sin(q), std::cos(q) * 0.72);
    const double kPerV = (W * TA) / scale;
    return kPerV > 1e-9 ? (168.0 / kPerV) : 130.0;
}
inline double smooth01(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}
// 按进度（0..1 距离分数）的 CC4W-35 速度形状（walk 方向自适应限速用）：0.58 起步 -> 1 巡航 -> 0.12 收尾
inline double walkSpeedShape(double p) {
    p = std::clamp(p, 0.0, 1.0);
    if (p < 0.30) return 0.58 + 0.42 * smooth01(p / 0.30);
    if (p <= 0.65) return 1.0;
    return 1.0 - 0.88 * smooth01((p - 0.65) / 0.35);
}
// walk 实际时长上界（按最慢方向保守估计，仅用于安全超时）
inline double walkLegDurationUpperSec(double lengthDip) {
    return moveLegDurationSec(lengthDip, 66.0);
}

inline double safetyTimeoutSec(double tOutSec, double tRetSec, double fixedUpperSec, double graceSec = 5.0) {
    return 2.0 * (tOutSec + tRetSec) + fixedUpperSec + graceSec;
}
inline double sleepWakeDelayMs(Rng& rng, double minSec, double maxSec) {
    if (maxSec < minSec) std::swap(minSec, maxSec);
    minSec = std::max(0.001, minSec);
    maxSec = std::max(minSec, maxSec);
    return rng.range(minSec, maxSec) * 1000.0;
}

// ---------------------------------------------------------------------------
// 去程 4 点三次贝塞尔控制点采样（P0–P3 为直径的圆 ∩ 屏幕安全矩形）
// ---------------------------------------------------------------------------
struct CurveSample {
    bool usedFallback = false;
    Vec2 p1{}, p2{};
    double x1 = 0.25, x2 = 0.75; // 弦向比例
    double t1 = 0.0, t2 = 0.0;   // 圆内比例
    int s1 = 1, s2 = 1;
    int attempts = 0;
};
inline constexpr double kCurveX1Lo = 0.08, kCurveX1Hi = 0.28;
inline constexpr double kCurveX2Lo = 0.72, kCurveX2Hi = 0.92;
inline constexpr double kCurveTLo = 0.60, kCurveTHi = 1.00;
inline constexpr double kCurveTFloor = 0.30;

inline CurveSample sampleOutboundCurve(Rng& rng, Vec2 p0, Vec2 p3, const RectD& safe, int maxAttempts = 200) {
    CurveSample out;
    const Vec2 chord = p3 - p0;
    const double L = len(chord);
    if (L < 1e-6) {
        out.p1 = lerp(p0, p3, 0.28);
        out.p2 = lerp(p0, p3, 0.72);
        out.usedFallback = true;
        return out;
    }
    const Vec2 u = chord / L;
    const Vec2 n{-u.y, u.x};
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        out.attempts = attempt + 1;
        const double shrink = (attempt < 80) ? 1.0 : std::max(0.30, 1.0 - (attempt - 79) * 0.02);
        const double x1 = rng.range(kCurveX1Lo, kCurveX1Hi) * L;
        const double x2 = rng.range(kCurveX2Lo, kCurveX2Hi) * L;
        const double t1 = std::clamp(kCurveTFloor + (rng.range(kCurveTLo, kCurveTHi) - kCurveTFloor) * shrink,
                                     kCurveTFloor, 1.0);
        const double t2 = std::clamp(kCurveTFloor + (rng.range(kCurveTLo, kCurveTHi) - kCurveTFloor) * shrink,
                                     kCurveTFloor, 1.0);
        const int s1 = (rng.next() & 1u) ? 1 : -1;
        const int s2 = (rng.next() & 1u) ? 1 : -1;
        const double rx1 = std::max(0.0, x1 * (L - x1));
        const double rx2 = std::max(0.0, x2 * (L - x2));
        const double y1 = static_cast<double>(s1) * t1 * std::sqrt(rx1);
        const double y2 = static_cast<double>(s2) * t2 * std::sqrt(rx2);
        const Vec2 p1 = p0 + u * x1 + n * y1;
        const Vec2 p2 = p0 + u * x2 + n * y2;
        if (safe.contains(p1) && safe.contains(p2)) {
            out.p1 = p1;
            out.p2 = p2;
            out.x1 = x1 / L;
            out.x2 = x2 / L;
            out.t1 = t1;
            out.t2 = t2;
            out.s1 = s1;
            out.s2 = s2;
            return out;
        }
    }
    // 安全区极小时兜底：弦上点必在凸安全区内（圆内 t=0）
    out.usedFallback = true;
    // 兜底仍须让 P1/P2 落在安全区（WallStretch P3 在物理边缘、安全区外）
    out.p1 = safe.clamp(lerp(p0, p3, 0.28));
    out.p2 = safe.clamp(lerp(p0, p3, 0.72));
    out.x1 = 0.28; out.x2 = 0.72; out.t1 = out.t2 = 0.0;
    out.s1 = out.s2 = 1;
    return out;
}

// 目标点选取（Validity: 小/中/大在 [Lmin, R]；全屏在目标安全矩形内任意点且 ≥ Lmin）
struct TargetPick {
    Vec2 target{};
    double distance = 0.0;
    bool usedFallback = false;
    int coneDeg = 0;
};

inline Vec2 farthestCorner(const RectD& rect, Vec2 p) {
    Vec2 best{rect.l, rect.t};
    double bd = -1.0;
    const Vec2 corners[4] = {{rect.l, rect.t}, {rect.l, rect.b}, {rect.r, rect.t}, {rect.r, rect.b}};
    for (const auto& c : corners) {
        const double d = len(c - p);
        if (d > bd) { bd = d; best = c; }
    }
    return best;
}

inline TargetPick pickMoveTarget(Rng& rng, Vec2 p0, const RectD& targetRect, const RangeSpec& spec,
                                 Vec2 refDir, bool useRef, bool pounce) {
    TargetPick out;
    const double Lmin = minTargetDistanceFor(spec, pounce);
    const RectD rect = targetRect;
    if (spec.fullscreen) {
        for (int i = 0; i < 600; ++i) {
            Vec2 q{rng.range(rect.l, rect.r), rng.range(rect.t, rect.b)};
            const double d = len(q - p0);
            if (d >= Lmin) {
                out.target = q; out.distance = d; out.coneDeg = 180;
                return out;
            }
        }
        Vec2 c = farthestCorner(rect, p0);
        out.target = c; out.distance = len(c - p0); out.usedFallback = true; out.coneDeg = 180;
        return out;
    }
    const double R = spec.R;
    if (len(refDir) < 1e-9) { refDir = {1.0, 0.0}; }
    refDir = norm(refDir);
    const double baseAng = std::atan2(refDir.y, refDir.x);
    for (double coneDeg : {40.0, 75.0, 180.0}) {
        if (useRef || coneDeg >= 180.0) {
            for (int i = 0; i < 64; ++i) {
                const double spread = coneDeg * 3.14159265358979323846 / 180.0;
                const double ang = (coneDeg >= 180.0) ? rng.range(0.0, 6.283185307179586) : (baseAng + rng.range(-spread, spread));
                const double d = rng.range(Lmin, std::max(Lmin, R));
                const Vec2 q = p0 + Vec2{std::cos(ang), std::sin(ang)} * d;
                if (rect.contains(q)) {
                    out.target = q; out.distance = d; out.coneDeg = static_cast<int>(coneDeg);
                    return out;
                }
            }
        }
    }
    // 兜底：安全区内随机点，其次最远角
    for (int i = 0; i < 800; ++i) {
        Vec2 q{rng.range(rect.l, rect.r), rng.range(rect.t, rect.b)};
        const double d = len(q - p0);
        if (d >= Lmin && d <= R) {
            out.target = q; out.distance = d; out.usedFallback = true; out.coneDeg = 180;
            return out;
        }
    }
    Vec2 corner = farthestCorner(rect, p0);
    Vec2 dir = corner - p0;
    const double cd = len(dir);
    if (cd > 1e-9) {
        dir = dir / cd;
        const double d = std::clamp(cd, Lmin, std::max(Lmin, R));
        Vec2 q = p0 + dir * d;
        if (!rect.contains(q)) q = rect.clamp(q);
        out.target = q;
        out.distance = len(q - p0);
    } else {
        out.target = rect.clamp(p0);
        out.distance = 0.0;
    }
    out.usedFallback = true;
    out.coneDeg = 180;
    return out;
}

// 右键满 0.25s 放球/追球速度（DIP/s）：基准 0.78 缩放下 660，等比缩放
inline double yarnChaseSpeedDipPerSec(double scale) {
    return 660.0 * (scale / 0.78);
}
inline constexpr double kRightHoldYarnSec = 0.25;
inline constexpr double kYarnHoldMinSec = 1.2, kYarnHoldMaxSec = 1.8;
inline constexpr double kYarnFadeSec = 0.95;
inline constexpr double kRollTailLeadSec = 0.35;
inline constexpr double kRollMaxRate = 1800.0;
inline constexpr double kRightHoldMaxSec = 0.0; // 0 = 不自动取消（默认）

} // namespace dock
} // namespace cat
