  .text
  .globl sum
sum:
  addi sp, sp, -16
  sw ra, 8(sp)
  mv t3, a0
  mv t4, a1
.Lsum_entry:
  addi t1, sp, 0
  sw t3, 0(t1)
  addi t1, sp, 4
  sw t4, 0(t1)
  addi t1, sp, 0
  lw t3, 0(t1)
  addi t1, sp, 4
  lw t4, 0(t1)
  add t3, t3, t4
  mv a0, t3
  lw ra, 8(sp)
  addi sp, sp, 16
  ret
  .globl main
main:
  addi sp, sp, -16
  sw ra, 0(sp)
  sw s0, 4(sp)
.Lmain_entry:
  call getint
  mv s0, a0
  call getint
  mv t3, a0
  mv a0, s0
  mv a1, t3
  call sum
  mv t3, a0
  mv a0, t3
  lw s0, 4(sp)
  lw ra, 0(sp)
  addi sp, sp, 16
  ret
