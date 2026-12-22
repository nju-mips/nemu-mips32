#pragma once
#include "../ir/ir.h"
#if CONFIG_JIT_OPT
uint32_t ir_loop_inputs(const ir_block_t *block);
void ir_propagate(ir_block_t *block);
void ir_eliminate(ir_block_t *block);
void ir_combine(ir_block_t *block);
void ir_allocate(ir_block_t *block, uint32_t pinned, uint32_t invariant);
#endif
