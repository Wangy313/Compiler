  .text
  .globl main
main:
  addi sp, sp, -32
  li t0, 10
  sw t0, 0(sp)
  lw t0, 0(sp)
  sw t0, 8(sp)
  lw a0, 8(sp)
  li a1, 1
  add t0, a0, a1
  sw t0, 12(sp)
  lw t0, 12(sp)
  sw t0, 0(sp)
  lw t0, 0(sp)
  sw t0, 16(sp)
  lw a0, 16(sp)
  addi sp, sp, 32
  ret
