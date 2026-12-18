"""Run with the compiler and the tests/ssa_codegen.cpp executable on the course toolchain."""
import argparse
import os
from pathlib import Path
import random
import re
import subprocess
import tempfile

from advanced import execute


CLEAN = {k: v for k, v in os.environ.items() if not k.startswith("SYSY_")}
ORDINARY = {"SYSY_USE_LSRA": "1"}
MIXED = dict(ORDINARY, SYSY_USE_MIXED_LSRA="1")
DEBUG = dict(SYSY_DUMP_SSA_COPIES="1", SYSY_DUMP_STACK="1", SYSY_DUMP_LSRA="1",
             SYSY_DUMP_MEM2REG_STATS="1", SYSY_VERIFY_IR="1", SYSY_DUMP_PASSES="1")
MACHINE = [{}, {"SYSY_DISABLE_PEEPHOLE": "1"}, {"SYSY_DISABLE_SCHEDULE": "1"},
           {"SYSY_DISABLE_PEEPHOLE": "1", "SYSY_DISABLE_SCHEDULE": "1"}]


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def run(cmd, flags):
    p = subprocess.run(cmd, env={**CLEAN, **flags}, capture_output=True, text=True, timeout=90)
    require(p.returncode == 0, p.stderr[-3000:])
    return p.stdout, p.stderr


def production(args, root):
    # Recursion, >8 arguments, two backedges, nested loops, global updates and I/O.
    src = root / "input.c"
    src.write_text("""
int state;
int step(int a,int b,int c,int d,int e,int f,int g,int h,int i,int j) {
  state=state+i+j;
  if (a==0) return b;
  return step(a-1,b+1,c,d,e,f,g,h,i,j);
}
int main() {
  int n=getint(), x=2, y=3, z=5;
  while(n>0) {
    int i=0;
    while(i<2) {
      int t=x;
      x=y; y=z; z=t;
      i=i+1;
    }
    n=n-1;
    if(n%2==0) continue;
    x=step(1,x,2,3,4,5,6,7,y,z);
    putint(x); putch(32);
  }
  putint(state); putch(10);
  return x+2*y+3*z+state;
}
""")
    dst = root / "test.s"

    def compile_case(env, mode="-perf"):
        stdout, log = run([args.compiler, mode, src, "-o", dst], env)
        asm = dst.read_text()
        require("[SSA" not in stdout + asm and "[NativeSSA]" not in stdout + asm, "debug stream")
        return asm, log

    def reference(n):
        x, y, z, state, text = 2, 3, 5, 0, ""
        for i in reversed(range(n)):
            x, y, z = z, x, y
            if i % 2:
                state += 2 * (y + z)
                x += 1
                text += f"{x} "
        return text + f"{state}\n", (x + 2*y + 3*z + state) % 256

    flags = dict(SYSY_ENABLE_MEM2REG="1", SYSY_ENABLE_NATIVE_SSA="1")
    for mode in ["-riscv", "-koopa"]:
        require(compile_case({}, mode)[0] == compile_case(flags, mode)[0], "non-perf changed")
    for pool in [ORDINARY, MIXED]:
        disabled = dict(pool, SYSY_DISABLE_PASSES="1")
        require(compile_case(disabled)[0] == compile_case({**disabled, **flags})[0], "priority")
        for env in [pool, dict(pool, SYSY_ENABLE_MEM2REG="1"),
                    *[{**pool, **flags, **switch} for switch in MACHINE]]:
            asm, _ = compile_case(env)
            native = "SYSY_ENABLE_NATIVE_SSA" in env
            for value in (["", "0", "1"] if native else ["1"]):
                debug = {**env, **DEBUG}
                if native:
                    debug["SYSY_ENABLE_NATIVE_SSA"] = value
                again, log = compile_case(debug)
                require(asm == again, "unstable assembly")
                require(("[NativeSSA]" in log) == native, "wrong path")
                if native:
                    require("LowerBlockArguments" not in log and "fallback=1" not in log, "fallback")
                    require("no_join=0" in log and "phi_slots=0" in log, "no promotion")
            for n in [0, 1, 5, 12]:
                execute(dst, str(n) + "\n", *reference(n))


def random_function(rng, idx, width):
    # The two incoming loop permutations force simultaneous reads of the old state.
    names = [f"%x{i}" for i in range(width)]
    initial = [str(rng.randint(1, 300)) for _ in names]
    left = names[1:] + names[:1]
    right = names.copy()
    rng.shuffle(right)
    if idx % 2:
        right[rng.randrange(width)] = "%r"
    if idx % 3 == 0:
        right[rng.randrange(width)] = "%before"
    join = ", ".join
    text = f"""
fun @case{idx}(): i32 {{
%e:
  jump %head({rng.randint(3, 8)}, {join(initial)})
%head(%n: i32, {join(x + ': i32' for x in names)}):
  br %n, %body, %exit
%body:
  %before = add %x0, %x1
  %r = call @touch(%before)
  %next = sub %n, 1
  %odd = and %n, 1
  br %odd, %head(%next, {join(left)}), %alt
%alt:
  jump %head(%next, {join(right)})
%exit:
"""
    acc = "0"
    for i, x in enumerate(names):
        text += f"  %v{i} = mul {acc}, 31\n  %s{i} = add %v{i}, {x}\n"
        acc = f"%s{i}"
    return text + f"  ret {acc}\n}}\n"


def module(rng, start, count):
    text = """
decl @putint(i32)
decl @putch(i32)
global @g = alloc i32, 0
fun @touch(@x: i32): i32 {
%e:
  %v = load @g
  %sum = add %v, @x
  store %sum, @g
  call @putint(%sum)
  call @putch(32)
  ret %sum
}
"""
    body = "fun @main(): i32 {\n%e:\n"
    for i in range(start, start + count):
        text += random_function(rng, i, rng.choice([2, 3, 4, 6, 12, 19, 24]))
        body += f"  %r{i} = call @case{i}()\n  call @putint(%r{i})\n  call @putch(10)\n"
    return text + body + "  %last = load @g\n  call @putint(%last)\n  ret %last\n}\n"


def pressure():
    # All ordinary temporaries and all parameters must survive the same call.
    # The local array places both classes of spills beyond the 12-bit offset.
    n = 26
    join = ", ".join
    temp = [f"%v{i}" for i in range(n)]
    params = [f"%p{i}" for i in range(n)]
    body = """decl @putint(i32)
fun @main(): i32 {
%e:
  %pad = alloc [i32, 1200]
"""
    for i, v in enumerate(temp):
        body += f"  {v} = add {i}, 100\n"
    body += f"  jump %loop(3, {join(map(str, range(n)))})\n"
    body += f"%loop(%n: i32, {join(p + ': i32' for p in params)}):\n"
    body += "  call @putint(%n)\n  %dec = sub %n, 1\n"
    body += f"  br %dec, %loop(%dec, {join(params[1:]+params[:1])}), %end\n%end:\n"
    acc = "0"
    for i, v in enumerate(params + temp):
        body += f"  %m{i} = mul {acc}, 7\n  %a{i} = add %m{i}, {v}\n"
        acc = f"%a{i}"
    result = 0
    for x in [*range(2, n), 0, 1, *range(100, 100+n)]:
        result = (result * 7 + x) % (2**32)
    signed = result if result < 2**31 else result - 2**32
    return body + f"  call @putint({acc})\n  ret {acc}\n}}", "321" + str(signed), result % 256


def pointers():
    params = ", ".join(f"%p{i}: *i32" for i in range(20))
    return f"""
global @g = alloc i32, 41
fun @read_word(@q: *i32): i32 {{
%e:
  %ptr = getptr @q, 0
  %n = load %ptr
  ret %n
}}
fun @main(): i32 {{
%e:
  %pad = alloc [i32, 1024]
  %a = alloc [i32, 2]
  %s = alloc i32
  store 5, %s
  jump %merge({', '.join(['@g', '%s'] * 10)}, %a)
%merge({params}, %arr: *[i32, 2]):
  %ptr = getelemptr %arr, 1
  store 17, %ptr
  %u = call @read_word(%p18)
  %v = load %p19
  store %v, %p0
  %w = load %ptr
  %r = add %u, %v
  %z = add %r, %w
  %gval = load @g
  %ans = add %z, %gval
  ret %ans
}}
"""


def direct(args, root):
    ir, asm = root / "input.koopa", root / "direct.s"

    def emit(kind, pool, switch):
        text, log = run([args.driver, kind, ir], {**pool, **switch, **DEBUG})
        asm.write_text(text)
        return log

    fixtures = [
        ("""decl @getint(): i32
fun @main(): i32 {
%e: %c = call @getint()
  br %c, %yes(7, %c), %no(9, 5)
%yes(%a: i32, %b: i32): jump %end(%b, %a)
%no(%d: i32, %f: i32): jump %end(%d, %f)
%end(%x: i32, %y: i32):
  %r = sub %x, %y
  ret %r
}""", [("0\n", "", 4), ("17\n", "", 10)]),
        ("fun @main(): i32 { %e: br 0, %done, %done %done: ret 42 }", [("", "", 42)]),
        ("""fun @main(): i32 {
%e: jump %loop(1, 2, 0)
%loop(%x: i32, %y: i32, %z: i32):
  br %x, %loop(%y, %z, %x), %done
%done: ret %y
}""", [("", "", 1)]),
        ("""fun @main(): i32 {
%e: jump %loop(1, 0)
%loop(%x: i32, %y: i32): br %x, %loop(%y, %x), %done
%done: ret %y
}""", [("", "", 1)])]
    big, out, status = pressure()
    for pool in [ORDINARY, MIXED]:
        for switch in MACHINE:
            for text, runs in fixtures:
                ir.write_text(text)
                for kind in ("stack", "native"):
                    emit(kind, pool, switch)
                    for inputs, output, code in runs:
                        execute(asm, inputs, output, code)
            ir.write_text(big)
            for kind in ("stack", "native"):
                log = emit(kind, pool, switch)
                if kind == "native":
                    params = int(re.search(r"param_spills=(\d+)", log)[1])
                    total = int(re.search(r"Spilled intervals: (\d+)", log)[1])
                    require(total > params >= 2, "expected both ordinary and parameter spills")
                    require("Frame size: " in log and "(t2)" in asm.read_text(), "large frame")
                    if not switch:
                        print(next(s for s in log.splitlines() if s.startswith("[NativeSSA]")),
                              "total_spills", total, flush=True)
                execute(asm, "", out, status)
            ir.write_text(pointers())
            log = emit("native", pool, switch)
            require(int(re.findall(r"param_spills=(\d+)", log)[-1]) > 0, "pointer spills")
            execute(asm, "", "", 68)

    rng = random.Random(0x5902)
    for start in range(0, args.random, 20):
        ir.write_text(module(rng, start, min(20, args.random - start)))
        reference = subprocess.run([args.driver, "interpret", ir], env=CLEAN, text=True,
                                   capture_output=True, timeout=60)
        require(not reference.stderr and reference.returncode >= 0, reference.stderr)
        for pool in [ORDINARY, MIXED]:
            for kind in ("stack", "native"):
                emit(kind, pool, {})
                execute(asm, "", reference.stdout, reference.returncode)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("compiler")
    parser.add_argument("driver")
    parser.add_argument("--random", type=int, default=1000)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as name:
        production(args, Path(name))
        direct(args, Path(name))
    print("Native SSA QEMU tests passed. Random SSA functions", args.random, "seed 0x5902")
