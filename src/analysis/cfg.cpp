#include "cfg.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>

namespace analysis {
namespace {

// 添加控制流边 from → to，同时把 to 记为 from 的后继，把 from 记为 to 的前驱。
void AddEdge(ControlFlowGraph& cfg, koopa_raw_basic_block_t from, koopa_raw_basic_block_t to) {
    auto& successors = cfg.nodes.at(from).successors;
    auto& predecessors = cfg.nodes.at(to).predecessors;
    // 条件分支的两个目标可能是同一个块，此时两个列表都只登记一次。
    if (std::find(successors.begin(), successors.end(), to) == successors.end()) {
        successors.push_back(to);
        predecessors.push_back(from);
    }
}

// 按列表顺序输出基本块名称，供 DumpCFG 打印前驱和后继，例如 [%entry, %loop]。
void DumpBlocks(const std::vector<koopa_raw_basic_block_t>& blocks, std::ostream& out) {
    out << '[';
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (i != 0)
            out << ", ";
        out << (blocks[i]->name ? blocks[i]->name : "<unnamed>");
    }
    out << ']';
}

} // namespace

// 从一个 Koopa 函数构建控制流图。每个节点对应一个基本块，每条边表示块间可能的直接跳转。
ControlFlowGraph BuildCFG(koopa_raw_function_t func) {
    if (!func)
        throw std::invalid_argument("BuildCFG: null function");
    ControlFlowGraph cfg;
    cfg.function = func;

    // 先按 IR 顺序登记所有块，这样向后面才出现的目标块连边时也能找到它。
    for (size_t i = 0; i < func->bbs.len; ++i) {
        auto bb = reinterpret_cast<koopa_raw_basic_block_t>(func->bbs.buffer[i]);
        cfg.blocks.push_back(bb);
        cfg.nodes.emplace(bb, BasicBlockInfo{});
    }

    // 再读取每个块的最后一条指令。branch 的真假目标都是后继，jump 只有一个目标，
    // return 结束本次函数调用，因此该块在函数内没有后继。
    for (auto bb : cfg.blocks) {
        if (bb->insts.len == 0) {
            throw std::runtime_error("BuildCFG: empty basic block");
        }
        auto last = reinterpret_cast<koopa_raw_value_t>(bb->insts.buffer[bb->insts.len - 1]);
        switch (last->kind.tag) {
        case KOOPA_RVT_BRANCH: {
            const auto& br = last->kind.data.branch;
            AddEdge(cfg, bb, br.true_bb);
            AddEdge(cfg, bb, br.false_bb);
            break;
        }
        case KOOPA_RVT_JUMP:
            AddEdge(cfg, bb, last->kind.data.jump.target);
            break;
        case KOOPA_RVT_RETURN:
            break;
        default:
            throw std::runtime_error("BuildCFG: invalid terminator");
        }
    }
    return cfg;
}

// 将函数名和各基本块的前驱、后继写入 out，便于对照 IR 检查分支和循环的连边。
void DumpCFG(const ControlFlowGraph& cfg, std::ostream& out) {
    out << "Function: " << (cfg.function->name ? cfg.function->name : "<unnamed>") << '\n';
    for (auto bb : cfg.blocks) {
        const auto& info = cfg.nodes.at(bb);
        out << "BasicBlock: " << (bb->name ? bb->name : "<unnamed>") << '\n';
        out << "  Predecessors: ";
        DumpBlocks(info.predecessors, out);
        out << "\n  Successors: ";
        DumpBlocks(info.successors, out);
        out << '\n';
    }
}

} // namespace analysis
