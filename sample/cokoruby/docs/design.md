# cokoruby の設計（999b0fdf8、2026-12-06）

koruby の設計は `sample/koruby/docs/gc_frame_slots.md` にあります。ここでは koruby と違う所だけを書きます。
出典は `~/ruby/src/trials/2026-12-05-coruby/README.md`（以下 trial）とコードです。

## 1. koruby との違い

| | koruby | cokoruby |
|---|---|---|
| GC | 正確・動かす（既定 `copy_gen`） | 動かさない `mark` だけ |
| 根 | 値スタック（slots）と VM・CTX の表。C のローカルは根でない | それに加えて C のスタックとレジスタを保守的に。値スタックも語ごとに保守的に |
| 普通の関数の値 | slots に置き、`korb_ref` で読む | C の引数とローカル変数 |
| frame・node の構造 | 値スタックに置く | 同じ（変えていない） |

frame を koruby と同じく値スタックに置くのは、node の構造をそのまま使えて、比べるときに frame の置き方の差が混ざらないためです（trial M2）。

## 2. 関数の 3 つの種類

変換スクリプト（trial の `m3/convert.rb`）が関数を 3 つに分けます。数は 12/06 08:36 JST の変換の出力（`m3/convert.out`）です。

| 種類 | 数 | 形 |
|---|---|---|
| 核（core） | 333 | koruby の形のまま。`korb_value *slots` と `korb_ref` を持つ |
| 普通の C（natural） | 2,121（変換した）+ 2,911（slots を使わず、そのまま） | slots なし、`korb_ref` なし |
| legacy | 541 | 引数は普通の C、本体は koruby のまま |

ほかに、手で直したものが関数 1（参照の引数に書き戻す）とマクロ 30 あります。

### 核
- node.def の評価関数、`(CTX *, NODE *, korb_value *slots)` の形の関数、呼び出し元が積んだ値を読む関数（send・invoke・yield）。
- 呼ぶ側がカーソルの位置（`slots[0..]`）に置いた入力を読む関数（`convert.rb` の `INPUT_AT_CURSOR`）。
- NULL にできるカーソルを取る fprint の一群（`NULLABLE_CURSOR`。NULL は「Ruby を呼ばない」の意味）。
- `korb_entry_call`。呼び出し元の call 命令を dispatcher の直接呼び出しに書き換えるので、引数の形が dispatcher と同じでないといけません（AOT で引数が 1 つずれて self=0 になった、trial M4）。
- ここでの `slots` は Ruby の frame を置く値スタックのカーソルです。send は `korb_send_sp` のように `_sp` の付いた名前になります。

### 普通の C
- 引数の `slots` を外し、`korb_ref` は `korb_value` に、`KORB_REF_GET(x)` は `x` に、`SLOTS_PUSH(slots, e)` は `e` にしたものです。
- 普通の C から送るときは `korb_send(c, recv, mid, line, argc, argv)` など 4 つ（`korb_send`・`_vis`・`_impl`・`_impl_vis`）を使います。受け手と引数を `c->slots_top` から値スタックに積んで `_sp` 版を呼び、戻るときに `c->slots_top` を入口の値に戻します（`node.h`）。

### legacy
- 本体の先頭が `KORB_LEGACY_ENTRY(c); korb_value *slots = c->slots_top;` で、koruby の本体のまま値スタックを作業場所に使います。
- 印は `/* COKORUBY-LEGACY(m3): 理由 */`。理由の語は `cursor-io`（カーソルの位置で値をやりとりする）、`calls-core:<関数>`、`slots-as-data:<関数>`（slots をデータの番地として渡す）、`left:<残った箇所>` などです。
- 後で 1 つずつ普通の C に直す予定です。
- カーソルの位置で値をやりとりする関数は、呼ぶ側も呼ばれる側も legacy にします（書く前に読む slot があれば、入力か出力かを見分けずに両方）。gcc の `-Wuninitialized` で見つかったのがきっかけです（trial M3）。

## 3. 値スタックと node の子

- frame・ローカル変数・frame のヘッダ・呼び出しの引数は koruby と同じく値スタックに置きます。
- node の子のうち koruby で `korb_ref x@eval` だったもの（演算子の左辺、splat の配列など。GC から守るためだけに slot に置いていた値）:
  - `STAGE=0`（既定）: C のローカル `_c_x` で受けて、本体に `korb_value` で渡します。欄の確保（`slot_count`）は残すので、frame の位置と parser の計算は koruby と同じです。欄に書くのは、積んだ欄を受け手として読む核の関数を呼ぶ直前だけです（二項演算の遅い経路、class / module 本体、splat、`yield *a` など 25 node・32 か所、trial M3b）。
  - `STAGE=1`: koruby と同じく欄に書き、欄から読んだ値を本体に渡します（`cokoruby_gen.rb` の `stage_children?`、環境変数 `COKORUBY_STAGE`）。比較のために残しています。
- メソッドの引数（`@eval_all`）は今も値スタックに積みます。積んだ場所が呼ばれた側の frame になるためです。

## 4. カーソルの発行

koruby では `c->slots_top` を書くのは確保の関数だけでした。cokoruby では、**核・legacy から普通の C の関数を呼ぶ前に、必ずカーソルを発行します**（`KORB_PUBLISH(c, p)`、`context.h`）。

- GC は値スタックを `c->slots_top` まで走査します。発行しないと、まだ使っている欄が根から外れます。
- 普通の C の send と legacy の本体は、`c->slots_top` から上を使います。発行しないと、使っている欄に重ねて書きます。
- 新しい欄を作らずに koruby の `c->slots_top` を使うのは、Fiber・スレッドの切り替えで退避・復元する仕組みがすでにあるためです。
- 先頭を戻す: 普通の C の send は戻るときに入口の値に戻し、legacy の本体は `KORB_LEGACY_ENTRY(c)`（gcc の cleanup 属性）で戻します。戻さないと、ループで呼ぶたびに先頭が登り、値スタックの端を越えました（trial M3 の不具合）。
- `-DCOKORUBY_CHECK_PUBLISH` でビルドすると、値スタックの外（`[slots - 4, slots_limit + 4096]` の外）への発行で abort します。C のローカル配列の番地を発行していた不具合（`korb_str_parse_c_num`）はこれで見つかりました。

## 5. 保守的な根の走査

入口は `context.h` の `AROH_VISIT_ROOTS`、保守的な部分は `builtins/fiber.c` の `korb_cons_*` です。

- `korb_cons_range(lo, hi)` は範囲の 8 バイトごとに `aro_gc_object_containing`（`runtime/precise_gc/gc_mark.c`）に「この番地を含むオブジェクト」を聞き、当たれば印を付けます。
  - **内側の番地も認めます。** C のローカルに `korb_ary_ptr(a)` のような中身の buffer へのポインタだけが残ることがあるためです。
  - オブジェクトは動かないので、語を書き直しません。
  - 値スタックも語ごとに引くので、そこに置くものが正しい形の値である必要はありません。
- 走査する範囲:
  1. 走っている値スタック `[c->slots - 4, c->slots_top)`。`[slots_top, high water)` は 0 にします（koruby と同じ）。
  2. 止まっている値スタック: Fiber が走っている間の main の値スタック、止まっている Fiber の `[vslots - 4, vslots_top)`、止まっているスレッドの `[saved_base - 4, saved_top)`。それぞれ上は 0 にします。
  3. 走っている C スタック: noinline の `korb_cons_cstacks` の中で `setjmp` してレジスタをその frame に吐き出し、そこからスタックの上端まで。
  4. 止まっている C スタック: 止まっている Fiber の `fsp`、Fiber を resume した側の sp（`*resume_uctx`）、ほかのスレッドの `fsp`。`korb_fctx_switch` は callee-saved のレジスタを積んでから sp を保存するので、`[sp, 上端)` にレジスタも入ります。
     上端は、sp が入るスタックを探して決めます: プロセスのスタック（起動時に記録した `cstack_main_lo` / `cstack_main_hi`）、Fiber・スレッドの `cstack + KORB_FIBER_CSTACK_BYTES`。どれにも入らない sp は abort します。
  5. CTX が malloc で持つ配列 `hash_outer`・`seteq_pair`。
  6. VM・CTX の表（定数・キャッシュの値など）は koruby と同じく正確に辿ります。
- 対応していないもの:
  - ucontext による切り替え（CET の shadow stack が有効なとき）。レジスタがヒープの `ucontext_t` に入るので、止まっている文脈があると abort します。
  - `mark` 以外の GC。`aro_gc_object_containing` を持つのは `gc_mark.c` だけです。

`gc_mark` はページと大きなオブジェクトを 16 KiB 境界で確保し、ページの先頭から持ち主を引く表を持ちます（trial M1）。この変更で、koruby を GC=mark で動かしたときの `uniprop_forms_1125p2` が手元で 3 回ずつ +1.4〜3.8% になりました。原因は確かめていません。koruby の GC=mark と cokoruby は同じ `gc_mark` を使うので、両者の比較には効きません。

## 6. 確かめ方

- koruby と同じ STRESS（`BARUBY_GC_STRESS`）で走らせます。保守的な走査の取りこぼしは、`gc_mark` が解放したオブジェクトを再利用したときに壊れる形で出ます。
- `mark` には PURGE がないので、古い番地の読みはその場では落ちません。
