# sample/astrogre/vendor/naraku — files taken from naraku, unmodified

- upstream: https://github.com/makenowjust/naraku (H.Fujinami; BSD, see LICENSE and COPYRIGHT)
- commit: `9dc7c68154225738105f9d376e8d8435270aaa8e`
- files: the list in `FILES` (the scheme layer: character lengths and heads of
  the 22 schemes, its byte tables, and the test cases).  Nothing of naraku's
  engine, parser or charset tables is taken.
- `SHA256SUMS` holds the hashes of the files after `patches/` (none today).

## How astrogre uses them

- `../../agre_scheme.h` includes `include/naraku/scheme.h` and wraps its inline
  functions (`nk_scheme_length_inline`, `nk_scheme_next_inline`).
- `src/encoding/scheme/{next,head,info}.c` are compiled as they are (they hold
  the byte tables, e.g. `nk_scheme_shift_jis_first_bytes`).
- `test/cases/*.txt` are read by `../../tools/gen_naraku_cases.rb` into the
  self-test of astrogre.

## Checking and updating

- `./check.sh` (also `make vendor-check`): fails if a file differs from
  `SHA256SUMS` or a file not in `FILES` is here.  No network.
- To update:
  1. pick a naraku commit;
  2. `./update.sh <commit>` (the only step that uses the network, via `gh api`;
     stops without changing anything if a patch in `patches/` no longer applies);
  3. read the diff, in particular the inline functions of `include/naraku/scheme.h`
     and the third-party terms in COPYRIGHT;
  4. regenerate the test cases and run `make vendor-check self-test test`
     and the SJIS / EUC fixtures in interp and AOT;
  5. commit, naming the naraku commit and why.
- Fixes to naraku go in `patches/NNNN-*.patch` (`patch -p1` from this directory),
  never as edits to the files here.
