# minigit

一个用 **C++20** 写的迷你 Git，支持仓库初始化、暂存区、提交链、分支与合并，带终端 UI 和单元测试。
课程大作业项目，由 A、B 两人并行开发。

> 当前状态：**功能已完成**（A 端核心 + B 端 CLI / 泳道图 / 交互分页；96 个 Catch2 用例、493 条断言全部通过）。
> 常用命令见 [`docs/minigit常用命令.md`](docs/minigit常用命令.md)，验收讲解见 [`docs/验收讲解脚本.md`](docs/验收讲解脚本.md)，接口约定见 [`docs/contract.md`](docs/contract.md)。

## 目录结构

```text
minigit/
├── include/              # 公共头文件（= 两人的接口契约，改动必须双方同意）
│   ├── Exceptions.hpp    #   异常体系：PathError / MergeConflictError / ParseError ...
│   ├── Commit.hpp        #   提交对象 + JSON 序列化
│   ├── Repository.hpp    #   仓库 + 暂存区（Stage）接口
│   ├── Logger.hpp        #   彩色终端输出（B）
│   └── Cli.hpp           #   命令行解析与入口（B）
├── src/
│   ├── commit.cpp        # A：提交对象、SHA-1、JSON 契约
│   ├── stage.cpp         # A：index.json 读写、暂存区
│   ├── repository.cpp    # A：init / add / commit / status / branch / merge / log
│   ├── logger.cpp        # B：输出与配色
│   ├── cli.cpp           # B：子命令分发
│   └── main.cpp          # B：入口 + 全局 try-catch
├── tests/
│   ├── test_stage.cpp    # B：索引读写、排序、非法输入
│   ├── test_repo.cpp     # B：init、路径校验、Commit 契约 + Dummy Test
│   └── TempDir.hpp       # 测试用临时目录 RAII 助手
├── third_party/          # 第三方库（不入库，CMake 自动下载，说明见其 README）
├── docs/
│   ├── contract.md       # ★ 接口契约：JSON Key、异常码、函数前置条件
│   └── todo.md           # ★ A/B 分工待办清单
├── CMakeLists.txt        # 三目标：minigit_core / minigit / test_minigit
├── CONTRIBUTING.md       # ★ 协作规范、分支流程、AI 代码标注模板
├── .clang-format         # 统一格式（4 空格缩进、括号紧跟语句、行宽 100）
└── .gitignore
```

## 环境要求

| 工具 | 版本 | 备注 |
| --- | --- | --- |
| CMake | ≥ 3.20 | 已在 4.5.1 上验证 |
| C++ 编译器 | 支持 C++20 | 已验证 GCC 16.2 (MSYS2 UCRT64)；MSVC 2019+ 亦可 |
| Ninja（可选） | ≥ 1.10 | 有就用，编译比 Make 快一倍；没有就退回 MinGW Makefiles |
| Git | 任意 | 我们用 git 管代码，项目本身也实现 git 的核心概念 |

### 装 CMake（Windows + MSYS2 环境）

本机已在 `D:\Apps\ucrt64\bin\cmake.exe`（4.5.1）装好，命令行直接敲 `cmake --version` 能出版本号就说明就绪。

换台机器时二选一：

```bash
# 方式一：MSYS2 包管理器（推荐，装完即带 ninja）
pacman -S --needed mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja

# 方式二：官方安装包
winget install --id Kitware.CMake -e
```

> 踩坑记录：`pacman` 的 ucrt64 版 cmake 若和系统里的 zlib/openssl 版本不匹配，会以
> `0xC0000135 (STATUS_DLL_NOT_FOUND)` 静默退出。遇到就把 `pacman -Syu` 跑到最新，
> 或直接用官方 Windows 构建覆盖 `ucrt64/bin/cmake.exe`。

## 构建与运行

推荐用 `CMakePresets.json`（生成器、构建目录、并行度都写在里面，两个人环境不同也不会吵）：

```bash
cd minigit
cmake --preset dev              # 配置：Ninja + Debug，生成到 build/
cmake --build --preset dev      # 编译（并行 8 任务）
ctest --preset dev              # 跑测试
```

没有 ninja 的机器用 Make 版预设：

```bash
cmake --preset mingw
cmake --build --preset mingw
```

不想用 preset 的等价老写法：

```bash
mkdir -p build && cd build
cmake -G "Ninja" ..            # 或 -G "MinGW Makefiles"
cmake --build . -j 8
```

> 注意：Windows 上直接敲 `cmake ..` 时，CMake 可能默认选 NMake 生成器然后报
> `nmake 找不到`，所以务必显式 `-G`（或用 preset）。

编译产物就在 `build/` 下：

```bash
./build/minigit init      # 在当前目录建 .minigit/，打印 "Repository init called"
./build/minigit --help    # 查看全部子命令
./build/test_minigit      # 跑 Catch2 测试
```

### 常用 CMake 开关

| 开关 | 默认 | 说明 |
| --- | --- | --- |
| `-DMINIGIT_BUILD_TESTS=OFF` | ON | 关掉测试目标，编译更快 |
| `-DMINIGIT_WITH_TUI=OFF` | ON | 不链接 FTXUI；只写 CLI 时关掉能明显加快编译 |
| `-DMINIGIT_WARNINGS_AS_ERRORS=ON` | OFF | 警告当错误，提交 PR 前建议开一次 |

## 设计要点

1. **三目标分离**：`minigit_core`（A 的底层，静态库）→ `minigit`（B 的 CLI，链接 FTXUI）+ `test_minigit`（B 的测试，链接 Catch2）。
   测试不需要编译 UI 库，编译速度比"一个大 add_executable"快很多；底层只编译一次，主程序和测试的行为天然一致。
2. **契约先行**：`include/` 里的签名和 `docs/contract.md` 里的 JSON Key 是两人的合同，定死之后 A 写实现、B 写调用和测试互不阻塞。
3. **异常即错误码**：底层只 `throw` 不打印，CLI 层统一 catch 并染色输出 —— 退出码 `0/1/2` 分别对应成功、业务错误、用法错误。
4. **数据可读**：`.minigit/index.json`、`objects/*.json` 都是缩进 JSON，出问题可以直接用记事本打开看，答辩时也好讲。

## 两人协作

```bash
git switch -c feat/A-core     # A 的分支
git switch -c feat/B-cli      # B 的分支
git pull --rebase origin main
# 干活 -> clang-format -> 测试 -> commit -> push -> PR -> 对方 review 后合并
```

详细规范（分支、提交信息格式、代码风格、**AI 代码标注模板**）见 [`CONTRIBUTING.md`](CONTRIBUTING.md)。

## 常见问题

**Q：`cmake ..` 卡在下载三方库？**
A：宿舍网访问 GitHub 慢的话，手动下载三个 tar.gz 解压到 `third_party/` 对应目录（详见 `third_party/README.md`），CMake 检测到就跳过联网。

**Q：Windows 终端中文乱码？**
A：`main.cpp` 启动时已经把控制台代码页切到 UTF-8；如果仍乱码，在命令行执行 `chcp 65001`，并把终端字体换成等宽中文字体。

**Q：`cmake` 报 `CMAKE_MAKE_PROGRAM not set`？**
A：说明没装 make。Windows 下要么用 `-G "MinGW Makefiles" -DCMAKE_MAKE_PROGRAM=mingw32-make`，要么改用 Ninja：`-G Ninja`。

**Q：为什么 `.minigit/` 也在 `.gitignore` 里？**
A：项目自己产生的仓库数据不该进版本库，否则 `git status` 会一直脏。
