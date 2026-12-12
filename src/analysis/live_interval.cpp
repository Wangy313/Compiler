#include "live_interval.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace analysis {

LiveIntervalResult BuildLiveIntervals(const ControlFlowGraph& cfg, const LivenessResult& liveness) {

    LiveIntervalResult result;

    // Value -> intervals 中的下标
    std::unordered_map<koopa_raw_value_t, std::size_t> index;

    // 登记一个 SSA Value (lambda函数)
    auto record = [&](koopa_raw_value_t value, Position pos) {
        if (!IsTrackedValue(value)) {
            return;
        }
        const auto id = result.intervals.size();
        if (!index.emplace(value, id).second) {
            throw std::logic_error("LiveInterval: duplicate definition");
        }
        std::string name = value->name ? value->name : "v#" + std::to_string(id);
        result.intervals.push_back({value, pos, pos, std::move(name)});
    };

    // 函数参数统一在位置 0 定义
    for (size_t i = 0; i < cfg.function->params.len; ++i) {
        auto param = reinterpret_cast<koopa_raw_value_t>(cfg.function->params.buffer[i]);
        record(param, 0);
    }

    // 对整个函数的指令进行统一编号
    Position pos = 2;

    for (auto bb : cfg.blocks) {
        for (size_t i = 0; i < bb->insts.len; ++i) {
            auto inst = reinterpret_cast<koopa_raw_value_t>(bb->insts.buffer[i]);
            result.positions.emplace(inst, InstructionPosition{pos, pos + 1});
            // 初始区间为 [def, def]
            record(inst, pos + 1);
            pos += 2;
        }
    }

    // 扩展指定 Value 的活跃区间
    auto extend = [&](koopa_raw_value_t value, Position pos) {
        if (!IsTrackedValue(value)) {
            return;
        }
        auto& interval = result.intervals.at(index.at(value));
        interval.start = std::min(interval.start, pos);
        interval.end = std::max(interval.end, pos);
    };

    // 再次遍历所有基本块
    for (auto bb : cfg.blocks) {
        for (size_t i = 0; i < bb->insts.len; ++i) {
            auto inst = reinterpret_cast<koopa_raw_value_t>(bb->insts.buffer[i]);
            const auto& p = result.positions.at(inst);
            // 处理当前指令读取的操作数
            for (auto operand : GetOperands(inst)) {
                extend(operand, p.use);
            }
            // 处理当前指令执行后仍然活跃的值
            for (auto value : liveness.live_after.at(inst)) {
                extend(value, p.def);
                // 当前指令产生的结果
                // 在定义之前尚不存在
                if (value != inst) {
                    extend(value, p.use);
                }
            }
        }
    }

    // 起点终点升序排列
    std::stable_sort(result.intervals.begin(), result.intervals.end(),
                     [](const LiveInterval& a, const LiveInterval& b) {
                         if (a.start != b.start) {
                             return a.start < b.start;
                         }
                         return a.end < b.end;
                     });
    return result;
}

// 打印活跃区间
void DumpLiveIntervals(const ControlFlowGraph& cfg, const LiveIntervalResult& result,
                       std::ostream& out) {
    out << "LiveIntervals: " << (cfg.function->name ? cfg.function->name : "<unnamed>") << '\n';
    for (auto bb : cfg.blocks) {
        out << "BasicBlock: " << (bb->name ? bb->name : "<unnamed>") << '\n';
        for (std::size_t i = 0; i < bb->insts.len; ++i) {
            auto inst = reinterpret_cast<koopa_raw_value_t>(bb->insts.buffer[i]);
            const auto& p = result.positions.at(inst);
            out << "  I" << i << " use=" << p.use << " def=" << p.def << '\n';
        }
    }
    out << "Intervals (inclusive):\n";
    for (const auto& interval : result.intervals)
        out << "  " << interval.name << " [" << interval.start << ", " << interval.end << "]\n";
}

} // namespace analysis