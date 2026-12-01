# koruby_precise の GC・frame・slots（現行の設計、2026-11-26）

この文書は、koruby_precise が値をどこに置き、GC がそれをどう見つけ、frame がどう積まれるかを、**今のコード（astro master e9643864e）に合わせて**書いたものです。
2026-12-01 に GC の部分を監査し、master 9b4aa62f4 に合わせて直しました（根の数え方・ピン領域と隔離・ephemeron・PURGE が copy だけで効くこと・落とし穴 4 行）。framework 側の規約は `docs/gc_design.md` が正です。
koruby の実装を読む人と、同じ考え方を別の言語（ASTrust / saruby など）で使う人の両方を読者にしています。
「なぜそうしたか」「必ず守ること」「実際に踏んだ落とし穴」を中心に書き、細部はコードの位置を示します。

古い設計文書（v1 の `rooting_guide.md`・`closure_sp_model.md` など、2026-06 まで）は 2026-11-26 に消しました。v2 の設計の経緯は `v2_design.md` §0（v1 の失敗の総括）に残っています。

## 1. 全体像

- **値**は 1 語のタグ付き値（`korb_value`）です。Fixnum・Symbol・nil / true / false などは即値、それ以外はヒープのオブジェクトへのポインタです。
  ヒープのオブジェクトはどれも先頭に `AroObjectHeader`（型の番号と GC の印）を持ちます（`context.h`）。
- **GC は正確（precise）で、オブジェクトを動かします（moving）。** 既定の backend は世代別のコピー GC（`copy_gen`、`Makefile` の `GC ?= copy_gen`）です。
  ほかに 14 種の backend をビルド時に選べます（`runtime/precise_gc/gc_*.c`）。koruby 側のコードは、どの backend でも同じ規則で書きます。
- **GC が根（root）として見るもの**は 2 つです（`context.h` の `AROH_VISIT_ROOTS`）。
  1. 値スタック（**slots**）の生きている範囲 `[c->slots - 4, c->slots_top)`。止まっている Fiber / スレッドの値スタックも含みます。
  2. VM と CTX が持つ表（トップレベルの定数・グローバル・特殊変数・各種キャッシュの値・C 拡張のハンドルなど）。
  ピン領域（§6）は根ではありません（2026-12-01 の監査で訂正。以前の版は根に数えていました）。クラスの持つ定数の行は ephemeron です（§7）。
- **C のローカル変数は根ではありません。** これが最も大事な規則で、以下の多くはここから来ています。

### なぜ正確で、しかも最初から動かす GC なのか
- 保守的な GC（C のスタックを推測で走査する）では、根の取りこぼしが表に出ません。たまたま生きていて、たまたま動かないからです。
  koruby の前身（v1）は、そうした取りこぼしを抱えたまま大きくなり、後から動かす GC にしたときに、同じ種類の不具合が大量に出ました（`v2_design.md` §0）。
- 最初から動かす GC で書くと、取りこぼしはその場で壊れて見つかります。STRESS（後述）でほぼ毎回の確保で GC を起こせば、見つかるまでの時間も短くなります。

## 2. slots（値スタック）の ABI

すべての関数は `CTX *c` と `korb_value *slots` を受け取ります。`context.h` の冒頭の 3 つの不変条件がすべての基本です。

1. **`slots` は「最初の空きの slot」を指すカーソル**です。生きている値はその下にあり、上は呼ばれた側の作業領域です。
2. **`c->slots_top` を書くのは確保の関数（`korb_alloc` とその仲間）だけ**です。確保する時に「ここまでが生きている」と公開し、GC はそこまでを走査します。例外は値スタックを切り替える所（Fiber / スレッドの切り替え、`builtins/fiber.c`・`thread.c`）と、C 拡張の入口（`builtins/cext.c`）です。
3. **GC が起きうる所をまたいで、素の `korb_value` を C のローカルに持たない。** 生き残らせる値は slot に置き、`korb_ref`（slot への参照）を通して読み書きします。

道具は次のとおりです（`context.h`、`runtime/astro_ref_template.h`）。
- `korb_ref` / `korb_slice`：slot（または slot の並び）への参照。`KORB_REF_GET(r)` で今の値を読みます。GC で動いた後も、slot の中身は GC が書き直すので正しい値が読めます。
- `SLOTS_PUSH(slots, v)`：カーソルの位置に v を置き、カーソルを 1 つ進め、その slot の `korb_ref` を返します。カーソルは値渡しなので、関数から戻れば自然に「pop」されます。
- `RESULT`：値と状態（正常・return・raise・break など）の組です。`UNWRAP(r)` は正常なら値を取り出し、そうでなければ呼んだ側に `RESULT` をそのまま返します。`CHECK(r)` は値を捨てる版です。手で `if (r.state != ...) return r;` と書くのは禁止です。

### 必ず守ること
- GC が起きうる呼び出し（確保、Ruby のメソッド呼び出し、ブロックの呼び出し、警告など Ruby のコードを走らせうるもの）の**後では、値を slot から読み直す**。呼び出しの前に取ったポインタは、動いた後の古い番地を指しています。
- 呼び出す側が作業領域に使う slot に、自分の値を置かない。`slots` をそのまま渡すと、呼ばれた側は `slots[0]` から上を自由に使います。値を守りたければ、カーソルを進めた位置（`slots + 1` など）を渡します。
- CTX のフィールド（`c->def_definee` など）を「本体を走らせる間だけ別の値にする」ときは、元の値を C のローカルに退避しない。本体の途中で GC が走ると、退避した古いポインタを書き戻すことになります。退避先は GC が走査する場所（cref のスタックなど）にします。

## 3. frame（メソッド・ブロックの活性化）

frame は slots の上に積まれます。**ヘッダはローカル変数の下に置き、ローカル変数の上には何も置きません**（`node.h` の "design A bottom header"）。

```
            ... 呼ばれた側の作業領域 ...
base[n-1]   ローカル変数 n-1
  ...
base[0]     ローカル変数 0（引数は先頭から）
base[-1]    self（ステージした受け手をそのまま使う）
base[-2]    EP：開いている closure の env（なければ 0）
base[-3]    link：呼び出し元の位置（backtrace と __method__ のため）
base[-4]    identity：この frame が何か（KORB_FID_METHOD / BLOCK / MAIN / CFUNC のタグ付き）
```

- 呼び出しのノードは、受け手と引数を slots に並べる（ステージする）ときに、ヘッダの 3 語（`KORB_FRAME_HDR`）も一緒に確保します。引数はそのまま呼ばれた側のローカル変数になり、写し直しはありません。
- identity は「メソッドの `korb_method *` | 1」「ブロックの入口ノード | 3」のようにタグを付けた値で、GC の辺（edge）ではありません。
- link は「どこから呼ばれたか」を表す符号化した値で、backtrace を作るときだけ読みます。呼び出しのたびに行番号を書き込むことはしません（速い経路に書き込みを足さないため）。

### なぜヘッダを下に置くのか
- ローカル変数の上に何も無ければ、frame の終わり＝ローカル変数の終わりになり、呼ばれた側の作業領域がすぐ上から始まります。
- 受け手と引数をステージした場所が、そのまま self とローカル変数になるので、呼び出しで値を動かしません。
- v1 は frame の情報を C の構造体（偽の frame）に持っていて、それが根の取りこぼしと「sp が 2 本ある」問題の元でした（`v2_design.md` §0）。

### 必ず守ること
- 自分で frame を組み立てて呼ぶ（`korb_invoke_method` などに渡す）ときは、`base[-4]`・`base[-3]`・`base[-2]` の 3 語を自分でステージする。埋めてくれるのは identity と self だけの関数があります。
- frame の深さの上限は `slots_limit` で検査します（深すぎれば SystemStackError）。値スタックは CTX ごとに mmap した領域で、既定は 256 MiB（`KORUBY_SLOTS_BYTES` で変えられます）。

## 4. closure の env（ブロック・Proc が捕まえるローカル変数）

closure が外側のローカル変数を捕まえると、env（`KorbEnv`、`context.h`）ができます。env には 2 つの状態があります（`docs/v2_blocks_design.md`）。
- **open**：定義した frame がまだ生きている。`loc` が frame のローカル変数の先頭を指し、読み書きは frame の slots に直接行きます。frame 自身の書き込みと同じ場所なので、変更が正しく共有されます。
- **closed**：frame が戻った。ローカル変数は `vals`（別に確保した値の配列）に写され、そこを読み書きします。

`prev` が外側の env への鎖です。`loc` は GC の辺ではなく（open の間は slots が根）、`vals` と `prev` と `blk` が辺です。
env を閉じるのは frame が戻るときで、そのとき初めて写します。closure を作らないメソッドは、何も払いません。

flip-flop の状態は、メソッドの frame の隠しローカル変数に置き、ブロックからは外側のローカル変数と同じ道で届きます（CRuby の svar と同じく、起動ごとに初めから）。
Thread / Fiber を起こしたブロックの家（home）のメソッドの分だけは、CRuby の `root_lep` と同じ規則で、スレッドごとの置き場に移します（2026-11-26）。

## 5. ヒープのオブジェクトを書くときの規則

- オブジェクトの中で他のオブジェクトを指す欄には `ARO_GC_EDGE` を付けます。GC はその欄だけを辺として走査し、動いたら書き直します。
- **辺の欄への書き込みは `ARO_STORE(c, holder, &field, v)` を通します。** 世代別の backend ではこれが write barrier（古い世代から新しい世代への参照を記録する）になり、そうでない backend では普通の代入になります。
  点検用のビルドでは辺の欄が `const` になるので、`ARO_STORE` を通さない代入はコンパイルが通りません。
- 可変長の中身（Array の要素、Hash の対、文字列のバイト列）は、別のオブジェクト（`KORB_OBJ_VALUE_ARRAY`、`KORB_OBJ_STR_BUF`）に置きます。自分自身の中を指すポインタは持ちません（動いたときに直す相手が増えるため）。
- 確保の最小は 16 バイトです。コピー GC は動かした先の番地を中身の先頭 8 バイトに書くので、それより小さいと次のオブジェクトのヘッダを壊します（`korb_alloc_inl` のコメント）。

## 6. 動かないもの（ピン領域）

- **クラスとモジュールは、ピン領域（GC が走査するが動かさない領域、`runtime/precise_gc/gc_pinspace.h`）に置きます**（`korb_alloc_class`、2026-11-04 の 625d85501）。
  インラインキャッシュはクラスの番地を鍵にしているので、クラスが動くと GC のたびに全部捨て直す必要がありました（ActiveRecord で GC 後の再計算に 22% を使っていた。出典の計測は 2026-12-01 の監査で確かめていない）。ピン留めしてからは、GC でメソッドのキャッシュを捨てません。
- ピン領域は根ではありません。届かなくなったクラスの slot は**隔離**（quarantine）され、番地はすぐには再利用されません。隔離が `KORUBY_QUAR` 個（既定 16384）に達すると `korb_quar_release` が番地を鍵にするキャッシュ（inline cache・mcache・super の cache の登録表 `screg` ほか）を全部捨ててから、隔離を解きます（`context.h` の `KORB_GC_CACHES`）。
- ピン領域があるのは `GC=copy` と `GC=copy_gen` だけです（`ARO_GC_HAS_PIN_SPACE`）。ほかの backend ではクラスも動き、GC のたびにキャッシュを全部捨てます。
- ピン留めの前は、「クラス A が動いた跡の番地に別のクラス B が来る」ことがあり、番地だけを鍵にするキャッシュが STRESS 下で誤判定しました。動くオブジェクトの番地を鍵にするときは、世代（GC の回数）も鍵に入れる必要があります。

## 7. 弱い参照の表

GC の辺として数えずにオブジェクトを指す表（弱い表）は、印を付け終わった後（post-mark）に掃除します。掃除の入口は `korb_weak_walk`（`korb_runtime.c`）で、次のものが並んでいます。
- object_id の表、`ObjectSpace::WeakMap`、`ObjectSpace::WeakKeyMap`（C の表、2026-11-26）、finalizer、サブクラスの一覧、凍結文字列の表、ノードの表、MRO の逆引きの表（2026-11-26）、IO（捨てられた IO の fd を閉じる）、終わったスレッドの rep、Fiber、定数の行、C 拡張のハンドル（`korb_cext_weak_walk`）など。入口は `context.h` の `AROH_WEAK_WALK`。

**ephemeron**（「鍵が生きている間だけ値を生かす」行、95045024b）は別の入口 `korb_ephemeron_walk`（`AROH_EPHEMERON_WALK`）で、印付けの後・掃除の前に、届いた鍵の行の値を `aro_gc_ephemeron_mark` します。特異クラスと持ち主（`objivar`）、クラスが持つ定数の行、Fiber、置き換えられた `def`（orphan）、`define_method` / ブロックのノードの表がこれです。

掃除で行の object の**中身**を読むときは `aro_gc_finalize_contents` の番地から読みます（mark_compact は滑らせる前に掃除するため。CodeQL `weak_walk_contents.ql`）。行が別の寿命（ノードの単位）に結び付く表は、単位を解放するときにも行を消します（d63b09799: super の cache の登録表 `screg` が解放済みの単位を指したまま残り、`korb_quar_release` が解放済みのメモリに書いて SEGV）。

規則は 1 つです。**行が指すオブジェクトが死んでいれば行を捨て、生きていて動いていれば新しい番地に直す。** 印付けの間は行を辺として扱わないので、弱い表がオブジェクトを生かすことはありません。
値を強く持ちたい表（WeakKeyMap の値）は、値を 1 要素の Array（cell）に入れ、map 自身の `@cells` が普通の辺としてその cell を生かします。鍵が死ねば、掃除が行を捨てて cell を空にします（`context.h` の `korb_wkmap`）。

## 8. 実際に踏んだ落とし穴（年代順、月はおおよそ）

| いつ | 何が起きたか | 規則 |
|---|---|---|
| 2026-05 | 配列を伸ばすとき「古い中身を作業用のバッファに写す → 新しく確保 → 写し戻す」とすると、確保で GC が走ったときバッファの中のポインタが直らない（baruby_precise で先に踏んだ）。 | 確保してから写す。GC が見ない場所に、ポインタを一時的に置かない。 |
| 2026-05 | 番地を鍵にしたキャッシュが、動いたクラスの跡に来た別のクラスで当たってしまう。 | 世代を鍵に入れる（その後クラスはピン留め、§6）。 |
| 2026-05 | （v1）`ARO_ROOT_SCOPE_START` の直前に取った C のローカルが根に入らず、範囲の中の最初の確保で GC が走ると古い番地のまま。 | 範囲の中で確保する前に、slot に置く。 |
| 2026-06 | 反復の組み込み（map / each など約 120 関数）が、ブロックの self を素の値で C のローカルに持っていた。ブロックの中で確保が起きて self が動き、STRESS+PURGE で古い番地を読んで SEGV。 | self も slot に置き、`korb_ref` で読む。 |
| 2026-09 | 自分で組み立てた frame のヘッダ 3 語を埋めず、前の frame の残りを読んだ。 | ヘッダは自分でステージする（§3）。 |
| 2026-09 | root の走査で「使い回しの slot の残りを読まない」ために上限から上をゼロにしていたが、上限を GC の時点の最大で取ったため、その後もっと深く潜った分が直らないまま残った。 | 上限は mutator が実際に届いた最も深い所（`slots_high_water`）で取る。 |
| 2026-10 | `slots[0]` に値を置いたまま `slots` を渡し、呼ばれた側（警告を Ruby で送る）が `slots[0]` を作業領域に使って上書き。 | 守りたい値を置いたら、その上を渡す（§2）。 |
| 2026-11 | 単位（node unit）ごとに回収されるノードを、単位の外に写したら、回収後に同じ番地に来た別のノードと取り違えた。 | ノードを写す・付け替える変更は、eval / define_method / `KORUBY_NODE_GC=1` の STRESS で確かめる。 |
| 2026-10 | 世代別 backend で、要素バッファ（`KorbArrayItems`）を write barrier の holder にしていた。バッファは持ち主が走査するので、minor GC は若い値を見落とす。copy（barrier 無し）では見えなかった。 | holder は辺を走査する object（持ち主）。クラスの malloc の表に書いたら `KORB_SIDE_WB`（CodeQL `wb_holder_buffer` / `side_table_wb`）。 |
| 2026-11 | Ruby を呼ぶ・確保する呼び出しの後で、前に取った C ローカルを使った（Range#max の `r->rend`、Range#step の step、Enumerator の yielder が返す値。2026-11-30 の fix-19・20 ほか）。 | §2 の「後では読み直す」。直した後で CodeQL のラチェットが下がるかも見る。 |
| 2026-11 | `define_method` の Method#hash が Proc の番地から作られていて、GC で動くと hash が変わった（6612f660e）。 | 動く object の番地を「保たれるべき値」の元にしない。object_id の表の id を使う。 |
| 2026-11 | 起動前に kill したスレッドの rep が runq に残ったまま、GC の弱い掃除（`korb_thread_weak_walk`）が free した（6570fbd6b）。 | 弱い掃除が free するものを、他の表（runq など）が指していないか確かめる。 |

## 9. 確かめ方

- **STRESS**：`BARUBY_GC_STRESS=<n>`（`ASTRO_GC_STRESS` も同じ）で n 回の確保ごとに GC を起こします。`BARUBY_GC_PURGE=1` を付けると、`GC=copy` でビルドしたときだけ、捨てた古い領域を `mprotect PROT_NONE` にするので、古い番地を読んだ瞬間に SEGV します（静かに古い値を読み続けない）。
  **既定の `copy_gen` には PURGE が無く**、banner に ` PURGE` と出ても何もしません（2026-12-01 の監査で `runtime/precise_gc/gc_copy_gen.c` を読んで確認）。`make test-gc` と gate の STRESS は copy_gen の上で回るので、古い番地を読んでも SEGV にならず、古い値（コピー元に残った中身）を読むだけのことがあります。確定させたいときは `make GC=copy` の木で流します。
- **major を混ぜる**：STRESS はほぼ minor しか起こさないので、`ARO_GC_MAJOR_EVERY=1` で毎回 major にした回も流します（major だけがノードの単位と old 世代を辿る）。`ARO_GC_VERIFY_WB=1` は minor の入口で barrier の漏れを abort します（どちらも copy_gen のみ）。
- **間隔を変えて流す**：1 つの間隔は特定の時機しか突きません。2026-10 に間隔 64 だけで「問題なし」と報告した後、間隔 1〜63 では 63 回中 37 回出る不具合が見つかりました。`make test-gc` は間隔 64 と 17（と major GC を毎回にした回）を流します。koruby の gate はさらに 7 を加え、ノードの GC（`KORUBY_NODE_GC=1`）の構成も流します（gate の構成は 2026-12-01 の監査では確かめていない）。
  `KORUBY_NODE_GC` は 0 数えるだけ / 1 解放の代わりに `PROT_NONE`（検査用）/ 2 解放（既定）/ 3 major は頼むが数えるだけ（`node.c`）。
- **静的な点検**：`make codeql-check` が、`ARO_STORE` を通さない書き込みや、借りた値の持ち越しなどを CodeQL の規則で見ます。
- **差分テスト**：`~/ruby/rubyharness`（独立した repo、`RUBYHARNESS` で指す）の手のテストを CRuby master と比べます。既知の違いは `t/hand/KNOWN_FAIL.koruby` に一覧があり、gate は一覧に無い違いだけを退行として数えます。

## 10. コードの場所

| 何 | どこ |
|---|---|
| slots の 3 つの不変条件、`RESULT` / `UNWRAP` / `CHECK`、`SLOTS_PUSH` | `context.h` の冒頭と `korb_ref` の節 |
| 確保と公開（`slots_top`）、最小 16 バイト | `korb_runtime.c` の `korb_alloc_inl` |
| frame のヘッダ（base[-1..-4]）、identity のタグ | `node.h` の "Per-frame header cells" と `KORB_FID_*` |
| closure の env | `context.h` の `KorbEnv`、`docs/v2_blocks_design.md` |
| `ARO_STORE`、`ARO_WB_HOLDER`（`KORB_SIDE_WB`） | `runtime/precise_gc/gc.h`（`ARO_ROOT_SCOPE_*` もここにあるが、v2 の koruby は使わない） |
| 根・走査・弱い表・ephemeron の hook（`AROH_*`） | `context.h` の "GC contract macros" の節 |
| ピン領域と隔離 | `runtime/precise_gc/gc_pinspace.h`、`korb_runtime.c` の `korb_quar_release` |
| GC の静的な検査 | `codeql/README.md` |
| クラスのピン留め | `korb_runtime.c` の `korb_alloc_class` |
| 弱い表の掃除 | `korb_runtime.c` の `korb_weak_walk` |
| GC の backend | `runtime/precise_gc/gc_*.c`（既定 `gc_copy_gen.c`） |
| ノードの単位ごとの回収 | `node.c`（`KORUBY_NODE_GC`） |
