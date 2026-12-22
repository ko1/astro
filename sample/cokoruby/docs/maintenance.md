# cokoruby の作り直しと手入れ（999b0fdf8、2026-12-06）

cokoruby のソースは、koruby を変換スクリプトに通した出力と、手の修正でできています。
道具は `~/ruby/src/trials/2026-12-05-coruby/m3/` にあります（astro の木の外）。

## 1. branch の形

- 基準 commit: 「cokoruby: koruby（87405786e）を変換スクリプト（…/m3/convert.rb）に通した出力。手を入れる前の基準」（999b0fdf8 の履歴では f3a154378）。
- その上に手の修正の commit が載ります。
- 生成物（`node_eval.c`・`node_dispatch.c` など）は `.gitignore` にあり、commit しません。直すときは `node.def` か `cokoruby_gen.rb` を直します。

## 2. 道具

| ファイル | すること |
|---|---|
| `convert.rb` + `conv_lib.rb` | koruby の C を cokoruby の C に変換する。`ruby convert.rb <koruby の dir> <出力 dir> <report.tsv>` |
| `setup_tree.sh` | `sample/cokoruby` を並べる。C は変換の出力、Ruby のコード・prism・テスト・tools は `../koruby` への symlink。`cokoruby_gen.rb` と `Makefile` は無いときだけ koruby から写す |
| `regen.sh` | 作り直し（下の §3） |
| `build.sh` | 今の木を `make cokoruby` し、エラーと警告を数える |
| `rebuild.sh` | 変換して `-O0` でビルドし、コンパイルエラーを数える（コンパイルを通す段階の道具。`-O0` の実行ファイルは走らせない） |
| `known_fail.rb` | `~/ruby/rubyharness/tools/known_fail.rb` の古い写し。今は rubyharness の方を使う |

変換の結果は `report.tsv`（関数ごとの種類・状態・理由）と `convert.out`（集計）に出ます。

## 3. regen.sh の手順

1. 基準 commit からの差分（`sample/cokoruby` と、共有の `sample/koruby/tools`・`sample/koruby/cext`。生成物は除く）を `hand.patch` に保存します。`HAND_PATCH=<patch>` を渡すと、その patch を使います。
2. `git reset --hard <基準>` し、`convert.rb` を通し、`setup_tree.sh` で並べ、基準 commit を amend します。
3. `hand.patch` を `git apply --3way` で当て直し、`build.sh` でビルドします。

結果として、基準より後の commit は消え、手の修正は commit されていない差分として残ります（履歴が畳まれる）。続けて commit し直します。

注意:
- `regen.sh` には worktree の場所（`.claude/worktrees/coruby-m3`）と変換元（`/home/ko1/ruby/astro/sample/koruby`、つまり**主の作業木にそのとき checkout されている koruby**）が書き込まれています。別の worktree で使うとき、別の koruby の commit から作るときは、書き換えるか確かめてから走らせます。基準 commit の記述（87405786e）と、実際に変換した koruby が一致するかは、regen.sh 自身は確かめません。
- `reset --hard` で基準より後の commit が誰からも届かなくなります。走らせる前に HEAD に tag を付けておくと戻れます。
- 3-way で当たらなかったときは「hand.patch: conflicts, resolve by hand」と出ます。手で直します。

## 4. 変換スクリプトの一覧に関数を足す

自動の分類で漏れる関数は、`convert.rb` の一覧に名前を足します。

| 一覧 | 入れる関数 | 結果 |
|---|---|---|
| `INPUT_AT_CURSOR` | 呼ぶ側がカーソルの位置（`slots[0..]`）に置いた入力を、書く前に読む関数。12/06 は gcc の `-Wuninitialized` で見つけた。dispatcher の直接呼び出しに書き換わる `korb_entry_call` もここ | 核 |
| `NULLABLE_CURSOR` | NULL にできるカーソルを取る関数（fprint の一群） | 核（koruby の形のまま） |
| `FORCE_LEGACY.merge(%w[...])` | 片方の分岐だけでカーソルの位置に出力を書く関数（gcc の `-Wmaybe-uninitialized` で見つけた） | legacy |
| `SEND_FAMILY`（`conv_lib.rb`） | 受け手と引数を積んで送る関数と、元の引数の並びでの argc の位置 | 定数 argc の呼び出しを `(c, recv, …, argc, argv)` の形に |

手順: 名前を足す → `regen.sh` → `build.sh` で警告 0 → `make test`（README のテストの節）。

## 5. やってはいけないこと

- 核・legacy から普通の C を呼ぶ前の `KORB_PUBLISH` を省く（GC が使っている欄を見落とし、send が欄に重ねて書く。`design.md` §4）。
- 値スタックの外（C のローカル配列の番地など）を発行する。`-DCOKORUBY_CHECK_PUBLISH` のビルドで確かめる。
- legacy の本体から `KORB_LEGACY_ENTRY` を外す、普通の C の send で `c->slots_top` を戻さない（ループで値スタックの端を越える）。
- dispatcher の直接呼び出しに書き換わる関数（`korb_entry_call`）の引数の形を dispatcher と変える。
- 番地を取られる関数（メソッド表の関数）を核にする（`convert.rb` は legacy に回す）。
- `-O0` のビルドを走らせる（SEGV する。README）。
- 機械的な一括置換のスクリプトを、`git diff` を目で見ずに使う。12/05 に「2 番目の引数がポインタなら落とす」規則が、カーソルでない `const char *` まで落として壊した（`m3/HANDOFF.md`）。
- 生成物を直す。

## 6. 目印

- `/* COKORUBY-LEGACY(m3): 理由 */`: legacy の関数。
- `/* COKORUBY-TODO(m3): 理由 */`: 変換できなかった関数・マクロ。マクロ 30 と関数 1 は手で直しました。999b0fdf8 の木には印が 26 か所残っています（直した後に印だけ残っているものがあるかは確かめていない）。
- `/* cokoruby: … */`: 手で足した cokoruby 固有の処理。
