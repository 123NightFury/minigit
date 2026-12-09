// ==========================================
// [AI-Generated Code] 生成工具：Claude (WorkBuddy)
// 功能描述：实现 .gitignore 规则解析、通配符匹配与父目录链判断 ｜ 人工修改：待补充
// ==========================================
#include "IgnoreRules.hpp"

#include <fstream>
#include <utility>

namespace minigit {
namespace {

/// 去掉首尾空白（行尾的空格经常是手滑打出来的）。
std::string trim(const std::string& text) {
    constexpr const char* kSpaces = " \t\r";
    const std::size_t begin = text.find_first_not_of(kSpaces);
    if (begin == std::string::npos) {
        return {};
    }
    const std::size_t end = text.find_last_not_of(kSpaces);
    return text.substr(begin, end - begin + 1);
}

/// 路径去掉开头的 "./"。
std::string normalize(const std::string& path) {
    std::string text = path;
    while (text.rfind("./", 0) == 0) {
        text.erase(0, 2);
    }
    return text;
}

}  // namespace

IgnoreRules IgnoreRules::builtin() {
    IgnoreRules rules;
    for (const char* pattern : {".minigit/", ".git/", "build/", "cmake-build-*/", "*.tmp"}) {
        rules.addPattern(pattern);
    }
    return rules;
}

IgnoreRules IgnoreRules::load(const fs::path& repo_root) {
    IgnoreRules rules = builtin();
    rules.loadFromFile(repo_root / ".gitignore");
    rules.loadFromFile(repo_root / ".minigitignore");
    return rules;
}

void IgnoreRules::loadFromFile(const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) {
        return;  // 没有这个文件是很正常的事
    }
    std::ifstream input(file, std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        addPattern(line);
    }
}

void IgnoreRules::addPattern(const std::string& raw_pattern) {
    std::string pattern = trim(raw_pattern);
    if (pattern.empty() || pattern[0] == '#') {
        return;  // 空行与注释行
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

bool IgnoreRules::globMatch(const std::string& pattern, const std::string& text) {
    if (pattern.empty()) {
        return text.empty();
    }

    if (pattern[0] == '*') {
        const bool cross_dir = pattern.size() > 1 && pattern[1] == '*';  // ** 跨目录，* 不跨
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

bool IgnoreRules::matches(const Rule& rule, const std::string& path, bool is_directory) {
    // 候选 = 路径自身 + 它的每一级父目录：build/ 一旦被忽略，build/a/b.o 也应被忽略
    std::vector<std::pair<std::string, bool>> candidates;
    candidates.emplace_back(path, is_directory);
    for (std::size_t pos = path.find('/'); pos != std::string::npos;
         pos = path.find('/', pos + 1)) {
        candidates.emplace_back(path.substr(0, pos), true);  // 父目录一定是目录
    }

    for (const auto& candidate : candidates) {
        if (rule.dir_only && !candidate.second) {
            continue;
        }
        if (globMatch(rule.pattern, candidate.first)) {
            return true;
        }
        if (rule.anchored) {
            continue;  // 锚定规则只认从仓库根开始的整段路径
        }
        // 非锚定：还可以从任意一级目录开始做后缀匹配（git 的"任意层级"语义）
        for (std::size_t pos = candidate.first.find('/'); pos != std::string::npos;
             pos = candidate.first.find('/', pos + 1)) {
            if (globMatch(rule.pattern, candidate.first.substr(pos + 1))) {
                return true;
            }
        }
    }
    return false;
}

bool IgnoreRules::ignored(const std::string& relative_path, bool is_directory) const {
    const std::string path = normalize(relative_path);
    if (path.empty()) {
        return false;
    }

    // 规则按顺序应用，后面的覆盖前面的（所以 !keep.txt 要写在 *.log 之后才有意义）
    bool result = false;
    for (const Rule& rule : rules_) {
        if (matches(rule, path, is_directory)) {
            result = !rule.negate;
        }
    }
    return result;
}

}  // namespace minigit
