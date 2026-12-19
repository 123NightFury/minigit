#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "CommitGraph.hpp"
#include "GraphRender.hpp"

namespace minigit {

    /// 编译期是否接入了 FTXUI（对应 CMake 的 MINIGIT_WITH_TUI）。
    bool graphTuiBuilt();

    /// 运行期能否进交互模式：编译期有 FTXUI，且 stdout 连着终端。
    bool graphTuiUsable();

    /// 一次性打印（不带颜色时同样可读），用于管道、重定向、--no-pager。
    /// 返回输出的行数，方便上层在 -v 时提示「共 N 行」。
    std::size_t printGraphText(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options);

    /// FTXUI 交互查看器：上下键 / j k / 空格 / g G / q 退出。
    /// 返回 0 表示正常退出；无法进入（没编译 FTXUI 或非终端）时自动退回 printGraphText 并返回其行数。
    int browseGraphInteractive(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options);

    /// 统一入口：interactive 为 true 且可用时进 TUI，否则纯文本打印。
    int showGraph(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options, bool interactive);

}  // namespace minigit