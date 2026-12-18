# 构建与验证

## 依赖和构建

Linux 下需要 GNU Make 4.3+（Bison 的成组输出）、Flex、Bison、C++17 编译器和本机 libkoopa，链接 pthread 与 dl。优先使用 clang++，缺失时回落到 g++，也可指定 CXX。自定义安装时 INC_DIR 指向包含 koopa.h 的目录，LIB_DIR 指向含 libkoopa.a 或可链接共享库的目录。共享库还需对动态加载器可见。

- make 或 make -j8 生成 build/compiler。make debug、make release 分别使用 build/debug 和 build/release，前者 -g -O0，后者 -O2。它们控制编译器自身构建，与 SysY 输入的 -O2 无关。
- 生产源只扫描 src。编译器和测试生成依赖文件用于头文件增量重建。更换编译器、系统、库或编译选项后，建议换 BUILD_DIR 或强制 make -B。make clean 删除整个指定构建目录，先移出需要保留的材料。
- 测试使用 Python 3.10+，不要用 Python 的 -O 禁用断言。命令从项目根目录运行，先清除无关 SYSY_ 环境变量。脚本使用临时目录，持久演示产物放在 build/demo。

## 入口

| 命令 | 范围及失败定位 |
|---|---|
| make -j4 test | Makefile 中 TEST_NAMES 的 17 个 C++ 可执行文件，另有 tests/cli.py 和 advanced.py 编译模式。首个失败停止，观察最后一个 TEST 名称或 Python 回溯 |
| make -j4 test-sanitize | 在 build/sanitize 下运行同一组测试，打开 ASan、UBSan、泄漏检查和错误即停，需要可用的 sanitizer 运行库 |
| bash scripts/ci.sh | 清理继承的 SYSY_ 开关，在 build/ci 中构建并跑快速组。可用 JOBS 指定并发 |
| bash scripts/demo.sh | 用四个现有示例导出 IR、汇编及计数。工具完整时运行八次并核对 stdout 与退出码，缺少工具会明确提示跳过 |
| make test-full COURSE_MODE=native-mixed | 快速组、advanced.py --run、mem2reg_e2e.py --run、native_ssa_e2e.py 和选定配置的课程集。外部工具缺失或测试失败返回非零 |

完整入口依赖 PKU 课程 Python autotest 脚本及其同版用例。设置 AUTOTEST 指向提供 scan_test_cases、CompilerInfo 和 run_test 的脚本（默认从 PATH 查找），COURSE_CASES 指向用例目录（默认脚本旁的 testcases）。可选单个子目录。课程工具要求 CDE_INCLUDE_PATH 和 CDE_LIBRARY_PATH、支持 RV32 的 clang、ld.lld、qemu-riscv32-static 和 CDE_LIBRARY_PATH/riscv32/libsysy.a。高级专项还需 llvm-mc。环境变量须导出给子进程。

[scripts/course.py](../scripts/course.py) 逐项调用原判题逻辑，打印失败项并汇总，空集失败。COURSE_MODE 可取 riscv、perf（默认）、mixed、stack（Mixed 加栈槽消解）、native（普通 LSRA）和 native-mixed。每次仅选一项。没有延时补测自动转正逻辑。

## 失败时先缩小范围

1. 运行 build/tests/dominance 对照集合参考算法，再看 verifier、promotion、mem2reg 的正反例和路径对照。
2. 运行 build/tests/parallel_copy。种子 0x5901 固定旧位置快照，对照 10000 组图的理想并行结果、顺序解释和四种机器优化组合，检查非目标位置。
3. 在完整工具环境运行下列命令。随机 SSA 固定种子 0x5902，按批比较解释器、栈槽路径和原生路径的可观察状态。--random 只控制随机函数数量，固定用例仍执行。

```bash
python3 -B tests/native_ssa_e2e.py build/compiler build/tests/ssa_codegen --random 20
```

## CI 边界

本次环境没有 Docker 客户端或守护进程套接字，工程中也没有锁定且已验证能在公开 runner 拉取的课程镜像或匹配的 libkoopa 安装流程。当前提供本地等价入口 scripts/ci.sh。未配置远程 Actions。后续确认镜像来源与版本后，可在 push 和 pull_request 上检出源码并执行此脚本，课程集留给手动验证。
