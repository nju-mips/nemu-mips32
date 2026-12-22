#include "emit.h"
#if CONFIG_JIT

// Keep memory helpers off the fall-through path. An explicit check and a
// protected mapping fault share the same precise instruction boundary.
static uint8_t *slow_if_nonzero(emitter_t *e) {
  emit(0x0f, 0x85);
  imm(e, 0);
  return e->out - 4;
}

static void patch_slow(emitter_t *e, uint8_t *disp) {
  int32_t distance = e->out - (disp + 4);
  memcpy(disp, &distance, sizeof distance);
}

void x86_finish_memory(emitter_t *e) {
  for (unsigned i = 0; i < e->nslow; i++) {
#if CONFIG_JIT_OPT
    if (e->slow[i].access) window_record(e->slow[i].access, e->out);
#endif
    if (e->slow[i].fault) patch_slow(e, e->slow[i].fault);
    if (e->slow[i].invalidate) patch_slow(e, e->slow[i].invalidate);
    // A fault observes the prefix before this access, even when the
    // faulting load would have replaced the allocated register.
    if (e->slow[i].spill) x86_move(e, e->slow[i].spill, IR_TEMP);
    e->inst = e->slow[i].inst;
    x86_helper(e, e->slow[i].pc, jit_select_helper(e->inst));
  }
}

void x86_memory(emitter_t *e, uint32_t pc, int base, int offset, int data,
                int width, bool store, bool sign_extend) {
  unsigned i = e->nslow++;
  e->slow[i].pc = pc;
  e->slow[i].spill = e->spill;
  e->slow[i].inst = e->inst;
  int b = host(base);
  // Single steps often use the TLB. Check their addresses explicitly
  // to avoid a host signal on every mapped guest load or store.
  if (HAS_CONFIG(JIT_OPT) && !e->single) {
    // Guest GPR writes zero-extend to 64 bits. An aligned displacement
    // lets us test the base directly and fold the offset into the access.
    if (!b) load(e, base);
    unsigned mask = width - 1;
    bool aligned_offset = !(offset & mask);
    if ((e->alignment[base] & ~offset & mask) != mask) {
      if (!aligned_offset) {
        if (b >= 8) emit(0x41);
        emit(0x8d, 0x80 | (b & 7));
        if ((b & 7) == 4) emit(0x24);
        imm(e, offset);
        b = offset = 0;
      }
      avoid_crossing(e, 9 + (b >= 4));
      if (b >= 4) emit(0x40 | (b >= 8));
      emit(0xf6, 0xc0 | (b & 7), width - 1);
      e->slow[i].fault = slow_if_nonzero(e);
      // An odd displacement may cancel a misaligned base. In that case
      // the test proved alignment only for the computed address.
      if (aligned_offset) e->alignment[base] |= mask;
    }
  } else {
    if (b) {
      if (b >= 8) emit(0x41);
      emit(0x8d, 0x80 | (b & 7)); // lea eax,[base+offset-KSEG0]
      if ((b & 7) == 4) emit(0x24);
    } else {
      load(e, base);
      emit(0x05);
    }
    imm(e, offset - KSEG0_BASE);
    emit(0xa9); // test alignment and bounds before indexing RAM
    imm(e, ~(RAM_SIZE - 1u) | (width - 1));
    e->slow[i].fault = slow_if_nonzero(e);
    if (store) {
      emit(0x89, 0xc1, 0xc1, 0xe9, LINE_SHIFT);
      emit(0x80, 0xbc, 0x0a);
      imm(e, offsetof(jit_trace_t, code));
      emit(0);
      e->slow[i].invalidate = slow_if_nonzero(e);
    }
    b = offset = 0;
  }
  if (data && (!store || e->inst.op == 0x38)) e->alignment[data] = 0;
  int h = host(data);
  if (store && !h) {
    operand(e, 0x8b, 1, data);
    h = 1;
  }
  if (HAS_CONFIG(JIT_OPT) && !e->single) e->slow[i].access = e->out;
  if (store && width == 2) emit(0x66);
  unsigned rex = (h >= 8 ? 4 : 0) | (b >= 8 ? 2 : 0);
  if (rex || (store && width == 1 && h >= 4)) emit(0x40 | rex);
  if (store)
    emit(width == 1 ? 0x88 : 0x89);
  else if (width == 4)
    emit(0x8b);
  else
    emit(0x0f, (sign_extend ? 0xbe : 0xb6) + width - 1);
  int mod = !offset ? 0 : offset == (int8_t)offset ? 1 : 2;
  emit((mod << 6) | 4 | ((h & 7) << 3), ((b & 7) << 3) | 6);
  if (mod == 1) emit(offset);
  if (mod == 2) imm(e, offset);
  if (!store && !h) save(e, data);
}
#endif
