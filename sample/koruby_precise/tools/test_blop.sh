#!/bin/bash
# make test-blop: the blop tests (rubyharness t/hand/blop_*.rb and the socket ones) under each blop engine binary —
# ./koruby_precise (as built), ./koruby_precise_epoll, ./koruby_precise_uring — plain and under GC STRESS+PURGE,
# each diffed against the reference CRuby's stdout.  Exit 1 on any difference or missing binary.
#   RUBY=<reference ruby> bash tools/test_blop.sh
set -u
: "${RUBY:?RUBY= the reference ruby}"
HAND=${RUBYHARNESS:-$HOME/ruby/rubyharness}/t/hand
TESTS=$(ls $HAND/blop_*.rb $HAND/tcp_connect_many_threads_*.rb 2>/dev/null)
[ -n "$TESTS" ] || { echo "test-blop: no tests"; exit 1; }
W=$(mktemp -d) || exit 1
trap 'rm -rf -- "$W"' EXIT
n=0; bad=0
for f in $TESTS; do
  b=$(basename $f .rb)
  timeout 120 "$RUBY" $f > $W/$b.exp 2> /dev/null || { echo "test-blop: the reference ruby failed on $b"; exit 1; }
  for bin in ./koruby_precise ./koruby_precise_epoll ./koruby_precise_uring; do
    [ -x $bin ] || { echo "test-blop: no $bin"; exit 1; }
    for mode in plain stress; do
      if [ $mode = stress ]; then env="BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1"; else env=; fi
      n=$((n + 1))
      if ! env $env timeout 300 $bin $f 2> $W/err < /dev/null | cmp -s - $W/$b.exp; then
        bad=$((bad + 1))
        echo "DIFF $b $bin $mode"; env $env timeout 300 $bin $f 2>&1 < /dev/null | diff $W/$b.exp - | head -6
      fi
    done
  done
done
echo "test-blop: $n runs ($(echo $TESTS | wc -w) tests x 3 engines x plain/stress), $bad differ"
[ $bad = 0 ]
