#include "mem2reg.hpp"
#include "analysis/promotion.hpp"
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace optimization {
namespace {

using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using analysis::ControlFlowGraph;
using analysis::DominanceInfo;
using analysis::PromotionInfo;
using analysis::UseKind;

// 先固定各块的列序，再在只读重命名期间引用列。提交前不创建任何 IR 对象。
struct Column {
    Value slot;
    Value param = nullptr;
};

struct Definition {
    Value value;
    const Column* phi = nullptr;

    Value Materialize() const { return phi ? phi->param : value; }
};

struct Incoming {
    analysis::Edge edge;
    std::vector<Definition> suffix;
};

struct Plan {
    std::unordered_map<Block, std::vector<Column>> columns;
    std::unordered_map<Value, Definition> loads;
    std::unordered_set<Value> remove;
    std::vector<Incoming> incoming;
};

using Stacks = std::unordered_map<Value, std::vector<Definition>>;

struct PlanError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void Prepare(const ControlFlowGraph& cfg, const std::vector<PromotionInfo>& slots,
             Plan& plan, Stacks& stacks) {
    // 使用关系只在只读阶段有效。核对要移除的每一个访问，尤其是 store 的目标。
    const auto index = analysis::BuildUseDef(cfg);
    const auto& entry = cfg.nodes.at(cfg.blocks.front()).instructions;
    std::unordered_set<Value> entry_defs(entry.begin(), entry.end());
    for (const auto& slot : slots) {
        auto alloc = slot.alloc;
        if (!entry_defs.count(alloc) || alloc->kind.tag != KOOPA_RVT_ALLOC ||
            alloc->ty->data.pointer.base->tag != KOOPA_RTT_INT32 || slot.loads.empty() ||
            !stacks.try_emplace(alloc).second)
            throw PlanError("Invalid promotion candidate");
        plan.remove.insert(alloc);
        auto load = slot.loads.begin();
        auto store = slot.stores.begin();
        for (const auto& use : index.GetUses(alloc)) {
            if (use.kind == UseKind::LoadSource && load != slot.loads.end() && *load == use.user)
                ++load;
            else if (use.kind == UseKind::StoreDestination && store != slot.stores.end() &&
                     *store == use.user)
                ++store;
            else
                throw PlanError("Unexpected access to promoted slot");
            plan.remove.insert(use.user);
        }
        if (load != slot.loads.end() || store != slot.stores.end())
            throw PlanError("Missing promoted access");

        // 外层按候选顺序遍历。phi_blocks 的迭代顺序不影响同一个块内的列序。
        for (Block bb : slot.phi_blocks) {
            const auto& preds = cfg.nodes.at(bb).predecessors;
            for (Block pred : preds)
                if (!slot.must_out_blocks.count(pred))
                    throw PlanError("Missing definition on incoming edge");
            auto& columns = plan.columns[bb];
            if (analysis::GetBlockParams(cfg, bb).size() + columns.size() >=
                std::numeric_limits<std::uint32_t>::max())
                throw PlanError("Too many block arguments");
            columns.push_back({alloc});
        }
    }
}

// 只追踪待删除的 load。块参数（包括回边引用的本块参数）始终是最终定义。
Definition Resolve(const Plan& plan, Definition def) {
    std::size_t hops = 0;
    while (!def.phi && plan.remove.count(def.value)) {
        auto it = plan.loads.find(def.value);
        if (it == plan.loads.end())
            throw PlanError("Unresolved or unavailable promoted load");
        if (++hops > plan.loads.size())
            throw PlanError("Cyclic load replacements");
        def = it->second;
    }
    return def;
}

void Rename(const ControlFlowGraph& cfg, const DominanceInfo& dom, Stacks& stacks, Plan& plan) {
    // 每次压栈只记录发生变化的槽。退出子树时逆序撤销到进入该块前的位置。
    struct Frame {
        Block block;
        std::size_t mark;
        std::size_t child = 0;
    };
    std::vector<Value> pushes;
    std::vector<Frame> dfs;
    auto push = [&](Value slot, Definition def) {
        stacks.at(slot).push_back(def);
        pushes.push_back(slot);
    };
    auto current = [&](Value slot) {
        const auto& stack = stacks.at(slot);
        if (stack.empty())
            throw PlanError("No reaching definition during SSA rename");
        return stack.back();
    };
    auto enter = [&](Block bb) {
        dfs.push_back({bb, pushes.size()});
        auto here = plan.columns.find(bb);
        if (here != plan.columns.end())
            for (const auto& column : here->second)
                push(column.slot, {nullptr, &column});

        for (Value inst : cfg.nodes.at(bb).instructions) {
            if (!plan.remove.count(inst))
                continue;
            const auto& k = inst->kind;
            if (k.tag == KOOPA_RVT_STORE)
                push(k.data.store.dest, Resolve(plan, {k.data.store.value}));
            else if (k.tag == KOOPA_RVT_LOAD)
                plan.loads.emplace(inst, current(k.data.load.src));
            // alloc 没有初值，不向栈中补零或 undef。
        }

        for (auto edge : analysis::GetOutgoingEdges(cfg, bb)) {
            auto target = plan.columns.find(analysis::GetEdgeTarget(edge));
            if (target == plan.columns.end())
                continue;
            if (edge.kind != analysis::EdgeKind::Jump) {
                const auto& br = edge.terminator->kind.data.branch;
                if (br.true_bb == br.false_bb)
                    throw PlanError("Same-target branch cannot carry Phi arguments");
            }
            Incoming incoming{edge, {}};
            for (const auto& column : target->second)
                incoming.suffix.push_back(current(column.slot));
            plan.incoming.push_back(std::move(incoming));
        }
    };

    enter(dom.entry);
    while (!dfs.empty()) {
        auto& frame = dfs.back();
        const auto& children = dom.children.at(frame.block);
        if (frame.child < children.size()) {
            enter(children[frame.child++]);
            continue;
        }
        while (pushes.size() > frame.mark) {
            stacks.at(pushes.back()).pop_back();
            pushes.pop_back();
        }
        dfs.pop_back();
    }
    // ReplaceUses 是同时替换，提交前确保没有任何目标仍指向待删除定义。
    for (auto& item : plan.loads)
        item.second = Resolve(plan, item.second);
}

void Commit(ControlFlowGraph& cfg, Plan& plan, Mem2RegStats& stats) {
    for (Block bb : cfg.blocks) {
        auto it = plan.columns.find(bb);
        if (it == plan.columns.end())
            continue;
        for (auto& column : it->second) {
            column.param = analysis::AppendBlockParam(cfg, bb, column.slot->ty->data.pointer.base);
            ++stats.inserted_block_params;
        }
    }
    for (const auto& incoming : plan.incoming) {
        auto args = analysis::GetEdgeArgs(incoming.edge);
        for (const auto& def : incoming.suffix)
            args.push_back(def.Materialize());
        analysis::SetEdgeArgs(cfg, incoming.edge, args);
        stats.inserted_edge_args += incoming.suffix.size();
    }

    // 旧边实参前缀、调用实参和普通操作数统一改写一次。
    analysis::ValueMap replacements;
    for (const auto& [load, def] : plan.loads)
        replacements.emplace(load, def.Materialize());
    stats.replaced_uses = analysis::ReplaceUses(cfg, replacements);

    // 仅本变换允许移除已证明不逃逸的局部槽及其直接读写。通用删除策略不变。
    for (Block bb : cfg.blocks) {
        auto& insts = cfg.nodes.at(bb).instructions;
        auto erase = [&](Value inst) {
            if (!plan.remove.count(inst))
                return false;
            switch (inst->kind.tag) {
            case KOOPA_RVT_ALLOC: ++stats.removed_allocs; break;
            case KOOPA_RVT_LOAD: ++stats.removed_loads; break;
            case KOOPA_RVT_STORE: ++stats.removed_stores; break;
            default: throw std::logic_error("Mem2Reg: unexpected deletion");
            }
            return true;
        };
        insts.erase(std::remove_if(insts.begin(), insts.end(), erase), insts.end());
    }
    // 包含 ValidateBlockArguments、定义身份和边源处的支配检查。
    analysis::VerifySSA(cfg);
    stats.promoted_allocs = stats.removed_allocs;
}

} // namespace

bool PromoteMemoryToRegister(ControlFlowGraph& cfg, Mem2RegStats& stats) {
    stats = {};
    // AnalyzePromotion 首先调用 VerifySSA，并拒绝不可达块。
    auto analysis_result = analysis::AnalyzePromotion(cfg);
    if (analysis_result.promotable.empty()) {
        stats.skip_reason = analysis_result.skip_reason.empty() ? "No promotable slots"
                                                              : analysis_result.skip_reason;
        return false;
    }
    Plan plan;
    try {
        Stacks stacks;
        Prepare(cfg, analysis_result.promotable, plan, stacks);
        Rename(cfg, analysis::AnalyzeDominance(cfg), stacks, plan);
    } catch (const PlanError& e) {
        stats.skip_reason = e.what();
        return false;
    }
    // 可预期的拒绝均在首次写入之前发生。提交期间的内部错误必须向上传播。
    Commit(cfg, plan, stats);
    return true;
}

bool PromoteMemoryToRegister(ControlFlowGraph& cfg) {
    Mem2RegStats stats;
    return PromoteMemoryToRegister(cfg, stats);
}

} // namespace optimization
