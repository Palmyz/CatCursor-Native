# 04: Busy 调度器与原地随机池（H3）

**What to build:** 任一状态源忙时进入 Busy：先原地朝屏幕中心约 0.6s，之后按 16 项均匀洗牌袋（Move 6 + 原地 10，不连续重复）抽动作；原地 10 项（paw×3、spinFall、purr360、loading、BigStretch、HeadShake、GroomPaw、TailChase）真实可执行并判定完成/超时；每个动作结束回停靠后空档 3s 再抽下一项。退出 Busy 时等待当前动作完整播完（含 Move 归位）再回 Idle，重置 60s idle 计时并恢复用户 funAnims。Busy 期间屏蔽 A 类外部触发与猫身点击随机；点击猫身打断规则与洗牌池接通（Move 项先经接口/Mock，真实驱动在票 05 接入）。

**Blocked by:** 03.

**Status:** done（自动自测通过；手工 GUI 验收项见最终说明）

- [x] 进入 Busy：Sleep 先 Wake→Busy；0.6s 朝屏幕中心；`setSleepAfter(86400)` 且 funAnims 关闭、清理 edgePerch/wallEdge/systemLoading/loading。
- [x] 16 项洗牌袋：每轮均匀、不连续重复；动作间隔 3s；退出等待当前动作结束再回 Idle。
- [x] 原地 10 项全部可从 Busy 与猫身点击随机触发并回到 resting/推进状态，不卡死。
- [x] 猫身点击规则在 Busy/一次性动作/打断场景全部生效；不改变状态源状态。
- [x] 确定性时钟自测覆盖池子、洗牌、gap、进出、Sleep→Wake→Busy、点击打断/忽略/随机；`--dock-simulate-busy 1` 手测能循环原地动作且无 funAnims 干扰。
