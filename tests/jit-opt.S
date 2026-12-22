.set noreorder
.set mips32r2
.text
.globl _start
_start:
  # Constant folding is modulo 2^32. Variable shifts mask their count.
  li    $t0, -1
  li    $t1, 32
  addiu $t2, $t0, 1
  rotrv $t3, $t0, $t1
  bnez  $t2, fail
  addiu $t2, $t2, 1
  beqz  $t2, fail
  nop
  bne   $t3, $t0, fail
  nop

  # Keep a value live across a store, then overwrite it. A KSEG1 access
  # exits to a helper, which must see the pre-access value in memory.
  lui   $a0, 0x8001
  lui   $a1, 0xa001
  sw    $t2, 0($a0)
  lw    $t4, 0($a0)
  addiu $t4, $t4, 3
  addu  $t4, $t4, $t4
  sw    $t4, 4($a1)
  li    $t4, 42
  lw    $t5, 4($a0)
  li    $t6, 8
  bne   $t5, $t6, fail
  nop

  # Both operands are unknown at translation time. A fused comparison
  # must still materialize its result before entering the delay slot.
  slt   $t7, $t0, $t5
  beqz  $t7, fail
  move  $s0, $t7
  bne   $s0, $t2, fail
  nop
  sltu  $t7, $t0, $t5
  bnez  $t7, fail
  nop
  sltiu $t7, $t0, -1
  beqz  $t7, scaled
  nop
  b     fail
  nop

scaled:
  # The base and index may occupy extended x86 registers.
  sll   $a3, $a0, 2
  addu  $a3, $a1, $a3
  li    $s1, 0xa0050000
  bne   $a3, $s1, fail
  nop

  # Signed offsets can cancel an unaligned base. The effective address
  # is aligned and the same bytes must be visible through KSEG1.
  addiu $a2, $a0, 1
  li    $a3, 0x80ff
  sh    $a3, -1($a2)
  lhu   $v0, 0($a1)
  bne   $v0, $a3, fail
  nop
  lb    $v1, 0($a2)
  li    $a3, -128
  bne   $v1, $a3, fail
  nop

  # The second branch exits a trace. Skipped instructions must not be
  # retired, even though translation continued past the branch.
  mfc0  $s2, $9
  beqz  $v1, fail
  nop
  bnez  $v1, taken
  nop
  addiu $s2, $s2, 1
  b     fail
  nop
taken:
  mfc0  $s3, $9
  subu  $s4, $s3, $s2
  li    $s5, 5
  bne   $s4, $s5, fail
  nop

  # Run both versions of a counted loop. The second base is unaligned,
  # but its displacement cancels the low bits. Both load the same words.
  lui   $a0, 0x8001
  li    $a1, 4
  li    $v0, 3
  sw    $v0, 0($a0)
  sw    $v0, 4($a0)
  sw    $v0, 8($a0)
  addiu $a2, $a0, 12
  move  $v1, $zero
aligned:
  lw    $t0, 0($a0)
  addu  $v1, $v1, $t0
  addu  $a0, $a0, $a1
  bne   $a0, $a2, aligned
  nop
  addiu $a0, $a0, -11
  addiu $a2, $a2, 1
displaced:
  lw    $t0, -1($a0)
  subu  $v1, $v1, $t0
  addu  $a0, $a0, $a1
  bne   $a0, $a2, displaced
  nop
  bnez  $v1, fail
  nop
  # Exercise overlapping destinations and variable counts above 31.
  lw    $a0, -5($a0)
  addiu $a1, $a0, 60
  sllv  $a3, $a0, $a1
  srav  $v0, $a3, $a1
  srlv  $a1, $a3, $a1
  li    $t0, -1
  bne   $v0, $t0, fail
  nop
  li    $t0, 1
  bne   $a1, $t0, fail
  nop

  # Removing writes must not reduce the architectural Count increment.
  mfc0  $s2, $9
  li    $v0, 1
  li    $v0, 2
  li    $v0, 3
  xor   $v0, $v0, $v0
  mfc0  $s3, $9
  subu  $s4, $s3, $s2
  li    $s5, 5
  bne   $s4, $s5, fail
  nop
  lui   $t8, 0xb000
  sw    $zero, 0($t8)
fail:
  lui   $t8, 0xb000
  li    $t9, 1
  sw    $t9, 0($t8)
