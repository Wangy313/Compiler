#include "loops.hpp"
#include "analysis/liveness.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace optimization {
namespace {

using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Inst = koopa_raw_value_data_t*;
using analysis::ControlFlowGraph;
using analysis::ValueSet;

// 只变换 pre -> header -> body -> header 的单入口循环，假分支为唯一出口。
struct Loop {
    Block pre, header, body, exit;
};

std::vector<Loop> FindLoops(const ControlFlowGraph& cfg) {
    std::vector<Loop> loops;
    for (auto header : cfg.blocks) {
        const auto& h = cfg.nodes.at(header);
        const auto& term = h.instructions.back()->kind;
        if (header == cfg.blocks.front() || term.tag != KOOPA_RVT_BRANCH ||
            h.predecessors.size() != 2 || h.successors.size() != 2)
            continue;
        auto body = term.data.branch.true_bb;
        auto exit = term.data.branch.false_bb;
        if (body == header || body == cfg.blocks.front() || exit == header)
            continue;
        const auto& b = cfg.nodes.at(body);
        if (b.predecessors.size() != 1 || b.instructions.back()->kind.tag != KOOPA_RVT_JUMP ||
            b.successors.front() != header)
            continue;
        auto pre = h.predecessors[0] == body ? h.predecessors[1] : h.predecessors[0];
        if (pre == header || cfg.nodes.at(pre).instructions.back()->kind.tag != KOOPA_RVT_JUMP)
            continue;
        loops.push_back({pre, header, body, exit});
    }
    return loops;
}

std::optional<int32_t> Literal(Value value) {
    if (value->kind.tag == KOOPA_RVT_INTEGER)
        return value->kind.data.integer.value;
    return std::nullopt;
}

bool Loads(Value value, Value slot) {
    return value->kind.tag == KOOPA_RVT_LOAD && value->kind.data.load.src == slot;
}

struct Counter {
    Value slot;
    int32_t initial;
    int64_t step;
    Value update;
};

// 识别常量初值、每轮只更新一次的 i = i +/- c，且 i 的地址不能逃逸。
std::optional<Counter> FindCounter(const ControlFlowGraph& cfg, const Loop& loop,
                                   const ValueSet& scalars) {
    const auto& h = cfg.nodes.at(loop.header).instructions;
    auto cond = h.back()->kind.data.branch.cond;
    if (cond->kind.tag != KOOPA_RVT_BINARY)
        return {};
    auto lhs = cond->kind.data.binary.lhs;
    if (lhs->kind.tag != KOOPA_RVT_LOAD || std::find(h.begin(), h.end(), lhs) == h.end())
        return {};
    auto slot = lhs->kind.data.load.src;
    if (!scalars.count(slot))
        return {};
    std::optional<int32_t> initial;
    for (auto inst : cfg.nodes.at(loop.pre).instructions) {
        if (inst->kind.tag == KOOPA_RVT_STORE && inst->kind.data.store.dest == slot)
            initial = Literal(inst->kind.data.store.value);
    }
    if (!initial)
        return {};
    for (auto inst : h)
        if (inst->kind.tag == KOOPA_RVT_STORE && inst->kind.data.store.dest == slot)
            return {};

    Value update = nullptr;
    int64_t step = 0;
    const auto& body = cfg.nodes.at(loop.body).instructions;
    for (auto inst : body) {
        if (inst->kind.tag != KOOPA_RVT_STORE || inst->kind.data.store.dest != slot)
            continue;
        auto expr = inst->kind.data.store.value;
        if (update || expr->kind.tag != KOOPA_RVT_BINARY)
            return {};
        auto bin = expr->kind.data.binary;
        if (bin.op == KOOPA_RBO_ADD && Loads(bin.rhs, slot))
            std::swap(bin.lhs, bin.rhs);
        auto n = Literal(bin.rhs);
        if (!n || !*n || (bin.op != KOOPA_RBO_ADD && bin.op != KOOPA_RBO_SUB) ||
            !Loads(bin.lhs, slot) || std::find(body.begin(), body.end(), bin.lhs) == body.end())
            return {};
        step = bin.op == KOOPA_RBO_ADD ? int64_t(*n) : -int64_t(*n);
        update = inst;
    }
    if (!update)
        return {};
    return Counter{slot, *initial, step, update};
}

// 只移除没有副作用的条件检测。最多模拟 8 轮，越界或无法证明退出就保留循环。
std::optional<size_t> TripCount(const ControlFlowGraph& cfg, const Loop& loop, const Counter& iv) {
    const auto& h = cfg.nodes.at(loop.header).instructions;
    if (h.size() != 3 || h[2]->kind.data.branch.cond != h[1] ||
        h[1]->kind.data.binary.lhs != h[0])
        return {};
    auto bin = h[1]->kind.data.binary;
    auto bound = Literal(bin.rhs);
    if (!bound)
        return {};
    int64_t i = iv.initial;
    for (size_t count = 0; count <= 8; ++count, i += iv.step) {
        if (i < INT32_MIN || i > INT32_MAX)
            return {};
        bool taken;
        switch (bin.op) {
        case KOOPA_RBO_LT: taken = i < *bound; break;
        case KOOPA_RBO_LE: taken = i <= *bound; break;
        case KOOPA_RBO_GT: taken = i > *bound; break;
        case KOOPA_RBO_GE: taken = i >= *bound; break;
        case KOOPA_RBO_NOT_EQ: taken = i != *bound; break;
        default: return {};
        }
        if (!taken)
            return count;
    }
    return {};
}

// 展开后不再保留原循环的 SSA 定义，检查它们是否有跨块使用。
bool CanCloneBody(const ControlFlowGraph& cfg, const Loop& loop) {
    const auto& header = cfg.nodes.at(loop.header).instructions;
    const auto& body = cfg.nodes.at(loop.body).instructions;
    ValueSet headerDefs(header.begin(), header.end());
    ValueSet bodyDefs(body.begin(), body.end());
    // 同一轮中前面的循环可能已经移除，直接遍历仍存在的节点。
    for (const auto& [bb, block] : cfg.nodes) {
        if (bb == loop.header)
            continue;
        for (auto inst : block.instructions) {
            if (bb == loop.body && inst->kind.tag == KOOPA_RVT_ALLOC &&
                inst->ty->data.pointer.base->tag != KOOPA_RTT_INT32)
                return false;
            for (auto operand : analysis::GetOperands(inst)) {
                if (headerDefs.count(operand) || (bb != loop.body && bodyDefs.count(operand)))
                    return false;
            }
        }
    }
    return true;
}

Value Integer(ControlFlowGraph& cfg, koopa_raw_type_t type, int32_t n) {
    auto& v = cfg.generated.emplace_back();
    v.ty = type;
    v.kind.tag = KOOPA_RVT_INTEGER;
    v.kind.data.integer = {n};
    return &v;
}

} // namespace

bool UnrollSmallLoops(ControlFlowGraph& cfg) {
    auto loops = FindLoops(cfg);
    if (loops.empty())
        return false;
    auto scalars = analysis::FindLocalScalars(cfg);
    size_t budget = 256;
    bool changed = false;
    for (const auto& loop : loops) {
        auto iv = FindCounter(cfg, loop, scalars);
        if (!iv)
            continue;
        auto count = TripCount(cfg, loop, *iv);
        const auto& body = cfg.nodes.at(loop.body).instructions;
        if (!count || *count * (body.size() - 1) > budget || !CanCloneBody(cfg, loop))
            continue;
        auto& pre = cfg.nodes.at(loop.pre).instructions;
        auto jump = pre.back();
        pre.pop_back();
        for (size_t i = 0; i < *count; ++i) {
            analysis::ValueMap copies;
            for (auto inst : body) {
                if (inst == body.back())
                    break;
                auto copy = cfg.Clone(inst, copies);
                copies[inst] = copy;
                pre.push_back(copy);
                --budget;
            }
        }
        jump->kind.data.jump.target = loop.exit;
        pre.push_back(jump);
        cfg.nodes.erase(loop.header);
        cfg.nodes.erase(loop.body);
        changed = true;
    }
    if (changed) {
        auto removed = [&](Block bb) { return !cfg.nodes.count(bb); };
        cfg.blocks.erase(std::remove_if(cfg.blocks.begin(), cfg.blocks.end(), removed), cfg.blocks.end());
        analysis::RebuildEdges(cfg);
    }
    return changed;
}

// 对 i*k 建立递推量，初值为 initial*k，每轮只加 step*k。
bool ReduceInductionVariables(ControlFlowGraph& cfg) {
    auto loops = FindLoops(cfg);
    if (loops.empty())
        return false;
    auto scalars = analysis::FindLocalScalars(cfg);
    bool changed = false;
    for (const auto& loop : loops) {
        auto iv = FindCounter(cfg, loop, scalars);
        if (!iv)
            continue;
        auto& pre = cfg.nodes.at(loop.pre).instructions;
        auto& body = cfg.nodes.at(loop.body).instructions;
        ValueSet loads;
        for (auto inst : body) {
            if (inst == iv->update)
                break;
            if (Loads(inst, iv->slot))
                loads.insert(inst);
            if (inst->kind.tag != KOOPA_RVT_BINARY || inst->kind.data.binary.op != KOOPA_RBO_MUL)
                continue;
            auto bin = inst->kind.data.binary;
            if (loads.count(bin.rhs))
                std::swap(bin.lhs, bin.rhs);
            auto k = Literal(bin.rhs);
            if (!loads.count(bin.lhs) || !k || !*k || (*k > 0 && (*k & (*k - 1)) == 0))
                continue;
            int64_t init = int64_t(iv->initial) * *k;
            int64_t delta = iv->step * *k;
            if (init < INT32_MIN || init > INT32_MAX || delta < -2048 || delta > 2047)
                continue;

            auto slot = cfg.Clone(iv->slot, {});
            auto first = cfg.Clone(iv->update, {});
            first->kind.data.store = {Integer(cfg, inst->ty, int32_t(init)), slot};
            pre.insert(pre.end() - 1, {slot, first});
            auto next = cfg.Clone(inst, {});
            next->kind.data.binary = {KOOPA_RBO_ADD, inst, Integer(cfg, inst->ty, int32_t(delta))};
            auto save = cfg.Clone(iv->update, {});
            save->kind.data.store = {next, slot};
            inst->kind.tag = KOOPA_RVT_LOAD;
            inst->kind.data.load = {slot};
            body.insert(body.end() - 1, {next, save});
            changed = true;
            break; // 每个循环最多增加一个递推量，限制额外寄存器压力
        }
    }
    return changed;
}

bool HoistLoopInvariants(ControlFlowGraph& cfg) {
    auto loops = FindLoops(cfg);
    if (loops.empty())
        return false;
    auto scalars = analysis::FindLocalScalars(cfg);
    bool changed = false;
    for (const auto& loop : loops) {
        ValueSet inside, written;
        for (auto bb : {loop.header, loop.body}) {
            for (auto inst : cfg.nodes.at(bb).instructions) {
                inside.insert(inst);
                if (inst->kind.tag == KOOPA_RVT_STORE)
                    written.insert(inst->kind.data.store.dest);
            }
        }
        auto& pre = cfg.nodes.at(loop.pre).instructions;
        for (auto bb : {loop.header, loop.body}) {
            auto& insts = cfg.nodes.at(bb).instructions;
            auto invariant = [&](Inst inst) {
                const auto& k = inst->kind;
                if (k.tag == KOOPA_RVT_LOAD) {
                    auto src = k.data.load.src;
                    if (!scalars.count(src) || written.count(src) || inside.count(src))
                        return false;
                } else if (k.tag == KOOPA_RVT_BINARY) {
                    const auto& bin = k.data.binary;
                    if (inside.count(bin.lhs) || inside.count(bin.rhs) ||
                        bin.op == KOOPA_RBO_DIV || bin.op == KOOPA_RBO_MOD)
                        return false;
                } else {
                    return false;
                }
                return true;
            };
            // 按原来的定义顺序外提，让后面的表达式复用已移出的值。
            auto keep = insts.begin();
            for (auto inst : insts) {
                if (invariant(inst)) {
                    inside.erase(inst);
                    pre.insert(pre.end() - 1, inst);
                    changed = true;
                } else {
                    *keep++ = inst;
                }
            }
            insts.erase(keep, insts.end());
        }
    }
    return changed;
}

} // namespace optimization
