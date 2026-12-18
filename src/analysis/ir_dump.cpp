#include "ir_dump.hpp"

#include <ostream>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace analysis {
namespace {

using Value = koopa_raw_value_t;
using Block = koopa_raw_basic_block_t;

std::string TypeName(koopa_raw_type_t type) {
    switch (type->tag) {
    case KOOPA_RTT_INT32:
        return "i32";
    case KOOPA_RTT_POINTER:
        return "*" + TypeName(type->data.pointer.base);
    case KOOPA_RTT_ARRAY:
        return "[" + TypeName(type->data.array.base) + ", " +
               std::to_string(type->data.array.len) + "]";
    default:
        throw std::runtime_error("DumpIR: unsupported data type");
    }
}

const char* BinaryName(koopa_raw_binary_op_t op) {
    static const char* const names[] = {
        "ne", "eq", "gt", "lt", "ge", "le", "add", "sub", "mul", "div", "mod",
        "and", "or", "xor", "shl", "shr", "sar"
    };
    if (op < KOOPA_RBO_NOT_EQ || op > KOOPA_RBO_SAR)
        throw std::runtime_error("DumpIR: invalid binary op");
    return names[op];
}

} // namespace

void DumpIR(const ControlFlowGraph& cfg, std::ostream& out) {
    // 先按定义顺序编号，引用后面块中的定义时也能得到同一个名字。
    std::unordered_set<std::string> used;
    std::unordered_map<Value, std::string> values;
    std::unordered_map<Block, std::string> blocks;
    std::size_t next = 0;
    auto name = [&](const char* original, const char* prefix) -> std::string {
        if (original && used.insert(original).second)
            return original;
        std::string id;
        do {
            id = prefix + std::to_string(next++);
        } while (!used.insert(id).second);
        return id;
    };
    auto fn = cfg.function;
    std::vector<Value> params;
    for (std::size_t i = 0; i < fn->params.len; ++i) {
        auto arg = static_cast<Value>(fn->params.buffer[i]);
        params.push_back(arg);
        values.emplace(arg, name(arg->name, "%arg"));
    }
    for (Block bb : cfg.blocks) {
        blocks.emplace(bb, name(bb->name, "%bb"));
        for (Value arg : GetBlockParams(cfg, bb))
            values.emplace(arg, name(arg->name, "%v"));
        for (Value inst : cfg.nodes.at(bb).instructions)
            if (inst->ty->tag != KOOPA_RTT_UNIT)
                values.emplace(inst, name(inst->name, "%v"));
    }
    auto ref = [&](Value v) -> std::string {
        if (v->kind.tag == KOOPA_RVT_INTEGER)
            return std::to_string(v->kind.data.integer.value);
        if (v->kind.tag == KOOPA_RVT_GLOBAL_ALLOC)
            return v->name;
        return values.at(v);
    };
    auto list = [&](const std::vector<Value>& args, bool typed) {
        out << '(';
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (i)
                out << ", ";
            out << ref(args[i]);
            if (typed)
                out << ": " << TypeName(args[i]->ty);
        }
        out << ')';
    };

    out << "fun " << fn->name;
    list(params, true);
    auto ret = fn->ty->data.function.ret;
    if (ret->tag != KOOPA_RTT_UNIT)
        out << ": " << TypeName(ret);
    out << " {\n";
    for (Block bb : cfg.blocks) {
        out << blocks.at(bb);
        if (!GetBlockParams(cfg, bb).empty())
            list(GetBlockParams(cfg, bb), true);
        out << ":\n";
        for (Value inst : cfg.nodes.at(bb).instructions) {
            const auto& k = inst->kind;
            const auto& d = k.data;
            out << "  ";
            if (inst->ty->tag != KOOPA_RTT_UNIT)
                out << ref(inst) << " = ";
            switch (k.tag) {
            case KOOPA_RVT_ALLOC:
                out << "alloc " << TypeName(inst->ty->data.pointer.base);
                break;
            case KOOPA_RVT_LOAD:
                out << "load " << ref(d.load.src);
                break;
            case KOOPA_RVT_STORE:
                out << "store " << ref(d.store.value) << ", " << ref(d.store.dest);
                break;
            case KOOPA_RVT_BINARY:
                out << BinaryName(d.binary.op) << ' ' << ref(d.binary.lhs) << ", " << ref(d.binary.rhs);
                break;
            case KOOPA_RVT_GET_PTR:
                out << "getptr " << ref(d.get_ptr.src) << ", " << ref(d.get_ptr.index);
                break;
            case KOOPA_RVT_GET_ELEM_PTR:
                out << "getelemptr " << ref(d.get_elem_ptr.src) << ", " << ref(d.get_elem_ptr.index);
                break;
            case KOOPA_RVT_CALL:
                out << "call " << d.call.callee->name;
                list(GetAllOperands(inst), false);
                break;
            case KOOPA_RVT_BRANCH:
            case KOOPA_RVT_JUMP:
                if (k.tag == KOOPA_RVT_BRANCH)
                    out << "br " << ref(d.branch.cond);
                else
                    out << "jump ";
                for (Edge edge : GetOutgoingEdges(cfg, bb)) {
                    if (edge.kind != EdgeKind::Jump)
                        out << ", ";
                    out << blocks.at(GetEdgeTarget(edge));
                    auto args = GetEdgeArgs(edge);
                    if (!args.empty())
                        list(args, false);
                }
                break;
            case KOOPA_RVT_RETURN:
                out << "ret";
                if (d.ret.value)
                    out << ' ' << ref(d.ret.value);
                break;
            default:
                throw std::runtime_error("DumpIR: unsupported instruction");
            }
            out << '\n';
        }
    }
    out << "}\n";
}

} // namespace analysis
