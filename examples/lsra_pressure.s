  .text
  .globl sum13
sum13:
  addi sp, sp, -256
  sw ra, 204(sp)
  sw s0, 208(sp)
  sw s1, 212(sp)
  sw s2, 216(sp)
  sw s3, 220(sp)
  sw s4, 224(sp)
  sw s5, 228(sp)
  sw s6, 232(sp)
  sw s7, 236(sp)
  sw s8, 240(sp)
  sw s9, 244(sp)
  sw s10, 248(sp)
  sw s11, 252(sp)
  mv s0, a0
  mv s1, a1
  mv s2, a2
  mv s3, a3
  mv s4, a4
  mv s5, a5
  mv s6, a6
  mv s7, a7
  lw t0, 256(sp)
  mv s8, t0
  lw t0, 260(sp)
  mv s9, t0
  lw t0, 264(sp)
  mv s10, t0
  lw t0, 268(sp)
  mv s11, t0
  lw t0, 272(sp)
  sw t0, 48(sp)
.Lsum13_entry:
  mv t0, s0
  addi t1, sp, 52
  sw t0, 0(t1)
  mv t0, s1
  addi t1, sp, 56
  sw t0, 0(t1)
  mv t0, s2
  addi t1, sp, 60
  sw t0, 0(t1)
  mv t0, s3
  addi t1, sp, 64
  sw t0, 0(t1)
  mv t0, s4
  addi t1, sp, 68
  sw t0, 0(t1)
  mv t0, s5
  addi t1, sp, 72
  sw t0, 0(t1)
  mv t0, s6
  addi t1, sp, 76
  sw t0, 0(t1)
  mv t0, s7
  addi t1, sp, 80
  sw t0, 0(t1)
  mv t0, s8
  addi t1, sp, 84
  sw t0, 0(t1)
  mv t0, s9
  addi t1, sp, 88
  sw t0, 0(t1)
  mv t0, s10
  addi t1, sp, 92
  sw t0, 0(t1)
  mv t0, s11
  addi t1, sp, 96
  sw t0, 0(t1)
  lw t0, 48(sp)
  addi t1, sp, 100
  sw t0, 0(t1)
  addi t1, sp, 52
  lw t0, 0(t1)
  mv s0, t0
  addi t1, sp, 56
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 60
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 64
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 68
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 72
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 76
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 80
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 84
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 88
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 92
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 96
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  addi t1, sp, 100
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  mv a0, s0
  lw s0, 208(sp)
  lw s1, 212(sp)
  lw s2, 216(sp)
  lw s3, 220(sp)
  lw s4, 224(sp)
  lw s5, 228(sp)
  lw s6, 232(sp)
  lw s7, 236(sp)
  lw s8, 240(sp)
  lw s9, 244(sp)
  lw s10, 248(sp)
  lw s11, 252(sp)
  lw ra, 204(sp)
  addi sp, sp, 256
  ret
  .globl main
main:
  addi sp, sp, -128
  sw ra, 76(sp)
  sw s0, 80(sp)
  sw s1, 84(sp)
  sw s2, 88(sp)
  sw s3, 92(sp)
  sw s4, 96(sp)
  sw s5, 100(sp)
  sw s6, 104(sp)
  sw s7, 108(sp)
  sw s8, 112(sp)
  sw s9, 116(sp)
  sw s10, 120(sp)
  sw s11, 124(sp)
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
  sw a0, 68(sp)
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
  lw t0, 68(sp)
  sw t0, 16(sp)
  call sum13
  mv s0, a0
  mv a0, s0
  lw s0, 80(sp)
  lw s1, 84(sp)
  lw s2, 88(sp)
  lw s3, 92(sp)
  lw s4, 96(sp)
  lw s5, 100(sp)
  lw s6, 104(sp)
  lw s7, 108(sp)
  lw s8, 112(sp)
  lw s9, 116(sp)
  lw s10, 120(sp)
  lw s11, 124(sp)
  lw ra, 76(sp)
  addi sp, sp, 128
  ret
