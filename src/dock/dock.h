#pragma once

// CatCursor-Native · 停靠点几何：默认右下、工作区夹紧、多显示器/DPI、鼻尖偏移。
// 坐标约定：与 CatController 一致 —— 当前显示器左上角为原点的 DIP。

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <string>
#include "../pet_core/types.h"
#include "../pet_core/move.h"

namespace cat {
namespace dock {

// 共享纯逻辑类型（pet_core）在 dock 命名空间内保持原有名字。
using petcore::Vec2;
using petcore::RectD;
using petcore::dot;
using petcore::len;
using petcore::norm;
using petcore::lerp;
using petcore::intersectRect;
using petcore::kCatReach;
using petcore::kCatDV;
using petcore::kDockYawDefault;
using petcore::noseOffset;
using petcore::nosePoint;

struct SpriteMetrics {
    double dipSize = 240.0;
    double anchorX = 120.0;
    double anchorY = 152.0;
    double yarnDip = 220.0;
};
inline SpriteMetrics metricsForSize(int sizeVal) {
    if (sizeVal <= 55) return {200.0, 100.0, 127.0, 180.0};
    if (sizeVal <= 78) return {240.0, 120.0, 152.0, 220.0};
    return {300.0, 150.0, 190.0, 300.0};
}

// 与 CatController 相同的鼻尖/指针偏移模型（kCatReach/kCatDV/noseOffset 来自 pet_core/move.h）。

// 工作区（当前显示器 DIP，左上为显示器原点）
inline RectD workAreaDip(const RECT& work, const RECT& mon, double dpiScale) {
    if (!(dpiScale > 0.0)) dpiScale = 1.0;
    return {static_cast<double>(work.left - mon.left) / dpiScale,
            static_cast<double>(work.top - mon.top) / dpiScale,
            static_cast<double>(work.right - mon.left) / dpiScale,
            static_cast<double>(work.bottom - mon.top) / dpiScale};
}

struct DockGeometry {
    RectD work;       // 工作区（显示器 DIP 坐标）
    RectD rootBounds; // 根位置合法范围（保证 SpriteBox 在工作区内）
    RectD safeRect;   // 曲线/控制点安全矩形（工作区四周留猫身边距 ~90*scale）
    RectD targetRect; // 目标点合法范围（安全区 ∩ 根-鼻尖可达范围）
    double scale = 0.78;
    SpriteMetrics sprite;

    static DockGeometry compute(const RectD& workArea, const SpriteMetrics& sp, double scale) {
        DockGeometry g;
        g.work = workArea;
        g.sprite = sp;
        g.scale = scale;
        const double minX = workArea.l + sp.anchorX;
        const double maxX = std::max(minX, workArea.r - (sp.dipSize - sp.anchorX));
        const double minY = workArea.t + sp.anchorY;
        const double maxY = std::max(minY, workArea.b - (sp.dipSize - sp.anchorY));
        g.rootBounds = {minX, minY, maxX, maxY};
        const double margin = 90.0 * scale;
        g.safeRect = workArea.inset(margin);
        if (!g.safeRect.valid() || g.safeRect.w() < 8.0 || g.safeRect.h() < 8.0) {
            // 极小屏兜底：至少保留中心大半个区域
            g.safeRect = workArea.inset(std::min(workArea.w(), workArea.h()) * 0.08);
        }
        const double rx = kCatReach * scale;
        const double ry = kCatReach * scale * kCatDV;
        g.targetRect = intersectRect(g.safeRect, g.rootBounds.expand(rx, ry));
        if (!g.targetRect.valid() || g.targetRect.w() < 4.0 || g.targetRect.h() < 4.0) {
            g.targetRect = g.rootBounds;
        }
        return g;
    }

    // 归一化停靠坐标（工作区比例 [0,1]）↔ 根位置（DIP，已夹紧）
    Vec2 fromNormalized(double nx, double ny) const {
        nx = std::clamp(nx, 0.0, 1.0);
        ny = std::clamp(ny, 0.0, 1.0);
        Vec2 p{work.l + nx * work.w(), work.t + ny * work.h()};
        return rootBounds.clamp(p);
    }
    void toNormalized(Vec2 root, double& nx, double& ny) const {
        nx = work.w() > 1e-6 ? std::clamp((root.x - work.l) / work.w(), 0.0, 1.0) : 1.0;
        ny = work.h() > 1e-6 ? std::clamp((root.y - work.t) / work.h(), 0.0, 1.0) : 1.0;
    }
    Vec2 defaultHome() const { return rootBounds.clamp({rootBounds.r, rootBounds.b}); }
    Vec2 clampHome(Vec2 p) const { return rootBounds.clamp(p); }
    bool nearBottomTaskbar(Vec2 root, double withinDip = 26.0) const {
        return (rootBounds.b - root.y) <= withinDip;
    }
};

// ---- 显示器工具 ----
inline std::wstring monitorDeviceName(HMONITOR mon) {
    if (!mon) return L"";
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, reinterpret_cast<MONITORINFO*>(&mi))) return L"";
    return mi.szDevice;
}
inline HMONITOR findMonitorByDevice(const std::wstring& device) {
    if (device.empty()) return nullptr;
    struct Ctx { const std::wstring* dev; HMONITOR found; } ctx{&device, nullptr};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR h, HDC, LPRECT, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(h, reinterpret_cast<MONITORINFO*>(&mi)) && c->dev->size() == wcslen(mi.szDevice) &&
            c->dev->compare(mi.szDevice) == 0) {
            c->found = h;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}
inline POINT monitorCenterPoint(HMONITOR mon) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        return {(mi.rcMonitor.left + mi.rcMonitor.right) / 2, (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2};
    }
    return {GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
}
inline HMONITOR primaryMonitor() {
    POINT zero{0, 0};
    return MonitorFromPoint(zero, MONITOR_DEFAULTTOPRIMARY);
}

} // namespace dock
} // namespace cat
