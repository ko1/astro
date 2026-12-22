/* koruby regex bridge — koruby's thin adapter over the astrogre regex
 * engine (memory: Regexp via astrogre; astrogre is now a proper library).
 *
 * Built into a SEPARATE shared object (koruby_regex.so) that links libastrogre.so
 * (which keeps astrogre's generic ASTro symbols — NODE / EVAL / HASH / node_* —
 * local, so they never clash with koruby's identically-named symbols).  koruby
 * dlopen()s koruby_regex.so RTLD_LOCAL and dlsym()s only the koruby_re_* entries.
 *
 * Unlike the old whole-match wrapper, this calls astrogre_parse / astrogre_search_from
 * directly so per-group captures + named groups are surfaced.  Compiled patterns
 * are cached (source+flags keyed) so scan/gsub loops don't recompile per call, and
 * the astrogre memory fix means an evicted pattern is fully released. */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../astrogre/context.h"   /* ASTROGRE_MAX_GROUPS, astrogre_match_t via parse.h */
#include "../astrogre/parse.h"
#include "../astrogre/agre_scheme.h"   /* the schemes by astrogre's names: koruby never names naraku's */

/* Match result handed back to koruby (korb_re_match_t's head).  Byte offsets into the whole subject;
 * starts[i]/ends[i] == -1 for a group that did not participate.  room for `cap` groups; a pattern with more gets a
 * malloc'd block here (heap, replacing any earlier one), which koruby frees. */
typedef struct koruby_re_match {
    int  matched;
    int  n_groups;                       /* capture groups excluding group 0 */
    long *starts, *ends, *heap;
    unsigned cap;
    long kept;                           /* the whole match's start before a `\K` in it, -1 none (=~ answers it) */
} koruby_re_match;

/* ---- compiled-pattern cache (direct-mapped, source+flags keyed) ---------- */
#define KRE_CACHE_SLOTS 16384   /* 2-way (slot, slot ^ 1): Rails' patterns thrashed a 1024-entry direct map (recompile per request) */
typedef struct { char *pat; size_t len; unsigned flags, sch; astrogre_pattern *p; unsigned gen; char *warn; } kre_cache_ent;   /* warn: the compile's Onigmo warning (NULL: none) */   /* gen: bumped whenever the slot's pattern changes (a handle = slot + gen) */
static kre_cache_ent g_cache[KRE_CACHE_SLOTS];

/* sch: the encoding the pattern and subject are read in (an index of kre_encs), KRE_SCH_FLAGS = from flags (UTF-8 / binary) */
#define KRE_SCH_FLAGS (~0u)
static uint64_t kre_hash(const char *b, size_t n, unsigned flags, unsigned sch) {
    uint64_t h = 1469598103934665603ULL ^ ((uint64_t)flags << 1) ^ ((uint64_t)sch << 40);
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)b[i]; h *= 1099511628211ULL; }
    return h;
}

/* The source buffer's address → cache slot: a loop matching one Regexp passes the same
 * buffer each time, and hashing a long pattern per match (addressable's URI patterns)
 * cost more than the match.  The address only picks the candidate; the full memcmp
 * decides, so a buffer reused for another string just misses. */
#define KRE_MEMO_SLOTS 64
static struct { const char *pat; size_t len; unsigned flags, sch, slot; } g_memo[KRE_MEMO_SLOTS];

/* Patterns the scheme cannot compile yet (astrogre: NotImplementedError — look-behind, \X, ...), so a scanning loop does not
 * re-parse them per match.  A hash hit only sends the caller back to transcoding, which is always right. */
#define KRE_UNSUP_SLOTS 256
static struct { uint64_t h; size_t len; unsigned flags, sch; } g_unsup[KRE_UNSUP_SLOTS];

/* The encodings astrogre matches in their own bytes: naraku's scheme for the characters, astrogre's tables for \w, \p{},
 * /i (Shift_JIS and Windows-31J share the scheme, not \p{Han}).  Only encodings whose character boundaries agree with
 * CRuby's (tools/cmp_mb_scheme.c: 0 differences) and that astrogre's tests/mb_test.rb covers. */
static const struct { const char *name; agre_scheme_t sch; agre_mbenc_t mbenc; } kre_encs[] = {
    { "Shift_JIS", AGRE_SCH_SHIFT_JIS, AGRE_MBENC_SHIFT_JIS }, { "Windows-31J", AGRE_SCH_SHIFT_JIS, AGRE_MBENC_WINDOWS_31J },
    { "EUC-JP", AGRE_SCH_EUC_JP, AGRE_MBENC_EUC_JP },
};

/* Compile `pat`/`flags` (or return the cached entry).  NULL on compile error. */
static kre_cache_ent *kre_get_ent_sch(const char *pat, size_t patlen, unsigned flags, unsigned sch) {
    const unsigned mi = (unsigned)(((uintptr_t)pat >> 4) % KRE_MEMO_SLOTS);
    if (g_memo[mi].pat == pat && g_memo[mi].len == patlen && g_memo[mi].flags == flags && g_memo[mi].sch == sch) {
        kre_cache_ent *const m = &g_cache[g_memo[mi].slot];
        if (m->p && m->len == patlen && m->flags == flags && m->sch == sch && (patlen == 0 || memcmp(m->pat, pat, patlen) == 0))
            return m;
    }
    const uint64_t h = kre_hash(pat, patlen, flags, sch);
    const unsigned idx = (unsigned)(h % KRE_CACHE_SLOTS);
    g_memo[mi].pat = pat; g_memo[mi].len = patlen; g_memo[mi].flags = flags; g_memo[mi].sch = sch; g_memo[mi].slot = idx;
    kre_cache_ent *e = &g_cache[idx];
    if (e->p && e->len == patlen && e->flags == flags && e->sch == sch &&
        (patlen == 0 || memcmp(e->pat, pat, patlen) == 0))
        return e;
    kre_cache_ent *const e2 = &g_cache[idx ^ 1u];
    if (e2->p && e2->len == patlen && e2->flags == flags && e2->sch == sch &&
        (patlen == 0 || memcmp(e2->pat, pat, patlen) == 0)) {
        const unsigned ge = e->gen, ge2 = e2->gen;
        const kre_cache_ent t = *e; *e = *e2; *e2 = t;   /* most recent in front */
        e->gen = ge + 1; e2->gen = ge2 + 1;             /* both slots changed: handles into them go stale */
        return e;
    }
    const unsigned ui = (unsigned)(h % KRE_UNSUP_SLOTS);
    if (sch != KRE_SCH_FLAGS && g_unsup[ui].h == h && g_unsup[ui].len == patlen && g_unsup[ui].flags == flags && g_unsup[ui].sch == sch)
        return NULL;
    astrogre_pattern *np = sch == KRE_SCH_FLAGS ? astrogre_parse(pat, patlen, flags | ASTROGRE_PARSE_RUBY_STRICT)
                                                : astrogre_parse_enc(pat, patlen, flags | ASTROGRE_PARSE_RUBY_STRICT, kre_encs[sch].sch, kre_encs[sch].mbenc);
    if (np == NULL) {
        if (sch != KRE_SCH_FLAGS) { g_unsup[ui].h = h; g_unsup[ui].len = patlen; g_unsup[ui].flags = flags; g_unsup[ui].sch = sch; }
        return NULL;
    }
    if (e2->p) { astrogre_pattern_free(e2->p); free(e2->pat); }   /* evict the older → fully released (astrogre owns the AST) */
    free(e2->warn);
    const unsigned ge = e->gen, ge2 = e2->gen;
    *e2 = *e; e2->gen = ge2 + 1;
    e->p = NULL; e->pat = NULL;
    { const char *const w = astrogre_last_warning(); e->warn = w ? strdup(w) : NULL; }
    e->pat = (char *)malloc(patlen ? patlen : 1);
    if (patlen) memcpy(e->pat, pat, patlen);
    e->len = patlen; e->flags = flags; e->sch = sch; e->p = np; e->gen = ge + 1;
    return e;
}
static kre_cache_ent *kre_get_ent(const char *pat, size_t patlen, unsigned flags) {
    return kre_get_ent_sch(pat, patlen, flags, KRE_SCH_FLAGS);
}
static astrogre_pattern *kre_get(const char *pat, size_t patlen, unsigned flags) {
    kre_cache_ent *const e = kre_get_ent(pat, patlen, flags);
    return e ? e->p : NULL;
}
/* Run `p` over str[start..] into *out (the body of koruby_re_exec). */
static int kre_run(astrogre_pattern *p, const char *str, size_t slen, size_t start, koruby_re_match *out, const uintptr_t floor) {
    const unsigned ng = (unsigned)p->n_groups + 1;
    if (out && UNLIKELY(ng > out->cap)) {
        long *const h = malloc(2 * (size_t)ng * sizeof(long));
        if (h == NULL) return -2;
        free(out->heap);
        out->heap = out->starts = h; out->ends = h + ng; out->cap = ng;
    }
    /* -2: the engine bailed on a branch at the C-stack floor and never found a match elsewhere, so the host raises
     * RegexpError rather than passing that off as "no match"; -5: past Regexp.timeout */
    long kept = -1;
    const int rc = astrogre_search_spans_k(p, str, slen, start, floor, out ? out->starts : NULL, out ? out->ends : NULL, &kept);
    if (out) out->kept = kept;
    if (out && rc >= 0) { out->matched = rc; out->n_groups = rc ? p->n_groups : 0; }
    return rc;
}
/* A handle (cache slot + its generation) for `pat`/`flags`, so a Regexp object can run its
 * compiled pattern without re-hashing or memcmp'ing the source per match.  0 ok, -1 compile error. */
__attribute__((visibility("default")))
int koruby_re_handle(const char *pat, size_t patlen, unsigned flags, unsigned *slot, unsigned *gen) {
    const kre_cache_ent *const e = kre_get_ent(pat, patlen, flags);
    if (e == NULL) return -1;
    *slot = (unsigned)(e - g_cache); *gen = e->gen;
    return 0;
}
/* koruby_re_exec through a handle: -3 when the slot no longer holds that pattern (re-handle). */
__attribute__((visibility("default")))
int koruby_re_exec_h(unsigned slot, unsigned gen, const char *str, size_t slen, size_t start, koruby_re_match *out) {
    if (slot >= KRE_CACHE_SLOTS || g_cache[slot].gen != gen || g_cache[slot].p == NULL) return -3;
    return kre_run(g_cache[slot].p, str, slen, start, out, 0);
}

/* EXPERIMENT REFLOOR: koruby_re_exec_h with the caller's C-stack floor (0 = the one set by koruby_re_set_stack_floor) */
__attribute__((visibility("default")))
int koruby_re_exec_hf(unsigned slot, unsigned gen, const char *str, size_t slen, size_t start, koruby_re_match *out, const void *floor) {
    if (slot >= KRE_CACHE_SLOTS || g_cache[slot].gen != gen || g_cache[slot].p == NULL) return -3;
    return kre_run(g_cache[slot].p, str, slen, start, out, (uintptr_t)floor);
}

/* Search `str[start..]` for `pat` (compiled with prism-compatible `flags`).
 * Returns 1 on match (filling *out with per-group byte spans), 0 no match,
 * -1 compile error.  `out` may be NULL for a boolean match test. */
__attribute__((visibility("default")))
/* koruby calls this on fiber / green-thread switches with its own C-stack
 * floor, so astrogre's \g<> recursion guard uses the stack we run on. */
void koruby_re_set_stack_floor(const void *floor) { astrogre_set_stack_floor((uintptr_t)floor); }

int koruby_re_exec(const char *pat, size_t patlen, unsigned flags,
                   const char *str, size_t slen, size_t start, koruby_re_match *out) {
    astrogre_pattern *p = kre_get(pat, patlen, flags);
    if (p == NULL) return -1;
    return kre_run(p, str, slen, start, out, 0);
}

/* koruby's encoding (by name) → what astrogre matches it in without transcoding (an index of kre_encs); -1: none
 * (koruby transcodes to UTF-8). */
__attribute__((visibility("default")))
int koruby_re_scheme_of(const char *encname) {
    for (size_t i = 0; i < sizeof kre_encs / sizeof kre_encs[0]; i++)
        if (strcmp(encname, kre_encs[i].name) == 0) return (int)i;
    return -1;
}

/* koruby_re_exec for a pattern and subject both in `sch` (koruby_re_scheme_of), matched in their own bytes.
 * -6: the pattern uses what the scheme does not have yet, or does not compile in it: the caller transcodes and
 * runs koruby_re_exec (which also reports the error the way it always has). */
__attribute__((visibility("default")))
int koruby_re_exec_sch(const char *pat, size_t patlen, unsigned flags, unsigned sch,
                       const char *str, size_t slen, size_t start, koruby_re_match *out) {
    if (sch >= sizeof kre_encs / sizeof kre_encs[0]) return -6;
    const kre_cache_ent *const e = kre_get_ent_sch(pat, patlen, flags, sch);
    if (e == NULL) return -6;
    start = astrogre_pattern_char_ceil(e->p, str, slen, start);   /* inside a character (rindex retries at +1): from the next one, as the transcoding path did */
    return kre_run(e->p, str, slen, start, out, 0);
}

/* Number of capture groups (excluding group 0) for `pat`; -1 on compile error. */
__attribute__((visibility("default")))
int koruby_re_ngroups(const char *pat, size_t patlen, unsigned flags) {
    astrogre_pattern *p = kre_get(pat, patlen, flags);
    if (p == NULL) return -1;
    return p->n_groups;
}

/* Enumerate named captures: returns the i-th named group's name (NUL-terminated,
 * owned by the cached pattern) and stores its group number in *out_idx; NULL once
 * i is past the last named group (or on compile error). */
__attribute__((visibility("default")))
const char *koruby_re_named(const char *pat, size_t patlen, unsigned flags, int i, int *out_idx, uint32_t *out_len) {
    astrogre_pattern *p = kre_get(pat, patlen, flags);
    if (p == NULL) return NULL;
    if (i < 0 || i >= astrogre_pattern_n_named(p)) return NULL;
    if (out_len) *out_len = (uint32_t)astrogre_pattern_named_len(p, i);
    return astrogre_pattern_named_at(p, i, out_idx);
}

/* The group numbers named `name` (definition order) into out[0..max), their count; -1 on compile error.  One
 * pattern lookup for all of them: MatchData#[:name] asked koruby_re_named per group, and each call compared the
 * whole pattern source again (Rails' router patterns: 0.5% of railsbench in memcmp). */
__attribute__((visibility("default")))
int koruby_re_name_groups(const char *pat, size_t patlen, unsigned flags, const char *name, size_t nlen, int *out, int max) {
    astrogre_pattern *p = kre_get(pat, patlen, flags);
    if (p == NULL) return -1;
    int n = 0;
    const int nn = astrogre_pattern_n_named(p);
    for (int i = 0; i < nn && n < max; i++) {
        int gi = -1;
        const char *const gn = astrogre_pattern_named_at(p, i, &gi);
        if (gn != NULL && astrogre_pattern_named_len(p, i) == nlen && memcmp(gn, name, nlen) == 0) out[n++] = gi;
    }
    return n;
}

/* True (1) if `pat` compiles, 0 if it does not — used by Regexp.new validation. */
static const char *g_valid_warn;   /* the warning of the pattern koruby_re_valid last accepted */
__attribute__((visibility("default")))
int koruby_re_valid(const char *pat, size_t patlen, unsigned flags) {
    const kre_cache_ent *const e = kre_get_ent(pat, patlen, flags);
    g_valid_warn = e ? e->warn : NULL;
    return e != NULL ? 1 : 0;
}

/* Why the last koruby_re_valid/koruby_re_exec compile failed, so the caller can
 * put it in the RegexpError instead of a fixed "invalid regular expression". */
__attribute__((visibility("default")))
const char *koruby_re_error(void) { return astrogre_last_error(); }
/* Regexp.timeout for every later match (secs <= 0: none). */
__attribute__((visibility("default")))
void koruby_re_set_timeout(double secs) { astrogre_set_timeout(secs); }

/* Onigmo's compile-time warning for the pattern koruby_re_valid last accepted
 * (NULL if none): valid only until the next bridge call. */
__attribute__((visibility("default")))
const char *koruby_re_warning(void) { return g_valid_warn; }

/* ---- legacy whole-match entry (kept for any un-migrated caller) ----------- */
__attribute__((visibility("default")))
int koruby_re_search(const char *pat, size_t patlen, const char *str, size_t slen,
                     int ci, long *ms, long *me) {
    koruby_re_match m;
    int rc = koruby_re_exec(pat, patlen, ci ? 4u : 0u, str, slen, 0, &m);
    if (rc == 1) { *ms = m.starts[0]; *me = m.ends[0]; return 1; }
    return rc == 0 ? 0 : -1;
}
