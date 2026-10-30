// gc_mark_gen.c — backend #3: non-moving mark&sweep with 2 generations,
// slab/page allocated.
//
// Heap layout: same slab pages as gc_mark.c (9 size classes, 16 KiB
// pages, large-obj path for >4 KiB).  All allocations come from those
// pages; no libc malloc.
//
// Generation tracking: each GCHeader carries an `old` bit.  Young
// objects form a single-linked list through GCHeader.young_next; the
// list head is `young_head`.  Old objects don't need a list since the
// major sweep walks pages directly.  Saves 8 B/header vs the old
// young+old doubly-linked design.
//
// Minor GC:
//   1. Mark from roots + dirty remset (old objects with heap writes).
//   2. Walk young_head list.  Marked → promote in place (set old=true,
//      clear marked); unmarked → return slot to size-class freelist.
//      The young list is empty post-minor (promoted survivors are no
//      longer "young").
//
// Major GC:
//   1. Mark from roots through both generations.
//   2. Walk young_head: promote marked young in place; free unmarked.
//   3. Walk all pages by region (slot-prefix walk).  Free unmarked old
//      slots; clear marked bit on survivors.  Free slots are skipped.
//
// Write barrier: WB on heap-pointer write into an old object marks it
// dirty + pushes to the remset.  Minor scan walks just the remset, not
// the whole old set.

#define _GNU_SOURCE      /* mremap (no MAYMOVE) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "context.h"
#include "astro_debug.h"
#include "gc.h"

/* iter 75 Step C: framework GCHeader 廃止。 AroObjectHeader が payload
 * offset 0 にあり、 gc_flags の bit を backend-local で割り当てる。
 *
 * gc_flags layout:
 *   bit 0  : MARKED
 *   bit 1  : OLD
 *   bit 2  : DIRTY
 *   bit 3  : FREE
 *   bits 4-5: AGE (= 0..3; promote at PROMOTE_AGE)
 */

#define HDR_MARKED_BIT   (uint16_t)0x0001u
#define HDR_OLD_BIT      (uint16_t)0x0002u
#define HDR_DIRTY_BIT    (uint16_t)0x0004u
#define HDR_FREE_BIT     (uint16_t)0x0008u
#define HDR_AGE_SHIFT    4
#define HDR_AGE_MASK     ((uint16_t)0x0030u)
#define PROMOTE_AGE      3u
#define HDR_SET_FREE(h)    ((h)->gc_flags |= HDR_FREE_BIT)
#define HDR_CLR_FREE(h)    ((h)->gc_flags &= (uint16_t)~HDR_FREE_BIT)
#define HDR_MARKED(h)      (((h)->gc_flags & HDR_MARKED_BIT) != 0)
#define HDR_SET_MARKED(h)  ((h)->gc_flags |= HDR_MARKED_BIT)
#define HDR_CLR_MARKED(h)  ((h)->gc_flags &= (uint16_t)~HDR_MARKED_BIT)
#define HDR_OLD(h)         (((h)->gc_flags & HDR_OLD_BIT) != 0)
#define HDR_SET_OLD(h)     ((h)->gc_flags |= HDR_OLD_BIT)
#define HDR_CLR_OLD(h)     ((h)->gc_flags &= (uint16_t)~HDR_OLD_BIT)
#define HDR_DIRTY(h)       (((h)->gc_flags & HDR_DIRTY_BIT) != 0)
#define HDR_SET_DIRTY(h)   ((h)->gc_flags |= HDR_DIRTY_BIT)
#define HDR_CLR_DIRTY(h)   ((h)->gc_flags &= (uint16_t)~HDR_DIRTY_BIT)
#define HDR_IS_FREE(h)     (((h)->gc_flags & HDR_FREE_BIT) != 0)
#define HDR_GET_AGE(h)     (uint16_t)(((h)->gc_flags & HDR_AGE_MASK) >> HDR_AGE_SHIFT)
#define HDR_SET_AGE(h, a)  ((h)->gc_flags = (uint16_t)                         \
                            (((h)->gc_flags & (uint16_t)~HDR_AGE_MASK)         \
                             | (((uint16_t)(a) << HDR_AGE_SHIFT) & HDR_AGE_MASK)))

typedef struct FreeSlot {
    struct FreeSlot *next;
} FreeSlot;

static inline FreeSlot *
free_slot_link(void *payload)
{
    return (FreeSlot *)((char *)payload + sizeof(AroObjectHeader));
}

#define ALIGN8(n) (((n) + 7u) & ~(size_t)7u)

#define NUM_SIZE_CLASSES 9
static const size_t size_class_bytes[NUM_SIZE_CLASSES] = {
    32, 64, 128, 256, 512, 1024, 2048, 3072, 4096
};

#define PAGE_SIZE       (16u * 1024u)
#define PAGE_HDR_BYTES  16

typedef struct Page {
    struct Page *next;
    uint16_t class_idx;
    uint16_t _pad0;
    uint32_t _pad1;
} Page;
_Static_assert(sizeof(Page) == PAGE_HDR_BYTES, "Page header size mismatch");

typedef struct LargeObj {
    struct LargeObj *next;
    size_t           map_bytes;
    /* payload follows */
} LargeObj;

static inline void *
large_payload(LargeObj *lo)
{
    return (void *)(lo + 1);
}

#define MAJOR_THRESHOLD_MIN  (16u * 1024u * 1024u)

// ----------------------------------------------------------------------------
// ASTroGC: process-scope GC instance.  See docs/gc_design.md §3.
// ----------------------------------------------------------------------------
typedef struct ASTroGC {
    AroGcCommonState common;   /* MUST be first field */
    Page     *page_head[NUM_SIZE_CLASSES];
    FreeSlot *freelist[NUM_SIZE_CLASSES];
    LargeObj *large_head;
    /* young set: contiguous array of pointers (was per-header young_next list). */
    AroObjectHeader **young_objs;
    size_t            young_objs_cnt;
    size_t            young_objs_capa;
    size_t young_bytes;
    size_t old_bytes;
    size_t young_threshold;
    size_t old_alloc_since_major;
    size_t old_major_threshold;
    CTX  *ctx;
    bool  in_minor;
    AroObjectHeader **gray_buf;
    size_t            gray_cnt;
    size_t            gray_capa;
    AroObjectHeader **remset_buf;
    size_t            remset_cnt;
    size_t            remset_capa;
    bool              remset_overflow;
    /* N-survive support: promoted-in-this-minor buffer (= for post-sweep
     * "promote-time WB" scan).  scan_saw_young is set by mark_edge / a
     * dedicated check edge visitor when a remset / promoted obj's scan
     * encounters a non-OLD target. */
    AroObjectHeader **promoted_buf;
    size_t            promoted_cnt;
    size_t            promoted_capa;
    bool              scan_saw_young;
} ASTroGC;

/* Field aliases — expand to `gc->field` so every helper must have an
 * `ASTroGC *gc` in scope.  No module-static `g_astro_gc` — instance is
 * heap-alloc'd in aro_gc_init and reached via `c->astro_gc`. */
#define page_head             (gc->page_head)
#define freelist              (gc->freelist)
#define large_head            (gc->large_head)
#define young_objs            (gc->young_objs)
#define young_objs_cnt        (gc->young_objs_cnt)
#define young_objs_capa       (gc->young_objs_capa)
#define young_bytes           (gc->young_bytes)
#define old_bytes             (gc->old_bytes)
#define young_threshold       (gc->young_threshold)
#define old_alloc_since_major (gc->old_alloc_since_major)
#define old_major_threshold   (gc->old_major_threshold)
#define gc_ctx                (gc->ctx)
#define in_minor              (gc->in_minor)
#define gray_buf              (gc->gray_buf)
#define gray_cnt              (gc->gray_cnt)
#define gray_capa             (gc->gray_capa)
#define remset_buf            (gc->remset_buf)
#define remset_cnt            (gc->remset_cnt)
#define remset_capa           (gc->remset_capa)
#define remset_overflow       (gc->remset_overflow)
#define promoted_buf          (gc->promoted_buf)
#define promoted_cnt          (gc->promoted_cnt)
#define promoted_capa         (gc->promoted_capa)

static inline void
promoted_push(ASTroGC *gc, AroObjectHeader *h)
{
    if (promoted_cnt >= promoted_capa) {
        promoted_capa = promoted_capa ? promoted_capa * 2 : 256;
        promoted_buf = (AroObjectHeader **)realloc(promoted_buf, promoted_capa * sizeof(AroObjectHeader *));
        if (!promoted_buf) abort();
    }
    promoted_buf[promoted_cnt++] = h;
}

static inline void
young_push(ASTroGC *gc, AroObjectHeader *h)
{
    if (young_objs_cnt >= young_objs_capa) {
        young_objs_capa = young_objs_capa ? young_objs_capa * 2 : 1024;
        young_objs = (AroObjectHeader **)realloc(young_objs, young_objs_capa * sizeof(AroObjectHeader *));
        if (!young_objs) abort();
    }
    young_objs[young_objs_cnt++] = h;
}

const char *aro_gc_backend_name = "mark_gen";

void
aro_gc_init(CTX *c)
{
    ASTroGC *gc = (ASTroGC *)calloc(1, sizeof(ASTroGC));
    if (!gc) { perror("calloc ASTroGC"); abort(); }
    c->astro_gc = gc;
    gc_ctx = c;
    young_threshold     = 16u * 1024u * 1024u;
    old_major_threshold = MAJOR_THRESHOLD_MIN;
    if (aro_gc_stress_init(c, "mark_gen") && gc->common.stress_interval <= 1) young_threshold = 0;   /* every allocation: every collection a full one */
}

// ---------------------------------------------------------------------------
// Slab management
// ---------------------------------------------------------------------------

static inline int
size_class_for(size_t slot_total)
{
    // iter 44: O(1) clz-based dispatch — see gc_mark.c for rationale.
    if (slot_total <= 32) return 0;
    if (slot_total > 4096) return -1;
    int bits = 64 - __builtin_clzll(slot_total - 1);
    int c = bits - 5;
    if (c == 7 && slot_total > 3072) c = 8;
    return c;
}

static void
new_page(ASTroGC *gc, int class_idx)
{
    void *raw = mmap(NULL, PAGE_SIZE, PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) { perror("mmap"); abort(); }
    Page *p = (Page *)raw;
    p->class_idx = (uint16_t)class_idx;
    p->next = page_head[class_idx];
    page_head[class_idx] = p;

    // Populate freelist HIGH → LOW so pop returns LOW → HIGH (memory
    // order, friendly to the prefetcher).
    size_t sb = size_class_bytes[class_idx];
    size_t n_slots = (PAGE_SIZE - PAGE_HDR_BYTES) / sb;
    char *slot = (char *)p + PAGE_HDR_BYTES + (n_slots - 1) * sb;
    for (size_t i = 0; i < n_slots; i++) {
        AroObjectHeader * const h = (AroObjectHeader *)slot;
        HDR_SET_FREE(h); h->flags = 0;
        /* size / marked / old / dirty already 0 from mmap zero. */
        /* Freelist holds SLOT POINTERS (= AroObjectHeader *), matching
         * mark_freelist / sweep_old_pages convention.  The FreeSlot link
         * is overlaid at slot + sizeof(AroObjectHeader) via free_slot_link. */
        free_slot_link(h)->next = freelist[class_idx];
        freelist[class_idx] = (FreeSlot *)h;
        slot -= sb;
    }
}

static AroObjectHeader *
slab_alloc(ASTroGC *gc, size_t payload_size, int class_idx)
{
    if (!freelist[class_idx]) new_page(gc, class_idx);
    FreeSlot *fs = freelist[class_idx];
    AroObjectHeader * const h = (AroObjectHeader *)fs;   /* slot start */
    freelist[class_idx] = free_slot_link(h)->next;        /* link lives at h + sizeof(header) */
    h->flags     = 0;     /* sample sets later */
    h->gc_flags  = 0;     /* clear FREE bit (was set by sweep/new_page) */
    h->gc_size   = (uint32_t)payload_size;
    young_push(gc, h);
    /* iter 35 fairness fix: charge `ALIGN8(payload)`
     * (= "alloc bytes") instead of bare payload_size, matching the
     * bump-pointer gen backends' nursery_top measure.  Without this,
     * 16 MiB threshold meant different things across backends. */
    young_bytes += ALIGN8(payload_size);
    return h;
}

static AroObjectHeader *
large_alloc(ASTroGC *gc, size_t payload_size)
{
    size_t need = sizeof(LargeObj) + ALIGN8(payload_size);
    size_t map_bytes = (need + PAGE_SIZE - 1) & ~(size_t)(PAGE_SIZE - 1);
    void *raw = mmap(NULL, map_bytes, PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) { perror("mmap"); abort(); }
    LargeObj *lo = (LargeObj *)raw;
    lo->next = large_head;
    lo->map_bytes = map_bytes;
    large_head = lo;
    AroObjectHeader *h = (AroObjectHeader *)large_payload(lo);
    h->gc_size   = (uint32_t)payload_size;
    /* marked / old / dirty already 0 from mmap zero. */
    young_push(gc, h);
    young_bytes += ALIGN8(payload_size);
    return h;
}

static void
free_slot(ASTroGC *gc, AroObjectHeader *h)
{
    size_t total = ALIGN8(h->gc_size);
    int cls = size_class_for(total);
    if (cls >= 0) {
        HDR_SET_FREE(h); h->flags = 0;
        h->gc_size = 0;
        /* Clear all gen bits so slab_alloc invariant holds (free slot
         * has marked=old=dirty=0).  Caller skips redundant resets. */
        HDR_CLR_MARKED(h);
        HDR_CLR_OLD(h);
        HDR_CLR_DIRTY(h);
        /* Freelist holds slot pointers; link is at h + sizeof(header). */
        free_slot_link(h)->next = freelist[cls];
        freelist[cls] = (FreeSlot *)h;
    } else {
        // Large object: find + unlink + munmap.
        LargeObj **link = &large_head;
        while (*link) {
            LargeObj *lo = *link;
            if ((AroObjectHeader *)large_payload(lo) == h) {
                *link = lo->next;
                munmap(lo, lo->map_bytes);
                return;
            }
            link = &lo->next;
        }
        ASTRO_ASSERT(0 && "large_obj not found");
    }
}

// ---------------------------------------------------------------------------
// Alloc API
// ---------------------------------------------------------------------------

static void minor_gc(CTX *c);
static void major_gc(CTX *c);

// iter 45: cold-split.  Pull the actual collect dispatch out into a
// noinline cold helper so maybe_collect's hot body shrinks to 1 branch,
// helping aro_gc_alloc stay inliner-budget friendly for baruby_ary_new /
// baruby_str_new.
static void __attribute__((noinline, cold))
maybe_collect_cold(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    /* Trigger major when either: (a) tenured grew past major threshold,
     * or (b) external memory (= GMP buffer 等 libc-malloc'd backing) is
     * dominant.  external_bytes is checked here (= major trigger) rather
     * than in the young threshold check below — including it in young
     * trigger leads to livelock on workloads that allocate many short-lived
     * bignums (= matmul LCG): every alloc trips young threshold, minor
     * promotes the still-in-arg live bignum to tenured, and external_bytes
     * never drops because the dead-by-next-line bignum can't be finalized
     * until the next major.  Routing external pressure to major instead
     * gives the minor cycle room to actually reclaim young bignums. */
    if (old_alloc_since_major > old_major_threshold
        || gc->common.external_bytes > old_major_threshold) {
        major_gc(c);
        old_alloc_since_major = 0;
    } else {
        minor_gc(c);
    }
}

static inline void
maybe_collect(CTX *c, size_t add)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    if (__builtin_expect(!aro_gc_auto_disabled(c) && (aro_gc_stress_due(c)
                         || young_bytes + add > young_threshold
                         || gc->common.external_bytes > old_major_threshold), 0)) {
        maybe_collect_cold(c);
    }
}

void *
aro_gc_alloc_raw(CTX *c, size_t payload_size)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    maybe_collect(c, ALIGN8(payload_size));
    size_t slot_total = ALIGN8(payload_size);
    int cls = size_class_for(slot_total);
    AroObjectHeader *h = (cls >= 0) ? slab_alloc(gc, payload_size, cls)
                           : large_alloc(gc, payload_size);
    void *payload = (void *)h;
    ASTRO_ASSERT(((uintptr_t)payload & 7u) == 0);
    /* Zero post-head region for GC-scan safety (head is preserved). */
    memset((char *)payload + sizeof(AroObjectHeader), 0,
           ALIGN8(payload_size) - sizeof(AroObjectHeader));
    gc->common.stats.total_bytes += payload_size;
    gc->common.stats.total_objects++;
    gc->common.stats.heap_bytes  += payload_size;
    aro_gc_note_alloc(c, payload);
    return payload;
}

void *
aro_gc_alloc_byte_raw(CTX *c, size_t payload_size)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    maybe_collect(c, ALIGN8(payload_size));
    size_t slot_total = ALIGN8(payload_size);
    int cls = size_class_for(slot_total);
    AroObjectHeader *h = (cls >= 0) ? slab_alloc(gc, payload_size, cls)
                           : large_alloc(gc, payload_size);
    void *payload = (void *)h;
    ASTRO_ASSERT(((uintptr_t)payload & 7u) == 0);
    /* Byte payloads: skip post-head zero-fill (caller writes immediately). */
    gc->common.stats.total_bytes += payload_size;
    gc->common.stats.heap_bytes  += payload_size;
    return payload;
}

// ---------------------------------------------------------------------------
// Write barrier
// ---------------------------------------------------------------------------

/* iter 36 remset overflow guard.  Object-level dirty + push to explicit
 * array can grow unbounded under adversarial workloads (long-lived old
 * table with sparse writes to young rows).  Cap entries; when overflow,
 * dirty bits stay set in headers but we skip the push.  Minor GC detects
 * the overflow flag and heap-walks all pages for dirty olds (O(heap),
 * slower but bounded — never silently drops dirty entries). */
#define MAX_REMSET_ENTRIES (1u << 17)  /* 128 K entries = 1 MiB ptr array */
/* remset_overflow storage moved to ASTroGC.remset_overflow (aliased above). */

static void
remset_push(ASTroGC *gc, AroObjectHeader *h)
{
    if (remset_overflow) return;   /* bit already set; minor will heap-walk */
    if (remset_cnt >= MAX_REMSET_ENTRIES) {
        remset_overflow = true;
        return;
    }
    if (remset_cnt >= remset_capa) {
        remset_capa = remset_capa ? remset_capa * 2 : 256;
        if (remset_capa > MAX_REMSET_ENTRIES) remset_capa = MAX_REMSET_ENTRIES;
        remset_buf = (AroObjectHeader **)realloc(remset_buf, remset_capa * sizeof(AroObjectHeader *));
        if (!remset_buf) abort();
    }
    remset_buf[remset_cnt++] = h;
}

static void scan_outgoing(ASTroGC *gc, AroObjectHeader *h);  /* forward decl for visitor */

/* For N-survive minor remset scan: scan edges + decide whether to keep
 * DIRTY based on whether any target is still young.  Used by the heap-walk
 * fallback (= remset_overflow path). */
static void
remset_visit_minor_compact(ASTroGC *gc, AroObjectHeader *h)
{
    gc->scan_saw_young = false;
    scan_outgoing(gc, h);
    if (gc->scan_saw_young) {
        remset_push(gc, h);
    } else {
        HDR_CLR_DIRTY(h);
    }
}

/* Heap-walk fallback: enumerate dirty old objects across all pages + large
 * list.  Used when remset overflowed.  O(heap) but bounded. */
static void
remset_heap_walk(ASTroGC *gc, void (*visit)(ASTroGC *, AroObjectHeader *))
{
    for (int cls = 0; cls < NUM_SIZE_CLASSES; cls++) {
        size_t sb = size_class_bytes[cls];
        size_t n_slots = (PAGE_SIZE - PAGE_HDR_BYTES) / sb;
        for (Page *p = page_head[cls]; p; p = p->next) {
            char *slot = (char *)p + PAGE_HDR_BYTES;
            for (size_t i = 0; i < n_slots; i++, slot += sb) {
                AroObjectHeader *h = (AroObjectHeader *)slot;
                if (HDR_IS_FREE(h)) continue;
                if (HDR_OLD(h) && HDR_DIRTY(h)) visit(gc, h);
            }
        }
    }
    for (LargeObj *lo = large_head; lo; lo = lo->next) {
        AroObjectHeader *h = (AroObjectHeader *)large_payload(lo);
        if (HDR_OLD(h) && HDR_DIRTY(h)) visit(gc, h);
    }
}

/* aro_gc_remember — WB body.  Caller (gc.h `aro_gc_store` inline fast path)
 * already verified holder is non-NULL, old, and not yet dirty.  Mark the
 * holder DIRTY and push to remset so the next minor GC scans its
 * outgoing edges for young → old references.  Cold + noinline keeps the
 * fast path tight (= just bit test + branch). */
void __attribute__((noinline, cold))
aro_gc_remember(CTX *c, AroObjectHeader *h)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    HDR_SET_DIRTY(h);
    remset_push(gc, h);
}

// ---------------------------------------------------------------------------
// Mark phase
// ---------------------------------------------------------------------------

static void
gray_push(ASTroGC *gc, AroObjectHeader *h)
{
    if (gray_cnt >= gray_capa) {
        gray_capa = gray_capa ? gray_capa * 2 : 256;
        gray_buf = (AroObjectHeader **)realloc(gray_buf, gray_capa * sizeof(AroObjectHeader *));
        if (!gray_buf) abort();
    }
    gray_buf[gray_cnt++] = h;
}

static void
mark_value(ASTroGC *gc, ARO_VALUE v)
{
    if (!AROH_IS_GC_OBJECT(v)) return;
    AroObjectHeader *h = (AroObjectHeader *)v;
    /* Defensive: never promote a freed slot. */
    if (HDR_IS_FREE(h)) return;
    // Minor: don't traverse already-old objects via root scan; the
    // remset is responsible for those.  Major: mark everything.
    if (in_minor && HDR_OLD(h)) return;
    /* In minor, target is young (= !OLD).  Flag the holder's scan so the
     * caller (remset_visit_minor) can decide whether to keep DIRTY.
     * Over-approximates: targets with age == PROMOTE_AGE will promote
     * this minor, but we still flag them.  Self-heals next minor when
     * the target's OLD bit makes the next flag check return false. */
    if (in_minor) gc->scan_saw_young = true;
    if (HDR_MARKED(h)) return;
    HDR_SET_MARKED(h);
    gray_push(gc, h);
}

static void
mark_edge(void *ctx, void **slot)
{
    mark_value((ASTroGC *)ctx, (ARO_VALUE)*slot);
}

/* Edge visitor for promoted post-scan: detects if any outgoing ref is to
 * a non-OLD (= still-young) target.  Does NOT mark — by this phase mark
 * is already done.  Used by promoted_wb_scan to add newly-promoted objs
 * to remset (= GC-internal WB for N-survive promotion). */
static void
check_edge_for_young(void *ctx, void **slot)
{
    ASTroGC *gc = (ASTroGC *)ctx;
    ARO_VALUE v = (ARO_VALUE)*slot;
    if (AROH_IS_GC_OBJECT(v)) {
        const AroObjectHeader *h = (const AroObjectHeader *)v;
        if (!HDR_OLD(h) && !HDR_IS_FREE(h)) gc->scan_saw_young = true;
    }
}

static void
scan_outgoing(ASTroGC *gc, AroObjectHeader *h)
{
    AROH_SCAN_EDGES((void *)h, h->gc_size, gc, mark_edge);
}

static void
process_gray(ASTroGC *gc)
{
    while (gray_cnt > 0) {
        AroObjectHeader *h = gray_buf[--gray_cnt];
        scan_outgoing(gc, h);
    }
}

// ---------------------------------------------------------------------------
// Sweep / promote
// ---------------------------------------------------------------------------

// Minor sweep: walk young list with N-survive promotion.
//   marked && age <  PROMOTE_AGE: age++, stay young (= rebuild list).
//   marked && age >= PROMOTE_AGE: promote (= set OLD, push to promoted_buf).
//   unmarked                   : free.
// Promoted objs go through a post-sweep WB scan (= promoted_post_scan)
// which checks if any outgoing ref is still young and SETs DIRTY +
// remset_push if so.
static void
sweep_young_minor(ASTroGC *gc)
{
    young_bytes = 0;
    size_t write = 0;
    for (size_t i = 0; i < young_objs_cnt; i++) {
        AroObjectHeader *h = young_objs[i];
        if (HDR_MARKED(h)) {
            HDR_CLR_MARKED(h);
            uint16_t age = HDR_GET_AGE(h);
            if (age >= PROMOTE_AGE) {
                HDR_SET_OLD(h);
                HDR_SET_AGE(h, 0);
                old_bytes += h->gc_size;
                old_alloc_since_major += ALIGN8(h->gc_size);
                promoted_push(gc, h);
            } else {
                HDR_SET_AGE(h, age + 1);
                young_objs[write++] = h;
                young_bytes += ALIGN8(h->gc_size);
            }
        } else {
            gc->common.stats.heap_bytes -= h->gc_size;
            free_slot(gc, h);
        }
    }
    young_objs_cnt = write;
}

// Major sweep: all marked young → promote (= age reset).  Keep MARKED set
// on promoted so subsequent sweep_old_pages doesn't see them as
// unmarked-old and free them.
static void
sweep_young_major(ASTroGC *gc)
{
    young_bytes = 0;
    for (size_t i = 0; i < young_objs_cnt; i++) {
        AroObjectHeader *h = young_objs[i];
        if (HDR_MARKED(h)) {
            /* Keep MARKED; cleared by sweep_old_pages.  Promote regardless
             * of age — major already paid the full traversal. */
            HDR_SET_OLD(h);
            HDR_SET_AGE(h, 0);
            old_bytes += h->gc_size;
            old_alloc_since_major += ALIGN8(h->gc_size);
        } else {
            gc->common.stats.heap_bytes -= h->gc_size;
            free_slot(gc, h);
        }
    }
    young_objs_cnt = 0;
}

// Major: walk slab pages + large objects, free unmarked OLD slots.
// Young slots have already been handled by sweep_young.
static void
sweep_old_pages(ASTroGC *gc)
{
    for (int cls = 0; cls < NUM_SIZE_CLASSES; cls++) {
        size_t sb = size_class_bytes[cls];
        size_t n_slots = (PAGE_SIZE - PAGE_HDR_BYTES) / sb;
        for (Page *p = page_head[cls]; p; p = p->next) {
            char *slot = (char *)p + PAGE_HDR_BYTES;
            for (size_t i = 0; i < n_slots; i++, slot += sb) {
                AroObjectHeader *h = (AroObjectHeader *)slot;
                if (HDR_IS_FREE(h)) continue;
                if (!HDR_OLD(h)) continue;
                if (HDR_MARKED(h)) {
                    HDR_CLR_MARKED(h);
                    HDR_CLR_DIRTY(h);
                } else {
                    old_bytes -= h->gc_size;
                    gc->common.stats.heap_bytes -= h->gc_size;
                    free_slot(gc, h);
                }
            }
        }
    }
    LargeObj **link = &large_head;
    while (*link) {
        LargeObj *lo = *link;
        AroObjectHeader *h = (AroObjectHeader *)large_payload(lo);
        if (!HDR_OLD(h)) { link = &lo->next; continue; }
        if (HDR_MARKED(h)) {
            HDR_CLR_MARKED(h);
            HDR_CLR_DIRTY(h);
            link = &lo->next;
        } else {
            *link = lo->next;
            old_bytes -= h->gc_size;
            gc->common.stats.heap_bytes -= h->gc_size;
            munmap(lo, lo->map_bytes);
        }
    }
}

// ---------------------------------------------------------------------------
// Collection drivers
// ---------------------------------------------------------------------------

static void
minor_gc(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    struct timespec t0 = aro_gc_time_begin(c);
    in_minor = true;

    struct timespec tmark = aro_gc_phase_begin();
    AROH_VISIT_ROOTS(c, gc, mark_edge);
    /* scan_saw_young pollution from root scan is harmless — we only consume
     * the flag during remset entry scans (= reset before each entry). */

    /* Remset compaction: for each entry, scan edges + decide based on
     * scan_saw_young whether to keep the entry.  N-survive can leave
     * persistent tenured→young edges (= existing remset entries with young
     * children that stay young), so we keep entries whose children stayed
     * young.  scan_outgoing here is the same mark scan (= marks young
     * children + sets scan_saw_young as a side effect). */
    if (remset_overflow) {
        remset_cnt = 0;
        remset_overflow = false;   /* before the walk: remset_push drops everything while it is set */
        remset_heap_walk(gc, remset_visit_minor_compact);
    } else {
        size_t orig_cnt = remset_cnt;
        size_t write = 0;
        for (size_t i = 0; i < orig_cnt; i++) {
            AroObjectHeader *h = remset_buf[i];
            if (!HDR_DIRTY(h)) continue;
            gc->scan_saw_young = false;
            scan_outgoing(gc, h);
            if (gc->scan_saw_young) {
                remset_buf[write++] = h;
            } else {
                HDR_CLR_DIRTY(h);
            }
        }
        remset_cnt = write;
    }
    /* Drain gray AFTER all remset entries are scanned (= so scan_saw_young
     * tracking is per-entry, not polluted by transitive marking). */
    process_gray(gc);
    aro_gc_phase_end(tmark, &gc->common.stats.mark_seconds);

    /* Finalize pass: before sweep_young.  in_minor=true so the check
     * treats already-promoted (HDR_OLD) entries as live without
     * requiring HDR_MARKED. */
    aro_gc_ephemeron_fixpoint(c);
    aro_gc_finalize_walk(c);

    struct timespec tsweep = aro_gc_phase_begin();
    sweep_young_minor(gc);
    /* Promoted-this-minor post-scan: each promoted obj may have outgoing
     * refs to objs that stayed young (= tenured→young edge created by the
     * GC itself, not by user write).  Standard WB does not fire for these,
     * so scan the edges now and SET_DIRTY + remset_push for any with such
     * refs.  This is the N-survive analog of copy_gen's promote-time
     * remset_push. */
    for (size_t i = 0; i < promoted_cnt; i++) {
        AroObjectHeader *h = promoted_buf[i];
        gc->scan_saw_young = false;
        AROH_SCAN_EDGES((void *)h, h->gc_size, gc, check_edge_for_young);
        if (gc->scan_saw_young) {
            HDR_SET_DIRTY(h);
            remset_push(gc, h);
        }
    }
    promoted_cnt = 0;
    aro_gc_phase_end(tsweep, &gc->common.stats.reclaim_seconds);

    gc->common.stats.gc_count++;
    gc->common.stats.minor_count++;
    in_minor = false;
    aro_gc_time_end(c, t0);
}

static void
major_gc(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    struct timespec t0 = aro_gc_time_begin(c);
    in_minor = false;
    remset_cnt = 0;

    struct timespec tmark = aro_gc_phase_begin();
    AROH_VISIT_ROOTS(c, gc, mark_edge);
    process_gray(gc);
    aro_gc_phase_end(tmark, &gc->common.stats.mark_seconds);

    /* Finalize pass: in major, in_minor=false so the check uses
     * HDR_MARKED only (= old-but-unreachable now reports dead, correctly). */
    aro_gc_ephemeron_fixpoint(c);
    aro_gc_finalize_walk(c);

    // In major, keep marked=true on promoted young objects so the
    // subsequent sweep_old_pages doesn't free them as unmarked-old.
    struct timespec tsweep = aro_gc_phase_begin();
    sweep_young_major(gc);
    sweep_old_pages(gc);
    /* Major resets all young to old; promoted_buf is a minor-only artifact,
     * but discard any stale entry here for safety. */
    promoted_cnt = 0;
    aro_gc_phase_end(tsweep, &gc->common.stats.reclaim_seconds);

    if (!gc->common.stress) {
        size_t next = old_bytes * 2;
        old_major_threshold = next < MAJOR_THRESHOLD_MIN ? MAJOR_THRESHOLD_MIN : next;
    }
    old_alloc_since_major = 0;

    gc->common.stats.gc_count++;
    gc->common.stats.major_count++;
    aro_gc_time_end(c, t0);
}

void
aro_gc_collect(CTX *c)
{
    major_gc(c);
}

/* Liveness for finalizable entry post mark-phase:
 *   minor: OLD object → conservatively live (not collected in minor),
 *          young object → MARKED means live (will be promoted by sweep_young).
 *   major: MARKED means live (both young and old).
 * Non-moving backend: payload pointer is stable, return as-is. */
void *
aro_gc_finalize_check(CTX *c, void *payload)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    AroObjectHeader *h = (AroObjectHeader *)payload;
    if (in_minor) {
        if (HDR_OLD(h))    return payload;
        if (HDR_MARKED(h)) return payload;
        return NULL;
    }
    /* major */
    return HDR_MARKED(h) ? payload : NULL;
}

void
aro_gc_fini(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    if (!gc) return;
    aro_gc_finalize_fini(c);
    for (int cls = 0; cls < NUM_SIZE_CLASSES; cls++) {
        Page *p = page_head[cls];
        while (p) {
            Page *next = p->next;
            munmap(p, PAGE_SIZE);
            p = next;
        }
    }
    aro_gc_free_large_chain_mmap(large_head);
    free(young_objs);
    free(gray_buf);
    free(remset_buf);
    free(promoted_buf);
    free(gc);
    c->astro_gc = NULL;
}


size_t
aro_gc_size_of(void *p)
{
    AroObjectHeader *h = (AroObjectHeader *)p;
    return h->gc_size;
}

/* In-place realloc for large objs via mremap.  Template-driven via
 * gc_inplace_mremap.h — see that header's docstring. */
#define ARO_GC_INPLACE_THRESHOLD(n)      (size_class_for(ALIGN8(n)) >= 0)
#define ARO_GC_INPLACE_PAGE_SIZE         PAGE_SIZE
#define ARO_GC_INPLACE_MREMAP_FLAGS      0
#define ARO_GC_INPLACE_BYTES_ACCT(d)     (young_bytes += (d))
#undef large_head
#include "gc_inplace_mremap.h"
#define large_head (gc->large_head)

/* Nothing moves here: an ordinary byte payload is already pinned. */
void *
aro_gc_alloc_byte_pinned_raw(CTX *c, size_t payload_size)
{
    return aro_gc_alloc_byte_raw(c, payload_size);
}

bool
aro_gc_pinned_p(const void *payload)
{
    (void)payload;
    return true;
}

/* Every slot not on a freelist, then the large objects (garbage since the last collection included). */
bool
aro_gc_each_object(CTX *c, void (*visit)(void *arg, void *payload), void *arg)
{
    ASTroGC *const gc = ARO_GC_INSTANCE(c);
    for (int k = 0; k < NUM_SIZE_CLASSES; k++) {
        const size_t sb = size_class_bytes[k], n = (PAGE_SIZE - PAGE_HDR_BYTES) / sb;
        for (Page *p = page_head[k]; p != NULL; p = p->next)
            for (size_t i = 0; i < n; i++) {
                AroObjectHeader *const h = (AroObjectHeader *)((char *)p + PAGE_HDR_BYTES + i * sb);
                if (!HDR_IS_FREE(h)) visit(arg, h);
            }
    }
    for (LargeObj *lo = large_head; lo != NULL; lo = lo->next) visit(arg, large_payload(lo));
    return true;
}

bool
aro_gc_reached_p(CTX *c, const void *payload)
{
    return aro_gc_finalize_check(c, (void *)(uintptr_t)payload) != NULL;
}

void
aro_gc_ephemeron_mark(CTX *c, void *payload)
{
    ASTroGC *const gc = ARO_GC_INSTANCE(c);
    void *tmp = payload;
    mark_edge(gc, &tmp);
    process_gray(gc);
}
