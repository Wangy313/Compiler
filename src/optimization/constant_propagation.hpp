#pragma once

#include "analysis/cfg.hpp"

namespace optimization {

// 折叠 i32 表达式，传播所有可达前驱上一致的局部标量常量。
bool PropagateConstants(analysis::ControlFlowGraph& cfg);

} // namespace optimization
