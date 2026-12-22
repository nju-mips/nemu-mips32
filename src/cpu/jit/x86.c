#include "x86.h"
#if HAVE_BLOCK_JIT
#include <stddef.h>

// SysV AMD64: rdi = biased GPR base, rsi = DDR, rdx = trace,
// ecx = scratch, r8 = jump table, r9b = history index. eax carries
// the guest PC between blocks. Only the jump table supplies host PCs.
_Static_assert(offsetof(CPU_state, hi) == REG_HI * 4 &&
                   offsetof(CPU_state, lo) == REG_LO * 4,
               "register layout");
_Static_assert(HISTORY_SIZE == 256, "cursor must wrap at 8 bits");
_Static_assert(MAX_INSNS + 1 <= INT8_MAX, "retired count uses imm8");

static void append(emitter_t *e, const void *src, size_t size) {
  assert(size <= (size_t)(e->limit - e->out));
  memcpy(e->out, src, size);
  e->out += size;
}

#define emit(...)                                                              \
  do {                                                                         \
    const uint8_t bytes[] = {__VA_ARGS__};                                     \
    append(e, bytes, sizeof bytes);                                            \
  } while (0)

static void imm(emitter_t *e, uint32_t value) {
  append(e, &value, sizeof value);
}

static void patch_skip(emitter_t *e, uint8_t *disp) {
  ptrdiff_t distance = e->out - (disp + 1);
  assert(distance >= 0 && distance <= INT8_MAX);
  *disp = distance;
}

// Register file accesses use signed 8-bit offsets from rdi.
static int reg(int r) { return 4 * r - REG_BIAS; }

static void load(emitter_t *e, int r) {
  if (r)
    emit(0x8b, 0x47, reg(r)); // mov eax,[rdi+disp8]
  else
    emit(0x31, 0xc0); // xor eax,eax
}

static void save(emitter_t *e, int r) {
  if (r) emit(0x89, 0x47, reg(r));
}

void x86_constant(emitter_t *e, int dest, uint32_t value) {
  if (!dest) return;
  emit(0xc7, 0x47, reg(dest));
  imm(e, value);
}

void x86_move(emitter_t *e, int dest, int src) {
  load(e, src);
  save(e, dest);
}

void x86_cmov(emitter_t *e, int dest, int src, int test, bool nonzero) {
  load(e, dest);
  emit(0x83, 0x7f, reg(test), 0); // cmp [test],0
  emit(0x0f, nonzero ? 0x45 : 0x44, 0x47, reg(src));
  save(e, dest);
}

static void finish_alu(emitter_t *e, enum alu_op op, int dest) {
  if (op == SLT || op == SLTU) {
    emit(0x0f, op == SLTU ? 0x92 : 0x9c, 0xc0); // setb/setl al
    emit(0x0f, 0xb6, 0xc0);                     // movzx eax,al
  }
  if (op == NOR) emit(0xf7, 0xd0); // not eax
  save(e, dest);
}

void x86_imm(emitter_t *e, enum alu_op op, int dest, int src, uint32_t value) {
  static const uint8_t opcode[] = {[ADD] = 0x05, [AND] = 0x25, [OR] = 0x0d,
                                   [XOR] = 0x35, [SLT] = 0x3d, [SLTU] = 0x3d};
  load(e, src);
  emit(opcode[op]);
  imm(e, value);
  finish_alu(e, op, dest);
}

void x86_alu(emitter_t *e, enum alu_op op, int dest, int lhs, int rhs) {
  static const uint8_t opcode[] = {
      [ADD] = 0x03, [SUB] = 0x2b, [AND] = 0x23,  [OR] = 0x0b, [XOR] = 0x33,
      [NOR] = 0x0b, [SLT] = 0x3b, [SLTU] = 0x3b, [MUL] = 0xaf};
  load(e, lhs);
  if (op == MUL) emit(0x0f);
  emit(opcode[op], 0x47, reg(rhs));
  finish_alu(e, op, dest);
}

void x86_shift(emitter_t *e, enum shift_op op, int dest, int src, int amount,
               bool variable) {
  static const uint8_t modrm[] = {[SHL] = 0xe0, [SHR] = 0xe8, [SAR] = 0xf8};
  load(e, src);
  if (variable)
    emit(0x8b, 0x4f, reg(amount), 0xd3, modrm[op]); // shift by cl
  else
    emit(0xc1, modrm[op], amount);
  save(e, dest);
}

void x86_mult(emitter_t *e, int lhs, int rhs, bool is_signed) {
  load(e, lhs);
  emit(0x49, 0x89, 0xd3); // preserve trace pointer in r11
  emit(0xf7, is_signed ? 0x6f : 0x67, reg(rhs)); // edx:eax = product
  save(e, REG_LO);
  emit(0x89, 0x57, reg(REG_HI));
  emit(0x4c, 0x89, 0xda); // restore rdx
}

void x86_return(emitter_t *e) {
  emit(0x44, 0x89, 0x8a);
  imm(e, offsetof(jit_trace_t, cursor)); // save r9d
  emit(0xc3);
}

uint8_t *x86_entry(emitter_t *e) {
  emit(0x3d); // cmp eax,expected_pc
  imm(e, e->start);
  emit(0x74, 0);
  uint8_t *skip = e->out - 1;
  x86_return(e); // mismatched jump table tag
  patch_skip(e, skip);

  // The C dispatcher has already checked the PC.
  uint8_t *entry = e->out;
#if CONFIG_INSTR_LOG
  emit(0x41, 0xfe, 0xc1); // inc r9b
  emit(0x42, 0xc7, 0x04, 0x8a);
  imm(e, e->start); // history[cursor] = start
#endif
  return entry;
}

// end excludes instructions retried by the interpreter and includes any
// completed NOP delay slot. Every outgoing edge must account exactly once.
static void account(emitter_t *e, uint32_t end) {
#if CONFIG_INTR
  unsigned count = (end - e->start) / 4;
  if (count) {
    emit(0x48, 0x83, 0x82); // add qword [rdx+retired], imm8
    imm(e, offsetof(jit_trace_t, retired));
    emit(count);
  }
#endif
}

void x86_fallback(emitter_t *e, uint32_t pc) {
  account(e, pc);
  emit(0xb8);
  imm(e, pc);
  emit(0x48, 0x0f, 0xba, 0xe8, 32); // bts rax,32
  x86_return(e);
}

static void chain(emitter_t *e, uint32_t pc) {
  emit(0xb8);
  imm(e, pc);
  if (direct(pc)) {
    emit(0x41, 0xff, 0xa0); // jmp [r8+disp32]
    imm(e, sizeof(void *) * slot(pc));
  } else
    x86_return(e);
}

void x86_jump(emitter_t *e, uint32_t end, uint32_t target) {
  account(e, end);
  chain(e, target);
}

void x86_jump_reg(emitter_t *e, uint32_t end, int src) {
  account(e, end);
  load(e, src);
  emit(0x89, 0xc1, 0xc1, 0xe9, 2, 0x81, 0xe1); // ecx = slot(eax)
  imm(e, SLOTS - 1);
  emit(0x41, 0xff, 0x24, 0xc8); // jmp [r8+rcx*8]
}

void x86_branch(emitter_t *e, uint32_t end, uint32_t target,
                enum condition cond, int lhs, int rhs) {
  static const uint8_t jcc[] = {[EQ] = 0x74, [NE] = 0x75, [LT] = 0x7c,
                                [GE] = 0x7d, [LE] = 0x7e, [GT] = 0x7f};
  account(e, end);
  load(e, lhs);
  if (rhs)
    emit(0x3b, 0x47, reg(rhs));
  else
    emit(0x85, 0xc0); // test eax,eax
  emit(jcc[cond], 0);
  uint8_t *skip = e->out - 1;
  chain(e, end);
  patch_skip(e, skip);
  chain(e, target);
}

static void fallback_if_nonzero(emitter_t *e, uint32_t pc) {
  emit(0x74, 0);
  uint8_t *skip = e->out - 1;
  x86_fallback(e, pc);
  patch_skip(e, skip);
}

void x86_memory(emitter_t *e, uint32_t pc, int base, int offset, int data,
                int width, bool store, bool sign_extend) {
  load(e, base);
  emit(0x05);
  imm(e, offset - KSEG0_BASE);
  emit(0xa9); // test alignment and bounds before indexing RAM
  imm(e, ~(RAM_SIZE - 1u) | (width - 1));
  fallback_if_nonzero(e, pc);
  if (store) {
    emit(0x89, 0xc1, 0xc1, 0xe9, LINE_SHIFT);
    emit(0x80, 0xbc, 0x0a);
    imm(e, offsetof(jit_trace_t, code));
    emit(0);
    fallback_if_nonzero(e, pc); // DDR write handler invalidates translated code
    emit(0x8b, 0x4f, reg(data));
    if (width == 2) emit(0x66);
    emit(width == 1 ? 0x88 : 0x89, 0x0c, 0x06); // [rsi+rax] = cl/cx/ecx
  } else {
    if (width == 4)
      emit(0x8b, 0x04, 0x06);
    else
      emit(0x0f, (sign_extend ? 0xbe : 0xb6) + width - 1, 0x04, 0x06);
    save(e, data);
  }
}
#endif
