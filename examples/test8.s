  .data
  .globl g
  .p2align 2
g:
  .word 10
  .text
  .globl main
main:
  addi sp, sp, -32
  sw ra, 16(sp)
.Lmain_entry:
  li t0, 20
  sw t0, 0(sp)
  lw t0, 0(sp)
  sw t0, 4(sp)
  lw a0, 4(sp)
  li a1, 5
  add t0, a0, a1
  sw t0, 8(sp)
  lw t0, 8(sp)
  sw t0, 0(sp)
  lw t0, 0(sp)
  sw t0, 12(sp)
  lw a0, 12(sp)
  lw ra, 16(sp)
  addi sp, sp, 32
  ret
