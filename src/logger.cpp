// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现带 ANSI 配色的终端输出，支持 NO_COLOR 环境变量与日志级别过滤
// 人工修改：待补充
// ==========================================

#include "Logger.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace minigit {
namespace {

const char* kReset = "\033[0m";
const char* kRed = "\033[31m";
const char* kGreen = "\033[32m";
const char* kYellow = "\033[33m";
const char* kCyan = "\033[36m";
const char* kBold = "\033[1m";
const char* kDim = "\033[2m";

/// 环境变量里出现了（哪怕值是 "0"）就视为要求关闭颜色，遵循 NO_COLOR 约定。
bool colorDisabledByEnv() {
    const char* no_color = std::getenv("NO_COLOR");
    const char* minigit_no_color = std::getenv("MINIGIT_NO_COLOR");
    return no_color != nullptr || minigit_no_color != nullptr;
}

LogLevel& levelStorage() {
    static LogLevel level = LogLevel::Info;
    return level;
}

bool& colorStorage() {
    static bool enabled = !colorDisabledByEnv();
    return enabled;
}

std::string wrap(const char* code, const std::string& text) {
    if (!colorStorage()) {
        return text;
    }
    return std::string(code) + text + kReset;
}

void emit(std::ostream& stream, const std::string& prefix, const std::string& text) {
    stream << prefix << text << '\n';
}

}  // namespace

void Logger::setLevel(LogLevel level) {
    levelStorage() = level;
}

LogLevel Logger::level() {
    return levelStorage();
}

void Logger::setColorEnabled(bool enabled) {
    colorStorage() = enabled;
}

bool Logger::colorEnabled() {
    return colorStorage();
}

void Logger::plain(const std::string& text) {
    if (levelStorage() == LogLevel::Silent) {
        return;
    }
    std::cout << text << '\n';
}

void Logger::debug(const std::string& text) {
    if (static_cast<int>(levelStorage()) > static_cast<int>(LogLevel::Debug)) {
        return;
    }
    emit(std::cout, wrap(kDim, "[debug] "), wrap(kDim, text));
}

void Logger::info(const std::string& text) {
    if (static_cast<int>(levelStorage()) > static_cast<int>(LogLevel::Info)) {
        return;
    }
    emit(std::cout, wrap(kCyan, "[info] "), text);
}

void Logger::success(const std::string& text) {
    if (static_cast<int>(levelStorage()) > static_cast<int>(LogLevel::Info)) {
        return;
    }
    emit(std::cout, wrap(kGreen, "[ok] "), text);
}

void Logger::warn(const std::string& text) {
    if (static_cast<int>(levelStorage()) > static_cast<int>(LogLevel::Warn)) {
        return;
    }
    emit(std::cerr, wrap(kYellow, "[warn] "), text);
}

void Logger::error(const std::string& text) {
    if (levelStorage() == LogLevel::Silent) {
        return;
    }
    emit(std::cerr, wrap(kRed, "[error] "), wrap(kRed, text));
}

std::string Logger::red(const std::string& text) {
    return wrap(kRed, text);
}

std::string Logger::green(const std::string& text) {
    return wrap(kGreen, text);
}

std::string Logger::yellow(const std::string& text) {
    return wrap(kYellow, text);
}

std::string Logger::cyan(const std::string& text) {
    return wrap(kCyan, text);
}

std::string Logger::bold(const std::string& text) {
    return wrap(kBold, text);
}

std::string Logger::dim(const std::string& text) {
    return wrap(kDim, text);
}

}  // namespace minigit
