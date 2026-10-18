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
/* Grapheme cluster segmentation — node_re_grapheme (`\X`). */
#include "unicode_grapheme.h"

/* Maximum number of capturing groups (including \0 = whole match). */
#define ASTROGRE_MAX_GROUPS 256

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
} agre_encoding_t;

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
    const size_t *snap_s, *snap_e;
    const bool *snap_v;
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

    /* Capture state.  Index 0 is the whole match. */
    size_t starts[ASTROGRE_MAX_GROUPS];
    size_t ends[ASTROGRE_MAX_GROUPS];
    bool   valid[ASTROGRE_MAX_GROUPS];
    int    n_groups;
    /* entered-but-not-ended instances per group; kept only when the pattern has
     * subroutine calls (sub_chains_n != 0) */
    uint16_t open_cnt[ASTROGRE_MAX_GROUPS];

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
    uint16_t      cap_lvl[ASTROGRE_MAX_GROUPS];   /* the call depth each group last closed at (_rec captures) */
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
    bool       memo_eligible;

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
} CTX;

/* astrogre_set_timeout's limit (0 = none).  No Ruby runs inside a search, so it
 * cannot change mid-search: non-zero means this search's deadline is armed. */
extern uint64_t agre_timeout_ns __attribute__((visibility("hidden")));
/* /i backreference in UTF-8: the bytes at `s` (`avail` long) that match `cap` by simple case folding, or SIZE_MAX (parse.c) */
size_t agre_backref_ci_len(const uint8_t *cap, size_t cap_len, const uint8_t *s, size_t avail) __attribute__((visibility("hidden")));
/* When the next backtrack needs agre_bt_slow: the memo threshold until the memo
 * exists, and every 1024 backtracks while a deadline is set. */
static inline void astrogre_bt_next(CTX *const c) {
    size_t nx = (!c->memo && c->n_branches > 0) ? c->memo_threshold : SIZE_MAX;
    if (agre_timeout_ns != 0 && nx > c->backtrack_count + 1024u) nx = c->backtrack_count + 1024u;
    c->bt_next = nx;
}

/* Reset the capture flags before a match attempt.  A fixed 32-byte clear
 * compiles to two stores; only a pattern with more groups pays a memset call. */
static inline void agre_clear_valid(CTX *const c) {
    if (c->n_groups < 32) memset(c->valid, 0, 32);
    else memset(c->valid, 0, (size_t)c->n_groups + 1);
}

/* The memo key (id, pos) omits rep counters, so it is only sound while every
 * enclosing rep's continuation state is the saturated (min 0, unbounded) one. */
static inline bool
memo_key_sound(const CTX *c)
{
    for (const struct rep_frame *f = c->rep_top; f; f = f->prev)
        if (f->min != 0 || f->max != -1) return false;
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
};

extern struct astrogre_option OPTION;

/* Bit flags for node_action_emit_match_line's `opts` operand.  Defined
 * here (not just in node.def) so the CLI driver in main.c can build
 * the value before constructing the AST. */
#define ASTROGRE_EMIT_FNAME  0x01u
#define ASTROGRE_EMIT_LINENO 0x02u
#define ASTROGRE_EMIT_COLOR  0x04u

#define LIKELY(expr)   __builtin_expect(!!(expr), 1)
#define UNLIKELY(expr) __builtin_expect(!!(expr), 0)

#endif /* ASTROGRE_CONTEXT_H */
