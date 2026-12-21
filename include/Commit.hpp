// 提交对象 Commit 的数据结构，以及 JSON 序列化和 SHA-1 工具函数的声明。

#pragma once

#include <cstdint>

#include <string>

#include <nlohmann/json.hpp>

namespace minigit {

// 一次提交的元信息；字段名与 JSON 键固定（见 docs/contract.md）。
struct Commit {
    std::string id;              // 40 位小写十六进制内容地址
    std::string parent;          // 父提交 id，根提交为空字符串
    std::string branch;          // 提交时所在分支名
    std::string message;         // 提交说明
    std::string author;          // 作者，缺省 unknown
    std::int64_t timestamp = 0;  // Unix 时间戳（秒）

    // 是否为根提交（没有父提交）。
    bool isRoot() const noexcept;

    // 返回 id 前 7 位，供日志显示。
    std::string shortId() const;

    // 校验字段合法性，不合法抛 ParseError。
    void validate() const;

    // 比较两个提交的 6 个字段是否完全相等。
    bool operator==(const Commit& other) const;
    bool operator!=(const Commit& other) const;
};

// nlohmann::json 序列化钩子：支持 json j = commit 与 j.get<Commit>()。
void to_json(nlohmann::json& j, const Commit& c);
void from_json(const nlohmann::json& j, Commit& c);

// 将 6 个字段按固定格式拼成字符串，再取 SHA-1 作为提交 id。
std::string makeCommitId(const Commit& c);

// 手写 SHA-1，返回 40 位小写十六进制摘要。
std::string sha1Hex(const std::string& data);

}
