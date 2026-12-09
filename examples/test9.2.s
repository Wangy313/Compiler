  .data
  .globl arr
  .p2align 2
arr:
  .word 1
  .word 2
  .word 3
  .word 4
  .word 5
  .word 0
  .word 0
  .word 0
  .word 6
  .word 0
  .word 0
  .word 0
  .word 7
  .word 8
  .word 0
  .word 0
  .word 0
  .word 0
  .word 0
  .word 0
  .word 0
  .word 0
  .word 0
  .word 0
  .text
  .globl main
main:
  addi sp, sp, -16
  sw ra, 0(sp)
.Lmain_entry:
  li a0, 0
  lw ra, 0(sp)
  addi sp, sp, 16
  ret
