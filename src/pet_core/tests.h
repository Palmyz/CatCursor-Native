#pragma once

// pet_core · 共享纯逻辑自测（C++17、仅标准库、不依赖 CatController）
// 宿主注入 `check(bool ok, const char* name)` 即可运行：petcore::tests::runAll(check)。

#include "actions.h"
#include "move.h"
#include "policy.h"
#include "types.h"
#include "yarn.h"
#include <array>
#include <cmath>
#include <string>

namespace petcore {
namespace tests {

template <class CheckFn>
inline void runAll(CheckFn&& check) {
    // ---------- types ----------
    {
        const Vec2 a{3.0, 4.0};
        check(std::fabs(len(a) - 5.0) < 1e-9, "pet_core: Vec2 len 3-4-5");
        const Vec2 b = norm(a);
        check(std::fabs(b.x - 0.6) < 1e-9 && std::fabs(b.y - 0.8) < 1e-9, "pet_core: Vec2 norm");
        const Vec2 c = lerp(Vec2{0.0, 0.0}, Vec2{10.0, 20.0}, 0.25);
        check(std::fabs(c.x - 2.5) < 1e-9 && std::fabs(c.y - 5.0) < 1e-9, "pet_core: Vec2 lerp");
        check(std::fabs(dot(a, Vec2{1.0, -2.0}) + 5.0) < 1e-9, "pet_core: Vec2 dot");
        const Vec2 lim = limitStep(Vec2{0.0, 0.0}, Vec2{300.0, 400.0}, 50.0);
        check(std::fabs(len(lim) - 50.0) < 1e-9, "pet_core: limitStep caps length");

        const RectD r{0.0, 0.0, 100.0, 50.0};
        check(r.contains(Vec2{100.0, 50.0}) && !r.contains(Vec2{101.0, 10.0}), "pet_core: RectD contains");
        const Vec2 cl = r.clamp(Vec2{-5.0, 80.0});
        check(cl.x == 0.0 && cl.y == 50.0, "pet_core: RectD clamp");
        const RectD in = intersectRect(r, RectD{10.0, 10.0, 200.0, 20.0});
        check(in.l == 10.0 && in.r == 100.0 && in.t == 10.0 && in.b == 20.0, "pet_core: intersectRect");
        check(std::fabs(r.w() - 100.0) < 1e-9 && std::fabs(r.h() - 50.0) < 1e-9, "pet_core: RectD size");

        check(std::fabs(wrapAngle(3.14159265358979323846 * 3.0) - 3.14159265358979323846) < 1e-9,
              "pet_core: wrapAngle");
        Rng r1(12345), r2(12345);
        check(r1.next() == r2.next() && r1.unit() == r2.unit(), "pet_core: Rng seed deterministic");
        const double u = r1.unit();
        check(u >= 0.0 && u < 1.0, "pet_core: Rng unit range");
    }
    // ---------- actions / caps / bag / click ----------
    {
        check(kBusyPoolSize == 16 && kCoreBusyPoolSize == 10, "pet_core: pool sizes 16/10");
        check(std::string(poolName(0)) == "walk" && std::string(poolName(15)) == "BigStretch",
              "pet_core: pool names");
        check(std::string(moveKindName(MoveKind::Yarn)) == "yarn" &&
              std::string(returnKindName(ReturnKind::Roll)) == "roll", "pet_core: kind names");
        MoveKind mk = MoveKind::Walk;
        check(isMovePoolId(5) && !isMovePoolId(6) && poolIdToMoveKind(4, mk) && mk == MoveKind::PounceWiggle,
              "pet_core: poolIdToMoveKind");

        const std::vector<int> full = busyPool(kCapsNative);
        const std::vector<int> core = busyPool(kCapsCore);
        bool fullOk = full.size() == 16;
        for (int i = 0; i < 16 && fullOk; ++i) fullOk = (full[static_cast<size_t>(i)] == i);
        check(fullOk, "pet_core: full busyPool order 0..15");
        const std::vector<int> expectCore = {0, 1, 2, 3, 6, 7, 8, 9, 10, 11};
        check(core == expectCore, "pet_core: core busyPool 10 order");
        check(kCoreBusyPool.size() == 10 && kCoreBusyPool[4] == 6 && kFullBusyPool.size() == 16,
              "pet_core: pool constants");

        {
            BusyBag bag;
            Rng rng(20261231);
            bool permOk = true, repeatOk = true;
            int last = -1;
            std::array<int, 16> counts{};
            for (int round = 0; round < 20; ++round) {
                std::array<int, 16> seen{};
                for (int i = 0; i < 16; ++i) {
                    const int id = bag.next(rng);
                    if (id == last) repeatOk = false;
                    last = id;
                    if (id < 0 || id >= 16) permOk = false;
                    else { seen[static_cast<size_t>(id)]++; counts[static_cast<size_t>(id)]++; }
                }
                for (int i = 0; i < 16; ++i) if (seen[static_cast<size_t>(i)] != 1) permOk = false;
            }
            check(permOk, "pet_core: BusyBag 16 permutation");
            check(repeatOk, "pet_core: BusyBag 16 no consecutive repeat");
            bool uniform = true;
            for (int i = 0; i < 16; ++i) if (counts[static_cast<size_t>(i)] != 20) uniform = false;
            check(uniform, "pet_core: BusyBag 16 uniform");
        }
        {
            BusyBag bag = BusyBag::forCaps(kCapsCore);
            Rng rng(777);
            bool rangeOk = true, permOk = true, repeatOk = true;
            int last = -1;
            for (int round = 0; round < 10; ++round) {
                std::array<int, 16> seen{};
                for (int i = 0; i < 10; ++i) {
                    const int id = bag.next(rng);
                    if (id == last) repeatOk = false;
                    last = id;
                    if (!poolAllowed(id, kCapsCore)) rangeOk = false;
                    else { seen[static_cast<size_t>(id)]++; }
                }
                for (int id : expectCore) if (seen[static_cast<size_t>(id)] != 1) permOk = false;
            }
            check(rangeOk && permOk, "pet_core: BusyBag core 10 permutation/filter");
            check(repeatOk, "pet_core: BusyBag core 10 no consecutive repeat");
        }
        check(decideCatClick(true, false, false, false, false, false) == ClickDecision::Wake,
              "pet_core: click sleep wake");
        check(decideCatClick(false, true, false, false, false, false) == ClickDecision::Ignore,
              "pet_core: click waking ignore");
        check(decideCatClick(false, false, true, false, false, false) == ClickDecision::Ignore,
              "pet_core: click busy ignore");
        check(decideCatClick(false, false, false, true, false, false) == ClickDecision::Ignore,
              "pet_core: click move ignore");
        check(decideCatClick(false, false, false, false, true, false) == ClickDecision::Ignore,
              "pet_core: click right yarn ignore");
        check(decideCatClick(false, false, false, false, false, true) == ClickDecision::Ignore,
              "pet_core: click drag ignore");
        check(decideCatClick(false, false, false, false, false, false) == ClickDecision::RandomOnce,
              "pet_core: click idle random");
        {
            Rng rng(99);
            int last = -1;
            bool ok = true;
            for (int i = 0; i < 200; ++i) {
                const int id = pickClickRandom(rng, 16, last);
                if (id < 0 || id >= 16 || id == last) ok = false;
                last = id;
            }
            check(ok, "pet_core: pickClickRandom range/no repeat");
        }
    }
    // ---------- policy ----------
    {
        const PolicyConfig d = PolicyConfig::defaults();
        check(d.busyMoveRange == MoveRange::Medium && d.sleepAutoWake &&
              d.opencodeEnabled && d.qoderEnabled && d.dshEnabled &&
              d.sleepAfterSec == 60.0 && d.sleepWakeMinSec == 60.0 && d.sleepWakeMaxSec == 600.0 &&
              d.busyGapSec == 3.0 && d.busyOrientSec == 0.6 && d.busyGraceSec == 3.0,
              "pet_core: PolicyConfig defaults");
        check(std::string(moveRangeKey(MoveRange::Small)) == "small" &&
              std::string(moveRangeKey(MoveRange::Medium)) == "medium" &&
              std::string(moveRangeKey(MoveRange::Large)) == "large" &&
              std::string(moveRangeKey(MoveRange::Fullscreen)) == "fullscreen",
              "pet_core: moveRangeKey");
        check(parseMoveRange("small") == MoveRange::Small && parseMoveRange("large") == MoveRange::Large &&
              parseMoveRange("fullscreen") == MoveRange::Fullscreen &&
              parseMoveRange("bogus") == MoveRange::Medium, "pet_core: parseMoveRange");
        check(moveRangeIndex(MoveRange::Large) == 2 && moveRangeFromIndex(0) == MoveRange::Small &&
              moveRangeFromIndex(2) == MoveRange::Large && moveRangeFromIndex(9) == MoveRange::Fullscreen,
              "pet_core: moveRange index mapping");
        PolicyConfig p;
        p.sleepAfterSec = 0.0; p.sleepWakeMinSec = 500.0; p.sleepWakeMaxSec = 100.0;
        p.busyGapSec = 99999.0; p.busyOrientSec = -5.0;
        p.normalize();
        check(p.sleepAfterSec >= 0.05 && p.sleepWakeMaxSec >= p.sleepWakeMinSec &&
              p.busyGapSec <= 3600.0 && p.busyOrientSec >= 0.0, "pet_core: PolicyConfig normalize");
        Rng rng(321);
        bool rangeOk = true;
        for (int i = 0; i < 100; ++i) {
            const double ms = sleepWakeDelayMs(rng, 60.0, 600.0);
            if (ms < 60000.0 || ms > 600000.0) rangeOk = false;
        }
        check(rangeOk, "pet_core: sleepWakeDelayMs range");
        check(kRightHoldYarnSec == 0.25 && kYarnHoldMinSec == 1.2 && kYarnHoldMaxSec == 1.8 &&
              kYarnFadeSec == 0.95 && kGrabDistScale == 34.0 && kRollTailLeadSec == 0.35 &&
              kRollMaxRate == 1800.0 && kRightHoldMaxSec == 0.0,
              "pet_core: shared timing constants");
    }
    // ---------- move math ----------
    {
        const RangeSpec sm = rangeFor(MoveRange::Small, 1920.0, 1040.0);
        const RangeSpec md = rangeFor(MoveRange::Medium, 1920.0, 1040.0);
        const RangeSpec lg = rangeFor(MoveRange::Large, 1920.0, 1040.0);
        const RangeSpec fs = rangeFor(MoveRange::Fullscreen, 1920.0, 1040.0);
        check(std::fabs(sm.R - 260.0) < 1e-9 && std::fabs(md.R - 468.0) < 1e-9 &&
              std::fabs(lg.R - 728.0) < 1e-9 && fs.fullscreen && fs.R == 0.0,
              "pet_core: rangeFor tiers");
        const RangeSpec tiny{MoveRange::Small, 100.0, false};
        check(std::fabs(minTargetDistance(md) - 140.0) < 1e-9 &&
              std::fabs(minTargetDistance(tiny) - 60.0) < 1e-9 &&
              std::fabs(pounceMinDistance(tiny) - 75.0) < 1e-9,
              "pet_core: target min distances");
        check(std::fabs(walkCruiseSpeed(300.0) - 140.0) < 1e-9 &&
              std::fabs(runCruiseSpeed(1000.0, MoveRange::Large) - 320.0) < 1e-9 &&
              std::fabs(rollCruiseSpeed(1000.0, MoveRange::Fullscreen) - 280.0) < 1e-9 &&
              std::fabs(pounceCruiseSpeed(300.0, MoveRange::Medium) - 230.0) < 1e-9 &&
              std::fabs(returnCruiseSpeed(ReturnKind::Walk, 250.0, MoveRange::Medium) - 125.0) < 1e-9,
              "pet_core: cruise speed formulas");
        check(std::fabs(moveProgressFactor(0.0)) < 1e-9 && std::fabs(moveProgressFactor(1.0) - 1.0) < 1e-9,
              "pet_core: moveProgressFactor endpoints");
        bool mono = true;
        double prev = -1.0;
        for (int i = 0; i <= 80; ++i) {
            const double v = moveProgressFactor(i / 80.0);
            if (v + 1e-9 < prev) mono = false;
            prev = v;
        }
        check(mono, "pet_core: moveProgressFactor monotonic");
        check(walkSafeScreenSpeed(Vec2{1.0, 0.0}, 0.78) > 0.0 &&
              smooth01(0.0) == 0.0 && smooth01(1.0) == 1.0 &&
              std::fabs(walkSpeedShape(0.0) - 0.58) < 1e-9 &&
              std::fabs(walkSpeedShape(0.5) - 1.0) < 1e-9, "pet_core: walk speed helpers");
        check(std::fabs(safetyTimeoutSec(10.0, 20.0, 2.0) - 67.0) < 1e-9, "pet_core: safetyTimeoutSec");

        Rng rng(20261231);
        const RectD safe{90.0, 90.0, 1830.0, 950.0};
        const RectD targetRect{120.0, 120.0, 1800.0, 920.0};
        const Vec2 p0{1770.0, 900.0};
        const Vec2 ref{900.0 - p0.x, 520.0 - p0.y};
        const TargetPick tp = pickMoveTarget(rng, p0, targetRect, md, ref, true, false);
        check(targetRect.contains(tp.target, 0.05) && tp.distance >= 140.0 - 1e-6 &&
              tp.distance <= 468.0 + 1e-6, "pet_core: pickMoveTarget medium range");
        const CurveSample cs = sampleOutboundCurve(rng, p0, tp.target, safe);
        check(!cs.usedFallback && safe.contains(cs.p1) && safe.contains(cs.p2),
              "pet_core: sampleOutboundCurve in safe rect");
        const MovePlan plan = makeMovePlan(MoveKind::Run, p0, cs, tp.target, MoveRange::Medium);
        check(plan.curve.length > 0.0 && plan.length == plan.curve.length &&
              plan.cruise >= 205.0 && plan.cruise <= 230.0 && plan.durationSec > 0.0,
              "pet_core: makeMovePlan run");
        const CurveStats st = curveStats(plan.curve, p0, tp.target, &safe);
        check(st.lengthRatio > 0.99 && st.maxDepth >= 0.0 && st.insideSafe, "pet_core: curveStats");
        Bezier4 line;
        line.setLine(Vec2{0.0, 0.0}, Vec2{100.0, 0.0});
        check(std::fabs(line.length - 100.0) < 1e-6 &&
              std::fabs(line.pointAtFraction(0.5).x - 50.0) < 1e-6 &&
              std::fabs(line.tangentAt(0.5).x - 1.0) < 1e-6, "pet_core: Bezier4 line");
        Rng rrng(4242);
        const ReturnKind rk = randomReturnKind(rrng);
        check(rk == ReturnKind::Walk || rk == ReturnKind::Run || rk == ReturnKind::Roll,
              "pet_core: randomReturnKind");
    }
    // ---------- yarn ----------
    {
        check(std::fabs(yarnChaseSpeedDipPerSec(0.78) - 660.0) < 1e-9, "pet_core: yarn chase speed 660@0.78");
        YarnProxyChaser chaser;
        chaser.reset(Vec2{0.0, 0.0});
        const Vec2 target{100.0, 0.0};
        const double dt = 0.016;
        const double step = yarnChaseSpeedDipPerSec(0.78) * dt;
        chaser.step(target, 0.78, dt);
        check(std::fabs(chaser.proxy.x - step) < 1e-9 && !chaser.arrived,
              "pet_core: YarnProxyChaser limited step");
        chaser.proxy = target;
        check(chaser.step(target, 0.78, dt) && chaser.arrived, "pet_core: YarnProxyChaser arrive");
        YarnProxyChaser capped;
        capped.reset(Vec2{0.0, 0.0});
        capped.setProxy(Vec2{300.0, 0.0});
        capped.capStepFrom(Vec2{0.0, 0.0});
        check(std::fabs(capped.proxy.x - 145.0) < 1e-9, "pet_core: YarnProxyChaser 145 cap");

        Bezier4 curve;
        curve.p0 = Vec2{0.0, 0.0}; curve.p1 = Vec2{30.0, 20.0};
        curve.p2 = Vec2{70.0, 20.0}; curve.p3 = Vec2{100.0, 0.0};
        curve.build(48);
        YarnCurveChase chase;
        chase.begin(curve, 0.5);
        bool arrived = false;
        for (int i = 0; i < 40 && !arrived; ++i) arrived = chase.advance(0.016);
        check(arrived && len(chase.proxy - curve.p3) < 1e-9, "pet_core: YarnCurveChase arrives");
        YarnCurveChase chase2;
        chase2.begin(curve, 1.0);
        chase2.setElapsedMs(500.0);
        check(len(chase2.proxy - curve.pointAtFraction(moveProgressFactor(0.5))) < 1e-9,
              "pet_core: YarnCurveChase progress mapping");

        check(canGrabYarn(true, 34.0 * 0.78, 0.78, true) &&
              !canGrabYarn(false, 10.0, 0.78, true) &&
              !canGrabYarn(true, 40.0, 0.78, true) &&
              !canGrabYarn(true, 10.0, 0.78, false) &&
              canGrabYarn(true, 10.0, 0.78, false, false), "pet_core: canGrabYarn rules");
        Rng holdRng(555);
        const double holdMs = yarnHoldDurationMs(holdRng);
        check(holdMs >= kYarnHoldMinSec * 1000.0 && holdMs <= kYarnHoldMaxSec * 1000.0 &&
              std::fabs(yarnFadeDurationMs() - kYarnFadeSec * 1000.0) < 1e-9, "pet_core: yarn hold/fade timing");
    }
}

} // namespace tests
} // namespace petcore
