# 贡献指南（CONTRIBUTING）

> 这份文档是我们两人的"协作宪法"。改代码前先读一遍，尤其是 **接口契约** 和 **AI 代码标注** 两节。

## 1. 分工边界

| 目录 / 文件 | 负责人 | 说明 |
| --- | --- | --- |
| `include/Exceptions.hpp` | **共同** | 异常类型只能加，不能删、不能改名 |
| `include/Commit.hpp` | **共同** | 提交对象的字段与 JSON 契约 |
| `include/Repository.hpp` | **共同** | 仓库 + 暂存区的全部公开接口 |
| `include/Logger.hpp` `include/Cli.hpp` | B | B 可以自由扩展，但删改函数要通知 A |
| `src/commit.cpp` `src/stage.cpp` `src/repository.cpp` | **A** | 底层：对象存储、索引、提交链、分支合并 |
| `src/cli.cpp` `src/main.cpp` `src/logger.cpp` | **B** | 界面：参数解析、输出、异常美化 |
| `tests/` | **B** | 单元测试 |
| `CMakeLists.txt` `.clang-format` `docs/` | **共同** | 改动前先在群里说一声 |

**铁律：改 `include/` 下的任何一个函数签名，必须先通知对方并双方同意。** 头文件是两人的合同，单方面改会让对方编译不过。

## 2. 分支与提交流程

```bash
# 首次拉取
git clone <远程仓库地址> && cd minigit

# 干活永远在自己的分支上，不直接推 main
git switch -c feat/A-core        # A 的分支
git switch -c feat/B-cli         # B 的分支

# 每天开工前先同步
git pull --rebase origin main

# 提交
git add <改动的文件>
git commit -m "feat(stage): 实现 add 的文件哈希写入"
git push -u origin feat/A-core
```

合并方式：在 GitHub/Gitee 上发起 Pull Request，**另一个人 review 通过后再合并**。
合并前必须保证：`cmake --build --preset dev` 通过 + `./build/test_minigit` 全绿 + 已跑过 `clang-format`。

### 提交信息格式

```text
<类型>(<范围>): <一句话说明>

类型：feat 新功能 / fix 修 bug / test 测试 / docs 文档 / build 构建 / refactor 重构
范围：stage / repo / commit / cli / log / tests / cmake
示例：feat(repo): 实现 commit 写入 objects 并更新分支引用
```

## 3. 代码规范

- 统一使用仓库根目录的 `.clang-format`，提交前必须格式化：

  ```bash
  clang-format -i src/*.cpp include/*.hpp tests/*.cpp
  ```

  或在 VS Code 里装 clang-format 插件，设置 `"editor.formatOnSave": true`。
- 缩进 4 空格，禁用 Tab；行宽 100；括号紧跟语句（`if (x) {`、函数左括号不另起一行）。
- 命名：类 `PascalCase`、函数 `camelCase`、成员变量 `name_`、常量 `kPascalCase`、宏全大写。
- 每个头文件必须有 `#pragma once`；每个 `.cpp` 必须包含自己对应的头文件。
- 不允许 `using namespace std;`（头文件里更不允许）。
- 错误处理只走 `include/Exceptions.hpp` 里的异常，**禁止** `exit()`、`abort()`、返回 -1 表示错误。
- CLI 输出统一走 `Logger`，**禁止** 在 `cli.cpp` 里直接 `std::cout`。
- 注释写"为什么"，不写"是什么"；公共接口用 `///` 文档注释。

## 4. AI 生成代码标注（大作业硬性要求）

**所有**由 AI 生成（含 AI 补全超过 3 行）的代码，必须在文件顶部或函数上方加上：

```cpp
// ==========================================
// [AI-Generated Code] 生成工具：ChatGPT / GitHub Copilot / Claude
// 功能描述：生成了文件路径校验的底层逻辑 ｜ 人工修改：A同学修复了隐藏目录的边界情况
// ==========================================
```

规则：

1. **生成工具**写真实名字，不要编。
2. **功能描述**一句话说清这段代码干了什么。
3. **人工修改**必须写实际改动；如果完全没改，写"无修改，已逐行理解"。
4. 标注要跟着代码走：复制这段代码到别的文件，标注一起复制。
5. 报告里要能统计出"AI 参与比例"，所以标注不能省、不能造假。

## 5. 测试要求

- 新增/修改底层函数，必须同时补 `tests/` 用例（B 主导，A 可先写草稿）。
- 一个 `TEST_CASE` 只测一件事，名字用中文描述行为，例如 `TEST_CASE("重复 init 抛 RepositoryError")`。
- 测试**不能**依赖当前工作目录，也不能污染项目目录 —— 统一用 `tests/TempDir.hpp` 创建临时目录。
- 提交前本地跑一遍：`./build/test_minigit`。

## 6. 评审清单（Review Checklist）

- [ ] 头文件有没有改动？改了有没有通知对方？
- [ ] JSON 的 Key 是否和 `docs/contract.md` 完全一致？
- [ ] 新错误是否抛了 `Exceptions.hpp` 里的类型（而不是 `std::runtime_error`）？
- [ ] 有没有 `using namespace std;`、魔法数字、硬编码 `.minigit/xxx` 路径？
- [ ] 测试是否全绿？是否覆盖了新增分支？
- [ ] AI 生成部分是否标注？
- [ ] 是否跑过 clang-format？
