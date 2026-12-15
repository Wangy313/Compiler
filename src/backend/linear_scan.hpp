#pragma once

#include "analysis/live_interval.hpp"

#include <cstddef>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

namespace riscv_backend {

// 一个 SSA Value 的最终分配位置
struct ValueLocation {
    // -1 表示分配到栈上
    int reg = -1;

    bool IsSpilled() const { return reg == -1; }
};

// 整个函数的寄存器分配结果
struct LinearScanResult {
    // SSA Value -> 分配位置
    std::unordered_map<koopa_raw_value_t, ValueLocation> locations;

    // 寄存器池
    std::vector<std::string> registers;

    // 最终实际使用的物理寄存器
    std::vector<std::string> used_regs;
};

// 执行 Linear Scan 寄存器分配
LinearScanResult AllocateLinearScan(const analysis::LiveIntervalResult& intervals,
                                    std::size_t reg_count = 12);

// 支持 Caller-saved 与 Callee-saved 的混合线性扫描
LinearScanResult
AllocateMixedLinearScan(const analysis::LiveIntervalResult& intervals,
                        const std::unordered_set<koopa_raw_value_t>& live_across_calls);

// 打印寄存器分配结果
void DumpLinearScan(const analysis::LiveIntervalResult& intervals, const LinearScanResult& result,
                    std::ostream& out);

} // namespace riscv_backend