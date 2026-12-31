# pet_core

可复制的共享动作 / 调度 / 移动数学核心（C++17、header-only、仅依赖 C++ 标准库）。
整个 `src/pet_core/` 目录可原样复制到其他宿主（例如 HarnessPetLive）。

## 约束

- 不 include `windows.h`、`cat_controller.h`、`cat_clips.h` 或 `src/dock/**`。
- 无全局状态：随机数 `Rng` 与时间/帧步长全部由宿主注入。
- 不负责动画、渲染、物理、指针输入/钩子；只提供纯逻辑与数据结构。

## 文件与职责

| 文件 | 职责 | 关键 API |
| --- | --- | --- |
| `types.h` | 基础几何与随机数 | `Vec2`（运算符/dot/len/norm/lerp/clamp/limitStep）、`RectD`（contains/clamp/inset/expand）、`intersectRect`、`Rng`（xorshift32，可注入 seed）、`wrapAngle`/`wrapPi` |
| `actions.h` | 动作池、能力过滤、洗牌袋、点击 | `MoveKind`、`ReturnKind`、`PoolId`（16 项）、`poolName`/`poolIdToMoveKind`、`ActionCapability`/`Caps`、`kCapsCore`/`kCapsNative`、`busyPool(caps)`、`kFullBusyPool`/`kCoreBusyPool`、`BusyBag`（默认 16 项 Native 全量；`forCaps(kCapsCore)` 10 项）、`ClickDecision`/`decideCatClick`、`pickClickRandom` |
| `policy.h` | 范围档位、统一默认策略、共享阈值 | `MoveRange` + `moveRangeKey`/`parseMoveRange`/`moveRangeIndex`/`moveRangeFromIndex`、`PolicyConfig`（`defaults()`/`normalize()`）、`sleepWakeDelayMs`、`kRightHoldYarnSec`、`kYarnHoldMinSec`/`kYarnHoldMaxSec`、`kYarnFadeSec`、`kGrabDistScale`、`kRollTailLeadSec`、`kRollMaxRate`、`kRightHoldMaxSec`、`kRunOnSpeed`/`kWalkSafeSpeed` |
| `move.h` | 范围/速度/时长、贝塞尔、采样与计划 | `RangeSpec`/`rangeFor`、`minTargetDistance`/`pounceMinDistance`/`minTargetDistanceFor`、`capRunFor`/`capRollFor`、`walkCruiseSpeed`/`runCruiseSpeed`/`rollCruiseSpeed`/`pounceCruiseSpeed`/`wallCruiseSpeed`/`returnCruiseSpeed`、`moveSpeedAvgFactor`/`moveProgressFactor`/`moveLegDurationSec`、`walkSafeScreenSpeed`、`smooth01`/`walkSpeedShape`/`walkLegDurationUpperSec`、`safetyTimeoutSec`、`randomReturnKind`、`Bezier4`（setLine/build/pointAtFraction/tangentAt）、`curveStats`、`sampleOutboundCurve`、`pickMoveTarget`、`MovePlan`/`makeMovePlan`、`kCatDV`/`kCatReach`/`noseOffset`/`nosePoint` |
| `yarn.h` | 毛线球追球规则片段 | `yarnChaseSpeedDipPerSec`、`YarnProxyChaser`（右键实时限速代理：到点 <=0.05、单帧 145 限幅）、`YarnCurveChase`（四点贝塞尔 + `moveProgressFactor` 时间进度）、`curvePointAtTimeProgressMs`、`canGrabYarn`、`yarnHoldDurationMs`/`yarnFadeDurationMs` |
| `tests.h` | 共享纯逻辑自测 | `petcore::tests::runAll(check)`，`check(bool, const char*)` 由宿主注入 |

## 内核能力

- 核心 10 项：`walk, run, roll, yarn, pawLeft, pawRight, pawBoth, spinFall, purr360, loading`，始终启用（`kCapsCore`）。
- Native 6 个扩展动作：`PounceWiggle, WallStretch, HeadShake, GroomPaw, TailChase, BigStretch`，各占一个能力位；`kCapsNative`/`kCapsFull` 全开 16 项。
- `busyPool(kCapsFull)` 顺序与 Native 既有 16 项一致；`busyPool(kCapsCore)` 过滤后自然保持核心 10 项顺序。
- `BusyBag` 支持任意给定池：每轮每项恰好一次、跨轮不连续重复、均匀；默认构造保持 Native 16 项与旧 RNG 消耗完全一致。

## 与 Native 的对应关系

- `src/dock/behavior.h`、`src/dock/move_driver.h`、`src/dock/prefs.h` 通过 `using` 别名复用上述类型与函数，保留原有 `cat::dock` 命名空间接口。
- `src/dock/extension.inl` 的点击判定、右键毛线球代理与 grab 判定、`MoveDriver` 的 Yarn grab/hold/fade 与曲线推进均调用本目录实现。
- `src/dock/selftest.h` 在原有断言之外调用 `petcore::tests::runAll`。

## 在另一项目使用

```cpp
#include "pet_core/types.h"
#include "pet_core/actions.h"
#include "pet_core/policy.h"
#include "pet_core/move.h"
#include "pet_core/yarn.h"

petcore::Rng rng(12345);
petcore::PolicyConfig policy = petcore::PolicyConfig::defaults();
petcore::BusyBag bag = petcore::BusyBag::forCaps(petcore::kCapsCore); // 或 kCapsNative
int actionId = bag.next(rng);
```

无状态函数均为 `inline`；数据结构仅依赖标准库容器。复制目录后以 C++17 及以上编译即可。
