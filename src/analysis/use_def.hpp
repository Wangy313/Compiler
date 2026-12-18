#pragma once

#include "cfg.hpp"
#include <unordered_set>

namespace analysis {

struct Use {
    koopa_raw_basic_block_t block;
    koopa_raw_value_t user;
    UseKind kind;
    std::size_t index;
};

// 仅对应构建时的 CFG 快照。操作数、定义或控制流改变后必须重建。
class UseDefInfo {
public:
    const std::vector<Use>& GetUses(koopa_raw_value_t value) const;
    std::vector<koopa_raw_value_t> GetUsers(koopa_raw_value_t value) const;
    bool HasUses(koopa_raw_value_t value) const { return !GetUses(value).empty(); }
    std::size_t GetUseCount(koopa_raw_value_t value) const { return GetUses(value).size(); }

private:
    std::unordered_map<koopa_raw_value_t, std::vector<Use>> uses_;
    friend UseDefInfo BuildUseDef(const ControlFlowGraph& cfg);
};

UseDefInfo BuildUseDef(const ControlFlowGraph& cfg);

// 同时替换。每个位置只查一次表，A→B、B→C 不会将 A 变成 C，允许交换。
// 返回改变的位置数。只做结构性改写，不证明语义等价和支配关系，不删除定义。
std::size_t ReplaceUses(ControlFlowGraph& cfg, const ValueMap& replacements);
std::size_t ReplaceAllUsesWith(ControlFlowGraph& cfg, koopa_raw_value_t old_value,
                               koopa_raw_value_t new_value);

// 仅删除无外部用户且无副作用的普通指令。拒绝时返回 false，整批保持原状。
bool EraseInstructions(ControlFlowGraph& cfg,
                       const std::unordered_set<koopa_raw_value_t>& instructions);
bool EraseInstruction(ControlFlowGraph& cfg, koopa_raw_value_t inst);

} // namespace analysis
