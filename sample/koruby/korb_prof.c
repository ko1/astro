/* Profile P (docs/profile_spec.md, prototype): Hn, the shape digest, the P file.  Included by node.c.
 * KORUBY_PROFILE=<file>: a --plain run counts its entries and merges what it saw into <file> at exit. */
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#define KORB_PROF_FMT    1u
#define KORB_PROF_SCHEMA 1u   /* what is counted / seen: bump when a slot's meaning changes */
#define KORB_PROF_RULE   1u   /* decide / plan */

static const char korb_prof_magic[8] = {'K', 'O', 'R', 'B', 'P', 'R', 'O', 'F'};

struct korb_prof_header {
    char     magic[8];
    uint32_t fmt_version, schema_version, rule_version, reserved;
    uint64_t app_key;
    uint32_t nbuckets, nrecords;
    uint64_t strtab_off, strtab_len, records_off;
};
struct korb_prof_record {
    uint64_t hn, h, shape, oh_hint, calls;
    uint32_t nslots, reserved;
    /* uint64_t slot[nslots] follows */
};
_Static_assert(sizeof(struct korb_prof_header) == 64, "P header layout");
_Static_assert(sizeof(struct korb_prof_record) == 48, "P record layout");

/* one entry's ΔP (or a record read back), slots in walk order; stype[i]: 0 = count (add), 1 = kind (join) */
struct korb_prof_rec {
    struct korb_prof_record r;
    uint64_t *slot;
    uint8_t *stype;
};

struct korb_prof {
    char *path;
    uint64_t app_key;
    /* P as read at startup (mmap'd, validated); ΔP never goes back into it */
    const uint8_t *map; size_t map_len;
    const struct korb_prof_header *hdr;
};

struct korb_prof_set { const NODE **t; uint32_t mask; };

struct korb_prof_walk {
    const struct korb_vm *vm;
    const NODE *root;
    const struct korb_prof_set *entries;
    node_hash_t names, shape;
    uint32_t nslots;
};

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
    else if (n != w->root && korb_prof_set_has(w->entries, n)) {
        const char *const k = n->head.kind->default_dispatcher_name;
        w->shape = hash_merge(hash_merge(w->shape, hash_uint32(0x656e7472u)), korb_prof_fnv(k, strlen(k)));
    }
    else korb_prof_visit(w, n);
}
void
korb_prof_sym(struct korb_prof_walk *const w, const uint32_t id)
{
    const struct korb_vm *const vm = w->vm;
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
/* EXPERIMENT: the entry's count lives in head.hash_opt, as PGCOLD's does (unused until a bake computes Hopt) */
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
void
korb_prof_install(NODE *const ast, const uint32_t from)
{
    korb_prof_install1(ast);
    for (uint32_t i = from; i < code_repo_count(); i++) korb_prof_install1(code_repo_body_at(i));
}

/* ---- the file ---- */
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
    return n == h->nrecords;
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

/* P as read at startup (stage 1: only kept; the bake reads it from stage 2 on) */
const struct korb_prof_record *
korb_prof_find(const struct korb_prof *const p, const uint64_t hn)
{
    return p && p->map ? korb_prof_lookup(p->map, hn) : NULL;
}

struct korb_prof *
korb_prof_open(const char *const path, const char *const script)
{
    struct korb_prof *const p = calloc(1, sizeof(*p));
    if (!p) abort();
    p->path = strdup(path);
    char *const rp = script ? realpath(script, NULL) : NULL;   /* the app = the main script's real path */
    const char *const a = rp ? rp : script ? script : "-";
    p->app_key = korb_prof_fnv(a, strlen(a));
    free(rp);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        size_t len = 0;
        const uint8_t *const m = korb_prof_map(fd, &len);
        close(fd);
        if (m && korb_prof_valid(m, len, p->app_key)) { p->map = m; p->map_len = len; p->hdr = (const void *)m; }
        else if (m) { munmap((void *)m, len); fprintf(stderr, "koruby: profile %s: not this app's or a different version, ignored\n", path); }
    }
    return p;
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
    if (!d->r.oh_hint) d->r.oh_hint = r->oh_hint;
    for (uint32_t i = 0; i < r->nslots; i++)
        d->slot[i] = d->stype[i] ? korb_prof_join(d->slot[i], slot[i]) : korb_prof_sat_add(d->slot[i], slot[i]);
}

static void
korb_prof_entry_rec(struct korb_prof_recs *const rs, const struct korb_vm *const vm, const struct korb_prof_set *const es, NODE *const e)
{
    if (!korb_prof_counted(e) || e->head.hash_opt == 0) return;
    struct korb_prof_walk w = {vm, e, es, 0, 0, 0};
    korb_prof_visit(&w, e);
    struct korb_prof_record r = {0};
    r.h = HASH(e);
    r.hn = hash_merge(r.h, w.names);
    r.shape = hash_merge(w.shape, hash_uint32(w.nslots));
    r.calls = e->head.hash_opt;
    r.nslots = w.nslots;
    const uint64_t none = 0;
    korb_prof_merge_into(rs, &r, &none, NULL);
}

static uint32_t korb_prof_rec_size(const struct korb_prof_record *const r) { return (uint32_t)(sizeof(*r) + 8u * r->nslots); }

static bool
korb_prof_write_file(const char *const tmp, const struct korb_prof_recs *const rs, const uint64_t app_key)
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
    FILE *const f = fopen(tmp, "wb");
    bool ok = f != NULL;
    if (ok) {
        ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(b, 8, nb, f) == nb;
        for (uint32_t i = 0; ok && i < rs->n; i++)
            ok = fwrite(&rs->v[i].r, sizeof(rs->v[i].r), 1, f) == 1 &&
                 fwrite(rs->v[i].slot, 8, rs->v[i].r.nslots, f) == rs->v[i].r.nslots;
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
    const uint32_t cnt = code_repo_count();
    struct korb_prof_set es = {NULL, 0};
    uint32_t sz = 64;
    while (sz < (cnt + 1) * 2) sz *= 2;
    es.t = calloc(sz, sizeof(*es.t)); es.mask = sz - 1;
    if (!es.t) abort();
    for (uint32_t i = 0; i < cnt; i++) korb_prof_set_add(&es, code_repo_body_at(i));
    if (ast) korb_prof_set_add(&es, ast);
    struct korb_prof_recs rs = {0};
    if (ast) korb_prof_entry_rec(&rs, vm, &es, ast);
    for (uint32_t i = 0; i < cnt; i++) korb_prof_entry_rec(&rs, vm, &es, code_repo_body_at(i));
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
        }
        const bool foreign = m && !korb_prof_valid(m, len, p->app_key);
        if (m) munmap((void *)m, len);
        if (foreign) { fprintf(stderr, "koruby: profile %s: another app's or version's, not overwritten\n", p->path); goto unlock; }
    }
    if (korb_prof_write_file(tmp, &rs, p->app_key) && rename(tmp, p->path) == 0) {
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
}
