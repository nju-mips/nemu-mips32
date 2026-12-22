#include "passes.h"
#if CONFIG_JIT_OPT

// If all address inputs stay word aligned, no individual word access
// needs a guard on the loop backedge. Other inputs run the checked loop.
uint32_t ir_loop_inputs(const ir_block_t *block) {
  const ir_insn_t *last = &block->insn[block->count - 1];
  // Emit at most two short versions. Never hoist through a delay slot,
  // a link-register write or a different entry point.
  if (block->delay || block->count > 16 ||
      (last->kind != IR_BRANCH && last->kind != IR_CMP_BRANCH) || last->dst ||
      last->imm != block->start)
    return 0;

  uint32_t inputs = 0, written = 0;
  for (unsigned i = 0; i + 1 < block->count; ++i) {
    const ir_insn_t *op = &block->insn[i];
    if (op->kind == IR_NOP) continue;
    if (!ir_pure(op) && op->kind != IR_LOAD && op->kind != IR_STORE) return 0;
    if ((op->kind == IR_LOAD || op->kind == IR_STORE) && (op->raw.op & 3) == 3)
      inputs |= (1u << op->lhs) & ~written;
    if (op->kind == IR_SCALED_ADD && op->imm >= 2 && i + 1 < block->count &&
        (op[1].kind == IR_LOAD || op[1].kind == IR_STORE) &&
        op[1].lhs == op->dst)
      inputs |= (1u << op->lhs) & ~written;
    if (!ir_store_only(op)) written |= 1u << op->dst;
  }
  // Work backwards from the alignment required on the next iteration.
  // A register added by this walk (e.g. a stride) must itself be invariant.
  uint32_t required = inputs;
  for (unsigned i = block->count - 1; i--;) {
    const ir_insn_t *op = &block->insn[i];
    if (op->kind == IR_NOP || ir_store_only(op) ||
        !(required & (1u << op->dst)))
      continue;
    required &= ~(1u << op->dst);
    if (op->kind == IR_IMM && op->alu == ADD && !(op->imm & 3))
      required |= 1u << op->lhs;
    else if (op->kind == IR_ALU && op->alu == ADD)
      required |= (1u << op->lhs) | (1u << op->rhs);
    else
      return 0;
  }
  if (required & written & ~inputs) return 0;
  return (inputs | required) & ~1u;
}

#endif
