#include "peephole.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace optimization {
namespace {

using riscv_backend::Assembly;
using riscv_backend::Instruction;
using riscv_backend::Op;

// 在直线代码中跟踪寄存器里的值。mv 复制编号，其他写寄存器的指令产生新编号。
bool EliminateRedundantCopies(Assembly& code) {
    bool changed = false;
    std::unordered_map<std::string, size_t> values;
    size_t next_id = 0;
    auto valueOf = [&](const std::string& reg) {
        return values.emplace(reg, next_id++).first->second;
    };

    // 只记住最近的 sw，后续任何写内存操作都可能覆盖它。
    std::optional<Instruction> store;
    auto output = code.begin();
    for (auto& inst : code) {
        switch (inst.op) {
        case Op::Label:
        case Op::LocalLabel:
        case Op::Call:
        case Op::Ret:
        case Op::Bnez:
        case Op::J:
        case Op::Data:
        case Op::Text:
        case Op::Global:
        case Op::Align:
        case Op::Word:
        case Op::Zero:
            store.reset();
            values.clear();
            break;
        case Op::Sw:
            store = inst;
            break;
        default: {
            // 其余指令的第一个操作数均为目标寄存器。
            if (inst.op == Op::Lw && store && inst.second == store->second &&
                inst.imm == store->imm) {
                auto copy_id = inst.copy_id;
                inst = Instruction(Op::Mv, inst.first, store->first);
                inst.copy_id = copy_id;
                changed = true; // lw 改为 mv 时指令数可能不变
            }
            const auto& dest = inst.first;
            if (inst.op == Op::Mv) {
                size_t source = valueOf(inst.second);
                if (dest == "zero" || valueOf(dest) == source)
                    continue;
                values[dest] = source;
            } else {
                values.erase(dest);
            }
            // 源寄存器或基址改变后，不能再用它们代替内存中的值。
            if (store && (dest == store->first || dest == store->second))
                store.reset();
            break;
        }
        }
        if (&*output != &inst)
            *output = std::move(inst);
        ++output;
    }
    changed |= output != code.end();
    code.erase(output, code.end());
    return changed;
}

// 逆序扫描，连续标签可能对应同一条指令。删除跳转后再统计仍被引用的局部标签。
void SimplifyJumps(Assembly& code) {
    std::unordered_set<std::string> fallthrough;
    std::unordered_set<std::string> targets;
    auto output = code.end();
    for (auto it = code.rbegin(); it != code.rend(); ++it) {
        if (it->op == Op::LocalLabel) {
            fallthrough.insert(it->first);
        } else {
            if (it->op == Op::J) {
                if (fallthrough.count(it->first))
                    continue;
                targets.insert(it->first);
            } else if (it->op == Op::Bnez) {
                targets.insert(it->second);
            }
            fallthrough.clear();
        }
        --output;
        if (output != it.base() - 1)
            *output = std::move(*it);
    }
    code.erase(code.begin(), output);
    auto unused = [&](const Instruction& inst) {
        return inst.op == Op::LocalLabel && !targets.count(inst.first);
    };
    code.erase(std::remove_if(code.begin(), code.end(), unused), code.end());
}

} // namespace

bool OptimizePeephole(Assembly& code) {
    const bool changed = EliminateRedundantCopies(code);
    const auto before = code.size();
    SimplifyJumps(code);
    return changed || code.size() != before;
}

} // namespace optimization
