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
  if (cd "$d" && timeout 300 "$K" -rmkmf "$d/extconf.rb" > mkmf.out 2>&1 &&
      timeout 300 make top_srcdir=. > make.out 2>&1 &&    # auto_ext.rb adds -I$(top_srcdir), empty outside CRuby's tree
      timeout 300 make install sitearchdir="$out/lib" > install.out 2>&1); then
    echo "OK	$rel" >> "$out/build.log"
  else
    echo "FAIL	$rel" >> "$out/build.log"
  fi
done
echo "$(grep -c '^OK' "$out/build.log") built, $(grep -c '^FAIL' "$out/build.log") failed ($out/build.log)"
