#include "promotion.hpp"
#include "liveness.hpp"
#include "use_def.hpp"
#include "verify.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace analysis {
namespace {

using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;

const char* EscapeReason(UseKind kind) {
    switch (kind) {
    case UseKind::StoreValue:
        return "Address stored as a value";
    case UseKind::CallArgument:
        return "Address passed to call";
    case UseKind::GetPtrSource:
    case UseKind::GetElemPtrSource:
        return "Address used in pointer arithmetic";
    case UseKind::BranchTrueArgument:
    case UseKind::BranchFalseArgument:
    case UseKind::JumpArgument:
        return "Address passed on control-flow edge";
    case UseKind::ReturnValue:
        return "Address returned";
    default:
        return "Unsupported address use";
    }
}

// VerifySSA 已检查指针、load 结果及 store 源的类型和各使用点的支配关系。
void CollectUses(PromotionInfo& slot, const std::vector<Use>& uses) {
    for (const auto& use : uses) {
        if (use.kind == UseKind::LoadSource) {
            slot.loads.push_back(use.user);
            slot.use_blocks.insert(use.block);
        } else if (use.kind == UseKind::StoreDestination) {
            slot.stores.push_back(use.user);
            slot.def_blocks.insert(use.block);
        } else {
            slot.rejection_reason = EscapeReason(use.kind);
            return;
        }
    }
}

// 各槽的传递函数互相独立，按槽计算集合方程的一列。集合含 B 表示该槽在 B
// 的相应位置已确定赋值。非入口 IN/OUT 从 top 开始，只能移除事实。
void MustDef(const ControlFlowGraph& cfg, const DominanceInfo& dom,
             const std::vector<Use>& uses, PromotionInfo& slot) {
    auto& in = slot.must_in_blocks;
    auto& out = slot.must_out_blocks;
    in = out = dom.reachable;
    in.erase(dom.entry);
    // alloc 仅在入口，且一定先于本块对它的所有使用。它清除旧值，
    // 此后只要遇到一次直接 store，块出口就必然已赋值。
    std::vector<Block> work;
    if (!slot.def_blocks.count(dom.entry)) {
        out.erase(dom.entry);
        work.push_back(dom.entry);
    }
    // 只有 OUT 从真降到假的块才需通知后继。一个假前驱即可使交集为假。
    while (!work.empty()) {
        Block bb = work.back();
        work.pop_back();
        for (Block next : cfg.nodes.at(bb).successors) {
            if (in.erase(next) && !slot.def_blocks.count(next)) {
                out.erase(next);
                work.push_back(next);
            }
        }
    }

    // 收敛后按当前指令顺序重放该槽的访问。只证明此前有写入，
    // 不推断 store 源表达式在源语言中是否具有已定义的行为。
    Block current = nullptr;
    bool assigned = false;
    for (const auto& use : uses) {
        if (current != use.block) {
            current = use.block;
            assigned = in.count(current);
        }
        if (use.kind == UseKind::StoreDestination)
            assigned = true;
        else if (!assigned) {
            slot.rejection_reason = "Potential uninitialized load";
            return;
        }
    }
}

void SlotLiveness(const ControlFlowGraph& cfg, const DominanceInfo& dom,
                  const std::vector<Use>& uses, PromotionInfo& slot) {
    // 入口 alloc 杀死旧内容，其他块由首次 store 杀死。先读后写时仍需旧值。
    BlockSet killed{dom.entry};
    for (const auto& use : uses) {
        if (use.kind == UseKind::StoreDestination)
            killed.insert(use.block);
        else if (!killed.count(use.block))
            slot.live_in_blocks.insert(use.block);
    }
    // 从 SlotUse 反向传播。LiveIn 只从假变真，每个块最多入队一次。
    std::vector<Block> work(slot.live_in_blocks.begin(), slot.live_in_blocks.end());
    while (!work.empty()) {
        Block bb = work.back();
        work.pop_back();
        for (Block pred : cfg.nodes.at(bb).predecessors) {
            slot.live_out_blocks.insert(pred);
            if (!killed.count(pred) && slot.live_in_blocks.insert(pred).second)
                work.push_back(pred);
        }
    }
}

void PlanPhis(const ControlFlowGraph& cfg, const DominanceInfo& dom, PromotionInfo& slot) {
    BlockSet scheduled = slot.def_blocks;
    std::vector<Block> work(scheduled.begin(), scheduled.end());
    while (!work.empty()) {
        Block bb = work.back();
        work.pop_back();
        for (Block target : dom.frontier.at(bb)) {
            if (!slot.live_in_blocks.count(target) || slot.phi_blocks.count(target))
                continue;
            const auto& preds = cfg.nodes.at(target).predecessors;
            auto available = [&](Block pred) { return slot.must_out_blocks.count(pred); };
            if (!dom.reachable.count(target) || !std::all_of(preds.begin(), preds.end(), available)) {
                slot.phi_blocks.clear();
                slot.rejection_reason = "Missing definition on incoming edge";
                return;
            }
            // 定义块本身也可能需要 Phi，计划集合与已调度集合不能合并。
            slot.phi_blocks.insert(target);
            if (scheduled.insert(target).second)
                work.push_back(target);
        }
    }
}

} // namespace

PromotionAnalysisResult AnalyzePromotion(const ControlFlowGraph& cfg) {
    PromotionAnalysisResult result;
    try {
        if (!VerifySSA(cfg).unreachable.empty()) {
            result.skip_reason = "Unreachable blocks";
            return result;
        }
    } catch (const std::exception& e) {
        result.skip_reason = std::string("SSA verification failed: ") + e.what();
        return result;
    }

    const auto dom = AnalyzeDominance(cfg);
    const auto index = BuildUseDef(cfg);
    // 旧 FindLocalScalars 使用后端 GetOperands，不能用于带实参的边。
    bool has_params = std::any_of(cfg.blocks.begin(), cfg.blocks.end(), [&](Block bb) {
        return !GetBlockParams(cfg, bb).empty();
    });
    const auto scalars = has_params ? ValueSet{} : FindLocalScalars(cfg);
    for (Block bb : cfg.blocks) {
        for (Value inst : cfg.nodes.at(bb).instructions) {
            if (inst->kind.tag != KOOPA_RVT_ALLOC)
                continue;
            PromotionInfo slot;
            slot.alloc = inst;
            const auto& uses = index.GetUses(inst);
            if (bb != dom.entry)
                slot.rejection_reason = "Non-entry allocation";
            else if (inst->ty->data.pointer.base->tag != KOOPA_RTT_INT32)
                slot.rejection_reason = "Non-scalar allocation";
            else {
                CollectUses(slot, uses);
                if (slot.rejection_reason.empty() && !has_params && !scalars.count(inst))
                    slot.rejection_reason = "Address escapes";
            }
            if (slot.rejection_reason.empty()) {
                MustDef(cfg, dom, uses, slot);
                if (slot.loads.empty())
                    slot.rejection_reason = "No loads";
            }
            if (slot.rejection_reason.empty()) {
                SlotLiveness(cfg, dom, uses, slot);
                PlanPhis(cfg, dom, slot);
            }
            auto& group = slot.rejection_reason.empty() ? result.promotable : result.rejected;
            group.push_back(std::move(slot));
        }
    }
    return result;
}

void DumpPromotionAnalysis(const ControlFlowGraph& cfg, const PromotionAnalysisResult& result,
                           std::ostream& out) {
    out << "========== Mem2Reg Promotion Analysis ==========\nFunction: "
        << (cfg.function && cfg.function->name ? cfg.function->name : "<unnamed>") << '\n';
    if (!result.skip_reason.empty()) {
        out << "Skipped: " << result.skip_reason << "\n===============================================\n";
        return;
    }
    auto print = [&](const char* label, const BlockSet& blocks) {
        out << "  " << label << ": [";
        bool first = true;
        for (std::size_t i = 0; i < cfg.blocks.size(); ++i) {
            auto bb = cfg.blocks[i];
            if (blocks.count(bb)) {
                if (!first)
                    out << ", ";
                out << (bb->name ? bb->name : "#bb" + std::to_string(i));
                first = false;
            }
        }
        out << "]\n";
    };
    std::unordered_map<Value, const PromotionInfo*> slots;
    for (const auto& slot : result.promotable)
        slots.emplace(slot.alloc, &slot);
    for (const auto& slot : result.rejected)
        slots.emplace(slot.alloc, &slot);
    std::size_t id = 0, loads = 0, stores = 0, phis = 0;
    for (Block bb : cfg.blocks) {
        for (Value inst : cfg.nodes.at(bb).instructions) {
            if (inst->kind.tag != KOOPA_RVT_ALLOC)
                continue;
            const auto& slot = *slots.at(inst);
            // 匿名槽按当前 CFG 中的 alloc 序号标识，不使用地址或散列表顺序。
            out << "\nAlloc: " << (inst->name ? inst->name : "#alloc" + std::to_string(id)) << '\n';
            ++id;
            if (!slot.rejection_reason.empty()) {
                out << "  Promotable: no\n  Reason: " << slot.rejection_reason << '\n';
                continue;
            }
            out << "  Promotable: yes\n  Loads: " << slot.loads.size()
                << "\n  Stores: " << slot.stores.size() << '\n';
            print("DefBlocks", slot.def_blocks);
            print("UseBlocks", slot.use_blocks);
            print("MustInBlocks", slot.must_in_blocks);
            print("MustOutBlocks", slot.must_out_blocks);
            print("LiveInBlocks", slot.live_in_blocks);
            print("LiveOutBlocks", slot.live_out_blocks);
            print("PhiBlocks", slot.phi_blocks);
            loads += slot.loads.size();
            stores += slot.stores.size();
            phis += slot.phi_blocks.size();
        }
    }
    out << "\nSummary:\n  Candidate allocs: " << slots.size()
        << "\n  Promotable allocs: " << result.promotable.size()
        << "\n  Rejected allocs: " << result.rejected.size()
        << "\n  Planned phi nodes: " << phis
        << "\n  Potential removable allocs: " << result.promotable.size()
        << "\n  Potential removable loads: " << loads
        << "\n  Potential removable stores: " << stores
        << "\n===============================================\n";
}

} // namespace analysis
