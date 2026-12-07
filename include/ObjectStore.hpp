// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义 ObjectStore —— 对象数据库（按内容哈希寻址的存储层）
// 人工修改：待补充
// ==========================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace minigit
{

namespace fs = std::filesystem;

/// 对象库（对应 .minigit/objects/）。
///
/// 【它是什么】
/// Git 的革命性设计叫"内容寻址存储"（content-addressable storage）：
/// 不按文件名存，而是**按内容算出一个指纹（SHA-1）来存**。
///   文件内容 -> SHA-1 -> "3fa1c9d..." -> 存成 objects/3f/a1c9d...
/// 于是：内容相同的两个文件天然只占一份空间（自动去重）；
///       内容一改，指纹就变，旧版本自然还能查到（天然支持版本历史）。
///
/// 【为什么用 unique_ptr 持有】
/// ObjectStore 不是"值"，它是"一个有生命周期的资源"（管着一个目录）。
/// 用 std::unique_ptr<ObjectStore> 让 Repository 独占它：
///   - 内存不会泄漏（Repository 销毁 -> ObjectStore 自动 delete）
///   - 语义正确（不允许两个 Repository 共享同一个对象库句柄）
///   - 支持"稍后构造"（Repository 可以先不建它，等 init 时再 new）
/// 这比裸指针安全，也比直接放成值成员更能表达"独占所有权"。
class ObjectStore
{
public:
    /// 对象根目录（一般是 .minigit/objects）。构造时只记路径，不创建目录。
    explicit ObjectStore(fs::path objects_dir);

    /// 40 位小写十六进制？
    static bool isValidHash(const std::string& hash);

    /// 哈希 -> 磁盘路径：objects/<前 2 位>/<后 38 位>。
    /// 【为什么要拆两级目录】一个仓库可能有几十万个对象，
    /// 全放在一个目录里，文件系统查找会变慢；按前 2 位散到 256 个子目录，
    /// 每个目录平均就少很多文件，这是 Git 从 2005 年沿用至今的做法。
    fs::path pathFor(const std::string& hash) const;

    bool exists(const std::string& hash) const;

    /// 存一段原始字节，返回它的 SHA-1。
    /// 内容若是不含中文的纯 ASCII/UTF-8 文本，就以 "utf-8" 编码存原文；
    /// 否则（二进制文件）用 "hex" 编码，保证 JSON 一定能装下。
    std::string storeBytes(const std::string& bytes);

    /// 读一个普通文件并按内容入库，返回 blob 哈希。
    std::string storeFile(const fs::path& file);

    /// 存一个 JSON 对象，返回其内容的 SHA-1。
    std::string storeJson(const nlohmann::json& object);

    /// 以调用方指定的哈希存一个 JSON 对象（提交对象用它，保证 id 与路径一致）。
    void storeAt(const std::string& hash, const nlohmann::json& object);

    /// 读对象；不存在返回 nullopt，哈希格式非法抛 ObjectNotFoundError。
    std::optional<nlohmann::json> load(const std::string& hash) const;

    /// 读对象，读不到就抛 ObjectNotFoundError（带 kind 说明，如 "提交"/"文件内容"）。
    nlohmann::json loadOrThrow(const std::string& hash, const std::string& kind) const;

    /// 把 blob 还原成原始字节（checkout / merge 恢复文件时用）。
    std::string readBlobBytes(const std::string& hash) const;

    /// 把 blob 还原到磁盘上的某个文件（原子写）。
    void restoreBlob(const std::string& hash, const fs::path& target) const;

    /// 对象总数（统计用，status --stats 之类可以展示）。
    std::size_t count() const;

    const fs::path& dir() const noexcept
    {
        return dir_;
    }

private:
    /// 统一的落盘入口：写 JSON 文本 -> 目标路径。内部用 AtomicFile 保证原子性。
    void writeObjectFile(const std::string& hash, const std::string& text) const;

    fs::path dir_;
};

} // namespace minigit
