#include "Cli.hpp"

#include <cctype>
#include <exception>
#include <cstddef>
#include <string>
#include <vector>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <map>

#if !defined(_WIN32)
#include <sys/ioctl.h>       // TIOCGWINSZ：取终端列数，用来决定说明列截断宽度
#include <unistd.h>
#else
#include <io.h>
#include <windows.h>
#endif

#include "ArgumentParser.hpp"
#include "CommitGraph.hpp"
#include "Encoding.hpp"
#include "Exceptions.hpp"
#include "GraphRender.hpp"
#include "GraphViewer.hpp"
#include "Logger.hpp"
#include "Repository.hpp"

namespace minigit {
    namespace {

        /// 状态字母：与 git status 的两列语义保持一致的简化版（单列）。
        std::string statusMark(FileStatus status) {
            switch (status) {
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

        void printStatusEntries(const std::vector<StageEntry>& entries) {
            if (entries.empty()) {
                Logger::success("工作区干净，没有需要提交的改动");
                return;
            }
            Logger::plain(Logger::bold("状态") + "  " +
                Logger::dim("(A 新增 / M 修改 / D 删除 / ?? 未跟踪)"));
            for (const StageEntry& entry : entries) {
                Logger::plain("  " + statusMark(entry.status) + " " + entry.path);
            }
        }

        void printCommits(const std::vector<Commit>& commits, bool oneline = false) {
            if (commits.empty()) {
                Logger::info("还没有任何提交");
                return;
            }
            for (const Commit& commit : commits) {
                if (oneline) {
                    Logger::plain(Logger::cyan(commit.shortId()) + " " + commit.message);
                    continue;
                }
                Logger::plain(Logger::cyan(commit.shortId()) + "  " + Logger::dim(commit.branch) + "  " +
                    commit.message);
            }
        }

        bool graphColorsEnabled(const CliOptions& options) {
            // --no-color 永远赢；--color 永远赢过终端探测与 NO_COLOR。
            if (options.noColor)
                return false;
            if (options.forceColor)
                return true;
            const char* noColor = std::getenv("NO_COLOR");
            if (noColor != nullptr && *noColor != '\0')
                return false;
            return graphStdoutIsTty();
        }

        GraphCommit toGraphCommit(const Commit& commit) {
            GraphCommit node;
            node.id = commit.id;
            node.shortId = commit.shortId();
            node.message = commit.message;
            node.author = commit.author;
            node.timestamp = static_cast<long long>(commit.timestamp);
            if (!commit.parent.empty())
                node.parents.push_back(commit.parent);
            return node;
        }

        // 分支标签必须读"当前分支指针"（refs/heads/<名>），而不是提交对象生成时记下的
        // commit.branch：快进合并后 main 会指向一个当初在 fast 上生成的提交，用后者会画错标签。
        std::map<std::string, std::string> collectRefs(const Repository& repository) {
            std::map<std::string, std::string> refs;
            for (const std::string& branch : repository.listBranches()) {
                const std::string id = repository.branchCommitId(branch);
                if (!id.empty())
                    refs.emplace(branch, id);
            }
            return refs;
        }

        /// 终端可用列数。取不到（非终端、Windows 老终端、COLUMNS 未设）时按 100 保守估计。
        std::size_t terminalColumns() {
            const char* env = std::getenv("COLUMNS");
            if (env != nullptr && *env != '\0') {
                const long v = std::strtol(env, nullptr, 10);
                if (v >= 20 && v <= 10000)
                    return static_cast<std::size_t>(v);
            }
#if !defined(_WIN32)
            struct winsize ws {};
            if (::ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col >= 20)
                return ws.ws_col;
#endif
            return 100;
        }

        /// 图形列实际占用的显示宽度（含泳道与连接符），用来从终端宽度里扣掉。
        std::size_t graphColumnWidth(const GraphLayout& layout, const GraphRenderOptions& render) {
            GraphRenderOptions plain = render;
            plain.color = false;                      // 算宽度必须排除 ANSI 转义序列
            std::size_t width = 0;
            for (std::size_t row = 0; row < layout.rows.size(); ++row)
                width = std::max(width, graphDisplayWidth(renderGraphOnly(layout, plain, row)));
            return width;
        }

        /// log --graph 的完整执行路径：取数据 -> 构图 -> 排版 -> 交给查看器。
        /// 返回进程退出码（0 正常）。
        int printLogGraph(const Repository& repository, const CliOptions& options) {
            const std::vector<Commit> commits = repository.log(options.limit);
            if (commits.empty()) {
                Logger::info("还没有任何提交");
                return 0;
            }

            std::vector<GraphCommit> nodes;
            nodes.reserve(commits.size());
            for (const Commit& commit : commits)
                nodes.push_back(toGraphCommit(commit));

            const std::string current = repository.currentBranch();
            std::string headId;
            const auto head = repository.headCommit();
            if (head.has_value())
                headId = head->id;
            else
                headId = commits.front().id;      // 兜底：log 的第一条就是最新提交

            Graph graph = buildGraph(nodes, collectRefs(repository), current, headId);

            // -v 时把布局过程的提示（断链、被跳过的分支）打出来，方便定位数据问题。
            if (options.verbose) {
                for (const std::string& note : graph.notes)
                    Logger::debug("graph: " + note);
                Logger::debug("graph: commits=" + std::to_string(graph.commits.size()) +
                    " refs=" + std::to_string(graph.refs.size()));
            }

            // 非终端（管道、重定向、CI）时绝不进 TUI，否则会把转义序列灌进日志文件。
            const bool interactive = options.graph && graphStdoutIsTty() &&
                !options.noPager && graphTuiUsable();

            GraphRenderOptions render;
            render.color = graphColorsEnabled(options);
            render.unicode = graphUtf8Supported();     // 无 UTF-8 locale 时退回 * | \ /
            render.oneline = options.oneline;
            render.showRefs = true;
            render.showAuthor = !options.oneline;
            render.showDate = !options.oneline;
            render.now = static_cast<long long>(std::time(nullptr));

            const GraphLayout layout = layoutGraph(graph, options.limit);

            if (!interactive) {
                const std::size_t cols = terminalColumns();
                const std::size_t fixed = graphColumnWidth(layout, render) + 8 + 1 + 4;
                std::size_t refs_w = render.showRefs ? 24 : 0;      // "(HEAD -> main, dev)" 量级
                std::size_t meta_w = (render.showAuthor || render.showDate) ? 26 : 0;
                constexpr std::size_t kMinSubject = 8;              // 说明列至少留这么宽才有意义
                if (cols < fixed + refs_w + meta_w + kMinSubject) {
                    render.showAuthor = false;
                    render.showDate = false;
                    meta_w = 0;
                }
                if (cols < fixed + refs_w + kMinSubject) {
                    render.showRefs = false;
                    refs_w = 0;
                }
                render.subjectWidth = (cols > fixed + refs_w + meta_w)
                    ? (cols - fixed - refs_w - meta_w)
                    : kMinSubject;
            }

            return showGraph(graph, layout, render, interactive);
        }

        void printBranches(const Repository& repository) {
            const std::vector<std::string> branches = repository.listBranches();
            if (branches.empty()) {
                Logger::info("还没有任何分支（先执行一次 minigit commit）");
                return;
            }
            const std::string current = repository.currentBranch();
            for (const std::string& branch : branches) {
                const bool on = (branch == current);
                Logger::plain((on ? Logger::green("* ") : Logger::dim("  ")) +
                    (on ? Logger::bold(branch) : branch));
            }
        }

        void rejectExtraArgs(const CliOptions& options, const char* usage) {
            if (!options.args.empty())
                throw UsageError(std::string(usage) + " 不接受额外参数: " + options.args.front());
        }

        std::size_t parseLimit(const std::string& text) {
            if (text.empty())
                throw UsageError("--max-count/-n 需要非负整数，收到: 空字符串");
            std::size_t value = 0;
            for (const char ch : text) {
                if (std::isdigit(static_cast<unsigned char>(ch)) == 0)
                    throw UsageError("--max-count/-n 需要非负整数，收到: " + text);
                value = value * 10 + static_cast<std::size_t>(ch - '0');
                if (value > (1u << 30)) return static_cast<std::size_t>(-1);  // 足够大即视为不限制
            }
            return value;
        }

        /// 声明式注册本工具的全部开关与选项（取代原来散在 for 循环里的字符串比较）。
        /// 规范名一律取长名，所以 -m / --message / --msg 都归一到 "message"。
        ArgumentParser makeParser() {
            ArgumentParser parser;
            parser.flag("h", "help");
            parser.flag("a", "all");
            parser.flag("v", "verbose");
            parser.flag("", "version");
            parser.flag("g", "graph");
            parser.flag("", "oneline");
            parser.flag("", "no-pager");
            parser.flag("", "no-color");
            parser.flag("", "color");
            parser.option("m", "message");
            parser.option("", "author");
            parser.option("n", "max-count");
            parser.alias("message", "", "msg");
            parser.alias("max-count", "", "count");
            return parser;
        }

        /// 子命令别名：在解析阶段归一，runCli 只需判规范名。
        std::string canonicalCommand(const std::string& raw) {
            if (raw == "co" || raw == "switch") return "checkout";
            if (raw == "br") return "branch";
            if (raw == "st") return "status";
            if (raw == "ci") return "commit";
            return raw;
        }

        /// ParsedArgs -> CliOptions 的唯一一次转换。
        CliOptions toOptions(const ParsedArgs& parsed) {
            CliOptions options;
            options.author = parsed.optionOr("author", "unknown");
            options.message = parsed.optionOr("message");
            options.help = parsed.flag("help");
            options.all = parsed.flag("all");
            options.verbose = parsed.flag("verbose");
            // 只有命令行上真的出现过 -n 才校验取值，否则保持缺省 0（不限制）。
            options.limit = parsed.present("max-count")
                ? parseLimit(parsed.optionOr("max-count"))
                : static_cast<std::size_t>(0);
            // 任务二（B）新增字段映射。--color 与 --no-color 同时出现时后者的语义
            // 由下面 graphColorsEnabled() 统一裁决（这里只把两个布尔原样带出去）。
            options.graph = parsed.flag("graph");
            options.oneline = parsed.flag("oneline");
            options.noPager = parsed.flag("no-pager");
            options.noColor = parsed.flag("no-color");
            options.forceColor = parsed.flag("color");

            const std::vector<std::string>& positional = parsed.positional();
            std::size_t first_argument = 0;

            if (parsed.flag("version")) {
                options.command = "version";
            }
            else if (!positional.empty()) {
                options.command = canonicalCommand(positional.front());
                first_argument = 1;
            }

            for (std::size_t i = first_argument; i < positional.size(); ++i)
                options.args.push_back(positional[i]);

            return options;
        }

    }  // namespace

    std::string helpText() {
        return R"(minigit - 一个用 C++20 写的迷你 Git（课程大作业）

用法:
  minigit <命令> [参数...] [选项]

命令:
  init                     在当前目录初始化仓库（创建 .minigit/）
  status                   查看工作区与暂存区状态            (别名: st)
  add <文件>...            把文件加入暂存区
  add -a                   把工作区所有改动加入暂存区
  commit -m "说明"         提交暂存区内容                    (别名: ci)
  log                      查看提交历史（从新到旧）
  log --graph              以泳道图展示提交历史（GitKraken 风格，分支多时各占一列）
  branch                   列出全部分支，当前分支带 *        (别名: br)
  branch <分支名>          创建分支
  checkout <分支名>        切换分支                          (别名: co / switch)
  merge <分支名>           把指定分支合并到当前分支

选项:
  -m, --message <文本>     commit 的提交说明（必填；支持 --message=文本 与 -m文本 连写）
      --author <名字>      提交作者，缺省 unknown
  -a, --all                add 时表示全部文件
  -n, --max-count <N>      log 最多显示 N 条，0 或不填表示全部
  -g, --graph              log 时画提交图（GitKraken 风格泳道；非终端输出时自动降级为纯文本）
      --oneline            log 时每条提交压成一行
      --no-pager           log --graph 时不进交互分页器，一次性打印全部
      --no-color / --color 关闭 / 开启配色；管道与重定向会自动关闭
  -v, --verbose            打印调试日志（同时写进 .minigit/logs/minigit.log）
  -h, --help               显示本帮助
      --version            显示版本号
  --                       选项解析终止符，之后的内容一律按文件路径处理

示例:
  minigit init
  minigit add src/main.cpp
  minigit commit -m "第一次提交" --author "A同学"
  minigit branch
  minigit log -n 5
  minigit log --graph
  minigit log --graph --oneline -n 20
  minigit log --graph --no-pager | cat

提示:
  -a -v 可以合并成 -av；单个 "-" 以及 "--" 之后的 token 都按位置参数处理。
  log --graph 在终端里默认进入交互分页：上下键 / j k 逐行，PgUp PgDn / 空格 / b f 翻页，
  g G 跳首尾，鼠标滚轮可用，q / Esc 退出；输出被管道或重定向时自动改为一次性打印。
)";
    }

    CliOptions parseTokens(const std::vector<std::string>& tokens) {
        return toOptions(makeParser().parse(tokens));
    }

    CliOptions parseArgs(int argc, char** argv) {
        // GBK -> UTF-8 的转换收敛在 ArgumentParser::parse(argc, argv) 内部（它逐 token 调 toUtf8），
        // 这里不再重复处理，避免同一件事存在两套实现。
        return toOptions(makeParser().parse(argc, argv));
    }

    bool wantsVerbose(int argc, char** argv) {
        try {
            return makeParser().parse(argc, argv).flag("verbose");
        }
        catch (const std::exception&) {
            // 参数非法时这里不报错：runCli 会用同样的解析器再解析一次，
            // 由它抛出 UsageError，保证错误只从一个地方产生、退出码一致。
            return false;
        }
    }

    int runCli(int argc, char** argv) {
        const CliOptions options = parseArgs(argc, argv);

        if (options.verbose) {
            Logger::setLevel(LogLevel::Debug);
        }

        if (options.help || options.command == "help" || options.command.empty()) {
            Logger::plain(helpText());
            return 0;
        }

        if (options.command == "version") {
            Logger::plain(std::string("minigit ") + MINIGIT_VERSION);
            return 0;
        }

        Repository repository;

        if (options.command == "init") {
            rejectExtraArgs(options, "init");
            repository.init();
            return 0;
        }

        if (options.command == "status") {
            rejectExtraArgs(options, "status");
            printStatusEntries(repository.status());
            return 0;
        }

        if (options.command == "add") {
            if (options.all) {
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

        if (options.command == "commit") {
            if (options.message.empty()) {
                throw UsageError("commit 需要 -m \"提交说明\"");
            }
            repository.commit(options.message, options.author);

            const auto head = repository.headCommit();
            if (head.has_value()) {
                Logger::success("[" + repository.currentBranch() + " " + head->shortId() + "] " +
                    head->message);
            }
            return 0;
        }

        if (options.command == "log") {
            rejectExtraArgs(options, "log");
            if (options.graph)
                return printLogGraph(repository, options);
            printCommits(repository.log(options.limit), options.oneline);
            return 0;
        }

        if (options.command == "branch") {
            if (options.args.empty()) {
                printBranches(repository);
                return 0;
            }
            if (options.args.size() > 1)
                throw UsageError("branch 只接受一个分支名，多余的参数: " + options.args[1]);
            repository.createBranch(options.args.front());
            Logger::success("已创建分支: " + options.args.front());
            return 0;
        }

        if (options.command == "checkout") {
            if (options.args.empty()) {
                throw UsageError("用法: minigit checkout <分支名>");
            }
            if (options.args.size() > 1)
                throw UsageError("checkout 只接受一个分支名，多余的参数: " + options.args[1]);
            repository.checkout(options.args.front());
            Logger::success("已切换到分支: " + options.args.front());
            return 0;
        }

        if (options.command == "merge") {
            if (options.args.empty()) {
                throw UsageError("用法: minigit merge <分支名>");
            }
            if (options.args.size() > 1)
                throw UsageError("merge 只接受一个分支名，多余的参数: " + options.args[1]);
            repository.merge(options.args.front());
            Logger::success("已合并分支: " + options.args.front());
            return 0;
        }

        throw UsageError("未知命令: " + options.command);
    }

}  // namespace minigit