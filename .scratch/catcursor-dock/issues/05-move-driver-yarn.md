# 05: MoveDriver（6 项）与右键长按毛线球追逐（H4）

**What to build:** 用合成指针逐帧驱动 Native 控制器实现 walk/run/roll/yarn/PounceWiggle/WallStretch 六项移动：去程按当前忙碌移动范围选目标并走“以 P0–P3 为直径的圆 ∩ 屏幕安全矩形内随机 P1/P2”的四点三次贝塞尔；到点停稳、原地转向朝家、独立随机 walk/run/roll 走直线回停靠；速度按动作公式/档位 cap 与旧 CC4W-35 非对称加减速；不设固定超时，用理论时长安全超时；回位误差 ≤2 DIP。yarn 走追球→鼻尖距离+gait idle→grab 抱球 1.2–1.8s→drop 淡出 0.95s→回程；WallStretch 等概率去左/右边缘→4.6s→回程；PounceWiggle 0.68s 蓄力冲刺。同时实现停靠模式 Idle 右键长按 ≥0.25s 毛线球：球在按下点/跟随指针且夹紧工作区，660 DIP/s 限速代理追球，满足条件才 grab，松手 drop 淡出并把猫当前位置夹紧保存为新停靠点；期间屏蔽其他交互/不睡眠，状态源忙等待流程结束。

**Blocked by:** 04.

**Status:** done（自动自测通过；手工 GUI 验收项见最终说明）

- [x] 四档范围公式、L_min、PounceWiggle 独立下限、全屏工作区取点、目标采样与边界夹紧；切换档位只影响新 Move。
- [x] 去程四点三次贝塞尔采样（x1/x2/t/独立符号/越界重采）、曲线不出安全区、C 弧/S 摆比例与几何性质符合规格；回程直线随机自 walk/run/roll（不含 yarn）。
- [x] 速度/步态：walk 110–140；run/roll/yarn/Pounce/WallStretch 按公式与 cap；roll 到点前 0.35s 停 scroll；run 段真实进入 run 步态；合成指针单帧位移 <150 且无瞬移。
- [x] 六项动作接入 Busy 池与点击随机；到点停稳、转向、回程、归位误差 ≤2 DIP、安全超时仅兜底。
- [x] `yarn` 抱球/淡出/回程完整；`WallStretch` 随机左右边缘方向正确；`PounceWiggle` 后正常冲刺并回程；不卡死。
- [x] 右键长按毛线球完整流程：球不被吸向爪、代理逐帧追球、grab 条件、松手 drop/淡出/新停靠点持久化、输入屏蔽与 Busy 等待。
- [x] `--dock-self-test` 覆盖以上几何/状态/回放/边界；`--dock-simulate-busy` 逐档手测 6 项画面自然并回到停靠；16 项循环 2–3 分钟不卡死。
