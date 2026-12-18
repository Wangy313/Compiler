"""Production Mem2Reg switches. Add --run to check stdout and exit status on QEMU."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from advanced import MODES, execute


PASSES = {
    "CONST_PROP": "ConstProp", "SIMPLIFY_CFG": "SimplifyCFG", "DCE": "DCE",
    "INLINE": "Inline", "UNROLL": "Unroll", "INDVAR": "IndVar", "LICM": "LICM",
    "PEEPHOLE": "Peephole", "SCHEDULE": "Schedule",
}
PROGRAM = """
int main() {
    int n = getint(), x = getint(), y = getint();
    while (n > 0) {
        int t = x;
        x = y;
        y = t;
        n = n - 1;
        if (n % 2 == 0) continue;
        putint(x);
    }
    putch(10);
    return x + 2 * y;
}
"""


def test(args, directory):
    src, dst = directory / "test.c", directory / "out.s"
    src.write_text(PROGRAM)
    clean = {k: v for k, v in os.environ.items() if not k.startswith("SYSY_")}

    def compile_case(mode="-perf", switches=(), enable=None, debug=False):
        env = dict(clean)
        env.update({"SYSY_" + k: "1" for k in switches})
        if enable is not None:
            env["SYSY_ENABLE_MEM2REG"] = enable
        if debug:
            env.update(SYSY_DUMP_PASSES="1", SYSY_DUMP_IR="1",
                       SYSY_VERIFY_IR="1", SYSY_DUMP_MEM2REG_STATS="1")
        p = subprocess.run([args.compiler, mode, src, "-o", dst], env=env, check=True,
                           text=True, capture_output=True, timeout=60)
        out = dst.read_text()
        assert "[Mem2RegStats]" not in p.stdout and "[Pass]" not in out
        return out, p.stderr

    for mode in ("-koopa", "-riscv"):
        plain, _ = compile_case(mode)
        enabled, log = compile_case(mode, enable="1", debug=True)
        assert enabled == plain and "[Pass] @main Mem2Reg" not in log
        if mode == "-riscv":
            assert 'executed=0 changed=0 reason="Requires -perf"' in log

    for flags in MODES:
        plain, off = compile_case(switches=flags, debug=True)
        assert 'executed=0 changed=0 reason="Mem2Reg disabled"' in off
        disabled = (*flags, "DISABLE_PASSES")
        expected, _ = compile_case(switches=disabled)
        actual, log = compile_case(switches=disabled, enable="1", debug=True)
        assert actual == expected and 'executed=0 changed=0 reason="Passes disabled"' in log
        assert "[Pass] @main Mem2Reg" not in log
        baseline, _ = compile_case(switches=flags, enable="1")
        assert baseline != plain
        for value in ("0", "", "1"):
            out, log = compile_case(switches=flags, enable=value, debug=True)
            assert out == baseline
            assert log.count("[DumpIR]") == 3
            assert log.count("[Pass] @main Mem2Reg changed") == 1
            assert log.count("[Pass] @main LowerBlockArguments changed") == 1
            assert log.count("[Mem2RegStats] @main executed=1 changed=1") == 1
            assert "final_block_params=0 final_edge_args=0" in log
            stages = ["[DumpIR] before Mem2Reg", "[Pass] @main Mem2Reg",
                      "[DumpIR] after Mem2Reg", "[Pass] @main LowerBlockArguments",
                      "[DumpIR] after LowerBlockArguments", "[Pass] RISC-V Peephole",
                      "[Pass] RISC-V Schedule"]
            indices = [log.index(stage) for stage in stages]
            assert indices == sorted(indices)
            assert log.rfind("[Pass] @main DCE") < indices[0]
            assert log.rfind("[Pass] @main LICM") < indices[0]
        for switch in [*PASSES, "DIVREM", "ISEL"]:
            out, log = compile_case(switches=(*flags, "DISABLE_" + switch), enable="1",
                                    debug=True)
            if switch in PASSES:
                assert " " + PASSES[switch] + " skipped" in log
            assert log.count("[Pass] @main LowerBlockArguments ") == 1
            assert "final_block_params=0 final_edge_args=0" in log
            if args.run:
                execute(dst, "4 3 7\n", "77\n", 17)
                execute(dst, "0 3 7\n", "\n", 17)

    # Calls keep many independent values live at once. Exercise the actual
    # frontend and stack layout for both ordinary and mixed linear scan.
    source = "".join(f"int a{i}=getint();" for i in range(32))
    total = "+".join(f"a{i}" for i in range(32))
    src.write_text("int main(){" + source + "return (" + total + ")%127;}")
    for flags in MODES:
        diagnostics = (*flags, "DUMP_LSRA") if flags else flags
        asm, log = compile_case(switches=diagnostics, enable="1", debug=True)
        assert asm == compile_case(switches=flags, enable="1")[0]
        if flags:
            assert "Spilled intervals:" in log and "Spilled intervals: 0\n" not in log
        if args.run:
            execute(dst, " ".join(map(str, range(32))) + "\n", "", sum(range(32)) % 127)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("compiler")
    parser.add_argument("--run", action="store_true")
    with tempfile.TemporaryDirectory() as temp:
        test(parser.parse_args(), Path(temp))
    print("Production Mem2Reg switch tests passed")
