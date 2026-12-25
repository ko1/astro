/* koruby — regexp.c: Regexp + MatchData + String-regex methods.
 * #included into korb_runtime.c AFTER string.c (needs korb_utf8_* / korb_str_slice_new)
 * and set.c (needs korb_obj_singleton).
 *
 * Matching is delegated to astrogre via koruby_regex.so → libastrogre.so (see
 * regex_bridge.c) which returns per-group byte spans + named-capture info.  A
 * MatchData carries the subject, the source Regexp, and a KorbArray of Integer
 * byte offsets [b0,e0,b1,e1,...] (-1 for a group that didn't participate).  $~
 * (and thus $1..$9, $&, $`, $') is kept in the flat const table under "$~". */

static const char *korb_enc_idx_name(const struct korb_vm *vm, uint32_t idx);   /* fwd */


/* The pattern's own encoding, for the match-time compatibility check.  Only the
 * cases the prelude's Regexp#encoding is sure about are reported; /e and /s name
 * encodings koruby never transcodes to, so they stay unknown and the caller
 * falls back to comparing against the source's encoding. */
static uint32_t korb_re_enc_idx(const struct korb_vm *vm, korb_value re, bool *out_fixed, bool *out_known)
{
    const uint32_t f = korb_re_u8_flags(vm, re);
    const korb_value srcv = VAL2RE(re)->source;
    const uint32_t senc = KORB_STRING_P(srcv) ? KORB_STR_ENC(srcv) : KORB_ENC_BINARY;
    *out_known = true;
    if (f & 128u) {   /* /n: BINARY when something pins it (korb_re_n_pins), else a 7-bit US-ASCII pattern */
        *out_fixed = (f & KORB_RE_FIXENC) != 0;
        return *out_fixed ? KORB_ENC_BINARY : KORB_ENC_USASCII;
    }
    if (f & 512u) { *out_fixed = true; return KORB_ENC_UTF8; }                    /* /u */
    if (f & KORB_RE_U8FIX) { *out_fixed = true; return senc >= KORB_ENC_OTHER_MIN ? senc : KORB_ENC_UTF8; }   /* \u >= 0x80, \p: the source's encoding */
    if (f & (64u | 256u)) {                                                         /* /e, /s */
        const uint32_t e = korb_enc_index_known(vm, (f & 64u) ? "EUC-JP" : "Windows-31J");
        *out_fixed = true; *out_known = e != UINT32_MAX;
        return e != UINT32_MAX ? e : senc;
    }
    *out_fixed = (f & KORB_RE_FIXENC) != 0 || !korb_enc_ascii_compat_idx(vm, senc) ||
                 (KORB_STRING_P(srcv) && !korb_str_bytes_ascii(srcv));   /* non-ASCII source pins its encoding */
    return senc;
}
/* The encoding of a group name String (Regexp#names, MatchData#names / #named_captures keys): the regexp's own,
 * which is US-ASCII for a 7-bit pattern that is not fixed. */
static uint32_t korb_re_name_enc(const struct korb_vm *const vm, const korb_value re)
{
    bool fixed = false, known = false;
    const uint32_t e = korb_re_enc_idx(vm, re, &fixed, &known);
    if (!known) return KORB_ENC_UTF8;
    return (!fixed && e != KORB_ENC_BINARY) ? KORB_ENC_USASCII : e;
}
/* rb_reg_preprocess's checks (re.c) without its rewrite.  Character length of
 * p[0..n) in enc: > 0 found, 0 needs more bytes, -1 invalid. */
static int korb_re_pp_mbclen(const uint32_t enc, const korb_mb_t trans,
                             const unsigned char *const restrict p, const size_t n)
{
    if (n == 0) return 0;
    if (p[0] < 0x80) return 1;
    if (enc == KORB_ENC_USASCII) return -1;
    if (enc == KORB_ENC_UTF8) {
        const unsigned char b = p[0];
        const int l = (b >= 0xC2 && b <= 0xDF) ? 2 : (b >= 0xE0 && b <= 0xEF) ? 3 : (b >= 0xF0 && b <= 0xF4) ? 4 : 0;
        if (l == 0) return -1;
        for (int k = 1; k < l; k++) {
            if ((size_t)k >= n) return 0;
            if ((p[k] & 0xC0) != 0x80) return -1;
            if (k == 1 && ((b == 0xE0 && p[1] < 0xA0) || (b == 0xED && p[1] >= 0xA0) ||
                           (b == 0xF0 && p[1] < 0x90) || (b == 0xF4 && p[1] >= 0x90))) return -1;
        }
        return l;
    }
    if (trans == 0) return 1;                          /* single-byte */
    return korb_mb_precise(trans, p, (uint32_t)n);
}

/* re.c read_escaped_byte: one `\x..` / `\NNN` / `\c` / `\C-` / `\M-` byte, or -1 with *err. */
static int korb_re_pp_esc_byte(const unsigned char **const pp, const unsigned char *const end, const char **const err)
{
    const unsigned char *p = *pp;
    int code = 0;
    bool meta = false, ctrl = false;
    if (p == end || *p++ != '\\') { *err = "too short escaped multibyte character"; return -1; }
again:
    if (p == end) { *err = "too short escape sequence"; return -1; }
    switch (*p++) {
      case '\\': code = '\\'; break;
      case 'n': code = '\n'; break;
      case 't': code = '\t'; break;
      case 'r': code = '\r'; break;
      case 'f': code = '\f'; break;
      case 'v': code = '\013'; break;
      case 'a': code = '\007'; break;
      case 'e': code = '\033'; break;
      case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
        p--;
        for (int k = 0; k < 3 && p < end && *p >= '0' && *p <= '7'; k++) code = code * 8 + (*p++ - '0');
        break;
      case 'x': {
        int k = 0;
        for (; k < 2 && p < end && isxdigit(*p); k++, p++) code = code * 16 + (isdigit(*p) ? *p - '0' : (*p | 0x20) - 'a' + 10);
        if (k == 0) { *err = "invalid hex escape"; return -1; }
        break;
      }
      case 'M':
        if (meta) { *err = "duplicate meta escape"; return -1; }
        meta = true;
        if (p + 1 < end && *p++ == '-' && (*p & 0x80) == 0) {
            if (*p == '\\') { p++; goto again; }
            code = *p++;
            break;
        }
        *err = "too short meta escape"; return -1;
      case 'C':
        if (p == end || *p++ != '-') { *err = "too short control escape"; return -1; }
        /* fallthrough */
      case 'c':
        if (ctrl) { *err = "duplicate control escape"; return -1; }
        ctrl = true;
        if (p < end && (*p & 0x80) == 0) {
            if (*p == '\\') { p++; goto again; }
            code = *p++;
            break;
        }
        *err = "too short control escape"; return -1;
      default:
        *err = "unexpected escape sequence"; return -1;
    }
    if (code > 0xff) { *err = "invalid escape code"; return -1; }
    if (ctrl) code &= 0x1f;
    if (meta) code |= 0x80;
    *pp = p;
    return code;
}

static bool korb_re_pp_pin(uint32_t *const fixed, const uint32_t enc, const char *const msg, const char **const err) {
    if (*fixed == UINT32_MAX) { *fixed = enc; return true; }
    if (*fixed != enc) { *err = msg; return false; }
    return true;
}

static bool korb_re_pp_utf8(const unsigned long cp, uint32_t *const fixed, const char **const err) {
    if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) { *err = "invalid Unicode range"; return false; }
    return cp < 0x80 || korb_re_pp_pin(fixed, KORB_ENC_UTF8, "UTF-8 character in non UTF-8 regexp", err);
}

/* Non-Unicode encodings have no \p{Script}/general-category tables (JIS ones keep the scripts). */
static bool korb_re_pp_prop_bad(const struct korb_vm *const vm, const uint32_t enc, const unsigned char *n, size_t nl)
{
    const char *const en = korb_enc_name_of(vm, enc);
    const bool jis = !strcmp(en, "EUC-JP") || !strcmp(en, "Shift_JIS") || !strcmp(en, "Windows-31J");
    if (!jis && strncmp(en, "ISO-8859", 8) && strncmp(en, "Windows-125", 11) && strncmp(en, "KOI8", 4) &&
        strcmp(en, "GBK") && strcmp(en, "Big5") && strcmp(en, "EUC-KR") && strcmp(en, "US-ASCII") && strcmp(en, "BINARY") && strcmp(en, "ASCII-8BIT"))
        return false;
    char nm[16];
    size_t k = 0;
    if (nl && *n == '^') { n++; nl--; }
    for (size_t i = 0; i < nl; i++) {
        if (n[i] == ' ' || n[i] == '-' || n[i] == '_') continue;
        if (k + 1 >= sizeof nm) return true;
        nm[k++] = (char)tolower(n[i]);
    }
    nm[k] = 0;
    static const char *const posix[] = {"alpha", "alnum", "ascii", "blank", "cntrl", "digit", "graph", "lower", "print", "punct", "space", "upper", "xdigit", "word", NULL};
    static const char *const jisn[] = {"hiragana", "katakana", "han", "latin", "greek", "cyrillic", NULL};
    for (const char *const *q = posix; *q; q++) if (!strcmp(nm, *q)) return false;
    if (jis) for (const char *const *q = jisn; *q; q++) if (!strcmp(nm, *q)) return false;
    return true;
}

/* NULL when the pattern reads in `enc` (*fixed = the encoding its non-ASCII
 * content pins it to, UINT32_MAX for none), else CRuby's reason (a bad property
 * name is written into whybuf when given). */
const char *korb_re_preprocess_check_ex(const struct korb_vm *const vm, const char *const bytes, const uint32_t len,
                                        const uint32_t enc, const bool extended, uint32_t *const fixed,
                                        char *const whybuf, const size_t whyn)
{
    *fixed = UINT32_MAX;
    if (!korb_enc_ascii_compat_idx(vm, enc)) { *fixed = enc; return NULL; }
    const korb_mb_t trans = korb_enc_mb_of(vm, enc);
    const unsigned char *p = (const unsigned char *)bytes, *const end = p + len;
    const char *err = NULL;
    int in_class = 0;
    bool has_property = false;
    const unsigned char *bad_n = NULL;
    size_t bad_nl = 0;
    while (p < end) {
        int chlen = korb_re_pp_mbclen(enc, trans, p, (size_t)(end - p));
        if (chlen <= 0) return "invalid multibyte character";
        if (chlen > 1 || (*p & 0x80)) {
            if (!korb_re_pp_pin(fixed, enc, "non ASCII character in UTF-8 regexp", &err)) return err;
            p += chlen;
            continue;
        }
        const unsigned char c = *p++;
        if (c == '[') { in_class++; continue; }
        if (c == ']') { if (in_class) in_class--; continue; }
        if (c == '#' && extended && !in_class) { while (p < end && *p != '\n') p++; continue; }
        if (c == '(' && !in_class && p + 1 < end && p[0] == '?' && p[1] == '#') {
            while (p < end && *p != ')') p++;
            continue;
        }
        if (c != '\\') continue;
        if (p == end) return "too short escape sequence";
        chlen = korb_re_pp_mbclen(enc, trans, p, (size_t)(end - p));
        if (chlen <= 0) return "invalid multibyte character";
        if (chlen > 1) {
            if (!korb_re_pp_pin(fixed, enc, "non ASCII character in UTF-8 regexp", &err)) return err;
            p += chlen;
            continue;
        }
        const unsigned char e = *p++;
        switch (e) {
          case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
            int v = 0;
            for (const unsigned char *q = p - 1; q < end && q < p + 2 && *q >= '0' && *q <= '7'; q++) v = v * 8 + (*q - '0');
            if (v <= 0177) break;                          /* a backref or a 7-bit octal */
          }
            /* fallthrough */
          case '0': case 'x': case 'c': case 'C': case 'M': {
            p -= 2;
            if (enc == KORB_ENC_USASCII) {
                if (korb_re_pp_esc_byte(&p, end, &err) < 0) return err;
                break;
            }
            unsigned char ch[4];
            size_t n = 0;
            int b = korb_re_pp_esc_byte(&p, end, &err);
            if (b < 0) return err;
            ch[n++] = (unsigned char)b;
            while (n < 4 && korb_re_pp_mbclen(enc, trans, ch, n) == 0) {
                if ((b = korb_re_pp_esc_byte(&p, end, &err)) < 0) return err;
                ch[n++] = (unsigned char)b;
            }
            if (korb_re_pp_mbclen(enc, trans, ch, n) < 0) return "invalid multibyte escape";
            if ((n > 1 || (ch[0] & 0x80)) && !korb_re_pp_pin(fixed, enc, "escaped non ASCII character in UTF-8 regexp", &err)) return err;
            break;
          }
          case 'u':
            if (p == end) return "too short escape sequence";
            if (*p == '{') {
                p++;
                bool any = false;
                for (;;) {
                    while (p < end && isspace(*p)) p++;
                    unsigned long cp = 0;
                    size_t k = 0;
                    for (; p < end && isxdigit(*p); k++, p++) cp = cp * 16 + (unsigned long)(isdigit(*p) ? *p - '0' : (*p | 0x20) - 'a' + 10);
                    if (k == 0) break;
                    if (k > 6) return "invalid Unicode range";
                    if (!korb_re_pp_utf8(cp, fixed, &err)) return err;
                    any = true;
                }
                if (!any) return "invalid Unicode list";
                if (p == end || *p++ != '}') return "invalid Unicode list";
            } else {
                unsigned long cp = 0;
                for (int k = 0; k < 4; k++, p++) {
                    if (p >= end || !isxdigit(*p)) return "invalid Unicode escape";
                    cp = cp * 16 + (unsigned long)(isdigit(*p) ? *p - '0' : (*p | 0x20) - 'a' + 10);
                }
                if (!korb_re_pp_utf8(cp, fixed, &err)) return err;
            }
            break;
          case 'p': case 'P':
            if (*fixed == UINT32_MAX) has_property = true;
            if (p < end) {
                const unsigned char *n = p;
                size_t nl = 1;
                if (*p == '{') {
                    const unsigned char *q = ++n;
                    while (q < end && *q != '}') q++;
                    if (q == end) break;
                    nl = (size_t)(q - n);
                    p = q + 1;
                } else p++;
                if (bad_n == NULL && n[-1] == '{' && korb_re_pp_prop_bad(vm, enc, n, nl)) {
                    bad_n = n;
                    bad_nl = nl;
                    if (nl && *n == '^') { bad_n++; bad_nl--; }   /* CRuby names it without one leading ^ */
                }
            }
            break;
          default:
            break;
        }
    }
    if (bad_n != NULL && *fixed != KORB_ENC_UTF8) {   /* a \u elsewhere makes the pattern UTF-8, which has the tables */
        if (whybuf == NULL) return "invalid character property name";
        snprintf(whybuf, whyn, "invalid character property name {%.*s}", (int)bad_nl, (const char *)bad_n);
        return whybuf;
    }
    if (has_property && *fixed == UINT32_MAX) *fixed = enc;
    return NULL;
}
const char *korb_re_preprocess_check(const struct korb_vm *const vm, const char *const bytes, const uint32_t len,
                                     const uint32_t enc, const bool extended, uint32_t *const fixed)
{
    return korb_re_preprocess_check_ex(vm, bytes, len, enc, extended, fixed, NULL, 0);
}
/* CRuby's message shape for a regexp/subject encoding mismatch. */
static RESULT korb_re_raise_enc_mismatch(CTX *c, korb_value *slots, uint32_t renc, uint32_t senc)
{
    char msg[160];
    snprintf(msg, sizeof msg, "incompatible encoding regexp match (%s regexp with %s string)",
             korb_enc_inspect_name_of(c->vm, renc), korb_enc_inspect_name_of(c->vm, senc));
    return korb_raise_enc_compat_msg(c, slots, msg);
}

/* True when the pattern pins an encoding, so a subject in a different one may
 * be a CompatibilityError.  An unpinned pattern adapts to any ASCII-compatible
 * subject, which is the overwhelmingly common case — keep it off the call. */
static inline bool korb_re_enc_pinned(korb_value re)
{
    const korb_value srcv = VAL2RE(re)->source;
    return (VAL2RE(re)->flags & (64u | 128u | 256u | 512u | KORB_RE_FIXENC | KORB_RE_U8FIX)) != 0 ||
           (KORB_STRING_P(srcv) && KORB_STR_ENC(srcv) >= KORB_ENC_OTHER_MIN);
}

/* CRuby's rb_reg_prepare_enc: an encoding the pattern can't be read in is a
 * CompatibilityError.  Only the pattern's *explicitly* pinned encodings are
 * enforced, so an ordinary ASCII pattern still matches anything. */
static inline __attribute__((always_inline)) RESULT korb_re_check_enc(CTX *c, korb_value *slots, korb_value re, korb_value subj)   /* stays inside korb_re_run */
{
    const uint32_t senc = KORB_STR_ENC(subj);
    if ((VAL2RE(re)->flags & 128u) && senc == KORB_ENC_BINARY) return RESULT_OK(KORB_NIL);   /* EXPERIMENT RENBIN: /n on a binary subject passes every rule below; no walk of the source per match */
    bool re_fixed = false, re_known = false;
    uint32_t renc = korb_re_enc_idx(c->vm, re, &re_fixed, &re_known);
    if (!re_fixed && renc == KORB_ENC_UTF8 && KORB_STRING_P(VAL2RE(re)->source) && korb_str_bytes_ascii(VAL2RE(re)->source))
        renc = KORB_ENC_USASCII;                          /* CRuby tags a 7-bit pattern US-ASCII */

    if (renc == senc) return RESULT_OK(KORB_NIL);         /* rule 1: the same encoding */
    /* Rule 2 of rb_reg_prepare_enc: an ASCII-incompatible subject (UTF-16 etc.)
     * cannot be searched by a pattern in another encoding. */
    if (!korb_enc_ascii_compat_idx(c->vm, senc)) {
        if (UNLIKELY(!korb_enc_bytes_valid(c->vm, senc, korb_str_ptr(VAL2STR(subj)), VAL2STR(subj)->len)))   /* rb_reg_prepare_enc looks at the coderange first */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, senc));
        return korb_re_raise_enc_mismatch(c, slots, renc, senc);
    } else if (re_fixed && re_known && renc != senc) {
        if (!korb_enc_ascii_compat_idx(c->vm, renc) || !korb_str_ascii_only_p(c->vm, subj))
            return korb_re_raise_enc_mismatch(c, slots, renc, senc);
    } else if ((VAL2RE(re)->flags & 128u) && senc != KORB_ENC_BINARY &&
               !korb_str_ascii_only_p(c->vm, subj)) {
        CHECK(korb_warn_r(c, slots, "historical binary regexp match /.../n against %s string",
                          korb_enc_idx_name(c->vm, senc)));
    }
    /* CRuby also raises ArgumentError on a broken subject.  Not done here: it
     * needs the whole subject walked, and without CRuby's cached coderange that
     * is an O(n) tax on every match (measured ~11% on a regex-heavy bench). */
    return RESULT_OK(KORB_NIL);
}

/* CRuby buckets a match by the subject's coderange first, so a subject whose
 * bytes are not valid in its own encoding is an ArgumentError whatever the
 * pattern matches.  sub/gsub/split/scan/index check at their own entry; this is
 * for the plain match forms.  Deliberately NOT inside korb_re_run — the looping
 * methods call that once per match, and checking there would be O(n^2). */
static bool korb_str_utf8_valid(const KorbString *s);   /* fwd (builtins/string.c) */
static RESULT korb_re_check_subject(CTX *c, korb_value *slots, korb_value subj)
{
    if (UNLIKELY(KORB_STRING_P(subj) && korb_str_mb_broken_p(c->vm, subj)))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, KORB_STR_ENC(subj)));
    if (LIKELY(!KORB_STRING_P(subj) || KORB_STR_ENC(subj) != KORB_ENC_UTF8)) {
        if (UNLIKELY(KORB_STRING_P(subj) && KORB_STR_ENC(subj) == KORB_ENC_USASCII && !korb_str_bytes_ascii(subj)))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in US-ASCII");
        return RESULT_OK(KORB_NIL);
    }
    /* a frozen subject cannot change: remember it was valid (graphql's lexer matches one
     * frozen 100 KB query at thousands of positions — the walk was 15% of its time) */
    const uint16_t fl = ((const AroObjectHeader *)(uintptr_t)subj)->flags;
    const bool frozen = (fl & KORB_FL_FROZEN) && !(fl & KORB_FL_CHILLED);
    korb_value *const memo = &c->vm->utf8_ok[((uintptr_t)subj >> 4) & 7u];
    if (frozen && *memo == subj) return RESULT_OK(KORB_NIL);
    if (LIKELY(korb_str_utf8_valid(VAL2STR(subj)))) { if (frozen) *memo = subj; return RESULT_OK(KORB_NIL); }
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in UTF-8");
}

/* ---- UTF-16/32 pattern over a subject in the same encoding.  astrogre reads
 * only bytes or UTF-8, so both sides are decoded to UTF-8 into malloc'd buffers
 * (callers borrow the subject's bytes: no koruby alloc here) and the match
 * offsets are mapped back to the subject's own bytes. */
typedef struct { char *u8; uint32_t *back; uint32_t len; } korb_re_wide_buf;

/* Own copies of string.c's encoders and korb_enc_fixed_unit behind a call:
 * more call sites of those changed LTO's inlining of String#upcase & co. */
static __attribute__((noinline)) uint32_t korb_re_enc_unit(const struct korb_vm *const vm, const uint32_t enc, bool *const be) {
    return korb_enc_fixed_unit(vm, enc, be);
}
static uint32_t korb_re_u8_put(char *const dst, const uint32_t cp) {
    if (cp < 0x80)    { dst[0] = (char)cp; return 1; }
    if (cp < 0x800)   { dst[0] = (char)(0xC0 | (cp >> 6)); dst[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { dst[0] = (char)(0xE0 | (cp >> 12)); dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
                        dst[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    dst[0] = (char)(0xF0 | (cp >> 18)); dst[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    dst[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); dst[3] = (char)(0x80 | (cp & 0x3F)); return 4;
}
/* Decode one character of valid UTF-8 (our own output); *cl gets its length. */
static uint32_t korb_re_u8_get(const unsigned char *const p, const uint32_t avail, uint32_t *const cl) {
    const unsigned char b0 = p[0];
    uint32_t cp, n;
    if (b0 < 0x80) { *cl = 1; return b0; }
    if ((b0 & 0xE0) == 0xC0) { cp = b0 & 0x1F; n = 2; }
    else if ((b0 & 0xF0) == 0xE0) { cp = b0 & 0x0F; n = 3; }
    else { cp = b0 & 0x07; n = 4; }
    for (uint32_t k = 1; k < n && k < avail; k++) cp = (cp << 6) | (p[k] & 0x3F);
    *cl = n;
    return cp;
}
static inline uint32_t korb_re_wide_unit_at(const unsigned char *const p, const uint32_t unit, const bool be) {
    uint32_t v = 0;
    for (uint32_t k = 0; k < unit; k++) v = (v << 8) | p[be ? k : unit - 1 - k];
    return v;
}
/* false on a malformed sequence.  back[u8 off] = source byte offset of that
 * character (back[len] = n). */
static bool korb_re_wide_decode(const unsigned char *const restrict p, const uint32_t n, const uint32_t unit,
                                const bool be, const bool want_back,
                                korb_re_wide_buf *const restrict out)
{
    out->u8 = NULL; out->back = NULL; out->len = 0;
    if (n % unit) return false;
    const size_t cap = (size_t)n * 2 + 1;               /* UTF-16: <= 3 bytes per unit; UTF-32: <= 4 per 4 */
    char *const u8 = malloc(cap);
    uint32_t *const back = want_back ? malloc(cap * sizeof(uint32_t)) : NULL;
    if (u8 == NULL || (want_back && back == NULL)) { free(u8); free(back); return false; }
    uint32_t w = 0, i = 0;
    while (i < n) {
        uint32_t cp = korb_re_wide_unit_at(p + i, unit, be), cl = unit;
        if (unit == 2 && cp >= 0xD800 && cp <= 0xDFFF) {
            if (cp >= 0xDC00 || i + 4 > n) goto bad;
            const uint32_t lo = korb_re_wide_unit_at(p + i + 2, 2, be);
            if (lo < 0xDC00 || lo > 0xDFFF) goto bad;
            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u); cl = 4;
        } else if (unit == 4 && (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) goto bad;
        const uint32_t k = korb_re_u8_put(u8 + w, cp);
        if (back) for (uint32_t j = 0; j < k; j++) back[w + j] = i;
        w += k; i += cl;
    }
    if (back) back[w] = n;
    out->u8 = u8; out->back = back; out->len = w;
    return true;
  bad:
    free(u8); free(back);
    return false;
}
/* An ASCII-compatible multi-byte subject (Shift_JIS, EUC-JP, ...): each character
 * becomes its codepoint, or a private-use one when it has none, so `.` and `\X`
 * step whole characters.  false on a malformed sequence (CRuby raises too). */
/* An ASCII-compatible single-byte encoding with a code table (ISO-8859-*, KOI8-*, Windows-125x): its high bytes are
 * matched as their Unicode characters, so case folding and \w see letters (CRuby's per-encoding case tables) */
static bool korb_re_sb_table(const struct korb_vm *const vm, const uint32_t enc, struct korb_tc *const tc) {
    return enc >= KORB_ENC_OTHER_MIN && KORB_ENC_SB(vm, enc) && korb_enc_ascii_compat_idx(vm, enc) &&
           korb_tc_find(korb_enc_name_of(vm, enc), tc) && tc->kind == KTC_SB;
}
static uint32_t korb_re_sb_cp(const struct korb_tc *const tc, const unsigned char b) {
    if (b < 0x80) return b;
    const uint32_t cp = tc->sb[b - 0x80];
    return cp ? cp : 0xF0000u + b;                       /* an unmapped byte: a private-use stand-in, one character */
}
static bool korb_re_mb_decode(const struct korb_vm *const vm, const uint32_t enc, const unsigned char *const restrict p,
                              const uint32_t n, const bool want_back, korb_re_wide_buf *const restrict out)
{
    out->u8 = NULL; out->back = NULL; out->len = 0;
    const korb_mb_t trans = korb_enc_mb_of(vm, enc);
    if (trans == 0) {
        struct korb_tc st;
        if (!korb_re_sb_table(vm, enc, &st)) return false;
        char *const u8 = malloc((size_t)n * 4 + 1);
        uint32_t *const back = want_back ? malloc(((size_t)n * 4 + 1) * sizeof(uint32_t)) : NULL;
        if (u8 == NULL || (want_back && back == NULL)) { free(u8); free(back); return false; }
        uint32_t w = 0;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t k = korb_re_u8_put(u8 + w, korb_re_sb_cp(&st, p[i]));
            if (back) for (uint32_t j = 0; j < k; j++) back[w + j] = i;
            w += k;
        }
        if (back) back[w] = n;
        out->u8 = u8; out->back = back; out->len = w;
        return true;
    }
    struct korb_tc tc;
    const bool have_tc = korb_tc_find(korb_enc_name_of(vm, enc), &tc) && (tc.kind == KTC_MB || tc.kind == KTC_DB);
    const size_t cap = (size_t)n * 4 + 1;
    char *const u8 = malloc(cap);
    uint32_t *const back = want_back ? malloc(cap * sizeof(uint32_t)) : NULL;
    if (u8 == NULL || (want_back && back == NULL)) { free(u8); free(back); return false; }
    uint32_t w = 0, i = 0;
    while (i < n) {
        const int32_t l = korb_mb_len(trans, p, i, n);
        if (l <= 0) { free(u8); free(back); return false; }
        uint32_t cp;
        if (l == 1 && p[i] < 0x80) cp = p[i];
        else if (!have_tc || korb_tc_decode(&tc, p + i, (size_t)l, &cp) != (uint32_t)l) {
            uint32_t v = 0;
            for (int32_t k = 0; k < l; k++) v = (v << 8) | p[i + k];
            cp = (l <= 2 ? 0xF0000u : 0x100000u) + (v & 0xFFFFu);
        }
        const uint32_t k = korb_re_u8_put(u8 + w, cp);
        if (back) for (uint32_t j = 0; j < k; j++) back[w + j] = i;
        w += k; i += (uint32_t)l;
    }
    if (back) back[w] = n;
    out->u8 = u8; out->back = back; out->len = w;
    return true;
}
/* Runs of `\xHH` in a pattern for an ASCII-compatible multi-byte encoding name
 * that encoding's bytes; the engine sees UTF-8, so turn each complete character
 * into its UTF-8 form (Onigmo reads them as one character). */
static bool korb_re_mb_hex_escapes(const struct korb_vm *const vm, const uint32_t enc, korb_re_wide_buf *const restrict pw)
{
    const korb_mb_t trans = korb_enc_mb_of(vm, enc);
    if (memmem(pw->u8, pw->len, "\\x", 2) == NULL) return true;
    struct korb_tc st;
    if (trans == 0) {                                 /* single-byte: each `\xHH` >= 0x80 is that byte's character */
        if (!korb_re_sb_table(vm, enc, &st)) return true;
        const char *const src = pw->u8;
        const uint32_t n = pw->len;
        char *const out = malloc((size_t)n + 1);
        if (out == NULL) return false;
        uint32_t w = 0, i = 0;
        while (i < n) {
            if (src[i] != '\\' || i + 1 >= n) { out[w++] = src[i++]; continue; }
            if (src[i + 1] != 'x' || i + 3 >= n || !isxdigit((unsigned char)src[i + 2]) || !isxdigit((unsigned char)src[i + 3])) {
                out[w++] = src[i++]; out[w++] = src[i++]; continue;
            }
            const char h[3] = { src[i + 2], src[i + 3], 0 };
            const unsigned char b = (unsigned char)strtoul(h, NULL, 16);
            if (b < 0x80) { memcpy(out + w, src + i, 4); w += 4; i += 4; continue; }
            char u[4];
            const uint32_t ul = korb_re_u8_put(u, korb_re_sb_cp(&st, b));   /* at most 4 bytes: fits the 4 it replaces */
            memcpy(out + w, u, ul); w += ul; i += 4;
        }
        free(pw->u8);
        pw->u8 = out; pw->len = w;
        return true;
    }
    struct korb_tc tc;
    const bool have_tc = korb_tc_find(korb_enc_name_of(vm, enc), &tc) && (tc.kind == KTC_MB || tc.kind == KTC_DB);
    const char *const src = pw->u8;
    const uint32_t n = pw->len;
    char *const out = malloc((size_t)n + 1);
    if (out == NULL) return false;
    uint32_t w = 0, i = 0;
    while (i < n) {
        if (src[i] != '\\' || i + 1 >= n) { out[w++] = src[i++]; continue; }
        if (src[i + 1] != 'x') { out[w++] = src[i++]; out[w++] = src[i++]; continue; }
        unsigned char b[64]; uint32_t pos[65], nb = 0, j = i;
        while (nb < 64 && j + 3 < n && src[j] == '\\' && src[j + 1] == 'x' && isxdigit((unsigned char)src[j + 2]) && isxdigit((unsigned char)src[j + 3])) {
            const char h[3] = { src[j + 2], src[j + 3], 0 };
            pos[nb] = j; b[nb++] = (unsigned char)strtoul(h, NULL, 16); j += 4;
        }
        pos[nb] = j;
        if (nb == 0) { out[w++] = src[i++]; out[w++] = src[i++]; continue; }
        uint32_t k = 0;
        while (k < nb) {
            const int32_t l = b[k] < 0x80 ? 1 : korb_mb_len(trans, b, k, nb);
            uint32_t cp;
            if (l > 1 && have_tc && korb_tc_decode(&tc, b + k, (size_t)l, &cp) == (uint32_t)l && cp >= 0x80) {
                char u[4];
                const uint32_t ul = korb_re_u8_put(u, cp);
                if (ul <= pos[k + l] - pos[k]) { memcpy(out + w, u, ul); w += ul; k += (uint32_t)l; continue; }
            }
            memcpy(out + w, src + pos[k], pos[k + 1] - pos[k]); w += pos[k + 1] - pos[k]; k++;
        }
        i = j;
    }
    free(pw->u8);
    pw->u8 = out; pw->len = w;
    return true;
}
/* UTF-16/32 patterns reach Onigmo's own escape reader, where `\x{H..}` is a code point (the ASCII-compatible
 * encodings go through rb_reg_preprocess, which rejects it).  The engine sees UTF-8, so rewrite each `\x{H..}`
 * to the character itself; `\x{` without hex digits and `}` is a literal `x`.  1 ok, 0 error (*why set), -1 no memory. */
static int korb_re_wide_xbrace(korb_re_wide_buf *const restrict pw, const bool extended, const uint32_t unit, const char **const restrict why)
{
    if (memmem(pw->u8, pw->len, "\\x", 2) == NULL && memmem(pw->u8, pw->len, "\\u", 2) == NULL) return 1;
    const char *const src = pw->u8;
    const uint32_t n = pw->len;
    char *const out = malloc((size_t)n + 1);
    if (out == NULL) return -1;
    uint32_t w = 0, i = 0, cls = 0;
    bool ext = extended;
    while (i < n) {
        const char ch = src[i];
        if (ch == '(' && i + 2 < n && src[i + 1] == '?' && src[i + 2] == '#') {   /* (?#...) is skipped unread */
            while (i < n && src[i] != ')') { if (src[i] == '\\' && i + 1 < n) out[w++] = src[i++]; out[w++] = src[i++]; }
            continue;
        }
        if (ch == '(' && i + 2 < n && src[i + 1] == '?') {                       /* (?x) / (?x:..): extended from here on */
            for (uint32_t j = i + 2; j < n && (isalpha((unsigned char)src[j]) || src[j] == '-'); j++) {
                if (src[j] == '-') break;
                if (src[j] == 'x') { ext = true; break; }
            }
        }
        if (ch == '[') cls++;
        else if (ch == ']' && cls) cls--;
        else if (ch == '#' && ext && !cls) {                                      /* a comment to the end of the line */
            while (i < n && src[i] != '\n') out[w++] = src[i++];
            continue;
        }
        if (ch != '\\' || i + 1 >= n) { out[w++] = src[i++]; continue; }
        if (src[i + 1] == 'u') { out[w++] = 'u'; i += 2; continue; }   /* no \uHHHH here: a literal u (observed in CRuby) */
        if (src[i + 1] == 'x' && i + 2 < n && src[i + 2] != '{') {              /* a run of raw bytes \xHH must fill whole code units */
            uint32_t j = i, nb = 0;
            while (j + 2 < n && src[j] == '\\' && src[j + 1] == 'x' && isxdigit((unsigned char)src[j + 2])) {
                j += 3; if (j < n && isxdigit((unsigned char)src[j])) j++;
                nb++;
            }
            if (nb % unit != 0) { free(out); *why = "too short multibyte code string"; return 0; }
            if (nb > 0) { memcpy(out + w, src + i, j - i); w += j - i; i = j; continue; }   /* the whole run is one unit of work */
        }
        if (src[i + 1] != 'x' || i + 2 >= n || src[i + 2] != '{') { out[w++] = src[i++]; out[w++] = src[i++]; continue; }
        uint32_t j = i + 3, nd = 0;
        uint64_t v = 0;
        bool big = false;
        while (j < n && nd < 8 && isxdigit((unsigned char)src[j])) {
            v = v * 16 + (uint64_t)(isdigit((unsigned char)src[j]) ? src[j] - '0' : (src[j] | 0x20) - 'a' + 10);
            j++; nd++;
        }
        if (v > 0x7FFFFFFFu) big = true;
        if (big) { free(out); *why = "too big wide-char value"; return 0; }
        if (j < n && isxdigit((unsigned char)src[j])) { free(out); *why = "too long wide-char value"; return 0; }
        if (nd > 0 && j < n && src[j] == '}') {
            if (v > 0x10FFFFu || (v >= 0xD800u && v <= 0xDFFFu)) { free(out); *why = "invalid code point value"; return 0; }
            if (v < 0x80) w += (uint32_t)sprintf(out + w, "\\x%02X", (unsigned)v);
            else w += korb_re_u8_put(out + w, (uint32_t)v);
            i = j + 1;
        } else { out[w++] = 'x'; i += 2; }                                         /* a literal x; the `{` is read next */
    }
    free(pw->u8);
    pw->u8 = out; pw->len = w;
    return 1;
}
/* The code unit (2/4) when `re` is a UTF-16/32 pattern and `senc` is its own
 * encoding; 1 for an ASCII-compatible multi-byte `senc` with a pattern in it or
 * ASCII-only; else 0. */
static uint32_t korb_re_wide_unit(const struct korb_vm *const vm, const korb_value re, const uint32_t senc, bool *const be) {
    const korb_value src = VAL2RE(re)->source;
    if (!KORB_STRING_P(src)) return 0;
    if (KORB_STR_ENC(src) == senc) {
        const uint32_t u = korb_re_enc_unit(vm, senc, be);
        if (u) return u;
    } else if (!korb_str_bytes_ascii(src)) return 0;
    if (senc >= KORB_ENC_OTHER_MIN && !KORB_ENC_SB(vm, senc) && korb_enc_ascii_compat_idx(vm, senc) &&
        korb_enc_mb_of(vm, senc) != 0) return 1;
    struct korb_tc st;
    return korb_re_sb_table(vm, senc, &st) ? 1 : 0;
}
/* A scanner re-matches the same subject from advancing offsets; decoding it on
 * every call made a UTF-16 CSV parse O(n^2) in the decode.  One entry per VM,
 * validated by content (no mutation hook on strings), so the hit costs a memcmp. */
typedef struct { uint32_t enc, n; char *wide; korb_re_wide_buf u; } korb_re_wide_cache;

static const korb_re_wide_buf *korb_re_wide_subject(struct korb_vm *const vm, const char *const sb, const uint32_t n,
                                                    const uint32_t enc, const uint32_t unit, const bool be)
{
    korb_re_wide_cache *wc = vm->re_wide_cache;
    if (wc && wc->enc == enc && wc->n == n && memcmp(wc->wide, sb, n) == 0) return &wc->u;
    korb_re_wide_buf u;
    if (!(unit == 1 ? korb_re_mb_decode(vm, enc, (const unsigned char *)sb, n, true, &u)
                    : korb_re_wide_decode((const unsigned char *)sb, n, unit, be, true, &u))) return NULL;
    char *const wide = malloc(n ? n : 1);
    if (wide == NULL) { free(u.u8); free(u.back); return NULL; }
    memcpy(wide, sb, n);
    if (wc == NULL) {
        wc = calloc(1, sizeof *wc);
        if (wc == NULL) { free(wide); free(u.u8); free(u.back); return NULL; }
        vm->re_wide_cache = wc;
    }
    free(wc->wide); free(wc->u.u8); free(wc->u.back);
    wc->enc = enc; wc->n = n; wc->wide = wide; wc->u = u;
    return &wc->u;
}
/* Byte length of the character at i, for an empty match's one-character step:
 * UTF-8 as before, the UTF-16/32 families by code unit / surrogate pair. */
static inline uint32_t korb_re_char_len(const struct korb_vm *const vm, const uint32_t enc,
                                        const unsigned char *const p, const uint32_t i, const uint32_t n) {
    if (LIKELY(enc < KORB_ENC_OTHER_MIN)) { const uint32_t l = korb_utf8_seq_len(p, i, n); return l ? l : 1; }
    bool be = false;
    const uint32_t unit = korb_re_enc_unit(vm, enc, &be);
    if (unit == 0) {
        const korb_mb_t trans = korb_enc_mb_of(vm, enc);
        if (trans && korb_enc_ascii_compat_idx(vm, enc)) { const int32_t l = korb_mb_len(trans, p, i, n); return l > 0 ? (uint32_t)l : 1; }
        const uint32_t l = korb_utf8_seq_len(p, i, n); return l ? l : 1;   /* as before */
    }
    if (i + unit > n) return n - i;
    if (unit == 2) {
        const uint32_t hi = korb_re_wide_unit_at(p + i, 2, be);
        if (hi >= 0xD800 && hi <= 0xDBFF && i + 4 <= n) return 4;
    }
    return unit;
}
/* What astrogre reads `enc` in without transcoding (koruby_re_scheme_of: the one table, in the bridge), -1 none. */
static int korb_re_enc_scheme(struct korb_vm *const vm, const uint32_t enc) {
    if (enc >= KORB_STR_ENC_MAX || vm->re_exec_sch_fn.fn == NULL || vm->re_scheme_of_fn.fn == NULL) return -1;
    if (vm->re_enc_sch[enc] == 0) {
        const char *const tc = getenv("KORUBY_RE_TRANSCODE");   /* EXPERIMENT RESCH: 1 = transcode as before (A/B) */
        const int s = tc && *tc == '1' ? -1 : vm->re_scheme_of_fn.fn(korb_enc_name_of(vm, enc));
        vm->re_enc_sch[enc] = (int8_t)(s >= 0 && s < 127 ? s + 1 : -1);
    }
    return vm->re_enc_sch[enc] > 0 ? vm->re_enc_sch[enc] - 1 : -1;
}
/* The engine's return codes, plus -3 = malformed subject, -4 = malformed pattern.  m may be NULL. */
static __attribute__((noinline, cold)) int
korb_re_exec_wide(struct korb_vm *const vm, const korb_re_exec_fn_t fn, const korb_value re,
                             const char *const sb, const uint32_t slen, const uint32_t senc,
                             const uint32_t unit, const bool be, const size_t startb, korb_re_match_t *const m)
{
    if (startb > slen) { if (m) m->matched = 0; return 0; }
    const KorbString *const pat = VAL2STR(VAL2RE(re)->source);
    if (unit == 1) {                                     /* Shift_JIS / EUC-JP: matched in their own bytes, no transcoding */
        const int sch = korb_re_enc_scheme(vm, senc);
        if (sch >= 0) {
            const int rc = vm->re_exec_sch_fn.fn(korb_str_ptr(pat), pat->len, VAL2RE(re)->flags & ~(KORB_RE_DERIVED | 128u),
                                                 (unsigned)sch, sb, slen, startb, m);
            if (rc != -6) return rc;                     /* -6: a feature the scheme lacks yet (look-behind, \X, ...): transcode below */
        }
    }
    korb_re_wide_buf pw;
    if (unit == 1 && korb_str_bytes_ascii((korb_value)(uintptr_t)pat)) {
        pw.u8 = malloc(pat->len ? pat->len : 1); pw.len = pat->len;
        if (pw.u8 == NULL) return -4;
        memcpy(pw.u8, korb_str_ptr(pat), pat->len);
    } else if (!(unit == 1 ? korb_re_mb_decode(vm, senc, (const unsigned char *)korb_str_ptr(pat), pat->len, false, &pw)
                           : korb_re_wide_decode((const unsigned char *)korb_str_ptr(pat), pat->len, unit, be, false, &pw))) return -4;
    if (unit == 1 && !korb_re_mb_hex_escapes(vm, senc, &pw)) { free(pw.u8); return -4; }
    if (unit != 1) {
        const char *xwhy = NULL;
        if (korb_re_wide_xbrace(&pw, (VAL2RE(re)->flags & 8u) != 0, unit, &xwhy) != 1) { free(pw.u8); return -4; }
    }
    const korb_re_wide_buf *const sw = korb_re_wide_subject(vm, sb, slen, senc, unit, be);
    if (sw == NULL) { free(pw.u8); return -3; }
    uint32_t lo = 0, hi = sw->len;                       /* first UTF-8 offset whose character starts at/after startb */
    while (lo < hi) { const uint32_t mid = lo + (hi - lo) / 2; if (sw->back[mid] < startb) lo = mid + 1; else hi = mid; }
    const uint32_t *const back = sw->back;               /* the engine does not re-enter here: sw stays live */
    const int rc = fn.fn(pw.u8, pw.len, VAL2RE(re)->flags & ~(KORB_RE_DERIVED | 128u), sw->u8, sw->len, lo, m);
    if (rc == 1 && m)
        for (int g = 0; g <= m->n_groups; g++)
            if (m->starts[g] >= 0) { m->starts[g] = back[m->starts[g]]; m->ends[g] = back[m->ends[g]]; }
    free(pw.u8);
    return rc;
}
/* korb_re_run for a pattern whose source is in the subject's own encoding:
 * true/false when that is UTF-16/32, nil to fall through.  Out of line so
 * korb_re_run keeps no address-taken local (a stack canary on every match). */
static __attribute__((noinline, cold)) RESULT
korb_re_run_wide(CTX *c, korb_value *slots, korb_value re, korb_value subj, size_t startb, korb_re_match_t *m,
                 const korb_re_exec_fn_t fn)
{
    bool be = false;
    const uint32_t unit = korb_re_wide_unit(c->vm, re, KORB_STR_ENC(subj), &be);
    if (unit == 0) return RESULT_OK(KORB_NIL);
    const KorbString *const s = VAL2STR(subj);
    const int rc = korb_re_exec_wide(c->vm, fn, re, korb_str_ptr(s), s->len, KORB_STR_ENC(subj), unit, be, startb, m);
    if (UNLIKELY(rc < 0)) {
        const char *const en = korb_enc_name_of(c->vm, KORB_STR_ENC(subj));
        if (rc == -3) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", en);
        if (rc == -4) return korb_raise(c, slots, KORB_E_REGEXP, 0, "invalid multibyte character in %s regexp", en);
        if (rc == -2) return korb_raise(c, slots, KORB_E_REGEXP, 0, "regexp match stack overflow");
        if (rc == -5) return korb_raise_nested(c, slots, "Regexp", "TimeoutError", "regexp match timeout");
        const char *const em = korb_re_error(c->vm);
        return korb_raise(c, slots, KORB_E_REGEXP, 0, "%s", em ? em : "invalid regular expression");
    }
    return RESULT_OK(rc == 1 ? KORB_TRUE : KORB_FALSE);
}

/* A pattern written in a single-byte encoding (BINARY, ISO-8859-x, Windows-125x)
 * with bytes past ASCII matches byte-wise whatever the subject: its \xAD is a
 * character of its own, not a broken UTF-8 lead (prawn's Windows-1252 line wrap). */
static inline bool korb_re_pat_bytewise_p(const struct korb_vm *const vm, const korb_value re) {
    const korb_value src = VAL2RE(re)->source;
    if (!KORB_STRING_P(src)) return false;
    const uint32_t e = KORB_STR_ENC(src);
    return (e == KORB_ENC_BINARY || (e >= KORB_ENC_OTHER_MIN && KORB_ENC_SB(vm, e))) && !korb_str_bytes_ascii(src);
}
/* The engine's match time limit: a Regexp.new(timeout:) one for its own matches,
 * Regexp.timeout otherwise. */
static __attribute__((cold, noinline)) void korb_re_timeout_set(const struct korb_vm *const vm, const korb_value secs) {
    if (vm->re_timeout_fn.fn == NULL) return;
    const double d = FIXNUM_P(secs) ? (double)FIX2LONG(secs) : KORB_FLOAT_P(secs) ? korb_float_val(secs) : vm->re_timeout_sec;
    vm->re_timeout_fn.fn(d);
}
static __attribute__((cold, noinline)) void korb_re_timeout_restore(const struct korb_vm *const vm) {
    if (vm->re_timeout_fn.fn) vm->re_timeout_fn.fn(vm->re_timeout_sec);
}
/* CRuby keeps a timeout as uint64 nanoseconds: seconds >= 2**63 clamp to the maximum ((2**64-1)/1e9), a value whose
 * nanoseconds overflow the uint64 reads back as none, and anything below 1 ns is none.  Returns 0 for none. */
static double korb_timeout_norm(const double d) {
    uint64_t ns;
    if (d >= 9223372036854775808.0) ns = UINT64_MAX;
    else { const double x = d * 1e9; ns = x >= 18446744073709551616.0 ? 0 : (uint64_t)x; }
    return ns == 0 ? 0.0 : (double)ns / 1e9;
}
/* Regexp.__timeout_norm(float) → the stored Float, or nil — the prelude's Regexp.timeout= */
static RESULT korb_m_re_timeout_norm(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value v = KORB_SLICE_GET(a, 0);
    const double r = KORB_FLOAT_P(v) ? korb_timeout_norm(korb_float_val(v)) : 0.0;
    return r == 0.0 ? RESULT_OK(KORB_NIL) : korb_float_new(c, slots, r);
}
/* Regexp.__set_timeout(secs | nil) — the prelude's Regexp.timeout= */
static RESULT korb_m_re_set_timeout(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)self;
    const korb_value v = KORB_SLICE_GET(a, 0);
    (void)korb_re_load(c->vm);
    c->vm->re_timeout_sec = FIXNUM_P(v) ? (double)FIX2LONG(v) : KORB_FLOAT_P(v) ? korb_float_val(v) : 0.0;
    korb_re_timeout_restore(c->vm);
    return RESULT_OK(v);
}
/* korb_re_run's engine failure: -5 past the timeout, -2 the C-stack floor, else a bad pattern */
static __attribute__((cold, noinline)) RESULT korb_re_run_raise(CTX *c, korb_value *slots, const int rc) {
    if (rc == -5) return korb_raise_nested(c, slots, "Regexp", "TimeoutError", "regexp match timeout");
    if (rc == -2) return korb_raise(c, slots, KORB_E_REGEXP, 0, "regexp match stack overflow");
    const char *const m = korb_re_error(c->vm);
    return korb_raise(c, slots, KORB_E_REGEXP, 0, "%s", m ? m : "invalid regular expression");
}
/* korb_re_run for a Regexp.new(timeout:): the engine runs under its own limit */
static __attribute__((cold, noinline)) RESULT
korb_re_run_timed(CTX *c, korb_value *slots, const KorbRegexp *const rp, const KorbString *const pat,
                  const unsigned eff_flags, const KorbString *const s, const size_t startb, korb_re_match_t *m,
                  const korb_re_exec_fn_t fn)
{
    korb_re_timeout_set(c->vm, rp->timeout);
    const int rc = fn.fn(korb_str_ptr(pat), pat->len, eff_flags, korb_str_ptr(s), s->len, startb, m);
    korb_re_timeout_restore(c->vm);
    if (UNLIKELY(rc < 0)) return korb_re_run_raise(c, slots, rc);
    return RESULT_OK(rc == 1 ? KORB_TRUE : KORB_FALSE);
}
/* ---- low-level engine call (no koruby alloc inside → subject bytes stable) */
static RESULT korb_re_run(CTX *c, korb_value *slots, korb_value re, korb_value subj, size_t startb, korb_re_match_t *m) {
    if (UNLIKELY(!KORB_REGEXP_P(re) || !KORB_STRING_P(subj))) return RESULT_OK(KORB_FALSE);
    const korb_re_exec_fn_t fn = korb_re_load(c->vm);
    if (UNLIKELY(fn.fn == NULL)) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "Regexp engine (koruby_regex.so) unavailable");
    /* EXPERIMENT REFLOOR: the handle path hands this stack's floor to the engine per call; the other paths set it first */
    /* Also gate on the SUBJECT: rule 2 (ASCII-incompatible subject) does not
     * depend on the pattern, so a plain ASCII regexp must reach the check too. */
    const bool sb_subj = KORB_ENC_SB(c->vm, KORB_STR_ENC(subj));
    if (sb_subj) korb_re_u8_flags(c->vm, re);            /* U8FIX decides the pin and the mode below */
    if (UNLIKELY(korb_re_enc_pinned(re) || KORB_STR_ENC(subj) >= KORB_ENC_OTHER_MIN)) {
        slots[0] = re; slots[1] = subj;                   /* the /n warning allocates: re and subj may move */
        CHECK(korb_re_check_enc(c, slots + 2, re, subj));
        re = slots[0]; subj = slots[1];
        if (KORB_STR_ENC(subj) >= KORB_ENC_OTHER_MIN && KORB_STRING_P(VAL2RE(re)->source)) {
            korb_re_sync_floor(c);
            const RESULT wr = korb_re_run_wide(c, slots, re, subj, startb, m, fn);
            if (wr.state != KORB_NORMAL || wr.value != KORB_NIL) return wr;
        }
    }
    const KorbString *const pat = VAL2STR(VAL2RE(re)->source), *const s = VAL2STR(subj);
    if (startb > s->len) { m->matched = 0; return RESULT_OK(KORB_FALSE); }
    /* Encoding: a /n regex, or a single-byte subject (BINARY / US-ASCII), matches
     * byte-wise (astrogre PR_FLAGS_ASCII_8BIT=128); UTF-8 subjects match by
     * codepoint.  So `.` on a binary string consumes one byte, not a codepoint. */
    unsigned eff_flags = VAL2RE(re)->flags;
    if (sb_subj && !(eff_flags & (512u | KORB_RE_U8FIX))) eff_flags |= 128u;   /* a UTF-8-fixed pattern passed korb_re_check_enc: the subject is ASCII */
    if (!(eff_flags & 128u) && UNLIKELY(KORB_STR_ENC(VAL2RE(re)->source) != KORB_ENC_UTF8) && korb_re_pat_bytewise_p(c->vm, re)) eff_flags |= 128u;   /* EXPERIMENT RENBIN: already byte-wise = nothing to decide */
    eff_flags &= ~KORB_RE_DERIVED;
    /* The Regexp keeps the engine's handle for (source, eff_flags): the per-match re-hash / memcmp of the
     * source (railsbench: kre_get 0.6% of cycles) goes away; a stale handle (-3: the slot was reused) is re-taken. */
    int rc = -3;
    KorbRegexp *const rp = VAL2RE(re);
    if (LIKELY(c->vm->re_exec_h_fn.fn != NULL)) {
        if (LIKELY(rp->rvalid && rp->rflags == eff_flags))
            rc = c->vm->re_exec_h_fn.fn(rp->rslot, rp->rgen, korb_str_ptr(s), s->len, startb, m, c->cstack_limit);
        if (rc == -3) {
            /* a Regexp.new(timeout:) never keeps a handle, so its matches all come here */
            if (UNLIKELY(rp->timeout != KORB_NIL)) {
                korb_re_sync_floor(c);
                return korb_re_run_timed(c, slots, rp, pat, eff_flags, s, startb, m, fn);
            }
            unsigned slot, gen;
            if (c->vm->re_handle_fn.fn(korb_str_ptr(pat), pat->len, eff_flags, &slot, &gen) == 0) {
                rp->rslot = slot; rp->rgen = gen; rp->rflags = eff_flags; rp->rvalid = 1;
                rc = c->vm->re_exec_h_fn.fn(slot, gen, korb_str_ptr(s), s->len, startb, m, c->cstack_limit);
            }
        }
    }
    if (rc == -3) { korb_re_sync_floor(c); rc = fn.fn(korb_str_ptr(pat), pat->len, eff_flags, korb_str_ptr(s), s->len, startb, m); }
    if (UNLIKELY(rc < 0)) return korb_re_run_raise(c, slots, rc);
    return RESULT_OK(rc == 1 ? KORB_TRUE : KORB_FALSE);
}

/* GC-safe byte-slice of the string rooted at *subjslot (re-reads after alloc).
 * b<0 → nil (unmatched group). */
static RESULT korb_re_slice(CTX *c, korb_value *slots, korb_value *subjslot, long b, long e) {
    if (b < 0) return RESULT_OK(KORB_NIL);
    const long n = (long)VAL2STR(*subjslot)->len;        /* a subject shortened since the match: stay inside it */
    if (e > n) e = n;
    if (b > e) b = e;
    return korb_str_slice_new(c, slots, KORB_REF_AT(subjslot), (uint32_t)b, (uint32_t)(e - b));
}

/* byte offset → character index within `s`.  For single-byte encodings
 * (US-ASCII / ASCII-8BIT) a byte IS a character, so return the offset as-is
 * (else begin/end and StringScanner-style byte callers desync on multibyte). */
static long korb_re_bchar(const struct korb_vm *vm, const KorbString *s, long boff) {
    if (boff <= 0) return 0;
    if (boff >= (long)s->len) boff = (long)s->len;
    return (long)korb_enc_charcount(vm, KORB_STR_ENC((korb_value)(uintptr_t)s), korb_str_ptr(s), (uint32_t)boff);
}

/* Build a MatchData from a completed match `m` over `subj` with source `re`. */
static RESULT korb_re_build_md(CTX *c, korb_value *slots, korb_value subj, korb_value re, const korb_re_match_t *m) {
    slots[0] = subj; slots[1] = re;
    const int ng = m->n_groups;
    slots[2] = UNWRAP(korb_ary_new(c, slots + 3, (uint32_t)(2 * (ng + 1))));
    ARO_GC_COMMON(c)->stats.total_objects--;             /* GC.stat: internal, as CRuby's malloc'd regs */
    {   /* EXPERIMENT MDFILL: fixnums into a fresh Array of that capacity: no barrier, no growth, no call per offset */
        KorbArray *const oa = VAL2ARY(slots[2]);
        korb_value *const op = korb_ary_ptr(oa);
        for (int i = 0; i <= ng; i++) { op[2 * i] = LONG2FIX(m->starts[i]); op[2 * i + 1] = LONG2FIX(m->ends[i]); }
        oa->len = (uint32_t)(2 * (ng + 1));
    }
    /* the subject's bytes now: its buffer, marked so a later in-place change copies first; an inline String that may
     * change has no buffer of its own, so its bytes come along */
    const KorbString *s0 = VAL2STR(slots[0]);
    const bool inl = (const void *)s0->buf == (const void *)s0 &&
                     (s0->head.flags & (KORB_FL_FROZEN | KORB_FL_CHILLED | KORB_FL_CHILLED_SYM)) != KORB_FL_FROZEN;
    const size_t extra = inl ? (((size_t)s0->len + 8) & ~(size_t)7) : 0;
    KorbMatchData *md = korb_alloc_nofill(c, slots + 3, sizeof(KorbMatchData) + extra, KORB_OBJ_MATCHDATA);   /* the edges are set below */
    ARO_STORE(c, md, (korb_value *)(uintptr_t)&md->subject, slots[0]);
    ARO_STORE(c, md, (korb_value *)(uintptr_t)&md->regexp,  slots[1]);
    ARO_STORE(c, md, (korb_value *)(uintptr_t)&md->offsets, slots[2]);
    KorbString *const s = VAL2STR(slots[0]);             /* re-read after the alloc */
    md->slen = s->len; md->pad_ = 0;
    if (inl) { md->sbuf = 0; memcpy(md + 1, korb_str_ptr(s), s->len); }
    else {
        ((AroObjectHeader *)(uintptr_t)s->buf)->flags |= KORB_FL_SBUF_MD;
        ARO_STORE(c, md, (korb_value *)(uintptr_t)&md->sbuf, (korb_value)(uintptr_t)s->buf);
    }
    return RESULT_OK((korb_value)md);
}
/* mdv's subject as it was at the match: the String while it still has those bytes, else a frozen copy of them (kept).
 * force: a frozen String either way (MatchData#string).  slots[0] holds mdv. */
static RESULT korb_md_subject_x(CTX *c, korb_value *slots, const korb_value mdv, const bool force) {
    KorbMatchData *md = VAL2MD(mdv);
    const KorbString *const s = VAL2STR(md->subject);
    const bool same = s->len == md->slen &&
        (md->sbuf ? (korb_value)(uintptr_t)s->buf == md->sbuf : memcmp(korb_str_ptr(s), md + 1, md->slen) == 0);
    if (LIKELY(same) && (!force || (s->head.flags & (KORB_FL_FROZEN | KORB_FL_CHILLED | KORB_FL_CHILLED_SYM)) == KORB_FL_FROZEN))
        return RESULT_OK(md->subject);
    slots[0] = mdv;
    KorbString *const t = korb_str_alloc(c, slots + 1, md->slen);
    md = VAL2MD(slots[0]);                               /* re-read after the alloc */
    memcpy(korb_str_ptr_w(t), korb_md_bytes(md), md->slen);
    KORB_STR_ENC_SET((korb_value)t, KORB_STR_ENC(md->subject));
    t->head.flags |= KORB_FL_FROZEN;
    ARO_STORE(c, md, (korb_value *)(uintptr_t)&md->subject, (korb_value)t);
    ARO_STORE(c, md, (korb_value *)(uintptr_t)&md->sbuf, (korb_value)(uintptr_t)t->buf);   /* never changes now */
    return RESULT_OK((korb_value)t);
}
static RESULT korb_md_subject(CTX *c, korb_value *slots, const korb_value mdv) { return korb_md_subject_x(c, slots, mdv, false); }

/* $~ : stored in the flat const table under "$~".  The table is append-only, so
 * the row is found once and then addressed directly — a match used to pay a
 * linear scan (get) plus the whole const_define path (set). */
static uint32_t korb_re_tilde_sym(struct korb_vm *vm) { return korb_intern_lit(vm, "$~", 2); }
korb_value *korb_re_tilde_cell(CTX *c) {
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(vm->tilde_idx1 == 0)) {
        const uint32_t sym = korb_re_tilde_sym(vm);
        uint32_t ix = korb_const_index(vm, sym);
        if (ix == UINT32_MAX) { korb_const_define(c, sym, KORB_NIL); ix = korb_const_index(vm, sym); }
        vm->tilde_idx1 = ix + 1;
    }
    return &vm->const_vals[vm->tilde_idx1 - 1];
}
static void korb_re_set_lastmatch(CTX *c, korb_value md_or_nil) { *korb_re_tilde_cell(c) = md_or_nil; }
static korb_value korb_re_get_lastmatch(CTX *c) { return *korb_re_tilde_cell(c); }

/* Regexp#=== that also sets $~ (like CRuby's `when /re/` / grep).  Returns the
 * bool result; on a match, $~ becomes the MatchData, else nil.  Only called for
 * Regexp patterns (the caller checks KORB_REGEXP_P first). */
bool korb_re_caseeq_backref(CTX *c, korb_value *slots, korb_value pat, korb_value val) {
    /* MatchData#[]/#pre_match slice their subject as a String, so the subject
     * stored in $~ must be a String — coerce a Symbol to its name here (a fresh
     * String), never store the Symbol itself. */
    slots[1] = pat;                                        /* root FIRST: the Symbol coercion below allocates */
    if (SYMBOL_P(val)) {
        const char *const nm = korb_sym_name(c->vm, SYM2ID(val));
        const RESULT sr = korb_str_new(c, slots + 2, nm, (uint32_t)strlen(nm));
        if (UNLIKELY(sr.state != KORB_NORMAL)) return false;
        val = sr.value;
    } else if (!KORB_STRING_P(val)) { korb_re_set_lastmatch(c, KORB_NIL); return false; }
    slots[0] = val;                                        /* subject (may have just been allocated) */
    const korb_re_exec_fn_t fn = korb_re_load(c->vm);
    if (UNLIKELY(fn.fn == NULL)) return false;
    korb_re_sync_floor(c);
    KORB_RE_MATCH(m);
    bool wbe = false;
    const uint32_t wunit = UNLIKELY(KORB_STR_ENC(slots[0]) >= KORB_ENC_OTHER_MIN)
                         ? korb_re_wide_unit(c->vm, slots[1], KORB_STR_ENC(slots[0]), &wbe) : 0;
    if (UNLIKELY(wunit)) {
        const KorbString *const s = VAL2STR(slots[0]);
        if (korb_re_exec_wide(c->vm, fn, slots[1], korb_str_ptr(s), s->len, KORB_STR_ENC(slots[0]), wunit, wbe, 0, &m) != 1) {
            korb_re_set_lastmatch(c, KORB_NIL); return false;
        }
    } else
    { const KorbString *const s = VAL2STR(slots[0]);       /* re-derive: str_new above may have GC'd */
      const KorbString *const p = VAL2STR(VAL2RE(slots[1])->source);
      unsigned eff = VAL2RE(slots[1])->flags;             /* see korb_re_run: a single-byte subject matches byte-wise */
      if (KORB_ENC_SB(c->vm, KORB_STR_ENC(slots[0])) &&
          (!(korb_re_u8_flags(c->vm, slots[1]) & (512u | KORB_RE_U8FIX)) || !korb_str_bytes_ascii(slots[0]))) eff |= 128u;
      if (UNLIKELY(KORB_STR_ENC(VAL2RE(slots[1])->source) != KORB_ENC_UTF8) && korb_re_pat_bytewise_p(c->vm, slots[1])) eff |= 128u;
      eff &= ~KORB_RE_DERIVED;
      const int r = fn.fn(korb_str_ptr(p), p->len, eff,
                       korb_str_ptr(s), s->len, 0, &m);   /* fn does not allocate → borrows stable */
      if (r != 1) { korb_re_set_lastmatch(c, KORB_NIL); return false; } }
    const RESULT mdr = korb_re_build_md(c, slots + 2, slots[0], slots[1], &m);
    if (UNLIKELY(mdr.state != KORB_NORMAL)) return false;
    korb_re_set_lastmatch(c, mdr.value);
    return true;
}

/* ---- MatchData helpers --------------------------------------------------- */
static long korb_md_off(const KorbMatchData *md, int i, int which) {
    const KorbArray *a = VAL2ARY(md->offsets);
    const uint32_t idx = (uint32_t)(2 * i + which);
    if (idx >= a->len) return -1;
    return FIX2LONG(korb_ary_ptr(a)[idx]);
}
static int korb_md_ngroups(const KorbMatchData *md) { return (int)(VAL2ARY(md->offsets)->len / 2); }
static RESULT korb_md_group(CTX *c, korb_value *slots, korb_value mdv, int i) {
    KorbMatchData *md = VAL2MD(mdv);
    if (i < 0 || i >= korb_md_ngroups(md)) return RESULT_OK(KORB_NIL);
    const long b = korb_md_off(md, i, 0), e = korb_md_off(md, i, 1);
    if (b < 0 || e < 0) return RESULT_OK(KORB_NIL);
    /* Slice via korb_str_slice_new so the capture inherits the SUBJECT's
     * encoding (like pre_match/post_match) — a match over an ASCII-8BIT string
     * must yield ASCII-8BIT captures, else String#length counts UTF-8 chars and
     * byte-based callers (e.g. StringScanner) desync.  Also GC-safe (re-reads). */
    slots[0] = UNWRAP(korb_md_subject(c, slots, mdv));
    return korb_re_slice(c, slots + 1, &slots[0], b, e);
}
/* A String naming a group must be in an encoding compatible with the pattern's (CRuby's IndexError otherwise). */
static bool korb_md_key_enc_ok(CTX *c, korb_value mdv, korb_value k) {
    if (!KORB_STRING_P(k) || korb_str_ascii_only_p(c->vm, k)) return true;
    const korb_value re = VAL2MD(mdv)->regexp;
    return !KORB_REGEXP_P(re) || KORB_STR_ENC(k) == KORB_STR_ENC(VAL2RE(re)->source);
}
/* IndexError for an unknown group name; a NUL in the name shows as `\0` (CRuby) */
static RESULT korb_idx_name_err(CTX *c, korb_value *slots, const char *nm, uint32_t nl);
static RESULT korb_idx_name_err_k(CTX *c, korb_value *slots, const char *nm, uint32_t nl, const korb_value key) {
    if (KORB_STRING_P(key) && KORB_STR_ENC(key) != KORB_ENC_UTF8) {
        /* rb_str_inspect style: a valid char of a Unicode encoding is \uXXXX, of another multibyte one \x{CP}, else \xNN */
        const uint32_t senc = KORB_STR_ENC(key);
        const bool acompat = korb_enc_ascii_compat_idx(c->vm, senc);
        char buf[1024]; size_t o = 0;
        for (uint32_t i = 0; i < nl && o + 24 < sizeof buf; ) {
            const unsigned char b = (unsigned char)nm[i];
            if (acompat && b < 0x80) { if (b == '\0') { buf[o++] = '\\'; buf[o++] = '0'; } else buf[o++] = (char)b; i++; continue; }
            const uint32_t cl = korb_str_char_bytes(c->vm, senc, (const unsigned char *)nm + i, 0, nl - i);
            if (cl >= (acompat ? 2u : 1u) && i + cl <= nl && korb_enc_bytes_valid(c->vm, senc, nm + i, cl)) {
                uint32_t ul; const uint32_t cp = korb_enc_codepoint_at(c->vm, senc, (const unsigned char *)nm + i, 0, nl - i, &ul);
                if (cp == 0) { buf[o++] = '\\'; buf[o++] = '0'; }
                else if (cp < 0x80) buf[o++] = (char)cp;
                else if (!acompat) o += (size_t)snprintf(buf + o, sizeof buf - o, cp < 0x10000 ? "\\u%04X" : "\\u{%X}", cp);
                else o += (size_t)snprintf(buf + o, sizeof buf - o, "\\x{%X}", cp);
                i += cl;
            } else { o += (size_t)snprintf(buf + o, sizeof buf - o, "\\x%02X", b); i++; }
        }
        return korb_raise(c, slots, KORB_E_INDEX, 0, "undefined group name reference: %.*s", (int)o, buf);
    }
    return korb_idx_name_err(c, slots, nm, nl);
}
static RESULT korb_idx_name_err(CTX *c, korb_value *slots, const char *nm, uint32_t nl) {
    char buf[1024]; size_t o = 0;
    for (uint32_t i = 0; i < nl && o + 4 < sizeof buf; i++) {
        const unsigned char b = (unsigned char)nm[i];
        if (b == '\0') { buf[o++] = '\\'; buf[o++] = '0'; continue; }
        if (b < 0x80) { buf[o++] = (char)b; continue; }
        const uint32_t cl = b >= 0xF5 ? 0 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC2 ? 2 : 0;   /* a byte that is not valid UTF-8 shows as \xHH (CRuby) */
        uint32_t k = 1;
        while (cl && k < cl && i + k < nl && ((unsigned char)nm[i + k] & 0xC0) == 0x80) k++;
        if (cl && k == cl && o + cl < sizeof buf) { memcpy(buf + o, nm + i, cl); o += cl; i += cl - 1; }
        else o += (size_t)snprintf(buf + o, sizeof buf - o, "\\x%02X", b);
    }
    return korb_raise(c, slots, KORB_E_INDEX, 0, "undefined group name reference: %.*s", (int)o, buf);
}
/* a non-Integer/Symbol/String key: CRuby spells its #to_s (nil is empty, 1.5 is 1.5) */
static RESULT korb_idx_name_err_v(CTX *c, korb_value *slots, const korb_value key) {
    korb_ref pref = SLOTS_PUSH(slots, key);
    korb_ref eref = SLOTS_PUSH(slots, UNWRAP(korb_str_new(c, slots, "", 0)));
    const korb_value ps = UNWRAP(korb_str_interp(c, slots, eref, KORB_REF_GET(pref), 2));
    return korb_idx_name_err(c, slots, korb_str_ptr(VAL2STR(ps)), VAL2STR(ps)->len);
}
/* resolve a named group in md's regexp → group number, or -1. */
static int korb_md_name_idx(CTX *c, korb_value mdv, const char *name, uint32_t nlen) {
    KorbMatchData *md = VAL2MD(mdv);
    if (!KORB_REGEXP_P(md->regexp)) return -1;
    korb_re_named_fn_t nf = c->vm->re_named_fn;
    if (nf.fn == NULL) return -1;
    const KorbString *pat = VAL2STR(VAL2RE(md->regexp)->source);
    const uint32_t flags = VAL2RE(md->regexp)->flags;
    int best = -1, last_defined = -1;   /* duplicate names → the last group that participated (else last defined → nil) */
    const korb_re_name_groups_fn_t gf = c->vm->re_name_groups_fn;
    int gis[32];
    const int gn = gf.fn != NULL ? gf.fn(korb_str_ptr(pat), pat->len, flags, name, nlen, gis, 32) : -2;
    if (gn >= 0 && gn < 32) {
        for (int j = 0; j < gn; j++) { last_defined = gis[j]; if (korb_md_off(md, gis[j], 0) >= 0) best = gis[j]; }
        return best >= 0 ? best : last_defined;
    }
    for (int k = 0; ; k++) {
        int gi = -1;
        uint32_t gnl = 0; const char *gn = nf.fn(korb_str_ptr(pat), pat->len, flags, k, &gi, &gnl);
        if (gn == NULL) break;
        if (gnl == nlen && memcmp(gn, name, nlen) == 0) {
            last_defined = gi;
            if (korb_md_off(md, gi, 0) >= 0) best = gi;
        }
    }
    return best >= 0 ? best : last_defined;
}
/* Collect groups [lo, lo+len) into a fresh Array, Array#[start,length]-style:
 * clamp the upper bound to the group count (no trailing nils beyond the end). */
/* NUM2LONG's two RangeErrors, asked after korb_to_index failed: a Bignum, or a Float outside long (CRuby) */
static RESULT korb_md_big_err(CTX *c, korb_value *slots, const korb_value v) {
    if (KORB_BIGNUM_P(v)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (KORB_FLOAT_P(v)) {
        const double d = korb_float_val(v);
        char b[40];
        if (isnan(d)) snprintf(b, sizeof b, "NaN");                    /* CRuby's flo_to_s style, not %g's nan / inf */
        else if (isinf(d)) snprintf(b, sizeof b, d < 0 ? "-Inf" : "Inf");
        else snprintf(b, sizeof b, "%-.10g", d);
        return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", b);
    }
    return RESULT_OK(KORB_NIL);
}
/* NUM2INT: an index outside int is a RangeError, not a wrapped value (CRuby) */
static RESULT korb_md_int_range(CTX *c, korb_value *slots, const korb_sword_t i) {
    if (UNLIKELY(i > INT_MAX)) return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", (long)i);
    if (UNLIKELY(i < INT_MIN)) return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too small to convert to 'int'", (long)i);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_md_group_slice(CTX *c, korb_value *slots, korb_value mdv, long lo, long len) {
    slots[0] = mdv;
    const int n = korb_md_ngroups(VAL2MD(slots[0]));
    long hi; if (__builtin_add_overflow(lo, len, &hi) || hi > n) hi = n;   /* [1, 2**63-1]: the sum would wrap */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, (uint32_t)(hi > lo ? hi - lo : 0)));
    for (long gi = lo; gi < hi; gi++) {
        slots[2] = UNWRAP(korb_md_group(c, slots + 2, slots[0], (int)gi));   /* participating→str, else nil */
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[1]);
}
static RESULT korb_m_md_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    const korb_value mdv = KORB_REF_GET(self);
    const korb_value k = KORB_SLICE_GET(a, 0);
    if ((SYMBOL_P(k) || KORB_STRING_P(k)) && KORB_SLICE_LEN(a) == 1) {   /* [name] → named group ([name, n] is Array#[]: TypeError below) */
        const char *nm; uint32_t nl;
        if (SYMBOL_P(k)) { nm = korb_sym_name(c->vm, SYM2ID(k)); nl = c->vm->sym_lens[SYM2ID(k)]; }
        else { nm = korb_str_ptr(VAL2STR(k)); nl = VAL2STR(k)->len; }
        int gi = korb_md_key_enc_ok(c, mdv, k) ? korb_md_name_idx(c, mdv, nm, nl) : -1;
        if (gi < 0) return korb_idx_name_err_k(c, slots, nm, nl, k);
        return korb_md_group(c, slots, mdv, gi);
    }
    const int n = korb_md_ngroups(VAL2MD(mdv));
    if (KORB_SLICE_LEN(a) >= 2) {                        /* [start, length] → Array */
        korb_sword_t st = 0, ln = 0;
        if (!korb_to_index(k, &st)) { CHECK(korb_md_big_err(c, slots, k)); return korb_raise_no_int(c, slots, k); }
        if (!korb_to_index(KORB_SLICE_GET(a, 1), &ln)) { CHECK(korb_md_big_err(c, slots, KORB_SLICE_GET(a, 1))); return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1)); }
        if (st < 0) st += n;
        if (st < 0 || st > n || ln < 0) return RESULT_OK(KORB_NIL);
        { long sum; if (__builtin_add_overflow(st, ln, &sum)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "array size too big"); }   /* CRuby's rb_ary_new2(len) */
        return korb_md_group_slice(c, slots, mdv, st, ln);
    }
    if (KORB_RANGE_P(k)) {                                /* [range] → Array */
        const KorbRange *r = VAL2RANGE(k);
        korb_sword_t b = 0, e;
        if (r->rbegin != KORB_NIL) { if (!korb_to_index(r->rbegin, &b)) { CHECK(korb_md_big_err(c, slots, r->rbegin)); return korb_raise_no_int(c, slots, r->rbegin); } }
        if (b < 0) b += n;
        if (r->rend == KORB_NIL) e = n; else { if (!korb_to_index(r->rend, &e)) { CHECK(korb_md_big_err(c, slots, r->rend)); return korb_raise_no_int(c, slots, r->rend); } if (e < 0) e += n; if (!r->exclude_end && e < n) e += 1; if (e > n) e = n; }   /* clamped before +1: 1..2**63-1 would wrap */
        if (b < 0 || b > n) return RESULT_OK(KORB_NIL);
        long len = e - b; if (len < 0) len = 0;
        return korb_md_group_slice(c, slots, mdv, b, len);
    }
    korb_sword_t i = 0;                                       /* [int] → single group (#to_int, else TypeError) */
    if (!korb_to_index(k, &i)) {
        CHECK(korb_md_big_err(c, slots, k));
        korb_value kv = k;
        if (KORB_OBJECT_P(kv)) CHECK(korb_coerce_to_int_pub(c, slots, &kv));
        if (!korb_to_index(kv, &i)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));   /* #to_int may GC: re-read */
    }
    CHECK(korb_md_int_range(c, slots, i));
    if (i < 0) { i += n; if (i <= 0) return RESULT_OK(KORB_NIL); }   /* rb_reg_nth_match: m[-n] is nil, not m[0] */
    if (i >= n) return RESULT_OK(KORB_NIL);
    return korb_md_group(c, slots, KORB_REF_GET(self), (int)i);
}
static RESULT korb_m_md_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = KORB_REF_GET(self);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));
    const int n = korb_md_ngroups(VAL2MD(slots[0]));
    for (int i = 0; i < n; i++) {
        slots[2] = UNWRAP(korb_md_group(c, slots + 2, slots[0], i));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[1]);
}
static RESULT korb_m_md_captures(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = KORB_REF_GET(self);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));
    const int n = korb_md_ngroups(VAL2MD(slots[0]));
    for (int i = 1; i < n; i++) {
        slots[2] = UNWRAP(korb_md_group(c, slots + 2, slots[0], i));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[1]);
}
static RESULT korb_m_md_values_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = KORB_REF_GET(self);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, KORB_SLICE_LEN(a)));
    const int n = korb_md_ngroups(VAL2MD(slots[0]));
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        const korb_value arg = KORB_SLICE_GET(a, j);
        if (KORB_RANGE_P(arg)) {                          /* a Range arg expands to its indices */
            const KorbRange *r = VAL2RANGE(arg);
            korb_sword_t b = 0, e;
            if (r->rbegin != KORB_NIL && !korb_to_index(r->rbegin, &b)) CHECK(korb_md_big_err(c, slots + 2, r->rbegin));
            const korb_sword_t raw_b = b;
            if (b < 0) b += n;
            if (r->rend == KORB_NIL) e = n; else { e = 0; if (!korb_to_index(r->rend, &e)) CHECK(korb_md_big_err(c, slots + 2, r->rend)); if (e < 0) e += n; if (!r->exclude_end && e < LONG_MAX) e += 1; }   /* no +1 past LONG_MAX (rb_range_component_beg_len) */
            /* The message names the range as written, not as resolved. */
            if (UNLIKELY(b < 0)) {                       /* a start past the last group is nil-filled, not an error (CRuby) */
                char rs[64];
                if (r->rend == KORB_NIL) {
                    snprintf(rs, sizeof rs, "%ld%s", (long)raw_b, r->exclude_end ? "..." : "..");
                } else {
                    korb_sword_t raw_e = 0; korb_to_index(r->rend, &raw_e);
                    snprintf(rs, sizeof rs, "%ld%s%ld", (long)raw_b,
                             r->exclude_end ? "..." : "..", (long)raw_e);
                }
                return korb_raise(c, slots, KORB_E_RANGE, 0, "%s out of range", rs);
            }
            if (UNLIKELY(e - b > 0 && (long)VAL2ARY(slots[1])->len + (e - b) >= (LONG_MAX / 8)))   /* rb_ary_store's ARY_MAX_SIZE: raised before the nils are laid out */
                return korb_raise(c, slots + 2, KORB_E_INDEX, 0, "index %ld too big", (long)VAL2ARY(slots[1])->len + (e - b));
            for (long gi = b; gi < e; gi++) {
                slots[2] = (gi >= 0 && gi < n) ? UNWRAP(korb_md_group(c, slots + 2, slots[0], (int)gi)) : KORB_NIL;
                CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2]));
            }
            continue;
        }
        korb_sword_t i = 0; korb_value g = KORB_NIL;
        if (SYMBOL_P(arg) || KORB_STRING_P(arg)) {        /* named-capture reference */
            const char *nm; uint32_t nl;
            if (SYMBOL_P(arg)) { nm = korb_sym_name(c->vm, SYM2ID(arg)); nl = c->vm->sym_lens[SYM2ID(arg)]; }
            else { nm = korb_str_ptr(VAL2STR(arg)); nl = VAL2STR(arg)->len; }
            const int gi = korb_md_key_enc_ok(c, slots[0], arg) ? korb_md_name_idx(c, slots[0], nm, nl) : -1;
            if (gi < 0) return korb_idx_name_err_k(c, slots, nm, nl, arg);
            g = UNWRAP(korb_md_group(c, slots + 2, slots[0], gi));
        } else {                                          /* Integer index, or #to_int (out-of-range → nil) */
            if (!korb_to_index(arg, &i)) {
                CHECK(korb_md_big_err(c, slots + 2, arg));
                korb_value iv = arg;
                if (KORB_OBJECT_P(iv)) CHECK(korb_coerce_to_int_pub(c, slots + 2, &iv));
                if (!korb_to_index(iv, &i))
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, KORB_SLICE_GET(a, j)));   /* #to_int may GC */
            }
            CHECK(korb_md_int_range(c, slots + 2, i));
            if (i < 0) { i += n; if (i <= 0) i = n; }   /* m[-n] is nil, not m[0] */
            if (i >= 0 && i < n) g = UNWRAP(korb_md_group(c, slots + 2, slots[0], (int)i));
        }
        slots[2] = g;
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[1]);
}
static RESULT korb_m_md_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_md_group(c, slots, KORB_REF_GET(self), 0); }
static RESULT korb_m_md_pre(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const long b0 = korb_md_off(VAL2MD(KORB_REF_GET(self)), 0, 0);
    slots[0] = UNWRAP(korb_md_subject(c, slots, KORB_REF_GET(self)));     /* slice the SUBJECT, not the MatchData */
    return korb_re_slice(c, slots + 1, &slots[0], 0, b0);
}
static RESULT korb_m_md_post(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const long e0 = korb_md_off(VAL2MD(KORB_REF_GET(self)), 0, 1), slen = (long)VAL2MD(KORB_REF_GET(self))->slen;
    slots[0] = UNWRAP(korb_md_subject(c, slots, KORB_REF_GET(self)));
    return korb_re_slice(c, slots + 1, &slots[0], e0, slen);
}
/* Resolve a begin/end/offset arg (Integer, or Symbol/String name) to a group
 * index; raises IndexError on an unknown name or out-of-range index. */
static RESULT korb_md_arg_gi(CTX *c, korb_value *slots, korb_value mdv, korb_value arg, int *gi_out) {
    if (SYMBOL_P(arg) || KORB_STRING_P(arg)) {
        const char *nm; uint32_t nl;
        if (SYMBOL_P(arg)) { nm = korb_sym_name(c->vm, SYM2ID(arg)); nl = c->vm->sym_lens[SYM2ID(arg)]; }
        else { nm = korb_str_ptr(VAL2STR(arg)); nl = VAL2STR(arg)->len; }
        int gi = korb_md_name_idx(c, mdv, nm, nl);   /* CRuby compares bytes only here (no encoding check, unlike MatchData#[]) */
        if (gi < 0) return korb_idx_name_err_k(c, slots, nm, nl, arg);
        *gi_out = gi; return RESULT_OK(KORB_TRUE);
    }
    korb_sword_t i = 0;
    if (!korb_to_index(arg, &i)) {                        /* coerce via #to_int */
        CHECK(korb_md_big_err(c, slots, arg));
        slots[0] = mdv;                                   /* park: the probe below runs Ruby */
        korb_value av = arg; RESULT cr = korb_coerce_to_int(c, slots + 1, &av);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        mdv = slots[0];                                   /* re-read the (moved) MatchData */
        if (!korb_to_index(av, &i)) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, av));
    }
    CHECK(korb_md_int_range(c, slots, i));
    const int n = korb_md_ngroups(VAL2MD(mdv));           /* begin/end/offset take no negative index */
    if (i < 0 || i >= n) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %d out of matches", (int)i);
    *gi_out = (int)i; return RESULT_OK(KORB_TRUE);
}
/* which: 0=begin 1=end; bytes=false → char offset, true → byte offset. */
static RESULT korb_md_pos(CTX *c, korb_value *slots, korb_ref self, korb_value arg, int which, bool bytes) {
    int gi = 0; RESULT r = korb_md_arg_gi(c, slots, KORB_REF_GET(self), arg, &gi);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    const long o = korb_md_off(VAL2MD(KORB_REF_GET(self)), gi, which);
    if (o < 0) return RESULT_OK(KORB_NIL);
    if (bytes) return RESULT_OK(LONG2FIX(o));
    const korb_value sv = UNWRAP(korb_md_subject(c, slots, KORB_REF_GET(self)));
    return RESULT_OK(LONG2FIX(korb_re_bchar(c->vm, VAL2STR(sv), o)));
}
static RESULT korb_m_md_begin(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_md_pos(c, slots, self, KORB_SLICE_GET(a, 0), 0, false); }
static RESULT korb_m_md_end(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_md_pos(c, slots, self, KORB_SLICE_GET(a, 0), 1, false); }
static RESULT korb_m_md_bytebegin(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_md_pos(c, slots, self, KORB_SLICE_GET(a, 0), 0, true); }
static RESULT korb_m_md_byteend(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_md_pos(c, slots, self, KORB_SLICE_GET(a, 0), 1, true); }
/* offset(n)/byteoffset(n) → [begin, end] (char- resp. byte-based), accepting an
 * Integer index or a Symbol/String named-capture reference. */
static RESULT korb_md_offset_impl(CTX *c, korb_value *slots, korb_ref self, korb_value arg, bool bytes) {
    int gi = 0; RESULT r = korb_md_arg_gi(c, slots, KORB_REF_GET(self), arg, &gi);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    KorbMatchData *md = VAL2MD(KORB_REF_GET(self));
    const long b = korb_md_off(md, gi, 0), e = korb_md_off(md, gi, 1);
    if (b >= 0 && !bytes) (void)UNWRAP(korb_md_subject(c, slots, KORB_REF_GET(self)));   /* chars count over the match's text */
    slots[0] = KORB_REF_GET(self); slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 2));
    if (b < 0) { CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_NIL)); CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_NIL)); }
    else { const KorbString *const s = VAL2STR(VAL2MD(slots[0])->subject);
           const long bo = bytes ? b : korb_re_bchar(c->vm, s, b), eo = bytes ? e : korb_re_bchar(c->vm, s, e);   /* before the pushes (may GC) */
           CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), LONG2FIX(bo)));
           CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), LONG2FIX(eo))); }
    return RESULT_OK(slots[1]);
}
static RESULT korb_m_md_offset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_md_offset_impl(c, slots, self, KORB_SLICE_GET(a, 0), false); }
static RESULT korb_m_md_byteoffset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_md_offset_impl(c, slots, self, KORB_SLICE_GET(a, 0), true); }
/* match(n) → the nth match substring (or nil); match_length(n) → its length. */
static RESULT korb_m_md_match(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int gi = 0; RESULT r = korb_md_arg_gi(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), &gi);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return korb_md_group(c, slots, KORB_REF_GET(self), gi);
}
static RESULT korb_m_md_match_length(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int gi = 0; RESULT r = korb_md_arg_gi(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), &gi);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    slots[0] = UNWRAP(korb_md_group(c, slots, KORB_REF_GET(self), gi));
    if (slots[0] == KORB_NIL) return RESULT_OK(KORB_NIL);
    const KorbString *g = VAL2STR(slots[0]);
    return RESULT_OK(LONG2FIX((long)korb_enc_charcount(c->vm, KORB_STR_ENC(slots[0]), korb_str_ptr(g), g->len)));
}
/* Ruby 4.1: `md.integer_at(n)` is `md[n]&.to_i`; a capture without digits is 0 (CRuby 86e40fc881, Bug #22422). */
static RESULT korb_m_md_integer_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t argc = KORB_SLICE_LEN(a);
    if (UNLIKELY(argc < 1 || argc > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", argc);
    const int n = korb_md_ngroups(VAL2MD(KORB_REF_GET(self)));
    const korb_value k = KORB_SLICE_GET(a, 0);
    korb_sword_t nth = 0;
    if (FIXNUM_P(k)) {                                 /* CRuby: only a Fixnum is an index; anything else is a group NAME */
        nth = FIX2LONG(k);                             /* out of range is nil, never an error */
        if (nth >= n) return RESULT_OK(KORB_NIL);
        if (nth < 0 && (nth += n) <= 0) return RESULT_OK(KORB_NIL);
    }
    else if (SYMBOL_P(k) || KORB_STRING_P(k)) {
        const char *nm; uint32_t nl;
        if (SYMBOL_P(k)) { nm = korb_sym_name(c->vm, SYM2ID(k)); nl = c->vm->sym_lens[SYM2ID(k)]; }
        else { nm = korb_str_ptr(VAL2STR(k)); nl = VAL2STR(k)->len; }
        const int gi = korb_md_name_idx(c, KORB_REF_GET(self), nm, nl);
        if (gi < 0) return korb_idx_name_err_k(c, slots, nm, nl, k);
        nth = gi;
    }
    else {                                             /* CRuby spells the value itself here; its class is close enough */
        return korb_idx_name_err_v(c, slots, k);
    }
    korb_sword_t base = 10;
    if (argc == 2) {
        korb_value bv = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(!korb_to_index(bv, &base))) {
            RESULT cr = korb_coerce_to_int(c, slots, &bv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (UNLIKELY(cr.value == KORB_FALSE || !korb_to_index(bv, &base)))
                return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
        }
        if (UNLIKELY(base > INT32_MAX || base < INT32_MIN))
            return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", (long)base);
        if (UNLIKELY(base < 0 || (base != 0 && (base < 2 || base > 36))))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid radix %d", (int)base);
    }
    slots[0] = UNWRAP(korb_md_group(c, slots, KORB_REF_GET(self), (int)nth));
    if (slots[0] == KORB_NIL) return RESULT_OK(KORB_NIL);
    slots[1] = LONG2FIX(base);
    return korb_m_str_to_i(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1));
}
static RESULT korb_m_md_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(LONG2FIX(korb_md_ngroups(VAL2MD(KORB_REF_GET(self))))); }
static RESULT korb_m_md_string(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    return korb_md_subject_x(c, slots, KORB_REF_GET(self), true);   /* CRuby: a frozen copy, the same on every call */
}
static RESULT korb_m_md_regexp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(VAL2MD(KORB_REF_GET(self))->regexp); }
static RESULT korb_md_names_into(CTX *c, korb_value *slots, korb_value mdv_or_re, bool is_md, korb_ref dst_ary) {
    if (c->vm->re_named_fn.fn == NULL) korb_re_load(c->vm);   /* ensure the engine is loaded (names before any match) */
    korb_re_named_fn_t nf = c->vm->re_named_fn;
    korb_value rev = is_md ? VAL2MD(mdv_or_re)->regexp : mdv_or_re;
    if (!nf.fn || !KORB_REGEXP_P(rev)) return RESULT_OK(KORB_REF_GET(dst_ary));
    slots[0] = rev;
    for (int k = 0; ; k++) {
        const KorbString *pat = VAL2STR(VAL2RE(slots[0])->source);   /* re-fetch (korb_str_new below moves GC) */
        const uint32_t flags = VAL2RE(slots[0])->flags;
        int gi = -1; uint32_t gnl = 0; const char *gn = nf.fn(korb_str_ptr(pat), pat->len, flags, k, &gi, &gnl);
        if (!gn) break;
        
        bool dup = false;                                /* each name only once */
        const KorbArray *da = VAL2ARY(KORB_REF_GET(dst_ary));
        for (uint32_t j = 0; j < da->len; j++) { const KorbString *e = VAL2STR(korb_ary_ptr(da)[j]); if (e->len == gnl && memcmp(korb_str_ptr(e), gn, gnl) == 0) { dup = true; break; } }
        if (dup) continue;
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, gn, gnl));
        KORB_STR_ENC_SET(slots[1], korb_re_name_enc(c->vm, slots[0]));
        CHECK(korb_ary_push_val(c, slots + 2, dst_ary, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(dst_ary));
}
static RESULT korb_m_md_names(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; slots[0] = KORB_REF_GET(self); slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));
    return korb_md_names_into(c, slots + 2, slots[0], true, KORB_REF_AT(&slots[1]));
}
/* Read a trailing `name: true/false` kwarg Hash (Symbol-keyed); default when absent. */
static bool korb_kw_bool(CTX *c, korb_slice a, const char *name, bool dflt) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n == 0 || !KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) return dflt;
    const korb_value key = ID2SYM(korb_intern(c->vm, name, (uint32_t)strlen(name)));
    int32_t idx = korb_hash_find(VAL2HASH(KORB_SLICE_GET(a, n - 1)), key);
    if (idx < 0) return dflt;
    return KORB_TRUTHY(korb_hash_pairs(VAL2HASH(KORB_SLICE_GET(a, n - 1)))[2 * idx + 1]);
}
static RESULT korb_m_md_named_captures(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t npos = KORB_SLICE_LEN(a);
    if (npos >= 1 && korb_kwargs_hash_p(KORB_SLICE_GET(a, npos - 1))) {   /* only symbolize_names: is a keyword */
        const KorbHash *const kh = VAL2HASH(KORB_SLICE_GET(a, npos - 1));
        for (uint32_t k = 0; k < kh->len; k++) {
            const korb_value key = korb_hash_pairs(kh)[2 * k];
            if (SYMBOL_P(key) && SYM2ID(key) == korb_intern_lit(c->vm, "symbolize_names", 15)) continue;
            slots[1] = key;
            return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "unknown keyword: %s", SYMBOL_P(key) ? KORB_INSPECT_TMP(c, key) : "?");
        }
        npos--;
    }
    KORB_ARGC_CHECK(c, slots, npos, 0, 0);
    const bool symkeys = korb_kw_bool(c, a, "symbolize_names", false);
    slots[0] = KORB_REF_GET(self); slots[1] = UNWRAP(korb_hash_new(c, slots + 1, 0));
    KorbMatchData *md = VAL2MD(slots[0]);
    korb_re_named_fn_t nf = c->vm->re_named_fn;
    if (nf.fn && KORB_REGEXP_P(md->regexp)) {
        for (int k = 0; ; k++) {
            /* re-fetch pattern bytes each iteration: korb_md_group below allocates
             * and the moving GC can relocate the Regexp's source string. */
            const KorbString *pat = VAL2STR(VAL2RE(VAL2MD(slots[0])->regexp)->source);
            const uint32_t flags = VAL2RE(VAL2MD(slots[0])->regexp)->flags;
            int gi = -1; uint32_t gnl = 0; const char *gn = nf.fn(korb_str_ptr(pat), pat->len, flags, k, &gi, &gnl);
            if (!gn) break;
            /* duplicate names → the value of the last group that participated */
            const int best = korb_md_name_idx(c, slots[0], gn, gnl);
            if (symkeys) slots[2] = ID2SYM(korb_intern_enc(c->vm, gn, gnl, korb_re_name_enc(c->vm, VAL2MD(slots[0])->regexp)));
            else { slots[2] = UNWRAP(korb_str_new(c, slots + 2, gn, gnl)); KORB_STR_ENC_SET(slots[2], korb_re_name_enc(c->vm, VAL2MD(slots[0])->regexp)); }
            slots[3] = UNWRAP(korb_md_group(c, slots + 3, slots[0], best));
            CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), slots[3]));
        }
    }
    return RESULT_OK(slots[1]);
}
/* MatchData#== / #eql? (and a Hash key's comparison, korb_value_eq): same subject, same regexp, same offsets */
bool korb_md_equal_p(const korb_value s, const korb_value o) {
    if (!KORB_MATCHDATA_P(o)) return false;
    const KorbMatchData *m1 = VAL2MD(s), *m2 = VAL2MD(o);
    if (m1->slen != m2->slen || memcmp(korb_md_bytes(m1), korb_md_bytes(m2), m1->slen) != 0) return false;
    if (KORB_REGEXP_P(m1->regexp) && KORB_REGEXP_P(m2->regexp)) {
        if (((VAL2RE(m1->regexp)->flags ^ VAL2RE(m2->regexp)->flags) & ~KORB_RE_DERIVED) != 0) return false;
        const KorbString *p1 = VAL2STR(VAL2RE(m1->regexp)->source), *p2 = VAL2STR(VAL2RE(m2->regexp)->source);
        if (p1->len != p2->len || memcmp(korb_str_ptr(p1), korb_str_ptr(p2), p1->len) != 0) return false;
    } else if (m1->regexp != m2->regexp) return false;
    const KorbArray *o1 = VAL2ARY(m1->offsets), *o2 = VAL2ARY(m2->offsets);
    if (o1->len != o2->len) return false;
    for (uint32_t i = 0; i < o1->len; i++) if (korb_ary_ptr(o1)[i] != korb_ary_ptr(o2)[i]) return false;
    return true;
}
static RESULT korb_m_md_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots;
    return RESULT_OK(korb_md_equal_p(KORB_REF_GET(self), KORB_SLICE_GET(a, 0)) ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_md_hash(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    const KorbMatchData *md = VAL2MD(KORB_REF_GET(self));
    const char *const sb = korb_md_bytes(md);
    uint64_t h = 1469598103934665603ULL;                 /* FNV-1a over subject + offsets */
    for (uint32_t i = 0; i < md->slen; i++) { h ^= (unsigned char)sb[i]; h *= 1099511628211ULL; }
    const KorbArray *o = VAL2ARY(md->offsets);
    for (uint32_t i = 0; i < o->len; i++) { h ^= (uint64_t)FIX2LONG(korb_ary_ptr(o)[i]); h *= 1099511628211ULL; }
    return RESULT_OK(LONG2FIX((korb_sword_t)(h & (((korb_word_t)1 << 62) - 1))));
}
/* deconstruct_keys(keys) → named captures as a Symbol-keyed Hash (keys: nil = all,
 * or an Array selecting a subset; returns {} early if a requested key is absent). */
static RESULT korb_m_md_deconstruct_keys(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value keys = KORB_SLICE_GET(a, 0);
    if (keys != KORB_NIL && !KORB_ARRAY_P(keys)) return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Array)", korb_coerce_name(c, keys));
    slots[0] = KORB_REF_GET(self); slots[1] = UNWRAP(korb_hash_new(c, slots + 1, 0));
    KorbMatchData *md = VAL2MD(slots[0]);
    korb_re_named_fn_t nf = c->vm->re_named_fn;
    if (!nf.fn || !KORB_REGEXP_P(md->regexp)) return RESULT_OK(slots[1]);
    if (keys != KORB_NIL) {                               /* subset by the given Symbol keys */
        const uint32_t klen = VAL2ARY(KORB_SLICE_GET(a, 0))->len;   /* re-fetch: korb_hash_new above moved GC */
        uint32_t ng = 0;                                  /* count named groups: more keys than groups → {} */
        for (int k = 0; ; k++) {
            const KorbString *pat = VAL2STR(VAL2RE(VAL2MD(slots[0])->regexp)->source);
            const uint32_t flags = VAL2RE(VAL2MD(slots[0])->regexp)->flags;
            int gi = -1; if (!nf.fn(korb_str_ptr(pat), pat->len, flags, k, &gi, NULL)) break;
            ng++;
        }
        if (klen > ng) return RESULT_OK(slots[1]);
        for (uint32_t i = 0; i < klen; i++) {
            const korb_value kv = korb_ary_ptr(VAL2ARY(KORB_SLICE_GET(a, 0)))[i];   /* re-fetch (moving GC) */
            if (!SYMBOL_P(kv)) return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Symbol)", korb_coerce_name(c, kv));
            const char *nm = korb_sym_name(c->vm, SYM2ID(kv)); const uint32_t nl = c->vm->sym_lens[SYM2ID(kv)];
            const int gi = korb_md_name_idx(c, slots[0], nm, nl);
            if (gi < 0) break;                            /* unknown key → stop (partial match) */
            slots[2] = kv;
            slots[3] = UNWRAP(korb_md_group(c, slots + 3, slots[0], gi));
            CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), slots[3]));
        }
        return RESULT_OK(slots[1]);
    }
    for (int k = 0; ; k++) {
        const KorbString *pat = VAL2STR(VAL2RE(VAL2MD(slots[0])->regexp)->source);   /* re-fetch (GC-moving) */
        const uint32_t flags = VAL2RE(VAL2MD(slots[0])->regexp)->flags;
        int gi = -1; uint32_t gnl = 0; const char *gn = nf.fn(korb_str_ptr(pat), pat->len, flags, k, &gi, &gnl);
        if (!gn) break;
        const int best = korb_md_name_idx(c, slots[0], gn, gnl);
        slots[2] = ID2SYM(korb_intern_enc(c->vm, gn, gnl, korb_re_name_enc(c->vm, VAL2MD(slots[0])->regexp)));
        slots[3] = UNWRAP(korb_md_group(c, slots + 3, slots[0], best));
        CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), slots[3]));
    }
    return RESULT_OK(slots[1]);
}

/* ---- Regexp instance methods --------------------------------------------- */
/* coerce arg → subject String (Symbol → name), or nil for non-strings. */
static RESULT korb_re_subject(CTX *c, korb_value *slots, korb_value v, korb_value *out) {
    if (KORB_STRING_P(v)) { *out = v; return RESULT_OK(KORB_TRUE); }
    if (SYMBOL_P(v)) {                                   /* the whole name (it may hold NUL), in its encoding */
        const uint32_t id = SYM2ID(v);
        *out = UNWRAP(korb_str_new(c, slots, korb_sym_name(c->vm, id), c->vm->sym_lens[id]));
        KORB_STR_ENC_SET(*out, c->vm->sym_encs[id]);
        return RESULT_OK(KORB_TRUE);
    }
    *out = KORB_NIL; return RESULT_OK(KORB_FALSE);
}
/* korb_re_subject said "not String / Symbol": StringValue (#to_str once; a nil or non-String answer is the "can't convert" TypeError, no #to_str "no implicit conversion") */
static RESULT korb_re_subject_to_str(CTX *c, korb_value *slots, korb_value v, korb_value *out) {
    korb_value tmp = v;
    const RESULT cr = korb_coerce_to_str(c, slots, &tmp);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, v));
    *out = tmp;
    return RESULT_OK(KORB_TRUE);
}
/* `re =~ str` / `str =~ re` core: set $~, return match CHAR index (or nil). */
static RESULT korb_re_match_set(CTX *c, korb_value *slots, korb_value re, korb_value str, const bool eqq) {   /* eqq: #=== (a #to_str answering nil is no match) */
    if (!KORB_REGEXP_P(re)) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    if (!KORB_STRING_P(str)) {                            /* coerce Symbol / #to_str; else no match */
        slots[0] = re;                                    /* root re across the coercion alloc */
        if (SYMBOL_P(str)) {
            CHECK(korb_re_subject(c, slots + 1, str, &str));   /* the whole name, in its encoding */
        } else if (KORB_OBJECT_P(str) && korb_responds_to_coerce_p(c, slots + 1, &str, korb_intern_lit(c->vm, "to_str", 6))) {
            slots[1] = str;
            RESULT sr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(eqq && sr.value == KORB_NIL)) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");   /* nil too */
            str = sr.value;
        } else { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
        re = slots[0];
    }
    slots[0] = re; slots[1] = str;
    CHECK(korb_re_check_subject(c, slots + 2, slots[1]));
    KORB_RE_MATCH(m);
    RESULT rr = korb_re_run(c, slots + 2, slots[0], slots[1], 0, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    const long cidx = korb_re_bchar(c->vm, VAL2STR(slots[1]), m.kept >= 0 ? m.kept : m.starts[0]);   /* =~ answers where the match began, before a \K (CRuby) */
    slots[2] = UNWRAP(korb_re_build_md(c, slots + 2, slots[1], slots[0], &m));
    korb_re_set_lastmatch(c, slots[2]);
    return RESULT_OK(LONG2FIX(cidx));
}
/* String#=~ — a String operand is a TypeError; a non-Regexp object gets the
 * question turned around (`obj =~ self`), which is how Regexp-alikes work. */
static RESULT korb_m_str_match_op(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value pat = KORB_SLICE_GET(a, 0);
    const bool str_recv = KORB_STRING_P(KORB_REF_GET(self));   /* shared with NilClass#=~ / Symbol#=~ */
    if (UNLIKELY(str_recv && KORB_STRING_P(pat)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "type mismatch: String given");
    if (UNLIKELY(str_recv && !KORB_REGEXP_P(pat))) {                      /* an immediate too: `"a" =~ 1` is 1's #=~ (NoMethodError) */
        slots[0] = pat; slots[1] = KORB_REF_GET(self);
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "=~", 2), 0, 1);
    }
    if (UNLIKELY(SYMBOL_P(KORB_REF_GET(self)) && !KORB_REGEXP_P(pat))) {   /* Symbol#=~ is its String's (CRuby rb_sym_match) */
        if (KORB_STRING_P(pat)) return korb_raise(c, slots, KORB_E_TYPE, 0, "type mismatch: String given");
        korb_value subj;
        if (UNWRAP(korb_re_subject(c, slots, KORB_REF_GET(self), &subj)) == KORB_TRUE) {
            slots[1] = subj; slots[0] = KORB_SLICE_GET(a, 0);
            return korb_send(c, slots + 2, korb_intern_lit(c->vm, "=~", 2), 0, 1);
        }
    }
    return korb_re_match_set(c, slots, KORB_SLICE_GET(a, 0), KORB_REF_GET(self), false);   /* not pat: korb_re_subject may have run Ruby */
}
/* `Regexp.allocate` leaves a plain object behind, and a subclass whose
 * #initialize never reached `super` leaves a KORB_RE_UNINIT payload: every
 * Regexp method must refuse both rather than quietly answer nil / //. */
#define KORB_RE_CHECK(c, slots, self) do { \
    if (UNLIKELY(!KORB_REGEXP_P(KORB_REF_GET(self)) || \
                 (VAL2RE(KORB_REF_GET(self))->flags & KORB_RE_UNINIT))) \
        return korb_raise((c), (slots), KORB_E_TYPE, 0, "uninitialized Regexp"); \
} while (0)
static RESULT korb_m_re_match_op(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value v = KORB_SLICE_GET(a, 0);
    const bool uninit = UNLIKELY(!KORB_REGEXP_P(KORB_REF_GET(self)) || (VAL2RE(KORB_REF_GET(self))->flags & KORB_RE_UNINIT));
    /* only nil is "no match" (=== answers false instead, so this check is not in korb_re_match_set) */
    if (UNLIKELY(v != KORB_NIL && !KORB_STRING_P(v) && !SYMBOL_P(v) &&
                 !(KORB_OBJECT_P(v) && korb_responds_to_coerce_p(c, slots, &v, korb_intern_lit(c->vm, "to_str", 6)))))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, v));
    if (UNLIKELY(uninit)) {   /* the operand is checked first (CRuby rb_reg_match: nil, then reg_operand, then the pattern) */
        if (v == KORB_NIL) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
        KORB_RE_CHECK(c, slots, self);
    }
    return korb_re_match_set(c, slots, KORB_REF_GET(self), v, false);
}
/* A character index in the SUBJECT's own encoding → a byte offset.  Only UTF-8
 * needs the stepping walk: a single-byte encoding (BINARY / US-ASCII /
 * ISO-8859-x) indexes by byte.  Walking a BINARY string as UTF-8 made
 * `bin.index(/x/, pos)` skip past every multi-byte-looking run in it — marcel's
 * XML sniffer scans a transcoded prefix exactly that way. */
static size_t korb_re_startb(const struct korb_vm *const vm, korb_value sv, long startc) {
    if (startc <= 0) return 0;
    const KorbString *const s = VAL2STR(sv);
    if (startc > (long)s->len) startc = (long)s->len + 1;   /* a char index never exceeds the byte length; (uint32_t) would wrap 2**40 to 0 */
    return korb_enc_byteoff(vm, KORB_STR_ENC(sv), korb_str_ptr(s), s->len, (uint32_t)startc);
}
/* Character count in the subject's own encoding (same rule as above). */
static long korb_re_ncp(const struct korb_vm *const vm, korb_value sv) {
    const KorbString *const s = VAL2STR(sv);
    return (long)korb_enc_charcount(vm, KORB_STR_ENC(sv), korb_str_ptr(s), s->len);
}
static RESULT korb_m_re_match_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {   /* match?(str[, pos]) — no $~ */
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    korb_value subj; slots[0] = KORB_REF_GET(self);
    if (UNWRAP(korb_re_subject(c, slots + 1, KORB_SLICE_GET(a, 0), &subj)) != KORB_TRUE) {
        korb_value v = KORB_SLICE_GET(a, 0);                 /* nil → false; else #to_str or TypeError (rb_reg_match_p) */
        if (v == KORB_NIL) return RESULT_OK(KORB_FALSE);
        CHECK(korb_re_subject_to_str(c, slots + 1, v, &subj));
    }
    KORB_RE_CHECK(c, slots, self);                           /* after the operand (CRuby), so an uninitialized Regexp#match?(nil) is false */
    slots[1] = subj;
    korb_sword_t posl = 0;
    if (KORB_SLICE_LEN(a) >= 2 && !korb_to_index(KORB_SLICE_GET(a, 1), &posl)) { CHECK(korb_num2long(c, slots + 2, KORB_SLICE_GET(a, 1), &posl)); }   /* #to_int, TypeError / RangeError */
    size_t startb = 0;
    if (KORB_SLICE_LEN(a) >= 2) {                    /* optional char start position */
        korb_sword_t pos = posl; {
            const long ncp = korb_re_ncp(c->vm, slots[1]);
            if (pos < 0) pos += ncp;
            if (pos < 0 || pos > ncp) return RESULT_OK(KORB_FALSE);
            startb = korb_re_startb(c->vm, slots[1], (long)pos);
        }
    }
    CHECK(korb_re_check_subject(c, slots + 2, slots[1]));
    KORB_RE_MATCH(m);
    RESULT rr = korb_re_run(c, slots + 2, slots[0], slots[1], startb, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    return RESULT_OK(rr.value == KORB_TRUE ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_re_case_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {   /* === (sets $~) */
    if (UNLIKELY(KORB_REGEXP_P(KORB_REF_GET(self)) && (VAL2RE(KORB_REF_GET(self))->flags & KORB_RE_UNINIT)) &&
        !KORB_STRING_P(KORB_SLICE_GET(a, 0)) && !SYMBOL_P(KORB_SLICE_GET(a, 0)))
        return RESULT_OK(KORB_FALSE);                     /* rb_reg_eqq: a non-String is false before the payload is looked at */
    KORB_RE_CHECK(c, slots, self);
    RESULT r = korb_re_match_set(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), true);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(r.value == KORB_NIL ? KORB_FALSE : KORB_TRUE);
}
static RESULT korb_m_re_source(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; KORB_RE_CHECK(c, slots, self); return RESULT_OK(VAL2RE(KORB_REF_GET(self))->source); }
/* Regexp#timeout — what Regexp.new(timeout:) was given, nil otherwise (its
 * matches run under it: korb_re_run). */
static RESULT korb_m_re_timeout(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; KORB_RE_CHECK(c, slots, self); return RESULT_OK(VAL2RE(KORB_REF_GET(self))->timeout); }
/* Regexp#~ — match against $_, like `$_ =~ self`. */
static RESULT korb_m_re_match_lastline(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = KORB_REF_GET(self);
    const korb_value ll = korb_const_get(c->vm, korb_intern_lit(c->vm, "$_", 2));
    if (!KORB_STRING_P(ll)) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }   /* before the check (CRuby) */
    KORB_RE_CHECK(c, slots, self);
    slots[1] = ll;
    return korb_re_match_set(c, slots + 2, slots[0], slots[1], false);
}
/* The pattern bytes as stored, nil for a `Regexp.allocate` husk: #encoding and
 * #source are defined over this so neither has to re-enter the other. */
static RESULT korb_m_re_source_raw(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    const korb_value v = KORB_REF_GET(self);
    return RESULT_OK(KORB_REGEXP_P(v) && !(VAL2RE(v)->flags & KORB_RE_UNINIT) ? VAL2RE(v)->source : KORB_NIL);
}
/* prism flag bits → Ruby's Regexp option bits.  The encoding flags (/u /e /s /n)
 * all mean "the pattern's encoding is fixed": Ruby reports FIXEDENCODING (16)
 * for /u /e /s and NOENCODING (32) for /n. */
static int korb_re_ruby_opts(uint32_t flags) {
    int o = 0;
    if (flags & 4u)  o |= 1;    /* IGNORECASE */
    if (flags & 8u)  o |= 2;    /* EXTENDED */
    if (flags & 16u) o |= 4;    /* MULTILINE */
    if (flags & (64u | 256u | 512u | KORB_RE_FIXENC | KORB_RE_U8FIX)) o |= 16;   /* /u /e /s and Regexp::FIXEDENCODING */
    if (flags & 128u) o |= 32;                  /* ASCII-8BIT (/n) → NOENCODING */
    return o;
}
static int korb_re_options_of(const struct korb_vm *const vm, const korb_value re) {
    int o = korb_re_ruby_opts(korb_re_u8_flags(vm, re));
    const korb_value srcv = VAL2RE(re)->source;
    if (KORB_STRING_P(srcv) && !korb_enc_ascii_compat_idx(vm, KORB_STR_ENC(srcv))) o |= 16;   /* a UTF-16/32 source is always FIXEDENCODING */
    return o;
}
static RESULT korb_m_re_options(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_RE_CHECK(c, slots, self);
    return RESULT_OK(LONG2FIX(korb_re_options_of(c->vm, KORB_REF_GET(self))));
}
/* /e and /s name an encoding no Ruby-visible option bit distinguishes; #encoding
 * asks for it here. */
static RESULT korb_m_re_enc_hint(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; const uint32_t f = VAL2RE(KORB_REF_GET(self))->flags;
    const char *const nm = (f & 64u) ? "EUC-JP" : (f & 256u) ? "Windows-31J" : NULL;
    return nm ? korb_str_new(c, slots, nm, (uint32_t)strlen(nm)) : RESULT_OK(KORB_NIL);
}
static RESULT korb_m_re_casefold(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; KORB_RE_CHECK(c, slots, self); return RESULT_OK((VAL2RE(KORB_REF_GET(self))->flags & 4u) ? KORB_TRUE : KORB_FALSE); }
/* True when the `(` at s[0] is closed by the `)` at s[len-1], i.e. the source is
 * one group.  Skips escapes and character-class bodies so a `)` inside `[)]`
 * doesn't close anything. */
static bool korb_re_one_group(const char *restrict s, size_t len) {
    size_t depth = 0;
    bool in_class = false;
    for (size_t i = 0; i < len; i++) {
        const char ch = s[i];
        if (ch == '\\') { i++; continue; }
        if (in_class) { if (ch == ']') in_class = false; continue; }
        if (ch == '[') {
            in_class = true;
            if (i + 1 < len && s[i + 1] == '^') i++;
            if (i + 1 < len && s[i + 1] == ']') i++;   /* leading `]` is a member */
            continue;
        }
        if (ch == '(') depth++;
        else if (ch == ')') { if (--depth == 0) return i == len - 1; }
    }
    return false;
}

/* rb_reg_trailing_comment_start: true when the source ends inside a `#` comment of extended mode, which would swallow the
 * `)` #to_s adds */
static bool korb_re_trailing_comment(const struct korb_vm *const vm, const char *const restrict s, const size_t len, const uint32_t enc, bool ext) {
    if (len == 0 || memchr(s, '#', len) == NULL) return false;
    const bool mb = enc >= KORB_ENC_OTHER_MIN;           /* a trail byte may look like ASCII (Shift_JIS) */
    unsigned char *const groups = malloc(len);           /* the extended flag outside each open group */
    if (groups == NULL) abort();
    size_t ng = 0, depth = 0, i = 0;
    int cstart = 0;
    bool result = false;
    #define KORB_TC_NEXT(k) ({ const size_t k_ = (k); size_t n_ = 1; \
        if (mb && (unsigned char)s[k_] >= 0x80) n_ = korb_str_char_bytes(vm, enc, (const unsigned char *)s, (uint32_t)k_, (uint32_t)len); \
        (k) = k_ + (n_ ? n_ : 1); (unsigned char)s[k_]; })
    while (i < len) {
        const unsigned char ch = KORB_TC_NEXT(i);
        if (ch == '\\') {
            while (i < len) {
                unsigned char e = KORB_TC_NEXT(i);
                if (e == 'c' || ((e == 'C' || e == 'M') && i < len && KORB_TC_NEXT(i) == '-')) {
                    if (i < len && (e = KORB_TC_NEXT(i)) == '\\') continue;
                }
                break;
            }
            cstart = 0;
        } else if (depth) {
            if (ch == '[') { depth++; cstart = 1; }
            else if (ch == ']' && !cstart) depth--;
            else cstart = (ch == '^' && cstart == 1) ? 2 : 0;
        } else if (ch == '[') { depth++; cstart = 1; }
        else if (ch == '#') {
            if (!ext) continue;
            while (i < len && s[i] != '\n') (void)KORB_TC_NEXT(i);
            if (i >= len) { result = true; break; }
            i++;
        } else if (ch == '(') {
            bool next = ext;
            if (i + 1 < len && s[i] == '?') {
                size_t q = i + 1;
                if (s[q] == '#') {
                    i = q + 1;
                    while (i < len) { const unsigned char e = KORB_TC_NEXT(i); if (e == ')') break; if (e == '\\' && i < len) (void)KORB_TC_NEXT(i); }
                    continue;
                }
                bool neg = false, opt = false;
                for (; q < len; q++, opt = true) {
                    if (s[q] == '-') neg = true;
                    else if (s[q] == 'x') next = !neg;
                    else if (s[q] != 'm' && s[q] != 'i' && (neg || (s[q] != 'a' && s[q] != 'd' && s[q] != 'u'))) break;
                }
                if (q < len && s[q] == ':') i = q + 1;
                else if (q < len && s[q] == ')' && opt) { i = q + 1; ext = next; continue; }
                else next = ext;                         /* (?=...) and the like */
            }
            groups[ng++] = ext;
            ext = next;
        } else if (ch == ')' && ng) ext = groups[--ng] != 0;
    }
    #undef KORB_TC_NEXT
    free(groups);
    return result;
}
/* `(?mix-mix:source)` — a Regexp's own options travel with its source, which is
 * what makes an embedded copy (Regexp#to_s, Regexp.union) keep them.  Like
 * CRuby, an option group wrapping the whole source is folded into that header
 * instead of being nested: `/(?i:.)/.to_s` is `(?i-mx:.)`. */
static void korb_re_write_to_s(const struct korb_vm *const vm, FILE *ms, korb_value re, const bool esc_slash) {   /* esc_slash: #to_s / #inspect; Regexp.union's source keeps a bare `/` */
    const uint32_t f = VAL2RE(re)->flags;
    const korb_value srcv = VAL2RE(re)->source;                      /* nil for an allocate'd / never-compiled Regexp */
    const KorbString *const src = KORB_STRING_P(srcv) ? VAL2STR(srcv) : NULL;
    bool m = (f & 16u) != 0, i = (f & 4u) != 0, x = (f & 8u) != 0;
    const char *body = src ? korb_str_ptr(src) : "";
    size_t len = src ? src->len : 0;
    korb_re_wide_buf wb = { NULL, NULL, 0 };           /* a UTF-16/32 source is written as UTF-8 (callers re-encode) */
    bool wbe = false;
    const uint32_t wunit = src ? korb_re_enc_unit(vm, KORB_STR_ENC(srcv), &wbe) : 0;
    if (UNLIKELY(wunit) && korb_re_wide_decode((const unsigned char *)body, (uint32_t)len, wunit, wbe, false, &wb)) {
        body = wb.u8; len = wb.len;
    }

    /* `(?opts)rest` sets options for the rest and can repeat; `(?opts:body)` folds in only when its `)` really is the
     * last byte.  A group that is neither undoes the folding so far (rb_reg_str_with_term). */
    const char *const body0 = body; const size_t len0 = len;
    char ctype = 0;                                    /* (?a) (?d) (?u): the last one */
    while (len >= 4 && body[0] == '(' && body[1] == '?' && !wunit) {
        size_t p = 2;
        for (; p < len; p++) {
            const char ch = body[p];
            if (ch == 'm') m = true;
            else if (ch == 'i') i = true;
            else if (ch == 'x') x = true;
            else if (ch == 'a' || ch == 'd' || ch == 'u') ctype = ch;
            else break;
        }
        if (p + 1 < len && body[p] == '-')
            for (p++; p < len; p++) {
                const char ch = body[p];
                if (ch == 'm') m = false;
                else if (ch == 'i') i = false;
                else if (ch == 'x') x = false;
                else break;
            }
        if (p < len && body[p] == ')') { body += p + 1; len -= p + 1; continue; }
        if (p < len && body[p] == ':' && korb_re_one_group(body, len)) {
            body += p + 1; len -= p + 2;               /* drop the header and the trailing ) */
            break;
        }
        body = body0; len = len0; ctype = 0;
        m = (f & 16u) != 0; i = (f & 4u) != 0; x = (f & 8u) != 0;
        break;
    }

    char on[4]; int no = 0; char neg[4]; int nf = 0;
    if (m) on[no++]='m'; else neg[nf++]='m';
    if (i) on[no++]='i'; else neg[nf++]='i';
    if (x) on[no++]='x'; else neg[nf++]='x';
    fputs("(?", ms); fwrite(on, 1, (size_t)no, ms);
    if (ctype) fputc(ctype, ms);
    if (nf) { fputc('-', ms); fwrite(neg, 1, (size_t)nf, ms); }
    fputc(':', ms);
    for (size_t k = 0; k < len; k++) {                 /* a bare `/` is escaped, as in #inspect (CRuby rb_reg_expr_str) */
        if (body[k] == '\\' && k + 1 < len) { fputc('\\', ms); fputc(body[++k], ms); continue; }
        if (body[k] == '/' && esc_slash) fputc('\\', ms);
        const unsigned char b = (unsigned char)body[k];
        if (b < 0x80 && !isprint(b) && !isspace(b)) { fprintf(ms, "\\x%02X", b); continue; }   /* a control byte, as #inspect */
        fputc(body[k], ms);
    }
    if (UNLIKELY(korb_re_trailing_comment(vm, body, len, src && !wunit ? KORB_STR_ENC(srcv) : KORB_ENC_UTF8, x))) fputc('\n', ms);
    fputc(')', ms);
    free(wb.u8);
}
/* Re-encode UTF-8 bytes as UTF-16/32 (the inverse of korb_re_wide_decode). */
static void korb_re_u8_to_wide(FILE *const ms, const char *const b, const uint32_t n, const uint32_t unit, const bool be) {
    for (uint32_t i = 0; i < n; ) {
        uint32_t cl = 1; const uint32_t cp = korb_re_u8_get((const unsigned char *)b + i, n - i, &cl);
        uint32_t units[2] = { cp, 0 }; int nu = 1;
        if (unit == 2 && cp >= 0x10000) { units[0] = 0xD800u + ((cp - 0x10000u) >> 10); units[1] = 0xDC00u + (cp & 0x3FFu); nu = 2; }
        for (int u = 0; u < nu; u++)
            for (uint32_t k = 0; k < unit; k++) fputc((int)((units[u] >> (8 * (be ? unit - 1 - k : k))) & 0xFF), ms);
        i += cl ? cl : 1;
    }
}
static bool korb_re_part_enc(CTX *c, korb_value *slots, korb_ref reref, uint32_t *idx, bool *fixed);   /* fwd */
static RESULT korb_m_re_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_RE_CHECK(c, slots, self); slots[0] = KORB_REF_GET(self);
    if (KORB_STRING_P(VAL2RE(slots[0])->to_s)) {   /* kept from an earlier call (Rails composes patterns with /#{re}/ per request) */
        slots[1] = VAL2RE(slots[0])->to_s;
        const uint32_t n = VAL2STR(slots[1])->len;
        KorbString *const s = korb_str_alloc(c, slots + 2, n);
        memcpy(korb_str_ptr_w(s), korb_str_ptr(VAL2STR(slots[1])), n);   /* re-read after the alloc */
        KORB_STR_ENC_SET((korb_value)s, KORB_STR_ENC(slots[1]));
        return RESULT_OK((korb_value)s);
    }
    char *buf = NULL; size_t z = 0; FILE *ms = open_memstream(&buf, &z);
    korb_re_write_to_s(c->vm, ms, slots[0], true);
    fclose(ms);
    const korb_value srcv = VAL2RE(slots[0])->source;
    const uint32_t senc = KORB_STRING_P(srcv) ? KORB_STR_ENC(srcv) : KORB_ENC_USASCII;
    bool wbe = false;
    const uint32_t wunit = korb_re_enc_unit(c->vm, senc, &wbe);
    if (UNLIKELY(wunit)) {                                /* CRuby: to_s stays in the pattern's encoding */
        char *wbuf = NULL; size_t wz = 0; FILE *const ws = open_memstream(&wbuf, &wz);
        korb_re_u8_to_wide(ws, buf, (uint32_t)z, wunit, wbe); fclose(ws); free(buf); buf = wbuf; z = wz;
    }
    uint32_t renc = wunit ? senc : UINT32_MAX;            /* else Regexp#encoding (CRuby: /a/ US-ASCII, /\xa4\xa2/e EUC-JP) */
    bool rfixed;
    if (!wunit && (!korb_re_part_enc(c, slots + 1, KORB_REF_AT(&slots[0]), &renc, &rfixed) || renc == UINT32_MAX)) renc = UINT32_MAX;
    RESULT r = korb_str_new(c, slots + 1, buf, (uint32_t)z);
    if (LIKELY(r.state == KORB_NORMAL) && renc != UINT32_MAX) KORB_STR_ENC_SET(r.value, renc);
    if (LIKELY(r.state == KORB_NORMAL)) {                 /* keep a private copy for the next call */
        slots[1] = r.value;
        const RESULT k = korb_str_new(c, slots + 2, buf, (uint32_t)z);
        if (LIKELY(k.state == KORB_NORMAL)) {
            KORB_STR_ENC_SET(k.value, KORB_STR_ENC(slots[1]));
            ARO_STORE(c, VAL2RE(slots[0]), (korb_value *)(uintptr_t)&VAL2RE(slots[0])->to_s, k.value);
        }
        r = RESULT_OK(slots[1]);
    }
    free(buf);
    return r;
}
/* CRuby rb_reg_expr_str: a pattern's text between the slashes.  A printable character or a space as is, `/` escaped, "\x"
 * pairs verbatim, any other byte as \xHH (all of 0x80.. in an ASCII-8BIT / US-ASCII pattern, an invalid byte in a UTF-8 one) */
static uint32_t korb_inspect_resenc(const struct korb_vm *vm);   /* fwd */
/* rb_reg_expr_str for a UTF-16/32 pattern: a valid ASCII char as its raw units, another valid char \uXXXX, a broken byte \xHH */
static void korb_re_fprint_wide_src(CTX *c, FILE *ms, const char *p, const char *const end, const uint32_t senc) {
    while (p < end) {
        const uint32_t cl = korb_str_char_bytes(c->vm, senc, (const unsigned char *)p, 0, (uint32_t)(end - p));
        if (cl == 0 || p + cl > end || !korb_enc_bytes_valid(c->vm, senc, p, cl)) { fprintf(ms, "\\x%02X", (unsigned char)*p); p++; continue; }
        uint32_t ul;
        const uint32_t cp = korb_enc_codepoint_at(c->vm, senc, (const unsigned char *)p, 0, (uint32_t)(end - p), &ul);
        if (cp >= 0x10000) fprintf(ms, "\\u{%X}", cp);
        else if (cp >= 0x80) fprintf(ms, "\\u%04X", cp);
        else if (cp == '/') { fputc('\\', ms); fwrite(p, 1, cl, ms); }
        else if (isprint((int)cp) || isspace((int)cp)) fwrite(p, 1, cl, ms);
        else fprintf(ms, "\\x%02X", cp);
        p += cl;
    }
}
static void korb_re_fprint_src(CTX *c, FILE *ms, const char *p, const char *const end, const uint32_t senc) {
    if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, senc))) { korb_re_fprint_wide_src(c, ms, p, end, senc); return; }
    /* once anything needs an escape (`/`, a control character, a broken byte, another result encoding), every non-ASCII character is escaped */
    bool raw = senc == korb_inspect_resenc(c->vm) && korb_enc_bytes_valid(c->vm, senc, p, (uint32_t)(end - p));
    for (const char *q = p; raw && q < end; q++) if (*q == '/' || ((unsigned char)*q < 0x80 && !isprint((unsigned char)*q))) raw = false;
    while (p < end) {
        const unsigned char b = (unsigned char)*p;
        if (b == '\\' && p + 1 < end) {                  /* with the whole character after it */
            const uint32_t el = (unsigned char)p[1] < 0x80 ? 1u : korb_str_char_bytes(c->vm, senc, (const unsigned char *)p, 1, (uint32_t)(end - p));
            const size_t n = 1u + (el ? el : 1u) <= (size_t)(end - p) ? 1u + (el ? el : 1u) : (size_t)(end - p);
            fwrite(p, 1, n, ms); p += n; continue;
        }
        if (b == '/') { fputc('\\', ms); fputc('/', ms); p++; continue; }
        if (b < 0x80) {
            if (isprint(b) || isspace(b)) fputc(b, ms); else fprintf(ms, "\\x%02X", b);
            p++; continue;
        }
        if (senc == KORB_ENC_BINARY || senc == KORB_ENC_USASCII) { fprintf(ms, "\\x%02X", b); p++; continue; }
        if (senc == KORB_ENC_UTF8) {
            uint32_t cl = 0;
            const uint32_t cp = (uint32_t)korb_utf8_decode(p, (uint32_t)(end - p), &cl);
            if (cl > 1 && korb_enc_bytes_valid(c->vm, senc, p, cl)) {
                if (raw) fwrite(p, 1, cl, ms); else fprintf(ms, cp >= 0x10000 ? "\\u{%X}" : "\\u%04X", cp);
                p += cl;
            } else { fprintf(ms, "\\x%02X", b); p++; }
            continue;
        }
        if (raw) { fputc(*p++, ms); continue; }
        const uint32_t cl = korb_str_char_bytes(c->vm, senc, (const unsigned char *)p, 0, (uint32_t)(end - p));   /* rb_reg_expr_str: a valid multibyte char is \x{CP}, anything else \xNN */
        if (cl > 1 && korb_enc_bytes_valid(c->vm, senc, p, cl)) {
            uint32_t ul; const uint32_t cp = korb_enc_codepoint_at(c->vm, senc, (const unsigned char *)p, 0, (uint32_t)(end - p), &ul);
            fprintf(ms, "\\x{%X}", cp); p += cl;
        } else { fprintf(ms, "\\x%02X", b); p++; }
    }
}
/* a \uXXXX / \u{X ...} escape naming a code point >= 0x80 in pattern source p[0, n) */
static bool korb_re_has_u80(const char *const p, const uint32_t n)
{
    for (uint32_t i = 0; i + 1 < n; i++) {
        if (p[i] != '\\') continue;
        if (p[i + 1] != 'u') { i++; continue; }
        uint32_t j = i + 2;
        const bool braced = j < n && p[j] == '{';
        if (braced) j++;
        for (;;) {
            unsigned long v = 0; uint32_t k = 0;
            while (j < n && k < (braced ? 8u : 4u) && isxdigit((unsigned char)p[j])) { v = v * 16 + (unsigned long)(isdigit((unsigned char)p[j]) ? p[j] - '0' : (tolower((unsigned char)p[j]) - 'a' + 10)); j++; k++; }
            if (k > 0 && v >= 0x80) return true;
            if (!braced) break;
            while (j < n && p[j] == ' ') j++;
            if (j >= n || p[j] == '}' || !isxdigit((unsigned char)p[j])) break;
        }
        i = j - 1;
    }
    return false;
}
/* a RegexpError whose message is `msg` (len bytes) tagged with encoding `enc` (CRuby: the pattern's) */
static RESULT korb_re_raise_msg(CTX *c, korb_value *slots, const char *const why, const char *const msg, const size_t len, const uint32_t enc) {
    const RESULT wr = korb_raise(c, slots, KORB_E_REGEXP, 0, "%s", why);
    if (wr.state == KORB_NORMAL || !KORB_EXC_P(wr.value)) return wr;
    slots[0] = wr.value;                                 /* rooted across the string alloc */
    const RESULT sr = korb_str_new(c, slots + 1, msg, (uint32_t)len);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    KORB_STR_ENC_SET(sr.value, enc);
    KorbException *const we = VAL2EXC(slots[0]);
    ARO_STORE(c, we, &we->msg, sr.value);
    return RESULT_RAISE_(slots[0]);
}
/* "<why>: /<pattern>/mix" (rb_enc_reg_error_desc), the pattern quoted as #inspect does */
static RESULT korb_re_raise_desc_enc(CTX *c, korb_value *slots, const char *const why, const korb_value pat, const uint32_t flags, const uint32_t tag_enc) {
    char opts[4]; size_t on = 0;
    if (flags & 16u) opts[on++] = 'm';
    if (flags & 4u) opts[on++] = 'i';
    if (flags & 8u) opts[on++] = 'x';
    bool wbe = false;
    if (UNLIKELY(korb_re_enc_unit(c->vm, KORB_STR_ENC(pat), &wbe) != 0)) {   /* UTF-16/32: Onigmo copies the raw bytes (NULs and all) */
        const KorbString *const wp = VAL2STR(pat);
        const size_t wl = strlen(why), tl = wl + 3 + wp->len + 1 + on;
        char *const wb = malloc(tl);
        if (wb == NULL) abort();
        memcpy(wb, why, wl); memcpy(wb + wl, ": /", 3); memcpy(wb + wl + 3, korb_str_ptr(wp), wp->len); wb[tl - on - 1] = '/'; memcpy(wb + tl - on, opts, on);
        const RESULT wr = korb_re_raise_msg(c, slots, why, wb, tl, tag_enc);
        free(wb);
        return wr;
    }
    char *buf = NULL; size_t z = 0; FILE *const ms = open_memstream(&buf, &z);
    const KorbString *const ps = VAL2STR(pat);
    fprintf(ms, "%s: /", why);
    korb_re_fprint_src(c, ms, korb_str_ptr(ps), korb_str_ptr(ps) + ps->len, KORB_STR_ENC(pat));
    fputc('/', ms); fwrite(opts, 1, on, ms); fclose(ms);
    const RESULT r = korb_re_raise_msg(c, slots, why, buf, z, tag_enc);
    free(buf);
    return r;
}
static RESULT korb_re_raise_desc(CTX *c, korb_value *slots, const char *const why, const korb_value pat, const uint32_t flags) {
    return korb_re_raise_desc_enc(c, slots, why, pat, flags, KORB_STR_ENC(pat));
}
/* A broken UTF-16/32 pattern: rb_reg_expr_str's wide path via the shared printer */
static RESULT korb_re_raise_mb_wide(CTX *c, korb_value *slots, const korb_value pat, const uint32_t flags) {
    const uint32_t senc = KORB_STR_ENC(pat);
    const KorbString *const ps = VAL2STR(pat);
    char *buf = NULL; size_t z = 0; FILE *const ms = open_memstream(&buf, &z);
    fputs("invalid multibyte character: /", ms);
    korb_re_fprint_wide_src(c, ms, korb_str_ptr(ps), korb_str_ptr(ps) + ps->len, senc);
    fputc('/', ms);
    if (flags & 16u) fputc('m', ms);   /* rb_reg_desc appends the option letters */
    if (flags & 4u) fputc('i', ms);
    if (flags & 8u) fputc('x', ms);
    fclose(ms);
    const RESULT r = korb_re_raise_msg(c, slots, "invalid multibyte character", buf, z, senc);
    free(buf);
    return r;
}
/* /source/flags: Regexp#inspect and the C printer (p, Array#inspect) */
static void korb_re_fprint_inspect(CTX *c, FILE *ms, const KorbRegexp *const re) {
    const uint32_t f = re->flags;
    const korb_value srcv = re->source;                /* nil for an allocate'd / never-compiled Regexp */
    const KorbString *const src = KORB_STRING_P(srcv) ? VAL2STR(srcv) : NULL;
    fputc('/', ms);
    const char *const p = src ? korb_str_ptr(src) : "";
    korb_re_fprint_src(c, ms, p, p + (src ? src->len : 0), src ? KORB_STR_ENC(srcv) : KORB_ENC_UTF8);
    fputc('/', ms);
    if (f & 16u) fputc('m', ms);
    if (f & 4u) fputc('i', ms);
    if (f & 8u) fputc('x', ms);
    if (f & 128u) fputc('n', ms);   /* NOENCODING (/n) */
}
static RESULT korb_m_re_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(!KORB_REGEXP_P(KORB_REF_GET(self)) || (VAL2RE(KORB_REF_GET(self))->flags & KORB_RE_UNINIT))) {
        const korb_value k = korb_dispatch_class(c, KORB_REF_GET(self));   /* #<Regexp:0x…> (CRuby's rb_any_to_s) */
        char cn[192], b[240];
        if (VAL2CLASS(k)->name_sym) korb_class_qname_into(c, k, cn, sizeof cn); else korb_desc_inspect(c, k, cn, sizeof cn);
        const int n = snprintf(b, sizeof b, "#<%s:0x%016zx>", cn, korb_inspect_addr(c, KORB_REF_GET(self)));
        return korb_str_new(c, slots, b, (uint32_t)n);
    }
    (void)a; slots[0] = KORB_REF_GET(self);
    char *buf = NULL; size_t z = 0; FILE *ms = open_memstream(&buf, &z);
    korb_re_fprint_inspect(c, ms, VAL2RE(slots[0]));
    fclose(ms);
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, buf, (uint32_t)z)); free(buf);
    { const korb_value sv = VAL2RE(slots[0])->source;
      if (UNLIKELY(KORB_STRING_P(sv) && !korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(sv)))) { KORB_STR_ENC_SET(slots[1], KORB_ENC_USASCII); return RESULT_OK(slots[1]); } }   /* rb_reg_desc: a UTF-16/32 pattern prints as US-ASCII */
    /* the text is in the Regexp's #encoding (US-ASCII for a 7-bit pattern, EUC-JP for an EUC-JP one) */
    slots[2] = slots[0];                                        /* recv: the Regexp */
    const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "encoding", 8), 0, 0);
    if (UNLIKELY(er.state != KORB_NORMAL)) return er;
    slots[2] = slots[1]; slots[3] = er.value;                   /* recv: the text, arg: the encoding */
    return korb_send(c, slots + 4, korb_intern_lit(c->vm, "force_encoding", 14), 0, 1);
}
static RESULT korb_m_re_names(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_RE_CHECK(c, slots, self); slots[0] = KORB_REF_GET(self); slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));
    return korb_md_names_into(c, slots + 2, slots[0], false, KORB_REF_AT(&slots[1]));
}
/* Regexp#named_captures → { "name" => [group numbers] } (dup names accumulate). */
static RESULT korb_m_re_named_captures(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_RE_CHECK(c, slots, self);
    if (c->vm->re_named_fn.fn == NULL) korb_re_load(c->vm);
    slots[0] = KORB_REF_GET(self); slots[1] = UNWRAP(korb_hash_new(c, slots + 1, 0));
    korb_re_named_fn_t nf = c->vm->re_named_fn;
    if (!nf.fn) return RESULT_OK(slots[1]);
    for (int k = 0; ; k++) {
        const KorbString *pat = VAL2STR(VAL2RE(slots[0])->source);   /* re-fetch (GC-moving) */
        const uint32_t flags = VAL2RE(slots[0])->flags;
        int gi = -1; uint32_t gnl = 0; const char *gn = nf.fn(korb_str_ptr(pat), pat->len, flags, k, &gi, &gnl);
        if (!gn) break;
        slots[2] = UNWRAP(korb_str_new(c, slots + 2, gn, gnl));   /* name key (CRuby's Regexp#named_captures keys are BINARY, unlike #names) */
        KORB_STR_ENC_SET(slots[2], KORB_ENC_BINARY);
        int32_t idx = korb_hash_find(VAL2HASH(slots[1]), slots[2]);
        if (idx >= 0) slots[3] = korb_hash_pairs(VAL2HASH(slots[1]))[2 * idx + 1];     /* existing array */
        else { slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 1)); CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), slots[3])); }
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), LONG2FIX(gi)));
    }
    return RESULT_OK(slots[1]);
}
/* == and hash ignore the /n (NOENCODING, 128) flag — CRuby treats it as
 * encoding metadata, not part of the compiled-pattern identity. */
/* Regexp#== besides the source (CRuby rb_reg_equal): i/m/x and FIXEDENCODING here, the
 * encoding by #encoding (internal bits such as a literal's /u marker differ for equal patterns). */
static uint32_t korb_re_ident(const struct korb_vm *const vm, const korb_value re) {
    return (uint32_t)korb_re_options_of(vm, re) & (7u | 16u);
}
static RESULT korb_m_re_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value o = KORB_SLICE_GET(a, 0), s = KORB_REF_GET(self);
    if (o == s) return RESULT_OK(KORB_TRUE);
    if (!KORB_REGEXP_P(o)) return RESULT_OK(KORB_FALSE);
    KORB_RE_CHECK(c, slots, self);
    if (UNLIKELY(VAL2RE(o)->flags & KORB_RE_UNINIT)) return korb_raise(c, slots, KORB_E_TYPE, 0, "uninitialized Regexp");
    if (korb_re_ident(c->vm, s) != korb_re_ident(c->vm, o)) return RESULT_OK(KORB_FALSE);
    const KorbString *a1 = VAL2STR(VAL2RE(s)->source), *b1 = VAL2STR(VAL2RE(o)->source);
    if (a1->len != b1->len || memcmp(korb_str_ptr(a1), korb_str_ptr(b1), a1->len) != 0) return RESULT_OK(KORB_FALSE);
    slots[0] = o;
    slots[1] = UNWRAP(korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "encoding", 8), 0, 0, NULL, NULL, NULL));
    slots[2] = KORB_REF_GET(self);
    const korb_value se = UNWRAP(korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "encoding", 8), 0, 0, NULL, NULL, NULL));
    return RESULT_OK(se == slots[1] ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_re_hash(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_RE_CHECK(c, slots, self);
    const KorbString *src = VAL2STR(VAL2RE(KORB_REF_GET(self))->source);
    uint32_t h = korb_str_hash(korb_str_ptr(src), src->len) ^ (korb_re_ident(c->vm, KORB_REF_GET(self)) * 2654435761u);
    return RESULT_OK(LONG2FIX((long)h));
}
/* Regexp#match(str[,pos]) → MatchData|nil (sets $~); block form yields it. */
static RESULT korb_m_re_match(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    slots[0] = KORB_REF_GET(self); korb_value subj;
    if (KORB_SLICE_GET(a, 0) == KORB_NIL) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    if (UNWRAP(korb_re_subject(c, slots + 2, KORB_SLICE_GET(a, 0), &subj)) != KORB_TRUE)
        CHECK(korb_re_subject_to_str(c, slots + 2, KORB_SLICE_GET(a, 0), &subj));
    KORB_RE_CHECK(c, slots, self);                  /* after the operand (CRuby): match(nil) on an uninitialized Regexp is nil */
    slots[1] = subj;
    long startc = 0;
    if (KORB_SLICE_LEN(a) >= 2) {                  /* pos: #to_int'd, not silently ignored */
        korb_sword_t p = 0;
        korb_value pv0 = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(!korb_to_index(pv0, &p))) {
            const RESULT cr = korb_coerce_to_int(c, slots + 2, &pv0);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE || !korb_to_index(pv0, &p))
                return korb_raise_no_int(c, slots + 2, KORB_SLICE_GET(a, 1));
        }
        startc = (long)p;
    }
    /* pos is a character index in the subject's own encoding (a byte index only
     * where a character IS a byte). */
    if (startc < 0) {
        startc += korb_re_ncp(c->vm, slots[1]);
        if (startc < 0) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }   /* before the start: no match */
    }
    size_t startb = (startc <= 0) ? 0 : korb_re_startb(c->vm, slots[1], startc);
    CHECK(korb_re_check_subject(c, slots + 2, slots[1]));
    KORB_RE_MATCH(m);
    RESULT rr = korb_re_run(c, slots + 2, slots[0], slots[1], startb, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    slots[2] = UNWRAP(korb_re_build_md(c, slots + 2, slots[1], slots[0], &m));
    korb_re_set_lastmatch(c, slots[2]);
    if (block != NULL) return korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, cself);
    return RESULT_OK(slots[2]);
}

/* Regexp#__match_byte(str, byteoff) — #match with the position given in BYTES.
 * StringScanner keeps a byte cursor; converting it to a character index for
 * #match walked the subject on every scan, which made scanning a large string
 * O(n^2) (crack's 2.4MB JSON took >5 min instead of 1.5s).  Private: the public
 * #match keeps its character-index contract. */
static RESULT korb_m_re_match_byte(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_RE_CHECK(c, slots, self);
    slots[0] = KORB_REF_GET(self);
    korb_value subj;
    if (UNWRAP(korb_re_subject(c, slots + 2, KORB_SLICE_GET(a, 0), &subj)) != KORB_TRUE)
        CHECK(korb_re_subject_to_str(c, slots + 2, KORB_SLICE_GET(a, 0), &subj));
    slots[1] = subj;
    korb_sword_t off = 0;
    if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 1), &off)))
        return korb_raise_no_int(c, slots + 2, KORB_SLICE_GET(a, 1));
    const KorbString *const s = VAL2STR(slots[1]);
    if (off < 0) off += (korb_sword_t)s->len;
    if (off < 0 || off > (korb_sword_t)s->len) { return RESULT_OK(KORB_NIL); }
    KORB_RE_MATCH(m);
    RESULT rr = korb_re_run(c, slots + 2, slots[0], slots[1], (size_t)off, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) { return RESULT_OK(KORB_NIL); }
    slots[2] = UNWRAP(korb_re_build_md(c, slots + 2, slots[1], slots[0], &m));
    return RESULT_OK(slots[2]);
}

/* EXPERIMENT SSCAN: StringScanner#scan / #skip's hit in C (lib/ruby/strscan.rb), self = the scanner's \G form of the pattern:
 * the cursor, the encoding check it memoized, the match and the cursor update without ~10 Ruby-level sends.  a[0] = the
 * scanner, a[1] = 0 (scan: the matched String) | 1 (skip: its bytesize).  false = not taken here (the Ruby path runs). */
enum { KSS_STRING, KSS_POS, KSS_CPOS, KSS_VOK, KSS_VSIZE, KSS_VEI, KSS_MD, KSS_MDBASE, KSS_PREV };
static korb_value korb_ss_sym(CTX *c, int k) {
    static const char *const names[] = { "@string", "@pos", "@cpos", "@venc_ok", "@venc_size", "@venc_ei", "@md", "@md_base", "@prev" };
    uint32_t *const p = &c->vm->ss_ids[k];
    if (UNLIKELY(*p == 0)) *p = korb_intern_lit(c->vm, names[k], strlen(names[k]));
    return ID2SYM(*p);
}
/* the scanner's ivar slot for name k (a one-entry cache per name keyed by the shape), or -1 */
static __attribute__((noinline)) int32_t korb_ss_slot_find(CTX *c, const KorbObject *o, int k) {
    struct korb_vm *const vm = c->vm;
    if (LIKELY(vm->ss_shape[k] == o->shape_id && vm->ss_shape[k] != 0)) return (int32_t)vm->ss_slot[k];
    const int32_t idx = korb_shape_index_cached(vm, o->shape_id, SYM2ID(korb_ss_sym(c, k)));
    if (idx >= 0) { vm->ss_shape[k] = o->shape_id; vm->ss_slot[k] = (uint32_t)idx; }
    return idx;
}
/* EXPERIMENT SSSHAPE: every name's slot is cached for this scanner's shape: one test a call, then indexed loads */
static inline bool korb_ss_all(const CTX *c, korb_value ss) {
    const struct korb_vm *const vm = c->vm;
    const uint32_t sid = VAL2OBJ(ss)->shape_id;
    uint32_t d = 0;
    for (int k = 0; k <= KSS_PREV; k++) d |= vm->ss_shape[k] ^ sid;
    return d == 0 && sid != 0;
}
/* the five a String pattern touches (a scanner that never saw a Regexp has no @venc_* / @md_base) */
static inline bool korb_ss_all_str(const CTX *c, korb_value ss) {
    const uint32_t *const sh = c->vm->ss_shape;
    const uint32_t sid = VAL2OBJ(ss)->shape_id;
    const uint32_t d = (sh[KSS_STRING] ^ sid) | (sh[KSS_POS] ^ sid) | (sh[KSS_CPOS] ^ sid) | (sh[KSS_MD] ^ sid) | (sh[KSS_PREV] ^ sid);
    return d == 0 && sid != 0;
}
static inline __attribute__((always_inline)) int32_t korb_ss_slot(CTX *c, const KorbObject *o, int k, const bool all) {
    return LIKELY(all) ? (int32_t)c->vm->ss_slot[k] : korb_ss_slot_find(c, o, k);
}
static inline __attribute__((always_inline)) korb_value korb_ss_iv(CTX *c, korb_value ss, int k, const bool all) {
    const KorbObject *const o = VAL2OBJ(ss);
    const int32_t i = korb_ss_slot(c, o, k, all);
    return i >= 0 ? korb_obj_iv(o)[i] : KORB_NIL;
}
/* set an ivar the scanner already has in place (all of scan's are set by #initialize or the Ruby path first) */
static __attribute__((noinline, cold)) RESULT korb_ss_set_slow(CTX *c, korb_value *slots, korb_ref ssref, int k, korb_value v) {
    return korb_ivar_set(c, slots, ssref, korb_ss_sym(c, k), v);
}
static inline __attribute__((always_inline)) RESULT korb_ss_set(CTX *c, korb_value *slots, korb_ref ssref, int k, korb_value v, const bool all) {
    KorbObject *const o = VAL2OBJ(KORB_REF_GET(ssref));
    const int32_t i = korb_ss_slot(c, o, k, all);
    if (LIKELY(i >= 0)) { KORB_FIELD_STORE(c, o, &korb_obj_iv(o)[i], v); return RESULT_OK(v); }
    return korb_ss_set_slow(c, slots, ssref, k, v);
}
static RESULT korb_m_re_ss_scan(CTX *c, korb_value *slots, korb_ref pself, korb_slice a) {
    const korb_value ss = KORB_SLICE_GET(a, 0);
    const korb_value g = KORB_REGEXP_P(KORB_REF_GET(pself)) ? VAL2RE(KORB_REF_GET(pself))->ss_g : KORB_NIL;
    if (!KORB_REGEXP_P(g) || !KORB_OBJECT_P(ss)) return RESULT_OK(KORB_FALSE);
    slots[0] = g;
    const korb_ref self = KORB_REF_AT(&slots[0]);
    const bool all = korb_ss_all(c, ss);
    const korb_value str = korb_ss_iv(c, ss, KSS_STRING, all), pos = korb_ss_iv(c, ss, KSS_POS, all);
    const korb_value cpos = korb_ss_iv(c, ss, KSS_CPOS, all);
    if (!KORB_STRING_P(str) || !FIXNUM_P(pos) || (cpos != KORB_NIL && !FIXNUM_P(cpos))) return RESULT_OK(KORB_FALSE);
    const KorbString *const sp = VAL2STR(str);
    const uint32_t enc = KORB_STR_ENC(str);
    const bool utf8 = enc == KORB_ENC_UTF8;
    if (cpos != KORB_NIL && !utf8 && !KORB_ENC_SB(c->vm, enc)) return RESULT_OK(KORB_FALSE);   /* the character cursor: these two only */
    if (korb_ss_iv(c, ss, KSS_VOK, all) != KORB_TRUE || korb_ss_iv(c, ss, KSS_VSIZE, all) != LONG2FIX((long)sp->len) ||
        korb_ss_iv(c, ss, KSS_VEI, all) != LONG2FIX((long)enc))
        return RESULT_OK(KORB_FALSE);
    const korb_sword_t off = FIX2LONG(pos);
    if (off < 0 || off > (korb_sword_t)sp->len) return RESULT_OK(KORB_FALSE);
    KORB_RE_CHECK(c, slots, self);
    slots[1] = str; slots[2] = ss;
    KORB_RE_MATCH(m);
    const RESULT rr = korb_re_run(c, slots + 3, slots[0], slots[1], (size_t)off, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    const korb_ref ssref = KORB_REF_AT(&slots[2]);
    if (rr.value != KORB_TRUE) {
        CHECK(korb_ss_set(c, slots + 3, ssref, KSS_MD, KORB_NIL, all));
        return RESULT_OK(KORB_NIL);
    }
    slots[3] = UNWRAP(korb_re_build_md(c, slots + 4, slots[1], slots[0], &m));
    const long b = korb_md_off(VAL2MD(slots[3]), 0, 0), e = korb_md_off(VAL2MD(slots[3]), 0, 1);
    const long blen = e - b;
    CHECK(korb_ss_set(c, slots + 4, ssref, KSS_MD, slots[3], all));
    CHECK(korb_ss_set(c, slots + 4, ssref, KSS_MDBASE, LONG2FIX(0), all));
    CHECK(korb_ss_set(c, slots + 4, ssref, KSS_PREV, LONG2FIX(off), all));
    CHECK(korb_ss_set(c, slots + 4, ssref, KSS_POS, LONG2FIX(off + blen), all));
    if (cpos != KORB_NIL) {
        const long nc = utf8 ? (long)korb_utf8_count(korb_str_ptr(VAL2STR(slots[1])) + b, (uint32_t)blen) : blen;
        CHECK(korb_ss_set(c, slots + 4, ssref, KSS_CPOS, LONG2FIX(FIX2LONG(cpos) + nc), all));
    }
    if (KORB_SLICE_GET(a, 1) == LONG2FIX(1)) return RESULT_OK(LONG2FIX(blen));
    return korb_md_group(c, slots + 4, slots[3], 0);
}

/* korb_str_ascii_only_p for a token: a short pattern in a core encoding is checked here, not through a call */
static inline bool korb_ss_pat_ascii(const struct korb_vm *const vm, const korb_value pat) {
    const KorbString *const pp = VAL2STR(pat);
    if (pp->len > 16 || KORB_STR_ENC(pat) >= KORB_ENC_OTHER_MIN) return korb_str_ascii_only_p(vm, pat);
    const unsigned char *const y = (const unsigned char *)korb_str_ptr(pp);
    unsigned char hi = 0;
    for (uint32_t i = 0; i < pp->len; i++) hi |= y[i];
    return hi < 0x80;
}
/* EXPERIMENT SSSTR: StringScanner#scan / #skip of a String pattern: memcmp at the cursor (CRuby strscan does the same), no Regexp.
 * self = the pattern, a[0] = the scanner, a[1] = 0 scan | 1 skip.  @md = the matched text (the String form #getch uses). */
static RESULT korb_m_str_ss_scan(CTX *c, korb_value *slots, korb_ref pself, korb_slice a) {
    const korb_value ss = KORB_SLICE_GET(a, 0), pat = KORB_REF_GET(pself);
    if (!KORB_STRING_P(pat) || !KORB_OBJECT_P(ss)) return RESULT_OK(KORB_FALSE);
    const bool all = korb_ss_all_str(c, ss);
    const korb_value str = korb_ss_iv(c, ss, KSS_STRING, all), pos = korb_ss_iv(c, ss, KSS_POS, all);
    const korb_value cpos = korb_ss_iv(c, ss, KSS_CPOS, all);
    if (!KORB_STRING_P(str) || !FIXNUM_P(pos) || (cpos != KORB_NIL && !FIXNUM_P(cpos))) return RESULT_OK(KORB_FALSE);
    const KorbString *const sp = VAL2STR(str), *const pp = VAL2STR(pat);
    const uint32_t enc = KORB_STR_ENC(str);
    const bool utf8 = enc == KORB_ENC_UTF8;
    if (!utf8 && !KORB_ENC_SB(c->vm, enc)) return RESULT_OK(KORB_FALSE);
    const korb_sword_t off = FIX2LONG(pos);
    const long blen = (long)pp->len;
    if (off < 0 || off > (korb_sword_t)sp->len) return RESULT_OK(KORB_FALSE);
    slots[0] = ss;
    const korb_ref ssref = KORB_REF_AT(&slots[0]);
    const bool mid = utf8 && off < (korb_sword_t)sp->len && ((unsigned char)korb_str_ptr(sp)[off] & 0xC0) == 0x80;   /* CRuby: no match inside a character */
    if (!mid && enc != KORB_STR_ENC(pat) && !((enc < KORB_ENC_OTHER_MIN || korb_enc_ascii_compat_idx(c->vm, enc)) && korb_ss_pat_ascii(c->vm, pat))) return RESULT_OK(KORB_FALSE);
    bool ne = mid || (long)sp->len - off < blen;
    if (!ne) {   /* a token is short: compare here, not through libc */
        const char *const x = korb_str_ptr(sp) + off, *const y = korb_str_ptr(pp);
        if (blen <= 8) { for (long i = 0; i < blen; i++) if (x[i] != y[i]) { ne = true; break; } }
        else ne = memcmp(x, y, (size_t)blen) != 0;
    }
    if (ne) {
        CHECK(korb_ss_set(c, slots + 1, ssref, KSS_MD, KORB_NIL, all));
        return RESULT_OK(KORB_NIL);
    }
    const long nc = utf8 ? (long)korb_utf8_count(korb_str_ptr(pp), (uint32_t)blen) : blen;
    const bool skip = KORB_SLICE_GET(a, 1) == LONG2FIX(1);
    slots[1] = str;
    slots[2] = UNWRAP(korb_re_slice(c, slots + 3, &slots[1], off, off + blen));
    CHECK(korb_ss_set(c, slots + 3, ssref, KSS_MD, slots[2], all));
    CHECK(korb_ss_set(c, slots + 3, ssref, KSS_PREV, LONG2FIX(off), all));
    CHECK(korb_ss_set(c, slots + 3, ssref, KSS_POS, LONG2FIX(off + blen), all));
    if (cpos != KORB_NIL) CHECK(korb_ss_set(c, slots + 3, ssref, KSS_CPOS, LONG2FIX(FIX2LONG(cpos) + nc), all));
    if (skip) return RESULT_OK(LONG2FIX(blen));
    return korb_re_slice(c, slots + 3, &slots[1], off, off + blen);   /* not @md itself: the caller may mutate it */
}

/* EXPERIMENT SSCF: StringScanner#scan / #skip / #[] themselves (lib/ruby/strscan.rb installs them through Class#__ss_install):
 * the hit runs without a Ruby frame; false from the C paths = the Ruby method (__scan_rb / __skip_rb / __aref_rb). */
static RESULT korb_ss_entry(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const long mode) {
    const korb_value pat = KORB_SLICE_GET(a, 0);
    slots[0] = pat; slots[1] = KORB_REF_GET(self); slots[2] = LONG2FIX(mode);
    RESULT r = RESULT_OK(KORB_FALSE);
    if (KORB_REGEXP_P(pat)) r = korb_m_re_ss_scan(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 2));
    else if (KORB_STRING_P(pat)) r = korb_m_str_ss_scan(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 2));
    if (r.state != KORB_NORMAL || r.value != KORB_FALSE) return r;
    slots[0] = KORB_REF_GET(self); slots[1] = KORB_SLICE_GET(a, 0);
    return korb_send_impl(c, slots + 2, mode ? korb_intern_lit(c->vm, "__skip_rb", 9) : korb_intern_lit(c->vm, "__scan_rb", 9), 0, 1, NULL, NULL, NULL);
}
static RESULT korb_m_ss_scan_cf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ss_entry(c, slots, self, a, 0); }
static RESULT korb_m_ss_skip_cf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ss_entry(c, slots, self, a, 1); }
static RESULT korb_m_ss_aref_cf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value ss = KORB_REF_GET(self), i = KORB_SLICE_GET(a, 0);
    if (KORB_OBJECT_P(ss) && FIXNUM_P(i) && FIX2LONG(i) >= 0)   /* a negative index: __aref_rb (strscan.c wraps it onto group 0, MatchData#[] does not) */ {
        const korb_value md = korb_ss_iv(c, ss, KSS_MD, false);
        if (KORB_MATCHDATA_P(md)) {
            slots[0] = md; slots[1] = i;
            return korb_m_md_aref(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1));
        }
    }
    slots[0] = KORB_REF_GET(self); slots[1] = KORB_SLICE_GET(a, 0);
    return korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "__aref_rb", 9), 0, 1, NULL, NULL, NULL);
}
/* EXPERIMENT SSMSZ: #matched_size / #pos= / #pointer= (a tokenizer calls them once a token); a miss = __matched_size_rb / __pos_set_rb */
static RESULT korb_m_ss_msize_cf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value ss = KORB_REF_GET(self);
    if (LIKELY(KORB_OBJECT_P(ss))) {
        const korb_value md = korb_ss_iv(c, ss, KSS_MD, false);
        if (md == KORB_NIL) return RESULT_OK(KORB_NIL);
        if (KORB_STRING_P(md)) return RESULT_OK(LONG2FIX((long)VAL2STR(md)->len));
        if (LIKELY(KORB_MATCHDATA_P(md))) {
            const long n = (long)VAL2MD(md)->slen;
            long b = korb_md_off(VAL2MD(md), 0, 0), e = korb_md_off(VAL2MD(md), 0, 1);
            if (e > n) e = n;
            if (b > e) b = e;
            if (LIKELY(b >= 0)) return RESULT_OK(LONG2FIX(e - b));
        }
    }
    slots[0] = KORB_REF_GET(self);
    return korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "__matched_size_rb", 17), 0, 0, NULL, NULL, NULL);
}
static RESULT korb_m_ss_pos_set_cf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value ss = KORB_REF_GET(self), nv = KORB_SLICE_GET(a, 0);
    if (LIKELY(KORB_OBJECT_P(ss) && FIXNUM_P(nv) && !(((const AroObjectHeader *)(uintptr_t)ss)->flags & KORB_FL_FROZEN))) {
        const bool all = korb_ss_all_str(c, ss);
        KorbObject *const o = VAL2OBJ(ss);
        const korb_value str = korb_ss_iv(c, ss, KSS_STRING, all);
        const int32_t ip = korb_ss_slot(c, o, KSS_POS, all), ic = korb_ss_slot(c, o, KSS_CPOS, all);
        if (LIKELY(KORB_STRING_P(str) && ip >= 0 && ic >= 0)) {
            const korb_sword_t len = (korb_sword_t)VAL2STR(str)->len;
            korb_sword_t n = FIX2LONG(nv);
            if (n < 0) n += len;
            if (LIKELY(n >= 0 && n <= len)) {
                KORB_FIELD_STORE(c, o, &korb_obj_iv(o)[ic], KORB_NIL);
                KORB_FIELD_STORE(c, o, &korb_obj_iv(o)[ip], LONG2FIX(n));
                return RESULT_OK(nv);
            }
        }
    }
    slots[0] = KORB_REF_GET(self); slots[1] = KORB_SLICE_GET(a, 0);
    return korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "__pos_set_rb", 12), 0, 1, NULL, NULL, NULL);
}
static RESULT korb_m_class_ss_install(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    if (!KORB_CLASS_P(KORB_REF_GET(self))) return RESULT_OK(KORB_NIL);
    korb_class_def_cfn(c, KORB_REF_GET(self), "scan", korb_m_ss_scan_cf, 1);
    korb_class_def_cfn(c, KORB_REF_GET(self), "skip", korb_m_ss_skip_cf, 1);
    korb_class_def_cfn(c, KORB_REF_GET(self), "[]", korb_m_ss_aref_cf, 1);
    korb_class_def_cfn(c, KORB_REF_GET(self), "matched_size", korb_m_ss_msize_cf, 0);   /* EXPERIMENT SSMSZ */
    korb_class_def_cfn(c, KORB_REF_GET(self), "pos=", korb_m_ss_pos_set_cf, 1);
    korb_class_def_cfn(c, KORB_REF_GET(self), "pointer=", korb_m_ss_pos_set_cf, 1);
    return RESULT_OK(KORB_NIL);
}

/* Regexp#_ss_g_set(g): remember the \\G form strscan.rb built for this pattern (EXPERIMENT SSCAN) */
static RESULT korb_m_re_ss_g_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    if (KORB_REGEXP_P(KORB_REF_GET(self)) && KORB_REGEXP_P(KORB_SLICE_GET(a, 0)))
        ARO_STORE(c, VAL2RE(KORB_REF_GET(self)), &VAL2RE(KORB_REF_GET(self))->ss_g, KORB_SLICE_GET(a, 0));
    return RESULT_OK(KORB_NIL);
}
/* String#__enc_idx: the encoding's index, the key strscan.rb memoizes its validity check under (EXPERIMENT SSCAN) */
static RESULT korb_m_str_enc_idx(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    return RESULT_OK(LONG2FIX((long)KORB_STR_ENC(KORB_REF_GET(self))));
}

/* ---- String#match / match? ----------------------------------------------- */
static RESULT korb_re_coerce_pat(CTX *c, korb_value *slots, korb_value pv, korb_value *out) {
    if (KORB_REGEXP_P(pv)) { *out = pv; return RESULT_OK(KORB_TRUE); }
    if (KORB_STRING_P(pv)) { slots[0] = pv; *out = UNWRAP(korb_re_alloc(c, slots + 1, slots[0], 0)); return RESULT_OK(KORB_TRUE); }
    korb_value cv = pv;                                  /* re-read across the probe / #to_str (pv goes stale) */
    if (KORB_OBJECT_P(pv)) {                             /* a #to_str object is the pattern source */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (korb_responds_to_coerce_p(c, slots, &cv, to_str)) {
            slots[0] = cv;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            if (KORB_STRING_P(sr.value)) {
                slots[0] = sr.value;
                *out = UNWRAP(korb_re_alloc(c, slots + 1, slots[0], 0));
                return RESULT_OK(KORB_TRUE);
            }
            if (sr.value == KORB_NIL) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, slots[0]));   /* CRuby: nil from #to_str means "not a pattern" */
            return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
        }
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, cv));
}
/* `str.match(pat, pos)` — a NEGATIVE pos counts characters back from the end;
 * once out of range on either side there is no match at all.  Returns false when
 * the position cannot be used, else the (non-negative) character offset. */
static bool
korb_re_start_char(CTX *c, korb_value subj, korb_sword_t p, long *out)
{
    if (p < 0) {
        const KorbString *const s = VAL2STR(subj);
        const uint32_t nch = korb_enc_charcount(c->vm, KORB_STR_ENC(subj), korb_str_ptr(s), s->len);
        p += (korb_sword_t)nch;
        if (p < 0) return false;
    }
    *out = (long)p;
    return true;
}
static RESULT korb_m_str_match(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");
    korb_value subj;
    if (UNWRAP(korb_re_subject(c, slots, KORB_REF_GET(self), &subj)) != KORB_TRUE) return RESULT_OK(KORB_NIL);
    slots[0] = subj; korb_value re; RESULT cr = korb_re_coerce_pat(c, slots + 1, KORB_SLICE_GET(a, 0), &re);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    slots[1] = re;
    if (UNLIKELY(KORB_REGEXP_P(KORB_SLICE_GET(a, 0)) && !korb_exact_class_p(c, re, KORB_C_REGEXP))) {
        /* CRuby delegates to pattern.match(self, *rest), so a subclass override is honoured; the block gets its result */
        const uint32_t argc = KORB_SLICE_LEN(a);
        slots[2] = re; slots[3] = slots[0];             /* the subject String (a Symbol's too) */
        for (uint32_t i = 1; i < argc; i++) slots[3 + i] = KORB_SLICE_GET(a, i);
        slots[2] = UNWRAP(korb_send_impl(c, slots + 3 + argc, korb_intern_lit(c->vm, "match", 5), 0, argc, NULL, NULL, NULL));
        if (block != NULL && slots[2] != KORB_NIL) return korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, cself);
        return RESULT_OK(slots[2]);
    }
    if (UNLIKELY(KORB_SLICE_LEN(a) > 2))   /* Regexp#match's own arity */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", (unsigned)KORB_SLICE_LEN(a));
    korb_sword_t posl = 0;
    if (KORB_SLICE_LEN(a) >= 2 && !korb_to_index(KORB_SLICE_GET(a, 1), &posl)) { CHECK(korb_num2long(c, slots + 2, KORB_SLICE_GET(a, 1), &posl)); }   /* #to_int, TypeError / RangeError */
    long startc = 0;
    if (KORB_SLICE_LEN(a) >= 2 && !korb_re_start_char(c, slots[0], posl, &startc))
        { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }   /* out of range → no match */
    size_t startb = korb_re_startb(c->vm, slots[0], startc);
    CHECK(korb_re_check_subject(c, slots + 2, slots[0]));
    KORB_RE_MATCH(m);
    RESULT rr = korb_re_run(c, slots + 2, slots[1], slots[0], startb, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    slots[2] = UNWRAP(korb_re_build_md(c, slots + 2, slots[0], slots[1], &m));
    korb_re_set_lastmatch(c, slots[2]);
    if (block != NULL) return korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, cself);
    return RESULT_OK(slots[2]);
}
static RESULT korb_m_str_match_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    korb_value subj;
    if (UNWRAP(korb_re_subject(c, slots, KORB_REF_GET(self), &subj)) != KORB_TRUE) return RESULT_OK(KORB_FALSE);
    slots[0] = subj; korb_value re; RESULT cr = korb_re_coerce_pat(c, slots + 1, KORB_SLICE_GET(a, 0), &re);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    slots[1] = re;
    korb_sword_t posl = 0;
    if (KORB_SLICE_LEN(a) >= 2 && !korb_to_index(KORB_SLICE_GET(a, 1), &posl)) { CHECK(korb_num2long(c, slots + 2, KORB_SLICE_GET(a, 1), &posl)); }   /* #to_int, TypeError / RangeError */
    long startc = 0;
    if (KORB_SLICE_LEN(a) >= 2 && (!korb_re_start_char(c, slots[0], posl, &startc) || startc > korb_re_ncp(c->vm, slots[0])))
        return RESULT_OK(KORB_FALSE);                    /* out of range → no match, even for an empty pattern (rb_reg_match_p; String#match still clamps) */
    size_t startb = korb_re_startb(c->vm, slots[0], startc);
    CHECK(korb_re_check_subject(c, slots + 2, slots[0]));
    KORB_RE_MATCH(m);
    RESULT rr = korb_re_run(c, slots + 2, slots[1], slots[0], startb, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    return RESULT_OK(rr.value == KORB_TRUE ? KORB_TRUE : KORB_FALSE);
}

/* ---- String#scan --------------------------------------------------------- */
static RESULT korb_re_scan_elem(CTX *c, korb_value *slots, korb_value subj, korb_value mdv, const korb_re_match_t *m) {
    if (m->n_groups == 0) {
        slots[0] = subj; const uint32_t ml = (uint32_t)(m->ends[0] - m->starts[0]);
        KorbString *r = korb_str_alloc(c, slots + 1, ml);
        memcpy(korb_str_ptr_w(r), korb_str_ptr(VAL2STR(slots[0])) + m->starts[0], ml);
        KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(slots[0]));   /* result keeps self's encoding */
        return RESULT_OK((korb_value)r);
    }
    slots[0] = mdv; slots[1] = UNWRAP(korb_ary_new(c, slots + 1, (uint32_t)m->n_groups));
    for (int i = 1; i <= m->n_groups; i++) { slots[2] = UNWRAP(korb_md_group(c, slots + 2, slots[0], i)); CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2])); }
    return RESULT_OK(slots[1]);
}
/* The Regexps escaped from String patterns, an Array of at most KORB_LITRE_N under the hidden "$__litre" */
#define KORB_LITRE_N 8u
static korb_value *korb_re_litre_cell(CTX *c) {
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(vm->litre_idx1 == 0)) {
        const uint32_t sym = korb_intern_lit(vm, "$__litre", 8);
        uint32_t ix = korb_const_index(vm, sym);
        if (ix == UINT32_MAX) { korb_const_define(c, sym, KORB_NIL); ix = korb_const_index(vm, sym); }
        vm->litre_idx1 = ix + 1;
    }
    return &vm->const_vals[vm->litre_idx1 - 1];
}
static korb_value korb_re_litre_find(CTX *c, const char *const src, const uint32_t n, const uint32_t enc) {
    const korb_value ca = *korb_re_litre_cell(c);
    if (!KORB_ARRAY_P(ca)) return KORB_NIL;
    for (uint32_t i = 0; i < VAL2ARY(ca)->len; i++) {
        const korb_value re = korb_ary_ptr(VAL2ARY(ca))[i];
        const korb_value rs = VAL2RE(re)->source;
        if (VAL2STR(rs)->len == n && KORB_STR_ENC(rs) == enc && memcmp(korb_str_ptr(VAL2STR(rs)), src, n) == 0) return re;
    }
    return KORB_NIL;
}
static RESULT korb_re_litre_add(CTX *c, korb_value *slots, const korb_value re) {
    slots[0] = re;
    if (!KORB_ARRAY_P(*korb_re_litre_cell(c))) {
        const RESULT ar = korb_ary_new(c, slots + 1, KORB_LITRE_N);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        *korb_re_litre_cell(c) = ar.value;               /* re-read: the table may have grown */
    }
    slots[1] = *korb_re_litre_cell(c);
    if (VAL2ARY(slots[1])->len < KORB_LITRE_N) return korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]);
    korb_ary_store_at(c, slots[1], c->vm->litre_next, slots[0]);
    c->vm->litre_next = (c->vm->litre_next + 1) % KORB_LITRE_N;
    return RESULT_OK(KORB_NIL);
}
static const bool korb_re_meta[256] = { [0] = 1, ['\\'] = 1, ['.'] = 1, ['*'] = 1, ['+'] = 1, ['?'] = 1, ['('] = 1, [')'] = 1,
                                        ['['] = 1, [']'] = 1, ['{'] = 1, ['}'] = 1, ['|'] = 1, ['-'] = 1, ['^'] = 1, ['$'] = 1 };
/* Coerce a String#scan pattern: a Regexp as-is, but a String matches LITERALLY
 * (unlike #match, which reads it as a regex source), so escape it first. */
static RESULT korb_re_coerce_pat_literal(CTX *c, korb_value *slots, korb_value pv, korb_value *out) {
    if (KORB_REGEXP_P(pv)) { *out = pv; return RESULT_OK(KORB_TRUE); }
    if (KORB_STRING_P(pv)) {                             /* a Symbol is a TypeError, like any non-String */
        const char *b = korb_str_ptr(VAL2STR(pv)); const uint32_t n = VAL2STR(pv)->len;
        const uint32_t penc = KORB_STR_ENC(pv);          /* read before any alloc moves pv */
        if (UNLIKELY(!KORB_ENC_SB(c->vm, penc) && !korb_str_enc_valid(c->vm, VAL2STR(pv), penc))) {
            /* CRuby quotes the String into a Regexp, which refuses the broken character */
            char mb[200]; size_t mz = 0;
            for (uint32_t i = 0; i < n && mz + 5 < sizeof mb; i++) {
                const unsigned char ch = (unsigned char)b[i];
                if (ch >= 0x20 && ch < 0x7F) mb[mz++] = (char)ch;
                else mz += (size_t)snprintf(mb + mz, sizeof mb - mz, "\\x%02X", ch);
            }
            mb[mz] = '\0';
            return korb_raise(c, slots, KORB_E_REGEXP, 0, "invalid multibyte character: /%s/", mb);
        }
        /* escaping at most doubles it: a plain buffer, not a stdio stream (str.sub("x", y) paid fputc / fwrite per char) */
        char sbuf[256];
        const size_t cap = (size_t)n * 2u + 1u;
        char *const buf = cap <= sizeof sbuf ? sbuf : malloc(cap);
        if (!buf) { fprintf(stderr, "koruby: oom (pattern escape)\n"); abort(); }
        size_t z = 0;
        /* Step CHARACTERS: a Shift_JIS trail byte can be '^' or '-', and escaping
         * it would cut the character in half. */
        for (uint32_t i = 0; i < n; ) {
            const uint32_t cl = korb_str_char_bytes(c->vm, penc, (const unsigned char *)b, i, n);
            const uint32_t step = cl ? cl : 1;
            if (cl == 1) {
                if (korb_re_meta[(unsigned char)b[i]]) buf[z++] = '\\';
                buf[z++] = b[i];
            } else { memcpy(buf + z, b + i, cl); z += cl; }
            i += step;
        }
        const korb_value hit = korb_re_litre_find(c, buf, (uint32_t)z, penc);   /* frozen: shared across calls */
        if (hit != KORB_NIL) {
            if (buf != sbuf) free(buf);
            *out = hit;
            return RESULT_OK(KORB_TRUE);
        }
        const RESULT er = korb_str_new(c, slots, buf, (uint32_t)z);
        if (buf != sbuf) free(buf);
        slots[0] = UNWRAP(er);
        KORB_STR_ENC_SET(slots[0], penc);                /* the literal pattern keeps the string's encoding */
        slots[0] = UNWRAP(korb_re_alloc(c, slots + 1, slots[0], 0));
        CHECK(korb_re_litre_add(c, slots + 1, slots[0]));
        *out = slots[1];                                 /* korb_re_litre_add parks it there (it may GC) */
        return RESULT_OK(KORB_TRUE);
    }
    korb_value cv = pv;                                  /* re-read across the probe / #to_str (pv goes stale) */
    if (KORB_OBJECT_P(pv)) {                             /* #to_str-convertible pattern (matches literally) */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (korb_responds_to_coerce_p(c, slots, &cv, to_str)) {
            slots[0] = cv;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (KORB_STRING_P(sr.value)) return korb_re_coerce_pat_literal(c, slots, sr.value, out);
            if (sr.value == KORB_NIL) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, slots[0]));   /* CRuby: nil from #to_str means "not a pattern" */
            return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
        }
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, cv));
}
static RESULT korb_m_str_scan(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value re = KORB_NIL; RESULT cr = korb_re_coerce_pat_literal(c, slots, KORB_SLICE_GET(a, 0), &re);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    korb_re_set_lastmatch(c, KORB_NIL);              /* $~ ← nil, then last match (or stays nil if none) */
    slots[0] = KORB_REF_GET(self); slots[1] = re;
    CHECK(korb_re_check_subject(c, slots + 2, slots[0]));
    if (KORB_STRING_P(KORB_SLICE_GET(a, 0))) {          /* a String pattern, once neither is broken: rb_enc_check(str, pat) */
        uint32_t ce;
        if (UNLIKELY(!korb_str_enc_combine(c->vm, slots[0], KORB_SLICE_GET(a, 0), &ce)))
            return korb_raise_enc_compat(c, slots + 2, KORB_STR_ENC(slots[0]), KORB_STR_ENC(KORB_SLICE_GET(a, 0)));
    }
    slots[2] = block ? KORB_NIL : UNWRAP(korb_ary_new(c, slots + 2, 0));
    long off = 0;
    for (;;) {
        const KorbString *s = VAL2STR(slots[0]); if (off > (long)s->len) break;
        KORB_RE_MATCH(m); RESULT rr = korb_re_run(c, slots + 3, slots[1], slots[0], (size_t)off, &m);
        if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
        if (rr.value != KORB_TRUE) break;
        slots[3] = UNWRAP(korb_re_build_md(c, slots + 3, slots[0], slots[1], &m)); korb_re_set_lastmatch(c, slots[3]);
        slots[4] = UNWRAP(korb_re_scan_elem(c, slots + 4, slots[0], slots[3], &m));
        if (block) {
            RESULT yr = korb_block_yield(c, slots + 5, block, def_env, &slots[4], 1, cself);
            if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
            korb_re_set_lastmatch(c, slots[3]);        /* the block may have matched → restore this iteration's $~ */
        }
        else CHECK(korb_ary_push_val(c, slots + 5, KORB_REF_AT(&slots[2]), slots[4]));
        off = (m.ends[0] > m.starts[0]) ? m.ends[0] : m.starts[0] + 1;
        if (UNLIKELY(KORB_STR_ENC(slots[0]) >= KORB_ENC_OTHER_MIN) && m.ends[0] == m.starts[0] &&
            m.starts[0] < (long)VAL2STR(slots[0])->len) {    /* UTF-16/32 etc.: no UTF-8 continuation bytes */
            const KorbString *s2 = VAL2STR(slots[0]);
            off = m.starts[0] + korb_re_char_len(c->vm, KORB_STR_ENC(slots[0]), (const unsigned char *)korb_str_ptr(s2),
                                                 (uint32_t)m.starts[0], s2->len);
        } else if (KORB_STR_ENC(slots[0]) < KORB_ENC_OTHER_MIN && !KORB_ENC_SB(c->vm, KORB_STR_ENC(slots[0]))) {   /* an empty match advances one CHARACTER,
                                                              * not one byte — but a single-byte encoding
                                                              * has no continuation bytes to skip */
            const KorbString *s2 = VAL2STR(slots[0]);
            while (off < (long)s2->len && ((unsigned char)korb_str_ptr(s2)[off] & 0xC0) == 0x80) off++;
        }
    }
    return RESULT_OK(block ? slots[0] : slots[2]);
}

/* ---- String#gsub/sub with a Regexp (forward-declared for string.c) -------- */
/* 0, or a \k<name> CRuby rejects: 1 = no such group (*bad_at / *bad_len name it), 2 = malformed */
static int korb_re_expand_repl(CTX *c, struct korb_bb *const ms, const char *rep, uint32_t rn, const char *subj, uint32_t slen, const korb_re_match_t *m, korb_value re,
                               uint32_t *const bad_at, uint32_t *const bad_len) {
    bool named = false;   /* decided before the loop: `re` is not read again after a may-GC call */
    if (KORB_REGEXP_P(re) && c->vm->re_named_fn.fn != NULL) {
        for (uint32_t k = 0; k + 1 < rn; k++) if (rep[k] == '\\' && rep[k + 1] >= '1' && rep[k + 1] <= '9') {
            const korb_re_named_fn_t nf0 = c->vm->re_named_fn; const KorbString *const pat0 = VAL2STR(VAL2RE(re)->source); int idx0 = -1;
            named = nf0.fn(korb_str_ptr(pat0), pat0->len, VAL2RE(re)->flags, 0, &idx0, NULL) != NULL;
            break;
        }
    }
    for (uint32_t i = 0; i < rn; i++) {
        if (rep[i] == '\\' && i + 1 < rn) {
            char nx = rep[i + 1];
            if (nx >= '1' && nx <= '9' && named) { i++; continue; }   /* named groups make plain \N empty (CRuby) */
            if (nx >= '0' && nx <= '9') { int g = nx - '0'; if (g <= m->n_groups && m->starts[g] >= 0) korb_bb_put(ms, subj + m->starts[g], (size_t)(m->ends[g] - m->starts[g])); i++; continue; }
            else if (nx == '&') { if (m->starts[0] >= 0) korb_bb_put(ms, subj + m->starts[0], (size_t)(m->ends[0] - m->starts[0])); i++; continue; }
            else if (nx == '+') { for (int g = m->n_groups; g >= 1; g--) if (m->starts[g] >= 0) { korb_bb_put(ms, subj + m->starts[g], (size_t)(m->ends[g] - m->starts[g])); break; } i++; continue; }
            else if (nx == '`') { korb_bb_put(ms, subj, (size_t)m->starts[0]); i++; continue; }
            else if (nx == '\'') { korb_bb_put(ms, subj + m->ends[0], (size_t)(slen - m->ends[0])); i++; continue; }
            else if (nx == '\\') { korb_bb_putc(ms, '\\'); i++; continue; }
            else if (nx == 'k' && i + 2 < rn && rep[i + 2] == '<') {
                uint32_t j = i + 3; while (j < rn && rep[j] != '>') j++;
                if (j >= rn) return 2;                         /* "\k<" with no closing ">" (an empty name is an unknown group: IndexError) */
                int gi = -1; korb_re_named_fn_t nf = c->vm->re_named_fn;
                if (nf.fn && KORB_REGEXP_P(re)) { const KorbString *pat = VAL2STR(VAL2RE(re)->source); const uint32_t fl = VAL2RE(re)->flags;
                    /* A name may be on SEVERAL groups (one per alternative, as in
                     * rubocop's `(?<name>..)::#<Class:\k<name>>|#<Class:(?<name>..)>`);
                     * the one that took part is the answer, last match winning —
                     * same rule MatchData#[name] follows.  Stopping at the first
                     * name match emitted the empty unmatched alternative. */
                    for (int k = 0; ; k++) { int idx = -1; uint32_t gnl = 0; const char *gn = nf.fn(korb_str_ptr(pat), pat->len, fl, k, &idx, &gnl); if (!gn) break;
                        if (gnl != j - (i + 3) || memcmp(gn, rep + i + 3, j - (i + 3)) != 0) continue;
                        if (idx <= m->n_groups && m->starts[idx] >= 0) gi = idx;   /* participated */
                        else if (gi < 0) gi = idx; } }
                if (gi < 0) { *bad_at = i + 3; *bad_len = j - (i + 3); return 1; }   /* no group of that name (a String pattern has none) */
                if (gi <= m->n_groups && m->starts[gi] >= 0) korb_bb_put(ms, subj + m->starts[gi], (size_t)(m->ends[gi] - m->starts[gi]));
                i = j; continue;
            }
        }
        korb_bb_putc(ms, rep[i]);
    }
    return 0;
}
/* The text one replacement expands to when a UTF-16/32 string or two encodings are involved (do_regsub): its encoding is
 * negotiated piece by piece (rb_enc_str_buf_cat), so an UTF-16 "\\0" gives the match in the subject's encoding. */
struct korb_re_val { struct korb_bb b; uint32_t enc, bad_enc; bool asc; char name[256]; };   /* name: the unknown \\k<name>, in UTF-8 when it was wide */
static bool korb_re_val_cat(const struct korb_vm *const vm, struct korb_re_val *const v, const char *const p, const size_t n, const uint32_t enc) {
    if (n == 0) return true;
    bool asc = korb_enc_ascii_compat_idx(vm, enc);
    for (size_t i = 0; asc && i < n; i++) asc = (unsigned char)p[i] < 0x80;
    if (v->b.len == 0 && !(korb_enc_ascii_compat_idx(vm, v->enc) && korb_enc_ascii_compat_idx(vm, enc))) { v->enc = enc; v->asc = asc; }
    else {
        const uint32_t was = v->enc;
        if (!korb_str_enc_fold_raw(vm, &v->enc, &v->asc, enc, asc)) { v->enc = was; v->bad_enc = enc; return false; }
    }
    korb_bb_put(&v->b, p, n);
    return true;
}
/* The group \\k<nm> names: the last one of that name that took part, else the last one, -1 = none.  nl 0 with nm NULL: any named group? */
static int korb_re_val_group(const struct korb_vm *const vm, const korb_value re, const char *const nm, const uint32_t nl, const korb_re_match_t *const m) {
    const korb_re_named_fn_t nf = vm->re_named_fn;
    if (nf.fn == NULL || !KORB_REGEXP_P(re) || !KORB_STRING_P(VAL2RE(re)->source)) return -1;
    const KorbString *const src = VAL2STR(VAL2RE(re)->source);
    const char *pat = korb_str_ptr(src); uint32_t plen = src->len;
    korb_re_wide_buf wb = { NULL, NULL, 0 }; bool be = false;
    const uint32_t unit = korb_re_enc_unit(vm, KORB_STR_ENC(VAL2RE(re)->source), &be);
    if (unit && korb_re_wide_decode((const unsigned char *)pat, plen, unit, be, false, &wb)) { pat = wb.u8; plen = wb.len; }
    int gi = -1;
    for (int k = 0; ; k++) {
        int idx = -1; uint32_t gnl = 0;
        const char *const gn = nf.fn(pat, plen, VAL2RE(re)->flags, k, &idx, &gnl);
        if (gn == NULL) break;
        if (nm == NULL) { gi = idx; break; }
        if (gnl == nl && memcmp(gn, nm, nl) == 0 && (gi < 0 || (idx <= m->n_groups && m->starts[idx] >= 0))) gi = idx;
    }
    free(wb.u8);
    return gi;
}
/* 0; 1 = v->enc and v->bad_enc do not mix; 2 = malformed \k<; 3 = no group v->name */
static __attribute__((noinline, cold)) int korb_re_expand_repl_mixed(const struct korb_vm *const vm, struct korb_re_val *const v, const char *const rep, const uint32_t rn,
                                                                     const uint32_t rep_enc, const char *const src, const uint32_t sn, const uint32_t senc,
                                                                     const korb_re_match_t *const m, const korb_value re) {
    bool be = false, any = false;
    const uint32_t unit = korb_re_enc_unit(vm, rep_enc, &be);
    korb_bb_init(&v->b); v->enc = KORB_ENC_BINARY; v->asc = true;
    #define KORB_RV_GET(at, cl) ({ int g_ = -1; \
        if (unit) { *(cl) = (at) + unit <= rn ? unit : rn - (at); \
                    if ((at) + unit <= rn) { const uint32_t u_ = korb_re_wide_unit_at((const unsigned char *)rep + (at), unit, be); if (u_ < 0x80) g_ = (int)u_; } } \
        else if ((unsigned char)rep[at] < 0x80) { *(cl) = 1; g_ = rep[at]; } \
        else { const uint32_t n_ = korb_str_char_bytes(vm, rep_enc, (const unsigned char *)rep, (at), rn); *(cl) = n_ == 0 ? 1 : n_ > rn - (at) ? rn - (at) : n_; } \
        g_; })
    #define KORB_RV_CAT(p, n, e) do { if (!korb_re_val_cat(vm, v, (p), (size_t)(n), (e))) return 1; } while (0)
    uint32_t p = 0, i = 0, cl;
    while (i < rn) {
        int ch = KORB_RV_GET(i, &cl);
        const uint32_t ss = i;
        i += cl;
        if (ch != '\\' || i >= rn) continue;
        any = true;
        KORB_RV_CAT(rep + p, ss - p, rep_enc);
        ch = KORB_RV_GET(i, &cl);
        i += cl; p = i;
        int g = -1;
        if (ch >= '1' && ch <= '9') { if (korb_re_val_group(vm, re, NULL, 0, m) >= 0) continue; g = ch - '0'; }   /* named groups make plain \N empty */
        else if (ch == '0' || ch == '&') g = 0;
        else if (ch == '+') { for (g = m->n_groups; g > 0 && m->starts[g] < 0; g--) ; if (g == 0) continue; }
        else if (ch == '`') { KORB_RV_CAT(src, m->starts[0], senc); continue; }
        else if (ch == '\'') { KORB_RV_CAT(src + m->ends[0], sn - m->ends[0], senc); continue; }
        else if (ch == '\\') { KORB_RV_CAT(rep + i - cl, cl, rep_enc); continue; }
        else {
            if (ch == 'k' && i < rn && KORB_RV_GET(i, &cl) == '<') {
                const uint32_t at = i + cl;
                uint32_t j = at;
                while (j < rn && KORB_RV_GET(j, &cl) != '>') j += cl;
                if (j >= rn) return 2;
                const char *nm = rep + at; uint32_t nl = j - at;
                korb_re_wide_buf wb = { NULL, NULL, 0 };
                if (unit && korb_re_wide_decode((const unsigned char *)nm, nl, unit, be, false, &wb)) { nm = wb.u8; nl = wb.len; }
                g = rep_enc == senc || (korb_enc_ascii_compat_idx(vm, rep_enc) && korb_enc_ascii_compat_idx(vm, senc)) ? korb_re_val_group(vm, re, nm, nl, m) : -1;
                if (g < 0) snprintf(v->name, sizeof v->name, "%.*s", (int)nl, nm);
                free(wb.u8);
                if (g < 0) return 3;
                p = i = j + cl;
            } else {
                KORB_RV_CAT(rep + ss, i - ss, rep_enc);
                continue;
            }
        }
        if (g <= m->n_groups && m->starts[g] >= 0) KORB_RV_CAT(src + m->starts[g], m->ends[g] - m->starts[g], senc);
    }
    if (!any) v->enc = rep_enc;                          /* nothing to expand: the replacement itself */
    if (p < rn) KORB_RV_CAT(rep + p, rn - p, rep_enc);
    #undef KORB_RV_CAT
    #undef KORB_RV_GET
    return 0;
}
/* sub's result encoding when the receiver (senc) and the replacement (oenc) differ (rb_str_sub_bang): two that do not mix
 * still give oenc when only ASCII surrounds the match; UINT32_MAX = incompatible, always so for a UTF-16/32 receiver. */
static __attribute__((noinline, cold)) uint32_t korb_re_sub_enc(const struct korb_vm *const vm, const korb_value subj, const korb_re_match_t *const m,
                                                                const uint32_t senc, const uint32_t oenc, const bool bad) {
    const KorbString *const s = VAL2STR(subj);
    if (!korb_enc_ascii_compat_idx(vm, senc)) return s->len != 0 ? UINT32_MAX : oenc;
    if (!bad) return oenc;
    if ((uint32_t)m->ends[0] > s->len) return UINT32_MAX;
    for (uint32_t k = 0; k < s->len; k++)
        if ((k < (uint32_t)m->starts[0] || k >= (uint32_t)m->ends[0]) && (unsigned char)korb_str_ptr(s)[k] >= 0x80) return UINT32_MAX;
    return oenc;
}
/* The exception for korb_re_expand_repl_mixed's `bad`; frees v. */
static __attribute__((noinline, cold)) RESULT korb_re_val_fail(CTX *c, korb_value *slots, struct korb_re_val *const v, const int bad) {
    char nm[sizeof v->name];
    memcpy(nm, v->name, bad == 3 ? sizeof nm : 0);
    const uint32_t enc = v->enc, other = v->bad_enc;
    korb_bb_free(&v->b); free(v);
    if (bad == 1) return korb_raise_enc_compat(c, slots, enc, other);
    if (bad == 2) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "invalid group name reference format");
    return korb_idx_name_err(c, slots, nm, (uint32_t)strlen(nm));
}
/* String/Symbol → a literal (all-metachars-escaped) Regexp, for String-pattern
 * gsub/sub/split routed through the engine (so $~ / MatchData behave). */
RESULT korb_re_literal_regexp(CTX *c, korb_value *slots, korb_value pv, korb_value *out) {
    return korb_re_coerce_pat_literal(c, slots, pv, out);
}
/* Emit v into ms as a String, dispatching a user-defined #to_s (CRuby coerces
 * gsub block results and Hash-replacement values with #to_s). */
static RESULT korb_emit_to_s(CTX *c, korb_value *slots, struct korb_bb *const ms, korb_value v) {
    if (KORB_STRING_P(v)) { const KorbString *r = VAL2STR(v); korb_bb_put(ms, korb_str_ptr(r), r->len); return RESULT_OK(KORB_NIL); }
    slots[0] = v;
    RESULT sr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    if (KORB_STRING_P(sr.value)) { const KorbString *r = VAL2STR(sr.value); korb_bb_put(ms, korb_str_ptr(r), r->len); }
    else KORB_BB_VIA_FILE(ms, korb_fprint_to_s(c, vf_, sr.value));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_hash_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (hash.c) */
RESULT korb_re_str_gsub(CTX *c, korb_value *slots, korb_ref self, korb_slice a, korb_value re, bool global, bool in_place, NODE *block, korb_value *def_env, korb_value *cself) {
    slots[0] = KORB_REF_GET(self); slots[1] = re;
    if (in_place && block != NULL) {   /* EXPERIMENT GSUBNOHIT: gsub!/sub! with a block and no match: self stays, nothing to copy */
        KORB_RE_MATCH(m0);
        const RESULT r0 = korb_re_run(c, slots + 3, slots[1], slots[0], 0, &m0);
        if (UNLIKELY(r0.state != KORB_NORMAL)) return r0;
        if (r0.value != KORB_TRUE) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    }
    const KorbString *s0 = VAL2STR(slots[0]); const uint32_t sn = s0->len;
    char *const src = malloc(sn ? sn : 1); memcpy(src, korb_str_ptr(s0), sn);
    char *rep = NULL; uint32_t rn = 0; korb_value hashrep = KORB_NIL;
    uint32_t rep_enc = KORB_ENC_UTF8; bool rep_asc = true;   /* a String replacement's own encoding joins the result's */
    if (block == NULL) {
        if (KORB_SLICE_LEN(a) < 2) {   /* sub → ArgumentError; gsub(pat) → Enumerator over the matches */
            if (!global) { free(src); return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 1, expected 2)"); }
            free(src);
            /* lazy, as CRuby's enum_for(:gsub, pat): running it substitutes with the block it is given, so
             * `gsub!(re).with_index { |m, i| i }` answers the replaced String (ActiveSupport's SafeBuffer test) */
            slots[2] = KORB_REF_GET(self);
            slots[3] = ID2SYM(in_place ? korb_intern_lit(c->vm, "gsub!", 5) : korb_intern_lit(c->vm, "gsub", 4));
            slots[4] = KORB_SLICE_GET(a, 0);
            RESULT nr = korb_send_impl(c, slots + 5, korb_intern_lit(c->vm, "enum_for", 8), 0, 2, NULL, NULL, NULL);
            if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
            if (KORB_ENUM_P(nr.value)) VAL2ENUM(nr.value)->size_unknown = 1;   /* CRuby's gsub enumerator reports no size */
            return nr;
        }
        korb_value rv = KORB_SLICE_GET(a, 1);
        if (KORB_STRING_P(rv)) { const KorbString *rs = VAL2STR(rv); rn = rs->len; rep = malloc(rn ? rn : 1); memcpy(rep, korb_str_ptr(rs), rn);
                                 rep_enc = KORB_STR_ENC(rv); rep_asc = korb_str_ascii_only_p(c->vm, rv); }
        else if (KORB_HASH_P(rv)) { hashrep = rv; slots[2] = rv; }
        else if (KORB_OBJECT_P(rv) && ({ const RESULT hr_ = korb_coerce_to_hash_x(c, slots + 3, &rv, true);   /* rb_check_hash_type before StringValue */
                                          if (UNLIKELY(hr_.state != KORB_NORMAL)) { free(src); return hr_; }
                                          hr_.value == KORB_TRUE; })) { hashrep = rv; slots[2] = rv; }
        else {                          /* coerce replacement via #to_str */
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            if (KORB_OBJECT_P(rv) && korb_responds_to_coerce_p(c, slots + 3, &rv, to_str)) {
                slots[3] = rv;
                RESULT sr = korb_send_impl(c, slots + 4, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) { free(src); return sr; }
                if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 4, (slots + 4)[-1], sr.value, "String", "to_str");
                if (!KORB_STRING_P(sr.value)) {   /* it answered, with the wrong type: CRuby names the method */
                    free(src);
                    const char *const rn0 = korb_coerce_name(c, slots[3]);
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into String (%s#to_str gives %s)",
                                      rn0, rn0, korb_coerce_name(c, sr.value));
                }
                const KorbString *rs = VAL2STR(sr.value); rn = rs->len; rep = malloc(rn ? rn : 1); memcpy(rep, korb_str_ptr(rs), rn);
                rep_enc = KORB_STR_ENC(sr.value); rep_asc = korb_str_ascii_only_p(c->vm, sr.value);
            } else { free(src); return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, rv)); }
        }
    }
    struct korb_bb bb_; struct korb_bb *const ms = &bb_; korb_bb_init(ms);
    long off = 0; bool replaced = false;
    /* the result encoding is negotiated with every replacement, as CRuby does */
    const uint32_t senc = KORB_STR_ENC(KORB_REF_GET(self));
    uint32_t renc = senc;  bool rasc = true;
    bool renc_bad = false;  uint32_t renc_other = 0, renc_at_bad = 0;
    /* Each piece is appended as rb_enc_cr_str_buf_cat does: an empty piece is nothing, the first piece into the
     * still-empty result gives it its encoding when either side is not ASCII-compatible (a block answering
     * UTF-32BE / ISO-2022-JP: mail), and the rest fold in (the error names the result's encoding, then the piece's). */
    #define KORB_GSUB_FOLD(eb, ab, blen) do { \
        if ((blen) != 0 && !renc_bad) { \
            if (ms->len == 0 && !(korb_enc_ascii_compat_idx(c->vm, renc) && korb_enc_ascii_compat_idx(c->vm, (eb)))) { \
                renc = (eb); rasc = (ab); } \
            else { const uint32_t ren0_ = renc; \
                   if (!korb_str_enc_fold_raw(c->vm, &renc, &rasc, (eb), (ab))) { renc_bad = true; renc_at_bad = ren0_; renc_other = (eb); } } \
        } \
    } while (0)
    /* only the source bytes that SURVIVE count: replacing the sole non-ASCII
     * run leaves an ASCII-only left side, which then yields to the replacement */
    #define KORB_GSUB_KEEP(p, n) do { \
        const unsigned char *kp_ = (const unsigned char *)(p); const size_t kn_ = (n); \
        bool khi_ = false; \
        for (size_t ki_ = 0; ki_ < kn_; ki_++) if (kp_[ki_] >= 0x80) { khi_ = true; break; } \
        if (khi_ || renc != senc || ms->len == 0) KORB_GSUB_FOLD(senc, !khi_, kn_); \
        korb_bb_put(ms, (p), kn_); \
    } while (0)
    bool rbe;   /* a UTF-16/32 subject, or a non-ASCII replacement in another encoding: expanded piece by piece */
    const bool mixed = rep != NULL && ((UNLIKELY(rep_enc != senc) && !rep_asc) || (UNLIKELY(senc >= KORB_ENC_OTHER_MIN) && korb_re_enc_unit(c->vm, senc, &rbe) != 0));
    KORB_RE_MATCH(last_m); bool have_last = false;   /* POD copy of the final match → $~ after the loop */
    while (off <= (long)sn) {
        KORB_RE_MATCH(m); RESULT rr = korb_re_run(c, slots + 3, slots[1], slots[0], (size_t)off, &m);
        if (UNLIKELY(rr.state != KORB_NORMAL)) { free(src); free(rep); korb_bb_free(ms); return rr; }
        if (rr.value != KORB_TRUE) break;
        korb_re_match_copy(&last_m, &m); have_last = true;
        const long ms0 = m.starts[0], me0 = m.ends[0];
        KORB_GSUB_KEEP(src + off, (size_t)(ms0 - off));
        if (block) {
            slots[3] = UNWRAP(korb_re_build_md(c, slots + 3, slots[0], slots[1], &m)); korb_re_set_lastmatch(c, slots[3]);
            slots[4] = UNWRAP(korb_md_group(c, slots + 4, slots[3], 0));
            RESULT yr = korb_block_yield(c, slots + 5, block, def_env, &slots[4], 1, cself);
            if (UNLIKELY(yr.state != KORB_NORMAL)) { free(src); korb_bb_free(ms); return yr; }
            if (in_place && UNLIKELY(VAL2STR(slots[0])->len != sn)) {   /* the block resized self under us */
                free(src); korb_bb_free(ms);
                return korb_raise(c, slots + 4, KORB_E_RUNTIME, 0, "string modified");
            }
            if (in_place && UNLIKELY(((const AroObjectHeader *)(uintptr_t)slots[0])->flags & KORB_FL_FROZEN)) {   /* the block froze self */
                free(src); korb_bb_free(ms);
                KORB_CHECK_FROZEN(c, slots + 4, slots[0]);
            }
            slots[4] = yr.value;
            if (KORB_STRING_P(slots[4]))
                KORB_GSUB_FOLD(KORB_STR_ENC(slots[4]), korb_str_ascii_only_p(c->vm, slots[4]), VAL2STR(slots[4])->len);
            RESULT er = korb_emit_to_s(c, slots + 5, ms, slots[4]);
            if (UNLIKELY(er.state != KORB_NORMAL)) { free(src); free(rep); korb_bb_free(ms); return er; }
        } else if (hashrep != KORB_NIL) {
            const uint32_t ml = (uint32_t)(me0 - ms0);
            slots[3] = UNWRAP(korb_str_new(c, slots + 3, src + ms0, ml));   /* whole match = hash key */
            KORB_STR_ENC_SET(slots[3], senc);   /* the match carries the SUBJECT's encoding, or a binary
                                                 * high-byte key misses a binary table (URI's escape table) */
            /* CRuby's rb_hash_aref: the C lookup with the default / default_proc / a Ruby #default, never a
             * subclass's or a redefined #[] (railsbench: 24k #[] sends an iteration) */
            slots[4] = slots[2];
            slots[5] = slots[3];
            RESULT hr = korb_m_hash_aref(c, slots + 6, KORB_REF_AT(&slots[4]), KORB_SLICE_MAKE(&slots[5], 1));
            if (UNLIKELY(hr.state != KORB_NORMAL)) { free(src); free(rep); korb_bb_free(ms); return hr; }
            slots[4] = hr.value;
            if (KORB_STRING_P(slots[4]))
                KORB_GSUB_FOLD(KORB_STR_ENC(slots[4]), korb_str_ascii_only_p(c->vm, slots[4]), VAL2STR(slots[4])->len);
            RESULT er = korb_emit_to_s(c, slots + 5, ms, slots[4]);        /* nil → "", else #to_s */
            if (UNLIKELY(er.state != KORB_NORMAL)) { free(src); free(rep); korb_bb_free(ms); return er; }
        } else if (UNLIKELY(mixed)) {
            struct korb_re_val *const v = malloc(sizeof *v);   /* not in this frame: gsub's own path stays as small as it was */
            if (v == NULL) abort();
            const int bad = korb_re_expand_repl_mixed(c->vm, v, rep, rn, rep_enc, src, sn, senc, &m, slots[1]);
            if (UNLIKELY(bad != 0)) {
                free(src); free(rep); korb_bb_free(ms);
                return korb_re_val_fail(c, slots + 3, v, bad);
            }
            KORB_GSUB_FOLD(v->enc, v->asc, v->b.len);
            korb_bb_put(ms, v->b.p, v->b.len);
            korb_bb_free(&v->b); free(v);
        } else {
            if (!rep_asc || renc != senc || ms->len == 0) KORB_GSUB_FOLD(rep_enc, rep_asc, rn);
            uint32_t bad_at = 0, bad_len = 0;
            const int bad = korb_re_expand_repl(c, ms, rep, rn, src, sn, &m, slots[1], &bad_at, &bad_len);
            if (UNLIKELY(bad != 0)) {
                char nm[256]; const uint32_t nl = bad_len < sizeof nm - 1 ? bad_len : (uint32_t)sizeof nm - 1;
                if (bad == 1) memcpy(nm, rep + bad_at, nl);
                free(src); free(rep); korb_bb_free(ms);
                if (bad == 2) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "invalid group name reference format");
                return korb_idx_name_err(c, slots, nm, nl);
            }
        }
        replaced = true;
        if (me0 > ms0) off = me0;
        else {
            if (ms0 < (long)sn) {
                uint32_t cl = KORB_ENC_SB(c->vm, senc) ? 1u
                            : korb_re_char_len(c->vm, senc, (const unsigned char *)src, (uint32_t)ms0, sn);
                if (!cl) cl = 1;
                KORB_GSUB_KEEP(src + ms0, cl);
                off = ms0 + cl;
            } else {
                off = ms0 + 1;
            }
        }
        if (!global) break;
    }
    if (off <= (long)sn) KORB_GSUB_KEEP(src + off, (size_t)(sn - off));
    #undef KORB_GSUB_KEEP
    #undef KORB_GSUB_FOLD
    free(src); free(rep);
    /* $~ = MatchData of the last match (nil if none), for access after gsub returns */
    if (have_last) {
        slots[3] = UNWRAP(korb_re_build_md(c, slots + 3, slots[0], slots[1], &last_m)); korb_re_set_lastmatch(c, slots[3]);
        if (in_place) CHECK(korb_str_md_cow(c, slots + 4, KORB_REF_AT(&slots[0])));   /* $~ keeps the pre-substitution text */
    }
    else korb_re_set_lastmatch(c, KORB_NIL);
    if (UNLIKELY(renc_bad || renc != senc) && !global && replaced) {
        const uint32_t oenc = !renc_bad ? renc : renc_other != senc ? renc_other : renc_at_bad;
        renc = korb_re_sub_enc(c->vm, slots[0], &last_m, senc, oenc, renc_bad);
        if (renc == UINT32_MAX) { korb_bb_free(ms); return korb_raise_enc_compat(c, slots + 3, senc, oenc); }   /* the receiver first, then the replacement */
        renc_bad = false;
    }
    if (renc_bad) { korb_bb_free(ms); return korb_raise_enc_compat(c, slots + 3, renc_at_bad, renc_other); }
    if (in_place && !replaced) { korb_bb_free(ms); return RESULT_OK(KORB_NIL); }   /* self stays: no copy to make */
    RESULT nr = korb_str_new(c, slots + 3, ms->p, ms->len); korb_bb_free(ms);
    if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
    KORB_STR_ENC_SET(nr.value, renc);   /* self's encoding, widened by the replacements */
    if (!in_place) return nr;
    slots[3] = nr.value; const KorbString *res = VAL2STR(slots[3]); const uint32_t w = res->len;
    KorbString *s2 = korb_str_ensure(c, slots + 4, self, w); res = VAL2STR(slots[3]);
    memcpy(korb_str_ptr_w(s2), korb_str_ptr(res), w); korb_str_set_len(s2, w); korb_str_ptr_w(s2)[w] = '\0';
    if (replaced) KORB_STR_ENC_SET(KORB_REF_GET(self), renc);   /* gsub! widens self's encoding too */
    return RESULT_OK(replaced ? KORB_REF_GET(self) : KORB_NIL);
}

/* ---- String#split with a Regexp (forward-declared for string.c) ---------- */
/* Emit a field [beg, beg+len) of subj into res, deferring empty fields when
 * empty_count >= 0 (limit omitted/0 → trailing empties suppressed).  Mirrors
 * MRI's split_string()/SPLIT_STR: on a non-empty field, flush any deferred
 * empties first, then push the substring. */
static RESULT korb_re_split_emit(CTX *c, korb_value *slots, korb_ref res, korb_value *subj, long beg, long len, long *empty_count) {
    if (*empty_count >= 0 && len == 0) { (*empty_count)++; return RESULT_OK(KORB_NIL); }
    while (*empty_count > 0) { slots[0] = UNWRAP(korb_str_new(c, slots, "", 0)); CHECK(korb_ary_push_val(c, slots + 1, res, slots[0])); (*empty_count)--; }
    slots[0] = UNWRAP(korb_re_slice(c, slots, subj, beg, beg + len));
    CHECK(korb_ary_push_val(c, slots + 1, res, slots[0]));
    return RESULT_OK(KORB_NIL);
}
RESULT korb_re_str_split(CTX *c, korb_value *slots, korb_ref self, korb_value re, long limit) {
    slots[0] = KORB_REF_GET(self); slots[1] = re; slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 0));
    korb_ref res = KORB_REF_AT(&slots[2]);
    const long len0 = (long)VAL2STR(slots[0])->len;
    /* CRuby's split by chars (`//`) runs no search, so only a non-empty pattern sets `$~` */
    /* and a source of a single " " is split as a plain string by CRuby (no search, `$~` untouched) */
    const korb_value rsrc = VAL2RE(slots[1])->source;      /* re moved: the Array above allocated */
    const bool set_bref = !KORB_STRING_P(rsrc) || (VAL2STR(rsrc)->len != 0 && !(VAL2STR(rsrc)->len == 1 && korb_str_ptr(VAL2STR(rsrc))[0] == ' '));
    if (len0 == 0) {                                          /* "".split(x) → [] (any limit) */
        if (set_bref) korb_re_set_lastmatch(c, KORB_NIL);
        return RESULT_OK(KORB_REF_GET(res));
    }
    /* empty_count: 0 → defer/suppress trailing empties (limit omitted/0);
     * -1 → push all empties immediately (negative or positive limit). */
    long empty_count = (limit == 0) ? 0 : -1;
    long beg = 0, start = 0, i = 1;
    int last_null = 0;
    for (;;) {
        const KorbString *s = VAL2STR(slots[0]); const long len = (long)s->len;
        if (start > len) { if (set_bref) korb_re_set_lastmatch(c, KORB_NIL); break; }   /* CRuby searches past the end and fails */
        KORB_RE_MATCH(m); RESULT rr = korb_re_run(c, slots + 5, slots[1], slots[0], (size_t)start, &m);
        if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
        if (rr.value != KORB_TRUE) { if (set_bref) korb_re_set_lastmatch(c, KORB_NIL); break; }   /* the last search failed */
        const long b0 = m.starts[0], e0 = m.ends[0];
        if (start == b0 && b0 == e0) {                       /* zero-width match at the search start */
            const unsigned char *d = (const unsigned char *)korb_str_ptr(VAL2STR(slots[0]));
            if (last_null == 1) {
                const uint32_t cl = korb_re_char_len(c->vm, KORB_STR_ENC(slots[0]), d, (uint32_t)beg, (uint32_t)len);
                CHECK(korb_re_split_emit(c, slots + 5, res, &slots[0], beg, cl, &empty_count));
                beg = start;
            } else {
                if (start == len) start++;
                else start += korb_re_char_len(c->vm, KORB_STR_ENC(slots[0]), d, (uint32_t)start, (uint32_t)len);
                last_null = 1;
                continue;
            }
        } else {
            CHECK(korb_re_split_emit(c, slots + 5, res, &slots[0], beg, b0 - beg, &empty_count));
            beg = start = e0;
        }
        last_null = 0;
        for (int g = 1; g <= m.n_groups; g++) {              /* captures (non-participating omitted) */
            if (m.starts[g] < 0) continue;
            CHECK(korb_re_split_emit(c, slots + 5, res, &slots[0], m.starts[g], m.ends[g] - m.starts[g], &empty_count));
        }
        if (limit > 0 && limit <= ++i) {   /* stopped on a match: it is `$~` */
            if (set_bref) { slots[3] = UNWRAP(korb_re_build_md(c, slots + 5, slots[0], slots[1], &m)); korb_re_set_lastmatch(c, slots[3]); }
            break;
        }
    }
    const long len = (long)VAL2STR(slots[0])->len;          /* trailing field */
    if (len > 0 && (limit != 0 || len > beg))
        CHECK(korb_re_split_emit(c, slots + 5, res, &slots[0], beg, len - beg, &empty_count));
    return RESULT_OK(KORB_REF_GET(res));
}

/* ---- String#[] / index with a Regexp (forward-declared) ------------------ */
/* Byte span [*bs, *be) of a Regexp match on self (optional capture group by
 * index or name); sets $~ and *found. Used by String#[]= and String#slice!.
 * `write` (String#[]=) reports every miss as the IndexError CRuby raises there;
 * a read just leaves *found false. */
RESULT korb_re_str_span(CTX *c, korb_value *slots, korb_ref self, korb_value re, korb_value group_or_nil, bool *found, uint32_t *bs, uint32_t *be, bool write) {
    /* the capture argument outlives the match run (which allocates), so it is
     * parked in a slot rather than kept in a C local */
    slots[0] = KORB_REF_GET(self); slots[1] = re; slots[2] = group_or_nil; KORB_RE_MATCH(m);
    CHECK(korb_re_check_subject(c, slots + 3, slots[0]));   /* a broken subject raises before any match, as str[re]= does in CRuby */
    RESULT rr = korb_re_run(c, slots + 3, slots[1], slots[0], 0, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) {
        korb_re_set_lastmatch(c, KORB_NIL); *found = false;
        if (write) return korb_raise(c, slots, KORB_E_INDEX, 0, "regexp not matched");
        return RESULT_OK(KORB_NIL);
    }
    slots[3] = UNWRAP(korb_re_build_md(c, slots + 3, slots[0], slots[1], &m)); korb_re_set_lastmatch(c, slots[3]);
    int gi = 0;
    if (slots[2] != KORB_NIL) {
        if (SYMBOL_P(slots[2]) || KORB_STRING_P(slots[2])) {
            const char *nm; uint32_t nl;
            if (SYMBOL_P(slots[2])) { nm = korb_sym_name(c->vm, SYM2ID(slots[2])); nl = c->vm->sym_lens[SYM2ID(slots[2])]; } else { nm = korb_str_ptr(VAL2STR(slots[2])); nl = VAL2STR(slots[2])->len; }
            gi = korb_md_name_idx(c, slots[3], nm, nl);
            if (gi < 0) return korb_idx_name_err_k(c, slots, nm, nl, slots[2]);
        } else {
            korb_value gv = slots[2];
            const char *const on = korb_coerce_name(c, gv);
            RESULT cr = korb_coerce_to_int(c, slots + 4, &gv);   /* self/re/group/md stay rooted in slots[0..3] */
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value == KORB_FALSE)
                return korb_raise(c, slots + 4, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)", on, on, korb_coerce_name(c, gv));
            korb_sword_t g = 0; korb_to_index(gv, &g);
            /* a negative capture index counts back from the last group; -n is out
             * of range as soon as n reaches the group count (group 0 included). */
            const int ngroups = m.n_groups + 1;
            if (g < 0 ? -g >= ngroups : g >= ngroups) {
                *found = false;
                if (write) return korb_raise(c, slots + 4, KORB_E_INDEX, 0, "index %ld out of regexp", (long)g);
                return RESULT_OK(KORB_NIL);
            }
            gi = (int)(g < 0 ? g + ngroups : g);
        }
    }
    if (m.starts[gi] < 0) {                            /* the group did not participate in the match */
        *found = false;
        if (write) return korb_raise(c, slots, KORB_E_INDEX, 0, "regexp group %d not matched", gi);
        return RESULT_OK(KORB_NIL);
    }
    *bs = (uint32_t)m.starts[gi]; *be = (uint32_t)m.ends[gi]; *found = true;
    return RESULT_OK(KORB_TRUE);
}
RESULT korb_re_str_aref(CTX *c, korb_value *slots, korb_ref self, korb_value re, korb_value group_or_nil) {
    slots[0] = KORB_REF_GET(self); slots[1] = re; slots[2] = group_or_nil; KORB_RE_MATCH(m);   /* group arg: rooted across the match run */
    CHECK(korb_re_check_subject(c, slots + 3, slots[0]));
    RESULT rr = korb_re_run(c, slots + 3, slots[1], slots[0], 0, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    slots[3] = UNWRAP(korb_re_build_md(c, slots + 3, slots[0], slots[1], &m)); korb_re_set_lastmatch(c, slots[3]);
    int gi = 0;
    if (slots[2] != KORB_UNDEF) {
        if (SYMBOL_P(slots[2]) || KORB_STRING_P(slots[2])) {
            const char *nm; uint32_t nl;
            if (SYMBOL_P(slots[2])) { nm = korb_sym_name(c->vm, SYM2ID(slots[2])); nl = c->vm->sym_lens[SYM2ID(slots[2])]; } else { nm = korb_str_ptr(VAL2STR(slots[2])); nl = VAL2STR(slots[2])->len; }
            gi = korb_md_name_idx(c, slots[3], nm, nl);
            if (gi < 0) return korb_idx_name_err_k(c, slots, nm, nl, slots[2]);
        } else {
            korb_sword_t g = 0;
            if (!korb_to_index(slots[2], &g)) {          /* #to_int coercion; nil/other → TypeError */
                if (slots[2] == KORB_NIL)
                    return korb_raise(c, slots + 4, KORB_E_TYPE, 0, "no implicit conversion from nil to integer");
                korb_value gv = slots[2];
                RESULT cr = korb_coerce_to_int(c, slots + 4, &gv);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(gv, &g))
                    return korb_raise_no_int(c, slots + 4, slots[2]);
            }
            if (g < 0) {                                  /* counts back from the last group; can't reach 0 */
                g += korb_md_ngroups(VAL2MD(slots[3]));
                if (g <= 0) return RESULT_OK(KORB_NIL);
            }
            gi = (int)g;
        }
    }
    return korb_md_group(c, slots + 4, slots[3], gi);
}
RESULT korb_re_str_index(CTX *c, korb_value *slots, korb_ref self, korb_value re, long startc, bool bytes) {
    slots[0] = KORB_REF_GET(self); slots[1] = re;
    CHECK(korb_re_check_subject(c, slots + 2, slots[0]));
    const KorbString *s = VAL2STR(slots[0]);
    const long ncp = bytes ? (long)s->len : korb_re_ncp(c->vm, slots[0]);
    if (startc < 0) startc += ncp;
    if (startc < 0 || startc > ncp) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    size_t startb = bytes ? (size_t)startc : korb_re_startb(c->vm, slots[0], startc);
    KORB_RE_MATCH(m); RESULT rr = korb_re_run(c, slots + 2, slots[1], slots[0], startb, &m);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (rr.value != KORB_TRUE) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    slots[2] = UNWRAP(korb_re_build_md(c, slots + 2, slots[0], slots[1], &m)); korb_re_set_lastmatch(c, slots[2]);
    return RESULT_OK(LONG2FIX(bytes ? m.starts[0] : korb_re_bchar(c->vm, VAL2STR(slots[0]), m.starts[0])));
}
/* `\G` is where the search starts — for a backward search the limit, `stopb` (CRuby).  re itself without one, else a copy
 * whose every \G asserts that byte offset (prelude's __back_g), which a forward scan can run. */
__attribute__((noinline)) RESULT korb_re_back_g(CTX *c, korb_value *slots, korb_value subj, korb_value re, const long stopb) {
    const korb_value sv = VAL2RE(re)->source;
    if (!KORB_STRING_P(sv)) return RESULT_OK(re);
    const KorbString *const src = VAL2STR(sv);
    if (korb_byte_find(korb_str_ptr(src), src->len, "\\G", 2) < 0 &&
        (korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(sv)) ||
         (korb_byte_find(korb_str_ptr(src), src->len, "\\\0G", 3) < 0 && korb_byte_find(korb_str_ptr(src), src->len, "\\\0\0\0G", 5) < 0))) return RESULT_OK(re);
    const long slen = (long)VAL2STR(subj)->len;          /* byterindex may ask past the end: the end */
    slots[0] = subj; slots[1] = re; slots[2] = LONG2FIX(stopb < slen ? stopb : slen);
    if ((VAL2RE(re)->flags & (128u | KORB_RE_FIXENC)) != 128u) CHECK(korb_re_check_enc(c, slots + 3, slots[1], slots[0]));   /* before the copy joins the two texts (an unpinned /n only warns: once, in the search) */
    return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__back_g", 8), 0, 2);
}
/* rindex/byterindex with a Regexp: last match starting at position <= stop
 * (char position for rindex, byte for byterindex). Considers overlapping starts. */
RESULT korb_re_str_rindex(CTX *c, korb_value *slots, korb_ref self, korb_value re, long stop, bool bytes, bool have_stop) {
    slots[0] = KORB_REF_GET(self); slots[1] = re;
    CHECK(korb_re_check_subject(c, slots + 2, slots[0]));
    const KorbString *s0 = VAL2STR(slots[0]); const long slen = (long)s0->len;
    const long ncp = bytes ? slen : korb_re_ncp(c->vm, slots[0]);
    if (!have_stop) stop = ncp;
    if (stop < 0) stop += ncp;
    if (stop < 0) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    const long stopb = bytes ? stop : (stop >= ncp ? slen : (long)korb_re_startb(c->vm, slots[0], stop));
    KORB_RE_MATCH(last_m); bool have = false; long off = 0;
    slots[2] = UNWRAP(korb_re_back_g(c, slots + 3, slots[0], slots[1], stopb));
    while (off <= slen) {
        KORB_RE_MATCH(m); RESULT rr = korb_re_run(c, slots + 3, slots[2], slots[0], (size_t)off, &m);
        if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
        if (rr.value != KORB_TRUE) break;
        if (m.starts[0] > stopb) break;                  /* start past the limit → later ones are too */
        korb_re_match_copy(&last_m, &m); have = true;
        off = m.starts[0] + 1;                            /* allow overlapping starts (progress: starts[0] >= off) */
        if (KORB_STR_ENC(slots[0]) == KORB_ENC_UTF8) {    /* start the next try on a character, not inside one (\X) */
            const KorbString *const sm = VAL2STR(slots[0]);
            const unsigned char *const bp = (const unsigned char *)korb_str_ptr(sm);
            const unsigned char lead = bp[off - 1];
            const long nc = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC2 ? 1 : 0;   /* continuation bytes of that character */
            for (long k = 0; k < nc && off < slen && (bp[off] & 0xC0) == 0x80; k++) off++;
        }
    }
    if (!have) { korb_re_set_lastmatch(c, KORB_NIL); return RESULT_OK(KORB_NIL); }
    slots[2] = UNWRAP(korb_re_build_md(c, slots + 2, slots[0], slots[1], &last_m)); korb_re_set_lastmatch(c, slots[2]);
    return RESULT_OK(LONG2FIX(bytes ? last_m.starts[0] : korb_re_bchar(c->vm, VAL2STR(slots[0]), last_m.starts[0])));
}

/* ---- Regexp class methods ------------------------------------------------ */
/* One ASCII byte of Regexp.escape into out[0..1]; returns the length. */
static uint32_t korb_re_escape_ascii(char *const out, const unsigned char ch) {
    char e = 0;
    switch (ch) {
      case '\n': e = 'n'; break;
      case '\r': e = 'r'; break;
      case '\t': e = 't'; break;
      case '\f': e = 'f'; break;
      case '\v': e = 'v'; break;
      case ' ':  e = ' '; break;
      default:
        if (ch != 0 && strchr("\\.*+?()[]{}|-^$#", ch)) e = (char)ch;   /* `#` too: it would start #{ } */
    }
    if (e) { out[0] = '\\'; out[1] = e; return 2; }
    out[0] = (char)ch; return 1;
}
/* One byte of Regexp.escape (also a String part of Regexp.union). */
static void korb_re_escape_byte(FILE *const ms, const unsigned char ch) {
    char e[2];
    fwrite(e, 1, korb_re_escape_ascii(e, ch), ms);
}
/* Regexp.escape of a UTF-16/32 string: the escapes are characters in that
 * encoding (a lone '\\' byte would split a code unit). */
static void korb_re_escape_wide(FILE *const ms, const unsigned char *const p, const uint32_t n,
                                const uint32_t unit, const bool be) {
    for (uint32_t i = 0; i + unit <= n; i += unit) {
        const uint32_t cu = korb_re_wide_unit_at(p + i, unit, be);
        if (cu >= 0x80) { fwrite(p + i, 1, unit, ms); continue; }
        char e[2]; const uint32_t el = korb_re_escape_ascii(e, (unsigned char)cu);
        for (uint32_t k = 0; k < el; k++) {
            char w[4] = {0};
            w[be ? unit - 1 : 0] = e[k];
            fwrite(w, 1, unit, ms);
        }
    }
    if (n % unit) fwrite(p + n - n % unit, 1, n % unit, ms);
}
static RESULT korb_m_re_escape(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; korb_value v = KORB_SLICE_GET(a, 0);
    if (SYMBOL_P(v)) {
        const uint32_t id = SYM2ID(v);
        slots[0] = UNWRAP(korb_str_new(c, slots, korb_sym_name(c->vm, id), c->vm->sym_lens[id]));
        KORB_STR_ENC_SET(slots[0], c->vm->sym_encs[id]);
    }
    else if (KORB_STRING_P(v)) slots[0] = v;
    else if (KORB_OBJECT_P(v) && korb_responds_to_coerce_p(c, slots, &v, korb_intern_lit(c->vm, "to_str", 6))) {   /* parslet's Slice */
        slots[0] = v;
        slots[0] = UNWRAP(korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL));
        if (!KORB_STRING_P(slots[0]))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into String (%s#to_str gives %s)",
                              korb_coerce_name(c, KORB_SLICE_GET(a, 0)), korb_coerce_name(c, KORB_SLICE_GET(a, 0)), korb_coerce_name(c, slots[0]));
    }
    else return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, v));
    const KorbString *s = VAL2STR(slots[0]);
    char *buf = NULL; size_t z = 0; FILE *ms = open_memstream(&buf, &z);
    bool wbe = false;
    const uint32_t wunit = korb_re_enc_unit(c->vm, KORB_STR_ENC(slots[0]), &wbe);
    if (UNLIKELY(wunit)) korb_re_escape_wide(ms, (const unsigned char *)korb_str_ptr(s), s->len, wunit, wbe);
    else for (uint32_t i = 0; i < s->len; i++) korb_re_escape_byte(ms, (unsigned char)korb_str_ptr(s)[i]);
    fclose(ms);
    /* The escape keeps the source's encoding, except that an all-ASCII input
     * yields US-ASCII whatever it was tagged with (CRuby). */
    const uint32_t senc = korb_str_ascii_only_p(c->vm, slots[0])
                        ? KORB_ENC_USASCII : KORB_STR_ENC(slots[0]);
    RESULT r = korb_str_new(c, slots + 1, buf ? buf : "", (uint32_t)z); free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, senc);
    return r;
}
/* Regexp.new of a UTF-16/32 source: it is matched as UTF-8, so validate that
 * form.  1 ok, 0 engine rejects, -1 malformed, 2 not UTF-16/32 (caller validates). */
static __attribute__((noinline)) int korb_re_valid_wide(const struct korb_vm *const vm, const korb_nogc_re_valid vf,
                                                        const korb_value src, const uint32_t flags, const char **const restrict why) {
    bool be = false;
    const uint32_t enc = KORB_STR_ENC(src);
    const uint32_t unit = korb_re_enc_unit(vm, enc, &be);
    const KorbString *const ps = VAL2STR(src);
    korb_re_wide_buf pw;
    if (unit == 0) {
        /* EUC-JP / Shift_JIS ...: matched as UTF-8 too (korb_re_exec_wide), so validate that form, not the raw bytes
         * (EUC-JP's "\xA3\xE1" read as UTF-8 swallowed the ")" after it) */
        struct korb_tc st;
        if (!korb_enc_ascii_compat_idx(vm, enc) || korb_str_bytes_ascii(src) ||
            (KORB_ENC_SB(vm, enc) ? !korb_re_sb_table(vm, enc, &st) : korb_enc_mb_of(vm, enc) == 0)) return 2;
        if (!korb_re_mb_decode(vm, enc, (const unsigned char *)korb_str_ptr(ps), ps->len, false, &pw)) return -1;
        if (!korb_re_mb_hex_escapes(vm, enc, &pw)) { free(pw.u8); return -1; }
        const bool ok = vf.fn(pw.u8, pw.len, flags);
        free(pw.u8);
        return ok ? 1 : 0;
    }
    if (!korb_re_wide_decode((const unsigned char *)korb_str_ptr(ps), ps->len, unit, be, false, &pw)) return -1;
    const int xr = korb_re_wide_xbrace(&pw, (flags & 8u) != 0, unit, why);   /* -2: *why is the error (Onigmo's wording) */
    if (xr != 1) { free(pw.u8); return xr == 0 ? -2 : -1; }
    const bool ok = vf.fn(pw.u8, pw.len, flags);
    free(pw.u8);
    return ok ? 1 : 0;
}
/* An interpolated literal's pattern is checked when it is built, as Regexp.new does (`/#{"("}/`
 * raises RegexpError there, not at the first match).  `src` must be rooted by the caller. */
/* The flags a pattern is validated with: a single-byte pattern with a non-ASCII byte is parsed byte-wise (see
 * korb_re_pat_bytewise_p); a US-ASCII / BINARY one with \p{..} too, so only the ASCII property names exist there (CRuby). */
static unsigned korb_re_vflags(const struct korb_vm *const vm, const korb_value src, const unsigned flags) {
    const uint32_t se = KORB_STR_ENC(src);
    if ((se == KORB_ENC_BINARY || (se >= KORB_ENC_OTHER_MIN && KORB_ENC_SB(vm, se))) && !korb_str_bytes_ascii(src)) return flags | 128u;
    if ((se == KORB_ENC_BINARY || se == KORB_ENC_USASCII) && !(flags & (64u | 256u | 512u))) {   /* an explicit /e /s /u keeps its own parse */
        const KorbString *const ps = VAL2STR(src);
        const char *const b = korb_str_ptr(ps);
        bool prop = false, uesc = false;
        for (uint32_t i = 0; i + 2 < ps->len; i++) {
            if (b[i] != '\\') continue;
            if ((b[i + 1] == 'p' || b[i + 1] == 'P') && b[i + 2] == '{') prop = true;
            else if (b[i + 1] == 'u') uesc = true;   /* \u makes the regexp UTF-8: not byte-wise */
            i++;
        }
        if (prop && !uesc) return flags | 128u;
    }
    return flags;
}
RESULT korb_re_validate_pub(CTX *c, korb_value *slots, korb_value src, uint32_t flags) {
    (void)korb_re_load(c->vm);
    const korb_nogc_re_valid vf = c->vm->re_valid_fn;
    if (!vf.fn || !KORB_STRING_P(src)) return RESULT_OK(KORB_NIL);
    const KorbString *const ps = VAL2STR(src);
    const char *xwhy = NULL;
    const int wv = UNLIKELY(KORB_STR_ENC(src) >= KORB_ENC_OTHER_MIN) ? korb_re_valid_wide(c->vm, vf, src, flags, &xwhy) : 2;
    const unsigned vflags = korb_re_vflags(c->vm, src, flags);
    if (UNLIKELY(wv == -2)) return korb_re_raise_desc(c, slots, xwhy, src, flags);
    if (UNLIKELY(wv < 0)) return korb_re_raise_mb_wide(c, slots, src, flags);
    if (wv == 0 || (wv == 2 && !vf.fn(korb_str_ptr(ps), ps->len, vflags))) {
        const char *const m = korb_re_error(c->vm);
        return korb_re_raise_desc(c, slots, m ? m : "invalid regular expression", src, flags);
    }
    return RESULT_OK(KORB_NIL);
}
/* Regexp.new's timeout: a positive Float, else ArgumentError / TypeError (rb_reg_initialize's NUM2DBL) */
static RESULT korb_re_timeout_float(CTX *c, korb_value *slots, const korb_value tv) {
    slots[0] = tv;
    RESULT fr;
    if (KORB_FLOAT_P(tv)) fr = RESULT_OK(tv);
    else if (KORB_INTEGER_P(tv) || KORB_RATIONAL_P(tv)) fr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_f", 4), 0, 0, NULL, NULL, NULL);
    else if (KORB_STRING_P(tv)) {
        char cn[192];
        korb_class_qname_into(c, korb_class_obj_of(c, tv), cn, sizeof cn);
        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Float", cn);
    } else if (!AROH_IS_GC_OBJECT(tv))
        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Float", korb_coerce_name(c, tv));
    else {                                               /* rb_convert_type(#to_f) is Kernel#Float's rule for the rest */
        slots[1] = korb_builtin_class_obj(c->vm, KORB_C_REGEXP); slots[2] = slots[0];   /* any receiver that has Kernel */
        fr = korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "Float", 5), 0, 1, NULL, NULL, NULL);
    }
    if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
    if (!KORB_FLOAT_P(fr.value) || isnan(korb_float_val(fr.value)) || korb_float_val(fr.value) <= 0) {
        const RESULT sr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);   /* the value as given */
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "invalid timeout: %.*s",
                          KORB_STRING_P(sr.value) ? (int)VAL2STR(sr.value)->len : 0, KORB_STRING_P(sr.value) ? korb_str_ptr(VAL2STR(sr.value)) : "");
    }
    const double nd = korb_timeout_norm(korb_float_val(fr.value));
    return nd == 0.0 ? RESULT_OK(KORB_NIL) : korb_float_new(c, slots + 1, nd);
}
/* Onigmo's onig_vsnprintf_with_pattern: "<msg>: /<pat>/", the pattern only when 4 bytes per byte fit in WARN_BUFSIZE 256 */
static size_t korb_re_warn_text(char *const restrict out, const size_t cap, const char *const restrict msg,
                                const char *const restrict pat, const uint32_t len, const bool wide)
{
    size_t n = (size_t)snprintf(out, cap, "%s", msg);
    if (n >= cap) return cap - 1;
    if (n + (size_t)len * 4 + 4 >= 256 || n + (size_t)len * 4 + 8 >= cap) return n;
    char *s = out + n;
    s += sprintf(s, ": /");
    for (uint32_t i = 0; i < len;) {
        const unsigned char ch = (unsigned char)pat[i];
        if (wide) { s += sprintf(s, "\\x%02x", ch); i++; }
        else if (ch >= 0xC2 && ch < 0xF8) {
            uint32_t l = ch < 0xE0 ? 2 : ch < 0xF0 ? 3 : 4;
            if (i + l > len) l = len - i;
            memcpy(s, pat + i, l); s += l; i += l;
        }
        else if (ch == '\\') { *s++ = '\\'; i++; if (i < len) *s++ = pat[i++]; }
        else if (ch == '/') { *s++ = '\\'; *s++ = '/'; i++; }
        else if ((ch < 0x20 && !(ch >= 9 && ch <= 13)) || ch >= 0x7F) { s += sprintf(s, "\\x%02x", ch); i++; }
        else { *s++ = (char)ch; i++; }
    }
    *s++ = '/'; *s = 0;
    return (size_t)(s - out);
}
/* The compile warnings (one per line of `w`) of the pattern korb_m_re_new just validated, as rb_warn calls at the caller */
static RESULT korb_re_emit_warnings(CTX *c, korb_value *slots, const korb_value *link, const korb_value src)
{
    const char *const w0 = korb_re_literal_warning(c);
    if (LIKELY(w0 == NULL)) return RESULT_OK(KORB_NIL);
    char *const wcopy = strdup(w0);                         /* the engine's buffer is clobbered by the warn hook's own regexps */
    if (wcopy == NULL) return RESULT_OK(KORB_NIL);
    const KorbString *const ps = VAL2STR(src);
    char *const pcopy = malloc(ps->len ? ps->len : 1);
    if (pcopy == NULL) { free(wcopy); return RESULT_OK(KORB_NIL); }
    memcpy(pcopy, korb_str_ptr(ps), ps->len);
    bool be = false;
    const bool wide = korb_re_enc_unit(c->vm, KORB_STR_ENC(src), &be) != 0;
    const uint32_t plen = ps->len;
    RESULT r = RESULT_OK(KORB_NIL);
    char *save = NULL;
    for (const char *m = strtok_r(wcopy, "\n", &save); m != NULL && r.state == KORB_NORMAL; m = strtok_r(NULL, "\n", &save)) {
        char buf[600];
        korb_re_warn_text(buf, sizeof buf, m, pcopy, plen, wide);
        r = korb_warn_caller_text_r(c, slots, link, buf);
    }
    free(wcopy); free(pcopy);
    return r;
}
static RESULT korb_m_re_new(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_CLASS_P(KORB_REF_GET(self)) && VAL2CLASS(KORB_REF_GET(self))->is_singleton))   /* a metaclass has no instances */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't create instance of singleton class");
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0)) return korb_raise_argc(c, slots, 0, 1, 2);
    if (UNLIKELY(KORB_SLICE_LEN(a) > 2)) {   /* arity before the source is converted; a trailing timeout: hash is not positional */
        const uint32_t np = KORB_SLICE_LEN(a) - (korb_kwargs_hash_p(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1)) ? 1u : 0u);
        if (np > 2) return korb_raise_argc(c, slots, np, 1, 2);
    }
    if (UNLIKELY(korb_sub_overrides_init_p(c, KORB_REF_GET(self),
                                           korb_builtin_class_obj(c->vm, KORB_C_REGEXP)))) {
        /* Regexp subclass with its own #initialize: give it an uninitialized
         * payload and let `super` (the prelude's #initialize → #__init_pattern)
         * fill in the source and flags, as CRuby's allocate + #initialize does. */
        slots[0] = KORB_REF_GET(self);                    /* root the subclass */
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, "", 0));
        slots[1] = UNWRAP(korb_re_alloc(c, slots + 2, slots[1], KORB_RE_UNINIT));
        ((AroObjectHeader *)(uintptr_t)slots[1])->flags &= ~(uint32_t)KORB_FL_FROZEN;   /* only a plain Regexp is frozen (CRuby re.c) */
        korb_klass_override_set(c, slots[1], slots[0]);    /* both rooted; set does not GC */
        return korb_sub_new_init(c, slots + 2, KORB_REF_AT(&slots[1]), a, NULL, NULL, NULL);
    }
    korb_value src = KORB_SLICE_GET(a, 0); uint32_t flags = 0;
    bool from_regexp = false;
    if (KORB_REGEXP_P(src)) {
        if (UNLIKELY(VAL2RE(src)->flags & KORB_RE_UNINIT)) return korb_raise(c, slots, KORB_E_TYPE, 0, "uninitialized Regexp");
        slots[0] = VAL2RE(src)->source; flags = VAL2RE(src)->flags; from_regexp = true;
    }
    else if (KORB_STRING_P(src)) slots[0] = src;
    else {                                                /* #to_str coercion, else TypeError */
        slots[0] = src;
        if (korb_responds_to(c, src, korb_intern_lit(c->vm, "to_str", 6))) {
            RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (UNLIKELY(!KORB_STRING_P(r.value) && r.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");
            if (!KORB_STRING_P(r.value)) {   /* CRuby names the method that misbehaved, not the conversion */
                const char *const cn = korb_coerce_name(c, slots[0]);
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into String (%s#to_str gives %s)",
                                  cn, cn, korb_coerce_name(c, r.value));
            }
            slots[0] = r.value;
        } else return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, src));
    }
    /* timeout: arrives as a trailing kwargs Hash, after the positionals (with a Regexp source too) */
    uint32_t npos = KORB_SLICE_LEN(a), kw_at = 0;
    int32_t timeout_ti = -1;                                   /* timeout:'s pair in a[kw_at] */
    if (npos >= 2) {
        const korb_value kv = KORB_SLICE_GET(a, npos - 1);
        if (KORB_HASH_P(kv) && (((const AroObjectHeader *)(uintptr_t)kv)->flags & KORB_FL_KWARGS)) {
            kw_at = --npos;
            const KorbHash *const oh = VAL2HASH(kv);
            for (uint32_t k = 0; k < oh->len; k++) {
                const korb_value key = korb_hash_pairs(oh)[2 * k];
                if (SYMBOL_P(key) && SYM2ID(key) == korb_intern_lit(c->vm, "timeout", 7)) continue;
                slots[1] = key;
                return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "unknown keyword: %s",
                                  SYMBOL_P(key) ? KORB_INSPECT_TMP(c, key) : "?");
            }
            timeout_ti = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "timeout", 7)));
        }
    }
    if (UNLIKELY(npos > 2)) return korb_raise_argc(c, slots, npos, 1, 2);   /* the 3rd (encoding) argument is gone in 3.3+ */
    /* A Regexp first argument carries its own options; a 2nd positional is ignored (with a warning, as in CRuby). */
    if (from_regexp && npos >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL)
        CHECK(korb_warn_caller_r(c, slots + 1, a.p + KORB_FLINK_OFF, "flags ignored"));
    if (!from_regexp && npos >= 2) {
        korb_value opt = KORB_SLICE_GET(a, 1);
        if (opt == KORB_NIL || opt == KORB_FALSE) {}
        else if (opt == KORB_TRUE) flags |= 4u;           /* the documented boolean form: no warning */
        else if (FIXNUM_P(opt)) {
            int o; CHECK(korb_num2int(c, slots + 1, opt, &o));   /* FIX2INT */
            if (o & 1)  flags |= 4u;
            if (o & 2)  flags |= 8u;
            if (o & 4)  flags |= 16u;
            if (o & 16) flags |= KORB_RE_FIXENC;
            if (o & 32) flags |= 128u;
        }
        else if (KORB_STRING_P(opt)) {                    /* a String of flag chars: i/m/x */
            const KorbString *fs = VAL2STR(opt);
            for (uint32_t k = 0; k < fs->len; k++) {
                switch (korb_str_ptr(fs)[k]) {
                  case 'i': flags |= 4u;  break;          /* IGNORECASE */
                  case 'm': flags |= 16u; break;          /* MULTILINE */
                  case 'x': flags |= 8u;  break;          /* EXTENDED */
                  default:                            /* CRuby names the whole option string, not the offending char */
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown regexp option: %.*s", (int)fs->len, korb_str_ptr(fs));
                }
            }
        }
        else {
            flags |= 4u;                                  /* any other truthy value → IGNORECASE, with CRuby's warning */
            slots[1] = opt;                               /* CRuby names the value itself (its #inspect) */
            char *ib = NULL; size_t iz = 0;
            FILE *const ims = open_memstream(&ib, &iz);
            if (ims) { korb_fprint_inspect_s(c, slots + 2, ims, slots[1]); fclose(ims); }
            CHECK(korb_warn_caller_r(c, slots + 2, a.p + KORB_FLINK_OFF, "expected true or false as ignorecase: %s", ib ? ib : ""));
            free(ib);
        }
    }
    if (KORB_STR_ENC(slots[0]) >= KORB_ENC_OTHER_MIN && !(flags & (64u | 128u | 256u | 512u))) {   /* a \p property pins EUC-JP etc. to itself */
        const KorbString *const ps = VAL2STR(slots[0]);
        const char *const pp = korb_str_ptr(ps);
        for (uint32_t i = 0; i + 1 < ps->len; i++)
            if (pp[i] == '\\') { if (pp[i + 1] == 'p' || pp[i + 1] == 'P') { flags |= KORB_RE_FIXENC; break; } i++; }
    }
    if (UNLIKELY(flags & 128u) && korb_re_has_u80(korb_str_ptr(VAL2STR(slots[0])), VAL2STR(slots[0])->len))   /* /n: no non-ASCII \u (CRuby) */
        return korb_re_raise_desc(c, slots, "incompatible character encoding", slots[0], flags);
    if (UNLIKELY(flags & 128u) && KORB_STR_ENC(slots[0]) != KORB_ENC_BINARY && !korb_str_bytes_ascii(slots[0]))   /* /n over a raw non-ASCII source (CRuby) */
        return korb_re_raise_desc(c, slots, "/.../n has a non escaped non ASCII character in non ASCII-8BIT script", slots[0], flags);
    if (!(flags & (64u | 128u | 256u | 512u))) {          /* rb_reg_preprocess: bad escapes, and what pins the encoding */
        const KorbString *const ps = VAL2STR(slots[0]);
        uint32_t fixed;
        char whybuf[160];
        const char *const why = korb_re_preprocess_check_ex(c->vm, korb_str_ptr(ps), ps->len, KORB_STR_ENC(slots[0]), (flags & 8u) != 0, &fixed, whybuf, sizeof whybuf);
        if (UNLIKELY(why != NULL)) return korb_re_raise_desc(c, slots, why, slots[0], flags);
        if (fixed != UINT32_MAX && korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(slots[0]))) flags |= KORB_RE_FIXENC;
        if (fixed == KORB_ENC_UTF8 && KORB_STR_ENC(slots[0]) != KORB_ENC_UTF8 && korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(slots[0]))) {   /* \u in an EUC-JP etc. source makes it UTF-8 */
            const RESULT ur = korb_str_dup_pub(c, slots + 1, &slots[0]);
            if (UNLIKELY(ur.state != KORB_NORMAL)) return ur;
            slots[0] = ur.value;
            KORB_STR_ENC_SET(slots[0], KORB_ENC_UTF8);
        }
    }
    const uint32_t src_enc = KORB_STR_ENC(slots[0]);   /* the error message keeps this, not the US-ASCII retag below */
    /* CRuby tags a 7-bit ASCII pattern US-ASCII, and #source reports that — so
     * the pattern String cannot be shared with the caller's. */
    if (!(flags & (64u | 128u | 256u | 512u | KORB_RE_FIXENC)) &&   /* /n /u /e /s pin their own */
        korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(slots[0])) &&
        korb_str_bytes_ascii(slots[0]) && KORB_STR_ENC(slots[0]) != KORB_ENC_USASCII) {
        const RESULT dr = korb_str_dup_pub(c, slots + 1, &slots[0]);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
        slots[0] = dr.value;
        KORB_STR_ENC_SET(slots[0], KORB_ENC_USASCII);
    }
    (void)korb_re_load(c->vm);
    const korb_nogc_re_valid vf0 = c->vm->re_valid_fn;
    const korb_nogc_re_valid vf = vf0;
    if (vf.fn) {
        const KorbString *ps = VAL2STR(slots[0]);
        const char *xwhy = NULL;
        const int wv = UNLIKELY(KORB_STR_ENC(slots[0]) >= KORB_ENC_OTHER_MIN) ? korb_re_valid_wide(c->vm, vf, slots[0], flags, &xwhy) : 2;
        const unsigned vflags = korb_re_vflags(c->vm, slots[0], flags);   /* see korb_re_pat_bytewise_p */
        if (UNLIKELY(wv == -2)) return korb_re_raise_desc_enc(c, slots, xwhy, slots[0], flags, src_enc);
        if (UNLIKELY(wv < 0)) return korb_re_raise_mb_wide(c, slots, slots[0], flags);
        if (wv == 0 || (wv == 2 && !vf.fn(korb_str_ptr(ps), ps->len, vflags))) {
            /* the engine's own reason, quoted like CRuby ("<why>: /<pattern>/") */
            const char *const m = korb_re_error(c->vm);
            return korb_re_raise_desc_enc(c, slots, m ? m : "invalid regular expression", slots[0], flags, src_enc);
        }
        if (wv == 2 && !from_regexp) CHECK(korb_re_emit_warnings(c, slots + 1, a.p + KORB_FLINK_OFF, slots[0]));
    }
    slots[1] = KORB_NIL;                                  /* the timeout as a Float (CRuby's NUM2DBL), rooted across the alloc */
    if (timeout_ti >= 0) {
        const korb_value tv = korb_hash_pairs(VAL2HASH(KORB_SLICE_GET(a, kw_at)))[2 * timeout_ti + 1];
        if (tv != KORB_NIL) {
            const RESULT tr = korb_re_timeout_float(c, slots + 1, tv);
            if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
            slots[1] = tr.value;
        }
    }
    const RESULT rr = korb_re_alloc(c, slots + 2, slots[0], flags);
    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
    if (slots[1] != KORB_NIL) ARO_STORE(c, (KorbRegexp *)(uintptr_t)rr.value, &VAL2RE(rr.value)->timeout, slots[1]);
    /* Regexp subclass: tag the instance with the receiver class (the same
     * side-table route Range/String/Array subclasses take). */
    if (KORB_CLASS_P(KORB_REF_GET(self)) &&
        KORB_REF_GET(self) != korb_builtin_class_obj(c->vm, KORB_C_REGEXP)) {
        slots[1] = rr.value;
        slots[2] = KORB_REF_GET(self);
        ((AroObjectHeader *)(uintptr_t)slots[1])->flags &= ~(uint32_t)KORB_FL_FROZEN;   /* only a plain Regexp is frozen (CRuby re.c) */
        korb_klass_override_set(c, slots[1], slots[2]);   /* both rooted; set does not GC */
        return RESULT_OK(slots[1]);
    }
    return rr;
}
/* Fill the payload `new` allocated for a Regexp subclass (KORB_RE_UNINIT).  A
 * Regexp's whole state is source + flags, so a throwaway built by the normal
 * constructor supplies both; an already-built Regexp is CRuby's TypeError.
 * Reached only as `super` from a subclass's #initialize (see the prelude). */
static RESULT korb_m_re_init_pattern(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(!KORB_REGEXP_P(KORB_REF_GET(self)) ||
                 !(VAL2RE(KORB_REF_GET(self))->flags & KORB_RE_UNINIT)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "already initialized regexp");
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise_argc(c, slots, 0, 1, 2);                  /* an over-long list is korb_m_re_new's to refuse */
    slots[0] = korb_builtin_class_obj(c->vm, KORB_C_REGEXP);   /* the throwaway is a plain Regexp */
    const RESULT dr = korb_m_re_new(c, slots + 1, KORB_REF_AT(&slots[0]), a);
    if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
    slots[1] = dr.value;
    KorbRegexp *const me = VAL2RE(KORB_REF_GET(self));        /* re-read: korb_m_re_new allocates */
    const KorbRegexp *const built = VAL2RE(slots[1]);
    me->flags = built->flags;                                  /* clears KORB_RE_UNINIT */
    me->ci    = built->ci;
    me->to_s  = KORB_NIL;
    ARO_STORE(c, me, (korb_value *)(uintptr_t)&me->source, built->source);
    if (!(me->head.flags & KORB_FL_HAS_KLASS)) me->head.flags |= KORB_FL_FROZEN;   /* a plain Regexp (Regexp.allocate) freezes (CRuby) */
    return RESULT_OK(KORB_REF_GET(self));
}

/* the name of a header encoding index, for the union's error message */
static const char *korb_enc_idx_name(const struct korb_vm *vm, uint32_t idx) {
    if (idx == KORB_ENC_UTF8) return "UTF-8";
    if (idx == KORB_ENC_USASCII) return "US-ASCII";
    if (idx == KORB_ENC_BINARY) return "ASCII-8BIT";
    return (idx < KORB_STR_ENC_MAX && vm->str_enc_names[idx]) ? korb_sym_name(vm, vm->str_enc_names[idx]) : "unknown";
}
/* the UTF-16/32, UTF-7 and stateful families are not ASCII-compatible */
static bool korb_re_enc_ascii_compat(const struct korb_vm *vm, uint32_t idx) {
    if (idx < KORB_ENC_OTHER_MIN || idx >= KORB_STR_ENC_MAX || vm->str_enc_names[idx] == 0) return true;
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[idx]);
    return !(strncasecmp(nm, "UTF-16", 6) == 0 || strncasecmp(nm, "UTF-32", 6) == 0 ||
             strcasecmp(nm, "UTF-7") == 0 || strncasecmp(nm, "ISO-2022", 8) == 0 ||
             strncasecmp(nm, "CP502", 5) == 0);
}
/* a Regexp part's encoding index, via its own #encoding (the prelude knows the
 * /n /u /e /s rules).  false when it cannot be determined. */
static bool korb_re_part_enc(CTX *c, korb_value *slots, korb_ref reref, uint32_t *idx, bool *fixed) {
    /* the Regexp is read from the caller's scanned slot each time: the dispatches
     * below allocate, and a raw korb_value would go stale under the moving GC */
    slots[0] = KORB_REF_GET(reref);
    const RESULT er = korb_send(c, slots + 1, korb_intern_lit(c->vm, "encoding", 8), 0, 0);
    if (er.state != KORB_NORMAL || er.value == KORB_NIL) return false;
    slots[0] = er.value;
    const RESULT nr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "name", 4), 0, 0);
    if (nr.state != KORB_NORMAL || !KORB_STRING_P(nr.value)) return false;
    slots[0] = nr.value;
    char nb[64];                                   /* the registry takes a NUL-terminated name */
    const KorbString *const ns = VAL2STR(slots[0]);
    uint32_t n = ns->len < sizeof nb - 1 ? ns->len : (uint32_t)(sizeof nb - 1);
    memcpy(nb, korb_str_ptr(ns), n); nb[n] = '\0';
    *idx = korb_enc_index_for_name(c->vm, nb);
    slots[0] = KORB_REF_GET(reref);
    const RESULT fr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "fixed_encoding?", 15), 0, 0);
    *fixed = (fr.state == KORB_NORMAL) && KORB_TRUTHY(fr.value);
    return true;
}
static RESULT korb_m_re_union(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    slots[0] = KORB_NIL;
    slots[3] = KORB_NIL;                                 /* the Array form's element list (parked) */
    slots[4] = KORB_NIL;                                 /* the part being appended (parked: we dispatch) */
    char *buf = NULL; size_t z = 0; FILE *ms = open_memstream(&buf, &z);
    uint32_t n = KORB_SLICE_LEN(a);
    if (n == 1 && KORB_ARRAY_P(KORB_SLICE_GET(a, 0))) { slots[3] = KORB_SLICE_GET(a, 0); n = VAL2ARY(slots[3])->len; }
    #define KORB_UNION_ITEM(i) (slots[3] != KORB_NIL ? korb_ary_ptr(VAL2ARY(slots[3]))[(i)] : KORB_SLICE_GET(a, (i)))
    if (n == 0) fputs("(?!)", ms);
    if (n == 1) {                                       /* a single Regexp argument IS the union (CRuby) */
        slots[4] = KORB_UNION_ITEM(0);
        if (KORB_REGEXP_P(slots[4])) { fclose(ms); free(buf); return RESULT_OK(slots[4]); }
        if (!KORB_STRING_P(slots[4]) && korb_responds_to(c, slots[4], korb_intern_lit(c->vm, "to_regexp", 9))) {
            const RESULT rr = korb_send(c, slots + 5, korb_intern_lit(c->vm, "to_regexp", 9), 0, 0);
            if (UNLIKELY(rr.state != KORB_NORMAL)) { fclose(ms); free(buf); return rr; }
            if (KORB_REGEXP_P(rr.value)) { fclose(ms); free(buf); return RESULT_OK(rr.value); }
        }
    }
    /* rb_reg_s_union's three buckets: an ASCII-incompatible part, an
     * ASCII-compatible part that pins its encoding, and plain ASCII-only parts. */
    uint32_t incompat = UINT32_MAX, cfixed = UINT32_MAX;
    bool asciionly = false, broken = false;
    #define KORB_UNION_FAIL(...) do { fclose(ms); free(buf); \
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, __VA_ARGS__); } while (0)
    for (uint32_t i = 0; i < n; i++) {
        slots[4] = KORB_UNION_ITEM(i);
        if (i) fputc('|', ms);
        uint32_t e = UINT32_MAX; bool part_fixed = false, part_asciionly = false;
        if (!KORB_REGEXP_P(slots[4]) && !KORB_STRING_P(slots[4]) && !(SYMBOL_P(slots[4]) && n == 1) &&
            korb_responds_to(c, slots[4], korb_intern_lit(c->vm, "to_regexp", 9))) {
            const RESULT rr = korb_send(c, slots + 5, korb_intern_lit(c->vm, "to_regexp", 9), 0, 0);   /* rb_check_regexp_type */
            if (UNLIKELY(rr.state != KORB_NORMAL)) { fclose(ms); free(buf); return rr; }
            if (UNLIKELY(!KORB_REGEXP_P(rr.value))) {
                fclose(ms); free(buf);
                if (rr.value == KORB_NIL)
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Regexp", korb_coerce_name(c, slots[4]));
                char on[192], gn[192];
                korb_class_qname_into(c, korb_class_obj_of(c, slots[4]), on, sizeof on);
                korb_class_qname_into(c, korb_class_obj_of(c, rr.value), gn, sizeof gn);
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Regexp (%s#to_regexp gives %s)", on, on, gn);
            }
            slots[4] = rr.value;
        }
        if (KORB_REGEXP_P(slots[4])) {
            if (!korb_re_part_enc(c, slots + 5, KORB_REF_AT(&slots[4]), &e, &part_fixed)) e = KORB_ENC_USASCII;
            korb_re_write_to_s(c->vm, ms, slots[4], false);     /* after the dispatches: slots[4] is re-read */
            part_asciionly = !part_fixed;
        } else if (KORB_STRING_P(slots[4]) || (SYMBOL_P(slots[4]) && n == 1) ||
                   (!SYMBOL_P(slots[4]) && korb_responds_to(c, slots[4], korb_intern_lit(c->vm, "to_str", 6)))) {
            if (SYMBOL_P(slots[4])) {                    /* a lone Symbol unions as its name (CRuby); among several parts it is a TypeError */
                const char *const sn = korb_sym_name(c->vm, SYM2ID(slots[4]));
                const RESULT sr = korb_str_new(c, slots + 5, sn, (uint32_t)strlen(sn));
                if (UNLIKELY(sr.state != KORB_NORMAL)) { fclose(ms); free(buf); return sr; }
                slots[4] = sr.value;
            } else if (!KORB_STRING_P(slots[4])) {       /* #to_str coercion (CRuby's StringValue) */
                const RESULT sr = korb_send(c, slots + 5, korb_intern_lit(c->vm, "to_str", 6), 0, 0);
                if (UNLIKELY(sr.state != KORB_NORMAL)) { fclose(ms); free(buf); return sr; }
                if (UNLIKELY(!KORB_STRING_P(sr.value))) {
                    fclose(ms); free(buf);
                    return korb_raise_conv_mismatch(c, slots + 5, slots[4], sr.value, "String", "to_str");
                }
                slots[4] = sr.value;
            }
            const KorbString *const s2 = VAL2STR(slots[4]);   /* no dispatch below: the borrow is safe */
            if (!korb_str_enc_valid(c->vm, s2, KORB_STR_ENC(slots[4]))) broken = true;
            else if (KORB_STR_ENC(slots[4]) == KORB_ENC_USASCII)   /* not a valid US-ASCII String: byte >= 0x80 */
                for (uint32_t j = 0; j < s2->len; j++) if ((unsigned char)korb_str_ptr(s2)[j] >= 0x80) broken = true;
            bool nonascii = false, pbe = false;
            korb_re_wide_buf pw;
            if (UNLIKELY(korb_re_enc_unit(c->vm, KORB_STR_ENC(slots[4]), &pbe)) &&   /* escaped as UTF-8, re-encoded below */
                korb_re_wide_decode((const unsigned char *)korb_str_ptr(s2), s2->len,
                                    korb_re_enc_unit(c->vm, KORB_STR_ENC(slots[4]), &pbe), pbe, false, &pw)) {
                for (uint32_t j = 0; j < pw.len; j++) {
                    const unsigned char ch = (unsigned char)pw.u8[j];
                    if (ch >= 0x80) fputc(ch, ms); else korb_re_escape_byte(ms, ch);
                }
                free(pw.u8);
            } else
            for (uint32_t j = 0; j < s2->len; j++) {
                const unsigned char ch = (unsigned char)korb_str_ptr(s2)[j];
                if (ch >= 0x80) nonascii = true;
                korb_re_escape_byte(ms, ch);
            }
            e = KORB_STR_ENC(slots[4]);
            part_fixed = nonascii;                       /* a non-ASCII String pins its encoding */
            part_asciionly = !nonascii;
        } else {
            fclose(ms); free(buf);
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String",
                              korb_coerce_name(c, slots[4]));
        }
        if (!korb_re_enc_ascii_compat(c->vm, e)) {
            if (incompat == UINT32_MAX) incompat = e;
            else if (incompat != e)
                KORB_UNION_FAIL("incompatible encodings: %s and %s",
                                korb_enc_idx_name(c->vm, incompat), korb_enc_idx_name(c->vm, e));
        } else if (part_fixed) {
            if (cfixed == UINT32_MAX) cfixed = e;
            else if (cfixed != e)
                KORB_UNION_FAIL("incompatible encodings: %s and %s",
                                korb_enc_idx_name(c->vm, cfixed), korb_enc_idx_name(c->vm, e));
        } else if (part_asciionly) asciionly = true;
        if (incompat != UINT32_MAX) {
            if (asciionly) KORB_UNION_FAIL("ASCII incompatible encoding: %s", korb_enc_idx_name(c->vm, incompat));
            if (cfixed != UINT32_MAX)
                KORB_UNION_FAIL("incompatible encodings: %s and %s",
                                korb_enc_idx_name(c->vm, incompat), korb_enc_idx_name(c->vm, cfixed));
        }
    }
    #undef KORB_UNION_FAIL
    #undef KORB_UNION_ITEM
    fclose(ms);
    if (UNLIKELY(broken)) {              /* the quoted source holds a broken character: CRuby's Regexp refuses it */
        char mb[200]; size_t mz = 0;
        for (size_t i = 0; i < z && mz + 5 < sizeof mb; i++) {
            const unsigned char ch = (unsigned char)buf[i];
            if (ch >= 0x20 && ch < 0x7F) mb[mz++] = (char)ch;
            else mz += (size_t)snprintf(mb + mz, sizeof mb - mz, "\\x%02X", ch);
        }
        mb[mz] = '\0';
        free(buf);
        return korb_raise(c, slots, KORB_E_REGEXP, 0, "invalid multibyte character: /%s/", mb);
    }
    const uint32_t renc = (incompat != UINT32_MAX) ? incompat : cfixed;
    bool wbe = false;
    const uint32_t wunit = renc != UINT32_MAX ? korb_re_enc_unit(c->vm, renc, &wbe) : 0;
    if (UNLIKELY(wunit)) {                               /* the parts were written as UTF-8 */
        char *wbuf = NULL; size_t wz = 0; FILE *const ws = open_memstream(&wbuf, &wz);
        korb_re_u8_to_wide(ws, buf ? buf : "", (uint32_t)z, wunit, wbe); fclose(ws); free(buf); buf = wbuf; z = wz;
    }
    slots[0] = UNWRAP(korb_str_new(c, slots, buf ? buf : "", (uint32_t)z)); free(buf);
    if (renc != UINT32_MAX) KORB_STR_ENC_SET(slots[0], renc);   /* the union carries the imposed encoding */
    uint32_t ufix = UINT32_MAX;                           /* CRuby builds it from the source alone: what pins it is in there */
    if (incompat == UINT32_MAX && korb_re_preprocess_check(c->vm, korb_str_ptr(VAL2STR(slots[0])), VAL2STR(slots[0])->len,
                                                           KORB_STR_ENC(slots[0]), false, &ufix) != NULL) ufix = UINT32_MAX;
    if (renc != UINT32_MAX && incompat == UINT32_MAX && ufix == UINT32_MAX && korb_str_bytes_ascii(slots[0])) KORB_STR_ENC_SET(slots[0], KORB_ENC_USASCII);
    return korb_re_alloc(c, slots + 1, slots[0], ufix != UINT32_MAX ? KORB_RE_FIXENC : 0);
}
static RESULT korb_m_re_last_match(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    korb_value md = korb_re_get_lastmatch(c);
    if (KORB_SLICE_LEN(a) == 0) return RESULT_OK(md == 0 ? KORB_NIL : md);
    if (md == 0 || md == KORB_NIL || !KORB_MATCHDATA_P(md)) return RESULT_OK(KORB_NIL);
    slots[0] = md;
    const korb_value k = KORB_SLICE_GET(a, 0);
    if (SYMBOL_P(k) || KORB_STRING_P(k)) {                /* a name, as MatchData#[] takes one */
        const char *nm; uint32_t nl;
        if (SYMBOL_P(k)) { nm = korb_sym_name(c->vm, SYM2ID(k)); nl = c->vm->sym_lens[SYM2ID(k)]; }
        else { nm = korb_str_ptr(VAL2STR(k)); nl = VAL2STR(k)->len; }
        const int gi = korb_md_name_idx(c, slots[0], nm, nl);
        if (gi < 0) return korb_idx_name_err_k(c, slots + 1, nm, nl, k);
        return korb_md_group(c, slots + 1, slots[0], gi);
    }
    slots[1] = k;
    int ii; CHECK(korb_num2int(c, slots + 2, slots[1], &ii));   /* NUM2INT: a Float truncates */
    korb_sword_t i = ii;
    const int n = korb_md_ngroups(VAL2MD(slots[0]));
    if (i < 0) i += n;
    if (i < 0 || i >= n) return RESULT_OK(KORB_NIL);
    return korb_md_group(c, slots + 2, slots[0], (int)i);
}

/* ---- $~ backref accessor (node_backref) — kind: 0=$& 1=$` 2=$' 3=$+ 100+n=$n */
RESULT korb_backref(CTX *c, korb_value *slots, int kind) {
    korb_value md = korb_re_get_lastmatch(c);
    if (md == 0 || md == KORB_NIL || !KORB_MATCHDATA_P(md)) return RESULT_OK(KORB_NIL);
    if (kind >= 100) { slots[0] = md; return korb_md_group(c, slots, slots[0], kind - 100); }
    if (kind == 0)   { slots[0] = md; return korb_md_group(c, slots, slots[0], 0); }
    if (kind == 3) {                                      /* $+ : last group that matched */
        slots[0] = md; const int n = korb_md_ngroups(VAL2MD(slots[0]));
        for (int i = n - 1; i >= 1; i--) if (korb_md_off(VAL2MD(slots[0]), i, 0) >= 0) return korb_md_group(c, slots, slots[0], i);
        return RESULT_OK(KORB_NIL);
    }
    /* $` (pre-match) / $' (post-match): slice the *subject* (not the MatchData). */
    const long b0 = korb_md_off(VAL2MD(md), 0, 0), e0 = korb_md_off(VAL2MD(md), 0, 1);
    slots[0] = UNWRAP(korb_md_subject(c, slots, md));     /* root the subject across the slice alloc */
    const long slen = (long)VAL2STR(slots[0])->len;
    if (kind == 1) return korb_re_slice(c, slots + 1, &slots[0], 0, b0);
    if (kind == 2) return korb_re_slice(c, slots + 1, &slots[0], e0, slen);
    return RESULT_OK(KORB_NIL);
}

/* ---- registration -------------------------------------------------------- */
static void korb_init_regexp(CTX *c, korb_value *slots) {
    struct korb_vm *const vm = c->vm;
    slots[0] = korb_const_get(vm, korb_intern_lit(vm, "Regexp", 6));
    korb_const_define_owned(c, korb_intern_lit(vm, "IGNORECASE", 10), LONG2FIX(1), slots[0]);
    korb_const_define_owned(c, korb_intern_lit(vm, "EXTENDED",   8),  LONG2FIX(2), slots[0]);
    korb_const_define_owned(c, korb_intern_lit(vm, "MULTILINE",  9),  LONG2FIX(4), slots[0]);
    /* Encoding option bits: reported by #options, never set by koruby's engine. */
    korb_const_define_owned(c, korb_intern_lit(vm, "FIXEDENCODING", 13), LONG2FIX(16), slots[0]);
    korb_const_define_owned(c, korb_intern_lit(vm, "NOENCODING",    10), LONG2FIX(32), slots[0]);
    slots[1] = korb_obj_singleton(c, slots + 1, slots[0]).value;
    korb_class_def_cfn(c, slots[1], "escape", korb_m_re_escape, 1);
    korb_class_def_cfn(c, slots[1], "quote",  korb_m_re_escape, 1);
    korb_class_def_cfn(c, slots[1], "new",     korb_m_re_new, -1);
    korb_class_def_cfn(c, slots[1], "compile", korb_m_re_new, -1);
    korb_class_def_cfn(c, slots[1], "union",   korb_m_re_union, -1);
    korb_class_def_cfn(c, slots[1], "last_match", korb_m_re_last_match, -1);
    korb_class_def_cfn(c, slots[1], "__set_timeout", korb_m_re_set_timeout, 1);
    korb_class_def_cfn(c, slots[1], "__timeout_norm", korb_m_re_timeout_norm, 1);
}

/* Parse-time check for a Regexp LITERAL: CRuby rejects a bad pattern while
 * compiling (SyntaxError), not on first evaluation.  Returns NULL when the
 * engine accepts the pattern, else its reason. */
const char *
korb_re_literal_error(CTX *c, const char *pat, uint32_t len, uint32_t flags)
{
    (void)korb_re_load(c->vm);
    const korb_nogc_re_valid vf = c->vm->re_valid_fn;
    if (vf.fn == NULL) return NULL;
    if (flags & (64u | 256u | KORB_RE_SRCENC)) {         /* a literal of another encoding: matched decoded, checked so */
        const uint32_t enc = (flags & KORB_RE_SRCENC) ? KORB_RE_SRCENC_IDX(flags) :
                             korb_enc_index_known(c->vm, (flags & 64u) ? "EUC-JP" : "Windows-31J");
        flags &= ~KORB_RE_SRCENC_MASK;
        bool hi = false;
        for (uint32_t i = 0; i < len && !hi; i++) hi = (unsigned char)pat[i] >= 0x80;
        korb_re_wide_buf pw;
        if (hi && enc != UINT32_MAX && korb_re_mb_decode(c->vm, enc, (const unsigned char *)pat, len, false, &pw)) {
            const bool ok = korb_re_mb_hex_escapes(c->vm, enc, &pw) && vf.fn(pw.u8, pw.len, flags);
            free(pw.u8);
            if (ok) return NULL;
            const char *const m = korb_re_error(c->vm);
            return m ? m : "invalid regular expression";
        }
    }
    if (vf.fn(pat, len, flags)) return NULL;
    const char *const m = korb_re_error(c->vm);
    return m ? m : "invalid regular expression";
}
/* Onigmo's compile-time warning for the literal korb_re_literal_error just
 * accepted (`a{0,1}+`: nested repeat operator), NULL if none. */
const char *
korb_re_literal_warning(CTX *c)
{
    return c->vm->re_warn_fn.fn ? c->vm->re_warn_fn.fn() : NULL;
}
