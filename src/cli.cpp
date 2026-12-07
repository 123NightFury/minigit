// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现命令行参数解析、子命令分发与结果表格打印（B 负责继续扩展）
// 人工修改：待补充
// ==========================================

#include "Cli.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "Encoding.hpp"
#include "Exceptions.hpp"
#include "Logger.hpp"
#include "Repository.hpp"

namespace minigit
{
namespace
{

/// 状态字母：与 git status 的两列语义保持一致的简化版（单列）。
std::string statusMark(FileStatus status)
{
    switch (status)
    {
    case FileStatus::Untracked:
        return Logger::red("??");
    case FileStatus::Staged:
        return Logger::green("A ");
    case FileStatus::Unmodified:
        return Logger::dim("  ");
    case FileStatus::Modified:
        return Logger::yellow("M ");
    case FileStatus::Deleted:
        return Logger::red("D ");
    }
    return "??";
}

void printStatusEntries(const std::vector<StageEntry>& entries)
{
    if (entries.empty())
    {
        Logger::success("工作区干净，没有需要提交的改动");
        return;
    }
    Logger::plain(Logger::bold("状态") + "  " + Logger::dim("(A 新增 / M 修改 / D 删除 / ?? 未跟踪)"));
    for (const StageEntry& entry : entries) {
        Logger::plain("  " + statusMark(entry.status) + " " + entry.path);
    }
}

void printCommits(const std::vector<Commit>& commits)
{
    if (commits.empty())
    {
        Logger::info("还没有任何提交");
        return;
    }
    for (const Commit& commit : commits)
    {
        Logger::plain(Logger::cyan(commit.shortId()) + "  " + Logger::dim(commit.branch) + "  " +
                      commit.message);
    }
}

} // namespace

std::string helpText()
{
    return R"(minigit - 一个用 C++20 写的迷你 Git（课程大作业）

用法:
  minigit <命令> [参数...] [选项]

命令:
  init                     在当前目录初始化仓库（创建 .minigit/）
  status                   查看工作区与暂存区状态
  add <文件>...            把文件加入暂存区
  add -a                   把工作区所有改动加入暂存区
  commit -m "说明"         提交暂存区内容
  log                      查看提交历史（从新到旧）
  branch <分支名>          创建分支
  checkout <分支名>        切换分支
  merge <分支名>           把指定分支合并到当前分支

选项:
  -m, --message <文本>     commit 的提交说明（必填）
      --author <名字>      提交作者，缺省 unknown
  -a, --all                add 时表示全部文件
  -v, --verbose            打印调试日志
  -h, --help               显示本帮助
      --version            显示版本号

示例:
  minigit init
  minigit add src/main.cpp
  minigit commit -m "第一次提交" --author "A同学"
  minigit log
)";
}

CliOptions parseArgs(int argc, char** argv)
{
    CliOptions options;
    options.author = "unknown";

    for (int i = 1; i < argc; ++i)
    {
        // Windows 传进来的参数是 GBK 编码，先转成 UTF-8 再进业务逻辑，
        // 否则中文提交说明会让 JSON 序列化直接抛异常。
        const std::string argument = toUtf8(argv[i]);

        auto takeValue = [&i, argc, argv](const char* option_name) -> std::string {
            if (i + 1 >= argc) {
                throw UsageError(std::string(option_name) + " 后面缺少参数值");
            }
            return toUtf8(argv[++i]);
        };

        if (argument == "-h" || argument == "--help") {
            options.help = true;
        }
        else if (argument == "-a" || argument == "--all") {
            options.all = true;
        }
        else if (argument == "-v" || argument == "--verbose") {
            options.verbose = true;
        }
        else if (argument == "-m" || argument == "--message") {
            options.message = takeValue("-m/--message");
        }
        else if (argument == "--author") {
            options.author = takeValue("--author");
        }
        else if (argument == "--version") {
            options.command = "version";
        }
        else if (argument.size() > 1 && argument[0] == '-') {
            throw UsageError("未知选项: " + argument);
        }
        else if (options.command.empty()) {
            options.command = argument;
        }
        else {
            options.args.push_back(argument);
        }
    }

    return options;
}

int runCli(int argc, char** argv)
{
    const CliOptions options = parseArgs(argc, argv);

    if (options.verbose) {
        Logger::setLevel(LogLevel::Debug);
    }

    if (options.help || options.command == "help" || options.command.empty())
    {
        Logger::plain(helpText());
        return 0;
    }

    if (options.command == "version" || options.command == "--version")
    {
        Logger::plain("minigit 0.1.0");
        return 0;
    }

    Repository repository;

    if (options.command == "init")
    {
        repository.init();
        return 0;
    }

    if (options.command == "status")
    {
        printStatusEntries(repository.status());
        return 0;
    }

    if (options.command == "add")
    {
        if (options.all)
        {
            repository.addAll();
            Logger::success("已把所有改动加入暂存区");
            return 0;
        }
        if (options.args.empty()) {
            throw UsageError("add 需要至少一个文件路径，或者用 add -a 添加全部");
        }
        for (const std::string& file : options.args) {
            repository.add(file);
        }
        Logger::success("已加入暂存区: " + std::to_string(options.args.size()) + " 个文件");
        return 0;
    }

    if (options.command == "commit")
    {
        if (options.message.empty()) {
            throw UsageError("commit 需要 -m \"提交说明\"");
        }
        repository.commit(options.message, options.author);

        // 提交成功摘要（B 可以按自己的审美再改格式）
        const auto head = repository.headCommit();
        if (head.has_value()) {
            Logger::success("[" + repository.currentBranch() + " " + head->shortId() + "] " +
                            head->message);
        }
        return 0;
    }

    if (options.command == "log")
    {
        printCommits(repository.log());
        return 0;
    }

    if (options.command == "branch")
    {
        if (options.args.empty()) {
            throw UsageError("用法: minigit branch <分支名>（列出分支的功能待 A 补 Repository::listBranches）");
        }
        repository.createBranch(options.args.front());
        Logger::success("已创建分支: " + options.args.front());
        return 0;
    }

    if (options.command == "checkout")
    {
        if (options.args.empty()) {
            throw UsageError("用法: minigit checkout <分支名>");
        }
        repository.checkout(options.args.front());
        Logger::success("已切换到分支: " + options.args.front());
        return 0;
    }

    if (options.command == "merge")
    {
        if (options.args.empty()) {
            throw UsageError("用法: minigit merge <分支名>");
        }
        repository.merge(options.args.front());
        Logger::success("已合并分支: " + options.args.front());
        return 0;
    }

    throw UsageError("未知命令: " + options.command);
}

} // namespace minigit
