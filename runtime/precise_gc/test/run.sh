#!/bin/sh
# Framework unit tests against one backend:  sh runtime/precise_gc/test/run.sh [backend]   (default mark)
# Builds into $TMPDIR (nothing is written in the source tree).
set -eu
B=${1:-mark}
D=$(cd "$(dirname "$0")" && pwd)
G=$D/..
O=${TMPDIR:-/tmp}/aro_gc_test_$B
cc -O1 -g -Wall -Wextra -Wno-unused-parameter -I"$D" -I"$G" -I"$G/.." -o "$O" \
   "$D/object_containing.c" "$G/gc_$B.c" "$G/gc_common.c"
"$O"
