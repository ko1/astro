/* agre_scheme.h — character boundaries of an encoding, as naraku's schemes
 * (vendor/naraku, unmodified).  `s` is an nk_scheme_t value held as uint32_t
 * so it can be a node operand; with `s` a constant every switch below folds. */
#ifndef AGRE_SCHEME_H
#define AGRE_SCHEME_H 1

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <naraku/scheme.h>

typedef uint32_t agre_scheme_t;

/* Length of the character at p (n >= 1 bytes available); <= 0 when invalid (0) or cut short (-1). */
static inline __attribute__((always_inline)) int
agre_sch_len(const agre_scheme_t s, const uint8_t *const p, const size_t n)
{
    return nk_scheme_length_inline((nk_scheme_t)s, p, n);
}

/* Bytes to step over at p: the character, or one byte of a broken one. */
static inline __attribute__((always_inline)) size_t
agre_sch_adv(const agre_scheme_t s, const uint8_t *const p, const size_t n)
{
    const int l = nk_scheme_length_inline((nk_scheme_t)s, p, n);
    return l > 0 ? (size_t)l : 1;
}

/* The character at p: its length (<= 0 as agre_sch_len) and code in *code
 * (the code point, or the bytes concatenated for a non-Unicode scheme, as Onigmo). */
static inline __attribute__((always_inline)) int
agre_sch_next(const agre_scheme_t s, const uint8_t *const p, const size_t n, uint32_t *const code)
{
    const nk_char_t ch = nk_scheme_next_inline((nk_scheme_t)s, p, n);
    *code = ch.code;
    return ch.status == NK_CHAR_VALID ? (int)ch.len : (ch.status == NK_CHAR_INCOMPLETE ? -1 : 0);
}

/* Start of the character just before pos, where `from` (< pos) is known to start a character. */
static inline __attribute__((always_inline)) size_t
agre_sch_prev(const agre_scheme_t s, const uint8_t *const str, const size_t from, const size_t pos)
{
    return from + nk_scheme_char_head_inline((nk_scheme_t)s, str + from, pos - from, pos - 1 - from);
}

/* Whether any byte position that does not continue a character starts one
 * (UTF-8: yes; Shift_JIS: no, its second bytes overlap ASCII). */
static inline __attribute__((always_inline)) bool
agre_sch_self_sync(const agre_scheme_t s)
{
    switch ((nk_scheme_t)s) {
    case NK_SCHEME_SINGLE_BYTE: case NK_SCHEME_US_ASCII:
    case NK_SCHEME_UTF_8: case NK_SCHEME_WTF_8: case NK_SCHEME_CESU_8:
        return true;
    default:
        return false;
    }
}

/* Whether a byte < 0x80 may be a character's second byte (Shift_JIS, Big5: yes; EUC: no). */
static inline __attribute__((always_inline)) bool
agre_sch_ascii_trail(const agre_scheme_t s)
{
    switch ((nk_scheme_t)s) {
    case NK_SCHEME_EUC_JP: case NK_SCHEME_EUC_KR: case NK_SCHEME_EUC_TW:
        return false;
    default:
        return !agre_sch_self_sync(s);
    }
}

#endif
