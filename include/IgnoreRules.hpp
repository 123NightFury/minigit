
// 功能描述：定义 IgnoreRules —— .gitignore 风格的忽略规则解析与通配符匹配 
// ==========================================
//
// ============================================================================
// 【这个文件是干什么的】—— 一句话：决定"哪些文件不许进暂存区"
  
// ============================================================================
//   问题：`minigit add -a` 要扫描整个工作区。如果连 .minigit/ 自己、build/ 里的
//   几十兆 .exe、编译器产生的 .o 都加进去，仓库会瞬间变大，而且每次提交都在变。
//   解决办法：写一份 .gitignore 清单，告诉程序哪些该无视。
//
//   .gitignore 的写法你肯定见过：
//       build/          <- 忽略 build 这个目录（连带里面所有东西）
//       *.o             <- 忽略所有 .o 文件
//       /dist           <- 只忽略根目录下的 dist，不管 src/dist
//       !keep.txt       <- 例外：这个文件即使上面被匹配了也别忽略
//       **/temp         <- 任意层级下的 temp
//
//   这个模块干的事：把上面这些文本"翻译"成规则，然后回答一个问题 ——
//   "路径 X 要不要忽略？"
//
// ============================================================================
// 【为什么这个模块适合"单独读"】
// ============================================================================
//   它是全项目唯一不依赖其它模块的纯算法模块：输入是字符串，输出是 bool，
//   没有任何文件读写、没有仓库状态。所以你完全可以在纸上推演它。
//   读完最爽的验证方式是：写几行 .gitignore，跑 `minigit status` 看效果。
//
// ============================================================================
// 【三个关键概念，先记住再看代码】
// ============================================================================
//   1) 规则有 4 个开关（就是下面 Rule 结构体里的 4 个 bool）：
//        negate   —— 这条是"例外"（以 ! 开头）
//        anchored —— 只从仓库根开始匹配（以 / 开头）
//        dir_only —— 只匹配目录（以 / 结尾）
//        pattern  —— 去掉上面这些符号之后，剩下的那个"模式"
//   2) 一条规则可以匹配"路径本身"，也可以匹配"路径的某一级父目录"。
//      因为 build/ 被忽略时，build/a/b.o 显然也该忽略。
//   3) 规则**按顺序覆盖**：后面的规则赢。所以 `!keep.txt` 必须写在 `*.log` 之后
//      才有效果（和真 Git 完全一致，这点很容易被新手搞反）。
// ============================================================================
#pragma once

#include <cstddef>      // std::size_t
#include <filesystem>   // fs::path
#include <string>       // std::string
#include <vector>       // std::vector：规则是"一串"，按顺序存

namespace minigit {

namespace fs = std::filesystem;

// ============================================================================
// 核心类：IgnoreRules
// ============================================================================
// 【为什么需要】add -a 要扫描整个工作区，若把 .minigit/、build/ 几十兆产物都塞进暂存区，
// 仓库会瞬间膨胀。支持的最简写法（覆盖日常 95% 用法）：
//     build/ 目录 ｜ *.o 通配 ｜ /dist 仅根目录 ｜ !keep.txt 取反 ｜ **/temp 任意层级
// 后面的规则优先于前面的规则，与 git 一致。
class IgnoreRules {
public:
    // 内建规则：即使你没写 .gitignore，这几类东西也永远不进暂存区。
    // 为什么必须内建？因为 .minigit/ 要是被自己 add 进去，会形成"仓库包含自己"
    // 的怪圈：每提交一次，仓库就变大一点，越滚越大。
    static IgnoreRules builtin();

    // 从仓库根读取 .gitignore 和 .minigitignore（内建规则始终先生效）。
    // 为什么还要支持 .minigitignore？因为这是本项目的"私有配置"，
    // 可以和真正的 Git 配置分开，避免你在这个仓库里用 git 时互相干扰。
    static IgnoreRules load(const fs::path& repo_root);

    // 追加一条规则（会解析 !、/、结尾 / 这些前缀后缀）。
    void addPattern(const std::string& pattern);

    /// 这个仓库相对路径是否应被忽略；is_directory 区分 "build/" 这种只针对目录的规则。
    /// 注意参数是"相对仓库根的路径"（如 "src/main.cpp"），不是绝对路径。
    bool ignored(const std::string& relative_path, bool is_directory) const;

    // 现在一共几条规则？测试和调试用（比如验证 .gitignore 里的行有没有被正确读进来）。
    std::size_t ruleCount() const noexcept { return rules_.size(); }

private:
    // 一条规则的内部表示。把"原始文本"拆成"模式 + 3 个开关"，
    // 匹配时就不用每次都去判断开头结尾的符号了 —— 这叫"提前解析，匹配时更简单"。
    struct Rule {
        std::string pattern;    ///< 去掉 ! 和结尾 / 之后的模式
        bool dir_only = false;  ///< 以 / 结尾：只匹配目录
        bool anchored = false;  ///< 以 / 开头：只从仓库根开始匹配
        bool negate = false;    ///< 以 ! 开头：把匹配到的重新纳入
    };

    /// 通配符匹配：* 不跨目录，** 跨目录，? 匹配单个非 '/' 字符。
    /// 这是整个文件的算法核心 —— 一个递归的字符串匹配函数（见 .cpp 第 89 行）。
    static bool globMatch(const std::string& pattern, const std::string& text);

    /// 单条规则是否命中该路径（含父目录链判断）。
    static bool matches(const Rule& rule, const std::string& path, bool is_directory);

    // 读一个文件里的所有行，逐行 addPattern。文件不存在就安静返回。
    void loadFromFile(const fs::path& file);

    // 所有规则，按文件里出现的顺序存。顺序很重要（后写的覆盖先写的）。
    std::vector<Rule> rules_;
};

}  // namespace minigit
