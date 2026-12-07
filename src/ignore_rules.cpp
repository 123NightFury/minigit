// ==========================================
// [AI-Generated Code]
// 生成工具：Claude (WorkBuddy)
// 功能描述：实现 .gitignore 规则解析、通配符匹配与父目录链判断
// 人工修改：待补充
// ==========================================
#include "IgnoreRules.hpp"

#include <fstream>
#include <string>
#include <utility>

namespace minigit
{
namespace
{

/// 去掉首尾空白（.gitignore 里行尾的空格经常是手滑打出来的）。
std::string trim(const std::string& text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

/// 路径去掉开头的 "./"。
std::string normalize(const std::string& path)
{
    std::string text = path;
    while (text.rfind("./", 0) == 0) {
        text.erase(0, 2);
    }
    return text;
}

} // namespace

IgnoreRules IgnoreRules::builtin()
{
    IgnoreRules rules;
    rules.addPattern(".minigit/");
    rules.addPattern(".git/");
    rules.addPattern("build/");
    rules.addPattern("cmake-build-*/");
    rules.addPattern("*.tmp");
    return rules;
}

IgnoreRules IgnoreRules::load(const fs::path& repo_root)
{
    IgnoreRules rules = builtin();
    rules.loadFromFile(repo_root / ".gitignore");
    rules.loadFromFile(repo_root / ".minigitignore");
    return rules;
}

void IgnoreRules::loadFromFile(const fs::path& file)
{
    std::error_code error;
    if (!fs::is_regular_file(file, error) || error) {
        return; // 没有这个文件是很正常的事
    }

    std::ifstream input(file, std::ios::binary);
    if (!input) {
        return;
    }

    std::string line;
    while (std::getline(input, line)) {
        addPattern(line);
    }
}

void IgnoreRules::addPattern(const std::string& raw_pattern)
{
    std::string pattern = trim(raw_pattern);

    // 空行、注释行直接丢弃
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

bool IgnoreRules::globMatch(const std::string& pattern, const std::string& text)
{
    if (pattern.empty()) {
        return text.empty();
    }

    if (pattern[0] == '*')
    {
        // ** 可以跨越 '/'，* 不可以
        if (pattern.size() > 1 && pattern[1] == '*') {
            const std::string rest = pattern.substr(2);
            for (std::size_t i = 0; i <= text.size(); ++i) {
                if (globMatch(rest, text.substr(i))) {
                    return true;
                }
            }
            return false;
        }

        const std::string rest = pattern.substr(1);
        for (std::size_t i = 0; i <= text.size(); ++i)
        {
            if (globMatch(rest, text.substr(i))) {
                return true;
            }
            if (i < text.size() && text[i] == '/') {
                break; // 单星遇到 '/' 就结束，不能跨目录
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

bool IgnoreRules::matches(const Rule& rule, const std::string& path, bool is_directory)
{
    // 候选列表 = 路径自身 + 它的每一级父目录。
    // 因为 "build/" 一旦忽略了 build 目录，build/a/b.o 也应该被忽略。
    std::vector<std::pair<std::string, bool>> candidates;
    candidates.emplace_back(path, is_directory);

    for (std::size_t pos = path.find('/'); pos != std::string::npos; pos = path.find('/', pos + 1)) {
        candidates.emplace_back(path.substr(0, pos), true); // 父目录一定是目录
    }

    for (const auto& candidate : candidates)
    {
        const std::string& candidate_path = candidate.first;
        const bool candidate_is_dir = candidate.second;

        if (rule.dir_only && !candidate_is_dir) {
            continue;
        }

        if (rule.anchored)
        {
            if (globMatch(rule.pattern, candidate_path)) {
                return true;
            }
            continue;
        }

        // 非锚定：整个路径匹配，或从任意一级目录开始的后缀匹配（相当于 git 的 "任意层级"）
        if (globMatch(rule.pattern, candidate_path)) {
            return true;
        }
        for (std::size_t pos = candidate_path.find('/'); pos != std::string::npos;
             pos = candidate_path.find('/', pos + 1))
        {
            if (globMatch(rule.pattern, candidate_path.substr(pos + 1))) {
                return true;
            }
        }
    }
    return false;
}

bool IgnoreRules::ignored(const std::string& relative_path, bool is_directory) const
{
    const std::string path = normalize(relative_path);
    if (path.empty()) {
        return false;
    }

    // 规则按顺序应用，后面的覆盖前面的（所以 !keep.txt 写在 *.log 后面才有意义）
    bool result = false;
    for (const Rule& rule : rules_)
    {
        if (matches(rule, path, is_directory)) {
            result = !rule.negate;
        }
    }
    return result;
}

} // namespace minigit
