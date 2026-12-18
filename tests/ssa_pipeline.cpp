// 生产 SSA 组合阶段。即使定义 NDEBUG，测试和后端边界检查也应生效。
#include "analysis/ir_dump.hpp"
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"
#include "backend/linear_scan.hpp"
#include "backend/riscv.hpp"
#include "optimization/pipeline.hpp"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using namespace analysis;
using optimization::Pipeline;

void Check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

void Switch(const char* key, bool enabled) {
    if (enabled)
        setenv(key, "1", 1);
    else
        unsetenv(key);
}

struct Function {
    koopa_raw_program_builder_t builder = koopa_new_raw_program_builder();
    koopa_raw_function_t fn;

    explicit Function(const char* ir) {
        koopa_program_t program;
        Check(koopa_parse_from_string(ir, &program) == KOOPA_EC_SUCCESS, "parse");
        auto raw = koopa_build_raw_program(builder, program);
        koopa_delete_program(program);
        fn = static_cast<koopa_raw_function_t>(raw.funcs.buffer[0]);
    }
    ~Function() { koopa_delete_raw_program_builder(builder); }
    Function(const Function&) = delete;
    Function& operator=(const Function&) = delete;
};

std::string Dump(const ControlFlowGraph& cfg) {
    std::ostringstream s;
    DumpIR(cfg, s);
    return s.str();
}

// %entry -> %head 为带参关键边，另有 %body -> %head 回边。
const char* loop = R"(
fun @loop(@n: i32): i32 {
%entry:
  %x = alloc i32
  store @n, %x
  br @n, %head, %zero
%zero:
  ret 0
%head:
  %i = load %x
  br %i, %body, %end
%body:
  %next = sub %i, 1
  store %next, %x
  jump %head
%end:
  ret %i
})";

void CheckPipeline() {
    Function input(loop);
    auto cfg = BuildCFG(input.fn);
    auto original = Dump(cfg);
    auto alloc = cfg.nodes.at(cfg.blocks.front()).instructions.front();
    auto head = GetEdgeTarget(GetOutgoingEdges(cfg, cfg.blocks.front()).front());
    auto load = cfg.nodes.at(head).instructions.front();
    Check(load->kind.tag == KOOPA_RVT_LOAD, "loop head load");
    Pipeline(true).RunIR(cfg);
    ControlFlowGraph moved(std::move(cfg));
    VerifyLoweredCFG(moved);
    Check(moved.generated_blocks.size() == 1, "one edge block expected");
    auto edge = &moved.generated_blocks.front().data;
    const auto& insts = moved.nodes.at(edge).instructions;
    Check(insts.size() == 2 && insts[0]->kind.tag == KOOPA_RVT_STORE &&
          insts[1]->kind.tag == KOOPA_RVT_JUMP, "edge not lowered");
    auto uses = BuildUseDef(moved);
    Check(!uses.HasUses(alloc) && !uses.HasUses(load), "stale local reference");
    auto slot = insts[0]->kind.data.store.dest;
    Check(slot != alloc && uses.HasUses(slot), "missing new slot");
    auto live = AnalyzeLiveness(moved);
    auto intervals = BuildLiveIntervals(moved, live);
    Check(live.blocks.count(edge) && intervals.positions.count(insts[0]), "stale CFG analysis");
    riscv_backend::AllocateLinearScan(intervals);
    riscv_backend::AllocateMixedLinearScan(intervals, {});
    Check(Dump(BuildCFG(input.fn)) == original, "raw IR changed");

    // 关闭 SimplifyCFG 后保留一个不可达块。提升必须跳过整个函数。
    Switch("SYSY_DISABLE_SIMPLIFY_CFG", true);
    auto unreachable = BuildCFG(input.fn);
    auto& br = unreachable.nodes.at(unreachable.blocks.front()).instructions.back()->kind.data.branch;
    br.false_bb = br.true_bb;
    RebuildEdges(unreachable);
    Pipeline(true).RunIR(unreachable);
    Check(VerifyLoweredCFG(unreachable).unreachable.size() == 1, "unreachable block lost");
    Check(Dump(unreachable).find("alloc i32") != std::string::npos &&
          unreachable.generated_blocks.empty(), "unreachable CFG promoted");
    Switch("SYSY_DISABLE_SIMPLIFY_CFG", false);
}

void Reject(const std::string& ir, const std::string& message) {
    std::ostringstream out;
    try {
        riscv_backend::GenerateRiscv(ir, out, true);
    } catch (const std::exception& e) {
        Check(out.str().empty(), "output after failed transform");
        Check(std::string(e.what()).find(message) != std::string::npos, e.what());
        return;
    }
    throw std::runtime_error("invalid input accepted");
}

void CheckFailures() {
    Switch("SYSY_VERIFY_IR", false);
    Reject(R"(
fun @input(): i32 {
%entry:
  jump %end(1)
%end(%x: i32):
  ret %x
})", "lowered");
    // xor 属于合法 Koopa 运算，但超出当前后端能力。在提升完成后触发消解预检错误。
    auto unsupported = std::string(loop);
    unsupported.replace(unsupported.find("sub %i"), 3, "xor");
    Reject(unsupported, "unsupported backend binary operator");
}

void RepeatedCodeGen() {
    // 多个跨调用活跃值，使两种 LSRA 均发生溢出。
    std::ostringstream ir;
    ir << "decl @getint(): i32\nfun @pressure(): i32 {\n%entry:\n";
    for (int i = 0; i < 32; ++i)
        ir << "  %v" << i << " = call @getint()\n";
    ir << "  %s0 = add %v0, 0\n";
    for (int i = 1; i < 32; ++i)
        ir << "  %s" << i << " = add %s" << i - 1 << ", %v" << i << "\n";
    ir << "  ret %s31\n}\n" << loop;
    for (int mode = 0; mode < 3; ++mode) {
        Switch("SYSY_USE_LSRA", mode != 0);
        Switch("SYSY_USE_MIXED_LSRA", mode == 2);
        std::string first;
        for (int n = 0; n < 8; ++n) {
            Switch("SYSY_VERIFY_IR", n % 2);
            std::ostringstream out;
            riscv_backend::GenerateRiscv(ir.str(), out, true);
            if (!n)
                first = out.str();
            Check(!first.empty() && first == out.str(), "non-deterministic code generation");
        }
    }

    // V5.6 的显式回调仍看到原七个 Pass 的结果，避免二次提升。
    bool called = false;
    std::ostringstream out;
    riscv_backend::GenerateRiscvWithTransform(loop, out, true, [&](ControlFlowGraph& cfg) {
        Check(cfg.generated_blocks.empty() && Dump(cfg).find("%x = alloc") != std::string::npos,
              "SSA ran before explicit transform");
        called = true;
    });
    Check(called, "external transform missing");
}
} // namespace

int main() {
    Switch("SYSY_ENABLE_MEM2REG", true);
    CheckPipeline();
    CheckFailures();
    RepeatedCodeGen();
    std::cout << "Production SSA pipeline tests passed\n";
}
