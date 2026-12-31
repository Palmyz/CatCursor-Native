#pragma once

// 状态源聚合：任一启用来源忙即忙；模拟来源由 --dock-simulate-busy 写入的文件提供（仅测试/演示）。

#include <array>
#include <atomic>

namespace cat {
namespace dock {
namespace state {

inline constexpr const char* kDockPrefix = "catcursor-dock";
inline constexpr const char* kDshPluginFileName = "catcursor-dock-status.mjs";
inline constexpr const char* kBackupSuffix = ".catcursor-dock.bak";

enum class StatusSource : int { Opencode = 0, Qoder = 1, Dsh = 2, Simulated = 3 };
inline constexpr int kStatusSourceCount = 4;

struct StatusSnapshot {
    bool opencode = false;
    bool qoder = false;
    bool dsh = false;
    bool simulated = false;
    bool any() const { return opencode || qoder || dsh || simulated; }
};

class StatusAggregator {
public:
    StatusAggregator() { reset(); }
    void reset() {
        for (auto& b : busy_) b.store(false, std::memory_order_relaxed);
    }
    void setBusy(StatusSource s, bool busy) {
        busy_[static_cast<int>(s)].store(busy, std::memory_order_release);
    }
    bool busy(StatusSource s) const {
        return busy_[static_cast<int>(s)].load(std::memory_order_acquire);
    }
    bool anyBusy() const {
        for (const auto& b : busy_) {
            if (b.load(std::memory_order_acquire)) return true;
        }
        return false;
    }
    StatusSnapshot snapshot() const {
        StatusSnapshot s;
        s.opencode = busy(StatusSource::Opencode);
        s.qoder = busy(StatusSource::Qoder);
        s.dsh = busy(StatusSource::Dsh);
        s.simulated = busy(StatusSource::Simulated);
        return s;
    }
private:
    std::array<std::atomic<bool>, kStatusSourceCount> busy_{};
};

} // namespace state
} // namespace dock
} // namespace cat
