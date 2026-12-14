  .text
  .globl add
add:
  addi sp, sp, -48
  sw ra, 28(sp)
  sw s0, 32(sp)
  sw s1, 36(sp)
  mv s0, a0
  mv s1, a1
.Ladd_entry:
  mv t0, s0
  addi t1, sp, 8
  sw t0, 0(t1)
  mv t0, s1
  addi t1, sp, 12
  sw t0, 0(t1)
  addi t1, sp, 8
  lw t0, 0(t1)
  mv s0, t0
  addi t1, sp, 12
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  add t0, a0, a1
  mv s0, t0
  mv a0, s0
  lw s0, 32(sp)
  lw s1, 36(sp)
  lw ra, 28(sp)
  addi sp, sp, 48
  ret
  .globl main
main:
  addi sp, sp, -48
  sw ra, 28(sp)
  sw s0, 32(sp)
  sw s1, 36(sp)
.Lmain_entry:
  call getint
  mv s0, a0
  call getint
  mv s1, a0
  li t0, 0
  addi t1, sp, 8
  sw t0, 0(t1)
  mv t0, s1
  bnez t0, .Lmain_logic_rhs_0
  j .Lmain_logic_end_0
.Lmain_logic_rhs_0:
  call getint
  mv s1, a0
  mv a0, s1
  li a1, 0
  xor t0, a0, a1
  snez t0, t0
  mv s1, t0
  mv t0, s1
  addi t1, sp, 8
  sw t0, 0(t1)
  j .Lmain_logic_end_0
.Lmain_logic_end_0:
  addi t1, sp, 8
  lw t0, 0(t1)
  mv s1, t0
  mv a0, s0
  mv a1, s1
  call add
  mv s0, a0
  mv a0, s0
  lw s0, 32(sp)
  lw s1, 36(sp)
  lw ra, 28(sp)
  addi sp, sp, 48
  ret
