#include "internal.h"
#if CONFIG_JIT
#include <unistd.h>
#include "cpu/fpu.h"

extern const char *regs[32];
void clear_decode_cache(void);

// Build individual C helper functions from the same memory and system
// semantics as the interpreter. Generated code embeds the selected function
// address, so there is no opcode dispatch or instruction fetch at run time.
#include "../exec/exec-macros.h"
#undef make_exec_handler
#define make_exec_handler(name) static void op_##name(Inst inst)
#undef CHECK_ALIGNED_ADDR
#define CHECK_ALIGNED_ADDR(code, align, addr)                                  \
  do {                                                                         \
    if ((addr) & ((align) - 1)) {                                              \
      cpu.cp0.badvaddr = (addr);                                               \
      raise_exception(EXC_##code);                                             \
      return;                                                                  \
    }                                                                          \
  } while (0)
#define vaddr_read cpu_read
#define vaddr_write cpu_write
#define clear_mmu_cache jit_flush_mmu
#include "../exec/memory.h"
#include "../exec/system.h"
#include "../exec/trap.h"

static void reserved(Inst inst) { raise_exception(EXC_RI); }
static void illegal_fields(Inst inst) {
  cpu.cp0.badvaddr = cpu.pc;
  raise_exception(EXC_RI);
}

static jit_helper_t cop0(Inst i) {
  if (i.rs == 0) return op_mfc0;
  if (i.rs == 4) return op_mtc0;
  if (!(i.rs & 16)) return reserved;
  switch (i.func) {
  case 1: return op_tlbr;
  case 2: return op_tlbwi;
  case 6: return op_tlbwr;
  case 8: return op_tlbp;
  case 24: return op_eret;
  case 32: return op_wait;
  default: return reserved;
  }
}

jit_helper_t jit_select_helper(Inst i) {
  switch (i.op) {
  case 0:
    if (i.func == 1) return fpu_decode(i);
    if (i.func == 12) return op_syscall;
    if (i.func == 13) return op_breakpoint;
    if (i.func == 15) return op_sync;
    switch (i.func) {
    case 0x30: return op_tge;
    case 0x31: return op_tgeu;
    case 0x32: return op_tlt;
    case 0x33: return op_tltu;
    case 0x34: return op_teq;
    case 0x36: return op_tne;
    default: return NULL;
    }
  case 1:
    switch (i.rt) {
    case 8: return op_tgei;
    case 9: return op_tgeiu;
    case 10: return op_tlti;
    case 11: return op_tltiu;
    case 12: return op_teqi;
    case 14: return op_tnei;
    case 31: return op_synci;
    default: return NULL;
    }
  case 0x10: return cop0(i);
  case 0x11:
  case 0x13:
  case 0x31:
  case 0x35:
  case 0x39:
  case 0x3d: return fpu_decode(i);
  case 0x06:
  case 0x16: return i.rt ? illegal_fields : NULL;
  case 0x1f:
    switch (i.func) {
    case 0:
    case 2:
    case 4:
    case 32: return NULL;
    default: return reserved;
    }
  case 0x20: return op_lb;
  case 0x21: return op_lh;
  case 0x22: return op_lwl;
  case 0x23: return op_lw;
  case 0x24: return op_lbu;
  case 0x25: return op_lhu;
  case 0x26: return op_lwr;
  case 0x28: return op_sb;
  case 0x29: return op_sh;
  case 0x2a: return op_swl;
  case 0x2b: return op_sw;
  case 0x2e: return op_swr;
  case 0x2f: return op_cache;
  case 0x30: return op_ll;
  case 0x33: return op_pref;
  case 0x38: return op_sc;
  case 0x12:
  case 0x18 ... 0x1b:
  case 0x1d:
  case 0x1e:
  case 0x27:
  case 0x2c:
  case 0x2d:
  case 0x32:
  case 0x34:
  case 0x36:
  case 0x37:
  case 0x3a ... 0x3c:
  case 0x3e:
  case 0x3f: return reserved;
  default: return NULL;
  }
}
#endif
