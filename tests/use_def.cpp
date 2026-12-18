// 链接 analysis/{cfg,dominance,verify,use_def}.cpp 与 libkoopa。
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"

#include <cassert>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {

using namespace analysis;
using Value = koopa_raw_value_t;
using Values = std::vector<Value>;

const char* ir = R"(
global @g = alloc i32, 0
decl @pair(i32, i32): i32

fun @test(@a: i32, @b: i32, @p: *[i32, 2]): i32 {
%entry:
  %slot = alloc i32
  store @a, %slot
  %v = load %slot
  %ptr = getptr @p, @a
  %el = getelemptr %ptr, @b
  store %v, %el
  %t = add %v, %v
  %u = call @pair(%t, %t)
  store %u, @g
  br %t, %l(%t, %t), %r(%t)
%l(%x: i32, %y: i32):
  %w = add %x, 3
  jump %join(%w, %t)
%r(%z: i32):
  jump %join(%t, %z)
%join(%i: i32, %j: i32):
  br %i, %body, %exit
%body:
  jump %join(%j, %i)
%exit:
  ret %j
}

fun @chain(@a: i32, @b: i32, @c: i32): i32 {
%entry:
  %d = add @a, @b
  %e = mul %d, @c
  ret @c
}
)";

void ExpectInvalid(ControlFlowGraph& cfg, const ValueMap& map) {
    try {
        ReplaceUses(cfg, map);
        assert(false);
    } catch (const std::invalid_argument&) {
    }
}

void CheckUses(koopa_raw_function_t fn) {
    auto cfg = BuildCFG(fn);
    VerifySSA(cfg);
    auto entry = cfg.blocks.front();
    auto& insts = cfg.nodes.at(entry).instructions;
    auto slot = insts[0], v = insts[2], t = insts[6], call = insts[7], br = insts[9];
    auto global = insts[8]->kind.data.store.dest;
    auto a = cfg.params[0], b = cfg.params[1];
    auto left = br->kind.data.branch.true_bb;
    auto& arm = cfg.nodes.at(left).instructions;
    auto x = GetBlockParams(cfg, left)[0];
    auto w = arm.front();
    auto three = w->kind.data.binary.rhs;
    auto join = arm.back()->kind.data.jump.target;
    auto i = GetBlockParams(cfg, join)[0], j = GetBlockParams(cfg, join)[1];
    auto index = BuildUseDef(cfg);
    assert(index.GetUseCount(t) == 8 && index.GetUsers(t).size() == 4);
    const auto& uses = index.GetUses(t);
    assert(uses[0].user == call && uses[0].kind == UseKind::CallArgument && uses[0].index == 0);
    assert(uses[1].user == call && uses[1].index == 1);
    assert(uses[2].block == entry && uses[2].kind == UseKind::BranchCondition);
    assert(uses[3].kind == UseKind::BranchTrueArgument && uses[3].index == 0);
    assert(uses[4].kind == UseKind::BranchTrueArgument && uses[4].index == 1);
    assert(uses[5].kind == UseKind::BranchFalseArgument && uses[5].index == 0);
    assert(index.GetUses(slot)[0].kind == UseKind::StoreDestination);
    assert(index.GetUses(slot)[1].kind == UseKind::LoadSource);
    assert(index.GetUses(a)[0].kind == UseKind::StoreValue);
    assert(index.GetUses(a)[1].kind == UseKind::GetPtrIndex);
    assert(index.GetUses(cfg.params[2])[0].kind == UseKind::GetPtrSource);
    assert(index.GetUses(b)[0].kind == UseKind::GetElemPtrIndex);
    assert(index.GetUses(insts[3])[0].kind == UseKind::GetElemPtrSource);
    assert(index.GetUses(global)[0].user == insts[8]);
    assert(index.GetUses(v)[1].kind == UseKind::BinaryLHS);
    assert(index.GetUses(v)[2].kind == UseKind::BinaryRHS);
    assert(index.GetUsers(three) == Values{w} && index.GetUsers(x) == Values{w});
    assert(index.GetUseCount(i) == 2 && index.GetUseCount(j) == 2);
    for (const auto& use : index.GetUses(i))
        if (use.kind == UseKind::JumpArgument)
            assert(use.index == 1 && GetAllOperands(use.user) == Values({j, i}));
    bool returned = false;
    for (const auto& use : index.GetUses(j))
        returned |= use.kind == UseKind::ReturnValue;
    assert(returned);

    auto raw_t = static_cast<Value>(entry->insts.buffer[6]);
    auto raw_br = static_cast<Value>(entry->insts.buffer[9]);
    auto raw_call = static_cast<Value>(entry->insts.buffer[7]);
    assert(!index.HasUses(raw_t));
    assert(!EraseInstruction(cfg, t) && !EraseInstruction(cfg, br));
    assert(!EraseInstruction(cfg, x) && !EraseInstruction(cfg, a));
    assert(!EraseInstruction(cfg, insts[1]) && !EraseInstruction(cfg, raw_t));
    assert(!EraseInstructions(cfg, {t, v}));
    assert(ReplaceAllUsesWith(cfg, t, t) == 0);
    ExpectInvalid(cfg, {{t, a}, {v, slot}});
    ExpectInvalid(cfg, {{t, nullptr}});
    ExpectInvalid(cfg, {{nullptr, a}});
    ExpectInvalid(cfg, {{br, insts[1]}});
    ExpectInvalid(cfg, {{t, raw_t}});
    assert(BuildUseDef(cfg).GetUseCount(t) == 8);

    assert(ReplaceAllUsesWith(cfg, t, a) == 8);
    assert(GetAllOperands(call) == Values({a, a}));
    assert(GetAllOperands(br) == Values({a, a, a, a}));
    assert(!BuildUseDef(cfg).HasUses(t) && insts[6] == t);
    assert(EraseInstruction(cfg, t) && !EraseInstruction(cfg, t));
    ExpectInvalid(cfg, {{a, t}});
    assert(ReplaceAllUsesWith(cfg, w, x) == 1);
    assert(GetAllOperands(arm.back()) == Values({x, a}));
    assert(EraseInstruction(cfg, w));
    assert(ReplaceAllUsesWith(cfg, v, three) == 1);
    assert(EraseInstruction(cfg, v) && BuildUseDef(cfg).GetUseCount(slot) == 1);
    assert(ReplaceAllUsesWith(cfg, call, a) == 1 && !EraseInstruction(cfg, call));
    assert(raw_br->kind.data.branch.cond == raw_t);
    assert(raw_br->kind.data.branch.true_args.buffer[1] == raw_t);
    assert(raw_br->kind.data.branch.false_args.buffer[0] == raw_t);
    assert(raw_call->kind.data.call.args.buffer[0] == raw_t);
    auto raw_jump = static_cast<Value>(left->insts.buffer[1]);
    assert(raw_jump->kind.data.jump.args.buffer[1] == raw_t);
    VerifySSA(cfg);
}

void CheckBatch(koopa_raw_function_t fn) {
    auto cfg = BuildCFG(fn);
    auto& insts = cfg.nodes.at(cfg.blocks.front()).instructions;
    auto a = cfg.params[0], b = cfg.params[1], c = cfg.params[2];
    auto d = insts[0], e = insts[1];
    assert(ReplaceUses(cfg, {{a, b}, {b, c}}) == 2);
    assert(GetAllOperands(d) == Values({b, c}));
    assert(ReplaceUses(cfg, {{b, c}, {c, b}}) == 4);
    assert(GetAllOperands(d) == Values({c, b}));
    assert(!EraseInstruction(cfg, d));
    assert(!EraseInstructions(cfg, {d, e, insts.back()}) && insts.size() == 3);
    assert(EraseInstructions(cfg, {d, e}) && insts.size() == 1);
    assert(BuildUseDef(cfg).GetUseCount(b) == 1);
    VerifyLoweredCFG(cfg);
}

void Stress(koopa_raw_function_t fn) {
    auto cfg = BuildCFG(fn);
    auto& insts = cfg.nodes.at(cfg.blocks.front()).instructions;
    auto t = insts[6], call = insts[7];
    auto a = cfg.params[0];
    constexpr int copies = 2048;
    auto br = insts.back();
    insts.pop_back();
    for (int i = 0; i < copies; ++i)
        insts.push_back(cfg.Clone(call, {}));
    insts.push_back(br);
    auto moved = std::move(cfg);
    auto count = moved.operand_slices.size();
    for (int i = 0; i < 64; ++i) {
        assert(ReplaceUses(moved, {{a, t}, {t, a}}) == 8 + 2 * copies + 2);
        assert(moved.operand_slices.size() == count);
        // 奇数次交换使前面的 store 使用稍后才定义的 t；恢复后再验证。
        if (i % 2 == 1) {
            VerifySSA(moved);
            assert(BuildUseDef(moved).GetUseCount(t) == 8 + 2 * copies);
        }
    }
}

} // namespace

int main() {
    koopa_program_t program;
    auto status = koopa_parse_from_string(ir, &program);
    assert(status == KOOPA_EC_SUCCESS);
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);
    auto fn = static_cast<koopa_raw_function_t>(raw.funcs.buffer[1]);
    CheckUses(fn);
    CheckBatch(static_cast<koopa_raw_function_t>(raw.funcs.buffer[2]));
    Stress(fn);
    koopa_delete_raw_program_builder(builder);
    std::cout << "Use-Def tests passed\n";
}
