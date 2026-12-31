#pragma once

// CatCursor-Native · 停靠模式纯逻辑入口：共享实现迁移至 src/pet_core/，
// 这里仅保留 cat::dock 兼容别名与 Native 专属的 PoolId -> ClipId 映射。

#include "dock.h"
#include "prefs.h"
#include "../pet_core/types.h"
#include "../pet_core/actions.h"
#include "../pet_core/policy.h"
#include "../pet_core/move.h"
#include "../pet_core/yarn.h"
#include "../cat_clips.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cat {
namespace dock {

// ---- shared pure types / helpers (pet_core) ----
using petcore::Rng;
using petcore::MoveKind;
using petcore::ReturnKind;
using petcore::PoolId;
using petcore::kBusyPoolSize;
using petcore::kCoreBusyPoolSize;
using petcore::poolName;
using petcore::moveKindName;
using petcore::returnKindName;
using petcore::isMovePoolId;
using petcore::poolIdToMoveKind;
using petcore::Caps;
using petcore::ActionCapability;
using petcore::kCapsCore;
using petcore::kCapsNative;
using petcore::kCapsFull;
using petcore::kFullBusyPool;
using petcore::kCoreBusyPool;
using petcore::capabilityForPoolId;
using petcore::poolAllowed;
using petcore::busyPool;
using petcore::BusyBag;
using petcore::ClickDecision;
using petcore::decideCatClick;
using petcore::pickClickRandom;
using petcore::wrapAngle;
using petcore::wrapPi;

using petcore::RangeSpec;
using petcore::rangeFor;
using petcore::minTargetDistance;
using petcore::pounceMinDistance;
using petcore::minTargetDistanceFor;
using petcore::capRunFor;
using petcore::capRollFor;
using petcore::walkCruiseSpeed;
using petcore::runCruiseSpeed;
using petcore::rollCruiseSpeed;
using petcore::pounceCruiseSpeed;
using petcore::wallCruiseSpeed;
using petcore::returnCruiseSpeed;
using petcore::moveSpeedAvgFactor;
using petcore::moveProgressFactor;
using petcore::moveLegDurationSec;
using petcore::walkSafeScreenSpeed;
using petcore::smooth01;
using petcore::walkSpeedShape;
using petcore::walkLegDurationUpperSec;
using petcore::safetyTimeoutSec;
using petcore::sleepWakeDelayMs;
using petcore::randomReturnKind;

using petcore::Bezier4;
using petcore::CurveStats;
using petcore::curveStats;
using petcore::CurveSample;
using petcore::kCurveX1Lo;
using petcore::kCurveX1Hi;
using petcore::kCurveX2Lo;
using petcore::kCurveX2Hi;
using petcore::kCurveTLo;
using petcore::kCurveTHi;
using petcore::kCurveTFloor;
using petcore::sampleOutboundCurve;
using petcore::TargetPick;
using petcore::farthestCorner;
using petcore::pickMoveTarget;
using petcore::MovePlan;
using petcore::makeMovePlan;

using petcore::yarnChaseSpeedDipPerSec;
using petcore::kRightHoldYarnSec;
using petcore::kYarnHoldMinSec;
using petcore::kYarnHoldMaxSec;
using petcore::kYarnFadeSec;
using petcore::kGrabDistScale;
using petcore::kRollTailLeadSec;
using petcore::kRollMaxRate;
using petcore::kRightHoldMaxSec;
using petcore::YarnProxyChaser;
using petcore::YarnCurveChase;
using petcore::curvePointAtTimeProgressMs;
using petcore::canGrabYarn;
using petcore::yarnHoldDurationMs;

// Native 专属：6..15 原地动作映射到上游 ClipId。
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

} // namespace dock
} // namespace cat
