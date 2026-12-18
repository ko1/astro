/* cmp_mb_scheme: koruby's character answers through astrogre's schemes (builtins/enc_mb.h) against the ones
 * before them: CRuby's tables (tools/enc_trans_cruby.h, as tools/gen_enc_trans.rb makes them) for the length,
 * scrub unit, precise length and validity, and the hand-written Shift_JIS / EUC-JP stepping koruby had for
 * the character step.  Every encoding name of CRuby's tables.
 *
 *   make cmp-mb-scheme
 *
 * Sequences: all of 1 and 2 bytes, all of 3 bytes, the 4-byte ones that extend a prefix either side calls
 * incomplete, and random ones of 3, 4 and 1..16 bytes; each with every shorter available length n. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "enc_trans_cruby.h"
#include "../builtins/enc_mb.h"

typedef const signed char (*trans_t)[256];

/* builtins/string.c korb_enc_char_bytes_other before astrogre's schemes */
static uint32_t old_sjis_step(const unsigned char *p, uint32_t i, uint32_t n) {
    const unsigned char b = p[i];
    return (((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) && i + 2 <= n &&
            p[i + 1] >= 0x40 && p[i + 1] <= 0xFC && p[i + 1] != 0x7F) ? 2 : 1;
}
#define EUC_TRAIL(x) ((x) >= 0xA1 && (x) <= 0xFE)
static uint32_t old_euc_step(const unsigned char *p, uint32_t i, uint32_t n) {
    const unsigned char b = p[i];
    if (b == 0x8F) return (i + 3 <= n && EUC_TRAIL(p[i + 1]) && EUC_TRAIL(p[i + 2])) ? 3 : 1;
    if (b == 0x8E || (b >= 0xA1 && b <= 0xFE)) return (i + 2 <= n && EUC_TRAIL(p[i + 1])) ? 2 : 1;
    return 1;
}
static int old_kind(const char *nm) {   /* korb_enc_is_sjis / korb_enc_is_euc */
    if (strncasecmp(nm, "Shift_JIS", 9) == 0 || strncasecmp(nm, "SJIS", 4) == 0 ||
        strcasecmp(nm, "Windows-31J") == 0 || strcasecmp(nm, "CP932") == 0) return 1;
    if (strncasecmp(nm, "EUC-JP", 6) == 0 || strcasecmp(nm, "eucJP-ms") == 0 ||
        strcasecmp(nm, "CP51932") == 0 || strcasecmp(nm, "EUC-JIS-2004") == 0) return 2;
    return 0;
}
static bool old_valid(trans_t t, const unsigned char *p, uint32_t n) {
    for (uint32_t i = 0; i < n; ) {
        const int32_t l = korb_enc_trans_len(t, p, i, n);
        if (l < 0) return false;
        i += (uint32_t)l;
    }
    return true;
}

struct st { long checks, diff; int shown; };
static const char *g_name;
static void bad(struct st *st, const char *what, const unsigned char *b, uint32_t n, long old, long now) {
    st->diff++;
    if (st->shown++ >= 8) return;
    printf("  %s %s n=%u ", g_name, what, n);
    for (uint32_t i = 0; i < n; i++) printf("%02X", b[i]);
    printf(": before %ld, after %ld\n", old, now);
}
/* every answer for b[0..n) */
static void check(trans_t t, korb_mb_t k, int ok, const unsigned char *b, uint32_t n, struct st *st) {
    st->checks++;
    const int32_t ol = korb_enc_trans_len(t, b, 0, n), nl = korb_mb_len(k, b, 0, n);
    if (ol != nl) bad(st, "len", b, n, ol, nl);
    const int op = korb_enc_trans_precise(t, b, n), np = korb_mb_precise(k, b, n);
    if (op != np) bad(st, "precise", b, n, op, np);
    const uint32_t os = ok == 1 ? old_sjis_step(b, 0, n) : ok == 2 ? old_euc_step(b, 0, n) : (ol > 0 ? (uint32_t)ol : 1u);
    const uint32_t ns = korb_mb_adv(k, b, 0, n);
    if (os != ns) bad(st, "step", b, n, os, ns);
    const bool ov = old_valid(t, b, n), nv = korb_mb_valid(k, b, n);
    if (ov != nv) bad(st, "valid", b, n, ov, nv);
}
static void check_all_n(trans_t t, korb_mb_t k, int ok, const unsigned char *b, uint32_t len, struct st *st) {
    for (uint32_t n = 1; n <= len; n++) check(t, k, ok, b, n, st);
}
static uint64_t rng = 88172645463325252ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }

int main(void) {
    long total = 0;
    for (size_t e = 0; e < sizeof korb_cruby_trans_tab / sizeof korb_cruby_trans_tab[0]; e++) {
        const char *const nm = korb_cruby_trans_tab[e].name;
        trans_t t = korb_cruby_trans_tab[e].trans;
        const korb_mb_t k = korb_mb_by_name(nm);
        g_name = nm;
        if (k == 0) { printf("%s: no scheme\n", nm); total++; continue; }
        const int ok = old_kind(nm);
        struct st st = { 0 };
        unsigned char b[16];
        for (int x = 0; x < 256; x++) { b[0] = (unsigned char)x; check_all_n(t, k, ok, b, 1, &st);
            for (int y = 0; y < 256; y++) { b[1] = (unsigned char)y; check_all_n(t, k, ok, b, 2, &st);
                for (int z = 0; z < 256; z++) { b[2] = (unsigned char)z; check(t, k, ok, b, 3, &st);
                    /* a 4th byte where a 3-byte prefix is still incomplete on either side */
                    if (korb_enc_trans_precise(t, b, 3) == 0 || korb_mb_precise(k, b, 3) == 0)
                        for (int w = 0; w < 256; w++) { b[3] = (unsigned char)w; check(t, k, ok, b, 4, &st); }
                } } }
        for (int r = 0; r < 2000000; r++) {   /* random tails, high bytes favoured */
            const uint32_t len = r < 1000000 ? 3 + (uint32_t)(r & 1) : 1 + rnd() % 16;
            for (uint32_t i = 0; i < len; i++) { const uint32_t v = rnd(); b[i] = (unsigned char)((v & 0x300) ? (v | 0x80) : v); }
            check_all_n(t, k, ok, b, len, &st);
        }
        printf("%-22s %s, step before: %-9s %ld checks, %ld differ\n", nm, k >= KORB_MB_TRANS ? "CRuby table" : "scheme     ",
               ok == 1 ? "sjis hand" : ok == 2 ? "euc hand" : "table", st.checks, st.diff);
        total += st.diff;
    }
    printf("total differences: %ld\n", total);
    return total ? 1 : 0;
}
