#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "Logger.hpp"
#include "TempDir.hpp"

using minigit::LogLevel;
using minigit::Logger;

namespace {

    /// 每条用例进出时复位全局状态：Logger 是进程级单例，不复位会让用例互相污染。
    struct Guard {
        explicit Guard(LogLevel lv = LogLevel::Info) {
            Logger::closeFileLogging();
            Logger::setLevel(lv);
            Logger::setColorEnabled(true);   // 显式指定，避免 CI 里 isatty 结果不定
        }
        ~Guard() {
            Logger::closeFileLogging();
            Logger::setLevel(LogLevel::Info);
        }
    };

    std::string slurp(const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    int countOccurrences(const std::string& hay, const std::string& needle) {
        int n = 0;
        for (std::size_t pos = hay.find(needle); pos != std::string::npos; pos = hay.find(needle, pos + needle.size())) {
            ++n;
        }
        return n;
    }

    bool containsAnsi(const std::string& text) {
        return text.find('\033') != std::string::npos;
    }

}  // namespace

TEST_CASE("默认 Info 级别下 debug 记录既不打印也不落盘", "[logger][level]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-level");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));

    Logger::debug("这条不该出现");
    Logger::info("这条该出现");

    const std::string content = slurp(file);
    CHECK(content.find("这条不该出现") == std::string::npos);
    CHECK(content.find("这条该出现") != std::string::npos);
    CHECK(Logger::fileLineCount() == 1);
}

TEST_CASE("-v 把级别降到 Debug 后 exec 审计行才落盘", "[logger][level][task4]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-audit");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));

    Logger::debug("exec: minigit status");
    CHECK(Logger::fileLineCount() == 0);   // 此刻仍是 Info，被门限挡住

    Logger::setLevel(LogLevel::Debug);
    Logger::debug("exec: minigit -v status");

    const std::string content = slurp(file);
    CHECK(content.find("exec: minigit -v status") != std::string::npos);
    CHECK(content.find("exec: minigit status") == std::string::npos);
    CHECK(countOccurrences(content, "[DEBUG]") == 1);
}

TEST_CASE("级别前缀与时间戳格式：文件每行都带 [LEVEL]", "[logger][format]") {
    Guard guard(LogLevel::Debug);
    const minigit_test::TempDir tmp("mg-log-fmt");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));

    Logger::info("一条信息");
    Logger::warn("一条警告");
    Logger::error("一条错误");
    Logger::debug("一条调试");

    const std::string content = slurp(file);
    CHECK(countOccurrences(content, "[INFO ] 一条信息") == 1);
    CHECK(countOccurrences(content, "[WARN ] 一条警告") == 1);
    CHECK(countOccurrences(content, "[ERROR] 一条错误") == 1);
    CHECK(countOccurrences(content, "[DEBUG] 一条调试") == 1);
    CHECK(content.find_first_of("0123456789") != std::string::npos);
    CHECK(countOccurrences(content, ".minigit") == 0);
}

TEST_CASE("日志文件里绝不允许出现 ANSI 转义", "[logger][ansi][task4]") {
    Guard guard(LogLevel::Debug);
    Logger::setColorEnabled(true);           // 强制终端上色，制造"最容易污染"的场景
    const minigit_test::TempDir tmp("mg-log-ansi");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));

    Logger::error(Logger::red("带颜色的错误"));   // 终端会看到转义，文件必须没有
    Logger::success(Logger::green("带颜色的成功"));
    Logger::plain(Logger::bold("带颜色的正文"));

    const std::string content = slurp(file);
    REQUIRE_FALSE(content.empty());
    CHECK_FALSE(containsAnsi(content));
    CHECK(content.find("带颜色的错误") != std::string::npos);
    CHECK(content.find("带颜色的成功") != std::string::npos);
    CHECK(content.find("带颜色的正文") == std::string::npos);
}

TEST_CASE("关闭颜色时着色函数原样返回文本", "[logger][ansi]") {
    Guard guard;
    Logger::setColorEnabled(false);
    CHECK(Logger::red("错误") == "错误");
    CHECK(Logger::green("ok") == "ok");
    CHECK(Logger::dim("  ") == "  ");
    CHECK(Logger::bold("状态") == "状态");
    CHECK_FALSE(containsAnsi(Logger::cyan(Logger::bold("嵌套"))));

    Logger::setColorEnabled(true);
    CHECK(containsAnsi(Logger::red("错误")));
    CHECK(Logger::red("") == "");   // 空串不该被包上一对转义码
}

TEST_CASE("重复挂载同一文件不会导致一条日志写两遍", "[logger][idempotent][task4]") {
    Guard guard(LogLevel::Debug);
    const minigit_test::TempDir tmp("mg-log-dup");
    const auto file = tmp.path() / "minigit.log";

    REQUIRE(Logger::enableFileLogging(file.string()));
    REQUIRE(Logger::enableFileLogging(file.string()));
    REQUIRE(Logger::enableFileLogging(file.string()));

    Logger::info("只写一次");
    CHECK(Logger::fileLineCount() == 1);
    CHECK(countOccurrences(slurp(file), "只写一次") == 1);
    CHECK(Logger::fileLoggingPath() == file.string());
}

TEST_CASE("换文件重新挂载：日志转移到新路径", "[logger][idempotent]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-switch");
    const auto first = tmp.path() / "a.log";
    const auto second = tmp.path() / "b.log";

    REQUIRE(Logger::enableFileLogging(first.string()));
    Logger::info("写进 a");
    REQUIRE(Logger::enableFileLogging(second.string()));   // 路径变了 -> 重新挂载
    Logger::info("写进 b");

    CHECK(countOccurrences(slurp(first), "写进 a") == 1);
    CHECK(slurp(first).find("写进 b") == std::string::npos);
    CHECK(countOccurrences(slurp(second), "写进 b") == 1);
    CHECK(Logger::fileLineCount() == 1);   // 计数随挂载点重置
}

TEST_CASE("挂载失败只返回 false，不影响终端输出与业务", "[logger][error][task4]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-bad");

    // 目标本身是个目录 -> 打不开
    CHECK_FALSE(Logger::enableFileLogging(tmp.path().string()));
    CHECK_FALSE(Logger::fileLoggingEnabled());

    // 空串
    CHECK_FALSE(Logger::enableFileLogging(""));

    // 未挂载时写日志不许崩
    Logger::info("没有文件 sink 也要能跑");
    Logger::error("错误也要能跑");
    CHECK(Logger::fileLineCount() == 0);

    // 父目录不存在时自动创建（Repository::init 之前也可能先挂）
    const auto deep = tmp.path() / ".minigit" / "logs" / "minigit.log";
    REQUIRE(Logger::enableFileLogging(deep.string()));
    Logger::info("深层目录自动创建");
    CHECK(std::filesystem::exists(deep));
}

TEST_CASE("closeFileLogging 之后不再落盘", "[logger][file]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-close");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));
    Logger::info("挂载前");
    REQUIRE(Logger::fileLineCount() == 1);

    Logger::closeFileLogging();
    CHECK_FALSE(Logger::fileLoggingEnabled());
    CHECK(Logger::fileLoggingPath().empty());

    Logger::info("关闭后");
    CHECK(countOccurrences(slurp(file), "关闭后") == 0);
    CHECK(countOccurrences(slurp(file), "挂载前") == 1);
}

TEST_CASE("多行消息的每一行都补齐前缀", "[logger][format]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-multi");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));

    Logger::error("第一行\n第二行\n第三行");
    const std::string content = slurp(file);
    CHECK(countOccurrences(content, "[ERROR] 第一行") == 1);
    CHECK(countOccurrences(content, "[ERROR] 第二行") == 1);
    CHECK(countOccurrences(content, "[ERROR] 第三行") == 1);
    CHECK(Logger::fileLineCount() == 3);
    // 行尾统一 LF，不带 CR（Windows 下 binary 模式已处理）
    CHECK(content.find('\r') == std::string::npos);
}

TEST_CASE("追加模式：第二次挂载同一文件不会清空历史", "[logger][file]") {
    Guard guard;
    const minigit_test::TempDir tmp("mg-log-append");
    const auto file = tmp.path() / "minigit.log";

    REQUIRE(Logger::enableFileLogging(file.string()));
    Logger::info("第一次运行");
    Logger::closeFileLogging();

    REQUIRE(Logger::enableFileLogging(file.string()));
    Logger::info("第二次运行");

    const std::string content = slurp(file);
    CHECK(content.find("第一次运行") != std::string::npos);
    CHECK(content.find("第二次运行") != std::string::npos);
}

TEST_CASE("多线程并发写入：行数不丢、不出现交错", "[logger][thread][task4]") {
    Guard guard(LogLevel::Debug);
    const minigit_test::TempDir tmp("mg-log-thread");
    const auto file = tmp.path() / "minigit.log";
    REQUIRE(Logger::enableFileLogging(file.string()));

    constexpr int kThreads = 4;
    constexpr int kEach = 25;
    std::vector<std::thread> pool;
    pool.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        pool.emplace_back([t]() {
            for (int i = 0; i < kEach; ++i) {
                Logger::info("thread" + std::to_string(t) + "-msg" + std::to_string(i));
            }
            });
    }
    for (auto& th : pool) {
        th.join();
    }

    CHECK(Logger::fileLineCount() == static_cast<unsigned long long>(kThreads * kEach));
    const std::string content = slurp(file);
    // 每条消息必须完整成行：若写文件没有加锁，会出现前缀与正文被拆开的碎行
    CHECK(countOccurrences(content, "] thread0-msg0") == 1);
    CHECK(countOccurrences(content, "] thread3-msg24") == 1);
    int lines = 0;
    for (char c : content) {
        if (c == '\n') {
            ++lines;
        }
    }
    CHECK(lines == kThreads * kEach);
}