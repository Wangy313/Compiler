#include "pipeline.hpp"
#include "../analysis/ir_dump.hpp"
#include "../analysis/verify.hpp"
#include "constant_propagation.hpp"
#include "dce.hpp"
#include "inline.hpp"
#include "loops.hpp"
#include "lower_block_args.hpp"
#include "mem2reg.hpp"
#include "peephole.hpp"
#include "schedule.hpp"
#include "simplify_cfg.hpp"

#include <cstdlib>
#include <iostream>
#include <iomanip>

namespace optimization {
namespace {

std::size_t CountIR(const analysis::ControlFlowGraph& cfg) {
    std::size_t count = 0;
    for (auto bb : cfg.blocks)
        count += cfg.nodes.at(bb).instructions.size();
    return count;
}

std::size_t CountAssembly(const riscv_backend::Assembly& code) {
    return code.size(); // 包括标签和伪指令
}

void DumpStage(const analysis::ControlFlowGraph& cfg, const char* stage) {
    std::cerr << "[DumpIR] " << stage << '\n';
    analysis::DumpIR(cfg, std::cerr);
}

// 原生后端直接消费提升结果，旧后端在这里消解。两种结果均不再进入旧 Pass。
void RunSSAOptimization(analysis::ControlFlowGraph& cfg, const char* skip, std::ostream* log,
                        bool dump, bool stats, bool native) {
    if (skip && !stats)
        return;

    const auto name = cfg.function->name;
    const auto before = log || stats ? CountIR(cfg) : 0;
    Mem2RegStats mem;
    SSALoweringStats lower;
    bool changed = false;
    if (!skip) {
        analysis::VerifySSA(cfg);
        if (dump)
            DumpStage(cfg, "before Mem2Reg");
        changed = PromoteMemoryToRegister(cfg, mem);
        analysis::VerifySSA(cfg);
        const auto middle = log ? CountIR(cfg) : 0;
        if (log)
            *log << "[Pass] " << name << " Mem2Reg " << (changed ? "changed" : "unchanged")
                 << " " << before << " -> " << middle << '\n';
        if (dump)
            DumpStage(cfg, "after Mem2Reg");

        if (!native) {
            // 即使没有可提升的槽也执行合法化与最终检查。异常直接终止本次编译。
            const bool lowered = LowerBlockArguments(cfg, &lower);
            analysis::VerifyLoweredCFG(cfg); // 包含 RequireNoBlockArguments
            if (log)
                *log << "[Pass] " << name << " LowerBlockArguments "
                     << (lowered ? "changed" : "unchanged") << " " << middle << " -> "
                     << CountIR(cfg) << '\n';
            if (dump)
                DumpStage(cfg, "after LowerBlockArguments");
        }
    }

    if (stats) {
        std::size_t params = 0, args = 0;
        for (auto bb : cfg.blocks) {
            params += analysis::GetBlockParams(cfg, bb).size();
            for (auto edge : analysis::GetOutgoingEdges(cfg, bb))
                args += analysis::GetEdgeArgs(edge).size();
        }
        const auto after = CountIR(cfg);
        std::cerr << "[Mem2RegStats] " << name << " executed=" << (skip ? 0 : 1)
                  << " changed=" << changed << " reason=" << std::quoted(skip ? skip : mem.skip_reason.c_str())
                  << " removed_allocs=" << mem.removed_allocs << " removed_loads=" << mem.removed_loads
                  << " removed_stores=" << mem.removed_stores
                  << " inserted_block_params=" << mem.inserted_block_params
                  << " inserted_edge_args=" << mem.inserted_edge_args
                  << " removed_block_params=" << lower.removed_block_params
                  << " removed_edge_args=" << lower.removed_edge_args
                  << " inserted_allocs=" << lower.inserted_allocs
                  << " inserted_loads=" << lower.inserted_loads
                  << " inserted_stores=" << lower.inserted_stores
                  << " split_edges=" << lower.split_edges << " inserted_blocks=" << lower.inserted_blocks
                  << " ir_before=" << before << " ir_after=" << after
                  << " ir_delta=" << static_cast<std::ptrdiff_t>(after) - static_cast<std::ptrdiff_t>(before)
                  << " final_block_params=" << params << " final_edge_args=" << args << '\n';
    }
}

} // namespace

Pipeline::Pipeline(bool perf)
    : ir_(CountIR), transforms_(CountIR), riscv_(CountAssembly),
      log_(std::getenv("SYSY_DUMP_PASSES") ? &std::cerr : nullptr),
      native_requested_(perf && !std::getenv("SYSY_DISABLE_PASSES") &&
                        std::getenv("SYSY_ENABLE_NATIVE_SSA")),
      optimize_isel_(perf && !std::getenv("SYSY_DISABLE_ISEL")),
      reduce_divrem_(optimize_isel_ && !std::getenv("SYSY_DISABLE_DIVREM")) {
    const bool enabled = perf && !std::getenv("SYSY_DISABLE_PASSES");
    if (!perf)
        mem2reg_skip_ = "Requires -perf";
    else if (!enabled)
        mem2reg_skip_ = "Passes disabled";
    else if (!std::getenv("SYSY_ENABLE_MEM2REG"))
        mem2reg_skip_ = "Mem2Reg disabled";
    ir_.Add("ConstProp", PropagateConstants, enabled && !std::getenv("SYSY_DISABLE_CONST_PROP"));
    ir_.Add("SimplifyCFG", SimplifyCFG, enabled && !std::getenv("SYSY_DISABLE_SIMPLIFY_CFG"));
    ir_.Add("DCE", EliminateDeadCode, enabled && !std::getenv("SYSY_DISABLE_DCE"));
    transforms_.Add("Inline", InlineSmallFunctions, enabled && !std::getenv("SYSY_DISABLE_INLINE"));
    transforms_.Add("Unroll", UnrollSmallLoops, enabled && !std::getenv("SYSY_DISABLE_UNROLL"));
    transforms_.Add("IndVar", ReduceInductionVariables, enabled && !std::getenv("SYSY_DISABLE_INDVAR"));
    transforms_.Add("LICM", HoistLoopInvariants, enabled && !std::getenv("SYSY_DISABLE_LICM"));
    riscv_.Add("Peephole", OptimizePeephole, enabled && !std::getenv("SYSY_DISABLE_PEEPHOLE"));
    riscv_.Add("Schedule", ScheduleInstructions, enabled && !std::getenv("SYSY_DISABLE_SCHEDULE"));
    if (log_) {
        *log_ << "[CodeGen] ISEL " << (optimize_isel_ ? "enabled" : "disabled") << '\n';
        *log_ << "[CodeGen] DivRem " << (reduce_divrem_ ? "enabled" : "disabled") << '\n';
    }
}

BackendPath Pipeline::RunIR(analysis::ControlFlowGraph& cfg, bool external_transform) const {
    // -riscv 可能跳过活跃性分析，两种模式都要在旧 Pass 和后端之前拒绝带参 CFG。
    analysis::RequireNoBlockArguments(cfg);
    const bool native = native_requested_ && !external_transform;
    if (native && (mem2reg_skip_ || !std::getenv("SYSY_USE_LSRA")))
        throw std::invalid_argument("Native SSA requires SYSY_ENABLE_MEM2REG and SYSY_USE_LSRA");
    const bool verify = std::getenv("SYSY_VERIFY_IR");
    const bool dump = std::getenv("SYSY_DUMP_IR");
    const char* skip = external_transform ? "External transform" : mem2reg_skip_;
    auto inspect = [&](const char* stage) {
        if (verify) {
            try {
                auto result = analysis::VerifyLoweredCFG(cfg);
                for (auto bb : result.unreachable)
                    std::cerr << "[VerifyIR] " << stage << ' ' << cfg.function->name
                              << " unreachable " << bb->name << " (no cross-block dominance check)\n";
            } catch (const std::exception& e) {
                std::cerr << "[VerifyIR] " << stage << ' ' << cfg.function->name << ": " << e.what() << '\n';
                throw;
            }
        }
        if (dump && skip)
            DumpStage(cfg, stage);
    };
    inspect("before");
    // 每次变化都减少指令、条件分支、基本块或形参数量。新一轮可利用上一轮剪枝的结果。
    ir_.RunUntilStable(cfg, log_, cfg.function->name);
    // 内联、展开及递推量变换可能增加指令，只执行一次，再清理新产生的常量和死代码。
    if (transforms_.Run(cfg, log_, cfg.function->name))
        ir_.RunUntilStable(cfg, log_, cfg.function->name);
    if (skip)
        inspect("after");
    if (native && !analysis::VerifySSA(cfg).unreachable.empty())
        throw std::invalid_argument("Native SSA: unreachable blocks before promotion");
    RunSSAOptimization(cfg, skip, log_, dump, std::getenv("SYSY_DUMP_MEM2REG_STATS"), native);
    return native ? BackendPath::NativeSSA : BackendPath::Legacy;
}

void Pipeline::RunRiscv(riscv_backend::Assembly& code) const {
    riscv_.Run(code, log_, "RISC-V");
}

} // namespace optimization
