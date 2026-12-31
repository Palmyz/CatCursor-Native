# CatCursor-Native 扩展重构任务清单（dock-core 分支）

> 本文档是已经确认的设计决策与修改任务汇总，供后续会话直接接手实现。
> 未在本文档中列出的行为，一律以“上游源码保持不变 / 不新增菜单”为原则。
>
> 仓库：`Palmyz/CatCursor-Native`（fork 自 `Nemo-TuTu/CatCursor-Native`）
> 上游基线：`9c205fa`（v1.1.6）
> 开发分支：`dock-core`（`origin/dock-core`）；`main` 保持为上游同步分支
> 本地目录：`C:\Users\72228647\workspace\CatCursor-Native`
> 参考旧项目：`C:\Users\72228647\workspace\CatCursor4Win\windows`（状态聚合 / 行为状态机 / Move 调参 / 安装器的移植来源）

---

## 0. 总体目标与约束

- 把 CatCursor-Native 扩展成默认 **停靠模式** 的桌面宠物，并可选联动 opencode / qoder / dsh 状态（不安装任何状态源也正常可用）：
  - 猫固定在停靠点（默认右下角，可拖动记忆）；**不替换系统光标、不跟随真实鼠标位移**。
  - 状态源忙 → Busy 动作调度；空闲 → Idle（原版交互 + 原版待机）；长空闲 → Sleep；Busy/点击/自然醒 → Wake。
- 保留 **跟随光标模式（Follow，原版行为）**，完全走上游原版行为；用户可在原版菜单里切换。
- 尽量以“扩展”形式实现：**重逻辑全部放在新目录 `src/dock/`（纯头文件）**，上游文件只保留少量、集中的接入点（seams），方便以后合并上游更新。
- 性能目标：保持 Native 的轻量特性（单 exe、无 Skia/ChakraCore；内存个位数 MB 量级；单帧约 2ms 量级；空闲由上游自适应 30Hz 档）。
- 其余未提到的原版设置、菜单项、行为全部保留，不改名、不搬家。

---

## 1. 菜单与设置（复用上游 `LiquidGlassMenu`）

**不新建独立菜单**，直接复用上游 `src/tray_menu.h`；原有菜单项全部不动。只新增下面 3 处：

### 1.1 主菜单新增两个子菜单

```
模式 ▸
  ● 停靠模式（默认，mode=dock）
  ○ 跟随光标（mode=follow）

集成 ▸
  安装 qoder hook
  卸载 qoder hook
  ──────────
  安装 dsh 插件
  卸载 dsh 插件
  ──────────
  立即刷新状态
```

### 1.2 原版「设置」子菜单内新增两组设置

```
忙碌移动范围 ▸（Radio 组）
  ○ 小
  ● 中（默认）
  ○ 大
  ○ 全屏

睡眠自然醒（1–10 分钟随机）  [开关，默认开]
```

- **忙碌移动范围**：控制 Busy 曲线移动（以及 Idle 点击猫身随机抽到 Move 时）的目标距离与速度上限，详见 §3.7；存 `busyMoveRange=small|medium|large|fullscreen`，默认 `medium`。
- **睡眠自然醒**：关闭后 Sleep 只有“点击猫身 / 状态源变忙”能唤醒，不再自然醒；自然醒时长固定为随机 60–600 秒（沿用 CatCursor4Win CC4W-27 的 `sleepSecondsFromUnit`）。

### 1.3 其他菜单

- 不加：停靠点重置、长空闲时间、Busy 间隔、状态源面板、自定义 fps 等入口。
- 停靠点：拖动猫身直接移动并保存。
- 所有原版设置（花色 / 尺寸 / 透明度 / 指针样式 / 互动与跟随 / 刷新率 / 趣味互动彩蛋 / 肉垫 / 脚印 / 文字淡出 / 录屏隐藏 / 自启动 / 语言 / 检查更新 / 暂停 / 退出）保持上游原样。

### 1.4 实现要点（`tray_menu.h`）

- `CmdIds` 增加 12 个：`modeDock, modeFollow, qoderInstall, qoderUninstall, dshInstall, dshUninstall, refreshStatus, sleepAutoWake, rangeSmall, rangeMedium, rangeLarge, rangeFull`。
- `State` 增加：`int appMode = 0`（0=dock，1=follow，供模式 Radio 选中态），`bool sleepAutoWake = true`，`int busyMoveRange = 1`（0=小/1=中/2=大/3=全屏，供范围 Radio 选中态）。
- `buildMainLayout`：在原「设置」之后、「暂停/退出」之前的组内增加「模式」（subIdx=8）、「集成」（subIdx=9）两行（使用已有 IconId 即可）。
- `buildSubLayout`：新增 `subIdx == 8`（两个 Radio：停靠模式 / 跟随光标）和 `subIdx == 9`（Action 行：qoder 安装/卸载、dsh 安装/卸载、立即刷新状态，可带分隔线）。
- 原 `subIdx == 4`（设置）里追加：
  - 一个 `忙碌移动范围` 小节（Header + 4 个 Radio：小 0 / 中 1 / 大 2 / 全屏 3，Radio 分组号用独立值如 9；`isRowActive` 增加 `case 9: return st.busyMoveRange == it.val;`）；
  - `addToggle(ids_.sleepAutoWake, ..., L"睡眠自然醒（1–10 分钟随机）", L"Auto-Wake from Sleep (1–10 min random)")`；`isRowActive` 增加 sleepAutoWake toggle 分支（Toggle `val` 加一个独立值如 7）。
- `main.cpp::makeTrayCmdIds()` / `getTrayMenuState()` 填充新字段；`handleCommand` 将新命令转交 `DockExtension::handleCommand(cmd)`。
- 模式与自然醒设置都存 `dock_prefs.txt`（见 §7），不改上游 `preferences.txt` 行格式；上游设置仍由上游代码读写。
- 跑上游 `--self-test` 确认菜单可点击/渲染测试仍通过；如菜单行数/尺寸断言受影响，只做最小适配，不改上游菜单风格。

---

## 2. 模式与总规则

| 模式 | 行为 |
| --- | --- |
| **停靠模式（默认，`mode=dock`）** | 固定停靠；不替换光标；原版交互只在 Idle 生效；状态源忙→Busy 调度；Sleep 规则见 §4 |
| **跟随光标（`mode=follow`）** | 完全上游 v1.1.6 行为：跟光标、光标替换、guard、22 动作、全部彩蛋与自动触发，原样保留 |

- 启动时按 `dock_prefs.txt` 的 `mode`（缺省 dock）决定模式；切模式时安全重置控制器/动画状态、挂起派生状态、恢复/隐藏光标等。
- **停靠模式**：
  - 不调用光标替换（`applyCursor` 不隐藏/不改系统光标）；不需要 `--guard` 守护进程（新启动时不拉 guard；跟随模式切回停靠模式时恢复系统光标即可）。
  - 鼠标低级 hook 仍需保留：用于接收原版交互（点击/滚轮/三连击等）以及猫身点击/拖动命中。
  - `pollPointer` 不得把真实光标直接喂给 `CatController` 作为跟随目标（否则猫会跟着鼠标跑）；真实光标只用于原版交互驱动的输入与命中判断，以及 **Idle 朝向**：取猫根到真实光标的方向，按椭圆 `kCatDV` 换算为目标 yaw，把合成指针放在鼻尖圆周上（每帧限速转向、冻结根位置），只转朝向不位移。
  - **朝向规则（参考 HarnessPetLive）**：Idle 原地转向真实鼠标位置；Busy 且无 Move 进行时（空档 + 原地动作期间）持续面向工作区/屏幕中心；Move 去程/回程沿路径/转向家；Sleep/Waking/OneShot 保持当前朝向；拖动松手重建控制器后回到默认 -45°，随后 Idle 立即转向鼠标。停靠模式关闭上游 Idle 自动转 rest yaw（`setExternalFacing`），原地转向期间冻结根位置（`setFrozenRoot`），避免根漂移。
  - **停靠模式不自动改透明度**：不因打字、文本悬停、文本选择或 IME 候选框重叠自动降低透明度（`main.cpp` 文字淡出/IME 检测在停靠模式复位）；仅保留用户全局透明度与交互张力；跟随模式保持上游原样。
  - 帧率沿用上游 `armNextTimer` 的 `motionTier` 自适应（静坐/睡眠 30Hz、活动 60Hz），除非实测 Busy 节奏受影响再单独调。

---

## 3. 最终动作分类（已确认）

### 3.1 A 类：原版交互 / 待机（按 Native 原生触发，原地、不跟随）

只在 **停靠模式 Idle 且无宿主动作** 时生效；Busy / Sleep 期间屏蔽（Sleep 仅保留自己的唤醒规则）。
跟随模式全部原样。

| 触发（Native 原版） | 动作/表现 | 备注 |
| --- | --- | --- |
| 桌面左键（非猫身） | `pawLeft` | 原版 `press(Left)` |
| 桌面右键短按（<0.25s，含猫身） | `pawRight` | 猫身右键不弹菜单；菜单走托盘右键。**按住 ≥0.25s 走右键毛线球追逐（见下）** |
| 桌面右键按住 ≥0.25s（仅 Idle 且无宿主动作/移动） | 毛线球追逐/抱持/抛出（`yarn` 交互，非独立 clip） | 沿用旧项目 CC4W-22/23/25：按下点出球→猫限速追球→`grab` 抱球→松手 `drop` 淡出；详见 §3.9 |
| 桌面中键 | `pawBoth` | 原版 `press(Both)` |
| 左键 650ms 内三连击 | `meow`（约 0.95） | 原版 `press` 内部逻辑 |
| 系统忙光标 | `loading` → 4s 落 `sit` | 原版 `setSystemLoading` |
| 剪贴板复制 / 粘贴 | 叼小纸条 / 双爪推纸条（+`pawBoth` 叠加） | 非独立 clip；受 `funAnims` 开关控制（原版行为） |
| 左键拖文件 / 仅推爪模式 | `stretch` 推姿（`grab(0,0)`） | 非独立 clip |
| 拖动窗口边框缩放 | `stretch` 拔河叠加（`setResizeTug`） | 非独立 clip |
| 猫头急戳 | 惊吓姿态叠加（startle） | 非独立 clip |
| 光标/停靠点贴任务栏边缘 | 趴边晃尾（edgePerch） | 非独立 clip |
| 指针在屏幕最左/右边缘停留约 1.25s | `WallStretch` | 原版条件；停靠模式下由猫停靠位置/指针条件按原版判断；跟随模式原样 |
| 指针安静约 1s | `idle` → 自动 `sit` | 原版待机 |
| 猫身左键单击（仅 状态源 + Idle + 无宿主动作） | **从 Busy 池（16 项）随机播一个动作** | 见 §3.5；一次性，不改变 状态源状态；播完回 Idle |
| 猫身左键拖动（≥4 DIP） | 移动停靠点并保存 | **最高优先级**：可打断 Sleep/Waking/Busy/OneShot/Move/右键毛线球（按下即取消右键长按/球）；拖动期间冻结睡眠/彩蛋；松手保存新停靠点并重建控制器，再按实际状态恢复（状态源忙→Busy；空闲→Idle 重计 idle，后续正常自然 Sleep）；不触发点击随机 |

**明确不做 / 与 Native 原版不同的点：**

- **音量键 → meow**：Native 源码里没有键盘/音量监听，确实不存在此触发（旧 CatCursor4Win 有）；默认不接入。
- **左键拖空白处出毛线球**：Native 源码**确实有**（左键按住空白处拖 ≥约 9px 出球，猫跟随光标去抓/推球；`YarnMode` 可切始终/拖文件隐藏/关闭）；它依赖跟光标，停靠模式不启用该入口（跟随模式保留原版）。停靠模式改为 **右键按住 ≥0.25s 出毛线球追逐（§3.9）**——本地实现更简单：不需要复刻“光标拖着球跑、猫一路跟”的整条链路，右键长按与 Busy 自动 `yarn` 共用同一套 `YarnSession`（放球/追球/`grab`/`drop` 淡出）即可。
- **鼠标移动跟随 / 快速划动 spinFall / 抚摸 purr360**：这些原版行为依赖真实指针跟随或划动输入；停靠模式下不启用（跟随模式保持原样；spinFall/purr360 归随机池）。
- 停靠模式下桌面左/中键原版点击用本地坐标喂给 `press`（靠近停靠猫身，保证原地播放、不拉走猫）；不要用真实光标坐标直接 `press`/`pointerMove` 导致猫跟过去。

### 3.2 B 类：Busy 曲线移动（Move，按 CatCursor4Win 方案走曲线）

全部由 `MoveDriver` 用合成指针驱动 Native `CatController` 的真实步态/位置；**去程动画由本回合抽到的 Move 动作决定，走四点三次贝塞尔曲线**（P0–P3 为直径圆内随机 P1/P2，见 §3.7），到点停稳 → 原地转向朝家 → **回程再独立随机一个 Move 动画，走直线**回停靠点（去程/回程各随机一个动画，不要求同类型；详见 §3.7）；速度沿用旧项目 CC4W-33/34/35 的规则/速度公式，并在 Native 上用探针校准可见效果；回位后若位置残余偏差则重建控制器锚定回停靠点（类似 `recycleKernelAtHome`）。

| 动作 | 执行 |
| --- | --- |
| `walk` | 慢走曲线去程 + 直线归位 |
| `run` | 快跑曲线去程 + 直线归位 |
| `roll` | 沿去程曲线滚动位移（`scroll()` 驱动滚动 + 位移同步；到点前约 0.35s 停止滚动输入收尾）+ 直线归位；**Idle 原版滚轮触发的 roll 保持原地不位移** |
| `yarn` | 当前移动范围内随机球点（前方扇区优先）→ 合成指针追逐（同旧项目限速/曲线）→ 靠近后 `grab` 抱球（`stretch` 叠加）保持 1.2–1.8s → `drop` 淡出 0.95s → 回程从回程池独立随机动画直线回停靠（详见 §3.7）；不设固定 10s 上限，用按理论时长计算的安全超时 |
| `PounceWiggle` | Move 前置 0.68s 摇屁股蓄力 + 冲刺/奔跑去目标（Native 播完 `PounceWiggle` 自带 `startDash` 接奔跑；驱动保持目标点）→ 直线归位 |
| `WallStretch` | **Busy 特殊 Move**：从停靠点沿曲线走到当前显示器**随机选中的左或右**物理屏幕边缘（左/右等概率，不再按最近）→ 播放 4.6s `WallStretch` → 回程按随机回程动画直线归位 |

> WallStretch 在 Native 中依赖 `wallStretchSide_` / `wallStretchSide` 方向与贴边对齐。若 `trigger(ClipId::WallStretch)` 无法指定左右/无法保证对齐，在 `cat_controller.h` 加一个最小公开入口（如 `triggerWallStretch(int side)`，设置 `wallStretchSide_` 后进入）并记入 seam 清单。

### 3.3 C 类：Sleep 分类

| 项 | 规则 |
| --- | --- |
| 进入 | Idle 且无宿主动作，长空闲 **60s**（内部默认，不做菜单）→ 内核 `sit → lieDown → sleep`（用 `setSleepAfter(60)` 接缝控制；Busy 时设 86400） |
| 动作 | `lieDown` 2.1s → `sleep` 3.6s 循环（Zzz） |
| 唤醒方式 | ① 点击猫身；② 状态源变忙上升沿；③ 自然醒：进入 sleep 后随机 **60–600s**（受“睡眠自然醒”开关控制） |
| 唤醒动画 | 统一完整 `Wake` **2.8s**（`trigger(ClipId::Wake)` 完整版） |
| 屏蔽 | Sleep 期间不响应指针移动、桌面点击、滚轮、音量、剪贴板、系统忙光标、惊吓/趴边/墙边等一切其他交互（Busy 期间同样屏蔽 A 类外部触发与猫身点击随机） |
| 醒后 | Busy 唤醒的：Wake 完 → 进 Busy（不播 BigStretch）；点击/自然醒的：Wake 完 → Idle（重置 idle 计时）；若此时 状态源恰好忙则进 Busy |
| BigStretch | **原版 Wake 后伸懒腰（归 C 类 / Wake 后继动作，保留原版触发）**：完整 Wake 播完后、醒来去 Idle 且用户 `funAnimations` 开启、未移动、冷却 16s 到点时会自动接 1.05s 弓背大懒腰，再回 Idle（偶发轻喵）。Busy 唤醒的 Wake 不接。**同时加入 D 类 Busy 原地随机池**（显式 `trigger` 可直接播放） |

- Sleep/Wake 期间保持 `ctrl->setFunAnimations(false)`（屏蔽系统忙/剪贴板等自动唤醒与干扰）。Wake 结束时按去向处理 `funAnims`：
  - 去 **Busy**：保持 `false`，由 Busy 调度器接管，**不播** BigStretch；
  - 去 **Idle**（点击唤醒 / 自然醒 / 醒来时 状态源 已空闲）：在 Wake 完成判定前恢复用户 `funAnimations` 设置，让原版 Wake→BigStretch 自动衔接生效（用户关闭趣味彩蛋则不接）；若时序上不好卡点，可在 Wake 播完回 Idle 后由扩展显式 `trigger(ClipId::BigStretch)`（仅当用户开启了 `funAnimations` 且未移动时，用于等价实现原版衔接），随后回到 Idle。
- 自然醒计时只在真正进入 `sleep` 状态后开始；`lieDown` 阶段按进入流程处理。

### 3.4 D 类：Busy 原地随机池（10 项）

| 动作 | 说明 |
| --- | --- |
| `pawLeft` / `pawRight` / `pawBoth` | 原地出爪（同时有 A 类原版点击入口，但 Busy 时 A 类外部触发被屏蔽，由调度器显式 `trigger`） |
| `spinFall` | 原地转晕摔倒冒星（3.6s） |
| `purr360` | 原地呼噜转圈（2.6s） |
| `loading` | 原地加载圈 4s 后落 sit |
| `HeadShake` | 原版彩蛋，加入 Busy 随机池（0.45s） |
| `GroomPaw` | 原版彩蛋，加入 Busy 随机池（2.1s） |
| `TailChase` | 原版彩蛋，加入 Busy 随机池（1.65s） |
| `BigStretch` | 原版彩蛋，加入 Busy 随机池（1.05s）；同时保留 Wake 后原版衔接 |

### 3.5 最终池子汇总

- **Busy 池 = 16 项**：
  - Move 6：`walk, run, roll, yarn, PounceWiggle, WallStretch`
  - 原地随机 10：`pawLeft, pawRight, pawBoth, spinFall, purr360, loading, HeadShake, GroomPaw, TailChase, BigStretch`
- 洗牌袋均匀抽取、不连续重复；每次动作完成后空档 **3s** 再抽下一项（默认，不做菜单）；进入 Busy 先原地转向屏幕中心约 **0.6s**。
- **不再存在“Idle 点击随机池”**：`idle / sit` 是自动待机；`stretch / meow` 走原版交互；点击猫身随机 **只从 Busy 池（16 项）抽取**。
- 额外 6 个彩蛋已全部分类完毕：
  - `PounceWiggle` → Busy Move
  - `WallStretch` → Busy 特殊 Move + Idle 原版边缘彩蛋
  - `HeadShake / GroomPaw / TailChase` → Busy 原地随机池（原版自动触发保留）
  - `BigStretch` → Busy 原地随机池 + Wake 原版衔接

### 3.6 Busy 调度与点击规则

**进入 Busy（任一状态源忙）**

- 若当前在 `lieDown/sleep/wake`：先完整 `Wake`（2.8s）→ 再进入 Busy；
- 进入后：`ctrl->setSleepAfter(86400)`；`ctrl->setFunAnimations(false)`（由扩展显式控制所有动作，避免原版彩蛋/系统忙/剪贴板干扰）；`setEdgePerch(false)/setWallEdge(0)/setSystemLoading(false)` 等由 fun 关闭自动生效；
- 先原地转向屏幕中心 ≤0.6s，然后空档间隔后开始洗牌袋；
- 每个动作按类型执行：
  - 原地 clip：`trigger(ClipId)` → 等回 resting（`idle/sit` 或原地转向）或超时（一般 8s；`loading` 约 4s 落 sit 算结束；`stretch` 2.4s 等）；
  - Move：`MoveDriver` 完成去程/动作/回程并停稳回停靠；
- 每个动作结束（回停靠）后设置 `busyGapUntil = now + 3s` 再抽下一项。

**退出 Busy（所有来源空闲）**

- 等当前动作完整播完（含 Move 归位）再切回 Idle；
- 重置 idle 计时（重新从完整 60s 计长空闲），`setSleepAfter(60)`；
- 恢复 Idle 的 `funAnimations`（用户原版设置）与 A 类原版交互。

**Busy 去抖/聚合**

- 沿用旧 CatCursor4Win 的聚合语义：任一启用来源忙即忙；失败按不忙；加短暂宽限（沿用旧项目的 busy 宽限逻辑，默认约 3s，待实现时从旧代码确认具体字段/逻辑并保持行为一致）。

**猫身点击规则（停靠模式）**

| 当前状态 | 猫身左键单击 |
| --- | --- |
| Sleep | 唤醒（完整 `Wake` 2.8s；waking 中忽略） |
| Busy | 忽略（由 Busy 调度器控制） |
| Move 动作进行中（`walk/run/roll/yarn/PounceWiggle/WallStretch`） | 忽略（防瞬移/打断移动） |
| 其他宿主动作进行中（一次性的原地动作） | **立即取消**：`trigger(Idle)`（清 loading/stretch/trick 等状态）→ 从 Busy 池（16 项）随机新动作 |
| Idle 且无宿主动作 | 从 Busy 池（16 项）随机播一个一次性的动作；不改变 状态源状态；播完回 Idle |
| 左键拖动 ≥4 DIP | 取消当前宿主动作，拖动猫窗移动停靠点，松手保存并重置回 Idle |

> 点击语义对齐 Native `press()` 的“立即打断”语义（不是等播完），仅把出爪换成“取消后随机 Busy 动作”，并把 Move 改为忽略；详见 §8 的源码行为说明。

### 3.7 忙碌移动范围配置（`busyMoveRange`）与速度/距离/动画约束

设置项：`忙碌移动范围` = `小 / 中(默认) / 大 / 全屏`，存 `dock_prefs.txt`（`busyMoveRange=small|medium|large|fullscreen`）。作用于 **Busy Move 动作** 以及 **Idle 点击猫身随机抽到 Move** 时的目标距离与移动；`WallStretch` 例外（见下）。设置即时生效：新的 Move 用新范围，进行中的 Move 按开始时参数完成。

**范围半径 R**（当前停靠显示器的工作区，单位 DIP；`M = min(workW, workH)`）：

| 档位 | R | 1080p（工作区约 1920×1040 DIP）参考 |
| --- | --- | --- |
| 小 | `min(260, 0.25*M)` | ≈ 260 DIP（约 1/4 屏高） |
| 中（默认） | `min(480, 0.45*M)` | ≈ 468 DIP（接近旧 CC4W 默认巡游距离） |
| 大 | `0.70*M` | ≈ 728 DIP |
| 全屏 | 不限半径；目标可落在整个工作区内（仍受猫锚点边界/任务栏避让夹紧） | 任意可达点 |

**所有 Move 共用的范围档位（不是每个动作单独一套范围）**

- **忙碌移动范围是全局设置**：`小/中/大` = 任何 Move 动作目标距停靠点的最大半径 `R`；`全屏` = 范围直接是**当前显示器整个工作区**（目标在工作区内任意可达点随机，不套 `R` 公式）。
- **目标最小距离 `L_min`**：普通 Move 取 `L_min = min(140, 0.6R)` DIP；`小/中/大` 目标距离在 `[L_min, R]` 内随机；`全屏` 在工作区安全矩形内任意可达点随机且需满足 `dist(P0,P3) ≥ L_min`（太近就重采）。
  - `PounceWiggle` 单独提高最小距离：`max(L_min, 180 DIP)`（若当前档位 R 不足则取 `0.75R`），确保大于 Native 约 85 world 的近距离取消阈值，摇完屁股一定会冲。
  - **`WallStretch` 不受 L_min/R 限制**：它总要去屏幕边缘，距离取决于停靠点与所选边缘位置。
- 之前设过的单动作距离上限（walk 420 / roll 720 / yarn 球距 640）**全部取消**：`walk / run / roll / yarn / PounceWiggle` 都能去当前档位允许的最远范围，耗时变长可接受；Move 动作仍由 16 项洗牌袋随机（“去程动作随机”）。
- 全屏：目标在工作区（扣除猫锚点边界）内随机；仍需满足 `dist ≥ L_min`，不设 `0.6R` 下限、不设 25% 对角线限制。
- 方向：沿用旧项目参考方向（Busy = 停靠点 → 工作区中心，±40° 扇区优先，太近放宽 ±75°，再全向）；目标点 P3 需在安全矩形内并满足距离下限；全屏时以工作区内任意可达点为准（可忽略参考方向）。
- **`WallStretch` 例外**：不受 R 限制，**等概率随机选当前显示器左或右外侧屏幕边缘**（左右随机，不按“最近”；停靠已贴边时也照常随机，可能原地也可能横穿屏幕）；去程用当前档位 run 速度公式（最低 205，cap 用当前档位 capRun），回程按随机回程动画池直线回停靠。

**去程曲线生成（已确认：以 P0–P3 为直径的圆内随机 P1/P2，4 点三次贝塞尔）**

- 4 个点：`P0` = 去程起点（猫当前鼻尖/停靠基准），`P3` = 按范围/逻辑随机出的目标点，`P1/P2` = 圆内随机两个控制点；曲线 `B(t)=(1-t)³P0+3(1-t)²tP1+3(1-t)t²P2+t³P3`。
- 取弦 `P0→P3`：`L=|P3-P0|`，`u=(P3-P0)/L`，`n=perp(u)`；以 P0P3 为直径的圆（圆心 `(P0+P3)/2`，半径 `L/2`）内任意点满足 `x∈[0,L]` 且 `|y| ≤ √(x(L−x))`（x、y 为沿 u/n 的弦坐标）。
- **采样规则**：
  - `P1`：`x1 ∈ [0.08, 0.28]L`，`P2`：`x2 ∈ [0.72, 0.92]L`（保证不倒走、P1 靠起点、P2 靠终点）；
  - 横向取圆内比例 `t ∈ [0.60, 1.00]`：`y1 = s1·t1·√(x1(L−x1))`，`y2 = s2·t2·√(x2(L−x2))`，`s1,s2 ∈ {+1,-1}` 独立随机（同侧 → 大 C 弧约 70%，异侧 → S 摆约 30%）；
  - 安全性：`P1/P2` 必须同时落在**屏幕安全矩形**（当前显示器工作区四周扣除猫身锚点边距，与 `anchorBounds` 同类；示意约 90 DIP，实际跟猫尺寸/布局一致）内；任一点越界就整组重采（最多 200 次；80 次后逐步缩小 `t` 保底 0.3）。P0/P3 也必须已经在安全区内。
  - 因为三次贝塞尔曲线在 P0/P1/P2/P3 的凸包内，且圆盘是凸集、安全矩形是凸集，**整条曲线必然在圆∩安全矩形内**——不出屏、不裁猫，也不会像旧二次曲线那样被边界夹成直线。
- **曲线性质**（随机模拟 ~1600 条）：起步切角平均约 **57°**、到达切角平均约 **60°**；最大弧深平均约 **0.19L**（圆内理论上限 0.5L，采样最大 ~0.33L）；路径长度平均约 **1.13× 弦长**（最大 ~1.24×）；不会沿弦倒走；边界失败 0。旧二次贝塞尔（横向 0.18–0.60L / 沿弦 0.35–0.65L）平均起步角 ~30–37°、弧深 ~0.16–0.19L，会被边界削小。
- 此曲线用于**全部 Move 去程**（walk/run/roll/yarn/PounceWiggle 的随机目标，以及 WallStretch 去随机边缘、右键长按毛线球的追球路径起点可按旧项目鼻尖限速逻辑兼容）；回程仍走直线（随机 walk/run/roll）。
- **WallStretch 例外**：P3 为当前显示器物理左/右外缘（显示器 DIP 坐标 `x = 6` 或 `viewW - 6`，不按工作区边；50/50 随机）；P1/P2 仍必须在圆∩安全矩形内，整条曲线（含末段到外缘）仍在显示器范围内；到达后由 Native WallStretch 贴边对齐。其余 Move 的 P0/P3/P1/P2 均在安全区内。
- 旧 CC4W-33 的 `P1 = P0 + chord*(0.35+0.30r) + normal*(±0.18+0.42r)*chord` 二次公式作废，文档/代码按本条实现。

**速度上限（只是动画安全上限，不是距离/时长限制；距离变远只增加时长）**

沿用旧项目 `V = clamp(L/2, minV, cap)`、`T = L/(0.783*V)` 与非对称加减速曲线 CC4W-35（起步 0.58V、前 30% 平滑加速、35% 巡航、后 35% 减到 0.12V）：

| 类型 | 巡航速度 V（DIP/s） | 说明 |
| --- | --- | --- |
| `walk` | 名义 110–140（cap 140，不随档位提高）；实际指针速度按方向步态校准（见下） | 保持走步步频，不走快；远距离走路耗时长可接受 |
| `run` | `clamp(L/2, 205, capRun)`；capRun：小 230 / 中 230 / 大 320 / 全屏 440 | 下限 205 确保真正进入 Native Run 步态（runOn=185）；上限 440 留步频余量 |
| `roll` | `clamp(L/2, 160, capRoll)`；capRoll：230 / 230 / 260 / 280 | 滚动速度不拉到失控；远距离滚动耗时长可接受 |
| `yarn` | 同 run 公式/上下限（auto 档） | 去程追球阶段从鼻尖起步，球在目标点/按住时跟随指针；抱球 1.2–1.8s、淡出 0.95s 固定段 |
| `PounceWiggle` | 蓄力 0.68s + 冲刺/奔跑按 run 公式（最低 230，capRun） | 开始时把合成指针一次性放到目标 P3 并保持（`lastStepDip=0`；Native 按世界距离判定 >85 才会摇完并 `startDash`），摇完屁股后冲刺去目标 |
| `WallStretch` | run 公式（最低 205，capRun） | 随机去左/右边缘 + 4.6s 动作 + 随机回程 |

**walk 步态校准（实现时实测确认）**

- Native `TUNE_RUN_ON=185` 以步态单位 `K=rq_·TA` 计，屏幕 DIP/s 换算系数约 1.28–2.46（水平 1.28 / 垂直 2.46，随 scale 等比）。实测若 walk 直接按 110–140 DIP/s 驱动，斜向/垂直会进入 Run 状态（动作名是 walk 却跑起来）。
- 因此 walk 的**指针实际推进速度**按当前曲线/回程直线切向做方向限速：`v_walk_actual = min(v_nominal·shape(p), 168 / KperV(dir, scale))`（水平约 131、垂直约 68 DIP/s；按进度形状 0.58→1→0.12 起步/收尾）。`walk` 名义公式仍记录为 `clamp(L/2,110,140)`，安全超时按最慢 66 DIP/s 估算 walk 腿时长；实测 walk 段始终处于 `walk` 步态（自测 `runFrames=0`）。
- run 的屏幕巡航 205–440 DIP/s 对应 K≈263–564（水平）到更高，进入 `run` 步态无问题；roll 由 scroll 驱动不依赖步态阈值；PounceWiggle 用 Native `startDash` 冲刺。

**回程规则：去程一个随机动画，回程再随机一个动画；回程只走直线**

- **去程**：本回合随机抽到的 Move 动作（`walk / run / roll / yarn / PounceWiggle / WallStretch`）作为去程动画，走四点三次贝塞尔曲线到目标点（曲线生成见下；`WallStretch` 去随机左/右边缘）。
- **回程**：到达目标/动作完成后，**独立再随机抽一个回程动画**，从目标点沿直线回停靠点；不要求与去程同类型，不按距离强制改类型、不设距离分段。回程端点用鼻尖偏移补偿 `home + noseOffset(q_dir)`；到点 Settle 残余 ≤2 DIP（最多 1.4s，超时重建控制器锚定 home）。
  - **回程动画池 = `walk / run / roll`**（3 项均匀随机）；**去掉 `yarn` 回程**——没有球的 yarn 就只是普通的走/跑，和 walk/run 重复、没有存在意义，去程的追球/抱球/淡出已经完整结束。
  - `PounceWiggle`、`WallStretch` 是一次性/特殊去程动作，**不作为回程动画**；它们完成后回程也从 `walk / run / roll` 里随机（直接按回程动作走直线，不再蓄力/扒墙）。
  - （可选扩展，默认不做：如果以后想要“摇屁股扑回来”，可把 `PounceWiggle` 加进回程池；`WallStretch` 永远只做去程。）
  - 回程路径为直线（从目标/停稳点 → 停靠点，沿用 CC4W-34 鼻尖偏移补偿）；回程前先原地转向朝家再直线出发。
  - 回程速度用随机出的回程动作自身公式/cap，按回程直线长度 `Lret` 计算理论时长 `Tret = Lret/(0.783*Vret)`；`walk` 回程 ≤140、`run` 回程 205–capRun、`roll` 回程用 scroll 映射（160–capRoll）。
  - 到达判定 ≤2 DIP 或停稳 0.12s；超时/残余 >2 DIP 用重建控制器锚定回停靠点（无跳变）。

**超时规则（因为去/回程时间可以很长，不设固定 15/20/14s 上限）**

- 每次 Move 的安全超时 = `2 × (T_out理论 + T_ret理论) + 动作/抱持固定段上限 + 5s 宽限`（`T_out/T_ret` 由各自弧长/直线长度与对应速度公式算出）；仅防死循环/卡死，正常远距离耗时（如全屏 walk 单程 15–20s+、来回 30–40s）不触发超时。若 `roll`/`yarn` 等固定段（抱持 1.2–1.8s、淡出 0.95s）另加。
- 超时后强制取消当前 Move，重建控制器锚定回停靠点并回到 Idle（或按 Busy 状态继续下一项），并向 `dock_events.log`（`CATCURSOR_DOCK_EVENTS` 可覆盖）+ OutputDebugString 记录一次 `move_timeout` 日志。

**动画/步态安全约束（必须实测校准）**

- Native 步态阈值：`TUNE_WALK_ON=20`、`TUNE_RUN_ON=185`、`TUNE_RUN_OFF=130`、`TUNE_JUMP_PX=150`。
- Walk 步态步频上限约 `rq_≈173`（stride 40 × ease 2.4 × 1.8）；Run 步频上限约 `rq_≈522`（stride 100 × ease 2.9 × 1.8）。因此 walk 巡航 ≤140、run 巡航 ≤440 不会出现明显滑步；**不要再提高上限 >460**（除非同时改 Native 步态 cadence，会触碰动画内核，不建议）。roll 用 scroll 映射，速度上限保持 ≤280。
- 合成指针必须每帧连续推进（`V*dt`）：60Hz 下 440 DIP/s ≈ 7.3 DIP/帧，30Hz 下 ≈ 14.5 DIP/帧，远小于 150 的 jump 阈值；**绝不能直接把目标点/远点传给 `pointerMove`**（会触发 `jumped` / dash、位置瞬移和步态重置）。按曲线弧长查表推进代理点（旧项目 25 点/24 段折线二分查表即可）；回程直线同样逐帧推进。
- 加速曲线沿用 CC4W-35；run 最低 205 起步速度约 119，按步态单位数帧内超过 185 进入 Run（`--dock-self-test` 已实测 run 段 `state=="run"`；walk 已按上条方向校准保持 walk 步态）。
- Roll：按 leg 进度驱动 `scroll()`，强度映射沿用旧项目（缓入→保持→到点前 0.35s 停止输入收尾），不加大滚动速率上限，只延长 leg 时间。
- 多显示器/DPI：R 与所有距离都按停靠显示器工作区的 **DIP** 计算；DPI/显示器变化后停靠点先夹紧再重算 R；拖动停靠点后（Idle 时）立即按新停靠点计算。

**自测/探针必须覆盖**

- 四档范围 × 各 Move 类型：小/中/大目标距离 `[L_min, R]`、全屏工作区内任意可达点且 `≥L_min`（L_min=min(140,0.6R)；PounceWiggle 至少 max(L_min,180) / 不足取 0.75R）；无 per-kind 距离上限；
- 去程曲线：P1/P2 在 P0P3 直径圆 ∩ 安全矩形内；x1∈[0.08,0.28]L、x2∈[0.72,0.92]L、t∈[0.6,1.0]、符号随机；越界重采成功；整条曲线不出安全区；起步/到达角与弧深统计符合预期（起步约 57° / 到达约 60° / 弧深 ~0.19L）；
- 去程=本回合抽到的 Move 动作（曲线）；回程独立随机自 `walk/run/roll` 回程池（不再含 yarn）且路径为直线、速度按随机出的回程动作公式/cap；安全超时按理论时长计算；长距离 walk/roll 不触发超时；
- 任意帧合成指针位移远小于 150、位置无瞬移；run 段确实处于 `run` 步态、没有 idle 滑步；roll 动作与位移同步收尾；
- WallStretch 不受 R 限制，随机左/右边缘都能到达且方向正确（不再取最近）；回程最终回到 home（误差 ≤2 DIP）；
- 1080p/150% DPI 等至少两种 DPI 下边界夹紧正确；全屏档长距离往返不卡死（仅安全超时兜底）。

### 3.8 Idle 状态动作一览（停靠模式，空闲且无宿主动作）

- **朝向**：Idle 原地转向真实鼠标位置（只改朝向，根固定）；Busy 无 Move 时面向工作区中心（见 §2）；Sleep/Waking/OneShot 保持当前朝向。
- **常态自动**：`Idle`（站姿待机 4.0s 循环）→ 安静约 1s 自动 `Sit`（坐姿 4.0s 循环）→ 安静满 60s 自动 `LieDown`（2.1s）→ `Sleep`（进入 C 类）。
- **A 类原版交互（原地）**：桌面左键→`pawLeft`；桌面右键**短按 <0.25s**→`pawRight`；中键→`pawBoth`；左键 650ms 三连击→`meow`；系统忙光标→`loading`（4s 后落 sit）；复制/粘贴→纸条叠加（粘贴附 `pawBoth`）；拖文件/仅推爪→`stretch` 推姿；拖窗口边框→`stretch` 拔河；猫头急戳→惊吓姿态；任务栏边缘→趴边晃尾；屏幕左/右边缘停留约 1.25s→`WallStretch`（边缘条件满足时）。
- **右键按住 ≥0.25s**：放毛线球并追逐/抱球/松手抛出，详见 §3.9。
- **原版 Idle 自动彩蛋**（用户开启「趣味互动彩蛋」时）：`Sit` 超过 1.45s 且冷却 20s 到点→`GroomPaw`/`TailChase` 交替；完整 Wake 结束且去 Idle→`BigStretch` 1.05s；`WallStretch` 见上；`HeadShake` 需长 Run 结束（Idle 正常不跟光标，仅点击随机/跟随模式可能触发）；`PounceWiggle` 原版需光标跳远（停靠 Idle 通常不触发，跟随模式保留）。
- **猫身左键单击**：从 Busy 池（16 项）随机播一个一次性动作（含 Move 6 与原地 10）；不改变 状态源状态，播完回 Idle。**猫身左键拖动**：最高优先级打断一切动作并移动停靠点，松手按实际状态恢复 Busy/Idle/Sleep（见 §3.1）。
- **不包含**：没有 Idle 点击随机池（`idle/sit/stretch/meow` 不作为点击随机池）；`stretch`/`meow` 仅原版交互触发；音量键 meow 不接入；左键拖空白处出毛线球不启用（毛线球由 Busy 池/点击随机抽到的 `yarn` Move，以及右键按住 ≥0.25s 的交互触发）。

### 3.9 右键长按毛线球追逐（停靠模式 Idle 交互，沿用旧项目 CC4W-22/23/25/34/35）

这是从旧 CatCursor4Win 移植的宿主交互，**不是 Native 原生行为**（Native 原生是左键拖空白处出球并跟光标），只在 **停靠模式 + Idle + 无宿主动作/无 Move、未在拖动** 时允许；Sleep/Busy/宿主动作/Move 进行中不响应右键毛线球。

**触发与计时**

- 右键按下（任意位置，包含猫身；猫身右键不弹菜单，菜单走托盘）：
  - **< 0.25s 松开** → 按原版短按 `pawRight`（仅 Idle 且无宿主动作/未在 Busy/Sleep；否则丢弃）。
  - **按住满 0.25s（`kRightHoldYarnSeconds=0.25`）** → 进入右键毛线球流程（不触发 `pawRight`）。状态机同旧项目 `rightDown_/rightDownAt_/rightSpawned_`。
- 按下后如果中途进入 Sleep/Busy/宿主 Move/拖动，则取消本次右键流程（不生成球、不触发爪）。
- 按住期间（`rightDown_ == true`）：
  - 球放在按下点（球心夹在当前猫所在显示器的工作区锚点范围内，猫/球不出屏；跨显示器按下夹到本屏边界；Native 坐标按 DIP）；
  - **球先留在按下点/光标处，不会被吸向猫爪**；按住移动鼠标时球跟随指针（夹紧工作区），直到被 `grab` 之前一直如此；
  - 猫用**合成指针代理追逐**：从猫鼻尖起步，满速朝球心推进（旧项目速度 `HP_CHASE_SPEED_AT_BASE=660 DIP/s`，按猫缩放等比；起点从鼻尖起，单帧位移有界；不要直接把球心喂给 `pointerMove` 造成瞬移）。先 walk 几帧 → 达到 Native `runOn` 后进入真实 `run` 步态；
  - 到达判定：代理到达球心（≤0.05 DIP）**且** 猫真实鼻尖到球距离进入原版 `PA` 伸爪距离（约 `34×scale` DIP）**且** `gait == idle`（收速后再抓，不能带着跑步姿势抓球）→ 调 Native `grab(height, dy)` 进入抱球（`stretch` 叠加，`mA_` on）；之后球按原版 carry/握持逻辑跟着猫爪位置（Native `p.mA_` 相关代码/`YarnBall::carry` 参考 `main.cpp` 现有毛线球渲染）。
- **松开右键**（无论是否已经抓到球）：
  - 立即结束追逐/抱球：若已 `grab` 则 `drop()`；球按原版 `drop` 物理抛出（旧项目：速度死区 60、上限 1100、摩擦、墙反弹；Native 可复用 `YarnBall::releaseVelocity/release` 现有实现），随后球淡出约 0.9s（复用 Native 现有毛线球窗口与淡出逻辑）；
  - 猫**停在松开瞬间所在位置，不回停靠点**；按旧项目 `updateDockAfterChase()`：把当前猫位置经工作区锚点边界夹紧后写为新停靠点（`home`，持久化到 `dock_prefs`），并让 `restOffset` 与新停靠点对齐，避免位置跳变/累积漂移；
  - 如果松开时还没跑到球（追逐中），猫也停在当前位置并更新停靠点；球照常 drop/淡出；
  - 结束后回到 Idle（重置 idle 计时、正常走 `idle→sit→lieDown→sleep`）。
- **打断规则**：
  - 追逐/抱球期间（相当于你的 `moveAction / host action`）：屏蔽桌面左/中键、滚轮、三连击、猫身点击随机、A 类其他触发、点击拖动停靠；不触发睡眠自动进入（`XA_` 被 pointer/grab 重置）；`setSleepAfter(60)` 保持但不会到点睡；松手后才恢复所有交互。
  - 右键按住过程中 状态源变忙：先完成/等待松开与 drop（不打断正在进行的右键流程），然后进入 Busy；空闲后的 Sleep 计时重置。若用户一直按着不松，Busy 等待（保持与旧项目 `busyGap` 等待 `!rightDown_ && !rightSpawned_` 一致）；可加“按住超过 ~10s 自动取消”保护可另行确认（默认不自动取消）。
  - 球窗口点击穿透、显示/隐藏、淡出与 Busy yarn 共用同一套 `YarnSession`/毛线球窗口逻辑（不要两套并行窗口）。
- **速度/动画注意**：
  - 目标 660 DIP/s（旧项目值，按猫缩放等比：`660 × (scale/0.78)`，默认 78 尺寸=660、小=465、大=981）；已在 Native 上实测能进入真实 `run` 步态并满足 ≤145 DIP/帧，保留 660 并在 `docs/ACTIONS.md` 记录；若后续实机仍觉打滑可在 440–660 间降档并同步文档；
  - 合成指针每帧连续推进（60Hz 下 660 DIP/s ≈ 11 DIP/帧 < 150 jump 阈值）；合成指针速度需超过 Native `runOn=185` 才能进入 run；起步沿旧曲线从鼻尖朝向球心（用每帧受限朝向/限速，勿一帧瞬移）；
  - 球与指针、猫身全部夹在当前显示器工作区的锚点边界内；跨显示器先按本屏夹紧；DPI 变化/多屏行为在自测中覆盖。

**验收（加入 H2/H4 自测；H4 已实现并实测通过）**

- 右键短按 <0.25s → `pawRight`；按住 ≥0.25s → 出球并追逐；Sleep/Busy/宿主动作中右键长按不触发出球；
- 追逐过程中球在光标/按下点（不被吸向猫爪），猫走真实 walk→run，单帧位移有界、无瞬移、不裁切；球靠近时 proxy 到点 + 鼻尖进入 34×scale + gait idle 后 `grab` 抱球；
- 松开后 drop 抛出淡出 0.9s，猫停在当前位置且新停靠点被保存（重启后仍在）；结束回 Idle；期间屏蔽其他输入；状态源变忙时等右键流程结束再进 Busy；
- 复用现有 `YarnBall`/毛线球窗口，不新增内存泄漏；性能与 Busy yarn 一致。

---

## 4. 状态源联动与外部集成（移植来源：CatCursor4Win）

全部重逻辑放 `src/dock/state/`，后台线程轮询/读文件，主线程只读原子快照，不阻塞渲染。

- **统一模型**：`StatusSource`（opencode / qoder / dsh）各自维护 busy + 时间戳；聚合器 `anyBusy()`；任一启用来源忙即忙；异常/超时按不忙；支持宽限去抖。
- **opencode**：后台线程每 ~1s 读取本地服务地址/密码（沿用旧项目发现逻辑 + 环境变量覆盖），HTTP Basic（用户 `opencode`）GET `/api/session/active`，解析 active；启动时容错，不拖慢启动。
- **qoder**：使用旧项目的 hooks/状态文件方案；`--dock-install qoder` 安装 hook 标记，`--dock-uninstall qoder` 还原（带备份后缀）；`--dock-hook qoder` 作为 hook 事件入口写状态文件；原生端轮询状态文件（~250ms）。
- **dsh**：内置插件源码（.inc 字符串或单独头文件），`--dock-install dsh` 写入插件，`--dock-uninstall dsh` 还原备份；插件事件写状态文件，原生端轮询读取。
- **命名隔离**：为了与旧 CatCursor4Win 共存，默认新前缀 `catcursor-dock`（例如插件 `catcursor-dock-status.mjs`，备份 `.catcursor-dock.bak`，hook 标记含 `catcursor-dock` 注释）；环境变量覆盖统一前缀 `CATCURSOR_DOCK_*`（如 `..._DATA_DIR`, `..._STATS`, `..._FRAMES`, `..._OPENCODE_SERVICE`, `..._QODER_DIR`, `..._DSH_DIR`, `..._DSH_RUN_DIR`）。路径/协议细节直接从旧项目 `src/core/*` 移植，仅改前缀与头文件化。
- **菜单命令**：
  - `安装/卸载 qoder hook`：幂等执行，写/还原对应配置文件；执行后立即刷新状态；
  - `安装/卸载 dsh 插件`：同上；
  - `立即刷新状态`：唤醒后台线程立即重新探测/读文件并更新聚合（并触发模式切换逻辑）。
- **CLI 新参数**（`wWinMain` 参数解析前转发，不影响上游参数）：`--dock-install qoder|dsh`、`--dock-uninstall qoder|dsh`、`--dock-hook qoder`、`--dock-status`、`--dock-simulate-busy <0|1>`（测试/演示）、`--dock-self-test`、`--dock-bench [秒]`。
- 自测/集成测试需支持环境变量覆盖服务/状态文件路径，使用本地 mock HTTP 服务（如 `build/perf_server.py` 的 `/api/session/active`）与临时目录，不依赖真实工具安装。

---

## 5. 代码结构与上游接入点（seams）

### 5.1 新增目录：`src/dock/`（全部头文件，由 `main.cpp` include；`build.ps1` 不改）

```
src/dock/
├─ extension.h / extension.inl   DockExtension 总入口：生命周期、模式、tap/seams、事件路由
├─ prefs.h                       dock_prefs.txt 读写 + HKCU 备份；mode / sleepAutoWake / busyMoveRange / dock / sources 等
├─ dock.h                        停靠点模型：默认右下、工作区夹紧、拖动、多显示器/DPI、持久化
├─ behavior.h                    纯状态机：Idle/Busy/Sleep、Busy 洗牌袋(16)、点击规则、自然醒计时、真实时钟/随机数可注入
├─ driver.h                      CatController 适配层：原版交互('press'/'scroll'/'meow'/clipboard...)、trigger 执行器、resting/超时判定、Sync 保持 funAnims
├─ move_driver.h                 Move 曲线/速度/目标/回程/回收；walk/run/roll/yarn/PounceWiggle/WallStretch
├─ menu_bridge.h                 （可选）菜单状态/命令与 extension 的桥接小工具
├─ state/
│  ├─ aggregator.h               StatusAggregator + StatusSource 状态
│  ├─ opencode_source.h          HTTP 轮询（WinHTTP；后台线程；服务发现）
│  ├─ qoder_source.h             qoder 状态文件读取 + hook 安装/卸载 + hook 事件写入
│  ├─ dsh_source.h               dsh 状态文件读取 + 插件安装/卸载
│  ├─ dsh_plugin.inc             dsh 插件源码字符串（从旧项目移植）
│  └─ json.h                     轻量 JSON 解析/序列化
├─ selftest.h                    --dock-self-test（纯逻辑单测 + 控制回放 + 状态机/池/停靠/自然醒/点击规则/聚合/mock 源）
└─ bench.h                       --dock-bench（帧耗时/内存统计，读 CATCURSOR_DOCK_STATS 等）
```

### 5.2 上游文件接入点（尽量小且集中；每处写进 `docs/UPSTREAM_SEAMS.md`）

| 上游文件 | 修改内容 | 预算 |
| --- | --- | --- |
| `src/main.cpp` | include `dock/extension.h`；`App` 增加 `DockExtension ext;`（或 CRTP 基类方案）；`wWinMain` 转发 `--dock-*` 参数；启动时 `ext.init(app)`，停靠模式跳过光标替换与 guard 进程创建；`pollPointer` 顶部停靠模式分支（不把真实指针喂给控制器，仅扩展自行读取光标/命中）；`handleMouseEvents` 顶部停靠模式分支（把 mouseRing 交给扩展的原版交互/猫点击/拖动逻辑，不走上游 yarn/file 拖拽）；`renderFrame` 在 `ctrl->update` 前调用 `ext.beforeUpdate(app, now)`，把 `ctrl->setFunAnimations(funAnimations)` 改为 `ext.applyFunAnimations(ctrl, funAnimations)`（Busy/Sleep 强制 false），其余上游 OS 检查在 Idle 保留/由 fun 关闭自然失效；`applyCursor`/`restoreCursor` 在停靠模式直接 no-op/不换光标；`armNextTimer` 如需可调用 `ext.overrideTargetHz(hz)`；`makeTrayCmdIds()/getTrayMenuState()/handleCommand()` 接新菜单命令；退出时 `ext.shutdown()` | 约 80–140 行（分散小接缝） |
| `src/tray_menu.h` | 仅 §1 的菜单新增：CmdIds/State/主菜单两行/subIdx 8、9 块/settings toggle/isRowActive | 约 70–100 行 |
| `src/cat_controller.h` | `setSleepAfter(double seconds)`（把 `Sit && XA_ > 2.2` 的 2.2 换成成员 `sleepAfter_`，默认 2.2 保持上游原版行为）；若 WallStretch 需指定方向/入口，再加最小 public 方法（如 `triggerWallStretch(int side)`，设置 `wallStretchSide_` 后切入）；不改其他动画逻辑 | 约 5–20 行 |
| `src/cat_clips.h` / `cat_rig.h` / `cat_pose.h` / `canvas2d.h` / `yarn.h` / `laser.h` | 不改（动作/渲染/物理全部复用） | 0 |
| `build.ps1` / `.github/workflows/release.yml` | 不改（头文件扩展由 main.cpp include；新发版用新 workflow） | 0 |
| `README.md` / `README_EN.md` | 换成扩展版说明（根 README 冲突可接受）；详细文档放 `docs/` | — |
| 新增 `.github/workflows/dock-release.yml` | fork 自己的 CI：Windows build + `--self-test` + `--dock-self-test` + 打包 + 在 `dock-v*` tag 发 Release | 新文件 |

> 说明：停靠模式仍需使用上游 mouse hook 事件流来接收原版交互（左/右/中键、三连击、滚轮、拖拽命中），但**不替换光标**；`applyCursor` 的隐藏/贴图逻辑要绕过。`guard` 进程仅用于异常退出恢复被替换的系统光标，停靠模式不替换所以启动时不必创建；从跟随模式切回停靠模式时调用 `restoreCursor()` 并把 `applyCursor` 置空。

### 5.3 驱动/动画接口约定

- 所有 clip 通过 Native 公开 `CatController::trigger(ClipId)` 或现有 `press/scroll/meow/grab/drop/setSystemLoading/setResizeTug/setEdgePerch/setWallEdge/setFunAnimations` 触发；**不复制一套动画实现**。
- 合成指针驱动（Move / 固定停靠）：
  - `CatController` 的世界坐标以显示器 DIP（左上为原点）计；停靠点 `home` 即控制器初始位置（视觉锚点按 `SpriteBox`/渲染偏移对齐旧 `p.x/p.y` 体系）。
  - Idle：合成指针保持在停靠点附近/朝向参考点（让猫保持原地朝向，不触发 walk/run）。
  - Busy Move：合成指针沿曲线推进，Native 控制器内置的 follow/步态逻辑自动产生真实 walk/run/roll 位移；到点停稳、转向、直线指引回程；结束后重建/复位控制器使 `p.x/p.y` 精确回到 `home`（无位置跳变）。
  - A 类 `press/scroll` 的事件坐标必须传猫附近的局部坐标（不要把真实远处光标坐标直接交给 `pointerMove`），确保原地播放且朝向合理。
- `funAnims` 控制：
  - Idle：`setFunAnimations(funAnimations_user)`（沿用原版设置，原版彩蛋/系统忙/剪贴板/惊吓/趴边/墙边触发保留）。
  - Busy / Sleep：`setFunAnimations(false)`；扩展显式 `trigger` 的 Busy 池动作不受影响；进入 Busy/Sleep 前清理 `setEdgePerch(false)/setWallEdge(0)/setSystemLoading(false)` 状态。
  - Wake 后按去向恢复：去 Busy → 保持 false；去 Idle → 恢复用户设置（让 BigStretch 原版衔接/后续 Idle 彩蛋生效）。
- `setSleepAfter`：Idle 设 60s；Busy 设 86400s；Sleep 期间不改变；自测可注入小值加速。

---

## 6. 配置与默认值（`dock_prefs.txt`，同 exe 目录；HKCU 备份）

```
version=1
mode=dock                # dock | follow
sleepAutoWake=1             # 0/1，菜单“睡眠自然醒”开关
busyMoveRange=medium        # small | medium(默认) | large | fullscreen，菜单“忙碌移动范围”
# 内部默认（不暴露菜单，可在测试/调试时手工改文件）
sleepAfterSec=60
sleepWakeMinSec=60
sleepWakeMaxSec=600
busyGapSec=3
busyOrientSec=0.6
dockMonitor=\\.\DISPLAY1     # 实际用 monitor 标识/工作区相对归一化坐标实现，见 dock.h
dockX=...                   # DIP 或工作区归一化坐标
dockY=...
# 各来源开关/路径覆盖（环境变量优先）
...
```

- 上游 `preferences.txt` 与 `HKCU\Software\CatCursor` 保持上游格式与读写逻辑不动（花色、尺寸、透明度、语言、fpsCap、funAnimations 等）。
- 菜单中的“睡眠自然醒”写入 `dock_prefs.txt`，读取优先级：环境变量（测试）> 同目录 `dock_prefs.txt` > HKCU 备份 > 默认值。
- 默认停靠点：当前主显示器工作区右下角（按 `SpriteBox` 尺寸留边距；实现后截图确认不裁切、不挡任务栏/托盘）；多显示器/DPI 变化时按工作区比例夹紧/重定位；拖动夹紧在工作区内。

---

## 7. 性能与视觉验收参考

- 基线（v1.1.6 同机）：bench 约 2.1ms/帧、WS 6.5MB / private 7.7MB、zip ~506KB；停靠模式应保持同量级（不得引入 WebView/大库；采集状态数据不得常驻大缓冲）。
- Busy/Sleep 时 `funAnims` 关闭 + 上游 30Hz 静止档，CPU 预期低；Move 期间按上游 60Hz 运行。
- 自测中所有动作结束必须回到 resting 或推进状态机，不得卡在 `loading/stretch/spinFall/PounceWiggle`。

---

## 8. Native 源码行为参考（实现时核对）

- `CatController::press(PawSide, x, y, nowMs)`（`src/cat_controller.h`）：
  - `SpinFall` 或 `mA_.active && mA_.on`（Stretch 抱持/毛线球/文件推姿/窗口拔河）→ 忽略；
  - 当前是 `isFunClip`（6 个彩蛋）→ 立即回 Idle 后出爪；
  - 已有爪/Dash：爪队列最多 3 个；`w_.active`（dash 冲刺中）→ `wakeUp(true)` 并把爪排队到 dash 后；
  - `Purr360` → 立即回 Idle 再出爪；rest clip(`Sit/LieDown/Sleep`)/`Wake/Loading/Roll` → 立即 `switchState(Idle)` 再出爪；
  - `Idle/Walk/Run`（步态）→ 直接叠加爪动画不打断步态；`Meow` 可叠加。
  - 结论：Native 是“立即打断/忽略/排队”语义，不存在等一次性动作播完才响应（除爪/dash 排队）。
- `setSleepAfter` 前上游默认行为：`Sit && XA_ > 2.2 → LieDown → Sleep`；我们改为 `sleepAfter_` 默认 2.2（跟随模式保持默认，停靠模式由扩展设 60/86400）。
- `trigger(ClipId)`：对非特殊 clip（包括 6 个彩蛋/`GroomPaw` 等）走 `switchState(id, 0.32); pA_.full = true`，在 `funAnims_ == false` 时仍能显式触发；`trigger(Stretch)` = `grab` 2.4s；`trigger(Loading)` = 4s；`trigger(Roll)` = 1.6s demo；`trigger(Wake)` 完整 2.8s。
- Native 中 `funAnims_` 同时门控：6 个额外 clip 自动触发、系统忙 Loading、剪贴板纸条、三连击 Meow、猫头惊吓、任务栏趴边、WallStretch 边缘触发等；因此停靠模式 Idle 要恢复用户 `funAnimations` 才能“A 类按原版”；Busy/Sleep 置 false 屏蔽干扰。
- 6 个彩蛋原版触发（保留）：
  - `PounceWiggle`：Idle 安静后光标跳远 → 摇屁股 0.68s → dash（跟随模式）；
  - `BigStretch`：完整 Wake 播完（非快速醒、未移动、冷却 16s）；
  - `HeadShake`：连续 Run ≥0.75s 回 Idle（冷却 14s）；
  - `GroomPaw` / `TailChase`：Sit 超过 1.45s、冷却 20s 交替（彩蛋开）；
  - `WallStretch`：屏幕左右边缘停留约 1.25s（Idle/Sit 休息中、彩蛋开）。

---

## 9. 实施任务拆分（给其他会话）

> 建议按任务建独立 worktree/branch，从 `dock-core` 切出；每个任务只碰自己列出的文件，避免多个会话同时改 `main.cpp`/`tray_menu.h` 同一区域。合并时先合上游 seam 任务，再合扩展任务。

### H0 — 分支与扩展骨架 / 接管停靠模式（基础设施）

- **目标**：`dock-core` 上建立 `src/dock/` 骨架与所有上游 seam 的最小接管，使程序可在“停靠模式”下固定运行且跟随模式原样可用。
- **修改**：`src/main.cpp`（seams）、`src/cat_controller.h`（`setSleepAfter` seam；WallStretch seam 可后置）、新增 `src/dock/extension.h/.inl`、`prefs.h`、`dock.h`、`behavior.h`（空壳/基础）、`selftest.h`（入口）。
- **行为**：
  - 默认 `mode=dock`：启动不换系统光标、不拉 guard；鼠标 hook 仍工作；`pollPointer` 不喂真实光标给控制器；猫初始停靠右下角；不跟鼠标；真实光标正常可用；
  - 拖动猫身移动停靠点并持久化；DPI/多显示器 `WM_DISPLAYCHANGE`/DPI 变化后重夹紧；
  - `mode=follow` 完全走上游路径；切模式安全重置状态/恢复光标；
  - `--dock-self-test` 初始跑通基础检查；`--dock-status` 打印状态。
- **验收**：跟随模式 `--self-test` 全绿；`--bench` 数值与基线同量级；停靠模式启动后系统光标正常、猫固定停靠、不跟随；拖动有效且重启后记忆；`git diff --stat` 上游改动集中且可解释。

### H1 — 菜单接入（复用上游 `LiquidGlassMenu`）

- **目标**：只增加「模式」「集成」两个主菜单子菜单，以及原版设置里的「忙碌移动范围（小/中/大/全屏）」「睡眠自然醒」两项；其他原版菜单不变。
- **修改**：`src/tray_menu.h`、`src/main.cpp` 的 `makeTrayCmdIds/getTrayMenuState/handleCommand`、`src/dock/prefs.h`、`menu_bridge.h`。
- **验收**：上游 `--render-menu` / `--self-test` 菜单部分通过；中英文标签正确；点击模式可实时切换并持久化；忙碌移动范围四档 Radio 默认“中”、持久化且传入 MoveDriver；自然醒开关持久化且控制 Sleep 自然醒；集成四个安装/卸载和刷新命令有实际动作（H5 完成前可调用 stub 并输出日志/返回）。

### H2 — A 类原版交互 + 猫身点击规则 + 右键长按毛线球输入/计时 + Idle/Sleep 状态机

- **目标**：在停靠模式 Idle 下恢复 Native 原版交互（原地）；实现猫身点击随机、拖动停靠、右键长按 0.25s 计时与短按 `pawRight`、Sleep 流程与自然醒、`funAnims` 分级控制。
- **修改**：`src/dock/driver.h`、`behavior.h`、`dock.h`、`src/main.cpp` 的输入 seam、`src/cat_controller.h`（`setSleepAfter`）。
- **行为**：§3.1 / §3.3 / §3.6 / §3.9（输入计时与状态机、打断/屏蔽规则）的全部规则；`funAnims` Idle 跟随用户设置、Busy/Sleep 强制 false；进入 Wake 时按 §3.3 处理 BigStretch/恢复；`--dock-simulate-busy 1|0` 可驱动 Busy/Idle 切换（这个任务只需状态切换和 Wake/Sleep，不要求 Busy 池全部动作）。
- **验收**：`--dock-self-test` 覆盖：静止 60s 入睡、关闭自然醒后不自醒、自然醒区间 60–600、点击猫身唤醒、状态源忙唤醒、Sleep 屏蔽其他交互、Idle 点击猫身（先实现从 Busy 池抽 trigger 可执行项/TODO 占位）、点击打断规则、右键短按 <0.25s→pawRight / ≥0.25s 进入右键毛线球状态且长按期间不进 Busy 打断、跟随模式不变。手动验证桌面左/右/中键/三连击/系统忙/剪贴板/文件拖拽/缩放等原地生效。

### H3 — Busy 调度器 + 原地随机动作（Trigger 后端）

- **目标**：状态源忙碌状态机 + 16 项洗牌袋（Move 项先接接口/Mock）+ 原地 10 项可执行；`funAnims` 关闭；点击随机从 Busy 池选。
- **修改**：`src/dock/behavior.h`、`driver.h`、`extension.inl`、`selftest.h`、`state/aggregator.h`（先用 `--dock-simulate-busy` 注入 busy）。
- **行为**：§3.6 进入/退出/空档 3s/初始 0.6s 朝向/洗牌袋不连续重复/超时；原地动作 `trigger`：paw×3、spinFall、purr360、loading、BigStretch、HeadShake、GroomPaw、TailChase；Sleep→Busy 先 Wake；Busy 结束等当前动作；点击猫身 Idle 随机/打断规则。
- **验收**：`--dock-self-test` 的确定性时钟测试：池子 16 项、无连续重复、gap、Busy 进出、Wake 后 Busy、点击打断/忽略/随机；手动 `--dock-simulate-busy 1` 能看到原地动作循环 & funAnims 不干扰。

### H4 — MoveDriver（曲线移动 6 项）+ 右键长按毛线球追逐

- **目标**：实现 `walk / run / roll / yarn / PounceWiggle / WallStretch` 的 Move 驱动与回停靠，并接入 Busy 池与点击随机；同时实现 §3.9 右键长按毛线球追逐（复用同一套 `YarnSession` / 毛线球窗口与追逐逻辑）。
- **修改**：`src/dock/move_driver.h`（含 `YarnSession`：Busy 自动 yarn 与右键长按 yarn 共用）、`driver.h`、`behavior.h`、`src/cat_controller.h`（若需 WallStretch 方向入口）、`selftest.h`。
- **规格**：§3.2 + §3.7（四档移动范围 `busyMoveRange` 的 R、最小距离 `L_min=min(140,0.6R)`（PounceWiggle 提高）、目标距离 `[L_min,R]`/全屏工作区、无单动作上限、P0–P3 直径圆内随机 P1/P2 的四点三次贝塞尔（§3.7 曲线生成）、去程为本回合抽到的 Move 动作、回程独立随机自 walk/run/roll 回程池且仅直线、速度上限/步态安全、按理论时长计算的安全超时）+ §3.9（右键长按：0.25s 计时、按下点出球、660 DIP/s 限速代理追球、`grab` 抱球、松开 `drop` 物理/900ms 淡出、停在原地并更新停靠点、屏蔽与 Busy 等待、动画标定）；参考旧项目 `pet_behavior.h` 的 `moveActionNames / moveCruiseSpeedForLength / moveLegDuration / bezierProgressFactor / sleepSecondsFromUnit` 与 `app_behavior.cpp` 的 Beziers/`pickRoamTarget`/`pickYarnTarget`/`advanceHostLeg`/`updateDockAfterChase` 及 `app_input.cpp` 的 `handleGlobalRightDown/Up`、`app.cpp` 右键 0.25s 放球逻辑；在 Native 上用合成指针 + `cat_controller` 现有 follow/`scroll`/`grab/drop` 实现，不复制动画内核；每个 Busy Move 结束位置回到 `home`（必要时重建控制器复位），右键长按 yarn 结束则更新停靠点为当前猫位置；WallStretch：先走到**随机左/右**屏边缘（贴边）→触发 4.6s → 随机回程动画直线走回；`PounceWiggle`：0.68s 蓄力+冲刺去目标→随机回程动画直线归位。`yarn` 复用现有 `YarnBall` + 毛线球窗口渲染（见 `main.cpp::renderFrame` 毛线球绘制逻辑，需让扩展驱动其显示/物理/淡出）。
- **验收**：`--dock-self-test` 用模拟指针/状态验证 Move 状态机、曲线长度/速度（含 walk 方向校准保持 walk 步态、run 段真实 run）、四档范围的 R 与目标距离 `[L_min,R]`（L_min=min(140,0.6R)、PounceWiggle 单独下限、全屏目标在 work area 内且≥L_min、无单动作距离上限）、去程四点三次贝塞尔（P1/P2 圆∩安全区、x/t 采样、符号随机、越界重采、曲线不出安全区、角度/弧深统计）、去程=抽到的 Move 动作、回程独立随机自 walk/run/roll 且回程直线（不含 yarn）、速度 cap、按理论时长安全超时（长距离不误超时）、单帧位移有界（<150 且无瞬移）、run 段真实处于 `run` 步态、不滑步、归位误差、`wallStretch` 不受 R 限制且随机左/右边缘方向正确、`PounceWiggle` 后接跑、`yarn` 不中断；**右键长按：<0.25s 短按→pawRight；≥0.25s 出球并追（球不吸向爪、proxy 到点+鼻尖≤34×scale+gait idle 才 grab）、移动中球跟随指针且夹在当前屏工作区、松开 drop 淡出 0.9s、猫停在当前位置并持久化新停靠点、Busy 等待按住流程结束**；多 DPI/显示器下边界夹紧；手动 `--dock-simulate-busy 1` 逐档验证 6 项画面自然且均回到停靠点；Busy 16 项完整洗牌循环运行 2–3 分钟无卡死；右键长按追球/抱球/松手/重启记忆手动验证。若实测 run 步态阈值/上限或 660 追球速度有偏差，调整并同步更新 §3.7/§3.9 文档。

### H5 — 状态聚合、安装器与后台轮询

- **目标**：真正接入 opencode / qoder / dsh 状态；菜单命令生效。
- **修改**：新增 `src/dock/state/*`、`extension.inl`、`main.cpp` CLI 转发、`selftest.h`、`bench.h`。
- **来源参考**：旧项目 `C:\Users\72228647\workspace\CatCursor4Win\windows\src\core\{harness_poller,opencode_adapter,qoder_state,qoder_hooks,dsh_state,dsh_patch,json}.{h,cpp}` 与 `assets/dsh-plugin.mjs`、`docs` 中的接入说明；只移植逻辑，头文件化并改前缀/环境变量，测试覆盖失败降级/超时/宽限。
- **验收**：mock opencode HTTP 服务 + 临时 qoder/dsh 状态目录下 `--dock-self-test` 全绿；真实或隔离环境验证安装/卸载/立即刷新命令；Busy 上升沿/下降沿驱动行为正确；后台线程不阻塞 UI、退出可干净回收；内存/CPU 无明显增长。

### H6 — 自测、性能、文档、发布与上游同步演练

- **目标**：可交付的扩展版 fork 发布。
- **内容**：
  - `docs/IMPLEMENTATION_TASKS.md`（本文档）、`docs/ACTIONS.md`（动作分类与触发详表）、`docs/UPSTREAM_SEAMS.md`（逐条 seam 行号/原因/改法）、`docs/README.md`（接入 opencode/qoder/dsh、自然醒、模式、构建测试）；
  - 根 `README.md` / `README_EN.md` 更新为扩展版（保留上游 MIT/致谢/许可；加我们修改说明）；
  - `.github/workflows/dock-release.yml`：push/PR 构建 + 上游 `--self-test` + `--dock-self-test` + 打包 `CatCursor-Native-Windows-x64.zip`（内部保持 `CatCursor.exe`，避免改 `build.ps1`/CI 上游文件；如需改 exe 名另议），只在 `dock-v*` tag 发布；
  - `--dock-bench` 记录停靠模式帧耗时、内存、CPU，与 v1.1.6 基线对比写入文档；
  - 演练 `git fetch upstream && git merge upstream/main`：预期冲突仅 `main.cpp` 小接缝 / `tray_menu.h` 新增块 / `cat_controller.h` 小 seam / 根 README；记录并尽量再缩小冲突。
- **验收**：全量测试与 self-test 通过；busy/idle/sleep 手测与隔离自动化通过；发布包体积/内存仍为轻量级；合并上游演练成功。

---

## 10. 未决/实现时确认的小项（默认按此执行）

- **dsh/qoder 前缀**：默认 `catcursor-dock`（`CATCURSOR_DOCK_*`），集中常量便于以后改名。
- **可执行文件名**：继续用上游 `CatCursor.exe`（不改 `build.ps1` / 上游 release.yml）；Release 资产名可叫 `CatCursor-Native-Windows-x64.zip`。
- **长空闲 60s / Busy 空档 3s / 初始转向 0.6s / 自然醒 60–600s**：内部默认，不做菜单项（自然醒仅加开关）。
- **音量键 meow**：不接入（Native 原生没有）。
- **Busy 池权重**：先均匀洗牌袋 16 项；后续若要“原核心 10 项更常出现”再做权重。
- **WallStretch 原版触发在停靠模式 Idle**：保留在 Idle（边缘停留/停靠贴边时可达）；跟随模式完全按原生。
- **CatController 需要改动时只加公开小入口**，并同步写入 `docs/UPSTREAM_SEAMS.md`；不得重写/替换上游动画计算。
