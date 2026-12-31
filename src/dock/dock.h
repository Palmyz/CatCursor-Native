#pragma once

// CatCursor-Native · 停靠点几何：默认右下、工作区夹紧、多显示器/DPI、鼻尖偏移。
// 坐标约定：与 CatController 一致 —— 当前显示器左上角为原点的 DIP。

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace cat {
namespace dock {

struct Vec2 {
    double x = 0.0, y = 0.0;
};
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, double s) { return {a.x * s, a.y * s}; }
inline Vec2 operator/(Vec2 a, double s) { return {a.x / s, a.y / s}; }
inline double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline double len(Vec2 a) { return std::hypot(a.x, a.y); }
inline Vec2 norm(Vec2 a) {
    double l = len(a);
    return l > 1e-9 ? Vec2{a.x / l, a.y / l} : Vec2{1.0, 0.0};
}
inline Vec2 lerp(Vec2 a, Vec2 b, double t) { return a + (b - a) * t; }

struct RectD {
    double l = 0.0, t = 0.0, r = 0.0, b = 0.0;
    double w() const { return std::max(0.0, r - l); }
    double h() const { return std::max(0.0, b - t); }
    double cx() const { return 0.5 * (l + r); }
    double cy() const { return 0.5 * (t + b); }
    bool contains(Vec2 p, double eps = 1e-6) const {
        return p.x >= l - eps && p.x <= r + eps && p.y >= t - eps && p.y <= b + eps;
    }
    bool valid() const { return r >= l && b >= t; }
    RectD inset(double m) const { return {l + m, t + m, r - m, b - m}; }
    RectD expand(double mx, double my) const { return {l - mx, t - my, r + mx, b + my}; }
    Vec2 clamp(Vec2 p) const {
        return {std::clamp(p.x, std::min(l, r), std::max(l, r)),
                std::clamp(p.y, std::min(t, b), std::max(t, b))};
    }
};
inline RectD intersectRect(const RectD& a, const RectD& b) {
    return {std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)};
}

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

// 与 CatController 相同的鼻尖/指针偏移模型（world reach = REACH_Z + 1.8 = 41.8；屏幕 y 压缩 DV = 0.37460659）。
inline constexpr double kCatReach = 41.8;
inline constexpr double kCatDV = 0.3746065934159120;
inline constexpr double kDockYawDefault = -0.7853981633974483; // -45°（上游初始朝向）

inline Vec2 noseOffset(double yaw, double scale) {
    return {kCatReach * scale * std::sin(yaw), kCatReach * scale * kCatDV * std::cos(yaw)};
}
inline Vec2 nosePoint(Vec2 root, double yaw, double scale) { return root + noseOffset(yaw, scale); }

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
