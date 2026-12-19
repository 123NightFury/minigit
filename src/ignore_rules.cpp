
// 功能描述：实现 .gitignore 规则解析、通配符匹配与父目录链判断 
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— IgnoreRules 的"后厨"
// ============================================================================
//   按阅读顺序，一共 7 个函数，建议这个顺序看：
//     第 14 行  trim          —— 去掉行首行尾空白（工具）
//     第 25 行  normalize     —— 去掉开头的 "./"（工具）
//     第 62 行  buildin/load/addPattern —— 把文本变成规则（解析）
//     第 89 行  globMatch     —— ★ 通配符匹配（算法核心，最值得读）
//     第 121 行 matches       —— 一条规则是否命中某路径（含父目录判断）
//     第 151 行 ignored       —— 对外入口：给一个路径，回答忽不忽略
//
// ============================================================================
// 【看懂 globMatch 的两个预备知识】
// ============================================================================
//   ① 递归写法的思路：每次都处理"模式的第一个字符"和"文本的第一个字符"，
//      然后交给"剩下的部分"继续判断。终结条件是模式用完（此时文本也必须用完）。
//   ② * 和 ** 的区别：
//        *  可以匹配任意多个字符，但不能跨过 /（只在本级目录内匹配）
//        ** 可以跨过 /，也就是"任意层级"
//      所以 `*.o` 只匹配 "a.o"，不匹配 "build/a.o"；
//      而 `**/temp` 能匹配 "a/temp"、"a/b/temp"。
// ============================================================================
#include "IgnoreRules.hpp"

#include <fstream>  // std::ifstream / std::getline
#include <utility>  // std::pair

namespace minigit {
namespace {

/// 去掉首尾空白（行尾的空格经常是手滑打出来的）。
/// 为什么需要？因为 ".gitignore" 里 "*.log   " 这种行很常见，
/// 不 trim 的话模式会变成 "*.log   "（末尾 3 个空格），永远匹配不上任何文件。
std::string trim(const std::string& text) {
    constexpr const char* kSpaces = " \t\r";  // 空格、制表符、回车（Windows 换行是 \r\n，getline 只吃掉 \n）
    const std::size_t begin = text.find_first_not_of(kSpaces);  // 第一个非空白字符的位置
    if (begin == std::string::npos) {  // npos 表示"没找到" -> 整行都是空白
        return {};
    }
    const std::size_t end = text.find_last_not_of(kSpaces);  // 最后一个非空白字符的位置
    return text.substr(begin, end - begin + 1);
}

/// 路径去掉开头的 "./"。
/// 为什么？因为 "./a.txt" 和 "a.txt" 是同一个文件，但字符串比较不认。
/// while 而不是 if：万一有人写成 ".//a.txt" 也要能处理干净。
std::string normalize(const std::string& path) {
    std::string text = path;
    while (text.rfind("./", 0) == 0) {  // rfind(子串, 0)==0 的意思是"是否以它开头"，从0往前找只可能是0
        text.erase(0, 2);
    }
    return text;
}

}  // namespace

// ============================================================================
// builtin —— 内建规则（不需要用户配置就自动生效的 5 条）
// ============================================================================
// 为什么这几条必须硬编码？
//   .minigit/  —— 仓库自己的元数据，要是被提交进去会"自我包含"，越滚越大
//   .git/      —— 如果这个目录同时还是个真 git 仓库，别把它的内部文件也存进来
//   build/     —— 编译产物，几秒就能重新生成，没人想提交 .exe/.o
//   cmake-build-*/  —— CLion 等 IDE 自动生成的构建目录（带星号是因为名字会变）
//   *.tmp      —— AtomicFile 写盘时的临时文件，绝不该进仓库
IgnoreRules IgnoreRules::builtin() {
    IgnoreRules rules;
    // 用初始化列表遍历 5 个字符串，比写 5 行 addPattern 干净
    for (const char* pattern : {".minigit/", ".git/", "build/", "cmake-build-*/", "*.tmp"}) {
        rules.addPattern(pattern);
    }
    return rules;
}

// ============================================================================
// load —— 内建规则 + 两个配置文件里的规则
// ============================================================================
// 顺序决定了优先级：内建规则在最前，所以用户写的规则（后加载）可以覆盖它们。
// 例如用户在 .gitignore 里写 "!build/" 就能把 build 目录重新纳入 —— 虽然不建议。
IgnoreRules IgnoreRules::load(const fs::path& repo_root) {
    IgnoreRules rules = builtin();
    rules.loadFromFile(repo_root / ".gitignore");     // 先读通用的
    rules.loadFromFile(repo_root / ".minigitignore"); // 再读本项目的（优先级更高）
    return rules;
}

// ============================================================================
// loadFromFile —— 逐行读文件，每行当一条规则
// ============================================================================
void IgnoreRules::loadFromFile(const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) {
        return;  // 没有这个文件是很正常的事（大多数仓库根本没写 .gitignore）
    }
    std::ifstream input(file, std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {  // getline 每次读一行，读到文件尾为止
        addPattern(line);                // 空行、注释行会在 addPattern 里被过滤掉
    }
}

// ============================================================================
// addPattern —— 把一行文本拆成"模式 + 3 个开关"（解析的核心）
// ============================================================================
// 举例，一行 "!/dist/"，处理顺序很关键：
//   ① 先看是不是 ! -> negate=true，剩下 "/dist/"
//   ② 再看是不是 / 开头 -> anchored=true，剩下 "dist/"
//   ③ 最后看是不是 / 结尾 -> dir_only=true，剩下 "dist"
//   最终：规则 = { pattern:"dist", dir_only:true, anchored:true, negate:true }，从仓库根算起、正好叫 dist 的那个目录及其下面全部内容，不要忽略
// 这个顺序不能乱：必须先剥 ! 再剥 /（因为 "!/dist" 的两个符号是不同位置）。
void IgnoreRules::addPattern(const std::string& raw_pattern) {
    std::string pattern = trim(raw_pattern);
    if (pattern.empty() || pattern[0] == '#') {
        return;  // 空行与注释行（# 开头的行是给人看的说明）
    }

    Rule rule;
    if (pattern[0] == '!') {          // ① 取反标记
        rule.negate = true;
        pattern.erase(0, 1);          // erase(0,1) = 删掉第 0 个字符
    }
    if (!pattern.empty() && pattern[0] == '/') {  // ② 锚定标记（"!x" 之后可能已经空了）
        rule.anchored = true;
        pattern.erase(0, 1);
    }
    if (!pattern.empty() && pattern.back() == '/') {  // ③ 目录限定标记
        rule.dir_only = true;
        pattern.pop_back();                            // 删掉最后一个字符
    }
    if (pattern.empty()) {
        return;  // 只剩符号没有内容（比如单独一个 "!"），当无效行丢掉
    }

    rule.pattern = pattern;
    rules_.push_back(rule);  // 追加到末尾：保留顺序 = 保留优先级
}

// ============================================================================
// globMatch —— 通配符匹配，递归实现
// ============================================================================
// 输入：pattern 是模式（可能含 * ** ?），text 是要检查的路径串
//* 匹配任意多个字符，不跨目录  ** 匹配任意多个字符，可跨目录  ? 匹配一个非 / 字符
// 输出：整段 pattern 能否匹配整段 text
//
// 递归的三个分支，分别对应三种"当前字符"：
//   分支 1：当前是 * —— 要尝试"吃掉 0 个、1 个、2 个……字符"
//   分支 2：当前是 ? —— 吃掉正好 1 个字符（不能是 /）
//   分支 3：当前是普通字符 —— 必须和文本首字符一模一样
bool IgnoreRules::globMatch(const std::string& pattern, const std::string& text) {
    // 终结条件：模式用完了。此时文本也必须用完，才算完全匹配。
    if (pattern.empty()) {
        return text.empty();
    }

    if (pattern[0] == '*') {
        const bool cross_dir = pattern.size() > 1 && pattern[1] == '*';  // ** 跨目录，* 不跨
        // rest = 去掉 * 或 ** 之后剩下的模式
        // cross_dir ? 2 : 1 的意思是：是两个星就去掉 2 个字符，一个星就去掉 1 个
        const std::string rest = pattern.substr(cross_dir ? 2 : 1);
        // 关键：* 可以匹配"任意长度"，所以枚举它吃掉几个字符（i = 0,1,2,...），
        // 每种情况都试一次，只要有一种能让"剩下的模式和剩下的文本"匹配成功就行。
        for (std::size_t i = 0; i <= text.size(); ++i) {
            if (globMatch(rest, text.substr(i))) {
                return true;  // 找到一种可行切法，模式不变，切文本
            }
            // 单星不跨目录：一旦吃掉的下一个字符是 /，就必须停手（不允许越过目录边界）
            if (!cross_dir && i < text.size() && text[i] == '/') {
                break;
            }
        }
        return false;  // 所有切法都试过了，不行
    }

    if (pattern[0] == '?') {
        // ? 要求文本还有字符，且这个字符不是 /（? 也是"单个非目录分隔符字符"）
        if (text.empty() || text[0] == '/') {
            return false;
        }
        return globMatch(pattern.substr(1), text.substr(1));  // 双方各吃掉一个，继续比
    }

    // 普通字符：必须完全相等，否则这条规则不可能命中
    if (text.empty() || pattern[0] != text[0]) {
        return false;
    }
    return globMatch(pattern.substr(1), text.substr(1));//递归实现，每次比第一位
}

// ============================================================================
// matches —— 一条规则是否命中某个路径
// ============================================================================
// 难点在于"父目录链"。举个例子：规则是 dir_only 的 "build"，
// 现在要判断 "build/a/b.o" 忽不忽略。
// 这个路径本身是文件，直接拿 "build" 去匹配 "build/a/b.o" 是不成的，
// 但它有个父目录叫 "build"，而那个父目录确实该被忽略 —— 于是里面的东西也忽略。
// 所以先造一张"候选表"：路径自己 + 每一级父目录。
bool IgnoreRules::matches(const Rule& rule, const std::string& path, bool is_directory) {
    // 候选 = 路径自身 + 它的每一级父目录：build/ 一旦被忽略，build/a/b.o 也应被忽略
    // pair 的第一个是路径字符串，第二个是"这是不是个目录"
    std::vector<std::pair<std::string, bool>> candidates;//pair绑定，里面有路径和判断的布尔值
    candidates.emplace_back(path, is_directory);  // 第一个候选：路径本身，emplace可以打包传入，pushback不行，不合适
    for (std::size_t pos = path.find('/'); pos != std::string::npos;
         pos = path.find('/', pos + 1)) {
        // substr(0, pos) 取到某个 / 之前的部分，逐级往上剥：
        // "a/b/c.o" -> "a"、"a/b"（它们一定是目录，所以第二个参数是 true）
        candidates.emplace_back(path.substr(0, pos), true);  // 父目录一定是目录
    }

    for (const auto& candidate : candidates) {
        if (rule.dir_only && !candidate.second) {
            continue;  // 规则说"只匹配目录"，而当前候选是个文件 -> 这条候选跳过
        }
        if (globMatch(rule.pattern, candidate.first)) {
            return true;  // 整段匹配成功
        }
        if (rule.anchored) {
            continue;  // 锚定规则只认从仓库根开始的整段路径，不允许后面那种"后缀匹配"，如果没有这一句，可能会误判anchor类的规则
        }
        // 非锚定：还可以从任意一级目录开始做后缀匹配（git 的"任意层级"语义）
        // 例：规则 "temp"（无 / 前缀）应该能匹配 "a/b/temp"，
        //     办法是把 "a/b/temp" 依次截成 "b/temp"、"temp" 再比。
        for (std::size_t pos = candidate.first.find('/'); pos != std::string::npos;
             pos = candidate.first.find('/', pos + 1)) {
            if (globMatch(rule.pattern, candidate.first.substr(pos + 1))) {
                return true;
            }
        }
    }
    return false;
}

// ============================================================================
// ignored —— 对外唯一入口："这个路径要不要忽略？"
// ============================================================================
// 注意：这里不 return 第一次命中的结果，而是"一路记着最后一次命中的结果"。
// 因为规则是**后面的覆盖前面的**，所以必须把全部规则走完，取最后一个。
bool IgnoreRules::ignored(const std::string& relative_path, bool is_directory) const {
    const std::string path = normalize(relative_path);
    if (path.empty()) {
        return false;  // 空路径（比如仓库根）永远不忽略
    }

    // 规则按顺序应用，后面的覆盖前面的（所以 !keep.txt 要写在 *.log 之后才有意义）
    bool result = false;  // 默认"不忽略"：没命中任何规则的文件当然要纳入
    for (const Rule& rule : rules_) {
        if (matches(rule, path, is_directory)) {
            result = !rule.negate;  // negate=true（! 开头的例外规则）-> 结果变 false,只要前面的有false这个result就变false，最后有！兜底
        }
    }
    return result;
}

}  // namespace minigit
