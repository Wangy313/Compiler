// 独立测试，链接 analysis/*.cpp、optimization/*.cpp、backend/*.cpp 和 libkoopa。
#include "analysis/cfg.hpp"
#include "analysis/dominance.hpp"
#include "analysis/liveness.hpp"
#include "backend/riscv.hpp"
#include "optimization/inline.hpp"
#include "optimization/pipeline.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using namespace analysis;
using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Values = std::vector<Value>;

const char* ir = R"(
decl @getint(): i32
decl @pair(i32, i32): i32

fun @jump_arg(): i32 {
%entry:
  %a = call @getint()
  jump %join(%a)
%join(%x: i32):
  ret %x
}

fun @branch(@c: i32): i32 {
%entry:
  br @c, %left(10), %right(20)
%left(%x: i32):
  ret %x
%right(%y: i32):
  ret %y
}

fun @diamond(@c: i32): i32 {
%entry:
  br @c, %left, %right
%left:
  jump %merge(10)
%right:
  jump %merge(20)
%merge(%x: i32):
  ret %x
}

fun @loop(@n: i32): i32 {
%entry:
  jump %head(0)
%head(%i: i32):
  %cond = lt %i, @n
  br %cond, %body, %exit
%body:
  %next = add %i, 1
  jump %head(%next)
%exit:
  ret %i
}

fun @many(@p: *[i32, 2], @v: i32): i32 {
%entry:
  jump %join(@v, @p, @v)
%join(%x: i32, %q: *[i32, 2], %y: i32):
  %el = getelemptr %q, 0
  %z = call @pair(%x, %y)
  store %z, %el
  ret %z
}

fun @swap(@a: i32, @b: i32): i32 {
%entry:
  jump %head(@a, @b)
%head(%x: i32, %y: i32):
  br %x, %body, %exit(%y)
%body:
  jump %head(%y, %x)
%exit(%r: i32):
  ret %r
}

fun @dynamic(@c: i32, @d: i32): i32 {
%entry:
  br @c, %left, %right
%left:
  jump %join
%right:
  jump %join
%join:
  ret @c
}

fun @clone(@a: i32, @b: i32): i32 {
%entry:
  jump %dispatch(@a, @b)
%dispatch(%x: i32, %y: i32):
  %r = call @pair(%x, %x)
  br %x, %left(%r, %r), %right(%r, %y)
%left(%l1: i32, %l2: i32):
  ret %l1
%right(%r1: i32, %r2: i32):
  ret %r2
}

fun @identity(@x: i32): i32 {
%entry:
  ret @x
}

fun @inline_case(@v: i32): i32 {
%entry:
  %a = call @identity(@v)
  jump %join(%a)
%join(%x: i32):
  ret %x
}

fun @same(@c: i32): i32 {
%entry:
  br @c, %out, %out
%out:
  ret 0
}
)";

template <typename F>
void Reject(F check, const std::string& diagnostic) {
    try {
        check();
    } catch (const std::exception& e) {
        assert(std::string(e.what()).find(diagnostic) != std::string::npos);
        return;
    }
    assert(false && "expected rejection");
}

Block Find(const ControlFlowGraph& cfg, const std::string& name) {
    for (Block bb : cfg.blocks)
        if (name == bb->name)
            return bb;
    throw std::logic_error("missing block " + name);
}

Edge Jump(const ControlFlowGraph& cfg, Block bb) {
    auto edges = GetOutgoingEdges(cfg, bb);
    assert(edges.size() == 1 && edges[0].kind == EdgeKind::Jump);
    return edges[0];
}

Value At(const koopa_raw_slice_t& slice, std::size_t index) {
    assert(index < slice.len);
    return static_cast<Value>(slice.buffer[index]);
}

// 包括变长实参指向的元素，检测原始值或原始 buffer 被写入。
std::string Snapshot(koopa_raw_function_t func) {
    std::ostringstream out;
    auto snapshot = [&](const koopa_raw_slice_t& slice) {
        for (std::size_t i = 0; i < slice.len; ++i) {
            auto value = At(slice, i);
            out << value << ' ';
            out.write(reinterpret_cast<const char*>(value), sizeof(*value));
            if (value->kind.tag != KOOPA_RVT_BLOCK_ARG_REF)
                for (Value arg : GetAllOperands(value))
                    out << arg << ' ';
        }
    };
    for (std::size_t i = 0; i < func->bbs.len; ++i) {
        auto bb = static_cast<Block>(func->bbs.buffer[i]);
        out.write(reinterpret_cast<const char*>(bb), sizeof(*bb));
        snapshot(bb->params);
        snapshot(bb->insts);
    }
    return out.str();
}

void CheckSlice(const koopa_raw_slice_t& a, const koopa_raw_slice_t& b) {
    assert(a.len == b.len && b.kind == KOOPA_RSIK_VALUE);
    if (a.len)
        assert(b.buffer && a.buffer != b.buffer);
}

void CheckImport(const ControlFlowGraph& cfg) {
    ValidateBlockArguments(cfg);
    assert(cfg.params.size() == cfg.function->params.len);
    for (std::size_t i = 0; i < cfg.params.size(); ++i)
        assert(cfg.params[i] == At(cfg.function->params, i));
    ValueSet parameters;
    for (Block bb : cfg.blocks) {
        const auto& params = GetBlockParams(cfg, bb);
        assert(params.size() == bb->params.len);
        for (std::size_t i = 0; i < params.size(); ++i) {
            Value param = params[i], original = At(bb->params, i);
            assert(param != original && param == &cfg.values.at(original));
            assert(param->kind.tag == KOOPA_RVT_BLOCK_ARG_REF && param->ty == original->ty);
            assert(param->kind.data.block_arg_ref.index == i && parameters.insert(param).second);
            assert(GetBlockParamOwner(cfg, param) == bb && !GetBlockParamOwner(cfg, original));
        }

        const auto& node = cfg.nodes.at(bb);
        assert(node.instructions.size() == bb->insts.len);
        for (std::size_t i = 0; i < node.instructions.size(); ++i) {
            auto inst = node.instructions[i];
            Value raw = At(bb->insts, i);
            assert(inst == &cfg.values.at(raw) && inst != raw);
            assert(inst->kind.tag != KOOPA_RVT_BLOCK_ARG_REF && !GetBlockParamOwner(cfg, inst));
            auto expected = GetAllOperands(raw);
            for (auto& operand : expected)
                if (cfg.values.count(operand))
                    operand = &cfg.values.at(operand);
            assert(GetAllOperands(inst) == expected);

            const auto& a = raw->kind.data;
            const auto& b = inst->kind.data;
            if (inst->kind.tag == KOOPA_RVT_BRANCH) {
                CheckSlice(a.branch.true_args, b.branch.true_args);
                CheckSlice(a.branch.false_args, b.branch.false_args);
            } else if (inst->kind.tag == KOOPA_RVT_JUMP) {
                CheckSlice(a.jump.args, b.jump.args);
            } else if (inst->kind.tag == KOOPA_RVT_CALL) {
                CheckSlice(a.call.args, b.call.args);
            }
        }

        BlockSet targets;
        for (Edge edge : GetOutgoingEdges(cfg, bb)) {
            Block dest = GetEdgeTarget(edge);
            targets.insert(dest);
            const auto& preds = cfg.nodes.at(dest).predecessors;
            assert(std::count(preds.begin(), preds.end(), bb) == 1);
        }
        assert(targets.size() == node.successors.size());
        for (Block target : node.successors)
            assert(targets.count(target));
    }
}

void CheckJump(ControlFlowGraph& cfg) {
    auto entry = cfg.blocks.front(), join = Find(cfg, "%join");
    auto jump = Jump(cfg, entry);
    auto call = cfg.nodes.at(entry).instructions.front();
    assert(GetEdgeArgs(jump) == Values{call} && call != At(entry->insts, 0));
    auto x = GetBlockParams(cfg, join).at(0);
    assert(cfg.nodes.at(join).instructions.back()->kind.data.ret.value == x);
    assert(x->ty->tag == KOOPA_RTT_INT32);
    Reject([&] { SetEdgeArgs(cfg, jump, {At(entry->insts, 0)}); }, "current CFG");
    Reject([&] { GetOperands(jump.terminator); }, "jump arguments");
    Reject([&] { AnalyzeLiveness(cfg); }, "arguments");
    for (bool perf : {false, true})
        Reject([&] { optimization::Pipeline(perf).RunIR(cfg); }, "lowered");
    auto other = BuildCFG(cfg.function);
    assert(!GetBlockParamOwner(other, x));
    Reject([&] { SetEdgeArgs(other, jump, {call}); }, "foreign edge");
}

void CheckBranch(ControlFlowGraph& cfg) {
    auto edges = GetOutgoingEdges(cfg, cfg.blocks.front());
    assert(edges.size() == 2 && edges[0].kind == EdgeKind::True && edges[1].kind == EdgeKind::False);
    auto t = edges[0], f = edges[1];
    assert(GetEdgeTarget(t) == Find(cfg, "%left") && GetEdgeTarget(f) == Find(cfg, "%right"));
    auto ten = GetEdgeArgs(t).at(0), twenty = GetEdgeArgs(f).at(0);
    assert(ten->kind.data.integer.value == 10 && twenty->kind.data.integer.value == 20);
    assert(GetAllOperands(t.terminator) == Values({cfg.params[0], ten, twenty}));
    auto false_buffer = f.terminator->kind.data.branch.false_args.buffer;
    SetEdgeArgs(cfg, t, {twenty});
    assert(GetEdgeArgs(t) == Values{twenty} && GetEdgeArgs(f) == Values{twenty});
    assert(f.terminator->kind.data.branch.false_args.buffer == false_buffer);
    SetEdgeArgs(cfg, f, {ten});
    assert(GetAllOperands(t.terminator) == Values({cfg.params[0], twenty, ten}));
    Reject([&] { GetOperands(t.terminator); }, "branch arguments");
    ValidateBlockArguments(cfg);

    // 即使绕过 SetEdgeArgs，而且两臂的数量、类型都匹配，也不能接受同目标带参分支。
    auto& branch = cfg.nodes.at(cfg.blocks.front()).instructions.back()->kind.data.branch;
    auto right = branch.false_bb;
    branch.false_bb = branch.true_bb;
    Reject([&] { ValidateBlockArguments(cfg); }, "same-target");
    branch.false_bb = right;
    ValidateBlockArguments(cfg);
}

void CheckDiamond(const ControlFlowGraph& cfg) {
    auto l = Find(cfg, "%left"), r = Find(cfg, "%right"), merge = Find(cfg, "%merge");
    auto a = Jump(cfg, l), b = Jump(cfg, r);
    assert(GetEdgeTarget(a) == merge && GetEdgeTarget(b) == merge);
    assert(GetBlockParams(cfg, merge).size() == 1 && GetEdgeArgs(a) != GetEdgeArgs(b));
    auto dom = AnalyzeDominance(cfg);
    assert(dom.frontier.at(l) == BlockSet{merge} && dom.frontier.at(r) == BlockSet{merge});
    assert(dom.ComputeIDF({l, r}) == BlockSet{merge});
}

void CheckLoop(const ControlFlowGraph& cfg) {
    auto head = Find(cfg, "%head"), body = Find(cfg, "%body"), exit = Find(cfg, "%exit");
    auto i = GetBlockParams(cfg, head)[0];
    assert(GetEdgeArgs(Jump(cfg, cfg.blocks.front()))[0]->kind.data.integer.value == 0);
    auto next = cfg.nodes.at(body).instructions.front();
    assert(GetEdgeArgs(Jump(cfg, body)) == Values{next});
    assert(next->kind.data.binary.lhs == i);
    assert(cfg.nodes.at(head).instructions.front()->kind.data.binary.lhs == i);
    assert(cfg.nodes.at(exit).instructions.back()->kind.data.ret.value == i);
    assert(AnalyzeDominance(cfg).frontier.at(head).count(head));

    // 调整导入顺序，让块参数的使用位于定义块之前。
    auto reordered = *cfg.function;
    const void* blocks[] = {cfg.blocks.front(), exit, body, head};
    reordered.bbs.buffer = blocks;
    auto forward = BuildCFG(&reordered);
    CheckImport(forward);
    assert(forward.nodes.at(exit).instructions.back()->kind.data.ret.value ==
           GetBlockParams(forward, head)[0]);
}

void CheckMany(ControlFlowGraph& cfg) {
    auto entry = cfg.blocks.front(), join = Find(cfg, "%join");
    auto edge = Jump(cfg, entry);
    auto p = cfg.params[0], v = cfg.params[1];
    auto params = GetBlockParams(cfg, join);
    assert(params.size() == 3 && params[1]->ty->tag == KOOPA_RTT_POINTER);
    assert(GetEdgeArgs(edge) == Values({v, p, v}));
    const auto& insts = cfg.nodes.at(join).instructions;
    assert(GetAllOperands(insts[1]) == Values({params[0], params[2]}));
    assert(GetAllOperands(insts[2]) == Values({insts[1], insts[0]}));
    Reject([&] { SetEdgeArgs(cfg, edge, {v, v, v}); }, "type mismatch");
    Reject([&] { SetEdgeArgs(cfg, edge, {v, nullptr, v}); }, "type mismatch");
    Reject([&] { SetEdgeArgs(cfg, edge, {v, p}); }, "count mismatch");
    assert(GetEdgeArgs(edge) == Values({v, p, v}));

    // 指针、数组和元素类型均位于不同地址，结构相同则应接受。
    auto pointer = *p->ty;
    auto array = *pointer.data.pointer.base;
    auto scalar = *array.data.array.base;
    pointer.data.pointer.base = &array;
    array.data.array.base = &scalar;
    auto equivalent = *p;
    equivalent.ty = &pointer;
    SetEdgeArgs(cfg, edge, {v, &equivalent, v});
    ValidateBlockArguments(cfg);
    SetEdgeArgs(cfg, edge, {v, p, v});
    ++array.data.array.len;
    Reject([&] { SetEdgeArgs(cfg, edge, {v, &equivalent, v}); }, "type mismatch");

    auto& x = cfg.values.at(At(join->params, 0));
    x.kind.data.block_arg_ref.index = 2;
    Reject([&] { ValidateBlockArguments(cfg); }, "index");
    x.kind.data.block_arg_ref.index = 0;
    ValidateBlockArguments(cfg);
}

void CheckSwap(const ControlFlowGraph& cfg) {
    auto head = Find(cfg, "%head"), body = Find(cfg, "%body");
    const auto& params = GetBlockParams(cfg, head);
    assert(GetEdgeArgs(Jump(cfg, cfg.blocks.front())) == cfg.params);
    assert(GetEdgeArgs(Jump(cfg, body)) == Values({params[1], params[0]}));
    auto term = cfg.nodes.at(head).instructions.back();
    assert(GetAllOperands(term) == Values({params[0], params[1]}));
}

void CheckDynamic(ControlFlowGraph& cfg) {
    auto join = Find(cfg, "%join");
    auto left = Jump(cfg, Find(cfg, "%left")), right = Jump(cfg, Find(cfg, "%right"));
    const auto preds = cfg.nodes.at(join).predecessors;
    auto ret = cfg.nodes.at(join).instructions.front();
    auto a = cfg.params[0], b = cfg.params[1];
    assert(GetEdgeArgs(left).empty() && GetBlockParams(cfg, join).empty());
    SetEdgeArgs(cfg, left, {});
    auto x = AppendBlockParam(cfg, join, a->ty);
    assert(join->params.len == 0 && GetBlockParamOwner(cfg, x) == join);
    Reject([&] { ValidateBlockArguments(cfg); }, "count mismatch");
    Reject([&] { optimization::Pipeline(true).RunIR(cfg); }, "lowered");
    Reject([&] { AnalyzeLiveness(cfg); }, "block parameters");
    SetEdgeArgs(cfg, left, {a});
    Reject([&] { ValidateBlockArguments(cfg); }, "count mismatch");
    SetEdgeArgs(cfg, right, {b});
    ValidateBlockArguments(cfg);
    auto y = AppendBlockParam(cfg, join, b->ty);
    assert(GetBlockParams(cfg, join) == Values({x, y}));
    assert(x->kind.data.block_arg_ref.index == 0 && y->kind.data.block_arg_ref.index == 1);
    SetEdgeArgs(cfg, left, {a, a});
    SetEdgeArgs(cfg, right, {b, a});
    assert(GetEdgeArgs(left) == Values({a, a}) && GetEdgeArgs(right) == Values({b, a}));
    assert(cfg.params == Values({a, b}) && cfg.nodes.at(join).instructions.front() == ret);
    assert(cfg.nodes.at(join).predecessors == preds);
    ValidateBlockArguments(cfg);

    // 人工保留不可达前驱，检查完成状态时也不能遗漏它。
    koopa_raw_basic_block_data_t dead{};
    dead.name = "%dead";
    cfg.blocks.push_back(&dead);
    auto term = cfg.Clone(left.terminator, {});
    cfg.nodes[&dead].instructions.push_back(term);
    RebuildEdges(cfg);
    assert(!AnalyzeDominance(cfg).reachable.count(&dead));
    auto extra = Jump(cfg, &dead);
    ValidateBlockArguments(cfg);
    auto z = AppendBlockParam(cfg, join, a->ty);
    SetEdgeArgs(cfg, left, {a, a, b});
    SetEdgeArgs(cfg, right, {b, a, a});
    Reject([&] { ValidateBlockArguments(cfg); }, "count mismatch");
    SetEdgeArgs(cfg, extra, {a, b, a});
    assert(GetBlockParamOwner(cfg, z) == join);
    ValidateBlockArguments(cfg);
    term->kind.data.jump.target = nullptr;
    Reject([&] { ValidateBlockArguments(cfg); }, "missing edge target");
    term->kind.data.jump.target = join;
    cfg.nodes[&dead].instructions.back() = cfg.Clone(term, {});
    Reject([&] { SetEdgeArgs(cfg, extra, {a, b, a}); }, "stale");
    cfg.nodes.erase(&dead);
    cfg.blocks.pop_back();
    RebuildEdges(cfg);
    ValidateBlockArguments(cfg);
}

void CheckClones(ControlFlowGraph& cfg) {
    auto dispatch = Find(cfg, "%dispatch");
    const auto& params = GetBlockParams(cfg, dispatch);
    auto x = params[0], y = params[1];
    const auto& insts = cfg.nodes.at(dispatch).instructions;
    auto call = insts.front(), branch = insts.back();
    auto jump = Jump(cfg, cfg.blocks.front()).terminator;
    assert(GetAllOperands(branch) == Values({x, call, call, call, y}));
    assert(GetAllOperands(call) == Values({x, x}));
    auto copy_call = cfg.Clone(call, {{x, y}});
    auto copy_br = cfg.Clone(branch, {{x, y}, {call, copy_call}, {y, x}});
    auto copy_jump = cfg.Clone(jump, {{cfg.params[0], cfg.params[1]}});
    CheckSlice(call->kind.data.call.args, copy_call->kind.data.call.args);
    CheckSlice(jump->kind.data.jump.args, copy_jump->kind.data.jump.args);
    CheckSlice(branch->kind.data.branch.true_args, copy_br->kind.data.branch.true_args);
    CheckSlice(branch->kind.data.branch.false_args, copy_br->kind.data.branch.false_args);
    assert(GetAllOperands(copy_call) == Values({y, y}));
    assert(GetAllOperands(copy_br) == Values({y, copy_call, copy_call, copy_call, x}));
    assert(GetAllOperands(copy_jump) == Values({cfg.params[1], cfg.params[1]}));
    RemapOperands(cfg, *copy_call, {{y, x}});
    RemapOperands(cfg, *copy_br, {{copy_call, y}, {x, y}, {y, x}});
    RemapOperands(cfg, *copy_jump, {{cfg.params[1], cfg.params[0]}});
    assert(GetAllOperands(copy_call) == Values({x, x}));
    assert(GetAllOperands(copy_br) == Values({x, y, y, y, y}));
    assert(GetAllOperands(copy_jump) == Values({cfg.params[0], cfg.params[0]}));
    assert(GetAllOperands(branch) == Values({x, call, call, call, y}));
    assert(GetAllOperands(call) == Values({x, x}));
    assert(GetAllOperands(jump) == cfg.params);
    // 从 raw 终结指令直接克隆也必须取得当前图的局部定义。
    assert(GetAllOperands(cfg.Clone(At(dispatch->insts, 1), {})) == GetAllOperands(branch));
}

void CheckInline(ControlFlowGraph& cfg) {
    auto entry = cfg.blocks.front();
    auto call = cfg.nodes.at(entry).instructions.front();
    auto edge = Jump(cfg, entry);
    assert(GetEdgeArgs(edge) == Values{call});
    // 只回归删除 call 后边实参的重写，不通过生产管线执行 SSA 优化。
    bool changed = optimization::InlineSmallFunctions(cfg);
    assert(changed && cfg.nodes.at(entry).instructions.size() == 1);
    assert(GetEdgeArgs(edge) == Values{cfg.params[0]});
    ValidateBlockArguments(cfg);
}

void CheckSameTarget(ControlFlowGraph& cfg) {
    auto entry = cfg.blocks.front(), out = Find(cfg, "%out");
    auto edges = GetOutgoingEdges(cfg, entry);
    assert(edges.size() == 2 && edges[0].kind != edges[1].kind);
    assert(GetEdgeTarget(edges[0]) == out && GetEdgeTarget(edges[1]) == out);
    assert(cfg.nodes.at(entry).successors.size() == 1 && cfg.nodes.at(out).predecessors.size() == 1);
    for (auto edge : edges)
        SetEdgeArgs(cfg, edge, {});
    ValidateBlockArguments(cfg);
    AppendBlockParam(cfg, out, cfg.params[0]->ty);
    for (auto edge : edges) {
        Reject([&] { SetEdgeArgs(cfg, edge, cfg.params); }, "same-target");
        assert(GetEdgeArgs(edge).empty());
    }
    Reject([&] { ValidateBlockArguments(cfg); }, "count mismatch");
}

void Stress(ControlFlowGraph& cfg) {
    auto dispatch = Find(cfg, "%dispatch");
    auto edges = GetOutgoingEdges(cfg, dispatch);
    auto left = GetEdgeTarget(edges[0]);
    auto x = GetBlockParams(cfg, dispatch)[0], y = GetBlockParams(cfg, dispatch)[1];
    auto first = GetBlockParams(cfg, left).front();
    auto jump = Jump(cfg, cfg.blocks.front());
    auto call = cfg.nodes.at(dispatch).instructions.front();
    auto branch = edges[0].terminator;
    auto other_buffer = branch->kind.data.branch.false_args.buffer;
    auto call_buffer = call->kind.data.call.args.buffer;
    auto jump_buffer = jump.terminator->kind.data.jump.args.buffer;
    auto args = GetEdgeArgs(edges[0]);
    std::vector<Value> copies;
    for (int i = 0; i < 4096; ++i) {
        auto param = AppendBlockParam(cfg, left, x->ty);
        assert(param->kind.data.block_arg_ref.index == args.size());
        args.push_back(i % 2 ? x : y);
        if ((i & (i + 1)) == 0)
            SetEdgeArgs(cfg, edges[0], args);
        auto copy = cfg.Clone(call, {{x, y}});
        RemapOperands(cfg, *copy, {{y, x}});
        copies.push_back(copy);
        cfg.Clone(jump.terminator, {});
        cfg.Clone(branch, {{call, copy}});
    }

    ControlFlowGraph moved(std::move(cfg));
    ValidateBlockArguments(moved);
    assert(GetBlockParams(moved, left).front() == first);
    assert(GetBlockParamOwner(moved, first) == left);
    assert(other_buffer == branch->kind.data.branch.false_args.buffer);
    assert(call_buffer == call->kind.data.call.args.buffer);
    assert(jump_buffer == jump.terminator->kind.data.jump.args.buffer);
    assert(GetEdgeArgs(edges[0]) == args && GetEdgeArgs(edges[1]) == Values({call, y}));
    assert(GetEdgeArgs(jump) == moved.params);
    for (Value copy : copies)
        assert(GetAllOperands(copy) == Values({x, x}));
    SetEdgeArgs(moved, edges[1], {y, y});
    assert(GetEdgeArgs(edges[0]) == args && GetEdgeArgs(edges[1]) == Values({y, y}));
    ValidateBlockArguments(moved);
}

} // namespace

int main() {
    koopa_program_t program;
    auto status = koopa_parse_from_string(ir, &program);
    assert(status == KOOPA_EC_SUCCESS);
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);
    int checked = 0;
    for (std::size_t i = 0; i < raw.funcs.len; ++i) {
        auto func = static_cast<koopa_raw_function_t>(raw.funcs.buffer[i]);
        if (!func->bbs.len)
            continue;
        const auto before = Snapshot(func);
        auto cfg = BuildCFG(func);
        CheckImport(cfg);
        std::string name = func->name;
        if (name == "@jump_arg")
            CheckJump(cfg);
        else if (name == "@branch")
            CheckBranch(cfg);
        else if (name == "@diamond")
            CheckDiamond(cfg);
        else if (name == "@loop")
            CheckLoop(cfg);
        else if (name == "@many")
            CheckMany(cfg);
        else if (name == "@swap")
            CheckSwap(cfg);
        else if (name == "@dynamic")
            CheckDynamic(cfg);
        else if (name == "@clone") {
            CheckClones(cfg);
            Stress(cfg);
        } else if (name == "@inline_case")
            CheckInline(cfg);
        else if (name == "@same")
            CheckSameTarget(cfg);
        assert(Snapshot(func) == before);
        ++checked;
    }
    assert(checked == 11);
    koopa_delete_raw_program_builder(builder);

    for (bool perf : {false, true}) {
        std::ostringstream output;
        Reject([&] { riscv_backend::GenerateRiscv(ir, output, perf); }, "lowered");
        assert(output.str().empty());
    }
    std::cout << "Block argument tests passed\n";
}
