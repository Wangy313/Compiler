# 面试前的源码阅读路线

先跑一次 `bash scripts/demo.sh`。把 examples/cfg_test.c、build/demo/cfg_test.log 和 build/demo/cfg_test.native.s 并排打开。按下面的编号读，每一行从左到右跟踪调用，先手算，再用日志核对。文件路径均相对仓库根目录，同一目录的后续文件省略前缀。

## 第一遍 · 追踪一个值的身份

| 顺序与阅读位置 | 算法和设计决定 | 手推练习 | 可能追问 |
|---|---|---|---|
| 01 · src/main.cpp main → src/backend/riscv.cpp GenerateRiscv → Generate → Visit | 用 Koopa 文本分隔前端和后端，raw builder 覆盖所有借用对象的使用期 | 画出 -koopa 提前结束的位置，再补上 -perf 的 RunIR 和 RunRiscv | 为什么销毁 program 后还能遍历 CFG？ |
| 02 · src/front/sysy.y 的 yyparse → src/ir/ir.cpp GenerateIR、EmitVarDecl、EmitWhileStmt | 归约构造 AST，按作用域生成变量地址和显式跳转 | 写出 i=0、i<n、i=i+1 的入口、循环头、循环体和出口 | continue 应跳到哪里？ |
| 03 · src/analysis/cfg.hpp BasicBlockInfo → cfg.cpp BuildCFG、RebuildEdges | raw 块作键，局部定义稳定存储，先建映射再改引用 | 把回边上的 next 连到 CFG 副本，再画出两条同目标无参分支 | 去重后的后继表能表达所有边吗？ |
| 04 · src/analysis/use_def.cpp BuildUseDef → ReplaceUses、ReplaceAllUsesWith | 使用位置包含种类与列号，同时替换只查一次映射 | 对 jump J(a,b,a) 同时交换 a、b，得到 J(b,a,b) | 为什么替换后要重建 Use-Def 并再验证支配？ |
| 05 · src/analysis/dominance.cpp BuildRPO → BuildTree → Intersect | CHK 按逆后序迭代，内部入口自支配，最终入口无父节点 | 入口 E 分叉 L、R 再到 J，沿两条父链求出 IDom(J)=E | 为什么不能直接按源码顺序只扫一遍？ |
| 06 · 同文件 BuildFrontiers → DominanceInfo::ComputeIDF | 从前驱上行到 IDom 前，工作队列求闭包 | E→H、H→B、B→H 时从 B 走过 H，故 H 在自身 DF 中 | 已调度的定义块为何仍可能需要 Phi？ |
| 07 · src/analysis/promotion.cpp CollectUses → MustDef → SlotLiveness → PlanPhis | 只提升确定赋值且地址不逃逸的入口标量，按入口活跃性裁剪 | 两分支分别赋值，汇合后先覆盖再读，划掉汇合 Phi | 只有左支赋值且汇合立即读会怎样？ |
| 08 · src/optimization/mem2reg.cpp Prepare → Rename → Commit | 支配树 DFS 维护逐槽定义栈，退出时回滚，规划后提交 | cfg_test 的入口传 0、回边传 %v3，循环头将 %v1 压栈 | 一个分支的 store 怎么避免影响兄弟分支？ |

## 第二遍 · 追踪一个物理位置

| 顺序与阅读位置 | 算法和设计决定 | 手推练习 | 可能追问 |
|---|---|---|---|
| 09 · src/analysis/ssa_liveness.cpp AnalyzeSSALiveness → Transfer | 边参数在对应边读取，块入口参数同时定义 | br c,L(a),R(b) 中分别计算两条边与分支前的集合，暂忽略穿越值 | 为何不能把两条边上所有值都作为目标块的 live_in？ |
| 10 · src/analysis/ssa_live_interval.cpp BuildSSALiveIntervals | 入口、指令前后和出口分开编号，先登记定义再扩张闭区间 | 定义点 9，布局中的使用点 3，最低限度需覆盖 [3,9] | 活跃空洞如何制造额外 Spill？ |
| 11 · src/backend/linear_scan.cpp AllocateLinearScan → ExpireOldIntervals、SpillAtInterval | 按起点扫描，资源不足时比较最晚结束点 | 假设只有一个寄存器，[1,8] 遇到 [3,4] 时决定谁落栈 | end 等于 start 为什么仍冲突？ |
| 12 · 同文件 AllocateMixedLinearScan | 优先用 t3–t6，跨调用值排除 caller-saved 候选 | t3 空闲而 s0 空闲时，给普通临时值和跨调用值各选一个位置 | 选择溢出受害者时为什么也要检查允许的寄存器？ |
| 13 · src/analysis/ssa_liveness.cpp CollectSSALiveAcrossCalls → allocation_verify.cpp VerifySSAAllocation | 识别调用两侧均活跃的旧值，检查 ABI 约束 | a=getint() 后再取 b，随后 a+b，标出首次返回值的存活范围 | 为什么第二次调用的返回值不跨越它自己的 call？ |
| 14 · src/backend/riscv.cpp AllocateStackSlots → LoadStack、StoreStack | 出站参数、对象、Spill、保存区分开，最终按 16 字节对齐 | sum13 需要 5 个栈参数，先预留 20 字节，再定位第九实参 | 发生真实块参数 Spill 时到哪里登记？ |
| 15 · src/optimization/lower_block_args.cpp MakeSlots → LowerBlockArguments | 私有列槽加入口 load，条件边拆分后才可写 | 给 br c,L(x),R(y) 画出两个写入点 | 无条件 jump 为何能直接在源块写？ |
| 16 · src/backend/ssa_codegen.cpp NativeSSA::Plan → parallel_copy.cpp ResolveParallelCopies → EmitResolvedCopies | 先消除同位置，再按旧值读者数调度，环用 t0 | 手推 t3←t4、t4←t3，再将 t4 换成 4096(sp) | t1 搬运、t2 寻址时怎样保证旧值仍在？ |
| 17 · src/optimization/peephole.cpp OptimizePeephole → schedule.cpp Independent、ScheduleInstructions | 转发可证明相同的存取，在有限窗口避开 RAW、WAR、WAW | sw t3,0(sp) 紧接 lw t4,0(sp) 可换为 mv；中间插入标签再判断 | 为何不能越过标签移动指令？ |

## 第三遍 · 证明语义，解释结果

| 顺序与阅读位置 | 算法和设计决定 | 手推练习 | 可能追问 |
|---|---|---|---|
| 18 · src/analysis/verify.cpp VerifyCFG → VerifySSA → CheckUse → VerifyLoweredCFG | 结构、签名、类型、支配与后端前置条件分层检查 | 左分支定义 x，汇合处直接 ret x，检查右分支路径 | 验证通过能保证优化前后语义等价吗？ |
| 19 · tests/dominance.cpp CheckRandomGraphs → tests/parallel_copy.cpp Verify → tests/native_ssa_e2e.py direct | 分别用集合参考算法、旧值快照和独立解释器做差分 | 初值 a=1、b=2，同时令 a←b、b←a、c←a，预期 2、1、1 | 为什么还要检查非目标位置和全局副作用？ |
| 20 · src/backend/ssa_codegen.cpp NativeSSA::Plan、EmitJump → src/backend/riscv.cpp AllocateStackSlots | 分清静态代码大小、循环体工作量和墙钟时间 | 见下方回边，对三条路径逐条计数 | 哪些证据还不足以说明退化原因？ |

### Brainfuck 复盘

V5.9 的 perf/18 和 perf/19 中，run_program 原生分配去掉 32 个 Phi 私有槽，未新增 Spill。Mixed 外层回边为一次 addi、四次 mv（s0→t4、s1→t5、s2→t3、s3→t6）和一次 j。栈槽消解对应 4 lw、1 addi、4 sw、1 j，关闭提升则为各一次 lw、addi、sw、j。

历史两轮 QEMU 串行的八组比较中，原生路径相对栈槽消解耗时减少 19.4%–33.8%，相对关闭提升耗时增加 7.6%–31.7%。可以指出外层回边从基线 4 条变成 6 条，不能仅凭这点锁定原因。没有动态指令计数，主机负载也会影响墙钟时间。面试时先明确基线，再区分观测和推断。
