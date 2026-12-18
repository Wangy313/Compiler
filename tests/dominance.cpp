// 在项目根目录运行：
// g++ -std=c++17 -Isrc -I"$CDE_INCLUDE_PATH" tests/dominance.cpp src/analysis/{cfg,dominance}.cpp
//     -L"$CDE_LIBRARY_PATH/native" -lkoopa -lpthread -ldl -o /tmp/dominance-test
#include "analysis/dominance.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using Block = koopa_raw_basic_block_t;
using analysis::BlockSet;
using analysis::ControlFlowGraph;
using analysis::DominanceInfo;
using Sets = std::unordered_map<Block, BlockSet>;

// 同一份 CFG 前后做快照，连同指令内的指针和变长实参逐字节比较。
std::string Snapshot(const ControlFlowGraph& cfg) {
    std::ostringstream out;
    auto slice = [&](const koopa_raw_slice_t& args) {
        for (std::size_t i = 0; i < args.len; ++i)
            out << args.buffer[i] << ' ';
    };
    out << cfg.function << ' ' << cfg.nodes.size() << ' ' << cfg.values.size() << ' '
        << cfg.generated.size() << ' ';
    for (auto param : cfg.params)
        out << param << ' ';
    for (Block bb : cfg.blocks) {
        const auto& node = cfg.nodes.at(bb);
        out << "block " << bb << ' ';
        slice(bb->params);
        out << "pred ";
        for (Block pred : node.predecessors)
            out << pred << ' ';
        out << "succ ";
        for (Block succ : node.successors)
            out << succ << ' ';
        for (auto inst : node.instructions) {
            out << "inst " << inst << ' ';
            out.write(reinterpret_cast<const char*>(inst), sizeof(*inst));
            const auto& k = inst->kind;
            if (k.tag == KOOPA_RVT_CALL)
                slice(k.data.call.args);
            if (k.tag == KOOPA_RVT_JUMP)
                slice(k.data.jump.args);
            if (k.tag == KOOPA_RVT_BRANCH) {
                slice(k.data.branch.true_args);
                slice(k.data.branch.false_args);
            }
        }
    }
    return out.str();
}

// 小图的参考算法。与正式实现独立地做可达性搜索和支配集合求交。
Sets ReferenceDom(const ControlFlowGraph& cfg) {
    if (cfg.blocks.empty())
        return {};
    Block entry = cfg.blocks.front();
    std::vector<Block> blocks{entry};
    BlockSet reachable{entry};
    for (std::size_t i = 0; i < blocks.size(); ++i)
        for (Block next : cfg.nodes.at(blocks[i]).successors)
            if (reachable.insert(next).second)
                blocks.push_back(next);

    Sets dom;
    for (Block bb : blocks)
        dom[bb] = bb == entry ? BlockSet{entry} : reachable;
    bool changed;
    do {
        changed = false;
        for (Block bb : blocks) {
            if (bb == entry)
                continue;
            BlockSet common = reachable;
            for (Block pred : cfg.nodes.at(bb).predecessors) {
                if (!reachable.count(pred))
                    continue;
                for (auto it = common.begin(); it != common.end();) {
                    if (dom.at(pred).count(*it))
                        ++it;
                    else
                        it = common.erase(it);
                }
            }
            common.insert(bb);
            if (common != dom.at(bb)) {
                dom.at(bb) = std::move(common);
                changed = true;
            }
        }
    } while (changed);
    return dom;
}

// x 支配 y 的至少一个可达前驱，但不严格支配 y。
Sets ReferenceDF(const ControlFlowGraph& cfg, const Sets& dom) {
    Sets df;
    for (const auto& [x, ancestors] : dom) {
        df.try_emplace(x);
        for (const auto& [y, dominators] : dom) {
            if (x != y && dominators.count(x))
                continue;
            for (Block pred : cfg.nodes.at(y).predecessors)
                if (dom.count(pred) && dom.at(pred).count(x))
                    df.at(x).insert(y);
        }
    }
    return df;
}

// 反复扫描所有块，直到 DF 的并集不再增长。
BlockSet ReferenceIDF(const Sets& df, const BlockSet& defs) {
    BlockSet result;
    std::size_t size;
    do {
        size = result.size();
        for (const auto& [bb, targets] : df)
            if (defs.count(bb) || result.count(bb))
                result.insert(targets.begin(), targets.end());
    } while (size != result.size());
    return result;
}

void Postorder(const ControlFlowGraph& cfg, Block bb, BlockSet& seen, std::vector<Block>& order) {
    if (!seen.insert(bb).second)
        return;
    for (Block succ : cfg.nodes.at(bb).successors)
        Postorder(cfg, succ, seen, order);
    order.push_back(bb);
}

std::string Dump(const ControlFlowGraph& cfg, const DominanceInfo& info) {
    std::ostringstream out;
    analysis::DumpDominance(cfg, info, out);
    return out.str();
}

DominanceInfo Check(const ControlFlowGraph& cfg) {
    const auto before = Snapshot(cfg);
    const auto dom = ReferenceDom(cfg);
    const auto df = ReferenceDF(cfg, dom);
    auto info = analysis::AnalyzeDominance(cfg);
    assert(info.entry == (cfg.blocks.empty() ? nullptr : cfg.blocks.front()));
    BlockSet seen;
    std::vector<Block> postorder;
    if (info.entry)
        Postorder(cfg, info.entry, seen, postorder);
    assert(info.reachable == seen && seen.size() == dom.size());
    assert(info.rpo == std::vector<Block>(postorder.rbegin(), postorder.rend()));
    assert(info.idom.size() == dom.size() && info.children.size() == dom.size());
    assert(info.frontier == df);
    assert(!info.Dominates(nullptr, nullptr));
    assert(info.ComputeIDF({}).empty());

    BlockSet defs{nullptr};
    std::size_t index = 0;
    std::unordered_map<Block, std::vector<Block>> children;
    for (Block b : cfg.blocks) {
        assert(!info.Dominates(nullptr, b) && !info.Dominates(b, nullptr));
        for (Block a : cfg.blocks) {
            bool expected = dom.count(b) && dom.at(b).count(a);
            assert(info.Dominates(a, b) == expected);
        }
        assert(info.ComputeIDF({b}) == ReferenceIDF(df, {b}));
        if (index++ % 2 || !dom.count(b))
            defs.insert(b);
        if (!dom.count(b))
            continue;

        // 严格支配者形成一条链，最深者的支配集合恰好少 b 自身。
        Block parent = nullptr;
        for (Block d : dom.at(b))
            if (d != b && dom.at(d).size() + 1 == dom.at(b).size())
                parent = d;
        assert((b == info.entry) == (parent == nullptr));
        assert(info.idom.at(b) == parent);
        children.try_emplace(b);
        if (parent)
            children[parent].push_back(b);
    }
    assert(info.children == children);
    assert(info.ComputeIDF(defs) == ReferenceIDF(df, defs));
    assert(info.ComputeIDF(seen) == ReferenceIDF(df, seen));
    const auto dump = Dump(cfg, info);
    assert(dump == Dump(cfg, analysis::AnalyzeDominance(cfg)));
    assert((dump.find("Reachable: no") != std::string::npos) == (seen.size() < cfg.blocks.size()));
    assert(Snapshot(cfg) == before);
    return info;
}

const char* ir = R"(
decl @identity(i32): i32

fun @single(): i32 {
%entry:
  ret 0
}

fun @line(): i32 {
%entry:
  %slot = alloc i32
  store 1, %slot
  jump %mid
%mid:
  %v = load %slot
  jump %out
%out:
  ret %v
}

fun @diamond(@c: i32): i32 {
%entry:
  br @c, %left, %right
%left:
  jump %merge
%right:
  jump %merge
%merge:
  ret 1
}

fun @cascade(@c: i32): i32 {
%entry:
  br @c, %fork, %out
%fork:
  br @c, %a, %b
%a:
  jump %mid
%b:
  jump %mid
%mid:
  jump %out
%out:
  ret 0
}

fun @loop(@c: i32): i32 {
%entry:
  jump %head
%head:
  br @c, %body, %out
%body:
  jump %head
%out:
  ret 0
}

fun @self(@c: i32): i32 {
%entry:
  jump %head
%head:
  br @c, %head, %out
%out:
  ret 0
}

fun @nested(@c: i32): i32 {
%entry:
  jump %outer
%outer:
  br @c, %inner, %out
%inner:
  br @c, %body, %latch
%body:
  jump %inner
%latch:
  jump %outer
%out:
  ret 0
}

fun @multiple(@c: i32): i32 {
%entry:
  jump %head
%head:
  br @c, %fork, %out
%fork:
  br @c, %a, %b
%a:
  jump %head
%b:
  jump %head
%out:
  ret 0
}

fun @duplicate(@c: i32): i32 {
%entry:
  br @c, %out, %out
%out:
  ret 0
}

fun @arguments(@c: i32): i32 {
%entry:
  %v = call @identity(@c)
  br @c, %left(%v), %right(2)
%left(%x: i32):
  jump %merge(%x)
%right(%y: i32):
  jump %merge(%y)
%merge(%answer: i32):
  ret %answer
}
)";

void CheckKoopa() {
    koopa_program_t program;
    auto status = koopa_parse_from_string(ir, &program);
    assert(status == KOOPA_EC_SUCCESS);
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    koopa_delete_program(program);

    unsigned checked = 0;
    for (unsigned i = 0; i < raw.funcs.len; ++i) {
        auto func = static_cast<koopa_raw_function_t>(raw.funcs.buffer[i]);
        if (!func->bbs.len)
            continue;
        auto cfg = analysis::BuildCFG(func);
        std::string name = func->name;
        auto block = [&](const std::string& label) -> Block {
            for (Block bb : cfg.blocks)
                if (label == bb->name)
                    return bb;
            throw std::logic_error("missing block " + label);
        };
        if (name == "@line")
            std::swap(cfg.blocks[1], cfg.blocks[2]);
        if (name == "@diamond")
            cfg.blocks = {block("%entry"), block("%merge"), block("%right"), block("%left")};
        const auto info = Check(cfg);
        Block entry = block("%entry");
        if (name == "@single") {
            assert(info.entry == entry && info.idom.at(entry) == nullptr);
        } else if (name == "@line") {
            assert(info.rpo != cfg.blocks);
            assert(info.idom.at(block("%out")) == block("%mid"));
        } else if (name == "@diamond") {
            Block merge = block("%merge");
            assert(info.idom.at(merge) == entry);
            assert(info.frontier.at(block("%left")) == BlockSet{merge});
            assert(info.frontier.at(block("%right")) == BlockSet{merge});
            const auto dump = Dump(cfg, info);
            assert(dump.find("Function: @diamond") != std::string::npos);
            assert(dump.find("  Children: [%merge, %right, %left]") != std::string::npos);
            assert(dump.find("Block: %merge") < dump.find("Block: %right"));
            assert(dump.find("  Frontier: [%merge]") != std::string::npos);
        } else if (name == "@cascade") {
            Block a = block("%a"), mid = block("%mid"), out = block("%out");
            assert(info.frontier.at(a) == BlockSet{mid});
            assert(info.ComputeIDF({a}) == BlockSet({mid, out}));
        } else if (name == "@self" || name == "@loop" || name == "@multiple") {
            Block head = block("%head");
            assert(info.frontier.at(head) == BlockSet{head});
            assert(info.ComputeIDF({head}) == BlockSet{head});
            assert(info.Dominates(head, block("%out")));
            if (name == "@multiple") {
                assert(cfg.nodes.at(head).predecessors.size() == 3);
                for (auto label : {"%a", "%b", "%fork"})
                    assert(info.frontier.at(block(label)) == BlockSet{head});
            }
        } else if (name == "@nested") {
            Block outer = block("%outer"), inner = block("%inner");
            assert(info.Dominates(outer, block("%body")));
            assert(info.frontier.at(inner) == BlockSet({inner, outer}));
            auto pos = [&](Block bb) { return std::find(cfg.blocks.begin(), cfg.blocks.end(), bb); };
            const auto expected = pos(outer) < pos(inner) ? "[%outer, %inner]" : "[%inner, %outer]";
            assert(Dump(cfg, info).find(std::string("  Frontier: ") + expected) != std::string::npos);
        } else if (name == "@duplicate") {
            assert(cfg.nodes.at(entry).successors.size() == 1);
            assert(cfg.nodes.at(block("%out")).predecessors.size() == 1);
        } else if (name == "@arguments") {
            const auto& branch = cfg.nodes.at(entry).instructions.back()->kind.data.branch;
            assert(branch.true_args.len == 1 && branch.false_args.len == 1);
            assert(block("%merge")->params.len == 1);
            assert(info.idom.at(block("%merge")) == entry);
        }
        ++checked;
    }
    assert(checked == 10);
    koopa_delete_raw_program_builder(builder);
}

// libkoopa 可能丢弃不可达块。直接构造内存中的终结指令，仍用 RebuildEdges 建边。
using Targets = std::vector<std::vector<std::size_t>>;

void CheckGraph(const Targets& targets, bool reject = false) {
    std::vector<koopa_raw_basic_block_data_t> blocks(targets.size());
    koopa_raw_type_kind_t unit{}, i32{};
    unit.tag = KOOPA_RTT_UNIT;
    i32.tag = KOOPA_RTT_INT32;
    koopa_raw_value_data_t cond{};
    cond.ty = &i32;
    cond.kind.tag = KOOPA_RVT_INTEGER;
    cond.kind.data.integer.value = 1;
    const koopa_raw_slice_t args{nullptr, 0, KOOPA_RSIK_VALUE};
    ControlFlowGraph cfg;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& edges = targets[i];
        auto& term = cfg.generated.emplace_back();
        term.ty = &unit;
        if (edges.empty()) {
            term.kind.tag = KOOPA_RVT_RETURN;
            term.kind.data.ret = {nullptr};
        } else if (edges.size() == 1) {
            term.kind.tag = KOOPA_RVT_JUMP;
            term.kind.data.jump = {&blocks.at(edges[0]), args};
        } else {
            assert(edges.size() == 2);
            term.kind.tag = KOOPA_RVT_BRANCH;
            term.kind.data.branch = {&cond, &blocks.at(edges[0]), &blocks.at(edges[1]), args, args};
        }
        cfg.blocks.push_back(&blocks[i]);
        cfg.nodes[&blocks[i]].instructions.push_back(&term);
    }
    analysis::RebuildEdges(cfg);
    if (reject) {
        const auto before = Snapshot(cfg);
        try {
            analysis::AnalyzeDominance(cfg);
            assert(false);
        } catch (const std::invalid_argument& error) {
            assert(std::string(error.what()).find("entry") != std::string::npos);
        }
        assert(before == Snapshot(cfg));
        return;
    }
    Check(cfg);
}

void CheckRandomGraphs() {
    std::mt19937 random(0x5A17);
    for (int trial = 0; trial < 1000; ++trial) {
        const std::size_t n = 2 + random() % 11;
        Targets targets(n);
        for (std::size_t i = 0; i < n; ++i) {
            // 一半图保证全图可达，另一半允许不可达分量。
            if (trial % 2 == 0 && i + 1 < n)
                targets[i].push_back(i + 1);
            else if (i == 0 || random() % 4)
                targets[i].push_back(1 + random() % (n - 1));
            if (!targets[i].empty() && random() % 2)
                targets[i].push_back(1 + random() % (n - 1));
        }
        CheckGraph(targets);
    }
}

} // namespace

int main() {
    Check(ControlFlowGraph{});
    CheckKoopa();
    CheckGraph({{1}, {2}, {}, {2}});             // 不可达前驱
    CheckGraph({{1}, {}, {3}, {2, 1}, {0}});    // 不可达 SCC 与不可达的入口前驱
    CheckGraph({{1, 2}, {3}, {3}, {1, 2}});    // 双入口的不可规约循环
    CheckGraph({{0}}, true);                    // 入口自环
    CheckGraph({{1}, {2}, {0}}, true);          // 可达路径回到入口
    CheckRandomGraphs();
    std::cout << "Dominance tests passed (including 1000 random CFGs)\n";
}
