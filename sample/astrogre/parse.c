/*
 * astrogre regex parser.  Classic recursive-descent regex parser that
 * produces our AST.  Continuation-passing assembly is done in a second
 * walk over an intermediate struct tree (ire_node_t) so that "tail"
 * can be threaded right-to-left without making the lexer lookahead-
 * heavy.
 */

#include <stdarg.h>
#include <ctype.h>
#include <strings.h>
#include "parse.h"
#include "agre_mbctype.h"
#include "aho_corasick.h"
#include "unicode_fold.h"

/* The Unicode word property (\b's notion of a word character), looked up once. */
static void *
agre_word_set(void)
{
    static agre_cpset_t word;
    static bool done;
    if (!done) { (void)agre_posix_prop_find("word", 4, &word); done = true; }
    return &word;
}

/* Regex compile flag bits.  Numeric values match prism's
 * pm_regular_expression_flags_t for callers that have a prism-derived
 * bitmask in hand, but the engine itself does not depend on prism. */
#define PR_FLAGS_IGNORE_CASE 4
#define PR_FLAGS_EXTENDED    8
#define PR_FLAGS_MULTI_LINE  16
#define PR_FLAGS_ASCII_8BIT  128
#define PR_FLAGS_UTF_8       512

/* ------------------------------------------------------------------ */
/* Intermediate representation                                         */
/* ------------------------------------------------------------------ */

typedef enum {
    IRE_LIT,
    IRE_DOT,            /* .  (respects multiline) */
    IRE_CLASS,          /* [...] — byte-level bitmap */
    IRE_UNICLASS,       /* [...] / \p{...} — codepoint-level range set */
    IRE_GRAPHEME,       /* \X — one extended grapheme cluster */
    IRE_ALT,
    IRE_CONCAT,
    IRE_REP,
    IRE_GROUP,          /* capturing */
    IRE_NCGROUP,        /* non-capturing */
    IRE_LOOKAHEAD,
    IRE_NEG_LOOKAHEAD,
    IRE_LOOKBEHIND,
    IRE_NEG_LOOKBEHIND,
    IRE_ATOMIC,         /* (?>BODY) — body commits, no backtrack */
    IRE_BOS,
    IRE_EOS,
    IRE_EOS_NL,
    IRE_BOL,
    IRE_EOL,
    IRE_WB,
    IRE_NWB,
    IRE_BACKREF,
    IRE_EMPTY,
    IRE_KEEP,           /* \K — reset whole-match start at current pos */
    IRE_LAST_MATCH,     /* \G — anchor at scan_start */
    IRE_CONDITIONAL,    /* (?(N)yes|no) — branch on capture validity */
    IRE_SUBROUTINE,     /* \g<name> / \g<N> — re-evaluate a named group */
    IRE_ABSENCE,        /* (?~BODY) — match while BODY can't match here */
} ire_kind_t;

typedef struct ire_node {
    ire_kind_t kind;
    union {
        struct { char *bytes; uint32_t len; bool ci; } lit;
        struct { uint64_t bm[4]; } cls;
        /* Codepoint-level class.  `bm` is the sub-0x80 half (so the
         * matcher can answer ASCII from a bitmap without touching the
         * range table); `r`/`n` is the rest, all >= 0x80. */
        struct { uint64_t bm[2]; agre_cprange_t *r; uint32_t n; } uni;
        struct { struct ire_node *l, *r; } alt;
        struct { struct ire_node **xs; size_t n; size_t cap; } cat;
        struct { struct ire_node *body; int32_t min; int32_t max; bool greedy; } rep;
        struct { int idx; struct ire_node *body; } group;
        struct { struct ire_node *body; bool opt; } nc;   /* opt: `(?i:..)`, its own node in Onigmo (no nested-repeat warning) */
        struct { int idx; bool lv0; int lvl; } backref;   /* lv0: `\k<name±N>`, the capture N \g recursion levels from this one */
        /* `.` captures /m where it appears: `(?m)` only applies from that
         * point on, and `(?m:…)` only inside the group. */
        struct { bool ml; } dot;
        /* Conditional (?(idx)yes|no): if capture group #idx is set,
         * dispatch the `yes` branch, else `no` (which is IRE_EMPTY when
         * only "yes" was given). */
        struct { int idx; struct ire_node *yes; struct ire_node *no; } cond;
        /* Subroutine call: lower walks pattern->groups_by_idx[idx] to
         * build a callable chain (cached) so recursion works at runtime. */
        struct { int idx; } sub;
    } u;
} ire_node_t;

static ire_node_t *ire_new(ire_kind_t k) {
    ire_node_t *n = (ire_node_t *)calloc(1, sizeof(*n));
    n->kind = k;
    return n;
}

static void ire_cat_push(ire_node_t *cat, ire_node_t *child) {
    if (cat->u.cat.n == cat->u.cat.cap) {
        cat->u.cat.cap = cat->u.cat.cap ? cat->u.cat.cap * 2 : 4;
        cat->u.cat.xs = (ire_node_t **)realloc(cat->u.cat.xs, sizeof(ire_node_t *) * cat->u.cat.cap);
    }
    cat->u.cat.xs[cat->u.cat.n++] = child;
}

/* ------------------------------------------------------------------ */
/* Parser                                                              */
/* ------------------------------------------------------------------ */

typedef struct re_parser {
    const uint8_t *p;
    const uint8_t *end;
    bool case_insensitive;
    bool multiline;
    bool extended;
    /* (?a) / (?d) / (?u): how wide the character classes reach.  Ruby's
     * default is (?d) — POSIX brackets are Unicode-aware but `\w` and
     * friends stay ASCII. */
    enum { AGRE_CC_DEFAULT, AGRE_CC_ASCII, AGRE_CC_UNICODE } cc_mode;
    agre_encoding_t encoding;
    agre_scheme_t sch;   /* the characters of the pattern and subject (agre_scheme.h); AGRE_ENC_MB: not UTF-8 nor one byte */
    agre_mbenc_t mbenc;  /* AGRE_ENC_MB: the tables of \p{} / POSIX / /i (agre_mbctype.h) */
    bool cls_and;        /* the class being parsed has `&&`: Onigmo folds no member of it */
    bool ruby_strict;    /* ASTROGRE_PARSE_RUBY_STRICT: Onigmo's look-behind length check (are keeps variable-length look-behind) */
    int in_lookbehind;   /* Onigmo does not widen "ss" to ß inside (?<=…) / (?<!…) */

    int n_groups;     /* # of capturing groups assigned so far */
    bool error;
    char errbuf[256];

    /* Numeric group references are validated once the total group count
     * is known, so that forward references (`/(?:(\2)|(.))+/`) work. */
    int  max_num_ref;
    int  call_raw;       /* the number as written for the highest \g<N> call, for its message */
    int  max_call_ref;   /* the highest group number a \g<N> call named: "undefined group <N> reference" */
    bool used_num_ref;

    /* Named-capture (name, idx) pairs.  Names are heap dups; ownership
     * passes to the astrogre_pattern at the end of parsing. */
    char **names;
    int   *name_idx;
    size_t *name_len;   /* a name may hold NUL */
    int    n_names;
    int    cap_names;

    /* Group-by-index table — populated when each capture group's
     * IRE_GROUP node is fully built so backward `\g<N>` / `\g<name>`
     * references can resolve.  Forward references error out. */
    struct ire_node **groups_by_idx;
    int               cap_groups;
    int               n_subcalls;   /* `\g<…>` references seen */
    struct ire_node **fwd_node;     /* `\g<name>` before its group: resolved when the parse is done */
    const uint8_t   **fwd_name;
    size_t           *fwd_len;
    int               n_fwd, cap_fwd;
    int               n_backrefs;   /* back-references seen: loops then check captures for emptiness */
    int               n_lv0_refs;   /* `\k<name-0>` (this recursion level's capture) seen: calls snapshot the captures */
    bool              ref_lv0;      /* re_resolve_ref: the reference it just read had a `+N` / `-N` level … */
    int               ref_lvl;      /* … this one */
} re_parser_t;

static void re_error(re_parser_t *q, const char *msg) {
    if (q->error) return;
    q->error = true;
    snprintf(q->errbuf, sizeof(q->errbuf), "regex parse error: %.200s (at offset %ld)",
             msg, (long)(q->p - (q->end - (q->end - q->p) - 0)));
    /* offset arithmetic above is just for the message; not exact start-relative */
}

/* re_error with an Onigmo-style "<name>" argument: "<prefix><NAME><suffix>" */
static void re_error_nm(re_parser_t *q, const char *prefix, const uint8_t *s, const uint8_t *e, const char *suffix) {
    char buf[256];
    const size_t n = (size_t)(e - s) < 150 ? (size_t)(e - s) : 150;
    snprintf(buf, sizeof buf, "%s%.*s%s", prefix, (int)n, (const char *)s, suffix);
    re_error(q, buf);
}

/* A feature the multibyte schemes do not have yet: the caller can match another way (koruby transcodes). */
static bool astrogre_unsupported_flag;
static void re_unsupported(re_parser_t *q, const char *what) {
    if (q->error) return;
    re_error(q, what);
    astrogre_unsupported_flag = true;
}
static bool q_mb(const re_parser_t *q) { return q->encoding == AGRE_ENC_MB; }
/* A multibyte scheme without tables: \w, \b, \p{}, POSIX brackets, /i go the caller's other way */
static bool q_mb_bare(const re_parser_t *q) { return q_mb(q) && q->mbenc == AGRE_MBENC_NONE; }
/* The largest character code: a multibyte scheme's code is its bytes, past Unicode's. */
static uint32_t q_cp_max(const re_parser_t *q) { return q_mb(q) ? AGRE_MB_CP_MAX : AGRE_CP_MAX; }
/* class members are whole characters (cps holds the codes >= 0x80), not bytes */
static bool q_chars(const re_parser_t *q) { return q->encoding != AGRE_ENC_ASCII; }
/* Bytes of the character at q->p (1 unless a multibyte scheme). */
static size_t re_char_len(const re_parser_t *q) {
    if (!q_mb(q) || q->p >= q->end) return 1;
    return agre_sch_adv(q->sch, q->p, (size_t)(q->end - q->p));
}

static int re_peek(re_parser_t *q) {
    if (q->p >= q->end) return -1;
    return *q->p;
}

static int re_get(re_parser_t *q) {
    if (q->p >= q->end) return -1;
    return *q->p++;
}

/* Skip whitespace and # comments when /x is in effect. */
static void re_skip_ws(re_parser_t *q) {
    if (!q->extended) return;
    for (;;) {
        if (q->p >= q->end) return;
        uint8_t c = *q->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            q->p++;
        } else if (c == '#') {
            while (q->p < q->end && *q->p != '\n') q->p++;
        } else {
            return;
        }
    }
}

static ire_node_t *parse_alt(re_parser_t *q);

/* Bitmap helpers */
static void bm_set(uint64_t bm[4], uint8_t b) { bm[b >> 6] |= (1ULL << (b & 63)); }
static bool bm_test(const uint64_t bm[4], uint8_t b) { return (bm[b >> 6] >> (b & 63)) & 1; }
static void bm_set_range(uint64_t bm[4], uint8_t lo, uint8_t hi) {
    for (int i = lo; i <= hi; i++) bm_set(bm, (uint8_t)i);
}
static void bm_invert(uint64_t bm[4]) {
    for (int i = 0; i < 4; i++) bm[i] = ~bm[i];
}
static void bm_or(uint64_t a[4], const uint64_t b[4]) {
    for (int i = 0; i < 4; i++) a[i] |= b[i];
}
static void bm_and(uint64_t a[4], const uint64_t b[4]) {
    for (int i = 0; i < 4; i++) a[i] &= b[i];
}

/* Apply /i case-fold expansion to a single ASCII char */
static void bm_set_ci(uint64_t bm[4], uint8_t b, bool ci) {
    bm_set(bm, b);
    if (ci) {
        if (b >= 'A' && b <= 'Z') bm_set(bm, b + 32);
        else if (b >= 'a' && b <= 'z') bm_set(bm, b - 32);
    }
}

/* Close an ASCII bitmap under case folding (A <-> a) */
static void bm_ascii_ci_close(uint64_t bm[4]) {
    for (uint8_t b = 'A'; b <= 'Z'; b++)
        if (bm_test(bm, b) || bm_test(bm, (uint8_t)(b + 32))) { bm_set(bm, b); bm_set(bm, (uint8_t)(b + 32)); }
}

/* POSIX bracket-class names.  ASCII semantics only (no Unicode). */
static bool
bm_posix_class(const char *restrict name, size_t name_len, uint64_t out[restrict 4])
{
    out[0] = out[1] = out[2] = out[3] = 0;
    #define MATCH(s) (name_len == sizeof(s) - 1 && memcmp(name, s, sizeof(s) - 1) == 0)
    if      (MATCH("alpha"))  { bm_set_range(out, 'A', 'Z'); bm_set_range(out, 'a', 'z'); }
    else if (MATCH("digit"))  { bm_set_range(out, '0', '9'); }
    else if (MATCH("alnum"))  { bm_set_range(out, 'A', 'Z'); bm_set_range(out, 'a', 'z'); bm_set_range(out, '0', '9'); }
    else if (MATCH("upper"))  { bm_set_range(out, 'A', 'Z'); }
    else if (MATCH("lower"))  { bm_set_range(out, 'a', 'z'); }
    else if (MATCH("xdigit")) { bm_set_range(out, '0', '9'); bm_set_range(out, 'A', 'F'); bm_set_range(out, 'a', 'f'); }
    else if (MATCH("space"))  { bm_set(out, ' '); bm_set(out, '\t'); bm_set(out, '\n'); bm_set(out, '\v'); bm_set(out, '\f'); bm_set(out, '\r'); }
    else if (MATCH("blank"))  { bm_set(out, ' '); bm_set(out, '\t'); }
    else if (MATCH("print"))  { bm_set_range(out, 0x20, 0x7e); }
    else if (MATCH("graph"))  { bm_set_range(out, 0x21, 0x7e); }
    else if (MATCH("cntrl"))  { bm_set_range(out, 0x00, 0x1f); bm_set(out, 0x7f); }
    else if (MATCH("punct"))  {
        for (int i = 0x21; i <= 0x7e; i++) {
            const int alnum = (i >= '0' && i <= '9') || (i >= 'A' && i <= 'Z') || (i >= 'a' && i <= 'z');
            if (!alnum) bm_set(out, (uint8_t)i);
        }
    }
    else if (MATCH("ascii")) { bm_set_range(out, 0x00, 0x7f); }
    else if (MATCH("word"))  { bm_set_range(out, 'A', 'Z'); bm_set_range(out, 'a', 'z'); bm_set_range(out, '0', '9'); bm_set(out, '_'); }
    else { return false; }
    #undef MATCH
    return true;
}

/* \d \w \s and friends inside a class */
static void bm_add_special(uint64_t bm[4], int c) {
    switch (c) {
    case 'd': bm_set_range(bm, '0', '9'); break;
    case 'D':
        for (int i = 0; i < 256; i++) if (!(i >= '0' && i <= '9')) bm_set(bm, (uint8_t)i);
        break;
    case 'w':
        bm_set_range(bm, '0', '9');
        bm_set_range(bm, 'A', 'Z');
        bm_set_range(bm, 'a', 'z');
        bm_set(bm, '_');
        break;
    case 'W':
        for (int i = 0; i < 256; i++) {
            int wc = (i >= '0' && i <= '9') || (i >= 'A' && i <= 'Z') ||
                     (i >= 'a' && i <= 'z') || (i == '_');
            if (!wc) bm_set(bm, (uint8_t)i);
        }
        break;
    case 's':
        bm_set(bm, ' ');
        bm_set(bm, '\t');
        bm_set(bm, '\n');
        bm_set(bm, '\v');
        bm_set(bm, '\f');
        bm_set(bm, '\r');
        break;
    case 'S':
        for (int i = 0; i < 256; i++) {
            int ws = (i == ' ' || i == '\t' || i == '\n' || i == '\v' || i == '\f' || i == '\r');
            if (!ws) bm_set(bm, (uint8_t)i);
        }
        break;
    /* Onigmo extensions: \h / \H — hex digit shortcut. */
    case 'h':
        bm_set_range(bm, '0', '9');
        bm_set_range(bm, 'A', 'F');
        bm_set_range(bm, 'a', 'f');
        break;
    case 'H':
        for (int i = 0; i < 256; i++) {
            const int hex = (i >= '0' && i <= '9') || (i >= 'A' && i <= 'F') || (i >= 'a' && i <= 'f');
            if (!hex) bm_set(bm, (uint8_t)i);
        }
        break;
    default: break;
    }
}

/* Defined below, next to the codepoint-set helpers. */
static bool parse_prop_ref(re_parser_t *q, bool negate, uint64_t bm[4], agre_cpsetb_t *cps, bool standalone);
static void cls_ci_close(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps);
static void cls_negate(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps);
/* CRuby's "invalid character property name {NAME}" (the Regexp layer appends ": /source/") */
static void prop_name_error(re_parser_t *q, const uint8_t *name, size_t len) {
    char buf[200];
    snprintf(buf, sizeof buf, "invalid character property name {%.*s}", (int)(len < 150 ? len : 150), (const char *)name);
    re_error(q, buf);
}

static int re_hex_val(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* `\xH` or `\xHH` — Ruby takes one or two hex digits, so `\xAG` is 0x0A
 * followed by a literal G.  Zero digits is an error. */
static bool parse_hex_escape(re_parser_t *q, uint8_t *out) {
    int v = 0, n = 0;
    while (n < 2 && q->p < q->end) {
        const int d = re_hex_val(*q->p);
        if (d < 0) break;
        v = v * 16 + d; q->p++; n++;
    }
    if (n == 0) { re_error(q, "invalid hex escape"); return false; }
    *out = (uint8_t)v;
    return true;
}

/* `\N` inside a character class: up to three octal digits (no back-references
 * exist here, so every digit escape is octal). */
static uint8_t parse_octal_escape(re_parser_t *q, int first) {
    int v = first - '0', n = 1;
    while (n < 3 && q->p < q->end && *q->p >= '0' && *q->p <= '7') {
        v = v * 8 + (*q->p++ - '0'); n++;
    }
    return (uint8_t)v;
}

/* `\cX` / `\C-X` — the control character X stands for (Onigmo's
 * fetch_escaped_value: X & 0x9F).  X may itself be an escape
 * (`\c\xFF`, `\c\M-a`, `\c\101`); a raw non-ASCII byte is refused.  Returns
 * false with the error set. */
static bool parse_ctrl_escape(re_parser_t *q, bool dashed, uint8_t *out);
/* the value of the escape after a `\` inside \c / \M- (Onigmo fetch_escaped_value) */
static bool parse_escaped_value(re_parser_t *q, uint8_t *out) {
    const int e = re_get(q);
    if (e < 0) { re_error(q, "too short escape sequence"); return false; }
    switch (e) {
      case 'x': return parse_hex_escape(q, out);
      case 'c': return parse_ctrl_escape(q, false, out);
      case 'C': return parse_ctrl_escape(q, true, out);
      case 'M':
        if (re_peek(q) != '-') { re_error(q, "too short meta escape"); return false; }
        q->p++;
        { const int m = re_get(q); uint8_t v;
          if (m < 0) { re_error(q, "too short meta escape"); return false; }
          if (m == '\\') { if (!parse_escaped_value(q, &v)) return false; }
          else v = (uint8_t)m;
          *out = (uint8_t)(v | 0x80); return true; }
      case 'n': *out = '\n'; return true;   case 't': *out = '\t'; return true;
      case 'r': *out = '\r'; return true;   case 'f': *out = '\f'; return true;
      case 'v': *out = '\v'; return true;   case 'a': *out = '\a'; return true;
      case 'e': *out = 0x1b; return true;
      default:
        if (e >= '0' && e <= '7') { *out = parse_octal_escape(q, e); return true; }
        *out = (uint8_t)e; return true;
    }
}
static bool parse_ctrl_escape(re_parser_t *q, bool dashed, uint8_t *out) {
    if (dashed) {
        if (re_peek(q) != '-') { re_error(q, "too short escape sequence"); return false; }
        q->p++;
    }
    const int x = re_get(q);
    if (x < 0) { re_error(q, "too short escape sequence"); return false; }
    uint8_t v;
    if (x == '\\') { if (!parse_escaped_value(q, &v)) return false; }
    else if (x >= 0x80) { re_error(q, "too short control escape"); return false; }
    else v = (uint8_t)x;
    *out = (uint8_t)(v & 0x9F);
    return true;
}

/* Parse a single escape inside a class.  Returns 1 if handled (already set
 * bits), 0 if it was a single character (write *out_byte).  `cps` collects
 * members at or above U+0080; NULL when the caller can't take any. */
static void cls_cp_add(re_parser_t *q, agre_cpsetb_t *cps, uint32_t lo, uint32_t hi);   /* fwd (defined below) */
/* In UTF-8 a negated shorthand takes a whole non-ASCII char, not its bytes. */
static const char *uni_shorthand_prop(const re_parser_t *q, int e);   /* fwd */
static void posix_class_unicode(re_parser_t *q, const char *name, size_t name_len, bool neg, agre_cpsetb_t *cps);   /* fwd */
static void shorthand_add(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps, int e) {
    if (q_mb_bare(q) && (e == 'w' || e == 'W')) { re_unsupported(q, "\\w in a multibyte encoding"); return; }
    uint64_t sb[4] = {0};
    bm_add_special(sb, e);
    const char *const prop = cps != NULL ? uni_shorthand_prop(q, e) : NULL;   /* (?u) */
    if (prop != NULL) {
        sb[2] = sb[3] = 0;
        posix_class_unicode(q, prop, strlen(prop), isupper(e) != 0, cps);
    } else if (cps != NULL && isupper(e)) {
        sb[2] = sb[3] = 0;
        cls_cp_add(q, cps, 0x80, q_cp_max(q));
    }
    bm_or(bm, sb);
}
static int parse_class_escape(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps, uint8_t *out_byte, uint32_t *out_cp) {
    *out_cp = 0;
    int c = re_get(q);
    switch (c) {
    case 'd': case 'D': case 'w': case 'W': case 's': case 'S':
    case 'h': case 'H':
        shorthand_add(q, bm, cps, c);
        return 1;
    case 'p': case 'P':
        if (re_peek(q) != '{') { *out_byte = (uint8_t)c; return 0; }   /* no `{name}`: the letter itself (CRuby warns) */
        if (q_mb_bare(q)) { re_unsupported(q, "\\p{} in a multibyte encoding"); return 1; }
        parse_prop_ref(q, c == 'P', bm, cps, false);
        return 1;
    case 'n': *out_byte = '\n'; return 0;
    case 't': *out_byte = '\t'; return 0;
    case 'r': *out_byte = '\r'; return 0;
    case 'f': *out_byte = '\f'; return 0;
    case 'v': *out_byte = '\v'; return 0;
    case '0': case '1': case '2': case '3':
    case '4': case '5': case '6': case '7':
        *out_byte = parse_octal_escape(q, c); return 0;
    case 'a': *out_byte = '\a'; return 0;
    case 'e': *out_byte = 0x1b; return 0;
    case 'c': case 'C':                                /* control char: \cX / \C-X */
        if (!parse_ctrl_escape(q, c == 'C', out_byte)) return 1;   /* error already set */
        return 0;
    /* Inside a class, `\b` is backspace (0x08), not word-boundary. */
    case 'b': *out_byte = '\b'; return 0;
    case 'x':
        parse_hex_escape(q, out_byte);
        return 0;
    case 'u': {
        /* \uHHHH or \u{H...} inside [].  Our class is byte-level
         * so only ASCII codepoints (cp < 0x80) can be expressed
         * as a single bitmap entry; for multi-byte we would have
         * to special-case the matcher.  Match Onigmo's behavior
         * for ASCII; reject the rest with a clear error. */
        uint32_t cp = 0;
        if (q->p < q->end && *q->p == '{') {
            q->p++;
            /* Onigmo allows a WHITESPACE-SEPARATED LIST here, and inside a class
             * every codepoint in it is its own member (`[\u{61 62}]` = [ab]).
             * Reading only one run of digits rejected the whole pattern
             * ("invalid Unicode list"), which is how rubocop's
             * Style/RedundantRegexpCharacterClass spec failed to even parse. */
            uint32_t lbuf[16], *list = lbuf; int ncp = 0, lcap = 16;   /* grows: net-imap lists hundreds */
            for (;;) {
                while (q->p < q->end && (*q->p == ' ' || *q->p == '\t')) q->p++;
                if (q->p >= q->end || *q->p == '}') break;
                if (ncp == lcap) {
                    uint32_t *const nl = (uint32_t *)malloc((size_t)lcap * 2 * sizeof *nl);
                    if (nl == NULL) { if (list != lbuf) free(list); re_error(q, "invalid Unicode list"); return 0; }
                    memcpy(nl, list, (size_t)ncp * sizeof *nl);
                    if (list != lbuf) free(list);
                    list = nl; lcap *= 2;
                }
                uint32_t v = 0; int n = 0;
                while (q->p < q->end && n < 8) {
                    const int ch = *q->p;
                    int d;
                    if (ch >= '0' && ch <= '9') d = ch - '0';
                    else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                    else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
                    else break;
                    v = (v << 4) | (uint32_t)d;
                    q->p++; n++;
                }
                if (n == 0) {
                    if (list != lbuf) free(list);
                    re_error(q, "invalid Unicode list"); return 0;
                }
                list[ncp++] = v;
            }
            if (q->p >= q->end || *q->p != '}' || ncp == 0) { if (list != lbuf) free(list); re_error(q, "invalid Unicode list"); return 0; }
            q->p++;
            if (ncp > 1) {                      /* each one is its own member; the LAST may start a range (Onigmo) */
                if (cps == NULL) { if (list != lbuf) free(list); re_error(q, "char-class value at end of range"); return 0; }
                for (int i = 0; i < ncp - 1; i++) {
                    const uint32_t v = list[i];
                    if (v < 0x80) bm_set_ci(bm, (uint8_t)v, q->case_insensitive);
                    else if (q->encoding != AGRE_ENC_UTF8) {
                        if (list != lbuf) free(list);
                        re_error(q, "multi-byte \\u inside [] needs UTF-8 mode"); return 1;
                    } else cls_cp_add(q, cps, v, v);
                }
            }
            cp = list[ncp - 1];
            if (list != lbuf) free(list);
        } else {
            if (q->p + 4 > q->end) { re_error(q, "invalid Unicode escape"); return 0; }
            for (int n = 0; n < 4; n++) {
                const int ch = q->p[n];
                int d;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
                else { re_error(q, "invalid Unicode escape"); return 0; }
                cp = (cp << 4) | (uint32_t)d;
            }
            q->p += 4;
        }
        if (cp >= 0x80) {
            if (q->encoding != AGRE_ENC_UTF8) {
                re_error(q, "multi-byte \\u inside [] needs UTF-8 mode");
                return 0;
            }
            *out_cp = cp;   /* member is a codepoint; caller routes it */
            return 0;
        }
        *out_byte = (uint8_t)cp;
        return 0;
    }
    case '\\': *out_byte = '\\'; return 0;
    case ']':  *out_byte = ']';  return 0;
    case '-':  *out_byte = '-';  return 0;
    case '^':  *out_byte = '^';  return 0;
    case '/':  *out_byte = '/';  return 0;
    case '[':  *out_byte = '[';  return 0;
    case '.':  *out_byte = '.';  return 0;
    default:
        if (q_mb(q) && c >= 0x80) {   /* an escaped multibyte character is that character */
            uint32_t code;
            const int l = agre_sch_next(q->sch, q->p - 1, (size_t)(q->end - q->p + 1), &code);
            if (l <= 0) { re_error(q, "invalid multibyte character"); return 1; }
            q->p += l - 1;
            *out_cp = code;
            return 0;
        }
        /* `\§` — an escaped multi-byte character is that character (CRuby).
         * Taking only the lead byte here left the continuation bytes to be
         * read as members, which then failed as "invalid UTF-8". */
        if (q->encoding == AGRE_ENC_UTF8 && c >= 0x80) {
            uint32_t cp = 0; int need = 0;
            if      ((c & 0xE0) == 0xC0) { cp = (uint32_t)(c & 0x1F); need = 1; }
            else if ((c & 0xF0) == 0xE0) { cp = (uint32_t)(c & 0x0F); need = 2; }
            else if ((c & 0xF8) == 0xF0) { cp = (uint32_t)(c & 0x07); need = 3; }
            else { *out_byte = (uint8_t)c; return 0; }   /* stray continuation byte: keep it as a byte */
            for (int k = 0; k < need; k++) {
                if (q->p >= q->end || (*q->p & 0xC0) != 0x80) { *out_byte = (uint8_t)c; return 0; }
                cp = (cp << 6) | (uint32_t)(*q->p & 0x3F);
                q->p++;
            }
            *out_cp = cp;
            return 0;
        }
        *out_byte = (uint8_t)c;
        return 0;
    }
}

/* ---- multi-byte class members (UTF-8) -------------------------------------
 * The class bitmap is byte-level; members at or above U+0080 (literal
 * multi-byte characters, \u escapes, \p{...} properties, the Unicode part
 * of the POSIX bracket classes) are collected as codepoint ranges in a
 * separate builder.  A class that ends up with any of those lowers to
 * node_re_uniclass — a codepoint matcher — instead of the byte bitmap. */
static void
cls_cp_add(re_parser_t *q, agre_cpsetb_t *cps, uint32_t lo, uint32_t hi)
{
    if (cps == NULL) {   /* caller didn't plumb a codepoint accumulator */
        re_error(q, "multi-byte char-class member is not supported here");
        return;
    }
    if (!agre_cpsetb_add_max(cps, lo, hi, q_cp_max(q))) re_error(q, "out of memory in char-class");
}

/* Add a property's members within [0x80, AGRE_CP_MAX] to `cps` — or, when
 * `neg`, the gaps between them.  The sub-0x80 part is handled by the
 * caller's byte bitmap. */
static void
cls_cp_add_prop_high(re_parser_t *q, agre_cpsetb_t *cps, const agre_cpset_t *s, bool neg)
{
    if (!neg) {
        for (uint32_t i = 0; i < s->n; i++) {
            if (s->r[i].hi < 0x80) continue;
            cls_cp_add(q, cps, s->r[i].lo < 0x80 ? 0x80 : s->r[i].lo, s->r[i].hi);
        }
        return;
    }
    uint32_t next = 0x80;
    for (uint32_t i = 0; i < s->n; i++) {
        if (s->r[i].hi < 0x80) continue;
        const uint32_t lo = s->r[i].lo < 0x80 ? 0x80 : s->r[i].lo;
        if (lo > next) cls_cp_add(q, cps, next, lo - 1);
        if (s->r[i].hi >= AGRE_CP_MAX) return;
        next = s->r[i].hi + 1;
    }
    cls_cp_add(q, cps, next, AGRE_CP_MAX);
}

/* ---- \p{...}, POSIX brackets and /i in a multibyte scheme: Onigmo's answers in agre_mbctype.h ---- */
static const agre_mbprop_t *
mb_prop_find(const re_parser_t *q, const char *const name, const size_t len)
{
    for (size_t i = 0; i < AGRE_MBPROP_N; i++) {
        const agre_mbprop_t *const pr = &agre_mbprop_tab[q->mbenc][i];
        if (strlen(pr->name) == len && strncasecmp(pr->name, name, len) == 0) return pr;
    }
    return NULL;
}
/* The property's non-ASCII members, or when `neg` the rest of [0x80, max]. */
static void
mb_prop_add_high(re_parser_t *q, agre_cpsetb_t *cps, const agre_mbprop_t *const pr, const bool neg)
{
    uint32_t next = 0x80;
    for (uint32_t i = 0; i < pr->n; i++) {
        if (!neg) cls_cp_add(q, cps, pr->r[i].lo, pr->r[i].hi);
        else {
            if (pr->r[i].lo > next) cls_cp_add(q, cps, next, pr->r[i].lo - 1);
            next = pr->r[i].hi + 1;
        }
    }
    if (neg) cls_cp_add(q, cps, next, AGRE_MB_CP_MAX);
}
/* /i: each non-ASCII member's partner joins (one to one in these encodings; ASCII is the bitmap's /i). */
static void
mb_ci_close(re_parser_t *q, agre_cpsetb_t *cps)
{
    const uint32_t n = cps->n, nf = agre_mbfold_tab[q->mbenc].n;
    const agre_mbfold_t *const f = agre_mbfold_tab[q->mbenc].r;
    if (n == 0) return;
    agre_cprange_t *const was = (agre_cprange_t *)malloc(n * sizeof *was);   /* cls_cp_add grows cps->r */
    if (was == NULL) { re_error(q, "out of memory in char-class"); return; }
    memcpy(was, cps->r, n * sizeof *was);
    for (uint32_t i = 0; i < n; i++)
        for (uint32_t j = 0; j < nf; j++) {
            const uint32_t lo = was[i].lo > f[j].lo ? was[i].lo : f[j].lo, hi = was[i].hi < f[j].hi ? was[i].hi : f[j].hi;
            if (lo <= hi) cls_cp_add(q, cps, (uint32_t)((int32_t)lo + f[j].delta), (uint32_t)((int32_t)hi + f[j].delta));
        }
    free(was);
}

/* `\p{NAME}` / `\P{NAME}` — the `\p` or `\P` is already consumed.  Adds the
 * property (complemented when `negate`) to the caller's byte bitmap (ASCII
 * half) and codepoint accumulator (the rest).  `\p{^NAME}` flips too. */
static bool
parse_prop_ref(re_parser_t *q, bool negate, uint64_t bm[4], agre_cpsetb_t *cps, bool standalone)
{
    if (re_peek(q) != '{') { re_error(q, "invalid character property"); return false; }
    q->p++;
    const uint8_t *name = q->p;
    while (q->p < q->end && *q->p != '}') q->p++;
    if (q->p >= q->end) {   /* CRuby names the text without its last character: \p{abc → {ab} */
        const size_t rest = (size_t)(q->end - name);
        prop_name_error(q, name, rest > 0 ? rest - 1 : 0);
        return false;
    }
    const uint8_t *const name_end = q->p;
    q->p++;                                   /* consume '}' */
    if (name < name_end && *name == '^') { negate = !negate; name++; }

    if (q_mb(q)) {   /* the encoding's own names and sets, the same in every (?a) / (?d) / (?u) mode (Onigmo) */
        const agre_mbprop_t *const pr = mb_prop_find(q, (const char *)name, (size_t)(name_end - name));
        if (pr == NULL) { prop_name_error(q, name, (size_t)(name_end - name)); return false; }
        uint64_t pos[4] = { pr->ascii[0], pr->ascii[1], 0, 0 };
        agre_cpsetb_t pc = { 0 };
        mb_prop_add_high(q, &pc, pr, false);
        if (standalone && q->case_insensitive) { bm_ascii_ci_close(pos); mb_ci_close(q, &pc); }   /* folded, then complemented */
        if (negate) cls_negate(q, pos, &pc);
        bm_or(bm, pos);
        for (uint32_t i = 0; i < pc.n; i++) cls_cp_add(q, cps, pc.r[i].lo, pc.r[i].hi);
        agre_cpsetb_free(&pc);
        return !q->error;
    }

    /* US-ASCII / binary: only the POSIX-bracket names exist (matched case-insensitively, nothing ignored) */
    if (q->encoding != AGRE_ENC_UTF8) {
        static const char *const ascii_props[] = { "alnum", "alpha", "ascii", "blank", "cntrl", "digit", "graph", "lower",
                                                   "print", "punct", "space", "upper", "xdigit", "word" };
        const size_t nl = (size_t)(name_end - name);
        bool ok = false;
        for (size_t i = 0; i < sizeof ascii_props / sizeof ascii_props[0] && !ok; i++)
            ok = strlen(ascii_props[i]) == nl && strncasecmp(ascii_props[i], (const char *)name, nl) == 0;
        if (!ok) { prop_name_error(q, name, nl); return false; }
    }
    agre_cpset_t s;
    if (!agre_uni_prop_find((const char *)name, (size_t)(name_end - name), &s)) {
        prop_name_error(q, name, (size_t)(name_end - name));
        return false;
    }
    if (standalone && q->case_insensitive) {   /* Onigmo folds the property, then \P / \p{^} complements it */
        uint64_t pos[4] = {0};
        for (uint32_t b = 0; b < 0x80; b++)
            if (agre_cpset_contains(&s, b)) bm_set(pos, (uint8_t)b);
        bm_ascii_ci_close(pos);
        if (q->encoding != AGRE_ENC_UTF8) {
            if (negate) bm_invert(pos);
        } else {
            cls_cp_add_prop_high(q, cps, &s, false);
            cls_ci_close(q, pos, cps);
            if (negate) cls_negate(q, pos, cps);
        }
        bm_or(bm, pos);
        return !q->error;
    }
    for (uint32_t b = 0; b < 0x80; b++) {
        if (agre_cpset_contains(&s, b) != negate) bm_set(bm, (uint8_t)b);
    }
    if (q->encoding != AGRE_ENC_UTF8) {   /* US-ASCII / binary: only the ASCII half has properties; \P and \p{^} also take every high byte (the byte-level flip) */
        if (negate) for (uint32_t b = 0x80; b < 0x100; b++) bm_set(bm, (uint8_t)b);
        return !q->error;
    }
    cls_cp_add_prop_high(q, cps, &s, negate);
    return !q->error;
}

static void ire_free(ire_node_t *n);

/* Parse one class operand into `bm` until ']' (consumed) or '&&' (left
 * unconsumed for the caller).  Already past leading `[` and optional
 * `^` (the caller handles the operand-level negate).  Members include
 * literals, ranges, escapes, POSIX bracket classes, and nested `[...]`
 * (which contributes its bitmap by union).
 *
 * `&&` chains intersection: when seen, recursively parses the RHS
 * operand into a fresh bitmap and ANDs it in.  Recursion is left-
 * associative (`A&&B&&C` = `(A&&B)&&C`), which matches Onigmo. */
/* Ruby's POSIX bracket classes are Unicode-aware for UTF-8 patterns.  The
 * ASCII half is already in the caller's bitmap (bm_posix_class); this adds
 * the rest from the generated tables.  `[[:^name:]]` complements. */
static void
posix_class_unicode(re_parser_t *q, const char *name, size_t name_len, bool neg, agre_cpsetb_t *cps)
{
    if (q_mb(q)) {
        const agre_mbprop_t *const pr = mb_prop_find(q, name, name_len);
        if (pr != NULL) mb_prop_add_high(q, cps, pr, neg);
        return;
    }
    agre_cpset_t s;
    if (!agre_posix_prop_find(name, name_len, &s)) return;  /* ASCII-only class (xdigit, ascii) */
    cls_cp_add_prop_high(q, cps, &s, neg);
}

/* The Unicode property `\d` / `\w` / `\s` stands for under (?u), or NULL when
 * the shorthand stays ASCII (every mode but (?u), and always for \h). */
static const char *
uni_shorthand_prop(const re_parser_t *q, int e)
{
    if (q->cc_mode != AGRE_CC_UNICODE || q->encoding == AGRE_ENC_ASCII) return NULL;
    switch (e) {
    case 'd': case 'D': return "digit";
    case 'w': case 'W': return "word";
    case 's': case 'S': return "space";
    default:            return NULL;
    }
}

/* Complement a class operand.  In UTF-8 mode `[^a]` matches one CHARACTER, so
 * the complement has to run over the codepoint space even when every member is
 * ASCII — a byte-level flip made `[^ -~]` match the LEAD BYTE of a multi-byte
 * character and hand the block a broken String (builder's to_xs).
 * ASCII/binary mode (cps == NULL) keeps the byte-level flip, which is what the
 * SIMD prefilters and the first-byte analysis can use. */
static void
cls_negate(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps)
{
    if (cps == NULL) { bm_invert(bm); return; }
    bm[0] = ~bm[0];
    bm[1] = ~bm[1];
    bm[2] = bm[3] = 0;                    /* UTF-8 mode: 0x80.. are not whole characters */
    /* cps holds only >= 0x80; adding the ASCII block first makes the
     * whole-space complement come back as the >= 0x80 complement. */
    if (!agre_cpsetb_add(cps, 0, 0x7F) || !agre_cpsetb_complement_max(cps, q_cp_max(q)))
        re_error(q, "out of memory in char-class");
}

static void parse_class_body(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps);   /* fwd */
/* A nested `[...]` inside a char class — its members join the enclosing set.
 * The opening `[` is already consumed. */
static void parse_nested_class(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps) {
    uint64_t nbm[4] = {0};
    agre_cpsetb_t ncps = { 0 };
    bool nneg = false;
    if (re_peek(q) == '^') { nneg = true; q->p++; }
    parse_class_body(q, nbm, cps ? &ncps : NULL);
    if (nneg) cls_negate(q, nbm, cps ? &ncps : NULL);
    bm_or(bm, nbm);
    if (cps != NULL) {
        const agre_cpset_t v = { ncps.r, ncps.n };
        if (!agre_cpsetb_add_set(cps, &v)) re_error(q, "out of memory in char-class");
    }
    agre_cpsetb_free(&ncps);
}

static void parse_class_body(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps) {
    bool first = true;
    /* Previous member was a whole set (POSIX class / nested class / `\d` /
     * `\p{}`), which can't be the low end of a range — Ruby rejects
     * `[[:alpha:]-z]` and `[\d-x]` but allows a trailing `[[:alpha:]-]`. */
    bool prev_is_set = false;
    int nmem = 0; bool lone_rbracket = false; const uint8_t *first_p = NULL;   /* the first member was a `]` */

    while (q->p < q->end) {
        int c = re_peek(q);

        if (c == ']' && !first) { q->p++; return; }
        if (++nmem == 1) { lone_rbracket = (c == ']'); first_p = q->p; }

        if (prev_is_set && c == '-' && q->p + 1 < q->end && q->p[1] != ']') {
            re_error(q, "unmatched range specifier in char-class");
            return;
        }
        prev_is_set = false;

        /* `&&` set intersection.  An empty side is the empty set (Onigmo: `[&&a]` and `[a&&]` match nothing,
         * `[^a&&]` everything).  After consuming `&&`, recursively parse the RHS into a fresh bitmap, then AND
         * it in.  The recursive call consumes the closing `]`, so we return immediately. */
        if (q->p + 1 < q->end && q->p[0] == '&' && q->p[1] == '&') {
            q->p += 2;
            q->cls_and = true;
            uint64_t rhs_bm[4] = {0};
            agre_cpsetb_t rhs_cps = { 0 };
            if (re_peek(q) == ']') q->p++;                 /* `[a&&]`: an empty right side */
            else parse_class_body(q, rhs_bm, cps ? &rhs_cps : NULL);
            bm_and(bm, rhs_bm);
            if (cps != NULL) {
                const agre_cpset_t v = { rhs_cps.r, rhs_cps.n };
                agre_cpsetb_intersect(cps, &v);
            }
            agre_cpsetb_free(&rhs_cps);
            return;
        }

        /* POSIX bracket class: `[:NAME:]` or `[:^NAME:]`. */
        if (c == '[' && q->p + 1 < q->end && q->p[1] == ':') {
            const uint8_t *const save = q->p;
            q->p += 2;
            const bool neg = (re_peek(q) == '^');
            if (neg) q->p++;
            const uint8_t *const name_start = q->p;
            while (q->p < q->end && *q->p != ':' && *q->p != ']') q->p++;
            const size_t name_len = (size_t)(q->p - name_start);
            if (q->p + 1 < q->end && q->p[0] == ':' && q->p[1] == ']') {
                if (q_mb_bare(q)) { re_unsupported(q, "POSIX bracket in a multibyte encoding"); return; }
                uint64_t mask[4];
                if (bm_posix_class((const char *)name_start, name_len, mask)) {
                    q->p += 2;  /* consume `:]` */
                    if (neg) bm_invert(mask);
                    if (q_mb(q)) {   /* bytes >= 0x80 are not characters; under (?a) a negated class takes them all */
                        mask[2] = mask[3] = 0;
                        if (neg && q->cc_mode == AGRE_CC_ASCII) cls_cp_add(q, cps, 0x80, q_cp_max(q));
                    }
                    bm_or(bm, mask);
                    /* Ruby's POSIX classes are Unicode-aware; add the
                     * non-ASCII half (or its complement) too. */
                    if (q_chars(q) && cps != NULL &&
                        q->cc_mode != AGRE_CC_ASCII)
                        posix_class_unicode(q, (const char *)name_start, name_len, neg, cps);
                    first = false;
                    prev_is_set = true;
                    continue;
                }
                re_error(q, "invalid POSIX bracket type");
                return;
            }
            q->p = save;  /* restore; treat `[` as nested class below */
        }

        /* Nested `[...]` member: contributes its bitmap by union.
         * Used both standalone (e.g. `[abc[def]]`) and as the RHS of
         * `&&` (e.g. `[a-z&&[^aeiou]]`). */
        if (c == '[') {
            q->p++;  /* consume '[' */
            parse_nested_class(q, bm, cps);
            first = false;
            /* NOT prev_is_set: Ruby rejects `[[:alpha:]-z]` and `[\d-x]` but
             * takes the `-` after a NESTED class as a literal
             * (`[[[:alnum:]]-_.]` is kramdown's autolink pattern). */
            continue;
        }

        first = false;

        uint8_t byte_val = 0;
        uint32_t cp_val = 0;                  /* != 0 → member is a codepoint (>= U+0080) */
        bool got_byte = false;

        if (c == '\\') {
            q->p++;
            if (parse_class_escape(q, bm, cps, &byte_val, &cp_val)) {
                prev_is_set = true;
                continue;  /* set was applied */
            }
            got_byte = true;
        } else if (q_mb(q) && c >= 0x80) {
            uint32_t code;
            const int l = agre_sch_next(q->sch, q->p, (size_t)(q->end - q->p), &code);
            if (l <= 0) { re_error(q, "invalid multibyte character"); return; }
            q->p += l;
            cp_val = code;
            got_byte = true;
        } else if (q->encoding == AGRE_ENC_UTF8 && c >= 0x80) {
            /* Literal multi-byte character: decode the whole codepoint (the
             * old byte-wise reading put each UTF-8 byte in the bitmap, which
             * never matches a codepoint in UTF-8 subject mode). */
            uint32_t cp = 0; int need = 0;
            if      ((c & 0xE0) == 0xC0) { cp = (uint32_t)(c & 0x1F); need = 1; }
            else if ((c & 0xF0) == 0xE0) { cp = (uint32_t)(c & 0x0F); need = 2; }
            else if ((c & 0xF8) == 0xF0) { cp = (uint32_t)(c & 0x07); need = 3; }
            else { re_error(q, "invalid UTF-8 in char-class"); return; }
            q->p++;
            for (int k = 0; k < need; k++) {
                if (q->p >= q->end || (*q->p & 0xC0) != 0x80) { re_error(q, "invalid UTF-8 in char-class"); return; }
                cp = (cp << 6) | (uint32_t)(*q->p & 0x3F);
                q->p++;
            }
            cp_val = cp;
            got_byte = true;
        } else {
            re_get(q);
            byte_val = (uint8_t)c;
            got_byte = true;
        }

        if (!got_byte) continue;

        /* range? — but stop short of `&&` (Onigmo treats `x-&` as not
         * a range; here `&&` ends the operand even if it follows `-`). */
        const bool peek_amp = (q->p + 2 < q->end && q->p[0] == '-' &&
                               q->p[1] == '&' && q->p[2] == '&');
        if (q->p + 1 < q->end && q->p[0] == '-' && q->p[1] != ']' && !peek_amp) {
            q->p++;  /* consume '-' */
            uint32_t hi_cp = 0;
            uint8_t hi = 0;
            int c2 = re_peek(q);
            /* `a-[bc]` — Onigmo does not make a range here; the nested class
             * REPLACES the pending low operand (`/[a-[bc]]/` matches b and c,
             * not a and not `-`).  Odd, but it is what CRuby compiles, and a
             * gem's regex must not fail to compile over it. */
            if (c2 == '[') {
                q->p++;
                parse_nested_class(q, bm, cps);
                first = false;
                continue;
            }
            if (c2 == '\\') {
                q->p++;
                uint64_t dummy[4] = {0};
                uint8_t hib;
                if (parse_class_escape(q, dummy, NULL, &hib, &hi_cp)) {
                    re_error(q, "char-class value at end of range");
                    return;
                }
                hi = hib;
            } else if (q_mb(q) && c2 >= 0x80) {
                uint32_t code;
                const int l = agre_sch_next(q->sch, q->p, (size_t)(q->end - q->p), &code);
                if (l <= 0) { re_error(q, "invalid multibyte character"); return; }
                q->p += l;
                hi_cp = code;
            } else if (q->encoding == AGRE_ENC_UTF8 && c2 >= 0x80) {
                uint32_t cp = 0; int need = 0;
                if      ((c2 & 0xE0) == 0xC0) { cp = (uint32_t)(c2 & 0x1F); need = 1; }
                else if ((c2 & 0xF0) == 0xE0) { cp = (uint32_t)(c2 & 0x0F); need = 2; }
                else if ((c2 & 0xF8) == 0xF0) { cp = (uint32_t)(c2 & 0x07); need = 3; }
                else { re_error(q, "invalid UTF-8 in char-class"); return; }
                q->p++;
                for (int k = 0; k < need; k++) {
                    if (q->p >= q->end || (*q->p & 0xC0) != 0x80) { re_error(q, "invalid UTF-8 in char-class"); return; }
                    cp = (cp << 6) | (uint32_t)(*q->p & 0x3F);
                    q->p++;
                }
                hi_cp = cp;
            } else {
                re_get(q);
                hi = (uint8_t)c2;
            }
            /* Normalize to codepoints: ASCII byte members double as
             * codepoints; a range may span the 0x80 boundary. */
            const uint32_t lo_c = cp_val ? cp_val : (uint32_t)byte_val;
            const uint32_t hi_c = hi_cp  ? hi_cp  : (uint32_t)hi;
            if (lo_c > hi_c) { re_error(q, "empty range in char class"); return; }
            if (!q_chars(q)) {
                /* Byte mode (/n): the whole range is bitmap territory. */
                if (hi_c > 0xFF) { re_error(q, "invalid range in char class"); return; }
                for (uint32_t i = lo_c; i <= hi_c; i++)
                    bm_set_ci(bm, (uint8_t)i, q->case_insensitive);
                continue;
            }
            const uint32_t ascii_hi = hi_c < 0x7F ? hi_c : 0x7F;
            if (lo_c <= 0x7F) {
                for (uint32_t i = lo_c; i <= ascii_hi; i++)
                    bm_set_ci(bm, (uint8_t)i, q->case_insensitive);
            }
            if (hi_c >= 0x80)
                cls_cp_add(q, cps, lo_c > 0x80 ? lo_c : 0x80, hi_c);
        } else if (cp_val) {
            cls_cp_add(q, cps, cp_val, cp_val);
        } else {
            bm_set_ci(bm, byte_val, q->case_insensitive);
        }
    }
    re_error(q, lone_rbracket && memchr(first_p + 1, ']', (size_t)(q->end - first_p) - 1) == NULL ? "empty char-class" : "premature end of char-class");   /* a leading `]` and no `]` after it at all */
}

/* Hand a finished (bitmap, codepoint-set) pair to an IRE_UNICLASS node.
 * Takes ownership of the builder's array. */
static ire_node_t *
ire_uniclass(const uint64_t bm[4], agre_cpsetb_t *cps)
{
    ire_node_t *const n = ire_new(IRE_UNICLASS);
    n->u.uni.bm[0] = bm[0];
    n->u.uni.bm[1] = bm[1];
    n->u.uni.r = cps->r;
    n->u.uni.n = cps->n;
    cps->r = NULL;
    cps->n = cps->cap = 0;
    return n;
}

/* ---- /i on non-ASCII codepoints (unicode_fold.h, simple folding) ---- */
static uint32_t agre_fold_cp(const uint32_t cp)
{
    size_t lo = 0, hi = AGRE_FOLD_N;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (agre_fold_tab[mid].cp < cp) lo = mid + 1; else hi = mid;
    }
    return (lo < AGRE_FOLD_N && agre_fold_tab[lo].cp == cp) ? agre_fold_tab[lo].fold : cp;
}
size_t agre_backref_ci_len(const uint8_t *const cap, const size_t cap_len, const uint8_t *const s, const size_t avail)
{
    size_t i = 0, j = 0;
    while (i < cap_len) {
        uint32_t a = 0, b = 0;
        const int la = agre_utf8_decode(cap + i, cap_len - i, &a);
        if (j >= avail) return SIZE_MAX;
        const int lb = agre_utf8_decode(s + j, avail - j, &b);
        if (la <= 0 || lb <= 0) {                     /* broken bytes compare as bytes */
            if (cap[i] != s[j]) return SIZE_MAX;
            i++; j++; continue;
        }
        if (a < 0x80 && a >= 'A' && a <= 'Z') a += 32;      /* the fold table holds only non-ASCII */
        if (b < 0x80 && b >= 'A' && b <= 'Z') b += 32;
        if (a != b && agre_fold_cp(a) != agre_fold_cp(b)) return SIZE_MAX;
        i += (size_t)la; j += (size_t)lb;
    }
    return j;
}
static bool cls_has_cp(const uint64_t bm[4], const agre_cpsetb_t *const cps, const uint32_t cp)
{
    if (cp < 0x80) return (bm[cp >> 6] >> (cp & 63)) & 1u;
    for (uint32_t i = 0; i < cps->n; i++)
        if (cps->r[i].lo <= cp && cp <= cps->r[i].hi) return true;
    return false;
}
static int cmp_u32(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}
/* Close a /i class under case folding: every codepoint sharing a fold with a
 * member joins.  An ASCII member pulls in its non-ASCII partners (K → U+212A)
 * only when the class already has non-ASCII members, so an ASCII class stays a
 * byte bitmap. */
static void cls_ci_close(re_parser_t *q, uint64_t bm[4], agre_cpsetb_t *cps)
{
    if (cps->n == 0) return;
    uint32_t *const hit = (uint32_t *)malloc(AGRE_FOLD_N * sizeof *hit);
    if (hit == NULL) { re_error(q, "out of memory in char-class"); return; }
    size_t nh = 0;
    for (size_t i = 0; i < AGRE_FOLD_N; i++)
        if (cls_has_cp(bm, cps, agre_fold_tab[i].cp) || cls_has_cp(bm, cps, agre_fold_tab[i].fold))
            hit[nh++] = agre_fold_tab[i].fold;
    qsort(hit, nh, sizeof *hit, cmp_u32);
    for (size_t i = 0; i < AGRE_FOLD_N; i++) {
        const uint32_t f = agre_fold_tab[i].fold;
        if (nh == 0 || bsearch(&f, hit, nh, sizeof *hit, cmp_u32) == NULL) continue;
        const uint32_t two[2] = { agre_fold_tab[i].cp, f };
        for (int k = 0; k < 2; k++) {
            if (two[k] < 0x80) bm_set_ci(bm, (uint8_t)two[k], true);
            else cls_cp_add(q, cps, two[k], two[k]);
        }
    }
    free(hit);
}
/* ---- /i on full folds to several codepoints (ß ~ ss, ﬁ ~ fi; agre_mfold_tab) ---- */
static uint32_t re_utf8_encode(uint32_t cp, uint8_t *out);   /* fwd */
static ire_node_t *ci_char_node(re_parser_t *q, ire_node_t *const lit);   /* fwd */
static int agre_mfold_idx(const uint32_t cp)
{
    size_t lo = 0, hi = AGRE_MFOLD_N;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (agre_mfold_tab[mid].cp < cp) lo = mid + 1; else hi = mid;
    }
    return (lo < AGRE_MFOLD_N && agre_mfold_tab[lo].cp == cp) ? (int)lo : -1;
}
static bool agre_mfold_same(const size_t i, const size_t j)
{
    return agre_mfold_tab[i].n == agre_mfold_tab[j].n && memcmp(agre_mfold_tab[i].f, agre_mfold_tab[j].f, sizeof agre_mfold_tab[i].f) == 0;
}
static ire_node_t *ire_alt2(ire_node_t *const l, ire_node_t *const r)
{
    ire_node_t *const a = ire_new(IRE_ALT);
    a->u.alt.l = l;
    a->u.alt.r = r;
    return a;
}
static ire_node_t *ire_lit_bytes(const uint8_t *const b, const uint32_t len, const bool ci)
{
    ire_node_t *const n = ire_new(IRE_LIT);
    n->u.lit.bytes = (char *)malloc(len ? len : 1);
    memcpy(n->u.lit.bytes, b, len);
    n->u.lit.len = len;
    n->u.lit.ci = ci;
    return n;
}
/* Row i's fold string, each codepoint matched case-insensitively. */
static ire_node_t *mfold_seq(re_parser_t *q, const size_t i)
{
    const bool ci = q->case_insensitive;
    q->case_insensitive = true;
    ire_node_t *const cat = ire_new(IRE_CONCAT);
    for (uint8_t k = 0; k < agre_mfold_tab[i].n; k++) {
        uint8_t b[4];
        const uint32_t cp = agre_mfold_tab[i].f[k];
        ire_node_t *const lit = ire_lit_bytes(b, re_utf8_encode(cp, b), true);
        ire_cat_push(cat, cp < 0x80 ? lit : ci_char_node(q, lit));
    }
    q->case_insensitive = ci;
    return cat;
}
/* Every codepoint whose full fold is row i's string (ß and ẞ for "ss"). */
static ire_node_t *mfold_sources(re_parser_t *q, const size_t i)
{
    const uint64_t bm[4] = { 0 };
    agre_cpsetb_t cps = { 0 };
    for (size_t j = 0; j < AGRE_MFOLD_N; j++)
        if (agre_mfold_same(i, j)) cls_cp_add(q, &cps, agre_mfold_tab[j].cp, agre_mfold_tab[j].cp);
    return ire_uniclass(bm, &cps);
}
static void ire_cat_insert(ire_node_t *const cat, const size_t at, ire_node_t *const child)
{
    ire_cat_push(cat, child);
    memmove(cat->u.cat.xs + at + 1, cat->u.cat.xs + at, sizeof(ire_node_t *) * (cat->u.cat.n - 1 - at));
    cat->u.cat.xs[at] = child;
}
/* Runs of a /i literal spelling a full fold ("ss", "fi"), left to right; returns their count. */
static size_t mfold_runs(const uint8_t *const b, const uint32_t len, uint32_t *const rs, uint32_t *const re, uint32_t *const rrow, const size_t cap)
{
    size_t k = 0;
    for (uint32_t o = 0; o < len && k < cap; ) {
        uint32_t fc[3], end[3];
        int nc = 0;
        for (uint32_t p = o; nc < 3 && p < len; nc++) {
            uint32_t cp;
            const int l = agre_utf8_decode(b + p, len - p, &cp);
            if (l <= 0) break;
            fc[nc] = cp < 0x80 ? (uint32_t)((cp >= 'A' && cp <= 'Z') ? cp + 32 : cp) : agre_fold_cp(cp);
            end[nc] = (p += (uint32_t)l);
        }
        if (nc == 0) break;
        int hit = -1, hn = 0;
        for (size_t i = 0; i < AGRE_MFOLD_N && hit < 0; i++) {
            const int n = agre_mfold_tab[i].n;
            if (n <= nc && memcmp(fc, agre_mfold_tab[i].f, sizeof(uint32_t) * (size_t)n) == 0) { hit = (int)i; hn = n; }
        }
        if (hit < 0) { o = end[0]; continue; }
        rs[k] = o; re[k] = end[hn - 1]; rrow[k] = (uint32_t)hit; k++;
        o = end[hn - 1];
    }
    return k;
}
/* Runs j.. of b from offset o on, each run either spelled out or as its source characters. */
static void mfold_any(re_parser_t *q, ire_node_t *const cat, const uint8_t *const b, const uint32_t len, uint32_t o,
                      const uint32_t *const rs, const uint32_t *const re, const uint32_t *const rrow, const size_t j, const size_t k)
{
    for (size_t i = j; i < k; i++) {
        if (rs[i] > o) ire_cat_push(cat, ire_lit_bytes(b + o, rs[i] - o, true));
        ire_cat_push(cat, ire_alt2(ire_lit_bytes(b + rs[i], re[i] - rs[i], true), mfold_sources(q, rrow[i])));
        o = re[i];
    }
    if (o < len) ire_cat_push(cat, ire_lit_bytes(b + o, len - o, true));
}
/* A /i literal holding runs that spell a full fold also matches their source
 * characters ("ss" ~ ß).  From its first run on, the literal stays whole as the
 * first alternative, so an ASCII subject still meets one literal compare; each
 * later alternative takes the source character at one run (and anything at the
 * runs after it). */
static void mfold_split_lits(re_parser_t *q, ire_node_t *const cat)
{
    for (size_t x = 0; x < cat->u.cat.n; x++) {
        ire_node_t *const lit = cat->u.cat.xs[x];
        if (lit->kind != IRE_LIT || !lit->u.lit.ci) continue;
        uint32_t rs[16], re[16], rrow[16];
        const size_t k = mfold_runs((const uint8_t *)lit->u.lit.bytes, lit->u.lit.len, rs, re, rrow, 16);
        if (k == 0) continue;
        const uint32_t p0 = rs[0];                       /* the part before the first run stays in front */
        const uint8_t *const b = (const uint8_t *)lit->u.lit.bytes + p0;
        const uint32_t len = lit->u.lit.len - p0;
        for (size_t i = 0; i < k; i++) { rs[i] -= p0; re[i] -= p0; }
        ire_node_t *alts = NULL;
        for (size_t i = k; i-- > 0; ) {
            ire_node_t *const v = ire_new(IRE_CONCAT);
            if (rs[i] > 0) ire_cat_push(v, ire_lit_bytes(b, rs[i], true));
            ire_cat_push(v, mfold_sources(q, rrow[i]));
            mfold_any(q, v, b, len, re[i], rs, re, rrow, i + 1, k);
            alts = alts ? ire_alt2(v, alts) : v;
        }
        ire_node_t *const node = ire_alt2(ire_lit_bytes(b, len, true), alts);
        if (p0 > 0) {
            lit->u.lit.len = p0;
            ire_cat_insert(cat, ++x, node);
        } else {
            cat->u.cat.xs[x] = node;
            free(lit->u.lit.bytes);
            free(lit);
        }
    }
}

/* A /i literal holding one non-ASCII character becomes the class of its fold
 * partners (the byte compare only folds ASCII), and one with a full fold to
 * several codepoints also matches that string. */
static ire_node_t *ci_char_node(re_parser_t *q, ire_node_t *const lit)
{
    if (!q->case_insensitive || q->encoding != AGRE_ENC_UTF8 || lit->u.lit.len < 2) return lit;
    const uint8_t *const b = (const uint8_t *)lit->u.lit.bytes;
    uint32_t cp;
    if      ((b[0] & 0xE0) == 0xC0 && lit->u.lit.len == 2) cp = ((uint32_t)(b[0] & 0x1F) << 6) | (b[1] & 0x3F);
    else if ((b[0] & 0xF0) == 0xE0 && lit->u.lit.len == 3) cp = ((uint32_t)(b[0] & 0x0F) << 12) | ((uint32_t)(b[1] & 0x3F) << 6) | (b[2] & 0x3F);
    else if ((b[0] & 0xF8) == 0xF0 && lit->u.lit.len == 4) cp = ((uint32_t)(b[0] & 0x07) << 18) | ((uint32_t)(b[1] & 0x3F) << 12) | ((uint32_t)(b[2] & 0x3F) << 6) | (b[3] & 0x3F);
    else return lit;
    const uint32_t f = agre_fold_cp(cp);
    uint64_t bm[4] = { 0 };
    agre_cpsetb_t cps = { 0 };
    bool partner = f != cp;
    for (size_t i = 0; i < AGRE_FOLD_N; i++)
        if (agre_fold_tab[i].fold == f && agre_fold_tab[i].cp != cp) {
            partner = true;
            if (agre_fold_tab[i].cp < 0x80) bm_set_ci(bm, (uint8_t)agre_fold_tab[i].cp, true);
            else cls_cp_add(q, &cps, agre_fold_tab[i].cp, agre_fold_tab[i].cp);
        }
    ire_node_t *r = lit;
    if (partner) {
        cls_cp_add(q, &cps, cp, cp);
        if (f < 0x80) bm_set_ci(bm, (uint8_t)f, true);
        else if (f != cp) cls_cp_add(q, &cps, f, f);
        ire_free(lit);
        r = ire_uniclass(bm, &cps);
    }
    const int mi = agre_mfold_idx(cp);
    return mi < 0 ? r : ire_alt2(r, mfold_seq(q, (size_t)mi));
}

/* A /i multibyte character: the class of it and its fold partner (agre_mbctype.h), else its exact bytes (the
 * byte compare folds ASCII, and a Shift_JIS second byte may be an ASCII letter). */
static ire_node_t *mb_ci_char_node(re_parser_t *q, ire_node_t *const lit)
{
    if (!lit->u.lit.ci) return lit;
    lit->u.lit.ci = false;
    uint32_t code;
    if (agre_sch_next(q->sch, (const uint8_t *)lit->u.lit.bytes, lit->u.lit.len, &code) != (int)lit->u.lit.len) return lit;
    agre_cpsetb_t cps = { 0 };
    cls_cp_add(q, &cps, code, code);
    mb_ci_close(q, &cps);
    if (cps.n == 1 && cps.r[0].lo == cps.r[0].hi) { agre_cpsetb_free(&cps); return lit; }
    const uint64_t bm[4] = { 0 };
    ire_free(lit);
    return ire_uniclass(bm, &cps);
}

static ire_node_t *parse_class(re_parser_t *q) {
    /* '[' already consumed */
    ire_node_t *n = ire_new(IRE_CLASS);
    bool negate = false;
    if (re_peek(q) == '^') { negate = true; q->p++; }
    /* Codepoint members only exist in UTF-8 mode; in ASCII/binary mode the
     * class stays byte-level and `\u{80+}` / `\p{}` are parse errors. */
    agre_cpsetb_t cps = { 0 };
    const bool utf8 = q->encoding == AGRE_ENC_UTF8;
    const bool chars = q_chars(q);
    q->cls_and = false;
    parse_class_body(q, n->u.cls.bm, chars ? &cps : NULL);
    if (q->case_insensitive && !q->cls_and) bm_ascii_ci_close(n->u.cls.bm);   /* [[:upper:]]/i takes a-z too */
    if (utf8 && q->case_insensitive) cls_ci_close(q, n->u.cls.bm, &cps);
    if (q_mb(q) && q->case_insensitive && !q->cls_and) mb_ci_close(q, &cps);
    size_t mf[AGRE_MFOLD_N], nmf = 0;            /* members with a full fold to several codepoints: [ß] ~ "ss" */
    if (utf8 && q->case_insensitive && !negate && cps.n > 0)
        for (size_t i = 0; i < AGRE_MFOLD_N; i++) {
            if (!cls_has_cp(n->u.cls.bm, &cps, agre_mfold_tab[i].cp)) continue;
            bool dup = false;
            for (size_t j = 0; j < nmf && !dup; j++) dup = agre_mfold_same(mf[j], i);
            if (!dup) mf[nmf++] = i;
        }
    if (negate) cls_negate(q, n->u.cls.bm, chars ? &cps : NULL);
    if (q_mb(q) && (n->u.cls.bm[2] | n->u.cls.bm[3]))   /* a byte >= 0x80 (`\x82`) as a member */
        re_unsupported(q, "a byte escape >= 0x80 in a class of a multibyte encoding");
    ire_node_t *r = n;
    if (cps.n > 0) {
        r = ire_uniclass(n->u.cls.bm, &cps);
        ire_free(n);
    } else {
        agre_cpsetb_free(&cps);
    }
    for (size_t j = 0; j < nmf; j++) r = ire_alt2(r, mfold_seq(q, mf[j]));
    return r;
}

static ire_node_t *parse_quantifier_target(re_parser_t *q);
static ire_node_t *parse_concat(re_parser_t *q);

/* Encode one codepoint as UTF-8 (RFC 3629); returns the byte count (1..4).
 * Callers have already rejected cp >= 0x110000. */
static uint32_t re_utf8_encode(uint32_t cp, uint8_t *out)
{
    if (cp < 0x80)    { out[0] = (uint8_t)cp; return 1; }
    if (cp < 0x800)   { out[0] = (uint8_t)(0xC0 | (cp >> 6));  out[1] = (uint8_t)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { out[0] = (uint8_t)(0xE0 | (cp >> 12)); out[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
                        out[2] = (uint8_t)(0x80 | (cp & 0x3F)); return 3; }
    out[0] = (uint8_t)(0xF0 | (cp >> 18)); out[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (uint8_t)(0x80 | (cp & 0x3F));
    return 4;
}

/* Append (name, idx) to the parser's names table.  `name` is duped. */
static void
re_register_name(re_parser_t *q, const uint8_t *name_start, size_t name_len, int idx)
{
    if (q->n_names == q->cap_names) {
        const int new_cap = q->cap_names ? q->cap_names * 2 : 4;
        q->names    = (char **)realloc(q->names,    sizeof(char *) * (size_t)new_cap);
        q->name_idx = (int   *)realloc(q->name_idx, sizeof(int)    * (size_t)new_cap);
        q->name_len = (size_t *)realloc(q->name_len, sizeof(size_t) * (size_t)new_cap);
        q->cap_names = new_cap;
    }
    char *const dup = (char *)malloc(name_len + 1);
    memcpy(dup, name_start, name_len);
    dup[name_len] = '\0';
    q->names[q->n_names]    = dup;
    q->name_idx[q->n_names] = idx;
    q->name_len[q->n_names] = name_len;
    q->n_names++;
}

/* --- delimited group references: \k<…>, \g<…>, (?(…)…) ------------- */

/* Which construct a reference body came from.  They differ in how a
 * `+`/`-` inside the body is read: `\g<…>` has no nesting levels, so
 * `\g<a-1>` is the plain name "a-1", while `\k<a-1>` is name "a" at
 * level -1. */
typedef enum { REF_BACKREF, REF_CALL, REF_COND } ref_kind_t;

static bool
ref_all_digits(const uint8_t *restrict s, const uint8_t *restrict e)
{
    if (s >= e) return false;
    for (const uint8_t *p = s; p < e; p++) if (*p < '0' || *p > '9') return false;
    return true;
}

/* Saturating, so a silly `\k<99999999999>` can't wrap into a valid index. */
static int
ref_decimal(const uint8_t *restrict s, const uint8_t *restrict e)
{
    int v = 0;
    for (const uint8_t *p = s; p < e; p++) {
        if (v > 1000000) return v;
        v = v * 10 + (*p - '0');
    }
    return v;
}

/* Onigmo fetch_name on `-` + non-number: the name in the message runs to the first closer / ')' after the
 * offending char, or to the pattern's end when that closer is the last byte. */
static void
re_error_dash_name(re_parser_t *q, const uint8_t *const s, const uint8_t *const e)
{
    const uint8_t closer = (e < q->end && *e == '\'') ? '\'' : '>';
    const uint8_t *o = s + 1;
    while (o < e && *o >= '0' && *o <= '9') o++;   /* offender: first non-digit, or the closer */
    const uint8_t oc = o < q->end ? *o : closer;
    const bool word = (oc >= '0' && oc <= '9') || (oc >= 'a' && oc <= 'z') || (oc >= 'A' && oc <= 'Z') || oc == '_' || oc >= 0x80;
    const uint8_t *t = o + 1;
    while (t < q->end && *t != closer && *t != ')') t++;
    const uint8_t *const ne = (t + 1 >= q->end) ? q->end : t;
    re_error_nm(q, (word || o == e) ? "invalid group name <" : "invalid char in group name <", s, ne, ">");
}

static bool ire_has_capture(const ire_node_t *n);

/* Look-behind body length in characters for Onigmo's check: >= 0 fixed, -1 varies, -2 unknown (accepted). */
static int
ire_lb_len(const ire_node_t *const n)
{
    if (!n) return 0;
    switch (n->kind) {
    case IRE_LIT: {
        int c = 0;
        for (uint32_t i = 0; i < n->u.lit.len; i++) if (((uint8_t)n->u.lit.bytes[i] & 0xC0) != 0x80) c++;
        return c;
    }
    case IRE_CLASS: case IRE_UNICLASS: case IRE_DOT: return 1;
    case IRE_GRAPHEME: case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD: return -1;   /* look-ahead is not allowed in look-behind */
    case IRE_BACKREF: case IRE_SUBROUTINE: case IRE_ABSENCE: return -2;
    case IRE_GROUP: return ire_lb_len(n->u.group.body);
    case IRE_NCGROUP: case IRE_ATOMIC: return ire_lb_len(n->u.nc.body);
    case IRE_REP: {
        if (n->u.rep.min != n->u.rep.max || n->u.rep.min < 0) return -1;
        const int per = ire_lb_len(n->u.rep.body);
        return per < 0 ? per : per * n->u.rep.min;
    }
    case IRE_CONCAT: {
        int sum = 0; bool unk = false;
        for (size_t i = 0; i < n->u.cat.n; i++) {
            const int sub = ire_lb_len(n->u.cat.xs[i]);
            if (sub == -1) return -1;
            if (sub == -2) unk = true; else sum += sub;
        }
        return unk ? -2 : sum;
    }
    case IRE_ALT: case IRE_CONDITIONAL: {
        const ire_node_t *const a = n->kind == IRE_ALT ? n->u.alt.l : n->u.cond.yes;
        const ire_node_t *const b = n->kind == IRE_ALT ? n->u.alt.r : n->u.cond.no;
        const int l = ire_lb_len(a), r = ire_lb_len(b);
        if (l == -1 || r == -1) return -1;
        if (l == -2 || r == -2) return -2;
        return l == r ? l : -1;
    }
    default: return 0;   /* anchors, look-around, \K, \G */
    }
}

/* Onigmo: each top-level alternative of a look-behind must have a fixed length; captures are not allowed in (?<!…). */
static void
re_check_lookbehind(re_parser_t *const q, const ire_node_t *const body, const bool neg)
{
    if (neg && ire_has_capture(body)) { re_error(q, "invalid pattern in look-behind"); return; }
    const ire_node_t *n = body;
    while (n && (n->kind == IRE_NCGROUP || (n->kind == IRE_CONCAT && n->u.cat.n == 1))) n = n->kind == IRE_NCGROUP ? n->u.nc.body : n->u.cat.xs[0];
    if (n && n->kind == IRE_ALT) { re_check_lookbehind(q, n->u.alt.l, false); re_check_lookbehind(q, n->u.alt.r, false); return; }
    if (ire_lb_len(n) == -1) re_error(q, "invalid pattern in look-behind");
}

/* a named group opens later in the pattern (rough scan; only used to pick an error message) */
static bool
re_named_group_ahead(const re_parser_t *const q)
{
    for (const uint8_t *p = q->p; p + 3 < q->end; p++)
        if (p[0] == '(' && p[1] == '?' && ((p[2] == '<' && p[3] != '=' && p[3] != '!') || p[2] == '\''))
            return true;
    return false;
}

/* Onigmo's fetch_name error for `\k<..>` / `(?(..)`: the name runs through the closer when that is the pattern's last byte. */
static void
re_error_name_closer(re_parser_t *q, const uint8_t *const s, const uint8_t *const e)
{
    re_error_nm(q, "invalid group name <", s, (e + 1 >= q->end) ? q->end : e, ">");
}

/* Resolve a reference body to a group index; -1 (with the parse error
 * set) on failure.  0 is a valid answer only for `\g<0>`. */
static int
re_resolve_ref(re_parser_t *q, const uint8_t *const s, const uint8_t *const e,
               ref_kind_t kind)
{
    if (s >= e) { re_error(q, "group name is empty"); return -1; }

    /* A trailing `+N` / `-N` is a nesting-level specifier, for a number (`\k<1-0>`, `\k<-1+0>`) as for a
     * name, and is not part of the reference (except for `\g`). */
    const uint8_t *ne = e;
    if (kind != REF_CALL) {
        for (const uint8_t *p = s + 1; p < e; p++) {
            if (*p == '+' || *p == '-') { ne = p; break; }
        }
        if (ne != e) {
            if (!ref_all_digits(ne + 1, e)) { re_error_name_closer(q, s, e); return -1; }
            /* a recursion level relative to this one (node_re_backref_lv) */
            q->ref_lv0 = true;
            q->ref_lvl = (*ne == '-' ? -1 : 1) * ref_decimal(ne + 1, e);
        }
    }
    const bool neg = (*s == '-'), rel = (neg || *s == '+');
    if (ref_all_digits(s, ne) || (rel && ref_all_digits(s + 1, ne))) {
        const int n = ref_decimal(rel ? s + 1 : s, ne);
        int idx;
        if (!rel) {
            /* `\g<0>` calls the whole pattern; `\k<0>` / `(?(0)…)` are errors. */
            if (n == 0 && kind == REF_CALL) return 0;
            if (n == 0) { re_error_name_closer(q, s, e); return -1; }
            idx = n;
        } else if (n == 0) {
            if (kind == REF_BACKREF) {   /* \k<-0> is a bad name, \k<+0> an unknown one */
                if (neg) re_error_name_closer(q, s, e); else re_error_nm(q, "undefined name <", s, ne, "> reference");
            } else re_error_nm(q, "invalid group name <", neg ? s : s + 1, ne, ">");   /* \g<+0> \g<-0> */
            return -1;
        } else if (neg) {
            idx = q->n_groups + 1 - n;   /* relative to the groups opened so far */
        } else if (kind == REF_BACKREF) {
            re_error(q, "forward relative backreference"); return -1;
        } else {
            idx = q->n_groups + n;
        }
        if (idx < 1) { re_error(q, "invalid backref number/name"); return -1; }
        q->used_num_ref = true;
        if (idx > q->max_num_ref) q->max_num_ref = idx;
        if (kind == REF_CALL && idx > q->max_call_ref) { q->max_call_ref = idx; q->call_raw = n; }
        return idx;
    }

    /* name reference.  A sign before a name: `\g<+x>` drops it ("undefined group <x>"), `-x` is an invalid name */
    const uint8_t *ns = s;
    bool call_plus = false;
    if (*s == '-') { re_error_dash_name(q, s, ne); return -1; }
    if (*s == '+' && kind == REF_CALL) {
        if (s + 1 >= ne) { re_error(q, "group name is empty"); return -1; }
        /* `+` starts a relative number, never a name: with named groups a numbered call is an error (Onigmo) */
        if (q->n_names > 0) { re_error(q, "numbered backref/call is not allowed. (use name)"); return -1; }
        ns = s + 1; call_plus = true;
    }
    const size_t nl = (size_t)(ne - ns);
    for (int i = 0; i < q->n_names; i++) {
        if (q->name_len[i] == nl && memcmp(q->names[i], ns, nl) == 0) return q->name_idx[i];
    }
    if (kind == REF_CALL && !call_plus && *ns >= '0' && *ns <= '9') {   /* digit-led but not all digits */
        re_error_nm(q, "invalid group name <", ns, ne, q->n_names > 0 ? ">>" : ">");   /* Onigmo doubles the ">" when a name came before */
        return -1;
    }
    if (call_plus && re_named_group_ahead(q)) { re_error(q, "numbered backref/call is not allowed. (use name)"); return -1; }
    if (kind == REF_CALL && !call_plus) return -2;   /* a later group may define it (Onigmo resolves names after the parse) */
    re_error_nm(q, call_plus ? "undefined group <" : "undefined name <", ns, ne, "> reference");
    return -1;
}

/* Read `<…>` or `'…'` after `\k` / `\g`, leaving q->p past the closer.
 * Returns false (without consuming) when no delimiter is there. */
static bool
re_take_ref_body(re_parser_t *q, const uint8_t **out_s, const uint8_t **out_e)
{
    if (q->p >= q->end || (*q->p != '<' && *q->p != '\'')) return false;
    const uint8_t close = (*q->p == '<') ? '>' : '\'';
    q->p++;
    *out_s = q->p;
    while (q->p < q->end && *q->p != close) q->p++;
    if (q->p >= q->end) {   /* Onigmo names what it read: empty, a bad char, or the whole tail */
        const uint8_t *g = *out_s;
        if (g >= q->p) { re_error(q, "group name is empty"); return false; }
        const uint8_t *sg = g + 1;
        while (sg < q->p && *sg != '+' && *sg != '-') sg++;
        if (sg < q->p) re_error_nm(q, "invalid char in group name <", g, sg, ">");
        else re_error_nm(q, "invalid group name <", g, q->p, ">");
        return false;
    }
    *out_e = q->p;
    q->p++;
    return true;
}

static ire_node_t *
ire_lit_byte(const re_parser_t *q, uint8_t b)
{
    ire_node_t *const n = ire_new(IRE_LIT);
    n->u.lit.bytes = (char *)malloc(1);
    n->u.lit.bytes[0] = (char)b;
    n->u.lit.len = 1;
    n->u.lit.ci = q->case_insensitive;
    return n;
}

/* `\0…` is always octal.  `\1`…`\9` is a back-reference (forward ones
 * included — validated once the group count is final).  `\10` and up
 * only back-reference a group that is already open; otherwise Ruby
 * re-reads the run as an octal escape, and any digits the octal escape
 * doesn't take are left for the caller to parse as literals. */
static ire_node_t *
parse_num_escape(re_parser_t *q, int first)
{
    const uint8_t *const ds = q->p - 1;   /* the first digit */
    if (first != '0') {
        const uint8_t *p = q->p;
        int n = first - '0';
        while (p < q->end && *p >= '0' && *p <= '9') {
            if (n > 1000000) break;
            n = n * 10 + (*p++ - '0');
        }
        if (p == q->p || n <= q->n_groups) {
            q->p = p;
            q->used_num_ref = true;
            if (n > q->max_num_ref) q->max_num_ref = n;
            ire_node_t *const bn = ire_new(IRE_BACKREF);
            bn->u.backref.idx = n;
            q->n_backrefs++;
            return bn;
        }
    }
    int b = 0, ndig = 0;
    while (ndig < 3 && ds + ndig < q->end && ds[ndig] >= '0' && ds[ndig] <= '7') {
        b = b * 8 + (ds[ndig] - '0');
        ndig++;
    }
    if (ndig == 0) { q->p = ds + 1; return ire_lit_byte(q, *ds); }  /* leading 8 or 9 */
    q->p = ds + ndig;
    return ire_lit_byte(q, (uint8_t)b);
}

/* Register a parsed IRE_GROUP for later \g<…> resolution. */
static void
re_register_group(re_parser_t *q, int idx, struct ire_node *g)
{
    if (idx >= q->cap_groups) {
        const int new_cap = idx + 8;
        q->groups_by_idx = (struct ire_node **)realloc(q->groups_by_idx,
                            sizeof(struct ire_node *) * (size_t)new_cap);
        for (int i = q->cap_groups; i < new_cap; i++) q->groups_by_idx[i] = NULL;
        q->cap_groups = new_cap;
    }
    q->groups_by_idx[idx] = g;
}

/* Parse {min,max} or {n} after we've already consumed '{'.  `out_comma` (may
 * be NULL) reports whether the form had a `,` — a trailing `?` is a lazy
 * marker only then, so `a{2}?` is `(a{2})?` while `a{2,2}?` is lazy. */
static bool parse_braces(re_parser_t *q, int32_t *out_min, int32_t *out_max, bool *out_comma) {
    int32_t mn = 0, mx = 0;
    bool have_mn = false, have_mx = false, comma = false;

    #define ASTROGRE_MAX_REPEAT 100000                /* Onigmo's ONIG_MAX_REPEAT_NUM */
    while (q->p < q->end && isdigit(*q->p)) { if (mn <= ASTROGRE_MAX_REPEAT) mn = mn * 10 + (*q->p - '0'); q->p++; have_mn = true; }
    if (q->p < q->end && *q->p == ',') {
        q->p++; comma = true;
        while (q->p < q->end && isdigit(*q->p)) { if (mx <= ASTROGRE_MAX_REPEAT) mx = mx * 10 + (*q->p - '0'); q->p++; have_mx = true; }
    } else {
        mx = mn; have_mx = have_mn;   /* `{n}`; `{}` names no bound */
    }
    /* `{}` / `{,}` name no bound at all, so Ruby reads them as literal text. */
    if (!have_mn && !have_mx) return false;
    if (q->p >= q->end || *q->p != '}') return false;
    q->p++;
    if (mn > ASTROGRE_MAX_REPEAT || (have_mx && mx > ASTROGRE_MAX_REPEAT)) re_error(q, "too big number for repeat range");
    if (comma && have_mn && have_mx && mx < mn) re_error(q, "upper is smaller than lower in repeat range");   /* Onigmo */

    *out_min = mn;
    *out_max = have_mx ? mx : -1;
    if (out_comma) *out_comma = comma;
    return true;
}

/* Parse a single atom (without quantifier).  Returns NULL only on error. */
static ire_node_t *parse_atom(re_parser_t *q) {
    re_skip_ws(q);
    int c = re_peek(q);
    if (c < 0) return ire_new(IRE_EMPTY);

    /* A `{` here has no atom to repeat.  Only a *well-formed* `{m,n}` is
     * an error; anything else (`/{/`, `/{a}/`, `/P{L}/`) is a literal
     * brace and drops through to the default case.  Ruby agrees. */
    if (c == '{') {
        const uint8_t *const save = q->p;
        int32_t mn, mx;
        q->p++;
        const bool is_quantifier = parse_braces(q, &mn, &mx, NULL);
        q->p = save;
        if (is_quantifier) {
            re_error(q, "target of repeat operator is not specified");
            return NULL;
        }
    }

    switch (c) {
    case '(': {
        q->p++;
        bool capture = true;
        bool lookahead = false, neg_lookahead = false;
        bool lookbehind = false, neg_lookbehind = false;
        bool atomic = false;
        bool nc = false, optgrp = false;
        int saved_ci = q->case_insensitive, saved_ml = q->multiline, saved_x = q->extended;
        const int saved_cc = q->cc_mode;
        bool saved_flags = false;
        const uint8_t *pending_name_start = NULL;
        const uint8_t *pending_name_end   = NULL;

        if (q->p < q->end && *q->p == '?') {
            q->p++;
            if (q->p < q->end && *q->p == '#') {
                /* (?#…) inline comment — read up to the matching ')'.
                 * Onigmo allows arbitrary bytes inside (including ')'
                 * if escaped with backslash); the simple form matches
                 * the docs and what most regexes use. */
                q->p++;
                while (q->p < q->end && *q->p != ')') {
                    if (*q->p == '\\' && q->p + 1 < q->end) q->p++;
                    q->p += re_char_len(q);
                }
                if (q->p >= q->end) { re_error(q, "end pattern in group"); return NULL; }   /* no ')' (Onigmo) */
                q->p++;  /* consume ')' */
                return ire_new(IRE_EMPTY);
            } else if (q->p < q->end && *q->p == ':') {
                q->p++; capture = false; nc = true;
            } else if (q->p < q->end && *q->p == '=') {
                q->p++; capture = false; lookahead = true;
            } else if (q->p < q->end && *q->p == '!') {
                q->p++; capture = false; neg_lookahead = true;
            } else if (q->p < q->end && *q->p == '>') {
                q->p++; capture = false; atomic = true;
            } else if (q->p < q->end && *q->p == '~' && q_mb(q)) {
                re_unsupported(q, "(?~) in a multibyte encoding"); return NULL;
            } else if (q->p < q->end && *q->p == '~') {
                /* (?~BODY) — Onigmo absence operator.  Greedy match
                 * of input bytes such that BODY does not match
                 * starting anywhere inside the matched range.  We
                 * implement the simpler `(?:(?!BODY).)*` variant —
                 * see node_re_absence for the exact semantics. */
                q->p++;
                ire_node_t *body_inner = parse_alt(q);
                if (re_get(q) != ')') re_error(q, "expected ) closing (?~");
                ire_node_t *abs_node = ire_new(IRE_ABSENCE);
                abs_node->u.nc.body = body_inner;
                return abs_node;
            } else if (q->p < q->end && *q->p == '(') {
                /* (?(N)YES|NO) / (?(<name>)…) / (?('name')…) — conditional.
                 * Undelimited bodies are digits only; anything else needs
                 * <> or '' around it. */
                q->p++;
                int cond_idx;
                if (q->p < q->end && isdigit(*q->p)) {
                    const uint8_t *const ds = q->p;
                    while (q->p < q->end && isdigit(*q->p)) q->p++;
                    cond_idx = re_resolve_ref(q, ds, q->p, REF_COND);
                } else if (q->p < q->end && (*q->p == '<' || *q->p == '\'')) {
                    const uint8_t *ns, *nend;
                    if (!re_take_ref_body(q, &ns, &nend)) return NULL;
                    cond_idx = re_resolve_ref(q, ns, nend, REF_COND);
                } else {
                    re_error(q, "invalid conditional pattern");
                    return NULL;
                }
                if (cond_idx < 0) return NULL;
                if (q->p >= q->end || *q->p != ')') { re_error(q, "expected ) in (?(...))"); return NULL; }
                q->p++;
                ire_node_t *yes_branch = parse_concat(q);
                ire_node_t *no_branch = NULL;
                if (q->p < q->end && *q->p == '|') {
                    q->p++;
                    no_branch = parse_concat(q);
                } else {
                    no_branch = ire_new(IRE_EMPTY);
                }
                if (q->p < q->end && *q->p == '|') { re_error(q, "invalid conditional pattern"); return NULL; }   /* a third branch */
                if (q->p >= q->end || *q->p != ')') { re_error(q, "expected ) closing conditional"); return NULL; }
                q->p++;
                ire_node_t *cnode = ire_new(IRE_CONDITIONAL);
                cnode->u.cond.idx = cond_idx;
                cnode->u.cond.yes = yes_branch;
                cnode->u.cond.no  = no_branch;
                return cnode;
            } else if (q->p < q->end && (*q->p == '<' || *q->p == '\'')) {
                /* (?<name>…) / (?'name'…) named capture,
                 * (?<=…) / (?<!…) lookbehind. */
                const bool angle = (*q->p == '<');
                q->p++;
                if (angle && q_mb(q) && q->p < q->end && (*q->p == '=' || *q->p == '!')) {
                    re_unsupported(q, "look-behind in a multibyte encoding"); return NULL;
                } else if (angle && q->p < q->end && *q->p == '=') {
                    q->p++; capture = false; lookbehind = true;
                } else if (angle && q->p < q->end && *q->p == '!') {
                    q->p++; capture = false; neg_lookbehind = true;
                } else {
                    const uint8_t close = angle ? '>' : '\'';
                    pending_name_start = q->p;
                    while (q->p < q->end && *q->p != close) q->p++;
                    pending_name_end = q->p;
                    if (q->p >= q->end) {   /* no closer: nothing at all, or a name that never ends */
                        if (pending_name_end == pending_name_start) re_error(q, "end pattern with unmatched parenthesis");
                        else re_error_nm(q, "invalid group name <", pending_name_start, pending_name_end, ">");
                        return NULL;
                    }
                    q->p++;
                    if (pending_name_end == pending_name_start) {
                        re_error(q, "group name is empty"); return NULL;
                    }
                    /* A leading digit or `-` would collide with numeric and
                     * relative references. */
                    if (isdigit(*pending_name_start) || *pending_name_start == '-') {
                        re_error_nm(q, "invalid group name <", pending_name_start, pending_name_end, ">"); return NULL;
                    }
                    capture = true;
                }
            } else {
                /* (?ixm-ixm:...) or (?ixm) inline flag setting */
                saved_flags = true;
                bool turning_off = false;
                while (q->p < q->end && *q->p != ':' && *q->p != ')') {
                    char fc = *q->p++;
                    if (fc == '-') turning_off = true;
                    else if (fc == 'i') {
                        q->case_insensitive = !turning_off;
                        if (q->case_insensitive && q_mb_bare(q)) { re_unsupported(q, "/i in a multibyte encoding"); return NULL; }
                    }
                    else if (fc == 'm') q->multiline = !turning_off;
                    else if (fc == 'x') q->extended = !turning_off;
                    /* a/d/u select one mode; they have no "off" form. */
                    else if (fc == 'a') q->cc_mode = AGRE_CC_ASCII;
                    else if (fc == 'd') q->cc_mode = AGRE_CC_DEFAULT;
                    else if (fc == 'u') q->cc_mode = AGRE_CC_UNICODE;
                    else { re_error(q, "undefined group option"); return NULL; }
                }
                if (q->p >= q->end) { re_error(q, "end pattern in group"); return NULL; }
                if (q->p < q->end && *q->p == ':') {
                    q->p++;
                    capture = false; nc = true; optgrp = true;
                } else if (q->p < q->end && *q->p == ')') {
                    q->p++;
                    /* flag-only group: empty match.  Flags persist. */
                    saved_flags = false;  /* leave updated */
                    return ire_new(IRE_EMPTY);
                } else {
                    re_error(q, "bad (? group");
                    return NULL;
                }
            }
        }

        int idx = 0;
        if (capture) {
            if (q->n_groups + 1 >= ASTROGRE_MAX_GROUPS) { re_error(q, "too many capture groups are specified"); return NULL; }
            idx = ++q->n_groups;
            if (pending_name_start) {
                re_register_name(q, pending_name_start,
                                 (size_t)(pending_name_end - pending_name_start), idx);
            }
        }
        const bool lb = lookbehind || neg_lookbehind;
        q->in_lookbehind += lb;
        ire_node_t *body = parse_alt(q);
        q->in_lookbehind -= lb;
        if (lb && q->ruby_strict && !q->error) re_check_lookbehind(q, body, neg_lookbehind);
        if (re_get(q) != ')') re_error(q, "end pattern with unmatched parenthesis");

        (void)saved_flags;                /* every group restores: a bare (?-x) inside it ends at its ')' */
        {
            q->case_insensitive = saved_ci;
            q->multiline = saved_ml;
            q->extended = saved_x;
            q->cc_mode = saved_cc;
        }

        if (capture) {
            ire_node_t *g = ire_new(IRE_GROUP);
            g->u.group.idx = idx;
            g->u.group.body = body;
            re_register_group(q, idx, g);
            return g;
        } else if (lookahead) {
            ire_node_t *g = ire_new(IRE_LOOKAHEAD);
            g->u.nc.body = body;
            return g;
        } else if (neg_lookahead) {
            ire_node_t *g = ire_new(IRE_NEG_LOOKAHEAD);
            g->u.nc.body = body;
            return g;
        } else if (lookbehind) {
            ire_node_t *g = ire_new(IRE_LOOKBEHIND);
            g->u.nc.body = body;
            return g;
        } else if (neg_lookbehind) {
            ire_node_t *g = ire_new(IRE_NEG_LOOKBEHIND);
            g->u.nc.body = body;
            return g;
        } else if (atomic) {
            ire_node_t *g = ire_new(IRE_ATOMIC);
            g->u.nc.body = body;
            return g;
        } else if (nc) {
            ire_node_t *g = ire_new(IRE_NCGROUP);
            g->u.nc.body = body;
            g->u.nc.opt = optgrp;
            return g;
        }
        return body;
    }
    case '[': q->p++; return parse_class(q);
    case '.': {
        q->p++;
        ire_node_t *const n = ire_new(IRE_DOT);
        n->u.dot.ml = q->multiline;
        return n;
    }
    case '^': q->p++; return ire_new(IRE_BOL);
    case '$': q->p++; return ire_new(IRE_EOL);
    case '\\': {
        q->p++;
        int e = re_get(q);
        if (e < 0) { re_error(q, "too short escape sequence"); return NULL; }   /* trailing backslash */
        switch (e) {
        case 'A': return ire_new(IRE_BOS);
        case 'z': return ire_new(IRE_EOS);
        case 'Z': return ire_new(IRE_EOS_NL);
        case 'b': case 'B':
            if (q_mb_bare(q) || (q_mb(q) && q->cc_mode == AGRE_CC_ASCII)) { re_unsupported(q, "\\b in a multibyte encoding"); return NULL; }
            return ire_new(e == 'b' ? IRE_WB : IRE_NWB);
        case 'K': return ire_new(IRE_KEEP);
        case 'G': return ire_new(IRE_LAST_MATCH);
        case 'd': case 'D': case 'w': case 'W': case 's': case 'S':
        case 'h': case 'H': {
            if (q_mb_bare(q) && (e == 'w' || e == 'W')) { re_unsupported(q, "\\w in a multibyte encoding"); return NULL; }
            ire_node_t *n = ire_new(IRE_CLASS);
            bm_add_special(n->u.cls.bm, e);
            /* (?u) widens \d \w \s to their Unicode properties; \h (hex) is
             * ASCII in Ruby whatever the mode. */
            const char *const prop = uni_shorthand_prop(q, e);
            agre_cpsetb_t cps = { 0 };
            if (prop == NULL) {
                if (!q_chars(q) || !isupper(e)) return n;
                n->u.cls.bm[2] = n->u.cls.bm[3] = 0;
                cls_cp_add(q, &cps, 0x80, q_cp_max(q));
            } else {
                posix_class_unicode(q, prop, strlen(prop), isupper(e) != 0, &cps);
            }
            if (cps.n == 0) { agre_cpsetb_free(&cps); return n; }
            ire_node_t *const u = ire_uniclass(n->u.cls.bm, &cps);
            ire_free(n);
            return u;
        }
        case 'X':
            if (q_mb(q)) { re_unsupported(q, "\\X in a multibyte encoding"); return NULL; }
            return ire_new(IRE_GRAPHEME);
        case 'p': case 'P': {
            /* `\p` with no `{name}` is not a property at all — CRuby warns
             * ("invalid Unicode Property") and matches the letter itself. */
            if (re_peek(q) != '{') {
                ire_node_t *n = ire_new(IRE_LIT);
                n->u.lit.bytes = (char *)malloc(1);
                n->u.lit.bytes[0] = (char)e;
                n->u.lit.len = 1;
                n->u.lit.ci = q->case_insensitive;
                return n;
            }
            if (q_mb_bare(q)) { re_unsupported(q, "\\p{} in a multibyte encoding"); return NULL; }
            uint64_t bm[4] = {0};
            agre_cpsetb_t cps = { 0 };
            if (!parse_prop_ref(q, e == 'P', bm, &cps, true)) { agre_cpsetb_free(&cps); return NULL; }
            /* A property with no member past U+007F (`\p{ASCII}`) is just a
             * byte class; anything else needs the codepoint matcher. */
            if (cps.n == 0) {
                ire_node_t *n = ire_new(IRE_CLASS);
                n->u.cls.bm[0] = bm[0];
                n->u.cls.bm[1] = bm[1];
                n->u.cls.bm[2] = bm[2];
                n->u.cls.bm[3] = bm[3];
                return n;
            }
            return ire_uniclass(bm, &cps);
        }
        case 'R': {
            /* Generic newline: `\r\n | [\n\v\f\r]`.  ASCII subset only. */
            ire_node_t *crlf = ire_new(IRE_LIT);
            crlf->u.lit.bytes = (char *)malloc(2);
            crlf->u.lit.bytes[0] = '\r';
            crlf->u.lit.bytes[1] = '\n';
            crlf->u.lit.len = 2;
            crlf->u.lit.ci = false;
            ire_node_t *cls = ire_new(IRE_CLASS);
            bm_set(cls->u.cls.bm, '\n'); bm_set(cls->u.cls.bm, '\v');
            bm_set(cls->u.cls.bm, '\f'); bm_set(cls->u.cls.bm, '\r');
            ire_node_t *alt = ire_new(IRE_ALT);
            alt->u.alt.l = crlf;
            alt->u.alt.r = cls;
            if (q->encoding == AGRE_ENC_UTF8) {       /* and U+0085 / U+2028 / U+2029, as Onigmo's */
                static const char *const nl[3] = { "\xC2\x85", "\xE2\x80\xA8", "\xE2\x80\xA9" };
                for (int k = 2; k >= 0; k--) {
                    ire_node_t *const lit = ire_new(IRE_LIT);
                    const size_t n = strlen(nl[k]);
                    lit->u.lit.bytes = (char *)malloc(n);
                    memcpy(lit->u.lit.bytes, nl[k], n);
                    lit->u.lit.len = (uint32_t)n;
                    lit->u.lit.ci = false;
                    ire_node_t *const a2 = ire_new(IRE_ALT);
                    a2->u.alt.l = alt; a2->u.alt.r = lit;
                    alt = a2;
                }
            }
            return alt;
        }
        case 'g': case 'k': {
            /* \g<…> / \g'…' subroutine call, \k<…> / \k'…' backref.
             * Without a delimiter Ruby reads the letter literally. */
            const ref_kind_t kind = (e == 'g') ? REF_CALL : REF_BACKREF;
            const uint8_t *ns, *nend;
            if (!re_take_ref_body(q, &ns, &nend)) {
                if (q->error) return NULL;
                return ire_lit_byte(q, (uint8_t)e);
            }
            q->ref_lv0 = false;
            int idx = re_resolve_ref(q, ns, nend, kind);
            const bool fwd = idx == -2;
            if (fwd) idx = -1;
            if (idx < 0 && !fwd) return NULL;
            ire_node_t *n = ire_new(kind == REF_CALL ? IRE_SUBROUTINE : IRE_BACKREF);
            /* a call by name is checked once the names are final: later groups may define it, or define it twice */
            if (fwd || (kind == REF_CALL && ns < nend && !ref_all_digits(ns, nend) && *ns != '+' && *ns != '-')) {
                if (q->n_fwd == q->cap_fwd) {
                    q->cap_fwd = q->cap_fwd ? q->cap_fwd * 2 : 4;
                    q->fwd_node = (struct ire_node **)realloc(q->fwd_node, (size_t)q->cap_fwd * sizeof *q->fwd_node);
                    q->fwd_name = (const uint8_t **)realloc(q->fwd_name, (size_t)q->cap_fwd * sizeof *q->fwd_name);
                    q->fwd_len = (size_t *)realloc(q->fwd_len, (size_t)q->cap_fwd * sizeof *q->fwd_len);
                }
                q->fwd_node[q->n_fwd] = n; q->fwd_name[q->n_fwd] = ns; q->fwd_len[q->n_fwd] = (size_t)(nend - ns); q->n_fwd++;
            }
            if (kind == REF_CALL) { n->u.sub.idx = idx; q->n_subcalls++; }
            else                { n->u.backref.idx = idx; n->u.backref.lv0 = q->ref_lv0; n->u.backref.lvl = q->ref_lvl; q->n_backrefs++; q->n_lv0_refs += q->ref_lv0; }
            if (kind == REF_BACKREF && !q->ref_lv0 && !ref_all_digits(ns, nend)) {
                /* a name several groups share: any of them, the last first (Onigmo's multiplex backref) */
                const size_t nl = (size_t)(nend - ns);
                for (int i = 0; i < q->n_names; i++) {
                    if (q->name_idx[i] == idx || q->name_len[i] != nl || memcmp(q->names[i], ns, nl) != 0) continue;
                    ire_node_t *const b = ire_new(IRE_BACKREF);
                    b->u.backref.idx = q->name_idx[i]; b->u.backref.lv0 = false; b->u.backref.lvl = 0;
                    q->n_backrefs++;
                    ire_node_t *const alt = ire_new(IRE_ALT);
                    alt->u.alt.l = b; alt->u.alt.r = n;   /* names are in definition order: the later one goes first */
                    n = alt;
                }
            }
            return n;
        }
        case '0': case '1': case '2': case '3': case '4':
        case '5': case '6': case '7': case '8': case '9':
            return parse_num_escape(q, e);
        case 'u': {
            if (q_mb(q)) { re_unsupported(q, "\\u in a multibyte encoding"); return NULL; }
            /* \uHHHH or \u{H...} — Unicode codepoint.  Encode as
             * UTF-8 bytes (1-4) and emit as IRE_LIT.  This way the
             * matcher's existing byte-by-byte comparison works on
             * UTF-8 input without any class-side multibyte support. */
            uint32_t cp = 0;
            if (q->p < q->end && *q->p == '{') {
                /* `\u{H...}` takes a SPACE-SEPARATED LIST of codepoints and matches
                 * their concatenation (`/\u{30c6 30b9 30c8}/` is /テスト/). */
                q->p++;
                uint8_t sbuf[256], *seq = sbuf;   /* grows: a long list is one literal */
                uint32_t slen = 0, scap = sizeof sbuf;
                for (;;) {
                    while (q->p < q->end && (*q->p == ' ' || *q->p == '\t')) q->p++;
                    if (q->p < q->end && *q->p == '}') break;
                    int n = 0;
                    cp = 0;
                    while (q->p < q->end && n < 8) {
                        const int c = *q->p;
                        int d;
                        if (c >= '0' && c <= '9') d = c - '0';
                        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                        else break;
                        cp = (cp << 4) | (uint32_t)d;
                        q->p++;
                        n++;
                    }
                    if (n == 0) { if (seq != sbuf) free(seq); re_error(q, "invalid Unicode list"); return NULL; }
                    if (cp >= 0x110000) { if (seq != sbuf) free(seq); re_error(q, "invalid Unicode range"); return NULL; }
                    if (slen + 4 > scap) {
                        uint8_t *const ns = (uint8_t *)malloc((size_t)scap * 2);
                        if (ns == NULL) { if (seq != sbuf) free(seq); re_error(q, "invalid Unicode list"); return NULL; }
                        memcpy(ns, seq, slen);
                        if (seq != sbuf) free(seq);
                        seq = ns; scap *= 2;
                    }
                    slen += re_utf8_encode(cp, seq + slen);
                }
                if (q->p >= q->end || *q->p != '}' || slen == 0) {   /* slen 0: \u{} with no digits */
                    if (seq != sbuf) free(seq);
                    re_error(q, "invalid Unicode list"); return NULL;
                }
                q->p++;
                ire_node_t *ln = ire_new(IRE_LIT);
                ln->u.lit.bytes = (char *)malloc(slen);
                memcpy(ln->u.lit.bytes, seq, slen);
                if (seq != sbuf) free(seq);
                ln->u.lit.len = slen;
                ln->u.lit.ci = q->case_insensitive;
                return ln;
            } else {
                if (q->p + 4 > q->end) { re_error(q, "invalid Unicode escape"); return NULL; }
                for (int n = 0; n < 4; n++) {
                    const int c = q->p[n];
                    int d;
                    if (c >= '0' && c <= '9') d = c - '0';
                    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                    else { re_error(q, "invalid Unicode escape"); return NULL; }
                    cp = (cp << 4) | (uint32_t)d;
                }
                q->p += 4;
            }
            /* Encode `cp` as UTF-8 (RFC 3629). */
            uint8_t bytes[4];
            int len = 0;
            if (cp < 0x80) {
                bytes[0] = (uint8_t)cp; len = 1;
            } else if (cp < 0x800) {
                bytes[0] = (uint8_t)(0xC0 | (cp >> 6));
                bytes[1] = (uint8_t)(0x80 | (cp & 0x3F));
                len = 2;
            } else if (cp < 0x10000) {
                bytes[0] = (uint8_t)(0xE0 | (cp >> 12));
                bytes[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
                bytes[2] = (uint8_t)(0x80 | (cp & 0x3F));
                len = 3;
            } else if (cp < 0x110000) {
                bytes[0] = (uint8_t)(0xF0 | (cp >> 18));
                bytes[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
                bytes[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
                bytes[3] = (uint8_t)(0x80 | (cp & 0x3F));
                len = 4;
            } else {
                re_error(q, "invalid Unicode range");
                return NULL;
            }
            ire_node_t *n = ire_new(IRE_LIT);
            n->u.lit.bytes = (char *)malloc((size_t)len);
            memcpy(n->u.lit.bytes, bytes, (size_t)len);
            n->u.lit.len = (uint32_t)len;
            n->u.lit.ci = q->case_insensitive;
            return ci_char_node(q, n);
        }
        case 'n': case 't': case 'r': case 'f': case 'v':
        case 'a': case 'e':
        case '\\': case '/': case '.': case '^': case '$':
        case '(': case ')': case '[': case ']':
        case '{': case '}': case '|': case '*': case '+':
        case '?': case '-': case ' ':
        case 'c': case 'C':
        case 'x': {
            uint8_t b;
            switch (e) {
            case 'c': case 'C':
                if (!parse_ctrl_escape(q, e == 'C', &b)) return NULL;
                break;
            case 'n': b = '\n'; break;
            case 't': b = '\t'; break;
            case 'r': b = '\r'; break;
            case 'f': b = '\f'; break;
            case 'v': b = '\v'; break;
            case 'a': b = '\a'; break;
            case 'e': b = 0x1b; break;
            case 'x':
                if (!parse_hex_escape(q, &b)) return NULL;
                if (q_mb(q) && b >= 0x80) { re_unsupported(q, "a byte escape >= 0x80 in a multibyte encoding"); return NULL; }
                break;
            default: b = (uint8_t)e; break;
            }
            ire_node_t *n = ire_new(IRE_LIT);
            n->u.lit.bytes = (char *)malloc(1);
            n->u.lit.bytes[0] = (char)b;
            n->u.lit.len = 1;
            n->u.lit.ci = q->case_insensitive;
            return n;
        }
        default: {
            /* Unknown escape — treat as literal char, like Ruby. */
            ire_node_t *n = ire_new(IRE_LIT);
            if (q_mb(q) && e >= 0x80) {   /* an escaped multibyte character: the whole character */
                const int l = agre_sch_len(q->sch, q->p - 1, (size_t)(q->end - q->p + 1));
                if (l <= 0) { free(n); re_error(q, "invalid multibyte character"); return NULL; }
                n->u.lit.bytes = (char *)malloc((size_t)l);
                memcpy(n->u.lit.bytes, q->p - 1, (size_t)l);
                n->u.lit.len = (uint32_t)l;
                n->u.lit.ci = q->case_insensitive;
                q->p += l - 1;
                return mb_ci_char_node(q, n);
            }
            n->u.lit.bytes = (char *)malloc(1);
            n->u.lit.bytes[0] = (char)e;
            n->u.lit.len = 1;
            n->u.lit.ci = q->case_insensitive;
            return n;
        }
        }
    }
    case '|': case ')':
        return ire_new(IRE_EMPTY);
    case '*': case '+': case '?':
        re_error(q, "target of repeat operator is not specified");
        return NULL;
    default: {
        /* Plain literal byte (or first byte of multi-byte UTF-8 sequence) */
        re_get(q);
        ire_node_t *n = ire_new(IRE_LIT);
        size_t cap = 4;
        n->u.lit.bytes = (char *)malloc(cap);
        n->u.lit.bytes[0] = (char)c;
        n->u.lit.len = 1;
        n->u.lit.ci = q->case_insensitive;
        /* For multi-byte UTF-8: gobble continuation bytes too, so they
         * stay together as one literal token (so a quantifier following
         * binds to the whole codepoint, matching Ruby semantics). */
        int adv = 0;
        if (q_mb(q) && c >= 0x80) {
            const int l = agre_sch_len(q->sch, q->p - 1, (size_t)(q->end - q->p + 1));
            if (l <= 0) { free(n->u.lit.bytes); free(n); re_error(q, "invalid multibyte character"); return NULL; }
            n->u.lit.len = 1;
            for (int i = 1; i < l; i++) n->u.lit.bytes[n->u.lit.len++] = (char)*q->p++;   /* cap 4 >= NK_SCHEME_MAX_CHAR_LEN of SJIS / EUC-JP */
            return mb_ci_char_node(q, n);
        }
        if (q->encoding == AGRE_ENC_UTF8) {
            uint8_t b = (uint8_t)c;
            if      (b < 0x80)         adv = 0;
            else if ((b & 0xE0)==0xC0) adv = 1;
            else if ((b & 0xF0)==0xE0) adv = 2;
            else if ((b & 0xF8)==0xF0) adv = 3;
        }
        for (int i = 0; i < adv && q->p < q->end; i++) {
            if (n->u.lit.len + 1 >= cap) {
                cap *= 2;
                n->u.lit.bytes = (char *)realloc(n->u.lit.bytes, cap);
            }
            n->u.lit.bytes[n->u.lit.len++] = (char)*q->p++;
        }
        return adv ? ci_char_node(q, n) : n;
    }
    }
}

/* Onigmo's warning for a quantifier applied straight to another (`a{0,1}+`,
 * `(?:a*)*`): its "popular" quantifier numbers and reduction table. */
static char astrogre_warnmsg[1024];   /* one message per nested pair, '\n'-separated (Onigmo warns once per pair) */
static void ire_add_warn(const char *const fmt, ...) __attribute__((format(printf, 1, 2)));
static void ire_add_warn(const char *const fmt, ...) {
    size_t n = strlen(astrogre_warnmsg);
    char one[256];
    va_list ap; va_start(ap, fmt);
    const int l = vsnprintf(one, sizeof one, fmt, ap);
    va_end(ap);
    if (l < 0 || n + (n ? 1 : 0) + (size_t)l + 1 > sizeof astrogre_warnmsg) return;
    if (n) astrogre_warnmsg[n++] = '\n';
    memcpy(astrogre_warnmsg + n, one, (size_t)l + 1);
}
static int ire_popular_q(const int32_t mn, const int32_t mx, const bool greedy) {
    if (mn == 0 && mx == 1)  return greedy ? 0 : 3;
    if (mn == 0 && mx == -1) return greedy ? 1 : 4;
    if (mn == 1 && mx == -1) return greedy ? 2 : 5;
    return -1;
}
static void ire_warn_nested_rep(const ire_node_t *target, const int32_t mn, const int32_t mx, const bool greedy) {
    while (target && ((target->kind == IRE_NCGROUP && !target->u.nc.opt) || (target->kind == IRE_CONCAT && target->u.cat.n == 1)))
        target = target->kind == IRE_NCGROUP ? target->u.nc.body : target->u.cat.xs[0];
    if (!target || target->kind != IRE_REP) return;
    static const char *const qs[] = { "?", "*", "+", "??", "*?", "+?" };
    static const char *const rs[] = { "", "", "*", "*?", "??", "+ and ??", "+? and ?" };
    static const unsigned char tbl[6][6] = {   /* 0 as is, 1 delete parent, 2.. replaced (rs) */
        {1, 2, 2, 4, 3, 0}, {1, 1, 1, 5, 5, 1}, {2, 2, 1, 0, 5, 1},
        {1, 3, 3, 1, 3, 3}, {1, 1, 1, 1, 1, 1}, {0, 0, 0, 3, 3, 1} };
    const int t = ire_popular_q(target->u.rep.min, target->u.rep.max, target->u.rep.greedy);
    const int n = ire_popular_q(mn, mx, greedy);
    if (t < 0 || n < 0 || tbl[t][n] == 0) return;
    if (tbl[t][n] == 1) ire_add_warn("regular expression has redundant nested repeat operator '%s'", qs[t]);
    else ire_add_warn("nested repeat operator '%s' and '%s' was replaced with '%s' in regular expression", qs[t], qs[n], rs[tbl[t][n]]);
}

/* Try to consume a quantifier *after* an atom; if found, wrap in IRE_REP. */
static ire_node_t *parse_quantifier(re_parser_t *q, ire_node_t *atom) {
    re_skip_ws(q);
    int c = re_peek(q);
    int32_t mn, mx; bool greedy = true;
    bool braces = false, brace_comma = false;
    if (c == '*')      { q->p++; mn = 0; mx = -1; }
    else if (c == '+') { q->p++; mn = 1; mx = -1; }
    else if (c == '?') { q->p++; mn = 0; mx = 1; }
    else if (c == '{') {
        const uint8_t *save = q->p;
        q->p++;
        if (!parse_braces(q, &mn, &mx, &brace_comma)) {
            q->p = save;
            return atom;
        }
        braces = true;
    } else {
        return atom;
    }
    bool possessive = false;
    /* After an exact `{n}` a `?` is its own quantifier, not a lazy marker;
     * parse_concat's loop picks it up as a second rep. */
    if (re_peek(q) == '?' && !(braces && !brace_comma)) { q->p++; greedy = false; }
    /* Onigmo treats `\d{m,n}+` as `(\d{m,n})+` (nested rep), NOT
     * possessive — only `*+` `++` `?+` are possessive. */
    else if (!braces && re_peek(q) == '+') { q->p++; possessive = true; }

    if (!possessive) ire_warn_nested_rep(atom, mn, mx, greedy);
    ire_node_t *r = ire_new(IRE_REP);
    r->u.rep.body = atom;
    r->u.rep.min = mn;
    r->u.rep.max = mx;
    r->u.rep.greedy = greedy;
    if (possessive) {
        ire_node_t *atom_g = ire_new(IRE_ATOMIC);
        atom_g->u.nc.body = r;
        return atom_g;
    }
    return r;
}

static ire_node_t *parse_concat(re_parser_t *q) {
    ire_node_t *cat = ire_new(IRE_CONCAT);
    while (q->p < q->end) {
        re_skip_ws(q);
        int c = re_peek(q);
        if (c < 0 || c == '|' || c == ')') break;
        ire_node_t *atom = parse_atom(q);
        if (q->error || !atom) { ire_free(atom); return cat; }   /* an atom built before the error is no one's */
        /* Loop to allow stacked quantifiers — e.g. `\d{2,4}+` parses
         * as `(\d{2,4})+` (nested rep), not possessive. */
        for (;;) {
            ire_node_t *next_atom = parse_quantifier(q, atom);
            if (next_atom == atom) break;
            atom = next_atom;
        }
        if (atom->kind == IRE_EMPTY) continue;

        /* Coalesce consecutive literals (saves nodes and improves locality). */
        if (atom->kind == IRE_LIT && cat->u.cat.n > 0) {
            ire_node_t *prev = cat->u.cat.xs[cat->u.cat.n - 1];
            if (prev->kind == IRE_LIT && prev->u.lit.ci == atom->u.lit.ci) {
                prev->u.lit.bytes = (char *)realloc(prev->u.lit.bytes, prev->u.lit.len + atom->u.lit.len);
                memcpy(prev->u.lit.bytes + prev->u.lit.len, atom->u.lit.bytes, atom->u.lit.len);
                prev->u.lit.len += atom->u.lit.len;
                free(atom->u.lit.bytes);
                free(atom);
                continue;
            }
        }
        ire_cat_push(cat, atom);
    }
    if (q->encoding == AGRE_ENC_UTF8 && q->in_lookbehind == 0) mfold_split_lits(q, cat);
    return cat;
}

static ire_node_t *parse_alt(re_parser_t *q) {
    ire_node_t *left = parse_concat(q);
    if (re_peek(q) != '|') return left;
    q->p++;
    ire_node_t *right = parse_alt(q);
    ire_node_t *a = ire_new(IRE_ALT);
    a->u.alt.l = left;
    a->u.alt.r = right;
    return a;
}

/* ------------------------------------------------------------------ */
/* First-byte / first-prefix analysis                                  */
/* ------------------------------------------------------------------ */

/* Walk the IR and collect the longest-known fixed literal prefix that
 * any successful match must begin with.  Used by astrogre_parse to
 * emit a memchr- or memmem-prefiltered grep_search variant.
 *
 * Limits (intentional, keep the analysis tractable):
 *   - case-insensitive flag disables the prefilter (we'd need to
 *     scan for both cases, which memchr can't do; doable with a
 *     16-byte PSHUFB scan, deferred).
 *   - alternation, lookahead/behind, backref, optional rep, dot
 *     all stop prefix accumulation.
 *   - anchors (\A ^ $ etc.) are zero-width and we walk through them.
 *   - a `(...)` group inherits its body's prefix. */
typedef struct {
    char bytes[64];
    size_t len;
    bool ci;
} fixed_prefix_t;

static void
fixed_prefix_append(fixed_prefix_t *fp, const char *s, size_t n, bool ci)
{
    if (fp->len > 0 && fp->ci != ci) return;
    size_t cap = sizeof(fp->bytes);
    if (fp->len >= cap) return;
    size_t take = (fp->len + n > cap) ? cap - fp->len : n;
    memcpy(fp->bytes + fp->len, s, take);
    fp->len += take;
    fp->ci = ci;
}

/* If `bm` is a single contiguous run of set bits (like `[a-z]`),
 * write the lo/hi bounds and return true.  Otherwise return false. */
static bool
bm_is_single_range(const uint64_t bm[4], uint8_t *out_lo, uint8_t *out_hi)
{
    int lo = -1, hi = -1;
    bool seen_gap = false;
    for (int i = 0; i < 256; i++) {
        bool set = (bm[i >> 6] >> (i & 63)) & 1ULL;
        if (set) {
            if (lo < 0) lo = i;
            else if (seen_gap) return false;     /* second run starts here */
            hi = i;
        } else if (lo >= 0) {
            seen_gap = true;                     /* the run has ended */
        }
    }
    if (lo < 0) return false;
    *out_lo = (uint8_t)lo;
    *out_hi = (uint8_t)hi;
    return true;
}

/* Collect the set of distinct bytes that could appear at the start of
 * any successful match.  Returns true only when the set is small
 * (≤ 8 distinct bytes) and known with certainty — used to emit
 * node_grep_search_byteset for alt-led patterns like
 * `(if|else|for|while|return)`.
 *
 * Anything that could match an arbitrary byte at position 0 (dot,
 * large class, `/i`-led literal, rep min=0) returns false. */
static bool
ire_collect_first_byte_set(ire_node_t *n, uint8_t *out, int *out_n)
{
    if (!n) return false;
    switch (n->kind) {
    case IRE_LIT:
        if (n->u.lit.len == 0) return false;
        {
            const uint8_t b = (uint8_t)n->u.lit.bytes[0];
            /* For /i, the first byte can be either case of the letter
             * (the lit's stored byte is whatever the user typed; the
             * lower pass folds it to lowercase later, but we run before
             * that).  For non-letter bytes /i has no effect, so we add
             * just the one entry. */
            uint8_t alt = b;
            if (n->u.lit.ci) {
                if (b >= 'a' && b <= 'z')      alt = (uint8_t)(b - 32);
                else if (b >= 'A' && b <= 'Z') alt = (uint8_t)(b + 32);
            }
            const int n_to_add = (alt != b) ? 2 : 1;
            for (int pass = 0; pass < n_to_add; pass++) {
                const uint8_t cur = (pass == 0) ? b : alt;
                bool dup = false;
                for (int i = 0; i < *out_n; i++) if (out[i] == cur) { dup = true; break; }
                if (dup) continue;
                if (*out_n >= 8) return false;
                out[(*out_n)++] = cur;
            }
            return true;
        }
    case IRE_ALT:
        return ire_collect_first_byte_set(n->u.alt.l, out, out_n)
            && ire_collect_first_byte_set(n->u.alt.r, out, out_n);
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) {
            ire_node_t *c = n->u.cat.xs[i];
            switch (c->kind) {
            case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
            case IRE_BOL: case IRE_EOL:
            case IRE_WB: case IRE_NWB:
            case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
            case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
            case IRE_EMPTY:
            case IRE_KEEP:
            case IRE_LAST_MATCH:
                continue;
            default:
                return ire_collect_first_byte_set(c, out, out_n);
            }
        }
        return false;
    case IRE_GROUP:    return ire_collect_first_byte_set(n->u.group.body, out, out_n);
    case IRE_NCGROUP:
    case IRE_ATOMIC:   return ire_collect_first_byte_set(n->u.nc.body, out, out_n);
    case IRE_REP:
        if (n->u.rep.min >= 1) return ire_collect_first_byte_set(n->u.rep.body, out, out_n);
        return false;
    case IRE_UNICLASS: {
        /* ASCII members, then each range's UTF-8 lead bytes (monotonic in the codepoint). */
        for (int b = 0; b < 128; b++) {
            if (!((n->u.uni.bm[b >> 6] >> (b & 63)) & 1ULL)) continue;
            bool dup = false;
            for (int i = 0; i < *out_n && !dup; i++) dup = out[i] == (uint8_t)b;
            if (dup) continue;
            if (*out_n >= 8) return false;
            out[(*out_n)++] = (uint8_t)b;
        }
        for (uint32_t k = 0; k < n->u.uni.n; k++) {
            uint8_t lo[4], hi[4];
            re_utf8_encode(n->u.uni.r[k].lo, lo);
            re_utf8_encode(n->u.uni.r[k].hi, hi);
            for (unsigned b = lo[0]; b <= hi[0]; b++) {
                bool dup = false;
                for (int i = 0; i < *out_n && !dup; i++) dup = out[i] == (uint8_t)b;
                if (dup) continue;
                if (*out_n >= 8) return false;
                out[(*out_n)++] = (uint8_t)b;
            }
        }
        return *out_n > 0;
    }
    case IRE_CLASS: {
        /* Only count classes with ≤8 set bits as a fixed first-byte set. */
        int n_set = 0;
        for (int b = 0; b < 256; b++) {
            if ((n->u.cls.bm[b >> 6] >> (b & 63)) & 1ULL) {
                if (n_set >= 8) return false;
                bool dup = false;
                for (int i = 0; i < *out_n; i++) if (out[i] == (uint8_t)b) { dup = true; break; }
                if (!dup) {
                    if (*out_n >= 8) return false;
                    out[(*out_n)++] = (uint8_t)b;
                }
                n_set++;
            }
        }
        return n_set > 0;
    }
    default: return false;
    }
}

/* First bytes of a match of `n` in a multi-byte scheme (a code is its bytes
 * big-endian), into bm.  False when unknown or `n` can match empty. */
static unsigned
mb_code_lead(const uint32_t cp)
{
    return cp < 0x100 ? cp : cp < 0x10000 ? cp >> 8 : cp < 0x1000000 ? cp >> 16 : cp >> 24;
}
static bool
ire_first_bytes_mb(const ire_node_t *const n, uint64_t bm[4])
{
    if (!n) return false;
    switch (n->kind) {
    case IRE_LIT: {
        if (n->u.lit.len == 0) return false;
        const uint8_t b = (uint8_t)n->u.lit.bytes[0];
        if (n->u.lit.ci && b >= 0x80) return false;
        bm[b >> 6] |= 1ULL << (b & 63);
        if (n->u.lit.ci && ((b | 0x20) >= 'a' && (b | 0x20) <= 'z')) bm[(b ^ 0x20) >> 6] |= 1ULL << ((b ^ 0x20) & 63);
        return true;
    }
    case IRE_ALT:
        return ire_first_bytes_mb(n->u.alt.l, bm) && ire_first_bytes_mb(n->u.alt.r, bm);
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) {
            const ire_node_t *const c = n->u.cat.xs[i];
            switch (c->kind) {
            case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
            case IRE_BOL: case IRE_EOL:
            case IRE_WB: case IRE_NWB:
            case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
            case IRE_EMPTY:
                continue;
            default:
                return ire_first_bytes_mb(c, bm);
            }
        }
        return false;
    case IRE_GROUP:    return ire_first_bytes_mb(n->u.group.body, bm);
    case IRE_NCGROUP:
    case IRE_ATOMIC:   return ire_first_bytes_mb(n->u.nc.body, bm);
    case IRE_REP:      return n->u.rep.min >= 1 && ire_first_bytes_mb(n->u.rep.body, bm);
    case IRE_CLASS:
        if (n->u.cls.bm[2] | n->u.cls.bm[3]) return false;
        bm[0] |= n->u.cls.bm[0]; bm[1] |= n->u.cls.bm[1];
        return true;
    case IRE_UNICLASS:
        bm[0] |= n->u.uni.bm[0]; bm[1] |= n->u.uni.bm[1];
        for (uint32_t k = 0; k < n->u.uni.n; k++) {
            const uint32_t lo = n->u.uni.r[k].lo, hi = n->u.uni.r[k].hi;
            const unsigned l = mb_code_lead(lo), h = mb_code_lead(hi);
            if ((lo < 0x100) != (hi < 0x100) || (lo < 0x10000) != (hi < 0x10000) ||
                (lo < 0x1000000) != (hi < 0x1000000) || l > h) return false;   /* spans code lengths */
            for (unsigned b = l; b <= h; b++) bm[b >> 6] |= 1ULL << (b & 63);
        }
        return true;
    default: return false;
    }
}

/* Walks an IR sub-tree and collects literal byte strings if the node
 * is essentially "alt-of-LIT" (possibly wrapped in groups).  On
 * success appends each literal's `{bytes, len}` to the out arrays
 * and returns true.  The pointers borrow from the IR — caller must
 * either copy the bytes before `ire_free` or use them only within
 * the parse-time lifetime.
 *
 * Bails out (returns false) when:
 *   - any branch is a non-literal
 *   - any branch is an empty literal (LIT len == 0)
 *   - the literals mix /i and non-/i (we only AC over consistent
 *     case; mixed-case alternations fall back to the existing
 *     first-byte-set scanner)
 *
 * `out_*` arrays grow geometrically.  `*all_ci` is set on the first
 * literal seen and verified against subsequent ones.
 */
static bool
ire_collect_alt_lits(ire_node_t *n,
                     const char ***out_bytes, uint32_t **out_lens,
                     int *out_n, int *out_cap,
                     bool *all_ci, bool *first)
{
    if (!n) return false;
    switch (n->kind) {
    case IRE_LIT:
        if (n->u.lit.len == 0) return false;
        if (*first) { *all_ci = n->u.lit.ci; *first = false; }
        else if (*all_ci != n->u.lit.ci) return false;
        if (*out_n == *out_cap) {
            *out_cap = *out_cap ? *out_cap * 2 : 4;
            *out_bytes = (const char **)realloc(*out_bytes, sizeof(char *) * (size_t)*out_cap);
            *out_lens  = (uint32_t *)   realloc(*out_lens,  sizeof(uint32_t) * (size_t)*out_cap);
        }
        (*out_bytes)[*out_n] = n->u.lit.bytes;
        (*out_lens)[*out_n]  = n->u.lit.len;
        (*out_n)++;
        return true;
    case IRE_ALT:
        return ire_collect_alt_lits(n->u.alt.l, out_bytes, out_lens, out_n, out_cap, all_ci, first)
            && ire_collect_alt_lits(n->u.alt.r, out_bytes, out_lens, out_n, out_cap, all_ci, first);
    case IRE_GROUP:
        return ire_collect_alt_lits(n->u.group.body, out_bytes, out_lens, out_n, out_cap, all_ci, first);
    case IRE_NCGROUP:
        return ire_collect_alt_lits(n->u.nc.body, out_bytes, out_lens, out_n, out_cap, all_ci, first);
    case IRE_CONCAT:
        /* parse_concat wraps every parsed atom in an IRE_CONCAT, even
         * single-atom branches like the `dog` in `cat|dog|match`.
         * Peel through single-element concats so the collector treats
         * `IRE_CONCAT[LIT "dog"]` as the LIT itself.  Multi-element
         * concats are not pure literals (the suffix would have to
         * verify) — bail. */
        if (n->u.cat.n != 1) return false;
        return ire_collect_alt_lits(n->u.cat.xs[0], out_bytes, out_lens, out_n, out_cap, all_ci, first);
    default:
        return false;
    }
}

/* Top-level entry: try to find an "alt-of-literals" at the leading
 * edge of the pattern.  Returns true (and fills the out arrays) if
 * the leading edge is exactly such an alt with >= 2 distinct
 * literals; false otherwise.
 *
 * "Leading edge" means: the very first thing the matcher consumes
 * is one of the literals.  This covers `(a|b|c)REST`, `a|b`, and
 * `(?:a|b|c)REST` shapes — but NOT `\A(a|b)` (the BOS prefix is
 * fine, we step past it) nor `[abc]REST` (that's class-scan's job,
 * single-byte).
 *
 * Caller frees `*out_bytes` and `*out_lens` (the `*out_bytes`
 * pointers themselves point into the IR — do NOT free those). */
static bool
ire_collect_leading_alt_lits(ire_node_t *root,
                             const char ***out_bytes, uint32_t **out_lens,
                             int *out_n, bool *all_ci)
{
    *out_bytes = NULL; *out_lens = NULL; *out_n = 0; *all_ci = false;
    int cap = 0;
    bool first = true;

    ire_node_t *cur = root;
    /* Peel one level of CONCAT — if the first elt is the alt, use it. */
    if (cur && cur->kind == IRE_CONCAT && cur->u.cat.n > 0) {
        cur = cur->u.cat.xs[0];
    }
    /* Peel the implicit group-0 wrapper that astrogre_parse adds. */
    while (cur && (cur->kind == IRE_GROUP || cur->kind == IRE_NCGROUP)) {
        cur = (cur->kind == IRE_GROUP) ? cur->u.group.body : cur->u.nc.body;
    }

    if (!cur || cur->kind != IRE_ALT) return false;

    if (!ire_collect_alt_lits(cur, out_bytes, out_lens, out_n, &cap, all_ci, &first)
        || *out_n < 2) {
        free(*out_bytes); free(*out_lens);
        *out_bytes = NULL; *out_lens = NULL; *out_n = 0;
        return false;
    }
    return true;
}

/* Build the Truffle nibble-lookup tables T_lo[16] and T_hi[16] from
 * a 256-bit class bitmap, then pack each table into two uint64s for
 * passing as node operands.  See node_grep_search_class_scan. */
static void
build_truffle_tables(const uint64_t bm[4], uint64_t out[4])
{
    uint8_t T_lo[16] = {0}, T_hi[16] = {0};
    for (int b = 0; b < 256; b++) {
        if ((bm[b >> 6] >> (b & 63)) & 1ULL) {
            int lo = b & 0xF, hi = b >> 4;
            uint8_t mask = (uint8_t)(1u << (hi & 7));
            T_lo[lo] |= mask;
            T_hi[hi] |= mask;
        }
    }
    out[0] = out[1] = out[2] = out[3] = 0;
    for (int i = 0; i < 8; i++) {
        out[0] |= ((uint64_t)T_lo[i])     << (i * 8);
        out[1] |= ((uint64_t)T_lo[i + 8]) << (i * 8);
        out[2] |= ((uint64_t)T_hi[i])     << (i * 8);
        out[3] |= ((uint64_t)T_hi[i + 8]) << (i * 8);
    }
}

/* If `n` is an alt-of-single-bytes (or already a single-byte class),
 * fold its first-byte set into `bm` and return true.  Used by the
 * IRE optimizer to rewrite `(a|b|c)` and `[a-c]` into a single CLASS
 * — which then composes with rep+greedy_class for a fast tight-loop.
 * Captured span semantics survive: each candidate is one byte, the
 * resulting captured slice is identical whether we ALT-and-LIT or
 * just CLASS-and-advance. */
static bool
ire_alt_byte_set(const ire_node_t *n, uint64_t bm[4], bool ci)
{
    if (!n) return false;
    /* parse_concat wraps even single atoms in an IRE_CONCAT — peek
     * through.  Multi-element concats can't be class-folded (they'd
     * consume more than one byte). */
    if (n->kind == IRE_CONCAT) {
        if (n->u.cat.n == 1) return ire_alt_byte_set(n->u.cat.xs[0], bm, ci);
        return false;
    }
    switch (n->kind) {
    case IRE_LIT:
        if (n->u.lit.len != 1) return false;
        if (n->u.lit.ci != ci) return false;
        {
            const uint8_t b = (uint8_t)n->u.lit.bytes[0];
            bm[b >> 6] |= (1ULL << (b & 63));
            if (ci) {
                if (b >= 'a' && b <= 'z')      { const uint8_t c = (uint8_t)(b - 32); bm[c >> 6] |= (1ULL << (c & 63)); }
                else if (b >= 'A' && b <= 'Z') { const uint8_t c = (uint8_t)(b + 32); bm[c >> 6] |= (1ULL << (c & 63)); }
            }
            return true;
        }
    case IRE_CLASS:
        bm[0] |= n->u.cls.bm[0];
        bm[1] |= n->u.cls.bm[1];
        bm[2] |= n->u.cls.bm[2];
        bm[3] |= n->u.cls.bm[3];
        return true;
    case IRE_ALT:
        return ire_alt_byte_set(n->u.alt.l, bm, ci) &&
               ire_alt_byte_set(n->u.alt.r, bm, ci);
    case IRE_NCGROUP:
        return ire_alt_byte_set(n->u.nc.body, bm, ci);
    default:
        /* Capturing groups are also single-byte if their body is, but
         * they need different IR rewriting (preserve the cap_start/end);
         * skip for now. */
        return false;
    }
}

/* Walk `n`, replacing alt-of-single-bytes subtrees with IRE_CLASS in
 * place.  Result: simpler IR that the lower pass can map to a single
 * class node (and composes with the greedy_class fast path).
 *
 * We mutate the tree directly; the union members for IRE_CLASS only
 * use `bm[4]` so converting LIT/ALT-shaped storage doesn't leak the
 * old bytes (those allocations leak — acceptable since the IR lives
 * for the lifetime of the parse anyway).  Captures and their bodies
 * (IRE_GROUP) are not collapsed: lower keeps them intact. */
static bool ire_must_consume(const ire_node_t *n);
static void ire_free(ire_node_t *n);

/* through non-capturing groups and one-element concats */
static ire_node_t *ire_peel_nc(ire_node_t *n) {
    for (;;) {
        if (n && n->kind == IRE_NCGROUP) n = n->u.nc.body;
        else if (n && n->kind == IRE_CONCAT && n->u.cat.n == 1) n = n->u.cat.xs[0];
        else return n;
    }
}
static ire_node_t *ire_class_dup(const ire_node_t *const c) {
    ire_node_t *const d = ire_new(c->kind);
    d->u = c->u;
    if (c->kind == IRE_UNICLASS && c->u.uni.n) {
        d->u.uni.r = (agre_cprange_t *)malloc(sizeof(*d->u.uni.r) * c->u.uni.n);
        memcpy(d->u.uni.r, c->u.uni.r, sizeof(*d->u.uni.r) * c->u.uni.n);
    }
    return d;
}
static ire_node_t *ire_star(ire_node_t *const body) {
    ire_node_t *const r = ire_new(IRE_REP);
    r->u.rep.body = body; r->u.rep.min = 0; r->u.rep.max = -1; r->u.rep.greedy = true;
    return r;
}
/* EXPERIMENT REPCLS: `(?:C|R)*`, C one class and R always consuming, becomes `C*(?:R C*)*`.  The backtracking order is
 * the same (every backed-off position tries R, then the exit), but a run of C is a loop, not rep_cont + alt per byte.
 * Only for a pattern tried at one position (\G / \A: StringScanner's tokens). */
static void ire_rep_class_lead(ire_node_t *const n, const bool one_start) {
    if (!one_start) return;   /* a search from every position leans on the rep / alt MatchCache to stay linear on a miss */
    if (n->u.rep.min != 0 || n->u.rep.max != -1 || !n->u.rep.greedy) return;
    ire_node_t *const alt = ire_peel_nc(n->u.rep.body);
    if (!alt || alt->kind != IRE_ALT) return;
    const ire_node_t *const cls = ire_peel_nc(alt->u.alt.l);
    if (!cls || (cls->kind != IRE_CLASS && cls->kind != IRE_UNICLASS)) return;
    if (!ire_must_consume(alt->u.alt.r)) return;
    ire_node_t *const inner = ire_new(IRE_CONCAT);
    ire_cat_push(inner, alt->u.alt.r);
    ire_cat_push(inner, ire_star(ire_class_dup(cls)));
    ire_node_t *const lead = ire_star(ire_class_dup(cls));
    alt->u.alt.r = NULL;
    ire_free(n->u.rep.body);
    n->kind = IRE_CONCAT;
    memset(&n->u, 0, sizeof n->u);
    ire_cat_push(n, lead);
    ire_cat_push(n, ire_star(inner));
}

static void
ire_optimize(ire_node_t *n, const bool one_start)
{
    if (!n) return;
    switch (n->kind) {
    case IRE_ALT: {
        ire_optimize(n->u.alt.l, one_start);
        ire_optimize(n->u.alt.r, one_start);
        /* Try to fold into a single class. */
        uint64_t bm[4] = {0};
        /* Pick `ci` from the first leaf we see — only collapse when all
         * branches share /i sensitivity (otherwise mixing's incorrect). */
        const ire_node_t *first_leaf = n->u.alt.l;
        while (first_leaf && (first_leaf->kind == IRE_NCGROUP)) first_leaf = first_leaf->u.nc.body;
        const bool ci = (first_leaf && first_leaf->kind == IRE_LIT) ? first_leaf->u.lit.ci : false;
        const bool ok = ire_alt_byte_set(n, bm, ci);
        if (ok) {
            n->kind = IRE_CLASS;
            memcpy(n->u.cls.bm, bm, sizeof(bm));
        }
        break;
    }
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) ire_optimize(n->u.cat.xs[i], one_start);
        break;
    case IRE_REP:        ire_optimize(n->u.rep.body, one_start); ire_rep_class_lead(n, one_start); break;
    case IRE_GROUP:      ire_optimize(n->u.group.body, one_start); break;
    case IRE_NCGROUP:
    case IRE_LOOKAHEAD:
    case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND:
    case IRE_NEG_LOOKBEHIND:
    case IRE_ATOMIC:
    case IRE_ABSENCE:    ire_optimize(n->u.nc.body, one_start); break;
    case IRE_CONDITIONAL:
        ire_optimize(n->u.cond.yes, one_start);
        ire_optimize(n->u.cond.no, one_start);
        break;
    default: break;
    }
}

/* True iff `n` (and everything it reaches) is safe to MatchCache.
 * The memo records (id, pos) → known-fail; this is sound when the
 * outcome at (id, pos) depends only on local state (pos + str), not on
 * captures or recursion depth.  Backref / atomic / subroutine /
 * conditional break that — different code paths reaching the same
 * (id, pos) may have different captures and different outcomes.  A
 * capture INSIDE a lookaround is also unsound: which capture set
 * survives the lookaround can vary by path, so two memo-keyed-equal
 * subtrees aren't actually equivalent.  Tracked via the `in_la` flag
 * recursing through (?=…), (?!…), (?<=…), (?<!…) bodies. */
static int ire_fixed_len(const ire_node_t *n, agre_encoding_t enc);

static bool
ire_memo_eligible_inner(const ire_node_t *n, bool in_la, const agre_encoding_t enc)
{
    if (!n) return true;
    switch (n->kind) {
    case IRE_BACKREF:
    case IRE_ATOMIC:
    case IRE_SUBROUTINE:
    case IRE_CONDITIONAL:
        return false;
    case IRE_LIT: case IRE_DOT: case IRE_CLASS: case IRE_UNICLASS:
    case IRE_GRAPHEME:
    case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
    case IRE_BOL: case IRE_EOL:
    case IRE_WB: case IRE_NWB:
    case IRE_EMPTY:
    case IRE_KEEP:
    case IRE_LAST_MATCH:
        return true;
    case IRE_GROUP:
        if (in_la) return false;  /* capture inside lookaround → unsound */
        return ire_memo_eligible_inner(n->u.group.body, in_la, enc);
    case IRE_NCGROUP:
        return ire_memo_eligible_inner(n->u.nc.body, in_la, enc);
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
        return ire_memo_eligible_inner(n->u.nc.body, true, enc);
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
        /* a variable-width body is matched to end at c->lb_target, which the (id, pos) key omits */
        if (ire_fixed_len(n->u.nc.body, enc) < 0) return false;
        return ire_memo_eligible_inner(n->u.nc.body, true, enc);
    case IRE_ABSENCE:
        /* the body is matched to end at c->lb_target, which the (id, pos) key omits */
        return false;
    case IRE_REP:           return ire_memo_eligible_inner(n->u.rep.body, in_la, enc);
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) {
            if (!ire_memo_eligible_inner(n->u.cat.xs[i], in_la, enc)) return false;
        }
        return true;
    case IRE_ALT:
        return ire_memo_eligible_inner(n->u.alt.l, in_la, enc) &&
               ire_memo_eligible_inner(n->u.alt.r, in_la, enc);
    }
    return false;
}

static bool
ire_memo_eligible(const ire_node_t *n, const agre_encoding_t enc)
{
    return ire_memo_eligible_inner(n, false, enc);
}

/* True iff matching `n` is guaranteed to consume at least one byte on
 * success.  Conservative: returns false when in doubt, which makes the
 * caller take the slow (carve-out-tracking) path. */
static bool
ire_must_consume(const ire_node_t *n)
{
    if (!n) return false;
    switch (n->kind) {
    case IRE_LIT:           return n->u.lit.len > 0;
    case IRE_DOT:
    case IRE_CLASS:
    case IRE_UNICLASS:
    case IRE_GRAPHEME:      return true;
    case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
    case IRE_BOL: case IRE_EOL:
    case IRE_WB: case IRE_NWB:
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
    case IRE_EMPTY:
    case IRE_KEEP:
    case IRE_LAST_MATCH:
    case IRE_BACKREF:       /* backref of empty group could be 0-byte */
    case IRE_SUBROUTINE:    /* unknown until expanded — be conservative */
    case IRE_ABSENCE:       /* greedy 0..* — empty match always allowed */
        return false;
    case IRE_GROUP:         return ire_must_consume(n->u.group.body);
    case IRE_NCGROUP:
    case IRE_ATOMIC:        return ire_must_consume(n->u.nc.body);
    case IRE_REP:
        if (n->u.rep.min < 1) return false;
        return ire_must_consume(n->u.rep.body);
    case IRE_CONCAT: {
        for (size_t i = 0; i < n->u.cat.n; i++) {
            if (ire_must_consume(n->u.cat.xs[i])) return true;
        }
        return false;
    }
    case IRE_ALT:           return ire_must_consume(n->u.alt.l) && ire_must_consume(n->u.alt.r);
    case IRE_CONDITIONAL:   return ire_must_consume(n->u.cond.yes) && ire_must_consume(n->u.cond.no);
    }
    return false;
}

/* Does `n` hold a capture group?  A loop whose body can match empty and captures runs Onigmo's memory-status
 * empty check (an empty iteration that changed a capture is not empty), with or without back-references. */
static bool
ire_has_capture(const ire_node_t *n)
{
    if (!n) return false;
    switch (n->kind) {
    case IRE_GROUP:         return true;
    case IRE_NCGROUP:
    case IRE_ATOMIC:        return ire_has_capture(n->u.nc.body);
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
                            return ire_has_capture(n->u.nc.body);
    case IRE_REP:           return ire_has_capture(n->u.rep.body);
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) if (ire_has_capture(n->u.cat.xs[i])) return true;
        return false;
    case IRE_ALT:           return ire_has_capture(n->u.alt.l) || ire_has_capture(n->u.alt.r);
    case IRE_CONDITIONAL:   return ire_has_capture(n->u.cond.yes) || ire_has_capture(n->u.cond.no);
    default:                return false;
    }
}

/* Statically computed byte-length, or -1 if it varies.  Used for
 * lookbehind body sizing — we step pos back by this many bytes before
 * dispatching the body. */
static int
ire_fixed_len(const ire_node_t *n, agre_encoding_t enc)
{
    if (!n) return 0;
    switch (n->kind) {
    case IRE_LIT:           return (int)n->u.lit.len;
    case IRE_CLASS:         return 1;
    case IRE_UNICLASS:
    case IRE_GRAPHEME:      return -1;   /* variable byte width */
    case IRE_DOT:           return enc != AGRE_ENC_ASCII ? -1 : 1;
    case IRE_BACKREF:       return -1;
    case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
    case IRE_BOL: case IRE_EOL:
    case IRE_WB: case IRE_NWB:
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
    case IRE_EMPTY:
    case IRE_KEEP:
    case IRE_LAST_MATCH:
        return 0;
    case IRE_GROUP:         return ire_fixed_len(n->u.group.body, enc);
    case IRE_NCGROUP:
    case IRE_ATOMIC:        return ire_fixed_len(n->u.nc.body, enc);
    case IRE_REP: {
        if (n->u.rep.min != n->u.rep.max || n->u.rep.min < 0) return -1;
        const int per = ire_fixed_len(n->u.rep.body, enc);
        if (per < 0) return -1;
        return per * n->u.rep.min;
    }
    case IRE_CONCAT: {
        int sum = 0;
        for (size_t i = 0; i < n->u.cat.n; i++) {
            const int sub = ire_fixed_len(n->u.cat.xs[i], enc);
            if (sub < 0) return -1;
            sum += sub;
        }
        return sum;
    }
    case IRE_ALT: {
        const int l = ire_fixed_len(n->u.alt.l, enc);
        const int r = ire_fixed_len(n->u.alt.r, enc);
        if (l < 0 || r < 0 || l != r) return -1;
        return l;
    }
    case IRE_CONDITIONAL: {
        const int y = ire_fixed_len(n->u.cond.yes, enc);
        const int no = ire_fixed_len(n->u.cond.no, enc);
        if (y < 0 || no < 0 || y != no) return -1;
        return y;
    }
    case IRE_SUBROUTINE:    return -1;
    case IRE_ABSENCE:       return -1;
    }
    return -1;
}

/* If the first thing the IR consumes is an IRE_CLASS, return that
 * class node (so the caller can pick a SIMD-class-scan variant
 * without having to re-walk).  Returns NULL if the first consuming
 * thing isn't a single class. */
static ire_node_t *
ire_first_class(ire_node_t *n)
{
    if (!n) return NULL;
    switch (n->kind) {
    case IRE_CLASS:    return n;
    case IRE_LIT:      return NULL;          /* literal-led — handled by memchr/memmem */
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) {
            ire_node_t *c = n->u.cat.xs[i];
            switch (c->kind) {
            /* zero-width — walk past */
            case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
            case IRE_BOL: case IRE_EOL:
            case IRE_WB: case IRE_NWB:
            case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
            case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
            case IRE_EMPTY:
            case IRE_KEEP:
            case IRE_LAST_MATCH:
                continue;
            case IRE_GROUP:    return ire_first_class(c->u.group.body);
            case IRE_NCGROUP:
            case IRE_ATOMIC:   return ire_first_class(c->u.nc.body);
            case IRE_REP:
                if (c->u.rep.min >= 1) return ire_first_class(c->u.rep.body);
                return NULL;
            case IRE_CLASS:    return c;
            default:           return NULL;
            }
        }
        return NULL;
    case IRE_GROUP:    return ire_first_class(n->u.group.body);
    case IRE_NCGROUP:
    case IRE_ATOMIC:   return ire_first_class(n->u.nc.body);
    case IRE_REP:
        if (n->u.rep.min >= 1) return ire_first_class(n->u.rep.body);
        return NULL;
    default:           return NULL;
    }
}

/* Returns true when the IR consumes some bytes deterministically — i.e.
 * the prefix is settled and the caller should stop walking siblings.
 * Returns false when the IR is zero-width / empty-able, in which case
 * the caller may continue walking.
 * `*consumes_anything` is set to true if some non-empty consumption
 * happens anywhere in the tree (used to gate the prefilter — pure
 * zero-width patterns shouldn't get a literal scan). */
static bool
ire_collect_prefix(ire_node_t *n, fixed_prefix_t *out, bool *consumes_anything)
{
    if (!n) return false;
    switch (n->kind) {
    case IRE_LIT:
        if (n->u.lit.len == 0) return false;
        if (out->len > 0 && out->ci != n->u.lit.ci) {
            *consumes_anything = true;
            return true;
        }
        fixed_prefix_append(out, n->u.lit.bytes, n->u.lit.len, n->u.lit.ci);
        *consumes_anything = true;
        return true;

    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) {
            bool consumed = false;
            bool done = ire_collect_prefix(n->u.cat.xs[i], out, &consumed);
            if (consumed) *consumes_anything = true;
            if (done) return true;
        }
        return false;

    case IRE_GROUP:
        return ire_collect_prefix(n->u.group.body, out, consumes_anything);
    case IRE_NCGROUP:
    case IRE_ATOMIC:
        return ire_collect_prefix(n->u.nc.body, out, consumes_anything);

    case IRE_REP:
        /* min >= 1 → body is guaranteed to run at least once and its
         * prefix appears at the start of the match.
         *
         * min == 0 → tricky.  We can't continue past the rep to grab
         * the next sibling's prefix, because the *leftmost match*
         * might start before that sibling (`/(a|ab)*c/` on "abc"
         * matches at offset 0 with iter=1, so the match's first byte
         * is 'a', not 'c').  Stop accumulation right here and let
         * whatever prefix we already have from earlier siblings (if
         * any) drive the prefilter. */
        if (n->u.rep.min >= 1) {
            return ire_collect_prefix(n->u.rep.body, out, consumes_anything);
        }
        return true;

    /* Zero-width — walk past. */
    case IRE_BOS: case IRE_EOS: case IRE_EOS_NL:
    case IRE_BOL: case IRE_EOL:
    case IRE_WB: case IRE_NWB:
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
    case IRE_EMPTY:
    case IRE_KEEP:
    case IRE_LAST_MATCH:
        return false;

    /* Everything else: stops prefix accumulation. */
    case IRE_DOT:
    case IRE_CLASS:
    case IRE_ALT:
    case IRE_BACKREF:
    default:
        *consumes_anything = true;
        return true;
    }
}

/* ------------------------------------------------------------------ */
/* Lower IR -> AST (continuation-passing assembly)                     */
/* ------------------------------------------------------------------ */

typedef struct lower_ctx {
    re_parser_t *q;
    bool ci;
    agre_encoding_t enc;
    agre_scheme_t sch;
    NODE *rep_cont;
    /* Subroutine references encountered during lower.  After main
     * lowering, the parser walks this and lowers each referenced
     * group's body fresh with sub_return tail.  Recursion-safe: the
     * subroutine_call node looks the chain up via CTX at runtime. */
    bool *sub_needed;
    int   sub_needed_cap;
    /* Counter for ALT / REP node IDs used by the MatchCache memo.
     * Each call to ALLOC_node_re_alt / ALLOC_node_re_rep takes the
     * next id; total ends up in pattern->n_branches. */
    int   next_branch_id;
    /* AOT entries collected at ALLOC time.  Every node that the engine
     * later dispatches via the generic `EVAL(c, X)` macro (i.e. reads
     * X->head.dispatcher at runtime — rep body/outer_next stored in a
     * frame, subroutine_call outer_next stored in sub_top) needs to be
     * a public SD or astro_cs_load can't dlsym it.  Pushed at the
     * ALLOC site since that's where we know the role. */
    struct Node **entries;
    int n_entries, entries_cap;
    /* the pattern has `\g<…>` calls: captures use the _rec nodes, which pair a
     * recursive call's end with the right start */
    bool has_calls;
} lower_ctx_t;

static void
lower_push_entry(lower_ctx_t *L, NODE *n)
{
    if (!n) return;
    if (L->n_entries >= L->entries_cap) {
        L->entries_cap = L->entries_cap ? L->entries_cap * 2 : 8;
        L->entries = (NODE **)realloc(L->entries, sizeof(NODE *) * (size_t)L->entries_cap);
    }
    L->entries[L->n_entries++] = n;
}

static NODE *lower(lower_ctx_t *L, ire_node_t *n, NODE *tail);

/* Lower (?<=BODY) / (?<!BODY).  Body with statically-known fixed width
 * uses node_re_lookbehind (steps pos back by `width`); alt-of-fixed
 * gets per-branch lookbehinds combined via re_alt; everything else
 * falls back to the variable-width scanner with node_re_lb_check tail. */
static NODE *
lower_lookbehind(lower_ctx_t *L, ire_node_t *body, NODE *tail, bool negative)
{
    if (!body) return tail;
    const int w = ire_fixed_len(body, L->enc);
    if (w >= 0) {
        NODE *const body_nd = lower(L, body, ALLOC_node_re_succ());
        return negative
            ? ALLOC_node_re_neg_lookbehind(body_nd, (uint32_t)w, tail)
            : ALLOC_node_re_lookbehind   (body_nd, (uint32_t)w, tail);
    }
    if (body->kind == IRE_ALT) {
        if (!negative) {
            NODE *const l_path = lower_lookbehind(L, body->u.alt.l, tail, false);
            NODE *const r_path = lower_lookbehind(L, body->u.alt.r, tail, false);
            return ALLOC_node_re_alt(l_path, r_path, (uint32_t)L->next_branch_id++);
        } else {
            NODE *const inner = lower_lookbehind(L, body->u.alt.r, tail, true);
            return lower_lookbehind(L, body->u.alt.l, inner, true);
        }
    }
    if (body->kind == IRE_NCGROUP || body->kind == IRE_GROUP) {
        ire_node_t *const inner = (body->kind == IRE_GROUP)
            ? body->u.group.body : body->u.nc.body;
        return lower_lookbehind(L, inner, tail, negative);
    }
    /* Variable-width fallback: scan candidate widths from longest. */
    NODE *const body_nd = lower(L, body, ALLOC_node_re_lb_check(ALLOC_node_re_succ()));
    return negative
        ? ALLOC_node_re_neg_lookbehind_var(body_nd, tail)
        : ALLOC_node_re_lookbehind_var    (body_nd, tail);
}

static NODE *make_dot(const lower_ctx_t *L, bool ml, NODE *tail) {
    if (L->enc == AGRE_ENC_MB) return ALLOC_node_re_dot_g(L->sch, ml ? 1 : 0, tail);
    if (L->enc == AGRE_ENC_UTF8) {
        return ml ? ALLOC_node_re_dot_utf8_m(tail) : ALLOC_node_re_dot_utf8(tail);
    }
    return ml ? ALLOC_node_re_dot_m(tail) : ALLOC_node_re_dot(tail);
}

static NODE *
lower_class(lower_ctx_t *L, ire_node_t *n, NODE *tail)
{
    return ALLOC_node_re_class(n->u.cls.bm[0], n->u.cls.bm[1], n->u.cls.bm[2], n->u.cls.bm[3], tail);
}

/* The range array outlives the IR (which is freed right after lowering),
 * so copy it into pattern-owned storage. */
static agre_cpset_t *
lower_cpset(const ire_node_t *n)
{
    const size_t bytes = (size_t)n->u.uni.n * sizeof(agre_cprange_t);
    agre_cprange_t *const r = (agre_cprange_t *)malloc(bytes);
    agre_cpset_t *const s = (agre_cpset_t *)malloc(sizeof(*s));
    memcpy(r, n->u.uni.r, bytes);
    astrogre_own(r);
    astrogre_own(s);
    s->r = r;
    s->n = n->u.uni.n;
    return s;
}
static NODE *
lower_uniclass(lower_ctx_t *L, ire_node_t *n, NODE *tail)
{
    agre_cpset_t *const s = lower_cpset(n);
    if (L->enc == AGRE_ENC_MB)
        return ALLOC_node_re_uniclass_g(n->u.uni.bm[0], n->u.uni.bm[1], agre_cpset_hash(s), s, L->sch, tail);
    return ALLOC_node_re_uniclass(n->u.uni.bm[0], n->u.uni.bm[1], agre_cpset_hash(s), s, tail);
}

static NODE *
lower_concat(lower_ctx_t *L, ire_node_t *cat, NODE *tail)
{
    /* Right-to-left: each child's tail = previously-built chain. */
    NODE *t = tail;
    for (size_t i = cat->u.cat.n; i-- > 0;) {
        t = lower(L, cat->u.cat.xs[i], t);
    }
    return t;
}

static NODE *
lower(lower_ctx_t *L, ire_node_t *n, NODE *tail)
{
    if (!n) return tail;
    switch (n->kind) {
    case IRE_EMPTY:    return tail;
    case IRE_LIT: {
        char *bytes = (char *)malloc(n->u.lit.len + 1);
        astrogre_own(bytes);           /* node-owned literal bytes → freed in astrogre_pattern_free */
        memcpy(bytes, n->u.lit.bytes, n->u.lit.len);
        bytes[n->u.lit.len] = 0;
        if (n->u.lit.ci) {
            /* Pre-fold to lowercase so the matcher's CI compare is asymmetric. */
            for (uint32_t i = 0; i < n->u.lit.len; i++) {
                if ((uint8_t)bytes[i] >= 'A' && (uint8_t)bytes[i] <= 'Z') bytes[i] += 32;
            }
            return ALLOC_node_re_lit_ci(bytes, n->u.lit.len, tail);
        }
        return ALLOC_node_re_lit(bytes, n->u.lit.len, tail);
    }
    case IRE_DOT:           return make_dot(L, n->u.dot.ml, tail);
    case IRE_CLASS:         return lower_class(L, n, tail);
    case IRE_UNICLASS:      return lower_uniclass(L, n, tail);
    case IRE_GRAPHEME:      return ALLOC_node_re_grapheme(tail);
    case IRE_BOS:           return ALLOC_node_re_bos(tail);
    case IRE_EOS:           return ALLOC_node_re_eos(tail);
    case IRE_EOS_NL:        return ALLOC_node_re_eos_nl(tail);
    case IRE_BOL:           return ALLOC_node_re_bol(tail);
    case IRE_EOL:           return ALLOC_node_re_eol(tail);
    case IRE_WB:            return L->enc == AGRE_ENC_MB ? ALLOC_node_re_word_boundary_g(L->sch, 0, tail) : ALLOC_node_re_word_boundary(agre_word_set(), tail);
    case IRE_NWB:           return L->enc == AGRE_ENC_MB ? ALLOC_node_re_word_boundary_g(L->sch, 1, tail) : ALLOC_node_re_non_word_boundary(agre_word_set(), tail);
    case IRE_BACKREF:
        if (n->u.backref.lv0 && (L->q->n_subcalls || n->u.backref.lvl != 0))   /* no recursion: only level 0 exists */
            return ALLOC_node_re_backref_lv(n->u.backref.idx, (uint32_t)n->u.backref.lvl, tail);
        return ALLOC_node_re_backref(n->u.backref.idx, tail);
    case IRE_CONCAT:        return lower_concat(L, n, tail);
    case IRE_ALT: {
        /* Both branches embed their own (shared) tail. */
        NODE *l = lower(L, n->u.alt.l, tail);
        NODE *r = lower(L, n->u.alt.r, tail);
        return ALLOC_node_re_alt(l, r, (uint32_t)L->next_branch_id++);
    }
    case IRE_GROUP: {
        /* cap_start; body; cap_end; tail */
        if (L->has_calls) {
            NODE *body = lower(L, n->u.group.body, ALLOC_node_re_cap_end_rec(n->u.group.idx, tail));
            return ALLOC_node_re_cap_start_rec(n->u.group.idx, body);
        }
        NODE *body = lower(L, n->u.group.body,
                           ALLOC_node_re_cap_end(n->u.group.idx, tail));
        return ALLOC_node_re_cap_start(n->u.group.idx, body);
    }
    case IRE_NCGROUP:       return lower(L, n->u.nc.body, tail);
    case IRE_LOOKAHEAD: {
        NODE *body = lower(L, n->u.nc.body, ALLOC_node_re_succ());
        return ALLOC_node_re_lookahead(body, tail);
    }
    case IRE_NEG_LOOKAHEAD: {
        NODE *body = lower(L, n->u.nc.body, ALLOC_node_re_succ());
        return ALLOC_node_re_neg_lookahead(body, tail);
    }
    case IRE_LOOKBEHIND:
        return lower_lookbehind(L, n->u.nc.body, tail, /* negative = */ false);
    case IRE_NEG_LOOKBEHIND:
        return lower_lookbehind(L, n->u.nc.body, tail, /* negative = */ true);
    case IRE_ATOMIC: {
        /* Run body with its own succ tail so backtracking on a failing
         * outer continuation doesn't reach into body's alternatives. */
        NODE *body = lower(L, n->u.nc.body, ALLOC_node_re_succ());
        return ALLOC_node_re_atomic(body, tail);
    }
    case IRE_ABSENCE: {
        /* (?~body) — the body is invoked as a probe at each candidate
         * position (like a negative lookahead).  Lower with its own
         * succ tail so probe-failure doesn't leak into the outer
         * continuation. */
        /* Onigmo: the matched range may contain no substring BODY matches.
         * The probe is end-anchored (lb_check), as a variable lookbehind's. */
        const int w = ire_fixed_len(n->u.nc.body, L->enc);
        NODE *body = lower(L, n->u.nc.body, ALLOC_node_re_lb_check(ALLOC_node_re_succ()));
        return ALLOC_node_re_absence(body, (int32_t)w, tail);
    }
    case IRE_KEEP:          return ALLOC_node_re_keep(tail);
    case IRE_LAST_MATCH:    return ALLOC_node_re_last_match(tail);
    case IRE_CONDITIONAL: {
        NODE *yes_chain = lower(L, n->u.cond.yes, tail);
        NODE *no_chain  = lower(L, n->u.cond.no,  tail);
        return ALLOC_node_re_conditional((uint32_t)n->u.cond.idx, yes_chain, no_chain);
    }
    case IRE_SUBROUTINE: {
        const int idx = n->u.sub.idx;
        if (idx < 0 || idx >= L->q->cap_groups || L->q->groups_by_idx[idx] == NULL) {
            re_error(L->q, "subroutine target undefined (forward reference?)");
            return tail;
        }
        if (idx >= L->sub_needed_cap) {
            const int new_cap = idx + 8;
            L->sub_needed = (bool *)realloc(L->sub_needed, sizeof(bool) * (size_t)new_cap);
            for (int i = L->sub_needed_cap; i < new_cap; i++) L->sub_needed[i] = false;
            L->sub_needed_cap = new_cap;
        }
        L->sub_needed[idx] = true;
        /* node_re_sub_return dispatches `tail` via `c->sub_top->return_to`
         * at runtime — i.e. EVAL(c, target).  Mark `tail` as an AOT entry. */
        lower_push_entry(L, tail);
        return ALLOC_node_re_subroutine_call((uint32_t)idx, tail, L->q->n_lv0_refs > 0 ? 1u : 0u);
    }
    case IRE_REP: {
        /* Specialised greedy/lazy `.` rep — collapses N rep_cont
         * sentinel dispatches into a single tight loop, saving most of
         * the per-byte overhead on /.* / patterns.  Separate ASCII and
         * UTF-8 variants so backward iteration respects codepoint
         * boundaries in UTF-8 mode. */
        if (n->u.rep.body && n->u.rep.body->kind == IRE_DOT) {
            const uint32_t ml = n->u.rep.body->u.dot.ml ? 1 : 0;
            if (L->enc == AGRE_ENC_MB) {
                return n->u.rep.greedy
                    ? ALLOC_node_re_greedy_dot_g(n->u.rep.min, n->u.rep.max, tail, ml, L->sch)
                    : ALLOC_node_re_lazy_dot_g(n->u.rep.min, n->u.rep.max, tail, ml, L->sch);
            }
            if (n->u.rep.greedy) {
                if (L->enc == AGRE_ENC_UTF8) {
                    return ALLOC_node_re_greedy_dot_utf8(n->u.rep.min, n->u.rep.max, tail, ml);
                } else {
                    return ALLOC_node_re_greedy_dot(n->u.rep.min, n->u.rep.max, tail, ml);
                }
            } else if (L->enc == AGRE_ENC_UTF8) {
                return ALLOC_node_re_lazy_dot_utf8(n->u.rep.min, n->u.rep.max, tail, ml);
            } else {
                return ALLOC_node_re_lazy_dot(n->u.rep.min, n->u.rep.max, tail, ml);
            }
        }
        /* Specialised greedy/lazy single-class rep — same trick for
         * `\w+`, `[a-z]*`, `\d+`, `(?:a|b|c)+` (after ire_optimize) etc.
         * Class members are always one byte (no UTF-8 issue here), so
         * we don't need a separate encoding-specific variant.  Peek
         * through any non-capturing wrapper since `(?:[abc])+` and
         * `[abc]+` should optimise identically.
         *
         * Single-capture-group wrappers (`(X)+`, `(X)*`) get the
         * `_cap` variant: same tight loop, but updates the capture to
         * the span of the last matched byte on each
         * forward/backtrack step — matches Ruby's "last iter wins". */
        const ire_node_t *peeked = n->u.rep.body;
        int wrap_cap_idx = 0;
        while (peeked) {
            if (peeked->kind == IRE_NCGROUP) {
                peeked = peeked->u.nc.body;
            } else if (peeked->kind == IRE_GROUP && wrap_cap_idx == 0) {
                wrap_cap_idx = peeked->u.group.idx;
                peeked = peeked->u.group.body;
            } else {
                break;
            }
        }
        if (peeked && peeked->kind == IRE_CLASS) {
            const ire_node_t *const cls = peeked;
            if (n->u.rep.greedy) {
                if (wrap_cap_idx > 0) {
                    return ALLOC_node_re_greedy_class_cap(
                        cls->u.cls.bm[0], cls->u.cls.bm[1],
                        cls->u.cls.bm[2], cls->u.cls.bm[3],
                        n->u.rep.min, n->u.rep.max,
                        (uint32_t)wrap_cap_idx, tail);
                }
                return ALLOC_node_re_greedy_class(
                    cls->u.cls.bm[0], cls->u.cls.bm[1],
                    cls->u.cls.bm[2], cls->u.cls.bm[3],
                    n->u.rep.min, n->u.rep.max, tail);
            } else if (wrap_cap_idx == 0) {
                /* Lazy + group capture: capture-correctness across
                 * extension steps is fiddly; defer to generic rep. */
                return ALLOC_node_re_lazy_class(
                    cls->u.cls.bm[0], cls->u.cls.bm[1],
                    cls->u.cls.bm[2], cls->u.cls.bm[3],
                    n->u.rep.min, n->u.rep.max, tail);
            }
        }
        if (peeked && peeked->kind == IRE_UNICLASS && wrap_cap_idx == 0) {   /* a loop, not a C frame per character */
            agre_cpset_t *const s = lower_cpset(peeked);
            if (L->enc == AGRE_ENC_MB)
                return n->u.rep.greedy
                    ? ALLOC_node_re_greedy_uniclass_g(peeked->u.uni.bm[0], peeked->u.uni.bm[1], agre_cpset_hash(s), s, n->u.rep.min, n->u.rep.max, L->sch, tail)
                    : ALLOC_node_re_lazy_uniclass_g(peeked->u.uni.bm[0], peeked->u.uni.bm[1], agre_cpset_hash(s), s, n->u.rep.min, n->u.rep.max, L->sch, tail);
            return n->u.rep.greedy
                ? ALLOC_node_re_greedy_uniclass(peeked->u.uni.bm[0], peeked->u.uni.bm[1], agre_cpset_hash(s), s, n->u.rep.min, n->u.rep.max, tail)
                : ALLOC_node_re_lazy_uniclass(peeked->u.uni.bm[0], peeked->u.uni.bm[1], agre_cpset_hash(s), s, n->u.rep.min, n->u.rep.max, tail);
        }
        NODE *body = lower(L, n->u.rep.body, L->rep_cont);
        /* rep_cont_inner reads `f->body` and `f->outer_next` from the
         * runtime stack frame and dispatches them via EVAL — so both
         * are AOT entries. */
        lower_push_entry(L, body);
        lower_push_entry(L, tail);
        return ALLOC_node_re_rep(body, tail, n->u.rep.min, n->u.rep.max,
                                 n->u.rep.greedy ? 1 : 0,
                                 ire_must_consume(n->u.rep.body) ? 1 : (L->q->n_backrefs || ire_has_capture(n->u.rep.body)) ? 2 : 0,
                                 (uint32_t)L->next_branch_id++);
    }
    }
    return tail;
}

/* ------------------------------------------------------------------ */
/* IR free                                                             */
/* ------------------------------------------------------------------ */

static void ire_free(ire_node_t *n) {
    if (!n) return;
    switch (n->kind) {
    case IRE_LIT: free(n->u.lit.bytes); break;
    case IRE_UNICLASS: free(n->u.uni.r); break;
    case IRE_ALT: ire_free(n->u.alt.l); ire_free(n->u.alt.r); break;
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) ire_free(n->u.cat.xs[i]);
        free(n->u.cat.xs);
        break;
    case IRE_REP: ire_free(n->u.rep.body); break;
    case IRE_GROUP: ire_free(n->u.group.body); break;
    case IRE_NCGROUP:
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
    case IRE_ATOMIC:
        ire_free(n->u.nc.body); break;
    case IRE_CONDITIONAL:
        ire_free(n->u.cond.yes);
        ire_free(n->u.cond.no);
        break;
    default: break;
    }
    free(n);
}

/* Apply `map` (old index → new index, 0 = drop) to every group and
 * group reference in the tree.  Dropped groups become plain
 * non-capturing groups. */
static void
ire_renumber(ire_node_t *n, const int *restrict map)
{
    if (!n) return;
    switch (n->kind) {
    case IRE_ALT: ire_renumber(n->u.alt.l, map); ire_renumber(n->u.alt.r, map); break;
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) ire_renumber(n->u.cat.xs[i], map);
        break;
    case IRE_REP: ire_renumber(n->u.rep.body, map); break;
    case IRE_GROUP: {
        ire_node_t *const body = n->u.group.body;
        const int nidx = map[n->u.group.idx];
        ire_renumber(body, map);
        if (nidx == 0) { n->kind = IRE_NCGROUP; n->u.nc.body = body; }
        else           { n->u.group.idx = nidx; }
        break;
    }
    case IRE_NCGROUP:
    case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD:
    case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
    case IRE_ATOMIC: case IRE_ABSENCE:
        ire_renumber(n->u.nc.body, map); break;
    case IRE_CONDITIONAL:
        n->u.cond.idx = map[n->u.cond.idx];
        ire_renumber(n->u.cond.yes, map);
        ire_renumber(n->u.cond.no, map);
        break;
    case IRE_BACKREF:   n->u.backref.idx = map[n->u.backref.idx]; break;
    case IRE_SUBROUTINE: n->u.sub.idx = map[n->u.sub.idx]; break;
    default: break;
    }
}

/* Ruby stops treating plain `(…)` as capturing as soon as the pattern
 * has a named group, and renumbers the named ones 1..N.  Onigmo does
 * this as a post-pass too, which keeps `(?#…)` comments and /x comments
 * from being mistaken for group syntax. */
static void
re_disable_unnamed_captures(re_parser_t *q, ire_node_t *ir)
{
    if (q->n_names == 0 || q->n_groups == 0) return;
    int *const map = (int *)calloc((size_t)q->n_groups + 1, sizeof(int));
    for (int i = 0; i < q->n_names; i++) map[q->name_idx[i]] = 1;
    int next = 0;
    for (int i = 1; i <= q->n_groups; i++) if (map[i]) map[i] = ++next;
    ire_renumber(ir, map);
    for (int i = 0; i < q->n_names; i++) q->name_idx[i] = map[q->name_idx[i]];
    /* groups_by_idx was filled with the old numbering; compact it in
     * place — safe upwards because map[i] <= i. */
    for (int i = 1; i <= q->n_groups && i < q->cap_groups; i++) {
        if (map[i] != 0) q->groups_by_idx[map[i]] = q->groups_by_idx[i];
    }
    for (int i = next + 1; i <= q->n_groups && i < q->cap_groups; i++) q->groups_by_idx[i] = NULL;
    q->n_groups = next;
    free(map);
}

/* ------------------------------------------------------------------ */
/* Node ownership (per-pattern) — see node.c node_allocate.            */
/* ------------------------------------------------------------------ */

astrogre_pattern *astrogre_g_building = NULL;

void
astrogre_pattern_add_node(astrogre_pattern *p, NODE *n)
{
    if (p->n_nodes == p->cap_nodes) {
        p->cap_nodes = p->cap_nodes ? p->cap_nodes * 2 : 32;
        p->nodes = (NODE **)realloc(p->nodes, p->cap_nodes * sizeof(NODE *));
    }
    p->nodes[p->n_nodes++] = n;
}

void
astrogre_own(void *ptr)
{
    astrogre_pattern *const p = astrogre_g_building;
    if (!p || !ptr) return;
    if (p->n_owned == p->cap_owned) {
        p->cap_owned = p->cap_owned ? p->cap_owned * 2 : 8;
        p->owned = (void **)realloc(p->owned, p->cap_owned * sizeof(void *));
    }
    p->owned[p->n_owned++] = ptr;
}

/* Release the parser's named-capture scratch (only when NOT transferred to a
 * pattern — i.e. on a parse error before the transfer). */
static void
re_parser_free_names(re_parser_t *q)
{
    for (int i = 0; i < q->n_names; i++) free(q->names[i]);
    free(q->names);    q->names = NULL;
    free(q->name_idx); q->name_idx = NULL;
    free(q->name_len); q->name_len = NULL;
    q->n_names = 0;
}

/* ------------------------------------------------------------------ */
/* Public entry points                                                 */
/* ------------------------------------------------------------------ */

/* A pattern whose first thing to match is an unbounded multiline `.` run
 * (`.*` / `.*?`, min 0) can never succeed at start s+1 after failing at s:
 * that leading run already covers everything from s onwards.  So the
 * for-each-start-position search loop only has to try ONE position.
 * Without this, `(.*?\r\n)\r\n` over a 1 MB buffer is quadratic — rack's
 * multipart parser hung on exactly that. */
static bool ire_leading_any_run(const ire_node_t *n)
{
    while (n) {
        switch (n->kind) {
          case IRE_CONCAT: if (n->u.cat.n == 0) return false; n = n->u.cat.xs[0]; continue;
          case IRE_GROUP:   n = n->u.group.body; continue;
          case IRE_NCGROUP: n = n->u.nc.body;    continue;
          case IRE_REP:
            return n->u.rep.min == 0 && n->u.rep.max == -1 &&
                   n->u.rep.body && n->u.rep.body->kind == IRE_DOT && n->u.rep.body->u.dot.ml;
          default: return false;
        }
    }
    return false;
}

/* The pattern opens with a non-/m `.*` outside any capture: a failed start s fails at every start up to the next
 * newline too (`.*` from s reaches each of them in the same state), so only s and the starts after a newline are
 * tried (Onigmo's ANCHOR_ANYCHAR_STAR; `/.*x/` on a long line without x was quadratic). */
static bool ire_leading_line_any_run(const ire_node_t *n)
{
    while (n) {
        switch (n->kind) {
          case IRE_CONCAT: if (n->u.cat.n == 0) return false; n = n->u.cat.xs[0]; continue;
          case IRE_NCGROUP: n = n->u.nc.body; continue;
          case IRE_REP:
            return n->u.rep.min == 0 && n->u.rep.max == -1 &&
                   n->u.rep.body && n->u.rep.body->kind == IRE_DOT && !n->u.rep.body->u.dot.ml;
          default: return false;
        }
    }
    return false;
}

/* Onigmo's "never ending recursion" (subexp_inf_recursive_check): every path through a called group
 * reaches a call to it.  0 none, 1 recursion on every path, 2 the same before anything is consumed. */
typedef struct { const re_parser_t *q; int target; bool *busy; } re_inf_t;

static bool re_nullable(const re_inf_t *s, const ire_node_t *n, int depth)
{
    if (n == NULL || depth > 64) return true;
    switch (n->kind) {
    case IRE_ALT: return re_nullable(s, n->u.alt.l, depth + 1) || re_nullable(s, n->u.alt.r, depth + 1);
    case IRE_CONCAT:
        for (size_t i = 0; i < n->u.cat.n; i++) if (!re_nullable(s, n->u.cat.xs[i], depth + 1)) return false;
        return true;
    case IRE_REP: return n->u.rep.min == 0 || re_nullable(s, n->u.rep.body, depth + 1);
    case IRE_GROUP: return re_nullable(s, n->u.group.body, depth + 1);
    case IRE_NCGROUP: case IRE_ATOMIC: return re_nullable(s, n->u.nc.body, depth + 1);
    case IRE_CONDITIONAL: return re_nullable(s, n->u.cond.yes, depth + 1) || re_nullable(s, n->u.cond.no, depth + 1);
    case IRE_SUBROUTINE: {
        const int idx = n->u.sub.idx;
        return idx < 0 || idx >= s->q->cap_groups || s->q->groups_by_idx[idx] == NULL || re_nullable(s, s->q->groups_by_idx[idx], depth + 1);
    }
    case IRE_LIT: return n->u.lit.len == 0;
    case IRE_DOT: case IRE_CLASS: case IRE_UNICLASS: case IRE_GRAPHEME: return false;
    default: return true;
    }
}

static int re_inf_walk(const re_inf_t *s, const ire_node_t *n, bool head)
{
    if (n == NULL) return 0;
    switch (n->kind) {
    case IRE_ALT: { const int a = re_inf_walk(s, n->u.alt.l, head); const int b = re_inf_walk(s, n->u.alt.r, head); return (a == 2 || b == 2) ? 2 : (a < b ? a : b); }
    case IRE_CONCAT: {
        int r = 0;
        for (size_t i = 0; i < n->u.cat.n; i++) {
            const int x = re_inf_walk(s, n->u.cat.xs[i], head);
            if (x == 2) return 2;
            r |= x;
            if (head && !re_nullable(s, n->u.cat.xs[i], 0)) head = false;
        }
        return r;
    }
    case IRE_REP: { const int r = re_inf_walk(s, n->u.rep.body, head); return (r == 1 && n->u.rep.min == 0) ? 0 : r; }
    case IRE_GROUP: {
        const int idx = n->u.group.idx;
        if (idx >= 0 && idx < s->q->cap_groups) {
            if (s->busy[idx]) return 0;
            s->busy[idx] = true;
            const int r = re_inf_walk(s, n->u.group.body, head);
            s->busy[idx] = false;
            return r;
        }
        return re_inf_walk(s, n->u.group.body, head);
    }
    case IRE_NCGROUP: case IRE_ATOMIC: case IRE_LOOKAHEAD: case IRE_NEG_LOOKAHEAD: case IRE_LOOKBEHIND: case IRE_NEG_LOOKBEHIND:
        return re_inf_walk(s, n->u.nc.body, head);
    case IRE_CONDITIONAL: { const int a = re_inf_walk(s, n->u.cond.yes, head); const int b = re_inf_walk(s, n->u.cond.no, head); return (a == 2 || b == 2) ? 2 : (a < b ? a : b); }
    case IRE_SUBROUTINE: {
        const int idx = n->u.sub.idx;
        if (idx == s->target) return head ? 2 : 1;
        if (idx < 0 || idx >= s->q->cap_groups || s->busy[idx] || s->q->groups_by_idx[idx] == NULL) return 0;
        s->busy[idx] = true;
        const ire_node_t *const g = s->q->groups_by_idx[idx];   /* the body: the GROUP node itself would see busy[idx] and stop */
        const int r = re_inf_walk(s, idx > 0 && g->kind == IRE_GROUP ? g->u.group.body : g, head);
        s->busy[idx] = false;
        return r;
    }
    default: return 0;
    }
}

static void re_check_never_ending(re_parser_t *q)
{
    bool *const busy = (bool *)calloc((size_t)q->cap_groups + 1, sizeof(bool));
    for (int idx = 0; idx < q->cap_groups && !q->error; idx++) {
        const ire_node_t *const g = q->groups_by_idx[idx];
        if (g == NULL) continue;
        const re_inf_t s = { q, idx, busy };
        busy[idx] = true;
        const int r = re_inf_walk(&s, idx > 0 && g->kind == IRE_GROUP ? g->u.group.body : g, true);
        busy[idx] = false;
        if (r > 0) re_error(q, "never ending recursion");
    }
    free(busy);
}

/* Message from the most recent failed astrogre_parse.  The library does not
 * print it: `are` reports it to the user, and an embedder (koruby's Regexp)
 * turns it into its own exception message. */
static char astrogre_errmsg[256];
const char *astrogre_last_error(void) { return astrogre_errmsg[0] ? astrogre_errmsg : NULL; }
bool astrogre_last_error_unsupported(void) { return astrogre_unsupported_flag; }

/* Where to try next after an empty match at `pos`: past one character of the pattern's scheme. */
size_t
astrogre_pattern_next_pos(const astrogre_pattern *const p, const char *const str, const size_t len, const size_t pos)
{
    if (pos >= len || p->encoding == AGRE_ENC_ASCII) return pos + 1;
    return pos + agre_sch_adv(p->scheme, (const uint8_t *)str + pos, len - pos);
}

/* `pos` if a character of the pattern's scheme starts there, else where the next one starts (a host that steps
 * a search start by one byte, as rindex does, lands inside a Shift_JIS character). */
size_t
astrogre_pattern_char_ceil(const astrogre_pattern *const p, const char *const str, const size_t len, const size_t pos)
{
    if (pos == 0 || pos >= len || p->encoding != AGRE_ENC_MB || agre_sch_self_sync(p->scheme)) return pos;
    const uint8_t *const u = (const uint8_t *)str;
    const size_t h = nk_scheme_char_head_inline((nk_scheme_t)p->scheme, u, len, pos);
    return h == pos ? pos : h + agre_sch_adv(p->scheme, u + h, len - h);
}

agre_scheme_t
astrogre_flags_scheme(const uint32_t flags)
{
    return (flags & PR_FLAGS_ASCII_8BIT) ? NK_SCHEME_SINGLE_BYTE : NK_SCHEME_UTF_8;
}
const char *astrogre_last_warning(void) { return astrogre_warnmsg[0] ? astrogre_warnmsg : NULL; }
static void astrogre_set_error(const char *msg) { snprintf(astrogre_errmsg, sizeof astrogre_errmsg, "%s", msg); }

NODE *astrogre_rep_cont_singleton(void);  /* defined in match.c */

astrogre_pattern *
astrogre_parse(const char *pat, size_t pat_len, uint32_t flags)
{
    return astrogre_parse_scheme(pat, pat_len, flags, astrogre_flags_scheme(flags));
}

astrogre_pattern *
astrogre_parse_scheme(const char *pat, size_t pat_len, uint32_t flags, const agre_scheme_t scheme)
{
    return astrogre_parse_enc(pat, pat_len, flags, scheme, scheme == NK_SCHEME_SHIFT_JIS ? AGRE_MBENC_SHIFT_JIS
                                                         : scheme == NK_SCHEME_EUC_JP    ? AGRE_MBENC_EUC_JP : AGRE_MBENC_NONE);
}

astrogre_pattern *
astrogre_parse_enc(const char *pat, size_t pat_len, uint32_t flags, const agre_scheme_t scheme, const agre_mbenc_t mbenc)
{
    re_parser_t q = {0};
    astrogre_warnmsg[0] = '\0';
    q.p   = (const uint8_t *)pat;
    q.end = q.p + pat_len;
    q.case_insensitive = (flags & PR_FLAGS_IGNORE_CASE) != 0;
    q.multiline        = (flags & PR_FLAGS_MULTI_LINE)  != 0;
    q.extended         = (flags & PR_FLAGS_EXTENDED)    != 0;
    q.ruby_strict      = (flags & ASTROGRE_PARSE_RUBY_STRICT) != 0;
    astrogre_unsupported_flag = false;
    q.sch = scheme;
    q.encoding = q.sch == NK_SCHEME_SINGLE_BYTE ? AGRE_ENC_ASCII
               : q.sch == NK_SCHEME_UTF_8      ? AGRE_ENC_UTF8 : AGRE_ENC_MB;
    q.mbenc = q.encoding == AGRE_ENC_MB && mbenc >= 0 && mbenc < AGRE_MBENC_N ? mbenc : AGRE_MBENC_NONE;
    if (q_mb_bare(&q) && q.case_insensitive) {
        astrogre_unsupported_flag = true;
        astrogre_set_error("regex parse error: /i in a multibyte encoding");
        return NULL;
    }

    /* Detect leading \A so search loop can early-out on first iteration. */
    /* `\A?` / `\A*` / `\A{0,n}` may repeat the anchor zero times: not anchored then (conservatively any `{`) */
    const bool opt_q = pat_len >= 3 && (pat[2] == '?' || pat[2] == '*' || pat[2] == '{');
    bool anchored_bos = (pat_len >= 2 && pat[0] == '\\' && pat[1] == 'A') && !opt_q;

    ire_node_t *ir = parse_alt(&q);
    /* a /i back-reference compares bytes folding ASCII, and a Shift_JIS second byte may be an ASCII letter */
    if (!q.error && q_mb(&q) && q.case_insensitive && q.n_backrefs > 0) re_unsupported(&q, "/i back-reference in a multibyte encoding");
    /* `\A'|'\z` starts with \A but only its FIRST branch is anchored: the
     * whole pattern still has to be tried at every position ("abc".gsub(/\Aa|c\z/)
     * must replace both ends).  A top-level alternation is never bos-anchored. */
    if (anchored_bos && ir != NULL && ir->kind == IRE_ALT) anchored_bos = false;
    /* A leading \G (StringScanner's anchored scan) matches only at the start position. */
    const bool anchored_g = pat_len >= 2 && pat[0] == '\\' && pat[1] == 'G' && !opt_q && ir != NULL && ir->kind != IRE_ALT;
    /* Numeric references are only checkable now that the group count is
     * final — and a single named group turns them all into errors. */
    if (!q.error && q.used_num_ref) {
        if (q.n_names > 0) re_error(&q, "numbered backref/call is not allowed. (use name)");
        else if (q.max_num_ref > q.n_groups) {
            if (q.max_call_ref == q.max_num_ref) { char nb[64]; snprintf(nb, sizeof nb, "undefined group <%d> reference", q.call_raw); re_error(&q, nb); }
            else re_error(&q, "invalid backref number/name");
        }
    }
    for (int i = 0; i < q.n_fwd && !q.error; i++) {
        int found = -1, hits = 0;
        for (int j = 0; j < q.n_names; j++)
            if (q.name_len[j] == q.fwd_len[i] && memcmp(q.names[j], q.fwd_name[i], q.fwd_len[i]) == 0) { if (hits++ == 0) found = q.name_idx[j]; }
        if (found < 0) re_error_nm(&q, "undefined name <", q.fwd_name[i], q.fwd_name[i] + q.fwd_len[i], "> reference");
        else if (hits > 1) re_error_nm(&q, "multiplex definition name <", q.fwd_name[i], q.fwd_name[i] + q.fwd_len[i], "> call");
        else q.fwd_node[i]->u.sub.idx = found;
    }
    free(q.fwd_node); free(q.fwd_name); free(q.fwd_len);
    if (q.error) {
        astrogre_set_error(q.errbuf);
        ire_free(ir);
        free(q.groups_by_idx); re_parser_free_names(&q);
        return NULL;
    }
    if (q.p != q.end) {
        if (*q.p == ')') astrogre_set_error("regex parse error: unmatched close parenthesis (at offset 0)");
        else { char tb[128]; snprintf(tb, sizeof tb, "regex parse: trailing input at offset %ld", (long)(q.p - (const uint8_t *)pat)); astrogre_set_error(tb); }
        ire_free(ir);
        free(q.groups_by_idx); re_parser_free_names(&q);
        return NULL;
    }

    re_disable_unnamed_captures(&q, ir);

    /* Pre-lower IR rewrites: alt-of-single-bytes → class, etc.  Cheap
     * tree walk that lets the lower pass see structural simplifications
     * (a|b|c) ↦ [abc] without each lower case having to special-case
     * the alt shape. */
    ire_optimize(ir, anchored_g || anchored_bos);

    /* Allocate the pattern up-front and route every node built below onto it
     * (via astrogre_g_building) so astrogre_pattern_free releases the whole AST.
     * The rep_cont singleton is fetched BEFORE arming the hook so it stays
     * globally owned (shared across patterns). */
    lower_ctx_t L = {0};
    L.q = &q;
    L.ci = q.case_insensitive;
    L.enc = q.encoding;
    L.sch = q.sch;
    L.rep_cont = astrogre_rep_cont_singleton();

    astrogre_pattern *p = (astrogre_pattern *)calloc(1, sizeof(*p));
    astrogre_g_building = p;

    re_register_group(&q, 0, ir);   /* `\g<0>` calls the whole pattern */
    if (q.ruby_strict && q.n_subcalls > 0) re_check_never_ending(&q);
    if (q.error) {
        astrogre_set_error(q.errbuf);
        ire_free(ir);
        astrogre_g_building = NULL; free(q.groups_by_idx); re_parser_free_names(&q);
        astrogre_pattern_free(p);
        return NULL;
    }

    NODE *succ = ALLOC_node_re_succ();
    /* Wrap the whole pattern in capture group 0 so the matcher records
     * the final-match span automatically through cap_end. */
    L.has_calls = q.n_subcalls > 0;
    NODE *body = lower(&L, ir, L.has_calls ? ALLOC_node_re_cap_end_rec(0, succ) : ALLOC_node_re_cap_end(0, succ));
    body = L.has_calls ? ALLOC_node_re_cap_start_rec(0, body) : ALLOC_node_re_cap_start(0, body);

    /* Lower may register errors (variable-width lookbehind without
     * fallback, undefined subroutine target).  Bail before building
     * the prefilter so the caller sees a clean parse failure. */
    if (q.error) {
        astrogre_set_error(q.errbuf);
        ire_free(ir);
        free(L.sub_needed);
        astrogre_g_building = NULL; free(q.groups_by_idx); re_parser_free_names(&q);
        astrogre_pattern_free(p);   /* releases the partial AST built so far */
        return NULL;
    }

    /* Build callable subroutine chains for each `\g<…>` reference.
     * Iterate to closure (mutual recursion may register more). */
    NODE **sub_chains = NULL;
    int sub_chains_n = 0;
    if (L.sub_needed) {
        sub_chains_n = L.sub_needed_cap;
        sub_chains = (NODE **)calloc((size_t)sub_chains_n, sizeof(NODE *));
        bool any_new = true;
        while (any_new && !q.error) {
            any_new = false;
            const int snapshot_cap = L.sub_needed_cap;
            for (int idx = 0; idx < snapshot_cap; idx++) {
                if (!L.sub_needed[idx] || sub_chains[idx]) continue;
                ire_node_t *const target = q.groups_by_idx[idx];
                if (!target) continue;
                NODE *const ret = ALLOC_node_re_sub_return();
                sub_chains[idx] = lower(&L, target, ret);
                /* node_re_subroutine_call dispatches the chain head it
                 * looked up in `c->sub_chains[idx]` via EVAL — entry. */
                lower_push_entry(&L, sub_chains[idx]);
                any_new = true;
            }
            if (L.sub_needed_cap > sub_chains_n) {
                sub_chains = (NODE **)realloc(sub_chains, sizeof(NODE *) * (size_t)L.sub_needed_cap);
                for (int i = sub_chains_n; i < L.sub_needed_cap; i++) sub_chains[i] = NULL;
                sub_chains_n = L.sub_needed_cap;
            }
        }
        if (q.error) {
            astrogre_set_error(q.errbuf);
            free(sub_chains);
            free(L.sub_needed);
            ire_free(ir);
            astrogre_g_building = NULL; free(q.groups_by_idx); re_parser_free_names(&q);
            free(L.entries);
            astrogre_pattern_free(p);   /* releases the AST built so far */
            return NULL;
        }
    }

    /* Pick the right wrapper based on what the IR analysis turned up.
     * Order from most specific / fastest to least:
     *
     *   memmem       (>= 4-byte literal prefix, no /i)
     *   memchr       (>= 1-byte literal prefix, no /i)
     *   range scan   (single contiguous-range class as first thing)
     *   plain        (everything else)
     *
     * The specialiser bakes the prefix bytes / first-byte constants
     * / lo-hi into the resulting SD; for the SIMD variants, those
     * constants become the AVX2 set1 immediates so the scan loop is
     * a tight `vmovdqu / vpsubusb / vpminub / vpcmpeqb / vpmovmskb`. */
    fixed_prefix_t fp = {0};
    bool consumes = false;
    ire_collect_prefix(ir, &fp, &consumes);
    NODE *root;
    ac_t *ac_handle = NULL;       /* set when AC scan is selected */
    uint32_t a = anchored_bos ? 1 : 0;
    if (!a && ire_leading_any_run(ir)) a = 2;   /* leading `.*` → one start position is enough */

    /* Try AC build up-front when the leading edge is alt-of-literals
     * that won't fit in the 8-entry byteset (or the literals share
     * prefixes so AC's structural filter beats byteset's per-byte
     * one).  We stash the result and consult it inside the cascade
     * below.  For "few literals with distinct first bytes" — e.g.
     * `ERROR|WARN|FATAL` — the SIMD byteset wins over AC's scalar
     * loop, so byteset takes priority. */
    if (!fp.ci) {
        const char **lits = NULL;
        uint32_t    *lens = NULL;
        int          n_lits = 0;
        bool         all_ci = false;
        if (ire_collect_leading_alt_lits(ir, &lits, &lens, &n_lits, &all_ci)
            && n_lits >= 2 && !all_ci) {
            uint32_t min_len = lens[0];
            for (int i = 1; i < n_lits; i++) if (lens[i] < min_len) min_len = lens[i];
            if (min_len >= 2) {
                ac_handle = astrogre_ac_build(lits, lens, n_lits);
            }
        }
        free(lits);
        free(lens);
    }

    if (q.encoding == AGRE_ENC_MB && !agre_sch_self_sync(q.sch)) {
        /* second bytes may look like first bytes: no byte prefilter, start only at character heads */
        uint64_t fb[4] = {0, 0, 0, 0};
        root = anchored_g ? ALLOC_node_grep_search(body, 2)
             : (!a && ire_leading_line_any_run(ir)) ? ALLOC_node_grep_search_g(body, 3, q.sch)
             : !a && ire_first_bytes_mb(ir, fb) ? ALLOC_node_grep_search_g_first(body, q.sch, fb[0], fb[1], fb[2], fb[3])
             : ALLOC_node_grep_search_g(body, a, q.sch);
        if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }
    }
    else if (anchored_g) {                                   /* one attempt at c->pos: no prefilter scan */
        root = ALLOC_node_grep_search(body, 2);
        if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }
    }
    else if (!a && ire_leading_line_any_run(ir)) {      /* leading non-/m `.*`: c->pos and each line start */
        root = ALLOC_node_grep_search(body, 3);
        if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }
    }
    else if (consumes && !fp.ci && fp.len >= 4) {
        char *needle = (char *)malloc(fp.len + 1);
        memcpy(needle, fp.bytes, fp.len); needle[fp.len] = 0;
        astrogre_own(needle);                          /* node-owned → freed in astrogre_pattern_free */
        root = ALLOC_node_grep_search_memmem(body, needle, (uint32_t)fp.len, a);
        if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }  /* memmem wins */
    }
    else if (consumes && !fp.ci && fp.len >= 1) {
        root = ALLOC_node_grep_search_memchr(body, (uint32_t)(uint8_t)fp.bytes[0], a);
        if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }
    }
    else {
        /* Try byteset (small first-byte set, e.g. alt-led patterns). */
        uint8_t bset[8]; int bset_n = 0;
        bool have_byteset = ire_collect_first_byte_set(ir, bset, &bset_n) && bset_n > 0;

        ire_node_t *cls = ire_first_class(ir);
        uint8_t lo = 0, hi = 0;
        bool have_range = cls && bm_is_single_range(cls->u.cls.bm, &lo, &hi);

        if (have_byteset && bset_n <= 8 &&
            /* Prefer range scan when there's only a single contiguous
             * range; range gets one cmp/iter vs N=8 cmps for byteset. */
            !(have_range && (uint32_t)(hi - lo + 1) == (uint32_t)bset_n)) {
            uint64_t packed = 0;
            for (int i = 0; i < bset_n; i++) packed |= ((uint64_t)bset[i]) << (i * 8);
            root = ALLOC_node_grep_search_byteset(body, packed, (uint32_t)bset_n, a);
            if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }
        }
        else if (have_range) {
            root = ALLOC_node_grep_search_range(body, (uint32_t)lo, (uint32_t)hi, a);
            if (ac_handle) { astrogre_ac_free(ac_handle); ac_handle = NULL; }
        }
        /* AC fills the slot above the byteset's 8-byte cliff:
         * patterns whose literals collectively need >= 9 distinct
         * first bytes (e.g. a 12-way alternation).  Build was done
         * up-front; if `ac_handle` is set here, no other prefilter
         * fired. */
        else if (ac_handle) {
            root = ALLOC_node_grep_search_ac(body, (void *)ac_handle, a);
        }
        else if (cls) {
            /* First thing is a class but not a single contiguous range
             * (e.g. \w == [A-Za-z0-9_], or any other multi-region
             * class).  Use Truffle-style PSHUFB SIMD scan. */
            uint64_t tt[4];
            build_truffle_tables(cls->u.cls.bm, tt);
            root = ALLOC_node_grep_search_class_scan(body, tt[0], tt[1], tt[2], tt[3], a);
        }
        else if (q.encoding == AGRE_ENC_UTF8) {
            /* no first-byte filter: start only at character heads, or `.{3}` and `(?!x)` match inside a character */
            root = ALLOC_node_grep_search_g(body, a, q.sch);
        }
        else {
            root = ALLOC_node_grep_search(body, a);
        }
    }

    int n_groups = q.n_groups;
    /* Compute memo eligibility BEFORE we free the IR — the walk reads
     * the same kind/union we're about to release. */
    const bool memo_eligible = ire_memo_eligible(ir, q.encoding);
    ire_free(ir);

    /* `p` was allocated up-front (nodes routed onto it); fill in the rest. */
    astrogre_g_building = NULL;         /* end of node-ownership window */
    p->root = root;
    p->n_groups = n_groups;
    p->case_insensitive = q.case_insensitive;
    p->multiline = q.multiline;
    p->encoding = q.encoding;
    p->scheme = q.sch;
    p->anchored_bos = anchored_bos;
    p->pat = (char *)malloc(pat_len + 1);
    memcpy(p->pat, pat, pat_len);
    p->pat[pat_len] = 0;

    /* Transfer ownership of named-capture table + subroutine chains. */
    p->group_names    = q.names;
    p->group_name_idx = q.name_idx;
    p->group_name_len = q.name_len;
    p->n_named        = q.n_names;
    p->sub_chains     = sub_chains;
    p->sub_chains_n   = sub_chains_n;
    /* MatchCache memo metadata.  n_branches counts every ALT and REP
     * node lower assigned an id to.  memo_eligible is the static
     * verdict — false locks the cache off for this pattern. */
    p->n_branches     = L.next_branch_id;
    p->memo_eligible  = memo_eligible;
    /* Aho-Corasick automaton (NULL if not used).  Pattern owns the
     * heap allocation; freed in astrogre_pattern_free. */
    p->ac = (void *)ac_handle;

    /* AOT entries: take ownership of the list `lower` accumulated
     * (rep body/outer_next, sub_call outer_next, sub_chain heads) and
     * append the pattern root.  These are the nodes astro_cs_compile
     * needs to register as public extern SDs. */
    p->entries     = L.entries;
    p->n_entries   = L.n_entries;
    p->entries_cap = L.entries_cap;
    /* Push root last; aot_compile iterates in order. */
    if (p->n_entries >= p->entries_cap) {
        p->entries_cap = p->entries_cap ? p->entries_cap * 2 : 8;
        p->entries = (NODE **)realloc(p->entries, sizeof(NODE *) * (size_t)p->entries_cap);
    }
    p->entries[p->n_entries++] = p->root;

    free(L.sub_needed);
    free(q.groups_by_idx);             /* parse-time \g<> resolution scratch (not owned by p) */
    return p;
}

astrogre_pattern *
astrogre_parse_fixed(const char *bytes, size_t len, uint32_t flags)
{
    return astrogre_parse_fixed_scheme(bytes, len, flags, astrogre_flags_scheme(flags));
}

astrogre_pattern *
astrogre_parse_fixed_scheme(const char *bytes, size_t len, uint32_t flags, const agre_scheme_t sch)
{
    bool ci = (flags & PR_FLAGS_IGNORE_CASE) != 0;
    agre_encoding_t enc = sch == NK_SCHEME_SINGLE_BYTE ? AGRE_ENC_ASCII : sch == NK_SCHEME_UTF_8 ? AGRE_ENC_UTF8 : AGRE_ENC_MB;
    astrogre_unsupported_flag = false;
    if (enc == AGRE_ENC_MB && ci) {
        astrogre_unsupported_flag = true;
        astrogre_set_error("regex parse error: /i in a multibyte encoding");
        return NULL;
    }

    /* Pre-fold for /i so the matcher's CI compare is asymmetric. */
    char *buf = (char *)malloc(len + 1);
    memcpy(buf, bytes, len);
    buf[len] = 0;
    if (ci) {
        for (size_t i = 0; i < len; i++) {
            uint8_t b = (uint8_t)buf[i];
            if (b >= 'A' && b <= 'Z') buf[i] = (char)(b + 32);
        }
    }

    astrogre_pattern *p = (astrogre_pattern *)calloc(1, sizeof(*p));
    astrogre_g_building = p;             /* own the nodes + lit bytes built below */
    astrogre_own(buf);

    NODE *succ = ALLOC_node_re_succ();
    NODE *cap_end = ALLOC_node_re_cap_end(0, succ);
    NODE *lit = ci ? ALLOC_node_re_lit_ci(buf, (uint32_t)len, cap_end)
                   : ALLOC_node_re_lit   (buf, (uint32_t)len, cap_end);
    NODE *body = ALLOC_node_re_cap_start(0, lit);
    NODE *root = enc == AGRE_ENC_MB && !agre_sch_self_sync(sch) ? ALLOC_node_grep_search_g(body, 0, sch)
                                                                : ALLOC_node_grep_search(body, 0);

    astrogre_g_building = NULL;
    p->root = root;
    p->n_groups = 0;
    p->case_insensitive = ci;
    p->multiline = false;
    p->encoding = enc;
    p->scheme = sch;
    p->anchored_bos = false;
    p->fixed_string = true;
    p->pat = (char *)malloc(len + 1);
    memcpy(p->pat, bytes, len);
    p->pat[len] = 0;
    return p;
}

astrogre_pattern *
astrogre_parse_literal(const char *src, size_t len)
{
    /* /pat/flags */
    if (len < 2 || src[0] != '/') {
        fprintf(stderr, "astrogre: expected /pat/flags syntax\n");
        return NULL;
    }
    size_t i = 1;
    while (i < len && src[i] != '/') {
        if (src[i] == '\\' && i + 1 < len) i++;
        i++;
    }
    if (i >= len) {
        fprintf(stderr, "astrogre: missing closing /\n");
        return NULL;
    }
    size_t pat_start = 1, pat_end = i;
    uint32_t flags = 0;
    for (size_t j = i + 1; j < len; j++) {
        switch (src[j]) {
        case 'i': flags |= PR_FLAGS_IGNORE_CASE; break;
        case 'm': flags |= PR_FLAGS_MULTI_LINE; break;
        case 'x': flags |= PR_FLAGS_EXTENDED; break;
        case 'n': flags |= PR_FLAGS_ASCII_8BIT; break;
        case 'u': flags |= PR_FLAGS_UTF_8; break;
        default: break;
        }
    }
    return astrogre_parse(src + pat_start, pat_end - pat_start, flags);
}

void
astrogre_pattern_free(astrogre_pattern *p)
{
    if (!p) return;
    free(p->pat);
    for (int i = 0; i < p->n_named; i++) free(p->group_names[i]);
    free(p->group_names);
    free(p->group_name_idx);
    free(p->group_name_len);
    free(p->sub_chains);  /* pointer array; the chain nodes are in p->nodes */
    free(p->entries);     /* pointer array; the nodes are in p->nodes */
    astrogre_ac_free((ac_t *)p->ac);
    /* Release the AST this pattern owns: node-owned buffers first, then every
     * node recorded during the build (each once — no traversal/dedup needed). */
    for (size_t i = 0; i < p->n_owned; i++) free(p->owned[i]);
    free(p->owned);
    for (size_t i = 0; i < p->n_nodes; i++) free(p->nodes[i]);
    free(p->nodes);
    free(p);
}

int astrogre_pattern_n_named(const astrogre_pattern *p) { return p ? p->n_named : 0; }

const char *
astrogre_pattern_named_at(const astrogre_pattern *p, int i, int *out_idx)
{
    if (!p || i < 0 || i >= p->n_named) return NULL;
    if (out_idx) *out_idx = p->group_name_idx[i];
    return p->group_names[i];
}

size_t
astrogre_pattern_named_len(const astrogre_pattern *p, int i)
{
    return (!p || i < 0 || i >= p->n_named) ? 0 : p->group_name_len[i];
}

const char *
astrogre_pattern_source(const astrogre_pattern *p, size_t *out_len)
{
    if (!p || !p->pat) { if (out_len) *out_len = 0; return NULL; }
    if (out_len) *out_len = strlen(p->pat);
    return p->pat;
}

bool astrogre_pattern_case_insensitive(const astrogre_pattern *p) { return p && p->case_insensitive; }
bool astrogre_pattern_multiline(const astrogre_pattern *p)        { return p && p->multiline; }

uint64_t
astrogre_pattern_hash(astrogre_pattern *p)
{
    if (!p || !p->root) return 0;
    return (uint64_t)HASH(p->root);
}

bool
astrogre_pattern_has_prefilter(astrogre_pattern *p)
{
    if (!p || !p->root) return false;
    const char *name = p->root->head.kind->default_dispatcher_name;
    if (!name) return false;
    return strcmp(name, "DISPATCH_node_grep_search_memchr")     == 0
        || strcmp(name, "DISPATCH_node_grep_search_memmem")     == 0
        || strcmp(name, "DISPATCH_node_grep_search_byteset")    == 0
        || strcmp(name, "DISPATCH_node_grep_search_range")      == 0
        || strcmp(name, "DISPATCH_node_grep_search_class_scan") == 0
        || strcmp(name, "DISPATCH_node_grep_search_ac")         == 0;
}

bool
astrogre_pattern_pure_literal(astrogre_pattern *p,
                               const char **out_bytes, size_t *out_len)
{
    if (!p || !p->root) return false;
    NODE *root = p->root;
    const char *root_name = root->head.kind->default_dispatcher_name;
    if (!root_name) return false;

    NODE *body = NULL;
    const char *needle = NULL;
    size_t needle_len = 0;

    if (strcmp(root_name, "DISPATCH_node_grep_search_memmem") == 0) {
        if (root->u.node_grep_search_memmem.anchored_bos) return false;
        body = root->u.node_grep_search_memmem.body;
        needle = root->u.node_grep_search_memmem.prefix;
        needle_len = root->u.node_grep_search_memmem.prefix_len;
    } else if (strcmp(root_name, "DISPATCH_node_grep_search_memchr") == 0) {
        if (root->u.node_grep_search_memchr.anchored_bos) return false;
        body = root->u.node_grep_search_memchr.body;
        /* needle filled in from the inner lit node below */
    } else if (strcmp(root_name, "DISPATCH_node_grep_search") == 0) {
        /* -F mode: astrogre_parse_fixed builds the plain search loop
         * directly (no prefix detection).  The literal still lives
         * in the inner lit node and the shape is otherwise identical,
         * so the count-lines AST rewrite applies. */
        if (root->u.node_grep_search.anchored_bos) return false;
        body = root->u.node_grep_search.body;
        /* needle filled in from the inner lit node below */
    } else {
        return false;
    }

    /* body must be cap_start(0, ...) */
    if (strcmp(body->head.kind->default_dispatcher_name,
               "DISPATCH_node_re_cap_start") != 0) return false;
    if (body->u.node_re_cap_start.idx != 0) return false;
    NODE *lit = body->u.node_re_cap_start.next;

    /* lit must be node_re_lit (not lit_ci) */
    if (strcmp(lit->head.kind->default_dispatcher_name,
               "DISPATCH_node_re_lit") != 0) return false;
    if (needle == NULL) {
        needle     = lit->u.node_re_lit.bytes;
        needle_len = lit->u.node_re_lit.len;
    }

    /* lit's next must be cap_end(0, ...) */
    NODE *cap_end = lit->u.node_re_lit.next;
    if (strcmp(cap_end->head.kind->default_dispatcher_name,
               "DISPATCH_node_re_cap_end") != 0) return false;
    if (cap_end->u.node_re_cap_end.idx != 0) return false;

    /* cap_end's next must be node_re_succ (the terminator) */
    NODE *succ = cap_end->u.node_re_cap_end.next;
    if (strcmp(succ->head.kind->default_dispatcher_name,
               "DISPATCH_node_re_succ") != 0) return false;

    if (out_bytes) *out_bytes = needle;
    if (out_len)   *out_len   = needle_len;
    return true;
}

extern void astro_cs_compile(NODE *entry, const char *file);
extern bool astro_cs_build_ok(const char *extra_cflags);
extern bool astro_cs_reload_ok(void);
extern bool astro_cs_load(NODE *n, const char *file);
extern void astrogre_reload_all_dispatchers(void);
extern NODE *astrogre_rep_cont_singleton(void);

long
astrogre_pattern_count_lines(astrogre_pattern *p, const char *str, size_t len)
{
    if (!p) return -1;
    if (!p->count_lines_root) {
        const char *needle;
        size_t needle_len;
        if (!astrogre_pattern_pure_literal(p, &needle, &needle_len)) return -1;
        if (needle_len == 0) return -1;
        /* Body chain for `-c PURE_LITERAL`:
         *
         *   count → lineskip → continue
         *
         * Scanner verifies the literal via dual-byte filter + memcmp,
         * dispatches body at each match.  count++ increments
         * c->count_result, lineskip advances c->pos past the next \n,
         * continue returns 2 to signal "scanner: resume from c->pos".
         *
         * The needle pointer points into the existing AST's lit node
         * and is stable for the pattern's lifetime; no copy needed. */
        NODE *cont    = ALLOC_node_action_continue();
        NODE *skip    = ALLOC_node_action_lineskip(cont);
        NODE *counter = ALLOC_node_action_count(skip);
        p->count_lines_root = ALLOC_node_scan_lit_dual_byte(counter, needle, (uint32_t)needle_len);
        /* Pick up any code-store SDs that may already be loaded for
         * these structural hashes (e.g. from a previous --aot-compile
         * run).  Each node in the chain is registered, so cs_load on
         * each keeps things consistent. */
        astro_cs_load(p->count_lines_root, NULL);
        astro_cs_load(counter, NULL);
        astro_cs_load(skip, NULL);
        astro_cs_load(cont, NULL);
    }

    CTX *const c = __builtin_alloca(agre_ctx_size(1, false));   /* a pure literal: \0 only */
    c->str = (const uint8_t *)str;
    c->str_len = len;
    c->pos = 0;
    c->case_insensitive = p->case_insensitive;
    c->multiline = p->multiline;
    c->encoding = p->encoding;
    c->n_groups = p->n_groups;
    c->rep_top = NULL;
    c->rep_cont_sentinel = NULL;
    c->count_result = 0;
    EVAL(c, p->count_lines_root);
    return c->count_result;
}

long
astrogre_pattern_print_lines(astrogre_pattern *p, const char *str, size_t len,
                              const char *fname, FILE *out, uint32_t emit_opts)
{
    if (!p) return -1;
    if (p->print_lines_root && p->print_lines_opts != emit_opts) {
        /* opts changed (rare — usually fixed for the whole CLI run);
         * the framework can't reuse the SD because emit_opts is part of
         * the structural hash.  Drop the cached root and rebuild. */
        p->print_lines_root = NULL;
    }
    if (!p->print_lines_root) {
        const char *needle;
        size_t needle_len;
        if (!astrogre_pattern_pure_literal(p, &needle, &needle_len)) return -1;
        if (needle_len == 0) return -1;
        /* Body: count → emit_match_line(needle_len, opts) → lineskip → continue.
         * `count` lets the caller read the matching-line total back via
         * c->count_result; emit prints; lineskip jumps past the matched
         * line so the scanner's next chunk starts at the next line. */
        NODE *cont    = ALLOC_node_action_continue();
        NODE *skip    = ALLOC_node_action_lineskip(cont);
        NODE *emit    = ALLOC_node_action_emit_match_line(skip, (uint32_t)needle_len, emit_opts);
        NODE *counter = ALLOC_node_action_count(emit);
        p->print_lines_root = ALLOC_node_scan_lit_dual_byte(counter, needle, (uint32_t)needle_len);
        p->print_lines_opts = emit_opts;
        astro_cs_load(p->print_lines_root, NULL);
        astro_cs_load(counter, NULL);
        astro_cs_load(emit, NULL);
        astro_cs_load(skip, NULL);
        astro_cs_load(cont, NULL);
    }

    CTX *const c = __builtin_alloca(agre_ctx_size(1, false));   /* a pure literal: \0 only */
    c->str = (const uint8_t *)str;
    c->str_len = len;
    c->pos = 0;
    c->case_insensitive = p->case_insensitive;
    c->multiline = p->multiline;
    c->encoding = p->encoding;
    c->n_groups = p->n_groups;
    c->rep_top = NULL;
    c->rep_cont_sentinel = NULL;
    c->count_result = 0;
    c->fname = fname;
    c->out = out;
    c->lineno = 0;
    c->lineno_pos = 0;
    EVAL(c, p->print_lines_root);
    return c->count_result;
}

/* Write the SD sources of every entry of p into the code store (astro_cs_compile).  The count_lines variant of a
 * pure-literal pattern is built here so it is among them. */
void
astrogre_pattern_aot_emit(astrogre_pattern *p, bool verbose)
{
    if (!p || !p->root) return;
    if (verbose) {
        fprintf(stderr, "astrogre: cs_compile h=%016lx /%s/\n",
                (unsigned long)HASH(p->root), p->pat ? p->pat : "");
    }
    /* Any nodes built lazily below (count_lines variant) belong to this pattern. */
    astrogre_g_building = p;

    /* Register every node that's dispatched at runtime via the generic
     * EVAL(c, X) macro (i.e. its dispatcher is read indirectly from a
     * stack frame, CTX field, or pattern-scoped pointer).  Each gets
     * its own SD_<hash>.c with the node as the public entry, so
     * astro_cs_load can dlsym it and patch the dispatcher.  Nodes
     * dispatched via EVAL_ARG (parameter-borne dispatcher value, the
     * case ASTroGen's specialiser can constant-fold) are NOT entries —
     * they get inlined into their parent SD as `static inline _INL`.
     *
     * The list was collected at IR-lower time in lower_push_entry —
     * see `lower_ctx_t::entries`.  We just iterate it here.  rep body /
     * outer_next, subroutine_call outer_next, sub_chain heads, and the
     * pattern root are all covered. */
    for (int i = 0; i < p->n_entries; i++) {
        astro_cs_compile(p->entries[i], NULL);
    }

    /* The rep_cont sentinel is a process-wide singleton: every rep in
     * every pattern dispatches through it.  Register once per AOT run
     * (cs_compile is idempotent on hash). */
    astro_cs_compile(astrogre_rep_cont_singleton(), NULL);

    /* If the pattern is pure-literal-shaped, also pre-build and bake
     * the count_lines variant — the CLI's `-c PURE_LITERAL` path picks
     * it up.  Done eagerly here so AOT compile catches it; otherwise
     * the lazy build in astrogre_pattern_count_lines would happen
     * after cs_build and miss the SD. */
    {
        const char *needle;
        size_t needle_len;
        if (astrogre_pattern_pure_literal(p, &needle, &needle_len) && needle_len > 0
            && !p->count_lines_root) {
            NODE *cont    = ALLOC_node_action_continue();
            NODE *skip    = ALLOC_node_action_lineskip(cont);
            NODE *counter = ALLOC_node_action_count(skip);
            p->count_lines_root = ALLOC_node_scan_lit_dual_byte(counter, needle, (uint32_t)needle_len);
            if (verbose) {
                fprintf(stderr, "astrogre: cs_compile h=%016lx (count_lines)\n",
                        (unsigned long)HASH(p->count_lines_root));
            }
            astro_cs_compile(p->count_lines_root, NULL);
        }
    }
    astrogre_g_building = NULL;
}

/* Swap the dispatchers of p's nodes to the SDs the process can see (all.so or a static table).  True iff every
 * entry got one. */
bool
astrogre_pattern_aot_bind(astrogre_pattern *p, bool verbose)
{
    if (!p || !p->root) return true;
    size_t hits = 0;
    for (size_t i = 0; i < p->n_nodes; i++) hits += astro_cs_load(p->nodes[i], NULL);
    astrogre_reload_all_dispatchers();
    if (verbose) fprintf(stderr, "astrogre: cs_load hit=%zu/%zu\n", hits, p->n_nodes);
    for (int i = 0; i < p->n_entries; i++) if (!p->entries[i]->head.flags.is_specialized) return false;
    return true;
}

bool
astrogre_pattern_aot_compile(astrogre_pattern *p, bool verbose)
{
    if (!p || !p->root) return true;
    astrogre_pattern_aot_emit(p, verbose);
#ifndef AGRE_NARAKU_INC
#define AGRE_NARAKU_INC "."
#endif
    /* Bind right away so this very run uses the SDs (the inner nodes' dispatchers were fixed at allocation). */
    if (!astro_cs_build_ok("-I" AGRE_NARAKU_INC) || !astro_cs_reload_ok()) return false;
    (void)astrogre_pattern_aot_bind(p, verbose);
    return true;
}
