#include "cfg.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace analysis {
namespace {

using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Slice = koopa_raw_slice_t;

// 枚举和重写共用相同的字段与顺序。块参数是定义，不是这里的指令。
template <typename Inst, typename Operand, typename Arguments>
void VisitOperands(Inst& inst, Operand operand, Arguments arguments) {
    auto& data = inst.kind.data;
    switch (inst.kind.tag) {
    case KOOPA_RVT_BINARY:
        operand(data.binary.lhs, UseKind::BinaryLHS);
        operand(data.binary.rhs, UseKind::BinaryRHS);
        break;
    case KOOPA_RVT_LOAD:
        operand(data.load.src, UseKind::LoadSource);
        break;
    case KOOPA_RVT_STORE:
        operand(data.store.value, UseKind::StoreValue);
        operand(data.store.dest, UseKind::StoreDestination);
        break;
    case KOOPA_RVT_GET_PTR:
        operand(data.get_ptr.src, UseKind::GetPtrSource);
        operand(data.get_ptr.index, UseKind::GetPtrIndex);
        break;
    case KOOPA_RVT_GET_ELEM_PTR:
        operand(data.get_elem_ptr.src, UseKind::GetElemPtrSource);
        operand(data.get_elem_ptr.index, UseKind::GetElemPtrIndex);
        break;
    case KOOPA_RVT_CALL:
        arguments(data.call.args, UseKind::CallArgument);
        break;
    case KOOPA_RVT_BRANCH:
        operand(data.branch.cond, UseKind::BranchCondition);
        arguments(data.branch.true_args, UseKind::BranchTrueArgument);
        arguments(data.branch.false_args, UseKind::BranchFalseArgument);
        break;
    case KOOPA_RVT_RETURN:
        if (data.ret.value)
            operand(data.ret.value, UseKind::ReturnValue);
        break;
    case KOOPA_RVT_JUMP:
        arguments(data.jump.args, UseKind::JumpArgument);
        break;
    case KOOPA_RVT_ALLOC:
        break;
    default:
        throw std::runtime_error("CFG: unsupported instruction");
    }
}

Value LocalValue(const ControlFlowGraph& cfg, Value value) {
    auto it = cfg.values.find(value);
    return it == cfg.values.end() ? value : &it->second;
}

// 先读取完整旧数组，再替换存储并刷新整个 slice。不能写入浅拷贝带来的旧 buffer。
void StoreArgs(ControlFlowGraph& cfg, Slice& slice, std::vector<const void*> args) {
    if (args.empty()) {
        cfg.operand_slices.erase(&slice);
        slice = {nullptr, 0, KOOPA_RSIK_VALUE};
        return;
    }
    if (args.size() > std::numeric_limits<uint32_t>::max())
        throw std::length_error("CFG: too many arguments");
    auto& owned = cfg.operand_slices[&slice];
    owned = std::move(args);
    slice = {owned.data(), static_cast<uint32_t>(owned.size()), KOOPA_RSIK_VALUE};
}

template <typename Lookup>
void Rewrite(ControlFlowGraph& cfg, koopa_raw_value_data_t& inst, Lookup remap) {
    auto rewrite = [&](Value& value, UseKind) { value = remap(value); };
    auto rewrite_args = [&](Slice& slice, UseKind) {
        std::vector<const void*> copy;
        copy.reserve(slice.len);
        for (std::size_t i = 0; i < slice.len; ++i)
            copy.push_back(remap(static_cast<Value>(slice.buffer[i])));
        StoreArgs(cfg, slice, std::move(copy));
    };
    VisitOperands(inst, rewrite, rewrite_args);
}

template <typename Inst>
auto& EdgeSlice(Inst& term, EdgeKind kind) {
    if (term.kind.tag == KOOPA_RVT_JUMP && kind == EdgeKind::Jump)
        return term.kind.data.jump.args;
    if (term.kind.tag == KOOPA_RVT_BRANCH) {
        if (kind == EdgeKind::True)
            return term.kind.data.branch.true_args;
        if (kind == EdgeKind::False)
            return term.kind.data.branch.false_args;
    }
    throw std::invalid_argument("CFG: edge kind does not match terminator");
}

void CheckEdgeArgs(const ControlFlowGraph& cfg, Edge edge, const std::vector<Value>& args) {
    Block target = GetEdgeTarget(edge);
    if (!target || !cfg.nodes.count(target))
        throw std::invalid_argument("CFG: missing edge target");
    const auto& params = GetBlockParams(cfg, target);
    if (args.size() != params.size())
        throw std::invalid_argument("CFG: edge argument count mismatch");
    if (!args.empty() && edge.kind != EdgeKind::Jump) {
        const auto& branch = edge.terminator->kind.data.branch;
        if (branch.true_bb == branch.false_bb)
            throw std::invalid_argument("CFG: same-target branch cannot carry arguments");
    }
    for (std::size_t i = 0; i < args.size(); ++i) {
        auto arg = args[i];
        if (!arg || !params[i] || !SameType(arg->ty, params[i]->ty))
            throw std::invalid_argument("CFG: edge argument type mismatch");
        if (cfg.values.count(arg) ||
            (arg->kind.tag == KOOPA_RVT_BLOCK_ARG_REF && !GetBlockParamOwner(cfg, arg)))
            throw std::invalid_argument("CFG: edge argument is not a current CFG value");
    }
}

// 添加控制流边 from → to，同时把 to 记为 from 的后继，把 from 记为 to 的前驱。
void AddEdge(ControlFlowGraph& cfg, koopa_raw_basic_block_t from, koopa_raw_basic_block_t to) {
    if (!to || !cfg.nodes.count(to))
        throw std::invalid_argument("CFG: missing edge target");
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

bool SameType(koopa_raw_type_t a, koopa_raw_type_t b) {
    if (!a || !b || a->tag != b->tag)
        return false;
    if (a == b)
        return true;
    switch (a->tag) {
    case KOOPA_RTT_INT32:
    case KOOPA_RTT_UNIT:
        return true;
    case KOOPA_RTT_POINTER:
        return SameType(a->data.pointer.base, b->data.pointer.base);
    case KOOPA_RTT_ARRAY:
        return a->data.array.len == b->data.array.len &&
               SameType(a->data.array.base, b->data.array.base);
    case KOOPA_RTT_FUNCTION: {
        const auto& x = a->data.function;
        const auto& y = b->data.function;
        if (x.params.len != y.params.len || !SameType(x.ret, y.ret))
            return false;
        for (std::size_t i = 0; i < x.params.len; ++i)
            if (!SameType(static_cast<koopa_raw_type_t>(x.params.buffer[i]),
                          static_cast<koopa_raw_type_t>(y.params.buffer[i])))
                return false;
        return true;
    }
    }
    return false;
}

const std::vector<Value>& GetBlockParams(const ControlFlowGraph& cfg, Block bb) {
    return cfg.nodes.at(bb).params;
}

Block GetBlockParamOwner(const ControlFlowGraph& cfg, Value value) {
    auto it = cfg.param_owners.find(value);
    return it == cfg.param_owners.end() ? nullptr : it->second;
}

Value AppendBlockParam(ControlFlowGraph& cfg, Block bb, koopa_raw_type_t type) {
    if (!type || type->tag == KOOPA_RTT_UNIT)
        throw std::invalid_argument("CFG: invalid block parameter type");
    auto& params = cfg.nodes.at(bb).params;
    auto& param = cfg.generated.emplace_back();
    param.ty = type;
    param.kind.tag = KOOPA_RVT_BLOCK_ARG_REF;
    param.kind.data.block_arg_ref.index = params.size();
    params.push_back(&param);
    cfg.param_owners.emplace(&param, bb);
    return &param;
}

std::vector<Edge> GetOutgoingEdges(const ControlFlowGraph& cfg, Block bb) {
    const auto& insts = cfg.nodes.at(bb).instructions;
    if (insts.empty())
        throw std::invalid_argument("CFG: empty basic block");
    auto term = insts.back();
    switch (term->kind.tag) {
    case KOOPA_RVT_BRANCH:
        return {{bb, term, EdgeKind::True}, {bb, term, EdgeKind::False}};
    case KOOPA_RVT_JUMP:
        return {{bb, term, EdgeKind::Jump}};
    case KOOPA_RVT_RETURN:
        return {};
    default:
        throw std::invalid_argument("CFG: invalid terminator");
    }
}

Block GetEdgeTarget(Edge edge) {
    if (!edge.terminator)
        throw std::invalid_argument("CFG: null terminator");
    const auto& term = *edge.terminator;
    EdgeSlice(term, edge.kind); // 同时检查指令种类与分支臂。
    const auto& data = term.kind.data;
    if (edge.kind == EdgeKind::Jump)
        return data.jump.target;
    return edge.kind == EdgeKind::True ? data.branch.true_bb : data.branch.false_bb;
}

std::vector<Value> GetEdgeArgs(Edge edge) {
    if (!edge.terminator)
        throw std::invalid_argument("CFG: null terminator");
    const auto& args = EdgeSlice(*edge.terminator, edge.kind);
    std::vector<Value> result;
    result.reserve(args.len);
    for (std::size_t i = 0; i < args.len; ++i)
        result.push_back(static_cast<Value>(args.buffer[i]));
    return result;
}

void SetEdgeArgs(ControlFlowGraph& cfg, Edge edge, const std::vector<Value>& args) {
    const auto& insts = cfg.nodes.at(edge.source).instructions;
    if (insts.empty() || insts.back() != edge.terminator)
        throw std::invalid_argument("CFG: stale or foreign edge");
    CheckEdgeArgs(cfg, edge, args);
    std::vector<const void*> copy(args.begin(), args.end());
    StoreArgs(cfg, EdgeSlice(*insts.back(), edge.kind), std::move(copy));
}

std::vector<Block> SplitEdges(ControlFlowGraph& cfg, const std::vector<Edge>& edges) {
    if (edges.empty())
        return {};
    // 先按终结指令和分支臂核对所有句柄，防止同一臂被拆两次。
    std::unordered_map<Block, unsigned> selected;
    for (auto edge : edges) {
        const auto& insts = cfg.nodes.at(edge.source).instructions;
        if (insts.empty() || insts.back() != edge.terminator)
            throw std::invalid_argument("SplitEdges: stale edge");
        CheckEdgeArgs(cfg, edge, GetEdgeArgs(edge));
        unsigned bit = 1u << static_cast<unsigned>(edge.kind);
        if (selected[edge.source] & bit)
            throw std::invalid_argument("SplitEdges: duplicate edge");
        selected[edge.source] |= bit;
    }

    std::unordered_set<std::string> names;
    auto remember = [&](const char* name) {
        if (name)
            names.insert(name);
    };
    for (Value p : cfg.params)
        remember(p->name);
    for (Block bb : cfg.blocks) {
        remember(bb->name);
        for (Value p : GetBlockParams(cfg, bb))
            remember(p->name);
        for (Value v : cfg.nodes.at(bb).instructions)
            remember(v->name);
    }

    std::vector<Block> created;
    std::unordered_map<Block, std::vector<Block>> after;
    std::size_t id = 0;
    for (auto edge : edges) {
        // 重新按 source 和 kind 取当前臂，另一臂可能刚被改写。
        auto term = cfg.nodes.at(edge.source).instructions.back();
        auto target = GetEdgeTarget({edge.source, term, edge.kind});
        auto& args = EdgeSlice(*term, edge.kind);
        auto& block = cfg.generated_blocks.emplace_back();
        do {
            block.name = "%ssa_edge_" + std::to_string(id++);
        } while (!names.insert(block.name).second);
        block.data.name = block.name.c_str();
        Block middle = &block.data;
        koopa_raw_value_data_t jump{};
        jump.ty = term->ty;
        jump.kind.tag = KOOPA_RVT_JUMP;
        jump.kind.data.jump = {target, args};
        // Clone 深拷贝实参，之后才可释放原臂的 slice。
        cfg.nodes[middle].instructions.push_back(cfg.Clone(&jump, {}));
        StoreArgs(cfg, args, {});
        auto& data = term->kind.data;
        if (edge.kind == EdgeKind::Jump)
            data.jump.target = middle;
        else if (edge.kind == EdgeKind::True)
            data.branch.true_bb = middle;
        else
            data.branch.false_bb = middle;
        after[edge.source].push_back(middle);
        created.push_back(middle);
    }
    // 新块紧随源块，避免把每条边使用的值都延长到函数尾部。
    std::vector<Block> order;
    order.reserve(cfg.blocks.size() + created.size());
    for (Block bb : cfg.blocks) {
        order.push_back(bb);
        auto it = after.find(bb);
        if (it != after.end())
            order.insert(order.end(), it->second.begin(), it->second.end());
    }
    cfg.blocks.swap(order);
    RebuildEdges(cfg);
    return created;
}

void ClearBlockArguments(ControlFlowGraph& cfg) {
    for (Block bb : cfg.blocks) {
        auto& params = cfg.nodes.at(bb).params;
        for (Value p : params)
            cfg.param_owners.erase(p);
        params.clear();
    }
    for (Block bb : cfg.blocks) {
        auto term = cfg.nodes.at(bb).instructions.back();
        for (auto edge : GetOutgoingEdges(cfg, bb))
            StoreArgs(cfg, EdgeSlice(*term, edge.kind), {});
    }
}

void ValidateBlockArguments(const ControlFlowGraph& cfg) {
    std::size_t count = 0;
    for (Block bb : cfg.blocks) {
        const auto& params = GetBlockParams(cfg, bb);
        for (std::size_t i = 0; i < params.size(); ++i) {
            Value param = params[i];
            if (!param || !param->ty || param->ty->tag == KOOPA_RTT_UNIT ||
                param->kind.tag != KOOPA_RVT_BLOCK_ARG_REF ||
                param->kind.data.block_arg_ref.index != i || GetBlockParamOwner(cfg, param) != bb)
                throw std::invalid_argument("CFG: invalid block parameter or index");
        }
        count += params.size();
        for (Edge edge : GetOutgoingEdges(cfg, bb))
            CheckEdgeArgs(cfg, edge, GetEdgeArgs(edge));
    }
    if (count != cfg.param_owners.size())
        throw std::invalid_argument("CFG: inconsistent block parameter owners");
}

void RequireNoBlockArguments(const ControlFlowGraph& cfg) {
    for (Block bb : cfg.blocks) {
        const auto& node = cfg.nodes.at(bb);
        if (!node.params.empty())
            throw std::runtime_error("CFG: block parameters must be lowered first");
        if (node.instructions.empty())
            throw std::invalid_argument("CFG: empty basic block");
        const auto& k = node.instructions.back()->kind;
        if ((k.tag == KOOPA_RVT_BRANCH &&
             (k.data.branch.true_args.len || k.data.branch.false_args.len)) ||
            (k.tag == KOOPA_RVT_JUMP && k.data.jump.args.len))
            throw std::runtime_error("CFG: edge arguments must be lowered first");
    }
}

template <typename Add>
static void ReadOperands(Value inst, Add add) {
    auto operand = [&](Value value, UseKind kind) { add(value, kind, 0); };
    auto arguments = [&](const Slice& args, UseKind kind) {
        for (std::size_t i = 0; i < args.len; ++i)
            add(static_cast<Value>(args.buffer[i]), kind, i);
    };
    VisitOperands(*inst, operand, arguments);
}

std::vector<OperandSite> GetOperandSites(Value inst) {
    std::vector<OperandSite> sites;
    ReadOperands(inst, [&](Value value, UseKind kind, std::size_t i) {
        sites.push_back({value, kind, i});
    });
    return sites;
}

std::vector<Value> GetAllOperands(Value inst) {
    std::vector<Value> operands;
    ReadOperands(inst, [&](Value value, UseKind, std::size_t) { operands.push_back(value); });
    return operands;
}

void RemapOperands(ControlFlowGraph& cfg, koopa_raw_value_data_t& inst, const ValueMap& replacements) {
    Rewrite(cfg, inst, [&](koopa_raw_value_t value) {
        auto it = replacements.find(value);
        return LocalValue(cfg, it == replacements.end() ? value : it->second);
    });
}

koopa_raw_value_data_t* ControlFlowGraph::Clone(koopa_raw_value_t source,
                                               const ValueMap& replacements) {
    auto& copy = generated.emplace_back(*source);
    copy.used_by = {};
    copy.name = nullptr;
    RemapOperands(*this, copy, replacements);
    return &copy;
}

// 从一个 Koopa 函数构建控制流图。每个节点对应一个基本块，每条边表示块间可能的直接跳转。
ControlFlowGraph BuildCFG(koopa_raw_function_t func) {
    if (!func)
        throw std::invalid_argument("BuildCFG: null function");
    ControlFlowGraph cfg;
    cfg.function = func;
    for (size_t i = 0; i < func->params.len; ++i)
        cfg.params.push_back(reinterpret_cast<koopa_raw_value_t>(func->params.buffer[i]));

    // 第一阶段：登记所有块和局部定义，块参数不进入可执行指令表。
    auto copy_value = [&](Value original) {
        auto [it, inserted] = cfg.values.emplace(original, *original);
        if (!inserted)
            throw std::invalid_argument("BuildCFG: duplicate local definition");
        it->second.used_by = {};
        return &it->second;
    };
    for (std::size_t i = 0; i < func->bbs.len; ++i) {
        auto bb = static_cast<Block>(func->bbs.buffer[i]);
        cfg.blocks.push_back(bb);
        auto& node = cfg.nodes[bb];
        node.params.reserve(bb->params.len);
        for (std::size_t j = 0; j < bb->params.len; ++j) {
            auto param = copy_value(static_cast<Value>(bb->params.buffer[j]));
            node.params.push_back(param);
            cfg.param_owners.emplace(param, bb);
        }
        node.instructions.reserve(bb->insts.len);
        for (std::size_t j = 0; j < bb->insts.len; ++j)
            node.instructions.push_back(copy_value(static_cast<Value>(bb->insts.buffer[j])));
    }

    // 第二阶段：局部定义齐全后，统一处理跨块使用、前向引用和循环回边。
    for (Block bb : cfg.blocks)
        for (auto inst : cfg.nodes.at(bb).instructions)
            Rewrite(cfg, *inst, [&](Value value) { return LocalValue(cfg, value); });

    RebuildEdges(cfg);
    ValidateBlockArguments(cfg);
    return cfg;
}

void RebuildEdges(ControlFlowGraph& cfg) {
    for (auto& entry : cfg.nodes) {
        entry.second.predecessors.clear();
        entry.second.successors.clear();
    }
    // 只重建拓扑。构造期间允许入边实参尚未补齐。
    for (Block bb : cfg.blocks)
        for (Edge edge : GetOutgoingEdges(cfg, bb))
            AddEdge(cfg, bb, GetEdgeTarget(edge));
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
