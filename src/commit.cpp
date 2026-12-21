// Commit 实现：字段校验、JSON 序列化、提交 id 生成与手写 SHA-1。

#include "Commit.hpp"

#include <cstdint>
#include <sstream>
#include <vector>

#include "Exceptions.hpp"

namespace minigit {

namespace {

// 提交 id 长度：SHA-1 输出 40 位十六进制字符。
constexpr std::size_t kIdLength = 40;

// 32 位循环左移。
std::uint32_t rotateLeft(std::uint32_t value, int bits) {
    return (value << bits) | (value >> (32 - bits));
}

// 判断是否为非空的小写十六进制串。
bool isLowerHex(const std::string& text) {
    for (const char ch : text) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return !text.empty();
}

}

// 手写 SHA-1：补位、分块、80 轮压缩，输出 40 位小写十六进制。
std::string sha1Hex(const std::string& data) {

    // 初始链接变量。
    std::uint32_t state[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};

    // 补位：追加 0x80，补 0 至长度 mod 64 == 56，再追加 64 位大端比特长度。
    std::string message = data;
    const std::uint64_t bit_length = static_cast<std::uint64_t>(data.size()) * 8ULL;
    message.push_back(static_cast<char>(0x80));
    while (message.size() % 64 != 56) {
        message.push_back('\0');
    }

    for (int shift = 56; shift >= 0; shift -= 8) {
        message.push_back(static_cast<char>((bit_length >> shift) & 0xFFULL));
    }

    for (std::size_t offset = 0; offset < message.size(); offset += 64) {

        // 每个 64 字节块拆成 16 个大端 32 位字，再扩展为 80 个字。
        std::uint32_t w[80] = {0};

        for (int i = 0; i < 16; ++i) {
            std::uint32_t word = 0;
            for (int byte_index = 0; byte_index < 4; ++byte_index) {

                word = (word << 8) |
                       static_cast<unsigned char>(message[offset + static_cast<std::size_t>(i) * 4 +
                                                          static_cast<std::size_t>(byte_index)]);
            }
            w[i] = word;
        }

        for (int i = 16; i < 80; ++i) {
            w[i] = rotateLeft(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }

        std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];

        // 80 轮压缩：四段各 20 轮，分别使用不同的 f 与常量 k。
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }

            const std::uint32_t temp = rotateLeft(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotateLeft(b, 30);
            b = a;
            a = temp;
        }

        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
    }

    // 把 5 个 32 位状态转换为十六进制字符串。
    static const char* kDigits = "0123456789abcdef";
    std::string hex;
    hex.reserve(kIdLength);
    for (const std::uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            hex.push_back(kDigits[(word >> shift) & 0xFU]);
        }
    }
    return hex;
}

// 将提交字段按固定格式拼接成规范字符串，取 SHA-1 作为 id。
std::string makeCommitId(const Commit& c) {

    std::ostringstream buffer;
    buffer << "commit\nparent " << c.parent << "\nbranch " << c.branch << "\nauthor " << c.author
           << "\ntimestamp " << c.timestamp << "\n\n"
           << c.message << "\n";
    return sha1Hex(buffer.str());
}

// 没有父提交即根提交。
bool Commit::isRoot() const noexcept {
    return parent.empty();
}

// 取 id 前 7 位（不足则全取）。
std::string Commit::shortId() const {
    return id.substr(0, id.size() < 7 ? id.size() : 7);
}

// 校验：说明非空、id 为 40 位小写十六进制、时间戳为正。
void Commit::validate() const {
    if (message.empty()) {
        throw ParseError("提交说明(message)不能为空");
    }

    if (id.size() != kIdLength || !isLowerHex(id)) {
        throw ParseError("提交 id 必须是 40 位小写十六进制: " + id);
    }

    if (timestamp <= 0) {
        throw ParseError("提交 timestamp 必须是正整数: " + std::to_string(timestamp));
    }
}

// 6 个字段全部相等才算同一次提交。
bool Commit::operator==(const Commit& other) const {
    return id == other.id && parent == other.parent && branch == other.branch &&
           message == other.message && author == other.author && timestamp == other.timestamp;
}

bool Commit::operator!=(const Commit& other) const {
    return !(*this == other);
}

// Commit → JSON。
void to_json(nlohmann::json& j, const Commit& c) {
    j = nlohmann::json{{"id", c.id},           {"parent", c.parent}, {"branch", c.branch},
                       {"message", c.message}, {"author", c.author}, {"timestamp", c.timestamp}};
}

// JSON → Commit；字段缺失或类型错误统一转换为 ParseError。
void from_json(const nlohmann::json& j, Commit& c) {
    try {
        j.at("id").get_to(c.id);
        c.parent = j.value("parent", std::string{});
        j.at("branch").get_to(c.branch);
        j.at("message").get_to(c.message);
        c.author = j.value("author", std::string("unknown"));
        j.at("timestamp").get_to(c.timestamp);
    } catch (const nlohmann::json::exception& error) {

        throw ParseError(std::string("解析 commit JSON 失败: ") + error.what());
    }
}

}
