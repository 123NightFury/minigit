// ObjectStore 实现：对象路径分桶、blob 文本/二进制编码、对象读写与还原。

#include "ObjectStore.hpp"

#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "AtomicFile.hpp"
#include "Commit.hpp"
#include "Encoding.hpp"
#include "Exceptions.hpp"

namespace minigit {

namespace {

// 哈希长度 40，前 2 位作为桶目录名。
constexpr std::size_t kHashLength = 40;
constexpr std::size_t kBucketLength = 2;

const char* kHexDigits = "0123456789abcdef";

// 字节串转小写十六进制字符串。
std::string toHex(const std::string& bytes) {
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (const char ch : bytes) {
        const auto value = static_cast<unsigned char>(ch);
        hex.push_back(kHexDigits[value >> 4]);
        hex.push_back(kHexDigits[value & 0x0F]);
    }
    return hex;
}

// 单个十六进制字符转数值，非法返回 -1。
int hexDigitValue(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

// 十六进制字符串转字节串，长度或字符非法抛 ParseError。
std::string fromHex(const std::string& hex) {
    if (hex.size() % 2 != 0) {
        throw ParseError("hex 内容长度必须是偶数");
    }
    std::string bytes;
    bytes.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int high = hexDigitValue(hex[i]);
        const int low = hexDigitValue(hex[i + 1]);
        if (high < 0 || low < 0) {
            throw ParseError("hex 内容包含非法字符");
        }
        bytes.push_back(static_cast<char>((high << 4) | low));
    }
    return bytes;
}

// 以二进制方式读入整个文件。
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

}

// 只记录 objects 目录，不访问磁盘。
ObjectStore::ObjectStore(fs::path objects_dir) : dir_(std::move(objects_dir)) {}

// 必须是 40 位小写十六进制。
bool ObjectStore::isValidHash(const std::string& hash) {
    if (hash.size() != kHashLength) {
        return false;
    }
    for (const char ch : hash) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return true;
}

// 哈希前 2 位作子目录，后 38 位作文件名。
fs::path ObjectStore::pathFor(const std::string& hash) const {
    if (!isValidHash(hash)) {
        throw ObjectNotFoundError("非法的对象哈希（必须是 40 位小写十六进制）: " + hash);
    }
    return dir_ / hash.substr(0, kBucketLength) / hash.substr(kBucketLength);
}

// 对象文件存在且为普通文件。
bool ObjectStore::exists(const std::string& hash) const {
    if (!isValidHash(hash)) {
        return false;
    }
    std::error_code error;
    return fs::is_regular_file(pathFor(hash), error) && !error;
}

// 计算 SHA-1 并去重；合法 UTF-8 按文本存，否则转 hex 存。
std::string ObjectStore::storeBytes(const std::string& bytes) {
    const std::string hash = sha1Hex(bytes);
    if (exists(hash)) {
        return hash;
    }

    const bool text = isValidUtf8(bytes);

    nlohmann::json blob{
        {"type", "blob"},
        {"size", static_cast<std::uint64_t>(bytes.size())},
        {"encoding", text ? "utf-8" : "hex"},
        {"content", text ? bytes : toHex(bytes)},
    };

    writeObjectFile(hash, blob.dump(2));
    return hash;
}

// 校验是普通文件后读取内容并存储。
std::string ObjectStore::storeFile(const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) {
        throw PathError("不是可存储的普通文件: " + file.string());
    }
    return storeBytes(readWholeFile(file));
}

// 调用方给定哈希，直接写 JSON 对象。
void ObjectStore::storeAt(const std::string& hash, const nlohmann::json& object) {
    writeObjectFile(hash, object.dump(2));
}

// 文件不存在返回 nullopt；内容不是合法 JSON 抛 ParseError。
std::optional<nlohmann::json> ObjectStore::load(const std::string& hash) const {
    std::error_code error;
    const fs::path path = pathFor(hash);
    if (!fs::is_regular_file(path, error) || error) {
        return std::nullopt;
    }
    try {
        return nlohmann::json::parse(readWholeFile(path));
    } catch (const nlohmann::json::exception& parse_error) {

        throw ParseError("对象 " + hash + " 损坏（不是合法 JSON）：" + parse_error.what());
    }
}

// 不存在则抛 ObjectNotFoundError。
nlohmann::json ObjectStore::loadOrThrow(const std::string& hash, const std::string& kind) const {
    const auto object = load(hash);
    if (!object.has_value()) {
        throw ObjectNotFoundError(kind + "对象在 objects/ 下找不到: " + hash);
    }
    return *object;
}

// 校验 type 为 blob，并按 encoding 还原原始字节。
std::string ObjectStore::readBlobBytes(const std::string& hash) const {
    const nlohmann::json object = loadOrThrow(hash, "文件内容");

    if (object.value("type", std::string{}) != "blob") {
        throw ParseError("对象 " + hash + " 不是 blob，无法当作文件内容还原");
    }

    const std::string content = object.value("content", std::string{});
    const std::string encoding = object.value("encoding", std::string("utf-8"));
    if (encoding == "utf-8") {
        return content;
    }
    if (encoding == "hex") {
        return fromHex(content);
    }
    throw ParseError("未知的 blob 编码: " + encoding);
}

// 创建父目录后把 blob 内容原子写回磁盘。
void ObjectStore::restoreBlob(const std::string& hash, const fs::path& target) const {

    std::error_code error;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), error);
        if (error)
            throw PathError("无法创建目录 " + target.parent_path().string() + "：" + error.message());
    }
    AtomicFile file(target);
    file.write(readBlobBytes(hash));
    file.commit();
}

// 遍历所有桶目录统计对象文件数。
std::size_t ObjectStore::count() const {
    std::error_code error;
    if (!fs::is_directory(dir_, error) || error) {
        return 0;
    }
    std::size_t total = 0;
    for (const fs::directory_entry& bucket : fs::directory_iterator(dir_, error)) {
        if (error) break;
        if (!bucket.is_directory()) continue;
        for (const fs::directory_entry& object : fs::directory_iterator(bucket.path(), error)) {
            if (!error && object.is_regular_file()) ++total;
        }
    }
    return total;
}

// 创建桶目录后原子写入对象文件。
void ObjectStore::writeObjectFile(const std::string& hash, const std::string& text) const {
    const fs::path target = pathFor(hash);
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    if (error)
        throw PathError("ObjectStore: 无法创建对象目录 " + target.parent_path().string() + "：" + error.message());
    AtomicFile file(target);
    file.write(text);
    file.commit();
}

}
