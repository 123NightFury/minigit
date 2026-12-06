// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义命令行解析结果与 CLI 入口（B 负责实现 cli.cpp）
// 人工修改：待补充
// ==========================================
#pragma once

#include <string>
#include <vector>

namespace minigit
{

/// `minigit <command> [args...] [options]` 解析后的结果。
struct CliOptions
{
    std::string command;            ///< init/status/add/commit/log/branch/checkout/merge/help/version
    std::vector<std::string> args;  ///< 位置参数，如 add 的文件名、branch 的分支名
    std::string message;            ///< -m/--message
    std::string author;             ///< --author，缺省 "unknown"
    bool help = false;              ///< -h/--help
    bool all = false;               ///< -a/--all
    bool verbose = false;           ///< -v/--verbose（打开 Debug 日志）
};

/// 解析 argv；非法用法抛 UsageError。
CliOptions parseArgs(int argc, char** argv);

/// CLI 主流程，返回进程退出码：0 成功 / 1 业务错误 / 2 用法错误。
/// 内部不吞异常，交给 main.cpp 的全局 try-catch 统一染色输出。
int runCli(int argc, char** argv);

/// 帮助文本（多行）。
std::string helpText();

} // namespace minigit
