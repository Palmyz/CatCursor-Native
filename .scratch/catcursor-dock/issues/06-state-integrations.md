# 06: 状态聚合、安装器与后台轮询（H5）

**What to build:** 真正接入 opencode / qoder / dsh 三个状态源：统一聚合任一忙即忙、失败/超时按不忙、短暂宽限去抖；opencode 由后台线程约 1s 用 WinHTTP Basic（opencode）轮询本地 `/api/session/active`，容错且不阻塞；qoder 由 hook 安装/卸载与状态文件 TTL 聚合、`--dock-hook qoder` 处理事件；dsh 由内置插件安装/卸载（备份保留用户配置）与心跳文件聚合。菜单集成命令实际执行并立即刷新；`--dock-status`、`--dock-install/--dock-uninstall`、`--dock-simulate-busy` 全部可用；命名默认 `catcursor-dock` / `CATCURSOR_DOCK_*`。Busy 上升/下降沿正确驱动行为，后台线程干净回收。

**Blocked by:** 04.

**Status:** done（自动自测通过；手工 GUI 验收项见最终说明）

- [x] 聚合器 + mock 源：任一忙即忙、全空闲即空、异常/超时/损坏文件按不忙、宽限去抖正确。
- [x] opencode 服务发现（loopback 校验、环境变量覆盖）+ HTTP Basic + `/api/session/active` 解析；mock HTTP 测试通过；启动与退出不阻塞/不泄漏线程。
- [x] qoder hook 分类/TTL/状态序列化；安装幂等、卸载干净保留其他 hooks；`--dock-hook qoder` 写状态文件。
- [x] dsh 心跳解析/时效/PID 判定；内置插件 `.inc` 安装/卸载保留其他配置并带 `.catcursor-dock.bak`；插件内容与旧项目一致仅改前缀。
- [x] 菜单四个安装/卸载与立即刷新实际执行（幂等，输出结果），`--dock-status` 显示三源与聚合状态。
- [x] `--dock-self-test` 使用临时目录/mock HTTP 全绿；真实或隔离目录验证安装/卸载/刷新；退出线程干净回收；内存/CPU 无明显增长。
