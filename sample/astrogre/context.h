#ifndef ASTROGRE_CONTEXT_H
#define ASTROGRE_CONTEXT_H 1

/* memmem is a GNU extension; needed by node_grep_search_memmem. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include <stdint.h>
/* AVX2 intrinsics for SIMD class-scan nodes (node_grep_search_range,
 * node_grep_search_class_truffle).  The host's CPU has AVX2 today;
 * non-AVX2 paths fall back to a scalar loop. */
#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif
#include <stddef.h>
#include <stdio.h>
#include <stdbool.h>
#include <time.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>

/* Unicode property sets — node_re_uniclass's `set` operand points at one. */
#include "unicode_prop.h"
#include "agre_scheme.h"
/* Grapheme cluster segmentation — node_re_grapheme (`\X`). */
#include "unicode_grapheme.h"

/* capturing groups a pattern may have, \0 included (Onigmo's ONIG_MAX_CAPTURE_NUM 32767, + 1) */
#define ASTROGRE_MAX_GROUPS 32768
/* the groups astrogre_match_t holds; astrogre_search_spans reports any number */
#define ASTROGRE_MATCH_INLINE 256
/* up to this many groups a search keeps its captures (and their snapshots) on the C stack, more on the heap */
#define AGRE_CAPS_STACK 192

/* Match-result type returned by EVAL.  Width matters: the framework's
 * SPECIALIZE emits `(VALUE)<n>ULL` for uint64_t fields (class bitmaps),
 * so VALUE must be at least 64 bits wide or those casts truncate.
 * int64_t is the convention across the other samples for the same
 * reason. */
typedef int64_t VALUE;

/* Match-result codes used as VALUE return values throughout node.def.
 *
 * Two protocols share the same VALUE channel:
 *
 *   regex chain (rep / alt / lit / class / lookaround / capture / ...)
 *     uses MR_FAIL / MR_STOP only.  MR_FAIL means "this branch didn't
 *     match here"; MR_STOP means "the chain completed (re_succ)".
 *     Backtracking is encoded in this 2-value protocol — a parent
 *     node sees MR_FAIL from its child and undoes its own state.
 *
 *   scanner ↔ body chain boundary (case-A factorization)
 *     adds MR_CONTINUE for the `-c` / default-print modes.  When the
 *     body chain ends in `node_action_continue` instead of `re_succ`,
 *     it returns MR_CONTINUE to tell the scanner "match recorded,
 *     please resume scanning from c->pos".  Regex internals never
 *     see MR_CONTINUE; only the scanner has to switch on all three.
 *
 * MR_FAIL is required to be 0 so the conventional `if (!r) ...` and
 * `if (r) ...` patterns work in regex-chain code that only deals
 * with MR_FAIL / MR_STOP.  MR_CONTINUE = 2 is treated as truthy by
 * those (correctly: it's a "matched" outcome) but the scanner has
 * to compare explicitly to distinguish from MR_STOP. */
enum match_result {
    MR_FAIL     = 0,
    MR_STOP     = 1,
    MR_CONTINUE = 2,
};

typedef enum {
    AGRE_ENC_ASCII = 0,
    AGRE_ENC_UTF8  = 1,
    AGRE_ENC_MB    = 2,   /* a multibyte non-UTF-8 scheme (agre_scheme.h); the pattern's scheme says which */
} agre_encoding_t;

/* One capture group's state during a search. */
struct agre_cap { size_t start, end; bool valid; };
/* Per group, kept only when the pattern has subroutine calls: entered-but-not-ended instances, and the call depth
 * the group last closed at (_rec captures). */
struct agre_rec { uint16_t open_cnt, cap_lvl; };

/* Stack frame for a `\g<…>` subroutine call in flight. */
struct sub_call_frame {
    struct Node *return_to;
    struct sub_call_frame *prev;
    /* a call into group idx while idx is open (recursion): the outer instance's
     * start comes back when the call returns, so its end pairs with it (Onigmo) */
    size_t saved_start;
    uint32_t idx;
    bool restore;
    /* `\k<name-0>` patterns only: the captures as the call found them (this level's), the call's depth, and
     * the chain of calls that returned into the continuation running now (node_re_backref_lv0) */
    int depth;
    const struct agre_cap *snap;
    struct sub_call_frame *ret_prev;
};

/* One frame on the repetition stack.  Pushed by node_re_rep when entering
 * a repeat, read by node_re_rep_cont (a singleton continuation node that
 * sits as `next` of every repeat-body) to decide whether to iterate again
 * or to fall through to the rep's outer next. */
struct rep_frame {
    struct Node *body;
    struct Node *outer_next;
    int32_t min;        /* remaining min iterations (>= 0) */
    int32_t max;        /* remaining max iterations; -1 = unbounded */
    uint32_t greedy;    /* 1 = greedy, 0 = lazy */
    /* Set at parse time when body is statically guaranteed to consume
     * ≥1 byte on success (DOT, single-char class, lit > 0, alt where
     * both branches must consume, etc.).  When true, rep_cont skips
     * the empty-match carve-out entirely — each body match advances
     * pos so the (last_pos == pos) test would always be false anyway.
     * Saves 4 memory ops / iteration on the hot path. */
    uint32_t body_must_consume;   /* 2: may match empty and the pattern has back-references (see last_capsig) */
    /* Per-rep id assigned at parse time.  Used together with c->pos as
     * the key into the MatchCache memo (Onigmo-style ReDoS mitigation
     * — see node_re_rep_cont). */
    uint32_t id;
    /* Position at the start of the most recently dispatched body iter.
     * SIZE_MAX before any iter has run.  Used only on the slow path
     * (body_must_consume = 0): when a body iter completes with c->pos
     * unchanged, treat min as satisfied and stop iterating instead of
     * recursing forever — matches Ruby/PCRE semantics on `(a*)*` etc. */
    size_t last_pos;
    /* With back-references (body_must_consume == 2), an iteration that left
     * pos alone but changed a capture is not empty (Onigmo's memory-status
     * empty check): a digest of the captures at the iteration's start. */
    uint64_t last_capsig;
    struct rep_frame *prev;
};

typedef struct CTX_struct {
    const uint8_t *str;
    size_t str_len;
    size_t pos;
    /* Position passed to astrogre_search_from — the "scan anchor" that
     * `\G` matches against.  Stays fixed for the lifetime of one search. */
    size_t scan_start;

    int    n_groups;
    struct agre_rec *rec;   /* n_groups + 1 entries after caps[] when the pattern has subroutine calls, else unused */

    /* Repetition stack. */
    struct rep_frame *rep_top;
    struct Node *rep_cont_sentinel;

    /* Variable-length lookbehind target.  When dispatching the body of
     * a (?<=…) / (?<!…) whose width isn't fixed, the lookbehind node
     * sets this to the original c->pos; the body chain ends in
     * node_re_lb_check which only succeeds when c->pos reaches it. */
    size_t lb_target;

    /* Subroutine call machinery for `\g<…>`.  sub_chains[i] is the
     * lowered "callable" body chain for capture group i (NULL when not
     * subroutine-referenced).  At call time the call node pushes a
     * sub_call_frame whose return_to is the continuation to dispatch
     * when the subroutine succeeds.  stack_base / stack_limit form the
     * dynamic recursion guard — see node_re_subroutine_call. */
    struct Node **sub_chains;
    int           sub_chains_n;
    struct sub_call_frame *sub_top;
    int           sub_depth;
    struct sub_call_frame *ret_top;     /* calls whose continuation is running (innermost first) */
    uintptr_t     stack_base;
    size_t        stack_limit;

    /* MatchCache memo (Onigmo-style ReDoS mitigation).  Sized
     * `n_branches × (str_len + 1)` bits, NULL until backtrack_count
     * exceeds `memo_threshold` (= str_len) — well-behaved patterns
     * never allocate.  When active, node_re_alt and node_re_rep_cont
     * test the bit at (id, pos) on entry; if set, they short-circuit
     * to MR_FAIL.  The memo is freed at the end of each search. */
    uint8_t   *memo;
    int        n_branches;
    size_t     backtrack_count;
    size_t     memo_threshold;
    bool       memo_eligible;   /* backtracks are counted (also set for a deadline, with the memo kept off) */

    /* Encoding / flags */
    agre_encoding_t encoding;
    bool case_insensitive;
    bool multiline;     /* ruby /m: dot matches newline */

    /* Output for count-mode nodes (action_count and future siblings).
     * These actions own the per-match work; the caller reads the count
     * from here after EVAL returns. */
    long count_result;

    /* Per-file state used by node_action_emit_match_line and friends.
     * Caller (CLI driver) sets `fname` / `out` once per file and zeros
     * `lineno` / `lineno_pos`; emit actions advance `lineno` by counting
     * newlines from `lineno_pos` to the next match's line start. */
    const char *fname;
    FILE *out;
    long lineno;
    size_t lineno_pos;

    /* Set true by the \g<> / cap_end stack-floor guard when it aborts a
     * branch because the C stack is about to overflow.  search_from turns
     * this into astrogre_match_t.overflow so the host can raise instead of
     * silently reporting "no match" (a false negative).  Appended at the
     * struct tail to keep field offsets stable for any baked AOT SDs. */
    bool stack_overflow;
    /* Regexp.timeout: CLOCK_MONOTONIC deadline (0 = none), checked every 1024
     * backtracks; past it every branch fails and the search reports a timeout. */
    bool timed_out;         /* valid only while agre_timeout_ns != 0 (armed per search) */
    uint64_t deadline_ns;
    size_t bt_next;     /* backtrack_count past which agre_bt_slow runs (memo / deadline) */
    size_t kept_start;  /* `\K`: the whole match's start before the first \K of the match (SIZE_MAX = none) */
    /* Capture state, n_groups + 1 entries.  Index 0 is the whole match. */
    struct agre_cap caps[];
} CTX;

/* A CTX with room for the captures of `ng` groups (\0 included) and, with `rec`, their struct agre_rec */
static inline size_t agre_ctx_size(const size_t ng, const bool rec) {
    return sizeof(CTX) + ng * sizeof(struct agre_cap) + (rec ? ng * sizeof(struct agre_rec) : 0);
}
static inline void *agre_xmalloc(const size_t n) { void *const p = malloc(n); if (!p) abort(); return p; }
/* room for a copy of `ng` captures, freed with AGRE_SNAP_FREE in the same function */
#define AGRE_SNAP(ng) ((struct agre_cap *)((ng) <= AGRE_CAPS_STACK ? __builtin_alloca((ng) * sizeof(struct agre_cap)) \
                                                                 : agre_xmalloc((ng) * sizeof(struct agre_cap))))
#define AGRE_SNAP_FREE(p, ng) do { if ((ng) > AGRE_CAPS_STACK) free(p); } while (0)

/* An SD calls these in its host binary, which must export them: only libastrogre.so (it never bakes) keeps them local */
#ifdef ASTROGRE_LIB
#define AGRE_LIB_HIDDEN __attribute__((visibility("hidden")))
#else
#define AGRE_LIB_HIDDEN
#endif
/* astrogre_set_timeout's limit (0 = none).  No Ruby runs inside a search, so it
 * cannot change mid-search: non-zero means this search's deadline is armed. */
extern uint64_t agre_timeout_ns AGRE_LIB_HIDDEN;
/* /i backreference in UTF-8: the bytes at `s` (`avail` long) that match `cap` by simple case folding, or SIZE_MAX (parse.c) */
size_t agre_backref_ci_len(const uint8_t *cap, size_t cap_len, const uint8_t *s, size_t avail) AGRE_LIB_HIDDEN;
/* When the next backtrack needs agre_bt_slow: the memo threshold until the memo
 * exists, and every 1024 backtracks while a deadline is set. */
static inline void astrogre_bt_next(CTX *const c) {
    size_t nx = (!c->memo && c->n_branches > 0) ? c->memo_threshold : SIZE_MAX;
    if (agre_timeout_ns != 0 && nx > c->backtrack_count + 1024u) nx = c->backtrack_count + 1024u;
    c->bt_next = nx;
}

/* Reset the capture flags before a match attempt. */
static inline void agre_clear_valid(CTX *const c) {
    for (int i = 0; i <= c->n_groups; i++) c->caps[i].valid = false;
}

/* The memo key (id, pos) omits rep counters and whether a rep's turn began at
 * `pos` (an empty turn leaves the rep), so it is only sound while every
 * enclosing rep is saturated (min 0, unbounded) and none began its turn here. */
static inline bool
memo_key_sound(const CTX *c, const size_t pos)
{
    for (const struct rep_frame *f = c->rep_top; f; f = f->prev)
        if (f->min != 0 || f->max != -1 || (f->body_must_consume != 1 && f->last_pos == pos)) return false;
    return true;
}

struct astrogre_option {
    /* exec mode (mirrored from calc/koruby for ASTro framework hooks) */
    bool static_lang;
    bool compile_only;
    bool pg_mode;
    bool no_compiled_code;
    bool no_generate_specialized_code;
    bool record_all;

    /* misc */
    bool quiet;
    bool dump_ast;
    bool cs_verbose;
    bool cs_init_by_host;   /* INIT leaves astro_cs_init to the host (are: astrogre_cs_init) */
};

extern struct astrogre_option OPTION;
void astrogre_cs_init(uint64_t version);

/* Bit flags for node_action_emit_match_line's `opts` operand.  Defined
 * here (not just in node.def) so the CLI driver in main.c can build
 * the value before constructing the AST. */
#define ASTROGRE_EMIT_FNAME  0x01u
#define ASTROGRE_EMIT_LINENO 0x02u
#define ASTROGRE_EMIT_COLOR  0x04u

#define LIKELY(expr)   __builtin_expect(!!(expr), 1)
#define UNLIKELY(expr) __builtin_expect(!!(expr), 0)

#endif /* ASTROGRE_CONTEXT_H */
