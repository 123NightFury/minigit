
// 功能描述：实现 AtomicFile 的临时文件写入、rename 替换与析构自动回滚 ｜  
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— AtomicFile 的"后厨"，一共 5 个函数
// ============================================================================
//   构造函数  -> 建临时文件（第 14 行）
//   析构函数  -> 没成功就删临时文件，自动回滚（第 33 行）
//   write()   -> 往临时文件写字节（第 45 行）
//   commit()  -> 关文件 + 改名覆盖真文件（第 52 行）★ 最关键
//   discardTemp() -> 安静地删临时文件，绝不抛异常（第 78 行）
//
//   设计目标只有一个：**任何时刻，磁盘上的 index.json 都是完整的**。
//   要么是旧的完整版，要么是新的完整版，绝不存在"写了一半"。
//
// ============================================================================
// 【读代码时注意 4 个易错点】（这些坑都真实踩过）
// ============================================================================
//   1) 临时文件必须和目标文件**同目录**：跨目录改名在某些文件系统上不是原子操作。
//   2) rename 之前必须 close()：Windows 不允许重命名一个正打开着的文件。
//   3) 析构函数不能抛异常：如果是在"处理另一个异常"的过程中又被调用（栈展开），
//      再抛一个异常，C++ 会直接调用 std::terminate 结束程序，连提示都没有。
//      所以析构里只用 noexcept 的 discardTemp，并且用不抛异常的 error_code 版本。
//   4) 成员 out_ 的销毁发生在**析构函数体执行完之后**。所以想在函数体里删文件，
//      必须先手动 out_.close() —— 否则文件还开着，Windows 会拒绝删除。
// ============================================================================
#include "AtomicFile.hpp"

#include <system_error>  // std::error_code：不抛异常的错误码版本，专门给"不能抛"的场合用
#include <utility>       // std::move

#include "Exceptions.hpp"  // PathError

namespace minigit {

// ============================================================================
// 构造函数：准备战场（建目录、建 .tmp 文件）
// ============================================================================
// 为什么构造就要开文件？因为"打开失败"应该尽早发现。如果等到 write 才发现
// 目录不存在，外面已经写了一堆逻辑，回滚更麻烦。
AtomicFile::AtomicFile(fs::path target) : target_(std::move(target)) {
    // 路径为空是调用方的 bug（比如把空字符串当文件名传进来），立即报错
    if (target_.empty()) {
        throw PathError("AtomicFile: 目标路径为空");
    }

    // 临时文件必须落在目标文件所在目录里；父目录不存在时直接失败（不替调用方偷建目录），
    // 这样"目录写错"能第一时间暴露，而不是在别的路径下凭空造出一串目录。
    // 下面 out_.open 会因目录不存在而失败，统一抛 PathError。
    std::error_code error;
    if (target_.has_parent_path()) {
        // 父路径存在但不是目录（比如目标写成 foo/bar.txt 而 foo 是普通文件）同样让它失败
        const bool parent_ok = fs::is_directory(target_.parent_path(), error) && !error;
        if (!parent_ok) {
            throw PathError("AtomicFile: 目标目录不存在 " + target_.parent_path().string());
        }
    }

    // 临时文件名 = 目标文件名后面粘上 ".tmp"。
    // 为什么不换个目录放？见上面易错点 1：同目录才能保证改名是原子的。
    temp_ = target_;
    temp_ += ".tmp";

    // ios::binary：按字节写，不要做换行符转换（Windows 默认会把 \n 变成 \r\n，会改掉内容）；
    // ios::trunc：如果上次崩溃留下了旧的 .tmp，先清空重来。
    out_.open(temp_, std::ios::binary | std::ios::trunc);//binary00000001，trunc00000010
    if (!out_) {  // 流对象可以直接当 bool 用：打开成功为 true
        throw PathError("AtomicFile: 无法创建临时文件 " + temp_.string());
    }
}

// ============================================================================
// 析构函数：自动回滚 —— RAII 的灵魂所在
// ============================================================================
// 只要对象离开作用域（正常结束、提前 return、抛异常），这个函数一定被调用。
// 如果此前已经 commit 成功，什么都不用做；否则就把没写完的 .tmp 删掉，
// 让磁盘恢复成"什么都没发生过"的样子。
AtomicFile::~AtomicFile() {
    // 析构不抛异常：栈展开过程中再抛会直接 terminate（程序直接死，无法挽救）
    if (finished_) {
        return;  // 已经成功替换过目标文件了，.tmp 早就改名没了，无需清理
    }
    // Windows 上"打开着的文件"不允许删除，且成员 out_ 要等函数体结束才销毁，
    // 所以这里必须先手动 close()，不能指望 out_ 自己关。
    if (out_.is_open()) {
        out_.close();
    }
    discardTemp();
}

// ============================================================================
// write：把一整段字符串写进临时文件
// ============================================================================
// 参数 content 是完整内容（比如整个 index.json 的文本），一次性写入。
void AtomicFile::write(const std::string& content) {
    // data() + size() 而不是 c_str()：c_str() 遇到内容里有 \0 会被截断，data()+size() 不会。
    // static_cast<std::streamsize> 是因为 write 要的第二个参数是 streamsize 类型，
    // 直接把 size_t 传进去在部分编译器上会有"窄化警告"。
    out_.write(content.data(), static_cast<std::streamsize>(content.size()));
    // 写入后检查流状态：磁盘满、权限不足都会让流进入失败状态，此时必须报错，
    // 否则后面 commit 会把一个残缺的 .tmp 改名成正式文件 —— 那才是真灾难。
    if (!out_) {
        throw PathError("AtomicFile: 写入临时文件失败 " + temp_.string());
    }
}

// ============================================================================
// commit：收尾 —— 关文件，然后"一瞬间"替换掉目标文件
// ============================================================================
// 这是整个类最关键的一步。前面所有写入都发生在 .tmp 上，
// 只有改名成功的那一刻，新内容才真正"生效"。
void AtomicFile::commit() {
    if (finished_) {
        return;  // 幂等：重复 commit 不报错（调用方不必小心翼翼地判断"我提交过没有"）
    }

    // flush：把还在内存缓冲区里的字节强行推到磁盘。不 flush 就改名，
    // 可能出现"文件改名成功了但内容是空的"。
    out_.flush();
    if (!out_) {
        throw PathError("AtomicFile: 刷新临时文件失败 " + temp_.string());
    }
    out_.close();  // rename 前必须关闭，Windows 上打开着的文件不允许改名

    std::error_code error;
    // 目标是已存在的目录：绝不能走下面的"删旧文件"回退（那会把空目录删掉，再把它换成文件），
    // 直接报错交给调用方，目录保持原样。
    if (fs::is_directory(target_, error) && !error) {
        throw PathError("AtomicFile: 目标是目录，无法替换 " + target_.string());
    }
    error.clear();
    fs::rename(temp_, target_, error);  // 原子操作：.tmp 瞬间变成正式文件名
    if (error) {
        // 兼容性补救：libstdc++（MinGW/GCC 的标准库）在 Windows 上调用 rename 时，
        // 如果目标文件已存在，会失败（POSIX 的 rename 允许覆盖，Windows 的 API 不允许）。
        // 于是回退成"先删旧的，再改名"—— 这个窗口期极短，且只影响这一种平台组合。
        error.clear();                       // 清掉上一次的错误码，准备复用变量
        fs::remove(target_, error);          // 删掉旧文件（可能本来就不存在，忽略错误）
        error.clear();
        fs::rename(temp_, target_, error);   // 再试一次
    }
    if (error) {
        // 两次都失败：抛异常让上层知道"这次保存没成功"。
        // 注意此时 .tmp 还在，析构时会被删掉；原文件要么还在、要么已被删（极端情况）。
        throw PathError("AtomicFile: 替换文件失败 " + target_.string() + "：" + error.message());
    }
    // 标记完成：这样析构时就不会去删那个已经被改名掉的临时文件了
    finished_ = true;
}

// ============================================================================
// discardTemp：安静地删掉临时文件
// ============================================================================
// noexcept 是承诺"这个函数绝不抛异常"。做法是用 error_code 版本的文件操作：
// 删不掉（比如文件已经不存在、或被别的程序占用）就算了，不吭声。
// 为什么这么佛系？因为它唯一被调用的地方是析构函数，那里绝对不能抛异常。
void AtomicFile::discardTemp() noexcept {
    std::error_code ignored;  // noexcept 里绝对不能抛异常，失败原因也直接丢掉
    fs::remove(temp_, ignored);  // 文件不存在时也不会出错，正好符合"清理"的语义
}

}  // namespace minigit
