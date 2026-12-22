.set noreorder
.text
.globl _start
_start:
  lui   $s0, 0x8001
  li    $s1, -7
  li    $s2, 13
  mult  $s1, $s2
  mflo  $s3
  mfhi  $s4
  sw    $s3, 0($s0)
  lb    $s5, 0($s0)
  lhu   $s6, 0($s0)
  sltu  $s7, $s2, $s1
  # A nonempty delay slot must run before the target.
  jal   patch
  addiu $a0, $zero, 17
  move  $a1, $v0
  # Replace the first instruction of an already translated block.
  la    $t0, patch
  li    $t1, 0x2402002a
  sw    $t1, 0($t0)
  jal   patch
  nop
  move  $a2, $v0
  # A write through the uncached alias must invalidate the same block.
  lui   $t2, 0x2000
  or    $t0, $t0, $t2
  addiu $t1, $t1, 1
  sw    $t1, 0($t0)
  jal   patch
  nop
  move  $a3, $v0
  # Overlap the destination with the subtrahend and the shift count.
  li    $v0, 9
  li    $v1, 6
  subu  $v1, $v0, $v1
  sllv  $v1, $v0, $v1
  li    $t0, 72
  bne   $v1, $t0, fail
  nop
  # Store bpl through a cached base, then merge a load spanning two words.
  move  $sp, $s0
  li    $v1, 0x44332211
  sw    $v1, 0($sp)
  li    $v1, 0x55
  sb    $v1, 4($sp)
  lwl   $v0, 4($sp)
  lwr   $v0, 1($sp)
  li    $t0, 0x55443322
  bne   $v0, $t0, fail
  nop
  lwl   $v1, 3($sp)
  lwr   $v0, 0($sp)
  bne   $v1, $v0, fail
  nop

  # Reuse two call sites whose targets collide in the block table.
  li    $t0, 3
  move  $t1, $zero
calls:
  jal   near_target
  nop
  jal   far_target
  nop
  addiu $t0, $t0, -1
  bnez  $t0, calls
  nop
  li    $t0, 33
  bne   $t1, $t0, fail
  nop

  # Exercise chained branches and wrap the instruction history.
  # Cross Count wraparound and latch the timer IRQ with IE clear.
  li    $t5, -100
  mtc0  $t5, $9
  li    $t5, 50
  mtc0  $t5, $11
  li    $t3, 300
loop:
  addiu $t3, $t3, -1
  bnez  $t3, loop
  nop
  mfc0  $t6, $9
  mfc0  $t7, $13
  lui   $t4, 0xb000
  sw    $zero, 0($t4)

.balign 64
patch:
  addiu $v0, $zero, 1
  jr    $ra
  nop

fail:
  lui   $t4, 0xb000
  li    $t5, 1
  sw    $t5, 0($t4)

.org 0x200
near_target:
  addiu $t1, $t1, 1
  jr    $ra
  nop

.org 0x40200
far_target:
  addiu $t1, $t1, 10
  jr    $ra
  nop
