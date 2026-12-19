#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <vector>

#include "ArgumentParser.hpp"
#include "Cli.hpp"
#include "Exceptions.hpp"

using minigit::ArgumentParser;
using minigit::CliOptions;
using minigit::ParsedArgs;
using minigit::UsageError;
using minigit::parseTokens;
using minigit::wantsVerbose;

namespace {

    bool verboseFlagFor(const std::vector<std::string>& tokens) {
        std::vector<std::string> argv{ "minigit" };
        for (const std::string& token : tokens) {
            argv.push_back(token);
        }
        std::vector<char*> raw;
        raw.reserve(argv.size());
        for (std::string& a : argv) {
            raw.push_back(const_cast<char*>(a.c_str()));
        }
        return wantsVerbose(static_cast<int>(raw.size()), raw.data());
    }

}  // namespace

// ============================ 子命令与别名 ============================

TEST_CASE("子命令名与位置参数", "[cli][parse]") {
    const CliOptions add = parseTokens({ "add", "src/main.cpp", "README.md" });
    CHECK(add.command == "add");
    REQUIRE(add.args.size() == 2);
    CHECK(add.args[0] == "src/main.cpp");
    CHECK(add.args[1] == "README.md");

    const CliOptions commit = parseTokens({ "commit", "-m", "first" });
    CHECK(commit.command == "commit");
    CHECK(commit.args.empty());
    CHECK(commit.message == "first");

    CHECK(parseTokens({ "init" }).command == "init");
    CHECK(parseTokens({ "log" }).command == "log");
    CHECK(parseTokens({ "merge", "dev" }).args == std::vector<std::string>{"dev"});
}

TEST_CASE("git 风格别名一律归一到长命令", "[cli][alias]") {
    CHECK(parseTokens({ "st" }).command == "status");
    CHECK(parseTokens({ "ci", "-m", "x" }).command == "commit");
    CHECK(parseTokens({ "br" }).command == "branch");
    CHECK(parseTokens({ "co", "dev" }).command == "checkout");
    CHECK(parseTokens({ "switch", "dev" }).command == "checkout");
    CHECK(parseTokens({ "st", "-a" }).command == "status");
}

TEST_CASE("空命令与帮助入口", "[cli][parse][help]") {
    CHECK(parseTokens({}).command.empty());
    CHECK(parseTokens({ "help" }).command == "help");
    CHECK(parseTokens({ "-h" }).help == true);
    CHECK(parseTokens({ "--help" }).help == true);
    CHECK(parseTokens({ "version" }).command == "version");
    CHECK(parseTokens({ "--version" }).command == "version");
}

// ============================ -m 的四种写法 ============================

TEST_CASE("--message 的六种等价写法", "[cli][message]") {
    const std::vector<std::vector<std::string>> forms = {
        { "commit", "-m", "提交说明" },
        { "commit", "--message", "提交说明" },
        { "commit", "--message=提交说明" },
        { "commit", "-m提交说明" },
        { "commit", "--msg", "提交说明" },
        { "commit", "--msg=提交说明" },
    };
    for (const std::vector<std::string>& tokens : forms) {
        INFO(tokens[1]);
        const CliOptions o = parseTokens(tokens);
        CHECK(o.command == "commit");
        CHECK(o.message == "提交说明");
    }
}

TEST_CASE("说明为空串合法，缺值要报错", "[cli][message][edge]") {
    CHECK_NOTHROW(parseTokens({ "commit", "-m", "" }));
    CHECK(parseTokens({ "commit", "-m", "" }).message.empty());
    CHECK(parseTokens({ "commit", "--message=" }).message.empty());

    CHECK_THROWS_AS(parseTokens({ "commit", "-m" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "commit", "--message" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "commit", "--author" }), UsageError);
}

TEST_CASE("--author 缺省 unknown", "[cli][author]") {
    CHECK(parseTokens({ "commit", "-m", "x" }).author == "unknown");
    CHECK(parseTokens({ "commit", "-m", "x", "--author", "A同学" }).author == "A同学");
    CHECK(parseTokens({ "commit", "--author=A同学", "-m", "x" }).author == "A同学");
    CHECK(parseTokens({ "commit", "-m", "x", "--author", "" }).author.empty());
}

// ============================ 开关 ============================

TEST_CASE("开关：分开写、捆绑写、重复写", "[cli][flag]") {
    const CliOptions spread = parseTokens({ "add", "-a", "-v" });
    CHECK(spread.all == true);
    CHECK(spread.verbose == true);

    const CliOptions glued = parseTokens({ "add", "-av", "a.txt" });
    CHECK(glued.all == true);
    CHECK(glued.verbose == true);
    REQUIRE(glued.args.size() == 1);
    CHECK(glued.args[0] == "a.txt");

    CHECK(parseTokens({ "add", "-vv", "a.txt" }).verbose == true);
    const CliOptions none = parseTokens({ "add", "a.txt" });
    CHECK(none.all == false);
    CHECK(none.verbose == false);
}

TEST_CASE("开关不接受值：-a=x 报错而不是静默吞掉", "[cli][flag][error]") {
    CHECK_THROWS_AS(parseTokens({ "add", "-a=x", "f" }), UsageError);
}

// ============================ 终止符 ============================

TEST_CASE("`--` 之后的 token 一律按位置参数处理", "[cli][dashdash]") {
    const CliOptions o = parseTokens({ "add", "--", "-m", "--help", "中文 名.txt" });
    CHECK(o.command == "add");
    CHECK(o.help == false);
    CHECK(o.verbose == false);
    REQUIRE(o.args.size() == 3);
    CHECK(o.args[0] == "-m");
    CHECK(o.args[1] == "--help");
    CHECK(o.args[2] == "中文 名.txt");
}

TEST_CASE("单个 `-` 按位置参数处理（stdin 惯例）", "[cli][dash]") {
    const CliOptions o = parseTokens({ "add", "-" });
    REQUIRE(o.args.size() == 1);
    CHECK(o.args[0] == "-");
}

// ============================ log -n ============================

TEST_CASE("log 的 -n / --max-count 取值", "[cli][limit]") {
    CHECK(parseTokens({ "log", "-n", "5" }).limit == 5u);
    CHECK(parseTokens({ "log", "--max-count", "5" }).limit == 5u);
    CHECK(parseTokens({ "log", "--max-count=7" }).limit == 7u);
    CHECK(parseTokens({ "log", "-n5" }).limit == 5u);
    CHECK(parseTokens({ "log" }).limit == 0u);              // 0 = 不限制
    CHECK(parseTokens({ "log", "-n", "0" }).limit == 0u);
    CHECK(parseTokens({ "log", "-n", "0007" }).limit == 7u);
}

TEST_CASE("-n 只接受非负整数", "[cli][limit][error]") {
    CHECK_THROWS_AS(parseTokens({ "log", "-n", "abc" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "log", "-n", "-1" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "log", "-n", "1.5" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "log", "-n", "" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "log", "-n", "9x" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "log", "-n" }), UsageError);
}

// ============================ 错误路径 ============================

TEST_CASE("未知选项抛 UsageError（退出码 2 的来源）", "[cli][error]") {
    CHECK_THROWS_AS(parseTokens({ "status", "--nope" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "status", "-Z" }), UsageError);
    CHECK_THROWS_AS(parseTokens({ "--graph-only" }), UsageError);
}

TEST_CASE("多余参数被原样保留（拦截点在 runCli）", "[cli][args]") {
    const CliOptions o = parseTokens({ "branch", "dev", "extra" });
    CHECK(o.command == "branch");
    REQUIRE(o.args.size() == 2);
    CHECK(o.args[1] == "extra");
}

TEST_CASE("选项夹在位置参数中间也能被认出来", "[cli][parse]") {
    const CliOptions o = parseTokens({ "commit", "a.txt", "-m", "说明", "b.txt" });
    CHECK(o.message == "说明");
    REQUIRE(o.args.size() == 2);
    CHECK(o.args[0] == "a.txt");
    CHECK(o.args[1] == "b.txt");
}

TEST_CASE("中文参数按 UTF-8 原样保留", "[cli][utf8]") {
    const std::string msg = "第一次提交：修复了「暂存区」的问题";
    const CliOptions o = parseTokens({ "commit", "-m", msg, "--author", "A同学" });
    CHECK(o.message == msg);
    CHECK(o.author == "A同学");
    CHECK(parseTokens({ "add", "src/主程序.cpp" }).args.at(0) == "src/主程序.cpp");
}

TEST_CASE("同一选项重复出现时后一次生效", "[cli][edge]") {
    CHECK(parseTokens({ "commit", "-m", "one", "-m", "two" }).message == "two");
}

// ============================ wantsVerbose ============================

TEST_CASE("wantsVerbose：main 靠它在写审计日志之前把级别降下来", "[cli][verbose]") {
    CHECK(verboseFlagFor({ "-v", "status" }) == true);
    CHECK(verboseFlagFor({ "status", "-v" }) == true);
    CHECK(verboseFlagFor({ "--verbose" }) == true);
    CHECK(verboseFlagFor({ "-av" }) == true);
    CHECK(verboseFlagFor({ "status" }) == false);
    CHECK(verboseFlagFor({}) == false);
    CHECK(verboseFlagFor({ "add", "--", "-v" }) == false);   // 终止符后的是文件名
    CHECK(verboseFlagFor({ "--bogus" }) == false);           // 非法参数不抛，交给 runCli
    CHECK(verboseFlagFor({ "log", "-n", "abc" }) == false);
}

// ============================ helpText ============================

TEST_CASE("帮助文本包含全部命令、别名与选项", "[cli][help][text]") {
    const std::string help = minigit::helpText();
    REQUIRE_FALSE(help.empty());
    for (const char* key : { "init", "status", "add", "commit", "log", "branch",
                            "checkout", "merge", "--message", "--author",
                            "--max-count", "--verbose", "--help", "--version" }) {
        INFO(key);
        CHECK(help.find(key) != std::string::npos);
    }
    for (const char* alias : { "st", "ci", "br", "co", "switch" }) {   // 别名必须写进帮助
        INFO(alias);
        CHECK(help.find(alias) != std::string::npos);
    }
    CHECK(help.find("--") != std::string::npos);
}

// ============================ ArgumentParser 自身 ============================

TEST_CASE("ParsedArgs：规范名/短名/别名取到同一个值", "[parser]") {
    ArgumentParser p;
    p.option("m", "message");
    p.flag("a", "all");
    p.alias("message", "", "msg");

    const ParsedArgs r = p.parse({ "-m", "v1", "--msg=v2", "--message", "v3", "-a" });
    CHECK(r.optionOr("message") == "v3");
    CHECK(r.optionOr("m") == "v3");
    CHECK(r.optionOr("msg") == "v3");
    CHECK(r.flag("all") == true);
    CHECK(r.count("message") == 3);      // 三种写法各计一次
    CHECK(r.count("a") == 1);
    CHECK(r.count("nope") == 0);         // 未注册的名字恒为 0
    CHECK(r.optionOr("nope", "fallback") == "fallback");
    CHECK(r.present("nope") == false);
}

TEST_CASE("ParsedArgs：位置参数保持出现顺序", "[parser]") {
    ArgumentParser p;
    p.option("m", "message");
    p.flag("v", "verbose");
    const ParsedArgs r = p.parse({ "one", "-v", "two", "-m", "x", "three" });
    CHECK(r.positional() == std::vector<std::string>{"one", "two", "three"});
    CHECK(r.optionOr("message") == "x");
    CHECK(r.flag("verbose") == true);
}

TEST_CASE("ArgumentParser：未注册项报错并带上原文", "[parser][error]") {
    ArgumentParser p;
    p.flag("v", "verbose");
    CHECK_THROWS_AS(p.parse({ "--unknown" }), UsageError);
    CHECK_THROWS_AS(p.parse({ "-z" }), UsageError);
    CHECK_THROWS_AS(p.alias("not_registered", "", "x"), UsageError);
    ArgumentParser broken;
    CHECK_THROWS_AS(broken.flag("", ""), UsageError);      // 长短名都给空
    CHECK_THROWS_AS(broken.option("", ""), UsageError);
}

TEST_CASE("ArgumentParser：只给短名时规范名退回短名", "[parser][edge]") {
    ArgumentParser p;
    p.flag("q", "");
    const ParsedArgs r = p.parse({ "-q" });
    CHECK(r.present("q") == true);
}