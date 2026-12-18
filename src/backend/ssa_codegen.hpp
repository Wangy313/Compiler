#pragma once

#include "analysis/ssa_liveness.hpp"
#include "linear_scan.hpp"
#include "parallel_copy.hpp"

namespace riscv_backend {

using StackSlots = std::unordered_map<koopa_raw_value_t, int32_t>;

struct EdgePlan {
    std::string target;
    std::string label; // 仅带实际复制的条件边需要跳板。
    ResolvedCopies copies;
    std::size_t trace = 0;
};

// 借用已验证的 CFG 快照。分配后只创建机器标签，不改写基本块或边。
class NativeSSA {
public:
    NativeSSA(const analysis::ControlFlowGraph& cfg, bool mixed);
    const LinearScanResult& Allocation() const { return allocation_; }

    // 先布局真实对象和所有溢出槽，再为每条边解析复制。label_id 在模块内递增。
    void Plan(const analysis::ControlFlowGraph& cfg, const StackSlots& slots,
              std::size_t& label_id, std::size_t& trace_id);
    void EmitJump(analysis::Edge edge, Assembly& code) const;
    void EmitBranch(analysis::Edge yes, analysis::Edge no, const std::string& cond,
                    Assembly& code) const;
    const std::string& Label(koopa_raw_basic_block_t bb) const { return labels_.at(bb); }

private:
    analysis::SSALivenessResult live_;
    LinearScanResult allocation_;
    std::unordered_map<koopa_raw_basic_block_t, std::string> labels_;
    std::unordered_map<analysis::Edge, EdgePlan, analysis::EdgeHash, analysis::SameEdge> plans_;
};

void DumpFinalCopies(const Assembly& code, std::size_t trace_count, std::ostream& out);

} // namespace riscv_backend
