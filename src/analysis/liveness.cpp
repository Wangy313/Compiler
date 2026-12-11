#include "liveness.hpp"

#include <algorithm>
#include <cstddef>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace analysis {
namespace {

// 从存放 Koopa 值的切片中取出第 i 个值，供调用方访问指令或函数参数。
koopa_raw_value_t At(const koopa_raw_slice_t& slice, std::size_t i) {
    return reinterpret_cast<koopa_raw_value_t>(slice.buffer[i]);
}

// 将切片中的值按原顺序追加到操作数列表，用于收集 call 的所有实参。
void AddSlice(std::vector<koopa_raw_value_t>& operands, const koopa_raw_slice_t& slice) {
    for (std::size_t i = 0; i < slice.len; ++i) {
        operands.push_back(At(slice, i));
    }
}

// 收集指令读取且需要跟踪的值，并去重。例如 add %x, %x 只把 %x 计入集合一次。
ValueSet TrackedOperands(koopa_raw_value_t inst) {
    ValueSet result;
    for (auto value : GetOperands(inst)) {
        if (IsTrackedValue(value)) {
            result.insert(value);
        }
    }
    return result;
}

using NameMap = std::unordered_map<koopa_raw_value_t, std::string>;

// 把集合中的值转换成调试名称并按名称排序，使同一集合每次输出的顺序一致。
void DumpSet(const ValueSet& values, const NameMap& names, std::ostream& out) {
    std::vector<std::string> sorted;
    for (auto value : values)
        sorted.push_back(names.at(value));
    std::sort(sorted.begin(), sorted.end());
    out << '{';
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        if (i)
            out << ", ";
        out << sorted[i];
    }
    out << '}';
}

} // namespace

// 判断一个值是否参与活跃性分析。跟踪 i32 或指针类型的形参，以及下列指令产生的结果。
bool IsTrackedValue(koopa_raw_value_t value) {
    if (!value)
        return false;
    if (value->ty->tag != KOOPA_RTT_INT32 && value->ty->tag != KOOPA_RTT_POINTER)
        return false;
    switch (value->kind.tag) {
    case KOOPA_RVT_FUNC_ARG_REF:
    case KOOPA_RVT_BINARY:
    case KOOPA_RVT_LOAD:
    case KOOPA_RVT_CALL:
    case KOOPA_RVT_GET_PTR:
    case KOOPA_RVT_GET_ELEM_PTR:
        return true;
    default:
        return false;
    }
}

// 按指令种类提取它读取的原始操作数。例如 store %x, %p 同时读取待写入的值和目标地址。
std::vector<koopa_raw_value_t> GetOperands(koopa_raw_value_t inst) {
    const auto& k = inst->kind;
    std::vector<koopa_raw_value_t> operands;
    switch (k.tag) {
    case KOOPA_RVT_ALLOC:
        break;
    case KOOPA_RVT_BINARY:
        operands = {k.data.binary.lhs, k.data.binary.rhs};
        break;
    case KOOPA_RVT_LOAD:
        operands = {k.data.load.src};
        break;
    case KOOPA_RVT_STORE:
        operands = {k.data.store.value, k.data.store.dest};
        break;
    case KOOPA_RVT_GET_PTR:
        operands = {k.data.get_ptr.src, k.data.get_ptr.index};
        break;
    case KOOPA_RVT_GET_ELEM_PTR:
        operands = {k.data.get_elem_ptr.src, k.data.get_elem_ptr.index};
        break;
    case KOOPA_RVT_CALL:
        AddSlice(operands, k.data.call.args);
        break;
    case KOOPA_RVT_BRANCH:
        operands.push_back(k.data.branch.cond);
        // 与当前 RISC-V 后端一致：暂不支持基本块参数。
        if (k.data.branch.true_args.len || k.data.branch.false_args.len)
            throw std::runtime_error("Liveness: branch arguments not supported");
        break;
    case KOOPA_RVT_JUMP:
        if (k.data.jump.args.len)
            throw std::runtime_error("Liveness: jump arguments not supported");
        break;
    case KOOPA_RVT_RETURN:
        if (k.data.ret.value)
            operands.push_back(k.data.ret.value);
        break;
    default:
        throw std::runtime_error("Liveness: unsupported instruction");
    }
    return operands;
}

// 沿函数的控制流图反向传播活跃集合，求出块入口、块出口以及每条指令执行后仍需保留的值。
LivenessResult AnalyzeLiveness(const ControlFlowGraph& cfg) {
    LivenessResult result;

    // 顺序扫描基本块，构建 USE / DEF。
    for (auto bb : cfg.blocks) {
        if (bb->params.len) {
            throw std::runtime_error("Liveness: block parameters not supported");
        }
        auto& info = result.blocks[bb];
        for (std::size_t i = 0; i < bb->insts.len; ++i) {
            auto inst = At(bb->insts, i);
            // 计算USE
            for (auto operand : TrackedOperands(inst)) {
                if (info.def.find(operand) == info.def.end()) { // 判断有没有被def
                    info.use.insert(operand);
                }
            }
            // 计算DEF
            if (IsTrackedValue(inst)) {
                info.def.insert(inst);
            }
        }
    }

    // 从空集开始，反向迭代至不动点。
    bool changed;
    do {
        changed = false;
        for (auto it = cfg.blocks.rbegin(); it != cfg.blocks.rend(); ++it) {
            auto bb = *it;
            auto& info = result.blocks.at(bb);
            ValueSet new_out;
            // 任一后继块入口需要的值，都必须在当前块出口可用。
            for (auto succ : cfg.nodes.at(bb).successors) {
                const auto& in = result.blocks.at(succ).live_in;
                new_out.insert(in.begin(), in.end());
            }
            // LiveIn = USE ∪ (LiveOut − DEF)，块内定义的值可以在本块执行时产生。
            ValueSet new_in = info.use;
            for (auto value : new_out) {
                if (info.def.find(value) == info.def.end())
                    new_in.insert(value);
            }
            if (new_in != info.live_in || new_out != info.live_out) {
                info.live_in = std::move(new_in);
                info.live_out = std::move(new_out);
                changed = true;
            }
        }
    } while (changed);

    // 从 LiveOut 出发逆序扫描，得到每条指令执行后的活跃集合。
    for (auto bb : cfg.blocks) {
        ValueSet live = result.blocks.at(bb).live_out;
        for (std::size_t i = bb->insts.len; i > 0; --i) {
            auto inst = At(bb->insts, i - 1);
            // 先把当前集合存下来。此时集合里装的就是“执行完这条指令后的活跃变量”
            result.live_after.emplace(inst, live);
            // 倒推一步：这条指令如果定义了某个变量，那在它执行前，这个变量还没出生，把它从集合里删掉。
            if (IsTrackedValue(inst))
                live.erase(inst);
            // 倒推一步：这条指令用到了哪些变量？在它执行前，这些变量必须活着。把它们加进集合。
            auto operands = TrackedOperands(inst);
            live.insert(operands.begin(), operands.end());
        }
        if (live != result.blocks.at(bb).live_in) // 匹配正确率
            throw std::logic_error("Liveness: inconsistent LiveIn");
    }
    return result;
}

// 将分析结果写到 out，逐块列出 USE、DEF、LiveIn 和 LiveOut，再逐条输出指令的 LiveAfter。
void DumpLiveness(const ControlFlowGraph& cfg, const LivenessResult& result, std::ostream& out) {
    // Raw IR 的匿名中间值可能没有 name，给它们稳定的调试编号。
    NameMap names;
    // 登记参与分析的值，让同一个值在各处输出时都能用同一名称辨认。
    auto record = [&](koopa_raw_value_t value) {
        if (!IsTrackedValue(value))
            return;
        std::string name = value->name ? value->name : "v#" + std::to_string(names.size());
        names.emplace(value, std::move(name));
    };
    for (std::size_t i = 0; i < cfg.function->params.len; ++i)
        record(At(cfg.function->params, i));
    for (auto bb : cfg.blocks)
        for (std::size_t i = 0; i < bb->insts.len; ++i)
            record(At(bb->insts, i));

    out << "Liveness: " << (cfg.function->name ? cfg.function->name : "<unnamed>") << '\n';
    for (auto bb : cfg.blocks) {
        const auto& info = result.blocks.at(bb);
        out << "BasicBlock: " << (bb->name ? bb->name : "<unnamed>") << '\n';
        out << "  USE     = ";
        DumpSet(info.use, names, out);
        out << "\n  DEF     = ";
        DumpSet(info.def, names, out);
        out << "\n  LiveIn  = ";
        DumpSet(info.live_in, names, out);
        out << "\n  LiveOut = ";
        DumpSet(info.live_out, names, out);
        out << '\n';
        for (std::size_t i = 0; i < bb->insts.len; ++i) {
            auto inst = At(bb->insts, i);
            out << "  I" << i << " def=";
            if (IsTrackedValue(inst))
                out << names.at(inst);
            else
                out << '-';
            out << " use=";
            DumpSet(TrackedOperands(inst), names, out);
            out << " LiveAfter=";
            DumpSet(result.live_after.at(inst), names, out);
            out << '\n';
        }
    }
}

} // namespace analysis
