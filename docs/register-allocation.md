# 从数据流到物理位置

## 活跃性输入决定边界

- [AnalyzeLiveness](../src/analysis/liveness.cpp) 处理无块参数的 CFG。块出口取后继入口的并集，入口用 USE ∪ (OUT − DEF) 更新到稳定。块内逆序扫描得到逐指令的 live_after。局部缓存利用这些信息淘汰不再使用的值，跨块通过内存衔接。
- [AnalyzeSSALiveness](../src/analysis/ssa_liveness.cpp) 对验证过的可达 SSA 分析。每条边用目标 live_in 和该边受跟踪的实参构造 live_edge；反向传递普通指令时排除边实参。body_in 表示入口并行定义后，live_in 扣除参数。若 br 的两条边分别传 x 与 y，只有选中的边使用对应实参，分支前则须准备两者。
- [BuildLiveIntervals](../src/analysis/live_interval.cpp) 与 [BuildSSALiveIntervals](../src/analysis/ssa_live_interval.cpp) 分别消费对应快照。SSA 版本给块入口、指令前后、出口编号，先注册全部定义，再按活跃集合向两端扩展。即使块在布局上排在其支配者前面，也不会遗漏使用。无用户的参数同样占入口位置。

## 分配与调用

[linear_scan.cpp](../src/backend/linear_scan.cpp) 按起点处理区间。只有 end 小于下一起点才释放寄存器。无空位时比较当前值与可用候选的最晚结束位置，优先保留更早结束的区间。每个值最终得到一个寄存器或 Spill 标记，没有区间分裂，分支间空洞也占用寄存器。

AllocateLinearScan 使用 s0–s11。AllocateMixedLinearScan 优先考虑 t3–t6，再使用 s 寄存器。CollectSSALiveAcrossCalls 找出跨调用值，限制其只用 s 或栈，选择被挤出的区间时也要满足约束。[VerifySSAAllocation](../src/analysis/allocation_verify.cpp) 检查位置和并存冲突。例子见 [lsra_pressure.c](../examples/lsra_pressure.c)，前几次 getint 的结果要活过后续调用，不能一直留在 t3。

[AllocateStackSlots](../src/backend/riscv.cpp) 从出站栈参数区之后为未驻留寄存器的参数、普通结果和真实 alloc 分配空间，随后布局 ra 与需保存的 s 寄存器，按 16 字节对齐。前八个整数或指针实参走 a0–a7，sum13 还需五个栈参数。被调函数先建立栈帧，读取第九个参数时须加回 frame_size。Mixed 叶函数可以不保存 ra。用 SYSY_DUMP_INTERVALS、SYSY_DUMP_LSRA 和 SYSY_DUMP_STACK 联查。
