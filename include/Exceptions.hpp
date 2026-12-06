// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义 minigit 全项目统一的异常基类与派生异常（错误处理契约）
// 人工修改：待补充
// ==========================================
#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace minigit
{

/// 所有 minigit 异常的基类。
///
/// 【契约】底层（commit/stage/repository.cpp）只允许 throw 本文件中的异常类型；
///        CLI 层（cli.cpp / main.cpp）只 catch 本文件中的异常类型。
///        这样 A 改底层实现时，B 的 catch 分支永远不用改。
class MiniGitError : public std::runtime_error
{
public:
    explicit MiniGitError(std::string message, std::string code = "E_MINIGIT")
        : std::runtime_error(std::move(message)), code_(std::move(code))
    {
    }

    /// 稳定的错误码，供测试断言与日志检索（见 docs/contract.md）。
    const std::string& code() const noexcept
    {
        return code_;
    }

private:
    std::string code_;
};

/// 路径非法：越出仓库根目录、包含非法字符、文件不存在、不是普通文件等。
class PathError : public MiniGitError
{
public:
    explicit PathError(const std::string& message, std::string code = "E_PATH")
        : MiniGitError(message, std::move(code))
    {
    }
};

/// 仓库状态非法：未 init 就执行 add/commit、重复 init、HEAD 损坏等。
class RepositoryError : public MiniGitError
{
public:
    explicit RepositoryError(const std::string& message, std::string code = "E_REPOSITORY")
        : MiniGitError(message, std::move(code))
    {
    }
};

/// 对象（commit / blob）在 objects/ 下找不到，或哈希值格式不合法。
class ObjectNotFoundError : public MiniGitError
{
public:
    explicit ObjectNotFoundError(const std::string& message, std::string code = "E_OBJECT_NOT_FOUND")
        : MiniGitError(message, std::move(code))
    {
    }
};

/// 合并冲突：同一路径被两条分支修改，且内容不一致。
class MergeConflictError : public MiniGitError
{
public:
    explicit MergeConflictError(const std::string& message, std::string code = "E_MERGE_CONFLICT")
        : MiniGitError(message, std::move(code))
    {
    }
};

/// 数据格式错误：JSON 缺字段、类型不符、索引版本号不支持等。
class ParseError : public MiniGitError
{
public:
    explicit ParseError(const std::string& message, std::string code = "E_PARSE")
        : MiniGitError(message, std::move(code))
    {
    }
};

/// 命令行用法错误：未知子命令、缺少必需参数。
class UsageError : public MiniGitError
{
public:
    explicit UsageError(const std::string& message, std::string code = "E_USAGE")
        : MiniGitError(message, std::move(code))
    {
    }
};

/// 骨架期占位：接口已定、实现还没写。TODO 清空后本类可以删掉。
class NotImplementedError : public MiniGitError
{
public:
    explicit NotImplementedError(const std::string& message, std::string code = "E_NOT_IMPLEMENTED")
        : MiniGitError(message, std::move(code))
    {
    }
};

} // namespace minigit
