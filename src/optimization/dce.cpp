#include "dce.hpp"
#include "analysis/liveness.hpp"

#include <algorithm>
#include <queue>
#include <unordered_map>
#include <vector>

namespace optimization {

bool EliminateDeadCode(analysis::ControlFlowGraph& cfg) {
    using Value = koopa_raw_value_t;
    analysis::ValueSet useful;
    std::queue<Value> worklist;
    std::unordered_map<Value, std::vector<Value>> stores;

    // 每个值只入队一次，避免 a = a + 1 这样的读写依赖形成无限循环。
    auto mark = [&](Value value) {
        if (!useful.insert(value).second)
            return;
        // 形参需要保留原始参数位置，但和常量、全局地址一样没有指令依赖。
        auto tag = value->kind.tag;
        if (tag != KOOPA_RVT_FUNC_ARG_REF && tag != KOOPA_RVT_INTEGER &&
            tag != KOOPA_RVT_GLOBAL_ALLOC)
            worklist.push(value);
    };

    // 先收集整个函数的写入，再追踪依赖，以覆盖分支和循环回边。
    for (auto bb : cfg.blocks) {
        for (auto inst : cfg.nodes.at(bb).instructions) {
            switch (inst->kind.tag) {
            case KOOPA_RVT_RETURN:
            case KOOPA_RVT_BRANCH:
            case KOOPA_RVT_JUMP:
            case KOOPA_RVT_CALL:
                mark(inst);
                break;
            case KOOPA_RVT_STORE: {
                auto dest = inst->kind.data.store.dest;
                if (dest->kind.tag == KOOPA_RVT_ALLOC &&
                    dest->ty->data.pointer.base->tag == KOOPA_RTT_INT32) {
                    stores[dest].push_back(inst);
                } else {
                    // 全局变量、数组元素及其他指针写入都可能被外部观察到。
                    mark(inst);
                }
                break;
            }
            default:
                break;
            }
        }
    }

    while (!worklist.empty()) {
        auto inst = worklist.front();
        worklist.pop();
        for (auto operand : analysis::GetOperands(inst))
            mark(operand);

        // 有用的 load 或地址使用会标记 alloc。保守地保留它的所有写入。
        auto it = stores.find(inst);
        if (it != stores.end()) {
            for (auto store : it->second)
                mark(store);
        }
    }

    bool changed = false;
    auto sweep = [&](auto& values) {
        auto dead = [&](Value value) { return !useful.count(value); };
        auto end = std::remove_if(values.begin(), values.end(), dead);
        changed |= end != values.end();
        values.erase(end, values.end());
    };
    sweep(cfg.params);
    for (auto bb : cfg.blocks)
        sweep(cfg.nodes.at(bb).instructions);
    return changed;
}

} // namespace optimization
