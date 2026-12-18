#pragma once

#include <functional>
#include <iosfwd>
#include <string>

namespace analysis {
struct ControlFlowGraph;
}

namespace riscv_backend {

void GenerateRiscv(const std::string& ir, std::ostream& out, bool perf = false);

// 独立测试入口：直接输入已构造好的 SSA，跳过旧 IR Pass，显式选择后端。
enum class SSAInputMode { Native, Stack };
void GenerateRiscvFromSSA(const std::string& ir, std::ostream& out, SSAInputMode mode);

// 独立实验入口：在原 IR 管线之后、后端分析之前运行回调并验证结果。
using IRTransform = std::function<void(analysis::ControlFlowGraph&)>;
void GenerateRiscvWithTransform(const std::string& ir, std::ostream& out, bool perf,
                                const IRTransform& transform);

} // namespace riscv_backend
