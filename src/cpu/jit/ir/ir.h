#pragma once
#include "../internal.h"
#if CONFIG_JIT

enum alu_op { ADD, SUB, AND, OR, XOR, NOR, SLT, SLTU, MUL };
enum shift_op { SHL, SHR, SAR, ROR };
enum condition { EQ, NE, LT, GE, LE, GT };

// Keep one record per guest instruction, including eliminated writes.
// Its index still determines the fault PC, history and Count increment.
// Pure operations come first and terminators last. The middle group may
// fault, access memory, or have other architectural side effects.
enum ir_kind {
  IR_NOP,
  IR_CONST,
  IR_MOVE,
  IR_ALU,
  IR_IMM,
  IR_SHIFT,
  IR_SHIFT_VAR,
  IR_SCALED_ADD,
  IR_LOAD,
  IR_STORE,
  IR_CHECKED,
  IR_CMOV,
  IR_HILO,
  IR_MULT,
  IR_DIV,
  IR_CLZ,
  IR_EXT,
  IR_INS,
  IR_BSHFL,
  IR_FP_TRANSFER,
  IR_FP_MOVE,
  IR_BRANCH,
  IR_CMP_BRANCH,
  IR_JUMP,
  IR_JUMP_REG,
  IR_HELPER
};

typedef struct {
  Inst raw;
  enum ir_kind kind;
  uint8_t dst, lhs, rhs;
  union {
    enum alu_op alu;
    enum shift_op shift;
    enum condition cond;
  };
  uint32_t imm;
} ir_insn_t;

enum { IR_TEMP = 34 };

typedef struct {
  ir_insn_t insn[MAX_INSNS];
  unsigned count;
  uint32_t start, end;
  bool delay;
  unsigned local, limit;
  bool live_in;
} ir_block_t;

static inline bool ir_pure(const ir_insn_t *op) {
  return op->kind <= IR_SCALED_ADD;
}

static inline bool ir_store_only(const ir_insn_t *op) {
  // SC also writes its success bit back to rt.
  return op->kind == IR_STORE && op->raw.op != 0x38;
}

void ir_decode(ir_block_t *block, const jit_cache_t *cache, uint32_t start,
               bool single, Inst first, unsigned limit);
#if CONFIG_JIT_OPT
void ir_optimize(ir_block_t *block);
#endif
#endif
