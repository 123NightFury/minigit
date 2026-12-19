
// 功能描述：实现内容寻址对象库：blob 编码、SHA-1 命名、原子落盘与还原 ｜
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— ObjectStore 的"后厨"
// ============================================================================
//   上半部分（第 19~79 行）是 4 个私有小工具：toHex / fromHex / hexDigitValue / readWholeFile。
//   它们和 ObjectStore 的业务无关，纯粹是"字节 <-> 十六进制文本"的转换，
//   所以放在匿名 namespace 里，别的文件看不见、也调不到（私有抽屉）。
//
//   下半部分（第 81 行起）才是 ObjectStore 的成员函数，一共 10 个，按用途分三组：
//     【读】exists / load / loadOrThrow / readBlobBytes / count
//     【写】storeBytes / storeFile / storeAt / writeObjectFile
//     【工具】isValidHash / pathFor
//
// ============================================================================
// 【先搞懂"为什么要转十六进制"】
// ============================================================================
//   对象文件本身是一个 JSON 文本文件。JSON 的字符串里不能放 0x00 这类控制字节，
//   也要求文本必须是合法 UTF-8。可我们要存的可能是 .png、.exe 这种二进制。
//   解法：把每个字节拆成 2 个十六进制字符（0x9F -> "9f"），于是任何内容都变成
//   一段纯 ASCII 文本，JSON 一定能装下。
//   代价：体积翻倍。所以只对"二进制文件"这么干，文本文件原样存（见 storeBytes）。
// ============================================================================
#include "ObjectStore.hpp"

#include <cstdint>       // std::uint64_t（记录原始大小）
#include <fstream>       // std::ifstream
#include <iterator>      // std::istreambuf_iterator：一行读完整个文件的经典写法
#include <system_error>  // std::error_code
#include <utility>       // std::move

#include "AtomicFile.hpp"   // 所有写盘都经过它，保证原子
#include "Commit.hpp"       // 用 sha1Hex 算指纹
#include "Encoding.hpp"     // 用 isValidUtf8 判断"文本还是二进制"
#include "Exceptions.hpp"   // PathError / ParseError / ObjectNotFoundError

namespace minigit {
// 匿名命名空间：只在本文件可见的私有工具区
namespace {

constexpr std::size_t kHashLength = 40;    // 哈希总长
constexpr std::size_t kBucketLength = 2;   // 前 2 位当子目录名

const char* kHexDigits = "0123456789abcdef";  // 查表：数字 0~15 -> 字符 0~f

// ---- toHex：字节串 -> 十六进制文本（1 个字节变 2 个字符）----
// 例：字节 0x9F -> 高 4 位是 9，低 4 位是 F -> 得到 "9f"
std::string toHex(const std::string& bytes) {
    std::string hex;
    hex.reserve(bytes.size() * 2);  // 输出长度正好是输入的 2 倍，先预留空间（避免反复扩容）
    for (const char ch : bytes) {
        const auto value = static_cast<unsigned char>(ch);  // 必须转无符号，否则负数字节会算错
        hex.push_back(kHexDigits[value >> 4]);              // 取高 4 位
        hex.push_back(kHexDigits[value & 0x0F]);            // 取低 4 位
    }
    return hex;
}

// ---- hexDigitValue：单个十六进制字符 -> 数值 ----
// 返回 0~15；非法字符返回 -1（用负数当"失败标志"，因为 0 是合法值，不能拿 0 当失败）
int hexDigitValue(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';  // '7' - '0' 得 7：字符编码是连续的，减一下就是数值
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;  // 宽容一点，大写也接受
    }
    return -1;
}

// ---- fromHex：十六进制文本 -> 字节串（toHex 的逆运算）----
// 两个字符拼回一个字节：高位左移 4 位，再或上低位。
std::string fromHex(const std::string& hex) {
    if (hex.size() % 2 != 0) {
        throw ParseError("hex 内容长度必须是偶数");  // 奇数长度说明数据被截断了
    }
    std::string bytes;
    bytes.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int high = hexDigitValue(hex[i]);
        const int low = hexDigitValue(hex[i + 1]);
        if (high < 0 || low < 0) {
            throw ParseError("hex 内容包含非法字符");  // 出现 g~z 之类的字符，说明数据坏了
        }
        bytes.push_back(static_cast<char>((high << 4) | low));//把整数当作一个字节放到字符串中，例如原来的159变成0x9f
    }
    return bytes;
}

// ---- readWholeFile：把整个文件读成一个字符串 ----
// 这个写法值得记住：istreambuf_iterator 直接用"输入流缓冲区当前指针 + 结束指针"
// 的范围构造 string，比自己写 while(getline) 或先 seek 拿长度再读要简洁且不会漏掉
// 二进制里的 \0 和换行。
std::string readWholeFile(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);  // binary：不转换换行符，字节原样读
    if (!input) {
        throw PathError("无法读取文件: " + file.string());
    }
    std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) {  // bad() 表示真 I/O 错误（磁盘坏、权限问题），不是读到文件尾，用fail或者eof不行，读到最后都会给这俩置位，每一次读文件都错
        throw PathError("读取文件时发生 I/O 错误: " + file.string());
    }
    return bytes;
}

}  // namespace

// ============================================================================
// 构造函数：只记路径（写文件时才真正用到这个目录，那时目录一定已经被 init 建好了）
// ============================================================================
ObjectStore::ObjectStore(fs::path objects_dir) : dir_(std::move(objects_dir)) {}

// ============================================================================
// isValidHash —— 校验哈希格式（40 位、全小写十六进制）
// ============================================================================
// 这个检查是**安全相关**的，不只是"规范好看"：
// 哈希会被拼进文件路径（objects/<hash前2位>/<后38位>）。
// 如果不校验，传进来一个 "../../important.txt" 就能让程序去覆盖任意文件。
// 各种"路径穿越攻击"都是这么来的。校验格式 = 把这类输入直接挡在门外。
bool ObjectStore::isValidHash(const std::string& hash) {
    if (hash.size() != kHashLength) {
        return false;
    }
    for (const char ch : hash) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return true;
}

// ============================================================================
// pathFor —— 哈希换算成磁盘路径
// ============================================================================
// "/" 运算符在这里是"拼接路径"，不是除法：dir_ / "3f" / "a1c9d..." 得到
//   .minigit/objects/3f/a1c9d...
// 用 fs::path 的 / 而不是字符串拼接，好处是它能自动处理分隔符（Windows 用 \，
// Linux 用 /），跨平台不会出错。
fs::path ObjectStore::pathFor(const std::string& hash) const {
    if (!isValidHash(hash)) {
        throw ObjectNotFoundError("非法的对象哈希（必须是 40 位小写十六进制）: " + hash);
    }
    return dir_ / hash.substr(0, kBucketLength) / hash.substr(kBucketLength);//2
}

// ============================================================================
// exists —— 对象在不在库里
// ============================================================================
// 用 is_regular_file 检查"是个普通文件"（自动排除目录、符号链接指向的目录等）。
// 传 error_code 版本，是为了"路径有问题也不抛异常，只回答 false"。
bool ObjectStore::exists(const std::string& hash) const {
    if (!isValidHash(hash)) {
        return false;  // 非法哈希必然查不到，直接回答"不存在"
    }
    std::error_code error;
    return fs::is_regular_file(pathFor(hash), error) && !error;
}

// ============================================================================
// storeBytes —— 存一段内容，返回它的哈希（★ 去重逻辑在这里）
// ============================================================================
// 流程：算指纹 -> 已经存在就直接返回 -> 不存在才真正写盘。
// 这个"先算再判"的顺序，就是内容寻址最漂亮的地方：
// 不需要查重表、不需要比较内容，一个文件是否存在就代表"内容是否已存在"。
std::string ObjectStore::storeBytes(const std::string& bytes) {
    const std::string hash = sha1Hex(bytes);
    if (exists(hash)) {
        return hash;  // 内容寻址的红利：同样的内容永远只落一份盘
    }

    // 是文本还是二进制？决定用哪种方式塞进 JSON。
    const bool text = isValidUtf8(bytes);
    // 对象的结构（也是契约的一部分）：
    //   type     —— blob 表示"这是一份文件内容"
    //   size     —— 原始字节数，还原后可以校验有没有丢数据
    //   encoding —— utf-8 表示 content 是原文；hex 表示 content 是十六进制串
    //   content  —— 内容本身
    nlohmann::json blob{
        {"type", "blob"},
        {"size", static_cast<std::uint64_t>(bytes.size())},
        {"encoding", text ? "utf-8" : "hex"},
        {"content", text ? bytes : toHex(bytes)},
    };
    // dump(2) = 序列化成文本，缩进 2 格。缩进只是为了人打开文件时好读，
    // 注意它不影响 id —— 因为 id 是按原始内容算的，不是按这段 JSON 文本算的。
    writeObjectFile(hash, blob.dump(2));
    return hash;
}

// ============================================================================
// storeFile —— 读磁盘上的一个文件并入库
// ============================================================================
// 为什么要先检查 is_regular_file？因为用户可能 add 一个目录、一个符号链接、
// 甚至一个不存在的路径 —— 这些都不该被当文件存进去。
std::string ObjectStore::storeFile(const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) { //防御性
        throw PathError("不是可存储的普通文件: " + file.string());
    }
    return storeBytes(readWholeFile(file));
}

// ============================================================================
// storeAt —— 按调用方给的哈希存 JSON（提交对象用这个）
// ============================================================================
// 为什么不自己算哈希？关键点：提交 id = SHA-1("规范字符串")，
// 而这里要写盘的文本是"JSON 序列化结果"，两者字节不同。
// 如果让本函数重新算，得到的哈希会和提交 id 不一致 —— 于是 refs 里记的 id
// 在 objects 里找不到，整个仓库就"断链"了。所以哈希必须由调用方给。
void ObjectStore::storeAt(const std::string& hash, const nlohmann::json& object) {
    writeObjectFile(hash, object.dump(2));  // pathFor 内部会校验哈希格式
}

// ============================================================================
// load —— 读对象，可能读不到（返回空）
// ============================================================================
// std::optional<nlohmann::json> 的语义：要么里面有值，要么是"什么都没有"。
// 调用方必须显式检查（object.has_value()），编译器不会让你忘记 —— 比返回
// 空指针安全得多（空指针可以随便解引用，一解就崩）。
std::optional<nlohmann::json> ObjectStore::load(const std::string& hash) const {
    std::error_code error;
    const fs::path path = pathFor(hash);
    if (!fs::is_regular_file(path, error) || error) {
        return std::nullopt;  // 文件不存在 —— 这是"正常结果"，不是错误
    }
    try {
        return nlohmann::json::parse(readWholeFile(path));
    } catch (const nlohmann::json::exception& parse_error) {
        // 文件存在但内容不是 JSON —— 这才是不正常的，必须报错
        throw ParseError("对象 " + hash + " 损坏（不是合法 JSON）：" + parse_error.what());
    }
}

// ============================================================================
// loadOrThrow —— 读对象，读不到就报错
// ============================================================================
// kind 是给错误消息用的分类词（"提交"、"文件内容"），让用户看到的是
// "提交对象在 objects/ 下找不到: 3fa1..."，而不是一句抽象的"找不到对象"。
nlohmann::json ObjectStore::loadOrThrow(const std::string& hash, const std::string& kind) const {
    const auto object = load(hash);
    if (!object.has_value()) {
        throw ObjectNotFoundError(kind + "对象在 objects/ 下找不到: " + hash);
    }
    return *object;  // * 是"取出 optional 里面的值"（调用前已经确认有值，所以安全）
}
//第三方库的异常（json::exception，英文，不知道哪个对象）
    //    ↓ catch 接住，取出 what()
//项目自己的异常（ParseError，带 E_PARSE 错误码，中文说明，带对象哈希）

// ============================================================================
// readBlobBytes —— 把一个 blob 对象还原成原始字节
// ============================================================================
// 这是 storeBytes 的严格逆过程：按 encoding 字段决定 content 怎么解读。
std::string ObjectStore::readBlobBytes(const std::string& hash) const {
    const nlohmann::json object = loadOrThrow(hash, "文件内容");
    // type 检查：这个哈希对应的必须是 blob。如果有人把"提交对象"的哈希
    // 传进来当文件内容用，这里就会拦住（否则会把提交 JSON 当成文件内容写回工作区）。
    if (object.value("type", std::string{}) != "blob") {
        throw ParseError("对象 " + hash + " 不是 blob，无法当作文件内容还原");
    }

    const std::string content = object.value("content", std::string{});
    const std::string encoding = object.value("encoding", std::string("utf-8"));  // 老数据默认按文本
    if (encoding == "utf-8") {
        return content;  // 文本直接返回
    }
    if (encoding == "hex") {
        return fromHex(content);  // 二进制先解码回字节
    }
    throw ParseError("未知的 blob 编码: " + encoding);
}

// ============================================================================
// restoreBlob —— 把 blob 写回工作区的一个文件（checkout / merge 用）
// ============================================================================
// 三步，恰好就是 AtomicFile 的标准用法：建临时文件 -> 写 -> 改名覆盖。
// 为什么要原子写？因为 checkout 时正在覆盖用户的工作区文件，
// 写到一半崩溃会留下一个内容损坏的源文件 —— 这比"什么都没做"糟糕得多。
void ObjectStore::restoreBlob(const std::string& hash, const fs::path& target) const {
    // 还原的目标可能位于还不存在的子目录里（如 checkout 到只在新分支才有的 src/ 下），
    // 所以这里先把父目录建好，再交给 AtomicFile 做原子替换。
    std::error_code error;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), error);
        if (error)
            throw PathError("无法创建目录 " + target.parent_path().string() + "：" + error.message());
    }
    AtomicFile file(target);
    file.write(readBlobBytes(hash));
    file.commit();
}

// ============================================================================
// count —— 统计对象总数（两层循环：先遍历桶目录，再遍历桶里的对象）
// ============================================================================
// 这么写而不是写一行递归，是为了能在中途出错时安全退出（检查 error 后 break）。
// 测试里用它验证去重：add 同一个文件两次，count 不应该增加。
std::size_t ObjectStore::count() const {
    std::error_code error;
    if (!fs::is_directory(dir_, error) || error) {
        return 0;  // 目录还没建（仓库没 init）—— 当成 0 个对象
    }
    std::size_t total = 0;
    for (const fs::directory_entry& bucket : fs::directory_iterator(dir_, error)) { // 第一层：桶目录 3f/、e7/ ...
        if (error) break; 
        if (!bucket.is_directory()) continue;  // 跳过不是目录的东西
        for (const fs::directory_entry& object : fs::directory_iterator(bucket.path(), error)) {  // 第二层：桶里的对象文件
            if (!error && object.is_regular_file()) ++total;
        }
    }
    return total;
}

// ============================================================================
// writeObjectFile —— 所有写盘动作的唯一出口

// ============================================================================
// 集中到一个函数的好处：原子性、目录创建、路径校验全都只写一次，
// 以后要加"写完记日志"之类的功能，也只改这一处。
void ObjectStore::writeObjectFile(const std::string& hash, const std::string& text) const {
    const fs::path target = pathFor(hash);  // 内部已做哈希校验
    std::error_code error;
    fs::create_directories(target.parent_path(), error);  // 桶目录（objects/ab/）按需创建
    if (error)
        throw PathError("ObjectStore: 无法创建对象目录 " + target.parent_path().string() + "：" + error.message());
    AtomicFile file(target);
    file.write(text);
    file.commit();
}

}  // namespace minigit
