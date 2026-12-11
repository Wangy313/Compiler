  .text
  .globl main
main:
  addi sp, sp, -48
  sw ra, 36(sp)
.Lmain_entry:
  li t0, 0
  addi t1, sp, 0
  sw t0, 0(t1)
  call getint
  mv t3, a0
  mv t0, t3
  addi t1, sp, 4
  sw t0, 0(t1)
  sw t3, 8(sp)
  j .Lmain_while_entry_0
.Lmain_while_entry_0:
  addi t1, sp, 0
  lw t0, 0(t1)
  mv t3, t0
  addi t1, sp, 4
  lw t0, 0(t1)
  mv t4, t0
  mv a0, t3
  mv a1, t4
  slt t0, a0, a1
  mv t5, t0
  mv t0, t5
  sw t3, 12(sp)
  sw t4, 16(sp)
  sw t5, 20(sp)
  bnez t0, .Lmain_while_body_0
  j .Lmain_while_end_0
.Lmain_while_body_0:
  addi t1, sp, 0
  lw t0, 0(t1)
  mv t3, t0
  mv a0, t3
  li a1, 1
  add t0, a0, a1
  mv t4, t0
  mv t0, t4
  addi t1, sp, 0
  sw t0, 0(t1)
  sw t3, 24(sp)
  sw t4, 28(sp)
  j .Lmain_while_entry_0
.Lmain_while_end_0:
  addi t1, sp, 0
  lw t0, 0(t1)
  mv t3, t0
  mv a0, t3
  lw ra, 36(sp)
  addi sp, sp, 48
  ret
