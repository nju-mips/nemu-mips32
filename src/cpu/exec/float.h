make_exec_handler(fpu) {
#if CONFIG_DECODE_CACHE
  inst = ds->inst;
#endif
#if CONFIG_DELAYSLOT
  bool in_slot = cpu.is_delayslot;
#endif
  fpu_decode(inst)(inst);
  if (cpu.has_exception) goto exit;
#if CONFIG_DELAYSLOT
  if (!in_slot && cpu.is_delayslot) {
    prepare_delayslot();
  }
#endif
#if CONFIG_DECODE_CACHE
  if (inst.op == 0x11 && inst.rs == 8) {
    cpu.pc += 4;
    ds = decode_cache_fetch(cpu.pc);
    goto exit;
  }
#endif
}
