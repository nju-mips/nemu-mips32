#include "internal.h"
#if CONFIG_JIT
#include "x86.h"

static jit_cache_t cache;
static struct {
  uint64_t native, helpers, fetch_faults;
} stats;

static void report(void) {
  eprintf("JIT stats native=%lu helpers=%lu fetch_faults=%lu\n", stats.native,
          stats.helpers, stats.fetch_faults);
}

void jit_invalidate(uint32_t offset) {
  if (cache.ram && cache.trace.code[code_line(offset)])
    jit_cache_reset(&cache);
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
    if (!pc)
      break;
    uint32_t end;
    // Direct PCs have bit 31 set. A side exit instead records the
    // cache slot and the length of the executed prefix.
    _Static_assert(SLOTS == 65536, "history slot uses 16 bits");
    if (!(pc >> 31)) {
      unsigned count = pc >> 16;
      pc = cache->blocks[pc & 0xffff].pc;
      end = pc + count * 4;
    } else {
      end = (j || !stop) ? cache->blocks[slot(pc)].end : stop;
    }
    while (end > pc && n < INSTR_QUEUE_SIZE) {
      end -= 4;
      last[n++] = end;
    }
  }
  while (n) {
    uint32_t pc = last[--n];
    instr_enqueue_pc(pc);
    instr_enqueue_instr(fetch(cache, pc).val);
  }
  trace->history[trace->cursor] = 0;
#endif
}

static void retire_chain(jit_trace_t *trace) {
  stats.native += trace->retired;
#if CONFIG_INTR
  // Match check_intrs(), including a Compare match across Count wraparound.
  uint32_t distance = cpu.cp0.compare - cpu.cp0.count[0];
  uint64_t next_match = distance ? distance : (1ULL << 32);
  if (trace->retired >= next_match)
    nemu_set_irq(7, 1);
  cpu.cp0.count[0] += trace->retired;
#endif
  trace->retired = 0;
}

static void finish_step(uint32_t next, enum jit_exit reason);

// A tail call leaves the code cache before a helper can invalidate it.
uint64_t jit_invoke(uint32_t pc, uint32_t bits, jit_helper_t helper) {
  retire_chain(&cache.trace);
  jit_replay(&cache, pc);
  cpu.pc = pc;
  ON_CONFIG(INSTR_LOG, instr_enqueue_pc(pc));
  ON_CONFIG(INSTR_LOG, instr_enqueue_instr(bits));
  stats.helpers++;
  bool in_slot = cpu.is_delayslot;
  helper((Inst){.val = bits});
  // BC1 may start a delay slot or annul it. A helper already in a
  // delay slot instead completes the pending branch.
  finish_step(cpu.pc + 4, !in_slot && cpu.is_delayslot ? DELAY : HELPER);
  return ((uint64_t)HELPER << 32) | pc;
}

static void finish_step(uint32_t next, enum jit_exit reason) {
  if (!cpu.has_exception) {
    if (reason == DELAY) {
      cpu.is_delayslot = true;
      cpu.pc = next;
    } else if (cpu.is_delayslot) {
      cpu.is_delayslot = false;
      cpu.pc = cpu.br_target;
    } else {
      cpu.pc = next;
    }
  }
  jit_finish_instruction();
}

static uint64_t execute(jit_entry_t entry, bool single) {
  cpu.gpr[0] = 0;
  return cache.enter((uint8_t *)&cpu + REG_BIAS,
                     single ? cache.ram : cache.window, &cache.trace, entry,
                     cache.trace.cursor);
}

// IE requires an interrupt check at every boundary. Delay slots need
// precise EPC/BD and mapped fetches need a fresh TLB lookup.
static void single_step(void) {
  Inst i = {0};
  if (cpu.pc & 3) {
    cpu.cp0.badvaddr = cpu.pc;
    raise_exception(EXC_AdEL);
  } else {
    i.val = cpu_read(cpu.pc, 4);
  }
  if (cpu.has_exception) {
    ON_CONFIG(INSTR_LOG, instr_enqueue_pc(cpu.pc));
    stats.fetch_faults++;
    jit_finish_instruction();
    return;
  }

  uint64_t result = execute(jit_step_lookup(&cache, cpu.pc, i), true);
  enum jit_exit reason = result >> 32;
  if (reason == HELPER)
    return;
  ON_CONFIG(INSTR_LOG, instr_enqueue_pc(cpu.pc));
  ON_CONFIG(INSTR_LOG, instr_enqueue_instr(i.val));
  stats.native++;
  finish_step((uint32_t)result, reason);
}

static void run_chain(void) {
  do {
    uint64_t result = execute(jit_lookup(&cache, cpu.pc), false);
    enum jit_exit reason = result >> 32;
    if (reason == HELPER)
      return;
    retire_chain(&cache.trace);
    cpu.pc = (uint32_t)result;
    if (reason == DELAY) {
      cpu.is_delayslot = true;
      break;
    }
  } while (direct(cpu.pc));
  jit_replay(&cache, 0);
}

void jit_exec(uint64_t steps) {
  if (!cache.ram) {
    if (!jit_cache_init(&cache)) {
      eprintf("JIT initialization failed: check RAM layout and executable "
              "mappings\n");
      exit(EXIT_FAILURE);
    }
    if (getenv("NEMU_JIT_STATS"))
      atexit(report);
  }

  // Bounded execution, logging and debugging require one guest instruction
  // per iteration. Both paths execute generated code.
  bool batch = work_mode == MODE_BATCH && steps == UINT64_MAX;
  while (steps && nemu_state == NEMU_RUNNING) {
    if (batch && !cpu.is_delayslot && !cpu.cp0.status.IE && direct(cpu.pc))
      run_chain();
    else
      single_step();
    if (!batch)
      steps--;
  }
}
#endif
