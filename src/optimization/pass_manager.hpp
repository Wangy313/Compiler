#pragma once

#include <cstddef>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace optimization {

// Pass 原地修改输入，返回是否发生变化。输入类型决定它可以加入哪条优化序列。
template <typename Unit>
class PassManager {
public:
    using Pass = bool (*)(Unit&);
    using Counter = std::size_t (*)(const Unit&);

    explicit PassManager(Counter count) : count_(count) {}

    void Add(std::string name, Pass pass, bool enabled = true) {
        passes_.push_back({std::move(name), pass, enabled});
    }

    // 按注册顺序执行。只有开启日志时才遍历输入统计规模。
    bool Run(Unit& unit, std::ostream* log = nullptr, std::string_view scope = {}) const {
        bool changed = false;
        for (const auto& entry : passes_) {
            if (log)
                *log << "[Pass] " << scope << " " << entry.name << " ";
            if (!entry.enabled) {
                if (log)
                    *log << "skipped\n";
                continue;
            }
            const auto before = log ? count_(unit) : 0;
            const bool modified = entry.pass(unit);
            changed |= modified;
            if (log) {
                *log << (modified ? "changed" : "unchanged") << " " << before << " -> "
                     << count_(unit) << '\n';
            }
        }
        return changed;
    }

    // 仅用于保证收敛的 Pass 序列。任何一个 Pass 改写输入，都要再运行完整一轮。
    bool RunUntilStable(Unit& unit, std::ostream* log = nullptr, std::string_view scope = {}) const {
        bool changed = false;
        while (Run(unit, log, scope))
            changed = true;
        return changed;
    }

private:
    struct Entry {
        std::string name;
        Pass pass;
        bool enabled;
    };

    Counter count_;
    std::vector<Entry> passes_;
};

} // namespace optimization
