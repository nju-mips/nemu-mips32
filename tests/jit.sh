#!/bin/bash
# Run from the repository root after building interrupt_jit_defconfig.
set -euo pipefail
export SDL_VIDEODRIVER=dummy
unset NEMU_JIT_LOG NEMU_JIT_STATS
if ! grep -qx 'CONFIG_JIT=y' .config; then
  echo 'Enable CONFIG_JIT and rebuild NEMU before running this test.' >&2
  exit 1
fi

# Compile a separate reference binary without changing the active build.
make -s
ref=$(mktemp -d "$PWD/build/jit-reference.XXXXXX")
trap 'rm -rf "$ref"' EXIT
cp -R Makefile config.mk Kconfig src include rules kconfig "$ref/"
sed 's/^CONFIG_JIT=y$/# CONFIG_JIT is not set/' .config >"$ref/.config"
(
  cd "$ref"
  kconfig/conf --syncconfig Kconfig
  make -s -j4 >compile.log
  ! grep -q '^#define CONFIG_JIT ' include/generated/autoconf.h
)
cp "$ref/build/nemu" build/nemu-interpreter

mips-linux-gnu-as -EL -march=mips32 tests/jit.S -o build/jit-test.o
mips-linux-gnu-ld -EL -Ttext-segment=0x80000000 -e _start \
  build/jit-test.o -o build/jit-test.elf

run() {
  local log="build/$1.log"
  timeout 10 "$2" -b -e build/jit-test.elf >"$log" 2>&1
  grep -q 'HIT GOOD TRAP' "$log"
  grep -q '[$]a0:0x00000011 .*[$]a1:0x00000001 .*[$]a2:0x0000002a .*[$]a3:0x0000002b' "$log"
  grep -E '^(0x|\$)' "$log" >"build/$1.state"
}

run interpreter build/nemu-interpreter
NEMU_JIT_LOG=1 NEMU_JIT_STATS=1 run translated build/nemu
if ! grep -q '^JIT ' build/translated.log; then
  echo 'No translated blocks observed. Check host support and rebuild NEMU.' >&2
  exit 1
fi
grep -Eq '^JIT stats native=[1-9][0-9]* helpers=[0-9]+ fetch_faults=' build/translated.log
diff -u build/{interpreter,translated}.state

# The reference accepts MFC1. The integer JIT must reject it without
# any special runtime flags.
mips-linux-gnu-as -EL -march=mips32 -o build/jit-unsupported.o <<'ASM'
.set noreorder
.text
.globl _start
_start:
  mfc1 $t0, $f0
  lui $t1, 0xb000
  sw $zero, 0($t1)
ASM
mips-linux-gnu-ld -EL -Ttext-segment=0x80000000 -e _start \
  build/jit-unsupported.o -o build/jit-unsupported.elf
timeout 10 build/nemu-interpreter -b -e build/jit-unsupported.elf >build/reference.log 2>&1
grep -q 'HIT GOOD TRAP' build/reference.log
if timeout 10 build/nemu -b -e build/jit-unsupported.elf >build/reject.log 2>&1; then
  echo 'JIT unexpectedly accepted an unsupported instruction' >&2
  exit 1
fi
grep -q 'JIT unsupported instruction at pc=' build/reject.log
