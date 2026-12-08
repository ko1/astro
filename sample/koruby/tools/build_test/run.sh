#!/bin/bash
# `make test-build`: --build each tools/build_test/*.rb into an exe and compare its output with the
# interpreter's (plain, then STRESS 17 + PURGE).  Work files go to tmp/build_test/.
set -u
K=$(cd "$(dirname "$0")/../.." && pwd)
W=$K/tmp/build_test
mkdir -p "$W" || exit 1
ulimit -c 0
fail=0
for f in "$K"/tools/build_test/*.rb; do
  b=$(basename "$f" .rb)
  d=$W/$b
  rm -rf "${d:?}" && mkdir -p "$d" || exit 1
  (cd "$d" && "$K/koruby" --plain "$f" > interp.out 2>&1)
  if ! (cd "$d" && CCACHE_DISABLE=1 "$K/koruby" --build "$d/prog.exe" "$f" > build.log 2>&1) || [ ! -x "$d/prog.exe" ]; then
    echo "FAIL $b: --build (see $d/build.log)"; fail=1; continue
  fi
  (cd "$d" && ./prog.exe > exe.out 2>&1)
  (cd "$d" && BARUBY_GC_STRESS=17 BARUBY_GC_PURGE=1 KORUBY_HW_CHECK=4096 ARO_GC_QUIET=1 ./prog.exe > exe-stress.out 2>&1)
  for o in exe exe-stress; do
    if cmp -s "$d/interp.out" "$d/$o.out"; then echo "ok   $b ($o)"; else echo "FAIL $b ($o): diff $d/interp.out $d/$o.out"; fail=1; fi
  done
done
exit $fail
