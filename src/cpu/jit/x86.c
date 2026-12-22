#include "emit.h"
#if CONFIG_JIT

// SysV AMD64: rdi = biased GPR base, rsi = DDR, rdx = trace,
// r8d = block-local temporary, r9b = history cursor, r10 = retired count.
// eax and ecx are scratch. Only indirect jumps need the PC tag in eax.
_Static_assert(offsetof(CPU_state, hi) == REG_HI * 4 &&
                   offsetof(CPU_state, lo) == REG_LO * 4,
               "register layout");
_Static_assert(HISTORY_SIZE == 256, "cursor must wrap at 8 bits");
_Static_assert(MAX_INSNS + 1 <= INT8_MAX, "retired count uses imm8");

// The entry stub runs once per chain, including single-step chains.
// Both exits commit the same architectural state before returning to C.
static void transfer_gprs(emitter_t *e, bool store) {
  for (int r = 1; r < 32; r++) {
    int h = host(r);
    if (!h) continue;
    if (h >= 8) emit(0x44);
    emit(store ? 0x89 : 0x8b, 0x47 | ((h & 7) << 3), reg(r));
  }
}

static void leave(emitter_t *e) {
  transfer_gprs(e, true);
  emit(0x44, 0x89, 0x8a);
  imm(e, offsetof(jit_trace_t, cursor));
  emit(0x4c, 0x89, 0x92);
  imm(e, offsetof(jit_trace_t, retired));
  emit(0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5d, 0x5b);
}

void x86_stubs(emitter_t *e) {
  jit_cache_t *cache = e->cache;
  cache->leave = e->out; // empty jump slots point here
  leave(e);
  emit(0xc3);

  cache->invoke = e->out;
  leave(e);
  emit(0x89, 0xcf, 0x44, 0x89, 0xc6, 0x48, 0x89, 0xc2); // ecx,r8d,rax -> args
  emit(0x48, 0xb8);
  uintptr_t invoke = (uintptr_t)jit_invoke;
  append(e, &invoke, sizeof invoke);
  emit(0xff, 0xe0);

  cache->enter = (jit_enter_t)(cache->rx + (e->out - cache->rw));
  emit(0x53, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57);
  transfer_gprs(e, false);
  emit(0x45, 0x89, 0xc1); // mov r9d,r8d (history cursor)
  emit(0x45, 0x31, 0xd2); // xor r10d,r10d: retired instruction count
  emit(0xff, 0xe1);       // jmp rcx
}

static void jump_to(emitter_t *e, uint8_t *target) {
  emit(0xe9);
  imm(e, target - (e->out + 4));
}

static void x86_return(emitter_t *e) { jump_to(e, e->cache->leave); }

uint8_t *x86_entry(emitter_t *e) {
  emit(0x3d); // cmp eax,expected_pc
  imm(e, e->start);
  emit(0x74, 0);
  uint8_t *skip = e->out - 1;
  x86_return(e); // mismatched jump table tag
  patch_skip(e, skip);

  // The C dispatcher has already checked the PC.
  assert(e->out - e->cache->next == TAG_BYTES);
  uint8_t *entry = e->out;
  x86_history(e);
  return entry;
}

void x86_history(emitter_t *e) {
#if CONFIG_INSTR_LOG
  emit(0x41, 0xfe, 0xc1); // inc r9b
  emit(0x42, 0xc7, 0x04, 0x8a);
  imm(e, e->start); // history[cursor] = start
#endif
}

// end excludes instructions handled by a helper and includes any
// completed NOP delay slot. Every outgoing edge must account exactly once.
static void account(emitter_t *e, uint32_t end) {
  if (e->single) return;
  unsigned count = (end - e->start) / 4;
  if (count) emit(0x49, 0x83, 0xc2, count); // add r10, count
}

// Tail-call a specific operation chosen at translation time. Neither
// the instruction nor its guest operands supply a host code address.
void x86_helper(emitter_t *e, uint32_t pc, jit_helper_t fn) {
  assert(fn != NULL);
  account(e, pc);
  emit(0xb9);
  imm(e, pc);
  emit(0x41, 0xb8);
  imm(e, e->inst.val);
  emit(0x48, 0xb8);
  append(e, &fn, sizeof fn);
  jump_to(e, e->cache->invoke);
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

// Each static edge has a cold exit stub followed by a link record in
// the same code cache. Offsets are identical in the RW and RX mappings.
// On a slot collision redirect old edges to their own stubs before reuse.
typedef struct {
  uint32_t next, pc, disp, stub;
} edge_t;

static void patch_edge(jit_cache_t *cache, jit_block_t *block, edge_t edge) {
  uint32_t dest = edge.stub;
  if (block->pc == edge.pc) dest = (uint8_t *)block->entry - cache->rx;
  uint32_t rel = dest - (edge.disp + 4);
  memcpy(cache->rw + edge.disp, &rel, sizeof rel);
}

void x86_link_block(jit_cache_t *cache, jit_block_t *block) {
  for (uint32_t off = block->links; off;) {
    edge_t edge;
    memcpy(&edge, cache->rw + off, sizeof edge);
    patch_edge(cache, block, edge);
    off = edge.next;
  }
}

static void link_exit(emitter_t *e, uint8_t *disp, uint32_t pc) {
  jit_cache_t *cache = e->cache;
  jit_block_t *block = &cache->blocks[slot(pc)];
  edge_t edge = {block->links, pc, disp - cache->rw, e->out - cache->rw};
  emit(0xb8);
  imm(e, pc);
  x86_return(e);
  block->links = e->out - cache->rw;
  append(e, &edge, sizeof edge);
  patch_edge(cache, block, edge);
}

static void chain(emitter_t *e, uint32_t end, uint32_t pc) {
  if (!e->delay && !e->single && direct(pc)) {
    avoid_crossing(e, 5);
    emit(0xe9);
    imm(e, 0);
    link_exit(e, e->out - 4, pc);
    return;
  }
  emit(0xb8);
  imm(e, pc);
  if (e->delay)
    delay_exit(e, end - 4);
  else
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
  emit(0x89, 0xc1, 0x81, 0xe1); // ecx = 4 * slot(eax)
  imm(e, (SLOTS - 1) << 2);
  // The jump table is at a fixed offset from the trace pointer.
  avoid_crossing(e, 7);
  emit(0xff, 0xa4, 0x4a); // jmp [rdx+rcx*2+disp32]
  imm(e, offsetof(jit_cache_t, targets) - offsetof(jit_cache_t, trace));
}

void x86_finish_exits(emitter_t *e) {
  e->delay = false;
  for (unsigned n = 0; n < e->nexits; n++) {
    uint8_t *disp = e->exits[n].disp;
    int32_t rel = e->out - (disp + 4);
    memcpy(disp, &rel, sizeof rel);
    uint32_t end = e->exits[n].end;
#if CONFIG_INSTR_LOG
    // Replace the full trace history entry with the executed prefix.
    emit(0x42, 0xc7, 0x04, 0x8a);
    imm(e, slot(e->start) | (((end - e->start) / 4) << 16));
#endif
    if (e->exits[n].predicate)
      x86_constant(e, e->exits[n].predicate, e->exits[n].value);
    x86_jump(e, end, e->exits[n].target);
  }
}

static void branch_flags(emitter_t *e, uint32_t end, uint32_t target,
                         uint8_t cc) {
  if (e->loop) {
    ptrdiff_t delta = e->loop - (e->out + 2);
    if (delta >= INT8_MIN)
      emit(cc, delta);
    else {
      emit(0x0f, cc + 0x10);
      imm(e, e->loop - (e->out + 4));
    }
    chain(e, end, end);
    return;
  }
  avoid_crossing(e, 6);
  if (e->extend) {
    emit(0x0f, cc + 0x10);
    imm(e, 0);
    unsigned n = e->nexits++;
    e->exits[n].disp = e->out - 4;
    e->exits[n].end = end;
    e->exits[n].target = target;
    return;
  }
  if (!e->delay && !e->single && direct(end) && direct(target)) {
    emit(0x0f, cc + 0x10);
    imm(e, 0);
    uint8_t *taken = e->out - 4;
    avoid_crossing(e, 5);
    emit(0xe9);
    imm(e, 0);
    link_exit(e, e->out - 4, end);
    link_exit(e, taken, target);
    return;
  }
  emit(cc, 0);
  uint8_t *skip = e->out - 1;
  chain(e, end, end);
  patch_skip(e, skip);
  chain(e, end, target);
}

void x86_predicate_branch(emitter_t *e, uint32_t end, uint32_t target,
                          bool is_unsigned, bool invert) {
  unsigned count = (end - (e->delay ? 4 : 0) - e->start) / 4;
  if (!e->extend)
    emit(0x4d, 0x8d, 0x52, count); // LEA preserves flags while updating r10.
  // SETcc, MOVZX and the SLT writeback all preserve CMP's flags.
  branch_flags(e, end, target, (is_unsigned ? 0x72 : 0x7c) ^ invert);
}

void x86_branch(emitter_t *e, uint32_t end, uint32_t target,
                enum condition cond, int lhs, int rhs) {
  static const uint8_t jcc[] = {[EQ] = 0x74, [NE] = 0x75, [LT] = 0x7c,
                                [GE] = 0x7d, [LE] = 0x7e, [GT] = 0x7f};
  bool forwarded = in_eax(e, lhs);
  if (!e->extend) account(e, end - (e->delay ? 4 : 0));
  if (!e->loop && !e->delay && !e->single) avoid_crossing(e, 9);
  if (forwarded) {
    if (rhs)
      operand(e, 0x3b, 0, rhs);
    else
      emit(0x85, 0xc0);
  } else if (host(lhs))
    operand(e, rhs ? 0x3b : 0x85, host(lhs), rhs ? rhs : lhs);
  else if (host(rhs))
    operand(e, 0x39, host(rhs), lhs);
  else if (!rhs) {
    operand(e, 0x83, 7, lhs);
    emit(0);
  } else {
    load(e, lhs);
    operand(e, 0x3b, 0, rhs);
  }
  branch_flags(e, end, target, jcc[cond]);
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
#endif
