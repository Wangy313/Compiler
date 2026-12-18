#pragma once

#include "cfg.hpp"

namespace analysis {

// 所有验证均为只读。失败时抛出带原因的异常。不可达块仍检查结构、类型、
// 引用身份和同块顺序，但不对其做跨块支配证明。调用者须检查返回的列表。
struct VerificationResult {
    std::vector<koopa_raw_basic_block_t> unreachable;
};

// 结构与边参数检查。要求输入为有函数体的当前 CFG。
void VerifyCFG(const ControlFlowGraph& cfg);
// 函数级检查，信任 builder 提供的全局符号与被调函数的模块归属。
// 支持 SysY 的 i32、数组对象、指针和 void，不支持 undef 及聚合值运算。
VerificationResult VerifySSA(const ControlFlowGraph& cfg);
// 对已验证 SSA 预检现有后端的标签和普通指令限制，允许尚有边实参。
void CheckBackendInstructions(const ControlFlowGraph& cfg);
VerificationResult VerifyLoweredCFG(const ControlFlowGraph& cfg);

} // namespace analysis
