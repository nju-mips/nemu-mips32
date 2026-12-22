#include "passes.h"
#if CONFIG_JIT_OPT

// The block ABI pins the same seven GPRs on every edge. Allocate one
// additional scratch register to the most frequently accessed unpinned
// GPR in the straight-line prefix. Charge for live-in and live-out copies.
void ir_allocate(ir_block_t *block, uint32_t pinned, uint32_t invariant) {
  int score[32] = {0};
  uint32_t written = 0, read = 0;
  unsigned limit = 0;
  for (; limit < block->count; limit++) {
    ir_insn_t *op = &block->insn[limit];
    if (op->kind == IR_NOP) continue;
    if (!ir_pure(op) && op->kind != IR_LOAD && op->kind != IR_STORE) break;
    score[op->lhs]++;
    score[op->rhs]++;
    read |= ((1u << op->lhs) | (1u << op->rhs)) & ~written;
    if (!ir_store_only(op)) {
      score[op->dst]++;
      written |= 1u << op->dst;
    }
  }
  int best = 0;
  unsigned reg = 0;
  for (unsigned r = 1; r < 32; r++) {
    if (pinned & (1u << r)) continue;
    int gain = score[r] - !!(read & (1u << r)) - !!(written & (1u << r));
    if (score[r] && (invariant & (1u << r)) && !(written & (1u << r))) gain++;
    if (gain > best) {
      reg = r;
      best = gain;
    }
  }
  if (!reg) return;
  if (limit + 1 == block->count && block->insn[limit].kind == IR_BRANCH &&
      !block->insn[limit].dst) {
    ir_insn_t *br = &block->insn[limit];
    if (br->lhs == reg) br->lhs = IR_TEMP;
    if (br->rhs == reg) br->rhs = IR_TEMP;
  }
  block->local = reg;
  block->live_in = read & (1u << reg);
  block->limit = limit;
  for (unsigned n = 0; n < limit; n++) {
    ir_insn_t *op = &block->insn[n];
    if (op->kind == IR_NOP) continue;
    if (op->lhs == reg) op->lhs = IR_TEMP;
    if (op->rhs == reg) op->rhs = IR_TEMP;
    if (op->dst == reg) op->dst = IR_TEMP;
  }
}
#endif
