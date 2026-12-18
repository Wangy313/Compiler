"""Run the standalone V5.6 driver with the course autotest tools on PATH.

Usage: python3 tests/ssa_lowering_e2e.py COMPILER DRIVER AUTOTEST CASES OUT [JOBS]
OUT must be new. Each attempt keeps its own outputs; extra time never counts
as a standard pass. The baseline is for static measurements and comparison
with the separately judged production assembly.
"""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor


def main(compiler, driver, autotest, cases_dir, output, jobs="4"):
    tools = runpy.run_path(autotest)
    cases = tools["scan_test_cases"](cases_dir)
    check = tools["run_output"]
    mode = tools["TestMode"].PERF
    flags = {"perf": {}, "lsra": {"SYSY_USE_LSRA": "1"},
             "mixed": {"SYSY_USE_LSRA": "1", "SYSY_USE_MIXED_LSRA": "1"}}
    clean = {k: v for k, v in os.environ.items() if not k.startswith("SYSY_")}
    root = Path(output).resolve()
    root.mkdir(parents=True)

    def attempt(key, case, stage):
        path = root / stage / key / case.name
        path.mkdir(parents=True)
        env = dict(clean, SYSY_DUMP_STACK="1", **flags[key])
        if key != "perf":
            env["SYSY_DUMP_LSRA"] = "1"
        start = time.monotonic()
        exe = str(path / "app")

        def compile_step(args, log):
            with (path / log).open("wb") as err:
                subprocess.run(args, env=env, timeout=tools["COMP_TIMEOUT_SEC"],
                               stdout=subprocess.DEVNULL, stderr=err, check=True)

        try:
            ir = path / "in.koopa"
            asm = path / "lowered.S"
            compile_step([compiler, "-koopa", case.source_file, "-o", ir], "frontend.log")
            compile_step([compiler, "-perf", case.source_file, "-o", path / "baseline.S"],
                         "baseline.log")
            compile_step([driver, "asm", ir, path], "after.log")
            result = tools["asm_riscv"](str(asm), str(path / "app.o"), exe)
            if result is None:
                result = check(mode, case, exe)
            status = result.status.name
            if status != "PASSED":
                (path / "error.log").write_text(str(result)[:3000])
        except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as error:
            status = "COMPILE_TIMEOUT" if isinstance(error, subprocess.TimeoutExpired) else "COMPILE_ERROR"
            (path / "error.log").write_text(str(error))
        print(stage, key, case.name, status, f"{time.monotonic()-start:.3f}", sep="\t", flush=True)
        return status

    with ThreadPoolExecutor(max_workers=int(jobs)) as pool:
        runs = [(key, c, pool.submit(attempt, key, c, "first"))
                for c in sorted(cases, key=lambda c: (not c.name.startswith("perf/"), c.name))
                for key in flags]
        failed = [(k, c) for k, c, job in runs if job.result() != "PASSED"]
    again = [(k, c, attempt(k, c, "retry")) for k, c in failed]
    # run_output belongs to an isolated runpy namespace in this test process.
    seconds = 2 * tools["RUN_TIMEOUT_SEC"]
    check.__globals__["RUN_TIMEOUT_SEC"] = seconds
    for k, c, status in again:
        if status == "RUN_TIME_EXCEEDED":
            start = time.monotonic()
            result = check(mode, c, str(root / "retry" / k / c.name / "app"))
            print(f"extra_{seconds}s", k, c.name, result.status.name,
                  f"{time.monotonic()-start:.3f}", sep="\t", flush=True)
    return int(any(s != "PASSED" for _, _, s in again))


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
