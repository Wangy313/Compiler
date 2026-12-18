#pragma once

#include "analysis/cfg.hpp"

namespace optimization {

bool UnrollSmallLoops(analysis::ControlFlowGraph& cfg);
bool ReduceInductionVariables(analysis::ControlFlowGraph& cfg);
bool HoistLoopInvariants(analysis::ControlFlowGraph& cfg);

} // namespace optimization
