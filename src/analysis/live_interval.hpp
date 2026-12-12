#pragma once

#include "liveness.hpp"
#include <cstddef>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

namespace analysis {

using Position = std::size_t;

// 每条 IR 指令的位置编号
struct InstructionPosition {
    Position use;
    Position def;
};

// 单个 SSA Value 的活跃区间
struct LiveInterval {
    koopa_raw_value_t value;

    Position start;
    Position end;

    std::string name;
};

// 整个函数的活跃区间分析结果
struct LiveIntervalResult {
    // IR 指令 -> 指令位置
    std::unordered_map<koopa_raw_value_t, InstructionPosition> positions;

    // 所有 Value 的活跃区间
    std::vector<LiveInterval> intervals;
};

// 构建活跃区间
LiveIntervalResult BuildLiveIntervals(const ControlFlowGraph& cfg, const LivenessResult& liveness);

// 打印活跃区间
void DumpLiveIntervals(const ControlFlowGraph& cfg, const LiveIntervalResult& result,
                       std::ostream& out);

} // namespace analysis