# 从栈槽构造裁剪 SSA

## 定义、使用和边

[BuildCFG](../src/analysis/cfg.cpp) 将单个 raw 函数导入 ControlFlowGraph。先登记参数和指令，再按 ValueMap 重映射引用，因而能处理回边。函数形参在 cfg.params，块参数在 BasicBlockInfo::params，后者定义于入口。参数和普通定义分开存放。RebuildEdges 得到去重的邻接表；读取具体实参使用 GetOutgoingEdges、GetEdgeArgs。终结指令与 EdgeKind 区分两条分支。

[BuildUseDef](../src/analysis/use_def.cpp) 将每个操作数映射到使用位置。若两列都传 x，GetUses 要保留两个位置。ReplaceAllUsesWith 改写全部引用；ReplaceUses 同时替换，例如 a→b、b→a 可交换。替换不证明支配或等价。修改后重建快照，运行 [VerifySSA](../src/analysis/verify.cpp) 检查边签名、定义、类型和使用支配。不可达块缺少跨块支配保证，原生分析拒绝它们。

## 三个决策

1. [AnalyzeDominance](../src/analysis/dominance.cpp) 以入口可达的逆后序执行 CHK。Intersect 沿立即支配者链汇合，反复迭代至稳定，再建 children。BuildFrontiers 从汇合点每个可达前驱向上走到汇合点的 IDom 之前。ComputeIDF 用工作队列求闭包。回边使循环头可落在自己的边界。
2. [AnalyzePromotion](../src/analysis/promotion.cpp) 筛选入口局部 i32，要求直接 load/store、地址不逃逸且有读取。MustDef 检查全部入路和块内先写后读，拒绝潜在未初始化读取。SlotLiveness 从先读后写的块向前驱反推。PlanPhis 遍历支配边界时只扩展入口活跃且各入边已有定义的点，避免为已被覆盖的值创建参数。
3. [PromoteMemoryToRegister](../src/optimization/mem2reg.cpp) 的 Prepare 规划列，Rename 用显式栈沿支配树遍历。进入块压入参数，store 更新当前定义，load 取栈顶，终结指令按目标列记录边实参。离开子树回滚压栈记录，避免污染兄弟分支。Commit 物化参数、实参和替换，移除已提升内存操作。

在 cfg_test 中，入口传 0，循环体传 %v3，循环头参数 %v1 同时供比较、递增和返回使用。n 只有一个定义，直接使用调用结果。日志显示删除 2 个 alloc、4 个 load、3 个 store。若把初始化仅放到一条条件分支，汇合后依然读取，MustDef 就无法保证安全，提升不会自行补零。
