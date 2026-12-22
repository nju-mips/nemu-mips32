#include "passes.h"
#if CONFIG_JIT_OPT

// A helper or a fault can observe every register. Only discard a definition
// if another pure instruction overwrites it before any read or side exit.
void ir_eliminate(ir_block_t *block) {
  uint32_t live = UINT32_MAX;
  for (unsigned n = block->count; n--;) {
    ir_insn_t *op = &block->insn[n];
    if (op->kind == IR_NOP) continue;
    if (!ir_pure(op)) {
      live = UINT32_MAX;
      continue;
    }
    uint32_t bit = 1u << op->dst;
    if (!(live & bit)) {
      op->kind = IR_NOP;
      continue;
    }
    live = (live & ~bit) | (1u << op->lhs) | (1u << op->rhs);
  }
}

void ir_combine(ir_block_t *block) {
  // SLL tmp,index,scale followed by ADDU tmp,base,tmp. Both operations
  // are non-trapping and the intermediate value is overwritten.
  for (unsigned n = 1; n < block->count; n++) {
    ir_insn_t *shift = &block->insn[n - 1], *add = &block->insn[n];
    if (shift->kind != IR_SHIFT || shift->shift != SHL || shift->imm > 3 ||
        add->kind != IR_ALU || add->alu != ADD || shift->dst != add->dst)
      continue;
    if ((add->lhs == shift->dst) == (add->rhs == shift->dst)) continue;
    add->kind = IR_SCALED_ADD;
    add->lhs = add->lhs == shift->dst ? add->rhs : add->lhs;
    add->rhs = shift->lhs;
    add->imm = shift->imm;
    shift->kind = IR_NOP;
  }
  // Keep the SLT result visible to both successors, but branch directly on
  // the predicate instead of testing the materialized boolean a second time.
  if (block->count < 2) return;
  ir_insn_t *br = &block->insn[block->count - 1];
  ir_insn_t *cmp = br - 1;
  if (br->kind != IR_BRANCH || br->dst || (br->cond != EQ && br->cond != NE))
    return;
  if ((cmp->kind != IR_ALU && cmp->kind != IR_IMM) ||
      (cmp->alu != SLT && cmp->alu != SLTU))
    return;
  if ((br->lhs == cmp->dst && !br->rhs) || (br->rhs == cmp->dst && !br->lhs))
    br->kind = IR_CMP_BRANCH;
}

void ir_optimize(ir_block_t *block) {
  ir_propagate(block);
  ir_eliminate(block);
  ir_combine(block);
}
#endif
