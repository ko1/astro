/*
 * astrogre top-level matcher.
 *
 * The for-each-start-position search loop is now `node_grep_search`
 * inside the AST itself; what's left here is plumbing — set up the
 * CTX, dispatch the root, copy out the captures.
 *
 * `astrogre_search_from` is the resume entry point used by grep --color
 * and -o; it just sets c.pos to the requested offset before
 * dispatching, since node_grep_search reads c.pos as the loop start.
 */

#define _GNU_SOURCE
#ifdef __wasi__
/* wasm32-wasip1: no pthreads, no rlimit.  The floor auto-detection below is
 * compiled out; the host (koruby) supplies the floor via
 * astrogre_set_stack_floor, and standalone use falls back to a fixed guess. */
#else
#include <sys/resource.h>
#include <pthread.h>
#endif
#include "node.h"
#include "context.h"
#include "parse.h"

/* RLIMIT_STACK at process start, halved + floored — the runtime cap
 * for recursive `\g<>` calls.  See node_re_subroutine_call. */
/* Lowest stack address the current thread may safely reach.  Computed per
 * thread (cached in a TLS slot) from the pthread stack bounds, so the `\g<>`
 * recursion guard measures ACTUAL remaining headroom — not `total/2` from a
 * mid-stack snapshot, which overflowed when the caller (e.g. koruby running
 * net/http) had already consumed most of the stack. */
static __thread uintptr_t g_stack_floor = 0;   /* absolute low address + margin; 0 = uncomputed */
static __thread uintptr_t g_stack_floor_override = 0;   /* set by the host (koruby) to its own C-stack floor */

/* The host runs the matcher on its own (possibly fiber) C-stack, whose real
 * floor pthread_getattr_np cannot see.  koruby calls this on every fiber /
 * green-thread switch with its cstack_limit so the `\g<>` guard uses the
 * stack we are actually on.  Pass 0 to clear. */
void astrogre_set_stack_floor(uintptr_t floor) { g_stack_floor_override = floor; }

static uintptr_t
astrogre_stack_floor(void)
{
    if (g_stack_floor_override) return g_stack_floor_override;
    if (g_stack_floor) return g_stack_floor;
#ifdef __wasi__
    /* No pthread/rlimit introspection: assume a few MiB below the current
     * frame (hosts that know better call astrogre_set_stack_floor). */
    {
        char here;
        const size_t assume = 4u * 1024u * 1024u;
        g_stack_floor = (uintptr_t)&here > assume ? (uintptr_t)&here - assume : 4096u;
        return g_stack_floor;
    }
#else
    void  *lo = NULL;
    size_t size = 0;
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) == 0) {
        if (pthread_attr_getstack(&attr, &lo, &size) != 0) { lo = NULL; size = 0; }
        pthread_attr_destroy(&attr);
    }
    if (lo == NULL || size == 0) {
        /* Fallback: derive a floor from RLIMIT_STACK below the current frame. */
        struct rlimit rl;
        size_t total = 8u * 1024u * 1024u;
        if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY) total = (size_t)rl.rlim_cur;
        char here;
        g_stack_floor = (uintptr_t)&here - (total - (total / 8));   /* keep ~1/8 in reserve */
        return g_stack_floor;
    }
    /* Keep a 256 KiB safety margin above the true floor: one astrogre
     * recursion level plus the backtrace/handler needs some room. */
    const size_t margin = 256u * 1024u;
    g_stack_floor = (uintptr_t)lo + margin;
    return g_stack_floor;
#endif
}

/* The single rep_cont sentinel node used by all repeats.  Allocated
 * lazily on first request so it works regardless of whether main() has
 * called INIT(). */
static NODE *g_rep_cont = NULL;

NODE *astrogre_rep_cont_singleton(void)
{
    if (!g_rep_cont) g_rep_cont = ALLOC_node_re_rep_cont();
    return g_rep_cont;
}

/* Deep-match retry stack: one lazily mapped NORESERVE region per thread; only
 * the pages a deep match touches get backed, and they are dropped afterwards. */
#define AGRE_ALT_STACK_BYTES  ((size_t)4 << 30)
#define AGRE_ALT_STACK_MARGIN ((size_t)256 << 10)
static __thread bool agre_on_alt_stack;
#ifdef __wasi__
static char *agre_alt_stack(uintptr_t *floor) { (void)floor; return NULL; }
static bool agre_eval_on_alt_stack(char *alt, CTX *c, NODE *root) { (void)alt; (void)c; (void)root; return false; }
#else
#include <sys/mman.h>
#include <ucontext.h>
static __thread char *agre_alt_base;
static __thread bool  agre_alt_unavailable;

static char *
agre_alt_stack(uintptr_t *const floor)
{
    if (!agre_alt_base && !agre_alt_unavailable) {
        void *const m = mmap(NULL, AGRE_ALT_STACK_BYTES, PROT_READ | PROT_WRITE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
        if (m == MAP_FAILED) agre_alt_unavailable = true;   /* e.g. overcommit=2: keep raising */
        else agre_alt_base = (char *)m;
    }
    if (agre_alt_base) *floor = (uintptr_t)agre_alt_base + AGRE_ALT_STACK_MARGIN;
    return agre_alt_base;
}

struct agre_alt_run { CTX *c; NODE *root; bool r; };
static __thread struct agre_alt_run *agre_alt_cur;   /* makecontext can only pass ints */

static void
agre_alt_trampoline(void)
{
    struct agre_alt_run *const a = agre_alt_cur;
    a->r = (bool)EVAL(a->c, a->root);
}

static bool
agre_eval_on_alt_stack(char *const alt, CTX *const c, NODE *const root)
{
    struct agre_alt_run a = { c, root, false };
    ucontext_t back, run;
    if (getcontext(&run) != 0) return false;
    run.uc_stack.ss_sp = alt;
    run.uc_stack.ss_size = AGRE_ALT_STACK_BYTES;
    run.uc_link = &back;
    makecontext(&run, agre_alt_trampoline, 0);
    agre_alt_cur = &a;
    agre_on_alt_stack = true;
    swapcontext(&back, &run);
    agre_on_alt_stack = false;
    madvise(alt, AGRE_ALT_STACK_BYTES, MADV_DONTNEED);   /* give the touched pages back */
    return a.r;
}
#endif

uint64_t agre_timeout_ns;   /* astrogre_set_timeout (0 = none); library-local (libastrogre.map) */
void astrogre_set_timeout(double secs) { agre_timeout_ns = secs > 0 ? (uint64_t)(secs * 1e9) + 1u : 0; }

static __attribute__((cold, noinline)) void agre_arm_deadline(CTX *c) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    c->deadline_ns = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec + agre_timeout_ns;
    c->timed_out = false;
    /* the deadline is checked on counted backtracks: count them even where the memo is unsound */
    if (!c->memo_eligible) { c->memo_eligible = true; c->memo_threshold = SIZE_MAX; }
    astrogre_bt_next(c);
}

/* The search; the captures go to `out` (up to ASTROGRE_MATCH_INLINE groups) and/or to ls / le (all of them, -1 for a
 * group that did not take part).  *ovf: the C-stack guard cut a branch and there is no match, *tmo: that was the timeout. */
static inline __attribute__((always_inline)) bool
agre_search(astrogre_pattern *p, const char *str, size_t len, size_t start_from, uintptr_t floor,
            astrogre_match_t *out, long *const ls, long *const le, bool *const ovf, bool *const tmo, long *const kept)
{
    const size_t ng = (size_t)p->n_groups + 1;
    const size_t csz = agre_ctx_size(ng, p->sub_chains_n != 0);
    _Alignas(CTX) char cbuf[sizeof(CTX) + AGRE_CAPS_STACK * (sizeof(struct agre_cap) + sizeof(struct agre_rec))];
    CTX *const cp = ng <= AGRE_CAPS_STACK ? (CTX *)cbuf : agre_xmalloc(csz);
    /* Explicit field init.  CTX = {0} would zero ~600 bytes per call
     * (mainly the 32-entry capture arrays); but starts[]/ends[] are
     * only read after valid[] is true, and valid[] is reset by
     * node_grep_search at every search-loop iteration.  rep_top is
     * also reset there.  So skipping the bulk zero is safe AND saves
     * ~50 ns / call — measurable on grep -c paths that call search_from
     * once per matching line. */
    cp->str = (const uint8_t *)str;
    cp->str_len = len;
    cp->case_insensitive = p->case_insensitive;
    cp->multiline = p->multiline;
    cp->encoding = p->encoding;
    cp->n_groups = p->n_groups;
    cp->rep_cont_sentinel = astrogre_rep_cont_singleton();
    cp->pos = start_from;
    cp->scan_start = start_from;
    cp->rep_top = NULL;
    cp->sub_chains   = p->sub_chains;
    cp->sub_chains_n = p->sub_chains_n;
    cp->sub_top      = NULL;
    cp->ret_top      = NULL;
    cp->rec = p->sub_chains_n ? (struct agre_rec *)(cp->caps + ng) : NULL;
    if (p->sub_chains_n) memset(cp->rec, 0, ng * sizeof *cp->rec);
    cp->sub_depth    = 0;
    cp->stack_base  = floor ? floor : astrogre_stack_floor();   /* absolute low address the guard must not cross */
    cp->stack_limit = 0;                        /* unused now (guard compares against stack_base directly) */
    cp->stack_overflow = false;                 /* set by the floor guard; surfaced via out->overflow */

    /* MatchCache state.  Allocated lazily by node_re_alt /
     * node_re_rep_cont once backtrack_count exceeds memo_threshold.
     *
     * Threshold formula matches Onigmo's: `str_len × n_branches`.
     * Below this, backtracking volume is consistent with normal
     * matching (each branch may try ~str_len positions).  Above it,
     * backtracking is super-linear and almost certainly catastrophic.
     * Keeping the threshold proportional to n_branches avoids paying
     * memory on patterns that just have a lot of branches but each
     * fails quickly (alt-3-of-literals on long input etc.). */
    cp->memo            = NULL;
    cp->n_branches      = p->n_branches;
    cp->backtrack_count = 0;
    cp->memo_threshold  = (size_t)len * (size_t)(p->n_branches > 0 ? p->n_branches : 1);
    cp->memo_eligible   = p->memo_eligible;
    cp->bt_next = cp->memo_threshold;   /* agre_bt_slow settles n_branches == 0 the first time */
    cp->kept_start = SIZE_MAX;
    if (UNLIKELY(agre_timeout_ns != 0)) agre_arm_deadline(cp);   /* else deadline_ns / timed_out stay unread */

    bool r = (bool)EVAL(cp, p->root);

    /* The floor guard cut some path, so r may be a lower-priority match (or a
     * false "no match"): redo the whole search on a big dedicated stack. */
    if (cp->stack_overflow && !(agre_timeout_ns != 0 && cp->timed_out) && !agre_on_alt_stack) {
        uintptr_t alt_floor;
        char *const alt = agre_alt_stack(&alt_floor);
        if (alt) {
            if (cp->memo) free(cp->memo);
            cp->memo = NULL;
            cp->backtrack_count = 0;
            astrogre_bt_next(cp);
            cp->pos = start_from;
            cp->rep_top = NULL;
            cp->sub_top = NULL;
            cp->ret_top = NULL;
            cp->sub_depth = 0;
            if (p->sub_chains_n) memset(cp->rec, 0, ng * sizeof *cp->rec);
            cp->stack_base = alt_floor;
            cp->stack_overflow = false;
            cp->kept_start = SIZE_MAX;
            r = agre_eval_on_alt_stack(alt, cp, p->root);
        }
    }

    /* getenv() is a libc syscall-equivalent (binary-search through
     * environ + strncmp).  In line-by-line grep this gets called
     * ~once per matching line, which on a 35 MB log of 400k lines
     * showed up at 24% of total CPU in `perf record`.  Cache once. */
    static int memo_debug = -1;
    if (memo_debug < 0) memo_debug = (getenv("ASTROGRE_MEMO_DEBUG") != NULL);
    if (memo_debug) {
        fprintf(stderr, "[memo] eligible=%d n_branches=%d backtracks=%zu memo_alloc=%s\n",
                p->memo_eligible, p->n_branches, cp->backtrack_count,
                cp->memo ? "yes" : "no");
    }
    if (cp->memo) free(cp->memo);

    /* A floor-guard abort only counts as an "overflow" outcome when no
     * other branch found a match — a successful match is the truth. */
    *ovf = !r && cp->stack_overflow;
    *tmo = *ovf && agre_timeout_ns != 0 && cp->timed_out;
    if (kept) *kept = r && cp->kept_start != SIZE_MAX ? (long)cp->kept_start : -1;
    if (r && ls) {
        for (size_t i = 0; i < ng; i++) {
            if (cp->caps[i].valid) { ls[i] = (long)cp->caps[i].start; le[i] = (long)cp->caps[i].end; }
            else ls[i] = le[i] = -1;
        }
    }
    if (out) {
        out->matched = r;
        out->overflow = *ovf;
        if (UNLIKELY(out->overflow)) out->timeout = *tmo;
        if (r) {
            out->n_groups = p->n_groups < ASTROGRE_MATCH_INLINE ? p->n_groups : ASTROGRE_MATCH_INLINE - 1;
            /* Only copy slots that node_grep_search actually marked
             * valid.  Entries past n_groups are left as they were:
             * readers stop at n_groups. */
            for (int i = 0; i <= out->n_groups; i++) {
                out->valid[i] = cp->caps[i].valid;
                if (cp->caps[i].valid) {
                    out->starts[i] = cp->caps[i].start;
                    out->ends[i]   = cp->caps[i].end;
                }
            }
        }
    }
    if (ng > AGRE_CAPS_STACK) free(cp);
    return r;
}

/* EXPERIMENT REFLOOR: the search with the C-stack floor handed in (0 = this thread's own): a host that knows the
 * floor of the stack it runs on passes it per call, instead of a thread-local write before and a read here. */
bool
astrogre_search_from_floor(astrogre_pattern *p, const char *str, size_t len,
                           size_t start_from, astrogre_match_t *out, uintptr_t floor)
{
    bool ovf, tmo;
    return agre_search(p, str, len, start_from, floor, out, NULL, NULL, &ovf, &tmo, NULL);
}

int
astrogre_search_spans(astrogre_pattern *p, const char *str, size_t len, size_t start_from, uintptr_t floor, long *starts, long *ends)
{
    bool ovf, tmo;
    if (agre_search(p, str, len, start_from, floor, NULL, starts, ends, &ovf, &tmo, NULL)) return 1;
    return ovf ? (tmo ? -5 : -2) : 0;
}

/* astrogre_search_spans, and *kept = the whole match's start before a `\K` in it (-1: none) — CRuby's =~ answers that */
int
astrogre_search_spans_k(astrogre_pattern *p, const char *str, size_t len, size_t start_from, uintptr_t floor, long *starts, long *ends, long *kept)
{
    bool ovf, tmo;
    if (agre_search(p, str, len, start_from, floor, NULL, starts, ends, &ovf, &tmo, kept)) return 1;
    return ovf ? (tmo ? -5 : -2) : 0;
}

bool
astrogre_search_from(astrogre_pattern *p, const char *str, size_t len,
                     size_t start_from, astrogre_match_t *out)
{
    return astrogre_search_from_floor(p, str, len, start_from, out, 0);
}

bool
astrogre_search(astrogre_pattern *p, const char *str, size_t len, astrogre_match_t *out)
{
    return astrogre_search_from(p, str, len, 0, out);
}
