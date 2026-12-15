# SysY 编译器

我用 C++17 实现了一个将 SysY 源程序编译成 RV32IM 汇编的编译器。前端用 Flex 和 Bison 构建抽象语法树（AST），中间层处理作用域、常量求值和控制流，生成 Koopa IR。后端通过 libkoopa 读取 IR，再为每个函数分配栈空间和寄存器。

我保留了四种汇编生成配置，可以用同一段程序比较栈槽、局部寄存器缓存和两种线性扫描策略对生成代码的影响。各版的实现思路和汇编对比见[寄存器分配开发笔记](doc/regAllocate.md)。

## 构建与使用

构建依赖 GNU Make、支持 C++17 的 Clang++、Flex、Bison 和 libkoopa。在仓库根目录运行 `make`，默认生成 `build/compiler`。如果手动安装了 libkoopa，可按实际安装位置指定头文件和库目录。

```sh
make INC_DIR=/path/to/koopa/include LIB_DIR=/path/to/koopa/lib
```

下面用 [数组传参示例](examples/test9.3.c) 生成三份输出。程序把局部数组 `{1, 2}` 传给函数 `f`，读取 `arr[1]` 并返回 `2`。

```sh
./build/compiler -koopa examples/test9.3.c -o build/array.koopa
./build/compiler -riscv examples/test9.3.c -o build/array.s
./build/compiler -perf  examples/test9.3.c -o build/array.perf.s
```

| 模式 | 输出 |
| --- | --- |
| `-koopa` | Koopa IR 文本，便于查看基本块、函数调用和数组地址计算 |
| `-riscv` | 基准 RISC-V 汇编，使用栈槽保存中间结果 |
| `-perf` | 默认使用基本块内的寄存器缓存，可通过环境变量启用原版或混合线性扫描分配 |

三个模式都会把 AST 打印到标准输出，`-o` 指定的文件保存 IR 或汇编。构建时可以用 `BUILD_DIR` 自定义输出目录。

## 已实现的语言特性

- 支持局部和全局变量、常量、算术与比较运算，以及带短路求值的 `&&` 和 `||`。
- 支持块级作用域、`if/else`、`while`、`break`、`continue`、`return`，以及函数定义、调用和递归。RISC-V 后端处理寄存器传参和超过 8 个整数或指针参数时的栈上传参。
- 支持一维和多维数组、嵌套初始化列表、缺省元素补零、动态下标读写，以及数组和子数组传参。普通数组逐维使用 `getelemptr` 计算地址，数组形参的第一维使用 `getptr`。
- 可生成对 `getint`、`getch`、`getarray`、`putint`、`putch`、`putarray`、`starttime` 和 `stoptime` 的调用。使用这些接口的汇编程序在链接时需要相应的运行时实现。

## 寄存器分配

### 用同一个例子比较四种配置

在上面的数组传参示例中，基准模式把算出的元素地址写入栈槽，下一条 `load` 再从栈槽取回地址。默认的 `-perf` 用 `t3`～`t6` 缓存中间值，根据 `LiveAfter` 释放用完的寄存器，在调用或跳转前只写回仍活跃的缓存值。

继续运行下面的命令，生成两份函数级线性扫描分配（LSRA）的汇编，并统计四个文件中的 `lw` 和 `sw`。

```sh
SYSY_USE_LSRA=1 ./build/compiler -perf examples/test9.3.c -o build/array.lsra.s
SYSY_USE_LSRA=1 SYSY_USE_MIXED_LSRA=1 \
  ./build/compiler -perf examples/test9.3.c -o build/array.mixed.s
grep -Ec '^[[:space:]]*(lw|sw)[[:space:]]' build/array.s build/array.perf.s build/array.lsra.s build/array.mixed.s
```

| 配置 | 分配策略 | 示例中的静态 `lw` + `sw` 条数 |
| --- | --- | ---: |
| 基准 | 中间结果写回栈槽 | 21 |
| 局部缓存 | 在基本块内复用 `t3`～`t6` | 9 |
| 原版 LSRA | 在整个函数内分配 `s0`～`s11` | 11 |
| 混合 LSRA | 短期值优先用 `t3`～`t6`，跨调用值用 `s0`～`s11` 或栈槽 | 5 |

两种 LSRA 都直接使用分配好的寄存器生成运算指令，并省去寄存器中 SSA 值的独立栈槽。混合模式还会省去叶子函数对返回地址 `ra` 的保存和恢复。例如上面的 `f` 可以直接读取数组元素并返回，栈帧大小为 0。

### 查看跨调用值和栈帧

下面的命令用混合 LSRA 编译 [cross_call.c](examples/cross_call.c)，把分配结果和栈帧信息写入 `build/cross.log`。

```sh
SYSY_USE_LSRA=1 SYSY_USE_MIXED_LSRA=1 SYSY_DUMP_LSRA=1 SYSY_DUMP_STACK=1 \
  ./build/compiler -perf examples/cross_call.c -o build/cross.s 2>build/cross.log
```

在 `main` 的 `sum(getint(), getint())` 中，第一次输入需要跨过第二次调用，所以分到 `s0`。第二次输入可以放在 `t3`。日志里的 `Live across calls` 列出跨调用值，`Spilled intervals` 统计溢出区间，`Frame size` 给出对齐后的栈帧大小。

这些环境变量按是否存在来判断。建议像示例一样只给单条命令设置开关。单独设置 `SYSY_DUMP_LSRA` 可以查看分配表，实际按表生成汇编需要同时使用 `-perf` 和 `SYSY_USE_LSRA=1`。

## 查看控制流图与活跃性

在 `-riscv` 或 `-perf` 模式下，可以通过环境变量输出分析结果。下面的命令把标准错误保存为分析报告，汇编仍写入 `-o` 指定的文件。

```sh
SYSY_DUMP_CFG=1 ./build/compiler -riscv examples/cfg_test.c -o build/loop.s 2>build/loop.cfg
SYSY_DUMP_LIVENESS=1 ./build/compiler -perf examples/liveness_test.c -o build/expr.s 2>build/expr.live
```

- **读控制流图**时，可以从 `loop.cfg` 中的 `%while_entry_0` 开始。第一次进入循环来自 `%entry`，执行完一轮后从 `%while_body_0` 回到条件判断。两个后继分别通向循环体和出口。
- **读活跃集合**时，`USE` 是块内先于本块定义就被读取的值，`DEF` 是块内定义的被跟踪值。`LiveIn` 和 `LiveOut` 分别表示块入口和出口的活跃集合。在 `expr.live` 中，表达式 `(getint() + 1) * 2` 的加法指令执行后，`LiveAfter` 只包含加法结果。乘法还需要它，而 `getint()` 的返回值已经用完。

## 源码导航

| 入口 | 用途 |
| --- | --- |
| [src/main.cpp](src/main.cpp) | 解析命令行，串联语法分析、IR 生成和目标代码生成 |
| [src/front/](src/front/) | Flex 词法规则、Bison 语法规则和 AST 节点 |
| [src/ir/](src/ir/) | 符号表、常量求值、数组初始化和 Koopa IR 生成 |
| [src/analysis/cfg.cpp](src/analysis/cfg.cpp) | 从基本块的终结指令构建前驱、后继关系，输出控制流图 |
| [src/analysis/liveness.cpp](src/analysis/liveness.cpp) | 在控制流图上反向迭代计算块级活跃集合，再逆序扫描得到每条指令的 `LiveAfter` |
| [src/analysis/live_interval.cpp](src/analysis/live_interval.cpp) | 为指令编号，结合操作数和活跃集合构建区间 |
| [src/backend/linear_scan.cpp](src/backend/linear_scan.cpp) | 原版与混合线性扫描分配、寄存器约束和溢出选择 |
| [src/backend/riscv.cpp](src/backend/riscv.cpp) | 跨调用值分析、栈帧布局、寄存器缓存和指令生成 |
| [examples/](examples/) | 数组、控制流、跨块传参和寄存器压力测试等示例 |
