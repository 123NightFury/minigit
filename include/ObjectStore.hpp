

// 功能描述：定义 ObjectStore —— 对象数据库（按内容哈希寻址的存储层） 
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 一句话：.minigit/objects/ 这个"仓库"的管理员
// ============================================================================
//   它负责把文件内容、提交记录，安全地存进 .minigit/objects/ 目录，并能再读出来。
//   目录长这样（初始化后自己看一眼就懂了）：
//
//       .minigit/objects/
//           3f/
//               a1c9d...（38 个字符的文件名，内容是 JSON）
//           e7/
//               05b2...
//
//   一个文件的名字就是它内容的 SHA-1 指纹。所以：
//     · 想存一份新内容 -> 先算指纹 -> 用指纹当文件名存起来
//     · 想知道某个内容在不在库里 -> 算指纹 -> 看这个文件存不存在（O(1)，不用搜索）
//     · 两份内容一模一样 -> 指纹一样 -> 只会存一份（自动去重）
//
// ============================================================================
// 【为什么要拆成两级目录】  
// ============================================================================
//   如果所有对象都平铺在 objects/ 下，一个中等项目就有几万个文件。
//   而 NTFS/ext4 在单目录文件数极多时，查找、列目录都会明显变慢。
//   所以 Git 的做法是：用哈希的前 2 位当子目录名，后 38 位当文件名。
//   于是 40 万个小文件会被分到 256 个子目录里，每个目录只剩 1500 个 —— 完全没问题。
//   代价是路径要拼两次，可以忽略。
//
// ============================================================================
// 【读这个文件时，注意 4 个设计取舍】
// ============================================================================
//   1) storeBytes 会把二进制内容转成十六进制文本存（encoding 字段记 "hex"）。
//      为什么？因为对象文件本身是 JSON，JSON 装不下 \0 和非法 UTF-8 字节。
//   2) 文本文件则原样存（encoding = "utf-8"），这样人可以直接打开 objects 里的文件看内容。
//   3) 所有写盘都走 AtomicFile —— 和 index.json 一样，绝不留半个文件。
//   4) load() 找不到对象时返回 nullopt（不算错误），loadOrThrow() 才抛异常。
//      两种都提供，是因为有些调用方"不找到"是正常情况（比如判断对象在不在），
//      有些调用方"找不到"就是数据损坏，必须报错。
// ============================================================================
#pragma once

#include <cstddef>      // std::size_t
#include <filesystem>   // fs::path / fs::directory_iterator
#include <optional>     // std::optional：表示"可能没有值"，比返回指针或抛异常更清晰
#include <string>       // std::string

#include <nlohmann/json.hpp>  // 对象内容用 JSON 存

namespace minigit {

namespace fs = std::filesystem;

// ============================================================================
// 核心类：ObjectStore
// ============================================================================
// 【为什么被 unique_ptr 持有】它管着一个目录，是"资源"而不是"值"：
// Repository 独占它，析构自动释放，也从类型层面禁止两个仓库共享同一个对象库。
// （这一句是 A4 改进项的说明：用 unique_ptr 表达"所有权唯一"，比裸指针更安全）
class ObjectStore {
public:
    // 构造函数：只记下 objects 目录的路径，**不会去建目录**。
    // 为什么不建？因为"建目录"是 Repository::init 的职责。这里只当一个"地址簿"，
    // 保证构造不会失败、不需要抛异常。
    explicit ObjectStore(fs::path objects_dir);  ///< 只记路径，不建目录

    // 静态函数（不用创建对象就能调用）：判断一个字符串是不是合法哈希。
    // 用途：任何来自外部（JSON 文件、用户输入）的哈希，用之前先过这一关，
    // 防止 "../.." 这类内容被拼进路径里去（安全防护）。
    static bool isValidHash(const std::string& hash);  ///< 40 位小写十六进制？

    /// 哈希 -> 磁盘路径 objects/<前 2 位>/<后 38 位>。
    /// 拆两级是为了避免几十万个对象挤在一个目录里拖慢文件系统查找（git 的经典做法）。
    /// 哈希格式非法时抛 ObjectNotFoundError（因为非法哈希一定对应"不存在"）。
    fs::path pathFor(const std::string& hash) const;

    // 这个对象在库里吗？注意：非法哈希直接返回 false，不抛异常 ——
    // 因为"存在性检查"这种操作，问一个非法名字，答案就是"不存在"。
    bool exists(const std::string& hash) const;

    /// 存一段原始字节并返回其 SHA-1；文本按 utf-8 存原文，二进制转 hex 存，保证 JSON 装得下。
    /// 如果库里已有同样内容，直接返回哈希，不重复写盘（这就是"去重"）。
    std::string storeBytes(const std::string& bytes);

    /// 读一个普通文件入库，返回 blob 哈希。加文件到暂存区时用的就是它。
    std::string storeFile(const fs::path& file);

    /// 以调用方指定的哈希存一个 JSON 对象（提交对象用它，保证 id 与路径一致）。
    /// 为什么不让它自己算哈希？因为提交 id 是按"规范字符串"算的，
    /// 存进去的 JSON 文本和那个规范字符串不是同一份字节，算出来会对不上。
    void storeAt(const std::string& hash, const nlohmann::json& object);

    /// 读对象；不存在返回 nullopt，哈希格式非法抛 ObjectNotFoundError。
    std::optional<nlohmann::json> load(const std::string& hash) const;

    /// 读对象，读不到就抛 ObjectNotFoundError（kind 用于错误信息，如 "提交"）。
    /// 两个版本的差别：这个适合"必须有"的场合，调用方不用自己写 if 判断。
    nlohmann::json loadOrThrow(const std::string& hash, const std::string& kind) const;

    /// 把 blob 还原成原始字节 / 还原到磁盘文件（checkout、merge 用）。
    std::string readBlobBytes(const std::string& hash) const;              // 读进内存
    void restoreBlob(const std::string& hash, const fs::path& target) const;  // 直接写回工作区文件

    std::size_t count() const;  ///< 对象总数（统计用，测试里用来验证"去重"是否生效）

    // 对象库根目录（.minigit/objects）。给日志/调试用。
    const fs::path& dir() const noexcept { return dir_; }

private:
    /// 统一落盘入口：写 JSON 文本到目标路径，内部用 AtomicFile 保证原子性。
    /// 声明成 const：写文件不改变这个对象的"身份"（它还是指向同一个目录），
    /// 所以逻辑上算"只读操作"，const 让它在更多场合可用。
    void writeObjectFile(const std::string& hash, const std::string& text) const;

    fs::path dir_;  // 例如 .minigit/objects
};

}  // namespace minigit
