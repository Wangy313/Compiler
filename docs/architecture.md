# 从输入文件追到 RV32IM

以 [cfg_test.c](../examples/cfg_test.c) 为例，先运行 `bash scripts/demo.sh`，将 build/demo 下同名前缀的文件与下面的边界对应。

1. [main.cpp](../src/main.cpp) 的 Parse 把命令行映射到模式和进程内环境。main 设置 yyin，调用 yyparse。词法规则在 [sysy.l](../src/front/sysy.l)，[sysy.y](../src/front/sysy.y) 的归约动作构造由 unique_ptr 管理的 BaseAST。课程模式另外输出 AST。
2. [ir.cpp](../src/ir/ir.cpp) 的 GenerateIR 从 AST 生成 Koopa 文本。Generator::EmitFuncDef 建立函数上下文，EmitVarDecl 处理局部对象，EmitWhileStmt 建立循环头、循环体和出口，EmitExpr 取得操作数。[symbol.cpp](../src/ir/symbol.cpp) 管理名称与作用域。样例的 i 初值在入口写入，条件比较发生在循环头。`--emit-ir` 到此为止。
3. [riscv.cpp](../src/backend/riscv.cpp) 中 GenerateRiscv → GenerateRiscvWithTransform → Generate 让 libkoopa 解析文本并创建 raw builder。Visit 按函数调用 BuildCFG 和 Pipeline::RunIR。CFG 用 raw 块指针作身份，借用类型与函数形参，拥有可改写的局部定义。builder 在遍历期间必须存活。
4. [pipeline.cpp](../src/optimization/pipeline.cpp) 返回 BackendPath。Legacy 要求无块参数，提升时先消解。NativeSSA 验证分配，再由 AllocateStackSlots 完成布局，Plan 创建边复制。两者共用指令选择与 ABI。样例中的 getint 返回值来自 a0，原生 Mixed 路径把它移到 t3。
5. Visit 生成 [Assembly](../src/backend/assembly.hpp) 序列，RunRiscv 运行机器优化，WriteAssembly 输出汇编。之后的汇编、链接、QEMU 执行由外部工具负责。

**边界**　后端接收项目支持的 Koopa 子集。前端导出的文本可以交回 Koopa，调试日志含阶段标题与统计，只用于阅读。手写带参 SSA 用 tests/ssa_codegen.cpp 驱动测试，不能直接当作 SysY 输入。
