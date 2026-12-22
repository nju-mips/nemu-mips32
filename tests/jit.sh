#!/bin/bash
# Run from the repository root after building interrupt_jit_defconfig.
set -euo pipefail
export SDL_VIDEODRIVER=dummy
unset NEMU_INTERPRET NEMU_JIT_LOG
if ! grep -qx 'CONFIG_JIT=y' .config; then
  echo 'Enable CONFIG_JIT and rebuild NEMU before running this test.' >&2
  exit 1
fi

mips-linux-gnu-as -EL -march=mips32 tests/jit.S -o build/jit-test.o
mips-linux-gnu-ld -EL -Ttext-segment=0x80000000 -e _start \
  build/jit-test.o -o build/jit-test.elf

run() {
  local log="build/$1.log"
  timeout 10 build/nemu -b -e build/jit-test.elf >"$log" 2>&1
  grep -q 'HIT GOOD TRAP' "$log"
  grep -q '[$]a0:0x00000011 .*[$]a1:0x00000001 .*[$]a2:0x0000002a .*[$]a3:0x0000002b' "$log"
  sed -n '/last executed instructions/,$p' "$log" >"build/$1.state"
}

NEMU_INTERPRET=1 run interpreter
NEMU_JIT_LOG=1 run translated
if ! grep -q '^JIT ' build/translated.log; then
  echo 'No translated blocks observed. Check host support and rebuild NEMU.' >&2
  exit 1
fi
diff -u build/{interpreter,translated}.state
