#pragma once

// pet_core · 动作池、能力过滤、洗牌袋与点击决策（C++17、仅标准库）
// 16 项 Busy 池与 Native 现有顺序一致；核心 10 项供不含 Native 扩展动作的内核使用。

#include "types.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace petcore {

// ---------------------------------------------------------------------------
// 动作基础枚举 / 名称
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
inline constexpr int kCoreBusyPoolSize = 10;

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

// ---------------------------------------------------------------------------
// 能力位与池过滤
// 核心 10 项始终启用；6 个 Native 扩展动作各占一位。
// ---------------------------------------------------------------------------
enum ActionCapability : uint32_t {
    kCapNone = 0u,
    kCapPounceWiggle = 1u << 0,
    kCapWallStretch = 1u << 1,
    kCapHeadShake = 1u << 2,
    kCapGroomPaw = 1u << 3,
    kCapTailChase = 1u << 4,
    kCapBigStretch = 1u << 5,
};
using Caps = uint32_t;

inline constexpr Caps kCapsCore = kCapNone;
inline constexpr Caps kCapsNative = kCapPounceWiggle | kCapWallStretch | kCapHeadShake |
                                   kCapGroomPaw | kCapTailChase | kCapBigStretch;
inline constexpr Caps kCapsFull = kCapsNative;

inline constexpr std::array<int, kBusyPoolSize> kFullBusyPool = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
};
inline constexpr std::array<int, kCoreBusyPoolSize> kCoreBusyPool = {
    0, 1, 2, 3, 6, 7, 8, 9, 10, 11
};

inline constexpr Caps capabilityForPoolId(int id) {
    switch (id) {
        case static_cast<int>(PoolId::PounceWiggle): return kCapPounceWiggle;
        case static_cast<int>(PoolId::WallStretch): return kCapWallStretch;
        case static_cast<int>(PoolId::HeadShake): return kCapHeadShake;
        case static_cast<int>(PoolId::GroomPaw): return kCapGroomPaw;
        case static_cast<int>(PoolId::TailChase): return kCapTailChase;
        case static_cast<int>(PoolId::BigStretch): return kCapBigStretch;
        default: return kCapNone;
    }
}
inline constexpr bool poolAllowed(int id, Caps caps) {
    if (id < 0 || id >= kBusyPoolSize) return false;
    return (capabilityForPoolId(id) & ~caps) == 0u;
}
inline std::vector<int> busyPool(Caps caps = kCapsFull) {
    std::vector<int> out;
    out.reserve(kBusyPoolSize);
    for (int id : kFullBusyPool) {
        if (poolAllowed(id, caps)) out.push_back(id);
    }
    return out;
}

// 均匀洗牌袋：每轮抽完池中所有项各一次，且跨轮不连续重复。
// 默认使用 Native 全量 16 项池，RNG 消耗与旧实现完全一致。
struct BusyBag {
    std::array<int, kBusyPoolSize> pool{};
    int poolSize = 0;
    std::array<int, kBusyPoolSize> bag{};
    int size = 0;
    int last = -1;
    int refills = 0;

    BusyBag() { setPool(std::vector<int>(kFullBusyPool.begin(), kFullBusyPool.end())); }
    explicit BusyBag(const std::vector<int>& ids) { setPool(ids); }

    static BusyBag forCaps(Caps caps) { return BusyBag(busyPool(caps)); }

    void setPool(const std::vector<int>& ids) {
        poolSize = 0;
        for (int id : ids) {
            if (poolSize >= kBusyPoolSize) break;
            if (id < 0 || id >= kBusyPoolSize) continue;
            bool dup = false;
            for (int i = 0; i < poolSize; ++i) if (pool[static_cast<size_t>(i)] == id) { dup = true; break; }
            if (!dup) pool[static_cast<size_t>(poolSize++)] = id;
        }
        if (poolSize <= 0) {
            pool[static_cast<size_t>(poolSize++)] = 0;
        }
        reset();
    }
    void reset() { size = 0; last = -1; refills = 0; }

    void refill(Rng& rng) {
        for (int i = 0; i < poolSize; ++i) bag[static_cast<size_t>(i)] = pool[static_cast<size_t>(i)];
        for (int i = poolSize; i > 1; --i) {
            const int j = rng.pick(i);
            std::swap(bag[static_cast<size_t>(i - 1)], bag[static_cast<size_t>(j)]);
        }
        size = poolSize;
        ++refills;
        if (size > 1 && bag[static_cast<size_t>(size - 1)] == last) {
            std::swap(bag[static_cast<size_t>(size - 1)], bag[static_cast<size_t>(size - 2)]);
        }
    }
    int next(Rng& rng) {
        if (size <= 0) refill(rng);
        const int v = bag[static_cast<size_t>(--size)];
        last = v;
        return v;
    }
};

// ---------------------------------------------------------------------------
// 点击规则
// ---------------------------------------------------------------------------
enum class ClickDecision { Ignore, Wake, RandomOnce };
inline ClickDecision decideCatClick(bool sleepingOrLieDown, bool waking, bool busy,
                                    bool moveActive, bool rightYarnActive, bool dragging) {
    if (waking) return ClickDecision::Ignore;
    if (sleepingOrLieDown) return ClickDecision::Wake;
    if (busy) return ClickDecision::Ignore;
    if (moveActive || rightYarnActive || dragging) return ClickDecision::Ignore;
    return ClickDecision::RandomOnce;
}

// 点击随机：从池中等概率抽取，且不连续重复上一次结果。
inline int pickClickRandom(Rng& rng, int poolSize = kBusyPoolSize, int last = -1) {
    if (poolSize <= 0) return 0;
    int id = rng.pick(poolSize);
    if (poolSize > 1 && id == last) id = (id + 1) % poolSize;
    return id;
}

} // namespace petcore
