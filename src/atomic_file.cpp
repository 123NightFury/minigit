// AtomicFile 实现：写临时文件后 rename 覆盖，未提交时由析构函数清理 .tmp。

#include "AtomicFile.hpp"

#include <system_error>
#include <utility>

#include "Exceptions.hpp"

namespace minigit {

// 校验目标路径与父目录存在，并创建同目录下的 .tmp 临时文件。
AtomicFile::AtomicFile(fs::path target) : target_(std::move(target)) {

    if (target_.empty()) {
        throw PathError("AtomicFile: 目标路径为空");
    }

    std::error_code error;
    if (target_.has_parent_path()) {

        const bool parent_ok = fs::is_directory(target_.parent_path(), error) && !error;
        if (!parent_ok) {
            throw PathError("AtomicFile: 目标目录不存在 " + target_.parent_path().string());
        }
    }

    // 临时文件与目标文件同目录，保证 rename 在同一文件系统内完成。
    temp_ = target_;
    temp_ += ".tmp";

    out_.open(temp_, std::ios::binary | std::ios::trunc);
    if (!out_) {
        throw PathError("AtomicFile: 无法创建临时文件 " + temp_.string());
    }
}

// 未成功 commit 时，关闭流并删除临时文件。
AtomicFile::~AtomicFile() {

    if (finished_) {
        return;
    }

    if (out_.is_open()) {
        out_.close();
    }
    discardTemp();
}

// 把整段内容按字节写入临时文件。
void AtomicFile::write(const std::string& content) {

    out_.write(content.data(), static_cast<std::streamsize>(content.size()));

    if (!out_) {
        throw PathError("AtomicFile: 写入临时文件失败 " + temp_.string());
    }
}

// 刷新并关闭临时文件，再原子替换目标文件。
void AtomicFile::commit() {
    if (finished_) {
        return;
    }

    out_.flush();
    if (!out_) {
        throw PathError("AtomicFile: 刷新临时文件失败 " + temp_.string());
    }
    out_.close();

    std::error_code error;

    // 目标是目录时无法用文件替换。
    if (fs::is_directory(target_, error) && !error) {
        throw PathError("AtomicFile: 目标是目录，无法替换 " + target_.string());
    }
    error.clear();
    fs::rename(temp_, target_, error);
    if (error) {

        error.clear();
        // Windows 下 rename 不能覆盖已存在文件：失败时先删除目标再重试。
        fs::remove(target_, error);
        error.clear();
        fs::rename(temp_, target_, error);
    }
    if (error) {

        throw PathError("AtomicFile: 替换文件失败 " + target_.string() + "：" + error.message());
    }

    finished_ = true;
}

// 忽略错误地删除临时文件（析构中不能抛异常）。
void AtomicFile::discardTemp() noexcept {
    std::error_code ignored;
    fs::remove(temp_, ignored);
}

}
