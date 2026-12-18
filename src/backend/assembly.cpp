#include "assembly.hpp"

#include <ostream>
#include <stdexcept>

namespace riscv_backend {
namespace {

const char* Mnemonic(Op op) {
    switch (op) {
    case Op::Data: return ".data";
    case Op::Text: return ".text";
    case Op::Global: return ".globl";
    case Op::Align: return ".p2align";
    case Op::Word: return ".word";
    case Op::Zero: return ".zero";
    case Op::Li: return "li";
    case Op::La: return "la";
    case Op::Mv: return "mv";
    case Op::Lw: return "lw";
    case Op::Sw: return "sw";
    case Op::Add: return "add";
    case Op::Sub: return "sub";
    case Op::Mul: return "mul";
    case Op::Mulh: return "mulh";
    case Op::Div: return "div";
    case Op::Rem: return "rem";
    case Op::Slt: return "slt";
    case Op::Xor: return "xor";
    case Op::And: return "and";
    case Op::Or: return "or";
    case Op::Addi: return "addi";
    case Op::Slti: return "slti";
    case Op::Slli: return "slli";
    case Op::Srai: return "srai";
    case Op::Srli: return "srli";
    case Op::Xori: return "xori";
    case Op::Andi: return "andi";
    case Op::Ori: return "ori";
    case Op::Seqz: return "seqz";
    case Op::Snez: return "snez";
    case Op::Bnez: return "bnez";
    case Op::J: return "j";
    case Op::Call: return "call";
    case Op::Ret: return "ret";
    case Op::Label:
    case Op::LocalLabel:
        break;
    }
    throw std::logic_error("Expected RISC-V instruction or directive");
}

} // namespace

void WriteAssembly(const Assembly& code, std::ostream& out) {
    for (const auto& inst : code) {
        if (inst.op == Op::Label || inst.op == Op::LocalLabel) {
            out << inst.first << ":\n";
            continue;
        }
        out << "  " << Mnemonic(inst.op);
        if (inst.op == Op::Lw || inst.op == Op::Sw) {
            out << " " << inst.first << ", " << inst.imm.value() << "(" << inst.second << ")\n";
            continue;
        }
        if (!inst.first.empty())
            out << " " << inst.first;
        if (!inst.second.empty())
            out << ", " << inst.second;
        if (!inst.third.empty())
            out << ", " << inst.third;
        if (inst.imm)
            out << (inst.first.empty() ? " " : ", ") << *inst.imm;
        out << '\n';
    }
}

} // namespace riscv_backend
