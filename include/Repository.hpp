// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义 Stage（暂存区）与 Repository（仓库）的完整公开接口契约 ｜ 人工修改：待补充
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

namespace minigit {

/// 全项目统一别名，避免有人写 std::filesystem 有人写 fs。
namespace fs = std::filesystem;

/// 一次提交的"文件快照"：仓库相对路径 -> 内容 blob 哈希。
/// 这是 Git 里 tree（树对象）的简化版：记录"这一刻仓库长什么样"。
using FileSnapshot = std::map<std::string, std::string>;

/// 仓库目录布局常量：A、B 都只能通过这里取路径，禁止硬编码 ".minigit/xxx"。
struct RepoLayout {
    static constexpr const char* kRootDir = ".minigit";
    static constexpr const char* kObjectsDir = ".minigit/objects";
    static constexpr const char* kRefsHeadsDir = ".minigit/refs/heads";
    static constexpr const char* kHeadFile = ".minigit/HEAD";
    static constexpr const char* kIndexFile = ".minigit/index.json";
    static constexpr const char* kConfigFile = ".minigit/config.json";
    static constexpr const char* kDefaultBranch = "main";
};

/// 文件在工作区/索引中的状态。
enum class FileStatus {
    Untracked,   ///< 未跟踪
    Staged,      ///< 已暂存（add 过）
    Unmodified,  ///< 已提交且内容未变
    Modified,    ///< 已跟踪但内容被改动
    Deleted      ///< 已跟踪但文件被删除
};

std::string toString(FileStatus status);               ///< 枚举 -> "untracked"/...
FileStatus statusFromString(const std::string& text);  ///< 非法值抛 ParseError

/// 索引中的一条记录。
struct StageEntry {
    std::string path;  ///< 相对仓库根，统一 '/' 分隔
    std::string hash;  ///< 文件内容哈希（sha1Hex）
    FileStatus status = FileStatus::Staged;

    bool operator==(const StageEntry& other) const;
    bool operator!=(const StageEntry& other) const;
};

/// Stage：暂存区，对应 .minigit/index.json（负责人：A，stage.cpp）。
class Stage {
public:
    explicit Stage(fs::path index_file = fs::path(RepoLayout::kIndexFile));

    /// 单个文件加入暂存区；不存在/越界/仓库内部文件抛 PathError。
    void add(const fs::path& repo_root, const fs::path& file);
    void addAll(const fs::path& repo_root);  ///< 递归加入所有非忽略文件

    void remove(const fs::path& file);  ///< 不存在也不报错
    void clear();
    bool contains(const std::string& path) const;
    std::optional<StageEntry> find(const std::string& path) const;
    const std::vector<StageEntry>& entries() const noexcept;  ///< 按 path 升序

    void load();        ///< 文件不存在视为空索引（首次 add 前的正常状态）
    void save() const;  ///< 先写 .tmp 再 rename，避免写一半损坏索引

    nlohmann::json toJson() const;
    static Stage fromJson(const nlohmann::json& j, fs::path index_file);
    static constexpr int kIndexVersion = 1;

private:
    fs::path index_file_;
    std::vector<StageEntry> entries_;
};

/// Repository：一个 minigit 仓库（工作区根目录 + .minigit/，负责人：A）。
class Repository {
public:
    explicit Repository(fs::path root = fs::current_path());

    void init();  ///< 建 objects/refs/logs、HEAD、config.json、空索引
    bool isInitialized() const;

    fs::path root() const noexcept { return root_; }
    fs::path rootDir() const { return root_ / RepoLayout::kRootDir; }

    /// 用户输入（绝对路径 / ./a/b / a\b）规范成 "相对仓库根的 '/' 路径"，越界抛 PathError。
    std::string normalizePath(const fs::path& input) const;
    std::string currentBranch() const;         ///< detached 时返回空串
    std::optional<Commit> headCommit() const;  ///< 空仓库返回 nullopt
    std::vector<StageEntry> status() const;    ///< 工作区状态快照
    std::vector<std::string> listBranches() const;
    std::string headCommitId() const;
    std::string branchCommitId(const std::string& branch) const;
    const ObjectStore& objects() const noexcept { return *objects_; }

    void add(const fs::path& file);
    void addAll();
    void commit(const std::string& message, const std::string& author = "unknown");
    void createBranch(const std::string& name);
    void checkout(const std::string& name);
    void merge(const std::string& name);                   ///< 冲突抛 MergeConflictError
    std::vector<Commit> log(std::size_t limit = 0) const;  ///< limit==0 全部，从新到旧

    /// 对象存储：内容保持 JSON 文本，方便用记事本查看。
    std::string writeObject(const fs::path& file);
    std::optional<nlohmann::json> readObject(const std::string& hash) const;

    Stage& stage() noexcept { return stage_; }
    const Stage& stage() const noexcept { return stage_; }

private:
    std::string readHead() const;  ///< 例如 "ref: refs/heads/main"
    void writeHead(const std::string& content);
    void requireInitialized(const char* action) const;

    // 引用：refs/heads/<分支名> 里存的就是一串提交 id
    fs::path branchRefPath(const std::string& branch) const;
    std::string readRef(const std::string& branch) const;
    void writeRef(const std::string& branch, const std::string& commit_id);

    // 提交对象
    nlohmann::json loadCommitObject(const std::string& commit_id) const;
    FileSnapshot snapshotOf(const std::string& commit_id) const;
    FileSnapshot headSnapshot() const;
    FileSnapshot worktreeSnapshot() const;
    std::vector<std::string> parentsOf(const std::string& commit_id) const;
    void materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous);
    static nlohmann::json makeCommitObject(const Commit& commit,
                                           const std::vector<std::string>& parents,
                                           const FileSnapshot& files);
    static void validateBranchName(const std::string& name);  ///< 非法抛 RepositoryError

    fs::path root_;
    /// 对象库用 unique_ptr 独占持有：Repository 析构时自动释放，杜绝内存泄漏。
    std::unique_ptr<ObjectStore> objects_;
    Stage stage_;
};

}  // namespace minigit
