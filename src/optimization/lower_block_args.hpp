#pragma once

#include "analysis/cfg.hpp"
#include <cstddef>

namespace optimization {

struct SSALoweringStats {
    std::size_t removed_block_params = 0;
    std::size_t removed_edge_args = 0;
    std::size_t inserted_allocs = 0;
    std::size_t inserted_loads = 0;
    std::size_t inserted_stores = 0;
    std::size_t split_edges = 0;
    std::size_t inserted_blocks = 0;
};

// 仅支持 i32 块参数。false 表示原本已消解。非法输入抛异常；提交期间若发生
// 异常不可继续生成代码。成功后所有先前的 CFG 分析快照均应丢弃。
bool LowerBlockArguments(analysis::ControlFlowGraph& cfg, SSALoweringStats* stats = nullptr);

} // namespace optimization
