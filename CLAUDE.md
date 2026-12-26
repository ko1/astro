# ASTro Project

ASTro (AST-based Reusable Optimization Framework) は、AST を辿るインタプリタの部分評価により高速化を実現する言語実装フレームワーク。

## プロジェクト概要

詳細は `docs/idea.md` を参照。`docs/usage.md` は ASTroGen + runtime ライブラリの利用ガイド。

## リポジトリ構成

- `lib/astrogen.rb` — ASTroGen コア（`node.def` からインタプリタ・部分評価器・ハッシュ等の C コードを自動生成）
- `runtime/` — 全サンプル共通の C ランタイム
  - `astro_node.c` — `#include` 形式の共通ヘルパ (`HASH`, `DUMP`, ハッシュ関数群、`alloc_dispatcher_name`)
  - `astro_code_store.{h,c}` — AOT/PG コードストア API (`astro_cs_init` / `astro_cs_compile` / `astro_cs_build` / `astro_cs_load` / `astro_cs_reload`)
  - `precise_gc/` — precise GC framework（15 backend を `make GC=<name>` で切替。使うのは baruby_precise・ascheme_precise・koruby。設計 `docs/gc_design.md`、backend 一覧 `docs/gc_runtime.md`）
- `sample/` — 各種言語実装サンプル (全 29 個)
  - 教育用: `calc` (6 ノード電卓), `abc` (POSIX/GNU `bc` 互換 任意精度電卓, GMP 仮数+scale / libgc, `bc` との差分テスト 5,500+)
  - Ruby 系 (6): `naruby` (Ruby サブセット, JIT 対応), `baruby` (naruby fork + Array/String + libgc, **統一 GC testbed**), `baruby_precise` (baruby fork、precise rooting + **runtime/precise_gc の 15 種類の GC backend を build-time switch** できる GC algorithm 比較 testbed), `abruby` (Ruby サブセット, CRuby C 拡張), `koruby` (**主力**、2026-12-05 までの名前は koruby_precise: slots ABI で一から作った Ruby (v2) + precise rooting/moving GC。CRuby drop-in が目標で、optcarrot を checksum 一致で実行。AOT / PGO と YJIT・ZJIT の勝ち負けはベンチ次第（2026-12-26 の sp4: ruby-bench で PGO が ZJIT より速い本 47 / 74、railsbench は PGO 732 ms 対 ZJIT 688 ms で負け、数値の本は garuby --jit に blocks 以外で負け）。rubyspec は実 mspec で 32,931 例が通る・失敗 46・エラー 16（2026-12-26）。現状と課題は `sample/koruby/docs/status.md`。wasm32-wasip1 対応（--build で全埋め込み AOT .wasm + ブラウザ demo）は 12/07 に一度直したが、12/18 の naraku の取り込み以降 build は通らない見込み（未確認）。GC・frame・slots の現行の設計は `sample/koruby/docs/gc_frame_slots.md`), `cokoruby` (2026-12-05 開始、2026-12-22 に coruby から改名、2026-12-07 に master へ merge: koruby を変換スクリプト + 手直し（m3/hand.patch）で保守的 GC にしたもの。正確な GC と比べるのが目的。interp・AOT とも動き、make test で koruby に無い失敗は 3 行（fiber_gc_suspended は保守的 GC として想定どおり、alias の警告位置 2 行）。koruby を変えたら変換し直す（m3/sync_*.sh）。記録は ~/ruby/src/trials/2026-12-05-coruby/README.md。旧 koruby (libgc) は `sample/cokoruby/backup/koruby/` に退避)
  - その他動的言語 (4): `luastro` (Lua サブセット), `pystro` (Python 3 サブセット, GMP bignum + class + try/except), `jstro` (JavaScript, hidden class IC), `anlox` ([Lox](https://craftinginterpreters.com/) = Crafting Interpreters の題材言語: 動的型 + クロージャ + 単一継承クラス/this/super, パース時 resolver で local を (depth,slot) 解決, `// expect:` 自己完結テスト。An\* = "ASTro Nutshell" 題材言語シリーズ)
  - 関数型 / OO (6): `ascheme` (Scheme), `ascheme_precise` (ascheme fork、libgc → precise GC framework 移行版・15 GC backend), `astocaml` (OCaml サブセット), `asml` (Standard ML サブセット, **HM 型推論完備** + 型駆動の dispatcher 特殊化), `ancaml` ([MinCaml](https://esumii.github.io/min-caml/) = 単相 ML サブセット: 単相 HM 型推論 + de Bruijn フレーム + TCO, `ocaml` との差分テスト。An\* = "ASTro Nutshell" 題材言語シリーズ), `asom` (SOM)
  - 静的型 (3): `pascalast` (Pascal サブセット), `castro` (C サブセット), `anpy` (ChocoPy = 静的型付き Python 3.6 サブセット: 型検査器 + 単一継承クラス + クロージャ, libgc, `python3` との差分テスト)
  - スタックマシン (1): `aforth` (Forth サブセット、 全 word が AST NODE)
  - データ処理 (2): `astr` (R サブセット, libgc + tagged VALUE + numeric/string/list), `arawk` (POSIX awk サブセット, regex 除く、 ベンチごとの比較は README、 astrogre との AST interpreter 統合実験 (Phase 2) を予定)
  - DSL / 非ソース (5): `wastro` (Wasm), `astrogre` (Ruby/Onigmo 互換 regex エンジン + `are` という grep CLI), `nuq` (jq クローン: JSON フィルタ言語 + 70+ builtin), `arjsv` (JSON Schema draft-07 validator, CRuby C 拡張, `json_schemer` 互換 API), `arcel` (CEL 互換 predicate DSL: standalone CLI, cel-go/cel-cpp の dropin 代替を狙う。conformance 100% / 808-808 で cel-go の 89.7% を上回る、ベンチごとの比較は README, realistic K8s admission policy で cel-cpp 比 22.4× = 52 ns/op)
- `docs/`
  - `idea.md` — 設計思想 (ASTro の核心アイデアのみ。各論は `idea_*.md` に分割: astrogen / code_store / jit / evaluation / variadic / future。idea.md 末尾のドキュメントマップ参照)
  - `usage.md` — ASTroGen + runtime の利用ガイド (新サンプルを書くとき読む)
  - `perf.md` — クロスサンプル性能向上知見集
  - `code_store_quirks.md` — Code Store 利用時の罠メモ (dlopen キャッシュ等)
  - 論文 PDF (VMIL2025, PPL2026)

## 各サンプルの doc

サンプルが固有の done/todo/perf/runtime ドキュメントを持つ場合は `sample/<lang>/docs/` に置く (例: `sample/astrogre/docs/perf.md`、`sample/castro/docs/perf.md`)。クロスサンプルの知見は root の `docs/perf.md` から参照する。
