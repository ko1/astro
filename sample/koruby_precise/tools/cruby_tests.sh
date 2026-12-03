#!/usr/bin/env bash
# Run a directory of CRuby's tests (test/<DIR>/test_*.rb) file by file under koruby and CRuby; OUTDIR/summary.txt
# has per-file "tests failures errors skips" of both.
# usage: tools/cruby_tests.sh DIR OUTDIR [JOBS]   (DIR e.g. rubygems, ruby; CRUBY_SRC, CRUBY override the master tree / ruby)
set -u
DIR=${1:?dir}; OUT=${2:?outdir}; J=${3:-8}
KO=$(cd "$(dirname "$0")/.." && pwd)/koruby_precise
SRC=${CRUBY_SRC:-$HOME/ruby/src/master}
CR=${CRUBY:-$HOME/ruby/install/master/bin/ruby}
mkdir -p "$OUT"
# The C extensions under ext/-test-/ that test files require: koruby's built by tools/build_cruby_testext.sh
# (KO_TESTEXT, skipped when absent), CRuby's from its build tree (only -test-, linked into OUT so nothing
# else of .ext shadows the installed ruby's own extensions).
KO_TESTEXT=${KO_TESTEXT:-$HOME/ruby/var/kz/testext/lib}
KO_INC=""; [ -d "$KO_TESTEXT/-test-" ] && KO_INC="-I $KO_TESTEXT"
CR_INC=""
crext=$(ls -d "$SRC"/.ext/*/-test- 2>/dev/null | head -1)
if [ -n "$crext" ]; then mkdir -p "$OUT/.crext"; ln -sfn "$crext" "$OUT/.crext/-test-"; CR_INC="-I $OUT/.crext"; fi
one() {
  local f=$1 b; b=$(basename "$f" .rb)
  for k in ko cr; do
    local r=$KO inc=$KO_INC; [ $k = cr ] && { r=$CR; inc=$CR_INC; }
    # RUBYLIB too: a test's child ruby (assert_in_out_err) gets no -I, and -r-test-/fatal must load there
    (cd "$SRC" && RUBYLIB=${inc#-I } $CAP timeout -s KILL 300 "$r" $inc -I tool/lib -I test/lib tool/test/runner.rb "$f" > "$OUT/$b.$k" 2>&1); echo "rc=$?" >> "$OUT/$b.$k"
  done
}
# One file's memory is capped (TEST_MEM, default 4G): 2026-12-03 test_hash's test_delete_eql_deletes_entry grew koruby
# without bound and the OOM killer took the whole run's 16 G scope.
CAP=""; systemd-run --user --scope -q true 2>/dev/null && CAP="systemd-run --user --scope -q -p MemoryMax=${TEST_MEM:-4G} -p MemorySwapMax=0"
export -f one; export OUT KO SRC CR KO_INC CR_INC CAP
ls "$SRC"/test/"$DIR"/test_*.rb | sed "s|$SRC/||" | xargs -P "$J" -I{} bash -c 'one {}'
for f in "$OUT"/*.ko; do
  b=$(basename "$f" .ko)
  s() { grep -aE '^[0-9]+ tests, ' "$1" | tail -1 | sed -E 's/([0-9]+) tests, [0-9]+ assertions, ([0-9]+) failures, ([0-9]+) errors, ([0-9]+) skips.*/\1 \2 \3 \4/'; }
  k=$(s "$f"); c=$(s "$OUT/$b.cr")
  echo "$b ko=[${k:-NONE $(tail -1 "$f")}] cr=[${c:-NONE $(tail -1 "$OUT/$b.cr")}]"
done > "$OUT/summary.txt"
echo DONE
