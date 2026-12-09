// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：实现索引 index.json 的读写、原子保存、状态枚举映射与 add/addAll ｜ 人工修改：待补充
// ==========================================
#include "Repository.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "AtomicFile.hpp"
#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
#include "Logger.hpp"

namespace minigit {
namespace {

/// 整个读进内存（二进制模式，避免 Windows 把 \n 换成 \r\n）。
std::string readWholeFile(const fs::path& file) {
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

/// 仓库内任意路径 -> "相对仓库根的 '/' 路径"，这是索引里 path 字段的唯一格式。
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
    while (text.rfind("./", 0) == 0) {
        text.erase(0, 2);
    }
    return text;
}

void sortByPath(std::vector<StageEntry>& entries) {
    std::sort(entries.begin(), entries.end(),
              [](const StageEntry& lhs, const StageEntry& rhs) { return lhs.path < rhs.path; });
}

}  // namespace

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

FileStatus statusFromString(const std::string& text) {
    if (text == "untracked") return FileStatus::Untracked;
    if (text == "staged") return FileStatus::Staged;
    if (text == "unmodified") return FileStatus::Unmodified;
    if (text == "modified") return FileStatus::Modified;
    if (text == "deleted") return FileStatus::Deleted;
    throw ParseError("非法的文件状态: " + text);
}

bool StageEntry::operator==(const StageEntry& other) const {
    return path == other.path && hash == other.hash && status == other.status;
}

bool StageEntry::operator!=(const StageEntry& other) const {
    return !(*this == other);
}

Stage::Stage(fs::path index_file) : index_file_(std::move(index_file)) {}

void Stage::add(const fs::path& repo_root, const fs::path& file) {
    std::error_code error;

    // 第 1 步：路径校验。用户可能写 ./src/a.cpp、src\a.cpp、甚至绝对路径
    const fs::path absolute = file.is_absolute() ? file : (repo_root / file);
    if (!fs::exists(absolute, error) || error) {
        throw PathError("文件不存在: " + file.string());
    }
    if (!fs::is_regular_file(absolute, error) || error) {
        throw PathError("只能暂存普通文件（整个目录请用 add -a）: " + file.string());
    }

    const std::string key = relativeKey(repo_root, file);
    if (key.empty() || key.rfind("..", 0) == 0) {
        throw PathError("路径越出了仓库根目录: " + file.string());
    }
    if (key.rfind(RepoLayout::kRootDir, 0) == 0) {
        throw PathError("不能把 " + std::string(RepoLayout::kRootDir) + "/ 里的内部文件加入暂存区");
    }

    // 第 2 步：算内容指纹（针对内容而非文件名，改名不产生新对象）
    const std::string hash = sha1Hex(readWholeFile(absolute));

    // 第 3 步：更新或插入（同路径只保留一条）
    const auto existing =
        std::find_if(entries_.begin(), entries_.end(),
                     [&key](const StageEntry& entry) { return entry.path == key; });
    if (existing != entries_.end()) {
        *existing = StageEntry{key, hash, FileStatus::Staged};
    } else {
        entries_.push_back(StageEntry{key, hash, FileStatus::Staged});
    }

    sortByPath(entries_);  // 第 4 步：永远按路径升序，保证 index.json 稳定可比
    Logger::debug("已暂存 " + key + " (" + hash.substr(0, 7) + ")");
}

void Stage::addAll(const fs::path& repo_root) {
    const IgnoreRules rules = IgnoreRules::load(repo_root);

    std::error_code error;
    fs::recursive_directory_iterator it(repo_root, fs::directory_options::skip_permission_denied,
                                        error);
    const fs::recursive_directory_iterator end;

    std::size_t added = 0;
    for (; it != end; it.increment(error)) {
        if (error) {
            error.clear();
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
            continue;
        }
        if (!entry.is_regular_file(error) || error) {
            continue;  // 符号链接、设备文件等一律不管
        }

        add(repo_root, entry.path());
        ++added;
    }

    sortByPath(entries_);
    Logger::debug("addAll 完成，本次处理 " + std::to_string(added) + " 个文件，索引共 " +
                  std::to_string(entries_.size()) + " 条");
}

void Stage::remove(const fs::path& file) {
    const std::string key = file.generic_string();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&key](const StageEntry& entry) { return entry.path == key; }),
                   entries_.end());
}

void Stage::clear() {
    entries_.clear();
}

bool Stage::contains(const std::string& path) const {
    return std::any_of(entries_.begin(), entries_.end(),
                       [&path](const StageEntry& entry) { return entry.path == path; });
}

std::optional<StageEntry> Stage::find(const std::string& path) const {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&path](const StageEntry& entry) { return entry.path == path; });
    if (it == entries_.end()) {
        return std::nullopt;
    }
    return *it;
}

const std::vector<StageEntry>& Stage::entries() const noexcept {
    return entries_;
}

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
        parsed = nlohmann::json::parse(input, nullptr, true, true);
    } catch (const nlohmann::json::exception& error_in_parse) {
        throw ParseError(std::string("索引文件不是合法 JSON: ") + error_in_parse.what());
    }

    entries_ = fromJson(parsed, index_file_).entries_;
}

void Stage::save() const {
    // AtomicFile 负责建目录、写 .tmp、rename 替换：写一半崩溃也不会留下半个 index.json
    AtomicFile file(index_file_);
    file.write(toJson().dump(4) + "\n");
    file.commit();
}

nlohmann::json Stage::toJson() const {
    nlohmann::json entries = nlohmann::json::array();
    for (const StageEntry& entry : entries_) {
        entries.push_back(nlohmann::json{
            {"path", entry.path}, {"hash", entry.hash}, {"status", toString(entry.status)}});
    }
    return nlohmann::json{{"version", kIndexVersion}, {"entries", entries}};
}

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
            stage.entries_.push_back(
                StageEntry{item.at("path").get<std::string>(), item.value("hash", std::string{}),
                           statusFromString(item.value("status", std::string("staged")))});
        } catch (const nlohmann::json::exception& error) {
            throw ParseError(std::string("解析索引条目失败: ") + error.what());
        }
    }

    sortByPath(stage.entries_);
    return stage;
}

}  // namespace minigit
