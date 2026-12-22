#!/usr/bin/env bash
# Relink the same MIPS32 REF objects for QEMU Linux user mode.
set -euo pipefail
cd "$(dirname "$0")/../.."
export AM_HOME=${AM_HOME:-$(realpath ../nexus-am)}
out=$PWD/build/qemu-ref
mkdir -p "$out"
make -s -C "$AM_HOME/apps/microbench" ARCH=mips32-npc INPUT=REF \
  --eval="DST_DIR := $out/obj" --eval="BINARY := $out/nemu-ref"
mips-linux-gnu-as -EL -march=mips32 tests/qemu/linux-o32.S -o "$out/runtime.o"
objects=()
while IFS= read -r src; do
  objects+=("$out/obj/${src%.*}.o")
done < <(cd "$AM_HOME/apps/microbench" && find src/ -name '*.c' -o -name '*.cc')
mips-linux-gnu-ld -EL --gc-sections -static -e _start -o "$out/microbench.elf" \
  "$out/runtime.o" "${objects[@]}" --start-group \
  "$AM_HOME/libs/klib/build/klib-mips32-npc.a" \
  "$AM_HOME/libs/compiler-rt/build/compiler-rt-mips32-npc.a" --end-group
qemu-mipsel "$out/microbench.elf" | tee "$out/run.log"
grep -Fq 'input *REF*' "$out/run.log"
[[ $(grep -c 'Passed\.' "$out/run.log") == 10 ]]
grep -q 'MicroBench PASS' "$out/run.log"
