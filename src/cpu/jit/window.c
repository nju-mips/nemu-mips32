#define _GNU_SOURCE
#include "internal.h"
#if CONFIG_JIT_OPT
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>

extern uint8_t *ddr_alias(uint8_t *base);
static jit_cache_t *active;
static struct sigaction previous;
// Only the JIT view is write-protected. Device writes through the
// original mapping still call jit_invalidate before modifying code.
static uint8_t protected[RAM_SIZE / 4096];
// Entries are appended in emission order. Signal handling requires no
// allocation, code patching or access to the guest's instruction stream.
static struct {
  unsigned access, slow;
} faults[1 << 19];
static unsigned used;

static void fault(int signo, siginfo_t *info, void *ctx) {
  ucontext_t *uc = ctx;
  greg_t *ip = &uc->uc_mcontext.gregs[REG_RIP];
  uintptr_t off = *ip - (uintptr_t)active->rx;
  unsigned lo = 0, hi = used;
  while (lo < hi) {
    unsigned mid = (lo + hi) / 2;
    if (faults[mid].access < off)
      lo = mid + 1;
    else
      hi = mid;
  }
  uintptr_t addr = (uintptr_t)info->si_addr;
  uintptr_t start = (uintptr_t)active->window;
  if (addr - (start - 65536) < (1ULL << 32) + 131072 && lo < used &&
      faults[lo].access == off && info->si_code == SEGV_ACCERR) {
    *ip = (greg_t)(active->rx + faults[lo].slow);
    return;
  }
  sigaction(signo, &previous, NULL);
  raise(signo);
}

bool window_init(jit_cache_t *cache) {
  // Include both signs of the MIPS displacement and the LWL adjustment.
  size_t pad = 65536;
  uint8_t *area = mmap(NULL, (1ULL << 32) + 2 * pad, PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (area == MAP_FAILED)
    return false;
  cache->window = area + pad;
  if (ddr_alias(cache->window + KSEG0_BASE) == MAP_FAILED)
    return false;
  active = cache;
  struct sigaction sa = {.sa_sigaction = fault, .sa_flags = SA_SIGINFO};
  return !sigaction(SIGSEGV, &sa, &previous);
}

void window_reset(void) {
  if (mprotect(active->window + KSEG0_BASE, RAM_SIZE, PROT_READ | PROT_WRITE))
    abort();
  memset(protected, 0, sizeof protected);
  used = 0;
}

void window_protect(unsigned phys) {
  if (phys >= RAM_SIZE || protected[phys / 4096])
    return;
  if (mprotect(active->window + KSEG0_BASE + phys, 4096, PROT_READ))
    abort();
  protected[phys / 4096] = 1;
}

void window_record(uint8_t *access, uint8_t *slow) {
  if (used >= sizeof faults / sizeof *faults)
    abort();
  faults[used].access = access - active->rw;
  faults[used++].slow = slow - active->rw;
}
#endif
