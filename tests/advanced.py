"""第六阶段回归测试。传入 --run 时还会汇编、链接并在 QEMU 下验证结果。"""
import argparse
import os
import random
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MODES = [(), ("USE_LSRA",), ("USE_LSRA", "USE_MIXED_LSRA")]
SWITCHES = ["INLINE", "UNROLL", "INDVAR", "LICM", "SCHEDULE", "DIVREM"]


def compile_case(compiler, src, dst, flags):
    env = {k: v for k, v in os.environ.items() if not k.startswith("SYSY_")}
    env.update({"SYSY_" + k: "1" for k in (*flags, "DUMP_PASSES")})
    proc = subprocess.run([compiler, "-perf", src, "-o", dst], check=True, env=env,
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, timeout=30)
    return dst.read_text(), proc.stderr


def execute(asm, inputs, expected, status):
    obj = asm.with_suffix(".o")
    elf = asm.with_suffix(".elf")
    runtime = Path(os.environ["CDE_LIBRARY_PATH"]) / "riscv32/libsysy.a"
    subprocess.run(["llvm-mc", "-triple=riscv32", "-mattr=+m", "-filetype=obj",
                    asm, "-o", obj], check=True)
    subprocess.run(["ld.lld", "-m", "elf32lriscv", obj, runtime, "-o", elf], check=True)
    qemu = shutil.which("qemu-riscv32") or "qemu-riscv32-static"
    p = subprocess.run([qemu, elf], input=inputs, capture_output=True, text=True, timeout=10)
    assert p.returncode == status and p.stdout == expected, (p.returncode, p.stdout[:100], p.stderr)


def arithmetic():
    rng = random.Random(117)
    values = [-2147483648, -2147483647, 2147483647, 0, 1, -1, 2, -2, 3, -3, 37, -37, 1024, -1024]
    values += [rng.randrange(-2147483648, 2147483648) for _ in range(50)]
    divisors = [-2147483648]
    for n in (1, 2, 3, 4, 5, 7, 8, 10, 11, 19, 31, 32, 33, 63, 64, 65, 255, 256, 257,
              1023, 1024, 1025, 65535, 65536, 65537, 2**30-1, 2**30, 2**30+1, 2147483647):
        divisors.extend((n, -n))
    divisors += [rng.randint(1, 2147483647) for _ in range(21)]
    source = f"int main(){{int i=0;while(i<{len(values)}){{int x=getint();"
    for d in divisors:
        literal = "-2147483647-1" if d == -2147483648 else str(d)
        source += f"putint(x/({literal}));putch(32);putint(x%({literal}));putch(10);"
    source += "i=i+1;}return 0;}"
    expected = []
    for x in values:
        for d in divisors:
            q = (abs(x) // abs(d)) * (-1 if (x < 0) != (d < 0) else 1)
            # RV32 的 INT_MIN / -1 返回 INT_MIN，余数仍然为零。
            expected.append(f"{-2147483648 if q == 2147483648 else q} {x-q*d}\n")
    return source, "\n".join(map(str, values)) + "\n", "".join(expected)


def test(directory, args):
    dst = directory / "out.s"
    src = ROOT / "examples/advanced.c"
    asm, log = compile_case(args.compiler, src, dst, MODES[-1])
    for name in ("Inline", "Unroll", "IndVar", "LICM"):
        assert f"@main {name} changed" in log, log
    assert "RISC-V Schedule changed" in log
    assert "call adjust" not in asm and "  mulh " in asm and "  srai " in asm
    for flag in SWITCHES:
        other, _ = compile_case(args.compiler, src, dst, (*MODES[-1], "DISABLE_" + flag))
        assert other != asm, flag
        if args.run:
            execute(dst, "5 4 3\n", "", 16)  # sum = 133

    cases = [
        (src.read_text(), "5 4 3\n", "", 16),
        (src.read_text(), "0 4 3\n", "", 3),
        ("int main(){int i=0;while(i<3){putint(i);i=i+1;}"
         "int j=7;while(j>=1){putint(j);j=j-2;}return 0;}", "", "0127531", 0),
        ("int id(int x){return x;} int f(int x,int y){int t=x;x=y;y=t;return 10*x+y;}"
         "int main(){int a=getint();return id(id(f(id(a),id(a+1))));}", "5\n", "", 65),
        ("int f(int x){if(x==0)return 1;return f(x-1)*x;}int main(){return f(getint());}",
         "5\n", "", 120),
        ("int main(){int n=getint(),a=getint(),b=getint(),i=11,s=0;"
         "while(i>n){s=s+i*(-3)+a*b;i=i-2;}return s;}", "5 4 3\n", "", 211),
        (*arithmetic(), 0),
    ]
    case = directory / "case.c"
    for source, inputs, expected, status in cases:
        case.write_text(source)
        for mode in MODES:
            asm, _ = compile_case(args.compiler, case, dst, mode)
            if "x/(" in source:
                assert "  div " not in asm and "  rem " not in asm
            if args.run:
                execute(dst, inputs, expected, status)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("compiler", type=Path, nargs="?", default=ROOT / "build/compiler")
    parser.add_argument("--run", action="store_true")
    with tempfile.TemporaryDirectory() as tmp:
        test(Path(tmp), parser.parse_args())
    print("Advanced optimization tests passed")
