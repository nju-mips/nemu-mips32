#pragma once

#include <stdbool.h>
#include <stdint.h>

#if CONFIG_JIT && defined(__linux__) && defined(__x86_64__) &&                 \
    !defined(__ILP32__)
#define HAVE_BLOCK_JIT 1
bool jit_begin(uint64_t steps);
void jit_run(void);
void jit_invalidate(uint32_t offset);
#else
#define HAVE_BLOCK_JIT 0
static inline bool jit_begin(uint64_t steps) { return false; }
static inline void jit_run(void) {}
static inline void jit_invalidate(uint32_t offset) {}
#endif
