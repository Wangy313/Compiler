// 独立实验驱动。输入前端输出的 .koopa，未注册到生产 Pipeline。
#include "analysis/ir_dump.hpp"
#include "analysis/verify.hpp"
#include "backend/riscv.hpp"
#include "optimization/lower_block_args.hpp"
#include "optimization/mem2reg.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace analysis;
using namespace optimization;

struct Counts {
    std::size_t alloc = 0, load = 0, store = 0, instructions = 0, blocks = 0;
    std::size_t params = 0, args = 0;
};

Counts Count(const ControlFlowGraph& cfg) {
    Counts n;
    n.blocks = cfg.blocks.size();
    for (auto bb : cfg.blocks) {
        n.params += GetBlockParams(cfg, bb).size();
        for (auto edge : GetOutgoingEdges(cfg, bb))
            n.args += GetEdgeArgs(edge).size();
        for (auto inst : cfg.nodes.at(bb).instructions) {
            ++n.instructions;
            n.alloc += inst->kind.tag == KOOPA_RVT_ALLOC;
            n.load += inst->kind.tag == KOOPA_RVT_LOAD;
            n.store += inst->kind.tag == KOOPA_RVT_STORE;
        }
    }
    return n;
}

void Transform(ControlFlowGraph& cfg, std::ostream& log, std::ostream& rows) {
    auto before = Count(cfg);
    log << "IR Before Mem2Reg\n";
    DumpIR(cfg, log);
    Mem2RegStats mem;
    PromoteMemoryToRegister(cfg, mem);
    VerifySSA(cfg);
    log << "IR After Mem2Reg\n";
    DumpIR(cfg, log);
    auto ssa = Count(cfg);
    SSALoweringStats lower;
    LowerBlockArguments(cfg, &lower);
    VerifyLoweredCFG(cfg);
    auto after = Count(cfg);
    if (after.params || after.args || ssa.params != lower.removed_block_params ||
        ssa.args != lower.removed_edge_args || after.alloc != ssa.alloc + lower.inserted_allocs ||
        after.load != ssa.load + lower.inserted_loads || after.store != ssa.store + lower.inserted_stores ||
        after.blocks != ssa.blocks + lower.inserted_blocks)
        throw std::logic_error("inconsistent lowering statistics");
    log << "IR After SSA Destruction\n";
    DumpIR(cfg, log);
    log << "========== SSA Destruction Statistics ==========\n"
        << "Removed block parameters: " << lower.removed_block_params
        << "\nRemoved edge arguments: " << lower.removed_edge_args
        << "\nInserted allocs: " << lower.inserted_allocs
        << "\nInserted loads: " << lower.inserted_loads
        << "\nInserted stores: " << lower.inserted_stores
        << "\nSplit edges: " << lower.split_edges
        << "\nInserted basic blocks: " << lower.inserted_blocks
        << "\nRemaining block parameters: " << after.params
        << "\nRemaining edge arguments: " << after.args
        << "\n================================================\n\n";
    rows << cfg.function->name;
    for (auto n : {before, ssa, after})
        rows << '\t' << n.alloc << '\t' << n.load << '\t' << n.store << '\t' << n.instructions
             << '\t' << n.blocks;
    rows << '\t' << mem.removed_allocs << '\t' << mem.removed_loads << '\t' << mem.removed_stores
         << '\t' << lower.inserted_allocs << '\t' << lower.inserted_loads << '\t'
         << lower.inserted_stores << '\t' << lower.split_edges << '\n';
}

// 沿用 V5.5 实验的前端文本格式，保留声明和全局数据，分别替换函数体。
// 仅适用于该前端的输出，不作为通用模块导出接口。
void Modules(const std::string& ir, const std::string& dir) {
    koopa_program_t program;
    if (koopa_parse_from_string(ir.c_str(), &program) != KOOPA_EC_SUCCESS)
        throw std::runtime_error("invalid input");
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);
    try {
        std::array<std::ofstream, 3> out;
        for (std::size_t k = 0; k < out.size(); ++k) {
            out[k].exceptions(std::ios::failbit | std::ios::badbit);
            out[k].open(dir + "/" + char('A' + k) + ".koopa");
        }
        std::size_t pos = 0;
        for (std::size_t i = 0; i < raw.funcs.len; ++i) {
            auto fn = static_cast<koopa_raw_function_t>(raw.funcs.buffer[i]);
            if (!fn->bbs.len)
                continue;
            auto start = ir.find(std::string("fun ") + fn->name + "(", pos);
            auto end = ir.find("\n}", start);
            if (end == std::string::npos)
                throw std::runtime_error("unexpected frontend format");
            for (auto& stream : out)
                stream << ir.substr(pos, start - pos);
            pos = end + 2;
            auto cfg = BuildCFG(fn);
            VerifySSA(cfg);
            DumpIR(cfg, out[0]);
            PromoteMemoryToRegister(cfg);
            VerifySSA(cfg);
            DumpIR(cfg, out[1]);
            LowerBlockArguments(cfg);
            VerifyLoweredCFG(cfg);
            DumpIR(cfg, out[2]);
        }
        for (auto& stream : out)
            stream << ir.substr(pos);
    } catch (...) {
        koopa_delete_raw_program_builder(builder);
        throw;
    }
    koopa_delete_raw_program_builder(builder);
}

} // namespace

int main(int argc, char** argv) try {
    if (argc != 4)
        throw std::invalid_argument("usage: driver asm|modules input.koopa output-directory");
    std::ifstream in(argv[2]);
    if (!in)
        throw std::runtime_error("cannot read input");
    std::ostringstream text;
    text << in.rdbuf();
    std::string dir = argv[3];
    if (std::string(argv[1]) == "modules") {
        Modules(text.str(), dir);
    } else if (std::string(argv[1]) == "asm") {
        std::ofstream out(dir + "/lowered.S"), log(dir + "/stages.txt"), rows(dir + "/ir.tsv");
        if (!out || !log || !rows)
            throw std::runtime_error("cannot write experiment outputs");
        riscv_backend::GenerateRiscvWithTransform(text.str(), out, true, [&](ControlFlowGraph& cfg) {
            Transform(cfg, log, rows);
        });
    } else {
        throw std::invalid_argument("unknown driver mode");
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
