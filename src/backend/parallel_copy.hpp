#pragma once

#include "assembly.hpp"

namespace riscv_backend {

// RV32 的槽以 sp 相对字节偏移为身份，每个槽独占一个对齐字。
// LocalAddress 表示地址本身，不读取同偏移的内存内容。
enum class LocationKind { Register, StackSlot, Immediate, GlobalAddress, LocalAddress };

struct PhysicalLocation {
    LocationKind kind;
    std::string name;
    int32_t number;

    static PhysicalLocation Reg(std::string reg) {
        return {LocationKind::Register, std::move(reg), 0};
    }
    static PhysicalLocation Stack(int32_t offset) { return {LocationKind::StackSlot, {}, offset}; }
    static PhysicalLocation Imm(int32_t value) { return {LocationKind::Immediate, {}, value}; }
    static PhysicalLocation Global(std::string symbol) {
        return {LocationKind::GlobalAddress, std::move(symbol), 0};
    }
    static PhysicalLocation Local(int32_t offset) { return {LocationKind::LocalAddress, {}, offset}; }

    bool operator==(const PhysicalLocation& other) const;
    bool operator<(const PhysicalLocation& other) const;
    std::string ToString() const;
};

struct ParallelCopy {
    PhysicalLocation destination;
    PhysicalLocation source;
};

struct ResolvedCopies {
    std::vector<ParallelCopy> sequence;
    std::size_t identities = 0;
    std::size_t cycles = 0;
};

// 输入寄存器仅限两种 LSRA 的寄存器池。t0 仅供解析器保存一个环的旧值。
// 发射阶段使用 t1 搬运数据，t2 计算地址。边结束时无临时状态。
ResolvedCopies ResolveParallelCopies(const std::vector<ParallelCopy>& copies);
void EmitResolvedCopies(const ResolvedCopies& copies, Assembly& code);

// 与普通后端共享。超过有符号 12 位范围时会改写 t2。
void EmitStackLoad(int32_t offset, const std::string& dest, Assembly& code);
void EmitStackStore(int32_t offset, const std::string& src, Assembly& code);
void EmitLocalAddress(int32_t offset, const std::string& dest, Assembly& code);

} // namespace riscv_backend
