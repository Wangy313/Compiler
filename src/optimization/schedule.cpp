#include "schedule.hpp"

#include <algorithm>

namespace optimization {
namespace {

using riscv_backend::Instruction;
using riscv_backend::Op;

// 调度窗口只允许显式读写寄存器的指令。禁止跨控制流、存储、栈帧调整等边界。
bool Movable(const Instruction& inst) {
    if (inst.first == "sp")
        return false;
    switch (inst.op) {
    case Op::Li: case Op::Mv: case Op::Lw:
    case Op::Add: case Op::Sub: case Op::Mul: case Op::Mulh: case Op::Slt:
    case Op::Xor: case Op::And: case Op::Or:
    case Op::Addi: case Op::Slti: case Op::Slli: case Op::Srai: case Op::Srli:
    case Op::Xori: case Op::Andi: case Op::Ori: case Op::Seqz: case Op::Snez:
        return true;
    default:
        return false;
    }
}

bool Reads(const Instruction& inst, const std::string& reg) {
    return inst.second == reg || inst.third == reg;
}

bool Independent(const Instruction& a, const Instruction& b) {
    return a.first != b.first && !Reads(a, b.first) && !Reads(b, a.first);
}

} // namespace

// 在 load 与紧随其后的使用者之间插入一条独立指令，保留访存顺序。
bool ScheduleInstructions(riscv_backend::Assembly& code) {
    bool changed = false;
    for (size_t i = 0; i + 2 < code.size(); ++i) {
        if (code[i].op != Op::Lw || !Movable(code[i + 1]) || !Reads(code[i + 1], code[i].first))
            continue;
        for (size_t j = i + 2; j < code.size() && j <= i + 5; ++j) {
            const auto& candidate = code[j];
            if (!Movable(candidate))
                break;
            if (Reads(candidate, code[i].first))
                continue;
            bool safe = true;
            for (size_t k = i + 1; k < j; ++k) {
                if (!Independent(candidate, code[k]) ||
                    (candidate.op == Op::Lw && code[k].op == Op::Lw)) {
                    safe = false;
                    break;
                }
            }
            if (safe) {
                std::rotate(code.begin() + i + 1, code.begin() + j, code.begin() + j + 1);
                changed = true;
                break;
            }
        }
    }
    return changed;
}

} // namespace optimization
