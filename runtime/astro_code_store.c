// ASTro Code Store implementation
//
// #include this file from your node.c, AFTER #including astro_node.c.
//
// Two code variants coexist on disk:
//   - AOT: SD_<Horg>.c / SD_<Horg> symbols.  Profile-free compile.
//   - PGC: SD_<Hopt>.c / SD_<Hopt> symbols.  Profile-baked compile.
// They share `all.so`.  Load order: PGC (via hopt_index.txt key lookup)
// first, AOT fallback.
//
// Hosts without dlopen (wasm32-wasip1) get the same SDs linked statically
// into the module instead; see astro_cs_static_sd_lookup below.

#ifndef ASTRO_CS_NO_DLOPEN
#  ifdef __wasi__
#    define ASTRO_CS_NO_DLOPEN 1
#  else
#    define ASTRO_CS_NO_DLOPEN 0
#  endif
#endif

#if !ASTRO_CS_NO_DLOPEN
#include <dlfcn.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <inttypes.h>
#include "astro_code_store.h"

// Node-weaving loader (astro_loader.c).  Needs three things: the pool path (it
// reads the hole values from n->head.pool), an OS that can alias one mapping
// writable and executable (memfd; Linux), and an architecture backend
// (loader/arch_<isa>.h).  Any of them missing → pool path only, which is correct
// everywhere.
#include "loader/arch.h"
#if defined(ASTRO_NODEHEAD_POOL) && defined(__linux__) && !ASTRO_CS_NO_DLOPEN && ASTRO_ARCH_SUPPORTED
#define ASTRO_LOADER_SUPPORTED 1
#else
#define ASTRO_LOADER_SUPPORTED 0
#endif
#if ASTRO_LOADER_SUPPORTED
#include <dirent.h>
static char astro_ld_preload_dir[512];   // = ASTRO_CS_DIR_MAX (defined below)

// <store>/op.pack: every op/<SD>.o in one file, so the loader mmaps one file instead of open+read per weave.
// head, then n entries sorted by name, then the NUL-terminated names, then the objects (16-byte aligned).
// so_*: the store's all.so when the pack was written; the loader uses the pack only while all.so is still that one (a later bake changes it)
struct astro_op_pack_head { char magic[16]; uint64_t total; uint64_t so_size; uint64_t so_sec; uint64_t so_nsec; uint32_t count; uint32_t pad; };
struct astro_op_pack_ent { uint32_t name_off; uint32_t name_len; uint64_t obj_off; uint64_t obj_size; };
#define ASTRO_OP_PACK_MAGIC "ASTROPK1"
#endif

// ---------------------------------------------------------------------------
// Specialize dedup: tracks which hashes have been generated during a single
// astro_cs_compile() call to avoid emitting duplicate SD_ functions.
// ---------------------------------------------------------------------------

static struct {
    uint32_t size;
    uint32_t capa;
    node_hash_t *hashes;
    uint32_t *nholes;     // pool mode: hole count of the emitted SD (per hash)
    uint32_t nmarked;
    uint32_t marked_capa;
    NODE **marked;        // no_inline set by this compile's budget / cycle; undone at its end
} astro_spec_dedup;

// Signature kept at one argument: samples emit calls to this from their own
// specializers (naruby / baruby / baruby_precise all do).
static bool
astro_spec_dedup_has(node_hash_t h)
{
    for (uint32_t i = 0; i < astro_spec_dedup.size; i++) {
        if (astro_spec_dedup.hashes[i] == h) return true;
    }
    return false;
}

// Hole count recorded for an already-emitted SD (pool mode; 0 when absent).
__attribute__((unused))
static uint32_t
astro_spec_dedup_nholes(node_hash_t h)
{
    for (uint32_t i = 0; i < astro_spec_dedup.size; i++) {
        if (astro_spec_dedup.hashes[i] == h) return astro_spec_dedup.nholes[i];
    }
    return 0;
}

static void
astro_spec_dedup_add(node_hash_t h, uint32_t nholes)
{
    if (astro_spec_dedup.size >= astro_spec_dedup.capa) {
        uint32_t capa = astro_spec_dedup.capa == 0 ? 16 : astro_spec_dedup.capa * 2;
        astro_spec_dedup.hashes = realloc(astro_spec_dedup.hashes,
                                          sizeof(node_hash_t) * capa);
        astro_spec_dedup.nholes = realloc(astro_spec_dedup.nholes,
                                          sizeof(uint32_t) * capa);
        if (!astro_spec_dedup.hashes || !astro_spec_dedup.nholes) {
            fprintf(stderr, "astro_spec_dedup: out of memory\n");
            exit(1);
        }
        astro_spec_dedup.capa = capa;
    }
    astro_spec_dedup.nholes[astro_spec_dedup.size] = nholes;
    astro_spec_dedup.hashes[astro_spec_dedup.size++] = h;
}

#ifdef ASTRO_NODEHEAD_POOL
#define ASTRO_NODE_NHOLES(n) ((n)->head.nholes)
#else
#define ASTRO_NODE_NHOLES(n) 0U
#endif

static void
astro_spec_dedup_clear(void)
{
    astro_spec_dedup.size = 0;
}

// A later entry over the same subtree must not see this entry's budget / cycle cuts.
static void
astro_spec_mark_indirect(NODE *const n)
{
    if (n->head.flags.no_inline) return;   // an input mark (@noinline kind, language, plan) stays
    if (astro_spec_dedup.nmarked >= astro_spec_dedup.marked_capa) {
        const uint32_t capa = astro_spec_dedup.marked_capa == 0 ? 16 : astro_spec_dedup.marked_capa * 2;
        astro_spec_dedup.marked = realloc(astro_spec_dedup.marked, sizeof(NODE *) * capa);
        if (!astro_spec_dedup.marked) {
            fprintf(stderr, "astro_spec_mark_indirect: out of memory\n");
            exit(1);
        }
        astro_spec_dedup.marked_capa = capa;
    }
    astro_spec_dedup.marked[astro_spec_dedup.nmarked++] = n;
    n->head.flags.no_inline = true;
}

static void
astro_spec_unmark_all(void)
{
    for (uint32_t i = 0; i < astro_spec_dedup.nmarked; i++) {
        astro_spec_dedup.marked[i]->head.flags.no_inline = false;
    }
    astro_spec_dedup.nmarked = 0;
}

// ---------------------------------------------------------------------------
// SPECIALIZE: generate specialized code, dedup within a compile session
// ---------------------------------------------------------------------------

// Nodes one entry may still inline.  Past it a child stays an indirect call (as a
// recursion cycle does): a 20k-node literal table (unicode_normalize/tables.rb) made
// one 20 MB SD that cc1 took 8 min / 8.5 GB to build, for code that runs once.
// Ordinary entries stay far below (a few hundred nodes).
#define ASTRO_SPEC_NODE_BUDGET 4000u
#define ASTRO_SD_MAX_HOLES 20000u   // an entry past this is not baked (see astro_cs_compile)
static uint32_t astro_spec_budget;

// the embedder's profile says this node is cold — leave it to its dispatcher, as the budget does.
#ifndef ASTRO_SPEC_SKIP
#define ASTRO_SPEC_SKIP(n) false
#endif
// profile spec §6: an embedder's ASTRO_SPEC_PLAN fixes a keyed entry's no_inline choices before its key; SPECIALIZE then only reads them.
#ifdef ASTRO_SPEC_PLAN
static bool astro_spec_planned;
#else
#define astro_spec_planned false
#define ASTRO_SPEC_PLANNED_IND(n) false
#endif
// n goes indirect: SPECIALIZE and a specializer that walks a chain inline must judge alike, or Hopt and the SD disagree.
#define ASTRO_SPEC_INDIRECT(n) (astro_spec_planned ? ASTRO_SPEC_PLANNED_IND(n) : (astro_spec_budget == 0 || ASTRO_SPEC_SKIP(n)))

void
SPECIALIZE(FILE *fp, NODE *n)
{
    if (n && n->head.kind->specializer) {
        // Dedup key matches the SD_ name the specializer will emit: Hopt
        // under PGC mode, Horg otherwise.  Mixing would let two nodes with
        // identical Horg but different Hopt collapse into one emission —
        // wrong, since their generated bodies differ (baked prologue etc.).
        node_hash_t h = astro_cs_use_hopt_name ? HOPT(n) : HASH(n);

        if (astro_spec_dedup_has(h)) {
            // already generated in this compile session
            // but still need to set dispatcher_name for this node instance
            n->head.dispatcher_name = alloc_dispatcher_name(n);
#ifdef ASTRO_NODEHEAD_POOL
            n->head.nholes = astro_spec_dedup_nholes(h);   // parent reserves the same range
#endif
        }
        else if (n->head.flags.is_specializing) {
            // Cycle break: this node's specializer is already on the
            // stack via a parent (mutual or self recursion).  We can't
            // emit an inline reference because the SD_ name isn't
            // known yet, so flip no_inline=true and let DISPATCHER_NAME
            // emit a runtime `n->head.dispatcher` indirection.  The
            // pointer will be patched in by astro_cs_load when the
            // outer specialization eventually loads its SD_.
            astro_spec_mark_indirect(n);
        }
        else if (ASTRO_SPEC_INDIRECT(n)) {
            astro_spec_mark_indirect(n);
        }
        else {
            astro_spec_budget--;
            n->head.flags.is_specializing = true;
            (*n->head.kind->specializer)(fp, n, false);
            n->head.flags.is_specializing = false;

            astro_spec_dedup_add(h, ASTRO_NODE_NHOLES(n));
        }
    }
}

// ---------------------------------------------------------------------------
// Per-process SD compile log (--generate-executable support)
// ---------------------------------------------------------------------------
//
// Append-only record of `(hash, "SD_<hash>")` pairs for every public SD
// astro_cs_compile sees in this process — whether freshly emitted or
// already-on-disk cache hits.  The exe-build helper iterates this list
// to know which SD_*.c files to link.  Empty SDs (e.g. `@noinline`
// nodes whose specializer emits no body) are NOT recorded — those
// files are unlinked immediately so the cache never points to them.
//
// Off by default (recording costs memory and is irrelevant for the
// REPL / JIT / dlopen paths).  The exe builder turns it on by setting
// astro_cs_log_compiles=true before its bake pass.

struct astro_cs_compile_entry {
    node_hash_t hash;
    char name[64];               // "SD_<hash>" or "PGSD_<hash>"
};

static struct {
    struct astro_cs_compile_entry *entries;
    uint32_t size;
    uint32_t capa;
} astro_cs_compile_log;

bool astro_cs_log_compiles = false;

static void
astro_cs_compile_log_add(node_hash_t h, const char *name)
{
    if (!astro_cs_log_compiles) return;
    // Dedup: same SD hash ⇒ same compiled body ⇒ same symbol.
    for (uint32_t i = 0; i < astro_cs_compile_log.size; i++) {
        if (astro_cs_compile_log.entries[i].hash == h) return;
    }
    if (astro_cs_compile_log.size >= astro_cs_compile_log.capa) {
        uint32_t capa = astro_cs_compile_log.capa == 0 ? 8 :
                        astro_cs_compile_log.capa * 2;
        astro_cs_compile_log.entries =
            realloc(astro_cs_compile_log.entries,
                    sizeof(struct astro_cs_compile_entry) * capa);
        if (!astro_cs_compile_log.entries) {
            fprintf(stderr, "astro_cs: oom (compile log)\n");
            exit(1);
        }
        astro_cs_compile_log.capa = capa;
    }
    struct astro_cs_compile_entry *e =
        &astro_cs_compile_log.entries[astro_cs_compile_log.size++];
    e->hash = h;
    snprintf(e->name, sizeof(e->name), "%s", name);
}

void
astro_cs_reset_compile_log(void)
{
    astro_cs_compile_log.size = 0;
}

// Public accessors for the exe-build helper.
uint32_t
astro_cs_compile_log_size(void)
{
    return astro_cs_compile_log.size;
}

void
astro_cs_compile_log_get(uint32_t i, node_hash_t *out_hash, const char **out_name)
{
    if (i >= astro_cs_compile_log.size) {
        if (out_hash) *out_hash = 0;
        if (out_name) *out_name = NULL;
        return;
    }
    if (out_hash) *out_hash = astro_cs_compile_log.entries[i].hash;
    if (out_name) *out_name = astro_cs_compile_log.entries[i].name;
}

// ---------------------------------------------------------------------------
// Code Store: state
// ---------------------------------------------------------------------------

#define ASTRO_CS_DIR_MAX 512
#define ASTRO_CS_PATH_MAX 1024

// Join dir and filename into buf. Returns buf.
static char *
astro_cs_path(char *buf, size_t bufsz, const char *dir, const char *file)
{
    snprintf(buf, bufsz, "%.*s/%s", (int)(bufsz / 2), dir, file);
    return buf;
}

static struct astro_cs_state {
    char store_dir[ASTRO_CS_DIR_MAX];
    char src_dir[ASTRO_CS_DIR_MAX];   // where node.h, node_eval.c live
    void *all_handle;                 // dlopen handle for current all.so
    void *preload_handle;             // optional fallback .so (fixed prelude SDs);
                                      // searched when all.so lacks a symbol
    unsigned int reload_gen;          // pathname generation counter — see
                                      // astro_cs_reload for the rationale.
    uint64_t pending_version;         // store dir not created yet: the version file to write
                                      // once something is stored (a plain run leaves no dir)
    const void *op_for;               // the all_handle store_op was taken for (a reload rechecks)
    bool store_op;                    // store_dir/op exists (the loader looks there first)
} astro_cs;

// Statically-linked SD table.  A build that cannot dlopen (wasm) — or one that
// simply prefers a self-contained binary — links a generated translation unit
// defining this function; the weak default below means every other build is
// unaffected.  Consulted before the .so handles so a baked-in SD wins.
__attribute__((weak)) node_dispatcher_func_t
astro_cs_static_sd_lookup(const char *sym)
{
    (void)sym;
    return NULL;
}

__attribute__((weak)) uint32_t
astro_cs_static_sd_count(void)
{
    return 0;
}

#if !ASTRO_CS_NO_DLOPEN && defined(__linux__) && defined(__GLIBC__)
// A store's SD_ / PGSD_ symbols, looked up in the .so's own DT_GNU_HASH (all.so is linked --hash-style=gnu): a
// dlsym per bound body was a fifth of a startup that binds the ~5,700 prelude bodies, and copying the symbol
// table into a table of our own cost 45 ns per symbol at startup (railsbench 64k symbols: 3 ms).
#include <link.h>
#ifndef RTLD_DI_LINKMAP
#define RTLD_DI_LINKMAP 2
int dlinfo(void *restrict handle, int request, void *restrict arg);   // _GNU_SOURCE is the host's to set
#endif
#define ASTRO_CS_GNUHASH 1
struct astro_cs_gnuhash {
    const void *handle;               // the handle read (NULL: none yet)
    bool ok;                          // false: no DT_GNU_HASH (or ASTRO_CS_NO_SYMIDX), ask dlsym
    uintptr_t base;
    const ElfW(Sym) *sym;
    const char *str;
    const ElfW(Half) *versym;
    const ElfW(Addr) *bloom;
    const uint32_t *buckets, *chains;
    uint32_t nbuckets, symoffset, bloom_size, bloom_shift;
};
static struct astro_cs_gnuhash astro_cs_gnuhash_all, astro_cs_gnuhash_pre;

static uintptr_t
astro_cs_dyn_ptr(const struct link_map *const lm, const ElfW(Dyn) *const d)
{
    // glibc relocates these in place on most targets; one that keeps them read-only leaves the offset
    return d->d_un.d_ptr < lm->l_addr ? lm->l_addr + d->d_un.d_ptr : d->d_un.d_ptr;
}

static void
astro_cs_gnuhash_open(struct astro_cs_gnuhash *const g, void *const handle)
{
    *g = (struct astro_cs_gnuhash){ .handle = handle };
    struct link_map *lm = NULL;
    if (getenv("ASTRO_CS_NO_SYMIDX") || dlinfo(handle, RTLD_DI_LINKMAP, &lm) != 0 || !lm) return;
    const uint32_t *gnu = NULL;
    for (const ElfW(Dyn) *d = lm->l_ld; d->d_tag != DT_NULL; d++) {
        switch (d->d_tag) {
        case DT_SYMTAB:   g->sym = (const ElfW(Sym) *)astro_cs_dyn_ptr(lm, d); break;
        case DT_STRTAB:   g->str = (const char *)astro_cs_dyn_ptr(lm, d); break;
        case DT_VERSYM:   g->versym = (const ElfW(Half) *)astro_cs_dyn_ptr(lm, d); break;
        case DT_GNU_HASH: gnu = (const uint32_t *)astro_cs_dyn_ptr(lm, d); break;
        default: break;
        }
    }
    if (!g->sym || !g->str || !gnu || gnu[0] == 0 || gnu[2] == 0 || (gnu[2] & (gnu[2] - 1)) != 0) return;
    g->base = lm->l_addr;
    g->nbuckets = gnu[0]; g->symoffset = gnu[1]; g->bloom_size = gnu[2]; g->bloom_shift = gnu[3];
    g->bloom = (const ElfW(Addr) *)(gnu + 4);
    g->buckets = (const uint32_t *)(g->bloom + g->bloom_size);
    g->chains = g->buckets + g->nbuckets;
    g->ok = true;
}

// Bloom, bucket, chain, as ld.so does for an unversioned lookup.  *out = NULL: not in this object.
static void
astro_cs_gnuhash_find(const struct astro_cs_gnuhash *const g, const char *const name, const void **const out)
{
    *out = NULL;
    uint32_t h = 5381;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) h = h * 33 + *p;
    const unsigned W = sizeof(ElfW(Addr)) * 8;
    const ElfW(Addr) w = g->bloom[(h / W) & (g->bloom_size - 1)];
    if (!((w >> (h % W)) & (w >> ((h >> g->bloom_shift) % W)) & 1)) return;
    uint32_t i = g->buckets[h % g->nbuckets];
    if (i < g->symoffset) return;
    for (;; i++) {
        const uint32_t c = g->chains[i - g->symoffset];
        if ((c | 1) == (h | 1)) {
            const ElfW(Sym) *const s = &g->sym[i];
            if (s->st_shndx != SHN_UNDEF && ELF64_ST_BIND(s->st_info) != STB_LOCAL
                && !(g->versym && (g->versym[i] & 0x8000)) && strcmp(g->str + s->st_name, name) == 0) {
                // ld.so: an absolute symbol's value is its address
                *out = (const void *)(s->st_shndx == SHN_ABS ? (uintptr_t)s->st_value : g->base + s->st_value);
                return;
            }
        }
        if (c & 1) return;
    }
}
#endif

// dlsym on a store's handle, through its DT_GNU_HASH when it has one
static const void *
astro_cs_handle_sym(void *const handle, const char *const sym, const bool preload)
{
#if ASTRO_CS_NO_DLOPEN
    (void)handle; (void)sym; (void)preload;
    return NULL;
#else
    if (!handle) return NULL;
#ifdef ASTRO_CS_GNUHASH
    struct astro_cs_gnuhash *const g = preload ? &astro_cs_gnuhash_pre : &astro_cs_gnuhash_all;
    if (g->handle != handle) astro_cs_gnuhash_open(g, handle);
    if (g->ok) {
        const void *p;
        astro_cs_gnuhash_find(g, sym, &p);
        return p;
    }
#else
    (void)preload;
#endif
    return dlsym(handle, sym);
#endif
}

// Resolve an SD_/PGSD_ symbol against the static table, then the primary
// all.so, falling back to the optional preload handle.  All may be absent.
static node_dispatcher_func_t
astro_cs_dlsym(const char *sym)
{
    node_dispatcher_func_t func = astro_cs_static_sd_lookup(sym);
    if (!func) func = (node_dispatcher_func_t)(uintptr_t)astro_cs_handle_sym(astro_cs.all_handle, sym, false);
    if (!func) func = (node_dispatcher_func_t)(uintptr_t)astro_cs_handle_sym(astro_cs.preload_handle, sym, true);
    return func;
}

static uint64_t astro_cs_ld_calls, astro_cs_ld_unbaked;   // astro_cs_load outcomes, reported by ASTRO_LD_STATS (loader.c)

#if ASTRO_LOADER_SUPPORTED
// Arena placement.  Below 4 GB (default) the host is out of rel32 range, so
// host calls go through a per-instance GOT slot; ASTRO_LD_NEAR=1 puts the arena
// beside the host instead and keeps the calls direct.  Measured on optcarrot
// (sp4): no speed difference (229.7 vs 228.2 fps median, cycles the other way),
// so the default is the one that does not depend on landing next to the host.
// Near is 9% smaller in instance bytes, which is why it stays available.
// The choice has to agree between the bake (which picks the flags) and the load.
// Try to place the arena next to the host so its calls are direct; ASTRO_LD_NEAR=0
// skips that and takes any page, which the stub path makes correct (and is how
// the fallback gets tested).
static bool
astro_ld_arena_near(void)
{
    const char *const e = getenv("ASTRO_LD_NEAR");
    return !(e && e[0] && strcmp(e, "0") == 0);
}

// Loader-only store: all.so carries only the SD names (which shapes are baked); the
// code and its descriptor live in op/<SD>.o, woven per node.  Two separate questions:
//   - what to bake here.  The loader is the better path where it exists, so a
//     backend that supports it bakes loader-only; ASTRO_CS_LOADER_ONLY=0 opts
//     back to the pool build.
//   - what the store at hand actually is.  That is the marker it carries, and
//     it is what the bind path and the embedder's weaving policy must follow —
//     a pool store stays a pool store no matter what this process would bake.
static int astro_cs_loader_only;          // the store's own kind

static bool
astro_cs_bake_loader_only(void)
{
    const char *const e = getenv("ASTRO_CS_LOADER_ONLY");
    return (e && e[0]) ? strcmp(e, "0") != 0 : true;
}

bool
astro_cs_is_loader_only(void)
{
    return astro_cs_loader_only != 0;
}
#else
bool astro_cs_is_loader_only(void) { return false; }
#endif

#ifdef ASTRO_NODEHEAD_POOL
// Pool mode: SD_<h>_desc lives next to SD_<h>.  A statically linked table
// may provide it too (weak default: none).
__attribute__((weak)) const uint8_t *
astro_cs_static_desc_lookup(const char *sym)
{
    (void)sym;
    return NULL;
}

// A loader-only all.so has the SD_<h>_desc names and no bytes behind them (absolute symbols); it says so with
// this symbol.  Its descriptors are in op/<SD>.o.
static bool
astro_cs_names_only(void *const handle, const bool preload)
{
    static const void *seen[2];
    static bool names_only[2];
    if (seen[preload] != handle) {
        seen[preload] = handle;
        names_only[preload] = handle && astro_cs_handle_sym(handle, "astro_cs_names_only", preload) != NULL;
    }
    return names_only[preload];
}

// The shape's descriptor lives next to its dispatcher, as data (pool stores, static tables).
static const uint8_t *
astro_cs_dlsym_desc(const char *sd_sym)
{
    char sym[160];
    snprintf(sym, sizeof(sym), "%s_desc", sd_sym);
    const uint8_t *d = astro_cs_static_desc_lookup(sym);
    if (!d && !astro_cs_names_only(astro_cs.all_handle, false))
        d = (const uint8_t *)astro_cs_handle_sym(astro_cs.all_handle, sym, false);
    if (!d && !astro_cs_names_only(astro_cs.preload_handle, true))
        d = (const uint8_t *)astro_cs_handle_sym(astro_cs.preload_handle, sym, true);
    return d;
}

// Is there a baked SD of this name: its descriptor's name, bytes or not.
__attribute__((unused))
static bool
astro_cs_sd_baked(const char *sd_sym)
{
    char sym[160];
    snprintf(sym, sizeof(sym), "%s_desc", sd_sym);
    return astro_cs_static_desc_lookup(sym) || astro_cs_handle_sym(astro_cs.all_handle, sym, false)
        || astro_cs_handle_sym(astro_cs.preload_handle, sym, true);
}

// Replay a shape's descriptor against one node (see astro_node.c for the ops).
// Returns the number of holes written; with pool == NULL it only counts.
uint32_t
astro_hole_walk(const NODE *n, const uint8_t *d, astro_hole_t *pool)
{
    enum { H_END = 0, H_EMIT, H_ADDR, H_DOWN, H_DOWN_AT, H_UP, H_EMIT_AT };
    const uint32_t nholes = (uint32_t)d[0] | ((uint32_t)d[1] << 8)
                          | ((uint32_t)d[2] << 16) | ((uint32_t)d[3] << 24);
    if (!pool) return nholes;
    const uint32_t depth = (uint32_t)d[4] | ((uint32_t)d[5] << 8);
    const NODE *fixed[32];
    const NODE **const stack = depth <= 32 ? fixed : malloc(sizeof(*stack) * depth);
    if (!stack) { fprintf(stderr, "astro_hole_walk: out of memory\n"); exit(1); }
    uint32_t sp = 0, k = 0;
    d += 6;
    // a descriptor that disagrees with its own header is a broken store: stop before overrunning
#define ASTRO_HOLE_CHECK(c) do { if (!(c)) { fprintf(stderr, "astro_hole_walk: descriptor overruns its header (%s)\n", #c); abort(); } } while (0)
    for (;;) {
        const uint8_t op = *d++;
        if (op == H_END) break;
        const uint32_t off = (uint32_t)d[0] | ((uint32_t)d[1] << 8);
        switch (op) {
        case H_EMIT: {
            d += 2;
            const uint8_t size = *d++;
            const char *const f = (const char *)n + off;
            astro_hole_t v = 0;
            switch (size) {
            case 1: v = *(const uint8_t *)f; break;
            case 2: v = *(const uint16_t *)f; break;
            case 4: v = *(const uint32_t *)f; break;
            default: memcpy(&v, f, 8); break;
            }
            ASTRO_HOLE_CHECK(k < nholes);
            pool[k++] = v;
            break;
        }
        case H_ADDR:
            d += 2;
            ASTRO_HOLE_CHECK(k < nholes);
            pool[k++] = (astro_hole_t)(uintptr_t)((const char *)n + off);
            break;
        case H_DOWN:
            d += 2;
            ASTRO_HOLE_CHECK(sp < depth);
            stack[sp++] = n;
            n = *(NODE *const *)((const char *)n + off);
            break;
        case H_DOWN_AT: {
            const uint32_t idx = (uint32_t)d[2] | ((uint32_t)d[3] << 8);
            d += 4;
            ASTRO_HOLE_CHECK(sp < depth);
            stack[sp++] = n;
            n = (*(NODE *const *const *)((const char *)n + off))[idx];
            break;
        }
        case H_EMIT_AT: {
            const uint32_t idx = (uint32_t)d[2] | ((uint32_t)d[3] << 8);
            d += 4;
            ASTRO_HOLE_CHECK(k < nholes);
            pool[k++] = (astro_hole_t)(uintptr_t)
                (*(void *const *const *)((const char *)n + off))[idx];
            break;
        }
        case H_UP:
            n = stack[--sp];
            break;
        default:
            fprintf(stderr, "astro_hole_walk: bad opcode %u (corrupt code store?)\n", op);
            abort();
        }
    }
    if (stack != fixed) free((void *)stack);
    return k;
}
#undef ASTRO_HOLE_CHECK

void
astro_cs_pool_attach(NODE *n, const uint8_t *desc)
{
    const uint32_t cnt = astro_hole_walk(n, desc, NULL);
    n->head.nholes = cnt;          // consuming runs never ran SPECIALIZE; the
                                   // loader bounds-checks hole indices with this
    astro_hole_t *pool = malloc(sizeof(*pool) * (cnt ? cnt : 1));
    if (!pool) {
        fprintf(stderr, "astro_cs_pool_attach: out of memory\n");
        exit(1);
    }
    astro_hole_walk(n, desc, pool);
    n->head.pool = pool;
}

// Bind the SD found as `sd_sym` to n together with its pool.  An SD without
// its _desc is a broken store (built by a pre-pool binary): fail loudly rather
// than run it with pool == NULL.  The pool is installed before the dispatcher
// (the caller's next store); rebinding is not atomic, so — as with the
// dispatcher swap itself — a node must not be rebound to a differently shaped
// SD while another thread may be executing it.
static void
astro_cs_bind_pool(NODE *n, const char *sd_sym)
{
    const uint8_t *const desc = astro_cs_dlsym_desc(sd_sym);
    if (!desc) {
        fprintf(stderr, "astro_cs_load: %s has no %s_desc (stale code store?)\n", sd_sym, sd_sym);
        abort();
    }
    astro_cs_pool_attach(n, desc);
}
#else
#define astro_cs_bind_pool(n, sym) ((void)0)
#endif

void
astro_cs_set_preload(const char *path)
{
#if ASTRO_CS_NO_DLOPEN
    (void)path;
#else
    // Mirror the all_handle policy: never dlclose (already-specialized nodes may
    // hold pointers into the image).  set_preload runs once at startup before any
    // dispatch swap, so simply (re)opening is safe.
    astro_cs.preload_handle = path ? dlopen(path, RTLD_LAZY) : NULL;
#endif
#if ASTRO_LOADER_SUPPORTED
    // The loader looks for op/<SD>.o next to the preload .so as well.
    astro_ld_preload_dir[0] = 0;
    if (path) {
        const char *const slash = strrchr(path, '/');
        if (slash && (size_t)(slash - path) < sizeof(astro_ld_preload_dir))
            snprintf(astro_ld_preload_dir, sizeof(astro_ld_preload_dir), "%.*s", (int)(slash - path), path);
    }
    // A loader-only preload store settles it for the process: its SDs have no
    // dispatchers either, so they must be woven the same way.
    if (astro_ld_preload_dir[0]) {
        char marker[ASTRO_CS_PATH_MAX];
        astro_cs_path(marker, sizeof(marker), astro_ld_preload_dir, "loader_only");
        FILE *const mf = fopen(marker, "r");
        if (mf) { astro_cs_loader_only = 1; fclose(mf); }
    }
#endif
}

bool
astro_cs_preload_has(NODE *n)
{
#if ASTRO_CS_NO_DLOPEN
    (void)n;
    return false;
#else
    if (!astro_cs.preload_handle || !n || !n->head.kind->specializer) return false;
    char sym[160];
    snprintf(sym, sizeof(sym), "SD_%lx", (unsigned long)hash_node(n));
    if (astro_cs_handle_sym(astro_cs.preload_handle, sym, true)) return true;
    snprintf(sym + strlen(sym), sizeof(sym) - strlen(sym), "_desc");
    return astro_cs_handle_sym(astro_cs.preload_handle, sym, true) != NULL;
#endif
}

// ---------------------------------------------------------------------------
// Hopt index: (Horg, file, line) → Hopt
// Populated by astro_cs_compile(entry, file) in PGC mode; persisted to
// hopt_index.txt.  Read at init so the next process can find a baked SD_
// for an entry it has just parsed.
// ---------------------------------------------------------------------------

struct hopt_entry {
    node_hash_t key;   // hash_merge(Horg, hash(file, line))
    node_hash_t hopt;
    bool used;
};

// Open addressing, linear probing, power-of-two capacity: one lookup per loaded
// entry, so a linear scan was O(entries x index) at startup (railsbench: 4% of cycles).
static struct {
    struct hopt_entry *entries;
    uint32_t size;
    uint32_t capa;
} astro_cs_hopt_index;

static node_hash_t
hopt_index_key(node_hash_t horg, const char *file, int32_t line)
{
    node_hash_t fl = hash_merge(hash_cstr(file ? file : ""),
                                hash_uint32((uint32_t)line));
    return hash_merge(horg, fl);
}

static struct hopt_entry *
hopt_index_slot(struct hopt_entry *const tab, const uint32_t capa, const node_hash_t key)
{
    const uint32_t mask = capa - 1;
    uint32_t i = (uint32_t)(key ^ (key >> 32)) & mask;
    while (tab[i].used && tab[i].key != key) i = (i + 1) & mask;
    return &tab[i];
}

static bool
hopt_index_lookup(node_hash_t key, node_hash_t *hopt_out)
{
    if (astro_cs_hopt_index.capa == 0) return false;
    const struct hopt_entry *const e = hopt_index_slot(astro_cs_hopt_index.entries, astro_cs_hopt_index.capa, key);
    if (!e->used) return false;
    *hopt_out = e->hopt;
    return true;
}

uint32_t astro_cs_hopt_index_count(void) { return astro_cs_hopt_index.size; }

void
astro_cs_hopt_index_reset(void)
{
    free(astro_cs_hopt_index.entries);
    astro_cs_hopt_index.entries = NULL;
    astro_cs_hopt_index.size = astro_cs_hopt_index.capa = 0;
    if (astro_cs.store_dir[0] == '\0') return;
    char path[ASTRO_CS_PATH_MAX];
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "hopt_index.txt");
    if (unlink(path) != 0 && errno != ENOENT) fprintf(stderr, "hopt_index: cannot remove %s\n", path);
}

// Insert or overwrite: the file is append-only, so a later line (a re-bake) wins.
static void
hopt_index_add_mem(node_hash_t key, node_hash_t hopt)
{
    if ((astro_cs_hopt_index.size + 1) * 2 > astro_cs_hopt_index.capa) {
        const uint32_t capa = astro_cs_hopt_index.capa == 0 ? 1024 : astro_cs_hopt_index.capa * 2;
        struct hopt_entry *const tab = calloc(capa, sizeof(struct hopt_entry));
        if (!tab) {
            fprintf(stderr, "hopt_index: out of memory\n");
            exit(1);
        }
        for (uint32_t i = 0; i < astro_cs_hopt_index.capa; i++)
            if (astro_cs_hopt_index.entries[i].used)
                *hopt_index_slot(tab, capa, astro_cs_hopt_index.entries[i].key) = astro_cs_hopt_index.entries[i];
        free(astro_cs_hopt_index.entries);
        astro_cs_hopt_index.entries = tab;
        astro_cs_hopt_index.capa = capa;
    }
    struct hopt_entry *const e = hopt_index_slot(astro_cs_hopt_index.entries, astro_cs_hopt_index.capa, key);
    if (!e->used) astro_cs_hopt_index.size++;
    e->key = key;
    e->hopt = hopt;
    e->used = true;
}

static void
hopt_index_load_file(void)
{
    if (astro_cs.store_dir[0] == '\0') return;
    char path[ASTRO_CS_PATH_MAX];
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "hopt_index.txt");
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    unsigned long key, hopt;
    while (fscanf(fp, "%lx %lx", &key, &hopt) == 2) {
        hopt_index_add_mem((node_hash_t)key, (node_hash_t)hopt);
    }
    fclose(fp);
}

static void
hopt_index_append_file(node_hash_t key, node_hash_t hopt)
{
    if (astro_cs.store_dir[0] == '\0') return;
    char path[ASTRO_CS_PATH_MAX];
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "hopt_index.txt");
    FILE *fp = fopen(path, "a");
    if (!fp) return;
    fprintf(fp, "%lx %lx\n", (unsigned long)key, (unsigned long)hopt);
    fclose(fp);
}

// ---------------------------------------------------------------------------
// astro_cs_init: load all.so from store_dir
// ---------------------------------------------------------------------------

// Resolve dir to absolute path and store into buf.
static void
astro_cs_resolve_dir(char *buf, size_t bufsz, const char *dir)
{
    if (!dir) return;
    if (dir[0] == '/') {
        snprintf(buf, bufsz, "%s", dir);
    }
    else {
        char *cwd = getcwd(NULL, 0);
        if (cwd) {
            snprintf(buf, bufsz, "%s/%s", cwd, dir);
            free(cwd);
        }
        else {
            snprintf(buf, bufsz, "%s", dir);
        }
    }
}

// Pool mode changes the SD source (HOLE_* / SD_<h>_desc) and the NodeHead ABI,
// and astro_cs_compile reuses an on-disk SD_<h>.c by hash alone — so stamp the
// store format into the version: a pre-pool store is cleared even when the
// host passes version 0 (koruby's program store), instead of aborting at load
// on a missing _desc.
static uint64_t
astro_cs_effective_version(uint64_t version)
{
#ifdef ASTRO_NODEHEAD_POOL
    return version ^ 0x504F4F4C00000003ULL;   // "POOL" format salt, never 0; 2: op/<SD>.o carries its descriptor, 3: names-only all.so
#else
    return version;
#endif
}

// Check if version has changed since last compile. If so, clear the store.
// version = 0 means skip check.
static void
astro_cs_check_version(uint64_t current)
{
    if (current == 0) return;

    char version_path[ASTRO_CS_PATH_MAX];
    astro_cs_path(version_path, sizeof(version_path),
                  astro_cs.store_dir, "version");

    // Read saved version
    uint64_t saved = 0;
    FILE *fp = fopen(version_path, "r");
    if (fp) {
        if (fscanf(fp, "%" SCNx64, &saved) != 1) saved = 0;
        fclose(fp);
    }

    if (saved == current) return; // up to date
    if (saved == 0 && access(astro_cs.store_dir, F_OK) != 0) {   // no store at all: create it on the first write
        astro_cs.pending_version = current;
        return;
    }

    // Version mismatch: clear everything a build of another version made.  od/ op/ loader_only (a loader-only
    // bake) and pch/ too: left behind, a newer binary read the old descriptors (sp4 2026-10-30, a prelude method
    // came out with an empty name).
    char path[ASTRO_CS_PATH_MAX];
    char cmd[ASTRO_CS_PATH_MAX + 16];
    static const char *const dirs[] = { "c", "o", "od", "op", "pch" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        astro_cs_path(path, sizeof(path), astro_cs.store_dir, dirs[i]);
        snprintf(cmd, sizeof(cmd), "rm -rf %s", path);
        (void)!system(cmd);
    }
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "all.so");
    remove(path);
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "loader_only");
    remove(path);
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "op.pack");
    remove(path);
    
    // Save new version
    mkdir(astro_cs.store_dir, 0755);
    fp = fopen(version_path, "w");
    if (fp) {
        fprintf(fp, "%" PRIx64 "\n", current);
        fclose(fp);
    }
}

bool
astro_cs_store_version_matches(const char *store_dir, uint64_t version)
{
    if (version == 0) return false;
    const char *const store_env = getenv("ASTRO_CS_STORE_DIR");
    if (store_env && store_env[0]) store_dir = store_env;
    if (!store_dir) return false;
    char dir[ASTRO_CS_DIR_MAX], path[ASTRO_CS_PATH_MAX];
    astro_cs_resolve_dir(dir, ASTRO_CS_DIR_MAX, store_dir);
    astro_cs_path(path, sizeof(path), dir, "version");
    FILE *const fp = fopen(path, "r");
    if (!fp) return false;
    uint64_t saved = 0;
    if (fscanf(fp, "%" SCNx64, &saved) != 1) saved = 0;
    fclose(fp);
    return saved == astro_cs_effective_version(version);
}

void
astro_cs_init(const char *store_dir, const char *src_dir, uint64_t version)
{
    // ASTRO_CS_STORE_DIR redirects the whole store.  Needed when the process
    // can't write where the binary lives (wasm sandbox: the store is a mount
    // the host later compiles from), useful anywhere for out-of-tree builds.
    const char *store_env = getenv("ASTRO_CS_STORE_DIR");
    if (store_env && store_env[0]) store_dir = store_env;
    astro_cs_resolve_dir(astro_cs.store_dir, ASTRO_CS_DIR_MAX, store_dir);

    // Environment variable overrides src_dir argument
    const char *env = getenv("ASTRO_CS_SRC_DIR");
    astro_cs_resolve_dir(astro_cs.src_dir, ASTRO_CS_DIR_MAX, env ? env : src_dir);

    // Check version and clear stale cache
    if (store_dir) {
        astro_cs_check_version(astro_cs_effective_version(version));
    }

    if (store_dir) {
        // Try to load all.so.  Cached path stops here — no fork+exec, no
        // directory walk.  Cleanup of stale all.<N>.so generations is the
        // responsibility of whoever calls astro_cs_reload (since they're
        // the one creating new generations); see astro_cs_sweep_old_gens.
#if !ASTRO_CS_NO_DLOPEN
        char path[ASTRO_CS_PATH_MAX];
        astro_cs_path(path, sizeof(path), astro_cs.store_dir, "all.so");
        astro_cs.all_handle = dlopen(path, RTLD_LAZY);
        // NULL is fine: no all.so yet
#endif

        // Read hopt_index.txt (PGC lookup table).  Missing file is fine.
        hopt_index_load_file();

#if ASTRO_LOADER_SUPPORTED
        // The store says whether it was baked loader-only; the env var is how
        // a bake turns that on in the first place.
        char marker[ASTRO_CS_PATH_MAX];
        astro_cs_path(marker, sizeof(marker), astro_cs.store_dir, "loader_only");
        FILE *const mf = fopen(marker, "r");
        if (mf) { astro_cs_loader_only = 1; fclose(mf); }
#endif
    }
}

// ---------------------------------------------------------------------------
// astro_cs_load: look up SD_<hash> in all.so and apply to node
// ---------------------------------------------------------------------------
//
// `file` is the source filename of the entry being loaded (used to build
// the (Horg, file, line) index key for PGC lookup).  Pass NULL for non-
// entry nodes or when PGC matching isn't desired — load falls back to AOT
// (SD_<Horg>) in that case.

bool
astro_cs_load(NODE *n, const char *file)
{
    if (!astro_cs.all_handle && !astro_cs.preload_handle
        && astro_cs_static_sd_count() == 0) return false;
    astro_cs_ld_calls++;   // ASTRO_LD_STATS denominator: nodes offered to the store

    // Try PGC first: find a Hopt from the index, dlsym PGSD_<Hopt>.
    if (file) {
        node_hash_t horg = HORG(n);
        node_hash_t key = hopt_index_key(horg, file, n->head.line);
        node_hash_t hopt;
        bool tr = getenv("ASTRO_CS_TRACE") != NULL;
        if (tr) {
            fprintf(stderr, "cs_load pgc: horg=%lx file=%s line=%d key=%lx index.size=%u\n",
                    (unsigned long)horg, file, n->head.line, (unsigned long)key,
                    astro_cs_hopt_index.size);
        }
        if (hopt_index_lookup(key, &hopt)) {
            if (tr) fprintf(stderr, "  → hopt=%lx\n", (unsigned long)hopt);
            char sym_name[128];
            snprintf(sym_name, sizeof(sym_name), "PGSD_%lx",
                     (unsigned long)hopt);
            node_dispatcher_func_t func = astro_cs_dlsym(sym_name);
            if (func) {
                // Name + hash_opt reflect the Hopt that actually loaded.
                char *name = malloc(strlen(sym_name) + 1);
                strcpy(name, sym_name);
                n->head.dispatcher_name = name;
                n->head.hash_opt = hopt;
                n->head.flags.has_hash_opt = true;
                astro_cs_bind_pool(n, sym_name);
                n->head.dispatcher = func;
                n->head.flags.is_specialized = true;
                return true;
            }
#if ASTRO_LOADER_SUPPORTED
            // Loader-only store (EXPERIMENT KORB_TYHINT): bind the PGSD name as the AOT branch below does (no pool).
            if (astro_cs_loader_only && astro_cs_sd_baked(sym_name)) {
                char *name = malloc(strlen(sym_name) + 1);
                strcpy(name, sym_name);
                n->head.dispatcher_name = name;
                n->head.hash_opt = hopt;
                n->head.flags.has_hash_opt = true;
                if (n->head.dispatcher == NULL && n->head.kind->default_dispatcher)
                    n->head.dispatcher = n->head.kind->default_dispatcher;
                n->head.flags.is_specialized = true;
                return true;
            }
#endif
        }
    }

    // AOT fallback: SD_<Horg>.
    node_hash_t h = hash_node(n);
    char sym_name[128];
    snprintf(sym_name, sizeof(sym_name), "SD_%lx", (unsigned long)h);
    node_dispatcher_func_t func = astro_cs_dlsym(sym_name);
    if (func) {
        n->head.dispatcher_name = alloc_dispatcher_name(n);
        astro_cs_bind_pool(n, sym_name);
        n->head.dispatcher = func;
        n->head.flags.is_specialized = true;
        return true;
    }
#if ASTRO_LOADER_SUPPORTED
    // Loader-only store: there is no dispatcher to bind — the shape is baked
    // iff its name is in all.so.  Keep the interpreter dispatcher; the
    // embedder weaves the body (astro_cs_instantiate) when it is first
    // reached.  Binding the name and the pool here is what makes that possible.
    // No pool either: the weave fills the holes from the descriptor (astro_ld_values_get), so a body never
    // reached never walks it.
    if (astro_cs_loader_only && astro_cs_sd_baked(sym_name)) {
        n->head.dispatcher_name = alloc_dispatcher_name(n);
        if (n->head.dispatcher == NULL && n->head.kind->default_dispatcher)
            n->head.dispatcher = n->head.kind->default_dispatcher;
        n->head.flags.is_specialized = true;
        return true;
    }
#endif
    // Nothing in the code store for this node.  If compiled_only mode had
    // nulled out the dispatcher at ALLOC time (so missing entries would
    // SEGV loudly), restore the default interpreter dispatcher here so
    // cold entries skipped by the PG threshold filter keep running as
    // plain interpreter paths.  This is what lets a single process mix
    // plain-dispatched cold entries with PGSD/SD-dispatched hot ones.
    if (n->head.dispatcher == NULL && n->head.kind->default_dispatcher) {
        n->head.dispatcher = n->head.kind->default_dispatcher;
    }
    astro_cs_ld_unbaked++;   // not in the store: stays on the interpreter (not a weave failure)
    return false;
}

// ---------------------------------------------------------------------------
// astro_cs_compile: generate SD_<hash>.c
// ---------------------------------------------------------------------------

// The includes every SD shares after node.h; also the body of the store's sdpre.h.
static void
astro_cs_write_sd_includes(FILE *const fp)
{
    fprintf(fp, "#define NODE_SKIP_COLD 1\n");
    fprintf(fp, "#include \"%s/node_eval.c\"\n", astro_cs.src_dir);
    fprintf(fp, "#include \"%s/node_dispatch.c\"\n", astro_cs.src_dir);
}

//
// Two modes selected by `file`:
//   - file == NULL: AOT.  Filename and internal SD_* names use Horg.
//   - file != NULL: PGC.  Filename and internal SD_* names use Hopt; the
//     (Horg, file, line) → Hopt mapping is appended to hopt_index.txt so
//     the next process can find the baked variant.

static void astro_cs_compile_in(NODE *entry, const char *file);

void
astro_cs_compile(NODE *entry, const char *file)
{
    if (!entry || !entry->head.kind->specializer) return;
    astro_hole_eq_begin();   // equal holes: the entry's hash numbers them, its inline children are named by that numbering
    astro_cs_compile_in(entry, file);
    astro_hole_eq_end();
}

static void
astro_cs_compile_in(NODE *entry, const char *file)
{

    node_hash_t horg = HORG(entry);
    node_hash_t h;

#ifdef ASTRO_SPEC_PLAN
    astro_spec_planned = file && ASTRO_SPEC_PLAN(entry, ASTRO_SPEC_NODE_BUDGET);
#endif
    if (file) {
        astro_cs_use_hopt_name = 1;  // alloc_dispatcher_name → SD_<Hopt>
        h = HOPT(entry);
        // Index this entry's key now: two entries with one Hopt share the .c (the
        // second returns at the exists-check below) but each needs its own key.
        node_hash_t key = hopt_index_key(horg, file, entry->head.line), seen;
        if (!hopt_index_lookup(key, &seen) || seen != h) { hopt_index_add_mem(key, h); hopt_index_append_file(key, h); }   // a re-bake replaces the mapping
    } else {
        astro_cs_use_hopt_name = 0;
        h = horg;
    }

    // Create store_dir/c/ if it doesn't exist (and the version deferred by astro_cs_check_version)
    mkdir(astro_cs.store_dir, 0755);
    if (astro_cs.pending_version != 0) {
        char vpath[ASTRO_CS_PATH_MAX];
        astro_cs_path(vpath, sizeof(vpath), astro_cs.store_dir, "version");
        FILE *const vf = fopen(vpath, "w");
        if (vf) { fprintf(vf, "%" PRIx64 "\n", astro_cs.pending_version); fclose(vf); }
        astro_cs.pending_version = 0;
    }
    char c_dir[ASTRO_CS_PATH_MAX];
    astro_cs_path(c_dir, sizeof(c_dir), astro_cs.store_dir, "c");
    mkdir(c_dir, 0755);

    const char *prefix = file ? "PGSD" : "SD";  // PGC vs AOT
    char filename[128];
    snprintf(filename, sizeof(filename), "c/%s_%lx.c", prefix, (unsigned long)h);
    char path[ASTRO_CS_PATH_MAX];
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, filename);

    // SD_<hash>.c already exists?  Same hash ⇒ same generated content,
    // so rewriting would only bump mtime and force a no-op recompile.
    // Skip the write but still log the entry — by invariant the on-disk
    // file is either a real SD (because empty SDs are unlinked at
    // generation time, see below) or it doesn't exist.  No size check
    // needed.
    struct stat st;
    if (stat(path, &st) == 0) {
        char sd_name[64];
        snprintf(sd_name, sizeof(sd_name), "%s_%lx", prefix, (unsigned long)h);
        astro_cs_compile_log_add(h, sd_name);
        astro_cs_use_hopt_name = 0;
        return;
    }

    FILE *fp = fopen(path, "w");
    if (!fp) {
        fprintf(stderr, "astro_cs_compile: cannot open %s\n", path);
        astro_cs_use_hopt_name = 0;
        return;
    }

    // Header: include language files (absolute paths).
    fprintf(fp, "// Auto-generated by ASTro Code Store\n");
#ifdef ASTRO_NODEHEAD_POOL
    // Pool mode: selects the HOLE_* macros (astro_hole.h, via node.h) and
    // node_eval.c's SD-side EVAL_ARG / lazy-dispatcher form in this TU.
    fprintf(fp, "#define ASTRO_SD_POOL 1\n");
#endif
    // node.h comes first either way: the descriptors are offsetof expressions,
    // so even a descriptor-only build needs the node layout.
    // ASTRO_SD_PRE: the store's make passed `-include sdpre.h` (the same includes, precompiled).
    fprintf(fp, "#ifndef ASTRO_SD_PRE\n");
    fprintf(fp, "#include \"%s/node.h\"\n", astro_cs.src_dir);
    fprintf(fp, "#endif\n\n");
#ifdef ASTRO_NODEHEAD_POOL
    // Everything from here to the descriptors is the SD text.  No store build defines
    // ASTRO_SD_DESC_ONLY now (the descriptor-only od/ is gone); it still drops the text.
    fprintf(fp, "#ifndef ASTRO_SD_DESC_ONLY\n");
#endif
    // NODE_SKIP_COLD: skip the cold helper definitions that node.def guards.
    // The bodies live in abruby.so (compiled from node.c → node_eval.c
    // without this macro); SD_*.o references them via extern declarations
    // in node.h and resolves at dlopen time.  Saves both per-SD .text size
    // and per-SD compile work (preprocessor elides the guarded blocks).
    fprintf(fp, "#ifndef ASTRO_SD_PRE\n");
    astro_cs_write_sd_includes(fp);
    fprintf(fp, "#endif\n\n");

    // Generate specialized code (entry is public, children are static).
    // Set the entry's is_specializing flag so that recursive references
    // back to this node from inside its own subtree (mutual or self
    // recursion via call_N body slots) are caught as a cycle by
    // SPECIALIZE() below and emit a runtime dispatcher read instead
    // of a duplicate compile-time SD_ definition.
    astro_spec_dedup_clear();
    astro_spec_budget = ASTRO_SPEC_NODE_BUDGET;
    entry->head.flags.is_specializing = true;
#ifdef ASTRO_NODEHEAD_POOL
    // The text goes to memory first: it uses the equal holes' numbers (ASTRO_HOLE_EQ_<c>), known only after it.
    char *text = NULL;
    size_t text_len = 0;
    FILE *const tfp = open_memstream(&text, &text_len);
    if (!tfp) { fprintf(stderr, "astro_cs_compile: out of memory\n"); exit(1); }
    (*entry->head.kind->specializer)(tfp, entry, true);
    fclose(tfp);
    astro_hole_write_eq_defs(fp);
    long body_start = ftell(fp);
    fwrite(text, 1, text_len, fp);
    free(text);
    long body_end = ftell(fp);
#else
    long body_start = ftell(fp);
    (*entry->head.kind->specializer)(fp, entry, true);
    long body_end = ftell(fp);
#endif
    entry->head.flags.is_specializing = false;
    astro_spec_dedup_add(h, ASTRO_NODE_NHOLES(entry));

#ifdef ASTRO_NODEHEAD_POOL
    fprintf(fp, "#endif\n\n");           // end of the SD text
    astro_hole_flush_descs(fp);
#endif
    fclose(fp);
    astro_spec_unmark_all();

    // @noinline nodes (e.g. naruby/koruby's `node_def`) have a no-op
    // specializer that writes nothing past the header.  Drop the file
    // entirely so that (a) the cache-hit path can trust on-disk files
    // are real, and (b) the compile log stays clean.
#ifdef ASTRO_NODEHEAD_POOL
    // An entry whose hole table is huge stays on the interpreter.  The node budget bounds the code, not
    // the descriptor, which walks the whole subtree: prism's serialize.rb load_node (639k holes, an 81 MB
    // SD) and mail's Ragel parsers (130-150k) made cc1 run out of memory, the store's make failed and the
    // SDs it had not reached yet were missing too (railsbench: 19k of 52k).  Such bodies run once.
    if (ASTRO_NODE_NHOLES(entry) > ASTRO_SD_MAX_HOLES) body_end = body_start;
#endif
    if (body_end > body_start) {
        char sd_name[64];
        snprintf(sd_name, sizeof(sd_name), "%s_%lx", prefix, (unsigned long)h);
        astro_cs_compile_log_add(h, sd_name);
    } else {
        unlink(path);
    }

    if (file) {
        // (indexed above, before the exists-check)
        node_hash_t key = hopt_index_key(horg, file, entry->head.line);
        if (getenv("ASTRO_CS_TRACE")) {
            fprintf(stderr, "cs_compile pgc: horg=%lx file=%s line=%d key=%lx hopt=%lx\n",
                    (unsigned long)horg, file, entry->head.line,
                    (unsigned long)key, (unsigned long)h);
        }
    }

    astro_cs_use_hopt_name = 0;
}

// ---------------------------------------------------------------------------
// astro_cs_build: compile all SD_*.c → all.so
// ---------------------------------------------------------------------------

#if ASTRO_LOADER_SUPPORTED
static int
astro_cs_pack_cmp(const void *const a, const void *const b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

// After a successful build: gather op/*.o into op.pack (tmp + rename).  op/*.o stay: make and a stale pack need them.
static void
astro_cs_write_op_pack(void)
{
    char dir[ASTRO_CS_PATH_MAX], path[ASTRO_CS_PATH_MAX], tmp[ASTRO_CS_PATH_MAX];
    astro_cs_path(dir, sizeof(dir), astro_cs.store_dir, "op");
    astro_cs_path(path, sizeof(path), astro_cs.store_dir, "op.pack");
    snprintf(tmp, sizeof(tmp), "%.*s.XXXXXX", (int)sizeof(tmp) - 16, path);   // mkstemp: another process (pid namespace) may bake the same store
    DIR *const d = opendir(dir);
    if (d == NULL) { remove(path); return; }
    char **names = NULL;
    size_t n = 0, cap = 0, names_bytes = 0;
    bool ok = true;
    const struct dirent *de;
    while (ok && (de = readdir(d)) != NULL) {
        const size_t l = strlen(de->d_name);
        if (l < 3 || strcmp(de->d_name + l - 2, ".o") != 0) continue;
        if (n == cap) {
            char **const nn = realloc(names, (cap ? cap * 2 : 1024) * sizeof(*names));
            if (nn == NULL) { ok = false; break; }
            names = nn; cap = cap ? cap * 2 : 1024;
        }
        names[n] = strndup(de->d_name, l - 2);
        if (names[n] == NULL) { ok = false; break; }
        names_bytes += l - 1;
        n++;
    }
    closedir(d);
    const int tfd = ok ? mkstemp(tmp) : -1;
    FILE *const fp = tfd >= 0 ? fdopen(tfd, "wb") : NULL;
    if (tfd >= 0 && fp == NULL) { close(tfd); remove(tmp); }
    if (fp != NULL) fchmod(tfd, 0644);
    struct astro_op_pack_ent *const ent = calloc(n ? n : 1, sizeof(*ent));
    ok = ok && fp != NULL && ent != NULL;
    if (ok) {
        qsort(names, n, sizeof(*names), astro_cs_pack_cmp);
        uint64_t off = sizeof(struct astro_op_pack_head) + n * sizeof(*ent) + names_bytes;
        uint32_t noff = 0;
        for (size_t i = 0; i < n; i++) {
            struct stat st;
            char op[ASTRO_CS_PATH_MAX];
            snprintf(op, sizeof(op), "%s/%s.o", dir, names[i]);
            if (stat(op, &st) != 0 || st.st_size <= 0) { ok = false; break; }
            off = (off + 15) & ~(uint64_t)15;
            ent[i].name_off = noff; ent[i].name_len = (uint32_t)strlen(names[i]);
            ent[i].obj_off = off; ent[i].obj_size = (uint64_t)st.st_size;
            noff += ent[i].name_len + 1;
            off += (uint64_t)st.st_size;
        }
        struct stat so;
        char sop[ASTRO_CS_PATH_MAX];
        astro_cs_path(sop, sizeof(sop), astro_cs.store_dir, "all.so");
        ok = ok && stat(sop, &so) == 0;
        const struct astro_op_pack_head h = { ASTRO_OP_PACK_MAGIC, off, (uint64_t)so.st_size, (uint64_t)so.st_mtim.tv_sec, (uint64_t)so.st_mtim.tv_nsec, (uint32_t)n, 0 };
        ok = ok && fwrite(&h, sizeof(h), 1, fp) == 1 && (n == 0 || fwrite(ent, sizeof(*ent), n, fp) == n);
        for (size_t i = 0; ok && i < n; i++) ok = fwrite(names[i], ent[i].name_len + 1, 1, fp) == 1;
        uint64_t pos = sizeof(h) + n * sizeof(*ent) + names_bytes;
        static const char zero[16];
        for (size_t i = 0; ok && i < n; i++) {
            char op[ASTRO_CS_PATH_MAX];
            snprintf(op, sizeof(op), "%s/%s.o", dir, names[i]);
            if (ent[i].obj_off != pos) ok = fwrite(zero, ent[i].obj_off - pos, 1, fp) == 1;
            FILE *const in = ok ? fopen(op, "rb") : NULL;
            if (in == NULL) { ok = false; break; }
            char buf[1 << 16];
            uint64_t left = ent[i].obj_size;
            while (ok && left > 0) {
                const size_t r = fread(buf, 1, left < sizeof(buf) ? (size_t)left : sizeof(buf), in);
                if (r == 0 || fwrite(buf, 1, r, fp) != r) ok = false;
                left -= r;
            }
            fclose(in);
            pos = ent[i].obj_off + ent[i].obj_size;
        }
    }
    if (fp != NULL && fclose(fp) != 0) ok = false;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) { remove(tmp); remove(path); }
    for (size_t i = 0; i < n; i++) free(names[i]);
    free(names);
    free(ent);
}
#endif

static bool
astro_cs_build_target(const char *extra_cflags, const char *target)
{
#if ASTRO_CS_NO_DLOPEN
    // No subprocesses and nothing to dlopen: the emitted SD_*.c are picked up
    // by the host toolchain after the run (see the sample's wasm build).
    (void)extra_cflags; (void)target;
    return true;
#else
    char makefile_path[ASTRO_CS_PATH_MAX];
    astro_cs_path(makefile_path, sizeof(makefile_path),
                  astro_cs.store_dir, "Makefile");

    // sdpre.h: the head every SD includes.  make copies it to the store's pch/<flags>/ and precompiles it there once (below).
    char pre_path[ASTRO_CS_PATH_MAX];
    astro_cs_path(pre_path, sizeof(pre_path), astro_cs.store_dir, "sdpre.h");
    FILE *const pf = fopen(pre_path, "w");
    if (pf) {
        fprintf(pf, "#define ASTRO_SD_PRE 1\n");
#ifdef ASTRO_NODEHEAD_POOL
        fprintf(pf, "#define ASTRO_SD_POOL 1\n");
#endif
        fprintf(pf, "#include \"%s/node.h\"\n", astro_cs.src_dir);
        astro_cs_write_sd_includes(pf);
        fclose(pf);
    }

    FILE *fp = fopen(makefile_path, "w");
    if (!fp) {
        fprintf(stderr, "astro_cs_build: cannot create Makefile\n");
        return false;
    }

    fprintf(fp, "CC ?= gcc\n");
    // -fno-semantic-interposition: gcc default under -fPIC is to assume
    // every function in this .so could be interposed by the dynamic
    // linker, so it routes intra-.so calls through the GOT (= indirect
    // call per cross-SD dispatch).  We never interpose code_store
    // symbols at runtime — the .so is loaded once via dlopen and its
    // SD bodies only call peer SDs in the same .so.  Telling gcc this
    // turns those into direct calls and lets the optimizer reason
    // across them; measured -14% on naruby fib at gcc-16, -17% at
    // gcc-13.  No-op on clang (it already assumes this).
    //
    // -march=native: x86 / aarch64 only.  RISC-V gcc/clang don't
    // implement the "native" detection (they error out or just emit a
    // warning and ignore it).  Skip it on RISC-V — users who want
    // ISA extensions can pass `-march=rv64gc_zba_zbb...` via
    // ASTRO_EXTRA_CFLAGS.  Detection is at runtime-build-time of the
    // host program; the SD compile uses whatever CC is invoked.
    fprintf(fp, "CFLAGS ?= -O3 -fPIC -fno-plt -fno-semantic-interposition");
#if !defined(__riscv)
    fprintf(fp, " -march=native");
#endif
    if (extra_cflags && extra_cflags[0]) {
        fprintf(fp, " %s", extra_cflags);
    }
    // Extra flags for experimentation, settable from outside without
    // recompiling wastro.  Set ASTRO_EXTRA_CFLAGS in the environment.
    const char *env_extra = getenv("ASTRO_EXTRA_CFLAGS");
    if (env_extra && env_extra[0]) {
        fprintf(fp, " %s", env_extra);
    }
    fprintf(fp, "\n");
    // Linker flags.  Default empty; embedders that emit cross-SD
    // direct calls (e.g. castro's SPECIALIZE_node_call) will set
    // -Wl,-Bsymbolic via ASTRO_EXTRA_LDFLAGS so intra-.so symbol
    // references bind locally without a GOT round-trip.
    fprintf(fp, "LDFLAGS ?= ");
#if defined(__linux__)
    fprintf(fp, "-Wl,--hash-style=gnu ");   // astro_cs_handle_sym reads DT_GNU_HASH
#endif
    const char *env_ld = getenv("ASTRO_EXTRA_LDFLAGS");
    if (env_ld && env_ld[0]) {
        fprintf(fp, "%s", env_ld);
    }
    fprintf(fp, "\n");
    fprintf(fp, "\n");
    fprintf(fp, "\n");
#if ASTRO_LOADER_SUPPORTED
    // Loader-path flags (the op/ rules are below).  -fno-plt has to go: it is what turns a direct rel32 call
    // into a GOT load, and it comes from the shared CFLAGS.
    fprintf(fp, "CFLAGS_PATCH ?= $(filter-out -fPIC -fno-semantic-interposition -fno-plt,$(CFLAGS))"
                " %s -DASTRO_SD_PATCH=1\n", ASTRO_ARCH_CFLAGS);
#endif
    fprintf(fp, "comma := ,\n");
    // Precompiled sdpre.h: every SD parses the same ~19k lines (node.h, node_eval.c, node_dispatch.c).  gcc only.
    // One .gch per (compiler version, flags) in the store's pch/, made by the first bake that needs it and kept:
    // ccache hashes the .gch (rewritten = every cached SD misses; another store's .gch differs, so no hits across
    // stores), and it only caches a PCH compile under these sloppiness settings.
    // gcc does not check a .gch against the headers it read: -MMD depfiles.
    fprintf(fp, "ASTRO_CS_PCH ?= $(if $(findstring Free Software,$(shell $(CC) --version 2>/dev/null)),1,0)\n");
    fprintf(fp, "ifeq ($(ASTRO_CS_PCH),1)\n");
    fprintf(fp, "PCH_DIR := pch/$(shell { $(CC) --version 2>/dev/null | head -1; echo '$(CFLAGS) $(CFLAGS_PATCH)'; } | md5sum | cut -c1-16)\n");
    fprintf(fp, "PCH_OK := $(shell mkdir -p $(PCH_DIR)/sdpre.h.gch 2>/dev/null && { cmp -s sdpre.h $(PCH_DIR)/sdpre.h ||"
                " { cp sdpre.h $(PCH_DIR)/sdpre.h.tmp.$$$$ && mv $(PCH_DIR)/sdpre.h.tmp.$$$$ $(PCH_DIR)/sdpre.h; }; } && echo 1)\n");
    fprintf(fp, "endif\n");
    fprintf(fp, "ifeq ($(PCH_OK),1)\n");
    fprintf(fp, "PCH_O = $(PCH_DIR)/sdpre.h.gch/o.gch\n");
    fprintf(fp, "PCH_OP = $(PCH_DIR)/sdpre.h.gch/op.gch\n");
    fprintf(fp, "PCH_INC = -include $(PCH_DIR)/sdpre.h\n");
    fprintf(fp, "export CCACHE_SLOPPINESS := $(if $(CCACHE_SLOPPINESS),$(CCACHE_SLOPPINESS)$(comma))pch_defines,time_macros\n");
    fprintf(fp, "endif\n");
    fprintf(fp, "PCH_BUILD = $(CC) $(1) -MMD -MF $(PCH_DIR)/sdpre.$(2).d -MT $@ -x c-header $(PCH_DIR)/sdpre.h -o $@.tmp.$$$$"
                " && mv $@.tmp.$$$$ $@ || rm -f $@.tmp.$$$$\n");
    fprintf(fp, "\n");
    fprintf(fp, "SRCS = $(wildcard c/SD_*.c) $(wildcard c/PGSD_*.c)\n");
    fprintf(fp, "OBJS = $(patsubst c/%%.c,o/%%.o,$(SRCS))\n");
    fprintf(fp, "\n");
    fprintf(fp, "all: all.so\n");
    fprintf(fp, "\n");
#if ASTRO_LOADER_SUPPORTED
    // Loader-path objects (docs/idea_code_store.md §2.6, astro_cs_instantiate):
    // the same sources, non-PIC with holes left as relocations.  Kept in op/
    // (never linked into all.so).  Built by `make patch`.
    fprintf(fp, "POBJS = $(patsubst c/%%.c,op/%%.o,$(SRCS))\n");
    fprintf(fp, "patch: $(POBJS)\n");
    fprintf(fp, ".PHONY: patch\n");
    fprintf(fp, "op/%%.o: c/%%.c | op $(PCH_OP)\n");
    fprintf(fp, "\t$(CC) $(CFLAGS_PATCH) $(PCH_INC) -c $< -o $@\n");
    fprintf(fp, "ifeq ($(PCH_OK),1)\n");
    fprintf(fp, "$(PCH_OP): $(PCH_DIR)/sdpre.h\n");
    fprintf(fp, "\t$(call PCH_BUILD,$(CFLAGS_PATCH),op)\n");
    fprintf(fp, "endif\n");
    fprintf(fp, "op:\n");
    fprintf(fp, "\tmkdir -p op\n");
    fprintf(fp, "\n");
    // Names-only all.so: which shapes are baked, as absolute symbols SD_<h>_desc (value 1, no bytes) from a
    // generated linker script; the code and the descriptors are in op/.  Linked after op/ so a name means its
    // object is there.  The empty object is what makes ld emit the dynamic sections at all.
    fprintf(fp, "define ASTRO_NL\n\n\nendef\n");
    fprintf(fp, "NAMES = astro_cs_names_only = 1;$(ASTRO_NL)$(foreach o,$(POBJS),$(basename $(notdir $(o)))_desc = 1;$(ASTRO_NL))\n");
    fprintf(fp, "all.names.o:\n");
    fprintf(fp, "\t$(CC) -c -fPIC -x c /dev/null -o $@\n");
    fprintf(fp, "\n");
#endif
    // Link to a temp file then atomically rename it over all.so.  This gives
    // two things:
    //   1. dlopen(3) caches handles by inode, so the rename (new inode) lets
    //      the next dlopen of "all.so" actually pick up the freshly built
    //      image instead of returning the cached pre-rebuild handle.
    //   2. No observer ever sees a half-linked / missing all.so — the path
    //      always resolves to a complete .so, old or new.
    // The object list goes through a response file: Redmine's 84k objects overflowed ARG_MAX (E2BIG).
#if ASTRO_LOADER_SUPPORTED
    if (astro_cs_bake_loader_only()) {
        fprintf(fp, "all.so: $(POBJS) all.names.o\n");
        fprintf(fp, "\t$(file >all.names.ld,$(NAMES))\n");
        // -s: .symtab only repeats .dynsym (−46%); no code, so no separate code page (−4 KB)
        fprintf(fp, "\t$(CC) -shared -nostdlib -s -Wl,-z,noseparate-code $(LDFLAGS) -o all.tmp.so all.names.o all.names.ld\n");
        fprintf(fp, "\tmv all.tmp.so $@\n");
        fprintf(fp, "\n");
    } else
#endif
    {
        fprintf(fp, "all.so: $(OBJS)\n");
        fprintf(fp, "\t$(file >all.link.rsp,$^)\n");
        fprintf(fp, "\t$(CC) -shared $(LDFLAGS) -o all.tmp.so @all.link.rsp\n");
        fprintf(fp, "\tmv all.tmp.so $@\n");
        fprintf(fp, "\n");
    }
    fprintf(fp, "o/%%.o: c/%%.c | o $(PCH_O)\n");
    fprintf(fp, "\t$(CC) $(CFLAGS) $(PCH_INC) -c $< -o $@\n");
    fprintf(fp, "ifeq ($(PCH_OK),1)\n");
    fprintf(fp, "$(PCH_O): $(PCH_DIR)/sdpre.h\n");
    fprintf(fp, "\t$(call PCH_BUILD,$(CFLAGS),o)\n");
    fprintf(fp, "-include $(PCH_DIR)/sdpre.o.d $(PCH_DIR)/sdpre.op.d\n");
    fprintf(fp, "endif\n");
    fprintf(fp, "\n");
    // Objects only — the exe builder (astro_cs_build_objs) links the .o
    // itself, so no .so is produced (or even producible: wasm).
    fprintf(fp, "objs: $(OBJS)\n");
    fprintf(fp, ".PHONY: objs\n");
    fprintf(fp, "\n");
    fprintf(fp, "o:\n");
    fprintf(fp, "\tmkdir -p o\n");
    fprintf(fp, "\n");
    fprintf(fp, "clean:\n");
    fprintf(fp, "\trm -rf o op all.so all.link.rsp all.names.ld all.names.o\n");

    fclose(fp);

    // Cap parallelism at 2 * nproc — unbounded `-j` spawned hundreds of
    // cc processes on many-core boxes and thrashed the machine.
    // ASTRO_CS_JOBS overrides it, for shared hosts where 2 * nproc is too many.
    long jobs = 0;
    const char *const jobs_env = getenv("ASTRO_CS_JOBS");
    if (jobs_env && *jobs_env) {
        char *end;
        jobs = strtol(jobs_env, &end, 10);
        if (*end != '\0' || jobs < 1) {
            fprintf(stderr, "astro_cs_build: ignoring bad ASTRO_CS_JOBS=%s\n", jobs_env);
            jobs = 0;
        }
    }
    if (jobs == 0) {
        long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
        if (ncpu < 1) ncpu = 1;
        jobs = ncpu * 2;
    }

    char cmd[ASTRO_CS_PATH_MAX * 2];
    // Redirect both stdout AND stderr to /dev/null.  The previous
    // form `2>&1 >/dev/null` is a classic shell-redirect bug: it
    // sends stderr to whatever stdout is *currently*, then redirects
    // stdout to null — leaving stderr still attached to the parent
    // (so compile warnings leaked into the host process's stdout
    // capture, breaking output-comparison test runners).
    snprintf(cmd, sizeof(cmd), "make -C %s -j%ld --no-print-directory -s %s >/dev/null 2>&1",
             astro_cs.store_dir, jobs, target);

    int ret = system(cmd);
    if (ret != 0) {
        fprintf(stderr, "astro_cs_build: make failed (exit %d)\n", ret);
    }
#if ASTRO_LOADER_SUPPORTED
    else if (strstr(target, "patch")) astro_cs_write_op_pack();
#endif
    return ret == 0;
#endif
}

bool
astro_cs_build_ok(const char *extra_cflags)
{
#if ASTRO_LOADER_SUPPORTED
    // Record the store's kind before the make: a consumer must not read a
    // descriptor-only all.so as if it held dispatchers.
    char marker[ASTRO_CS_PATH_MAX];
    astro_cs_path(marker, sizeof(marker), astro_cs.store_dir, "loader_only");
    astro_cs_loader_only = astro_cs_bake_loader_only();   // this store's kind from now on
    if (astro_cs_loader_only) {
        FILE *const mf = fopen(marker, "w");
        if (mf) fclose(mf);
    } else {
        remove(marker);
    }
#endif
#if ASTRO_LOADER_SUPPORTED
    // ASTRO_CS_PATCH=1: also build the loader-path objects (op/).  A
    // loader-only store has no other code, so they are not optional there.
    const char *patch = getenv("ASTRO_CS_PATCH");
    if (astro_cs_loader_only || (patch && patch[0] && strcmp(patch, "0") != 0))
        return astro_cs_build_target(extra_cflags, "all.so patch");
    return astro_cs_build_target(extra_cflags, "all.so");
#else
    return astro_cs_build_target(extra_cflags, "all.so");
#endif
}

void
astro_cs_build(const char *extra_cflags)
{
    (void)astro_cs_build_ok(extra_cflags);
}

// Compile SD_*.c → o/*.o in parallel WITHOUT linking all.so.  For exe builds
// (astro_build_aot_executable-style) that link the objects themselves — the
// store's o/ becomes a shared compile cache across builds.  The environment's
// CC / CFLAGS override the generated Makefile's defaults (both are `?=`),
// which is how cross builds (wasm32) substitute their toolchain.
void
astro_cs_build_objs(const char *extra_cflags)
{
    (void)astro_cs_build_target(extra_cflags, "objs");
}

// ---------------------------------------------------------------------------
// astro_cs_reload: close and reopen all.so
// ---------------------------------------------------------------------------

bool
astro_cs_reload_ok(void)
{
#if ASTRO_CS_NO_DLOPEN
    return true;   // nothing was built in-process; the static table is fixed at link
#else
    // Don't dlclose the old handle — previously specialized nodes may still
    // hold function pointers into it.  We also can't just re-dlopen
    // "all.so": glibc's dlopen caches handles by pathname (not inode), so
    // dlopen returns the pre-rebuild handle even after make has overwritten
    // / renamed the file.  Work around this by hardlinking (or copying) the
    // freshly-built all.so to a generation-unique filename, dlopening that
    // path, then unlinking it immediately — the kernel keeps the inode
    // alive as long as any process holds the dlopen handle, so the running
    // code stays valid while the directory entry is gone.  Net effect:
    // disk is clean for the next process (no leftover all.<N>.so to sweep)
    // and our running code is unaffected.
    char all_path[ASTRO_CS_PATH_MAX];
    astro_cs_path(all_path, sizeof(all_path), astro_cs.store_dir, "all.so");

    /* Pathname must be unique across concurrent processes too — two
     * processes both incrementing a per-process counter would race
     * (each unlink/link sequence on `all.1.so`).  PID prefix gives
     * inter-process separation, the counter handles repeat reloads
     * within a single process. */
    char gen_file[64];
    snprintf(gen_file, sizeof(gen_file), "all.%d.%u.so",
             (int)getpid(), ++astro_cs.reload_gen);
    char gen_path[ASTRO_CS_PATH_MAX];
    astro_cs_path(gen_path, sizeof(gen_path), astro_cs.store_dir, gen_file);

    (void)unlink(gen_path);
    if (link(all_path, gen_path) != 0) {
        // EXDEV (cross-filesystem) fallback: copy.
        char cmd[ASTRO_CS_PATH_MAX * 2 + 16];
        snprintf(cmd, sizeof(cmd), "cp -f %s %s", all_path, gen_path);
        if (system(cmd) != 0) return false;
    }

    void *new_handle = dlopen(gen_path, RTLD_LAZY);
    if (new_handle) {
        astro_cs.all_handle = new_handle;
        // dlopen succeeded — the kernel now holds the inode via this
        // handle, so we can drop the directory entry.
        (void)unlink(gen_path);
    } else {
        // Failed silently before — debugging "AOT not effective" used
        // to require a tracer in astro_cs_load to spot all_handle=NULL.
        // Surface the dlerror so the failure mode is loud.  Common
        // causes: SD .so references a symbol with no definition in the
        // host binary (e.g. forgetting to include gc.h before the SD
        // .c expands node_eval.c's `aro_gc_wb` call on non-WB GC
        // backends).
        const char *err = dlerror();
        fprintf(stderr, "astro_cs_reload: dlopen failed for %s: %s\n",
                gen_path, err ? err : "(no dlerror)");
    }
    return new_handle != NULL;
#endif
}

void
astro_cs_reload(void)
{
    (void)astro_cs_reload_ok();
}

// ---------------------------------------------------------------------------
// astro_cs_disasm: show disassembly of specialized dispatcher
// ---------------------------------------------------------------------------

void
astro_cs_disasm(NODE *n)
{
#if ASTRO_CS_NO_DLOPEN
    (void)n;   // needs objdump; disassemble the host-built module instead
    return;
#else
    if (!n) return;

    // If PGC-loaded, point at PGSD_<Hopt>; otherwise the AOT SD_<Horg>
    // that hash_node(n) identifies.
    char sym_name[128];
    if (n->head.flags.has_hash_opt) {
        snprintf(sym_name, sizeof(sym_name), "PGSD_%lx",
                 (unsigned long)n->head.hash_opt);
    } else {
        snprintf(sym_name, sizeof(sym_name), "SD_%lx",
                 (unsigned long)hash_node(n));
    }

    char so_path[ASTRO_CS_PATH_MAX];
    astro_cs_path(so_path, sizeof(so_path), astro_cs.store_dir, "all.so");

    // Prepend a "# compiled with <producer>" banner pulled from the .o's
    // .comment section so the reader can tell which compiler produced the
    // code (handy when toggling CC=clang vs gcc between runs).
    char obj_path[ASTRO_CS_PATH_MAX];
    snprintf(obj_path, sizeof(obj_path), "%s/o/%s.o",
             astro_cs.store_dir, sym_name);

    // Format string has three path expansions (obj_path × 2, so_path × 1)
    // plus sym_name; each path can grow up to ASTRO_CS_PATH_MAX, so size
    // the buffer for 3 × PATH_MAX + slack to keep gcc -Wformat-truncation
    // happy.
    char cmd[ASTRO_CS_PATH_MAX * 4 + 512];
    snprintf(cmd, sizeof(cmd),
             "{ if [ -f %s ]; then "
             "    producer=$(readelf -p .comment %s 2>/dev/null "
             "               | awk '/\\[/{sub(/^ *\\[[^]]*\\] */,\"\"); print; exit}'); "
             "    [ -n \"$producer\" ] && echo \"# compiled with $producer\"; "
             "  fi; "
             "  objdump -Cd --no-show-raw-insn %s "
             "  | sed -n '/<%s>:/,/^$/p'; }",
             obj_path, obj_path, so_path, sym_name);

    (void)!system(cmd);
#endif
}

// ---------------------------------------------------------------------------
// Loader path
// ---------------------------------------------------------------------------
#if ASTRO_LOADER_SUPPORTED
#include "astro_loader.c"
#else
bool
astro_cs_instantiate(NODE *n)
{
    (void)n;
    return false;
}

// No loader, no patched call sites to bind or reset.
bool astro_ld_patch_call(const void *const ret, const uintptr_t target, const uintptr_t expect) { (void)ret; (void)target; (void)expect; return false; }
bool astro_ld_call_reset(const void *const ret, const uintptr_t host) { (void)ret; (void)host; return false; }

void
astro_cs_instantiate_stats(uint32_t *n, uint32_t *failed, size_t *bytes)
{
    if (n) *n = 0;
    if (failed) *failed = 0;
    if (bytes) *bytes = 0;
}
#endif
