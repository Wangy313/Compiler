#include "riscv.hpp"
#include "assembly.hpp"
#include "analysis/cfg.hpp"
#include "analysis/verify.hpp"
#include "analysis/live_interval.hpp"
#include "analysis/liveness.hpp"
#include "koopa.h"
#include "linear_scan.hpp"
#include "ssa_codegen.hpp"
#include "optimization/lower_block_args.hpp"
#include <limits>
#include <optional>
#include "optimization/pipeline.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <ostream>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace riscv_backend {

// %0 %1 %2 nullptr
static constexpr std::array<const char*, 4> CACHE_REGS = {"t3", "t4", "t5", "t6"}; // 内存池

struct Context {
    explicit Context(bool perf) : pipeline(perf), enable_reg_cache(perf) {}

    optimization::Pipeline pipeline;
    IRTransform transform;
    Assembly code;
    std::optional<SSAInputMode> ssa_input;
    const NativeSSA* native = nullptr;
    std::size_t label_id = 0, trace_id = 0;
    StackSlots stack_slots; // Koopa IR 节点 -> 栈空间偏移量
    int32_t stack_size = 0;                                     // 实际需要的栈空间大小
    int32_t frame_size = 0;                                     // 对齐后的栈帧大小
    std::string func_name;                                      // 当前函数名称
    int32_t ra_offset = 0;                              // ra 在当前栈帧中的保存位置
    int32_t outgoing_size = 0;                          // 出站参数区大小
    bool enable_reg_cache = false;                      // 是否开启寄存器缓存
    std::array<koopa_raw_value_t, 4> reg_cache{};       // 寄存器与 IR Value 的映射
    size_t next_victim = 0;                             // 循环替换的位置
    const analysis::LivenessResult* liveness = nullptr; // 当前函数的活跃变量分析结果
    const analysis::ValueSet* live_after = nullptr; // 当前 IR 指令执行后的活跃变量集合
    const LinearScanResult* lsra = nullptr;         // 当前函数的全局寄存器分配结果
    // callee-saved 寄存器在栈帧中的保存位置
    std::unordered_map<std::string, int32_t> saved_reg_slots;
    bool save_ra = true;
};

inline void Visit(const koopa_raw_program_t& program, Context& ctx);
inline void Visit(const koopa_raw_function_t& func, Context& ctx);
inline void Visit(const koopa_raw_basic_block_t& bb, const analysis::BasicBlockInfo& block,
                  Context& ctx);
inline void Visit(const koopa_raw_value_t& value, Context& ctx);
inline void Visit(const koopa_raw_return_t& ret, Context& ctx);
inline void Visit(const koopa_raw_binary_t& binary, koopa_raw_value_t result, Context& ctx);
inline void Visit(const koopa_raw_load_t& load, koopa_raw_value_t result, Context& ctx);
inline void Visit(const koopa_raw_store_t& store, Context& ctx);
inline void Visit(const koopa_raw_branch_t& branch, Context& ctx);
inline void Visit(const koopa_raw_jump_t& jump, Context& ctx);
inline void Visit(const koopa_raw_call_t& call, koopa_raw_value_t result, Context& ctx);
inline void Visit(const koopa_raw_get_elem_ptr_t& gep, koopa_raw_value_t result, Context& ctx);
inline void Visit(const koopa_raw_get_ptr_t& getptr, koopa_raw_value_t result, Context& ctx);

// 计算 Koopa 类型所占的字节数
inline int32_t GetTypeSize(koopa_raw_type_t type) {
    switch (type->tag) {
    case KOOPA_RTT_INT32:
        return 4;
    case KOOPA_RTT_POINTER:
        return 4;
    case KOOPA_RTT_ARRAY: {
        auto size = GetTypeSize(type->data.array.base);
        if (size <= 0 || type->data.array.len > static_cast<size_t>(INT32_MAX / size))
            throw std::overflow_error("array too large for RV32");
        return static_cast<int32_t>(type->data.array.len * size);
    }
    case KOOPA_RTT_UNIT:
        return 0;
    default:
        throw std::runtime_error("Unsupported type size");
    }
}

// 清空寄存器映射
inline void ClearRegCache(Context& ctx) {
    ctx.reg_cache.fill(nullptr);
    ctx.next_victim = 0;
}

// 判断 Value 是否已经分配到物理寄存器
inline bool HasRegisterLocation(koopa_raw_value_t value, const Context& ctx) {
    if (ctx.lsra == nullptr) {
        return false;
    }
    auto it = ctx.lsra->locations.find(value);
    if (it == ctx.lsra->locations.end()) {
        return false;
    }
    return !it->second.IsSpilled();
}

// 获取 LSRA 分配的物理寄存器
inline std::string GetAllocatedReg(koopa_raw_value_t value, const Context& ctx) {
    if (!HasRegisterLocation(value, ctx)) {
        return "";
    }
    const auto& loc = ctx.lsra->locations.at(value);
    return ctx.lsra->registers.at(loc.reg);
}

// 计算栈空间
inline void AllocateStackSlots(const analysis::ControlFlowGraph& cfg, Context& ctx) {
    ctx.stack_slots.clear();
    ctx.saved_reg_slots.clear();
    ctx.stack_size = 0;
    ctx.outgoing_size = 0;

    bool has_call = false; // 有没有函数调用

    size_t max_outgoing_args = 0;
    ClearRegCache(ctx);
    for (auto bb : cfg.blocks) {
        for (auto inst : cfg.nodes.at(bb).instructions) {
            if (inst->kind.tag == KOOPA_RVT_CALL) {
                has_call = true;
                size_t arg_count = inst->kind.data.call.args.len;
                // 前 8 个参数使用 a0-a7
                // 超过 8 个的参数使用栈空间
                if (arg_count > 8) {
                    size_t stack_args = arg_count - 8;
                    if (stack_args > max_outgoing_args) {
                        max_outgoing_args = stack_args;
                    }
                }
            }
        }
    }
    // 计算出站参数区大小
    if (max_outgoing_args > (INT32_MAX - 15) / 4)
        throw std::overflow_error("outgoing arguments too large");
    ctx.outgoing_size = static_cast<int32_t>(max_outgoing_args * 4);
    // 普通栈槽从出站参数区之后开始分配
    ctx.stack_size = ctx.outgoing_size;
    auto reserve = [&](int32_t size) {
        if (size <= 0 || size > INT32_MAX - 15 - ctx.stack_size)
            throw std::overflow_error("stack frame too large for RV32");
        auto offset = ctx.stack_size;
        ctx.stack_size += size;
        return offset;
    };
    auto spill = [&](koopa_raw_value_t value) {
        if (!HasRegisterLocation(value, ctx))
            ctx.stack_slots.emplace(value, reserve(4));
    };
    for (auto param : cfg.params)
        spill(param);
    for (auto bb : cfg.blocks) {
        for (auto param : analysis::GetBlockParams(cfg, bb))
            spill(param);
        for (auto inst : cfg.nodes.at(bb).instructions) {
            if (inst->kind.tag == KOOPA_RVT_ALLOC)
                ctx.stack_slots.emplace(inst, reserve(GetTypeSize(inst->ty->data.pointer.base)));
            else if (inst->ty->tag != KOOPA_RTT_UNIT)
                spill(inst);
        }
    }

    // 叶子函数优化
    bool enable_leaf_opt = ctx.lsra != nullptr && std::getenv("SYSY_USE_MIXED_LSRA") != nullptr;
    // 非叶子函数需要保存 ra
    ctx.save_ra = !enable_leaf_opt || has_call;
    ctx.ra_offset = -1;
    if (ctx.save_ra) {
        ctx.ra_offset = reserve(4);
    }

    if (ctx.lsra != nullptr) {
        for (const auto& reg : ctx.lsra->used_regs) {
            // 仅保存 Callee-saved 寄存器
            if (reg[0] != 's') {
                continue;
            }
            ctx.saved_reg_slots[reg] = reserve(4);
        }
    }

    // 保持 16 字节栈帧对齐
    ctx.frame_size = (ctx.stack_size + 15) / 16 * 16;

    // 栈帧调试
    if (std::getenv("SYSY_DUMP_STACK") != nullptr) {
        std::cerr << "Function: " << cfg.function->name << "\n"
                  << "  Stack slots: " << ctx.stack_slots.size() << "\n"
                  << "  Stack size: " << ctx.stack_size << " bytes\n"
                  << "  Frame size: " << ctx.frame_size << " bytes\n"
                  << "  Outgoing size: " << ctx.outgoing_size << " bytes\n"
                  << "  Saved registers: " << ctx.saved_reg_slots.size() << "\n";
        std::cerr << "  Save ra: " << (ctx.save_ra ? "yes" : "no") << "\n";
    }
}

// 栈偏移和算术立即数都使用 12 位有符号数。
inline bool FitsImm12(int64_t value) {
    return value >= -2048 && value <= 2047;
}

// 修改栈指针
inline void AdjustSp(int32_t delta, Context& ctx) {
    if (delta == 0) {
        return;
    }
    if (FitsImm12(delta)) {
        ctx.code.emplace_back(Op::Addi, "sp", "sp", delta);
    } else {
        ctx.code.emplace_back(Op::Li, "t2", delta);
        ctx.code.emplace_back(Op::Add, "sp", "sp", "t2");
    }
}

// 从栈读取数据
inline void LoadStack(int32_t offset, const std::string& dest, Context& ctx) {
    EmitStackLoad(offset, dest, ctx.code);
}

// 向栈写入数据
inline void StoreStack(int32_t offset, const std::string& src, Context& ctx) {
    EmitStackStore(offset, src, ctx.code);
}

// 查找寄存器
inline int FindCachedReg(koopa_raw_value_t value, const Context& ctx) {
    for (size_t i = 0; i < ctx.reg_cache.size(); i++) {
        if (ctx.reg_cache[i] == value) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// 将寄存器缓存全部写回内存
inline void SpillCachedReg(size_t index, Context& ctx) {
    auto value = ctx.reg_cache[index];
    // 当前寄存器为空
    if (value == nullptr) {
        return;
    }
    // 找到变量对应的栈槽
    int32_t offset = ctx.stack_slots.at(value);
    // 将寄存器中的数据写回栈槽
    StoreStack(offset, CACHE_REGS[index], ctx);
    // 释放寄存器
    ctx.reg_cache[index] = nullptr;
}

// 释放已经失活的寄存器，无须写回栈帧
inline void ReleaseDeadRegisters(Context& ctx) {
    if (ctx.lsra != nullptr) {
        return;
    }
    if (!ctx.enable_reg_cache || ctx.live_after == nullptr) {
        return;
    }
    for (size_t i = 0; i < ctx.reg_cache.size(); ++i) {
        auto value = ctx.reg_cache[i];
        if (value == nullptr) {
            continue;
        }
        if (ctx.live_after->find(value) == ctx.live_after->end()) {
            // 直接释放，不执行 Spill
            ctx.reg_cache[i] = nullptr;
        }
    }
}

// 将寄存器缓存全部写回内存
inline void FlushRegCache(Context& ctx) {
    if (ctx.lsra != nullptr) { // LSRA 不使用局部寄存器缓存
        return;
    }
    ReleaseDeadRegisters(ctx);                          // 先释放不再活跃的值
    for (size_t i = 0; i < ctx.reg_cache.size(); i++) { // 只写回剩余的活跃值
        SpillCachedReg(i, ctx);
    }
    ClearRegCache(ctx);
}

// 分配寄存器 （循环替换算法）
inline int AllocateReg(Context& ctx) {
    for (size_t i = 0; i < ctx.reg_cache.size(); i++) { // 优先分配空闲寄存器
        if (ctx.reg_cache[i] == nullptr) {
            return static_cast<int>(i);
        }
    }
    size_t victim = ctx.next_victim; // 走到这里的话，所有寄存器都已占用
    ctx.next_victim = (ctx.next_victim + 1) % ctx.reg_cache.size(); // 更新下一次替换的位置
    SpillCachedReg(victim, ctx);                                    // 写回旧变量
    return static_cast<int>(victim);                                // 返回腾出的寄存器
}

// 结果保存
inline void SaveResult(koopa_raw_value_t result, const std::string& src, Context& ctx) {
    // V3：使用 Linear Scan 分配结果
    if (ctx.lsra != nullptr) {
        const auto& loc = ctx.lsra->locations.at(result);
        if (loc.IsSpilled()) {
            // LSRA 将该 Value 分配到栈上
            int32_t offset = ctx.stack_slots.at(result);
            StoreStack(offset, src, ctx);
        } else {
            // LSRA 将该 Value 分配到物理寄存器
            const auto& dest = ctx.lsra->registers.at(loc.reg);
            if (dest != src) {
                ctx.code.emplace_back(Op::Mv, dest, src);
            }
        }
        return;
    }
    // 未开启寄存器缓存，使用原有策略
    if (!ctx.enable_reg_cache) {
        StoreStack(ctx.stack_slots.at(result), src, ctx);
        return;
    }
    // 当前指令的操作数已经使用完毕
    ReleaseDeadRegisters(ctx);
    // 如果计算结果后续不会使用，无须为其分配缓存寄存器
    if (ctx.live_after != nullptr && ctx.live_after->find(result) == ctx.live_after->end()) {
        return;
    }
    // 分配寄存器
    int index = AllocateReg(ctx);
    std::string dest = CACHE_REGS[index];
    // 将结果移动到缓存寄存器
    if (dest != src) {
        ctx.code.emplace_back(Op::Mv, dest, src);
    }
    // 建立映射关系
    ctx.reg_cache[index] = result;
}

// 加载数据指令
inline void LoadValue(koopa_raw_value_t value, const std::string& dest, Context& ctx) {
    assert(value != nullptr);
    // 整数常量
    if (value->kind.tag == KOOPA_RVT_INTEGER) {
        int32_t number = value->kind.data.integer.value;
        ctx.code.emplace_back(Op::Li, dest, number);
        return;
    }
    // 当前阶段不支持将 alloc 产生的指针作为普通整数操作数
    if (value->kind.tag == KOOPA_RVT_ALLOC) {
        throw std::runtime_error("Unsupported pointer operand");
    }
    // V3：根据 Linear Scan 结果读取 Value
    if (ctx.lsra != nullptr) {
        const auto& loc = ctx.lsra->locations.at(value);
        if (loc.IsSpilled()) {
            int32_t offset = ctx.stack_slots.at(value);
            LoadStack(offset, dest, ctx);
        } else {
            const auto& src = ctx.lsra->registers.at(loc.reg);
            if (src != dest) {
                ctx.code.emplace_back(Op::Mv, dest, src);
            }
        }
        return;
    }
    // 优先查询寄存器缓存
    if (ctx.enable_reg_cache) {
        int index = FindCachedReg(value, ctx);
        if (index != -1) {
            std::string src = CACHE_REGS[index];
            if (src != dest) {
                ctx.code.emplace_back(Op::Mv, dest, src);
            }
            return;
        }
    }
    // 从栈槽加载
    auto it = ctx.stack_slots.find(value);
    if (it == ctx.stack_slots.end()) {
        throw std::runtime_error("IR value has no assigned stack slot");
    }
    LoadStack(it->second, dest, ctx);
}

// 获取操作数所在寄存器
inline std::string GetOperandReg(koopa_raw_value_t value, const std::string& fallback,
                                 Context& ctx) {
    // 优先使用 LSRA 分配的寄存器
    std::string reg = GetAllocatedReg(value, ctx);
    if (!reg.empty()) {
        return reg;
    }
    // 常量或者栈上的 Value
    LoadValue(value, fallback, ctx);
    return fallback;
}

// 获取计算结果的目标寄存器
inline std::string GetResultReg(koopa_raw_value_t result, const std::string& fallback,
                                const Context& ctx) {
    std::string reg = GetAllocatedReg(result, ctx);
    if (!reg.empty()) {
        return reg;
    }
    return fallback;
}

// 获取全局变量名称
inline std::string GetGlobalName(koopa_raw_value_t value) {
    if (value == nullptr || value->name == nullptr || value->name[0] != '@') {
        throw std::runtime_error("Invalid global variable");
    }
    return std::string(value->name + 1);
}

// 获取指针所代表的实际内存地址
inline void LoadAddress(koopa_raw_value_t value, const std::string& dest, Context& ctx) {
    // 地址操作数必须是指针类型
    if (value->ty->tag != KOOPA_RTT_POINTER) {
        throw std::runtime_error("Expected pointer type");
    }
    switch (value->kind.tag) {
    case KOOPA_RVT_ALLOC: {
        // 局部对象：地址 = sp + offset
        int32_t offset = ctx.stack_slots.at(value);
        EmitLocalAddress(offset, dest, ctx.code);
        break;
    }
    case KOOPA_RVT_GLOBAL_ALLOC: {
        // 全局对象：通过符号名获取地址
        std::string name = GetGlobalName(value);
        ctx.code.emplace_back(Op::La, dest, name);
        break;
    }
    default: {
        LoadValue(value, dest, ctx);
        break;
    }
    }
}

inline std::string GetAddressReg(koopa_raw_value_t value, const std::string& fallback,
                                 Context& ctx) {
    // 优先使用已经分配好的物理寄存器
    std::string reg = GetAllocatedReg(value, ctx);
    if (!reg.empty()) {
        return reg;
    }
    // 否则通过原有逻辑获取地址
    LoadAddress(value, fallback, ctx);
    return fallback;
}

// 生成全局对象的初始化数据
inline void EmitGlobalInit(koopa_raw_value_t init, Context& ctx) {
    switch (init->kind.tag) {
    case KOOPA_RVT_INTEGER: // 单个整数
        ctx.code.emplace_back(Op::Word, init->kind.data.integer.value);
        break;
    case KOOPA_RVT_ZERO_INIT: // 按照对象的实际大小进行零初始化
        ctx.code.emplace_back(Op::Zero, GetTypeSize(init->ty));
        break;
    case KOOPA_RVT_AGGREGATE: { // 数组初始化列表
        const auto& elems = init->kind.data.aggregate.elems;
        for (size_t i = 0; i < elems.len; ++i) {
            auto elem = reinterpret_cast<koopa_raw_value_t>(elems.buffer[i]);
            EmitGlobalInit(elem, ctx); // 递归生成每个元素
        }
        break;
    }
    default:
        throw std::runtime_error("Unsupported global initializer");
    }
}

// 生成全局变量定义
inline void VisitGlobalAlloc(koopa_raw_value_t value, Context& ctx) {
    assert(value->kind.tag == KOOPA_RVT_GLOBAL_ALLOC);
    std::string name = GetGlobalName(value); // 获取全局符号名
    ctx.code.emplace_back(Op::Global, name);  // 生成全局标签和对齐信息
    ctx.code.emplace_back(Op::Align, 2);
    ctx.code.emplace_back(Op::Label, name);
    auto init = value->kind.data.global_alloc.init; // 获取初始化器
    EmitGlobalInit(init, ctx);                      // 递归生成初始化数据
}

// 函数调用指令
inline void Visit(const koopa_raw_call_t& call, koopa_raw_value_t result, Context& ctx) {
    // 获取被调用函数名称
    assert(call.callee != nullptr);
    assert(call.callee->name != nullptr);
    assert(call.callee->name[0] == '@');
    std::string func_name = call.callee->name + 1;
    // 遍历实参，准备参数
    for (size_t i = 0; i < call.args.len; i++) {
        auto arg = reinterpret_cast<koopa_raw_value_t>(call.args.buffer[i]);
        if (i < 8) { // 前 8 个参数通过 a0-a7 传递
            std::string reg = "a" + std::to_string(i);
            LoadValue(arg, reg, ctx);
        } else { // 第 9 个及之后的参数通过栈传递
            LoadValue(arg, "t0", ctx);
            int32_t offset = static_cast<int32_t>((i - 8) * 4);
            if (offset + 4 > ctx.outgoing_size) { // 检查出站参数区是否足够
                throw std::runtime_error("Outgoing argument area is too small");
            }
            StoreStack(offset, "t0", ctx);
        }
    }
    FlushRegCache(ctx);
    ctx.code.emplace_back(Op::Call, func_name);
    // 保存返回值
    if (result->ty->tag != KOOPA_RTT_UNIT) {
        SaveResult(result, "a0", ctx);
    }
}

/*
    koopa_raw_program_t
    .values	全局值列表，例如全局变量
    .funcs	函数列表
    整个文件
*/
inline void Visit(const koopa_raw_program_t& program, Context& ctx) {
    if (program.values.len > 0) {
        ctx.code.emplace_back(Op::Data);
        for (size_t i = 0; i < program.values.len; i++) {
            auto value = reinterpret_cast<koopa_raw_value_t>(program.values.buffer[i]);
            if (value->kind.tag != KOOPA_RVT_GLOBAL_ALLOC) {
                throw std::runtime_error("Unsupported global value");
            }
            VisitGlobalAlloc(value, ctx);
        }
    }
    ctx.code.emplace_back(Op::Text);
    for (size_t i = 0; i < program.funcs.len; ++i)
        Visit(reinterpret_cast<koopa_raw_function_t>(program.funcs.buffer[i]), ctx);
}

// 收集所有跨函数调用的活跃 Value
inline analysis::ValueSet CollectLiveAcrossCalls(const analysis::LivenessResult& liveness) {

    analysis::ValueSet live_across_calls;

    // 遍历所有指令及其 LiveAfter 集合
    for (const auto& entry : liveness.live_after) {

        auto inst = entry.first;
        const auto& live_after = entry.second;

        // 只处理 Call 指令
        if (inst->kind.tag != KOOPA_RVT_CALL) {
            continue;
        }
        // 收集函数调用结束后仍然活跃的 Value
        for (auto value : live_after) {
            // 排除 Call 自己定义的返回值
            if (value == inst) {
                continue;
            }
            live_across_calls.insert(value);
        }
    }

    return live_across_calls;
}

// 函数
inline void Visit(const koopa_raw_function_t& func, Context& ctx) {
    if (func->bbs.len == 0) {
        return;
    }

    // 调试代码
    bool dump_cfg = std::getenv("SYSY_DUMP_CFG") != nullptr;
    bool dump_liveness = std::getenv("SYSY_DUMP_LIVENESS") != nullptr;
    bool dump_intervals = std::getenv("SYSY_DUMP_INTERVALS") != nullptr;
    bool dump_lsra = std::getenv("SYSY_DUMP_LSRA") != nullptr;
    // 是否实际使用 LSRA 生成汇编
    bool use_lsra = ctx.enable_reg_cache && std::getenv("SYSY_USE_LSRA") != nullptr;

    // 保证分析结果在整个函数代码生成期间有效
    analysis::LivenessResult liveness;
    LinearScanResult allocation;

    ctx.liveness = nullptr;
    ctx.live_after = nullptr;
    ctx.lsra = nullptr;

    auto cfg = analysis::BuildCFG(func);
    std::optional<NativeSSA> native;
    bool direct;
    if (ctx.ssa_input) {
        direct = *ctx.ssa_input == SSAInputMode::Native;
        if (!direct)
            optimization::LowerBlockArguments(cfg);
    } else {
        direct = ctx.pipeline.RunIR(cfg, static_cast<bool>(ctx.transform)) ==
                 optimization::BackendPath::NativeSSA;
    }
    if (ctx.transform) {
        ctx.transform(cfg);
        analysis::VerifyLoweredCFG(cfg);
    }
    if (!direct)
        analysis::RequireNoBlockArguments(cfg);
    if (dump_cfg) {
        analysis::DumpCFG(cfg, std::cerr);
    }
    if (direct) {
        native.emplace(cfg, std::getenv("SYSY_USE_MIXED_LSRA") != nullptr);
        ctx.native = &*native;
        ctx.lsra = &native->Allocation();
    } else if (ctx.enable_reg_cache || dump_liveness || dump_intervals || dump_lsra) {
        liveness = analysis::AnalyzeLiveness(cfg);
        if (dump_liveness) {
            analysis::DumpLiveness(cfg, liveness, std::cerr);
        }
        if (dump_intervals || dump_lsra || use_lsra) {
            auto intervals = analysis::BuildLiveIntervals(cfg, liveness);
            if (dump_intervals) {
                analysis::DumpLiveIntervals(cfg, intervals, std::cerr);
            }
            if (dump_lsra || use_lsra) {
                auto live_across_calls = CollectLiveAcrossCalls(liveness);

                // 通过环境变量选择分配策略
                bool use_mixed_lsra = std::getenv("SYSY_USE_MIXED_LSRA") != nullptr;
                if (use_mixed_lsra) {
                    allocation = AllocateMixedLinearScan(intervals, live_across_calls);
                } else {
                    allocation = AllocateLinearScan(intervals);
                }
                if (dump_lsra) {
                    std::cerr << "[LSRA] Strategy: " << (use_mixed_lsra ? "Mixed" : "Original")
                              << "\n";
                }
                if (dump_lsra) {
                    DumpLinearScan(intervals, allocation, std::cerr);
                    std::cerr << "Live across calls:\n";
                    for (const auto& interval : intervals.intervals) {
                        if (live_across_calls.count(interval.value)) {
                            std::cerr << "  " << interval.name << " [" << interval.start << ", "
                                      << interval.end << "]\n";
                        }
                    }
                    std::cerr << "Total cross-call values: " << live_across_calls.size()
                              << "\n";
                }
            }
        }
    }
    if (!direct) {
        if (use_lsra)
            ctx.lsra = &allocation;
        else if (ctx.enable_reg_cache)
            ctx.liveness = &liveness;
    }

    AllocateStackSlots(cfg, ctx);
    if (native)
        native->Plan(cfg, ctx.stack_slots, ctx.label_id, ctx.trace_id);
    assert(func->name[0] == '@');
    std::string name = func->name + 1; // 生成函数标签
    ctx.func_name = name;              // 记录当前函数名称
    ctx.code.emplace_back(Op::Global, name);
    ctx.code.emplace_back(Op::Label, name);
    AdjustSp(-ctx.frame_size, ctx); // 分配栈帧
    if (ctx.save_ra) {              // 保存ra
        StoreStack(ctx.ra_offset, "ra", ctx);
    }
    // 保存当前函数使用的 Callee-saved 寄存器
    if (ctx.lsra != nullptr) {
        for (const auto& reg : ctx.lsra->used_regs) {
            if (reg[0] != 's') {
                continue;
            }
            int32_t offset = ctx.saved_reg_slots.at(reg);
            StoreStack(offset, reg, ctx);
        }
    }
    // 接收函数参数
    for (auto param : cfg.params) {
        // DCE 可能跳过未使用的形参，后续参数的传入位置保持不变。
        size_t i = param->kind.data.func_arg_ref.index;
        std::string src;
        if (i < 8) {
            src = "a" + std::to_string(i);
        } else {
            if (i - 8 > static_cast<size_t>((INT32_MAX - ctx.frame_size) / 4))
                throw std::overflow_error("incoming arguments too far from sp");
            int32_t src_offset = ctx.frame_size + static_cast<int32_t>((i - 8) * 4);
            LoadStack(src_offset, "t0", ctx);
            src = "t0";
        }
        if (ctx.lsra != nullptr) {
            // V3：根据 LSRA 结果保存
            SaveResult(param, src, ctx);
        } else {
            // Baseline / V2：保存到栈
            StoreStack(ctx.stack_slots.at(param), src, ctx);
        }
    }

    for (auto bb : cfg.blocks)
        Visit(bb, cfg.nodes.at(bb), ctx);

    ctx.live_after = nullptr;
    ctx.liveness = nullptr;
    ctx.lsra = nullptr;
    ctx.native = nullptr;
}

inline std::string BlockLabel(const Context& ctx, const std::string& name) {
    return ".L" + ctx.func_name + "_" + name;
}

// 基本块
inline void Visit(const koopa_raw_basic_block_t& bb, const analysis::BasicBlockInfo& block,
                  Context& ctx) {
    for (auto value : ctx.reg_cache) {
        assert(value == nullptr);
    }

    std::string name = bb->name + 1;
    ctx.code.emplace_back(Op::LocalLabel, ctx.native ? ctx.native->Label(bb) : BlockLabel(ctx, name));

    for (auto inst : block.instructions) {
        // 原生路径独立处理终结指令，旧路径的无参检查继续生效。
        if (ctx.native && inst->kind.tag == KOOPA_RVT_JUMP) {
            ctx.native->EmitJump({bb, inst, analysis::EdgeKind::Jump}, ctx.code);
            continue;
        }
        if (ctx.native && inst->kind.tag == KOOPA_RVT_BRANCH) {
            auto cond = GetOperandReg(inst->kind.data.branch.cond, "t0", ctx);
            ctx.native->EmitBranch({bb, inst, analysis::EdgeKind::True},
                                   {bb, inst, analysis::EdgeKind::False}, cond, ctx.code);
            continue;
        }
        // 获取当前指令的 LiveAfter
        ctx.live_after = ctx.liveness ? &ctx.liveness->live_after.at(inst) : nullptr;
        // 生成当前指令的汇编
        Visit(inst, ctx);
        // 当前指令执行结束后，释放失活值
        ReleaseDeadRegisters(ctx);
        ctx.live_after = nullptr;
    }
}

/*
    koopa_raw_type_t ty;          // 这个值的数据类型（比如 i32, 数组, 指针）
    const char *name;             // 值的名字（比如 "%0", "@x"），如果没名字就是 NULL
    koopa_raw_slice_t used_by;    // 谁使用了它（基本用不到）
    koopa_raw_value_kind_t kind;  // 包含它的具体种类和内容
    指令调度
*/
inline void Visit(const koopa_raw_value_t& value, Context& ctx) {
    const auto& kind = value->kind;
    switch (kind.tag) {
    case KOOPA_RVT_RETURN: // 返回指令
        Visit(kind.data.ret, ctx);
        break;
    case KOOPA_RVT_BINARY: // 二元运算指令
        Visit(kind.data.binary, value, ctx);
        break;
    case KOOPA_RVT_ALLOC: // 内存分配指令
        break;
    case KOOPA_RVT_LOAD: // 加载指令
        Visit(kind.data.load, value, ctx);
        break;
    case KOOPA_RVT_STORE: // 存储指令
        Visit(kind.data.store, ctx);
        break;
    case KOOPA_RVT_BRANCH: // 条件跳转指令
        Visit(kind.data.branch, ctx);
        break;
    case KOOPA_RVT_JUMP: // 无条件跳转指令
        Visit(kind.data.jump, ctx);
        break;
    case KOOPA_RVT_CALL: // 函数调用指令
        Visit(value->kind.data.call, value, ctx);
        break;
    case KOOPA_RVT_GET_ELEM_PTR: // 获取元素指针指令
        Visit(kind.data.get_elem_ptr, value, ctx);
        break;
    case KOOPA_RVT_GET_PTR: // 获取指针偏移指令
        Visit(kind.data.get_ptr, value, ctx);
        break;
    default:
        throw std::runtime_error("Unsupported IR instruction");
    }
}

// getelemptr：计算数组元素的地址
inline void Visit(const koopa_raw_get_elem_ptr_t& gep, koopa_raw_value_t result, Context& ctx) {
    auto src_type = gep.src->ty; // 获取源指针的类型
    if (src_type->tag != KOOPA_RTT_POINTER) {
        throw std::runtime_error("Invalid getelemptr pointer type");
    }

    auto array_type = src_type->data.pointer.base; // 获取指针指向的数组类型
    if (array_type->tag != KOOPA_RTT_ARRAY) {
        throw std::runtime_error("Invalid getelemptr array type");
    }

    auto elem_type = array_type->data.array.base; // 计算数组元素的大小
    int32_t elem_size = GetTypeSize(elem_type);

    std::string base = GetAddressReg(gep.src, "t0", ctx);    // 获取数组基地址
    std::string index = GetOperandReg(gep.index, "t1", ctx); // 获取数组索引
    std::string dest = GetResultReg(result, "t0", ctx);      // 获取目标寄存器

    ctx.code.emplace_back(Op::Li, "t2", elem_size); // 计算元素偏移
    ctx.code.emplace_back(Op::Mul, "t1", index, "t2");

    // 计算最终地址
    ctx.code.emplace_back(Op::Add, dest, base, "t1");

    SaveResult(result, dest, ctx);
}

// getptr：计算指针偏移后的地址
inline void Visit(const koopa_raw_get_ptr_t& getptr, koopa_raw_value_t result, Context& ctx) {
    auto src_type = getptr.src->ty; // 检查源类型是否为指针
    if (src_type->tag != KOOPA_RTT_POINTER) {
        throw std::runtime_error("Invalid getptr source type");
    }

    auto base_type = src_type->data.pointer.base; // 获取指针指向的类型
    int32_t elem_size = GetTypeSize(base_type);   // 计算指针偏移的步长

    std::string base = GetAddressReg(getptr.src, "t0", ctx); // 获取基地址寄存器

    std::string index = GetOperandReg(getptr.index, "t1", ctx); // 获取索引寄存器

    std::string dest = GetResultReg(result, "t0", ctx); // 获取结果寄存器

    // 计算偏移量
    ctx.code.emplace_back(Op::Li, "t2", elem_size);
    ctx.code.emplace_back(Op::Mul, "t1", index, "t2");

    // 计算最终地址
    ctx.code.emplace_back(Op::Add, dest, base, "t1");

    SaveResult(result, dest, ctx);
}

// 加载指令
inline void Visit(const koopa_raw_load_t& load, koopa_raw_value_t result, Context& ctx) {
    std::string dest = GetResultReg(result, "t0", ctx);
    if (ctx.pipeline.OptimizeInstructionSelection() && load.src->kind.tag == KOOPA_RVT_ALLOC) {
        LoadStack(ctx.stack_slots.at(load.src), dest, ctx);
    } else {
        LoadAddress(load.src, "t1", ctx);
        ctx.code.emplace_back(Op::Lw, dest, "t1", 0);
    }
    SaveResult(result, dest, ctx);
}

// 写入内存指令
inline void Visit(const koopa_raw_store_t& store, Context& ctx) {
    std::string src = GetOperandReg(store.value, "t0", ctx);
    if (ctx.pipeline.OptimizeInstructionSelection() && store.dest->kind.tag == KOOPA_RVT_ALLOC) {
        StoreStack(ctx.stack_slots.at(store.dest), src, ctx);
    } else {
        LoadAddress(store.dest, "t1", ctx);
        ctx.code.emplace_back(Op::Sw, src, "t1", 0);
    }
}

// 条件跳转指令
inline void Visit(const koopa_raw_branch_t& branch, Context& ctx) {
    assert(branch.true_args.len == 0);
    assert(branch.false_args.len == 0);
    // 直接获取条件值所在的寄存器
    std::string cond = GetOperandReg(branch.cond, "t0", ctx);
    FlushRegCache(ctx);
    std::string true_name = branch.true_bb->name + 1;
    std::string false_name = branch.false_bb->name + 1;
    // 直接使用实际条件寄存器
    ctx.code.emplace_back(Op::Bnez, cond, BlockLabel(ctx, true_name));
    ctx.code.emplace_back(Op::J, BlockLabel(ctx, false_name));
}

// 无条件跳转指令
inline void Visit(const koopa_raw_jump_t& jump, Context& ctx) {
    assert(jump.args.len == 0);
    FlushRegCache(ctx);
    std::string name = jump.target->name + 1;
    ctx.code.emplace_back(Op::J, BlockLabel(ctx, name));
}

// 有符号常量除法和取模。除数为零时沿用原始 div/rem。
// t1 和 t2 是后端保留的临时寄存器，直到最后一步都保留原被除数，允许 dest 与 src 相同。
inline bool TryReduceDivRem(const koopa_raw_binary_t& binary, koopa_raw_value_t result,
                            Context& ctx) {
    if ((binary.op != KOOPA_RBO_DIV && binary.op != KOOPA_RBO_MOD) ||
        binary.rhs->kind.tag != KOOPA_RVT_INTEGER)
        return false;
    const int64_t divisor = binary.rhs->kind.data.integer.value;
    const uint32_t magnitude = static_cast<uint32_t>(divisor < 0 ? -divisor : divisor);
    if (!magnitude)
        return false;
    const bool mod = binary.op == KOOPA_RBO_MOD;
    if (magnitude == 1 && mod) {
        SaveResult(result, "zero", ctx);
        return true;
    }
    auto src = GetOperandReg(binary.lhs, "a0", ctx);
    auto dest = GetResultReg(result, "t0", ctx);
    if (magnitude == 1) {
        if (divisor < 0)
            ctx.code.emplace_back(Op::Sub, dest, "zero", src);
        SaveResult(result, divisor < 0 ? dest : src, ctx);
        return true;
    }
    const bool powerOfTwo = (magnitude & (magnitude - 1)) == 0;
    const int shift = 31 - __builtin_clz(magnitude);
    const std::string quotient = mod ? "t1" : dest;
    if (powerOfTwo) {
        // 负数先加 2^k-1，再算术右移，实现向零截断。
        ctx.code.emplace_back(Op::Srai, "t1", src, 31);
        ctx.code.emplace_back(Op::Srli, "t1", "t1", 32 - shift);
        ctx.code.emplace_back(Op::Add, "t1", src, "t1");
        ctx.code.emplace_back(Op::Srai, quotient, "t1", shift);
    } else {
        // d = |除数|，k = floor(log2 d)。向上取整的倒数 M = ceil(2^(32+k)/d)
        // 使 i32 商的误差严格小于 1/d。M 的最高位为 1，mulh 按有符号解释
        // M-2^32，故高半积需补回 x。最后对负数加 1，修正向下取整。
        const int64_t scale = int64_t{1} << (32 + shift);
        const int64_t reciprocal = (scale + magnitude - 1) / magnitude;
        const auto multiplier = static_cast<int32_t>(reciprocal - (int64_t{1} << 32));
        ctx.code.emplace_back(Op::Li, "t2", multiplier);
        ctx.code.emplace_back(Op::Mulh, "t1", src, "t2");
        ctx.code.emplace_back(Op::Add, "t1", "t1", src);
        ctx.code.emplace_back(Op::Srai, "t1", "t1", shift);
        ctx.code.emplace_back(Op::Srli, "t2", src, 31);
        ctx.code.emplace_back(Op::Add, quotient, "t1", "t2");
    }
    if (mod) {
        // x % d = x - trunc(x / |d|) * |d|，余数符号与 x 一致。
        if (powerOfTwo) {
            ctx.code.emplace_back(Op::Slli, "t1", "t1", shift);
        } else {
            ctx.code.emplace_back(Op::Li, "t2", static_cast<int32_t>(magnitude));
            ctx.code.emplace_back(Op::Mul, "t1", "t1", "t2");
        }
        ctx.code.emplace_back(Op::Sub, dest, src, "t1");
    } else if (divisor < 0) {
        ctx.code.emplace_back(Op::Sub, dest, "zero", dest);
    }
    SaveResult(result, dest, ctx);
    return true;
}

// 在加载操作数之前尝试化简。返回 false 时尚未输出指令，沿用双寄存器路径。
inline bool TryEmitImmediate(const koopa_raw_binary_t& binary, koopa_raw_value_t result,
                             Context& ctx) {
    auto op = binary.op;
    auto value = binary.lhs;
    auto constant = binary.rhs;
    if (constant->kind.tag != KOOPA_RVT_INTEGER) {
        if (value->kind.tag != KOOPA_RVT_INTEGER)
            return false;
        // 常量在左侧时，只交换满足交换律的运算。
        if (op != KOOPA_RBO_ADD && op != KOOPA_RBO_MUL && op != KOOPA_RBO_EQ &&
            op != KOOPA_RBO_NOT_EQ && op != KOOPA_RBO_AND && op != KOOPA_RBO_OR)
            return false;
        value = binary.rhs;
        constant = binary.lhs;
    }

    // 用 64 位计算减法的相反数，避免 -INT32_MIN 溢出。
    int64_t imm = constant->kind.data.integer.value;
    if (((op == KOOPA_RBO_ADD || op == KOOPA_RBO_SUB) && imm == 0) ||
        ((op == KOOPA_RBO_MUL || op == KOOPA_RBO_DIV) && imm == 1)) {
        SaveResult(result, GetOperandReg(value, "a0", ctx), ctx);
        return true;
    }
    if ((op == KOOPA_RBO_MUL && imm == 0) || (op == KOOPA_RBO_MOD && imm == 1)) {
        SaveResult(result, "zero", ctx);
        return true;
    }

    Op instr;
    switch (op) {
    case KOOPA_RBO_SUB:
        imm = -imm;
        [[fallthrough]];
    case KOOPA_RBO_ADD:
        instr = Op::Addi;
        break;
    case KOOPA_RBO_MUL:
        // 仅对正的 2 的幂做强度削弱，移位量为 log2(imm)。
        if (imm <= 0 || (imm & (imm - 1)) != 0)
            return false;
        imm = __builtin_ctz(static_cast<unsigned>(imm));
        instr = Op::Slli;
        break;
    case KOOPA_RBO_LT:
    case KOOPA_RBO_GE:
        instr = Op::Slti;
        break;
    case KOOPA_RBO_EQ:
    case KOOPA_RBO_NOT_EQ:
        instr = Op::Xori;
        break;
    case KOOPA_RBO_AND:
        instr = Op::Andi;
        break;
    case KOOPA_RBO_OR:
        instr = Op::Ori;
        break;
    default:
        return false;
    }
    if (!FitsImm12(imm))
        return false;

    std::string src = GetOperandReg(value, "a0", ctx);
    std::string dest = GetResultReg(result, "t0", ctx);
    // 与零比较时可直接使用 seqz/snez，省去异或。
    bool compare_zero = (op == KOOPA_RBO_EQ || op == KOOPA_RBO_NOT_EQ) && imm == 0;
    if (!compare_zero) {
        ctx.code.emplace_back(instr, dest, src, static_cast<int32_t>(imm));
        src = dest;
    }
    if (op == KOOPA_RBO_EQ || op == KOOPA_RBO_GE)
        ctx.code.emplace_back(Op::Seqz, dest, src);
    else if (op == KOOPA_RBO_NOT_EQ)
        ctx.code.emplace_back(Op::Snez, dest, src);
    SaveResult(result, dest, ctx);
    return true;
}

// 二元表达式
inline void Visit(const koopa_raw_binary_t& binary, koopa_raw_value_t result, Context& ctx) {
    if (ctx.pipeline.ReduceDivRem() && TryReduceDivRem(binary, result, ctx))
        return;
    if (ctx.pipeline.OptimizeInstructionSelection() && TryEmitImmediate(binary, result, ctx))
        return;

    // 获取实际操作数寄存器
    std::string lhs = GetOperandReg(binary.lhs, "a0", ctx);

    std::string rhs = GetOperandReg(binary.rhs, "a1", ctx);

    // 获取实际结果寄存器
    std::string dest = GetResultReg(result, "t0", ctx);

    switch (binary.op) {

    case KOOPA_RBO_ADD:
        ctx.code.emplace_back(Op::Add, dest, lhs, rhs);
        break;

    case KOOPA_RBO_SUB:
        ctx.code.emplace_back(Op::Sub, dest, lhs, rhs);
        break;

    case KOOPA_RBO_MUL:
        ctx.code.emplace_back(Op::Mul, dest, lhs, rhs);
        break;

    case KOOPA_RBO_DIV:
        ctx.code.emplace_back(Op::Div, dest, lhs, rhs);
        break;

    case KOOPA_RBO_MOD:
        ctx.code.emplace_back(Op::Rem, dest, lhs, rhs);
        break;

    case KOOPA_RBO_LT:
        ctx.code.emplace_back(Op::Slt, dest, lhs, rhs);
        break;

    case KOOPA_RBO_GT:
        ctx.code.emplace_back(Op::Slt, dest, rhs, lhs);
        break;

    case KOOPA_RBO_LE:
        ctx.code.emplace_back(Op::Slt, dest, rhs, lhs);
        ctx.code.emplace_back(Op::Seqz, dest, dest);
        break;

    case KOOPA_RBO_GE:
        ctx.code.emplace_back(Op::Slt, dest, lhs, rhs);
        ctx.code.emplace_back(Op::Seqz, dest, dest);
        break;

    case KOOPA_RBO_EQ:
        ctx.code.emplace_back(Op::Xor, dest, lhs, rhs);
        ctx.code.emplace_back(Op::Seqz, dest, dest);
        break;

    case KOOPA_RBO_NOT_EQ:
        ctx.code.emplace_back(Op::Xor, dest, lhs, rhs);
        ctx.code.emplace_back(Op::Snez, dest, dest);
        break;

    case KOOPA_RBO_AND:
        ctx.code.emplace_back(Op::And, dest, lhs, rhs);
        break;

    case KOOPA_RBO_OR:
        ctx.code.emplace_back(Op::Or, dest, lhs, rhs);
        break;

    default:
        throw std::runtime_error("Unsupported binary operator");
    }

    SaveResult(result, dest, ctx);
}

// 返回语句指令
inline void Visit(const koopa_raw_return_t& ret, Context& ctx) {
    if (ret.value != nullptr) { // 如果有返回值，将返回值放入 a0
        LoadValue(ret.value, "a0", ctx);
    }
    // 函数即将结束，无须写回 SSA 临时结果
    ClearRegCache(ctx);
    // 恢复 Callee-saved 寄存器
    if (ctx.lsra != nullptr) {
        for (const auto& reg : ctx.lsra->used_regs) {
            if (reg[0] != 's') {
                continue;
            }
            int32_t offset = ctx.saved_reg_slots.at(reg);
            LoadStack(offset, reg, ctx);
        }
    }
    // 仅恢复之前保存过的 ra
    if (ctx.save_ra) {
        LoadStack(ctx.ra_offset, "ra", ctx);
    }
    // 恢复栈指针
    AdjustSp(ctx.frame_size, ctx);
    ctx.code.emplace_back(Op::Ret);
}

static void Generate(const std::string& ir, std::ostream& out, Context& ctx);

// 后端入口
void GenerateRiscv(const std::string& ir, std::ostream& out, bool perf) {
    GenerateRiscvWithTransform(ir, out, perf, {});
}

void GenerateRiscvWithTransform(const std::string& ir, std::ostream& out, bool perf,
                                const IRTransform& transform) {
    Context ctx(perf);
    ctx.transform = transform;
    Generate(ir, out, ctx);
}

void GenerateRiscvFromSSA(const std::string& ir, std::ostream& out, SSAInputMode mode) {
    Context ctx(true);
    ctx.ssa_input = mode;
    Generate(ir, out, ctx);
}

static void Generate(const std::string& ir, std::ostream& out, Context& ctx) {
    koopa_program_t program;
    auto ret = koopa_parse_from_string(ir.c_str(), &program); // 解析IR
    if (ret != KOOPA_EC_SUCCESS) {
        throw std::runtime_error("Invalid Koopa IR");
    }
    // program 是解析结果的句柄；builder 用它构造可以逐字段访问的 raw program。
    auto builder = koopa_new_raw_program_builder();
    auto raw = koopa_build_raw_program(builder, program);
    // raw 已由 builder 管理，原来的 program 可以释放；builder 必须活到 Visit 结束。
    koopa_delete_program(program);
    try {
        Visit(raw, ctx);
    } catch (...) {
        koopa_delete_raw_program_builder(builder);
        throw;
    }
    koopa_delete_raw_program_builder(builder);

    ctx.pipeline.RunRiscv(ctx.code);
    if (ctx.trace_id)
        DumpFinalCopies(ctx.code, ctx.trace_id, std::cerr);
    WriteAssembly(ctx.code, out);
}

} // namespace riscv_backend
