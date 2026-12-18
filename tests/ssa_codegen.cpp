// 无参数运行专项测试。带参数时作为手写 Koopa SSA 和随机差分测试的驱动。
#include "ssa_test.hpp"
#include "analysis/verify.hpp"
#include "backend/riscv.hpp"
#include "backend/ssa_codegen.hpp"

#include <cstdlib>
#include <fstream>

namespace {
using namespace ssa_test;
using Word = uint32_t;

// 与 V5.6 测试相同，先读取全部实参再写入目标列。随机生成器使用 i32、
// 单个初值为 0 的全局、内部调用及 putint/putch。使用无符号运算模拟 RV32。
struct Interpreter {
    Word global = 0;
    int budget = 1000000;

    Word Call(koopa_raw_function_t fn, const std::vector<Word>& args) {
        if (std::string(fn->name) == "@putint") {
            std::cout << static_cast<int32_t>(args.at(0));
            return 0;
        }
        if (std::string(fn->name) == "@putch") {
            std::cout.put(static_cast<char>(args.at(0)));
            return 0;
        }
        auto cfg = BuildCFG(fn);
        VerifySSA(cfg);
        std::unordered_map<Value, Word> values;
        for (std::size_t i = 0; i < cfg.params.size(); ++i)
            values[cfg.params[i]] = args.at(i);
        auto read = [&](Value v) {
            return v->kind.tag == KOOPA_RVT_INTEGER ? Word(v->kind.data.integer.value) : values.at(v);
        };
        auto b = cfg.blocks.at(0);
        while (--budget > 0) {
            std::size_t arm = 0;
            for (Value v : cfg.nodes.at(b).instructions) {
                const auto& d = v->kind.data;
                switch (v->kind.tag) {
                case KOOPA_RVT_BINARY: {
                    Word x = read(d.binary.lhs), y = read(d.binary.rhs);
                    switch (d.binary.op) {
                    case KOOPA_RBO_ADD: values[v] = x + y; break;
                    case KOOPA_RBO_SUB: values[v] = x - y; break;
                    case KOOPA_RBO_MUL: values[v] = x * y; break;
                    case KOOPA_RBO_AND: values[v] = x & y; break;
                    default: throw std::logic_error("unexpected test binary");
                    }
                    break;
                }
                case KOOPA_RVT_STORE:
                    Check(d.store.dest->kind.tag == KOOPA_RVT_GLOBAL_ALLOC, "global store");
                    global = read(d.store.value);
                    break;
                case KOOPA_RVT_LOAD:
                    Check(d.load.src->kind.tag == KOOPA_RVT_GLOBAL_ALLOC, "global load");
                    values[v] = global;
                    break;
                case KOOPA_RVT_CALL: {
                    std::vector<Word> actual;
                    for (Value arg : GetAllOperands(v))
                        actual.push_back(read(arg));
                    values[v] = Call(d.call.callee, actual);
                    break;
                }
                case KOOPA_RVT_RETURN: return read(d.ret.value);
                case KOOPA_RVT_JUMP: break;
                case KOOPA_RVT_BRANCH: arm = !read(d.branch.cond); break;
                default: throw std::logic_error("unexpected test instruction");
                }
            }
            Edge e = GetOutgoingEdges(cfg, b).at(arm);
            b = GetEdgeTarget(e);
            std::vector<Word> incoming;
            for (Value v : GetEdgeArgs(e))
                incoming.push_back(read(v));
            const auto& params = GetBlockParams(cfg, b);
            for (std::size_t i = 0; i < params.size(); ++i)
                values[params[i]] = incoming.at(i);
        }
        throw std::runtime_error("interpreter step limit");
    }
};

void Test() {
    const std::string cycle = R"(
        fun @main(): i32 {
        %e: jump %loop(1, 2, 0)
        %loop(%x: i32, %y: i32, %z: i32):
          br %x, %loop(%y, %z, %x), %exit
        %exit: ret %y
        })";
    setenv("SYSY_USE_LSRA", "1", 1);
    setenv("SYSY_USE_MIXED_LSRA", "1", 1);
    unsetenv("SYSY_DISABLE_PASSES");
    unsetenv("SYSY_ENABLE_NATIVE_SSA");
    std::ostringstream legacy;
    Reject([&] { GenerateRiscv(cycle, legacy, true); }, "must be lowered");
    Check(legacy.str().empty(), "legacy backend accepted SSA");
    std::ostringstream code;
    GenerateRiscvFromSSA(cycle, code, SSAInputMode::Native);
    auto asm_text = code.str();
    Check(asm_text.find("addi sp") == std::string::npos && asm_text.find("sw ") == std::string::npos &&
          asm_text.find("lw ") == std::string::npos && asm_text.find("mv t0,") != std::string::npos,
          "zero frame cycle");
    auto br = asm_text.find("bnez ");
    Check(br < asm_text.find("mv t0,") && asm_text.find(".Lssa.edge.") != std::string::npos,
          "branch must select path before copying");

    Program p(cycle);
    auto cfg = p.Last();
    auto before = Snapshot(cfg);
    NativeSSA native(cfg, true);
    std::size_t id = 0, trace = 0;
    native.Plan(cfg, {}, id, trace);
    Check(Snapshot(cfg) == before, "machine labels changed SSA CFG");
    auto entry = cfg.blocks.front();
    auto term = cfg.nodes.at(entry).instructions.back();
    term->kind.data.jump.args.len = 0;
    Reject([&] { NativeSSA invalid(cfg, false); }, "argument");

    Program bad("fun @g(@c: i32): i32 { %e: br @c, %a, %b %a: ret 1 %b: ret 2 }");
    auto graph = bad.Last();
    auto& branch = graph.nodes.at(graph.blocks.front()).instructions.front()->kind.data.branch;
    branch.false_bb = branch.true_bb;
    RebuildEdges(graph);
    Reject([&] { NativeSSA invalid(graph, false); }, "unreachable");

    const std::string input = "fun @main(): i32 { %e: ret 1 }";
    setenv("SYSY_ENABLE_NATIVE_SSA", "", 1);
    unsetenv("SYSY_ENABLE_MEM2REG");
    Reject([&] { GenerateRiscv(input, legacy, true); }, "SYSY_ENABLE_MEM2REG");
    setenv("SYSY_ENABLE_MEM2REG", "0", 1);
    unsetenv("SYSY_USE_LSRA");
    Reject([&] { GenerateRiscv(input, legacy, true); }, "SYSY_USE_LSRA");
    setenv("SYSY_DISABLE_PASSES", "1", 1);
    GenerateRiscv(input, legacy, true);
    Check(!legacy.str().empty(), "disable priority");
    std::cout << "Native SSA: verifier, ABI, edge order, CFG snapshot and switches passed\n";
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 1) {
        Test();
        return 0;
    }
    Check(argc == 3, "usage: ssa_codegen native|stack|interpret input.koopa");
    std::ifstream in(argv[2]);
    Check(in.good(), "missing Koopa input");
    std::ostringstream ir;
    ir << in.rdbuf();
    std::string mode(argv[1]);
    if (mode == "interpret") {
        Program p(ir.str());
        auto main_fn = static_cast<koopa_raw_function_t>(p.raw.funcs.buffer[p.raw.funcs.len - 1]);
        return Interpreter{}.Call(main_fn, {}) & 255;
    }
    Check(mode == "native" || mode == "stack", "invalid mode");
    GenerateRiscvFromSSA(ir.str(), std::cout, mode == "native" ? SSAInputMode::Native : SSAInputMode::Stack);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
