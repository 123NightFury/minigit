// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现 minigit 的全部核心逻辑：对象库、暂存区、提交 DAG、分支、切换与三方合并
// 人工修改：待补充
// ==========================================
#include "Repository.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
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

std::string readWholeFile(const fs::path& file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        throw PathError("无法读取文件: " + file.string());
    }
    std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) {
        throw PathError("读取文件时发生 I/O 错误: " + file.string());
    }
    return bytes;
}

bool isRegularFile(const fs::path& file)
{
    std::error_code error;
    return fs::is_regular_file(file, error) && !error;
}

/// 从字符集角度判断分支名是否安全（防止 "a b"、"-x"、"../x" 这类名字把 refs 目录搞坏）。
bool hasLegalBranchChars(const std::string& name)
{
    for (const char ch : name)
    {
        const bool alnum = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                           (ch >= '0' && ch <= '9');
        if (alnum || ch == '.' || ch == '_' || ch == '-' || ch == '/') {
            continue;
        }
        return false;
    }
    return true;
}

} // namespace

// ============================================================================
// 构造 / 生命周期
// ============================================================================

Repository::Repository(fs::path root)
    : root_(std::move(root)),
      objects_(std::make_unique<ObjectStore>(root_ / RepoLayout::kObjectsDir)),
      stage_(root_ / RepoLayout::kIndexFile)
{
    // unique_ptr 在这里的好处：ObjectStore 按需创建、自动销毁，
    // 即使 Repository 对象被移动/放进容器，也不会出现"两个对象库句柄指向同一份资源"的悬空问题。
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
    fs::create_directories(rootDir() / "logs", error); // B 的日志系统会用

    // HEAD 永远指向一个分支引用，不直接存 commit id（与 git 一致）
    writeHead(std::string("ref: refs/heads/") + RepoLayout::kDefaultBranch);

    nlohmann::json config{
        {"version", 1},
        {"default_branch", RepoLayout::kDefaultBranch},
        {"created_at", nowSeconds()},
        {"author", "unknown"},
    };
    AtomicFile config_file(rootDir() / "config.json");
    config_file.write(config.dump(4) + "\n");
    config_file.commit();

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

// ============================================================================
// 路径
// ============================================================================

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

// ============================================================================
// HEAD 与引用
// ============================================================================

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
    AtomicFile file(root_ / RepoLayout::kHeadFile);
    file.write(content + "\n");
    file.commit();
}

fs::path Repository::branchRefPath(const std::string& branch) const
{
    return root_ / RepoLayout::kRefsHeadsDir / fs::path(branch);
}

std::string Repository::readRef(const std::string& branch) const
{
    const fs::path path = branchRefPath(branch);
    if (!isRegularFile(path)) {
        return {};
    }

    std::ifstream input(path, std::ios::binary);
    std::string content;
    std::getline(input, content);
    while (!content.empty() && (content.back() == '\r' || content.back() == '\n' || content.back() == ' ')) {
        content.pop_back();
    }
    return content;
}

void Repository::writeRef(const std::string& branch, const std::string& commit_id)
{
    AtomicFile file(branchRefPath(branch));
    file.write(commit_id + "\n");
    file.commit();
}

std::string Repository::headCommitId() const
{
    const std::string branch = currentBranch();
    if (branch.empty()) {
        return {};
    }
    return readRef(branch);
}

std::string Repository::branchCommitId(const std::string& branch) const
{
    return readRef(branch);
}

std::vector<std::string> Repository::listBranches() const
{
    std::vector<std::string> branches;

    std::error_code error;
    const fs::path dir = root_ / RepoLayout::kRefsHeadsDir;
    if (!fs::is_directory(dir, error) || error) {
        return branches;
    }

    for (const fs::directory_entry& entry : fs::directory_iterator(dir, error))
    {
        if (error) {
            break;
        }
        if (entry.is_regular_file()) {
            branches.push_back(entry.path().filename().string());
        }
    }

    std::sort(branches.begin(), branches.end());
    return branches;
}

// ============================================================================
// 提交对象
// ============================================================================

nlohmann::json Repository::makeCommitObject(const Commit& commit,
                                            const std::vector<std::string>& parents,
                                            const FileSnapshot& files)
{
    nlohmann::json parent_list = nlohmann::json::array();
    for (const std::string& parent : parents) {
        parent_list.push_back(parent);
    }

    nlohmann::json file_table = nlohmann::json::object();
    for (const auto& item : files) {
        file_table[item.first] = item.second;
    }

    nlohmann::json object;
    object["type"] = "commit";
    object["version"] = 2;
    object["commit"] = commit;      // 复用 Commit 的 to_json（6 个契约字段）
    object["parents"] = parent_list; // 支持两条父节点，合并提交才画得出分支图
    object["files"] = file_table;    // 快照：这一刻仓库里每个文件的指纹
    return object;
}

nlohmann::json Repository::loadCommitObject(const std::string& commit_id) const
{
    return objects_->loadOrThrow(commit_id, "提交");
}

std::vector<std::string> Repository::parentsOf(const std::string& commit_id) const
{
    if (commit_id.empty()) {
        return {};
    }

    const nlohmann::json object = loadCommitObject(commit_id);
    std::vector<std::string> parents;

    const auto parents_it = object.find("parents");
    if (parents_it != object.end() && parents_it->is_array())
    {
        for (const nlohmann::json& parent : *parents_it) {
            parents.push_back(parent.get<std::string>());
        }
        return parents;
    }

    // 兼容最早的单父格式：commit 字段里带 parent
    const std::string single = object.value("commit", nlohmann::json::object()).value("parent", std::string{});
    if (!single.empty()) {
        parents.push_back(single);
    }
    return parents;
}

FileSnapshot Repository::snapshotOf(const std::string& commit_id) const
{
    FileSnapshot snapshot;
    if (commit_id.empty()) {
        return snapshot;
    }

    const nlohmann::json object = loadCommitObject(commit_id);
    const auto files = object.find("files");
    if (files == object.end() || !files->is_object()) {
        return snapshot;
    }

    for (const auto& item : files->items()) {
        snapshot[item.key()] = item.value().get<std::string>();
    }
    return snapshot;
}

FileSnapshot Repository::headSnapshot() const
{
    return snapshotOf(headCommitId());
}

FileSnapshot Repository::worktreeSnapshot() const
{
    FileSnapshot snapshot;
    const IgnoreRules rules = IgnoreRules::load(root_);

    std::error_code error;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, error);
    const fs::recursive_directory_iterator end;

    for (; it != end; it.increment(error))
    {
        if (error) {
            error.clear();
            continue;
        }

        const bool is_directory = it->is_directory(error);
        std::string key = toRepoPath(it->path().lexically_relative(root_));

        if (rules.ignored(key, is_directory))
        {
            if (is_directory) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (is_directory || !isRegularFile(it->path())) {
            continue;
        }

        snapshot[key] = sha1Hex(readWholeFile(it->path()));
    }

    return snapshot;
}

std::optional<Commit> Repository::headCommit() const
{
    const std::string id = headCommitId();
    if (id.empty()) {
        return std::nullopt;
    }

    const nlohmann::json object = loadCommitObject(id);
    const auto commit_it = object.find("commit");
    if (commit_it != object.end() && commit_it->is_object()) {
        return commit_it->get<Commit>();
    }
    return object.get<Commit>(); // 兼容早期"整个对象就是一个 Commit"的格式
}

// ============================================================================
// status：工作区 vs 索引 vs HEAD 三方对比
// ============================================================================

std::vector<StageEntry> Repository::status() const
{
    requireInitialized("status");

    Stage index(root_ / RepoLayout::kIndexFile);
    index.load();

    const FileSnapshot head = headSnapshot();
    const FileSnapshot work = worktreeSnapshot();

    std::map<std::string, StageEntry> result;

    for (const auto& item : work)
    {
        const std::string& path = item.first;
        const std::string& hash = item.second;

        const auto staged = index.find(path);
        if (staged.has_value())
        {
            if (staged->hash != hash) {
                // 工作区内容和当初 add 时不一样了 —— 还得重新 add
                result[path] = StageEntry{path, hash, FileStatus::Modified};
            }
            else {
                const auto committed = head.find(path);
                const bool unchanged_since_commit =
                    (committed != head.end() && committed->second == staged->hash);
                if (!unchanged_since_commit) {
                    // 索引里有、HEAD 里没有（或指纹不同）=> 这是一条待提交的改动
                    result[path] = StageEntry{path, hash, FileStatus::Staged};
                }
            }
            continue;
        }

        const auto committed = head.find(path);
        if (committed == head.end()) {
            result[path] = StageEntry{path, hash, FileStatus::Untracked};
        }
        else if (committed->second != hash) {
            result[path] = StageEntry{path, hash, FileStatus::Modified};
        }
        // 内容与 HEAD 完全一致 => Unmodified，不展示（和 git 一样）
    }

    // 索引里有、磁盘上没了 => 删除
    for (const StageEntry& entry : index.entries())
    {
        if (work.find(entry.path) == work.end()) {
            result[entry.path] = StageEntry{entry.path, entry.hash, FileStatus::Deleted};
        }
    }

    // HEAD 里有、磁盘上和索引里都没有 => 删除（直接 rm 了文件但没 add）
    for (const auto& item : head)
    {
        if (work.find(item.first) == work.end() && !index.contains(item.first)) {
            result[item.first] = StageEntry{item.first, item.second, FileStatus::Deleted};
        }
    }

    std::vector<StageEntry> entries;
    entries.reserve(result.size());
    for (const auto& item : result) {
        entries.push_back(item.second); // std::map 天然按路径升序
    }
    return entries;
}

// ============================================================================
// add
// ============================================================================

void Repository::add(const fs::path& file)
{
    requireInitialized("add");

    const std::string key = normalizePath(file); // 越界路径在这里就被拦下
    const fs::path absolute = root_ / fs::path(key);

    if (!fs::exists(absolute)) {
        throw PathError("文件不存在: " + file.string());
    }
    if (fs::is_directory(absolute)) {
        // 支持 `add src` 这种目录写法：等价于递归添加这个目录
        const IgnoreRules rules = IgnoreRules::load(root_);
        stage_.load();
        std::error_code error;
        for (fs::recursive_directory_iterator it(absolute, fs::directory_options::skip_permission_denied, error), end;
             it != end; it.increment(error))
        {
            if (error) {
                error.clear();
                continue;
            }
            const bool is_directory = it->is_directory(error);
            const std::string child_key = toRepoPath(it->path().lexically_relative(root_));
            if (rules.ignored(child_key, is_directory)) {
                if (is_directory) {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!is_directory && isRegularFile(it->path())) {
                objects_->storeFile(it->path());
                stage_.add(root_, it->path());
            }
        }
        stage_.save();
        return;
    }

    // 先入库：add 的瞬间就把文件内容存进对象库。
    // 这样即使之后文件又被改动，commit 提交的也还是"你 add 时看到的那份内容"，与 git 行为一致。
    objects_->storeFile(absolute);

    stage_.load();
    stage_.add(root_, absolute);
    stage_.save();
}

void Repository::addAll()
{
    requireInitialized("add --all");

    stage_.load();
    stage_.addAll(root_);

    // 给每个索引条目补上对象库里的 blob（内容已在 Stage::add 里算过哈希，这里只需再读一次文件）
    for (const StageEntry& entry : stage_.entries())
    {
        const fs::path absolute = root_ / fs::path(entry.path);
        if (isRegularFile(absolute)) {
            objects_->storeFile(absolute);
        }
    }

    stage_.save();
}

// ============================================================================
// commit
// ============================================================================

void Repository::commit(const std::string& message, const std::string& author)
{
    requireInitialized("commit");

    if (message.empty()) {
        throw UsageError("提交说明不能为空，用 -m \"说明\" 指定");
    }

    const std::string branch = currentBranch();
    if (branch.empty()) {
        throw RepositoryError("当前不处于任何分支（detached HEAD），无法提交");
    }

    stage_.load();
    if (stage_.entries().empty()) {
        throw RepositoryError("暂存区是空的，先 add 再 commit");
    }

    // 在父提交的快照基础上叠加本次改动，得到"提交后仓库的样子"
    FileSnapshot files = headSnapshot();

    for (const StageEntry& entry : stage_.entries())
    {
        const fs::path absolute = root_ / fs::path(entry.path);
        if (isRegularFile(absolute))
        {
            // 兜底：万一索引里的哈希在对象库中不存在（例如手改过 index.json），现场补存一份
            if (!objects_->exists(entry.hash)) {
                objects_->storeFile(absolute);
            }
            files[entry.path] = entry.hash;
        }
        else {
            files.erase(entry.path); // add 之后文件被删了 => 这次提交记作删除
        }
    }

    Commit commit;
    commit.parent = headCommitId();
    commit.branch = branch;
    commit.message = message;
    commit.author = author.empty() ? std::string("unknown") : author;
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);
    commit.validate();

    std::vector<std::string> parents;
    if (!commit.parent.empty()) {
        parents.push_back(commit.parent);
    }

    // 先写对象，再动引用：即使后面更新分支失败，也只是多了一个没人引用的对象（垃圾可回收），
    // 绝不会出现"分支指向一个不存在的提交"这种致命损坏。
    objects_->storeAt(commit.id, makeCommitObject(commit, parents, files));
    writeRef(branch, commit.id);

    stage_.clear();
    stage_.save();

    Logger::debug("新提交 " + commit.id + " 落在分支 " + branch + "，快照含 " +
                  std::to_string(files.size()) + " 个文件");
}

// ============================================================================
// 分支
// ============================================================================

void Repository::validateBranchName(const std::string& name)
{
    if (name.empty()) {
        throw RepositoryError("分支名不能为空");
    }
    if (name.size() > 100) {
        throw RepositoryError("分支名太长（上限 100 字符）");
    }
    if (name.front() == '-' || name.front() == '/' || name.front() == '.') {
        throw RepositoryError("分支名不能以 - / . 开头: " + name);
    }
    if (name.back() == '/' || name.back() == '.') {
        throw RepositoryError("分支名不能以 / . 结尾: " + name);
    }
    if (name.find("..") != std::string::npos || name.find("//") != std::string::npos) {
        throw RepositoryError("分支名不能包含 .. 或 // : " + name);
    }
    if (!hasLegalBranchChars(name)) {
        throw RepositoryError("分支名只能包含字母、数字、. _ - / : " + name);
    }
}

void Repository::createBranch(const std::string& name)
{
    requireInitialized("branch");
    validateBranchName(name);

    std::error_code error;
    if (fs::exists(branchRefPath(name), error) && !error) {
        throw RepositoryError("分支已经存在: " + name);
    }

    // 分支文件里写当前提交 id；空仓库还没提交时写空串（等价于 git 的"未出生分支"）
    writeRef(name, headCommitId());
    Logger::debug("创建分支 " + name + " -> " + headCommitId());
}

// ============================================================================
// 切换分支
// ============================================================================

void Repository::materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous)
{
    // 1) 把目标快照里的每个文件按 blob 还原到磁盘
    for (const auto& item : next) {
        objects_->restoreBlob(item.second, root_ / fs::path(item.first));
    }

    // 2) 删掉"上一个提交里有、目标提交里没有"的文件（只删受版本控制的，未跟踪文件不动）
    for (const auto& item : previous)
    {
        if (next.find(item.first) != next.end()) {
            continue;
        }
        std::error_code error;
        fs::remove(root_ / fs::path(item.first), error);
    }
}

void Repository::checkout(const std::string& name)
{
    requireInitialized("checkout");
    validateBranchName(name);

    std::error_code error;
    if (!fs::exists(branchRefPath(name), error) || error) {
        throw RepositoryError("分支不存在: " + name);
    }

    if (name == currentBranch())
    {
        Logger::info("已经在分支 " + name + " 上了");
        return;
    }

    // 脏工作区保护：有未提交的改动直接切分支，改动会被覆盖掉，必须拦住
    for (const StageEntry& entry : status())
    {
        if (entry.status == FileStatus::Modified || entry.status == FileStatus::Staged ||
            entry.status == FileStatus::Deleted)
        {
            throw RepositoryError("工作区还有未提交的改动（" + entry.path +
                                  "），请先 commit 或撤销后再切换分支");
        }
    }

    const FileSnapshot current = headSnapshot();
    const std::string target_id = readRef(name);
    const FileSnapshot target = target_id.empty() ? FileSnapshot{} : snapshotOf(target_id);

    materializeSnapshot(target, current);
    writeHead(std::string("ref: refs/heads/") + name);

    // 切换后索引清空：此时"索引 = 新分支的最新提交"，不需要额外的暂存内容
    stage_.clear();
    stage_.save();

    Logger::debug("已切换到分支 " + name + "，恢复 " + std::to_string(target.size()) + " 个文件");
}

// ============================================================================
// 合并（三方合并）
// ============================================================================

void Repository::merge(const std::string& name)
{
    requireInitialized("merge");
    validateBranchName(name);

    std::error_code error;
    if (!fs::exists(branchRefPath(name), error) || error) {
        throw RepositoryError("分支不存在: " + name);
    }

    const std::string branch = currentBranch();
    if (branch.empty()) {
        throw RepositoryError("当前不处于任何分支，无法合并");
    }

    const std::string theirs_id = readRef(name);
    if (theirs_id.empty()) {
        throw RepositoryError("分支 " + name + " 还没有任何提交，没有可合并的内容");
    }

    const std::string ours_id = headCommitId();
    if (ours_id == theirs_id) {
        Logger::info("两个分支指向同一个提交，无需合并");
        return;
    }

    const FileSnapshot ours = ours_id.empty() ? FileSnapshot{} : snapshotOf(ours_id);
    const FileSnapshot theirs = snapshotOf(theirs_id);

    // ---- 情况 1：当前分支还没有提交 => 直接把分支指针挪过去（快进）----
    if (ours_id.empty())
    {
        materializeSnapshot(theirs, ours);
        writeRef(branch, theirs_id);
        stage_.clear();
        stage_.save();
        Logger::info("空分支合并 " + name + "：已直接快进到 " + theirs_id.substr(0, 7));
        return;
    }

    // ---- 找共同祖先（merge base）----
    // 做法：先把当前分支的祖先集合打出来，再从目标分支做广度优先搜索，
    //       第一个落进祖先集合的就是"最近"的共同祖先（近似 LCA）。
    std::set<std::string> our_ancestors;
    {
        std::vector<std::string> queue{ours_id};
        while (!queue.empty())
        {
            const std::string id = queue.back();
            queue.pop_back();
            if (!our_ancestors.insert(id).second) {
                continue;
            }
            for (const std::string& parent : parentsOf(id)) {
                queue.push_back(parent);
            }
        }
    }

    std::string base_id;
    {
        std::vector<std::string> queue{theirs_id};
        std::set<std::string> visited;
        while (!queue.empty())
        {
            const std::string id = queue.front();
            queue.erase(queue.begin());
            if (!visited.insert(id).second) {
                continue;
            }
            if (our_ancestors.count(id) != 0) {
                base_id = id;
                break;
            }
            for (const std::string& parent : parentsOf(id)) {
                queue.push_back(parent);
            }
        }
    }

    // ---- 情况 2：目标分支是当前分支的祖先 => 已经包含，什么都不用做 ----
    if (base_id == theirs_id) {
        Logger::info("分支 " + name + " 的内容已经全部包含在当前分支里，无需合并");
        return;
    }

    // ---- 情况 3：当前分支是目标分支的祖先 => 快进 ----
    if (base_id == ours_id)
    {
        materializeSnapshot(theirs, ours);
        writeRef(branch, theirs_id);
        stage_.clear();
        stage_.save();
        Logger::info("快进合并 " + name + " -> " + theirs_id.substr(0, 7));
        return;
    }

    // ---- 情况 4：真·三方合并 ----
    const FileSnapshot base = base_id.empty() ? FileSnapshot{} : snapshotOf(base_id);

    FileSnapshot merged;
    std::vector<std::string> conflicts;

    std::set<std::string> paths;
    for (const auto& item : base) {
        paths.insert(item.first);
    }
    for (const auto& item : ours) {
        paths.insert(item.first);
    }
    for (const auto& item : theirs) {
        paths.insert(item.first);
    }

    auto lookup = [](const FileSnapshot& snapshot, const std::string& path) -> std::string {
        const auto it = snapshot.find(path);
        return it == snapshot.end() ? std::string{} : it->second;
    };

    for (const std::string& path : paths)
    {
        const std::string ours_hash = lookup(ours, path);
        const std::string theirs_hash = lookup(theirs, path);
        const std::string base_hash = lookup(base, path);

        if (ours_hash == theirs_hash)
        {
            // 两边一致（含"两边都删了"）
            if (!ours_hash.empty()) {
                merged[path] = ours_hash;
            }
            continue;
        }
        if (ours_hash == base_hash)
        {
            // 只有对方改了 => 采用对方的版本（含对方删除）
            if (!theirs_hash.empty()) {
                merged[path] = theirs_hash;
            }
            continue;
        }
        if (theirs_hash == base_hash)
        {
            // 只有自己改了 => 保留自己的版本
            if (!ours_hash.empty()) {
                merged[path] = ours_hash;
            }
            continue;
        }

        // 两边都改了，且改得不一样 => 冲突
        conflicts.push_back(path);
    }

    if (!conflicts.empty())
    {
        std::ostringstream message;
        message << "合并 " << name << " 时发现 " << conflicts.size() << " 个冲突文件：";
        for (std::size_t i = 0; i < conflicts.size(); ++i) {
            message << (i == 0 ? " " : ", ") << conflicts[i];
        }
        message << "。请手动保留想要的版本后重新 commit。";
        throw MergeConflictError(message.str());
    }

    // 把合并结果铺到工作区
    materializeSnapshot(merged, ours);

    Commit commit;
    commit.parent = ours_id;
    commit.branch = branch;
    commit.message = "Merge branch '" + name + "'";
    commit.author = "minigit";
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);
    commit.validate();

    // 合并提交有两条父节点：这才是"分支"能画出来的原因
    objects_->storeAt(commit.id, makeCommitObject(commit, {ours_id, theirs_id}, merged));
    writeRef(branch, commit.id);

    stage_.clear();
    stage_.save();

    Logger::debug("合并完成，产生提交 " + commit.id);
}

// ============================================================================
// 日志
// ============================================================================

std::vector<Commit> Repository::log(std::size_t limit) const
{
    requireInitialized("log");

    std::vector<Commit> commits;
    const std::string head = headCommitId();
    if (head.empty()) {
        return commits;
    }

    // 用广度优先（BFS）从 HEAD 往外走：这样"离 HEAD 越近"的提交越先被收集，
    // 同一条时间戳上的多个提交也能保持"新的在前"的可读顺序（合并提交尤其明显）。
    std::vector<std::string> queue{head};
    std::size_t cursor = 0;
    std::set<std::string> visited;

    while (cursor < queue.size())
    {
        const std::string id = queue[cursor++];

        if (!visited.insert(id).second) {
            continue; // 合并过的历史会有两条路通向同一个提交，别重复打印
        }

        const nlohmann::json object = loadCommitObject(id);
        const auto commit_it = object.find("commit");
        if (commit_it != object.end() && commit_it->is_object()) {
            commits.push_back(commit_it->get<Commit>());
        }
        else {
            commits.push_back(object.get<Commit>());
        }

        for (const std::string& parent : parentsOf(id))
        {
            if (visited.count(parent) == 0) {
                queue.push_back(parent);
            }
        }
    }

    // 从新到旧：时间戳大的在前。时间戳相同（同一秒提交两次）时保持遍历顺序。
    std::stable_sort(commits.begin(), commits.end(),
                     [](const Commit& lhs, const Commit& rhs) { return lhs.timestamp > rhs.timestamp; });

    if (limit > 0 && commits.size() > limit) {
        commits.resize(limit);
    }
    return commits;
}

// ============================================================================
// 对象存储（对外接口，内部委托给 ObjectStore）
// ============================================================================

std::string Repository::writeObject(const fs::path& file)
{
    requireInitialized("writeObject");
    return objects_->storeFile(file);
}

std::optional<nlohmann::json> Repository::readObject(const std::string& hash) const
{
    if (!ObjectStore::isValidHash(hash)) {
        throw ObjectNotFoundError("非法的对象哈希（必须是 40 位小写十六进制）: " + hash);
    }
    return objects_->load(hash);
}

const ObjectStore& Repository::objects() const noexcept
{
    return *objects_;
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
