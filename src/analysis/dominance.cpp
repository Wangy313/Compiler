#include "dominance.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>

namespace analysis {
namespace {

using Block = koopa_raw_basic_block_t;
using BlockOrder = std::unordered_map<Block, std::size_t>;

struct Frame {
    Block block;
    std::size_t next = 0;
};

// 显式保存 DFS 栈，避免深层控制流耗尽调用栈。
void BuildRPO(const ControlFlowGraph& cfg, DominanceInfo& result) {
    std::vector<Frame> stack{{result.entry}};
    result.reachable.insert(result.entry);
    while (!stack.empty()) {
        auto& frame = stack.back();
        const auto& successors = cfg.nodes.at(frame.block).successors;
        if (frame.next == successors.size()) {
            result.rpo.push_back(frame.block);
            stack.pop_back();
            continue;
        }
        Block next = successors[frame.next++];
        if (next == result.entry)
            throw std::invalid_argument("AnalyzeDominance: reachable edge to entry block");
        if (result.reachable.insert(next).second)
            stack.push_back({next});
    }
    std::reverse(result.rpo.begin(), result.rpo.end());
}

// RPO 编号从入口的 0 开始。沿已知 IDom 链上升时编号严格减小。
Block Intersect(Block a, Block b, const BlockOrder& order, const DominanceInfo& result) {
    while (a != b) {
        if (order.at(a) > order.at(b))
            a = result.idom.at(a);
        else
            b = result.idom.at(b);
    }
    return a;
}

void BuildTree(const ControlFlowGraph& cfg, DominanceInfo& result) {
    BlockOrder order;
    for (std::size_t i = 0; i < result.rpo.size(); ++i)
        order.emplace(result.rpo[i], i);

    // Cooper–Harvey–Kennedy：只用已有 IDom 的前驱，后续轮次再纳入回边。
    result.idom[result.entry] = result.entry;
    bool changed;
    do {
        changed = false;
        for (std::size_t i = 1; i < result.rpo.size(); ++i) {
            Block bb = result.rpo[i];
            Block parent = nullptr;
            for (Block pred : cfg.nodes.at(bb).predecessors) {
                // 不可达块从未登记到 idom。
                if (!result.idom.count(pred))
                    continue;
                parent = parent ? Intersect(parent, pred, order, result) : pred;
            }
            // 非入口可达块至少有一个 RPO 编号更小的 DFS 树前驱。
            if (!parent)
                throw std::logic_error("AnalyzeDominance: inconsistent CFG predecessors");
            auto& current = result.idom[bb];
            if (current != parent) {
                current = parent;
                changed = true;
            }
        }
    } while (changed);
    result.idom.at(result.entry) = nullptr;

    // 按原布局登记子节点，保证支配树遍历与打印顺序稳定。
    for (Block bb : cfg.blocks) {
        if (!result.reachable.count(bb))
            continue;
        result.children.try_emplace(bb);
        result.frontier.try_emplace(bb);
        if (Block parent = result.idom.at(bb))
            result.children[parent].push_back(bb);
    }
}

void BuildFrontiers(const ControlFlowGraph& cfg, DominanceInfo& result) {
    // RebuildEdges 已将同一来源的两条分支边去重。
    for (Block bb : result.rpo) {
        const auto& preds = cfg.nodes.at(bb).predecessors;
        auto reachable = [&](Block pred) { return result.reachable.count(pred); };
        if (std::count_if(preds.begin(), preds.end(), reachable) < 2)
            continue;
        Block stop = result.idom.at(bb);
        for (Block pred : preds) {
            if (!reachable(pred))
                continue;
            // 回边可能经过 bb 自身。两条路径汇合后无需重复遍历公共部分。
            for (Block runner = pred; runner != stop; runner = result.idom.at(runner)) {
                if (!result.frontier.at(runner).insert(bb).second)
                    break;
            }
        }
    }
}

const char* Name(Block block) {
    return block->name ? block->name : "<unnamed>";
}

void PrintBlocks(const std::vector<Block>& blocks, std::ostream& out) {
    out << '[';
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (i)
            out << ", ";
        out << Name(blocks[i]);
    }
    out << ']';
}

} // namespace

DominanceInfo AnalyzeDominance(const ControlFlowGraph& cfg) {
    DominanceInfo result;
    if (cfg.blocks.empty())
        return result;
    result.entry = cfg.blocks.front();
    BuildRPO(cfg, result);
    BuildTree(cfg, result);
    BuildFrontiers(cfg, result);

    std::size_t time = 0;
    std::vector<Frame> stack{{result.entry}};
    while (!stack.empty()) {
        auto& frame = stack.back();
        if (frame.next == 0)
            result.subtrees_[frame.block].begin = time++;
        const auto& children = result.children.at(frame.block);
        if (frame.next < children.size()) {
            stack.push_back({children[frame.next++]});
        } else {
            result.subtrees_.at(frame.block).end = time;
            stack.pop_back();
        }
    }
    return result;
}

bool DominanceInfo::Dominates(Block a, Block b) const {
    auto x = subtrees_.find(a);
    auto y = subtrees_.find(b);
    if (x == subtrees_.end() || y == subtrees_.end())
        return false;
    return x->second.begin <= y->second.begin && y->second.begin < x->second.end;
}

BlockSet DominanceInfo::ComputeIDF(const BlockSet& def_blocks) const {
    BlockSet result;
    BlockSet scheduled;
    std::vector<Block> work;
    for (Block bb : def_blocks) {
        if (reachable.count(bb)) {
            scheduled.insert(bb);
            work.push_back(bb);
        }
    }
    while (!work.empty()) {
        Block bb = work.back();
        work.pop_back();
        for (Block next : frontier.at(bb)) {
            result.insert(next);
            if (scheduled.insert(next).second)
                work.push_back(next);
        }
    }
    return result;
}

void DumpDominance(const ControlFlowGraph& cfg, const DominanceInfo& result, std::ostream& out) {
    out << "========== Dominance Analysis ==========\n";
    out << "Function: " << (cfg.function && cfg.function->name ? cfg.function->name : "<unnamed>")
        << "\n\nRPO: ";
    PrintBlocks(result.rpo, out);
    out << "\n\n";

    BlockOrder order;
    for (std::size_t i = 0; i < cfg.blocks.size(); ++i)
        order.emplace(cfg.blocks[i], i);
    for (Block bb : cfg.blocks) {
        out << "Block: " << Name(bb) << '\n';
        if (!result.reachable.count(bb)) {
            out << "  Reachable: no\n  IDom: <none>\n  Children: []\n  Frontier: []\n\n";
            continue;
        }
        Block parent = result.idom.at(bb);
        out << "  Reachable: yes\n  IDom: " << (parent ? Name(parent) : "<none>") << "\n  Children: ";
        PrintBlocks(result.children.at(bb), out);
        out << "\n  Frontier: ";
        const auto& frontier = result.frontier.at(bb);
        std::vector<Block> sorted(frontier.begin(), frontier.end());
        std::sort(sorted.begin(), sorted.end(), [&](Block a, Block b) {
            return order.at(a) < order.at(b);
        });
        PrintBlocks(sorted, out);
        out << "\n\n";
    }
    out << "========================================\n";
}

} // namespace analysis
