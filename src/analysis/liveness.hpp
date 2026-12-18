#pragma once

#include "cfg.hpp"
#include "koopa.h"
#include <iosfwd>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace analysis {

using ValueSet = std::unordered_set<koopa_raw_value_t>;

// 地址未逃逸且仅由直接 load/store 访问的局部整数。
ValueSet FindLocalScalars(const ControlFlowGraph& cfg);

struct BlockLiveness {
    ValueSet use;
    ValueSet def;
    ValueSet live_in;
    ValueSet live_out;
};

struct LivenessResult {
    // 基本块级活跃性
    std::unordered_map<koopa_raw_basic_block_t, BlockLiveness> blocks;

    // 每条指令执行后的活跃变量集合
    std::unordered_map<koopa_raw_value_t, ValueSet> live_after;
};

// 判断一个 Koopa 值是否参与活跃性分析。跟踪 i32 或指针类型的函数形参，
bool IsTrackedValue(koopa_raw_value_t value);

// 后端及旧优化使用的无边实参接口。枚举带参 SSA 指令请用 GetAllOperands。
std::vector<koopa_raw_value_t> GetOperands(koopa_raw_value_t inst);

// 分析一个函数的控制流图。先统计每个块中先于定义使用的值（use）和块内定义的值（def），
// 再沿控制流反向迭代，求出块入口和出口的活跃集合，最后逆序扫描块内指令得到 live_after。
LivenessResult AnalyzeLiveness(const ControlFlowGraph& cfg);

// 将该函数已有的分析结果写入 out，便于调试。按块列出 use、def、live_in、live_out，
// 再逐条列出指令定义和使用的值，以及执行后仍然活跃的值。
void DumpLiveness(const ControlFlowGraph& cfg, const LivenessResult& result, std::ostream& out);

} // namespace analysis
