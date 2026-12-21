// Stage 实现：索引文件加载/保存、条目增删与整目录扫描暂存。

#include "Repository.hpp"

#include <algorithm>
#include <fstream>
#include <system_error>
#include <utility>

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
#include "Logger.hpp"

namespace minigit {
namespace {

// 以二进制方式读取整个文件。
std::string readWholeFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        throw PathError("无法读取文件: " + file.string());
    }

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

// 把路径规范化为相对仓库根、以 '/' 分隔的 key。
std::string relativeKey(const fs::path& repo_root, const fs::path& target) {
    std::error_code error;

    fs::path absolute_target = target.is_absolute() ? target : (repo_root / target);

    absolute_target = fs::weakly_canonical(absolute_target, error);
    if (error) {
        throw PathError("无法解析路径 " + target.string() + "：" + error.message());
    }

    const fs::path absolute_root = fs::weakly_canonical(repo_root, error);
    if (error) {
        throw PathError("无法解析仓库根目录 " + repo_root.string() + "：" + error.message());
    }

    std::string text = absolute_target.lexically_relative(absolute_root).generic_string();

    while (text.size() >= 2 && text[0] == '.' && text[1] == '/') {
        text.erase(0, 2);
    }
    return text;
}

// 按 path 字典序排序的比较器。
bool compareByPath(const StageEntry& left, const StageEntry& right) {
    return left.path < right.path;
}

// 对条目按路径排序，保证 index.json 顺序稳定。
void sortByPath(std::vector<StageEntry>& entries) {
    std::sort(entries.begin(), entries.end(), compareByPath);
}

}

// FileStatus 转小写字符串，用于写入 index.json。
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
    }
    return "untracked";
}

// 字符串转 FileStatus，非法值抛 ParseError。
FileStatus statusFromString(const std::string& text) {
    if (text == "untracked") return FileStatus::Untracked;
    if (text == "staged") return FileStatus::Staged;
    if (text == "unmodified") return FileStatus::Unmodified;
    if (text == "modified") return FileStatus::Modified;
    if (text == "deleted") return FileStatus::Deleted;
    throw ParseError("非法的文件状态: " + text);
}

// 逐字段比较。
bool StageEntry::operator==(const StageEntry& other) const {
    return path == other.path && hash == other.hash && status == other.status;
}

bool StageEntry::operator!=(const StageEntry& other) const {
    return !(*this == other);
}

// 只记录索引文件路径。
Stage::Stage(fs::path index_file) : index_file_(std::move(index_file)) {}

// 校验文件存在且为普通文件，计算 SHA-1 后新增或更新暂存条目。
void Stage::add(const fs::path& repo_root, const fs::path& file) {
    std::error_code error;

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

    const std::string key = relativeKey(repo_root, file);

    // 越出仓库根的路径拒绝。
    if (key.empty() || startsWith(key, "..")) {
        throw PathError("路径越出了仓库根目录: " + file.string());
    }

    // 禁止暂存 .minigit/ 下的内部文件（以带斜杠的前缀判断，避免误伤 .minigitignore）。
    const std::string internal_prefix = std::string(RepoLayout::kRootDir) + "/";
    if (startsWith(key, internal_prefix)) {
        throw PathError("不能把 " + std::string(RepoLayout::kRootDir) + "/ 里的内部文件加入暂存区");
    }

    // 计算内容指纹；同路径条目已存在则覆盖，否则追加到末尾。
    const std::string hash = sha1Hex(readWholeFile(absolute));

    bool found = false;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].path == key) {
            entries_[i] = StageEntry{key, hash, FileStatus::Staged};
            found = true;
            break;
        }
    }
    if (!found) {
        entries_.push_back(StageEntry{key, hash, FileStatus::Staged});
    }

    sortByPath(entries_);
    Logger::debug("已暂存 " + key + " (" + hash.substr(0, 7) + ")");
}

// 递归扫描仓库，把未被忽略的普通文件全部加入暂存区。
void Stage::addAll(const fs::path& repo_root) {

    // 使用 error_code 版本的目录迭代器，遇到权限问题不抛异常。
    const IgnoreRules rules = IgnoreRules::load(repo_root);

    std::error_code error;

    fs::recursive_directory_iterator it(repo_root, fs::directory_options::skip_permission_denied,
                                        error);
    const fs::recursive_directory_iterator end;

    std::size_t added = 0;
    for (; it != end; it.increment(error)) {
        if (error) {
            error.clear();
            continue;
        }

        const fs::directory_entry& entry = *it;
        const bool is_directory = entry.is_directory(error);
        const std::string key = relativeKey(repo_root, entry.path());

        // 命中忽略规则：目录直接停止向下递归，跳过整棵子树。
        if (rules.ignored(key, is_directory)) {
            if (is_directory) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (is_directory) {
            continue;
        }
        if (!entry.is_regular_file(error) || error) {
            continue;
        }

        add(repo_root, entry.path());
        ++added;
    }

    sortByPath(entries_);
    Logger::debug("addAll 完成，本次处理 " + std::to_string(added) + " 个文件，索引共 " +
                  std::to_string(entries_.size()) + " 条");
}

// 移除指定路径的暂存条目。
void Stage::remove(const fs::path& file) {
    const std::string key = file.generic_string();
    std::vector<StageEntry> kept;
    for (const StageEntry& entry : entries_) {
        if (entry.path != key) {
            kept.push_back(entry);
        }
    }
    entries_ = kept;
}

// 清空暂存条目。
void Stage::clear() {
    entries_.clear();
}

// 是否已暂存指定路径。
bool Stage::contains(const std::string& path) const {
    for (const StageEntry& entry : entries_) {
        if (entry.path == path) {
            return true;
        }
    }
    return false;
}

// 查找指定路径的条目。
std::optional<StageEntry> Stage::find(const std::string& path) const {
    for (const StageEntry& entry : entries_) {
        if (entry.path == path) {
            return entry;
        }
    }
    return std::nullopt;
}

// 只读访问条目列表。
const std::vector<StageEntry>& Stage::entries() const noexcept {
    return entries_;
}

// 先清空内存条目；文件不存在按空索引处理，JSON 非法抛 ParseError。
void Stage::load() {
    entries_.clear();

    std::error_code error;
    if (!fs::exists(index_file_, error) || error) {

        Logger::debug("索引文件不存在，按空索引处理: " + index_file_.string());
        return;
    }

    std::ifstream input(index_file_, std::ios::binary);
    if (!input) {
        throw PathError("无法打开索引文件: " + index_file_.string());
    }

    nlohmann::json parsed;
    try {

        // 允许注释与尾随逗号，方便手工编辑。
        parsed = nlohmann::json::parse(input, nullptr, true, true);
    } catch (const nlohmann::json::exception& error_in_parse) {

        throw ParseError(std::string("索引文件不是合法 JSON: ") + error_in_parse.what());
    }

    entries_ = fromJson(parsed, index_file_).entries_;
}

// 确保目录存在，再原子写回 index.json。
void Stage::save() const {

    std::error_code mkdir_error;
    if (index_file_.has_parent_path()) {
        fs::create_directories(index_file_.parent_path(), mkdir_error);
        if (mkdir_error)
            throw PathError("无法创建索引目录 " + index_file_.parent_path().string() + "：" + mkdir_error.message());
    }

    AtomicFile file(index_file_);
    file.write(toJson().dump(4) + "\n");
    file.commit();
}

// 序列化为 { version, entries }，状态写成字符串。
nlohmann::json Stage::toJson() const {
    nlohmann::json entries = nlohmann::json::array();
    for (const StageEntry& entry : entries_) {
        nlohmann::json item;
        item["path"] = entry.path;
        item["hash"] = entry.hash;
        item["status"] = toString(entry.status);
        entries.push_back(item);
    }
    nlohmann::json result;
    result["version"] = kIndexVersion;
    result["entries"] = entries;
    return result;
}

// 校验版本号与 entries 数组，逐项解析条目并重新排序。
Stage Stage::fromJson(const nlohmann::json& j, fs::path index_file) {
    if (!j.is_object()) {
        throw ParseError("索引文件根节点必须是 JSON 对象");
    }

    const int version = j.value("version", kIndexVersion);
    if (version != kIndexVersion) {
        throw ParseError("不支持的索引版本: " + std::to_string(version));
    }

    const auto entries = j.find("entries");
    if (entries == j.end() || !entries->is_array()) {
        throw ParseError("索引文件缺少 entries 数组");
    }

    Stage stage(std::move(index_file));
    for (const nlohmann::json& item : *entries) {
        try {

            StageEntry entry;
            entry.path = item.at("path").get<std::string>();

            entry.hash = item.value("hash", std::string{});
            entry.status = statusFromString(item.value("status", std::string("staged")));

            stage.entries_.push_back(entry);
        } catch (const nlohmann::json::exception& error) {
            throw ParseError(std::string("解析索引条目失败: ") + error.what());
        }
    }

    sortByPath(stage.entries_);
    return stage;
}

}
