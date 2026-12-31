#pragma once

// pet_core · 毛线球追球规则片段（C++17、仅标准库）
// 不耦合 CatController / 物理渲染：宿主可复用同一代理、曲线追球与 grab/hold/fade 规则。

#include "move.h"
#include "policy.h"
#include "types.h"
#include <algorithm>
#include <cmath>

namespace petcore {

// 右键满 0.25s 放球/追球速度（DIP/s）：基准 0.78 缩放下 660，等比缩放
inline double yarnChaseSpeedDipPerSec(double scale) {
    return kYarnChaseBaseSpeed * (scale / kYarnChaseBaseScale);
}

// 单步更新实时追球代理：从当前位置朝 target 以限速匀速推进，到点 <= 0.05 DIP 判定 arrive。
// 返回是否到达目标球心。
inline bool yarnProxyChaseStep(Vec2& proxy, Vec2 target, double scale, double dtSec) {
    const Vec2 d = target - proxy;
    const double dl = len(d);
    const double step = yarnChaseSpeedDipPerSec(scale) * dtSec;
    if (dl > 1e-9) {
        if (dl <= step) proxy = target;
        else proxy = proxy + d * (step / dl);
    }
    return len(target - proxy) <= kYarnArriveEps;
}

// 右键实时目标代理（Native 右键长按追球等价实现）
struct YarnProxyChaser {
    Vec2 proxy{};
    bool arrived = false;

    void reset() { proxy = {}; arrived = false; }
    void reset(Vec2 start) { proxy = start; arrived = false; }
    void setProxy(Vec2 p) { proxy = p; }

    // 推进一帧；结果写入 arrived，返回同一布尔值。
    bool step(Vec2 target, double scale, double dtSec) {
        arrived = yarnProxyChaseStep(proxy, target, scale, dtSec);
        return arrived;
    }
    bool update(Vec2 target, double scale, double dtSec) { return step(target, scale, dtSec); }

    // 单帧合成指针位移限幅（默认 145 DIP，保持 Native 不跳变语义）。
    void capStepFrom(Vec2 lastPointer, double maxStep = kYarnProxyMaxStep) {
        proxy = limitStep(lastPointer, proxy, maxStep);
    }
};

// 按时间进度（moveProgressFactor）在 4 点三次贝塞尔上推进代理。
inline Vec2 curvePointAtTimeProgressMs(const Bezier4& curve, double elapsedMs, double durationMs,
                                       bool* arrived = nullptr) {
    const double u = std::clamp(elapsedMs / std::max(1.0, durationMs), 0.0, 1.0);
    if (arrived) *arrived = (u >= 1.0);
    return curve.pointAtFraction(moveProgressFactor(u));
}

// 4 点三次贝塞尔曲线追球（宿主按时间驱动）
struct YarnCurveChase {
    Bezier4 curve;
    double elapsedMs = 0.0;
    double durationMs = 50.0;
    Vec2 proxy{};
    bool arrived = false;

    void begin(const Bezier4& b, double durationSec) {
        curve = b;
        durationMs = std::max(1.0, durationSec * 1000.0);
        elapsedMs = 0.0;
        proxy = curve.pointAtFraction(0.0);
        arrived = false;
    }
    void begin(const MovePlan& plan) { begin(plan.curve, plan.durationSec); }
    void reset() { elapsedMs = 0.0; proxy = curve.pointAtFraction(0.0); arrived = false; }

    // 按毫秒推进；到达后 proxy 固定为曲线末端。
    bool advanceMs(double dtMs) {
        elapsedMs += dtMs;
        if (elapsedMs >= durationMs) {
            elapsedMs = durationMs;
            proxy = curve.p3;
            arrived = true;
        } else {
            proxy = curvePointAtTimeProgressMs(curve, elapsedMs, durationMs, &arrived);
        }
        return arrived;
    }
    bool advance(double dtSec) { return advanceMs(dtSec * 1000.0); }

    // 直接设置已用时间（广播/状态同步场景）
    bool setElapsedMs(double ms) {
        elapsedMs = std::clamp(ms, 0.0, durationMs);
        if (elapsedMs >= durationMs) { proxy = curve.p3; arrived = true; }
        else proxy = curvePointAtTimeProgressMs(curve, elapsedMs, durationMs, &arrived);
        return arrived;
    }
};

// grab 条件：代理已到球心 + 鼻尖距离 <= kGrabDistScale*scale + 可选 resting gait 要求。
inline bool canGrabYarn(bool proxyAtGoal, double noseDistance, double scale,
                        bool restingGait, bool requireRestingGait = true) {
    if (!proxyAtGoal) return false;
    if (noseDistance > kGrabDistScale * scale) return false;
    if (requireRestingGait && !restingGait) return false;
    return true;
}

// 同一 hold/fade 规则辅助
inline double yarnHoldDurationMs(Rng& rng) {
    return rng.range(kYarnHoldMinSec, kYarnHoldMaxSec) * 1000.0;
}
inline double yarnFadeDurationMs() { return kYarnFadeSec * 1000.0; }

} // namespace petcore
