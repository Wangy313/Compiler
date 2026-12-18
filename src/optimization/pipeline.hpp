#pragma once

#include "analysis/cfg.hpp"
#include "backend/assembly.hpp"
#include "pass_manager.hpp"

namespace optimization {

// 每次编译构建一次，所有函数共用同一组开关和 Pass 顺序。
enum class BackendPath { Legacy, NativeSSA };

class Pipeline {
public:
    explicit Pipeline(bool perf);

    // 独立实验回调占用同一个末尾变换位置，不能再执行生产 SSA 阶段。
    BackendPath RunIR(analysis::ControlFlowGraph& cfg, bool external_transform = false) const;
    void RunRiscv(riscv_backend::Assembly& code) const;
    bool ReduceDivRem() const { return reduce_divrem_; }
    bool OptimizeInstructionSelection() const { return optimize_isel_; }

private:
    PassManager<analysis::ControlFlowGraph> ir_;
    PassManager<analysis::ControlFlowGraph> transforms_;
    PassManager<riscv_backend::Assembly> riscv_;
    std::ostream* log_;
    const char* mem2reg_skip_ = nullptr;
    bool native_requested_;
    bool optimize_isel_;
    bool reduce_divrem_;
};

} // namespace optimization
