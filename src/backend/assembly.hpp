#pragma once

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace riscv_backend {

enum class Op {
    Label, LocalLabel, Data, Text, Global, Align, Word, Zero,
    Li, La, Mv, Lw, Sw, Add, Sub, Mul, Mulh, Div, Rem, Slt, Xor, And, Or,
    Addi, Slti, Slli, Srai, Srli, Xori, Andi, Ori, Seqz, Snez,
    Bnez, J, Call, Ret
};

struct Instruction {
    Op op;
    std::size_t copy_id = 0; // 仅调试时追踪边复制，随指令重排，不参与指令选择。
    // 按汇编顺序存放寄存器或符号。lw/sw 的第二个操作数是基址寄存器。
    std::string first, second, third;
    std::optional<int32_t> imm;

    Instruction(Op op, std::string first = {}, std::string second = {}, std::string third = {})
        : op(op), first(std::move(first)), second(std::move(second)), third(std::move(third)) {}

    Instruction(Op op, std::string first, std::string second, int32_t imm)
        : op(op), first(std::move(first)), second(std::move(second)), imm(imm) {}

    Instruction(Op op, std::string first, int32_t imm)
        : Instruction(op, std::move(first), {}, imm) {}

    Instruction(Op op, int32_t imm) : Instruction(op, {}, {}, imm) {}
};

using Assembly = std::vector<Instruction>;

void WriteAssembly(const Assembly& code, std::ostream& out);

} // namespace riscv_backend
