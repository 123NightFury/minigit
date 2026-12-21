// 统一异常体系：MiniGitError 为基类，派生出 7 类带稳定错误码的异常。

#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace minigit {

// 项目异常基类：what() 保存错误说明，code() 返回稳定错误码（如 E_PATH）。
class MiniGitError : public std::runtime_error {
public:

    // 把错误说明交给 std::runtime_error 保存，自己的错误码存入 code_。
    explicit MiniGitError(std::string message, std::string code = "E_MINIGIT")
        : std::runtime_error(std::move(message)), code_(std::move(code)) {}

    // 只读返回错误码，不抛异常。
    const std::string& code() const noexcept { return code_; }

private:
    std::string code_;
};

// 批量生成派生异常类：只提供不同的默认错误码，不新增成员。
#define MINIGIT_DECLARE_ERROR(CLASS, CODE)                                                         \
    class CLASS : public MiniGitError {                                                            \
    public:                                                                                        \
        explicit CLASS(const std::string& message, std::string code = CODE)                        \
            : MiniGitError(message, std::move(code)) {}                                            \
    };

MINIGIT_DECLARE_ERROR(PathError, "E_PATH")                        // 路径非法、不存在或越界
MINIGIT_DECLARE_ERROR(RepositoryError, "E_REPOSITORY")            // 仓库状态错误（未初始化、重复初始化等）
MINIGIT_DECLARE_ERROR(ObjectNotFoundError, "E_OBJECT_NOT_FOUND")  // 对象库中找不到指定对象
MINIGIT_DECLARE_ERROR(MergeConflictError, "E_MERGE_CONFLICT")     // 合并时两边修改同一文件
MINIGIT_DECLARE_ERROR(ParseError, "E_PARSE")                      // JSON 或数据格式非法
MINIGIT_DECLARE_ERROR(UsageError, "E_USAGE")                      // 命令行参数用法错误
MINIGIT_DECLARE_ERROR(NotImplementedError, "E_NOT_IMPLEMENTED")   // 功能尚未实现

#undef MINIGIT_DECLARE_ERROR

}
