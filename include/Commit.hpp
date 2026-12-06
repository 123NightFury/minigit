// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义提交对象 Commit 的字段与 JSON 序列化契约
// 人工修改：待补充
// ==========================================
#pragma once

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

namespace minigit
{

/// 一条提交记录。
///
/// 【数据格式契约】6 个字段、类型、JSON Key 全部固定，见 docs/contract.md：
/// { "id":"<40 hex>", "parent":"", "branch":"main",
///   "message":"first commit", "author":"A", "timestamp":1730000000 }
/// 任何一方想加字段，必须先改这个头文件 + docs/contract.md，并通知对方。
struct Commit
{
    std::string id;             ///< 40 位小写十六进制内容地址
    std::string parent;         ///< 父提交 id；根提交为空字符串
    std::string branch;         ///< 提交时所在分支名，如 "main"
    std::string message;        ///< 提交说明（单行摘要即可）
    std::string author;         ///< 作者，缺省 "unknown"
    std::int64_t timestamp = 0; ///< Unix 时间戳（秒）

    /// 根提交（没有父提交）？
    bool isRoot() const noexcept;

    /// 前 7 位短 id，给日志表格用。
    std::string shortId() const;

    /// 校验字段合法性，不合法抛 ParseError（例如 id 不是 40 位十六进制）。
    void validate() const;

    bool operator==(const Commit& other) const;
    bool operator!=(const Commit& other) const;
};

// ---- JSON 序列化（nlohmann/json ADL 钩子，A 在 commit.cpp 实现）----
void to_json(nlohmann::json& j, const Commit& c);
void from_json(const nlohmann::json& j, Commit& c);

/// 按规范字符串生成提交 id（A 实现；骨架期已给出 SHA-1 版本可直接用）。
std::string makeCommitId(const Commit& c);

/// 计算任意字节串的 SHA-1 十六进制摘要（底层工具函数，A 可复用来算文件 hash）。
std::string sha1Hex(const std::string& data);

} // namespace minigit
