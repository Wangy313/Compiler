# SSA-based Optimizing Compiler for RISC-V

**面向 RISC-V 架构的 SSA 优化型编译器**

用 C++17 将整数 SysY 程序编译成 Koopa IR 或 RV32IM 汇编。项目基于 PKU SysY 编译实践和 Koopa IR，扩展了可修改的控制流图、优化中端和两种 SSA 后端。可以用同一个循环观察局部变量如何从内存进入 SSA，最终变成物理寄存器之间的复制。

[快速演示](scripts/demo.sh) · [架构](docs/architecture.md) · [源码阅读路线](docs/interview-guide.md) · [测试与复现](docs/testing.md) · [版本记录](CHANGELOG.md)

## 从源码到汇编

```mermaid
flowchart TD
  A[SysY] --> B[Flex / Bison · AST · 符号表]
  B --> C[Koopa IR / Mutable CFG]
  C --> D[IR PassManager]
  D -->|基础路径| E[普通活跃性 / 栈或寄存器分配]
  D -->|显式开启| F[Mem2Reg · Pruned SSA]
  F -->|栈槽消解| G[LowerBlockArguments]
  G --> E
  F -->|原生 SSA| H[SSA Liveness / Live Interval]
  H --> I[Linear Scan / ABI-aware Mixed LSRA]
  I --> J[Edge Planning / Parallel Copy]
  E --> K[RISC-V 指令选择与代码生成]
  J --> K
  K --> L[Machine PassManager · Peephole / Schedule]
  L --> M[RV32IM Assembly]
```

- 前端支持函数与递归、作用域、短路逻辑、循环、多维数组和子数组传参。
- [SSA 构造](docs/ir-and-ssa.md)结合 Use-Def、RAUW、验证器、支配树、迭代支配边界和变量活跃性，按需插入块参数。
- [优化流水线](docs/optimization-pipeline.md)覆盖常量传播、控制流化简、死代码消除、内联、展开、归纳变量化简和循环不变量外提。
- [寄存器分配](docs/register-allocation.md)区分调用前后仍需保留的值。[原生后端](docs/native-ssa-backend.md)在分配后消解复制环，复用栈帧、强度削弱和指令选择。

## 快速开始

在 Linux 课程工具链环境中运行。需要 GNU Make ≥ 4.3、支持 C++17 的 Clang++ 或 G++、Flex、Bison 和匹配的 libkoopa。课程环境使用 `CDE_INCLUDE_PATH` 和 `CDE_LIBRARY_PATH/native`。自行安装时可用 Make 变量 `INC_DIR`、`LIB_DIR` 指向含 koopa.h 和 libkoopa 的目录。测试使用 Python 3.10+。

```bash
make -j8
./build/compiler --version
./build/compiler examples/cfg_test.c --emit-ir -o build/loop.koopa
./build/compiler examples/cfg_test.c -S -O0 -o build/base.s
./build/compiler examples/cfg_test.c -S -O2 --mem2reg --native-ssa \
  --verify-ir --dump-ir --dump-passes --stats -o build/loop.s 2>build/loop.log
make test
bash scripts/demo.sh
```

演示脚本会在 build/demo 下生成四组对照。以下命令使用课程 RV32 运行库、llvm-mc、ld.lld 和 QEMU 单独执行计数循环，输入 5，预期进程返回 5。

```bash
llvm-mc -triple=riscv32 -mattr=+m -filetype=obj build/loop.s -o build/loop.o
ld.lld -m elf32lriscv build/loop.o "$CDE_LIBRARY_PATH/riscv32/libsysy.a" -o build/loop.elf
rc=0
printf '5\n' | qemu-riscv32-static build/loop.elf || rc=$?
test "$rc" -eq 5
```

| 新接口 | 行为 | 课程对应项 |
|---|---|---|
| --emit-ir | 前端 Koopa 文本 | -koopa |
| -S 或 -S -O0 | 基础栈式汇编 | -riscv |
| -S -O1 | 常规优化与块内缓存 | 默认 -perf |
| -S -O2 | 常规优化与混合线性扫描 | -perf 加 SYSY_USE_LSRA 和 SYSY_USE_MIXED_LSRA |

课程命令仍接受 `./build/compiler -perf input.sy -o output.s` 并打印 AST。新接口将结果写入指定文件，调试信息写入 stderr。O1/O2 显式选择分配策略，其余开关继承环境。Mem2Reg 与 Native SSA 默认关闭。O1/O2 加 `--mem2reg` 使用栈槽消解，O2 再加 `--native-ssa` 启用直接分配。环境变量即使为 0 也视作存在，用 unset 关闭。SYSY_DISABLE_PASSES 优先，详见[配置表](docs/optimization-pipeline.md)。

## 一个计数循环的变化

[示例](examples/cfg_test.c)读取 n 并将 i 从 0 加到 n。LICM 把 n 的读取移出循环。以下摘自同一次 O2 原生编译的 IR 日志，两次导出的编号独立。

```text
%while_body_0:
  %v6 = load %v0
  %v7 = add %v6, 1
  store %v7, %v0
  jump %while_entry_0
```

```text
%while_entry_0(%v1: i32):
  %v2 = lt %v1, %v0
  br %v2, %while_body_0, %while_end_0
%while_body_0:
  %v3 = add %v1, 1
  jump %while_entry_0(%v3)
```

O0 的循环体开头需要读地址再暂存中间值。原生路径将下一轮计数器从 t5 复制给循环头参数 t4。若一条边要求交换两个寄存器，解析器先用 t0 保存旧值，按 t0←t3、t3←t4、t4←t0 完成交换，见[复制环推演](docs/native-ssa-backend.md)。

```asm
# O0 节选
addi t1, sp, 0
lw t0, 0(t1)
sw t0, 24(sp)
# O2 + Mem2Reg + Native SSA 的完整循环体
addi t5, t4, 1
mv t4, t5
j .Lssa.block.1
```

## 验证与结果

[V5.9 历史统计](docs/v59-summary.csv)覆盖 130 个课程程序、204 个函数。按相同分配模式统计每个程序的目标文件，指令数计入伪指令展开，不含运行库。

| Mixed LSRA | A 关闭提升 | B 栈槽消解 | C 原生 SSA |
|---|---:|---:|---:|
| IR 指令 | 17596 | 16605 | 15695 |
| 私有 Phi 槽 | 0 | 224 | 0 |
| RV32IM 指令 | 60415 | 59598 | 59106 |
| lw / sw | 2411 / 6750 | 1700 / 6746 | 1476 / 6290 |

A → C 删除 261 个 alloc、1092 个 load、548 个 store，共 1901 条 IR。B → C 消除 224 个私有槽，少 224 条 lw、456 条 sw。这是静态数量，不能据此推算执行时间。

V5.9 的 1170 项课程配置有 1168 项在标准限时内通过，另 2 项补充验证输出及退出码正确。原生两种分配模式标准通过 260/260，零回退。专项另验证 1000 个随机 SSA 函数和 10000 组随机复制图。

## 测试与源码目录

`make test` 运行 C++ 专项、CLI 和编译对照。`make test-sanitize` 使用隔离构建运行 ASan、UBSan 与泄漏检查。`make test-full` 需要课程工具和外部用例，按[测试说明](docs/testing.md)选择单一配置。

| 目录 | 内容 |
|---|---|
| src/front、src/ir | 语法、AST、符号表和 Koopa 生成 |
| src/analysis | CFG、数据流、支配、区间和验证 |
| src/optimization | PassManager、中端与机器优化 |
| src/backend | 分配、物理复制和 RV32IM 发射 |
| tests、scripts、examples | 独立测试、运行入口、示例与历史输出 |
| docs、doc | 发布文档、[寄存器分配开发笔记](doc/regAllocate.md) |

## 当前限制

只面向已实现的整数 SysY 子集与 RV32IM。七个常规优化在 Mem2Reg 前执行。提升限于入口块内地址不逃逸、直接读写且每次读取前有确定定义的标量。连续闭区间会保守覆盖活跃空洞。原生路径拒绝残留不可达块。Brainfuck 的原生方案虽然减少栈槽流量，历史串行测试仍慢于关闭提升的基线。
