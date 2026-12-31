#pragma once

// pet_core · 移动数学：范围/速度/时长、去程曲线采样、目标点选取与曲线评估（C++17、仅标准库）
// 不依赖 CatController；MoveKind/ReturnKind 定义在 actions.h。

#include "actions.h"
#include "policy.h"
#include "types.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace petcore {

// 与 CatController 相同的鼻尖/指针偏移模型（world reach = REACH_Z + 1.8 = 41.8；屏幕 y 压缩 DV）。
inline constexpr double kCatReach = 41.8;
inline constexpr double kCatDV = 0.3746065934159120;
inline constexpr double kDockYawDefault = -0.7853981633974483; // -45°（上游初始朝向）

inline Vec2 noseOffset(double yaw, double scale) {
    return {kCatReach * scale * std::sin(yaw), kCatReach * scale * kCatDV * std::cos(yaw)};
}
inline Vec2 nosePoint(Vec2 root, double yaw, double scale) { return root + noseOffset(yaw, scale); }

inline ReturnKind randomReturnKind(Rng& rng) {
    return static_cast<ReturnKind>(rng.pick(3));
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
    const double l = len(dir);
    if (l < 1e-9) return 131.0;
    const double dx = dir.x / l, dy = dir.y / l;
    const double wx = dx, wy = dy / kCatDV;
    const double W = std::hypot(wx, wy);
    const double q = std::atan2(wx, wy);
    const double TA = std::hypot(std::sin(q), std::cos(q) * 0.72);
    const double kPerV = (W * TA) / scale;
    return kPerV > 1e-9 ? (kWalkSafeSpeed / kPerV) : 130.0;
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

// ---------------------------------------------------------------------------
// 四点三次贝塞尔（按弧长采样）
// ---------------------------------------------------------------------------
struct Bezier4 {
    Vec2 p0{}, p1{}, p2{}, p3{};
    std::vector<Vec2> pts;
    std::vector<double> cum;
    double length = 0.0;

    void setLine(Vec2 a, Vec2 b) {
        p0 = a;
        p3 = b;
        p1 = lerp(a, b, 1.0 / 3.0);
        p2 = lerp(a, b, 2.0 / 3.0);
        build(48);
    }
    void build(int segments = 48) {
        const int n = std::max(8, segments);
        pts.resize(static_cast<size_t>(n) + 1);
        cum.assign(static_cast<size_t>(n) + 1, 0.0);
        for (int i = 0; i <= n; ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(n);
            const double mt = 1.0 - t;
            const double b0 = mt * mt * mt, b1 = 3.0 * mt * mt * t, b2 = 3.0 * mt * t * t, b3 = t * t * t;
            Vec2 p{p0.x * b0 + p1.x * b1 + p2.x * b2 + p3.x * b3,
                   p0.y * b0 + p1.y * b1 + p2.y * b2 + p3.y * b3};
            pts[static_cast<size_t>(i)] = p;
            if (i > 0) {
                const Vec2 q = pts[static_cast<size_t>(i - 1)];
                cum[static_cast<size_t>(i)] = cum[static_cast<size_t>(i - 1)] + len(p - q);
            }
        }
        length = cum.back();
    }
    Vec2 pointAtFraction(double frac) const {
        if (pts.empty() || length <= 1e-9) return p0;
        const double s = std::clamp(frac, 0.0, 1.0) * length;
        if (s <= 0.0) return pts.front();
        if (s >= length) return pts.back();
        size_t lo = 0, hi = cum.size() - 1;
        while (lo + 1 < hi) {
            const size_t mid = (lo + hi) / 2;
            if (cum[mid] <= s) lo = mid; else hi = mid;
        }
        const double span = cum[hi] - cum[lo];
        const double a = span > 1e-12 ? (s - cum[lo]) / span : 0.0;
        return lerp(pts[lo], pts[hi], a);
    }
    Vec2 tangentAt(double frac) const {
        const double d = 0.005;
        const Vec2 a = pointAtFraction(std::clamp(frac - d, 0.0, 1.0));
        const Vec2 b = pointAtFraction(std::clamp(frac + d, 0.0, 1.0));
        return norm(b - a);
    }
};

struct CurveStats {
    double lengthRatio = 1.0;
    double maxDepth = 0.0;
    double startAngleDeg = 0.0;
    double arrivalAngleDeg = 0.0;
    bool insideSafe = true;
};
inline CurveStats curveStats(const Bezier4& b, Vec2 p0, Vec2 p3, const RectD* safe = nullptr) {
    CurveStats s;
    const double L = std::max(1e-9, len(p3 - p0));
    s.lengthRatio = b.length / L;
    const Vec2 u = (p3 - p0) / L;
    const Vec2 n{-u.y, u.x};
    double depth = 0.0;
    for (const auto& q : b.pts) {
        depth = std::max(depth, std::fabs(dot(q - p0, n)));
        if (safe && !safe->contains(q, 1e-4)) s.insideSafe = false;
    }
    s.maxDepth = depth / L;
    const Vec2 t0 = b.tangentAt(0.0);
    const Vec2 t1 = b.tangentAt(1.0);
    s.startAngleDeg = std::acos(std::clamp(dot(t0, u), -1.0, 1.0)) * 180.0 / kPi;
    s.arrivalAngleDeg = std::acos(std::clamp(dot(t1, u), -1.0, 1.0)) * 180.0 / kPi;
    return s;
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
                const double spread = coneDeg * kPi / 180.0;
                const double ang = (coneDeg >= 180.0) ? rng.range(0.0, kTwoPi) : (baseAng + rng.range(-spread, spread));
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

// ---------------------------------------------------------------------------
// 移动计划（不含 Controller / 渲染状态）
// ---------------------------------------------------------------------------
struct MovePlan {
    MoveKind kind = MoveKind::Walk;
    Vec2 p0{}, p1{}, p2{}, p3{};
    Bezier4 curve;
    double length = 0.0;
    double cruise = 140.0;
    double durationSec = 0.05;
    int wallSide = 0;
    bool usedCurveFallback = false;
};

inline MovePlan makeMovePlan(MoveKind kind, Vec2 p0, const CurveSample& cs, Vec2 p3,
                             MoveRange tier, int wallSide = 0) {
    MovePlan plan;
    plan.kind = kind;
    plan.p0 = p0; plan.p1 = cs.p1; plan.p2 = cs.p2; plan.p3 = p3;
    plan.curve.p0 = p0; plan.curve.p1 = cs.p1; plan.curve.p2 = cs.p2; plan.curve.p3 = p3;
    plan.curve.build(48);
    plan.length = plan.curve.length;
    plan.wallSide = wallSide;
    plan.usedCurveFallback = cs.usedFallback;
    switch (kind) {
        case MoveKind::Walk: plan.cruise = walkCruiseSpeed(plan.length); break;
        case MoveKind::Run: plan.cruise = runCruiseSpeed(plan.length, tier); break;
        case MoveKind::Roll: plan.cruise = rollCruiseSpeed(plan.length, tier); break;
        case MoveKind::Yarn: plan.cruise = runCruiseSpeed(plan.length, tier); break;
        case MoveKind::PounceWiggle: plan.cruise = pounceCruiseSpeed(plan.length, tier); break;
        case MoveKind::WallStretch: plan.cruise = wallCruiseSpeed(plan.length, tier); break;
    }
    plan.durationSec = (kind == MoveKind::Walk) ? walkLegDurationUpperSec(plan.length)
                                                : moveLegDurationSec(plan.length, plan.cruise);
    return plan;
}

} // namespace petcore
