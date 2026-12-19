
// 功能描述：实现 Commit 的字段校验、JSON 序列化/反序列化、SHA-1 内容寻址 

// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 三个任务
// ============================================================================
//   1) 手写 SHA-1（第 34 行起）—— 全项目最"硬"的 70 行，也是加分项。
//      它的作用：给任意一段内容生成一个 40 位的"指纹"，内容变一个字节，指纹全变。
//   2) 用 SHA-1 算出提交 id（第 105 行）—— 把 6 个字段按固定格式拼起来再算指纹。
//   3) Commit 的杂事：校验、比较、JSON 存取（第 114 行起）。
//
// ============================================================================
// 【为什么"内容寻址"是 Git 的灵魂】（新手必读，看懂了这个项目就通了一半）
// ============================================================================
//   普通文件系统是"按名字找文件"：路径 -> 内容。
//   Git 是"按内容找文件"：内容 -> 指纹 -> 用指纹当文件名。
//
//   好处 1：天然去重。相同的文件内容算出的指纹一样，只会存一份。
//   好处 2：天然防篡改。改了内容，指纹就变了，等于换了一个文件。
//   好处 3：比较快。想知道两个文件一不一样，比指纹（40 字符）就行，不用逐字节比。
//   好处 4：提交能连成链。上一条提交的指纹写在 parent 字段里，
//           于是"改历史"就必须改所有后续指纹 —— 这就是 Git 防篡改的原理。
//
//   所以这个文件里的 sha1Hex 不只用来算提交 id，也算文件内容 id（ObjectStore 也用它）。
// ============================================================================
#include "Commit.hpp"

#include <cstdint>  // 固定位宽的整数：std::uint32_t / std::uint64_t
#include <sstream>  // std::ostringstream：把各种类型拼成一段字符串
#include <vector>   // （保留：早期版本用过，现在没用到也不影响）

#include "Exceptions.hpp"  // ParseError

namespace minigit {
// 匿名命名空间：里面定义的东西只在本文件可见，相当于"私有工具抽屉"。
// 好处：不污染全局，别的 .cpp 里也可以有一个同名函数，互不干扰。
namespace {

constexpr std::size_t kIdLength = 40;  // SHA-1 的十六进制长度固定 40 个字符（160 位 / 4）//编译期便确定，方便编译阶段优化

// 把一个 32 位整数"循环左移" bits 位。
// 普通左移 << 会把左边的位挤出去丢掉；循环左移是把丢掉的位补到右边。
// 写法：先左移 bits，再右移 (32-bits)，两段拼起来 —— 这就是"循环"。
std::uint32_t rotateLeft(std::uint32_t value, int bits) {
    return (value << bits) | (value >> (32 - bits));//value左移bits，之后右移32-bits，按位或上下拼接
}

// 判断字符串是不是"全部由 0-9 和 a-f 组成"。
// 为什么只允许小写？因为 id 是我们自己生成的，统一小写才能保证比较时不出现
// "ABC" 和 "abc" 明明一样却被判为不同的问题。
bool isLowerHex(const std::string& text) {
    for (const char ch : text) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return !text.empty();  // 空字符串也不算合法（"全是合法字符"对空串是永远为真的陷阱）
}

}  // namespace

// ============================================================================
// 核心：sha1Hex —— 手写 SHA-1，输入任意字节，输出 40 位十六进制指纹
// ============================================================================
// SHA-1 的完整流程分 4 步，代码里的注释依次标注了 ① ② ③ ④：
//   ① 初始化 5 个"状态变量"（固定魔法数字，来自标准）
//   ② 补位（padding）：把消息填充成 64 字节的整数倍
//   ③ 分组处理：每 64 字节一组，做 80 轮混合运算
//   ④ 输出：把 5 个状态变量拼成 40 个十六进制字符
//
// 不用怕"看不懂数学"：SHA-1 没有任何高深数学，全是 与(&)、或(|)、异或(^)、
// 循环左移 的组合。它的"安全性"来自反复搅拌 80 轮，而不是公式深奥。
std::string sha1Hex(const std::string& data) {
    // ① 初始化：这 5 个数字是 SHA-1 标准写死的初始状态，不能改。
    //    末尾的 u 表示"这是个无符号整数"，防止编译器把它当成有符号数处理。
    std::uint32_t state[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};

    // ② 补位：SHA-1 要求总长度是 64 字节的整数倍，最后 8 字节专门用来存
    //    "原始消息有多少个比特"。规则：
    //      a) 先补一个 0x80 字节（二进制 1000_0000，起分隔作用）
    //      b) 补若干个 0x00，直到长度 % 64 == 56（给最后 8 字节腾位置）
    //      c) 最后 8 字节写入原始比特长度（大端序：高位字节在前）
    //    按规范补位：0x80 + 若干 0x00，最后 8 字节存原始比特长度（大端）
    std::string message = data;
    const std::uint64_t bit_length = static_cast<std::uint64_t>(data.size()) * 8ULL;
    message.push_back(static_cast<char>(0x80));
    while (message.size() % 64 != 56) {
        message.push_back('\0');
    }
    // 把 64 位的 bit_length 拆成 8 个字节，从最高字节开始放（大端序）。
    // shift 从 56 递减到 0，每次取 8 个比特 —— 正好是"从高位往低位剥"。
    for (int shift = 56; shift >= 0; shift -= 8) {
        message.push_back(static_cast<char>((bit_length >> shift) & 0xFFULL));
    }

    // ③ 分组处理：每次取 64 字节（一组）来搅拌。
    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        // w[80] 是这一组的"消息扩展表"：16 个 32 位字 -> 扩展到 80 个。
        // ={0} 表示把所有元素先清零，避免用到未初始化的垃圾值。
        std::uint32_t w[80] = {0};
        // ③-1 把 64 个字节拼成 16 个 32 位整数。注意是**大端拼装**（高字节在前），
        //      跟 x86 内存里的小端序相反 —— 所以不能直接 memcpy，必须自己拼。
        for (int i = 0; i < 16; ++i) {
            std::uint32_t word = 0;  // 大端拼装：高字节在前
            for (int byte_index = 0; byte_index < 4; ++byte_index) {
                // 每拼一个字节，就把已有内容左移 8 位，再或上新字节
                word = (word << 8) |
                       static_cast<unsigned char>(message[offset + static_cast<std::size_t>(i) * 4 +
                                                          static_cast<std::size_t>(byte_index)]);//offset说明是第几箱，i说明是第几碗（w），byteindex说明是这一碗里的第多少个
            }
            w[i] = word;
        }
        // ③-2 消息扩展：把 16 个字扩成 80 个。
        //      规则：w[i] = 循环左移1位(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16])
        //      作用是让后面每一轮都"记得"前面所有内容，一个字节的改动会扩散到全部
        for (int i = 16; i < 80; ++i) {
            w[i] = rotateLeft(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);//fixed standard,把抓出来的4个32位数按二进制混合在一起，rotate1是为了打破线性关系
        }

        // ③-3 从 state 里取出 a~e 五个工作变量（计算中会变，最后再累加回 state）
        std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
        // ③-4 80 轮主循环。每 20 轮换一个"非线性函数 f"和一个常数 k（标准规定）。
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0;  // 非线性函数：让输出看起来毫无规律
            std::uint32_t k = 0;  // 每 20 轮换一次的常数
            if (i < 20) {
                f = (b & c) | ((~b) & d);  // 选择：b 为 1 取 c，否则取 d
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;  // 异或：三个数混合
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);  // 多数表决：至少两个 1 才是 1
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;  // 又回到异或
                k = 0xCA62C1D6u;//标准写死了，无后门常数
            }
            // 核心公式：5 个变量像齿轮一样错位滚动
            //   temp = 左移5位(a) + f + e + k + w[i]
            //   然后 a->b, b->c(顺带左移30位), c->d, d->e, e->temp
            // 加法会溢出 32 位 —— 这正是想要的：溢出等于"自动对 2^32 取模"，标准就这么规定。
            const std::uint32_t temp = rotateLeft(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotateLeft(b, 30);
            b = a;
            a = temp;
        }
        // ③-5 把这一组的计算结果累加回全局状态。为什么要"累加"而不是"赋值"？
        //      这样每组的结果都会影响下一组，最终指纹综合了全部内容。
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
    }

    // ④ 输出：把 5 个 32 位整数（共 160 位）转成 40 个十六进制字符。
    //    kDigits 是"4 个比特 -> 1 个十六进制字符"的查表。
    //    每个整数从最高 4 位开始，每次取 4 位，查表得到一个字符。
    static const char* kDigits = "0123456789abcdef";
    std::string hex;
    hex.reserve(kIdLength);  // 预留 40 个字符的空间，避免字符串反复扩容
    for (const std::uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) {  // 32 位 = 8 个十六进制字符，故从 28 走到 0
            hex.push_back(kDigits[(word >> shift) & 0xFU]);  // &0xF 取最低 4 位
        }
    }
    return hex;
}

// ============================================================================
// makeCommitId —— 把一条提交"压"成它的 id
// ============================================================================
// 关键点：拼出来的这段字符串叫"规范字符串"，它的**格式是契约**。
// 字段顺序、空格、换行位置都不能改，否则同一份提交在 A 机器和 B 机器上算出的
// id 会不同，一 push 就"对不上号"。
// 格式参照真正的 Git：第一行是类型 commit，然后 key value 逐行，空一行，最后正文。
std::string makeCommitId(const Commit& c) {
    // 规范字符串：字段顺序与分隔符固定，两边算出来的 id 才会一致
    std::ostringstream buffer;
    buffer << "commit\nparent " << c.parent << "\nbranch " << c.branch << "\nauthor " << c.author
           << "\ntimestamp " << c.timestamp << "\n\n"
           << c.message << "\n";
    return sha1Hex(buffer.str());
}

// ============================================================================
// isRoot —— 这是不是仓库里的第一次提交？
// ============================================================================
// 判断依据只有一条：有没有 parent。没有父亲 = 根提交。
// 为什么需要它？因为 log 遍历到根提交时要停下来，否则会一直找 parent 找成死循环。
bool Commit::isRoot() const noexcept {
    return parent.empty();
}

// ============================================================================
// shortId —— 只显示前 7 位，给日志表格用
// ============================================================================
// 那个三元表达式是防御性写法：万一某个 id 比 7 位还短（不该发生，但手改数据可能），
// substr 会抛 out_of_range，所以先取 min(id长度, 7)。
std::string Commit::shortId() const {
    return id.substr(0, id.size() < 7 ? id.size() : 7);
}

// ============================================================================
// validate —— 校验这条提交"像个正经提交"
// ============================================================================
// 为什么需要？因为提交是从磁盘 JSON 里读回来的，而磁盘文件可能被手改、
// 可能是旧版本写的。早发现比晚崩强 —— 这是"防御性编程"的典型场景。
void Commit::validate() const {
    if (message.empty()) {
        throw ParseError("提交说明(message)不能为空");
    }
    // id 必须恰好 40 位，且全是小写十六进制。少一位说明数据被截断，
    // 有大写字母说明来源不干净（我们的生成器只会产出小写）。
    if (id.size() != kIdLength || !isLowerHex(id)) {
        throw ParseError("提交 id 必须是 40 位小写十六进制: " + id);
    }
    // 时间戳必须为正：0 或负数说明字段缺失/写坏了 —— JSON 里漏字段时默认值就是 0。
    if (timestamp <= 0) {
        throw ParseError("提交 timestamp 必须是正整数: " + std::to_string(timestamp));
    }
}

// ============================================================================
// 相等比较 —— 6 个字段全一样才算"同一次提交"
// ============================================================================
// 严格说，id 相同就够了（id 是内容指纹）。这里把 6 个字段都比一遍，
// 是为了在 id 还没算出来的场景（比如测试里手工构造对象）也能正确比较。
bool Commit::operator==(const Commit& other) const {
    return id == other.id && parent == other.parent && branch == other.branch &&
           message == other.message && author == other.author && timestamp == other.timestamp;
}

// 不相等 = 相等取反。这样只需要维护一处逻辑，不会出现"== 和 != 打架"的 bug。
bool Commit::operator!=(const Commit& other) const {
    return !(*this == other);
}

// ============================================================================
// to_json —— C++ 对象 -> JSON
// ============================================================================
// 手工列出 6 个键值对。为什么要手写而不是用宏？因为 Key 的名字是契约的一部分，
// 手写能一眼看清"存到磁盘上到底长什么样"，评审也好对着 docs/contract.md 核。
void to_json(nlohmann::json& j, const Commit& c) {
    j = nlohmann::json{{"id", c.id},           {"parent", c.parent}, {"branch", c.branch},
                       {"message", c.message}, {"author", c.author}, {"timestamp", c.timestamp}};
}

// ============================================================================
// from_json —— JSON -> C++ 对象
// ============================================================================
// 两种读法，区别很重要：
//   j.at("id")      —— 字段**必须存在**，缺了就抛异常（用在这 4 个关键字段上）
//   j.value("x", 默认值) —— 字段**可以缺失**，缺了就用默认值（用在 parent/author 上）
// 为什么 parent 允许缺省？因为最早的根提交可能没有这个字段，要能兼容旧数据。
// 为什么 author 有默认值 "unknown"？因为作者是可选信息，不该因为它缺失就读不出来。
void from_json(const nlohmann::json& j, Commit& c) {
    try {
        j.at("id").get_to(c.id);
        c.parent = j.value("parent", std::string{});  // parent 允许缺省（兼容手写旧数据）
        j.at("branch").get_to(c.branch);
        j.at("message").get_to(c.message);
        c.author = j.value("author", std::string("unknown"));
        j.at("timestamp").get_to(c.timestamp);
    } catch (const nlohmann::json::exception& error) {
        // 关键：把第三方库的英文异常"翻译"成我们自己的 ParseError。
        // 这样上层（CLI）只需要认识 MiniGitError 这一套异常，不用知道 JSON 库的存在。
        // 这叫"异常翻译"，是隔离第三方库的常用手法。
        throw ParseError(std::string("解析 commit JSON 失败: ") + error.what());
    }
}

}  // namespace minigit
