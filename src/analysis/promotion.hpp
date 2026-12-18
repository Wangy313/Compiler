#pragma once

#include "dominance.hpp"

#include <string>
#include <vector>

namespace analysis {

// 只描述当前 CFG 快照。修改指令、操作数或边之后须重新计算。
struct PromotionInfo {
    koopa_raw_value_t alloc = nullptr;
    std::vector<koopa_raw_value_t> loads;
    std::vector<koopa_raw_value_t> stores;
    BlockSet def_blocks; // 直接 store 所在块，不把 alloc 当成初值
    BlockSet use_blocks; // 所有直接 load 所在块，包括块内覆盖后的读取

    BlockSet must_in_blocks;
    BlockSet must_out_blocks;
    BlockSet live_in_blocks;
    BlockSet live_out_blocks;
    BlockSet phi_blocks; // 仅是计划，尚未创建任何块参数
    std::string rejection_reason;
};

struct PromotionAnalysisResult {
    // 两组各自保留当前指令顺序。未读的槽保守跳过。
    std::vector<PromotionInfo> promotable;
    std::vector<PromotionInfo> rejected;
    // 不可达区域或 VerifySSA 不支持的 IR 会使整个函数跳过。
    std::string skip_reason;
};

PromotionAnalysisResult AnalyzePromotion(const ControlFlowGraph& cfg);
void DumpPromotionAnalysis(const ControlFlowGraph& cfg, const PromotionAnalysisResult& result,
                           std::ostream& out);

} // namespace analysis
