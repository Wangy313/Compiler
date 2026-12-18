#include "verify.hpp"
#include "dominance.hpp"

#include <stdexcept>
#include <string>

namespace analysis {
namespace {

using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Type = koopa_raw_type_t;

void Check(bool ok, const char* reason) {
    if (!ok)
        throw std::runtime_error(reason);
}

std::string Name(Block bb) {
    return bb && bb->name ? bb->name : "<unnamed>";
}

bool IsTerminator(Value inst) {
    auto tag = inst->kind.tag;
    return tag == KOOPA_RVT_RETURN || tag == KOOPA_RVT_JUMP || tag == KOOPA_RVT_BRANCH;
}

// 不信任可修改 slice 的长度。读取元素前先与 V5.2 的实际持有数组核对。
void CheckSlice(const ControlFlowGraph& cfg, const koopa_raw_slice_t& slice) {
    auto it = cfg.operand_slices.find(&slice);
    Check(slice.kind == KOOPA_RSIK_VALUE, "invalid argument slice kind");
    if (it == cfg.operand_slices.end()) {
        Check(!slice.len && !slice.buffer, "unowned argument slice");
        return;
    }
    Check(slice.buffer == it->second.data() && slice.len == it->second.size(),
          "argument count or slice buffer inconsistent with storage");
}

void CheckBlock(const ControlFlowGraph& cfg, Block bb) {
    const auto& insts = cfg.nodes.at(bb).instructions;
    Check(!insts.empty(), "empty basic block");
    for (std::size_t i = 0; i < insts.size(); ++i) {
        auto inst = insts[i];
        Check(inst, "null instruction");
        if (i + 1 == insts.size())
            Check(IsTerminator(inst), "missing terminator");
        else
            Check(!IsTerminator(inst), "non-final terminator");
        const auto& k = inst->kind;
        if (k.tag == KOOPA_RVT_CALL)
            CheckSlice(cfg, k.data.call.args);
        if (k.tag == KOOPA_RVT_BRANCH) {
            CheckSlice(cfg, k.data.branch.true_args);
            CheckSlice(cfg, k.data.branch.false_args);
        }
        if (k.tag == KOOPA_RVT_JUMP)
            CheckSlice(cfg, k.data.jump.args);
    }
}

void CheckNeighbors(const std::vector<Block>& actual, const BlockSet& expected, const char* reason) {
    BlockSet unique(actual.begin(), actual.end());
    Check(unique.size() == actual.size(), "duplicate adjacency");
    Check(unique == expected, reason);
}

bool IsObject(Type type) {
    while (type && type->tag == KOOPA_RTT_ARRAY) {
        if (!type->data.array.len)
            return false;
        type = type->data.array.base;
    }
    return type && type->tag == KOOPA_RTT_INT32;
}

bool IsScalar(Type type) {
    return type && (type->tag == KOOPA_RTT_INT32 ||
                    (type->tag == KOOPA_RTT_POINTER && IsObject(type->data.pointer.base)));
}

Type Element(Type type) {
    Check(type && type->tag == KOOPA_RTT_POINTER, "expected pointer");
    return type->data.pointer.base;
}

void CheckInstruction(Value inst, Type ret) {
    const auto& k = inst->kind;
    const auto& d = k.data;
    auto i32 = [](Value v) { return v->ty->tag == KOOPA_RTT_INT32; };
    bool unit = inst->ty->tag == KOOPA_RTT_UNIT;
    switch (k.tag) {
    case KOOPA_RVT_ALLOC:
        Check(IsObject(Element(inst->ty)), "invalid alloc object type");
        break;
    case KOOPA_RVT_LOAD:
        Check(i32(inst) && SameType(Element(d.load.src->ty), inst->ty), "invalid load type");
        break;
    case KOOPA_RVT_STORE:
        Check(unit && i32(d.store.value) && SameType(d.store.value->ty, Element(d.store.dest->ty)),
              "invalid store type");
        break;
    case KOOPA_RVT_BINARY:
        Check(i32(inst) && i32(d.binary.lhs) && i32(d.binary.rhs), "invalid binary type");
        Check(d.binary.op >= KOOPA_RBO_NOT_EQ && d.binary.op <= KOOPA_RBO_SAR, "invalid binary op");
        break;
    case KOOPA_RVT_GET_PTR:
        Check(i32(d.get_ptr.index) && IsObject(Element(d.get_ptr.src->ty)) &&
                  SameType(d.get_ptr.src->ty, inst->ty), "invalid getptr type");
        break;
    case KOOPA_RVT_GET_ELEM_PTR: {
        auto array = Element(d.get_elem_ptr.src->ty);
        Check(array && array->tag == KOOPA_RTT_ARRAY && i32(d.get_elem_ptr.index) &&
                  SameType(array->data.array.base, Element(inst->ty)), "invalid getelemptr type");
        break;
    }
    case KOOPA_RVT_CALL: {
        auto fn = d.call.callee;
        Check(fn && fn->ty && fn->ty->tag == KOOPA_RTT_FUNCTION, "invalid callee");
        const auto& sig = fn->ty->data.function;
        Check(sig.params.len == d.call.args.len, "call argument count mismatch");
        for (std::size_t i = 0; i < sig.params.len; ++i) {
            auto arg = static_cast<Value>(d.call.args.buffer[i]);
            Check(SameType(arg->ty, static_cast<Type>(sig.params.buffer[i])), "call argument type mismatch");
        }
        Check((unit || i32(inst)) && SameType(inst->ty, sig.ret), "call result type mismatch");
        break;
    }
    case KOOPA_RVT_BRANCH:
        Check(unit && i32(d.branch.cond), "invalid branch type");
        break;
    case KOOPA_RVT_JUMP:
        Check(unit, "invalid jump type");
        break;
    case KOOPA_RVT_RETURN:
        Check(unit && (d.ret.value ? SameType(d.ret.value->ty, ret) : ret->tag == KOOPA_RTT_UNIT),
              "return type mismatch");
        break;
    default:
        throw std::runtime_error("unsupported instruction kind");
    }
}

struct Definition {
    Block block;          // 函数参数没有所属块
    std::size_t position; // 块参数为 0，指令从 1 开始
};
using Definitions = std::unordered_map<Value, Definition>;

Definitions IndexDefinitions(const ControlFlowGraph& cfg) {
    Definitions defs;
    auto fn = cfg.function;
    Check(fn && fn->ty && fn->ty->tag == KOOPA_RTT_FUNCTION, "invalid function signature");
    const auto& sig = fn->ty->data.function;
    Check(sig.ret && (sig.ret->tag == KOOPA_RTT_INT32 || sig.ret->tag == KOOPA_RTT_UNIT),
          "unsupported function result");
    Check(fn->params.len == sig.params.len, "function parameter count mismatch");
    for (std::size_t i = 0; i < fn->params.len; ++i) {
        auto p = static_cast<Value>(fn->params.buffer[i]);
        Check(p && p->kind.tag == KOOPA_RVT_FUNC_ARG_REF && p->kind.data.func_arg_ref.index == i &&
                  IsScalar(p->ty) && SameType(p->ty, static_cast<Type>(sig.params.buffer[i])),
              "invalid function parameter type or ABI index");
    }
    // DCE 只缩减接收表，不重新编号。
    for (auto p : cfg.params) {
        Check(p && p->kind.tag == KOOPA_RVT_FUNC_ARG_REF, "invalid function parameter");
        auto index = p->kind.data.func_arg_ref.index;
        Check(index < fn->params.len && fn->params.buffer[index] == p, "foreign function parameter");
        Check(defs.emplace(p, Definition{nullptr, 0}).second, "duplicate function parameter");
    }

    // 存储归属和活定义是两件事。被擦掉的指令仍在 values 或 generated 中。
    std::unordered_set<Value> owned;
    for (const auto& item : cfg.values)
        owned.insert(&item.second);
    for (const auto& value : cfg.generated)
        owned.insert(&value);
    for (Block bb : cfg.blocks) {
        for (Value param : GetBlockParams(cfg, bb)) {
            Check(owned.count(param) && IsScalar(param->ty), "invalid block parameter definition");
            Check(defs.emplace(param, Definition{bb, 0}).second, "duplicate block parameter");
        }
        std::size_t pos = 0;
        for (Value inst : cfg.nodes.at(bb).instructions) {
            Check(owned.count(inst) && inst->ty, "foreign or untyped instruction definition");
            Check(defs.emplace(inst, Definition{bb, ++pos}).second, "duplicate instruction definition");
        }
    }
    return defs;
}

void CheckUse(const ControlFlowGraph& cfg, const Definitions& defs, const DominanceInfo& dom,
              Value value, Block bb, std::size_t position) {
    Check(value && value->ty, "null or untyped operand");
    // ConstProp 可以将已移出指令表的对象原地改为整数。
    switch (value->kind.tag) {
    case KOOPA_RVT_INTEGER:
        Check(value->ty->tag == KOOPA_RTT_INT32, "invalid integer constant");
        return;
    case KOOPA_RVT_GLOBAL_ALLOC:
        Check(value->name && value->name[0] == '@' && IsObject(Element(value->ty)),
              "invalid global object");
        return;
    case KOOPA_RVT_UNDEF:
        throw std::runtime_error("unsupported undef operand");
    default:
        break;
    }
    Check(!cfg.values.count(value), "unmapped raw local definition");
    auto it = defs.find(value);
    Check(it != defs.end(), "missing definition (deleted, foreign or inactive value)");
    Check(IsScalar(value->ty), "unsupported or unit operand");
    const auto& def = it->second;
    if (!def.block)
        return;
    if (def.block == bb)
        Check(def.position < position, "use before definition");
    else if (dom.reachable.count(bb))
        Check(dom.Dominates(def.block, bb), "definition does not dominate use");
}

} // namespace

void VerifyCFG(const ControlFlowGraph& cfg) {
    Check(!cfg.blocks.empty(), "CFG has no entry");
    BlockSet blocks;
    for (Block bb : cfg.blocks) {
        Check(bb && blocks.insert(bb).second, "null or duplicate block");
        Check(cfg.nodes.count(bb), "block missing from nodes");
    }
    Check(blocks.size() == cfg.nodes.size(), "extra CFG nodes");
    Block entry = cfg.blocks.front();
    if (cfg.function && cfg.function->bbs.len)
        Check(cfg.function->bbs.buffer[0] == entry, "wrong function entry");
    Check(GetBlockParams(cfg, entry).empty(), "entry cannot have block parameters");

    // 从终结指令独立推导期望邻接关系，绝不调用 RebuildEdges 修复输入。
    std::unordered_map<Block, BlockSet> predecessors;
    for (Block bb : cfg.blocks) {
        CheckBlock(cfg, bb);
        BlockSet targets;
        for (auto edge : GetOutgoingEdges(cfg, bb)) {
            Block target = GetEdgeTarget(edge);
            Check(blocks.count(target), "missing edge target");
            Check(target != entry, "edge to function entry");
            targets.insert(target);
            predecessors[target].insert(bb);
        }
        CheckNeighbors(cfg.nodes.at(bb).successors, targets, "successors disagree with terminator");
    }
    for (Block bb : cfg.blocks)
        CheckNeighbors(cfg.nodes.at(bb).predecessors, predecessors[bb], "predecessors disagree with edges");
    ValidateBlockArguments(cfg);
}

VerificationResult VerifySSA(const ControlFlowGraph& cfg) {
    VerifyCFG(cfg);
    const auto defs = IndexDefinitions(cfg);
    const auto dom = AnalyzeDominance(cfg);
    VerificationResult result;
    for (Block bb : cfg.blocks) {
        if (!dom.reachable.count(bb))
            result.unreachable.push_back(bb);
        std::size_t position = 0;
        for (Value inst : cfg.nodes.at(bb).instructions) {
            ++position;
            try {
                // 边实参也在这里检查：使用点是源块的终结指令。
                for (Value operand : GetAllOperands(inst))
                    CheckUse(cfg, defs, dom, operand, bb, position);
                CheckInstruction(inst, cfg.function->ty->data.function.ret);
            } catch (const std::exception& e) {
                throw std::runtime_error(Name(bb) + " instruction " + std::to_string(position) +
                                         ": " + e.what());
            }
        }
    }
    return result;
}

void CheckBackendInstructions(const ControlFlowGraph& cfg) {
    // 当前后端只接受有标签的块，且不能把 alloc/global_alloc 当作普通实参装载。
    for (Block bb : cfg.blocks) {
        Check(bb->name && bb->name[0] == '%', "backend requires named blocks");
        for (auto inst : cfg.nodes.at(bb).instructions) {
            const auto& k = inst->kind;
            if (k.tag == KOOPA_RVT_BINARY)
                Check(k.data.binary.op <= KOOPA_RBO_OR, "unsupported backend binary operator");
            if (k.tag == KOOPA_RVT_CALL)
                for (auto arg : GetAllOperands(inst))
                    Check(arg->kind.tag != KOOPA_RVT_ALLOC && arg->kind.tag != KOOPA_RVT_GLOBAL_ALLOC,
                          "backend cannot pass a bare allocation");
        }
    }
}

VerificationResult VerifyLoweredCFG(const ControlFlowGraph& cfg) {
    auto result = VerifySSA(cfg);
    RequireNoBlockArguments(cfg);
    CheckBackendInstructions(cfg);
    return result;
}

} // namespace analysis
