// IgnoreRules：加载 .gitignore / .minigitignore，判断相对路径是否应被忽略。

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace minigit {

namespace fs = std::filesystem;

// 规则按添加顺序生效，后匹配的规则覆盖先前的匹配结果。
class IgnoreRules {
public:

    // 内建规则：.minigit/、.git/、build/、cmake-build-*/、*.tmp。
    static IgnoreRules builtin();

    // 加载顺序：builtin() → .gitignore → .minigitignore。
    static IgnoreRules load(const fs::path& repo_root);

    // 解析一行规则：支持 ! 取反、开头 / 锚定、结尾 / 仅匹配目录。
    void addPattern(const std::string& pattern);

    // 判断路径是否被忽略；is_directory 用于目录专用规则。
    bool ignored(const std::string& relative_path, bool is_directory) const;

    // 当前规则条数（测试用）。
    std::size_t ruleCount() const noexcept { return rules_.size(); }

private:

    // 单条规则：glob 模式加三个修饰开关。
    struct Rule {
        std::string pattern;  // 去掉修饰符后的 glob 模式
        bool dir_only = false;  // 仅匹配目录（原规则以 / 结尾）
        bool anchored = false;  // 仅锚定仓库根（原规则以 / 开头）
        bool negate = false;    // 取反：命中后改为不忽略（原规则以 ! 开头）
    };

    // 递归通配符匹配：* 不跨 /，** 跨目录，? 匹配单个非 / 字符。
    static bool globMatch(const std::string& pattern, const std::string& text);

    // 判断一条规则是否命中路径（同时考虑父目录与非锚定后缀）。
    static bool matches(const Rule& rule, const std::string& path, bool is_directory);

    // 读取忽略文件，逐行调用 addPattern。
    void loadFromFile(const fs::path& file);

    std::vector<Rule> rules_;  // 按加载顺序保存的规则
};

}
