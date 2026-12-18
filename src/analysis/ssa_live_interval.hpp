#pragma once

#include "live_interval.hpp"
#include "ssa_liveness.hpp"

namespace riscv_backend {
struct LinearScanResult;
}

namespace analysis {

// 闭区间。0 定义全部函数参数。按布局依次编号：块入口（并行定义）、
// 每条指令的 use 和 def、块出口（所有出边共用的实参读取位置）。
struct SSALiveIntervalResult : LiveIntervalResult {
    std::unordered_map<koopa_raw_basic_block_t, Position> entries;
    std::unordered_map<koopa_raw_basic_block_t, Position> exits;
    std::unordered_map<koopa_raw_value_t, Position> definitions;
};

SSALiveIntervalResult BuildSSALiveIntervals(const ControlFlowGraph& cfg,
                                             const SSALivenessResult& live);

void DumpSSALiveIntervals(const ControlFlowGraph& cfg, const SSALiveIntervalResult& ranges,
                          const ValueSet& across, std::ostream& out,
                          const riscv_backend::LinearScanResult* allocation = nullptr);

} // namespace analysis
