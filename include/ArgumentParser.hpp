#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace minigit {

    class ParsedArgs {
    public:
        /// 位置参数（选项与开关之外的 token），保持出现顺序。
        const std::vector<std::string>& positional() const noexcept { return positional_; }

        /// 该选项/开关是否在命令行上出现过（值可能是空串，所以用出现与否判断）。
        bool present(const std::string& name) const noexcept { return count(name) > 0; }

        /// 出现次数，用于支持 -vv 这类叠加语义；未注册的名字恒为 0。
        int count(const std::string& name) const;

        /// 取带值选项的值；未出现时返回 fallback。
        std::string optionOr(const std::string& name, const std::string& fallback = std::string()) const;

        /// 开关是否被点亮（等价于 present，但读 CLI 代码时语义更清楚）。
        bool flag(const std::string& name) const { return present(name); }

        // ---- 由 ArgumentParser 填充，调用方不需要直接用 ----
        void setCanonical(std::string name, std::string canonical);
        void bump(const std::string& canonical);
        void setValue(const std::string& canonical, const std::string& value);
        void addPositional(const std::string& value);

    private:
        std::vector<std::string> positional_;
        std::map<std::string, std::string> values_;       ///< 规范名 -> 最后一次的值
        std::map<std::string, int> occurrences_;          ///< 规范名 -> 出现次数
        std::map<std::string, std::string> canonical_of_; ///< 任意写法（长名/别名/短名）-> 规范名
    };

    class ArgumentParser {
    public:
        ArgumentParser() = default;

        /// 注册一个无值开关。short_name 为空串表示只有长名形式。
        ArgumentParser& flag(std::string short_name, std::string long_name);

        /// 注册一个带值选项。
        ArgumentParser& option(std::string short_name, std::string long_name);

        /// 给已经注册过的选项再加一个别名（如 --msg -> message）。alias 找不到注册项时抛 UsageError。
        ArgumentParser& alias(const std::string& canonical, std::string short_name, std::string long_name);

        /// 解析 argv（跳过 argv[0]）。会先经 toUtf8 把 Windows 的 GBK 参数转成 UTF-8。
        ParsedArgs parse(int argc, char** argv) const;

        /// 解析已经转好编码的 token 序列（不含程序名）。单元测试走这个入口，避免依赖 Encoding。
        ParsedArgs parse(const std::vector<std::string>& tokens) const;

    private:
        enum class Kind { Flag, Option };

        struct Spec {
            Kind kind;
            std::string canonical;   ///< 规范名（= 注册时的长名，长名为空则用短名）
        };

        /// 按长名/别名查注册项；找不到抛 UsageError("未知选项: --xxx")。
        const Spec& lookupLong(const std::string& name) const;
        /// 按短名查注册项；找不到抛 UsageError("未知选项: -x")。
        const Spec& lookupShort(const std::string& name) const;

        std::map<std::string, Spec> by_long_;    ///< 长名/别名 -> 注册项
        std::map<std::string, Spec> by_short_;   ///< 短名 -> 注册项
        std::map<std::string, std::string> canonical_of_;  ///< 任意写法 -> 规范名（供 ParsedArgs 归一）
    };

}  // namespace minigit