/* koruby_precise v2 — node.c: AST infrastructure glue.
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

size_t node_cnt;

/* AST nodes live in per-unit arenas (one unit per parse; unit 0 = everything made outside a parse).
 * A unit is a chain of KORB_NCHUNK-aligned chunks whose first word is the unit, so
 * korb_node_unit_of(n) is one mask.  Nothing is freed yet (P0). */
#ifndef KORB_NCHUNK
#define KORB_NCHUNK 4096u
#endif
#define KORB_NSLAB (4u << 20)
struct korb_nchunk { struct korb_node_unit *unit; struct korb_nchunk *next; };
struct korb_node_unit {
    char *cur, *end;
    struct korb_nchunk *chunks;
    struct korb_node_unit *all_next;
    size_t bytes, nodes;
    uint32_t nchunks;
    bool is_eval;
};
/* TODO(P1): move into the VM; the generated ALLOC_node_* take no CTX */
static struct { struct korb_node_unit immortal, *cur, *all; char *slab, *slab_end; size_t units, max_node; } node_arena;

static struct korb_nchunk *
node_chunk_new(struct korb_node_unit *const u)
{
    if (node_arena.slab == node_arena.slab_end) {
#ifdef __wasi__
        char *const m = aligned_alloc(KORB_NCHUNK, KORB_NSLAB);
        if (!m) { fprintf(stderr, "koruby_precise: out of memory (AST)\n"); abort(); }
        memset(m, 0, KORB_NSLAB);
        node_arena.slab = m;
#else
        char *const m = mmap(NULL, KORB_NSLAB + KORB_NCHUNK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) { fprintf(stderr, "koruby_precise: out of memory (AST)\n"); abort(); }
        node_arena.slab = (char *)(((uintptr_t)m + KORB_NCHUNK - 1) & ~(uintptr_t)(KORB_NCHUNK - 1));
#endif
        node_arena.slab_end = node_arena.slab + KORB_NSLAB;
    }
    struct korb_nchunk *const ch = (struct korb_nchunk *)node_arena.slab;
    node_arena.slab += KORB_NCHUNK;
    ch->unit = u;
    ch->next = u->chunks;
    u->chunks = ch;
    u->nchunks++;
    u->cur = (char *)ch + sizeof(struct korb_nchunk);
    u->end = (char *)ch + KORB_NCHUNK;
    return ch;
}

static NODE *
node_allocate(size_t size)
{
    size = (size + 7) & ~(size_t)7;
    struct korb_node_unit *const u = node_arena.cur ? node_arena.cur : &node_arena.immortal;
    if (UNLIKELY((size_t)(u->end - u->cur) < size)) {
        if (size > KORB_NCHUNK - sizeof(struct korb_nchunk)) { fprintf(stderr, "koruby_precise: AST node of %zu bytes\n", size); abort(); }
        node_chunk_new(u);
    }
    NODE *const n = (NODE *)u->cur;
    u->cur += size;
    u->bytes += size;
    u->nodes++;
    if (size > node_arena.max_node) node_arena.max_node = size;
    node_cnt++;
    return n;
}

struct korb_node_unit *
korb_node_unit_of(const NODE *const n)
{
    return ((const struct korb_nchunk *)((uintptr_t)n & ~(uintptr_t)(KORB_NCHUNK - 1)))->unit;
}

/* Start a unit for one parse; returns the unit to hand back to korb_node_unit_end. */
struct korb_node_unit *
korb_node_unit_begin(const bool is_eval)
{
    struct korb_node_unit *const prev = node_arena.cur;
    struct korb_node_unit *const u = calloc(1, sizeof *u);
    if (!u) abort();
    u->is_eval = is_eval;
    u->all_next = node_arena.all;
    node_arena.all = u;
    node_arena.units++;
    node_arena.cur = u;
    return prev;
}

void
korb_node_unit_end(struct korb_node_unit *const prev)
{
    node_arena.cur = prev;
}

/* KORUBY_NODE_STATS=1: unit sizes at exit */
void
korb_node_arena_stats(FILE *const f)
{
    size_t hist[2][24] = {{0}}, n[2] = {0}, bytes[2] = {0}, chunks[2] = {0}, empty[2] = {0};
    for (const struct korb_node_unit *u = node_arena.all; u; u = u->all_next) {
        const int e = u->is_eval;
        n[e]++; bytes[e] += u->bytes; chunks[e] += u->nchunks;
        if (u->bytes == 0) { empty[e]++; continue; }
        int b = 0;
        while (b < 23 && ((size_t)64 << b) < u->bytes) b++;
        hist[e][b]++;
    }
    fprintf(f, "node arena: chunk=%u max_node=%zu immortal=%zu B / %zu nodes / %u chunks\n", (unsigned)KORB_NCHUNK,
            node_arena.max_node, node_arena.immortal.bytes, node_arena.immortal.nodes, node_arena.immortal.nchunks);
    for (int e = 0; e < 2; e++) {
        fprintf(f, "  %s units=%zu (empty %zu) bytes=%zu chunks=%zu (= %zu B)\n", e ? "eval" : "file", n[e], empty[e], bytes[e],
                chunks[e], chunks[e] * (size_t)KORB_NCHUNK);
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
#include "node_hopt.c"
#include "node_walk.c"
#include "node_label.c"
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
static void
korb_split_body(NODE *n, uint32_t depth)
{
    struct korb_split_kids k = { .n = 0, .over = false };
    (*n->head.kind->walk_func)(n, korb_split_kid_fn, &k);
    if (k.over || depth > 100000) return;   /* a node with more children (an array literal's elements): left as it is */
    for (uint32_t i = 0; i < k.n; i++) {
        NODE *const ch = k.v[i];
        const uint32_t sz = korb_split_size(ch, KORB_SPLIT_BIG + 1);
        if (sz > KORB_SPLIT_BIG) korb_split_body(ch, depth + 1);
        else if (sz >= KORB_SPLIT_MIN) code_repo_add("split", ch, true);
    }
}

void
code_repo_add(const char *name, NODE *body, bool force)
{
    if (body == NULL) return;
    if (force && name != NULL && strcmp(name, "split") != 0 && korb_split_size(body, KORB_SPLIT_BIG + 1) > KORB_SPLIT_BIG)
        korb_split_body(body, 0);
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
        if (!e) { fprintf(stderr, "koruby_precise: out of memory (code repo)\n"); abort(); }
        code_repo.entries = e;
        code_repo.capa = capa;
    }
    struct code_entry *ce = &code_repo.entries[code_repo.size++];
    ce->name = name;
    ce->body = body;
    ce->skip_specialize = found;
}

uint32_t code_repo_count(void) { return code_repo.size; }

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
        fprintf(f, "SD_%lx\t%s\t%s\t%u\t%s\n", (unsigned long)HASH(b), code_repo.entries[i].name ? code_repo.entries[i].name : "-",
                ok ? korb_sym_name(vm, fs) : "?", ln, b->head.kind ? b->head.kind->default_dispatcher_name : "?");
    }
    fclose(f);
}
NODE *code_repo_body_at(uint32_t i) { return code_repo.entries[i].body; }
const char *code_repo_name_at(uint32_t i) { return code_repo.entries[i].name; }
bool code_repo_skip_specialize_at(uint32_t i) { return code_repo.entries[i].skip_specialize; }

/* ---- EXPERIMENT KORB_TYHINT ---------------------------------------------------------------- */
/* HOPT counterpart of hash_node (the recursion entry in HOPT_<name>): cached per node in head.hash_opt */
node_hash_t
hash_node_opt(NODE *n)
{
    if (!n) return 0;
    if (n->head.flags.has_hash_opt) return n->head.hash_opt;
    /* a no_inline (or PGCOLD cold) child is reached through its dispatcher, so the parent's SD differs.  Merged only when
     * set, so a tree without hints or marks hashes as Horg does (EXPERIMENT PGSITE: unhinted bodies keep SD_<Horg>) */
    node_hash_t h = (*n->head.kind->hopt_func)(n);
    if (n->head.flags.no_inline) h = hash_merge(h, hash_uint32(0xc01dc07u));
    else if (n->head.flags.pg_cold) h = hash_merge(h, hash_uint32(0xc01dc01du));
    n->head.hash_opt = h; n->head.flags.has_hash_opt = true;
    return h;
}
node_hash_t
hash_node_opt_root(NODE *n)
{
    return n ? (*n->head.kind->hopt_func)(n) : 0;
}
node_hash_t korb_hash_node(NODE *n) { return hash_node(n); }   /* EXPERIMENT PGSITE: Horg for main.c's PGSD-or-SD choice */
void
korb_node_walk(NODE *n, node_walk_fn_t fn, void *a)
{
    if (n && fn(n, a)) (*n->head.kind->walk_func)(n, fn, a);
}
void
korb_ty_observe(CTX *c, NODE *n, unsigned lk, unsigned rk)
{
    struct korb_vm *const vm = c->vm;
    if (!n->head.flags.ty_observed) {
        n->head.flags.ty_observed = true; n->head.flags.ty_l = n->head.flags.ty_r = 0;
        if (vm->ty_n == vm->ty_capa) {
            vm->ty_capa = vm->ty_capa ? vm->ty_capa * 2 : 1024;
            vm->ty_nodes = realloc(vm->ty_nodes, sizeof(*vm->ty_nodes) * vm->ty_capa);
            if (!vm->ty_nodes) abort();
        }
        vm->ty_nodes[vm->ty_n++] = n;
    }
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
    korb_ty_observe(c, n, cat, 9);
}
void
korb_tyhint_dump(const struct korb_vm *vm, const char *path)
{
    FILE *const f = fopen(path, "w");
    if (!f) return;
    for (uint32_t i = 0; i < vm->ty_n; i++) {
        const NODE *const n = vm->ty_nodes[i];
        fprintf(f, "%s\t%02x\t%02x\t%u\t%llu\n", n->head.kind->default_dispatcher_name, n->head.flags.ty_l, n->head.flags.ty_r, korb_tyhint_of(n),
                (unsigned long long)n->head.hash_opt);   /* hash_opt = dispatch count under KORUBY_PGCOLD=count (no store) */
    }
    fclose(f);
}
