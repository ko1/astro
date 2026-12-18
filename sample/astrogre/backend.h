#ifndef ASTROGRE_BACKEND_H
#define ASTROGRE_BACKEND_H 1

/*
 * Backend abstraction for the regex matcher.
 *
 * The grep CLI talks only to this interface; concrete implementations
 * live in backend_astrogre.c (the in-house engine) and backend_onigmo.c
 * (Onigmo via onigmo.h, gated on USE_ONIGMO).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct backend_pattern backend_pattern_t;

typedef enum {
    BACKEND_ASTROGRE = 0,
    BACKEND_ONIGMO   = 1,
} backend_kind_t;

typedef struct backend_match {
    bool matched;
    size_t start;   /* byte offset of overall match */
    size_t end;
} backend_match_t;

typedef struct backend_flags {
    bool case_insensitive;
    bool multiline;
    bool extended;
    bool fixed_string;   /* -F */
    bool ascii_8bit;     /* --encoding=ascii.  Default (false) = UTF-8. */
    int  mbenc;          /* agre_mbenc_t of --encoding=sjis|windows-31j|euc-jp, -1: none (the pattern is already in it) */
} backend_flags_t;

/* Backend ops table — populated per implementation, picked at runtime. */
typedef struct backend_ops {
    const char *name;
    backend_pattern_t *(*compile)(const char *pat, size_t len, backend_flags_t flags);
    bool               (*search)  (backend_pattern_t *p, const char *str, size_t len, backend_match_t *out);
    bool               (*search_from)(backend_pattern_t *p, const char *str, size_t len, size_t start, backend_match_t *out);
    void               (*free)    (backend_pattern_t *p);
    /* Optional: drive AOT-compile of this pattern.  NULL means the
     * backend doesn't participate in ASTro's code store (Onigmo). */
    bool               (*aot_compile)(backend_pattern_t *p, bool verbose);   /* false: the bake failed */
    void               (*aot_emit)(backend_pattern_t *p, bool verbose);      /* are --build: SD sources only */
    bool               (*aot_bind)(backend_pattern_t *p, bool verbose);      /* false: an entry has no SD */
    /* True iff the backend's compiled pattern has a fast scan
     * primitive (so whole-file mmap is worthwhile).  NULL → assume
     * yes (Onigmo always has internal optimisation). */
    bool               (*has_fast_scan)(backend_pattern_t *p);
} backend_ops_t;

extern const backend_ops_t backend_astrogre_ops;
#ifdef USE_ONIGMO
extern const backend_ops_t backend_onigmo_ops;
#endif

#endif
