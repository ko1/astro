# AST 盆栽（AST Bonsai）

koruby_precise がパースした AST（ASTro のノード木）を、根から伸びる 3D の木として描くビューア。
Ruby のコードを貼ると、ブラウザの中の koruby.wasm がパースして木にする。「Run and glow」で実際に実行し、
dispatch の間引きサンプルに当たったノードを光らせる。

サンプルは待ち行列に積み、「再生の速さ」で取り出して光らせる。プログラムがそれより速くサンプルを出すと光が遅れるので、
「合わせ方」で選ぶ（2026-11-16）:
- 実時間に追従（既定）: 届いてから 0.5 秒（LIVE_LAG）を過ぎたサンプルは飛ばす。光は出力とおおよそ揃うが、速い作品では間引かれる。
- 溜めて再生: 全部を順に光らせる。出力は届いた時に出るので、光は出力より遅れていく。
- 出力を光に合わせる: 出力の行も待ち行列に入れ、再生がそこまで来たら出す。ずれは無いが、出力が実行より遅れて出る。
Stop（と次の実行）は、まだ再生していないサンプルと出力を捨てる（eval / require で接ぐ木はそのまま接ぐ）。飛ばした数は統計の欄に出る。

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
| `trick.rb`, `data/trick.txt` | TRICK の入賞作（下の節） |
| `samples/*.rb` | 見本の元。`index.html` の `SAMPLES` に埋め込んである。CRuby と同じ出力になることを確かめたもの |
| `bundle.rb` | 複数ファイルのプログラムを 1 ファイルにまとめる（行頭の `require_relative` と、`-I` の lib にある `require` を展開） |
| `data/optcarrot_run.rb` | optcarrot（MIT）の bundle。Fiber を使わない生成 PPU を埋め込み、30 フレームで止める |
| `data/rubyboy_run.rb`, `data/rubyboy_main.rb` | rubyboy（https://github.com/sacckey/rubyboy 、MIT、a60a944720ec）を `bundle.rb` でまとめたもの。60 フレーム回して checksum と画面を出す |
| `data/Lan_Master.nes` | optcarrot 同梱の ROM（Public domain の homebrew） |
| `data/tobu.gb` | rubyboy 同梱の ROM: Tobu Tobu Girl（Tangram Games、code MIT / assets CC BY 4.0） |

`koruby.wasm`（trace 版、strip 済み）と `data/*.txt`（ページが読む .rb のテキスト版・ROM の base64）は `make bonsai` が作り、GitHub Pages でそのまま動くように commit してある。koruby を変えたら `make bonsai` で作り直して commit する。

koruby.wasm の Integer は同梱の mini-gmp（GNU MP 6.3.0 の部分集合、vendor/mini-gmp）で、それは LGPLv3（または GPLv2）。
静的に含むので、配るときは表示と全文を添える: ページのヘルプに一文と `data/lgpl-3.0.txt`・`data/gpl-3.0.txt`（`make bonsai` が
vendor/mini-gmp の COPYING.LESSERv3・COPYINGv3 を写す）へのリンクがある。作り直しに要るソースと手順はこの repository にある。

## TRICK

見本の「TRICK 年」の組は https://github.com/tric の各回（2013・2015・2018・2022・2025）の入賞作。どの回も MIT
（Copyright (c) <年>, TRICK Winners and Judges）。`data/trick.txt` は各 clone の `entry.rb`（と作品が読むファイル）をそのまま JSON にまとめたもので、
回ごとの commit とライセンス全文も入っている。作品ごとのリンクはその commit を指す。拡張子が .txt なのは、ほかの `data/*.txt` と同じ理由
（artifact として配るときに読める型にする）。作り直し:

```sh
for y in 2013 2015 2018 2022 2025; do git clone https://github.com/tric/trick$y; done
ruby trick.rb --gem <matrix-0.4.3 の gem ディレクトリ> trick2013 trick2015 trick2018 trick2022 trick2025 > data/trick.txt   # 作品・引数・間引きは trick.rb の ENTRIES
```

（`make bonsai` の対象にはしていない。元の clone が要るため。）賞は README で作品と結び付くものだけ書き、結び付かないもの
（同じ回に同じ作者が 2 作: 2015 の ko1・Nakano、2022 の HARA）は作者だけにした。
2022 の 01-tompng（金魚鉢）は bundled gem の matrix を使うので、`--gem` で渡した gem の `lib/` 以下を作品のファイルに `lib/…` として入れ、
`RUBYLIB=lib` で走らせる（data/trick.txt の `env`・`gems`。matrix は Ruby / BSD-2-Clause で、COPYING と BSDL の全文も入れてある）。

ページは作品を `entry.rb` として置き、remarks.markdown にある使い方（`ruby entry.rb`、`ruby entry.rb entry.rb` など）で走らせる。標準入力は無い
（2015 の ksk_2 は入力の cnf を引数で渡す。`$<` なので同じ結果）。
出力欄は小さな端末: 文字の行とカーソルを持ち、CR・LF・BS・TAB と CSI の H / f（位置）、A〜D・G・d（移動）、J（0 = 下を消す、2・3 = 全部消してカーソルを左上へ）、
K（行を消す）を解く。消した行は書き直されるまで見せたまま残し（1 コマが何回かに分けて届くため）、終わったときに捨てる。
SGR の 30〜37 は欄全体の文字色にする（文字ごとの色は持たない）。全角の幅は数えない（1 文字 1 桁）。CRuby の出力をこの端末に通すと、
2018 の 02-mame と 2022 の 05-yhara は最後の画面が entry.rb と同じになる。

選んだのは、CRuby master と native の koruby で走らせて stdout が同じ（乱数・時刻を使うものは形が同じ）で、ブラウザ（headless Chrome）でも
最後まで走る（終わらない作品は止めるまで動く）もの 26 本。ブラウザで見た結果:

| 作品 | 実行 | 結果 |
|---|---|---|
| 2025 01 omoikane・06 mame・07 ko1・11 shinh・13 yoshi-taka | `entry.rb entry.rb` / `trick.txt` など | 最後まで走る。01・06・07・13 は eval が継がれる |
| 2025 05 tompng | `entry.rb` | **233 回目あたりで `RangeError: Maximum call stack size exceeded`**（ブラウザのエンジンのスタック。docs/todo.md） |
| 2025 08 beta_chelsea・2018 11 tompng・2022 01 tompng・03 mame | `entry.rb` | 終わらないアニメーション。Stop で止める。01（金魚鉢）は 2**63 を超える整数と matrix を使う |
| 2022 04 tompng・05 yhara・07 lonelyelk・08 yhara・10 jimlock | `entry.rb` | 最後まで走る。04 は eval が 156 本継がれる。07 は本体を `at_exit` で走らせる |
| 2018 02 mame・06 mame・09 yhara・10 tompng | `entry.rb`（06 は `entry.rb entry.rb`） | 最後まで走る。02 はカーソルを動かして渦巻きに描く。10 は 2**63 を超える整数を使う |
| 2015 ko1_2・ksk_1・ksk_2・monae・unak | `entry.rb`（ksk_1 は `27`、ksk_2 は `uf20-01.cnf`） | 最後まで走る |
| 2013 kinaba・yoshi-taka | `entry.rb` | 最後まで走る |

入れていないもの:
- ブラウザでだけ動かない（native の koruby は CRuby と同じ。docs/todo.md）: 2015 eregon（WASI で Fiber が作れない）、
  2022 06-mame（エンジンの呼び出しスタック）。2018 10-tompng と 2022 01-tompng は 2026-11-16 に koruby.wasm の多倍長を mini-gmp にして入った。
- koruby が CRuby と違う（docs/todo.md）: 2013 nari・2015 ko1_1（ObjectSpace.each_object）、2015 shinh（Symbol#to_proc 経由の eval）、2015 omoikane（stdout の 72 バイト目から違う、原因は未調査）。
- 今の CRuby でも動かない・出力が無い・gem や端末や標準入力が要る・サーバになる・wav を書くなど、ページで見せるものが無いもの
  （2025 の 02・03・04・09・10・12 も含む。12 は出力は合うが終了時にエラー）。
