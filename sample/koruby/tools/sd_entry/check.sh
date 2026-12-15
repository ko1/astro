#!/bin/bash
# `make test-sd-entry`: PGO-bake fixture.rb and look at the machine code of each SD that holds a C method's function:
#   - every function hole is reached by a direct call (none has its address taken);
#   - the SD's entry pushes fewer registers than the same SD compiled with the call expanded in place
#     (-DKORB_CFN_SITE_INLINE, the negative control), and at most SD_ENTRY_MAX (default 3; gcc 15.2 gives 2 and 3).
# A C call expanded in place makes gcc save callee-saved registers at the SD's entry, on the paths that call nothing too.
# Work files go to tmp/sd_entry/.
set -u
K=$(cd "$(dirname "$0")/../.." && pwd)
W=$K/tmp/sd_entry; F=$K/tools/sd_entry/fixture.rb; MAX=${SD_ENTRY_MAX:-3}
rm -rf "${W:?}" && mkdir -p "$W" && cd "$W" || exit 1
ulimit -c 0; export CCACHE_DISABLE=1
die() { echo "FAIL sd-entry: $1"; exit 1; }
KORUBY_PROFILE=$W/p timeout -s KILL 300 "$K/koruby" --plain "$F" > plain.out 2>&1 || die "plain run (see $W/plain.out)"
ASTRO_CS_STORE_DIR=$W/site KORUBY_PROFILE=$W/p KORUBY_PROF_FILE=$W/prof timeout -s KILL 600 "$K/koruby" --pg-compile "$F" > bake.out 2>&1 || die "--pg-compile (see $W/bake.out)"
ASTRO_CS_STORE_DIR=$W/site KORUBY_PROF_FILE=$W/prof timeout -s KILL 300 "$K/koruby" "$F" > run.out 2>&1
cmp -s plain.out run.out || die "the baked run's output differs: diff $W/plain.out $W/run.out"
cp -a site inplace && rm -rf inplace/pch inplace/op inplace/all.so || exit 1
base=$(sed -n 's/^CFLAGS ?= //p' site/Makefile)
make -C inplace patch CFLAGS="$base -DKORB_CFN_SITE_INLINE" > inplace.make.log 2>&1 || die "the in-place rebuild (see $W/inplace.make.log)"
# <SD> <entry pushes> <holes called> <holes not called>, for each SD object with a function hole
entries() {
  for o in $(grep -l -a _astro_hole_fn_ "$1"/op/*.o 2>/dev/null | sort); do
    n=$(basename "$o" .o)
    objdump -dr --no-show-raw-insn "$o" | awk -v n="$n" '
      $2 == "<" n ">:" { in_sd = 1; next }
      in_sd && /^$/ { in_sd = 0 }
      in_sd && !done { if ($2 == "push") p++; else if ($2 ~ /^(sub|j|call|cmp|test)/) done = 1 }
      /_astro_hole_fn_/ { if (prev ~ /call /) c++; else x++ }
      { prev = $0 }
      END { printf "%s %d %d %d\n", n, p, c, x }'
  done
}
entries site > site.txt; entries inplace > inplace.txt
[ -s site.txt ] || die "no SD holds a function hole (the fixture's C call was not baked)"
fail=0
while read -r n p c x; do
  ip=$(awk -v n="$n" '$1 == n { print $2 }' inplace.txt)
  [ -n "$ip" ] || { echo "FAIL $n: not in the in-place rebuild"; fail=1; continue; }
  if [ "$x" != 0 ] || [ "$c" = 0 ]; then echo "FAIL $n: function holes called directly $c, reached another way $x"; fail=1
  elif [ "$p" -ge "$ip" ]; then echo "FAIL $n: entry pushes $p, not fewer than with the call in place ($ip)"; fail=1
  elif [ "$p" -gt "$MAX" ]; then echo "FAIL $n: entry pushes $p > $MAX (SD_ENTRY_MAX)"; fail=1
  else echo "ok   $n: entry pushes $p (call in place: $ip), function holes called directly $c"; fi
done < site.txt
exit $fail
