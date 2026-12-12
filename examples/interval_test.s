  .text
  .globl main
main:
  addi sp, sp, -32
  sw ra, 20(sp)
.Lmain_entry:
  call getint
  mv t3, a0
  sw t3, 0(sp)
  call getint
  mv t3, a0
  lw a0, 0(sp)
  mv a1, t3
  add t0, a0, a1
  mv t3, t0
  mv a0, t3
  li a1, 2
  mul t0, a0, a1
  mv t3, t0
  mv a0, t3
  li a1, 3
  add t0, a0, a1
  mv t3, t0
  mv a0, t3
  lw ra, 20(sp)
  addi sp, sp, 32
  ret
