# cokoruby

> 2026-12-22 に coruby から改名した（名前が紛らわしかったため）。実行ファイル・`cokoruby_gen.rb`・`COKORUBY_*` も同じ。trials のディレクトリ名と過去の branch / agent の名前（`coruby-m3` など）は当時のまま。

koruby（`sample/koruby/`）を変換スクリプトで書き換えて作った、**保守的な GC** の Ruby 処理系です。
koruby の正確な rooting（値を slots に置く）と比べて、保守的な GC の得失を測るのが目的です（user の指示、2026-12-05）。

- node の構造・runtime・frame の置き方は koruby と同じです。違うのは 2 点です。
  1. 組み込みメソッドなどの「普通の C」の関数は、値を C の引数とローカル変数で持ちます（koruby は slots と `korb_ref`）。
  2. GC は動かさない `mark` で、C のスタック・レジスタ・値スタックを保守的に走査します。
- この文書は branch `coruby-m3` の 999b0fdf8（2026-12-06）に合わせて書きました。cokoruby はまだ master に入っていません。
- 変換元は koruby 87405786e です（基準 commit f3a154378 の記述による）。
- 経緯・計測の記録: `~/ruby/src/trials/2026-12-05-coruby/README.md`（M1〜M5）。

文書:
- `docs/design.md` — 関数の 3 つの種類、値スタックとカーソルの発行、保守的な根の走査
- `docs/maintenance.md` — koruby から作り直す手順、変換スクリプトの一覧の足し方、やってはいけないこと
- `docs/perf.md` — 計測の結果（sp4、ベンチごとの表）

## ファイルの並び

- C のソース（`*.c`・`*.h`・`node.def`・`builtins/`）: 変換スクリプトの出力に手の修正を足したもの。
- `cokoruby_gen.rb`: koruby の `koruby_gen.rb` の写しに、node の子の扱いの切り替え（`STAGE`）を足したもの。
- `lib` `prelude` `prism` `spec` `t` `tools` `vendor` `lean` `wasi` `codeql`、`cext/` の一部: `../koruby` への symlink。Ruby のコード・テスト・道具は koruby と共有です。
- `backup/koruby/`: 旧 koruby（libgc の版）。2026-12-05 に `sample/koruby/` から移した保存用で、移した後はビルドを確かめていません。

## ビルド

```
make                  # cokoruby, koruby_regex.so, ruby_prism, prelude_ast.so
make cokoruby           # 実行ファイルだけ
make cokoruby STAGE=1   # node の子を koruby と同じく slots に書く版（比較用）
```

- **GC は `mark` だけ**です（`Makefile` の `GC ?= mark`）。保守的な走査に要る `aro_gc_object_containing` を持つのは `runtime/precise_gc/gc_mark.c` だけで、ほかの backend では `gc_common.c` の既定が abort します。`Makefile` の `GC=` の一覧は koruby のまま残っています。
- **`STAGE`** は既定 0（node の子を C のローカル変数で受ける）です。user が 2026-12-06 に決めました（理由は `docs/perf.md`）。`stage.stamp` で切り替えを検知して、生成ファイルを作り直します。
- **`-O0` で作ったものを走らせない。** 生成コードが NULL の entry の dispatcher を読んで SEGV します（2026-12-06）。既定の `-O2` で使います。
- `-DCOKORUBY_CHECK_PUBLISH` を付けると、値スタックの外にカーソルを発行した所で abort します（`context.h`）。付け方の変数は `Makefile` に無く、`optflags` に足す形になります（この形で試したかは記録が無い）。

## 実行

オプションは koruby と同じです。

```
./cokoruby -e 'p 1 + 1'
./cokoruby --plain foo.rb           # AOT を使わない tree walker
./cokoruby --aot-compile foo.rb     # 焼く
./cokoruby --compiled-only foo.rb   # 焼いたものだけで走る
```

## テスト

```
make root                                          # CRuby（CRUBY=、既定 ~/ruby/install/master/bin/ruby）から root/ を作る
make test RUBY=$HOME/ruby/install/master/bin/ruby  # rubyharness の差分テスト（CRuby master と比べる）
make test STRESS=1 RUBY=...                        # BARUBY_GC_STRESS=1 などを付けて流す
```

- **cokoruby 用の既知の失敗の一覧（基準線）はまだありません**（999b0fdf8 の時点で `~/ruby/rubyharness/t/hand/KNOWN_FAIL.cokoruby` は無い）。koruby の一覧と比べるには、失敗したファイルの出力を残して `known_fail.rb` に通します。

  ```
  RUN_SPECS_KEEP_FAIL=<作業用のディレクトリ> make test RUBY=...
  ruby ~/ruby/rubyharness/tools/known_fail.rb check <作業用のディレクトリ> ~/ruby/rubyharness/t/hand/KNOWN_FAIL.koruby
  ```

  一覧に無い失敗行だけを `NEW` として出します。cokoruby の一覧を作るときは `known_fail.rb gen <ディレクトリ> > .../KNOWN_FAIL.cokoruby` です。ファイルごと落ちたもの（crash）と時間切れは別に出て、一覧には入りません。
- `make test-gc`・`make rubyspec` も koruby と同じ形で残っていますが、cokoruby で流した記録はありません。
- `mark` には PURGE（GC 後に古い領域を読めなくする仕組み）がありません（`gc_mark.c` に該当の処理が無い）。STRESS の `BARUBY_GC_PURGE=1` は効きません。

## 状態（trial README の記録、2026-12-06）

動くこと:
- AOT: 999b0fdf8 で、rubyharness の bench 53 本がすべて焼けて、`--compiled-only` の出力が koruby（copy_gen）と一致しました（sp4、計測 a1）。
- interpreter: 40362d7f3 で bench 53 本の出力が koruby と一致しました（sp4、計測 r3）。
- STRESS 1・7・64 で、Hash・String・Fiber・Thread を使う小さいプログラムの答えが正しいことを手で検算しました（M3、12/06 朝）。

`make test`（手元、GC=mark）:
- 12/06 朝の 2 回目（node の子を slots に積んでいた版）: 通過 745,174・失敗 47,230、ファイルごと落ちた 28、時間切れ 15。その後の修正で、落ちた 28 件のうち 19 件は落ちなくなりました（検査付きのビルドで確認）。残りは、比較の遅い経路（`korb_cmp_rest` → `korb_recv_desc` で解放済みらしいオブジェクトを読む。`1.step(3, "1") {}` で再現し、koruby は正しい）、`Array#pack` 3 件、`` Kernel#` ``、Class の表示名の send 1 件です。
- node の子を積まない変更（M3b）の途中: koruby（手元、87405786e）に無い失敗 530 行・36 ファイル、落ちた 2（binding の 2 件、前からあるもの）、時間切れ 14。
- 50040db62（12/06 夕、M3c）: 上の 53 ファイルだけを流し直し、koruby に無い失敗は 79 行・12 ファイル（Digest の lib 取り違えと、legacy の作業欄を普通の C の send が上書きする 2 種を直した）。53 ファイルの外は流していない。残りの内訳は trial README の M3c 節。
- 40362d7f3・999b0fdf8・50040db62 で全体の `make test` を流した記録はありません。
- 未記録の注意（docs 作成時に見つけた、未確認）: `regen.sh` は変換元の koruby の commit を固定しない。cokoruby 用の既知の失敗の一覧（KNOWN_FAIL）はまだ無い。`gc_mark.c` に PURGE が無いので、STRESS の PURGE は効かない。
- `make test STRESS=1`・`make test-gc`・`make rubyspec` を cokoruby で流した記録はありません。

分かっている制限:
- ucontext による文脈の切り替え（CET の shadow stack が有効なとき）には対応していません。止まっている文脈があると abort します。
- 変換しきれていない関数が残っています: legacy（koruby の本体のまま値スタックを作業場所に使う関数）541（変換スクリプトの 12/06 08:36 JST の出力 `m3/convert.out`）。999b0fdf8 の木には `COKORUBY-TODO(m3)` の印が 26 か所あります（grep で数えた。直した後に印が残っているだけのものがあるかは確かめていない）。
- `context.h` などのコメントには koruby の記述（例: `slots_top` は `korb_alloc` だけが書く）が残っていて、cokoruby には当てはまりません。

保守的 GC として想定どおりの差（`make test` で koruby と違う行のうち、直さないもの）:
- `fiber_gc_suspended_1121` の 1 行: 止めた fiber の C スタックに残った古い語を根と見なし、koruby なら回収されるオブジェクトが残る（12/07、lead の判断）。
- `gem_w19_finalizer_1027g` の 1 行: 最後に作った `:c` の finalizer が直後の `GC.start` 1 回では走らない（2026-12-22、team c2）。C スタックに残った語が根になるため。`GC.start` をもう 1 回足すか、間に深い再帰（`deep(200)`）を挟んで C スタックを上書きすると走る。CRuby master でも、`GC.start` の後に作ったオブジェクトが次の `GC.start` で回収されない同じ形が出る（手順は trial の `m3/c2_fin/`）。
