  .text
  .globl main
main:
  addi sp, sp, -48
  sw ra, 36(sp)
.Lmain_entry:
  call getint
  sw a0, 4(sp)
  lw t0, 4(sp)
  addi t1, sp, 0
  sw t0, 0(t1)
  call getint
  sw a0, 12(sp)
  lw t0, 12(sp)
  addi t1, sp, 8
  sw t0, 0(t1)
  addi t1, sp, 0
  lw t0, 0(t1)
  sw t0, 16(sp)
  addi t1, sp, 8
  lw t0, 0(t1)
  sw t0, 20(sp)
  lw a0, 16(sp)
  lw a1, 20(sp)
  add t0, a0, a1
  sw t0, 24(sp)
  lw a0, 24(sp)
  li a1, 2
  mul t0, a0, a1
  sw t0, 28(sp)
  lw a0, 28(sp)
  li a1, 3
  add t0, a0, a1
  sw t0, 32(sp)
  lw a0, 32(sp)
  lw ra, 36(sp)
  addi sp, sp, 48
  ret
