#include "lower_block_args.hpp"
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"

#include <stdexcept>
#include <utility>
#include <vector>

namespace optimization {
namespace {

using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Inst = koopa_raw_value_data_t*;
using analysis::ControlFlowGraph;

struct Transfer {
    Block source;
    Block target;
    std::vector<Value> args;
    bool split;
};

// 类型是不可变的，生命周期覆盖所有 CFG。每个 alloc 的 Value 和栈槽仍然独立。
koopa_raw_type_t SlotType() {
    static const koopa_raw_type_kind_t i32{KOOPA_RTT_INT32, {}};
    static const auto pointer = [] {
        koopa_raw_type_kind_t type{};
        type.tag = KOOPA_RTT_POINTER;
        type.data.pointer.base = &i32;
        return type;
    }();
    return &pointer;
}

void MakeSlots(ControlFlowGraph& cfg, analysis::ValueMap& slots, analysis::ValueMap& loads) {
    std::vector<Inst> allocs;
    for (Block bb : cfg.blocks) {
        std::vector<Inst> prefix;
        for (Value param : analysis::GetBlockParams(cfg, bb)) {
            auto& slot = cfg.generated.emplace_back();
            slot.kind.tag = KOOPA_RVT_ALLOC;
            slot.ty = SlotType();
            auto& load = cfg.generated.emplace_back();
            load.kind.tag = KOOPA_RVT_LOAD;
            load.kind.data.load.src = &slot;
            load.ty = param->ty;
            slots.emplace(param, &slot);
            loads.emplace(param, &load);
            allocs.push_back(&slot);
            prefix.push_back(&load);
        }
        auto& body = cfg.nodes.at(bb).instructions;
        body.insert(body.begin(), prefix.begin(), prefix.end());
    }
    auto& entry = cfg.nodes.at(cfg.blocks.front()).instructions;
    entry.insert(entry.begin(), allocs.begin(), allocs.end());
}

} // namespace

bool LowerBlockArguments(ControlFlowGraph& cfg, SSALoweringStats* stats) {
    if (stats)
        *stats = {};
    auto verified = analysis::VerifySSA(cfg);
    analysis::CheckBackendInstructions(cfg);

    // 只读预检。先保存每一条边的原始实参，再改变任何 Value 或块布局。
    std::vector<Transfer> transfers;
    std::vector<analysis::Edge> splits;
    std::size_t params = 0;
    for (Block bb : cfg.blocks) {
        for (Value p : analysis::GetBlockParams(cfg, bb)) {
            if (p->ty->tag != KOOPA_RTT_INT32)
                throw std::invalid_argument("SSA lowering: only i32 block parameters are supported");
            ++params;
        }
        for (auto edge : analysis::GetOutgoingEdges(cfg, bb)) {
            auto args = analysis::GetEdgeArgs(edge);
            if (args.empty())
                continue;
            bool split = edge.kind != analysis::EdgeKind::Jump;
            if (split)
                splits.push_back(edge);
            transfers.push_back({bb, analysis::GetEdgeTarget(edge), std::move(args), split});
        }
    }
    if (!params) {
        analysis::RequireNoBlockArguments(cfg);
        return false;
    }
    if (!verified.unreachable.empty())
        throw std::invalid_argument("SSA lowering: unreachable blocks");

    // 所有块入口的旧值先变成独立的 SSA load，再同时重写普通操作数及边实参。
    analysis::ValueMap slots, loads;
    MakeSlots(cfg, slots, loads);
    analysis::ReplaceUses(cfg, loads);
    auto middle = analysis::SplitEdges(cfg, splits);
    std::size_t next = 0, stores = 0;
    for (const auto& transfer : transfers) {
        Block where = transfer.split ? middle.at(next++) : transfer.source;
        auto& body = cfg.nodes.at(where).instructions;
        const auto& targets = analysis::GetBlockParams(cfg, transfer.target);
        auto jump = body.back();
        body.pop_back();
        for (std::size_t i = 0; i < transfer.args.size(); ++i) {
            // 从旧快照查一次映射。即使是 x,y,z -> y,z,x 也不会重读已覆盖的槽。
            Value old = transfer.args[i];
            auto found = loads.find(old);
            Value source = found == loads.end() ? old : found->second;
            auto& store = cfg.generated.emplace_back();
            store.ty = jump->ty;
            store.kind.tag = KOOPA_RVT_STORE;
            store.kind.data.store = {source, slots.at(targets.at(i))};
            body.push_back(&store);
            ++stores;
        }
        body.push_back(jump);
    }

    {
        const auto uses = analysis::BuildUseDef(cfg);
        for (const auto& item : loads)
            if (uses.HasUses(item.first))
                throw std::logic_error("SSA lowering: block parameter still in use");
    }
    analysis::ClearBlockArguments(cfg);
    // SplitEdges 已重建拓扑；其余操作只改参数和普通指令。VerifyLoweredCFG
    // 同时重新检查邻接、支配、ValidateBlockArguments 和 RequireNoBlockArguments。
    analysis::VerifyLoweredCFG(cfg);
    if (stats)
        *stats = {params, stores, slots.size(), loads.size(), stores, splits.size(), middle.size()};
    return true;
}

} // namespace optimization
