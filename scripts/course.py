"""Use the course judge's own scanner, assembler, limits and output comparison."""
import os
from pathlib import Path
import runpy
import shlex
import shutil
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
modes = {"riscv": [], "perf": [], "mixed": ["USE_LSRA", "USE_MIXED_LSRA"],
         "stack": ["ENABLE_MEM2REG", "USE_LSRA", "USE_MIXED_LSRA"],
         "native": ["ENABLE_MEM2REG", "ENABLE_NATIVE_SSA", "USE_LSRA"],
         "native-mixed": ["ENABLE_MEM2REG", "ENABLE_NATIVE_SSA", "USE_LSRA", "USE_MIXED_LSRA"]}
mode = sys.argv[2]
if mode not in modes:
    sys.exit("COURSE_MODE must be one of " + ", ".join(modes))
tool = os.getenv("AUTOTEST") or shutil.which("autotest")
if not tool:
    sys.exit("Set AUTOTEST to the course autotest Python script")
for name in list(os.environ):
    if name.startswith("SYSY_"):
        del os.environ[name]
for name in modes[mode]:
    os.environ["SYSY_" + name] = "1"
judge = runpy.run_path(tool)
directory = os.getenv("COURSE_CASES", str(Path(tool).parent / "testcases"))
cases = list(judge["scan_test_cases"](directory))
if not cases:
    sys.exit("No course cases under " + directory)
kind = judge["TestMode"].RISCV if mode == "riscv" else judge["TestMode"].PERF
failed = 0
for case in cases:
    with tempfile.TemporaryDirectory(dir=exe.parent) as work:
        compiler = judge["CompilerInfo"](work, shlex.quote(str(exe)), False)
        result = judge["run_test"](kind, compiler, case)
        print(mode, case.name, result.status.name, flush=True)
        if result.status.name != "PASSED":
            print(result, file=sys.stderr)
            failed += 1
print(f"{len(cases)-failed}/{len(cases)} passed")
sys.exit(int(bool(failed)))
