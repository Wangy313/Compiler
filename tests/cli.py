"""Compare CLI aliases byte for byte, including the environment contract."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

clean = {k: v for k, v in os.environ.items() if not k.startswith("SYSY_")}
exe = Path(sys.argv[1]).resolve()
src = Path("examples/cfg_test.c")


def run(*args, fail=False, **flags):
    env = dict(clean, **{"SYSY_" + k: v for k, v in flags.items()})
    p = subprocess.run([exe, *args], capture_output=True, env=env, timeout=20)
    if (p.returncode != 0) != fail or (fail and not p.stderr):
        raise RuntimeError((args, p.returncode, p.stderr))
    return p


def compile_case(*args, **flags):
    dst.unlink(missing_ok=True)
    p = run(*args, src, "-o", dst, **flags)
    if not dst.stat().st_size:
        raise RuntimeError(args)
    return dst.read_bytes(), p.stderr


with tempfile.TemporaryDirectory() as tmp:
    dst = Path(tmp) / "out"
    assert b"Usage" in run("--help").stdout
    assert b"v1.0.0" in run("--version").stdout
    mixed = dict(USE_LSRA="", USE_MIXED_LSRA="0")
    assert compile_case("-koopa") == compile_case("--emit-ir")
    assert compile_case("-riscv") == compile_case("-S", "-O0") == compile_case("-S")
    assert compile_case("-perf") == compile_case("-S", "-O1", **mixed)
    for extra, flags in [([], {}), (["--mem2reg"], {"ENABLE_MEM2REG": "0"}),
                         (["--mem2reg", "--native-ssa"],
                          {"ENABLE_MEM2REG": "", "ENABLE_NATIVE_SSA": "1"})]:
        old, _ = compile_case("-perf", **mixed, **flags)
        asm, log = compile_case("-S", "-O2", *extra, "--dump-passes", "--dump-ir",
                                "--verify-ir", "--stats")
        assert old == asm and b"[Pass]" in log and b"Frame size:" in log
    assert compile_case("-S", "-O2", "--native-ssa", DISABLE_PASSES="0") == compile_case(
        "-perf", DISABLE_PASSES="", **mixed)
    for args in [[], ["-S"], ["-S", src, "-o"], ["-S", src, "-o", tmp],
                 ["-S", src, "-o", Path(tmp) / "link"]]:
        if args and args[-1] == Path(tmp) / "link":
            args[-1].symlink_to(src.resolve())
        run(*args, fail=True)
    for args in [["-S", "--bad"], ["-S", "-O3"], ["-S", "-perf"], ["-S", "-O2", "--native-ssa"],
                 ["-S", "-O1", "--native-ssa", "--mem2reg"], ["-riscv", src]]:
        run(*args, src, "-o", dst, fail=True)
    run("-S", dst.parent / "missing", "-o", dst, fail=True)
print("CLI tests passed")
