#pragma once

#include "cpu/jit.h"
#if HAVE_BLOCK_JIT
#include "cpu/reg.h"

#define KSEG0_BASE 0x80000000u
enum {
  RAM_SIZE = 1 << 28,
  SLOTS = 1 << 16,
  LINE_SHIFT = 6,
  MAX_INSNS = 64,
  HISTORY_SIZE = 256,
};

typedef struct {
  uint32_t history[HISTORY_SIZE], cursor;
  uint64_t retired;
  uint8_t code[RAM_SIZE >> LINE_SHIFT];
} jit_trace_t;

// Only enter a chain with Status.IE clear. Return the next PC in the
// low word and set bit 32 to retry that instruction in the interpreter.
typedef uint64_t (*jit_entry_t)(void *, uint8_t *, jit_trace_t *, uint32_t,
                                void **, uint32_t);
typedef struct {
  uint32_t pc, end;
  jit_entry_t entry;
} jit_block_t;

typedef struct {
  uint8_t *ram;
  uint8_t *rw, *rx, *next;
  jit_trace_t trace;
  jit_block_t blocks[SLOTS];
  void *targets[SLOTS];
} jit_cache_t;

static inline unsigned slot(uint32_t pc) { return (pc >> 2) % SLOTS; }

static inline bool direct(uint32_t pc) {
  return pc - KSEG0_BASE < RAM_SIZE && !(pc & 3);
}

static inline Inst fetch(const uint8_t *ram, uint32_t pc) {
  Inst i;
  memcpy(&i.val, ram + (pc - KSEG0_BASE), sizeof i.val);
  return i;
}

bool jit_cache_init(jit_cache_t *cache);
void jit_cache_reset(jit_cache_t *cache);
jit_entry_t jit_lookup(jit_cache_t *cache, uint32_t pc);
void jit_replay(jit_cache_t *cache, uint32_t stop);
#endif
