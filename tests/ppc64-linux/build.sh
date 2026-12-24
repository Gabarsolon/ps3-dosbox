#!/bin/bash
# Builds the test runner inside the Linux test environment.
#   build.sh ppc64   big-endian PowerPC64, run with qemu-ppc64
#   build.sh host    native x86-64, interpreter only (reference results)
set -e
arch=${1:-ppc64}
root=$(cd "$(dirname "$0")/../.." && pwd)
work=${OUT:-$HOME/ps3-dosbox-build}
out=$work/$arch
# compile from a copy: reading headers through the Windows mount is slow
mkdir -p "$work/src"
(
  flock 9
  rsync -a --delete "$root/core" "$root/tests" "$root/app" "$work/src/"
) 9> "$work/lock"
root=$work/src
core=$root/core
common=$core/libretro/deps/common
flags="-O2 -w -DWITH_FAKE_SDL -D__LIBRETRO__ -DHAVE_STDINT_H $EXTRA
 -I$core/src -I$core/libretro -I$common/include -I$core/include -I$core/src/midi/munt -I$core/libretro/fakesdl/SDL
 -include retro_endianness.h -include dynarec.h"
if [ "$arch" = ppc64 ]; then
  cross=powerpc64-linux-gnu-
  flags="$flags -DWORDS_BIGENDIAN=1 -DMSB_FIRST -DDRC_CHECK_PARAMS -DDRC_BLOCK_LOG -mcpu=cell -mno-altivec -fno-pie"
  # the code cache has to be near the program code, like on the PS3
  link="-static -no-pie -Wl,--section-start=.dosbox_codecache=0xF400000"
  co=$core/libretro/co_ppc64be.c
else
  cross=
  flags="$flags -DDISABLE_DYNAREC"
  co=$common/libco/libco.c
fi
mkdir -p "$out"
{
  echo "rule cxx"; echo "  command = ${cross}g++ -std=gnu++17 -MMD -MF \$out.d" $flags "-c \$in -o \$out"; echo "  depfile = \$out.d"
  echo "rule cc";  echo "  command = ${cross}gcc -std=gnu11 -MMD -MF \$out.d" $flags "-c \$in -o \$out"; echo "  depfile = \$out.d"
  echo "rule link"; echo "  command = ${cross}g++ -Wl,--wrap=time,--wrap=gettimeofday,--wrap=ftime $link \$in -o \$out -lm"
  objs=
  for f in $(tr -d '\r' < "$core/libretro/Makefile.common" | sed -n 's/^[[:space:]]*\$(CORE_DIR)\/\(.*\.cpp\).*/\1/p' | grep -v ipx) ../tests/ppc64-linux/runner.cpp; do
    o=$(echo "$f" | tr '/.' '__').o; echo "build $o: cxx $core/$f"; objs="$objs $o"
  done
  for f in $(tr -d '\r' < "$core/libretro/Makefile.common" | sed -n 's/^[[:space:]]*\$(LIBRETRO_COMM_DIR)\/\(.*\.c\).*/\1/p'); do
    o=$(echo "$f" | tr '/.' '__').o; echo "build $o: cc $common/$f"; objs="$objs $o"
  done
  echo "build co.o: cc $co"
  echo "build runner: link$objs co.o"
} > "$out/build.ninja"
ninja -C "$out" -k 0 runner
