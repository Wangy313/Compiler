  .text
  .globl main
main:
  li a0, 6
  li a1, 0
  xor t0, a0, a1
  seqz t0, t0
  li a0, 0
  mv a1, t0
  sub t1, a0, a1
  li a0, 0
  mv a1, t1
  sub t2, a0, a1
  mv a0, t2
  ret
