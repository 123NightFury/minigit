#include <exception>
#include <filesystem>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "Cli.hpp"
#include "Encoding.hpp"
#include "Exceptions.hpp"
#include "Logger.hpp"

namespace {

    void setupConsole() {
#ifdef _WIN32
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCP(CP_UTF8);
#endif
    }

    void attachFileLogging() {
        std::error_code ec;
        std::filesystem::path dir = std::filesystem::current_path(ec);
        if (ec) {
            return;
        }
        for (int depth = 0; depth < 64; ++depth) {
            const std::filesystem::path logs = dir / ".minigit" / "logs";
            std::error_code tec;
            if (std::filesystem::is_directory(logs, tec) && !tec) {
                minigit::Logger::enableFileLogging((logs / "minigit.log").string());
                return;
            }
            const std::filesystem::path parent = dir.parent_path();
            if (parent == dir) {
                break;
            }
            dir = parent;
        }
    }

    void auditInvocation(int argc, char** argv) {
        std::string line = "exec:";
        for (int i = 1; i < argc; ++i) {
            line += ' ';
            line += argv[i] ? minigit::toUtf8(argv[i]) : std::string();
        }
        minigit::Logger::debug(line);
    }

}  // namespace

int main(int argc, char** argv) {
    setupConsole();

    if (minigit::wantsVerbose(argc, argv)) {
        minigit::Logger::setLevel(minigit::LogLevel::Debug);
    }

    attachFileLogging();
    auditInvocation(argc, argv);

    try {
        return minigit::runCli(argc, argv);
    }
    catch (const minigit::UsageError& error) {
        minigit::Logger::error(error.what());
        minigit::Logger::plain(std::string("\n") + minigit::helpText());
        return 2;
    }
    catch (const minigit::MergeConflictError& error) {
        minigit::Logger::error(error.what());
        minigit::Logger::warn("存在合并冲突，请手动修改冲突文件后重新 add + commit");
        return 1;
    }
    catch (const minigit::NotImplementedError& error) {
        minigit::Logger::error(error.what());
        minigit::Logger::warn("这是骨架阶段的命令，提示命令尚未被实现");
        return 1;
    }
    catch (const minigit::MiniGitError& error) {
        minigit::Logger::error(std::string(error.what()) + " [" + error.code() + "]");
        return 1;
    }
    catch (const std::exception& error) {
        minigit::Logger::error(std::string("未预计的错误: ") + error.what());
        return 1;
    }
    catch (...) {
        minigit::Logger::error("未知异常，程序终止");
        return 1;
    }
}