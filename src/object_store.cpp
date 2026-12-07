// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现内容寻址对象库：blob 编码、SHA-1 命名、原子落盘与还原
// 人工修改：待补充
// ==========================================
#include "ObjectStore.hpp"

#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>
#include <vector>

#include "AtomicFile.hpp"
#include "Commit.hpp"
#include "Exceptions.hpp"

namespace minigit
{
namespace
{

constexpr std::size_t kHashLength = 40;
constexpr std::size_t kShortHashLength = 2;

/// 判断一段字节是不是合法的 UTF-8。
/// 为什么要判断：JSON 字符串必须是合法 UTF-8，否则 nlohmann::json 会抛异常。
/// 遇到图片、可执行文件这类二进制内容时，就改用 hex 编码存。
bool isValidUtf8(const std::string& bytes)
{
    std::size_t i = 0;
    while (i < bytes.size())
    {
        const auto byte = static_cast<unsigned char>(bytes[i]);
        std::size_t extra = 0;

        if (byte < 0x80) {
            extra = 0; // 0xxxxxxx：单字节字符（ASCII）
        }
        else if ((byte & 0xE0) == 0xC0) {
            extra = 1; // 110xxxxx：双字节
        }
        else if ((byte & 0xF0) == 0xE0) {
            extra = 2; // 1110xxxx：三字节（汉字大多在这里）
        }
        else if ((byte & 0xF8) == 0xF0) {
            extra = 3; // 11110xxx：四字节
        }
        else {
            return false; // 0xF8 以上不是合法 UTF-8 起始字节
        }

        if (i + extra >= bytes.size()) {
            return false; // 被截断了
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(bytes[i + k]) & 0xC0) != 0x80) {
                return false; // 续字节必须以 10 开头
            }
        }
        i += extra + 1;
    }
    return true;
}

const char* kHexDigits = "0123456789abcdef";

std::string toHex(const std::string& bytes)
{
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (const char ch : bytes)
    {
        const auto value = static_cast<unsigned char>(ch);
        hex.push_back(kHexDigits[value >> 4]);
        hex.push_back(kHexDigits[value & 0x0F]);
    }
    return hex;
}

int hexDigitValue(char ch)
{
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

std::string fromHex(const std::string& hex)
{
    if (hex.size() % 2 != 0) {
        throw ParseError("hex 内容长度必须是偶数");
    }
    std::string bytes;
    bytes.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2)
    {
        const int high = hexDigitValue(hex[i]);
        const int low = hexDigitValue(hex[i + 1]);
        if (high < 0 || low < 0) {
            throw ParseError("hex 内容包含非法字符");
        }
        bytes.push_back(static_cast<char>((high << 4) | low));
    }
    return bytes;
}

/// 读整个文件成字符串（二进制模式，不做任何换行转换）。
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

} // namespace

ObjectStore::ObjectStore(fs::path objects_dir) : dir_(std::move(objects_dir))
{
}

bool ObjectStore::isValidHash(const std::string& hash)
{
    if (hash.size() != kHashLength) {
        return false;
    }
    for (const char ch : hash)
    {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return true;
}

fs::path ObjectStore::pathFor(const std::string& hash) const
{
    if (!isValidHash(hash)) {
        throw ObjectNotFoundError("非法的对象哈希（必须是 40 位小写十六进制）: " + hash);
    }
    return dir_ / hash.substr(0, kShortHashLength) / hash.substr(kShortHashLength);
}

bool ObjectStore::exists(const std::string& hash) const
{
    if (!isValidHash(hash)) {
        return false;
    }
    std::error_code error;
    return fs::is_regular_file(pathFor(hash), error) && !error;
}

std::string ObjectStore::storeBytes(const std::string& bytes)
{
    const std::string hash = sha1Hex(bytes);

    // 已经存在就直接复用：内容寻址的好处就在这里，同样的内容永远只落一份盘。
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

std::string ObjectStore::storeFile(const fs::path& file)
{
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) {
        throw PathError("不是可存储的普通文件: " + file.string());
    }
    return storeBytes(readWholeFile(file));
}

std::string ObjectStore::storeJson(const nlohmann::json& object)
{
    const std::string text = object.dump(2);
    const std::string hash = sha1Hex(text);
    if (exists(hash)) {
        return hash;
    }
    writeObjectFile(hash, text);
    return hash;
}

void ObjectStore::storeAt(const std::string& hash, const nlohmann::json& object)
{
    if (!isValidHash(hash)) {
        throw ObjectNotFoundError("非法的对象哈希: " + hash);
    }
    writeObjectFile(hash, object.dump(2));
}

std::optional<nlohmann::json> ObjectStore::load(const std::string& hash) const
{
    if (!isValidHash(hash)) {
        throw ObjectNotFoundError("非法的对象哈希: " + hash);
    }

    std::error_code error;
    const fs::path path = pathFor(hash);
    if (!fs::is_regular_file(path, error) || error) {
        return std::nullopt;
    }

    const std::string text = readWholeFile(path);
    try
    {
        return nlohmann::json::parse(text);
    }
    catch (const nlohmann::json::exception& parse_error)
    {
        throw ParseError("对象 " + hash + " 损坏（不是合法 JSON）：" + parse_error.what());
    }
}

nlohmann::json ObjectStore::loadOrThrow(const std::string& hash, const std::string& kind) const
{
    const auto object = load(hash);
    if (!object.has_value()) {
        throw ObjectNotFoundError(kind + "对象在 objects/ 下找不到: " + hash);
    }
    return *object;
}

std::string ObjectStore::readBlobBytes(const std::string& hash) const
{
    const nlohmann::json object = loadOrThrow(hash, "文件内容");

    if (object.value("type", std::string{}) != "blob") {
        throw ParseError("对象 " + hash + " 不是 blob，无法当作文件内容还原");
    }

    const std::string encoding = object.value("encoding", std::string("utf-8"));
    const std::string content = object.value("content", std::string{});
    if (encoding == "utf-8") {
        return content;
    }
    if (encoding == "hex") {
        return fromHex(content);
    }
    throw ParseError("未知的 blob 编码: " + encoding);
}

void ObjectStore::restoreBlob(const std::string& hash, const fs::path& target) const
{
    const std::string bytes = readBlobBytes(hash);
    AtomicFile file(target);
    file.write(bytes);
    file.commit();
}

std::size_t ObjectStore::count() const
{
    std::error_code error;
    if (!fs::is_directory(dir_, error) || error) {
        return 0;
    }

    std::size_t total = 0;
    for (const fs::directory_entry& bucket : fs::directory_iterator(dir_, error))
    {
        if (error) {
            break;
        }
        if (!bucket.is_directory()) {
            continue;
        }
        for (const fs::directory_entry& object : fs::directory_iterator(bucket.path(), error))
        {
            if (error) {
                break;
            }
            if (object.is_regular_file()) {
                ++total;
            }
        }
    }
    return total;
}

void ObjectStore::writeObjectFile(const std::string& hash, const std::string& text) const
{
    const fs::path path = pathFor(hash); // 内部已做哈希校验
    AtomicFile file(path);
    file.write(text);
    file.commit();
}

} // namespace minigit
