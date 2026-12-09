// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：实现 AtomicFile 的临时文件写入、rename 替换与析构自动回滚 ｜ 人工修改：待补充
// ==========================================
#include "AtomicFile.hpp"

#include <system_error>
#include <utility>

#include "Exceptions.hpp"

namespace minigit {

AtomicFile::AtomicFile(fs::path target) : target_(std::move(target)) {
    if (target_.empty()) {
        throw PathError("AtomicFile: 目标路径为空");
    }

    std::error_code error;
    if (target_.has_parent_path()) fs::create_directories(target_.parent_path(), error);
    if (error) throw PathError("AtomicFile: 无法创建目录 " + target_.parent_path().string());

    // 临时文件必须与目标同目录：跨目录 rename 在部分文件系统上不是原子操作
    temp_ = target_;
    temp_ += ".tmp";

    out_.open(temp_, std::ios::binary | std::ios::trunc);
    if (!out_) {
        throw PathError("AtomicFile: 无法创建临时文件 " + temp_.string());
    }
}

AtomicFile::~AtomicFile() {
    // 析构不抛异常：栈展开过程中再抛会直接 terminate
    if (finished_) {
        return;
    }
    // Windows 上"打开着的文件"不允许删除，且成员 out_ 要等函数体结束才销毁，故先手动 close
    if (out_.is_open()) {
        out_.close();
    }
    discardTemp();
}

void AtomicFile::write(const std::string& content) {
    out_.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out_) {
        throw PathError("AtomicFile: 写入临时文件失败 " + temp_.string());
    }
}

void AtomicFile::commit() {
    if (finished_) {
        return;  // 幂等：重复 commit 不报错
    }

    out_.flush();
    if (!out_) {
        throw PathError("AtomicFile: 刷新临时文件失败 " + temp_.string());
    }
    out_.close();  // rename 前必须关闭，Windows 上打开着的文件不允许改名

    std::error_code error;
    fs::rename(temp_, target_, error);
    if (error) {
        // libstdc++ 在 Windows 上 rename 不会覆盖已存在文件，回退成"先删再改名"
        error.clear();
        fs::remove(target_, error);
        error.clear();
        fs::rename(temp_, target_, error);
    }
    if (error) {
        throw PathError("AtomicFile: 替换文件失败 " + target_.string() + "：" + error.message());
    }
    finished_ = true;
}

void AtomicFile::discardTemp() noexcept {
    std::error_code ignored;  // noexcept 里绝对不能抛异常
    fs::remove(temp_, ignored);
}

}  // namespace minigit
