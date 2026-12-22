<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/logo-dark.svg">
    <img alt="ASTro: AST-based Reusable Optimization Framework" src="docs/logo-light.svg" width="360">
  </picture>
</p>

# ASTro: AST-based Reusable Optimization Framework

> Note: This project is still experimental, and the API is subject to significant changes.

ASTro is an optimization framework based on **Abstract Syntax Trees (ASTs)**.
It provides a reusable infrastructure for generating optimized code fragments through partial evaluation of AST interpreters, emitting C source as the output of specialization and delegating native code generation to a mature C compiler (gcc/clang).

The companion tool **ASTroGen** (`lib/astrogen.rb`) automatically generates an interpreter (evaluator), a dispatcher, allocators, Merkle-tree hash functions, a partial evaluator (specializer), a dumper, and node-replacement helpers from a `node.def` file that defines node types and their behaviors in C code.

## Key ideas

- **Dispatcher / Evaluator separation.** Evaluators (`EVAL_xxx`) hold the user-written semantics; dispatchers (`DISPATCH_xxx`) are thin wrappers that unpack node fields and call the evaluator. Partial evaluation specializes only the dispatchers, so evaluator code is reused unchanged and the C compiler is free to inline the resulting call chain.
- **Merkle-tree hashing of AST nodes.** Each node carries a hash derived from its kind and children, enabling content-addressable sharing of compiled code across processes and machines (functions are named `SD_<hash>`).
- **C source as the IR.** Specialized code is emitted as ordinary C, compiled with the host toolchain, and loaded from shared objects. No custom backend.
- **Code Store** (`runtime/astro_code_store.{h,c}`). Manages the specialized code on disk and swaps a node's dispatcher to the specialized one on load. Besides plain `dlopen`, it has a node-weaving loader (`runtime/astro_loader.c`, `runtime/loader/`) that instantiates one shared code template per AST node and fills its holes from that node's run-time values ([`docs/idea_code_store.md`](./docs/idea_code_store.md)).

## Four execution modes

The same `node.def` and the same generated infrastructure support:

1. **Plain interpreter** — pure tree-walking via `DISPATCH` → `EVAL`.
2. **AOT compilation** — specialize the whole AST offline, link, and run. Several samples also build **standalone executables** (`--build`): the AST is re-emitted as C with dispatchers pre-bound to the specialized code, so the binary starts without parsing anything.
3. **Profile-guided compilation** — collect profile on the first run, specialize before the second.
4. **JIT compilation** — specialize and load `.so` files at run time. A tiered design (in-process L0 thread, local L1 daemon, remote L2 compile farm) shares compiled code by hash.

See [`docs/idea.md`](./docs/idea.md) for the design rationale and [`docs/usage.md`](./docs/usage.md) for an ASTroGen tutorial.

## Trying it

```sh
cd sample/calc     # the smallest end-to-end example (6 nodes)
make
./calc
```

Every sample builds with `make` in its directory; its README lists dependencies, run modes, tests, and benchmarks. The command-line flags shared by samples (`--plain`, `--aot-compile`, `--compiled-only`, `--build`, ...) are specified in [`docs/sample_cli.md`](./docs/sample_cli.md).

## Repository layout

```
lib/astrogen.rb         ASTroGen core (Ruby) — generates C from node.def
runtime/                Reusable C runtime: Code Store, node-weaving loader (loader/)
runtime/precise_gc/     Precise GC framework (15 build-time selectable backends)
sample/                 Sample languages — see § Samples below
docs/                   Design notes and papers — see § Documentation below
```

## Precise GC framework

`runtime/precise_gc/` is a GC framework shared by samples that root values precisely. It has **15 backends** selected at build time with `make GC=<name>`: `none`, `bump`, `mark`, `mark_freelist`, `mark_gen`, `mark_gen_inc`, `mark_bitmap_gen`, `mark_card_gen`, `mark_bump_gen`, `mark_compact`, `mark_compact_gen`, `copy`, `copy_gen`, `immix`, `immix_gen` (moving and non-moving, generational and not). A GC-stress mode (`ASTRO_GC_STRESS` / `BARUBY_GC_STRESS`) collects every N allocations to expose missing roots. Users: `baruby_precise`, `ascheme_precise`, `koruby`. Design in [`docs/gc_design.md`](./docs/gc_design.md), per-backend reference in [`docs/gc_runtime.md`](./docs/gc_runtime.md).

## Samples

The samples span a wide range of language families to exercise the framework against very different value representations, control-flow shapes, and runtime services. All share a uniform layout (`node.def`, `Makefile`, optional ASTroGen extension, per-sample `docs/`). Each sample's README has the full scope, benchmarks, and design notes; [`docs/samples.md`](./docs/samples.md) is the cross-sample analysis.

| Group | Count | Samples |
|---|---:|---|
| Tutorial / calculators | 2 | `calc`, `abc` |
| Ruby family | 6 | `naruby`, `baruby`, `baruby_precise`, `abruby`, `koruby`, `cokoruby` |
| Other dynamic languages | 4 | `luastro`, `pystro`, `jstro`, `anlox` |
| Functional / OO | 6 | `ascheme`, `ascheme_precise`, `astocaml`, `asml`, `ancaml`, `asom` |
| Statically typed | 3 | `pascalast`, `castro`, `anpy` |
| Stack-based | 1 | `aforth` |
| Data processing | 2 | `astr`, `arawk` |
| DSL / non-source | 5 | `wastro`, `astrogre`, `nuq`, `arjsv`, `arcel` |

(`sample/rubyharness/` only points to the test and benchmark harness, which moved to its own repository on 2026-11-26.)

**Tutorial / calculators.**
- [`calc`](./sample/calc/) — toy 6-node calculator REPL, the smallest end-to-end ASTroGen example.
- [`abc`](./sample/abc/) — POSIX/GNU `bc`-compatible arbitrary-precision calculator (GMP mantissa + `scale`, Boehm GC); 5,500+ differential tests vs system `bc`, faster than `bc` on every benchmark in its set (factorial 42×, sqrt 25×).

**Ruby family.**
- [`naruby`](./sample/naruby/) — *not a Ruby*: tiny integer-only Ruby subset; the VMIL 2025 paper's vehicle and the only sample with all four modes (plain / AOT / PG / JIT) in one binary.
- [`baruby`](./sample/baruby/) — *barely a Ruby*: naruby + Array / String + libgc; the first testbed for the unified GC design.
- [`baruby_precise`](./sample/baruby_precise/) — baruby with precise rooting; the testbed for comparing the framework's GC backends.
- [`abruby`](./sample/abruby/) — *a bit Ruby*: a larger Ruby subset as a CRuby C extension, reusing CRuby's `VALUE` / Prism / GC.
- [`koruby`](./sample/koruby/) — *kind of Ruby*, **the flagship sample** (named `koruby_precise` until 2026-12-05): a Ruby built from scratch on a slots ABI with precise rooting and a moving GC (`copy_gen` by default), aiming to be a CRuby drop-in. As of 2026-12-03 (`37eb5ab59`, [`docs/status.html`](./sample/koruby/docs/status.html)): ruby/spec via real mspec 32,869 / 32,954 examples (spec tree updated to the 2026-12-02 CRuby master); gem test suites match CRuby on 4,880 / 4,908 spec files; Rails 8.1 railsbench runs (AOT 844 ms per iteration vs CRuby 1.23 s / YJIT 0.70 s); optcarrot AOT 319.8 fps vs YJIT 307.6 / ZJIT 333.7 / CRuby 62.0; on Shopify's ruby-bench AOT is faster than YJIT on 45 of 73 benchmarks. The wasm32-wasip1 build has been broken since 2026-10-09.
- [`cokoruby`](./sample/cokoruby/) — koruby with a **conservative GC**, to compare against koruby's precise rooting (started 2026-12-05; named `coruby` until 2026-12-22). Generated from koruby by a converter script plus hand edits; not yet merged to master (branch `coruby-m3`). It builds and runs, including AOT; `make test` is not clean yet. The old libgc-based koruby is kept, unbuilt, in [`sample/cokoruby/backup/koruby/`](./sample/cokoruby/backup/koruby/).

**Other dynamic languages.**
- [`luastro`](./sample/luastro/) — Lua 5.4 with tagged values, full pattern matcher, weak tables, `__gc`, coroutines, own mark-sweep GC.
- [`pystro`](./sample/pystro/) — Python 3 subset (GMP bignum, classes, `try`/`except`, generators, comprehensions, f-strings); beats CPython 3.12 on 13 of 14 benches.
- [`jstro`](./sample/jstro/) — JavaScript (broad ES2023 subset) with hidden-class objects and shape-transition ICs.
- [`anlox`](./sample/anlox/) — [Lox](https://craftinginterpreters.com/) from *Crafting Interpreters*, with a parse-time resolver and `// expect:` self-contained tests. Part of the **An\*** (*ASTro Nutshell*) series.

**Functional / OO.**
- [`ascheme`](./sample/ascheme/) — R5RS Scheme with the full numeric tower, `call/cc`, multiple values; passes 179/179 of chibi's `r5rs-tests.scm`.
- [`ascheme_precise`](./sample/ascheme_precise/) — ascheme moved from libgc to the precise GC framework; the framework's Scheme testbed.
- [`astocaml`](./sample/astocaml/) — OCaml subset with HM-lite inference, ADTs, exceptions, classes, functors, TCO.
- [`asml`](./sample/asml/) — Standard ML subset with full Hindley–Milner inference; the types drive dispatcher specialization.
- [`ancaml`](./sample/ancaml/) — [MinCaml](https://esumii.github.io/min-caml/) with HM inference, de Bruijn frames, TCO; differential-tested vs `ocaml`. An\* series.
- [`asom`](./sample/asom/) — [SOM](https://som-st.github.io/) Smalltalk; passes the SOM TestSuite (221/221).

**Statically typed.**
- [`pascalast`](./sample/pascalast/) — Pascal subset (ISO 7185 + Free Pascal-style OO).
- [`castro`](./sample/castro/) — C subset with a tree-sitter-c front-end and `gcc -E` preprocessing.
- [`anpy`](./sample/anpy/) — [ChocoPy](https://chocopy.org/) (statically typed Python 3.6 subset) with a static type checker; differential-tested vs `python3`. First of the An\* series.

**Stack-based.**
- [`aforth`](./sample/aforth/) — Forth subset where every word is an AST node.

**Data processing.**
- [`astr`](./sample/astr/) — R subset with tagged `VALUE`, libgc, vector/scalar broadcast.
- [`arawk`](./sample/arawk/) — POSIX awk subset (regex excluded); per-bench comparison with gawk / mawk / goawk in its README.

**DSL / non-source.**
- [`wastro`](./sample/wastro/) — WebAssembly 1.0 (MVP) interpreter reading `.wat` and `.wasm`, with the spec-test `.wast` harness.
- [`astrogre`](./sample/astrogre/) — Ruby/Onigmo-compatible regex engine (the matcher is an AST) with a `grep`-style CLI `are`; also koruby's regex engine.
- [`nuq`](./sample/nuq/) — `jq` 1.7-compatible clone; passes 524/526 of jq's official test suite.
- [`arjsv`](./sample/arjsv/) — JSON Schema validator (drafts 04 / 06 / 07 / 2020-12) as a CRuby C extension with a `json_schemer`-compatible API.
- [`arcel`](./sample/arcel/) — CEL (Common Expression Language) evaluator; passes 808/808 of `cel-spec`'s simple tests, a realistic K8s admission policy runs at 52 ns/op (22.4× cel-cpp).

## Documentation

| Document | Contents |
|---|---|
| [`docs/idea.md`](./docs/idea.md) | Core ideas, with a map to the `idea_*.md` topic files below |
| [`docs/idea_astrogen.md`](./docs/idea_astrogen.md) | What ASTroGen generates, the `node.def` format |
| [`docs/idea_code_store.md`](./docs/idea_code_store.md) | Code Store: API for languages, store layout, load-time node binding, the loader |
| [`docs/idea_jit.md`](./docs/idea_jit.md) | JIT design (L0 / L1 / L2 tiers) |
| [`docs/idea_evaluation.md`](./docs/idea_evaluation.md) | Paper evaluation (naruby) |
| [`docs/idea_variadic.md`](./docs/idea_variadic.md) | Variadic child nodes |
| [`docs/idea_future.md`](./docs/idea_future.md) | Known issues and future directions |
| [`docs/usage.md`](./docs/usage.md) | ASTroGen + runtime usage guide (read this to write a new sample) |
| [`docs/sample_cli.md`](./docs/sample_cli.md) | Command-line interface shared by samples |
| [`docs/samples.md`](./docs/samples.md) | Cross-sample comparison |
| [`docs/perf.md`](./docs/perf.md) | Cross-sample performance notes |
| [`docs/code_store_quirks.md`](./docs/code_store_quirks.md) | Pitfalls when using the Code Store |
| [`docs/gc_design.md`](./docs/gc_design.md) | Precise GC framework design and rules |
| [`docs/gc_runtime.md`](./docs/gc_runtime.md) | Precise GC backend reference |
| [`docs/precise_gc_quickstart.md`](./docs/precise_gc_quickstart.md) | Moving a sample onto the precise GC framework |
| [`docs/gc_vs_mmtk.md`](./docs/gc_vs_mmtk.md) | The precise GC framework compared with MMTk |

## References

- VMIL 2025 — *ASTro: An AST-Based Reusable Optimization Framework*. [ACM DL](https://dl.acm.org/doi/10.1145/3759548.3763371)
- PPL 2026 — *ASTro による JIT コンパイラの試作*. [program](https://jssst-ppl.org/workshop/2026/program.html)
