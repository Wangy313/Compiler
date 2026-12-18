#pragma once

#include "analysis/cfg.hpp"

#include <cstddef>
#include <string>

namespace optimization {

struct Mem2RegStats {
    std::size_t promoted_allocs = 0;
    std::size_t inserted_block_params = 0;
    std::size_t inserted_edge_args = 0;
    std::size_t removed_allocs = 0;
    std::size_t removed_loads = 0;
    std::size_t removed_stores = 0;
    std::size_t replaced_uses = 0; // 原始使用位置数，含随后被移除的 store 中的使用
    std::string skip_reason;
};

// 独立 SSA 变换。false 表示跳过且 CFG 未改变。成功后必须重新构建分析快照，
// 仍含块参数的结果不能交给旧优化流水线或后端。
bool PromoteMemoryToRegister(analysis::ControlFlowGraph& cfg);
bool PromoteMemoryToRegister(analysis::ControlFlowGraph& cfg, Mem2RegStats& stats);

} // namespace optimization
