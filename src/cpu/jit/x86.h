#pragma once
#include "internal.h"
#if HAVE_BLOCK_JIT

// The translator specifies guest operations. All native register choices,
// instruction encodings and jump patching are private to the emitter.
typedef struct {
  uint8_t *out, *limit;
  uint32_t start;
} emitter_t;

enum alu_op { ADD, SUB, AND, OR, XOR, NOR, SLT, SLTU, MUL };
enum shift_op { SHL, SHR, SAR };
enum condition { EQ, NE, LT, GE, LE, GT };
enum { REG_HI = 32, REG_LO, REG_BIAS = 64 };

void x86_return(emitter_t *e);
uint8_t *x86_entry(emitter_t *e);
void x86_fallback(emitter_t *e, uint32_t pc);
void x86_jump(emitter_t *e, uint32_t end, uint32_t target);
void x86_jump_reg(emitter_t *e, uint32_t end, int reg);
void x86_branch(emitter_t *e, uint32_t end, uint32_t target,
                enum condition cond, int lhs, int rhs);
void x86_constant(emitter_t *e, int dest, uint32_t value);
void x86_move(emitter_t *e, int dest, int src);
void x86_cmov(emitter_t *e, int dest, int src, int test, bool nonzero);
void x86_imm(emitter_t *e, enum alu_op op, int dest, int src, uint32_t value);
void x86_alu(emitter_t *e, enum alu_op op, int dest, int lhs, int rhs);
void x86_shift(emitter_t *e, enum shift_op op, int dest, int src, int amount,
               bool variable);
void x86_mult(emitter_t *e, int lhs, int rhs, bool is_signed);
void x86_memory(emitter_t *e, uint32_t pc, int base, int offset, int data,
                int width, bool store, bool sign_extend);

uint32_t jit_translate(emitter_t *e, const uint8_t *ram);
#endif
