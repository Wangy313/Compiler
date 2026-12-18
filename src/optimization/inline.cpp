#include "inline.hpp"

#include <stdexcept>
#include <unordered_set>

namespace optimization {
namespace {

using Value = koopa_raw_value_t;

// 只接受单基本块的纯整数叶函数。局部变量须先写后读，禁止外部内存访问。
bool CanInline(koopa_raw_function_t func) {
    if (func->bbs.len != 1 || func->ty->data.function.ret->tag != KOOPA_RTT_INT32)
        return false;
    auto block = static_cast<koopa_raw_basic_block_t>(func->bbs.buffer[0]);
    if (block->params.len || block->insts.len > 32)
        return false;
    std::unordered_set<Value> initialized;
    for (size_t i = 0; i < block->insts.len; ++i) {
        auto inst = static_cast<Value>(block->insts.buffer[i]);
        const auto& k = inst->kind;
        switch (k.tag) {
        case KOOPA_RVT_ALLOC:
            if (inst->ty->data.pointer.base->tag != KOOPA_RTT_INT32)
                return false;
            break;
        case KOOPA_RVT_STORE:
            if (k.data.store.dest->kind.tag != KOOPA_RVT_ALLOC)
                return false;
            initialized.insert(k.data.store.dest);
            break;
        case KOOPA_RVT_LOAD:
            if (!initialized.count(k.data.load.src))
                return false;
            break;
        case KOOPA_RVT_BINARY:
        case KOOPA_RVT_RETURN:
            break;
        default:
            return false;
        }
    }
    return true;
}

// 实参已经在调用点求值。用最新一次 store 的值代替局部 load，避免引入额外栈槽。
Value Expand(analysis::ControlFlowGraph& cfg, const koopa_raw_call_t& call,
             std::vector<koopa_raw_value_data_t*>& output) {
    analysis::ValueMap map;
    auto resolve = [&](Value value) {
        auto it = map.find(value);
        return it == map.end() ? value : it->second;
    };
    for (size_t i = 0; i < call.args.len; ++i)
        map[static_cast<Value>(call.callee->params.buffer[i])] = static_cast<Value>(call.args.buffer[i]);

    auto block = static_cast<koopa_raw_basic_block_t>(call.callee->bbs.buffer[0]);
    for (size_t i = 0; i < block->insts.len; ++i) {
        auto inst = static_cast<Value>(block->insts.buffer[i]);
        const auto& k = inst->kind;
        if (k.tag == KOOPA_RVT_STORE) {
            map[k.data.store.dest] = resolve(k.data.store.value);
        } else if (k.tag == KOOPA_RVT_LOAD) {
            map[inst] = map.at(k.data.load.src);
        } else if (k.tag == KOOPA_RVT_BINARY) {
            auto copy = cfg.Clone(inst, map);
            output.push_back(copy);
            map[inst] = copy;
        } else if (k.tag == KOOPA_RVT_RETURN) {
            return resolve(k.data.ret.value);
        }
    }
    throw std::logic_error("Inline: missing return");
}

} // namespace

bool InlineSmallFunctions(analysis::ControlFlowGraph& cfg) {
    analysis::ValueMap replacements;
    size_t budget = 256;
    for (auto bb : cfg.blocks) {
        auto& insts = cfg.nodes.at(bb).instructions;
        std::vector<koopa_raw_value_data_t*> output;
        for (auto inst : insts) {
            if (inst->kind.tag != KOOPA_RVT_CALL || !CanInline(inst->kind.data.call.callee)) {
                output.push_back(inst);
                continue;
            }
            const auto& call = inst->kind.data.call;
            auto block = static_cast<koopa_raw_basic_block_t>(call.callee->bbs.buffer[0]);
            if (block->insts.len > budget) {
                output.push_back(inst);
                continue;
            }
            budget -= block->insts.len;
            replacements[inst] = Expand(cfg, call, output);
        }
        insts.swap(output);
    }
    if (replacements.empty())
        return false;
    // 嵌套的恒等函数可能把返回值直接转给另一个被替换的调用。
    for (auto& entry : replacements) {
        while (replacements.count(entry.second))
            entry.second = replacements.at(entry.second);
    }
    for (auto bb : cfg.blocks)
        for (auto inst : cfg.nodes.at(bb).instructions)
            analysis::RemapOperands(cfg, *inst, replacements);
    return true;
}

} // namespace optimization
