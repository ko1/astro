/* Profile P (docs/profile_spec.md, prototype): Hn, the shape digest, the P file.  Included by node.c.
 * KORUBY_PROFILE=<file>: a --plain run counts its entries and merges what it saw into <file> at exit; --pg-compile puts D
 * from it on the bodies, bakes, and publishes P + the rule's settings as the app's P (<app>.prof, or KORUBY_PROF_FILE),
 * which a run of the app reads to put on the same D. */
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#define KORB_PROF_FMT    2u   /* 2: the shapes' ivar names (shapes_off) */
#define KORB_PROF_SCHEMA 6u   /* what is counted / seen: bump when a slot's meaning changes (2: ivar sites' shapes, 3: send sites' C functions, 4: node_and / node_or count their lhs, 5: KORB_SH_MISS, 6: enum korb_cinl gained MATH_SQRT before HASH_FETCH and KORB_SH_ATTR_W) */
#define KORB_PROF_RULE   1u   /* decide / plan */

static const char korb_prof_magic[8] = {'K', 'O', 'R', 'B', 'P', 'R', 'O', 'F'};

struct korb_prof_header {
    char     magic[8];
    uint32_t fmt_version, schema_version, rule_version, reserved;
    uint64_t app_key;
    uint32_t nbuckets, nrecords;
    uint64_t strtab_off, strtab_len, records_off;
    uint64_t shapes_off, shapes_len;   /* names of the shapes the ivar sites' slots name by digest (korb_prof_shapes) */
};
struct korb_prof_record {
    uint64_t hn, h, shape, reserved2, calls;
    uint32_t nslots, reserved;
    /* uint64_t slot[nslots] follows */
};
/* the settings a bake decided D with, at the header's strtab_off: an app's P is P + these, so a run decides the same D */
struct korb_prof_frozen {
    char     magic[8];
    uint32_t rule_version, flags;   /* flags: 1 = kind slots, 2 = send-site slots, 4 = ivar shapes, 8 = LEAD, 16 = arm hints */
    uint64_t min, k;
};
_Static_assert(sizeof(struct korb_prof_header) == 80, "P header layout");
_Static_assert(sizeof(struct korb_prof_record) == 48, "P record layout");
_Static_assert(sizeof(struct korb_prof_frozen) == 32, "P frozen settings layout");
static const char korb_prof_frozen_magic[8] = {'K', 'O', 'R', 'B', 'D', 'S', 'E', 'T'};

/* one entry's ΔP (or a record read back), slots in walk order; stype[i]: 0 = count (add), 1 = kind (join) */
struct korb_prof_rec {
    struct korb_prof_record r;
    uint64_t *slot;
    uint8_t *stype;
};

struct korb_prof_set { const NODE **t; uint32_t mask; };
/* §13.7: a LEAD site's cache -> (its def's body, the frame size) */
struct korb_sck_ent { const void *k; NODE *root; uint32_t fs; };
struct korb_sck_map { struct korb_sck_ent *t; uint32_t mask, n; };

/* PGARM: the arms' counts of the sites D was put on, by node (if / and / or) and by the ratio of the hotter to the colder path
 * (< 2, < 8, >= 8 = a hint); exec = t + f of P.  Bake-time numbers for KORUBY_PROFILE_VERBOSE only */
#define KORB_ARM_K 8u
struct korb_prof_armstat { uint64_t site[3][3], exec[3][3], ran[3], hot_true[3], hot_false[3], nosite[3]; };
struct korb_prof {
    char *path;
    uint64_t app_key;
    bool collect;   /* a --plain run: count and write back at exit; otherwise only read */
    /* P as read at startup (mmap'd, validated); ΔP never goes back into it */
    const uint8_t *map; size_t map_len;
    const struct korb_prof_header *hdr;
    struct korb_prof_frozen rule;        /* fixed at open: the app's P's own, or a bake's environment */
    struct korb_prof_set bake_entries;   /* the entry set of a bake / consuming run (korb_prof_entries_sync) */
    struct korb_prof_armstat arm_st;     /* PGARM numbers of the bake's marks (korb_prof_arm_report) */
    uint32_t entries_gen, entries_cnt;   /* code_repo_gen() / code_repo_count() when bake_entries was built */
};

/* SHAPE: names + shape only; INSTALL: counting dispatchers on @count_profile children; RECORD: ΔP slots; MARK: D's cold marks */
enum korb_prof_mode { KORB_PROF_SHAPE, KORB_PROF_INSTALL, KORB_PROF_RECORD, KORB_PROF_MARK };

/* a shape by its ivar names (root first, each NUL-terminated in b): what an ivar site's digest slot stands for */
struct korb_prof_shname { uint64_t dig; uint32_t nn, blen; char *b; };
struct korb_prof_shnames { struct korb_prof_shname *v; uint32_t n, capa; };

struct korb_prof_walk {
    struct korb_prof_armstat *arm_st;    /* MARK: where korb_prof_arm counts (NULL: not counted) */
    bool arm_on;                         /* MARK: put arm hints on if / and / or (KORUBY_PROFILE_ARM=0 leaves them out) */
    const struct korb_vm *vm;
    struct korb_vm *bind_vm;             /* MARK: binding a shape's names may create the shape */
    struct korb_prof_shnames *shout;     /* RECORD: the names of the digests written */
    const uint8_t *pmap;                 /* MARK: the P file (its shape names) */
    bool shape_on;                       /* MARK: apply the ivar sites' shapes (KORUBY_PROFILE_SHAPE=0 leaves them out) */
    uint32_t nshape;
    const NODE *root;
    const struct korb_prof_set *entries;
    node_hash_t names, shape;
    uint32_t nslots;
    enum korb_prof_mode mode;
    uint64_t *slot; uint8_t *stype; uint32_t slot_capa;   /* RECORD */
    const uint64_t *pslot; uint64_t calls, min, k; uint32_t pnslots, ncold, ncount, nkind;   /* MARK: the P record's, the rule */
    bool kind_on;   /* MARK: apply the kind slots (KORUBY_PROFILE_KIND=0 bakes counts only) */
    bool site_on;   /* MARK: apply the send-site slots too (KORUBY_PROFILE_SITE=0 leaves them out) */
    bool sck_on;    /* MARK: a copy keeps the parser's LEAD (KORUBY_PROFILE_SELFCK=0 drops it, §13.7) */
};
extern const struct NodeKind kind_node_ivar_arith;   /* node_alloc.c */
extern const struct NodeKind kind_node_if, kind_node_and, kind_node_or;   /* node_alloc.c */

static uint64_t
korb_prof_fnv(const char *const restrict s, const size_t len)
{
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }
    return hash_merge(h, hash_uint32((uint32_t)len));   /* a NUL is a byte */
}

static uint32_t korb_prof_ptr_slot(const void *const p, const uint32_t mask) { return (uint32_t)(((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ULL >> 32) & mask; }

static void
korb_prof_set_add(struct korb_prof_set *const s, const NODE *const n)
{
    uint32_t i = korb_prof_ptr_slot(n, s->mask);
    while (s->t[i] && s->t[i] != n) i = (i + 1) & s->mask;
    s->t[i] = n;
}
static bool
korb_prof_set_has(const struct korb_prof_set *const s, const NODE *const n)
{
    uint32_t i = korb_prof_ptr_slot(n, s->mask);
    while (s->t[i]) { if (s->t[i] == n) return true; i = (i + 1) & s->mask; }
    return false;
}

static void
korb_prof_visit(struct korb_prof_walk *const w, NODE *const n)
{
    const char *const k = n->head.kind->default_dispatcher_name;
    w->shape = hash_merge(w->shape, korb_prof_fnv(k, strlen(k)));
    (*n->head.kind->prof_func)(n, w);
}

/* a nested entry is its own record: the walk notes it and stops there */
void
korb_prof_child(struct korb_prof_walk *const w, NODE *const n)
{
    if (n == NULL) w->shape = hash_merge(w->shape, hash_uint32(0x6e756c6cu));
    else if (n != w->root && w->entries && korb_prof_set_has(w->entries, n)) {
        const char *const k = n->head.kind->default_dispatcher_name;
        w->shape = hash_merge(hash_merge(w->shape, hash_uint32(0x656e7472u)), korb_prof_fnv(k, strlen(k)));
    }
    else korb_prof_visit(w, n);
}
void
korb_prof_sym(struct korb_prof_walk *const w, const uint32_t id)
{
    const struct korb_vm *const vm = w->vm;
    if (!vm) return;   /* INSTALL needs no names */
    const bool ok = id < vm->sym_cnt;
    w->names = hash_merge(w->names, korb_prof_fnv(ok ? vm->sym_names[id] : "", ok ? vm->sym_lens[id] : 0));
}
void
korb_prof_syms(struct korb_prof_walk *const w, const uint32_t *const ids, const uint32_t cnt)
{
    w->names = hash_merge(w->names, hash_uint32(cnt));
    for (uint32_t i = 0; i < cnt; i++) korb_prof_sym(w, ids[i]);
}

#include "node_prof.c"

/* ---- counting (the collecting run) ---- */
/* the entry's count lives in head.hash_opt, which koruby no longer uses for Hopt (spec §3.1 says not shared: revisit for a JIT) */
static RESULT
korb_prof_count_entry(CTX *c, NODE *n, korb_value *slots)
{
    n->head.hash_opt++;
    return (*n->head.kind->default_dispatcher)(c, n, slots);
}
static bool korb_prof_counted(const NODE *const n) { return n->head.dispatcher == korb_prof_count_entry; }
static void
korb_prof_install1(NODE *const n)
{
    if (n && n->head.dispatcher == n->head.kind->default_dispatcher && !n->head.flags.has_hash_opt) {
        n->head.dispatcher = korb_prof_count_entry;
        n->head.hash_opt = 0;
    }
}
/* the count of a @count_profile child is 2 slots (count, after); UINT64_MAX = not counted (never cold) */
#define KORB_PROF_UNCOUNTED UINT64_MAX
static void
korb_prof_slot_push(struct korb_prof_walk *const w, const uint64_t v, const uint8_t t)
{
    if (w->nslots >= w->slot_capa) {
        w->slot_capa = w->slot_capa ? w->slot_capa * 2 : 16;
        w->slot = realloc(w->slot, sizeof(uint64_t) * w->slot_capa);
        w->stype = realloc(w->stype, w->slot_capa);
        if (!w->slot || !w->stype) abort();
    }
    w->stype[w->nslots] = t;
    w->slot[w->nslots++] = v;
}
/* §13.7: a LEAD `@x += v` reruns the body on a value off the SD's path, so it stays only where the SD has the path seen */
static bool
korb_prof_arith_lead_ok(const uint64_t s, const uint32_t hint)
{
    const uint32_t v = (uint32_t)(s >> 2);
    if ((s & 3) == 0) return true;    /* fixnums only, or never run */
    if ((s & 3) != 1) return false;   /* several kinds */
    if (v == KORB_TY2(KORB_TY_FIX, KORB_TY_FIX)) return true;
    return hint == v && (v == KORB_TY2(KORB_TY_FLO, KORB_TY_FLO) || v == KORB_TY2(KORB_TY_FLO, KORB_TY_FIX) || v == KORB_TY2(KORB_TY_FIX, KORB_TY_FLO));
}
/* the kind slot of a korb_tyhint_t site (§4 word): the run's ty_l / ty_r as one value, poly when korb_tyhint_of gives 0 */
void
korb_prof_kind(struct korb_prof_walk *const w, NODE *const n)
{
    w->shape = hash_merge(w->shape, hash_uint32(0x6b6e6431u));
    switch (w->mode) {
      case KORB_PROF_SHAPE: case KORB_PROF_INSTALL: w->nslots++; break;
      case KORB_PROF_RECORD: {
#if KORB_INTERP_KIND
        const struct NodeFlags f = n->head.flags;
        korb_prof_slot_push(w, f.ty_poly ? 3 : f.ty_hint ? ((uint64_t)f.ty_hint << 2) | 1 : 0, 1);
#else
        const korb_tyhint_t v = korb_ty_seen(n);
        korb_prof_slot_push(w, !n->head.flags.ty_observed ? 0 : v ? ((uint64_t)v << 2) | 1 : 3, 1);
#endif
        break;
      }
      case KORB_PROF_MARK: {
        const uint64_t s = w->nslots < w->pnslots ? w->pslot[w->nslots] : 0;
        const uint32_t v = (uint32_t)(s >> 2);
        n->head.flags.pg_hint = 0;   /* unvisited / poly: the initial value 0 */
        if (w->kind_on && (s & 3) == 1 && (v >> 4) >= 1 && (v >> 4) <= 8 && (v & 15) <= 8) {
            n->head.flags.pg_hint = (uint8_t)v;
            w->nkind++;
        }
        if (n->head.kind == &kind_node_ivar_arith && !korb_prof_arith_lead_ok(s, n->head.flags.pg_hint)) n->u.node_ivar_arith.ic.sck = 0;
        w->nslots++;
        break;
      }
    }
}
/* the kind slot of a send / call site (PGSITE): the one cache category korb_site_observe saw, misses aside; poly when several */
#ifdef KORB_W79_ATTRW
#define KORB_W79_ATTRW_ON 1
#else
#define KORB_W79_ATTRW_ON 0
#endif
void
korb_prof_site(struct korb_prof_walk *const w, NODE *const n)
{
    w->shape = hash_merge(w->shape, hash_uint32(0x73697465u));
    switch (w->mode) {
      case KORB_PROF_SHAPE: case KORB_PROF_INSTALL: w->nslots++; break;
      case KORB_PROF_RECORD: {
        const struct NodeFlags f = n->head.flags;
        const uint32_t l = f.ty_observed ? f.ty_l & 0x7fu : 0;
        const bool missed = f.ty_observed && (f.ty_r & 0x80u);   /* on a filled cache: the first call's miss says nothing */
        uint32_t v = l == 0 ? (missed ? KORB_SH_MISS : 0u)
                         : (l & 3u) == 0 ? (l == 1u << (KORB_SH_CFUNC - 1) ? KORB_SH_CFUNC : KORB_SH_MISS)
                         : __builtin_popcount(l) == 1 ? (uint32_t)__builtin_ctz(l) + 1u : UINT32_MAX;
#ifdef KORB_W79_ATTRW
        if (v == KORB_SH_ENTRY && (f.ty_r & 3u) == 1u) v = KORB_SH_ATTR_W;   /* every entry hit was an attr_writer's */
#endif
        korb_prof_slot_push(w, v == 0 ? 0 : v == UINT32_MAX ? 3 : ((uint64_t)v << 2) | 1, 1);
        break;
      }
      case KORB_PROF_MARK: {
        const uint64_t s = w->nslots < w->pnslots ? w->pslot[w->nslots] : 0;
        const uint32_t v = (uint32_t)(s >> 2);
        const struct NodeKind *const k = n->head.kind;
        const bool snd = k == &kind_node_send, sdi = n->head.flags.sd_inl != KORB_SDI_NONE && n->head.flags.sd_inl < KORB_SDI_N;
        const bool one = w->site_on && (s & 3) == 1;
        /* only the categories an SD specialises on */
        const bool arm = (v == KORB_SH_ATTR_R && k != &kind_node_send_blk) || (v == KORB_SH_CFUNC && (snd || korb_pg_base(k) == &kind_node_send)) ||
                         /* only a Ruby method's entry at a name the AOT inline sends take (korb_sdi_tab): the plain node_send's SD */
                         (v == KORB_SH_ENTRY && snd && sdi) ||
                         (KORB_W79_ATTRW_ON && v == KORB_SH_ATTR_W && snd && !sdi);
        /* no entry hit and no arm for it (a C method at node_call / node_send_blk has none): MISS, where the SD is the plain EVAL */
        const bool miss = !arm && (v == KORB_SH_MISS || v == KORB_SH_CFUNC) && !sdi && (snd || k == &kind_node_call || k == &kind_node_send_blk);
        const bool on = one && (arm || miss);
        n->head.flags.pg_hint = !on ? 0 : (uint8_t)(arm ? v : KORB_SH_MISS);
        if (on) w->nkind++;
        w->nslots++;
        break;
      }
    }
}
/* PGARM: the hot path of an if / and / or from the counts of its two @count_profile children (slots ai[0], ai[1] of P).
 * t = the path that takes the `true` side of the node's condition, f = the other: if: then / else; and / or: rhs run
 * (the counted lhs is the node's own count, so rhs skipped = lhs - rhs).  A path at least KORB_ARM_K times the other's is
 * the hint (1 = true, 2 = false); a tie or an uncounted / never run site stays 0 (the body keeps its order). */
void
korb_prof_arm(struct korb_prof_walk *const w, NODE *const n, const uint32_t *const ai, const uint32_t nai, const bool total_first)
{
    (void)nai;
    if (w->mode != KORB_PROF_MARK) return;
    n->head.flags.pg_hint = 0;
    if (ai[1] + 1 >= w->pnslots) return;   /* no record (or a short one): D is cleared */
    const uint64_t a = w->pslot[ai[0]], b = w->pslot[ai[1]];
    if (a == KORB_PROF_UNCOUNTED || b == KORB_PROF_UNCOUNTED) return;
    const uint64_t t = total_first ? b : a;
    const uint64_t f = total_first ? (a > b ? a - b : 0) : b;
    struct korb_prof_armstat *const st = w->arm_st;
    const unsigned ki = n->head.kind == &kind_node_if ? 0 : n->head.kind == &kind_node_and ? 1 : 2;
    const uint64_t hi = t > f ? t : f, lo = t > f ? f : t;
    if (st) {
        if (hi == 0) st->nosite[ki]++;
        else {
            const unsigned cl = lo <= hi / KORB_ARM_K ? 2 : lo <= hi / 2 ? 1 : 0;   /* hi >= K * lo, without overflow */
            st->ran[ki]++; st->site[ki][cl]++; st->exec[ki][cl] += hi + lo;
            if (cl == 2) { if (t > f) st->hot_true[ki]++; else st->hot_false[ki]++; }
        }
    }
    if (!w->arm_on || hi == 0 || lo > hi / KORB_ARM_K) return;
    n->head.flags.pg_hint = t > f ? KORB_ARM_TRUE : KORB_ARM_FALSE;
}
void
korb_prof_arm_report(const struct korb_prof *const p)
{
    static const char *const nm[3] = {"node_if", "node_and", "node_or"};
    for (unsigned k = 0; k < 3; k++) {
        const struct korb_prof_armstat *const s = &p->arm_st;
        const uint64_t ex = s->exec[k][0] + s->exec[k][1] + s->exec[k][2], st = s->ran[k];
        fprintf(stderr, "koruby: arm %s: sites that ran %llu (never ran / uncounted %llu); ratio < 2: %llu sites %llu exec, 2..8: %llu sites %llu exec, "
                ">= 8: %llu sites %llu exec (%.1f%% of sites, %.1f%% of exec; true hot %llu, false hot %llu)\n",
                nm[k], (unsigned long long)st, (unsigned long long)s->nosite[k],
                (unsigned long long)s->site[k][0], (unsigned long long)s->exec[k][0], (unsigned long long)s->site[k][1], (unsigned long long)s->exec[k][1],
                (unsigned long long)s->site[k][2], (unsigned long long)s->exec[k][2], st ? 100.0 * (double)s->site[k][2] / (double)st : 0.0,
                ex ? 100.0 * (double)s->exec[k][2] / (double)ex : 0.0, (unsigned long long)s->hot_true[k], (unsigned long long)s->hot_false[k]);
    }
}
/* ---- a send site's C function (spec §14): 1 kind slot = digest | blk << 2 | 1, the digest naming "i<class path>" /
 * "s<class path>" among the shape names; the function is found again by that name and the site's method name ---- */
static const char *
korb_prof_name_find(const struct korb_prof_walk *const w, const uint64_t dig)
{
    const struct korb_prof_header *const h = (const struct korb_prof_header *)(const void *)w->pmap;
    const uint64_t end = h->shapes_off + h->shapes_len;
    for (uint64_t off = h->shapes_off; off + 16u <= end; ) {
        const uint8_t *const e = w->pmap + off;
        uint64_t dg; uint32_t nn, bl;
        memcpy(&dg, e, 8); memcpy(&nn, e + 8, 4); memcpy(&bl, e + 12, 4);
        if (bl > end - off - 16u) return NULL;
        if (dg == dig) return nn == 1 && bl > 1 && e[16 + bl - 1] == '\0' ? (const char *)(e + 16) : NULL;
        off += 16u + ((bl + 7u) & ~7u);
    }
    return NULL;
}
static void korb_prof_shnames_add(struct korb_prof_shnames *o, uint64_t dig, uint32_t nn, const char *b, uint32_t blen);
void
korb_prof_ic(struct korb_prof_walk *const w, const NODE *const n, struct korb_inlcache *const ic, const uint32_t mid)
{
    w->shape = hash_merge(w->shape, hash_uint32(0x63666e31u));
    switch (w->mode) {
      case KORB_PROF_SHAPE: case KORB_PROF_INSTALL: w->nslots++; break;
      case KORB_PROF_RECORD: {
        uint64_t s = 0;
        char nm[512];
        bool blk;
        /* only a site that showed nothing but C-method class hits; its last entry, though a flush may have emptied the cache */
        if (n->head.flags.ty_observed && (n->head.flags.ty_l & 0x7fu) == 1u << (KORB_SH_CFUNC - 1) &&
            korb_cfn_entry_name((struct korb_vm *)(uintptr_t)w->vm, ic->m, mid, nm, sizeof nm, &blk)) {
            const uint32_t l = (uint32_t)strlen(nm) + 1u;
            /* bits 3..9 = the function's body (enum korb_cinl): P's, so H does not turn on what the name resolves to at bind */
            uint64_t d = hash_merge(korb_prof_fnv(nm, l), hash_uint32(0x63666e31u)) & ~(uint64_t)0x3ff;
            if (d == 0) d = 0x400;
            if (w->shout) korb_prof_shnames_add(w->shout, d, 1, nm, l);
            s = d | ((uint64_t)korb_cinl_kind(korb_method_cfn(ic->m)) << 3) | (blk ? 4u : 0u) | ((n->head.flags.ty_r & 0x80u) ? 2u : 0u) | 1u;   /* 2: the site also missed (several classes) */
        }
        if (n->head.flags.ty_observed && (n->head.flags.ty_l & 0x7fu) == 1u << (KORB_SH_CFUNC - 1)) {
            const char *const tr = getenv("KORUBY_CFN_TRACE");   /* "rec <method> <cache filled> <named>" per C-only site */
            FILE *const f = tr && *tr ? fopen(tr, "a") : NULL;
            if (f) {
                fprintf(f, "rec %s %d %d\n", korb_sym_name(w->vm, mid), (int)(ic->klass != KORB_IC_NONE), (int)(s != 0));
                fclose(f);
            }
        }
        korb_prof_slot_push(w, s, 1);
        break;
      }
      case KORB_PROF_MARK: {
        const uint64_t s = w->nslots < w->pnslots ? w->pslot[w->nslots] : 0;
        /* once: an SD bound to the node holds the function as a hole's value */
        const char *const nm = w->site_on && (s & 1) && ic->cfn == NULL ? korb_prof_name_find(w, s & ~(uint64_t)0x3ff) : NULL;
        if (nm) {
            void (*fn)(void) = korb_cfn_site_fn(w->bind_vm, nm, mid, (s & 4) != 0);
            /* P's body is not this run's function's (the name resolves to another, or to none yet): the site never hits */
            if (korb_cinl_kind(fn) != ((s >> 3) & 0x7f)) fn = (void (*)(void))korb_cfn_unbound;
            /* a filled cache keys on its function being cfn (korb_ic_fill_raw) */
            if (ic->ckey != KORB_IC_NONE && (ic->m == NULL || korb_method_cfn(ic->m) != fn)) ic->ckey = KORB_IC_NONE;
            ic->cfn = fn; ic->cblk = (s & 4) != 0;
            /* one class only, and P's function has a body node: the site becomes its @pg_variant */
            if (!(s & 2) && fn != (void (*)(void))korb_cfn_unbound) korb_pg_site_make(w->bind_vm, (NODE *)(uintptr_t)n, (uint8_t)((s >> 3) & 0x7f));
            w->nkind++;
            const char *const tr = getenv("KORUBY_CFN_TRACE");   /* "<name> <method> <bound>" per site */
            FILE *const f = tr && *tr ? fopen(tr, "a") : NULL;
            if (f) {
                fprintf(f, "%s %s %d\n", nm, korb_sym_name(w->bind_vm, mid), (int)(fn != (void (*)(void))korb_cfn_unbound));
                fclose(f);
            }
        }
        w->nslots++;
        break;
      }
    }
}
/* H: that the SD takes a copy, and its constants (cfn is a hole of its own: the ordinal of the cache's address) */
node_hash_t
korb_ic_hash(const NODE *const n, const struct korb_inlcache *const ic)
{
    if (!korb_ic_bake_p(n, ic)) return 0;
    return hash_merge(hash_merge(hash_uint32(0x63666e31u), hash_uint32(ic->cblk)), hash_uint32(astro_hole_fn_ord(&ic->cfn)));
}
/* ---- an ivar site's shapes (spec §13): 5 slots = [visited | mega << 1, digest × 4], read from the site's inline cache ---- */
static void
korb_prof_shnames_add(struct korb_prof_shnames *const o, const uint64_t dig, const uint32_t nn, const char *const b, const uint32_t blen)
{
    for (uint32_t i = 0; i < o->n; i++) if (o->v[i].dig == dig) return;
    if (o->n == o->capa) {
        o->capa = o->capa ? o->capa * 2 : 64;
        o->v = realloc(o->v, sizeof(*o->v) * o->capa);
        if (!o->v) abort();
    }
    char *const c = malloc(blen + 1u);
    if (!c) abort();
    memcpy(c, b, blen);
    o->v[o->n++] = (struct korb_prof_shname){dig, nn, blen, c};
}
/* the digest of a shape's ivar names (never 0), noted in out */
static uint64_t
korb_prof_shape_dig(const struct korb_vm *const vm, const uint32_t shape, struct korb_prof_shnames *const out)
{
    const uint32_t nn = vm->shapes[shape].ivar_count;
    uint32_t *const syms = malloc(sizeof(uint32_t) * (nn + 1u));
    if (!syms) abort();
    uint32_t i = nn;
    for (uint32_t s = shape; s && i > 0; s = vm->shapes[s].parent) syms[--i] = vm->shapes[s].edge_sym;
    size_t blen = 0;
    for (i = 0; i < nn; i++) blen += (syms[i] < vm->sym_cnt ? vm->sym_lens[syms[i]] : 0) + 1u;
    char *const b = malloc(blen + 1u);
    if (!b) abort();
    size_t o = 0;
    for (i = 0; i < nn; i++) {
        const size_t l = syms[i] < vm->sym_cnt ? vm->sym_lens[syms[i]] : 0;
        if (l) memcpy(b + o, vm->sym_names[syms[i]], l);
        b[o + l] = '\0';
        o += l + 1u;
    }
    uint64_t d = hash_merge(korb_prof_fnv(b, blen), hash_uint32(nn));
    if (d == 0) d = 1;
    if (out) korb_prof_shnames_add(out, d, nn, b, (uint32_t)blen);
    free(b); free(syms);
    return d;
}
/* the shape a digest names in P, made in this run from its names (root, then one ivar at a time) */
static bool
korb_prof_shape_bind(const struct korb_prof_walk *const w, const uint64_t dig, uint32_t *const id)
{
    const struct korb_prof_header *const h = (const struct korb_prof_header *)(const void *)w->pmap;
    uint64_t off = h->shapes_off;
    const uint64_t end = h->shapes_off + h->shapes_len;
    while (off + 16u <= end) {
        const uint8_t *const e = w->pmap + off;
        uint64_t dg; uint32_t nn, bl;
        memcpy(&dg, e, 8); memcpy(&nn, e + 8, 4); memcpy(&bl, e + 12, 4);
        if (bl > end - off - 16u) return false;
        if (dg == dig) {
            uint32_t s = 1, rem = bl;
            const char *q = (const char *)(e + 16);
            for (uint32_t i = 0; i < nn; i++) {
                const size_t l = strnlen(q, rem);
                if (l >= rem) return false;
                s = korb_shape_child(w->bind_vm, s, korb_intern(w->bind_vm, q, l));
                q += l + 1u; rem -= (uint32_t)l + 1u;
            }
            *id = s;
            return true;
        }
        off += 16u + ((bl + 7u) & ~7u);
    }
    return false;
}
/* the group join: the shapes of both (b's first), mega once more than KORB_IVG_ENTRIES */
static void
korb_prof_shape_join(uint64_t *const a, const uint64_t *const b)
{
    uint64_t out[KORB_IVG_ENTRIES] = {0};
    unsigned n = 0;
    bool over = false;
    const uint64_t *const src[2] = {b, a};
    for (unsigned j = 0; j < 2; j++)
        for (unsigned i = 1; i <= KORB_IVG_ENTRIES; i++) {
            const uint64_t v = src[j][i];
            bool dup = v == 0;
            for (unsigned k = 0; k < n && !dup; k++) dup = out[k] == v;
            if (dup) continue;
            if (n < KORB_IVG_ENTRIES) out[n++] = v;
            else over = true;
        }
    a[0] = a[0] | b[0] | (over ? 2u : 0u);
    memcpy(a + 1, out, sizeof(out));
}
/* one entry of a P-filled cache (k < KORB_IVG_ENTRIES) */
static void
korb_ivg_put(struct korb_ivgcache *const ic, const unsigned k, const uint32_t id, const int32_t slot)
{
    switch (k) {
      case 0: ic->shape_id = id; ic->slot = slot; break;
      case 1: ic->shape_id2 = id; ic->slot2 = slot; break;
      case 2: ic->shape_id3 = id; ic->slot3 = slot; break;
      default: ic->shape_id4 = id; ic->slot4 = slot; break;
    }
}
void
korb_prof_ivg(struct korb_prof_walk *const w, struct korb_ivgcache *const ic, const uint32_t name)
{
    w->shape = hash_merge(w->shape, hash_uint32(0x73687033u));
    switch (w->mode) {
      case KORB_PROF_SHAPE: case KORB_PROF_INSTALL: w->nslots += 1u + KORB_IVG_ENTRIES; break;
      case KORB_PROF_RECORD: {
        uint64_t s[1 + KORB_IVG_ENTRIES] = {0};
        {
            const uint32_t ids[KORB_IVG_ENTRIES] = {ic->shape_id, ic->shape_id2, ic->shape_id3, ic->shape_id4};
            unsigned k = 0;
            for (unsigned i = 0; i < KORB_IVG_ENTRIES; i++) {
                if (ids[i] == 0) continue;
                s[0] |= 1;
                if (ids[i] != KORB_IVC_CLASS) s[1 + k++] = korb_prof_shape_dig(w->vm, ids[i], w->shout);
            }
            if (ic->flags & KORB_IVG_MEGA) s[0] |= 2;
        }
        for (unsigned i = 0; i <= KORB_IVG_ENTRIES; i++) korb_prof_slot_push(w, s[i], i == 0 ? 2 : 3);
        break;
      }
      case KORB_PROF_MARK: {   /* the cache from P (spec §13.4): the shapes that have the ivar first (entry 0 reads unchecked) */
        const uint64_t *const ps = w->nslots + 1u + KORB_IVG_ENTRIES <= w->pnslots ? &w->pslot[w->nslots] : NULL;
        if (w->shape_on && ps && ps[0] == 1) {   /* seen, at most KORB_IVG_ENTRIES shapes */
            uint32_t id[KORB_IVG_ENTRIES];
            int32_t sl[KORB_IVG_ENTRIES];
            unsigned n = 0;
            for (unsigned i = 1; i <= KORB_IVG_ENTRIES; i++) {
                if (ps[i] == 0 || !korb_prof_shape_bind(w, ps[i], &id[n])) continue;
                sl[n] = korb_shape_index(w->bind_vm, id[n], name);
                n++;
            }
            if (n) {
                struct korb_ivgcache f = {0};
                f.slot3 = f.slot4 = KORB_SHAPE_NONE;
                f.flags = KORB_IVG_FROM_P;
                unsigned k = 0;
                for (unsigned i = 0; i < n; i++) if (sl[i] >= 0) korb_ivg_put(&f, k++, id[i], sl[i]);
                if (k == 0) { f.slot = KORB_SHAPE_NONE; k = 1; }   /* no shape has it: entry 0 stays empty */
                for (unsigned i = 0; i < n && k < KORB_IVG_ENTRIES; i++) if (sl[i] < 0) korb_ivg_put(&f, k++, id[i], sl[i]);
                if (k < 2) f.slot2 = KORB_SHAPE_NONE;
                f.sck = w->sck_on ? ic->sck : 0;
                *ic = f;
                w->nshape++;
            }
        }
        w->nslots += 1u + KORB_IVG_ENTRIES;
        break;
      }
    }
}
/* node_ivar_set / node_ivar_arith's cache, in korb_prof_ivg's slots: head (1 seen, 2 several shapes, 4 a transition) and
 * the one shape.  MARK fills a site of one shape; the shape it transitions from is that shape's parent. */
void
korb_prof_ivc(struct korb_prof_walk *const w, struct korb_ivcache *const ic, const uint32_t name)
{
    w->shape = hash_merge(w->shape, hash_uint32(0x73687034u));
    switch (w->mode) {
      case KORB_PROF_SHAPE: case KORB_PROF_INSTALL: w->nslots += 1u + KORB_IVG_ENTRIES; break;
      case KORB_PROF_RECORD: {
        uint64_t s[1 + KORB_IVG_ENTRIES] = {0};
        if (ic->shape_id != 0) {
            s[0] = 1u | (ic->flags & KORB_IVC_MULTI ? 2u : 0u) | (ic->from_shape ? 4u : 0u);
            if (ic->shape_id != KORB_IVC_CLASS) s[1] = korb_prof_shape_dig(w->vm, ic->shape_id, w->shout);
        }
        for (unsigned i = 0; i <= KORB_IVG_ENTRIES; i++) korb_prof_slot_push(w, s[i], i == 0 ? 2 : 3);
        break;
      }
      case KORB_PROF_MARK: {
        const uint64_t *const ps = w->nslots + 1u + KORB_IVG_ENTRIES <= w->pnslots ? &w->pslot[w->nslots] : NULL;
        uint32_t id;
        if (w->shape_on && ps && (ps[0] & 3u) == 1 && ps[1] != 0 && ps[2] == 0 && korb_prof_shape_bind(w, ps[1], &id)) {
            const int32_t sl = korb_shape_index(w->bind_vm, id, name);
            if (sl >= 0) {
                const struct korb_shape *const sh = &w->bind_vm->shapes[id];
                const bool tr = (ps[0] & 4u) && sh->edge_sym == name && sh->parent != 0;
                *ic = (struct korb_ivcache){ .shape_id = id, .slot = sl, .from_shape = tr ? sh->parent : 0, .flags = KORB_IVC_FROM_P,
                                             .sck = w->sck_on ? ic->sck : 0 };
                w->nshape++;
            }
        }
        w->nslots += 1u + KORB_IVG_ENTRIES;
        break;
      }
    }
}
/* H: the slot, whether the copy tests a transition (the ids are holes) and the self check's bits; 0 = not from P */
node_hash_t
korb_ivc_hash(const struct korb_ivcache *const ic)
{
    if (!(ic->flags & KORB_IVC_FROM_P)) return 0;
    node_hash_t h = hash_merge(hash_merge(hash_uint32(0x73687034u), hash_uint32((uint32_t)ic->slot)), hash_uint32(ic->from_shape != 0));
    /* the ids are equal holes: which of the body's ids are the same one (the copy's fields in koruby_gen.rb's order) */
    h = hash_merge(h, hash_uint32(astro_hole_eq_ord(ic->shape_id)));
    if (ic->from_shape != 0) h = hash_merge(h, hash_uint32(astro_hole_eq_ord(ic->from_shape)));
    return ic->sck ? hash_merge(h, hash_uint32(0x73636b00u + ic->sck)) : h;
}
/* H: a P-filled cache's slots (the ids are holes); 0 = not from P, so the body keeps its H */
node_hash_t
korb_ivg_hash(const struct korb_ivgcache *const ic)
{
    if (!(ic->flags & KORB_IVG_FROM_P)) return 0;
    const int32_t sl[KORB_IVG_ENTRIES] = {ic->slot, ic->slot2, ic->slot3, ic->slot4};
    const uint32_t id[KORB_IVG_ENTRIES] = {ic->shape_id, ic->shape_id2, ic->shape_id3, ic->shape_id4};
    node_hash_t h = hash_uint32(0x73687033u);
    for (unsigned k = 0; k < KORB_IVG_ENTRIES; k++) {
        h = hash_merge(h, hash_uint32((uint32_t)sl[k] + 2u));
        if (sl[k] != KORB_SHAPE_NONE) h = hash_merge(h, hash_uint32(astro_hole_eq_ord(id[k])));   /* an equal hole, as korb_ivc_hash */
    }
    return ic->sck ? hash_merge(h, hash_uint32(0x73636b00u + ic->sck)) : h;
}

/* ---- §13.7 a def body's LEAD site (the parser's mark): where its miss finds the body to rerun ---- */
static const struct korb_sck_ent *
korb_sck_get(const struct korb_sck_map *const m, const void *const k)
{
    if (!m->t) return NULL;
    for (uint32_t i = korb_prof_ptr_slot(k, m->mask); m->t[i].k; i = (i + 1) & m->mask) if (m->t[i].k == k) return &m->t[i];
    return NULL;
}
static void
korb_sck_put(struct korb_sck_map *const m, const void *const k, NODE *const root, const uint32_t fs)
{
    if (!m->t || (m->n + 1) * 2 > m->mask) {
        const struct korb_sck_map o = *m;
        const uint32_t sz = o.t ? (o.mask + 1) * 2 : 64;
        m->t = calloc(sz, sizeof(*m->t)); m->mask = sz - 1; m->n = 0;
        if (!m->t) abort();
        for (uint32_t i = 0; o.t && i <= o.mask; i++) if (o.t[i].k) korb_sck_put(m, o.t[i].k, o.t[i].root, o.t[i].fs);
        free(o.t);
    }
    uint32_t i = korb_prof_ptr_slot(k, m->mask);
    while (m->t[i].k && m->t[i].k != k) i = (i + 1) & m->mask;
    if (!m->t[i].k) m->n++;
    m->t[i] = (struct korb_sck_ent){ k, root, fs };
}
void
korb_sck_lead_add(struct korb_vm *const vm, const void *const home, NODE *const body, const uint32_t locals_cnt)
{
    if (!vm->sck_leads && !(vm->sck_leads = calloc(1, sizeof(*vm->sck_leads)))) abort();
    korb_sck_put(vm->sck_leads, home, body, locals_cnt);
}
/* every LEAD body and its frame size (main.c's req_ast emit) */
void
korb_sck_lead_each(const struct korb_vm *const vm, void (*const fn)(NODE *, uint32_t, void *), void *const a)
{
    const struct korb_sck_map *const m = vm->sck_leads;
    for (uint32_t i = 0; m && m->t && i <= m->mask; i++) if (m->t[i].k) fn(m->t[i].root, m->t[i].fs, a);
}
bool
korb_sck_root(const struct korb_vm *const vm, const void *const home, NODE **const root, uint32_t *const locals_cnt)
{
    const struct korb_sck_ent *const e = vm->sck_leads ? korb_sck_get(vm->sck_leads, home) : NULL;
    if (!e) return false;
    *root = e->root; *locals_cnt = e->fs;
    return true;
}

/* §5: calls >= min and count * k < calls; k = 0 means "never dispatched" */
static bool
korb_prof_cold(const uint64_t cnt, const uint64_t calls, const uint64_t min, const uint64_t k)
{
    if (cnt == KORB_PROF_UNCOUNTED || calls == 0 || calls < min) return false;
    if (k == 0) return cnt == 0;
    return cnt < calls / k + (calls % k != 0);   /* cnt * k < calls without overflow */
}
void
korb_prof_count_child(struct korb_prof_walk *const w, NODE *const n)
{
    w->shape = hash_merge(w->shape, hash_uint32(0x636e7432u));
    switch (w->mode) {
      case KORB_PROF_SHAPE: w->nslots += 2; break;
      case KORB_PROF_INSTALL: korb_prof_install1(n); break;
      case KORB_PROF_RECORD:
        korb_prof_slot_push(w, n == NULL ? 0 : korb_prof_counted(n) ? n->head.hash_opt : KORB_PROF_UNCOUNTED, 0);
        korb_prof_slot_push(w, 0, 0);
        break;
      case KORB_PROF_MARK:
        if (n && w->nslots + 1 < w->pnslots) {
            w->ncount++;
            n->head.flags.pg_cold = korb_prof_cold(w->pslot[w->nslots], w->calls, w->min, w->k);
            w->ncold += n->head.flags.pg_cold;
        }
        else if (n) n->head.flags.pg_cold = false;   /* no record: D is cleared */
        w->nslots += 2;
        break;
    }
    korb_prof_child(w, n);
}
static void
korb_prof_install_walk(NODE *const e)
{
    if (!e) return;
    korb_prof_install1(e);
    struct korb_prof_walk w = {0};
    w.root = e; w.mode = KORB_PROF_INSTALL;
    korb_prof_visit(&w, e);
}
void
korb_prof_install(NODE *const ast, const uint32_t from)
{
    korb_prof_install_walk(ast);
    for (uint32_t i = from; i < code_repo_count(); i++) korb_prof_install_walk(code_repo_body_at(i));
}

/* ---- the file ---- */
/* this app's P in another fmt / schema: its counts cannot be read, so a collecting run replaces it (magic..app_key keep
 * their place in every fmt) */
static bool
korb_prof_older(const uint8_t *const m, const size_t len, const uint64_t app_key)
{
    if (len < offsetof(struct korb_prof_header, app_key) + sizeof(uint64_t)) return false;
    const struct korb_prof_header *const h = (const struct korb_prof_header *)(const void *)m;
    return memcmp(h->magic, korb_prof_magic, 8) == 0 && h->app_key == app_key &&
           (h->fmt_version != KORB_PROF_FMT || h->schema_version != KORB_PROF_SCHEMA);
}

static bool
korb_prof_valid(const uint8_t *const m, const size_t len, const uint64_t app_key)
{
    if (len < sizeof(struct korb_prof_header)) return false;
    const struct korb_prof_header *const h = (const struct korb_prof_header *)(const void *)m;
    if (memcmp(h->magic, korb_prof_magic, 8) != 0 || h->fmt_version != KORB_PROF_FMT || h->schema_version != KORB_PROF_SCHEMA ||
        h->app_key != app_key) return false;
    if (h->nbuckets == 0 || (h->nbuckets & (h->nbuckets - 1)) != 0 || h->records_off > len ||
        (uint64_t)h->nbuckets * 8 > len - sizeof(*h)) return false;
    const uint64_t *const b = (const uint64_t *)(const void *)(m + sizeof(*h));
    uint32_t n = 0;
    for (uint32_t i = 0; i < h->nbuckets; i++) {
        if (b[i] == 0) continue;
        if (b[i] % 8 != 0 || b[i] < h->records_off || b[i] > len - sizeof(struct korb_prof_record)) return false;
        const struct korb_prof_record *const r = (const struct korb_prof_record *)(const void *)(m + b[i]);
        if ((uint64_t)r->nslots > (len - b[i] - sizeof(*r)) / 8) return false;
        n++;
    }
    if (h->strtab_len != 0 && (h->strtab_len != sizeof(struct korb_prof_frozen) || h->strtab_off % 8 != 0 ||
                               h->strtab_off > len - sizeof(struct korb_prof_frozen) ||
                               memcmp(m + h->strtab_off, korb_prof_frozen_magic, 8) != 0)) return false;
    if (h->shapes_len != 0 && (h->shapes_off % 8 != 0 || h->shapes_off > len || h->shapes_len > len - h->shapes_off)) return false;
    return n == h->nrecords;
}
static const struct korb_prof_frozen *
korb_prof_frozen_of(const uint8_t *const m)
{
    const struct korb_prof_header *const h = (const struct korb_prof_header *)(const void *)m;
    return h->strtab_len ? (const struct korb_prof_frozen *)(const void *)(m + h->strtab_off) : NULL;
}

static const uint8_t *
korb_prof_map(const int fd, size_t *const len)
{
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) return NULL;
    void *const p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) return NULL;
    *len = (size_t)st.st_size;
    return p;
}

static const struct korb_prof_record *
korb_prof_lookup(const uint8_t *const m, const uint64_t hn)
{
    const struct korb_prof_header *const h = (const struct korb_prof_header *)(const void *)m;
    const uint64_t *const b = (const uint64_t *)(const void *)(m + sizeof(*h));
    const uint32_t mask = h->nbuckets - 1;
    for (uint32_t i = (uint32_t)hn & mask, k = 0; k < h->nbuckets && b[i]; i = (i + 1) & mask, k++) {
        const struct korb_prof_record *const r = (const struct korb_prof_record *)(const void *)(m + b[i]);
        if (r->hn == hn) return r;
    }
    return NULL;
}

static uint64_t
korb_prof_env_u64(const char *const name, const uint64_t dflt)
{
    const char *const e = getenv(name);
    return e && *e ? strtoull(e, NULL, 10) : dflt;
}

/* the app = the main script's real path, taken before the program runs (a Dir.chdir must not move it) */
uint64_t
korb_prof_app_key(const char *const script)
{
    char *const rp = script ? realpath(script, NULL) : NULL;
    const char *const a = rp ? rp : script ? script : "-";
    const uint64_t k = korb_prof_fnv(a, strlen(a));
    free(rp);
    return k;
}
/* where the app's P is read and published: KORUBY_PROF_FILE, else <real path of the script>.prof; NULL for -e / stdin */
char *
korb_prof_app_dest(const char *const script)
{
    const char *const e = getenv("KORUBY_PROF_FILE");
    if (e && *e) {
        if (e[0] == '/') return strdup(e);
        char *const cwd = getcwd(NULL, 0);
        if (!cwd) return NULL;
        const size_t n = strlen(cwd) + strlen(e) + 2;
        char *const s = malloc(n);
        if (!s) abort();
        snprintf(s, n, "%s/%s", cwd, e);
        free(cwd);
        return s;
    }
    if (!script || strcmp(script, "-e") == 0 || strcmp(script, "-") == 0) return NULL;
    char *const rp = realpath(script, NULL);
    if (!rp) return NULL;
    const size_t n = strlen(rp) + sizeof(".prof");
    char *const s = malloc(n);
    if (!s) abort();
    snprintf(s, n, "%s.prof", rp);
    free(rp);
    return s;
}

/* mode: KORB_PROF_OPEN_COLLECT (a --plain run), _BAKE (the rule from the environment, now), _APP (the rule the file carries;
 * a file without one is not an app's P).  NULL when an app's P is missing or not usable. */
struct korb_prof *
korb_prof_open(const char *const path, const uint64_t app_key, const int mode)
{
    struct korb_prof *const p = calloc(1, sizeof(*p));
    if (!p) abort();
    p->collect = mode == KORB_PROF_OPEN_COLLECT;
    p->path = strdup(path);
    p->app_key = app_key;
    memcpy(p->rule.magic, korb_prof_frozen_magic, 8);
    p->rule.rule_version = KORB_PROF_RULE;
    p->rule.min = korb_prof_env_u64("KORUBY_PROFILE_MIN", 1);
    p->rule.k = korb_prof_env_u64("KORUBY_PROFILE_K", 0);
    p->rule.flags = (korb_prof_env_u64("KORUBY_PROFILE_KIND", 1) != 0 ? 1u : 0u);
    if (p->rule.flags && korb_prof_env_u64("KORUBY_PROFILE_SITE", 1) != 0) p->rule.flags |= 2u;
    if (korb_prof_env_u64("KORUBY_PROFILE_SHAPE", 1) != 0) p->rule.flags |= 4u;
    if ((p->rule.flags & 4u) && korb_prof_env_u64("KORUBY_PROFILE_SELFCK", 1) != 0) p->rule.flags |= 8u;   /* §13.7 */
    if (korb_prof_env_u64("KORUBY_PROFILE_ARM", 1) != 0) p->rule.flags |= 16u;   /* PGARM */
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        size_t len = 0;
        const uint8_t *const m = korb_prof_map(fd, &len);
        close(fd);
        const struct korb_prof_frozen *const fz = m && korb_prof_valid(m, len, app_key) ? korb_prof_frozen_of(m) : NULL;
        if (mode == KORB_PROF_OPEN_APP && (!fz || fz->rule_version != KORB_PROF_RULE)) {
            if (m) { munmap((void *)m, len); fprintf(stderr, "koruby: profile %s: not a P this app's bake published, ignored\n", path); }
        }
        else if (m && korb_prof_valid(m, len, app_key)) {
            p->map = m; p->map_len = len; p->hdr = (const void *)m;
            if (mode == KORB_PROF_OPEN_APP) p->rule = *fz;
        }
        else if (m) { munmap((void *)m, len); fprintf(stderr, "koruby: profile %s: not this app's or a different version, ignored\n", path); }
    }
    if (mode == KORB_PROF_OPEN_APP && !p->map) { free(p->path); free(p); return NULL; }
    return p;
}

/* the app's P from a bake: p's records + the rule it decided D with, written to a new file beside dest and renamed over it */
bool
korb_prof_app_publish(const struct korb_prof *const p, const char *const dest)
{
    if (!p->map) return false;
    const size_t base = p->hdr->strtab_len ? (size_t)p->hdr->strtab_off : (p->map_len + 7) & ~(size_t)7;
    struct korb_prof_header h = *p->hdr;
    h.rule_version = KORB_PROF_RULE;
    h.strtab_off = base; h.strtab_len = sizeof(struct korb_prof_frozen);
    const size_t dl = strlen(dest);
    char *const tmp = malloc(dl + 8);
    if (!tmp) abort();
    snprintf(tmp, dl + 8, "%s.XXXXXX", dest);
    const int fd = mkstemp(tmp);   /* O_EXCL: two bakes never share a temp file */
    FILE *const f = fd >= 0 ? fdopen(fd, "wb") : NULL;
    static const uint8_t zero[8] = {0};
    const size_t body = base < p->map_len ? base : p->map_len;
    bool ok = f && fwrite(&h, sizeof(h), 1, f) == 1 &&
              fwrite(p->map + sizeof(h), 1, body - sizeof(h), f) == body - sizeof(h) &&
              fwrite(zero, 1, base - body, f) == base - body &&
              fwrite(&p->rule, sizeof(p->rule), 1, f) == 1;
    if (f) ok = (fclose(f) == 0) && ok;
    else if (fd >= 0) close(fd);
    if (ok) ok = chmod(tmp, 0644) == 0 && rename(tmp, dest) == 0;
    if (!ok) {
        fprintf(stderr, "koruby: profile: cannot publish %s\n", dest);
        if (fd >= 0) unlink(tmp);
    }
    free(tmp);
    return ok;
}
/* an AOT bake of the app: its published P names SDs with D this bake did not make; only a file a bake of this app wrote goes */
void
korb_prof_app_drop(const char *const dest, const uint64_t app_key)
{
    const int fd = open(dest, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    size_t len = 0;
    const uint8_t *const m = korb_prof_map(fd, &len);
    close(fd);
    if (!m) return;
    const bool ours = korb_prof_valid(m, len, app_key) && korb_prof_frozen_of(m) != NULL;
    munmap((void *)m, len);
    if (ours && unlink(dest) != 0) fprintf(stderr, "koruby: profile: cannot remove %s\n", dest);
}

/* ---- ΔP of this run ---- */
static uint64_t korb_prof_sat_add(const uint64_t a, const uint64_t b) { return a > UINT64_MAX - b ? UINT64_MAX : a + b; }
/* the kind join (§4): word = value << 2 | poly << 1 | visited */
static uint64_t
korb_prof_join(const uint64_t a, const uint64_t b)
{
    if (!(a & 1)) return b;
    if (!(b & 1)) return a;
    if ((a | b) & 2) return 3;
    return a == b ? a : 3;
}

struct korb_prof_recs { struct korb_prof_rec *v; uint32_t n, capa; };

static struct korb_prof_rec *
korb_prof_recs_find(const struct korb_prof_recs *const rs, const uint64_t hn)
{
    for (uint32_t i = 0; i < rs->n; i++) if (rs->v[i].r.hn == hn) return &rs->v[i];
    return NULL;
}
static struct korb_prof_rec *
korb_prof_recs_push(struct korb_prof_recs *const rs)
{
    if (rs->n == rs->capa) {
        rs->capa = rs->capa ? rs->capa * 2 : 256;
        rs->v = realloc(rs->v, sizeof(*rs->v) * rs->capa);
        if (!rs->v) abort();
    }
    struct korb_prof_rec *const r = &rs->v[rs->n++];
    memset(r, 0, sizeof(*r));
    return r;
}

/* a (ΔP or P) record into the merged set: same hn and shape add up, a changed shape replaces */
static void
korb_prof_merge_into(struct korb_prof_recs *const rs, const struct korb_prof_record *const r, const uint64_t *const slot,
                     const uint8_t *const stype)
{
    struct korb_prof_rec *d = korb_prof_recs_find(rs, r->hn);
    if (d && (d->r.shape != r->shape || d->r.h != r->h || d->r.nslots != r->nslots)) return;   /* ΔP goes in first and wins */
    if (!d) {
        d = korb_prof_recs_push(rs);
        d->r = *r;
        d->slot = calloc(r->nslots + 1, sizeof(uint64_t));
        d->stype = calloc(r->nslots + 1, 1);
        if (!d->slot || !d->stype) abort();
        memcpy(d->slot, slot, sizeof(uint64_t) * r->nslots);
        if (stype) memcpy(d->stype, stype, r->nslots);
        return;
    }
    d->r.calls = korb_prof_sat_add(d->r.calls, r->calls);
    for (uint32_t i = 0; i < r->nslots; i++) {
        if (d->stype[i] == 2 && i + KORB_IVG_ENTRIES < r->nslots) { korb_prof_shape_join(&d->slot[i], &slot[i]); i += KORB_IVG_ENTRIES; }
        else d->slot[i] = d->stype[i] ? korb_prof_join(d->slot[i], slot[i]) : korb_prof_sat_add(d->slot[i], slot[i]);
    }
}

static void
korb_prof_entry_rec(struct korb_prof_recs *const rs, const struct korb_vm *const vm, const struct korb_prof_set *const es, NODE *const e,
                    struct korb_prof_shnames *const shout)
{
    if (!korb_prof_counted(e) || e->head.hash_opt == 0) return;
    struct korb_prof_walk w = {0};
    w.vm = vm; w.root = e; w.entries = es; w.mode = KORB_PROF_RECORD; w.shout = shout;
    korb_prof_visit(&w, e);
    struct korb_prof_record r = {0};
    r.h = HASH(e);
    r.hn = hash_merge(r.h, w.names);
    r.shape = hash_merge(w.shape, hash_uint32(w.nslots));
    r.calls = e->head.hash_opt;
    r.nslots = w.nslots;
    const uint64_t none = 0;
    const uint8_t tnone = 0;
    korb_prof_merge_into(rs, &r, w.slot ? w.slot : &none, w.stype ? w.stype : &tnone);
    free(w.stype); free(w.slot);
}

/* ---- D from P (a --pg-compile bake, and a run of the app with its P) ---- */
static void
korb_prof_entries_sync(struct korb_prof *const p)
{
    const uint32_t cnt = code_repo_count();
    if (p->bake_entries.t && p->entries_gen == code_repo_gen()) return;
    /* only rows added since (an add steps gen and count by one each, a purge steps gen alone): every file load comes here */
    if (p->bake_entries.t && cnt >= p->entries_cnt && code_repo_gen() - p->entries_gen == cnt - p->entries_cnt && (uint64_t)(cnt + 1) * 2 <= (uint64_t)p->bake_entries.mask + 1) {
        for (uint32_t i = p->entries_cnt; i < cnt; i++) korb_prof_set_add(&p->bake_entries, code_repo_body_at(i));
        p->entries_gen = code_repo_gen(); p->entries_cnt = cnt;
        return;
    }
    free(p->bake_entries.t);
    uint32_t sz = 64;
    while (sz < (cnt + 1) * 2) sz *= 2;
    p->bake_entries.t = calloc(sz, sizeof(*p->bake_entries.t)); p->bake_entries.mask = sz - 1;
    if (!p->bake_entries.t) abort();
    for (uint32_t i = 0; i < cnt; i++) korb_prof_set_add(&p->bake_entries, code_repo_body_at(i));
    p->entries_gen = code_repo_gen(); p->entries_cnt = cnt;
}
/* b's record by Hn when its h and shape match, else NULL.  H here must be H0: find every body's record before marking any
 * (an outer body's H covers its blocks' marks). */
const struct korb_prof_record *
korb_prof_find_rec(const struct korb_vm *const vm, struct korb_prof *const p, NODE *const b)
{
    if (!p->map) return NULL;
    korb_prof_entries_sync(p);
    struct korb_prof_walk w = {0};
    w.vm = vm; w.root = b; w.entries = &p->bake_entries; w.mode = KORB_PROF_SHAPE;
    korb_prof_visit(&w, b);
    const uint64_t h = HASH(b);
    const struct korb_prof_record *const r = korb_prof_lookup(p->map, hash_merge(h, w.names));
    if (!r || r->h != h || r->nslots != w.nslots || r->shape != hash_merge(w.shape, hash_uint32(w.nslots))) return NULL;
    return r;
}
uint64_t korb_prof_rec_hn(const struct korb_prof_record *const r) { return r->hn; }
uint64_t korb_prof_rec_h(const struct korb_prof_record *const r) { return r->h; }   /* H0: the body's H before D */
uint64_t korb_prof_rec_calls(const struct korb_prof_record *const r) { return r->calls; }   /* entries the collecting runs counted */
/* D from r onto b's own nodes (up to its nested entries); r == NULL clears them.  Returns the marks. */
int
korb_prof_apply(const struct korb_vm *const vm, struct korb_prof *const p, NODE *const b, const struct korb_prof_record *const r,
                uint32_t *const ncount, uint32_t *const nkind)
{
    korb_prof_entries_sync(p);
    struct korb_prof_walk m = {0};
    m.vm = vm; m.root = b; m.entries = &p->bake_entries; m.mode = KORB_PROF_MARK;
    if (r) { m.pslot = (const uint64_t *)(const void *)(r + 1); m.pnslots = r->nslots; m.calls = r->calls; }
    m.min = p->rule.min; m.k = p->rule.k;
    m.kind_on = r && (p->rule.flags & 1u);
    m.site_on = m.kind_on && (p->rule.flags & 2u);
    m.shape_on = r && (p->rule.flags & 4u);
    m.pmap = p->map;
    m.sck_on = (p->rule.flags & 8u) != 0;
    m.arm_on = (p->rule.flags & 16u) != 0; m.arm_st = &p->arm_st;
    m.bind_vm = (struct korb_vm *)(uintptr_t)vm;   /* binding D's shapes may create them (libc, no GC) */
    korb_prof_visit(&m, b);
    if (ncount) *ncount += m.ncount;
    if (nkind) *nkind += m.nkind + m.nshape;
    return (int)(m.ncold + m.nkind + m.nshape);
}

static uint32_t korb_prof_rec_size(const struct korb_prof_record *const r) { return (uint32_t)(sizeof(*r) + 8u * r->nslots); }

static bool
korb_prof_write_file(const char *const tmp, const struct korb_prof_recs *const rs, const uint64_t app_key,
                     const struct korb_prof_shnames *const sn)
{
    uint32_t nb = 16;
    while (nb < rs->n * 2u) nb *= 2;
    struct korb_prof_header h = {0};
    memcpy(h.magic, korb_prof_magic, 8);
    h.fmt_version = KORB_PROF_FMT; h.schema_version = KORB_PROF_SCHEMA; h.rule_version = KORB_PROF_RULE;
    h.app_key = app_key; h.nbuckets = nb; h.nrecords = rs->n;
    h.records_off = sizeof(h) + 8ull * nb;
    uint64_t *const b = calloc(nb, 8);
    if (!b) abort();
    uint64_t off = h.records_off;
    for (uint32_t i = 0; i < rs->n; i++) {
        uint32_t j = (uint32_t)rs->v[i].r.hn & (nb - 1);
        while (b[j]) j = (j + 1) & (nb - 1);
        b[j] = off;
        off += korb_prof_rec_size(&rs->v[i].r);
    }
    h.shapes_off = off;
    for (uint32_t i = 0; i < sn->n; i++) h.shapes_len += 16u + ((sn->v[i].blen + 7u) & ~7u);
    FILE *const f = fopen(tmp, "wb");
    bool ok = f != NULL;
    if (ok) {
        static const uint8_t zero[8] = {0};
        ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(b, 8, nb, f) == nb;
        for (uint32_t i = 0; ok && i < rs->n; i++)
            ok = fwrite(&rs->v[i].r, sizeof(rs->v[i].r), 1, f) == 1 &&
                 fwrite(rs->v[i].slot, 8, rs->v[i].r.nslots, f) == rs->v[i].r.nslots;
        for (uint32_t i = 0; ok && i < sn->n; i++) {
            const struct korb_prof_shname *const e = &sn->v[i];
            const uint32_t pad = ((e->blen + 7u) & ~7u) - e->blen;
            ok = fwrite(&e->dig, 8, 1, f) == 1 && fwrite(&e->nn, 4, 1, f) == 1 && fwrite(&e->blen, 4, 1, f) == 1 &&
                 fwrite(e->b, 1, e->blen, f) == e->blen && fwrite(zero, 1, pad, f) == pad;
        }
        ok = (fclose(f) == 0) && ok;
    }
    free(b);
    return ok;
}

static void
korb_prof_dump_text(const char *const out, const struct korb_prof_recs *const rs)
{
    FILE *const f = fopen(out, "w");
    if (!f) return;
    fprintf(f, "# fmt %u schema %u rule %u records %u\n", KORB_PROF_FMT, KORB_PROF_SCHEMA, KORB_PROF_RULE, rs->n);
    for (uint32_t i = 0; i < rs->n; i++) {
        const struct korb_prof_record *const r = &rs->v[i].r;
        fprintf(f, "%016llx\t%016llx\t%016llx\t%llu\t%u", (unsigned long long)r->hn, (unsigned long long)r->h,
                (unsigned long long)r->shape, (unsigned long long)r->calls, r->nslots);
        for (uint32_t k = 0; k < r->nslots; k++) fprintf(f, "%c%llu", k ? ' ' : '\t', (unsigned long long)rs->v[i].slot[k]);
        fputc('\n', f);
    }
    fclose(f);
}

/* exit: ΔP = the entries this run counted; under the lock, re-read the file, add, write a temp file, rename */
void
korb_prof_exit(const struct korb_vm *const vm, struct korb_prof *const p, NODE *const ast)
{
    if (!p->collect) return;
    const uint32_t cnt = code_repo_count();
    struct korb_prof_set es = {NULL, 0};
    uint32_t sz = 64;
    while (sz < (cnt + 1) * 2) sz *= 2;
    es.t = calloc(sz, sizeof(*es.t)); es.mask = sz - 1;
    if (!es.t) abort();
    for (uint32_t i = 0; i < cnt; i++) korb_prof_set_add(&es, code_repo_body_at(i));
    if (ast) korb_prof_set_add(&es, ast);
    struct korb_prof_recs rs = {0};
    struct korb_prof_shnames sn = {0};
    if (ast) korb_prof_entry_rec(&rs, vm, &es, ast, &sn);
    for (uint32_t i = 0; i < cnt; i++) korb_prof_entry_rec(&rs, vm, &es, code_repo_body_at(i), &sn);
    const uint32_t ndelta = rs.n;

    const size_t pl = strlen(p->path);
    char *const lock = malloc(pl + 32), *const tmp = malloc(pl + 32);
    if (!lock || !tmp) abort();
    snprintf(lock, pl + 32, "%s.lock", p->path);
    snprintf(tmp, pl + 32, "%s.tmp.%ld", p->path, (long)getpid());
    const int lfd = open(lock, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (lfd < 0 || flock(lfd, LOCK_EX) != 0) { fprintf(stderr, "koruby: profile %s: cannot lock\n", lock); goto done; }
    const int fd = open(p->path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        size_t len = 0;
        const uint8_t *const m = korb_prof_map(fd, &len);
        close(fd);
        if (m && korb_prof_valid(m, len, p->app_key)) {
            const struct korb_prof_header *const h = (const void *)m;
            const uint64_t *const b = (const uint64_t *)(const void *)(m + sizeof(*h));
            for (uint32_t i = 0; i < h->nbuckets; i++) {
                if (!b[i]) continue;
                const struct korb_prof_record *const r = (const void *)(m + b[i]);
                struct korb_prof_rec *const d = korb_prof_recs_find(&rs, r->hn);
                /* a slot's type comes from this run's walk; a record this run did not see is copied whole */
                korb_prof_merge_into(&rs, r, (const uint64_t *)(const void *)(r + 1), d ? d->stype : NULL);
            }
            /* the file's shape names go on (a record kept whole names them) */
            for (uint64_t off = h->shapes_off; h->shapes_len && off + 16u <= h->shapes_off + h->shapes_len; ) {
                uint64_t dg; uint32_t nn, bl;
                memcpy(&dg, m + off, 8); memcpy(&nn, m + off + 8, 4); memcpy(&bl, m + off + 12, 4);
                if (bl > h->shapes_off + h->shapes_len - off - 16u) break;
                korb_prof_shnames_add(&sn, dg, nn, (const char *)(m + off + 16), bl);
                off += 16u + ((bl + 7u) & ~7u);
            }
        }
        const bool foreign = m && !korb_prof_valid(m, len, p->app_key);
        const bool older = foreign && korb_prof_older(m, len, p->app_key);
        if (m) munmap((void *)m, len);
        if (older) fprintf(stderr, "koruby: profile %s: this app's in another format, collected afresh\n", p->path);
        else if (foreign) { fprintf(stderr, "koruby: profile %s: another app's or version's, not overwritten\n", p->path); goto unlock; }
    }
    if (korb_prof_write_file(tmp, &rs, p->app_key, &sn) && rename(tmp, p->path) == 0) {
        if (getenv("KORUBY_PROFILE_VERBOSE"))
            fprintf(stderr, "koruby: profile %s: %u entries this run, %u records\n", p->path, ndelta, rs.n);
    }
    else { fprintf(stderr, "koruby: profile %s: write failed\n", p->path); unlink(tmp); }
    {
        const char *const dump = getenv("KORUBY_PROFILE_DUMP");
        if (dump) korb_prof_dump_text(dump, &rs);
    }
unlock:
    flock(lfd, LOCK_UN);
done:
    if (lfd >= 0) close(lfd);
    free(lock); free(tmp);
    for (uint32_t i = 0; i < rs.n; i++) { free(rs.v[i].slot); free(rs.v[i].stype); }
    free(rs.v); free(es.t);
    for (uint32_t i = 0; i < sn.n; i++) free(sn.v[i].b);
    free(sn.v);
}
