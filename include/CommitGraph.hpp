#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace minigit {

    /// 参与画图的一条提交（字段由 cli.cpp 从 A 的 Commit 搬运而来）。
    struct GraphCommit {
        std::string id;                     ///< 40 位完整 id，图内唯一键
        std::string shortId;                ///< 可空；空时渲染层退回取 id 前 7 位
        std::string message;                ///< 提交说明
        std::string author;                 ///< 作者，空串按 unknown 显示
        long long timestamp = 0;            ///< Unix 秒（A 的契约字段）
        std::vector<std::string> parents;   ///< 父 id，[0] 为第一父，其余为合并进来的父
    };

    /// 挂在提交上的引用标签。text 形如 "main"；isHead 表示这一条是 "HEAD -> main"。
    struct GraphRefLabel {
        std::string text;
        bool isHead = false;
    };

    /// 一张待布局的提交图。
    struct Graph {
        std::vector<GraphCommit> commits;                          ///< 已裁剪到「分支头可达」
        std::map<std::string, std::vector<GraphRefLabel>> refs;    ///< commitId -> 标签（main、dev…）
        std::vector<std::string> notes;                            ///< 断链等提示，供 -v 与单测查看
    };

    /// 单元格图形类型。字符本身由渲染层决定（unicode 还是 ASCII 回退）。
    enum class CellGlyph {
        None,       ///< 空白
        Node,       ///< 提交节点
        Vertical,   ///< 竖直管道
        Split,      ///< 向右下分叉（\）
        Merge,      ///< 向左下汇流（/）
    };

    struct GraphCell {
        CellGlyph glyph = CellGlyph::None;
        int lane = -1;      ///< 配色用的泳道号；None 时为 -1
    };

    /// 布局输出的一行。commitId 为空表示纯连接行（只画 | / \ 的那些行）。
    struct GraphRow {
        std::string commitId;
        std::vector<GraphCell> cells;
    };

    struct GraphLayout {
        std::vector<GraphRow> rows;
        int laneCount = 0;                       ///< 实际用掉的泳道数
        std::map<std::string, int> laneOfCommit; ///< commitId -> 节点所在泳道
        std::map<std::string, int> colOfCommit;  ///< commitId -> 节点所在列（0 基）
    };

    Graph buildGraph(const std::vector<GraphCommit>& commits,
        const std::map<std::string, std::string>& branchHeads,
        const std::string& currentBranch,
        const std::string& headCommitId);

    std::vector<GraphCommit> orderForDisplay(const std::vector<GraphCommit>& commits,
        std::size_t limit = 0);

    GraphLayout layoutGraph(const Graph& graph, std::size_t limit = 0);

}  // namespace minigit