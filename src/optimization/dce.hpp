#pragma once

#include "analysis/cfg.hpp"

namespace optimization {

// 仅过滤 CFG 中的指令和形参列表，保留原始 Koopa IR、控制流和函数签名。
bool EliminateDeadCode(analysis::ControlFlowGraph& cfg);

} // namespace optimization
