// 独立测试：链接 analysis/*.cpp、optimization/*.cpp、backend/*.cpp 和 libkoopa。
#include "analysis/ir_dump.hpp"
#include "analysis/promotion.hpp"
#include "analysis/use_def.hpp"
#include "analysis/verify.hpp"
#include "optimization/mem2reg.hpp"
#include "optimization/pass_manager.hpp"
#include "optimization/pipeline.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using namespace analysis;
using namespace optimization;
using Block = koopa_raw_basic_block_t;
using Value = koopa_raw_value_t;
using Values = std::vector<Value>;

const char* ir = R"(
global @g = alloc i32, 0
decl @pair(i32, i32): i32
decl @escape(*i32)

fun @chain(): i32 {
%entry:
  %x = alloc i32
  %y = alloc i32
  %z = alloc i32
  store 10, %x
  %a = load %x
  store %a, %y
  %b = load %y
  store %b, %z
  %c = load %z
  ret %c
}

fun @prefix(@c: i32, @a: i32, @b: i32): i32 {
%entry:
  %x = alloc i32
  %y = alloc i32
  br @c, %one, %two
%one:
  store @a, %x
  store @b, %y
  %u = load %x
  br %u, %left(%u), %right(%u)
%two:
  store @b, %x
  store @a, %y
  %v = load %y
  br %v, %left(%v), %right(%v)
%left(%l: i32):
  %lx = load %x
  %ly = load %y
  %call = call @pair(%lx, %lx)
  jump %join(%ly)
%right(%r: i32):
  %rx = load %x
  %ry = load %y
  %double = add %ry, %ry
  jump %join(%rx)
%join(%old: i32):
  %p = load %x
  %q = load %y
  %sum = add %p, %q
  %result = add %sum, %old
  ret %result
}

fun @swap(@a: i32, @b: i32): i32 {
%entry:
  %x = alloc i32
  %y = alloc i32
  store @a, %x
  store @b, %y
  jump %head(2)
%head(%n: i32):
  %a0 = load %x
  %b0 = load %y
  br %n, %body, %exit
%body:
  %next = sub %n, 1
  store %b0, %x
  store %a0, %y
  jump %head(%next)
%exit:
  ret %a0
}

fun @sibling(@c: i32, @a: i32, @b: i32): i32 {
%entry:
  %x = alloc i32
  store @a, %x
  br @c, %yes, %no
%yes:
  store @b, %x
  jump %merge
%no:
  %old = load %x
  jump %merge
%merge:
  %result = load %x
  ret %result
}

fun @pruned(@c: i32): i32 {
%entry:
  %x = alloc i32
  br @c, %left, %right
%left:
  store 1, %x
  jump %join
%right:
  store 2, %x
  jump %join
%join:
  store 3, %x
  %v = load %x
  ret %v
}

fun @mixed(@a: i32): i32 {
%entry:
  %x = alloc i32
  %escape = alloc i32
  %array = alloc [i32, 2]
  %dead = alloc i32
  %unsafe = alloc i32
  %bad = load %unsafe
  store @a, %x
  %val = load %x
  store %val, @g
  store %val, %escape
  call @escape(%escape)
  store %val, %dead
  %addr = getelemptr %array, 0
  store %val, %addr
  jump %body
%body:
  %nonentry = alloc i32
  store %val, %nonentry
  %res = load %nonentry
  ret %res
}

fun @none(@c: i32): i32 {
%entry:
  %x = alloc i32
  %unread = alloc i32
  store 1, %unread
  br @c, %yes, %join
%yes:
  store 4, %x
  jump %join
%join:
  %v = load %x
  ret %v
}

fun @conflict(@c: i32): i32 {
%entry:
  %x = alloc i32
  %y = alloc i32
  store @c, %y
  %v = load %y
  br %v, %one, %two
%one:
  store 1, %x
  jump %join
%two:
  store 2, %x
  br %v, %join, %join
%join:
  %r = load %x
  ret %r
}

fun @deep(@a: i32): i32 {
%entry:
  %x = alloc i32
  store @a, %x
  %v = load %x
  jump %exit
%exit:
  %r = load %x
  ret %r
}
)";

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

Block Named(const ControlFlowGraph& cfg, const std::string& name) {
    for (Block b : cfg.blocks)
        if (b->name && name == b->name)
            return b;
    throw std::runtime_error("missing block " + name);
}

auto& Instructions(ControlFlowGraph& cfg, const std::string& name) {
    return cfg.nodes.at(Named(cfg, name)).instructions;
}

std::string Dump(const ControlFlowGraph& cfg) {
    std::ostringstream os;
    DumpIR(cfg, os);
    return os.str();
}

std::string Snapshot(const ControlFlowGraph& cfg) {
    std::ostringstream out;
    out << Dump(cfg) << cfg.generated.size() << ' ' << cfg.param_owners.size()
        << ' ' << cfg.operand_slices.size();
    for (auto bb : cfg.blocks) {
        out << bb << ' ';
        const auto& node = cfg.nodes.at(bb);
        for (auto p : node.params)
            out << p << GetBlockParamOwner(cfg, p);
        for (auto inst : node.instructions) {
            out << inst;
            out.write(reinterpret_cast<const char*>(inst), sizeof(*inst));
            for (auto v : GetAllOperands(inst))
                out << v << ' ';
        }
    }
    return out.str();
}

void Unchanged(ControlFlowGraph& cfg, const std::string& reason) {
    auto before = Snapshot(cfg);
    Mem2RegStats stats;
    stats.removed_stores = 7;
    bool changed = PromoteMemoryToRegister(cfg, stats);
    assert(!changed && stats.skip_reason.find(reason) != std::string::npos);
    assert(!stats.promoted_allocs && !stats.inserted_block_params && !stats.inserted_edge_args);
    assert(!stats.removed_allocs && !stats.removed_loads && !stats.removed_stores);
    assert(!stats.replaced_uses && before == Snapshot(cfg));
}

Mem2RegStats Transform(ControlFlowGraph& cfg) {
    auto original = Dump(BuildCFG(cfg.function));
    auto p = AnalyzePromotion(cfg);
    assert(!p.promotable.empty());
    const auto blocks = cfg.blocks;
    const auto params = cfg.params;
    std::unordered_map<Block, BasicBlockInfo> old = cfg.nodes;
    std::unordered_set<Value> removed;
    std::size_t phis = 0, args = 0, loads = 0, stores = 0, uses = 0;
    {
        auto index = BuildUseDef(cfg);
        for (const auto& slot : p.promotable) {
            removed.insert(slot.alloc);
            removed.insert(slot.loads.begin(), slot.loads.end());
            removed.insert(slot.stores.begin(), slot.stores.end());
            for (auto load : slot.loads)
                uses += index.GetUseCount(load);
            loads += slot.loads.size();
            stores += slot.stores.size();
            phis += slot.phi_blocks.size();
            for (auto b : slot.phi_blocks)
                args += cfg.nodes.at(b).predecessors.size();
        }
    }
    Mem2RegStats stats;
    bool changed = PromoteMemoryToRegister(cfg, stats);
    assert(changed && stats.skip_reason.empty());
    assert(stats.promoted_allocs == p.promotable.size() && stats.removed_allocs == stats.promoted_allocs);
    assert(stats.removed_loads == loads && stats.removed_stores == stores);
    assert(stats.inserted_block_params == phis && stats.inserted_edge_args == args);
    assert(stats.replaced_uses == uses);
    ValidateBlockArguments(cfg);
    VerifySSA(cfg);
    assert(blocks == cfg.blocks && params == cfg.params);
    for (auto bb : blocks) {
        const auto& node = cfg.nodes.at(bb);
        const auto& prev = old.at(bb);
        assert(prev.predecessors == node.predecessors && prev.successors == node.successors);
        assert(node.params.size() >= prev.params.size());
        assert(std::equal(prev.params.begin(), prev.params.end(), node.params.begin()));
        std::size_t pos = 0;
        for (auto inst : prev.instructions)
            if (!removed.count(inst))
                assert(node.instructions.at(pos++) == inst);
        assert(pos == node.instructions.size());
    }
    auto index = BuildUseDef(cfg);
    for (auto value : removed)
        assert(!index.HasUses(value));
    assert(Dump(BuildCFG(cfg.function)) == original);
    Unchanged(cfg, "No promotable");
    return stats;
}

void Prefix(ControlFlowGraph& cfg) {
    auto left = Named(cfg, "%left"), right = Named(cfg, "%right"), join = Named(cfg, "%join");
    auto a = cfg.params[1], b = cfg.params[2];
    auto stats = Transform(cfg);
    assert(stats.inserted_block_params == 6 && stats.inserted_edge_args == 12);
    for (auto block : {left, right, join}) {
        const auto& params = GetBlockParams(cfg, block);
        assert(params.size() == 3);
        for (std::size_t i = 0; i < params.size(); ++i) {
            assert(GetBlockParamOwner(cfg, params[i]) == block);
            assert(params[i]->kind.data.block_arg_ref.index == i);
        }
    }
    for (auto name : {"%one", "%two"}) {
        auto bb = Named(cfg, name);
        auto edges = GetOutgoingEdges(cfg, bb);
        assert(edges.size() == 2 && GetEdgeTarget(edges[0]) == left && GetEdgeTarget(edges[1]) == right);
        assert(edges[0].terminator->kind.data.branch.cond == a);
        auto expected = bb == Named(cfg, "%one") ? Values{a, a, b} : Values{a, b, a};
        for (auto edge : edges)
            assert(GetEdgeArgs(edge) == expected);
    }
    auto l = GetBlockParams(cfg, left), r = GetBlockParams(cfg, right);
    assert(GetAllOperands(Instructions(cfg, "%left").front()) == Values({l[1], l[1]}));
    assert(GetAllOperands(Instructions(cfg, "%right").front()) == Values({r[2], r[2]}));
    assert(GetEdgeArgs(GetOutgoingEdges(cfg, left)[0]) == Values({l[2], l[1], l[2]}));
    assert(GetEdgeArgs(GetOutgoingEdges(cfg, right)[0]) == Values({r[1], r[1], r[2]}));
    auto out = GetBlockParams(cfg, join);
    assert(GetAllOperands(Instructions(cfg, "%join").front()) == Values({out[1], out[2]}));
    try {
        Pipeline(true).RunIR(cfg);
        assert(false);
    } catch (const std::runtime_error& e) {
        assert(std::string(e.what()).find("lowered") != std::string::npos);
    }
}

void Deep(koopa_raw_function_t fn) {
    // 在内存中构造深树，避免把 libkoopa 文本解析器的递归深度混入测试。
    constexpr int depth = 12000;
    std::vector<koopa_raw_basic_block_data_t> blocks(depth);
    auto cfg = BuildCFG(fn);
    auto& entry = Instructions(cfg, "%entry");
    auto jump = entry.back();
    auto exit = cfg.blocks.back();
    cfg.blocks.pop_back();
    Value v = entry[2];
    for (auto& block : blocks) {
        cfg.blocks.push_back(&block);
        auto& node = cfg.nodes[&block];
        auto store = cfg.Clone(entry[1], {{cfg.params[0], v}});
        auto load = cfg.Clone(entry[2], {});
        auto next = cfg.Clone(jump, {});
        node.instructions = {store, load, next};
        jump->kind.data.jump.target = &block;
        jump = next;
        v = load;
    }
    cfg.blocks.push_back(exit);
    RebuildEdges(cfg);
    auto stats = Transform(cfg);
    assert(stats.removed_stores == depth + 1 && stats.removed_loads == depth + 2);
    assert(Instructions(cfg, "%exit").front()->kind.data.ret.value == cfg.params[0]);
}

void Example(koopa_raw_function_t fn) {
    std::string name = fn->name;
    auto cfg = BuildCFG(fn);
    if (name == "@chain") {
        auto& entry = Instructions(cfg, "%entry");
        auto& first = entry[3]->kind.data.store.value;
        auto ten = first;
        first = entry[4]; // 非法循环依赖，输入验证应在提交之前拒绝。
        Unchanged(cfg, "use before definition");
        first = ten;
        auto stats = Transform(cfg);
        assert(stats.promoted_allocs == 3 && stats.replaced_uses == 3);
        assert(Dump(cfg).find("  ret 10\n") != std::string::npos);
        // 验证精确的 Pass 函数签名，独立测试中注册。
        auto second = BuildCFG(fn);
        PassManager<ControlFlowGraph> pm([](const ControlFlowGraph& g) {
            return g.nodes.at(g.blocks.front()).instructions.size();
        });
        pm.Add("Mem2Reg", PromoteMemoryToRegister);
        assert(pm.Run(second) && !pm.Run(second) && Dump(second) == Dump(cfg));
    } else if (name == "@prefix") {
        Prefix(cfg);
    } else if (name == "@swap") {
        auto head = Named(cfg, "%head"), body = Named(cfg, "%body");
        auto n = GetBlockParams(cfg, head).front();
        auto next = Instructions(cfg, "%body").front();
        auto initial = GetEdgeArgs(GetOutgoingEdges(cfg, cfg.blocks.front())[0]).front();
        // 打乱原布局，使使用点在定义块之前。
        std::reverse(cfg.blocks.begin() + 1, cfg.blocks.end());
        Transform(cfg);
        auto p = GetBlockParams(cfg, head);
        assert(p.size() == 3 && p[0] == n);
        auto entry = GetOutgoingEdges(cfg, cfg.blocks.front())[0];
        assert(GetEdgeArgs(entry) == Values({initial, cfg.params[0], cfg.params[1]}));
        assert(GetEdgeArgs(GetOutgoingEdges(cfg, body)[0]) == Values({next, p[2], p[1]}));
        assert(Instructions(cfg, "%exit").front()->kind.data.ret.value == p[1]);
        auto moved = std::move(cfg);
        VerifySSA(moved);
        assert(GetBlockParamOwner(moved, p[2]) == head);
    } else if (name == "@sibling") {
        Transform(cfg);
        auto yes = GetOutgoingEdges(cfg, Named(cfg, "%yes"))[0];
        auto no = GetOutgoingEdges(cfg, Named(cfg, "%no"))[0];
        assert(GetEdgeArgs(yes) == Values{cfg.params[2]});
        assert(GetEdgeArgs(no) == Values{cfg.params[1]});
    } else if (name == "@pruned") {
        auto stats = Transform(cfg);
        assert(stats.inserted_block_params == 0 && stats.inserted_edge_args == 0);
        assert(Dump(cfg).find("ret 3") != std::string::npos);
    } else if (name == "@mixed") {
        auto& entry = Instructions(cfg, "%entry");
        auto store = entry[8], call = entry[10];
        auto stats = Transform(cfg);
        assert(stats.promoted_allocs == 1 && stats.removed_stores == 1);
        assert(store->kind.data.store.value == cfg.params[0]);
        assert(!EraseInstruction(cfg, store) && !EraseInstruction(cfg, call));
        // 该用例刻意把裸 alloc 地址传给调用。SSA 合法，旧后端仍须拒绝。
        try {
            VerifyLoweredCFG(cfg);
            assert(false);
        } catch (const std::runtime_error& e) {
            assert(std::string(e.what()).find("bare allocation") != std::string::npos);
        }
    } else if (name == "@none") {
        Unchanged(cfg, "No promotable");
    } else if (name == "@conflict") {
        assert(AnalyzePromotion(cfg).promotable.size() == 2);
        Unchanged(cfg, "Same-target");
        VerifySSA(cfg);
        auto& br = Instructions(cfg, "%entry").back()->kind.data.branch;
        br.false_bb = br.true_bb;
        RebuildEdges(cfg);
        Unchanged(cfg, "Unreachable");
        cfg.nodes.at(cfg.blocks.front()).successors.clear();
        Unchanged(cfg, "verification failed");
    } else {
        assert(name == "@deep");
        Deep(fn);
    }
}

// 用相同的分支选择序列执行小图，比较读写内存和块参数两种表示的返回值。
// 边实参必须全部先读取再绑定，才能正确处理循环携带的交换。
int Execute(const ControlFlowGraph& cfg, const std::vector<bool>& choices) {
    std::unordered_map<Value, int> values;
    auto read = [&](Value v) {
        return v->kind.tag == KOOPA_RVT_INTEGER ? v->kind.data.integer.value : values.at(v);
    };
    Block bb = cfg.blocks.front();
    std::size_t step = 0;
    while (true) {
        for (auto inst : cfg.nodes.at(bb).instructions) {
            const auto& k = inst->kind;
            if (k.tag == KOOPA_RVT_STORE)
                values[k.data.store.dest] = read(k.data.store.value);
            else if (k.tag == KOOPA_RVT_LOAD)
                values[inst] = read(k.data.load.src);
            else if (k.tag == KOOPA_RVT_BINARY) {
                auto& op = k.data.binary;
                assert(op.op == KOOPA_RBO_ADD);
                values[inst] = read(op.lhs) + read(op.rhs);
            } else if (k.tag == KOOPA_RVT_RETURN)
                return read(k.data.ret.value);
        }
        auto edges = GetOutgoingEdges(cfg, bb);
        bool alternate = step < choices.size() && choices[step];
        ++step;
        auto edge = edges.at(alternate ? 1 : 0);
        bb = GetEdgeTarget(edge);
        const auto& params = GetBlockParams(cfg, bb);
        std::vector<int> incoming;
        for (auto arg : GetEdgeArgs(edge))
            incoming.push_back(read(arg));
        assert(incoming.size() == params.size());
        for (std::size_t i = 0; i < params.size(); ++i)
            values[params[i]] = incoming[i];
    }
}

void RandomGraphs() {
    std::mt19937 rng(55013);
    for (int trial = 0; trial < 1000; ++trial) {
        int count = 3 + rng() % 7;
        std::ostringstream code;
        code << "fun @test(@c: i32): i32 {\n";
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
            code << "  br @c, %b" << i + 1 << ", %b" << target << '\n';
        }
        Parse(code.str(), [&](koopa_raw_function_t fn) {
            auto before = BuildCFG(fn), after = BuildCFG(fn);
            std::shuffle(after.blocks.begin() + 1, after.blocks.end(), rng);
            auto stats = Transform(after);
            assert(stats.promoted_allocs == 3);
            for (int path = 0; path < 10; ++path) {
                std::vector<bool> choices;
                for (int i = 0; i < 30; ++i)
                    choices.push_back(path && rng() % 2);
                assert(Execute(before, choices) == Execute(after, choices));
            }
        });
    }
}

// 调试输出仅由独立测试驱动显式请求，不改变编译器的参数或环境变量。
void Show(koopa_raw_function_t fn) {
    auto cfg = BuildCFG(fn);
    std::cerr << "[Mem2Reg] before\n";
    DumpIR(cfg, std::cerr);
    Mem2RegStats stats;
    if (!PromoteMemoryToRegister(cfg, stats)) {
        std::cerr << "[Mem2Reg] skipped: " << stats.skip_reason << "\n\n";
        return;
    }
    std::cerr << "[Mem2Reg] after: promoted=" << stats.promoted_allocs
              << " params=" << stats.inserted_block_params << " args=" << stats.inserted_edge_args
              << " removed_allocs=" << stats.removed_allocs << " removed_loads=" << stats.removed_loads
              << " removed_stores=" << stats.removed_stores << " replaced_uses=" << stats.replaced_uses
              << '\n';
    DumpIR(cfg, std::cerr);
    std::cerr << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--dump")
        Parse(ir, Show);
    Parse(ir, Example);
    RandomGraphs();
    std::cout << "Mem2Reg tests passed (12000 deep blocks, 1000 random CFGs, 10000 paths)\n";
}
