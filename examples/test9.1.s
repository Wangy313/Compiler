  .text
  .globl main
main:
  addi sp, sp, -48
  sw ra, 32(sp)
.Lmain_entry:
  addi t0, sp, 0
  li t1, 0
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 12(sp)
  li t0, 10
  lw t1, 12(sp)
  sw t0, 0(t1)
  addi t0, sp, 0
  li t1, 1
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 16(sp)
  li t0, 20
  lw t1, 16(sp)
  sw t0, 0(t1)
  addi t0, sp, 0
  li t1, 2
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 20(sp)
  li t0, 30
  lw t1, 20(sp)
  sw t0, 0(t1)
  addi t0, sp, 0
  li t1, 1
  li t2, 4
  mul t1, t1, t2
  add t0, t0, t1
  sw t0, 24(sp)
  lw t1, 24(sp)
  lw t0, 0(t1)
  sw t0, 28(sp)
  lw a0, 28(sp)
  lw ra, 32(sp)
  addi sp, sp, 48
  ret
