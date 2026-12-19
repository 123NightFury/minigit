#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "CommitGraph.hpp"

namespace minigit {

    /// 一段带颜色的文本：renderGraphRuns 把一行拆成若干 TextRun，
    /// 纯文本出口（renderGraphText）负责把它们拼成带 ANSI 的字符串，
    /// TUI 出口（GraphViewer）则直接按 r/g/b 交给 FTXUI 上色。
    struct TextRun {
        std::string text;
        int r = 214;
        int g = 214;
        int b = 214;
        bool bold = false;
        bool dim = false;
    };

    /// renderGraphText 的渲染开关（由 cli.cpp 按命令行选项与终端宽度填好）。
    struct GraphRenderOptions {
        bool color = false;               ///< 是否输出 24 位 ANSI 配色
        bool unicode = true;              ///< true 用 ● │ 等 Unicode 图形，false 退回 * | \ /
        bool showRefs = true;             ///< 是否显示 (HEAD -> main, dev) 这类引用标签
        bool oneline = false;             ///< true 时只画 id + refs + 说明，不显示作者/时间
        bool showAuthor = true;           ///< 是否在右侧括号里显示作者
        bool showDate = true;             ///< 是否在右侧括号里显示相对时间
        std::size_t subjectWidth = 0;     ///< 提交说明最大显示宽度，0 表示不截断
        long long now = 0;                ///< 时间基准（Unix 秒），0 表示取当前时间
    };

    /// 泳道调色板：GitKraken 风格的 8 个 RGB 颜色，按泳道号取模循环。
    const std::vector<std::array<int, 3>>& lanePalette();

    /// 取第 lane 条泳道的 RGB 颜色；lane < 0 返回灰色。
    std::array<int, 3> laneColor(int lane);

    /// 当前终端是否支持 ANSI 配色（NO_COLOR / MINIGIT_FORCE_COLOR / TERM / TTY）。
    bool graphColorSupported();

    /// 当前终端是否适合输出 Unicode 图形（MINIGIT_ASCII / LC_ALL / LANG）。
    bool graphUtf8Supported();

    /// stdout 是否连着真正的终端（重定向 / 管道时为 false）。
    bool graphStdoutIsTty();

    /// 按终端显示列宽算（中文/全角算 2 列，tab 算 4 列）。
    std::size_t graphDisplayWidth(const std::string& utf8);

    /// 把 UTF-8 文本截断到不超过 width 列；被截断时末尾补 ".."；width == 0 表示不截断。
    std::string graphTruncateToWidth(const std::string& utf8, std::size_t width);

    /// 把 Unix 秒转成相对时间（刚刚 / N 分钟前 / N 小时前 / N 天前），
    /// 超过 7 天退化成 YYYY-MM-DD；unixSeconds <= 0 返回空串。
    std::string graphFormatTime(long long unixSeconds, long long nowSeconds = 0);

    /// 渲染为“带颜色的文本段”二维表：外层是行，内层是该行从左到右的 TextRun。
    std::vector<std::vector<TextRun>> renderGraphRuns(const Graph& graph,
        const GraphLayout& layout,
        const GraphRenderOptions& options);

    /// 纯文本出口：拼成带 ANSI 转义的整段字符串（每行以 '\n' 结尾）。
    std::string renderGraphText(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options);

    /// 布局里实际有提交节点的行数（用来显示“共 N 条提交”）。
    std::size_t graphNodeCount(const GraphLayout& layout);

    /// 只渲染第 row 行的图形列（不含 id / 说明），供 cli.cpp 量“图形列占多宽”。
    /// row 越界返回空串。
    std::string renderGraphOnly(const GraphLayout& layout, const GraphRenderOptions& options,
        std::size_t row);

}  // namespace minigit
