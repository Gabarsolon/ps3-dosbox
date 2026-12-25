#!/bin/bash
# Random instruction tests: interpreter against recompiler on big-endian
# PowerPC64 (qemu), and against the interpreter on the native host.
#   run_cpu_tests.sh [first seed] [number of seeds]
first=${1:-1}
count=${2:-4}
work=${OUT:-$HOME/ps3-dosbox-build}
here=$(cd "$(dirname "$0")" && pwd)
t=$work/cpu; rm -rf "$t"; mkdir -p "$t/com"
for ((s = first; s < first + count; s++)); do
  for b in ${MODES:-16 32 flat}; do for k in ${KINDS:-int string flow fpu $([ $b = flat ] && echo pixel video)}; do echo "$s $b $k"; done; done
done | xargs -P 8 -L 1 bash -c '
  n=$(printf "%s%s%03d" "${3:0:2}" "${2:0:2}" "$1"); n=${n^^}
  python3 -I "'"$here"'/../dos/gen_cpu_test.py" "$1" "$2" "$n" "$3" > "'"$t"'/com/$n.asm" &&
  nasm -O0 -w-all -f bin -o "'"$t"'/com/$n.COM" "'"$t"'/com/$n.asm" || echo "ASSEMBLE FAILED $n"' _
cd "$t/com"
# one emulator per program and core
for f in *.COM; do
  n=${f%.COM}
  for c in normal dynamic host; do mkdir -p "$t/$c/$n"; cp "$f" "$t/$c/$n/"; echo "$c $n"; done
done | xargs -P 8 -L 1 bash -c '
  case $1 in host) cmd="'"$work"'/host/runner normal";; *) cmd="qemu-ppc64 '"$work"'/ppc64/runner $1";; esac
  d="'"$t"'/$1/$2"
  timeout 60 $cmd "$d/$2.COM" 3000 ${CYCLES:-200000} > "$d/log" 2>&1 || echo "FAILED: $1 $2: $(tail -n 1 "$d/log")"
  mv "$d/$2.OUT" "$d/../$2.OUT" 2>/dev/null || echo "NO OUTPUT: $1 $2: $(tail -n 2 "$d/log" | tr "\n" " ")"' _
bad=0; total=0
for f in *.COM; do
  n=${f%.COM}; total=$((total + 1))
  for c in dynamic host; do
    if [ ! -s "$t/$c/$n.OUT" ] || ! cmp -s "$t/normal/$n.OUT" "$t/$c/$n.OUT"; then
      echo "DIFFERENT: $n normal/$c"; bad=$((bad + 1))
    fi
  done
done
echo "programs=$total differences=$bad"
[ $bad = 0 ]
