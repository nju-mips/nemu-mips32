#include "x86.h"
#if CONFIG_JIT

// Reject unsupported encodings before emitting any partial instruction.
static bool special(emitter_t *e, Inst i, uint32_t pc) {
  int d = i.rd, s = i.rs, t = i.rt;
  if (i.val == 0) return true;
  if (i.func < 8) {
    bool variable = i.func & 4;
    static const enum shift_op shifts[] = {[0] = SHL, [2] = SHR, [3] = SAR};
    unsigned kind = i.func & 3;
    unsigned rotate = variable ? i.shamt : s;
    if (kind == 1 || (rotate && (kind != 2 || rotate != 1))) return false;
    x86_shift(e, rotate ? ROR : shifts[kind], d, t, variable ? s : i.shamt,
              variable);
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
  case 0x11:
  case 0x13: // mthi, mtlo
    if (d || t) return false;
    x86_move(e, i.func == 0x11 ? REG_HI : REG_LO, s);
    return true;
  case 0x18:
  case 0x19: // mult, multu
    if (d) return false;
    x86_mult(e, s, t, i.func == 0x18, 0);
    return true;
  case 0x1a:
  case 0x1b:
    if (d) return false;
    x86_div(e, s, t, i.func == 0x1a);
    return true;
  case 0x20:
  case 0x22: x86_checked(e, pc, d, s, t, false, i.func == 0x22); return true;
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

static bool special2(emitter_t *e, Inst i) {
  if (i.shamt) return false;
  switch (i.func) {
  case 0:
  case 1:
  case 4:
  case 5: // madd[u], msub[u]
    if (i.rd) return false;
    x86_mult(e, i.rs, i.rt, !(i.func & 1), i.func < 4 ? 1 : -1);
    return true;
  case 2: x86_alu(e, MUL, i.rd, i.rs, i.rt); return true;
  case 32:
  case 33: x86_count_leading(e, i.rd, i.rs, i.func == 33); return true;
  default: return false;
  }
}

static bool special3(emitter_t *e, Inst i) {
  int shift = i.shamt;
  switch (i.func) {
  case 0: // ext
    x86_extract(e, i.rt, i.rs, shift, UINT32_MAX >> (31 - i.rd));
    return true;
  case 4: // ins
    if (shift > i.rd) return false;
    x86_insert(e, i.rt, i.rs, shift,
               (UINT32_MAX >> (31 - i.rd)) & (UINT32_MAX << shift));
    return true;
  case 32:
    if (shift == 2)
      x86_wsbh(e, i.rd, i.rt);
    else if (shift == 16 || shift == 24)
      x86_extend(e, i.rd, i.rt, shift == 16 ? 1 : 2);
    else
      return false;
    return true;
  default: return false;
  }
}

static bool sequential(emitter_t *e, Inst i, uint32_t pc) {
  static const enum alu_op immediate[] = {ADD, SLT, SLTU, AND, OR, XOR};
  switch (i.op) {
  case 0: return special(e, i, pc);
  case 8: x86_checked(e, pc, i.rt, i.rs, i.simm, true, false); return true;
  case 0x09 ... 0x0e: // addiu, slti, sltiu, andi, ori, xori
    x86_imm(e, immediate[i.op - 9], i.rt, i.rs, i.op >= 0x0c ? i.uimm : i.simm);
    return true;
  case 0x0f: // lui
    if (i.rs) return false;
    x86_constant(e, i.rt, (uint32_t)i.uimm << 16);
    return true;
  case 0x11:
    switch (i.fmt) {
    case 0: case 3: // mfc1, mfhc1
    case 4: case 7: // mtc1, mthc1
      if (i.val & 0x7ff) return false;
      x86_fpu_transfer(e, pc, i.rt, i.fs | (i.fmt & 1), i.fmt & 4);
      return true;
    case FPU_FMT_S:
    case FPU_FMT_D:
      if (i.func != 6 || i.ft) return false;
      if (i.fmt == FPU_FMT_D && ((i.fs | i.fd) & 1)) return false;
      x86_fpu_move(e, pc, i.fd, i.fs, i.fmt == FPU_FMT_D);
      return true;
    default: return false;
    }
  case 0x1c: return special2(e, i);
  case 0x1f: return special3(e, i);
  case 0x30: // ll and sc use the same memory semantics as exec/memory.h
  case 0x38:
    x86_memory(e, pc, i.rs, i.simm, i.rt, 4, i.op == 0x38, false);
    if (i.op == 0x38) x86_constant(e, i.rt, 1);
    return true;
  case 0x22: // lwl at byte 3 and lwr at byte 0 read a complete word.
  case 0x26: // Other offsets need the original instruction's merge semantics.
    x86_memory(e, pc, i.rs, i.simm - (i.op == 0x22 ? 3 : 0), i.rt, 4,
               false, false);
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

// Fuse a known NOP only when interrupts are disabled. Otherwise return
// to the dispatcher with the branch target and delay-slot state intact.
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
  case 1: // bltz, bgez, bltzal, bgezal
    if (i.rt & ~0x11) return false;
    if (i.rt & 0x10) x86_constant(e, R_ra, next);
    cond = (i.rt & 1) ? GE : LT;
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

// Raise the diagnostic only when execution reaches the instruction.
// Translation may have looked ahead past a fault or a write to code.
static void unsupported(Inst i) {
  eprintf("JIT unsupported instruction at pc=%08x instr=%08x\n", cpu.pc, i.val);
  exit(EXIT_FAILURE);
}

uint32_t jit_translate(emitter_t *e, const jit_cache_t *cache) {
  uint32_t pc = e->start;
  unsigned limit = e->single ? 1 : MAX_INSNS;
  for (unsigned n = 0; n < limit && (e->single || direct(pc)); n++, pc += 4) {
    if (!e->single) e->inst = fetch(cache, pc);
    Inst i = e->inst;
    if (sequential(e, i, pc)) continue;
    e->delay = e->single || !direct(pc + 4) || fetch(cache, pc + 4).val;
    if (branch(e, i, pc)) return pc + (e->delay ? 4 : 8);
    jit_helper_t helper = jit_select_helper(i);
    x86_helper(e, pc, helper ? helper : unsupported);
    return pc + 4;
  }
  x86_jump(e, pc, pc);
  return pc;
}
#endif
