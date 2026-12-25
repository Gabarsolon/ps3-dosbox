#!/bin/bash
# Runs all kinds of random programs one after the other in one DOS session, so
# later programs get memory whose old code was translated already. Compares the
# recompiler (PowerPC in qemu) with the interpreter of the PC.
#   run_chain_tests.sh [first seed] [number of seeds]
export work=${OUT:-$HOME/ps3-dosbox-build} t=${OUT:-$HOME/ps3-dosbox-build}/chain
export gen=$(cd "$(dirname "$0")/../dos" && pwd)/gen_cpu_test.py
rm -rf "$t"; mkdir -p "$t"
seq ${1:-1} $((${1:-1} + ${2:-4} - 1)) | xargs -P 8 -I{} bash -c '
  s={}; d=$t/$s; mkdir -p "$d/dynamic" "$d/host"; cd "$d"
  for b in 16 32 flat based paged; do for k in int string flow fpu mix; do
    n=$(printf "%s%s%04d" ${k:0:2} ${b:0:2} $s); n=${n^^}
    python3 -I "$gen" $s $b $n $k > $n.asm && nasm -O0 -w-all -f bin -o dynamic/$n.COM $n.asm && printf "$n.COM\r\n"
  done; done | sort -R --random-source=<(yes $s) > dynamic/ALL.BAT
  printf "echo done > DONE.TXT\r\n" >> dynamic/ALL.BAT; cp dynamic/* host/
  timeout 300 qemu-ppc64 "$work/ppc64/runner" dynamic "$d/dynamic/ALL.BAT" 40000 200000 > dynamic.log 2>&1 &
  timeout 300 "$work/host/runner" normal "$d/host/ALL.BAT" 40000 200000 > host.log 2>&1; wait
  equal=0
  for f in dynamic/*.COM; do
    n=$(basename $f .COM)
    if [ -s host/$n.OUT ] && cmp -s host/$n.OUT dynamic/$n.OUT; then equal=$((equal + 1)); else
      # some FPU results depend on the CPU: ask the interpreter on PowerPC
      mkdir -p normal; cp dynamic/$n.COM normal/
      timeout 60 qemu-ppc64 "$work/ppc64/runner" normal "$d/normal/$n.COM" 3000 200000 > normal.log 2>&1
      if [ -s normal/$n.OUT ] && cmp -s normal/$n.OUT dynamic/$n.OUT; then equal=$((equal + 1)); echo "$n: PC different, PowerPC interpreter equal"
      else echo "DIFFERENT: $n"; fi
    fi
  done
  [ -f dynamic/DONE.TXT ] && [ -f host/DONE.TXT ] || echo "NOT FINISHED: seed $s"
  echo "seed $s: equal=$equal"' | tee "$t/result.txt"
! grep -q "DIFFERENT\|NOT FINISHED" "$t/result.txt"
