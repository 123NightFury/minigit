#include "ArgumentParser.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "Encoding.hpp"
#include "Exceptions.hpp"

namespace minigit {
    namespace {

        /// 一个 UTF-8 码点占几个字节（用于让中文短选项也能正确报错，而不是被拆成半个字符）。
        std::size_t utf8CharLen(unsigned char lead) {
            if (lead < 0x80) return 1;
            if ((lead & 0xE0) == 0xC0) return 2;
            if ((lead & 0xF0) == 0xE0) return 3;
            if ((lead & 0xF8) == 0xF0) return 4;
            return 1;
        }

        /// 从捆绑的短选项串里切出下一个码点，例如 "av" -> "a"、"中x" -> "中"。
        std::string nextShortName(const std::string& text, std::size_t& cursor) {
            const unsigned char lead = static_cast<unsigned char>(text[cursor]);
            const std::size_t len = utf8CharLen(lead);
            const std::string one = text.substr(cursor, len);
            cursor += len;
            return one;
        }

    }  // namespace


    void ParsedArgs::setCanonical(std::string name, std::string canonical) {
        canonical_of_[std::move(name)] = std::move(canonical);
    }

    void ParsedArgs::bump(const std::string& name) {
        ++occurrences_[canonical_of_.count(name) ? canonical_of_[name] : name];
    }

    void ParsedArgs::setValue(const std::string& name, const std::string& value) {
        const std::string canonical = canonical_of_.count(name) ? canonical_of_[name] : name;
        values_[canonical] = value;
        ++occurrences_[canonical];
    }

    void ParsedArgs::addPositional(const std::string& value) {
        positional_.push_back(value);
    }

    int ParsedArgs::count(const std::string& name) const {
        const auto alias = canonical_of_.find(name);
        const std::string canonical = alias != canonical_of_.end() ? alias->second : name;
        const auto it = occurrences_.find(canonical);
        return it == occurrences_.end() ? 0 : it->second;
    }

    std::string ParsedArgs::optionOr(const std::string& name, const std::string& fallback) const {
        const auto alias = canonical_of_.find(name);
        const std::string canonical = alias != canonical_of_.end() ? alias->second : name;
        const auto it = values_.find(canonical);
        return it == values_.end() ? fallback : it->second;
    }


    ArgumentParser& ArgumentParser::flag(std::string short_name, std::string long_name) {
        if (short_name.empty() && long_name.empty())
            throw UsageError("ArgumentParser 注册失败：开关至少要有短名或长名之一");

        Spec spec{ Kind::Flag, long_name.empty() ? short_name : long_name };
        if (!long_name.empty()) by_long_[long_name] = spec;
        if (!short_name.empty()) by_short_[short_name] = spec;
        canonical_of_[spec.canonical] = spec.canonical;
        return *this;
    }

    ArgumentParser& ArgumentParser::option(std::string short_name, std::string long_name) {
        if (short_name.empty() && long_name.empty())
            throw UsageError("ArgumentParser 注册失败：选项至少要有短名或长名之一");

        Spec spec{ Kind::Option, long_name.empty() ? short_name : long_name };
        if (!long_name.empty()) by_long_[long_name] = spec;
        if (!short_name.empty()) by_short_[short_name] = spec;
        canonical_of_[spec.canonical] = spec.canonical;
        return *this;
    }

    ArgumentParser& ArgumentParser::alias(const std::string& canonical, std::string short_name, std::string long_name) {
        // 先确认目标存在（长名或短名任一形式命中即可），否则属于代码笔误，尽早暴露。
        const bool known = by_long_.count(canonical) != 0 || by_short_.count(canonical) != 0;
        if (!known)
            throw UsageError("ArgumentParser 别名注册失败：没有名为 " + canonical + " 的选项");

        if (!long_name.empty()) {
            by_long_[long_name] = by_long_.count(canonical) ? by_long_[canonical] : by_short_[canonical];
            canonical_of_[long_name] = canonical;
        }
        if (!short_name.empty()) {
            by_short_[short_name] = by_short_.count(canonical) ? by_short_[canonical] : by_long_[canonical];
            canonical_of_[short_name] = canonical;
        }
        return *this;
    }

    const ArgumentParser::Spec& ArgumentParser::lookupLong(const std::string& name) const {
        const auto it = by_long_.find(name);
        if (it == by_long_.end()) throw UsageError("未知选项: --" + name);
        return it->second;
    }

    const ArgumentParser::Spec& ArgumentParser::lookupShort(const std::string& name) const {
        const auto it = by_short_.find(name);
        if (it == by_short_.end()) throw UsageError("未知选项: -" + name);
        return it->second;
    }

    ParsedArgs ArgumentParser::parse(const std::vector<std::string>& tokens) const {
        ParsedArgs result;
        // 把「任意写法 -> 规范名」的映射交给结果对象，这样调用方用 -m 还是 --message 都能取到值。
        for (const auto& entry : by_long_) result.setCanonical(entry.first, entry.second.canonical);
        for (const auto& entry : by_short_) result.setCanonical(entry.first, entry.second.canonical);

        bool options_done = false;  // 见到 "--" 之后不再解释任何选项
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            const std::string& token = tokens[i];

            if (options_done) {
                result.addPositional(token);
                continue;
            }
            if (token == "--") {
                options_done = true;
                continue;
            }

            // ---- 长选项：--name / --name=value ----
            if (token.size() > 2 && token[0] == '-' && token[1] == '-') {
                const std::string body = token.substr(2);
                const std::size_t eq = body.find('=');
                const std::string name = eq == std::string::npos ? body : body.substr(0, eq);
                const bool inline_value = eq != std::string::npos;
                const Spec& spec = lookupLong(name);

                if (spec.kind == Kind::Flag) {
                    if (inline_value)
                        throw UsageError("--" + name + " 是开关，不接受参数值");
                    result.bump(spec.canonical);
                }
                else if (inline_value) {
                    result.setValue(spec.canonical, body.substr(eq + 1));  // --message=文本，空串也是合法值
                }
                else {
                    if (i + 1 >= tokens.size())
                        throw UsageError("--" + name + " 后面缺少参数值");
                    result.setValue(spec.canonical, tokens[++i]);
                }
                continue;
            }

            // ---- 短选项：-a / -av 捆绑 / -m文本 连写 ----
            if (token.size() > 1 && token[0] == '-') {
                std::size_t cursor = 1;
                while (cursor < token.size()) {
                    const std::string one = nextShortName(token, cursor);
                    const Spec& spec = lookupShort(one);

                    if (spec.kind == Kind::Flag) {
                        result.bump(spec.canonical);
                        continue;
                    }
                    const std::string rest = token.substr(cursor);
                    if (!rest.empty()) {
                        result.setValue(spec.canonical, rest);  // -m"第一次提交"
                        break;
                    }
                    if (i + 1 >= tokens.size())
                        throw UsageError("-" + one + " 后面缺少参数值");
                    result.setValue(spec.canonical, tokens[++i]);
                    break;
                }
                continue;
            }

            // ---- 位置参数（含裸 "-"，git 也把它当文件名） ----
            result.addPositional(token);
        }

        return result;
    }

    ParsedArgs ArgumentParser::parse(int argc, char** argv) const {
        std::vector<std::string> tokens;
        tokens.reserve(argc > 0 ? static_cast<std::size_t>(argc - 1) : 0);
        for (int i = 1; i < argc; ++i) {
            // Windows 传进来的参数是 GBK 编码，先转 UTF-8 再进业务逻辑，
            // 否则中文提交说明会让 JSON 序列化直接抛异常（沿用 A 在 cli.cpp 里的处理）。
            tokens.push_back(argv[i] ? toUtf8(argv[i]) : std::string());
        }
        return parse(tokens);
    }

}  // namespace minigit