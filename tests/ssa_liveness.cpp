#include "ssa_test.hpp"

#include <random>

namespace {
using namespace ssa_test;

// 独立的程序点图。每个点记录它之前的定义屏障及在这里读取的值。
// 从每个实际 use 反向搜索，第一次遇到该值的定义即截断该路径。
// 不使用被测算法的块级传递函数、迭代顺序或活跃集合来推导期望值。
struct Point {
    Position pos;
    const ValueSet* actual;
    std::vector<std::size_t> previous;
    ValueSet barrier;
    ValueSet expected;
};

void Reference(const ControlFlowGraph& cfg) {
    const auto before = Snapshot(cfg);
    const auto live = AnalyzeSSALiveness(cfg);
    const auto ranges = BuildSSALiveIntervals(cfg, live);
    std::vector<Point> points;
    std::unordered_map<Block, std::size_t> entries;
    std::vector<std::pair<Block, std::size_t>> edges;
    std::vector<std::pair<Value, std::size_t>> calls;
    std::unordered_map<Value, Position> defs;
    std::unordered_map<Value, std::vector<std::size_t>> uses;
    auto add = [&](Position pos, const ValueSet& actual) {
        points.push_back({pos, &actual, {}, {}, {}});
        return points.size() - 1;
    };
    auto use = [&](Value v, std::size_t id) {
        if (v->kind.tag != KOOPA_RVT_INTEGER && v->kind.tag != KOOPA_RVT_ALLOC &&
            v->kind.tag != KOOPA_RVT_GLOBAL_ALLOC)
            uses[v].push_back(id);
    };
    Position pos = 1;
    for (Value p : cfg.params)
        defs[p] = 0;
    for (Block b : cfg.blocks) {
        const auto& node = cfg.nodes.at(b);
        const auto& block = live.blocks.at(b);
        Check(ranges.entries.at(b) == pos, "entry position");
        entries[b] = add(pos, block.live_in);
        auto tail = add(pos, block.body_in);
        points[tail].previous.push_back(entries[b]);
        for (Value p : node.params) {
            points[tail].barrier.insert(p);
            defs[p] = pos;
        }
        Check(points[tail].barrier == block.params, "params");
        ++pos;
        for (Value inst : node.instructions) {
            auto ip = ranges.positions.at(inst);
            Check(ip.use == pos && ip.def == pos + 1, "use/def positions");
            auto read = add(pos++, live.live_before.at(inst));
            auto write = add(pos++, live.live_after.at(inst));
            points[read].previous.push_back(tail);
            points[write].previous.push_back(read);
            tail = write;
            if (inst->ty->tag != KOOPA_RTT_UNIT && inst->kind.tag != KOOPA_RVT_ALLOC) {
                defs[inst] = ip.def;
                points[write].barrier.insert(inst);
            }
            if (inst->kind.tag == KOOPA_RVT_CALL)
                calls.emplace_back(inst, write);
            if (inst->kind.tag == KOOPA_RVT_BRANCH)
                use(inst->kind.data.branch.cond, read);
            else if (inst->kind.tag != KOOPA_RVT_JUMP)
                for (Value v : GetAllOperands(inst))
                    use(v, read);
        }
        Check(ranges.exits.at(b) == pos, "exit position");
        auto end = add(pos, block.live_out);
        points[end].previous.push_back(tail);
        for (Edge e : GetOutgoingEdges(cfg, b)) {
            auto id = add(pos, live.live_edge.at(e));
            points[id].previous.push_back(end);
            edges.emplace_back(GetEdgeTarget(e), id);
            for (Value v : GetEdgeArgs(e))
                use(v, id);
        }
        ++pos;
    }
    for (auto [target, id] : edges)
        points[entries.at(target)].previous.push_back(id);
    Check(edges.size() == live.live_edge.size(), "edge count");
    Check(defs == ranges.definitions && defs.size() == ranges.intervals.size(), "definition index");
    for (auto [v, def] : defs) {
        Position lo = def, hi = def;
        auto stack = uses[v];
        while (!stack.empty()) {
            auto& p = points.at(stack.back());
            stack.pop_back();
            if (!p.expected.insert(v).second)
                continue;
            lo = std::min(lo, p.pos);
            hi = std::max(hi, p.pos);
            if (!p.barrier.count(v))
                stack.insert(stack.end(), p.previous.begin(), p.previous.end());
        }
        const auto& r = Range(ranges, v);
        Check(r.start == lo && r.end == hi, "incorrect interval hull");
    }
    for (const auto& p : points)
        Check(p.expected == *p.actual, "program point mismatch");
    ValueSet across;
    for (auto [call, id] : calls)
        for (Value v : points[id].expected)
            if (v != call)
                across.insert(v);
    Check(across == CollectSSALiveAcrossCalls(live), "across calls mismatch");
    Both(cfg, live, ranges);
    Check(Snapshot(cfg) == before, "CFG changed");
}

void Branches() {
    Program p(R"(
        fun @test(@c: i32, @a: i32, @b: i32): i32 {
        %e: br @c, %l(@a), %r(@b)
        %l(%x: i32): jump %m(%x)
        %r(%y: i32): jump %m(%y)
        %m(%z: i32): ret %z
        })");
    auto cfg = p.Last();
    auto b = cfg.blocks[0];
    auto edges = GetOutgoingEdges(cfg, b);
    auto l = AnalyzeSSALiveness(cfg);
    Check(l.live_edge.at(edges[0]) == ValueSet{cfg.params[1]}, "true edge");
    Check(l.live_edge.at(edges[1]) == ValueSet{cfg.params[2]}, "false edge");
    Check(l.blocks.at(b).live_out == ValueSet{cfg.params[1], cfg.params[2]}, "union");
    Check(l.blocks.at(b).live_in == ValueSet(cfg.params.begin(), cfg.params.end()), "condition");
    Reference(cfg);
    std::reverse(cfg.blocks.begin() + 1, cfg.blocks.end());
    Reference(cfg);
    auto branch = cfg.nodes.at(b).instructions.back();
    branch->kind.data.branch.true_args.len = 0;
    Reject([&] { AnalyzeSSALiveness(cfg); }, "argument");
}

void Loops() {
    Program p(R"(
        fun @nested(@n: i32): i32 {
        %e: jump %outer(0)
        %outer(%i: i32):
          %c = lt %i, @n
          br %c, %head(%i), %exit
        %head(%j: i32):
          %inc = add %j, 1
          br %j, %test, %outer(%inc)
        %test:
          %k = lt %inc, @n
          br %k, %head(%inc), %tail
        %tail: br %i, %outer(%j), %exit
        %exit: ret %i
        })");
    auto cfg = p.Last();
    Reference(cfg);
    auto head = Find(cfg, "%head");
    auto l = AnalyzeSSALiveness(cfg);
    Check(l.blocks.at(head).live_in == ValueSet{cfg.params.front(), GetBlockParams(cfg, Find(cfg, "%outer"))[0]},
          "nested loop live-through");

    Program same("fun @test(@n: i32): i32 { %e: br @n, %x, %x %x: ret @n }");
    auto dup = same.Last();
    Reference(dup);
    Check(AnalyzeSSALiveness(dup).live_edge.size() == 2, "same target arms");

    Program dead("fun @test(@n: i32): i32 { %e: br @n, %x, %y %x: ret 0 %y: ret @n }");
    auto graph = dead.Last();
    auto& br = graph.nodes.at(graph.blocks[0]).instructions[0]->kind.data.branch;
    br.false_bb = br.true_bb;
    RebuildEdges(graph);
    Reject([&] { AnalyzeSSALiveness(graph); }, "unreachable");
}

void CallsAndPointers() {
    Program p(R"(
        global @g = alloc i32, 0
        decl @f(i32): i32
        fun @test(@n: i32, @p: *i32): i32 {
        %e:
          %a = alloc i32
          %q = getptr @p, 1
          jump %b(@n, %q, %a, @g)
        %b(%x: i32, %z: *i32, %s: *i32, %g: *i32):
          %v = load %z
          %r = call @f(%v)
          %w = add %x, %r
          %t = call @f(%r)
          jump %end(%w, %t, 42, %w)
        %end(%y: i32, %u: i32, %d: i32, %k: i32):
          %sum = add %y, %u
          ret %sum
        })");
    auto cfg = p.Last();
    Reference(cfg);
    auto b = Find(cfg, "%b");
    const auto& n = cfg.nodes.at(b);
    auto live = AnalyzeSSALiveness(cfg);
    Check(CollectSSALiveAcrossCalls(live) == ValueSet{n.params[0], n.instructions[2]}, "call result/operand");
    Check(live.blocks.at(b).live_out == ValueSet{n.instructions[2], n.instructions[3]}, "edge after call");
    Check(live.blocks.at(cfg.blocks[0]).live_out ==
          ValueSet{cfg.params[0], cfg.nodes.at(cfg.blocks[0]).instructions[1]}, "addresses");
    Reject([&] { AnalyzeLiveness(cfg); }, "not supported");
    std::ostringstream a, other;
    DumpSSALiveness(cfg, live, a);
    DumpSSALiveness(cfg, AnalyzeSSALiveness(cfg), other);
    Check(a.str() == other.str() && a.str().find("Arguments: [%w, %t, 42, %w]") != std::string::npos,
          "unstable or unordered dump");
}

// 在回边前插入足够长的计算链，检查只用于回边的旧调用结果跨过另一次调用。
void LongBackedge() {
    std::ostringstream ir;
    ir << R"(
        decl @f(i32): i32
        fun @loop(@n: i32): i32 {
        %e: jump %head(@n)
        %head(%i: i32): br %i, %body, %done
        %body:
          %next = call @f(%i)
          %a0 = add %i, 1
    )";
    for (int i = 1; i <= 128; ++i)
        ir << "%a" << i << " = add %a" << i - 1 << ", 1\n";
    ir << R"(
          %unused = call @f(%a128)
          jump %head(%next)
        %done: ret %i
        })";
    Program p(ir.str());
    auto cfg = p.Last();
    Reference(cfg);
    Block body = Find(cfg, "%body");
    auto next = cfg.nodes.at(body).instructions[0];
    auto i = GetBlockParams(cfg, Find(cfg, "%head"))[0];
    auto live = AnalyzeSSALiveness(cfg);
    auto ranges = BuildSSALiveIntervals(cfg, live);
    Check(live.blocks.at(body).live_out == ValueSet{next}, "loop backedge only");
    Check(CollectSSALiveAcrossCalls(live) == ValueSet{i, next}, "loop cross-call values");
    const auto& r = Range(ranges, next);
    Check(r.start == ranges.positions.at(next).def && r.end == ranges.exits.at(body) &&
          r.end - r.start > 256, "long loop-carried source");
}

// 主链保证可达，第二分支随机选择前向、回边或自环，最后打乱非入口布局。
std::string Generate(std::mt19937& rng) {
    int count = 3 + rng() % 7;
    std::ostringstream out;
    out << "decl @f(i32): i32\nfun @r(@n: i32, @m: i32): i32 {\n%e: jump %b1(@n,@m)\n";
    for (int i = 1; i <= count; ++i) {
        std::string id = std::to_string(i);
        std::string x = "%x" + id, y = "%y" + id, t = "%t" + id;
        out << "%b" << id << "(" << x << ": i32," << y << ": i32):\n" << t << " = ";
        if (rng() % 3)
            out << "add " << x << ", " << (rng() % 2 ? y : "@m");
        else
            out << "call @f(" << y << ")";
        out << '\n';
        std::string choices[] = {x, y, t, "@n", "@m", "0", "1"};
        auto pick = [&] { return choices[rng() % 7]; };
        auto edge = [&](int target) {
            out << "%b" << target << '(' << pick() << ',' << pick() << ')';
        };
        if (i == count) {
            out << "ret " << t << '\n';
        } else if (rng() % 4) {
            int other = 1 + rng() % (count - 1);
            if (other >= i + 1)
                ++other;
            out << "br " << choices[rng() % 3] << ", ";
            edge(i + 1);
            out << ", ";
            edge(other);
            out << '\n';
        } else {
            out << "jump ";
            edge(i + 1);
            out << '\n';
        }
    }
    return out.str() + "}\n";
}

} // namespace

int main() {
    Branches();
    Loops();
    CallsAndPointers();
    LongBackedge();
    std::mt19937 rng(0x58aa);
    for (int i = 0; i < 1000; ++i) {
        Program p(Generate(rng));
        auto cfg = p.Last();
        std::shuffle(cfg.blocks.begin() + 1, cfg.blocks.end(), rng);
        try {
            Reference(cfg);
        } catch (...) {
            std::cerr << "seed 0x58aa case " << i << '\n';
            DumpIR(cfg, std::cerr);
            throw;
        }
    }
    std::cout << "SSA liveness: fixtures + 1000 randomized CFGs, seed 0x58aa passed\n";
}
