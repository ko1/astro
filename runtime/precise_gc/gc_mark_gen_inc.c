// gc_mark_gen_inc.c — backend #4: gc_mark_gen + incremental major marking.
//
// Same slab/page heap as gc_mark_gen.c (9 size classes, 16 KiB pages,
// large-obj path).  Minor GC unchanged (STW).  Major splits into:
//
//   - inc_start_major: mark roots gray, set inc_marking=true.
//   - inc_step (called by mutator-side allocator): drain a fixed budget
//     of gray items.  Spreads mark over many tiny pauses.
//   - inc_finish_sweep: STW sweep when gray drains.
//
// SATB barrier: while inc_marking is active, WB records the OLD value
// being overwritten so a pointer reachable at cycle start stays
// reachable for the cycle.
//
// NB: INC_WORK_PER_ALLOC=SIZE_MAX makes the mark phase effectively STW
// (drains in one alloc tick).  True incremental needs ARO_VALUE stack WB
// too; without that the infrastructure stays but pauses are still long.
// The split into start/finish still gives 2-segment pause measurement
// (mark phase vs sweep phase), reducing max_pause_ms vs mark_gen even
// without real interleaving.

#define _GNU_SOURCE      /* mremap (no MAYMOVE); must precede stdio.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "context.h"
#include "astro_debug.h"
#include "gc.h"

/* iter 75 Step C: framework GCHeader 廃止、 AroObjectHeader が payload
 * offset 0。 backend は gc_flags の bit を使う。 */

#define HDR_MARKED_BIT   (uint16_t)0x0001u
#define HDR_OLD_BIT      (uint16_t)0x0002u
#define HDR_DIRTY_BIT    (uint16_t)0x0004u
#define HDR_FREE_BIT     (uint16_t)0x0008u
#define HDR_AGE_SHIFT    4
#define HDR_AGE_MASK     ((uint16_t)0x0030u)
#define PROMOTE_AGE      3u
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
#define HDR_SET_FREE(h)    ((h)->gc_flags |= HDR_FREE_BIT)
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
    struct AroObjectHeader **young_objs;
    size_t            young_objs_cnt;
    size_t            young_objs_capa;
    size_t young_bytes;
    size_t old_bytes;
    size_t young_threshold;
    size_t old_alloc_since_major;
    size_t old_major_threshold;
    CTX  *ctx;
    bool  in_minor;
    bool  inc_marking;
    struct AroObjectHeader **gray_buf;
    size_t            gray_cnt;
    size_t            gray_capa;
    struct AroObjectHeader **remset_buf;
    size_t            remset_cnt;
    size_t            remset_capa;
    bool              remset_overflow;
    /* N-survive support — see gc_mark_gen.c for design notes. */
    struct AroObjectHeader **promoted_buf;
    size_t            promoted_cnt;
    size_t            promoted_capa;
    bool              scan_saw_young;
} ASTroGC;

/* Field aliases — expand to `gc->field`; every helper has `ASTroGC *gc`
 * in scope (no module-static).  See gc_mark_gen.c for the pattern. */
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
#define inc_marking           (gc->inc_marking)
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

const char *aro_gc_backend_name = "mark_gen_inc";

// Incremental mark state.  See header comment.
static const size_t INC_WORK_PER_ALLOC = (size_t)-1;

static void inc_start_major(CTX *c);
static void inc_step(ASTroGC *gc, size_t budget);
static void inc_finish_sweep(CTX *c);
static void gray_push(ASTroGC *gc, AroObjectHeader *h);
static void mark_value(ASTroGC *gc, ARO_VALUE v);
static void scan_outgoing(ASTroGC *gc, AroObjectHeader *h);
static void mark_value_satb(ASTroGC *gc, ARO_VALUE v);

void
aro_gc_init(CTX *c)
{
    ASTroGC *gc = (ASTroGC *)calloc(1, sizeof(ASTroGC));
    if (!gc) { perror("calloc ASTroGC"); abort(); }
    c->astro_gc = gc;
    gc_ctx = c;
    young_threshold     = 16u * 1024u * 1024u;
    old_major_threshold = MAJOR_THRESHOLD_MIN;
    if (aro_gc_stress_init(c, "mark_gen_inc") && gc->common.stress_interval <= 1) young_threshold = 0;   /* every allocation: every collection a full one */
}

// ---------------------------------------------------------------------------
// Slab management — identical to gc_mark_gen.c
// ---------------------------------------------------------------------------

static int
size_class_for(size_t slot_total)
{
    for (int i = 0; i < NUM_SIZE_CLASSES; i++) {
        if (slot_total <= size_class_bytes[i]) return i;
    }
    return -1;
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
        /* Freelist holds SLOT POINTERS; link is overlaid at h + sizeof(header). */
        free_slot_link(h)->next = freelist[class_idx];
        freelist[class_idx] = (FreeSlot *)h;
        slot -= sb;
    }
}

static AroObjectHeader *slab_alloc(ASTroGC *gc, size_t payload_size, int class_idx)
{
    if (!freelist[class_idx]) new_page(gc, class_idx);
    FreeSlot *fs = freelist[class_idx];
    AroObjectHeader * const h = (AroObjectHeader *)fs;   /* slot start */
    freelist[class_idx] = free_slot_link(h)->next;        /* link lives at h + sizeof(header) */
    h->flags    = 0;     /* sample sets later */
    h->gc_flags = 0;     /* clear FREE bit + all gen bits */
    h->gc_size  = (uint32_t)payload_size;
    young_push(gc, h);
    young_bytes += ALIGN8(payload_size);
    return h;
}

static AroObjectHeader *large_alloc(ASTroGC *gc, size_t payload_size)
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
    h->flags    = 0;
    h->gc_flags = 0;
    h->gc_size  = (uint32_t)payload_size;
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
        /* Clear all gen bits so slab_alloc invariant holds. */
        HDR_CLR_MARKED(h);
        HDR_CLR_OLD(h);
        HDR_CLR_DIRTY(h);
        /* Freelist holds slot pointers; link is at h + sizeof(header). */
        free_slot_link(h)->next = freelist[cls];
        freelist[cls] = (FreeSlot *)h;
    } else {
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
// Alloc API + incremental tick
// ---------------------------------------------------------------------------

static void minor_gc(CTX *c);

// iter 45: cold-split — pull threshold-triggered collect out of inline
// path.  inc_marking step stays inline since it runs every alloc when
// active.
static void __attribute__((noinline, cold))
maybe_collect_cold(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    /* external_bytes drives major (= full finalize releases libc-backed
     * buffers), not minor — see gc_mark_gen.c for the matmul livelock
     * rationale. */
    if (!inc_marking
        && (old_alloc_since_major > old_major_threshold
            || gc->common.external_bytes > old_major_threshold)) {
        inc_start_major(c);
        old_alloc_since_major = 0;
    } else {
        minor_gc(c);
    }
}

static inline void
maybe_collect(CTX *c, size_t add)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    if (inc_marking) {
        inc_step(gc, INC_WORK_PER_ALLOC);
        if (!inc_marking) {
            inc_finish_sweep(c);
        }
    }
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
    /* Zero post-head region only (head was init'd by slab/large_alloc). */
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
    /* Byte payloads skip post-head zero-fill. */
    gc->common.stats.total_bytes += payload_size;
    gc->common.stats.heap_bytes  += payload_size;
    return payload;
}

// ---------------------------------------------------------------------------
// Write barrier with SATB during inc_marking
// ---------------------------------------------------------------------------

/* iter 36 remset overflow guard — see gc_mark_gen.c for rationale.
 * Storage: ASTroGC.remset_overflow (aliased above). */
#define MAX_REMSET_ENTRIES (1u << 17)

static void
remset_push(ASTroGC *gc, AroObjectHeader *h)
{
    if (remset_overflow) return;
    if (remset_cnt >= MAX_REMSET_ENTRIES) { remset_overflow = true; return; }
    if (remset_cnt >= remset_capa) {
        remset_capa = remset_capa ? remset_capa * 2 : 256;
        if (remset_capa > MAX_REMSET_ENTRIES) remset_capa = MAX_REMSET_ENTRIES;
        remset_buf = (AroObjectHeader **)realloc(remset_buf, remset_capa * sizeof(AroObjectHeader *));
        if (!remset_buf) abort();
    }
    remset_buf[remset_cnt++] = h;
}

static void scan_outgoing(ASTroGC *gc, AroObjectHeader *h);

/* N-survive: remset compaction visitor for heap-walk fallback.  Scans
 * edges + decides keep/drop based on scan_saw_young. */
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

void
aro_gc_store(CTX *c, void *holder, ARO_VALUE *slot, ARO_VALUE v)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    if (inc_marking) {
        ARO_VALUE old = *slot;
        if (AROH_IS_GC_OBJECT(old)) mark_value_satb(gc, old);
    }
    *slot = v;
    if (holder == NULL) return;
    AroObjectHeader *hh = (AroObjectHeader *)holder;
    if (HDR_OLD(hh) && !HDR_DIRTY(hh)) {
        HDR_SET_DIRTY(hh);
        remset_push(gc, hh);
    }
}

void
aro_gc_store_bulk(CTX *c, void *holder, ARO_VALUE *dst, const ARO_VALUE *src, size_t n)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    if (inc_marking) {
        for (size_t i = 0; i < n; i++) {
            ARO_VALUE old = dst[i];
            if (AROH_IS_GC_OBJECT(old)) mark_value_satb(gc, old);
        }
    }
    if (n) memcpy(dst, src, n * sizeof(ARO_VALUE));
    if (holder == NULL) return;
    AroObjectHeader *hh = (AroObjectHeader *)holder;
    if (HDR_OLD(hh) && !HDR_DIRTY(hh)) {
        HDR_SET_DIRTY(hh);
        remset_push(gc, hh);
    }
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
    if (HDR_IS_FREE(h)) return;   /* defensive: stale sp slot to freed obj */
    if (in_minor && HDR_OLD(h)) return;
    /* In minor, reaching here means target is young.  Flag the holder's
     * scan so the caller (remset compaction) can keep DIRTY appropriately. */
    if (in_minor) gc->scan_saw_young = true;
    if (HDR_MARKED(h)) return;
    HDR_SET_MARKED(h);
    gray_push(gc, h);
}

// SATB barrier: mark v regardless of minor/major filter.  inc_marking
// only fires during major-style passes, so no in_minor guard needed.
static void
mark_value_satb(ASTroGC *gc, ARO_VALUE v)
{
    if (!AROH_IS_GC_OBJECT(v)) return;
    AroObjectHeader *h = (AroObjectHeader *)v;
    if (HDR_MARKED(h)) return;
    HDR_SET_MARKED(h);
    gray_push(gc, h);
}

/* edge_visit callback for AROH_SCAN_EDGES.  `ctx` is `ASTroGC *gc`. */
static void
mark_edge(void *ctx, void **slot)
{
    ASTroGC *gc = (ASTroGC *)ctx;
    mark_value(gc, (ARO_VALUE)*slot);
}

/* Post-sweep check for promoted obj's outgoing refs — flag if any target
 * is still young (= !OLD). */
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
    if (1) {
        AROH_SCAN_EDGES((void *)h, h->gc_size, gc, mark_edge);
    }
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
// Sweep
// ---------------------------------------------------------------------------

/* Minor sweep with N-survive (= age-based promote).  See gc_mark_gen.c. */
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

/* Major sweep: promote all marked young regardless of age. */
static void
sweep_young_major(ASTroGC *gc, bool clear_marked)
{
    young_bytes = 0;
    for (size_t i = 0; i < young_objs_cnt; i++) {
        AroObjectHeader *h = young_objs[i];
        if (HDR_MARKED(h)) {
            if (clear_marked) HDR_CLR_MARKED(h);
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

    /* Remset compaction (= N-survive): see gc_mark_gen.c for design notes. */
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
    process_gray(gc);
    aro_gc_phase_end(tmark, &gc->common.stats.mark_seconds);

    /* Finalize pass — see gc_mark_gen.c for the rationale.  Non-moving,
     * so payload pointer stays valid across promotion. */
    aro_gc_ephemeron_fixpoint(c);
    aro_gc_finalize_walk(c);

    struct timespec tsweep = aro_gc_phase_begin();
    sweep_young_minor(gc);
    /* Promoted post-scan: GC-internal WB for N-survive (see gc_copy_gen.c). */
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
inc_start_major(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    struct timespec t0 = aro_gc_time_begin(c);
    in_minor = false;
    inc_marking = true;
    remset_cnt = 0;
    struct timespec tmark = aro_gc_phase_begin();
    AROH_VISIT_ROOTS(c, gc, mark_edge);
    aro_gc_phase_end(tmark, &gc->common.stats.mark_seconds);
    aro_gc_time_end(c, t0);
}

static void
inc_step(ASTroGC *gc, size_t budget)
{
    /* iter 35 fairness fix: inc_step is the *bulk of marking work* on the
     * allocator path.  Without timing it, gc_seconds and max_pause_ms
     * underreport the collector cost — comparing mark_gen_inc to mark_gen
     * on those numbers is misleading.  Counted under aro_gc_time_begin so
     * it accumulates into total_seconds, and under mark_seconds so the
     * phase split is honest. */
    struct timespec t0 = aro_gc_time_begin(gc->ctx);
    struct timespec tmark = aro_gc_phase_begin();
    while (gray_cnt > 0 && budget > 0) {
        AroObjectHeader *h = gray_buf[--gray_cnt];
        scan_outgoing(gc, h);
        budget--;
    }
    if (gray_cnt == 0) inc_marking = false;
    aro_gc_phase_end(tmark, &gc->common.stats.mark_seconds);
    aro_gc_time_end(gc->ctx, t0);
}

static void
inc_finish_sweep(CTX *c)
{
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    struct timespec t0 = aro_gc_time_begin(c);
    // Re-scan roots before sweeping.  Objects allocated during the
    // inc_marking window may have been stored into sample-side roots
    // by the mutator without going through any write barrier (we
    // only have heap-to-heap WB, not root WB).  Without this re-scan
    // they would be unmarked-young and freed by sweep_young.
    struct timespec tmark = aro_gc_phase_begin();
    AROH_VISIT_ROOTS(c, gc, mark_edge);
    process_gray(gc);
    aro_gc_phase_end(tmark, &gc->common.stats.mark_seconds);

    /* Finalize pass — major. */
    aro_gc_ephemeron_fixpoint(c);
    aro_gc_finalize_walk(c);

    struct timespec tsweep = aro_gc_phase_begin();
    sweep_young_major(gc, /*clear_marked=*/false);
    sweep_old_pages(gc);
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
    ASTroGC *gc = ARO_GC_INSTANCE(c);
    // External full GC: STW major (skip incremental dance).
    struct timespec t0 = aro_gc_time_begin(c);
    in_minor = false;
    inc_marking = false;
    remset_cnt = 0;
    AROH_VISIT_ROOTS(c, gc, mark_edge);
    process_gray(gc);
    /* Finalize pass — STW major. */
    aro_gc_ephemeron_fixpoint(c);
    aro_gc_finalize_walk(c);
    sweep_young_major(gc, /*clear_marked=*/false);
    sweep_old_pages(gc);
    promoted_cnt = 0;
    if (!gc->common.stress) {
        size_t next = old_bytes * 2;
        old_major_threshold = next < MAJOR_THRESHOLD_MIN ? MAJOR_THRESHOLD_MIN : next;
    }
    old_alloc_since_major = 0;
    gc->common.stats.gc_count++;
    gc->common.stats.major_count++;
    aro_gc_time_end(c, t0);
}


/* Same generational liveness as gc_mark_gen.c.  Note: during incremental
 * marking the inc_marking flag is true but the gray queue has not yet
 * been drained, so HDR_MARKED might be incomplete.  finalize_walk is only
 * called from inc_finish_sweep / aro_gc_collect (= post-drain) or
 * minor_gc, never from inc_step, so by the time we get here marking is
 * complete for the cycle. */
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
