  .text
  .globl constant
constant:
.Lconstant_entry:
  li a0, 10
  ret
  .globl main
main:
  addi sp, sp, -16
  sw ra, 0(sp)
.Lmain_entry:
  call constant
  mv t3, a0
  mv a0, t3
  lw ra, 0(sp)
  addi sp, sp, 16
  ret
