// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：实现 minigit 核心逻辑：对象库访问、暂存区、提交 DAG、分支、切换与三方合并 ｜
// 人工修改：待补充
// ==========================================
#include "Repository.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>
#include <system_error>

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
#include "Logger.hpp"

namespace minigit {
namespace {

std::int64_t nowSeconds() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

/// 去掉开头的 "./"，把 Windows 的 '\' 统一成 '/'。
std::string toRepoPath(const fs::path& relative) {
    std::string text = relative.generic_string();
    while (text.rfind("./", 0) == 0)
        text.erase(0, 2);
    return text;
}

std::string readWholeFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw PathError("无法读取文件: " + file.string());
    std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) throw PathError("读取文件时发生 I/O 错误: " + file.string());
    return bytes;
}

bool isRegularFile(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error) && !error;
}

/// 读第一行并裁掉行尾空白（引用文件里常有 "\n" 或 "\r\n"）。
std::string readFirstLine(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    std::string content;
    std::getline(input, content);
    while (!content.empty() &&
           (content.back() == '\r' || content.back() == '\n' || content.back() == ' '))
        content.pop_back();
    return content;
}

/// 分支名只允许安全字符（防止 "a b"、"-x"、"../x" 把 refs 目录搞坏）。
bool hasLegalBranchChars(const std::string& name) {
    for (const char ch : name) {
        const bool alnum =
            (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        if (!alnum && ch != '.' && ch != '_' && ch != '-' && ch != '/') return false;
    }
    return true;
}

/// 快照里某路径的哈希；不存在返回空串。
std::string hashIn(const FileSnapshot& snapshot, const std::string& path) {
    const auto it = snapshot.find(path);
    return it == snapshot.end() ? std::string{} : it->second;
}

/// 从一个提交出发，收集它自己与全部祖先（DFS）。
std::set<std::string>
collectAncestors(const std::string& start,
                 const std::function<std::vector<std::string>(const std::string&)>& parents_of) {
    std::set<std::string> ancestors;
    std::vector<std::string> stack{start};
    while (!stack.empty()) {
        const std::string id = stack.back();
        stack.pop_back();
        if (!ancestors.insert(id).second) continue;
        for (const std::string& parent : parents_of(id))
            stack.push_back(parent);
    }
    return ancestors;
}

}  // namespace

Repository::Repository(fs::path root)
    : root_(std::move(root)),
      objects_(std::make_unique<ObjectStore>(root_ / RepoLayout::kObjectsDir)),
      stage_(root_ / RepoLayout::kIndexFile) {
    // unique_ptr 表达"独占所有权"：Repository 析构自动释放对象库，也不会出现两个句柄指向同一资源。
}

void Repository::init() {
    if (isInitialized())
        throw RepositoryError("仓库已经存在，不需要重复初始化: " + rootDir().string());

    std::error_code error;
    for (const char* sub_dir : {"objects", "refs/heads", "logs"})  // logs 供日志系统使用
    {
        fs::create_directories(rootDir() / sub_dir, error);
        if (error)
            throw PathError(std::string("创建目录失败: ") + sub_dir + "：" + error.message());
    }
    writeHead(std::string("ref: refs/heads/") +
              RepoLayout::kDefaultBranch);  // 与 git 一致，HEAD 指向分支

    nlohmann::json config{{"version", 1},
                          {"default_branch", RepoLayout::kDefaultBranch},
                          {"created_at", nowSeconds()},
                          {"author", "unknown"}};
    AtomicFile config_file(rootDir() / "config.json");
    config_file.write(config.dump(4) + "\n");
    config_file.commit();

    stage_.clear();  // 顺手建一个空索引，status 读它不会报错
    stage_.save();
    Logger::info("Repository init called");
}

bool Repository::isInitialized() const {
    std::error_code error;
    const bool has_head = fs::exists(root_ / RepoLayout::kHeadFile, error) && !error;
    const bool has_objects = fs::is_directory(root_ / RepoLayout::kObjectsDir, error) && !error;
    return has_head && has_objects;
}

void Repository::requireInitialized(const char* action) const {
    if (!isInitialized())
        throw RepositoryError(std::string(action) +
                              " 失败：当前目录还不是 minigit 仓库（先执行 minigit init）");
}

std::string Repository::normalizePath(const fs::path& input) const {
    fs::path relative;
    if (input.is_absolute()) {
        std::error_code error;
        const fs::path absolute_input = fs::weakly_canonical(input, error);
        if (error) throw PathError("无法解析路径: " + input.string());
        const fs::path absolute_root = fs::weakly_canonical(root_, error);
        if (error) throw PathError("无法解析仓库根目录: " + root_.string());
        relative = absolute_input.lexically_relative(absolute_root);
    } else
        relative = input.lexically_normal();

    const std::string text = toRepoPath(relative);
    if (text.empty() || text == ".") throw PathError("路径为空");
    if (text.rfind("..", 0) == 0) throw PathError("路径越出了仓库根目录: " + input.string());
    return text;
}

std::string Repository::readHead() const {
    if (!isRegularFile(root_ / RepoLayout::kHeadFile))
        throw RepositoryError("无法读取 HEAD，仓库可能未初始化");
    return readFirstLine(root_ / RepoLayout::kHeadFile);
}

void Repository::writeHead(const std::string& content) {
    AtomicFile file(root_ / RepoLayout::kHeadFile);
    file.write(content + "\n");
    file.commit();
}

std::string Repository::currentBranch() const {
    const std::string head = readHead();
    const std::string prefix = "ref: refs/heads/";
    return head.rfind(prefix, 0) == 0 ? head.substr(prefix.size()) : std::string{};
}

fs::path Repository::branchRefPath(const std::string& branch) const {
    return root_ / RepoLayout::kRefsHeadsDir / fs::path(branch);
}

std::string Repository::readRef(const std::string& branch) const {
    const fs::path path = branchRefPath(branch);
    return isRegularFile(path) ? readFirstLine(path) : std::string{};
}

void Repository::writeRef(const std::string& branch, const std::string& commit_id) {
    AtomicFile file(branchRefPath(branch));
    file.write(commit_id + "\n");
    file.commit();
}

std::string Repository::headCommitId() const {
    const std::string branch = currentBranch();
    return branch.empty() ? std::string{} : readRef(branch);
}

std::string Repository::branchCommitId(const std::string& branch) const {
    return readRef(branch);
}

std::vector<std::string> Repository::listBranches() const {
    std::vector<std::string> branches;
    std::error_code error;
    const fs::path dir = root_ / RepoLayout::kRefsHeadsDir;
    if (!fs::is_directory(dir, error) || error) return branches;

    for (const fs::directory_entry& entry : fs::directory_iterator(dir, error)) {
        if (error) break;
        if (entry.is_regular_file()) branches.push_back(entry.path().filename().string());
    }
    std::sort(branches.begin(), branches.end());
    return branches;
}

nlohmann::json Repository::makeCommitObject(const Commit& commit,
                                            const std::vector<std::string>& parents,
                                            const FileSnapshot& files) {
    nlohmann::json object;
    object["type"] = "commit";
    object["version"] = 2;
    object["commit"] = commit;    // 复用 Commit 的 to_json（6 个契约字段）
    object["parents"] = parents;  // 支持两条父节点，log --graph 才画得出分支
    object["files"] = files;      // 快照：这一刻仓库里每个文件的指纹
    return object;
}

nlohmann::json Repository::loadCommitObject(const std::string& commit_id) const {
    return objects_->loadOrThrow(commit_id, "提交");
}

std::vector<std::string> Repository::parentsOf(const std::string& commit_id) const {
    if (commit_id.empty()) return {};
    const nlohmann::json object = loadCommitObject(commit_id);

    const auto parents_it = object.find("parents");
    if (parents_it != object.end() && parents_it->is_array())
        return parents_it->get<std::vector<std::string>>();

    // 兼容最早的单父格式：commit 字段里带 parent
    const std::string single =
        object.value("commit", nlohmann::json::object()).value("parent", std::string{});
    return single.empty() ? std::vector<std::string>{} : std::vector<std::string>{single};
}

FileSnapshot Repository::snapshotOf(const std::string& commit_id) const {
    FileSnapshot snapshot;
    if (commit_id.empty()) return snapshot;

    const nlohmann::json object = loadCommitObject(commit_id);
    const auto files = object.find("files");
    if (files == object.end() || !files->is_object()) return snapshot;

    for (const auto& item : files->items())
        snapshot[item.key()] = item.value().get<std::string>();
    return snapshot;
}

FileSnapshot Repository::headSnapshot() const {
    return snapshotOf(headCommitId());
}

FileSnapshot Repository::worktreeSnapshot() const {
    FileSnapshot snapshot;
    const IgnoreRules rules = IgnoreRules::load(root_);

    std::error_code error;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied,
                                        error);
    const fs::recursive_directory_iterator end;

    for (; it != end; it.increment(error)) {
        if (error) {
            error.clear();
            continue;
        }
        const bool is_directory = it->is_directory(error);
        const std::string key = toRepoPath(it->path().lexically_relative(root_));

        if (rules.ignored(key, is_directory)) {
            if (is_directory) it.disable_recursion_pending();
            continue;
        }
        if (is_directory || !isRegularFile(it->path())) continue;
        snapshot[key] = sha1Hex(readWholeFile(it->path()));
    }
    return snapshot;
}

std::optional<Commit> Repository::headCommit() const {
    const std::string id = headCommitId();
    if (id.empty()) return std::nullopt;

    const nlohmann::json object = loadCommitObject(id);
    const auto commit_it = object.find("commit");
    if (commit_it != object.end() && commit_it->is_object()) return commit_it->get<Commit>();
    return object.get<Commit>();  // 兼容早期"整个对象就是一个 Commit"的格式
}

std::vector<StageEntry> Repository::status() const {
    requireInitialized("status");

    Stage index(root_ / RepoLayout::kIndexFile);
    index.load();

    const FileSnapshot head = headSnapshot();
    const FileSnapshot work = worktreeSnapshot();
    std::map<std::string, StageEntry> result;

    for (const auto& item : work) {
        const std::string& path = item.first;
        const std::string& hash = item.second;

        if (const auto staged = index.find(path)) {
            if (staged->hash != hash) {
                result[path] = StageEntry{path, hash, FileStatus::Modified};  // 改了但没重新 add
                continue;
            }
            const auto committed = head.find(path);
            if (committed == head.end() || committed->second != staged->hash)
                result[path] = StageEntry{path, hash, FileStatus::Staged};  // 有待提交的改动
            continue;
        }

        const auto committed = head.find(path);
        if (committed == head.end())
            result[path] = StageEntry{path, hash, FileStatus::Untracked};
        else if (committed->second != hash)
            result[path] = StageEntry{path, hash, FileStatus::Modified};
        // 与 HEAD 完全一致 => Unmodified，不展示（和 git 一样）
    }

    // 索引里有、磁盘上没了 => 删除
    for (const StageEntry& entry : index.entries())
        if (work.find(entry.path) == work.end())
            result[entry.path] = StageEntry{entry.path, entry.hash, FileStatus::Deleted};

    // HEAD 里有、磁盘和索引里都没有 => 删除（删了文件但没 add）
    for (const auto& item : head)
        if (work.find(item.first) == work.end() && !index.contains(item.first))
            result[item.first] = StageEntry{item.first, item.second, FileStatus::Deleted};

    std::vector<StageEntry> entries;
    entries.reserve(result.size());
    for (const auto& item : result)
        entries.push_back(item.second);  // std::map 已按路径升序
    return entries;
}

void Repository::add(const fs::path& file) {
    requireInitialized("add");

    const std::string key = normalizePath(file);  // 越界路径在这里就被拦下
    const fs::path absolute = root_ / fs::path(key);
    if (!fs::exists(absolute)) throw PathError("文件不存在: " + file.string());

    // 支持 `add src`：等价于递归添加这个目录
    if (fs::is_directory(absolute)) {
        const IgnoreRules rules = IgnoreRules::load(root_);
        stage_.load();
        std::error_code error;
        fs::recursive_directory_iterator it(absolute, fs::directory_options::skip_permission_denied,
                                            error);
        const fs::recursive_directory_iterator end;
        for (; it != end; it.increment(error)) {
            if (error) {
                error.clear();
                continue;
            }
            const bool is_directory = it->is_directory(error);
            if (rules.ignored(toRepoPath(it->path().lexically_relative(root_)), is_directory)) {
                if (is_directory) it.disable_recursion_pending();
                continue;
            }
            if (is_directory || !isRegularFile(it->path())) continue;
            objects_->storeFile(it->path());
            stage_.add(root_, it->path());
        }
        stage_.save();
        return;
    }

    // 先入库：add 的瞬间就存好内容，之后文件再改也不影响这次提交
    objects_->storeFile(absolute);
    stage_.load();
    stage_.add(root_, absolute);
    stage_.save();
}

void Repository::addAll() {
    requireInitialized("add --all");

    stage_.load();
    stage_.addAll(root_);
    for (const StageEntry& entry : stage_.entries())  // 索引只有哈希，这里把内容补进对象库
    {
        const fs::path absolute = root_ / fs::path(entry.path);
        if (isRegularFile(absolute)) objects_->storeFile(absolute);
    }
    stage_.save();
}

void Repository::commit(const std::string& message, const std::string& author) {
    requireInitialized("commit");
    if (message.empty()) throw UsageError("提交说明不能为空，用 -m \"说明\" 指定");

    const std::string branch = currentBranch();
    if (branch.empty()) throw RepositoryError("当前不处于任何分支（detached HEAD），无法提交");

    stage_.load();
    if (stage_.entries().empty()) throw RepositoryError("暂存区是空的，先 add 再 commit");

    // 在父提交快照的基础上叠加本次改动，得到"提交后仓库的样子"
    FileSnapshot files = headSnapshot();
    for (const StageEntry& entry : stage_.entries()) {
        const fs::path absolute = root_ / fs::path(entry.path);
        if (!isRegularFile(absolute)) {
            files.erase(entry.path);  // add 之后文件被删了 => 本次提交记作删除
            continue;
        }
        if (!objects_->exists(entry.hash)) objects_->storeFile(absolute);  // 兜底补存
        files[entry.path] = entry.hash;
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
    if (!commit.parent.empty()) parents.push_back(commit.parent);

    // 先写对象再动引用：即使更新分支失败，也只会多一个没人引用的对象（可回收），不会出现"分支指向不存在的提交"。
    objects_->storeAt(commit.id, makeCommitObject(commit, parents, files));
    writeRef(branch, commit.id);

    stage_.clear();
    stage_.save();
    Logger::debug("新提交 " + commit.id + " 落在分支 " + branch + "，快照含 " +
                  std::to_string(files.size()) + " 个文件");
}

void Repository::validateBranchName(const std::string& name) {
    if (name.empty()) throw RepositoryError("分支名不能为空");
    if (name.size() > 100) throw RepositoryError("分支名太长（上限 100 字符）");
    if (name.front() == '-' || name.front() == '/' || name.front() == '.')
        throw RepositoryError("分支名不能以 - / . 开头: " + name);
    if (name.back() == '/' || name.back() == '.')
        throw RepositoryError("分支名不能以 / . 结尾: " + name);
    if (name.find("..") != std::string::npos || name.find("//") != std::string::npos)
        throw RepositoryError("分支名不能包含 .. 或 // : " + name);
    if (!hasLegalBranchChars(name))
        throw RepositoryError("分支名只能包含字母、数字、. _ - / : " + name);
}

void Repository::createBranch(const std::string& name) {
    requireInitialized("branch");
    validateBranchName(name);

    std::error_code error;
    if (fs::exists(branchRefPath(name), error) && !error)
        throw RepositoryError("分支已经存在: " + name);
    // 分支文件写当前提交 id；还没提交时写空串（等价于 git 的"未出生分支"）
    writeRef(name, headCommitId());
    Logger::debug("创建分支 " + name + " -> " + headCommitId());
}

void Repository::materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous) {
    for (const auto& item : next)  // 1) 把目标快照的每个文件按 blob 还原到磁盘
        objects_->restoreBlob(item.second, root_ / fs::path(item.first));

    for (const auto& item : previous)  // 2) 删掉"上个提交有、目标提交没有"的文件（未跟踪文件不动）
    {
        if (next.find(item.first) != next.end()) continue;
        std::error_code error;
        fs::remove(root_ / fs::path(item.first), error);
    }
}

void Repository::checkout(const std::string& name) {
    requireInitialized("checkout");
    validateBranchName(name);

    std::error_code error;
    if (!fs::exists(branchRefPath(name), error) || error)
        throw RepositoryError("分支不存在: " + name);
    if (name == currentBranch()) {
        Logger::info("已经在分支 " + name + " 上了");
        return;
    }

    // 脏工作区保护：有未提交改动直接切换，改动会被覆盖，必须拦住
    for (const StageEntry& entry : status())
        if (entry.status != FileStatus::Untracked)
            throw RepositoryError("工作区还有未提交的改动（" + entry.path +
                                  "），请先 commit 或撤销后再切换分支");

    const FileSnapshot current = headSnapshot();
    const std::string target_id = readRef(name);
    materializeSnapshot(target_id.empty() ? FileSnapshot{} : snapshotOf(target_id), current);
    writeHead(std::string("ref: refs/heads/") + name);

    stage_.clear();  // 切换后"索引 = 新分支的最新提交"，不需要额外暂存内容
    stage_.save();
    Logger::debug("已切换到分支 " + name);
}

void Repository::merge(const std::string& name) {
    requireInitialized("merge");
    validateBranchName(name);

    std::error_code error;
    if (!fs::exists(branchRefPath(name), error) || error)
        throw RepositoryError("分支不存在: " + name);

    const std::string branch = currentBranch();
    if (branch.empty()) throw RepositoryError("当前不处于任何分支，无法合并");

    const std::string theirs_id = readRef(name);
    if (theirs_id.empty())
        throw RepositoryError("分支 " + name + " 还没有任何提交，没有可合并的内容");

    const std::string ours_id = headCommitId();
    if (ours_id == theirs_id) {
        Logger::info("两个分支指向同一个提交，无需合并");
        return;
    }

    const FileSnapshot ours = snapshotOf(ours_id);
    const FileSnapshot theirs = snapshotOf(theirs_id);
    auto fastForwardTo = [&](const std::string& target) {
        materializeSnapshot(snapshotOf(target), ours);
        writeRef(branch, target);
        stage_.clear();
        stage_.save();
    };

    // 情况 1：当前分支还没有提交 => 直接把分支指针挪过去
    if (ours_id.empty()) {
        fastForwardTo(theirs_id);
        Logger::info("空分支合并 " + name + "：已直接快进到 " + theirs_id.substr(0, 7));
        return;
    }

    // 找共同祖先：先收集本方所有祖先，再从对方做 BFS，第一个命中的就是最近祖先
    auto parents_of = [this](const std::string& id) {
        return parentsOf(id);
    };
    const std::set<std::string> our_ancestors = collectAncestors(ours_id, parents_of);

    std::string base_id;
    std::vector<std::string> queue{theirs_id};
    std::set<std::string> visited;
    for (std::size_t cursor = 0; cursor < queue.size() && base_id.empty(); ++cursor) {
        const std::string id = queue[cursor];
        if (!visited.insert(id).second) continue;
        if (our_ancestors.count(id) != 0) {
            base_id = id;
            break;
        }
        for (const std::string& parent : parentsOf(id))
            queue.push_back(parent);
    }

    // 情况 2：目标分支是当前分支的祖先 => 已经包含，直接返回
    if (base_id == theirs_id) {
        Logger::info("分支 " + name + " 的内容已经全部包含在当前分支里，无需合并");
        return;
    }
    // 情况 3：当前分支是目标分支的祖先 => 快进
    if (base_id == ours_id) {
        fastForwardTo(theirs_id);
        Logger::info("快进合并 " + name + " -> " + theirs_id.substr(0, 7));
        return;
    }

    // 情况 4：真·三方合并，逐路径比 (base, ours, theirs)
    const FileSnapshot base = base_id.empty() ? FileSnapshot{} : snapshotOf(base_id);
    FileSnapshot merged;
    std::vector<std::string> conflicts;
    std::set<std::string> paths;
    for (const FileSnapshot* snapshot : {&base, &ours, &theirs})
        for (const auto& item : *snapshot)
            paths.insert(item.first);

    for (const std::string& path : paths) {
        const std::string ours_hash = hashIn(ours, path);
        const std::string theirs_hash = hashIn(theirs, path);
        const std::string base_hash = hashIn(base, path);

        std::string winner;
        if (ours_hash == theirs_hash)
            winner = ours_hash;  // 两边一致（含两边都删）
        else if (ours_hash == base_hash)
            winner = theirs_hash;  // 只有对方改 => 用对方
        else if (theirs_hash == base_hash)
            winner = ours_hash;  // 只有自己改 => 留自己
        else {
            conflicts.push_back(path);  // 两边都改且不一样
            continue;
        }
        if (!winner.empty()) merged[path] = winner;
    }

    if (!conflicts.empty()) {
        std::ostringstream message;
        message << "合并 " << name << " 时发现 " << conflicts.size() << " 个冲突文件：";
        for (std::size_t i = 0; i < conflicts.size(); ++i)
            message << (i == 0 ? " " : ", ") << conflicts[i];
        message << "。请手动保留想要的版本后重新 commit。";
        throw MergeConflictError(message.str());
    }

    materializeSnapshot(merged, ours);

    Commit commit;
    commit.parent = ours_id;
    commit.branch = branch;
    commit.message = "Merge branch '" + name + "'";
    commit.author = "minigit";
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);
    commit.validate();

    // 合并提交有两条父节点：这才是 log --graph 能画出分支的原因
    objects_->storeAt(commit.id, makeCommitObject(commit, {ours_id, theirs_id}, merged));
    writeRef(branch, commit.id);
    stage_.clear();
    stage_.save();
    Logger::debug("合并完成，产生提交 " + commit.id);
}

std::vector<Commit> Repository::log(std::size_t limit) const {
    requireInitialized("log");

    std::vector<Commit> commits;
    const std::string head = headCommitId();
    if (head.empty()) return commits;

    // BFS：离 HEAD 越近越先收集，合并历史里同一个提交不会被重复打印
    std::vector<std::string> queue{head};
    std::set<std::string> visited;
    for (std::size_t cursor = 0; cursor < queue.size(); ++cursor) {
        const std::string id = queue[cursor];
        if (!visited.insert(id).second) continue;

        const nlohmann::json object = loadCommitObject(id);
        const auto commit_it = object.find("commit");
        commits.push_back(commit_it != object.end() && commit_it->is_object()
                              ? commit_it->get<Commit>()
                              : object.get<Commit>());
        for (const std::string& parent : parentsOf(id))
            queue.push_back(parent);
    }

    // 从新到旧：时间戳大的在前；同一秒的提交保持遍历顺序
    std::stable_sort(commits.begin(), commits.end(), [](const Commit& lhs, const Commit& rhs) {
        return lhs.timestamp > rhs.timestamp;
    });
    if (limit > 0 && commits.size() > limit) commits.resize(limit);
    return commits;
}

std::string Repository::writeObject(const fs::path& file) {
    requireInitialized("writeObject");
    return objects_->storeFile(file);
}

std::optional<nlohmann::json> Repository::readObject(const std::string& hash) const {
    return objects_->load(hash);  // 非法哈希由 ObjectStore 抛 ObjectNotFoundError
}

}  // namespace minigit
