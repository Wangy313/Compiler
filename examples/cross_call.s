  .text
  .globl sum
sum:
  addi sp, sp, -32
  sw ra, 8(sp)
  sw s0, 12(sp)
  sw s1, 16(sp)
  mv s0, a0
  mv s1, a1
.Lsum_entry:
  addi t1, sp, 0
  sw s0, 0(t1)
  addi t1, sp, 4
  sw s1, 0(t1)
  addi t1, sp, 0
  lw s0, 0(t1)
  addi t1, sp, 4
  lw s1, 0(t1)
  add s0, s0, s1
  mv a0, s0
  lw s0, 12(sp)
  lw s1, 16(sp)
  lw ra, 8(sp)
  addi sp, sp, 32
  ret
  .globl main
main:
  addi sp, sp, -16
  sw ra, 0(sp)
  sw s0, 4(sp)
  sw s1, 8(sp)
.Lmain_entry:
  call getint
  mv s0, a0
  call getint
  mv s1, a0
  mv a0, s0
  mv a1, s1
  call sum
  mv s0, a0
  mv a0, s0
  lw s0, 4(sp)
  lw s1, 8(sp)
  lw ra, 0(sp)
  addi sp, sp, 16
  ret
