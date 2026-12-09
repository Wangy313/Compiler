  .text
  .globl main
main:
  addi sp, sp, -16
.Lmain_entry:
  li t0, 1
  sw t0, 0(sp)
  lw t0, 0(sp)
  sw t0, 4(sp)
  lw a0, 4(sp)
  li a1, 2
  xor t0, a0, a1
  seqz t0, t0
  sw t0, 8(sp)
  lw t0, 8(sp)
  bnez t0, .Lmain_then_0
  j .Lmain_else_0
.Lmain_then_0:
  li t0, 10
  sw t0, 0(sp)
  j .Lmain_end_0
.Lmain_else_0:
  li t0, 20
  sw t0, 0(sp)
  j .Lmain_end_0
.Lmain_end_0:
  lw t0, 0(sp)
  sw t0, 12(sp)
  lw a0, 12(sp)
  addi sp, sp, 16
  ret
