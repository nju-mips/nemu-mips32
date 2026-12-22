#include "emit.h"
#if CONFIG_JIT

// Keep memory helpers off the fall-through path. Both checks for a store
// branch to the same precise instruction boundary.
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
    patch_slow(e, e->slow[i].fault);
    if (e->slow[i].invalidate) patch_slow(e, e->slow[i].invalidate);
    e->inst = e->slow[i].inst;
    x86_helper(e, e->slow[i].pc, jit_select_helper(e->inst));
  }
}

void x86_memory(emitter_t *e, uint32_t pc, int base, int offset, int data,
                int width, bool store, bool sign_extend) {
  int b = host(base);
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
  unsigned i = e->nslow++;
  e->slow[i].pc = pc;
  e->slow[i].inst = e->inst;
  e->slow[i].fault = slow_if_nonzero(e);
  int h = host(data);
  if (store) {
    emit(0x89, 0xc1, 0xc1, 0xe9, LINE_SHIFT);
    emit(0x80, 0xbc, 0x0a);
    imm(e, offsetof(jit_trace_t, code));
    emit(0);
    e->slow[i].invalidate = slow_if_nonzero(e);
    if (!h) {
      operand(e, 0x8b, 1, data);
      h = 1;
    }
    if (width == 2) emit(0x66);
    if (h >= 8)
      emit(0x44);
    else if (width == 1 && h >= 4)
      emit(0x40); // bpl, not ch
    emit(width == 1 ? 0x88 : 0x89, 0x04 | ((h & 7) << 3), 0x06);
  } else {
    if (h >= 8) emit(0x44);
    if (width == 4)
      emit(0x8b);
    else
      emit(0x0f, (sign_extend ? 0xbe : 0xb6) + width - 1);
    emit(0x04 | ((h & 7) << 3), 0x06);
    if (!h) save(e, data);
  }
}
#endif
