// Included twice by arithmetic.h, once per scalar format.
#define S REG(i.fs)
#define T REG(i.ft)
#define R REG(i.rs)
#define D REG(i.fd)
#define CALC(op, expr) OP(NAME(op), REG, cpu.fcsr.RM, expr)
CALC(add, FP(add)(S, T, &st))
CALC(sub, FP(sub)(S, T, &st))
CALC(mul, FP(mul)(S, T, &st))
CALC(div, FP(div)(S, T, &st))
CALC(sqrt, FP(sqrt)(S, &st))
// Legacy ABS and NEG signal invalid even for quiet NaNs.
static uint64_t NAME(change_sign)(uint64_t value, bool negate, float_status *st) {
  if (FP(is_any_nan)(value)) {
    st->float_exception_flags |= float_flag_invalid;
    return FP(default_nan);
  }
  return negate ? value ^ SIGN : value & ~SIGN;
}
CALC(abs, NAME(change_sign)(S, false, &st))
CALC(neg, NAME(change_sign)(S, true, &st))
CALC(recip, FP(div)(FP(one), S, &st))
CALC(rsqrt, FP(div)(FP(one), FP(sqrt)(S, &st), &st))

// Pre-R6 COP1X rounds the product before addition. Both steps contribute
// to the exception flags. Negation applies to the rounded result.
CALC(madd, FP(add)(FP(mul)(S, T, &st), R, &st))
CALC(msub, FP(sub)(FP(mul)(S, T, &st), R, &st))
CALC(nmadd, FP(add)(FP(mul)(S, T, &st), R, &st) ^ SIGN)
CALC(nmsub, FP(sub)(FP(mul)(S, T, &st), R, &st) ^ SIGN)
#undef CALC

// Legacy MIPS returns the largest positive integer on invalid conversion.
#define TO_INT(op, dst, bits, rm, limit)                         \
  static void NAME(op)(Inst i) {                                 \
    if (!usable()) return;                                       \
    float_status st = fp_status(rm);                             \
    int64_t value = FP(to_int##bits)(S, &st);                     \
    if (st.float_exception_flags & float_flag_invalid)            \
      value = limit;                                             \
    if (commit(st)) dst(i.fd) = value;                           \
  }
#define CONVERT(op, rm)                          \
  TO_INT(op##_w, WORD, 32, rm, INT32_MAX)        \
  TO_INT(op##_l, PAIR, 64, rm, INT64_MAX)
CONVERT(round, 0)
CONVERT(trunc, 1)
CONVERT(ceil, 2)
CONVERT(floor, 3)
CONVERT(cvt, cpu.fcsr.RM)
#undef CONVERT
#undef TO_INT

static void NAME(mov)(Inst i) {
  if (usable()) D = S;
}
static void NAME(movcf)(Inst i) {
  if (usable() && getFPCondCode(i.cc2) == i.tf) D = S;
}
static void NAME(movz)(Inst i) {
  if (usable() && !cpu.gpr[i.rt]) D = S;
}
static void NAME(movn)(Inst i) {
  if (usable() && cpu.gpr[i.rt]) D = S;
}

static void NAME(compare)(Inst i) {
  if (!usable()) return;
  float_status st = fp_status(cpu.fcsr.RM);
  int relation = (i.cond & 8) ? FP(compare)(S, T, &st)
                              : FP(compare_quiet)(S, T, &st);
  unsigned mask = relation == float_relation_unordered ? 1
                : relation == float_relation_equal ? 2
                : relation == float_relation_less ? 4 : 0;
  if (commit(st)) setFPCondCode(i.cc1, i.cond & mask);
}
#undef S
#undef T
#undef R
#undef D
