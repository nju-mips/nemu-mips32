#!/bin/bash
# Build the opposite CONFIG_JIT_OPT setting without touching the active build.
set -euo pipefail
cd "$(dirname "$0")/.."
export SDL_VIDEODRIVER=dummy
unset NEMU_JIT_LOG NEMU_JIT_STATS
tests/jit.sh
if grep -qx 'CONFIG_JIT_OPT=y' .config; then
  active=on
  alternate=off
  option='# CONFIG_JIT_OPT is not set'
else
  active=off
  alternate=on
  option='CONFIG_JIT_OPT=y'
fi
ref=$(mktemp -d "$PWD/build/jit-opt.XXXXXX")
trap 'rm -rf "$ref"' EXIT
cp -R Makefile config.mk Kconfig src include rules kconfig "$ref/"
sed '/CONFIG_JIT_OPT/d' .config >"$ref/.config"
echo "$option" >>"$ref/.config"
(
  cd "$ref"
  kconfig/conf --syncconfig Kconfig
  make -s -j4 >compile.log
  grep -qx '#define CONFIG_JIT 1' include/generated/autoconf.h
  grep -Fxq "$option" .config
)
cp build/nemu "build/nemu-opt-$active"
cp "$ref/build/nemu" "build/nemu-opt-$alternate"
mips-linux-gnu-as -EL -march=mips32r2 tests/jit-opt.S -o build/jit-opt.o
mips-linux-gnu-ld -EL -Ttext-segment=0x80000000 -e _start \
  build/jit-opt.o -o build/jit-opt.elf
for engine in interpreter opt-off opt-on; do
  log="build/ir-$engine.log"
  NEMU_JIT_STATS=1 NEMU_JIT_LOG=1 timeout 10 "build/nemu-$engine" -b \
    -e build/jit-opt.elf >"$log" 2>&1
  grep -q 'HIT GOOD TRAP' "$log"
  if [[ $engine != interpreter ]]; then
    grep -Eq '^JIT stats native=[1-9]' "$log"
  fi
  grep -E '^(0x|[$])' "$log" >"$log.state"
  diff -u build/ir-interpreter.log.state "$log.state"
done
echo 'Interpreter and both JIT configurations agree.'
