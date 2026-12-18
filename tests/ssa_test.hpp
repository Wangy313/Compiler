#pragma once

#include "analysis/allocation_verify.hpp"
#include "analysis/ir_dump.hpp"
#include "backend/linear_scan.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace ssa_test {
using namespace analysis;
using namespace riscv_backend;
using Value = koopa_raw_value_t;
using Block = koopa_raw_basic_block_t;

inline void Check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <typename F>
void Reject(F run, const std::string& reason) {
    try {
        run();
    } catch (const std::exception& e) {
        if (std::string(e.what()).find(reason) != std::string::npos)
            return;
        throw;
    }
    throw std::runtime_error("expected rejection: " + reason);
}

struct Program {
    koopa_raw_program_builder_t builder = koopa_new_raw_program_builder();
    koopa_raw_program_t raw;

    explicit Program(const std::string& ir) {
        koopa_program_t program;
        if (koopa_parse_from_string(ir.c_str(), &program) != KOOPA_EC_SUCCESS) {
            koopa_delete_raw_program_builder(builder);
            throw std::runtime_error("parse failed: " + ir);
        }
        raw = koopa_build_raw_program(builder, program);
        koopa_delete_program(program);
    }
    ~Program() { koopa_delete_raw_program_builder(builder); }
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    ControlFlowGraph Last() const {
        return BuildCFG(static_cast<koopa_raw_function_t>(raw.funcs.buffer[raw.funcs.len - 1]));
    }
};

inline Block Find(const ControlFlowGraph& cfg, const std::string& name) {
    for (Block b : cfg.blocks)
        if (b->name && name == b->name)
            return b;
    throw std::runtime_error("missing block " + name);
}

inline const LiveInterval& Range(const LiveIntervalResult& ranges, Value value) {
    for (const auto& r : ranges.intervals)
        if (r.value == value)
            return r;
    throw std::runtime_error("missing range");
}

// 同时记录文本、对象和操作数身份，检测等价文本下的指针替换。
inline std::string Snapshot(const ControlFlowGraph& cfg) {
    std::ostringstream out;
    DumpIR(cfg, out);
    for (Value p : cfg.params)
        out << p;
    for (Block b : cfg.blocks) {
        const auto& node = cfg.nodes.at(b);
        out << b;
        for (Block pred : node.predecessors)
            out << pred;
        for (Block succ : node.successors)
            out << succ;
        for (Value v : node.params)
            out << v;
        for (Value v : node.instructions) {
            out << v;
            for (Value op : GetAllOperands(v))
                out << op;
        }
    }
    return out.str();
}

inline void Both(const ControlFlowGraph& cfg, const SSALivenessResult& live,
                 const SSALiveIntervalResult& ranges) {
    auto across = CollectSSALiveAcrossCalls(live);
    for (auto mode : {AllocationMode::Ordinary, AllocationMode::Mixed}) {
        auto alloc = [&] {
            return mode == AllocationMode::Mixed ? AllocateMixedLinearScan(ranges, across)
                                                  : AllocateLinearScan(ranges);
        };
        auto a = alloc();
        VerifySSAAllocation(cfg, live, ranges, a, mode);
        auto again = alloc();
        Check(a.used_regs == again.used_regs, "nondeterministic registers");
        for (const auto& r : ranges.intervals)
            Check(a.locations.at(r.value).reg == again.locations.at(r.value).reg, "unstable location");
    }
}

} // namespace ssa_test
