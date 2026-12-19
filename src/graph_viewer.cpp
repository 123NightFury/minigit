#include "GraphViewer.hpp"

#if defined(MINIGIT_WITH_TUI) && defined(__has_include)
#  if !__has_include(<ftxui/component/screen_interactive.hpp>)
#    undef MINIGIT_WITH_TUI
#  endif
#endif

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#ifdef MINIGIT_WITH_TUI
#include <ftxui/component/captured_mouse.hpp>      // for ftxui (滚轮需要鼠标事件)
#include <ftxui/component/component.hpp>           // for Renderer, CatchEvent
#include <ftxui/component/component_base.hpp>      // for ComponentBase
#include <ftxui/component/event.hpp>               // for Event
#include <ftxui/component/mouse.hpp>               // for Mouse
#include <ftxui/component/screen_interactive.hpp>  // for ScreenInteractive
#include <ftxui/dom/elements.hpp>                  // for text, hbox, vbox, color, bold, dim, yframe
#include <ftxui/screen/color.hpp>                  // for Color
#include <ftxui/screen/terminal.hpp>               // for Terminal::Size
#endif

namespace minigit {

    bool graphTuiBuilt() {
#ifdef MINIGIT_WITH_TUI
        return true;
#else
        return false;
#endif
    }

    bool graphTuiUsable() {
#ifdef MINIGIT_WITH_TUI
        return graphStdoutIsTty();
#else
        return false;
#endif
    }

    std::size_t printGraphText(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options) {
        const std::string text = renderGraphText(graph, layout, options);
        if (!text.empty()) {
            std::cout << text;
            std::cout.flush();          // 一次性冲刷，避免长历史逐行 flush
        }
        return layout.rows.size();
    }

    int browseGraphInteractive(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options) {
        // 没有 FTXUI，或者输出被重定向（管道 / 文件）时，直接走纯文本。
        // 这两种情况下进入 TUI 会写出控制序列，反而污染 A 的 test_a_core 那种捕获输出的用例。
#ifndef MINIGIT_WITH_TUI
        (void)options;
        printGraphText(graph, layout, options);
        return 0;
#else
        if (!graphStdoutIsTty() || layout.rows.empty()) {
            printGraphText(graph, layout, options);
            return 0;
        }

        using namespace ftxui;

        // 交给 FTXUI 上色，所以这里关掉 ANSI；排版（列宽、配色、refs 顺序）与纯文本完全同源。
        GraphRenderOptions effective = options;
        effective.color = false;
        const std::vector<std::vector<TextRun>> runs = renderGraphRuns(graph, layout, effective);

        int selected = 0;
        const int rowCount = static_cast<int>(runs.size());
        const int nodeCount = static_cast<int>(graphNodeCount(layout));
        // 翻页步长在事件里现取，终端尺寸变了也能跟上（Terminal::Size() 每次实测）。
        auto pageSizeOf = []() { return std::max(6, Terminal::Size().dimy - 6); };

        auto makeRow = [](const std::vector<TextRun>& line) -> Element {
            Elements parts;
            parts.reserve(line.size());
            for (const TextRun& run : line) {
                Element cell = text(run.text) | color(Color::RGB(
                    static_cast<std::uint8_t>(run.r), static_cast<std::uint8_t>(run.g),
                    static_cast<std::uint8_t>(run.b)));
                if (run.bold)
                    cell = bold(std::move(cell));
                if (run.dim)
                    cell = dim(std::move(cell));
                parts.push_back(std::move(cell));
            }
            if (parts.empty())
                parts.push_back(text(" "));
            return hbox(std::move(parts));
            };

        // 选中的那一行：加深色底 + 标记为 focus，yframe 会自动把它滚进可视区。
        auto document = Renderer([&]() -> Element {
            Elements lines;
            lines.reserve(runs.size());
            for (int i = 0; i < rowCount; ++i) {
                Element line = makeRow(runs[static_cast<std::size_t>(i)]);
                if (i == selected)
                    line = bold(std::move(line)) | bgcolor(Color::RGB(45, 50, 60));
                lines.push_back(focus(std::move(line)));
            }
            return vbox(std::move(lines));
            });

        auto screen = ScreenInteractive::TerminalOutput();
        screen.TrackMouse(true);

        auto body = Renderer(document, [&]() -> Element {
            auto header = text("  minigit log --graph   提交 " + std::to_string(nodeCount)
                + " 条   泳道 " + std::to_string(layout.laneCount) + " 条")
                | bold | color(Color::RGB(226, 226, 226));
            auto footer = text("  ↑↓ / j k 移动   PgUp PgDn / 空格 翻页   g G 首尾   q 退出")
                | dim | color(Color::RGB(140, 140, 140));
            return vbox({
                std::move(header),
                separator(),
                document->Render() | yframe | vscroll_indicator,
                separator(),
                std::move(footer),
                });
            });

        auto component = CatchEvent(body, [&](Event event) -> bool {
            int next = selected;
            bool handled = true;
            if (event == Event::ArrowUp || event == Event::Character('k')) {
                next = selected - 1;
            }
            else if (event == Event::ArrowDown || event == Event::Character('j')) {
                next = selected + 1;
            }
            else if (event == Event::PageUp || event == Event::Character('b')) {
                next = selected - pageSizeOf();
            }
            else if (event == Event::PageDown || event == Event::Character('f')
                || event == Event::Character(' ')) {
                next = selected + pageSizeOf();
            }
            else if (event == Event::Home || event == Event::Character('g')) {
                next = 0;
            }
            else if (event == Event::End || event == Event::Character('G')) {
                next = rowCount - 1;
            }
            else if (event.is_mouse()) {
                if (event.mouse().button == Mouse::WheelUp)
                    next = selected - 3;
                else if (event.mouse().button == Mouse::WheelDown)
                    next = selected + 3;
                else
                    handled = false;
            }
            else if (event == Event::Character('q') || event == Event::Character('Q')
                || event == Event::Escape) {
                screen.Exit();
                return true;
            }
            else {
                handled = false;
            }
            if (handled)
                selected = std::max(0, std::min(rowCount - 1, next));
            return handled;
            });

        screen.Loop(component);
        return 0;
#endif
    }

    int showGraph(const Graph& graph, const GraphLayout& layout,
        const GraphRenderOptions& options, bool interactive) {
        if (interactive && graphTuiUsable())
            return browseGraphInteractive(graph, layout, options);
        printGraphText(graph, layout, options);
        return 0;
    }

}  // namespace minigit