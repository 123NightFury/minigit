// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：定义 IgnoreRules —— .gitignore 风格的忽略规则解析与通配符匹配
// 人工修改：待补充
// ==========================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace minigit
{

namespace fs = std::filesystem;

/// 忽略规则集合（对应仓库根目录的 .gitignore）。
///
/// 【为什么需要它】
/// `add -a` 要扫描整个工作区。如果连 .minigit/ 自己、build/ 编译产物、
/// 几十兆的临时文件都塞进暂存区，仓库会瞬间膨胀，提交记录也没法看。
///
/// 【支持的写法】（最简实现，覆盖日常 95% 的用法）
///     build/       忽略名为 build 的目录（以及它下面的一切）
///     *.o          忽略所有 .o 结尾的文件
///     /dist        只忽略仓库根下的 dist，不管 src/dist
///     !keep.txt    取反：前面被忽略的 keep.txt 又要回来
///     **/temp      任意层级下的 temp
/// 后面出现的规则优先于前面出现的规则，和 git 一致。
class IgnoreRules
{
public:
    /// 项目内建规则：.minigit/、.git/、build/ 永远不进暂存区。
    static IgnoreRules builtin();

    /// 读取 repo_root/.gitignore 与 repo_root/.minigitignore（内建规则始终生效）。
    static IgnoreRules load(const fs::path& repo_root);

    /// 追加一条规则（测试与文件内联使用）。
    void addPattern(const std::string& pattern);

    /// 这个仓库相对路径是否应被忽略。
    /// is_directory 用于区分 "build/" 这种只针对目录的规则。
    bool ignored(const std::string& relative_path, bool is_directory) const;

    std::size_t ruleCount() const noexcept
    {
        return rules_.size();
    }

private:
    struct Rule
    {
        std::string pattern;      ///< 去掉 ! 和结尾 / 之后的模式
        bool dir_only = false;    ///< 以 / 结尾：只匹配目录
        bool anchored = false;    ///< 以 / 开头：只从仓库根开始匹配
        bool negate = false;      ///< 以 ! 开头：把匹配到的重新纳入
    };

    /// 通配符匹配：* 不跨目录，** 跨目录，? 匹配单个非 '/' 字符。
    static bool globMatch(const std::string& pattern, const std::string& text);

    /// 单条规则是否命中该路径（含父目录链判断）。
    static bool matches(const Rule& rule, const std::string& path, bool is_directory);

    /// 从文件里逐行读规则，忽略空行和 # 注释。
    void loadFromFile(const fs::path& file);

    std::vector<Rule> rules_;
};

} // namespace minigit
