#define SCALAR(fmt)                                                          \
  [0] = add_##fmt, [1] = sub_##fmt, [2] = mul_##fmt, [3] = div_##fmt,       \
  [4] = sqrt_##fmt, [5] = abs_##fmt, [6] = mov_##fmt, [7] = neg_##fmt,      \
  [8] = round_l_##fmt, [9] = trunc_l_##fmt, [10] = ceil_l_##fmt,            \
  [11] = floor_l_##fmt, [12] = round_w_##fmt, [13] = trunc_w_##fmt,         \
  [14] = ceil_w_##fmt, [15] = floor_w_##fmt, [17] = movcf_##fmt,            \
  [18] = movz_##fmt, [19] = movn_##fmt, [21] = recip_##fmt,                 \
  [22] = rsqrt_##fmt, [36] = cvt_w_##fmt, [37] = cvt_l_##fmt,               \
  [48 ... 63] = compare_##fmt

static const fpu_op_t single[64] = {SCALAR(s), [33] = cvt_d_s};
static const fpu_op_t dbl[64] = {SCALAR(d), [32] = cvt_s_d};
#undef SCALAR

static const fpu_op_t cop1x[64] = {
    [0] = lwxc1, [1] = ldxc1, [5] = luxc1, [8] = swxc1, [9] = sdxc1,
    [13] = suxc1, [15] = prefx,
    [32] = madd_s, [33] = madd_d, [40] = msub_s, [41] = msub_d,
    [48] = nmadd_s, [49] = nmadd_d, [56] = nmsub_s, [57] = nmsub_d,
};

fpu_op_t fpu_decode(Inst i) {
  switch (i.op) {
  case 0: return i.nd || i.shamt ? reserved : movci;
  case 0x31: return lwc1;
  case 0x35: return ldc1;
  case 0x39: return swc1;
  case 0x3d: return sdc1;
  case 0x13: return cop1x[i.func] ?: reserved;
  case 0x11: break;
  default: return reserved;
  }
  if (i.fmt < 8 && (i.val & 0x7ff)) return reserved;
  if (i.fmt == FPU_FMT_S || i.fmt == FPU_FMT_D) {
    if (i.func >= 48 && (i.fd & 3)) return reserved;
    if (i.func == 17 && i.nd) return reserved;
    if (i.func >= 4 && i.func < 48 && (i.func < 17 || i.func > 19) && i.ft)
      return reserved;
  }
  switch (i.fmt) {
  case 0: return mfc1;
  case 2: return cfc1;
  case 3: return mfhc1;
  case 4: return mtc1;
  case 6: return ctc1;
  case 7: return mthc1;
  case 8: return bc1;
  case FPU_FMT_S: return single[i.func] ?: reserved;
  case FPU_FMT_D: return dbl[i.func] ?: reserved;
  case FPU_FMT_W:
    if (i.func == 32) return cvt_s_w;
    if (i.func == 33) return cvt_d_w;
    return reserved;
  case FPU_FMT_L:
    if (i.func == 32) return cvt_s_l;
    if (i.func == 33) return cvt_d_l;
    return reserved;
  default: return reserved;
  }
}
