// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：实现 minigit 核心逻辑：对象库访问、暂存区、提交 DAG、分支、切换与三方合并 ｜
// 人工修改：待补充
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 整个 minigit 的"总指挥部"
// ============================================================================
//   前面几个文件都是"零件"：存内容（ObjectStore）、算指纹（Commit）、
//   记名单（Stage）、判忽略（IgnoreRules）、安全写盘（AtomicFile）。
//   这个文件负责把它们**按用户敲的命令串起来**。
//
//   它自己几乎没有新算法 —— 90% 的代码是"调度 + 校验 + 写指针"。所以读它的
//   正确姿势不是从头读，而是**按命令分段跳着读**：
//
//     命令        ->  入口函数（本文件行号）
//     init            Repository::init                 第 196 行
//     status          Repository::status               第 511 行
//     add             Repository::add                  第 582 行
//     add -a          Repository::addAll               第 630 行
//     commit          Repository::commit               第 653 行
//     branch          Repository::createBranch         第 729 行
//     checkout        Repository::checkout             第 770 行
//     merge           Repository::merge                第 821 行 ★ 最难
//     log             Repository::log                  第 995 行
//
//   中间还夹着一批"私有工具"（readHead / writeRef / snapshotOf / parentsOf ...），
//   它们是命令的砖头，建议遇到时再回头看，别一开始就啃。
//
// ============================================================================
// 【读懂这个文件必须建立的 4 个心理模型】
// ============================================================================
//   模型 1：分支 = 一个存着提交 id 的文本文件。
//           refs/heads/main 里的内容就是 "cdf4a35b..."，仅此而已。
//           "切换分支" = 改 HEAD 的内容；"提交" = 改 main 的内容。
//
//   模型 2：提交 = 一个 JSON 对象，里面装着"文件快照"。
//           { type:"commit", commit:{6个字段}, parents:[...], files:{"a.txt":"3fa1..."} }
//           注意它存的是"每个文件的指纹"，不是文件内容。内容在 objects/ 里另外存。
//           所以"提交"很轻，"文件内容"很重，二者分开存 = Git 又快又省空间的原因。
//
//   模型 3：快照对比 = 计算一切状态的方法。
//           工作区快照、索引快照、HEAD 快照，三份一对比，谁新增谁改了谁删了一目了然。
//           status、merge、checkout 全都是这个套路的变体。
//
//   模型 4：先写对象，再改指针（顺序不能反）。
//           如果先改 refs 再写对象，中途崩溃就会出现"分支指向一个不存在的提交"，
//           仓库直接坏掉。反过来则最多多出几个没人引用的孤儿对象 —— 无害，可清理。
// ============================================================================
#include "Repository.hpp"

#include <algorithm>    // std::sort / std::stable_sort
#include <chrono>       // 取当前时间做时间戳
#include <fstream>      // 读文件、读 HEAD、读 refs
#include <memory>       // std::make_unique
#include <set>          // std::set：自动去重的集合，遍历历史时防止死循环
#include <system_error> // std::error_code

#include "AtomicFile.hpp"  // 原子写 HEAD / config / refs
#include "Exceptions.hpp"  // 全部异常类型
#include "IgnoreRules.hpp" // 扫描工作区时过滤
#include "Logger.hpp"      // 日志

namespace minigit {
// 匿名命名空间：本文件私有的小工具，别的 .cpp 看不见
namespace {

// 当前 Unix 时间戳（秒）。写成函数而不是每次直接取，是为了以后想"伪造时间"方便。
std::int64_t nowSeconds() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();  // 从纪元到现在的时长
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();  // 转成秒数
}

/// 去掉开头的 "./"，把 Windows 的 '\' 统一成 '/'。
/// generic_string() 就是干这个的：把平台分隔符统一成 '/'。
/// 为什么必须统一？因为 index.json、快照里的 key 全都是 '/' 形式，
/// 不统一的话 Windows 上算出来是 "src\a.cpp"，和 index 里的 "src/a.cpp" 对不上。
std::string toRepoPath(const fs::path& relative) {
    std::string text = relative.generic_string();
    while (text.size() >= 2 && text[0] == '.' && text[1] == '/') {
        text.erase(0, 2);
    }
    return text;
}

// 整个文件读进内存（二进制模式：不转换换行，保证同一文件在任何平台指纹相同）
std::string readWholeFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw PathError("无法读取文件: " + file.string());
    // 一个字节一个字节地读，直到文件末尾
    std::string bytes;
    char ch = 0;
    while (input.get(ch)) {
        bytes.push_back(ch);
    }
    if (input.bad()) throw PathError("读取文件时发生 I/O 错误: " + file.string());
    return bytes;
}

// 这是个普通文件吗？（用 error_code 版本：路径有问题也只返回 false，不抛异常）
bool isRegularFile(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error) && !error;
}

/// 读第一行并裁掉行尾空白（引用文件里常有 "\n" 或 "\r\n"）。
/// 为什么只读第一行？因为 HEAD 和 refs 文件都只有一个值，多读没用。
/// 为什么要裁空白？因为在 Windows 上写完会带 \r\n，不裁的话提交 id 会变成
/// "cdf4a35...\r"，拿去查对象库就找不到 —— 这是非常隐蔽的坑。
std::string readFirstLine(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    std::string content;
    std::getline(input, content);  // 读到第一个换行为止（换行本身不包含在结果里）
    while (!content.empty() &&
           (content.back() == '\r' || content.back() == '\n' || content.back() == ' '))
        content.pop_back();  // 从尾部一个个削掉空白字符
    return content;
}

/// 分支名只允许安全字符（防止 "a b"、"-x"、"../x" 把 refs 目录搞坏）。
/// 这是安全校验：分支名会被直接拼成文件路径 refs/heads/<名字>。
/// 如果允许 ".."，用户就能造出一个指向仓库外的路径，从而覆盖任意文件。
bool hasLegalBranchChars(const std::string& name) {
    for (const char ch : name) {
        const bool alnum =
            (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        if (!alnum && ch != '.' && ch != '_' && ch != '-' && ch != '/') return false;
    }
    return true;
}

/// 快照里某路径的哈希；不存在返回空串。
/// 为什么用空串表示"不存在"而不是 optional？因为在三方合并里，
/// "空串"和"某个文件被删除"是同一种语义，用同一个值表达反而让判断更简单。
std::string hashIn(const FileSnapshot& snapshot, const std::string& path) {
    const auto it = snapshot.find(path);
    if (it == snapshot.end()) {
        return std::string{};
    }
    return it->second;
}

/// 判断 text 是不是以 prefix 开头（逐个字符比较，替代难懂的 rfind(prefix, 0) == 0）。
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

/// 把一张快照里出现过的所有路径收进 paths 集合（合并时用来求三边路径的并集）。
void collectPaths(const FileSnapshot& snapshot, std::set<std::string>& paths) {
    for (const auto& item : snapshot) {
        paths.insert(item.first);
    }
}

/// 提交排序规则：时间戳大的排前面（从新到旧）。
bool newerFirst(const Commit& left, const Commit& right) {
    return left.timestamp > right.timestamp;
}

}  // namespace

// ============================================================================
// 构造函数：把三样东西装好（根目录、对象库、暂存区）
// ============================================================================
// 注意这里**没有碰磁盘**：只是把路径记下来。所以 new Repository() 不会失败、
// 也不会因为"目录不存在"而抛异常 —— 真正的检查在 requireInitialized 里做。
Repository::Repository(fs::path root)
    : root_(std::move(root)),
      // make_unique：在堆上造一个 ObjectStore，并把所有权交给 unique_ptr。
      // 对象库路径 = 仓库根 + /.minigit/objects
      objects_(std::make_unique<ObjectStore>(root_ / RepoLayout::kObjectsDir)),
      // 暂存区路径 = 仓库根 + /.minigit/index.json
      stage_(root_ / RepoLayout::kIndexFile) {
    // unique_ptr 表达"独占所有权"：Repository 析构自动释放对象库，也不会出现两个句柄指向同一资源。
}

// ============================================================================
// init —— 建仓库（对应 `minigit init`）
// ============================================================================
// 一共 6 件事，顺序有意义：
//   ① 已经初始化过？报错（重复 init 会覆盖用户数据，必须拒绝）
//   ② 建 3 个目录：objects（对象库）、refs/heads（分支指针）、logs（日志）
//   ③ 写 HEAD：内容是 "ref: refs/heads/main"，表示"我在 main 分支上"
//   ④ 写 config.json
//   ⑤ 写一个空索引，这样 status 一上来就能正常读
// 建完之后你的目录里会多出一个 .minigit/ —— 这就是"仓库本体"。
void Repository::init() {
    if (isInitialized())
        throw RepositoryError("仓库已经存在，不需要重复初始化: " + rootDir().string());

    std::error_code error;
    // 要建的 3 个子目录先放进数组，再用 for 循环一个个处理，避免写 3 遍一样的代码
    const char* sub_dirs[] = {"objects", "refs/heads", "logs"};  // logs 供日志系统使用
    for (const char* sub_dir : sub_dirs) {
        // create_directories 会连着父目录一起建（mkdir -p 的效果）
        fs::create_directories(rootDir() / sub_dir, error);
        if (error)
            throw PathError(std::string("创建目录失败: ") + sub_dir + "：" + error.message());
    }
    // HEAD 里存的是一个"引用"（ref），指向某个分支文件，而不是直接存提交 id。
    // 好处：提交时只要改 refs/heads/main 一个文件，HEAD 不用动；切换分支也只改 HEAD。
    writeHead(std::string("ref: refs/heads/") +
              RepoLayout::kDefaultBranch);  // 与 git 一致，HEAD 指向分支

    // 配置文件的 4 个字段：格式版本、默认分支、创建时间、默认作者
    nlohmann::json config{{"version", 1},
                          {"default_branch", RepoLayout::kDefaultBranch},
                          {"created_at", nowSeconds()},
                          {"author", "unknown"}};
    AtomicFile config_file(rootDir() / "config.json");  // 原子写，防写坏
    config_file.write(config.dump(4) + "\n");
    config_file.commit();

    stage_.clear();  // 顺手建一个空索引，status 读它不会报错
    stage_.save();
    Logger::info("Repository init called");
}

// ============================================================================
// isInitialized —— "这个目录是 minigit 仓库吗？"
// ============================================================================
// 判断标准：HEAD 文件存在 且 objects 目录存在。两个都要，只查一个不够可靠
// （比如有人误删了 objects，仓库其实已经废了，不能算"是仓库"）。
bool Repository::isInitialized() const {
    std::error_code error;
    const bool has_head = fs::exists(root_ / RepoLayout::kHeadFile, error) && !error;
    const bool has_objects = fs::is_directory(root_ / RepoLayout::kObjectsDir, error) && !error;
    return has_head && has_objects;
}

// ============================================================================
// requireInitialized —— 每个命令的第一句话都调它
// ============================================================================
// 作用：没 init 就直接抛错，并且错误消息里带上"你刚才想干什么"（action），
// 用户看到的是 "status 失败：当前目录还不是 minigit 仓库（先执行 minigit init）"，
// 比一句干巴巴的"未初始化"有用得多。
void Repository::requireInitialized(const char* action) const {
    if (!isInitialized())
        throw RepositoryError(std::string(action) +
                              " 失败：当前目录还不是 minigit 仓库（先执行 minigit init）");
}

// ============================================================================
// normalizePath —— 把用户输入的各种路径写法统一成一种
// ============================================================================
// 输入可能是：绝对路径、./a/b、a\b、a/b/../b
// 输出统一是：相对仓库根、"\" 换 "/"、没有 "./"、"没有多余的 ..
// 并且如果路径跑到仓库外面，直接抛错。
std::string Repository::normalizePath(const fs::path& input) const {
    fs::path relative;
    if (input.is_absolute()) {
        // 绝对路径：必须算出"它相对于仓库根是什么"
        std::error_code error;
        const fs::path absolute_input = fs::weakly_canonical(input, error);  // 消掉 . 和 ..
        if (error) throw PathError("无法解析路径: " + input.string());
        const fs::path absolute_root = fs::weakly_canonical(root_, error);
        if (error) throw PathError("无法解析仓库根目录: " + root_.string());
        relative = absolute_input.lexically_relative(absolute_root);  // 求相对路径
    } else
        // 相对路径：只做纯字符串层面的规范化（不碰磁盘，快且不会因文件不存在而失败）
        relative = input.lexically_normal();

    const std::string text = toRepoPath(relative);
    if (text.empty() || text == ".") throw PathError("路径为空");
    // 如果用户传了 ../../secret.txt，算出来的相对路径会以 ".." 开头 —— 拦住
    if (startsWith(text, "..")) throw PathError("路径越出了仓库根目录: " + input.string());
    return text;
}

// ============================================================================
// HEAD 的读写
// ============================================================================
std::string Repository::readHead() const {
    if (!isRegularFile(root_ / RepoLayout::kHeadFile))
        throw RepositoryError("无法读取 HEAD，仓库可能未初始化");
    return readFirstLine(root_ / RepoLayout::kHeadFile);  // 例如 "ref: refs/heads/main"
}

void Repository::writeHead(const std::string& content) {
    // 原子写：万一写一半崩溃，HEAD 变成半行内容，整个仓库就找不到分支了
    AtomicFile file(root_ / RepoLayout::kHeadFile);
    file.write(content + "\n");  // 末尾补换行，符合文本文件惯例（readFirstLine 会裁掉）
    file.commit();
}

// ============================================================================
// currentBranch —— 从 HEAD 的内容里"抠出"当前分支名
// ============================================================================
// HEAD 内容必须是 "ref: refs/heads/<分支名>" 这种格式。
// startsWith 负责判断"是否以这个前缀开头"；
// 是的话，把前缀长度之后的部分截出来，就是分支名。
// 如果格式不对（比如直接存了一个提交 id，那叫 detached HEAD），返回空串。
std::string Repository::currentBranch() const {
    const std::string head = readHead();
    const std::string prefix = "ref: refs/heads/";
    if (startsWith(head, prefix)) {
        return head.substr(prefix.size());  // 去掉前缀，剩下的就是分支名
    }
    return std::string{};  // 格式不对（例如 detached HEAD），返回空串
}

// ============================================================================
// ref（分支指针）的读写 —— 全项目最"神奇"也最简单的部分
// ============================================================================
fs::path Repository::branchRefPath(const std::string& branch) const {
    // 分支名直接变成一个文件路径：refs/heads/main
    return root_ / RepoLayout::kRefsHeadsDir / fs::path(branch);
}

// 读这个分支指向哪个提交。文件不存在 -> 返回空串（表示"这条分支还没有任何提交"）
std::string Repository::readRef(const std::string& branch) const {
    const fs::path path = branchRefPath(branch);
    if (!isRegularFile(path)) {
        return std::string{};  // 文件不存在：这条分支还没有任何提交
    }
    return readFirstLine(path);
}

// 把这个分支指向某个提交 —— "提交"这个动作的最后一步就是这个
void Repository::writeRef(const std::string& branch, const std::string& commit_id) {
    AtomicFile file(branchRefPath(branch));
    file.write(commit_id + "\n");
    file.commit();
}

// ============================================================================
// headCommitId / branchCommitId —— "现在的最新提交是哪个？"
// ============================================================================
// 两步走：先按 HEAD 找到当前分支，再按分支找到提交 id。
// 这条链就是 Git 的寻址方式：HEAD -> 分支文件 -> 提交 id -> 对象文件。
std::string Repository::headCommitId() const {
    const std::string branch = currentBranch();
    if (branch.empty()) {
        return std::string{};
    }
    return readRef(branch);
}

std::string Repository::branchCommitId(const std::string& branch) const {
    return readRef(branch);
}

// ============================================================================
// listBranches —— 列出所有分支（= 列 refs/heads/ 目录下的文件名）
// ============================================================================
// 注意：这里不需要读文件内容，文件名就是分支名。又一次印证"分支只是个文件"。
std::vector<std::string> Repository::listBranches() const {
    std::vector<std::string> branches;
    std::error_code error;
    const fs::path dir = root_ / RepoLayout::kRefsHeadsDir;
    if (!fs::is_directory(dir, error) || error) return branches;  // 目录不在 -> 没有分支

    for (const fs::directory_entry& entry : fs::directory_iterator(dir, error)) {
        if (error) break;
        if (entry.is_regular_file()) branches.push_back(entry.path().filename().string());
    }
    std::sort(branches.begin(), branches.end());  // 排序：输出稳定，方便测试和界面展示
    return branches;
}

// ============================================================================
// makeCommitObject —— 组装"提交对象"的 JSON 结构
// ============================================================================
// 这是写进 objects/ 的最终形态，4 个字段：
//   type    —— "commit"，表示这是个提交对象（对应 blob 是文件内容）
//   version —— 2，本项目的提交格式版本
//   commit  —— 6 个契约字段（复用 Commit 的 to_json）
//   parents —— 父提交数组。为什么是数组？因为合并提交有两个父亲。
//              就是这一个数组，让"提交历史"从一条线变成了一个图（DAG）。
//   files   —— 文件快照：{ "a.txt": "3fa1..." }，即"这一刻仓库长什么样"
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
    // loadOrThrow 的第二个参数是分类名，读不到时会说"提交对象在 objects/ 下找不到"
    return objects_->loadOrThrow(commit_id, "提交");
}

// ============================================================================
// parentsOf —— 这个提交的父亲是谁（返回数组，合并提交有 2 个）
// ============================================================================
// 兼容两种格式：
//   新格式：顶层有 parents 数组
//   老格式：commit.parent 单个字符串（早期版本只有一个父亲）
// 为什么要兼容？因为仓库里的老对象不能因为代码升级就读不出来了。
std::vector<std::string> Repository::parentsOf(const std::string& commit_id) const {
    std::vector<std::string> parents;
    if (commit_id.empty()) return parents;  // 没有提交 id（空仓库）-> 没有父亲
    const nlohmann::json object = loadCommitObject(commit_id);

    const auto parents_it = object.find("parents");
    if (parents_it != object.end() && parents_it->is_array()) {
        return parents_it->get<std::vector<std::string>>();  // 新格式：直接取数组
    }

    // 兼容最早的单父格式：commit 字段里带 parent
    if (object.contains("commit") && object["commit"].is_object()) {
        const std::string single = object["commit"].value("parent", std::string{});
        if (!single.empty()) {
            parents.push_back(single);
        }
    }
    return parents;
}

// ============================================================================
// snapshotOf / headSnapshot —— 拿到"某次提交时的文件清单"
// ============================================================================
// 返回的就是 {"a.txt":"3fa1...", ...} 这张表。
// headSnapshot 只是"拿 HEAD 指向的那次提交的快照"，所以一行就能复用。
FileSnapshot Repository::snapshotOf(const std::string& commit_id) const {
    FileSnapshot snapshot;
    if (commit_id.empty()) return snapshot;  // 空仓库 -> 空快照

    const nlohmann::json object = loadCommitObject(commit_id);
    const auto files = object.find("files");
    if (files == object.end() || !files->is_object()) return snapshot;  // 没有 files 字段 -> 空快照

    // items() 遍历 JSON 对象的每个键值对，key 是路径，value 是指纹
    for (const auto& item : files->items())
        snapshot[item.key()] = item.value().get<std::string>();
    return snapshot;
}

FileSnapshot Repository::headSnapshot() const {
    return snapshotOf(headCommitId());
}

// ============================================================================
// worktreeSnapshot —— 扫描磁盘，算出"现在工作区长什么样"
// ============================================================================
// 这是 status 和 commit 的数据来源。做法：遍历每个文件、算指纹、塞进表里。
// 注意：这是**真正的性能热点** —— 文件多的时候每次 status 都要重算所有文件的
// SHA-1。真 Git 会记录 mtime/size 来跳过没变的文件，我们这里为了简单没做。
FileSnapshot Repository::worktreeSnapshot() const {
    FileSnapshot snapshot;
    const IgnoreRules rules = IgnoreRules::load(root_);  // 先建过滤器（含内建规则）

    std::error_code error;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied,
                                        error);
    const fs::recursive_directory_iterator end;

    for (; it != end; it.increment(error)) {
        if (error) {
            error.clear();
            continue;  // 单个目录没权限就跳过，不要中断整个扫描
        }
        const bool is_directory = it->is_directory(error);
        const std::string key = toRepoPath(it->path().lexically_relative(root_));  // 转成相对路径

        if (rules.ignored(key, is_directory)) {
            if (is_directory) it.disable_recursion_pending();  // 跳过整棵被忽略的子树
            continue;
        }
        if (is_directory || !isRegularFile(it->path())) continue;  // 目录、符号链接都不进快照
        snapshot[key] = sha1Hex(readWholeFile(it->path()));        // 读内容算指纹
    }
    return snapshot;
}

// ============================================================================
// headCommit —— 把 HEAD 指向的那次提交读成一个 Commit 对象
// ============================================================================
// 空仓库返回 nullopt（"还没有任何提交"是正常状态，不是错误）。
std::optional<Commit> Repository::headCommit() const {
    const std::string id = headCommitId();
    if (id.empty()) return std::nullopt;

    const nlohmann::json object = loadCommitObject(id);
    const auto commit_it = object.find("commit");
    if (commit_it != object.end() && commit_it->is_object()) return commit_it->get<Commit>();
    return object.get<Commit>();  // 兼容早期"整个对象就是一个 Commit"的格式
}

// ============================================================================
// status —— ★ 三份快照对比（对应 `minigit status`）
// ============================================================================
// 三份快照：
//   head  —— 上次提交时的样子（HEAD 快照）
//   index —— 暂存区记的样子
//   work  —— 磁盘上现在的样子
//
// 判断规则（记住这句就够）：**对比得越靠后，说明改动越"新"**
//   文件和 index 不一样        -> Modified（改了但没重新 add）
//   文件和 index 一样，但和 HEAD 不一样 -> Staged（add 过了，等着提交）
//   文件和 HEAD 一样           -> Unmodified（不显示，和 git 一致）
//   只在 work 里有              -> Untracked（新文件）
//   index 有但 work 没有        -> Deleted（add 之后文件被删了）
//   head 有但 work 和 index 都没 -> Deleted（删了文件还没 add）
//
// 结果用 std::map 收集，好处是自动按路径排序，输出稳定。
std::vector<StageEntry> Repository::status() const {
    requireInitialized("status");

    Stage index(root_ / RepoLayout::kIndexFile);  // 临时读一份索引（不碰成员 stage_，因为这是 const 函数）
    index.load();

    const FileSnapshot head = headSnapshot();
    const FileSnapshot work = worktreeSnapshot();
    std::map<std::string, StageEntry> result;  // path -> 状态，map 自动排序

    // ---- 第一轮：遍历工作区，判断"未跟踪 / 已修改 / 已暂存" ----
    for (const auto& item : work) {
        const std::string& path = item.first;
        const std::string& hash = item.second;

        // 先看暂存区里有没有这个文件
        const std::optional<StageEntry> staged = index.find(path);
        if (staged.has_value()) {
            if (staged->hash != hash) {
                result[path] = StageEntry{path, hash, FileStatus::Modified};  // 改了但没重新 add
                continue;
            }
            // 工作区和暂存区一样：再和上次提交（HEAD）比
            const std::string committed_hash = hashIn(head, path);
            if (committed_hash.empty() || committed_hash != staged->hash) {
                result[path] = StageEntry{path, hash, FileStatus::Staged};  // 有待提交的改动
            }
            continue;
        }

        // 暂存区里没有：和 HEAD 比，判断是新文件还是已跟踪但被改了
        const std::string committed_hash = hashIn(head, path);
        if (committed_hash.empty()) {
            result[path] = StageEntry{path, hash, FileStatus::Untracked};  // HEAD 里没见过 -> 新文件
        } else if (committed_hash != hash) {
            result[path] = StageEntry{path, hash, FileStatus::Modified};  // 已跟踪但内容变了
        }
        // 与 HEAD 完全一致 => Unmodified，不展示（和 git 一样）
    }

    // ---- 第二轮：索引里有、磁盘上没了 => 删除 ----
    for (const StageEntry& entry : index.entries()) {
        if (work.find(entry.path) == work.end()) {
            result[entry.path] = StageEntry{entry.path, entry.hash, FileStatus::Deleted};
        }
    }

    // ---- 第三轮：HEAD 里有、磁盘和索引里都没有 => 删除（删了文件但没 add）----
    for (const auto& item : head) {
        if (work.find(item.first) == work.end() && !index.contains(item.first)) {
            result[item.first] = StageEntry{item.first, item.second, FileStatus::Deleted};
        }
    }

    // ---- 把 map 摊平成数组返回（map 遍历顺序就是路径升序，所以不用再排）----
    std::vector<StageEntry> entries;
    entries.reserve(result.size());  // 预留容量，避免 push_back 时反复扩容
    for (const auto& item : result) {
        entries.push_back(item.second);  // std::map 已按路径升序
    }
    return entries;
}

// ============================================================================
// add —— 加文件到暂存区（对应 `minigit add <文件>`）
// ============================================================================
// 两条路径：
//   · 传进来的是目录 -> 递归把里面每个文件都加上（这样 `add src` 也符合直觉）
//   · 传进来的是文件 -> 直接加
// 注意顺序：**先 storeFile 入库，再 stage_.add 记名单**。
// 先入库的好处：内容立刻"冻住"，之后你再改文件也不影响这次暂存。
void Repository::add(const fs::path& file) {
    requireInitialized("add");

    const std::string key = normalizePath(file);  // 越界路径在这里就被拦下
    const fs::path absolute = root_ / fs::path(key);
    if (!fs::exists(absolute)) throw PathError("文件不存在: " + file.string());

    // 支持 `add src`：等价于递归添加这个目录
    if (fs::is_directory(absolute)) {
        const IgnoreRules rules = IgnoreRules::load(root_);
        stage_.load();  // 先把磁盘上的索引读进内存，否则后面的修改会覆盖掉已有内容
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
                if (is_directory) it.disable_recursion_pending();  // 被忽略的目录整棵跳过
                continue;
            }
            if (is_directory || !isRegularFile(it->path())) continue;
            objects_->storeFile(it->path());  // ① 内容入库（顺带得到指纹）
            stage_.add(root_, it->path());    // ② 记进暂存区
        }
        stage_.save();  // ③ 一次性写盘（不要在循环里写，否则几百次 IO）
        return;
    }

    // 先入库：add 的瞬间就存好内容，之后文件再改也不影响这次提交
    objects_->storeFile(absolute);
    stage_.load();
    stage_.add(root_, absolute);
    stage_.save();
}

// ============================================================================
// addAll —— 加全部（对应 `minigit add -a`）
// ============================================================================
// 这里分两步，看着有点绕，其实是为了省事：
//   ① Stage::addAll 负责"扫目录 + 判断忽略 + 记名单"（它不做 IO 密集的入库）
//   ② 再遍历一遍索引，把每个文件的内容真正存进对象库
// 为什么不合成一遍？因为 Stage 是"纯数据层"，不该知道对象库的存在 ——
// 让 Repository 在它外面补上这一层，职责就分清了。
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

// ============================================================================
// commit —— ★ 提交（对应 `minigit commit -m "说明"`）
// ============================================================================
// 12 步流程，是整个项目最值得背下来的一段：
//   ① 校验：仓库初始化了？说明非空？在有分支上？
//   ② 读暂存区；为空就不许提交（提交空气没意义）
//   ③ 以 HEAD 快照为基础，叠加暂存区的改动 -> 得到"提交后的完整文件清单"
//   ④ 填 6 个字段，算 id（SHA-1），validate 校验
//   ⑤ 先写对象，再改分支指针（顺序不能反，理由见文件头"模型 4"）
//   ⑥ 清空暂存区
void Repository::commit(const std::string& message, const std::string& author) {
    requireInitialized("commit");
    if (message.empty()) throw UsageError("提交说明不能为空，用 -m \"说明\" 指定");

    const std::string branch = currentBranch();
    if (branch.empty()) throw RepositoryError("当前不处于任何分支（detached HEAD），无法提交");

    stage_.load();
    if (stage_.entries().empty()) throw RepositoryError("暂存区是空的，先 add 再 commit");

    // 在父提交快照的基础上叠加本次改动，得到"提交后仓库的样子"
    // 为什么要以 HEAD 快照为底？因为提交记录的是**完整清单**，不是"差异"。
    // 只 add 了一个文件，其余文件的状态也应该被继承下来。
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

    // 填充 6 个契约字段
    Commit commit;
    commit.parent = headCommitId();  // 父亲 = 提交前的 HEAD（根提交时是空串）
    commit.branch = branch;
    commit.message = message;
    if (author.empty()) {
        commit.author = "unknown";
    } else {
        commit.author = author;
    }
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);  // 内容指纹 -> 就是这次提交的身份证
    commit.validate();                 // 字段合法性检查（id 40 位、时间戳为正……）

    std::vector<std::string> parents;
    if (!commit.parent.empty()) parents.push_back(commit.parent);  // 根提交没有父亲，数组为空

    // 先写对象再动引用：即使更新分支失败，也只会多一个没人引用的对象（可回收），不会出现"分支指向不存在的提交"。
    objects_->storeAt(commit.id, makeCommitObject(commit, parents, files));
    writeRef(branch, commit.id);  // 这一行执行完，"提交"才算真正生效（分支指针挪了一格）

    // 提交完清空暂存区：名单里的内容已经打包进这次提交了，留着会重复提交
    stage_.clear();
    stage_.save();
    Logger::debug("新提交 " + commit.id + " 落在分支 " + branch + "，快照含 " +
                  std::to_string(files.size()) + " 个文件");
}

// ============================================================================
// validateBranchName —— 分支名的合法性检查（一长串 if，每条对应一种破坏方式）
// ============================================================================
// 为什么这么严格？因为分支名会变成文件名。像 "a/b" 是允许的（会变成子目录），
// 但 "../x" 会跑到 refs 目录外面去，"//" 会产生空路径段，"a b" 在命令行里根本传不进来。
// 这些校验就是"路径安全"的第一道门。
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

// ============================================================================
// createBranch —— 建分支（对应 `minigit branch <名字>`）
// ============================================================================
// 注意：这一步**只创建一个文件**，里面写着当前提交 id。不复制任何文件内容！
// 这也是 Git 建分支几乎瞬间完成的原因 —— 它只是多了个 41 字节的文本文件。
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

// ============================================================================
// materializeSnapshot —— 把工作区"变成"某个快照的样子（checkout 和 merge 的执行者）
// ============================================================================
// 参数是"新快照 next"和"旧快照 previous"，两步搞定：
//   ① 把 next 里的每个文件都从对象库还原到磁盘（覆盖写，走原子写）
//   ② 把 previous 有、next 没有的文件删掉
//
// 为什么用 previous 而不是"扫一遍磁盘"？因为只删"我们知道的旧文件"更安全：
// 用户手写的、还没被跟踪的文件不会被误删。
void Repository::materializeSnapshot(const FileSnapshot& next, const FileSnapshot& previous) {
    for (const auto& item : next)  // 1) 把目标快照的每个文件按 blob 还原到磁盘
        objects_->restoreBlob(item.second, root_ / fs::path(item.first));

    for (const auto& item : previous)  // 2) 删掉"上个提交有、目标提交没有"的文件（未跟踪文件不动）
    {
        if (next.find(item.first) != next.end()) continue;  // 目标里还有 -> 不删
        std::error_code error;
        fs::remove(root_ / fs::path(item.first), error);  // 删除失败也不报错（可能已被用户手动删了）
    }
}

// ============================================================================
// checkout —— 切换分支（对应 `minigit checkout <名字>`）
// ============================================================================
// 三步，缺一不可：
//   ① 检查目标分支存在、不是当前分支
//   ② **脏工作区保护**：有未提交改动就拒绝切换（否则改动会被覆盖，用户数据就没了）
//   ③ 把工作区变成目标分支的样子，然后把 HEAD 指向它
// 第 ② 步是最重要的安全措施，没有它，checkout 就是"静默删掉用户代码"。
void Repository::checkout(const std::string& name) {
    requireInitialized("checkout");
    validateBranchName(name);

    std::error_code error;
    if (!fs::exists(branchRefPath(name), error) || error)
        throw RepositoryError("分支不存在: " + name);
    if (name == currentBranch()) {
        Logger::info("已经在分支 " + name + " 上了");  // 幂等：切换到自己就什么都不做
        return;
    }

    // 脏工作区保护：有未提交改动直接切换，改动会被覆盖，必须拦住
    for (const StageEntry& entry : status())
        if (entry.status != FileStatus::Untracked)  // 未跟踪文件不会被打扰，允许存在
            throw RepositoryError("工作区还有未提交的改动（" + entry.path +
                                  "），请先 commit 或撤销后再切换分支");

    const FileSnapshot current = headSnapshot();     // 现在长什么样
    const std::string target_id = readRef(name);     // 目标分支指向哪个提交
    // 目标分支可能还没有提交（空串），此时目标快照就是"空" —— 会把工作区清空
    FileSnapshot target;
    if (!target_id.empty()) {
        target = snapshotOf(target_id);
    }
    materializeSnapshot(target, current);
    writeHead(std::string("ref: refs/heads/") + name);  // 移动 HEAD：这一行让"切换"真正生效

    stage_.clear();  // 切换后"索引 = 新分支的最新提交"，不需要额外暂存内容
    stage_.save();
    Logger::debug("已切换到分支 " + name);
}

// ============================================================================
// merge —— ★★ 合并（对应 `minigit merge <分支名>`），全项目最难的函数
// ============================================================================
// 一句话：把别人的分支合进来，能自动合就自动合，合不了就报冲突让人来处理。
//
// 4 种情况，按难度递增：
//   情况 1：当前分支还没有提交        -> 直接把指针挪过去（快进）
//   情况 2：对方是当前分支的祖先      -> 已经包含，什么都不用做
//   情况 3：当前分支是对方的祖先      -> 快进（指针往前挪）
//   情况 4：两边分叉了                -> 找共同祖先，做三方合并；冲突则拒绝
//
// 【三方合并是核心，看这张表就懂了】三个版本：base(共同祖先) / ours(我) / theirs(他)
//   ours == theirs                -> 两边改得一样（或都删）   取这个值
//   ours == base（只有他改了）     -> 用他的
//   theirs == base（只有我改了）   -> 用我的
//   两个都 != base 且互不相等      -> 真冲突，没法自动决定，报错
// 这套规则的精妙之处：它只比较"指纹"，完全不需要知道文件内容是什么，
// 也不需要用文本 diff 去逐行合并 —— 三方合并的第一层就能解决 90% 的情况。
void Repository::merge(const std::string& name) {
    requireInitialized("merge");
    validateBranchName(name);

    std::error_code error;
    if (!fs::exists(branchRefPath(name), error) || error)
        throw RepositoryError("分支不存在: " + name);

    const std::string branch = currentBranch();
    if (branch.empty()) throw RepositoryError("当前不处于任何分支，无法合并");

    const std::string theirs_id = readRef(name);  // 对方分支指向的提交
    if (theirs_id.empty())
        throw RepositoryError("分支 " + name + " 还没有任何提交，没有可合并的内容");

    const std::string ours_id = headCommitId();  // 我这边指向的提交
    if (ours_id == theirs_id) {
        Logger::info("两个分支指向同一个提交，无需合并");  // 已经一样了，幂等返回
        return;
    }

    const FileSnapshot ours = snapshotOf(ours_id);

    // 情况 1：当前分支还没有提交 => 直接把分支指针挪过去（"快进"）
    if (ours_id.empty()) {
        materializeSnapshot(snapshotOf(theirs_id), ours);  // 工作区变成对方的样子
        writeRef(branch, theirs_id);                        // 分支指针往前挪
        stage_.clear();
        stage_.save();
        Logger::info("空分支合并 " + name + "：已直接快进到 " + theirs_id.substr(0, 7));
        return;
    }

    const FileSnapshot theirs = snapshotOf(theirs_id);

    // 找共同祖先的第一步：把"我这边"的所有祖先提交收进 our_ancestors。
    // 用 vector 当"栈"（只看末尾、从末尾取），从 ours_id 出发一路往父提交爬。
    std::set<std::string> our_ancestors;
    std::vector<std::string> stack;
    stack.push_back(ours_id);
    while (!stack.empty()) {
        const std::string id = stack.back();  // 取栈顶
        stack.pop_back();                     // 弹出
        if (our_ancestors.count(id) != 0) {
            continue;  // 已经收过 -> 跳过（防止重复和死循环）
        }
        our_ancestors.insert(id);
        const std::vector<std::string> parents = parentsOf(id);
        for (const std::string& parent : parents) {
            stack.push_back(parent);  // 父亲压栈，继续往上爬
        }
    }

    // 找共同祖先的第二步：从对方 theirs_id 出发做 BFS（一层一层往外扩）。
    // 遇到的第一个"在我的历史里出现过"的提交，就是最近的共同祖先。
    std::string base_id;
    std::vector<std::string> queue;
    queue.push_back(theirs_id);
    std::set<std::string> visited;
    std::size_t cursor = 0;  // 队头下标：queue[cursor] 是下一个要处理的提交
    while (cursor < queue.size()) {
        const std::string id = queue[cursor];
        ++cursor;
        if (visited.count(id) != 0) {
            continue;  // 见过就跳过（防重复、防环）
        }
        visited.insert(id);
        if (our_ancestors.count(id) != 0) {  // 这个提交出现在"我的历史"里 -> 找到祖先
            base_id = id;
            break;
        }
        const std::vector<std::string> parents = parentsOf(id);
        for (const std::string& parent : parents) {
            queue.push_back(parent);  // 父亲们放进队尾，继续 BFS
        }
    }

    // 情况 2：目标分支是当前分支的祖先 => 已经包含，直接返回
    if (base_id == theirs_id) {
        Logger::info("分支 " + name + " 的内容已经全部包含在当前分支里，无需合并");
        return;
    }
    // 情况 3：当前分支是目标分支的祖先 => 快进
    if (base_id == ours_id) {
        materializeSnapshot(theirs, ours);  // 工作区变成目标的样子
        writeRef(branch, theirs_id);        // 分支指针往前挪
        stage_.clear();
        stage_.save();
        Logger::info("快进合并 " + name + " -> " + theirs_id.substr(0, 7));
        return;
    }

    // 情况 4：真·三方合并，逐路径比 (base, ours, theirs)
    FileSnapshot base;
    if (!base_id.empty()) {
        base = snapshotOf(base_id);  // 没有共同祖先时，base 就是空快照
    }

    FileSnapshot merged;                 // 合并后的结果快照
    std::vector<std::string> conflicts;  // 冲突文件列表
    std::set<std::string> paths;         // 三边出现过的所有路径（并集，自动去重）
    collectPaths(base, paths);
    collectPaths(ours, paths);
    collectPaths(theirs, paths);

    for (const std::string& path : paths) {
        const std::string ours_hash = hashIn(ours, path);    // 空串 = 我这边没有这个文件
        const std::string theirs_hash = hashIn(theirs, path);
        const std::string base_hash = hashIn(base, path);

        std::string winner;
        if (ours_hash == theirs_hash) {
            winner = ours_hash;  // 两边一致（含两边都删）
        } else if (ours_hash == base_hash) {
            winner = theirs_hash;  // 只有对方改 => 用对方
        } else if (theirs_hash == base_hash) {
            winner = ours_hash;  // 只有自己改 => 留自己
        } else {
            conflicts.push_back(path);  // 两边都改且不一样
            continue;
        }
        if (!winner.empty()) {
            merged[path] = winner;  // 空串表示"这个文件最终不存在"，不放进快照
        }
    }

    if (!conflicts.empty()) {
        // 冲突处理策略：**拒绝合并，一个文件都不动**。
        // 为什么不做"自动生成冲突标记"？因为那会把工作区留在半合并状态，
        // 用户很难理解现在的状态。直接拒绝 + 列出冲突文件，对课程项目更清晰。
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

    materializeSnapshot(merged, ours);  // 把工作区改成合并结果

    // 造一个"合并提交"：它的特别之处是有两个父亲
    Commit commit;
    commit.parent = ours_id;
    commit.branch = branch;
    commit.message = "Merge branch '" + name + "'";
    commit.author = "minigit";
    commit.timestamp = nowSeconds();
    commit.id = makeCommitId(commit);
    commit.validate();

    // 合并提交有两条父节点：这才是 log --graph 能画出分支的原因
    std::vector<std::string> parents;
    parents.push_back(ours_id);
    parents.push_back(theirs_id);
    objects_->storeAt(commit.id, makeCommitObject(commit, parents, merged));
    writeRef(branch, commit.id);
    stage_.clear();
    stage_.save();
    Logger::debug("合并完成，产生提交 " + commit.id);
}

// ============================================================================
// log —— 遍历提交历史（对应 `minigit log`）
// ============================================================================
// 用 BFS 从 HEAD 往回走：先把 HEAD 入队，取出一个就把它的父提交入队。
// 为什么用 BFS 而不是沿着 parent 一路走到底？因为合并提交有两个父亲，
// 一条链走不下整个图；BFS 能同时展开两条路径。
// visited 集合保证同一个提交只输出一次（否则合并历史里会重复打印）。
std::vector<Commit> Repository::log(std::size_t limit) const {
    requireInitialized("log");

    std::vector<Commit> commits;
    const std::string head = headCommitId();
    if (head.empty()) return commits;  // 还没有提交 -> 空列表（不是错误）

    // BFS：离 HEAD 越近越先收集，合并历史里同一个提交不会被重复打印
    std::vector<std::string> queue;
    queue.push_back(head);
    std::set<std::string> visited;
    std::size_t cursor = 0;
    while (cursor < queue.size()) {
        const std::string id = queue[cursor];
        ++cursor;
        if (visited.count(id) != 0) {
            continue;  // 已经输出过 -> 跳过
        }
        visited.insert(id);

        const nlohmann::json object = loadCommitObject(id);
        const auto commit_it = object.find("commit");
        // 新格式从 object["commit"] 取；老格式整个对象就是一个 Commit
        if (commit_it != object.end() && commit_it->is_object()) {
            commits.push_back(commit_it->get<Commit>());
        } else {
            commits.push_back(object.get<Commit>());
        }
        const std::vector<std::string> parents = parentsOf(id);
        for (const std::string& parent : parents) {
            queue.push_back(parent);  // 把父亲们放进队尾，继续展开
        }
    }

    // 从新到旧：时间戳大的在前；同一秒的提交保持遍历顺序
    // 用 stable_sort 而不是 sort：同一秒的提交（测试里很常见）顺序才不会乱跳
    std::stable_sort(commits.begin(), commits.end(), newerFirst);
    if (limit > 0 && commits.size() > limit) commits.resize(limit);  // 只取前 N 条
    return commits;
}

// ============================================================================
// writeObject / readObject —— 给上层（CLI、测试）直接操作对象库的窗口
// ============================================================================
// 为什么暴露这个？因为 B 端做日志/调试功能时，可能需要直接读某个对象看看。
// 而且测试里验证"内容确实入库了"也靠它。
std::string Repository::writeObject(const fs::path& file) {
    requireInitialized("writeObject");
    return objects_->storeFile(file);  // 存文件内容，返回指纹
}

std::optional<nlohmann::json> Repository::readObject(const std::string& hash) const {
    return objects_->load(hash);  // 非法哈希由 ObjectStore 抛 ObjectNotFoundError
}

}  // namespace minigit
