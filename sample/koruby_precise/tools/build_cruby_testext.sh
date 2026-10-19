#!/usr/bin/env bash
# CRuby の ext/-test-/* (test/ruby が require '-test-/x' で読む C 拡張) を koruby の mkmf で
# .kompat.so に組み、<out>/lib/-test-/... に置く。cruby_tests.sh は <out>/lib を -I に足す。
#   bash tools/build_cruby_testext.sh <cruby_src> <out>
# 組めないもの (CRuby の内部 API を使う) は飛ばし、<out>/build.log に OK / FAIL を 1 行ずつ残す。
set -u
here=$(cd "$(dirname "$0")" && pwd)
K=${K:-$here/../koruby_precise}
[ -x "$K" ] || { echo "FAILED: K=$K is not an executable" >&2; exit 2; }
src=$1/ext/-test-
out=$(mkdir -p "$2" && cd "$2" && pwd)
[ -d "$src" ] || { echo "FAILED: no $src" >&2; exit 2; }
rm -rf "$out/build" "$out/lib"
mkdir -p "$out/build/ext" "$out/lib"
# the CRuby tree has its own build products in place: copy the sources only.  The copy sits under
# ext/ because auto_ext.rb names the feature from $0's /ext/-test-/...
rsync -a --exclude Makefile --exclude '*.o' --exclude '*.so' --exclude mkmf.log --exclude extconf.h \
      --exclude '.*.time' "$src/" "$out/build/ext/-test-/" || { echo "FAILED: rsync" >&2; exit 2; }
: > "$out/build.log"
find "$out/build/ext/-test-" -name extconf.rb | sort | while read -r ec; do
  d=$(dirname "$ec")
  rel=${d#"$out/build/ext/"}
  build() {
    (cd "$d" && timeout 300 "$K" -rmkmf "$d/extconf.rb" > mkmf.out 2>&1 &&
     timeout 300 make top_srcdir=. > make.out 2>&1 &&    # auto_ext.rb adds -I$(top_srcdir), empty outside CRuby's tree
     timeout 300 make install sitearchdir="$out/lib" > install.out 2>&1)
  }
  if build; then
    echo "OK	$rel" >> "$out/build.log"
    continue
  fi
  # an auto_ext extension is one Init per .c: the parts that compile still load without the rest
  # (test_string requires -test-/string at the top; only some of its tests use the parts koruby lacks)
  if grep -q auto_ext "$ec" && (cd "$d" && timeout 300 "$K" -rmkmf "$d/extconf.rb" > mkmf.out 2>&1); then
    drop=""
    for cf in "$d"/*.c; do
      b=$(basename "$cf" .c)
      [ "$b" = init ] && continue
      (cd "$d" && timeout 300 make top_srcdir=. "$b.o" > /dev/null 2>&1) || drop="$drop $b.c"
    done
    left=$(ls "$d"/*.c | grep -vc '/init\.c$')
    ndrop=$(echo $drop | wc -w)
    if [ -n "$drop" ] && [ "$left" -gt "$ndrop" ]; then
      (cd "$d" && rm -f $drop && make clean > /dev/null 2>&1)
      if build; then echo "PARTIAL	$rel	(without$drop)" >> "$out/build.log"; continue; fi
    fi
  fi
  echo "FAIL	$rel" >> "$out/build.log"
done
echo "$(grep -c '^OK' "$out/build.log") built, $(grep -c '^PARTIAL' "$out/build.log") partial, $(grep -c '^FAIL' "$out/build.log") failed ($out/build.log)"
