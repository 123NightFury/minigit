// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现索引 index.json 的读写、原子保存与状态枚举映射；add/addAll 留待 A 补全
// 人工修改：待补充
// ==========================================

#include "Repository.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

#include "Exceptions.hpp"
#include "IgnoreRules.hpp"
#include "Logger.hpp"

namespace minigit
{
namespace
{

/// 把文件整个读进内存（二进制模式，避免 Windows 自作主张把 \n 换成 \r\n）。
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

/// 把仓库内的任意路径换算成 "相对仓库根的 '/' 分隔路径"。
/// 绝对路径、./a/b、a\\b 三种写法都会得到同一个结果，这是索引里 path 字段的唯一格式。
std::string relativeKey(const fs::path& repo_root, const fs::path& target)
{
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

    const fs::path relative = absolute_target.lexically_relative(absolute_root);
    std::string text = relative.generic_string();
    while (text.rfind("./", 0) == 0) {
        text.erase(0, 2);
    }
    return text;
}

} // namespace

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
    std::error_code error;

    // ---- 第 1 步：路径校验 ----
    // 用户可能写 ./src/main.cpp、src\main.cpp、甚至是 D:\xxx\src\main.cpp，
    // 这里统一换算成 "src/main.cpp" 这种唯一格式，索引里只存这一种。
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
        throw PathError("不能把 " + std::string(RepoLayout::kRootDir) +
                        "/ 里的内部文件加入暂存区（那是仓库自己的数据库）");
    }

    // ---- 第 2 步：算内容指纹 ----
    // 注意：这里算的是"文件内容的 SHA-1"，不是文件名。
    // 所以把 a.txt 改名成 b.txt，哈希不变，底层只存一份。
    const std::string hash = sha1Hex(readWholeFile(absolute));

    // ---- 第 3 步：更新或插入 ----
    const auto existing = std::find_if(entries_.begin(), entries_.end(),
                                       [&key](const StageEntry& entry) { return entry.path == key; });
    if (existing != entries_.end()) {
        existing->hash = hash;
        existing->status = FileStatus::Staged;
    }
    else {
        entries_.push_back(StageEntry{key, hash, FileStatus::Staged});
    }

    // ---- 第 4 步：保持排序 ----
    // 索引永远按路径升序，这样 status/commit 的输出稳定，
    // 两个人分别 add 也不会因为顺序不同而产生"看起来不一样"的 index.json。
    std::sort(entries_.begin(), entries_.end(),
              [](const StageEntry& lhs, const StageEntry& rhs) { return lhs.path < rhs.path; });

    Logger::debug("已暂存 " + key + " (" + hash.substr(0, 7) + ")");
}

void Stage::addAll(const fs::path& repo_root)
{
    // 读取 .gitignore，并附加内建规则（.minigit/、.git/、build/ ...）
    const IgnoreRules rules = IgnoreRules::load(repo_root);

    std::error_code error;
    fs::recursive_directory_iterator it(repo_root, fs::directory_options::skip_permission_denied,
                                        error);
    const fs::recursive_directory_iterator end;

    std::size_t added = 0;
    for (; it != end; it.increment(error))
    {
        if (error) {
            error.clear();
            continue; // 某个目录没权限就跳过，不要因为一个文件把整次 add 弄崩
        }

        const fs::directory_entry& entry = *it;
        const bool is_directory = entry.is_directory(error);
        const std::string key = relativeKey(repo_root, entry.path());

        if (rules.ignored(key, is_directory))
        {
            // 关键优化：被忽略的目录不必再往里面走，
            // 否则 build/ 里几万个中间文件还是会被遍历一遍。
            if (is_directory) {
                it.disable_recursion_pending();
            }
            continue;
        }

        if (is_directory) {
            continue;
        }
        if (!entry.is_regular_file(error) || error) {
            continue; // 符号链接、设备文件等一律不管
        }

        add(repo_root, entry.path());
        ++added;
    }

    std::sort(entries_.begin(), entries_.end(),
              [](const StageEntry& lhs, const StageEntry& rhs) { return lhs.path < rhs.path; });

    Logger::debug("addAll 完成，本次处理 " + std::to_string(added) + " 个文件，索引共 " +
                  std::to_string(entries_.size()) + " 条");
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
