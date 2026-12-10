# SysY 编译器

这是基于PKU编译实践(https://pku-minic.github.io/online-doc/#/)用 C++17 实现的 SysY 编译器。前端用 Flex 和 Bison 将 SysY 源码解析成抽象语法树（AST），中间层生成 Koopa IR，后端通过 libkoopa 读取 IR 并生成 RV32IM 汇编。后端提供两种模式，可以用同一段程序对比启用寄存器缓存前后的汇编。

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
| `-perf` | 启用基本块内寄存器缓存的 RISC-V 汇编 |

三个模式都会把 AST 打印到标准输出，`-o` 指定的文件保存 IR 或汇编。单独配置构建环境时需要 GNU Make、Clang/Clang++、Flex、Bison 和 libkoopa。可以通过 `INC_DIR` 指定包含 `koopa.h` 的目录，通过 `LIB_DIR` 指定 libkoopa 库目录，通过 `BUILD_DIR` 自定义构建目录。

## 已实现的语言特性

- 支持局部和全局变量、常量、算术与比较运算，以及带短路求值的 `&&` 和 `||`。
- 支持块级作用域、`if/else`、`while`、`break`、`continue`、`return`，以及函数定义、调用和递归。RISC-V 后端处理寄存器传参和超过 8 个整数或指针参数时的栈上传参。
- 支持一维和多维数组、嵌套初始化列表、缺省元素补零、动态下标读写，以及数组和子数组传参。普通数组逐维使用 `getelemptr` 计算地址，数组形参的第一维使用 `getptr`。
- 可生成对 `getint`、`getch`、`getarray`、`putint`、`putch`、`putarray`、`starttime` 和 `stoptime` 的调用。使用这些接口的汇编程序在链接时需要相应的运行时实现。

## 后端如何减少访存

以数组读取为例，基准模式先计算元素地址，把地址写入栈槽，执行下一条 `load` 时再从栈槽取回地址。`-perf` 使用 `t3` 至 `t6` 缓存 Koopa 中间值，下一条指令可以直接使用缓存的地址。读取数组元素本身仍需访问内存。

四个缓存寄存器占满后，后端轮流选择一个寄存器，将其中的值写回栈槽。遇到函数调用、条件分支或无条件跳转时，后端写回并清空缓存。在上面的数组传参示例中，基准汇编有 10 条 `lw` 和 11 条 `sw`，启用缓存后分别为 4 条和 8 条。下面的命令分别统计两个文件中的访存指令总数。

```sh
grep -Ec '^[[:space:]]*(lw|sw)[[:space:]]' build/array.s build/array.perf.s
```

## 源码导航

| 入口 | 用途 |
| --- | --- |
| [src/main.cpp](src/main.cpp) | 解析命令行，串联语法分析、IR 生成和目标代码生成 |
| [src/front/](src/front/) | Flex 词法规则、Bison 语法规则和 AST 节点 |
| [src/ir/](src/ir/) | 符号表、常量求值、数组初始化和 Koopa IR 生成 |
| [src/backend/riscv.cpp](src/backend/riscv.cpp) | 函数栈帧、调用约定、指令翻译和寄存器缓存 |
| [examples/](examples/) | 按课程阶段整理的 SysY 示例，以及对应的 IR 或汇编输出 |
