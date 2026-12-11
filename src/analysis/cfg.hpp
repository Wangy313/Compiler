#pragma once

#include <iosfwd>
#include <unordered_map>
#include <vector>

#include "koopa.h"

namespace analysis {

struct BasicBlockInfo {
    // 当前基本块的所有前驱
    std::vector<koopa_raw_basic_block_t> predecessors;

    // 当前基本块的所有后继
    std::vector<koopa_raw_basic_block_t> successors;
};

struct ControlFlowGraph {
    // CFG 对应的函数
    koopa_raw_function_t function = nullptr;

    // 按照原始 IR 顺序保存基本块
    std::vector<koopa_raw_basic_block_t> blocks;

    // 基本块 -> 控制流信息
    std::unordered_map<koopa_raw_basic_block_t, BasicBlockInfo> nodes;
};

// 构建函数的控制流图
ControlFlowGraph BuildCFG(koopa_raw_function_t func);

// 打印控制流图
void DumpCFG(const ControlFlowGraph& cfg, std::ostream& out);

} // namespace analysis