// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义 AtomicFile —— 用 RAII 保证"要么写完、要么当没写过"的原子文件写入 ｜
// 人工修改：待补充
// ==========================================
#pragma once

#include <filesystem>
#include <fstream>
#include <string>

namespace minigit {

namespace fs = std::filesystem;

/// 原子文件写入器（RAII）：直接往 index.json 里写，写到一半崩溃就留下半个 JSON，仓库直接废掉。
/// 做法：先写 index.json.tmp，成功后 rename 成 index.json —— rename 是系统原子动作，
/// 要么旧文件还在，要么新文件完整就位，不存在"半个文件"。
/// 没调 commit() 就离开作用域，析构自动删掉 .tmp，这就是 RAII：
/// "资源的释放交给对象生命周期，而不是交给你的记性。"
class AtomicFile {
public:
    explicit AtomicFile(fs::path target);  ///< 构造即建好临时文件，失败抛 PathError
    ~AtomicFile();                         ///< 未 commit 则自动删除临时文件

    // 文件句柄是独占资源，禁止拷贝（否则两个对象管一个文件）
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;

    std::ostream& stream() noexcept { return out_; }
    void write(const std::string& content);
    void commit();  ///< 关闭 + rename 覆盖目标；失败抛 PathError

    const fs::path& target() const noexcept { return target_; }
    const fs::path& tempPath() const noexcept { return temp_; }

private:
    void discardTemp() noexcept;

    fs::path target_;
    fs::path temp_;
    std::ofstream out_;
    bool finished_ = false;  ///< 已经 commit 成功？
};

}  // namespace minigit
