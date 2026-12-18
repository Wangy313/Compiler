// 离线对照。用清空 SYSY_* 的环境运行 ssa_experiment INPUT.koopa NEW_OUTPUT_DIR。
// 每组保留 IR 和分配日志。C 组绝不调用消解或机器代码生成。
#include "ssa_legacy.hpp"
#include "analysis/dominance.hpp"
#include "analysis/verify.hpp"
#include "optimization/lower_block_args.hpp"
#include "optimization/mem2reg.hpp"
#include "optimization/pipeline.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>

namespace {
using namespace ssa_test;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

auto Elapsed(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
}

struct Stats {
    std::size_t insts = 0, alloc = 0, load = 0, store = 0, params = 0, args = 0;
    Position longest = 0, sum = 0;
    int peak = 0;
    std::size_t max_live = 0;

    Stats(const ControlFlowGraph& cfg, const SSALivenessResult& live, const LiveIntervalResult& ir) {
        std::map<Position, int> events;
        for (const auto& r : ir.intervals) {
            ++events[r.start];
            --events[r.end + 1];
            auto span = r.end - r.start + 1;
            longest = std::max(longest, span);
            sum += span;
        }
        int active = 0;
        for (const auto& event : events) {
            active += event.second;
            peak = std::max(peak, active);
        }
        auto sample = [&](const ValueSet& s) { max_live = std::max(max_live, s.size()); };
        for (Block b : cfg.blocks) {
            const auto& block = live.blocks.at(b);
            sample(block.live_in);
            sample(block.body_in);
            sample(block.live_out);
            params += block.params.size();
            for (Edge e : GetOutgoingEdges(cfg, b)) {
                sample(live.live_edge.at(e));
                args += GetEdgeArgs(e).size();
            }
            for (Value i : cfg.nodes.at(b).instructions) {
                ++insts;
                alloc += i->kind.tag == KOOPA_RVT_ALLOC;
                load += i->kind.tag == KOOPA_RVT_LOAD;
                store += i->kind.tag == KOOPA_RVT_STORE;
                sample(live.live_before.at(i));
                sample(live.live_after.at(i));
            }
        }
    }
};

void Edges(const ControlFlowGraph& cfg, const SSALiveIntervalResult& ranges, const ValueSet& across,
           const LinearScanResult& allocation, std::ostream& out) {
    auto dom = AnalyzeDominance(cfg);
    std::unordered_map<Value, std::string> names;
    for (const auto& r : ranges.intervals)
        names.emplace(r.value, r.name);
    auto name = [&](Value v) -> std::string {
        if (v->kind.tag == KOOPA_RVT_INTEGER)
            return std::to_string(v->kind.data.integer.value);
        if (IsSSATrackedValue(v))
            return names.at(v);
        return v->name ? v->name : "<address>";
    };
    auto loc = [&](Value v) -> std::string {
        if (!IsSSATrackedValue(v))
            return "materialize";
        auto l = allocation.locations.at(v);
        return l.IsSpilled() ? "spill" : allocation.registers.at(l.reg);
    };
    out << "source\tkind\ttarget\tbackedge\tcolumn\tsrc\tdst\tsrc_reg\tdst_reg"
           "\tsrc_across\tdst_across\texit_pos\tentry_pos\n";
    for (Block b : cfg.blocks) {
        for (Edge e : GetOutgoingEdges(cfg, b)) {
            Block target = GetEdgeTarget(e);
            auto args = GetEdgeArgs(e);
            auto kind = e.kind == EdgeKind::Jump ? "jump" : e.kind == EdgeKind::True ? "true" : "false";
            for (std::size_t i = 0; i < args.size(); ++i) {
                Value v = args[i], p = GetBlockParams(cfg, target).at(i);
                out << b->name << '\t' << kind << '\t' << target->name << '\t'
                    << dom.Dominates(target, b) << '\t' << i << '\t' << name(v) << '\t'
                    << name(p) << '\t' << loc(v) << '\t' << loc(p) << '\t' << across.count(v)
                    << '\t' << across.count(p) << '\t' << ranges.exits.at(b) << '\t'
                    << ranges.entries.at(target) << '\n';
            }
        }
    }
}

void Measure(const ControlFlowGraph& cfg, char group, const fs::path& dir, std::ostream& out) {
    const bool direct = group == 'C';
    auto snapshot = Snapshot(cfg);
    std::ofstream ir_dump(dir / "ir.txt");
    DumpIR(cfg, ir_dump);
    SSALivenessResult live;
    SSALiveIntervalResult ranges;
    LiveIntervalResult legacy;
    ValueSet across;
    auto start = Clock::now();
    long long analysis_ns;
    if (direct) {
        live = AnalyzeSSALiveness(cfg);
        ranges = BuildSSALiveIntervals(cfg, live);
        across = CollectSSALiveAcrossCalls(live);
        analysis_ns = Elapsed(start);
    } else {
        auto old = AnalyzeLiveness(cfg);
        legacy = BuildLiveIntervals(cfg, old);
        across = LegacyAcross(old);
        analysis_ns = Elapsed(start);
        // 计时之外，交叉验证旧区间及各程序点，用新编号再验旧分配结果。
        live = AnalyzeSSALiveness(cfg);
        ranges = BuildSSALiveIntervals(cfg, live);
        CompareLegacy(cfg, old, legacy, live, ranges);
    }
    const LiveIntervalResult& input = direct ? static_cast<const LiveIntervalResult&>(ranges) : legacy;
    Stats s(cfg, live, input);
    std::ofstream points(dir / "live.txt");
    DumpSSALiveness(cfg, live, points);
    for (bool mixed : {false, true}) {
        auto mode = mixed ? AllocationMode::Mixed : AllocationMode::Ordinary;
        std::string label = mixed ? "mixed" : "lsra";
        auto allocate = [&](const LiveIntervalResult& r) {
            return mixed ? AllocateMixedLinearScan(r, across) : AllocateLinearScan(r);
        };
        auto begin = Clock::now();
        auto allocation = allocate(input);
        auto alloc_ns = Elapsed(begin);
        VerifySSAAllocation(cfg, live, ranges, allocation, mode);
        auto again = allocate(ranges);
        VerifySSAAllocation(cfg, live, ranges, again, mode);
        std::ofstream dump(dir / (label + ".txt"));
        if (direct) {
            DumpSSALiveIntervals(cfg, ranges, across, dump, &allocation);
            std::ofstream edges(dir / (label + "-edges.tsv"));
            Edges(cfg, ranges, across, allocation, edges);
        } else {
            DumpLiveIntervals(cfg, legacy, dump);
            DumpLinearScan(legacy, allocation, dump);
        }
        std::size_t spills = 0, param_spills = 0, differences = 0;
        for (const auto& r : input.intervals) {
            auto loc = allocation.locations.at(r.value);
            differences += loc.reg != again.locations.at(r.value).reg;
            if (loc.IsSpilled()) {
                ++spills;
                param_spills += r.value->kind.tag == KOOPA_RVT_BLOCK_ARG_REF;
            }
        }
        Check(!direct || differences == 0, "nondeterministic direct allocation");
        auto count = input.intervals.size();
        out << cfg.function->name << ',' << group << ',' << label << ',' << cfg.blocks.size()
            << ',' << s.insts << ',' << s.alloc << ',' << s.load << ',' << s.store
            << ',' << count - cfg.params.size() - s.params << ',' << cfg.params.size()
            << ',' << s.params << ',' << s.args << ',' << count << ',' << s.longest << ',' << s.sum
            << ',' << std::setprecision(10) << (count ? double(s.sum) / count : 0)
            << ',' << s.peak << ',' << s.max_live << ',' << across.size() << ',' << spills
            << ',' << s.params - param_spills << ',' << param_spills << ',' << analysis_ns
            << ',' << alloc_ns << ',' << differences << '\n';
    }
    Check(snapshot == Snapshot(cfg), "analysis changed CFG");
}

} // namespace

int main(int argc, char** argv) try {
    Check(argc == 3, "usage: ssa_experiment INPUT.koopa NEW_OUTPUT_DIR");
    fs::path root(argv[2]);
    Check(fs::create_directory(root), "output already exists");
    std::ifstream in(argv[1]);
    Check(in.good(), "input missing");
    std::ostringstream text;
    text << in.rdbuf();
    Program program(text.str());
    optimization::Pipeline pipeline(true);
    std::ofstream out(root / "functions.csv");
    out << "function,group,mode,blocks,instructions,alloc,load,store,ordinary_values,function_params,"
           "block_params,edge_args,intervals,max_span,sum_span,avg_span,peak_overlap,max_live,"
           "across,spills,param_regs,param_spills,analysis_ns,allocation_ns,location_differences\n";
    int failures = 0;
    for (std::size_t i = 0; i < program.raw.funcs.len; ++i) {
        auto fn = static_cast<koopa_raw_function_t>(program.raw.funcs.buffer[i]);
        if (!fn->bbs.len)
            continue;
        for (char group : {'A', 'B', 'C'}) {
            auto dir = root / fn->name / std::string(1, group);
            fs::create_directories(dir);
            auto cfg = BuildCFG(fn);
            try {
                pipeline.RunIR(cfg, true);
                if (group != 'A') {
                    optimization::PromoteMemoryToRegister(cfg);
                    VerifySSA(cfg);
                }
                if (group == 'B') {
                    optimization::LowerBlockArguments(cfg);
                    VerifyLoweredCFG(cfg);
                }
                Measure(cfg, group, dir, out);
            } catch (const std::exception& e) {
                std::cerr << fn->name << ' ' << group << ' ' << e.what() << '\n';
                std::ofstream(dir / "error.txt") << e.what() << '\n';
                std::ofstream ir(dir / "failed-ir.txt");
                DumpIR(cfg, ir);
                ++failures;
            }
        }
    }
    return failures ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
