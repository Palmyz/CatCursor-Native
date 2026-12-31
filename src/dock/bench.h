#pragma once

// CatCursor-Native · --dock-bench [秒]
// 停靠模式帧耗时/内存/CPU 统计（输出到 dock_bench.log，可用 CATCURSOR_DOCK_BENCH 覆盖路径）。

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace cat {
namespace dock {

inline int runDockBench(HINSTANCE hInst, int seconds) {
    seconds = std::max(1, seconds);
    App app;
    app.hInst = hInst;
    app.selfTest = true;
    app.funAnimations = true;
    app.sizeVal = 78;
    app.followSpeed = 100;
    app.fadeOnTextSelect = false;

    WNDCLASSW sc{};
    sc.lpfnWndProc = DefWindowProcW;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorDockBenchWnd";
    RegisterClassW(&sc);
    app.spriteClassName = sc.lpszClassName;
    if (!app.catWin.create(hInst, sc.lpszClassName) || !app.yarnWin.create(hInst, sc.lpszClassName)) return 1;

    POINT center{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.updateMonitorFor(center);
    double now = nowMs();
    app.ext.headless = true;
    app.ext.persistRegistry = false;
    app.ext.prefs.disablePollers = true;
    app.ext.prefsFile = state::exeDirectory() + L"\\build\\dock_bench_prefs.txt";
    app.ext.load(app, &app.ext.prefsFile);
    app.ext.prefs.disablePollers = true;
    app.ext.ensureReady(app, now);
    if (!app.ctrl) return 2;
    app.ext.simBusy = true; // 全程 Busy 调度（最重路径：动作/移动/渲染）
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    // Process CPU baseline
    FILETIME ct{}, et{}, kt0{}, ut0{}, kt1{}, ut1{};
    GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt0, &ut0);

    const double tStart = nowMs();
    const double wallEnd = tStart + seconds * 1000.0;
    std::vector<double> times;
    times.reserve(static_cast<size_t>(seconds) * 90);
    int frames = 0;
    double maxRootStep = 0.0;
    double simT = now;
    Vec2 prevRoot{};
    bool havePrevRoot = false;
    int busyActions = 0, lastAction = -1;
    while (nowMs() < wallEnd) {
        simT += 16.0;
        const double t0 = nowMs();
        app.renderFrame(simT);
        const double elapsed = nowMs() - t0;
        times.push_back(elapsed);
        ++frames;
        if (app.ext.hasFrame) {
            Vec2 r{app.ext.frame.x, app.ext.frame.y};
            if (havePrevRoot) maxRootStep = std::max(maxRootStep, len(r - prevRoot));
            prevRoot = r;
            havePrevRoot = true;
        }
        if (app.ext.currentAction >= 0 && app.ext.currentAction != lastAction) { lastAction = app.ext.currentAction; ++busyActions; }
        Sleep(1);
        now = nowMs();
    }
    (void)now;
    const double wallMs = nowMs() - tStart;
    GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt1, &ut1);
    auto ftMs = [](const FILETIME& a, const FILETIME& b) {
        ULARGE_INTEGER ua{}, ub{}; ua.LowPart = a.dwLowDateTime; ua.HighPart = a.dwHighDateTime;
        ub.LowPart = b.dwLowDateTime; ub.HighPart = b.dwHighDateTime;
        return static_cast<double>(ub.QuadPart - ua.QuadPart) / 10000.0;
    };
    const double cpuMs = ftMs(kt0, kt1) + ftMs(ut0, ut1);
    std::sort(times.begin(), times.end());
    double sum = 0.0;
    for (double v : times) sum += v;
    auto avg = [&](double def) { return times.empty() ? def : sum / static_cast<double>(times.size()); };
    auto pct = [&](double p, double def) {
        if (times.empty()) return def;
        size_t i = std::min(times.size() - 1, static_cast<size_t>(times.size() * p));
        return times[i];
    };
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    std::string out;
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "dock_bench mode=busy frames=%d wall_s=%.2f avg_ms=%.3f p50_ms=%.3f p95_ms=%.3f max_ms=%.3f cpu_ms=%.1f cpu_pct=%.1f private_kb=%llu working_set_kb=%llu peak_ws_kb=%llu busy_actions=%d max_root_step=%.2f\n",
                  frames, wallMs / 1000.0, avg(0.0), pct(0.5, 0.0), pct(0.95, 0.0), times.empty() ? 0.0 : times.back(),
                  cpuMs, wallMs > 0.0 ? 100.0 * cpuMs / wallMs : 0.0,
                  static_cast<unsigned long long>(pmc.PrivateUsage / 1024),
                  static_cast<unsigned long long>(pmc.WorkingSetSize / 1024),
                  static_cast<unsigned long long>(pmc.PeakWorkingSetSize / 1024), busyActions, maxRootStep);
    out = buf;
    state::writeStdout(out);
    std::wstring logPath = state::benchLogPath();
    state::writeTextFileAtomicW(logPath, out);
    return 0;
}

} // namespace dock
} // namespace cat
