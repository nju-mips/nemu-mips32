#pragma once
#include "ir/ir.h"
#if CONFIG_JIT

// The translator specifies guest operations. All native register choices,
// instruction encodings and jump patching are private to the emitter.
typedef struct {
  uint8_t *out, *limit;
  jit_cache_t *cache;
  uint32_t start;
  bool single, delay;
  Inst inst;
  uint8_t *saved_at;
  int saved_reg;
  unsigned alignment[IR_TEMP + 1];
  unsigned nslow, spill;
  bool extend, flags_only;
  uint8_t *loop;
  unsigned nexits;
  struct {
    uint8_t *disp;
    uint32_t end, target;
    unsigned predicate, value;
  } exits[MAX_INSNS / 2];
  struct {
    uint8_t *fault, *invalidate, *access;
    uint32_t pc;
    unsigned spill;
    Inst inst;
  } slow[MAX_INSNS];
} emitter_t;

enum { BLOCK_ALIGN = 64, TAG_BYTES = 12 };
enum { REG_HI = 32, REG_LO, REG_BIAS = 64 };

void x86_history(emitter_t *e);
void x86_finish_exits(emitter_t *e);
void x86_finish_memory(emitter_t *e);
void x86_link_block(jit_cache_t *cache, jit_block_t *block);
void x86_stubs(emitter_t *e);
uint8_t *x86_entry(emitter_t *e);
void x86_helper(emitter_t *e, uint32_t pc, jit_helper_t fn);
void x86_jump(emitter_t *e, uint32_t end, uint32_t target);
void x86_jump_reg(emitter_t *e, uint32_t end, int reg);
void x86_predicate_branch(emitter_t *e, uint32_t end, uint32_t target,
                          bool is_unsigned, bool invert);
void x86_branch(emitter_t *e, uint32_t end, uint32_t target,
                enum condition cond, int lhs, int rhs);
void x86_constant(emitter_t *e, int dest, uint32_t value);
void x86_fpu_transfer(emitter_t *e, uint32_t pc, int gpr, int fpr, bool to_fp);
void x86_fpu_move(emitter_t *e, uint32_t pc, int dst, int src, bool wide);
void x86_move(emitter_t *e, int dest, int src);
void x86_cmov(emitter_t *e, int dest, int src, int test, bool nonzero);
void x86_imm(emitter_t *e, enum alu_op op, int dest, int src, uint32_t value);
void x86_scaled_add(emitter_t *e, int dest, int base, int index, int scale);
void x86_alu(emitter_t *e, enum alu_op op, int dest, int lhs, int rhs);
void x86_shift(emitter_t *e, enum shift_op op, int dest, int src, int amount,
               bool variable);
void x86_mult(emitter_t *e, int lhs, int rhs, bool is_signed, int accumulate);
void x86_div(emitter_t *e, int lhs, int rhs, bool is_signed);
void x86_checked(emitter_t *e, uint32_t pc, int dest, int lhs, int rhs,
                 bool immediate, bool subtract);
void x86_count_leading(emitter_t *e, int dest, int src, bool ones);
void x86_extract(emitter_t *e, int dest, int src, int shift, uint32_t mask);
void x86_insert(emitter_t *e, int dest, int src, int shift, uint32_t mask);
void x86_extend(emitter_t *e, int dest, int src, int width);
void x86_wsbh(emitter_t *e, int dest, int src);
void x86_memory(emitter_t *e, uint32_t pc, int base, int offset, int data,
                int width, bool store, bool sign_extend);

uint32_t jit_translate(emitter_t *e, const jit_cache_t *cache);
#endif
