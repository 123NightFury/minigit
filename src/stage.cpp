// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现索引 index.json 的读写、原子保存与状态枚举映射；add/addAll 留待 A 补全
// 人工修改：待补充
// ==========================================

#include "Repository.hpp"

#include <algorithm>
#include <fstream>
#include <utility>

#include "Exceptions.hpp"
#include "Logger.hpp"

namespace minigit
{

std::string toString(FileStatus status)
{
    switch (status)
    {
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

FileStatus statusFromString(const std::string& text)
{
    if (text == "untracked") {
        return FileStatus::Untracked;
    }
    if (text == "staged") {
        return FileStatus::Staged;
    }
    if (text == "unmodified") {
        return FileStatus::Unmodified;
    }
    if (text == "modified") {
        return FileStatus::Modified;
    }
    if (text == "deleted") {
        return FileStatus::Deleted;
    }
    throw ParseError("非法的文件状态: " + text);
}

bool StageEntry::operator==(const StageEntry& other) const
{
    return path == other.path && hash == other.hash && status == other.status;
}

bool StageEntry::operator!=(const StageEntry& other) const
{
    return !(*this == other);
}

Stage::Stage(fs::path index_file) : index_file_(std::move(index_file))
{
}

void Stage::add(const fs::path& repo_root, const fs::path& file)
{
    // TODO(A): 1) 用 repo.normalizePath 得到规范相对路径
    //          2) 读文件内容 -> sha1Hex 得到 hash
    //          3) 已存在则更新，否则 push_back；最后按 path 排序
    (void)repo_root;
    (void)file;
    throw NotImplementedError("Stage::add 还没实现（A 同学负责，见 docs/todo.md）");
}

void Stage::addAll(const fs::path& repo_root)
{
    // TODO(A): 递归遍历 repo_root，跳过 .minigit/ 与 .gitignore 命中的文件，逐个调用 add
    (void)repo_root;
    throw NotImplementedError("Stage::addAll 还没实现（A 同学负责，见 docs/todo.md）");
}

void Stage::remove(const fs::path& file)
{
    const std::string key = file.generic_string();
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&key](const StageEntry& entry) { return entry.path == key; });
    if (it != entries_.end()) {
        entries_.erase(it);
    }
}

void Stage::clear()
{
    entries_.clear();
}

bool Stage::contains(const std::string& path) const
{
    return std::any_of(entries_.begin(), entries_.end(),
                       [&path](const StageEntry& entry) { return entry.path == path; });
}

std::optional<StageEntry> Stage::find(const std::string& path) const
{
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&path](const StageEntry& entry) { return entry.path == path; });
    if (it == entries_.end()) {
        return std::nullopt;
    }
    return *it;
}

const std::vector<StageEntry>& Stage::entries() const noexcept
{
    return entries_;
}

void Stage::load()
{
    entries_.clear();

    std::error_code error;
    if (!fs::exists(index_file_, error) || error) {
        // 首次 add 之前索引文件本来就不存在，视为空索引，不是错误
        Logger::debug("索引文件不存在，按空索引处理: " + index_file_.string());
        return;
    }

    std::ifstream input(index_file_, std::ios::binary);
    if (!input) {
        throw PathError("无法打开索引文件: " + index_file_.string());
    }

    nlohmann::json parsed;
    try
    {
        parsed = nlohmann::json::parse(input, nullptr, true, true);
    }
    catch (const nlohmann::json::exception& error_in_parse)
    {
        throw ParseError(std::string("索引文件不是合法 JSON: ") + error_in_parse.what());
    }

    Stage loaded = Stage::fromJson(parsed, index_file_);
    entries_ = std::move(loaded.entries_);
}

void Stage::save() const
{
    std::error_code error;
    if (index_file_.has_parent_path()) {
        fs::create_directories(index_file_.parent_path(), error);
    }

    // 先写临时文件再改名：写到一半崩溃也不会留下半个 index.json
    fs::path temp_file = index_file_;
    temp_file += ".tmp";
    {
        std::ofstream output(temp_file, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw PathError("无法写入索引文件: " + temp_file.string());
        }
        output << toJson().dump(4) << '\n';
        if (!output) {
            throw PathError("写入索引文件失败: " + temp_file.string());
        }
    }

    // Windows 上 rename 不能覆盖已存在文件，先删旧文件
    if (fs::exists(index_file_, error) && !error) {
        fs::remove(index_file_, error);
    }
    fs::rename(temp_file, index_file_, error);
    if (error) {
        throw PathError("替换索引文件失败: " + error.message());
    }
}

nlohmann::json Stage::toJson() const
{
    nlohmann::json entries = nlohmann::json::array();
    for (const StageEntry& entry : entries_)
    {
        entries.push_back(nlohmann::json{
            {"path", entry.path}, {"hash", entry.hash}, {"status", toString(entry.status)}});
    }
    return nlohmann::json{{"version", kIndexVersion}, {"entries", entries}};
}

Stage Stage::fromJson(const nlohmann::json& j, fs::path index_file)
{
    Stage stage(std::move(index_file));

    if (!j.is_object()) {
        throw ParseError("索引文件根节点必须是 JSON 对象");
    }

    const int version = j.value("version", kIndexVersion);
    if (version != kIndexVersion) {
        throw ParseError("不支持的索引版本: " + std::to_string(version) + "（当前只支持 " +
                         std::to_string(kIndexVersion) + "）");
    }

    const auto entries = j.find("entries");
    if (entries == j.end()) {
        throw ParseError("索引文件缺少 entries 字段");
    }
    if (!entries->is_array()) {
        throw ParseError("索引文件 entries 字段必须是数组");
    }

    for (const nlohmann::json& item : *entries)
    {
        try
        {
            StageEntry entry;
            entry.path = item.at("path").get<std::string>();
            entry.hash = item.value("hash", std::string{});
            entry.status = statusFromString(item.value("status", std::string("staged")));
            stage.entries_.push_back(std::move(entry));
        }
        catch (const nlohmann::json::exception& error)
        {
            throw ParseError(std::string("解析索引条目失败: ") + error.what());
        }
    }

    std::sort(stage.entries_.begin(), stage.entries_.end(),
              [](const StageEntry& lhs, const StageEntry& rhs) { return lhs.path < rhs.path; });
    return stage;
}

} // namespace minigit
