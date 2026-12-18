#include "backend/parallel_copy.hpp"
#include "optimization/peephole.hpp"
#include "optimization/schedule.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>

namespace {
using namespace riscv_backend;
using L = PhysicalLocation;
using K = LocationKind;
using Word = uint32_t;
constexpr Word base = 0x100000;
constexpr Word global = 0x23450000;

void Check(bool ok) {
    if (!ok)
        throw std::runtime_error("parallel copy mismatch");
}

// 物理存储按寄存器名及实际字节地址索引，独立于解析器的位置比较。
struct State {
    std::map<std::string, Word> reg{{"sp", base}, {"t0", 0}, {"t1", 0}, {"t2", 0}};
    std::map<Word, Word> mem;

    Word Read(const L& loc) const {
        switch (loc.kind) {
        case K::Register: return reg.at(loc.name);
        case K::StackSlot: return mem.at(base + loc.number);
        case K::LocalAddress: return base + loc.number;
        case K::GlobalAddress: return global;
        case K::Immediate: return loc.number;
        }
        throw std::logic_error("unexpected location");
    }

    void Write(const L& loc, Word value) {
        if (loc.kind == K::Register)
            reg[loc.name] = value;
        else if (loc.kind == K::StackSlot)
            mem[base + loc.number] = value;
        else
            throw std::logic_error("illegal write");
    }

    void Run(const Assembly& code) {
        for (const auto& i : code) {
            auto src = [&] { return reg.at(i.second); };
            switch (i.op) {
            case Op::Li: reg.at(i.first) = i.imm.value(); break;
            case Op::La:
                Check(i.second == "obj");
                reg.at(i.first) = global;
                break;
            case Op::Addi: reg.at(i.first) = src() + i.imm.value(); break;
            case Op::Add: reg.at(i.first) = src() + reg.at(i.third); break;
            case Op::Mv: reg.at(i.first) = src(); break;
            case Op::Lw: reg.at(i.first) = mem.at(src() + i.imm.value()); break;
            case Op::Sw: mem.at(src() + i.imm.value()) = reg.at(i.first); break;
            default: throw std::logic_error("unexpected machine instruction");
            }
        }
    }
};

State initial;

void Verify(const std::vector<ParallelCopy>& copies, int cycles = -1) {
    State ideal = initial;
    for (const auto& c : copies)
        ideal.Write(c.destination, initial.Read(c.source));
    auto compare = [&](const State& actual) {
        Check(actual.mem == ideal.mem);
        for (auto& [name, value] : ideal.reg)
            if (name != "t0" && name != "t1" && name != "t2")
                Check(actual.reg.at(name) == value);
    };
    auto result = ResolveParallelCopies(copies);
    if (cycles >= 0)
        Check(result.cycles == static_cast<std::size_t>(cycles));
    Check(copies.size() + result.cycles == result.sequence.size() + result.identities);
    auto sequential = initial;
    for (const auto& c : result.sequence)
        sequential.Write(c.destination, sequential.Read(c.source));
    compare(sequential);
    Assembly code;
    EmitResolvedCopies(result, code);
    for (int mode = 0; mode < 4; ++mode) {
        auto variant = code;
        if (mode & 1)
            optimization::OptimizePeephole(variant);
        if (mode & 2)
            optimization::ScheduleInstructions(variant);
        auto machine = initial;
        machine.Run(variant);
        compare(machine);
    }
}

void Invalid(const std::vector<ParallelCopy>& copies) {
    try {
        ResolveParallelCopies(copies);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid graph accepted");
}

} // namespace

int main() {
    std::mt19937 rng(0x5901);
    std::vector<L> pool;
    for (int i = 0; i < 12; ++i)
        pool.push_back(L::Reg("s" + std::to_string(i)));
    for (int i = 3; i <= 6; ++i)
        pool.push_back(L::Reg("t" + std::to_string(i)));
    for (int offset : {0, 4, 8, 12, 2044, 2048, 4096, 8192, 65536})
        pool.push_back(L::Stack(offset));
    for (const auto& loc : pool)
        initial.Write(loc, rng());
    initial.reg["a0"] = 55;
    initial.mem[base + 256] = 123;
    auto a = L::Reg("t3"), b = L::Reg("t4"), c = L::Reg("s11");
    auto x = L::Stack(4096), y = L::Stack(2048), z = L::Stack(0);
    Verify({});
    Verify({{a,b}}, 0);
    Verify({{a,a}, {z,z}}, 0);
    Verify({{a,b}, {b,a}}, 1);
    Verify({{a,b}, {b,c}, {c,a}}, 1);
    Verify({{a,b}, {b,a}, {x,y}, {y,x}, {c,x}, {z,x}}, 2);
    Verify({{x,a}, {a,y}, {y,z}, {z,x}, {b,L::Local(2048)}, {c,L::Imm(INT32_MIN)}}, 1);
    Verify({{x,L::Global("obj")}, {a,L::Global("obj")}, {y,L::Local(4096)},
            {b,L::Local(12)}, {z,L::Imm(INT32_MAX)}}, 0);
    std::vector<ParallelCopy> chain;
    for (std::size_t i = 1; i < pool.size(); ++i)
        chain.push_back({pool[i], pool[i - 1]});
    Verify(chain, 0);
    chain.push_back({pool.front(), pool.back()});
    Verify(chain, 1);
    Invalid({{a,a}, {a,b}});
    Invalid({{x,a}, {L::Stack(4096),b}});
    for (auto bad : {L::Stack(-4), L::Stack(2), L::Reg("sp"), L::Reg("t0"), L::Reg("t1"),
                     L::Reg("t2"), L::Reg("a0"), L::Reg("s12"), L::Global(""), L::Local(-1),
                     L{static_cast<K>(77), {}, 0}}) {
        Invalid({{a,bad}});
        Invalid({{bad,a}});
    }
    for (auto readonly : {L::Imm(1), L::Local(0), L::Global("obj")})
        Invalid({{readonly,x}});

    for (int trial = 0; trial < 10000; ++trial) {
        std::shuffle(pool.begin(), pool.end(), rng);
        std::size_t n = 1 + rng() % pool.size();
        std::vector<ParallelCopy> copies;
        for (std::size_t i = 0; i < n; ++i) {
            auto src = pool[rng() % n];
            switch (rng() % 12) {
            case 0: src = L::Imm(static_cast<int32_t>(rng())); break;
            case 1: src = L::Local(4 * (rng() % 5000)); break;
            case 2: src = L::Global("obj"); break;
            }
            copies.push_back({pool[i], src});
        }
        Verify(copies);
    }
    std::cout << "Parallel copies: 10000 graphs, seed 0x5901, four machine modes passed\n";
}
