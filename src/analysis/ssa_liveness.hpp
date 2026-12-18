#pragma once

#include "liveness.hpp"

namespace analysis {

struct SSABlockLiveness {
    ValueSet params;
    ValueSet live_in;  // 并行定义前
    ValueSet body_in;  // 并行定义后
    ValueSet live_out;
};

struct EdgeHash {
    std::size_t operator()(Edge e) const {
        return std::hash<koopa_raw_value_t>{}(e.terminator) ^ static_cast<std::size_t>(e.kind);
    }
};

struct SameEdge {
    bool operator()(Edge a, Edge b) const {
        return a.terminator == b.terminator && a.kind == b.kind;
    }
};

// 以下结果借用当前 CFG 的身份，任何改写后必须重新分析。
struct SSALivenessResult {
    std::unordered_map<koopa_raw_basic_block_t, SSABlockLiveness> blocks;
    std::unordered_map<Edge, ValueSet, EdgeHash, SameEdge> live_edge;
    std::unordered_map<koopa_raw_value_t, ValueSet> live_before;
    std::unordered_map<koopa_raw_value_t, ValueSet> live_after;
};

bool IsSSATrackedValue(koopa_raw_value_t value);
// 先调用 VerifySSA，拒绝含不可达块的 CFG。边实参仅在对应边上使用。
SSALivenessResult AnalyzeSSALiveness(const ControlFlowGraph& cfg);
ValueSet CollectSSALiveAcrossCalls(const SSALivenessResult& live);
void DumpSSALiveness(const ControlFlowGraph& cfg, const SSALivenessResult& live, std::ostream& out);

} // namespace analysis
