#include "ir.h"
#if CONFIG_JIT

static enum ir_kind special(ir_insn_t *op, Inst i) {
  op->dst = i.rd;
  if (!i.val) return IR_NOP;
  if (i.func < 8) {
    bool variable = i.func & 4;
    static const enum shift_op shifts[] = {[0] = SHL, [2] = SHR, [3] = SAR};
    unsigned kind = i.func & 3;
    unsigned rotate = variable ? i.shamt : i.rs;
    if (kind == 1 || (rotate && (kind != 2 || rotate != 1))) return IR_HELPER;
    op->shift = rotate ? ROR : shifts[kind];
    op->lhs = i.rt;
    op->rhs = variable ? i.rs : 0;
    op->imm = i.shamt;
    return variable ? IR_SHIFT_VAR : IR_SHIFT;
  }
  if (i.shamt) return IR_HELPER;
  switch (i.func) {
  case 8: return i.rt || i.rd ? IR_HELPER : IR_JUMP_REG;
  case 9: return i.rt || i.rd == i.rs ? IR_HELPER : IR_JUMP_REG;
  case 10:
  case 11: return IR_CMOV;
  case 16:
  case 18: return i.rs || i.rt ? IR_HELPER : IR_HILO;
  case 17:
  case 19: return i.rd || i.rt ? IR_HELPER : IR_HILO;
  case 24:
  case 25: return i.rd ? IR_HELPER : IR_MULT;
  case 26:
  case 27: return i.rd ? IR_HELPER : IR_DIV;
  case 0x20:
  case 0x22: return IR_CHECKED;
  case 0x21: op->alu = ADD; break;
  case 0x23: op->alu = SUB; break;
  case 0x24: op->alu = AND; break;
  case 0x25: op->alu = OR; break;
  case 0x26: op->alu = XOR; break;
  case 0x27: op->alu = NOR; break;
  case 0x2a: op->alu = SLT; break;
  case 0x2b: op->alu = SLTU; break;
  default: return IR_HELPER;
  }
  return IR_ALU;
}

static enum ir_kind cop1(Inst i) {
  switch (i.fmt) {
  case 0:
  case 3:
  case 4:
  case 7: return (i.val & 0x7ff) ? IR_HELPER : IR_FP_TRANSFER;
  case FPU_FMT_S:
  case FPU_FMT_D:
    if (i.func != 6 || i.ft) return IR_HELPER;
    if (i.fmt == FPU_FMT_D && ((i.fs | i.fd) & 1)) return IR_HELPER;
    return IR_FP_MOVE;
  default: return IR_HELPER;
  }
}

static enum ir_kind decode(ir_insn_t *op, Inst i, uint32_t pc) {
  static const enum alu_op immediate[] = {ADD, SLT, SLTU, AND, OR, XOR};
  *op = (ir_insn_t){.raw = i, .dst = i.rt, .lhs = i.rs, .rhs = i.rt};
  switch (i.op) {
  case 0: return special(op, i);
  case 1:
    if (i.rt & ~0x11) return IR_HELPER;
    op->cond = (i.rt & 1) ? GE : LT;
    op->rhs = 0;
    break;
  case 2:
  case 3:
    op->imm = (pc & 0xf0000000u) | (i.addr << 2);
    op->dst = i.op == 3 ? R_ra : 0;
    return IR_JUMP;
  case 4:
  case 5: op->cond = i.op == 4 ? EQ : NE; break;
  case 6:
  case 7:
    if (i.rt) return IR_HELPER;
    op->cond = i.op == 6 ? LE : GT;
    break;
  case 8: return IR_CHECKED;
  case 9 ... 14:
    op->alu = immediate[i.op - 9];
    op->rhs = 0;
    op->imm = i.op >= 12 ? i.uimm : i.simm;
    return IR_IMM;
  case 15:
    if (i.rs) return IR_HELPER;
    op->rhs = 0;
    op->imm = (uint32_t)i.uimm << 16;
    return IR_CONST;
  case 0x11: return cop1(i);
  case 0x1c:
    if (i.shamt) return IR_HELPER;
    switch (i.func) {
    case 0:
    case 1:
    case 4:
    case 5: return i.rd ? IR_HELPER : IR_MULT;
    case 2:
      op->dst = i.rd;
      op->alu = MUL;
      return IR_ALU;
    case 32:
    case 33: return IR_CLZ;
    default: return IR_HELPER;
    }
  case 0x1f:
    if (!i.func) return IR_EXT;
    if (i.func == 4 && i.shamt <= i.rd) return IR_INS;
    if (i.func == 32 && (i.shamt == 2 || i.shamt == 16 || i.shamt == 24))
      return IR_BSHFL;
    return IR_HELPER;
  case 0x20 ... 0x26:
  case 0x30: op->rhs = 0; return IR_LOAD;
  case 0x28:
  case 0x29:
  case 0x2b:
  case 0x38: return IR_STORE;
  default: return IR_HELPER;
  }
  op->dst = i.op == 1 && (i.rt & 16) ? R_ra : 0;
  op->imm = pc + 4 + i.simm * 4;
  return IR_BRANCH;
}

void ir_decode(ir_block_t *block, const jit_cache_t *cache, uint32_t start,
               bool single, Inst first, unsigned limit) {
  block->start = start;
  block->count = 0;
  block->local = block->limit = 0;
  block->live_in = false;
  block->delay = false;
  uint32_t pc = start;
  do {
    ir_insn_t *op = &block->insn[block->count++];
    Inst i = single ? first : fetch(cache, pc);
    op->kind = decode(op, i, pc);
    pc += 4;
    if (op->kind == IR_HELPER) break;
    if (op->kind == IR_BRANCH || op->kind == IR_JUMP ||
        op->kind == IR_JUMP_REG) {
      // Only a known NOP slot can be consumed without a dispatch boundary.
      block->delay = single || !direct(pc) || fetch(cache, pc).val;
      if (!block->delay) pc += 4;
      break;
    }
  } while (!single && block->count < limit && direct(pc));
  block->end = pc;
}
#endif
