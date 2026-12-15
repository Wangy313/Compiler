# 寄存器分配开发笔记：从局部缓存到混合线性扫描

最初的 RISC-V 后端给每个 IR 中间结果分配栈槽。比如计算 `(a + b) * 2`，加法刚把结果写到栈上，乘法就要把它读回来。V1 让下一条指令直接用寄存器里的结果，V2 判断这个结果什么时候用完，V3 则在生成汇编前为整个函数的 SSA 值安排存放位置。

## V1 · 把寄存器当缓存用

对应提交 `02a38f8`。这一版加入 `-perf` 模式，保留原有栈槽，用 `t3`～`t6` 缓存当前基本块内的 Koopa 中间值。

1. **算完怎么存？** `SaveResult` 把结果放进空闲寄存器，记下它对应的 IR 值。轮到下一条指令时，`LoadValue` 先查这个映射，命中就直接取寄存器里的值。
2. **四个寄存器用满了怎么办？** `AllocateReg` 按轮转顺序选一个，通过 `SpillCachedReg` 把旧值写回它的栈槽，再用这个寄存器保存新结果。
3. **遇到调用或跳转怎么办？** 在 `call`、`branch`、`jump` 前，`FlushRegCache` 写回全部缓存值并清空映射。函数调用可能覆盖这些临时寄存器。跳转之后，目标块可以统一从栈槽取值。遇到 `return` 时，先把返回值放入 `a0`，再清空缓存。

数组让我弄清了两种写入的区别。`getelemptr` 算出的地址是中间结果，可以缓存。执行 `a[i] = 7` 时，仍然需要一条 `sw` 把 7 写到这个地址。取地址时，`LoadAddress` 也要能找到仍在缓存里的指针。[后端实现](../src/backend/riscv.cpp)

## V2 · 用活跃性分析决定什么时候释放寄存器

对应提交 `7ac926a`。V1 有时会把已经用完的值写回栈。V2 沿用这四个缓存寄存器，用一个问题决定是否保存结果。**当前指令执行完，后面还有哪条路径可能用到这个值？**

1. **找出程序可能走的路径。** `BuildCFG` 为每个函数建立控制流图。条件分支连到真假目标，无条件跳转连到指定目标。这样分析循环时，也能看到从循环体跳回条件判断的路径。[cfg.cpp](../src/analysis/cfg.cpp)
2. **求每条指令的 `LiveAfter`。** 先统计每个块中先于块内定义就被读取的值（`USE`），以及块内定义的值（`DEF`）。把所有后继块的 `LiveIn` 合并成当前块的 `LiveOut`，再算 `LiveIn = USE ∪ (LiveOut − DEF)`，反复更新直到稳定。最后从每个块的出口倒着扫描，得到每条指令执行后仍活跃的值。[liveness.cpp](../src/analysis/liveness.cpp)
3. **让结果指导写回。** 操作数用完后，`ReleaseDeadRegisters` 直接释放已失活值占用的寄存器。新结果如果也用不到，`SaveResult` 就跳过缓存。调用或跳转前仍会清空缓存，但只把后续还会用到的值写回栈。

这一版里，**分析覆盖整个函数，寄存器缓存的复用范围仍在基本块内**。例如某个缓存值要在目标块使用，它就属于当前块的 `LiveOut`，跳转前需要写回，目标块需要时再从栈中读取。

## V3 · 从活跃区间到线性扫描分配

提交 `b0e9614` 加入了活跃区间、线性扫描分配器和调试输出，`e939b5b` 把分配结果接入汇编生成。V3 复用 V2 的 CFG 和活跃性分析，再走三步。

1. **给指令编号，构建活跃区间。** 函数参数在位置 0 定义。每条指令占两个位置，例如第一条指令在 2 读操作数、在 3 定义结果。`BuildLiveIntervals` 先登记定义，再用实际读操作和 `LiveAfter` 扩展区间。这样即使一个值要跨过函数调用或循环，也能把需要保留它的位置计算在内。[活跃区间实现](../src/analysis/live_interval.cpp)
2. **给每个值选位置。** 线性扫描寄存器分配（LSRA）按区间起点依次处理，默认用 `s0`～`s11`。区间是闭区间，只有旧区间的终点 **小于** 新区间的起点，寄存器才能复用。寄存器全满时，比较新区间和已占用寄存器的区间，把结束最晚的一个整体分到栈上，调试输出记作 `STACK`。[分配器](../src/backend/linear_scan.cpp)
3. **按分配表生成指令。** `SaveResult` 和 `LoadValue` 查同一张表，决定写入或读取哪个寄存器、哪个栈槽。函数入口把前 8 个参数从 `a0`～`a7`、后续参数从调用者栈帧转到各自的位置。因为 `s` 寄存器由被调用者保存，入口按 `used_regs` 保存旧值，每个返回点先将返回值放入 `a0`，再恢复这些寄存器。[RISC-V 后端](../src/backend/riscv.cpp)

**怎么读分配表？** 跨基本块示例计算 `add(getint(), getint() && getint())`。第一个实参必须等右侧短路表达式算完才交给 `add`，所以输出里有 `v#0 [3, 22] -> s0`。右侧几个临时值依次用 `s1`。到位置 23，第一个实参已经用完，调用结果 `v#5 [23, 24]` 就能接着用 `s0`。[跨基本块示例](../examples/interval_cross_block.c)

在仓库根目录执行下面的命令。`-perf` 默认走 V2。设置 `SYSY_USE_LSRA=1` 才用 V3 生成汇编。`SYSY_DUMP_INTERVALS` 和 `SYSY_DUMP_LSRA` 分别把区间、分配表打印到标准错误，可以单独打开。

```sh
SYSY_USE_LSRA=1 SYSY_DUMP_INTERVALS=1 SYSY_DUMP_LSRA=1 \
  ./build/compiler -perf examples/interval_cross_block.c -o build/cross.v3.s 2>build/cross.log
```

**寄存器用满时的验证。** 压力示例连续调用 13 次 `getint()`，再把结果一起传给 `sum13`。调用前，13 个实参同时需要保留，超过了 12 个可分配寄存器。实测 `main` 和 `sum13` 各有一个区间分到栈上。让 `getint()` 依次返回 1 到 13，生成的 RV32 程序在 QEMU 中返回 91。[压力示例](../examples/lsra_pressure.c)

## V3.1 · 已经分到寄存器的值还需要栈槽吗？

最初接入 LSRA 时，`AllocateStackSlots` 依然给所有形参和中间结果预留空间。我加了 `HasRegisterLocation`，先查分配表，跳过已经有物理寄存器的值。溢出值仍然需要栈槽，`alloc` 申请的对象也要按实际大小留空间。例如数组首地址能放进寄存器，数组的 100 个整数仍要占 400 字节。

对照 `regAllocate.c` 的两份汇编，入口的 `addi sp, sp, -48` 变成了 `addi sp, sp, -32`，而 `lw`、`sw` 条数相同。这一步省下的是栈空间。[V3 汇编](../examples/regAllocate_v3.s) · [V3.1 汇编](../examples/regAllocate_v31.s)

## V3.2 · 让指令直接使用分配好的寄存器

检查汇编时，我发现两个操作数已经在 `s0` 和 `s1` 里，后端还会把它们搬到 `a0`、`a1`，用 `t0` 接收加法结果，再搬回 `s0`。当操作数在这里用完，结果可以直接复用 `s0`，整段只需要 `add s0, s0, s1`。

- **算术和访存。** `GetOperandReg`、`GetResultReg` 和 `GetAddressReg` 优先使用分配好的寄存器，必要时才借用临时寄存器。优化二元运算后，示例里的 `mv` 从 14 条降到 7 条。继续让 `lw` 直接写入目标寄存器、`sw` 直接读取源寄存器后，还剩 3 条。[V3.2 汇编](../examples/regAllocate_v32.s) · [V3.2.2 汇编](../examples/regAllocate_v322.s)
- **条件分支。** 如果比较结果已经在 `s0`，直接生成 `bnez s0, ...`。在一个包含 `if` 和 `while` 的例子里，两个条件判断各省了一条 `mv`。[优化前](../examples/branch_opt_v323.s) · [优化后](../examples/branch_opt_v324.s)

## V3.3 · 根据值是否跨越调用选择寄存器

原版 LSRA 只用 `s0`～`s11`。只要函数用到了其中一个寄存器，就要在入口保存它的旧值，在返回前恢复。对于很快就用完的中间值，这两次访存有时比计算本身还多。

### 哪些值需要跨过一次调用？

`CollectLiveAcrossCalls` 遍历每条 `call` 的 `LiveAfter`，排除这次调用刚产生的返回值，再把剩下的值合并起来。以 `sum(getint(), getint())` 为例，第二次调用结束时两个输入都活跃，但只有第一个输入在这次调用之前就已经存在。[示例源码](../examples/cross_call.c)

| `main` 中的值 | 混合分配结果 | 原因 |
| --- | --- | --- |
| 第一次输入 `v#0 [3, 6]` | `s0` | 第二次调用可能覆盖临时寄存器 |
| 第二次输入 `v#1 [5, 6]` | `t3` | 传给 `sum` 后就用完了 |
| 求和结果 `v#2 [7, 8]` | `t3` | 第二个输入的区间已经结束 |

`AllocateMixedLinearScan` 优先把无需跨调用的值放入 `t3`～`t6`，也可以使用空闲的 `s` 寄存器。跨调用值只能用 `s` 寄存器或栈槽。寄存器用满时，先筛出当前值可以接手的寄存器，再比较区间终点决定谁溢出。[混合分配器](../src/backend/linear_scan.cpp)

### 为什么有 16 个寄存器，17 个实参还会溢出 4 个？

在 [17 参数示例](../examples/lsra_pressure17.c) 的 `main` 中，前 16 个 `next()` 的结果都要跨过后续调用，只能竞争 12 个 `s` 寄存器，所以有 4 个分到栈上。最后一个结果可以用 `t3`。进入 `sum17` 后，函数内部没有调用，17 个参数可以使用全部 16 个寄存器，只需溢出 1 个。

| 测试程序 | 函数 | 原版 LSRA 溢出区间数 | 混合 LSRA 溢出区间数 |
| --- | --- | ---: | ---: |
| [13 参数](../examples/lsra_pressure.c) | `main` / `sum13` | 1 / 1 | 0 / 0 |
| [17 参数](../examples/lsra_pressure17.c) | `main` / `sum17` | 5 / 5 | 4 / 1 |

这里统计的是分配表中标为 `STACK` 的区间。调用时第 9 个及以后的实参还要按调用约定经栈传递，这部分空间单独计入 `Outgoing size`。两个版本的 17 参数程序在 QEMU 中都返回了 `153`，即 1 到 17 的和。

### 叶子函数还能省掉哪些指令？

混合模式只保存实际用到的 `s` 寄存器。如果函数内部没有 `call`，返回地址 `ra` 可以一直留在寄存器里。`sum` 因此省掉一对保存和恢复 `ra` 的指令，仍需为局部对象分配 16 字节的对齐栈帧。`constant()` 直接返回 10，连栈帧也能省掉，函数体只有 `li a0, 10` 和 `ret`。[优化前](../examples/cross_call_v332.s) · [优化后](../examples/cross_call_v333.s) · [零栈帧示例](../examples/leaf_zero.s)

## 用同一个 SysY 程序对比各版汇编

示例调用两次 `getint()`，然后返回 `(a + b) * 2 + 3`。可以对照第二次调用前的汇编。第一次调用的返回值已经通过 `sw t0, 0(t1)` 写入变量 `a`。V1 随后又用 `sw t3, 4(sp)` 保存了一份返回值。V2 知道这个临时值已经用完，于是省掉第二次写入。[示例源码](../examples/regAllocate.c)

| 版本 | `lw` + `sw` 条数 | `mv` 条数 | 栈帧大小 |
| --- | ---: | ---: | ---: |
| [基准模式](../examples/baseline.s) | 20 | 0 | 48 字节 |
| [V1](../examples/regAllocate_v1.s) | 9 | 14 | 48 字节 |
| [V2](../examples/regAllocate_v2.s) | 6 | 14 | 48 字节 |
| [V3](../examples/regAllocate_v3.s) | 10 | 14 | 48 字节 |
| [V3.1](../examples/regAllocate_v31.s) | 10 | 14 | 32 字节 |
| [V3.2](../examples/regAllocate_v32.s) | 10 | 7 | 32 字节 |
| [V3.2.2](../examples/regAllocate_v322.s) | 10 | 3 | 32 字节 |
| 当前混合 LSRA | 6 | 3 | 16 字节 |

V3 比 V2 多出的四条访存指令，恰好是保存和恢复 `s0`、`s1` 的两对 `sw/lw`。这个程序把两次输入分别写入局部变量，计算表达式时才重新读取，因此中间值可以用临时寄存器。混合模式省掉了这四条指令。表中统计的是汇编文本里的静态条数。

下面的命令在仓库根目录生成表格最后一行对应的汇编，查看分配表和栈帧大小，并复核访存与搬移指令数。

```sh
SYSY_USE_LSRA=1 SYSY_USE_MIXED_LSRA=1 SYSY_DUMP_LSRA=1 SYSY_DUMP_STACK=1 \
  ./build/compiler -perf examples/regAllocate.c -o build/reg.mixed.s 2>build/reg.log
cat build/reg.log
grep -Ec '^[[:space:]]*(lw|sw)[[:space:]]' build/reg.mixed.s
grep -Ec '^[[:space:]]*mv[[:space:]]' build/reg.mixed.s
```
