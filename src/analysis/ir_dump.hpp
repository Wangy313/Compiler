#pragma once

#include "cfg.hpp"

namespace analysis {

// 函数级调试视图。省略模块声明和全局定义，不保证可独立重新解析。
void DumpIR(const ControlFlowGraph& cfg, std::ostream& out);

} // namespace analysis
