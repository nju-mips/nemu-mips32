#pragma once
#include "x86.h"
#if CONFIG_JIT
#include <stddef.h>

static inline void append(emitter_t *e, const void *src, size_t size) {
  assert(size <= (size_t)(e->limit - e->out));
  memcpy(e->out, src, size);
  e->out += size;
}

#define emit(...)                                                              \
  do {                                                                         \
    const uint8_t bytes[] = {__VA_ARGS__};                                     \
    append(e, bytes, sizeof bytes);                                            \
  } while (0)

static inline void imm(emitter_t *e, uint32_t value) {
  append(e, &value, sizeof value);
}

static inline void patch_skip(emitter_t *e, uint8_t *disp) {
  ptrdiff_t distance = e->out - (disp + 1);
  assert(distance >= 0 && distance <= INT8_MAX);
  *disp = distance;
}

// Keep the ABI's result, argument and stack registers live across direct
// block transfers. Other registers use signed 8-bit offsets from rdi.
static inline int reg(int r) { return 4 * r - REG_BIAS; }

static inline int host(int r) {
  static const uint8_t map[34] = {
      [2] = 3, [3] = 5, [4] = 12, [5] = 13, [6] = 14, [7] = 15, [29] = 11};
  return map[r];
}

// Encode op /field with a guest GPR as r/m32. The field is either a
// host register or an opcode extension. Two-byte opcodes include 0x0f.
static inline void operand(emitter_t *e, unsigned op, int field, int r) {
  int h = host(r);
  if (field >= 8 || h >= 8) emit(0x40 | (field >= 8 ? 4 : 0) | (h >= 8));
  field &= 7;
  if (op > 255) emit(op >> 8);
  emit(op);
  if (h)
    emit(0xc0 | (field << 3) | (h & 7));
  else
    emit(0x47 | (field << 3), reg(r));
}

static inline void load(emitter_t *e, int r) {
  if (r)
    operand(e, 0x8b, 0, r);
  else
    emit(0x31, 0xc0);
}

static inline void save(emitter_t *e, int r) {
  if (r) operand(e, 0x89, 0, r);
}
#endif
