# minigit 常用命令手册

> 适用版本：`minigit 0.1.0`（本仓库当前实现）。
> 所有示例默认在仓库根目录（即包含 `.minigit/` 的那个文件夹）里执行。

---

## 1. 先找到程序入口

| 方式 | 操作 |
| --- | --- |
| 最省事（推荐） | 双击 `D:\MINIGIT\start-minigit.bat`。它会把 `minigit\build` 加进当前窗口的 `PATH`，进入已有的 `D:\demonstration` 仓库目录（不清空文件），之后直接输入 `minigit status`、`minigit log --graph` 这类命令即可 |
| 手动敲完整路径 | 打开任意终端，执行 `D:\MINIGIT\minigit\build\minigit.exe <命令>` |
| 看自动演示 | 双击 `D:\MINIGIT\run-demo.bat`，会自动跑一遍完整流程（不进入交互输入） |

> `start-minigit.bat` 和 `start-minigit.ps1` 要放在同一目录；`run-demo.bat` 和 `demo-minigit.ps1` 同理。

---

## 2. 命令速查表

| 命令 | 别名 | 作用 | 常用写法 |
| --- | --- | --- | --- |
| `init` | — | 在当前目录创建仓库（`.minigit/`） | `minigit init` |
| `status` | `st` | 查看工作区相对暂存区 / 上次提交的变化 | `minigit status` |
| `add` | — | 把指定文件、目录加入暂存区 | `minigit add README.md` |
| `add -a` | `--all` | 把工作区所有未忽略的改动加入暂存区 | `minigit add -a` |
| `commit` | `ci` | 把暂存区内容记成一次提交 | `minigit commit -m "说明" --author "名字"` |
| `log` | — | 查看提交历史（默认从新到旧） | `minigit log -n 5` |
| `log --graph` | `-g` | 以泳道图查看分支与合并历史 | `minigit log --graph` |
| `branch` | `br` | 列出分支 / 新建分支 | `minigit branch`、`minigit branch dev` |
| `checkout` | `co`、`switch` | 切换到某个分支 | `minigit checkout dev` |
| `merge` | — | 把指定分支合并进当前分支 | `minigit merge dev` |
| `help` | `-h`、`--help` | 打印帮助（不写命令也会打印） | `minigit --help` |
| `--version` | — | 打印版本号（当前为 `minigit 0.1.0`） | `minigit --version` |

---

## 3. 全局选项与书写规则

### 3.1 选项总表

| 选项 | 作用 |
| --- | --- |
| `-h`、`--help` | 显示帮助并退出（退出码 0） |
| `--version` | 显示版本号并退出 |
| `-v`、`--verbose` | 打开 Debug 级别日志：屏幕上多出 `[debug] ...`，同时写入 `.minigit/logs/minigit.log` |
| `--color` / `--no-color` | 强制开启 / 关闭颜色。默认只在终端（TTY）里上色；管道、重定向、设置了 `NO_COLOR` 时自动关闭 |
| `-a`、`--all` | 仅用于 `add`：添加全部文件 |
| `-m`、`--message`、`--msg` | 仅用于 `commit`：提交说明（必填） |
| `--author <名字>` | 仅用于 `commit`：提交作者，不写默认为 `unknown` |
| `-n`、`--max-count`、`--count` | 仅用于 `log`：最多显示 N 条；`0` 或省略表示全部 |
| `-g`、`--graph` | 仅用于 `log`：画提交泳道图 |
| `--oneline` | 仅用于 `log`：每条提交压成一行 |
| `--no-pager` | 仅用于 `log --graph`：不进交互分页器，一次性打印全部 |

### 3.2 写法规则

| 规则 | 说明 | 示例 |
| --- | --- | --- |
| 子命令别名 | `st` / `ci` / `co` / `switch` / `br` 会先归一成正式命令名 | `minigit st` = `minigit status` |
| 短选项可捆绑 | 多个短开关可合写 | `minigit add -a -v` = `minigit add -av` |
| 短选项可连写值 | `-m` 后可不加空格 | `minigit commit -m"第一次提交"` |
| 长选项可用等号 | `--选项=值` | `minigit commit --message="第一次提交"`、`minigit log --max-count=5` |
| `--` 终止符 | `--` 之后的全部内容一律当作位置参数（文件路径），不再当选项解析 | `minigit add -- -笔记.txt`（文件名本身以 `-` 开头时） |
| 单独的 `-` | 当作普通位置参数处理 | — |
| 路径规范化 | `add` 的参数会按仓库根转成相对路径，统一用 `/`，去掉 `./`；越出仓库的路径（如 `../x`）会被拒绝 | `minigit add .\src\main.cpp` 会记成 `src/main.cpp` |
| 选项位置 | 选项放在命令前后都可以（`-v` 常用在命令前） | `minigit -v status` |

### 3.3 退出码

| 退出码 | 含义 | 典型情况 |
| --- | --- | --- |
| `0` | 成功 | 命令正常执行，包括 `checkout` 到当前分支这类幂等操作 |
| `1` | 业务错误 | 未初始化、文件不存在、冲突、无法提交等 |
| `2` | 用法错误 | 未知命令 / 未知选项、`commit` 没写 `-m`、参数个数不对等（同时会打印帮助） |

---

## 4. 分命令详解

### 4.1 `minigit init` —— 初始化仓库

```bat
minigit init
```

- 在当前目录创建 `.minigit/`，包含：`HEAD`、`config.json`、`index.json`、`objects/`、`refs/heads/`、`logs/`。
- 初始分支为 `main`，`HEAD` 内容为 `ref: refs/heads/main`。
- 不会改动当前目录已有的普通文件。
- 重复执行会报错：`仓库已经存在，不需要重复初始化: ...`。
- 成功提示：`Repository init called`。

> 命令始终把**当前工作目录**当作仓库根（不会自动向上找 `.minigit/`）。所以请在 `.minigit/` 所在的目录里执行命令；切到子目录后再运行会被当成未初始化。`start-minigit.bat` 已自动 `cd` 到 `D:\demonstration`（已有演示仓库，不会清空；若该目录不存在则回退到 `playground\live`），省去手动切换。

---

### 4.2 `minigit status`（别名 `st`）—— 查看状态

```bat
minigit status
```

输出格式：

```text
状态  (A 新增 / M 修改 / D 删除 / ?? 未跟踪)
  A  src/main.cpp
  M  README.md
  ?? notes.txt
```

| 标记 | 含义 |
| --- | --- |
| `A ` | 已暂存（暂存区和上次提交不同：新文件或修改后已 `add`，等待 `commit`） |
| `M ` | 已修改，但还没有 `add` 进暂存区 |
| `D ` | 已删除：工作区里没有，但暂存区或上次提交里存在 |
| `??` | 未跟踪：从没被提交过的新文件 |

补充说明：

- 和上次提交完全一致、暂存区里也没有变化的文件**不会显示**（和 Git 风格一致）。
- 全部干净时显示：`工作区干净，没有需要提交的改动`。
- 输出按路径升序排列。
- 目前 `status` 结果是"三处对比后的简化单列"，不区分 Git 的暂存区 / 工作区两列。

---

### 4.3 `minigit add` —— 加入暂存区

#### 添加指定文件

```bat
minigit add README.md
minigit add src\main.cpp README.md
```

- 支持一次写多个文件。
- 支持直接写目录：`minigit add src` 会递归添加 `src` 下所有未被忽略的普通文件。
- `add` 的瞬间就会把文件内容存进 `.minigit/objects/`（内容冻结），之后再改文件不会影响这次已经暂存的内容，需要重新 `add`。
- 路径不存在会报 `PathError`；路径跳到仓库外（如 `..\x.txt`）也会被拒绝。
- 成功提示：`已加入暂存区: N 个文件`。

#### 添加全部（`-a` / `--all`）

```bat
minigit add -a
minigit add --all
```

- 递归扫描整个工作区，跳过 `.minigit/` 本身以及被 `.gitignore` 规则忽略的文件 / 目录。
- 被忽略的目录整棵子树都不会进入，不会白白遍历 `build/` 这类大目录。
- 成功提示：`已把所有改动加入暂存区`。
- 不写文件名也不加 `-a` 时报用法错误：`add 需要至少一个文件路径，或者用 add -a 添加全部`。

#### 忽略规则简述

在仓库根目录放 `.gitignore`，每行一条规则：

| 写法 | 含义 |
| --- | --- |
| `*.log` | 任意目录下以 `.log` 结尾的文件（`*` 不跨 `/`） |
| `build/` | 只匹配目录，且该目录下内容一并跳过 |
| `/dist` | 开头 `/` 表示锚定在仓库根（只匹配根下的 `dist`） |
| `temp` | 匹配任意层级的同名文件或目录 |
| `**/cache` | `**` 可跨目录匹配 |
| `debug?.txt` | `?` 匹配单个字符 |
| `!important.log` | 取反：重新包含（后写的规则覆盖先写的） |

> 内建规则还会忽略 `.minigit/` 自身。规则不支持 `[a-z]` 这种字符类。

---

### 4.4 `minigit commit`（别名 `ci`）—— 提交

```bat
minigit commit -m "第一次提交"
minigit commit -m "修复登录问题" --author "A同学"
minigit ci -m "简写别名"
```

- `-m` 必填；不写会报 `commit 需要 -m "提交说明"`（用法错误，退出码 2）。
- `--author` 可省略，默认 `unknown`。
- 提交内容 = **上次提交的完整快照** + **暂存区里记录的改动**，不是只提交这次 `add` 的文件。因此即使只 `add` 了一个文件，其他已跟踪文件仍保留在快照里。
- 暂存区为空时拒绝提交：`暂存区是空的，先 add 再 commit`。
- 提交成功后：生成一个提交对象（存在 `.minigit/objects/` 中，文件名是 40 位 SHA-1），当前分支引用挪到新提交，**暂存区自动清空**。
- 成功输出：`[main 3da6582] 第一次提交`（分支名 + 7 位短 id + 说明）。
- 不得不提的细节：如果某个文件先 `add` 进暂存区、之后又在磁盘上删掉了，提交时会把这个路径从快照里去掉（记作删除）。

---

### 4.5 `minigit log` —— 查看历史

#### 普通列表

```bat
minigit log
minigit log -n 5
minigit log --oneline
```

- 从当前 `HEAD` 出发沿父提交遍历（BFS），合并历史里同一提交只输出一次，按时间从新到旧排列。
- 默认每条显示：`短id  分支名  提交说明`。
- `--oneline`：只显示 `短id 提交说明`。
- `-n N` / `--max-count N` / `--count N`：限制条数，`0` 或省略为全部。
- 没有任何提交时提示 `还没有任何提交`。

#### 泳道图

```bat
minigit log --graph
minigit log --graph --oneline
minigit log --graph --no-pager
minigit log -g --oneline -n 20
```

输出效果（`--oneline` 示例，实际带颜色）：

```text
● 3da6582 (HEAD -> main) Merge branch 'dev'
│ ● c80ea60 (dev) dev commit
● │ 118528b main commit
│ /
● a841b7f initial commit
```

- 每个分支占一列彩色泳道；分叉和汇合处用 `/`、`\` 连接；节点显示短 id，分支标签形如 `(HEAD -> main, dev)`。
- 默认还显示作者与相对时间（`刚刚` / `N 分钟前` / `N 小时前` / `N 天前`，超过 7 天显示日期）；`--oneline` 会压成一行。
- 在真实终端里默认进入**交互分页器**；管道、重定向、`--no-pager` 时自动一次性打印纯文本。
- 终端较窄时自动隐藏次要列（作者、时间、分支标签）并截断消息，避免折行错位。
- `--color` / `--no-color` 可以覆盖自动探测。

#### 交互分页器按键

| 按键 | 作用 |
| --- | --- |
| `↑` / `↓`、`k` / `j` | 上移 / 下移一行 |
| `PgUp` / `PgDn`、`b` / `f`、空格 | 上翻 / 下翻一页 |
| `Home` / `End`、`g` / `G` | 跳到开头 / 结尾 |
| 鼠标滚轮 | 上下滚动 |
| `q` / `Q` / `Esc` | 退出分页器 |

---

### 4.6 `minigit branch`（别名 `br`）—— 分支

```bat
minigit branch          :: 列出全部分支
minigit branch dev      :: 基于当前提交新建 dev 分支
minigit br              :: 别名
```

- 不带参数时列出所有分支，当前分支前带 `*`。
- 带一个参数时创建分支：只是新建一个文件 `.minigit/refs/heads/<名字>`，内容为当前 `HEAD` 的提交 id，**不会切换过去**。
- 重名会报错：`分支已经存在: dev`。
- 还没有任何提交时也能建分支，此时分支文件为空（空分支）。
- 名称限制：不能以 `-`、`/`、`.` 开头，不能以 `/`、`.` 结尾，不能包含 `..` 或 `//`，只能包含字母、数字、`.`、`_`、`-`、`/`、`:`。校验失败抛出 `RepositoryError`。

---

### 4.7 `minigit checkout`（别名 `co`、`switch`）—— 切换分支

```bat
minigit checkout dev
minigit co main
minigit switch dev
```

执行步骤与约束：

1. 目标分支必须存在（`分支不存在: xxx`）。
2. 如果已经在目标分支上：提示 `已经在分支 dev 上了`，什么也不做（退出码 0）。
3. **脏工作区保护**：只要存在除"未跟踪文件"之外的改动（`A`、`M`、`D` 任一），就拒绝切换并提示 `工作区还有未提交的改动（<路径>），请先 commit 或撤销后再切换分支`。未跟踪文件不算，允许留在工作区。
4. 把工作区改成目标分支最新提交的样子：
   - 目标快照里的每个文件，从对象库原样还原到磁盘（覆盖写，走原子写盘）；
   - **当前提交有、目标提交没有的已跟踪文件会被删除**；
   - 未跟踪的个人文件不会被删除。
5. 切换 `HEAD` 指向目标分支，并清空暂存区（切换后索引与分支最新提交一致，没有待提交内容）。
6. 成功提示：`已切换到分支: dev`。

> 注意：如果切换到一个"还没有任何提交的空分支"，目标快照为空，会把当前所有已跟踪文件从工作区删掉（未跟踪文件保留）。切换前请确认该分支已有内容，或先 `commit` 好再切。

---

### 4.8 `minigit merge` —— 合并分支

```bat
minigit merge dev     :: 把 dev 合并进当前所在分支
```

合并逻辑（`dev` 是被合并方，当前分支是接收方）：

| 情况 | 行为 | 提示 |
| --- | --- | --- |
| 两边指向同一个提交 | 直接返回 | `两个分支指向同一个提交，无需合并` |
| 当前分支还没有提交（空分支） | 直接把当前分支指针挪到 `dev` 的最新提交（快进） | `空分支合并 dev：已直接快进到 xxxxxxx` |
| `dev` 已完全包含在当前分支里 | 无需操作 | `分支 dev 的内容已经全部包含在当前分支里，无需合并` |
| 当前分支是 `dev` 的祖先 | 快进：当前分支指针前移到 `dev` 最新提交，**不产生合并提交** | `快进合并 dev -> xxxxxxx` |
| 两边分叉 | 找最近共同祖先 `base`，按 `base / 当前分支(ours) / 对方(theirs)` 三方比较每个文件，能自动合并 | 生成双父提交，说明为 `Merge branch 'dev'` |
| 分叉且有冲突 | **整体拒绝**：工作区、暂存区、分支引用全部不动，列出冲突文件 | 抛 `MergeConflictError`，退出码 1 |
| 目标分支无提交 | 报错 | `分支 dev 还没有任何提交，没有可合并的内容` |

三方比较规则（对每个路径）：

- 只有一边改了、另一边没改 → 取改的那边；
- 两边都改成同样的内容 → 取该内容；
- 一边删了、另一边没改 → 删除；另一边改了 → 冲突；
- 两边都改且不同 → 冲突。

冲突时输出形如：

```text
合并 dev 时发现 1 个冲突文件：
  src/main.cpp
存在合并冲突，请手动修改冲突文件后重新 add + commit
```

当前实现不写 `<<<<<<<` 冲突标记，也不会留下半合并状态；冲突后需要你手动把文件改成想要的结果，重新 `add`、`commit`，再自行决定再次合并。

成功提示：`已合并分支: dev`（快进情况会先打印 `快进合并 ...`）。

---

## 5. 典型工作流示例

### 5.1 从零开始（单分支）

```bat
mkdir myproj
cd myproj
minigit init

echo # 我的项目 > README.md
echo hello > a.txt
minigit status
minigit add -a
minigit status
minigit commit -m "第一次提交" --author "A同学"
minigit log --oneline
```

### 5.2 分支开发 + 合并

```bat
:: 在已有提交的仓库里
minigit branch dev
minigit checkout dev
echo dev 的功能 > dev.txt
minigit add -a
minigit commit -m "dev 上完成功能" --author "B同学"

minigit checkout main
echo main 的更新 > main.txt
minigit add -a
minigit commit -m "main 上更新" --author "A同学"

minigit merge dev
minigit log --graph --oneline --no-pager
minigit branch
minigit status
```

### 5.3 查看日志与调试

```bat
minigit -v status              :: 打开 Debug 日志
minigit log --graph -n 10      :: 最近 10 条，带泳道图
minigit log --graph --no-pager :: 不进分页器，直接打印
```

`-v` 日志同时追加到 `.minigit/logs/minigit.log`，每行带毫秒时间戳和级别（`[DEBUG]`、`[INFO]` 等）。注意日志文件只在"当前目录或它的某个上级目录存在 `.minigit/logs/`"时才挂载。

---

## 6. 磁盘结构速查

执行各条命令后可以打开这些文件对照理解：

```text
.minigit/
├── HEAD                     文本，内容如 "ref: refs/heads/main"
├── config.json              版本、默认分支、创建时间、默认作者
├── index.json               暂存区：{ "version": 1, "entries": [ {path, hash, status} ] }
├── refs/heads/<分支名>      文本，内容是该分支最新提交的 40 位 id
├── objects/<前2位>/<后38位>  JSON 对象：文件内容 blob 或提交 commit
└── logs/minigit.log         -v 时写入的调试日志
```

- 所有文件都是缩进 JSON 或纯文本，可直接用记事本 / VS Code 打开查看。
- 文件内容相同的 blob 只存一份（按内容 SHA-1 命名，天然去重）；二进制文件以 `"encoding": "hex"` 形式存储。
- 提交对象里 `parents` 是数组：普通提交 1 个父，根提交 0 个，合并提交 2 个；`files` 是该时刻仓库的完整文件清单（路径 → blob 哈希）。

---

## 7. 常见提示与排查

| 现象 / 提示 | 原因与处理 |
| --- | --- |
| `仓库尚未初始化` 类错误 | 当前目录（或上级）没有 `.minigit/`，先 `minigit init` |
| `暂存区是空的，先 add 再 commit` | 修改后没 `add`，或上次 `commit` 已清空暂存区；先 `minigit add -a`（或指定文件） |
| `commit 需要 -m "提交说明"` | 补上 `-m "说明"` |
| `工作区还有未提交的改动（...），请先 commit 或撤销后再切换分支` | 先 `commit` 当前改动；未跟踪文件不影响切换 |
| `分支已经存在: dev` | 换一个分支名，或直接 `minigit checkout dev` |
| `合并 dev 时发现 N 个冲突文件` | 合并被整体拒绝；手动修改冲突文件后 `add` + `commit` |
| `未知命令` / `未知选项` | 检查拼写；`minigit --help` 查看全部命令与选项（退出码 2） |
| `add` 提示路径越界 | 不能添加仓库外的路径；请在仓库目录内使用相对路径 |
| 中文显示乱码 | 程序启动时已把控制台代码页切到 UTF-8；仍有问题可在终端执行 `chcp 65001` 并改用中文等宽字体 |
| 想看命令到底改了什么 | 加 `-v`，同时用 VS Code 打开 `.minigit/index.json`、`.minigit/refs/heads/<分支>` 和 `.minigit/logs/minigit.log` 对照 |

---

## 8. 目前尚未提供的命令

以下常见 Git 命令在 minigit 中**没有实现**，不要照搬 Git 习惯使用：

- `diff`、`rm`、`reset`、`restore`、`stash`、`tag`、`show`、`reflog`
- `remote`、`push`、`pull`、`clone`、`fetch`
- `rebase`、`cherry-pick`、`revert`
- 只支持两条父提交的普通合并，不支持三条及以上分支同时合并（octopus merge）
- 忽略规则不支持 `[a-z]` 这类字符类
- 没有 mtime / size 缓存，`status` 每次重新读文件算哈希
- 合并冲突不生成冲突标记文件

---

## 9. 一页备忘（可直接抄走）

```bat
:: 初始化
minigit init

:: 日常
minigit status
minigit add -a
minigit commit -m "说明" --author "名字"

:: 看历史
minigit log -n 10
minigit log --graph --oneline

:: 分支
minigit branch dev
minigit checkout dev
minigit switch main
minigit merge dev

:: 调试
minigit -v status
minigit --help
minigit --version
```
