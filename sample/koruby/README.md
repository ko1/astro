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

## 何が動くか（行ごとに日付を書く。最新の回は 2026-12-03）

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

2026-12-03、koruby `37eb5ab59`、手元で取った（12/03 07:48〜10:18 JST）。比較の基準は
ruby 4.1.0dev (2026-12-02T20:32:19Z HEAD df8409fedd)。出典は [docs/status.html](./docs/status.html) と
`~/ruby/src/trials/2026-12-02-koruby-status-v80/README.md`。

| 指標 | 値 | 計測 |
|---|---|---|
| ruby/spec（core / language / library、3,763 ファイル） | **32,869 / 32,954 例 = 99.74%**（失敗 42・エラー 43 は 23 ファイル）。command_line は 177 / 177 | 本物の mspec で 1 ファイルずつ（`tools/spec_sweep/sweep.rb`） |
| CRuby の test/ruby | 失敗 + エラー 401 / 6,951 テスト（数えた 129 ファイル。CRuby 自身は 11）。最後まで走らなかった 7 ファイル（bignum・memory_view・regexp・hash・set・struct・string）は数に入らない | `tools/cruby_tests.sh ruby` |
| CRuby の test/rubygems | 失敗 + エラー 16 / 3,665 テスト（CRuby 15） | `tools/cruby_tests.sh rubygems` |
| 手書きの回帰テスト（rubyharness/t の t/hand・t/cov・t/syntax、862,734 行） | CRuby と違う行 45,772、CRASH 0、TIMEOUT 4。既知の失敗の一覧（KNOWN_FAIL.koruby）に無い行は 1,433 で、11/30 の koruby（c64227956）でも行まで同じなので、基準の CRuby が 11/25 → 12/02 で動いた分と status.html は見ている | `make test`（並列 2、制限 15 s） |
| 同じ make test を GC 負荷で（`BARUBY_GC_STRESS=64 BARUBY_GC_PURGE=1`） | CRASH 0・WCRASH 0、違う行 45,817。この回の copy_gen では PURGE は効いていない（上の GC の注記） | `make test STRESS=1` |
| gem のテストの回帰検査 | 4,880 / 4,908 ファイルで例の数と失敗の数が CRuby と同じ | `trials/2026-09-19-gem-dropin/run_rspec_batch.sh` |

- rubyspec の前回（11/04、1db0bc4b）は 32,547 / 32,548 例（3,752 ファイル）。例が 406 増えたのは spec の木を 12/02 の CRuby master に
  上げたためで、失敗のある 23 ファイルのうち 22 は例が増えたファイルか新しいファイル（status.html。新しい例が落ちていると見ているが、
  例ごとには照合していない）。残りの 1 つは前回からの `Proc#binding` の 1 例（外側を読まないブロックの binding からメソッドの引数が
  見えない。直すとブロックを作るたびに +約 270 命令かかるので見送った、[docs/todo.md](./docs/todo.md)）。
- 10/17（20b36a9c）の README は「TracePoint の 76 例を除く」と書いていた。12/03 の数が TracePoint の例を除いているかは確かめていない。
- 手書きの回帰テストは 10/17 の「17,725 行すべて一致」（当時の rubyharness/t、1,220 ファイル）とはコーパスも数え方も違う
  （rubyharness は 2026-11-26 から別の repo `~/ruby/rubyharness`）。
- 経過は `~/ruby/src/trials/2026-10-15-koruby-rubyspec/README.md`（10/15 の 98.55% から）と [docs/rubyspec.md](./docs/rubyspec.md)。

## 性能

2026-12-03 07:49〜12:32 JST、koruby `37eb5ab59`、専用機 sp4 を `bench-lease` で専有して取った（ruby-bench の回 100）。
比較対象の CRuby / YJIT / ZJIT は **ruby 4.1.0dev (2026-12-02T22:04:02Z HEAD 9750d14a60)**（upstream の master を 12/03 に sp4 で
ビルド、`--enable-shared`。ビルド後 300 秒待ってから、koruby と同じ走行で取った）。出典は [docs/status.html](./docs/status.html) と
`~/ruby/src/trials/2026-12-02-koruby-status-v80/`（`logs/sp4/`・`logs/rb-table.tsv`・`logs/rb-v80-perbench.txt`）。

sp4 は Ryzen 9 8945HS（8 コア 16 スレッド）、Linux 7.0、performance governor、gcc 15.2（10 月の README の記載。12/03 の回の記録には
機械の構成が無く、確かめていない）。数字は CPU・コンパイラ・CRuby の版で大きく動くので、引用するときは比較対象も同じ環境で測り直すこと。

列の意味: interp = `--plain`（tree-walk）、AOT = `--aot-compile` で焼いてからの実行（焼きの時間は含まない）、
PGO = 焼く走行で見た地点・型のヒントを焼いた版（焼きも実行も `KORUBY_TYHINT=1 KORUBY_PGCOLD=1`）、
PGO1000 = さらに `KORUBY_PGCOLD_MIN=1000`。焼きは ccache なし。
（`KORUBY_TYHINT` / `KORUBY_PGCOLD` の経路は 2026-12-08 に P のファイルの経路へ置き換えて消した。今の PGO の手順は `docs/pgo.md`。
この表の PGO 列は古い経路で測ったもので、今のビルドでは同じ手順で再現できない。）

### optcarrot（NES エミュレータ、180 フレーム、各 5 回の中央値、checksum 59662 全回一致）

2026-12-03、koruby `37eb5ab59`（`~/ruby/src/trials/2026-12-02-koruby-status-v80/logs/sp4/01-fps-5runs.tsv`）。比は fps の比で、大きいほど速い:

| 実行系 | fps | 5 回の範囲 | 対 CRuby | 対 YJIT |
|---|---:|---|---:|---:|
| CRuby + ZJIT | 333.7 | 331.7–336.3 | 5.38× | 1.08× |
| **koruby PGO** | **321.4** | 318.9–323.1 | **5.18×** | **1.04×** |
| **koruby AOT** | **319.8** | 317.2–320.5 | **5.16×** | **1.04×** |
| CRuby + YJIT | 307.6 | 289.9–308.7（1 回目だけ 289.9） | 4.96× | 1.00× |
| koruby PGO1000 | 284.8 | 282.8–285.7 | 4.59× | 0.93× |
| koruby interp | 75.7 | 74.4–77.3 | 1.22× | 0.25× |
| CRuby（JIT なし） | 62.0 | 61.3–63.5 | 1.00× | 0.20× |

- AOT は先に焼いて（`--aot-compile`）から `--compiled-only` で測る。焼きの時間は含まない（AOT の焼きは 88.6 s、CPU 1,272 s）。
- ZJIT が koruby PGO より速い（PGO は ZJIT の 0.96 倍の fps）。前回（11/19、koruby 91531c570・CRuby b3e890bf95）は
  PGO 334.5・AOT 323.2・ZJIT 317.6・YJIT 295.7 fps で、koruby の AOT・PGO は 1〜4% 遅く、YJIT・ZJIT は 4〜5% 速くなった
  （理由は確かめていない、status.html）。
- 開始時の sp4 は温度 65 ℃・load 19（tsv の先頭行）。

### ruby-bench（Shopify/ruby-bench の回 100、各ベンチの 1 反復の時間 ms）

値は ruby-bench のハーネスが各ベンチで出す「後ろ 10 回の平均」（ベンチをまたいだ平均ではない）。小さいほど速い。
2026-12-03、koruby `37eb5ab59`、CRuby `9750d14a60`、7 モードを同じ走行で取った（`logs/rb-table.tsv`）。
比（AOT / YJIT・PGO / YJIT）は時間の比で、1 より小さければ koruby が YJIT より速い（`logs/rb-v80-perbench.txt` の 4 節と同じ値）。
PGO1000 の列と最大 RSS・焼き時間は [docs/status.html](./docs/status.html) の表にある。

| ベンチ | CRuby | YJIT | ZJIT | koruby interp | koruby AOT | koruby PGO | AOT / YJIT | PGO / YJIT | 注 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 30k_ifelse | 375 | 47 | 43 | 195 | 85 | 79 | 1.81 | 1.68 |  |
| 30k_methods | 282 | 28 | 10 | 106 | 43 | 44 | 1.54 | 1.57 |  |
| 30k_variables | 383 | 378 | 29 | 1782 | 19 | 19 | 0.05 | 0.05 |  |
| activerecord | 167 | 58 | 64 | 140 | 83 | 78 | 1.43 | 1.34 |  |
| addressable-equality | 409 | 243 | 221 | 359 | — | — | — | — | 焼かない（焼きが 3600 s で終わらない） |
| addressable-getters | 98 | 64 | 54 | 65 | 43 | 41 | 0.67 | 0.64 |  |
| addressable-join | 189 | 120 | 110 | 148 | 94 | 91 | 0.78 | 0.76 |  |
| addressable-merge | 101 | 56 | 42 | 77 | 45 | 43 | 0.80 | 0.77 |  |
| addressable-new | 46 | 29 | 19 | 32 | 19 | 18 | 0.66 | 0.62 |  |
| addressable-normalize | 229 | 140 | 124 | 200 | — | — | — | — | 焼かない（同上） |
| addressable-parse | 153 | 98 | 80 | 108 | 69 | 66 | 0.70 | 0.67 |  |
| addressable-setters | 93 | 53 | 42 | 69 | 44 | 42 | 0.83 | 0.79 |  |
| addressable-to-s | 98 | 64 | 54 | 65 | 43 | 42 | 0.67 | 0.66 |  |
| attr_accessor | 79 | 77 | 94 | 110 | 18 | 14 | 0.23 | 0.18 |  |
| binarytrees | 197 | 75 | 49 | 143 | 45 | 46 | 0.60 | 0.61 |  |
| block_methods | 1685 | 324 | 265 | 653 | 312 | 312 | 0.96 | 0.96 |  |
| blurhash | 246 | 77 | 73 | 156 | 80 | 68 | 1.04 | 0.88 |  |
| cfunc_itself | 48 | 15 | 9 | 40 | 7 | 4 | 0.47 | 0.27 |  |
| chunky-png | 492 | 192 | 186 | 331 | 117 | 119 | 0.61 | 0.62 |  |
| erubi | 109 | 75 | 74 | 85 | 85 | 63 | 1.13 | 0.84 |  |
| erubi-rails | 712 | 360 | 363 | 493 | 372 | 306 | 1.03 | 0.85 |  |
| etanni | 203 | 163 | 145 | 91 | 90 | 73 | 0.55 | 0.45 |  |
| fannkuchredux | 293 | 301 | 301 | 331 | 69 | 68 | 0.23 | 0.23 |  |
| fib | 143 | 16 | 16 | 124 | 16 | 17 | 1.00 | 1.06 |  |
| fluentd | 270 | 280 | 231 | 98 | 88 | 87 | 0.31 | 0.31 |  |
| gcbench | 1495 | 317 | 234 | 872 | 287 | 286 | 0.91 | 0.90 |  |
| getivar | 45 | 47 | 44 | 77 | 10 | 10 | 0.21 | 0.21 |  |
| getivar-module | 127 | 104 | 133 | 162 | 47 | 46 | 0.45 | 0.44 |  |
| grape | 506 | 220 | 234 | 488 | 313 | 300 | 1.42 | 1.36 |  |
| graphql | 40 | 15 | 15 | 34 | 18 | 16 | 1.20 | 1.07 |  |
| graphql-native | 154 | 121 | 128 | 177 | 167 | 165 | 1.38 | 1.36 |  |
| hexapdf | 1488 | 769 | 850 | 1241 | 768 | 756 | 1.00 | 0.98 |  |
| keyword_args | 143 | 19 | 9 | 56 | 11 | 11 | 0.58 | 0.58 |  |
| knucleotide | 20 | 21 | 22 | 19 | 16 | 20 | 0.76 | 0.95 |  |
| lee | 504 | 192 | 116 | 268 | 93 | 88 | 0.48 | 0.46 |  |
| liquid-c | 32 | 22 | 24 | 40 | 34 | 34 | 1.55 | 1.55 |  |
| liquid-compile | 28 | 18 | 21 | 23 | 16 | 16 | 0.89 | 0.89 |  |
| liquid-il | 214 | 77 | 71 | 199 | 87 | 85 | 1.13 | 1.10 |  |
| liquid-render | 87 | 29 | 43 | 65 | 29 | 29 | 1.00 | 1.00 |  |
| lobsters | 584 | 404 | 408 | 539 | 458 | 441 | 1.13 | 1.09 |  |
| loops-times | 616 | 155 | 98 | 639 | 128 | 127 | 0.83 | 0.82 |  |
| mail | 75 | 45 | 44 | 73 | — | — | — | — | 焼かない（同上） |
| matmul | 345 | 105 | 100 | 459 | 82 | 72 | 0.78 | 0.69 |  |
| nbody | 64 | 18 | 18 | 49 | 23 | 16 | 1.28 | 0.89 |  |
| nqueens | 159 | 22 | 21 | 88 | 13 | 13 | 0.59 | 0.59 |  |
| object-new | 30 | 30 | 30 | 15 | 5 | 5 | 0.17 | 0.17 |  |
| object-new-initialize | 67 | 32 | 25 | 62 | 13 | 13 | 0.41 | 0.41 |  |
| object-new-no-escape | 120 | 47 | 38 | 72 | 29 | 33 | 0.62 | 0.70 |  |
| optcarrot | 3170 | 635 | 607 | 2687 | 649 | 636 | 1.02 | 1.00 |  |
| protoboeuf | 87 | 16 | 15 | 111 | 22 | 18 | 1.38 | 1.12 |  |
| protoboeuf-encode | 82 | 17 | 17 | 82 | 20 | 19 | 1.18 | 1.12 |  |
| psych-load | 1226 | 652 | 722 | 1046 | 685 | 667 | 1.05 | 1.02 |  |
| rack | 41 | 22 | 28 | 30 | 17 | 17 | 0.77 | 0.77 |  |
| railsbench | 1230 | 696 | 739 | 1065 | 844 | 802 | 1.21 | 1.15 |  |
| respond_to | 143 | 12 | 12 | 82 | 15 | 14 | 1.25 | 1.17 |  |
| rubocop | 106 | 61 | 73 | 109 | — | — | — | — | 焼かない（同上） |
| ruby-json | 152 | 125 | 120 | 109 | 84 | 86 | 0.67 | 0.69 |  |
| ruby-lsp | 93 | 60 | 53 | 160 | 62 | 60 | 1.03 | 1.00 |  |
| ruby-xor | 68 | 10 | 11 | 62 | 13 | 12 | 1.30 | 1.20 |  |
| rubyboy | 3310 | 616 | 821 | 2865 | — | — | — | — | 焼きの make が失敗（原因未調査） |
| rubykon | 604 | 264 | 249 | 376 | 151 | 143 | 0.57 | 0.54 |  |
| send_bmethod | 207 | 10 | 10 | 77 | 19 | 18 | 1.90 | 1.80 |  |
| send_cfunc_block | 194 | 70 | 73 | 113 | 76 | 75 | 1.09 | 1.07 |  |
| send_rubyfunc_block | 92 | 18 | 12 | 48 | 17 | 16 | 0.94 | 0.89 |  |
| send_rubyfunc_inline | 717 | 40 | 26 | 429 | 43 | 43 | 1.08 | 1.08 |  |
| sequel | 30 | 23 | 23 | 35 | 29 | 28 | 1.26 | 1.22 |  |
| setivar | 42 | 41 | 35 | 42 | 10 | 10 | 0.24 | 0.24 |  |
| setivar_object | 49 | 48 | 50 | 44 | 12 | 12 | 0.25 | 0.25 |  |
| setivar_young | 48 | 50 | 50 | 51 | 12 | 12 | 0.24 | 0.24 |  |
| shipit | 972 | 519 | 595 | 847 | 691 | 658 | 1.33 | 1.27 |  |
| splay | 90 | 67 | 74 | 65 | 46 | 47 | 0.69 | 0.70 |  |
| str_concat | 37 | 18 | 19 | 36 | 13 | 14 | 0.72 | 0.78 |  |
| string_malloc_pressure | 70 | 71 | 74 | 3653 | 3638 | 3381 | — | — | 比較にならない（下の注記） |
| struct-new-no-escape | 63 | 36 | 30 | 42 | 13 | 12 | 0.36 | 0.33 |  |
| structaref | 61 | 74 | 63 | 120 | 19 | 14 | 0.26 | 0.19 |  |
| structaset | 66 | 71 | 71 | 107 | 24 | 24 | 0.34 | 0.34 |  |
| sudoku | 312 | 63 | 51 | 441 | 48 | 49 | 0.76 | 0.78 |  |
| throw | 13 | 8 | 18 | 6 | 3 | 3 | 0.38 | 0.38 |  |
| tinygql | 385 | 157 | 139 | 316 | 142 | 134 | 0.90 | 0.85 |  |

勝ち負け（回 100、`logs/rb-v80-perbench.txt` の 4 節。分母は両方の値が取れた本で、string_malloc_pressure は外す）:

- **koruby AOT が YJIT より速い 45 / 73 本**（回 99 は 47）。YJIT より遅いのは（遅い順、AOT / YJIT）: send_bmethod 1.9・30k_ifelse 1.81・
  liquid-c 1.55・30k_methods 1.54・activerecord 1.43・grape 1.42・graphql-native 1.38・protoboeuf 1.38・shipit 1.33・ruby-xor 1.3・
  nbody 1.28・sequel 1.26・respond_to 1.25・railsbench 1.21・graphql 1.2・protoboeuf-encode 1.18・lobsters・erubi・liquid-il 1.13・
  send_cfunc_block 1.09・send_rubyfunc_inline 1.08・psych-load 1.05・blurhash 1.04・ruby-lsp・erubi-rails 1.03・optcarrot 1.02・
  liquid-render・fib 1.0。hexapdf（768 / 769 ms）は勝ちに数えているが差は 1 ms。
- **koruby PGO が YJIT より速い 49 / 73 本**（回 99 は 53）。遅いのは send_bmethod 1.8・30k_ifelse 1.68・30k_methods 1.57・liquid-c 1.55・
  grape・graphql-native 1.36・activerecord 1.34・shipit 1.27・sequel 1.22・ruby-xor 1.2・respond_to 1.17・railsbench 1.15 ほか 12 本（遅いのは全部で 24 本。
  optcarrot・liquid-render・ruby-lsp は 1.0）。
- ZJIT との比較: AOT が速い 38 / 73、PGO が速い 44 / 73。ZJIT との差が大きく負けるのは 30k_methods（AOT 43 ms・ZJIT 10 ms）。
- **koruby interp が CRuby（JIT なし）より速い 59 / 78 本**、CRuby の 2 倍以内 77 / 78 本。2 倍を超えるのは 30k_variables（4.65 倍、
  AOT では 19 ms で速い。インタプリタが遅い理由は未調査）。
- 回 99（11/19）で YJIT に勝っていて今回負けた本は、AOT で erubi-rails・liquid-render・optcarrot・send_cfunc_block、
  PGO で liquid-render・optcarrot・psych-load・ruby-lsp・send_cfunc_block。status.html は「YJIT 側が速くなったものが多い」
  （optcarrot の YJIT 719 → 635 ms、erubi-rails 429 → 360 ms）と書いている。

注記:

- **string_malloc_pressure は比較にならない**: koruby が `String.new(capacity:)` の容量を確保するようになり（ab06093c2）、
  反復が 0.7〜27 s とばらつき、最大 RSS 59.8 GB（CRuby 0.58 GB）。回 99 までは容量を確保せず 7 ms だった。原因は確かめていない。
- **splay** は後ろ 10 回の幅が全モードで平均の 1.4〜2.7 倍（GC）。protoboeuf-encode と fluentd の koruby も幅が 28〜42%。
  幅が 10% を超えるのは全部で 44 か所（`logs/rb-v80-perbench.txt` の 2 節）。
- fluentd は 20 MB の文字列 1 本を 1 レコードとして解析するだけで、速さは文字列の C 組み込みの差（status.html の注記）。
- 焼かない本・焼けない本の AOT / PGO の値は status.html の表では前の回の値が出る。この README の表には今回の値だけを書いた。
- 焼き（ccache なし、74 本）は AOT 計 120 分（CPU 28.1 時間）。いちばん長いのは lobsters 1,063 s、railsbench 817 s（CPU 11,899 s、
  最大 RSS 4.8 GB）。
- railsbench（Rails 8.1 + sqlite3、2,000 リクエスト / 反復）は AOT 844 ms（後ろ 10 回は 843〜845 ms）・PGO 802 ms・interp 1,065 ms、
  CRuby 1,230 ms・YJIT 696 ms・ZJIT 739 ms。最大 RSS は YJIT 123 MB・ZJIT 115 MB、koruby interp 393・AOT 506・PGO 486 MB。
- 10 月の README の値（2026-10-17、koruby 20b36a9c、CRuby 69b49ac7ae（2026-08-28）、railsbench AOT 1,042 ms など）は CRuby の版が
  違うのでこの表と並べない。経過は `~/ruby/src/trials/2026-09-29-rubybench/README.md` と [docs/status.html](./docs/status.html) の
  「直近の区切り」。

### その他

- rubyharness の bench 53 本（2026-12-03、37eb5ab59、sp4、3 回の最良）: AOT（焼き済み）が YJIT より速い 40 本、CRuby より速い 50 本、
  interp が CRuby より速い 41 本（status.html。ベンチごとの値は `~/ruby/src/trials/2026-12-02-koruby-status-v80/logs/sp4/02-harness-bench.txt`）。
  前回（11/19）の 34・49・35 本から増えた分は koruby の起動が縮んだ分と見ているが、確かめていない。
- 操作ごとの単価・JSON・C 拡張の呼び出しの比較（2026-12-03）は [docs/status.html](./docs/status.html) の性能の節。
- microbench の過去の経過は [docs/perf.md](./docs/perf.md)。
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
