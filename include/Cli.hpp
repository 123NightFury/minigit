#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace minigit {

#ifndef MINIGIT_VERSION
#define MINIGIT_VERSION "0.1.0"
#endif

    struct CliOptions {
        std::string command;                  ///< 子命令名：init/status/add/commit/log/branch/checkout/merge
        std::vector<std::string> args;        ///< 子命令之后的位置参数（如 add 的多个文件路径）
        std::string message;                  ///< commit 说明（-m / --message）
        std::string author = "unknown";       ///< 提交作者（--author），与 A 的缺省值保持一致
        bool all = false;                     ///< -a / --all
        bool verbose = false;                 ///< -v / --verbose，会把 Logger 级别降到 Debug
        bool help = false;                    ///< -h / --help / help
        std::size_t limit = 0;                ///< B 新增：-n / --max-count，0 表示不限制（交给 Repository::log 处理）
        bool graph = false;                   ///< B 任务二新增：-g / --graph，log 时画泳道图
        bool oneline = false;                 ///< B 任务二新增：--oneline，log 时每条提交只占一行
        bool noPager = false;                 ///< B 任务二新增：--no-pager，log --graph 时不进交互分页器
        bool noColor = false;                 ///< B 任务二新增：--no-color 关闭配色
        bool forceColor = false;              ///< B 任务二新增：--color 强制上色（管道/重定向也上色，便于录屏）
    };

    /// 帮助文本（A 的 main.cpp 在捕获 UsageError 后也会打印它，因此必须是自由函数）。
    std::string helpText();

    /// 内部委托 ArgumentParser 完成解析，并统一把 Windows 的 GBK 参数转成 UTF-8。
    CliOptions parseArgs(int argc, char** argv);

    /// 单元测试走这个入口即可验证别名/捆绑/等号形式，不必造 argv。
    CliOptions parseTokens(const std::vector<std::string>& tokens);

    bool wantsVerbose(int argc, char** argv);

    int runCli(int argc, char** argv);

}  // namespace minigit