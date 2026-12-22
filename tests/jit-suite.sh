#!/bin/bash
# Run from nemu-mips32 with interrupt_jit_defconfig and sibling test repos.
set -euo pipefail
export SDL_VIDEODRIVER=dummy
unset NEMU_JIT_LOG NEMU_JIT_STATS
out=build/jit-suite
mkdir -p "$out"
tests/jit.sh

check() {
  local name=$1 expected=$2 log="$out/$1.log"
  if ! NEMU_JIT_STATS=1 timeout 120 make -j1 "run-$name" INPUT=REF >"$log" 2>&1; then
    tail -25 "$log" >&2
    exit 1
  fi
  if grep -E 'BAD TRAP|JIT unsupported|MicroBench FAIL|Ignored' "$log"; then exit 1; fi
  [[ $(grep -c 'HIT GOOD TRAP' "$log") == "$expected" ]]
  awk -v expected="$expected" -v name="$name" '
    /^JIT stats / {
      for (j = 3; j <= 5; ++j) { split($j, kv, "="); counts[kv[1]] += kv[2] }
      if ($3 !~ /^native=[1-9][0-9]*$/) exit 1
      n++
    }
    END {
      if (!n || n != expected) exit 1
      printf "%-12s %2d passed   native=%.0f helpers=%.0f fetch_faults=%.0f\n",
        name, n, counts["native"], counts["helpers"], counts["fetch_faults"]
    }' "$log"
}

for name in insttest intrtest extest tlbtest fputest cputests; do
  expected=1
  if [[ $name == cputests ]]; then
    expected=$(find ../nexus-am/tests/cputest -name '*.c' | wc -l)
  fi
  check "$name" "$expected"
  # Compare the final instruction queue and register dump for each program.
  if [[ $name == cputests ]]; then
    images=()
    while IFS= read -r src; do
      images+=("../nexus-am/tests/cputest/build/$(basename "$src" .c)-mips32-npc.elf")
    done < <(find ../nexus-am/tests/cputest -name '*.c')
  else
    images=("../mipstest/$name/build/$name-mips32-npc.elf")
  fi
  for image in "${images[@]}"; do
    timeout 30 build/nemu-interpreter -b -e "$image"
  done >"$out/$name.interp" 2>&1
  [[ $(grep -c 'HIT GOOD TRAP' "$out/$name.interp") == "$expected" ]]
  for suffix in interp log; do
    grep -E '^(0x|\$)' "$out/$name.$suffix" >"$out/$name.$suffix.state"
  done
  diff -u "$out/$name."{interp,log}.state
  if [[ $name == fputest ]]; then
    # Force single-instruction blocks too. Compare every committed PC and
    # register dump, including the exception vectors and branch delay slots.
    for engine in nemu nemu-interpreter; do
      timeout 30 "build/$engine" -c -e "${images[0]}" >"$out/$engine.fp" 2>&1
      grep -q 'HIT GOOD TRAP' "$out/$engine.fp"
      grep -E '^(0x|[$])' "$out/$engine.fp" >"$out/$engine.fp.state"
    done
    cmp "$out/"{nemu,nemu-interpreter}.fp.state
  fi
done

check microbench 1
grep -Fq 'input *REF*' "$out/microbench.log" || {
  echo 'Cached ELF is not REF. Run make clean-microbench and retry.' >&2
  exit 1
}
[[ $(grep -c 'Passed\.' "$out/microbench.log") == 10 ]]
grep 'MicroBench PASS' "$out/microbench.log"
