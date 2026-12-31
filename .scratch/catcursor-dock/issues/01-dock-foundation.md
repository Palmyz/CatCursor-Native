# 01: 停靠基础、模式切换与扩展骨架（H0）

**What to build:** 程序启动后默认进入停靠模式：系统光标保持原生、不启动守护进程、猫固定停在当前显示器工作区右下角且不跟鼠标；可拖动猫身移动停靠点并持久化（重启后保留），DPI/多屏变化时重新夹紧；可在停靠/跟随光标两种模式间安全切换，跟随模式保持上游原版行为。建立集中式扩展入口（DockExtension）、独立配置 `dock_prefs.txt` 与 `--dock-self-test` / `--dock-status` 入口。

**Blocked by:** None (can start immediately).

**Status:** done（自动自测通过；手工 GUI 验收项见最终说明）

- [x] 默认 `mode=dock`；启动不替换/隐藏系统光标、不拉 guard；停靠模式不把真实光标喂给控制器跟随。
- [x] 默认停靠点位于主显示器工作区右下角，猫身完整在工作区内；`dock_prefs.txt`（同目录 + HKCU 备份）读写 `mode/sleepAutoWake/busyMoveRange/dock` 等，上游 `preferences.txt` 格式不变。
- [x] 左键拖动猫身 ≥4 DIP 移动停靠点，松手保存并重置回 Idle；DPI/显示器变化后夹紧不裁切。
- [x] 菜单/接口切到跟随光标时完全走上游路径（光标替换、guard、跟随），切回停靠时恢复系统光标并重置控制器/状态。
- [x] 控制器提供 `setSleepAfter(double)` 小接缝，默认 2.2 保持跟随模式原样。
- [x] `--dock-status` 输出当前模式/停靠点/配置；`--dock-self-test` 已跑通基础检查；上游 `--self-test` 不回归；`--bench` 与 v1.1.6 同量级；上游改动集中在少量接缝。
