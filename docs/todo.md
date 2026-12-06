# 待办清单（骨架阶段结束后从这里接活）

> 说明：骨架版已经把"公共基础设施 + 契约"全部打通（可编译、可跑测试、`init` 可用）。
> 下面列的是两人接下来各自要填的肉。**每完成一项就把 `[ ]` 改成 `[x]`，并删掉代码里的对应 `TODO` 注释。**

## A 同学：底层（`src/commit.cpp` / `src/stage.cpp` / `src/repository.cpp`）

- [ ] `Stage::add`：路径规范化 → 读文件 → `sha1Hex` 算 hash → 更新/插入条目 → 保持按 path 排序
- [ ] `Stage::addAll`：递归遍历工作区，跳过 `.minigit/`、`build/`、`.gitignore` 命中的文件
- [ ] `Repository::writeObject` / `readObject`：对象落 `objects/<2位>/<38位>`，读写走 JSON
- [ ] `Repository::add` / `addAll`：串起 `stage_.load() → add → save()`
- [ ] `Repository::status`：工作区 vs 索引 vs HEAD 三方对比，产出 `Untracked/Staged/Modified/Deleted`
- [ ] `Repository::commit`：取 HEAD 当 parent → `makeCommitId` → 写对象 → 更新 `refs/heads/<branch>` → 清索引
- [ ] `Repository::headCommit`：解析 HEAD → 读分支文件 → 反序列化 Commit
- [ ] `Repository::log`：沿 parent 回溯，输出从新到旧
- [ ] `Repository::createBranch` / `checkout`：分支名合法性校验、脏工作区保护
- [ ] `Repository::merge`：三方比较；同路径内容不同抛 `MergeConflictError`
- [ ] `.gitignore` 解析（最简：逐行字符串前缀匹配 + `#` 注释）
- [ ] 给上面每个函数补"前置条件"检查（未 init 一律 `RepositoryError`）

## B 同学：界面 + 测试（`src/cli.cpp` / `src/main.cpp` / `src/logger.cpp` / `tests/`）

- [ ] `status` 输出美化：两列（暂存/工作区）、颜色、文件计数统计
- [ ] `log` 输出：短 id + 分支 + 相对时间（"3 分钟前"）+ 分页
- [ ] `commit` 成功后打印 `[main 3fa1c9d] first commit` 风格摘要
- [ ] `merge` 冲突时列出冲突文件清单（红色），提示解决步骤
- [ ] FTXUI 交互界面：主菜单（init/status/add/commit/log/分支树），`MINIGIT_WITH_TUI=ON` 时启用
- [ ] 单元测试：`Stage::add` 的重复添加/路径越界、`commit` 的父子链、分支切换、合并冲突
- [ ] 端到端脚本测试：`tests/e2e/` 下写 `.sh`，串起 init→add→commit→log
- [ ] 错误路径测试：每个异常类型至少一个 `REQUIRE_THROWS_AS`

## 共同

- [ ] 报告：架构图、契约说明、AI 参与比例统计
- [ ] 性能：1000 个文件 add 的耗时记录（可选加分项）
- [ ] 演示脚本：录一段 3 分钟的完整流程视频
