#pragma once

#include "cpu/jit.h"
#if CONFIG_JIT
#include "cpu/reg.h"

#define KSEG0_BASE 0x80000000u
enum {
  RAM_SIZE = 1 << 28,
  BRAM_BYTES = 1 << 20,
  SLOTS = 1 << 16,
  LINE_SHIFT = 6,
  MAX_INSNS = 64,
  HISTORY_SIZE = 256,
};

typedef struct {
  uint32_t history[HISTORY_SIZE], cursor;
  uint64_t retired;
  uint8_t code[(RAM_SIZE + BRAM_BYTES) >> LINE_SHIFT];
} jit_trace_t;

// Generated code returns a guest PC and an exit reason in the upper word.
enum jit_exit { NEXT, DELAY = 2, HELPER };
typedef void (*jit_helper_t)(Inst);
jit_helper_t jit_select_helper(Inst i);
uint64_t jit_invoke(uint32_t pc, uint32_t bits, jit_helper_t helper);
uint32_t jit_read(vaddr_t addr, int len);
void jit_write(vaddr_t addr, int len, uint32_t data);
void jit_flush_mmu(void);
void jit_finish_instruction(void);
void raise_exception(uint32_t exception);
typedef uint64_t (*jit_entry_t)(void *, uint8_t *, jit_trace_t *, uint32_t,
                                void **, uint32_t);
typedef struct {
  uint32_t pc, end;
  jit_entry_t entry;
} jit_block_t;

typedef struct {
  uint8_t *ram, *bram;
  struct {
    uint32_t pc, bits;
    jit_entry_t entry;
  } steps[4096];
  uint8_t *rw, *rx, *next;
  jit_trace_t trace;
  jit_block_t blocks[SLOTS];
  void *targets[SLOTS];
} jit_cache_t;

static inline unsigned slot(uint32_t pc) { return (pc >> 2) % SLOTS; }

static inline unsigned code_line(uint32_t phys) {
  unsigned index = phys < RAM_SIZE ? phys : RAM_SIZE + phys - CONFIG_BRAM_BASE;
  return index >> LINE_SHIFT;
}

static inline bool direct(uint32_t pc) {
  uint32_t phys = pc & 0x1fffffff;
  return (pc >> 30) == 2 && !(pc & 3) &&
         (phys < RAM_SIZE || phys - CONFIG_BRAM_BASE < BRAM_BYTES);
}

static inline Inst fetch(const jit_cache_t *cache, uint32_t pc) {
  unsigned phys = pc & 0x1fffffff;
  const uint8_t *p = phys < RAM_SIZE ? cache->ram + phys
                                     : cache->bram + (phys - CONFIG_BRAM_BASE);
  Inst i;
  memcpy(&i.val, p, sizeof i.val);
  return i;
}

jit_entry_t jit_step_lookup(jit_cache_t *cache, uint32_t pc, Inst i);

bool jit_cache_init(jit_cache_t *cache);
void jit_cache_reset(jit_cache_t *cache);
jit_entry_t jit_lookup(jit_cache_t *cache, uint32_t pc);
void jit_replay(jit_cache_t *cache, uint32_t stop);
#endif
