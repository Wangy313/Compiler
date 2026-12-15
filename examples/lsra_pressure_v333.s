  .text
  .globl sum13
sum13:
  addi sp, sp, -96
  sw s0, 52(sp)
  sw s1, 56(sp)
  sw s2, 60(sp)
  sw s3, 64(sp)
  sw s4, 68(sp)
  sw s5, 72(sp)
  sw s6, 76(sp)
  sw s7, 80(sp)
  sw s8, 84(sp)
  mv t3, a0
  mv t4, a1
  mv t5, a2
  mv t6, a3
  mv s0, a4
  mv s1, a5
  mv s2, a6
  mv s3, a7
  lw t0, 96(sp)
  mv s4, t0
  lw t0, 100(sp)
  mv s5, t0
  lw t0, 104(sp)
  mv s6, t0
  lw t0, 108(sp)
  mv s7, t0
  lw t0, 112(sp)
  mv s8, t0
.Lsum13_entry:
  addi t1, sp, 0
  sw t3, 0(t1)
  addi t1, sp, 4
  sw t4, 0(t1)
  addi t1, sp, 8
  sw t5, 0(t1)
  addi t1, sp, 12
  sw t6, 0(t1)
  addi t1, sp, 16
  sw s0, 0(t1)
  addi t1, sp, 20
  sw s1, 0(t1)
  addi t1, sp, 24
  sw s2, 0(t1)
  addi t1, sp, 28
  sw s3, 0(t1)
  addi t1, sp, 32
  sw s4, 0(t1)
  addi t1, sp, 36
  sw s5, 0(t1)
  addi t1, sp, 40
  sw s6, 0(t1)
  addi t1, sp, 44
  sw s7, 0(t1)
  addi t1, sp, 48
  sw s8, 0(t1)
  addi t1, sp, 0
  lw t3, 0(t1)
  addi t1, sp, 4
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 8
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 12
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 16
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 20
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 24
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 28
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 32
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 36
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 40
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 44
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 48
  lw t4, 0(t1)
  add t3, t3, t4
  mv a0, t3
  lw s0, 52(sp)
  lw s1, 56(sp)
  lw s2, 60(sp)
  lw s3, 64(sp)
  lw s4, 68(sp)
  lw s5, 72(sp)
  lw s6, 76(sp)
  lw s7, 80(sp)
  lw s8, 84(sp)
  addi sp, sp, 96
  ret
  .globl main
main:
  addi sp, sp, -80
  sw ra, 20(sp)
  sw s0, 24(sp)
  sw s1, 28(sp)
  sw s2, 32(sp)
  sw s3, 36(sp)
  sw s4, 40(sp)
  sw s5, 44(sp)
  sw s6, 48(sp)
  sw s7, 52(sp)
  sw s8, 56(sp)
  sw s9, 60(sp)
  sw s10, 64(sp)
  sw s11, 68(sp)
.Lmain_entry:
  call getint
  mv s0, a0
  call getint
  mv s1, a0
  call getint
  mv s2, a0
  call getint
  mv s3, a0
  call getint
  mv s4, a0
  call getint
  mv s5, a0
  call getint
  mv s6, a0
  call getint
  mv s7, a0
  call getint
  mv s8, a0
  call getint
  mv s9, a0
  call getint
  mv s10, a0
  call getint
  mv s11, a0
  call getint
  mv t3, a0
  mv a0, s0
  mv a1, s1
  mv a2, s2
  mv a3, s3
  mv a4, s4
  mv a5, s5
  mv a6, s6
  mv a7, s7
  mv t0, s8
  sw t0, 0(sp)
  mv t0, s9
  sw t0, 4(sp)
  mv t0, s10
  sw t0, 8(sp)
  mv t0, s11
  sw t0, 12(sp)
  mv t0, t3
  sw t0, 16(sp)
  call sum13
  mv t3, a0
  mv a0, t3
  lw s0, 24(sp)
  lw s1, 28(sp)
  lw s2, 32(sp)
  lw s3, 36(sp)
  lw s4, 40(sp)
  lw s5, 44(sp)
  lw s6, 48(sp)
  lw s7, 52(sp)
  lw s8, 56(sp)
  lw s9, 60(sp)
  lw s10, 64(sp)
  lw s11, 68(sp)
  lw ra, 20(sp)
  addi sp, sp, 80
  ret
