#pragma once

#include "ssa_live_interval.hpp"

namespace analysis {

enum class AllocationMode { Ordinary, Mixed };

// 校验同一 CFG 快照的结果。Spill 仅代表尚未布局的独立位置。
// 不要求边源和目标位置相等，也不限制并行复制环。
void VerifySSAAllocation(const ControlFlowGraph& cfg, const SSALivenessResult& live,
                         const SSALiveIntervalResult& ranges,
                         const riscv_backend::LinearScanResult& allocation, AllocationMode mode);

} // namespace analysis
