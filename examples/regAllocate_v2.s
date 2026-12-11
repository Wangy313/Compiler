  .text
  .globl main
main:
  addi sp, sp, -48
  sw ra, 36(sp)
.Lmain_entry:
  call getint
  mv t3, a0
  mv t0, t3
  addi t1, sp, 0
  sw t0, 0(t1)
  call getint
  mv t3, a0
  mv t0, t3
  addi t1, sp, 8
  sw t0, 0(t1)
  addi t1, sp, 0
  lw t0, 0(t1)
  mv t3, t0
  addi t1, sp, 8
  lw t0, 0(t1)
  mv t4, t0
  mv a0, t3
  mv a1, t4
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
  lw ra, 36(sp)
  addi sp, sp, 48
  ret
