  .text
  .globl main
main:
  li a0, 2
  li a1, 3
  mul t0, a0, a1
  li a0, 1
  mv a1, t0
  add t1, a0, a1
  mv a0, t1
  ret
