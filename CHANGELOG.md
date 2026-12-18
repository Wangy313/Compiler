# 版本记录

## v1.0.0 · 发布准备

- 整理 SysY 到 RV32IM 的编译流程，保留课程 CLI 和已有七个中端 Pass、两个机器 Pass 的顺序。
- 提供统一的 -S 优化等级、--emit-ir、版本、帮助和调试参数，补充文件错误与冲突参数诊断。
- 保留可选的 Mem2Reg、栈槽消解与原生 SSA。原生后端支持普通和混合 Linear Scan、边复制与真实溢出。
- 增加快速、完整、Sanitizer 测试入口和本地 CI，使用已有四个示例演示 IR、汇编和 QEMU 对照。
- 补充[源码阅读指南](docs/interview-guide.md)、[测试说明](docs/testing.md)与[发布清单](docs/release.md)。

本版本沿用 V5.9 的代码生成算法。Mem2Reg 和原生 SSA 仍需显式启用。
