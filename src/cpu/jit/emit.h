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

// Register file accesses use signed 8-bit offsets from rdi.
static inline int reg(int r) { return 4 * r - REG_BIAS; }

static inline void load(emitter_t *e, int r) {
  if (r)
    emit(0x8b, 0x47, reg(r)); // mov eax,[rdi+disp8]
  else
    emit(0x31, 0xc0); // xor eax,eax
}

static inline void save(emitter_t *e, int r) {
  if (r) emit(0x89, 0x47, reg(r));
}
#endif
