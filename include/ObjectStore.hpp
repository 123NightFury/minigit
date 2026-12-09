// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义 ObjectStore —— 对象数据库（按内容哈希寻址的存储层） ｜ 人工修改：待补充
// ==========================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace minigit {

namespace fs = std::filesystem;

/// 对象库（对应 .minigit/objects/）。
/// 【内容寻址】按内容算出的指纹（SHA-1）存，而不是按文件名：
///   文件内容 -> SHA-1 -> "3fa1c9..." -> objects/3f/a1c9d...
/// 内容相同的文件天然只占一份空间（自动去重），内容一改指纹就变，旧版本自然留存。
/// 【为什么被 unique_ptr 持有】它管着一个目录，是"资源"而非"值"：Repository 独占它，
/// 析构自动释放，也从类型层面禁止两个仓库共享同一个对象库。
class ObjectStore {
public:
    explicit ObjectStore(fs::path objects_dir);  ///< 只记路径，不建目录

    static bool isValidHash(const std::string& hash);  ///< 40 位小写十六进制？

    /// 哈希 -> 磁盘路径 objects/<前 2 位>/<后 38 位>。
    /// 拆两级是为了避免几十万个对象挤在一个目录里拖慢文件系统查找（git 的经典做法）。
    fs::path pathFor(const std::string& hash) const;

    bool exists(const std::string& hash) const;

    /// 存一段原始字节并返回其 SHA-1；文本按 utf-8 存原文，二进制转 hex 存，保证 JSON 装得下。
    std::string storeBytes(const std::string& bytes);

    /// 读一个普通文件入库，返回 blob 哈希。
    std::string storeFile(const fs::path& file);

    /// 以调用方指定的哈希存一个 JSON 对象（提交对象用它，保证 id 与路径一致）。
    void storeAt(const std::string& hash, const nlohmann::json& object);

    /// 读对象；不存在返回 nullopt，哈希格式非法抛 ObjectNotFoundError。
    std::optional<nlohmann::json> load(const std::string& hash) const;

    /// 读对象，读不到就抛 ObjectNotFoundError（kind 用于错误信息，如 "提交"）。
    nlohmann::json loadOrThrow(const std::string& hash, const std::string& kind) const;

    /// 把 blob 还原成原始字节 / 还原到磁盘文件（checkout、merge 用）。
    std::string readBlobBytes(const std::string& hash) const;
    void restoreBlob(const std::string& hash, const fs::path& target) const;

    std::size_t count() const;  ///< 对象总数（统计用）

    const fs::path& dir() const noexcept { return dir_; }

private:
    /// 统一落盘入口：写 JSON 文本到目标路径，内部用 AtomicFile 保证原子性。
    void writeObjectFile(const std::string& hash, const std::string& text) const;

    fs::path dir_;
};

}  // namespace minigit
