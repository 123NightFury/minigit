// Repository 相关声明：仓库布局、文件状态、暂存区 Stage 与仓库操作入口。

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

namespace fs = std::filesystem;

// 文件快照：相对路径（'/' 分隔）→ 内容 SHA-1。
using FileSnapshot = std::map<std::string, std::string>;

// 仓库内部固定路径与默认分支名。
struct RepoLayout {
    static constexpr const char* kRootDir = ".minigit";
    static constexpr const char* kObjectsDir = ".minigit/objects";
    static constexpr const char* kRefsHeadsDir = ".minigit/refs/heads";
    static constexpr const char* kHeadFile = ".minigit/HEAD";
    static constexpr const char* kIndexFile = ".minigit/index.json";
    static constexpr const char* kConfigFile = ".minigit/config.json";
    static constexpr const char* kDefaultBranch = "main";
};

// status 显示的文件状态。
enum class FileStatus {
    Untracked,
    Staged,
    Unmodified,
    Modified,
    Deleted
};

// 文件状态与字符串互转（index.json 持久化用）。
std::string toString(FileStatus status);
FileStatus statusFromString(const std::string& text);

// 暂存区条目：路径 + 内容指纹 + 状态。
struct StageEntry {
    std::string path;
    std::string hash;
    FileStatus status = FileStatus::Staged;

    bool operator==(const StageEntry& other) const;
    bool operator!=(const StageEntry& other) const;
};

// 暂存区：内存中的条目列表，持久化为 .minigit/index.json。
class Stage {
public:

    // 只记录索引文件路径，加载需调用 load()。
    explicit Stage(fs::path index_file = fs::path(RepoLayout::kIndexFile));

    // 校验路径并计算 SHA-1，将文件加入暂存区。
    void add(const fs::path& repo_root, const fs::path& file);
    // 递归扫描仓库，把未被忽略的文件全部暂存。
    void addAll(const fs::path& repo_root);

    // 移除指定路径的暂存条目（不删除磁盘文件）。
    void remove(const fs::path& file);
    // 清空内存中的暂存条目。
    void clear();
    // 是否已暂存该路径。
    bool contains(const std::string& path) const;
    // 查找条目，不存在返回 nullopt。
    std::optional<StageEntry> find(const std::string& path) const;
    // 只读访问全部暂存条目。
    const std::vector<StageEntry>& entries() const noexcept;

    // 从 index.json 重新加载；文件不存在按空索引处理。
    void load();
    // 原子写回 index.json。
    void save() const;

    // 序列化为 { version, entries }。
    nlohmann::json toJson() const;
    // 从 JSON 构造 Stage，并校验版本号与 entries 数组。
    static Stage fromJson(const nlohmann::json& j, fs::path index_file);

    // 索引文件格式版本。
    static constexpr int kIndexVersion = 1;

private:
    fs::path index_file_;             // .minigit/index.json
    std::vector<StageEntry> entries_;  // 按 path 排序的暂存条目
};

// 仓库操作入口：init / status / add / commit / branch / checkout / merge / log 等。
class Repository {
public:

    // 只绑定根目录及对象库、暂存区路径，不访问磁盘。
    explicit Repository(fs::path root = fs::current_path());

    // 初始化仓库：创建目录、HEAD、config.json 与空索引。
    void init();
    // HEAD 文件与 objects 目录同时存在即视为已初始化。
    bool isInitialized() const;

    // 工作区根目录 / .minigit 目录。
    fs::path root() const noexcept { return root_; }
    fs::path rootDir() const { return root_ / RepoLayout::kRootDir; }

    // 把输入路径规范化为相对仓库根的 '/' 路径，越界抛 PathError。
    std::string normalizePath(const fs::path& path) const;
    // 从 HEAD 解析当前分支名；detached HEAD 返回空串。
    std::string currentBranch() const;
    // 读取 HEAD 指向的提交；尚未提交返回 nullopt。
    std::optional<Commit> headCommit() const;
    // 对比 HEAD、暂存区与工作区，返回按路径排序的状态列表。
    std::vector<StageEntry> status() const;
    // 列出 refs/heads 下全部分支名（字典序）。
    std::vector<std::string> listBranches() const;
    // 当前分支最新提交 id；空仓库返回空串。
    std::string headCommitId() const;
    // 指定分支最新提交 id。
    std::string branchCommitId(const std::string& branch) const;

    // 只读访问对象库。
    const ObjectStore& objects() const noexcept { return *objects_; }

    // 存文件内容入对象库并写入暂存区；传入目录会递归处理。
    void add(const fs::path& file);
    // 暂存工作区全部改动。
    void addAll();
    // 生成提交对象、移动当前分支指针并清空暂存区。
    void commit(const std::string& message, const std::string& author = "unknown");
    // 以当前 HEAD 为起点新建分支。
    void createBranch(const std::string& name);
    // 切换分支：存在未提交改动时拒绝，按目标快照还原工作区。
    void checkout(const std::string& name);
    // 把指定分支合并到当前分支（已包含 / 快进 / 三方合并 / 冲突）。
    void merge(const std::string& name);
    // 从 HEAD 沿父提交遍历，按时间从新到旧返回；limit > 0 时截断。
    std::vector<Commit> log(std::size_t limit = 0) const;

    // 存入文件并返回哈希 / 按哈希读取对象。
    std::string writeObject(const fs::path& file);
    std::optional<nlohmann::json> readObject(const std::string& hash) const;

    // 访问暂存区。
    Stage& stage() noexcept { return stage_; }
    const Stage& stage() const noexcept { return stage_; }

private:

    // ---- 内部辅助函数 ----
    std::string readHead() const;
    void writeHead(const std::string& content);
    // 未初始化时抛 RepositoryError。
    void requireInitialized(const char* action) const;

    // 分支指针文件 .minigit/refs/heads/<branch> 的读写。
    fs::path branchRefPath(const std::string& branch) const;
    // 读取分支指向的提交 id；分支尚无提交返回空串。
    std::string readRef(const std::string& branch) const;
    // 原子写入分支指针。
    void writeRef(const std::string& branch, const std::string& commit_id);

    // 读取提交对象 JSON。
    nlohmann::json loadCommitObject(const std::string& commit_id) const;
    // 读取某次提交的 files 快照。
    FileSnapshot snapshotOf(const std::string& commit_id) const;
    // 当前分支最新提交的快照。
    FileSnapshot headSnapshot() const;
    // 扫描工作区并计算 SHA-1，得到此刻磁盘快照（忽略文件不纳入）。
    FileSnapshot worktreeSnapshot() const;
    // 读取提交的父提交列表（兼容旧格式的单个 parent 字段）。
    std::vector<std::string> parentsOf(const std::string& commit_id) const;

    // 把工作区变成 next 快照：还原 next 中文件，删除 previous 中有而 next 中没有的文件。
    void materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous);
    // 组装提交对象 JSON（type / version / commit / parents / files）。
    static nlohmann::json makeCommitObject(const Commit& commit,
                                           const std::vector<std::string>& parents,
                                           const FileSnapshot& files);
    // 校验分支名：非空、不以 - / . 开头或 / . 结尾、不含 .. 与 //。
    static void validateBranchName(const std::string& name);

    // 成员：工作区根目录、对象库（unique_ptr 独占）、暂存区。
    fs::path root_;                        // 工作区根目录

    std::unique_ptr<ObjectStore> objects_;  // 对象库
    Stage stage_;                           // 暂存区
};

}
