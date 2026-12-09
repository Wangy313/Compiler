  .text
  .globl main
main:
  addi sp, sp, -64
.Lmain_entry:
  li t0, 0
  sw t0, 0(sp)
  li t0, 0
  sw t0, 4(sp)
  j .Lmain_while_entry_0
.Lmain_while_entry_0:
  lw t0, 0(sp)
  sw t0, 8(sp)
  lw a0, 8(sp)
  li a1, 10
  slt t0, a0, a1
  sw t0, 12(sp)
  lw t0, 12(sp)
  bnez t0, .Lmain_while_body_0
  j .Lmain_while_end_0
.Lmain_while_body_0:
  lw t0, 0(sp)
  sw t0, 16(sp)
  lw a0, 16(sp)
  li a1, 1
  add t0, a0, a1
  sw t0, 20(sp)
  lw t0, 20(sp)
  sw t0, 0(sp)
  lw t0, 0(sp)
  sw t0, 24(sp)
  lw a0, 24(sp)
  li a1, 3
  xor t0, a0, a1
  seqz t0, t0
  sw t0, 28(sp)
  lw t0, 28(sp)
  bnez t0, .Lmain_then_1
  j .Lmain_end_1
.Lmain_while_end_0:
  lw t0, 4(sp)
  sw t0, 32(sp)
  lw a0, 32(sp)
  addi sp, sp, 64
  ret
.Lmain_then_1:
  j .Lmain_while_entry_0
.Lmain_end_1:
  lw t0, 0(sp)
  sw t0, 36(sp)
  lw a0, 36(sp)
  li a1, 7
  xor t0, a0, a1
  seqz t0, t0
  sw t0, 40(sp)
  lw t0, 40(sp)
  bnez t0, .Lmain_then_2
  j .Lmain_end_2
.Lmain_then_2:
  j .Lmain_while_end_0
.Lmain_end_2:
  lw t0, 4(sp)
  sw t0, 44(sp)
  lw t0, 0(sp)
  sw t0, 48(sp)
  lw a0, 44(sp)
  lw a1, 48(sp)
  add t0, a0, a1
  sw t0, 52(sp)
  lw t0, 52(sp)
  sw t0, 4(sp)
  j .Lmain_while_entry_0
