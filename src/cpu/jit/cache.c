#define _GNU_SOURCE
#include "x86.h"
#if HAVE_BLOCK_JIT
#include <sys/mman.h>
#include <unistd.h>
#include "device.h"

enum { CODE_SIZE = 1 << 23, BLOCK_RESERVE = 128 * (MAX_INSNS + 2) };
extern device_t ddr_dev;

// Separate writable and executable views of the same code cache.
static bool map_code(jit_cache_t *cache) {
  int fd = memfd_create("nemu-blocks", MFD_CLOEXEC);
  if (fd < 0) return false;
  if (ftruncate(fd, CODE_SIZE)) {
    close(fd);
    return false;
  }
  uint8_t *rw =
      mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  uint8_t *rx = mmap(NULL, CODE_SIZE, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
  close(fd);
  if (rw != MAP_FAILED && rx != MAP_FAILED) {
    cache->rw = rw;
    cache->rx = rx;
    return true;
  }
  if (rw != MAP_FAILED) munmap(rw, CODE_SIZE);
  if (rx != MAP_FAILED) munmap(rx, CODE_SIZE);
  return false;
}

void jit_cache_reset(jit_cache_t *cache) {
  memset(cache->blocks, 0, sizeof cache->blocks);
  memset(&cache->trace, 0, sizeof cache->trace);
  // All empty jump slots share a stub returning the incoming guest PC.
  emitter_t stub = {.out = cache->rw, .limit = cache->rw + CODE_SIZE};
  x86_return(&stub);
  cache->next = stub.out;
  for (unsigned j = 0; j < SLOTS; j++)
    cache->targets[j] = cache->rx;
}

bool jit_cache_init(jit_cache_t *cache) {
  if (!cache->ram) {
    if (ddr_dev.size != RAM_SIZE || ddr_dev.start) return false;
    for (unsigned p = 0; p < RAM_SIZE; p += 4096)
      if (find_device(p) != &ddr_dev) return false;
    if (!map_code(cache)) return false;
    cache->ram = ddr_dev.map(0, RAM_SIZE);
  }
  jit_cache_reset(cache);
  return true;
}

jit_entry_t jit_lookup(jit_cache_t *cache, uint32_t pc) {
  unsigned id = slot(pc);
  jit_block_t *block = &cache->blocks[id];
  if (block->pc == pc) return block->entry;
  if (block->pc || cache->next - cache->rw > CODE_SIZE - BLOCK_RESERVE) {
    // History refers to the old block boundaries.
    jit_replay(cache, 0);
    jit_cache_reset(cache);
  }

  emitter_t e = {
      .start = pc, .out = cache->next, .limit = cache->next + BLOCK_RESERVE};
  uint8_t *entry = x86_entry(&e);
  block->end = jit_translate(&e, cache->ram);
  block->pc = pc;
  block->entry = (jit_entry_t)(cache->rx + (entry - cache->rw));
  for (uint32_t p = pc; p < block->end; p += 4)
    cache->trace.code[(p - KSEG0_BASE) >> LINE_SHIFT] = 1;
  cache->targets[id] = cache->rx + (cache->next - cache->rw);
  if (getenv("NEMU_JIT_LOG"))
    eprintf("JIT %08x..%08x (%td bytes)\n", pc, block->end,
            e.out - cache->next);
  cache->next = e.out;
  return block->entry;
}
#endif
