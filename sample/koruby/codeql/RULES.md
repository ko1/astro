# koruby の CodeQL 検査: 各ルールが何を調べているか

README.md は各ルールの経緯（どの不具合から来たか、件数の推移）を書いている。この文書は、各ルールが
**何を違反とし、何を違反としないか、何が見えないか**を文章で書く。クエリを変えたらここも直す。

## 前提: koruby の GC と「古い値」

- GC は動かす（copy / copy_gen が既定）。GC が直すのは根（`slots[]`、`korb_ref` の cell、VM の表など）にある値だけで、
  C のローカル変数・C の配列・式の途中の一時値に写した `korb_value` やオブジェクトへのポインタは直さない。
  GC の後にそれを使うと、移動前の場所を読む（「古い値」）。
- 文字列のバイト列や配列の要素の領域（`KorbStrBuf` / `KorbArrayItems`）も動く。そこを指す生ポインタ（borrow）は
  次の確保までしか有効でない。
- 世代別 GC（copy_gen など）では、古い世代のオブジェクトに若い値を書いたら write barrier で知らせる。
  知らせる相手（holder）は、その辺を走査するオブジェクトでなければならない。

## 土台: 「GC が起きうる」の判定（nogc.qll・gc_outcome.qll）

ほとんどのルールが共有する判定。

1. **GC しうる関数**（`mayGcFnNogc`）: `korb_alloc` か `aro_gc_collect` に、直接の呼び出しを辿って届く関数。
   関数ポインタ経由の呼び出しは、次のものを除き「GC しうる」と数える。
   - 1 要素の構造体 `T { fn }` の `fn` を通る呼び出し。`T` は `ARO_NOGC_FN(T, f)`（f を nogc_fn.ql が検査）か
     `ARO_NOGC_TRUST(T, p)`（中が見えない相手を信じる）でしか作れない。
   - `NodeKind` の hash / hopt / walk / specializer / dumper と `node_walk_fn_t`（入る関数を nogc_kind.ql が全部検査）。
   - `_Generic(...)(...)` と `(a, f)(...)`: 呼び先が決まっているので直接の呼び出しとして辿る。
2. **呼び出しの GC がどこから見えるか**（gc_outcome.qll。古い値のルールだけが使う）。次の場合は、呼び出しの直後ではなく
   特定の枝でだけ GC があったとみなす。
   - 例外を作るときだけ確保する関数: 関数が `KORB_NORMAL` を返しうるかを返り値の出どころから計算し、「GC してから正常に返る」
     ことのない関数を、すぐ次の文 `if (UNLIKELY(r.state != KORB_NORMAL)) return r;`（UNWRAP / CHECK を含む）で調べて
     返しているなら、GC は異常の枝の上だけ。
   - true を返す途中でだけ確保する bool 関数を `if (f(..)) return ..;` で呼ぶなら、GC は then の枝の上だけ。
   - `cs->disabled = true` … `= was` の間の確保は GC しない。
   - scratch の引数（`slots` など）に NULL を渡したとき、呼び先がその引数の NULL では GC しないなら、その呼び出しは GC しない
     （印字系の `korb_fprint_to_s` / `korb_fprint_inspect`。`if (slots)` の下でだけ Ruby を呼ぶ）。

## A. GC をまたいだ古い値（C のローカル）

共通の考え方: 「種」（追い始める値）を決め、そこから制御フローを辿って、GC の後にその**同じ定義**の値を使う場所を違反とする。
読み直し（同じ変数への新しい代入）、`&v` を渡す呼び出し（呼び先が根付けて書き戻す）で追跡は切れる。
`if` の合流（φ）を越えた使用も見る（value_after_gc を除く）。共有の到達判定は gc_reach.qll の `Stale<seed>`。

違反としないもの（gc_reach.qll。value_read / param / parked / objptr / result_value に共通）:
- 即値と分かる値: `ID2SYM` / `LONG2FIX` / `INT2FIX` / `KORB_SPECIAL`（とその `?:`）で作った値は種にしない。
  `v = KORB_NOT_REF(v)` の後も種にしない（`-DKORB_STALE_CHECK` で実行時に検査される主張）。
- タグだけを読む使い方: `FIXNUM_P(v)` などのタグのマクロ、定数との `==` / `!=`、`(void)v`。
- 動かないと分かった枝: `FIXNUM_P` / `SYMBOL_P` / `FLONUM_P` / `KORB_SPECIAL_P` / `== 定数` / `KORB_CLASS_P` が成り立つ枝の上の
  GC と使用。`if (o != KORB_NIL) o = 読み直し;` の else の辺では追跡を切る。**クラスはピン領域にあって動かない前提**
  （copy / copy_gen。ピン領域の無い backend では成り立たない）。
- 定義の式の中の GC: `v = c ? f() : g()` の f / g の GC（SSA の定義点が `?:` にあり、CFG では枝より前に来るため）。
- 定義した呼び出し自身の GC: `RESULT r = f();` の f の GC は r ができる前。gc_outcome.qll がそれを異常の枝の上に置いても数えない。
- `r.value = slots[i]`: RESULT の値の読み直しとして追跡を切る。

| ルール | 種（追い始める値） | gate |
|---|---|---|
| value_after_gc | GC しうる関数が返した `korb_value` を入れたローカル | 0 件 |
| value_read_after_gc | 定数でない式で初期化・代入した `korb_value` のローカル（const も） | 上限 40 行 + 場所の一覧 |
| param_after_gc | `korb_value` の引数（関数の入口から） | 上限 37 行 + 場所の一覧 |
| parked_param_after_gc | 関数自身が `slots[i] = p` / `*q = p` と置いた引数（置いた所から） | 上限 1 行 + 場所の一覧 |
| objptr_after_gc | `VAL2*` / `SELF_*` マクロで取ったオブジェクトへのポインタのローカル | 上限 0 行 |
| addr_value_after_gc | `&v` を渡した呼び出しが書き戻した `korb_value`（その呼び出しの後から） | 0 件 |
| result_value_after_gc | 定数でない式で定義した `RESULT` のローカル（使用は `.value` の読みだけ） | 上限 13 行 + 場所の一覧 |

- **value_after_gc**: 最初のルール。種が狭い（GC しうる呼び出しの戻り値だけ）代わりに誤検出が無く、0 件を要求する。
  φ は辿らない。gc_outcome.qll の枝の区別も使わない（呼び出しはすべて GC 点）。
- **value_read_after_gc**: 種を「定数でない korb_value 式なら何でも」に広げたもの。スロット・引数・構造体から取り出しただけの値を
  GC の後に使う形はこれで出る。静的には即値か heap 値かを決められないので上限で持つ。残りの行は読んだうえで不具合でないもの
  （README §7b）。
- **param_after_gc**: 一度も根付けない引数を GC の後に使う形（`korb_open_args_hash` の SEGV）。
- **parked_param_after_gc**: 関数が「根付けが要る」と知って slot に置いたのに、置いた後で元の引数を使う形（`"s" == obj` の SEGV）。
- **objptr_after_gc**: `KorbRange *r = VAL2RANGE(v)` を GC の後に使う形。オブジェクトは動くがポインタは動かない。
- **addr_value_after_gc**: `korb_responds_to_coerce_p(&v)` のように書き戻された値。value_read は `&v` の呼び出しで追跡を
  終えるだけで、そこから始めないので、別に追う。使用は普通の読みと、`*p` を読む呼び先への `&v`。メソッド探索の `out_def` /
  `front_out`（クラス）は追わない。書き戻した呼び出し自身の GC は数えない（書き戻しは GC の後）。
- **result_value_after_gc**（2026-12-05）: `RESULT r = f(..)` の `r.value` を GC の後に読む形。C のスタック上の構造体の中の値も
  GC は直さない。加えた日に `korb_dispatch_cfunc_traced` が本物だった（TracePoint の :return hook が Ruby を走らせた後、
  例外の backtrace を移動前の場所に書いた。GC STRESS で SEGV。857714682）。`return r;` のように RESULT を丸ごと渡す使用は見ない。

## B. GC をまたいだ古い値（名前の無い場所）

- **local_value_array**: C のローカル配列 `korb_value a[N]`（const も）を、GC しうる関数に引数として渡す呼び出し。GC は C の
  スタックを見ないので、呼び先が確保してから `a[i]` を読むと古い。呼び先が実際に確保の後に読むかは見ない（渡しただけで数える）。
  受け取った argv を確保の前に根付ける `korb_yseq_call` / `korb_symproc_yield` は除く。上限 7 行（即値だけの配列など）。
- **unsequenced_gc_arg**: 1 つの呼び出しの引数リストに、(a) GC しうる呼び出しを含む引数と、定数でない `korb_value` の読みが
  同居している、または (b) korb_value を返す GC しうる呼び出しが 2 つある。C は引数の評価順を決めないので、読みが先に起きると
  移動前の値が渡る。順序は見ず、同居だけを問う。`c ? a : b` の型が `long` になる場合も中を見る。0 件。

## C. 生ポインタ（borrow）

borrow とは、`KorbStrBuf::data` / `KorbArrayItems::data`（`data_priv`）の読み、または `ARO_BORROW` を付けた関数の戻り値。
変換・ポインタ演算・`&p[i]`・ポインタのローカルへの写しを辿って追う。

- **borrow_after_gc**: borrow をローカルに持ち、GC しうる呼び出しの後で同じ定義を使う。読み直し（新しい代入、ループで同じ文に
  戻ること）で切れる。φ は辿らない。0 件。
- **borrow_into_gc_call**: borrow を引数として渡した呼び出しで、呼び先が「GC しうる呼び出しの後にその引数を読む」もの
  （`korb_str_new(c, s, korb_str_ptr(t), n)` 型）。呼び先の中は、引数とそこから写したポインタのローカルを辿り、さらに
  別の関数へ渡せばその先も見る。`if (p)` のような判定だけの使用は読みとしない。`korb_io_wr_p` は設計上 GC の前に写す
  ので除く。0 件。
- **interior_encapsulation**: `data` / `data_priv` の直接の読み書きが `ARO_BORROW` の関数の外にある。表現を accessor だけで
  変えられるようにするための規則で、上限 0（新しい違反を禁じる）。
- **borrow_escape**: `ARO_BORROW` でない関数が borrow を返す、または構造体のフィールドやグローバルに入れる（呼び手が寿命を
  知らずに持つ）。0 件。
- **aro_borrow_unused**: `ARO_BORROW` を付けたのに payload にも他の accessor にも触らない関数（付け間違いで、
  interior_encapsulation を免れ、呼び手に誤検出を出す）。0 件。

## D. 「GC しない」と申告した関数ポインタ

- **nogc_fn**: `ARO_NOGC_FN(T, f)` の f が GC しうる、または関数名でない。`T.fn` への、マクロの外での代入（0 以外）。0 件。
- **nogc_kind**: `NodeKind` の 5 つの欄に入る関数、`node_walk_fn_t` になる関数（引数・初期化・代入）が GC しうる（BAD）、
  または名前の付いた関数でない（UNCHECKED）。同じ型の引数をそのまま渡すものは検査済みとして扱う。0 件。

この 2 つが通ることで、土台の閉包がこれらの関数ポインタを「GC しない」と数えてよくなる。

## E. write barrier（世代別 GC）

- **wb_holder_buffer**: `aro_gc_store` / `aro_gc_store_bulk`（`ARO_STORE` / `ARO_STORE_BULK`）の holder が payload buffer
  （`KorbArrayItems *` / `KorbStrBuf *`、またはそれを返す関数の戻り値）。buffer は自分では走査されず持ち主が走査するので、
  印が無駄になる。0 件。
- **side_table_wb**: クラスが malloc 領域に持つ辺（メソッド項目の owner / super_owner / dm_proc / refine_set / def_cref、
  cmc の def_class、mro_c / cmc / methods、項目まるごと、`k->methods[n] = m`）と、終わったスレッドの辺（korb_thread の
  args / blk / … 12 欄。`&t->field` を受けた引数を通す書き込みも）への書き込みで、前後どちらにも barrier
  （`KORB_SIDE_WB`・`korb_class_method_slot`・`KORB_SIDE_ROOTED`）が無いもの。barrier と書き込みの間に GC しうる呼び出しが
  あるものも違反（minor GC が印を先に消す）。定数の書き込み、C のスタック上の構造体への書き込みは除く。0 件。
- **edge_store_nowb**（2026-12-05）: GC オブジェクト（先頭が `AroObjectHeader` の struct）の `ARO_GC_EDGE` 付きのフィールドへの
  `o->f = v`（`ARO_STORE` を通らない書き込み）。定数は除く。VM の表（`korb_vm` / `korb_privconst`）は毎回 root として走査されるので
  対象外。audit build（`ARO_GC_WB_AUDIT` でこれらのフィールドを const にする）を回さなくても release の木で検査できる。0 件。

## F. GC の走査そのもの

- **scan_case_type**: 型の tag で分ける switch（`KORB_OBJ_<X>`）の case から（fallthrough を含め）辿り着く範囲で、switch の対象を
  `Korb<X> *` 以外の struct に cast している（名前の対応で判定。`VALUE_ARRAY` は `KorbArrayItems`）。0 件。
- **scan_interior_after_visit**: 走査が `&X->f` を辺として訪れた後、`X->f` をアドレスとして使う（`*`・`[]`・`->`・演算・
  呼び出しへの引数）、または `X->f` を読む関数に X を渡す。滑らせる compactor では中身がまだ古い場所にあるので、
  `ARO_GC_INTERIOR_AT` から取る。0 件。
- **weak_walk_contents**: 弱参照の掃除（`korb_weak_walk` / `korb_cext_weak_walk` と、そこから呼ぶ `*_sweep` / `*weak*`）で、
  GC オブジェクトのフィールドを `aro_gc_finalize_contents` から来ていないアドレスから読む。0 件。

## G. 文字列の coderange

- **str_write_cr**: 読み用の accessor（`korb_str_ptr` / `korb_str_data`）から来たポインタを通して書く（代入・`++`・memcpy などの
  書き込み先・書き込む呼び先への引数、呼び先は推移的に）、または `KorbString::len` を専用の関数の外で書く。cached coderange が
  古いまま残るので、`korb_str_ptr_w` / `korb_str_set_len` などを使う。0 件。

## H. gate の外

- **maygc**: GC しうる関数の一覧（DB と呼び出しグラフの確認用）。
- **explain_stale**: 古い値のルールの行ごとに、定義と使用の間の GC 点を出す（仕分け用）。
- **value_param**: 全引数を種にした旧い試み。終わらないので gate に入れていない（param_after_gc が代わり）。

## 自己テストと gate

run.sh は各ルールをまず fixture（`test/*.c`）に流し、決まった件数（BAD の数）が出ることを確かめてから、koruby の DB に流す。
fixture の件数が変わればクエリが壊れたとみなして落ちる。koruby の DB では「0 件」か「上限以下」を要求する。
上限のあるルールは、件数に加えて、行の（ファイル, 関数, 変数）が `baseline/<クエリ>.txt` の一覧にあることも要求する
（2026-12-05。行番号は動くので入れない）。一覧に無い場所が出たら落ちる。読んで不具合でないと分かったものだけ一覧に足す。
一覧にあって出なくなった場所は表示だけするので、一覧から消す。
koruby の DB を作る前に prism を trace の外でビルドする。prism は libc と同じく本体の無いライブラリとして扱う
（中の関数ポインタの呼び出しは koruby が設定しない callback と、AST を辿るだけの `kp_*_visit`）。

## 不足の検討（2026-12-04）

上の説明を書きながら「どの種類の誤りがどのルールにも引っかからないか」を挙げ、測れるものは koruby の DB
（26c9c5538、copy_gen）に調査用のクエリを流して確かめた。クエリと出力は
`~/ruby/src/trials/2026-12-04-codeql-rules-review/`（q/・out/）。

### 確かめて、穴ではなかったもの

- **GC の入口**: 閉包の起点は `korb_alloc` / `aro_gc_collect` の名前だけだが、`korb_alloc` を通らない確保
  （`korb_alloc_nofill_inl`、`korb_alloc_class` のピン領域、C 拡張の `rb_string_ptr`）も backend の中で
  `aro_gc_collect` に届くので、8 か所すべて「GC しうる」に数えられていた（entries.ql）。ただしこれは DB に入っている
  backend（copy_gen）での話。
- **C のグローバル変数の korb_value**: ファイルのスコープにも関数内の static にも無い（grep）。規則は無いが、今は該当なし。
- **plain cast で取ったオブジェクトのポインタ**（`(KorbString *)(uintptr_t)v` を GC の後に使う。objptr は `VAL2*` しか見ない）:
  0 行（cast_ptr.ql）。

### 規則が無く、今は該当なし（または意図した例外だけ）のもの

- **ふつうの書き込みの write barrier**: 世代別 GC のルールは holder の型（wb_holder_buffer）とクラスの外の辺（side_table_wb）
  だけで、「GC オブジェクトのフィールドに barrier 無しで書く」こと自体は検査していない（実行時の audit build と
  ARO_GC_VERIFY_WB が別にある）。調べると、GC オブジェクトのフィールドへの barrier 無しの書き込みは 10 行で、すべて辺でない
  フィールド（Fixnum だけの `KorbEnumerator::size`、タグ付きの id）（heap_store_nowb.ql）。要素の accessor（`korb_ary_ptr` 等）
  を通した書き込みは 15 行で、すべて意図したもの（同じ配列の中の並べ替え、Fixnum、作った直後の配列、タグ付きの弱参照）で、
  それぞれコメントがある（elem_store_nowb.ql）。
- **C のスタック上の構造体に入った korb_value**: 古い値のルールの種はスカラーのローカルだけなので、`RESULT r` の `r.value`
  を GC の後に使う形は見ていない。`r.value = slots[0]` の読み直しを再定義に数えて測ると 8 か所で、読むと全部誤検出
  （条件の相関 5: 受け手が Array / Hash なので凍結検査は raise しかしない・凍結済みと分かった self の検査も同じ・
  `ok` が偽の経路は確保しない・入口の `KORB_STR_MODIFY` で chilled が解けている、異常の枝で例外を読む 2（下の「規則の作りの癖」）、ピン領域のクラス 1）
  （result_value_stale.ql）。**訂正（2026-12-05）**: この調査は呼び出しで定義した RESULT だけを種にしていて、`?:` で定義した
  `korb_dispatch_cfunc_traced` の r を見ていなかった。gate に入れた result_value_after_gc（定数でない定義なら何でも）がそれを見つけ、
  本物だった（上の A）。RESULT 以外の構造体（`korb_sortctx`、`korb_method`）は 5 行で、GC しない経路かクラス。
  String#replace は一度本物と見て、STRESS 1/7/64 と ARO_GC_MAJOR_EVERY=1 で再現しなかったのち、入口で chilled が解けている
  ことを読んで撤回した。

### 見えていない（測ったが読み切っていない）もの

- **borrow を `if` の合流の後で使う**: borrow_after_gc は φ を辿らない（value_read_after_gc は辿る）。辿らせると 287 行
  （borrow_phi.ql）。File.read などの `path` 7 行は、GC するのが「コピーを返すとき」だけで誤検出。sprintf
  （`korb_str_format_at`）の `fmt` 99 行は、生のポインタを持つのが malloc が失敗したときだけで、そのときは GC する変換を
  飛ばすので誤検出。sprintf の `args` 180 行は、読んだ範囲では「呼んだ関数が Ruby を走らせたと返したときだけ読み直す」
  （`TRY_NAMED` の `_nr == 2`）形だったが、全部は読んでいない。

### 規則の作りの癖（誤検出・見逃しの元）

- **上限（ラチェット）は行の数で比べていた**: 既存の行が 1 つ消え、新しい本物が 1 つ増えると通ってしまった。
  2026-12-05 から（ファイル, 関数, 変数）の一覧でも比べる（上の「自己テストと gate」）。
- **誤検出の大半は条件の相関**: 「この分岐では GC しない」「この型の受け手では凍結検査が raise しかしない」「この返り値の
  ときだけ GC した」を、クエリは関係づけない。gc_outcome.qll は RESULT の state と bool の返り値の 2 つの形だけを教えている。
- **呼び出し自身の GC を異常の枝へ移す規則は、その呼び出しの結果を種にすると誤検出を出す**: `RESULT sr = f(); if (sr.state
  != KORB_NORMAL) { VAL2EXC(sr.value) … }` で、f の GC は sr ができる前なのに、異常の枝の上に置かれる。addr_value_after_gc
  では呼び出し自身の GC を数えない形で避けている。2026-12-05 に gc_reach.qll の共通の規則にした（ownCallGc）。
- **クラスは動かない前提**: ピン領域の無い backend で gate を回すなら、KORB_CLASS_P の枝・`out_def` を外す規則を見直す。
- **見ていないもの**: 複数のスレッド（他のスレッドの GC がいつ割り込めるか）、C 拡張（cext.c の K() / W()）の中の値の扱い。

### 対応（2026-12-05、ko1 の判断「おすすめで」）

- 上限のあるルールを場所の一覧でも比べる（value_read 10・param 17・parked 1・local_value_array 6・result_value 6 か所）。
- result_value_after_gc を足した（上限 13 行）。足した日に本物 1 件（`korb_dispatch_cfunc_traced`、修正 857714682、
  テスト rubyharness t/hand/trace_cfunc_raise_gc_1205.rb）。
- edge_store_nowb を足した（0 件）。
- borrow の φ（287 行）は足していない（誤検出が大半で、上限の一覧が大きくなるだけ）。
- 付随: borrow_into_gc_call が sp3 で 3 件・手元で 0 件だった件（todo）は、trace したビルドが libprism.a を作り直すかどうかで
  prism の関数ポインタ呼び出しが DB に入るかが変わっていたため。prism を trace の外でビルドするようにした（run.sh）。
