#include "ssa_legacy.hpp"

namespace {
using namespace ssa_test;

void Straight() {
    Program p(R"(
        fun @f(@n: i32): i32 {
        %e:
          %r = add @n, 1
          ret %r
        })");
    auto cfg = p.Last();
    auto b = cfg.blocks[0];
    auto inst = cfg.nodes.at(b).instructions[0];
    auto old = AnalyzeLiveness(cfg);
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    CompareLegacy(cfg, old, BuildLiveIntervals(cfg, old), live, ranges);
    Check(ranges.entries.at(b) == 1 && ranges.exits.at(b) == 6, "straight layout");
    const auto& n = Range(ranges, cfg.params[0]);
    const auto& r = Range(ranges, inst);
    Check(n.start == 0 && n.end == 2 && r.start == 3 && r.end == 4, "straight extents");
    auto single = AllocateLinearScan(ranges, 1);
    VerifySSAAllocation(cfg, live, ranges, single, AllocationMode::Ordinary);
    Check(single.locations.at(inst).reg == 0, "last-use reuse");
}

void Reordered() {
    Program p(R"(
        fun @f(@n: i32): i32 {
        %e: jump %d
        %d:
          %a = add @n, 1
          jump %u
        %u:
          %b = add %a, 1
          jump %m(%b, 0)
        %m(%x: i32, %dead: i32): ret %x
        })");
    auto cfg = p.Last();
    auto d = Find(cfg, "%d"), u = Find(cfg, "%u"), m = Find(cfg, "%m");
    cfg.blocks = {Find(cfg, "%e"), u, m, d};
    auto a = cfg.nodes.at(d).instructions[0];
    auto b = cfg.nodes.at(u).instructions[0];
    auto x = GetBlockParams(cfg, m).front(), dead = GetBlockParams(cfg, m).back();
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    Check(ranges.entries.at(u) == 5 && ranges.exits.at(u) == 10 &&
          ranges.entries.at(m) == 11 && ranges.entries.at(d) == 15, "layout");
    auto extent = [&](Value v, Position lo, Position hi) {
        const auto& r = Range(ranges, v);
        Check(r.start == lo && r.end == hi, "layout hull");
    };
    extent(a, 5, 20);
    extent(b, 7, 10);
    extent(x, 11, 12);
    extent(dead, 11, 11);
    Check(ranges.definitions.at(a) == 17 && ranges.definitions.at(dead) == 11, "definitions");
    Both(cfg, live, ranges);
    auto alloc = AllocateLinearScan(ranges);
    std::ostringstream out, again;
    DumpSSALiveIntervals(cfg, ranges, {}, out, &alloc);
    DumpSSALiveIntervals(cfg, BuildSSALiveIntervals(cfg, live), {}, again, &alloc);
    Check(out.str() == again.str() && out.str().find("DefinitionPosition: 11") != std::string::npos &&
          out.str().find("Location: s") != std::string::npos, "interval dump");
}

void Deep() {
    constexpr std::size_t depth = 12000;
    Program p("fun @f(@n: i32): i32 { %e: jump %exit %exit: ret @n }");
    std::vector<koopa_raw_basic_block_data_t> blocks(depth);
    auto cfg = p.Last();
    auto exit = cfg.blocks.back();
    cfg.blocks.pop_back();
    auto jump = cfg.nodes.at(cfg.blocks.front()).instructions.back();
    for (auto& b : blocks) {
        auto next = cfg.Clone(jump, {});
        jump->kind.data.jump.target = &b;
        cfg.blocks.push_back(&b);
        cfg.nodes[&b].instructions = {next};
        jump = next;
    }
    cfg.blocks.push_back(exit);
    RebuildEdges(cfg);
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    auto v = cfg.params[0];
    Check(ranges.intervals.size() == 1 && Range(ranges, v).end == 4 * (depth + 1) + 2, "deep span");
    for (Block b : cfg.blocks)
        Check(live.blocks.at(b).body_in == ValueSet{v}, "deep propagation");
    Both(cfg, live, ranges);
}

} // namespace

int main() {
    Straight();
    Reordered();
    Deep();
    std::cout << "SSA intervals: closed extents, reordered layout and 12002 blocks passed\n";
}
