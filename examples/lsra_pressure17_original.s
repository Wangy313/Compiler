  .data
  .globl counter
  .p2align 2
counter:
  .word 0
  .text
  .globl next
next:
  addi sp, sp, -16
  sw ra, 0(sp)
  sw s0, 4(sp)
.Lnext_entry:
  la t1, counter
  lw s0, 0(t1)
  li a1, 1
  add s0, s0, a1
  la t1, counter
  sw s0, 0(t1)
  la t1, counter
  lw s0, 0(t1)
  mv a0, s0
  lw s0, 4(sp)
  lw ra, 0(sp)
  addi sp, sp, 16
  ret
  .globl sum17
sum17:
  addi sp, sp, -144
  sw ra, 88(sp)
  sw s0, 92(sp)
  sw s1, 96(sp)
  sw s2, 100(sp)
  sw s3, 104(sp)
  sw s4, 108(sp)
  sw s5, 112(sp)
  sw s6, 116(sp)
  sw s7, 120(sp)
  sw s8, 124(sp)
  sw s9, 128(sp)
  sw s10, 132(sp)
  sw s11, 136(sp)
  mv s0, a0
  mv s1, a1
  mv s2, a2
  mv s3, a3
  mv s4, a4
  mv s5, a5
  mv s6, a6
  mv s7, a7
  lw t0, 144(sp)
  mv s8, t0
  lw t0, 148(sp)
  mv s9, t0
  lw t0, 152(sp)
  mv s10, t0
  lw t0, 156(sp)
  mv s11, t0
  lw t0, 160(sp)
  sw t0, 0(sp)
  lw t0, 164(sp)
  sw t0, 4(sp)
  lw t0, 168(sp)
  sw t0, 8(sp)
  lw t0, 172(sp)
  sw t0, 12(sp)
  lw t0, 176(sp)
  sw t0, 16(sp)
.Lsum17_entry:
  addi t1, sp, 20
  sw s0, 0(t1)
  addi t1, sp, 24
  sw s1, 0(t1)
  addi t1, sp, 28
  sw s2, 0(t1)
  addi t1, sp, 32
  sw s3, 0(t1)
  addi t1, sp, 36
  sw s4, 0(t1)
  addi t1, sp, 40
  sw s5, 0(t1)
  addi t1, sp, 44
  sw s6, 0(t1)
  addi t1, sp, 48
  sw s7, 0(t1)
  addi t1, sp, 52
  sw s8, 0(t1)
  addi t1, sp, 56
  sw s9, 0(t1)
  addi t1, sp, 60
  sw s10, 0(t1)
  addi t1, sp, 64
  sw s11, 0(t1)
  lw t0, 0(sp)
  addi t1, sp, 68
  sw t0, 0(t1)
  lw t0, 4(sp)
  addi t1, sp, 72
  sw t0, 0(t1)
  lw t0, 8(sp)
  addi t1, sp, 76
  sw t0, 0(t1)
  lw t0, 12(sp)
  addi t1, sp, 80
  sw t0, 0(t1)
  lw t0, 16(sp)
  addi t1, sp, 84
  sw t0, 0(t1)
  addi t1, sp, 20
  lw s0, 0(t1)
  addi t1, sp, 24
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 28
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 32
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 36
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 40
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 44
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 48
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 52
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 56
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 60
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 64
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 68
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 72
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 76
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 80
  lw s1, 0(t1)
  add s0, s0, s1
  addi t1, sp, 84
  lw s1, 0(t1)
  add s0, s0, s1
  mv a0, s0
  lw s0, 92(sp)
  lw s1, 96(sp)
  lw s2, 100(sp)
  lw s3, 104(sp)
  lw s4, 108(sp)
  lw s5, 112(sp)
  lw s6, 116(sp)
  lw s7, 120(sp)
  lw s8, 124(sp)
  lw s9, 128(sp)
  lw s10, 132(sp)
  lw s11, 136(sp)
  lw ra, 88(sp)
  addi sp, sp, 144
  ret
  .globl main
main:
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
.Lmain_entry:
  call next
  mv s0, a0
  call next
  mv s1, a0
  call next
  mv s2, a0
  call next
  mv s3, a0
  call next
  mv s4, a0
  call next
  mv s5, a0
  call next
  mv s6, a0
  call next
  mv s7, a0
  call next
  mv s8, a0
  call next
  mv s9, a0
  call next
  mv s10, a0
  call next
  mv s11, a0
  call next
  sw a0, 36(sp)
  call next
  sw a0, 40(sp)
  call next
  sw a0, 44(sp)
  call next
  sw a0, 48(sp)
  call next
  sw a0, 52(sp)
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
  lw t0, 36(sp)
  sw t0, 16(sp)
  lw t0, 40(sp)
  sw t0, 20(sp)
  lw t0, 44(sp)
  sw t0, 24(sp)
  lw t0, 48(sp)
  sw t0, 28(sp)
  lw t0, 52(sp)
  sw t0, 32(sp)
  call sum17
  mv s0, a0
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
