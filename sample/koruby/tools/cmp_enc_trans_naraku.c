/* cmp_enc_trans_naraku: where koruby's character tables (builtins/enc_trans.h, from
 * CRuby's Onigmo enc/<name>.c) and naraku's schemes (../astrogre/vendor/naraku) judge a
 * byte sequence differently.  Until this reports no difference, koruby's String
 * keeps enc_trans.h (the m17n design, ~/ruby/src/trials/2026-12-17-astrogre-m17n-pe).
 *
 *   make -C tools cmp-enc-trans    (or see the rule there)
 *
 * Every sequence is extended byte by byte while either side says "incomplete",
 * so all sequences up to the longest character (4 bytes) that either side could
 * accept are visited.  A verdict is valid+length, invalid, or incomplete. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <naraku/scheme.h>
#include "enc_trans_cruby.h"

enum { V_VALID, V_INVALID, V_INCOMPLETE };
struct verdict { int kind, len; };

static struct verdict
trans_verdict(const signed char (*const t)[256], const uint8_t *const p, const size_t n)
{
    int st = 0;
    for (size_t i = 0; i < n; i++) {
        const int nx = t[st][p[i]];
        if (nx == -1) return (struct verdict){ V_VALID, (int)i + 1 };
        if (nx == -2) return (struct verdict){ V_INVALID, 0 };
        st = nx;
    }
    return (struct verdict){ V_INCOMPLETE, 0 };
}

static struct verdict
naraku_verdict(const nk_scheme_t s, const uint8_t *const p, const size_t n)
{
    const nk_char_t c = nk_scheme_next(s, p, n);
    if (c.status == NK_CHAR_VALID) return (struct verdict){ V_VALID, c.len };
    if (c.status == NK_CHAR_INCOMPLETE) return (struct verdict){ V_INCOMPLETE, 0 };
    return (struct verdict){ V_INVALID, 0 };
}

static const char *const KIND[] = { "valid", "invalid", "incomplete" };
struct stat { long visited, diff; long by[3][3]; int shown; long lead[256]; };

static void
show(const struct verdict a, const char *const buf)
{
    if (a.kind == V_VALID) printf("valid %d", a.len); else printf("%s", KIND[a.kind]);
    (void)buf;
}

static void
walk(const signed char (*const t)[256], const nk_scheme_t s, uint8_t *const buf, const size_t n, struct stat *const st)
{
    for (int b = 0; b < 256; b++) {
        buf[n - 1] = (uint8_t)b;
        const struct verdict a = trans_verdict(t, buf, n);
        const struct verdict k = naraku_verdict(s, buf, n);
        st->visited++;
        if (a.kind != k.kind || a.len != k.len) {
            st->diff++;
            st->by[a.kind][k.kind]++;
            st->lead[buf[0]]++;
            if (st->shown < 12) {
                st->shown++;
                printf("    ");
                for (size_t i = 0; i < n; i++) printf("%02X", buf[i]);
                printf(": enc_trans ");
                show(a, NULL);
                printf(", naraku ");
                show(k, NULL);
                printf("\n");
            }
        }
        if ((a.kind == V_INCOMPLETE || k.kind == V_INCOMPLETE) && n < NK_SCHEME_MAX_CHAR_LEN && n < 4)
            walk(t, s, buf, n + 1, st);
    }
}

int
main(void)
{
    static const struct { const char *name; const signed char (*t)[256]; nk_scheme_t s; const char *naraku; } pairs[] = {
        { "shift_jis",  korb_cruby_trans_shift_jis,  NK_SCHEME_SHIFT_JIS,  "shift_jis" },
        { "euc_jp",     korb_cruby_trans_euc_jp,     NK_SCHEME_EUC_JP,     "euc_jp" },
        { "euc_kr",     korb_cruby_trans_euc_kr,     NK_SCHEME_EUC_KR,     "euc_kr" },
        { "euc_tw",     korb_cruby_trans_euc_tw,     NK_SCHEME_EUC_TW,     "euc_tw" },
        { "cp949",      korb_cruby_trans_cp949,      NK_SCHEME_CP949,      "cp949" },
        { "gbk",        korb_cruby_trans_gbk,        NK_SCHEME_GBK,        "gbk" },
        { "gb18030",    korb_cruby_trans_gb18030,    NK_SCHEME_GB18030,    "gb18030" },
        { "big5",       korb_cruby_trans_big5,       NK_SCHEME_BIG5,       "big5" },
        { "big5",       korb_cruby_trans_big5,       NK_SCHEME_BIG5_HKSCS, "big5_hkscs" },
        { "big5",       korb_cruby_trans_big5,       NK_SCHEME_BIG5_UAO,   "big5_uao" },
        { "emacs_mule", korb_cruby_trans_emacs_mule, NK_SCHEME_EMACS_MULE, "emacs_mule" },
    };
    long total = 0;
    for (size_t i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
        struct stat st = { 0 };
        uint8_t buf[8];
        printf("%s (enc_trans) vs %s (naraku):\n", pairs[i].name, pairs[i].naraku);
        walk(pairs[i].t, pairs[i].s, buf, 1, &st);
        printf("  visited %ld sequences, %ld differ\n", st.visited, st.diff);
        for (int a = 0; a < 3; a++)
            for (int k = 0; k < 3; k++)
                if (st.by[a][k]) printf("    enc_trans %s / naraku %s: %ld\n", KIND[a], KIND[k], st.by[a][k]);
        if (st.diff) {
            printf("    first bytes of the differing sequences:");
            for (int b = 0; b < 256; b++) {
                if (!st.lead[b]) continue;
                int e = b;
                while (e + 1 < 256 && st.lead[e + 1]) e++;
                if (e == b) printf(" %02X", b); else printf(" %02X-%02X", b, e);
                b = e;
            }
            printf("\n");
        }
        total += st.diff;
    }
    printf("total differences: %ld\n", total);
    return total ? 1 : 0;
}
