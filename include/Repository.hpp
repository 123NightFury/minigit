// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义 Stage（暂存区）与 Repository（仓库）的完整公开接口契约 ｜ 人工修改：待补充
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 全项目的"总目录"，两件事装在这里
// ============================================================================
//   ① Stage（暂存区）  —— .minigit/index.json 的读写封装
//   ② Repository（仓库）—— 业务总调度：init / status / add / commit / branch /
//                          checkout / merge / log，全在这里声明
//
//   为什么两个类放同一个头文件？因为它们关系太近：Repository 内部要一直用 Stage，
//   而且 Repository 的很多函数最后都会落到"改暂存区"上。分两个文件反而要互相 include。
//
// ============================================================================
// 【先建立一张"磁盘地图"，后面看什么都不会迷路】
// ============================================================================
//   你的工作区（比如 C:\mini-lab\）
//   ├── a.txt                    <- 你编辑的普通文件（"工作区"）
//   └── .minigit/                <- 仓库本体（所有数据都在这里）
//       ├── HEAD                 <- 一个文本文件，内容是 "ref: refs/heads/main"
//       │                           意思是"我现在在 main 分支上"
//       ├── config.json          <- 仓库配置（分支名、版本号等）
//       ├── index.json           <- 暂存区（add 过但还没 commit 的文件清单）
//       ├── objects/             <- 对象库（所有文件内容 + 所有提交记录）
//       │   └── 3f/a1c9...       <- 一个对象，文件名就是内容的 SHA-1
//       └── refs/heads/
//           ├── main             <- 一个文本文件，内容是一串 40 位提交 id
//           └── dev              <- 同理，代表 dev 分支指向哪次提交
//
//   记住一句话：**分支只是一个写着提交 id 的文本文件**。这不是比喻，是字面事实。
//   "切换分支"就是把这个文件的内容换掉，"提交"就是往里写新的 id。
// ============================================================================
#pragma once

#include <cstddef>      // std::size_t
#include <filesystem>   // 路径
#include <map>          // std::map：有序的键值表，用来自动给路径排序
#include <memory>       // std::unique_ptr
#include <optional>     // std::optional / std::nullopt
#include <string>       // std::string
#include <vector>       // std::vector

#include <nlohmann/json.hpp>  // 索引和对象都是 JSON

#include "Commit.hpp"         // Commit 结构体、makeCommitId、sha1Hex
#include "ObjectStore.hpp"    // 对象库

namespace minigit {

/// 全项目统一别名，避免有人写 std::filesystem 有人写 fs。
namespace fs = std::filesystem;

/// 一次提交的"文件快照"：仓库相对路径 -> 内容 blob 哈希。
/// 这是 Git 里 tree（树对象）的简化版：记录"这一刻仓库长什么样"。
/// 例：{ "src/main.cpp" : "3fa1...", "README.md" : "e705..." }
/// 为什么用 std::map 而不是 vector？因为 map 自动按 key 排序，
/// 两个快照一比较就能看出"谁新增、谁删除、谁被改"，不用手动排序。
using FileSnapshot = std::map<std::string, std::string>;

/// 仓库目录布局常量：A、B 都只能通过这里取路径，禁止硬编码 ".minigit/xxx"。
/// 好处：以后想改目录名（比如改成 .mgt），只改这里 7 行，全项目跟着变。
/// constexpr 表示"编译期就确定的常量"，不占运行时内存。
struct RepoLayout {
    static constexpr const char* kRootDir = ".minigit";              // 仓库根目录
    static constexpr const char* kObjectsDir = ".minigit/objects";   // 对象库
    static constexpr const char* kRefsHeadsDir = ".minigit/refs/heads"; // 分支指针所在目录
    static constexpr const char* kHeadFile = ".minigit/HEAD";        // 当前分支指针
    static constexpr const char* kIndexFile = ".minigit/index.json"; // 暂存区
    static constexpr const char* kConfigFile = ".minigit/config.json"; // 配置
    static constexpr const char* kDefaultBranch = "main";            // 默认分支名
};

/// 文件在工作区/索引中的状态。
/// enum class 是"强类型枚举"：必须写 FileStatus::Staged，不能只写 Staged，
/// 避免和别的枚举值撞名字（普通 enum 很容易撞）。
enum class FileStatus {
    Untracked,   ///< 未跟踪（新文件，从来没 add 过）
    Staged,      ///< 已暂存（add 过了，还没 commit）
    Unmodified,  ///< 已提交且内容未变（和 HEAD 里的一模一样）
    Modified,    ///< 已跟踪但内容被改动（改了还没 add）
    Deleted      ///< 已跟踪但文件被删除
};

// 枚举 <-> 字符串转换。为什么需要？因为 index.json 里存的是字符串，
// 程序内部用的是枚举。两边必须能互相翻译，而且拼写必须固定（也是契约）。
std::string toString(FileStatus status);               ///< 枚举 -> "untracked"/...
FileStatus statusFromString(const std::string& text);  ///< 非法值抛 ParseError

/// 索引中的一条记录。index.json 里的数组元素就长这样。
struct StageEntry {
    std::string path;  ///< 相对仓库根，统一 '/' 分隔（不存绝对路径，否则换台电脑就废了）
    std::string hash;  ///< 文件内容哈希（sha1Hex）—— 内容在 objects/ 里，这里只是"地址"
    FileStatus status = FileStatus::Staged;  // 默认"已暂存"

    // 方便测试写 assert(a == b)，也方便比较两个 entry 有没有变化
    bool operator==(const StageEntry& other) const;
    bool operator!=(const StageEntry& other) const;
};

// ============================================================================
// Stage：暂存区（对应 .minigit/index.json）
// ============================================================================
// 【暂存区到底是个啥】它是"下一次提交的候选名单"。
//   add 一个文件 = 把它的哈希记进这份名单；
//   commit     = 把名单里的内容打包成一次提交，然后清空名单。
//   所以 add 之后不 commit，改文件不会影响已经 add 的那个版本 —— 因为
//   内容早就存进 objects/ 了，名单里记的是那份旧内容的哈希。
class Stage {
public:
    // 构造函数：告诉它 index.json 在哪。默认值就是标准位置，
    // 但测试里会传一个临时目录的路径，这样测试之间不会互相污染。
    explicit Stage(fs::path index_file = fs::path(RepoLayout::kIndexFile));

    /// 单个文件加入暂存区；不存在/越界/仓库内部文件抛 PathError。
    /// "越界"指 add ../../外面的文件，"仓库内部文件"指 .minigit/ 里的东西。
    void add(const fs::path& repo_root, const fs::path& file);
    void addAll(const fs::path& repo_root);  ///< 递归加入所有非忽略文件（add -a）

    void remove(const fs::path& file);  ///< 不存在也不报错（幂等：删两次结果一样）
    void clear();                       // 清空暂存区（commit 成功后会调用）
    bool contains(const std::string& path) const;  // 这个路径在名单里吗？
    std::optional<StageEntry> find(const std::string& path) const;  // 找出来看看，找不到返回空
    const std::vector<StageEntry>& entries() const noexcept;  ///< 按 path 升序的全部记录

    void load();        ///< 文件不存在视为空索引（首次 add 前的正常状态）
    void save() const;  ///< 先写 .tmp 再 rename，避免写一半损坏索引（内部用 AtomicFile）

    // JSON 转换。toJson 用于存盘；fromJson 是静态函数，用于从磁盘读回来。
    nlohmann::json toJson() const;
    static Stage fromJson(const nlohmann::json& j, fs::path index_file);
    // 版本号：以后格式改了，可以靠它识别旧文件（现在固定是 1）
    static constexpr int kIndexVersion = 1;

private:
    fs::path index_file_;              // index.json 的路径
    std::vector<StageEntry> entries_;  // 内存里的暂存区内容（和磁盘同步靠 load/save）
};

// ============================================================================
// Repository：一个仓库（工作区根目录 + .minigit/）
// ============================================================================
// 这是 A 层最"上层"的类。它自己几乎没有算法，主要工作是**调度**：
// 调用 Stage 记名单、调用 ObjectStore 存内容、调用 Commit 算 id、写 refs 指针。
class Repository {
public:
    // 构造函数：root 是工作区根目录，默认"当前目录"（这就是为什么
    // minigit 的操作对象是"你站在哪个目录下"，而不是程序装在哪儿）。
    explicit Repository(fs::path root = fs::current_path());

    void init();  ///< 建 objects/refs/logs、HEAD、config.json、空索引
    bool isInitialized() const;  // .minigit/ 存在吗？

    fs::path root() const noexcept { return root_; }              // 工作区根
    fs::path rootDir() const { return root_ / RepoLayout::kRootDir; }  // .minigit/ 的绝对路径

    /// 用户输入（绝对路径 / ./a/b / a\b）规范成 "相对仓库根的 '/' 路径"，越界抛 PathError。
    /// 为什么必须做？因为 Windows 用户可能输入 C:\x\a.txt、也可能输入 a.txt，
    /// 内部必须统一成一种写法，否则"同一个文件"会被当成两个。
    std::string normalizePath(const fs::path& path) const;
    std::string currentBranch() const;         ///< detached 时返回空串（本项目暂不支持 detached）
    std::optional<Commit> headCommit() const;  ///< 空仓库（还没提交过）返回 nullopt
    std::vector<StageEntry> status() const;    ///< 工作区状态快照（三份对比的结果）
    std::vector<std::string> listBranches() const;  // 所有分支名
    std::string headCommitId() const;               // HEAD 指向的提交 id（空仓库返回 ""）
    std::string branchCommitId(const std::string& branch) const;  // 某分支指向的提交 id
    // 只读地拿到对象库。const 引用表示"你只能看，不能改我的对象库"。
    const ObjectStore& objects() const noexcept { return *objects_; }

    // ---- 用户命令对应的 7 个动作 ----
    void add(const fs::path& file);              // = minigit add
    void addAll();                               // = minigit add -a
    void commit(const std::string& message, const std::string& author = "unknown");  // = commit -m
    void createBranch(const std::string& name);  // = branch
    void checkout(const std::string& name);      // = checkout（会真的改动工作区文件！）
    void merge(const std::string& name);         ///< 冲突抛 MergeConflictError（= merge）
    std::vector<Commit> log(std::size_t limit = 0) const;  ///< limit==0 全部，从新到旧

    /// 对象存储：内容保持 JSON 文本，方便用记事本查看。
    std::string writeObject(const fs::path& file);                  // 存一个文件，返回哈希
    std::optional<nlohmann::json> readObject(const std::string& hash) const;  // 读回来

    // 拿暂存区。提供两个版本：非 const 版本给"要改暂存区"的代码用，
    // const 版本给"只读"的代码用 —— 这样 const 函数里也能安全访问。
    Stage& stage() noexcept { return stage_; }
    const Stage& stage() const noexcept { return stage_; }

private:
    // ---- 内部工具（不对外，因为用户不需要知道这些细节）----
    std::string readHead() const;  ///< 例如 "ref: refs/heads/main"
    void writeHead(const std::string& content);  // 写 HEAD（切换分支时用）
    void requireInitialized(const char* action) const;  // 没 init 就抛错，错误消息里带上动作名

    // 引用（ref）操作：refs/heads/<分支名> 文件里存的是一串提交 id
    fs::path branchRefPath(const std::string& branch) const;  // 算路径
    std::string readRef(const std::string& branch) const;     // 读这个分支指向哪
    void writeRef(const std::string& branch, const std::string& commit_id);  // 更新指针

    // 提交对象相关
    nlohmann::json loadCommitObject(const std::string& commit_id) const;  // 读一个提交的 JSON
    FileSnapshot snapshotOf(const std::string& commit_id) const;   // 某次提交的文件快照
    FileSnapshot headSnapshot() const;                            // 当前 HEAD 的快照
    FileSnapshot worktreeSnapshot() const;                        // 磁盘上真实文件的快照
    std::vector<std::string> parentsOf(const std::string& commit_id) const;  // 父提交列表（支持双父）
    // 把工作区从 previous 快照变成 next 快照：多出来的文件写入、少的删掉、变了的覆盖
    void materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous);
    static nlohmann::json makeCommitObject(const Commit& commit,
                                           const std::vector<std::string>& parents,
                                           const FileSnapshot& files);
    static void validateBranchName(const std::string& name);  ///< 非法抛 RepositoryError

    fs::path root_;  // 工作区根目录（绝对路径）
    /// 对象库用 unique_ptr 独占持有：Repository 析构时自动释放，杜绝内存泄漏。
    /// 【A4 改进点】为什么用 unique_ptr 而不是普通成员？
    ///   1) 对象库是"资源"（管着一个目录），用指针表达"我拥有它"；
    ///   2) unique_ptr 不可拷贝，从类型层面禁止"两个仓库共享一个对象库"这种错误；
    ///   3) Repository 析构时自动 delete，不需要手写 delete，也不会忘。
    std::unique_ptr<ObjectStore> objects_;
    Stage stage_;  // 暂存区（值成员：它很小，只有路径 + 一个数组）
};

}  // namespace minigit
