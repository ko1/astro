/* The characters of the legacy multi-byte encodings (Shift_JIS, EUC-JP, GBK, Big5, ...): astrogre's schemes
 * (agre_scheme.h; koruby never names naraku's), except the few where naraku splits the bytes otherwise than
 * CRuby (Big5-HKSCS, Big5-UAO, Emacs-Mule: CRuby's tables in enc_trans.h).  tools/cmp_mb_scheme.c checks
 * these answers against CRuby's tables of every encoding. */
#ifndef KORB_ENC_MB_H
#define KORB_ENC_MB_H 1
#include <stdbool.h>
#include <stdint.h>
#include <strings.h>
#include "../../astrogre/agre_scheme.h"
#include "enc_trans.h"

/* 0: none; 1..KORB_MB_TRANS-1: an astrogre scheme + 1; KORB_MB_TRANS + i: korb_enc_trans_tab[i] */
typedef uint8_t korb_mb_t;
#define KORB_MB_TRANS  0x80u
#define KORB_MB_SJIS   ((korb_mb_t)(AGRE_SCH_SHIFT_JIS + 1))
#define KORB_MB_EUC_JP ((korb_mb_t)(AGRE_SCH_EUC_JP + 1))
_Static_assert(AGRE_SCH_COUNT < KORB_MB_TRANS, "a scheme + 1 fits below KORB_MB_TRANS");

static inline korb_mb_t korb_mb_by_name(const char *const nm) {
    if (nm == NULL) return 0;
    for (size_t i = 0; i < sizeof korb_enc_trans_tab / sizeof korb_enc_trans_tab[0]; i++)
        if (strcasecmp(nm, korb_enc_trans_tab[i].name) == 0) return (korb_mb_t)(KORB_MB_TRANS + i);
    const agre_scheme_t s = agre_sch_by_name(nm);
    return s == AGRE_SCH_NONE ? 0 : (korb_mb_t)(s + 1);
}
/* CRuby's table walk: > 0 a valid character; < 0 an invalid run of that many bytes
 * (the prefix before the byte that broke it, at least 1; a truncated tail as a whole). */
static inline int32_t korb_enc_trans_len(const signed char (*const trans)[256], const unsigned char *restrict p,
                                         const uint32_t i, const uint32_t n) {
    int s = 0;
    for (uint32_t k = i; k < n; k++) {
        s = trans[s][p[k]];
        if (s == -1) return (int32_t)(k - i + 1);
        if (s == -2) return -(int32_t)(k > i ? k - i : 1);
    }
    return -(int32_t)(n - i);
}
static inline int korb_enc_trans_precise(const signed char (*const trans)[256], const unsigned char *const p, const uint32_t len) {
    int st = 0;
    for (uint32_t k = 0; k < len; k++) {
        st = trans[st][p[k]];
        if (st == -1) return (int)k + 1;
        if (st == -2) return -1;
    }
    return 0;
}
static inline __attribute__((always_inline)) int32_t
korb_mb_len_k(const korb_mb_t k, const unsigned char *restrict p, const uint32_t i, const uint32_t n) {
    if (__builtin_expect(k >= KORB_MB_TRANS, 0)) return korb_enc_trans_len(korb_enc_trans_tab[k - KORB_MB_TRANS].trans, p, i, n);
    return agre_sch_unit(k - 1u, p + i, n - i);
}
/* The character at p[i] (i < n): as korb_enc_trans_len.  k != 0. */
static int32_t korb_mb_len(const korb_mb_t k, const unsigned char *restrict p, const uint32_t i, const uint32_t n) {
    switch (k) {   /* a constant scheme folds naraku's dispatch */
    case KORB_MB_SJIS: return korb_mb_len_k(KORB_MB_SJIS, p, i, n);
    case KORB_MB_EUC_JP: return korb_mb_len_k(KORB_MB_EUC_JP, p, i, n);
    default: return korb_mb_len_k(k, p, i, n);
    }
}
/* rb_enc_precise_mbclen: > 0 a character of that length, 0 more bytes needed, -1 invalid.  k != 0. */
static inline int korb_mb_precise(const korb_mb_t k, const unsigned char *const p, const uint32_t len) {
    if (k >= KORB_MB_TRANS) return korb_enc_trans_precise(korb_enc_trans_tab[k - KORB_MB_TRANS].trans, p, len);
    return agre_sch_precise(k - 1u, p, len);
}
static inline __attribute__((always_inline)) bool
korb_mb_valid_k(const korb_mb_t k, const unsigned char *restrict p, const uint32_t n) {
    if (k < KORB_MB_TRANS) return agre_sch_valid(k - 1u, p, n);
    for (uint32_t i = 0; i < n; ) {
        const int32_t l = korb_enc_trans_len(korb_enc_trans_tab[k - KORB_MB_TRANS].trans, p, i, n);
        if (l < 0) return false;
        i += (uint32_t)l;
    }
    return true;
}
static bool korb_mb_valid(const korb_mb_t k, const unsigned char *restrict p, const uint32_t n) {
    switch (k) {
    case KORB_MB_SJIS: return korb_mb_valid_k(KORB_MB_SJIS, p, n);
    case KORB_MB_EUC_JP: return korb_mb_valid_k(KORB_MB_EUC_JP, p, n);
    default: return korb_mb_valid_k(k, p, n);
    }
}
/* Bytes to step at p[i]: the character, or one byte of a broken one (rb_enc_mbclen). */
static inline uint32_t korb_mb_adv(const korb_mb_t k, const unsigned char *restrict p, const uint32_t i, const uint32_t n) {
    const int32_t l = korb_mb_len(k, p, i, n);
    return l > 0 ? (uint32_t)l : 1u;
}
#endif
