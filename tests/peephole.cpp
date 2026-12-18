// 在仓库根目录编译，测试不依赖 libkoopa 或 RISC-V 工具链。
// g++ -std=c++17 -Isrc tests/peephole.cpp src/optimization/peephole.cpp src/backend/assembly.cpp -o /tmp/peephole-test
#include "backend/assembly.hpp"
#include "optimization/peephole.hpp"

#include <cassert>
#include <sstream>

using riscv_backend::Assembly;
using riscv_backend::Instruction;
using riscv_backend::Op;

static std::string Render(const Assembly& code) {
    std::ostringstream out;
    riscv_backend::WriteAssembly(code, out);
    return out.str();
}

static void Check(Assembly code, const Assembly& expected) {
    const auto before = Render(code);
    const bool changed = optimization::OptimizePeephole(code);
    assert(Render(code) == Render(expected));
    assert(changed == (before != Render(expected)));
}

int main() {
    const Instruction store{Op::Sw, "t0", "sp", 4};
    const Instruction load{Op::Lw, "t0", "sp", 4};
    const Instruction copy{Op::Mv, "t1", "t0"};
    const Instruction other{Op::Addi, "t2", "t2", 1};

    // 同寄存器直接删除 lw，异寄存器改为 mv。原来的 sw 必须保留。
    Check({store, load}, {store});
    Check({store, other, {Op::Lw, "t1", "sp", 4}}, {store, other, copy});
    Check({store, {Op::Lw, "t0", "sp", 8}}, {store, {Op::Lw, "t0", "sp", 8}});
    Check({store, {Op::Lw, "t0", "s0", 4}}, {store, {Op::Lw, "t0", "s0", 4}});

    // 改写源寄存器、基址或可能别名的内存，以及跨越控制流时，都必须重新加载。
    for (const auto& barrier : Assembly{{Op::Li, "t0", 7}, {Op::Addi, "sp", "sp", -16},
                                        {Op::Sw, "t1", "s0", 0}, {Op::Call, "f"},
                                        {Op::Bnez, "a0", ".Lloop"}}) {
        Check({store, barrier, load}, {store, barrier, load});
    }
    const Instruction branch{Op::Bnez, "a0", ".Lloop"};
    const Instruction loop{Op::LocalLabel, ".Lloop"};
    Check({store, loop, load, branch}, {store, loop, load, branch});

    // 自复制、反向复制和重复复制。源寄存器变化后，复制必须重新执行。
    const Instruction update{Op::Li, "t0", 2};
    Check({{Op::Mv, "a0", "a0"}, copy, {Op::Mv, "t0", "t1"}, other, copy}, {copy, other});
    Check({copy, update, copy}, {copy, update, copy});
    Check({copy, {Op::Call, "f"}, copy}, {copy, {Op::Call, "f"}, copy});

    // 只删除能顺序到达的跳转和无引用的局部标签，保留函数、数据及循环目标。
    const Instruction entry{Op::Label, "main"};
    const Instruction jump{Op::J, ".Lloop"};
    Check({entry, jump, {Op::LocalLabel, ".Lunused"}, loop, other, jump},
          {entry, loop, other, jump});
    Check({entry, jump, loop, {Op::Ret}}, {entry, {Op::Ret}});
    Check({{Op::Label, "data"}, {Op::Word, 0}}, {{Op::Label, "data"}, {Op::Word, 0}});
}
