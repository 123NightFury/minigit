// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义 Stage（暂存区）与 Repository（仓库）的完整公开接口契约
// 人工修改：待补充
// ==========================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Commit.hpp"
#include "ObjectStore.hpp"

namespace minigit
{

/// 全项目统一使用这个别名，避免有人写 std::filesystem 有人写 fs。
namespace fs = std::filesystem;

/// 一次提交对应的"文件快照"：仓库相对路径 -> 文件内容的 blob 哈希。
/// 这就是 Git 里 "tree"（树对象）的简化版：它记录了"这一刻仓库长什么样"。
using FileSnapshot = std::map<std::string, std::string>;

/// 仓库目录布局常量。A、B 都只能通过这里拿路径，禁止硬编码 ".minigit/xxx" 字面量。
struct RepoLayout
{
    static constexpr const char* kRootDir = ".minigit";
    static constexpr const char* kObjectsDir = ".minigit/objects";
    static constexpr const char* kRefsHeadsDir = ".minigit/refs/heads";
    static constexpr const char* kHeadFile = ".minigit/HEAD";
    static constexpr const char* kIndexFile = ".minigit/index.json";
    static constexpr const char* kConfigFile = ".minigit/config.json";
    static constexpr const char* kDefaultBranch = "main";
};

/// 文件在工作区/索引中的状态。
enum class FileStatus
{
    Untracked,  ///< 未跟踪
    Staged,     ///< 已暂存（add 过）
    Unmodified, ///< 已提交且内容未变
    Modified,   ///< 已跟踪但内容被改动
    Deleted     ///< 已跟踪但文件被删除
};

/// 枚举 -> JSON 字符串（"untracked"/"staged"/...），B 直接拿去打印。
std::string toString(FileStatus status);

/// JSON 字符串 -> 枚举，非法值抛 ParseError。
FileStatus statusFromString(const std::string& text);

/// 索引中的一条记录。
struct StageEntry
{
    std::string path;                ///< 相对仓库根目录，统一用 '/' 分隔
    std::string hash;                ///< 文件内容哈希（sha1Hex）
    FileStatus status = FileStatus::Staged;

    bool operator==(const StageEntry& other) const;
    bool operator!=(const StageEntry& other) const;
};

// ============================================================================
// Stage：暂存区，对应 .minigit/index.json
// 负责人：A（stage.cpp）
// ============================================================================
class Stage
{
public:
    /// index_file 缺省就是仓库根下的 .minigit/index.json。
    explicit Stage(fs::path index_file = fs::path(RepoLayout::kIndexFile));

    /// 把单个文件（相对路径）加入暂存区；文件不存在抛 PathError。
    void add(const fs::path& repo_root, const fs::path& file);

    /// 递归把工作区所有非忽略文件加入暂存区。
    void addAll(const fs::path& repo_root);

    /// 从暂存区移除；不存在也不报错。
    void remove(const fs::path& file);

    /// 清空暂存区（提交成功后调用）。
    void clear();

    bool contains(const std::string& path) const;
    std::optional<StageEntry> find(const std::string& path) const;

    /// 按 path 升序排列的记录列表。
    const std::vector<StageEntry>& entries() const noexcept;

    /// 从 index_file 读取；文件不存在视为空索引（首次 add 前的正常状态）。
    void load();

    /// 写回 index_file：先写 .tmp 再 rename，避免写一半断电导致索引损坏。
    void save() const;

    nlohmann::json toJson() const;
    static Stage fromJson(const nlohmann::json& j, fs::path index_file);
    static constexpr int kIndexVersion = 1;

private:
    fs::path index_file_;
    std::vector<StageEntry> entries_;
};

// ============================================================================
// Repository：一个 minigit 仓库（工作区根目录 + .minigit/）
// 负责人：A（repository.cpp）
// ============================================================================
class Repository
{
public:
    /// root 是工作区根目录，缺省为当前目录。
    explicit Repository(fs::path root = fs::current_path());

    // ---- 生命周期 ----
    /// 创建 .minigit/{objects,refs/heads}、HEAD、config.json、空索引。
    /// 已初始化则抛 RepositoryError。
    void init();

    /// .minigit/HEAD 与 .minigit/objects 都存在才算已初始化。
    bool isInitialized() const;

    // ---- 只读查询 ----
    fs::path root() const noexcept;
    fs::path rootDir() const;

    /// 把用户输入（可能是绝对路径、./a/b、a\b）规范成 "相对仓库根的 '/' 路径"。
    /// 越出仓库根目录抛 PathError —— 这是 CLI 与底层共用的安全边界。
    std::string normalizePath(const fs::path& input) const;

    /// 相对路径 -> 绝对路径（内部会调 normalizePath 做校验）。
    fs::path workPath(const fs::path& relative) const;

    /// 当前分支名（解析 HEAD 得到），detached 情况返回空串。
    std::string currentBranch() const;

    /// HEAD 指向的提交；空仓库返回 std::nullopt。
    std::optional<Commit> headCommit() const;

    /// 工作区状态快照（未跟踪/已修改/已暂存），B 的 status 命令直接打印它。
    std::vector<StageEntry> status() const;

    /// 所有分支名（按字典序）。
    std::vector<std::string> listBranches() const;

    /// 当前分支 HEAD 指向的提交 id；仓库还没有任何提交时返回空串。
    std::string headCommitId() const;

    /// 指定分支指向的提交 id；分支不存在或还没提交返回空串。
    std::string branchCommitId(const std::string& branch) const;

    /// 只读访问对象库（统计对象数量、B 做可视化时用）。
    const ObjectStore& objects() const noexcept;

    // ---- 写操作 ----
    void add(const fs::path& file);
    void addAll();
    /// 提交暂存区；message 为空抛 UsageError，暂存区为空抛 RepositoryError。
    void commit(const std::string& message, const std::string& author = "unknown");
    void createBranch(const std::string& name);
    void checkout(const std::string& name);
    /// 冲突时抛 MergeConflictError（B 的 catch 分支负责红字提示）。
    void merge(const std::string& name);
    /// limit == 0 表示全部；返回从新到旧。
    std::vector<Commit> log(std::size_t limit = 0) const;

    // ---- 对象存储（对象内容保持 JSON 文本，方便同学用记事本查看）----
    /// 把文件内容写入 objects/<hash>，返回 hash。
    std::string writeObject(const fs::path& file);
    std::optional<nlohmann::json> readObject(const std::string& hash) const;

    // ---- 暂存区访问 ----
    Stage& stage() noexcept;
    const Stage& stage() const noexcept;

private:
    std::string readHead() const;          ///< 例如 "ref: refs/heads/main"
    void writeHead(const std::string& content);
    void requireInitialized(const char* action) const;

    // ---- 引用（refs/heads/<分支名> 里存的就是一串提交 id）----
    fs::path branchRefPath(const std::string& branch) const;
    std::string readRef(const std::string& branch) const;
    void writeRef(const std::string& branch, const std::string& commit_id);

    // ---- 提交对象 ----
    /// 读一个提交对象并还原成 Commit；对象缺失抛 ObjectNotFoundError。
    nlohmann::json loadCommitObject(const std::string& commit_id) const;

    /// 某个提交记录的完整文件快照（不存在则返回空 map）。
    FileSnapshot snapshotOf(const std::string& commit_id) const;

    /// 当前 HEAD 的文件快照（空仓库返回空 map）。
    FileSnapshot headSnapshot() const;

    /// 当前工作区的真实文件快照（受 .gitignore 约束）。
    FileSnapshot worktreeSnapshot() const;

    /// 把一个提交的父节点列出来（根提交返回空数组）。
    std::vector<std::string> parentsOf(const std::string& commit_id) const;

    /// 把快照里的文件"铺"到工作区（checkout / merge / 快进时用）。
    void materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous);

    /// 组装一个提交对象的 JSON（对象格式见 docs/contract.md）。
    static nlohmann::json makeCommitObject(const Commit& commit,
                                           const std::vector<std::string>& parents,
                                           const FileSnapshot& files);

    /// 校验分支名是否合法，不合法抛 RepositoryError。
    static void validateBranchName(const std::string& name);

    fs::path root_;
    /// 对象库用 unique_ptr 独占持有：Repository 析构时自动释放，杜绝内存泄漏。
    std::unique_ptr<ObjectStore> objects_;
    Stage stage_;
};

} // namespace minigit
