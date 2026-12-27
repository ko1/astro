# koruby v2 — build (docs/v2_spec.md §5).
#
# Sources are explicitly listed (no *.c glob) and the GC backend selection
# is tracked through a marker file so `make GC=foo` after `make GC=bar`
# relinks even when no source changed.

all: koruby koruby_regex.so ruby_prism/.done prelude_ast.so $(if $(wildcard root/.complete),req_ast.so)

# root/: CRuby's stdlib + rubygems + the bundled gems, so koruby alone requires what
# CRuby would (tools/make_root.sh; needs a CRuby of the same version, CRUBY=).
CRUBY ?= $(HOME)/ruby/install/master/bin/ruby
root: root/.complete
root/.complete: koruby koruby_regex.so tools/make_root.sh lib/ruby/rubygems/defaults/operating_system.rb $(wildcard cext/include/*.h cext/include/ruby/*.h)
	bash tools/make_root.sh $(CRUBY)
.PHONY: root

.PHONY: all run clean

# Regexp engine — koruby's thin bridge links libastrogre.so (astrogre's generic
# ASTro symbols stay local to that library, so they never clash with koruby's).
# koruby dlopen()s koruby_regex.so RTLD_LOCAL; an absolute rpath lets its loader
# find libastrogre.so at runtime.
ASTROGRE = ../astrogre
ASTROGRE_ABS := $(abspath $(ASTROGRE))
include $(ASTROGRE)/naraku.mk
$(ASTROGRE)/libastrogre.so: $(ASTROGRE)/parse.c $(ASTROGRE)/node.c $(ASTROGRE)/match.c \
                            $(ASTROGRE)/backend_astrogre.c $(ASTROGRE)/aho_corasick.c $(ASTROGRE)/node.def \
                            $(ASTROGRE)/unicode_prop.c $(ASTROGRE)/unicode_tables.c \
                            $(ASTROGRE)/unicode_prop.h $(ASTROGRE)/unicode_gcb.h \
                            $(ASTROGRE)/unicode_grapheme.h $(ASTROGRE)/agre_scheme.h $(ASTROGRE)/agre_mbctype.h \
                            $(NARAKU_SRCS) $(NARAKU_HDRS)
	$(MAKE) -C $(ASTROGRE) lib
koruby_regex.so: regex_bridge.c $(ASTROGRE)/libastrogre.so
	cc -shared -fPIC -O2 -mavx2 -I$(ASTROGRE) -I$(RUNTIME) $(NARAKU_CFLAGS) \
	    regex_bridge.c \
	    -L$(ASTROGRE) -lastrogre -Wl,-rpath,$(ASTROGRE_ABS) \
	    -o koruby_regex.so

NODE_GENFILES = node_eval.c \
                node_dispatch.c \
                node_dump.c \
                node_specialize.c \
                node_replace.c \
                node_alloc.c \
                node_hash.c \
                node_walk.c \
                node_label.c \
                node_prof.c \
                node_emit_ast.c \
                node_head.h

RUNTIME = ../../runtime
LIB     = ../../lib

CC ?= gcc
optflags = -O2

# 多倍長整数 backend (builtins/bignum_backend.h): gmp = 真の任意精度 (既定),
# wrap = Bignum 非対応 (外部依存なし)。fixnum (±2^62) 内は CRuby と一致、超えると
# 結果は保証されない (2**62→0 等; wasi/README.md 参照)、minigmp = 同梱の mini-gmp
# による真の任意精度 (外部依存なし、wasm の既定。minigmp.c がそれだけ中身を持つ)
BIGNUM ?= gmp
# blop engine (builtins/blop_engine.h): poll | epoll | uring — what a thread parked on an fd waits in
BLOP ?= poll
BLOP_NUM_poll  := 0
BLOP_NUM_epoll := 1
BLOP_NUM_uring := 2
BLOP_NUM := $(BLOP_NUM_$(BLOP))
BIGNUM_NUM_gmp  := 1
BIGNUM_NUM_wrap := 2
BIGNUM_NUM_minigmp := 3
BIGNUM_NUM := $(BIGNUM_NUM_$(BIGNUM))
ifeq ($(BIGNUM_NUM),)
  $(error unknown BIGNUM=$(BIGNUM) (gmp|wrap|minigmp))
endif
BIGNUM_LIBS_gmp  := -lgmp
BIGNUM_LIBS_wrap :=
BIGNUM_LIBS_minigmp :=
BIGNUM_LIBS := $(BIGNUM_LIBS_$(BIGNUM))

# ASTRO_DEBUG: ASTRO_ASSERT + invariant checks.  Off by default (perf-true
# builds); enable with `make ASTRO_DEBUG=1` for bug hunts.
ASTRO_DEBUG ?= 0

# GC backend selector — default copy_gen (generational copying; copy was the default until 2026-11-04).
GC ?= copy_gen
# copy_gen's initial young half (it doubles when a minor keeps > 1/4, gc_copy_gen.c young_resize; 64 MB fixed was 2026-11-16)
GC_YOUNG_MB ?= 8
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

PRECISE_GC_DIR := $(RUNTIME)/precise_gc
GC_SRC         := $(PRECISE_GC_DIR)/gc_$(GC).c
GC_COMMON_SRC  := $(PRECISE_GC_DIR)/gc_common.c

# Marker file: rebuild when the GC / bignum selection (or debug level) changes.
GC_VARIANT := $(GC)-b$(BIGNUM)-d$(ASTRO_DEBUG)-blop$(BLOP)
GC_MARKER  := $(shell test -f .built_gc && cat .built_gc 2>/dev/null)
ifneq ($(GC_MARKER),$(GC_VARIANT))
$(shell echo "$(GC_VARIANT)" > .built_gc)
endif

KORUBY_SRC_DIR     := $(abspath .)
RUNTIME_ABSPATH    := $(abspath $(RUNTIME))
PRISM_INC_ABSPATH  := $(abspath ./prism/include)

SRCS = main.c node.c korb_runtime.c parse.c minigmp.c
# builtins/*.c are #included into korb_runtime.c's TU (not compiled separately);
# list them + korb_runtime.h so edits trigger a rebuild.
BUILTINS_INCLUDED = $(wildcard builtins/*.c) $(wildcard builtins/*.h)

# prism is a submodule pinned to the commit CRuby master vendors; its generated sources are not in its repo
PRISM_LIB := ./prism/build/libprism.a
# the submodule's commit: bumping it must regenerate (a tree kept serialize.rb of the old commit, 10/22)
PRISM_REV_FILE := ./prism/build/.koruby_rev
# outside git (git archive) the rev is empty: keep an existing file, else write "unknown" so the rule has a prerequisite
PRISM_REV := $(or $(shell git -C prism rev-parse HEAD 2>/dev/null),unknown)
$(shell mkdir -p prism/build; if [ "$(PRISM_REV)" = unknown ]; then [ -e $(PRISM_REV_FILE) ] || echo unknown > $(PRISM_REV_FILE); else [ "$$(cat $(PRISM_REV_FILE) 2>/dev/null)" = "$(PRISM_REV)" ] || echo "$(PRISM_REV)" > $(PRISM_REV_FILE); fi)
$(PRISM_LIB): $(PRISM_REV_FILE)
	cd prism && ruby templates/template.rb && $(MAKE) static
# Ruby::Prism (CRuby's lib/ruby/prism*): prism/lib under the Ruby::Prism namespace
ruby_prism/.done: $(PRISM_LIB) tools/gen_ruby_prism.rb lib/ruby/prism/prism.rb
	ruby tools/gen_ruby_prism.rb . ruby_prism && touch $@

KORUBY_DEPS = $(NARAKU_SRCS) $(NARAKU_HDRS) $(ASTROGRE)/agre_scheme.h $(PRISM_LIB) .built_gc Makefile $(SRCS) korb_prof.c $(wildcard vendor/mini-gmp/*.[ch]) korb_send.c context.h node.h korb_runtime.h $(wildcard iter/*.h) $(BUILTINS_INCLUDED) $(NODE_GENFILES) \
              $(wildcard $(ASTROGRE)/unicode_*.h) \
              $(GC_COMMON_SRC) $(GC_SRC) $(PRECISE_GC_DIR)/gc.h $(PRECISE_GC_DIR)/gc_types.h \
              $(RUNTIME)/astro_node.c $(RUNTIME)/astro_code_store.c $(RUNTIME)/astro_code_store.h \
              $(RUNTIME)/astro_loader.c $(RUNTIME)/astro_hole.h $(RUNTIME)/astro_buf.h \
              $(wildcard $(RUNTIME)/loader/*.h) \
              $(RUNTIME)/astro_build.c $(RUNTIME)/astro_build.h $(RUNTIME)/astro_ref_template.h
KORUBY_CPPFLAGS = -I. -I./prism/include -I$(RUNTIME) \
	    -DBARUBY_GC=$(GC_NUM) \
	    -DARO_GC_YOUNG_MB=$(GC_YOUNG_MB)u \
	    -DASTRO_DEBUG=$(ASTRO_DEBUG) \
	    -DKORUBY_SRC_DIR='"$(KORUBY_SRC_DIR)"' \
	    -DASTRO_RUNTIME_DIR='"$(RUNTIME_ABSPATH)"' \
	    -DASTRO_PRISM_INC_DIR='"$(PRISM_INC_ABSPATH)"' \
	    -DKORB_BIGNUM=$(BIGNUM_NUM) \
	    -DKORB_BLOP_ENGINE=$(BLOP_NUM) \
	    -I$(NARAKU_INC) \
	    -DKORUBY_GC_SRC='"$(RUNTIME_ABSPATH)/precise_gc/gc_$(GC).c"' \
	    -DGC_THRESHOLD_MIN='(4u*1024u*1024u)' \
	    $(CPPFLAGS_EXTRA)
# zlib is optional: probe for the header and link it only when present, so a
# build without it just leaves `require "zlib"` a LoadError.
ZLIB_OK   := $(shell $(CC) -E -include zlib.h -xc /dev/null >/dev/null 2>&1 && echo yes)
ZLIB_FLAGS := $(if $(ZLIB_OK),-DKORB_HAVE_ZLIB -lz,)
# libyaml is optional in the same way: without it `require "yaml"` is a LoadError.
YAML_OK   := $(shell $(CC) -E -include yaml.h -xc /dev/null >/dev/null 2>&1 && echo yes)
YAML_FLAGS := $(if $(YAML_OK),-DKORB_HAVE_YAML -lyaml,)

# $@ = output binary; $(1) = extra flags/sources
define KORUBY_LINK
	$(CC) $(KORUBY_CPPFLAGS) $(optflags) -flto=auto -ggdb3 -Wall -Wextra \
	    -Wno-unused-parameter -rdynamic -fno-plt \
	    -o $@ $(SRCS) $(NARAKU_SRCS) $(1) $(GC_COMMON_SRC) $(GC_SRC) $(PRISM_LIB) -ldl -lm $(BIGNUM_LIBS) -lcrypt $(ZLIB_FLAGS) $(YAML_FLAGS)
endef

koruby: $(KORUBY_DEPS)
	$(call KORUBY_LINK)
	@# a new binary invalidates prelude_ast.so (it matches one binary); targets that need only koruby would leave it stale
	@[ ! -e prelude_ast.so ] || $(MAKE) --no-print-directory prelude_ast.so
	@[ ! -e req_ast.so ] || $(MAKE) --no-print-directory req_ast.so

# The prelude's parse, prebuilt (main.c koruby_pa_load): used only while it matches the prelude text and this binary.
prelude_ast.so: koruby $(wildcard prelude/*.rb)
	./koruby --emit-prelude-ast=prelude_ast.c -e 0 < /dev/null
	$(CC) $(KORUBY_CPPFLAGS) -O0 -w -fPIC -shared -o $@ prelude_ast.c

# The .rb files the startup (rubygems) and req_ast.list's features read, prebuilt the same way (main.c koruby_ra_load):
# a file's builder is used only while its path, size and content and this binary match.  Emitted from an empty cwd and
# environment: the user's (RUBYOPT, GEM_*, BUNDLE_*, ~/.gemrc) would change which files are read and in what order.
req_ast.so: koruby prelude_ast.so req_ast.list root/.complete
	rm -rf req_ast.d && mkdir req_ast.d
	d=$$(mktemp -d) && cd $$d && env -i PATH="$$PATH" HOME="$$d" LANG=C.UTF-8 TMPDIR="$${TMPDIR:-/tmp}" \
	  KORUBY_REQ_AST=0 KORUBY_REQ_AST_EMIT=$(CURDIR)/req_ast.d $(CURDIR)/koruby \
	  -e "$$(sed -n 's/^\([^#].*\)$$/require "\1"/p' $(CURDIR)/req_ast.list)" < /dev/null; rc=$$?; cd $(CURDIR) && rm -rf "$$d" && [ $$rc = 0 ]
	$(CC) $(KORUBY_CPPFLAGS) -O0 -w -fPIC -shared -o $@ req_ast.d/*.c

# Generated files: grouped target (single generator invocation).
$(NODE_GENFILES) &: node.def koruby_gen.rb $(LIB)/astrogen.rb
	ruby -I $(LIB) -r ./koruby_gen -e 'ASTroGen.start([], node_def_class: KorubyNodeDef)'

run: koruby
	./koruby -e 'def fib(n) = n < 2 ? n : fib(n-1) + fib(n-2); puts fib(25)'

# String's characters through astrogre's schemes (builtins/enc_mb.h) against CRuby's tables, every encoding.
# The binary goes to $TMPDIR, not the tree.
cmp-mb-scheme: tools/cmp_mb_scheme.c tools/enc_trans_cruby.h builtins/enc_mb.h builtins/enc_trans.h $(ASTROGRE)/agre_scheme.h $(NARAKU_SRCS) $(NARAKU_HDRS)
	$(CC) -O2 -Wall -Wextra $(NARAKU_CFLAGS) -o $${TMPDIR:-/tmp}/cmp_mb_scheme tools/cmp_mb_scheme.c $(NARAKU_SRCS)
	$${TMPDIR:-/tmp}/cmp_mb_scheme
.PHONY: cmp-mb-scheme

# Native-memory leak regression check (mpz limbs, class method tables, ...).
# Churns leak-prone objects under GC stress in valgrind; asserts the
# definitely-lost block count stays small.  Skips cleanly without valgrind.
leak-check: koruby
	tools/leak_check.sh ./koruby
.PHONY: leak-check

# The other blop engines (builtins/blop_engine.h) as binaries of their own, and the blop tests under all three
# (tools/test_blop.sh: t/hand/blop_*.rb, plain and STRESS, against the reference ruby).  ./koruby is left as built.
koruby_epoll: BLOP_NUM = 1
koruby_uring: BLOP_NUM = 2
koruby_epoll koruby_uring: $(KORUBY_DEPS)
	$(call KORUBY_LINK)
test-blop: koruby koruby_epoll koruby_uring
	RUBY=$(CEXT_RUBY) bash tools/test_blop.sh
.PHONY: test-blop

clean:
	rm -f koruby koruby_epoll koruby_uring $(NODE_GENFILES) .built_gc prelude_ast.c prelude_ast.so req_ast.so
	rm -rf code_store req_ast.d

# CodeQL GC-borrow gate (docs/c_ext_api_design.md §4.1).  Run after changes:
# builds a DB from the koruby build trace and fails if any String/Array byte-
# buffer pointer is held in a local across a may-GC call.  Also self-tests the
# query against codeql/test/borrow_cases.c (must find its 2 injected bugs).
# Needs the CodeQL CLI: gh extension install github/gh-codeql.
codeql-check:
	sh codeql/run.sh
.PHONY: codeql-check

# Lean proofs of the GC rules (lean/README.md): one file per concern, checked by lake (elan's Lean 4.36.0).
LAKE ?= $(HOME)/.elan/bin/lake
lean-check:
	cd lean && $(LAKE) build
.PHONY: lean-check

# CRuby C-extension layer (builtins/cext.c, docs/c_ext_api_design.md §9):
# cext/test/run.sh builds one C-API test extension for CRuby and for koruby and
# diffs the outputs (then again under STRESS+PURGE); cext/test/digest.sh builds
# CRuby's ext/digest for koruby and runs CRuby's test/digest with it.
CEXT_RUBY ?= $(HOME)/ruby/install/master/bin/ruby   # the reference CRuby (master, not PATH's)
cext-test: koruby
	bash cext/test/run.sh $(CEXT_RUBY)
	bash cext/test/digest.sh
.PHONY: cext-test

# --build: each tools/build_test/*.rb as an exe, its output compared with the interpreter's (plain and STRESS 17)
test-build: koruby root req_ast.so
	bash tools/build_test/run.sh
.PHONY: test-build

# every prelude body built from prelude_ast.so (lazy ones too) binds to the preload store and weaves, as the parse's
test-prelude-bake: koruby prelude_ast.so
	bash tools/prelude_bake/check.sh
.PHONY: test-prelude-bake

# a PGO SD that calls a baked C method: the call is direct and does not add pushes to the SD's entry
# (tools/sd_entry/check.sh; it rebuilds the SD with the call expanded in place as the negative control)
test-sd-entry: koruby prelude_ast.so
	bash tools/sd_entry/check.sh
.PHONY: test-sd-entry

# rubyharness (shared differential tests + bench): its own repo, ~/ruby/rubyharness
RUBYHARNESS ?= $(HOME)/ruby/rubyharness
INTERP ?= ./koruby
# koruby reads BARUBY_GC_* (not the harness default ASTRO_GC_*), so override the
# stress env BEFORE the include (harness uses ?=) — otherwise `make test STRESS=1`
# would set the wrong vars and silently NOT stress (green but no GC audit).
GC_STRESS_ENV := BARUBY_GC_STRESS=1 BARUBY_GC_PURGE=1 KORUBY_HW_CHECK=4096
# the CRuby that make test / rubyspec compare with: master, not the PATH's (harness.mk's default is `ruby`, an old 4.0)
RUBY ?= $(HOME)/ruby/install/master/bin/ruby
include $(RUBYHARNESS)/harness.mk
# The stress banner (stderr) lands in the output of every test that runs a child koruby (248 false FAILs in 26
# files): show it once (proof that the env took effect), then run the corpus with it silenced.
GCWRAP = $(if $(STRESS),env $(GC_STRESS_ENV) ARO_GC_QUIET=1 ,)
stress-banner: koruby
	@$(if $(STRESS),env $(GC_STRESS_ENV) ./koruby --plain -e 0,true)
.PHONY: stress-banner
test: stress-banner
# GC gate: the corpus under STRESS+PURGE at each interval (minors), then with every GC a major (a minor never
# traces the old generation or the AST node units).  Stops at the first run that fails.  Majors at 17 or below
# need TIMEOUT well over 300 (a failing file's output and reference are kept in tmp/test-gc-fail/): sstack_rescue_mro takes 706 s alone at 17, io_universal_newline_read 263 s.
STRESS_INTERVALS ?= 64 17
STRESS_MAJOR_INTERVALS ?= 64
test-gc: koruby root
	@set -e; export RUN_SPECS_KEEP_FAIL=$(CURDIR)/tmp/test-gc-fail; for iv in $(STRESS_INTERVALS); do echo "== STRESS=$$iv"; \
	  $(MAKE) --no-print-directory test STRESS=1 TIMEOUT=300 GC_STRESS_ENV="BARUBY_GC_STRESS=$$iv BARUBY_GC_PURGE=1 KORUBY_HW_CHECK=4096"; done; \
	for iv in $(STRESS_MAJOR_INTERVALS); do echo "== STRESS=$$iv, every GC a major"; \
	  $(MAKE) --no-print-directory test STRESS=1 TIMEOUT=300 GC_STRESS_ENV="BARUBY_GC_STRESS=$$iv BARUBY_GC_PURGE=1 KORUBY_HW_CHECK=4096 ARO_GC_MAJOR_EVERY=1"; done
.PHONY: test-gc
test bench: koruby root prelude_ast.so req_ast.so ruby_prism/.done   # Ruby::Prism: error_highlight, #syntax_tree

# rubyspec gate: core / language / library through the real mspec (tools/spec_sweep/sweep.rb, about a minute),
# compared file by file with tools/spec_sweep/baseline.tsv; any file whose failures + errors rise fails it.
# `make rubyspec-update` re-records the baseline (refused while there is a regression).
.PHONY: rubyspec rubyspec-update spec-dir-check
# The spec is a copy of the same revision as the CRuby it is compared with (mk_cruby_src.sh makes it, with a REVISION file);
# SPECDIR= overrides (the gate passes its own).  Not ~/ruby/src/master: that checkout moves.
SPECCOPIES ?= $(HOME)/ruby/src/trials/2026-12-15-koruby-todo-teams/cruby
SPECREV     = $(shell $(RUBY) -e 'print RUBY_REVISION[0, 10]')
SPECDIR    ?= $(SPECCOPIES)/$(SPECREV)/cruby-src/spec/ruby
MSPEC_LIB  ?= $(abspath $(SPECDIR)/../mspec/lib)
spec-dir-check:
	@test -d "$(SPECDIR)" || { echo "rubyspec: no spec copy for CRuby $(SPECREV) at $(SPECDIR)"; \
	  echo "  make one: bash ~/ruby/src/trials/2026-12-24-koruby-todo-team96/src/mk_cruby_src.sh $(SPECREV)   (or SPECDIR=<spec/ruby>)"; exit 1; }
rubyspec: koruby root req_ast.so ruby_prism/.done spec-dir-check
	@SPECDIR="$(SPECDIR)" MSPEC_LIB="$(MSPEC_LIB)" $(RUBY) tools/spec_sweep/gate.rb
rubyspec-update: koruby root ruby_prism/.done spec-dir-check
	@SPECDIR="$(SPECDIR)" MSPEC_LIB="$(MSPEC_LIB)" $(RUBY) tools/spec_sweep/gate.rb --update

# Persist a full benchmark sweep to bench-report/<timestamp>-<commit>.txt.
# (The shared `bench` target only prints to stdout.)  Knobs: BENCHRUNS=, BENCHMODES=.
BENCHREPORT_MODES ?= $(if $(BENCHMODES),$(BENCHMODES),cruby,cruby+yjit,interp,aot+compile,aot+cached)
bench-report: koruby
	@mkdir -p bench-report
	@f="bench-report/$$(date +%Y%m%d-%H%M%S)-$$(git rev-parse --short HEAD 2>/dev/null || echo nogit).txt"; \
	{ printf '# koruby bench  %s  %s\n# modes: %s   runs: %s   host: %s\n\n' \
	    "$$(date '+%Y-%m-%d %H:%M:%S')" "$$(git rev-parse --short HEAD 2>/dev/null || echo nogit)" \
	    "$(BENCHREPORT_MODES)" "$(BENCHRUNS)" "$$(uname -sr)"; \
	  $(RUBY) $(H)tools/run_bench.rb --interp "$(GCWRAP)$(INTERP)" --ref "$(RUBY)" \
	    --dir $(H)bench --runs $(BENCHRUNS) --timeout 180 --modes $(BENCHREPORT_MODES) \
	    --aot-flags --compiled-only; \
	} | tee "$$f"; \
	echo "saved: $$f"
.PHONY: bench-report

# optcarrot (NES emulator) — the real-workload benchmark.  FRAMES= adjusts the
# frame count (default 180 ≈ a ~1s+ sustained run).  `optcarrot` = pure
# tree-walker (--plain); `optcarrot-aot` = bake + --compiled-only (AOT FPS).
FRAMES ?= 180
GCROUNDS ?= 7
optcarrot: koruby
	tools/optcarrot.sh $(FRAMES)
optcarrot-aot: koruby
	OPTC_MODE=aot tools/optcarrot.sh $(FRAMES)
# Same modes as bench-report (cruby/cruby+yjit/interp/aot+cached) but for the
# optcarrot workload, reporting BOTH wall time and the emulator fps.  Saved to
# bench-report/.  Knobs: FRAMES=, BENCHRUNS=.
optcarrot-report: koruby
	@mkdir -p bench-report
	@f="bench-report/$$(date +%Y%m%d-%H%M%S)-$$(git rev-parse --short HEAD 2>/dev/null || echo nogit)-optcarrot.txt"; \
	{ printf '# koruby optcarrot  %s  %s\n# frames: %s   runs: %s   host: %s\n\n' \
	    "$$(date '+%Y-%m-%d %H:%M:%S')" "$$(git rev-parse --short HEAD 2>/dev/null || echo nogit)" \
	    "$(FRAMES)" "$(BENCHRUNS)" "$$(uname -sr)"; \
	  tools/optcarrot_bench.sh $(FRAMES) $(BENCHRUNS); \
	} | tee "$$f"; \
	echo "saved: $$f"
# GC backend comparison for optcarrot.  gc-compare = rigorous alternating
# round-robin A/B (robust to fluctuating machine load), reports best+median fps
# per backend.  But the load-independent answer is gc-stats: run optcarrot AOT
# per backend with KORUBY_GC_STATS=1 — for optcarrot GC is only 1-4% of runtime
# (3-17 collections / ~1MB per frame), so the collector algorithm barely matters
# and generational backends are slightly worse (smaller nursery -> more minors).
GC_BACKENDS ?= copy copy_gen immix immix_gen mark_gen
gc-compare:
	tools/gc_ab.sh $(FRAMES) $(GCROUNDS) $(GC_BACKENDS)
.PHONY: optcarrot optcarrot-aot optcarrot-report gc-compare

# prelude/cfunc_sigs.rb: the prelude methods that are C in CRuby (reflection shows them as C methods).
# Rerun after adding prelude methods; commit the result.
cfunc-sigs: koruby
	$(CRUBY) tools/gen_cfunc_sigs.rb $(CRUBY) ./koruby > prelude/cfunc_sigs.rb.new && mv prelude/cfunc_sigs.rb.new prelude/cfunc_sigs.rb
.PHONY: cfunc-sigs
