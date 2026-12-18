#include "ssa_test.hpp"

namespace {
using namespace ssa_test;

// 在自环上，每个源参数的旧值在出口仍然可用。物理位置循环本身合法。
void Cycle(std::size_t count) {
    std::ostringstream ir;
    ir << "fun @cycle(): i32 { %e: jump %loop(";
    for (std::size_t i = 0; i < count; ++i)
        ir << (i ? "," : "") << i + 1;
    ir << ") %loop(";
    for (std::size_t i = 0; i < count; ++i)
        ir << (i ? "," : "") << "%p" << i << ": i32";
    ir << "): br %p0, %loop(";
    for (std::size_t i = 0; i < count; ++i)
        ir << (i ? "," : "") << "%p" << ((i + 1) % count);
    ir << "), %exit %exit: ret %p0 }";
    Program program(ir.str());
    auto cfg = program.Last();
    auto b = Find(cfg, "%loop");
    const auto& params = GetBlockParams(cfg, b);
    auto edge = GetOutgoingEdges(cfg, b)[0];
    auto args = GetEdgeArgs(edge);
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    Check(live.blocks.at(b).live_in.empty() && live.blocks.at(b).body_in.size() == count &&
          live.live_edge.at(edge) == ValueSet(params.begin(), params.end()), "self-edge old values");
    Both(cfg, live, ranges);
    for (const auto& a : {AllocateMixedLinearScan(ranges, {}), AllocateLinearScan(ranges)}) {
        for (std::size_t i = 0; i < count; ++i) {
            auto reg = a.locations.at(args[i]).reg;
            Check(reg >= 0 && reg == a.locations.at(params[(i + 1) % count]).reg, "rotation");
            auto ret = cfg.nodes.at(Find(cfg, "%exit")).instructions.back();
            Position last = i == 0 ? ranges.positions.at(ret).use : ranges.exits.at(b);
            Check(Range(ranges, params[i]).end == last, "edge read position");
        }
    }
}

void Pressure() {
    constexpr int width = 24;
    std::ostringstream ir;
    ir << "fun @recursive(";
    for (int i = 0; i < width; ++i)
        ir << (i ? "," : "") << "@n" << i << ": i32";
    ir << "): i32 { %e: br @n0, %body(";
    for (int i = 0; i < width; ++i)
        ir << (i ? "," : "") << "@n" << i;
    ir << "), %exit %body(";
    for (int i = 0; i < width; ++i)
        ir << (i ? "," : "") << "%p" << i << ": i32";
    ir << "): %t = add %p0, 1\n %r = call @recursive(";
    for (int i = 0; i < width; ++i)
        ir << (i ? "," : "") << "%p" << i;
    ir << ")\n %s0 = add %t, %r\n";
    for (int i = 0; i < width; ++i)
        ir << "%s" << i + 1 << " = add %s" << i << ", %p" << i << '\n';
    ir << "ret %s" << width << "\n%exit: ret 0 }";
    Program p(ir.str());
    auto cfg = p.Last();
    auto before = Snapshot(cfg);
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    auto across = CollectSSALiveAcrossCalls(live);
    auto& node = cfg.nodes.at(Find(cfg, "%body"));
    Check(across.size() == width + 1 && across.count(node.instructions[0]) &&
          !across.count(node.instructions[1]), "high-pressure call");
    Both(cfg, live, ranges);
    for (const auto& a : {AllocateLinearScan(ranges), AllocateMixedLinearScan(ranges, across)}) {
        std::size_t spilled = 0;
        for (Value v : node.params) {
            auto loc = a.locations.at(v);
            Check(across.count(v) && (loc.IsSpilled() || a.registers.at(loc.reg)[0] == 's'),
                  "cross-call pool");
            spilled += loc.IsSpilled();
        }
        Check(spilled >= width - 12, "too few simultaneous spills");
    }
    Check(Snapshot(cfg) == before, "allocation changed CFG");
}

void Negative() {
    Program p(R"(
        decl @f(): i32
        fun @test(@n: i32): i32 {
        %e: jump %b(1, 2)
        %b(%x: i32, %dead: i32):
          %r = call @f()
          %a = add @n, %x
          %z = add %a, %r
          ret %z
        })");
    auto cfg = p.Last();
    auto& node = cfg.nodes.at(cfg.blocks[1]);
    auto x = node.params.front(), dead = node.params.back(), n = cfg.params.front();
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    auto valid = AllocateMixedLinearScan(ranges, CollectSSALiveAcrossCalls(live));
    auto verify = [&](const auto& alloc) {
        VerifySSAAllocation(cfg, live, ranges, alloc, AllocationMode::Mixed);
    };
    verify(valid);
    Check(live.blocks.at(cfg.blocks[1]).live_in == ValueSet{n} &&
          live.blocks.at(cfg.blocks[1]).body_in == ValueSet{n, x}, "entry liveness");
    auto reject = [&](auto change, const char* message) {
        auto bad = valid;
        change(bad);
        Reject([&] { verify(bad); }, message);
    };
    reject([&](auto& a) { a.locations.erase(dead); }, "missing location");
    reject([&](auto& a) { a.locations.at(dead).reg = -2; }, "invalid location");
    reject([&](auto& a) { a.locations.at(x).reg = 16; }, "invalid location");
    reject([&](auto& a) { a.registers[0] = "a0"; }, "pool");
    reject([&](auto& a) { a.locations.at(x).reg = 3; }, "caller-saved");
    for (auto v : {x, n})
        reject([&](auto& a) { a.locations.at(dead) = a.locations.at(v); }, "simultaneous");
    for (auto& r : ranges.intervals)
        if (r.value == x)
            --r.end;
    Reject([&] { verify(valid); }, "misses program point");

    // 人为延长区间，制造仅在保守连续表示中相交的闭端点。
    Program plain("fun @p(@n: i32): i32 { %e: %r = add @n, 1 ret %r }");
    auto g = plain.Last();
    auto l = AnalyzeSSALiveness(g);
    auto r = BuildSSALiveIntervals(g, l);
    auto one = AllocateLinearScan(r, 1);
    r.intervals[0].end = r.intervals[1].start;
    Reject([&] { VerifySSAAllocation(g, l, r, one, AllocationMode::Ordinary); }, "overlapping");
}

} // namespace

int main() {
    for (std::size_t count : {1, 2, 3})
        Cycle(count);
    Pressure();
    Negative();
    std::cout << "SSA allocation: cycles, pressure, ABI and rejection tests passed\n";
}
