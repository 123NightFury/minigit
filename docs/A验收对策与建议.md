# A 端验收对策与建议

> 对照验收流程：① 小组介绍框架 → ② 演示功能 → ③ 组员讲模块/问题 → ④ 助教提问（功能实现、设计思路、修改扩展）。  
> A 负责范围：`Exceptions`、`Commit` + `sha1Hex`、`ObjectStore`、`Stage`、`IgnoreRules`、`Repository`（init / status / add / commit / branch / checkout / merge / log）、`AtomicFile`、`Encoding`。  
> B 负责范围：`Cli`、`ArgumentParser`、`Logger`、`CommitGraph`、`GraphRender`、`GraphViewer`、`main`。  
> 下文行号以当前版本为准，回答时能打开对应文件最好。

---

## 1. 四个环节的对策

### ① 小组介绍：A 只讲清一件事——“数据怎么存、怎么算、怎么不丢”

建议 30 秒话术：

> “我做的是核心库。整体分三层：磁盘上 `.minigit/` 目录、中间 A 的 C++ 类（Repository / Stage / ObjectStore / AtomicFile）、上面 B 的 CLI 和泳道图。我的工作可以概括成三句话：文件内容按 SHA-1 存进对象库并去重；每次提交是一份 JSON 快照，靠父提交 id 连成历史树；所有写盘都走临时文件 + rename，保证崩溃也不写坏索引。B 只通过头文件里的接口调用我，底层只抛异常不打印，由 B 统一转成提示和退出码。”

分工边界要提前说清：

- A 不知道菜单怎么解析、颜色怎么画、泳道怎么排版；
- B 不知道对象怎么算哈希、索引怎么写盘、合并怎么比；
- 两边靠 `include/*.hpp` 和 `docs/contract.md` 里的字段名 / 异常类型对齐。

### ② 演示功能：A 负责“每敲一条命令，顺口报出背后改了什么”

提前在 `D:\MINIGIT` 演练，推荐顺序（15 步以内，控制在 3 分钟左右）：

1. `minigit init` → 指向 `.minigit/`：HEAD、config.json、index.json、objects/、refs/heads/。
2. 写 `README.md`、`src/main.cpp`，`minigit status` → 看到 `??`。
3. `minigit add -a` → 打开 `.minigit/index.json`：每条有 path / hash / status；`objects/` 里多了文件，文件名就是哈希。
4. `minigit commit -m "第一次提交" --author "A同学"` → 输出 `[main xxxxxxx]`；`refs/heads/main` 里变成 40 位 id；`index.json` 空了。
5. `minigit branch dev`、`minigit checkout dev`，改文件、`add -a`、`commit`。
6. `minigit checkout main`，再提交一次 → 形成分叉。
7. `minigit log --graph --oneline --no-pager --no-color` → 讲“两条父提交所以画得出分叉”。
8. `minigit merge dev` → 生成 `Merge branch 'dev'` 的双父提交；再看一次图。
9. 演示一个失败保护：重复 `init`，或 `checkout` 时故意留未提交改动被拒，或制造一次冲突 merge 被整体拒绝。

演示保底：

- 投影/终端若 TUI 不工作，一律加 `--no-pager --no-color` 用纯文本；
- 准备 `run-demo.bat` 可一键重建 `demo-repo`；
- 最好提前录一小段或留截图，防止投影/输入法事故。
- 别现场改源码重新编译；用已经编好的 `D:\MINIGIT\minigit\build\minigit.exe`（静态链接、不依赖 DLL）。

### ③ 模块讲解：按“一条命令的旅程”讲，而不是按文件念

选 3 条主线，每条按“入口 → 关键函数 → 磁盘结果 → 为什么”：

**主线 A：add / commit（对象库 + 提交）**  
`Repository::add (repository.cpp:580)` → `ObjectStore::storeFile (object_store.cpp:200)` → `Stage::add (stage.cpp:193)` → `Stage::save (stage.cpp:388)`  
提交：`Repository::commit (repository.cpp:651)` → `headSnapshot()` → 叠加暂存区 → `makeCommitId (commit.cpp:182)` → `ObjectStore::storeAt (object_store.cpp:215)` → `writeRef` → 清空暂存区。  
讲解点：先存对象再改分支引用；提交保存的是完整快照不是 diff；同内容只存一份。

**主线 B：merge / log（DAG）**  
`Repository::merge (repository.cpp:819)` → `parentsOf` / `snapshotOf` → 先用栈收齐当前分支 `ours` 的全部祖先到一个集合，再从 `theirs` 做 BFS，第一个落在 `ours` 祖先集合里的就是最近共同祖先 → 三份快照按路径三方比较 → 有冲突整体抛 `MergeConflictError`，无冲突 `materializeSnapshot` → 生成双父提交。  
`Repository::log (repository.cpp:993)` → 从 HEAD 出发 BFS、`visited` 去重、按时间倒序、`stable_sort` 保证同一秒顺序稳定。

**主线 C：安全写盘（原子性）**  
`Stage::save` / `writeHead` / `writeRef` / `ObjectStore::writeObjectFile` 都走 `AtomicFile`：写 `xxx.tmp` → close → `rename` 覆盖；失败析构自动删 tmp。Windows 上目标已存在时先 `remove` 再 `rename`（`atomic_file.cpp:113` 附近）。

### ④ 助教提问：万能答题结构

> **结论一句 → 指出代码位置 → 说 3~4 步流程 → 为什么这样设计 → 出问题会怎样 / 要改哪里**

不会的问题不要硬编：可以说“这一点我按当前实现确认一下”，打开对应 `.hpp/.cpp` 指给助教看，边看边推。最忌讳只背结论、指不出代码。

---

## 2. 高频提问与答法（按验收三维度）

### 2.1 功能实现（指出代码 + 执行流程）

| 可能的问题                                    | 回答要点（先给流程，再给位置）                                                                                                                                                                                                                                                                                  |
| ---------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `init` 建了什么？为什么顺序这样？                     | `Repository::init`（repository.cpp:194）：先判断是否已初始化（防覆盖用户数据）→ 建 `objects/ refs/heads/ logs/` 三个目录 → 写 `HEAD = ref: refs/heads/main` → 写 `config.json`（版本/默认分支/时间/作者，走 AtomicFile）→ 建空 `index.json`。先目录后文件、先 HEAD 后索引，保证任何一步失败不会留下“半初始化还能被当成有效仓库”的状态。                                                |
| `add` 从命令到落盘调用了谁？                        | CLI 校验参数 → `Repository::add`（580）→ `normalizePath` 规范成相对仓库根的 `/` 路径（256）并拒绝 `..` 越界 → 不存在抛 `PathError` → `ObjectStore::storeFile` 算 SHA-1 并写对象（已存在则去重跳过）→ `Stage::load` 读旧索引 → `Stage::add` 更新或插入条目并按 path 排序 → `Stage::save` 原子写回。**先存内容再记名单**：内容先冻结，之后改文件不影响这次暂存。                              |
| `add -a` 怎么遍历？怎么跳过被忽略的目录？                | `Stage::addAll`（stage.cpp:251）用 `recursive_directory_iterator` + `skip_permission_denied`；对每项算相对路径，先问 `IgnoreRules::ignored(path, is_dir)`；若忽略的是目录就 `disable_recursion_pending()` 整棵跳过（`build/` 不进）；目录本身不入库（Git 也不存空目录），只收普通文件。`Repository::addAll`（628）扫完再补把内容存进对象库。                            |
| `status` 的 A/M/D/?? 怎么判断？                | `Repository::status`（509）取三份快照：`worktreeSnapshot`（磁盘）、`stage_.load()`（索引）、`headSnapshot`（上次提交）。逐路径比：暂存区有且与工作区不同 → M；暂存区与工作区相同但与 HEAD 不同 → A（已暂存）；不在暂存区且 HEAD 没有 → ??；HEAD 有但内容变了 → M；磁盘没有但索引/HEAD 有 → D；三者一致 → 不显示。                                                                              |
| `commit` 的完整流程？                          | `Repository::commit`（651）：校验已初始化 + message 非空 + 在分支上 → `stage_.load()`，空暂存区拒绝 → 以 HEAD 快照为底，逐条叠加暂存区（文件已不在磁盘则从快照 erase 记作删除）→ 填 6 字段（parent/branch/message/author/timestamp/id）→ `makeCommitId` 算 SHA-1 → `validate` → **先 `objects_->storeAt` 写提交对象，再 `writeRef` 挪分支指针** → `stage_.clear()` 并保存。 |
| 为什么先写对象再改引用？                             | 引用是“真相入口”。先写对象最多留下一个没人引用的孤儿对象（可回收，不丢数据）；反过来如果先挪指针、写对象失败，分支就指向不存在的提交，仓库直接坏掉。                                                                                                                                                                                                                      |
| 为什么提交要清空暂存区？                             | 暂存区语义是“下一次提交要带上的改动”。提交后这些内容已进快照，不清空会下次重复提交；同时 `checkout` 后也清空，使索引与目标分支一致。                                                                                                                                                                                                                        |
| merge 怎么判断快进/分叉？共同祖先怎么找？                 | `merge`（819）：两者同一提交 → 无需合并；当前分支空 → 直接快进；分叉与否用共同祖先判断：先用栈从 `ours` 向上收齐它所有祖先到 `our_ancestors`，再从 `theirs` 做 BFS，遇到的第一个属于 `our_ancestors` 的提交就是最近共同祖先 `base`。`base == theirs` → 对方已被当前分支包含，无需合并；`base == ours` → 当前是对方祖先，快进（只挪分支指针，不产生提交）；否则做三方合并。                                                   |
| 三方合并怎么比？                                 | 对 `base / ours / theirs` 三份快照的路径并集逐路径：只有一边改 → 取改的；两边改成一样 → 取它；`ours == base` 而 `theirs` 改了 → 取 theirs，反之取 ours；一边删一边没改 → 删；其余（两边改得不同、改/删冲突）记入 `conflicts`。任何冲突 → 抛 `MergeConflictError`，**工作区、暂存区、分支引用全都没动**；全部能合 → `materializeSnapshot(merged, ours)` 改工作区 → 写双父提交 → 挪引用 → 清空暂存区。              |
| 为什么合并提交有两个父？                             | 普通 `Commit` 单 `parent` 字段只是“第一父”；真正父子关系存在对象 JSON 的 `"parents": ["ours", "theirs"]` 数组里（`makeCommitObject` / `parentsOf`）。`log` 的 BFS 把两个父都入队，游道图才能从合并点展开出两条分支。                                                                                                                                   |
| checkout 怎么防止丢用户代码？                      | `checkout`（768）：先验分支存在；同一分支幂等返回；遍历 `status()`，只要有除 `Untracked` 以外的改动（A/M/D）就抛 `RepositoryError` 拒绝；然后 `materializeSnapshot(target, current)`：目标快照里的文件从对象库还原，当前提交有、目标没有的已跟踪文件才删——只删“旧快照认识的”，用户未跟踪文件不动；最后改 HEAD、清空暂存区。                                                                             |
| log 为什么用 BFS？为什么要 visited 和 stable_sort？ | 多父提交导致历史是 DAG 不是单链表（993）。BFS 能同时走多个父；`std::set visited` 保证合并历史里同一提交只输出一次；`stable_sort` + “时间戳大在前、同秒保序”，避免同一秒内提交顺序反复抖动。                                                                                                                                                                           |
| `index.json` 为什么要排序？                     | `Stage::add` 后 `sortByPath`（`compareByPath` 严格弱序）。文件系统遍历顺序不稳定；不排序的话同样一组文件会生成内容不同的 `index.json`，测试和 diff 都不稳定。                                                                                                                                                                                    |

### 2.2 设计思路（类/数据结构/写法为什么）

| 主题                                          | 答法                                                                                                                                                                                                                                                                                                                       |
| ------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| 内容寻址 + 去重 + 防篡改                             | 对象文件名 = 内容 SHA-1（40 位十六进制）。内容相同天然同一条目，去重；内容改一个字节哈希全变，改名即“篡改”；`storeBytes` 先算 hash，`exists` 就返回，不重复写盘。                                                                                                                                                                                                                    |
| SHA-1 怎么手写                                  | `commit.cpp`：消息补 `0x80`、补 0 到 `len ≡ 56 (mod 64)`、末尾 8 字节大端存原始位数 → 512 位分块 → 每块扩展 64→80 个大端 32 位字 → 80 轮压缩更新五个寄存器 → 拼 160 位转十六进制。`makeCommitId` 把 6 个字段按固定顺序拼成“规范字符串”再算 SHA-1，所以字段顺序/分隔符也是契约。                                                                                                                            |
| 为什么用 JSON 存、不压缩                             | 课程项目优先“可读可查”：出问题用记事本就能看；`nlohmann::json` 做序列化，缺失可选字段用 `value(key, default)` 兼容旧文件，`at()` 强制必填字段；版本号 `kIndexVersion` 检查不支持的版本。                                                                                                                                                                                            |
| Commit 与 blob 的关系                           | 提交对象本身不存文件内容，只存 `"files": {路径: blob哈希}` 完整快照；内容在对象库 blob 里。好处：提交对象小、多版本共享同一 blob、天然去重。                                                                                                                                                                                                                                   |
| 为什么快照存完整清单而不是 diff                          | 课程项目结构简单清晰：任意一次提交可独立还原整个工作区，`checkout`/`merge` 只需读两份完整快照做三路比较，不用回放历史补丁。代价是对象体积更大（已在文档“已知简化”里写明）。                                                                                                                                                                                                                         |
| `std::map` / `std::vector` / `std::set` 的选择 | `FileSnapshot = std::map<path, hash>` 自动按路径升序，三方比较直接遍历；`std::vector<StageEntry>` 保持索引顺序（入口按路径排序）；`log` 用 `std::set` 做 visited；`std::optional` 表示“可能没有”（headCommit / find / 可选值），比空指针和魔法值清楚。                                                                                                                              |
| `enum class` 与异常体系                          | `enum class FileStatus` 强类型，不能和 int 混；`toString` / `statusFromString` 双向转换，switch 不写 default 让编译器警告漏分支。异常分层：`UsageError`（用法错，B 映射退出码 2）、`MergeConflictError`（冲突，退出 1 并给提示）、`ParseError` / `PathError` / `RepositoryError` / `ObjectNotFoundError`（业务错，退出 1）。**A 底层只 throw 不打印**，统一由 B 的 `main.cpp` 按类型 catch 转成用户文案和退出码。 |
| 为什么用 `AtomicFile` 而不是直接写                    | 直接覆盖写若中途断电/崩溃会留下半个 JSON，下次 `load` 直接 `ParseError`。写临时文件成功并 `close` 后 `rename` 才是原子的：旧文件要么还是完整的旧版，要么变成完整新版。Windows 不允许 rename 到已存在目标时也要先删再 rename，且 rename 前必须关闭句柄；析构未 commit 自动删临时文件（RAII）。                                                                                                                              |
| 为什么用 `unique_ptr<ObjectStore>`              | `Repository` 独占对象库的所有权，析构自动释放，不会被复制共享；`Stage` 是值成员（只有路径+一个 vector，开销小）。                                                                                                                                                                                                                                                  |
| 忽略规则为什么要查父目录                                | `ignored` 不只查自身，还查各级父目录：`build/` 命中后，`build/x.obj` 也必须被忽略；`matches` 先按锚定规则做整段匹配，`dir_only` 只对目录生效；`!` 取反由后写规则覆盖先写状态。                                                                                                                                                                                                     |
| 为什么路径统一 `/` 并限制在仓库内                         | 索引里的 key 是跨平台文本（`gen/key`），不能存 Windows 反斜杠或绝对路径；`normalizePath` 用 `weakly_canonical` + `lexically_relative` 把输入归一到“相对仓库根的 `/` 路径”，`..` 跳出仓库直接拒绝；`Stage` 内部也统一。                                                                                                                                                           |
| 契约怎么落到代码                                    | `include/*.hpp` 决定 B 能调什么，`docs/contract.md` 定 JSON Key、版本、异常语义；索引有 `version`、提交对象有 `version: 2`；改字段必须同步 `fromJson` 的默认值兼容和 A/B 文档。                                                                                                                                                                                      |

### 2.3 修改扩展（助教最爱问“加需求改哪里”）

回答时先说“数据格式要不要变”，再说改哪几处：

| 新需求                        | 改动位置（核心/边界）                                                                                                                                                                                                                                                                                        |
| -------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 增加 `minigit rm <file>`     | `Cli.hpp/Cli.cpp` 注册与分发；`Repository` 新增方法：`stage_.load()` → `stage_.remove(path)`（`stage.cpp:300` 已有）→ `save()`（是否同时删工作区文件看要求）；`helpText()` 补说明；测试放 `tests/test_repo.cpp` / `test_a_core.cpp`。**不用改 JSON 格式**。                                                                                     |
| 增加 `minigit diff`          | 无需改存储：用 `snapshotOf(head)` / `headSnapshot()` / `worktreeSnapshot()` 拿两份 `FileSnapshot`，路径并集 + 比哈希，变化时用 `ObjectStore::readBlobBytes(hash)` 取内容（注意 hex 编码自动还原）；新增 Repository 的 diff 数据接口 + CLI 打印；格式不变。                                                                                             |
| `status` 用 mtime/size 缓存加速 | `StageEntry` 增加 `mtime`、`size` 字段；`index.json` 的 `kIndexVersion` 升到 2，`Stage::toJson` / `fromJson` 增删字段并用 `value()` 给默认值兼容 v1；`worktreeSnapshot` / `status` 先比 size/mtime 决定是否重新算哈希；涉及 `include/Repository.hpp`、`src/stage.cpp`、`src/repository.cpp` 和测试。                                          |
| 把提交改成真正的 tree 对象           | 新增一种对象类型 `"type":"tree"`（路径/子项/子树 → 哈希）存进 ObjectStore；`makeCommitObject` 的 `files` 改为 root tree 哈希；`snapshotOf` 递归读 tree 拼回 `FileSnapshot`；`checkout` / `merge` / `status` 仍用快照接口，**B 端不用改**；提交格式版本号加一，`fromJson` 兼容旧格式。                                                                           |
| SHA-1 换成 SHA-256           | `commit.cpp` 新增/替换哈希函数；`isLowerHex` 校验长度 40→64（`commit.cpp` 校验、`Commit::validate`、`ObjectStore::isValidHash` 是 40 位处）；所有引用 40 位的注释/测试一起改；历史仓库会读不出来，需要迁移或版本分支。                                                                                                                                      |
| 忽略规则支持 `[a-z]` 字符类         | 只改 `src/ignore_rules.cpp` 的 `globMatch`（153）：解析 `[` 到 `]`，命中任一字符或区间；`matches` / `ignored` 不用动；在 `tests/test_a_core.cpp` 补用例。                                                                                                                                                                       |
| 合并冲突写入 `<<<<<<<` 标记        | 改 `Repository::merge`（819）冲突分支：不立即抛错，先 `materializeSnapshot` 写入冲突内容/标记、保留冲突状态，再抛或返回；同时 `main.cpp` 的冲突提示、测试、以及 `status` 展示可能要配合；数据格式不变。                                                                                                                                                             |
| 支持三路以上合并（octopus）          | 存储层 `"parents"` 已经是数组、`parentsOf` 已通用；卡点在 `Commit` 结构只有单个 `parent` 字段（`include/Commit.hpp`）和 `merge` 逻辑只处理 ours/theirs 两方；需要把 C++ 结构扩成 `std::vector<std::string> parents` 并改 `to_json/from_json`、`validate`、`makeCommit` 和图形层 `GraphCommit.parents` 的装配（B 端 `toGraphCommit` 目前只取 `commit.parent`）。 |
| 新增 `tag`                   | 与 `branch` 类似：`refs/tags/<名字>` 小文件存提交 id；`Repository` 加 `createTag/listTags/resolveTag`，CLI 加命令；`checkout/merge` 入口支持解析 tag 名；不改对象格式。                                                                                                                                                              |

---


## 3. 调试故事（环节③的素材，挑 2~3 个讲）

讲法固定：**现象 → 排查 → 根因 → 修复 → 学到什么**。

1. **Windows 下 `fs::rename` 覆盖失败**
   - 现象：`AtomicFile::commit` 写索引时偶尔失败/报错。
   - 根因：MinGW 的 `std::filesystem::rename` 在目标文件已存在时不能覆盖；且 Windows 不允许重命名仍被打开的文件。
   - 修复：先 `out_.close()`，rename 失败则删除旧目标再 rename 重试；析构未 commit 时清理 tmp。
   - 收获：原子写盘在不同系统语义不同，平台坑必须测到。
2. **读分支引用带 `\r` 导致“找不到对象”**
   - 现象：提交后读 `refs/heads/main` 得到的 id 拿去对象库查不到。
   - 根因：Windows 文本模式写入带 `\r\n`，直接拿整行当 id，尾部多了空白。
   - 修复：`readFirstLine`（repository.cpp:109）裁掉末尾 `\r`/`\n`/空格；写引用统一加 `\n`。
   - 收获：磁盘文本文件的换行和空白是真实故障源，读入即规范化。
3. **整文件读取出错（空白/换行丢失）**
   - 现象：用 `std::istream_iterator` 读文件内容会跳过空白；用 `getline` 会丢换行，导致内容哈希和原文不一致。
   - 修复：`readWholeFile` 改成 `while (input.get(ch))` 逐字节读取（stage.cpp:53），并检查 `input.bad()` 区分真正的 I/O 坏与正常 EOF。
   - 收获：字符流与文本行是不同抽象，哈希必须按原字节。
4. **二进制文件让 JSON 解析/显示崩坏**
   - 现象：把图片/exe 当文本塞进 JSON 会非法 UTF-8。
   - 修复：`ObjectStore` 用 `isValidUtf8` 判断，文本以 `"encoding":"utf-8"` 存原文，二进制转 `"encoding":"hex"` 存十六进制串；`restoreBlob` 按 encoding 还原字节。
   - 收获：JSON 是文本格式，二进制要显式编码；对象里要带“怎么解码”的元数据。
5. **路径分隔符/越界**
   - 现象：Windows 下 `src\main.cpp` 与索引里的 `src/main.cpp` 对不上；`..\x` 可能写到仓库外。
   - 修复：`normalizePath`/`relativeKey` 统一 `/`、去 `./`、锚定仓库根，越界直接 `PathError`；`weakly_canonical` + `lexically_relative` 处理 `a/../b`。
   - 收获：仓库内部 key 必须是规范化的、平台无关的相对路径。

---

## 4. 现场建议与避坑

- **把“为什么”挂在嘴边**：每个设计点都准备一句“不这样做会怎样”。例如：
  - 不先写对象后改引用 → 分支指向不存在的提交；
  - 不原子写 → 写一半崩溃索引损坏；
  - 不加脏检查 → checkout 吞掉用户改动；
  - 不查父目录 → `build/` 下文件仍被 add；
  - 不排序 index → 同样内容写出的文件不稳定。
- **指着文件讲**：助教问“哪段实现的”时直接打开对应文件/函数；提前在 VS Code 里收藏 `repository.cpp`、`stage.cpp`、`commit.cpp`、`object_store.cpp`、`atomic_file.cpp`、`ignore_rules.cpp`。
- **主动说简化**：被问到“为什么没有 diff / tree 对象 / 冲突标记”时，先承认这是课程范围取舍，再顺着上表说“如果加要改哪几处”，比被追问卡住强。
- **和 B 的分工接得住**：例如退出码映射在 B 的 `main.cpp`，但异常类型是 A 抛的；`log --graph` 渲染在 B，但父子关系和快照来自 A。回答时顺手交接给 B。
- **时间控制**：模块讲解 3~5 分钟；先讲一条主线，留时间给提问。演示失败不要反复重试，直接换 `--no-pager --no-color` 或指向已有仓库文件继续讲。
- **别背稿**：至少把 `add → storeFile → Stage::add → save`、`commit → storeAt → writeRef`、`merge → base/ours/theirs → 双父提交` 三条流程能脱稿画出来。
- **提前验证环境**：在验收电脑上双击 `D:\MINIGIT\start-minigit.bat` 能开窗口；若对方电脑没有管理员权限/无法访问 D 盘，带上整个 `D:\MINIGIT` 文件夹（或至少 `minigit\build\minigit.exe` + 一个示例仓库）。
- **演示仓库独立**：不要拿正在开发/测试用的仓库演示；双击 `start-minigit.bat` 会进入已有的 `D:\demonstration` 演示仓库（`playground\live` 只作备用），或现场 `run-demo.bat` 重建 `demo-repo`。
- **被问住时**：“我先确认一下实现”＋打开文件定位，好过硬编；如果确实是缺陷，承认并说清影响范围与修改方案，比强辩加分。

---

## 5. 一页速查（验收前 5 分钟看这个）

- **三层**：`.minigit/` 磁盘 ← A 核心库（Repository/Stage/ObjectStore/Commit/AtomicFile/IgnoreRules）← B CLI / TUI。
- **三种数据**：blob（文件内容，按 SHA-1 命名）、commit（提交 JSON，`files` 完整快照 + `parents` 数组）、ref/HEAD（`refs/heads/<分支>` 一个文件存 40 位 id，HEAD 存 `ref: refs/heads/main`）。
- **三条写路径**：暂存区 `Stage::save`（index.json）、对象 `storeAt/storeFile`、引用 `writeRef`，全部走 `AtomicFile`（tmp + close + rename）。
- **三条主流程**：
  - add：`normalizePath` → 校验存在/不越界 → `storeFile` → `Stage::add` → `Stage::save`。
  - commit：校验 → 读暂存区 → HEAD 快照叠加 → `makeCommitId` → `validate` → `storeAt` → `writeRef` → 清空暂存区。
  - merge：同一提交/空分支/已包含/快进 → 否则祖先集 + BFS 找 base → 三方比路径 → 冲突整体拒绝 / 成功则改工作区 + 双父提交。
- **四道保护**：重复 init 拒绝、路径越界拒绝、脏工作区拒绝 checkout、merge 冲突整体不改动。
- **四个“不这样做会怎样”**：先对象后引用（防悬空引用）、原子写（防半截索引）、快照排序（防不稳定）、父目录忽略检查（防漏网）。
- **扩展题万能开头**：“先看要不要动 JSON 格式/索引版本，再改 Stage 读写、Repository 业务、Cli 分发和 help，最后补测试。”
- **入口**：`D:\MINIGIT\start-minigit.bat`；主程序 `D:\MINIGIT\minigit\build\minigit.exe`；命令手册 `minigit\docs\minigit常用命令.md`。
