#include "passes.h"
#if CONFIG_JIT_OPT

static void constant(ir_insn_t *op, uint32_t value) {
  op->kind = IR_CONST;
  op->imm = value;
  op->lhs = op->rhs = 0;
}

static void move(ir_insn_t *op, unsigned src) {
  op->kind = IR_MOVE;
  op->lhs = src;
  op->rhs = 0;
}

// Only non-trapping arithmetic is folded, with MIPS32 wraparound.
static uint32_t eval(enum alu_op alu, uint32_t a, uint32_t b) {
  switch (alu) {
  case ADD: return a + b;
  case SUB: return a - b;
  case AND: return a & b;
  case OR: return a | b;
  case XOR: return a ^ b;
  case NOR: return ~(a | b);
  case SLT: return (int32_t)a < (int32_t)b;
  case SLTU: return a < b;
  case MUL: return a * b;
  }
  abort();
}

static uint32_t shift(enum shift_op kind, uint32_t a, unsigned n) {
  switch (kind) {
  case SHL: return a << n;
  case SHR: return a >> n;
  case SAR: return (int32_t)a >> n;
  case ROR: return (a >> n) | (a << ((-n) & 31));
  }
  abort();
}

static bool taken(enum condition cond, int32_t a, int32_t b) {
  switch (cond) {
  case EQ: return a == b;
  case NE: return a != b;
  case LT: return a < b;
  case GE: return a >= b;
  case LE: return a <= b;
  case GT: return a > b;
  }
  abort();
}

static void simplify(ir_insn_t *op, uint32_t known, const uint32_t *value) {
  bool left = known & (1u << op->lhs), right = known & (1u << op->rhs);
  if (op->kind == IR_SHIFT_VAR && right) {
    op->kind = IR_SHIFT;
    op->imm = value[op->rhs] & 31;
    op->rhs = 0;
  }
  if (op->kind == IR_SHIFT) {
    if (left)
      constant(op, shift(op->shift, value[op->lhs], op->imm));
    else if (!op->imm)
      move(op, op->lhs);
    return;
  }
  if (op->kind == IR_ALU) {
    if (left && right) {
      constant(op, eval(op->alu, value[op->lhs], value[op->rhs]));
      return;
    }
    if (op->lhs == op->rhs) {
      if (op->alu == OR || op->alu == AND)
        move(op, op->lhs);
      else if (op->alu == SUB || op->alu == XOR || op->alu == SLT ||
               op->alu == SLTU)
        constant(op, 0);
      return;
    }
    if (op->alu == NOR || op->alu == MUL) return;
    if (right) {
      op->imm = value[op->rhs];
      if (op->alu == SUB) {
        op->alu = ADD;
        op->imm = -op->imm;
      }
    } else if (left && (op->alu == ADD || op->alu == AND || op->alu == OR ||
                        op->alu == XOR)) {
      op->imm = value[op->lhs];
      op->lhs = op->rhs;
      left = false;
    } else
      return;
    op->rhs = 0;
    op->kind = IR_IMM;
  }
  if (op->kind != IR_IMM) return;
  if (left) {
    constant(op, eval(op->alu, value[op->lhs], op->imm));
  } else if (!op->imm) {
    if (op->alu == AND || op->alu == SLTU)
      constant(op, 0);
    else if (op->alu != SLT)
      move(op, op->lhs);
  } else if (op->imm == UINT32_MAX) {
    if (op->alu == AND)
      move(op, op->lhs);
    else if (op->alu == OR)
      constant(op, UINT32_MAX);
  }
}

void ir_propagate(ir_block_t *block) {
  uint32_t known = 1; // $zero
  uint32_t value[32] = {0};
  for (unsigned n = 0; n < block->count; n++) {
    ir_insn_t *op = &block->insn[n];
    if (op->kind == IR_NOP) continue;
    if (op->kind == IR_BRANCH && !op->dst) {
      if (op->lhs == op->rhs ||
          ((known & (1u << op->lhs)) && (known & (1u << op->rhs)))) {
        if (!taken(op->cond, value[op->lhs], value[op->rhs]))
          op->imm = block->start + n * 4 + 8;
        op->kind = IR_JUMP;
      }
      break;
    }
    if (ir_store_only(op)) continue;
    if (!ir_pure(op)) {
      if (op->kind == IR_LOAD || op->kind == IR_STORE) {
        if (op->dst) known &= ~(1u << op->dst);
      } else
        known = 1;
      continue;
    }
    if (!op->dst) {
      op->kind = IR_NOP;
      continue;
    }
    simplify(op, known, value);
    uint32_t bit = 1u << op->dst;
    if (op->kind == IR_CONST) {
      if ((known & bit) && value[op->dst] == op->imm) op->kind = IR_NOP;
      value[op->dst] = op->imm;
      known |= bit;
    } else if (op->kind == IR_MOVE && op->dst == op->lhs) {
      op->kind = IR_NOP;
    } else
      known &= ~bit;
  }
}
#endif
