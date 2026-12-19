
// 功能描述：实现 Windows 代码页到 UTF-8 的转换（其它平台直接原样返回） 
//
// ============================================================================
// 【这个文件是干什么的】—— 实现（函数体）都在这里，头文件只是"菜单"
// ============================================================================
//   一共只有 2 个函数：
//     第 19 行  isValidUtf8 —— 检查一段字节是不是合法的 UTF-8（逐字节状态机）
//     第 50 行  toUtf8      —— 把 GBK 转成 UTF-8（调两个 Windows API）
//   读完这个文件，你就掌握了"中文乱码"问题的完整解法。
//
// ============================================================================
// 【顶部这一堆 #ifdef / #define 是什么？】—— 一句话：安全打开 windows.h 的开关组合
// ============================================================================
//   #ifdef _WIN32 ... #endif  条件编译：_WIN32 是编译器在 Windows 上自动定义的宏。
//         作用：只有 Windows 才去包含 windows.h；Linux/Mac 上整段在预处理阶段消失，
//         否则会报 "windows.h: No such file or directory"（那边根本没这个文件）。
//
//   NOMINMAX（NO MIN MAX）  防一个大坑：windows.h 里用宏定义了 min 和 max，
//         而 C++ 预处理只做纯文本替换、不认识 std::。于是你写 std::max(a,b)
//         会被替换成 std::(((a)>(b))?(a):(b))，变成语法错误。
//         在包含 windows.h 之前定义它，windows.h 就会跳过这两个宏。
//         ※ 顺序极重要：必须写在 #include <windows.h> 前面，写后面等于没写。
//
//   WIN32_LEAN_AND_MEAN  让 windows.h 只带核心部分，跳过 Winsock、加密、RPC、
//         Shell 等一大票头文件：编译更快、宏污染更少。名字里的 32 是 1990 年代的
//         历史遗留，64 位程序照样该定义。
//
//   为什么这段只写在 .cpp 里、不放 .hpp？因为头文件要保持干净：谁 include 了
//   Encoding.hpp，谁就只拿到两个函数声明，不会被几百个 Windows 头文件拖累。
//   业界惯例：平台相关的 include 只放在 .cpp 里。
// ============================================================================
#include "Encoding.hpp"

#ifdef _WIN32                 // 以下只在 Windows 上编译，其它平台整个块被忽略
#ifndef NOMINMAX              // 如果外面已经定义过 NOMINMAX，就别重复定义（避免宏重定义警告）
#define NOMINMAX              // 禁止 windows.h 定义 min/max 宏，保护 std::min/std::max
#endif
#ifndef WIN32_LEAN_AND_MEAN   // 同上：防御性判断，允许编译参数里提前定义
#define WIN32_LEAN_AND_MEAN   // 让 windows.h 只包含核心部分，少拉几十个头文件
#endif
#include <windows.h>          // 真正提供 MultiByteToWideChar / WideCharToMultiByte / CP_ACP / CP_UTF8
#endif                        // Windows 专用代码到此结束

namespace minigit {

// ============================================================================
// 函数 1：isValidUtf8 —— 逐字节检查 UTF-8 编码规则
// ============================================================================
// 思路非常朴素：从第 0 个字节开始，每次判断"这个字节是某个字符的开头吗？它后面
// 该跟几个续字节？"，然后把 i 往后跳过一个完整字符，直到走完全部字节。
//
// 举例：字符串 "中" 的 UTF-8 是 3 个字节 E4 B8 AD
//       i=0：E4 = 1110_0100，匹配 1110xxxx -> 三字节字符，extra=2
//            检查后面 2 个字节 B8、AD 是否都以 10 开头 -> 是 -> i 跳到 3，结束，返回 true
//       字符串 "中" 的 GBK 是 2 个字节 D6 D0（GBK 里汉字占 2 字节）
//       i=0：D6 = 1101_0110，匹配"110xxxxx -> 双字节字符"，extra=1
//            于是要求下一个字节 D0 以 10 开头；但 D0 = 1101_0000，不是 -> 返回 false
//       结论：GBK 的中文字节会被判为"不是合法 UTF-8"，这正是我们要的（说明需要转换）。
bool isValidUtf8(const std::string& text) {
    std::size_t i = 0;  // 当前扫描到第几个字节
    while (i < text.size()) {
        // 关键细节：char 在有的平台上是有符号的，大于 0x7F 的字节会变成负数。
        // 必须先转成 unsigned char，否则后面的位运算 (& 0xE0) 会算错。
        const auto byte = static_cast<unsigned char>(text[i]);
        std::size_t extra = 0;  // 这个字符后面还该跟几个"续字节"

        if (byte < 0x80) {//128
            extra = 0;  // 0xxxxxxx：ASCII 字符，占 1 字节（英文、数字、空格、换行）
        } else if ((byte & 0xE0) == 0xC0) {//11100000，11000000
            extra = 1;  // 110xxxxx：双字节字符（拉丁扩展、希腊字母等）
        } else if ((byte & 0xF0) == 0xE0) {//11110000，11100000
            extra = 2;  // 1110xxxx：三字节字符 —— 汉字、日文、韩文几乎全在这里
        } else if ((byte & 0xF8) == 0xF0) {//11111000，11110000
            extra = 3;  // 11110xxx：四字节字符（emoji、部分生僻字）
        } else {
            return false;  // 剩下的形状（如 10xxxxxx 当首字节、11111xxx）都不是合法开头
        }

        // 检查 1：剩下的字节够不够？比如最后只剩 1 个字节却声称自己是三字节字符，
        // 说明数据被截断了（文件读到一半、字符串被截取过），不能算合法。
        if (i + extra >= text.size()) {
            return false;  // 被截断了
        }
        // 检查 2：后面的每个续字节，最高两位必须是 10。
        // 这是 UTF-8 的自我校验机制：如果一个字节不是 10 开头，说明前面的首字节说谎了。
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) {//11000000，1000000
                return false;  // 续字节必须以 10 开头
            }
        }
        i += extra + 1;  // 跳过整个字符（1 个首字节 + extra 个续字节），继续检查下一个
    }
    return true;  // 全部字节都走完了，没有发现问题 -> 是合法 UTF-8
}

// ============================================================================
// 函数 2：toUtf8 —— GBK 转 UTF-8（Windows）；其它平台原样返回
// ============================================================================
// 三个步骤：
//   ① 先"照妖镜"：本来就合法 UTF-8 的直接返回，避免把好好的 UTF-8 二次加工坏掉。
//   ② Windows：GBK -> UTF-16 -> UTF-8，每一步都要调用两次 API（先问长度、再填内容）。
//   ③ 非 Windows：什么都不做，直接返回。
std::string toUtf8(const std::string& text) {
    // ① 空串或已经是合法 UTF-8 -> 无需转换。这一步也让这个函数"幂等"：
    //    调 1 次和调 100 次结果一样，调用方不用操心。
    if (text.empty() || isValidUtf8(text)) {
        return text;
    }
#ifdef _WIN32
    // ②-1 GBK -> UTF-16。注意第一次调用传 nullptr / 0：这次不是转换，
    //      只是"问一下：转出来需要多少个宽字符？"——因为 C++ 里必须先知道大小才能开数组。
    const int wide_length =
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);/*api函数，1. CP_ACP (第 1 个参数)：代表 Code Page（代码页）。CP_ACP 的意思是“当前系统的默认代码页”。在中文版 Windows 上，它就是 GBK（代码页 936）。
2. 0 (第 2 个参数)：标志位，通常填 0 即可。
3. text.data() (第 3 个参数)：你要转换的原始字符串（GBK 编码的字节）。
4. static_cast<int>(text.size()) (第 4 个参数)：原始字符串的字节长度。因为这个 API 是老旧的 C 语言接口，它只认 int 类型，而 C++ 的 size() 返回的是 size_t，所以必须强转一下防止编译报警告。
5. nullptr (第 5 个参数)：目标缓冲区指针。这里填了 nullptr（空指针），意思是“我还没准备好接收结果的数组”。
6. 0 (第 6 个参数)：目标缓冲区的大小。

为什么输出参数传 nullptr 和 0？（核心重点）

“问一下：转出来需要多少个宽字符？”

C++ 里申请内存必须知道确切的长度。如果你不知道 GBK 转换后变成 UTF-16 会有多长，你就无法 new 或者 resize 一个数组。

所以 Windows 的 API 设计了一个机制：
当你把最后两个参数设为 nullptr 和 0 时，这个函数不会真的去转换，而是直接在内部算一遍，然后 return 出“如果转换，需要多少个 UTF-16 字符”。

所以返回值 wide_length 就是算出来的所需长度。*/
    if (wide_length <= 0) {
        return text;  // 转换失败（比如输入根本不是合法 GBK）：退回原文，不抛异常、不添乱
    }
    // ②-2 按刚才问到的长度开一块缓冲区（UTF-16 在 Windows 上是 wchar_t，2 字节/字符）
    std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');//wstring存wchar，int强转size_t,L宽字符字面量，充满0
    // ②-3 第二次调用才真正把 GBK 字节写进 wide。
    //      CP_ACP = "当前系统默认代码页"，中文版 Windows 就是 GBK/936。
    MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                        wide_length);

    // ②-4 UTF-16 -> UTF-8，还是同一个套路：先问长度……
    const int utf8_length =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_length, nullptr, 0, nullptr, nullptr);//后面两个一般传空就行
    if (utf8_length <= 0) {
        return text;
    }
    // ②-5 ……再开缓冲区、真正转换
    std::string utf8(static_cast<std::size_t>(utf8_length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_length, utf8.data(), utf8_length, nullptr,
                        nullptr);
    return utf8;
#else
    return text;  // ③ Linux / macOS 的 argv 本来就是 UTF-8，没必要转换
#endif
}

}  // namespace minigit
