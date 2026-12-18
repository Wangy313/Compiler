# v1.0.0 发布清单

## 提交范围

- 生产源码为 src/ 五个模块和 main.cpp，构建入口为 Makefile。保留 .gitignore、README.md、CHANGELOG.md。
- tests/ 包含共享头文件、专项程序、实验驱动与 Python 对照测试。scripts/ 是演示、课程回归和本地 CI。docs/ 是发布文档与 V5.9 的静态汇总，doc/ 保留历史分配器笔记。
- examples/ 保留现有源文件。演示复用 leaf_zero.c、cfg_test.c、advanced.c、lsra_pressure.c。历史 IR 和汇编已被跟踪，.gitignore 不会取消跟踪。可用下列命令逐份检查分版本示例，尤其是 regAllocate_v*、lsra_pressure_v*、branch_opt_v* 与 cross_call_v*。建议只在确认不影响历史文档引用后另行归档，本阶段没有移除。

```bash
git ls-files 'examples/*.s' 'examples/*.koopa'
```

## 发布前人工确认

1. 建议从不带 build 的源码副本运行 make -j8、make test 和 bash scripts/demo.sh。只有实际出现 QEMU OK 才表明执行验证已运行。避免打包 build、试验日志、本地工具链、课程隐藏用例、个人配置和 .git。
2. 本地源码树未见独立 LICENSE。Makefile 保留 universal-makefile 原链接及 MaxXing 修改说明。核对 PKU 课程模板来源、上游许可与课程公开约定后再公开。libkoopa、课程运行库与外部用例由使用者单独提供，不随源码分发。没有替第三方声明许可。
3. 检查差异及暂存文件。仓库含此前尚未提交的编译器实现，以下命令用于准备完整版本，执行前确认要一起发布的内容。不要只提交新文档而遗漏未跟踪的后端、分析和测试源码。

```bash
git status --short --untracked-files=all
git diff --check
git add -- .gitignore Makefile README.md CHANGELOG.md src tests scripts docs doc examples
git diff --cached --stat
git diff --cached --check
git diff --cached
```

人工确认暂存区、作者信息、公开范围和版本号后再考虑执行以下命令。

```bash
git commit -m "Prepare SysY optimizing compiler v1.0.0"
git tag -a v1.0.0 -m "SysY optimizing compiler v1.0.0"
```

建议发布说明区分 V5.9 历史结果和本次工程验收。GitHub Actions、Docker 内构建及其他平台的可用性需要单独验证。
