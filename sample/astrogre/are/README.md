# are — modern grep on the astrogre regex engine

`are` is a `grep`-style command-line tool on top of the
[`astrogre`](../) Ruby/Onigmo-compatible regex engine.  It plays in
the same space as [ripgrep (`rg`)](https://github.com/BurntSushi/ripgrep),
[the silver searcher (`ag`)](https://github.com/ggreer/the_silver_searcher),
and [`ack`](https://beyondgrep.com/) — keeping the muscle memory of
`grep` flags but switching the defaults to what people actually want
when searching a code tree.

## Quick start

```sh
$ make                          # build
$ ./are 'TODO'                  # search the cwd recursively, hidden+binary skipped
$ ./are -t rust 'fn main'       # restrict to Rust files
$ ./are -T md 'cargo'           # everything BUT Markdown
$ ./are -i -n -A 2 'panic!'     # case-ins, line numbers, 2 trailing context lines
$ ./are --type-list             # show the file-type table
```

## Why it exists

The astrogre engine library needs a CLI you'd actually keep on your
PATH: GNU grep's defaults (PATH required, no recursion without `-r`,
dotfiles included, no file-type filter) make sense for the original
1970s setting but get in the way day-to-day on a code base.  `are` is
that CLI — same engine, modern UX.

Engine self-test and microbench live as Makefile targets in the parent
directory (`make self-test`, `make bench`, `make bench-file`); they
don't need a CLI surface.  Three dev/debug flags
(`--dump PATTERN`, `--verbose`, `--cs-verbose`) are built into `are`
itself but intentionally absent from `--help` to keep the user-facing
manual focused.

## Defaults that differ from GNU grep

| Behaviour                              | grep        | are          |
| -------------------------------------- | ----------- | ------------ |
| PATH required                          | yes         | defaults `.` |
| Recurse into directories               | `-r`        | always       |
| Skip hidden (`.foo`) entries           | no          | yes          |
| Skip binary files                      | no          | yes          |
| Colour output on a tty                 | distro-dep. | yes          |
| Pattern syntax                         | BRE         | Ruby/Onigmo  |
| Default encoding                       | locale      | UTF-8        |

To get back grep-like behaviour: `--no-recursive`, `--hidden`, `-a`
(text mode), `--color=never`.

## Feature comparison

| Feature                      | grep | ag | ack | rg | **are** |
| ---------------------------- | :--: | :-: | :-: | :-: | :-: |
| Recursive default            |  -   | ✓  | ✓  | ✓  | ✓ |
| `.gitignore` aware           |  -   | ✓  | -  | ✓  | ✓ |
| Skip binary by default       |  -   | ✓  | ✓  | ✓  | ✓ |
| Skip hidden by default       |  -   | ✓  | ✓  | ✓  | ✓ |
| Multi-thread file walking    |  -   | ✓  | -  | ✓  | ✓ |
| Type filter (`-t LANG`)      |  -   | ✓  | ✓  | ✓  | ✓ |
| User-defined types           |  -   | ✓  | ✓  | ✓  | ✓ |
| Look-around / named captures | `-P` | -  | ✓  | `-P` | ✓ |
| Onigmo extensions (cond / recursion / atomic / `\g<name>`) | - | - | - | - | ✓ |
| Engine                       | DFA  | NFA + Onigmo MatchCache | NFA (PCRE) | hybrid lazy DFA + NFA fallback | NFA backtracking + Onigmo MatchCache + SIMD prefilter |
| ReDoS-safe by default ¹      | ✓ (BRE/ERE) · - under `-P` | ✓ | - | ✓ default · - under `-P` | partial ² |
| AOT specialisation cache     |  -   | -  | -  | -  | ✓ (`--aot-compile`) |
| Embeddable as C library      |  -   | -  | -  | -  | ✓ (`astrogre.h`) |

¹ "ReDoS-safe" = pathological patterns (e.g. `(a+)+b`) cannot push a
  full scan into exponential time on adversarial input.  This is a
  property of the engine, not the CLI — `grep -P` and `rg -P` lose it
  because they switch to PCRE2's backtracking NFA.

² The `astrogre` engine carries an Onigmo-style MatchCache: lazily
  allocated once `backtrack_count > strlen × n_branches`, and gated
  by a static eligibility check at parse time.  Catches the usual
  catastrophic-backtracking shapes (`(a+)+b`, `(a|a)*b`, …) — those
  finish in linear time on adversarial input.  The cache is *off*
  for patterns containing backreferences, atomic groups (`(?>…)`),
  subroutine calls (`\g<name>`), conditional groups (`(?(cond)…)`),
  or captures inside look-around — these constructs make
  `(node_id, pos) → known-fail` memoization unsound (different code
  paths reaching the same `(id, pos)` can have different captures
  or recursion depth and so different outcomes), so we fall back to
  plain backtracking on them.  This residual hole is *not* closable
  by adding a lazy DFA: backreferences put the language outside the
  regular class entirely, and atomic / subroutine / conditional
  carry stateful semantics a DFA can't represent.  The realistic
  mitigation for the ineligible subset is a runaway-detector
  (abort after N steps with a clear error) rather than a different
  matching algorithm.  Until that's in, treat memo-ineligible
  patterns as untrusted-input-unsafe.

## Options

```
Match options:
  -i  case-insensitive            -n  print line numbers
  -c  count matching lines        -v  invert match
  -w  whole word                  -x  match whole line
  -F  fixed string                -q  quiet (exit code only)
  -l  files with matches          -L  files without
  -H  always show filename        -h  never show filename
  -o  only matching parts         -Z  NUL-separated filenames
  -m N  stop after N matches/file
  -A N / -B N / -C N              context lines (after / before / both)
  -e PATTERN (repeatable)         -f FILE  read patterns from FILE

Walking options:
  -t LANG / -T LANG               include / exclude file type
  --type-add NAME:GLOB[:GLOB...]  define a custom type
  --type-list                     list known types and exit
  --include=GLOB / --exclude=GLOB extra basename glob filters
  --hidden                        descend into hidden entries
  --no-ignore                     ignore .gitignore files
  -a, --text                      do NOT skip binary files
  --no-recursive                  do NOT descend into directories
  -j N                            parallel workers (default: NCPU)

Other:
  --color=never|always|auto       (default auto via isatty)
  --engine=astrogre|onigmo        backend selection (default astrogre)
  --encoding=ENC                  utf-8 (default), ascii, sjis (shift_jis), windows-31j
                                  (cp932), euc-jp: the files' encoding; patterns are typed
                                  in UTF-8 and converted to it
  -V, --version                   print version
      --help                      print help

Compiled code (the ASTro sample CLI, docs/sample_cli.md):
  (default)                       use code_store/ if this are binary baked it
  --plain                         never use code_store/
  --aot-compile [--run]           bake the patterns into code_store/; search only with --run
  --compiled-only                 search only if every pattern binds to baked code, else exit 2
  --build OUT [--aot-compile]     write OUT, an executable with the options and patterns built
                                  in (with --aot-compile: their baked code too); OUT [PATH...]
```

### Shift_JIS / EUC-JP files (`--encoding`)

```
are --encoding=sjis '資料|会議' docs/          # Shift_JIS (also shift_jis); windows-31j / cp932
are --encoding=euc-jp -i 'ａｂｃ' old_logs/     # EUC-JP
```

Like `rg -E sjis`, the pattern is typed in UTF-8 (the terminal) and
converted to the files' encoding; ASCII stays as typed, so regex syntax
is unchanged.  A character the encoding cannot write exits 2.  Matching
follows Ruby's `Regexp` in that encoding (`\w` is ASCII-only there,
`\p{Han}`, `/i` with full-width letters), never starts inside a
character (a Shift_JIS second byte may be `A` or `\`), and the printed
lines are the files' bytes, not converted.

### Baked patterns (`--aot-compile`)

```
are --aot-compile -e 'TODO|FIXME'     # bake into ./code_store (no search)
are -e 'TODO|FIXME' src/              # later searches use the baked code
are --compiled-only -e 'TODO|FIXME' src/   # ... or exit 2 if it is not baked
```

`code_store/` is stamped with the `are` binary's GNU build-id.  A
search uses the store only when the stamp is its own; a store another
build made (whose code may not fit this binary) is neither loaded nor
cleared by a search — the next `--aot-compile` clears and rebakes it.
`--plain` never opens the store.  Bake with the options the search
will use: `-i`, `-w`, `-x`, `-F` and `-c` change the nodes a pattern
turns into, and a node with no baked code runs on the interpreter.

## Patterns built into an executable (`--build`)

```
are --build ./find_todo --aot-compile -n -t c -e 'TODO|FIXME'   # once
./find_todo src/                          # searches with those options only
```

`--build OUT` takes the usual options and patterns and links them
with `are/libare_embed.a` (are compiled without the code store) into
OUT; with `--aot-compile` it also bakes the patterns as
`--aot-compile` does and links the specialised code (SDs) in.
OUT takes only paths.  Without `--aot-compile`, OUT searches on the
interpreter.  With it, at startup OUTparses the baked patterns again
and binds every node to the SD of the same hash from a table linked
into it; it never opens `code_store/` and never calls `dlopen`.  If an
entry of a pattern finds no SD (OUT linked against a different
`libare_embed.a`), OUT exits 2 instead of searching on the
interpreter.  A failed compile or link makes `are --build` exit 2.
The C compiler is chosen by `ASTRO_BUILD_OPTS` (`--cc=`, `-O3`,
`--keep`, `--show-cmd`).

## Built-in file types

Run `are --type-list` for the full table.  The starter set covers ~50
languages and configuration formats: `c`, `cpp`, `rust`, `go`,
`ruby`, `python`/`py`, `js`, `ts`, `java`, `kotlin`, `swift`,
`haskell`, `ocaml`, `lua`, `perl`, `php`, `sh`, `sql`, `html`,
`css`, `md`, `tex`, `json`, `yaml`, `toml`, `xml`, `make`, `cmake`,
`docker`, `proto`, `asm`, `vim`, `r`, `dart`, `zig`, `nim`,
`crystal`, … (extend it in `types.c` or via `--type-add`).

## Architecture

Most of `are` is a thin shell over the astrogre engine:

```
are/
├── main.c    ← CLI entry, opt parser, recursive walker, mmap fast paths
├── types.c   ← `-t LANG` table + lookup
├── types.h
├── ignore.c  ← .gitignore parser + per-dir matcher stack
├── ignore.h
├── work.c    ← bounded MPMC queue + worker pool for `-j N`
├── work.h
├── Makefile  ← reuses parent astrogre/ sources directly
└── README.md
```

The walker (in `main.c`) is the producer: it descends directories
single-threaded — the `.gitignore` stack is push/pop'd at each
opendir/closedir, which only the producer touches — and submits one
file per scan to the work pool.  Workers pop, run `process_file` with
their own `grep_state` (cloned from the base; per-thread match
counter; per-task `open_memstream` output buffer), then flush the
buffer to real `stdout` under a single mutex.  This keeps per-file
output blocks coherent (no interleaved match lines) while letting the
scan itself run on N cores.

The Makefile pulls `node.c parse.c match.c selftest.c
backend_astrogre.c` straight from the parent `astrogre/` directory,
along with the codegen products (`node_eval.c` etc.) — there's no
separate static library, just one `cc` invocation per build.

`main.c` was originally forked from a now-removed legacy CLI; it's
the only grep front-end now.  Three dev flags
(`--dump` / `--verbose` / `--cs-verbose`) live here but stay out of
`--help`; engine self-test / microbench moved to Makefile targets
(`make self-test` / `make bench` / `make bench-file`).

## Performance

Measured 2026-12-18 on sp4 (AMD Ryzen 9 8945HS, Linux 7.0, gcc 15.2),
are at e7ac1487e, ripgrep 14.1.1 (official musl build), GNU grep 3.12,
`LC_ALL=C.UTF-8`.  Each cell is **median [min–max] ms over 11 runs**;
bold = the fastest median of the row.  Output goes to a regular file,
never `/dev/null` (GNU grep short-circuits on `/dev/null`).  Method,
scripts and raw TSVs:
`~/ruby/src/trials/2026-12-18-are-rebench/` (README.md there).

Columns: `are` = `are --plain` (interpreter only); `are AOT` = the
pattern baked once with `are --aot-compile` (not timed), then timed
searches that load it, run with `--compiled-only` so a run that failed
to bind would exit 2 instead of being timed on the interpreter.
Before timing, each row checked that the bake exits 0, that the AOT
output is byte-identical to `--plain`, and that `-c` counts equal
ripgrep's and grep's.

### Single file (`bench/grep_bench.rb`)

118 MB C-source corpus (`bench/corpus_big.txt`) for the first nine
rows; a 50 MB generated UTF-8 Japanese text for the `ja-` rows.  One
core (`taskset -c 2`), `-j 1` for are and ripgrep.  GNU grep has no
`\p{Han}` and rejects `[ァ-ン]` in C.UTF-8 (`Invalid collation
character`), so those two cells are empty.

| pattern | GNU grep | ripgrep | are | are AOT |
|---|---:|---:|---:|---:|
| `static` | 60.3 [57.4–61.1] | 26.6 [26.3–26.9] | **25.1 [24.9–25.2]** | 25.5 [24.7–35.7] |
| `specialized_dispatcher` | 24.0 [23.9–27.6] | **7.6 [7.6–7.7]** | 8.5 [8.5–8.6] | 8.6 [8.5–8.9] |
| `^static` | 52.0 [50.8–52.6] | **24.1 [23.9–26.6]** | 53.1 [52.9–58.5] | 52.0 [51.7–53.1] |
| `-i VALUE` | 73.0 [72.2–73.3] | **39.9 [39.6–40.8]** | 58.5 [58.0–64.4] | 51.3 [50.3–52.2] |
| `static\|extern\|inline` | 142.7 [141.6–145.7] | **41.8 [41.8–42.4]** | 235.1 [234.6–243.3] | 112.9 [111.5–113.1] |
| 12-literal alternation | 201.9 [200.9–205.1] | **105.0 [104.6–111.9]** | 302.3 [300.9–305.1] | 295.6 [294.3–302.0] |
| `[0-9]{4,}` | 61.2 [61.0–66.3] | **35.5 [35.3–35.8]** | 224.1 [223.7–233.6] | 102.2 [101.8–108.4] |
| `[a-z_]+_[a-z]+\(` | 1402.9 [1394.5–1419.1] | **159.9 [158.3–161.4]** | 840.2 [835.0–849.4] | 460.7 [459.2–470.6] |
| `-c static` | 47.3 [47.1–50.7] | 13.6 [13.5–13.7] | 10.1 [10.1–10.2] | **9.8 [9.6–10.2]** |
| ja `資料` | 93.2 [90.6–96.2] | **35.4 [35.2–38.0]** | 37.0 [36.5–43.4] | 37.7 [37.2–39.7] |
| ja `会議\|資料\|確認` | 212.2 [211.6–218.1] | **82.0 [81.8–88.0]** | 106.0 [105.0–110.7] | 83.9 [83.2–93.6] |
| ja `[ァ-ン]+` | – | 54.5 [54.2–58.7] | 57.9 [57.4–64.6] | **52.0 [51.6–54.5]** |
| ja `\p{Han}+` | – | **103.0 [101.7–109.2]** | 128.8 [125.3–134.1] | 126.5 [125.8–130.5] |
| ja `-i ａｂｃ` | 107.0 [105.8–112.5] | **44.4 [44.2–46.6]** | 53.8 [52.9–56.4] | 48.1 [47.6–50.8] |

Row by row:

- **are is fastest** on `static` (25.1 vs ripgrep 26.6), `-c static`
  (9.8 vs 13.6) and ja `[ァ-ン]+` (AOT 52.0 vs 54.5).  The ranges of
  `static` and ja `[ァ-ン]+` are close to ripgrep's (within ~2 ms).
- **About even with ripgrep** (ranges overlap): ja `会議|資料|確認`
  (AOT 83.9 vs 82.0).  Within ~1–2 ms but behind:
  `specialized_dispatcher`, ja `資料`.
- **ripgrep is faster** on the other rows: `^static` (2.2×),
  `-i VALUE` (1.3× over AOT), `static|extern|inline` (2.7×),
  12-literal (2.8×), `[0-9]{4,}` (2.9×), `[a-z_]+_[a-z]+\(` (2.9×),
  ja `\p{Han}+` (1.2×), ja `-i ａｂｃ` (1.1×).
- **GNU grep beats are** on the 12-literal alternation (202 vs 296)
  and `[0-9]{4,}` (61 vs 102); are beats GNU grep on every other row.

What AOT changes (`are` → `are AOT`, same table): 2.1× on
`static|extern|inline`, 2.2× on `[0-9]{4,}`, 1.8× on
`[a-z_]+_[a-z]+\(`, 1.26× on ja `会議|資料|確認`, 1.14× on `-i VALUE`;
nothing on the literal rows, `^static` and the 12-literal alternation
(those already run one engine routine: the SIMD literal scan, or the
Aho-Corasick prefilter in C, which AOT does not touch).  Loading the
baked code costs ≤ 1 ms per run (`static`: 25.1 vs 25.5 median;
`specialized_dispatcher`: 8.5 vs 8.6).

Before 2026-12-18 the AOT path was `are --aot`, which re-ran the bake
step on every run (it rewrote the SD sources and ran `make` on
`code_store/`, which `strace` shows as `sh`/`make`/`cc` processes):
≈ 30–40 ms per run on a 5 MB file where the search itself took 4 ms.
The old table's "AOT cached" column therefore carried that cost; the
common CLI's default auto-load does not run `make`.

Why ripgrep is ahead where it is — what we know and what is a guess:

- The 12-literal alternation: AOT gives nothing here (302 → 296), so
  the time is in the Aho-Corasick scan written in C, not in the
  specialised code.  ripgrep uses Teddy (SIMD multi-literal search) for
  small literal sets — that ripgrep's design does this is from its
  documentation, not measured here.
- `^static`: are takes twice its `static` time (53 vs 25) while ripgrep
  takes the same (24 vs 27).  Our guess: are does not start the anchored
  search from the literal's SIMD scan.  Not checked with a profile.
- `[0-9]{4,}`, `[a-z_]+_[a-z]+\(`, `static|extern|inline`, `-i`: ripgrep's
  engine is a lazy DFA with literal prefilters (documented design); ours
  is a backtracking engine.  AOT halves the gap but does not change the
  algorithm.  The size of each part is not measured.

### Shift_JIS / EUC-JP files (`--encoding`)

Measured 2026-12-18 on sp4 the same way (are at 4d50e2daf, 11 runs,
median [min–max] ms, one core).  The 50 MB Japanese text above,
converted with `iconv` to Shift_JIS and to EUC-JP (34 MB each).  are
runs with `--encoding=sjis` / `--encoding=euc-jp` and the pattern in
UTF-8; ripgrep with `-E sjis` / `-E euc-jp` (it decodes the file to
UTF-8 and searches that); GNU grep with the pattern converted and
`LC_ALL=ja_JP.SJIS` / `ja_JP.EUC-JP` (locales built with `localedef`
into a private `LOCPATH`; sp4 has no Japanese locale installed).
GNU grep -E has no `\p{Han}`.  Every row's `-c` count was equal for
are, ripgrep and GNU grep, and the AOT output equal to `--plain`.

| pattern | GNU grep | ripgrep -E | are | are AOT |
|---|---:|---:|---:|---:|
| sjis `資料` | 123.3 [122.6–124.2] | 74.9 [74.2–77.3] | **64.7 [64.3–65.5]** | 77.1 [76.7–82.9] |
| sjis `会議\|資料\|確認` | 263.9 [262.0–269.0] | 121.5 [119.9–126.6] | 102.7 [100.5–106.8] | **92.8 [92.0–100.8]** |
| sjis `[ァ-ン]+` | 691.1 [685.5–708.7] | 95.3 [94.9–96.2] | **71.6 [70.8–83.1]** | 78.7 [78.3–81.8] |
| sjis `\p{Han}+` | – | 143.5 [140.8–149.1] | 103.1 [102.5–111.7] | **98.5 [97.8–113.3]** |
| sjis `-i ａｂｃ` | 151.9 [149.4–156.1] | 84.9 [84.3–87.2] | **69.5 [69.3–75.4]** | 83.4 [82.9–84.9] |
| euc `資料` | 118.7 [117.0–123.9] | 69.0 [68.6–71.5] | 66.9 [66.4–69.2] | **59.5 [59.0–65.5]** |
| euc `会議\|資料\|確認` | 249.5 [248.2–253.1] | 117.6 [116.4–124.0] | 101.6 [100.5–112.8] | **89.3 [87.7–99.8]** |
| euc `[ァ-ン]+` | 706.3 [701.9–731.4] | 89.7 [88.9–92.2] | 70.1 [69.5–71.8] | **65.1 [64.5–66.7]** |
| euc `\p{Han}+` | – | 138.8 [136.8–145.1] | 103.6 [102.5–108.7] | **96.3 [95.7–101.4]** |
| euc `-i ａｂｃ` | 147.9 [147.0–150.9] | 79.8 [79.3–80.3] | 71.7 [70.4–77.2] | **65.0 [64.7–66.5]** |

are (the better of its two columns) is the fastest on all ten rows:
1.2–1.5× ahead of ripgrep and 1.9–10.9× ahead of GNU grep.  ripgrep
pays for decoding the whole file to UTF-8 first; that is from its
documentation, and the size of that part was not measured.  Under
EUC-JP, AOT helps every row (1.08–1.14×).  Under Shift_JIS it is slower than
the interpreter on three rows (`資料` 64.7 → 77.1, `[ァ-ン]+` 71.6 →
78.7, `-i ａｂｃ` 69.5 → 83.4); why is not known yet.

### Tree walk (`bench/tree_bench.rb`)

`-c -t c`, `-j 4` for are; ripgrep with its default thread count
(sp4 has 16 CPUs, so ripgrep may use more threads than are's 4); GNU
grep `-r --include`.  `/usr/include` on sp4, and the astro repository at
e7ac1487e (tracked files only).  The outputs of the tree rows were
not compared between tools.

| pattern | tree | are -j4 | are AOT -j4 | ripgrep | grep -r |
|---|---|---:|---:|---:|---:|
| `CONFIG` | /usr/include | 15.0 [14.6–164.9] | 15.0 [14.1–16.4] | **8.8 [8.7–9.8]** | 30.8 [30.5–31.8] |
| `PROT_READ\|PROT_WRITE\|MAP_PRIVATE` | /usr/include | 13.7 [13.1–14.3] | 14.0 [13.6–15.1] | **8.9 [7.7–9.9]** | 37.8 [36.7–38.7] |
| 12-literal alternation | /usr/include | 25.7 [25.3–26.0] | 15.6 [15.3–16.5] | **9.4 [8.5–12.3]** | 55.3 [55.1–56.2] |
| `verbose_mark` | astro repo | 7.5 [7.3–8.1] | 7.7 [7.5–8.2] | **6.6 [5.8–7.8]** | 15.2 [14.5–15.6] |

ripgrep is fastest on all four rows (1.1–1.7× over the better are
column); are beats `grep -r` on all four (2–3.5×).  AOT helps the
12-literal row in the tree (25.7 → 15.6) although it did not in the
single file; why is not known.  One `CONFIG` run took 165 ms (an
outlier in 11; the median is 15.0).

## Why use `are` over `rg` or `ag`?

Honest version (2026-12-18 numbers above): on a single file `are`
is ahead of ripgrep only on a plain literal, `-c` of a literal and
one Japanese class, and within ~2 ms on a few literal rows; ripgrep
is 1.1–2.9× ahead on the rest.  On the tree walks ripgrep is
1.1–1.7× ahead on every row.  For ad-hoc searching, `rg` is still
the better default.

Where `are` is the right tool:

1. **Ruby/Onigmo regex semantics out of the box.**  `rg -P` enables
   PCRE2 (close but not identical to Onigmo); `are` is byte-for-byte
   the same `Regexp` engine semantics you get in Ruby.  Look-behind,
   named captures, conditional groups, subroutine calls, set
   operations on character classes, and Onigmo MatchCache for ReDoS
   mitigation on the eligible pattern subset — all on by default,
   no flag needed.  See the *ReDoS-safe by default* row in the
   feature table above for the cache-ineligible constructs.
2. **AOT pattern specialisation.**  `--aot-compile` writes per-pattern
   specialised C to `code_store/` and links it back in; later
   searches load it (or `--build` links it into an executable).  For a
   pattern you grep with hundreds of times (CI scripts, editor
   integration), the per-invocation match loop becomes a tight,
   pattern-shape-aware basic block.  Nobody else in the grep family
   does this.
3. **Embeddable.**  `astrogre` exposes a stable C ABI and a Ruby C
   extension (`require "astrogre"`), so the same engine that powers
   `are` can be dropped into Logstash-style pipelines, editor
   tooling, or app-level validators without a separate compile.

What we have NOT done yet (and where `rg` will keep winning until we
do):

- **Multi-pattern Aho-Corasick / Teddy literal prefilter** for
  arbitrary positions in the pattern (we have AC for leading
  alts only).  Belongs in the astrogre engine, not in `are`.
- **Parallel directory walking.**  Single-threaded producer
  today; rg uses `rayon` to parallelise the dir walk too.

## Roadmap

In rough order of expected impact:

1. **Multi-pattern anchor in the astrogre engine** — extract
   necessary literals from the compiled IRE, build an
   Aho-Corasick / Teddy scanner, replace the single-literal
   `memmem` prefilter.  Lives in `astrogre/`, not here.
2. **`.gitignore` polish** — global `core.excludesFile`,
   `.git/info/exclude`, mid-path double-star.  v1 covers the 95%
   case; these are the long tail.
3. **Smart-case** (`-S`): if the pattern has no uppercase, behave as
   `-i`; else case-sensitive.  Trivial.
4. **`--files`** — list every file `are` would otherwise search.
   Useful for piping to other tools and for debugging the walker.
5. **JSON output** (`--json`) — for editor integration / piping into
   `jq`.  Mirrors `rg --json`.
6. **Adaptive `-j`** — drop worker count on small input where
   thread setup outweighs the parallelism win, raise on large.
7. **Parallel directory walking** — currently the producer is
   single-threaded.  On NVMe storage with cold cache this can be
   IO-bound; spreading dir reads across workers helps.

The astrogre engine roadmap is in [`../docs/todo.md`](../docs/todo.md).

## See also

- Parent engine and library docs: [`../README.md`](../README.md),
  [`../docs/done.md`](../docs/done.md), [`../docs/todo.md`](../docs/todo.md).
- Ripgrep design notes:
  https://blog.burntsushi.net/ripgrep/ — required reading if you
  want to understand where the throughput targets come from.
