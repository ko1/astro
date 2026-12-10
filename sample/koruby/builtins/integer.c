/* koruby — integer.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- Integer methods ----------------------------------------------------- */
static RESULT korb_flt_toint(CTX *c, korb_value *slots, double d, int kind);   /* fwd (float.c) — Fixnum-or-Bignum from an integer-valued double */

static RESULT korb_m_int_abs(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; korb_value selfv = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(selfv)) return korb_mp_sgn(VAL2BIG(selfv)->z) < 0 ? korb_big_neg(c, slots, selfv) : RESULT_OK(selfv);
    korb_sword_t n = FIX2LONG(selfv);
    if (n >= 0) return RESULT_OK(selfv);
    if (UNLIKELY(!FIXABLE(-n))) return korb_big_neg(c, slots, selfv);
    return RESULT_OK(LONG2FIX(-n));
}
/* unary minus `-@` — also the dispatch target node_neg deopts to when a basic
 * op has been redefined (so a redefined Integer#-@ is honored). */
static RESULT korb_m_int_uminus(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; korb_value selfv = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(selfv)) return korb_big_neg(c, slots, selfv);
    korb_sword_t n = -FIX2LONG(selfv);
    if (UNLIKELY(!FIXABLE(n))) return korb_big_neg(c, slots, selfv);
    return RESULT_OK(LONG2FIX(n));
}
static RESULT korb_m_int_succ(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; korb_value selfv = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(selfv)) return korb_int_arith(c, slots, selfv, LONG2FIX(1), 0, 0);
    korb_sword_t n; if (__builtin_add_overflow(FIX2LONG(selfv), (korb_sword_t)1, &n) || !FIXABLE(n)) return korb_int_arith(c, slots, selfv, LONG2FIX(1), 0, 0);
    return RESULT_OK(LONG2FIX(n));
}
static RESULT korb_m_int_pred(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; korb_value selfv = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(selfv)) return korb_int_arith(c, slots, selfv, LONG2FIX(1), 1, 0);
    korb_sword_t n; if (__builtin_sub_overflow(FIX2LONG(selfv), (korb_sword_t)1, &n) || !FIXABLE(n)) return korb_int_arith(c, slots, selfv, LONG2FIX(1), 1, 0);
    return RESULT_OK(LONG2FIX(n));
}
static RESULT korb_m_int_zero(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(FIXNUM_P(KORB_REF_GET(self)) && FIX2LONG(KORB_REF_GET(self)) == 0 ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_int_nonzero(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK((FIXNUM_P(KORB_REF_GET(self)) && FIX2LONG(KORB_REF_GET(self)) == 0) ? KORB_NIL : KORB_REF_GET(self)); }
static RESULT korb_m_int_even(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a; korb_value v = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(v)) return RESULT_OK(korb_mp_even_p(VAL2BIG(v)->z) ? KORB_TRUE : KORB_FALSE);
    return RESULT_OK((FIX2LONG(v) & 1) == 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_int_odd (CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a; korb_value v = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(v)) return RESULT_OK(korb_mp_odd_p(VAL2BIG(v)->z) ? KORB_TRUE : KORB_FALSE);
    return RESULT_OK((FIX2LONG(v) & 1) != 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_int_pos (CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a; korb_value v = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(v)) return RESULT_OK(korb_mp_sgn(VAL2BIG(v)->z) > 0 ? KORB_TRUE : KORB_FALSE);
    return RESULT_OK(FIX2LONG(v) > 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_int_neg (CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a; korb_value v = KORB_REF_GET(self);
    if (KORB_BIGNUM_P(v)) return RESULT_OK(korb_mp_sgn(VAL2BIG(v)->z) < 0 ? KORB_TRUE : KORB_FALSE);
    return RESULT_OK(FIX2LONG(v) < 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_int_self(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
static RESULT korb_m_true_lit (CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_TRUE); }
/* boolean logical ops (true & | ^ / false&nil share & | ^). */
static RESULT korb_m_bool_true_and(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self; korb_value o = KORB_SLICE_GET(a, 0); return RESULT_OK((o != KORB_NIL && o != KORB_FALSE) ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_bool_true_or(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_TRUE); }
static RESULT korb_m_bool_true_xor(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self; korb_value o = KORB_SLICE_GET(a, 0); return RESULT_OK((o != KORB_NIL && o != KORB_FALSE) ? KORB_FALSE : KORB_TRUE); }
static RESULT korb_m_bool_false_and(CTX *c, korb_value *slots, korb_ref self, korb_slice a){ (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_FALSE); }
static RESULT korb_m_bool_false_or(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self; korb_value o = KORB_SLICE_GET(a, 0); return RESULT_OK((o != KORB_NIL && o != KORB_FALSE) ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_int_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int base = 10;
    if (KORB_SLICE_LEN(a) >= 1) {
        KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
        korb_value b = KORB_SLICE_GET(a, 0);
        CHECK(korb_num2int(c, slots, b, &base));
        if (base < 2 || base > 36) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid radix %d", base);
    }
    /* CRuby: the digits are always US-ASCII, whatever default_internal is */
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) {
        char *s = korb_mp_get_str(NULL, base, VAL2BIG(KORB_REF_GET(self))->z);
        RESULT r = korb_str_new(c, slots, s, (uint32_t)strlen(s));
        free(s);
        if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
        return r;
    }
    char buf[80];
    uint32_t len = korb_fmt_int(SELF_INT, base, buf);
    korb_value s = UNWRAP(korb_str_new(c, slots, buf, len));
    KORB_STR_ENC_SET(s, KORB_ENC_USASCII);
    return RESULT_OK(s);
}
static const signed char (*korb_enc_trans_by_name(const char *nm))[256];   /* fwd: builtins/string.c */
static int32_t korb_enc_trans_len(const signed char (*trans)[256], const unsigned char *restrict p, uint32_t i, uint32_t n);   /* fwd */
/* rb_enc_uint_chr: Onigmo's code_to_mbclen answers "too big" (-> "N out of char range") above these bounds, else the code is "invalid" */
static bool korb_chr_too_big(const char *restrict ename, uint32_t n) {
    static const char *const utf8s[] = { "UTF-8", "UTF8-MAC", "CESU-8", "UTF8-DoCoMo", "UTF8-KDDI", "UTF8-SoftBank" };
    static const char *const eucjp[] = { "EUC-JP", "eucJP-ms", "CP51932", "EUC-JIS-2004" };
    static const char *const db2[] = { "Windows-31J", "Big5", "Big5-HKSCS", "Big5-UAO", "EUC-KR", "Shift_JIS", "CP950", "CP951", "GB2312",
                                       "GB12345", "MacJapanese", "SJIS-DoCoMo", "SJIS-KDDI", "SJIS-SoftBank", "CP949", "GBK" };
    for (size_t i = 0; i < sizeof utf8s / sizeof utf8s[0]; i++)
        if (strcasecmp(ename, utf8s[i]) == 0) return n > 0x10FFFF && n < 0xFFFFFFFEu;   /* 0xFFFFFFFE / F are Onigmo's invalid-code markers */
    for (size_t i = 0; i < sizeof eucjp / sizeof eucjp[0]; i++)
        if (strcasecmp(ename, eucjp[i]) == 0) return n > 0xFFFFFF;
    for (size_t i = 0; i < sizeof db2 / sizeof db2[0]; i++)
        if (strcasecmp(ename, db2[i]) == 0) return n > 0xFFFF;
    return false;
}
static RESULT korb_open_enc_name(CTX *c, korb_value *slots, korb_value v, char *out, size_t cap);   /* fwd: builtins/file.c */
/* The bytes of Integer#chr(enc) for a non-ASCII, non-binary encoding (also String#<<): RangeError as rb_enc_uint_chr.
 * `want_enc` UINT32_MAX = UTF-8. */
static RESULT korb_chr_bytes(CTX *c, korb_value *slots, const korb_sword_t n, const uint32_t want_enc,
                             unsigned char *restrict b, uint32_t *restrict lenp) {
    if (n < 0 || n > 0xFFFFFFFFL) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
    const char *const ename = (want_enc != UINT32_MAX) ? korb_enc_name_of(c->vm, want_enc) : "UTF-8";
    /* Unicode targets take a codepoint; every other encoding takes the
     * integer as its own byte sequence (CRuby's rb_enc_uint_chr). */
    static const char *const dummies[] = { "UTF-7", "UTF-16", "UTF-32", "IBM037", "ISO-2022-JP", "ISO-2022-JP-2",
                                           "ISO-2022-JP-KDDI", "CP50220", "CP50221" };   /* Encoding#dummy? */
    for (size_t i = 0; i < sizeof dummies / sizeof dummies[0]; i++) {
        if (strcasecmp(ename, dummies[i]) != 0) continue;
        if (n > 0xFF) return korb_raise(c, slots, KORB_E_RANGE, 0, "invalid codepoint 0x%lX in %s", (unsigned long)n, ename);
        b[0] = (unsigned char)n; *lenp = 1;
        return RESULT_OK(KORB_NIL);
    }
    bool unicode = false;
    uint32_t len = korb_tc_bytes_chr(ename, (uint32_t)n, b, &unicode);
    if (unicode && n > 0x10FFFF) {   /* UTF-8 family: "out of char range" (but not the invalid-code markers); UTF-16 / 32: invalid */
        if (korb_chr_too_big(ename, (uint32_t)n)) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
        return korb_raise(c, slots, KORB_E_RANGE, 0, "invalid codepoint 0x%lX in %s", (unsigned long)n, ename);
    }
    if (unicode) len = (n >= 0xD800 && n <= 0xDFFF) ? 0 : korb_tc_encode_name(ename, (uint32_t)n, b);   /* a surrogate is no character */
    else if (len == 0) {                          /* no converter (GB18030 3/4-byte, EUC-JP 0x8F…): the byte structure decides */
        const signed char (*const tr)[256] = korb_enc_trans_by_name(ename);
        uint32_t k = 0;
        for (int sh = 24; sh >= 0; sh -= 8) if (k || (n >> sh) & 0xFF || sh == 0) b[k++] = (unsigned char)((n >> sh) & 0xFF);
        if (tr != NULL && korb_enc_trans_len(tr, b, 0, k) == (int32_t)k) len = k;
    }
    if (len == 0) {
        if (korb_chr_too_big(ename, (uint32_t)n)) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
        return korb_raise(c, slots, KORB_E_RANGE, 0, "invalid codepoint 0x%lX in %s", (unsigned long)n, ename);
    }
    *lenp = len;
    return RESULT_OK(KORB_NIL);
}
static bool korb_enc_is_sjis(const struct korb_vm *vm, uint32_t enc);   /* fwd: builtins/string.c */
static bool korb_enc_is_euc(const struct korb_vm *vm, uint32_t enc);    /* fwd */
static uint32_t korb_utf8_encode(uint32_t cp, char *out);               /* fwd */
static bool korb_name_in(const char *restrict nm, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) if (strcasecmp(nm, list[i]) == 0) return true;
    return false;
}
/* rb_enc_codelen + rb_enc_mbcput (StringIO#ungetc, sprintf %c): Onigmo's code_to_mbclen / code_to_mbc, the bytes unchecked.
 * Returns the byte count (written to out, 8 bytes), 0 = invalid code, -1 = too big, -2 = no rule here (the caller uses Integer#chr). */
static int korb_cp_mbcput(const struct korb_vm *vm, const uint32_t enc, const uint32_t cp, unsigned char *restrict out) {
    static const char *const sbs[] = { "UTF-7", "UTF-16", "UTF-32", "IBM037", "ISO-2022-JP", "ISO-2022-JP-2", "ISO-2022-JP-KDDI", "CP50220", "CP50221" };
    static const char *const db[] = { "EUC-KR", "GB2312", "GB12345", "Big5", "Big5-HKSCS", "Big5-UAO", "CP950", "CP951", "CP949", "GBK" };
    static const char *const mb4[] = { "EUC-TW", "GB18030" };
    const char *const nm = korb_enc_name_of(vm, enc);
    int n = 0;
    if (KORB_ENC_SB(vm, enc) || korb_name_in(nm, sbs, sizeof sbs / sizeof sbs[0])) {
        if (cp > 0xFF) return 0;
        out[0] = (unsigned char)cp; return 1;
    }
    if (enc == KORB_ENC_UTF8) {
        if (cp > 0x10FFFF) return -1;
        return (int)korb_utf8_encode(cp, (char *)out);
    }
    if (strcasecmp(nm, "UTF-16LE") == 0 || strcasecmp(nm, "UTF-16BE") == 0) {
        const bool be = strcasecmp(nm, "UTF-16BE") == 0;
        uint32_t u[2]; int nu = 1;
        if (cp <= 0xFFFF) u[0] = cp;
        else { u[0] = (0xD800u + ((cp - 0x10000u) >> 10)) & 0xFFFFu; u[1] = (0xDC00u + (cp & 0x3FFu)) & 0xFFFFu; nu = 2; }   /* 16-bit wrap, as Onigmo */
        for (int i = 0; i < nu; i++) { out[n++] = (unsigned char)(be ? u[i] >> 8 : u[i]); out[n++] = (unsigned char)(be ? u[i] : u[i] >> 8); }
        return n;
    }
    if (strcasecmp(nm, "UTF-32LE") == 0 || strcasecmp(nm, "UTF-32BE") == 0) {
        const bool be = strcasecmp(nm, "UTF-32BE") == 0;
        for (int i = 0; i < 4; i++) out[i] = (unsigned char)(cp >> (be ? 24 - 8 * i : 8 * i));
        return 4;
    }
    int len;
    if (korb_enc_is_sjis(vm, enc)) {
        if (cp < 0x80) len = 1;
        else if (cp < 0x100) { if (cp >= 0x81 && cp <= 0x9F) return 0; if (cp >= 0xE0 && cp <= 0xFC) return 0; len = 1; }
        else if (cp > 0xFFFF) return -1;
        else { const uint32_t lo = cp & 0xFF; if (lo < 0x40 || lo == 0x7F || lo > 0xFC) return 0; len = 2; }
    } else if (korb_enc_is_euc(vm, enc)) {
        if (cp < 0x80) len = 1;
        else if (cp > 0xFFFFFF) return -1;
        else if ((cp & 0xFF808080u) == 0x808080u) len = 3;
        else if ((cp & 0xFFFF8080u) == 0x8080u) len = 2;
        else return 0;
    } else if (korb_name_in(nm, db, sizeof db / sizeof db[0])) {
        if (cp > 0xFFFF) return -1;
        len = cp > 0xFF ? 2 : 1;
    } else if (korb_name_in(nm, mb4, sizeof mb4 / sizeof mb4[0])) {
        len = cp > 0xFFFFFF ? 4 : cp > 0xFFFF ? 3 : cp > 0xFF ? 2 : 1;
    } else return -2;
    for (int i = 0; i < len; i++) out[i] = (unsigned char)(cp >> (8 * (len - 1 - i)));
    return len;
}
/* Integer#__mbcput(enc): the bytes StringIO#ungetc(int) writes (nil = no rule: use #chr) */
static RESULT korb_m_int_mbcput(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_sword_t n = SELF_INT;
    char eb[64];
    slots[0] = KORB_SLICE_GET(a, 0);
    CHECK(korb_open_enc_name(c, slots + 1, slots[0], eb, sizeof eb));
    const uint32_t enc = korb_enc_index_pub(c->vm, eb);
    if (n < 0 || n > 0xFFFFFFFFL) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
    unsigned char b[8];
    const int len = korb_cp_mbcput(c->vm, enc, (uint32_t)n, b);
    if (len == -2) return RESULT_OK(KORB_NIL);
    if (len == -1) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
    if (len == 0) return korb_raise(c, slots, KORB_E_RANGE, 0, "invalid codepoint 0x%lX in %s", (unsigned long)n, korb_enc_name_of(c->vm, enc));
    RESULT r = korb_str_new(c, slots, (const char *)b, (uint32_t)len);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, enc);
    return r;
}
static RESULT korb_m_int_chr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_BIGNUM_P(KORB_REF_GET(self))))          /* CRuby: "bignum out of char range" */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum out of char range");
    const korb_sword_t n = SELF_INT;
    /* optional Encoding arg: US-ASCII (0..127 byte), ASCII-8BIT/BINARY (0..255
     * byte), UTF-8 (codepoint → 1..4 UTF-8 bytes).  No arg → ASCII-8BIT byte. */
    int kind = 0;   /* 0 = ascii-8bit byte, 1 = us-ascii byte, 2 = utf-8 */
    uint32_t want_enc = UINT32_MAX;                            /* explicit encoding to tag the result with */
    if (KORB_SLICE_LEN(a) == 0) {
        /* no arg: Encoding.default_internal (when set) decides, else the plain 0..255 byte rule
         * below.  vm->enc_internal mirrors it (__enc_sync__); asking Encoding.default_internal
         * interned two names and ran a class-variable read per call */
        if (UNLIKELY(c->vm->enc_internal != UINT32_MAX)) {
            want_enc = c->vm->enc_internal;
            /* CRuby: default_internal only decides for codepoints > 255;
             * 0..127 is US-ASCII and 128..255 stays a raw binary byte */
            if (n < 0x80)       { kind = 1; want_enc = KORB_ENC_USASCII; }
            else if (n < 0x100) { kind = 0; want_enc = KORB_ENC_BINARY; }
            else                  kind = 2;
        }
    }
    if (KORB_SLICE_LEN(a) > 1) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %d, expected 0..1)", (int)KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) == 1) {
        if (UNLIKELY(n < 0 || n > 0xFFFFFFFFL))      /* the code's range comes before the encoding argument (CRuby) */
            return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
        slots[0] = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(slots[0] == KORB_NIL)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of nil into String");
        char eb[64];                                   /* an Encoding, a String, or #to_str; else TypeError (rb_to_encoding) */
        CHECK(korb_open_enc_name(c, slots + 1, slots[0], eb, sizeof eb));
        #define ENC_IS(lit) (strcmp(eb, lit) == 0)
        if (ENC_IS("UTF-8")) kind = 2;
        else if (ENC_IS("US-ASCII") || ENC_IS("ASCII")) kind = 1;
        else if (ENC_IS("ASCII-8BIT") || ENC_IS("BINARY")) kind = 0;
        else kind = 2;   /* other ascii-compatible → treat like UTF-8 for the codepoint */
        #undef ENC_IS
        want_enc = korb_enc_index_pub(c->vm, eb);       /* the result carries the requested encoding verbatim */
        if (UNLIKELY(KORB_STRING_P(slots[0]) && n >= 0 && n <= 0xFFFFFFFFL)) {   /* a name no encoding has (after the code's own range check): Encoding.find raises ArgumentError */
            slots[1] = slots[0];
            slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
            CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "find", 4), 0, 1));
            slots[0] = slots[1];
        }
    }
    if (kind == 2) {                                  /* encode the codepoint in the requested encoding */
        unsigned char b[8]; uint32_t len;
        const RESULT er = korb_chr_bytes(c, slots, n, want_enc, b, &len);
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        RESULT ur = korb_str_new(c, slots, (const char *)b, len);
        if (LIKELY(ur.state == KORB_NORMAL) && want_enc != UINT32_MAX) KORB_STR_ENC_SET(ur.value, want_enc);
        return ur;
    }
    const korb_sword_t hi = (kind == 1) ? 127 : 255;
    if (n < 0 || n > hi) {
        if (KORB_SLICE_LEN(a) >= 1 && n >= 0 && n <= 0xFFFFFFFFL)   /* an explicit encoding: rb_enc_uint_chr's message */
            return korb_raise(c, slots, KORB_E_RANGE, 0, "invalid codepoint 0x%lX in %s", (unsigned long)n,
                              want_enc != UINT32_MAX ? korb_enc_name_of(c->vm, want_enc) : (kind == 1 ? "US-ASCII" : "ASCII-8BIT"));
        return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)n);
    }
    char ch = (char)n;
    RESULT r = korb_str_new(c, slots, &ch, 1);
    if (LIKELY(r.state == KORB_NORMAL)) {
        /* With an explicit Encoding the result carries it (US-ASCII / ASCII-8BIT);
         * with no argument CRuby picks US-ASCII for 0..127, else ASCII-8BIT. */
        const uint32_t enc = (want_enc != UINT32_MAX) ? want_enc
            : (KORB_SLICE_LEN(a) >= 1
                 ? ((kind == 1) ? KORB_ENC_USASCII : KORB_ENC_BINARY)
                 : ((n < 0x80) ? KORB_ENC_USASCII : KORB_ENC_BINARY));
        KORB_STR_ENC_SET(r.value, enc);
    }
    return r;
}

/* floored integer division / modulo (Ruby semantics: quotient rounds toward
 * -inf, remainder takes the divisor's sign). */
static korb_sword_t korb_int_fdiv(korb_sword_t a, korb_sword_t b) {
    korb_sword_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}
static korb_sword_t korb_int_fmod(korb_sword_t a, korb_sword_t b) {
    korb_sword_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) r += b;
    return r;
}
static korb_sword_t korb_int_gcd(korb_sword_t a, korb_sword_t b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) { korb_sword_t t = a % b; a = b; b = t; }
    return a;
}

static double korb_cospi(double x);
static double korb_sinpi(double x);
static RESULT korb_m_int_pow(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value selfv = KORB_REF_GET(self);
    korb_value ev = KORB_SLICE_GET(a, 0);
    if (KORB_FLOAT_P(ev)) {                            /* Integer ** Float → Float (Complex if neg base) */
        if (UNLIKELY(KORB_SLICE_LEN(a) >= 2)) return korb_raise(c, slots, KORB_E_TYPE, 0, "Integer#pow() 2nd argument not allowed unless a 1st argument is integer");
        double base; (void)korb_num_to_d(selfv, &base);
        double e = korb_float_val(ev);
        if (base < 0 && e != floor(e)) {
            double mag = pow(-base, e);
            slots[0] = UNWRAP(korb_float_new(c, slots, mag * korb_cospi(e)));
            slots[1] = UNWRAP(korb_float_new(c, slots + 1, mag * korb_sinpi(e)));
            return korb_cpx_new(c, slots + 2, slots[0], slots[1]);
        }
        return korb_float_new(c, slots, pow(base, e));
    }
    if (KORB_RATIONAL_P(ev)) {                         /* Integer ** Rational */
        if (VAL2RAT(ev)->den == LONG2FIX(1)) {         /* integer-valued exponent → Rational result (CRuby) */
            const RESULT ip = korb_int_pow(c, slots, selfv, VAL2RAT(ev)->num, 0);
            if (UNLIKELY(ip.state != KORB_NORMAL)) return ip;
            slots[0] = ip.value;                       /* root across the allocation; ev is stale after a GC, re-read it */
            if (KORB_INTEGER_P(slots[0])) return korb_rat_keep_class_v(c, KORB_SLICE_GET(a, 0), korb_rat_new_v(c, slots + 1, slots[0], LONG2FIX(1)));   /* n → (n/1) */
            return korb_rat_keep_class_v(c, KORB_SLICE_GET(a, 0), ip);   /* already Rational (neg exp) */
        }
        if (selfv == LONG2FIX(0) || selfv == LONG2FIX(1)) {   /* CRuby nurat_expt: 0 / 1 stay exact */
            if (selfv == LONG2FIX(0) && korb_int_cmp(VAL2RAT(ev)->num, LONG2FIX(0)) < 0)
                return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
            return korb_rat_new(c, slots, FIX2LONG(selfv), 1);
        }
        double base; (void)korb_num_to_d(selfv, &base); /* fractional → Float (Complex if neg base) */
        double e; (void)korb_num_to_d(ev, &e);
        if (base < 0) {
            double mag = pow(-base, e);
            slots[0] = UNWRAP(korb_float_new(c, slots, mag * korb_cospi(e)));
            slots[1] = UNWRAP(korb_float_new(c, slots + 1, mag * korb_sinpi(e)));
            return korb_cpx_new(c, slots + 2, slots[0], slots[1]);
        }
        return korb_float_new(c, slots, pow(base, e));
    }
    if (UNLIKELY(!KORB_INTEGER_P(ev))) {
        if (KORB_OBJECT_P(ev) || KORB_COMPLEX_P(ev)) { bool h; RESULT cr = korb_try_coerce(c, slots, selfv, &ev, "**", 0, &h); if (h) return cr; }   /* obj#coerce → a ** b */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, ev));
    }
    if (KORB_SLICE_LEN(a) >= 2 && !(FIXNUM_P(selfv) && FIXNUM_P(ev) && FIXNUM_P(KORB_SLICE_GET(a, 1)))) {
        korb_value mv = KORB_SLICE_GET(a, 1);              /* pow(exp, mod) with a Bignum operand → GMP modular exponentiation */
        if (UNLIKELY(!KORB_INTEGER_P(mv)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "Integer#pow() 2nd argument not allowed unless all arguments are integers");
        korb_mp_t zm; korb_to_mpz(mv, zm);
        korb_mp_t ze; korb_to_mpz(ev, ze);
        if (UNLIKELY(korb_mp_sgn(ze) < 0)) { korb_mp_clear(zm); korb_mp_clear(ze); return korb_raise(c, slots, KORB_E_RANGE, 0, "Integer#pow() 1st argument cannot be negative when 2nd argument specified"); }
        if (UNLIKELY(korb_mp_sgn(zm) == 0)) {   /* modulus 0 always raises, also for a zero base (Bug #22714) */
            korb_mp_clear(zm); korb_mp_clear(ze);
            return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
        }
        korb_mp_t zb, zr; korb_to_mpz(selfv, zb); korb_mp_init(zr);
        korb_mp_powm(zr, zb, ze, zm);
        if (korb_mp_sgn(zm) < 0 && korb_mp_sgn(zr) != 0) korb_mp_add(zr, zr, zm);   /* floored result (sign of mod) */
        RESULT out = korb_big_from_mpz(c, slots, zr);
        korb_mp_clear(zb); korb_mp_clear(ze); korb_mp_clear(zm); korb_mp_clear(zr);
        return out;
    }
    if (KORB_SLICE_LEN(a) < 2 || !FIXNUM_P(selfv) || !FIXNUM_P(ev))   /* plain pow (incl. overflow/bignum) */
        return korb_int_pow(c, slots, selfv, ev, 0);
    korb_sword_t base = FIX2LONG(selfv);
    korb_sword_t exp = FIX2LONG(ev);
    if (KORB_SLICE_LEN(a) >= 2) {                    /* pow(exp, mod): modular exponentiation */
        korb_value mv = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(!FIXNUM_P(mv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, mv));
        korb_sword_t mod = FIX2LONG(mv);
        if (UNLIKELY(exp < 0)) return korb_raise(c, slots, KORB_E_RANGE, 0, "Integer#pow() 1st argument cannot be negative when 2nd argument specified");
        if (UNLIKELY(mod == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");   /* also for base 0 (Bug #22714) */
        korb_sword_t am = mod < 0 ? -mod : mod;
        __int128 bb = (((__int128)(base % am)) + am) % am, result = 1 % am;
        for (korb_sword_t e = exp; e > 0; e >>= 1) {
            if (e & 1) result = result * bb % am;
            bb = bb * bb % am;
        }
        korb_sword_t res = (korb_sword_t)result;
        if (mod < 0 && res != 0) res += mod;          /* floored result (sign of mod) */
        return RESULT_OK(LONG2FIX(res));
    }
    if (exp < 0) {                                    /* negative exponent → Rational(1, base^|exp|) */
        if (UNLIKELY(base == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
        korb_sword_t p = 1;
        for (korb_sword_t i = 0; i < -exp; i++) {
            if (UNLIKELY(base != 0 && (p * base) / base != p)) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "Integer overflow (Bignum is not implemented)");
            p *= base;
            if (UNLIKELY(!FIXABLE(p))) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "Integer overflow (Bignum is not implemented)");
        }
        if (p == 1 || p == -1) return RESULT_OK(LONG2FIX(p));   /* base^|exp| == ±1 → Integer */
        return p < 0 ? korb_rat_new(c, slots, -1, -p) : korb_rat_new(c, slots, 1, p);
    }
    korb_sword_t r = 1;
    for (korb_sword_t i = 0; i < exp; i++) {
        if (UNLIKELY(base != 0 && (r * base) / base != r))   /* overflow */
            return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "Integer overflow (Bignum is not implemented)");
        r *= base;
        if (UNLIKELY(!FIXABLE(r))) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "Integer overflow (Bignum is not implemented)");
    }
    return RESULT_OK(LONG2FIX(r));
}
/* Integer#pow takes 1..2; ** (arity 1) skips this check */
static RESULT korb_m_int_pow_m(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    return korb_m_int_pow(c, slots, self, a);
}

/* floored float modulo (sign follows divisor) — for Integer op Float. */
static RESULT korb_m_int_divmod(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value bv = KORB_SLICE_GET(a, 0);
    if (KORB_FLOAT_P(bv)) {                            /* Integer#divmod(Float) → [Integer floor div, Float mod] */
        double f = korb_float_val(bv), s; korb_num_to_d(KORB_REF_GET(self), &s);
        if (UNLIKELY(f == 0.0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
        if (UNLIKELY(isnan(f))) return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "NaN");
        const double q = floor(s / f);
        if (q >= -4611686018427387904.0 && q < 4611686018427387904.0)   /* within [-2^62, 2^62): a Fixnum */
            slots[0] = LONG2FIX((korb_sword_t)q);
        else { korb_mp_t zq; korb_mp_init(zq); korb_mp_set_d(zq, q); slots[0] = UNWRAP(korb_big_from_mpz(c, slots, zq)); korb_mp_clear(zq); }   /* quotient exceeds Fixnum range */
        slots[1] = UNWRAP(korb_float_new(c, slots + 1, korb_float_fmod(s, f)));
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        return RESULT_OK(slots[2]);
    }
    if (KORB_RATIONAL_P(bv)) return korb_int_rat_divmod(c, slots, KORB_REF_GET(self), bv, 2);
    if (UNLIKELY(!KORB_INTEGER_P(bv))) {                  /* a, b = bv.coerce(self); a.divmod(b) */
        if (KORB_OBJECT_P(bv) || KORB_COMPLEX_P(bv)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &bv, "divmod", 0, &h); if (h) return cr; }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, bv));
    }
    if (UNLIKELY(!FIXNUM_P(KORB_REF_GET(self)) || !FIXNUM_P(bv)))   /* Bignum operand/self → GMP */
        return korb_int_intdiv(c, slots, KORB_REF_GET(self), bv, 2);
    korb_sword_t b = FIX2LONG(bv);
    if (UNLIKELY(b == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    korb_sword_t av = SELF_INT;
    if (UNLIKELY(b == -1 && av == FIXNUM_MIN)) return korb_int_intdiv(c, slots, KORB_REF_GET(self), bv, 2);   /* -2**62 / -1 is a Bignum */
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 2)));
    CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(korb_int_fdiv(av, b))));
    CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(korb_int_fmod(av, b))));
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_int_div(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value bv = KORB_SLICE_GET(a, 0);
    if (KORB_FLOAT_P(bv)) {                            /* Integer#div(Float) → floor(self/f) Integer */
        double f = korb_float_val(bv), s; korb_num_to_d(KORB_REF_GET(self), &s);
        if (UNLIKELY(f == 0.0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
        return korb_flt_toint(c, slots, s / f, 0);    /* floor → Fixnum or Bignum (a huge quotient overflows the word) */
    }
    if (KORB_RATIONAL_P(bv)) return korb_int_rat_divmod(c, slots, KORB_REF_GET(self), bv, 0);
    if (UNLIKELY(!KORB_INTEGER_P(bv))) {                  /* a, b = bv.coerce(self); a.div(b) */
        if (KORB_COMPLEX_P(bv)) {                         /* CRuby coerces, then calls Complex#div (undefined): NoMethodError */
            slots[0] = bv; slots[1] = KORB_REF_GET(self);
            return korb_send(c, slots + 2, korb_intern_lit(c->vm, "div", 3), 0, 1);
        }
        if (KORB_OBJECT_P(bv)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &bv, "div", 0, &h); if (h) return cr; }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, bv));
    }
    if (UNLIKELY(!FIXNUM_P(KORB_REF_GET(self)) || !FIXNUM_P(bv)))   /* Bignum operand/self → GMP */
        return korb_int_intdiv(c, slots, KORB_REF_GET(self), bv, 0);
    korb_sword_t b = FIX2LONG(bv);
    if (UNLIKELY(b == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    if (UNLIKELY(b == -1 && SELF_INT == FIXNUM_MIN)) return korb_int_intdiv(c, slots, KORB_REF_GET(self), bv, 0);   /* -2**62 / -1 is a Bignum */
    return RESULT_OK(LONG2FIX(korb_int_fdiv(SELF_INT, b)));
}


static RESULT korb_m_int_gcd(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value bv = KORB_SLICE_GET(a, 0), sv = KORB_REF_GET(self);
    if (UNLIKELY(!KORB_INTEGER_P(bv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not an integer");
    if (FIXNUM_P(sv) && FIXNUM_P(bv)) {
        korb_sword_t g = korb_int_gcd(FIX2LONG(sv), FIX2LONG(bv));
        if (LIKELY(FIXABLE(g))) return RESULT_OK(LONG2FIX(g));   /* non-fixable only when both are the min Fixnum (g == 2^62) */
    }
    {   /* Bignum operand or non-fixable Fixnum gcd → GMP (always non-negative) */
        korb_mp_t za, zb, zr; korb_to_mpz(sv, za); korb_to_mpz(bv, zb); korb_mp_init(zr);
        korb_mp_gcd(zr, za, zb);
        RESULT r = korb_big_from_mpz(c, slots, zr);
        korb_mp_clear(za); korb_mp_clear(zb); korb_mp_clear(zr);
        return r;
    }
}

static RESULT korb_m_int_lcm(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value bv = KORB_SLICE_GET(a, 0), sv = KORB_REF_GET(self);
    if (UNLIKELY(!KORB_INTEGER_P(bv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not an integer");
    if (FIXNUM_P(sv) && FIXNUM_P(bv)) {
        korb_sword_t av = FIX2LONG(sv), b = FIX2LONG(bv);
        if (av == 0 || b == 0) return RESULT_OK(LONG2FIX(0));
        korb_sword_t g = korb_int_gcd(av, b), l;
        if (LIKELY(!__builtin_mul_overflow(av / g, b, &l))) {
            if (l < 0) l = -l;
            if (LIKELY(FIXABLE(l))) return RESULT_OK(LONG2FIX(l));
        }
    }
    {   /* Bignum operand or Fixnum overflow → GMP lcm (non-negative; 0 if either is 0) */
        korb_mp_t za, zb, zr; korb_to_mpz(sv, za); korb_to_mpz(bv, zb); korb_mp_init(zr);
        korb_mp_lcm(zr, za, zb);
        RESULT r = korb_big_from_mpz(c, slots, zr);
        korb_mp_clear(za); korb_mp_clear(zb); korb_mp_clear(zr);
        return r;
    }
}

static RESULT korb_math_coerce_d(CTX *c, korb_value *slots, korb_value v, double *out);   /* fwd (math.c) */
static RESULT korb_m_int_fdiv(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value sv = KORB_REF_GET(self);
    korb_value bv = KORB_SLICE_GET(a, 0);   /* korb_try_coerce writes back a moved bv */
    if (KORB_INTEGER_P(bv) && bv != LONG2FIX(0)) {        /* rb_int_fdiv_double, rounding as CRuby does */
        if (UNLIKELY(sv == LONG2FIX(0)))                  /* 0.0 / negative is -0.0 */
            return korb_float_new(c, slots, korb_int_cmp(bv, LONG2FIX(0)) < 0 ? -0.0 : 0.0);
        return korb_float_new(c, slots, korb_cr_int_fdiv(sv, bv));
    }
    double s; korb_num_to_d(sv, &s);                      /* self may be a Bignum */
    double o;
    if (UNLIKELY(!korb_num_to_d(bv, &o))) {               /* non-numeric arg → the coerce protocol (a,b = arg.coerce(self); a.fdiv(b)) */
        if (KORB_OBJECT_P(bv) || KORB_COMPLEX_P(bv)) {
            bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &bv, "fdiv", 0, &h);
            if (!h) return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, bv));
            if (UNLIKELY(cr.state != KORB_NORMAL) || KORB_FLOAT_P(cr.value)) return cr;
            slots[0] = cr.value;                          /* rb_int_fdiv_double: NUM2DBL of the coerced a.fdiv(b) */
            if (slots[0] == KORB_NIL || slots[0] == KORB_TRUE || slots[0] == KORB_FALSE || KORB_STRING_P(slots[0]) || SYMBOL_P(slots[0]))
                return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Float", korb_coerce_name(c, slots[0]));
            CHECK(korb_math_coerce_d(c, slots + 1, slots[0], &o));
            return korb_float_new(c, slots, o);
        }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, bv));
    }
    if (UNLIKELY(isinf(s) && isinf(o)))                   /* the Bignum is finite, so x / ±Inf is a signed zero, not Inf / Inf */
        return korb_float_new(c, slots, (s < 0 ? -1.0 : 1.0) / o);
    return korb_float_new(c, slots, s / o);
}
static RESULT korb_m_int_ceildiv(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value bv = KORB_SLICE_GET(a, 0);
    if (KORB_FLOAT_P(bv)) {                            /* Integer#ceildiv(Float) → ceil(self/f) Integer */
        double f = korb_float_val(bv), s;
        if (UNLIKELY(f == 0.0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
        (void)korb_num_to_d(KORB_REF_GET(self), &s);  /* works for Bignum self too */
        const double q = ceil(s / f);
        if (UNLIKELY(!isfinite(q))) return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(q) ? "NaN" : (q < 0 ? "-Infinity" : "Infinity"));
        if (UNLIKELY(fabs(q) >= 2.0e18)) {                  /* near or beyond Fixnum (2**61 = 2.3e18): a Bignum (normalized) */
            korb_mp_t z; korb_mp_init_set_d(z, q);
            const RESULT r = korb_big_from_mpz(c, slots, z);
            korb_mp_clear(z);
            return r;
        }
        return RESULT_OK(LONG2FIX((korb_sword_t)q));
    }
    if (KORB_RATIONAL_P(bv)) {                         /* Integer#ceildiv(Rational p/q) → ceil(self*q / p), exact */
        korb_mp_t za, zp, zq, prod, res;
        korb_to_mpz(KORB_REF_GET(self), za); korb_to_mpz(VAL2RAT(bv)->num, zp); korb_to_mpz(VAL2RAT(bv)->den, zq);
        if (UNLIKELY(korb_mp_sgn(zp) == 0)) { korb_mp_clear(za); korb_mp_clear(zp); korb_mp_clear(zq); return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0"); }
        korb_mp_init(prod); korb_mp_init(res); korb_mp_mul(prod, za, zq);   /* den q > 0 (normalized), so cdiv toward +inf is ceil */
        korb_mp_cdiv_q(res, prod, zp);
        RESULT out = korb_big_from_mpz(c, slots, res);
        korb_mp_clear(za); korb_mp_clear(zp); korb_mp_clear(zq); korb_mp_clear(prod); korb_mp_clear(res);
        return out;
    }
    if (KORB_OBJECT_P(bv) || KORB_COMPLEX_P(bv)) {                           /* CRuby's -div(0 - other): the coerce protocol */
        slots[0] = LONG2FIX(0); slots[1] = bv;
        slots[1] = UNWRAP(korb_send(c, slots + 2, korb_intern_lit(c->vm, "-", 1), 0, 1));
        slots[0] = KORB_REF_GET(self);
        slots[0] = UNWRAP(korb_send(c, slots + 2, korb_intern_lit(c->vm, "div", 3), 0, 1));
        return korb_send(c, slots + 1, korb_intern_lit(c->vm, "-@", 2), 0, 0);
    }
    if (UNLIKELY(!KORB_INTEGER_P(bv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, bv));
    if (KORB_BIGNUM_P(KORB_REF_GET(self)) || KORB_BIGNUM_P(bv)) {   /* ceiling division in GMP (no korb_sword_t overflow) */
        korb_mp_t za, zb, zq;
        korb_to_mpz(KORB_REF_GET(self), za); korb_to_mpz(bv, zb);
        if (UNLIKELY(korb_mp_sgn(zb) == 0)) { korb_mp_clear(za); korb_mp_clear(zb); return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0"); }
        korb_mp_init(zq); korb_mp_cdiv_q(zq, za, zb);
        RESULT out = korb_big_from_mpz(c, slots, zq);
        korb_mp_clear(za); korb_mp_clear(zb); korb_mp_clear(zq);
        return out;
    }
    korb_sword_t b = FIX2LONG(bv);
    if (UNLIKELY(b == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    const korb_sword_t cq = -korb_int_fdiv(-SELF_INT, b);   /* ceil = -floor(-a/b) */
    if (UNLIKELY(!FIXABLE(cq))) return korb_intptr_to_val(c, slots, cq);   /* FIXNUM_MIN.ceildiv(-1) */
    return RESULT_OK(LONG2FIX(cq));
}
/* coerce(other) → [other, self] both as Integer, or both Float if other is Float */
static RESULT korb_m_int_coerce(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (FIXNUM_P(o) || KORB_BIGNUM_P(o)) {                /* Integer → [other, self] */
        slots[0] = o; slots[1] = KORB_REF_GET(self);
    } else {                                              /* else (incl. Rational) → [Float(other), Float(self)] */
        double od;
        if (korb_num_to_d(o, &od)) {                     /* Float/Rational → its double */
            slots[0] = UNWRAP(korb_float_new(c, slots, od));
        } else if (KORB_STRING_P(o) || KORB_COMPLEX_P(o)) {   /* "2.5" → Float() parse (ArgumentError if invalid); a Complex → its real part, else RangeError */
            RESULT fr = korb_bi_float(c, slots, a);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            slots[0] = fr.value;
        } else if (KORB_OBJECT_P(o) && (slots[0] = o, korb_responds_to_coerce_p(c, slots + 1, &slots[0], korb_intern_lit(c->vm, "to_f", 4)))) {
            RESULT fr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_f", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            if (UNLIKELY(!KORB_FLOAT_P(fr.value)))           /* #to_f must return a Float (slots[0]=o, re-read after the dispatch's GC) */
                return korb_raise_conv_mismatch(c, slots + 1, slots[0], fr.value, "Float", "to_f");
            slots[0] = fr.value;
        } else {
            return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));   /* rb_Float */
        }
        double sd = 0; (void)korb_num_to_d(KORB_REF_GET(self), &sd);
        slots[1] = UNWRAP(korb_float_new(c, slots + 1, sd));
    }
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref dst = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[1]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_int_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value selfv = KORB_REF_GET(self), o = KORB_SLICE_GET(a, 0);
    if (KORB_INTEGER_P(o)) return RESULT_OK(LONG2FIX(korb_int_cmp(selfv, o)));   /* exact */
    if (KORB_COMPLEX_P(o) && !korb_cpx_real_part(o, &o)) return RESULT_OK(KORB_NIL);
    if (KORB_INTEGER_P(o)) return RESULT_OK(LONG2FIX(korb_int_cmp(selfv, o)));
    if (KORB_RATIONAL_P(o)) return RESULT_OK(LONG2FIX(korb_rat_cmp(selfv, o)));   /* exact: a double loses the low bits near 2**62 */
    double y, x;
    if (!korb_num_to_d(o, &y)) {                            /* coercible object → a, b = o.coerce(self); a <=> b */
        if (KORB_OBJECT_P(o)) { bool h; RESULT cr = korb_try_coerce(c, slots, selfv, &o, "<=>", 0, &h); if (h) return cr; }
        return RESULT_OK(KORB_NIL);                          /* incomparable → nil */
    }
    if (KORB_FLOAT_P(o)) {                                   /* Integer <=> Float: exact (no lossy cast) */
        const int cmp = korb_big_flo_cmp(selfv, y);
        return RESULT_OK(cmp == 2 ? KORB_NIL : LONG2FIX(cmp));
    }
    (void)korb_num_to_d(selfv, &x);
    return RESULT_OK(LONG2FIX((x > y) - (x < y)));
}
static RESULT korb_m_int_to_f(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; double x; (void)korb_num_to_d(KORB_REF_GET(self), &x); return korb_float_new(c, slots, x);
}
static RESULT korb_m_int_quo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_OBJECT_P(KORB_SLICE_GET(a, 0)))) {  /* CRuby's rb_numeric_quo: Rational(self) / other */
        slots[1] = KORB_SLICE_GET(a, 0);
        slots[0] = UNWRAP(korb_rat_new_v(c, slots + 2, KORB_REF_GET(self), LONG2FIX(1)));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "/", 1), 0, 1);
    }
    return korb_rat_arith(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 3);   /* exact division → Rational/Float */
}
static RESULT korb_m_int_to_r(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_rat_new_v(c, slots, KORB_REF_GET(self), LONG2FIX(1));   /* korb_value-based: Bignum-safe */
}
/* Integer#rationalize([eps]) — exact for an integer; eps is ignored, but a 2nd arg is an error. */
static RESULT korb_m_int_rationalize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    return korb_rat_new_v(c, slots, KORB_REF_GET(self), LONG2FIX(1));
}
static RESULT korb_m_int_numerator(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
static RESULT korb_m_int_denominator(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(LONG2FIX(1)); }
/* real-number helpers shared by Integer/Float/Rational: real=self, imaginary=0. */
static RESULT korb_m_num_real(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
static RESULT korb_m_num_imag(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(LONG2FIX(0)); }
/* angle/arg/phase of a real: 0 (Integer) if >= 0, Math::PI (Float) if < 0. */
static RESULT korb_m_num_angle(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; double d;
    if (!korb_num_to_d(KORB_REF_GET(self), &d)) return RESULT_OK(LONG2FIX(0));
    if (d < 0) return korb_float_new(c, slots, 3.141592653589793);
    return RESULT_OK(LONG2FIX(0));
}
static RESULT korb_m_num_real_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_TRUE); }
static RESULT korb_m_lit_false(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_FALSE); }
static RESULT korb_m_lit_nil(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_NIL); }
/* `caller` / `caller_locations`: koruby keeps no walkable file:line call stack, so
 * return an empty Array (as at top level) — unblocks call sites; the backtrace
 * CONTENT specs still fail.  Real backtraces need per-frame line tracking. */
static RESULT korb_m_empty_ary(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self;(void)a; return korb_ary_new(c, slots, 0); }
/* to_c on a real: Complex(self, 0). */
static RESULT korb_m_num_to_c(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_cpx_new(c, slots, KORB_REF_GET(self), LONG2FIX(0)); }
/* polar of a real: [magnitude, angle]. magnitude=abs(self) (same class), angle per korb_m_num_angle. */
static RESULT korb_m_num_polar(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; double d;
    korb_value sv = KORB_REF_GET(self);
    if (!korb_num_to_d(sv, &d)) return korb_raise(c, slots, KORB_E_TYPE, 0, "not a real");
    /* slots[0]=magnitude (abs, class-preserving), slots[1]=angle, slots[2]=result array */
    if (FIXNUM_P(sv)) { korb_sword_t n = FIX2LONG(sv); slots[0] = LONG2FIX(n < 0 ? -n : n); }
    else if (KORB_BIGNUM_P(sv)) { slots[0] = (d < 0) ? UNWRAP(korb_big_neg(c, slots, sv)) : sv; }   /* exact |self| */
    else { slots[0] = UNWRAP(korb_float_new(c, slots, fabs(d))); }
    slots[1] = d < 0 ? UNWRAP(korb_float_new(c, slots + 1, 3.141592653589793)) : LONG2FIX(0);
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref arr = KORB_REF_AT(slots + 2);
    CHECK(korb_ary_push_val(c, slots + 3, arr, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, arr, slots[1]));
    return RESULT_OK(KORB_REF_GET(arr));
}
/* rect/rectangular of a real: [self, 0]. */
static RESULT korb_m_num_rect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = KORB_REF_GET(self);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 2));
    korb_ref arr = KORB_REF_AT(slots + 1);
    CHECK(korb_ary_push_val(c, slots + 2, arr, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 2, arr, LONG2FIX(0)));
    return RESULT_OK(KORB_REF_GET(arr));
}
/* decompose a finite double into exact num/den (reduced); den>0. */
static RESULT korb_flt_to_rat(CTX *c, korb_value *slots, double d) {
    if (UNLIKELY(!isfinite(d))) return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(d) ? "NaN" : (d < 0 ? "-Infinity" : "Infinity"));
    if (d == 0.0) return korb_rat_new(c, slots, 0, 1);
    int e; double m = frexp(d, &e);                    /* d = m * 2^e, m in [0.5,1) */
    korb_sword_t mant = (korb_sword_t)ldexp(m, 53);            /* integer mantissa */
    e -= 53;
    while (e < 0 && !(mant & 1)) { mant >>= 1; e++; }  /* reduced: the denominator is a power of 2 */
    if (e >= 0 && e < 62 - 53) return korb_rat_new(c, slots, mant << e, 1);
    if (e < 0 && -e < 63) return korb_rat_new(c, slots, mant, (korb_sword_t)1 << (-e));   /* 1<<62 still fits int64 */
    korb_mp_t zn, zd;                                   /* beyond 64 bits (1e-20, 1e300): through mpz */
    korb_mp_init_set_si(zn, mant);
    korb_mp_init_set_si(zd, 1);
    if (e >= 0) korb_mp_mul_2exp(zn, zn, (korb_mp_bitcnt_t)e);
    else        korb_mp_mul_2exp(zd, zd, (korb_mp_bitcnt_t)(-e));
    RESULT nr = korb_big_from_mpz(c, slots, zn);
    korb_mp_clear(zn);
    if (UNLIKELY(nr.state != KORB_NORMAL)) { korb_mp_clear(zd); return nr; }
    slots[0] = nr.value;
    RESULT dr = korb_big_from_mpz(c, slots + 1, zd);
    korb_mp_clear(zd);
    if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
    slots[1] = dr.value;
    return korb_rat_new_v(c, slots + 2, slots[0], slots[1]);
}

/* Simplest rational p/q in [a, b] (a <= b), CF-convergent search matching
 * CRuby's nurat_rationalize_internal.  Returns false on non-convergence. */
static bool korb_rationalize_internal(double a, double b, int64_t *restrict pn, int64_t *restrict pd) {
    int64_t p0 = 0, p1 = 1, q0 = 1, q1 = 0;
    for (int i = 0; i < 64; i++) {
        double c = ceil(a);
        if (!isfinite(c) || fabs(c) > 9.0e18) return false;
        if (c < b) { *pn = (int64_t)c * p1 + p0; *pd = (int64_t)c * q1 + q0; return *pd != 0; }
        int64_t k = (int64_t)c - 1;
        int64_t p2 = k * p1 + p0, q2 = k * q1 + q0;
        double bk = b - (double)k, ak = a - (double)k;
        if (ak == 0.0 || bk == 0.0) return false;
        double t = 1.0 / bk;
        b = 1.0 / ak;
        a = t;
        p0 = p1; p1 = p2; q0 = q1; q1 = q2;
    }
    return false;
}
/* Simplest fraction p/q that round-trips to f as a double (CF convergents of f,
 * first convergent reproducing f exactly).  Used by no-arg Float#rationalize. */
static bool korb_flt_simplest_roundtrip(double f, int64_t *restrict pn, int64_t *restrict pd) {
    double af = fabs(f), x = af;
    int64_t hm1 = 1, hm2 = 0, km1 = 0, km2 = 1;
    for (int i = 0; i < 64; i++) {
        double fl = floor(x);
        if (fabs(fl) > 9.0e18) return false;
        int64_t a = (int64_t)fl;
        if (hm1 != 0 && fabs((double)a * (double)hm1) > 9.0e18) return false;
        int64_t h = a * hm1 + hm2, k = a * km1 + km2;
        if (k != 0 && (double)h / (double)k == af) { *pn = f < 0 ? -h : h; *pd = k; return true; }
        double frac = x - fl;
        if (frac == 0.0) { *pn = f < 0 ? -h : h; *pd = (k != 0 ? k : 1); return true; }
        x = 1.0 / frac;
        hm2 = hm1; hm1 = h; km2 = km1; km1 = k;
    }
    return false;
}
