# ASTro の precise GC と MMTk の違い

`runtime/precise_gc/` (ASTro。 以下 A) と [MMTk](https://www.mmtk.io/) (以下 M) を、 観点ごとに
「同じ / 似ている / 違う / A だけ / M だけ / 未確認」 で比べた表 (2026-12-01、 user の依頼「同じなら同じと」)。
性能は比べない。 設計の考え方は `gc_design.md`、 A の各 backend は `gc_runtime.md`。

**見た版**

- A: astro master c64227956 (2026-12-01)。 koruby_precise の使い方も含む。
- M: mmtk-core `42c1ac176c4d931c5503e880e650bb9e84bf802c` (2026-10-14、 CRuby master の
  `gc/mmtk/Cargo.toml` が指す版。 `~/.cargo/git/db/mmtk-core-e070c0ac3da07192` から読んだ)。
  M の行番号はこの版の `src/` から。
- CRuby の MMTk binding: `~/ruby/src/master` fe0aed1a93 (2026-11-30) の `gc/mmtk/` (以下 R)。
  「M の機能を R がどう使うか」 の例として引く。

## 表

| # | 観点 | 判定 | A | M |
|---|---|---|---|---|
| 1 | 言語処理系との境界 | 似ている (A には Collection / ActivePlan / ReferenceGlue に当たるものが無い) | sample が C の macro `AROH_*` を定義する (`AROH_SCAN_EDGES` / `AROH_VISIT_ROOTS` / `AROH_FINALIZE` / `AROH_WEAK_WALK` / `AROH_EPHEMERON_WALK` など。 gc.h:296-325, 917-921、 `gc_design.md` §2.5) | `VMBinding` trait が `ObjectModel` / `Scanning` / `Collection` / `ActivePlan` / `ReferenceGlue` と `VMSlot` を束ねる (vm/mod.rs:47-65) |
| 2 | 組み立ての時期 | 違う | GC の種類はビルド時に 1 つ選ぶ (`-DBARUBY_GC=<n>`、 gc_types.h:22-47)。 sample の hook は macro で backend の .c に inline | VM との結合は Rust の generic (`VMBinding` を型引数に monomorphize)。 plan は実行時の option で選び `Box<dyn Plan>` (util/options.rs:904、 plan/global.rs:79-113) |
| 3 | object の走査の形 | 同じ (slot の番地を visitor に渡し、 visitor が読んで書き戻す) | `AROH_SCAN_EDGES(payload, size, ctx, visit)`、 `visit(ctx, void **slot)` (gc.h:132-163) | `Scanning::scan_object` に `SlotVisitor::visit_slot(slot)` (vm/scanning.rs:12, 218)。 M にはほかに slot を作らずに辿る `scan_object_and_trace_edges` もある (243) |
| 4 | root の与え方 | 似ている (どちらも binding が列挙する。 M はスレッドごと / VM 全体に分け、 work packet にする) | `AROH_VISIT_ROOTS(c, ctx, visit)` 1 つ (gc.h:296-325)。 koruby は値スタック `[slots-4, slots_top)` と VM の表 (koruby context.h:2501-) | `scan_roots_in_mutator_thread` と `scan_vm_specific_roots` が `RootsWorkFactory` で root の slot を渡す (vm/scanning.rs:278, 293)。 R はどちらも `scan_vm_specific_roots` で済ませる (R scanning.rs:97-107) |
| 5 | 保守的な stack 走査 | M だけ | 無い。 C のローカルは根ではない (`gc_design.md` §4、 koruby `gc_frame_slots.md` §1) | VO bit (`vo_bit` feature) の `is_mmtk_object` で「object の先頭か」 を答え (memory_manager.rs:729)、 binding が見つけた object を pinning root として渡す (`create_process_pinning_roots_work`、 vm/scanning.rs:140)。 R は使う (R mmtk.c:1420) |
| 6 | C の関数の一時 root | A だけ | `ARO_ROOT_SCOPE_START` / `ARO_ROOT` / `_END` (gc.h:174-277。 baruby_precise / ascheme_precise が使う、 koruby v2 は slots と `korb_ref`) | core には無い (root の在処は binding の責任)。 M の src/ で探して見当たらなかった |
| 7 | object の header | 違う | framework が持つ 8 B (sliding compactor だけ 16 B) の `AroObjectHeader` を payload の先頭に置く: sample の `flags`、 GC の `gc_flags`・`gc_size` (gc_types.h:139-161) | 決まった header は無い。 VM が metadata ごとに header の中か side かを宣言する (`LOCAL_MARK_BIT_SPEC` など、 vm/object_model.rs:95-130)。 大きさは `get_current_size` で VM に聞く (420) |
| 8 | forwarding | 似ている (どちらも旧 object の一部を上書きして新しい番地を残す。 A は置き場が固定) | Cheney 系は `FORWARDED` bit + payload[8..15] に新しい番地 (gc_copy.c:63-73)。 sliding compactor は専用の `gc_fwd` (gc_types.h:158-160) | VM が `LOCAL_FORWARDING_POINTER_SPEC` / `LOCAL_FORWARDING_BITS_SPEC` の置き場を決める (vm/object_model.rs:105, 111)。 R は pointer を header に (R object_model.rs:27-28) |
| 9 | mark bit などの置き場 | 似ている (A は header が主、 M は spec 次第で side も) | 多くは `gc_flags`。 mark_bitmap_gen / mark_card_gen は page の bitmap、 immix は line の mark と epoch (`gc_runtime.md` §2.8, §2.10) | side metadata の枠組み (`util/metadata/`)。 R は mark / pinning bit を side に (R object_model.rs:33-37) |
| 10 | GC の種類 | 違う (対応は下の表) | 15 種 (ID 1..16、 7 は欠番。 `gc_runtime.md` §1.1) | 12 種の `PlanSelector` (util/options.rs:29-57)。 R が選べるのは NoGC / MarkSweep / Immix / StickyImmix、 既定 StickyImmix (R api.rs:177-184) |
| 11 | 移動 | 似ている | copy 系・mark_compact 系・世代別の nursery が動かす。 immix は動かさない (`gc_runtime.md` §2.8) | plan ごとの `moves_objects` (plan/*/global.rs)。 Immix は既定で defrag の移動あり (`immix_non_moving` feature で止める、 plan/immix/global.rs:44) |
| 12 | 割り当て | 似ている (bump / free list / Immix の line-block を両方持つ。 M は mutator スレッドごとの allocator) | backend ごとに 1 つ。 bump 系は速い道を呼び出し側に inline (gc.h:518-856) | `Mutator` ごとの allocator、 `AllocationSemantics` で Default / Immortal / Los / NonMoving などを選ぶ (plan/global.rs:1010-1034、 memory_manager.rs:195, 223) |
| 13 | 大きい object | 似ている (どちらも動かさない別の空間) | 4 KiB 以上 (copy / mark_compact) などを malloc / mmap の `LargeObj` に (gc_copy.c:104-126) | `Los` 意味論と large object space (plan/global.rs:1017-1023、 policy/largeobjectspace.rs) |
| 14 | 世代別の write barrier の原理 | 同じ (object remembering の post-write barrier: old で未記録の object への初回の書き込みで object を覚え、 印で 2 回目以降を飛ばす) | `aro_gc_store(c, holder, slot, v)`: `OLD && !DIRTY` なら `aro_gc_remember` (gc.h:1036-1046) | `ObjectBarrier` (plan/barriers.rs:19-29)。 世代別の plan の既定 (plan/generational/mod.rs:40)、 StickyImmix も (plan/sticky/immix/global.rs:49) |
| 15 | barrier の種類 | 似ている (A に field barrier は無い。 SATB は A の mark_gen_inc だけ) | 無し / object (bit in head) / page 単位 (mark_card_gen) / SATB (mark_gen_inc) (`gc_design.md` §3.1) | NoBarrier / ObjectBarrier / FieldBarrier / SATBBarrier (plan/barriers.rs:19-29) |
| 16 | barrier の書き漏れの検出 | A だけ | 辺の欄に `ARO_GC_EDGE` を付け、 監査ビルドで `const` にして直接代入をコンパイル エラーに (gc_types.h:109-137、 `wb_audit.md`)。 copy_gen の `ARO_GC_VERIFY_WB` | M の src/ で相当するものは見当たらなかった (barrier を呼ぶのは binding の責任) |
| 17 | 弱い参照 | 似ている (どちらも閉包の後に binding が自分の表を辿り、 生死と新しい番地を聞く) | `aro_gc_finalize_walk` の中で `AROH_WEAK_WALK`、 `aro_gc_finalize_check` / `aro_gc_finalize_contents` (gc.h:858-908) | `Scanning::process_weak_refs` / mark-compact 用の `forward_weak_refs` (vm/scanning.rs:399, 416)。 Java 型の soft / weak / phantom は `ReferenceProcessors` (util/reference_processor.rs:21) |
| 18 | ephemeron | 似ている (どちらも不動点まで繰り返す。 M に専用の API は無い) | `AROH_EPHEMERON_WALK` が true の間繰り返す (gc_common.c:206-214) | `process_weak_refs` が true を返すと閉包の後にもう一度呼ばれる (vm/scanning.rs:322-323)。 ephemeron はこの道で binding が作る (scheduler/work_bucket.rs:162) |
| 19 | finalizer | 違う | 死んだ payload に `AROH_FINALIZE` を GC の中で呼ぶ (C の後始末。 復活させない。 gc.h:858-889) | `add_finalizer` / `get_finalized_object`: 死んだ object を生き返らせて VM に渡し、 後で走らせる (memory_manager.rs:872, 932) |
| 20 | pin | 似ている (A は確保の時に決め、 後から pin できない) | `aro_gc_alloc_byte_pinned_raw` / `aro_gc_alloc_pinned_raw` (gc.h:413-427) | `pin_object` / `unpin_object` / `is_pinned` (`object_pinning` feature、 memory_manager.rs:891-917)、 `NonMoving` 意味論 (plan/global.rs:1033) |
| 21 | 番地の隔離 (quarantine) | A だけ | ピン領域の死んだ slot を `aro_gc_quarantine_release` まで再利用しない (gc_pinspace.h:1-5, 77-91) | M の src/ で相当するものは見当たらなかった |
| 22 | 並列・並行 | 違う | 単一スレッド。 確保した mutator のスレッドでそのまま止めて回収する (`gc_design.md` §7.1) | GC worker スレッド (既定は CPU 数、 util/options.rs:906) と work packet (scheduler/)。 並行の plan もある (ConcurrentImmix・LXR) |
| 23 | GC を起こす条件 / heap の大きさ | 違う | backend ごとの閾値 `max(MIN, 2 × live)`、 仮想 64 GiB の予約で上限なし (`gc_runtime.md` §2.1.4、 gc.h:16-44) | `GCTriggerSelector`: FixedHeapSize / DynamicHeapSize / Delegated (util/options.rs:695-702)。 既定は物理メモリの半分の固定 (997)。 R は `MMTK_HEAP_MODE` に fixed / dynamic / ruby (R api.rs:110-125) |
| 24 | nursery の大きさ | 似ている (どちらも伸び縮みする) | copy_gen の若い領域は minor の生き残りで倍 / 半分 (gc_copy_gen.c:647-678) | `NurserySize::Bounded { min, max }` (util/options.rs:518-526) |
| 25 | 外部メモリの圧力 | 似ている | `aro_gc_account_external(c, ±bytes)` を閾値に足す (gc_common.c:226-244) | `counted_malloc` (`malloc_counted_size` feature) が heap の大きさに数える (memory_manager.rs:498-502) |
| 26 | GC の一時停止 | 同じ (確保を続けながら回収だけ止める) | `common.disabled` (GC.disable、 gc_types.h:190-192) | `disable_collection` (memory_manager.rs:592-594) |
| 27 | heap の全 object の列挙 | 同じ (visitor の間に確保・GC してはならない) | `aro_gc_each_object` (gc.h:474-483) | `MMTK::enumerate_objects` (`vo_bit` feature、 mmtk.rs:520-545) |
| 28 | STRESS | 似ている (A は確保の回数、 M はバイト数) | `ASTRO_GC_STRESS=N`: N 回の確保ごと (gc_common.c:120-142) | `stress_factor` (バイト)、 `precise_stress` (util/options.rs:936-945) |
| 29 | 古い pointer の検出 | 似ている (どちらも死んだ所を mprotect する。 A は copy の退役した半空間、 M は object ごとのページ) | `ASTRO_GC_PURGE=1` (copy のみ、 gc_copy.c:81-93, 902-1005) | `PageProtect` plan (util/options.rs:42-44) |
| 30 | heap の検査 | 似ている (A は部分的) | copy の `ASTRO_GC_EDGE_CHECK`、 copy_gen の `ARO_GC_VERIFY_WB` (`gc_design.md` §3.3) | `sanity` feature の全 heap 検査 (mmtk.rs:21, 33、 util/sanity/sanity_checker.rs)、 `extreme_assertions` feature |
| 31 | 静的検査 (koruby の CodeQL の 18 規則に当たるもの) | A だけ (M 側は未確認の部分あり) | `sample/koruby_precise/codeql/` (GC をまたぐ古い値・借りた pointer・holder の取り違え・SCAN_EDGES の形・弱い表の読み方) | mmtk-core の src/ と docs/ に CodeQL は無い。 Rust の型と所有で守る範囲は広いが、 binding 側 (C の CRuby など) の検査は M の外。 CI の設定は見ていない |

### GC の種類の対応 (行 10 の内訳)

| A | M | 判定 |
|---|---|---|
| `none` / `bump` | `NoGC` | 同じ (回収しない) |
| `copy` | `SemiSpace` | 同じ (半空間の copy) |
| `copy_gen` | `GenCopy` | 同じ (copy の nursery + 半空間の mature) |
| `immix` | `Immix` | 似ている (A は移動しない v1、 M は defrag で動かす) |
| `immix_gen` | `GenImmix` | 似ている (copy の nursery + Immix の mature。 A の mature は動かない) |
| `mark` | `MarkSweep` | 似ている (どちらも動かさない mark & sweep。 M の空間の作りは比べていない) |
| `mark_compact` | `Lisp2` | 同じ (Lisp-2 の滑らせる compactor) |
| `mark_gen` / `mark_bitmap_gen` | `StickyImmix` | 似ている (sticky mark bit の世代別。 A は mark & sweep、 M は Immix) |
| `mark_gen_inc` | `ConcurrentImmix` | 似ている (SATB。 A は incremental の形だけで実質 STW、 M は並行) |
| `mark_compact_gen` / `mark_bump_gen` / `mark_card_gen` / `mark_freelist` | — | A だけ |
| — | `PageProtect` (A では copy の PURGE が近い) / `OVC` / `LXR` | M だけ |

## 内訳

上の表 31 行: 同じ 4 (3・14・26・27)、 似ている 16、 違う 6 (2・7・10・19・22・23)、 A だけ 4 (6・16・21・31)、
M だけ 1 (5)、 未確認 0。 ただし 31 は M 側の CI を、 6・16・21 は「M の src/ を探して見当たらなかった」 で、
無いことを証明したわけではない。 種類の対応表 11 行: 同じ 4、 似ている 5、 A だけ 1、 M だけ 1。
