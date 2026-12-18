// 链接 analysis/*.cpp、optimization/*.cpp、backend/*.cpp 与 libkoopa。
#include "analysis/ir_dump.hpp"
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"
#include "optimization/constant_propagation.hpp"
#include "optimization/dce.hpp"
#include "optimization/inline.hpp"
#include "optimization/loops.hpp"

#include <cassert>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace analysis;
using namespace optimization;
using Value = koopa_raw_value_t;
using Block = koopa_raw_basic_block_t;
using Functions = std::unordered_map<std::string, koopa_raw_function_t>;

const char* ir = R"(
global @g = alloc i32, 0
decl @read(*i32): i32

fun @diamond(@c: i32, @p: *i32): i32 {
%entry:
  br @c, %left, %right
%left:
  %a = add @c, 2
  jump %join(%a)
%right:
  %b = sub @c, 2
  jump %join(%b)
%join(%x: i32):
  ret %x
}

fun @loops(@n: i32): i32 {
%entry:
  jump %outer(1, 2, 3)
%outer(%a: i32, %b: i32, %c: i32):
  br @n, %inner(%a, %b), %exit(%c)
%inner(%x: i32, %y: i32):
  br %x, %swap, %test
%swap:
  jump %inner(%y, %x)
%test:
  br %y, %first, %second
%first:
  jump %outer(%b, %c, %a)
%second:
  %next = add %x, %c
  jump %outer(%next, %a, %b)
%exit(%r: i32):
  ret %r
}

fun @memory(@a: *[i32, 2], @i: i32): i32 {
%entry:
  %slot = alloc i32
  store @i, %slot
  %row = getptr @a, @i
  %ptr = getelemptr %row, 0
  %v = load %slot
  %u = call @read(%ptr)
  %sum = add %v, %u
  store %sum, @g
  ret %sum
}

fun @inc(@arg: i32): i32 {
%entry:
  %x = add @arg, 1
  ret %x
}

fun @fold(@unused: i32, @live: i32): i32 {
%entry:
  %constant = mul 6, 7
  %v = call @inc(@live)
  %sum = add %v, %constant
  ret %sum
}

fun @count(@n: i32): i32 {
%entry:
  %i = alloc i32
  store 0, %i
  jump %head
%head:
  %test = load %i
  %c = lt %test, 3
  br %c, %body, %exit
%body:
  %v = load %i
  %prod = mul %v, 7
  %inv = mul @n, 9
  %sum = add %prod, %inv
  store %sum, @g
  %next = add %v, 1
  store %next, %i
  jump %head
%exit:
  %r = load @g
  ret %r
}

fun @void() {
%entry:
  ret
}
)";

std::string Dump(const ControlFlowGraph& cfg) {
    std::ostringstream first, second;
    DumpIR(cfg, first);
    DumpIR(cfg, second);
    assert(first.str() == second.str());
    return first.str();
}

template <typename F>
void Reject(const std::string& expected, F verify) {
    try {
        verify();
        assert(false);
    } catch (const std::exception& e) {
        if (std::string(e.what()).find(expected) == std::string::npos) {
            std::cerr << "Expected " << expected << ", got " << e.what() << '\n';
            throw;
        }
    }
}

void CheckSSA(const Functions& f) {
    auto cfg = BuildCFG(f.at("@diamond"));
    assert(VerifySSA(cfg).unreachable.empty());
    Reject("lowered", [&] { VerifyLoweredCFG(cfg); });
    auto text = Dump(cfg);
    assert(text.find("jump %join(%a)") != std::string::npos);
    assert(text.find("%join(%x: i32):\n  ret %x") != std::string::npos);
    // 只从当前表查询参数。清空参数和两条入边后，raw 块仍保留旧签名。
    auto entry = cfg.blocks.front();
    auto left = cfg.nodes.at(entry).successors.front();
    auto join = cfg.nodes.at(left).successors.front();
    auto param = GetBlockParams(cfg, join).front();
    assert(ReplaceAllUsesWith(cfg, param, cfg.params.front()) == 1);
    cfg.nodes.at(join).params.clear();
    cfg.param_owners.erase(param);
    for (Block pred : cfg.nodes.at(join).predecessors)
        SetEdgeArgs(cfg, GetOutgoingEdges(cfg, pred).front(), {});
    assert(join->params.len == 1);
    VerifyLoweredCFG(cfg);
    cfg.nodes.at(join).instructions.back()->kind.data.ret.value = param;
    Reject("missing definition", [&] { VerifyLoweredCFG(cfg); });

    auto loops = BuildCFG(f.at("@loops"));
    assert(VerifySSA(loops).unreachable.empty());
    text = Dump(loops);
    assert(text.find("br @n, %inner(%a, %b), %exit(%c)") != std::string::npos);
    assert(text.find("jump %inner(%y, %x)") != std::string::npos);
    assert(text.find("jump %outer(%b, %c, %a)") != std::string::npos);

    auto memory = BuildCFG(f.at("@memory"));
    VerifyLoweredCFG(memory);
    text = Dump(memory);
    assert(text.find("@a: *[i32, 2]") != std::string::npos);
    assert(text.find("call @read(%ptr)") != std::string::npos);
    assert(text.find("store %sum, @g") != std::string::npos);
    auto empty = BuildCFG(f.at("@void"));
    VerifyLoweredCFG(empty);
    assert(Dump(empty).find("fun @void() {\n%entry:\n  ret\n}") != std::string::npos);
}

void CheckPasses(const Functions& f) {
    auto cfg = BuildCFG(f.at("@fold"));
    auto& insts = cfg.nodes.at(cfg.blocks.front()).instructions;
    auto folded = insts.front();
    auto unused = cfg.params.front();
    assert(PropagateConstants(cfg));
    VerifyLoweredCFG(cfg);
    assert(folded->kind.tag == KOOPA_RVT_INTEGER && BuildUseDef(cfg).HasUses(folded));
    assert(Dump(cfg).find("add %v, 42") != std::string::npos);
    assert(EliminateDeadCode(cfg));
    VerifyLoweredCFG(cfg);
    assert(cfg.params.size() == 1 && cfg.params[0]->kind.data.func_arg_ref.index == 1);
    assert(Dump(cfg).find("@fold(@unused: i32, @live: i32)") != std::string::npos);
    assert(ReplaceAllUsesWith(cfg, folded, insts[1]) == 1);
    Reject("use before definition", [&] { VerifySSA(cfg); });
    insts[1]->kind.data.binary.rhs = unused;
    Reject("missing definition", [&] { VerifySSA(cfg); });
    insts[1]->kind.data.binary.rhs = folded;
    assert(InlineSmallFunctions(cfg));
    VerifyLoweredCFG(cfg);
    auto text = Dump(cfg);
    assert(!insts.front()->name && text.find("call") == std::string::npos);
    assert(text.find("%v0 = add @live, 1") != std::string::npos);
    assert(text.find("add %v0, 42") != std::string::npos);
    assert(text.find("mul") == std::string::npos);

    for (auto pass : {UnrollSmallLoops, ReduceInductionVariables, HoistLoopInvariants}) {
        auto loop = BuildCFG(f.at("@count"));
        VerifyLoweredCFG(loop);
        assert(pass(loop));
        VerifyLoweredCFG(loop);
        auto dump = Dump(loop);
        if (pass == UnrollSmallLoops)
            assert(dump.find("%v1 = mul %v0, 7") != std::string::npos);
    }
}

void CheckStructure(const Functions& f) {
    auto cfg = BuildCFG(f.at("@diamond"));
    auto entry = cfg.blocks.front();
    auto& block = cfg.nodes.at(entry);
    auto& br = block.instructions.back()->kind.data.branch;
    auto left = br.true_bb;
    auto right = br.false_bb;
    auto& arm = cfg.nodes.at(left);
    auto& insts = arm.instructions;
    auto& jump = insts.back()->kind.data.jump;
    auto join = jump.target;
    auto param = GetBlockParams(cfg, join)[0];
    auto check = [&](const char* reason) { Reject(reason, [&] { VerifyCFG(cfg); }); };
    cfg.blocks.push_back(left);
    check("duplicate block");
    cfg.blocks.pop_back();
    auto saved = insts;
    insts.clear();
    check("empty basic block");
    insts.push_back(saved.front());
    check("missing terminator");
    insts = saved;
    insts.insert(insts.begin(), saved.back());
    check("non-final terminator");
    insts = saved;
    jump.target = nullptr;
    check("missing edge target");
    jump.target = join;
    auto successors = block.successors;
    block.successors.clear();
    check("successors");
    assert(block.successors.empty());
    block.successors = successors;
    block.successors.push_back(right);
    check("duplicate adjacency");
    block.successors.pop_back();
    arm.predecessors.clear();
    check("predecessors");
    arm.predecessors.push_back(entry);
    auto node = cfg.nodes.extract(right);
    check("missing from nodes");
    cfg.nodes.insert(std::move(node));
    cfg.param_owners[param] = left;
    check("parameter or index");
    cfg.param_owners[param] = join;
    auto raw_param = static_cast<Value>(join->params.buffer[0]);
    auto& index = cfg.values.at(raw_param).kind.data.block_arg_ref.index;
    index = 1;
    check("parameter or index");
    index = 0;
    ++jump.args.len;
    check("argument count");
    --jump.args.len;
    auto& buffer = cfg.operand_slices.at(&jump.args);
    auto old = buffer.front();
    buffer.front() = cfg.params[1];
    check("argument type mismatch");
    buffer.front() = old;
    VerifySSA(cfg);
    AppendBlockParam(cfg, join, param->ty);
    check("argument count mismatch");
}

void CheckDefinitions(const Functions& f) {
    auto cfg = BuildCFG(f.at("@diamond"));
    auto other = BuildCFG(f.at("@inc"));
    auto& br = cfg.nodes.at(cfg.blocks.front()).instructions.back()->kind.data.branch;
    auto left = br.true_bb, right = br.false_bb;
    auto& arm = cfg.nodes.at(left).instructions;
    auto& peer = cfg.nodes.at(right).instructions;
    auto edge = GetOutgoingEdges(cfg, left).front();
    auto join = GetEdgeTarget(edge);
    auto& result = cfg.nodes.at(join).instructions.back()->kind.data.ret.value;
    auto param = result;
    auto a = arm[0], b = peer[0];
    auto check = [&](const char* reason) { Reject(reason, [&] { VerifySSA(cfg); }); };
    arm.insert(arm.begin(), a);
    check("duplicate instruction");
    arm.erase(arm.begin());
    result = a;
    check("does not dominate");
    result = param;
    SetEdgeArgs(cfg, edge, {b});
    check("does not dominate");
    SetEdgeArgs(cfg, edge, {a});
    arm.erase(arm.begin());
    check("missing definition");
    arm.insert(arm.begin(), a);
    result = static_cast<Value>(left->insts.buffer[0]);
    check("unmapped raw local");
    result = static_cast<Value>(join->params.buffer[0]);
    check("unmapped raw local");
    result = other.nodes.at(other.blocks.front()).instructions.front();
    check("missing definition");
    result = other.params.front();
    check("missing definition");
    result = cfg.params[1];
    check("return type mismatch");
    result = param;
    auto cond = br.cond;
    br.cond = cfg.params[1];
    check("invalid branch type");
    br.cond = cond;
    VerifySSA(cfg);

    // 改为同目标无参分支，使右臂不可达。结构、引用和类型仍须合法。
    br.false_bb = left;
    RebuildEdges(cfg);
    assert(VerifySSA(cfg).unreachable == std::vector<Block>{right});
    b->kind.data.binary.lhs = cfg.params[1];
    check("invalid binary type");
    b->kind.data.binary.lhs = other.params[0];
    check("missing definition");
    b->kind.data.binary.lhs = cond;
    peer.pop_back();
    check("missing terminator");
}

void CheckTypes(const Functions& f) {
    auto cfg = BuildCFG(f.at("@memory"));
    auto& v = cfg.nodes.at(cfg.blocks.front()).instructions;
    auto check = [&](const char* reason) { Reject(reason, [&] { VerifySSA(cfg); }); };
    auto i = cfg.params[1];
    auto slot = v[0], store = v[1], row = v[2], ptr = v[3], load = v[4], call = v[5];
    auto scalar_ptr = slot->ty;
    slot->ty = i->ty;
    check("expected pointer");
    auto equivalent = *scalar_ptr;
    slot->ty = &equivalent;
    VerifySSA(cfg);
    store->kind.data.store.value = slot;
    check("invalid store type");
    store->kind.data.store.value = i;
    row->kind.data.get_ptr.index = slot;
    check("invalid getptr type");
    row->kind.data.get_ptr.index = i;
    ptr->kind.data.get_elem_ptr.src = slot;
    check("invalid getelemptr type");
    ptr->kind.data.get_elem_ptr.src = row;
    load->kind.data.load.src = row;
    check("invalid load type");
    load->kind.data.load.src = slot;
    auto& args = cfg.operand_slices.at(&call->kind.data.call.args);
    args[0] = i;
    check("call argument type");
    args[0] = slot;
    VerifySSA(cfg);
    Reject("bare allocation", [&] { VerifyLoweredCFG(cfg); });
    args[0] = ptr;
    auto& callee = call->kind.data.call.callee;
    auto read = callee;
    callee = f.at("@void");
    check("call argument count");
    callee = read;
    call->ty = scalar_ptr;
    check("call result type");
    call->ty = i->ty;
    auto& value = v[6]->kind.data.binary.lhs;
    value = v[6];
    check("use before definition");
    value = load;
    std::swap(v[5], v[6]);
    check("use before definition");
    std::swap(v[5], v[6]);
    auto& undef = cfg.generated.emplace_back();
    undef.ty = i->ty;
    undef.kind.tag = KOOPA_RVT_UNDEF;
    value = &undef;
    check("unsupported undef");
    value = load;
    VerifyLoweredCFG(cfg);
}

} // namespace

int main() {
    koopa_program_t program;
    auto status = koopa_parse_from_string(ir, &program);
    assert(status == KOOPA_EC_SUCCESS);
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);
    Functions functions;
    for (std::size_t i = 0; i < raw.funcs.len; ++i) {
        auto fn = static_cast<koopa_raw_function_t>(raw.funcs.buffer[i]);
        functions.emplace(fn->name, fn);
    }
    CheckSSA(functions);
    CheckPasses(functions);
    CheckStructure(functions);
    CheckDefinitions(functions);
    CheckTypes(functions);
    koopa_delete_raw_program_builder(builder);
    std::cout << "Verifier and IR dump tests passed\n";
}
