#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
for name in ${!SYSY_@}; do unset "$name"; done
make -s
dir=build/demo
mkdir -p "$dir"
qemu=$(command -v qemu-riscv32 || command -v qemu-riscv32-static || true)
lib=${CDE_LIBRARY_PATH:-/opt/lib}/riscv32/libsysy.a
can_run=no
if [[ -n "$qemu" && -f "$lib" ]] && command -v llvm-mc >/dev/null && command -v ld.lld >/dev/null; then
    can_run=yes
else
    echo "Skipping execution: need llvm-mc, ld.lld, RV32 QEMU and libsysy.a" >&2
fi
demo() {
    local name=$1 input=$2 expected=$3 base="$dir/$1" src="examples/$1.c"
    echo "=== $name ==="
    ./build/compiler "$src" --emit-ir -o "$base.koopa"
    ./build/compiler "$src" -S -O0 -o "$base.base.s"
    SYSY_DUMP_SSA_COPIES=1 ./build/compiler "$src" -S -O2 --mem2reg --native-ssa \
      --verify-ir --dump-ir --dump-passes --stats -o "$base.native.s" 2>"$base.log" ||
      { cat "$base.log" >&2; return 1; }
    if [[ $name == cfg_test ]]; then
        cat "$base.koopa"
        sed -n '/^\[DumpIR\] after Mem2Reg/,/^}/p' "$base.log"
        cat "$base.base.s" "$base.native.s"
    fi
    for asm in "$base.base.s" "$base.native.s"; do
        awk '/^[[:space:]]+[a-z]/{n++}END{print FILENAME, n, "assembly instructions (including pseudos)"}' "$asm"
        if [[ $can_run == yes ]]; then
            llvm-mc -triple=riscv32 -mattr=+m -filetype=obj "$asm" -o "$asm.o"
            ld.lld -m elf32lriscv "$asm.o" "$lib" -o "$asm.elf"
            status=0
            timeout 10 "$qemu" "$asm.elf" <<<"$input" >"$asm.stdout" || status=$?
            [[ $status == "$expected" && ! -s "$asm.stdout" ]] ||
                { echo "$asm: expected $expected and empty stdout, got $status" >&2; return 1; }
            echo "QEMU OK ($status)"
        fi
    done
}
demo leaf_zero '' 10
demo cfg_test 5 5
demo advanced '3 2 4' 12
demo lsra_pressure '1 2 3 4 5 6 7 8 9 10 11 12 13' 91
