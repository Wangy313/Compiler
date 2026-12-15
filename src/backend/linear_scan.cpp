#include "linear_scan.hpp"

#include <algorithm>
#include <ostream>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace riscv_backend {

// 当前尚未过期的活跃区间
struct ActiveInterval {
    const analysis::LiveInterval* interval; // 指向这个变量在之前阶段算出来的生命周期区间
    int reg;                                // 分配的物理寄存器编号
};

// 清理过期变量
static void ExpireOldIntervals(analysis::Position start, std::vector<ActiveInterval>& active,
                               std::vector<bool>& free_regs) {
    auto it = active.begin();

    while (it != active.end()) {
        if (it->interval->end < start) {
            // 释放物理寄存器
            free_regs[it->reg] = true;
            // 从 Active 集合中删除
            it = active.erase(it);
        } else {
            ++it;
        }
    }
}

// 查找空闲寄存器
static int FindFreeReg(const std::vector<bool>& free_regs) {
    for (std::size_t i = 0; i < free_regs.size(); ++i) {
        if (free_regs[i]) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// 溢出策略 - 选择结束位置最远的 Value
static void SpillAtInterval(const analysis::LiveInterval& current,
                            std::vector<ActiveInterval>& active, LinearScanResult& result) {

    // 找到结束位置最远的活跃区间
    auto victim = std::max_element(active.begin(), active.end(),
                                   [](const ActiveInterval& a, const ActiveInterval& b) {
                                       return a.interval->end < b.interval->end;
                                   });
    if (victim == active.end()) {
        throw std::logic_error("LinearScan: empty active set");
    }
    if (victim->interval->end > current.end) {
        // 旧区间需要占用寄存器更长时间
        // 将旧区间整体分配到栈上
        int reg = victim->reg;
        result.locations.at(victim->interval->value).reg = -1;
        // 将寄存器分配给当前区间
        result.locations.at(current.value).reg = reg;
        *victim = ActiveInterval{&current, reg};
    } else {
        // 当前区间结束得更晚
        // 当前区间直接分配到栈上
        result.locations.at(current.value).reg = -1;
    }
}

// 线性扫描分配
LinearScanResult AllocateLinearScan(const analysis::LiveIntervalResult& intervals,
                                    std::size_t reg_count) {

    if (reg_count == 0 || reg_count > 12) {
        throw std::invalid_argument("LinearScan: invalid register count");
    }

    LinearScanResult result;

    // 1. 初始化寄存器池
    for (std::size_t i = 0; i < reg_count; ++i) {
        result.registers.push_back("s" + std::to_string(i));
    }

    // true 表示寄存器空闲
    std::vector<bool> free_regs(reg_count, true);
    // 当前活跃区间
    std::vector<ActiveInterval> active;

    // 2. 初始化所有 Value 的分配位置
    std::vector<const analysis::LiveInterval*> ordered;

    for (const auto& interval : intervals.intervals) {
        if (interval.start > interval.end) {
            throw std::logic_error("LinearScan: invalid interval");
        }
        if (!result.locations.emplace(interval.value, ValueLocation{}).second) {
            throw std::logic_error("LinearScan: duplicate value");
        }
        ordered.push_back(&interval);
    }

    // 3. 按照起始位置排序
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) {
        if (a->start != b->start) {
            return a->start < b->start;
        }
        return a->end < b->end;
    });

    // 4. 顺序扫描所有活跃区间
    for (const auto* interval : ordered) {
        const auto& current = *interval;
        // 释放已经结束的区间
        ExpireOldIntervals(current.start, active, free_regs);
        // 查找空闲寄存器
        int reg = FindFreeReg(free_regs);
        if (reg != -1) {
            free_regs[reg] = false;
            result.locations.at(current.value).reg = reg;
            active.push_back({&current, reg});
        } else {
            // 寄存器不足
            SpillAtInterval(current, active, result);
        }
    }

    // 5. 统计最终分配方案使用的寄存器
    std::vector<bool> used(reg_count, false);

    for (const auto& entry : result.locations) {
        const auto& loc = entry.second;
        if (!loc.IsSpilled()) {
            used[loc.reg] = true;
        }
    }

    for (std::size_t i = 0; i < reg_count; ++i) {
        if (used[i]) {
            result.used_regs.push_back(result.registers[i]);
        }
    }

    return result;
}

LinearScanResult
AllocateMixedLinearScan(const analysis::LiveIntervalResult& intervals,
                        const std::unordered_set<koopa_raw_value_t>& live_across_calls) {

    LinearScanResult result;

    // 1. 初始化混合寄存器池
    result.registers = {"t3", "t4", "t5", "t6", "s0", "s1", "s2",  "s3",
                        "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11"};

    constexpr int caller_count = 4;

    const int reg_count = static_cast<int>(result.registers.size());

    struct ActiveInterval {
        const analysis::LiveInterval* interval;
        int reg;
    };

    std::vector<ActiveInterval> active;
    std::vector<bool> occupied(reg_count, false);

    // 2. 初始化活跃区间
    std::vector<const analysis::LiveInterval*> ordered;

    for (const auto& interval : intervals.intervals) {
        ordered.push_back(&interval);
        // 默认分配到栈
        result.locations[interval.value].reg = -1;
    }

    // 按照区间开始位置排序
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) {
        if (a->start != b->start) {
            return a->start < b->start;
        }
        return a->end < b->end;
    });

    // 3. 判断寄存器是否满足分配约束
    auto is_allowed = [&](koopa_raw_value_t value, int reg) {
        bool crosses_call = live_across_calls.count(value) != 0;
        // 跨调用 Value 不能使用 Caller-saved
        if (crosses_call && reg < caller_count) {
            return false;
        }
        return true;
    };

    // 4. 线性扫描
    for (const auto* current : ordered) {
        // 4.1 回收已经结束的活跃区间
        for (auto it = active.begin(); it != active.end();) {
            if (it->interval->end < current->start) {
                occupied[it->reg] = false;
                it = active.erase(it);
            } else {
                ++it;
            }
        }

        // 4.2 寻找满足约束的空闲寄存器
        int free_reg = -1;
        for (int reg = 0; reg < reg_count; ++reg) {
            if (!occupied[reg] && is_allowed(current->value, reg)) {
                free_reg = reg;
                break;
            }
        }

        // 4.3 分配空闲寄存器
        if (free_reg != -1) {
            result.locations[current->value].reg = free_reg;
            occupied[free_reg] = true;
            active.push_back({current, free_reg});
            continue;
        }

        // 4.4 寻找合法的 Spill victim
        auto victim = active.end();
        for (auto it = active.begin(); it != active.end(); ++it) {
            // 当前 Value 必须能够使用 victim 的寄存器
            if (!is_allowed(current->value, it->reg)) {
                continue;
            }
            // 选择结束位置最远的区间
            if (victim == active.end() || it->interval->end > victim->interval->end) {
                victim = it;
            }
        }

        // 4.5 决定 Spill 对象
        if (victim != active.end() && victim->interval->end > current->end) {
            int reg = victim->reg;
            // victim 的整个区间分配到栈
            result.locations[victim->interval->value].reg = -1;
            // 当前 Value 获得物理寄存器
            result.locations[current->value].reg = reg;
            active.erase(victim);
            active.push_back({current, reg});
        } else {
            // 当前 Value 分配到栈
            result.locations[current->value].reg = -1;
        }
    }

    // 5. 统计最终实际使用的物理寄存器
    std::vector<bool> used(reg_count, false);
    for (const auto& entry : result.locations) {
        const auto& loc = entry.second;
        if (!loc.IsSpilled()) {
            used[loc.reg] = true;
        }
    }

    for (int reg = 0; reg < reg_count; ++reg) {
        if (used[reg]) {
            result.used_regs.push_back(result.registers[reg]);
        }
    }

    return result;
}

// 调试输出
void DumpLinearScan(const analysis::LiveIntervalResult& intervals, const LinearScanResult& result,
                    std::ostream& out) {

    out << "Linear Scan Allocation:\n";

    std::size_t spilled = 0;

    for (const auto& interval : intervals.intervals) {
        const auto& loc = result.locations.at(interval.value);
        out << "  " << interval.name << " [" << interval.start << ", " << interval.end << "] -> ";
        if (loc.IsSpilled()) {
            out << "STACK";
            ++spilled;
        } else {
            out << result.registers.at(loc.reg);
        }
        out << "\n";
    }

    out << "Used registers: {";

    for (std::size_t i = 0; i < result.used_regs.size(); ++i) {
        if (i != 0) {
            out << ", ";
        }
        out << result.used_regs[i];
    }

    out << "}\n";
    out << "Total intervals: " << intervals.intervals.size() << "\n";
    out << "Spilled intervals: " << spilled << "\n";
}

} // namespace riscv_backend