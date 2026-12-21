// ObjectStore：内容寻址对象库（.minigit/objects），按 SHA-1 存取 blob 与提交对象。

#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace minigit {

namespace fs = std::filesystem;

// 对象路径为 objects/<哈希前 2 位>/<后 38 位>，相同内容只存一份。
class ObjectStore {
public:

    // 只记录 objects 目录路径，不访问磁盘。
    explicit ObjectStore(fs::path objects_dir);

    // 校验是否为 40 位小写十六进制。
    static bool isValidHash(const std::string& hash);

    // 由哈希得到对象文件路径；哈希非法抛 ObjectNotFoundError。
    fs::path pathFor(const std::string& hash) const;

    // 对象文件是否存在。
    bool exists(const std::string& hash) const;

    // 存入字节并返回 SHA-1；对象已存在则直接返回（去重）。
    std::string storeBytes(const std::string& bytes);

    // 读取普通文件内容后调用 storeBytes。
    std::string storeFile(const fs::path& file);

    // 按调用方指定的哈希写入 JSON 对象（用于提交对象，不做哈希计算）。
    void storeAt(const std::string& hash, const nlohmann::json& object);

    // 读取对象；不存在返回 nullopt，JSON 损坏抛 ParseError。
    std::optional<nlohmann::json> load(const std::string& hash) const;

    // 读取对象；不存在抛 ObjectNotFoundError，kind 用于错误提示。
    nlohmann::json loadOrThrow(const std::string& hash, const std::string& kind) const;

    // 还原 blob 的原始字节：utf-8 原样取，hex 解码。
    std::string readBlobBytes(const std::string& hash) const;
    // 把 blob 内容原子写入目标文件，自动创建父目录。
    void restoreBlob(const std::string& hash, const fs::path& target) const;

    // 统计对象文件总数（测试与调试用）。
    std::size_t count() const;

    // objects 目录路径。
    const fs::path& dir() const noexcept { return dir_; }

private:

    // 确保桶目录存在后原子写入对象文件。
    void writeObjectFile(const std::string& hash, const std::string& text) const;

    fs::path dir_;  // .minigit/objects 目录
};

}
