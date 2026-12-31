# 07: 全量自测、性能基线、文档、发布与上游同步演练（H6）

**What to build:** 交付可发布、可维护的停靠模式扩展版：`--dock-self-test` 汇总覆盖 H0–H5 全部验收项；`--dock-bench` 测停靠模式帧耗时/内存/CPU 并与 v1.1.6 基线对比；补齐 `docs/ACTIONS.md`、`docs/UPSTREAM_SEAMS.md`、`docs/README.md` 并更新根 README/README_EN（保留 MIT/上游致谢）；新增 `dock-release.yml`（构建 + 上游 self-test + dock self-test + 打包 `CatCursor-Native-Windows-x64.zip`，内部 exe 仍为 `CatCursor.exe`，`dock-v*` tag 发布）；演练合并上游 `main`，确认冲突仅在预期接缝并记录。

**Blocked by:** 05, 06.

**Status:** done（自动自测通过；手工 GUI 验收项见最终说明）

- [x] `--dock-self-test` 全量通过并写摘要日志；上游 `--self-test` 保持通过。
- [x] `--dock-bench` 输出停靠模式帧耗时/内存，结果写入文档并与 v1.1.6 基线同量级。
- [x] 文档齐全且与实现一致（动作表、逐条 seam 行号/原因、接入/模式/自然醒/范围/构建测试说明、根 README 中英文）。
- [x] `dock-release.yml` 语法有效、包含构建/两套自测/打包/tag 发布；zip 内 exe 名正确。
- [x] `git fetch upstream && git merge upstream/main` 演练成功，冲突仅出现在预期接缝并在 `UPSTREAM_SEAMS.md` 记录。
- [x] 全部验收项复查并给出证据（提交号/测试输出）；可交付候选版本。
