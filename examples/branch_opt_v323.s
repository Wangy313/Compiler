  .text
  .globl main
main:
  addi sp, sp, -32
  sw ra, 8(sp)
  sw s0, 12(sp)
  sw s1, 16(sp)
.Lmain_entry:
  call getint
  mv s0, a0
  addi t1, sp, 0
  sw s0, 0(t1)
  li t0, 0
  addi t1, sp, 4
  sw t0, 0(t1)
  addi t1, sp, 0
  lw s0, 0(t1)
  li a1, 0
  slt s0, a1, s0
  mv t0, s0
  bnez t0, .Lmain_then_0
  j .Lmain_else_0
.Lmain_then_0:
  j .Lmain_while_entry_1
.Lmain_else_0:
  li a0, 0
  li a1, 1
  sub s0, a0, a1
  addi t1, sp, 4
  sw s0, 0(t1)
  j .Lmain_end_0
.Lmain_while_entry_1:
  addi t1, sp, 0
  lw s0, 0(t1)
  li a1, 0
  slt s0, a1, s0
  mv t0, s0
  bnez t0, .Lmain_while_body_1
  j .Lmain_while_end_1
.Lmain_end_0:
  addi t1, sp, 4
  lw s0, 0(t1)
  mv a0, s0
  lw s0, 12(sp)
  lw s1, 16(sp)
  lw ra, 8(sp)
  addi sp, sp, 32
  ret
.Lmain_while_body_1:
  addi t1, sp, 4
  lw s0, 0(t1)
  addi t1, sp, 0
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 4
  sw s0, 0(t1)
  addi t1, sp, 0
  lw s0, 0(t1)
  li a1, 1
  sub s0, s0, a1
  addi t1, sp, 0
  sw s0, 0(t1)
  j .Lmain_while_entry_1
.Lmain_while_end_1:
  j .Lmain_end_0
