# koruby

> 2026-12-05 に koruby_precise から改名した。旧 koruby（libgc の版）は `sample/cokoruby/backup/koruby/` に退避した。

**ASTro**（AST を辿るインタプリタの部分評価で速くするフレームワーク）の上に作った Ruby 処理系。
**precise rooting + moving/copy GC**。目標は CRuby の drop-in で、CRuby の rubygems・bundler・stdlib を
そのまま読み、**Rails 8.1 のアプリと ruby-bench の 79 本（railsbench・lobsters・optcarrot ほか）が動く**。

> v1（2026-06 以前）は slots ABI で全面的に作り直した（v2）。設計は [docs/v2_design.md](./docs/v2_design.md)、
> CLI / AOT / gate の仕様は [docs/v2_spec.md](./docs/v2_spec.md)、いまの状況の一覧は [docs/status.html](./docs/status.html)。

## 実行モデル

同じ AST を 2 通りに実行できる（ASTro の核心）:

- **インタプリタ**（tree-walk、`--plain`）— コード生成なしの共通エンジン。
- **AOT**（`--aot-compile` / `--pg-compile` で焼く → 以後の実行で使う）— 各ノードを部分評価して特殊化した
  ディスパッチャ（SD）を C で吐き、`code_store/all.so` として dlopen する。prelude（Ruby で書いた組み込み）は
  `preload_store/` に 1 度だけ焼いて全プログラムで共有する。
  本体を SD に結ぶ時点は `KORUBY_BIND` で選ぶ（2026-12-09）:
  - `eager`: 起動時・ロード時に全部の本体の H を計算して `SD_<H>` を引く。
  - `lazy`（既定、2026-12-09 から。sp4 で rails の読み込み −2.9%・1 リクエスト −3.3%、定常は差なし）: 起動時・ロード時は D を付けて（top の H が本体の D を含み、top はすぐ結ぶので）、本体の dispatcher に
    初回だけの関数（main.c `korb_bind_first_dispatch`）を入れる。初回の呼び出しで H を計算し、`SD_<H>` を引いて
    差し替え、そのまま呼ぶ（引けなければ元の dispatcher）。inline cache は呼ぶたびに `body->head.dispatcher` を読むので
    flush しない。`--plain` では効かない。
  - `ASTRO_AOT_STRICT` は、eager では起動時に「どの本体も結べなかった」で 3。lazy では終了時に「top と、実行された
    本体のどれも結べなかった」で 3（実行されない本体は数えない）。
  - `--compiled-only` の毒は、eager では起動時に結べなかった本体に入れる。lazy では初回の実行で結べなかったときに入れ、
    そのまま呼ぶので、意味（結べない本体が実行されたら exit 7）は同じ。
  - `KORUBY_PROFILE_VERBOSE=1` または `--astro-verbose` で lazy の件数（結べた・結べなかった）を終了時に、
    `KORUBY_BIND_TRACE=<file>` で結んだ本体ごとの `H 結べたか` を出す（eager と lazy の突き合わせ用）。
- **WASI**（wasm32-wasip1）: インタプリタと、AOT を全部埋め込んだ単体 .wasm（[wasi/README.md](./wasi/README.md)）。
  ※ 2026-10-09 の `<execinfo.h>` の include で WASI ビルドが止まっていたが、[docs/done.md](./docs/done.md) の記録では
  11/22 に直した（execinfo は `KORB_WASI` で外れていた。止めていたのは prelude_ast.so の関数の欠け）。いまの master で
  WASI ビルドが通るかは、この README の更新（2026-12-06）では確かめていない。

GC は **precise moving GC**（世代別のコピー GC `GC=copy_gen` が既定。2026-11-04 から）。割り当ての多い経路は
`BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1`（64 回の割り当てごとに GC + 旧領域を mprotect）で検証している。
※ copy_gen の PURGE は 2026-12-03 の e7052aee7 から効く。11/04〜12/03 の copy_gen では PURGE は印を立てるだけで、
STRESS だけだった（[docs/todo.md](./docs/todo.md) の先頭の P1 項目）。

## 何が動くか（行ごとに日付を書く。2026-12-26 に互換性と性能の数を取り直した。下の表の行は 12/03 のまま）

12/03 の回は koruby master `37eb5ab59`（12/02 19:00 UTC の master）で、手元と sp4 で取り直したもの。
出典は [docs/status.html](./docs/status.html)（2026-12-03 13:33 JST の版）と `~/ruby/src/trials/2026-12-02-koruby-status-v80/README.md`。

| 対象 | 状況 |
|---|---|
| Rails 8.1 | `rails new` / `bundle install` / scaffold / `db:migrate` / ActiveRecord（sqlite3）/ 画面・JSON・開発時のエラー画面が CRuby と同じ（2026-09-29。この手順はその後取り直していない）。ruby-bench の railsbench（Rails 8.1 + sqlite3）は interp・AOT・PGO・PGO1000 とも走る（2026-12-03、37eb5ab59、sp4 の回 100） |
| ruby-bench（Shopify/ruby-bench の既定 79 本） | 79 本すべてが koruby のインタプリタで走る（2026-12-03、回 100）。AOT / PGO は 4 本（addressable-equality・addressable-normalize・mail・rubocop）を焼かない（焼きが 3600 s で終わらない）。rubyboy は焼きの make が失敗する（回 98〜100、原因未調査）。性能は下の表 |
| gem のテストスイート | 1,046 gem・20,938 ファイルを CRuby と結果比較。例が走ったファイル 19,866 のうち 19,811 が一致、例が走った 1,033 gem のうち 993 は全ファイル一致（gem ごとの行の日付は 2026-10-28。[docs/status.html](./docs/status.html) の gem 表の合計）。回帰検査（4,908 ファイル）は 4,880 一致（2026-12-03、37eb5ab59。食い違い 28 の多くは koruby 側の環境が 12/02 の CRuby に追いついていないため、と status.html） |
| C 拡張 | CRuby の C API の互換層（builtins/cext.c）。`gem install` が mkmf で拡張を `.kompat.so` にビルドする（拡張のソースは無改造）。nokogiri・sqlite3・puma・json・bigdecimal・psych・msgpack・bcrypt・nio4r・openssl・digest ほか。ビルドできない拡張は抜いて入れ、koruby の `lib/ruby/` が代わりに立つ。CRuby の test/openssl 35 / 35 ファイル・test/digest 3 / 3 ファイルが CRuby と同じ要約、C API の試験 222 ケースが CRuby と出力一致（2026-12-03、37eb5ab59） |
| CRuby の test/rubygems | 163 ファイル・3,665 テストで失敗 + エラー 16（CRuby 自身は 15）。11/04 の 15（CRuby 14）から増えた 1 は test_require（Warning#warn を再定義したときの扱い、退行、todo）（2026-12-03、37eb5ab59）。`tools/cruby_tests.sh rubygems` |
| gem / bundle コマンド | `root/bin/gem`・`bundle`・`rake` ほか（shebang は koruby）。rubygems.org からの `gem install` も動く（2026-10 の記載。12 月の回では取り直していない） |
| optcarrot / DOOM | NES エミュレータ optcarrot は checksum 59662 が 7 構成 × 5 回の 35 回とも一致（2026-12-03、sp4）。純 Ruby の DOOM（60 フレーム）は画素の checksum が interp・AOT とも CRuby と一致（2026-12-03、37eb5ab59） |

## 互換性の数字

2026-12-26、koruby の木 841d04363（todo team 102 の全体テストの new。master 1d8c8dd13 と tree が同じ）を sp3 で取った
（2026-12-26 03:17〜07:31 JST）。比べる CRuby は `~/ruby/install/master` = ruby 4.1.0dev fc64ea34e8。
出典は `~/ruby/src/trials/2026-12-25-koruby-todo-team102/logs/`（ab_sp3・ab_sp3_back）と
`~/ruby/src/trials/2026-12-26-koruby-status/README.md` の「互換性」。現状と課題のまとめは [docs/status.md](./docs/status.md)。

| 指標 | 値 | 計測 |
|---|---|---|
| ruby/spec（core / language / library、3,765 ファイル） | **32,931 例が通る**、失敗 46・エラー 16（12/03 は 32,869 / 32,954 例） | `make rubyspec`（本物の mspec、`tools/spec_sweep/sweep.rb`） |
| 手書きの回帰テスト（rubyharness の t/hand・t/cov・t/syntax） | PASS 951,755 行・FAIL 10,199 行（hand 9,586・cov 613・syntax 0）、CRASH 0・WHOLE_CRASH 1（huge_alloc_team23）・TIMEOUT 8 | `make test`（sp3、並列 12） |
| 同じ make test を GC 負荷で（STRESS 64 + PURGE + HW_CHECK） | FAIL 10,185、CRASH 0・WHOLE_CRASH 2・TIMEOUT 10。major を毎回にしても CRASH 0 | `make test STRESS=1` |
| CRuby の bootstraptest | 1,880 / 1,901（CRuby 1,901）。Ractor の 2 ファイルと RubyVM に触るテストは外す | team 96 の `btest_run.sh` |
| C API の試験 | 222 ケース、CRuby との差 0（STRESS でも 0） | `make cext-test` |
| AOT の checksum | doom・rubykon・ruby-json・optcarrot（59662）が CRuby と同じ | 全体テストの BACK の段 |
| gem のテストの回帰検査 | 4,880 / 4,908 ファイル（2026-12-03、37eb5ab59。その後は取り直していない） | `trials/2026-09-19-gem-dropin/run_rspec_batch.sh` |
| CRuby の test/ruby・test/rubygems | 2026-12-03 の値（失敗 + エラー 401 / 6,951、16 / 3,665）から取り直していない | `tools/cruby_tests.sh` |

- make test の FAIL 行は 12/03 の「CRuby と違う行 45,772」と数え方が違う（今は PASS / FAIL の行を数える）。12/23 の 7,224 から増えたのは、
  主に rubyharness に後から足された試験（garuby_*_1225 ほか）の分で、同じ rubyharness・同じ CRuby の base（751d906e4）は 10,340。
- 経過は `~/ruby/src/trials/2026-10-15-koruby-rubyspec/README.md` と [docs/rubyspec.md](./docs/rubyspec.md)。

## 性能

2026-12-26 07:35〜14:44 JST、koruby master **1d8c8dd13**、専用機 sp4（Ryzen 9 8945HS）を `bench-lease` で専有して取った。
比べる CRuby / YJIT / ZJIT は ruby 4.1.0dev **fc64ea34e8**（`~/ruby/install/master`、手元・sp3・sp4 で同じ版）。garuby は `garuby-8772c90`（版は確かめていない）。
本ごとの表の全部は `~/ruby/src/trials/2026-12-26-koruby-status/logs/perf/tables.md`、要点と課題は [docs/status.md](./docs/status.md)。
**ベンチの集まりの平均は出さない。** 列の意味: interp = `--plain`、AOT = `--aot-compile` で焼いた code store で走らせる、
PGO = `KORUBY_PROFILE` で集めて `--pg-compile` で焼いた code store で走らせる（手順は [docs/pgo.md](./docs/pgo.md)）。焼きの時間は含まない。

PIN の後に入った変更: yield の手 1（7e366d4f4）。sp4 の PGO で yield 定常 2.657 → 2.167 s、blocks・optcarrot は差が見えない。下の表には入っていない。

### 数値・block の 6 本（定常 = N 倍の版 − empty の wall s、n=5 の中央値）

| 本 | CRuby | YJIT | ZJIT | garuby --jit | koruby interp | koruby AOT | koruby PGO |
|---|---:|---:|---:|---:|---:|---:|---:|
| mandelbrot | 15.281 | 4.114 | 4.012 | 0.306 | 8.685 | 3.811 | 2.502 |
| inline_arith | 13.042 | 3.195 | 3.146 | 0.280 | 9.512 | 3.148 | 2.297 |
| nbody | 8.603 | 1.890 | 1.781 | 0.557 | 6.263 | 2.411 | 1.654 |
| yield | 19.723 | 1.688 | 1.244 | 0.455 | 11.264 | 2.556 | 2.556 |
| loop | 21.138 | 21.459 | 21.317 | 0.781 | 29.659 | 1.764 | 1.763 |
| blocks | 3.579 | 1.491 | 1.468 | 0.589 | 1.107 | 0.495 | 0.497 |

koruby PGO は yield 以外の 5 本で YJIT・ZJIT より速い。garuby `--jit` に勝つのは blocks だけ。

### optcarrot・railsbench

| | CRuby | YJIT | ZJIT | garuby --jit | koruby interp | koruby AOT | koruby PGO |
|---|---:|---:|---:|---:|---:|---:|---:|
| optcarrot 180 フレーム（fps、checksum 59662 は全走行で同じ） | 59.6 | 309.9 | 344.1 | 822.6 | 81.1 | 384.1 | 481.1 |
| railsbench（1 反復 ms、4 round の中央値） | 1187.2 | 656.1 | 688.3 | — | 1073.8 | 810.9 | 732.1 |

optcarrot の koruby AOT・PGO は YJIT・ZJIT より速い。railsbench の PGO は ZJIT より 4 round とも 37〜49 ms 遅く、YJIT にも負け。

### ruby-bench（Shopify/ruby-bench の 79 本）

- koruby AOT が YJIT より速い本 44 / 73、PGO が YJIT より速い本 53 / 74、AOT が ZJIT より速い本 36 / 73、PGO が ZJIT より速い本 47 / 74、
  interp が CRuby より速い本 64 / 78。本の名前と比は tables.md の (d4)。
- 値の無いもの: addressable-equality・addressable-normalize・mail・rubocop の AOT / PGO（焼かない）、rubyboy の AOT（焼きが失敗）。

### メモリ（最大 RSS）と起動

- railsbench: CRuby 92・YJIT 119・ZJIT 105・koruby interp 261・AOT 333・PGO 335 MiB（反復 22。11 回との差はどれも 0.3 MiB / 反復以下）。
- 空の script: CRuby 21 ms・17 MiB、koruby interp 31 ms・36 MiB、AOT / PGO 38〜39 ms・38 MiB（どちらも rubygems を読む条件）。
  内訳と課題は [docs/status.md](./docs/status.md) の「起動」。

### その他

- rubyharness の bench 53 本・操作ごとの単価・JSON・C 拡張の呼び出しの比較は 2026-12-03 の値（[docs/status.html](./docs/status.html)）から取り直していない。
- microbench の過去の経過は [docs/perf.md](./docs/perf.md)、最適化の採否は [docs/optimizations.md](./docs/optimizations.md)。
- **計測前に対象ディレクトリの `code_store` を消すこと。** 古い store を新しい binary で読むと SEGV か compile-miss になる。

## 範囲外・制限

- **TracePoint**: ベストエフォート（`:line` / `:call` / `:return` / `:b_call` / `:class` / `:raise` / `:script_compiled` ほか）。
  無効時に実行される命令は増えない。AOT の実行中のフレームと `:c_call` / `:c_return` には効かない。rubyspec の数には入れない。
- **並列実行しない**: Thread は green thread（1 本のネイティブスレッドの上で切り替える）。Ractor は API だけで逐次実行。
- RubyVM::InstructionSequence / AbstractSyntaxTree、Fiber scheduler、Process / fork を介する spec は範囲外。
- 一覧は [docs/todo.md](./docs/todo.md) の「§0 範囲外」。

## ビルド・テスト・ベンチ

```sh
make                       # koruby を直接ビルド（GC=copy_gen が既定）
                           # prism は CRuby master と同じ版の submodule（初回に生成・build。docs/v2_spec.md §5.1）
make root                  # root/ を作る: CRuby（CRUBY=、既定 ~/ruby/install/master/bin/ruby）の stdlib・rubygems・
                           # default gem の spec と、bundled gem を koruby 自身の `gem install` で入れたもの。
                           # これがあると koruby は起動時に rubygems を読み（CRuby と同じ）、gem を名前で require できる。
                           # root/bin/gem・bundle・rake …（shebang は koruby）。
                           # C 拡張は mkmf で .kompat.so にビルド（ビルドできないものは拡張抜き）。`--user-install` は ~/.gem/koruby/<ver>。
                           # make test は root に依存する
make test                  # rubyharness 差分テスト（CRuby master と比べる。RUBY=~/ruby/install/master/bin/ruby を付ける。既知の差は ~/ruby/rubyharness/t/hand/KNOWN_FAIL.koruby）
                           #   CAT=<ファイル名の先頭> / STRESS=1 で絞り込み・GC stress
make test-gc               # make test を STRESS+PURGE の間隔ごと、続けて毎回 major で（GC の門番）
make rubyspec              # rubyspec の門番（本物の mspec、tools/spec_sweep/baseline.tsv とファイルごとに比べる）
make bench                 # 多モード bench（interp / aot+compile / aot+cached / cruby+yjit）
make optcarrot             # optcarrot をインタプリタで（--plain, FRAMES= 指定可）
make optcarrot-aot         # optcarrot を AOT で（bake → --compiled-only の fps）

SWEEP_TMP=/tmp/ksw ruby tools/spec_sweep/sweep.rb <jobs> <out.tsv> core language library
                                   # rubyspec（本物の mspec で 1 ファイルずつ。SWEEP_TMP は短いパス）
bash tools/cruby_tests.sh <dir> <outdir> [jobs]   # CRuby の test/<dir>（rubygems / ruby …）を koruby と CRuby で比べる
```

GC 健全性チェック: `BARUBY_GC_STRESS=1 BARUBY_GC_PURGE=1 ./koruby prog.rb`
（alloc 跨ぎの stale pointer を毎 alloc GC + mprotect で炙り出す）。

## ドキュメント

- **現状と今後の課題（2026-12-26）: [docs/status.md](./docs/status.md)**。最適化の採否: [docs/optimizations.md](./docs/optimizations.md)、試験: [docs/tests.md](./docs/tests.md)
- 設計: [docs/v2_design.md](./docs/v2_design.md) / block 設計 [docs/v2_blocks_design.md](./docs/v2_blocks_design.md)
- 仕様（CLI / AOT / スコープ / gate）: [docs/v2_spec.md](./docs/v2_spec.md)
- rubyspec 充足の記録: [docs/rubyspec.md](./docs/rubyspec.md)
- 性能改善の記録（成功・見送り両方）: [docs/perf.md](./docs/perf.md)
- GC・frame・slots（現行の設計、2026-11-26）: [docs/gc_frame_slots.md](./docs/gc_frame_slots.md)
- GC backend の比較（2026-06 の測定）: [docs/gc_comparison.md](./docs/gc_comparison.md)
- 実装済み機能の履歴: [docs/done.md](./docs/done.md) / 残作業: [docs/todo.md](./docs/todo.md)
- 上位フレームワーク: [../../docs/idea.md](../../docs/idea.md)（ASTro 設計思想）/
  [../../docs/usage.md](../../docs/usage.md)（新サンプルの書き方）
- テスト・ベンチ基盤: `~/ruby/rubyharness`（独立した repo、2026-11-26 から。Makefile の `RUBYHARNESS` で指す）
