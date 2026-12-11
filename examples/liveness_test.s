  .text
  .globl main
main:
  addi sp, sp, -16
  sw ra, 12(sp)
.Lmain_entry:
  call getint
  mv t3, a0
  mv a0, t3
  li a1, 1
  add t0, a0, a1
  mv t4, t0
  mv a0, t4
  li a1, 2
  mul t0, a0, a1
  mv t5, t0
  mv a0, t5
  lw ra, 12(sp)
  addi sp, sp, 16
  ret
