# 待办清单

> 说明：骨架阶段已完成（可编译、可跑测试、`init` 可用）。
> A 层核心逻辑现已全部实现并通过 31 个测试用例；下面保留勾选记录，方便写报告时统计工作量。

## A 同学：底层（`src/commit.cpp` / `src/stage.cpp` / `src/repository.cpp`）

- [x] `Stage::add`：路径规范化 → 读文件 → `sha1Hex` 算 hash → 更新/插入条目 → 保持按 path 排序
- [x] `Stage::addAll`：递归遍历工作区，跳过 `.minigit/`、`build/`、`.gitignore` 命中的文件
- [x] `Repository::writeObject` / `readObject`：对象落 `objects/<2位>/<38位>`（委托给 `ObjectStore`）
- [x] `Repository::add` / `addAll`：串起 `stage_.load() → add → save()`，add 时即把内容写入对象库
- [x] `Repository::status`：工作区 vs 索引 vs HEAD 三方对比，产出 `Untracked/Staged/Modified/Deleted`
- [x] `Repository::commit`：取 HEAD 当 parent → `makeCommitId` → 写对象 → 更新 `refs/heads/<branch>` → 清索引
- [x] `Repository::headCommit`：解析 HEAD → 读分支文件 → 反序列化 Commit
- [x] `Repository::log`：BFS 沿父节点遍历（支持双父合并提交），输出从新到旧
- [x] `Repository::createBranch` / `checkout`：分支名合法性校验、脏工作区保护、快照还原
- [x] `Repository::merge`：三方比较（base/ours/theirs），快进 + 合并提交，冲突抛 `MergeConflictError`
- [x] `.gitignore` 解析：`*` / `**` / `?` / 目录结尾 / 锚定开头 / `!` 取反
- [x] 前置条件检查（未 init 一律 `RepositoryError`）

### A 的进阶项（对应加分项）

- [x] **RAII**：`AtomicFile` —— 析构自动删除临时文件，写入要么全成功要么当没发生
- [x] **动态内存**：`std::unique_ptr<ObjectStore>` 独占管理对象库（`Repository` 析构自动释放）
- [x] **内容寻址存储**：`ObjectStore` 按 SHA-1 寻址、自动去重、二进制用 hex 编码
- [x] **双父提交**：合并提交记录 `parents` 数组，为 `log --graph` 留好数据
- [x] **中文参数支持**：`toUtf8()` 解决 Windows GBK 参数导致的 JSON 崩溃

## B 同学：界面 + 测试（`src/cli.cpp` / `src/main.cpp` / `src/logger.cpp` / `tests/`）

- [ ] `status` 输出美化：两列（暂存/工作区）、颜色、文件计数统计
- [ ] `log` 输出：短 id + 分支 + 相对时间（"3 分钟前"）+ 分页
- [x] `commit` 成功后打印 `[main 3fa1c9d] first commit` 风格摘要（A 先补了最小版，可替换）
- [x] `merge` 冲突时列出冲突文件清单（`main.cpp` 已有 catch 分支）
- [ ] FTXUI 交互界面：主菜单（init/status/add/commit/log/分支树），`MINIGIT_WITH_TUI=ON` 时启用
- [ ] **`log --graph` 分支树**：数据已经具备（`Commit.parent` + 合并提交的 `parents`）
- [ ] 单元测试：`Stage::add` 的重复添加/路径越界、`commit` 的父子链、分支切换、合并冲突（A 已写 `tests/test_a_core.cpp`，可直接扩充）
- [ ] 端到端脚本测试：`tests/e2e/` 下写 `.sh`，串起 init→add→commit→log
- [ ] 错误路径测试：每个异常类型至少一个 `REQUIRE_THROWS_AS`
- [ ] `Logger` 写文件：`.minigit/logs/minigit.log`

## 共同

- [ ] 报告：架构图、契约说明、AI 参与比例统计
- [ ] 性能：1000 个文件 add 的耗时记录（可选加分项）
- [ ] 演示脚本：录一段 3 分钟的完整流程视频
