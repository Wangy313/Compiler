#include "analysis/ir_dump.hpp"
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"
#include "backend/linear_scan.hpp"
#include "backend/riscv.hpp"
#include "optimization/lower_block_args.hpp"
#include "optimization/mem2reg.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
using namespace analysis;
using namespace optimization;
using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Values = std::vector<Value>;

template <class Test>
void Parse(const std::string& text, Test test) {
    koopa_program_t program;
    auto status = koopa_parse_from_string(text.c_str(), &program);
    assert(status == KOOPA_EC_SUCCESS);
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);
    for (std::size_t i = 0; i < raw.funcs.len; ++i) {
        auto fn = static_cast<koopa_raw_function_t>(raw.funcs.buffer[i]);
        if (fn->bbs.len)
            test(fn);
    }
    koopa_delete_raw_program_builder(builder);
}

std::string Dump(const ControlFlowGraph& cfg) {
    std::ostringstream os;
    DumpIR(cfg, os);
    return os.str();
}

// 输入为第一个函数参数及 @choose 的布尔序列。@touch 的调用轨迹和全局
// 写入与返回值一起比较。额外的无条件跳转不消耗输入。
auto Execute(const ControlFlowGraph& cfg, int n, const std::vector<bool>& choices = {}) {
    std::unordered_map<Value, int> values;
    if (!cfg.params.empty())
        values[cfg.params.front()] = n;
    std::vector<int> calls, writes;
    auto read = [&](Value v) {
        return v->kind.tag == KOOPA_RVT_INTEGER ? v->kind.data.integer.value : values.at(v);
    };
    Block bb = cfg.blocks.front();
    std::size_t pos = 0;
    for (int limit = 0; limit < 100000; ++limit) {
        std::size_t arm = 0;
        for (auto inst : cfg.nodes.at(bb).instructions) {
            const auto& k = inst->kind;
            const auto& d = k.data;
            switch (k.tag) {
            case KOOPA_RVT_ALLOC:
            case KOOPA_RVT_JUMP:
                break;
            case KOOPA_RVT_BRANCH:
                arm = read(d.branch.cond) ? 0 : 1;
                break;
            case KOOPA_RVT_STORE:
                values[d.store.dest] = read(d.store.value);
                if (d.store.dest->kind.tag == KOOPA_RVT_GLOBAL_ALLOC)
                    writes.push_back(values.at(d.store.dest));
                break;
            case KOOPA_RVT_LOAD:
                values[inst] = read(d.load.src);
                break;
            case KOOPA_RVT_CALL:
                if (std::string(d.call.callee->name) == "@choose") {
                    values[inst] = pos >= choices.size() || choices[pos++];
                } else {
                    calls.push_back(read(GetAllOperands(inst).at(0)));
                    values[inst] = calls.back() + 7;
                }
                break;
            case KOOPA_RVT_BINARY: {
                int a = read(d.binary.lhs), b = read(d.binary.rhs);
                switch (d.binary.op) {
                case KOOPA_RBO_ADD: values[inst] = a + b; break;
                case KOOPA_RBO_SUB: values[inst] = a - b; break;
                case KOOPA_RBO_LT: values[inst] = a < b; break;
                default: throw std::logic_error("unexpected binary");
                }
                break;
            }
            case KOOPA_RVT_RETURN:
                return std::make_tuple(read(d.ret.value), calls, writes);
            default: throw std::logic_error("unexpected instruction");
            }
        }
        auto edge = GetOutgoingEdges(cfg, bb).at(arm);
        bb = GetEdgeTarget(edge);
        std::vector<int> incoming;
        for (auto v : GetEdgeArgs(edge))
            incoming.push_back(read(v));
        const auto& params = GetBlockParams(cfg, bb);
        assert(incoming.size() == params.size());
        for (std::size_t i = 0; i < params.size(); ++i)
            values[params[i]] = incoming[i];
    }
    throw std::runtime_error("non-terminating test");
}

void CheckBackend(const ControlFlowGraph& cfg) {
    VerifyLoweredCFG(cfg);
    auto live = AnalyzeLiveness(cfg);
    auto intervals = BuildLiveIntervals(cfg, live);
    ValueSet across;
    for (auto& item : live.live_after)
        if (item.first->kind.tag == KOOPA_RVT_CALL)
            for (auto v : item.second)
                if (v != item.first)
                    across.insert(v);
    auto a = riscv_backend::AllocateLinearScan(intervals);
    auto b = riscv_backend::AllocateMixedLinearScan(intervals, across);
    assert(a.locations.size() == intervals.intervals.size());
    assert(b.locations.size() == intervals.intervals.size());
}

// 用转换前的每一列和每一条边，独立核对转换后的指令身份和顺序。
void Lower(ControlFlowGraph& cfg) {
    auto nodes = cfg.nodes;
    auto blocks = cfg.blocks;
    auto params = cfg.params;
    std::vector<Values> incoming;
    std::vector<Block> targets;
    std::size_t count = 0, stores = 0, splits = 0;
    for (Block bb : blocks) {
        count += nodes.at(bb).params.size();
        for (auto edge : GetOutgoingEdges(cfg, bb)) {
            incoming.push_back(GetEdgeArgs(edge));
            targets.push_back(GetEdgeTarget(edge));
            stores += incoming.back().size();
            splits += !incoming.back().empty() && edge.kind != EdgeKind::Jump;
        }
    }
    SSALoweringStats s;
    bool changed = LowerBlockArguments(cfg, &s);
    assert(changed == (count != 0));
    assert(s.removed_block_params == count && s.removed_edge_args == stores);
    assert(s.inserted_allocs == count && s.inserted_loads == count && s.inserted_stores == stores);
    assert(s.split_edges == splits && s.inserted_blocks == splits);
    assert(cfg.blocks.size() == blocks.size() + splits && cfg.params == params);
    assert(cfg.param_owners.empty());
    const auto uses = BuildUseDef(cfg);
    const auto& entry = cfg.nodes.at(blocks.front()).instructions;
    ValueMap loads, slots;
    ValueSet unique;
    for (Block bb : blocks) {
        const auto& body = cfg.nodes.at(bb).instructions;
        const auto& old = nodes.at(bb);
        auto offset = bb == blocks.front() ? count : old.params.size();
        assert(body.size() >= offset + old.instructions.size());
        assert(std::equal(old.instructions.begin(), old.instructions.end() - 1,
                          body.begin() + offset));
        assert(body.back() == old.instructions.back());
        for (std::size_t i = 0; i < old.params.size(); ++i) {
            auto param = old.params[i];
            assert(!uses.HasUses(param) && !GetBlockParamOwner(cfg, param));
            assert(body[i]->kind.tag == KOOPA_RVT_LOAD);
            auto slot = body[i]->kind.data.load.src;
            assert(slot->kind.tag == KOOPA_RVT_ALLOC && slot == entry.at(slots.size()));
            assert(unique.insert(slot).second);
            loads.emplace(param, body[i]);
            slots.emplace(param, slot);
        }
    }
    std::size_t at = 0;
    for (Block bb : blocks) {
        for (auto e : GetOutgoingEdges(cfg, bb)) {
            auto dest = targets.at(at);
            const auto& args = incoming.at(at++);
            Block where = bb;
            if (!args.empty() && e.kind != EdgeKind::Jump) {
                where = GetEdgeTarget(e);
                assert(!nodes.count(where) && cfg.nodes.at(where).instructions.size() == args.size() + 1);
                assert(cfg.nodes.at(where).predecessors == std::vector<Block>{bb});
                auto fresh = GetOutgoingEdges(cfg, where).at(0);
                assert(fresh.kind == EdgeKind::Jump && GetEdgeTarget(fresh) == dest);
            } else {
                assert(GetEdgeTarget(e) == dest);
            }
            const auto& body = cfg.nodes.at(where).instructions;
            for (std::size_t i = 0; i < args.size(); ++i) {
                auto inst = body.at(body.size() - args.size() - 1 + i);
                assert(inst->kind.tag == KOOPA_RVT_STORE);
                auto store = inst->kind.data.store;
                assert(store.dest == slots.at(nodes.at(dest).params.at(i)));
                assert(store.value == (loads.count(args[i]) ? loads.at(args[i]) : args[i]));
            }
        }
    }
    CheckBackend(cfg);
    auto text = Dump(cfg);
    changed = LowerBlockArguments(cfg, &s);
    assert(!changed && !s.removed_edge_args && !s.inserted_allocs && !s.split_edges);
    assert(text == Dump(cfg));
}

const char* examples = R"(
global @g = alloc i32, 0
decl @touch(i32): i32

fun @empty(@n: i32): i32 {
%entry:
  ret @n
}
fun @jump(@n: i32): i32 {
%entry:
  %v = call @touch(@n)
  jump %join(%v)
%join(%x: i32):
  ret %x
}
fun @diamond(@n: i32): i32 {
%entry:
  %v = add @n, 9
  br @n, %left(@n), %right(%v)
%left(%x: i32):
  %r = call @touch(%x)
  jump %merge(%x, %r, %x)
%right(%y: i32):
  jump %merge(%y, 1, 2)
%merge(%a: i32, %b: i32, %c: i32):
  store %a, @g
  %s = add %a, %b
  br %b, %ssa_edge_0, %out(%c)
%ssa_edge_0:
  jump %out(%s)
%out(%d: i32):
  %z = add %d, %a
  ret %z
}
fun @swap(@n: i32): i32 {
%entry:
  jump %loop(3, 8, @n)
%loop(%x: i32, %y: i32, %i: i32):
  %dec = sub %i, 1
  store %y, @g
  br %i, %loop(%y, %x, %dec), %done
%done:
  ret %x
}
fun @rotate(@n: i32): i32 {
%entry:
  jump %head(3, 8, 12, @n, 5)
%head(%x: i32, %y: i32, %z: i32, %i: i32, %k: i32):
  br %i, %body, %exit(%x)
%body:
  %r = call @touch(%z)
  %dec = sub %i, 1
  store %y, @g
  jump %head(%y, %z, %x, %dec, %k)
%exit(%out: i32):
  %v = add %out, %k
  ret %v
}
fun @nested(@n: i32): i32 {
%entry:
  jump %outer(@n, 0)
%outer(%i: i32, %x: i32):
  br %i, %inner(3, %x), %exit(%x)
%inner(%j: i32, %a: i32):
  %break = lt %j, %i
  br %break, %next(%a), %body
%body:
  %dec = sub %j, 1
  %val = add %a, 1
  %skip = lt %dec, 2
  br %skip, %tail, %inner(%dec, %val)
%tail:
  br %dec, %inner(%dec, %a), %next(%val)
%next(%b: i32):
  %step = sub %i, 1
  jump %outer(%step, %b)
%exit(%res: i32):
  ret %res
}
fun @memory(@n: i32): i32 {
%entry:
  %a = alloc i32
  %b = alloc i32
  %i = alloc i32
  store 2, %a
  store 7, %b
  store @n, %i
  jump %head
%head:
  %v = load %i
  %x = load %a
  %y = load %b
  br %v, %body, %exit
%body:
  %t = call @touch(%x)
  store %t, @g
  store %y, %a
  store %x, %b
  %dec = sub %v, 1
  store %dec, %i
  br %dec, %head, %exit
%exit:
  %answer = load %a
  ret %answer
}
)";

void Example(koopa_raw_function_t fn) {
    auto original = BuildCFG(fn), ssa = BuildCFG(fn), lowered = BuildCFG(fn);
    auto before = Dump(original);
    bool memory = std::string(fn->name) == "@memory";
    if (memory) {
        bool promoted = PromoteMemoryToRegister(ssa);
        assert(promoted && !ssa.param_owners.empty());
        PromoteMemoryToRegister(lowered);
    }
    Lower(lowered);
    ControlFlowGraph moved(std::move(lowered));
    CheckBackend(moved);
    for (int n = 0; n < 9; ++n) {
        auto expected = Execute(original, n);
        assert(expected == Execute(ssa, n));
        assert(expected == Execute(moved, n));
        if (std::string(fn->name) == "@swap")
            assert(std::get<0>(expected) == (n % 2 ? 8 : 3));
        if (std::string(fn->name) == "@rotate")
            assert(std::get<0>(expected) == (n % 3 == 0 ? 8 : n % 3 == 1 ? 13 : 17));
    }
    auto replay = BuildCFG(fn);
    assert(before == Dump(replay));
    if (memory)
        PromoteMemoryToRegister(replay);
    LowerBlockArguments(replay);
    assert(Dump(moved) == Dump(replay));
}

void Reject(ControlFlowGraph& cfg) {
    auto blocks = cfg.blocks;
    auto owners = cfg.param_owners;
    auto generated = cfg.generated.size();
    SSALoweringStats stats;
    try {
        LowerBlockArguments(cfg, &stats);
        assert(false);
    } catch (const std::exception& e) {
        assert(*e.what());
    }
    assert(blocks == cfg.blocks && cfg.param_owners == owners && generated == cfg.generated.size());
    assert(!stats.inserted_blocks && !stats.removed_block_params);
}

void Invalid() {
    Parse(R"(
fun @bad(@n: i32): i32 {
%entry:
  br @n, %a, %b
%a:
  %v = add @n, 1
  jump %join(%v)
%b:
  jump %join(2)
%join(%x: i32):
  ret %x
})", [](auto fn) {
        for (int i = 0; i < 8; ++i) {
            auto cfg = BuildCFG(fn);
            auto from = GetOutgoingEdges(cfg, cfg.blocks.front());
            auto a = GetEdgeTarget(from[0]), b = GetEdgeTarget(from[1]);
            auto& left = cfg.nodes.at(a).instructions;
            auto right = GetOutgoingEdges(cfg, b).front();
            auto target = GetEdgeTarget(right);
            auto& jump = left.back()->kind.data.jump;
            switch (i) {
            case 0: jump.args.len = 0; break;
            case 1: cfg.operand_slices.at(&jump.args)[0] = left.back(); break;
            case 2: jump.target = nullptr; break;
            case 3:
                for (auto& pair : cfg.values)
                    if (&pair.second == GetBlockParams(cfg, target).front())
                        pair.second.kind.data.block_arg_ref.index = 1;
                break;
            case 4: SetEdgeArgs(cfg, right, {left.front()}); break;
            case 5: left.erase(left.begin()); break;
            case 7: {
                auto term = cfg.nodes.at(cfg.blocks.front()).instructions.back();
                auto& branch = term->kind.data.branch;
                branch.true_bb = branch.false_bb = target;
                RebuildEdges(cfg);
                for (auto e : GetOutgoingEdges(cfg, cfg.blocks.front())) {
                    auto& slice = e.kind == EdgeKind::True ? branch.true_args : branch.false_args;
                    auto& owned = cfg.operand_slices[&slice];
                    owned = {cfg.params[0]};
                    slice.buffer = owned.data();
                    slice.len = 1;
                }
                break;
            }
            case 6:
                cfg.nodes.at(cfg.blocks.front()).instructions.back()->kind.data.branch.true_bb = b;
                RebuildEdges(cfg);
                assert(!VerifySSA(cfg).unreachable.empty());
                break;
            }
            Reject(cfg);
        }
    });
    Parse(R"(
fun @ptr(@p: *i32): i32 {
%entry:
  jump %target(@p)
%target(%x: *i32):
  %v = load %x
  ret %v
})", [](auto fn) {
        auto cfg = BuildCFG(fn);
        VerifySSA(cfg);
        auto before = Dump(cfg);
        Reject(cfg);
        assert(before == Dump(cfg));
    });
}

void BackendGuard() {
    // 模拟实验回调漏掉消解，后端必须在输出汇编之前拒绝。
    std::ostringstream out;
    bool called = false;
    try {
        riscv_backend::GenerateRiscvWithTransform(R"(
fun @main(): i32 {
%entry:
  jump %end
%end:
  ret 1
})", out, false, [&](ControlFlowGraph& cfg) {
            auto end = cfg.blocks.back();
            auto one = cfg.nodes.at(end).instructions.back()->kind.data.ret.value;
            AppendBlockParam(cfg, end, one->ty);
            SetEdgeArgs(cfg, GetOutgoingEdges(cfg, cfg.blocks.front()).front(), {one});
            VerifySSA(cfg);
            called = true;
        });
        assert(false);
    } catch (const std::runtime_error&) {
        assert(called && out.str().empty());
    }
}

void Stress() {
    Parse(R"(
fun @wide(@x: i32): i32 {
%entry:
  jump %exit(@x)
%exit(%result: i32):
  ret %result
})", [](auto fn) {
        auto cfg = BuildCFG(fn);
        auto edge = GetOutgoingEdges(cfg, cfg.blocks.front()).front();
        Block target = GetEdgeTarget(edge);
        for (int i = 1; i < 1024; ++i)
            AppendBlockParam(cfg, target, cfg.params[0]->ty);
        SetEdgeArgs(cfg, edge, Values(1024, cfg.params[0]));
        auto middle = SplitEdges(cfg, {edge}).front();
        VerifySSA(cfg);
        assert(GetEdgeArgs(GetOutgoingEdges(cfg, middle).front()).size() == 1024);
        Lower(cfg);
        assert(std::get<0>(Execute(cfg, 42)) == 42);
    });

    Parse(R"(
fun @deep(@n: i32): i32 {
%entry:
  br @n, %end, %exit(7)
%end:
  ret @n
%exit(%x: i32):
  ret %x
})", [](auto fn) {
        constexpr int depth = 4096;
        std::vector<koopa_raw_basic_block_data_t> extra(depth);
        std::vector<std::string> names(depth);
        auto cfg = BuildCFG(fn);
        auto branch = cfg.nodes.at(cfg.blocks.front()).instructions.back();
        auto next = branch->kind.data.branch.true_bb;
        for (int i = 0; i < depth; ++i) {
            names[i] = "%deep" + std::to_string(i);
            extra[i].name = names[i].c_str();
            auto copy = cfg.Clone(branch, {});
            copy->kind.data.branch.true_bb = next;
            next = &extra[i];
            cfg.nodes[next].instructions.push_back(copy);
            cfg.blocks.push_back(next);
        }
        branch->kind.data.branch.true_bb = next;
        // 深链按执行顺序排列，避免旧 Liveness 为每个块重新扫描整个函数。
        std::reverse(cfg.blocks.end() - depth, cfg.blocks.end());
        RebuildEdges(cfg);
        Lower(cfg);
        ControlFlowGraph moved(std::move(cfg));
        assert(moved.generated_blocks.size() == depth + 1);
        VerifyLoweredCFG(moved);
        assert(std::get<0>(Execute(moved, 0)) == 7);
        assert(std::get<0>(Execute(moved, 1)) == 1);
    });
}

// 延续 V5.5 的三槽随机图，改由 @choose 真正决定每次分支。
// 路径输入耗尽时始终前进，允许有界地探索回边和不可约控制流。
void RandomGraphs() {
    std::mt19937 rng(56013);
    for (int trial = 0; trial < 1000; ++trial) {
        int count = 3 + rng() % 7;
        std::ostringstream code;
        code << "decl @choose(): i32\nfun @test(): i32 {\n";
        for (int i = 0; i < count; ++i) {
            code << "%b" << i << ":\n";
            if (i == 0) {
                for (int j = 0; j < 3; ++j)
                    code << "  %x" << j << " = alloc i32\n  store " << j + 1 << ", %x" << j << '\n';
            }
            for (int j = 0; j < 3; ++j)
                code << "  %v" << i << "_" << j << " = load %x" << j << '\n';
            if (i + 1 == count) {
                code << "  ret %v" << i << "_" << rng() % 3 << "\n}\n";
                break;
            }
            code << "  %sum" << i << " = add %v" << i << "_0, 1\n";
            for (int j = 0; j < 3; ++j) {
                int source = rng() % 6;
                if (source < 3)
                    code << "  store %v" << i << "_" << source << ", %x" << j << '\n';
                else if (source == 3)
                    code << "  store %sum" << i << ", %x" << j << '\n';
                else if (source == 4)
                    code << "  store " << rng() % 50 << ", %x" << j << '\n';
            }
            int target = 1 + rng() % (count - 1);
            if (target == i + 1)
                target = target == 1 ? 2 : 1;
            code << "  %c" << i << " = call @choose()\n  br %c" << i << ", %b" << i + 1 << ", %b" << target << '\n';
        }
        Parse(code.str(), [&](koopa_raw_function_t fn) {
            auto a = BuildCFG(fn), b = BuildCFG(fn), c = BuildCFG(fn);
            std::shuffle(b.blocks.begin() + 1, b.blocks.end(), rng);
            c.blocks = b.blocks;
            Mem2RegStats stats;
            PromoteMemoryToRegister(b, stats);
            assert(stats.promoted_allocs == 3);
            PromoteMemoryToRegister(c);
            LowerBlockArguments(c);
            for (int path = 0; path < 10; ++path) {
                std::vector<bool> choices;
                for (int i = 0; i < 30; ++i)
                    choices.push_back(!path || rng() % 2);
                auto expected = Execute(a, 0, choices);
                assert(expected == Execute(b, 0, choices));
                assert(expected == Execute(c, 0, choices));
            }
        });
    }
}
} // namespace

int main() {
    Parse(examples, Example);
    Invalid();
    BackendGuard();
    Stress();
    RandomGraphs();
    std::cout << "SSA lowering tests passed (1024 parameters, 4097 splits, 1000 random CFGs, "
                 "10000 paths)\n";
}
