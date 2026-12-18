#include "simplify_cfg.hpp"

#include <algorithm>
#include <unordered_set>
#include <vector>

namespace optimization {
namespace {

using Block = koopa_raw_basic_block_t;
using analysis::ControlFlowGraph;

bool SimplifyBranches(ControlFlowGraph& cfg) {
    bool changed = false;
    for (auto bb : cfg.blocks) {
        auto& kind = cfg.nodes.at(bb).instructions.back()->kind;
        if (kind.tag != KOOPA_RVT_BRANCH)
            continue;
        const auto& br = kind.data.branch;
        if (br.true_args.len || br.false_args.len)
            continue;
        Block target = br.true_bb;
        if (br.cond->kind.tag == KOOPA_RVT_INTEGER)
            target = br.cond->kind.data.integer.value ? br.true_bb : br.false_bb;
        else if (br.true_bb != br.false_bb)
            continue;

        kind.tag = KOOPA_RVT_JUMP;
        kind.data.jump = {target, {nullptr, 0, KOOPA_RSIK_VALUE}};
        changed = true;
    }
    return changed;
}

// 从入口搜索，连同没有外部入口的循环一起删除。
bool RemoveUnreachable(ControlFlowGraph& cfg) {
    std::vector<Block> work{cfg.blocks.front()};
    std::unordered_set<Block> reachable;
    while (!work.empty()) {
        auto bb = work.back();
        work.pop_back();
        if (!reachable.insert(bb).second)
            continue;
        for (auto next : cfg.nodes.at(bb).successors)
            work.push_back(next);
    }
    auto dead = [&](Block bb) {
        if (reachable.count(bb))
            return false;
        cfg.nodes.erase(bb);
        return true;
    };
    auto end = std::remove_if(cfg.blocks.begin(), cfg.blocks.end(), dead);
    bool changed = end != cfg.blocks.end();
    cfg.blocks.erase(end, cfg.blocks.end());
    return changed;
}

bool MergeBlocks(ControlFlowGraph& cfg) {
    for (auto bb : cfg.blocks) {
        auto head = cfg.nodes.find(bb);
        if (head == cfg.nodes.end())
            continue;
        auto& insts = head->second.instructions;
        while (insts.back()->kind.tag == KOOPA_RVT_JUMP) {
            const auto& jump = insts.back()->kind.data.jump;
            Block target = jump.target;
            if (target == bb || target == cfg.blocks.front() ||
                !analysis::GetBlockParams(cfg, target).empty() || jump.args.len)
                break;
            const auto& tail = cfg.nodes.at(target);
            // 唯一前驱保证没有其他指令还会跳到被合并的块。
            if (tail.predecessors.size() != 1)
                break;
            insts.pop_back();
            insts.insert(insts.end(), tail.instructions.begin(), tail.instructions.end());
            cfg.nodes.erase(target);
        }
    }
    auto merged = [&](Block bb) { return !cfg.nodes.count(bb); };
    auto end = std::remove_if(cfg.blocks.begin(), cfg.blocks.end(), merged);
    bool changed = end != cfg.blocks.end();
    cfg.blocks.erase(end, cfg.blocks.end());
    return changed;
}

} // namespace

bool SimplifyCFG(analysis::ControlFlowGraph& cfg) {
    if (cfg.blocks.empty())
        return false;
    bool branches = SimplifyBranches(cfg);
    if (branches)
        analysis::RebuildEdges(cfg);
    bool unreachable = RemoveUnreachable(cfg);
    if (unreachable)
        analysis::RebuildEdges(cfg);
    bool merged = MergeBlocks(cfg);
    if (merged)
        analysis::RebuildEdges(cfg);
    return branches || unreachable || merged;
}

} // namespace optimization
