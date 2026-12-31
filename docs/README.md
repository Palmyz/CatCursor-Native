# CatCursor-Native · 停靠模式扩展（dock-core）使用与维护说明

本仓库是 [Nemo-TuTu/CatCursor-Native](https://github.com/Nemo-TuTu/CatCursor-Native) v1.1.6（`9c205fa`）的 fork，在保留原版全部能力的基础上新增默认 **停靠模式**：

- **停靠模式（默认，`mode=dock`）**：猫固定在停靠点（默认主显示器工作区右下角），不替换系统光标、不跟随鼠标；空闲时保留原版原地交互与彩蛋，60s 长空闲进入睡眠，随机 60–600s 自然醒；状态源（opencode / qoder / dsh）忙时进入 Busy 动作循环（16 项池，含 4 点三次贝塞尔曲线移动与回程）；点击猫身随机播一个动作；右键短按出爪、长按 0.25s 出毛线球追逐并可在松手后把当前位置存为新停靠点。
- **跟随光标（`mode=follow`）**：完全上游原版行为，可在托盘菜单随时切换。

> 规格与验收细节见 `docs/IMPLEMENTATION_TASKS.md`；动作触发详表见 `docs/ACTIONS.md`；上游改动点见 `docs/UPSTREAM_SEAMS.md`。

## 1. 日常使用

- 启动后默认停靠模式；系统光标保持原生；猫停在右下角。
- **拖动**：左键按住猫身移动 ≥4 DIP，拖动停靠点，松手保存到 `dock_prefs.txt`（重启保留）。
- **点击猫身**：Idle 时随机播放 16 项 Busy 池中的一个一次性动作；睡眠中点击 → 完整 Wake 2.8s；Busy 中或 Move 进行中点击忽略；其他正在播放的动作会被立即取消并换新动作。
- **桌面交互（仅 Idle）**：左/右/中键 → 出左/右/双爪；650ms 三连击 → meow；滚轮 → 原地 roll；系统忙光标 → loading；复制/粘贴 → 纸条；拖文件或「仅推爪」模式拖动 → 推姿；拖窗口边框 → 拔河；快速戳猫头 → 惊吓；停靠点靠近任务栏下沿 → 趴边；真实指针停在屏幕最左/右外缘约 1.25s → WallStretch；安静约 1s 自动 sit；长空闲 60s → lieDown→sleep。
- **右键**：短按 <0.25s → `pawRight`；按住 ≥0.25s → 在按下点放毛线球，按住时球跟随指针（夹在工作区目标范围内），猫以合成指针代理追逐（真实 walk→run 步态），到点+鼻尖距离 ≤34×scale+idle 才 grab 抱球（stretch）；松开立即 drop 抛出淡出 0.9s，猫停在当前位置并保存为新停靠点。
- **睡眠**：屏蔽其他所有交互；唤醒方式 = 点击猫身 / 状态源变忙 / 自然醒（60–600s 随机，可在菜单关闭）。唤醒统一完整 Wake 2.8s；回 Idle 且开启彩蛋时冷却 16s 接 BigStretch；被状态源忙唤醒则直接进 Busy 不接 BigStretch。
- **菜单（复用上游右托盘菜单）**：
  - 主菜单新增「模式」：停靠模式（默认）/ 跟随光标。
  - 主菜单新增「集成」：安装/卸载 qoder hook、安装/卸载 dsh 插件、立即刷新状态。
  - 原「设置」新增：忙碌移动范围（小 / 中（默认）/ 大 / 全屏）与「睡眠自然醒（1–10 分钟随机）」开关。
  - 其他原版菜单/设置不变；切换后立即生效并持久化到 `dock_prefs.txt`。

## 2. 忙碌移动范围

| 档位 | 最大半径 R（DIP，`M=min(workW,workH)`） | 1080p 100%（1920×1040）|
| --- | --- | --- |
| 小 | `min(260, 0.25M)` | 260 |
| 中（默认） | `min(480, 0.45M)` | 468 |
| 大 | `0.70M` | 728 |
| 全屏 | 当前显示器工作区任意可达点（`targetRect`） | 最远约 1900 DIP |

- 最小目标距离 `L_min=min(140,0.6R)`；`PounceWiggle` 至少 `max(L_min,180)`（R 不足取 0.75R）；`WallStretch` 不受 R 限制（50/50 随机左/右外缘）。
- 去程 4 点三次贝塞尔：`P0` 固定、`P3` 随机目标；`P1/P2` 在“以 P0–P3 为直径的圆 ∩ 屏幕安全矩形（工作区四周留 90×scale）内”采样：`x1∈[0.08,0.28]L`、`x2∈[0.72,0.92]L`、`|y|=t·√(x(L−x))·L`、`t∈[0.60,1.00]`、符号独立随机；越界整组重采最多 200 次（80 次后逐步缩 t 至 0.3）。整条曲线在凸包内不出安全区。
- 回程独立随机 `walk/run/roll` 走直线回停靠点；到点残余 ≤2 DIP（Settle 平滑修正，超时重建控制器）。
- 速度：`walk` 名义 110–140（实际指针速度按切线方向做步态校准保持 walk 状态：水平约 131、垂直约 68 DIP/s）；`run` `clamp(L/2,205,capRun)` cap=230/230/320/440；`roll` `clamp(L/2,160,capRoll)` cap=230/230/260/280（到点前 0.35s 停 scroll）；`yarn` 同 run；`PounceWiggle` 0.68s 蓄力后 Native `startDash`；`WallStretch` run 公式最低 205。
- 安全超时 `2×(T_out+T_ret) + 固定段 + 5s`，不设固定 15/20s 限制，全屏 walk 长距离（30s+）不会误超时；超时强制回停靠并写 `dock_events.log`（`CATCURSOR_DOCK_EVENTS` 可覆盖）。
- `WallStretch` 目标为显示器物理左/右外缘（`x=6` 或 `viewW−6`，50/50）；P1/P2 仍在安全矩形，整条曲线仍在显示器内。
- 合成指针单帧 ≤145 DIP（PounceWiggle 蓄力时指针一次性放到目标点并保持，不逐帧喂远点）。

## 3. 状态源与安装

三个来源全部可选，不安装任何来源也正常使用（仅 Idle + 本地彩蛋）：

| 来源 | 安装/卸载 | 状态位置 |
| --- | --- | --- |
| opencode | 无需安装；读取本地服务文件 | `%USERPROFILE%\.local\state\opencode\service.json`（`CATCURSOR_DOCK_OPENCODE_SERVICE` 可覆盖）；后台线程约 1s GET `{url}/api/session/active`（HTTP Basic 用户 `opencode`，仅回环 `http://127.0.0.1`），`data` 非空对象=忙 |
| qoder | 菜单「集成」或 CLI `--dock-install qoder` / `--dock-uninstall qoder`（幂等；安装备份 `settings.json.catcursor-dock.bak`，卸载优先还原备份并清状态文件） | `%USERPROFILE%\.qoder\settings.json`（`CATCURSOR_DOCK_QODER_DIR` 可覆盖）；hooks 调 `"<exe>" --dock-hook qoder`，状态写 `%CATCURSOR_DOCK_DATA_DIR%\state\qoder.json`（`CATCURSOR_DOCK_DATA_DIR` 覆盖，否则 `%LOCALAPPDATA%\CatCursorDock\state`）；TTL 30min，等待状态不算忙；仅全部事件已安装时读取 |
| dsh | 菜单「集成」或 CLI `--dock-install dsh` / `--dock-uninstall dsh`（写入插件与受管块并备份 `cordis.patch.yml.catcursor-dock.bak`；卸载优先还原备份并清理插件/残留心跳） | `%USERPROFILE%\.dsh`（`CATCURSOR_DOCK_DSH_DIR` / `DSH_HOME` 覆盖）；插件 `catcursor-dock-status.mjs`（环境变量 `CATCURSOR_DOCK_DSH_DIR`、`CATCURSOR_DOCK_DSH_RUN_DIR`）；心跳 `run/status-*.json`，PID 存活且 5s 内有效 |
| simulated（演示/测试） | `--dock-simulate-busy 1` / `0` | exe 同目录 `dock_sim_busy.txt` 或 `CATCURSOR_DOCK_SIM_FILE`；主线程 250ms 读取 |

- 聚合：任一启用来源忙即忙；失败/超时/损坏文件按不忙；退出 Busy 有 3s 宽限，上升沿立即。
- 菜单「立即刷新状态」/ `--dock-status` 可即时探测；后台线程随退出干净回收。

## 4. 配置 `dock_prefs.txt`

位置：exe 同目录 `dock_prefs.txt`（`CATCURSOR_DOCK_PREFS` 可覆盖），同时备份到 `HKCU\Software\CatCursorDock` 的 `DockPrefs`（REG_SZ）。上游 `preferences.txt` / `HKCU\Software\CatCursor` 格式与逻辑不动。读取优先级：文件 > HKCU 备份 > 默认值。

```ini
version=1
mode=dock                 # dock | follow
sleepAutoWake=1           # 0/1
busyMoveRange=medium      # small | medium | large | fullscreen
sleepAfterSec=60          # 内部默认（自测可改小加速）
sleepWakeMinSec=60
sleepWakeMaxSec=600
busyGapSec=3
busyOrientSec=0.6
hasDock=0                 # 拖动后变 1
dockMonitor=\\.\DISPLAY1  # 停靠显示器设备名
dockX=1                   # 工作区归一化坐标 [0,1]
dockY=1
opencodeEnabled=1
qoderEnabled=1
dshEnabled=1
```

## 5. 命令行（`--dock-*`）

| 命令 | 说明 |
| --- | --- |
| `--dock-install qoder\|dsh` / `--dock-uninstall qoder\|dsh` | 幂等安装/卸载，打印结果，返回 0/1；`CATCURSOR_DOCK_QODER_DIR` / `CATCURSOR_DOCK_DSH_DIR` 可指向隔离目录 |
| `--dock-hook qoder` | qoder hook 事件入口：stdin 读事件 JSON，加锁原子更新状态文件；任何异常静默返回 0 |
| `--dock-status` | 打印当前模式/配置/三源与模拟源/聚合结果/安装状态 |
| `--dock-simulate-busy 0\|1` | 写/清模拟忙标志文件（运行中的程序 250ms 内响应） |
| `--dock-self-test` | 全量停靠扩展自测（当前 371 项），写 `dock_test.log`（或 `CATCURSOR_DOCK_TEST_LOG`），返回 0/1 |
| `--dock-bench [秒]` | 停靠模式 Busy 帧耗时/内存/CPU 基准，写 `dock_bench.log`（或 `CATCURSOR_DOCK_BENCH`） |

上游参数 `--restore`、`--guard`、`--self-test`、`--render-samples`、`--render-cursors`、`--render-menu`、`--bench` 保持原样。

## 6. 构建与测试

### 正式构建（MSVC，与上游一致）

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
.\CatCursor.exe --self-test          # 上游回归（写 test.log）
.\CatCursor.exe --dock-self-test     # 停靠扩展全量自测（写 dock_test.log）
.\CatCursor.exe --dock-bench 4       # 写 dock_bench.log
```

- `build.ps1` 不修改；所有扩展是 `src/dock/` 纯头文件，由 `src/main.cpp` include。
- CI：`.github/workflows/dock-release.yml`（push/PR 构建 + 两套自测 + 打包 `CatCursor-Native-Windows-x64.zip`；`dock-v*` tag 发 Release）。上游 `release.yml` 不动。

### 本地 MinGW 交叉检查（可选，仅开发验证）

本开发机没有 MSVC/vswhere，内网环境用 MinGW g++ 16.2 做了等价验证（临时 shim 仅解决 `std::ifstream` 宽路径，不进入仓库）：

```bash
# 生成 build/mingw/CatCursor.exe 后：
./build/mingw/CatCursor.exe --dock-self-test   # 371 passed, 0 failed
./build/mingw/CatCursor.exe --dock-bench 2
```

> 注意：本机受限令牌拒绝写 `HKCU`（`RegCreateKeyExW` 返回 ERROR_ACCESS_DENIED），上游 `--self-test` 的 `prefs_ok` 在本地 MinGW 构建会为 false（其余项全绿）；正常 Windows 用户权限/MSVC CI 下通过。`--dock-self-test` 的 HKCU 备份子项在受限环境会自动跳过并保留文件/序列化/解析覆盖。

### 性能基线（同机 MinGW 构建，2 秒）

| 项目 | 上游 `--bench 2` | 停靠 `--dock-bench 2`（全程 Busy） |
| --- | --- | --- |
| avg | 1.86 ms/帧 | 1.50 ms/帧 |
| p50 / p95 | 1.75 / 2.90 ms | 1.36 / 2.28 ms |
| private / working set | 7.9 MB / 6.4 MB | 8.0 MB / 5.7 MB（trim 后） |

（`--dock-bench` 全程 Busy 调度；停靠模式空闲/睡眠仍走上游 30Hz `motionTier` 档。正式数据以 MSVC CI 为准，目标与基线同量级。）

## 7. 代码结构

```
src/dock/
├─ extension.h / extension.inl   DockExtension：生命周期/模式/输入路由/阶段状态机/CLI
├─ prefs.h                       dock_prefs.txt + HKCU 备份
├─ dock.h                        停靠几何（工作区/锚点边界/安全矩形/目标矩形/鼻尖偏移/显示器）
├─ behavior.h                    RNG/Busy 洗牌袋/范围速度公式/walk 步态校准/目标与圆内曲线采样
├─ move_driver.h                 Bezier4/MovePlan/MoveDriver（6 项 Move + 回程/Settle）
├─ state/                        aggregator + opencode/qoder/dsh 源 + json + dsh_plugin.inc + util
├─ selftest.h                    --dock-self-test（371 断言）
└─ bench.h                       --dock-bench
```

## 8. 已知限制与说明

- 不接入音量键 meow（Native 无键盘监听）；停靠模式不启用依赖跟光标的左键拖空白出毛线球、快速划动 SpinFall/抚摸 Purr360（仍作随机动作出现）。
- 右键长按默认不自动取消（没有 10s 自动取消保护）。
- 拖动停靠点限制在当前停靠显示器工作区内（多显示器/DPI 变化后按归一化坐标重新夹紧；跨显示器停靠可在目标显示器上先用跟随模式或手工编辑 `dock_prefs` 的 `dockMonitor`/`dockX`/`dockY`）。
- `--dock-simulate-busy 1` 会在 exe 目录留下 `dock_sim_busy.txt` 标志，演示完请执行 `--dock-simulate-busy 0`。
- 跟随光标模式下完全走上游路径；与扩展相关的额外开销仅为菜单状态读取与接缝条件判断。
- 上游同步演练（2026-12-31）：`git fetch upstream` 后 `upstream/main` 仍为基线 `9c205fa`（已是当前分支祖先），`git merge upstream/main` 无冲突 / Already up to date；待上游前进后按 `docs/UPSTREAM_SEAMS.md` §6 复查并更新行号。
- 设计预览图：`docs/preview/curve-circle-preview.png`（圆内随机控制点曲线）、`docs/preview/move-range-tiers.png`（范围档位示意）。菜单预览可用 `--render-menu <目录>` 重新生成 `menu_dock_mode_zh.png`、`menu_dock_integrations_zh.png`、`menu_dock_settings_zh/en.png`。
