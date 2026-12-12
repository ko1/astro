// ASTro node common infrastructure
//
// Provides hash functions, HASH, DUMP, and alloc_dispatcher_name.
//
#include "astro_node.h"   // emit API declarations
// #include this file from your node.c, AFTER defining `node_allocate(size_t)`
// and BEFORE #including astro_code_store.c and the generated files.

// ---------------------------------------------------------------------------
// Hash functions (used by generated node_hash.c)
// ---------------------------------------------------------------------------

static node_hash_t
hash_merge(node_hash_t h, node_hash_t v)
{
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 12) + (h >> 4);
    return h;
}

static node_hash_t
hash_cstr(const char *s)
{
    node_hash_t h = 14695981039346656037ULL; // FNV offset basis for 64-bit
    const node_hash_t FNV_PRIME = 1099511628211ULL;

    while (*s) {
        h ^= (unsigned char)(*s++);
        h *= FNV_PRIME;
    }

    return h;
}

static node_hash_t
hash_uint32(uint32_t ui)
{
    node_hash_t x = (node_hash_t)ui;

    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;

    return x;
}

__attribute__((unused)) static node_hash_t
hash_uint64(uint64_t u)
{
    node_hash_t x = (node_hash_t)u;

    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;

    return x;
}

__attribute__((unused)) static node_hash_t
hash_double(double d)
{
    union { double d; uint64_t u; } conv;
    conv.d = d;
    // all 64 bits: the SD bakes the exact double, so a fold would let two literals share an SD
    return hash_uint64(conv.u);
}

// Write s to fp quoted as a C string literal, escaping special characters so
// dumpers can safely embed arbitrary strings inside source-code comments or
// C literal contexts.  Used by generated DUMP_node_* functions for samples
// that have `const char *` operands; samples without any string operands
// don't reference it, hence the explicit unused-suppression.
__attribute__((unused)) static void
astro_fprintf_cstr(FILE *fp, const char *s)
{
    if (s == NULL) { fputs("\"\"", fp); return; }
    fputc('"', fp);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '\\': fputs("\\\\", fp); break;
        case '"':  fputs("\\\"", fp); break;
        case '\n': fputs("\\n", fp); break;
        case '\r': fputs("\\r", fp); break;
        case '\t': fputs("\\t", fp); break;
        default:
            if (*p < 0x20 || *p == 0x7f) {
                fprintf(fp, "\\x%02x", *p);
            } else {
                fputc(*p, fp);
            }
        }
    }
    fputc('"', fp);
}

static node_hash_t
hash_node(NODE *n)
{
    if (!n) return 0;
    if (n->head.flags.has_hash_value) {
        return n->head.hash_value;
    }
    else {
        return HASH(n);
    }
}

// ---------------------------------------------------------------------------
// General node operations
// ---------------------------------------------------------------------------

// Equal holes (docs/idea_code_store.md §2.4.6).  Some holes matter by which of them hold the same value (two
// inline caches of one shape): the hash takes, for such a hole, not its value but the ordinal of that value among
// those met since the root of the hash walk, so a structure with another equality relation is another SD, and the
// SD's text reads one hole per ordinal.  The numbering lasts for one top-level HASH, or for one astro_cs_compile
// (astro_hole_eq_begin .. end), whose inline children are then named and written with the entry's ordinals.
static struct { uint64_t *v; uint32_t n, capa, depth, uses; } astro_hole_eq;

__attribute__((unused)) static void
astro_hole_eq_begin(void)
{
    if (astro_hole_eq.depth++ == 0) astro_hole_eq.n = 0;
}

__attribute__((unused)) static void
astro_hole_eq_end(void)
{
    astro_hole_eq.depth--;
}

// The ordinal of `value` in the current numbering: for the hash function and the specializer of an equal hole.
__attribute__((unused)) static uint32_t
astro_hole_eq_ord(const uint64_t value)
{
    astro_hole_eq.uses++;
    for (uint32_t i = 0; i < astro_hole_eq.n; i++) if (astro_hole_eq.v[i] == value) return i;
    if (astro_hole_eq.n == astro_hole_eq.capa) {
        astro_hole_eq.capa = astro_hole_eq.capa ? astro_hole_eq.capa * 2 : 64;
        astro_hole_eq.v = (uint64_t *)realloc(astro_hole_eq.v, sizeof(*astro_hole_eq.v) * astro_hole_eq.capa);
        if (!astro_hole_eq.v) { fprintf(stderr, "astro_hole_eq: out of memory\n"); exit(1); }
    }
    astro_hole_eq.v[astro_hole_eq.n] = value;
    return astro_hole_eq.n++;
}

// A function hole (§2.4.7) has an ordinal of its own: `field` is the node's field that holds the function.  The top bit
// keeps the key apart from every equal hole's value.
__attribute__((unused)) static uint32_t
astro_hole_fn_ord(const void *const field)
{
    return astro_hole_eq_ord((uint64_t)(uintptr_t)field | ((uint64_t)1 << 63));
}

// Hash memo for a phase in which no node changes (a code-store load binds many nested bodies: recomputing each
// subtree made it O(nodes x depth)).  Only the nodes it marked are unmarked at the end.
static struct { NODE **v; uint32_t n, capa, depth; } astro_hash_memo;

void
astro_hash_memo_begin(void)
{
    astro_hash_memo.depth++;
}

void
astro_hash_memo_end(void)
{
    if (--astro_hash_memo.depth > 0) return;
    for (uint32_t i = 0; i < astro_hash_memo.n; i++) astro_hash_memo.v[i]->head.flags.has_hash_value = false;
    astro_hash_memo.n = 0;
}

// The same end, but the nodes keep their hashes: for a host whose hashed nodes never change afterwards.
void
astro_hash_memo_end_keep(void)
{
    if (--astro_hash_memo.depth > 0) return;
    astro_hash_memo.n = 0;
}

node_hash_t
HASH(NODE *n)
{
    if (n == NULL) {
        return 0;
    }
    /* Hash caching disabled: dispatcher patching can mutate a node's
     * `kind` after the hash was computed (e.g., ascheme_precise's
     * lref → lref_sp post-no_capture-analysis), and a cached pre-patch
     * hash would propagate up to ancestor caches that we can't reliably
     * invalidate (parent pointer covers one path but a node may be
     * reached via multiple unrelated parents).  Recomputing per HASH
     * call is O(node count) per call; with HASH being called only a
     * handful of times per program (at cs_compile / dispatch_name
     * generation), the total cost is amortized.  Drop the flag/cache
     * mechanism entirely; if a future profiler shows HASH dominating,
     * reintroduce caching with explicit invalidation hooks plumbed
     * through every kind-mutation site. */
    if (n->head.kind->hash_func) {
        const uint32_t eq_uses = astro_hole_eq.uses;
        astro_hole_eq_begin();
        const node_hash_t h = (*n->head.kind->hash_func)(n);
        astro_hole_eq_end();
        // a hash that took an equal hole's ordinal depends on the root it was reached from: not memoized
        if (astro_hash_memo.depth > 0 && !n->head.flags.has_hash_value && astro_hole_eq.uses == eq_uses) {
            if (astro_hash_memo.n == astro_hash_memo.capa) {
                astro_hash_memo.capa = astro_hash_memo.capa ? astro_hash_memo.capa * 2 : 4096;
                NODE **const v = (NODE **)realloc(astro_hash_memo.v, sizeof(*v) * astro_hash_memo.capa);
                if (!v) { fprintf(stderr, "astro_hash_memo: out of memory\n"); exit(1); }
                astro_hash_memo.v = v;
            }
            astro_hash_memo.v[astro_hash_memo.n++] = n;
            n->head.hash_value = h;
            n->head.flags.has_hash_value = true;
        }
        return h;
    }
    return 0;
}

void
DUMP(FILE *fp, NODE *n, bool oneline)
{
    if (!n) {
        fprintf(fp, "<NULL>");
    }
    else if (n->head.flags.is_dumping) {
        fprintf(fp, "...");
    }
    else {
        n->head.flags.is_dumping = true;
        (*n->head.kind->dumper)(fp, n, oneline);
        n->head.flags.is_dumping = false;
    }
}

// ---------------------------------------------------------------------------
// Print a double as a C source literal (used by generated node_specialize.c)
// ---------------------------------------------------------------------------

// "%.17g" round-trips the value but is NOT always a floating literal: when the
// shortest form has no '.' or exponent the token is an INTEGER ("0", "-0", "3"),
// and `-0` converts to +0.0 — the sign of negative zero is lost, so a baked
// `-0.0` literal comes back as `0.0`.  Non-finite values have no literal syntax
// at all.  Both are handled here.
__attribute__((unused)) static void
astro_fprint_double(FILE *fp, double d)
{
    if (d != d)                       { fputs("(0.0/0.0)", fp); return; }   // NaN
    if (d > 1.7976931348623157e308)   { fputs("(1.0/0.0)", fp);  return; }  // +Inf
    if (d < -1.7976931348623157e308)  { fputs("(-1.0/0.0)", fp); return; }  // -Inf
    char buf[40];
    snprintf(buf, sizeof buf, "%.17g", d);
    fputs(buf, fp);
    if (strpbrk(buf, ".eE") == NULL) fputs(".0", fp);   // make an integer-looking token a double
}

// ---------------------------------------------------------------------------
// Print a C string literal with proper escaping (used by generated node_specialize.c)
// ---------------------------------------------------------------------------

__attribute__((unused)) static void
astro_fprint_cstr(FILE *fp, const char *s)
{
    fprintf(fp, "        \"");
    for (; *s; s++) {
        switch (*s) {
        case '"':  fprintf(fp, "\\\""); break;
        case '\\': fprintf(fp, "\\\\"); break;
        case '\n': fprintf(fp, "\\n"); break;
        case '\r': fprintf(fp, "\\r"); break;
        case '\t': fprintf(fp, "\\t"); break;
        default:   fputc(*s, fp);
        }
    }
    fprintf(fp, "\"");
}

// ---------------------------------------------------------------------------
// Dispatcher name allocation (used by generated node_specialize.c)
// ---------------------------------------------------------------------------

// Emission mode for SD_<hash> names during SPECIALIZE:
//   0 = Horg (structural)   — default, used by AOT (--compile).  Prefix SD_.
//   1 = Hopt (profile-aware) — set transiently by astro_cs_compile during
//                              PGC bake.  Prefix PGSD_ so a glance at the
//                              code store / symbol table distinguishes AOT
//                              and PGC outputs.
// Hosts that don't provide HOPT() leave this as 0 forever; HOPT() is never
// called in that case.
static int astro_cs_use_hopt_name = 0;

// ---------------------------------------------------------------------------
// SD-source comment emission gating
// ---------------------------------------------------------------------------
//
// During SPECIALIZE, the auto-generated SPECIALIZE_node_xxx (lib/astrogen.rb)
// and the host's custom specializers (e.g. castro_gen.rb's call_static
// override) emit a `// (node_…)` comment ahead of every dispatcher
// definition.  These comments document the AST shape the SD was built
// from — handy when staring at the generated SD source while debugging.
//
// However in programs with many no_inline callees (= big shared helpers
// inlined into N caller TUs), the comment text balloons because each
// caller's commented dispatcher carries the full callee subtree dump.
// On a 10K-LOC bench (140 callers × one big helper), the framework's
// auto-DUMP made the SD source 1.19 GB, of which ≈99.93% was comments —
// gcc still has to lex through them.
//
// `astro_emit_sd_comments_p()` answers "should the comment fprintf
// fire?" with one cached env-var read.  Default is OFF (= no comments)
// since the size cost dominates the debugging value at scale; set
// `ASTRO_SD_COMMENTS=1` to re-enable.
__attribute__((unused))
static int
astro_emit_sd_comments_p(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *v = getenv("ASTRO_SD_COMMENTS");
        cached = (v && *v && strcmp(v, "0") != 0) ? 1 : 0;
    }
    return cached;
}

static node_hash_t alloc_dispatcher_name_hash(NODE *n);

static const char *
alloc_dispatcher_name(NODE *n)
{
    const char *prefix = astro_cs_use_hopt_name ? "PGSD_" : "SD_";
    char buff[128];
    snprintf(buff, sizeof(buff), "%s%lx", prefix,
             (unsigned long)alloc_dispatcher_name_hash(n));
    char *name = malloc(strlen(buff) + 1);
    strcpy(name, buff);
    return name;
}

// Pick Horg or Hopt for SD_* name emission.  The Hopt path is defined by
// the host in node.c; we call it only when the host has flipped the
// mode flag (it wouldn't have flipped it without a working HOPT()).
static node_hash_t
alloc_dispatcher_name_hash(NODE *n)
{
    if (astro_cs_use_hopt_name) return HOPT(n);
    return hash_node(n);
}

#ifdef ASTRO_NODEHEAD_POOL
// ---------------------------------------------------------------------------
// Holes (pool mode, docs/idea_code_store.md §2.4)
// ---------------------------------------------------------------------------
//
// Which values a hole table holds is a property of the node's SHAPE, so it does
// not need a generated function per SD: SPECIALIZE records the traversal as a
// byte-coded descriptor, and one walker in the runtime replays it against any
// node of that shape.  The descriptor of an inlined child is spliced into its
// parent's, so a public SD carries one flat program for its whole subtree and
// there are no cross-references (hence no relocations) between descriptors.
//
//   EMIT off,size   pool[k++] = *(uintN *)((char *)n + off)
//   ADDR off        pool[k++] = (uintptr_t)((char *)n + off)     (&n->u.X.ic)
//   DOWN off        push n; n = *(NODE **)((char *)n + off)
//   EMIT_AT off,i   pool[k++] = ((void **)((char *)n + off))[i]   (@eval_all)
//   DOWN_AT off,i   push n; n = ((NODE **)((char *)n + off))[i]  (@eval_all)
//   UP              n = pop
//
// Header: 4 bytes hole count, then 2 bytes maximum DOWN nesting (the walker
// sizes its node stack from it), then the ops, then END.
//
// Offsets and sizes come from offsetof/sizeof in the generated SPECIALIZE code,
// so the layout is the compiler's answer, not something restated by hand.

enum {
    ASTRO_HOLE_END = 0, ASTRO_HOLE_EMIT, ASTRO_HOLE_ADDR,
    ASTRO_HOLE_DOWN, ASTRO_HOLE_DOWN_AT, ASTRO_HOLE_UP, ASTRO_HOLE_EMIT_AT,
    ASTRO_HOLE_SPLICE = 0xff   // in-memory only: "saved descriptor #idx goes here", expanded when written
};

// ASTRO_OFF / ASTRO_SZ / ASTRO_OFF_B live in astro_hole.h: the SD TU needs them.

// Descriptor under construction (one per SD being emitted).  Field offsets are
// kept as the *path text*, not as numbers: the descriptor is emitted as C whose
// initialisers are offsetof/sizeof expressions, so the layout is the target
// compiler's answer.  Baking numbers here would freeze the host's layout into
// the store, which breaks cross builds (wasm32 has 4-byte pointers).
struct astro_hole_op {
    uint8_t op;
    int32_t idx;           // @eval_all index, or -1
    uint32_t eq;           // an equal hole: its ordinal + 1 (in memory only; the bytes are a plain EMIT)
    const char *path;      // a string literal of the generated code ("" for ops with no field)
};
struct astro_hole_buf { struct astro_hole_op *v; uint32_t n, capa, depth; };

static struct astro_hole_op *
astro_hole_put(struct astro_hole_buf *const d)
{
    if (d->n == d->capa) {
        d->capa = d->capa ? d->capa * 2 : 32;
        d->v = realloc(d->v, sizeof(*d->v) * d->capa);
        if (!d->v) { fprintf(stderr, "astro_hole: out of memory\n"); exit(1); }
    }
    struct astro_hole_op *const o = &d->v[d->n++];
    memset(o, 0, sizeof(*o));
    return o;
}

// Emitted descriptors, kept for the session so a parent can splice a child's.
static struct { char name[64]; struct astro_hole_op *v; uint32_t n, depth; } *astro_hole_saved;
static uint32_t astro_hole_saved_n, astro_hole_saved_capa;
// name -> index+1 (open addressing), rebuilt as it grows: a linear scan per splice was O(SDs²)
static uint32_t *astro_hole_saved_idx;
static uint32_t astro_hole_saved_idx_capa;

static uint32_t
astro_hole_name_hash(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

// A name saved again replaces the older entry: a static SD is per file, and the same
// shape can get another body in another file (the budget and recursion cuts depend on the entry),
// so a parent must splice the version emitted with it, not the first one ever saved.
static void
astro_hole_saved_index(uint32_t i)
{
    const uint32_t mask = astro_hole_saved_idx_capa - 1;
    uint32_t k = astro_hole_name_hash(astro_hole_saved[i].name) & mask;
    while (astro_hole_saved_idx[k] &&
           strcmp(astro_hole_saved[astro_hole_saved_idx[k] - 1].name, astro_hole_saved[i].name) != 0)
        k = (k + 1) & mask;
    astro_hole_saved_idx[k] = i + 1;
}

// index of the saved descriptor `name`, or -1
static int32_t
astro_hole_saved_find(const char *const name)
{
    if (astro_hole_saved_idx_capa) {
        const uint32_t mask = astro_hole_saved_idx_capa - 1;
        for (uint32_t k = astro_hole_name_hash(name) & mask; astro_hole_saved_idx[k]; k = (k + 1) & mask) {
            const uint32_t i = astro_hole_saved_idx[k] - 1;
            if (strcmp(astro_hole_saved[i].name, name) == 0) return (int32_t)i;
        }
    }
    return -1;
}

// One hole: record how to read it, return its number.
__attribute__((unused))
static uint32_t
astro_hole_alloc(struct astro_hole_buf *const d, uint32_t *const h,
                 uint32_t op, const char *const path, int32_t idx)
{
    struct astro_hole_op *const o = astro_hole_put(d);
    o->op = (uint8_t)op;
    o->path = path ? path : "";
    o->idx = idx;
    return (*h)++;
}

// An equal hole (§2.4.6): a 4-byte EMIT whose value has ordinal `ord` in the entry's numbering.  The SD reads it as
// HOLE_EQ_U32(k, ord); every hole of one ordinal reads the first of them (astro_hole_write_eq_defs).
__attribute__((unused))
static uint32_t
astro_hole_alloc_eq(struct astro_hole_buf *const d, uint32_t *const h, const char *const path, const uint32_t ord)
{
    const uint32_t k = astro_hole_alloc(d, h, ASTRO_HOLE_EMIT, path, -1);
    d->v[d->n - 1].eq = ord + 1;
    return k;
}

// Splice an inlined child's descriptor, wrapped in the navigation that reaches
// it.  `idx` is used only for @eval_all (DOWN_AT); pass 0 otherwise.
__attribute__((unused))
static uint32_t
astro_hole_sub(struct astro_hole_buf *const d, uint32_t *const h,
               const char *const path, int32_t idx, const NODE *const child)
{
    const uint32_t base = *h;
    *h += child->head.nholes;
    struct astro_hole_op *o = astro_hole_put(d);
    o->op = (uint8_t)(idx < 0 ? ASTRO_HOLE_DOWN : ASTRO_HOLE_DOWN_AT);
    o->path = path;
    o->idx = idx;
    // Refer to the child's descriptor instead of copying it: copies nest, so a chain
    // of depth D held O(D²) ops (30k_methods' bake grew to 28 GB).
    const int32_t si = astro_hole_saved_find(child->head.dispatcher_name);
    const uint32_t sub_depth = si < 0 ? 0 : astro_hole_saved[si].depth;
    if (si >= 0 && astro_hole_saved[si].n > 0) {
        struct astro_hole_op *const r = astro_hole_put(d);
        r->op = ASTRO_HOLE_SPLICE;
        r->idx = si;
    }
    // The walker needs a stack this deep to replay the splice.
    if (sub_depth + 1 > d->depth) d->depth = sub_depth + 1;
    astro_hole_put(d)->op = ASTRO_HOLE_UP;
    return base;
}

// Public descriptors wait here until the whole file is written: they go after
// the SD text.  A loader-only store keeps them in op/<SD>.o (.astro_desc).
static struct { const char *name; const struct astro_hole_op *v; uint32_t n, nholes, depth; } *astro_hole_pending;
static uint32_t astro_hole_pending_n, astro_hole_pending_capa;

// Keep the descriptor for parents to splice; a public SD also queues it as data
// (`SD_<h>_desc`), which astro_cs_load resolves next to SD_<h>.
__attribute__((unused))
static void
astro_hole_emit_desc(FILE *fp, const char *const name, struct astro_hole_buf *const d,
                     uint32_t nholes, bool is_public)
{
    if (astro_hole_saved_n == astro_hole_saved_capa) {
        astro_hole_saved_capa = astro_hole_saved_capa ? astro_hole_saved_capa * 2 : 128;
        astro_hole_saved = realloc(astro_hole_saved, sizeof(*astro_hole_saved) * astro_hole_saved_capa);
        if (!astro_hole_saved) { fprintf(stderr, "astro_hole: out of memory\n"); exit(1); }
    }
    snprintf(astro_hole_saved[astro_hole_saved_n].name, 64, "%s", name);
    astro_hole_saved[astro_hole_saved_n].v = d->v;
    astro_hole_saved[astro_hole_saved_n].n = d->n;
    astro_hole_saved[astro_hole_saved_n].depth = d->depth;
    astro_hole_saved_n++;
    if (astro_hole_saved_n * 2 > astro_hole_saved_idx_capa) {   /* keep it at most half full */
        astro_hole_saved_idx_capa = astro_hole_saved_idx_capa ? astro_hole_saved_idx_capa * 2 : 256;
        free(astro_hole_saved_idx);
        astro_hole_saved_idx = calloc(astro_hole_saved_idx_capa, sizeof *astro_hole_saved_idx);
        if (!astro_hole_saved_idx) { fprintf(stderr, "astro_hole: out of memory\n"); exit(1); }
        for (uint32_t i = 0; i < astro_hole_saved_n; i++) astro_hole_saved_index(i);
    } else {
        astro_hole_saved_index(astro_hole_saved_n - 1);
    }

    (void)fp;
    if (!is_public) return;
    if (astro_hole_pending_n == astro_hole_pending_capa) {
        astro_hole_pending_capa = astro_hole_pending_capa ? astro_hole_pending_capa * 2 : 32;
        astro_hole_pending = realloc(astro_hole_pending, sizeof(*astro_hole_pending) * astro_hole_pending_capa);
        if (!astro_hole_pending) { fprintf(stderr, "astro_hole: out of memory\n"); exit(1); }
    }
    astro_hole_pending[astro_hole_pending_n++] = (typeof(*astro_hole_pending)){
        astro_hole_saved[astro_hole_saved_n - 1].name, d->v, d->n, nholes, d->depth };
}

// Write ops as descriptor bytes, expanding each SPLICE into the saved descriptor it
// names (iteratively: a chain is as deep as the source is long).  Returns the holes written.
static uint32_t
astro_hole_write_ops(FILE *const fp, const struct astro_hole_op *const v, const uint32_t n, const bool eq_defs)
{
    uint8_t *eq_seen = NULL;   // eq_defs: not the bytes but `#define ASTRO_HOLE_EQ_<ord> <the first hole of the ordinal>`
    uint32_t eq_capa = 0;
    struct frame { const struct astro_hole_op *v; uint32_t n, i; } fixed[64], *st = fixed;
    uint32_t sp = 0, capa = 64, holes = 0;
    st[sp++] = (struct frame){ v, n, 0 };
    while (sp > 0) {
        struct frame *const f = &st[sp - 1];
        if (f->i == f->n) { sp--; continue; }
        const struct astro_hole_op *const o = &f->v[f->i++];
        if (o->op == ASTRO_HOLE_SPLICE) {
            if (sp == capa) {
                capa *= 2;
                struct frame *const ns = st == fixed ? malloc(sizeof(*ns) * capa) : realloc(st, sizeof(*ns) * capa);
                if (!ns) { fprintf(stderr, "astro_hole: out of memory\n"); exit(1); }
                if (st == fixed) memcpy(ns, fixed, sizeof(fixed));
                st = ns;
            }
            st[sp++] = (struct frame){ astro_hole_saved[o->idx].v, astro_hole_saved[o->idx].n, 0 };
            continue;
        }
        if (eq_defs) {
            if (o->eq > eq_capa) {
                const uint32_t nc = o->eq > 32 ? o->eq * 2 : 64;
                eq_seen = (uint8_t *)realloc(eq_seen, nc);
                if (!eq_seen) { fprintf(stderr, "astro_hole: out of memory\n"); exit(1); }
                memset(eq_seen + eq_capa, 0, nc - eq_capa);
                eq_capa = nc;
            }
            if (o->eq && !eq_seen[o->eq - 1]) {
                eq_seen[o->eq - 1] = 1;
                fprintf(fp, "#define ASTRO_HOLE_EQ_%u %u\n", o->eq - 1, holes);
            }
            holes += o->op == ASTRO_HOLE_EMIT || o->op == ASTRO_HOLE_ADDR || o->op == ASTRO_HOLE_EMIT_AT;
            continue;
        }
        fprintf(fp, ",\n  %uU", o->op);
        holes += o->op == ASTRO_HOLE_EMIT || o->op == ASTRO_HOLE_ADDR || o->op == ASTRO_HOLE_EMIT_AT;
        if (o->op != ASTRO_HOLE_UP)
            fprintf(fp, ",ASTRO_OFF_B(%s,0),ASTRO_OFF_B(%s,1)", o->path, o->path);
        if (o->op == ASTRO_HOLE_EMIT)
            fprintf(fp, ",(uint8_t)ASTRO_SZ(%s)", o->path);
        else if (o->op == ASTRO_HOLE_EMIT_AT || o->op == ASTRO_HOLE_DOWN_AT)
            fprintf(fp, ",%uU,%uU", (unsigned)o->idx & 0xff, ((unsigned)o->idx >> 8) & 0xff);
    }
    if (st != fixed) free(st);
    free(eq_seen);
    return holes;
}

// The public SD's equal holes: which hole each ordinal reads.  It goes before the SD text, which is why
// astro_cs_compile writes the text to memory first (a hole's number is its place in the descriptor's stream).
__attribute__((unused))
static void
astro_hole_write_eq_defs(FILE *const fp)
{
    for (uint32_t j = 0; j < astro_hole_pending_n; j++)
        (void)astro_hole_write_ops(fp, astro_hole_pending[j].v, astro_hole_pending[j].n, true);
}

// Write the queued descriptors as data and reset for the next file.  The
// descriptor is data, so it stays out of the patch objects' text and costs
// nothing per instance.
__attribute__((unused))
static void
astro_hole_flush_descs(FILE *const fp)
{
    if (astro_hole_pending_n == 0) return;
    fprintf(fp, "#ifndef ASTRO_SD_NO_DESC\n#include <stdint.h>\n");
    // op/<SD>.o: a section of its own, which the loader reads and does not copy into an instance
    fprintf(fp, "#ifndef ASTRO_SD_DESC_ATTR\n#ifdef ASTRO_SD_PATCH\n"
                "#define ASTRO_SD_DESC_ATTR __attribute__((section(\".astro_desc\")))\n"
                "#else\n#define ASTRO_SD_DESC_ATTR\n#endif\n#endif\n");
    for (uint32_t j = 0; j < astro_hole_pending_n; j++) {
        const uint32_t nh = astro_hole_pending[j].nholes, dp = astro_hole_pending[j].depth;
        fprintf(fp, "ASTRO_SD_DESC_ATTR const uint8_t %s_desc[] = {%uU,%uU,%uU,%uU,%uU,%uU",
                astro_hole_pending[j].name, nh & 0xff, (nh >> 8) & 0xff, (nh >> 16) & 0xff,
                (nh >> 24) & 0xff, dp & 0xff, (dp >> 8) & 0xff);
const uint32_t w = astro_hole_write_ops(fp, astro_hole_pending[j].v, astro_hole_pending[j].n, false);
if (w != nh) {   // the loader would overrun the pool: fail the bake instead
    fprintf(stderr, "astro_hole: %s_desc has %u holes, header says %u\n", astro_hole_pending[j].name, w, nh);
    abort();
}
        fprintf(fp, ",\n  %uU};\n", ASTRO_HOLE_END);
    }
    fprintf(fp, "#endif\n");
    astro_hole_pending_n = 0;
}
#endif

// ---------------------------------------------------------------------------
// AST → C source emitters
// ---------------------------------------------------------------------------
//
// Used by `--generate-executable`: an existing AST is walked and the
// equivalent ALLOC_<kind>(...) construction is written to a FILE *.  The
// generated source, compiled and linked into the exe, lets the standalone
// binary reconstruct the AST at startup without re-running the parser.
//
// Two emission strategies share the same per-NODE EMIT_AST_<kind> helpers
// (auto-generated by ASTroGen):
//
//   1. Recursive nested-ALLOC mode (astro_emit_ast_c_file).  Output is
//      one expression with sub-trees inlined.  Simple but breaks on:
//        - node sharing (the same NODE referenced from multiple parents
//          → duplicate ALLOCs at exe runtime, breaking identity-based
//          machinery like code_repo lookup),
//        - cycles (recursive function bodies referencing themselves via
//          sp_body / body operands → infinite recursion during emit).
//      Calc + other zero-sharing samples use this.
//
//   2. Flat DAG mode (astro_emit_ast_c_program).  DFS-assigns each
//      unique NODE a sequential ID, emits one `_n[i] = ALLOC_<kind>(...)`
//      line per node in dependency order, and patches cycle back-edges
//      after all ALLOCs.  Naruby and any other sample with sharing /
//      recursion use this.
//
// EMIT_AST_<kind> emits NODE * operands via astro_emit_ast_c_child(),
// which behaves differently in the two modes.

// ---------------------------------------------------------------------------
// Mode 1: recursive (calc-style)
// ---------------------------------------------------------------------------

// Forward decls — actual definitions further down.
struct astro_emit_ctx;
static struct astro_emit_ctx *astro_emit_ast_active_ctx = NULL;

void
astro_emit_ast_c(FILE *fp, NODE *n)
{
    if (n == NULL) {
        fprintf(fp, "NULL");
        return;
    }
    if (!n->head.kind || !n->head.kind->emit_ast) {
        fprintf(fp, "/* astro_emit_ast: kind has no emitter */NULL");
        return;
    }
    (*n->head.kind->emit_ast)(fp, n);
}

void
astro_emit_ast_c_file(FILE *fp, NODE *root,
                      const char *func_name,
                      const char *include_header)
{
    fprintf(fp, "// Auto-generated by astro_emit_ast_c_file.\n");
    if (include_header) {
        fprintf(fp, "#include \"%s\"\n", include_header);
    }
    fprintf(fp, "\n");
    fprintf(fp, "NODE *\n");
    fprintf(fp, "%s(void)\n", func_name);
    fprintf(fp, "{\n");
    fprintf(fp, "    return ");
    astro_emit_ast_active_ctx = NULL;   // recursive mode
    astro_emit_ast_c(fp, root);
    fprintf(fp, ";\n");
    fprintf(fp, "}\n");
}

// ---------------------------------------------------------------------------
// Mode 2: flat / DAG (naruby-style)
// ---------------------------------------------------------------------------

struct astro_emit_visited_entry {
    NODE *node;
    int id;
    bool in_progress;        // currently on DFS stack — back-edge target
};

struct astro_emit_fixup {
    int parent_id;
    NODE *parent;            // for kind-aware field lookup
    const char *field_path;  // strdup'd, e.g. "node_def.body"
    int child_id;            // resolved during emit_program
    NODE *child;
};

struct astro_emit_ctx {
    struct astro_emit_visited_entry *visited;
    size_t visited_size;
    size_t visited_capa;

    const char *arr;                  // name of the file-scope NODE * table
    struct astro_emit_fixup *fixups;
    size_t fixups_size;
    size_t fixups_capa;

    FILE *fp;                // for child-ref emits
    int next_id;
    bool in_collect_phase;   // true during DFS pre-walk

    // NODE* → visited slot map (open addressing).  A prelude-sized program
    // visits tens of thousands of nodes with an edge per operand; the linear
    // scans this replaces made emission quadratic (~2 min for koruby's
    // prelude embed).
    NODE **map_keys;
    size_t *map_slots;
    size_t map_mask;         // capacity - 1 (capacity is a power of two)
    size_t map_count;
};

static void
astro_emit_map_insert(struct astro_emit_ctx *ctx, NODE *n, size_t slot)
{
    if (!ctx->map_keys || ctx->map_count * 2 >= ctx->map_mask + 1) {   // load factor 1/2
        size_t old_capa = ctx->map_keys ? ctx->map_mask + 1 : 0;
        size_t capa = old_capa ? old_capa * 2 : 64;
        NODE **keys = calloc(capa, sizeof(*keys));
        size_t *slots = calloc(capa, sizeof(*slots));
        if (!keys || !slots) { fprintf(stderr, "astro_emit: oom\n"); exit(1); }
        for (size_t i = 0; i < old_capa; i++) {
            NODE *k = ctx->map_keys[i];
            if (!k) continue;
            size_t j = ((uintptr_t)k >> 4) & (capa - 1);
            while (keys[j]) j = (j + 1) & (capa - 1);
            keys[j] = k;
            slots[j] = ctx->map_slots[i];
        }
        free(ctx->map_keys);
        free(ctx->map_slots);
        ctx->map_keys = keys;
        ctx->map_slots = slots;
        ctx->map_mask = capa - 1;
    }
    size_t j = ((uintptr_t)n >> 4) & ctx->map_mask;
    while (ctx->map_keys[j]) j = (j + 1) & ctx->map_mask;
    ctx->map_keys[j] = n;
    ctx->map_slots[j] = slot;
    ctx->map_count++;
}

// visited slot for n, or (size_t)-1.
static size_t
astro_emit_map_find(const struct astro_emit_ctx *ctx, NODE *n)
{
    if (!ctx->map_keys) return (size_t)-1;
    size_t j = ((uintptr_t)n >> 4) & ctx->map_mask;
    while (ctx->map_keys[j]) {
        if (ctx->map_keys[j] == n) return ctx->map_slots[j];
        j = (j + 1) & ctx->map_mask;
    }
    return (size_t)-1;
}

static int
astro_emit_ctx_lookup(const struct astro_emit_ctx *ctx, NODE *n)
{
    size_t slot = astro_emit_map_find(ctx, n);
    return slot == (size_t)-1 ? -1 : ctx->visited[slot].id;
}

static bool
astro_emit_ctx_in_progress(const struct astro_emit_ctx *ctx, NODE *n)
{
    size_t slot = astro_emit_map_find(ctx, n);
    return slot == (size_t)-1 ? false : ctx->visited[slot].in_progress;
}

static void
astro_emit_ctx_grow_visited(struct astro_emit_ctx *ctx)
{
    if (ctx->visited_size >= ctx->visited_capa) {
        size_t capa = ctx->visited_capa == 0 ? 32 : ctx->visited_capa * 2;
        ctx->visited = realloc(ctx->visited, sizeof(*ctx->visited) * capa);
        if (!ctx->visited) { fprintf(stderr, "astro_emit: oom\n"); exit(1); }
        ctx->visited_capa = capa;
    }
}

// Recursive DFS collector: walks all NODE * fields of `n` and assigns
// post-order IDs.  Cycles are detected via the in_progress flag —
// re-entered nodes get NO id at the back-edge but are queued as fixups
// after the outer call returns.
//
// We don't have a generic "iterate over NODE * children" since each
// NODE_DEF has its own struct.  Instead, the EMIT_AST_<kind> functions
// emit a child reference for each NODE * operand; here we run them
// with a "collector" trampoline that records the child instead of
// emitting source text.  Implemented by overloading astro_emit_ast_c_child
// to look at ctx->in_collect_phase.

static void astro_emit_ctx_visit(struct astro_emit_ctx *ctx, NODE *n);

// Called from EMIT_AST_<kind> for each NODE * operand.  Defined here
// in the runtime; the generated node_emit_ast.c sees the macro below
// and skips its static fallback so this strong version is used.
#define ASTRO_EMIT_AST_C_CHILD_DEFINED 1
void
astro_emit_ast_c_child(FILE *fp, NODE *child)
{
    struct astro_emit_ctx *ctx = astro_emit_ast_active_ctx;
    if (!ctx) {
        // Recursive mode: nested ALLOC.
        astro_emit_ast_c(fp, child);
        return;
    }
    if (ctx->in_collect_phase) {
        // DFS pre-walk: recurse to populate visited[].
        if (child) astro_emit_ctx_visit(ctx, child);
        return;
    }
    // Emit phase.
    if (child == NULL) { fprintf(fp, "NULL"); return; }
    int id = astro_emit_ctx_lookup(ctx, child);
    if (id < 0) {
        // Should never happen — collect phase visited every reachable
        // NODE.  Defensive: emit NULL.
        fprintf(fp, "NULL");
        return;
    }
    if (astro_emit_ctx_in_progress(ctx, child)) {
        // Back-edge to a node currently on the DFS stack — its ALLOC
        // hasn't been emitted yet, so we can't reference _n[id] (slot
        // is zero at runtime when this code executes).  Emit NULL and
        // queue a fixup.
        fprintf(fp, "NULL");
        // Note: parent_id and parent are filled in by the caller of
        // EMIT_AST_<kind> after the ALLOC line is emitted.  field_path
        // we leave to the caller too (we don't know the parent's
        // operand name from here).  Fixup is queued externally — see
        // astro_emit_ctx_emit_node().
        // Actually: we have no caller context here to record which
        // operand slot this back-edge fills.  For now, the cycle
        // resolution is done by recording the entire (parent, child)
        // edge and relying on a per-kind walker to patch.  Since the
        // backslot detection isn't precise here, emit NULL and trust
        // the caller to record a fixup post-line.  See cycle_fixup
        // logic in astro_emit_ast_c_program.
        return;
    }
    fprintf(fp, "%s[%d]", ctx->arr, id);
}

static void
astro_emit_ctx_visit(struct astro_emit_ctx *ctx, NODE *n)
{
    if (n == NULL) return;
    int existing = astro_emit_ctx_lookup(ctx, n);
    if (existing >= 0) return;  // already visited (in this DFS), or in_progress

    // Push as in_progress before recursing into children.
    astro_emit_ctx_grow_visited(ctx);
    size_t my_slot = ctx->visited_size++;
    ctx->visited[my_slot].node = n;
    ctx->visited[my_slot].id = -1;       // assigned post-order
    ctx->visited[my_slot].in_progress = true;
    astro_emit_map_insert(ctx, n, my_slot);

    // Recurse into children by invoking EMIT_AST with the collect
    // trampoline active.  We discard the FILE * output; the
    // astro_emit_ast_c_child() collector callback above does the actual
    // recursion.
    if (n->head.kind && n->head.kind->emit_ast) {
        // Run the EMIT_AST function with a /dev/null-like sink.  We
        // don't actually need its textual output during collection;
        // we just need it to call astro_emit_ast_c_child for each
        // NODE * operand.
        FILE *sink = ctx->fp;            // any FILE * works; output ignored
        // Snapshot fp position is unnecessary — we write but caller
        // truncates fp before emit phase by writing to a separate
        // memstream during collect.  For simplicity, use a no-op file
        // (we'll later confirm fp behaviour is benign).
        (void)sink;
        // Use a scratch memstream so collect-phase scribbles don't
        // pollute the output FILE.
        char *scratch_buf = NULL;
        size_t scratch_len = 0;
        FILE *scratch = open_memstream(&scratch_buf, &scratch_len);
        if (scratch) {
            (*n->head.kind->emit_ast)(scratch, n);
            fclose(scratch);
            free(scratch_buf);
        }
    }

    // Post-order: assign ID now (after all children).
    ctx->visited[my_slot].id = ctx->next_id++;
    ctx->visited[my_slot].in_progress = false;
}

// Per-NODE emit: prefix with "_n[id] = " and append ";".  Used after
// collect-phase by astro_emit_ast_c_program.
static void
astro_emit_ctx_emit_node(struct astro_emit_ctx *ctx, FILE *fp, NODE *n)
{
    int id = astro_emit_ctx_lookup(ctx, n);
    fprintf(fp, "    %s[%d] = ", ctx->arr, id);
    // Run the EMIT_AST function with the emit-phase active.
    (*n->head.kind->emit_ast)(fp, n);
    fprintf(fp, ";\n");
    if (astro_emit_ast_node_extra) astro_emit_ast_node_extra(fp, ctx->arr, id, n);
}

// Public: write a full function definition for a self-contained AST
// builder that handles sharing and cycles.
//
// Layout of generated function:
//
//     NODE *<func_name>(void) {
//         static NODE *_n[N] = {0};
//         if (_n[ROOT]) return _n[ROOT];   // idempotent on re-call
//         _n[0] = ALLOC_node_num(1);
//         _n[1] = ALLOC_node_add(_n[0], NULL);
//         /* fixups for cycle back-edges */
//         _n[1]->u.node_add.rv = _n[2];
//         return _n[ROOT];
//     }
//
// Fixups for back-edges are NOT auto-emitted in this version because we
// don't carry per-operand-slot context through astro_emit_ast_c_child.
// Samples that exercise cycles (= recursive functions) must call
// astro_emit_ast_c_program_with_cycle_walker() and provide a callback,
// OR (simpler) defer back-edge resolution to a startup-time pass like
// callsite_resolve.  The naruby driver uses the latter.

// Look up an SD name for `n` in the framework's compile log (populated
// by astro_cs_compile when astro_cs_log_compiles is on).  Returns the
// SD function name (e.g. "SD_abcd") if `n`'s hash is known to be a
// real (non-empty) SD, NULL otherwise.  Implemented in
// astro_code_store.c via the compile_log accessors.
extern bool astro_cs_log_compiles;
extern uint32_t astro_cs_compile_log_size(void);
extern void     astro_cs_compile_log_get(uint32_t i, node_hash_t *out_hash,
                                         const char **out_name);

static const char *
astro_emit_lookup_sd(NODE *n)
{
    if (!n) return NULL;
    node_hash_t h = hash_node(n);
    uint32_t n_entries = astro_cs_compile_log_size();
    for (uint32_t i = 0; i < n_entries; i++) {
        node_hash_t eh;
        const char *en;
        astro_cs_compile_log_get(i, &eh, &en);
        if (eh == h) return en;
    }
    return NULL;
}

// wasm allows 50,000 locals per function and the C compiler spends a few per
// node, so the builder is emitted in parts of this many nodes.
#define ASTRO_EMIT_PART_NODES 1000

// "CTX *_ectx, int x" -> "_ectx, x"; "void" or "" -> "".  Only the shapes the
// samples actually pass (a type and a name) need to work.
#include <ctype.h>

static void
astro_emit_param_names(char *out, size_t cap, const char *params)
{
    out[0] = '\0';
    if (!params || strcmp(params, "void") == 0) return;
    size_t w = 0;
    const char *p = params;
    while (*p) {
        const char *const comma = strchr(p, ',');
        const char *end = comma ? comma : p + strlen(p);
        const char *q = end;                       // last identifier in this param
        while (q > p && !isalnum((unsigned char)q[-1]) && q[-1] != '_') q--;
        const char *b = q;
        while (b > p && (isalnum((unsigned char)b[-1]) || b[-1] == '_')) b--;
        if (q > b) {
            if (w && w + 2 < cap) { out[w++] = ','; out[w++] = ' '; }
            for (const char *r = b; r < q && w + 1 < cap; r++) out[w++] = *r;
        }
        if (!comma) break;
        p = comma + 1;
    }
    out[w < cap ? w : cap - 1] = '\0';
}

void
astro_emit_ast_c_program_params(FILE *fp, NODE *root,
                                const char *func_name,
                                const char *include_header,
                                const char *params)
{
    if (!params) params = "void";
    if (root == NULL) {
        fprintf(fp, "NODE *%s(%s) { return NULL; }\n", func_name, params);
        return;
    }
    char arr[160];
    snprintf(arr, sizeof(arr), "%s_nodes", func_name);   // one table per builder
    struct astro_emit_ctx ctx = { 0 };
    ctx.fp = fp;
    ctx.arr = arr;
    ctx.in_collect_phase = true;
    astro_emit_ast_active_ctx = &ctx;

    // Pass 1: DFS to populate visited[] and assign post-order IDs.
    astro_emit_ctx_visit(&ctx, root);

    int root_id = astro_emit_ctx_lookup(&ctx, root);

    fprintf(fp, "// Auto-generated by astro_emit_ast_c_program.\n");
    if (include_header) {
        fprintf(fp, "#include \"%s\"\n", include_header);
    }
    fprintf(fp, "\n");

    // Forward decls for every SD we'll patch into a node's dispatcher
    // pointer below.  ASTRO_SD_PROTO is provided by node_head.h, derived
    // by ASTroGen from the first NODE_DEF's signature.
    {
        // Dedup by name against the (small) set already emitted — the same SD
        // matches every visited node sharing its hash.
        const uint32_t log_n = astro_cs_compile_log_size();
        const char **seen = log_n ? calloc(log_n, sizeof(*seen)) : NULL;
        uint32_t n_seen = 0;
        for (size_t j = 0; j < ctx.visited_size; j++) {
            const char *sd = astro_emit_lookup_sd(ctx.visited[j].node);
            if (!sd) continue;
            bool dup = false;
            for (uint32_t k = 0; k < n_seen; k++) {
                if (strcmp(seen[k], sd) == 0) { dup = true; break; }
            }
            if (dup) continue;
            if (n_seen < log_n) seen[n_seen++] = sd;
            fprintf(fp, "ASTRO_SD_PROTO(%s);\n", sd);
#ifdef ASTRO_NODEHEAD_POOL
            fprintf(fp, "extern const uint8_t %s_desc[];\n", sd);
#endif
        }
        if (n_seen) fprintf(fp, "\n");
        free(seen);
    }

    // The node table is file-scope so the builder can be cut into parts: one
    // function per ASTRO_EMIT_PART_NODES nodes.  wasm caps a function at 50,000
    // locals and a prelude of a few thousand nodes goes past it (73,284 in
    // koruby's, 2026-09-07), so a single builder simply does not load there.
    fprintf(fp, "static NODE *%s[%zu];\n\n", ctx.arr, ctx.visited_size);

    // Pass 2: emit ALLOC line for each NODE, ordered by ID (post-order
    // ⇒ children before parents).  For nodes whose hash matches an SD
    // in the compile log, also patch in the SD dispatcher so the exe
    // doesn't need any runtime cs_load step.
    ctx.in_collect_phase = false;
    NODE **by_id = calloc((size_t)ctx.next_id, sizeof(*by_id));
    for (size_t j = 0; j < ctx.visited_size; j++) {
        if (ctx.visited[j].id >= 0) by_id[ctx.visited[j].id] = ctx.visited[j].node;
    }
    char args[256];
    astro_emit_param_names(args, sizeof(args), params);
    int nparts = 0;
    for (int id = 0; id < ctx.next_id; ) {
        fprintf(fp, "static void\n%s_part%d(%s)\n{\n", func_name, nparts, params);
        if (args[0]) fprintf(fp, "    (void)%s;\n", args);
        for (int k = 0; k < ASTRO_EMIT_PART_NODES && id < ctx.next_id; id++) {
            NODE *n = by_id[id];
            if (!n) continue;
            k++;
            astro_emit_ctx_emit_node(&ctx, fp, n);
            const char *sd = astro_emit_lookup_sd(n);
            if (sd) {
                fprintf(fp,
                        "    %s[%d]->head.dispatcher = (node_dispatcher_func_t)%s;\n",
                        ctx.arr, id, sd);
                fprintf(fp, "    %s[%d]->head.flags.is_specialized = true;\n", ctx.arr, id);
            }
        }
        fprintf(fp, "}\n\n");
        nparts++;
    }
#ifdef ASTRO_NODEHEAD_POOL
    // Pools last: the descriptor walks the whole subtree, so every child must
    // exist.  Chunked for the same reason as the builder itself.
    int npools = 0;
    bool any_pool = false;
    for (int id = 0; id < ctx.next_id; ) {
        fprintf(fp, "static void\n%s_pool%d(void)\n{\n", func_name, npools);
        for (int k = 0; k < ASTRO_EMIT_PART_NODES && id < ctx.next_id; id++) {
            NODE *n = by_id[id];
            const char *sd = n ? astro_emit_lookup_sd(n) : NULL;
            if (!sd) continue;
            k++;
            any_pool = true;
            fprintf(fp, "    astro_cs_pool_attach(%s[%d], %s_desc);\n", ctx.arr, id, sd);
        }
        fprintf(fp, "}\n\n");
        npools++;
    }
#endif
    fprintf(fp, "NODE *\n%s(%s)\n{\n", func_name, params);
    fprintf(fp, "    if (%s[%d]) return %s[%d];\n", ctx.arr, root_id, ctx.arr, root_id);
    for (int i = 0; i < nparts; i++)
        fprintf(fp, "    %s_part%d(%s);\n", func_name, i, args);
#ifdef ASTRO_NODEHEAD_POOL
    // A pool copies its holes' current values: the embedder may fill fields left empty by the ALLOCs first.
    if (any_pool) fprintf(fp, "#ifdef ASTRO_EMIT_BEFORE_POOLS\n    ASTRO_EMIT_BEFORE_POOLS(%s);\n#endif\n", args);
    for (int i = 0; i < npools; i++) fprintf(fp, "    %s_pool%d();\n", func_name, i);
#endif
    fprintf(fp, "    return %s[%d];\n", ctx.arr, root_id);
    fprintf(fp, "}\n");

    astro_emit_ast_active_ctx = NULL;
    free(by_id);
    free(ctx.map_keys);
    free(ctx.map_slots);
    free(ctx.visited);
    free(ctx.fixups);
}

void
astro_emit_ast_c_program(FILE *fp, NODE *root,
                         const char *func_name,
                         const char *include_header)
{
    astro_emit_ast_c_program_params(fp, root, func_name, include_header, NULL);
}
