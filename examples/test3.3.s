  .text
  .globl main
main:
  li a0, 1
  li a1, 2
  slt t0, a1, a0
  seqz t0, t0
  mv a0, t0
  ret
