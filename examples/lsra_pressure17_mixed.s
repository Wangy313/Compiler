  .data
  .globl counter
  .p2align 2
counter:
  .word 0
  .text
  .globl next
next:
.Lnext_entry:
  la t1, counter
  lw t3, 0(t1)
  li a1, 1
  add t3, t3, a1
  la t1, counter
  sw t3, 0(t1)
  la t1, counter
  lw t3, 0(t1)
  mv a0, t3
  ret
  .globl sum17
sum17:
  addi sp, sp, -128
  sw s0, 72(sp)
  sw s1, 76(sp)
  sw s2, 80(sp)
  sw s3, 84(sp)
  sw s4, 88(sp)
  sw s5, 92(sp)
  sw s6, 96(sp)
  sw s7, 100(sp)
  sw s8, 104(sp)
  sw s9, 108(sp)
  sw s10, 112(sp)
  sw s11, 116(sp)
  mv t3, a0
  mv t4, a1
  mv t5, a2
  mv t6, a3
  mv s0, a4
  mv s1, a5
  mv s2, a6
  mv s3, a7
  lw t0, 128(sp)
  mv s4, t0
  lw t0, 132(sp)
  mv s5, t0
  lw t0, 136(sp)
  mv s6, t0
  lw t0, 140(sp)
  mv s7, t0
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
.Lsum17_entry:
  addi t1, sp, 4
  sw t3, 0(t1)
  addi t1, sp, 8
  sw t4, 0(t1)
  addi t1, sp, 12
  sw t5, 0(t1)
  addi t1, sp, 16
  sw t6, 0(t1)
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
  addi t1, sp, 4
  lw t3, 0(t1)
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
  addi t1, sp, 52
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 56
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 60
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 64
  lw t4, 0(t1)
  add t3, t3, t4
  addi t1, sp, 68
  lw t4, 0(t1)
  add t3, t3, t4
  mv a0, t3
  lw s0, 72(sp)
  lw s1, 76(sp)
  lw s2, 80(sp)
  lw s3, 84(sp)
  lw s4, 88(sp)
  lw s5, 92(sp)
  lw s6, 96(sp)
  lw s7, 100(sp)
  lw s8, 104(sp)
  lw s9, 108(sp)
  lw s10, 112(sp)
  lw s11, 116(sp)
  addi sp, sp, 128
  ret
  .globl main
main:
  addi sp, sp, -112
  sw ra, 52(sp)
  sw s0, 56(sp)
  sw s1, 60(sp)
  sw s2, 64(sp)
  sw s3, 68(sp)
  sw s4, 72(sp)
  sw s5, 76(sp)
  sw s6, 80(sp)
  sw s7, 84(sp)
  sw s8, 88(sp)
  sw s9, 92(sp)
  sw s10, 96(sp)
  sw s11, 100(sp)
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
  lw t0, 36(sp)
  sw t0, 16(sp)
  lw t0, 40(sp)
  sw t0, 20(sp)
  lw t0, 44(sp)
  sw t0, 24(sp)
  lw t0, 48(sp)
  sw t0, 28(sp)
  mv t0, t3
  sw t0, 32(sp)
  call sum17
  mv t3, a0
  mv a0, t3
  lw s0, 56(sp)
  lw s1, 60(sp)
  lw s2, 64(sp)
  lw s3, 68(sp)
  lw s4, 72(sp)
  lw s5, 76(sp)
  lw s6, 80(sp)
  lw s7, 84(sp)
  lw s8, 88(sp)
  lw s9, 92(sp)
  lw s10, 96(sp)
  lw s11, 100(sp)
  lw ra, 52(sp)
  addi sp, sp, 112
  ret
