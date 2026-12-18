#pragma once

#include "analysis/cfg.hpp"

namespace optimization {

// 化简分支、删除不可达块，并合并只有一条进入路径的直接跳转目标。
bool SimplifyCFG(analysis::ControlFlowGraph& cfg);

} // namespace optimization
