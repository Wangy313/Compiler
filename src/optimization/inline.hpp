#pragma once

#include "analysis/cfg.hpp"

namespace optimization {

bool InlineSmallFunctions(analysis::ControlFlowGraph& cfg);

} // namespace optimization
