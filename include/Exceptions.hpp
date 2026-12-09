// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义全项目统一的异常基类与派生异常（错误处理契约） ｜ 人工修改：待补充
// ==========================================
#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace minigit {

/// 所有 minigit 异常的基类。
/// 【契约】底层只 throw 本文件的异常类型，CLI 只 catch 本文件的异常类型，
/// 于是 A 改底层实现时，B 的 catch 分支永远不用改。
class MiniGitError : public std::runtime_error {
public:
    explicit MiniGitError(std::string message, std::string code = "E_MINIGIT")
        : std::runtime_error(std::move(message)), code_(std::move(code)) {}

    /// 稳定错误码，供测试断言与日志检索（见 docs/contract.md）
    const std::string& code() const noexcept { return code_; }

private:
    std::string code_;
};

/// 派生异常统一写法：只有默认错误码不同，剩余全部继承基类。
#define MINIGIT_DECLARE_ERROR(CLASS, CODE)                                                         \
    class CLASS : public MiniGitError {                                                            \
    public:                                                                                        \
        explicit CLASS(const std::string& message, std::string code = CODE)                        \
            : MiniGitError(message, std::move(code)) {}                                            \
    };

MINIGIT_DECLARE_ERROR(PathError, "E_PATH")                        // 路径越界/非法/不存在
MINIGIT_DECLARE_ERROR(RepositoryError, "E_REPOSITORY")            // 未 init、重复 init 等
MINIGIT_DECLARE_ERROR(ObjectNotFoundError, "E_OBJECT_NOT_FOUND")  // 对象或哈希不存在
MINIGIT_DECLARE_ERROR(MergeConflictError, "E_MERGE_CONFLICT")     // 合并冲突
MINIGIT_DECLARE_ERROR(ParseError, "E_PARSE")                      // JSON/数据格式错误
MINIGIT_DECLARE_ERROR(UsageError, "E_USAGE")                      // 命令行用法错误
MINIGIT_DECLARE_ERROR(NotImplementedError, "E_NOT_IMPLEMENTED")   // 骨架期占位

#undef MINIGIT_DECLARE_ERROR

}  // namespace minigit
