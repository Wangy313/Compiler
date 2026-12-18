#include "ssa_codegen.hpp"
#include "analysis/allocation_verify.hpp"
#include "analysis/verify.hpp"

#include <cstdlib>
#include <iostream>
#include <set>
#include <stdexcept>

namespace riscv_backend {
namespace {

using Value = koopa_raw_value_t;
using Loc = PhysicalLocation;
using analysis::Edge;
using analysis::EdgeKind;

Loc Locate(Value v, const LinearScanResult& allocation, const StackSlots& slots) {
    switch (v->kind.tag) {
    case KOOPA_RVT_INTEGER: return Loc::Imm(v->kind.data.integer.value);
    case KOOPA_RVT_GLOBAL_ALLOC: return Loc::Global(v->name + 1);
    case KOOPA_RVT_ALLOC: return Loc::Local(slots.at(v));
    default:
        auto loc = allocation.locations.at(v);
        return loc.IsSpilled() ? Loc::Stack(slots.at(v)) : Loc::Reg(allocation.registers.at(loc.reg));
    }
}

void EmitTransfer(const EdgePlan& plan, Assembly& code) {
    auto begin = code.size();
    if (!plan.label.empty())
        code.emplace_back(Op::LocalLabel, plan.label);
    EmitResolvedCopies(plan.copies, code);
    code.emplace_back(Op::J, plan.target);
    if (plan.trace)
        for (auto i = begin; i < code.size(); ++i)
            code[i].copy_id = plan.trace;
}

} // namespace

NativeSSA::NativeSSA(const analysis::ControlFlowGraph& cfg, bool mixed)
    : live_(analysis::AnalyzeSSALiveness(cfg)) { // 含 VerifySSA 和可达性检查
    analysis::CheckBackendInstructions(cfg);
    auto ranges = analysis::BuildSSALiveIntervals(cfg, live_);
    auto across = analysis::CollectSSALiveAcrossCalls(live_);
    allocation_ = mixed ? AllocateMixedLinearScan(ranges, across) : AllocateLinearScan(ranges);
    analysis::VerifySSAAllocation(cfg, live_, ranges, allocation_,
        mixed ? analysis::AllocationMode::Mixed : analysis::AllocationMode::Ordinary);
    if (std::getenv("SYSY_DUMP_LIVENESS"))
        analysis::DumpSSALiveness(cfg, live_, std::cerr);
    if (std::getenv("SYSY_DUMP_INTERVALS"))
        analysis::DumpSSALiveIntervals(cfg, ranges, across, std::cerr, &allocation_);
    if (std::getenv("SYSY_DUMP_LSRA")) {
        DumpLinearScan(ranges, allocation_, std::cerr);
        std::cerr << "Total cross-call values: " << across.size() << '\n';
    }
}

void NativeSSA::Plan(const analysis::ControlFlowGraph& cfg, const StackSlots& slots,
                     std::size_t& label_id, std::size_t& trace_id) {
    const bool dump = std::getenv("SYSY_DUMP_SSA_COPIES");
    auto location = [&](Value v) { return Locate(v, allocation_, slots); };
    std::size_t params = 0, spilled = 0, count = 0, identities = 0, cycles = 0, labels = 0;
    for (auto b : cfg.blocks) {
        labels_.emplace(b, ".Lssa.block." + std::to_string(label_id++));
        for (Value p : analysis::GetBlockParams(cfg, b)) {
            ++params;
            spilled += allocation_.locations.at(p).IsSpilled();
        }
    }
    for (auto b : cfg.blocks) {
        for (Edge e : analysis::GetOutgoingEdges(cfg, b)) {
            auto target = analysis::GetEdgeTarget(e);
            const auto& columns = analysis::GetBlockParams(cfg, target);
            auto args = analysis::GetEdgeArgs(e);
            if (args.size() != columns.size())
                throw std::logic_error("native SSA: missing argument");
            auto& plan = plans_[e];
            plan.target = Label(target);
            if (args.empty())
                continue;

            const auto& live = live_.live_edge.at(e);
            std::set<Loc> preserved;
            for (Value v : live_.blocks.at(target).live_in) {
                if (!live.count(v))
                    throw std::logic_error("native SSA: missing live-through value");
                preserved.insert(location(v));
            }
            std::vector<ParallelCopy> copies;
            for (std::size_t i = 0; i < args.size(); ++i) {
                auto dst = location(columns[i]);
                if (preserved.count(dst))
                    throw std::logic_error("native SSA: copy clobbers live-through value");
                if (analysis::IsSSATrackedValue(args[i]) && !live.count(args[i]))
                    throw std::logic_error("native SSA: argument missing from edge liveness");
                copies.push_back({dst, location(args[i])});
            }
            plan.copies = ResolveParallelCopies(copies);
            count += copies.size();
            identities += plan.copies.identities;
            cycles += plan.copies.cycles;
            if (e.kind != EdgeKind::Jump && !plan.copies.sequence.empty()) {
                plan.label = ".Lssa.edge." + std::to_string(label_id++);
                ++labels;
            }
            if (dump) {
                plan.trace = ++trace_id;
                std::cerr << "[SSAEdge] " << cfg.function->name << " id=" << plan.trace
                          << " from=" << b->name << " to=" << target->name << " arm="
                          << (e.kind == EdgeKind::Jump ? "jump" : e.kind == EdgeKind::True ? "true" : "false")
                          << " labels=" << !plan.label.empty() << " input=" << copies.size()
                          << " identities=" << plan.copies.identities << " cycles=" << plan.copies.cycles << '\n';
                for (std::size_t i = 0; i < copies.size(); ++i)
                    std::cerr << "  [" << i << "] " << copies[i].destination.ToString()
                              << " <- " << copies[i].source.ToString() << '\n';
                Assembly steps;
                EmitResolvedCopies(plan.copies, steps);
                WriteAssembly(steps, std::cerr);
            }
        }
    }
    if (dump || std::getenv("SYSY_DUMP_MEM2REG_STATS"))
        std::cerr << "[NativeSSA] " << cfg.function->name << " native=1 fallback=0 no_join="
                  << (params == 0) << " params=" << params << " param_spills=" << spilled
                  << " args=" << count << " copies=" << count << " identities=" << identities
                  << " needed=" << count - identities << " cycles=" << cycles << " breaks=" << cycles
                  << " temp_slots=0 phi_slots=0 edge_labels=" << labels << '\n';
}

void NativeSSA::EmitJump(Edge e, Assembly& code) const {
    EmitTransfer(plans_.at(e), code);
}

void NativeSSA::EmitBranch(Edge yes, Edge no, const std::string& cond, Assembly& code) const {
    const auto& t = plans_.at(yes);
    const auto& f = plans_.at(no);
    // 两个分支的选择都先于复制，条件寄存器可以安全地复用为目标。
    code.emplace_back(Op::Bnez, cond, t.label.empty() ? t.target : t.label);
    code.emplace_back(Op::J, f.label.empty() ? f.target : f.label);
    if (!f.label.empty())
        code.back().copy_id = f.trace;
    if (!t.label.empty())
        EmitTransfer(t, code);
    if (!f.label.empty())
        EmitTransfer(f, code);
}

void DumpFinalCopies(const Assembly& code, std::size_t trace_count, std::ostream& out) {
    struct Counts { std::size_t mv = 0, lw = 0, sw = 0, jump = 0; };
    std::vector<Counts> edges(trace_count + 1);
    for (const auto& i : code) {
        if (!i.copy_id)
            continue;
        auto& c = edges.at(i.copy_id);
        c.mv += i.op == Op::Mv;
        c.lw += i.op == Op::Lw;
        c.sw += i.op == Op::Sw;
        c.jump += i.op == Op::J;
    }
    for (std::size_t i = 1; i <= trace_count; ++i) {
        const auto& c = edges[i];
        out << "[SSAFinal] id=" << i << " mv=" << c.mv << " lw=" << c.lw
            << " sw=" << c.sw << " j=" << c.jump << '\n';
    }
}

} // namespace riscv_backend
