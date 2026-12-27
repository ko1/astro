#!/bin/bash
# `make test-prelude-bake`: every prelude body built from prelude_ast.so (the lazy ones too) binds to the preload
# store's SD and weaves, as the parsed prelude does.  Bakes the preload store when stale, then binds and weaves all
# bodies at startup (KORUBY_BIND=eager, KORUBY_INSTANTIATE=all) and reads the loader's counts (ASTRO_LD_STATS=1).
# Fails if prelude_ast.so was not used, if a weave fails for a reason other than already_woven, or if fewer bodies
# bind than with the parse (KORUBY_PRELUDE_AST=0).  KORUBY= runs another binary.  Work files: tmp/prelude_bake/.
set -u
K=$(cd "$(dirname "$0")/../.." && pwd)
B=${KORUBY:-$K/koruby}
W=$K/tmp/prelude_bake
rm -rf "${W:?}" && mkdir -p "$W" || exit 1
cd "$W" || exit 1
ulimit -c 0
if ! CCACHE_DISABLE=1 timeout -s KILL 1200 "$B" --aot-compile --disable-gems -e '' > bake.log 2>&1; then
  echo "FAIL prelude-bake: --aot-compile (see $W/bake.log)"; exit 1
fi
rm -rf "${W:?}/code_store"
run() {   # $1 = label, $2 = KORUBY_PRELUDE_AST
  KORUBY_PRELUDE_AST=$2 KORUBY_BIND=eager KORUBY_INSTANTIATE=all ASTRO_LD_STATS=1 \
    timeout -s KILL 300 "$B" --disable-gems -e '' > "$1.log" 2>&1
}
run ast v || { echo "FAIL prelude-bake: run (see $W/ast.log)"; exit 1; }
run parse 0 || { echo "FAIL prelude-bake: run (see $W/parse.log)"; exit 1; }
fail=0
grep -q '^koruby: prelude_ast.so: built' ast.log || { echo "FAIL prelude-bake: prelude_ast.so was not used (see $W/ast.log)"; fail=1; }
for m in ast parse; do
  bad=$(grep -E '^astro_ld:   fail ' "$m.log" | grep -v ' already_woven ')
  if [ -n "$bad" ]; then echo "FAIL prelude-bake ($m): weave failed: $bad"; fail=1; fi
done
nb() { sed -n 's/.*not_baked[^=]*=\([0-9]*\).*/\1/p' "$1.log"; }
na=$(nb ast); np=$(nb parse)
if [ -z "$na" ] || [ -z "$np" ]; then echo "FAIL prelude-bake: no loader counts (see $W/*.log)"; exit 1; fi
if [ "$na" -gt "$np" ]; then echo "FAIL prelude-bake: not baked $na with prelude_ast.so, $np with the parse"; fail=1; fi
[ $fail = 0 ] && echo "ok   prelude-bake (not baked: $na with prelude_ast.so, $np with the parse)"
exit $fail
