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

## 7. 同期を 1 本で（2026-12-22 team c3、m3/sync_c3.sh）
- 次の同期は `m3/sync_c3.sh` を `sync_<日付>.sh` に写し、`WT`（作業用の worktree）・`KSRC`（追う koruby の木、git 付き）・`OLD_BASE`（前回の変換出力の commit）・`OLD_HEAD`（その上に手を入れた commit）・`OUT`・`TAG` を渡す。手の差分（OLD_HEAD − OLD_BASE）→ 変換（m3/conv_c3.sh）→ setup_tree → 基準を commit → 3-way → hand_fix_1222.rb、までを流し、衝突の数と OLD_HEAD との差の hunk 数を出す。基準の commit は捨てる前提（最後に branch を戻す）。
- c3 で変換スクリプトが自分で出すようにした形（m3/conv_fix_1222c3.patch）: natural な呼び先の cursor が `slots`/`slots + N` 以外の式（`cursor`・`top`・`w + 3`・`slots + 1 + argc`・`kcx_slots(c)`）なら `(KORB_PUBLISH(c, 式), f(c, ...))`。cursor の引数名が slots でなく、その引数を slots を取る呼び先の cursor にしか使わない関数（`sl`）は slots と同じに落とす。legacy にした本体で値になった korb_ref の `kref = SLOTS_PUSH(...)`、CTX の無い関数（korb_msort_rec）には LEGACY の頭を入れない、本体が自分で `slots = c->slots` を持つときはそれを外す。
- 規則で拾わず手で残す形:
  - 関数ポインタ越しの呼び出し（`st->cmp(st->c, slots + 2, ...)`・`((korb_method_fn)fn)(c, slots, ...)`）: 呼び先の型から cursor の位置が分からない。
  - cursor の引数名が slots でなく、`P[k]`・`P + k` にも使う関数（korb_pack_int_val の sc・korb_hash_make_pair の cursor・tracepoint の sc）: 手で legacy（`korb_value *P = c->slots_top;`）にするか引数を残すかを選んでいる。規則は P を根に持つ cursor を書き換えない。
  - 引き算の cursor（`slots - (pos_argc + kw_argc)`）: フレームより下に publish しうる（d24c9d39d）。規則は書き換えない。
  - macro の中（PAD_NIL・KORB_CFUNC_SIGS_ENSURE・random.c）: 使う所が core か natural かで形が変わる。
  - 構造体の初期化子の korb_ref（korb_msort_st の `aref` → `KORB_REF_AT(&aref)`）、出力を cursor の位置に書く呼び先（korb_class_display_name・korb_ext_str_conv の cursor を残す）。
  - 手と綴りだけ違う所（3-way で衝突になる。中身は同じ）: 手は `KORB_PUBLISH(c, (rcur + 1))` と括弧を付けた所と付けない所がある、`c->slots_top = w + 3; f(...)` の文の形、void の呼び出しを `{ KORB_PUBLISH(c, ns); f(...); }` にした所。規則は括弧なしのコンマ式に揃える。
- 2026-12-22 team c6（koruby 43a8e81e8 → 33e67e147 の同期、sync_c3.sh をそのまま `WT=… OLD_BASE=03bc35dce OLD_HEAD=7df8a9c62 OUT=m3/out_1222c6 TAG=1222c6` で）: 先に master を branch に merge して sample/koruby（prelude・lib の symlink 先）を新しくしてから流す。手の差分 439 hunks、3-way の衝突 8 ファイル 15 か所、resolve_shape.rb が 8 を解き、残り 7 は cext.c 2（手の korb_send_sp）・env.c と korb_nomethod_recv_desc（変換側、使われない手の scratch 行を消す）・set.c 1（両側同じ）・file.c（koruby が足した初期化子の値に手の `slots[0]` を当てる）・time.c（変換が前方宣言の行末の注釈を LEGACY の注釈の後ろへ送った、手で戻した）。hand_fix_1222.rb の korb_kwargs_unmark_pos は変換が出すようになったので 0 件で正常。
  - c6 で規則にした形（m3/conv_fix_1222c6.patch）: legacy 本体で、値になった korb_ref の引数を写す局所 `korb_ref x = p;` も `korb_value` にして `KORB_REF_GET(x)` を外す（korb_m_class_cvar_get の msg_self は error: invalid initializer、Time#localtime の手の `KORB_REF_AT(&self)` も同じ形）。
  - 手で残す形に足す: 構造体のメンバを cokoruby で korb_value にした所の初期化子（korb_glob の arr、`KORB_REF_AT(&slots[0])` → `slots[0]`）。koruby が同じ初期化子に値を足すと 3-way で衝突になる。
  - 戻りの検査は m3/find_stale_1222c6.rb（基準を 03bc35dce と新しい基準にした写し）: 候補は set.c の 137 行だけで、korb_name_error_where を手で natural にした分（koruby 側は不変）。
- 2026-12-22 team c7（M8、slots の 3 番目の用途を減らす）で変換スクリプトに足した規則（m3/conv_fix_1222c7a.patch・c7b.patch、写し convert.rb.before_1222c7）: (A) reader（カーソルの欄を書く前に読む関数）の呼び先でも、koruby の本体でカーソルの欄に書かない関数（NONWRITER）は legacy にしない。(B) reader が `slots + j`（j > 0）を渡す呼び先は、reader が j 以上の欄を読まず、そこを読む関数にも渡さないなら legacy にしない。`C7DBG=<関数,…>` で判定の理由を出す。
- 2026-12-22 team c8（M8b）で足した規則（m3/conv_fix_1222c8a.patch、写し convert.rb.before_1222c8・hand_fix_1222.rb.before_1222c8）: DEFER_PUBLISH = korb_block_preempt・korb_block_preempt_slow は core として koruby の形（cursor を引数で受け、遅い道でだけ発行する）のまま残し、呼び元を core に広げない。普通の C の呼び元は `c->slots_top` を渡す。ブロックを呼ぶたびの `(KORB_PUBLISH(c, slots), korb_block_preempt(c, r))` が消える。hand_fix の korb_block_preempt の 1 件は外した。korb_yseq_run の `korb_block_preempt(c, ys->slots, r)` は手の行（変換の出力と同じ綴りにした）。
  - 試して採らなかった規則（m3/conv_fix_1222c8b.patch）: cursor を値としてしか使わない legacy（確保の関数など 9 個）を guard なしにする。str −0.86% だが exception が +0.35%（README M8b）。
