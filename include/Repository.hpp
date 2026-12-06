// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义 Stage（暂存区）与 Repository（仓库）的完整公开接口契约
// 人工修改：待补充
// ==========================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Commit.hpp"

namespace minigit
{

/// 全项目统一使用这个别名，避免有人写 std::filesystem 有人写 fs。
namespace fs = std::filesystem;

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

    fs::path root_;
    Stage stage_;
};

} // namespace minigit
