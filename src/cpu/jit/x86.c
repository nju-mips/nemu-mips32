#include "emit.h"
#if CONFIG_JIT

// SysV AMD64: rdi = biased GPR base, rsi = DDR, rdx = trace,
// ecx = scratch, r8 = jump table, r9b = history index. eax carries
// the guest PC between blocks. Only the jump table supplies host PCs.
_Static_assert(offsetof(CPU_state, hi) == REG_HI * 4 &&
                   offsetof(CPU_state, lo) == REG_LO * 4,
               "register layout");
_Static_assert(HISTORY_SIZE == 256, "cursor must wrap at 8 bits");
_Static_assert(MAX_INSNS + 1 <= INT8_MAX, "retired count uses imm8");

static void save_cursor(emitter_t *e) {
  emit(0x44, 0x89, 0x8a);
  imm(e, offsetof(jit_trace_t, cursor)); // save r9d
}

void x86_return(emitter_t *e) {
  save_cursor(e);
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

// end excludes instructions handled by a helper and includes any
// completed NOP delay slot. Every outgoing edge must account exactly once.
static void account(emitter_t *e, uint32_t end) {
  if (e->single) return;
  unsigned count = (end - e->start) / 4;
  if (count) {
    emit(0x48, 0x83, 0x82); // add qword [rdx+retired], imm8
    imm(e, offsetof(jit_trace_t, retired));
    emit(count);
  }
}

// Tail-call a specific operation chosen at translation time. Neither
// the instruction nor its guest operands supply a host code address.
void x86_helper(emitter_t *e, uint32_t pc, jit_helper_t fn) {
  assert(fn != NULL);
  account(e, pc);
  save_cursor(e);
  emit(0xbf);
  imm(e, pc); // edi = guest PC
  emit(0xbe);
  imm(e, e->inst.val); // esi = instruction fields
  emit(0x48, 0xba);    // rdx = operation
  append(e, &fn, sizeof fn);
  emit(0x48, 0xb8);
  uintptr_t invoke = (uintptr_t)jit_invoke;
  append(e, &invoke, sizeof invoke);
  emit(0xff, 0xe0); // jmp rax
}

// The branch decision precedes the delay slot. Save it before executing
// the slot, whose instruction can overwrite either branch operand.
static void delay_exit(emitter_t *e, uint32_t end) {
  emit(0x89, 0x87);
  imm(e, offsetof(CPU_state, br_target) - REG_BIAS);
  emit(0xb8);
  imm(e, end);
  emit(0x48, 0x0f, 0xba, 0xe8, 33); // DELAY in high word
  x86_return(e);
}

static void chain(emitter_t *e, uint32_t end, uint32_t pc) {
  emit(0xb8);
  imm(e, pc);
  if (e->delay)
    delay_exit(e, end - 4);
  else if (!e->single && direct(pc)) {
    emit(0x41, 0xff, 0xa0); // jmp [r8+disp32]
    imm(e, sizeof(void *) * slot(pc));
  } else
    x86_return(e);
}

void x86_jump(emitter_t *e, uint32_t end, uint32_t target) {
  account(e, end - (e->delay ? 4 : 0));
  chain(e, end, target);
}

void x86_jump_reg(emitter_t *e, uint32_t end, int src) {
  account(e, end - (e->delay ? 4 : 0));
  load(e, src);
  if (e->delay) {
    delay_exit(e, end - 4);
    return;
  }
  emit(0x89, 0xc1, 0xc1, 0xe9, 2, 0x81, 0xe1); // ecx = slot(eax)
  imm(e, SLOTS - 1);
  emit(0x41, 0xff, 0x24, 0xc8); // jmp [r8+rcx*8]
}

void x86_branch(emitter_t *e, uint32_t end, uint32_t target,
                enum condition cond, int lhs, int rhs) {
  static const uint8_t jcc[] = {[EQ] = 0x74, [NE] = 0x75, [LT] = 0x7c,
                                [GE] = 0x7d, [LE] = 0x7e, [GT] = 0x7f};
  account(e, end - (e->delay ? 4 : 0));
  load(e, lhs);
  if (rhs)
    emit(0x3b, 0x47, reg(rhs));
  else
    emit(0x85, 0xc0); // test eax,eax
  emit(jcc[cond], 0);
  uint8_t *skip = e->out - 1;
  chain(e, end, end);
  patch_skip(e, skip);
  chain(e, end, target);
}

// A translated block can be reused after Status.CU1 changes. Guard every
// FPR access and let the selected operation raise CpU on the disabled path.
static void require_cu1(emitter_t *e, uint32_t pc) {
  emit(0xf7, 0x87); // test dword [rdi+status], CU1
  imm(e, offsetof(CPU_state, cp0.status) - REG_BIAS);
  imm(e, CU1_ENABLE << 28);
  emit(0x75, 0);
  uint8_t *skip = e->out - 1;
  x86_helper(e, pc, jit_select_helper(e->inst));
  patch_skip(e, skip);
}

static void fpr_access(emitter_t *e, int index, bool wide, bool store) {
  if (wide) emit(0x48); // REX.W selects a pair of registers
  emit(store ? 0x89 : 0x8b, 0x87);
  imm(e, offsetof(CPU_state, fpr32i) + index * 4 - REG_BIAS);
}

void x86_fpu_transfer(emitter_t *e, uint32_t pc, int gpr, int fpr, bool to_fp) {
  require_cu1(e, pc);
  if (to_fp) load(e, gpr);
  fpr_access(e, fpr, false, to_fp);
  if (!to_fp) save(e, gpr);
}

void x86_fpu_move(emitter_t *e, uint32_t pc, int dst, int src, bool wide) {
  require_cu1(e, pc);
  fpr_access(e, src, wide, false);
  fpr_access(e, dst, wide, true);
}

static void slow_memory_if_nonzero(emitter_t *e, uint32_t pc) {
  emit(0x74, 0);
  uint8_t *skip = e->out - 1;
  x86_helper(e, pc, jit_select_helper(e->inst));
  patch_skip(e, skip);
}

void x86_memory(emitter_t *e, uint32_t pc, int base, int offset, int data,
                int width, bool store, bool sign_extend) {
  load(e, base);
  emit(0x05);
  imm(e, offset - KSEG0_BASE);
  emit(0xa9); // test alignment and bounds before indexing RAM
  imm(e, ~(RAM_SIZE - 1u) | (width - 1));
  slow_memory_if_nonzero(e, pc);
  if (store) {
    emit(0x89, 0xc1, 0xc1, 0xe9, LINE_SHIFT);
    emit(0x80, 0xbc, 0x0a);
    imm(e, offsetof(jit_trace_t, code));
    emit(0);
    slow_memory_if_nonzero(e,
                           pc); // DDR write handler invalidates translated code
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
