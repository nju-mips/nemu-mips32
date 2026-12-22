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
