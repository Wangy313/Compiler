  .text
  .globl add
add:
  addi sp, sp, -32
  sw ra, 28(sp)
  sw a0, 0(sp)
  sw a1, 4(sp)
.Ladd_entry:
  lw t0, 0(sp)
  addi t1, sp, 8
  sw t0, 0(t1)
  lw t0, 4(sp)
  addi t1, sp, 12
  sw t0, 0(t1)
  addi t1, sp, 8
  lw t0, 0(t1)
  mv t3, t0
  addi t1, sp, 12
  lw t0, 0(t1)
  mv t4, t0
  mv a0, t3
  mv a1, t4
  add t0, a0, a1
  mv t3, t0
  mv a0, t3
  lw ra, 28(sp)
  addi sp, sp, 32
  ret
  .globl main
main:
  addi sp, sp, -32
  sw ra, 28(sp)
.Lmain_entry:
  call getint
  mv t3, a0
  sw t3, 0(sp)
  call getint
  mv t3, a0
  li t0, 0
  addi t1, sp, 8
  sw t0, 0(t1)
  mv t0, t3
  bnez t0, .Lmain_logic_rhs_0
  j .Lmain_logic_end_0
.Lmain_logic_rhs_0:
  call getint
  mv t3, a0
  mv a0, t3
  li a1, 0
  xor t0, a0, a1
  snez t0, t0
  mv t3, t0
  mv t0, t3
  addi t1, sp, 8
  sw t0, 0(t1)
  j .Lmain_logic_end_0
.Lmain_logic_end_0:
  addi t1, sp, 8
  lw t0, 0(t1)
  mv t3, t0
  lw a0, 0(sp)
  mv a1, t3
  call add
  mv t3, a0
  mv a0, t3
  lw ra, 28(sp)
  addi sp, sp, 32
  ret
