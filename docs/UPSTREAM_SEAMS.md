# 上游接缝清单（dock-core）

> 基线：上游 `Nemo-TuTu/CatCursor-Native` `9c205fa`（v1.1.6）。
> 原则：重逻辑全部在 `src/dock/`（纯头文件），上游文件只保留少量集中接缝；动画/渲染/物理/构建脚本/上游 workflow 零改动。
> 行号对应本分支当前文件，上游合并后可能小幅漂移，搜索特征即可。

## 0. 零改动文件

`src/cat_clips.h`、`src/cat_rig.h`、`src/cat_pose.h`、`src/canvas2d.h`、`src/yarn.h`、`src/laser.h`、`src/app_version.h`、`src/resource.rc`、`build.ps1`、`build_mac.sh`、`.github/workflows/release.yml`。

## 1. `src/main.cpp`（约 140 行接缝：104 增 / 36 删，符合 §5.2 80–140 预算；分散在 11 处）

| 位置（当前行） | 接缝 | 原因 |
| --- | --- | --- |
| 22 | `#include "dock/extension.h"` | 扩展头文件（纯头文件，无需改 build.ps1） |
| ~781 | 关闭匿名命名空间后再定义 `struct App* g_app` / `struct App` | 让 `DockExtension` 的 `App&` 签名与 `App` 为同一全局类型（扩展头只能前置声明 `::App`） |
| 835 | `cat::dock::DockExtension ext;` | `App` 持有扩展实例 |
| 1280 | `App::applyCursor` 顶部 `if (ext.isDockMode()) return true;` | 停靠模式永不替换/隐藏/贴图系统光标（跟随模式原样） |
| 1431–1433 | `getTrayMenuState()` 填 `st.appMode / sleepAutoWake / busyMoveRange` | 菜单选中态与扩展配置同步 |
| 1528 | `IDM_FUN_ANIMS` 改为 `ext.applyFunAnimations(...)` | 扩展按阶段控制有效 funAnims（Busy/Sleep 强制 false、Idle 恢复用户设置），菜单切换时同步 |
| 1567–1584 | `handleCommand()` 新增 12 个 IDM 命令转交 `ext` | 模式/集成/范围/自然醒菜单命令 |
| 84–95（IDM 常量块） | 新增 `IDM_MODE_DOCK=1060` … `IDM_RANK_FULL=1071` | 菜单命令 ID |
| 1394–1411（makeTrayCmdIds） | `CmdIds` 新增 12 项 | 交给 `LiquidGlassMenu` |
| 1714–1719 | `App::updateMonitorFor()` 顶部用 `ext.preferMonitorPoint()` 覆盖 `pt` | 停靠模式下 App 的显示器/DPI/工作区始终跟踪停靠点所在显示器（不跟着真实鼠标换屏） |
| 1765–1771（ensureGuard）、2563–2569（inl 引入位置） | `App::ensureGuard()` 抽出自启动 guard 逻辑；struct 后 include `dock/extension.inl`、`dock/selftest.h`、`dock/bench.h` | 启动时停靠模式不拉 guard；用户切到跟随光标时按需拉起 guard + 恢复光标 |
| 1808 | `ensureController()` 内 `ctrl->setFunAnimations(funAnimations)` 保留 | 仅跟随模式/自测的 ensureController 使用（停靠模式由扩展自建控制器） |
| 1984–1988 | `handleMouseEvents()` 循环内托盘菜单处理后：停靠模式交 `ext.onMouseEvent(...)` 并 `continue` | 拦截真实鼠标输入，不走上游 yarn/file/press 路径 |
| 2039 | `pollPointer()` 顶部：停靠模式交 `ext.pollPointer(*this, pt, now)` 并 return | 停靠模式不把真实光标喂给控制器跟随；真实光标只用于命中/右键球/边缘彩蛋 |
| 2184 | `renderFrame()`：`ctrl->setFunAnimations(funAnimations)` → `ext.applyFunAnimations(...)` | 有效 funAnims 分级（Idle 用户设置；Sleep/Wake/Busy/宿主动作 false） |
| 2201 / 2204 | `renderFrame()`：`ctrl->update` 前 `ext.beforeUpdate(*this, now, dt)`，后 `ext.afterUpdate(*this, p, now, dt)` | 扩展驱动合成指针/scroll/阶段状态机/动作调度/右键毛线球 |
| 2210 | 趴边判定：停靠模式用 `ext.edgePerchWanted(*this)` 替换 nearBottomTaskbar | 停靠点靠近任务栏下沿即趴边（不依赖真实鼠标位置） |
| 2236 | WallStretch 边缘判定：停靠模式用 `ext.dockWallSide(*this, p)` 覆盖 wallSide | 真实指针在屏幕最左/右外缘停留约 1.25s 触发原版边缘彩蛋（停靠猫原地做动作） |
| 2360–2369 | 毛线球渲染：`if (!yarnGrabbed && !ext.yarnChaseHeld())` 才自动 grab；`if (yarnGrabbed)` 才 carry | 右键长按/Busy yarn 追球阶段由扩展控制球位置与 grab 时机；跟随模式与原版完全一致 |
| ~2268 / ~2333 | 停靠模式跳过 80ms 文字/IME 自动淡出检测并复位 `typingActive/textHover/textSelecting/activeIme`；`contextAlpha` 停靠模式固定 255 | 停靠模式不因打字/文本/IME 自动改透明度；仅保留用户全局透明度；跟随模式原样 |
| 2663 | `App::ensureGuard()` 定义（原 `wWinMain` 内联块抽出） | 供启动（跟随模式）与运行时切到跟随模式复用 |
| 3073（`runRenderMenu` 末尾） | 一行调用 `cat::dock::renderDockMenuPreviews(...)` 追加 4 张扩展菜单预览（定义在 extension.inl） | 菜单可视化回归；不影响原 5 张预览与返回码 |
| 4252–4258 | `wWinMain` 参数解析前 `cat::dock::forwardCli(...)` | 转发 `--dock-install/uninstall/hook/status/simulate-busy/self-test/bench`，不干扰上游参数 |
| 4305 | `app.loadPrefs()` 后 `app.ext.load(app);` | 读取 `dock_prefs.txt` 决定默认 dock/follow |
| 4338–4347 | guard 启动块改为 `if (!app.ext.isDockMode()) app.ensureGuard();` | 停靠模式不拉 guard；跟随模式保持上游 |
| 4378 附近 | installMouseHook 失败清理对 `guardProc` 判空 | 停靠模式下 `guardProc` 为空 |
| 4431 | 退出清理加入 `app.ext.shutdown(app)` | 停止状态源轮询线程并清理毛线球 |

## 2. `src/tray_menu.h`（约 100 行，仅新增菜单）

| 位置（当前行） | 接缝 | 原因 |
| --- | --- | --- |
| 53–55 | `State` 新增 `appMode / sleepAutoWake / busyMoveRange` | 模式与范围 Radio/自然醒 Toggle 选中态 |
| 76–79 | `CmdIds` 新增 12 个字段 | 新增菜单项命令 ID |
| 903–908 | `buildMainLayout`: 「设置」后新增「模式」（subIdx 8）、「集成」（subIdx 9）两行 | 主菜单仅新增两个子菜单；原菜单顺序/分组不变 |
| 930 | 设置子菜单宽 300/264（原 236/210） | 容纳新增的较长中文项，不改变风格 |
| 975–980 | `subIdx == 4` 设置子菜单追加：停靠模式小节（Header + 4 个忙碌移动范围 Radio，分组 9）+ 睡眠自然醒 Toggle（val 7） | 菜单新增项 |
| 993–1029 | `buildSubLayout` 新增 `subIdx == 8`（模式 Radio）与 `subIdx == 9`（集成 5 个 Action + 两条分隔线） | 新增子菜单 |
| 1417–1430 | `isRowActive` 新增 Toggle case 7、Radio 分组 8/9 | 选中态显示 |

## 3. `src/cat_controller.h`（约 60 行，仅公开小入口）

| 位置（当前行） | 接缝 | 原因 |
| --- | --- | --- |
| 217–228 | `void setSleepAfter(double seconds)`、`void setExternalFacing(bool)`、`void setFrozenRoot(bool)` + 成员 `sleepAfter_/externalFacing_/frozenRoot_` | 睡眠阈值；停靠模式关闭上游 Idle 自动转 rest yaw；原地转向时冻结根位置防漂移。跟随模式默认 false 保持原版 |
| 394–401 | `void triggerWallStretch(int side)` | 停靠模式 Busy/special Move 需要指定随机左(-1)/右(+1)外缘并进入 WallStretch |
| 626 | `XA_ > 2.2` → `XA_ > sleepAfter_` | 使用新成员 |
| ~686–700 | 3 处 Idle 自动 rest-yaw `Z_` 触发前加 `!externalFacing_` | 防止上游自动转回首选的 rest yaw 与 Idle 朝鼠标 / Busy 朝屏幕中心冲突 |
| ~1730–1795 | `stepMove` 中 `frozenRoot_` 跳过根位移/Z_ 对位/settle 对位 | 停靠模式原地转向不移动停靠点；Move/右键球/拖动时由扩展临时置 false |
| ~2120 | 成员默认值 `sleepAfter_=2.2，externalFacing_=false，frozenRoot_=false` | 默认值保持原版 |

## 4. 根 README

`README.md`、`README_EN.md` 顶部增加停靠模式扩展说明，保留上游原文、MIT 许可与致谢。

## 5. 新增文件（不改上游代码）

- `src/dock/extension.h` / `extension.inl`：`DockExtension` 生命周期、模式、输入路由、阶段状态机、合成指针、status/installs/CLI。
- `src/dock/prefs.h`：`dock_prefs.txt` + HKCU 备份（`Software\CatCursorDock\DockPrefs`）。
- `src/dock/dock.h`：工作区/锚点/安全矩形/目标矩形/鼻尖偏移/显示器工具。
- `src/dock/behavior.h`：RNG、16 项池与洗牌袋、范围/速度/walk 步态校准/超时公式、目标与圆内曲线采样、睡眠与点击规则。
- `src/dock/move_driver.h`：四点三次贝塞尔/直线、MovePlan、MoveDriver 状态机。
- `src/dock/state/{aggregator,opencode_source,qoder_source,dsh_source}.h`、`json.h`、`dsh_plugin.inc`、`util.h`：状态源/安装器/JSON/环境路径（全部 inline 纯头文件）。
- `src/dock/selftest.h`：`--dock-self-test`（当前 433 项断言，覆盖拖动优先级/朝向/睡眠唤醒/Busy/Move/右键毛线球/状态源）。
- `src/dock/bench.h`：`--dock-bench`。
- `.github/workflows/dock-release.yml`、`docs/*`。

## 6. 上游合并建议

1. `git fetch upstream && git merge upstream/main`。
2. 预期冲突仅集中在：`src/main.cpp` 的 `App` 成员/`handleCommand`/`renderFrame`/`pollPointer`/`handleMouseEvents`/`wWinMain` 尾部、`src/tray_menu.h` 新增块、`src/cat_controller.h` 的 `sleepAfter_`/`triggerWallStretch`、根 README。
3. 动画/渲染/物理文件应无冲突；`build.ps1`、上游 `release.yml` 不改。
4. 合并后跑 `--self-test`（上游）与 `--dock-self-test`，并同步更新本文件行号。

演练记录（2026-12-31）：`git fetch upstream` 成功，`upstream/main` 仍为 `9c205fa`（基线即当前分支祖先）；`git merge upstream/main` 返回 `Already up to date`，无冲突。待上游有新提交后按上述步骤复验；基线文件改动仍仅限本文件第 1–3 节列出的接缝。
