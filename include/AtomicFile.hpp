
// 功能描述：定义 AtomicFile —— 用 RAII 保证"要么写完、要么当没写过"的原子文件写入 ｜

// ============================================================================
// 【这个文件是干什么的】—— 一句话：安全地覆盖一个文件，绝不留"半个文件"
// ============================================================================
//   场景：你正在把"暂存区"写回 .minigit/index.json。
//   如果直接写，写到一半程序崩了/断电了/用户 Ctrl+C 了，磁盘上就留下一个
//   只写了一半的 JSON —— 下次启动读它直接解析失败，整个仓库报废。
//
//   解决办法（这是数据库和 Git 都在用的老套路）：
//       ① 先写一个临时文件 index.json.tmp
//       ② 全部写成功了，再把 index.json.tmp 改名成 index.json
//   改名（rename）在操作系统里是**原子操作**：要么旧文件还在，要么新文件完整就位，
//   不存在"改了一半"的中间态。所以任何时刻磁盘上都有一个完整的 index.json。
//
//   那如果程序在 ① 之后、② 之前崩了怎么办？磁盘上会多出一个 .tmp 垃圾文件。
//   这个垃圾由谁清理？由这个类的**析构函数**自动清理 —— 这就是 RAII：
//   "资源的释放交给对象的生命周期，而不是交给你的记性。"
//   你不需要写任何 try/finally，对象一离开作用域，垃圾自动消失。
//
// ============================================================================
// 【在项目里的位置】
// ============================================================================
//   地基层。使用它的人：src/stage.cpp（写 index.json）、src/repository.cpp（写 HEAD、
//   写分支指针 refs/heads/main、写 config.json）。
//   凡是要"整个覆盖一个文件"的地方，都走它。
//
// ============================================================================
// 【RAII 三个字到底啥意思】（新手必看）
// ============================================================================
//   Resource Acquisition Is Initialization，中文"资源获取即初始化"。翻译成人话：
//     资源（文件、内存、锁）在**构造函数**里拿到，
//     在**析构函数**里还回去。
//   因为 C++ 保证"对象离开作用域一定调用析构函数"（哪怕中途 return、抛异常、
//   甚至栈展开），所以资源一定被释放，你不需要在每个 return 前面写清理代码。
//   std::string、std::vector 全是这个套路 —— 它们不用你手动 free。
//   这个类就是把同样的套路用在"文件 + 临时文件"上。
// ============================================================================
#pragma once

#include <filesystem>  // fs::path，跨平台的路径类型（Windows 用反斜杠、Linux 用斜杠，它统一处理）
#include <fstream>     // std::ofstream，写文件用的流
#include <string>      // std::string，一次写入的内容

namespace minigit {

namespace fs = std::filesystem;  // 起个短名字：以后写 fs::path 就行，不用写全 std::filesystem::path

// ============================================================================
// 核心类：AtomicFile
// ============================================================================
// 典型用法（4 行，看顺序）：
//     AtomicFile f(".minigit/index.json");   // ① 构造：建好 .tmp，准备写
//     f.write(json_text);                    // ② 往临时文件里写内容
//     f.commit();                            // ③ 关文件 + 改名覆盖真文件 -> 完成
//     // 如果中间抛异常或提前 return，第 ③ 步没执行，析构函数会自动删掉 .tmp
class AtomicFile {
public:
    // 构造函数：参数是"最终要写入的那个文件"。构造时会自动建好同目录下的 .tmp 文件。
    // 如果目录建不出来、临时文件开不了，抛 PathError —— 也就是"还没开始写就失败了"，
    // 这种失败是安全的：原文件一个字节都没动。
    explicit AtomicFile(fs::path target);  ///< 构造即建好临时文件，失败抛 PathError，path是一个类，处理路径，

    // 析构函数：对象生命周期结束时自动调用。如果还没 commit 成功，就删掉 .tmp。
    // 注意"析构函数里不能抛异常"—— 栈展开过程中再抛异常程序会直接 terminate，直接崩溃，强行终止
    ~AtomicFile();  ///< 未 commit 则自动删除临时文件

    // 文件句柄是独占资源，禁止拷贝（否则两个对象管一个文件，析构时互相删对方的临时文件）
    // = delete 是 C++11 的写法："这个函数我明确不要"，比写成 private 更清楚。
    AtomicFile(const AtomicFile&) = delete;             // 禁止"拷贝构造"：AtomicFile b = a;
    AtomicFile& operator=(const AtomicFile&) = delete;  // 禁止"拷贝赋值"：b = a;

    // 拿到内部的输出流。想用 `f.stream() << "内容";` 这种写法时用。
    // noexcept：拿引用这种操作不可能失败。
    std::ostream& stream() noexcept { return out_; }//流对象只能返回引用

    // 一次性写入一整段字符串（最常用）。写失败抛 PathError。
    void write(const std::string& content);

    // 收尾：刷新 + 关闭 + 改名覆盖目标文件。成功了对象才算"完成"。
    // 这一步失败同样抛 PathError，此时原文件仍然完好（最多多一个 .tmp）。
    void commit();  ///< 关闭 + rename 覆盖目标；失败抛 PathError

    // 两个只读查询，主要给测试用（测试要检查 .tmp 是否被清掉了）
    const fs::path& target() const noexcept { return target_; }   // 最终目标文件路径
    const fs::path& tempPath() const noexcept { return temp_; }   // 临时文件路径

private:
    // 删除临时文件。声明成 noexcept 是因为它会在析构函数里被调用，绝不能抛异常。
    void discardTemp() noexcept;//RAII

    fs::path target_;        // 例如 .minigit/index.json
    fs::path temp_;          // 例如 .minigit/index.json.tmp
    std::ofstream out_;      // 真正往 .tmp 写字节的对象
    bool finished_ = false;  // 已经 commit 成功？（=true 时析构就不删 .tmp 了）
};

}  // namespace minigit
