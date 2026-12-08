# koruby の PGO（プロファイルを使った AOT）の使い方

試作（2026-12-08）。仕様は `docs/profile_spec.md`（ルート）、試作の記録と速さの表は `~/ruby/src/trials/2026-12-07-koruby-profile-proto/README.md`。

**既定では何も動かない**: 下の環境変数を付けなければ、集める・焼く・使うのどれも通らず、今までの interp / AOT と同じ。

## 手順

```sh
# 1. 集める（interp で走らせ、終了時に P のファイルへ足す）
KORUBY_PROFILE=app.prof ./koruby --plain app.rb

# 2. 焼く（P から D を当てて店に焼く。走らせてから焼くので --pg-compile）
KORUBY_PROFILE=app.prof ./koruby --pg-compile app.rb

# 3. 走らせる（同じ店で。KORUBY_PROFILE は無くてよい）
./koruby app.rb
```

- 1 と 2 は同じスクリプトのパスで（P はメインスクリプトの realpath を鍵に持つ。別のスクリプトの P は読まず、上書きもしない）。
- 同じ P に何度集めてもよい（回数は足される）。ベンチは反復回数を固定して集める（ruby-bench なら `MIN_BENCH_TIME=0 MIN_BENCH_ITRS=<N>`。回数が違うと cold の印がぶれる）。
- 2 は `--aot-compile` でなく `--pg-compile`。`--aot-compile` は走らせないので、require で読むファイルの本体がまだ無く焼けない。
- 3 は、店に `hopt_index.txt`（2 が PGSD を焼いたときに書く）があれば、本体をソースの位置で引いて PGSD_<Hopt> を付ける。無い本体・P に記録の無い本体は今までどおり SD_<Horg>。
- 焼き直し（`--aot-compile` / `--pg-compile`、P のあり・なしとも）は、始めにその店の `hopt_index.txt` を消して書き直す。同じ店に P なしで焼き直すと、前の P の PGSD は位置で引かれなくなる（`PGSD_*.c` のファイル自体は残る）。

- status.html の PGO 列（`tools/status/gen_rubybench.rb` の `koruby_pgo`）を測る sp4 の手順は、2026-12-02 版まで消した `KORUBY_TYHINT` / `KORUBY_PGCOLD` を使っていた（今のビルドでは効かず AOT と同じになる）。P の経路に直した手順は `~/ruby/src/trials/2026-12-07-koruby-profile-proto/src/run_all_sp4_p.sh`（`koruby_pgo1000` は対応が無いので外した）。

## 焼くもの（D）

- **cold の子**（`@count_profile` の付いた子、node.def の 8 ノード）: 集める走行で `回数 × K < 入口の回数`（かつ入口の回数 ≥ MIN）の子は、焼くとき inline せず間接呼び出しに残す。
- **kind**（`@kind_profile(ty)` の 11 ノード: opt_plus/minus/mul/div/lt/le/gt/ge/eq/aref、ivar_arith）: 1 種だけ見た場所はその近道を定数で焼く（Float だけの場所は Integer の近道が消える）。混ざった場所・見ていない場所は汎用（今と同じ）。
- **呼び出しの種類**（node_call / node_send の `@kind_profile(sh, korb_sitehint_t)`）: attr_reader だけ・C のメソッドだけを見た場所は、その場で ivar を読む / 直接呼ぶ形に焼く。
- 何か 1 つでも D のある本体は PGSD_<Hopt>（Hopt = 構造 + D）、ほかは SD_<Horg>。焼く前に本体ごとに「どの子を間接にするか」を決めてから Hopt を計算する（計画から oH、`korb_spec_plan`）。

## 環境変数

| 変数 | 使う段 | 意味 |
|---|---|---|
| `KORUBY_PROFILE=<file>` | 集める（`--plain`）・焼く | P のファイル。集めるのは `--plain` のときだけ |
| `KORUBY_PROFILE_MIN=<n>` | 焼く | 入口の回数がこれ未満なら cold にしない（既定 1） |
| `KORUBY_PROFILE_K=<k>` | 焼く | `子の回数 × k < 入口の回数` で cold（既定 0 = 一度も通らない子だけ） |
| `KORUBY_PROFILE_KIND=0` | 焼く | kind も呼び出しの種類も当てない（回数だけ） |
| `KORUBY_PROFILE_SITE=0` | 焼く | 呼び出しの種類だけ当てない |
| `KORUBY_PROFILE_VERBOSE=1` | 集める・焼く | 件数（記録・cold・kind・PGSD の数）を stderr に |
| `KORUBY_PROFILE_DUMP=<out>` | 集める | P の中身をテキストで |
| `KORUBY_PLAN=0` | 焼く | 計画を使わない前の形（SPECIALIZE の途中で no_inline を決める）。比較用 |
| `KORUBY_PLAN_CHECK=1` | 焼く | 入口ごとに oH が計画どおりかを数えて表示 |
| `KORUBY_ENTRY_MAP=<out>` | 走らせる | 本体ごとに付いた dispatcher の名前（PGSD_ が付いたかを見る） |

## ビルドの切り替え

- `KORB_INTERP_KIND`（node.h、既定 1、user 2026-12-08 了承）: interp が kind を読み、外れたときだけ記録する。0（`make CPPFLAGS_EXTRA=-DKORB_INTERP_KIND=0`）は interp が読まず、集める走行が kind を毎回観測する。焼いたコードは 0 と 1 で同じ。1 は interp の命令が +0.6〜1.8%（ベンチによる）、nbody は 46 → 42 ms（試作の README）。

## 制限

- 入口と子の回数は `head.hash_opt` に置いている（仕様 §3.1 は兼用しないと言う。JIT に進むときに直す）。
- 呼び出しの種類は、集める走行で毎回観測している（interp が sh を読まないので「外れたときだけ」にできない。仕様 §3.2）。
- 焼くのはメソッド・ブロックの本体（code repo の入口）。読み込んだファイルの top level は P の入口にしていない。
- binding の eval の本体は焼かない。
- 4000 ノードを超える入口での計画の予算・循環の振る舞いは確かめていない。
