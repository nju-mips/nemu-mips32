#include "emit.h"
#if CONFIG_JIT

void x86_constant(emitter_t *e, int dest, uint32_t value) {
  if (!dest) return;
  if (host(dest)) {
    if (!value) {
      operand(e, 0x31, host(dest), dest);
      return;
    }
    if (host(dest) >= 8) emit(0x41);
    emit(0xb8 + (host(dest) & 7));
  } else
    operand(e, 0xc7, 0, dest);
  imm(e, value);
}

void x86_move(emitter_t *e, int dest, int src) {
  if (!dest || dest == src) return;
  if (host(dest))
    operand(e, 0x8b, host(dest), src);
  else if (host(src))
    operand(e, 0x89, host(src), dest);
  else {
    load(e, src);
    save(e, dest);
  }
}

void x86_cmov(emitter_t *e, int dest, int src, int test, bool nonzero) {
  load(e, dest);
  operand(e, 0x83, 7, test);
  emit(0); // cmp [test],0
  operand(e, nonzero ? 0x0f45 : 0x0f44, 0, src);
  save(e, dest);
}

static void finish_alu(emitter_t *e, enum alu_op op, int dest) {
  if (e->flags_only) return;
  if (op == SLT || op == SLTU) {
    emit(0x0f, op == SLTU ? 0x92 : 0x9c, 0xc0); // setb/setl al
    emit(0x0f, 0xb6, 0xc0);                     // movzx eax,al
  }
  if (op == NOR) emit(0xf7, 0xd0); // not eax
  save(e, dest);
}

static bool compare_op(enum alu_op op) { return op == SLT || op == SLTU; }

void x86_imm(emitter_t *e, enum alu_op op, int dest, int src, uint32_t value) {
  static const uint8_t group[] = {
      [ADD] = 0, [AND] = 4, [OR] = 1, [XOR] = 6, [SLT] = 7, [SLTU] = 7};
  if (!dest) return;
  if (!src && !compare_op(op)) {
    x86_constant(e, dest, op == AND ? 0 : value);
    return;
  }
  bool short_imm = (int32_t)value == (int8_t)value;
  if (op == ADD && dest != src && host(src)) {
    int b = host(src), d = host(dest);
    int rex = (d >= 8 ? 4 : 0) | (b >= 8);
    if (rex) emit(0x40 | rex);
    emit(0x8d, (short_imm ? 0x40 : 0x80) | ((d & 7) << 3) | (b & 7));
    if ((b & 7) == 4) emit(0x24);
  } else if ((host(dest) || dest == src) && !compare_op(op)) {
    x86_move(e, dest, src);
    operand(e, short_imm ? 0x83 : 0x81, group[op], dest);
  } else if (compare_op(op)) {
    operand(e, short_imm ? 0x83 : 0x81, group[op], src);
  } else {
    load(e, src);
    emit(short_imm ? 0x83 : 0x81, 0xc0 | (group[op] << 3));
  }
  if (short_imm)
    emit(value);
  else
    imm(e, value);
  if ((!host(dest) && dest != src) || compare_op(op)) finish_alu(e, op, dest);
}

void x86_alu(emitter_t *e, enum alu_op op, int dest, int lhs, int rhs) {
  static const uint16_t opcode[] = {
      [ADD] = 0x03, [SUB] = 0x2b, [AND] = 0x23,  [OR] = 0x0b,   [XOR] = 0x33,
      [NOR] = 0x0b, [SLT] = 0x3b, [SLTU] = 0x3b, [MUL] = 0x0faf};
  if (!dest) return;
  if ((!lhs || !rhs) && (op == OR || op == ADD || op == XOR)) {
    x86_move(e, dest, lhs ? lhs : rhs);
    return;
  }
  if ((!lhs && op == SUB) || ((!lhs || !rhs) && op == NOR)) {
    int src = lhs ? lhs : rhs;
    int ext = op == SUB ? 3 : 2;
    if (host(dest)) {
      x86_move(e, dest, src);
      operand(e, 0xf7, ext, dest);
    } else {
      load(e, src);
      emit(0xf7, 0xc0 | (ext << 3));
      save(e, dest);
    }
    return;
  }
  if (op == ADD && host(lhs) && host(rhs) && dest != lhs && dest != rhs) {
    x86_scaled_add(e, dest, lhs, rhs, 0);
    return;
  }
  if (compare_op(op) && host(lhs)) {
    operand(e, opcode[op], host(lhs), rhs);
  } else if (host(dest) && !compare_op(op) && (dest != rhs || op != SUB)) {
    // Commutative operations can use either input as their destination.
    if (dest == rhs) {
      rhs = lhs;
      lhs = dest;
    }
    x86_move(e, dest, lhs);
    operand(e, opcode[op], host(dest), rhs);
    if (op == NOR) operand(e, 0xf7, 2, dest);
    return;
  } else {
    load(e, lhs);
    operand(e, opcode[op], 0, rhs);
  }
  finish_alu(e, op, dest);
}

void x86_scaled_add(emitter_t *e, int dest, int base, int index, int scale) {
  int d = host(dest), b = host(base), x = host(index);
  if (!b) load(e, base);
  if (!x) {
    operand(e, 0x8b, 1, index);
    x = 1;
  }
  // LEA r32,[base + index*scale]. rbp/r13 require an explicit displacement.
  unsigned rex = (d >= 8 ? 4 : 0) | (x >= 8 ? 2 : 0) | (b >= 8);
  if (rex) emit(0x40 | rex);
  bool disp = (b & 7) == 5;
  emit(0x8d, (disp ? 0x44 : 0x04) | ((d & 7) << 3),
       (scale << 6) | ((x & 7) << 3) | (b & 7));
  if (disp) emit(0);
  if (!d) save(e, dest);
}

void x86_shift(emitter_t *e, enum shift_op op, int dest, int src, int amount,
               bool variable) {
  static const uint8_t group[] = {[SHL] = 4, [SHR] = 5, [SAR] = 7, [ROR] = 1};
  if (!dest) return;
  if (variable && op != ROR && host(amount) && __builtin_cpu_supports("bmi2")) {
    // BMI2 SHLX/SHRX/SARX encode the count in inverted VEX.vvvv.
    int d = host(dest), s = host(src);
    emit(0xc4, 0xe2 ^ (d >= 8 ? 0x80 : 0) ^ (s >= 8 ? 0x20 : 0),
         ((15 - host(amount)) << 3) | (op == SHL   ? 1
                                       : op == SHR ? 3
                                                   : 2),
         0xf7);
    if (s)
      emit(0xc0 | ((d & 7) << 3) | (s & 7));
    else
      emit(0x47 | ((d & 7) << 3), reg(src));
    if (!d) save(e, dest);
    return;
  }
  if (variable) operand(e, 0x8b, 1, amount);
  unsigned opcode = variable ? 0xd3 : 0xc1;
  if (host(dest)) {
    x86_move(e, dest, src);
    operand(e, opcode, group[op], dest);
  } else {
    load(e, src);
    emit(opcode, 0xc0 | (group[op] << 3));
  }
  if (!variable) emit(amount);
  if (!host(dest)) save(e, dest);
}

void x86_mult(emitter_t *e, int lhs, int rhs, bool is_signed, int accumulate) {
  load(e, lhs);
  emit(0x52);                               // push rdx (trace pointer)
  operand(e, 0xf7, is_signed ? 5 : 4, rhs); // edx:eax = product
  if (accumulate) {
    // Add/subtract the 64-bit product with carry/borrow into HI.
    emit(accumulate > 0 ? 0x01 : 0x29, 0x47, reg(REG_LO));
    emit(accumulate > 0 ? 0x11 : 0x19, 0x57, reg(REG_HI));
  } else {
    save(e, REG_LO);
    emit(0x89, 0x57, reg(REG_HI));
  }
  emit(0x5a); // pop rdx
}

void x86_div(emitter_t *e, int lhs, int rhs, bool is_signed) {
  load(e, lhs);
  operand(e, 0x8b, 1, rhs); // mov ecx, divisor
  emit(0x85, 0xc9, 0x75, 0);
  uint8_t *nonzero = e->out - 1;
  // On zero divisor keep the dividend in HI. LO is -1 or +1.
  save(e, REG_HI);
  if (is_signed) {
    emit(0xc1, 0xf8, 31, 0x83, 0xc8, 1, 0xf7, 0xd8);
    save(e, REG_LO);
  } else
    x86_constant(e, REG_LO, UINT32_MAX);
  emit(0xeb, 0);
  uint8_t *done = e->out - 1;
  patch_skip(e, nonzero);
  emit(0x52); // push rdx
  if (is_signed) {
    // Widen before division so INT32_MIN / -1 never faults on the host.
    emit(0x48, 0x98, 0x48, 0x63, 0xc9, 0x48, 0x99, 0x48, 0xf7, 0xf9);
  } else
    emit(0x31, 0xd2, 0xf7, 0xf1);
  save(e, REG_LO);
  emit(0x89, 0x57, reg(REG_HI), 0x5a);
  patch_skip(e, done);
}

static void overflow(Inst inst) { raise_exception(EXC_OV); }

void x86_checked(emitter_t *e, uint32_t pc, int dest, int lhs, int rhs,
                 bool immediate, bool subtract) {
  load(e, lhs);
  if (immediate) {
    emit(0x05);
    imm(e, rhs);
  } else
    operand(e, subtract ? 0x2b : 0x03, 0, rhs);
  emit(0x71, 0); // jno: suppress the register write on overflow
  uint8_t *ok = e->out - 1;
  x86_helper(e, pc, overflow);
  patch_skip(e, ok);
  save(e, dest);
}

void x86_count_leading(emitter_t *e, int dest, int src, bool ones) {
  load(e, src);
  if (ones) emit(0xf7, 0xd0);
  emit(0xb9);
  imm(e, UINT32_MAX);
  emit(0x0f, 0xbd, 0xc0, 0x0f, 0x44, 0xc1); // bsr, substitute -1 on zero
  emit(0xb9);
  imm(e, 31);
  emit(0x29, 0xc1, 0x89, 0xc8); // eax = 31 - highest set bit
  save(e, dest);
}

void x86_extract(emitter_t *e, int dest, int src, int shift, uint32_t mask) {
  load(e, src);
  emit(0xc1, 0xe8, shift, 0x25);
  imm(e, mask);
  save(e, dest);
}

void x86_insert(emitter_t *e, int dest, int src, int shift, uint32_t mask) {
  load(e, src);
  emit(0xc1, 0xe0, shift, 0x25);
  imm(e, mask);
  operand(e, 0x8b, 1, dest);
  emit(0x81, 0xe1);
  imm(e, ~mask);
  emit(0x09, 0xc8);
  save(e, dest);
}

void x86_extend(emitter_t *e, int dest, int src, int width) {
  load(e, src);
  emit(0x0f, width == 1 ? 0xbe : 0xbf, 0xc0);
  save(e, dest);
}

void x86_wsbh(emitter_t *e, int dest, int src) {
  load(e, src);
  emit(0x0f, 0xc8, 0xc1, 0xc8, 16); // bswap eax; ror eax,16
  save(e, dest);
}
#endif
