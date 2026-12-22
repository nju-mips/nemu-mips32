// SoftFloat and FCSR use different encodings for both rounding and flags.
static float_status fp_status(unsigned rm) {
  static const int rounding[] = {float_round_nearest_even, float_round_to_zero,
                                 float_round_up, float_round_down};
  return (float_status){.float_rounding_mode = rounding[rm],
                        .flush_to_zero = cpu.fcsr.fs};
}

// A trapped operation updates Cause, but neither Flags nor its destination.
static bool commit(float_status status) {
  unsigned flags = (uint8_t)status.float_exception_flags;
  unsigned cause = 0;
  if (flags & float_flag_inexact) cause |= 1;
  if (flags & float_flag_underflow) cause |= 2;
  if (flags & float_flag_overflow) cause |= 4;
  if (flags & float_flag_divbyzero) cause |= 8;
  if (flags & float_flag_invalid) cause |= 16;
  if (flags & float_flag_output_denormal) cause |= 3;
  cpu.fcsr.causes = cause;
  if (trap_enabled()) return false;
  cpu.fcsr.flags |= cause;
  return true;
}

#define WORD(r) cpu.fpr32i[(r)]
#define PAIR(r) cpu.fpr64i[(r) >> 1]
#define OP(name, dst, rm, expr)                      \
  static void name(Inst i) {                         \
    if (!usable()) return;                           \
    float_status st = fp_status(rm);                 \
    uint64_t result = (expr);                        \
    if (commit(st)) dst(i.fd) = result;              \
  }

OP(cvt_s_d, WORD, cpu.fcsr.RM, float64_to_float32(PAIR(i.fs), &st))
OP(cvt_d_s, PAIR, cpu.fcsr.RM, float32_to_float64(WORD(i.fs), &st))
OP(cvt_s_w, WORD, cpu.fcsr.RM, int32_to_float32((int32_t)WORD(i.fs), &st))
OP(cvt_d_w, PAIR, cpu.fcsr.RM, int32_to_float64((int32_t)WORD(i.fs), &st))
OP(cvt_s_l, WORD, cpu.fcsr.RM, int64_to_float32((int64_t)PAIR(i.fs), &st))
OP(cvt_d_l, PAIR, cpu.fcsr.RM, int64_to_float64((int64_t)PAIR(i.fs), &st))

// Instantiate each operation for S and D so compiled blocks need no
// format dispatch. FPR pairs hold the low word in the even register.
#define REG WORD
#define NAME(op) op##_s
#define FP(op) float32_##op
#define SIGN (1u << 31)
#include "scalar.h"
#undef SIGN
#undef FP
#undef NAME
#undef REG

#define REG PAIR
#define NAME(op) op##_d
#define FP(op) float64_##op
#define SIGN (1ull << 63)
#include "scalar.h"
#undef SIGN
#undef FP
#undef NAME
#undef REG
#undef OP
#undef WORD
#undef PAIR
