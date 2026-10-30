
SHELL := /bin/bash

NODE_GENFILES=node_eval.c \
              node_dispatch.c \
              node_dump.c \
              node_specialize.c \
              node_replace.c \
              node_alloc.c \
              node_hash.c \
              node_head.h

RUNTIME=../../runtime
PRECISE_GC_DIR := $(RUNTIME)/precise_gc

# Absolute paths baked into ascheme_precise binary so that the AOT
# build (= astro_cs_build → cc on generated SD_*.c) can find node.h /
# precise_gc/gc_types.h regardless of where the binary is invoked from.
ASCHEME_PRECISE_DIR := $(abspath .)
RUNTIME_ABSPATH     := $(abspath $(RUNTIME))

# GC backend selector — identical to baruby_precise.  Default is `copy`
# (Cheney semi-space) to match baruby_precise; switch with `make GC=<name>`.
GC ?= copy
GC_NUM_none             := 1
GC_NUM_mark             := 2
GC_NUM_mark_gen         := 3
GC_NUM_mark_gen_inc     := 4
GC_NUM_copy             := 5
GC_NUM_copy_gen         := 6
GC_NUM_mark_compact     := 8
GC_NUM_mark_compact_gen := 9
GC_NUM_bump             := 10
GC_NUM_mark_bump_gen    := 11
GC_NUM_immix            := 12
GC_NUM_immix_gen        := 13
GC_NUM_mark_bitmap_gen  := 14
GC_NUM_mark_card_gen    := 15
GC_NUM_mark_freelist    := 16

GC_NUM := $(GC_NUM_$(GC))
ifeq ($(GC_NUM),)
$(error Unknown GC backend "$(GC)")
endif

GC_SRC := $(PRECISE_GC_DIR)/gc_$(GC).c
# iter 76: gc_common.c は全 backend で必要 (aro_gc_reset_payload_header 等)。
GC_COMMON_SRC := $(PRECISE_GC_DIR)/gc_common.c

# Track current GC selection so a `make GC=foo` after `make GC=bar`
# actually rebuilds.  Marker includes "-audit" suffix when ARO_GC_WB_AUDIT=1
# so toggling the audit flag forces a rebuild.
GC_VARIANT := $(GC)$(if $(ARO_GC_WB_AUDIT),-audit)
GC_MARKER := $(shell test -f .built_gc && cat .built_gc 2>/dev/null)
ifneq ($(GC_MARKER),$(GC_VARIANT))
$(shell echo "$(GC_VARIANT)" > .built_gc)
endif

optflags=-O3

# Coverage flag.  Set COV=1 to build with gcov instrumentation; that
# generates .gcno (compile-time) + .gcda (runtime) data files that
# `gcov main.c` can consume to compute line-by-line coverage.  Useful
# in conjunction with `make fuzz` to find untested NODE_DEF paths.
ifeq ($(COV),1)
optflags := -O0 -fprofile-arcs -ftest-coverage
COV_LDFLAGS := -lgcov
endif

READLINE_CFLAGS := $(shell echo 'int main(){return 0;}' | gcc -x c -lreadline - -o /dev/null 2>/dev/null && echo "-DUSE_READLINE")
READLINE_LDFLAGS := $(if $(READLINE_CFLAGS),-lreadline)

ascheme_precise: main.c builtin.c parse.c node.c Makefile $(NODE_GENFILES) context.h node.h parse.h .built_gc
	gcc -I. -I$(RUNTIME) $(optflags) -ggdb3 -Wall -Wno-unused-function $(READLINE_CFLAGS) \
	    -rdynamic \
	    -DBARUBY_GC=$(GC_NUM) \
	    $(if $(ARO_GC_WB_AUDIT),-DARO_GC_WB_AUDIT -Werror=discarded-qualifiers -Werror=cast-qual) \
	    -DASCHEME_PRECISE_DIR='"$(ASCHEME_PRECISE_DIR)"' \
	    -DASTRO_RUNTIME_DIR='"$(RUNTIME_ABSPATH)"' \
	    -o ascheme_precise main.c builtin.c parse.c node.c $(GC_COMMON_SRC) $(GC_SRC) \
	    -ldl -lm -lgmp $(COV_LDFLAGS) \
	    $(READLINE_LDFLAGS)

# `make coverage` — build with gcov instrumentation, run the test suite +
# fuzz, then summarize coverage.  Reports per-source line % and lists
# functions with 0 line hits as candidates for new fuzz generators.
#
# Usage:
#   make coverage           — run test + fuzz N=200, then summarize
#   COV_FUZZ_N=1000 make coverage
#                           — bigger fuzz run for tighter coverage
coverage:
	@$(MAKE) -B GC=copy COV=1 ascheme_precise >/dev/null
	@$(MAKE) GC=copy test >/dev/null 2>&1 || true
	@$(MAKE) GC=copy test_stress >/dev/null 2>&1 || true
	@N=$${COV_FUZZ_N:-200}; \
	  ASCHEME_AOT_TRACE= ruby test/fuzz/fuzz.rb $$N >/dev/null 2>&1 || true
	@echo "=== coverage summary ==="
	@for src in main builtin node gc_copy; do \
	  if [ -f ascheme_precise-$$src.gcno ]; then \
	    gcov -n ascheme_precise-$$src.gcno 2>/dev/null | \
	      awk -v src="$$src" '/^File/{f=$$0; getline; gsub(/.*:/, "", $$0); print src ":\t" f " " $$0}' | head -1; \
	  fi; \
	done
	@echo ""
	@echo "=== uncovered functions in main.c (= 0 hits) ==="
	@gcov -f ascheme_precise-main.gcno 2>/dev/null > /tmp/_gcov_main.txt; \
	  awk '/^Function/{name=$$2} /Lines executed:0\.00%/{print "  " name}' /tmp/_gcov_main.txt | head -30
	@echo ""
	@echo "=== uncovered functions in node_eval.c (= unused NODE_DEFs) ==="
	@grep -A 1 "EVAL_node_" /tmp/_gcov_main.txt 2>/dev/null | \
	  awk '/^Function.*EVAL_node_/{name=$$2} /Lines executed:0\.00%/{print "  " name}' | head -20
	@echo "(re-run: make GC=copy clean && make coverage to refresh)"

# Alias so existing test/ targets still work without changes.
ascheme: ascheme_precise
	ln -sf ascheme_precise ascheme

node_eval.c: ../../lib/* node.def ascheme_gen.rb
	ruby -I ../../lib -I . -r astrogen -r ascheme_gen \
	    -e 'ASTroGen.start([], node_def_class: AschemeNodeDef)'
# one generator run writes them all: without this a -j build wants node_dispatch.c before it exists
$(filter-out node_eval.c,$(NODE_GENFILES)): node_eval.c

# --- Tests ---
#
# Each test/*.scm is run; its output is compared to the matching
# test/*.expected file.  `make test` reports per-file pass/fail and a
# final tally.

TESTS = $(filter-out test/r5rs_chibi.scm,$(wildcard test/*.scm))

test: ascheme test/r5rs_chibi.scm
	@p=0; f=0; \
	for t in $(TESTS); do \
	  exp=$${t%.scm}.expected; \
	  if [ ! -f $$exp ]; then \
	    printf "SKIP  %s  (no .expected)\n" "$$t"; continue; \
	  fi; \
	  out=$$(./ascheme -q "$$t" 2>&1); \
	  want=$$(cat "$$exp"); \
	  if [ "$$out" = "$$want" ]; then \
	    p=$$((p+1)); printf "  OK  %s\n" "$$t"; \
	  else \
	    f=$$((f+1)); \
	    printf "FAIL  %s\n" "$$t"; \
	    diff <(printf "%s" "$$want") <(printf "%s" "$$out") | head -20 | sed 's/^/      /'; \
	  fi; \
	done; \
	echo "---"; \
	echo "passed=$$p  failed=$$f  total=$$((p+f))"; \
	echo "---"; \
	echo "chibi-scheme R5RS tests (errors below are expected — they"; \
	echo "exercise features ascheme doesn't implement: delay/force,"; \
	echo "dynamic-wind, user-defined macros)"; \
	./ascheme -q test/r5rs_chibi.scm 2>&1 | tail -1; \
	test $$f -eq 0

# Stress-mode regression: each ascheme test is re-run under
# BARUBY_GC_STRESS=1 (= GC on every alloc) with the currently selected
# backend.  Used to exercise the precise rooting in node.def / main.c
# helpers — bugs that are silent under low GC pressure surface
# immediately when stress kicks GC into every aro_gc_alloc call.
#
# Usage:
#   make test_stress              — default backend (= GC=mark)
#   make GC=copy test_stress      — copy collector + stress
#   make GC=copy_scramble test_stress  — scramble (= audit) backend
test_stress: ascheme
	@p=0; f=0; \
	for t in $(TESTS); do \
	  exp=$${t%.scm}.expected; \
	  if [ ! -f $$exp ]; then \
	    printf "SKIP  %s  (no .expected)\n" "$$t"; continue; \
	  fi; \
	  out=$$(BARUBY_GC_STRESS=1 ./ascheme -q "$$t" 2>&1 | grep -v '^\[\(baruby_gc\|aro_gc=\)'); \
	  want=$$(cat "$$exp"); \
	  if [ "$$out" = "$$want" ]; then \
	    p=$$((p+1)); printf "  OK  %s\n" "$$t"; \
	  else \
	    f=$$((f+1)); \
	    printf "FAIL  %s\n" "$$t"; \
	    diff <(printf "%s" "$$want") <(printf "%s" "$$out") | head -20 | sed 's/^/      /'; \
	  fi; \
	done; \
	echo "---"; \
	echo "passed=$$p  failed=$$f  total=$$((p+f))"; \
	echo "---"; \
	test $$f -eq 0

test/r5rs_chibi.scm: test/r5rs_adapt.rb .chibi/chibi-scheme-0.12/tests/r5rs-tests.scm
	@ruby test/r5rs_adapt.rb < .chibi/chibi-scheme-0.12/tests/r5rs-tests.scm > $@

# `make fuzz` — comprehensive random Scheme fuzzer for precise-rooting +
# semantic bugs.  Generates programs from ~50 templates + a structural AST
# generator, runs each under a configurable matrix of precise modes (plain
# / stress / aot / aot-stress), compares output to chez (oracle), and dumps
# any failures to test/fuzz/fails/.
#
# Env knobs (all optional):
#   GC=<backend>      — pick GC backend (default: whatever's built)
#   N=<int>           — iteration count (default 200)
#   SEED=<int>        — deterministic seed
#   MODES=plain,stress,aot,aot-stress
#                     — which precise modes to compare per program
#   STRUCTURAL_RATIO  — 0..1 fraction of programs from structural generator
#                       (default 0.4)
#   MAX_FAILS=<int>   — stop early after N failures (default 10)
#
# Usage:
#   make fuzz                                         — quick 200-iter run
#   make GC=copy_scramble fuzz N=500                 — heavy stress on
#                                                       scramble backend
#   make fuzz MODES=plain,stress,aot,aot-stress      — all modes
#   make fuzz N=2000 STRUCTURAL_RATIO=0.6 SEED=42    — deep structural run
fuzz: ascheme
	@N=$${N:-200}; \
	  EXTRA=""; \
	  [ -n "$$SEED" ] && EXTRA="$$EXTRA SEED=$$SEED"; \
	  [ -n "$$MODES" ] && EXTRA="$$EXTRA MODES=$$MODES"; \
	  [ -n "$$STRUCTURAL_RATIO" ] && EXTRA="$$EXTRA STRUCTURAL_RATIO=$$STRUCTURAL_RATIO"; \
	  [ -n "$$MAX_FAILS" ] && EXTRA="$$EXTRA MAX_FAILS=$$MAX_FAILS"; \
	  ASCHEME_AOT_TRACE= env $$EXTRA ruby test/fuzz/fuzz.rb $$N

# `make fuzz-quick` — 50 iter smoke test, exits non-zero on any failure.
# Suitable for pre-commit hooks.
fuzz-quick: ascheme
	@ASCHEME_AOT_TRACE= ruby test/fuzz/fuzz.rb 50

# `make fuzz-all` — 1000 iter × 4 modes.  ~10 min on a workstation.  Best
# run before bigger commits.
fuzz-all: ascheme
	@ASCHEME_AOT_TRACE= MODES=plain,stress,aot,aot-stress STRUCTURAL_RATIO=0.5 \
	    ruby test/fuzz/fuzz.rb 1000

.chibi/chibi-scheme-0.12/tests/r5rs-tests.scm:
	@bash bench/compare.sh >/dev/null 2>&1 || true

# --- Benchmarks ---

BENCH_SMALL = $(wildcard bench/small/*.scm)
BENCH_BIG   = $(wildcard bench/big/*.scm)

# `make bench` runs the small benchmark set across every available
# implementation (ascheme interp, AOT-first, AOT-cached, chibi-scheme,
# guile if installed) and prints one table.  First invocation fetches +
# builds chibi-scheme into .chibi/.
bench: ascheme
	@bash bench/compare.sh small

bench-big: ascheme
	@bash bench/compare.sh big

bench-all: ascheme
	@bash bench/compare.sh all

# bench-aot: 17 backend × 9 workload × {plain, aot-cached} の matrix。
# ~100 分 (matmul outlier × gen/freelist が dominant)。 結果は stdout に
# TSV、 perf.md §10 に貼り付ける。
bench-aot:
	@bash bench/aot_matrix.sh

# Aliases — kept for older muscle memory.
compare:     bench
compare-big: bench-big
compare-all: bench-all

clean:
	rm -f ascheme $(NODE_GENFILES) node_specialized.c
	rm -rf code_store
