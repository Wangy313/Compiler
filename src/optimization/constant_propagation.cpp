#include "constant_propagation.hpp"
#include "analysis/liveness.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <queue>
#include <unordered_map>

namespace optimization {
namespace {

using Value = koopa_raw_value_t;
using Block = koopa_raw_basic_block_t;
using Facts = std::unordered_map<Value, int32_t>;

// 用宽整数计算，再按 RV32 取低 32 位，避免宿主机有符号溢出。
int32_t Wrap(int64_t n) {
    uint32_t bits = static_cast<uint32_t>(n);
    if (bits <= std::numeric_limits<int32_t>::max())
        return static_cast<int32_t>(bits);
    return static_cast<int32_t>(int64_t(bits) - (int64_t{1} << 32));
}

std::optional<int32_t> Fold(koopa_raw_binary_op_t op, int64_t a, int64_t b) {
    switch (op) {
    case KOOPA_RBO_ADD: return Wrap(a + b);
    case KOOPA_RBO_SUB: return Wrap(a - b);
    case KOOPA_RBO_MUL: return Wrap(a * b);
    case KOOPA_RBO_DIV:
        if (b != 0)
            return Wrap(a / b);
        break;
    case KOOPA_RBO_MOD:
        if (b != 0)
            return Wrap(a % b);
        break;
    case KOOPA_RBO_EQ: return a == b;
    case KOOPA_RBO_NOT_EQ: return a != b;
    case KOOPA_RBO_LT: return a < b;
    case KOOPA_RBO_LE: return a <= b;
    case KOOPA_RBO_GT: return a > b;
    case KOOPA_RBO_GE: return a >= b;
    case KOOPA_RBO_AND: return Wrap(a & b);
    case KOOPA_RBO_OR: return Wrap(a | b);
    default: break;
    }
    return std::nullopt; // 除零及未支持的运算仍交给后端
}

// 一个块内同时计算临时值与内存的常量。出口只传播局部标量的内容。
Facts Transfer(const analysis::BasicBlockInfo& block, const analysis::ValueSet& scalars,
               Facts state, Facts* results = nullptr) {
    Facts temps;
    auto read = [&](Value value) -> std::optional<int32_t> {
        if (value->kind.tag == KOOPA_RVT_INTEGER)
            return value->kind.data.integer.value;
        auto it = temps.find(value);
        if (it != temps.end())
            return it->second;
        return std::nullopt;
    };
    for (auto inst : block.instructions) {
        const auto& k = inst->kind;
        if (k.tag == KOOPA_RVT_ALLOC) {
            state.erase(inst);
        } else if (k.tag == KOOPA_RVT_STORE && scalars.count(k.data.store.dest)) {
            auto dest = k.data.store.dest;
            if (auto n = read(k.data.store.value))
                state[dest] = *n;
            else
                state.erase(dest);
        } else if (k.tag == KOOPA_RVT_LOAD) {
            auto it = state.find(k.data.load.src);
            if (it != state.end())
                temps[inst] = it->second;
        } else if (k.tag == KOOPA_RVT_BINARY) {
            auto a = read(k.data.binary.lhs);
            auto b = read(k.data.binary.rhs);
            if (a && b) {
                if (auto n = Fold(k.data.binary.op, *a, *b))
                    temps[inst] = *n;
            }
        }
    }
    if (results)
        results->insert(temps.begin(), temps.end());
    return state;
}

// 第一个到达的前驱初始化入口，后续前驱只能移除不一致的事实。
bool Intersect(Facts& facts, const Facts& incoming) {
    auto before = facts.size();
    for (auto it = facts.begin(); it != facts.end();) {
        auto other = incoming.find(it->first);
        if (other == incoming.end() || other->second != it->second)
            it = facts.erase(it);
        else
            ++it;
    }
    return facts.size() != before;
}

} // namespace

bool PropagateConstants(analysis::ControlFlowGraph& cfg) {
    if (cfg.blocks.empty())
        return false;
    auto scalars = analysis::FindLocalScalars(cfg);
    std::unordered_map<Block, Facts> inputs;
    std::queue<Block> work;
    inputs.emplace(cfg.blocks.front(), Facts{});
    work.push(cfg.blocks.front());
    while (!work.empty()) {
        auto bb = work.front();
        work.pop();
        const auto& block = cfg.nodes.at(bb);
        auto out = Transfer(block, scalars, inputs.at(bb));
        for (auto succ : block.successors) {
            auto [it, first] = inputs.try_emplace(succ, out);
            if (first || Intersect(it->second, out))
                work.push(succ);
        }
    }

    // 必须等循环回边也参与汇合之后再改写，防止把第一次迭代的值固化。
    Facts constants;
    for (const auto& [bb, in] : inputs)
        Transfer(cfg.nodes.at(bb), scalars, in, &constants);
    for (auto bb : cfg.blocks) {
        auto& insts = cfg.nodes.at(bb).instructions;
        auto replace = [&](koopa_raw_value_data_t* inst) {
            auto it = constants.find(inst);
            if (it == constants.end())
                return false;
            // 所有使用处指向同一份副本。转成常量后只作为操作数，不再单独发射。
            inst->kind.tag = KOOPA_RVT_INTEGER;
            inst->kind.data.integer = {it->second};
            inst->name = nullptr;
            return true;
        };
        insts.erase(std::remove_if(insts.begin(), insts.end(), replace), insts.end());
    }
    return !constants.empty();
}

} // namespace optimization
