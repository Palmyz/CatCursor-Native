#pragma once

// CatCursor-Native · 停靠模式扩展总入口（DockExtension）
// 所有重逻辑在 src/dock/；main.cpp 只保留少量集中接缝并 include 本头 + extension.inl。

#include "prefs.h"
#include "dock.h"
#include "behavior.h"
#include "move_driver.h"
#include "state/aggregator.h"
#include "state/opencode_source.h"
#include "state/qoder_source.h"
#include "state/dsh_source.h"
#include <memory>

struct App; // defined in main.cpp (anonymous namespace)

namespace cat {
namespace dock {

enum class PetPhase : int { Idle = 0, Sleep, Waking, Busy, OneShot };

struct DockExtension {
    // ---------- mode / prefs ----------
    bool loaded = false;
    bool active = false;            // true = dock mode; false = upstream follow mode
    bool isDockMode() const { return active; }
    Rng rng;
    DockPrefs prefs;
    std::wstring prefsFile;
    bool persistRegistry = true;    // tests can disable HKCU backup
    bool headless = false;          // selftest: skip real OS polling/cursor hooks

    // ---------- geometry / controller ----------
    DockGeometry geom;
    RectD workDip;
    Vec2 homeRoot{};
    Vec2 homeNorm{1.0, 1.0};
    std::wstring monitorDevice;
    bool homeSet = false;
    bool dragOverrideMonitor = false;
    int cachedSize = -1;
    double cachedViewW = 0.0, cachedViewH = 0.0, cachedDpi = 0.0;
    RECT cachedWork{}, cachedMon{};
    bool hasCachedMetrics = false;
    void* lastCtrlPtr = nullptr;
    double lastGeometryCheck = -1e9;

    // ---------- phase state ----------
    PetPhase phase = PetPhase::Idle;
    double phaseAt = 0.0;
    // sleep / wake
    bool naturalScheduled = false;
    double naturalWakeAt = 0.0;
    double sleepEnteredAt = 0.0;
    bool wakeToBusy = false;
    double wakeStart = 0.0;
    bool wakingSawWake = false;
    double nextBigStretchAt = 0.0;
    // busy
    BusyBag bag;
    int currentAction = -1;         // PoolId while Busy action in progress
    bool currentIsMove = false;
    bool busySawActive = false;
    double busyActionStartedAt = 0.0;
    double busyNextAt = 0.0;
    double busyOrientUntil = 0.0;
    bool busyExitPending = false;
    bool rawBusyPrev = false;
    double busyFalseSince = 0.0;
    double busyGraceSec = petcore::kDefaultBusyGraceSec;
    // oneshot (cat click random)
    int oneShotId = -1;
    int oneShotClip = -1;
    bool oneShotIsMove = false;
    bool oneShotSawActive = false;
    double oneShotStartedAt = 0.0;
    int lastClickRandom = -1;
    // move
    MoveDriver move;
    MoveKind moveKind = MoveKind::Walk;
    // yarn session (shared by Busy yarn + right-hold)
    bool yarnChaseMode = false;     // held by extension chasing; App renderer must not auto-grab/carry
    bool moveYarnSpawned = false;
    // right button / right-hold yarn
    bool rightDown = false;
    bool rightSpawned = false;
    bool rightGrabbed = false;
    bool rightProxyArrived = false;
    bool rightDownOnCat = false;
    double rightDownAt = 0.0;
    POINT rightDownScr{};
    YarnProxyChaser proxyChaser;
    // left button / drag
    bool leftDown = false;
    bool leftOnCat = false;
    bool leftDragging = false;
    double leftDownAt = 0.0;
    POINT leftDownScr{};
    Vec2 leftDownDip{};
    Vec2 dragGrabOffset{};
    bool desktopLeftDown = false;
    double desktopDownAt = 0.0;
    POINT deskDownScr{};
    Vec2 deskDownDip{};
    bool suppressDeskDrag = false;
    bool filePushActive = false;
    bool resizeTugActive = false;
    bool textSelectingLocal = false;
    // cursor / frame
    Vec2 cursorDip{};
    bool hasCursor = false;
    POINT lastCursorScr{};
    cat::CatController::FrameOut frame{};
    bool hasFrame = false;
    bool prevCtrlCopyDown = false;
    bool prevCtrlPasteDown = false;
    // Polling fallback for mouse buttons (GetAsyncKeyState) when WH_MOUSE_LL delivers nothing
    bool pollLeftDown = false;
    bool pollRightDown = false;
    bool pollMiddleDown = false;
    double lastHookBtnAt[3] = {-1e9, -1e9, -1e9};
    bool pollSynth = false;
    // 只有本次按住期间确实从 GetAsyncKeyState 观察到过"按下"，才允许用其上升/下降沿补抬起，
    // 避免某些驱动/注入下 GetAsyncKeyState 恒为 0 时把刚按下的拖动瞬间取消（同上游 dragSeenAsyncDown 思路）。
    bool leftPollSeenDown = false;
    bool rightPollSeenDown = false;
    // startle injection (one frame synthetic head poke)
    bool startleInject = false;
    Vec2 startlePoint{};
    Vec2 prevRealCursor{};
    bool hasPrevRealCursor = false;
    double prevRealCursorAt = 0.0;
    // funAnims latest user setting
    bool userFun = true;
    bool lastFunApplied = false;
    // status sources
    state::StatusAggregator agg;
    std::unique_ptr<state::OpenCodeAdapter> opencode;
    std::unique_ptr<state::QoderAdapter> qoder;
    std::unique_ptr<state::DshAdapter> dsh;
    std::unique_ptr<state::DockPoller> poller;
    bool pollersStarted = false;
    bool simBusy = false;
    double lastSimPoll = -1e9;
    double lastOpenCodePoll = -1e9;
    int pollTick = 0;
    std::atomic<bool> forceOpencodeNow{false};
    double lastBusyWanted = false;
    std::wstring lastMessage;
    std::atomic<bool> srcOpencode{true};
    std::atomic<bool> srcQoder{true};
    std::atomic<bool> srcDsh{true};

    // ---------- lifecycle / seams (implemented in extension.inl) ----------
    void load(App& app, const std::wstring* prefsPathOverride = nullptr);
    void savePrefs(App& app);
    void shutdown(App& app);
    void applyFunAnimations(App& app, cat::CatController* c, bool userFunAnimations);
    bool preferMonitorPoint(App& app, POINT pt, POINT& out) const;
    void pollPointer(App& app, POINT pt, double now);
    void onMouseEvent(App& app, UINT msg, POINT pt, int delta, double now);
    void beforeUpdate(App& app, double now, double dtSec);
    void afterUpdate(App& app, const cat::CatController::FrameOut& p, double now, double dtSec);
    bool yarnChaseHeld() const { return yarnChaseMode; }
    bool blocksCursor() const { return active; }
    bool edgePerchWanted(App& app) const;
    int dockWallSide(App& app, const cat::CatController::FrameOut& p) const;

    // ---------- menu commands ----------
    int appModeIndex() const { return active ? 0 : 1; }
    int busyMoveRangeIndex() const { return static_cast<int>(prefs.busyMoveRange); }
    bool sleepAutoWakeSetting() const { return prefs.sleepAutoWake; }
    void setMode(App& app, AppMode mode, double now);
    void setBusyMoveRange(App& app, MoveRange range);
    void toggleSleepAutoWake(App& app);
    void installQoder(App& app, bool install);
    void installDsh(App& app, bool install);
    void refreshStatus(App& app, bool userRequested);
    std::string statusReport(App& app);

    // ---------- internal ----------
    void ensureReady(App& app, double now);
    bool geometryDirty(App& app) const;
    void recomputeGeometry(App& app, double now);
    void resetControllerAtHome(App& app, double now);
    void resetTransientState(App& app);
    void cancelExtensionYarn(App& app);
    void startPollers(App& app);
    void stopPollers();
    void pollSourcesOnce();
    void updateCursorDip(App& app, POINT pt, double now, bool updateRealMotion);
    bool canIdleInteract(App& app) const;
    bool allowFunNow() const;
    Vec2 restPointerFor(App& app) const;
    Vec2 currentNose(App& app) const;
    bool hitCat(App& app, POINT pt) const;
    void handleCatClick(App& app, double now);
    void beginLeftDragIfMoved(App& app, double now);
    void finishLeftDrag(App& app, double now);
    void startOneShotAction(App& app, int poolId, double now);
    void finishOneShot(App& app, double now);
    void startBusyAction(App& app, int poolId, double now);
    void completeBusyAction(App& app, double now);
    void enterBusy(App& app, double now);
    void exitBusy(App& app, double now);
    void enterSleep(App& app, double now);
    void startWake(App& app, bool toBusy, double now);
    void finishWake(App& app, double now);
    void startRightYarn(App& app, double now);
    void releaseRightYarn(App& app, double now);
    void spawnYarnBall(App& app, Vec2 center, double now);
    void startMoveAction(App& app, MoveKind kind, Vec2 target, int wallSide, double now);
    void chooseAndStartMove(App& app, MoveKind kind, bool busyAction, double now);
    void abortRightHold(App& app, double now);
};

// CLI forwarding for --dock-* (returns true if handled; exitCode holds result).
bool forwardCli(int argc, LPWSTR* argv, HINSTANCE hInst, int& exitCode);

// Selftest / bench entry points (defined in selftest.h / bench.h, declared here for CLI).
int runDockSelfTest(HINSTANCE hInst);
int runDockBench(HINSTANCE hInst, int seconds);

} // namespace dock
} // namespace cat
