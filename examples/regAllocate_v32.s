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
  mv t0, s0
  addi t1, sp, 0
  sw t0, 0(t1)
  call getint
  mv s0, a0
  mv t0, s0
  addi t1, sp, 4
  sw t0, 0(t1)
  addi t1, sp, 0
  lw t0, 0(t1)
  mv s0, t0
  addi t1, sp, 4
  lw t0, 0(t1)
  mv s1, t0
  add s0, s0, s1
  li a1, 2
  mul s0, s0, a1
  li a1, 3
  add s0, s0, a1
  mv a0, s0
  lw s0, 12(sp)
  lw s1, 16(sp)
  lw ra, 8(sp)
  addi sp, sp, 32
  ret
