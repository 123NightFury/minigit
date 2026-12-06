// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：程序入口，全局 try-catch 捕获所有 minigit 异常并染色输出，统一退出码
// 人工修改：待补充
// ==========================================

#include <exception>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "Cli.hpp"
#include "Exceptions.hpp"
#include "Logger.hpp"

namespace
{

/// Windows 控制台默认是 GBK(936)，源码里的中文会变乱码；这里切到 UTF-8。
void setupConsole()
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
}

} // namespace

int main(int argc, char** argv)
{
    setupConsole();

    try
    {
        return minigit::runCli(argc, argv);
    }
    catch (const minigit::UsageError& error)
    {
        minigit::Logger::error(error.what());
        minigit::Logger::plain(std::string("\n") + minigit::helpText());
        return 2;
    }
    catch (const minigit::MergeConflictError& error)
    {
        minigit::Logger::error(error.what());
        minigit::Logger::warn("存在合并冲突，请手动修改冲突文件后重新 add + commit");
        return 1;
    }
    catch (const minigit::NotImplementedError& error)
    {
        minigit::Logger::error(error.what());
        minigit::Logger::warn("这是骨架阶段的正常提示：该函数还没写实现");
        return 1;
    }
    catch (const minigit::MiniGitError& error)
    {
        minigit::Logger::error(std::string(error.what()) + " [" + error.code() + "]");
        return 1;
    }
    catch (const std::exception& error)
    {
        minigit::Logger::error(std::string("未预期的错误: ") + error.what());
        return 1;
    }
    catch (...)
    {
        minigit::Logger::error("未知异常，程序终止");
        return 1;
    }
}
