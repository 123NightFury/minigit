#include "CommitGraph.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace minigit {
    namespace {

        /// 一列 = 一条正在向下延伸的边。color 是泳道号：配色跟着泳道走，不跟着列号走，
        /// 所以列因为插入/删除整体平移时，分支的颜色不会串。
        struct Lane {
            std::string expected;
            int color = 0;
        };

        std::string seven(const std::string& id) {
            return id.size() > 7 ? id.substr(0, 7) : id;
        }

        /// 第一个 expected == id 的列下标（可排除某一列）；找不到返回 -1。
        int findLane(const std::vector<Lane>& lanes, const std::string& id, int except) {
            for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
                if (i != except && lanes[i].expected == id)
                    return i;
            }
            return -1;
        }

        /// 按泳道号找当前列下标。删除列会让后面的列整体左移，所以收敛过程一律用泳道号定位。
        int findLaneByColor(const std::vector<Lane>& lanes, int color) {
            for (int i = 0; i < static_cast<int>(lanes.size()); ++i)
                if (lanes[i].color == color)
                    return i;
            return -1;
        }

        GraphCell makeCell(CellGlyph glyph, int lane) {
            GraphCell cell;
            cell.glyph = glyph;
            cell.lane = lane;
            return cell;
        }

        /// 画一整行竖线，其中 onlyColumn 位置换成 glyph（-1 表示全部竖线）。
        GraphRow makePipeRow(const std::vector<Lane>& lanes, int onlyColumn, CellGlyph glyph) {
            GraphRow row;
            for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
                const bool hit = (i == onlyColumn);
                row.cells.push_back(makeCell(hit ? glyph : CellGlyph::Vertical, lanes[i].color));
            }
            return row;
        }

        /// 把 vanishColor 这条列逐步并入 targetColor 那条列，每移动一格输出一行。
        /// 相邻时画一条斜线并删除该列；离得远就先交换列位、把斜线画在新位置上。
        void convergeTo(std::vector<Lane>& lanes, int vanishColor, int targetColor,
            std::vector<GraphRow>& rows) {
            // 循环上限 = 列数，正常一两条分支几步就走完，纯粹防脏数据死循环。
            const int guardMax = static_cast<int>(lanes.size()) + 4;
            for (int guard = 0; guard < guardMax; ++guard) {
                const int col = findLaneByColor(lanes, vanishColor);
                const int tgt = findLaneByColor(lanes, targetColor);
                if (col < 0)
                    return;                       // 该列已经没了
                if (tgt < 0 || tgt == col) {
                    lanes.erase(lanes.begin() + col);   // 目标列已消失 => 就地收掉
                    return;
                }
                if (std::abs(col - tgt) == 1) {
                    // 相邻：这一步就是汇流行，画完删列，结束。
                    rows.push_back(makePipeRow(lanes, col, col > tgt ? CellGlyph::Merge : CellGlyph::Split));
                    lanes.erase(lanes.begin() + col);
                    return;
                }
                const int step = (col < tgt) ? 1 : -1;
                std::swap(lanes[col], lanes[col + step]);
                rows.push_back(makePipeRow(lanes, col + step,
                    step > 0 ? CellGlyph::Split : CellGlyph::Merge));
            }
        }

    }  // namespace

    Graph buildGraph(const std::vector<GraphCommit>& commits,
        const std::map<std::string, std::string>& branchHeads,
        const std::string& currentBranch,
        const std::string& headCommitId) {
        // 按 id 建索引并去重：log() 万一重复给出同一条提交，图上也只应有一个节点。
        std::unordered_map<std::string, const GraphCommit*> index;
        index.reserve(commits.size() * 2 + 1);
        for (const GraphCommit& c : commits) {
            if (!c.id.empty())
                index.emplace(c.id, &c);
        }

        Graph graph;

        // 1) 从每个分支头沿 parents 闭包收集可达提交（多父也一并展开）。
        std::set<std::string> reachable;
        for (const auto& entry : branchHeads) {
            const std::string& branch = entry.first;
            const std::string& head = entry.second;
            if (head.empty()) {
                graph.notes.push_back("分支 " + branch + " 还没有提交");
                continue;
            }
            if (index.find(head) == index.end()) {
                graph.notes.push_back("分支 " + branch + " 指向 " + seven(head) +
                    "，该提交不在 log() 结果中，未画入图中");
                continue;
            }
            std::vector<std::string> stack{ head };
            while (!stack.empty()) {
                const std::string id = stack.back();
                stack.pop_back();
                if (reachable.count(id) != 0)
                    continue;
                const auto it = index.find(id);
                if (it == index.end()) {
                    graph.notes.push_back("提交 " + seven(id) + " 缺失（父链在此截断）");
                    continue;
                }
                reachable.insert(id);
                for (const std::string& parent : it->second->parents) {
                    if (!parent.empty())
                        stack.push_back(parent);
                }
            }
        }

        // 2) 提交集合按 id 排序输出，让后续布局的输入顺序是确定的。
        //    同一条提交可能在入参里重复出现（A 的 log() 若从多个分支头各走一遍就会重复），
        //    图上只能有一个节点，这里按 id 去重、保留第一次出现的那份。
        std::set<std::string> written;
        for (const GraphCommit& c : commits) {
            if (reachable.count(c.id) == 0)
                continue;
            if (!written.insert(c.id).second)
                continue;
            graph.commits.push_back(c);
        }
        std::sort(graph.commits.begin(), graph.commits.end(),
            [](const GraphCommit& a, const GraphCommit& b) { return a.id < b.id; });

        // 3) 分支标签：branchHeads 是 std::map，遍历即字典序；同一条提交上并列成 (main, dev)。
        for (const auto& entry : branchHeads) {
            const std::string& branch = entry.first;
            const std::string& head = entry.second;
            if (head.empty() || reachable.count(head) == 0)
                continue;
            GraphRefLabel label;
            label.text = branch;
            label.isHead = (!headCommitId.empty() && headCommitId == head
                && !currentBranch.empty() && currentBranch == branch);
            graph.refs[head].push_back(label);
        }

        // 4) 游离 HEAD（A 目前不会产生 detached，但契约上留一手）：在最前面补一个 HEAD 标签。
        if (!headCommitId.empty() && reachable.count(headCommitId) != 0) {
            bool hasHeadLabel = false;
            const auto refs = graph.refs.find(headCommitId);
            if (refs != graph.refs.end()) {
                for (const GraphRefLabel& label : refs->second)
                    hasHeadLabel = hasHeadLabel || label.isHead;
            }
            if (!hasHeadLabel) {
                GraphRefLabel label;
                label.text = "HEAD";
                label.isHead = true;
                graph.refs[headCommitId].insert(graph.refs[headCommitId].begin(), label);
            }
        }

        return graph;
    }

    std::vector<GraphCommit> orderForDisplay(const std::vector<GraphCommit>& commits,
        std::size_t limit) {
        std::vector<GraphCommit> nodes;
        std::unordered_map<std::string, int> posOf;
        nodes.reserve(commits.size());
        for (const GraphCommit& c : commits) {
            if (c.id.empty() || posOf.count(c.id) != 0)
                continue;
            posOf.emplace(c.id, static_cast<int>(nodes.size()));
            nodes.push_back(c);
        }
        if (nodes.empty())
            return {};

        // pendingChild[i]：节点 i 在本集合内还有几个「子」没输出，归零才可输出（子先于父）。
        std::vector<int> pendingChild(nodes.size(), 0);
        std::vector<std::vector<int>> parentIdx(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            for (const std::string& parent : nodes[i].parents) {
                const auto it = posOf.find(parent);
                if (it == posOf.end())
                    continue;
                parentIdx[i].push_back(it->second);
                ++pendingChild[it->second];
            }
        }

        std::vector<char> emitted(nodes.size(), 0);
        std::vector<GraphCommit> order;
        order.reserve(nodes.size());

        while (order.size() < nodes.size()) {
            int best = -1;
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                if (emitted[i] != 0 || pendingChild[i] != 0)
                    continue;
                if (best < 0) {
                    best = static_cast<int>(i);
                    continue;
                }
                // 时间新的优先；时间相同取 id 字典序大者 —— 保证同仓库任何时候输出一致。
                if (nodes[i].timestamp > nodes[best].timestamp
                    || (nodes[i].timestamp == nodes[best].timestamp && nodes[i].id > nodes[best].id)) {
                    best = static_cast<int>(i);
                }
            }
            if (best < 0) {
                // 出现环或脏数据：把剩下的按时间倒序补齐，既不丢提交也不会死循环。
                std::vector<int> rest;
                for (std::size_t i = 0; i < nodes.size(); ++i)
                    if (emitted[i] == 0)
                        rest.push_back(static_cast<int>(i));
                std::sort(rest.begin(), rest.end(), [&](int a, int b) {
                    if (nodes[a].timestamp != nodes[b].timestamp)
                        return nodes[a].timestamp > nodes[b].timestamp;
                    return nodes[a].id > nodes[b].id;
                    });
                for (const int i : rest) {
                    emitted[i] = 1;
                    order.push_back(nodes[i]);
                }
                break;
            }
            emitted[best] = 1;
            order.push_back(nodes[best]);
            for (const int p : parentIdx[best])
                --pendingChild[p];
        }

        if (limit != 0 && order.size() > limit)
            order.resize(limit);
        return order;
    }

    GraphLayout layoutGraph(const Graph& graph, std::size_t limit) {
        GraphLayout layout;
        const std::vector<GraphCommit> ordered = orderForDisplay(graph.commits, limit);
        if (ordered.empty())
            return layout;

        std::vector<Lane> lanes;
        int nextColor = 0;

        for (const GraphCommit& commit : ordered) {
            // ---- 1. 找出所有正在等待这条提交的列 ----
            std::vector<int> waiting;
            for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
                if (lanes[i].expected == commit.id)
                    waiting.push_back(i);
            }

            int node = -1;
            if (waiting.empty()) {
                // 没有任何列指向它（本图的第一行，或某分支的头在 log() 之外）：新开一列接住。
                lanes.push_back(Lane{ commit.id, nextColor++ });
                node = static_cast<int>(lanes.size()) - 1;
            }
            else {
                node = waiting.front();
            }
            const int nodeColor = lanes[node].color;

            // ---- 1b. 汇流行：其它列也在等本提交时，先把它们并进本列，再画节点 ----
            // 顺序很关键 —— git 的 | / 那行是画在节点行「上面」的，
            // 先画节点再收列会让斜线跑到父提交后面，历史看起来像断了一截。
            for (auto it = waiting.rbegin(); it != waiting.rend(); ++it) {
                if (*it == node)
                    continue;
                convergeTo(lanes, lanes[*it].color, nodeColor, layout.rows);
            }

            // ---- 2. 解析每个父提交该落在哪一列 ----
            // 第一父一律沿用本列（git 的约定：主干那条线不横向搬家），
            // 其余父（合并进来的分支）若已有列在等它就复用，否则在最右侧新起一列。
            std::vector<int> parentCols;
            for (std::size_t k = 0; k < commit.parents.size(); ++k) {
                const std::string& parent = commit.parents[k];
                if (parent.empty())
                    continue;
                if (parentCols.empty()) {
                    lanes[node].expected = parent;              // 本列原地延续
                    parentCols.push_back(node);
                    continue;
                }
                const int existing = findLane(lanes, parent, node);
                if (existing >= 0) {
                    parentCols.push_back(existing);             // 已有泳道在等它，汇流处由下一步收列
                }
                else {
                    lanes.push_back(Lane{ parent, nextColor++ });
                    parentCols.push_back(static_cast<int>(lanes.size()) - 1);
                }
            }
            const bool isLeaf = parentCols.empty();             // 根提交：本列到此为止
            if (isLeaf)
                lanes[node].expected.clear();

            // ---- 3. 节点行 ----
            GraphRow nodeRow;
            nodeRow.commitId = commit.id;
            for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
                nodeRow.cells.push_back(makeCell(
                    (i == node) ? CellGlyph::Node : CellGlyph::Vertical, lanes[i].color));
            }
            layout.rows.push_back(nodeRow);
            layout.laneOfCommit[commit.id] = nodeColor;
            layout.colOfCommit[commit.id] = node;
            layout.laneCount = std::max(layout.laneCount, nextColor);

            // ---- 4. 合并提交：紧跟一行分叉引导（新分支从主干岔出去）----
            if (parentCols.size() > 1) {
                GraphRow row;
                for (int i = 0; i < static_cast<int>(lanes.size()); ++i) {
                    CellGlyph glyph = CellGlyph::Vertical;
                    for (const int pc : parentCols) {
                        if (pc == i && pc != node)
                            glyph = (pc > node) ? CellGlyph::Split : CellGlyph::Merge;
                    }
                    row.cells.push_back(makeCell(glyph, lanes[i].color));
                }
                layout.rows.push_back(row);
            }

            // ---- 6. 根提交：本列直接消失，不画多余的行 ----
            if (isLeaf) {
                const int pos = findLaneByColor(lanes, nodeColor);
                if (pos >= 0)
                    lanes.erase(lanes.begin() + pos);
            }
        }

        return layout;
    }

}  // namespace minigit