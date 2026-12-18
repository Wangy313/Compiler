// 链接 analysis/*.cpp、optimization/*.cpp、backend/*.cpp 和 libkoopa。
// 额外的前端回归：promotion --source > cases.c，然后用 compiler -koopa
// cases.c -o cases.koopa 生成 IR，运行 promotion cases.koopa。
#include "analysis/ir_dump.hpp"
#include "analysis/promotion.hpp"
#include "analysis/verify.hpp"
#include "optimization/pipeline.hpp"

#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <string>
#include <utility>

namespace {

using namespace analysis;
using Value = koopa_raw_value_t;
using Block = koopa_raw_basic_block_t;
using Result = PromotionAnalysisResult;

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
        if (fn->bbs.len) {
            auto cfg = BuildCFG(fn);
            test(cfg);
        }
    }
    koopa_delete_raw_program_builder(builder);
}

// 比较当前及原始定义、指针和按位置展开的全部操作数，包含两臂实参和回边。
std::string Snapshot(const ControlFlowGraph& cfg, bool printable) {
    std::ostringstream out;
    auto bytes = [&](auto p) {
        out << p << ' ';
        out.write(reinterpret_cast<const char*>(p), sizeof(*p));
    };
    auto instruction = [&](Value inst) {
        bytes(inst);
        for (Value op : GetAllOperands(inst))
            bytes(op);
    };
    auto fn = cfg.function;
    bytes(fn);
    for (std::size_t i = 0; i < fn->bbs.len; ++i) {
        auto bb = static_cast<Block>(fn->bbs.buffer[i]);
        bytes(bb);
        for (std::size_t j = 0; j < bb->params.len; ++j)
            bytes(static_cast<Value>(bb->params.buffer[j]));
        for (std::size_t j = 0; j < bb->insts.len; ++j)
            instruction(static_cast<Value>(bb->insts.buffer[j]));
    }
    out << cfg.nodes.size() << ' ' << cfg.operand_slices.size() << ' ' << cfg.param_owners.size();
    for (auto p : cfg.params)
        bytes(p);
    for (auto bb : cfg.blocks) {
        const auto& node = cfg.nodes.at(bb);
        out << "bb " << bb << " pred ";
        for (auto p : node.predecessors)
            out << p << ' ';
        out << "succ ";
        for (auto s : node.successors)
            out << s << ' ';
        for (auto p : GetBlockParams(cfg, bb)) {
            bytes(p);
            out << GetBlockParamOwner(cfg, p);
        }
        for (auto inst : node.instructions)
            instruction(inst);
        for (auto edge : GetOutgoingEdges(cfg, bb)) {
            out << GetEdgeTarget(edge) << ' ';
            for (auto arg : GetEdgeArgs(edge))
                out << arg << ' ';
        }
    }
    for (const auto& pair : cfg.values)
        bytes(&pair.second);
    for (const auto& v : cfg.generated)
        bytes(&v);
    if (printable)
        DumpIR(cfg, out);
    return out.str();
}

std::string Dump(const ControlFlowGraph& cfg, const Result& result) {
    std::ostringstream out;
    DumpPromotionAnalysis(cfg, result, out);
    return out.str();
}

Result Check(const ControlFlowGraph& cfg, bool printable = true) {
    auto before = Snapshot(cfg, printable);
    auto result = AnalyzePromotion(cfg);
    assert(Dump(cfg, result) == Dump(cfg, AnalyzePromotion(cfg)));
    assert(before == Snapshot(cfg, printable));
    return result;
}

Block Named(const ControlFlowGraph& cfg, const std::string& name) {
    for (auto bb : cfg.blocks)
        if (bb->name && name == bb->name)
            return bb;
    throw std::runtime_error("missing test block " + name);
}

// 独立参考判定：沿 CFG 枚举 (块, 进入时是否已赋值) 的所有可达状态。
// 逆向逐指令重算活跃性；按支配边界定义做全表闭包，不读取 frontier。
void Reference(const ControlFlowGraph& cfg, const DominanceInfo& dom, const PromotionInfo& slot) {
    auto alloc = slot.alloc;
    auto reads = [&](Value v) {
        return v->kind.tag == KOOPA_RVT_LOAD && v->kind.data.load.src == alloc;
    };
    auto writes = [&](Value v) {
        return v->kind.tag == KOOPA_RVT_STORE && v->kind.data.store.dest == alloc;
    };
    BlockSet seen[2], must_in = dom.reachable, must_out = dom.reachable, defs, uses;
    bool bad = false;
    std::vector<std::pair<Block, bool>> todo{{dom.entry, false}};
    while (!todo.empty()) {
        auto [bb, assigned] = todo.back();
        todo.pop_back();
        if (!seen[assigned].insert(bb).second)
            continue;
        if (!assigned)
            must_in.erase(bb);
        for (auto v : cfg.nodes.at(bb).instructions) {
            if (v == alloc)
                assigned = false;
            if (reads(v)) {
                uses.insert(bb);
                bad |= !assigned;
            }
            if (writes(v)) {
                defs.insert(bb);
                assigned = true;
            }
        }
        if (!assigned)
            must_out.erase(bb);
        for (auto s : cfg.nodes.at(bb).successors)
            todo.emplace_back(s, assigned);
    }
    assert(defs == slot.def_blocks && uses == slot.use_blocks);
    assert(must_in == slot.must_in_blocks && must_out == slot.must_out_blocks);
    assert(slot.rejection_reason.empty() == (!bad && !uses.empty()));
    if (bad || uses.empty()) {
        assert(slot.phi_blocks.empty());
        return;
    }

    BlockSet in, out, phi;
    bool changed;
    do {
        changed = false;
        for (Block bb : cfg.blocks) {
            const auto& node = cfg.nodes.at(bb);
            bool live = false;
            for (auto succ : node.successors)
                live |= in.count(succ) != 0;
            if (live)
                changed |= out.insert(bb).second;
            for (auto it = node.instructions.rbegin(); it != node.instructions.rend(); ++it) {
                if (*it == alloc || writes(*it))
                    live = false;
                if (reads(*it))
                    live = true;
            }
            if (live)
                changed |= in.insert(bb).second;
        }
    } while (changed);
    assert(in == slot.live_in_blocks && out == slot.live_out_blocks);
    do {
        changed = false;
        for (auto a : cfg.blocks) {
            if (!defs.count(a) && !phi.count(a))
                continue;
            for (auto b : in) {
                if (a != b && dom.Dominates(a, b))
                    continue;
                for (auto p : cfg.nodes.at(b).predecessors)
                    if (dom.Dominates(a, p))
                        changed |= phi.insert(b).second;
            }
        }
    } while (changed);
    assert(phi == slot.phi_blocks);
}

const char* ir = R"(
global @global = alloc i32, 5
decl @sink(*i32)

fun @straight(@n: i32): i32 {
%entry:
  %arg = alloc i32
  %unused = alloc i32
  %empty = alloc i32
  %late = alloc i32
  store @n, %arg
  store 4, %unused
  %v = load %arg
  %w = load %late
  %sum = add %w, 1
  store %sum, %late
  %z = load %empty
  store %v, @global
  %g = load @global
  ret %g
}

fun @escape(@c: i32): i32 {
%entry:
  %a = alloc [i32, 2]
  %el = getelemptr %a, 0
  %x = alloc i32
  %p = getptr %x, 0
  %y = alloc i32
  call @sink(%y)
  %z = alloc i32
  %j = alloc i32
  %ok = alloc i32
  store 1, %ok
  br @c, %left(%z), %right(%z)
%left(%l: *i32):
  jump %end(%j)
%right(%r: *i32):
  %local = alloc i32
  store 2, %local
  %v = load %local
  jump %end(%r)
%end(%e: *i32):
  %result = load %ok
  ret %result
}

fun @call() {
%entry:
  %x = alloc i32
  store 3, %x
  call @sink(%x)
  %v = load %x
  ret
}

fun @ptrslot() {
%entry:
  %x = alloc i32
  %p = alloc *i32
  store %x, %p
  ret
}

fun @diamond(@c: i32): i32 {
%entry:
  %x = alloc i32
  %y = alloc i32
  %z = alloc i32
  %partial = alloc i32
  br @c, %left, %right
%left:
  store 1, %x
  store 2, %y
  store 3, %z
  store 4, %partial
  jump %merge
%right:
  store 5, %x
  store 6, %y
  store 7, %z
  jump %merge
%merge:
  %a = load %x
  store 8, %x
  store 9, %z
  %b = load %z
  %c1 = load %partial
  jump %mid
%mid:
  jump %exit
%exit:
  %d = load %y
  ret %d
}

fun @nested_branch(@c: i32): i32 {
%entry:
  %x = alloc i32
  store 1, %x
  br @c, %inner, %outer_join
%inner:
  br @c, %write, %inner_join
%write:
  store 2, %x
  jump %inner_join
%inner_join:
  jump %outer_join
%outer_join:
  %r = load %x
  ret %r
}

fun @unchanged(@n: i32): i32 {
%entry:
  %x = alloc i32
  store @n, %x
  jump %head
%head:
  %i = load %x
  br %i, %body, %exit
%body:
  jump %head
%exit:
  ret %i
}

fun @loop(@n: i32): i32 {
%entry:
  %x = alloc i32
  %late = alloc i32
  store 0, %x
  jump %head
%head:
  %i = load %x
  %cond = lt %i, @n
  br %cond, %body, %exit
%body:
  %local = alloc i32
  store %i, %local
  %l = load %local
  %next = add %l, 1
  store %i, %x
  store %next, %x
  store 1, %late
  jump %head
%exit:
  %r = load %late
  ret %r
}

fun @nested(@c: i32): i32 {
%entry:
  %x = alloc i32
  store 0, %x
  jump %outer
%outer:
  %a = load %x
  br @c, %inner, %exit
%inner:
  %b = load %x
  store %a, %x
  br @c, %continue, %test
%continue:
  store 1, %x
  jump %inner
%test:
  br @c, %break, %back
%break:
  store 2, %x
  jump %exit
%back:
  br @c, %outer, %inner
%exit:
  %result = load %x
  ret %result
}
)";

void Examples(ControlFlowGraph& cfg) {
    const std::string fn = cfg.function->name;
    auto r = Check(cfg);
    if (fn == "@ptrslot") {
        // 指针槽以及将地址作为 store.value 的形式在 V5.3 即不受支持。
        assert(r.promotable.empty() && r.skip_reason.find("alloc object") != std::string::npos);
        return;
    }
    assert(r.skip_reason.empty());
    auto dom = AnalyzeDominance(cfg);
    for (const auto& slot : r.promotable)
        Reference(cfg, dom, slot);
    const auto& good = r.promotable;
    const auto& bad = r.rejected;
    auto block = [&](const char* name) { return Named(cfg, name); };
    if (fn == "@straight") {
        assert(good.size() == 1 && bad.size() == 3);
        assert(good[0].phi_blocks.empty() && good[0].live_in_blocks.empty());
        assert(bad[0].rejection_reason == "No loads");
        assert(bad[1].stores.empty() && bad[2].stores.size() == 1);
        for (const auto& slot : bad)
            Reference(cfg, dom, slot);
        auto& insts = cfg.nodes.at(dom.entry).instructions;
        auto& undef = cfg.generated.emplace_back();
        undef.ty = cfg.params[0]->ty;
        undef.kind.tag = KOOPA_RVT_UNDEF;
        auto& src = insts[4]->kind.data.store.value;
        src = &undef;
        assert(Check(cfg, false).skip_reason.find("undef") != std::string::npos);
        src = insts[0];
        assert(Check(cfg).skip_reason.find("store type") != std::string::npos);
        src = cfg.params[0];
        auto load = insts[6];
        auto type = load->ty;
        load->ty = insts[0]->ty;
        assert(Check(cfg).skip_reason.find("load type") != std::string::npos);
        load->ty = type;
        insts.back()->kind.data.ret.value = insts[0];
        assert(Check(cfg).skip_reason.find("return type") != std::string::npos);
    } else if (fn == "@escape") {
        assert(good.size() == 1 && bad.size() == 6);
        assert(bad[0].rejection_reason == "Non-scalar allocation");
        assert(bad[1].rejection_reason.find("pointer arithmetic") != std::string::npos);
        assert(bad[2].rejection_reason.find("call") != std::string::npos);
        for (auto i : {3, 4})
            assert(bad[i].rejection_reason.find("edge") != std::string::npos);
        assert(bad[5].rejection_reason == "Non-entry allocation");
    } else if (fn == "@call") {
        assert(good.empty() && bad.size() == 1);
        assert(bad[0].rejection_reason.find("call") != std::string::npos);
    } else if (fn == "@diamond") {
        auto merge = block("%merge"), mid = block("%mid"), exit = block("%exit");
        assert(good.size() == 3 && bad.size() == 1);
        auto& insts = cfg.nodes.at(dom.entry).instructions;
        for (std::size_t i = 0; i < good.size(); ++i)
            assert(good[i].alloc == insts[i]);
        assert(good[0].phi_blocks == BlockSet{merge} && good[1].phi_blocks == BlockSet{merge});
        assert(good[0].live_in_blocks == BlockSet{merge});
        assert(good[1].live_in_blocks == BlockSet({merge, mid, exit}));
        assert(good[2].live_in_blocks.empty() && good[2].phi_blocks.empty());
        assert(!bad[0].must_in_blocks.count(merge));
        Reference(cfg, dom, bad[0]);
        assert(Dump(cfg, r).find("Planned phi nodes: 2") != std::string::npos);
        // 保留右臂及其到 %merge 的边，使一个前驱变为不可达。
        insts.back()->kind.data.branch.false_bb = block("%left");
        RebuildEdges(cfg);
        auto skipped = Check(cfg);
        assert(skipped.skip_reason == "Unreachable blocks" && skipped.promotable.empty());
    } else if (fn == "@nested_branch") {
        auto inner = block("%inner_join"), outer = block("%outer_join");
        assert(good.size() == 1 && good[0].phi_blocks == BlockSet({inner, outer}));
        assert(!dom.frontier.at(block("%write")).count(outer));
    } else if (fn == "@unchanged") {
        // 回边没有写入，入口的初值仍确定可用。若从空 OUT 开始求交将误拒。
        assert(good.size() == 1 && good[0].phi_blocks.empty());
        assert(good[0].must_out_blocks == dom.reachable);
        assert(good[0].live_in_blocks == BlockSet({block("%head"), block("%body")}));
    } else if (fn == "@loop") {
        auto head = block("%head"), body = block("%body");
        assert(good.size() == 1 && good[0].stores.size() == 3);
        assert(good[0].phi_blocks == BlockSet{head});
        assert(good[0].live_in_blocks == BlockSet{head});
        assert(good[0].live_out_blocks == BlockSet({dom.entry, body}));
        assert(bad.size() == 2 && !bad[0].must_in_blocks.count(block("%exit")));
        Reference(cfg, dom, bad[0]);
        assert(bad[1].rejection_reason == "Non-entry allocation");
    } else {
        assert(fn == "@nested" && good.size() == 1);
        auto inner = block("%inner");
        assert(good[0].def_blocks.count(inner) && dom.frontier.at(inner).count(inner));
        assert(good[0].phi_blocks == BlockSet({inner, block("%outer"), block("%exit")}));
    }
}

void RandomGraphs() {
    std::mt19937 rng(54017);
    // 通过顺序边保证全部可达，额外边产生前跳、回边、自环和多入口循环。
    for (int test = 0; test < 1000; ++test) {
        int n = 2 + rng() % 8;
        std::ostringstream code;
        code << "fun @random(@c: i32): i32 {\n";
        int index = 0;
        for (int b = 0; b < n; ++b) {
            code << "%b" << b << ":\n";
            if (b == 0)
                code << "  %x0 = alloc i32\n  %x1 = alloc i32\n  %x2 = alloc i32\n";
            int count = rng() % 8;
            for (int i = 0; i < count; ++i) {
                int k = rng() % 3;
                if (rng() % 2)
                    code << "  store @c, %x" << k << '\n';
                else
                    code << "  %v" << index++ << " = load %x" << k << '\n';
            }
            if (b + 1 == n)
                code << "  ret 0\n";
            else
                code << "  br @c, %b" << b + 1 << ", %b" << 1 + rng() % (n - 1) << '\n';
        }
        Parse(code.str() + "}\n", [](ControlFlowGraph& cfg) {
            auto result = Check(cfg);
            assert(result.skip_reason.empty());
            auto dom = AnalyzeDominance(cfg);
            std::unordered_set<Value> checked;
            for (auto group : {&result.promotable, &result.rejected}) {
                for (const auto& slot : *group) {
                    assert(checked.insert(slot.alloc).second);
                    assert(slot.rejection_reason.empty() == (group == &result.promotable));
                    Reference(cfg, dom, slot);
                }
            }
            assert(checked.size() == 3);
        });
    }
}

const char* sysy = R"(
int inc(int x) { return x + 1; }
int args(int a[], int n) {
    int x = a[0];
    if (n) x = inc(n); else x = getint();
    return x;
}
int loops(int n) {
    int i = 0, sum = 0;
    while (i < n) {
        int j = 0;
        while (j < n) {
            j = j + 1;
            if (j == 2) continue;
            sum = sum + j;
            if (sum > 40) break;
        }
        i = i + 1;
    }
    return sum;
}
int main() {
    int arr[2] = {1, 2};
    int n = getint();
    int dead = 3 + 4;
    int ok = n && args(arr, n);
    if (ok || getint()) n = loops(n);
    return inc(n);
}
)";

void Frontend(const char* path) {
    std::ifstream input(path);
    assert(input);
    std::ostringstream text;
    text << input.rdbuf();
    optimization::Pipeline passes(true);
    int count = 0;
    Parse(text.str(), [&](ControlFlowGraph& cfg) {
        ++count;
        const std::string name = cfg.function->name;
        for (bool optimized : {false, true}) {
            if (optimized)
                passes.RunIR(cfg);
            auto result = Check(cfg);
            std::cout << (optimized ? "After\n" : "Before\n") << Dump(cfg, result);
            assert(result.skip_reason.empty());
            auto dom = AnalyzeDominance(cfg);
            std::unordered_set<Value> current;
            for (auto bb : cfg.blocks)
                for (auto v : cfg.nodes.at(bb).instructions)
                    if (v->kind.tag == KOOPA_RVT_ALLOC)
                        current.insert(v);
            for (const auto& slot : result.promotable) {
                assert(current.erase(slot.alloc));
                Reference(cfg, dom, slot);
            }
            for (const auto& slot : result.rejected)
                assert(current.erase(slot.alloc));
            assert(current.empty());
            if (name == "@loops" || name == "@args" || name == "@main")
                assert(std::any_of(result.promotable.begin(), result.promotable.end(),
                                   [](const auto& slot) { return !slot.phi_blocks.empty(); }));
            if (name == "@main") {
                auto dead = std::count_if(result.rejected.begin(), result.rejected.end(),
                    [](const auto& slot) { return slot.rejection_reason == "No loads"; });
                assert(optimized ? dead == 0 : dead > 0);
            }
        }
    });
    assert(count == 4);
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--source") {
        std::cout << sysy;
        return 0;
    }
    Parse(ir, Examples);
    RandomGraphs();
    if (argc == 2)
        Frontend(argv[1]);
    std::cout << "Promotion tests passed (1000 random CFGs, 3000 slots)\n";
}
