#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>
#include <vector>

#include "CommitGraph.hpp"
#include "GraphRender.hpp"

using minigit::buildGraph;
using minigit::Graph;
using minigit::GraphCommit;
using minigit::GraphLayout;
using minigit::GraphRenderOptions;
using minigit::layoutGraph;
using minigit::orderForDisplay;
using minigit::renderGraphText;

namespace {

    /// 造一条提交。id 用可读短名（布局只按 id 做键，不校验 40 位），shortId 单独给，
    /// 这样断言里的期望字符串短、能一眼看出画的是哪条提交。
    GraphCommit commit(const std::string& id, const std::string& message,
        const std::string& author, long long timestamp,
        std::vector<std::string> parents = {}) {
        GraphCommit c;
        c.id = id;
        c.shortId = id;
        c.message = message;
        c.author = author;
        c.timestamp = timestamp;
        c.parents = std::move(parents);
        return c;
    }

    /// 统一渲染口径：纯文本、ASCII 图形、去掉作者时间，只留 id / refs / 说明，
    /// 便于把整张图当成一个字符串来断言。
    std::string render(const Graph& graph, std::size_t limit = 0) {
        const GraphLayout layout = layoutGraph(graph, limit);
        GraphRenderOptions options;
        options.color = false;
        options.unicode = false;
        options.oneline = true;
        return renderGraphText(graph, layout, options);
    }

    /// 把渲染结果切成行，方便逐行比对（结尾空行会被去掉）。
    std::vector<std::string> lines(const std::string& text) {
        std::vector<std::string> out;
        std::string current;
        for (const char ch : text) {
            if (ch == '\n') {
                out.push_back(current);
                current.clear();
            }
            else {
                current += ch;
            }
        }
        if (!current.empty())
            out.push_back(current);
        return out;
    }

    Graph forkThenMerge() {
        return buildGraph({ commit("A", "base", "A", 1000),
                            commit("B", "main work", "A", 2000,{ "A" }),
                            commit("C", "dev work", "B", 3000,{ "A" }),
                            commit("D", "Merge branch 'dev'", "A", 4000,{ "B", "C" }) },
            { { "dev", "C" },{ "main", "D" } }, "main", "D");
    }

}  // namespace

// orderForDisplay —— 显示顺序

TEST_CASE("orderForDisplay 子先于父、同层按时间倒序", "[graph][order]") {
    const std::vector<GraphCommit> commits = {
        commit("A", "base", "A", 1000),
        commit("B", "main work", "A", 2000,{ "A" }),
        commit("C", "dev work", "B", 3000,{ "A" }),
        commit("D", "merge", "A", 4000,{ "B", "C" }),
    };

    std::vector<std::string> ids;
    for (const GraphCommit& c : orderForDisplay(commits))
        ids.push_back(c.id);

    REQUIRE(ids.size() == 4);
    // D 最新且没有子 => 第一行；A 是所有人的父 => 必须最后
    REQUIRE(ids[0] == "D");
    REQUIRE(ids[3] == "A");
    // C(3000) 比 B(2000) 新，但 C 被 D 依赖、B 也被 D 依赖，二者解耦后按时间排
    REQUIRE(ids[1] == "C");
    REQUIRE(ids[2] == "B");
}

TEST_CASE("orderForDisplay 空输入与 limit", "[graph][order][empty]") {
    SECTION("空输入：空集合返回空") {
        REQUIRE(orderForDisplay({}).empty());
    }
    SECTION("空输入：id 为空的提交被丢掉") {
        std::vector<GraphCommit> commits{ commit("", "ghost", "A", 1000), commit("A", "real", "A", 1000) };
        REQUIRE(orderForDisplay(commits).size() == 1);
    }
    SECTION("limit 从尾部截断，前几行与不截断时完全一致") {
        const Graph graph = forkThenMerge();
        const std::vector<GraphCommit> all = orderForDisplay(graph.commits, 0);
        const std::vector<GraphCommit> top2 = orderForDisplay(graph.commits, 2);
        REQUIRE(top2.size() == 2);
        REQUIRE(top2[0].id == all[0].id);
        REQUIRE(top2[1].id == all[1].id);
    }
    SECTION("limit 大于总数时返回全部，不越界") {
        const Graph graph = forkThenMerge();
        REQUIRE(orderForDisplay(graph.commits, 99).size() == 4);
    }
    SECTION("脏数据：父链成环时不死循环、也不丢提交") {
        std::vector<GraphCommit> commits{ commit("X", "x", "A", 2000,{ "Y" }), commit("Y", "y", "A", 1000,{ "X" }) };
        const std::vector<GraphCommit> order = orderForDisplay(commits);
        REQUIRE(order.size() == 2);
    }
}

TEST_CASE("orderForDisplay 相同时间戳时按 id 倒序，保证输出确定", "[graph][order][stable]") {
    const std::vector<GraphCommit> commits = {
        commit("aaa", "same", "A", 1000),
        commit("bbb", "same", "A", 1000),
        commit("ccc", "same", "A", 1000),
    };
    const std::vector<GraphCommit> first = orderForDisplay(commits);
    const std::vector<GraphCommit> second = orderForDisplay(commits);
    REQUIRE(first.size() == 3);
    REQUIRE(first[0].id == "ccc");
    REQUIRE(first[1].id == "bbb");
    REQUIRE(first[2].id == "aaa");
    for (std::size_t i = 0; i < 3; ++i)
        REQUIRE(first[i].id == second[i].id);
}

// buildGraph —— 可达性、标签、脏数据

TEST_CASE("buildGraph 只画分支头可达的提交", "[graph][build]") {
    const std::vector<GraphCommit> commits = {
        commit("A", "base", "A", 1000),
        commit("B", "kept", "A", 2000,{ "A" }),
        commit("Z", "orphan", "C", 3000),           // 没有任何分支指向它
    };
    const Graph graph = buildGraph(commits, { { "main", "B" } }, "main", "B");
    REQUIRE(graph.commits.size() == 2);              // A 与 B，孤儿被剔除
    REQUIRE(graph.refs.count("B") == 1);
    REQUIRE(graph.refs.count("Z") == 0);
    REQUIRE(graph.refs.at("B").size() == 1);
    REQUIRE(graph.refs.at("B")[0].text == "main");
    REQUIRE(graph.refs.at("B")[0].isHead);               // HEAD 就指在这里
}

TEST_CASE("buildGraph 空输入不崩：没提交、没分支、HEAD 空", "[graph][build][empty]") {
    SECTION("全空") {
        const Graph graph = buildGraph({}, {}, "main", "");
        REQUIRE(graph.commits.empty());
        REQUIRE(graph.refs.empty());
        const GraphLayout layout = layoutGraph(graph, 0);
        REQUIRE(layout.rows.empty());
        REQUIRE(layout.laneCount == 0);
    }
    SECTION("分支头指向不存在的提交：只记 note，不抛") {
        const Graph graph = buildGraph({ commit("A", "base", "A", 1000) },
            { { "main", "A" },{ "ghost", "NOPE" } }, "main", "A");
        REQUIRE(graph.commits.size() == 1);
        REQUIRE_FALSE(graph.notes.empty());
    }
    SECTION("父提交不在 log() 结果里：链就地截断") {
        const Graph graph = buildGraph({ commit("B", "child", "A", 2000,{ "PARENT_NOT_FOUND" }) },
            { { "main", "B" } }, "main", "B");
        REQUIRE(graph.commits.size() == 1);
        REQUIRE_FALSE(graph.notes.empty());
    }
}

TEST_CASE("buildGraph 同一提交被多分支指向时标签按分支名字典序并列", "[graph][build][refs]") {
    const Graph graph = buildGraph(
        { commit("A", "base", "A", 1000) },
        { { "zeta", "A" },{ "main", "A" },{ "alpha", "A" } }, "main", "A");
    const std::vector<minigit::GraphRefLabel>& labels = graph.refs.at("A");
    REQUIRE(labels.size() == 3);
    REQUIRE(labels[0].text == "alpha");
    REQUIRE(labels[1].text == "main");
    REQUIRE(labels[2].text == "zeta");
    REQUIRE(labels[1].isHead);
    REQUIRE_FALSE(labels[0].isHead);
}

TEST_CASE("buildGraph 重复提交只留一个节点", "[graph][build][dedup]") {
    const Graph graph = buildGraph(
        { commit("A", "base", "A", 1000), commit("A", "base 重复", "A", 1000) },
        { { "main", "A" } }, "main", "A");
    REQUIRE(graph.commits.size() == 1);
}

// layoutGraph —— 泳道图形状

TEST_CASE("layoutGraph 线性历史每行只有一个节点列", "[graph][layout][linear]") {
    const Graph graph = buildGraph({ commit("A", "a", "A", 1000), commit("B", "b", "A", 2000,{ "A" }),
                                     commit("C", "c", "A", 3000,{ "B" }) },
        { { "main", "C" } }, "main", "C");
    const std::vector<std::string> rows = lines(render(graph));
    REQUIRE(rows.size() == 3);
    for (const std::string& row : rows) {
        REQUIRE(row.size() >= 2);
        REQUIRE(row[0] == '*');                      // 只有 1 条泳道，且始终在第 0 列
    }
    REQUIRE(rows[0].find("(HEAD -> main)") != std::string::npos);
}

TEST_CASE("layoutGraph 分叉未合并：画出一分一合的泳道", "[graph][layout][fork]") {
    const Graph graph = buildGraph({ commit("A", "base", "A", 1000),
                                     commit("B", "main work", "A", 2000,{ "A" }),
                                     commit("C", "dev work", "B", 3000,{ "A" }) },
        { { "dev", "C" },{ "main", "B" } }, "main", "B");
    const std::vector<std::string> rows = lines(render(graph));
    REQUIRE(rows.size() == 4);
    REQUIRE(rows[0].rfind("*", 0) == 0);                    // C 在列 0（时间最新）
    REQUIRE(rows[1].rfind("| *", 0) == 0);                  // B 在列 1
    REQUIRE(rows[2] == "| / ");                             // 汇流行
    REQUIRE(rows[3].rfind("*", 0) == 0);                    // A 回到列 0
}

TEST_CASE("layoutGraph 合并提交：节点行后紧跟分叉行", "[graph][layout][merge]") {
    const std::vector<std::string> rows = lines(render(forkThenMerge()));
    REQUIRE(rows.size() == 6);
    REQUIRE(rows[0] == "* | D (HEAD -> main) Merge branch 'dev'");
    REQUIRE(rows[1] == "| \\ ");
    REQUIRE(rows[2] == "| * C (dev) dev work");
    REQUIRE(rows[3] == "* | B main work");
    REQUIRE(rows[4] == "| / ");
    REQUIRE(rows[5] == "* A base");
}

TEST_CASE("layoutGraph 单亲模型（A 现状）也能正确画泳道", "[graph][layout][single-parent]") {
    // A 的 Commit 只有一个 parent 字段：merge 提交只记第一父。
    // 此时 dev 的链靠分支头挂进来，图仍能正确显示两条泳道并在 base 处汇流。
    const Graph graph = buildGraph({ commit("A", "base", "A", 1000),
                                     commit("B", "main work", "A", 2000,{ "A" }),
                                     commit("C", "dev work", "B", 3000,{ "A" }),
                                     commit("D", "Merge branch 'dev'", "A", 4000,{ "B" }) },
        { { "dev", "C" },{ "main", "D" } }, "main", "D");
    const std::vector<std::string> rows = lines(render(graph));
    REQUIRE(rows.size() == 5);
    REQUIRE(rows[0] == "* D (HEAD -> main) Merge branch 'dev'");
    REQUIRE(rows[1] == "| * C (dev) dev work");
    REQUIRE(rows[2] == "* | B main work");
    REQUIRE(rows[3] == "| / ");
    REQUIRE(rows[4] == "* A base");
}

TEST_CASE("layoutGraph 三条泳道同时汇流", "[graph][layout][three-lane]") {
    const Graph graph = buildGraph({ commit("A", "base", "A", 1000),
                                     commit("B", "main", "A", 2000,{ "A" }),
                                     commit("C", "dev", "B", 3000,{ "A" }),
                                     commit("E", "hot", "C", 4000,{ "A" }),
                                     commit("D", "Merge dev", "A", 5000,{ "B", "C" }),
                                     commit("F", "Merge hot", "A", 6000,{ "D", "E" }) },
        { { "dev", "C" },{ "hot", "E" },{ "main", "F" } }, "main", "F");
    const GraphLayout layout = layoutGraph(graph, 0);
    REQUIRE(layout.laneCount == 3);
    REQUIRE(minigit::graphNodeCount(layout) == 6);

    // 每条泳道都出现过节点，且节点列号都记进了 colOfCommit
    REQUIRE(layout.colOfCommit.size() == 6);
    std::vector<int> nodeColumns;
    for (const auto& entry : layout.colOfCommit)
        nodeColumns.push_back(entry.second);
    bool sawCol0 = false, sawCol1 = false, sawCol2 = false;
    for (const int col : nodeColumns) {
        sawCol0 = sawCol0 || col == 0;
        sawCol1 = sawCol1 || col == 1;
        sawCol2 = sawCol2 || col == 2;
    }
    REQUIRE(sawCol0);
    REQUIRE(sawCol1);
    REQUIRE(sawCol2);
}

TEST_CASE("layoutGraph limit 截断后前若干行与全量一致", "[graph][layout][limit]") {
    const Graph graph = forkThenMerge();
    const GraphLayout full = layoutGraph(graph, 0);
    const GraphLayout top = layoutGraph(graph, 2);
    REQUIRE(minigit::graphNodeCount(top) == 2);
    REQUIRE(top.rows.size() <= full.rows.size());

    std::size_t checked = 0;
    for (std::size_t i = 0; i < top.rows.size() && i < full.rows.size(); ++i) {
        if (top.rows[i].commitId.empty())
            continue;
        REQUIRE(top.rows[i].commitId == full.rows[i].commitId);
        ++checked;
    }
    REQUIRE(checked == 2);
}

TEST_CASE("layoutGraph 同一输入两次布局完全一致（确定性）", "[graph][layout][deterministic]") {
    const Graph graph = forkThenMerge();
    const std::string first = render(graph);
    const std::string second = render(graph);
    REQUIRE(first == second);
}

// 渲染层：宽度、时间、颜色开关

TEST_CASE("graphDisplayWidth 与 graphTruncateToWidth 按显示宽度算", "[graph][render][width]") {
    using minigit::graphDisplayWidth;
    using minigit::graphTruncateToWidth;

    REQUIRE(graphDisplayWidth("abc") == 3);
    REQUIRE(graphDisplayWidth("中文") == 4);           // 全角按 2 列
    REQUIRE(graphDisplayWidth("a中b") == 4);
    REQUIRE(graphDisplayWidth("") == 0);

    SECTION("不超宽时原样返回") {
        REQUIRE(graphTruncateToWidth("abc", 10) == "abc");
    }
    SECTION("超宽时截断并补 ..，且不切断 UTF-8 序列") {
        const std::string cut = graphTruncateToWidth("中文中文中文", 6);
        REQUIRE(graphDisplayWidth(cut) <= 6);
        REQUIRE(cut == "\xE4\xB8\xAD\xE6\x96\x87..");   // 中文..
        // 截断结果必须是合法 UTF-8：最后一字节不能是半个多字节序列
        REQUIRE_FALSE(cut.empty());
        REQUIRE(static_cast<unsigned char>(cut.back()) < 0x80);
    }
    SECTION("宽度 0 表示不截断") {
        REQUIRE(graphTruncateToWidth("中文中文", 0) == "中文中文");
    }
}

TEST_CASE("graphFormatTime 相对时间与绝对日期切换", "[graph][render][time]") {
    using minigit::graphFormatTime;

    REQUIRE(graphFormatTime(1000, 1010) == "刚刚");
    REQUIRE(graphFormatTime(1000, 1000 + 120) == "2 分钟前");
    REQUIRE(graphFormatTime(1000, 1000 + 3 * 3600) == "3 小时前");
    REQUIRE(graphFormatTime(1000, 1000 + 2 * 86400) == "2 天前");
    REQUIRE(graphFormatTime(0, 1000).empty());          // 空时间戳不显示
    REQUIRE(graphFormatTime(1000, 900) == "刚刚");      // 时钟回拨也不出负数
    SECTION("超过 7 天退化成 YYYY-MM-DD") {
        const std::string text = graphFormatTime(1000, 1000 + 400 * 86400);
        REQUIRE(text.size() == 10);
        REQUIRE(text[4] == '-');
        REQUIRE(text[7] == '-');
    }
}

TEST_CASE("renderGraphText 开关生效", "[graph][render][options]") {
    const Graph graph = forkThenMerge();
    const GraphLayout layout = layoutGraph(graph, 0);

    GraphRenderOptions base;
    base.color = false;
    base.unicode = false;
    base.oneline = true;              // 关掉作者时间列，方便单独验证其它开关
    base.now = 4000 + 86400;

    SECTION("unicode=false 用 ASCII，unicode=true 用圆点") {
        const std::string ascii = renderGraphText(graph, layout, base);
        GraphRenderOptions uni = base;
        uni.unicode = true;
        const std::string unicode = renderGraphText(graph, layout, uni);
        REQUIRE(ascii.find('*') != std::string::npos);
        REQUIRE(ascii.find('\xE2') == std::string::npos);          // 没有多字节图形字符
        REQUIRE(unicode.find("\xE2\x97\x8F") != std::string::npos); // ●
    }
    SECTION("color=true 才出现 ANSI 转义") {
        const std::string plain = renderGraphText(graph, layout, base);
        GraphRenderOptions colored = base;
        colored.color = true;
        const std::string withAnsi = renderGraphText(graph, layout, colored);
        REQUIRE(plain.find('\x1b') == std::string::npos);
        REQUIRE(withAnsi.find("\x1b[0m") != std::string::npos);
        // 颜色只加转义，不改变可见文字（去掉转义后两者一致）
        std::string stripped;
        for (std::size_t i = 0; i < withAnsi.size(); ++i) {
            if (withAnsi[i] == '\x1b') {
                while (i < withAnsi.size() && withAnsi[i] != 'm')
                    ++i;
                continue;
            }
            stripped += withAnsi[i];
        }
        REQUIRE(stripped == plain);
    }
    SECTION("showRefs=false 时不画 (HEAD -> main)") {
        GraphRenderOptions noRefs = base;
        noRefs.showRefs = false;
        const std::string text = renderGraphText(graph, layout, noRefs);
        REQUIRE(text.find("HEAD -> main") == std::string::npos);
    }
    SECTION("oneline=false 时才带作者与时间") {
        GraphRenderOptions full = base;
        full.oneline = false;
        const std::string text = renderGraphText(graph, layout, full);
        REQUIRE(text.find("dev work  (B") != std::string::npos);
        REQUIRE(renderGraphText(graph, layout, base).find("(B ") == std::string::npos);  // oneline 里没有作者
    }
    SECTION("空说明退化成占位文字") {
        Graph g = buildGraph({ commit("A", "", "A", 1000) }, { { "main", "A" } }, "main", "A");
        const std::string text = render(g);
        REQUIRE(text.find("(空说明)") != std::string::npos);
    }
    SECTION("多行 message 只显示第一行") {
        Graph g = buildGraph({ commit("A", "subject\nbody body", "A", 1000) },
            { { "main", "A" } }, "main", "A");
        const std::string text = render(g);
        REQUIRE(text.find("subject") != std::string::npos);
        REQUIRE(text.find("body") == std::string::npos);
    }
}

TEST_CASE("空图渲染返回空串，调用方可自行给提示", "[graph][render][empty]") {
    const Graph graph = buildGraph({}, {}, "main", "");
    const GraphLayout layout = layoutGraph(graph, 0);
    GraphRenderOptions options;
    options.color = false;
    REQUIRE(renderGraphText(graph, layout, options).empty());
    REQUIRE(minigit::graphNodeCount(layout) == 0);
    REQUIRE(minigit::renderGraphOnly(layout, options, 0).empty());
    REQUIRE(minigit::renderGraphRuns(graph, layout, options).empty());
}

TEST_CASE("作者与时间都关闭时不得输出空括号", "[graph][render][width]") {
    GraphCommit root;
    root.id = std::string(40, 'a');
    root.shortId = "aaaaaaa";
    root.message = "初始化仓库";
    root.author = "A同学";
    root.timestamp = 1000;

    GraphCommit head = root;
    head.id = std::string(40, 'b');
    head.shortId = "bbbbbbb";
    head.message = "加入泳道图";
    head.parents = { root.id };

    const Graph graph = buildGraph({ head, root }, { { "main", head.id } }, "main", head.id);
    const GraphLayout layout = layoutGraph(graph, 0);

    GraphRenderOptions options;
    options.color = false;
    options.now = 1000;
    options.subjectWidth = 0;
    options.showAuthor = false;
    options.showDate = false;

    const std::string narrow = renderGraphText(graph, layout, options);
    REQUIRE_FALSE(narrow.empty());
    CHECK(narrow.find("()") == std::string::npos);
    CHECK(narrow.find("(A同学") == std::string::npos);

    // 引用标签也关掉后，整行不应残留任何左括号
    options.showRefs = false;
    const std::string bare = renderGraphText(graph, layout, options);
    CHECK(bare.find('(') == std::string::npos);

    // 只开作者：括号成对且内容正确
    options.showAuthor = true;
    const std::string withAuthor = renderGraphText(graph, layout, options);
    CHECK(withAuthor.find("(A同学)") != std::string::npos);

    // 只开时间：括号里是相对时间，不再出现作者
    options.showAuthor = false;
    options.showDate = true;
    const std::string withDate = renderGraphText(graph, layout, options);
    CHECK(withDate.find("(A同学)") == std::string::npos);
    CHECK(withDate.find("()") == std::string::npos);
}