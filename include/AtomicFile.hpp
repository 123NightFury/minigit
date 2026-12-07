// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义 AtomicFile —— 用 RAII 保证"要么写完、要么当没写过"的原子文件写入
// 人工修改：待补充
// ==========================================
#pragma once

#include <filesystem>
#include <fstream>
#include <string>

#include "Exceptions.hpp"

namespace minigit
{

namespace fs = std::filesystem;

/// 原子文件写入器（RAII）。
///
/// 【要解决的问题】
/// 直接 std::ofstream 打开 index.json 往里写，如果写到一半程序崩了/断电了，
/// 磁盘上就是一个"残缺的 JSON"。下次启动读它必然解析失败，仓库就废了。
///
/// 【做法】写临时文件 + 改名（rename）
///   1. 数据全部写到 index.json.tmp
///   2. 写完后 rename("index.json.tmp" -> "index.json")
///   3. rename 是操作系统的原子动作：要么旧文件还在，要么新文件完整就位，
///      绝不会出现"半个文件"
///
/// 【为什么用 RAII】
/// 把"清理临时文件"写进析构函数。于是不管你是正常 return、中途 throw、
/// 还是忘了调 commit()，只要对象离开作用域，.tmp 文件就会被自动删掉。
/// 这就是 RAII（Resource Acquisition Is Initialization）的核心：
///     "资源的释放交给对象的生命周期，而不是交给你的记性。"
///
/// 用法：
///     AtomicFile file("a.json");
///     file.write("{...}");      // 内容先落到 .tmp
///     file.commit();            // 改名，真正生效
class AtomicFile
{
public:
    /// 构造时就会在 target 旁边建好临时文件；创建失败立即抛 PathError。
    explicit AtomicFile(fs::path target);

    /// 析构时若还没 commit()，自动删除临时文件（不留垃圾）。
    ~AtomicFile();

    // 文件句柄是独占资源，拷贝/移动都会导致"两个对象管一个文件"，一律禁止。
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;
    AtomicFile(AtomicFile&&) = delete;
    AtomicFile& operator=(AtomicFile&&) = delete;

    /// 拿到输出流，适合一边格式化一边写（例如 j.dump(4)）。
    std::ostream& stream() noexcept
    {
        return out_;
    }

    /// 一次性写入整段文本。
    void write(const std::string& content);

    /// 落盘并改名替换目标文件。成功后对象进入"已完成"状态，析构不再删临时文件。
    /// 失败抛 PathError。
    void commit();

    /// 目标文件路径（原文件，不是临时文件）。
    const fs::path& target() const noexcept
    {
        return target_;
    }

    /// 临时文件路径（调试/测试用）。
    const fs::path& tempPath() const noexcept
    {
        return temp_;
    }

private:
    /// 静默删除临时文件，析构和失败回滚都走这里，保证 noexcept。
    void discardTemp() noexcept;

    fs::path target_;
    fs::path temp_;
    std::ofstream out_;
    bool finished_ = false; ///< 已经 commit 成功？
};

} // namespace minigit
