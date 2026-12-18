#include "ssa_live_interval.hpp"
#include "backend/linear_scan.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>

namespace analysis {

SSALiveIntervalResult BuildSSALiveIntervals(const ControlFlowGraph& cfg,
                                             const SSALivenessResult& live) {
    SSALiveIntervalResult result;
    std::unordered_map<koopa_raw_value_t, std::size_t> indices;
    auto define = [&](koopa_raw_value_t v, Position pos) {
        if (!IsSSATrackedValue(v))
            return;
        if (!result.definitions.emplace(v, pos).second)
            throw std::logic_error("SSA interval: duplicate definition");
        auto index = result.intervals.size();
        indices.emplace(v, index);
        result.intervals.push_back({v, pos, pos, v->name ? v->name : "v#" + std::to_string(index)});
    };
    for (auto p : cfg.params)
        define(p, 0);
    Position next = 1;
    for (auto b : cfg.blocks) {
        result.entries.emplace(b, next);
        // 无用户的参数也占用入口位置，不能覆盖同批目标或穿过入口的值。
        for (auto p : GetBlockParams(cfg, b))
            define(p, next);
        ++next;
        for (auto inst : cfg.nodes.at(b).instructions) {
            result.positions.emplace(inst, InstructionPosition{next, next + 1});
            define(inst, next + 1);
            next += 2;
        }
        result.exits.emplace(b, next++);
    }

    // 布局可能使使用点排在定义点以前。所有定义登记完再向两端扩展。
    auto cover = [&](const ValueSet& values, Position pos) {
        for (auto v : values) {
            auto& interval = result.intervals.at(indices.at(v));
            interval.start = std::min(interval.start, pos);
            interval.end = std::max(interval.end, pos);
        }
    };
    for (auto b : cfg.blocks) {
        const auto& block = live.blocks.at(b);
        cover(block.body_in, result.entries.at(b)); // 包含 LiveIn
        for (auto inst : cfg.nodes.at(b).instructions) {
            auto pos = result.positions.at(inst);
            cover(live.live_before.at(inst), pos.use);
            cover(live.live_after.at(inst), pos.def);
        }
        cover(block.live_out, result.exits.at(b)); // 各臂 LiveEdge 的并集
    }
    std::stable_sort(result.intervals.begin(), result.intervals.end(),
                     [](const LiveInterval& a, const LiveInterval& b) {
                         return a.start == b.start ? a.end < b.end : a.start < b.start;
                     });
    return result;
}

void DumpSSALiveIntervals(const ControlFlowGraph& cfg, const SSALiveIntervalResult& ranges,
                          const ValueSet& across, std::ostream& out,
                          const riscv_backend::LinearScanResult* allocation) {
    out << "========== SSA Live Intervals ==========\n";
    for (auto bb : cfg.blocks)
        out << "Block: " << (bb->name ? bb->name : "<unnamed>") << " Entry: "
            << ranges.entries.at(bb) << " Exit: " << ranges.exits.at(bb) << '\n';
    for (const auto& range : ranges.intervals) {
        auto v = range.value;
        auto tag = v->kind.tag;
        out << range.name << ":\n  DefKind: "
            << (tag == KOOPA_RVT_BLOCK_ARG_REF ? "BlockParameter" :
                tag == KOOPA_RVT_FUNC_ARG_REF ? "FunctionParameter" : "Instruction")
            << "\n  DefinitionPosition: " << ranges.definitions.at(v)
            << "\n  Interval: [" << range.start << ", " << range.end << "]"
            << "\n  LiveAcrossCalls: " << (across.count(v) ? "yes" : "no");
        if (allocation) {
            auto loc = allocation->locations.at(v);
            out << "\n  Location: " << (loc.IsSpilled() ? "spill" : allocation->registers.at(loc.reg));
        }
        out << '\n';
    }
}

} // namespace analysis
