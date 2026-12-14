  .text
  .globl sum13
sum13:
  addi sp, sp, -112
  sw ra, 56(sp)
  sw s0, 60(sp)
  sw s1, 64(sp)
  sw s2, 68(sp)
  sw s3, 72(sp)
  sw s4, 76(sp)
  sw s5, 80(sp)
  sw s6, 84(sp)
  sw s7, 88(sp)
  sw s8, 92(sp)
  sw s9, 96(sp)
  sw s10, 100(sp)
  sw s11, 104(sp)
  mv s0, a0
  mv s1, a1
  mv s2, a2
  mv s3, a3
  mv s4, a4
  mv s5, a5
  mv s6, a6
  mv s7, a7
  lw t0, 112(sp)
  mv s8, t0
  lw t0, 116(sp)
  mv s9, t0
  lw t0, 120(sp)
  mv s10, t0
  lw t0, 124(sp)
  mv s11, t0
  lw t0, 128(sp)
  sw t0, 0(sp)
.Lsum13_entry:
  mv t0, s0
  addi t1, sp, 4
  sw t0, 0(t1)
  mv t0, s1
  addi t1, sp, 8
  sw t0, 0(t1)
  mv t0, s2
  addi t1, sp, 12
  sw t0, 0(t1)
  mv t0, s3
  addi t1, sp, 16
  sw t0, 0(t1)
  mv t0, s4
  addi t1, sp, 20
  sw t0, 0(t1)
  mv t0, s5
  addi t1, sp, 24
  sw t0, 0(t1)
  mv t0, s6
  addi t1, sp, 28
  sw t0, 0(t1)
  mv t0, s7
  addi t1, sp, 32
  sw t0, 0(t1)
  mv t0, s8
  addi t1, sp, 36
  sw t0, 0(t1)
  mv t0, s9
  addi t1, sp, 40
  sw t0, 0(t1)
  mv t0, s10
  addi t1, sp, 44
  sw t0, 0(t1)
  mv t0, s11
  addi t1, sp, 48
  sw t0, 0(t1)
  lw t0, 0(sp)
  addi t1, sp, 52
  sw t0, 0(t1)
  addi t1, sp, 4
  lw t0, 0(t1)
  mv s0, t0
  addi t1, sp, 8
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 12
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 16
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 20
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 24
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 28
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 32
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 36
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 40
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 44
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 48
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 52
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  mv a0, s0
  lw s0, 60(sp)
  lw s1, 64(sp)
  lw s2, 68(sp)
  lw s3, 72(sp)
  lw s4, 76(sp)
  lw s5, 80(sp)
  lw s6, 84(sp)
  lw s7, 88(sp)
  lw s8, 92(sp)
  lw s9, 96(sp)
  lw s10, 100(sp)
  lw s11, 104(sp)
  lw ra, 56(sp)
  addi sp, sp, 112
  ret
  .globl main
main:
  addi sp, sp, -80
  sw ra, 24(sp)
  sw s0, 28(sp)
  sw s1, 32(sp)
  sw s2, 36(sp)
  sw s3, 40(sp)
  sw s4, 44(sp)
  sw s5, 48(sp)
  sw s6, 52(sp)
  sw s7, 56(sp)
  sw s8, 60(sp)
  sw s9, 64(sp)
  sw s10, 68(sp)
  sw s11, 72(sp)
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
  sw a0, 20(sp)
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
  lw t0, 20(sp)
  sw t0, 16(sp)
  call sum13
  mv s0, a0
  mv a0, s0
  lw s0, 28(sp)
  lw s1, 32(sp)
  lw s2, 36(sp)
  lw s3, 40(sp)
  lw s4, 44(sp)
  lw s5, 48(sp)
  lw s6, 52(sp)
  lw s7, 56(sp)
  lw s8, 60(sp)
  lw s9, 64(sp)
  lw s10, 68(sp)
  lw s11, 72(sp)
  lw ra, 24(sp)
  addi sp, sp, 80
  ret
