#include "parallel_copy.hpp"

#include <deque>
#include <map>
#include <stdexcept>
#include <tuple>

namespace riscv_backend {
namespace {

using Kind = LocationKind;
using Loc = PhysicalLocation;

bool Writable(const Loc& p) {
    return p.kind == Kind::Register || p.kind == Kind::StackSlot;
}

void Validate(const Loc& p) {
    const auto& n = p.name;
    switch (p.kind) {
    case Kind::Register:
        if (p.number == 0 && (n == "s10" || n == "s11" ||
            (n.size() == 2 && ((n[0] == 's' && n[1] >= '0' && n[1] <= '9') ||
                               (n[0] == 't' && n[1] >= '3' && n[1] <= '6')))))
            return;
        break;
    case Kind::StackSlot:
    case Kind::LocalAddress:
        if (n.empty() && p.number >= 0 && p.number % 4 == 0)
            return;
        break;
    case Kind::Immediate:
        if (n.empty())
            return;
        break;
    case Kind::GlobalAddress:
        if (p.number == 0 && !n.empty() && n.find_first_of("0123456789") != 0 &&
            n.find_first_not_of("_.abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") ==
                std::string::npos)
            return;
        break;
    }
    throw std::invalid_argument("parallel copy: invalid or reserved location");
}

bool Small(int32_t offset) { return offset >= -2048 && offset <= 2047; }

} // namespace

bool PhysicalLocation::operator==(const Loc& p) const {
    return kind == p.kind && number == p.number && name == p.name;
}

bool PhysicalLocation::operator<(const Loc& p) const {
    return std::tie(kind, number, name) < std::tie(p.kind, p.number, p.name);
}

std::string PhysicalLocation::ToString() const {
    switch (kind) {
    case Kind::Register: return name;
    case Kind::StackSlot: return std::to_string(number) + "(sp)";
    case Kind::Immediate: return std::to_string(number);
    case Kind::GlobalAddress: return "&" + name;
    case Kind::LocalAddress: return "sp+" + std::to_string(number);
    }
    throw std::invalid_argument("parallel copy: unknown location");
}

ResolvedCopies ResolveParallelCopies(const std::vector<ParallelCopy>& copies) {
    ResolvedCopies result;
    const auto count = copies.size();
    std::map<Loc, std::size_t> writers;
    std::vector<bool> pending(count, true);
    std::vector<std::vector<std::size_t>> readers(count);
    auto work = copies;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& c = work[i];
        Validate(c.destination);
        Validate(c.source);
        if (!Writable(c.destination))
            throw std::invalid_argument("parallel copy: destination is read-only");
        if (!writers.emplace(c.destination, i).second)
            throw std::invalid_argument("parallel copy: duplicate destination");
        if (c.destination == c.source) {
            pending[i] = false;
            ++result.identities;
        }
    }

    // 依赖仅发生在旧内容的读取上。fan-out 的全部读者完成后才可写。
    for (std::size_t i = 0; i < count; ++i) {
        auto it = writers.find(work[i].source);
        if (pending[i] && it != writers.end())
            readers[it->second].push_back(i);
    }
    std::vector<std::size_t> remaining(count);
    std::deque<std::size_t> ready;
    for (std::size_t i = 0; i < count; ++i) {
        remaining[i] = readers[i].size();
        if (pending[i] && !remaining[i])
            ready.push_back(i);
    }
    std::size_t next = 0;
    for (;;) {
        if (ready.empty()) {
            while (next < count && !pending[next])
                ++next;
            if (next == count)
                return result;
            // 每条待复制指令只有一个源。无可写目标时余下的必为不相交的环。
            // 当前环完全排空前不会再次进入这个分支，因此可以复用 t0。
            auto temp = Loc::Reg("t0");
            result.sequence.push_back({temp, work[next].destination});
            ++result.cycles;
            for (auto i : readers[next])
                if (pending[i])
                    work[i].source = temp;
            ready.push_back(next);
        }
        auto i = ready.front();
        ready.pop_front();
        pending[i] = false;
        result.sequence.push_back(work[i]);
        auto it = writers.find(work[i].source);
        if (it != writers.end() && pending[it->second] && --remaining[it->second] == 0)
            ready.push_back(it->second);
    }
}

void EmitLocalAddress(int32_t offset, const std::string& dest, Assembly& code) {
    if (Small(offset)) {
        code.emplace_back(Op::Addi, dest, "sp", offset);
    } else {
        code.emplace_back(Op::Li, "t2", offset);
        code.emplace_back(Op::Add, dest, "sp", "t2");
    }
}

void EmitStackLoad(int32_t offset, const std::string& dest, Assembly& code) {
    if (Small(offset)) {
        code.emplace_back(Op::Lw, dest, "sp", offset);
    } else {
        EmitLocalAddress(offset, "t2", code);
        code.emplace_back(Op::Lw, dest, "t2", 0);
    }
}

void EmitStackStore(int32_t offset, const std::string& src, Assembly& code) {
    if (Small(offset)) {
        code.emplace_back(Op::Sw, src, "sp", offset);
    } else {
        if (src == "t2")
            throw std::logic_error("stack store: source aliases address scratch");
        EmitLocalAddress(offset, "t2", code);
        code.emplace_back(Op::Sw, src, "t2", 0);
    }
}

void EmitResolvedCopies(const ResolvedCopies& copies, Assembly& code) {
    for (const auto& [dst, src] : copies.sequence) {
        bool store = dst.kind == Kind::StackSlot;
        std::string reg = store ? "t1" : dst.name;
        switch (src.kind) {
        case Kind::Register:
            if (store)
                reg = src.name;
            else
                code.emplace_back(Op::Mv, reg, src.name);
            break;
        case Kind::StackSlot: EmitStackLoad(src.number, reg, code); break;
        case Kind::Immediate: code.emplace_back(Op::Li, reg, src.number); break;
        case Kind::GlobalAddress: code.emplace_back(Op::La, reg, src.name); break;
        case Kind::LocalAddress: EmitLocalAddress(src.number, reg, code); break;
        }
        if (store)
            EmitStackStore(dst.number, reg, code);
    }
}

} // namespace riscv_backend
