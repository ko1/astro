/* gc_pinspace.h — a reserved region whose scanned payloads never move (aro_gc_alloc_pinned_raw: koruby's classes, so the
 * method caches may key on their addresses).  Membership is one range compare: an edge may hold any word, so a header
 * cannot be read to tell.  Slots are bumped; a dead one is quarantined, and only aro_gc_quarantine_release puts it on its
 * size's free list, so no new payload takes an address a cache may still hold.  Included by a backend (static helpers);
 * the backend owns the gc_flags bits and walks the slots itself (PS_EACH). */
#ifndef ARO_GC_PINSPACE_H
#define ARO_GC_PINSPACE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#if UINTPTR_MAX > 0xffffffffu
#define PS_VIRT  ((size_t)8 << 30)   /* reserved, not committed */
#define PS_MAP   (MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE)
#else
#define PS_VIRT  ((size_t)64 << 20)  /* wasm32: 8 GiB is 0 in a 32-bit size_t, and wasi-libc's mmap refuses MAP_NORESERVE */
#define PS_MAP   (MAP_PRIVATE | MAP_ANONYMOUS)
#endif
#define PS_NFREE 512u                /* free lists by stride / 8: strides up to 4 KiB reuse slots */

typedef struct {
    char *base, *top, *end;
    void *free[PS_NFREE];
    void *quar;                      /* quarantined slots, linked through the word after the header */
    size_t quar_n;
    AroObjectHeader **gray;          /* reached, edges not yet scanned */
    size_t gray_n, gray_cap;
    /* generational backends: the young slots, and per 64 KiB chunk how many there are (an edge into a chunk with none
     * needs no header read) */
    AroObjectHeader **young;
    size_t young_n, young_cap;
    uint32_t *young_in;
    size_t young_in_n;
} AroPinSpace;

#define PS_CHUNK_SHIFT 16

static inline size_t ps_stride(const size_t payload_size) {
    const size_t s = (payload_size + 7u) & ~(size_t)7u;
    return s < sizeof(AroObjectHeader) + sizeof(void *) ? sizeof(AroObjectHeader) + sizeof(void *) : s;
}
static inline bool ps_contains(const AroPinSpace *const ps, const void *const p) {
    return (const char *)p >= ps->base && (const char *)p < ps->top;
}
static inline void **ps_link(void *const slot) { return (void **)((char *)slot + sizeof(AroObjectHeader)); }

/* A zeroed slot with gc_size set, gc_flags 0. */
static void *ps_alloc(AroPinSpace *const ps, const size_t payload_size) {
    if (ps->base == NULL) {
        void *const m = mmap(NULL, PS_VIRT, PROT_READ | PROT_WRITE, PS_MAP, -1, 0);
        if (m == MAP_FAILED) { perror("aro_gc: pinned space"); abort(); }
        ps->base = ps->top = (char *)m; ps->end = ps->base + PS_VIRT;
    }
    const size_t stride = ps_stride(payload_size), k = stride / 8u;
    void *p;
    if (k < PS_NFREE && ps->free[k] != NULL) { p = ps->free[k]; ps->free[k] = *ps_link(p); }
    else {
        if (ps->top + stride > ps->end) { fprintf(stderr, "aro_gc: pinned space full\n"); abort(); }
        p = ps->top; ps->top += stride;
    }
    memset(p, 0, stride);
    ((AroObjectHeader *)p)->gc_size = (uint32_t)payload_size;
    return p;
}

static inline void ps_gray_push(AroPinSpace *const ps, AroObjectHeader *const h) {
    if (ps->gray_n == ps->gray_cap) {
        ps->gray_cap = ps->gray_cap ? ps->gray_cap * 2 : 1024;
        ps->gray = realloc(ps->gray, ps->gray_cap * sizeof *ps->gray);
        if (ps->gray == NULL) abort();
    }
    ps->gray[ps->gray_n++] = h;
}

static inline void ps_quarantine(AroPinSpace *const ps, AroObjectHeader *const h, const uint16_t quar_bit) {
    h->gc_flags = quar_bit;
    *ps_link(h) = ps->quar; ps->quar = h; ps->quar_n++;
}

static void ps_release(AroPinSpace *const ps, const uint16_t free_bit) {
    for (void *p = ps->quar, *nx; p != NULL; p = nx) {
        nx = *ps_link(p);
        AroObjectHeader *const h = (AroObjectHeader *)p;
        const size_t k = ps_stride(h->gc_size) / 8u;
        h->gc_flags = free_bit;
        if (k < PS_NFREE) { *ps_link(p) = ps->free[k]; ps->free[k] = p; }
    }
    ps->quar = NULL; ps->quar_n = 0;
}

static inline uint32_t *ps_young_cnt(AroPinSpace *const ps, const void *const slot) {
    return &ps->young_in[((const char *)slot - ps->base) >> PS_CHUNK_SHIFT];
}
static inline bool ps_maybe_young(const AroPinSpace *const ps, const void *const p) {
    return ps_contains(ps, p) && ps->young_in[((const char *)p - ps->base) >> PS_CHUNK_SHIFT] != 0;
}
/* a freshly allocated slot is young */
static inline void ps_young_add(AroPinSpace *const ps, AroObjectHeader *const h) {
    const size_t need = (size_t)((ps->top - ps->base) >> PS_CHUNK_SHIFT) + 1;
    if (need > ps->young_in_n) {
        const size_t n = need * 2;
        ps->young_in = realloc(ps->young_in, n * sizeof *ps->young_in);
        if (ps->young_in == NULL) abort();
        memset(ps->young_in + ps->young_in_n, 0, (n - ps->young_in_n) * sizeof *ps->young_in);
        ps->young_in_n = n;
    }
    (*ps_young_cnt(ps, h))++;
    if (ps->young_n == ps->young_cap) {
        ps->young_cap = ps->young_cap ? ps->young_cap * 2 : 1024;
        ps->young = realloc(ps->young, ps->young_cap * sizeof *ps->young);
        if (ps->young == NULL) abort();
    }
    ps->young[ps->young_n++] = h;
}

static void ps_fini(AroPinSpace *const ps) {
    if (ps->base != NULL) munmap(ps->base, PS_VIRT);
    free(ps->gray); free(ps->young); free(ps->young_in);
    memset(ps, 0, sizeof *ps);
}

/* for (AroObjectHeader *h ...) over every slot, live or not */
#define PS_EACH(ps, h) \
    for (AroObjectHeader *h = (AroObjectHeader *)(void *)(ps)->base; (char *)h < (ps)->top; \
         h = (AroObjectHeader *)(void *)((char *)h + ps_stride(h->gc_size)))

#endif
