# koruby_precise — CodeQL GC-safety / encapsulation gate

Static checks that keep koruby's **moving-GC pointer rules** enforced.  koruby's
raw payload buffers (`KorbStrBuf` / `KorbArrayItems`) move when the GC runs, so a
raw pointer into them is only valid until the next allocation.  These queries,
plus the `ARO_BORROW` accessor discipline, make that safe by construction.

Design & rationale: [`../docs/c_ext_api_design.md`](../docs/c_ext_api_design.md) §4.1.
各ルールが何を違反とし何を見ていないかの文章での説明と、不足の検討は [`RULES.md`](RULES.md)。

## Run it after changes

```sh
make codeql-check        # = sh codeql/run.sh   (~100 s warm, 4–7 min cold)
```

Each rule is **self-tested on a fixture** (so a broken query can't silently pass)
and then **required clean on the real koruby build**.  Non-zero exit on any
failure.  Needs the CodeQL CLI (`gh extension install github/gh-codeql`);
`codeql pack install` and the DBs (under `codeql/.db/`, gitignored) are handled
automatically.

### Where the time goes

| step | time |
|---|---|
| koruby DB (make clean + full rebuild under CodeQL tracing) | ~37 s |
| fixture DBs ×3 | ~3 s each |
| query evaluation, per query (koruby DB, warm) | ~6–7 s |
| whole gate, warm (5 koruby runs + 4 self-tests) | **~100 s** |
| first run / empty `.cache` (adds ~20 s query compilation each + pack install) | 4–7 min |

Per-query cost is flat (~6–7 s regardless of rule complexity — dominated by
evaluator startup + DB load, not query logic), and the koruby DB rebuild is a
fixed cost independent of rule count.  **Adding a rule costs ~+6 s warm**, so
the barrier to new rules is low.  Query compilation is cached under `.cache/`
next to the pack; only cold runs pay it.

## The `ARO_*` attributes (`runtime/aro_gc_effect.h`)

Markers that expand to nothing under gcc (the queries key on the *macro
invocation*, so there is no unknown-attribute warning):

| macro | meaning |
|---|---|
| `ARO_BORROW` | this function hands out / returns a raw pointer into a movable GC object.  **Only** `ARO_BORROW` functions may reach into the raw payload. |
| `ARO_MAYGC` | this function may trigger a GC (reserved for the may-gc effect layer). |
| `ARO_NOGC`  | this function must not trigger a GC (reserved). |

The payload fields are named `data_priv` so that any direct access **outside an
accessor is a compile error** — the compiler is the primary spatial guard, and
the `interior_encapsulation` query is the CodeQL backstop.

## The rules (all currently clean)

| query | kind | what it enforces |
|---|---|---|
| `borrow_after_gc.ql` | **temporal (pointer)** | A raw borrow (an `ARO_BORROW` accessor's return, or a `->data`/`->data_priv` field on `KorbStrBuf`/`KorbArrayItems`) held in a local and **used after a may-GC call** is stale under the moving GC → error.  SSA-precise: re-deriving the pointer (a new SSA def) is treated as safe, so the re-derive-each-iteration idiom does not false-positive.  Follows the borrow through conversions, pointer arithmetic, `&elem`, and local aliasing. |
| `value_after_gc.ql` | **temporal (korb_value)** | The korb_value companion to `borrow_after_gc`: a `korb_value` produced by a may-GC call (a potentially movable heap object) held in a plain C local and **used after another may-GC call** is stale — the moving GC updates rooted slots (`slots[]`, `korb_ref` cells) but not a bare local → error.  The safe idiom stages into `slots[]` (an array element, not a `StackVariable`) and re-reads it, which is not flagged; a re-read into a local (`v = slots[i]` again) is a fresh SSA def, also safe.  Follows the korb_value through conversions and local aliasing. |
| `interior_encapsulation.ql` | **spatial** | Direct access to a raw payload field (`KorbStrBuf`/`KorbArrayItems` `::data`/`::data_priv`) **outside an `ARO_BORROW` function** → warning.  Backstops the compiler (field rename): all interior access must go through the accessor chokepoint, so the representation can change by editing accessors alone. |
| `borrow_escape.ql` | **escape** | A raw borrow that **escapes a non-`ARO_BORROW` function** — returned from it, or stored into a struct field / global — hands the caller a borrow without its lifetime → warning.  Fix: mark the function `ARO_BORROW` (if it is deliberately an accessor) or copy the bytes out. |
| `aro_borrow_unused.ql` | **hygiene** | A function marked `ARO_BORROW` whose body **touches no raw payload and calls no accessor** — the annotation is a lie that needlessly exempts it from `interior_encapsulation` and makes `borrow_after_gc` treat its return as a borrow (false positives on callers) → warning.  Fix: remove `ARO_BORROW`. |
| `maygc.ql` | helper | Lists every function that may GC under the shared closure of `nogc.qll` (§13); not a pass/fail gate. |
| `nogc_fn.ql` | **no-GC callback** | `ARO_NOGC_FN(T, f)` given an `f` that may GC (or not a function name), or a store into a no-GC `fn` outside the macro → error (§13). |
| `nogc_kind.ql` | **no-GC callback** | A function stored in `NodeKind`'s hash / hopt / walk / specializer / dumper member, or becoming a `node_walk_fn_t`, that may GC (or a value that is not a function name) → error (§13). |
| `wb_holder_buffer.ql` | **write barrier** | A barrier whose holder is a payload buffer (`KorbArrayItems` / `KorbStrBuf`, directly or from an accessor) — the GC scans those only through their owner → error (§11). |
| `addr_value_after_gc.ql` | **temporal (korb_value)** | A `korb_value` local handed by address to a call (`korb_responds_to_coerce_p(&v)`, `korb_coerce_to_int(&v)`, an out-parameter getter) holds whatever that call wrote back; used after a later may-GC call it is stale → error.  `value_read_after_gc` ends a hold at such a call but never started one there.  A use is a plain read, or `&v` handed to a callee that reads `*p`; a lookup's `out_def` / `front_out` (a pinned class) is not followed.  Came with Time.at (a28dfa568); the first run found 25 sites (2026-12-04): `#to_str` / `#to_int` giving nil or a non-Integer left the pre-send object in the local (Thread#name=, Struct.new, Integer#allbits?, String#<< / #replace / #each_line, ArithmeticSequence#first), the rest rewritten so the query can see them safe. |
| `side_table_wb.ql` | **write barrier** | A method-entry / cmc / mro_c edge written with no `KORB_SIDE_WB` (or `korb_class_method_slot`) around it, or with a may-GC call in between → error (§11).  Since 2026-12-04 also an ended thread rep's edges (scanned through its Thread object), directly or through a pointer parameter a caller binds to `&t->field`, which need `KORB_THREAD_REP_WB` (0f6d4e751). |
| `scan_case_type.ql` | **scan shape** | A SCAN_EDGES case reaching a view of the object as another tag's struct (`KORB_OBJ_FIBER` read as `KorbThread`) → error (§12). |
| `scan_interior_after_visit.ql` | **scan shape** | A scan reading through an edge it has just visited instead of `ARO_GC_INTERIOR_AT` (wrong under a sliding compactor) → error (§12). |
| `weak_walk_contents.ql` | **scan shape** | The weak walk reading a GC object's fields at an address not from `aro_gc_finalize_contents` → error (§12). |
| `str_write_cr.ql` | **coderange** | A String's bytes or length written while its cached coderange (7bit / valid / broken, `capa_enc` bits 29-30) is kept → error.  Bytes are written through `korb_str_ptr_w` / `korb_str_data_w` (drop it) or `korb_str_ptr_keep` (the writer sets it), the length through `korb_str_set_len` / `korb_str_len_keep`.  Flags a store / `++` / `memcpy`-style destination through a pointer from `korb_str_ptr` / `korb_str_data` — following it through offsets, casts and locals, and into callees that write the parameter (transitively) — and a direct `KorbString::len` store.  Came with the coderange (2026-11-17): 113 sites when it was introduced, 2 more (an offset taken in the initializer, `korb_str_ptr(s) + s->len`) found by the self-test's `bad_local` case. |

## Fixtures (query self-tests)

- `test/borrow_cases.c` — 5 true positives (linear hold / loop-carried hold /
  `&data[i]` / alias / via-accessor) + 3 true negatives (use-before-gc /
  no-gc-between / re-derive-loop) for `borrow_after_gc`.
- `test/value_cases.c` — 3 true positives (local held across may-GC / held
  across a second producer / alias) + 4 true negatives (no-gc-between /
  staged-in-`slots[]` / re-read-from-slot / consumed-as-argument) for
  `value_after_gc`.
- `test/param_cases.c` — the blind spot `value_after_gc` has (see below); not
  part of the gate.
- `test/annotation_cases.c` — one escape + one unused-annotation case for
  `borrow_escape` / `aro_borrow_unused`.
- `test/encapsulation_cases.c` — direct-access-outside-accessor case for
  `interior_encapsulation`.

Every query drops system headers with `not ….getAbsolutePath().matches("/usr/%")`.
Until 2026-09-29 they kept only paths containing `/astro/`, so a worktree
(`~/ruby/src/wt-*`) saw 0 hits and the self-test failed ("borrow_after_gc
self-test != 5") — don't filter by the checkout's location.

## GC bugs feed this gate

When a GC bug is fixed (a STRESS+PURGE crash, a stale pointer, a missed root),
ask whether one of these queries — or a new one — could have caught it
statically.  If so, add the rule and a BUG/OK fixture case (with the expected
self-test count in `run.sh`) and note here which bug it came from; if not,
write down why (e.g. the hazard only exists through a function pointer).

## Known blind spot: a korb_value that arrives as a parameter (closed by §10 on 2026-10-21)

`value_after_gc.ql` only tracks a korb_value whose defining value is a may-GC call
*inside the same function* (`korb_value v = korb_str_new(...)`).  A korb_value the caller
passed in is never seeded, so a parameter held across a may-GC call is not
flagged.  That is exactly the shape of the 2026-08-19 `korb_re_str_span` SEGV
(`group_or_nil` was live across the match run, which allocates).

Measured on `test/param_cases.c` (2026-08-19): `value_after_gc.ql` reports only
the local case, `value_param.ql` (an unwired experiment kept beside it) reports
the parameter case and stays quiet on the slot-parked one.  `value_param.ql` is
NOT in the gate: run against the real koruby DB it did not finish within 9
minutes — seeding on every korb_value parameter makes the `reach` recursion blow up.
Closing the gap needs a narrower seed (e.g. only parameters of functions that
themselves write `slots[]`), not just the query as it stands.  2026-10-21: that
narrower seed is `parked_param_after_gc.ql` (§8); a parameter never parked is still unseen. 2026-10-21: builtins/file.c
`korb_dir_make(…, const korb_value arg)` allocated the Dir, then handed `arg` on to read its encoding (SEGV under STRESS=1).  A second instance:
2026-10-17 `korb_fire_method_added`'s `definee` was live across the performance
warning, which can run a Ruby `Warning.warn` (STRESS SEGV on `def -(x) = super`
in Integer under a redefined `Warning.warn`).

## Files

```
RULES.md                    what each rule flags / does not flag / cannot see, and the gaps (日本語)
qlpack.yml                  CodeQL pack (deps: codeql/cpp-all)
run.sh                      the gate (invoked by `make codeql-check`)
cqbuild.sh                  clean, ccache-disabled build for DB extraction
borrow_after_gc.ql          temporal check (raw pointer)
value_after_gc.ql           temporal check (bare korb_value)
value_param.ql              EXPERIMENT: same for korb_value parameters (not in the gate)
value_read_after_gc.ql      ratchet: any korb_value local (const too, through phi) held across a may-GC call
objptr_after_gc.ql          ratchet: a VAL2* object pointer held across a may-GC call
parked_param_after_gc.ql    ratchet: a parameter parked in a slot, then used bare (§8)
param_after_gc.ql           ratchet: any korb_value parameter used after a may-GC call (§10)
local_value_array.ql        ratchet: a C-local korb_value array handed to a may-GC callee (§9)
result_value_after_gc.ql    ratchet: a RESULT local's .value read after a may-GC call (RULES.md, 2026-12-05)
edge_store_nowb.ql          a plain store into a GC object's ARO_GC_EDGE field (RULES.md, 2026-12-05)
baseline/                   the sites each ratchet accepts: (file function variable), one per line (RULES.md)
gc_reach.qll                shared may-GC reachability (Stale<seed>) for the three above
gc_outcome.qll              where a call's collection is visible: a raise path the caller returns from, NULL scratch, GC off (§7b)
explain_stale.ql            triage aid (not in the gate): the may-GC calls between a stale row's definition and its use
nogc.qll                    the may-GC closure every query shares (§13)
nogc_fn.ql                  ARO_NOGC_FN given a function that may GC (§13)
nogc_kind.ql                NodeKind member / walk callback that may GC (§13)
interior_encapsulation.ql   spatial check
borrow_escape.ql            escape check
aro_borrow_unused.ql        annotation-hygiene check
maygc.ql                    may-gc inference helper
wb_holder_buffer.ql         write barrier against a payload buffer (§11)
side_table_wb.ql            side-table edge with no class barrier (§11)
scan_case_type.ql           SCAN_EDGES case viewing the object as another type (§12)
scan_interior_after_visit.ql  SCAN_EDGES reading through a just-visited edge (§12)
weak_walk_contents.ql       weak walk reading contents at a renamed address (§12)
test/                       fixtures
```


## 6. unsequenced-gc-arg (`unsequenced_gc_arg.ql`)

2026-10-21: korb_value 同士の `c ? a : b` は型が下の `long` になるので、
`korb_block_unrun_frame(…, fwd ? VAL2PROC(*cs)->env : (korb_value)def_env, cb, korb_raise(…))` が見えていなかった
（STRESS=3 の hand 一巡で backtrace を辿るところの SEGV として出た）。`valueTyped` で分岐の中まで見る。fixture は bad4。

**一つの引数リストに、GC を起こしうる呼び出しと、GC が動かす korb_value の読みが
同居していないか。** C は引数の評価順を規定しないので、korb_value の読みが先に
起きうる。そうなると移動前のアドレスが渡り、**誰も直さない** — ルート走査が
更新するのはスロットであって、すでに取られたコピーではないから。

これは新しい規則ではなく、既存の「確保をまたいだら再読み込み」を、名前付き
ローカルが無いために寿命が見えない場所から見たもの。だから
`value_after_gc.ql` (StackVariable を鍵にする) では原理的に見えない。

順序こそ標準が開けている部分なので、このクエリは制御フローの順序を一切見ず、
**同居**だけを問う。

実例: `File::NULL` の owner (`builtins/file.c`)。2026-09-07 に修正。stale な
owner が `vm->const_owners` に焼かれ、後に `Set` の ancestor 配列の途中に
偽ヘッダを書き込んでいた。修正前のコードでこのクエリを流すと 4 件出て、修正後は
0 件になることを確認済み。

自己テスト: `test/unseq_cases.c` (BAD 3 / GOOD 4)。

## 7. value-read-after-gc (`value_read_after_gc.ql`) — ラチェット

`value_after_gc.ql` が追うのは **may-GC 呼び出しが「作った」** korb_value だけ。
実際に多いのは、スロット・引数・構造体フィールドから **「取り出しただけ」** の
korb_value を GC 後に使う形で、そちらは検出されていなかった (`test/gap_cases.c` を
`value_after_gc.ql` に流すと 0 件)。このクエリは源を「定数でない任意の korb_value 式」
まで広げる。

**これだけはゼロにできない。** 静的には即値 (絶対に動かない) と heap オブジェクトを
区別できず、実際に GC する経路かどうかも分からないため。`VRAG_BASELINE` として
run.sh に置き、**増えたら落ちる**ようにしてある。

### 7b. 誤検出を減らす規則（2026-12-04、`gc_outcome.qll`・`gc_reach.qll`、trials/2026-12-04-codeql-triage）

上限内の行（value_read 253・objptr 171・param 176）を全部読み、多かった誤検出の形を検査に教えた（40・0・37 に）。
自己テストは `test/outcome_cases.c`（BAD 6 関数・GOOD 10 関数）。

- **例外の経路でだけ確保する呼び出し**: 関数が KORB_NORMAL を返しうるかを返り値の出どころから計算し（`return korb_raise(..)`・
  `RESULT_RAISE_`・調べた RESULT をそのまま返す枝）、「GC してから正常に返る」関数（normalGc）でなければ、
  `if (UNLIKELY(r.state != KORB_NORMAL)) return r;`（UNWRAP / CHECK、`|| …` 付きも）で調べた呼び出しの GC は異常の枝にだけ置く。
  名前（korb_raise*）では決めない: korb_raise_frozen_at は korb_unchill（正常に返る）を返す。
- **true を返す途中でだけ確保する bool 関数**（korb_refined_dispatch・kcx_send_fast）: `if (f(..)) return ..;` の GC は then の枝だけ。
  `&v` で書き戻す呼び出し自身の GC は、addr_value_after_gc では数えない（書き戻しは GC の後）。
- **即値・定数・クラス**: ID2SYM / LONG2FIX 等で作った値は種にしない。タグだけ読む使い方（FIXNUM_P(v)、`v == KORB_NIL`）・
  `(void)v` は使用としない。FIXNUM_P / SYMBOL_P / `== 定数` / KORB_CLASS_P で分かった枝（UNLIKELY(!…) も剥がす）の上の
  GC と使用は数えず、`if (o != KORB_NIL) o = 読み直し;` の else の辺で保持を切る。
  **クラスはピン領域（copy / copy_gen）にある前提**（addr_value_after_gc と同じ。ピン領域の無い backend を gate で回すなら見直す: todo）。
- `v = c ? f() : g()`: SSA の定義は `?:` にあり CFG では枝より前に来るので、定義の式の中の GC は数えない（UNWRAP の `({…})` も）。
- **GC を止めた区間**（`cs->disabled = true` … `= was`）の確保は GC としない（korb_ary_unshare）。
- **NULL の scratch**: 引数 i が NULL のとき GC しうるか（mayGcCtx）を、`if (slots)` の下を除き、NULL・`slots + k`・
  `slots ? slots + k : NULL` を渡す先へ文脈付きで追って計算する。korb_fprint_to_s / korb_fprint_inspect（slots なしの印字）は GC しない。
- `korb_flink`（context.h、korb_value と同じ型）: フレームのリンク語（bit 0 が常に 1）。korb_value でないので検査の対象外。

残りは読んだうえで不具合でないもの: korb_invoke_method の kwhash（上の 12/02 の注）、型の分かった受け手（Array / Hash /
Enumerator）の凍結検査（chilled の枝は String 以外では警告にならない）、Symbol（Struct のメンバ名）、検査が関係づけない条件
（Time.at の ok、time_zone_arg の Float→Rational）。調べ切れていない候補は todo（GC・メモリ）。

**件数は use の数なので、そのまま「箇所の数」ではない。** 最初の実測は 189 行
だったが、(ファイル, 変数, 定義行) で束ねると **36 箇所**しかなく、しかも
`korb_send_impl` の `self` (定義行 9056) 1 個で **118 行 = 62%** を占めていた。
そしてそれは真陽性だった:

```c
if (UNLIKELY(vm->refinements_active)) {
    RESULT rr;
    if (korb_refined_dispatch(...)) return rr;   /* 扱ったら return */
    /* ← 扱わなかったら落ちてくる。ここで self を読み直していなかった */
}
if (KORB_OBJECT_P(self) && ...)                  /* 以降ずっと self を使う */
```

`korb_refined_dispatch` は `korb_dispatch_method` を呼ぶので Ruby を走らせうる。
同じ関数の少し上には `#to_str` ディスパッチ後の読み直しが既にあり、こちらだけ
抜けていた。`vm->refinements_active` のときだけなので踏まれていなかった。
1 行足して **189 → 71 行**。

仕分けの手順としては、行ではなく (ファイル, 変数, 定義行) で束ねてから
上から見るのがよい。

自己テスト: `test/gap_cases.c` (BAD 2 / GOOD 2)。

### 指摘を閉じる: `v = KORB_NOT_REF(v);`

この指摘が偽陽性になるのは「ここには参照が来ない」ときだけなので、それを
may-GC 呼び出しの**直前**に書く。クエリは `korb_not_ref` から来た定義を
「動かない」として扱い、その指摘を落とす — ベースラインの数字として残さない。
`-DKORB_STALE_CHECK` ビルドでは同じ呼び出しが実行時に主張を検査し、**GC 無しで**
heap 値の到達だけで反証される。

**文の形ではなく代入**にすること、`korb_not_ref` を**全ビルドで実関数**にすることの
2 点が要る (この DB は release ビルドから作られるので、消えるマクロは見えない)。
詳細と実測は [../docs/done.md](../docs/done.md) の 2026-09-07 節。

## 8. value-read-after-gc の拡張・objptr-after-gc・parked-param-after-gc (2026-10-21)

2026-10-20 の GC 負荷の rubyspec 全体などで、GC の後に古い値を読む不具合が 7 件見つかった。そのうち
上の規則で拾えていたのは 2 件だけ（Time の組み立て、Array#[] の ArithmeticSequence）。残り 5 件を
直す前のソースに戻して DB を作り、なぜ漏れたかを確かめた（`~/ruby/var/kz/cqgap`、作業用 worktree `wt-cqgap`）。

| 漏れた不具合 | 漏れた理由 | 対処 |
|---|---|---|
| 例外の報告の `msg`（korb_runtime.c） | `const korb_value` は型名が `korb_value` でなく、源から外れていた | `isValueType` が const も見る |
| split の `sepv` | `if` の後の使用は φ を読むので、`def.getAUse` で届かなかった | φ を辿る（`flowsTo`） |
| String#[] の `KorbRange *r` / `KorbString *s` | korb_value でも payload でもない、`VAL2*` で取ったオブジェクトのポインタ | `objptr_after_gc.ql` |
| `"s" == obj` の `l` / `rhs` | 引数は追っていなかった（下の既知の穴） | `parked_param_after_gc.ql`: 関数自身が `slots[i] = 引数` と置いた引数だけを種にする |

`value_param.ql` は全引数を種にして終わらなかったが、「自分で slot に置いた引数」は数十しかなく 30 秒で終わる。
`&v` を渡した呼び出しは呼び先が書き戻すので再定義として扱う（`korb_responds_to_coerce_p(c, slots, &v, ...)`）。
到達の判定は `gc_reach.qll` の `Stale<seed>` にまとめ、3 本は種（seed）だけが違う。
修正前の DB では 5 件とも出て、`test/stale2_cases.c`（BAD 4 / GOOD 3）で自己テストする。

### 仕分けと結果

直した後の木で、(ファイル, 関数, 変数, 定義行) で束ねて 353 組（value 299・objptr 36・parked 18）。
`KORB_SDI_DIRECT` の `link` / `saved`（49 か所に展開、98 組）はタグ付きのフレームリンクで、
`korb_flink_t`（`korb_value` の typedef、ヒープを指さない印）にして規則から外した。残り 255 組は読んで仕分けた
（4 つの sub-agent が分担し、本物とされたものはすべて自分で読み直した。誤判定 2 件は採らなかった）。

- 本物: 約 100 組（関数で 70 余り）。すべて直した。多い形は 4 つ:
  1. `#to_int` / `#to_str` の後、エラー文言のために元の値を古いまま使う（`korb_raise_no_int(c, slots, orig)`）
  2. 未使用ブロックの警告（`-w` で Ruby が走る）の後の `self` / `def_class`（korb_send.c の 5 か所。
     `korb_unused_block_warn` に `keep` を足した）
  3. chilled な文字列の `KORB_CHECK_FROZEN`（警告で Ruby が走る）の後の `KorbString *s`
  4. 利用者の `#hash` / `#<=>` / `#inspect` の後（Hash#== / #eql? の値、Range#initialize が古い Range に書く、
     bsearch の戻り値、sprintf の `enc_src`）
- 誤検出として残したもの: 条件の相関（GC する分岐が必ず return する、配列の容量が足りて push が伸びない）、
  例外を投げるときにしか GC しない検査（`korb_check_def_frozen` 等）、slots を渡さない inspect は送信しない、など。
  静的には区別できないので上限（ラチェット）で持つ: value 296・objptr 194・parked 20（行の数。value は 10/21 に 301 → 296）。
  条件の相関だけで安全だった数か所（IO.new の opts、spawn の k、split の sepv）は、条件なしに読み直す形に変えて消した。

（2026-11-26 に削除した）`docs/rooting_guide.md` の「Hash / Proc / Method / Binding は動かない」は誤りだった（どれも `korb_alloc`）。
この思い込みで「安全」と仕分けた 18 組を読み直し、8 組が本物だった。表は直した。
`t/hand/gc_stale_paths_1021.rb` は、利用者のコールバックの中で `GC.start` を呼んで移動を起こし、これらの経路を通す
（修正前のビルドは Hash#== が false を返し、その後 SEGV する）。

## 9. local-value-array (`local_value_array.ql`) — ラチェット (2026-10-21)

GC は C のスタックを見ないので、`korb_value e[N]` は値の写しを持つだけ。それを may-GC な関数に渡すと、相手が確保してから
`e[i]` を読んだとき古い値になる。STRESS の gate で Psych::SyntaxError の join が SEGV したのがこれ（yaml_bridge.c の `e[6]` を
korb_yaml_ev に渡し、そこがイベント配列を確保してから読んでいた。09-27 から潜在）。同じ形を探すと、ブロックの分割代入
`|(a, *b), m|` で *rest の確保の後に呼び手の `argv[2]` を読む経路も出た（STRESS で m が nil）。

- 規則: C ローカルの korb_value 配列（const も）への参照を引数に含み、呼ぶ相手が may-GC な呼び出し。
  受け取った argv を確保の前に根付いた cell に写す korb_yseq_call / korb_symproc_yield は除く。
- 修正前の木で 37 行。直したのは yaml_bridge.c、block_yield に argv を渡していた約 20 か所（korb_block_yield2 / 3 に）、
  korb_yseq_call の遅い経路、Array#zip の行の展開、korb_block_yield 自身の展開、ENV の pair、process.c の初期化の scratch。
- 誤検出として残したもの: 即値だけの配列（tracepoint の局所変数名の Symbol、Time の ivar 名、coverage の Fixnum）、
  ancestors の MRO（push のたびに self から取り直している）、korb_fprint_* の系統（slots を持たない。todo）。
  修正後の行数を上限（LARR_BASELINE）にした。
- 自己テスト: test/localarr_cases.c（悪い 1: C 配列を確保してから読む関数へ。良い 2: slots に置く、GC しない関数へ）。

## 10. param-after-gc (`param_after_gc.ql`) — ラチェット (2026-10-21)

§8 の parked-param は「関数が自分で slot に置いた引数」だけを種にしていた。STRESS=1 の gate で SEGV した
`korb_open_args_hash`（`File.read(path, encoding: X)` の options Hash `h` を C ローカルのまま 3 つの鍵で回し、#to_s の後に
古い Hash を引いた）は一度も置かない引数で、どの規則にも出なかった。全ての korb_value 引数を種にして、関数の入口から
`Stale<seed>` で辿る（`value_param.ql` は自前の到達判定で終わらなかったが、共有の判定なら 69 秒）。

- 修正前の木（wt-rspec ea69a0a2 + batch 12）で 309 行・76 組（関数, 引数）。読んで直した（本物）:
  `korb_open_args_hash`（SEGV）、`korb_file_join_val`（入れ子の配列の #to_path の後、GC 負荷なしでも
  `string contains null byte`）、`korb_bind_destr_entry`（`|((a, *b), c), d|`: 内側の rest の確保の後に外側の要素を読む）、
  `korb_try_coerce`（#respond_to? の後に l を #coerce の引数へ。`korb_try_coerce_p(&l)` を足し、拒まれた後に l を使う
  rat / num / cmp の 3 か所をそちらへ）、`korb_cpx_safe_mul` / `korb_cpx_arith`（Rational(0) の相方が Float の確保で古くなる）、
  `korb_struct_define`（名前の #to_str の後の base）、`korb_eval_str_self`（構文警告の Warning.warn の後の str / self / cref）、
  `korb_str_target_span`（idx の #to_int の間に len_v）、`korb_re_coerce_pat*`（#to_str の後の型名の表示）、
  `korb_index_coerce` / `korb_str_idx_conv` / `korb_pack_*_val`（変換の後のエラー文言・`_p(&e)` へ）、`korb_class_ivar_set`
  （chilled の警告の前に根付ける）、`korb_hash_fetch_miss` / `korb_raise_bad_rounding`（表示の後）。
- 直した後は 219 行（PARAM_BASELINE）。同じ修正で value-read 296 → 291、parked-param 20 → 8。
- 誤検出として残したもの: 例外を投げるときにしか GC しない検査（`korb_check_def_frozen`・`KORB_CHECK_FROZEN` の後の
  do_alias / cvar_set / set_visibility1 / undef_one / aset_body など）、`flink`（タグ付きのフレームリンク。`korb_value` と
  宣言している引数）、呼び出しの速い経路の `self` / `caller_self`（間の呼び出しは libc の表引きだけ。経路が熱いので触らない）、
  Symbol（即値）の `name_sym`、正規表現エンジンの関数ポインタ（GC しない）、実行時に通らない分岐（time の zone_arg、
  undef_cref）。
- 落とし穴: `&v` を取ると SSA が v の再代入を定義として扱わなくなり、後の使用が全部出る（fprint_inspect_d で 2 → 16 行）。
  根の cell を指すポインタには別のローカルを使う。
- 自己テスト: test/param_cases.c（悪い 1: 引数を GC の後に使う。良い 3: slot に置いて読む、引数に読み直す、`&v` で渡す）。


## 11. 世代別 GC の write barrier: wb-holder-buffer / side-table-wb (2026-10-29)

copy 以外の 14 backend を同じ手順（make test と STRESS=64+PURGE）で回したところ、世代別のものは STRESS で全件落ちた。
copy は WB を使わないので、既定の構成では見えていなかった。2 種類の規約違反があった。

- **持ち主の取り違え**（`wb_holder_buffer.ql`）。WB の holder は「その辺を走査するオブジェクト」でなければならない。
  9/07（13911277）から VALUE_ARRAY は自分では走査されず、持ち主（Array / Hash / Object / Env）が生存ぶんだけ歩く。
  それなのに `korb_ary_owner` / `korb_hash_owner` は `items_priv`（バッファ）を返し、ivar・Env の書き込みも `o->ivars` を holder にしていた。
  minor GC は覚えたバッファを走査しても辺が 0 本なので、若い値を見落とす。
  検出は型で行う。holder が `KorbArrayItems *` / `KorbStrBuf *` か、それを返す関数の呼び出しなら違反。
  直す前の master で 49 件、直した後は 0 件。
- **本体の外の辺**（`side_table_wb.ql`）。クラスの SCAN_EDGES は malloc 領域も歩く。
  メソッド項目（owner / super_owner / dm_proc / refine_set / def_cref）、cmc、mro_c がそれに当たる。
  ここへの書き込みには `KORB_SIDE_WB(class)`（`ARO_WB_HOLDER`）が要る。
  `korb_class_method_slot` / `korb_vis_clone_unpinned` は、呼び出し側の書き込みのぶんの barrier を中で掛ける。
  barrier と書き込みの間に may-GC 呼び出しがあると、minor GC が覚えた印を先に消すので、それも違反とする。
  root の表（`vm->methods` / `vm->orphans`）に書くときは `KORB_SIDE_ROOTED()` で印を付ける。
  直す前の master で 17 件、直した後は 0 件。
- 実行時の確認: copy_gen の `ARO_GC_VERIFY_WB=1` は minor GC の入口で、dirty でない tenured の辺が若い世代を指していないかを調べ、指していれば abort する。
  STRESS と組み合わせると、漏れた書き込みの直後で止まる。

## 12. SCAN_EDGES と弱参照の掃除: scan-case-type / scan-interior-after-visit / weak-walk-contents (2026-10-29)

- **型の取り違え**（`scan_case_type.ql`）。`case KORB_OBJ_FIBER: case KORB_OBJ_THREAD:` で、Fiber の rep（KorbFiberRep）を korb_thread として読んでいた。
  copy はヒープの外を指すポインタを無視するので、表に出なかった。
  immix は arena の外を大きいオブジェクトとみなして読み、Fiber のスタックで abort した。
  検出は名前の対応で行う。`case KORB_OBJ_<X>` から（fallthrough を含め）辿り着く、switch の対象そのものの cast を集め、`Korb<X> *` 以外なら違反。
  直す前の master で 4 件（4 つの展開箇所）。
- **訪れた辺の先を読む**（`scan_interior_after_visit.ql`）。Array / Hash / Object / Env の走査は、バッファへの辺を訪れたあと、新しいアドレスから要素を読んでいた。
  Cheney は訪れた時点で写しているので正しい。Lisp-2（mark_compact）は全部のポインタを書き換えてから動かすので、まだ別のオブジェクトがいる場所を読み書きしていた。
  バッファの場所は `ARO_GC_INTERIOR_AT(fn, old, new)`（gc.h、既定は new、滑らせる backend だけ old）から取る。
  検出対象は、訪れた後の `X->f` の直接の読みと、`X->f` を読む関数（`korb_ary_ptr(X)` など）への X の受け渡し。
  直す前の master で 16 件。
- **弱参照の掃除が読む中身**（`weak_walk_contents.ql`）。`aro_gc_finalize_check` が返すのは「GC 後にいる場所」だが、mark_compact は滑らせる前に掃除をする。
  中身は `aro_gc_finalize_contents(c, old)` から読む。そこから読んだフィールドも同じ時点の値なので、そのまま辿ってよい。
  mark_compact / mark_compact_gen は、掃除をポインタの書き換えの前に移した。
  直す前の master では `korb_subclasses_sweep` で 4 件。

fixture は `test/wb_cases.c`（§11）と `test/scan_cases.c`（§12）。

## 13. 関数ポインタの先も「GC が起きうる」に数える: nogc.qll / nogc-fn / nogc-kind (2026-12-02)

- **以前の閉包の穴**。「GC が起きうる関数」は、`korb_alloc` / `aro_gc_collect` から直接呼び出しだけを遡って作っていた。
  関数ポインタ経由の呼び出しは、その呼び出しの場所でだけ GC が起きうると見ていた。
  そのため、GC に至る道が関数ポインタ経由しかない関数（`EVAL`、ブロックの呼び出しなど）を呼ぶ関数が、GC を起こさないと数えられていた。
- **今の閉包**（`nogc.qll` の `mayGcFnNogc` / `mayGcCall`。`gc_reach.qll` と自前で閉包を持っていた 5 つのクエリが共有する）。
  関数ポインタ経由の呼び出しは、次の 3 つを除いて GC が起きうると数える。
  - 1 要素の構造体 `T { fn }` の `fn` を通る呼び出し。`T` を作れるのは `ARO_NOGC_FN(T, f)`（`nogc_fn.ql` が f を検査）と `ARO_NOGC_TRUST(T, p)`（中が見えない dlsym・C 拡張の dmark を信じる）だけ（`runtime/aro_gc_effect.h`）。
    今の利用: GC の辺の訪問関数、C 拡張の dmark、prism の診断コールバック、正規表現エンジン（koruby_regex.so）の入口 10 個、GMP の free。
  - `NodeKind` の `hash_func` / `hopt_func` / `walk_func` / `specializer` / `dumper` と `node_walk_fn_t`。astrogen が全サンプルに生成する型なので包まず、そこに入る関数を `nogc_kind.ql` が全部検査する（178 種類 × 5 欄と walk の関数 17 か所）。
  - `_Generic(...)(...)` と `(a, f)(...)`。呼び先が決まっているので直接呼び出しに数える。
- 切り替えで、ラチェットの数は value-read 254 → 262、objptr 201 → 171、param 195 → 189（同じソースで旧・新の閉包）になった。
  増えた 8 は `korb_invoke_method` の `kwhash`（どの経路でも slot か park から読み直すか、既定値の式を走らせない。クエリが条件を見ないための誤検出）。
  仕分けの記録は `~/ruby/src/trials/2026-12-02-koruby-gc-lean-model/README.md`。
- fixture は `test/nogc_cases.c`（BAD 4）と `test/nogc_kind_cases.c`（BAD 4・UNCHECKED 2）。
