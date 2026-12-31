# CatCursor-Native 停靠模式 · 动作与触发详表

> 本文档描述 `dock-core` 扩展后的实际行为；跟随光标模式（`mode=follow`）完全沿用上游 v1.1.6。
> 规格来源：`docs/IMPLEMENTATION_TASKS.md`；命名统一 `catcursor-dock` / `CATCURSOR_DOCK_*`。

## 1. 模式

| 模式 | 取值 | 行为 |
| --- | --- | --- |
| 停靠模式（默认） | `mode=dock` | 猫固定在停靠点；不替换系统光标、不启动 guard；不跟随真实鼠标；原版交互只在 Idle 生效；状态源忙进入 Busy |
| 跟随光标 | `mode=follow` | 上游原版行为：跟光标、替换光标、guard、全部彩蛋与自动触发 |

- 切换入口：托盘菜单 →「模式」→「停靠模式（默认）/ 跟随光标」。
- 停靠模式鼠标 hook 仍保留，仅用于接收点击/滚轮与命中判断；真实光标不会作为 `pointerMove` 跟随目标。

## 2. 停靠点与拖动

- 默认停靠点：当前主显示器工作区右下角（按 SpriteBox 锚点留边距，不遮任务栏托盘）。
- 左键按住猫身拖动 ≥4 DIP → **最高优先级**打断 Sleep/Waking/Busy/OneShot/Move/右键毛线球（按下即取消右键长按/球），猫跟手移动停靠点（限于当前工作区锚点边界内；拖动期间冻结睡眠/彩蛋），松手保存到 `dock_prefs.txt`（归一化 dockX/dockY + dockMonitor）并重建控制器；随后按实际状态恢复：状态源忙→Busy，空闲→Idle（重计 idle 计时，之后正常自然 Sleep）。
- 朝向：Idle 原地转向真实鼠标位置；Busy 无 Move 时持续面向工作区/屏幕中心；Move 沿路径，Sleep/Waking/OneShot 保持当前朝向。原地转向冻结根位置，不移动停靠点。
- 显示器/DPI/尺寸变化后重新计算工作区并按归一化坐标夹紧；不会出屏或裁猫。
- 猫身命中区域：以猫根位置为中心的水平 ±64×scale、垂直 [-100×scale, +34×scale]。

## 3. 状态机（停靠模式）

```
Idle ──(内核长空闲 60s)──▶ Sleep(lieDown→sleep)
Idle ──(状态源忙)────────▶ Busy(orient 0.6s → 动作 → gap 3s → ...)
Idle ──(点击猫身/右键随机)─▶ OneShot / Move / RightYarn
Sleep ──(点击猫身/自然醒 60–600s)──▶ Waking(full Wake 2.8s) ──▶ Idle（可接 BigStretch）
Sleep ──(状态源忙)───────────────▶ Waking(full Wake 2.8s) ──▶ Busy（不接 BigStretch）
Busy ──(状态源都空闲且当前动作播完 + 3s 宽限)──▶ Idle
```

- `funAnimations` 分级：Idle 恢复用户原版设置；Sleep / Waking / Busy / OneShot / Move / 右键毛线球 / 拖动 强制 `false`（只关闭一次，避免取消显式 `trigger` 的彩蛋/WallStretch）。回到 Idle 后恢复用户设置。
- Idle `setSleepAfter(60s)`；Busy / 宿主动作 `86400s`；Sleep 期间保持。
- 停靠模式不自动改透明度：打字/文本悬停/文本选择/IME 候选框均不触发淡化（仅用户全局透明度生效）；跟随模式保持上游原样。
- 自然醒计时只在控制器真正进入 `sleep` 后开始；关闭「睡眠自然醒」不自醒，重新打开后从当前 sleep 继续计时。

## 4. Idle 原版交互（A 类，原地、不跟随；Busy/Sleep 屏蔽）

| 触发 | 行为 | 备注 |
| --- | --- | --- |
| 桌面左键（非猫身） | `pawLeft` | `press(Left, 猫鼻尖局部坐标)`，不拉走猫 |
| 桌面/猫身右键短按 <0.25s | `pawRight` | 猫身右键不弹菜单；主菜单在托盘右键 |
| 桌面中键 | `pawBoth` | `press(Both)` |
| 左键 650ms 内三连击 | `meow` | 由 `CatController::press` 原生判定 |
| 滚轮 / 横向滚轮 | 原地 `roll` | `scroll()`，不产生位移 |
| 系统忙光标（250ms 轮询） | `loading` 4s → `sit` | 仅 Idle 且用户 `funAnimations` 开 |
| Ctrl+C/X / 剪贴板更新 | 叼纸条 | 原版 `onClipboardCopy` |
| Ctrl+V | 双爪推纸条 + `pawBoth` | 原版 `onClipboardPaste` |
| 拖动文件 / 仅推爪模式（YarnMode=Disabled）拖动 | `stretch` 推姿 | `grab(0,0)`；松手 `drop()` |
| 拖动窗口边框/标题栏缩放 | `stretch` 拔河 | `setResizeTug(true/false)` |
| 拖动选择文本（文本光标，仅跟随模式） | 猫身淡化（原版设置） | 停靠模式屏蔽自动淡化 |
| 猫头快速急戳（真实光标） | 惊吓姿态叠加 | 扩展检测后单帧注入头点，再恢复合成指针（不位移） |
| 停靠点贴任务栏下沿 | 趴边晃尾 | 停靠点距工作区下边界 ≤32 DIP 且 Idle |
| 猫停在屏幕左/右外缘 **或** 真实指针停在最左/右外缘约 1.25s | `WallStretch` | 原版猫贴边条件保留 + 停靠模式下真实指针边缘条件；Idle/funAnimations 开；由控制器 wallEdge 计时触发 |
| 安静约 1s | `idle` → `sit` → 长空闲 60s → `lieDown → sleep` | 内核原生计时 |

**不启用**：音量键 meow（Native 无键盘监听）、左键拖空白处出毛线球（依赖跟光标；停靠模式改右键长按）、快速划动 SpinFall / 抚摸 Purr360（依赖真实指针跟随或划动；仅作随机动作出现）。

## 5. 猫身左键规则

| 当前状态 | 左键单击猫身 |
| --- | --- |
| Sleep（含 lieDown） | 完整 `Wake` 2.8s（Waking 中忽略） |
| Busy | 忽略 |
| Move 进行中（Busy/OneShot/右键毛线球） | 忽略 |
| OneShot 其他宿主动作 / Idle 其他一次性原地动作 | 立即取消（`drop(); trigger(Idle)`）后从 Busy 池 16 项随机一个 OneShot |
| Idle 且无宿主动作（idle/sit/walk 原地转向） | 从 Busy 池 16 项随机一个 OneShot；不改变状态源忙碌状态 |
| 左键拖动 ≥4 DIP | 取消当前宿主动作，拖动猫身移动停靠点，松手保存并重置回 Idle |

- 点击随机为均匀 16 项抽取并避免连续重复；不消耗 Busy 洗牌袋。
- 其他宿主动作包括原生 loading/stretch/paw/meow/spinFall/WallStretch 等非 resting 状态。

## 6. 右键长按毛线球追逐

| 阶段 | 行为 |
| --- | --- |
| 按下（仅 Idle、无 Move/拖动/右键流程） | 记录按下点与时间；不立即出爪 |
| <0.25s 松开 | 仍满足 Idle 条件 → `pawRight`；否则丢弃 |
| 按住满 0.25s | 在按下点（夹紧到目标安全区）出球；不触发 pawRight |
| 按住期间 | 球跟随真实指针并夹紧 `targetRect`；合成指针代理从鼻尖以 `660 × (scale/0.78)` DIP/s 逐帧追球（单帧 ≤145 DIP）；逐帧喂给控制器真实 walk→run 步态 |
| 抓球条件 | 代理到球心 ≤0.05 DIP **且** 猫鼻尖距球 ≤34×scale **且** `FrameOut.state` 为 idle/sit（gait idle）→ `grab(24.65, 17×scale×CE)` 进入抱球（stretch 叠加） |
| 松开（任意阶段） | `drop()` + `releaseVelocity()` 物理抛出并在 900ms 内淡出（`app.yarnActive` 复用原窗口）；猫停在松手瞬间位置；把夹紧后的当前位置写为新停靠点并持久化 `dock_prefs.txt`；`trigger(Idle)` 重置空闲计时 |
| 屏蔽 | 追逐/抱球期间屏蔽桌面点击/滚轮/中键/猫身点击随机/A 类其他触发/点击拖动；不进睡眠；状态源变忙：若按住未满 0.25s 取消右键并进入 Busy；已出球/抱球则等松手流程结束再进 Busy |
| 中途打断 | 进入 Busy/Sleep/拖动会取消尚未出球的右键计时；已出球时等待松手 |

## 7. Busy 池与调度

- 16 项池（均匀洗牌袋，每轮每项一次、跨轮不连续重复，初始乱序）：
  - Move 6：`walk`、`run`、`roll`、`yarn`、`PounceWiggle`、`WallStretch`
  - 原地 10：`pawLeft`、`pawRight`、`pawBoth`、`spinFall`、`purr360`、`loading`、`HeadShake`、`GroomPaw`、`TailChase`、`BigStretch`
- 进入 Busy：`trigger(Idle)` 站起、0.6s 原地转向工作区中心（椭圆指针逐步旋转），随后立即抽首个动作；之后每个动作完成回 resting/回停靠后空档 3s 再抽下一项。
- 原地动作通过 `trigger(ClipId)` 执行；判定完成 = 曾离开 resting 且回到 idle/sit，或 8s 兜底超时。
- 退出 Busy：状态源全部空闲（含 3s 宽限）后等待当前动作完整完成（含 Move 回停靠/淡出），再 `trigger(Idle)`、恢复 60s 长空闲与用户 funAnimations。
- 无状态源时停在 Idle，不影响正常使用。

## 8. 移动（Move）规则

- 四档忙碌移动范围（DIP，`M = min(workW, workH)`）：小 `min(260,0.25M)`、中 `min(480,0.45M)`（默认）、大 `0.70M`、全屏=工作区任意可达点（`targetRect`）。
- 最小目标距离：普通 `L_min=min(140,0.6R)`（全屏 140）；`PounceWiggle` `max(L_min,180)`（不足 180 时 0.75R）；`WallStretch` 不受限。
- 目标采样：小/中/大在 `[L_min, R]` 内，优先工作区中心方向 ±40°，太近放宽 ±75°，再全向；全屏在 `targetRect` 均匀任意点且 ≥140。
- 去程 4 点三次贝塞尔：P0=当前鼻尖，P3=目标；P1/P2 在“以 P0–P3 为直径的圆 ∩ 安全矩形（工作区四周留 90×scale）”内采样：`x1∈[0.08,0.28]L`、`x2∈[0.72,0.92]L`、`|y|=t·√(x(L−x))·L`、`t∈[0.60,1.00]`、符号独立随机；越界整组重采最多 200 次（80 次后逐步缩 t 至 0.3）；极小安全区兜底弦上点。实测：长度 ~1.12×弦长、弧深 ~0.18L、起步/到达角 ~57°、同侧 C 弧约 63%（默认右下停靠+中范围统计）。
- 速度（CC4W-35 非对称加减速，`T=L/(0.783V)`）：`walk` clamp(L/2,110,140)；`run` clamp(L/2,205,capRun)（cap 230/230/320/440）；`roll` clamp(L/2,160,capRoll)（230/230/260/280）；`yarn` 同 `run`；`PounceWiggle` 0.68s 蓄力 + 冲刺；`WallStretch` run 公式最低 205、capRun。
- 去程完成后：到点停稳（idle/sit 或 1.3s）→ 原地逐步转向朝家（7 rad/s，≤1.2s）→ 回程**独立随机** `walk/run/roll` 沿**直线**回停靠点（按所选回程动作公式/cap）；到点 Settle 残余 ≤2 DIP 完成（最多 1.4s，超时则重建控制器锚定 home）。
- `roll`：去程/回程按 leg 进度持续 `scroll(0, delta, now)`，强度 `0.12+0.88·sin²(πu)`，到点前 0.35s 停止滚动输入收尾。
- `yarn`（Busy 版）：出球在 P3 → 沿曲线追球 → 代理到点、鼻尖距球 ≤34×scale 且 idle → `grab` 抱球（stretch）1.2–1.8s → `drop` 淡出 950ms → 回程随机直线归位。
- `PounceWiggle`：`trigger(PounceWiggle)` + 指针保持目标点；原生 0.68s 蓄力后 `startDash` 冲刺到目标；等待到点 resting 后随机回程。
- `WallStretch`：去程目标=当前显示器**物理**左/右外缘（`x=6` 或 `viewW−6`，50/50 随机，不按最近/不按工作区边）；P1/P2 仍在安全矩形，整条曲线在显示器内（P3 在安全区外属 WallStretch 例外）；到边后 `triggerWallStretch(±1)` 播 4.6s（native）→ `trigger(Idle)` 站起 → 随机回程。
- 合成指针单帧限幅 ≤145 DIP；安全超时 = `2×(T_out + T_retEst) + 固定段 + 5s`（回程按最慢 walk 估计，回程阶段再保底），不设固定 15/20s 限制；超时或回位失败重建控制器锚定 home。
- 触发来源：Busy 池的 Move 项（目标参考方向=停靠点→工作区中心）或猫身点击随机抽到的 Move（参考方向=当前朝向）。
- 曲线与范围示意：`preview/curve-circle-preview.png`、`preview/move-range-tiers.png`（`docs/preview/`）。

## 9. 右键/毛线球实现标定

- 追球代理速度：`660 × (scale/0.78)` DIP/s（默认 78 尺寸=660 DIP/s；小=465；大=981），起步与单帧位移受 145 DIP 上限约束，实测进入真实 `run` 步态。
- 抓球判定阈值：鼻尖到球心 ≤`34×scale` 且 `state ∈ {idle, sit}`。
- 抱球 `grab(24.65, 17×scale×CE)` 与上游 `beginYarn` 公式一致。

## 10. 睡眠（Sleep）

- Idle 长空闲（`setSleepAfter(prefs.sleepAfterSec)` 默认 60s 从进入 Idle 计）→ Sit → `lieDown`（2.1s）→ `sleep`（3.6s 循环）。
- 进入 `lieDown/sleep` 后扩展切到 Sleep 并强制 `funAnimations=false`；所有桌面输入/滚轮/剪贴板/系统忙/彩蛋/右键长按/猫身随机全部屏蔽；仅：
  1. 点击猫身（含 lieDown 阶段）→ 完整 `Wake` 2.8s；
  2. 状态源忙上升沿 → 完整 `Wake` → Busy；
  3. 自然醒：进入 `sleep` 后随机 `[sleepWakeMinSec, sleepWakeMaxSec]`（默认 60–600s），受「睡眠自然醒」开关控制。
- 唤醒后：去 Busy 保持 `funAnimations=false` 且不播 BigStretch；去 Idle 恢复用户设置，若开启 `funAnimations` 且冷却 16s 到点则 `trigger(BigStretch)` 接 1.05s 大懒腰，之后回 Idle。

## 11. 状态源与集成

| 来源 | 检测方式 | 命名/路径（默认，支持环境变量覆盖） |
| --- | --- | --- |
| opencode | 后台线程 500ms tick、约 1s WinHTTP GET `/api/session/active`（Basic `opencode:<password>`），`data` 非空对象=忙；回环 `http://127.0.0.1` 校验 | `CATCURSOR_DOCK_OPENCODE_SERVICE` 覆盖，默认 `%USERPROFILE%\.local\state\opencode\service.json` |
| qoder | hooks 写状态文件；TTL 30min；仅全部事件已安装时读取 | 目录 `CATCURSOR_DOCK_QODER_DIR` / `%USERPROFILE%\.qoder`；settings.json hooks 命令 `"<exe>" --dock-hook qoder`；备份 `settings.json.catcursor-dock.bak`；状态 `%CATCURSOR_DOCK_DATA_DIR%\state\qoder.json` |
| dsh | 读 `run/status-*.json`，PID 存活且心跳 5s 内，任一 busy=true | 目录 `CATCURSOR_DOCK_DSH_DIR` / `DSH_HOME` / `%USERPROFILE%\.dsh`；插件 `catcursor-dock-status.mjs`；`cordis.patch.yml` 受管块（`# >>> catcursor-dock-status ...`）；备份 `cordis.patch.yml.catcursor-dock.bak` |
| simulated | `--dock-simulate-busy 0|1` 写 `dock_sim_busy.txt`（或 `CATCURSOR_DOCK_SIM_FILE`），主线程 250ms 读 | 测试/演示 |

- 聚合：任一启用来源忙即忙；失败/超时/损坏一律按不忙；退出 Busy 有 3s 宽限去抖（上升沿立即）。
- 「集成」菜单：安装/卸载 qoder hook、安装/卸载 dsh 插件、立即刷新状态（后台线程立即重读；无后台线程时同步探测）。
- CLI：`--dock-install|--dock-uninstall qoder|dsh`、`--dock-hook qoder`、`--dock-status`、`--dock-simulate-busy 0|1`、`--dock-self-test`、`--dock-bench [秒]`。
