// gc_none.c — backend #1: no garbage collection.
//
// Every alloc goes through libc malloc.  Memory is never reclaimed; the
// process leaks until exit.  Useful as a baseline that strips out all
// GC bookkeeping cost — anything slower than this is GC overhead.
//
// The realloc path uses libc realloc directly.  No write barrier.  No
// stress mode (there's nothing to stress).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "context.h"
#include "astro_debug.h"
#include "gc.h"

/* iter 75 Step C: AroObjectHeader at payload offset 0.  gc_none has
 * no scan / walk so head fields are sample-only (flags) plus gc_size
 * (preserved for symmetry with other backends). */

/* ASTroGC: process-scope GC instance.  gc_none has no backend-specific
 * state — only the common header (stats / stress / timer) is needed. */
typedef struct ASTroGC {
    AroGcCommonState common;
    void  **objs;          /* every payload handed out, for aro_gc_each_object */
    size_t  objs_n, objs_capa;
} ASTroGC;

static void
objs_push(ASTroGC *gc, void *p)
{
    if (gc->objs_n == gc->objs_capa) {
        gc->objs_capa = gc->objs_capa ? gc->objs_capa * 2 : 1024;
        gc->objs = realloc(gc->objs, gc->objs_capa * sizeof *gc->objs);
        if (!gc->objs) { fprintf(stderr, "aro_gc=none: OOM\n"); abort(); }
    }
    gc->objs[gc->objs_n++] = p;
}

const char *aro_gc_backend_name = "none";

void
aro_gc_init(CTX *c)
{
    ASTroGC *gc = (ASTroGC *)calloc(1, sizeof(ASTroGC));
    if (!gc) { perror("calloc ASTroGC"); abort(); }
    c->astro_gc = gc;
    if (getenv("BARUBY_GC_STRESS")) {
        if (getenv("ARO_GC_QUIET") == NULL)   /* opt-in silence: a spec may compare a child's stderr */
            fprintf(stderr, "[aro_gc=none] STRESS mode requested but "
                        "ignored — no collector to stress\n");
    }
    if (getenv("BARUBY_GC_PURGE")) ARO_GC_COMMON(c)->purge = true;
    /* ObjectSpace.trace_object_allocations turns `stress` on to see every allocation: nothing collects here anyway */
}

void *
aro_gc_alloc_raw(CTX *c, size_t payload_size)
{
    void *p = calloc(1, payload_size ? payload_size : 1);
    if (!p) { fprintf(stderr, "aro_gc=none: OOM\n"); abort(); }
    ((AroObjectHeader *)p)->gc_size = (uint32_t)payload_size;
    ARO_GC_COMMON(c)->stats.total_bytes += payload_size;
    ARO_GC_COMMON(c)->stats.total_objects++;
    ARO_GC_COMMON(c)->stats.heap_bytes  += payload_size;
    objs_push(ARO_GC_INSTANCE(c), p);
    aro_gc_note_alloc(c, p);
    return p;
}

void *
aro_gc_alloc_byte_raw(CTX *c, size_t payload_size)
{
    void *p = malloc(payload_size ? payload_size : 1);
    if (!p) { fprintf(stderr, "aro_gc=none: OOM\n"); abort(); }
    /* malloc doesn't zero — but we need a valid head.gc_size.  Sample
     * writes head.flags immediately after return. */
    AroObjectHeader *h = (AroObjectHeader *)p;
    h->flags    = 0;
    h->gc_flags = 0;
    h->gc_size  = (uint32_t)payload_size;
    ARO_GC_COMMON(c)->stats.total_bytes += payload_size;
    ARO_GC_COMMON(c)->stats.heap_bytes  += payload_size;
    objs_push(ARO_GC_INSTANCE(c), p);
    return p;
}

/* iter 76: sample-side realloc helper uses our in-place hook for the
 * happy path.  gc_none has no compaction / scan, so libc realloc is
 * always sufficient (and cheap).  Returning a non-NULL result here
 * short-circuits the sample's alloc+memcpy fallback. */
void *
aro_gc_realloc_in_place(CTX *c, void *old, size_t new_size)
{
    void *p = realloc(old, new_size ? new_size : 1);
    if (!p) { fprintf(stderr, "aro_gc=none: OOM\n"); abort(); }
    ((AroObjectHeader *)p)->gc_size = (uint32_t)new_size;
    if (p != old) {   /* a grown buffer is usually a recent one: search from the end */
        ASTroGC *const gc = ARO_GC_INSTANCE(c);
        for (size_t i = gc->objs_n; i-- > 0; ) if (gc->objs[i] == old) { gc->objs[i] = p; break; }
    }
    ARO_GC_COMMON(c)->stats.total_bytes += new_size;
    return p;
}

/* sample's realloc helper reads payload size via this accessor.  In the
 * gc_none path it's never actually called (in_place wins first), but
 * provided so linking succeeds. */
size_t
aro_gc_size_of(void *payload)
{
    return ((AroObjectHeader *)payload)->gc_size;
}

void
aro_gc_collect(CTX *c)
{
    ARO_GC_COMMON(c)->stats.gc_count++;   /* a collection that reclaims nothing (GC.count still counts GC.start) */
}

/* gc_none never reclaims, so every registered payload is conservatively
 * "alive forever" — return payload itself.  finalize_walk is never
 * actually called (aro_gc_collect is a no-op), but we provide the symbol
 * so the framework links cleanly. */
void *
aro_gc_finalize_check(CTX *c, void *payload)
{
    (void)c;
    return payload;
}

/* gc_none never reclaims; on fini we deliberately do NOT free the
 * objects we handed out — they're leaked-by-design (= libc-malloc
 * lifetime).  But the ASTroGC instance itself we release. */
void
aro_gc_fini(CTX *c)
{
    if (!c->astro_gc) return;
    aro_gc_finalize_fini(c);
    free(ARO_GC_INSTANCE(c)->objs);
    free(c->astro_gc);
    c->astro_gc = NULL;
}

/* Nothing moves: malloc'd bytes are pinned (until aro_gc_realloc_in_place grows them, as a moving string would). */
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

bool
aro_gc_each_object(CTX *c, void (*visit)(void *arg, void *payload), void *arg)
{
    ASTroGC *const gc = ARO_GC_INSTANCE(c);
    for (size_t i = 0; i < gc->objs_n; i++) visit(arg, gc->objs[i]);
    return true;
}

/* Nothing is ever reclaimed: every key and value stays reached. */
bool
aro_gc_reached_p(CTX *c, const void *payload)
{
    (void)c; (void)payload;
    return true;
}

void
aro_gc_ephemeron_mark(CTX *c, void *payload)
{
    (void)c; (void)payload;
}
