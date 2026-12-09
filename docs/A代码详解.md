# A 层代码详解（写给完全新手）

> 这份文档假设你**从没写过 C++ 项目**。每个文件、每个关键函数都会解释：
> 它是干什么的、怎么做到的、为什么要这么写、容易踩什么坑。
> 代码里的专业名词在第 7 节有"人话词典"。

---

## 1. 先建立一个画面：minigit 就是一个"档案室"

别急着看代码，先记住这个比喻，后面所有东西都能对上号。

| 现实里的东西 | minigit 里的名字 | 一句话解释 |
| --- | --- | --- |
| 你正在编辑的文件 | **工作区**（工作目录） | 你实际在改的那些 `.txt` / `.cpp` |
| 待寄出的包裹箱 | **暂存区 / 索引**（`index.json`） | 你挑好"这次要寄哪些"，还没封箱 |
| 贴着内容指纹的货架 | **对象库**（`.minigit/objects/`） | 所有文件内容、所有提交，都按"内容指纹"编号存放 |
| 一张装箱单 | **提交 / Commit** | 记录"这一刻仓库里有哪些文件、每个文件的指纹是多少、谁在什么时候、为什么改" |
| 书签 | **分支 / refs** | 一张写着"我现在看到第几张装箱单"的小纸条 |
| 你手里拿的那张书签 | **HEAD** | 指向"当前分支" |

于是：

- `add` = 把文件放进包裹箱（同时货架上存一份）
- `commit` = 封箱、开一张新装箱单、把书签往后挪一格
- `checkout` = 按另一张书签上的装箱单，把货架上的东西重新摆到你桌上
- `merge` = 两份装箱单合并成一张

**关键点**：这个档案室**不按文件名存东西，按内容存**。
因为两份内容一模一样的文件，"指纹"也一模一样，所以货架上只需要一份。
这就是 Git 最核心的设计，叫 **内容寻址存储**。

---

## 2. 目录里每个文件是干什么的

```text
minigit/
├── include/                    ← 头文件：只有"声明"（长什么样、能干什么）
│   ├── Exceptions.hpp          异常类型（出错了抛什么）
│   ├── Commit.hpp              提交单的数据结构
│   ├── Repository.hpp          ★ 总接口：Repository 和 Stage 的所有函数签名
│   ├── ObjectStore.hpp         货架（对象库）的接口
│   ├── AtomicFile.hpp          "要么写完、要么当没写"的文件写入器
│   ├── IgnoreRules.hpp         哪些文件不该被跟踪（.gitignore）
│   └── Encoding.hpp            中文编码转换（GBK → UTF-8）
├── src/                        ← 源文件：放"实现"（真正干活的代码）
│   ├── commit.cpp              提交单的序列化 + SHA-1 算法
│   ├── repository.cpp          ★ 核心：提交、状态、分支、合并（1000+ 行）
│   ├── stage.cpp               暂存区：索引的读写与 add
│   ├── object_store.cpp        货架：按哈希存取、去重、二进制编码
│   ├── atomic_file.cpp         原子写文件
│   ├── ignore_rules.cpp        .gitignore 通配符匹配
│   ├── encoding.cpp            编码转换
│   ├── cli.cpp / main.cpp / logger.cpp    ← B 同学负责（界面）
├── tests/                       ← 单元测试
└── docs/                        ← 契约与说明
```

> **为什么头文件（.hpp）和源文件（.cpp）要分开？**
> 头文件相当于"菜单"：告诉别人这家店卖什么、怎么点。
> 源文件相当于"后厨"：真正的做法藏在里面。
> 好处是：A 改后厨的做法，B 看着菜单写的代码完全不用改——这就是两人能并行开发的原因。

---

## 3. 逐个文件讲

### 3.1 `include/Exceptions.hpp` —— 出错了怎么办

**为什么要有它？**
新手最容易写的代码是：

```cpp
bool addFile(const string& path, string& error);  // 返回 false 表示失败，error 里塞原因
```

问题：调用的人**可以完全无视**这个 `false`，程序继续往下跑，最后在一个毫不相关的地方崩掉，你还找不到原因。

**我们的做法**：出错就"扔炸弹"（`throw`），谁负责谁接（`catch`）。

```cpp
class PathError : public MiniGitError { ... };     // 路径不合法
class RepositoryError : public MiniGitError { ... }; // 仓库状态不对
class MergeConflictError : public MiniGitError { ... }; // 合并冲突
class ObjectNotFoundError : public MiniGitError { ... }; // 找不到对象
class ParseError : public MiniGitError { ... };    // JSON 坏了
class UsageError : public MiniGitError { ... };    // 命令敲错了
```

每个异常还带一个 **错误码**（`E_PATH`、`E_MERGE_CONFLICT` …），方便写测试时精确断言，也方便日志里检索。

**约定**：底层（A 的代码）**只扔不打印**，界面层（B 的 `main.cpp`）统一接住并染成红色。
好处是——以后你想把错误输出改成弹窗、改成日志文件，只改一处。

---

### 3.2 `include/Commit.hpp` + `src/commit.cpp` —— 一张"装箱单"

`Commit` 就是一张装箱单，只有 6 个字段：

```cpp
struct Commit {
    std::string id;          // 这张单子的指纹（40 位十六进制）
    std::string parent;      // 上一张单子的指纹；第一张是空字符串
    std::string branch;      // 在哪条分支上开的单
    std::string message;     // 这次改了什么（提交说明）
    std::string author;      // 谁改的
    std::int64_t timestamp;  // 什么时候（Unix 秒）
};
```

#### 函数 1：`sha1Hex()` —— 给内容算指纹

**干什么**：输入任意一段字节，输出 40 位十六进制字符串（160 位）。
**特点**：内容改一个字节，输出就面目全非；内容一样，输出永远一样。

**怎么实现的**（不用第三方库，纯手写，约 80 行）：

1. **补位**：SHA-1 要求总长度是 64 字节的倍数。先补一个 `0x80`，再补若干个 `0`，
   最后 8 字节写上"原始数据有多少个比特"。
2. **分块**：每 64 字节算一轮。
3. **扩展**：16 个字（每字 4 字节）扩展成 80 个字，每个新字由前面几个字异或后左旋 1 位得到。
4. **80 轮压缩**：每轮用一个不同的非线性函数 f 和常量 k，把 5 个状态变量 `a b c d e` 搅一遍。
5. **累加**：把这一轮的结果加到总状态上。
6. **输出**：5 个 32 位状态拼成 160 位，转十六进制。

> 看不懂没关系——**这是密码学标准算法**，你只要知道"输入一样 → 输出一样；输入变了 → 输出全变"就够了。
> 答辩时可以说："SHA-1 是单向散列，我们用它做内容指纹，天然实现去重和篡改检测。"

#### 函数 2：`makeCommitId()` —— 给装箱单算指纹

```cpp
commit
parent <上一张的id>
branch <分支名>
author <作者>
timestamp <时间戳>

<提交说明>
```

**一定要注意**：这串"规范字符串"的**格式是固定的**，字段顺序、空格、换行都不能改。
因为两张单子只要有一个字符不同，指纹就完全不同——如果两次算的格式不一致，同一个提交会得到两个 id，仓库就乱了。

> 这就是 `docs/contract.md` 里写死它的原因。

#### 函数 3：`to_json` / `from_json` —— 序列化

- **序列化**：把内存里的结构体变成一段文本（存盘、发网络都靠它）。
- **反序列化**：把文本变回结构体。

```cpp
void to_json(json& j, const Commit& c);      // Commit -> JSON
void from_json(const json& j, Commit& c);    // JSON -> Commit
```

这两个函数名的写法是 `nlohmann/json` 库的"约定"（ADL 钩子）：只要你在 `minigit` 命名空间里定义了它们，
以后写 `json j = commit;` 和 `Commit c = j.get<Commit>();` 就能自动工作，不用手动调用。

`from_json` 里用了 `j.at("id")`（必须存在，不存在抛异常）和 `j.value("parent", "")`（可选，缺了用默认值）——
这是"**新增字段用 value，必须有用 at**"的实践，保证旧数据还能读。

---

### 3.3 `include/AtomicFile.hpp` + `src/atomic_file.cpp` —— 断电也不会写坏文件

**问题**：你直接这么写：

```cpp
std::ofstream out("index.json");   // 这一瞬间，原文件已经被清空了！
out << "{...}";                    // 如果写到一半程序崩了……
```

结果：磁盘上是一个**残缺的 JSON**，下次启动读它必然报错，仓库直接报废。

**做法**：写临时文件，写完再改名（rename）。

```text
1. 数据全部写到 index.json.tmp
2. 写完后 rename("index.json.tmp" → "index.json")
```

**为什么这样就安全？** 因为 `rename` 在操作系统层面是**原子操作**：
要么旧文件还在，要么新文件完整就位，**不存在"半个文件"的中间状态**。

**这段代码最妙的地方**：析构函数（`~AtomicFile`）。

```cpp
AtomicFile::~AtomicFile()
{
    if (!finished_) {          // 如果没有成功 commit
        if (out_.is_open()) out_.close();
        discardTemp();          // 自动把 .tmp 删掉
    }
}
```

于是：不管你是正常返回、中途 `throw`、还是忘了调用 `commit()`，
只要对象离开作用域，垃圾文件就被自动清理——**你不需要写一行清理代码**。

这叫什么？**RAII**（Resource Acquisition Is Initialization，资源获取即初始化）。
人话：**"资源的释放交给对象的生命周期，而不是交给你的记性。"**

> ⚠️ 这里有个我自己踩到的真坑（测试抓出来的）：
> Windows 上**打开着的文件不允许删除**。析构函数体执行时，成员 `out_` 还没被销毁，
> 文件句柄还开着，所以必须先 `close()` 再删。第一版没写，测试直接失败。

---

### 3.4 `include/ObjectStore.hpp` + `src/object_store.cpp` —— 货架

这是"内容寻址存储"的落地。

#### `pathFor(hash)` —— 哈希怎么变成文件路径

```text
hash = "3fa1c9d2b7e4..."
        └┬┘└──────┬──────┘
      前2位      后38位
         ↓         ↓
objects/3f/a1c9d2b7e4...
```

**为什么要拆两级目录？** 一个仓库可能有几十万个对象。全塞在一个目录里，
文件系统的查找会变慢（目录项太多）。按前 2 位散到 256 个子目录，
每个目录平均就少 256 倍文件——这是 Git 从 2005 年用到今天的做法。

#### `storeBytes()` —— 存一段内容

```text
1. hash = sha1Hex(内容)
2. 如果 objects/<hash> 已经存在 → 直接返回（去重！）
3. 否则包装成 JSON 写盘
```

包装长这样：

```json
{ "type": "blob", "size": 42, "encoding": "utf-8", "content": "文件原文" }
```

**为什么要有 `encoding` 字段？**
JSON 字符串必须是**合法 UTF-8**。如果你存一个 `.exe` 或图片，
里面有 `0xFF`、`0x00` 这种字节，JSON 库会直接抛异常。
所以我们先判断"这段字节是不是合法 UTF-8"：

- 是 → `encoding: "utf-8"`，原文存
- 不是 → `encoding: "hex"`，转成十六进制存（体积翻倍，但绝对安全）

`isValidUtf8()` 那三十多行就是在逐字节检查 UTF-8 的编码规则
（首字节告诉你有几个后续字节，后续字节必须以 `10` 开头）。

#### `storeAt` —— 用指定哈希存提交对象

`storeBytes` 的哈希由内容算出来；而提交对象的文件名**必须等于提交 id**（否则 `refs` 指向的 id 找不到文件）。
所以提交用 `storeAt(commit.id, json)`：哈希由 `makeCommitId()` 决定，对象库只负责落盘。

#### `readBlobBytes` / `restoreBlob` —— 把内容还原成文件

`checkout` 和 `merge` 要把货架上的内容重新摆到你桌上，就靠这两个：
读对象 → 按 `encoding` 解码 → 用 `AtomicFile` 原子写出去。

---

### 3.5 `include/IgnoreRules.hpp` + `src/ignore_rules.cpp` —— 哪些文件不该跟踪

**为什么需要**：`add -a` 要扫描整个目录。如果连 `.minigit/` 自己、
`build/` 里几万个编译中间文件都塞进仓库，仓库瞬间膨胀到几百 MB，提交记录也没法看。

支持的写法：

| 写法 | 含义 |
| --- | --- |
| `build/` | 忽略名为 build 的**目录**（以及它下面的一切） |
| `*.o` | 忽略所有 `.o` 结尾的文件 |
| `/dist` | 只忽略仓库**根目录**下的 dist，不管 `src/dist` |
| `!keep.log` | 取反：前面被忽略的 `keep.log` 又要回来 |
| `**/temp` | 任意层级下的 temp |

#### 核心算法：`globMatch()`（递归匹配）

```cpp
bool globMatch(pattern, text) {
    if (pattern 空了) return text 也空了;
    if (pattern[0] == '*') {
        if (pattern[1] == '*')  // ** 可以跨目录：试所有切分点
        else                     // * 不能跨目录：遇到 '/' 就停
    }
    if (pattern[0] == '?')  // 匹配一个非 '/' 字符
    // 否则逐字符比较
}
```

这是典型的**递归下降**写法：每次吃掉一个字符或一个通配符，剩下的交给递归。

#### `matches()` —— 父目录链

一个容易忽略的点：`build/` 忽略了 build 目录，那 `build/a/b.o` 也应该被忽略。
所以判断时不能只看路径本身，还要看**它的每一级父目录**：

```text
build/a/b.o
 └── build/a      （父目录，是目录）
     └── build    （祖父目录，是目录 ← 命中 "build/" 规则）
```

#### `ignored()` —— 后面的规则覆盖前面的

```cpp
bool result = false;
for (每条规则) {
    if (这条规则命中) result = !rule.negate;  // ! 开头 = 重新纳入
}
```

顺序很重要：`*.log` 写在前面、`!keep.log` 写在后面，才能"排除所有 log 但保留 keep.log"。

---

### 3.6 `include/Repository.hpp` —— 总菜单

这是 A、B 两人共用的**契约**。重点成员：

```cpp
class Repository {
public:
    explicit Repository(fs::path root = fs::current_path());
    void init();
    bool isInitialized() const;
    std::string normalizePath(const fs::path&) const;
    std::vector<StageEntry> status() const;
    void add(const fs::path& file);
    void addAll();
    void commit(const std::string& message, const std::string& author = "unknown");
    void createBranch(const std::string& name);
    void checkout(const std::string& name);
    void merge(const std::string& name);
    std::vector<Commit> log(std::size_t limit = 0) const;
    std::optional<Commit> headCommit() const;
    std::string headCommitId() const;
    std::vector<std::string> listBranches() const;
    std::string writeObject(const fs::path& file);
    std::optional<nlohmann::json> readObject(const std::string& hash) const;
private:
    fs::path root_;
    std::unique_ptr<ObjectStore> objects_;   // ← A4：用智能指针独占管理对象库
    Stage stage_;
};
```

#### 为什么用 `std::unique_ptr<ObjectStore>`

智能指针 = "会自动 `delete` 的指针"。

- `std::unique_ptr<T>`：**独占**所有权，同一时刻只有一个指针指向它。
  对象析构时自动释放，**永不泄漏内存**。
- 相比裸指针 `ObjectStore* objects_`：不用手写 `~Repository() { delete objects_; }`，
  而且不会忘记、不会重复 delete。
- 相比直接放成值成员 `ObjectStore objects_`：unique_ptr 能表达"**独占**"语义
  （Repository 不允许被拷贝，避免两个仓库共享同一个对象库句柄），
  也能支持"稍后再创建"。

答辩时的标准说法：
> "我们用 `unique_ptr` 表达独占所有权，让 `Repository` 的生命周期自动管理对象库，
> 既避免了内存泄漏，也从类型层面禁止了危险的共享。"

---

### 3.7 `src/stage.cpp` —— 暂存区（包裹箱）

#### `Stage::add(repo_root, file)` —— 四步走

```cpp
1. 路径校验      → 文件存在吗？是普通文件吗？越界了吗？是 .minigit 内部文件吗？
2. 算内容指纹    → sha1Hex(整个文件的内容)
3. 更新或插入    → 已有同路径就改哈希，否则追加
4. 重新排序      → 保证 index.json 永远按路径升序
```

**为什么第 4 步很重要？** 两个人分别 `add` 不同的文件，如果顺序随机，
`index.json` 的内容就会不同，虽然功能一样，但 `git diff` 看起来一团糟。
固定排序 = 输出稳定 = 好 review。

**路径为什么要 "规范化"？**
用户可能写 `./src/main.cpp`、`src\main.cpp`（Windows 反斜杠）、甚至绝对路径。
`relativeKey()` 把它们统统变成 `src/main.cpp` —— 索引里**只存这一种格式**。

#### `Stage::addAll(repo_root)` —— 扫全仓库

```cpp
for (递归遍历每个文件) {
    if (被忽略) { 如果是目录，直接跳过整棵子树; continue; }
    add();
}
```

**关键优化**：`it.disable_recursion_pending()`。
被忽略的目录**不再往里走**——否则 `build/` 里几万个中间文件还是会被遍历一遍，白白浪费时间。

---

### 3.8 `src/repository.cpp` —— 核心逻辑（最长的文件）

#### `normalizePath()` —— 安全边界

所有用户输入的路径都要过这一关：

```cpp
if (路径以 ".." 开头) throw PathError("越出了仓库根目录");
```

**为什么重要**：如果用户执行 `minigit add ../../secret.txt`，
不做检查的话，程序会真的去读仓库外的文件——这是典型的**目录穿越漏洞**。

#### `status()` —— 三方对比

`status` 是新手最容易写错的地方。它有**三个**要对比的东西：

```text
工作区（磁盘上的真实文件）
   ↕ 比内容
索引（index.json，add 过的）
   ↕ 比内容
HEAD（最近一次提交的快照）
```

规则表：

| 情况 | 结论 |
| --- | --- |
| 工作区有、索引没有、HEAD 也没有 | **未跟踪**（`Untracked`，新文件） |
| 工作区有、索引有、内容和索引不一样 | **已修改**（`Modified`，add 之后又改了） |
| 工作区有、索引有、内容和索引一样、但和 HEAD 不一样 | **已暂存**（`Staged`，等着 commit） |
| 索引有、工作区没有 | **已删除**（`Deleted`） |
| 三方内容完全一致 | **未修改**（`Unmodified`，**不显示**，和 git 一样） |

> 一个细节：`commit` 之后索引会被清空（契约要求）。
> 那怎么区分"从没跟踪过的新文件"和"上次提交过、现在没改的文件"？
> 靠 **HEAD 快照**：HEAD 里有、内容还一样 → 未修改；HEAD 里没有 → 未跟踪。

#### `commit()` —— 封箱

```cpp
1. 检查暂存区非空
2. 以 HEAD 的文件快照为基础
3. 叠加索引里的改动（add 的让它在，删掉的让它消失）
4. 组装 Commit，算 id
5. 先写对象（货架），再改分支引用（书签）
6. 清空索引
```

**为什么"先写对象，再改引用"？**
这是所有数据库都遵守的顺序原则：**先让数据安全落地，再更新指针**。
万一第 5 步之后崩了，最坏结果只是多了一个没人引用的对象（垃圾，可回收），
绝不会出现"分支指向一个不存在的提交"这种**致命损坏**。

#### `checkout()` —— 换一张装箱单

```cpp
1. 分支存在吗？
2. 工作区脏吗？ → 有未提交改动就拒绝（否则改动会被覆盖，直接丢数据）
3. 目标快照 vs 当前快照做差集
4. 目标里有的文件 → 从对象库还原
5. 当前有、目标没有的文件 → 删掉
6. 改写 HEAD
```

**注意第 5 步的红线**：只删"受版本控制的文件"。
你在哪个分支都没跟踪过的个人文件（未跟踪），切分支时**必须原样保留**。

#### `merge()` —— 三方合并（最难的一块）

为什么是"三方"？因为只看两边不够：

```text
        基准（共同祖先）
        /            \
   我们这边         他们那边
```

- 只有他们改了 → 用他们的
- 只有我们改了 → 用我们的
- 两边都改了、且改得一样 → 用哪个都行
- 两边都改了、且**改得不一样** → **冲突**，抛 `MergeConflictError`

**共同祖先怎么找？**
先从当前分支把所有祖先 id 打进一个集合，再从目标分支做**广度优先搜索**，
第一个落进集合的就是最近的共同祖先（近似 LCA，最低公共祖先）。

**快进（fast-forward）是什么？**
如果目标分支只是当前分支的"后代"（我们没有任何新提交），
那就没必要生成合并提交，直接把书签往前挪一格就行——这叫快进。

**合并提交为什么要记两条父节点？**
因为合并出来的这个提交，历史上确实"继承"了两条线。
只有记下来，`log --graph` 才画得出分叉和汇合。

#### `log()` —— 遍历历史

```cpp
queue = {HEAD}
while (queue 还有东西) {
    id = queue.pop_front()
    if (访问过) continue;          // 合并过的历史会有两条路通向同一个提交
    读对象、还原 Commit、加入结果
    把它的父节点加入队列
}
按时间戳从新到旧排序，截取 limit 条
```

用**队列（BFS）**而不是栈（DFS），是因为 BFS 能保证"离 HEAD 越近越先出现"，
这样同一个时间戳（一秒内提交多次）的历史顺序也更符合直觉。

#### `materializeSnapshot()` —— 把快照铺到磁盘

```cpp
for (目标快照里每个文件)  从对象库还原到工作区
for (原快照里有、目标里没有)  删除文件
```

`checkout`、`merge`、快进都复用它——**一份逻辑，三处使用**。

---

### 3.9 `src/encoding.cpp` —— 中文参数为什么需要它

**现象**：`minigit commit -m "第一次提交"` 直接崩，报：

```text
[json.exception.type_error.316] invalid UTF-8 byte at index 0: 0xB5
```

**原因**：Windows 给你的 `argv` 是**系统代码页**编码的。中文版 Windows 是 GBK（代码页 936），
"第"字的 GBK 编码是 `0xB5 0xDA` —— 这不是合法 UTF-8，JSON 库当然拒绝。

**解决**：两步标准转换

```text
GBK 字节 ──MultiByteToWideChar──> UTF-16 宽字符 ──WideCharToMultiByte──> UTF-8 字节
```

已经合法 UTF-8 的输入（比如单元测试里直接写的字符串）就原样返回，不会二次转码——
所以这个函数是"安全可重复调用"的。

---

## 4. 一次完整的 `add` + `commit` 发生了什么

```text
用户敲：minigit add a.txt
  │
  ├─ cli.cpp 解析参数 → Repository::add("a.txt")
  │     ├─ normalizePath  → "a.txt"（越界就抛 PathError）
  │     ├─ objects_->storeFile("a.txt")
  │     │     ├─ sha1Hex(文件内容) → 例如 8f4e...
  │     │     └─ 写到 .minigit/objects/8f/4e...（不存在才写）
  │     ├─ stage_.load()  → 读 index.json
  │     ├─ stage_.add()   → 算哈希、更新条目、排序
  │     └─ stage_.save()  → 原子写回 index.json
  │
用户敲：minigit commit -m "第一次提交"
  │
  ├─ Repository::commit()
  │     ├─ 暂存区非空？ ✓
  │     ├─ files = HEAD 快照（首次是空）
  │     ├─ 叠加索引：files["a.txt"] = 8f4e...
  │     ├─ Commit{ parent="", branch="main", message="第一次提交", ... }
  │     ├─ id = makeCommitId(commit)   → 例如 3fa1c9d...
  │     ├─ objects_->storeAt(id, {type,commit,parents,files})
  │     ├─ writeRef("main", id)        → refs/heads/main 里写上 id
  │     └─ stage_.clear() + save()     → 索引清空
  │
  └─ cli.cpp 打印：[ok] [main 3fa1c9d] 第一次提交
```

---

## 5. 专业名词人话词典

| 名词 | 人话解释 |
| --- | --- |
| **序列化 / 反序列化** | 把内存里的对象变成文本存起来 / 把文本变回对象 |
| **JSON** | 一种通用的文本数据格式，`{ "key": "value" }` |
| **哈希 / 指纹** | 任意长度的内容 → 固定长度的一串字符；内容变一点，结果面目全非 |
| **SHA-1** | 一种具体哈希算法，输出 40 位十六进制 |
| **内容寻址存储** | 不按文件名存，按内容的哈希存；内容相同自动去重 |
| **引用 / ref** | 一个文件，里面写着一串提交 id，代表"某个分支现在指向哪个提交" |
| **HEAD** | 指向"当前分支"的指针 |
| **索引 / 暂存区** | `index.json`，记录"这次准备提交哪些文件" |
| **快照** | 某一刻仓库里所有文件 + 各自哈希的清单 |
| **提交 DAG** | 提交之间有向无环的图（可以有分支、汇合） |
| **合并基点（merge base）** | 两条分支最近的共同祖先 |
| **快进（fast-forward）** | 无需生成新提交，直接把分支指针前移 |
| **三方合并** | 用"基准/我方/对方"三份数据判断每处改动该保留谁 |
| **RAII** | 资源释放交给对象生命周期，析构时自动清理 |
| **智能指针** | 会自动 `delete` 的指针，避免内存泄漏 |
| **`unique_ptr`** | 独占所有权的智能指针 |
| **原子操作** | 不可被打断的操作：要么全成功，要么当没发生 |
| **异常（throw/catch）** | 出错时"扔炸弹"，由上层"接住"处理 |
| **迭代器** | 遍历容器的"指针"，`for (auto it = begin; it != end; ++it)` |
| **递归** | 函数自己调用自己，把大问题拆成小问题 |
| **通配符** | `*` 任意多个字符、`?` 单个字符 |
| **UTF-8 / GBK** | 两种中文编码方式；JSON 只接受 UTF-8 |

---

## 6. 常见疑问

**Q：为什么不直接用 Git，要自己写？**
A：这是课程要求——目的是理解 Git 的内部原理。写完之后你会真正明白
"为什么提交是哈希""为什么分支这么便宜（只是一个 40 字节的文件）"。

**Q：`objects/` 里的文件为什么没有后缀？**
A：因为它的名字就是内容指纹，加后缀没有意义；Git 也一样。

**Q：为什么提交后 `index.json` 是空的，Git 却不是？**
A：简化设计。Git 的索引在提交后等于 HEAD 的树；我们用"HEAD 快照"承担了这个职责，
所以索引可以清空——`status` 会同时参考 HEAD 来判断"未修改"。

**Q：`status` 每次都把所有文件读一遍算哈希，会不会很慢？**
A：会。真实 Git 用"文件大小 + 修改时间"做快速判断，只有变了才重算。
这是我们可以写进报告里的**性能优化方向**（也是加分项）。

**Q：合并冲突了怎么办？**
A：当前版本会**整体拒绝合并**并列出冲突文件，工作区保持原样（不会写坏你的文件）。
你需要手动改成想要的内容，`add` + `commit`。真实 Git 会写 `<<<<<<<` 标记，
我们把这一点明确写进了"已知简化"。

---

## 7. 答辩可能被问到的问题

| 问题 | 参考答案 |
| --- | --- |
| 你们的提交 id 怎么来的？ | `makeCommitId()` 把 6 个字段拼成固定格式字符串，再算 SHA-1；任一字段变了 id 就全变，天然防篡改 |
| 为什么文件内容要按哈希存？ | 内容寻址：相同内容自动去重；改动产生新哈希，旧版本天然可追溯 |
| 怎么保证数据不写坏？ | `AtomicFile`：写临时文件 + rename；rename 是原子操作，不存在半个文件 |
| 智能指针用在哪？ | `Repository` 用 `unique_ptr<ObjectStore>` 独占管理对象库，析构自动释放 |
| 分支为什么这么便宜？ | 分支只是 `refs/heads/<name>` 里的 40 字节 id，不复制任何文件 |
| 合并怎么判断冲突？ | 三方比较（base / ours / theirs）：两边都改且改得不一样就是冲突 |
| 怎么保证路径安全？ | `normalizePath` 把所有输入规范化，`..` 直接抛 `PathError`，杜绝目录穿越 |
| 测试覆盖了什么？ | 31 个用例 135 条断言：原子写回滚、忽略规则、对象去重、二进制还原、状态判定、提交链、分支切换、三方合并、冲突检测、未初始化保护 |
