# 03: Idle 原版交互、猫身点击/拖动、右键计时与睡眠（H2）

**What to build:** 停靠模式 Idle 且无宿主动作时，桌面左键/右键短按/中键/三连击/滚轮/系统忙/剪贴板/拖文件或仅推爪/窗口缩放/任务栏趴边/边缘 WallStretch/猫头急戳等原版交互原地生效；Busy/Sleep 期间屏蔽。猫身左键：Sleep 时完整 Wake，Busy 忽略，Move 进行中忽略，其他宿主动作立即取消后从 Busy 池随机；Idle 时从 Busy 池随机播一次性动作，拖动 ≥4 DIP 移动停靠点。睡眠：Idle 60s→sit→lieDown→sleep，屏蔽其他交互；点击猫身/状态源变忙/60–600s 自然醒（开关控制）统一完整 2.8s Wake；去 Idle 时按规则衔接 BigStretch，去 Busy 不接。右键：<0.25s→pawRight；≥0.25s 进入右键毛线球流程（本票完成输入/计时/状态挂接，追逐细节在票 05）。

**Blocked by:** 01, 02.

**Status:** done（自动自测通过；手工 GUI 验收项见最终说明）

- [x] Idle 停靠时左/右/中键原地出爪、三连击 meow、滚轮原地 roll、系统忙 loading、复制/粘贴纸条、文件拖/缩放 stretch、趴边、WallStretch 边缘彩蛋可用且不移动停靠点。
- [x] `funAnims` 分级：Idle 用用户设置；Busy/Sleep 强制关闭；Wake 后按去向恢复。
- [x] Sleep 状态机：60s 入睡、自然醒随机区间 60–600、关闭开关后不自醒、点击唤醒、状态源忙唤醒、Sleep 屏蔽其他交互、BigStretch 规则。
- [x] 猫身左键规则全部实现（Sleep 唤醒 / Busy 忽略 / Move 忽略 / 其他动作取消后随机 / Idle 随机一次性 / 拖动移动停靠点）。
- [x] 右键短按/长按 0.25s 阈值正确；长按不触发 pawRight；Sleep/Busy/宿主动作中右键长按不触发出球；长按期间状态源变忙不打断流程。
- [x] `--dock-simulate-busy 1|0` 能切换 Idle/Busy 进入退出；`--dock-self-test` 覆盖上述状态机；跟随模式不回归。
