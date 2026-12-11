# SysY 编译器

这是我在北大编译实践课程中用 C++17 实现的 SysY 编译器。前端用 Flex 和 Bison 构建抽象语法树（AST），中间层生成 Koopa IR，后端通过 libkoopa 读取 IR 并生成 RV32IM 汇编。优化模式按函数构建控制流图、分析值的活跃性，用分析结果指导基本块内的寄存器缓存。[课程讲义](https://pku-minic.github.io/online-doc/#/)

## 构建与使用

在课程的 [compiler-dev 开发环境](https://github.com/pku-minic/compiler-dev) 中，进入仓库根目录后运行以下命令。示例程序把局部数组 `{1, 2}` 传给函数 `f`，读取 `arr[1]` 并返回 `2`。

```sh
make
./build/compiler -koopa examples/test9.3.c -o build/array.koopa
./build/compiler -riscv examples/test9.3.c -o build/array.s
./build/compiler -perf  examples/test9.3.c -o build/array.perf.s
```

| 模式 | 输出 |
| --- | --- |
| `-koopa` | Koopa IR 文本，便于查看基本块、函数调用和数组地址计算 |
| `-riscv` | 基准 RISC-V 汇编，使用栈槽保存中间结果 |
| `-perf` | 使用活跃性分析和基本块内寄存器缓存生成的 RISC-V 汇编 |

三个模式都会把 AST 打印到标准输出，`-o` 指定的文件保存 IR 或汇编。单独配置构建环境时需要 GNU Make、Clang/Clang++、Flex、Bison 和 libkoopa。可以通过 `INC_DIR` 指定包含 `koopa.h` 的目录，通过 `LIB_DIR` 指定 libkoopa 库目录，通过 `BUILD_DIR` 自定义构建目录。

## 已实现的语言特性

- 支持局部和全局变量、常量、算术与比较运算，以及带短路求值的 `&&` 和 `||`。
- 支持块级作用域、`if/else`、`while`、`break`、`continue`、`return`，以及函数定义、调用和递归。RISC-V 后端处理寄存器传参和超过 8 个整数或指针参数时的栈上传参。
- 支持一维和多维数组、嵌套初始化列表、缺省元素补零、动态下标读写，以及数组和子数组传参。普通数组逐维使用 `getelemptr` 计算地址，数组形参的第一维使用 `getptr`。
- 可生成对 `getint`、`getch`、`getarray`、`putint`、`putch`、`putarray`、`starttime` 和 `stoptime` 的调用。使用这些接口的汇编程序在链接时需要相应的运行时实现。

## 后端如何减少访存

以数组读取为例，基准模式先计算元素地址，把地址写入栈槽，执行下一条 `load` 时再从栈槽取回地址。`-perf` 使用 `t3` 至 `t6` 缓存 Koopa 中间值，下一条指令可以直接使用缓存的地址。读取数组元素本身仍需访问内存。

后端根据每条指令的 `LiveAfter` 判断哪些值在后续路径上还会用到。一个值用完后，它占用的缓存寄存器可以直接释放，省去一次栈写入。如果四个寄存器都被活跃值占用，后端按轮转顺序选择一个写回栈槽。遇到函数调用或块间跳转时，只写回仍然活跃的缓存值。

上面的数组传参示例在基准模式下生成 10 条 `lw` 和 11 条 `sw`，在 `-perf` 模式下生成 4 条 `lw` 和 5 条 `sw`。可以用下面的命令复核两个汇编文件中的静态访存指令数，分别为 21 和 9。

```sh
grep -Ec '^[[:space:]]*(lw|sw)[[:space:]]' build/array.s build/array.perf.s
```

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
| [src/backend/riscv.cpp](src/backend/riscv.cpp) | 函数栈帧、调用约定、指令翻译和寄存器缓存 |
| [examples/](examples/) | 按课程阶段整理的 SysY 示例，以及对应的 IR 或汇编输出 |
