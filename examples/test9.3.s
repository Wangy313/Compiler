  .text
  .globl f
f:
  addi sp, sp, -16
  sw ra, 12(sp)
  sw a0, 0(sp)
.Lf_entry:
  lw t0, 0(sp)
  li t1, 1
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 4(sp)
  lw t1, 4(sp)
  lw t0, 0(t1)
  sw t0, 8(sp)
  lw a0, 8(sp)
  lw ra, 12(sp)
  addi sp, sp, 16
  ret
  .globl main
main:
  addi sp, sp, -32
  sw ra, 24(sp)
.Lmain_entry:
  addi t0, sp, 0
  li t1, 0
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 8(sp)
  li t0, 1
  lw t1, 8(sp)
  sw t0, 0(t1)
  addi t0, sp, 0
  li t1, 1
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 12(sp)
  li t0, 2
  lw t1, 12(sp)
  sw t0, 0(t1)
  addi t0, sp, 0
  li t1, 0
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 16(sp)
  lw a0, 16(sp)
  call f
  sw a0, 20(sp)
  lw a0, 20(sp)
  lw ra, 24(sp)
  addi sp, sp, 32
  ret
