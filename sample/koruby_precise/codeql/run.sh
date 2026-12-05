#!/bin/sh
# CodeQL GC-borrow / encapsulation gate for koruby_precise.
# Run after changes:  make codeql-check
#
# Each rule is self-tested on a fixture (so the query can't silently regress to
# "always 0") and then required to be clean on the real koruby build trace.
# See codeql/README.md for what each rule enforces.  DBs live under codeql/.db
# (gitignored).  Needs the CodeQL CLI: gh extension install github/gh-codeql.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)

CQ=$(command -v codeql 2>/dev/null || true)
[ -z "$CQ" ] && CQ=$(ls -d "$HOME"/.local/share/gh/extensions/gh-codeql/dist/release/*/codeql 2>/dev/null | tail -1 || true)
[ -z "$CQ" ] && { echo "codeql CLI not found — install: gh extension install github/gh-codeql"; exit 2; }

DBDIR=${CODEQL_DBDIR:-$HERE/.db}
mkdir -p "$DBDIR"
( cd "$HERE" && "$CQ" pack install >/dev/null 2>&1 || true )

n_hits()   { grep -c "stale under moving GC" 2>/dev/null || true; }
n_viol()   { grep -c "outside an ARO_BORROW" 2>/dev/null || true; }
n_escape() { grep -c "escapes non-accessor" 2>/dev/null || true; }
n_unused() { grep -c "marked ARO_BORROW but" 2>/dev/null || true; }
n_unseq()  { grep -c "unsequenced: this argument list" 2>/dev/null || true; }
n_parked() { grep -c "parked in a slot, a may-GC call ran" 2>/dev/null || true; }
n_larr()   { grep -c "not scanned by the GC" 2>/dev/null || true; }
n_param()  { grep -c "used after a may-GC call without being re-read" 2>/dev/null || true; }
n_bigc()   { grep -c "which reads them after a may-GC call" 2>/dev/null || true; }
n_wbh()    { grep -c "payload buffer that the GC scans only through its owner" 2>/dev/null || true; }
n_side()   { grep -c "with no class write barrier around it" 2>/dev/null || true; }
n_case()   { grep -c "reaches a view of the object as" 2>/dev/null || true; }
n_intr()   { grep -c "after visiting it" 2>/dev/null || true; }
n_weak()   { grep -c "off an address not from aro_gc_finalize_contents" 2>/dev/null || true; }
n_result() { grep -c "read after a may-GC call (.value)" 2>/dev/null || true; }
n_edge()   { grep -c "stored without a write barrier" 2>/dev/null || true; }
n_strcr()  { grep -c "coderange kept across" 2>/dev/null || true; }
n_nogcbad() { grep -c "BAD" 2>/dev/null || true; }
n_unchk()  { grep -c "UNCHECKED" 2>/dev/null || true; }
runq()     { "$CQ" query run --database="$1" "$HERE/$2" 2>/dev/null; }
# CODEQL_REUSE_DB=1: keep a DB that exists (iterating on the queries; the source must not have changed)
cqcreate() { if [ "${CODEQL_REUSE_DB:-}" = 1 ] && [ -d "$1" ]; then return 0; fi; "$CQ" database create "$@"; }

# interior-encapsulation ratchet: fail if direct interior accesses EXCEED this.
# 0 now that every payload access goes through an ARO_BORROW accessor.
ENCAP_BASELINE=0

# value-read-after-gc ratchet.  The query cannot tell an immediate (which never
# moves) from a heap object, so re-derive even Fixnums after a may-GC call.
# 0 on 2026-10-19 (92 before the cleanup that day), 40 on 2026-10-15 (43 on 2026-09-29, 71 on 2026-09-07; 189 before korb_send_impl re-read
# `self` after the refined dispatch); the number may only go down.
# 2026-10-21: the query now also sees `const korb_value` locals and uses through an
# if-merge (phi): 868 rows before that day's fixes, 301 after.  Every row left was
# read and judged not a bug (README "value-read-after-gc 2"); the number may only go down.
# 2026-10-23: 290 (File#open re-reads the path from its slot after the option checks).
# 2026-10-24: 268 (node.def: the plus/minus/mul and lt/le/gt/ge generic bodies are one template each).
# 2026-10-27: 259 (node_def parks `definee` before the FrozenError check).
# 2026-10-27: 242 (korb_class_enclosing parks `enclosing` across the private-path checks).
# 2026-11-18: 244. Read the rows added since 10/27 (245): korb_refno_call's saved set was a bug (fixed); not bugs:
# ss_scan's cpos (a Fixnum or nil), ary_aset's iv (only FIXNUM_P after GC), aref_str's key (other branch), call_cached_in (pinned class).
# 2026-11-27: 256. make codeql-check is not in the gate, so 244 had grown to 263 unnoticed. Rows added since 11/18 were found by
# diffing against a DB of 1323d4ad8 (trials/2026-11-21-koruby-todo-small/cq_rows.sh, cq_diff.rb). Bugs (fixed, d6fc84835): a
# type name read off an object after #to_int ran (korb_ary_offset_kw, initgroups, korb_spawn_num2uint, Struct's unknown String key)
# and korb_m_mod_chain_dbg's class after a push. Not bugs: after korb_md_big_err / korb_hash_dp_arity_check (allocate only when
# they raise), Symbols / serials (round_kw_unknown hk, chain_propagate want), a tag test (send_impl_vis name), values taken again
# from the call's result (path_coerce v, make_binding bp).
# 2026-11-27 (night): 257. korb_m_time_at's in_sym is a Symbol (ID2SYM), compared after the inspect of an unknown keyword: not a bug.
# 2026-12-02: 262. The may-GC closure now also follows indirect calls (nogc.qll): with the old one this source
# gives 254; +8 are korb_invoke_method's kwhash, which every path re-reads from its slot / the park or reaches
# without running a default (not a bug; the query does not follow the conditions).  trials/2026-12-02-koruby-gc-lean-model.
# 2026-12-04: 253.  The tree had grown to 268 (Time.at's v was one); the addr_value_after_gc triage fixed or rewrote
# 25 sites, which also took 15 off this one.  trials/2026-12-04-codeql-widen.
# 2026-12-04 (evening): 40.  The checks now see a collection that happens only on a raise path the caller returns from,
# immediates / constants / classes proven by a test, a GC-off region, a callee handed NULL scratch, `if (f()) return` with f
# collecting only on its way to true (gc_outcome.qll, gc_reach.qll), and korb_flink.  Every row left was read: the 12 of
# korb_invoke_method's kwhash (above), a typed receiver's frozen check (Array / Hash / Enumerator: the chilled branch is
# never a warning there), Symbols, conditions the query does not relate.  trials/2026-12-04-codeql-triage.
VRAG_BASELINE=40
# objptr-after-gc / parked-param-after-gc ratchets (2026-10-21), same triage (value 296 → 291, parked 20 → 8 with §10).
# 2026-10-27: objptr 190 (super into a define_method'd method takes the Proc after korb_dm_call_check).
# 2026-11-18: objptr 196. korb_proc_call_inl's Proc after korb_interrupts and after the body were bugs (fixed); korb_ary_unshare's
# 6 rows are not (the GC is disabled around its one allocation). parked: korb_shl_generic_rest's rhs after the
# chilled warning was a bug (fixed), back to 8.
# 2026-11-27: objptr 203. +10 are MatchData#[] / #values_at's Range after korb_md_big_err (allocates only when it raises), -3 fixed since.
# 2026-11-28: objptr 204. +1 is MatchData#inspect's md at the point where it takes korb_md_bytes (moved there to clear the borrow-after-gc row):
# the calls in between are korb_re_load (dlopen / dlsym only) and the regex library's names lookup through a function pointer; neither allocates.
# 2026-12-02: objptr 171 with the closure of nogc.qll (201 with the old one on this source): the regex library's
# calls, counted as may-GC at their own site before, are now known not to (koruby_regex.so cannot reach the heap).
# 2026-12-04: the query also seeds a SELF_* macro (it wraps VAL2*; the outer macro was the only one looked at).
# Its new rows were Range#min / #max's and String#[]'s object after the #to_int on an argument, and the case
# transform's after korb_str_case_wide: all fixed, so the count is back to 171.  trials/2026-12-04-codeql-widen.
# 2026-12-04 (evening): 0 (the 96 of Array#pack were its error exits after #to_str: they return at once now; the rest
# went with gc_outcome.qll).  trials/2026-12-04-codeql-triage.
OBJPTR_BASELINE=0
PARKED_BASELINE=1
# local-value-array ratchet (2026-10-21): 37 rows before that day's fixes (the yaml_bridge.c one was a SEGV);
# what is left is immediates-only arrays (Symbols / Fixnums) and the korb_fprint_* family (README).
# 2026-11-28: 7 (measured on sp3 after the day's fixes; the number may only go down).
LARR_BASELINE=7
# param-after-gc ratchet (2026-10-21): every korb_value parameter, parked or not (the korb_open_args_hash SEGV
# was a parameter never parked); 309 rows on the day it was added, 219 after fixing 18 functions; the rest read (README §10).
# 2026-10-29: 216 after the GC-backend audit fixes (which three rows went was not checked).
# 2026-11-28: 195 (measured on sp3; which rows went since 10/29 was not checked).
# 2026-12-02: 189 with the closure of nogc.qll (195 with the old one on this source; the 6 gone are regex calls).
# 2026-12-04 (evening): 37 (176 on this source before gc_outcome.qll and korb_flink).  trials/2026-12-04-codeql-triage.
PARAM_BASELINE=37
# result-value-after-gc ratchet (2026-12-05): 17 rows when added; korb_dispatch_cfunc_traced's 4 were a bug (TracePoint
# :return hook, then the exception's backtrace written at its old address: fixed).  The 13 left were read: a typed
# receiver's frozen check, File.read's `ok` (false only where nothing allocates), String#replace (the entry already
# unchilled self), a pinned singleton class.  trials/2026-12-04-codeql-rules-review.
RESULT_BASELINE=13

# ---- fixture DBs (borrow_cases.c for temporal; annotation_cases.c for escape/unused) ----
FDB=$DBDIR/fixture
( cd "$HERE/test" && cqcreate "$FDB" --language=cpp --overwrite \
    --command="gcc -c borrow_cases.c -o borrow_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/borrow_cases.o"
ADB=$DBDIR/annot
( cd "$HERE/test" && cqcreate "$ADB" --language=cpp --overwrite \
    --command="gcc -c annotation_cases.c -o annotation_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/annotation_cases.o"
GDB=$DBDIR/gfix
( cd "$HERE/test" && cqcreate "$GDB" --language=cpp --overwrite \
    --command="gcc -c gap_cases.c -o gap_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/gap_cases.o"
UDB=$DBDIR/ufix
( cd "$HERE/test" && cqcreate "$UDB" --language=cpp --overwrite \
    --command="gcc -c unseq_cases.c -o unseq_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/unseq_cases.o"
SDB=$DBDIR/sfix
( cd "$HERE/test" && cqcreate "$SDB" --language=cpp --overwrite \
    --command="gcc -c stale2_cases.c -o stale2_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/stale2_cases.o"
VDB=$DBDIR/vfix
( cd "$HERE/test" && cqcreate "$VDB" --language=cpp --overwrite \
    --command="gcc -c value_cases.c -o value_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/value_cases.o"
ODB=$DBDIR/ofix
( cd "$HERE/test" && cqcreate "$ODB" --language=cpp --overwrite \
    --command="gcc -c -w outcome_cases.c -o outcome_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/outcome_cases.o"
XDB=$DBDIR/xfix
( cd "$HERE/test" && cqcreate "$XDB" --language=cpp --overwrite \
    --command="gcc -c addr_cases.c -o addr_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/addr_cases.o"

PDB=$DBDIR/pfix
( cd "$HERE/test" && cqcreate "$PDB" --language=cpp --overwrite \
    --command="gcc -c param_cases.c -o param_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/param_cases.o"

BADB=$DBDIR/bafix
( cd "$HERE/test" && cqcreate "$BADB" --language=cpp --overwrite \
    --command="gcc -c borrow_arg_cases.c -o borrow_arg_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/borrow_arg_cases.o"

LDB=$DBDIR/lfix
( cd "$HERE/test" && cqcreate "$LDB" --language=cpp --overwrite \
    --command="gcc -c localarr_cases.c -o localarr_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/localarr_cases.o"

WDB=$DBDIR/wfix
( cd "$HERE/test" && cqcreate "$WDB" --language=cpp --overwrite \
    --command="gcc -c wb_cases.c -o wb_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/wb_cases.o"

SCDB=$DBDIR/scfix
( cd "$HERE/test" && cqcreate "$SCDB" --language=cpp --overwrite \
    --command="gcc -c scan_cases.c -o scan_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/scan_cases.o"

CRDB=$DBDIR/crfix
( cd "$HERE/test" && cqcreate "$CRDB" --language=cpp --overwrite \
    --command="gcc -c strcr_cases.c -o strcr_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/strcr_cases.o"

NGDB=$DBDIR/ngfix
( cd "$HERE/test" && cqcreate "$NGDB" --language=cpp --overwrite \
    --command="gcc -c -w nogc_cases.c -o nogc_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/nogc_cases.o"
NKDB=$DBDIR/nkfix
( cd "$HERE/test" && cqcreate "$NKDB" --language=cpp --overwrite \
    --command="gcc -c -w nogc_kind_cases.c -o nogc_kind_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/nogc_kind_cases.o"

RDB=$DBDIR/rfix
( cd "$HERE/test" && cqcreate "$RDB" --language=cpp --overwrite \
    --command="gcc -c -w result_cases.c -o result_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/result_cases.o"
EDB=$DBDIR/efix
( cd "$HERE/test" && cqcreate "$EDB" --language=cpp --overwrite \
    --command="gcc -c -w edge_cases.c -o edge_cases.o" ) >/dev/null 2>&1
rm -f "$HERE/test/edge_cases.o"

# ---- real koruby DB (build trace) ----
KDB=$DBDIR/koruby
# prism is built outside the trace, so it is a library without bodies here (like libc).  When the traced build
# happened to rebuild libprism.a (its .koruby_rev rewritten), prism's never-set callbacks (encoding / lex / shebang /
# stream) and pm_visit_node's visitor counted as may-GC calls and borrow-into-gc-call saw 3 eval sites: 0 or 3
# by chance (todo, 2026-12-04; RULES.md).  The visitors koruby passes are kp_*_visit (AST walks, no allocation).
[ "${CODEQL_REUSE_DB:-}" = 1 ] && [ -d "$KDB" ] || ( cd "$HERE/.." && make ./prism/build/libprism.a ) >/dev/null 2>&1 || { echo "FAIL: prism build"; exit 1; }
cqcreate "$KDB" --language=cpp --overwrite \
  --command="sh $HERE/cqbuild.sh" >/dev/null 2>&1 || { echo "FAIL: koruby DB build failed (cqbuild.sh: astrogen needs a ruby with \`it\`)"; exit 1; }
# an unfinished DB (a killed or failed build kept by CODEQL_REUSE_DB) gives 0 rows everywhere: refuse it
[ -d "$KDB/db-cpp" ] || { echo "FAIL: $KDB is not a finished database"; exit 1; }

fail() { echo "FAIL: $1"; exit 1; }

# A ratchet compares the count AND the sites: (file, function, variable) of every row must be in baseline/<query>.txt.
# The count alone let a new site pass when an old one went (2026-12-04, RULES.md).  Lines are left out: they shift.
keys() { sed -nE "s/^\|[^|]*\| ([^: ]+):[0-9]+ (def@[0-9]+ )?in ([^ ]+) .*'([^']+)'.*/\1 \3 \4/p" | LC_ALL=C sort -u; }
# sites_check QUERY LABEL: reads the query's koruby output from $KOUT
sites_check() {
  NEWK=$(printf '%s\n' "$KOUT" | keys | LC_ALL=C comm -23 - "$HERE/baseline/$1.txt")
  [ -z "$NEWK" ] || { printf '  %s\n' "$NEWK"; fail "$2: site(s) not in baseline/$1.txt (file function variable) — read them; add only what is not a bug"; }
  GONE=$(printf '%s\n' "$KOUT" | keys | LC_ALL=C comm -13 - "$HERE/baseline/$1.txt")
  [ -z "$GONE" ] || { echo "$2: gone (take them out of baseline/$1.txt):"; printf '  %s\n' "$GONE"; }
}

# 1. borrow-after-gc  (temporal: a raw borrow held across a may-GC call)
[ "$(runq "$FDB" borrow_after_gc.ql | n_hits)" -eq 5 ] || fail "borrow_after_gc self-test != 5"
N=$(runq "$KDB" borrow_after_gc.ql | n_hits)
[ "$N" -eq 0 ] || { runq "$KDB" borrow_after_gc.ql; fail "$N borrow-after-gc hazard(s)"; }
echo "borrow-after-gc:        self-test 5 TP / 3 TN,  koruby 0 hazards        ok"

# 1b. borrow-into-gc-call  (a borrow handed to a call that allocates before it reads the argument; 2026-10-22)
[ "$(runq "$BADB" borrow_into_gc_call.ql | n_bigc)" -eq 4 ] || fail "borrow_into_gc_call self-test != 4"
NB=$(runq "$KDB" borrow_into_gc_call.ql | n_bigc)
[ "$NB" -eq 0 ] || { runq "$KDB" borrow_into_gc_call.ql | grep "which reads them"; fail "$NB borrow-into-gc-call hazard(s)"; }
echo "borrow-into-gc-call:    self-test 4 TP / 5 TN,  koruby 0 hazards        ok"

# 2. interior-encapsulation  (spatial: touching data_priv outside an accessor)
NV=$(runq "$KDB" interior_encapsulation.ql | n_viol)
[ "$NV" -le "$ENCAP_BASELINE" ] || fail "interior-encapsulation $NV > baseline $ENCAP_BASELINE (route via ARO_BORROW accessor)"
echo "interior-encapsulation: koruby $NV direct accesses (<= $ENCAP_BASELINE)     ok"

# 3. borrow-escape  (a raw borrow returned/stored by a non-ARO_BORROW function)
[ "$(runq "$ADB" borrow_escape.ql | n_escape)" -eq 1 ] || fail "borrow_escape self-test != 1"
NE=$(runq "$KDB" borrow_escape.ql | n_escape)
[ "$NE" -eq 0 ] || { runq "$KDB" borrow_escape.ql; fail "$NE borrow escape(s)"; }
echo "borrow-escape:          self-test 1,  koruby 0 escapes                  ok"

# 4. aro-borrow-unused  (ARO_BORROW function that touches no interior)
[ "$(runq "$ADB" aro_borrow_unused.ql | n_unused)" -eq 1 ] || fail "aro_borrow_unused self-test != 1"
NU=$(runq "$KDB" aro_borrow_unused.ql | n_unused)
[ "$NU" -eq 0 ] || { runq "$KDB" aro_borrow_unused.ql; fail "$NU unused ARO_BORROW annotation(s)"; }
echo "aro-borrow-unused:      self-test 1,  koruby 0 stale annotations        ok"

# 5. value-after-gc  (temporal: a heap korb_value held in a local across a may-GC call)
[ "$(runq "$VDB" value_after_gc.ql | n_hits)" -eq 3 ] || fail "value_after_gc self-test != 3"
NVG=$(runq "$KDB" value_after_gc.ql | n_hits)
[ "$NVG" -eq 0 ] || { runq "$KDB" value_after_gc.ql; fail "$NVG value-after-gc hazard(s)"; }
echo "value-after-gc:         self-test 3 TP / 4 TN,  koruby 0 hazards        ok"

# 6. unsequenced-gc-arg  (one argument list holding a may-GC call AND a movable korb_value)
[ "$(runq "$UDB" unsequenced_gc_arg.ql | n_unseq)" -eq 4 ] || fail "unsequenced_gc_arg self-test != 4"
NUQ=$(runq "$KDB" unsequenced_gc_arg.ql | n_unseq)
[ "$NUQ" -eq 0 ] || { runq "$KDB" unsequenced_gc_arg.ql; fail "$NUQ unsequenced may-GC argument list(s)"; }
echo "unsequenced-gc-arg:     self-test 4 TP / 4 TN,  koruby 0 hazards        ok"

# 7. value-read-after-gc  (ratchet: a korb_value merely READ OUT and used after a GC)
[ "$(runq "$GDB" value_after_gc.ql | n_hits)" -eq 0 ] || fail "gap fixture should be invisible to value_after_gc.ql"
[ "$(runq "$GDB" value_read_after_gc.ql | n_hits)" -eq 2 ] || fail "value_read_after_gc self-test != 2"
[ "$(runq "$SDB" value_read_after_gc.ql | n_hits)" -eq 2 ] || fail "value_read_after_gc const/phi self-test != 2"
# gc_outcome.qll / the immediate and NULL-scratch rules: 6 BAD functions (7 rows) must stay, 10 GOOD must not appear
[ "$(runq "$ODB" value_read_after_gc.ql | n_hits)" -eq 7 ] || fail "value_read_after_gc outcome self-test != 7"
KOUT=$(runq "$KDB" value_read_after_gc.ql); NVR=$(printf '%s\n' "$KOUT" | n_hits)
[ "$NVR" -le "$VRAG_BASELINE" ] || { printf '%s\n' "$KOUT" | grep "stale under"; fail "value-read-after-gc $NVR > baseline $VRAG_BASELINE"; }
sites_check value_read_after_gc value-read-after-gc
echo "value-read-after-gc:    self-test 10 TP / 13 TN,  koruby $NVR (<= $VRAG_BASELINE)   ok"

# 7b. addr-value-after-gc  (a korb_value written back through &v, then held across a may-GC call; 2026-12-04)
[ "$(runq "$XDB" addr_value_after_gc.ql | n_hits)" -eq 2 ] || fail "addr_value_after_gc self-test != 2"
NXA=$(runq "$KDB" addr_value_after_gc.ql | n_hits)
[ "$NXA" -eq 0 ] || { runq "$KDB" addr_value_after_gc.ql | grep "stale under"; fail "$NXA addr-value-after-gc hazard(s)"; }
echo "addr-value-after-gc:    self-test 2 TP / 7 TN,  koruby 0 hazards        ok"

# 8. objptr-after-gc  (ratchet: a VAL2* object pointer held across a may-GC call)
[ "$(runq "$SDB" objptr_after_gc.ql | n_hits)" -eq 2 ] || fail "objptr_after_gc self-test != 2"
NOP=$(runq "$KDB" objptr_after_gc.ql | n_hits)
[ "$NOP" -le "$OBJPTR_BASELINE" ] || { runq "$KDB" objptr_after_gc.ql | grep "stale under"; fail "objptr-after-gc $NOP > baseline $OBJPTR_BASELINE"; }
echo "objptr-after-gc:        self-test 2 TP / 1 TN,  koruby $NOP (<= $OBJPTR_BASELINE)   ok"

# 9. parked-param-after-gc  (ratchet: a parameter parked in a slot, then used bare after a may-GC call)
[ "$(runq "$SDB" parked_param_after_gc.ql | n_parked)" -eq 1 ] || fail "parked_param_after_gc self-test != 1"
KOUT=$(runq "$KDB" parked_param_after_gc.ql); NPP=$(printf '%s\n' "$KOUT" | n_parked)
[ "$NPP" -le "$PARKED_BASELINE" ] || { printf '%s\n' "$KOUT" | grep "parked in"; fail "parked-param-after-gc $NPP > baseline $PARKED_BASELINE"; }
sites_check parked_param_after_gc parked-param-after-gc
echo "parked-param-after-gc:  self-test 1 TP / 1 TN,  koruby $NPP (<= $PARKED_BASELINE)   ok"

# 10. local-value-array  (ratchet: a C-local korb_value array handed to a may-GC callee)
[ "$(runq "$LDB" local_value_array.ql | n_larr)" -eq 1 ] || fail "local_value_array self-test != 1"
KOUT=$(runq "$KDB" local_value_array.ql); NLA=$(printf '%s\n' "$KOUT" | n_larr)
[ "$NLA" -le "$LARR_BASELINE" ] || { printf '%s\n' "$KOUT" | grep "not scanned"; fail "local-value-array $NLA > baseline $LARR_BASELINE"; }
sites_check local_value_array local-value-array
echo "local-value-array:      self-test 1 TP / 2 TN,  koruby $NLA (<= $LARR_BASELINE)   ok"

# 11. param-after-gc  (ratchet: a korb_value parameter used after a may-GC call, parked or not)
[ "$(runq "$PDB" param_after_gc.ql | n_param)" -eq 1 ] || fail "param_after_gc self-test != 1"
KOUT=$(runq "$KDB" param_after_gc.ql); NPA=$(printf '%s\n' "$KOUT" | n_param)
[ "$NPA" -le "$PARAM_BASELINE" ] || { printf '%s\n' "$KOUT" | grep "without being re-read"; fail "param-after-gc $NPA > baseline $PARAM_BASELINE"; }
sites_check param_after_gc param-after-gc
echo "param-after-gc:         self-test 1 TP / 3 TN,  koruby $NPA (<= $PARAM_BASELINE)   ok"

# 11b. result-value-after-gc  (ratchet: a RESULT local's .value read after a may-GC call; 2026-12-05, RULES.md)
[ "$(runq "$RDB" result_value_after_gc.ql | n_result)" -eq 2 ] || fail "result_value_after_gc self-test != 2"
KOUT=$(runq "$KDB" result_value_after_gc.ql); NRV=$(printf '%s\n' "$KOUT" | n_result)
[ "$NRV" -le "$RESULT_BASELINE" ] || { printf '%s\n' "$KOUT" | grep "(.value)"; fail "result-value-after-gc $NRV > baseline $RESULT_BASELINE"; }
sites_check result_value_after_gc result-value-after-gc
echo "result-value-after-gc:  self-test 2 TP / 3 TN,  koruby $NRV (<= $RESULT_BASELINE)   ok"

# 11c. edge-store-nowb  (a plain store into a GC object's ARO_GC_EDGE field; 2026-12-05, RULES.md)
[ "$(runq "$EDB" edge_store_nowb.ql | n_edge)" -eq 1 ] || fail "edge_store_nowb self-test != 1"
NES=$(runq "$KDB" edge_store_nowb.ql | n_edge)
[ "$NES" -eq 0 ] || { runq "$KDB" edge_store_nowb.ql | grep "without a write barrier"; fail "$NES store(s) into an ARO_GC_EDGE field without ARO_STORE"; }
echo "edge-store-nowb:        self-test 1 TP / 4 TN,  koruby 0                 ok"

# 12. wb-holder-buffer  (a barrier against a VALUE_ARRAY / STR_BUF, which the GC scans only through its owner; 2026-10-29)
[ "$(runq "$WDB" wb_holder_buffer.ql | n_wbh)" -eq 3 ] || fail "wb_holder_buffer self-test != 3"
NWB=$(runq "$KDB" wb_holder_buffer.ql | n_wbh)
[ "$NWB" -eq 0 ] || { runq "$KDB" wb_holder_buffer.ql | grep "payload buffer"; fail "$NWB write barrier(s) against a payload buffer"; }
echo "wb-holder-buffer:       self-test 3 TP / 3 TN,  koruby 0                 ok"

# 13. side-table-wb  (a method entry / cmc / mro_c edge written with no class barrier around it; 2026-10-29)
[ "$(runq "$WDB" side_table_wb.ql | n_side)" -eq 5 ] || fail "side_table_wb self-test != 5"
NST=$(runq "$KDB" side_table_wb.ql | n_side)
[ "$NST" -eq 0 ] || { runq "$KDB" side_table_wb.ql | grep "no class write barrier"; fail "$NST side-table write(s) without a barrier"; }
echo "side-table-wb:          self-test 5 TP / 5 TN,  koruby 0                 ok"

# 14. scan-case-type  (a SCAN_EDGES case viewing the object as another tag's struct; 2026-10-29)
[ "$(runq "$SCDB" scan_case_type.ql | n_case)" -eq 1 ] || fail "scan_case_type self-test != 1"
NSC=$(runq "$KDB" scan_case_type.ql | n_case)
[ "$NSC" -eq 0 ] || { runq "$KDB" scan_case_type.ql | grep "reaches a view"; fail "$NSC SCAN_EDGES case(s) with another type's view"; }
echo "scan-case-type:         self-test 1 TP / 1 TN,  koruby 0                 ok"

# 15. scan-interior-after-visit  (a scan reading through an edge it has just visited; 2026-10-29)
[ "$(runq "$SCDB" scan_interior_after_visit.ql | n_intr)" -eq 2 ] || fail "scan_interior_after_visit self-test != 2"
NSI=$(runq "$KDB" scan_interior_after_visit.ql | n_intr)
[ "$NSI" -eq 0 ] || { runq "$KDB" scan_interior_after_visit.ql | grep "after visiting"; fail "$NSI read(s) through a just-visited edge"; }
echo "scan-interior-after-visit: self-test 2 TP / 1 TN, koruby 0              ok"

# 16. weak-walk-contents  (the weak walk reading contents at an address the GC may not have filled; 2026-10-29)
[ "$(runq "$SCDB" weak_walk_contents.ql | n_weak)" -eq 1 ] || fail "weak_walk_contents self-test != 1"
NWW=$(runq "$KDB" weak_walk_contents.ql | n_weak)
[ "$NWW" -eq 0 ] || { runq "$KDB" weak_walk_contents.ql | grep "aro_gc_finalize_contents"; fail "$NWW weak-walk read(s) off a renamed address"; }
echo "weak-walk-contents:     self-test 1 TP / 1 TN,  koruby 0                 ok"

# 17. str-write-cr  (a String's bytes / length written with its coderange kept; 2026-11-17)
[ "$(runq "$CRDB" str_write_cr.ql | n_strcr)" -eq 7 ] || fail "str_write_cr self-test != 7"
NCR=$(runq "$KDB" str_write_cr.ql | n_strcr)
[ "$NCR" -eq 0 ] || { runq "$KDB" str_write_cr.ql | grep "coderange kept"; fail "$NCR coderange-stale write(s)"; }
echo "str-write-cr:           self-test 7 TP / 7 TN,  koruby 0 writes         ok"

# 18. nogc-fn  (ARO_NOGC_FN(T, f) given a function that may GC, or a store into a no-GC `fn` outside it; 2026-12-02)
[ "$(runq "$NGDB" nogc_fn.ql | n_nogcbad)" -eq 4 ] || fail "nogc_fn self-test != 4"
NNF=$(runq "$KDB" nogc_fn.ql | n_nogcbad)
[ "$NNF" -eq 0 ] || { runq "$KDB" nogc_fn.ql | grep "BAD"; fail "$NNF no-GC callback(s) that may GC"; }
echo "nogc-fn:                self-test 4 TP / 3 TN,  koruby 0                 ok"

# 19. nogc-kind  (a NodeKind hash / walk / specializer / dumper member or a node_walk_fn_t that may GC; 2026-12-02)
[ "$(runq "$NKDB" nogc_kind.ql | n_nogcbad)" -eq 4 ] || fail "nogc_kind self-test BAD != 4"
[ "$(runq "$NKDB" nogc_kind.ql | n_unchk)" -eq 2 ] || fail "nogc_kind self-test UNCHECKED != 2"
NNK=$(runq "$KDB" nogc_kind.ql | grep -c "BAD\|UNCHECKED" || true)
[ "$NNK" -eq 0 ] || { runq "$KDB" nogc_kind.ql | grep "BAD\|UNCHECKED"; fail "$NNK NodeKind member(s) / walk callback(s) that may GC"; }
echo "nogc-kind:              self-test 6 TP / 4 TN,  koruby 0                 ok"
