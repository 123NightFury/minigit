// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：测试专用的临时目录 RAII 助手，析构时自动删除，保证测试不污染项目目录
// 人工修改：待补充
// ==========================================
#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace minigit_test
{

class TempDir
{
public:
    explicit TempDir(const std::string& prefix = "minigit-test")
        : path_(makePath(prefix))
    {
        std::error_code error;
        std::filesystem::create_directories(path_, error);
    }

    ~TempDir()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error); // 失败也不抛，析构函数不能抛
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const
    {
        return path_;
    }

private:
    static std::filesystem::path makePath(const std::string& prefix)
    {
        static std::atomic<unsigned> counter{0};
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        std::random_device random;
        return std::filesystem::temp_directory_path() /
               (prefix + "-" + std::to_string(stamp) + "-" + std::to_string(counter++) + "-" +
                std::to_string(random() % 100000));
    }

    std::filesystem::path path_;
};

} // namespace minigit_test
