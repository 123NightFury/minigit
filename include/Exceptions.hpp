
// 功能描述：定义全项目统一的异常基类与派生异常（错误处理契约） 
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 一句话：定义"程序出错时该喊什么名字"
// ============================================================================
//   出错在编程里叫"抛异常"（throw）。比如文件不存在、哈希对不上、合并冲突……
//   这些情况的处理方式不一样，所以要给它们起不同的名字（类），
//   这样上层就能"只接住自己想接的那一种"：
//
//       try {
//           repo.commit("说明");                       // 正常干活
//       } catch (const MergeConflictError& e) {        // 只接住"合并冲突"
//           std::cout << "冲突了：" << e.what();       // 打印给用户看
//       }
//
//   如果没有分类，底层一抛异常，上层只知道"哦，出错了"，不知道该提示用户
//   "先 init 一下"还是"你手改的文件和分支冲突了"——所以必须分类。
//
// ============================================================================
// 【在项目里的位置】
// ============================================================================
//   地基层。除了 Encoding，几乎每个模块都会 throw 这里定义的异常；
//   而 src/cli.cpp（B 同学写的命令行）只 catch 这里的异常，把消息打印成
//   `[error] ... [E_REPOSITORY]` 这种格式。
//   好处：A 换一种底层实现方式，只要还抛这几个异常，B 的代码一行都不用改。
//   这就是"契约"两个字的含义。
//
// ============================================================================
// 【新手要记住的 3 件事】
// ============================================================================
//   1) throw 的是"对象"，catch 用"引用"（const XxxError&）接，别拷贝；
//   2) 错误码字符串（E_PATH 这种）是给测试用 assert 检查、给日志检索用的，
//      写错一个字母，测试就会挂 —— 属于"合同条款"，不能随手改；
//   3) MiniGitError 继承自 std::runtime_error，所以 also 能 catch (std::exception&)，
//      最外层兜底就靠这个，保证"再离谱的错也有个中文提示"，而不是直接崩。
// ============================================================================
#pragma once

#include <stdexcept>  // std::runtime_error（标准库自带的"运行期错误"基类）
#include <string>     // std::string，用来存错误消息和错误码
#include <utility>    // std::move，把字符串"挪"进去，避免多复制一次

namespace minigit {

// ============================================================================
// 基类：MiniGitError —— 项目里所有异常的"共同祖先"
// ============================================================================
// 它身上有两个东西：
//   what()  —— 给人看的中文消息（继承自 std::runtime_error，比如"当前目录还不是 minigit 仓库"）
//   code()  —— 给程序和测试看的稳定错误码（比如 "E_REPOSITORY"）
// 为什么要两个？因为"人看的"可以随便改措辞，"程序认的"不能变（测试依赖它）。
class MiniGitError : public std::runtime_error {
public:
    // constructor：message 是人类可读的说明，code 默认是 E_MINIGIT（通用错误）
    // explicit 表示不允许 `MiniGitError e = "xxx";` 这种隐式转换，必须显式构造。
    explicit MiniGitError(std::string message, std::string code = "E_MINIGIT")
        : std::runtime_error(std::move(message)), code_(std::move(code)) {}
    // 上面这行是"初始化列表"：先把父类的消息存好，再把自己的 code_ 存好。
    // std::move 的意思是"这个字符串我已经不要了，直接搬过去"，省一次内存复制。
//当你传进来一个字符串时，如果直接赋值，C++ 会深拷贝（把字符串里的字再重新抄一遍到新内存里）。如果字符串很长，这很耗时。
//std::move 相当于把原来字符串的“指针”直接抢过来，把旧字符串变成空壳。这个过程是零拷贝的，极其高效。
 //因为 message 和 code 都是按值传递的（形参），它们只是临时的副本。反正函数执行完就要销毁了，所以直接用 std::move 把它们的“底裤”扒下来占为己有，是最优解 

    /// 稳定错误码，供测试断言与日志检索（见 docs/contract.md）
    /// const  + noexcept：只读、且承诺不抛异常 —— 因为"查询错误码"这件事本身不该失败。
    const std::string& code() const noexcept { return code_; }

private:
    std::string code_;  // 比如 "E_PATH"；private 表示外面不能直接改，只能通过 code() 读
};

// ============================================================================
// 用"宏"批量生成 7 个派生异常类
// ============================================================================
// 这 7 个类的代码长得一模一样，唯一区别是默认错误码。手写 7 遍太啰嗦、还容易抄错，
// 所以写一个"模板"（宏），用一次展开一次。
//
// 宏长这样：MINIGIT_DECLARE_ERROR(PathError, "E_PATH")
// 展开后等价于手写：
//     class PathError : public MiniGitError {
//     public:
//         explicit PathError(const std::string& message, std::string code = "E_PATH")
//             : MiniGitError(message, std::move(code)) {}
//     };
//
// 注意每行末尾那个反斜杠 \ 是"续行符"：宏只能写在一行里，用 \ 把下一行接上来。
// 所以宏体内部绝对不能写 // 注释，否则注释会把反斜杠一起吃掉，编译直接报错。
#define MINIGIT_DECLARE_ERROR(CLASS, CODE)                                                         \
    class CLASS : public MiniGitError {                                                            \
    public:                                                                                        \
        explicit CLASS(const std::string& message, std::string code = CODE)                        \
            : MiniGitError(message, std::move(code)) {}                                            \
    };

// 下面 7 行 = 7 个异常类。括号里第一个是类名，第二个是这个类的默认错误码。
// （每行后面的 // 注释在宏展开之后是安全的，因为它不在宏体内部）
MINIGIT_DECLARE_ERROR(PathError, "E_PATH")                        // 路径越界/非法/不存在（比如 add ../../etc/passwd）
MINIGIT_DECLARE_ERROR(RepositoryError, "E_REPOSITORY")            // 仓库状态不对：没 init、重复 init
MINIGIT_DECLARE_ERROR(ObjectNotFoundError, "E_OBJECT_NOT_FOUND")  // 对象库里找不到这个哈希（数据损坏/手删了文件）
MINIGIT_DECLARE_ERROR(MergeConflictError, "E_MERGE_CONFLICT")     // 合并时两边改了同一个文件的同一个位置
MINIGIT_DECLARE_ERROR(ParseError, "E_PARSE")                      // JSON 或提交对象格式不对（文件被手改坏了）
MINIGIT_DECLARE_ERROR(UsageError, "E_USAGE")                      // 用户命令打错了：少参数、多参数
MINIGIT_DECLARE_ERROR(NotImplementedError, "E_NOT_IMPLEMENTED")   // 骨架期占位：功能还没写

// 宏用完就"销毁"：防止它在别的文件里被误用，也避免污染全局宏命名空间。
/*为什么不用 C++ 模板（Template）而是用宏？
如果是普通的数据，用模板完全可以。但这里的目的是生成具有不同名字的“类”（比如测试时需要 catch (PathError& e)）。模板只能生成 Error<int>、Error<double> 这种，没法自动变出名为 PathError、ParseError 的类名。所以这种“批量造类”的需求，只能用宏来实现。*/
#undef MINIGIT_DECLARE_ERROR

}  // namespace minigit
