#include "x86.h"
#if HAVE_BLOCK_JIT

// Only emit a complete instruction. Reserved fields, trapping operations,
// and unsupported instructions must reach the interpreter unchanged.
static bool special(emitter_t *e, Inst i) {
  int d = i.rd, s = i.rs, t = i.rt;
  if (i.val == 0) return true;
  if (i.func < 8) {
    bool variable = i.func & 4;
    static const enum shift_op shifts[] = {[0] = SHL, [2] = SHR, [3] = SAR};
    unsigned kind = i.func & 3;
    if (kind == 1 || (variable ? i.shamt : s)) return false;
    x86_shift(e, shifts[kind], d, t, variable ? s : i.shamt, variable);
    return true;
  }
  if (i.shamt) return false;
  enum alu_op op;
  switch (i.func) {
  case 0x0a:
  case 0x0b: // movz, movn
    x86_cmov(e, d, s, t, i.func == 0x0b);
    return true;
  case 0x10:
  case 0x12: // mfhi, mflo
    if (s || t) return false;
    x86_move(e, d, i.func == 0x10 ? REG_HI : REG_LO);
    return true;
  case 0x18:
  case 0x19: // mult, multu
    if (d) return false;
    x86_mult(e, s, t, i.func == 0x18);
    return true;
  case 0x21: op = ADD; break; // addu
  case 0x23: op = SUB; break; // subu
  case 0x24: op = AND; break;
  case 0x25: op = OR; break;
  case 0x26: op = XOR; break;
  case 0x27: op = NOR; break;
  case 0x2a: op = SLT; break;
  case 0x2b: op = SLTU; break;
  default: return false;
  }
  x86_alu(e, op, d, s, t);
  return true;
}

static bool sequential(emitter_t *e, Inst i, uint32_t pc) {
  static const enum alu_op immediate[] = {ADD, SLT, SLTU, AND, OR, XOR};
  switch (i.op) {
  case 0: return special(e, i);
  case 0x09 ... 0x0e: // addiu, slti, sltiu, andi, ori, xori
    x86_imm(e, immediate[i.op - 9], i.rt, i.rs, i.op >= 0x0c ? i.uimm : i.simm);
    return true;
  case 0x0f: // lui
    if (i.rs) return false;
    x86_constant(e, i.rt, (uint32_t)i.uimm << 16);
    return true;
  case 0x1c: // SPECIAL2 mul
    if (i.func != 2 || i.shamt) return false;
    x86_alu(e, MUL, i.rd, i.rs, i.rt);
    return true;
  case 0x20:
  case 0x21:
  case 0x23: // lb, lh, lw
  case 0x24:
  case 0x25: // lbu, lhu
  case 0x28:
  case 0x29:
  case 0x2b: // sb, sh, sw
    x86_memory(e, pc, i.rs, i.simm, i.rt, (i.op & 3) + 1, i.op & 8,
               !(i.op & 4));
    return true;
  default: return false;
  }
}

// The caller has verified that the delay slot is a NOP. Otherwise the
// interpreter handles both instructions, including any BD exception.
static bool branch(emitter_t *e, Inst i, uint32_t pc) {
  uint32_t next = pc + 8;
  enum condition cond;
  int rhs = 0;
  switch (i.op) {
  case 0: // jr, jalr
    if (i.rt || i.shamt) return false;
    if (i.func == 9 && i.rd != i.rs)
      x86_constant(e, i.rd, next);
    else if (i.func != 8 || i.rd)
      return false;
    x86_jump_reg(e, next, i.rs);
    return true;
  case 1: // bltz, bgez
    if (i.rt > 1) return false;
    cond = i.rt ? GE : LT;
    break;
  case 2:
  case 3: // j, jal
    if (i.op == 3) x86_constant(e, R_ra, next);
    x86_jump(e, next, (pc & 0xf0000000u) | (i.addr << 2));
    return true;
  case 4:
  case 5: // beq, bne
    cond = i.op == 4 ? EQ : NE;
    rhs = i.rt;
    break;
  case 6:
  case 7: // blez, bgtz
    if (i.rt) return false;
    cond = i.op == 6 ? LE : GT;
    break;
  default: return false;
  }
  x86_branch(e, next, pc + 4 + i.simm * 4, cond, i.rs, rhs);
  return true;
}

uint32_t jit_translate(emitter_t *e, const uint8_t *ram) {
  uint32_t pc = e->start;
  for (unsigned n = 0; n < MAX_INSNS && direct(pc); n++, pc += 4) {
    Inst i = fetch(ram, pc);
    if (sequential(e, i, pc)) continue;
    if (direct(pc + 4) && !fetch(ram, pc + 4).val && branch(e, i, pc))
      return pc + 8;
    x86_fallback(e, pc);
    return pc;
  }
  x86_jump(e, pc, pc);
  return pc;
}
#endif
