// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义终端输出与配色入口 Logger（B 负责实现 logger.cpp）
// 人工修改：待补充
// ==========================================
#pragma once

#include <string>

namespace minigit
{

/// 日志级别：低于当前级别的输出被丢弃。
enum class LogLevel
{
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
    Silent = 4
};

/// 终端输出统一入口。
///
/// 【契约】CLI 层禁止直接 std::cout / std::printf，一律走 Logger：
///  - 好处 1：以后要加"输出到文件"或"关掉颜色"，只改这一个文件；
///  - 好处 2：错误一律写 stderr，`./minigit status > out.txt` 不会把错误也重定向走。
class Logger
{
public:
    static void setLevel(LogLevel level);
    static LogLevel level();

    /// 是否启用 ANSI 颜色；启动时会读取环境变量 NO_COLOR / MINIGIT_NO_COLOR。
    static void setColorEnabled(bool enabled);
    static bool colorEnabled();

    /// 不着色的原始输出（表格、帮助文本用）。
    static void plain(const std::string& text);

    static void debug(const std::string& text);
    static void info(const std::string& text);
    static void success(const std::string& text);
    static void warn(const std::string& text);

    /// 红色错误，写 stderr。
    static void error(const std::string& text);

    // 常用颜色包装，B 拼表格时可以直接用
    static std::string red(const std::string& text);
    static std::string green(const std::string& text);
    static std::string yellow(const std::string& text);
    static std::string cyan(const std::string& text);
    static std::string bold(const std::string& text);
    static std::string dim(const std::string& text);
};

} // namespace minigit
