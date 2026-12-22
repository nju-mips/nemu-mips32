#include "internal.h"
#if HAVE_BLOCK_JIT
#include "x86.h"

static jit_cache_t cache;

void jit_invalidate(uint32_t offset) {
  if (cache.ram && offset < RAM_SIZE && cache.trace.code[offset >> LINE_SHIFT])
    jit_cache_reset(&cache);
}

bool jit_begin(uint64_t steps) {
  return work_mode == MODE_BATCH && steps == UINT64_MAX &&
         !getenv("NEMU_INTERPRET") && jit_cache_init(&cache);
}

// Reconstruct the instruction queue only on exit. A faulting memory
// operation can end the last block early, at the interpreter restart PC.
void jit_replay(jit_cache_t *cache, uint32_t stop) {
#if CONFIG_INSTR_LOG
  jit_trace_t *trace = &cache->trace;
  uint32_t last[INSTR_QUEUE_SIZE];
  unsigned n = 0;
  for (unsigned j = 0; j < HISTORY_SIZE && n < INSTR_QUEUE_SIZE; j++) {
    uint32_t pc = trace->history[(trace->cursor - j) % HISTORY_SIZE];
    if (!pc) break;
    uint32_t end = (j || !stop) ? cache->blocks[slot(pc)].end : stop;
    while (end > pc && n < INSTR_QUEUE_SIZE) {
      end -= 4;
      last[n++] = end;
    }
  }
  while (n) {
    uint32_t pc = last[--n];
    instr_enqueue_pc(pc);
    instr_enqueue_instr(fetch(cache->ram, pc).val);
  }
  trace->history[trace->cursor] = 0;
#endif
}

static void update_timer(jit_trace_t *trace) {
#if CONFIG_INTR
  // Match check_intrs(), including a Compare match across Count wraparound.
  uint32_t distance = cpu.cp0.compare - cpu.cp0.count[0];
  uint64_t next_match = distance ? distance : (1ULL << 32);
  if (trace->retired >= next_match) nemu_set_irq(7, 1);
  cpu.cp0.count[0] += trace->retired;
  trace->retired = 0;
#endif
}

void jit_run(void) {
  if (cpu.is_delayslot || cpu.cp0.status.IE || cpu.has_exception ||
      !direct(cpu.pc))
    return;

  cpu.gpr[0] = 0;
  do {
    jit_entry_t entry = jit_lookup(&cache, cpu.pc);
    uint64_t result = entry((uint8_t *)&cpu + REG_BIAS, cache.ram, &cache.trace,
                            0, cache.targets, cache.trace.cursor);
    update_timer(&cache.trace);
    cpu.pc = (uint32_t)result;
    if (result >> 32) {
      jit_replay(&cache, cpu.pc);
      return;
    }
  } while (direct(cpu.pc));
  jit_replay(&cache, 0);
}
#endif
