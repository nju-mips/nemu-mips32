#include "emit.h"
#include "opt/passes.h"
#if CONFIG_JIT

// Translation can look past a fault or a store to code. Diagnose only
// when the generated block actually reaches this instruction.
static void unsupported(Inst i) {
  eprintf("JIT unsupported instruction at pc=%08x instr=%08x\n", cpu.pc, i.val);
  exit(EXIT_FAILURE);
}

static void memory(emitter_t *e, const ir_insn_t *op, uint32_t pc) {
  Inst i = op->raw;
  bool merge = i.op == 0x22 || i.op == 0x26;
  bool atomic = i.op == 0x30 || i.op == 0x38;
  int width = merge || atomic ? 4 : (i.op & 3) + 1;
  // LWL at byte 3 and LWR at byte 0 read a complete word. Other offsets
  // use the original instruction's merge semantics on the slow path.
  int offset = i.simm - (i.op == 0x22 ? 3 : 0);
  x86_memory(e, pc, op->lhs, offset, op->dst, width, op->kind == IR_STORE,
             !(i.op & 4));
  if (i.op == 0x38) x86_constant(e, op->dst, 1);
}

// Low bits proven zero along this path. A slow memory operation
// leaves the trace, so successful alignment tests also establish facts.
static void track_alignment(emitter_t *e, const ir_insn_t *op) {
  int d = op->dst, s = op->lhs;
  if (op->kind != IR_NOP && op->kind != IR_LOAD && op->kind != IR_STORE) {
    if (ir_pure(op)) {
      unsigned align = 0;
      if (op->kind == IR_CONST) align = ~op->imm;
      if (op->kind == IR_MOVE) align = e->alignment[s];
      if (op->kind == IR_IMM && op->alu == ADD)
        align = e->alignment[s] & ~op->imm;
      if (op->kind == IR_SCALED_ADD)
        align = e->alignment[s] & ((1u << op->imm) - 1);
      // Retain only consecutive low zero bits. Carries can affect bit 1
      // whenever the least significant bit is unknown.
      if (d) e->alignment[d] = (align & 1) ? (align & 3) : 0;
    } else if (op->kind != IR_CMP_BRANCH && (op->kind != IR_BRANCH || d))
      memset(e->alignment, 0, sizeof e->alignment);
  }
}

static void emit_op(emitter_t *e, const ir_insn_t *op, uint32_t pc) {
  Inst i = op->raw;
  e->inst = i;
  int d = op->dst, s = op->lhs, t = op->rhs;
  track_alignment(e, op);
  switch (op->kind) {
  case IR_NOP: break;
  case IR_CONST: x86_constant(e, d, op->imm); break;
  case IR_MOVE: x86_move(e, d, s); break;
  case IR_ALU: x86_alu(e, op->alu, d, s, t); break;
  case IR_IMM: x86_imm(e, op->alu, d, s, op->imm); break;
  case IR_SHIFT: x86_shift(e, op->shift, d, s, op->imm, false); break;
  case IR_SHIFT_VAR: x86_shift(e, op->shift, d, s, t, true); break;
  case IR_SCALED_ADD: x86_scaled_add(e, d, s, t, op->imm); break;
  case IR_LOAD:
  case IR_STORE: memory(e, op, pc); break;
  case IR_CHECKED:
    x86_checked(e, pc, d, s, i.op ? i.simm : t, i.op == 8,
                !i.op && i.func == 0x22);
    break;
  case IR_CMOV: x86_cmov(e, d, s, t, i.func == 11); break;
  case IR_HILO: {
    int reg = (i.func & 2) ? REG_LO : REG_HI;
    if (i.func & 1)
      x86_move(e, reg, s);
    else
      x86_move(e, d, reg);
    break;
  }
  case IR_MULT:
    x86_mult(e, s, t, !(i.func & 1), !i.op ? 0 : i.func < 4 ? 1 : -1);
    break;
  case IR_DIV: x86_div(e, s, t, i.func == 0x1a); break;
  case IR_CLZ: x86_count_leading(e, i.rd, s, i.func == 33); break;
  case IR_EXT: x86_extract(e, d, s, i.shamt, UINT32_MAX >> (31 - i.rd)); break;
  case IR_INS:
    x86_insert(e, d, s, i.shamt,
               (UINT32_MAX >> (31 - i.rd)) & (UINT32_MAX << i.shamt));
    break;
  case IR_BSHFL:
    if (i.shamt == 2)
      x86_wsbh(e, i.rd, i.rt);
    else
      x86_extend(e, i.rd, i.rt, i.shamt == 16 ? 1 : 2);
    break;
  case IR_FP_TRANSFER:
    x86_fpu_transfer(e, pc, i.rt, i.fs | (i.fmt & 1), i.fmt & 4);
    break;
  case IR_FP_MOVE: x86_fpu_move(e, pc, i.fd, i.fs, i.fmt == FPU_FMT_D); break;
  case IR_CMP_BRANCH:
    x86_predicate_branch(e, pc + 8, op->imm, op[-1].alu == SLTU,
                         op->cond == EQ);
    break;
  case IR_BRANCH:
    if (d) x86_constant(e, d, pc + 8);
    x86_branch(e, pc + 8, op->imm, op->cond, s, t);
    break;
  case IR_JUMP:
    if (d) x86_constant(e, d, pc + 8);
    x86_jump(e, pc + 8, op->imm);
    break;
  case IR_JUMP_REG:
    if (d) x86_constant(e, d, pc + 8);
    x86_jump_reg(e, pc + 8, s);
    break;
  case IR_HELPER: x86_helper(e, pc, jit_select_helper(i) ?: unsupported); break;
  }
}

static void emit_segment(emitter_t *e, const ir_block_t *block) {
  const ir_insn_t *last = &block->insn[block->count - 1];
  e->alignment[IR_TEMP] = 0;
  e->alignment[0] = 3;
  if (!e->loop && block->live_in) x86_move(e, IR_TEMP, block->local);
  if (block->local) {
    e->alignment[IR_TEMP] = e->alignment[block->local];
    e->alignment[block->local] = 0;
  }
  for (unsigned n = 0; n < block->count; n++) {
    const ir_insn_t *op = &block->insn[n];
    // On a split edge the predicate is a known constant on each
    // successor. Keep CMP adjacent to Jcc and write the result there.
    e->flags_only = e->extend && last->kind == IR_CMP_BRANCH &&
                    n + 2 == block->count && op->dst != IR_TEMP;
    // Forward only within straight-line code, never through helper exits.
    if (!ir_pure(op) && op->kind != IR_LOAD && op->kind != IR_STORE &&
        (op->kind != IR_BRANCH || op->dst))
      e->saved_at = NULL;
    emit_op(e, op, block->start + n * 4);
    if (!ir_pure(op) && op->kind != IR_LOAD) e->saved_at = NULL;
    if (e->flags_only) {
      e->exits[e->nexits].predicate = op->dst;
      e->exits[e->nexits].value = last->cond == NE;
    }
    if (op->kind == IR_CMP_BRANCH && e->extend && op[-1].dst != IR_TEMP)
      x86_constant(e, op[-1].dst, op->cond == EQ);
    if (op->kind != IR_NOP && op->dst == IR_TEMP && !ir_store_only(op))
      e->spill = block->local;
    if (e->spill && n + 1 == block->limit) {
      x86_move(e, e->spill, IR_TEMP);
      e->spill = 0;
    }
  }
  if (last->kind < IR_BRANCH) x86_jump(e, block->end, block->end);
}

// A failed guard runs the same guest block with per-access checks.
// Only the backedge needs another history entry for the fast version.
static void emit_loop(emitter_t *e, const ir_block_t *block, uint32_t inputs) {
  int first = __builtin_ctz(inputs);
  load(e, first);
  for (int r = first + 1; r < 32; r++)
    if (inputs & (1u << r)) operand(e, 0x0b, 0, r);
  emit(0xa8, 3, 0x0f, 0x85);
  imm(e, 0);
  uint8_t *cold = e->out - 4;
  if (block->live_in) x86_move(e, IR_TEMP, block->local);
  emit(0xeb, 0);
  uint8_t *initial = e->out - 1;
  e->loop = e->out;
  x86_history(e);
  patch_skip(e, initial);
  for (int r = 1; r < 32; r++)
    if (inputs & (1u << r)) e->alignment[r] = 3;
  emit_segment(e, block);
  int32_t distance = e->out - (cold + 4);
  memcpy(cold, &distance, 4);
  e->loop = NULL;
  memset(e->alignment, 0, sizeof e->alignment);
}

uint32_t jit_translate(emitter_t *e, const jit_cache_t *cache) {
  ir_block_t block;
  uint32_t pc = e->start;
  // Continue along the fall-through of a forward branch. Each segment
  // has its own register allocation so either successor sees all writes.
  do {
    unsigned limit = MAX_INSNS - (pc - e->start) / 4;
    ir_decode(&block, cache, pc, e->single, e->inst, limit);
    unsigned inputs = 0;
    const ir_insn_t *last = &block.insn[block.count - 1];
#if CONFIG_JIT_OPT
    if (!e->single && block.count > 1) {
      ir_optimize(&block);
      uint32_t pinned = 0;
      for (int r = 1; r < 32; r++)
        if (host(r)) pinned |= 1u << r;
      if (block.start == e->start) inputs = ir_loop_inputs(&block);
      ir_allocate(&block, pinned, inputs);
      // Hoist the temporary load only if the loop never modifies it.
      if (inputs && block.live_in) {
        for (unsigned i = 0; i < block.limit; i++)
          if (block.insn[i].kind != IR_NOP && block.insn[i].dst == IR_TEMP &&
              !ir_store_only(&block.insn[i]))
            inputs = 0;
      }
    }
#endif
    e->delay = block.delay;
    e->extend = HAS_CONFIG(JIT_OPT) && !block.delay &&
                (last->kind == IR_BRANCH || last->kind == IR_CMP_BRANCH) &&
                last->imm > block.end && direct(block.end) &&
                block.end - e->start < 4 * MAX_INSNS;
    if (inputs) emit_loop(e, &block, inputs);
    emit_segment(e, &block);
    pc = block.end;
  } while (e->extend);
  x86_finish_exits(e);
  return pc;
}
#endif
