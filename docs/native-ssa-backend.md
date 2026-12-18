# 一条带参数的回边如何落到机器代码

[tests/ssa_codegen.cpp](../tests/ssa_codegen.cpp) 的 Test 使用如下回边。初值 (1,2,0)，循环两轮得到 (0,1,2)，返回 y 即 1。

```text
%loop(%x: i32, %y: i32, %z: i32):
  br %x, %loop(%y, %z, %x), %exit
```

## 两条实现路径

[LowerBlockArguments](../src/optimization/lower_block_args.cpp) 为每列建立私有槽，在目标块入口加载，将原参数使用替换成加载结果。带实参的条件边经 SplitEdges 分开写入，jump 可在源块写。写入时读取的是已建立的 SSA 值，因而能表达交换。输出经过 VerifyLoweredCFG，可复用普通后端，代价是新增访存。

[NativeSSA](../src/backend/ssa_codegen.cpp) 直接消费提升后的 CFG，先验证并分配，再由 Plan 使用最终栈偏移和每列物理位置建立 EdgePlan。它检查参数来源是否活跃、目标是否会破坏穿越入口的值。EmitBranch 必须先读 x，再去选中边的机器标签；无实际复制的分支可直达目标。EmitJump 先复制再跳。这里没有改动 CFG，块入口可以直接读取已到位的值。

## 怎样防止覆盖旧值

[ResolveParallelCopies](../src/backend/parallel_copy.cpp) 区分寄存器、对齐的四字节栈槽、常数、全局地址和局部地址。只有前两者能写。栈槽内容与 sp 加偏移得到的地址是两种源。拒绝非法位置和重复目标，再删除同位置复制。一个目标的旧值无人需要时才能出队。若队列为空仍有待办项，剩余依赖为环，保存一个旧值并重定向其读者。

以 tests/parallel_copy.cpp 中的交换为例，假设目标是 t3、t4，则可按以下顺序完成。第一条保存的值要活到最后一条。

```asm
mv t0, t3
mv t3, t4
mv t4, t0
```

EmitResolvedCopies 单独发射指令。t1 用于栈间搬运或向栈物化，t2 用于超出 12 位立即数范围的地址，均不覆盖 t0。无需破环槽。真实溢出仍有代价，tests/native_ssa_e2e.py 的 pressure 用例使 15 个块参数和 26 个普通值同时溢出，帧为 5024 字节。

**限制**　仅支持当前 RV32IM 后端的单字值及地址。拒绝不合法的分配和不可达区域，无静默回退。没有跨边寄存器合并，因而同一个逻辑变量的不同版本仍可能需要多次 mv。设置 SYSY_DUMP_SSA_COPIES=1 后，SSAEdge 给出计划，SSAFinal 给出机器 Pass 后保留的复制统计。
