// Repository 实现：仓库初始化、路径规范化、状态比较、提交、分支、合并与日志。

#include "Repository.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <set>
#include <system_error>

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
#include "Logger.hpp"

namespace minigit {

namespace {

// 当前 Unix 时间戳（秒）。
std::int64_t nowSeconds() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

// 统一为 '/' 分隔并去掉开头的 "./"。
std::string toRepoPath(const fs::path& relative) {
    std::string text = relative.generic_string();
    while (text.size() >= 2 && text[0] == '.' && text[1] == '/') {
        text.erase(0, 2);
    }
    return text;
}

// 以二进制方式读取整个文件。
std::string readWholeFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw PathError("无法读取文件: " + file.string());

    std::string bytes;
    char ch = 0;
    while (input.get(ch)) {
        bytes.push_back(ch);
    }
    if (input.bad()) throw PathError("读取文件时发生 I/O 错误: " + file.string());
    return bytes;
}

// 是否为普通文件（不抛异常）。
bool isRegularFile(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error) && !error;
}

// 读取第一行并去掉行尾空白。
std::string readFirstLine(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    std::string content;
    std::getline(input, content);
    while (!content.empty() &&
           (content.back() == '\r' || content.back() == '\n' || content.back() == ' '))
        content.pop_back();
    return content;
}

// 分支名只允许字母、数字以及 . _ - /。
bool hasLegalBranchChars(const std::string& name) {
    for (const char ch : name) {
        const bool alnum =
            (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        if (!alnum && ch != '.' && ch != '_' && ch != '-' && ch != '/') return false;
    }
    return true;
}

// 在快照中查路径对应哈希，不存在返回空串。
std::string hashIn(const FileSnapshot& snapshot, const std::string& path) {
    const auto it = snapshot.find(path);
    if (it == snapshot.end()) {
        return std::string{};
    }
    return it->second;
}

// 判断字符串是否以指定前缀开头。
bool startsWith(const std::string& text, const std::string& prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (text[i] != prefix[i]) {
            return false;
        }
    }
    return true;
}

// 把快照中的路径全部并入集合。
void collectPaths(const FileSnapshot& snapshot, std::set<std::string>& paths) {
    for (const auto& item : snapshot) {
        paths.insert(item.first);
    }
}

// 按时间戳从新到旧排序。
bool newerFirst(const Commit& left, const Commit& right) {
    return left.timestamp > right.timestamp;
}

}

// 只记录根目录并绑定对象库、暂存区路径，不访问磁盘。
Repository::Repository(fs::path root)
    : root_(std::move(root)),

      objects_(std::make_unique<ObjectStore>(root_ / RepoLayout::kObjectsDir)),

      stage_(root_ / RepoLayout::kIndexFile) {

}

// 初始化：建目录、写 HEAD 与 config.json、生成空索引。
void Repository::init() {
    if (isInitialized())
        throw RepositoryError("仓库已经存在，不需要重复初始化: " + rootDir().string());

    std::error_code error;

    // 创建 objects、refs/heads、logs 三个子目录。
    const char* sub_dirs[] = {"objects", "refs/heads", "logs"};
    for (const char* sub_dir : sub_dirs) {

        fs::create_directories(rootDir() / sub_dir, error);
        if (error)
            throw PathError(std::string("创建目录失败: ") + sub_dir + "：" + error.message());
    }

    // HEAD 指向默认分支 main。
    writeHead(std::string("ref: refs/heads/") +
              RepoLayout::kDefaultBranch);

    // 写入仓库配置。
    nlohmann::json config{{"version", 1},
                          {"default_branch", RepoLayout::kDefaultBranch},
                          {"created_at", nowSeconds()},
                          {"author", "unknown"}};
    AtomicFile config_file(rootDir() / "config.json");
    config_file.write(config.dump(4) + "\n");
    config_file.commit();

    stage_.clear();
    stage_.save();
    Logger::info("Repository init called");
}

// HEAD 文件与 objects 目录都存在才算已初始化。
bool Repository::isInitialized() const {
    std::error_code error;
    const bool has_head = fs::exists(root_ / RepoLayout::kHeadFile, error) && !error;
    const bool has_objects = fs::is_directory(root_ / RepoLayout::kObjectsDir, error) && !error;
    return has_head && has_objects;
}

// 未初始化时统一抛 RepositoryError。
void Repository::requireInitialized(const char* action) const {
    if (!isInitialized())
        throw RepositoryError(std::string(action) +
                              " 失败：当前目录还不是 minigit 仓库（先执行 minigit init）");
}

// 统一成相对仓库根的 '/' 路径：绝对路径先规范化再求相对（防止同前缀但实际在仓库外），相对路径直接词法化简。
std::string Repository::normalizePath(const fs::path& input) const {
    fs::path relative;
    // 绝对路径：两边都 weakly_canonical 后再求相对路径。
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

    // 以 ".." 开头说明路径跑出了仓库。
    if (startsWith(text, "..")) throw PathError("路径越出了仓库根目录: " + input.string());
    return text;
}

// 读写 .minigit/HEAD（写操作原子完成）。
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

// HEAD 内容为 "ref: refs/heads/<name>" 时返回分支名，否则返回空串。
std::string Repository::currentBranch() const {
    const std::string head = readHead();
    const std::string prefix = "ref: refs/heads/";
    if (startsWith(head, prefix)) {
        return head.substr(prefix.size());
    }
    return std::string{};
}

// 分支指针文件路径：.minigit/refs/heads/<branch>。
fs::path Repository::branchRefPath(const std::string& branch) const {

    return root_ / RepoLayout::kRefsHeadsDir / fs::path(branch);
}

// 读取分支指向的提交 id；分支还没有提交时返回空串。
std::string Repository::readRef(const std::string& branch) const {
    const fs::path path = branchRefPath(branch);
    if (!isRegularFile(path)) {
        return std::string{};
    }
    return readFirstLine(path);
}

// 原子写入分支指针。
void Repository::writeRef(const std::string& branch, const std::string& commit_id) {
    AtomicFile file(branchRefPath(branch));
    file.write(commit_id + "\n");
    file.commit();
}

// 当前分支指向的提交 id。
std::string Repository::headCommitId() const {
    const std::string branch = currentBranch();
    if (branch.empty()) {
        return std::string{};
    }
    return readRef(branch);
}

// 指定分支指向的提交 id。
std::string Repository::branchCommitId(const std::string& branch) const {
    return readRef(branch);
}

// 列出 refs/heads 下的普通文件名并排序。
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

// 提交对象 JSON：type / version / commit / parents / files。
nlohmann::json Repository::makeCommitObject(const Commit& commit,
                                            const std::vector<std::string>& parents,
                                            const FileSnapshot& files) {
    nlohmann::json object;
    object["type"] = "commit";
    object["version"] = 2;
    object["commit"] = commit;
    object["parents"] = parents;
    object["files"] = files;
    return object;
}

// 读取提交对象，不存在或损坏时抛异常。
nlohmann::json Repository::loadCommitObject(const std::string& commit_id) const {

    return objects_->loadOrThrow(commit_id, "提交");
}

// 优先读 parents 数组，旧格式回退到 commit.parent。
std::vector<std::string> Repository::parentsOf(const std::string& commit_id) const {
    std::vector<std::string> parents;
    if (commit_id.empty()) return parents;
    const nlohmann::json object = loadCommitObject(commit_id);

    const auto parents_it = object.find("parents");
    if (parents_it != object.end() && parents_it->is_array()) {
        return parents_it->get<std::vector<std::string>>();
    }

    if (object.contains("commit") && object["commit"].is_object()) {
        const std::string single = object["commit"].value("parent", std::string{});
        if (!single.empty()) {
            parents.push_back(single);
        }
    }
    return parents;
}

// 读取提交对象的 files 字段，得到 路径→哈希 快照。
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

// 当前分支最新提交的快照。
FileSnapshot Repository::headSnapshot() const {
    return snapshotOf(headCommitId());
}

// 扫描工作区现场计算快照；忽略规则命中的目录跳过整棵子树。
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

// 解析 HEAD 指向的 Commit；空仓库返回 nullopt。
std::optional<Commit> Repository::headCommit() const {
    const std::string id = headCommitId();
    if (id.empty()) return std::nullopt;

    const nlohmann::json object = loadCommitObject(id);
    const auto commit_it = object.find("commit");
    if (commit_it != object.end() && commit_it->is_object()) return commit_it->get<Commit>();
    return object.get<Commit>();
}

// 三轮比较：工作区文件对暂存区/HEAD；暂存区有而工作区无；HEAD 有而两者都无。
std::vector<StageEntry> Repository::status() const {
    requireInitialized("status");

    Stage index(root_ / RepoLayout::kIndexFile);
    index.load();

    // 三份清单：上次提交的快照、暂存区、当前磁盘。
    const FileSnapshot head = headSnapshot();
    const FileSnapshot work = worktreeSnapshot();
    std::map<std::string, StageEntry> result;

    // 第一轮：磁盘上的文件，有暂存条目先和暂存区比，否则和 HEAD 比。
    for (const auto& item : work) {
        const std::string& path = item.first;
        const std::string& hash = item.second;

        const std::optional<StageEntry> staged = index.find(path);
        if (staged.has_value()) {
            if (staged->hash != hash) {
                result[path] = StageEntry{path, hash, FileStatus::Modified};
                continue;
            }

            const std::string committed_hash = hashIn(head, path);
            if (committed_hash.empty() || committed_hash != staged->hash) {
                result[path] = StageEntry{path, hash, FileStatus::Staged};
            }
            continue;
        }

        const std::string committed_hash = hashIn(head, path);
        if (committed_hash.empty()) {
            result[path] = StageEntry{path, hash, FileStatus::Untracked};
        } else if (committed_hash != hash) {
            result[path] = StageEntry{path, hash, FileStatus::Modified};
        }

    }

    // 第二轮：暂存过但磁盘上已删除 → Deleted。
    for (const StageEntry& entry : index.entries()) {
        if (work.find(entry.path) == work.end()) {
            result[entry.path] = StageEntry{entry.path, entry.hash, FileStatus::Deleted};
        }
    }

    // 第三轮：HEAD 里有、磁盘和暂存区都没有 → Deleted。
    for (const auto& item : head) {
        if (work.find(item.first) == work.end() && !index.contains(item.first)) {
            result[item.first] = StageEntry{item.first, item.second, FileStatus::Deleted};
        }
    }

    std::vector<StageEntry> entries;
    entries.reserve(result.size());
    for (const auto& item : result) {
        entries.push_back(item.second);
    }
    return entries;
}

// 单个文件：先存内容再记暂存区；目录：递归过滤忽略项后逐个处理。
void Repository::add(const fs::path& file) {
    requireInitialized("add");

    const std::string key = normalizePath(file);
    const fs::path absolute = root_ / fs::path(key);
    if (!fs::exists(absolute)) throw PathError("文件不存在: " + file.string());

    // 目录分支：递归遍历，命中忽略规则的目录直接跳过子树。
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

    // 单个文件分支：先写入对象库，再更新暂存区并保存。
    objects_->storeFile(absolute);
    stage_.load();
    stage_.add(root_, absolute);
    stage_.save();
}

// 暂存全部改动：先扫描记名单，再把文件内容补进对象库。
void Repository::addAll() {
    requireInitialized("add --all");

    stage_.load();
    stage_.addAll(root_);
    for (const StageEntry& entry : stage_.entries())
    {
        const fs::path absolute = root_ / fs::path(entry.path);
        if (isRegularFile(absolute)) objects_->storeFile(absolute);
    }
    stage_.save();
}

// 以上次提交快照为底叠加暂存区，生成提交对象并移动分支指针，最后清空暂存区。
void Repository::commit(const std::string& message, const std::string& author) {
    requireInitialized("commit");
    if (message.empty()) throw UsageError("提交说明不能为空，用 -m \"说明\" 指定");

    const std::string branch = currentBranch();
    if (branch.empty()) throw RepositoryError("当前不处于任何分支（detached HEAD），无法提交");

    stage_.load();
    if (stage_.entries().empty()) throw RepositoryError("暂存区是空的，先 add 再 commit");

    // 新快照以上次提交为底：暂存文件写入/覆盖，磁盘上已删的文件从快照移除。
    FileSnapshot files = headSnapshot();
    for (const StageEntry& entry : stage_.entries()) {
        const fs::path absolute = root_ / fs::path(entry.path);
        if (!isRegularFile(absolute)) {
            files.erase(entry.path);
            continue;
        }
        if (!objects_->exists(entry.hash)) objects_->storeFile(absolute);
        files[entry.path] = entry.hash;
    }

    Commit commit;
    // 填写提交元信息并计算提交 id。
    commit.parent = headCommitId();
    commit.branch = branch;
    commit.message = message;
    if (author.empty()) {
        commit.author = "unknown";
    } else {
        commit.author = author;
    }
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);
    commit.validate();

    std::vector<std::string> parents;
    if (!commit.parent.empty()) parents.push_back(commit.parent);

    // 先写提交对象，再移动分支指针，避免分支指向不存在的对象。
    objects_->storeAt(commit.id, makeCommitObject(commit, parents, files));
    writeRef(branch, commit.id);

    stage_.clear();
    stage_.save();
    Logger::debug("新提交 " + commit.id + " 落在分支 " + branch + "，快照含 " +
                  std::to_string(files.size()) + " 个文件");
}

// 分支名会变成文件路径，禁止空名、危险字符以及 .. 或 // 组合。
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

// 新分支指针写入当前 HEAD 的提交 id，不复制任何文件。
void Repository::createBranch(const std::string& name) {
    requireInitialized("branch");
    validateBranchName(name);

    std::error_code error;
    if (fs::exists(branchRefPath(name), error) && !error)
        throw RepositoryError("分支已经存在: " + name);

    writeRef(name, headCommitId());
    Logger::debug("创建分支 " + name + " -> " + headCommitId());
}

// 按 next 快照还原文件，并删除 previous 中有而 next 中没有的文件。
void Repository::materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous) {
    for (const auto& item : next)
        objects_->restoreBlob(item.second, root_ / fs::path(item.first));

    for (const auto& item : previous)
    {
        if (next.find(item.first) != next.end()) continue;
        std::error_code error;
        fs::remove(root_ / fs::path(item.first), error);
    }
}

// 切换分支：校验分支存在、工作区无未提交改动，再替换工作区文件并移动 HEAD。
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

    // 任何已跟踪文件的未提交改动都会阻止切换（未跟踪文件不阻止）。
    for (const StageEntry& entry : status())
        if (entry.status != FileStatus::Untracked)
            throw RepositoryError("工作区还有未提交的改动（" + entry.path +
                                  "），请先 commit 或撤销后再切换分支");

    // 目标分支快照与当前快照做差，更新工作区。
    const FileSnapshot current = headSnapshot();
    const std::string target_id = readRef(name);

    FileSnapshot target;
    if (!target_id.empty()) {
        target = snapshotOf(target_id);
    }
    materializeSnapshot(target, current);
    writeHead(std::string("ref: refs/heads/") + name);

    stage_.clear();
    stage_.save();
    Logger::debug("已切换到分支 " + name);
}

// 合并四种情况：同一提交 / 对方已包含 / 快进 / 三方合并；冲突时不改动磁盘。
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

    if (ours_id.empty()) {
        materializeSnapshot(snapshotOf(theirs_id), ours);
        writeRef(branch, theirs_id);
        stage_.clear();
        stage_.save();
        Logger::info("空分支合并 " + name + "：已直接快进到 " + theirs_id.substr(0, 7));
        return;
    }

    const FileSnapshot theirs = snapshotOf(theirs_id);

    // 栈 + set 做 DFS，收集当前分支的全部祖先提交。
    std::set<std::string> our_ancestors;
    std::vector<std::string> stack;
    stack.push_back(ours_id);
    while (!stack.empty()) {
        const std::string id = stack.back();
        stack.pop_back();
        if (our_ancestors.count(id) != 0) {
            continue;
        }
        our_ancestors.insert(id);
        const std::vector<std::string> parents = parentsOf(id);
        for (const std::string& parent : parents) {
            stack.push_back(parent);
        }
    }

    // 从对方提交出发做 BFS，第一个也出现在我方祖先集合中的提交即最近共同祖先。
    std::string base_id;
    std::vector<std::string> queue;
    queue.push_back(theirs_id);
    std::set<std::string> visited;
    std::size_t cursor = 0;
    while (cursor < queue.size()) {
        const std::string id = queue[cursor];
        ++cursor;
        if (visited.count(id) != 0) {
            continue;
        }
        visited.insert(id);
        if (our_ancestors.count(id) != 0) {
            base_id = id;
            break;
        }
        const std::vector<std::string> parents = parentsOf(id);
        for (const std::string& parent : parents) {
            queue.push_back(parent);
        }
    }

    // 对方提交已包含在我的历史中，无需合并。
    if (base_id == theirs_id) {
        Logger::info("分支 " + name + " 的内容已经全部包含在当前分支里，无需合并");
        return;
    }

    // 我这边没有新提交，可直接快进到对方。
    if (base_id == ours_id) {
        materializeSnapshot(theirs, ours);
        writeRef(branch, theirs_id);
        stage_.clear();
        stage_.save();
        Logger::info("快进合并 " + name + " -> " + theirs_id.substr(0, 7));
        return;
    }

    FileSnapshot base;
    if (!base_id.empty()) {
        base = snapshotOf(base_id);
    }

    // 三方合并：对三份快照的路径并集逐个比较。
    FileSnapshot merged;
    std::vector<std::string> conflicts;
    std::set<std::string> paths;
    collectPaths(base, paths);
    collectPaths(ours, paths);
    collectPaths(theirs, paths);

    for (const std::string& path : paths) {
        const std::string ours_hash = hashIn(ours, path);
        const std::string theirs_hash = hashIn(theirs, path);
        const std::string base_hash = hashIn(base, path);

        // 两边相同取该版本；只有一边相对 base 修改则取修改方；两边都改且不同即冲突。
        std::string winner;
        if (ours_hash == theirs_hash) {
            winner = ours_hash;
        } else if (ours_hash == base_hash) {
            winner = theirs_hash;
        } else if (theirs_hash == base_hash) {
            winner = ours_hash;
        } else {
            conflicts.push_back(path);
            continue;
        }
        if (!winner.empty()) {
            merged[path] = winner;
        }
    }

    // 存在冲突则整体失败，工作区一个文件都不改。
    if (!conflicts.empty()) {

        std::string message =
            "合并 " + name + " 时发现 " + std::to_string(conflicts.size()) + " 个冲突文件：";
        for (std::size_t i = 0; i < conflicts.size(); ++i) {
            if (i == 0) {
                message += " ";
            } else {
                message += ", ";
            }
            message += conflicts[i];
        }
        message += "。请手动保留想要的版本后重新 commit。";
        throw MergeConflictError(message);
    }

    // 无冲突：铺开合并结果，并生成双父提交。
    materializeSnapshot(merged, ours);

    Commit commit;
    commit.parent = ours_id;
    commit.branch = branch;
    commit.message = "Merge branch '" + name + "'";
    commit.author = "minigit";
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);
    commit.validate();

    std::vector<std::string> parents;
    parents.push_back(ours_id);
    parents.push_back(theirs_id);
    objects_->storeAt(commit.id, makeCommitObject(commit, parents, merged));
    writeRef(branch, commit.id);
    stage_.clear();
    stage_.save();
    Logger::debug("合并完成，产生提交 " + commit.id);
}

// 从 HEAD 出发 BFS 遍历全部祖先，按时间从新到旧排序，limit > 0 时取前 limit 条。
std::vector<Commit> Repository::log(std::size_t limit) const {
    requireInitialized("log");

    std::vector<Commit> commits;
    const std::string head = headCommitId();
    if (head.empty()) return commits;

    std::vector<std::string> queue;
    queue.push_back(head);
    std::set<std::string> visited;
    std::size_t cursor = 0;
    while (cursor < queue.size()) {
        const std::string id = queue[cursor];
        ++cursor;
        if (visited.count(id) != 0) {
            continue;
        }
        visited.insert(id);

        const nlohmann::json object = loadCommitObject(id);
        const auto commit_it = object.find("commit");

        if (commit_it != object.end() && commit_it->is_object()) {
            commits.push_back(commit_it->get<Commit>());
        } else {
            commits.push_back(object.get<Commit>());
        }
        const std::vector<std::string> parents = parentsOf(id);
        for (const std::string& parent : parents) {
            queue.push_back(parent);
        }
    }

    // 时间相同时保持 BFS 访问顺序。
    std::stable_sort(commits.begin(), commits.end(), newerFirst);
    if (limit > 0 && commits.size() > limit) commits.resize(limit);
    return commits;
}

// 存入文件并返回哈希 / 按哈希读取对象 JSON。
std::string Repository::writeObject(const fs::path& file) {
    requireInitialized("writeObject");
    return objects_->storeFile(file);
}

std::optional<nlohmann::json> Repository::readObject(const std::string& hash) const {
    return objects_->load(hash);
}

}
