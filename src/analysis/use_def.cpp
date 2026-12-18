#include "use_def.hpp"

#include <algorithm>
#include <stdexcept>

namespace analysis {
namespace {

using Value = koopa_raw_value_t;

bool CanErase(Value inst) {
    switch (inst->kind.tag) {
    case KOOPA_RVT_ALLOC:
    case KOOPA_RVT_LOAD:
    case KOOPA_RVT_BINARY:
    case KOOPA_RVT_GET_PTR:
    case KOOPA_RVT_GET_ELEM_PTR:
        return true;
    default:
        return false;
    }
}

} // namespace

UseDefInfo BuildUseDef(const ControlFlowGraph& cfg) {
    UseDefInfo result;
    for (auto bb : cfg.blocks)
        for (auto inst : cfg.nodes.at(bb).instructions)
            for (auto site : GetOperandSites(inst))
                result.uses_[site.value].push_back({bb, inst, site.kind, site.index});
    return result;
}

const std::vector<Use>& UseDefInfo::GetUses(Value value) const {
    static const std::vector<Use> empty;
    auto it = uses_.find(value);
    return it == uses_.end() ? empty : it->second;
}

std::vector<Value> UseDefInfo::GetUsers(Value value) const {
    std::vector<Value> users;
    // 按指令顺序建表，同一条指令的所有使用必定相邻。
    for (const auto& use : GetUses(value))
        if (users.empty() || users.back() != use.user)
            users.push_back(use.user);
    return users;
}

std::size_t ReplaceUses(ControlFlowGraph& cfg, const ValueMap& replacements) {
    if (replacements.empty())
        return 0;

    // 仅以当前定义序列为准。ConstProp 已折叠的整数可脱离指令序列使用。
    std::unordered_set<Value> defined(cfg.params.begin(), cfg.params.end());
    for (auto bb : cfg.blocks) {
        const auto& node = cfg.nodes.at(bb);
        defined.insert(node.params.begin(), node.params.end());
        defined.insert(node.instructions.begin(), node.instructions.end());
    }
    auto check = [&](Value v) {
        if (!v || !v->ty || v->ty->tag == KOOPA_RTT_UNIT)
            throw std::invalid_argument("ReplaceUses: null or unit value");
        if (!defined.count(v) && v->kind.tag != KOOPA_RVT_INTEGER &&
            v->kind.tag != KOOPA_RVT_GLOBAL_ALLOC)
            throw std::invalid_argument("ReplaceUses: not a current definition");
    };
    for (const auto& [from, to] : replacements) {
        check(from);
        check(to);
        if (!SameType(from->ty, to->ty))
            throw std::invalid_argument("ReplaceUses: type mismatch");
    }

    std::size_t count = 0;
    for (auto bb : cfg.blocks) {
        for (auto inst : cfg.nodes.at(bb).instructions) {
            const auto before = count;
            for (auto value : GetAllOperands(inst)) {
                auto it = replacements.find(value);
                if (it != replacements.end() && it->second != value)
                    ++count;
            }
            if (count != before)
                RemapOperands(cfg, *inst, replacements);
        }
    }
    return count;
}

std::size_t ReplaceAllUsesWith(ControlFlowGraph& cfg, Value old_value, Value new_value) {
    return ReplaceUses(cfg, {{old_value, new_value}});
}

bool EraseInstructions(ControlFlowGraph& cfg, const std::unordered_set<Value>& instructions) {
    if (instructions.empty())
        return false;
    std::size_t found = 0;
    for (auto bb : cfg.blocks) {
        for (auto inst : cfg.nodes.at(bb).instructions) {
            if (instructions.count(inst)) {
                if (!CanErase(inst))
                    return false;
                ++found;
                continue;
            }
            for (auto operand : GetAllOperands(inst))
                if (instructions.count(operand))
                    return false;
        }
    }
    if (found != instructions.size())
        return false;

    for (auto bb : cfg.blocks) {
        auto& insts = cfg.nodes.at(bb).instructions;
        auto remove = [&](Value inst) { return instructions.count(inst); };
        insts.erase(std::remove_if(insts.begin(), insts.end(), remove), insts.end());
    }
    return true;
}

bool EraseInstruction(ControlFlowGraph& cfg, Value inst) {
    return EraseInstructions(cfg, {inst});
}

} // namespace analysis
