// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现仓库初始化、路径规范化、HEAD 读写；add/commit/merge/log 留待 A 补全
// 人工修改：待补充
// ==========================================

#include "Repository.hpp"

#include <chrono>
#include <fstream>
#include <string>
#include <utility>

#include "Exceptions.hpp"
#include "Logger.hpp"

namespace minigit
{
namespace
{

std::int64_t nowSeconds()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

/// 去掉开头的 "./"，把 Windows 的 '\' 统一成 '/'。
std::string toRepoPath(const fs::path& relative)
{
    std::string text = relative.generic_string();
    while (text.rfind("./", 0) == 0) {
        text.erase(0, 2);
    }
    return text;
}

} // namespace

Repository::Repository(fs::path root)
    : root_(std::move(root)), stage_(root_ / RepoLayout::kIndexFile)
{
}

void Repository::init()
{
    if (isInitialized()) {
        throw RepositoryError("仓库已经存在，不需要重复初始化: " + rootDir().string());
    }

    std::error_code error;
    fs::create_directories(rootDir() / "objects", error);
    if (error) {
        throw PathError("创建 objects 目录失败: " + error.message());
    }
    fs::create_directories(rootDir() / "refs" / "heads", error);
    if (error) {
        throw PathError("创建 refs/heads 目录失败: " + error.message());
    }

    // HEAD 永远指向一个分支引用，不直接存 commit id（与 git 一致）
    writeHead(std::string("ref: refs/heads/") + RepoLayout::kDefaultBranch);

    nlohmann::json config{
        {"version", 1},
        {"default_branch", RepoLayout::kDefaultBranch},
        {"created_at", nowSeconds()},
        {"author", "unknown"},
    };
    std::ofstream config_out(rootDir() / "config.json", std::ios::binary | std::ios::trunc);
    if (!config_out) {
        throw PathError("无法写入 config.json");
    }
    config_out << config.dump(4) << '\n';

    // 顺手建一个空索引，B 的 status 命令读它不会报错
    stage_.clear();
    stage_.save();

    Logger::info("Repository init called");
    Logger::debug("仓库根目录: " + root_.string());
}

bool Repository::isInitialized() const
{
    std::error_code error;
    const bool has_head = fs::exists(root_ / RepoLayout::kHeadFile, error) && !error;
    const bool has_objects = fs::is_directory(root_ / RepoLayout::kObjectsDir, error) && !error;
    return has_head && has_objects;
}

fs::path Repository::root() const noexcept
{
    return root_;
}

fs::path Repository::rootDir() const
{
    return root_ / RepoLayout::kRootDir;
}

std::string Repository::normalizePath(const fs::path& input) const
{
    fs::path relative;

    if (input.is_absolute())
    {
        std::error_code error;
        const fs::path absolute_input = fs::weakly_canonical(input, error);
        if (error) {
            throw PathError("无法解析路径: " + input.string());
        }
        const fs::path absolute_root = fs::weakly_canonical(root_, error);
        if (error) {
            throw PathError("无法解析仓库根目录: " + root_.string());
        }
        relative = absolute_input.lexically_relative(absolute_root);
    }
    else
    {
        relative = input.lexically_normal();
    }

    const std::string text = toRepoPath(relative);
    if (text.empty() || text == ".")
    {
        throw PathError("路径为空");
    }
    if (text.rfind("..", 0) == 0)
    {
        throw PathError("路径越出了仓库根目录: " + input.string());
    }
    return text;
}

fs::path Repository::workPath(const fs::path& relative) const
{
    return root_ / fs::path(normalizePath(relative));
}

std::string Repository::currentBranch() const
{
    const std::string head = readHead();
    const std::string prefix = "ref: refs/heads/";
    if (head.rfind(prefix, 0) != 0) {
        return {}; // detached HEAD 或 HEAD 损坏，交给上层判断
    }
    return head.substr(prefix.size());
}

void Repository::requireInitialized(const char* action) const
{
    if (!isInitialized()) {
        throw RepositoryError(std::string(action) + " 失败：当前目录还不是 minigit 仓库（先执行 minigit init）");
    }
}

std::string Repository::readHead() const
{
    std::ifstream input(root_ / RepoLayout::kHeadFile, std::ios::binary);
    if (!input) {
        throw RepositoryError("无法读取 HEAD，仓库可能未初始化");
    }
    std::string content;
    std::getline(input, content);
    while (!content.empty() && (content.back() == '\r' || content.back() == '\n')) {
        content.pop_back();
    }
    return content;
}

void Repository::writeHead(const std::string& content)
{
    std::error_code error;
    fs::create_directories(rootDir(), error);
    std::ofstream output(root_ / RepoLayout::kHeadFile, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw PathError("无法写入 HEAD");
    }
    output << content << '\n';
}

std::optional<Commit> Repository::headCommit() const
{
    // TODO(A): 分支文件为空 -> nullopt；否则 readObject(commit_id) 再反序列化成 Commit
    throw NotImplementedError("Repository::headCommit 还没实现（A 同学负责）");
}

std::vector<StageEntry> Repository::status() const
{
    requireInitialized("status");
    // TODO(A): 对比 工作区 vs index vs HEAD，算出 Untracked/Modified/Staged/Deleted
    throw NotImplementedError("Repository::status 还没实现（A 同学负责）");
}

void Repository::add(const fs::path& file)
{
    requireInitialized("add");
    // TODO(A): stage_.load(); stage_.add(root_, file); stage_.save();
    (void)file;
    throw NotImplementedError("Repository::add 还没实现（A 同学负责）");
}

void Repository::addAll()
{
    requireInitialized("add --all");
    // TODO(A): stage_.load(); stage_.addAll(root_); stage_.save();
    throw NotImplementedError("Repository::addAll 还没实现（A 同学负责）");
}

void Repository::commit(const std::string& message, const std::string& author)
{
    requireInitialized("commit");
    if (message.empty()) {
        throw UsageError("提交说明不能为空，用 -m \"说明\" 指定");
    }
    // TODO(A): 1) 取 HEAD 作为 parent  2) 组装 Commit 并 makeCommitId
    //          3) 写 objects/<id>      4) 更新 refs/heads/<branch>
    //          5) stage_.clear() + save() 6) 打印提交摘要
    (void)author;
    throw NotImplementedError("Repository::commit 还没实现（A 同学负责）");
}

void Repository::createBranch(const std::string& name)
{
    requireInitialized("branch");
    // TODO(A): 校验分支名（不能含空格 / .. / 以 / 结尾），已存在则抛 RepositoryError
    (void)name;
    throw NotImplementedError("Repository::createBranch 还没实现（A 同学负责）");
}

void Repository::checkout(const std::string& name)
{
    requireInitialized("checkout");
    // TODO(A): 分支不存在 -> RepositoryError；工作区脏 -> RepositoryError
    (void)name;
    throw NotImplementedError("Repository::checkout 还没实现（A 同学负责）");
}

void Repository::merge(const std::string& name)
{
    requireInitialized("merge");
    // TODO(A): 三方比较；同一路径内容冲突时抛 MergeConflictError
    (void)name;
    throw NotImplementedError("Repository::merge 还没实现（A 同学负责）");
}

std::vector<Commit> Repository::log(std::size_t limit) const
{
    requireInitialized("log");
    // TODO(A): 从 HEAD 沿 parent 往回走，limit == 0 表示全部
    (void)limit;
    throw NotImplementedError("Repository::log 还没实现（A 同学负责）");
}

std::string Repository::writeObject(const fs::path& file)
{
    requireInitialized("writeObject");
    // TODO(A): 读文件 -> sha1Hex -> 写到 objects/<hash 前 2 位>/<剩余 38 位>
    (void)file;
    throw NotImplementedError("Repository::writeObject 还没实现（A 同学负责）");
}

std::optional<nlohmann::json> Repository::readObject(const std::string& hash) const
{
    // TODO(A): hash 非法抛 ObjectNotFoundError；文件不存在返回 nullopt
    (void)hash;
    throw NotImplementedError("Repository::readObject 还没实现（A 同学负责）");
}

Stage& Repository::stage() noexcept
{
    return stage_;
}

const Stage& Repository::stage() const noexcept
{
    return stage_;
}

} // namespace minigit
