# ASTro GC 設計

ASTro framework が precise GC についてどんな抽象を提供し、 sample (= 言語実装)
側が何を差し込むかをまとめた設計ドキュメント。 実装は `runtime/precise_gc/`
配下に 15 backend (ID 1..16、 7 は欠番)、 使う sample は `sample/baruby_precise/`
(最小の reference)・`sample/ascheme_precise/`・`sample/koruby/` (最大の利用者)。

> **2026-12-01 監査**: 名前 (`ASTRO_GC_*` / `ASTroObjectHeader` → `ARO_*` / `AROH_*` /
> `AroObjectHeader`、 2026-05-23 の 95404ff56)・root 規約・API 一覧・env を今のコードに
> 合わせた。 6 月以降に koruby で足された仕組みは §3.4 / §4 (C)〜(G)。
> 各 backend の中身は `gc_runtime.md`、 koruby 固有の話は
> `sample/koruby/docs/gc_frame_slots.md` を正とする。 記録は
> `~/ruby/src/trials/2026-12-01-astro-gc-doc-audit/README.md`。 監査で足した日付は
> `git log --date=short` の commit 日 (UTC。 JST では翌日のことがある)。

関連: `idea_future.md` §2 (統一 GC 基盤)、 `code_store_quirks.md` (AST NODE 不動制約)、
`sample/baruby/` (conservative libgc 比較対象)、
`sample/baruby_precise/docs/runtime.md` (実装詳細)。

---

## 0. 概要

ASTro の precise GC は **MMTk 流の VMBinding 抽象** を C macro で実現する形
を取る (MMTk との同じ所・違う所は [gc_vs_mmtk.md](gc_vs_mmtk.md))。 大きく 2 層に分離:

```
┌──────────────────────────────────────────────┐
│ sample (= 言語実装)                          │
│  - VALUE 表現                                │
│  - object struct (先頭に AroObjectHeader)  │
│  - object shape macro (SCAN_EDGES)           │
│  - root scan (= sp[] + globals 等)           │
│  - AstroGc instance の allocation + bind     │
└──────────────────────────────────────────────┘
                  ▲ contract macros
                  │ (compile-time inline)
                  ▼
┌──────────────────────────────────────────────┐
│ framework (= runtime/precise_gc/)            │
│  - GC algorithm (15 backend: copy / mark /   │
│    immix / immix_gen / mark_compact / ...)   │
│  - mmap / region 管理                        │
│  - allocator API (aro_gc_alloc(c, size))     │
│  - AroObjectHeader 共通型 (gc_types.h)     │
└──────────────────────────────────────────────┘
```

framework は **object header の size と forwarding state しか見ない**。
VALUE の tagging 規約、 object の具体的 layout、 type tag、 root の在処
などは sample が contract macro で提供する。 framework は与えられた
macro を compile-time に inline 展開して動く (= MMTk の generic
monomorphization と等価)。

これにより:

- 同一 framework で異言語 sample が動く (baruby_precise / ascheme_precise / koruby)
- 同 sample 内で 15 GC backend を `-DBARUBY_GC=<n>` で切替可能 (Makefile の `GC=<name>`。
  既定は baruby_precise / ascheme_precise が `copy`、 koruby が `copy_gen` (2026-11-04 の 1db0bc4b9 から))
- 将来 multi-instance (= 同 process で複数 GC) 拡張も「**AstroGc** struct を
  複数 allocate するだけ」 で対応 (= framework は module-static 持たない)

### 0.1 設計の核心 4 つ

1. **統一 AroObjectHeader**: 全 GC object の先頭 8 B (or 16 B) に置く header。
   sample 用 `flags` (16b) と framework 用 `gc_flags` (16b) + `gc_size` (32b)
   + (mark_compact 系のみ) `gc_fwd` を持つ。 旧来の「framework GCHeader prefix
   + sample ObjectHeader」 の 2 層を 1 層に統合。
2. **contract macros**: sample が「VALUE 表現」「object shape」「root の場所」
   を C macro で提供。 framework は macro を inline 展開して使う。
3. **`struct ASTroGC`**: GC algorithm が必要とする process-scope state を
   1 つの struct にまとめる。 sample が instance を 1 つ (or 複数) 確保し、
   `aro_gc_init` で初期化。 framework module-static は **持たない**。
4. **edges 経由の object scan**: `AROH_SCAN_EDGES(h, size, ctx, visit)`
   macro が outgoing reference を slot pointer で列挙、 mark / forward /
   update 全 phase が同 macro + 違う visit callback で済む (= MMTk 流)。

### 0.2 移行履歴 (iter 75)

- **Step A** (iter 75): `aro_gc_kind_of` dead code 削除、 backend が sample
  kind を直接認知する経路を切る前段整理
- **Step B** (iter 75): `aro_gc_alloc(c, kind, size)` から `kind` 引数を排除。
  sample が `head.flags` の type tag (e.g. `OBJ_ARRAY`) で全 dispatch を所有。
  `aro_gc_alloc_vals` / `AstroGcCategory` 等の framework-side 分類を全廃。
- **Step C** (iter 75): framework GCHeader prefix を廃止し、 統一
  `AroObjectHeader` を payload offset 0 に置く。 sample 構造体は
  `AroObjectHeader head` を先頭 field に持つ。
- **Step C+** (iter 75): Cheney 系 backend (= copy / copy_gen / copy_gen_inc /
  mark_bump_gen / immix_gen) の fwd ptr を payload[8..15] に overlay。
  AroObjectHeader が 16 B → 8 B に縮む。 mark_compact 系 (= phase 3 で fwd と
  sample data 両方アクセス) のみ dedicated `gc_fwd` field を残す。
- 以後: `ARO_` / `AROH_` への改名 (2026-05-23)、 framework の CTX-opaque 化
  (iter 76: root の範囲は sample の `AROH_VISIT_ROOTS` だけが知る)、 `copy_gen_inc` 削除
  (2026-05-26 の e60fa1508)、 `copy_scramble` 削除 (2026-05-27 の 8d53eb134)。

---

## 1. Object graph 観点

GC は **object graph (= 頂点 = GC object、 辺 = inter-object pointer)**
しか見ない。 所有関係や semantics は知らず、 reachability で live を判定
する。

(注: ASTro の AST `Node` 型とは別概念。 本章で「object」 と呼ぶのは
`aro_gc_alloc` が返す GC-managed な連続メモリ領域のこと。)

### 1.1 1 GC object = 1 つの連続アロケーション

**用語**: 本ドキュメントでは「 **payload** 」 を **GC object のメモリ領域
全体** (= `AroObjectHeader head` を含む先頭から末尾まで) として一貫して
使う。 「head」 は payload offset 0 にある 8 B (non-moving) / 16 B (moving)
の framework-controlled 領域、 「post-head 領域」 は payload[8..] / payload[16..]
の sample-controlled 領域 (= iter 75 で framework GCHeader prefix 廃止、
AroObjectHeader を payload offset 0 に embed する設計)。

```c
ARO_VALUE aro_gc_alloc(CTX *c, size_t payload_size);       /* = (ARO_VALUE)aro_gc_alloc_raw(c, size) */
ARO_VALUE aro_gc_alloc_byte(CTX *c, size_t payload_size);  /* zero-fill 省略、 中を走査しない */
void *aro_gc_alloc_raw(CTX *c, size_t payload_size);       /* backend の本体 (payload 先頭を返す) */
```

`payload_size` は **head を含む** 全体サイズ (= `sizeof(struct sobj)`
そのまま)。 1 回の `aro_gc_alloc` 呼び出しが **1 つの GC object** を作る。
返り値は **payload 先頭 (= head の先頭、 sample 構造体の先頭)** (`aro_gc_alloc` はそれを
`ARO_VALUE` に cast したもの)。 sample
構造体は `head` を先頭 field に持ち、 残りに自身のデータを並べる:

```c
typedef struct BaArray {
    AroObjectHeader head;   /* byte offset  0,  size 8 B (non-moving) */
    uint32_t          len;    /* byte offset  8,  size 4 B */
    uint32_t          capa;   /* byte offset 12,  size 4 B */
    BaArrayItems     *items;  /* byte offset 16,  size 8 B */
} BaArray;                    /* total 24 B */
```

**不連続なメモリブロックは別々の GC object** にして pointer で繋ぐ。

例: baruby_precise の Array は **2 object 構造**:

```
┌─ BaArray (head.flags = OBJ_ARRAY) ──┐
│ AroObjectHeader head              │
│ uint32_t len                        │
│ uint32_t capa                       │
│ BaArrayItems *items ────────────────┼──┐
└─────────────────────────────────────┘  │
                                         ▼
                ┌─ BaArrayItems (head.flags = OBJ_VALUE_ARRAY) ─┐
                │ AroObjectHeader head                        │
                │ VALUE data[0]                                 │
                │ VALUE data[1]                                 │
                │ ...                                           │
                └───────────────────────────────────────────────┘
```

- BaArray header (= sample 視点の「Array」 入口) は **items pointer 1 個だけ持つ**
- BaArrayItems は head 直後に flex array で VALUE が並ぶ (= 全 slot が VALUE、
  scan 対象)
- GC mark で BaArray → items を辿り → 各 VALUE → 各要素 object に伝播

なぜ 2 分けるか:
- BaArray は **固定 size** (= head + len + capa + pointer)
- BaArrayItems は **可変 size** (= 要素数に依存)
- 1 object に統合すると `Array.push` の grow で外部 reference 無効化

同様に BaString は header (= head + len + capa + bytes pointer) + BaByteData
(= head + bytes[]) の 2 object 構造 (例外: SSO で小文字列だけ 1 object に inline)。

### 1.2 AroObjectHeader layout

`runtime/precise_gc/gc_types.h` 定義:

```c
typedef struct AroObjectHeader {
    uint16_t flags;        /* sample-controlled (type tag + sample bits) */
    uint16_t gc_flags;     /* framework-controlled (marked/old/dirty/fwd 等) */
    uint32_t gc_size;      /* allocation size in bytes */
#ifdef ARO_GC_HAS_FWD
    void    *gc_fwd;       /* mark_compact 系のみ (= phase 3 で fwd 必要) */
#endif
} AroObjectHeader;
```

| field | width | controller | 用途 |
|---|---|---|---|
| `flags` | 16b | sample | type tag (OBJ_ARRAY / OBJ_STRING / OBJ_VALUE_ARRAY / OBJ_BYTE_DATA 等) + sample-specific bits (SSO 等) |
| `gc_flags` | 16b | framework | mark / old / dirty / forwarded / free bits。 backend ごとに layout 異なる |
| `gc_size` | 32b | framework | sample が `aro_gc_alloc(c, sz)` で渡した size。 heap walk で次 object 位置算出 |
| `gc_fwd` | 64b | framework | mark_compact 系のみ。 forwarding pointer (= phase 2 で書き、 phase 3 / 4 で読む) |

**サイズ統計**: 13 / 15 backend が **8 B** (`ARO_GC_HAS_FWD` 未定義)、
mark_compact + mark_compact_gen のみ **16 B**。

Cheney 系 moving backend (copy / copy_gen / mark_bump_gen /
immix_gen) は from-space を破棄する性質を利用して、 fwd ptr を payload
offset 8 (= 先頭 sample field の場所) に **overlay 配置** することで dedicated
field 不要に。 AroObjectHeader が 8 B のまま保てる:

```c
/* Cheney forward (gc_copy.c 等): */
static void *
forward_payload(ASTroGC *gc, void *old_payload)
{
    AroObjectHeader *oldh = (AroObjectHeader *)old_payload;
    if (oldh->gc_flags & HDR_FORWARDED) {
        return *(void **)((char *)oldh + sizeof(AroObjectHeader));  /* overlay */
    }
    /* memcpy old → new in to-space, then mark old + write overlay */
    void *new_payload = ...;
    memcpy(new_payload, old_payload, ALIGN8(oldh->gc_size));
    oldh->gc_flags |= HDR_FORWARDED;
    *(void **)((char *)oldh + sizeof(AroObjectHeader)) = new_payload;
    return new_payload;
}
```

**最低 payload size 制約**: overlay 方式は payload >= 16 B (= 8 B head + 8 B fwd
overlay 用) が必要。 baruby_precise の全 sample 型 (BaArray / BaString /
BaArrayItems(capa≥1) / BaByteData(len≥8)) は満たす。

mark_compact 系は **slide phase で sample data と fwd 両方を読む** ので
overlay 不可、 dedicated `gc_fwd` field が必要 (= head 16 B)。

### 1.3 gc_flags の bit layout (backend 別)

各 backend が必要とする state bit が異なるので、 layout は backend-local:

| backend | gc_flags bits | head size |
|---|---|---|
| none / bump | (なし、 GC せず) | 8 B |
| mark | MARKED / FREE | 8 B |
| mark_gen / mark_gen_inc | MARKED / OLD / DIRTY / FREE | 8 B |
| mark_freelist | MARKED / FREE | 8 B |
| mark_bitmap_gen / mark_card_gen | FREE のみ (mark/old/dirty は per-page bitmap) | 8 B |
| immix | mark_epoch (8b, low byte) | 8 B |
| immix_gen | mark_epoch (8b) + OLD / DIRTY / FORWARDED / AGE / PINNED | 8 B |
| copy | FORWARDED / MARKED / LARGE / QUAR / PFREE | 8 B |
| copy_gen | OLD / DIRTY / FORWARDED / AGE / PINNED / PIN_MARK / PS_QUAR / PS_FREE | 8 B |
| mark_bump_gen | MARKED / OLD / DIRTY / FREE / FORWARDED / AGE / PINNED | 8 B |
| mark_compact | MARKED / LARGE + `gc_fwd` field | 16 B |
| mark_compact_gen | MARKED / OLD / DIRTY / AGE + `gc_fwd` field | 16 B |

`FORWARDED` bit は Cheney 系で「from-space から copy 済」 marker。
`MARKED` (large object / ピン領域) は copy.c で「移動しない object が live」 marker。
`QUAR` / `PFREE` / `PS_*` はピン領域 (§3.4) の隔離中 / 空きの印、 `PINNED` は
`aro_gc_alloc_byte_pinned_raw` の動かない byte payload の印 (全 backend 化は 2026-10-30 の
a6a5b84dd、 ピン領域は 2026-11-03 の fe8808edd)。

backend 内 file-local に `HDR_<X>` macro として定義。

---

## 2. sample が提供する contract

sample は `context.h` に以下を define する。 framework は macro を
compile-time inline 展開して使う。

### 2.1 VALUE 表現

```c
/* sample が gc.h より前に ARO_VALUE を定義する (koruby: korb_value)。 無ければ VALUE = intptr_t */
#define ARO_VALUE korb_value

#define AROH_IS_GC_OBJECT(v)   /* heap pointer (= 8-aligned 非 0) 判定 */
```

framework は VALUE の tagging 戦略を知らない。 sample が `AROH_IS_GC_OBJECT` で
「heap pointer かどうか」 を判定する macro を提供し、 backend の mark / forward は
これを通った値だけを heap として扱う。 ただし `ARO_GC_VISIT_EDGE` (gc.h) は自前で
「下位 3 bit が 0 かつ非 0」 で絞る (heap pointer は 8-aligned、 即値は下位 bit が立つ前提)。

VALUE → AroObjectHeader* の変換は **plain cast** (= header は payload
offset 0 にいるので、 VALUE をそのまま `(AroObjectHeader *)v` できる)。

### 2.2 Object shape

```c
/* Outgoing reference の列挙。 visit callback は slot pointer を受ける
 * (= mark phase なら read のみ、 forward phase なら read + write back)。
 * sample が head.flags の type tag で switch して、 各 type の edges を
 * visit する。 */
#define AROH_SCAN_EDGES(payload, payload_size, ctx, edge_visit) do {  \
    AroObjectHeader *_h = (AroObjectHeader *)(payload);                \
    switch (_h->flags & OBJ_TYPE_MASK) {                                   \
      case OBJ_ARRAY: {                                                    \
          BaArray *_a = (BaArray *)(payload);                              \
          ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_a->items);            \
          break;                                                            \
      }                                                                     \
      case OBJ_STRING: { /* ... */ break; }                                \
      case OBJ_VALUE_ARRAY: { /* iterate VALUE slots */ break; }           \
      case OBJ_BYTE_DATA: break;  /* raw bytes — no edges */               \
    }                                                                       \
} while (0)

/* 新 payload を scan-safe な値で初期化 (alloc 直後 GC が走っても安全)。
 * head は backend が init するので、 sample 側は post-head 領域のみ zero。 */
#define AROH_INIT_PAYLOAD(payload, size_bytes)                          \
    memset((char *)(payload) + sizeof(AroObjectHeader), 0,                 \
           (size_bytes) - sizeof(AroObjectHeader))

/* byte payload (= scan 対象外) の初期化、 通常 no-op */
#define AROH_INIT_BYTE_PAYLOAD(payload, size_bytes) ((void)0)
```

`SCAN_EDGES` の visit callback signature は `void (void *ctx, void **slot)`。
sample は slot ごとに `ARO_GC_VISIT_EDGE(ctx, fn, slot)` (`ARO_VALUE` の slot。
即値を飛ばす) か `ARO_GC_VISIT_EDGE_PTR(ctx, fn, slot)` (型付き pointer の slot) を呼ぶ。
slot pointer なので visit 内部で deref / 書き換え両方できる。 これにより:

- **mark phase**: `mark_edge` は `*slot` を読んで grey push (slot は変えない)
- **forward phase** (moving): `forward_edge` は `*slot = forward(*slot)` で書き換え

3 phase とも **同じ SCAN_EDGES + 違う visit** で済む (= MMTk 流)。

SCAN_EDGES が「辺を visit した後に、 その先 (例: 要素バッファ) の中身を読む」 ときは、
読む場所を `ARO_GC_INTERIOR_AT(fn, old, new)` から取る。 Cheney / 非 moving では
visit 後の `new`、 sliding compactor (mark_compact 系) では全 pointer を書き換えてから
動かすので `old` を返す (2026-10-30 の a6a5b84dd。 §4 (E))。

`INIT_PAYLOAD` は言語の VALUE 規約に依存:
- baruby (`VAL_FALSE == 0`): `memset 0` で OK
- NaN-boxing: 0 が valid double だと scan 誤判定の危険 → `NIL_VALUE` で fill
- sample が用途に合った fill 方法を提供

### 2.3 Root scan

framework は CTX の中身を見ない (iter 76 以降。 読むのは `c->astro_gc` だけ)。
root の在処は sample が `AROH_VISIT_ROOTS(c, ctx, edge_visit)` で与え、 backend は
GC の入口でこれを呼ぶ。 定義が無いと gc.h が `#error` にする。

```c
/* baruby_precise: 値スタック c->env..c->sp */
#define AROH_VISIT_ROOTS(c, ctx, edge_visit) do {              \
    for (VALUE *_p = (c)->env; _p < (c)->sp; _p++)              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, _p);               \
} while (0)
```

「確保の前に scan 上限を公開する」 規約も sample 側のもの (baruby_precise は `c->sp`、
koruby は確保の関数だけが書く `c->slots_top`、 `gc_frame_slots.md` §2)。
backend は `c->sp` / `c->env` を読まない。 スレッド / Fiber のスタックを足すのも
この macro の中だけで済む (koruby は止まっている Fiber / スレッドの値スタックも根にする)。

root stack を持つ sample は `ARO_ROOT_SCOPE_START(c, r, n)` / `ARO_ROOT(r, i)` /
`ARO_ROOT_SCOPE_END` (gc.h) で C の関数から一時 slot を借りられる。 要るのは
`AROH_ROOT_STACK_TOP` / `_SET_TOP` / `_LIMIT` の 3 つ (baruby_precise / ascheme_precise が使う。
koruby v2 は使わず、 slots と `korb_ref` で同じことをする)。

### 2.4 Instance accessor

#### 「instance」 とは

GC algorithm 実装 1 つに付随する **mutable state の独立した束** を「instance」
と呼ぶ。 具体例:

- semispace GC なら: from-space / to-space pointer + active 切替フラグ +
  stats + stress フラグ + ... の全部を 1 つにまとめた集合
- mark&sweep なら: page chain + freelist + gray queue + remset + ...

「1 instance == 1 collector の単一実体」 と読み替えてよい。 process 全体で
1 instance しか動かない場合 (= 今の baruby_precise) は単純に一意の state
セットが 1 つあるだけだが、 「instance」 という抽象を最初から立てるのは
multi-instance への拡張余地を framework 側で塞がないため。

#### CTX → instance の bind

```c
/* CTX → ASTroGC * (= GC instance pointer) */
#define ARO_GC_INSTANCE(c) ((c)->astro_gc)
```

`aro_gc_init(c)` が `c->astro_gc = calloc(sizeof(ASTroGC))` で 1 instance
を heap alloc して bind する。 backend 内の helper はすべて
`ASTroGC *gc = ARO_GC_INSTANCE(c)` (or `ASTroGC *gc` を引数受け取り)
して `gc->field` でアクセスする。 module-static な `g_astro_gc` を持たない
ので、 別 instance を別 CTX に bind しても干渉しない。

#### 「共通ヘッダ」 contract

stats / stress / timer の保管場所は backend 横断で gc.h 側からも触りたい
が、 各 backend の `ASTroGC` の中身は backend ごとに違う。 そこで:

- gc_types.h で `AroGcCommonState` 型 (stats + stress + time_depth + time_t0) を
  定義
- 各 backend の `struct ASTroGC` の **先頭 field** に `AroGcCommonState common`
  を置く約束

これで gc.h の inline helper (stat reader / timer) は
`(AroGcCommonState *)c->astro_gc` で安全に共通部分へアクセスできる (= C の
「first member のアドレスは struct のアドレスと一致」 の保証を使う)。

### 2.5 contract macros 一覧

| 分類 | macro / typedef | 役割 |
|---|---|---|
| **A. VALUE** | `ARO_VALUE` (無ければ `VALUE` = intptr_t) | sample の値表現 |
| | `AROH_IS_GC_OBJECT(v)` | heap pointer 判定 |
| **B. Shape** | `AROH_SCAN_EDGES(payload, size, ctx, visit)` | children traversal |
| | `AROH_INIT_PAYLOAD(p, n)` | scan-safe init (post-head 領域のみ) |
| | `AROH_INIT_BYTE_PAYLOAD(p, n)` | byte init (通常 skip) |
| **C. Object header** | `AroObjectHeader` (gc_types.h) | sample 構造体先頭 field |
| | `head.flags`, `head.gc_flags`, `head.gc_size` | accessor は plain field アクセス |
| **D. Instance** | `ARO_GC_INSTANCE(c)` | CTX → ASTroGC * |
| **E. Common state** | `ARO_GC_COMMON(c)` (gc.h) | stats / stress / timer accessor |
| **F. Algorithm** | `-DBARUBY_GC=<n>` | backend 選択 |
| **G. Roots** | `AROH_VISIT_ROOTS(c, ctx, visit)` (必須) | root slot の列挙 (§2.3) |
| | `AROH_ROOT_STACK_TOP` / `_SET_TOP` / `_LIMIT` | `ARO_ROOT_SCOPE_*` を使うときだけ |
| **H. 後始末** | `AROH_FINALIZE(payload)` (必須、 無ければ `((void)0)`) | finalizer 登録 object が死んだとき |
| | `AROH_WEAK_WALK(c)` (任意) | 弱い表の掃除 (§3.4) |
| | `AROH_EPHEMERON_WALK(c)` (任意) | ephemeron の行を辿る (§3.4) |
| **I. 通知** (任意) | `AROH_GC_SAFEPOINT()` | 確保のたびに呼ばれる (koruby の RESULT-audit) |
| | `AROH_MAJOR_BEGIN(c)` / `AROH_MAJOR_END(c)` | copy_gen の major の前後 (koruby の node GC) |

---

## 3. framework が提供する API

framework は state-less (= module-static 持たない)。 全 state は `CTX *c` 引数
+ `c->astro_gc` 経由でアクセス。

```c
/* 初期化 / fini */
void  aro_gc_init(CTX *c);
void  aro_gc_fini(CTX *c);

/* allocation (sample 構造体の sizeof をそのまま渡す)
 * 返り値は payload 先頭 (= AroObjectHeader head の位置)。
 * caller は head.flags に type tag を書き込んでから次の alloc に進む。 */
ARO_VALUE aro_gc_alloc(CTX *c, size_t payload_size);
ARO_VALUE aro_gc_alloc_byte(CTX *c, size_t payload_size);   /* post-head zero-fill 省略 */
void *aro_gc_alloc_raw(CTX *c, size_t payload_size);         /* backend の本体 */
void *aro_gc_alloc_byte_raw(CTX *c, size_t payload_size);
/* bump 系の速い道を呼び出し側に inline (copy / copy_gen / mark_compact* / bump /
 * mark_bump_gen / immix*、 2026-11-14 の 86b883ee9)。 flags も書く */
void *aro_gc_alloc_inline_f(CTX *c, size_t payload_size, uint16_t flags);
void *aro_gc_alloc_byte_inline_f(CTX *c, size_t payload_size, uint16_t flags);

/* 動かない確保 (§3.4)。 無い backend は weak default が NULL を返す */
void *aro_gc_alloc_byte_pinned_raw(CTX *c, size_t payload_size);
bool  aro_gc_pinned_p(const void *payload);
void *aro_gc_alloc_pinned_raw(CTX *c, size_t payload_size);  /* copy / copy_gen のみ */
size_t aro_gc_quarantine_n(CTX *c);
void   aro_gc_quarantine_release(CTX *c);

/* resize: 本体は sample 側 (iter 76: park の仕方が sample の stack 規約に依存)。
 * framework は in-place 成長の hook と header の初期化だけ持つ */
void *aro_gc_realloc_in_place(CTX *c, void *old, size_t new_size);   /* weak default = NULL */
void  aro_gc_reset_payload_header(void *payload, size_t new_size);

/* write barrier (§3.1)。 sample は ARO_STORE / ARO_STORE_BULK / ARO_WB_HOLDER で呼ぶ */
void  aro_gc_store     (CTX *c, void *holder, ARO_VALUE *slot, ARO_VALUE v);
void  aro_gc_store_bulk(CTX *c, void *holder, ARO_VALUE *dst, const ARO_VALUE *src, size_t n);

/* size accessor (sample / framework 共通) */
size_t aro_gc_size_of(void *payload);

/* 明示 collect / heap walk (ObjectSpace.each_object。 visitor は確保してはならない) */
void  aro_gc_collect(CTX *c);
bool  aro_gc_each_object(CTX *c, void (*visit)(void *arg, void *payload), void *arg);

/* finalizer / 弱い表 / ephemeron (§3.4) */
void  aro_gc_finalize_register(CTX *c, void *payload);
void *aro_gc_finalize_check(CTX *c, void *payload);    /* 新しい番地 / 死んでいれば NULL */
void *aro_gc_finalize_contents(CTX *c, void *payload); /* 弱い表の掃除で中身を読む番地 */
bool  aro_gc_reached_p(CTX *c, const void *payload);
void  aro_gc_ephemeron_mark(CTX *c, void *payload);
void  aro_gc_account_external(CTX *c, ssize_t delta);  /* GC heap 外の memory の圧力 */

/* 番地 → それを含む確保済み object (保守的に根を探す言語向け、 2026-12-05 の ddd518871)。
 * 先頭の番地か NULL。 調べる番地範囲・内部ポインタを根と数えるかは言語側の判断。
 * 実装は mark だけ。 他は weak default が abort (NULL だと根が黙って落ちる) */
void *aro_gc_object_containing(CTX *c, const void *addr);

/* その他: aro_gc_stress_init / aro_gc_stress_init_purging (env の読み込み。 後者は PURGE を
 * 実装する backend だけが呼ぶ。 前者は PURGE を立てない、 2026-12-03 の 59e636227)、 aro_gc_request_collect (次の確保で GC。
 * copy_gen のみ効く)、 aro_gc_addr_retired (PURGE の退役面か。 copy のみ定義。 copy_gen の PURGE には無い)、
 * stat reader (aro_gc_count など) */
```

**root 公開の規約**: 各 API は内部で GC を発火し得る。 caller は alloc の前に、
生きている値をすべて `AROH_VISIT_ROOTS` が見る場所に置いておく責任を持つ (§2.3)。
「どこまでが生きているか」 の公開の仕方 (`c->sp` / `c->slots_top`) は sample が決める。

### 3.1 Write barrier の inline pattern

`aro_gc_store` は **3 つの実装パターン**を取る:

| パターン | 該当 backend | 形 |
|---|---|---|
| **collapse to store** | non-WB (none, bump, mark, copy, mark_compact, mark_freelist, immix) | `static inline { *slot = v; }` (= cost 0) |
| **inline fast-path + cold remember** | bit-in-head gen (mark_gen / copy_gen / mark_compact_gen / mark_bump_gen / immix_gen) | `static inline { *slot=v; if (!(old && !dirty)) return; aro_gc_remember(c, h); }` |
| **fully extern** | bitmap-based / SATB (mark_bitmap_gen / mark_card_gen / mark_gen_inc) | `extern void aro_gc_store(...)` (LTO 任せの inline) |

bit-in-head 系の fast path は `gc_types.h` の `ARO_GC_WB_OLD_MASK` /
`ARO_GC_WB_DIRTY_MASK` を使って:

```c
/* gc.h — inline fast path: */
static inline void
aro_gc_store(CTX *c, void *holder, VALUE *slot, VALUE v)
{
    *slot = v;
    if (__builtin_expect(holder == NULL, 1)) return;
    AroObjectHeader *h = (AroObjectHeader *)holder;
    if (__builtin_expect(
        (h->gc_flags & (ARO_GC_WB_OLD_MASK | ARO_GC_WB_DIRTY_MASK))
            != ARO_GC_WB_OLD_MASK, 1)) return;
    aro_gc_remember(c, h);   /* ← WB 本体: cold + noinline */
}
```

cold 関数 `aro_gc_remember(c, h)` は各 backend の .c に置き、 `DIRTY` bit
set + remset push のみ実施。 disassembly で `baruby_ary_push` 等の hot
write 周辺に `addr32 call aro_gc_remember` が分散配置され、 cold 部分
は `.cold` section に move される (= i-cache 配置最適化。 出典の日付・commit は
2026-12-01 の監査で確かめられず)。

sample が使う形 (gc.h):

| macro | 用途 |
|---|---|
| `ARO_STORE(c, holder, &slot, v)` / `ARO_STORE_BULK` | 辺の欄への書き込み (mutator の通常の道) |
| `ARO_WB_HOLDER(c, holder)` | 書き込みは済んでいて barrier だけ掛ける。 holder の SCAN_EDGES が payload の外 (malloc の表) を歩く場合 (2026-10-30、 koruby の `KORB_SIDE_WB`) |
| `ARO_GC_RAW_STORE(slot, v)` | barrier も const も外す。 alloca の struct の初期化・GC 中の書き戻し・heap を指さない値 (NULL / タグ付きの印) だけ (2026-06-20 の bd6060c64) |
| `ARO_LOAD(c, &slot)` | 読み。 今は素の deref (将来の read barrier の差し込み口) |

**holder の規則**: holder は「その辺を SCAN_EDGES で visit する object」 でなければならない。
自分では走査されない要素バッファ (koruby の `KorbArrayItems` など、 持ち主が走査する) を
holder にすると minor GC は辺 0 本の object を覚えるだけで、 若い値を見落とす
(2026-10-30 に世代別 backend で全件見つかった。 §4 (D))。

### 3.2 ASTroGC struct

backend ごとに「algorithm が必要とする process-scope state」 が違うので、
`ASTroGC` struct の中身は backend 依存:

```c
/* gc_copy.c 内 (抜粋。 全体は gc_copy.c の struct ASTroGC) */
typedef struct ASTroGC {
    AroGcCommonState common;          /* MUST be first field */
    char *active_base, *active_top, *active_end;
    char *space0, *space1;
    int   active_idx;
    char *purge_arena_base, *purge_arena_end;   /* PURGE の 64 GiB 予約 */
    size_t bytes_since_gc;
    size_t gc_threshold;
    CTX *ctx;
    /* Cheney scratch */
    char *to_top, *to_base, *scan_cur, *from_base_cur;
    LargeObj *large_head, *large_gray;
    AroPinSpace ps;                   /* ピン領域 (§3.4) */
    void **large_addrs;               /* large の番地の索引 (deref せずに判定する) */
} ASTroGC;

/* gc_mark.c 内 (別 backend なので異なる) */
typedef struct ASTroGC {
    AroGcCommonState common;
    Page     *page_head[NUM_SIZE_CLASSES];
    FreeSlot *freelist[NUM_SIZE_CLASSES];
    LargeObj *large_head;
    size_t bytes_since_gc;
    /* ... */
} ASTroGC;
```

multi-instance シナリオは「異なる ASTroGC を別 CTX に bind する」 だけで
成立 (ただし copy の `edge_check_seen` など file-static が 2026-12-01 時点で少し残る)。

inline の速い道 (`aro_gc_alloc_inline_f`) を持つ backend は、 gc.h の `AroGcFront` が
ASTroGC の先頭の一部を写し、 backend が `ARO_GC_FRONT_CHECK()` で offset の一致を
`_Static_assert` する。 ASTroGC の field を並べ替えるときは gc.h も直す。

### 3.3 audit 機構 (= 設計の正しさ検証)

ASTro precise GC は **「mark/move 漏れ / WB 漏れ / root 登録漏れ」 が確定
SEGV で表面化する」** という audit 体制を 2 層で提供:

#### Layer 1: compile-time `ARO_GC_WB_AUDIT` (= STORE 漏れの const 強制)

heap-pointer 保持 field を **`ARO_GC_EDGE` qualifier** で marker:

```c
typedef struct BaArray {
    AroObjectHeader head;
    uint32_t len, capa;
    BaArrayItems *ARO_GC_EDGE items;     // ← qualifier 付
} BaArray;
typedef struct BaArrayItems {
    AroObjectHeader head;
    VALUE ARO_GC_EDGE data[];            // ← flex array にも適用
} BaArrayItems;
```

`make ARO_GC_WB_AUDIT=1` build で `ARO_GC_EDGE` が `const` に展開、 同時に
`-Werror=discarded-qualifiers` + `-Werror=cast-qual` で memcpy 経由
bypass も塞ぐ。 これで 3 種の WB 漏れパターンが **compile error**:

| 違反 | 検出 flag |
|---|---|
| `a->items = x;` (= 直接代入) | `error: assignment of read-only member 'items'` |
| `memcpy(&a->items, ...)` (= 暗黙 const drop) | `-Werror=discarded-qualifiers` |
| `memcpy((void *)&a->items, ...)` (= 明示 cast) | `-Werror=cast-qual` |

approved bypass は `ARO_STORE` macro 内 `(VALUE *)(uintptr_t)(slot)` の
**uintptr_t 中継 cast** のみ。 sample が直接 cast したり `(void *)`
経由したりすると Werror で reject される。

release build (= audit flag なし) では `ARO_GC_EDGE` が空展開、 const なし
で plain field と同じ optimizer 扱い (= CSE 安全)。

#### Layer 2: runtime `ASTRO_GC_PURGE=1` (= 64 GiB round-robin mprotect)

env の名前は `ASTRO_GC_*` が正、 `BARUBY_GC_*` も読む (2026-05-31 の ecaf61054。
ただし gc_none.c / gc_bump.c は `BARUBY_GC_*` しか読まない)。

`gc_copy` と `gc_copy_gen` (2026-12-03 の e7052aee7 から) **だけ**が PURGE mode で **stale pointer 確定 SEGV** 機構を提供する。 以下は `gc_copy` の形 (`gc_copy_gen` は 8 TiB の予約から若い面 1 GiB・tenured 面 16 GiB を切る。 詳細は `gc_runtime.md` §2.5.2):

```
init で mmap(64 GiB, PROT_NONE, MAP_NORESERVE) 一括 reserve。
各 GC で:
  1. 次 plane (= 64 MiB) を mprotect READ|WRITE → 新 to-space
  2. Cheney scan: 現 active から forward
  3. 旧 from-space を mprotect PROT_NONE + madvise DONTNEED
  4. 64 GiB 使い切ったら wrap (= 1024 plane round-robin)
```

64 GB / 64 MiB = **1024 plane 巡回**、 virtual addr の reuse まで lag が
あるので「stale ptr が register に残ったまま wrap」 はまず発生しない。
per-GC cost = mprotect 2 回 + madvise 2 回 (= 旧 per-GC mmap/munmap PURGE
より軽量、 syscall 4 本のみ)。 物理 RSS = active plane 分のみ (= 旧 PURGE
と同等)。

##### 検出範囲 (= 旧 scramble + R rotation の superset)

| bug class | catch のタイミング |
|---|---|
| AROH_SCAN_EDGES の slot visit 漏れ | **次 GC の scan 時点** (= 旧 from-space が PROT_NONE、 forward attempt の source read で SEGV) |
| heap obj field の stale ptr | 同上 (= 次 GC scan が踏む) |
| decoded raw ptr in C local across GC | sample use 時の deref で SEGV (= 旧 from-space PROT_NONE 領域を指す) |
| root 登録漏れ (= AROH_VISIT_ROOTS incompleteness) | sample 経由 deref で SEGV (= scan からは不可視、 別途 audit 推奨) |
| WB 漏れ (= STORE 漏れ) | Layer 1 (= compile-time const) で catch |

mark/move 漏れの **「たまたま動く」 確率排除** (= 1024 plane lag) と
**「次 GC で必ず踏む」 確定性** が同時に得られる、 deterministic な
runtime audit。

##### audit knobs

| env var | 効果 | 効く backend |
|---|---|---|
| `ASTRO_GC_STRESS=1` (または値なし) | 確保ごとに GC | none / bump 以外の全部 |
| `ASTRO_GC_STRESS=N` (N > 1) | N 回の確保ごとに GC (2026-05-28 の 763880ed8、 全 backend 化は 2026-10-30) | 同上 |
| `ASTRO_GC_PURGE=1` | 64 GiB round-robin mprotect、 stale ptr SEGV 確定化 | **copy / copy_gen** |
| `ARO_GC_QUIET=1` | STRESS / PURGE の banner を出さない (2026-09-16 の 980da9f07) | 全部 |
| `ASTRO_GC_EDGE_CHECK=1` / `=abort` | 辺が object の先頭を指さなければ警告 / abort | copy のみ |
| `ARO_GC_MAJOR_EVERY=n` | n 回ごとの GC を major に (STRESS は minor しか起こさないため。 2026-11-20 の 26ffd354e) | copy_gen のみ |
| `ARO_GC_VERIFY_WB=1` | minor の入口で、 dirty でない tenured の辺が young を指していれば abort | copy_gen のみ |

```
$ make ARO_GC_WB_AUDIT=1 GC=copy            # compile-time STORE 漏れ catch
$ ASTRO_GC_STRESS=1 ASTRO_GC_PURGE=1 ./baruby_precise script.rb  # 最強 audit
```

**PURGE を実装するのは `gc_copy` と `gc_copy_gen` だけ。** 他の backend は env を読んでも
`common.purge` を立てず、 banner にも ` PURGE` と出ない (2026-12-03 の 59e636227。
`aro_gc_stress_init_purging` を呼ぶ backend だけが立てる)。 2026-12-01 の監査時点では
copy_gen にも PURGE が無かったが、 e7052aee7 で入った。 koruby の既定 `copy_gen` で
`BARUBY_GC_PURGE=1` を付けると、 退役した若い面・tenured 面が `PROT_NONE` になる (64-bit のみ。
32-bit の copy_gen は PURGE が立たない)。 copy_gen の PURGE の網羅範囲を copy と
同じと見なしてよいかは未確認。

ほかに性能評価用の env がある (copy: `ASTRO_GC_THRESHOLD_MIN`・`ASTRO_GC_RELEASE_FROM`、
copy_gen: `ARO_GC_YOUNG_INIT_MB`・`ARO_GC_YOUNG_LOG`・`ARO_GC_YOUNG_FIXED`・
`ARO_GC_YOUNG_GROW` / `_SHRINK` / `_SHRINK_N`)。 中身は `gc_runtime.md` §2.4 / §2.5。

#### Layer 3: 静的検査 (koruby の CodeQL)

`sample/koruby/codeql/` (`make codeql-check`) が、 GC をまたいだ古い値・
借りた生 pointer の持ち越し・holder の取り違え・SCAN_EDGES の形・弱い表の読み方を
CodeQL の規則で見る (規則の一覧と由来は同 README)。 koruby の型名に結び付いた規則が
多いが、 規則の考え方 (§4 (C)〜(F)) は他の sample にも当てはまる。

##### 歴史

旧 `copy_scramble` backend (= per-cycle XOR + R rotation で軽量 audit) は
2026-05 Phase 3 で廃止、 round-robin PURGE に subsume された。 scramble
の R rotation は確率的検出だったのに対し、 round-robin PURGE は確定的に
SEGV させる + 検出範囲が広い (= visit 漏れを次 GC scan 時点で catch する)。
ARO_TOUCH / ARO_ENCODE 等の TOUCH-style API も同 Phase で削除、 sample
API は `ARO_LOAD` / `ARO_STORE` の 2 軸に集約。

### 3.4 2026-06〜11 に足された仕組み (koruby から)

どれも framework 側は言語中立で、 sample は使うときだけ hook を定義する。

- **finalizer と弱い表**: `aro_gc_finalize_register` した payload は辺として数えず、
  印付け / forward の後の `aro_gc_finalize_walk` で死んでいれば `AROH_FINALIZE`。
  同じ walk の中で sample の `AROH_WEAK_WALK(c)` が呼ばれ、 sample の弱い表の各行を
  `aro_gc_finalize_check` (生きていれば新しい番地、 死んでいれば NULL) で直す / 捨てる。
  行の object の**中身**を読むときは `aro_gc_finalize_contents` の番地から読む
  (sliding compactor は滑らせる前にこの walk を走らせるため。 2026-10-30)。
- **ephemeron** (2026-10-30 の 95045024b): 「key が生きている間だけ value を生かす」 行。
  全 backend が drain の後・弱い walk の前に `aro_gc_ephemeron_fixpoint` を呼び、
  sample の `AROH_EPHEMERON_WALK(c)` が `aro_gc_reached_p(key)` の行の value を
  `aro_gc_ephemeron_mark` する。 何か新しく届いたら true を返し、 届かなくなるまで繰り返す。
- **動かない確保**: `aro_gc_alloc_byte_pinned_raw` (C 拡張の RSTRING_PTR などの byte。
  2026-10-30 に全 backend) と `aro_gc_alloc_pinned_raw` (走査する object。 copy / copy_gen のみ、
  `ARO_GC_HAS_PIN_SPACE`、 2026-11-03 の fe8808edd)。 後者のピン領域 (`gc_pinspace.h`) は
  根ではなく、 届かなくなった slot は**隔離** (quarantine) され、 `aro_gc_quarantine_release`
  まで番地を再利用しない。 番地を鍵にする cache は release の前に捨てればよい
  (koruby はクラスをここに置き、 隔離が `KORUBY_QUAR` 個を超えたら cache を全部捨てて release)。
- **GC 中の確保の禁止** (copy_gen のみ、 2026-12-02 の 444fefc52): minor / major の最中の確保・GC 要求 (C 拡張の dmark / dfree が確保する場合) は abort。 `gc_enter` が `stress` と `gc_request` を立てて確保を遅い道に落とし、 速い道には何も足さない。
- **GC の要求**: `aro_gc_request_collect(c)` は次の確保 (安全点) で GC させる
  (stress の flag を 1 回借りる。 効くのは copy_gen だけ、 2026-11-16 の fd3a87b5f)。
  `aro_gc_account_external` も GC heap 外の圧力を次の確保の閾値に足すだけで、 その場では GC しない。
- **GC.disable** (`common.disabled`)・**確保の hook** (`common.alloc_hook`、
  ObjectSpace.trace_object_allocations)・**heap walk** (`aro_gc_each_object`) は
  2026-10-30 に全 backend へ (それまでは copy だけ)。

---

## 4. Sample 実装の規約 (Moving GC 必須二大パターン)

moving GC 系 backend (= copy / mark_compact / immix_gen compact phase) を使う
sample は、 NODE_DEF / C helper コードに **以下二大ルール** を守る必要がある。
mark&sweep だけで動かしてた時代には潜伏してた precise rooting バグが
moving に切替えた瞬間に一斉に表面化するので、 移行時に必須:

### (A) sp[] spill

**heap VALUE を 「GC が起こり得る処理」 を跨いで保持する場合、 C local
ではなく sp[] slot に置く**。

「GC が起こり得る処理」 とは: 子ノードの EVAL (= 子の中で alloc が
発生し得る) はもちろん、 ary_push / str_concat 等の helper、 さらには
明示的 `aro_gc_collect()` 呼び出しも含まれる。 つまり 「alloc を内部に
含む可能性のある関数呼び出し全般」。

そのような呼び出しの GC が走ると sp[] は in-place forward されるが、
C local 変数 (= register or stack) は更新されない:

```c
/* 悪い例: GC が走ると l が stale pointer になる */
NODE_DEF
node_add(CTX *c, NODE *n, VALUE *sp, NODE *lv, NODE *rv)
{
    VALUE l = EVAL_ARG(c, lv);     /* 子 eval が GC を発火するかも */
    VALUE r = EVAL_ARG(c, rv);     /* このとき l は古いアドレスを持ったまま */
    return RESULT_OK(l + r);
}

/* 良い例: l を sp[0] に spill */
NODE_DEF
node_add(CTX *c, NODE *n, VALUE *sp, VALUE lv@child, VALUE rv@child)
{
    /* @child operand は framework が sp[0..N-1] に snapshot してから渡す */
    return RESULT_OK(lv + rv);
}
```

ASTroGen の `@child` operand 機構が spill を自動化するので、 大半の NODE
は単に `@child` を付ければよい。

### (B) helper は VALUE * で受ける

**内部で alloc する helper は VALUE を値で受け取らず caller の sp[] slot へ
の pointer で受ける**。 alloc 後に `*ref` を再 deref して post-GC アドレスを
取り直す:

```c
/* 悪い例: source bytes が GC で move された時点で stale */
VALUE
baruby_str_concat(CTX *c, VALUE lhs, VALUE rhs) {
    BaString *l = VAL2STR(lhs);  /* GC 前のアドレス */
    /* ここで alloc → GC → l が stale */
    VALUE result = (VALUE)aro_gc_alloc(c, sizeof(BaString));
    BaString *r = VAL2STR(result);
    memcpy(r->bytes->data, l->bytes->data, l->len);  /* stale pointer access */
    /* ... */
}

/* 良い例: VALUE* で受けて post-alloc に再 deref */
VALUE
baruby_str_concat(CTX *c, VALUE *lhs_ref, VALUE *rhs_ref) {
    /* lhs_ref / rhs_ref は sp[] slot を指す。 GC 後も slot 経由で
     * 最新アドレスが取れる */
    VALUE result = (VALUE)aro_gc_alloc(c, sizeof(BaString));
    BaString *l = VAL2STR(*lhs_ref);   /* GC 後の正しいアドレス */
    /* ... */
}
```

このルールは baruby_precise で 5+ 回 rooting バグが発生して確立。 詳細
は [sample/baruby_precise/docs/runtime.md §5.7](../sample/baruby_precise/docs/runtime.md)。

### 副次的な注意点

- **stress mode**: `ASTRO_GC_STRESS=1` で毎 alloc に GC 発火。 stale pointer
  access が即 SIGSEGV になりやすく、 ルール遵守を強制検証する debug 手段。
- **AOT SD**: framework-generated SD chain でも (A)(B) は守られている (= ASTroGen
  が `@child` snapshot を sp[] に出力)。 手書き node_slowpath.c で抜けがちなので
  注意。

### (C) 〜 (G): koruby で確かめた追加の規則 (2026-06〜11)

koruby の STRESS gate・CodeQL・backend 15 種の点検で見つかった不具合から。
koruby 固有の書き方は `sample/koruby/docs/gc_frame_slots.md`、 検出する
CodeQL の規則は `sample/koruby/codeql/README.md`。

- **(C) 動きうる呼び出しの後は読み直す。** 「確保」 だけでなく、 Ruby のメソッド・
  ブロック・`#to_int` / `#<=>` / `#hash` / `#inspect`・警告 (`Warning.warn`) など、
  利用者のコードを走らせうる呼び出しはすべて GC を起こしうる。 その後で、 前に取った
  C ローカルの値・`VAL2*` の object pointer・引数を使わない (エラー文言を作るときも)。
  C 引数の評価順は決まっていないので、 一つの引数リストに may-GC 呼び出しと heap 値の
  読みを同居させない。 C ローカルの値の配列 (`v[N]`) は根ではない。
- **(D) barrier の holder は辺を走査する object。** payload の外 (malloc の表) にある辺を
  書いたら `ARO_WB_HOLDER(c, 持ち主)` を掛け、 barrier と書き込みの間に may-GC 呼び出しを
  挟まない (minor GC が先に印を消す)。 copy (barrier 無し) だけで試すと見えない。
- **(E) SCAN_EDGES は visit した辺の先を `ARO_GC_INTERIOR_AT` から読む**、 別 type の struct
  として読まない (mark_compact / immix で初めて壊れる)。
- **(F) 弱い表は `AROH_WEAK_WALK`、 「key が生かす値」 は `AROH_EPHEMERON_WALK`。** 弱い行は
  印付けの間は辺として数えない。 中身を読むときは `aro_gc_finalize_contents`。 表の行が
  他の寿命 (koruby のノードの単位など) に結び付くなら、 その解放でも行を消す
  (koruby: super の cache の登録表が解放済みの単位を指したまま書いて SEGV、 2026-11-30 の d63b09799)。
- **(G) 動く object の番地を「保たれるべき値」 にしない。** 番地を鍵にする cache は、
  object を動かない領域に置く (§3.4) か、 GC の世代を鍵に入れる。 `#hash` の元にも
  番地を使わない (koruby: `define_method` の Method#hash が Proc の番地で、 GC の後に
  変わった。 object_id の side table の id に変えた、 2026-11-30 の 6612f660e)。

---

## 5. 試作: `sample/baruby_precise`

### 5.1 概要

`sample/baruby_precise/` は precise *moving* GC の testbed。 仕様は baruby と
同じ Ruby サブセット (= naruby fork 由来 + Array / String + LSB tag VALUE)。
GC backend を 15 個切替可能 (`make GC=<name>`。 copy_gen_inc は 2026-05-26 に削除):

```
copy, copy_gen,
mark, mark_gen, mark_gen_inc,
mark_compact, mark_compact_gen,
mark_bump_gen, bump,
immix, immix_gen,
mark_bitmap_gen, mark_card_gen, mark_freelist, none
```

audit run は `make GC=copy ARO_GC_WB_AUDIT=1` + `ASTRO_GC_PURGE=1
ASTRO_GC_STRESS=1` で実施 (= 旧 copy_scramble backend は Phase 3 で削除)。

35 bench × 15 backend のマトリクス検証で動作確認 (`bench/matrix.rb`)。
詳細 perf は [sample/baruby_precise/docs/perf.md](../sample/baruby_precise/docs/perf.md)。

### 5.2 sample object 型

```c
/* sample/baruby_precise/context.h */

enum obj_type {
    OBJ_ARRAY       = 1,
    OBJ_STRING      = 2,
    OBJ_VALUE_ARRAY = 3,   /* BaArrayItems */
    OBJ_BYTE_DATA   = 4,   /* BaByteData */
};
#define OBJ_TYPE_MASK  0x07u    /* head.flags 低 3 bits */
#define OBJ_FLAG_SSO   0x08u    /* head.flags bit 3: BaString SSO */

typedef struct BaArrayItems {
    AroObjectHeader head;
    VALUE             data[];    /* flex array */
} BaArrayItems;

typedef struct BaByteData {
    AroObjectHeader head;
    char              data[];
} BaByteData;

typedef struct BaArray {
    AroObjectHeader head;
    uint32_t          len, capa;
    BaArrayItems     *items;
} BaArray;

typedef struct BaString {
    AroObjectHeader head;
    uint32_t          len, capa;
    union {
        BaByteData *bytes;       /* heap-allocated */
        char        small[8];    /* SSO inline */
    };
} BaString;
```

### 5.3 サイズ比較 (iter 75 前後)

gc_copy backend (= 16 B GCHeader prefix だった moving 系) での 1 BaArray
あたりサイズ:

| 設計 | overhead | BaArray | 削減率 |
|---|---|---|---|
| iter 74 まで | 16 B framework GCHeader prefix + 8 B sample ObjectHeader | 16 + 24 = **40 B** | (baseline) |
| iter 75 Step C (head 16 B) | 16 B AroObjectHeader (dedicated gc_fwd) | 32 B | −20% |
| iter 75 Step C+ (overlay) | 8 B AroObjectHeader (fwd overlay) | **24 B** | **−40%** |

mark / mark_gen 系 (= non-moving、 元から 8 B GCHeader) は overhead が
8 + 8 = 16 B → 8 B に縮む (−50%)。

### 5.4 256/256 verification

各 backend × 8 test (T_array / T_string / T_methods / ...) × { plain, stress }
の **256/256 PASS** を維持。 AOT bake (= code_store 経由 SD compile + dlopen)
も全 backend × stress mode で動作確認済み。 (iter 75 当時の記録。 2026-12-01 の監査では
再実行していない。 backend 数 16 の頃の数で、 今の 15 backend とは合わない。)

---

## 6. 移行計画 (= 完了状況)

### ✅ Step 1: contract 抽象化 PoC (iter 62)

gc_copy.c で `struct ASTroGC` + `AROH_SCAN_EDGES` macro 化を実証。
他 backend は無修正のまま動作継続。

### ✅ Step 2: 全 backend を contract に port (iter 63-73)

15 個の他 backend を gc_copy.c と同パターンで refactor。 各 backend 単独で
oracle pass を確認しつつ port。

### ✅ Step 3: `runtime/precise_gc/` 切り出し (iter 74)

`gc_<algo>.c` 群を `sample/baruby_precise/` から `runtime/precise_gc/` に
移動。 `context.h` の contract macros を sample side に集約。

```
runtime/precise_gc/
  gc_types.h            # AroObjectHeader + AroGcCommonState + AroGcStats
  gc.h                  # public API (aro_gc_alloc / wb / collect / ...)
  gc_common.c           # default realloc_payload (header-aware)
  gc_inplace_mremap.h   # LargeObj realloc(3) / mremap(2) template
  gc_bump.c             # no-GC baseline
  gc_none.c             # libc malloc
  gc_copy.c             # Cheney semispace
  gc_copy_gen.c         # gen Cheney
  (gc_copy_gen_inc.c    # copy_gen の clone。 2026-05-26 の e60fa1508 で削除)
  gc_pinspace.h         # ピン領域 (copy / copy_gen が include、 2026-11-03 追加)
  gc_mark.c             # mark+sweep
  gc_mark_gen.c         # gen mark+sweep
  gc_mark_gen_inc.c     # SATB infra
  gc_mark_compact.c     # mark+compact
  gc_mark_compact_gen.c # gen + compact tenured
  gc_mark_bump_gen.c    # gen + bump tenured
  gc_mark_bitmap_gen.c  # gen + page bitmap
  gc_mark_card_gen.c    # gen + page-level remset
  gc_mark_freelist.c    # freelist mark+sweep
  gc_immix.c            # Immix
  gc_immix_gen.c        # gen Immix

sample/baruby_precise/
  context.h             # contract macros (AROH_SCAN_EDGES, ObjectType)
                        #   + sample struct (BaArray / BaString / ...)
  Makefile              # $(RUNTIME)/precise_gc/gc_$(GC).c を build に組み込む
  node.h                # #include "precise_gc/gc.h"
```

実装は **直接 `gc.c` umbrella を持たず**、 各 backend `.c` をそのまま
build に組み込む形 (= Makefile が `GC_SRC := $(PRECISE_GC_DIR)/gc_$(GC).c`
で選択)。 共通 utility は `gc_common.c` に集約 (今は `aro_gc_alloc` の wrapper・
weak default 群・STRESS の env・finalizer / ephemeron の walk。 `aro_gc_realloc_payload` は
iter 76 で sample 側へ移った)。

### ✅ Step B (iter 75): framework から kind 排除

旧 `aro_gc_alloc(c, kind, size)` の `kind` 引数を排除。 sample が
`head.flags` の type tag で全 dispatch を所有。 framework は category
(SCAN / BYTE / FREE) すら知らず、 SCAN_EDGES の callback dispatch で完結。

### ✅ Step C (iter 75): 統一 AroObjectHeader

framework GCHeader prefix 廃止 → `AroObjectHeader` を payload offset 0
に置く統一 header に。 sample 構造体は `head` を先頭 field に持つ。
gc_types.h を新設し、 sample の context.h が directly include。

### ✅ Step C+ (iter 75): Cheney 系 fwd overlay

`ARO_GC_HAS_FWD` を mark_compact / mark_compact_gen のみに限定。 Cheney
系 5 backend で fwd ptr を payload[8..15] overlay 配置に変更。 14 / 16
backend で AroObjectHeader = **8 B**。

### ✅ Phase 2a (2026-05): compile-time STORE 漏れ audit

`ARO_GC_EDGE` qualifier 導入 (= `ARO_GC_WB_AUDIT=1` build で `const`
展開)。 `-Werror=discarded-qualifiers` + `-Werror=cast-qual` 併用で
memcpy bypass も含む 3 種の WB 漏れパターンを compile error 化。 詳細は
§3.3 Layer 1 + `docs/wb_audit.md`。 framework の `(uintptr_t)` 中継 cast
で `ARO_STORE` 等の approved bypass のみ通過、 sample の事故 bypass は
全部 reject。

### ✅ Phase 3 (2026-05): scramble 廃止 + round-robin PURGE

- `copy_scramble` backend 廃止、 ID 17 は再利用しない (= 既存 baked code
  store 互換性保持)
- scramble feature (= XOR + R rotation) 全削除、 `AroGcCommonState` から
  `scramble_R` / `scramble_R_old` field 削除、 `ARO_TOUCH` / `ARO_ENCODE`
  macro 削除、 sample API 簡素化 (= `VAL2ARY` 等が直接 cast に)
- `gc_copy` の PURGE mode を **64 GiB virtual round-robin** に refactor
  (= init 一括 reserve、 各 GC で次 plane mprotect R/W + 旧 from-space
  mprotect PROT_NONE + madvise DONTNEED)
- per-GC cost は旧 PURGE (= mmap/munmap) より軽量、 catch 力は確定的
  (= stale ptr deref が確実 SEGV、 visit_edge 漏れは次 GC scan 時点で
  SEGV)
- 16 → 15 backend、 net -550 行

### ✅ Step 4: 他 sample で採用 (ascheme_precise・koruby)

`sample/ascheme_precise` (Scheme) と `sample/koruby` (2026-05-27 の 7940ab1f0 で fork、
2026-06 から v2 として作り直し) が採用。 koruby で足りなかった hook は framework に
足した (`ARO_VALUE`、 `AROH_WEAK_WALK` / `AROH_EPHEMERON_WALK` / `AROH_GC_SAFEPOINT` /
`AROH_MAJOR_BEGIN`・`_END`、 ピン領域など。 §3.4)。 pystro / abruby などは未採用。

---

## 7. 残課題

### 7.1 multi-thread 対応

現状 single-thread 前提。 parallel mutator を入れるなら:

- **TLAB (Thread-Local Allocation Buffer)**: per-thread bump area で lock
  contention 回避。 framework に optional な thread-local field を追加。
- **STW (Stop-the-World)**: GC 中に mutator を止める仕組み。 safepoint
  protocol を framework に入れる。
- **concurrent / incremental**: SATB or incremental update barrier。

これらは ASTro が parallel execution を採用する段で contract 拡張する。
TLAB は contract に optional macro として後付け可能、 STW は framework
内部実装で吸収できる見込み。

### 7.2 (解決済) walker (sp_offset bake) の framework 化

`walk_bake_sp_offset` は iter 72 (2026-05-22) で削除され、 sp_offset は parse 中に
決まるようになった (`sample/baruby_precise/docs/done.md` の (72))。 この項は不要。

### 7.3 `VALUE_DEF` 採否

ASTroGen に「`VALUE_DEF` で値の構造宣言」 を追加すれば、 contract macro
(特に SCAN_EDGES) を自動生成できる可能性。 ただし baruby_precise の現状
manual macro でも実用可能性が確認できたので、 価値判断は他 sample が
contract を採用する段で再評価。

### 7.4 (実装済) finalizer / weak ref

finalizer (`aro_gc_finalize_register` + `AROH_FINALIZE`)、 sample の弱い表
(`AROH_WEAK_WALK`)、 ephemeron (`AROH_EPHEMERON_WALK`) が入った (§3.4)。
finalizer は順序付け (topological) をしない。 Ruby の `ObjectSpace.define_finalizer` の
ような「利用者のコードを走らせる」 finalizer は sample 側で GC の後に走らせる
(koruby: 2026-10-27 の d4724800a)。

### 7.5 backend-local `HDR_*` macro の統一

各 backend が file-local に `HDR_MARKED` / `HDR_OLD` / `HDR_FORWARDED` 等を
define してる (= 旧 GCHeader 由来の HDR_ prefix)。 file-local なので衝突は
ないが、 命名が統一されておらず読みづらい。 将来 `GCF_*` (gc_flags) など
にまとめる余地。 cosmetic only。

### 7.6 fwd overlay 共通化

Cheney 系 5 backend が `fwd_overlay_get/set` inline helper を重複定義
(8 行 × 5 = 40 行)。 gc_types.h に集約する余地。 cosmetic only。

---

## 7.7 conservative GC からの migration: 教訓

`sample/ascheme_precise` (= ascheme の Boehm libgc → precise GC framework
migration) で得た知見。 同様の migration をやる sample 開発者向け。

### 落とし穴

conservative GC (libgc) で書かれた既存コードは **C local の VALUE を root
として暗黙に依存** している。 patterns:

```c
/* (1) C local が VALUE を保持 + alloc 跨ぎ */
VALUE v = read_form(c, &r);
*tail = scm_cons(c, v, SCM_NIL);  /* alloc → v が moving GC で迷子 */

/* (2) heap interior pointer + alloc 跨ぎ */
VALUE *tail = &SCM_PTR(*tail)->pair.cdr;   /* heap obj 内部を指す */
*tail = scm_cons(c, v, SCM_NIL);            /* alloc → tail が指す obj が move → stale */

/* (3) host-allocated buffer が GC heap 経由 */
char *src = (char *)aro_gc_alloc_byte(c, sz);  /* root に登録してない */
parse(src);                                      /* alloc → src の指す buffer が sweep */
```

libgc は C stack を保守的に scan するので (1)(2) は問題なし。 (3) は libgc
が heap chunk を scan するので host malloc 経由なら問題なし。

precise GC では:
- (1) → sp[k] に park し reload
- (2) → cons cell 自身を sp[k] に park、 update は cell の field access 経由
- (3) → libc malloc (= GC heap 外) で確保

### 検証戦略: stress + purge を Phase 1 から必須に

migration の各 phase で **「test 全 PASS」だけ**を成功判定にすると **gentle
testing** で gap が露呈せず、 後で massive な debug loop が必要になる
(= ascheme_precise でこれを経験)。

**Phase 1 から `make ARO_GC_WB_AUDIT=1 GC=copy` build + `ASTRO_GC_STRESS=1
ASTRO_GC_PURGE=1` で全 test を回す** こと:
- `ARO_GC_WB_AUDIT=1` build = STORE 漏れ compile-time catch (= Phase 2a、 §3.3 Layer 1)
- `STRESS=1` = GC trigger point ごとに必ず GC 発火 (= gap 露呈確率 max)
- `PURGE=1` = gc_copy で 64 GiB round-robin、 stale ptr 確定 SEGV (= §3.3 Layer 2)
- 組合せ = WB / root tracking / visit_edge gap を **即座に SEGV / compile error** で検出

普通の test (= audit なし) では「動いてる」 状態のまま gap が隠れる。

### 推奨 migration 工程

```
Phase 1. AroObjectHeader 追加 + GC_malloc → aro_gc_alloc
         → audit + stress + purge で 1 test PASS まで

Phase 2. precise root tracking (sp[] / sframe / VISIT_ROOTS)
         → audit + stress + purge で全 test PASS

Phase 3. SCAN_EDGES (各 obj 型)
         → audit + stress + purge で全 test PASS

Phase 4. 特殊機構 (call/cc / continuation / etc.)
         → audit + stress + purge で全 test PASS

Phase 5. 外部 resource (GMP / FILE * / etc.)
         → finalizer hook + aro_gc_account_external、 stress で leak 検証

Phase 6. 全 15 backend で stress + 通常 mode 両方 PASS
```

各 phase で stress + purge (GC=copy) PASS を必須にする (旧版の 「scramble」 は
2026-05-27 に廃止)。 これを破ると後段で返ってくる。 世代別 backend の barrier の漏れは
copy では見えないので、 最後に copy_gen などでも STRESS を流す (§4 (D))。

### finalizer / external resource 注意

GMP buffer のような外部 libc-malloc'd memory は:
1. libc malloc (= GC heap 外) で確保
2. owning obj (= OBJ_BIGNUM) を `aro_gc_finalize_register` で登録
3. `AROH_FINALIZE` macro で sweep 時に free
4. `aro_gc_account_external(c, +sz / -sz)` で framework に外部 memory pressure
   を通知 (= さもないと bignum-heavy code で GC trigger せず leak)

GC heap 内 (= aro_gc_alloc_byte) に external resource を置くと、 owning
obj から SCAN_EDGES edge がないので sweep で free され、 owning obj の
内部 ptr が stale 化。 必ず外部 (= libc malloc)。

---

## 8. 参考

- [MMTk](https://www.mmtk.io/) — Memory Management Toolkit (Rust)。 ASTro の
  contract macro 抽象は MMTk の VMBinding trait と概念的に同じ (= callback
  semantics + compile-time monomorphization、 C では macro/inline で代替)。
  同じ所・違う所の表は [gc_vs_mmtk.md](gc_vs_mmtk.md)
- [HotSpot Klass](https://wiki.openjdk.org/display/HotSpot/Class+Loading) —
  oop offset table の layout-table 派の例
- [sample/baruby_precise/docs/runtime.md](../sample/baruby_precise/docs/runtime.md)
  — semi-space (Cheney) GC の実装詳細、 §5.7 に必須二大パターンの code 例
- [sample/baruby_precise/docs/perf.md](../sample/baruby_precise/docs/perf.md)
  — backend × 35 bench の matrix 実測 (同 doc は 15 backend = 11 実用 + 4 特殊用途)
- [sample/baruby_precise/docs/todo.md](../sample/baruby_precise/docs/todo.md)
  — 個別 backend 改善の todo
