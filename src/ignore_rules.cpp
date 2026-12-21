// IgnoreRules 实现：规则解析、通配符递归匹配与忽略判定。

#include "IgnoreRules.hpp"

#include <fstream>
#include <utility>

namespace minigit {
namespace {

// 去掉行首尾的空格、Tab、CR。
std::string trim(const std::string& text) {
    constexpr const char* kSpaces = " \t\r";
    const std::size_t begin = text.find_first_not_of(kSpaces);
    if (begin == std::string::npos) {
        return {};
    }
    const std::size_t end = text.find_last_not_of(kSpaces);
    return text.substr(begin, end - begin + 1);
}

// 去掉开头的 "./"。
std::string normalize(const std::string& path) {
    std::string text = path;
    while (text.rfind("./", 0) == 0) {
        text.erase(0, 2);
    }
    return text;
}

}

// 内建默认忽略规则。
IgnoreRules IgnoreRules::builtin() {
    IgnoreRules rules;

    for (const char* pattern : {".minigit/", ".git/", "build/", "cmake-build-*/", "*.tmp"}) {
        rules.addPattern(pattern);
    }
    return rules;
}

// 依次加载内建规则、.gitignore、.minigitignore（后加载的优先）。
IgnoreRules IgnoreRules::load(const fs::path& repo_root) {
    IgnoreRules rules = builtin();
    rules.loadFromFile(repo_root / ".gitignore");
    rules.loadFromFile(repo_root / ".minigitignore");
    return rules;
}

// 文件不存在直接返回，否则逐行解析。
void IgnoreRules::loadFromFile(const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) {
        return;
    }
    std::ifstream input(file, std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        addPattern(line);
    }
}

// 解析一行规则：跳过空行和 # 注释，识别 !、开头 /、结尾 / 三个修饰符。
void IgnoreRules::addPattern(const std::string& raw_pattern) {
    std::string pattern = trim(raw_pattern);
    if (pattern.empty() || pattern[0] == '#') {
        return;
    }

    Rule rule;
    if (pattern[0] == '!') {
        rule.negate = true;
        pattern.erase(0, 1);
    }
    if (!pattern.empty() && pattern[0] == '/') {
        rule.anchored = true;
        pattern.erase(0, 1);
    }
    if (!pattern.empty() && pattern.back() == '/') {
        rule.dir_only = true;
        pattern.pop_back();
    }
    if (pattern.empty()) {
        return;
    }

    rule.pattern = pattern;
    rules_.push_back(rule);
}

// 递归匹配：* 匹配任意非 / 字符，** 可跨目录，? 匹配单个非 / 字符。
bool IgnoreRules::globMatch(const std::string& pattern, const std::string& text) {

    if (pattern.empty()) {
        return text.empty();
    }

    // 枚举 * 吃掉 0..n 个字符的所有切法；单个 * 遇到 / 即停止。
    if (pattern[0] == '*') {
        const bool cross_dir = pattern.size() > 1 && pattern[1] == '*';

        const std::string rest = pattern.substr(cross_dir ? 2 : 1);

        for (std::size_t i = 0; i <= text.size(); ++i) {
            if (globMatch(rest, text.substr(i))) {
                return true;
            }

            if (!cross_dir && i < text.size() && text[i] == '/') {
                break;
            }
        }
        return false;
    }

    // ? 恰好匹配一个非 / 字符。
    if (pattern[0] == '?') {

        if (text.empty() || text[0] == '/') {
            return false;
        }
        return globMatch(pattern.substr(1), text.substr(1));
    }

    if (text.empty() || pattern[0] != text[0]) {
        return false;
    }
    return globMatch(pattern.substr(1), text.substr(1));
}

// 候选集合：路径本身、各级父目录，以及非锚定规则下的各级后缀名。
bool IgnoreRules::matches(const Rule& rule, const std::string& path, bool is_directory) {

    // 收集路径本身及各级父目录（父目录按目录处理）。
    std::vector<std::pair<std::string, bool>> candidates;
    candidates.emplace_back(path, is_directory);
    for (std::size_t pos = path.find('/'); pos != std::string::npos;
         pos = path.find('/', pos + 1)) {

        candidates.emplace_back(path.substr(0, pos), true);
    }

    for (const auto& candidate : candidates) {
        if (rule.dir_only && !candidate.second) {
            continue;
        }
        if (globMatch(rule.pattern, candidate.first)) {
            return true;
        }
        if (rule.anchored) {
            continue;
        }

        for (std::size_t pos = candidate.first.find('/'); pos != std::string::npos;
             pos = candidate.first.find('/', pos + 1)) {
            if (globMatch(rule.pattern, candidate.first.substr(pos + 1))) {
                return true;
            }
        }
    }
    return false;
}

// 按顺序应用规则，最后一条命中的规则决定是否忽略（支持 ! 取反）。
bool IgnoreRules::ignored(const std::string& relative_path, bool is_directory) const {
    const std::string path = normalize(relative_path);
    if (path.empty()) {
        return false;
    }

    bool result = false;
    for (const Rule& rule : rules_) {
        if (matches(rule, path, is_directory)) {
            result = !rule.negate;
        }
    }
    return result;
}

}
