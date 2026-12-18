#include "ssa_liveness.hpp"
#include "verify.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>
#include <string>

namespace analysis {
namespace {

using Value = koopa_raw_value_t;
using Block = koopa_raw_basic_block_t;

void Transfer(Value inst, ValueSet& live) {
    live.erase(inst);
    for (auto site : GetOperandSites(inst)) {
        if (site.kind == UseKind::BranchTrueArgument || site.kind == UseKind::BranchFalseArgument ||
            site.kind == UseKind::JumpArgument)
            continue;
        if (IsSSATrackedValue(site.value))
            live.insert(site.value);
    }
}

} // namespace

bool IsSSATrackedValue(Value v) {
    return IsTrackedValue(v) || (v && v->kind.tag == KOOPA_RVT_BLOCK_ARG_REF &&
                                 (v->ty->tag == KOOPA_RTT_INT32 || v->ty->tag == KOOPA_RTT_POINTER));
}

SSALivenessResult AnalyzeSSALiveness(const ControlFlowGraph& cfg) {
    if (!VerifySSA(cfg).unreachable.empty())
        throw std::invalid_argument("SSA liveness: unreachable blocks");

    SSALivenessResult result;
    for (Block bb : cfg.blocks) {
        auto& block = result.blocks[bb];
        for (Value p : GetBlockParams(cfg, bb))
            block.params.insert(p);
        for (Edge e : GetOutgoingEdges(cfg, bb)) {
            auto& args = result.live_edge[e];
            for (Value v : GetEdgeArgs(e))
                if (IsSSATrackedValue(v))
                    args.insert(v);
        }
    }

    // 从空 LiveIn 开始单调增长。每条边以 Args 为种子，只合入后继的
    // LiveIn，避免把新定义的参数传回前驱，也不会删掉自环上的旧实参。
    std::vector<Block> work = cfg.blocks;
    std::unordered_set<Block> pending(work.begin(), work.end());
    while (!work.empty()) {
        Block bb = work.back();
        work.pop_back();
        pending.erase(bb);
        auto& block = result.blocks.at(bb);
        for (Edge e : GetOutgoingEdges(cfg, bb)) {
            const auto& in = result.blocks.at(GetEdgeTarget(e)).live_in;
            auto& edge = result.live_edge.at(e);
            edge.insert(in.begin(), in.end());
            block.live_out.insert(edge.begin(), edge.end());
        }
        const auto& node = cfg.nodes.at(bb);
        ValueSet live = block.live_out;
        for (auto it = node.instructions.rbegin(); it != node.instructions.rend(); ++it)
            Transfer(*it, live);
        block.body_in = live;
        for (Value p : block.params)
            live.erase(p);
        if (live != block.live_in) {
            block.live_in = std::move(live);
            for (Block pred : node.predecessors)
                if (pending.insert(pred).second)
                    work.push_back(pred);
        }
    }

    for (Block bb : cfg.blocks) {
        ValueSet live = result.blocks.at(bb).live_out;
        const auto& insts = cfg.nodes.at(bb).instructions;
        for (auto it = insts.rbegin(); it != insts.rend(); ++it) {
            result.live_after.emplace(*it, live);
            Transfer(*it, live);
            result.live_before.emplace(*it, live);
        }
    }
    return result;
}

ValueSet CollectSSALiveAcrossCalls(const SSALivenessResult& live) {
    ValueSet across;
    for (const auto& [inst, after] : live.live_after)
        if (inst->kind.tag == KOOPA_RVT_CALL)
            for (Value v : after)
                if (v != inst)
                    across.insert(v);
    return across;
}

void DumpSSALiveness(const ControlFlowGraph& cfg, const SSALivenessResult& live, std::ostream& out) {
    std::unordered_map<Block, std::string> labels;
    std::unordered_map<Value, std::string> names;
    auto record = [&](Value v) {
        names.emplace(v, v->name ? v->name : "v#" + std::to_string(names.size()));
    };
    for (Value v : cfg.params)
        record(v);
    for (Block b : cfg.blocks) {
        labels.emplace(b, b->name ? b->name : "bb#" + std::to_string(labels.size()));
        for (Value v : GetBlockParams(cfg, b))
            record(v);
        for (Value v : cfg.nodes.at(b).instructions)
            if (IsSSATrackedValue(v))
                record(v);
    }
    auto list = [&](const auto& values, bool sorted) {
        std::vector<std::string> items;
        for (Value v : values) {
            if (v->kind.tag == KOOPA_RVT_INTEGER)
                items.push_back(std::to_string(v->kind.data.integer.value));
            else if (v->kind.tag == KOOPA_RVT_ALLOC || v->kind.tag == KOOPA_RVT_GLOBAL_ALLOC)
                items.push_back(v->name ? v->name : "<address>");
            else
                items.push_back(names.at(v));
        }
        if (sorted)
            std::sort(items.begin(), items.end());
        out << '[';
        for (std::size_t i = 0; i < items.size(); ++i)
            out << (i ? ", " : "") << items[i];
        out << "]\n";
    };
    out << "========== SSA Liveness ==========\n";
    for (Block b : cfg.blocks) {
        const auto& block = live.blocks.at(b);
        out << "Block: " << labels.at(b) << "\n  Params: ";
        list(GetBlockParams(cfg, b), false);
        out << "  LiveIn: ";
        list(block.live_in, true);
        out << "  BodyIn: ";
        list(block.body_in, true);
        out << "  LiveOut: ";
        list(block.live_out, true);
        std::size_t i = 0;
        for (Value inst : cfg.nodes.at(b).instructions) {
            out << "  I" << i++;
            if (IsSSATrackedValue(inst))
                out << " " << names.at(inst);
            out << " Before: ";
            list(live.live_before.at(inst), true);
            out << "    After: ";
            list(live.live_after.at(inst), true);
        }
        for (Edge e : GetOutgoingEdges(cfg, b)) {
            out << "  Edge: " << labels.at(b) << " -> " << labels.at(GetEdgeTarget(e))
                << " Kind: " << (e.kind == EdgeKind::Jump ? "Jump" :
                                 e.kind == EdgeKind::True ? "True" : "False")
                << "\n    Arguments: ";
            list(GetEdgeArgs(e), false);
            out << "    LiveEdge: ";
            list(live.live_edge.at(e), true);
        }
    }
}

} // namespace analysis
