/*
 * Built-in self-test + microbench harness.  Speaks directly to the
 * astrogre engine (not via backend.h) since these exercise our impl,
 * not whatever backend the user picked at the grep level.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "node.h"
#include "context.h"
#include "parse.h"
#include "naraku_cases.h"

static int test_pass = 0, test_fail = 0;

static double mono_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void
expect_match(const char *pat_lit, const char *input, int expect_start, int expect_end)
{
    astrogre_pattern *p = astrogre_parse_literal(pat_lit, strlen(pat_lit));
    if (!p) { fprintf(stderr, "TEST FAIL parse: %s\n", pat_lit); test_fail++; return; }
    astrogre_match_t m;
    bool r = astrogre_search(p, input, strlen(input), &m);
    bool ok;
    if (expect_start < 0) ok = !r;
    else                  ok = r && (int)m.starts[0] == expect_start && (int)m.ends[0] == expect_end;
    if (ok) test_pass++;
    else {
        test_fail++;
        if (r) fprintf(stderr, "FAIL: %s vs %s -- got %zu..%zu, want %d..%d\n",
                       pat_lit, input, m.starts[0], m.ends[0], expect_start, expect_end);
        else   fprintf(stderr, "FAIL: %s vs %s -- got nil, want %d..%d\n",
                       pat_lit, input, expect_start, expect_end);
    }
    astrogre_pattern_free(p);
}

static void
expect_capture(const char *pat_lit, const char *input, int idx, const char *expected)
{
    astrogre_pattern *p = astrogre_parse_literal(pat_lit, strlen(pat_lit));
    if (!p) { fprintf(stderr, "TEST FAIL parse: %s\n", pat_lit); test_fail++; return; }
    astrogre_match_t m;
    bool r = astrogre_search(p, input, strlen(input), &m);
    bool ok = false;
    if (expected == NULL) ok = r && !m.valid[idx];
    else if (r && m.valid[idx]) {
        size_t cap_len = m.ends[idx] - m.starts[idx];
        if (cap_len == strlen(expected) &&
            memcmp(input + m.starts[idx], expected, cap_len) == 0) ok = true;
    }
    if (ok) test_pass++;
    else { test_fail++;
        fprintf(stderr, "FAIL CAP: %s vs %s [%d] want %s\n",
                pat_lit, input, idx, expected ? expected : "(nil)");
    }
    astrogre_pattern_free(p);
}

/* naraku's own cases (naraku_cases.h) through agre_scheme.h: the vendored scheme as astrogre calls it. */
static void
naraku_scheme_cases(void)
{
    for (size_t i = 0; i < sizeof naraku_next_cases / sizeof naraku_next_cases[0]; i++) {
        const uint8_t *const b = (const uint8_t *)naraku_next_cases[i].bytes;
        const size_t n = naraku_next_cases[i].n;
        const agre_scheme_t s = naraku_next_cases[i].sch;
        uint32_t code = 0;
        const int got = agre_sch_next(s, b, n, &code);
        const int want = naraku_next_cases[i].status == NK_CHAR_VALID ? naraku_next_cases[i].len
                       : naraku_next_cases[i].status == NK_CHAR_INCOMPLETE ? -1 : 0;
        const int glen = agre_sch_len(s, b, n);
        /* agre_sch_len (naraku's length) tells only the valid length; it may give up early on a broken one */
        const bool ok = got == want && (want <= 0 || code == naraku_next_cases[i].code)
                     && (want > 0 ? glen == want : glen <= 0);
        if (ok) test_pass++;
        else { test_fail++; fprintf(stderr, "FAIL naraku next_char %s: next %d (want %d) code %x len %d\n",
                                    naraku_next_cases[i].src, got, want, code, glen); }
    }
    for (size_t i = 0; i < sizeof naraku_head_cases / sizeof naraku_head_cases[0]; i++) {
        const uint8_t *const b = (const uint8_t *)naraku_head_cases[i].bytes;
        const size_t n = naraku_head_cases[i].n;
        bool ok = true;
        for (size_t pos = 0; pos <= n; pos++)
            ok &= nk_scheme_char_head_inline((nk_scheme_t)naraku_head_cases[i].sch, b, n, pos) == naraku_head_cases[i].heads[pos];
        if (ok) test_pass++;
        else { test_fail++; fprintf(stderr, "FAIL naraku char_head %s\n", naraku_head_cases[i].src); }
    }
}

/* A Shift_JIS pattern and subject in their own bytes: `pat` / `input` are Shift_JIS bytes. */
static void
expect_match_sch(const char *pat, uint32_t flags, agre_scheme_t sch, const char *input, int expect_start, int expect_end)
{
    astrogre_pattern *p = astrogre_parse_scheme(pat, strlen(pat), flags, sch);
    if (!p) { fprintf(stderr, "TEST FAIL parse (scheme %u): %s\n", sch, pat); test_fail++; return; }
    astrogre_match_t m;
    const bool r = astrogre_search(p, input, strlen(input), &m);
    const bool ok = expect_start < 0 ? !r : r && (int)m.starts[0] == expect_start && (int)m.ends[0] == expect_end;
    if (ok) test_pass++;
    else { test_fail++; fprintf(stderr, "FAIL (scheme %u): %s vs %s -- got %d %zu..%zu, want %d..%d\n",
                                sch, pat, input, r, r ? m.starts[0] : 0, r ? m.ends[0] : 0, expect_start, expect_end); }
    astrogre_pattern_free(p);
}

int
astrogre_run_self_tests(void)
{
    test_pass = test_fail = 0;

    expect_match("/abc/", "xxabcyy", 2, 5);
    expect_match("/abc/", "xxabxyy", -1, -1);
    expect_match("/abc/i", "xxAbCyy", 2, 5);
    expect_match("/a.c/", "abc", 0, 3);
    expect_match("/a.c/", "a\nc", -1, -1);
    expect_match("/a.c/m", "a\nc", 0, 3);
    expect_match("/\\Aabc/", "abcd", 0, 3);
    expect_match("/\\Aabc/", "xabcd", -1, -1);
    expect_match("/abc\\z/", "xxabc", 2, 5);
    expect_match("/abc\\Z/", "xxabc\n", 2, 5);
    expect_match("/^abc/", "xy\nabcd", 3, 6);
    expect_match("/abc$/", "xxabc\nyy", 2, 5);
    expect_match("/\\bfoo\\b/", "x foo y", 2, 5);
    expect_match("/\\bfoo\\b/", "xfoo", -1, -1);
    expect_match("/\\Bfoo/", "xfoo", 1, 4);
    expect_match("/[a-c]+/", "xxbabxx", 2, 5);
    expect_match("/[^abc]+/", "abcXYZabc", 3, 6);
    expect_match("/\\d+/", "x12345y", 1, 6);
    expect_match("/\\w+/", "  hello_42  ", 2, 10);
    expect_match("/a*/", "bbb", 0, 0);
    expect_match("/a+/", "bbab", 2, 3);
    expect_match("/a{2,3}/", "aaaa", 0, 3);
    expect_match("/a{2}/", "aaaa", 0, 2);
    expect_match("/a.*?b/", "axxbyybb", 0, 4);
    expect_match("/a.*b/",  "axxbyybb", 0, 8);
    expect_match("/(a|ab)*c/", "abc", 0, 3);
    expect_capture("/(a|ab)*c/", "abc", 1, "ab");
    expect_capture("/(a)(b)(c)/", "abc", 1, "a");
    expect_capture("/(a)(b)(c)/", "abc", 2, "b");
    expect_capture("/(a)(b)(c)/", "abc", 3, "c");
    expect_capture("/(\\d+)-(\\d+)/", "x12-345y", 1, "12");
    expect_capture("/(\\d+)-(\\d+)/", "x12-345y", 2, "345");
    expect_match("/(.)\\1/", "abccd", 2, 4);
    expect_match("/(.)\\1/", "abcd", -1, -1);
    expect_match("/(?:abc){2}/", "abcabc", 0, 6);
    expect_match("/foo(?=bar)/", "xfoobaryy", 1, 4);
    expect_match("/foo(?=bar)/", "xfoozz", -1, -1);
    expect_match("/foo(?!bar)/", "xfoozz", 1, 4);
    expect_match("/foo(?!bar)/", "xfoobar", -1, -1);
    expect_match("/ a \\s b /x", "axb a bxx", 4, 7);
    expect_match("/a.c/", "a\xc3\xa9""c", 0, 4);
    expect_match("/x{1,3}y/", "xxxxy", 1, 5);

    /* ---- Anchors ---- */
    expect_match("/\\Aabc/", "abcdef", 0, 3);
    expect_match("/\\A/", "abc", 0, 0);
    expect_match("/abc\\z/", "abc", 0, 3);
    expect_match("/abc\\z/", "abc\n", -1, -1);
    expect_match("/abc\\Z/", "abc\n", 0, 3);
    expect_match("/abc\\Z/", "abc", 0, 3);
    expect_match("/^abc/", "abc", 0, 3);
    expect_match("/^abc/", "x\nabc", 2, 5);
    expect_match("/abc$/", "xxabc", 2, 5);
    expect_match("/abc$/", "xxabc\nyy", 2, 5);
    expect_match("/^$/", "abc\n\nxyz", 4, 4);
    expect_match("/\\bword\\b/", "the word here", 4, 8);
    expect_match("/\\bword\\b/", "wordy", -1, -1);
    expect_match("/\\bword\\b/", "subword", -1, -1);
    expect_match("/\\Bin\\B/", "binding", 1, 3);
    expect_match("/\\Bin\\B/", "in front", -1, -1);

    /* ---- Quantifiers ---- */
    expect_match("/a*/", "", 0, 0);
    expect_match("/a+/", "", -1, -1);
    expect_match("/a?b/", "ab", 0, 2);
    expect_match("/a?b/", "b", 0, 1);
    expect_match("/a{0}/", "aaa", 0, 0);
    expect_match("/a{3}/", "aa", -1, -1);
    expect_match("/a{3}/", "aaaa", 0, 3);
    expect_match("/a{2,}/", "a", -1, -1);
    expect_match("/a{2,}/", "aaaaa", 0, 5);
    expect_match("/a{2,4}/", "aaaaaa", 0, 4);
    expect_match("/a{2,4}?/", "aaaaaa", 0, 2);
    expect_match("/a*?b/", "ab", 0, 2);
    expect_match("/a+?b/", "aaab", 0, 4);
    expect_match("/a*b/", "b", 0, 1);
    expect_match("/.*/", "abc", 0, 3);
    expect_match("/.*?/", "abc", 0, 0);

    /* ---- Character classes ---- */
    expect_match("/[abc]/", "xyzbq", 3, 4);
    expect_match("/[a-z]+/", "ABCdefGHI", 3, 6);
    expect_match("/[^0-9]+/", "12abc34", 2, 5);
    expect_match("/[\\d\\.]+/", "v1.2.3-rc", 1, 6);
    expect_match("/[\\W]+/", "abc !! def", 3, 7);
    expect_match("/[a\\-z]/", "x-y", 1, 2);
    expect_match("/[\\xC3]/", "\xc3", 0, 1);
    expect_match("/\\s+/", "  \t\n", 0, 4);
    expect_match("/\\S+/", "  abc  ", 2, 5);

    /* ---- Alternation ---- */
    expect_match("/cat|dog/", "see a cat", 6, 9);
    expect_match("/cat|dog/", "see a dog", 6, 9);
    expect_match("/foo|bar|baz/", "abazb", 1, 4);
    expect_match("/^(a|b)/", "ax", 0, 1);
    expect_match("/(ab|a)b/", "ab", 0, 2);
    expect_match("/(a|ab)c/", "abc", 0, 3);

    /* ---- Groups ---- */
    expect_capture("/(foo)+/", "foofoo", 1, "foo");
    expect_capture("/(?<name>\\d+)/", "abc123", 1, "123");
    expect_match("/(?:abc)/", "abc", 0, 3);
    expect_capture("/(a)(b(c))/", "abc", 2, "bc");
    expect_capture("/(a)(b(c))/", "abc", 3, "c");

    /* ---- Backreference ---- */
    expect_match("/(a+)\\1/", "aaaa", 0, 4);
    expect_match("/(a+)\\1/", "aab", 0, 2);
    expect_match("/(\\w+)\\s+\\1/", "the the cat", 0, 7);
    expect_match("/(.)\\1{3}/", "aaaa", 0, 4);

    /* ---- Lookaround ---- */
    expect_match("/foo(?=bar)/", "foobar", 0, 3);
    expect_match("/foo(?=bar)/", "foobaz", -1, -1);
    expect_match("/foo(?!bar)/", "foobaz", 0, 3);
    expect_match("/foo(?!bar)/", "foobar", -1, -1);
    expect_match("/(?=\\w)\\d/", "abc1", 3, 4);

    /* ---- /i case-insensitive ---- */
    expect_match("/Hello/i", "say hello", 4, 9);
    expect_match("/[A-Z]+/i", "abc", 0, 3);

    /* ---- /m multiline (dot matches \n) ---- */
    expect_match("/a.c/m", "a\nc", 0, 3);
    expect_match("/a[^q]+c/m", "a\nb\nc", 0, 5);

    /* ---- /x extended ---- */
    expect_match("/a b c/x", "abc", 0, 3);

    /* ---- UTF-8 ---- */
    expect_match("/é+/", "héllo", 1, 3);
    expect_match("/./", "\xe6\x97\xa5", 0, 3);
    expect_match("/[a-z]+/", "héllo", 0, 1);

    /* ---- Edge cases ---- */
    expect_match("/(?:)/", "abc", 0, 0);
    expect_match("/^/", "x", 0, 0);
    expect_match("/.*/", "", 0, 0);
    expect_match("/a/", "", -1, -1);
    expect_match("/\\Afoo/", "xxxfoo", -1, -1);

    /* search_from: enumeration */
    {
        astrogre_pattern *p = astrogre_parse_literal("/\\d+/", 5);
        astrogre_match_t m;
        const char *s = "a12 b34 c56";
        size_t pos = 0;
        int found[3], n = 0;
        while (n < 3 && astrogre_search_from(p, s, strlen(s), pos, &m)) {
            found[n++] = (int)m.starts[0];
            pos = m.ends[0] == m.starts[0] ? m.ends[0] + 1 : m.ends[0];
        }
        if (n == 3 && found[0] == 1 && found[1] == 5 && found[2] == 9) test_pass++;
        else { test_fail++;
            fprintf(stderr, "FAIL search_from: enum got %d hits\n", n);
        }
        astrogre_pattern_free(p);
    }

    /* fixed-string: regex metacharacters treated as literal */
    {
        astrogre_pattern *p = astrogre_parse_fixed(".*", 2, 0);
        astrogre_match_t m;
        if (astrogre_search(p, "abc.*xyz", 8, &m) && m.starts[0] == 3 && m.ends[0] == 5)
            test_pass++;
        else { test_fail++; fprintf(stderr, "FAIL fixed-string\n"); }
        astrogre_pattern_free(p);
    }

    naraku_scheme_cases();
    /* Shift_JIS: ア = 83 41, so `A` must not match its second byte */
    expect_match_sch("A", 0, NK_SCHEME_SHIFT_JIS, "\x83\x41", -1, -1);
    expect_match_sch("A", 0, NK_SCHEME_SHIFT_JIS, "\x83\x41" "A", 2, 3);
    expect_match_sch(".A", 0, NK_SCHEME_SHIFT_JIS, "\x83\x41" "A", 0, 3);
    expect_match_sch("[^a]+", 0, NK_SCHEME_SHIFT_JIS, "a\x83\x41\x83\x43" "b", 1, 6);
    expect_match_sch("\\\\", 0, NK_SCHEME_SHIFT_JIS, "\x83\x5c", -1, -1);           /* ソ ends in 0x5C */
    expect_match_sch(".+", 0, NK_SCHEME_EUC_JP, "\x8f\xb0\xa1" "a\n", 0, 4);    /* JIS X 0212: 3 bytes */
    expect_match_sch("\\w+", 0, NK_SCHEME_SHIFT_JIS, "\x83\x41" "ab", 2, 4);         /* \w is ASCII */
    expect_match_sch("\\bA", 0, NK_SCHEME_SHIFT_JIS, "\x83\x40" "A", -1, -1);       /* ァ (83 40 '@') is a word character */
    expect_match_sch("\\p{Han}", 0, NK_SCHEME_EUC_JP, "a\x8f\xb0\xa1", 1, 4);
    {
        const char *const pat = "(?<=a)b";
        if (astrogre_parse_scheme(pat, strlen(pat), 0, NK_SCHEME_SHIFT_JIS) == NULL && astrogre_last_error_unsupported()) test_pass++;
        else { test_fail++; fprintf(stderr, "FAIL: look-behind in Shift_JIS should be unsupported\n"); }
    }

    printf("\n%d passed, %d failed\n", test_pass, test_fail);
    return test_fail ? 1 : 0;
}

static void
bench_one(const char *name, const char *pat_lit, const char *input, int iters)
{
    astrogre_pattern *p = astrogre_parse_literal(pat_lit, strlen(pat_lit));
    if (!p) return;
    astrogre_match_t m;
    astrogre_search(p, input, strlen(input), &m);
    double t0 = mono_seconds();
    int hits = 0;
    for (int i = 0; i < iters; i++)
        if (astrogre_search(p, input, strlen(input), &m)) hits++;
    double t1 = mono_seconds();
    printf("%-24s %s  (iters=%d, hits=%d) %.3f s  (%.2f ns/match)\n",
           name, pat_lit, iters, hits, t1 - t0, (t1 - t0) * 1e9 / iters);
    astrogre_pattern_free(p);
}

extern bool astrogre_pattern_aot_compile(astrogre_pattern *p, bool verbose);
extern struct astrogre_option OPTION;
extern int errno;
#include <errno.h>

/* Reads `file` into memory once, then runs N iterations of
 * astrogre_search over the whole buffer.  This isolates the regex
 * engine cost from per-line getline / CTX-init overhead, so the
 * AOT-vs-interp delta becomes visible. */
int
astrogre_run_file_bench(const char *file, const char *pat_lit, int iters, bool aot, bool plain)
{
    if (plain) OPTION.no_compiled_code = true;

    FILE *fp = fopen(file, "rb");
    if (!fp) { fprintf(stderr, "open %s: %s\n", file, strerror(errno)); return 2; }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return 2; }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) { free(buf); fclose(fp); return 2; }
    buf[sz] = 0;
    fclose(fp);

    astrogre_pattern *p = astrogre_parse_literal(pat_lit, strlen(pat_lit));
    if (!p) { free(buf); return 2; }

    if (aot && !astrogre_pattern_aot_compile(p, false)) {
        fprintf(stderr, "AOT compile failed for %s\n", pat_lit);
        astrogre_pattern_free(p); free(buf); return 2;
    }

    /* warmup — count all matches once (also confirms total
     * matches in the buffer for the iter loop below) */
    astrogre_match_t m;
    int total_matches = 0;
    {
        size_t pos = 0;
        while (astrogre_search_from(p, buf, (size_t)sz, pos, &m)) {
            total_matches++;
            pos = (m.ends[0] == m.starts[0]) ? m.ends[0] + 1 : m.ends[0];
        }
    }

    /* Bench: full-sweep count (mimics grep -c semantics) so
     * comparison with grep / ripgrep / onigmo is apples-to-apples. */
    double t0 = mono_seconds();
    int hits = 0;
    for (int i = 0; i < iters; i++) {
        size_t pos = 0;
        while (astrogre_search_from(p, buf, (size_t)sz, pos, &m)) {
            hits++;
            pos = (m.ends[0] == m.starts[0]) ? m.ends[0] + 1 : m.ends[0];
        }
    }
    double t1 = mono_seconds();
    double total = t1 - t0;
    double per = total / iters;
    double bytes_per_sec = (double)sz / per;
    printf("%-22s %s  total_matches=%d  iters=%d hits=%d  total=%.3fs  per=%.3fms  %.1f MB/s\n",
           pat_lit,
           plain ? "interp"     : (aot ? "aot-cached" : "default"),
           total_matches, iters, hits, total, per * 1e3, bytes_per_sec / (1024 * 1024));

    astrogre_pattern_free(p);
    free(buf);
    return 0;
}

int
astrogre_run_microbench(void)
{
    size_t input_len = 1 << 14;
    char *input = (char *)malloc(input_len + 1);
    for (size_t i = 0; i < input_len; i++)
        input[i] = "abcdefghijklmnopqrstuvwxyz0123456789"[(i * 17 + 3) % 36];
    memcpy(input + input_len - 5, "match", 5);
    input[input_len] = 0;

    int iters_lit = 200000, iters_re = 50000;
    bench_one("literal-tail", "/match/",         input, iters_lit);
    bench_one("literal-i",    "/MATCH/i",        input, iters_lit);
    bench_one("class-digit",  "/\\d+/",          input, iters_re);
    bench_one("class-word",   "/\\w+/",          input, iters_re);
    bench_one("alt-3",        "/cat|dog|match/", input, iters_re);
    bench_one("rep-greedy",   "/a.*z/",          input, iters_re);
    bench_one("group-alt",    "/(a|b|c)+m/",     input, iters_re);
    bench_one("anchored",     "/\\Amatch/",      input, 2000000);
    bench_one("dot-star",     "/.*match/",       input, iters_re);
    free(input);
    return 0;
}
