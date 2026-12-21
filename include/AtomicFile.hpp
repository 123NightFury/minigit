// AtomicFile：先写临时文件再 rename 覆盖目标，实现原子写盘；未提交时析构自动清理 .tmp。

#pragma once

#include <filesystem>
#include <fstream>
#include <string>

namespace minigit {

namespace fs = std::filesystem;

// 用法：构造建 .tmp → write 写入 → commit 时关闭并改名覆盖目标文件。
class AtomicFile {
public:

    // 构造即校验目标目录并创建同目录的 .tmp 临时文件，失败抛 PathError。
    explicit AtomicFile(fs::path target);

    // 未 commit 成功则关闭并删除临时文件。
    ~AtomicFile();

    // 禁止拷贝：临时文件只能由一个对象管理，避免析构时互相删除。
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;

    // 直接访问底层输出流。
    std::ostream& stream() noexcept { return out_; }

    // 写入全部内容，失败抛 PathError。
    void write(const std::string& content);

    // 刷新关闭临时文件并 rename 覆盖目标文件，失败抛 PathError。
    void commit();

    // 目标文件与临时文件路径查询（测试用）。
    const fs::path& target() const noexcept { return target_; }
    const fs::path& tempPath() const noexcept { return temp_; }

private:

    // 删除临时文件，析构中调用，因此声明为 noexcept。
    void discardTemp() noexcept;

    fs::path target_;        // 最终目标文件
    fs::path temp_;          // 临时文件（目标路径 + ".tmp"）
    std::ofstream out_;      // 临时文件输出流
    bool finished_ = false;  // 是否已成功提交
};

}
