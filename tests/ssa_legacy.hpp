#pragma once

#include "ssa_test.hpp"

namespace ssa_test {

// 与 riscv.cpp 的内部 CollectLiveAcrossCalls 同口径，直接从旧分析计算。
inline ValueSet LegacyAcross(const LivenessResult& live) {
    ValueSet result;
    for (const auto& [inst, after] : live.live_after)
        if (inst->kind.tag == KOOPA_RVT_CALL)
            for (Value v : after)
                if (inst != v)
                    result.insert(v);
    return result;
}

// 仅用于无参 CFG。将新入口映射到第一条指令的 use，出口映射到末条 def。
// 若两者闭区间端点相等，则旧区间在全部旧程序点上的覆盖与新分析完全一致。
inline void CompareLegacy(const ControlFlowGraph& cfg, const LivenessResult& old,
                          const LiveIntervalResult& intervals, const SSALivenessResult& live,
                          const SSALiveIntervalResult& ranges) {
    RequireNoBlockArguments(cfg);
    Check(CollectSSALiveAcrossCalls(live) == LegacyAcross(old), "legacy call mismatch");
    std::unordered_map<Position, Position> project{{0, 0}};
    for (Block b : cfg.blocks) {
        auto& block = live.blocks.at(b);
        Check(block.live_in == old.blocks.at(b).live_in && block.body_in == block.live_in &&
                  block.live_out == old.blocks.at(b).live_out, "legacy block mismatch");
        const auto& insts = cfg.nodes.at(b).instructions;
        project[ranges.entries.at(b)] = intervals.positions.at(insts.front()).use;
        project[ranges.exits.at(b)] = intervals.positions.at(insts.back()).def;
        auto previous = &old.blocks.at(b).live_in;
        for (Value v : insts) {
            Check(*previous == live.live_before.at(v), "legacy before mismatch");
            previous = &old.live_after.at(v);
            Check(*previous == live.live_after.at(v), "legacy after mismatch");
            auto ip = ranges.positions.at(v);
            project[ip.use] = intervals.positions.at(v).use;
            project[ip.def] = intervals.positions.at(v).def;
        }
    }
    Check(intervals.intervals.size() == ranges.intervals.size(), "legacy count mismatch");
    std::unordered_map<Value, const LiveInterval*> index;
    for (const auto& r : intervals.intervals)
        index.emplace(r.value, &r);
    for (const auto& r : ranges.intervals) {
        const auto& was = *index.at(r.value);
        Check(project.at(r.start) == was.start && project.at(r.end) == was.end,
              "legacy interval coverage mismatch");
    }
}

} // namespace ssa_test
