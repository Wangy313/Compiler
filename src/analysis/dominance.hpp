#pragma once

#include "cfg.hpp"

#include <cstddef>
#include <iosfwd>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace analysis {

using BlockSet = std::unordered_set<koopa_raw_basic_block_t>;

// 只对当前 CFG 快照有效。基本块由原 CFG 引用，控制流改变后需重新分析。
struct DominanceInfo {
    using Block = koopa_raw_basic_block_t;

    Block entry = nullptr;
    BlockSet reachable;
    std::vector<Block> rpo;

    // 仅登记可达块。入口的直接支配者为 nullptr，叶子的 children 为空。
    std::unordered_map<Block, Block> idom;
    std::unordered_map<Block, std::vector<Block>> children;
    std::unordered_map<Block, BlockSet> frontier;

    // 包含自支配。任一参数为空或不可达时返回 false。
    bool Dominates(Block a, Block b) const;

    // 忽略空指针和不可达定义块。定义块本身也可能出现在 IDF 中。
    BlockSet ComputeIDF(const BlockSet& def_blocks) const;

private:
    // 支配树中每棵子树占据连续的 DFS 先序区间 [begin, end)。
    struct Subtree {
        std::size_t begin;
        std::size_t end;
    };
    std::unordered_map<Block, Subtree> subtrees_;

    friend DominanceInfo AnalyzeDominance(const ControlFlowGraph& cfg);
};

// 要求 CFG 的前驱和后继已同步。拒绝从可达块回到入口的边。
DominanceInfo AnalyzeDominance(const ControlFlowGraph& cfg);

void DumpDominance(const ControlFlowGraph& cfg, const DominanceInfo& result, std::ostream& out);

} // namespace analysis
