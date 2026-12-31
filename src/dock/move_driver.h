#pragma once

// CatCursor-Native · MoveDriver：四点三次贝塞尔/直线按弧长推进、合成指针逐帧驱动真实 CatController。
// 6 项 Move：walk / run / roll / yarn / PounceWiggle / WallStretch；回程独立随机 walk/run/roll 直线。

#include "behavior.h"
#include "../cat_controller.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace cat {
namespace dock {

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
    s.startAngleDeg = std::acos(std::clamp(dot(t0, u), -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
    s.arrivalAngleDeg = std::acos(std::clamp(dot(t1, u), -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
    return s;
}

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

enum class MovePhase {
    Idle, Outbound, YarnGrabWait, YarnHold, YarnFade, Dwell, WallAction,
    PounceWindup, PounceDash, TurnHome, Return, Settle
};

enum MoveEventBits : int {
    ME_None = 0,
    ME_Start = 1,
    ME_GrabYarn = 2,
    ME_DropYarn = 4,
    ME_WallTriggered = 8,
    ME_Finished = 16,
    ME_Timeout = 32,
    ME_NeedReanchor = 64
};

class MoveDriver {
public:
    bool active = false;
    MoveKind kind = MoveKind::Walk;
    MovePhase phase = MovePhase::Idle;
    int wallSide = 0;
    bool wallTriggered = false;
    bool wallSawActive = false;
    bool pounceSawWiggle = false;
    MovePlan plan;
    Vec2 home{};
    double scale = 0.78;
    MoveRange tier = MoveRange::Medium;

    Vec2 pointer{};      // 当前合成指针位置（监视器 DIP）
    Vec2 lastTarget{};   // 去程目标 P3
    double deadlineAt = 0.0;
    double phaseAt = 0.0;
    double elapsedOutMs = 0.0;
    double outDurMs = 0.0;
    double outWalkFrac = 0.0;
    double retWalkFrac = 0.0;
    double holdUntilMs = 0.0;
    double fadeUntilMs = 0.0;
    ReturnKind retKind = ReturnKind::Walk;
    Bezier4 retLine;
    double retCruise = 140.0;
    double retDurMs = 0.0;
    double retElapsedMs = 0.0;
    Vec2 retTargetPtr{};
    int events = 0;
    bool lastTimedOut = false;
    double fixedUpperSec = 0.5;
    uint64_t frameCount = 0;
    double lastStepDip = 0.0;
    double fixedHoldSec = 0.0;

    bool restingFrame(const cat::CatController::FrameOut& f) const {
        return std::strcmp(f.state, "idle") == 0 || std::strcmp(f.state, "sit") == 0;
    }
    static double wrapAngle(double a) {
        while (a > 3.14159265358979323846) a -= 6.28318530717958647692;
        while (a < -3.14159265358979323846) a += 6.28318530717958647692;
        return a;
    }

    void begin(cat::CatController* ctrl, const MovePlan& p, Vec2 homeRoot, double catScale,
               MoveRange rangeTier, Rng& rng, double nowMs, double fixedUpper) {
        active = true;
        kind = p.kind;
        plan = p;
        phase = MovePhase::Outbound;
        wallSide = p.wallSide;
        wallTriggered = false;
        wallSawActive = false;
        pounceSawWiggle = false;
        home = homeRoot;
        scale = catScale;
        tier = rangeTier;
        pointer = p.p0;
        lastTarget = p.p3;
        elapsedOutMs = 0.0;
        outDurMs = plan.durationSec * 1000.0;
        outWalkFrac = 0.0;
        retWalkFrac = 0.0;
        phaseAt = nowMs;
        retKind = ReturnKind::Walk;
        retElapsedMs = 0.0;
        retDurMs = 0.0;
        events = ME_Start;
        lastTimedOut = false;
        fixedUpperSec = fixedUpper;
        frameCount = 0;
        lastStepDip = 0.0;
        fixedHoldSec = 0.0;

        // 安全超时预算：理论去程 + 回程按最慢 walk 估计（目标到停靠点）+ 固定段 + 5s 宽限
        const double distToHome = len(homeRoot - p.p3);
        const double retEstMaxSec = walkLegDurationUpperSec(distToHome);
        deadlineAt = nowMs + 1000.0 * safetyTimeoutSec(plan.durationSec, retEstMaxSec, fixedUpperSec, 5.0);

        if (kind == MoveKind::PounceWiggle) {
            phase = MovePhase::PounceWindup;
            phaseAt = nowMs;
            // 蓄力期间“驱动保持目标点”：Native PounceWiggle 要求指针距离 >85 才不取消，
            // 并在 0.68s 后 startDash 朝当前指针冲刺。此处一次性把指针放到目标点（不是逐帧喂远点），
            // 随后每帧保持不动，因此 lastStepDip=0。注意必须在 CatController 的 pointer 历史仍新鲜时设置，
            // 这样不会触发 jumped/dash（jumped 需要距上次 pointerMove >70ms）。
            pointer = p.p3;
            lastPointer_ = pointer;
            if (ctrl) {
                ctrl->pointerMove(pointer.x, pointer.y, nowMs);
                ctrl->trigger(cat::ClipId::PounceWiggle);
            }
        } else {
            lastPointer_ = pointer;
            if (ctrl) ctrl->pointerMove(pointer.x, pointer.y, nowMs);
        }
    }

    void abort() {
        active = false;
        phase = MovePhase::Idle;
        events = 0;
    }

    // 每帧在 ctrl->update 之前调用：依据上一帧 FrameOut 推进状态，并喂入本帧合成指针/滚动输入。
    void update(cat::CatController* ctrl, const cat::CatController::FrameOut& prev, double nowMs,
                double dtSec, Rng& rng) {
        events = 0;
        if (!active || !ctrl) return;
        dtSec = std::clamp(dtSec, 0.001, 0.05);
        const double dtMs = dtSec * 1000.0;
        ++frameCount;

        if (nowMs > deadlineAt) {
            lastTimedOut = true;
            active = false;
            phase = MovePhase::Idle;
            events = ME_Timeout;
            return;
        }

        double scrollDelta = 0.0;
        auto rollDrive = [&](double elapsedMs, double durMs) {
            const double driveDur = std::max(150.0, durMs - kRollTailLeadSec * 1000.0);
            if (elapsedMs >= driveDur) return;
            const double uu = std::clamp(elapsedMs / driveDur, 0.0, 1.0);
            const double s = std::sin(3.14159265358979323846 * uu);
            const double intensity = 0.12 + 0.88 * s * s;
            scrollDelta = std::max(0.01, intensity * kRollMaxRate * dtSec);
        };

        auto beginTurnHome = [&]() {
            phase = MovePhase::TurnHome;
            phaseAt = nowMs;
        };

        auto beginReturn = [&](const cat::CatController::FrameOut& f) {
            const Vec2 root{f.x, f.y};
            const Vec2 d = home - root;
            const double dist = len(d);
            if (dist <= 2.0) {
                phase = MovePhase::Settle;
                phaseAt = nowMs;
                return;
            }
            const double qDir = std::atan2(d.x, d.y / kCatDV);
            retTargetPtr = home + noseOffset(qDir, scale);
            const Vec2 ptrStart = pointer;
            const double L = len(retTargetPtr - ptrStart);
            if (L < 0.5) {
                phase = MovePhase::Settle;
                phaseAt = nowMs;
                return;
            }
            retKind = randomReturnKind(rng);
            retCruise = returnCruiseSpeed(retKind, L, tier);
            retDurMs = (retKind == ReturnKind::Walk)
                           ? walkLegDurationUpperSec(L) * 1000.0
                           : moveLegDurationSec(L, retCruise) * 1000.0;
            retLine.setLine(ptrStart, retTargetPtr);
            retElapsedMs = 0.0;
            retWalkFrac = 0.0;
            phase = MovePhase::Return;
            phaseAt = nowMs;
            // 回程独立预算，避免去程/等待耗掉后回程被误超时
            deadlineAt = std::max(deadlineAt, nowMs + 1000.0 * (2.0 * (retDurMs / 1000.0) + 5.0 + 1.5));
        };

        switch (phase) {
            case MovePhase::Outbound: {
                bool done = false;
                if (kind == MoveKind::Walk) {
                    // 方向自适应限速（保持 Native walk 步态，不进入 Run）
                    const Vec2 tangent = plan.curve.tangentAt(outWalkFrac);
                    const double safe = walkSafeScreenSpeed(tangent, scale);
                    const double speed = std::min(plan.cruise * walkSpeedShape(outWalkFrac), safe);
                    const double stepDip = std::max(0.0, speed) * dtSec;
                    outWalkFrac += stepDip / std::max(1e-6, plan.curve.length);
                    if (outWalkFrac >= 1.0) {
                        outWalkFrac = 1.0;
                        done = true;
                        pointer = plan.p3;
                    } else {
                        pointer = plan.curve.pointAtFraction(outWalkFrac);
                    }
                    elapsedOutMs = outWalkFrac * outDurMs;
                } else {
                    elapsedOutMs += dtMs;
                    const double u = std::clamp(elapsedOutMs / std::max(1.0, outDurMs), 0.0, 1.0);
                    pointer = plan.curve.pointAtFraction(moveProgressFactor(u));
                    if (kind == MoveKind::Roll) rollDrive(elapsedOutMs, outDurMs);
                    done = (u >= 1.0);
                    if (done) { pointer = plan.p3; elapsedOutMs = outDurMs; }
                }
                if (done) {
                    if (kind == MoveKind::Yarn) { phase = MovePhase::YarnGrabWait; phaseAt = nowMs; }
                    else { phase = MovePhase::Dwell; phaseAt = nowMs; }
                }
                break;
            }
            case MovePhase::YarnGrabWait: {
                pointer = plan.p3;
                const double away = prev.away;
                const bool idleGait = std::strcmp(prev.state, "idle") == 0 || std::strcmp(prev.state, "sit") == 0;
                if (away <= 34.0 * scale && idleGait) {
                    const bool ok = ctrl->grab(24.65, 17.0 * scale * 0.9271838545667874);
                    if (ok) {
                        events |= ME_GrabYarn;
                        phase = MovePhase::YarnHold;
                        phaseAt = nowMs;
                        holdUntilMs = nowMs + rng.range(kYarnHoldMinSec, kYarnHoldMaxSec) * 1000.0;
                    }
                }
                break;
            }
            case MovePhase::YarnHold: {
                pointer = plan.p3;
                if (nowMs >= holdUntilMs) {
                    ctrl->drop();
                    events |= ME_DropYarn;
                    phase = MovePhase::YarnFade;
                    phaseAt = nowMs;
                    fadeUntilMs = nowMs + kYarnFadeSec * 1000.0;
                }
                break;
            }
            case MovePhase::YarnFade: {
                pointer = plan.p3;
                if (nowMs >= fadeUntilMs) { phase = MovePhase::Dwell; phaseAt = nowMs; }
                break;
            }
            case MovePhase::Dwell: {
                pointer = plan.p3;
                if (restingFrame(prev) || nowMs - phaseAt >= 1300.0) {
                    if (kind == MoveKind::WallStretch && !wallTriggered) {
                        wallTriggered = true;
                        ctrl->triggerWallStretch(wallSide);
                        events |= ME_WallTriggered;
                        phase = MovePhase::WallAction;
                        wallSawActive = false;
                        phaseAt = nowMs;
                    } else {
                        beginTurnHome();
                    }
                }
                break;
            }
            case MovePhase::WallAction: {
                pointer = plan.p3;
                if (std::strcmp(prev.state, "wallStretch") == 0) wallSawActive = true;
                const bool ended = wallSawActive && std::strcmp(prev.state, "wallStretch") != 0;
                if (ended || nowMs - phaseAt > 5600.0) {
                    ctrl->trigger(cat::ClipId::Idle); // 结束后 Native 会落到 Sit；先站起再转向/回程
                    phase = MovePhase::Dwell;
                    phaseAt = nowMs;
                }
                break;
            }
            case MovePhase::PounceWindup: {
                pointer = plan.p3;
                if (std::strcmp(prev.state, "pounceWiggle") == 0) pounceSawWiggle = true;
                const bool ended = pounceSawWiggle && std::strcmp(prev.state, "pounceWiggle") != 0;
                if (ended || nowMs - phaseAt > 1100.0) {
                    phase = MovePhase::PounceDash;
                    phaseAt = nowMs;
                }
                break;
            }
            case MovePhase::PounceDash: {
                pointer = plan.p3;
                const bool arrived = restingFrame(prev) && prev.away <= 22.0 * scale;
                if (arrived || nowMs - phaseAt > 4000.0) {
                    phase = MovePhase::Dwell;
                    phaseAt = nowMs;
                }
                break;
            }
            case MovePhase::TurnHome: {
                const Vec2 root{prev.x, prev.y};
                const double dx = home.x - root.x, dy = home.y - root.y;
                const double dist = std::hypot(dx, dy);
                if (dist <= 2.0) {
                    phase = MovePhase::Settle;
                    phaseAt = nowMs;
                    break;
                }
                const double targetYaw = std::atan2(dx, dy / kCatDV);
                double cur = prev.pose.root.yaw;
                const double diff = wrapAngle(targetYaw - cur);
                const double maxStep = 7.0 * dtSec;
                if (std::fabs(diff) <= maxStep) cur = targetYaw;
                else cur += (diff > 0.0 ? maxStep : -maxStep);
                pointer = root + noseOffset(cur, scale);
                if (std::fabs(diff) <= 0.06 || nowMs - phaseAt > 1200.0) beginReturn(prev);
                break;
            }
            case MovePhase::Return: {
                bool done = false;
                if (retKind == ReturnKind::Walk) {
                    const Vec2 tangent = retLine.tangentAt(retWalkFrac);
                    const double safe = walkSafeScreenSpeed(tangent, scale);
                    const double speed = std::min(retCruise * walkSpeedShape(retWalkFrac), safe);
                    const double stepDip = std::max(0.0, speed) * dtSec;
                    retWalkFrac += stepDip / std::max(1e-6, retLine.length);
                    if (retWalkFrac >= 1.0) {
                        retWalkFrac = 1.0;
                        pointer = retTargetPtr;
                        done = true;
                    } else {
                        pointer = retLine.pointAtFraction(retWalkFrac);
                    }
                    retElapsedMs = retWalkFrac * retDurMs;
                } else {
                    retElapsedMs += dtMs;
                    const double u = std::clamp(retElapsedMs / std::max(1.0, retDurMs), 0.0, 1.0);
                    pointer = retLine.pointAtFraction(moveProgressFactor(u));
                    if (retKind == ReturnKind::Roll) rollDrive(retElapsedMs, retDurMs);
                    done = (u >= 1.0);
                }
                if (done) {
                    pointer = retTargetPtr;
                    phase = MovePhase::Settle;
                    phaseAt = nowMs;
                }
                break;
            }
            case MovePhase::Settle: {
                const Vec2 root{prev.x, prev.y};
                const double err = std::hypot(root.x - home.x, root.y - home.y);
                if (err <= 2.0) {
                    active = false;
                    phase = MovePhase::Idle;
                    events |= ME_Finished;
                    pointer = root + noseOffset(prev.pose.root.yaw, scale);
                    break;
                }
                if (nowMs - phaseAt > 1400.0) {
                    active = false;
                    phase = MovePhase::Idle;
                    events |= ME_NeedReanchor | ME_Finished;
                    break;
                }
                // 平滑修正：保持当前鼻尖相对偏移，把指针目标平移到 home 对齐处
                const Vec2 offset = pointer - root;
                const Vec2 want = home + offset;
                const Vec2 d = want - pointer;
                const double dl = len(d);
                const double maxStep = std::max(2.0, 220.0 * dtSec);
                if (dl <= maxStep) pointer = want;
                else pointer = pointer + d * (maxStep / dl);
                break;
            }
            default: break;
        }

        // 安全限幅：单帧合成指针位移 < 150 DIP（Pounce/回程等也不得跳变）
        {
            const Vec2 dp = pointer - lastPointer_;
            const double stepLen = len(dp);
            lastStepDip = stepLen;
            if (stepLen > 145.0) {
                pointer = lastPointer_ + dp * (145.0 / stepLen);
            }
        }
        lastPointer_ = pointer;
        ctrl->pointerMove(pointer.x, pointer.y, nowMs);
        if (scrollDelta > 0.0) ctrl->scroll(0.0, scrollDelta, nowMs);
    }

private:
    Vec2 lastPointer_{};
};

} // namespace dock
} // namespace cat
