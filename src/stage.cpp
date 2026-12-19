
// 功能描述：实现索引 index.json 的读写、原子保存、状态枚举映射与 add/addAll 
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 暂存区 Stage 的全部实现
// ============================================================================
//   暂存区 = 一个 JSON 文件（.minigit/index.json），长这样：
//     {
//       "version": 1,
//       "entries": [
//         { "path": "a.txt",      "hash": "3fa1c9...", "status": "staged" },
//         { "path": "src/b.cpp",  "hash": "e705b2...", "status": "staged" }
//       ]
//     }
//   "path" 是相对路径，"hash" 是内容指纹（内容本体存在 objects/ 里）。
//
//   本文件的函数分 4 组，建议按这个顺序读：
//     【工具】第 53 行 readWholeFile / 第 94 行 relativeKey / 第 129 行 sortByPath
//     【映射】第 140 行 toString / 第 161 行 statusFromString（枚举 <-> 字符串）
//     【增删查】第 193 行 add / 第 251 行 addAll / 第 300 行 remove / 第 322 行 contains / 第 334 行 find
//     【存取】第 355 行 load / 第 389 行 save / 第 403 行 toJson / 第 423 行 fromJson
//
// ============================================================================
// 【先理解 add 到底做了什么】（新手最容易误解的地方）
// ============================================================================
//   add 一个文件时，程序做了 3 件事：
//     ① 把文件内容存进 objects/（用内容指纹当文件名）—— 这一步让内容"冻住"
//     ② 在 index.json 里记一行：路径 + 那个指纹
//     ③ 排序、写盘
//   关键点：index 里存的是**指纹**，不是内容。所以 add 之后你继续改文件，
//   index 里记的还是 add 那一刻的旧内容 —— 这正是"暂存"的意义：
//   你可以继续改别的，等 commit 时提交的是你 add 的那个版本。
// ============================================================================
#include "Repository.hpp"

#include <algorithm>    // std::sort
#include <fstream>      // std::ifstream
#include <system_error> // std::error_code
#include <utility>      // std::move

#include "AtomicFile.hpp"    // 原子写盘
#include "Exceptions.hpp"    // PathError / ParseError
#include "IgnoreRules.hpp"   // addAll 要用忽略规则
#include "Logger.hpp"        // 调试日志

namespace minigit {
namespace {

/// 整个读进内存（二进制模式，避免 Windows 把 \n 换成 \r\n）。
/// 为什么要二进制模式？因为在文本模式下，Windows 的 CRLF 处理会改变文件内容，
/// 导致"同一份文件在两台机器上算出的指纹不同" —— 那去重就废了。
std::string readWholeFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        throw PathError("无法读取文件: " + file.string());
    }
    // 一个字节一个字节地读，直到读不出来（到文件末尾）为止。
    // get(ch) 成功读到字符时返回 true，读到末尾或出错时返回 false。
    std::string bytes;
    char ch = 0;
    while (input.get(ch)) {
        bytes.push_back(ch);
    }
    if (input.bad()) {
        throw PathError("读取文件时发生 I/O 错误: " + file.string());
    }
    return bytes;
}

/// 判断 text 是不是以 prefix（前缀） 开头。
/// 比 text.rfind(prefix, 0) == 0 这种写法好懂：逐个字符比一遍就行。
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

/// 仓库内任意路径 -> "相对仓库根的 '/' 路径"，这是索引里 path 字段的唯一格式。
///
/// 用户可能敲：
///     minigit add a.txt
///     minigit add ./a.txt
///     minigit add src\a.cpp      （Windows 反斜杠）
///     minigit add C:\lab\a.txt   （绝对路径）
/// 这 4 个其实是同一个文件。如果原样存进 index，就会出现 4 条记录，
/// 提交时还会算 4 个"不同文件"。所以必须统一成 "a.txt" 这一种写法。
std::string relativeKey(const fs::path& repo_root, const fs::path& target) {
    std::error_code error;
    // ① 如果是相对路径，先拼成绝对路径
    fs::path absolute_target = target.is_absolute() ? target : (repo_root / target);//标准库
    // ② weakly_canonical：把 "."、"".."、多余的分隔符、符号链接都解析掉，得到"干净"的绝对路径
    absolute_target = fs::weakly_canonical(absolute_target, error);//标准库
    if (error) {
        throw PathError("无法解析路径 " + target.string() + "：" + error.message());
    }

    const fs::path absolute_root = fs::weakly_canonical(repo_root, error);
    if (error) {
        throw PathError("无法解析仓库根目录 " + repo_root.string() + "：" + error.message());
    }

    // ③ lexically_relative：算出"从根到目标"的相对路径（纯字符串运算，不去碰磁盘）
    //    generic_string()：把分隔符统一成 '/'，于是 Windows 上也存成 "src/main.cpp"，
    //    这样 index.json 拿到 Linux 上也能看懂。
    std::string text = absolute_target.lexically_relative(absolute_root).generic_string();//第一步算出相对路径，第二部路径化成字符串并统一用/分隔，path成员函数
    // ④ 去掉可能出现的 "./" 前缀，当前文件夹的习惯
    while (text.size() >= 2 && text[0] == '.' && text[1] == '/') {//只是为了保险，前面weakly canonical已经去掉一次
        text.erase(0, 2);
    }
    return text;
}

// 比较两个条目谁排在前面：直接比 path 字符串的字典序。
bool compareByPath(const StageEntry& left, const StageEntry& right) {
    return left.path < right.path;//数字排在字母前面，大写排在小谢前面，
}

// 按路径升序排序。为什么要排序？为了让 index.json 的内容"稳定"：
// 不排序的话，同样一组文件，遍历顺序可能变，文件内容就跟着变，
// 于是"内容没变但 index.json 变了"，既难 diff 也难测试。
// std::sort 的第三个参数是"比较规则函数"，排序时它会被反复调用来决定先后。
void sortByPath(std::vector<StageEntry>& entries) {
    std::sort(entries.begin(), entries.end(), compareByPath);//防止存json时内容顺序变化
}

}  // namespace

// ============================================================================
// toString —— 枚举 -> 字符串（写进 index.json 时用）
// ============================================================================
// switch 里 5 个 case 一个都不能漏，漏了编译器会警告（因为没写 default）。
// 这里利用了这个特性：将来有人给 FileStatus 加了新值，编译器会提醒他来这里补一行。
std::string toString(FileStatus status) {
    switch (status) {
    case FileStatus::Untracked:
        return "untracked";
    case FileStatus::Staged:
        return "staged";
    case FileStatus::Unmodified:
        return "unmodified";
    case FileStatus::Modified:
        return "modified";
    case FileStatus::Deleted:
        return "deleted";
    }//不写default，如果再加别的状态这里不补的话会报错
    return "untracked";  // 理论上到不了这里，但函数必须有返回值，兜个底，过编译器
}

// ============================================================================
// statusFromString —— 字符串 -> 枚举（从 index.json 读回来时用）
// ============================================================================
// 非法值**必须报错**而不是悄悄当成 untracked：
// 悄悄兜底会让"数据损坏"变成"看起来正常但状态乱了"，最难排查。
FileStatus statusFromString(const std::string& text) {
    if (text == "untracked") return FileStatus::Untracked;
    if (text == "staged") return FileStatus::Staged;
    if (text == "unmodified") return FileStatus::Unmodified;
    if (text == "modified") return FileStatus::Modified;
    if (text == "deleted") return FileStatus::Deleted;
    throw ParseError("非法的文件状态: " + text);
}

// ============================================================================
// StageEntry 的比较运算
// ============================================================================
// 3 个字段全相等才算同一条记录。注意 hash 也参与比较：
// 路径相同但内容变了，那就是"两条不同的记录"。
bool StageEntry::operator==(const StageEntry& other) const {
    return path == other.path && hash == other.hash && status == other.status;
}

bool StageEntry::operator!=(const StageEntry& other) const {
    return !(*this == other);
}//运算符重载

// ============================================================================
// 构造函数：只记 index.json 的路径，不读盘（读盘由 load() 显式触发）
// ============================================================================
// 为什么构造不自动 load？因为"构造"应该是廉价、不会失败的操作。
// 让调用方明确写 stage.load()，代码读起来就知道"这里要碰磁盘了"。
Stage::Stage(fs::path index_file) : index_file_(std::move(index_file)) {}

// ============================================================================
// add —— 把单个文件加入暂存区（重要）
// ============================================================================
void Stage::add(const fs::path& repo_root, const fs::path& file) {
    std::error_code error;

    // 第 1 步：路径校验。用户可能写 ./src/a.cpp、src\a.cpp、甚至绝对路径
    fs::path absolute;
    if (file.is_absolute()) {
        absolute = file;
    } else {
        absolute = repo_root / file;
    }
    if (!fs::exists(absolute, error) || error) {
        throw PathError("文件不存在: " + file.string());
    }
    if (!fs::is_regular_file(absolute, error) || error) {
        throw PathError("只能暂存普通文件（整个目录请用 add -a）: " + file.string());
    }

    // 转成统一的 "相对仓库根、'/' 分隔" 的写法
    const std::string key = relativeKey(repo_root, file);
    // 安全检查 1：路径跑到仓库外面去了（比如 add ../../secret.txt）—— 拒绝
    //   开头的 ".." 意味着往上走了至少一级
    if (key.empty() || startsWith(key, "..")) {//宁可错拦极少数怪名字，也不能放过越界路径，而且不影响正常使用，前面lexically函数处理后，有俩点就是超目录
        throw PathError("路径越出了仓库根目录: " + file.string());
    }
    // 安全检查 2：不许把 .minigit/ 内部文件加进来（否则仓库会"自我包含"，越滚越大）
    // 注意要连斜杠一起比较：".minigitignore" 是合法的项目配置文件，不能被当成 ".minigit/" 内部文件。
    const std::string internal_prefix = std::string(RepoLayout::kRootDir) + "/";
    if (startsWith(key, internal_prefix)) {
        throw PathError("不能把 " + std::string(RepoLayout::kRootDir) + "/ 里的内部文件加入暂存区");
    }

    // 第 2 步：算内容指纹（针对内容而非文件名，改名不产生新对象）
    // 注意这里只算指纹、记进 index，还没写对象库（写对象库是 Repository::add 的事）
    const std::string hash = sha1Hex(readWholeFile(absolute));

    // 第 3 步：更新或插入（同路径只保留一条）
    // 用 for 循环一条条找：找到就覆盖，找不到就追加。
    bool found = false;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].path == key) {
            entries_[i] = StageEntry{key, hash, FileStatus::Staged};  // 已经有 ，覆盖
            found = true;
            break;
        }
    }
    if (!found) {
        entries_.push_back(StageEntry{key, hash, FileStatus::Staged});  // 没有 ，追加到末尾
    }

    sortByPath(entries_);  // 第 4 步：永远按路径升序，保证 index.json 稳定可比
    Logger::debug("已暂存 " + key + " (" + hash.substr(0, 7) + ")");
}

// ============================================================================
// addAll —— 递归扫整个工作区，把所有"没被忽略"的文件都加进来（= git add -a），批量处理
// ============================================================================
// 需要注意的两点：
//   ① 遇到被忽略的目录时用 disable_recursion_pending() 直接跳过整棵子树，
//      否则 build/ 里几万个中间文件会被一个个遍历，慢到不能用。
//   ② 遇到没权限的目录用 continue 跳过，不让一个坏文件毁掉整次操作。
void Stage::addAll(const fs::path& repo_root) {
    // 先按 .gitignore + 内建规则建好"过滤器"
    const IgnoreRules rules = IgnoreRules::load(repo_root);

    std::error_code error;
    // recursive_directory_iterator：递归遍历目录的迭代器，类似"自动往下钻的文件浏览器"
    // skip_permission_denied：没权限的目录直接跳过，不抛异常打断遍历
    fs::recursive_directory_iterator it(repo_root, fs::directory_options::skip_permission_denied,  //directory_options 一个枚举类型，列出扫描目录时可选的开关
                                        error);
    const fs::recursive_directory_iterator end;  // 结束哨兵：it == end 表示遍历完了

    std::size_t added = 0;  // 计数，最后打日志用  
    for (; it != end; it.increment(error)) {  // increment(error) 标准库自带函数，是"手动前进"，能拿到错误码
        if (error) {
            error.clear();//防止错误信息干扰下一次
            continue;  // 某个目录没权限就跳过，不要因为一个文件把整次 add 弄崩
        }

        const fs::directory_entry& entry = *it;
        const bool is_directory = entry.is_directory(error);
        const std::string key = relativeKey(repo_root, entry.path());

        if (rules.ignored(key, is_directory)) {
            if (is_directory) {
                it.disable_recursion_pending();  // build/ 里几万个中间文件不必再遍历
            }
            continue;
        }
        if (is_directory) {
            continue;  // 目录本身不存（Git 也不存空目录）
        }
        if (!entry.is_regular_file(error) || error) {
            continue;  // 符号链接、设备文件等一律不管
        }

        add(repo_root, entry.path());  // 复用单个 add 的校验与逻辑，不重复写一遍
        ++added;
    }

    sortByPath(entries_);
    Logger::debug("addAll 完成，本次处理 " + std::to_string(added) + " 个文件，索引共 " +
                  std::to_string(entries_.size()) + " 条");
}

// ============================================================================
// remove —— 从暂存区删掉一条记录
// ============================================================================
// 做法：把"不等于 key"的记录挑出来放进新数组，再用它整个替换旧数组。
// 效果和删除所有路径为 key 的条目一样，但不用记 erase-remove 那套繁琐写法。
void Stage::remove(const fs::path& file) {
    const std::string key = file.generic_string();  // generic_string：统一用 '/' 分隔
    std::vector<StageEntry> kept;
    for (const StageEntry& entry : entries_) {
        if (entry.path != key) {
            kept.push_back(entry);
        }
    }
    entries_ = kept;
}

// ============================================================================
// clear —— 清空暂存区（commit 成功后调用，表示"名单里的内容已经打包提交了"）
// ============================================================================
void Stage::clear() {
    entries_.clear();
}

// ============================================================================
// contains —— 这个路径在暂存区里吗？
// ============================================================================
// 一条条看过去，只要有一条路径对得上就返回 true。
bool Stage::contains(const std::string& path) const {
    for (const StageEntry& entry : entries_) {
        if (entry.path == path) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// find —— 取出某条记录（找不到返回空 optional）
// ============================================================================
std::optional<StageEntry> Stage::find(const std::string& path) const {
    for (const StageEntry& entry : entries_) {
        if (entry.path == path) {
            return entry;  // 找到：拷贝一份返回
        }
    }
    return std::nullopt;  // 没找到：返回"空"，而不是抛异常
}

// ============================================================================
// entries —— 把内部数组只读地暴露出去（给 status 之类的地方遍历用）
// ============================================================================
// 返回 const 引用：调用方拿到的是"只读视图"，改不了本对象内部的数据。
// 返回引用而不是拷贝，是因为数组可能很大，拷贝一份没必要。
const std::vector<StageEntry>& Stage::entries() const noexcept {
    return entries_;
}

// ============================================================================
// load —— 从磁盘读 index.json 到内存
// ============================================================================
void Stage::load() {
    entries_.clear();  // 先清空，避免重复调用时数据翻倍，entries_.clear() 清掉的只是内存中的副本，硬盘上的 index.json 文件没有被改动

    std::error_code error;
    if (!fs::exists(index_file_, error) || error) {
        // 文件不存在是**正常情况**：刚 init 完的仓库、还没 add 过任何东西。
        // 所以这里直接 return，不抛异常。
        Logger::debug("索引文件不存在，按空索引处理: " + index_file_.string());
        return;
    }

    std::ifstream input(index_file_, std::ios::binary);
    if (!input) {
        throw PathError("无法打开索引文件: " + index_file_.string());
    }

    nlohmann::json parsed;//创建一个新的json容器
    try {
        // parse 的 4 个参数：输入流、解析后调用的回调(nullptr=不需要)、
        // allow_exceptions(true=出错抛异常)、ignore_comments(true=允许 JSON 里写注释)
        parsed = nlohmann::json::parse(input, nullptr, true, true);//把 index.json 文件里的内容读出来，填进这张表格
    } catch (const nlohmann::json::exception& error_in_parse) {
        // 这里最常见的原因是"有人用记事本手改 index.json 改坏了"
        throw ParseError(std::string("索引文件不是合法 JSON: ") + error_in_parse.what());
    }

    // 借用 fromJson 统一解析，然后把自己换成它解析出来的内容。
    entries_ = fromJson(parsed, index_file_).entries_;
}

// ============================================================================
// save —— 把内存里的暂存区写回磁盘（原子写）
// ============================================================================
void Stage::save() const {
    // 先确保索引文件所在目录存在（比如刚 init 的仓库、或调用方只给了路径还没建目录），
    // 再交给 AtomicFile 写 .tmp、rename 替换：写一半崩溃也不会留下半个 index.json。
    std::error_code mkdir_error;
    if (index_file_.has_parent_path()) {
        fs::create_directories(index_file_.parent_path(), mkdir_error);
        if (mkdir_error)
            throw PathError("无法创建索引目录 " + index_file_.parent_path().string() + "：" + mkdir_error.message());
    }
    // dump(4) = 按 4 空格缩进序列化，这样人打开 index.json 能一眼看懂结构；
    // 末尾补一个 "\n"，因为很多工具（包括 git）认为"文本文件应该以换行结尾"。
    AtomicFile file(index_file_);
    file.write(toJson().dump(4) + "\n");
    file.commit();
}

// ============================================================================
// toJson —— 内存 -> JSON（逐个字段搬进 nlohmann::json）
// ============================================================================
// 外层永远是 {"version":1,"entries":[...]}，这个结构是契约，
// B 端如果自己解析 index.json，也依赖这个结构。
nlohmann::json Stage::toJson() const {
    nlohmann::json entries = nlohmann::json::array();  // 明确建成"数组"而不是 null
    for (const StageEntry& entry : entries_) {
        nlohmann::json item;
        item["path"] = entry.path;
        item["hash"] = entry.hash;
        item["status"] = toString(entry.status);
        entries.push_back(item);
    }
    nlohmann::json result;
    result["version"] = kIndexVersion;//1
    result["entries"] = entries;//把上一步的entries存进去
    return result;
}

// ============================================================================
// fromJson —— JSON -> 内存（静态函数：不需要已有对象就能造一个新的出来）
// ============================================================================
// 为什么是 static？因为它要"从零创建"一个 Stage，如果写成普通成员函数，
// 就得先有一个 Stage 才能调用，逻辑上很别扭。
Stage Stage::fromJson(const nlohmann::json& j, fs::path index_file) {
    if (!j.is_object()) {
        throw ParseError("索引文件根节点必须是 JSON 对象");
    }
    // 版本校验：以后格式升级了，老版本文件在这里就会被明确拒绝，
    const int version = j.value("version", kIndexVersion);
    if (version != kIndexVersion) {
        throw ParseError("不支持的索引版本: " + std::to_string(version));
    }

    // 找 entries 数组。用 find 而不是 at，是为了区分"没有这个键"和"类型不对"两种情况。
    const auto entries = j.find("entries");
    if (entries == j.end() || !entries->is_array()) {
        throw ParseError("索引文件缺少 entries 数组");
    }

    Stage stage(std::move(index_file));
    for (const nlohmann::json& item : *entries) {//entries 是上一步 j.find("entries") 得到的迭代器，*entries 就是它指向的值，即 entries 那个 JSON 数组，item是数组元素
        try {
            // at("path") 必须存在；value("hash"/"status", 默认值) 允许缺失，走兼容
            StageEntry entry;
            entry.path = item.at("path").get<std::string>();
            /*① item.at("path")	从 item 里取出 "path" 这一格	JSON 值 "src/a.txt"
              ② .get<std::string>()	把它转成 C++ 的 std::string	C++ 字符串 "src/a.txt"
              ③ entry.path = ...	放进 entry 的 path 字段	entry.path = "src/a.txt"
*/
            entry.hash = item.value("hash", std::string{});//有 "hash" 键就取出来；没有就用默认值 std::string{}	
            entry.status = statusFromString(item.value("status", std::string("staged")));
            /*① item.value("status", std::string("staged"))	有 "status" 键就取出来，没有就用默认的 "staged"	
              ② statusFromString( ... )	自己写的函数：把字符串翻译回枚举	
              ③ entry.status = ...	放进 status 字段*/	
            stage.entries_.push_back(entry);
        } catch (const nlohmann::json::exception& error) {
            throw ParseError(std::string("解析索引条目失败: ") + error.what());
        }
    }

    sortByPath(stage.entries_);  // 从文件读回来的顺序不保证有序，统一排一次
    return stage;
}

}  // namespace minigit
