/* agre_scheme.h — character boundaries of an encoding, as naraku's schemes
 * (vendor/naraku, unmodified).  `s` is an nk_scheme_t value held as uint32_t
 * so it can be a node operand; with `s` a constant every switch below folds. */
#ifndef AGRE_SCHEME_H
#define AGRE_SCHEME_H 1

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <strings.h>
#include <naraku/scheme.h>

typedef uint32_t agre_scheme_t;

/* The schemes by astrogre's names: a host (koruby) spells these, never naraku's, so a naraku change stays in astrogre. */
#define AGRE_SCH_NONE        UINT32_MAX
#define AGRE_SCH_SINGLE_BYTE ((agre_scheme_t)NK_SCHEME_SINGLE_BYTE)
#define AGRE_SCH_UTF_8       ((agre_scheme_t)NK_SCHEME_UTF_8)
#define AGRE_SCH_SHIFT_JIS   ((agre_scheme_t)NK_SCHEME_SHIFT_JIS)
#define AGRE_SCH_EUC_JP      ((agre_scheme_t)NK_SCHEME_EUC_JP)
#define AGRE_SCH_EUC_KR      ((agre_scheme_t)NK_SCHEME_EUC_KR)
#define AGRE_SCH_EUC_TW      ((agre_scheme_t)NK_SCHEME_EUC_TW)
#define AGRE_SCH_BIG5        ((agre_scheme_t)NK_SCHEME_BIG5)
#define AGRE_SCH_BIG5_HKSCS  ((agre_scheme_t)NK_SCHEME_BIG5_HKSCS)
#define AGRE_SCH_BIG5_UAO    ((agre_scheme_t)NK_SCHEME_BIG5_UAO)
#define AGRE_SCH_GBK         ((agre_scheme_t)NK_SCHEME_GBK)
#define AGRE_SCH_CP949       ((agre_scheme_t)NK_SCHEME_CP949)
#define AGRE_SCH_GB18030     ((agre_scheme_t)NK_SCHEME_GB18030)
#define AGRE_SCH_EMACS_MULE  ((agre_scheme_t)NK_SCHEME_EMACS_MULE)
#define AGRE_SCH_COUNT       ((agre_scheme_t)NK_SCHEME_COUNT)

/* The scheme of a legacy multi-byte encoding by its Ruby name (aliases and replicas
 * included, as CRuby's enc/<name>.c), or AGRE_SCH_NONE.  Called when a name is registered, not per character. */
static inline agre_scheme_t
agre_sch_by_name(const char *const name)
{
    static const struct { const char *name; agre_scheme_t s; } tab[] = {
        { "Shift_JIS", AGRE_SCH_SHIFT_JIS }, { "Windows-31J", AGRE_SCH_SHIFT_JIS }, { "SJIS", AGRE_SCH_SHIFT_JIS },
        { "CP932", AGRE_SCH_SHIFT_JIS }, { "csWindows31J", AGRE_SCH_SHIFT_JIS }, { "PCK", AGRE_SCH_SHIFT_JIS },
        { "MacJapanese", AGRE_SCH_SHIFT_JIS }, { "MacJapan", AGRE_SCH_SHIFT_JIS }, { "SJIS-DoCoMo", AGRE_SCH_SHIFT_JIS },
        { "SJIS-KDDI", AGRE_SCH_SHIFT_JIS }, { "SJIS-SoftBank", AGRE_SCH_SHIFT_JIS },
        { "EUC-JP", AGRE_SCH_EUC_JP }, { "eucJP", AGRE_SCH_EUC_JP }, { "eucJP-ms", AGRE_SCH_EUC_JP },
        { "euc-jp-ms", AGRE_SCH_EUC_JP }, { "CP51932", AGRE_SCH_EUC_JP }, { "EUC-JIS-2004", AGRE_SCH_EUC_JP },
        { "EUC-JISX0213", AGRE_SCH_EUC_JP },
        { "EUC-KR", AGRE_SCH_EUC_KR }, { "eucKR", AGRE_SCH_EUC_KR },
        { "GB2312", AGRE_SCH_EUC_KR }, { "GB12345", AGRE_SCH_EUC_KR }, { "EUC-CN", AGRE_SCH_EUC_KR }, { "eucCN", AGRE_SCH_EUC_KR },   /* gb2312.c replicates EUC-KR */
        { "EUC-TW", AGRE_SCH_EUC_TW }, { "eucTW", AGRE_SCH_EUC_TW },
        { "Big5", AGRE_SCH_BIG5 }, { "CP950", AGRE_SCH_BIG5 }, { "CP951", AGRE_SCH_BIG5 },
        { "Big5-HKSCS", AGRE_SCH_BIG5_HKSCS }, { "Big5-UAO", AGRE_SCH_BIG5_UAO },
        { "GBK", AGRE_SCH_GBK }, { "CP936", AGRE_SCH_GBK }, { "CP949", AGRE_SCH_CP949 }, { "GB18030", AGRE_SCH_GB18030 },
        { "Emacs-Mule", AGRE_SCH_EMACS_MULE }, { "stateless-ISO-2022-JP", AGRE_SCH_EMACS_MULE },
    };
    if (name == NULL) return AGRE_SCH_NONE;
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (strcasecmp(name, tab[i].name) == 0) return tab[i].s;
    return AGRE_SCH_NONE;
}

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

/* The character at p as CRuby's scrub sees it: > 0 a valid one of that length; < 0 minus the bytes of the
 * invalid unit (an incomplete tail is one unit of all n bytes). */
static inline __attribute__((always_inline)) int
agre_sch_unit(const agre_scheme_t s, const uint8_t *const p, const size_t n)
{
    const int l = nk_scheme_length_inline((nk_scheme_t)s, p, n);
    if (__builtin_expect(l > 0, 1)) return l;
    if (l < 0) return -(int)n;
    size_t m = 1;   /* CRuby's unit: the bytes before the one that broke the character, at least 1 */
    while (m < n && nk_scheme_length_inline((nk_scheme_t)s, p, m) < 0) m++;
    return -(int)(m > 1 ? m - 1 : 1);
}

/* rb_enc_precise_mbclen: > 0 a valid character of that length, 0 more bytes needed, -1 invalid. */
static inline __attribute__((always_inline)) int
agre_sch_precise(const agre_scheme_t s, const uint8_t *const p, const size_t n)
{
    const int l = nk_scheme_length_inline((nk_scheme_t)s, p, n);
    return l > 0 ? l : l < 0 ? 0 : -1;
}

/* Whether p[0..n) is a sequence of whole valid characters. */
static inline __attribute__((always_inline)) bool
agre_sch_valid(const agre_scheme_t s, const uint8_t *const p, const size_t n)
{
    for (size_t i = 0; i < n; ) {
        const int l = nk_scheme_length_inline((nk_scheme_t)s, p + i, n - i);
        if (l <= 0) return false;
        i += (size_t)l;
    }
    return true;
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
