#!/usr/bin/env bash
# Alternate QEMU Linux user mode and NEMU system mode on the same REF objects.
set -euo pipefail
cd "$(dirname "$0")/../.."
export SDL_VIDEODRIVER=dummy
unset NEMU_JIT_LOG NEMU_JIT_STATS
grep -qx CONFIG_JIT=y .config || { echo 'Enable CONFIG_JIT first.' >&2; exit 1; }
make -s
out=build/qemu-ref
mkdir -p "$out"
tests/qemu/microbench.sh >"$out/build.log"

check_score() {
  local log=$1
  grep -Fq 'input *REF*' "$log"
  [[ $(grep -c 'Passed\.' "$log") == 10 ]]
  grep -q 'MicroBench PASS' "$log"
  awk '/MicroBench PASS/ {print $3}' "$log"
}

printf 'round\tQEMU\tNEMU JIT\n'
for n in {1..5}; do
  q="$out/qemu-round-$n.log"
  j="$out/jit-round-$n.log"
  timeout 30 qemu-mipsel "$out/microbench.elf" >"$q" 2>&1
  NEMU_JIT_STATS=1 timeout 30 build/nemu -b -e "$out/nemu-ref.elf" >"$j" 2>&1
  grep -q 'HIT GOOD TRAP' "$j"
  grep -Eq '^JIT stats native=[1-9]' "$j"
  check_score "$q" >"$q.score"
  check_score "$j" >"$j.score"
  printf '%s\t%s\t%s\n' "$n" "$(<"$q.score")" "$(<"$j.score")"
done
median() { sort -n "$out/$1-round-"{1..5}.log.score | sed -n '3p'; }
printf 'median\t%s\t%s\n' "$(median qemu)" "$(median jit)"
