#include "analysis/liveness.hpp"
#include "optimization/constant_propagation.hpp"
#include "optimization/dce.hpp"
#include "optimization/pass_manager.hpp"
#include "optimization/simplify_cfg.hpp"

#include <cassert>
#include <string>

using analysis::ControlFlowGraph;

static const char* ir = R"(
decl @touch(*i32)

fun @cascade(): i32 {
%entry:
  %x = alloc i32
  store 2, %x
  %a = load %x
  %b = mul %a, 3
  %c = eq %b, 6
  br %c, %yes, %no
%yes:
  store 42, %x
  jump %end
%no:
  store 1, %x
  br 1, %no, %end
%end:
  %v = load %x
  ret %v
}

fun @join(@flag: i32): i32 {
%entry:
  %x = alloc i32
  %y = alloc i32
  br @flag, %one, %two
%one:
  store 7, %x
  store 1, %y
  jump %end
%two:
  store 7, %x
  store 2, %y
  jump %end
%end:
  %a = load %x
  %b = load %y
  %v = add %a, %b
  ret %v
}

fun @loop(): i32 {
%entry:
  %x = alloc i32
  store 0, %x
  jump %test
%test:
  %i = load %x
  %c = lt %i, 3
  br %c, %body, %end
%body:
  %next = add %i, 1
  store %next, %x
  jump %test
%end:
  ret %i
}

fun @escape(): i32 {
%entry:
  %x = alloc i32
  store 7, %x
  call @touch(%x)
  %v = load %x
  ret %v
}

fun @arithmetic(): i32 {
%entry:
  %a = add 2147483647, 1
  %b = div %a, -1
  %c = mod -7, 3
  %d = sub %b, %c
  %v = div %d, 0
  ret %v
}
)";

int main() {
    koopa_program_t program;
    auto status = koopa_parse_from_string(ir, &program);
    assert(status == KOOPA_EC_SUCCESS);
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);

    optimization::PassManager<ControlFlowGraph> passes(
        [](const ControlFlowGraph& cfg) { return cfg.blocks.size(); });
    passes.Add("ConstProp", optimization::PropagateConstants);
    passes.Add("SimplifyCFG", optimization::SimplifyCFG);
    passes.Add("DCE", optimization::EliminateDeadCode);

    int checked = 0;
    for (unsigned i = 0; i < raw.funcs.len; ++i) {
        auto func = static_cast<koopa_raw_function_t>(raw.funcs.buffer[i]);
        if (!func->bbs.len)
            continue;
        auto cfg = analysis::BuildCFG(func);
        passes.RunUntilStable(cfg);
        assert(!passes.Run(cfg));
        assert(cfg.blocks.size() == cfg.nodes.size());
        analysis::AnalyzeLiveness(cfg);
        const auto& end = cfg.nodes.at(cfg.blocks.back());
        auto value = end.instructions.back()->kind.data.ret.value;
        std::string name = func->name;
        if (name == "@cascade") {
            // 首轮剪枝后才可传播 42，原始 Koopa 数据应保持不变。
            assert(cfg.blocks.size() == 1 && end.instructions.size() == 1);
            assert(end.predecessors.empty() && end.successors.empty());
            assert(value->kind.tag == KOOPA_RVT_INTEGER && value->kind.data.integer.value == 42);
            auto original = analysis::BuildCFG(func);
            assert(original.blocks.size() == 4);
            assert(original.nodes.at(original.blocks.front()).successors.size() == 2);
        } else if (name == "@join") {
            assert(end.predecessors.size() == 2 && value->kind.tag == KOOPA_RVT_BINARY);
            auto lhs = value->kind.data.binary.lhs;
            assert(lhs->kind.tag == KOOPA_RVT_INTEGER && lhs->kind.data.integer.value == 7);
            assert(value->kind.data.binary.rhs->kind.tag == KOOPA_RVT_LOAD);
        } else if (name == "@loop") {
            assert(cfg.blocks.size() == 4 && value->kind.tag == KOOPA_RVT_LOAD);
            assert(cfg.nodes.at(cfg.blocks[1]).predecessors.size() == 2);
        } else if (name == "@escape") {
            assert(value->kind.tag == KOOPA_RVT_LOAD);
            auto call = end.instructions.at(2);
            assert(call->kind.tag == KOOPA_RVT_CALL);
            assert(call->kind.data.call.args.buffer[0] == end.instructions.front());
        } else if (name == "@arithmetic") {
            assert(value->kind.tag == KOOPA_RVT_BINARY && value->kind.data.binary.op == KOOPA_RBO_DIV);
            auto lhs = value->kind.data.binary.lhs;
            assert(lhs->kind.tag == KOOPA_RVT_INTEGER && lhs->kind.data.integer.value == -2147483647);
        }
        ++checked;
    }
    assert(checked == 5);
    koopa_delete_raw_program_builder(builder);
}
