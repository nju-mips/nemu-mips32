#pragma once

#include <stdint.h>

#if CONFIG_JIT
#if !defined(__linux__) || !defined(__x86_64__) || defined(__ILP32__)
#error "CONFIG_JIT requires a Linux x86-64 host"
#endif
void jit_exec(uint64_t steps);
void jit_invalidate(uint32_t offset);
#else
static inline void jit_invalidate(uint32_t offset) {}
#endif
