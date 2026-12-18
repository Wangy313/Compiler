#pragma once

#include <cstddef>
#include <deque>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

#include "koopa.h"

namespace analysis {

using ValueMap = std::unordered_map<koopa_raw_value_t, koopa_raw_value_t>;

struct BasicBlockInfo {
    // 当前块参数的唯一来源。参数定义在块入口，不属于可执行指令。
    std::vector<koopa_raw_value_t> params;

    // 分析和后端共用的指令序列，允许优化 pass 删除指令。
    std::vector<koopa_raw_value_data_t*> instructions;

    // 当前基本块的所有前驱
    std::vector<koopa_raw_basic_block_t> predecessors;

    // 当前基本块的所有后继
    std::vector<koopa_raw_basic_block_t> successors;
};

// CFG 借用原始块、类型、常量、函数形参和全局对象。raw builder 必须比 CFG 活得更久。
struct ControlFlowGraph {
    ControlFlowGraph() = default;
    ControlFlowGraph(const ControlFlowGraph&) = delete;
    ControlFlowGraph(ControlFlowGraph&&) = default;

    // 原指令或块参数 -> 可改写的副本。即使移除指令，使用它的操作数指针也仍然有效。
    std::unordered_map<koopa_raw_value_t, koopa_raw_value_data_t> values;
    std::unordered_map<koopa_raw_value_t, koopa_raw_basic_block_t> param_owners;

    // 键为稳定指令对象内的 slice 地址。每个 call、跳转和分支臂独占一个数组。
    std::unordered_map<const koopa_raw_slice_t*, std::vector<const void*>> operand_slices;

    // 内联、展开等 Pass 创建的指令需要在插入其他指令后保持地址稳定。
    std::deque<koopa_raw_value_data_t> generated;
    koopa_raw_value_data_t* Clone(koopa_raw_value_t source, const ValueMap& replacements);

    // 在 deque 中原地构造，块和名称一起随 CFG 移动。data 只作身份与标签，
    // 参数和指令仍以 nodes 为准。
    struct GeneratedBlock {
        std::string name;
        koopa_raw_basic_block_data_t data{};
    };
    std::deque<GeneratedBlock> generated_blocks;

    // CFG 对应的函数
    koopa_raw_function_t function = nullptr;

    // 需要接收的形参，参数位置由原始 func_arg_ref.index 决定。
    std::vector<koopa_raw_value_t> params;

    // 按照原始 IR 顺序保存基本块
    std::vector<koopa_raw_basic_block_t> blocks;

    // 基本块 -> 控制流信息
    std::unordered_map<koopa_raw_basic_block_t, BasicBlockInfo> nodes;
};

const std::vector<koopa_raw_value_t>& GetBlockParams(const ControlFlowGraph& cfg,
                                                     koopa_raw_basic_block_t bb);
// 非当前 CFG 的块参数返回 nullptr。
koopa_raw_basic_block_t GetBlockParamOwner(const ControlFlowGraph& cfg, koopa_raw_value_t value);

// 追加后原参数的 Value 身份不变，但序列迭代器可能失效。调用者负责补齐全部入边。
koopa_raw_value_t AppendBlockParam(ControlFlowGraph& cfg, koopa_raw_basic_block_t bb,
                                   koopa_raw_type_t type);

enum class EdgeKind { Jump, True, False };

// 边由终结指令和分支臂标识。移除、替换或改写终结指令的种类或目标后须重新取边。
// 仅更新参数不会使边失效。source 用于写入时核对当前 CFG 中的终结指令。
struct Edge {
    koopa_raw_basic_block_t source;
    koopa_raw_value_t terminator;
    EdgeKind kind;
};

std::vector<Edge> GetOutgoingEdges(const ControlFlowGraph& cfg, koopa_raw_basic_block_t bb);
koopa_raw_basic_block_t GetEdgeTarget(Edge edge);
std::vector<koopa_raw_value_t> GetEdgeArgs(Edge edge);

// 单次写入必须匹配目标的全部当前参数。构造期间允许其他入边暂未填写。
// 替换实参后原 slice.buffer 失效，应重新读取。GetEdgeArgs 返回独立序列。
void SetEdgeArgs(ControlFlowGraph& cfg, Edge edge, const std::vector<koopa_raw_value_t>& args);

// 按输入顺序返回拆出的块。原边参数转移给新 jump，原边指向无参新块。
// 批量修改后重建邻接表，相关终结指令上的旧 Edge 均须重新获取。
std::vector<koopa_raw_basic_block_t> SplitEdges(ControlFlowGraph& cfg,
                                                const std::vector<Edge>& edges);

// 仅在所有参数引用已重写、入边传值已转成显式操作后调用。
void ClearBlockArguments(ControlFlowGraph& cfg);

// 完成构造后检查所有块参数和入边。尚未消解的 CFG 不得进入现有优化和后端。
void ValidateBlockArguments(const ControlFlowGraph& cfg);
void RequireNoBlockArguments(const ControlFlowGraph& cfg);

bool SameType(koopa_raw_type_t a, koopa_raw_type_t b);

enum class UseKind {
    BinaryLHS, BinaryRHS, LoadSource, StoreValue, StoreDestination,
    GetPtrSource, GetPtrIndex, GetElemPtrSource, GetElemPtrIndex,
    CallArgument, BranchCondition, BranchTrueArgument, BranchFalseArgument,
    JumpArgument, ReturnValue
};

struct OperandSite {
    koopa_raw_value_t value;
    UseKind kind;
    std::size_t index; // 仅数组操作数使用，其他位置为 0。
};

std::vector<OperandSite> GetOperandSites(koopa_raw_value_t inst);

// 按出现顺序保留重复值，分支依次枚举条件、真分支实参、假分支实参。
std::vector<koopa_raw_value_t> GetAllOperands(koopa_raw_value_t inst);

// 用替换表改写操作数，调用和边实参使用 CFG 自己的存储。
void RemapOperands(ControlFlowGraph& cfg, koopa_raw_value_data_t& inst, const ValueMap& replacements);

// 构建函数的控制流图
ControlFlowGraph BuildCFG(koopa_raw_function_t func);

// 按当前终结指令重新构建前驱和后继。
void RebuildEdges(ControlFlowGraph& cfg);

// 打印控制流图
void DumpCFG(const ControlFlowGraph& cfg, std::ostream& out);

} // namespace analysis
