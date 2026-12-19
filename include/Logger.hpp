#pragma once

#include <string>

namespace minigit {

    /// 日志级别，由低到高。级别低的记录只在 -v 时出现；级别高的始终输出。
    enum class LogLevel {
        Trace = 0,  ///< 最啰嗦：逐文件/逐对象的细节
        Debug,      ///< -v / --verbose 打开后的级别（含 exec: 命令行审计行）
        Info,       ///< 缺省级别：正常进展
        Warn,       ///< 可继续但需留意
        Error       ///< 异常与失败，main 顶层 catch 全部走这里
    };

    /// 全局唯一的日志出口（全静态方法，与 A 的用法保持一致）。
    class Logger {
    public:
        Logger() = delete;  // 纯静态工具类，禁止实例化

        static std::string red(const std::string& text);
        static std::string green(const std::string& text);
        static std::string yellow(const std::string& text);
        static std::string blue(const std::string& text);
        static std::string magenta(const std::string& text);
        static std::string cyan(const std::string& text);
        static std::string dim(const std::string& text);
        static std::string bold(const std::string& text);

        static void plain(const std::string& text);
        /// 操作成功提示（绿色）。写日志文件（INFO）。
        static void success(const std::string& text);
        static void info(const std::string& text);
        static void debug(const std::string& text);
        static void warn(const std::string& text);
        /// 错误输出到 stderr（与 git 一致，便于 2>/dev/null 只看结果），同时落文件。
        static void error(const std::string& text);
        static void trace(const std::string& text);

        static void setLevel(LogLevel level);
        static LogLevel level();
        /// 该级别的记录当前是否会被输出（单测与调用方自查用）。
        static bool enabled(LogLevel level);

        static bool colorEnabled();
        static void setColorEnabled(bool on);

        static bool enableFileLogging(const std::string& path);

        /// 当前是否已挂载文件 sink。
        static bool fileLoggingEnabled();
        /// 当前日志文件路径；未挂载时返回空串。
        static std::string fileLoggingPath();
        /// 关闭并释放文件句柄（主要给单测复位用；正常退出由析构自动完成）。
        static void closeFileLogging();

        /// 累计已写入日志文件的行数（单测据此判断"重复挂载有没有双写"）。
        static unsigned long long fileLineCount();
    };

}  // namespace minigit