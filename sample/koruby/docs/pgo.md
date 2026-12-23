# koruby の PGO（プロファイルを使った AOT）の使い方

試作（2026-12-09、H を 1 つにした形）。仕様は `docs/profile_spec.md`（ルート）、試作の記録は `~/ruby/src/trials/2026-12-09-astro-h1-proto/README.md`（§7・§8）。

**既定では何も動かない**: P を集めて `--pg-compile` で焼くまでは、今までの interp / AOT と同じ。

## 手順

```sh
# 1. 集める（interp で走らせ、終了時に P のファイルへ足す）
KORUBY_PROFILE=p.prof ./koruby --plain app.rb

# 2. 焼く（P から D を当てて code store に SD_<H> を焼き、成功したらアプリの P = app.rb.prof を公開する）
KORUBY_PROFILE=p.prof ./koruby --pg-compile app.rb

# 3. 走らせる（同じ code store で。環境変数は要らない: app.rb.prof を読み、焼いたときと同じ D を付けて SD_<H> を引く）
./koruby app.rb
```

- SD は全プログラムで共有する code store（`ASTRO_CS_STORE_DIR`）に足されるだけ。D はアプリ固有で、アプリの P（既定は main スクリプトの実パス + `.prof`）にある。
- アプリの P = 集めた P のレコード + **焼いたときの判定の設定**（`KORUBY_PROFILE_MIN` / `_K` / `_KIND` / `_SITE` と判定規則の版）。走る側は自分の環境変数ではなくこの設定で D を決めるので、焼いたときと同じ D・同じ H になる。設定の無いファイル（集める走行が書いた P）はアプリの P として読まない。
- 公開は焼きの最後: SD の生成・`make`・all.so の読み込み・D の付いた本体が全部 SD_<H> に結べたことを確かめてから、一意の一時ファイル + rename で置く。焼きが途中で止まる・cc が失敗する・結べない本体があるときは、前のアプリの P を残す（code store は足すだけなので、前の P の SD は残っている）。
- 走る側はアプリの P を先に開いてから code store を開く（P は SD の後に公開されるので、読んだ P の SD は必ずある）。
- `--aot-compile` は D を付けない（`KORUBY_PROFILE` が環境に残っていても）。成功したら、このアプリの焼きが公開したアプリの P だけを消す（ほかのファイルは消さない）。
- アプリの識別（実パス）と P の置き場は、プログラムが走る前に決める（相対パス + `Dir.chdir` でも見失わない）。
- `KORUBY_PROFILE` にアプリの P 自身（`app.rb.prof`）を指定してもよい: `--pg-compile` は起動時に読んでおき、焼いた後で置き換える。ただし `--plain` で集め直すと設定の無い P に戻るので、焼き直すまで D は付かない（AOT の SD で走る）。集める先は別の名前にするのを勧める。
- `--build`（単体の実行ファイル）は当面 **AOT のみ**（PGO は入らない。アプリの P も読まない）。
- `-e`・標準入力は P を読まず書かない（`KORUBY_PROF_FILE` があればそれを使う）。
- P の形式（`korb_prof.c` の `KORB_PROF_FMT` / `KORB_PROF_SCHEMA`、2026-12-09 に ivar の地点の shape を足して 2 に）が変わると、前の形式の P は読まない。集める走行は、同じアプリの前の形式の P を読まずに今の走行の分だけで書き直す（stderr に `this app's in another format, collected afresh`）。別のアプリの P は書き換えない（`another app's or version's, not overwritten`）。前の形式のアプリの P（`app.rb.prof`）も読まないので、焼き直すまで D は付かない（`--compiled-only` + `ASTRO_AOT_STRICT=1` では compile-miss で止まる）。

## 環境変数

| 変数 | 使う段 | 意味 |
|---|---|---|
| `KORUBY_PROFILE=<file>` | 集める（`--plain`）・焼く（`--pg-compile`） | P のファイル。焼く走行は起動時に読む |
| `KORUBY_PROF_FILE=<file>` | 焼く・走らせる | アプリの P の置き場（既定はスクリプトの横）。読み取り専用の配置や、作業負荷ごとの P の切り替えに |
| `KORUBY_PROFILE_MIN=<n>` | 焼く | 入口の回数がこれ未満なら cold にしない（既定 1） |
| `KORUBY_PROFILE_K=<k>` | 焼く | `子の回数 × k < 入口の回数` で cold（既定 0 = 一度も通らない子だけ） |
| `KORUBY_PROFILE_KIND=0` | 焼く | kind も呼び出しの種類も当てない（回数だけ） |
| `KORUBY_PROFILE_SITE=0` | 焼く | 呼び出しの種類だけ当てない |
| `KORUBY_PROFILE_VERBOSE=1` | 集める・焼く・走らせる | 件数（記録・D の付いた本体・結べた本体）を stderr に |
| `KORUBY_PROFILE_CHECK=<file>` | 焼く・走らせる | P の記録のある本体ごとに `B|R Hn H0 印の数 H 結べたか` を足す。`checkcmp.rb`（試作の記録の src3/）で焼きと走行を本体ごとに突き合わせる |
| `KORUBY_PROFILE_DUMP=<out>` | 集める | P の中身をテキストで |
| `KORUBY_ENTRY_MAP=<out>` | 走らせる | 本体ごとに付いた dispatcher の名前 |
| `KORUBY_BIND=lazy\|eager` | 走らせる | 既定 lazy（2026-12-09 から）: 本体を初回の実行時に `SD_<H>` に結ぶ（README の実行モデル）。eager は起動時・ロード時に全部結ぶ。D は起動時・ロード時に付けるので H は eager と同じ。`KORUBY_PROFILE_CHECK` の行は結んだ本体だけ（checkcmp.rb は SUBSET_MATCH） |

## D を付ける本体（焼く側と走る側で同じ）

- code repo の本体（メソッド・ブロック・実行時に合成する入口 `korb_synth_node_ready`）のうち、prelude・boot（rubygems・`-r`）・重複でないもの。判定は main.c の `korb_prof_body_ok` 1 か所。
- main スクリプトと読み込んだファイルの top level は自分の D を持たない（1 回しか走らない）。読み込んだファイルの top は、焼く側はロード時（D を付ける前）に焼き、走る側も D を付ける前に結ぶ。
- binding の eval（文字列の class_eval / instance_eval / eval）の本体は、P に入口 100 回以上（`KORUBY_EVALBIND_MIN`）の記録があるものだけ、走る側で結ぶ（2026-12-23、fd0a179eb。`KORUBY_EVALBIND_OFF=1` で無効）。採取（`--plain` + `KORUBY_PROFILE`）のときはその本体も数える。P の無い AOT は今までどおり結ばない。

## ビルドの切り替え

- `KORB_INTERP_KIND`（node.h、既定 1、user 2026-12-08 了承）: interp が kind を読み、外れたときだけ記録する。0（`make CPPFLAGS_EXTRA=-DKORB_INTERP_KIND=0`）は interp が読まず、集める走行が kind を毎回観測する。焼いたコードは 0 と 1 で同じ。

## 制限

- 入口と子の回数は `head.hash_opt` に置いている（仕様 §3.1 は兼用しないと言う。JIT に進むときに直す）。
- 呼び出しの種類は、集める走行で毎回観測している。
- 同じ形・同じ名前の本体は P の記録を共有する（codex 2 回目の 8）。
- code store 側の同時書き込み（`SD_*.c`・`all.tmp.so` など）は直していない。
