// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：定义 IgnoreRules —— .gitignore 风格的忽略规则解析与通配符匹配 ｜ 人工修改：待补充
// ==========================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace minigit {

namespace fs = std::filesystem;

/// 忽略规则集合（对应仓库根目录的 .gitignore）。
/// 【为什么需要】add -a 要扫描整个工作区，若把 .minigit/、build/ 几十兆产物都塞进暂存区，
/// 仓库会瞬间膨胀。支持的最简写法（覆盖日常 95% 用法）：
///     build/ 目录 ｜ *.o 通配 ｜ /dist 仅根目录 ｜ !keep.txt 取反 ｜ **/temp 任意层级
/// 后面的规则优先于前面的规则，与 git 一致。
class IgnoreRules {
public:
    /// 内建规则：.minigit/、.git/、build/、cmake-build-*/、*.tmp 永远不进暂存区。
    static IgnoreRules builtin();

    /// 读取 repo_root/.gitignore 与 .minigitignore（内建规则始终生效）。
    static IgnoreRules load(const fs::path& repo_root);

    void addPattern(const std::string& pattern);

    /// 这个仓库相对路径是否应被忽略；is_directory 区分 "build/" 这种只针对目录的规则。
    bool ignored(const std::string& relative_path, bool is_directory) const;

    std::size_t ruleCount() const noexcept { return rules_.size(); }

private:
    struct Rule {
        std::string pattern;    ///< 去掉 ! 和结尾 / 之后的模式
        bool dir_only = false;  ///< 以 / 结尾：只匹配目录
        bool anchored = false;  ///< 以 / 开头：只从仓库根开始匹配
        bool negate = false;    ///< 以 ! 开头：把匹配到的重新纳入
    };

    /// 通配符匹配：* 不跨目录，** 跨目录，? 匹配单个非 '/' 字符。
    static bool globMatch(const std::string& pattern, const std::string& text);

    /// 单条规则是否命中该路径（含父目录链判断）。
    static bool matches(const Rule& rule, const std::string& path, bool is_directory);

    void loadFromFile(const fs::path& file);

    std::vector<Rule> rules_;
};

}  // namespace minigit
