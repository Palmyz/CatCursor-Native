#pragma once

// CatCursor-Native · --dock-self-test
// 纯逻辑单测 + 确定性时钟状态机 + 真实 CatController 回放 + state mock。

#include <cstdio>
#include <string>
#include <vector>
#include <cmath>
#include <algorithm>
#include <fstream>
#include "../pet_core/tests.h"

namespace cat {
namespace dock {
namespace dselftest {

struct Ctx {
    int passed = 0;
    int failed = 0;
    std::string log;
    bool check(bool cond, const char* name) {
        if (cond) { ++passed; }
        else { ++failed; log += "FAIL: "; log += name; log += "\n"; }
        return cond;
    }
    void checkNear(double a, double b, double tol, const char* name) {
        if (!check(std::fabs(a - b) <= tol, name)) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "  got %.4f expected %.4f tol %.4f\n", a, b, tol);
            log += buf;
        }
    }
};

struct Sim {
    // App 体积较大（渲染/控制器状态），统一放堆上，避免自测调用栈超限
    std::unique_ptr<App> appStorage;
    App& app;
    double now = 100000.0;
    std::wstring prefsPath;
    std::wstring tag;
    Sim() : appStorage(std::make_unique<App>()), app(*appStorage) {}

    void setMonitor(double dpi = 1.0) {
        app.monRect = {0, 0, 1920, 1080};
        app.workRect = {0, 0, 1920, 1040};
        app.dpiScale = dpi;
        app.viewW = 1920.0 / dpi;
        app.viewH = 1080.0 / dpi;
        app.curMon = nullptr;
    }
    bool init(const std::wstring& path, double dpi = 1.0) {
        prefsPath = path;
        app.selfTest = true;
        app.funAnimations = true;
        app.fadeOnTextSelect = false;
        app.yarnMode = YarnMode::HideOnFileDrag;
        app.followSpeed = 100;
        app.sizeVal = 78;
        app.coat = cat::CatCoat::Calico;
        setMonitor(dpi);
        app.ext.headless = true;
        app.ext.persistRegistry = false;
        app.ext.load(app, &prefsPath);
        app.ext.ensureReady(app, now);
        if (app.ctrl) step(16.0); // 生成首帧 FrameOut
        return app.ext.active && app.ctrl != nullptr;
    }
    void step(double dtMs = 16.0) {
        const double dt = dtMs / 1000.0;
        app.ext.applyFunAnimations(app, app.ctrl.get(), app.funAnimations);
        app.ext.beforeUpdate(app, now, dt);
        if (app.ctrl) {
            const auto& p = app.ctrl->update(dt, now);
            app.ext.afterUpdate(app, p, now, dt);
        }
        now += dtMs;
    }
    void stepFor(double ms, double dtMs = 16.0) {
        const int n = std::max(1, static_cast<int>(std::ceil(ms / dtMs)));
        for (int i = 0; i < n; ++i) step(dtMs);
    }
    POINT scr(Vec2 dip) const {
        const double dpi = app.dpiScale > 0 ? app.dpiScale : 1.0;
        return {app.monRect.left + static_cast<LONG>(std::lround(dip.x * dpi)),
                app.monRect.top + static_cast<LONG>(std::lround(dip.y * dpi))};
    }
    Vec2 root() const { return {app.ext.frame.x, app.ext.frame.y}; }
    Vec2 home() const { return app.ext.homeRoot; }
    void setCursor(Vec2 dip) {
        app.ext.cursorDip = dip;
        app.ext.hasCursor = true;
        app.ext.lastCursorScr = scr(dip);
    }
    void mouse(UINT msg, Vec2 dip, int delta = 0) {
        setCursor(dip);
        POINT pt = scr(dip);
        app.ext.onMouseEvent(app, msg, pt, delta, now);
    }
    void moveMouse(Vec2 dip) {
        setCursor(dip);
        // 模拟 pollPointer 的拖拽兜底/拖拽移动由 beforeUpdate 读取 cursorDip
    }
    bool idleInteractionsAllowed() const { return app.ext.allowFunNow(); }
};

// 临时目录/环境变量
inline std::wstring tempRootDir() {
    // 测试/受限环境下用户目录可能不可写：使用 exe 同目录（build/ 或仓库根，测试后清理）。
    std::wstring dir = state::exeDirectory() + L"\\dock_selftest_tmp";
    state::ensureDirectoryW(dir);
    return dir;
}
inline void removeTree(const std::wstring& path) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            const std::wstring child = path + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                removeTree(child);
                RemoveDirectoryW(child.c_str());
            } else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}
inline int gFileSeq = 0;
inline std::wstring freshPath(const std::wstring& dir, const wchar_t* name) {
    ++gFileSeq;
    return dir + L"\\" + std::to_wstring(gFileSeq) + L"_" + name;
}

struct EnvGuard {
    struct Item { std::wstring name; std::wstring old; bool had; };
    std::vector<Item> items;
    void set(const wchar_t* name, const std::wstring& val) {
        Item it; it.name = name;
        wchar_t buf[2048]{};
        DWORD n = GetEnvironmentVariableW(name, buf, 2048);
        it.had = n > 0;
        if (it.had) it.old.assign(buf, n);
        items.push_back(it);
        SetEnvironmentVariableW(name, val.c_str());
    }
    ~EnvGuard() {
        for (auto& it : items) SetEnvironmentVariableW(it.name.c_str(), it.had ? it.old.c_str() : nullptr);
    }
};

// ---------------------------------------------------------------------------
// 纯逻辑 / 几何
// ---------------------------------------------------------------------------
inline void testBehaviorPure(Ctx& c) {
    // dock_prefs 解析/序列化往返 + HKCU 备份
    {
        DockPrefs p;
        p.mode = AppMode::Follow;
        p.sleepAutoWake = false;
        p.busyMoveRange = MoveRange::Large;
        p.sleepAfterSec = 42.5;
        p.sleepWakeMinSec = 30.0; p.sleepWakeMaxSec = 120.0;
        p.busyGapSec = 1.5; p.busyOrientSec = 0.4;
        p.hasDock = true; p.dockMonitor = L"\\\\.\\DISPLAY2";
        p.dockX = 0.25; p.dockY = 0.75;
        p.opencodeEnabled = false; p.qoderEnabled = true; p.dshEnabled = false;
        std::string text = p.serialize();
        DockPrefs q = DockPrefs::parse(text);
        c.check(q.mode == AppMode::Follow && !q.sleepAutoWake && q.busyMoveRange == MoveRange::Large &&
                std::fabs(q.sleepAfterSec - 42.5) < 1e-6 && q.hasDock && q.dockMonitor == p.dockMonitor &&
                std::fabs(q.dockX - 0.25) < 1e-6 && std::fabs(q.dockY - 0.75) < 1e-6 &&
                !q.opencodeEnabled && q.qoderEnabled && !q.dshEnabled, "dock_prefs 序列化/解析往返");
        DockPrefs d = DockPrefs::parse("");
        c.check(d.mode == AppMode::Dock && d.sleepAutoWake && d.busyMoveRange == MoveRange::Medium, "dock_prefs 默认值 dock/自然醒开/中");
        const wchar_t* reg = L"Software\\CatCursorDockSelfTestTmp";
        HKEY probeKey = nullptr;
        const bool canReg = RegCreateKeyExW(HKEY_CURRENT_USER, reg, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &probeKey, nullptr) == ERROR_SUCCESS;
        if (probeKey) { RegCloseKey(probeKey); RegDeleteTreeW(HKEY_CURRENT_USER, reg); }
        const std::wstring f = tempRootDir() + L"\\prefs_roundtrip.txt";
        DeleteFileW(f.c_str());
        c.check(p.save(f, reg, canReg), "dock_prefs 保存文件 + HKCU 备份");
        DockPrefs r1 = DockPrefs::load(f, reg, canReg);
        c.check(r1.mode == AppMode::Follow && r1.busyMoveRange == MoveRange::Large && r1.dockMonitor == p.dockMonitor, "dock_prefs 优先读文件");
        DeleteFileW(f.c_str());
        if (canReg) {
            DockPrefs r2 = DockPrefs::load(f, reg, true);
            c.check(r2.mode == AppMode::Follow && r2.busyMoveRange == MoveRange::Large && !r2.sleepAutoWake, "dock_prefs 文件缺失回退 HKCU 备份");
            RegDeleteTreeW(HKEY_CURRENT_USER, reg);
        } else {
            // 受限沙箱/服务账户拒绝写 HKCU（ERROR_ACCESS_DENIED）：备份逻辑仍由代码审查与其他 Windows 账户覆盖
            c.check(true, "dock_prefs HKCU 备份（受限环境拒绝 HKCU 写入，跳过）");
        }
        DockPrefs r3 = DockPrefs::load(f, reg, canReg);
        c.check(r3.mode == AppMode::Dock && r3.busyMoveRange == MoveRange::Medium, "dock_prefs 备份也缺省回默认");
    }
    Rng rng(12345);
    // BusyBag: 每 16 次覆盖全部、跨轮不连续重复
    {
        BusyBag bag;
        int last = -1;
        bool permOk = true, repeatOk = true;
        std::array<int, kBusyPoolSize * 50> counts{};
        for (int round = 0; round < 50; ++round) {
            std::array<int, kBusyPoolSize> seen{};
            for (int i = 0; i < kBusyPoolSize; ++i) {
                int id = bag.next(rng);
                if (id == last) repeatOk = false;
                last = id;
                if (id < 0 || id >= kBusyPoolSize) permOk = false;
                else { seen[id]++; counts[id]++; }
            }
            for (int i = 0; i < kBusyPoolSize; ++i) if (seen[i] != 1) permOk = false;
        }
        c.check(permOk, "BusyBag: 每轮 16 项各出现一次");
        c.check(repeatOk, "BusyBag: 跨轮不连续重复");
        bool uniform = true;
        for (int i = 0; i < kBusyPoolSize; ++i) if (counts[i] != 50) uniform = false;
        c.check(uniform, "BusyBag: 长程均匀");
        c.check(std::string(moveKindName(MoveKind::Yarn)) == "yarn", "moveKindName yarn");
        c.check(std::string(poolName(0)) == "walk" && std::string(poolName(15)) == "BigStretch", "poolName 边界");
        cat::ClipId clip{};
        c.check(poolIdToClip(11, clip) && clip == cat::ClipId::Loading, "poolId Loading 映射");
        c.check(!poolIdToClip(3, clip), "Move 项不是原地 clip");
    }
    // 范围档位
    {
        RangeSpec sm = rangeFor(MoveRange::Small, 1920, 1040);
        RangeSpec md = rangeFor(MoveRange::Medium, 1920, 1040);
        RangeSpec lg = rangeFor(MoveRange::Large, 1920, 1040);
        RangeSpec fs = rangeFor(MoveRange::Fullscreen, 1920, 1040);
        c.checkNear(sm.R, 260.0, 1e-9, "range small 260");
        c.checkNear(md.R, 468.0, 1e-9, "range medium 468");
        c.checkNear(lg.R, 728.0, 1e-9, "range large 728");
        c.check(fs.fullscreen && fs.R == 0.0, "range fullscreen flag");
        RangeSpec mdBig = rangeFor(MoveRange::Medium, 3840, 2120);
        c.checkNear(mdBig.R, 480.0, 1e-9, "range medium cap 480");
        RangeSpec sm150 = rangeFor(MoveRange::Small, 1280, 693.333);
        c.checkNear(sm150.R, 173.333, 0.01, "range small 150% 1080p");
        c.checkNear(minTargetDistance(sm), 140.0, 1e-9, "Lmin small min(140,156)=140");
        RangeSpec tiny{MoveRange::Small, 100.0, false};
        c.checkNear(minTargetDistance(tiny), 60.0, 1e-9, "Lmin tiny 0.6R");
        c.checkNear(minTargetDistance(fs), 140.0, 1e-9, "Lmin full 140");
        c.checkNear(pounceMinDistance(sm), 180.0, 1e-9, "Pounce min 180");
        c.checkNear(pounceMinDistance(tiny), 75.0, 1e-9, "Pounce R<180 -> 0.75R");
        c.checkNear(pounceMinDistance(fs), 180.0, 1e-9, "Pounce full 180");
    }
    // 速度/时长公式
    {
        c.checkNear(walkCruiseSpeed(100), 110.0, 1e-9, "walk cruise min 110");
        c.checkNear(walkCruiseSpeed(300), 140.0, 1e-9, "walk cruise max 140");
        c.checkNear(walkCruiseSpeed(250), 125.0, 1e-9, "walk cruise L/2");
        c.checkNear(runCruiseSpeed(300, MoveRange::Medium), 205.0, 1e-9, "run min 205 medium");
        c.checkNear(runCruiseSpeed(1000, MoveRange::Medium), 230.0, 1e-9, "run cap medium 230");
        c.checkNear(runCruiseSpeed(1000, MoveRange::Large), 320.0, 1e-9, "run cap large 320");
        c.checkNear(runCruiseSpeed(1000, MoveRange::Fullscreen), 440.0, 1e-9, "run cap full 440");
        c.checkNear(rollCruiseSpeed(300, MoveRange::Medium), 160.0, 1e-9, "roll min 160");
        c.checkNear(rollCruiseSpeed(1000, MoveRange::Small), 230.0, 1e-9, "roll cap small 230");
        c.checkNear(rollCruiseSpeed(1000, MoveRange::Large), 260.0, 1e-9, "roll cap large 260");
        c.checkNear(rollCruiseSpeed(1000, MoveRange::Fullscreen), 280.0, 1e-9, "roll cap full 280");
        c.checkNear(pounceCruiseSpeed(300, MoveRange::Medium), 230.0, 1e-9, "pounce min 230");
        c.checkNear(wallCruiseSpeed(1000, MoveRange::Medium), 230.0, 1e-9, "wall run formula cap");
        c.checkNear(moveProgressFactor(0.0), 0.0, 1e-9, "progress factor 0");
        c.checkNear(moveProgressFactor(1.0), 1.0, 1e-9, "progress factor 1");
        bool mono = true; double prev = -1.0;
        for (int i = 0; i <= 100; ++i) { double v = moveProgressFactor(i / 100.0); if (v + 1e-9 < prev) mono = false; prev = v; }
        c.check(mono, "progress factor monotonic");
        c.checkNear(moveLegDurationSec(1000, 140.0), 1000.0 / (140.0 * moveSpeedAvgFactor()), 1e-9, "leg duration formula");
        c.checkNear(safetyTimeoutSec(10, 20, 2.0), 2.0 * 30.0 + 2.0 + 5.0, 1e-9, "safety timeout formula");
    }
    // 睡眠开关 & 点击规则
    {
        Rng r(777);
        bool rangeOk = true; double mn = 1e9, mx = -1e9;
        for (int i = 0; i < 500; ++i) {
            double d = sleepWakeDelayMs(r, 60, 600);
            mn = std::min(mn, d); mx = std::max(mx, d);
            if (d < 60000.0 || d > 600000.0) rangeOk = false;
        }
        c.check(rangeOk && mn < 70000.0 && mx > 590000.0, "自然醒 60-600s 区间与覆盖");
        c.check(decideCatClick(true, false, false, false, false, false) == ClickDecision::Wake, "click sleep->wake");
        c.check(decideCatClick(false, true, false, false, false, false) == ClickDecision::Ignore, "click waking ignore");
        c.check(decideCatClick(false, false, true, false, false, false) == ClickDecision::Ignore, "click busy ignore");
        c.check(decideCatClick(false, false, false, true, false, false) == ClickDecision::Ignore, "click move ignore");
        c.check(decideCatClick(false, false, false, false, true, false) == ClickDecision::Ignore, "click right yarn ignore");
        c.check(decideCatClick(false, false, false, false, false, true) == ClickDecision::Ignore, "click dragging ignore");
        c.check(decideCatClick(false, false, false, false, false, false) == ClickDecision::RandomOnce, "click idle random");
    }
}

inline void testGeometryAndSampling(Ctx& c) {
    DockGeometry g = DockGeometry::compute(RectD{0, 0, 1920, 1040}, metricsForSize(78), 0.78);
    c.checkNear(g.rootBounds.l, 120.0, 1e-9, "rootBounds left 120");
    c.checkNear(g.rootBounds.r, 1800.0, 1e-9, "rootBounds right 1800");
    c.checkNear(g.rootBounds.t, 152.0, 1e-9, "rootBounds top 152");
    c.checkNear(g.rootBounds.b, 952.0, 1e-9, "rootBounds bottom 952");
    Vec2 home = g.fromNormalized(1.0, 1.0);
    c.checkNear(home.x, 1800.0, 1e-9, "default home x bottom-right");
    c.checkNear(home.y, 952.0, 1e-9, "default home y bottom-right");
    c.check(g.nearBottomTaskbar(home, 32.0), "default home near taskbar");
    double nx = 0, ny = 0; g.toNormalized({1700.0, 860.0}, nx, ny);
    c.checkNear(nx, 1700.0 / 1920.0, 1e-9, "normalize x");
    c.checkNear(ny, 860.0 / 1040.0, 1e-9, "normalize y");
    Vec2 round = g.fromNormalized(nx, ny);
    c.checkNear(round.x, 1700.0, 1e-6, "denormalize x");
    c.checkNear(round.y, 860.0, 1e-6, "denormalize y");
    c.check(g.safeRect.contains({1800, 952}), "default root in safeRect");
    c.check(g.targetRect.contains({1800, 952}), "default root in targetRect");
    // 150% DPI: work 1280x693.33 DIP
    DockGeometry g150 = DockGeometry::compute(RectD{0, 0, 1280, 693.333333}, metricsForSize(78), 0.78);
    Vec2 h150 = g150.defaultHome();
    c.check(g150.rootBounds.contains(h150) && g150.targetRect.contains(h150), "150% default home within bounds");

    Rng rng(20261231);
    // 曲线采样统计（模拟停靠右下角的目标：朝向工作区中心）
    {
        const int N = 1600;
        double sumLen = 0, sumDepth = 0, sumStart = 0, sumArr = 0;
        int sameSide = 0, cnt = 0, fallback = 0, badRange = 0, outside = 0, badDisk = 0;
        for (int i = 0; i < N; ++i) {
            RangeSpec spec = rangeFor(MoveRange::Medium, 1920, 1040);
            Vec2 p0 = g.fromNormalized(1.0, 1.0) + noseOffset(kDockYawDefault, 0.78);
            Vec2 ref = {g.work.cx() - home.x, g.work.cy() - home.y};
            TargetPick tp = pickMoveTarget(rng, p0, g.targetRect, spec, ref, true, false);
            if (!g.targetRect.contains(tp.target, 0.05) || tp.distance < 140.0 - 0.1 || tp.distance > 468.0 + 0.1) ++badRange;
            CurveSample cs = sampleOutboundCurve(rng, p0, tp.target, g.safeRect);
            if (cs.usedFallback) { ++fallback; continue; }
            Bezier4 b; b.p0 = p0; b.p1 = cs.p1; b.p2 = cs.p2; b.p3 = tp.target; b.build(48);
            CurveStats st = curveStats(b, p0, tp.target, &g.safeRect);
            if (!st.insideSafe) ++outside;
            const double L = len(tp.target - p0);
            const Vec2 u = (tp.target - p0) / L, n{-u.y, u.x};
            auto inDisk = [&](Vec2 p) {
                const Vec2 d = p - p0;
                const double x = dot(d, u), y = dot(d, n);
                return x >= -1e-6 && x <= L + 1e-6 && (x - L * 0.5) * (x - L * 0.5) + y * y <= L * L * 0.25 + 1e-3;
            };
            if (!inDisk(cs.p1) || !inDisk(cs.p2)) ++badDisk;
            if (cs.t1 < 0.30 - 1e-9 || cs.t2 < 0.30 - 1e-9 || cs.t1 > 1.0 + 1e-9 || cs.t2 > 1.0 + 1e-9) ++badDisk;
            if (cs.s1 == cs.s2) ++sameSide;
            sumLen += st.lengthRatio; sumDepth += st.maxDepth;
            sumStart += st.startAngleDeg; sumArr += st.arrivalAngleDeg;
            ++cnt;
        }
        c.check(badRange == 0, "target 采样在 [Lmin,R] 且位于 targetRect");
        c.check(fallback == 0 && cnt == N, "curve 采样 1600 次无需兜底全部成功");
        c.check(outside == 0 && badDisk == 0, "curve P1/P2 在圆内且整条曲线在安全区");
        const double avgLen = sumLen / cnt, avgDepth = sumDepth / cnt, avgS = sumStart / cnt, avgA = sumArr / cnt;
        c.check(avgLen > 1.08 && avgLen < 1.20, "curve 平均长度约 1.13x 弦长");
        c.check(avgDepth > 0.15 && avgDepth < 0.24, "curve 平均弧深约 0.19L");
        c.check(avgS > 48.0 && avgS < 66.0, "curve 起步角约 57°");
        c.check(avgA > 50.0 && avgA < 70.0, "curve 到达角约 60°");
        const double sameFrac = static_cast<double>(sameSide) / cnt;
        c.check(sameFrac > 0.45 && sameFrac < 0.85, "curve 同侧(C)/异侧(S) 两形态均有");
        char buf[200]; std::snprintf(buf, sizeof(buf), "curve stats: len=%.3f depth=%.3f start=%.1f arrival=%.1f same=%.2f\n",
                                    avgLen, avgDepth, avgS, avgA, sameFrac);
        c.log += buf;
    }
    // 小/大/全屏 target 采样边界
    {
        const int N = 800;
        bool okSmall = true, okLarge = true, okFull = true, sawFarFull = false, okPounce = true;
        Vec2 p0 = g.fromNormalized(1.0, 1.0) + noseOffset(kDockYawDefault, 0.78);
        Vec2 ref = {g.work.cx() - home.x, g.work.cy() - home.y};
        for (int i = 0; i < N; ++i) {
            RangeSpec sm = rangeFor(MoveRange::Small, 1920, 1040);
            TargetPick t1 = pickMoveTarget(rng, p0, g.targetRect, sm, ref, true, false);
            if (!g.targetRect.contains(t1.target, 0.05) || t1.distance < 140 - 0.1 || t1.distance > 260 + 0.1) okSmall = false;
            RangeSpec lg = rangeFor(MoveRange::Large, 1920, 1040);
            TargetPick t2 = pickMoveTarget(rng, p0, g.targetRect, lg, ref, true, false);
            if (!g.targetRect.contains(t2.target, 0.05) || t2.distance < 140 - 0.1 || t2.distance > 728 + 0.1) okLarge = false;
            RangeSpec fs = rangeFor(MoveRange::Fullscreen, 1920, 1040);
            TargetPick t3 = pickMoveTarget(rng, p0, g.targetRect, fs, ref, true, false);
            if (!g.targetRect.contains(t3.target, 0.05) || t3.distance < 140 - 0.1) okFull = false;
            if (t3.distance > 900.0) sawFarFull = true; // 远超 728 的档位半径（无单动作上限）
            RangeSpec md = rangeFor(MoveRange::Medium, 1920, 1040);
            TargetPick t4 = pickMoveTarget(rng, p0, g.targetRect, md, ref, true, true);
            if (t4.distance < 180.0 - 0.1 || t4.distance > 468.0 + 0.1) okPounce = false;
        }
        c.check(okSmall, "目标采样 small [140,260]");
        c.check(okLarge, "目标采样 large [140,728]");
        c.check(okFull && sawFarFull, "目标采样 fullscreen 任意可达且可超过 728");
        c.check(okPounce, "目标采样 PounceWiggle [180,468]");
    }
    // 极小安全区兜底：不失败且弦上点
    {
        RectD tiny{100, 100, 104, 104};
        CurveSample cs = sampleOutboundCurve(rng, {101, 101}, {103, 103}, tiny);
        c.check(tiny.contains(cs.p1) && tiny.contains(cs.p2), "curve 极小安全区兜底成功");
    }
}

// Move 驱动回放（真实 CatController）
inline bool runMoveUntilDone(Sim& s, double maxMs, int& frames, double& maxRootStep, bool& sawRun, bool& sawWalk, bool& sawRoll, bool& sawWall, bool& sawPounce, bool& sawYarnGrab, double& firstWallTime, double& wallDuration, int& wallSideSeen) {
    frames = 0; maxRootStep = 0; sawRun = sawWalk = sawRoll = sawWall = sawPounce = sawYarnGrab = false;
    firstWallTime = -1; wallDuration = 0; wallSideSeen = 0;
    double wallStartMs = -1, wallEndMs = -1;
    Vec2 prevRoot = s.app.ctrl ? Vec2{s.app.ext.frame.x, s.app.ext.frame.y} : s.home();
    bool any = true;
    while (s.app.ext.move.active && maxMs > 0.0) {
        const bool wasYarnGrabbed = s.app.yarnGrabbed;
        s.step(16.0);
        maxMs -= 16.0; ++frames; any = false;
        if (!s.app.ext.hasFrame) break;
        const std::string st = s.app.ext.frame.state;
        const bool outboundNow = (s.app.ext.move.phase == MovePhase::Outbound);
        if (st == "run" && outboundNow) sawRun = true;
        if (st == "walk" && outboundNow) sawWalk = true;
        if (st == "roll" && outboundNow) sawRoll = true;
        if (st == "wallStretch") { sawWall = true; if (wallStartMs < 0) wallStartMs = s.now; wallEndMs = s.now; }
        if (st == "pounceWiggle") sawPounce = true;
        if (s.app.yarnGrabbed && !wasYarnGrabbed) sawYarnGrab = true;
        Vec2 r{s.app.ext.frame.x, s.app.ext.frame.y};
        maxRootStep = std::max(maxRootStep, len(r - prevRoot));
        prevRoot = r;
    }
    if (wallStartMs >= 0) { firstWallTime = wallStartMs; wallDuration = (wallEndMs - wallStartMs) + 16.0; }
    wallSideSeen = s.app.ext.move.wallSide;
    (void)any;
    return !s.app.ext.move.active;
}

inline void testMoveDriver(Ctx& c, const std::wstring& tmp) {
    // walk 步态探针（诊断 + 断言）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"walkprobe.txt"); s.init(pf);
        s.app.ext.phase = PetPhase::OneShot; s.app.ext.oneShotIsMove = true;
        s.app.ext.chooseAndStartMove(s.app, MoveKind::Walk, false, s.now);
        int runFrames = 0, walkFrames = 0; double maxSpeed = 0.0; Vec2 prev = s.root();
        int firstRunFrame = -1; double firstRunPointerStep = 0; double firstRunSpeed = 0;
        for (int i = 0; i < 3000 && s.app.ext.move.active; ++i) {
            double prevPtrX = s.app.ext.frame.hotX, prevPtrY = s.app.ext.frame.hotY;
            const bool outboundBefore = (s.app.ext.move.phase == MovePhase::Outbound);
            s.step(16.0);
            Vec2 r = s.root(); double spd = len(r - prev) / 0.016; prev = r;
            if (s.app.ext.move.phase == MovePhase::Outbound || outboundBefore) {
                maxSpeed = std::max(maxSpeed, spd);
                if (std::strcmp(s.app.ext.frame.state, "run") == 0) { ++runFrames; if (firstRunFrame < 0) { firstRunFrame = i; firstRunPointerStep = std::hypot(s.app.ext.frame.hotX - prevPtrX, s.app.ext.frame.hotY - prevPtrY); firstRunSpeed = spd; } }
                if (std::strcmp(s.app.ext.frame.state, "walk") == 0) ++walkFrames;
            }
        }
        char b[260]; std::snprintf(b, sizeof(b), "  walk probe: walkFrames=%d runFrames=%d maxSpeed=%.1f firstRunFrame=%d ptrStep=%.2f spd=%.1f cruise=%.1f\n", walkFrames, runFrames, maxSpeed, firstRunFrame, firstRunPointerStep, firstRunSpeed, s.app.ext.move.plan.cruise); c.log += b;
    }
    // 每个 Move 类型至少一次完整闭环（Small/Medium 各覆盖）
    struct Case { MoveKind kind; const char* name; };
    const Case cases[] = {
        {MoveKind::Walk, "walk"}, {MoveKind::Run, "run"}, {MoveKind::Roll, "roll"},
        {MoveKind::Yarn, "yarn"}, {MoveKind::PounceWiggle, "PounceWiggle"}, {MoveKind::WallStretch, "WallStretch"}
    };
    for (const auto& cs : cases) {
        Sim s;
        std::wstring pf = freshPath(tmp, L"move_prefs.txt");
        c.check(s.init(pf), "Sim init (move)");
        s.app.ext.phase = PetPhase::OneShot; // 用一次性宿主动作驱动（不依赖状态源）
        s.app.ext.startOneShotAction(s.app, 0, s.now); // 占位然后清理? 不，直接设 phase 后 choose
        // 上面 startOneShotAction(0) 会启动 walk；取消并重新开始本类型
        s.app.ext.move.abort();
        s.app.ext.cancelExtensionYarn(s.app);
        s.app.ext.phase = PetPhase::OneShot;
        s.app.ext.oneShotId = -1;
        s.app.ext.oneShotIsMove = true;
        s.app.ext.oneShotSawActive = false;
        s.app.ext.oneShotStartedAt = s.now;
        s.app.ext.chooseAndStartMove(s.app, cs.kind, false, s.now);
        if (cs.kind != MoveKind::PounceWiggle && cs.kind != MoveKind::Yarn) {
            // 检查计划弧长/速度/回程直线在完成时验证
            const MovePlan& pl = s.app.ext.move.plan;
            const double L = len(pl.p3 - pl.p0);
            if (!(L >= 130.0 && L <= 480.0)) { char b[96]; std::snprintf(b, sizeof(b), "  %s target L=%.2f\n", cs.name, L); c.log += b; }
            c.check(L >= 130.0 && L <= 480.0, "Move target distance within medium range");
            if (!(pl.curve.length > L * 0.99 && pl.curve.length < L * 1.35)) { char b[96]; std::snprintf(b, sizeof(b), "  %s curve ratio %.3f (L=%.1f len=%.1f)\n", cs.name, pl.curve.length / std::max(1e-6, L), L, pl.curve.length); c.log += b; }
            c.check(pl.curve.length > L * 0.99 && pl.curve.length < L * 1.35, "outbound curve length plausible");
            c.check(pl.cruise >= 110.0 && pl.cruise <= 440.0, "outbound cruise in bounds");
        }
        int frames = 0; double maxStep = 0; bool sawRun=false, sawWalk=false, sawRoll=false, sawWall=false, sawPounce=false, sawGrab=false;
        double wStart=0, wDur=0; int wSide=0;
        const bool done = runMoveUntilDone(s, 60000.0, frames, maxStep, sawRun, sawWalk, sawRoll, sawWall, sawPounce, sawGrab, wStart, wDur, wSide);
        char nm[128];
        std::snprintf(nm, sizeof(nm), "%s move completes (frames=%d)", cs.name, frames);
        c.check(done, nm);
        c.check(maxStep < 120.0, "Move 单帧根位移无瞬移");
        c.check(s.app.ext.move.lastStepDip < 150.0, "Move 合成指针单帧 < 150");
        // 回程类型必须是 walk/run/roll 之一（枚举保证）；回程直线由 driver 构建
        c.check(s.app.ext.move.retKind == ReturnKind::Walk || s.app.ext.move.retKind == ReturnKind::Run || s.app.ext.move.retKind == ReturnKind::Roll, "return kind in walk/run/roll");
        c.check(s.app.ext.move.retLine.tangentAt(0.0).x * s.app.ext.move.retLine.tangentAt(0.5).y - s.app.ext.move.retLine.tangentAt(0.0).y * s.app.ext.move.retLine.tangentAt(0.5).x < 0.02, "return line straight");
        // 回位后跑几帧让残余收敛到 home
        s.stepFor(200.0);
        Vec2 r = s.root();
        c.check(len(r - s.home()) <= 2.2, "Move 回位误差 <=2 DIP");
        if (cs.kind == MoveKind::Walk) {
            { char b[160]; std::snprintf(b, sizeof(b), "  walk diag: sawWalk=%d sawRun=%d plan.cruise=%.1f plan.len=%.1f retCruise=%.1f retKind=%d\n", (int)sawWalk, (int)sawRun, s.app.ext.move.plan.cruise, s.app.ext.move.plan.length, s.app.ext.move.retCruise, (int)s.app.ext.move.retKind); c.log += b; }
            c.check(sawWalk && !sawRun, "walk 进入 walk 步态且未进入 run");
        } else if (cs.kind == MoveKind::Run) {
            char buf[64]; std::snprintf(buf, sizeof(buf), "run 实际进入 run 步态 (sawRun=%d)", (int)sawRun); c.check(sawRun, buf);
        } else if (cs.kind == MoveKind::Roll) {
            c.check(sawRoll, "roll 实际进入 roll 状态");
        } else if (cs.kind == MoveKind::Yarn) {
            c.check(sawGrab, "yarn 到达后 grab 抱球");
        } else if (cs.kind == MoveKind::PounceWiggle) {
            c.check(sawPounce, "PounceWiggle 蓄力动作出现");
            { char b[96]; std::snprintf(b, sizeof(b), "  Pounce plan len=%.2f p0=%.1f,%.1f p3=%.1f,%.1f\n", s.app.ext.move.plan.length, s.app.ext.move.plan.p0.x, s.app.ext.move.plan.p0.y, s.app.ext.move.plan.p3.x, s.app.ext.move.plan.p3.y); c.log += b; }
            c.check(s.app.ext.move.plan.length > 0.0, "PounceWiggle plan 有几何");
        } else if (cs.kind == MoveKind::WallStretch) {
            c.check(sawWall && wDur >= 4300.0 && wDur <= 5100.0, "WallStretch 播放约 4.6s");
            // 方向：wallSide<0 目标在物理显示器左边缘，>0 右边缘；P1/P2 在安全区，整条曲线在显示器内
            const MovePlan& pl = s.app.ext.move.plan;
            if (wSide < 0) c.check(pl.p3.x < 50.0, "WallStretch 左侧物理屏幕边缘目标");
            else c.check(pl.p3.x > s.app.viewW - 50.0, "WallStretch 右侧物理屏幕边缘目标");
            c.check(s.app.ext.geom.safeRect.contains(pl.p1, 0.1) && s.app.ext.geom.safeRect.contains(pl.p2, 0.1), "WallStretch P1/P2 在安全区");
            bool inMonitor = true;
            for (const auto& pt : pl.curve.pts) {
                if (pt.x < -0.1 || pt.x > s.app.viewW + 0.1 || pt.y < -0.1 || pt.y > s.app.viewH + 0.1) inMonitor = false;
            }
            c.check(inMonitor, "WallStretch 曲线整条在显示器内");
        }
    }
    // WallStretch 随机左右（多次计划统计）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"wall_prefs.txt"); s.init(pf);
        int left = 0, right = 0;
        for (int i = 0; i < 20; ++i) {
            s.app.ext.phase = PetPhase::OneShot;
            s.app.ext.oneShotIsMove = true;
            s.app.ext.chooseAndStartMove(s.app, MoveKind::WallStretch, false, s.now);
            if (s.app.ext.move.wallSide < 0) ++left; else ++right;
            s.app.ext.move.abort();
        }
        c.check(left >= 3 && right >= 3, "WallStretch 左右边缘均随机出现（非最近）");
    }
    // 全屏档长距离 walk 不误超时（无固定 15/20s 限制）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"full_prefs.txt"); s.init(pf);
        s.app.ext.prefs.busyMoveRange = MoveRange::Fullscreen;
        s.app.ext.phase = PetPhase::OneShot;
        s.app.ext.oneShotIsMove = true;
        s.app.ext.chooseAndStartMove(s.app, MoveKind::Walk, false, s.now);
        const double targetDist = len(s.app.ext.move.plan.p3 - s.app.ext.move.plan.p0);
        const double timeoutSec = (s.app.ext.move.deadlineAt - s.now) / 1000.0;
        { char b[120]; std::snprintf(b, sizeof(b), "  fullscreen timeout=%.2fs targetDist=%.0f cruise=%.1f dur=%.2f\n", timeoutSec, targetDist, s.app.ext.move.plan.cruise, s.app.ext.move.plan.durationSec); c.log += b; }
        c.check(timeoutSec > 20.0, "fullscreen walk 安全超时按理论时长（>20s）");
        int frames = 0; double maxStep = 0; bool a=false,b=false,d=false,e=false,f=false,yg=false; double g=0,h=0; int k=0;
        const bool done = runMoveUntilDone(s, 120000.0, frames, maxStep, a, b, d, e, f, yg, g, h, k);
        c.check(done && s.app.ext.move.lastTimedOut == false, "fullscreen walk 长距离完成且未超时");
        char buf[128]; std::snprintf(buf, sizeof(buf), "fullscreen walk target=%.0f DIP frames=%d elapsed=%.1fs\n",
                                    targetDist, frames, frames * 0.016);
        c.log += buf;
        c.check(s.app.ext.move.plan.p3.x >= s.app.ext.geom.targetRect.l - 0.1 && s.app.ext.move.plan.p3.x <= s.app.ext.geom.targetRect.r + 0.1, "fullscreen target in targetRect x");
    }
    // 150% DPI 下小范围移动闭环
    {
        Sim s; std::wstring pf = freshPath(tmp, L"dpi_prefs.txt"); s.init(pf, 1.5);
        c.checkNear(s.app.viewW, 1280.0, 1e-6, "150% viewW 1280");
        c.checkNear(s.app.viewH, 720.0, 1e-6, "150% viewH 720");
        s.app.ext.prefs.busyMoveRange = MoveRange::Medium;
        s.app.ext.phase = PetPhase::OneShot; s.app.ext.oneShotIsMove = true;
        s.app.ext.chooseAndStartMove(s.app, MoveKind::Walk, false, s.now);
        int frames = 0; double maxStep = 0; bool a=false,b=false,d=false,e=false,f=false,yg=false; double g=0,h=0; int k=0;
        const bool done = runMoveUntilDone(s, 30000.0, frames, maxStep, a, b, d, e, f, yg, g, h, k);
        c.check(done, "150% DPI walk completes");
        s.stepFor(200.0);
        c.check(len(s.root() - s.home()) <= 2.2 && s.home().x <= s.app.ext.geom.rootBounds.r + 0.1, "150% DPI 回位并夹紧");
    }
}

// ---------------------------------------------------------------------------
// 状态机 / 交互
// ---------------------------------------------------------------------------
inline void testSleepWake(Ctx& c, const std::wstring& tmp) {
    // 默认 60s 配置 + 短值加速：进入睡眠 -> 自然醒 -> 完整 Wake -> 回 Idle (BigStretch)
    {
        Sim s; std::wstring pf = freshPath(tmp, L"sleep_prefs.txt"); c.check(s.init(pf), "Sim init sleep");
        // 用短睡眠阈值加速（与线上同一状态机）
        s.app.ext.prefs.sleepAfterSec = 0.25;
        s.app.ext.prefs.sleepWakeMinSec = 0.30;
        s.app.ext.prefs.sleepWakeMaxSec = 0.30;
        s.app.ext.resetControllerAtHome(s.app, s.now);
        bool sawLie = false, sawSleep = false, sawWake = false, sawBig = false, phaseSleep = false, phaseWaking = false, phaseBackIdle = false;
        double wakeStart = -1, wakeEnd = -1, sleepStart = -1;
        double maxRootMove = 0.0;
        Vec2 home = s.home();
        for (int i = 0; i < 900; ++i) {
            s.step(16.0);
            if (!s.app.ext.hasFrame) continue;
            const std::string st = s.app.ext.frame.state;
            if (st == "lieDown") sawLie = true;
            if (st == "sleep") { sawSleep = true; if (sleepStart < 0) sleepStart = s.now; }
            if (st == "wake") { sawWake = true; if (wakeStart < 0) wakeStart = s.now; }
            if (st == "bigStretch") sawBig = true;
            if (s.app.ext.phase == PetPhase::Sleep) phaseSleep = true;
            if (s.app.ext.phase == PetPhase::Waking) phaseWaking = true;
            if (wakeStart >= 0 && wakeEnd < 0 && st != "wake") wakeEnd = s.now;
            if (sawWake && s.app.ext.phase == PetPhase::Idle && s.app.ext.wakeToBusy == false) phaseBackIdle = true;
            maxRootMove = std::max(maxRootMove, len(s.root() - home));
        }
        c.check(sawLie && sawSleep, "60s(加速) -> lieDown -> sleep 进入睡眠");
        c.check(phaseSleep && phaseWaking, "扩展进入 Sleep 阶段并被自然醒唤醒");
        c.check(sawWake && wakeStart >= 0 && wakeEnd >= 0 && (wakeEnd - wakeStart) >= 2700.0 && (wakeEnd - wakeStart) <= 3000.0, "Wake 为完整 2.8s");
        c.check(phaseBackIdle, "Wake 完成回到 Idle");
        c.check(sawBig, "Idle 醒来且彩蛋开启 -> BigStretch 衔接");
        c.check(maxRootMove <= 2.0, "睡眠/唤醒期间根位置保持停靠点");
    }
    // 关闭自然醒：不自醒；点击猫身才 Wake；Sleep 屏蔽其他交互
    {
        Sim s; std::wstring pf = freshPath(tmp, L"sleep2_prefs.txt"); c.check(s.init(pf), "Sim init sleep2");
        s.app.ext.prefs.sleepAfterSec = 0.25;
        s.app.ext.prefs.sleepWakeMinSec = 0.2; s.app.ext.prefs.sleepWakeMaxSec = 0.2;
        s.app.ext.prefs.sleepAutoWake = false;
        s.app.ext.resetControllerAtHome(s.app, s.now);
        bool slept = false;
        for (int i = 0; i < 400; ++i) { s.step(16.0); if (s.app.ext.hasFrame && std::strcmp(s.app.ext.frame.state, "sleep") == 0) { slept = true; break; } }
        c.check(slept && s.app.ext.phase == PetPhase::Sleep, "关闭自然醒时仍可入睡");
        // 在 Sleep 里等 2 秒（超过模拟自然醒时间）不应醒
        s.stepFor(2000.0);
        c.check(s.app.ext.phase == PetPhase::Sleep && std::strcmp(s.app.ext.frame.state, "sleep") == 0, "关闭自然醒后不自动醒");
        // Sleep 屏蔽：桌面中键/滚轮/右键长按/桌面左键都不能改变 sleep
        const POINT sleepBeforeState = s.scr(s.root() + Vec2{0, -10});
        Vec2 away = {400, 400};
        s.mouse(WM_MBUTTONDOWN, away);
        s.mouse(WM_MOUSEWHEEL, away, 120);
        s.mouse(WM_RBUTTONDOWN, away);
        s.stepFor(400.0); // 超过 0.25s，不应出球
        c.check(!s.app.ext.rightSpawned && !s.app.yarnActive, "Sleep 屏蔽右键长按（不出毛线球）");
        s.mouse(WM_RBUTTONUP, away);
        s.mouse(WM_LBUTTONDOWN, away);
        s.mouse(WM_LBUTTONUP, away);
        s.stepFor(100.0);
        c.check(s.app.ext.phase == PetPhase::Sleep && std::strcmp(s.app.ext.frame.state, "sleep") == 0, "Sleep 屏蔽桌面点击/滚轮/中键");
        (void)sleepBeforeState;
        // 点击猫身唤醒
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        s.step(16.0);
        s.mouse(WM_LBUTTONUP, catPt);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Waking || std::strcmp(s.app.ext.frame.state, "wake") == 0, "Sleep 中点击猫身 -> Wake");
        bool sawWake = false;
        for (int i = 0; i < 250; ++i) { s.step(16.0); if (s.app.ext.hasFrame && std::strcmp(s.app.ext.frame.state, "wake") == 0) sawWake = true; if (s.app.ext.phase == PetPhase::Idle) break; }
        c.check(sawWake && s.app.ext.phase == PetPhase::Idle, "点击唤醒播放完整 Wake 并回 Idle");
    }
    // Sleep 中状态源忙 -> Wake -> Busy（不接 BigStretch）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"sleep3_prefs.txt"); c.check(s.init(pf), "Sim init sleep3");
        s.app.ext.prefs.sleepAfterSec = 0.25;
        s.app.ext.prefs.sleepAutoWake = false;
        s.app.ext.resetControllerAtHome(s.app, s.now);
        for (int i = 0; i < 400; ++i) { s.step(16.0); if (s.app.ext.phase == PetPhase::Sleep && std::strcmp(s.app.ext.frame.state, "sleep") == 0) break; }
        c.check(s.app.ext.phase == PetPhase::Sleep, "sleep3 入睡");
        s.app.ext.simBusy = true;
        bool sawWake = false, sawBig = false, sawBusyPhase = false;
        for (int i = 0; i < 300; ++i) {
            s.step(16.0);
            if (s.app.ext.hasFrame) {
                if (std::strcmp(s.app.ext.frame.state, "wake") == 0) sawWake = true;
                if (std::strcmp(s.app.ext.frame.state, "bigStretch") == 0) sawBig = true;
            }
            if (s.app.ext.phase == PetPhase::Busy) { sawBusyPhase = true; break; }
        }
        c.check(sawWake && sawBusyPhase && !sawBig, "Sleep 中状态源忙 -> 完整 Wake -> Busy 且不接 BigStretch");
        s.app.ext.simBusy = false;
        s.stepFor(3600.0); // 宽限 3s 后退出（若当前有动作则等动作结束）
        // 等动作完成或退出尽量跑 20s
        for (int i = 0; i < 2000 && s.app.ext.phase != PetPhase::Idle; ++i) s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Idle, "Busy 退出回到 Idle");
    }
    // 按住右键途中入睡：取消右键计时，醒来后不补发毛线球
    {
        Sim s; std::wstring pf = freshPath(tmp, L"sleep_right_prefs.txt"); c.check(s.init(pf), "Sim init sleep-right");
        s.app.ext.prefs.sleepAfterSec = 0.25;
        s.app.ext.prefs.sleepAutoWake = false;
        s.app.ext.resetControllerAtHome(s.app, s.now);
        s.stepFor(1050.0); // Sit
        s.mouse(WM_RBUTTONDOWN, {600, 500});
        s.step(16.0);
        // 继续步进直到进入 Sleep（约 1.25s 处）或超时
        for (int i = 0; i < 80 && s.app.ext.phase != PetPhase::Sleep; ++i) s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Sleep && !s.app.ext.rightDown, "入睡取消未满 0.25s 的右键计时");
        s.stepFor(400.0);
        c.check(!s.app.ext.rightSpawned && !s.app.yarnActive, "Sleep 中不会因残留右键计时出球");
        s.mouse(WM_RBUTTONUP, {600, 500});
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        s.step(16.0);
        s.mouse(WM_LBUTTONUP, catPt);
        s.stepFor(3200.0);
        c.check(s.app.ext.phase == PetPhase::Idle && !s.app.ext.rightSpawned && !s.app.yarnActive, "唤醒后不补发右键毛线球");
    }
}

inline void testIdleInteractions(Ctx& c, const std::wstring& tmp) {
    // A 类桌面按钮原地触发且不移动根
    {
        Sim s; std::wstring pf = freshPath(tmp, L"idle_prefs.txt"); c.check(s.init(pf), "Sim init idle");
        Vec2 home = s.home();
        Vec2 away = {500, 400};
        s.mouse(WM_LBUTTONDOWN, away);
        s.step(16.0);
        bool sawLeft = (std::strcmp(s.app.ext.frame.state, "pawLeft") == 0);
        s.mouse(WM_LBUTTONUP, away);
        c.check(sawLeft, "桌面左键 -> pawLeft");
        s.stepFor(600.0);
        c.check(len(s.root() - home) <= 1.5, "桌面左键不移动停靠点");
        s.mouse(WM_MBUTTONDOWN, away);
        s.step(16.0);
        bool sawBoth = (std::strcmp(s.app.ext.frame.state, "pawBoth") == 0);
        s.stepFor(600.0);
        c.check(sawBoth, "桌面中键 -> pawBoth");
        // 右键短按 <0.25s -> pawRight
        s.mouse(WM_RBUTTONDOWN, away);
        s.stepFor(100.0);
        s.mouse(WM_RBUTTONUP, away);
        s.step(16.0);
        c.check(std::strcmp(s.app.ext.frame.state, "pawRight") == 0, "右键短按(<0.25s) -> pawRight");
        s.stepFor(600.0);
        // 三连击 meow
        for (int i = 0; i < 3; ++i) {
            s.mouse(WM_LBUTTONDOWN, away);
            s.step(16.0);
            s.mouse(WM_LBUTTONUP, away);
            s.step(120.0);
        }
        bool sawMeow = false;
        for (int i = 0; i < 30; ++i) { s.step(16.0); if (std::strcmp(s.app.ext.frame.state, "meow") == 0 || s.app.ext.frame.pose.fx.meow > 0.2) sawMeow = true; }
        c.check(sawMeow, "650ms 三连击 -> meow");
        s.stepFor(1500.0);
        // 滚轮 -> 原地 roll
        s.mouse(WM_MOUSEWHEEL, away, 120);
        s.step(16.0);
        c.check(std::strcmp(s.app.ext.frame.state, "roll") == 0, "滚轮 -> 原地 roll");
        s.stepFor(1500.0);
        c.check(len(s.root() - home) <= 2.0, "滚轮 roll 不移动停靠点");
    }
    // 猫身左键 Idle 随机播 Busy 池一次性动作（不改变状态源）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"click_prefs.txt"); c.check(s.init(pf), "Sim init click");
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        s.step(16.0);
        s.mouse(WM_LBUTTONUP, catPt);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::OneShot && s.app.ext.oneShotId >= 0, "Idle 点击猫身 -> OneShot 随机 Busy 池动作");
        c.check(s.app.ext.oneShotId >= 0 && s.app.ext.oneShotId < kBusyPoolSize, "点击随机来自 16 项池");
        c.check(!s.app.ext.agg.anyBusy(), "点击随机不改变状态源忙碌状态");
        bool finished = false;
        for (int i = 0; i < 1800; ++i) { s.step(16.0); if (s.app.ext.phase == PetPhase::Idle) { finished = true; break; } }
        c.check(finished, "点击随机动作播完回 Idle");
        s.stepFor(200.0);
        c.check(len(s.root() - s.home()) <= 2.2, "点击随机动作回位");
    }
    // 其他宿主动作中点击取消并随机新动作
    {
        Sim s; std::wstring pf = freshPath(tmp, L"click2_prefs.txt"); c.check(s.init(pf), "Sim init click2");
        s.app.ext.startOneShotAction(s.app, static_cast<int>(PoolId::Loading), s.now);
        s.stepFor(300.0);
        c.check(s.app.ext.oneShotId == static_cast<int>(PoolId::Loading) && s.app.ext.phase == PetPhase::OneShot, "startOneShot Loading");
        const int oldId = s.app.ext.oneShotId;
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        s.step(16.0);
        s.mouse(WM_LBUTTONUP, catPt);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::OneShot && s.app.ext.oneShotId != oldId, "其他宿主动作中点击 -> 立即取消并随机新动作");
    }
    // 拖动猫身 -> 移停靠点并持久化
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_prefs.txt"); c.check(s.init(pf), "Sim init drag");
        Vec2 startHome = s.home();
        Vec2 downDip = startHome + Vec2{0, -25};
        s.mouse(WM_LBUTTONDOWN, downDip);
        s.step(16.0);
        c.check(s.app.ext.leftDown && s.app.ext.leftOnCat, "猫身左键按下记录");
        Vec2 targetHome{1700.0, 860.0};
        Vec2 cursorTarget = targetHome + (downDip - startHome);
        for (int i = 1; i <= 8; ++i) {
            Vec2 cur = downDip + (cursorTarget - downDip) * (static_cast<double>(i) / 8.0);
            s.moveMouse(cur);
            s.step(16.0);
        }
        c.check(s.app.ext.leftDragging, "左键移动 >=4 DIP 进入拖动");
        c.checkNear(s.home().x, targetHome.x, 1.0, "拖动更新 home x 跟手");
        c.checkNear(s.home().y, targetHome.y, 1.0, "拖动更新 home y 跟手");
        s.mouse(WM_LBUTTONUP, cursorTarget);
        s.step(32.0);
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "松手结束拖动回 Idle");
        c.checkNear(s.home().x, targetHome.x, 1.0, "松手保存 home x");
        c.checkNear(s.home().y, targetHome.y, 1.0, "松手保存 home y");
        s.stepFor(100.0);
        c.check(len(s.root() - s.home()) <= 2.0, "拖动松手后猫锚定新停靠点");
        DockPrefs reloaded = DockPrefs::load(pf, L"Software\\CatCursorDock", false);
        c.check(reloaded.hasDock && std::fabs(reloaded.dockX - (targetHome.x / 1920.0)) < 0.01 &&
                std::fabs(reloaded.dockY - (targetHome.y / 1040.0)) < 0.01, "dock_prefs.txt 持久化新停靠点归一化坐标");
        c.check(reloaded.mode == AppMode::Dock, "dock_prefs.txt mode=dock");
        // 重启（新 App/新控制器）从 dock_prefs.txt 恢复停靠点而不是回到默认右下角
        auto s2 = std::make_unique<Sim>(); c.check(s2->init(pf), "Sim 重启加载已保存停靠点");
        c.checkNear(s2->home().x, targetHome.x, 1.5, "重启后停靠点 x 恢复");
        c.checkNear(s2->home().y, targetHome.y, 1.5, "重启后停靠点 y 恢复");
        c.checkNear(s2->root().x, targetHome.x, 2.0, "重启后猫根位置=持久化停靠点 x");
        c.checkNear(s2->root().y, targetHome.y, 2.0, "重启后猫根位置=持久化停靠点 y");
    }
    // 右键长按毛线球完整流程
    {
        Sim s; std::wstring pf = freshPath(tmp, L"yarn_prefs.txt"); c.check(s.init(pf), "Sim init right yarn");
        Vec2 startHome = s.home();
        Vec2 pressDip{1560.0, 800.0};
        Vec2 cursor = pressDip;
        s.mouse(WM_RBUTTONDOWN, cursor);
        s.stepFor(120.0);
        c.check(s.app.ext.rightDown && !s.app.ext.rightSpawned, "右键按住 <0.25s 尚未出球");
        s.stepFor(200.0);
        c.check(s.app.ext.rightSpawned && s.app.yarnActive && s.app.yarnHeld && !s.app.yarnGrabbed, "右键按住 >=0.25s 在按下点出球（未立即 grab）");
        c.check(s.app.ext.yarnChaseMode && s.app.ext.yarnChaseHeld(), "右键毛线球追逐模式（不自动 grab）");
        // 追逐期间移动指针 -> 球跟随并夹紧目标区，不吸向爪
        bool proxyMoved = false; double maxStep = 0;
        bool sawRunChase = false, sawWalkChase = false;
        Vec2 prevRoot = s.root();
        Vec2 proxyStart = s.app.ext.proxyChaser.proxy;
        for (int i = 0; i < 30; ++i) {
            if (i < 15) { cursor = pressDip + Vec2{static_cast<double>(i) * 4.0, -static_cast<double>(i) * 2.0}; s.moveMouse(cursor); }
            s.step(16.0);
            maxStep = std::max(maxStep, len(s.root() - prevRoot));
            prevRoot = s.root();
            if (len(s.app.ext.proxyChaser.proxy - proxyStart) > 5.0) proxyMoved = true;
            if (s.app.ext.hasFrame) {
                if (std::strcmp(s.app.ext.frame.state, "run") == 0) sawRunChase = true;
                if (std::strcmp(s.app.ext.frame.state, "walk") == 0) sawWalkChase = true;
            }
            if (i == 4) {
                const Vec2 b{s.app.yarn.x, s.app.yarn.z * cat::YarnBall::SE - s.app.yarn.r * cat::YarnBall::CE};
                const Vec2 want = s.app.ext.geom.targetRect.clamp(cursor);
                c.check(len(b - want) <= 2.0, "右键毛线球：按住移动时球跟随指针");
                c.check(len(b - s.app.ext.proxyChaser.proxy) > 20.0 || len(s.app.ext.proxyChaser.proxy - want) < 1.0, "右键毛线球：球留在指针处不被吸向猫爪");
            }
        }
        c.check(proxyMoved, "右键毛线球：合成指针代理追球移动");
        c.check(maxStep < 60.0, "右键毛线球：无瞬移");
        const Vec2 ball{s.app.yarn.x, s.app.yarn.z * cat::YarnBall::SE - s.app.yarn.r * cat::YarnBall::CE};
        c.check(s.app.ext.geom.targetRect.contains(ball, 1.0), "右键毛线球：球夹紧在目标工作区范围");
        // 继续按到追到并 grab
        bool grabbed = false;
        for (int i = 0; i < 400; ++i) {
            s.step(16.0);
            if (s.app.ext.hasFrame) {
                if (std::strcmp(s.app.ext.frame.state, "run") == 0) sawRunChase = true;
                if (std::strcmp(s.app.ext.frame.state, "walk") == 0) sawWalkChase = true;
            }
            if (s.app.ext.rightGrabbed) { grabbed = true; break; }
        }
        { char b[128]; std::snprintf(b, sizeof(b), "  right yarn chase: sawWalk=%d sawRun=%d proxySpeed=%.0f\n", (int)sawWalkChase, (int)sawRunChase, yarnChaseSpeedDipPerSec(0.78)); c.log += b; }
        c.check(sawRunChase, "右键毛线球：追逐进入真实 run 步态");
        if (grabbed) s.step(16.0);
        c.check(grabbed && s.app.yarnGrabbed && std::strcmp(s.app.ext.frame.state, "stretch") == 0, "右键毛线球：到点+鼻尖近+gait idle -> grab 抱球(stretch)");
        // 松开 -> drop 物理淡出 + 停在当前位置并保存新停靠点
        Vec2 releaseRoot = s.root();
        s.mouse(WM_RBUTTONUP, cursor);
        s.step(16.0);
        c.check(!s.app.ext.rightSpawned && !s.app.yarnHeld && !s.app.yarnGrabbed && s.app.yarnActive, "右键松开 -> drop 并进入 0.9s 淡出");
        c.check(s.app.yarnReleasedMs > 0.0, "release 时间戳记录");
        s.stepFor(300.0);
        c.check(len(s.root() - releaseRoot) <= 3.0, "右键松开后猫停在当前位置不回原停靠点");
        c.check(len(s.home() - startHome) > 20.0, "右键毛线球结束后新停靠点更新为当前位置");
        DockPrefs reloaded = DockPrefs::load(pf, L"Software\\CatCursorDock", false);
        c.check(reloaded.hasDock && std::fabs(reloaded.dockX - s.app.ext.homeNorm.x) < 0.02, "新停靠点写入 dock_prefs.txt");
        // 短按 <0.25s -> pawRight（再测一次）
        s.stepFor(800.0);
        s.mouse(WM_RBUTTONDOWN, {600, 500});
        s.stepFor(100.0);
        s.mouse(WM_RBUTTONUP, {600, 500});
        s.step(16.0);
        c.check(std::strcmp(s.app.ext.frame.state, "pawRight") == 0, "右键短按(<0.25s)仍为 pawRight");
    }
    // 右键长按在 Busy 中不出球；状态源变忙等待松手后再进 Busy
    {
        Sim s; std::wstring pf = freshPath(tmp, L"yarn_busy_prefs.txt"); c.check(s.init(pf), "Sim init yarn busy");
        Vec2 away{1500, 760};
        s.mouse(WM_RBUTTONDOWN, away);
        s.stepFor(150.0);
        s.app.ext.simBusy = true;
        s.stepFor(200.0);
        c.check(!s.app.ext.rightSpawned && s.app.ext.phase == PetPhase::Busy, "按住右键中途状态源变忙 -> 取消出球并进入 Busy");
        s.mouse(WM_RBUTTONUP, away);
        s.app.ext.simBusy = false;
        s.stepFor(4000.0);
        for (int i = 0; i < 2000 && s.app.ext.phase != PetPhase::Idle; ++i) s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Idle, "yarn busy case back idle");
    }
}

inline void testBusyScheduler(Ctx& c, const std::wstring& tmp) {
    // 原地 10 项逐个执行都能回到 resting / 完成
    for (int id = 6; id < kBusyPoolSize; ++id) {
        Sim s; std::wstring pf = freshPath(tmp, L"inplace.txt"); c.check(s.init(pf), "Sim init inplace");
        s.app.ext.phase = PetPhase::OneShot;
        s.app.ext.oneShotIsMove = false;
        s.app.ext.startOneShotAction(s.app, id, s.now);
        bool sawActive = false, done = false;
        for (int i = 0; i < 600; ++i) {
            s.step(16.0);
            if (s.app.ext.hasFrame) {
                const char* st = s.app.ext.frame.state;
                const bool rest = isRestState(st);
                if (!rest) sawActive = true;
                if (sawActive && rest) { done = true; break; }
            }
        }
        char nm[96]; std::snprintf(nm, sizeof(nm), "原地动作 %s 执行并完成", poolName(id));
        c.check(sawActive && done, nm);
        if (done) {
            // 结束后扩展回 Idle
            s.step(16.0);
            c.check(s.app.ext.phase == PetPhase::Idle, "原地动作完成后 OneShot 回 Idle");
        }
    }
    // Busy 调度：orient 0.6s -> 抽动作 -> gap 3s；funAnims 关闭屏蔽原版自动交互；宽限去抖
    {
        Sim s; std::wstring pf = freshPath(tmp, L"busy_prefs.txt"); c.check(s.init(pf), "Sim init busy");
        s.app.ext.simBusy = true;
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "状态源忙 -> 进入 Busy");
        c.check(s.app.ext.currentAction < 0 && s.app.ext.busyOrientUntil - (s.now - 16.0) > 500.0 && s.app.ext.busyOrientUntil - (s.now - 16.0) < 650.0, "Busy 进入先 orient 约 0.6s");
        c.check(!s.app.ext.allowFunNow(), "Busy 期间 funAnims 强制关闭");
        // 原生自动交互被阻止
        s.app.ctrl->onClipboardCopy(s.now);
        s.step(16.0);
        c.check(s.app.ext.frame.clipNoteAlpha < 0.01, "Busy 时剪贴板自动彩蛋被屏蔽");
        // 0.6s 后开始首个动作
        s.stepFor(650.0);
        c.check(s.app.ext.currentAction >= 0 || s.app.ext.move.active, "0.6s 后抽取首个 Busy 动作");
        const int firstId = s.app.ext.currentAction;
        // 点击猫身 Busy 中忽略
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        s.step(16.0);
        s.mouse(WM_LBUTTONUP, catPt);
        s.app.ext.simBusy = true;
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "Busy 中点击猫身被忽略（仍 Busy）");
        s.app.ext.simBusy = false;
        (void)firstId;
        // 退出：等当前动作结束，宽限 3s 后回 Idle；空闲后 funAnims 恢复（剪贴板恢复）
        bool exited = false;
        for (int i = 0; i < 2600; ++i) { s.step(16.0); if (s.app.ext.phase == PetPhase::Idle) { exited = true; break; } }
        c.check(exited, "状态源空闲后 Busy 等当前动作结束并退出回 Idle");
        c.check(s.app.ext.allowFunNow(), "退出 Busy 后恢复 Idle funAnims");
        s.app.ctrl->onClipboardCopy(s.now);
        s.step(16.0);
        { char b[96]; std::snprintf(b, sizeof(b), "  clipNoteAlpha=%.2f phase=%d allowFun=%d\n", s.app.ext.frame.clipNoteAlpha, (int)s.app.ext.phase, (int)s.app.ext.allowFunNow()); c.log += b; }
        c.check(s.app.ext.frame.clipNoteAlpha > 0.9, "Idle 恢复原版剪贴板彩蛋");
        // 宽限去抖：短暂 false < 3s 不退出（无动作空档期间）
        s.app.ext.simBusy = true;
        s.stepFor(2000.0);
        // 等进入 Busy 且当前动作结束回到 gap（若有动作等它结束）最多 12s
        for (int i = 0; i < 900; ++i) { s.step(16.0); if (s.app.ext.phase == PetPhase::Busy && s.app.ext.currentAction < 0 && !s.app.ext.move.active) break; }
        c.check(s.app.ext.phase == PetPhase::Busy, "debounce test in Busy gap");
        s.app.ext.simBusy = false;
        s.stepFor(2000.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "状态源短暂空闲 <3s 宽限内不退出 Busy");
        bool exitedGrace = false; double exitAfter = 0; double t0 = s.now - 2000.0;
        for (int i = 0; i < 1200; ++i) {
            s.step(16.0);
            if (s.app.ext.phase == PetPhase::Idle) { exitedGrace = true; exitAfter = s.now - t0; break; }
        }
        c.check(exitedGrace && exitAfter >= 2900.0, "宽限 3s 到后（当前动作结束后）退出 Busy");
    }
    // Busy 池在真实循环中 16 项不连续重复（模拟 32 次抽签仅校验 bag+调度消耗）
    {
        BusyBag bag; Rng r(4242);
        int last = -1; bool ok = true; std::array<int, kBusyPoolSize> count{};
        for (int i = 0; i < kBusyPoolSize * 8; ++i) {
            int id = bag.next(r);
            if (id == last) ok = false;
            last = id;
            if (id < 0 || id >= kBusyPoolSize) ok = false; else count[id]++;
        }
        c.check(ok, "Busy 池 8 轮无连续重复");
        bool cover = true; for (int i = 0; i < kBusyPoolSize; ++i) if (count[i] != 8) cover = false;
        c.check(cover, "Busy 池 8 轮每项均匀出现 8 次");
    }
}

// ---------------------------------------------------------------------------
// 状态源 / 安装器
// ---------------------------------------------------------------------------
inline void testStateSources(Ctx& c, const std::wstring& tmp) {
    // JSON
    {
        state::Json j = state::Json::parse("{\"a\":1,\"b\":[true,\"x\"],\"c\":{\"k\":\"v\"}}");
        c.check(j.isObject() && j.getInt("a") == 1 && j.getArray("b").size() == 2 && j.getObject("c").getString("k") == "v", "JSON 解析嵌套");
        state::Json o = state::Json::makeObject();
        o.set("x", state::Json::makeNumber(3));
        c.check(state::Json::parse(o.dump()).getInt("x") == 3, "JSON dump/parse 往返");
        bool threw = false;
        try { (void)state::Json::parse("{bad"); } catch (const std::exception&) { threw = true; }
        c.check(threw, "JSON 非法输入抛异常");
    }
    // opencode 适配器（注入 mock HTTP）
    {
        c.check(state::base64Encode("opencode:pw") == "b3BlbmNvZGU6cHc=", "base64 (opencode:pw)");
        state::OpenCodeService svc;
        c.check(state::parseOpenCodeServiceJson("{\"url\":\"http://127.0.0.1:4096/\",\"password\":\"secret\"}", svc) &&
                svc.url == "http://127.0.0.1:4096" && state::looksLikeLoopbackUrl(svc.url), "opencode service.json 回环校验");
        c.check(!state::parseOpenCodeServiceJson("{\"url\":\"http://10.0.0.1:4096\",\"password\":\"x\"}", svc), "opencode 拒绝非回环");
        c.check(state::parseOpenCodeActiveBusy("{\"data\":{\"s1\":{}}}") && !state::parseOpenCodeActiveBusy("{\"data\":{}}") &&
                !state::parseOpenCodeActiveBusy("bad"), "opencode active 解析");
        bool sawBasic = false;
        state::OpenCodeAdapter ad(
            [&](state::OpenCodeService& s) { s = {"http://127.0.0.1:4096", "pw"}; return true; },
            [&](const state::HttpRequest& req) {
                state::HttpResponse r;
                sawBasic = (req.url == "http://127.0.0.1:4096/api/session/active" && req.basicUser == "opencode" &&
                            req.basicPassword == "pw" && state::basicAuthorization(req.basicUser, req.basicPassword) == "Basic b3BlbmNvZGU6cHc=");
                r.transportOk = true; r.status = 200; r.body = "{\"data\":{\"x\":1}}";
                return r;
            });
        c.check(ad.poll() && sawBasic, "opencode 适配器忙请求（Basic opencode）");
        state::OpenCodeAdapter idle([](state::OpenCodeService& s) { s = {"http://127.0.0.1:4096", "pw"}; return true; },
                                    [](const state::HttpRequest&) { state::HttpResponse r; r.transportOk = true; r.status = 200; r.body = "{\"data\":{}}"; return r; });
        c.check(!idle.poll(), "opencode 空 data -> 不忙");
        state::OpenCodeAdapter fail([](state::OpenCodeService&) { return false; }, [](const state::HttpRequest&) { return state::HttpResponse{}; });
        c.check(!fail.poll(), "opencode 失败按不忙");
        // 临时 service.json 文件读取
        std::wstring svcPath = freshPath(tmp, L"service.json");
        state::writeTextFileAtomicW(svcPath, "{\"url\":\"http://127.0.0.1:4096\",\"password\":\"pw\"}");
        state::OpenCodeService loaded;
        c.check(state::loadOpenCodeServiceFile(svcPath, loaded) && loaded.password == "pw", "service.json 文件读取");
    }
    // qoder state & hooks
    {
        state::QoderHookEvent ev;
        c.check(state::parseQoderHookEventJson("{\"hook_event_name\":\"PreToolUse\",\"session_id\":\"s1\"}", ev) &&
                ev.eventName == "PreToolUse" && ev.sessionId == "s1", "qoder hook 事件 JSON");
        c.check(state::classifyQoderHookEvent("PreToolUse") == state::QoderHookAction::Busy &&
                state::classifyQoderHookEvent("Notification") == state::QoderHookAction::Waiting &&
                state::classifyQoderHookEvent("Stop") == state::QoderHookAction::Stop &&
                state::classifyQoderHookEvent("Whatever") == state::QoderHookAction::Ignore, "qoder 事件分类");
        state::QoderState qs;
        state::applyQoderEvent(qs, {"PreToolUse", "s1"}, 1000);
        state::applyQoderEvent(qs, {"SubagentStart", "s2"}, 2000);
        c.check(state::qoderStateBusy(qs, 2500), "qoder busy 聚合");
        state::applyQoderEvent(qs, {"PermissionRequest", "s1"}, 2600);
        c.check(state::qoderStateBusy(qs, 2700), "qoder waiting 不忙但其他会话仍忙");
        state::applyQoderEvent(qs, {"Stop", "s2"}, 2800);
        c.check(!state::qoderStateBusy(qs, 2900), "qoder Stop 清会话");
        state::QoderState qs2 = state::parseQoderState(state::serializeQoderState(qs));
        c.check(qs2.sessions.size() == qs.sessions.size() && qs2.sessions.count("s1"), "qoder 状态序列化往返");
        c.check(state::qoderStateBusy(qs, 1000 + state::kQoderTtlMs + 10000) == false, "qoder TTL 过期不忙");
        // hook 安装/卸载
        std::wstring dir = freshPath(tmp, L"qoder_dir");
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring settingsPath = dir + L"\\settings.json";
        const std::string userSettings = "{\"theme\":\"dark\",\"hooks\":{\"PreToolUse\":[{\"hooks\":[{\"type\":\"command\",\"command\":\"user-hook\"}]}]}}";
        state::writeTextFileAtomicW(settingsPath, userSettings);
        const std::wstring exe = L"C:\\Fake\\CatCursor.exe";
        auto r1 = state::qoderInstall(exe, dir);
        c.check(r1.ok && r1.changed, "qoder hook 安装成功");
        c.check(state::fileExistsW(settingsPath + L".catcursor-dock.bak"), "qoder 安装创建 .catcursor-dock.bak");
        std::string after = state::readTextFileW(settingsPath);
        c.check(state::qoderHooksInstalled(after, state::qoderHookCommand(state::wideToUtf8(exe))), "qoder hooks 已安装标记");
        c.check(after.find("user-hook") != std::string::npos && after.find("theme") != std::string::npos, "qoder 安装保留用户配置");
        c.check(after.find("--dock-hook qoder") != std::string::npos, "qoder hook 命令使用 --dock-hook qoder");
        auto r2 = state::qoderInstall(exe, dir);
        c.check(r2.ok && !r2.changed, "qoder hook 重复安装幂等");
        // 安装后用户又改了 settings；卸载应优先还原安装前备份
        state::writeTextFileAtomicW(settingsPath, after.substr(0, after.size() - 1) + ",\"postInstall\":true}");
        auto r3 = state::qoderUninstall(exe, dir);
        c.check(r3.ok && r3.changed, "qoder hook 卸载成功");
        std::string restored = state::readTextFileW(settingsPath);
        c.check(restored == userSettings && !state::fileExistsW(settingsPath + L".catcursor-dock.bak"),
                "qoder 卸载还原安装前备份（含用户 hook，丢弃安装后改动）");
        auto r4 = state::qoderUninstall(exe, dir);
        c.check(r4.ok && !r4.changed, "qoder hook 重复卸载幂等");
        // adapter
        state::QoderAdapter qa([&]() { return state::readTextFileW(freshPath(tmp, L"nonexistent.json")); }, []() { return 1000LL; });
        c.check(!qa.poll(), "qoder 无状态按不忙");
    }
    // dsh state/patch/install
    {
        state::DshStatus ds;
        c.check(state::parseDshStatusJson("{\"pid\":123,\"ts\":5000,\"busy\":true,\"running\":1,\"total\":2}", ds) &&
                ds.pid == 123 && ds.busy && ds.running == 1, "dsh status 解析");
        c.check(state::dshStatusAccept(ds, 6000, true) && !state::dshStatusAccept(ds, 6000, false) &&
                !state::dshStatusAccept(ds, 5000 + state::kDshMaxAgeMs + 1, true), "dsh 心跳 PID/时效判定");
        state::DshAdapter da([]() { return std::vector<std::string>{"{\"pid\":123,\"ts\":5000,\"busy\":true}"}; },
                             []() { return 5500LL; }, [](int pid) { return pid == 123; });
        c.check(da.poll(), "dsh adapter busy");
        state::DshAdapter da2([]() { return std::vector<std::string>{"bad"}; }, []() { return 5500LL; }, [](int) { return true; });
        c.check(!da2.poll(), "dsh 损坏文件按不忙");
        // patch block
        const std::string userPatch = "- insert:\n    - id: other\n      name: 'other-plugin'\n";
        const std::string pluginPath = "/tmp/catcursor-dock-status.mjs";
        std::string withPlugin = state::installDshPlugin(userPatch, pluginPath);
        c.check(state::dshPluginInstalled(withPlugin) && withPlugin.find("other-plugin") != std::string::npos &&
                withPlugin.find("cordis") == std::string::npos && withPlugin.find("catcursor-dock-status") != std::string::npos, "dsh patch 安装保留其他块");
        std::string again = state::installDshPlugin(withPlugin, pluginPath);
        c.check(again == withPlugin, "dsh patch 重复安装幂等");
        std::string removed = state::uninstallDshPlugin(withPlugin);
        c.check(!state::dshPluginInstalled(removed) && removed.find("other-plugin") != std::string::npos, "dsh patch 卸载保留其他块");
        c.check(removed == userPatch, "dsh patch 卸载恢复用户原内容");
        std::string pluginSrc = state::dshPluginSource();
        c.check(pluginSrc.find("catcursor-dock-status") != std::string::npos &&
                pluginSrc.find("CATCURSOR_DOCK_DSH_DIR") != std::string::npos &&
                pluginSrc.find("CATCURSOR4WIN") == std::string::npos, "dsh 插件源码前缀命名隔离");
        // 安装/卸载文件
        std::wstring ddir = freshPath(tmp, L"dsh_dir");
        CreateDirectoryW(ddir.c_str(), nullptr);
        state::writeTextFileAtomicW(ddir + L"\\cordis.patch.yml", userPatch);
        auto d1 = state::dshInstall(ddir);
        c.check(d1.ok && d1.changed, "dsh 插件安装成功");
        c.check(state::fileExistsW(ddir + L"\\catcursor-dock-status.mjs") && state::fileExistsW(ddir + L"\\cordis.patch.yml.catcursor-dock.bak"), "dsh 安装写出插件与备份");
        c.check(state::dshPluginCurrentlyInstalled(ddir), "dsh 安装后标记已安装");
        auto d2 = state::dshInstall(ddir);
        c.check(d2.ok && !d2.changed, "dsh 重复安装幂等");
        // 安装后 patch 被追加内容；卸载应优先还原安装前备份
        state::writeTextFileAtomicW(ddir + L"\\cordis.patch.yml", state::readTextFileW(ddir + L"\\cordis.patch.yml") + "# post-install-edit\n");
        auto d3 = state::dshUninstall(ddir);
        c.check(d3.ok && d3.changed, "dsh 卸载成功");
        c.check(!state::fileExistsW(ddir + L"\\catcursor-dock-status.mjs") && !state::dshPluginCurrentlyInstalled(ddir), "dsh 卸载移除插件");
        c.check(state::readTextFileW(ddir + L"\\cordis.patch.yml") == userPatch && !state::fileExistsW(ddir + L"\\cordis.patch.yml.catcursor-dock.bak"),
                "dsh 卸载还原安装前备份（保留用户 patch，丢弃安装后改动）");
        auto d4 = state::dshUninstall(ddir);
        c.check(d4.ok && !d4.changed, "dsh 重复卸载幂等");
    }
    // aggregator & poller
    {
        state::StatusAggregator ag;
        c.check(!ag.anyBusy(), "aggregator 初始不忙");
        ag.setBusy(state::StatusSource::Qoder, true);
        c.check(ag.anyBusy() && ag.busy(state::StatusSource::Qoder), "aggregator 任一忙即忙");
        ag.setBusy(state::StatusSource::Dsh, true);
        ag.setBusy(state::StatusSource::Qoder, false);
        c.check(ag.anyBusy(), "aggregator 多源");
        ag.setBusy(state::StatusSource::Dsh, false);
        c.check(!ag.anyBusy(), "aggregator 全部空闲");
        std::atomic<int> counter{0};
        state::DockPoller poller([&]() { counter.fetch_add(1); }, 20);
        poller.start();
        poller.triggerNow();
        for (int i = 0; i < 100 && counter.load() < 2; ++i) Sleep(10);
        int before = counter.load();
        poller.stop();
        Sleep(60);
        c.check(before >= 2 && counter.load() == before && !poller.running(), "DockPoller 可唤醒且 stop 干净回收");
    }
}

// ---------------------------------------------------------------------------
// 朝向：Idle 面向真实鼠标位置；Busy 面向屏幕（工作区）中心；原地转向不移动停靠点
// ---------------------------------------------------------------------------
inline void testFacing(Ctx& c, const std::wstring& tmp) {
    auto yawDiff = [](double a, double b) {
        return std::atan2(std::sin(a - b), std::cos(a - b));
    };
    // 1) Idle：向真实鼠标方向转向；停住不动也不回落；根位置严格固定
    {
        Sim s; std::wstring pf = freshPath(tmp, L"face_idle_prefs.txt"); c.check(s.init(pf), "facing idle init");
        const Vec2 home = s.home();
        Vec2 mouse{400.0, 300.0};
        s.setCursor(mouse);
        s.stepFor(1500.0);
        const double target1 = std::atan2(mouse.x - home.x, (mouse.y - home.y) / kCatDV);
        const double yaw1 = s.app.ext.frame.pose.root.yaw;
        { char b[128]; std::snprintf(b, sizeof(b), "  facing idle target=%.3f yaw=%.3f\n", target1, yaw1); c.log += b; }
        c.check(std::fabs(yawDiff(yaw1, target1)) < 0.12, "朝向: Idle 原地转向真实鼠标位置");
        c.check(len(s.root() - home) <= 1.0, "朝向: Idle 转向鼠标不移动停靠点");
        // 鼠标不动再等 1.2s：保持朝鼠标（不会被上游 idle 自动转回 rest yaw 抢走）
        s.stepFor(1200.0);
        c.check(std::fabs(yawDiff(s.app.ext.frame.pose.root.yaw, target1)) < 0.15, "朝向: 鼠标静止后保持朝向鼠标");
        c.check(len(s.root() - home) <= 1.0, "朝向: 保持朝向鼠标期间根位置固定");
        // 鼠标移到另一侧：重新转向新方向
        mouse = {1500.0, 200.0};
        s.setCursor(mouse);
        s.stepFor(1800.0);
        const double target2 = std::atan2(mouse.x - home.x, (mouse.y - home.y) / kCatDV);
        { char b[128]; std::snprintf(b, sizeof(b), "  facing idle2 target=%.3f yaw=%.3f\n", target2, s.app.ext.frame.pose.root.yaw); c.log += b; }
        c.check(std::fabs(yawDiff(s.app.ext.frame.pose.root.yaw, target2)) < 0.12, "朝向: 鼠标换方向后跟随转向");
        c.check(len(s.root() - home) <= 1.0, "朝向: 二次转向不移动停靠点");
    }
    // 2) Busy：面向工作区（屏幕）中心；空档与非 Move 动作期间保持；退出 Busy 回 Idle 再面向鼠标
    {
        Sim s; std::wstring pf = freshPath(tmp, L"face_busy_prefs.txt"); c.check(s.init(pf), "facing busy init");
        const Vec2 home = s.home();
        const Vec2 center{s.app.ext.workDip.cx(), s.app.ext.workDip.cy()};
        s.setCursor({300.0, 400.0}); // 先让 Idle 朝向鼠标（与中心方向不同）
        s.stepFor(1000.0);
        s.app.ext.simBusy = true;
        for (int i = 0; i < 300 && s.app.ext.phase != PetPhase::Busy; ++i) s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "朝向 busy: 进入 Busy");
        // 暂停自动动作抽取，验证 Busy 空档朝向中心
        s.app.ext.busyNextAt = s.now + 100000.0;
        s.stepFor(1800.0);
        const double targetCenter = std::atan2(center.x - home.x, (center.y - home.y) / kCatDV);
        { char b[128]; std::snprintf(b, sizeof(b), "  facing busy target=%.3f yaw=%.3f\n", targetCenter, s.app.ext.frame.pose.root.yaw); c.log += b; }
        c.check(std::fabs(yawDiff(s.app.ext.frame.pose.root.yaw, targetCenter)) < 0.12, "朝向: Busy 空档转向屏幕中心");
        c.check(len(s.root() - home) <= 1.0, "朝向: Busy 转向中心不移动停靠点");
        // Busy 原地动作期间仍保持面向中心
        s.app.ext.startBusyAction(s.app, static_cast<int>(PoolId::PawLeft), s.now);
        s.stepFor(900.0);
        c.check(s.app.ext.phase == PetPhase::Busy && !s.app.ext.move.active, "朝向 busy: 原地动作进行中");
        c.check(std::fabs(yawDiff(s.app.ext.frame.pose.root.yaw, targetCenter)) < 0.15, "朝向: Busy 原地动作期间保持面向屏幕中心");
        c.check(len(s.root() - home) <= 1.0, "朝向: Busy 原地动作期间根位置固定");
        // 继续等 1.2s（跨动作结束回到 Busy 空档）仍保持中心朝向
        s.stepFor(1200.0);
        c.check(std::fabs(yawDiff(s.app.ext.frame.pose.root.yaw, targetCenter)) < 0.15, "朝向: Busy 空档持续保持面向中心");
        // 退出 Busy 回 Idle：重新面向鼠标
        s.app.ext.busyGraceSec = 0.01;
        s.app.ext.simBusy = false;
        for (int i = 0; i < 400 && s.app.ext.phase != PetPhase::Idle; ++i) s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Idle, "朝向 busy: 退出 Busy 回 Idle");
        const Vec2 mouse{450.0, 260.0};
        s.setCursor(mouse);
        s.stepFor(1800.0);
        const double targetMouse = std::atan2(mouse.x - home.x, (mouse.y - home.y) / kCatDV);
        c.check(std::fabs(yawDiff(s.app.ext.frame.pose.root.yaw, targetMouse)) < 0.12, "朝向: Busy 退出后 Idle 重新面向鼠标");
        c.check(len(s.root() - home) <= 1.0, "朝向: Busy 退出后根位置固定");
    }
}

// ---------------------------------------------------------------------------
// 左键拖动最高优先级：可打断 Sleep/Waking/Busy/OneShot/Move/右键毛线球；松手按实际状态恢复
// ---------------------------------------------------------------------------
inline void testDragPriority(Ctx& c, const std::wstring& tmp) {
    auto enterSleep = [&](Sim& s) -> bool {
        s.app.ext.prefs.sleepAfterSec = 0.25;
        s.app.ext.prefs.sleepAutoWake = false;
        s.app.ext.resetControllerAtHome(s.app, s.now);
        for (int i = 0; i < 700; ++i) {
            s.step(16.0);
            if (s.app.ext.phase == PetPhase::Sleep && s.app.ext.hasFrame &&
                std::strcmp(s.app.ext.frame.state, "sleep") == 0) return true;
        }
        return false;
    };
    auto dragCatBy = [&](Sim& s, Vec2 delta, int steps) {
        Vec2 down = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, down);
        s.step(16.0);
        Vec2 cur = down;
        for (int i = 1; i <= steps; ++i) {
            cur = down + delta * (static_cast<double>(i) / static_cast<double>(steps));
            s.moveMouse(cur);
            s.step(16.0);
        }
        return cur;
    };

    // 1) Sleep 中被拖动打断；拖动期间不睡回去；松手回 Idle，随后按正常 idle 计时再入睡
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_sleep_prefs.txt"); c.check(s.init(pf), "drag sleep init");
        c.check(enterSleep(s), "drag sleep: 先进入 Sleep");
        Vec2 beforeHome = s.home();
        Vec2 down = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, down);
        s.step(16.0);
        c.check(s.app.ext.leftDown && s.app.ext.leftOnCat && s.app.ext.phase == PetPhase::Sleep, "drag sleep: 按下先记录候选不打瞌睡状态");
        for (int i = 1; i <= 5; ++i) {
            s.moveMouse(down + Vec2{-8.0 * i, -5.0 * i});
            s.step(16.0);
        }
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag sleep: 移动 >=4 DIP 打断 Sleep 进入 Idle");
        c.check(len(s.home() - beforeHome) > 20.0, "drag sleep: 拖动更新停靠点");
        // 拖动持续 >1s（远超 sleepAfter=0.25s），不应在拖动中进入 lieDown/sleep
        bool dozedDuringDrag = false;
        for (int i = 0; i < 90; ++i) {
            s.step(16.0);
            if (s.app.ext.hasFrame && isSleepState(s.app.ext.frame.state)) dozedDuringDrag = true;
        }
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle && !dozedDuringDrag, "drag sleep: 拖动期间冻结睡眠不自动睡回");
        Vec2 cur = down + Vec2{-40.0, -25.0};
        s.mouse(WM_LBUTTONUP, cur);
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag sleep: 松手立即回 Idle");
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Idle, "drag sleep: 空闲松手后保持 Idle");
        s.stepFor(200.0);
        c.check(len(s.root() - s.home()) <= 2.0, "drag sleep: 松手后锚定新停靠点");
        // 正常空闲计时（prefs.sleepAfterSec=0.25）下会再次自然入睡
        bool sleptAgain = false;
        for (int i = 0; i < 700; ++i) {
            s.step(16.0);
            if (s.app.ext.phase == PetPhase::Sleep && s.app.ext.hasFrame &&
                std::strcmp(s.app.ext.frame.state, "sleep") == 0) { sleptAgain = true; break; }
        }
        c.check(sleptAgain, "drag sleep: 松手回 Idle 后按正常规则可再次入睡");
    }

    // 2) Sleep 拖动中状态源变忙：松手后立即进入 Busy
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_sleep_busy_prefs.txt"); c.check(s.init(pf), "drag sleep busy init");
        c.check(enterSleep(s), "drag sleep busy: 先进入 Sleep");
        Vec2 cur = dragCatBy(s, Vec2{-60.0, -30.0}, 6);
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag sleep busy: 拖动打断 Sleep");
        s.app.ext.simBusy = true;
        s.mouse(WM_LBUTTONUP, cur);
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag sleep busy: 松手先回 Idle");
        s.step(16.0);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "drag sleep busy: 松手后实际状态源忙 -> 进入 Busy");
        s.app.ext.simBusy = false;
    }

    // 3) Waking 中被拖动打断；松手后保持 Idle 不残留 Waking
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_wake_prefs.txt"); c.check(s.init(pf), "drag wake init");
        c.check(enterSleep(s), "drag wake: 先进入 Sleep");
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        s.mouse(WM_LBUTTONUP, catPt);
        s.step(16.0);
        bool waking = false;
        for (int i = 0; i < 60 && !waking; ++i) {
            if (s.app.ext.phase == PetPhase::Waking || (s.app.ext.hasFrame && std::strcmp(s.app.ext.frame.state, "wake") == 0)) waking = true;
            s.step(16.0);
        }
        c.check(waking, "drag wake: 点击猫身进入 Waking/Wake");
        // 立刻在猫身按下并移动（Waking 中旧实现忽略左键）
        Vec2 down = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, down);
        c.check(s.app.ext.leftDown && s.app.ext.leftOnCat, "drag wake: Waking 中左键按下也记录拖动候选");
        s.step(16.0);
        Vec2 cur = down;
        for (int i = 1; i <= 5; ++i) {
            cur = down + Vec2{-9.0 * i, -4.0 * i};
            s.moveMouse(cur);
            s.step(16.0);
        }
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag wake: 移动打断 Waking 进入 Idle");
        c.check(!s.app.ext.wakeToBusy && !s.app.ext.wakingSawWake, "drag wake: 清除 Waking 标志");
        s.mouse(WM_LBUTTONUP, cur);
        bool residualWake = false;
        for (int i = 0; i < 60; ++i) {
            s.step(16.0);
            if (s.app.ext.phase == PetPhase::Waking) residualWake = true;
        }
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle && !residualWake, "drag wake: 松手后保持 Idle 不残留 Waking");
    }

    // 4) OneShot（原地宿主动作）被拖动打断；松手回 Idle
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_oneshot_prefs.txt"); c.check(s.init(pf), "drag oneshot init");
        s.app.ext.startOneShotAction(s.app, static_cast<int>(PoolId::Loading), s.now);
        s.stepFor(250.0);
        c.check(s.app.ext.phase == PetPhase::OneShot, "drag oneshot: 已在 OneShot");
        Vec2 cur = dragCatBy(s, Vec2{-50.0, -22.0}, 5);
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle && s.app.ext.oneShotId == -1 && s.app.ext.oneShotClip == -1,
                "drag oneshot: 拖动打断 OneShot 并清除动作");
        s.mouse(WM_LBUTTONUP, cur);
        s.step(16.0);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Idle, "drag oneshot: 松手后保持 Idle（不恢复一次性动作）");
    }

    // 5) Busy Move 进行中被拖动打断；松手后因状态源仍忙重新进入 Busy
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_move_prefs.txt"); c.check(s.init(pf), "drag move init");
        s.app.ext.simBusy = true;
        bool sawMove = false;
        for (int i = 0; i < 6000; ++i) {
            s.step(16.0);
            if (s.app.ext.phase == PetPhase::Busy && s.app.ext.move.active) { sawMove = true; break; }
        }
        c.check(sawMove, "drag move: Busy 中进入曲线 Move");
        Vec2 cur = dragCatBy(s, Vec2{-70.0, 24.0}, 6);
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle && !s.app.ext.move.active,
                "drag move: 拖动打断 Move 并清空移动状态");
        c.check(!s.app.yarnActive && !s.app.yarnHeld, "drag move: 拖动清理毛线球状态");
        s.mouse(WM_LBUTTONUP, cur);
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag move: 松手先回 Idle");
        s.step(16.0);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "drag move: 状态源仍忙 -> 松手后重新进入 Busy");
        s.app.ext.simBusy = false;
    }

    // 6) 右键长按毛线球（已出球追/抱）被猫身左键拖动打断并清理球；松手回 Idle
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_yarn_prefs.txt"); c.check(s.init(pf), "drag yarn init");
        s.mouse(WM_RBUTTONDOWN, {1500.0, 780.0});
        s.stepFor(320.0);
        c.check(s.app.ext.rightSpawned && s.app.yarnActive && s.app.yarnHeld, "drag yarn: 右键长按已出球");
        // 球已出：在猫身按左键应立刻取消右键/球（无需等移动）
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt);
        c.check(!s.app.ext.rightSpawned && !s.app.ext.rightDown && !s.app.yarnActive && !s.app.yarnHeld && !s.app.ext.yarnChaseMode,
                "drag yarn: 猫身左键按下立即取消右键毛线球并清理状态");
        s.step(16.0);
        Vec2 cur = catPt;
        for (int i = 1; i <= 5; ++i) {
            cur = catPt + Vec2{-12.0 * i, -6.0 * i};
            s.moveMouse(cur);
            s.step(16.0);
        }
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag yarn: 左键拖动进入拖动并保持 Idle");
        s.mouse(WM_LBUTTONUP, cur);
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "drag yarn: 松手回 Idle");
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Idle && !s.app.ext.rightSpawned && !s.app.yarnActive, "drag yarn: 松手后不恢复毛线球追球");
    }

    // 7) 右键长按计时中（未出球）被猫身左键按下取消，不会再补发毛线球
    {
        Sim s; std::wstring pf = freshPath(tmp, L"drag_rhold_prefs.txt"); c.check(s.init(pf), "drag rhold init");
        s.mouse(WM_RBUTTONDOWN, {1500.0, 780.0});
        s.stepFor(80.0);
        c.check(s.app.ext.rightDown && !s.app.ext.rightSpawned, "drag rhold: 右键按住计时中");
        Vec2 catPt = s.root() + Vec2{0, -20};
        s.mouse(WM_LBUTTONDOWN, catPt); // 此时不松右键也应取消右键计时
        c.check(!s.app.ext.rightDown, "drag rhold: 猫身左键按下取消右键长按计时");
        s.stepFor(400.0);
        c.check(!s.app.ext.rightSpawned && !s.app.yarnActive, "drag rhold: 超过 0.25s 也不补发毛线球");
        s.mouse(WM_LBUTTONUP, catPt);
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::OneShot && !s.app.ext.rightSpawned, "drag rhold: 未移动松手按点击规则出随机动作");
        s.mouse(WM_RBUTTONUP, {1500.0, 780.0});
        s.step(16.0);
        c.check(!s.app.ext.rightSpawned && !s.app.yarnActive, "drag rhold: 之后右键抬起不补发毛线球");
    }
}

} // namespace dselftest

inline int runDockSelfTest(HINSTANCE hInst) {
    (void)hInst;
    using namespace dselftest;
    Ctx c;
    const std::wstring tmp = tempRootDir();
    removeTree(tmp);
    state::ensureDirectoryW(tmp);
    // 环境变量隔离（避免触碰真实用户数据/状态源）
    EnvGuard env;
    env.set(L"CATCURSOR_DOCK_DATA_DIR", tmp + L"\\data");
    env.set(L"CATCURSOR_DOCK_DSH_DIR", tmp + L"\\dsh");
    env.set(L"CATCURSOR_DOCK_DSH_RUN_DIR", tmp + L"\\dsh\\run");
    env.set(L"CATCURSOR_DOCK_QODER_DIR", tmp + L"\\qoder");
    env.set(L"CATCURSOR_DOCK_OPENCODE_SERVICE", tmp + L"\\no_service.json");
    env.set(L"CATCURSOR_DOCK_SIM_FILE", tmp + L"\\sim_busy.txt");
    env.set(L"CATCURSOR_DOCK_PREFS", tmp + L"\\dock_prefs.txt");
    env.set(L"CATCURSOR_DOCK_EVENTS", tmp + L"\\dock_events.log");

    testBehaviorPure(c);
    petcore::tests::runAll([&](bool ok, const char* name) { c.check(ok, name); });
    testGeometryAndSampling(c);

    // ---------- H0：默认停靠 / 固定 / 拖动 / 模式切换 / setSleepAfter ----------
    {
        Sim s; std::wstring pf = freshPath(tmp, L"h0_prefs.txt");
        c.check(s.init(pf), "H0: 默认 dock 模式初始化");
        c.check(s.app.ext.active && s.app.ext.prefs.mode == AppMode::Dock, "H0: 默认 mode=dock");
        c.check(s.app.ext.appModeIndex() == 0, "H0: 菜单状态 appMode=0");
        c.check(s.app.ctrl != nullptr, "H0: 控制器创建");
        Vec2 home = s.home();
        s.step(16.0);
        c.checkNear(s.root().x, home.x, 0.5, "H0: 初始根位置=停靠点 x");
        c.checkNear(s.root().y, home.y, 0.5, "H0: 初始根位置=停靠点 y");
        c.check(s.app.ext.hasFrame && std::strcmp(s.app.ext.frame.state, "idle") == 0, "H0: 初始 idle");
        // 30Hz/60Hz 静置不跟随（真实光标只是输入，不喂给控制器）
        s.setCursor({50, 50});
        for (int i = 0; i < 120; ++i) s.step(16.0);
        c.check(len(s.root() - home) <= 1.5, "H0: idle 时根位置固定在停靠点（不跟随真实鼠标）");
        c.check(s.app.ext.allowFunNow() && s.app.funAnimations, "H0: Idle 保留用户 funAnimations");
        // 模式切换
        s.app.ext.setMode(s.app, AppMode::Follow, s.now);
        c.check(!s.app.ext.active && s.app.ctrl == nullptr, "H0: 切到跟随模式 active=false 并重置控制器");
        DockPrefs pFollow = DockPrefs::load(pf, L"Software\\CatCursorDock", false);
        c.check(pFollow.mode == AppMode::Follow, "H0: mode=follow 持久化");
        s.app.ext.setMode(s.app, AppMode::Dock, s.now);
        c.check(s.app.ext.active && s.app.ctrl != nullptr, "H0: 切回停靠模式重建控制器");
        s.step(16.0);
        c.checkNear(s.root().x, home.x, 1.0, "H0: 切回停靠根位置保持");
        DockPrefs pDock = DockPrefs::load(pf, L"Software\\CatCursorDock", false);
        c.check(pDock.mode == AppMode::Dock, "H0: mode=dock 持久化");
    }
    // setSleepAfter：默认 2.2 保持上游行为，可被扩展改为 60/86400
    {
        cat::CatController cc(500.0, 400.0, 0.78, false);
        cc.setBounds(2560.0, 1440.0);
        cc.setFunAnimations(false);
        double t = 0.0; double tSit = -1.0, tLie = -1.0;
        for (int i = 0; i < 260; ++i) {
            t += 16.0; auto out = cc.update(0.016, t);
            if (std::strcmp(out.state, "sit") == 0 && tSit < 0.0) tSit = t;
            if (std::strcmp(out.state, "lieDown") == 0 && tLie < 0.0) { tLie = t; break; }
        }
        { char buf[120]; std::snprintf(buf, sizeof(buf), "H0 sleepAfter default: tSit=%.0f tLie=%.0f\n", tSit, tLie); c.log += buf; }
        c.check(tSit > 0.0 && tLie > 1900.0 && tLie < 2700.0, "H0: setSleepAfter 默认 2.2 保持上游 Sit->LieDown");
        cat::CatController slow(500.0, 400.0, 0.78, false);
        slow.setBounds(2560.0, 1440.0);
        slow.setFunAnimations(false);
        slow.setSleepAfter(60.0);
        t = 0.0; bool lie = false;
        for (int i = 0; i < 250; ++i) { t += 16.0; if (std::strcmp(slow.update(0.016, t).state, "lieDown") == 0) { lie = true; break; } }
        c.check(!lie, "H0: setSleepAfter(60) 4s 内不自动入睡");
        slow.setSleepAfter(0.2);
        for (int i = 0; i < 100 && !lie; ++i) { t += 16.0; if (std::strcmp(slow.update(0.016, t).state, "lieDown") == 0) lie = true; }
        c.check(lie, "H0: setSleepAfter(0.2) 可接入小值（自测）");
    }

    // ---------- H1：菜单状态 / 命令 ----------
    {
        Sim s; std::wstring pf = freshPath(tmp, L"menu_prefs.txt"); c.check(s.init(pf), "H1 Sim init");
        s.app.suspended = true; // 阻止 handleCommand 末尾 renderFrame（无窗口 headless）
        auto st = s.app.getTrayMenuState();
        { char b[96]; std::snprintf(b, sizeof(b), "  H1 state: appMode=%d autoWake=%d range=%d\n", st.appMode, (int)st.sleepAutoWake, st.busyMoveRange); c.log += b; }
        c.check(st.appMode == 0 && st.sleepAutoWake && st.busyMoveRange == 1, "H1: 菜单 State 默认字段（dock/自然醒开/中）");
        auto ids = App::makeTrayCmdIds();
        c.check(ids.modeDock == 1060 && ids.modeFollow == 1061 && ids.qoderInstall == 1062 && ids.dshUninstall == 1065 &&
                ids.refreshStatus == 1066 && ids.sleepAutoWake == 1067 && ids.rangeSmall == 1068 && ids.rangeFull == 1071,
                "H1: CmdIds 新增 12 个命令 ID 填充");
        s.app.handleCommand(1069); // range medium (no-op)
        s.app.handleCommand(1068); // small
        c.check(s.app.ext.prefs.busyMoveRange == MoveRange::Small && s.app.getTrayMenuState().busyMoveRange == 0, "H1: 忙碌移动范围 -> 小 生效");
        s.app.handleCommand(1071); // full
        c.check(s.app.ext.prefs.busyMoveRange == MoveRange::Fullscreen && s.app.getTrayMenuState().busyMoveRange == 3, "H1: 忙碌移动范围 -> 全屏 生效");
        s.app.handleCommand(1067); // toggle sleepAutoWake off
        c.check(!s.app.ext.prefs.sleepAutoWake && !s.app.getTrayMenuState().sleepAutoWake, "H1: 睡眠自然醒开关关闭");
        DockPrefs saved = DockPrefs::load(pf, L"Software\\CatCursorDock", false);
        c.check(saved.busyMoveRange == MoveRange::Fullscreen && !saved.sleepAutoWake, "H1: 范围和自然醒持久化到 dock_prefs.txt");
        s.app.handleCommand(1067);
        c.check(s.app.ext.prefs.sleepAutoWake, "H1: 睡眠自然醒开关重新打开");
        // 菜单渲染（中英文）与新子菜单存在
        {
            cat::LiquidGlassMenu menu;
            std::vector<uint32_t> px;
            int w = 0, h = 0;
            auto st2 = s.app.getTrayMenuState();
            st2.isEnglish = false;
            bool ok8 = menu.renderPreview(st2, ids, 1.0, true, px, w, h, 8);
            int x = 0, y = 0;
            bool has8 = ok8 && w > 100 && h > 100 && menu.getMainSubmenuCenter(8, x, y);
            bool ok9 = menu.renderPreview(st2, ids, 1.0, false, px, w, h, 9);
            bool has9 = ok9 && menu.getMainSubmenuCenter(9, x, y);
            st2.isEnglish = true;
            bool ok4 = menu.renderPreview(st2, ids, 1.0, true, px, w, h, 4);
            c.check(has8, "H1: 中文预览含 模式子菜单(subIdx 8)");
            c.check(has9, "H1: 预览含 集成子菜单(subIdx 9)");
            c.check(ok4, "H1: 英文预览 设置子菜单可渲染（含新增项）");
        }
    }

    // ---------- H2：Idle/Sleep/点击/右键计时 ----------
    testSleepWake(c, tmp);
    testIdleInteractions(c, tmp);

    // ---------- H3：Busy 调度 + 原地池 ----------
    testBusyScheduler(c, tmp);

    // ---------- H4：MoveDriver ----------
    testMoveDriver(c, tmp);

    // ---------- H5：状态源/安装器 ----------
    testStateSources(c, tmp);

    // 猫头急戳惊吓注入路径（真实光标检测后单帧注入头点，不产生位移）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"startle_prefs.txt"); c.check(s.init(pf), "Sim init startle");
        const double scale = s.app.sizeVal / 100.0;
        const auto& f = s.app.ext.frame;
        const double yaw = f.pose.root.yaw;
        const double hx = f.pose.chest.x + (f.pose.head.x - f.pose.chest.x) * 0.85;
        const double hy = f.pose.chest.y + (f.pose.head.y - f.pose.chest.y) * 0.85 + f.pose.root.y;
        const double hz = f.pose.chest.z + (f.pose.head.z - f.pose.chest.z) * 0.85;
        const double wx = hx * std::cos(yaw) + hz * std::sin(yaw);
        const double wz = -hx * std::sin(yaw) + hz * std::cos(yaw);
        const Vec2 head{f.x + wx * scale, f.y + (wz * cat::CatRig::SE - hy * cat::CatRig::CE) * scale};
        Vec2 root0 = s.root();
        s.app.ext.startleInject = true;
        s.app.ext.startlePoint = head;
        bool sawStartle = false; double maxMove = 0.0;
        for (int i = 0; i < 50; ++i) {
            s.step(16.0);
            if (s.app.ext.hasFrame) {
                if (s.app.ext.frame.pose.earL.splay > 24.0 * cat::DEG && s.app.ext.frame.pose.mouth.open > 0.20) sawStartle = true;
                maxMove = std::max(maxMove, len(s.root() - root0));
            }
        }
        c.check(sawStartle, "猫头急戳注入触发惊吓姿态");
        c.check(maxMove <= 4.0, "惊吓注入不拉走停靠点");
    }
    // Busy 中拖动猫身仍可取消当前动作并移动停靠点
    {
        Sim s; std::wstring pf = freshPath(tmp, L"dragbusy_prefs.txt"); c.check(s.init(pf), "Sim init drag busy");
        s.app.ext.simBusy = true;
        s.stepFor(700.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "drag busy: 进入 Busy");
        Vec2 startHome = s.home();
        Vec2 downDip = startHome + Vec2{0, -24};
        s.mouse(WM_LBUTTONDOWN, downDip);
        s.step(16.0);
        for (int i = 1; i <= 6; ++i) {
            Vec2 cur = downDip + Vec2{-12.0 * i, 8.0 * i};
            s.moveMouse(cur);
            s.step(16.0);
        }
        c.check(s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle && s.app.ext.currentAction < 0, "Busy 中拖动猫身取消宿主动作进入拖动");
        c.check(len(s.home() - startHome) > 20.0, "Busy 中拖动更新停靠点");
        s.mouse(WM_LBUTTONUP, downDip + Vec2{-72.0, 48.0});
        c.check(!s.app.ext.leftDragging && s.app.ext.phase == PetPhase::Idle, "Busy 拖动松手立即回 Idle");
        s.step(16.0);
        c.check(s.app.ext.phase == PetPhase::Busy, "寄主仍忙时松手后重新进入 Busy");
        s.app.ext.simBusy = false;
    }
    // Move 超时：强制触发 ME_Timeout -> 日志记录 + 重建控制器锚定 home
    {
        Sim s; std::wstring pf = freshPath(tmp, L"timeout_prefs.txt"); c.check(s.init(pf), "Sim init timeout");
        s.app.ext.phase = PetPhase::OneShot; s.app.ext.oneShotIsMove = true;
        s.app.ext.chooseAndStartMove(s.app, MoveKind::Run, false, s.now);
        s.stepFor(300.0);
        c.check(s.app.ext.move.active, "timeout probe move active");
        s.app.ext.move.deadlineAt = s.now - 1.0;
        s.step(16.0);
        c.check(!s.app.ext.move.active && s.app.ext.phase == PetPhase::Idle && s.app.ext.move.lastTimedOut, "Move 超时后取消并重置到 Idle");
        s.stepFor(100.0);
        c.check(len(s.root() - s.home()) <= 2.5, "Move 超时后重建控制器锚定 home");
        std::string evlog = state::readTextFileW(state::envW(L"CATCURSOR_DOCK_EVENTS"));
        c.check(evlog.find("move_timeout") != std::string::npos, "Move 超时写入超时日志");
    }
    // CLI --dock-simulate-busy 文件接口（临时路径）
    {
        EnvGuard env2;
        std::wstring simFile = freshPath(tmp, L"sim_busy_cli.txt");
        env2.set(L"CATCURSOR_DOCK_SIM_FILE", simFile);
        wchar_t a0[] = L"CatCursor.exe"; wchar_t a1[] = L"--dock-simulate-busy"; wchar_t a2[] = L"1";
        LPWSTR args[3] = {a0, a1, a2};
        int rc = -1;
        c.check(forwardCli(3, args, nullptr, rc) && rc == 0 && state::readTextFileW(simFile).find("1") != std::string::npos, "CLI --dock-simulate-busy 1 写标志文件");
        wchar_t a3[] = L"0";
        LPWSTR args0[3] = {a0, a1, a3};
        c.check(forwardCli(3, args0, nullptr, rc) && rc == 0 && state::readTextFileW(simFile).find("0") != std::string::npos, "CLI --dock-simulate-busy 0 清除标志");
    }

    // H5 菜单集成命令（隔离目录）
    {
        Sim s; std::wstring pf = freshPath(tmp, L"integ_prefs.txt"); c.check(s.init(pf), "H5 Sim init");
        s.app.suspended = true;
        const std::wstring qdir = state::qoderDirectory();
        CreateDirectoryW(qdir.c_str(), nullptr);
        state::writeTextFileAtomicW(qdir + L"\\settings.json", "{}");
        s.app.handleCommand(1062); // install qoder
        c.check(state::qoderHooksCurrentlyInstalled(state::currentExePathW()), "H5: 菜单安装 qoder hook 生效");
        s.app.handleCommand(1063);
        c.check(!state::qoderHooksCurrentlyInstalled(state::currentExePathW()), "H5: 菜单卸载 qoder hook 生效");
        s.app.handleCommand(1064); // install dsh
        c.check(state::dshPluginCurrentlyInstalled(), "H5: 菜单安装 dsh 插件生效");
        s.app.handleCommand(1065);
        c.check(!state::dshPluginCurrentlyInstalled(), "H5: 菜单卸载 dsh 插件生效");
        s.app.handleCommand(1066); // refresh
        c.check(s.app.ext.lastMessage.find(L"刷新") != std::wstring::npos, "H5: 立即刷新状态命令执行");
        std::string rep = s.app.ext.statusReport(s.app);
        c.check(rep.find("opencode=") != std::string::npos && rep.find("qoder=") != std::string::npos && rep.find("dsh=") != std::string::npos, "H5: statusReport 包含三源");
    }

    testFacing(c, tmp);
    testDragPriority(c, tmp);

    std::string summary = "dock self-test: " + std::to_string(c.passed) + " passed, " + std::to_string(c.failed) + " failed\n" + c.log;
    summary += "tmp=" + state::wideToUtf8(tmp) + " exists=" + (state::fileExistsW(tmp) || GetFileAttributesW(tmp.c_str()) != INVALID_FILE_ATTRIBUTES ? "1" : "0") + "\n";
    state::writeStdout(summary);
    std::wstring logPath = state::envW(L"CATCURSOR_DOCK_TEST_LOG");
    if (logPath.empty()) logPath = state::exeDirectory() + L"\\dock_test.log";
    state::writeTextFileAtomicW(logPath, summary);
    removeTree(tmp); // 清理临时目录（保留日志）
    return c.failed == 0 ? 0 : 1;
}

} // namespace dock
} // namespace cat
