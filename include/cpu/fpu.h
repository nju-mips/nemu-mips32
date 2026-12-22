#pragma once

#include "cpu/reg.h"

// JIT blocks bind the operation at translation time. The interpreter uses
// the same decoder at its COP1 dispatch label.
typedef void (*fpu_op_t)(Inst);
fpu_op_t fpu_decode(Inst inst);
