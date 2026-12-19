#include "GraphRender.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <unordered_map>

#if defined(_WIN32)
#include <io.h>
#define MG_ISATTY _isatty
#define MG_FILENO _fileno
#else
#include <unistd.h>
#define MG_ISATTY ::isatty
#define MG_FILENO ::fileno
#endif

namespace minigit {
    namespace {

        // GitKraken 深色主题里的分支色（红/橙/黄/绿/青/蓝/紫/粉），取模循环。
        const std::vector<std::array<int, 3>> kPalette = {
            std::array<int, 3>{233, 104, 110},
            std::array<int, 3>{235, 153, 77},
            std::array<int, 3>{206, 190, 96},
            std::array<int, 3>{134, 196, 106},
            std::array<int, 3>{85, 187, 197},
            std::array<int, 3>{112, 155, 224},
            std::array<int, 3>{174, 129, 255},
            std::array<int, 3>{239, 133, 176},
        };
        const std::array<int, 3> kGray{ 120, 120, 120 };
        const std::array<int, 3> kWhite{ 214, 214, 214 };
        const std::array<int, 3> kIdColor{ 120, 176, 232 };      // 短 id：淡蓝
        const std::array<int, 3> kRefColor{ 141, 214, 108 };     // 分支名：绿
        const std::array<int, 3> kHeadColor{ 235, 153, 77 };     // HEAD ->：橙

        const char* glyphAscii(CellGlyph glyph) {
            switch (glyph) {
            case CellGlyph::Node: return "*";
            case CellGlyph::Vertical: return "|";
            case CellGlyph::Split: return "\\";
            case CellGlyph::Merge: return "/";
            case CellGlyph::None: return " ";
            }
            return " ";
        }

        const char* glyphUnicode(CellGlyph glyph) {
            switch (glyph) {
            case CellGlyph::Node: return "\xE2\x97\x8F";      // ●
            case CellGlyph::Vertical: return "\xE2\x94\x82"; // │
            case CellGlyph::Split: return "\\";
            case CellGlyph::Merge: return "/";
            case CellGlyph::None: return " ";
            }
            return " ";
        }

        /// 取字符串里某个 UTF-8 序列的下一个码点起始下标；非法字节按 1 前进，绝不越界。
        std::size_t nextCodePoint(const std::string& text, std::size_t pos) {
            const unsigned char lead = static_cast<unsigned char>(text[pos]);
            std::size_t len = 1;
            if (lead >= 0xF0) len = 4;
            else if (lead >= 0xE0) len = 3;
            else if (lead >= 0xC0) len = 2;
            return std::min(text.size(), pos + len);
        }

        const char* envOrEmpty(const char* name) {
            const char* value = std::getenv(name);
            return value ? value : "";
        }

        bool truthy(const char* value) {
            if (value == nullptr || *value == '\0')
                return false;
            std::string text(value);
            std::transform(text.begin(), text.end(), text.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            return text != "0" && text != "false" && text != "off";
        }

        std::string lowerCopy(std::string text) {
            std::transform(text.begin(), text.end(), text.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            return text;
        }

        /// 只取提交说明的第一行（A 允许多行 message，图上只显示 subject）。
        std::string firstLine(const std::string& text) {
            const std::size_t nl = text.find_first_of("\r\n");
            return nl == std::string::npos ? text : text.substr(0, nl);
        }

        std::string shortIdOf(const GraphCommit& commit) {
            if (!commit.shortId.empty())
                return commit.shortId;
            return commit.id.size() > 7 ? commit.id.substr(0, 7) : commit.id;
        }

    }  // namespace

    const std::vector<std::array<int, 3>>& lanePalette() {
        return kPalette;
    }

    std::array<int, 3> laneColor(int lane) {
        if (lane < 0 || kPalette.empty())
            return kWhite;
        return kPalette[static_cast<std::size_t>(lane) % kPalette.size()];
    }

    bool graphColorSupported() {
        if (truthy(envOrEmpty("MINIGIT_FORCE_COLOR")))
            return true;
        if (envOrEmpty("NO_COLOR")[0] != '\0')
            return false;
        const std::string term = lowerCopy(envOrEmpty("TERM"));
        if (term == "dumb" || term.empty())
            return false;
        return graphStdoutIsTty();
    }

    bool graphUtf8Supported() {
        if (truthy(envOrEmpty("MINIGIT_ASCII")))
            return false;
        std::string locale = lowerCopy(envOrEmpty("LC_ALL"));
        if (locale.empty())
            locale = lowerCopy(envOrEmpty("LC_CTYPE"));
        if (locale.empty())
            locale = lowerCopy(envOrEmpty("LANG"));
        if (locale.empty())
            return true;                       // 没设 locale 时按 UTF-8 处理（main 已把控制台切到 CP_UTF8）
        if (locale == "c" || locale == "posix")
            return false;
        return locale.find("utf-8") != std::string::npos || locale.find("utf8") != std::string::npos
            || locale == "c.UTF-8" || locale.find(".UTF8") != std::string::npos;
    }

    bool graphStdoutIsTty() {
        return MG_ISATTY(MG_FILENO(stdout)) != 0;
    }

    std::size_t graphDisplayWidth(const std::string& utf8) {
        std::size_t width = 0;
        std::size_t pos = 0;
        while (pos < utf8.size()) {
            const std::size_t next = nextCodePoint(utf8, pos);
            const unsigned char lead = static_cast<unsigned char>(utf8[pos]);
            // 东亚宽字符/全角标点按 2 列估：3 字节段里 CJK 统一表意文字与常用全角区
            // （0x3000-0x9FFF、0xFF00-0xFF60、0xAC00-0xD7A3、0x2E80-0x303E）占 2 列。
            if (lead < 0x80) {
                width += (lead == '\t') ? 4 : 1;
            }
            else {
                std::size_t code = 0;
                const std::size_t len = next - pos;
                if (len == 2) code = (static_cast<std::size_t>(lead & 0x1F) << 6);
                else if (len == 3) code = (static_cast<std::size_t>(lead & 0x0F) << 12);
                else if (len == 4) code = (static_cast<std::size_t>(lead & 0x07) << 18);
                for (std::size_t k = pos + 1; k < next; ++k)
                    code |= static_cast<std::size_t>(static_cast<unsigned char>(utf8[k]) & 0x3F)
                    << (6 * (next - 1 - k));
                const bool wide = (code >= 0x1100 && code <= 0x115F)
                    || (code >= 0x2E80 && code <= 0xA4CF)
                    || (code >= 0xAC00 && code <= 0xD7A3)
                    || (code >= 0xF900 && code <= 0xFAFF)
                    || (code >= 0xFE30 && code <= 0xFE6F)
                    || (code >= 0xFF00 && code <= 0xFF60)
                    || (code >= 0xFFE0 && code <= 0xFFE6);
                width += wide ? 2 : 1;
            }
            pos = next;
        }
        return width;
    }

    std::string graphTruncateToWidth(const std::string& utf8, std::size_t width) {
        if (width == 0 || graphDisplayWidth(utf8) <= width)
            return utf8;
        std::string out;
        std::size_t used = 0;
        std::size_t pos = 0;
        while (pos < utf8.size()) {
            const std::size_t next = nextCodePoint(utf8, pos);
            const std::string ch = utf8.substr(pos, next - pos);
            const std::size_t w = graphDisplayWidth(ch);
            // 留 1 列给省略号
            if (used + w + 1 > width)
                break;
            out += ch;
            used += w;
            pos = next;
        }
        out += (pos < utf8.size()) ? ".." : std::string();
        return out;
    }

    std::string graphFormatTime(long long unixSeconds, long long nowSeconds) {
        if (unixSeconds <= 0)
            return std::string();
        if (nowSeconds <= 0)
            nowSeconds = static_cast<long long>(std::time(nullptr));
        long long delta = nowSeconds - unixSeconds;
        if (delta < 0)
            delta = 0;   // 时钟回拨/未来提交：按刚刚处理，不显示负数
        if (delta < 60)
            return "刚刚";
        if (delta < 3600)
            return std::to_string(delta / 60) + " 分钟前";
        if (delta < 86400)
            return std::to_string(delta / 3600) + " 小时前";
        if (delta < 7 * 86400)
            return std::to_string(delta / 86400) + " 天前";

        const std::time_t when = static_cast<std::time_t>(unixSeconds);
        std::tm parts{};
#if defined(_WIN32)
        localtime_s(&parts, &when);
#else
        localtime_r(&when, &parts);
#endif
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d",
            parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday);
        return buffer;
    }

    std::vector<std::vector<TextRun>> renderGraphRuns(const Graph& graph,
        const GraphLayout& layout,
        const GraphRenderOptions& options) {
        std::unordered_map<std::string, const GraphCommit*> index;
        index.reserve(graph.commits.size() * 2 + 1);
        for (const GraphCommit& c : graph.commits)
            index.emplace(c.id, &c);

        std::vector<std::vector<TextRun>> lines;
        lines.reserve(layout.rows.size());

        for (const GraphRow& row : layout.rows) {
            std::vector<TextRun> out;
            // 1) 图形列：每个泳道占 2 列宽（字符 + 空格），这样 \ 和 / 的斜度看起来自然。
            for (const GraphCell& cell : row.cells) {
                TextRun run;
                run.text = options.unicode ? glyphUnicode(cell.glyph) : glyphAscii(cell.glyph);
                run.text += ' ';
                const std::array<int, 3> rgb = (cell.lane >= 0) ? laneColor(cell.lane) : kGray;
                run.r = rgb[0];
                run.g = rgb[1];
                run.b = rgb[2];
                run.bold = (cell.glyph == CellGlyph::Node);
                out.push_back(run);
            }
            if (row.cells.empty()) {
                TextRun pad;
                pad.text = "  ";
                pad.r = kGray[0]; pad.g = kGray[1]; pad.b = kGray[2];
                out.push_back(pad);
            }

            if (row.commitId.empty()) {
                lines.push_back(out);   // 纯连接行，没有右侧信息
                continue;
            }
            const auto it = index.find(row.commitId);
            if (it == index.end()) {
                lines.push_back(out);
                continue;
            }
            const GraphCommit& commit = *it->second;
            const std::array<int, 3> nodeRgb = laneColor(
                layout.laneOfCommit.count(commit.id) ? layout.laneOfCommit.at(commit.id) : 0);

            // 2) 短 id
            TextRun idRun;
            idRun.text = shortIdOf(commit);
            idRun.r = kIdColor[0]; idRun.g = kIdColor[1]; idRun.b = kIdColor[2];
            idRun.bold = true;
            out.push_back(idRun);
            out.push_back(TextRun{ " ", nodeRgb[0], nodeRgb[1], nodeRgb[2] });

            // 3) 引用标签 (HEAD -> main, dev)
            if (options.showRefs) {
                const auto refs = graph.refs.find(commit.id);
                if (refs != graph.refs.end() && !refs->second.empty()) {
                    TextRun open;
                    open.text = "(";
                    open.r = kGray[0]; open.g = kGray[1]; open.b = kGray[2];
                    out.push_back(open);
                    bool first = true;
                    for (const GraphRefLabel& label : refs->second) {
                        if (!first) {
                            TextRun sep;
                            sep.text = ", ";
                            sep.r = kGray[0]; sep.g = kGray[1]; sep.b = kGray[2];
                            out.push_back(sep);
                        }
                        first = false;
                        if (label.isHead) {
                            TextRun head;
                            head.text = "HEAD -> ";
                            head.r = kHeadColor[0]; head.g = kHeadColor[1]; head.b = kHeadColor[2];
                            head.bold = true;
                            out.push_back(head);
                        }
                        TextRun name;
                        name.text = label.text;
                        if (label.isHead) {
                            name.r = nodeRgb[0]; name.g = nodeRgb[1]; name.b = nodeRgb[2];
                            name.bold = true;
                        }
                        else {
                            name.r = kRefColor[0]; name.g = kRefColor[1]; name.b = kRefColor[2];
                        }
                        out.push_back(name);
                    }
                    TextRun close;
                    close.text = ") ";
                    close.r = kGray[0]; close.g = kGray[1]; close.b = kGray[2];
                    out.push_back(close);
                }
            }

            // 4) 提交说明
            std::string subject = firstLine(commit.message);
            if (subject.empty())
                subject = "(空说明)";
            if (options.subjectWidth != 0)
                subject = graphTruncateToWidth(subject, options.subjectWidth);
            TextRun msg;
            msg.text = subject;
            msg.r = kWhite[0]; msg.g = kWhite[1]; msg.b = kWhite[2];
            out.push_back(msg);

            if (options.oneline) {
                lines.push_back(out);
                continue;
            }

            // 5) 作者与时间（GitKraken 的右侧信息列，统一用淡灰弱化）
            // `if (meta.size() > 2)` 判断"括号里有没有内容"—— 可 "  (" 本身就是 3 个字符，
            // 条件恒真，于是 showAuthor / showDate 都被关掉时（窄终端降级）
            // 每行末尾会挂一对空括号 `()`。现在改成先攒内容、非空才补括号。
            std::string meta_inner;
            if (options.showAuthor) {
                meta_inner += commit.author.empty() ? "unknown" : commit.author;
                if (options.showDate)
                    meta_inner += "  ";
            }
            if (options.showDate) {
                const std::string when = graphFormatTime(commit.timestamp, options.now);
                if (!when.empty())
                    meta_inner += when;
            }
            std::string meta;
            if (!meta_inner.empty())
                meta = "  (" + meta_inner + ")";
            if (!meta.empty()) {
                TextRun metaRun;
                metaRun.text = meta;
                metaRun.r = kGray[0]; metaRun.g = kGray[1]; metaRun.b = kGray[2];
                metaRun.dim = true;
                out.push_back(metaRun);
            }
            lines.push_back(out);
        }

        return lines;
    }

    std::string renderGraphText(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options) {
        const auto lines = renderGraphRuns(graph, layout, options);
        std::string text;
        for (const std::vector<TextRun>& runs : lines) {
            for (const TextRun& run : runs) {
                if (options.color) {
                    text += "\x1b[38;2;";
                    text += std::to_string(run.r);
                    text += ';';
                    text += std::to_string(run.g);
                    text += ';';
                    text += std::to_string(run.b);
                    text += 'm';
                    if (run.bold)
                        text += "\x1b[1m";
                    if (run.dim)
                        text += "\x1b[2m";
                }
                text += run.text;
                if (options.color)
                    text += "\x1b[0m";
            }
            text += '\n';
        }
        return text;
    }

    std::size_t graphNodeCount(const GraphLayout& layout) {
        std::size_t nodes = 0;
        for (const GraphRow& row : layout.rows)
            if (!row.commitId.empty())
                ++nodes;
        return nodes;
    }

    std::string renderGraphOnly(const GraphLayout& layout, const GraphRenderOptions& options,
        std::size_t row) {
        if (row >= layout.rows.size())
            return std::string();
        std::string text;
        for (const GraphCell& cell : layout.rows[row].cells) {
            const std::array<int, 3> rgb = (cell.lane >= 0) ? laneColor(cell.lane) : kGray;
            if (options.color) {
                text += "\x1b[38;2;";
                text += std::to_string(rgb[0]);
                text += ';';
                text += std::to_string(rgb[1]);
                text += ';';
                text += std::to_string(rgb[2]);
                text += 'm';
                if (cell.glyph == CellGlyph::Node)
                    text += "\x1b[1m";
            }
            text += options.unicode ? glyphUnicode(cell.glyph) : glyphAscii(cell.glyph);
            text += ' ';
            if (options.color)
                text += "\x1b[0m";
        }
        return text;
    }

}  // namespace minigit