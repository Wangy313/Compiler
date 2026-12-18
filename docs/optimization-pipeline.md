# 优化顺序与开关

[Pipeline](../src/optimization/pipeline.cpp) 接收函数 CFG 或 Assembly。[PassManager](../src/optimization/pass_manager.hpp) 以 Pass 的修改标志决定是否继续，指令数相同也可能发生变换。旧 Pass 入口要求块参数已经消解。

| 顺序 | 实现及输出 | 条件与例子 |
|---|---|---|
| 1 | constant_propagation.cpp · PropagateConstants | 传播已知标量，折叠常量运算 |
| 2 | simplify_cfg.cpp · SimplifyCFG | 已知条件改跳转，清理不可达块和可合并的块 |
| 3 | dce.cpp · EliminateDeadCode | 从必要操作反向保留依赖，清理未使用局部计算，保守保留调用 |
| 4 | inline.cpp · InlineSmallFunctions | 单块纯整数叶函数，CanInline 限制最多 32 条指令 |
| 5 | loops.cpp · UnrollSmallLoops | 识别简单计数循环，TripCount 尝试证明至多 8 次 |
| 6 | loops.cpp · ReduceInductionVariables | 对符合模式的 i 乘常量构造递推更新 |
| 7 | loops.cpp · HoistLoopInvariants | 把可安全移动的循环不变量放入前置块 |

路径均相对 [src/optimization](../src/optimization)。1–3 到不动点，4–7 执行一次，发生变化再运行 1–3 到稳定。FindLoops 要求单入口、单体回边和唯一假分支出口。advanced.c 的 main 在本次演示中 Inline、Unroll、IndVar、LICM 均报告 changed，LICM 仍为 64 → 64。展开增加代码体积，不保证加速。

随后可选 Mem2Reg，按后端决定是否 LowerBlockArguments。指令选择在 src/backend/riscv.cpp 内，包括立即数和乘除取模变换。最后 peephole.cpp 的 OptimizePeephole 清理冗余访存与跳转，schedule.cpp 的 ScheduleInstructions 在 load 后寻找可提前的独立指令，最多检查到 i+5，保留访存次序与控制流边界。

## 环境参考

下列名称均加前缀 `SYSY_`。按存在性开启，包含空串和 0。一个编译进程处理一个输入文件。

- USE_LSRA、USE_MIXED_LSRA 控制 -perf 的分配器，后者须配合前者。显式 -S -O1 清除两者，-S -O2 设置两者。-S 默认为 O0。
- ENABLE_MEM2REG、ENABLE_NATIVE_SSA 分别由 --mem2reg、--native-ssa 开启。后者还需要 LSRA。只开提升时继续使用旧后端。-riscv 不启用环境中的 SSA 请求，显式在 O0 上要求提升会报错。
- DISABLE_PASSES 禁用两层 Pass 和提升，优先于启用请求。仍保留 -perf 的寄存器策略和指令选择。单项关闭用 DISABLE_CONST_PROP、DISABLE_SIMPLIFY_CFG、DISABLE_DCE、DISABLE_INLINE、DISABLE_UNROLL、DISABLE_INDVAR、DISABLE_LICM、DISABLE_PEEPHOLE、DISABLE_SCHEDULE、DISABLE_ISEL、DISABLE_DIVREM。
- VERIFY_IR、DUMP_IR、DUMP_PASSES 对应三个同名长选项。--stats 设置 DUMP_MEM2REG_STATS 和 DUMP_STACK。另可设置 DUMP_CFG、DUMP_LIVENESS、DUMP_INTERVALS、DUMP_LSRA、DUMP_SSA_COPIES。仅在汇编路径有后端诊断。
