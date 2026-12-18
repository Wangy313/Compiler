// g++ -std=c++17 -Isrc tests/schedule.cpp src/optimization/schedule.cpp -o /tmp/schedule-test
#include "optimization/schedule.hpp"

#include <cassert>

using riscv_backend::Assembly;
using riscv_backend::Instruction;
using riscv_backend::Op;

int main() {
    const Instruction load{Op::Lw, "t0", "sp", 4};
    const Instruction use{Op::Add, "t1", "t0", "t2"};
    const Instruction other{Op::Li, "a0", 7};
    Assembly code{load, use, other};
    assert(optimization::ScheduleInstructions(code));
    assert(code[0].op == Op::Lw && code[1].op == Op::Li && code[2].op == Op::Add);

    // RAW、WAR、WAW，及候选自身依赖加载结果的情况。
    for (const auto& conflict : Assembly{{Op::Mv, "a0", "t1"}, {Op::Li, "t2", 1},
                                          {Op::Li, "t1", 1}, {Op::Mv, "a0", "t0"}}) {
        Assembly blocked{load, use, conflict};
        assert(!optimization::ScheduleInstructions(blocked));
    }
    for (const auto& barrier : Assembly{{Op::Call, "f"}, {Op::LocalLabel, ".Ltest"},
                                        {Op::Sw, "t2", "sp", 0}, {Op::Addi, "sp", "sp", 16},
                                        {Op::Bnez, "t2", ".Ltest"}, {Op::Ret}}) {
        Assembly blocked{load, use, barrier, other};
        assert(!optimization::ScheduleInstructions(blocked));
    }
    Assembly ordered{load, {Op::Lw, "t1", "t0", 0}, {Op::Lw, "t3", "sp", 8}};
    assert(!optimization::ScheduleInstructions(ordered));
}
