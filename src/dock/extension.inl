// CatCursor-Native · DockExtension implementation (included by main.cpp AFTER struct App is defined).

DWORD WINAPI guardWatcherProc(LPVOID param); // defined later in main.cpp (global internal-linkage section)

namespace cat {
namespace dock {

namespace {
// 鼠标按钮轮询兜底：WH_MOUSE_LL 收不到事件（被 UIPI 屏蔽等）时，用 GetAsyncKeyState 边沿合成逻辑鼠标事件
// （思路同 HarnessPetLive pollInputFallback）。
inline bool pollMouseDownLogical(int logicalButton) {
    int vk = VK_MBUTTON;
    if (logicalButton == 0) vk = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    else if (logicalButton == 1) vk = GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
inline bool readSimBusyFlagFile() {
    std::string t;
    if (!state::readTextFileW(state::simulateBusyFilePath(), t)) return false;
    t = trimAscii(t);
    return (t == "1" || t == "true" || t == "busy");
}
inline void appendDockTimeoutLog(double nowMs) {
    const std::string line = "move_timeout reanchor_home at_ms=" + std::to_string(static_cast<long long>(nowMs)) + "\n";
    OutputDebugStringA("CatCursor dock: move timeout -> reanchor home\n");
    std::wstring path = state::envW(L"CATCURSOR_DOCK_EVENTS");
    if (path.empty()) path = state::exeDirectory() + L"\\dock_events.log";
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &wrote, nullptr);
        CloseHandle(h);
    }
}
inline double wrapPi(double a) {
    while (a > 3.14159265358979323846) a -= 6.28318530717958647692;
    while (a < -3.14159265358979323846) a += 6.28318530717958647692;
    return a;
}
inline bool isRestState(const char* s) { return s && (std::strcmp(s, "idle") == 0 || std::strcmp(s, "sit") == 0); }
inline bool isSleepState(const char* s) { return s && (std::strcmp(s, "lieDown") == 0 || std::strcmp(s, "sleep") == 0); }
inline bool isWakeState(const char* s) { return s && std::strcmp(s, "wake") == 0; }
inline std::wstring dockPrefsPathW() {
    std::wstring env = state::envW(L"CATCURSOR_DOCK_PREFS");
    if (!env.empty()) return env;
    return getExeDir() + L"\\dock_prefs.txt";
}
inline constexpr wchar_t kDockRegKey[] = L"Software\\CatCursorDock";
} // namespace

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
inline void DockExtension::load(App& app, const std::wstring* prefsPathOverride) {
    prefsFile = prefsPathOverride ? *prefsPathOverride : dockPrefsPathW();
    const bool useReg = !headless && persistRegistry;
    prefs = DockPrefs::load(prefsFile, kDockRegKey, useReg);
    srcOpencode.store(prefs.opencodeEnabled, std::memory_order_relaxed);
    srcQoder.store(prefs.qoderEnabled, std::memory_order_relaxed);
    srcDsh.store(prefs.dshEnabled, std::memory_order_relaxed);
    active = (prefs.mode == AppMode::Dock);
    homeNorm = {prefs.hasDock ? prefs.dockX : 1.0, prefs.hasDock ? prefs.dockY : 1.0};
    homeSet = false;
    userFun = app.funAnimations;
    loaded = true;
    hasCachedMetrics = false;
    bag.reset();
    lastMessage.clear();
}

inline void DockExtension::savePrefs(App& app) {
    (void)app;
    prefs.mode = active ? AppMode::Dock : AppMode::Follow;
    prefs.hasDock = homeSet;
    prefs.dockX = std::clamp(homeNorm.x, 0.0, 1.0);
    prefs.dockY = std::clamp(homeNorm.y, 0.0, 1.0);
    prefs.dockMonitor = monitorDevice;
    prefs.save(prefsFile, kDockRegKey, !headless && persistRegistry);
}

inline void DockExtension::shutdown(App& app) {
    (void)app;
    stopPollers();
    if (active) cancelExtensionYarn(app);
}

inline bool DockExtension::allowFunNow() const {
    return active && phase == PetPhase::Idle && !leftDragging && !rightSpawned && !rightDown &&
           !move.active && !yarnChaseMode;
}

inline void DockExtension::applyFunAnimations(App& app, cat::CatController* c, bool userFunAnimations) {
    (void)app;
    userFun = userFunAnimations;
    if (!c) return;
    if (!active) {
        c->setFunAnimations(userFunAnimations);
        lastFunApplied = userFunAnimations;
        return;
    }
    const bool eff = userFunAnimations && allowFunNow();
    if (!allowFunNow()) {
        // Host/Sleep/Wake：需要 funAnims_=false 屏蔽原版自动触发；但重复调用 setFunAnimations(false)
        // 会取消我们显式 trigger 的彩蛋/WallStretch（CatController 语义），因此只关闭一次。
        if (lastFunApplied) {
            c->setFunAnimations(false);
            lastFunApplied = false;
        }
        return;
    }
    if (lastFunApplied != eff) {
        c->setFunAnimations(eff);
        lastFunApplied = eff;
    }
}

inline bool DockExtension::preferMonitorPoint(App& app, POINT pt, POINT& out) const {
    (void)app;
    if (!active) return false;
    if (dragOverrideMonitor) { out = pt; return true; }
    HMONITOR hm = findMonitorByDevice(prefs.dockMonitor);
    if (!hm) hm = primaryMonitor();
    out = monitorCenterPoint(hm);
    return true;
}

inline bool DockExtension::geometryDirty(App& app) const {
    if (!hasCachedMetrics) return true;
    if (cachedSize != app.sizeVal) return true;
    if (std::fabs(cachedDpi - app.dpiScale) > 1e-9) return true;
    if (std::fabs(cachedViewW - app.viewW) > 1e-6 || std::fabs(cachedViewH - app.viewH) > 1e-6) return true;
    if (cachedWork.left != app.workRect.left || cachedWork.top != app.workRect.top ||
        cachedWork.right != app.workRect.right || cachedWork.bottom != app.workRect.bottom) return true;
    if (cachedMon.left != app.monRect.left || cachedMon.top != app.monRect.top ||
        cachedMon.right != app.monRect.right || cachedMon.bottom != app.monRect.bottom) return true;
    return false;
}

inline void DockExtension::ensureReady(App& app, double now) {
    if (!active || !loaded) return;
    if (!hasCachedMetrics || geometryDirty(app) || !app.ctrl) {
        if (!geometryDirty(app) && app.ctrl) {
            // 仅控制器缺失（暂停恢复等）：直接重建
            resetControllerAtHome(app, now);
        } else {
            recomputeGeometry(app, now);
        }
    }
    if (!pollersStarted && !prefs.disablePollers && !headless) startPollers(app);
}

inline void DockExtension::cancelExtensionYarn(App& app) {
    if (app.yarnActive || app.yarnHeld) {
        app.cancelYarnImmediately();
    }
    yarnChaseMode = false;
    moveYarnSpawned = false;
    rightSpawned = false;
    rightGrabbed = false;
    rightProxyArrived = false;
    rightDown = false;
    app.yarnGrabbed = false;
}

inline void DockExtension::resetTransientState(App& app) {
    move.abort();
    yarnChaseMode = false;
    moveYarnSpawned = false;
    rightPollSeenDown = false;
    rightDown = false;
    rightSpawned = false;
    rightGrabbed = false;
    rightProxyArrived = false;
    rightDownOnCat = false;
    leftPollSeenDown = false;
    leftDown = false;
    leftOnCat = false;
    leftDragging = false;
    desktopLeftDown = false;
    suppressDeskDrag = false;
    filePushActive = false;
    resizeTugActive = false;
    textSelectingLocal = false;
    app.textSelecting = false;
    currentAction = -1;
    currentIsMove = false;
    oneShotId = -1;
    oneShotClip = -1;
    oneShotIsMove = false;
    oneShotSawActive = false;
    busyExitPending = false;
    busyNextAt = 0.0;
    busyOrientUntil = 0.0;
    naturalScheduled = false;
    wakeToBusy = false;
    wakingSawWake = false;
    startleInject = false;
    hasFrame = false;
    frame = {};
    app.hasOrigin = false;
    app.dragging = false;
    app.fileDragging = false;
    app.resizeDragging = false;
    app.hasPrevPt = false;
}

inline void DockExtension::resetControllerAtHome(App& app, double now) {
    cancelExtensionYarn(app);
    resetTransientState(app);
    phase = PetPhase::Idle;
    phaseAt = now;
    const double scale = app.sizeVal / 100.0;
    const Vec2 rest = homeRoot + noseOffset(kDockYawDefault, scale);
    auto c = std::make_unique<cat::CatController>(rest.x, rest.y, scale, false);
    c->setExternalFacing(true);
    c->setBounds(app.viewW, app.viewH);
    c->setFollowSpeed(app.followSpeed);
    c->setSleepAfter(prefs.sleepAfterSec);
    c->setFunAnimations(userFun);
    lastFunApplied = userFun;
    app.ctrl = std::move(c);
    app.lastTickMs = now - 16.0;
    lastCtrlPtr = app.ctrl.get();
}

inline void DockExtension::recomputeGeometry(App& app, double now) {
    POINT hint{0, 0};
    POINT forced{0, 0};
    if (!headless) {
        if (preferMonitorPoint(app, hint, forced)) hint = forced;
        app.updateMonitorFor(hint, true);
    }
    const double scale = app.sizeVal / 100.0;
    workDip = workAreaDip(app.workRect, app.monRect, app.dpiScale);
    geom = DockGeometry::compute(workDip, metricsForSize(app.sizeVal), scale);
    homeRoot = geom.fromNormalized(std::clamp(homeNorm.x, 0.0, 1.0), std::clamp(homeNorm.y, 0.0, 1.0));
    homeSet = true;
    monitorDevice = monitorDeviceName(app.curMon);
    cachedSize = app.sizeVal;
    cachedViewW = app.viewW; cachedViewH = app.viewH; cachedDpi = app.dpiScale;
    cachedWork = app.workRect; cachedMon = app.monRect;
    hasCachedMetrics = true;
    resetControllerAtHome(app, now);
}

// ---------------------------------------------------------------------------
// Cursor / pointer helpers
// ---------------------------------------------------------------------------
inline void DockExtension::updateCursorDip(App& app, POINT pt, double now, bool updateRealMotion) {
    const double dpi = app.dpiScale > 0.0 ? app.dpiScale : 1.0;
    const Vec2 cur{(pt.x - app.monRect.left) / dpi, (pt.y - app.monRect.top) / dpi};
    const Vec2 prev = prevRealCursor;
    const bool hadPrev = hasPrevRealCursor;
    const double prevAt = prevRealCursorAt;
    cursorDip = cur;
    hasCursor = true;
    lastCursorScr = pt;
    if (updateRealMotion && !headless && hadPrev && hasFrame && phase == PetPhase::Idle &&
        allowFunNow() && userFun && !isSleepState(frame.state) && !rightSpawned && !leftDragging) {
        const double dtSec = std::max(0.004, (now - prevAt) / 1000.0);
        const Vec2 step = cur - prev;
        const double stepLen = len(step);
        if (stepLen > 1.0 && dtSec < 0.12) {
            const double scale = frame.scale > 0.0 ? frame.scale : app.sizeVal / 100.0;
            const double yaw = frame.pose.root.yaw;
            const double hx = frame.pose.chest.x + (frame.pose.head.x - frame.pose.chest.x) * 0.85;
            const double hy = frame.pose.chest.y + (frame.pose.head.y - frame.pose.chest.y) * 0.85 + frame.pose.root.y;
            const double hz = frame.pose.chest.z + (frame.pose.head.z - frame.pose.chest.z) * 0.85;
            const double wx = hx * std::cos(yaw) + hz * std::sin(yaw);
            const double wz = -hx * std::sin(yaw) + hz * std::cos(yaw);
            const Vec2 head{frame.x + wx * scale,
                            frame.y + (wz * cat::CatRig::SE - hy * cat::CatRig::CE) * scale};
            // nearest point on segment prev->cur to head
            const double t = std::clamp(dot(head - prev, step) / (stepLen * stepLen), 0.0, 1.0);
            const Vec2 nearPt = prev + step * t;
            const double segDist = len(nearPt - head);
            const double speed = stepLen / dtSec;
            const Vec2 toHead = norm(head - prev);
            const double cosA = dot(step / stepLen, toHead);
            if (segDist <= 38.0 * scale && speed > 480.0 && cosA > 0.55 && now >= 0.0) {
                startleInject = true;
                startlePoint = head;
            }
        }
    }
    prevRealCursor = cur;
    hasPrevRealCursor = true;
    prevRealCursorAt = now;
}

inline Vec2 DockExtension::currentNose(App& app) const {
    const double scale = app.sizeVal / 100.0;
    if (hasFrame) {
        const Vec2 root{frame.x, frame.y};
        return root + noseOffset(frame.pose.root.yaw, scale);
    }
    return homeRoot + noseOffset(kDockYawDefault, scale);
}

inline bool DockExtension::hitCat(App& app, POINT pt) const {
    const double dpi = app.dpiScale > 0.0 ? app.dpiScale : 1.0;
    const Vec2 p{(pt.x - app.monRect.left) / dpi, (pt.y - app.monRect.top) / dpi};
    const double scale = frame.scale > 0.0 ? frame.scale : app.sizeVal / 100.0;
    const Vec2 root = hasFrame ? Vec2{frame.x, frame.y} : homeRoot;
    return p.x >= root.x - 64.0 * scale && p.x <= root.x + 64.0 * scale &&
           p.y >= root.y - 100.0 * scale && p.y <= root.y + 34.0 * scale;
}

inline bool DockExtension::canIdleInteract(App& app) const {
    (void)app;
    return active && phase == PetPhase::Idle && !leftDragging && !rightDown && !rightSpawned && !move.active;
}

inline bool DockExtension::edgePerchWanted(App& app) const {
    (void)app;
    return active && phase == PetPhase::Idle && allowFunNow() && homeSet &&
           geom.nearBottomTaskbar(homeRoot, 32.0);
}

// 停靠模式 Idle：真实指针停留屏幕最左/右外缘约 1.25s -> 原版 WallStretch 彩蛋（由控制器 wallEdge 计时/触发）
inline int DockExtension::dockWallSide(App& app, const cat::CatController::FrameOut& p) const {
    if (!active || phase != PetPhase::Idle || !allowFunNow()) return 0;
    if (!(p.y >= 140.0 * p.scale)) return 0;
    const double edgeZone = std::max(54.0, 68.0 * p.scale);
    const double dpi = app.dpiScale > 0.0 ? app.dpiScale : 1.0;
    auto outerEdge = [&](int side, LONG probeY) {
        POINT probe{side < 0 ? app.monRect.left - 16 : app.monRect.right + 16, probeY};
        return MonitorFromPoint(probe, MONITOR_DEFAULTTONULL) == nullptr;
    };
    // 1) 原版猫自身贴屏幕外侧边缘条件（p.hotX/p.x 阈值；停靠模式保留）
    const LONG catProbeY = std::clamp(static_cast<LONG>(std::lround(app.monRect.top + p.y * dpi)),
                                      app.monRect.top + 10, app.monRect.bottom - 10);
    if ((p.hotX <= edgeZone) && (p.x <= edgeZone + 48.0 * p.scale) && outerEdge(-1, catProbeY)) return -1;
    if ((p.hotX >= app.viewW - edgeZone) && (p.x >= app.viewW - edgeZone - 48.0 * p.scale) && outerEdge(1, catProbeY)) return 1;
    // 2) 停靠模式：真实指针停在屏幕最左/右外缘（原版“指针在边缘停留约 1.25s”→ 由控制器 wallEdge 计时/触发）
    if (hasCursor) {
        const LONG probeY = std::clamp(static_cast<LONG>(std::lround(app.monRect.top + cursorDip.y * dpi)),
                                       app.monRect.top + 10, app.monRect.bottom - 10);
        if (cursorDip.x <= edgeZone && outerEdge(-1, probeY)) return -1;
        if (cursorDip.x >= app.viewW - edgeZone && outerEdge(1, probeY)) return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Phase transitions
// ---------------------------------------------------------------------------
inline void DockExtension::enterSleep(App& app, double now) {
    phase = PetPhase::Sleep;
    phaseAt = now;
    sleepEnteredAt = now;
    naturalScheduled = false;
    naturalWakeAt = 0.0;
    rightDown = false;
    rightDownOnCat = false;
    if (auto* c = app.ctrl.get()) {
        c->setFunAnimations(false);
        lastFunApplied = false;
        c->setEdgePerch(false);
        c->setWallEdge(0);
        c->setSystemLoading(false);
    }
}

inline void DockExtension::startWake(App& app, bool toBusy, double now) {
    if (phase == PetPhase::Waking) return;
    auto* c = app.ctrl.get();
    if (!c) return;
    phase = PetPhase::Waking;
    phaseAt = now;
    wakeStart = now;
    wakeToBusy = toBusy;
    wakingSawWake = false;
    naturalScheduled = false;
    c->drop();
    c->setFunAnimations(false);
    lastFunApplied = false;
    c->setSleepAfter(86400.0);
    c->trigger(cat::ClipId::Wake);
}

inline void DockExtension::enterBusy(App& app, double now) {
    auto* c = app.ctrl.get();
    if (!c) return;
    abortRightHold(app, now);
    if (desktopLeftDown) {
        if (filePushActive || resizeTugActive || textSelectingLocal) c->drop();
        if (resizeTugActive) c->setResizeTug(false);
        desktopLeftDown = false; suppressDeskDrag = false; filePushActive = false; resizeTugActive = false;
        if (textSelectingLocal) app.textSelecting = false;
        textSelectingLocal = false;
    }
    phase = PetPhase::Busy;
    phaseAt = now;
    currentAction = -1;
    currentIsMove = false;
    busySawActive = false;
    busyExitPending = false;
    busyOrientUntil = now + prefs.busyOrientSec * 1000.0;
    busyNextAt = busyOrientUntil;
    c->drop();
    c->trigger(cat::ClipId::Idle);
    c->setFunAnimations(false);
    lastFunApplied = false;
    c->setSleepAfter(86400.0);
    c->setEdgePerch(false);
    c->setWallEdge(0);
    c->setSystemLoading(false);
}

inline void DockExtension::exitBusy(App& app, double now) {
    auto* c = app.ctrl.get();
    phase = PetPhase::Idle;
    phaseAt = now;
    currentAction = -1;
    currentIsMove = false;
    busyExitPending = false;
    busyNextAt = 0.0;
    busyOrientUntil = 0.0;
    move.abort();
    if (c) {
        c->drop();
        c->trigger(cat::ClipId::Idle);
        c->setSleepAfter(prefs.sleepAfterSec);
        c->setFunAnimations(userFun);
        lastFunApplied = userFun;
    }
    naturalScheduled = false;
}

inline void DockExtension::finishWake(App& app, double now) {
    auto* c = app.ctrl.get();
    if (!c) return;
    const bool toBusy = wakeToBusy;
    wakeToBusy = false;
    if (toBusy) {
        enterBusy(app, now);
        return;
    }
    phase = PetPhase::Idle;
    phaseAt = now;
    c->trigger(cat::ClipId::Idle);
    c->setSleepAfter(prefs.sleepAfterSec);
    c->setFunAnimations(userFun);
    lastFunApplied = userFun;
    naturalScheduled = false;
    if (userFun && now >= nextBigStretchAt) {
        c->trigger(cat::ClipId::BigStretch);
        nextBigStretchAt = now + 16000.0;
    }
}

inline void DockExtension::abortRightHold(App& app, double now) {
    if (rightSpawned) {
        releaseRightYarn(app, now);
    } else {
        rightDown = false;
        rightDownOnCat = false;
    }
}

// ---------------------------------------------------------------------------
// Action selection / start
// ---------------------------------------------------------------------------
inline void DockExtension::spawnYarnBall(App& app, Vec2 center, double now) {
    (void)now;
    const double scale = app.sizeVal / 100.0;
    app.yarn.beginAt(center.x, center.y, app.viewW, app.viewH, scale);
    app.yarnActive = true;
    app.yarnHeld = true;
    app.yarnGrabbed = false;
    app.yarnZState = 0;
    app.yarnGripTime = 0.0;
    yarnChaseMode = true;
    const SpriteMetrics sp = metricsForSize(app.sizeVal);
    const int physYarn = std::max(64, static_cast<int>(std::lround(sp.yarnDip * app.dpiScale)));
    app.yarnWin.canvas().setScratch(&app.sharedScratch);
    app.yarnWin.ensureSize(physYarn, physYarn);
}

inline void DockExtension::chooseAndStartMove(App& app, MoveKind kind, bool busyAction, double now) {
    auto* c = app.ctrl.get();
    if (!c) return;
    c->drop();
    c->trigger(cat::ClipId::Idle);
    const double scale = app.sizeVal / 100.0;
    const Vec2 p0 = currentNose(app);
    const RangeSpec spec = rangeFor(prefs.busyMoveRange, workDip.w(), workDip.h());
    const Vec2 root = hasFrame ? Vec2{frame.x, frame.y} : homeRoot;
    Vec2 refDir = Vec2{workDip.cx() - root.x, workDip.cy() - root.y};
    if (!busyAction && hasFrame) {
        const double yaw = frame.pose.root.yaw;
        refDir = Vec2{std::sin(yaw), kCatDV * std::cos(yaw)};
    }
    Vec2 target{};
    int wallSide = 0;
    if (kind == MoveKind::WallStretch) {
        wallSide = (rng.next() & 1u) ? 1 : -1;
        const double y = std::clamp(homeRoot.y, geom.safeRect.t, geom.safeRect.b);
        // 物理显示器左/右外缘（显示器 DIP 坐标 0..viewW），非工作区边；
        // 去程终点在安全区外的物理边缘属 WallStretch 例外（整条曲线仍在显示器内）。
        target = {wallSide < 0 ? 6.0 : std::max(6.0, app.viewW - 6.0), y};
    } else {
        const bool pounce = (kind == MoveKind::PounceWiggle);
        const TargetPick pick = pickMoveTarget(rng, p0, geom.targetRect, spec, refDir, true, pounce);
        target = geom.targetRect.clamp(pick.target);
    }
    const CurveSample cs = sampleOutboundCurve(rng, p0, target, geom.safeRect);
    MovePlan plan = makeMovePlan(kind, p0, cs, target, prefs.busyMoveRange, wallSide);
    double fixedUpper = 0.5;
    if (kind == MoveKind::Yarn) fixedUpper = kYarnHoldMaxSec + kYarnFadeSec + 0.4;
    else if (kind == MoveKind::WallStretch) fixedUpper = 4.6 + 0.9;
    else if (kind == MoveKind::PounceWiggle) fixedUpper = 0.68 + 0.5;
    if (kind == MoveKind::Yarn) {
        spawnYarnBall(app, plan.p3, now);
        moveYarnSpawned = true;
    }
    move.begin(c, plan, homeRoot, scale, prefs.busyMoveRange, rng, now, fixedUpper);
    moveKind = kind;
}

inline void DockExtension::startBusyAction(App& app, int poolId, double now) {
    auto* c = app.ctrl.get();
    if (!c) return;
    currentAction = poolId;
    currentIsMove = isMovePoolId(poolId);
    busySawActive = false;
    busyActionStartedAt = now;
    MoveKind kind{};
    if (currentIsMove && poolIdToMoveKind(poolId, kind)) {
        chooseAndStartMove(app, kind, true, now);
        return;
    }
    cat::ClipId clip{};
    if (poolIdToClip(poolId, clip)) {
        c->setFunAnimations(false);
        lastFunApplied = false;
        c->drop();
        c->trigger(cat::ClipId::Idle);
        c->trigger(clip);
    }
}

inline void DockExtension::completeBusyAction(App& app, double now) {
    currentAction = -1;
    currentIsMove = false;
    busyNextAt = now + prefs.busyGapSec * 1000.0;
    const bool raw = agg.anyBusy() || simBusy;
    const bool wanted = raw || (busyFalseSince > 0.0 && now - busyFalseSince < busyGraceSec * 1000.0);
    if (!wanted) exitBusy(app, now);
}

inline void DockExtension::startOneShotAction(App& app, int poolId, double now) {
    auto* c = app.ctrl.get();
    if (!c) return;
    phase = PetPhase::OneShot;
    phaseAt = now;
    oneShotId = poolId;
    oneShotIsMove = isMovePoolId(poolId);
    oneShotSawActive = false;
    oneShotStartedAt = now;
    oneShotClip = -1;
    lastClickRandom = poolId;
    c->setSleepAfter(86400.0);
    c->setFunAnimations(false);
    lastFunApplied = false;
    MoveKind kind{};
    if (oneShotIsMove && poolIdToMoveKind(poolId, kind)) {
        chooseAndStartMove(app, kind, false, now);
        return;
    }
    cat::ClipId clip{};
    if (poolIdToClip(poolId, clip)) {
        oneShotClip = static_cast<int>(clip);
        c->drop();
        c->trigger(cat::ClipId::Idle);
        c->trigger(clip);
    }
}

inline void DockExtension::finishOneShot(App& app, double now) {
    auto* c = app.ctrl.get();
    phase = PetPhase::Idle;
    phaseAt = now;
    oneShotId = -1;
    oneShotClip = -1;
    oneShotIsMove = false;
    oneShotSawActive = false;
    if (c) {
        c->drop();
        c->trigger(cat::ClipId::Idle);
        c->setSleepAfter(prefs.sleepAfterSec);
        c->setFunAnimations(userFun);
        lastFunApplied = userFun;
    }
    naturalScheduled = false;
}

// ---------------------------------------------------------------------------
// Mouse handling
// ---------------------------------------------------------------------------
inline void DockExtension::handleCatClick(App& app, double now) {
    auto* c = app.ctrl.get();
    if (!c) return;
    const char* st = hasFrame ? frame.state : "idle";
    if (phase == PetPhase::Waking) return;
    if (phase == PetPhase::Sleep || (phase == PetPhase::Idle && isSleepState(st))) {
        startWake(app, false, now);
        return;
    }
    if (phase == PetPhase::Busy) return;
    if (move.active) return;
    if (rightSpawned || rightDown || leftDragging) return;
    if (phase == PetPhase::OneShot) {
        c->drop();
        c->trigger(cat::ClipId::Idle);
    } else {
        // Idle: 其他一次性原地动作立即取消；idle/sit/walk 则直接重置
        if (!isRestState(st) && std::strcmp(st, "walk") != 0) {
            c->drop();
            c->trigger(cat::ClipId::Idle);
        } else {
            c->trigger(cat::ClipId::Idle);
        }
    }
    int id = rng.pick(kBusyPoolSize);
    if (kBusyPoolSize > 1 && id == lastClickRandom) id = (id + 1) % kBusyPoolSize;
    startOneShotAction(app, id, now);
}

inline void DockExtension::beginLeftDragIfMoved(App& app, double now) {
    if (!leftDown || !leftOnCat || leftDragging) return;
    if (!hasCursor) return;
    if (len(cursorDip - leftDownDip) < 4.0) return;
    // 最高优先级：左键按住移动猫身立即打断一切动作/流程（Sleep/Wake/Busy/Move/OneShot/右键毛线球/桌面拖拽）
    leftDragging = true;
    const Vec2 rootNow = hasFrame ? Vec2{frame.x, frame.y} : homeRoot;
    // dragGrabOffset 为按下时记录（光标相对猫根偏移），这样从按下到松开的全部位移都跟手
    homeRoot = geom.clampHome(rootNow);
    auto* c = app.ctrl.get();
    if (c) {
        c->drop();
        if (resizeTugActive) c->setResizeTug(false);
        c->setSystemLoading(false);
        c->setEdgePerch(false);
        c->setWallEdge(0);
        c->trigger(cat::ClipId::Idle);
        // 拖动期间冻结睡眠/彩蛋自动触发，松手重建控制器后再按正常规则计时
        c->setSleepAfter(86400.0);
        c->setFunAnimations(false);
        lastFunApplied = false;
    }
    filePushActive = false;
    resizeTugActive = false;
    if (textSelectingLocal) app.textSelecting = false;
    textSelectingLocal = false;
    desktopLeftDown = false;
    suppressDeskDrag = false;
    move.abort();
    cancelExtensionYarn(app);
    yarnChaseMode = false;
    moveYarnSpawned = false;
    currentAction = -1;
    currentIsMove = false;
    oneShotId = -1;
    oneShotClip = -1;
    oneShotIsMove = false;
    oneShotSawActive = false;
    busyExitPending = false;
    busySawActive = false;
    naturalScheduled = false;
    wakeToBusy = false;
    wakingSawWake = false;
    startleInject = false;
    phase = PetPhase::Idle;
    phaseAt = now;
}

inline void DockExtension::finishLeftDrag(App& app, double now) {
    homeRoot = geom.clampHome(homeRoot);
    homeNorm = {0.0, 0.0};
    geom.toNormalized(homeRoot, homeNorm.x, homeNorm.y);
    homeSet = true;
    monitorDevice = monitorDeviceName(app.curMon);
    prefs.hasDock = true;
    prefs.dockMonitor = monitorDevice;
    savePrefs(app);
    resetControllerAtHome(app, now);
}

inline void DockExtension::startRightYarn(App& app, double now) {
    if (!active || phase != PetPhase::Idle || rightSpawned || move.active || leftDragging) return;
    auto* c = app.ctrl.get();
    if (!c) return;
    const double dpi = app.dpiScale > 0.0 ? app.dpiScale : 1.0;
    Vec2 p{(rightDownScr.x - app.monRect.left) / dpi, (rightDownScr.y - app.monRect.top) / dpi};
    p = geom.targetRect.clamp(p);
    spawnYarnBall(app, p, now);
    rightSpawned = true;
    rightGrabbed = false;
    rightProxyArrived = false;
    proxy = currentNose(app);
    // 立即把球固定到按下点（beginAt 已设中心；再夹紧一次保证不出工作区）
    app.yarn.x = p.x;
    app.yarn.z = (p.y + app.yarn.r * cat::YarnBall::CE) / cat::YarnBall::SE;
    (void)c;
}

inline void DockExtension::releaseRightYarn(App& app, double now) {
    if (!rightSpawned) { rightDown = false; return; }
    auto* c = app.ctrl.get();
    if (c) {
        c->drop();
        c->trigger(cat::ClipId::Idle);
    }
    app.yarnHeld = false;
    app.yarnGrabbed = false;
    app.yarnReleasedMs = now;
    app.yarn.releaseVelocity();
    yarnChaseMode = false;
    rightSpawned = false;
    rightGrabbed = false;
    rightProxyArrived = false;
    rightDown = false;
    rightDownOnCat = false;
    // 停在当前位置并夹紧为新停靠点（不回原停靠点）
    if (hasFrame) {
        homeRoot = geom.clampHome({frame.x, frame.y});
    }
    homeNorm = {0.0, 0.0};
    geom.toNormalized(homeRoot, homeNorm.x, homeNorm.y);
    homeSet = true;
    monitorDevice = monitorDeviceName(app.curMon);
    prefs.hasDock = true;
    prefs.dockMonitor = monitorDevice;
    savePrefs(app);
    if (c) {
        c->setSleepAfter(prefs.sleepAfterSec);
        c->setFunAnimations(userFun);
        lastFunApplied = userFun;
    }
}

inline void DockExtension::pollPointer(App& app, POINT pt, double now) {
    if (!active) return;
    ensureReady(app, now);
    if (!app.ctrl) return;
    // 停靠模式显示器固定为 dock 所在显示器（拖动猫身也留在原显示器工作区内夹紧）
    POINT hint{0, 0}, forced{0, 0};
    if (preferMonitorPoint(app, pt, forced)) hint = forced;
    app.updateMonitorFor(hint);
    if (!app.ctrl) ensureReady(app, now);
    updateCursorDip(app, pt, now, true);
    app.lastMouseInputTick.store(GetTickCount(), std::memory_order_relaxed);

    if (!headless) {
        const bool leftPhys = pollMouseDownLogical(0);
        const bool rightPhys = pollMouseDownLogical(1);
        if (leftDown || desktopLeftDown) {
            if (leftPhys) leftPollSeenDown = true;
        } else {
            leftPollSeenDown = false;
        }
        if (rightDown) {
            if (rightPhys) rightPollSeenDown = true;
        } else {
            rightPollSeenDown = false;
        }
        // 鼠标抬起事件丢失兜底（仅当本次按住期间确实读到过按下状态，避免 GetAsyncKeyState 不可用导致误判）
        if (leftDown && leftOnCat && leftPollSeenDown && !leftPhys) {
            const bool wasDragging = leftDragging;
            leftDown = false; leftOnCat = false; leftDragging = false;
            leftPollSeenDown = false;
            if (wasDragging) finishLeftDrag(app, now); else handleCatClick(app, now);
        }
        if (desktopLeftDown && leftPollSeenDown && !leftPhys) {
            auto* c = app.ctrl.get();
            if (filePushActive && c) c->drop();
            if (resizeTugActive && c) c->setResizeTug(false);
            if (textSelectingLocal) app.textSelecting = false;
            desktopLeftDown = false; suppressDeskDrag = false; filePushActive = false; resizeTugActive = false; textSelectingLocal = false;
            leftPollSeenDown = false;
        }
        if (rightDown && !rightSpawned && rightPollSeenDown && !rightPhys) {
            const double held = now - rightDownAt;
            rightDown = false;
            rightPollSeenDown = false;
            if (held >= kRightHoldYarnSec * 1000.0 && phase == PetPhase::Idle && !move.active && !leftDragging) {
                startRightYarn(app, now);
                releaseRightYarn(app, now);
            } else if (phase == PetPhase::Idle && !move.active && !leftDragging) {
                auto* c = app.ctrl.get();
                if (c) { Vec2 n = currentNose(app); c->press(cat::PawSide::Right, n.x, n.y, now); }
            }
        }
    }

    // 轮询兜底：WH_MOUSE_LL 被 UIPI/权限拦截收不到事件时，用 GetAsyncKeyState 边沿合成逻辑按钮事件；
    // 若钩子刚刚已投递同一按钮则跳过，避免重复。
    if (!headless) {
        auto synth = [&](int idx, bool& prev, bool curDown, UINT downMsg, UINT upMsg) {
            if (curDown == prev) return;
            prev = curDown;
            if (now - lastHookBtnAt[idx] <= 120.0) return;
            if (curDown) {
                if (idx == 0) leftPollSeenDown = true;
                else if (idx == 1) rightPollSeenDown = true;
            }
            pollSynth = true;
            onMouseEvent(app, curDown ? downMsg : upMsg, pt, 0, now);
            pollSynth = false;
        };
        synth(0, pollLeftDown, pollMouseDownLogical(0), WM_LBUTTONDOWN, WM_LBUTTONUP);
        synth(1, pollRightDown, pollMouseDownLogical(1), WM_RBUTTONDOWN, WM_RBUTTONUP);
        synth(2, pollMiddleDown, pollMouseDownLogical(2), WM_MBUTTONDOWN, WM_MBUTTONUP);
    }

    // 复制/粘贴键（原版行为）
    auto* c = app.ctrl.get();
    if (c && canIdleInteract(app) && allowFunNow() && userFun && !headless) {
        const bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool copyDown = ctrlDown && (((GetAsyncKeyState('C') & 0x8000) != 0) || ((GetAsyncKeyState('X') & 0x8000) != 0));
        const bool pasteDown = ctrlDown && ((GetAsyncKeyState('V') & 0x8000) != 0);
        if (copyDown && !prevCtrlCopyDown) c->onClipboardCopy(now);
        if (pasteDown && !prevCtrlPasteDown) c->onClipboardPaste(now);
        prevCtrlCopyDown = copyDown;
        prevCtrlPasteDown = pasteDown;
    } else {
        prevCtrlCopyDown = false;
        prevCtrlPasteDown = false;
    }
}

inline void DockExtension::onMouseEvent(App& app, UINT msg, POINT pt, int delta, double now) {
    if (!active) return;
    if (!pollSynth) {
        int bi = -1;
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) bi = 0;
        else if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) bi = 1;
        else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) bi = 2;
        if (bi >= 0) lastHookBtnAt[bi] = now;
    }
    ensureReady(app, now);
    auto* c = app.ctrl.get();
    if (!c) return;
    updateCursorDip(app, pt, now, false);
    const double dpi = app.dpiScale > 0.0 ? app.dpiScale : 1.0;
    const Vec2 dip{(pt.x - app.monRect.left) / dpi, (pt.y - app.monRect.top) / dpi};

    switch (msg) {
        case WM_LBUTTONDOWN: {
            if (leftDown || desktopLeftDown) break;
            const bool onCat = hitCat(app, pt);
            if (onCat) {
                // 最高优先级：左键按在猫身上始终记录拖动候选（Sleep/Waking/Busy/Move/OneShot/右键毛线球均可）
                // 按下即取消右键长按/毛线球（同 HarnessPetLive beginDrag 的 resetRightState）；
                // 只有移动 ≥4 DIP 才打断一切动作进入拖动，未移动松手仍走点击规则。
                if (rightDown || rightSpawned) cancelExtensionYarn(app);
                leftPollSeenDown = false;
                leftDown = true;
                leftOnCat = true;
                leftDragging = false;
                leftDownAt = now;
                leftDownScr = pt;
                leftDownDip = dip;
                const Vec2 rootNow = hasFrame ? Vec2{frame.x, frame.y} : homeRoot;
                dragGrabOffset = dip - rootNow;
            } else if (phase == PetPhase::Idle && !move.active && !rightDown && !rightSpawned) {
                if (isSleepState(hasFrame ? frame.state : "idle")) break;
                const Vec2 n = currentNose(app);
                c->press(cat::PawSide::Left, n.x, n.y, now);
                leftPollSeenDown = false;
                desktopLeftDown = true;
                desktopDownAt = now;
                deskDownScr = pt;
                deskDownDip = dip;
                suppressDeskDrag = false;
                filePushActive = false;
                resizeTugActive = false;
                textSelectingLocal = false;
            }
            break;
        }
        case WM_LBUTTONUP: {
            if (leftDown && leftOnCat) {
                const bool wasDragging = leftDragging;
                leftDown = false;
                leftOnCat = false;
                leftDragging = false;
                leftPollSeenDown = false;
                if (wasDragging) finishLeftDrag(app, now); else handleCatClick(app, now);
            } else if (leftDown) {
                leftDown = false; leftOnCat = false; leftDragging = false; leftPollSeenDown = false;
            }
            if (desktopLeftDown) {
                auto* cc = app.ctrl.get();
                if (filePushActive && cc) cc->drop();
                if (resizeTugActive && cc) cc->setResizeTug(false);
                if (textSelectingLocal) app.textSelecting = false;
                desktopLeftDown = false; suppressDeskDrag = false; filePushActive = false;
                resizeTugActive = false; textSelectingLocal = false;
                leftPollSeenDown = false;
            }
            break;
        }
        case WM_RBUTTONDOWN: {
            if (rightDown || rightSpawned) break;
            if (phase != PetPhase::Idle || move.active || leftDragging || leftDown) break;
            if (isSleepState(hasFrame ? frame.state : "idle")) break;
            rightDown = true;
            rightSpawned = false;
            rightGrabbed = false;
            rightPollSeenDown = false;
            rightDownOnCat = hitCat(app, pt);
            rightDownAt = now;
            rightDownScr = pt;
            break;
        }
        case WM_RBUTTONUP: {
            if (!rightDown) break;
            const double held = now - rightDownAt;
            rightPollSeenDown = false;
            if (rightSpawned) {
                releaseRightYarn(app, now);
            } else {
                rightDown = false;
                rightDownOnCat = false;
                if (held >= kRightHoldYarnSec * 1000.0) {
                    if (phase == PetPhase::Idle && !move.active && !leftDragging && !isSleepState(hasFrame ? frame.state : "idle")) {
                        startRightYarn(app, now);
                        releaseRightYarn(app, now);
                    }
                } else if (phase == PetPhase::Idle && !move.active && !leftDragging &&
                           !isSleepState(hasFrame ? frame.state : "idle")) {
                    const Vec2 n = currentNose(app);
                    c->press(cat::PawSide::Right, n.x, n.y, now);
                }
            }
            break;
        }
        case WM_MBUTTONDOWN: {
            if (phase != PetPhase::Idle || move.active || leftDragging || rightDown || rightSpawned) break;
            if (isSleepState(hasFrame ? frame.state : "idle")) break;
            const Vec2 n = currentNose(app);
            c->press(cat::PawSide::Both, n.x, n.y, now);
            break;
        }
        case WM_MOUSEWHEEL: {
            if (phase != PetPhase::Idle || move.active || leftDragging || rightDown || rightSpawned) break;
            if (isSleepState(hasFrame ? frame.state : "idle")) break;
            c->scroll(0.0, static_cast<double>(-delta), now);
            break;
        }
        case WM_MOUSEHWHEEL: {
            if (phase != PetPhase::Idle || move.active || leftDragging || rightDown || rightSpawned) break;
            if (isSleepState(hasFrame ? frame.state : "idle")) break;
            c->scroll(static_cast<double>(delta), 0.0, now);
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------------------
// Background status sources
// ---------------------------------------------------------------------------
inline void DockExtension::startPollers(App& app) {
    (void)app;
    if (pollersStarted) return;
    pollersStarted = true;
    opencode = std::make_unique<state::OpenCodeAdapter>(
        [](state::OpenCodeService& svc) { return state::loadOpenCodeServiceFile(state::opencodeServicePath(), svc); },
        state::winHttpGetDock);
    qoder = std::make_unique<state::QoderAdapter>(
        []() { return state::readTextFileW(state::dataDirectory() + L"\\state\\qoder.json"); },
        []() { return state::nowEpochMs(); });
    dsh = std::make_unique<state::DshAdapter>(
        []() { return state::readDshStatusFiles(); },
        []() { return state::nowEpochMs(); },
        [](int pid) { return state::isProcessAlive(pid); });
    poller = std::make_unique<state::DockPoller>([this]() { pollSourcesOnce(); }, 500);
    poller->start();
}

inline void DockExtension::stopPollers() {
    if (poller) { poller->stop(); poller.reset(); }
    opencode.reset();
    qoder.reset();
    dsh.reset();
    pollersStarted = false;
}

inline void DockExtension::pollSourcesOnce() {
    bool op = false, qo = false, ds = false;
    ++pollTick;
    const bool forceOp = forceOpencodeNow.exchange(false, std::memory_order_acq_rel);
    const bool doOpencode = forceOp || pollTick == 1 || (pollTick % 2) == 1; // ~1s（poller 500ms）
    try {
        const bool opEn = srcOpencode.load(std::memory_order_relaxed);
        if (opEn && opencode && doOpencode) op = opencode->poll(nullptr);
        else if (opEn) op = agg.busy(state::StatusSource::Opencode);
    } catch (...) {}
    try {
        if (srcQoder.load(std::memory_order_relaxed) && qoder) {
            const std::wstring exe = state::currentExePathW();
            if (state::qoderHooksCurrentlyInstalled(exe)) qo = qoder->poll(nullptr);
        }
    } catch (...) {}
    try {
        if (srcDsh.load(std::memory_order_relaxed) && dsh) {
            if (state::dshPluginCurrentlyInstalled()) ds = dsh->poll(nullptr);
        }
    } catch (...) {}
    agg.setBusy(state::StatusSource::Opencode, op);
    agg.setBusy(state::StatusSource::Qoder, qo);
    agg.setBusy(state::StatusSource::Dsh, ds);
}

inline void DockExtension::refreshStatus(App& app, bool userRequested) {
    (void)app;
    if (!headless) {
        const bool v = readSimBusyFlagFile();
        simBusy = v;
        agg.setBusy(state::StatusSource::Simulated, v);
    } else {
        agg.setBusy(state::StatusSource::Simulated, simBusy);
    }
    forceOpencodeNow.store(true, std::memory_order_release);
    if (poller) {
        poller->triggerNow();
        if (!pollersStarted) pollSourcesOnce();
    } else if (!prefs.disablePollers && !headless) {
        if (!pollersStarted) startPollers(app);
        else pollSourcesOnce();
    }
    if (userRequested) lastMessage = L"已触发状态刷新";
}

// ---------------------------------------------------------------------------
// Menu commands
// ---------------------------------------------------------------------------
inline void DockExtension::setMode(App& app, AppMode mode, double now) {
    if (!loaded) load(app);
    const bool wantDock = (mode == AppMode::Dock);
    if (wantDock == active) { prefs.mode = mode; return; }
    if (wantDock) {
        active = true;
        prefs.mode = AppMode::Dock;
        app.restoreCursor();
        app.cancelYarnImmediately();
        app.hasOrigin = false; app.dragging = false; app.fileDragging = false; app.resizeDragging = false;
        app.textSelecting = false; app.suppressYarnThisDrag = false; app.hasPrevPt = false;
        app.prevAsyncPrimaryDown = false;
        hasCachedMetrics = false;
        app.ctrl.reset();
        homeSet = false;
        homeNorm = {prefs.hasDock ? prefs.dockX : 1.0, prefs.hasDock ? prefs.dockY : 1.0};
        phase = PetPhase::Idle;
        if (!headless) {
            pollLeftDown = pollMouseDownLogical(0);
            pollRightDown = pollMouseDownLogical(1);
            pollMiddleDown = pollMouseDownLogical(2);
        }
        leftPollSeenDown = rightPollSeenDown = false;
        savePrefs(app);
        ensureReady(app, now);
        if (app.msgHwnd) app.inLowPowerTier.store(false, std::memory_order_relaxed);
        if (app.msgHwnd) app.wakeSignaled.store(false, std::memory_order_relaxed);
    } else {
        // dock -> follow: 清理扩展状态并恢复上游路径
        cancelExtensionYarn(app);
        resetTransientState(app);
        stopPollers();
        active = false;
        pollLeftDown = pollRightDown = pollMiddleDown = false;
        leftPollSeenDown = rightPollSeenDown = false;
        prefs.mode = AppMode::Follow;
        savePrefs(app);
        app.restoreCursor();
        app.cancelYarnImmediately();
        app.ctrl.reset();
        app.hasOrigin = false; app.dragging = false; app.hasPrevPt = false;
        app.textSelecting = false; app.suppressYarnThisDrag = false;
        app.prevAsyncPrimaryDown = app.queryPrimaryMouseDown();
        if (!headless) {
            if (app.ensureGuard()) {
                if (app.drawn && !app.suspended) app.applyCursor(false, true);
            }
        }
    }
}

inline void DockExtension::setBusyMoveRange(App& app, MoveRange range) {
    (void)app;
    prefs.busyMoveRange = range;
    savePrefs(app);
}

inline void DockExtension::toggleSleepAutoWake(App& app) {
    prefs.sleepAutoWake = !prefs.sleepAutoWake;
    if (!prefs.sleepAutoWake) naturalScheduled = false;
    savePrefs(app);
}

inline void DockExtension::installQoder(App& app, bool install) {
    (void)app;
    const std::wstring exe = state::currentExePathW();
    auto r = install ? state::qoderInstall(exe) : state::qoderUninstall(exe);
    lastMessage = r.message;
    if (poller) poller->triggerNow();
    else if (!prefs.disablePollers && !headless) { if (!pollersStarted) startPollers(app); refreshStatus(app, false); }
}

inline void DockExtension::installDsh(App& app, bool install) {
    (void)app;
    auto r = install ? state::dshInstall() : state::dshUninstall();
    lastMessage = r.message;
    if (poller) poller->triggerNow();
    else if (!prefs.disablePollers && !headless) { if (!pollersStarted) startPollers(app); refreshStatus(app, false); }
}

inline std::string DockExtension::statusReport(App& app) {
    (void)app;
    auto snap = agg.snapshot();
    std::string s;
    s += "CatCursor-Native dock status\n";
    s += "mode="; s += active ? "dock" : "follow"; s += "\n";
    s += std::string("busyMoveRange=") + moveRangeKey(prefs.busyMoveRange) + "\n";
    s += std::string("sleepAutoWake=") + (prefs.sleepAutoWake ? "1" : "0") + "\n";
    s += std::string("phase=") + std::to_string(static_cast<int>(phase)) + "\n";
    s += std::string("aggregate=") + (snap.any() ? "busy" : "idle") + "\n";
    s += std::string("opencode=") + (snap.opencode ? "busy" : "idle") + "\n";
    s += std::string("qoder=") + (snap.qoder ? "busy" : "idle") + "\n";
    s += std::string("dsh=") + (snap.dsh ? "busy" : "idle") + "\n";
    s += std::string("simulated=") + (snap.simulated ? "busy" : "idle") + "\n";
    s += std::string("qoderHookInstalled=") + (state::qoderHooksCurrentlyInstalled(state::currentExePathW()) ? "1" : "0") + "\n";
    s += std::string("dshPluginInstalled=") + (state::dshPluginCurrentlyInstalled() ? "1" : "0") + "\n";
    return s;
}

// ---------------------------------------------------------------------------
// Per-frame driver (before ctrl->update)
// ---------------------------------------------------------------------------
inline void DockExtension::beforeUpdate(App& app, double now, double dtSec) {
    if (!active || !loaded) return;
    if (!app.ctrl || geometryDirty(app)) ensureReady(app, now);
    if (!app.ctrl) return;
    auto* c = app.ctrl.get();
    dtSec = std::clamp(dtSec, 0.001, 0.05);

    if (!headless && now - lastSimPoll >= 250.0) {
        lastSimPoll = now;
        const bool v = readSimBusyFlagFile();
        simBusy = v;
        agg.setBusy(state::StatusSource::Simulated, v);
    } else if (headless) {
        agg.setBusy(state::StatusSource::Simulated, simBusy);
    }
    const bool raw = agg.anyBusy();
    if (raw) { rawBusyPrev = true; busyFalseSince = 0.0; }
    else if (rawBusyPrev) { rawBusyPrev = false; busyFalseSince = now; }
    const bool busyWanted = raw || (phase == PetPhase::Busy && busyFalseSince > 0.0 &&
                                    now - busyFalseSince < busyGraceSec * 1000.0);
    lastBusyWanted = busyWanted;

    if (!headless) {
        POINT cur{};
        if (GetCursorPos(&cur)) {
            POINT hint{0, 0}, forced{0, 0};
            if (preferMonitorPoint(app, cur, forced)) hint = forced;
            // 只在显示器与缓存不一致时更新；常规帧 cursorDip 相对当前 dock 显示器
            updateCursorDip(app, cur, now, true);
        }
    }

    // 最高优先级：左键按住移动猫身（≥4 DIP）先于右键出球/点击/A 类交互
    if (leftDown && leftOnCat && !leftDragging) beginLeftDragIfMoved(app, now);

    // 1) 右键按住满 0.25s -> 出球
    if (phase == PetPhase::Idle && rightDown && !rightSpawned && !leftDragging && now - rightDownAt >= kRightHoldYarnSec * 1000.0) {
        if (!move.active && !isSleepState(hasFrame ? frame.state : "idle")) {
            startRightYarn(app, now);
        } else {
            rightDown = false;
        }
    }

    // 2) 阶段计时/转换
    if (phase == PetPhase::Sleep) {
        if (raw) {
            startWake(app, true, now);
        } else if (!prefs.sleepAutoWake) {
            naturalScheduled = false;
        } else if (!naturalScheduled && hasFrame && std::strcmp(frame.state, "sleep") == 0) {
            naturalScheduled = true;
            naturalWakeAt = now + sleepWakeDelayMs(rng, prefs.sleepWakeMinSec, prefs.sleepWakeMaxSec);
        } else if (naturalScheduled && now >= naturalWakeAt) {
            startWake(app, false, now);
        }
    } else if (phase == PetPhase::Idle) {
        if (hasFrame && isSleepState(frame.state) && !rightSpawned && !leftDragging) {
            enterSleep(app, now);
        } else if (busyWanted && !rightSpawned && !leftDragging) {
            if (rightDown) { rightDown = false; rightDownOnCat = false; }
            if (hasFrame && (isSleepState(frame.state) || isWakeState(frame.state))) {
                startWake(app, true, now);
            } else {
                enterBusy(app, now);
            }
        }
    } else if (phase == PetPhase::Busy) {
        if (!move.active && currentAction < 0) {
            if (!busyWanted) {
                exitBusy(app, now);
            } else if (now >= busyNextAt) {
                const int id = bag.next(rng);
                startBusyAction(app, id, now);
            }
        } else if (!busyWanted) {
            busyExitPending = true;
        } else {
            busyExitPending = false;
        }
    } else if (phase == PetPhase::Waking) {
        // completion handled in afterUpdate
    }

    c = app.ctrl.get();
    if (!c) return;
    const bool wantRest = (phase == PetPhase::Idle || phase == PetPhase::Sleep || phase == PetPhase::Waking ||
                           phase == PetPhase::Busy || phase == PetPhase::OneShot);
    c->setSleepAfter(phase == PetPhase::Idle && !leftDragging ? prefs.sleepAfterSec
                     : (phase == PetPhase::Sleep ? prefs.sleepAfterSec : 86400.0));
    (void)wantRest;

    // 3) 指针/移动驱动
    bool pointerSet = false;
    if (move.active) {
        move.update(c, frame, now, dtSec, rng);
        pointerSet = true;
        const int ev = move.events;
        if (ev & ME_GrabYarn) {
            app.yarnGrabbed = true;
            yarnChaseMode = false;
        }
        if (ev & ME_DropYarn) {
            app.yarnGrabbed = false;
            app.yarnHeld = false;
            app.yarnReleasedMs = now;
            app.yarn.releaseVelocity();
            yarnChaseMode = false;
            moveYarnSpawned = false;
        }
        if (ev & (ME_Timeout | ME_NeedReanchor)) {
            if (ev & ME_Timeout) {
                // 强制取消当前 Move，重建控制器锚定回停靠点并记录一次超时日志
                appendDockTimeoutLog(now);
                lastMessage = L"移动超时，已重建锚定回停靠点";
                resetControllerAtHome(app, now);
                applyFunAnimations(app, app.ctrl.get(), app.funAnimations);
                return;
            }
            // NeedReanchor 已伴随 Finished：在完成处理中重建
        }
        if (ev & ME_Finished) {
            if (move.kind == MoveKind::Yarn) {
                app.yarnGrabbed = false;
                app.yarnHeld = false;
                yarnChaseMode = false;
                moveYarnSpawned = false;
            }
            const bool reanchor = (ev & ME_NeedReanchor) != 0;
            if (reanchor) {
                resetControllerAtHome(app, now);
                applyFunAnimations(app, app.ctrl.get(), app.funAnimations);
                if (agg.anyBusy() || simBusy) { /* next frame Idle sees busyWanted -> enterBusy */ }
                return;
            }
            if (phase == PetPhase::Busy) completeBusyAction(app, now);
            else if (phase == PetPhase::OneShot) finishOneShot(app, now);
            c = app.ctrl.get();
            pointerSet = false;
        }
    } else if (phase == PetPhase::Idle && rightSpawned) {
        c = app.ctrl.get();
        if (c) {
            const double scale = app.sizeVal / 100.0;
            if (!rightGrabbed) {
                // 球跟随指针并夹紧工作区
                Vec2 b = geom.targetRect.clamp(cursorDip);
                const double z = (b.y + app.yarn.r * cat::YarnBall::CE) / cat::YarnBall::SE;
                if (std::fabs(b.x - app.yarn.x) > 1e-6 || std::fabs(z - app.yarn.z) > 1e-6) {
                    app.yarn.carry(b.x, z, dtSec);
                }
                const Vec2 ball{app.yarn.x, app.yarn.z * cat::YarnBall::SE - app.yarn.r * cat::YarnBall::CE};
                const Vec2 d = ball - proxy;
                const double dl = len(d);
                const double step = yarnChaseSpeedDipPerSec(scale) * dtSec;
                if (dl > 1e-9) {
                    if (dl <= step) proxy = ball;
                    else proxy = proxy + d * (step / dl);
                }
                rightProxyArrived = (len(ball - proxy) <= 0.05);
            }
            Vec2 last{hasFrame ? frame.hotX : proxy.x, hasFrame ? frame.hotY : proxy.y};
            Vec2 d = proxy - last;
            const double dl = len(d);
            if (dl > 145.0) proxy = last + d * (145.0 / dl);
            c->pointerMove(proxy.x, proxy.y, now);
            pointerSet = true;
        }
    } else if (leftDragging && phase != PetPhase::Sleep) {
        c = app.ctrl.get();
        if (c) {
            if (hasCursor) homeRoot = geom.clampHome(cursorDip - dragGrabOffset);
            const double scale = app.sizeVal / 100.0;
            const double yaw = hasFrame ? frame.pose.root.yaw : kDockYawDefault;
            Vec2 ptr = homeRoot + noseOffset(yaw, scale);
            Vec2 last{hasFrame ? frame.hotX : ptr.x, hasFrame ? frame.hotY : ptr.y};
            Vec2 d = ptr - last;
            const double dl = len(d);
            if (dl > 140.0) ptr = last + d * (140.0 / dl);
            c->pointerMove(ptr.x, ptr.y, now);
            pointerSet = true;
        }
    }

    c = app.ctrl.get();
    if (!c) return;
    // 默认允许移动（Move/右键追球/拖动鼠标爪等）；仅原地转向时冻结根位置
    c->setFrozenRoot(false);

    if (!pointerSet) {
        c->setFrozenRoot(true);
        const double scale = app.sizeVal / 100.0;
        // 把合成指针送到鼻尖方向（保持原地转向，不移动根位置）；单帧位移 <=140 防跳变。
        auto pointAlongNose = [&](const Vec2& root, double yaw) {
            const Vec2 ptr = root + noseOffset(yaw, scale);
            Vec2 last{hasFrame ? frame.hotX : ptr.x, hasFrame ? frame.hotY : ptr.y};
            Vec2 d = ptr - last;
            const double dl = len(d);
            if (dl > 140.0) {
                const Vec2 p2 = last + d * (140.0 / dl);
                c->pointerMove(p2.x, p2.y, now);
            } else {
                c->pointerMove(ptr.x, ptr.y, now);
            }
        };
        // 参考 HarnessPetLive：原地平滑转向目标方向（屏幕坐标按椭圆 kCatDV 折算 yaw）。
        auto aimYaw = [&](const Vec2& root, const Vec2& target, double curYaw, double maxStep) {
            const double dx = target.x - root.x, dy = target.y - root.y;
            if (std::hypot(dx, dy) < 6.0) return curYaw;
            const double targetYaw = std::atan2(dx, dy / kCatDV);
            const double diff = wrapPi(targetYaw - curYaw);
            return curYaw + std::clamp(diff, -maxStep, maxStep);
        };
        if (phase == PetPhase::Busy && !move.active) {
            // 忙碌状态：无 Move 时持续原地朝向工作区（屏幕）中心（含 Busy 空档与原地动作期间）
            const double curYaw = hasFrame ? frame.pose.root.yaw : kDockYawDefault;
            const Vec2 center{workDip.cx(), workDip.cy()};
            const double yaw = aimYaw(homeRoot, center, curYaw, 6.5 * dtSec);
            pointAlongNose(homeRoot, yaw);
        } else if (startleInject && phase == PetPhase::Idle && allowFunNow()) {
            c->pointerMove(startlePoint.x, startlePoint.y, now);
            startleInject = false;
        } else if (phase == PetPhase::Idle && hasCursor) {
            // Idle 状态：原地转向真实鼠标位置（只改变朝向，不跟随/不移动停靠点）
            const double curYaw = hasFrame ? frame.pose.root.yaw : kDockYawDefault;
            const double yaw = aimYaw(homeRoot, cursorDip, curYaw, 6.5 * dtSec);
            pointAlongNose(homeRoot, yaw);
        } else {
            // Sleep/Waking/OneShot：保持当前朝向
            const double curYaw = hasFrame ? frame.pose.root.yaw : kDockYawDefault;
            pointAlongNose(homeRoot, curYaw);
        }
    }

    // 桌面左键拖拽的扩展交互（拖文件推姿 / 缩放拔河 / 文本选择淡化）
    if (desktopLeftDown && phase == PetPhase::Idle && !leftDragging && !suppressDeskDrag && !headless) {
        if (hasCursor && len(cursorDip - deskDownDip) >= 4.0) {
            auto* cc = app.ctrl.get();
            if (cc) {
                if (isWindowMoveSizeActive() || isWindowResizeBorderOrigin(deskDownScr)) {
                    suppressDeskDrag = true;
                    resizeTugActive = true;
                    cc->setResizeTug(true);
                } else if (app.fadeOnTextSelect && isSystemTextCursor()) {
                    suppressDeskDrag = true;
                    textSelectingLocal = true;
                    app.textSelecting = true;
                } else if (isActiveFileDrag()) {
                    suppressDeskDrag = true;
                    filePushActive = true;
                    cc->grab(0.0, 0.0);
                } else if (app.yarnMode == YarnMode::Disabled) {
                    suppressDeskDrag = true;
                    filePushActive = true;
                    cc->grab(0.0, 0.0);
                }
            }
        }
    }

    applyFunAnimations(app, app.ctrl.get(), app.funAnimations);
}

// ---------------------------------------------------------------------------
// Per-frame bookkeeping (after ctrl->update)
// ---------------------------------------------------------------------------
inline void DockExtension::afterUpdate(App& app, const cat::CatController::FrameOut& p, double now, double dtSec) {
    (void)dtSec;
    frame = p;
    hasFrame = true;
    if (!active) return;
    auto* c = app.ctrl.get();
    if (!c) return;

    if (phase == PetPhase::Idle) {
        if (isSleepState(p.state) && !rightSpawned && !leftDragging) {
            enterSleep(app, now);
        }
    } else if (phase == PetPhase::Waking) {
        if (isWakeState(p.state)) wakingSawWake = true;
        if (wakingSawWake && !isWakeState(p.state)) {
            finishWake(app, now);
        }
    } else if (phase == PetPhase::Busy || phase == PetPhase::OneShot) {
        if (move.active) {
            // movement completion handled in beforeUpdate; nothing
        } else if (phase == PetPhase::Busy && currentAction >= 0) {
            const bool resting = isRestState(p.state);
            if (!busySawActive && !resting) busySawActive = true;
            if ((busySawActive && resting) || now - busyActionStartedAt >= 8000.0) {
                completeBusyAction(app, now);
            }
        } else if (phase == PetPhase::OneShot && oneShotId >= 0 && !move.active) {
            const bool resting = isRestState(p.state);
            if (!oneShotSawActive && !resting) oneShotSawActive = true;
            if ((oneShotSawActive && resting) || now - oneShotStartedAt >= 8000.0) {
                finishOneShot(app, now);
            }
        }
    }

    // 右键长按毛线球：代理到点 + 鼻尖 ≤34×scale + gait idle 才 grab
    if (rightSpawned && !rightGrabbed && rightProxyArrived) {
        const double scale = app.sizeVal / 100.0;
        const Vec2 ball{app.yarn.x, app.yarn.z * cat::YarnBall::SE - app.yarn.r * cat::YarnBall::CE};
        const bool proxyAtBall = len(proxy - ball) <= 0.05;
        const bool idleGait = isRestState(p.state);
        if (proxyAtBall && p.away <= 34.0 * scale && idleGait) {
            if (c->grab(24.65, 17.0 * scale * 0.9271838545667874)) {
                rightGrabbed = true;
                app.yarnGrabbed = true;
                yarnChaseMode = false;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// CLI
// ---------------------------------------------------------------------------
inline bool forwardCli(int argc, LPWSTR* argv, HINSTANCE hInst, int& exitCode) {
    if (argc < 2) return false;
    auto arg = [&](int i) -> std::wstring { return (i < argc && argv[i]) ? std::wstring(argv[i]) : std::wstring(); };
    const std::wstring a1 = arg(1);
    auto stripPrefix = [](std::wstring s) -> std::wstring {
        while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' ' || s.back() == L'\t')) s.pop_back();
        return s;
    };
    if (a1 == L"--dock-install" || a1 == L"--dock-uninstall") {
        const std::wstring what = stripPrefix(arg(2));
        const bool install = (a1 == L"--dock-install");
        if (what == L"qoder") {
            auto r = install ? state::qoderInstall(state::currentExePathW()) : state::qoderUninstall(state::currentExePathW());
            state::writeStdout(state::wideToUtf8(r.message) + "\n");
            exitCode = r.ok ? 0 : 1;
        } else if (what == L"dsh") {
            auto r = install ? state::dshInstall() : state::dshUninstall();
            state::writeStdout(state::wideToUtf8(r.message) + "\n");
            exitCode = r.ok ? 0 : 1;
        } else {
            state::writeStdout("usage: --dock-install|--dock-uninstall qoder|dsh\n");
            exitCode = 2;
        }
        return true;
    }
    if (a1 == L"--dock-hook") {
        if (stripPrefix(arg(2)) == L"qoder") state::runQoderHookFromStdin();
        exitCode = 0;
        return true;
    }
    if (a1 == L"--dock-status") {
        std::string out = "CatCursor-Native dock status\n";
        std::wstring pf = state::envW(L"CATCURSOR_DOCK_PREFS");
        if (pf.empty()) pf = state::exeDirectory() + L"\\dock_prefs.txt";
        DockPrefs pr = DockPrefs::load(pf, L"Software\\CatCursorDock", true);
        out += std::string("mode=") + appModeKey(pr.mode) + "\n";
        out += std::string("busyMoveRange=") + moveRangeKey(pr.busyMoveRange) + "\n";
        out += std::string("sleepAutoWake=") + (pr.sleepAutoWake ? "1" : "0") + "\n";
        out += std::string("hasDock=") + (pr.hasDock ? "1" : "0") + "\n";
        // 同步探测三源（--dock-status 为短生命周期诊断命令）
        bool op = false;
        try {
            state::OpenCodeAdapter oc([](state::OpenCodeService& svc) { return state::loadOpenCodeServiceFile(state::opencodeServicePath(), svc); }, state::winHttpGetDock);
            std::string detail;
            op = pr.opencodeEnabled && oc.poll(&detail);
            out += std::string("opencode=") + (op ? "busy" : "idle") + " (" + detail + ")\n";
        } catch (...) { out += "opencode=idle (exception)\n"; }
        bool qo = false;
        try {
            if (pr.qoderEnabled && state::qoderHooksCurrentlyInstalled(state::currentExePathW())) {
                state::QoderAdapter qa([]() { return state::readTextFileW(state::dataDirectory() + L"\\state\\qoder.json"); }, []() { return state::nowEpochMs(); });
                qo = qa.poll(nullptr);
            }
            out += std::string("qoder=") + (qo ? "busy" : "idle") + "\n";
        } catch (...) { out += "qoder=idle (exception)\n"; }
        bool ds = false;
        try {
            if (pr.dshEnabled && state::dshPluginCurrentlyInstalled()) {
                state::DshAdapter da([]() { return state::readDshStatusFiles(); }, []() { return state::nowEpochMs(); }, [](int pid) { return state::isProcessAlive(pid); });
                ds = da.poll(nullptr);
            }
            out += std::string("dsh=") + (ds ? "busy" : "idle") + "\n";
        } catch (...) { out += "dsh=idle (exception)\n"; }
        const bool sim = readSimBusyFlagFile();
        out += std::string("simulated=") + (sim ? "busy" : "idle") + "\n";
        out += std::string("aggregate=") + ((op || qo || ds || sim) ? "busy" : "idle") + "\n";
        state::writeStdout(out);
        exitCode = 0;
        return true;
    }
    if (a1 == L"--dock-simulate-busy") {
        const std::wstring v = stripPrefix(arg(2));
        const bool on = (v == L"1" || v == L"true" || v == L"busy" || v == L"on");
        state::writeTextFileAtomicW(state::simulateBusyFilePath(), on ? "1\n" : "0\n");
        state::writeStdout(on ? "simulated busy = 1\n" : "simulated busy = 0\n");
        exitCode = 0;
        return true;
    }
    if (a1 == L"--dock-self-test") {
        exitCode = runDockSelfTest(hInst);
        return true;
    }
    if (a1 == L"--dock-bench") {
        int sec = 4;
        if (argc >= 3) { try { sec = std::max(1, std::stoi(arg(2))); } catch (...) { sec = 4; } }
        exitCode = runDockBench(hInst, sec);
        return true;
    }
    return false;
}


inline bool renderDockMenuPreviews(cat::LiquidGlassMenu& menu, cat::LiquidGlassMenu::State st,
                                   const cat::LiquidGlassMenu::CmdIds& ids, const std::wstring& outDir) {
    CreateDirectoryW(outDir.c_str(), nullptr);
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    bool ok = true;
    st.opacityPct = 100;
    st.isEnglish = false;
    st.appMode = 0;
    st.busyMoveRange = 1;
    st.sleepAutoWake = true;
    auto save = [&](const wchar_t* name) {
        if (!savePremulBgraAsPng(outDir + L"\\" + name, px.data(), w, h, false)) ok = false;
    };
    if (!menu.renderPreview(st, ids, 1.5, true, px, w, h, 8)) ok = false; else save(L"menu_dock_mode_zh.png");
    if (!menu.renderPreview(st, ids, 1.5, true, px, w, h, 9)) ok = false; else save(L"menu_dock_integrations_zh.png");
    if (!menu.renderPreview(st, ids, 1.5, true, px, w, h, 4)) ok = false; else save(L"menu_dock_settings_zh.png");
    st.isEnglish = true;
    if (!menu.renderPreview(st, ids, 1.5, false, px, w, h, 4)) ok = false; else save(L"menu_dock_settings_en.png");
    return ok;
}

} // namespace dock
} // namespace cat

bool App::ensureGuard() {
    if (guardProc) return true;
    const DWORD selfPid = GetCurrentProcessId();
    const std::wstring evName = activeEventName(selfPid);
    HANDLE hReady = CreateEventW(nullptr, TRUE, FALSE, (evName + L".Ready").c_str());
    if (!hReady) return false;
    std::wstring cmd = L"\"" + getExePath() + L"\" --guard " + std::to_wstring(selfPid);
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(hReady);
        return false;
    }
    CloseHandle(pi.hThread);
    guardProc = pi.hProcess;
    if (WaitForSingleObject(hReady, 5000) != WAIT_OBJECT_0) {
        TerminateProcess(guardProc, 1);
        CloseHandle(guardProc);
        guardProc = nullptr;
        CloseHandle(hReady);
        return false;
    }
    CloseHandle(hReady);
    if (!guardWaitThread) {
        guardWaitThread = CreateThread(nullptr, 0, guardWatcherProc, this, 0, nullptr);
    }
    return true;
}
