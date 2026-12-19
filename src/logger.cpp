#include "Logger.hpp"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

#ifndef _WIN32
#include <unistd.h>
#else
#include <io.h>
#ifndef isatty
#define isatty _isatty
#endif
#endif

namespace minigit {
    namespace {

        // ---------------- ANSI 常量：只在终端侧使用 ----------------
        constexpr const char* kReset = "\033[0m";
        constexpr const char* kRed = "\033[31m";
        constexpr const char* kGreen = "\033[32m";
        constexpr const char* kYellow = "\033[33m";
        constexpr const char* kBlue = "\033[34m";
        constexpr const char* kMagenta = "\033[35m";
        constexpr const char* kCyan = "\033[36m";
        constexpr const char* kDim = "\033[2m";
        constexpr const char* kBold = "\033[1m";

        struct State {
            std::mutex mtx;
            LogLevel level = LogLevel::Info;
            int color_override = -1;   // -1 自动判定 / 0 强制关 / 1 强制开
            std::string file_path;
            std::ofstream file;
            unsigned long long file_lines = 0;
        };

        /// 函数内 static（Meyers singleton）：Logger 会被其它翻译文件的全局对象
        /// 构造期调用，放函数里可以彻底躲开静态初始化顺序问题。
        State& state() {
            static State s;
            return s;
        }

        bool truthy(const char* value) {
            return value != nullptr && *value != '\0' && std::string(value) != "0";
        }

        /// 环境自动判定：NO_COLOR 存在 / TERM=dumb / stdout 不是终端 -> 不上色。
        bool detectColor() {
            if (std::getenv("NO_COLOR") != nullptr) {
                return false;
            }
            const char* term = std::getenv("TERM");
            if (term != nullptr && std::string(term) == "dumb") {
                return false;
            }
            if (truthy(std::getenv("MINIGIT_FORCE_COLOR"))) {
                return true;
            }
            return isatty(1) != 0;
        }

        std::string paint(const char* code, const std::string& text) {
            State& s = state();
            const bool on = (s.color_override < 0) ? detectColor() : (s.color_override == 1);
            if (!on || text.empty()) {
                return text;
            }
            return std::string(code) + text + kReset;
        }

        std::string stripAnsi(const std::string& text) {
            if (text.find('\033') == std::string::npos) {
                return text;
            }
            std::string out;
            out.reserve(text.size());
            std::size_t i = 0;
            while (i < text.size()) {
                if (static_cast<unsigned char>(text[i]) == 0x1B) {
                    if (i + 1 < text.size() && text[i + 1] == '[') {
                        std::size_t j = i + 2;
                        while (j < text.size() &&
                            (static_cast<unsigned char>(text[j]) < 0x40 ||
                                static_cast<unsigned char>(text[j]) > 0x7E)) {
                            ++j;
                        }
                        i = (j < text.size()) ? j + 1 : j;
                    }
                    else {
                        ++i;
                    }
                    continue;
                }
                out.push_back(text[i]);
                ++i;
            }
            return out;
        }

        /// 已经带色的文本不再包第二层颜色（否则终端上看到 [32m[32m... 双重转义）。
        std::string paintIfPlain(const char* code, const std::string& text) {
            return (text.find('\033') != std::string::npos) ? text : paint(code, text);
        }

        const char* tagOf(LogLevel level) {
            switch (level) {
            case LogLevel::Trace: return "TRACE";
            case LogLevel::Debug: return "DEBUG";
            case LogLevel::Info:  return "INFO ";
            case LogLevel::Warn:  return "WARN ";
            case LogLevel::Error: return "ERROR";
            }
            return "INFO ";
        }

        bool reaches(const State& s, LogLevel level) {
            return static_cast<int>(level) >= static_cast<int>(s.level);
        }

        std::string stamp() {
            const std::time_t now = std::time(nullptr);
            std::tm tm_buf{};
#if defined(_WIN32)
            localtime_s(&tm_buf, &now);
#else
            localtime_r(&now, &tm_buf);
#endif
            char head[20];
            std::strftime(head, sizeof(head), "%Y-%m-%d %H:%M:%S", &tm_buf);
            const long long ms = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count() % 1000);
            char tail[8];
            std::snprintf(tail, sizeof(tail), ".%03lld", ms < 0 ? 0LL : ms);
            return std::string(head) + tail;
        }

        void emitFile(State& s, LogLevel level, const std::string& raw_message) {
            if (!s.file.is_open() || !reaches(s, level)) {
                return;
            }
            const std::string message = stripAnsi(raw_message);
            const std::string prefix = stamp() + " [" + tagOf(level) + "] ";
            std::size_t start = 0;
            while (start <= message.size()) {
                const std::size_t nl = message.find('\n', start);
                const std::string line = (nl == std::string::npos)
                    ? message.substr(start)
                    : message.substr(start, nl - start);
                s.file << prefix << line << '\n';
                ++s.file_lines;
                if (nl == std::string::npos) {
                    break;
                }
                start = nl + 1;
            }
            s.file.flush();   // 立刻落盘：进程被 kill 也不丢已经写过的日志
        }

        void emitConsole(State& s, LogLevel level, const std::string& message) {
            if (!reaches(s, level)) {
                return;
            }
            std::ostream& out = (level == LogLevel::Error) ? std::cerr : std::cout;
            switch (level) {
            case LogLevel::Error:
                out << paint(kRed, std::string("错误: ")) << message << '\n';
                break;
            case LogLevel::Warn:
                out << paint(kYellow, std::string("警告: ")) << message << '\n';
                break;
            case LogLevel::Info:
                out << message << '\n';
                break;
            case LogLevel::Debug:
                out << paint(kDim, std::string("[debug] ")) << message << '\n';
                break;
            case LogLevel::Trace:
                out << paint(kDim, std::string("[trace] ")) << message << '\n';
                break;
            }
            out.flush();
        }

        void logAt(LogLevel level, const std::string& message) {
            State& s = state();
            std::lock_guard<std::mutex> lock(s.mtx);
            emitConsole(s, level, message);
            emitFile(s, level, message);
        }

    }  // namespace

    // ==================== 着色 ====================

    std::string Logger::red(const std::string& text) { return paint(kRed, text); }
    std::string Logger::green(const std::string& text) { return paint(kGreen, text); }
    std::string Logger::yellow(const std::string& text) { return paint(kYellow, text); }
    std::string Logger::blue(const std::string& text) { return paint(kBlue, text); }
    std::string Logger::magenta(const std::string& text) { return paint(kMagenta, text); }
    std::string Logger::cyan(const std::string& text) { return paint(kCyan, text); }
    std::string Logger::dim(const std::string& text) { return paint(kDim, text); }
    std::string Logger::bold(const std::string& text) { return paint(kBold, text); }

    // ==================== 输出 ====================

    void Logger::plain(const std::string& text) {
        std::lock_guard<std::mutex> lock(state().mtx);
        std::cout << text << '\n';
        std::cout.flush();
        // 界面正文（status 列表、帮助文本）不进日志文件，否则日志会被淹没。
    }

    void Logger::success(const std::string& text) {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        emitConsole(s, LogLevel::Info, paintIfPlain(kGreen, text));
        emitFile(s, LogLevel::Info, text);
    }

    void Logger::info(const std::string& text) { logAt(LogLevel::Info, text); }
    void Logger::debug(const std::string& text) { logAt(LogLevel::Debug, text); }
    void Logger::warn(const std::string& text) { logAt(LogLevel::Warn, text); }
    void Logger::error(const std::string& text) { logAt(LogLevel::Error, text); }
    void Logger::trace(const std::string& text) { logAt(LogLevel::Trace, text); }

    // ==================== 级别与颜色 ====================

    void Logger::setLevel(LogLevel level) {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        s.level = level;
    }

    LogLevel Logger::level() {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        return s.level;
    }

    bool Logger::enabled(LogLevel level) {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        return reaches(s, level);
    }

    bool Logger::colorEnabled() {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        return (s.color_override < 0) ? detectColor() : (s.color_override == 1);
    }

    void Logger::setColorEnabled(bool on) {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        s.color_override = on ? 1 : 0;
    }

    // ==================== 任务四：文件 sink ====================

    bool Logger::enableFileLogging(const std::string& path) {
        if (path.empty()) {
            return false;
        }
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);

        if (s.file.is_open() && s.file_path == path) {
            return true;
        }

        std::error_code ec;
        const std::filesystem::path target(path);
        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path(), ec);
        }

        // binary 模式：Windows 下不会把 '\n' 变成 "\r\n"。
        // 日志文件在仓库里，混进 CRLF 会让后续 diff 满屏红色。
        std::ofstream out(path, std::ios::app | std::ios::binary);
        if (!out.is_open()) {
            return false;   // 权限不足 / 目标是目录 / 磁盘满：只影响日志，不影响业务
        }
        s.file.close();
        s.file = std::move(out);
        s.file_path = path;
        s.file_lines = 0;
        return true;
    }

    bool Logger::fileLoggingEnabled() {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        return s.file.is_open();
    }

    std::string Logger::fileLoggingPath() {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        return s.file_path;
    }

    void Logger::closeFileLogging() {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        if (s.file.is_open()) {
            s.file.flush();
            s.file.close();
        }
        s.file_path.clear();
        s.file_lines = 0;
    }

    unsigned long long Logger::fileLineCount() {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.mtx);
        return s.file_lines;
    }

}  // namespace minigit