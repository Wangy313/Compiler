#include "allocation_verify.hpp"
#include "backend/linear_scan.hpp"

#include <algorithm>
#include <stdexcept>

namespace analysis {
namespace {

using Value = koopa_raw_value_t;

void Check(bool ok, const char* reason) {
    if (!ok)
        throw std::logic_error(std::string("SSA allocation: ") + reason);
}

} // namespace

void VerifySSAAllocation(const ControlFlowGraph& cfg, const SSALivenessResult& live,
                         const SSALiveIntervalResult& ranges,
                         const riscv_backend::LinearScanResult& allocation, AllocationMode mode) {
    const auto& pool = allocation.registers;
    bool mixed = mode == AllocationMode::Mixed;
    Check(mixed ? pool.size() == 16 : !pool.empty() && pool.size() <= 12, "bad register count");
    for (std::size_t i = 0; i < pool.size(); ++i) {
        auto expected = mixed && i < 4 ? "t" + std::to_string(3 + i)
                                       : "s" + std::to_string(i - (mixed ? 4 : 0));
        Check(pool[i] == expected, "invalid register pool");
    }

    std::unordered_map<Value, const LiveInterval*> index;
    std::vector<std::vector<const LiveInterval*>> by_reg(pool.size());
    const auto& locations = allocation.locations;
    for (const auto& r : ranges.intervals) {
        Check(r.start <= r.end && index.emplace(r.value, &r).second, "invalid or duplicate interval");
        Check(locations.count(r.value), "missing location");
        auto loc = locations.at(r.value);
        if (loc.IsSpilled())
            continue;
        Check(loc.reg >= 0 && static_cast<std::size_t>(loc.reg) < pool.size(), "invalid location");
        by_reg[loc.reg].push_back(&r);
    }
    Check(locations.size() == index.size(), "extra location");

    // 独立于区间重叠扫描，逐点核对活跃值、实际操作数和写入目标。
    // 使用点和定义点分开，允许最后一次读取后立刻复用寄存器。
    std::vector<Value> owners(pool.size());
    auto point = [&](Position pos) {
        std::fill(owners.begin(), owners.end(), nullptr);
        return [&, pos](Value v) {
            Check(index.count(v), "no interval for live value");
            const auto& r = *index.at(v);
            Check(r.start <= pos && pos <= r.end, "interval misses program point");
            auto loc = locations.at(v);
            if (!loc.IsSpilled()) {
                auto& owner = owners[loc.reg];
                Check(!owner || owner == v, "simultaneous values share a register");
                owner = v;
            }
        };
    };
    std::size_t definitions = 0;
    auto check_def = [&](Value v, Position pos) {
        ++definitions;
        Check(ranges.definitions.at(v) == pos, "wrong definition position");
    };
    auto start = point(0);
    for (Value p : cfg.params) {
        check_def(p, 0);
        start(p);
    }
    Position next = 1;
    for (auto b : cfg.blocks) {
        const auto& block = live.blocks.at(b);
        Check(ranges.entries.at(b) == next, "wrong entry position");
        auto entry = point(next);
        for (Value p : GetBlockParams(cfg, b)) {
            check_def(p, next);
            entry(p);
        }
        for (Value v : block.live_in)
            entry(v);
        for (Value v : block.body_in)
            entry(v);
        ++next;
        for (Value inst : cfg.nodes.at(b).instructions) {
            auto pos = ranges.positions.at(inst);
            Check(pos.use == next && pos.def == next + 1, "wrong instruction positions");
            next += 2;
            auto read = point(pos.use);
            for (Value v : live.live_before.at(inst))
                read(v);
            // 边实参在出口读取，同时也必须活跃至终结指令。
            for (Value v : GetAllOperands(inst))
                if (IsSSATrackedValue(v))
                    read(v);
            auto write = point(pos.def);
            if (IsSSATrackedValue(inst)) {
                check_def(inst, pos.def);
                write(inst);
            }
            for (Value v : live.live_after.at(inst)) {
                write(v);
                if (mixed && inst->kind.tag == KOOPA_RVT_CALL && inst != v) {
                    auto loc = locations.at(v);
                    Check(loc.IsSpilled() || loc.reg >= 4, "caller-saved value crosses call");
                }
            }
        }
        Check(ranges.exits.at(b) == next, "wrong exit position");
        auto exit = point(next++);
        for (Value v : block.live_out)
            exit(v);
        for (Edge e : GetOutgoingEdges(cfg, b)) {
            for (Value v : live.live_edge.at(e))
                exit(v);
            for (Value v : GetEdgeArgs(e)) {
                auto tag = v->kind.tag;
                if (tag != KOOPA_RVT_INTEGER && tag != KOOPA_RVT_GLOBAL_ALLOC && tag != KOOPA_RVT_ALLOC)
                    exit(v);
            }
        }
    }
    Check(index.size() == definitions && ranges.definitions.size() == definitions,
          "unexpected definition count");

    std::vector<std::string> used;
    for (std::size_t i = 0; i < by_reg.size(); ++i) {
        auto& assigned = by_reg[i];
        if (assigned.empty())
            continue;
        used.push_back(pool[i]);
        std::sort(assigned.begin(), assigned.end(),
                  [](auto a, auto b) { return a->start < b->start; });
        for (std::size_t j = 1; j < assigned.size(); ++j)
            Check(assigned[j - 1]->end < assigned[j]->start, "overlapping closed intervals");
    }
    Check(used == allocation.used_regs, "inconsistent used registers");
}

} // namespace analysis
