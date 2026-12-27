/* koruby v2 — node.c: AST infrastructure glue.
 *
 * Pulls in the framework runtime helpers (#include style — they need our
 * NODE / node_hash_t / NodeKind types) and the ASTroGen-generated files,
 * then provides EVAL / OPTIMIZE / INIT and the code repository. */

#include "node.h"
#include "astro_code_store.h"
#include "astro_build.h"
#ifndef __wasi__
#include <sys/mman.h>
#endif

/* AST nodes live in per-unit arenas (one unit per parse; the immortal unit = everything made outside a parse).
 * A unit is a chain of calloc'd blocks; the korb_node_unit sits at the head of the first one.  A block never
 * moves (nodes point at each other): a full one is followed by a new one, and the last is shrunk in place
 * when the parse ends.  A major GC frees the units nothing uses any more (korb_node_gc_end). */
struct korb_nblock { struct korb_nblock *next; size_t size; struct korb_node_unit *unit; };   /* at the head of each block */
struct korb_node_unit {
    struct korb_nblock *blocks;      /* newest first; the oldest is the one this struct lives in */
    char *cur, *end;                 /* the newest block's free part */
    struct korb_node_unit *all_next;
    size_t bytes, nodes, held;       /* held: bytes of all blocks */
    uint32_t nblocks;
    uint32_t epoch;                  /* the last major GC that saw something of this unit in use */
    bool is_eval;
    bool closed;                     /* its parse is over: what is added later (korb_node_unit_reopen) comes in small blocks */
    bool collectable;                /* its top-level frame names it (korb_node_unit_frame_word): may be freed */
    bool dead;                       /* this sweep found it unused: being purged from the VM's tables, then freed */
};
struct korb_nidx { const struct korb_nblock *b; };   /* the size is read off the block: the last one of a unit shrinks */
struct korb_node_arena {   /* one per VM (vm->node_arena) */
    struct korb_node_unit *immortal, *cur, *all;
    size_t units, max_node;
    struct korb_nidx *idx;           /* every block, sorted by address: rebuilt when idx_dirty (GC-time lookups) */
    size_t nidx, idx_cap;
    const struct korb_nblock *pend[256]; size_t npend;   /* blocks made since the index was sorted */
    const char *idx_hit_end;         /* the end of the block the last successful lookup found */
    uint32_t epoch;                  /* the id the next (or running) major GC writes */
    size_t since_major;              /* bytes of collectable units made since the last major GC */
    size_t live_held;                /* bytes of the collectable units that survived it */
    int mode;                        /* KORUBY_NODE_GC: 0 count only, 1 guard (PROT_NONE instead of free), 2 free (default), 3 ask for majors like 2 but only count */
    bool idx_dirty;
    bool pg_room;                    /* @pg_variant bases are made at the variant's size */
    bool repo_window;                /* code_repo rows keep their index (code_repo_window) */
    CTX *gc_ctx;                     /* the context of the running major GC */
    NODE *repo_dummy;                /* stands in for a dead body in code_repo (rows keep their index) */
    NODE *place;                     /* the next node is built here (korb_pa_place) */
    size_t dead_units, dead_bytes, sweeps;
    size_t node_cnt;
};
#define NODE_GC_MIN_BYTES ((size_t)8 << 20)   /* collectable units made before a major GC is asked for */
/* The arena a running major GC is tracing, else NULL: the GC's object scan (AROH_SCAN_EDGES) has no VM to reach it by. */
struct korb_node_arena *korb_node_gc_tracing;

struct korb_node_arena *
korb_node_arena_new(void)
{
    struct korb_node_arena *const na = calloc(1, sizeof *na);
    if (!na) abort();
    const char *const e = getenv("KORUBY_NODE_GC");
    na->mode = e ? atoi(e) : 2;   /* default: free dead units */
    return na;
}

static struct korb_nblock *
node_block_new(struct korb_node_arena *const na, size_t size)
{
    struct korb_nblock *b;
#ifndef __wasi__
    if (na->mode == 1) {   /* guard: whole pages of its own, so the unit can be made inaccessible */
        size = (size + 4095) & ~(size_t)4095;
        b = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (b == MAP_FAILED) b = NULL;
    } else
#endif
        b = calloc(1, size);
    if (!b) { fprintf(stderr, "koruby: out of memory (AST)\n"); abort(); }
#if !defined(__wasi__) && defined(MADV_HUGEPAGE)
    if (size >= ((size_t)4 << 20)) {   /* the prelude's parse (14 MB): 2 MB pages, a fault each instead of 512 */
        const uintptr_t lo = ((uintptr_t)b + ((size_t)2 << 20) - 1) & ~(uintptr_t)(((size_t)2 << 20) - 1);
        const uintptr_t hi = ((uintptr_t)b + size) & ~(uintptr_t)(((size_t)2 << 20) - 1);
        if (hi > lo) (void)madvise((void *)lo, hi - lo, MADV_HUGEPAGE);
    }
#endif
    b->size = size;
    if (!na->idx_dirty) {
        if (na->npend == sizeof na->pend / sizeof na->pend[0]) na->idx_dirty = true;
        else na->pend[na->npend++] = b;
    }
    return b;
}

/* `room`: bytes for nodes in the first block */
static struct korb_node_unit *
node_unit_new(struct korb_node_arena *const na, const bool is_eval, const size_t room)
{
    const size_t size = sizeof(struct korb_nblock) + sizeof(struct korb_node_unit) + room;
    struct korb_nblock *const b = node_block_new(na, size);
    struct korb_node_unit *const u = (struct korb_node_unit *)(b + 1);
    u->blocks = b;
    b->unit = u;
    u->cur = (char *)(u + 1);
    u->end = (char *)b + b->size;
    u->held = b->size;
    u->epoch = na->epoch;     /* as if seen by the coming major: it survives that one unconditionally */
    u->nblocks = 1;
    u->is_eval = is_eval;
    u->all_next = na->all;
    na->all = u;
    na->units++;
    return u;
}

static NODE *
node_unit_bytes(struct korb_node_arena *const na, size_t size)
{
    size = (size + 7) & ~(size_t)7;
    struct korb_node_unit *u = na->cur;
    if (UNLIKELY(!u)) {
        if (!na->immortal) na->immortal = node_unit_new(na, false, 64 * 1024);
        u = na->immortal;
    }
    if (UNLIKELY((size_t)(u->end - u->cur) < size)) {
        size_t bs = u->closed ? 512 : u->blocks->size * 2;
        if (bs > (1u << 20)) bs = 1u << 20;
        if (bs < sizeof(struct korb_nblock) + size) bs = sizeof(struct korb_nblock) + size;
        struct korb_nblock *const b = node_block_new(na, bs);
        b->unit = u;
        b->next = u->blocks;
        u->blocks = b;
        u->cur = (char *)(b + 1);
        u->end = (char *)b + b->size;
        u->held += b->size;
        u->nblocks++;
    }
    NODE *const n = (NODE *)u->cur;
    u->cur += size;
    u->bytes += size;
    return n;
}
/* @pg_variant: a run with a profile makes its base nodes at the variant's size */
static inline bool node_pg_room(const struct korb_node_arena *const na) { return na->pg_room; }
void korb_node_pg_room_on(struct korb_node_arena *const na) { na->pg_room = true; }
bool korb_node_pg_room_p(const struct korb_node_arena *const na) { return na->pg_room; }
static NODE *
node_allocate(struct korb_node_arena *const na, const size_t size)
{
    if (UNLIKELY(na->place != NULL)) {
        NODE *const p = na->place;
        na->place = NULL;
        if (p->head.nholes != size) { fprintf(stderr, "[BUG] korb_pa_place: a %zu-byte node for a %u-byte placeholder\n", size, p->head.nholes); abort(); }
        p->head.pool = NULL;   /* the placeholder's VM and size: not every ALLOC_ clears them, and the loader reads them as a hole pool */
        p->head.nholes = 0;
        return p;
    }
    NODE *const n = node_unit_bytes(na, size);
    (na->cur ? na->cur : na->immortal)->nodes++;
    if (size > na->max_node) na->max_node = size;
    na->node_cnt++;
    return n;
}
/* a lazy body's placeholder, made at the node's size, becomes the next node built (prelude_ast.so) */
void korb_pa_place(struct korb_node_arena *const na, NODE *const n) { na->place = n; }
NODE *korb_node_alloc_raw(struct korb_node_arena *const na, const size_t size) { return node_allocate(na, size); }
/* Zeroed memory that lives and dies with the unit being parsed (what its nodes point at). */
void *korb_node_unit_alloc(struct korb_node_arena *const na, const size_t size) { return node_unit_bytes(na, size ? size : 1); }
int korb_node_gc_mode(const struct korb_node_arena *const na) { return na->mode; }
uint32_t korb_node_gc_epoch(const struct korb_node_arena *const na) { return na->epoch; }

/* Start a unit for one parse of `src_len` bytes; returns the unit to hand back to korb_node_unit_end. */
struct korb_node_unit *
korb_node_unit_begin(struct korb_node_arena *const na, const bool is_eval, const size_t src_len)
{
    struct korb_node_unit *const prev = na->cur;
    size_t room = src_len * 20;   /* nodes take 12-16x the source (trials/2026-11-19-koruby-rss-why) */
    if (room < 512) room = 512;
    na->cur = node_unit_new(na, is_eval, room);
    return prev;
}

/* The parse is over: give back the unused tail of the last block. */
void
korb_node_unit_end(struct korb_node_arena *const na, struct korb_node_unit *const prev)
{
    struct korb_node_unit *const u = na->cur;
    const size_t used = (size_t)(u->cur - (char *)u->blocks);
    if (used < u->blocks->size && na->mode != 1) {
        const uintptr_t was = (uintptr_t)u->blocks;
        const size_t cut = u->blocks->size - used;
        struct korb_nblock *const nb = realloc(u->blocks, used);
        if ((uintptr_t)nb != was) {   /* a shrink moved the block: every node pointer into it is now wrong */
            fprintf(stderr, "koruby: realloc moved an AST block on shrink\n");
            abort();
        }
        nb->size = used;
        u->held -= cut;
        u->end = u->cur;
    }
    u->closed = true;
    na->cur = prev;
}

/* The unit the innermost parse on this thread just made (valid right after the parse returns). */
struct korb_node_unit *
korb_node_unit_parsed(const struct korb_node_arena *const na)
{
    return na->cur;
}

/* The word a top-level / eval frame keeps in a cell of its own: the GC's stack scan finds the unit through it. */
uintptr_t
korb_node_unit_frame_word(CTX *c, struct korb_node_unit *const u)
{
    struct korb_node_arena *const na = c->vm->node_arena;
    u->collectable = true;
    if (na->mode >= 2) {   /* nothing else asks for the major GC that frees units (3: ask, but only count) */
        na->since_major += u->held + 128;
        const size_t lim = na->live_held > NODE_GC_MIN_BYTES ? na->live_held : NODE_GC_MIN_BYTES;
        if (na->since_major > lim) __atomic_or_fetch(&c->interrupt_flag, KORB_INT_GC, __ATOMIC_RELAXED);   /* a loop of evals may allocate no object: ask */
    }
    return (uintptr_t)u | 1u;
}

static int
node_idx_cmp(const void *const a, const void *const b)
{
    const char *const x = (const char *)((const struct korb_nidx *)a)->b, *const y = (const char *)((const struct korb_nidx *)b)->b;
    return x < y ? -1 : x > y;
}

static struct korb_node_unit *
node_unit_at(struct korb_node_arena *const na, const void *const p)
{
    if (na->idx_dirty) {
        size_t n = 0;
        for (const struct korb_node_unit *u = na->all; u; u = u->all_next) n += u->nblocks;
        if (n > na->idx_cap) {
            na->idx_cap = n + n / 2 + 64;
            na->idx = realloc(na->idx, na->idx_cap * sizeof *na->idx);
            if (!na->idx) abort();
        }
        n = 0;
        for (struct korb_node_unit *u = na->all; u; u = u->all_next)
            for (const struct korb_nblock *b = u->blocks; b; b = b->next)
                na->idx[n++] = (struct korb_nidx){ b };
        qsort(na->idx, n, sizeof *na->idx, node_idx_cmp);
        na->nidx = n;
        na->idx_dirty = false;
        na->npend = 0;
    }
    size_t lo = 0, hi = na->nidx;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const struct korb_nblock *const b = na->idx[mid].b;
        if ((const char *)p < (const char *)b) hi = mid;
        else if ((const char *)p >= (const char *)b + b->size) lo = mid + 1;
        else { na->idx_hit_end = (const char *)b + b->size; return b->unit; }
    }
    for (size_t i = 0; i < na->npend; i++) {
        const struct korb_nblock *const b = na->pend[i];
        if ((const char *)p >= (const char *)b && (const char *)p < (const char *)b + b->size) { na->idx_hit_end = (const char *)b + b->size; return b->unit; }
    }
    return NULL;
}

/* Major GC: `p` (a node, or anything inside a unit) is in use. */
/* Nodes built after the parse (a method's per-argc entries, ...) go where `in` lives, so they die with it. */
struct korb_node_unit *
korb_node_unit_reopen(struct korb_node_arena *const na, const void *const in)
{
    struct korb_node_unit *const prev = na->cur;
    na->cur = in ? node_unit_at(na, in) : NULL;
    return prev;
}
void korb_node_unit_restore(struct korb_node_arena *const na, struct korb_node_unit *const prev) { na->cur = prev; }
/* A unit of its own for nodes no parse made (an attr's entry): freed when nothing touches it. */
struct korb_node_unit *
korb_node_unit_begin_owned(struct korb_node_arena *const na, const size_t room)
{
    struct korb_node_unit *const prev = korb_node_unit_begin(na, true, 0);
    (void)room;
    na->cur->collectable = true;
    return prev;
}
void
korb_node_gc_touch(const void *const p)
{
    struct korb_node_arena *const na = korb_node_gc_tracing;
    if (!na || p == NULL) return;
    struct korb_node_unit *const u = node_unit_at(na, p);
    if (u) u->epoch = na->epoch;
    else korb_node_gc_orphan(na->gc_ctx, p);   /* a method entry out of its table that something still names? */
}

/* Major GC: stack cells [lo, hi).  A frame's identity cell (entry | 1, node_entry | 3) and a top-level frame's
 * unit word are odd-tagged pointers; a Fixnum that happens to look like one only keeps a unit one more cycle. */
extern const struct NodeKind kind_node_entry;
void
korb_node_gc_scan_words(const uintptr_t *lo, const uintptr_t *const hi)
{
    struct korb_node_arena *const na = korb_node_gc_tracing;
    if (!na) return;
    for (; lo < hi; lo++) {
        const uintptr_t v = *lo;
        const uintptr_t tag = v & 7u;
        if (tag == KORB_FID_MAIN) { if (KORB_FID_EVAL_P(v)) korb_eval_locals_mark(na->gc_ctx, KORB_FID_EVAL_LOCALS(v)); continue; }
        if (!(v & 1u) || v < 0x10000) continue;
        const char *const p = (const char *)(v & ~(uintptr_t)7);
        struct korb_node_unit *const u = node_unit_at(na, p);
        if (u == NULL) {                                     /* entry | 1 (method frame), entry | 7 (C frame) */
            if (tag == KORB_FID_METHOD || tag == KORB_FID_CFUNC) korb_node_gc_orphan(na->gc_ctx, p);
        } else if (tag == KORB_FID_BLOCK) {                  /* node_entry | 3: exactly a node_entry's address */
            if (p + sizeof(struct NodeHead) <= na->idx_hit_end && ((const NODE *)p)->head.kind == &kind_node_entry)
                u->epoch = na->epoch;
        } else if (tag == 1u) {                              /* a top-level frame's unit word: exactly the unit */
            if (p == (const char *)u) u->epoch = na->epoch;
        }
    }
}

void
korb_node_gc_begin(CTX *c)
{
    struct korb_node_arena *const na = c->vm->node_arena;
    na->gc_ctx = c;
    korb_node_gc_tracing = na;
}

/* During korb_node_gc_purge: does `p` lie in a unit this sweep is about to free? */
bool
korb_node_dead_p(struct korb_node_arena *const na, const void *const p)
{
    const struct korb_node_unit *const u = p ? node_unit_at(na, p) : NULL;
    return u != NULL && u->dead;
}

/* Major GC, during the trace: has `p`'s unit been reached (or can it not die)?  The test korb_node_gc_end makes. */
bool
korb_node_gc_live_p(const void *const p)
{
    struct korb_node_arena *const na = korb_node_gc_tracing;
    const struct korb_node_unit *const u = na ? node_unit_at(na, p) : NULL;
    return u == NULL || !u->collectable || u->epoch >= na->epoch || u == na->cur;
}
/* Major GC, after the trace: units nothing touched are dead. */
void
korb_node_gc_end(CTX *c)
{
    struct korb_node_arena *const na = c->vm->node_arena;
    korb_node_gc_tracing = NULL;
    const int mode = korb_node_gc_allowed(c) && na->mode != 3 ? na->mode : 0;
    size_t ndead = 0;
    for (struct korb_node_unit *u = na->all; u; u = u->all_next) {
        if (!u->collectable || u->epoch >= na->epoch || u == na->cur) continue;
        na->dead_units++;
        na->dead_bytes += u->held;
        if (mode == 0) u->collectable = false;   /* counted once */
        else { u->dead = true; ndead++; }
    }
    if (ndead) {
        korb_node_gc_purge(c);   /* the VM's tables and lists drop what lives in the dead units */
        for (struct korb_node_unit **link = &na->all; *link != NULL; ) {
            struct korb_node_unit *const u = *link;
            if (!u->dead) { link = &u->all_next; continue; }
            *link = u->all_next;
            na->units--;
            for (struct korb_nblock *b = u->blocks, *next; b; b = next) {   /* the unit itself is in the last one */
                next = b->next;
#ifndef __wasi__
                if (mode == 1) { mprotect(b, b->size, PROT_NONE); continue; }
#endif
                free(b);
            }
        }
        na->idx_dirty = true;
    }
    if (mode == 2) korb_eval_locals_sweep(c);
    /* what was proven live: not the units made since the last major, which all survive this one unseen */
    const size_t born = na->since_major;
    na->since_major = 0;
    na->live_held = 0;
    for (const struct korb_node_unit *u = na->all; u; u = u->all_next) if (u->collectable) na->live_held += u->held;
    na->live_held = na->live_held > born ? na->live_held - born : 0;
    na->epoch++;
    na->sweeps++;
}

/* KORUBY_NODE_STATS=1: unit sizes at exit */
void
korb_node_arena_stats(const struct korb_node_arena *const na, FILE *const f)
{
    size_t hist[2][24] = {{0}}, n[2] = {0}, bytes[2] = {0}, held[2] = {0}, blk[2] = {0}, one[2] = {0};
    for (const struct korb_node_unit *u = na->all; u; u = u->all_next) {
        if (u == na->immortal) continue;
        const int e = u->is_eval;
        n[e]++; bytes[e] += u->bytes; held[e] += u->held; blk[e] += u->nblocks; one[e] += u->nblocks == 1;
        int b = 0;
        while (b < 23 && ((size_t)64 << b) < u->bytes) b++;
        hist[e][b]++;
    }
    const struct korb_node_unit *const im = na->immortal;
    fprintf(f, "node arena: max_node=%zu immortal=%zu B / %zu nodes / %u blocks (held %zu)\n", na->max_node,
            im ? im->bytes : 0, im ? im->nodes : 0, im ? im->nblocks : 0, im ? im->held : 0);
    fprintf(f, "  gc: mode=%d majors=%zu dead units=%zu (%zu B)\n", na->mode, na->sweeps, na->dead_units,
            na->dead_bytes);
    for (int e = 0; e < 2; e++) {
        fprintf(f, "  %s units=%zu bytes=%zu held=%zu blocks=%zu (single-block units %zu)\n", e ? "eval" : "file", n[e], bytes[e],
                held[e], blk[e], one[e]);
        for (int b = 0; b < 24; b++) if (hist[e][b]) fprintf(f, "    <=%zu B: %zu\n", (size_t)64 << b, hist[e][b]);
    }
}

/* --- framework runtime helpers (order matters; see docs/usage.md) ------- */
#include "astro_node.c"
#include "astro_code_store.c"
#include "astro_build.c"

/* --build embed emitters (hand-written; used by generated node_emit_ast.c) */
#include "node_embed.c"

/* --- generated code ------------------------------------------------------ */
#include "node_eval.c"
#include "node_dispatch.c"
#include "node_dump.c"
#include "node_hash.c"
#include "node_walk.c"
#include "node_label.c"
#include "korb_prof.c"
#include "node_specialize.c"
#include "node_replace.c"
#include "node_emit_ast.c"
#include "node_alloc.c"

RESULT
EVAL(CTX *c, NODE *n, korb_value *slots)
{
    return (*n->head.dispatcher)(c, n, slots);
}

NODE *
OPTIMIZE(NODE *n)
{
    /* No-op by design.  SD binding must happen only AFTER parse, once
     * pop_frame's bake_add fixup has finalized every offset (self_off /
     * lget off / ivar self_off / ...).  main.c relies on this: it dlopens
     * the code store (INIT) only after PARSE and then binds SDs on the
     * finalized AST via swap_in_cached_sds() (program root + code_repo
     * bodies; inner nodes are inlined into their parent's baked SD).
     *
     * Calling astro_cs_load(n) here — inside every ALLOC — was a no-op for
     * the main program (store not yet loaded during its parse) but ACTIVE
     * and WRONG for require'd / eval'd files, which are parsed at runtime
     * with the store already dlopen'd: it bound each node to SD_<hash> using
     * the PRE-fixup offset, then pop_frame changed the offset but left the
     * stale dispatcher, so e.g. `self` in a require'd class body resolved to
     * the wrong frame slot (nil) under --compiled-only.  Runtime-parsed code
     * now runs on the generic dispatchers, which read the fixed-up field. */
    return n;
}

void
INIT(void)
{
    /* src_dir must be absolute (KORUBY_SRC_DIR): generated SDs `#include` node.h
     * via this path, and the binary may run from any CWD (e.g. optcarrot from the
     * ROM dir).  A "." here only worked when run from the source dir. */
    extern uint64_t koruby_store_version(void);   /* main.c */
    astro_cs_init("code_store", KORUBY_SRC_DIR, koruby_store_version());
}

/* --- code repository ------------------------------------------------------
 * Every method body registered here becomes its own astro_cs_compile entry:
 * call sites dispatch through body->head.dispatcher at runtime, which the
 * specializer cannot constant-fold (docs/usage.md "Entry nodes"). */

static struct code_repo {
    uint32_t size, capa;
    uint32_t gen;   /* korb_prof's entry set is rebuilt when this moves (a count can stay put across purge + add) */
    struct code_entry {
        const char *name;
        NODE *body;
        bool skip_specialize;   /* duplicate hash — SD already emitted */
    } *entries;
} code_repo;

NODE *
code_repo_find(node_hash_t h)
{
    if (h != 0) {
        for (uint32_t i = 0; i < code_repo.size; i++) {
            if (HASH(code_repo.entries[i].body) == h) {
                return code_repo.entries[i].body;
            }
        }
    }
    return NULL;
}

/* EXPERIMENT SPLIT: the specializer inlines at most ASTRO_SPEC_NODE_BUDGET nodes into one entry's SD; past that a child is
 * left to its runtime dispatcher, i.e. the interpreter (protoboeuf's generated decode_from: most of the time).  A body
 * bigger than KORB_SPLIT_BIG registers its largest subtrees under that size as entries of their own, so the children
 * the budget cuts off are bound to SDs too.  Deterministic from the tree alone: the bake and every run register the same. */
#define KORB_SPLIT_BIG 3000u
#define KORB_SPLIT_MIN 16u
struct korb_split_cnt { uint32_t n, cap; };
static bool korb_split_count_fn(NODE *n, void *a) { struct korb_split_cnt *const k = a; (void)n; return ++k->n <= k->cap; }
static uint32_t korb_split_size(NODE *n, uint32_t cap) { struct korb_split_cnt k = { 0, cap }; korb_node_walk(n, korb_split_count_fn, &k); return k.n; }
struct korb_split_kids { NODE *v[16]; uint32_t n; bool over; };
static bool korb_split_kid_fn(NODE *n, void *a) { struct korb_split_kids *const k = a; if (k->n < 16) k->v[k->n++] = n; else k->over = true; return false; }
/* Subtree sizes of one big body, memoized: re-walking each child capped at KORB_SPLIT_BIG was O(statements x 3000) on a class body. */
struct korb_split_memo { const NODE **key; uint32_t *size; uint32_t mask, n; };
static uint32_t *
korb_split_memo_slot(struct korb_split_memo *const m, const NODE *const n, bool *const fresh)
{
    if ((m->n + 1) * 2 > m->mask + 1) {
        const struct korb_split_memo o = *m;
        m->mask = o.mask ? o.mask * 2 + 1 : 1023;
        m->key = calloc((size_t)m->mask + 1, sizeof(*m->key));
        m->size = malloc(((size_t)m->mask + 1) * sizeof(*m->size));
        if (!m->key || !m->size) abort();
        m->n = 0;
        for (uint32_t i = 0; o.key && i <= o.mask; i++)
            if (o.key[i]) { bool f; *korb_split_memo_slot(m, o.key[i], &f) = o.size[i]; }
        free(o.key); free(o.size);
    }
    uint32_t i = (uint32_t)(((uintptr_t)n >> 4) * 0x9E3779B1u) & m->mask;
    while (m->key[i] && m->key[i] != n) i = (i + 1) & m->mask;
    *fresh = m->key[i] == NULL;
    if (*fresh) { m->key[i] = n; m->n++; }
    return &m->size[i];
}
struct korb_split_all { NODE **v; uint32_t n, capa; };
static bool
korb_split_all_fn(NODE *n, void *a)
{
    struct korb_split_all *const k = a;
    if (k->n == k->capa) {
        k->capa = k->capa ? k->capa * 2 : 64;
        k->v = realloc(k->v, sizeof(*k->v) * k->capa);
        if (!k->v) abort();
    }
    k->v[k->n++] = n;
    return false;
}
/* the count korb_node_walk would make (a node reached twice counts twice), saturating; sizes >= KORB_SPLIT_MIN are kept */
/* An explicit stack, not recursion: a body's statements are a right-nested node_seq chain, as deep as the body is long
 * (a 50,000-statement method overflowed the C stack here). */
struct korb_split_fr { NODE *n; uint32_t base, end, i; uint64_t sz; };
static uint32_t
korb_split_count(struct korb_split_memo *const m, NODE *const root, struct korb_split_all *const st)
{
    uint32_t capa = 64, top = 0, ret = 0;
    struct korb_split_fr *fs = malloc(sizeof(*fs) * capa);
    if (!fs) abort();
    NODE *enter = root;
    for (;;) {
        if (enter != NULL) {                              /* open a frame: its children go on st */
            if (top == capa) { capa *= 2; fs = realloc(fs, sizeof(*fs) * capa); if (!fs) abort(); }
            struct korb_split_fr *const f = &fs[top++];
            f->n = enter; f->base = st->n; f->sz = 1;
            (*enter->head.kind->walk_func)(enter, korb_split_all_fn, st);
            f->end = st->n; f->i = f->base;
            enter = NULL;
        }
        struct korb_split_fr *const f = &fs[top - 1];
        if (f->i < f->end) { enter = st->v[f->i++]; continue; }   /* a NULL child counts 0 */
        const uint32_t r = f->sz > UINT32_MAX ? UINT32_MAX : (uint32_t)f->sz;
        if (r >= KORB_SPLIT_MIN) { bool fresh; *korb_split_memo_slot(m, f->n, &fresh) = r; }
        st->n = f->base;
        if (--top == 0) { ret = r; break; }
        fs[top - 1].sz += r;
    }
    free(fs);
    return ret;
}
static uint32_t
korb_split_size_memo(struct korb_split_memo *const m, NODE *const n, struct korb_split_all *const st)
{
    if (n == NULL) return 0;
    if (m->key) {
        uint32_t i = (uint32_t)(((uintptr_t)n >> 4) * 0x9E3779B1u) & m->mask;
        while (m->key[i]) { if (m->key[i] == n) return m->size[i]; i = (i + 1) & m->mask; }
    }
    return korb_split_count(m, n, st);   /* not kept: smaller than KORB_SPLIT_MIN, or not counted yet */
}
static void
korb_split_body(NODE *n, uint32_t depth, struct korb_split_memo *const m, struct korb_split_all *const st)
{
    for (;;) {                                               /* the last child (a seq chain's rest) is a loop, not a call: no stack per statement */
        struct korb_split_kids k = { .n = 0, .over = false };
        (*n->head.kind->walk_func)(n, korb_split_kid_fn, &k);
        if (k.over || depth > 100000) return;   /* a node with more children (an array literal's elements): left as it is */
        NODE *next = NULL;
        for (uint32_t i = 0; i < k.n; i++) {
            NODE *const ch = k.v[i];
            const uint32_t sz = korb_split_size_memo(m, ch, st);
            if (sz > KORB_SPLIT_BIG) { if (i + 1 == k.n) next = ch; else korb_split_body(ch, depth + 1, m, st); }
            else if (sz >= KORB_SPLIT_MIN) code_repo_add("split", ch, true);
        }
        if (next == NULL) return;
        n = next; depth++;
    }
}

void
code_repo_add(const char *name, NODE *body, bool force)
{
    if (body == NULL) return;
    if (force && name != NULL && strcmp(name, "split") != 0 && korb_split_size(body, KORB_SPLIT_BIG + 1) > KORB_SPLIT_BIG) {
        struct korb_split_memo m = { 0 };
        struct korb_split_all st = { 0 };
        korb_split_body(body, 0, &m, &st);
        free(m.key); free(m.size); free(st.v);
    }
    /* Registration must be cheap: HASH has no cache (see astro_node.c), so a
     * dedup scan here recomputes every registered body's subtree hash —
     * O(bodies²), ~0.26 s of the startup for the 1037-body prelude.  The
     * force=true path (all of parse) therefore skips dedup entirely; duplicate
     * hashes are deduped where they matter, in astro_cs_compile (in-session
     * dedup + on-disk cache + compile log).  Only the record_all path
     * (force=false; bake-coverage tooling) still scans. */
    bool found = false;
    if (!force) {
        found = code_repo_find(HASH(body)) != NULL;
        if (found) return;
    }

    if (code_repo.size == code_repo.capa) {
        uint32_t capa = code_repo.capa ? code_repo.capa * 2 : 16;
        struct code_entry *e = realloc(code_repo.entries, sizeof(*e) * capa);
        if (!e) { fprintf(stderr, "koruby: out of memory (code repo)\n"); abort(); }
        code_repo.entries = e;
        code_repo.capa = capa;
    }
    struct code_entry *ce = &code_repo.entries[code_repo.size++];
    code_repo.gen++;
    ce->name = name;
    ce->body = body;
    ce->skip_specialize = found;
}

/* What a table row that cannot be removed points at once its node is gone: an immortal node nothing runs. */
NODE *
korb_node_dead_dummy(struct korb_node_arena *const na)
{
    if (!na->repo_dummy) {
        struct korb_node_unit *const cur = na->cur;
        na->cur = NULL;                      /* in the immortal unit */
        na->repo_dummy = ALLOC_node_self(na, 0);
        na->cur = cur;
    }
    return na->repo_dummy;
}

/* Rows whose body is in a dying unit get a stand-in: indices into the repo stay valid. */
/* A caller took code_repo_count() and will walk [from, count) after its parse: rows keep their index until it has.
 * A caller that leaves early (syntax error) leaves it set; the next parse's walk clears it. */
void code_repo_window(struct korb_node_arena *const na, const bool open) { na->repo_window = open; }
void
code_repo_purge_dead(struct korb_node_arena *const na, const uint32_t floor)
{
    const bool pack = !na->repo_window;   /* rows under `floor` (boot) are addressed by index for good */
    uint32_t w = 0;
    for (uint32_t i = 0; i < code_repo.size; i++) {
        struct code_entry *const e = &code_repo.entries[i];
        if (korb_node_dead_p(na, e->body) || (pack && i >= floor && e->body == na->repo_dummy)) {
            if (pack && i >= floor) continue;
            e->body = korb_node_dead_dummy(na);
            e->skip_specialize = true;
        }
        if (w != i) code_repo.entries[w] = *e;
        w++;
    }
    code_repo.size = w;
    code_repo.gen++;
}
uint32_t code_repo_count(void) { return code_repo.size; }
uint32_t code_repo_gen(void) { return code_repo.gen; }
void
code_repo_append(const char *name, NODE *body, bool skip)
{
    if (code_repo.size == code_repo.capa) {
        const uint32_t capa = code_repo.capa ? code_repo.capa * 2 : 16;
        struct code_entry *const e = realloc(code_repo.entries, sizeof(*e) * capa);
        if (!e) { fprintf(stderr, "koruby: out of memory (code repo)\n"); abort(); }
        code_repo.entries = e; code_repo.capa = capa;
    }
    struct code_entry *const ce = &code_repo.entries[code_repo.size++];
    code_repo.gen++;
    ce->name = name; ce->body = body; ce->skip_specialize = skip;
}

/* EXPERIMENT (KORUBY_ENTRY_MAP): entry name, SD name, file:line per registered body */
bool korb_srcloc_find(const struct korb_vm *vm, const struct Node *node, uint32_t *file_sym, uint32_t *line);
void
korb_entry_map_dump(const struct korb_vm *vm, const char *path)
{
    FILE *const f = fopen(path, "w");
    if (!f) return;
    for (uint32_t i = 0; i < code_repo.size; i++) {
        NODE *const b = code_repo.entries[i].body;
        uint32_t fs = 0, ln = 0;
        const bool ok = korb_srcloc_find(vm, b, &fs, &ln);
        fprintf(f, "SD_%lx\t%s\t%s\t%u\t%s\t%s\n", (unsigned long)HASH(b), code_repo.entries[i].name ? code_repo.entries[i].name : "-",
                ok ? korb_sym_name(vm, fs) : "?", ln, b->head.kind ? b->head.kind->default_dispatcher_name : "?",
                b->head.dispatcher_name ? b->head.dispatcher_name : "-");
    }
    fclose(f);
}
NODE *code_repo_body_at(uint32_t i) { return code_repo.entries[i].body; }
const char *code_repo_name_at(uint32_t i) { return code_repo.entries[i].name; }
bool code_repo_skip_specialize_at(uint32_t i) { return code_repo.entries[i].skip_specialize; }

/* profile spec §6: the plan.  The walk drops this tree's previous plan and cached Hopt, then picks in SPECIALIZE's pre-order
 * which children go indirect (cold, past the node budget, or a cycle back to the stack), all before Hopt is computed.
 * The budget counts nodes, not SPECIALIZE's distinct shapes, so it runs out no later than SPECIALIZE's did. */
struct korb_plan { uint32_t budget; const NODE *root; NODE *flip; };
static bool
korb_plan_clear(NODE *n, void *a)
{
    (void)a;
    if (n->head.flags.plan_ind) n->head.flags.plan_ind = n->head.flags.no_inline = false;
    n->head.flags.has_hash_opt = false;
    return true;
}
static bool
korb_plan_visit(NODE *n, void *a)
{
    struct korb_plan *const p = a;
    if (!n->head.kind->specializer || (n->head.flags.no_inline && n != p->root)) return false;
    if (n->head.flags.is_specializing || (n != p->root && (n->head.flags.pg_cold || p->budget == 0))) {
        n->head.flags.no_inline = n->head.flags.plan_ind = true;
        return false;
    }
    if (n != p->root) { p->budget--; if (!p->flip) p->flip = n; }
    n->head.flags.is_specializing = true;
    (*n->head.kind->walk_func)(n, korb_plan_visit, a);
    n->head.flags.is_specializing = false;
    return false;
}
static NODE *
korb_plan_run(NODE *e, uint32_t budget)
{
    struct korb_plan p = { budget, e, NULL };
    korb_node_walk(e, korb_plan_clear, NULL);
    korb_plan_visit(e, &p);
    return p.flip;
}
bool
korb_spec_plan(NODE *e, uint32_t budget)
{
    static int off = -1;
    if (off < 0) { const char *const v = getenv("KORUBY_PLAN"); off = v && v[0] == '0'; }
    if (off) return false;
    korb_plan_run(e, budget);
    return true;
}
void
korb_node_walk(NODE *n, node_walk_fn_t fn, void *a)
{
    if (n && UNLIKELY(n->head.kind == &korb_pa_lazy_kind)) korb_pa_ready(n);   /* fn sees the body's node */
    if (n && fn(n, a)) (*n->head.kind->walk_func)(n, fn, a);
}
void
korb_ty_observe(CTX *c, NODE *n, unsigned lk, unsigned rk)
{
    (void)c;
    if (!n->head.flags.ty_observed) { n->head.flags.ty_observed = true; n->head.flags.ty_l = n->head.flags.ty_r = 0; }
    n->head.flags.ty_l |= (uint8_t)(1u << (lk - 1)); n->head.flags.ty_r |= (uint8_t)(1u << (rk - 1));
}
/* EXPERIMENT PGSITE: the category a send / call site's cache puts this receiver in — 1 instance hit on an attr_reader,
 * 2 instance hit on a Ruby entry, 3 class hit on a C method, 4 class hit on an immediate's Ruby entry, 5 key hit on a C method,
 * 6 key hit on an attr_writer, 7 key hit on another kind, 8 miss */
void
korb_site_observe(CTX *c, NODE *n, const struct korb_inlcache *ic, korb_value recv)
{
    const struct korb_method *const m = ic->m;
    unsigned cat;
    if (AROH_IS_GC_OBJECT(recv) && ic->ekey == korb_hdr_klass(recv)) cat = (m != NULL && m->kind == KORB_METHOD_ATTR_R) ? 1 : 2;
    else if (ic->cfunc_ok && korb_recv_ic_hit(c->vm, recv, ic)) cat = ic->ekey != KORB_IC_NONE ? 4 : 3;
    else if (m != NULL && ic->klass != KORB_NIL && ic->klass != KORB_IC_NONE && korb_value_klass(c->vm, recv) == ic->klass)
        cat = m->kind == KORB_METHOD_CFUNC ? 5 : m->kind == KORB_METHOD_ATTR_W ? 6 : 7;
    else cat = 8;
    /* the r side's bit 8 = a miss on a filled cache (another class), not the first call's */
#ifdef KORB_W79_ATTRW
    /* an entry hit: r bit 0 = an attr_writer's, bit 1 = another's (r's bits 0..6 are free: only bit 7 is the miss) */
    if (cat == 2) { korb_ty_observe(c, n, cat, m != NULL && m->kind == KORB_METHOD_ATTR_W ? 1 : 2); return; }
#endif
    korb_ty_observe(c, n, cat, cat == 8 && ic->klass != KORB_IC_NONE ? 8 : 9);
}

/* the bake turns a send whose site hit one C method with a body node (cinl/) into its @pg_variant:
 * same node, same cache; the condition reads the cache's ckey as its cell */
bool
korb_pg_site_make(struct korb_vm *const vm, NODE *const n, const uint8_t kind)
{
    static const struct { NODE *(*alloc)(struct korb_node_arena *); uint8_t argc; } bodies[KORB_CINL_N] = {
#define KORB_PG_BODY(K, FN, AC, ...) [KORB_CINL_##K] = { ALLOC_node_m_##K, AC },
        KORB_CINLS(KORB_PG_BODY)
#undef KORB_PG_BODY
    };
    if (kind >= KORB_CINL_N || bodies[kind].alloc == NULL || !n->head.flags.pg_room) return false;
    uint32_t cnt;
    struct korb_inlcache *const ic = korb_pg_site_ic(n, &cnt);
    if (ic == NULL) return false;
    if (cnt != (uint32_t)bodies[kind].argc + 1u) return false;
    return korb_pg_make(n, ALLOC_node_pg_klass_is(vm->node_arena, &ic->ckey, -(int32_t)cnt), bodies[kind].alloc(vm->node_arena));
}

