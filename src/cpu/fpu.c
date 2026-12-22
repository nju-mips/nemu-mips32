#include "cpu/fpu.h"
#include "cpu/memory.h"
#include "softfloat/softfloat.h"

static void reserved(Inst i) { raise_exception(EXC_RI); }

static bool usable(void) {
  if (cpu.cp0.status.CU & CU1_ENABLE) return true;
  cpu.cp0.cause.CE = 1;
  raise_exception(EXC_CPU);
  return false;
}

static bool trap_enabled(void) {
  if (!(cpu.fcsr.causes & (cpu.fcsr.enables | 32))) return false;
  raise_exception(EXC_FPE);
  return true;
}

static void cfc1(Inst i) {
  if (!usable()) return;
  fcsr_t f = cpu.fcsr;
  uint32_t value;
  switch (i.fs) {
  case 0: value = 0x00330000; break; // FIR: S, D, W, L, paired 32-bit FPRs
  case 25: value = f.fcc0 | (f.fcc1_7 << 1); break;
  case 26: value = f.val & 0x3f07c; break;
  case 28: value = f.RM | (f.fs << 2) | (f.enables << 7); break;
  case 31: value = f.val; break;
  default: return reserved(i);
  }
  cpu.gpr[i.rt] = value;
}

static void ctc1(Inst i) {
  if (!usable()) return;
  uint32_t value = cpu.gpr[i.rt];
  fcsr_t *f = &cpu.fcsr;
  switch (i.fs) {
  case 0: return; // read-only FIR
  case 25:
    f->fcc0 = value;
    f->fcc1_7 = value >> 1;
    return;
  case 26:
    f->flags = value >> 2;
    f->causes = value >> 12;
    break;
  case 28:
    f->RM = value;
    f->fs = value >> 2;
    f->enables = value >> 7;
    break;
  case 31: f->val = value & 0xff83ffff; break;
  default: return reserved(i);
  }
  trap_enabled();
}

static void mfc1(Inst i) {
  if (usable()) cpu.gpr[i.rt] = cpu.fpr32i[i.fs];
}
static void mtc1(Inst i) {
  if (usable()) cpu.fpr32i[i.fs] = cpu.gpr[i.rt];
}
static void mfhc1(Inst i) {
  if (usable()) cpu.gpr[i.rt] = cpu.fpr32i[i.fs | 1];
}
static void mthc1(Inst i) {
  if (usable()) cpu.fpr32i[i.fs | 1] = cpu.gpr[i.rt];
}
static void movci(Inst i) {
  if (usable() && getFPCondCode(i.cc2) == i.tf)
    cpu.gpr[i.rd] = cpu.gpr[i.rs];
}

static void bc1(Inst i) {
  if (!usable()) return;
  bool taken = getFPCondCode(i.cc2) == i.tf;
#if CONFIG_DELAYSLOT
  if (!taken && i.nd) {
    cpu.pc += 4; // annul the delay slot
    return;
  }
  cpu.br_target = cpu.pc + (taken ? 4 + i.simm * 4 : 8);
  cpu.is_delayslot = true;
#else
  if (taken) cpu.pc += i.simm * 4;
#endif
}

static void transfer(uint32_t addr, unsigned reg, unsigned size, bool store) {
  if (!usable()) return;
  if (addr & (size - 1)) {
    cpu.cp0.badvaddr = addr;
    raise_exception(store ? EXC_AdES : EXC_AdEL);
    return;
  }
  if (size == 8) reg &= ~1u;
  if (store) {
    cpu_write(addr, 4, cpu.fpr32i[reg]);
    if (size == 8 && !cpu.has_exception)
      cpu_write(addr + 4, 4, cpu.fpr32i[reg + 1]);
  } else {
    uint32_t lo = cpu_read(addr, 4);
    if (cpu.has_exception) return;
    if (size == 8) {
      uint32_t hi = cpu_read(addr + 4, 4);
      if (cpu.has_exception) return;
      cpu.fpr32i[reg + 1] = hi;
    }
    cpu.fpr32i[reg] = lo;
  }
}

#define OFFSET (cpu.gpr[i.rs] + i.simm)
#define INDEX (cpu.gpr[i.rs] + cpu.gpr[i.rt])
static void lwc1(Inst i) { transfer(OFFSET, i.ft, 4, false); }
static void swc1(Inst i) { transfer(OFFSET, i.ft, 4, true); }
static void ldc1(Inst i) { transfer(OFFSET, i.ft, 8, false); }
static void sdc1(Inst i) { transfer(OFFSET, i.ft, 8, true); }
static void lwxc1(Inst i) { transfer(INDEX, i.fd, 4, false); }
static void swxc1(Inst i) { transfer(INDEX, i.fs, 4, true); }
static void ldxc1(Inst i) { transfer(INDEX, i.fd, 8, false); }
static void sdxc1(Inst i) { transfer(INDEX, i.fs, 8, true); }
static void luxc1(Inst i) { transfer(INDEX & ~7u, i.fd, 8, false); }
static void suxc1(Inst i) { transfer(INDEX & ~7u, i.fs, 8, true); }
static void prefx(Inst i) { usable(); }

#include "fpu/arithmetic.h"
#include "fpu/decode.h"
