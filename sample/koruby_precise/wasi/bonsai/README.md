# AST 盆栽（AST Bonsai）

koruby_precise がパースした AST（ASTro のノード木）を、根から伸びる 3D の木として描くビューア。
Ruby のコードを貼ると、ブラウザの中の koruby.wasm がパースして木にする。「Run and glow」で実際に実行し、
dispatch の間引きサンプルに当たったノードを光らせる。

試作の経緯・確認・デモ動画は `~/ruby/src/trials/2026-10-28-ast-bonsai/`（README）。

## 動かす

```sh
make -C sample/koruby_precise koruby_precise   # node_label.c などの生成（wasm 側もこれを使う）
make -C sample/koruby_precise/wasi bonsai      # build-trace/ に trace 版を作り bonsai/koruby.wasm へ、data/*.txt も作る
python3 -m http.server -d sample/koruby_precise/wasi 8000
# http://localhost:8000/bonsai/
```

Worker は `../demo/shim/`（browser_wasi_shim）を使うので、`wasi/` を配信の根にする。

## koruby 側（EXPERIMENT KORB_BONSAI）

| 環境変数 | |
|---|---|
| `KORUBY_BONSAI_DUMP=path` | 木を書き出す。`--dump-ast` と一緒なら実行せずに書いて終わる。`-` は標準出力 |
| `KORUBY_BONSAI_ALL=1` | 実行後の dump で、他からたどれない code repo の本体（prelude など）も根として出す |
| `KORUBY_BONSAI_TRACE=N` | trace 版（`-DKORB_BONSAI_TRACE=1`、wasm の `BONSAI_TRACE=1`）だけ。開始時に木を標準エラーへ出し、約 N dispatch ごとに 1 つノード番号を `#S id ...` で出す。終わりに `#E` |

dump の形式（`# koruby bonsai v3`、タブ区切り）:

```
n  <id>  <親 id, -1 = 根>  <kind>  <入口: 1 = code repo の本体>  <file の sym, 0 = 不明>  <行>  <ラベル>
f  <file の sym>  <名前>
```

trace 版は、実行中にパースした木（`eval`、`instance_eval` / `class_eval` の文字列、`require` / `load`）も標準エラーへ出す（接ぎ木）:

```
g  <先頭の id>  <継ぐ場所の id, -1 = 不明>  <ノード数>  <出さなかったノード数>  <ファイル名>     この後に n / f の行（id は先頭の id からの相対）
d  <先頭の id>  <ノード数>                                                                   その場所の前の接ぎ木が消えた
```

- 継ぐ場所は、パースの直前に dispatch したノード（eval の引数）。prelude の中で走った場合（`Binding#eval` など）は不明で、
  ファイル名が `(eval at FILE:LINE)` の形で呼び出し元を示す。
- 同じ場所で違うソースをパースすると、前の接ぎ木を `d` で消してから `g` を出す（2 回目以降は前のを消す）。
  同じソースをもう一度パースしたときは何も出さず、前の id をそのまま使う。
- 上限: 1 つの接ぎ木は 50,000 ノード（`KORB_BONSAI_GRAFT_MAX`）、接ぎ木の合計は 200,000 ノード（`KORB_BONSAI_GRAFTS_MAX`）、
  ノード → id の表は 2^22 件（`KORB_BONSAI_KEYS_MAX`）。超える接ぎ木はノード数 0 で、大きさを「出さなかったノード数」に入れて出す。
  ビューアは「入りきらなかった」数として表示する。

ラベルは、そのノード自身が持つ sym・埋め込み値・文字列（`LABEL_*`、`koruby_gen.rb` の `:label` 生成）。
v1/v2 は `<kind>` の次に実行回数の列があった（`head.flags.ran`、94b9c878 で廃止）。ビューアは v1〜v3 を読む。

サンプリングは dispatch の prologue（`koruby_gen.rb` の `dispatch_prologue`）で `--vm->bonsai_left` を数える。
`#if KORB_BONSAI_TRACE` の中なので、native の通常ビルドと `wasi/` の既定ビルドには何も入らない。

## ファイル

| | |
|---|---|
| `index.html` | ビューア（three.js r128、CDN から読む） |
| `bonsai_worker.js` | module Worker。koruby.wasm を `--dump-ast`（木にする）か `KORUBY_BONSAI_TRACE`（実行）で走らせる。`script` を渡すと、コードをその名前のファイルに置いて `koruby <script> <argv...>` として走らせる（`__FILE__` を読む・load するプログラム用）。空の `/dev/null` も置く |
| `trick2025.rb`, `data/trick2025.txt` | TRICK 2025 の入賞作（下の節） |
| `samples/*.rb` | 見本の元。`index.html` の `SAMPLES` に埋め込んである。CRuby と同じ出力になることを確かめたもの |
| `bundle.rb` | 複数ファイルのプログラムを 1 ファイルにまとめる（行頭の `require_relative` と、`-I` の lib にある `require` を展開） |
| `data/optcarrot_run.rb` | optcarrot（MIT）の bundle。Fiber を使わない生成 PPU を埋め込み、30 フレームで止める |
| `data/rubyboy_run.rb`, `data/rubyboy_main.rb` | rubyboy（https://github.com/sacckey/rubyboy 、MIT、a60a944720ec）を `bundle.rb` でまとめたもの。60 フレーム回して checksum と画面を出す |
| `data/Lan_Master.nes` | optcarrot 同梱の ROM（Public domain の homebrew） |
| `data/tobu.gb` | rubyboy 同梱の ROM: Tobu Tobu Girl（Tangram Games、code MIT / assets CC BY 4.0） |

`koruby.wasm`（trace 版、strip 済み）と `data/*.txt`（ページが読む .rb のテキスト版・ROM の base64）は `make bonsai` が作り、GitHub Pages でそのまま動くように commit してある。koruby を変えたら `make bonsai` で作り直して commit する。

## TRICK 2025

見本の「TRICK 2025: ...」は https://github.com/tric/trick2025 の入賞作（MIT、Copyright (c) 2024, 2025, TRICK Winners and Judges）。
`data/trick2025.txt` は commit e6ad6afe1db8 の `entry.rb`（と 06 の `trick.txt`）をそのまま JSON にまとめたもので、ライセンス全文も入っている。
拡張子が .txt なのは、ほかの `data/*.txt` と同じ理由（artifact として配るときに読める型にする）。作り直し:

```sh
git clone https://github.com/tric/trick2025
ruby trick2025.rb trick2025 > data/trick2025.txt     # 入れる作品・引数・間引きは trick2025.rb の ENTRIES
```

（`make bonsai` の対象にはしていない。元の clone が要るため。）

ページは作品を `entry.rb` として置き、remarks.markdown にある使い方（`ruby entry.rb`、`ruby entry.rb entry.rb` など）で走らせる。
出力欄は端末のまねを少しだけする: `ESC [ 2 J` で描き直し、SGR の 30〜37 を欄の文字色にし、ほかの CSI は捨てる。標準入力は無い。

| | 実行 | ブラウザ（headless Chrome）での結果 |
|---|---|---|
| 01 omoikane | `entry.rb entry.rb` | 自分を読んで回した絵を出す。`eval` が 1 本継がれる |
| 05 tompng | `entry.rb` | 自分を 255 回 `load` する FizzBuzz。**233 回目あたりで `RangeError: Maximum call stack size exceeded`**（ブラウザのエンジンのスタック。docs/todo.md） |
| 06 mame | `entry.rb trick.txt` | 絵を出す。接ぎ木 3 本 |
| 07 ko1 | `entry.rb` | 時刻（UTC）を出す。自分を `eval` する |
| 08 beta_chelsea | `entry.rb` | 花のアニメーション。終わらないので Stop で止める |
| 11 shinh | `entry.rb entry.rb` | 文字が消えていく。接ぎ木なし |
| 13 yoshi-taka | `entry.rb` | goto。同じ場所で接ぎ木が入れ替わる |

入れていないもの: 02（標準入力に patch を取る）、03・09（標準出力が空）、04（wav を書く）、10（`require "js"`、CRuby でも失敗）、
12（出力は合うが終了時にエラー、docs/todo.md）。
