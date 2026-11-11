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

ラベルは、そのノード自身が持つ sym・埋め込み値・文字列（`LABEL_*`、`koruby_gen.rb` の `:label` 生成）。
v1/v2 は `<kind>` の次に実行回数の列があった（`head.flags.ran`、94b9c878 で廃止）。ビューアは v1〜v3 を読む。

サンプリングは dispatch の prologue（`koruby_gen.rb` の `dispatch_prologue`）で `--vm->bonsai_left` を数える。
`#if KORB_BONSAI_TRACE` の中なので、native の通常ビルドと `wasi/` の既定ビルドには何も入らない。

## ファイル

| | |
|---|---|
| `index.html` | ビューア（three.js r128、CDN から読む） |
| `bonsai_worker.js` | module Worker。koruby.wasm を `--dump-ast`（木にする）か `KORUBY_BONSAI_TRACE`（実行）で走らせる |
| `samples/*.rb` | 見本の元。`index.html` の `SAMPLES` に埋め込んである。CRuby と同じ出力になることを確かめたもの |
| `bundle.rb` | 複数ファイルのプログラムを 1 ファイルにまとめる（行頭の `require_relative` と、`-I` の lib にある `require` を展開） |
| `data/optcarrot_run.rb` | optcarrot（MIT）の bundle。Fiber を使わない生成 PPU を埋め込み、30 フレームで止める |
| `data/rubyboy_run.rb`, `data/rubyboy_main.rb` | rubyboy（https://github.com/sacckey/rubyboy 、MIT、a60a944720ec）を `bundle.rb` でまとめたもの。60 フレーム回して checksum と画面を出す |
| `data/Lan_Master.nes` | optcarrot 同梱の ROM（Public domain の homebrew） |
| `data/tobu.gb` | rubyboy 同梱の ROM: Tobu Tobu Girl（Tangram Games、code MIT / assets CC BY 4.0） |

`koruby.wasm`（trace 版、strip 済み）と `data/*.txt`（ページが読む .rb のテキスト版・ROM の base64）は `make bonsai` が作り、GitHub Pages でそのまま動くように commit してある。koruby を変えたら `make bonsai` で作り直して commit する。
