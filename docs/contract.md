# 接口契约（Interface Contract）

> **这份文档和 `include/*.hpp` 一起构成 A、B 两人的合同。**
> 任何一方想改字段名、函数签名、JSON Key，必须先改这里 + 改头文件 + 通知对方，三方一致才算数。

## 1. 仓库磁盘布局

初始化后（`minigit init`）目录长这样：

```text
<工作区>/
├── .minigit/
│   ├── HEAD                  # 内容固定格式："ref: refs/heads/main"
│   ├── config.json           # 仓库配置
│   ├── index.json            # 暂存区索引（Stage）
│   ├── logs/                 # 运行日志（B 负责写）
│   ├── objects/              # 对象库：提交对象 + 文件内容对象，全部是 JSON
│   │   └── <2位>/<38位>      # 例：objects/3f/a1c9...（无扩展名，内容是 JSON 文本）
│   └── refs/heads/
│       └── main              # 分支引用，文件内容就是该分支最新 commit id
└── (工作区文件...)
```

所有路径必须通过 `minigit::RepoLayout` 里的常量获取，**禁止**在业务代码里写 `".minigit/xxx"` 字面量。

## 2. 异常契约（`include/Exceptions.hpp`）

| 类型 | `code()` | 谁抛 | 什么场景 |
| --- | --- | --- | --- |
| `MiniGitError` | `E_MINIGIT` | 基类 | 兜底，不要直接抛它 |
| `PathError` | `E_PATH` | A | 路径越界、文件不存在、IO 失败 |
| `RepositoryError` | `E_REPOSITORY` | A | 未 init、重复 init、HEAD 损坏、暂存区为空 |
| `ObjectNotFoundError` | `E_OBJECT_NOT_FOUND` | A | objects/ 里找不到对象、哈希非法 |
| `MergeConflictError` | `E_MERGE_CONFLICT` | A | 合并时同路径内容冲突 |
| `ParseError` | `E_PARSE` | A | JSON 缺字段/类型不符/版本不支持 |
| `UsageError` | `E_USAGE` | **B** | 命令拼错、缺参数、`-m` 为空 |
| `NotImplementedError` | `E_NOT_IMPLEMENTED` | A | 骨架期占位，TODO 清空后删除 |

约定：

- A 只抛前 6 个里的 A 那一列，**不抛 `std::runtime_error`**，也不打印任何东西。
- B 在 `main.cpp` 里按 `UsageError → MergeConflictError → NotImplementedError → MiniGitError → std::exception` 的顺序 catch。
- 退出码：`0` 成功、`1` 业务错误、`2` 用法错误。

## 3. 数据格式契约

### 3.1 `Commit`（`include/Commit.hpp`）

| C++ 字段 | 类型 | JSON Key | 说明 |
| --- | --- | --- | --- |
| `id` | `std::string` | `"id"` | 40 位小写十六进制，`makeCommitId()` 生成 |
| `parent` | `std::string` | `"parent"` | 父提交 id；**根提交是空字符串 `""`**，不是 `null` |
| `branch` | `std::string` | `"branch"` | 提交时所在分支名，如 `"main"` |
| `message` | `std::string` | `"message"` | 提交说明，非空 |
| `author` | `std::string` | `"author"` | 作者，缺省 `"unknown"` |
| `timestamp` | `std::int64_t` | `"timestamp"` | Unix 秒，必须 > 0 |

提交对象 JSON 示例：

```json
{
  "id": "3fa1c9d2b7e4f60a1c2d3e4f5a6b7c8d9e0f1a2b",
  "parent": "",
  "branch": "main",
  "message": "first commit",
  "author": "A",
  "timestamp": 1730000000
}
```

`makeCommitId()` 的规范字符串（A 实现，B 测试时可直接对比）：

```text
commit
parent <parent>
branch <branch>
author <author>
timestamp <timestamp>

<message>
```

#### 3.1.1 对象文件格式（v2）

`Commit` 的 6 个字段是"内存里的样子"，**磁盘上**的对象会在外面包一层壳，
这样才能同时存下"两条父节点"和"这一时刻的文件快照"：

```json
{
  "type": "commit",
  "version": 2,
  "commit": { 6 个字段，见 3.1 },
  "parents": ["<父提交 id>", "<第二个父提交 id，普通提交时数组只有一个元素>"],
  "files": {
    "src/main.cpp": "<文件内容 blob 的 sha1>",
    "README.md": "<文件内容 blob 的 sha1>"
  }
}
```

| Key | 说明 |
| --- | --- |
| `commit` | 3.1 的 6 字段，**Key 名与顺序不变**，B 的打印代码不用改 |
| `parents` | 父提交数组；根提交是 `[]`，普通提交 1 个，合并提交 2 个 |
| `files` | 提交那一刻的"文件快照"：仓库相对路径 → blob 哈希 |

文件内容对象（blob）：

```json
{ "type": "blob", "size": 42, "encoding": "utf-8", "content": "文件原文" }
```

`encoding` 为 `"hex"` 时，`content` 是十六进制串（用于图片等二进制文件，保证 JSON 一定装得下）。

> 兼容性：读取 `parents` 缺失的旧对象时，会回退到 `commit.parent`，所以早先的单父格式不会坏。

### 3.2 `index.json`（暂存区，`class Stage`）

```json
{
  "version": 1,
  "entries": [
    { "path": "src/main.cpp", "hash": "da39a3ee5e6b4b0d3255bfef95601890afd80709", "status": "staged" }
  ]
}
```

| Key | 类型 | 规则 |
| --- | --- | --- |
| `version` | int | 固定 `1`，读到别的值抛 `ParseError` |
| `entries` | array | 必须存在，按 `path` **升序** 保存 |
| `entries[].path` | string | 相对仓库根，**统一用 `/`**，不带 `./` |
| `entries[].hash` | string | 文件内容 SHA-1（`sha1Hex`） |
| `entries[].status` | string | 只能是 `untracked` / `staged` / `unmodified` / `modified` / `deleted` |

前向兼容约定：读取时用 `j.value("key", 默认值)`，新增可选字段不改 `version`；**删改已有字段必须升版本号**。

### 3.3 `config.json`

```json
{ "version": 1, "default_branch": "main", "created_at": 1730000000, "author": "unknown" }
```

### 3.4 `HEAD` / 分支引用

- `.minigit/HEAD` 内容：`ref: refs/heads/main`（一行，结尾换行）。**不直接存 commit id**。
- `.minigit/refs/heads/<分支名>` 内容：该分支最新 commit 的 40 位 id，一行。
- 空仓库时分支文件可以不存在 —— `headCommit()` 返回 `std::nullopt`，不是报错。

## 4. 关键函数契约

### Repository

| 函数 | 前置条件 | 成功 | 失败 |
| --- | --- | --- | --- |
| `init()` | 未初始化 | 建好 `.minigit/` 全部骨架 + 空索引 | 已存在 → `RepositoryError` |
| `isInitialized()` | — | 有 `HEAD` 且有 `objects/` 才算 true | 不抛异常 |
| `normalizePath(p)` | — | 返回 `/` 分隔的相对路径 | 越界/空 → `PathError` |
| `currentBranch()` | — | `"main"` 这类分支名 | detached 返回 `""` |
| `headCommit()` | 已初始化 | `std::optional<Commit>` | 空仓库返回 `nullopt` |
| `add(file)` | 已初始化 | 文件进索引 + 内容进对象库并落盘 | 文件不存在 → `PathError`；`add` 目录等价于递归添加 |
| `addAll()` | 已初始化 | 按 `.gitignore` 扫描后全部暂存 | 无 |
| `status()` | 已初始化 | 返回 未跟踪/已暂存/已修改/已删除（**不返回 unmodified**） | 无 |
| `commit(msg)` | 已初始化、暂存区非空 | 生成对象、更新分支、清空索引 | 空 msg → `UsageError`；空索引 → `RepositoryError` |
| `createBranch(name)` | 已初始化 | 建 `refs/heads/<name>` | 重名/非法名 → `RepositoryError` |
| `checkout(name)` | 已初始化 | 还原目标分支的快照到工作区 | 分支不存在/工作区脏 → `RepositoryError` |
| `merge(name)` | 已初始化 | 快进或三方合并，必要时生成双父提交 | 冲突 → `MergeConflictError`；目标无提交 → `RepositoryError` |
| `log(limit)` | 已初始化 | 从新到旧（BFS + 时间戳），`limit==0` 表示全部 | 无提交返回空 vector |

### Stage

| 函数 | 说明 |
| --- | --- |
| `load()` | 文件不存在 = 空索引（**不报错**），非法 JSON → `ParseError` |
| `save()` | 先写 `index.json.tmp` 再 rename，保证原子性 |
| `entries()` | 只读引用，已按 `path` 升序 |

## 5. 已知简化（写报告时要说明）

1. 提交 id 用 SHA-1 直接算规范字符串；没有 zlib 压缩、没有真正的 tree 对象（`files` 字段承担了 tree 的职责）。
2. 合并提交支持 **两条父节点**（`parents` 数组），但不支持 octopus merge（三条以上）。
3. 合并冲突只做"检测并整体拒绝"，不写 `<<<<<<<` 冲突标记，也不提供 `merge --abort`。
4. 忽略规则支持 `* / ** / ? / 目录结尾 / 开头锚定 / ! 取反`，但不支持 `[a-z]` 字符类。
5. 不支持 detached HEAD 的写操作，只读场景返回空分支名。
6. 文件重命名没有做"相似度识别"，等价于"删旧 + 加新"。
