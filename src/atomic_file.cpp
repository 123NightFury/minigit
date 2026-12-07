// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现 AtomicFile 的临时文件写入、rename 替换与析构自动回滚
// 人工修改：待补充
// ==========================================
#include "AtomicFile.hpp"

#include <system_error>
#include <utility>

namespace minigit
{

AtomicFile::AtomicFile(fs::path target) : target_(std::move(target))
{
    if (target_.empty()) {
        throw PathError("AtomicFile: 目标路径为空");
    }

    std::error_code error;
    if (target_.has_parent_path()) {
        fs::create_directories(target_.parent_path(), error);
        if (error) {
            throw PathError("AtomicFile: 无法创建目录 " + target_.parent_path().string() + "：" +
                            error.message());
        }
    }

    // 临时文件与目标同目录：跨目录 rename 在部分文件系统上不是原子操作，甚至直接失败。
    temp_ = target_;
    temp_ += ".tmp";

    out_.open(temp_, std::ios::binary | std::ios::trunc);
    if (!out_) {
        throw PathError("AtomicFile: 无法创建临时文件 " + temp_.string());
    }
}

AtomicFile::~AtomicFile()
{
    // 析构不抛异常（C++ 的规矩：栈展开过程中再抛一个异常会直接 terminate）
    if (!finished_) {
        // Windows 上"打开着的文件"不允许删除，必须先 close 再删。
        // 注意：这里必须手动 close，因为成员 out_ 要等到析构函数体执行完才会被销毁。
        if (out_.is_open()) {
            out_.close();
        }
        discardTemp();
    }
}

void AtomicFile::write(const std::string& content)
{
    out_.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out_) {
        throw PathError("AtomicFile: 写入临时文件失败 " + temp_.string());
    }
}

void AtomicFile::commit()
{
    if (finished_) {
        return; // 幂等：重复 commit 不报错，也不重复改名
    }

    out_.flush();
    if (!out_) {
        throw PathError("AtomicFile: 刷新临时文件失败 " + temp_.string());
    }
    out_.close(); // rename 前必须关闭，Windows 上打开着的文件不允许改名

    std::error_code error;

    // 先尝试直接改名。POSIX 语义下 rename 会覆盖已存在文件；
    // libstdc++ 在 Windows 上用 _wrename，目标存在时会失败，所以失败后走"先删再改"。
    fs::rename(temp_, target_, error);
    if (error)
    {
        error.clear();
        if (fs::exists(target_, error) && !error) {
            fs::remove(target_, error);
            error.clear();
        }
        fs::rename(temp_, target_, error);
    }

    if (error) {
        throw PathError("AtomicFile: 替换文件失败 " + target_.string() + "：" + error.message());
    }

    finished_ = true;
}

void AtomicFile::discardTemp() noexcept
{
    std::error_code ignored; // noexcept 函数里绝对不能抛异常
    fs::remove(temp_, ignored);
}

} // namespace minigit
