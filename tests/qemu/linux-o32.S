/* Linux o32 runtime for the little-endian AM MicroBench objects. */
.set noreorder
.text
.globl _start, _halt, _putc, _ioe_init, uptime
_start:
    addiu $sp, $sp, -16
    jal main
    nop
    move $a0, $v0
_halt:
    li $v0, 4001                # exit
    syscall
    break

_putc:
    addiu $sp, $sp, -8
    sb $a0, 0($sp)
    li $a0, 1
    move $a1, $sp
    li $a2, 1
    li $v0, 4004                # write
    syscall
    bnez $a3, failed
    nop
    jr $ra
    addiu $sp, $sp, 8

_ioe_init:
    jr $ra
    move $v0, $zero

uptime:
    addiu $sp, $sp, -8
    li $a0, 1                   # CLOCK_MONOTONIC
    move $a1, $sp
    li $v0, 4263                # clock_gettime
    syscall
    bnez $a3, failed
    nop
    lw $t0, 0($sp)
    lw $t1, 4($sp)
    li $t2, 1000
    mul $t0, $t0, $t2
    li $t2, 1000000
    divu $zero, $t1, $t2
    mflo $t1
    addu $v0, $t0, $t1
    jr $ra
    addiu $sp, $sp, 8
failed:
    b _halt
    li $a0, 1

.data
.globl _heap
_heap:
    .word heap_start, heap_end
.bss
.balign 4096
heap_start:
    .space 0x8000000
heap_end:
