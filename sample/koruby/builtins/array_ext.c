/* koruby — array_ext.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- more Array methods -------------------------------------------------- */

/* String#pack("P"/"p") side table (see context.h korb_vm).  A real pointer to
 * the string bytes would dangle under the moving GC, so we copy the bytes into
 * a malloc'd slot and embed its 1-based index in the packed 8 bytes; unpack
 * recovers them.  The store holds raw byte copies (no korb_values) so it needs no GC
 * root scanning and is unaffected by object motion.  Returns a 1-based index
 * (0 is reserved for nil / "no string"). */
static uint32_t korb_pack_ptr_register(CTX *const c, const korb_value str) {
    struct korb_vm *const vm = c->vm;
    const KorbString *const es = VAL2STR(str);
    const char *const data = korb_str_ptr(es);
    const uint32_t len = es->len;
    korb_value id = korb_oid_find(vm, str);
    if (id == KORB_NIL) id = korb_oid_assign(vm, str);   /* libc only: str stays valid */
    const uint64_t oid = (uint64_t)FIX2LONG(id);
    if (vm->pack_ptr_htcap == 0 || (uint64_t)vm->pack_ptr_count * 2 >= vm->pack_ptr_htcap) {   /* (re)build the oid table */
        const uint32_t ncap = vm->pack_ptr_htcap ? vm->pack_ptr_htcap * 2 : 16;
        uint32_t *const nht = (uint32_t *)calloc(ncap, sizeof(uint32_t));
        if (!nht) { fprintf(stderr, "koruby: pack(P) OOM\n"); abort(); }
        for (uint32_t i = 0; i < vm->pack_ptr_count; i++) {
            uint32_t h = (uint32_t)(vm->pack_ptr_oids[i] >> 3) & (ncap - 1);
            while (nht[h]) h = (h + 1) & (ncap - 1);
            nht[h] = i + 1;
        }
        free(vm->pack_ptr_ht);
        vm->pack_ptr_ht = nht; vm->pack_ptr_htcap = ncap;
    }
    const uint32_t mask = vm->pack_ptr_htcap - 1;
    uint32_t h = (uint32_t)(oid >> 3) & mask;
    while (vm->pack_ptr_ht[h]) {                      /* the same String: same index, bytes as of now (CRuby's pointer sees them) */
        const uint32_t i = vm->pack_ptr_ht[h] - 1;
        if (vm->pack_ptr_oids[i] == oid) {
            char *const copy = (char *)realloc(vm->pack_ptr_bufs[i], len ? len : 1);
            if (!copy) { fprintf(stderr, "koruby: pack(P) OOM\n"); abort(); }
            memcpy(copy, data, len);
            vm->pack_ptr_bufs[i] = copy; vm->pack_ptr_lens[i] = len;
            return i + 1;
        }
        h = (h + 1) & mask;
    }
    if (vm->pack_ptr_count == vm->pack_ptr_cap) {
        const uint32_t ncap = vm->pack_ptr_cap ? vm->pack_ptr_cap * 2 : 8;
        vm->pack_ptr_bufs = (char **)realloc(vm->pack_ptr_bufs, (size_t)ncap * sizeof(char *));
        vm->pack_ptr_lens = (uint32_t *)realloc(vm->pack_ptr_lens, (size_t)ncap * sizeof(uint32_t));
        vm->pack_ptr_oids = (uint64_t *)realloc(vm->pack_ptr_oids, (size_t)ncap * sizeof(uint64_t));
        if (!vm->pack_ptr_bufs || !vm->pack_ptr_lens || !vm->pack_ptr_oids) { fprintf(stderr, "koruby: pack(P) OOM\n"); abort(); }
        vm->pack_ptr_cap = ncap;
    }
    char *const copy = (char *)malloc(len ? len : 1);
    if (!copy) { fprintf(stderr, "koruby: pack(P) OOM\n"); abort(); }
    memcpy(copy, data, len);
    const uint32_t idx = vm->pack_ptr_count++;
    vm->pack_ptr_bufs[idx] = copy;
    vm->pack_ptr_lens[idx] = len;
    vm->pack_ptr_oids[idx] = oid;
    vm->pack_ptr_ht[h] = idx + 1;
    return idx + 1;
}

/* The packed String remembers the indices it carries (internal ivars: a dup keeps them, a
 * String rebuilt from its bytes does not), as CRuby's rb_str_associate */
static RESULT korb_pack_ptr_associate(CTX *const c, korb_value *slots, korb_ref str, const uint64_t lo, const uint64_t hi) {
    CHECK(korb_ivar_set(c, slots, str, ID2SYM(korb_intern_lit(c->vm, "__pack_plo", 10)), LONG2FIX((korb_sword_t)lo)));
    return korb_ivar_set(c, slots, str, ID2SYM(korb_intern_lit(c->vm, "__pack_phi", 10)), LONG2FIX((korb_sword_t)hi));
}
static bool korb_pack_ptr_associated_p(CTX *const c, const korb_value str, const uint64_t idx) {
    const korb_value lo = korb_ivar_get(c, str, ID2SYM(korb_intern_lit(c->vm, "__pack_plo", 10)));
    const korb_value hi = korb_ivar_get(c, str, ID2SYM(korb_intern_lit(c->vm, "__pack_phi", 10)));
    return FIXNUM_P(lo) && FIXNUM_P(hi) && idx >= (uint64_t)FIX2LONG(lo) && idx <= (uint64_t)FIX2LONG(hi);
}
/* Recover the bytes registered by korb_pack_ptr_register; NULL if idx1 is 0 or
 * out of range.  The returned pointer is malloc'd and stable across GC. */
static const char *korb_pack_ptr_lookup(const CTX *const c, const uint64_t idx1, uint32_t *const lenp) {
    const struct korb_vm *const vm = c->vm;
    if (idx1 == 0 || idx1 > vm->pack_ptr_count) return NULL;
    *lenp = vm->pack_ptr_lens[idx1 - 1];
    return vm->pack_ptr_bufs[idx1 - 1];
}

/* 4.1 `x!`/`@!` alignment: the natural alignment of a directive, 0 = not one.
 * The alignment is the directive's native width, which is what CRuby asks the
 * platform for. */
static long korb_pack_align_of(char d) {
    switch (d) {
      case 'C': case 'c':                                             return 1;
      case 'S': case 's': case 'n': case 'v':                         return 2;
      case 'I': case 'i': case 'L': case 'l': case 'N': case 'V':
      case 'F': case 'f': case 'e': case 'g':                         return 4;
      case 'Q': case 'q': case 'J': case 'j': case 'D': case 'd':
      case 'E': case 'G': case 'P': case 'p':                         return 8;
      default:                                                        return 0;
    }
}

/* Array#pack — template engine over a manually-managed byte buffer (so X can
 * truncate).  Supports C/c, x, X, a/A/Z (strings), B/b (bits), H/h (hex),
 * M (quoted-printable), m (base64), u (uuencode), w (BER), P/p (pointer: a
 * 1-based index into the side table above, recoverable by unpack; 0 for nil).
 * No GC alloc happens between fetching elements and emitting bytes, so the bare
 * array pointer stays valid for the whole loop. */
/* Convert a pack element to an integer for a numeric directive: Fixnum, Bignum
 * (low 64 bits), Float (truncated), or an object via #to_int; nil/true/false/
 * String/etc. → TypeError.  May GC (dispatches #to_int); the caller re-reads its
 * array afterwards.  Uses scratch at `sc` (must not overlap the caller's rooted
 * template slot). */
/* A Rational pack element truncates toward zero, as CRuby does (the quotient of
 * num / den; a Bignum num or den keeps the exact value). */
static void korb_pack_rat_trunc(korb_value r, korb_mp_t out) {
    korb_mp_t n, d, rem;
    korb_to_mpz(VAL2RAT(r)->num, n); korb_to_mpz(VAL2RAT(r)->den, d);
    korb_mp_init(rem);
    korb_mp_tdiv_qr(out, rem, n, d);
    korb_mp_clear(n); korb_mp_clear(d); korb_mp_clear(rem);
}
/* CRuby's VALUE_to_float: NaN is the positive quiet NaN; anything beyond FLT_MAX is an Infinity (not rounded down to FLT_MAX) */
static inline float korb_pack_f32(const double d) {
    if (UNLIKELY(isnan(d))) return __builtin_nanf("");
    if (d < -FLT_MAX) return -__builtin_inff();
    if (d <= FLT_MAX) return (float)d;
    return __builtin_inff();
}
/* rb_to_float of a Numeric subclass: its #to_f must give a Float */
static RESULT korb_pack_numeric_to_f(CTX *c, korb_value *sc, korb_value e, double *out) {
    const char *const on = korb_coerce_name(c, e);
    sc[0] = e;
    const RESULT r = korb_check_funcall(c, sc + 1, &e, korb_intern_lit(c->vm, "to_f", 4));   /* the result replaces e */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (r.value == KORB_FALSE) return korb_raise(c, sc, KORB_E_TYPE, 0, "can't convert %s into Float", on);   /* no #to_f */
    if (!KORB_FLOAT_P(e)) return korb_raise(c, sc, KORB_E_TYPE, 0, "can't convert %s into Float (%s#to_f gives %s)", on, on, korb_coerce_name(c, e));
    *out = korb_float_val(e);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_pack_int_val(CTX *c, korb_value *sc, korb_value e, int64_t *out) {
    if (UNLIKELY(KORB_COMPLEX_P(e))) { if (VAL2CPX(e)->im != LONG2FIX(0)) return korb_raise_complex_conv(c, sc, e, "Integer"); e = VAL2CPX(e)->re; }   /* Numeric#to_int: an exact-0 imaginary is its real part */
    if (FIXNUM_P(e)) { *out = FIX2LONG(e); return RESULT_OK(KORB_NIL); }
    if (KORB_FLOAT_P(e)) {
        const double dv = korb_float_val(e);
        if (UNLIKELY(!isfinite(dv)))   /* Integer() of Inf/NaN, as CRuby's rb_to_int */
            return korb_raise(c, sc, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(dv) ? "NaN" : (dv < 0 ? "-Infinity" : "Infinity"));
        if (dv >= -9.2e18 && dv <= 9.2e18) { *out = (int64_t)dv; return RESULT_OK(KORB_NIL); }
        korb_mp_t z; korb_mp_init_set_d(z, dv);   /* beyond int64: the low 64 bits of the Bignum, like the branch below */
        const uint64_t lo = (uint64_t)korb_mp_get_ui(z); *out = (korb_mp_sgn(z) < 0) ? -(int64_t)lo : (int64_t)lo;
        korb_mp_clear(z); return RESULT_OK(KORB_NIL);
    }
    if (KORB_RATIONAL_P(e)) {
        korb_mp_t z; korb_mp_init(z); korb_pack_rat_trunc(e, z);
        const uint64_t lo = (uint64_t)korb_mp_get_ui(z); *out = (korb_mp_sgn(z) < 0) ? -(int64_t)lo : (int64_t)lo;
        korb_mp_clear(z); return RESULT_OK(KORB_NIL);
    }
    if (KORB_BIGNUM_P(e)) { korb_mp_t z; korb_to_mpz(e, z); uint64_t lo = (uint64_t)korb_mp_get_ui(z); *out = (korb_mp_sgn(z) < 0) ? -(int64_t)lo : (int64_t)lo; korb_mp_clear(z); return RESULT_OK(KORB_NIL); }
    if (KORB_OBJECT_P(e) && korb_responds_to_coerce_p(c, sc, &e, korb_intern_lit(c->vm, "to_int", 6))) {
        const char *const on = korb_coerce_name(c, e);   /* interned: survives the dispatch below, unlike `e` */
        sc[0] = e;
        RESULT r = korb_send_impl(c, sc + 1, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (FIXNUM_P(r.value)) { *out = FIX2LONG(r.value); return RESULT_OK(KORB_NIL); }
        if (KORB_BIGNUM_P(r.value)) { korb_mp_t z; korb_to_mpz(r.value, z); uint64_t lo = (uint64_t)korb_mp_get_ui(z); *out = (korb_mp_sgn(z) < 0) ? -(int64_t)lo : (int64_t)lo; korb_mp_clear(z); return RESULT_OK(KORB_NIL); }
        return korb_raise(c, sc, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)", on, on, korb_coerce_name(c, r.value));
    }
    return korb_raise_no_int(c, sc, e);
}
/* Same coercion for the LEB128 directives (r/R), but full precision: the int64
 * path above truncates a Bignum, and pack("r") is specified over any Integer.
 * Initialises `out` only on success (the caller korb_mp_clear's it). */
static RESULT korb_pack_mpz_val(CTX *c, korb_value *sc, korb_value e, korb_mp_t out) {
    if (UNLIKELY(KORB_COMPLEX_P(e))) { if (VAL2CPX(e)->im != LONG2FIX(0)) return korb_raise_complex_conv(c, sc, e, "Integer"); e = VAL2CPX(e)->re; }
    if (FIXNUM_P(e)) { korb_mp_init_set_si(out, (korb_mp_si_t)FIX2LONG(e)); return RESULT_OK(KORB_NIL); }
    if (KORB_BIGNUM_P(e)) { korb_to_mpz(e, out); return RESULT_OK(KORB_NIL); }
    if (KORB_RATIONAL_P(e)) { korb_mp_init(out); korb_pack_rat_trunc(e, out); return RESULT_OK(KORB_NIL); }
    if (KORB_FLOAT_P(e)) {
        const double dv = korb_float_val(e);
        if (UNLIKELY(!isfinite(dv)))                       /* Integer() of Inf/NaN, as CRuby's rb_to_int */
            return korb_raise(c, sc, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(dv) ? "NaN" : (dv < 0 ? "-Infinity" : "Infinity"));
        korb_mp_init_set_d(out, dv);                       /* truncates toward zero */
        return RESULT_OK(KORB_NIL);
    }
    if (KORB_OBJECT_P(e) && korb_responds_to_coerce_p(c, sc, &e, korb_intern_lit(c->vm, "to_int", 6))) {
        const char *const on = korb_coerce_name(c, e);     /* interned: survives the dispatch below */
        sc[0] = e;
        const RESULT r = korb_send_impl(c, sc + 1, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (FIXNUM_P(r.value) || KORB_BIGNUM_P(r.value)) { korb_to_mpz(r.value, out); return RESULT_OK(KORB_NIL); }
        return korb_raise(c, sc, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)", on, on, korb_coerce_name(c, r.value));
    }
    return korb_raise_no_int(c, sc, e);
}
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "korb_m_ary_pack's Fixnum fast path writes little-endian words"
#endif
/* z (>= 0) as 7-bit groups, least significant first, at least `minn` of them: one export, not a shift per group */
static uint8_t *korb_mp_groups7(korb_mp_srcptr z, size_t minn, size_t *const ng) {
    size_t nb = 0;
    uint8_t *const by = korb_mp_sgn(z) ? (uint8_t *)korb_mp_export(NULL, &nb, -1, 1, 0, 0, z) : NULL;
    const size_t nbits = nb * 8;
    size_t n = (nbits + 6) / 7;
    while (n > 0 && nbits > 0) {                         /* drop the high zero groups */
        bool any = false;
        for (size_t k = (n - 1) * 7; k < n * 7 && k < nbits; k++) if ((by[k / 8] >> (k % 8)) & 1) { any = true; break; }
        if (any) break;
        n--;
    }
    if (n < minn) n = minn;
    if (n == 0) n = 1;
    uint8_t *const g = calloc(n, 1);
    if (!g) abort();
    for (size_t k = 0; k < nbits && k < n * 7; k++) if ((by[k / 8] >> (k % 8)) & 1) g[k / 7] |= (uint8_t)(1u << (k % 7));
    free(by);
    *ng = n;
    return g;
}
/* z (initialised) = the 7-bit groups get(0..n), least significant first */
static void korb_mp_from_groups7(korb_mp_ptr z, const unsigned char *const src, const size_t n, const bool reversed) {
    const size_t nb = (n * 7 + 7) / 8;
    uint8_t *const by = calloc(nb ? nb : 1, 1);
    if (!by) abort();
    for (size_t k = 0; k < n * 7; k++) {
        const unsigned char gv = (unsigned char)(src[reversed ? n - 1 - k / 7 : k / 7] & 0x7f);
        if ((gv >> (k % 7)) & 1) by[k / 8] |= (uint8_t)(1u << (k % 8));
    }
    korb_mp_import(z, nb, -1, 1, 0, 0, by);
    free(by);
}
/* EXPERIMENT KWTWIN: `d` when the template is exactly one of E e G g (a float, explicit byte order) in a core encoding, else 0 */
static inline char korb_pack_float1(const korb_value tv) {
    if (!KORB_STRING_P(tv) || VAL2STR(tv)->len != 1 || KORB_STR_ENC(tv) >= KORB_ENC_OTHER_MIN) return 0;
    const char d = korb_str_ptr(VAL2STR(tv))[0];
    return (d == 'E' || d == 'e' || d == 'G' || d == 'g') ? d : 0;
}
/* CRuby's unknown_directive(): the type as itself when printable, else \xNN; the format quoted (rb_str_escape) only when it has unprintable bytes */
static RESULT korb_pack_unknown_directive(CTX *const c, korb_value *const sl, const char *const mode, const unsigned char type, const KorbString *const fmt)
{
    const bool utf8 = KORB_STR_ENC((korb_value)(uintptr_t)fmt) == KORB_ENC_UTF8;
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(fmt);
    const uint32_t n = fmt->len;
    char *const buf = (char *)malloc((size_t)n * 6 + 8), *o = buf;
    bool unprint = false;
    for (uint32_t i = 0; i < n && !unprint;) {
        if (p[i] < 0x20 || p[i] == 0x7f) unprint = true;
        else if (p[i] < 0x80) i++;
        else { const uint32_t l = utf8 ? korb_utf8_valid_len(p + i, n - i) : 0; if (l == 0) unprint = true; else i += l; }
    }
    for (uint32_t i = 0; i < n;) {
        const unsigned char ch = p[i];
        if (!unprint) { *o++ = (char)ch; i++; continue; }
        if (ch >= 0x80) {
            const uint32_t l = utf8 ? korb_utf8_valid_len(p + i, n - i) : 0;
            if (l == 0) { o += sprintf(o, "\\x%02X", ch); i++; } else { memcpy(o, p + i, l); o += l; i += l; }
        } else if (ch >= 0x20 && ch < 0x7f) { *o++ = (char)ch; i++; }
        else {
            const char *e = ch == '\n' ? "\\n" : ch == '\r' ? "\\r" : ch == '\t' ? "\\t" : ch == '\f' ? "\\f" : ch == 0x0b ? "\\v" : ch == 0x08 ? "\\b" : ch == 0x07 ? "\\a" : ch == 0x1b ? "\\e" : ch == 0 ? "\\0" : NULL;
            if (e) o += sprintf(o, "%s", e);
            else if (utf8 && ch != 0x7f) o += sprintf(o, "\\u%04X", ch);
            else o += sprintf(o, "\\x%02X", ch);
            i++;
        }
    }
    *o = '\0';
    char ts[8];
    if (type >= 0x20 && type < 0x7f) { ts[0] = (char)type; ts[1] = '\0'; } else snprintf(ts, sizeof ts, "\\x%02x", type);
    const RESULT r = korb_raise(c, sl, KORB_E_ARGUMENT, 0, "unknown %s directive '%s' in '%s'", mode, ts, buf);
    free(buf);
    return r;
}
/* one modifier (! _ < >) after directive d, in order as CRuby: *errch = the first modifier d may not take, *rng = a second < / > came first */
static void korb_pack_modifier(const char d, const char m, bool *const endian, char *const errch, bool *const rng)
{
    const bool intd = d != '\0' && strchr("sSiIlLqQjJ", d) != NULL;
    if (*errch || *rng) return;
    if (m == '<' || m == '>') { if (!intd) *errch = m; else if (*endian) *rng = true; *endian = true; }
    else if (!intd && !(m == '!' && (d == 'x' || d == '@'))) *errch = m;
}
static RESULT korb_m_ary_pack(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    /* Template lives in slots[0] for the whole call (rooted) so it survives an
     * element #to_str dispatch; self is a rooted korb_ref (GC re-reads it), so
     * `ary`/`t` are re-derived after any coercion.  Arity is -1 so a trailing
     * `buffer:` kwargs Hash can be honoured (pack appends into it, zero-copy). */
    const uint32_t na = KORB_SLICE_LEN(a);
    if (UNLIKELY(na < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");   /* CRuby's pack.rb: pack(fmt, buffer: nil) */
    if (UNLIKELY(na > 2 || (na == 2 && !korb_kwargs_hash_p(KORB_SLICE_GET(a, 1)))))   /* only buffer: may follow the template */
        return korb_raise_argc(c, slots, na, 1, 1);
    slots[0] = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(slots[0]))) {             /* #to_str (a wrong-typed one raises) */
        korb_value tv = slots[0];
        const RESULT cr = korb_coerce_to_str(c, slots + 1, &tv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        slots[0] = tv;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, tv));
    }
    CHECK(korb_str_need_ascii_compat(c, slots + 1, slots[0]));   /* rb_must_asciicompat(fmt) */
    size_t bufbase = 0, bufcut = 0;                      /* bytes already in `buffer:`; how many of its tail @ / X dropped */
    /* CRuby rejects a non-String `buffer:` before packing anything, so check it
     * up front rather than after the directives have had a chance to raise. */
    if (na >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1))) {
        const KorbHash *const kh = VAL2HASH(KORB_SLICE_GET(a, na - 1));
        const int32_t bi = korb_hash_find(kh, ID2SYM(korb_intern_lit(c->vm, "buffer", 6)));
        for (uint32_t k = 0; k < kh->len; k++) {          /* pack(fmt, buffer: nil): any other key, or a bare {} */
            const korb_value kk = korb_hash_pairs(kh)[2 * k];
            if (SYMBOL_P(kk) && kk != ID2SYM(korb_intern_lit(c->vm, "buffer", 6)))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, kk));
        }
        if (kh->len == 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)", na);
        if (bi >= 0 && korb_hash_pairs(kh)[2 * bi + 1] != KORB_NIL) {   /* buffer: nil = no buffer */
            const korb_value bv = korb_hash_pairs(kh)[2 * bi + 1];
            if (UNLIKELY(!KORB_STRING_P(bv)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "buffer must be String, not %s", korb_type_name(bv));
            bufbase = VAL2STR(bv)->len;     /* '@!' aligns the position in the WHOLE output */
        }
    }
    const KorbString *t = VAL2STR(slots[0]);
    const uint32_t tlen0 = t->len;                        /* an element's #to_int may change the format (CRuby raises) */
    const KorbArray *ary = SELF_ARY;
    uint8_t *ob = NULL; size_t olen = 0, ocap = 0;
    #define PK_RESERVE(n) do { if (olen + (size_t)(n) > ocap) { ocap = (olen + (size_t)(n)) * 2 + 64; ob = (uint8_t *)realloc(ob, ocap); if (!ob) { fprintf(stderr, "koruby: pack OOM\n"); abort(); } } } while (0)
    #define PK_PUT(b)     do { PK_RESERVE(1); ob[olen++] = (uint8_t)(b); } while (0)
    #define PK_PUTS(p,n)  do { PK_RESERVE(n); memcpy(ob + olen, (p), (n)); olen += (size_t)(n); } while (0)
    static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t ti = 0, ai = 0;                             /* template / array cursors */
    unsigned enc_state = 1;                              /* 1 = US-ASCII, 2 = UTF-8, 0 = ASCII-8BIT */
    uint64_t ptr_lo = 0, ptr_hi = 0;                     /* P/p side-table indices this call made (unpack checks them) */
    unsigned errtype = 0; const char *errmsg = NULL; char bad = 0; bool has_bad = false;
    char errbuf[128];                                    /* for messages naming the offending type */
    while (ti < t->len) {
        const char d = korb_str_ptr(t)[ti++];
        if (d == ' ' || d == '\t' || d == '\n' || d == '\r' || d == '\v' || d == '\f') continue;
        if (d == '#') { while (ti < t->len && korb_str_ptr(t)[ti] != '\n') ti++; continue; }   /* comment to EOL */
        bool bang = false, force_little = false, force_big = false, endian_seen = false, mrng = false; char bangch = 0, merr = 0;   /* `!`/`_`=native size, `<`=little, `>`=big (any order) */
        while (ti < t->len) {
            const char m = korb_str_ptr(t)[ti];
            if (m == '!' || m == '_') { bang = true; bangch = m; }
            else if (m == '<') force_little = true;
            else if (m == '>') force_big = true;
            else break;
            korb_pack_modifier(d, m, &endian_seen, &merr, &mrng);
            ti++;
        }
        if (merr) { errtype = KORB_E_ARGUMENT; snprintf(errbuf, sizeof errbuf, "'%c' allowed only after types sSiIlLqQjJ", merr); errmsg = errbuf; break; }
        if (mrng) { errtype = KORB_E_RANGE; errmsg = "Can't use both '<' and '>'"; break; }
        /* 4.1: `x!` / `@!` take an alignment — a positive count or a directive
         * whose natural alignment is used.  Consumed here so the `!` check below
         * (which only knows the native-size meaning) does not see it. */
        long align = 0;
        if (bang && bangch == '!' && (d == 'x' || d == '@')) {
            if (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9') {
                while (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9')
                    align = align * 10 + (korb_str_ptr(t)[ti++] - '0');
                if (align <= 0) { errtype = KORB_E_RANGE; errmsg = "invalid alignment"; break; }
            } else {
                if (ti >= t->len) { errtype = KORB_E_ARGUMENT; errmsg = "missing alignment"; break; }
                const char ac = korb_str_ptr(t)[ti];
                align = korb_pack_align_of(ac);
                if (align == 0) {
                    snprintf(errbuf, sizeof errbuf, "unknown alignment directive '%c' in '%.*s'",
                             ac, (int)t->len, korb_str_ptr(t));
                    errtype = KORB_E_ARGUMENT; errmsg = errbuf; break;
                }
                ti++;
            }
            bang = false;
        }
        bool star = false, has_cnt = false; long cnt = 1;
        if (ti < t->len && korb_str_ptr(t)[ti] == '*') { star = true; ti++; }
        else if (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9') {
            has_cnt = true; cnt = 0;
            while (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9') {
                if (__builtin_mul_overflow(cnt, 10L, &cnt) || __builtin_add_overflow(cnt, (long)(korb_str_ptr(t)[ti++] - '0'), &cnt)) { free(ob); return korb_raise(c, slots, KORB_E_RANGE, 0, "pack length too big"); }
            }
        }
        if (cnt > (long)UINT32_MAX) {   /* counts are 32-bit below: a size directive cannot be built (CRuby: LONG_MAX is "too big", else out of memory) */
            if (strchr("xaAZ@", d)) {
                free(ob);
                return cnt == LONG_MAX ? korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string size too big")
                                       : korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
            }
            cnt = (long)UINT32_MAX;
        }
        /* Result encoding, CRuby's enc_info state machine: US-ASCII while every
         * directive is 7-bit-clean (U / M / m / u), UTF-8 if a U appeared, and
         * ASCII-8BIT as soon as any other directive is used. */
        if (enc_state != 0) {
            if (d == 'U') { if (enc_state == 1) enc_state = 2; }
            else if (d != 'M' && d != 'm' && d != 'u') enc_state = 0;
        }
        if (d == 'C' || d == 'c') {
            uint32_t emit = star ? (ary->len - ai) : (uint32_t)cnt;
            if (emit <= ary->len - ai) PK_RESERVE(emit);   /* the common all-Fixnum run writes without per-byte checks */
            for (uint32_t k = 0; k < emit; k++) {
                if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
                korb_value e = korb_ary_ptr(ary)[ai++];
                if (LIKELY(FIXNUM_P(e) && olen < ocap)) { ob[olen++] = (uint8_t)FIX2LONG(e); continue; }
                int64_t b;
                RESULT ir = korb_pack_int_val(c, slots + 2, e, &b);
                if (UNLIKELY(ir.state != KORB_NORMAL)) { free(ob); return ir; }
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }   /* re-read: the #to_int dispatch may have moved BOTH */
                PK_PUT(b & 0xFF);
            }
        } else if (d == 'N' || d == 'n' || d == 'V' || d == 'v' || d == 'L' || d == 'l' ||
                   d == 'S' || d == 's' || d == 'Q' || d == 'q' || d == 'I' || d == 'i' ||
                   d == 'J' || d == 'j') {   /* multi-byte ints (J/j = native intptr = 8-byte LE here) */
            int sz; bool big;
            switch (d) {
                case 'N': sz = 4; big = true;  break;   case 'n': sz = 2; big = true;  break;
                case 'V': sz = 4; big = false; break;   case 'v': sz = 2; big = false; break;
                case 'S': case 's': sz = 2; big = false; break;
                case 'Q': case 'q': case 'J': case 'j': sz = 8; big = false; break;
                default:  sz = (bang && (d == 'L' || d == 'l')) ? 8 : 4; big = false; break;   /* L/l/I/i = 4-byte native; l!/L! = long = 8 */
            }
            if (force_little) big = false;                /* `<` / `>` override endianness */
            if (force_big) big = true;
            uint32_t emit = star ? (ary->len - ai) : (uint32_t)cnt;
            if (emit <= ary->len - ai) PK_RESERVE((size_t)emit * (size_t)sz);   /* see 'C': chunky_png packs N* / V* runs */
            for (uint32_t k = 0; k < emit; k++) {
                if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
                korb_value e = korb_ary_ptr(ary)[ai++];
                if (LIKELY(FIXNUM_P(e) && olen + (size_t)sz <= ocap)) {
                    uint64_t v = (uint64_t)FIX2LONG(e);
                    if (sz == 4) { uint32_t w = big ? __builtin_bswap32((uint32_t)v) : (uint32_t)v; memcpy(ob + olen, &w, 4); }
                    else if (sz == 2) { uint16_t w = big ? __builtin_bswap16((uint16_t)v) : (uint16_t)v; memcpy(ob + olen, &w, 2); }
                    else { if (big) v = __builtin_bswap64(v); memcpy(ob + olen, &v, 8); }
                    olen += (size_t)sz;
                    continue;
                }
                int64_t iv;
                RESULT ir = korb_pack_int_val(c, slots + 2, e, &iv);
                if (UNLIKELY(ir.state != KORB_NORMAL)) { free(ob); return ir; }
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }   /* re-read: the #to_int dispatch may have moved BOTH */
                const uint64_t v = (uint64_t)iv;
                for (int b = 0; b < sz; b++) PK_PUT((v >> (8 * (big ? (sz - 1 - b) : b))) & 0xFF);
            }
        } else if (d == 'e' || d == 'E' || d == 'g' || d == 'G' || d == 'f' || d == 'F' || d == 'd' || d == 'D') {   /* IEEE floats */
            int sz; bool big;
            switch (d) {
                case 'g': sz = 4; big = true;  break;   case 'G': sz = 8; big = true;  break;
                case 'E': sz = 8; big = false; break;   case 'd': case 'D': sz = 8; big = false; break;
                default:  sz = 4; big = false; break;   /* e/f/F = 4-byte little/native */
            }
            uint32_t emit = star ? (ary->len - ai) : (uint32_t)cnt;
            for (uint32_t k = 0; k < emit; k++) {
                if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
                korb_value e = korb_ary_ptr(ary)[ai++];
                double dv;
                if (!korb_num_to_d(e, &dv)) {   /* nil/true/false/String → TypeError */
                    if ((KORB_OBJECT_P(e) && korb_obj_is_numeric(c, e)) || KORB_COMPLEX_P(e)) {   /* a Numeric subclass / Complex: rb_to_float calls #to_f */
                        const RESULT fr = korb_pack_numeric_to_f(c, slots + 2, e, &dv);
                        if (UNLIKELY(fr.state != KORB_NORMAL)) { free(ob); return fr; }
                        ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }
                    } else {
                        snprintf(errbuf, sizeof errbuf, "can't convert %s into Float", korb_coerce_name(c, e));
                        errtype = KORB_E_TYPE; errmsg = errbuf; break;
                    }
                }
                unsigned char tmp[8];
                if (sz == 4) { float f = korb_pack_f32(dv); memcpy(tmp, &f, 4); } else memcpy(tmp, &dv, 8);
                for (int b = 0; b < sz; b++) PK_PUT(tmp[big ? (sz - 1 - b) : b]);
            }
        } else if (d == 'U') {                            /* UTF-8: codepoints → bytes (extended, up to 6) */
            uint32_t emit = star ? (ary->len - ai) : (uint32_t)cnt;
            for (uint32_t k = 0; k < emit; k++) {
                if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
                korb_value e = korb_ary_ptr(ary)[ai++];
                if (KORB_FLOAT_P(e) && (korb_float_val(e) >= 0x1p63 || korb_float_val(e) < -0x1p63) && isfinite(korb_float_val(e))) {   /* the Bignum conversion of a huge Float */
                    errtype = KORB_E_RANGE; errmsg = "bignum too big to convert into 'long'"; break;
                }
                if (KORB_RATIONAL_P(e)) {   /* its truncated Integer, checked as a Bignum is below (no allocation here) */
                    korb_mp_t rz; korb_mp_init(rz); korb_pack_rat_trunc(e, rz);
                    const bool fits = korb_mp_fits_slong_p(rz);   /* a fitting one takes the Fixnum path below */
                    korb_mp_clear(rz);
                    if (!fits) { errtype = KORB_E_RANGE; errmsg = "bignum too big to convert into 'long'"; break; }
                }
                if (KORB_BIGNUM_P(e)) {   /* not wrapped to 64 bits; one past `long` fails the conversion first (CRuby) */
                    errtype = KORB_E_RANGE;
                    errmsg = korb_mp_fits_slong_p(VAL2BIG(e)->z) ? "pack(U): value out of range" : "bignum too big to convert into 'long'";
                    break;
                }
                int64_t cpv = 0; bool wide = false;
                RESULT ir;
                if (LIKELY(FIXNUM_P(e) || KORB_FLOAT_P(e))) ir = korb_pack_int_val(c, slots + 2, e, &cpv);   /* #to_int coercion / TypeError */
                else {   /* an object's #to_int may give a Bignum: RangeError, not its low bits */
                    korb_mp_t z;
                    ir = korb_pack_mpz_val(c, slots + 2, e, z);
                    if (LIKELY(ir.state == KORB_NORMAL)) {
                        if (korb_mp_fits_slong_p(z)) { const uint64_t lo = (uint64_t)korb_mp_get_ui(z); cpv = (korb_mp_sgn(z) < 0) ? -(int64_t)lo : (int64_t)lo; }
                        else wide = true;
                        korb_mp_clear(z);
                    }
                }
                if (UNLIKELY(ir.state != KORB_NORMAL)) { free(ob); return ir; }
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }   /* re-read: the #to_int dispatch may have moved BOTH */
                if (UNLIKELY(wide)) { errtype = KORB_E_RANGE; errmsg = "bignum too big to convert into 'long'"; break; }
                if (cpv < 0 || cpv > 0x7FFFFFFF) { errtype = KORB_E_RANGE; errmsg = "pack(U): value out of range"; break; }
                const uint32_t cp = (uint32_t)cpv;
                if (cp < 0x80) PK_PUT(cp);
                else if (cp < 0x800) { PK_PUT(0xC0 | (cp >> 6)); PK_PUT(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { PK_PUT(0xE0 | (cp >> 12)); PK_PUT(0x80 | ((cp >> 6) & 0x3F)); PK_PUT(0x80 | (cp & 0x3F)); }
                else if (cp < 0x200000) { PK_PUT(0xF0 | (cp >> 18)); PK_PUT(0x80 | ((cp >> 12) & 0x3F)); PK_PUT(0x80 | ((cp >> 6) & 0x3F)); PK_PUT(0x80 | (cp & 0x3F)); }
                else if (cp < 0x4000000) { PK_PUT(0xF8 | (cp >> 24)); PK_PUT(0x80 | ((cp >> 18) & 0x3F)); PK_PUT(0x80 | ((cp >> 12) & 0x3F)); PK_PUT(0x80 | ((cp >> 6) & 0x3F)); PK_PUT(0x80 | (cp & 0x3F)); }
                else { PK_PUT(0xFC | (cp >> 30)); PK_PUT(0x80 | ((cp >> 24) & 0x3F)); PK_PUT(0x80 | ((cp >> 18) & 0x3F)); PK_PUT(0x80 | ((cp >> 12) & 0x3F)); PK_PUT(0x80 | ((cp >> 6) & 0x3F)); PK_PUT(0x80 | (cp & 0x3F)); }
            }
        } else if (d == 'x') {
            if (align) { while (olen % (size_t)align) PK_PUT(0); }   /* `x!N`: pad this pack's output up to N */
            else { uint32_t emit = star ? 0 : (uint32_t)cnt;
                   for (uint32_t k = 0; k < emit; k++) PK_PUT(0); }
        } else if (d == 'X') {                            /* back up cnt bytes (X* → 0) */
            size_t back = star ? 0 : (size_t)cnt;
            if (back > olen) {                            /* past this call's bytes: eat into the `buffer:` String */
                const size_t extra = back - olen;
                if (extra > bufbase - bufcut) { errtype = KORB_E_ARGUMENT; errmsg = "X outside of string"; break; }
                bufcut += extra; olen = 0;
            } else olen -= back;
        } else if (d == '@') {                            /* absolute output position: NUL-fill or truncate (@* → 0) */
            size_t pos = star ? 0 : (size_t)cnt;
            if (align) {                                  /* `@!N`: round the WHOLE output's length up to N */
                const size_t abs = bufbase - bufcut + olen;
                pos = (abs + (size_t)align - 1) / (size_t)align * (size_t)align - (bufbase - bufcut);
            } else if (pos >= bufbase - bufcut) pos -= bufbase - bufcut;   /* @N counts from the start of the `buffer:` String */
            else { bufcut += (bufbase - bufcut) - pos; pos = 0; olen = 0; }
            if (pos > olen) { PK_RESERVE(pos - olen); memset(ob + olen, 0, pos - olen); }
            olen = pos;
        } else if (d == 'w') {                            /* BER-compressed integer (star/count → all/n) */
            uint32_t emit = star ? (ary->len - ai) : (uint32_t)cnt;
            for (uint32_t rr = 0; rr < emit; rr++) {
                if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
                korb_value e = korb_ary_ptr(ary)[ai++];
                if (KORB_FLOAT_P(e) && isfinite(korb_float_val(e))) {   /* a Float is its truncated Integer; beyond int64 that is a Bignum */
                    const double fv = korb_float_val(e);
                    if (fv <= -1.0) { errtype = KORB_E_ARGUMENT; errmsg = "can't compress negative numbers"; break; }
                    if (fv >= 0x1p63) {
                        korb_mp_t fz; korb_mp_init_set_d(fz, fv);
                        size_t n = 0;
                        uint8_t *const g = korb_mp_groups7(fz, 1, &n);
                        while (n) { n--; PK_PUT((uint8_t)(g[n] | (n ? 0x80 : 0))); }
                        free(g); korb_mp_clear(fz);
                        continue;
                    }
                }
                if (KORB_RATIONAL_P(e)) {                      /* its truncated Integer, at full precision */
                    korb_mp_t rz; korb_mp_init(rz); korb_pack_rat_trunc(e, rz);
                    if (korb_mp_sgn(rz) < 0) { korb_mp_clear(rz); errtype = KORB_E_ARGUMENT; errmsg = "can't compress negative numbers"; break; }
                    size_t n = 0;
                    uint8_t *const g = korb_mp_groups7(rz, 1, &n);
                    while (n) { n--; PK_PUT((uint8_t)(g[n] | (n ? 0x80 : 0))); }
                    free(g); korb_mp_clear(rz);
                    continue;
                }
                if (KORB_BIGNUM_P(e)) {                        /* beyond 64 bits: 7-bit groups off the mpz */
                    if (korb_mp_sgn(VAL2BIG(e)->z) < 0) { errtype = KORB_E_ARGUMENT; errmsg = "can't compress negative numbers"; break; }
                    size_t n = 0;
                    uint8_t *const g = korb_mp_groups7(VAL2BIG(e)->z, 1, &n);
                    while (n) { n--; PK_PUT((uint8_t)(g[n] | (n ? 0x80 : 0))); }   /* big-endian, high bit on all but last */
                    free(g);
                    continue;
                }
                int64_t iv;
                if (UNLIKELY(!FIXNUM_P(e) && !KORB_FLOAT_P(e))) {   /* an object's #to_int may give a Bignum: full precision */
                    korb_mp_t z;
                    const RESULT zr = korb_pack_mpz_val(c, slots + 2, e, z);
                    if (UNLIKELY(zr.state != KORB_NORMAL)) { free(ob); return zr; }
                    ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { korb_mp_clear(z); free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }
                    if (korb_mp_sgn(z) < 0) { korb_mp_clear(z); errtype = KORB_E_ARGUMENT; errmsg = "can't compress negative numbers"; break; }
                    size_t n = 0;
                    uint8_t *const g = korb_mp_groups7(z, 1, &n);
                    while (n) { n--; PK_PUT((uint8_t)(g[n] | (n ? 0x80 : 0))); }
                    free(g); korb_mp_clear(z);
                    continue;
                }
                RESULT ir = korb_pack_int_val(c, slots + 2, e, &iv);   /* #to_int; nil/true/false → TypeError */
                if (UNLIKELY(ir.state != KORB_NORMAL)) { free(ob); return ir; }
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }   /* re-read: the #to_int dispatch may have moved BOTH */
                if (iv < 0) { errtype = KORB_E_ARGUMENT; errmsg = "can't compress negative numbers"; break; }
                uint64_t v = (uint64_t)iv;
                uint8_t tmp[16]; int n = 0;
                tmp[n++] = (uint8_t)(v & 0x7f); v >>= 7;
                while (v) { tmp[n++] = (uint8_t)((v & 0x7f) | 0x80); v >>= 7; }
                while (n) PK_PUT(tmp[--n]);                /* big-endian, high bit on all but last */
            }
        } else if (d == 'r' || d == 'R') {                /* LEB128: 'r' signed (SLEB128), 'R' unsigned (ULEB128) */
            const uint32_t emit = star ? (ary->len - ai) : (uint32_t)cnt;
            for (uint32_t rr = 0; rr < emit; rr++) {
                if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
                const korb_value e = korb_ary_ptr(ary)[ai++];
                korb_mp_t z;
                const RESULT ir = korb_pack_mpz_val(c, slots + 2, e, z);
                if (UNLIKELY(ir.state != KORB_NORMAL)) { free(ob); return ir; }
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }   /* re-read: the #to_int dispatch may have moved BOTH */
                const int sgn = korb_mp_sgn(z);
                if (d == 'R' && sgn < 0) {
                    korb_mp_clear(z);
                    errtype = KORB_E_ARGUMENT; errmsg = "can't encode negative numbers in ULEB128"; break;
                }
                /* CRuby sizes the payload from |value| (rb_absint_numwords, 7-bit
                 * words) and, for 'r', adds a sign-extension byte when the top
                 * word has no spare bit — so [-64].pack("r") is "\xc0\x7f", not
                 * the canonical minimal "\x40". */
                korb_mp_t az; korb_mp_init(az); korb_mp_abs(az, z);
                const size_t nbits = (sgn == 0) ? 0 : korb_mp_sizeinbase(az, 2);
                korb_mp_clear(az);
                size_t nw = (nbits + 6) / 7; if (nw == 0) nw = 1;
                const bool signext = (d == 'r' && nbits > 0 && nbits % 7 == 0);
                const size_t start = olen;
                const size_t total = nw + (signext ? 1 : 0);
                if (sgn < 0) {                             /* two's complement over the emitted width */
                    korb_mp_t m; korb_mp_init_set_ui(m, 1);
                    korb_mp_mul_2exp(m, m, (korb_mp_bitcnt_t)(7 * total));
                    korb_mp_add(z, z, m); korb_mp_clear(m);
                }
                size_t ng = 0;
                uint8_t *const g = korb_mp_groups7(z, total, &ng);   /* 7-bit words, little-endian */
                korb_mp_clear(z);
                for (size_t k = 0; k < total; k++) PK_PUT(g[k]);
                free(g);
                for (size_t k = start; k + 1 < olen; k++) ob[k] |= 0x80;   /* continuation bit on all but the last */
            }
        } else if (d == 'P' || d == 'p') {                /* pointer: 1-based side-table index (0 = nil) */
            if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
            korb_value e = korb_ary_ptr(ary)[ai++];
            uint64_t idx = 0;
            if (d == 'P' && KORB_STRING_P(e) && VAL2STR(e)->len < (uint32_t)(has_cnt ? cnt : 1)) {   /* the struct must be that long */
                snprintf(errbuf, sizeof errbuf, "too short buffer for P(%u for %ld)", VAL2STR(e)->len, has_cnt ? cnt : 1L);
                errtype = KORB_E_ARGUMENT; errmsg = errbuf; break;
            }
            if (!KORB_STRING_P(e) && e != KORB_NIL && !korb_responds_to(c, e, korb_intern_lit(c->vm, "to_str", 6))) {   /* StringValue */
                snprintf(errbuf, sizeof errbuf, "no implicit conversion of %s into String", korb_coerce_name(c, e));
                errtype = KORB_E_TYPE; errmsg = errbuf; break;
            }
            if (KORB_STRING_P(e)) {
                idx = korb_pack_ptr_register(c, e);
                if (ptr_lo == 0 || idx < ptr_lo) ptr_lo = idx;   /* a repeated String reuses its index: keep the min..max span */
                if (idx > ptr_hi) ptr_hi = idx;
            }
            for (int k = 0; k < 8; k++) PK_PUT((idx >> (8 * k)) & 0xff);
        } else if (d == 'a' || d == 'A' || d == 'Z' || d == 'B' || d == 'b' || d == 'H' || d == 'h' || d == 'M' || d == 'm' || d == 'u') {
            if (ai >= ary->len) { errtype = KORB_E_ARGUMENT; errmsg = "too few arguments"; break; }
            korb_value e = korb_ary_ptr(ary)[ai++];
            const bool coerce = (d == 'M');   /* only M to_s's its operand; m/u demand a String (#to_str) */
            char cobuf[64]; const char *ed; uint32_t elen;
            if (KORB_STRING_P(e)) { const KorbString *es = VAL2STR(e); ed = korb_str_ptr(es); elen = es->len; }
            else if (e == KORB_NIL && d != 'm' && d != 'u') { ed = ""; elen = 0; }   /* m/u demand a String even for nil */
            else if (coerce && FIXNUM_P(e)) { elen = korb_fmt_int((korb_sword_t)FIX2LONG(e), 10, cobuf); ed = cobuf; }
            else if (coerce && SYMBOL_P(e)) { ed = korb_sym_name(c->vm, SYM2ID(e)); elen = (uint32_t)strlen(ed); }
            else if (coerce && KORB_FLOAT_P(e)) { elen = korb_float_to_s(korb_float_val(e), cobuf); ed = cobuf; }
            else if (coerce && e == KORB_TRUE) { ed = "true"; elen = 4; }
            else if (coerce && e == KORB_FALSE) { ed = "false"; elen = 5; }
            else if (!coerce && KORB_OBJECT_P(e)) {       /* a/A/Z/B/b/H/h: coerce the element via #to_str */
                slots[1] = e;
                if (!korb_responds_to_coerce(c, slots + 2, slots[1], korb_intern_lit(c->vm, "to_str", 6))) {
                    snprintf(errbuf, sizeof errbuf, "no implicit conversion of %s into String", korb_coerce_name(c, slots[1]));
                    free(ob); return korb_raise(c, slots, KORB_E_TYPE, 0, "%s", errbuf);   /* here: the probe may have collected (t) */
                }
                RESULT sr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) { free(ob); return sr; }
                if (UNLIKELY(!KORB_STRING_P(sr.value))) { free(ob); return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str"); }
                slots[1] = sr.value;                      /* root the coerced String; ed used immediately (no GC before emit) */
                ed = korb_str_ptr(VAL2STR(slots[1])); elen = VAL2STR(slots[1])->len;
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }    /* re-read: the dispatch may have moved them */
            }
            else if (coerce) {                            /* M/m/u: coerce any other value via #to_s (Bignum/Array/object) */
                slots[1] = e;
                RESULT sr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) { free(ob); return sr; }
                if (KORB_STRING_P(sr.value)) { slots[1] = sr.value; ed = korb_str_ptr(VAL2STR(slots[1])); elen = VAL2STR(slots[1])->len; }
                else {                                    /* #to_s gave a non-String → the default object representation */
                    char *db = NULL; size_t dsz = 0; FILE *dms = open_memstream(&db, &dsz);
                    if (dms) { korb_fprint_to_s(c, dms, slots[1]); fclose(dms); }   /* slots[1]: `e` went stale in the dispatch */
                    elen = (uint32_t)dsz; if (elen >= sizeof cobuf) elen = sizeof cobuf - 1;
                    memcpy(cobuf, db ? db : "", elen); free(db); ed = cobuf;
                }
                ary = SELF_ARY; t = VAL2STR(slots[0]); if (UNLIKELY(t->len != tlen0)) { free(ob); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "format string modified"); }
            }
            else {
                snprintf(errbuf, sizeof errbuf, "no implicit conversion of %s into String", korb_coerce_name(c, e));
                errtype = KORB_E_TYPE; errmsg = errbuf; break;
            }
            if (d == 'a' || d == 'A') {
                uint32_t want = star ? elen : (uint32_t)cnt;
                const char pad = (d == 'A') ? ' ' : '\0';
                for (uint32_t k = 0; k < want; k++) PK_PUT(k < elen ? ed[k] : pad);
            } else if (d == 'Z') {                        /* 'Z*' appends a NUL; 'Z<n>' is 'a<n>' (take n, NUL-pad) */
                if (star) { PK_PUTS(ed, elen); PK_PUT(0); }
                else { const uint32_t want = (uint32_t)cnt; for (uint32_t k = 0; k < want; k++) PK_PUT(k < elen ? ed[k] : 0); }
            } else if (d == 'B' || d == 'b') {           /* bit string: bit = byte&1 */
                uint32_t nbits = star ? elen : (uint32_t)cnt;
                uint32_t pad = 0;                         /* CRuby: a count past the string adds (excess + 1) / 2 NULs */
                if (nbits > elen) { pad = (nbits - elen + 1) / 2; nbits = elen; }
                unsigned byte = 0, used = 0;
                for (uint32_t k = 0; k < nbits; k++) {
                    const unsigned bit = (unsigned)(ed[k] & 1);
                    if (d == 'B') byte |= bit << (7 - used); else byte |= bit << used;
                    if (++used == 8) { PK_PUT(byte); byte = 0; used = 0; }
                }
                if (used) PK_PUT(byte);                   /* flush partial byte */
                for (uint32_t k = 0; k < pad; k++) PK_PUT(0);
            } else if (d == 'H' || d == 'h') {           /* hex string */
                uint32_t ndig = star ? elen : (uint32_t)cnt;
                unsigned byte = 0, used = 0;
                for (uint32_t k = 0; k < ndig; k++) {
                    const char ch = (k < elen) ? ed[k] : '0';
                    /* CRuby: alpha → ((c & 15) + 9) & 15, anything else → c & 15 */
                    const bool alpha = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
                    const unsigned v = alpha ? (unsigned)((((unsigned)ch & 15u) + 9u) & 15u) : (unsigned)((unsigned)ch & 15u);
                    if (d == 'H') byte |= v << (used ? 0 : 4); else byte |= v << (used ? 4 : 0);
                    if (++used == 2) { PK_PUT(byte); byte = 0; used = 0; }
                }
                if (used) PK_PUT(byte);                   /* flush partial nibble */
            } else if (d == 'M') {                        /* quoted-printable */
                const long wrap = (has_cnt && cnt > 1) ? cnt : 72;   /* CRuby: M<n> (n>=2) → n; 0/1/none → 72 */
                long col = 0; char last = 0;
                static const char HX[] = "0123456789ABCDEF";
                for (uint32_t k = 0; k < elen; k++) {
                    const unsigned char ch = (unsigned char)ed[k];
                    if (ch == '\n') { if (last == ' ' || last == '\t') PK_PUTS("=\n", 2); PK_PUT('\n'); col = 0; last = '\n'; continue; }
                    char enc[3]; int en;
                    if (ch == '=' || ch > 126 || (ch < 32 && ch != '\t')) { en = 3; enc[0] = '='; enc[1] = HX[ch >> 4]; enc[2] = HX[ch & 15]; }
                    else { en = 1; enc[0] = (char)ch; }
                    PK_PUTS(enc, en); col += en; last = enc[en - 1];
                    /* the break comes after the column overflows, so a line can
                     * run to wrap+2 characters (CRuby's qpencode) */
                    if (col > wrap) { PK_PUTS("=\n", 2); col = 0; last = '\n'; }
                }
                if (col > 0) PK_PUTS("=\n", 2);
            } else {                                      /* m (base64) / u (uuencode) */
                /* `m0` = base64 with no line breaks (and no trailing newline);
                 * `m`/`m*`/`m1`/`m2` and `u`/`u*`/`u0`/`u1`/`u2` = 45 bytes per
                 * line; `mN`/`uN` (N>=3) = N. */
                const bool m_nowrap = (d == 'm' && has_cnt && cnt == 0);
                long per;
                if (has_cnt && cnt >= 1 && cnt <= 2) per = 45;
                else if (d == 'u' && has_cnt && cnt == 0) per = 45;
                else per = has_cnt ? cnt : 45;
                if (m_nowrap) per = elen > 0 ? (long)elen : 3;
                else if (d == 'u' && per > 63) per = 63;  /* the length char can say at most 63 */
                else { per = (per / 3) * 3; if (per < 3) per = 3; }
                if (elen == 0) { /* empty → no output (both m and u) */ }
                for (uint32_t off = 0; off < elen; off += (uint32_t)per) {
                    uint32_t end = off + (uint32_t)per; if (end > elen) end = elen;
                    if (d == 'u') PK_PUT((end - off) + 0x20);   /* uuencode line-length char */
                    for (uint32_t i = off; i < end; i += 3) {
                        uint32_t n = end - i;
                        unsigned b0 = (unsigned char)ed[i], b1 = n > 1 ? (unsigned char)ed[i + 1] : 0, b2 = n > 2 ? (unsigned char)ed[i + 2] : 0;
                        unsigned v0 = b0 >> 2, v1 = ((b0 & 3) << 4) | (b1 >> 4), v2 = ((b1 & 15) << 2) | (b2 >> 6), v3 = b2 & 0x3f;
                        if (d == 'm') {
                            PK_PUT(B64[v0]); PK_PUT(B64[v1]);
                            PK_PUT(n > 1 ? B64[v2] : '='); PK_PUT(n > 2 ? B64[v3] : '=');
                        } else {
                            PK_PUT(v0 ? v0 + 0x20 : '`'); PK_PUT(v1 ? v1 + 0x20 : '`');
                            PK_PUT(v2 ? v2 + 0x20 : '`'); PK_PUT(v3 ? v3 + 0x20 : '`');
                        }
                    }
                    if (!m_nowrap) PK_PUT('\n');             /* m0 emits no line break */
                }
            }
        } else if (d == '%') {
            errtype = KORB_E_ARGUMENT; errmsg = "% is not supported"; break;
        } else {
            bad = d; has_bad = true; break;
        }
        if (errmsg) break;
    }
    if (errmsg || has_bad) {
        if (olen > 0 && na >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1))) {   /* CRuby packs into `buffer:` as it goes: what came before the failure stays */
            const KorbHash *const kh = VAL2HASH(KORB_SLICE_GET(a, na - 1));
            const int32_t bi = korb_hash_find(kh, ID2SYM(korb_intern_lit(c->vm, "buffer", 6)));
            const korb_value bv = bi >= 0 ? korb_hash_pairs(kh)[2 * bi + 1] : KORB_NIL;
            if (KORB_STRING_P(bv) && !(((const AroObjectHeader *)(uintptr_t)bv)->flags & KORB_FL_FROZEN)) {
                slots[1] = bv;
                if (bufcut > 0 && VAL2STR(slots[1])->len > bufbase - bufcut) korb_str_set_len(VAL2STR(slots[1]), (uint32_t)(bufbase - bufcut));
                const RESULT ar = korb_str_cat(c, slots + 2, KORB_REF_AT(&slots[1]), (const char *)ob, (uint32_t)olen);
                if (UNLIKELY(ar.state != KORB_NORMAL)) { free(ob); return ar; }
            }
        }
        free(ob);
        if (errmsg) return korb_raise(c, slots, errtype, 0, "%s", errmsg);
        return korb_pack_unknown_directive(c, slots + 1, "pack", (unsigned char)bad, VAL2STR(slots[0]));
    }
    /* `buffer:` keyword (trailing kwargs Hash) → append the packed bytes into the
     * given String and return it, instead of allocating a fresh result. */
    if (na >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1))) {
        const KorbHash *kh = VAL2HASH(KORB_SLICE_GET(a, na - 1));
        const int32_t bi = korb_hash_find(kh, ID2SYM(korb_intern_lit(c->vm, "buffer", 6)));
        if (bi >= 0 && korb_hash_pairs(kh)[2 * bi + 1] != KORB_NIL) {
            slots[1] = korb_hash_pairs(kh)[2 * bi + 1];                 /* root the buffer String across the cat's GC */
            if (UNLIKELY(!KORB_STRING_P(slots[1]))) { free(ob); return korb_raise(c, slots, KORB_E_TYPE, 0, "buffer must be String, not %s", korb_type_name(slots[1])); }
            if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)slots[1])->flags & KORB_FL_FROZEN)) {
                if (((const AroObjectHeader *)(uintptr_t)slots[1])->flags & KORB_FL_CHILLED) {   /* a literal: warn and unfreeze, as <<  does */
                    const RESULT fr = korb_unchill(c, slots + 2, slots[1]);
                    if (UNLIKELY(fr.state != KORB_NORMAL)) { free(ob); return fr; }
                    t = VAL2STR(slots[0]);                        /* the warning may have moved the template */
                } else {
                    free(ob);
                    return korb_raise_frozen(c, slots, slots[1]);   /* CRuby: can't modify frozen String: "x" */
                }
            }
            if (bufcut > 0) {                                     /* @ / X went back into the buffer: drop what they passed over */
                KorbString *const bs = VAL2STR(slots[1]);
                if (bs->len > bufbase - bufcut) korb_str_set_len(bs, (uint32_t)(bufbase - bufcut));
            }
            const size_t skip = 0;
            RESULT ar = korb_str_cat(c, slots + 2, KORB_REF_AT(&slots[1]), ob ? (const char *)ob + skip : "", (uint32_t)(olen - skip));
            free(ob);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
            if (enc_state != 0) KORB_STR_ENC_SET(slots[1], enc_state == 2 ? KORB_ENC_UTF8 : KORB_ENC_USASCII);
            if (UNLIKELY(ptr_lo != 0)) CHECK(korb_pack_ptr_associate(c, slots + 2, KORB_REF_AT(&slots[1]), ptr_lo, ptr_hi));
            return RESULT_OK(slots[1]);
        }
    }
    RESULT r = korb_str_new(c, slots, ob ? (const char *)ob : "", (uint32_t)olen);
    free(ob);
    /* Result encoding follows the directives used: U alone yields UTF-8, the
     * 7-bit encoders (M/m/u) US-ASCII, everything else ASCII-8BIT (CRuby). */
    if (LIKELY(r.state == KORB_NORMAL))
        KORB_STR_ENC_SET(r.value, enc_state == 2 ? KORB_ENC_UTF8
                                : enc_state == 1 ? KORB_ENC_USASCII : KORB_ENC_BINARY);
    if (UNLIKELY(ptr_lo != 0) && r.state == KORB_NORMAL) {
        slots[0] = r.value;
        CHECK(korb_pack_ptr_associate(c, slots + 1, KORB_REF_AT(&slots[0]), ptr_lo, ptr_hi));
        r.value = slots[0];
    }
    return r;
    #undef PK_RESERVE
    #undef PK_PUT
    #undef PK_PUTS
}

/* String#unpack — a/A/Z (strings), x (skip), C/c (byte), J/j/Q/q (8-byte LE int),
 * P/p (pointer deref → nil, meaningless under a moving GC).  Unknown directives
 * push nil rather than raise.  slots[0]=template, slots[1]=subject (both re-read
 * after each result push, which may move them). */
/* The numeric directives pad with nil when the data runs short, `reps` times (CRuby: rb_ary_resize → rb_ary_modify_expand). */
static RESULT korb_unpack_room(CTX *const c, korb_value *const slots, const korb_ref res, const long reps)
{
    const long len = (long)VAL2ARY(KORB_REF_GET(res))->len;
    if (UNLIKELY(reps >= LONG_MAX / 8 - len)) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, " size too big");
    if (UNLIKELY(reps > (long)INT32_MAX - len))   /* koruby's array length is 32-bit: CRuby would try to allocate it */
        return korb_raise_nested(c, slots + 3, "Object", "NoMemoryError", "failed to allocate memory");
    return RESULT_OK(KORB_NIL);
}
/* one: String#unpack1 — stops at the first value and drops the nil padding of a short input (CRuby's UNPACK_1) */
static RESULT korb_unpack_impl(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const bool one) {
    #define PAD_NIL() do { if (!one) CHECK(korb_ary_push_val(c, slots + 3, res, KORB_NIL)); } while (0)
    uint32_t na = KORB_SLICE_LEN(a);
    if (UNLIKELY(na < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    if (UNLIKELY(na >= 2 && (na > 2 || !korb_kwargs_hash_p(KORB_SLICE_GET(a, 1)))))   /* unpack(fmt, offset: 0): a second positional is an error */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)", na);
    slots[0] = KORB_SLICE_GET(a, 0);                    /* template (rooted across the coercion) */
    if (UNLIKELY(!KORB_STRING_P(slots[0]))) {            /* coerce the template via #to_str (as pack does) */
        if (KORB_OBJECT_P(slots[0]) && korb_responds_to_coerce(c, slots + 1, slots[0], korb_intern_lit(c->vm, "to_str", 6))) {
            const RESULT sr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            slots[0] = sr.value;
        }
        if (UNLIKELY(!KORB_STRING_P(slots[0])))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    CHECK(korb_str_need_ascii_compat(c, slots + 1, slots[0]));   /* rb_must_asciicompat(fmt) */
    long off = 0;                                        /* optional offset: keyword */
    if (na >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1))) {
        const KorbHash *h = VAL2HASH(KORB_SLICE_GET(a, na - 1));
        const int32_t oi = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "offset", 6)));
        for (uint32_t k = 0; k < h->len; k++) {          /* only offset: is a keyword */
            const korb_value kk = korb_hash_pairs(h)[2 * k];
            if (kk != ID2SYM(korb_intern_lit(c->vm, "offset", 6)))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, kk));
        }
        if (oi >= 0) {
            korb_value ov = korb_hash_pairs(h)[2 * oi + 1];
            korb_sword_t ox = 0;
            if (UNLIKELY(!korb_to_index(ov, &ox))) {             /* a Float truncates (NUM2LONG) */
                const char *const tn = korb_coerce_name(c, ov);   /* before #to_int can move it */
                CHECK(korb_coerce_to_int_pub(c, slots + 1, &ov));   /* runs Ruby: template / subject are re-read from slots / self below */
                if (UNLIKELY(!korb_to_index(ov, &ox)))
                    return KORB_BIGNUM_P(ov) ? korb_raise_no_int(c, slots + 1, ov)
                                             : korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", tn);
            }
            off = (long)ox;
            if (off < 0) off += (long)VAL2STR(KORB_REF_GET(self))->len;   /* 4.1: counts from the end */
            if (UNLIKELY(off < 0 || off > (long)VAL2STR(KORB_REF_GET(self))->len))   /* (uint32_t)2**40 would wrap to 0 */
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "offset outside of string");
        }
    }
    slots[1] = KORB_REF_GET(self);                      /* subject */
    slots[2] = UNWRAP(korb_ary_new(c, slots + 3, 0));    /* result */
    korb_ref res = KORB_REF_AT(&slots[2]);
    uint32_t ti = 0, si = (uint32_t)off;
    while (ti < VAL2STR(slots[0])->len) {
        if (one && VAL2ARY(KORB_REF_GET(res))->len > 0) break;
        const KorbString *t = VAL2STR(slots[0]);
        const char d = korb_str_ptr(t)[ti++];
        if (d == ' ' || d == '\t' || d == '\n' || d == '\r' || d == '\v' || d == '\f') continue;
        if (d == '#') {                                   /* comment: to the newline (or the end) */
            while (ti < t->len && korb_str_ptr(t)[ti] != '\n') ti++;
            continue;
        }
        bool bang = false, force_little = false, force_big = false, endian_seen = false, mrng = false;   /* `!`/`_`=native size, `<`/`>`=endianness */
        char merr = 0, bangch = 0;
        while (ti < t->len) {
            const char m = korb_str_ptr(t)[ti];
            if (m == '!' || m == '_') { bang = true; bangch = m; }
            else if (m == '<') force_little = true;
            else if (m == '>') force_big = true;
            else break;
            korb_pack_modifier(d, m, &endian_seen, &merr, &mrng);
            ti++;
        }
        if (merr) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "'%c' allowed only after types sSiIlLqQjJ", merr);
        if (mrng) return korb_raise(c, slots + 3, KORB_E_RANGE, 0, "Can't use both '<' and '>'");
        long align = 0;                                  /* 4.1 `x!`/`@!` alignment (see korb_pack_align_of) */
        if (bang && bangch == '!' && (d == 'x' || d == '@')) {
            if (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9') {
                while (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9')
                    align = align * 10 + (korb_str_ptr(t)[ti++] - '0');
                if (UNLIKELY(align <= 0)) return korb_raise(c, slots + 3, KORB_E_RANGE, 0, "invalid alignment");
            } else {
                if (UNLIKELY(ti >= t->len)) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "missing alignment");
                const char ac = korb_str_ptr(t)[ti];
                align = korb_pack_align_of(ac);
                if (UNLIKELY(align == 0))
                    return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "unknown alignment directive '%c' in '%.*s'",
                                      ac, (int)t->len, korb_str_ptr(t));
                ti++;
            }
            bang = false;
        }
        bool star = false, ucnt = false; long cnt = (d == '@') ? 0 : 1;   /* a bare '@' means position 0 (CRuby) */
        long cnt_big = 0;                                   /* the written count when it exceeds 32 bits (cnt is clamped below) */
        if (ti < t->len && korb_str_ptr(t)[ti] == '*') { star = true; ti++; }
        else if (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9') {
            ucnt = true;
            cnt = 0;
            while (ti < t->len && korb_str_ptr(t)[ti] >= '0' && korb_str_ptr(t)[ti] <= '9') {
                if (__builtin_mul_overflow(cnt, 10L, &cnt) || __builtin_add_overflow(cnt, (long)(korb_str_ptr(t)[ti++] - '0'), &cnt)) return korb_raise(c, slots + 3, KORB_E_RANGE, 0, "pack length too big");
            }
            if (cnt > (long)UINT32_MAX) { cnt_big = cnt; cnt = (long)UINT32_MAX; }   /* counts are 32-bit below; past the string is the same */
        }
        if (one && !star && d != '\0' && strchr("CcSsIiLlQqJjNnVvEeGgFfDdUw", d)) { if (cnt > 1) cnt = 1; cnt_big = 0; }   /* the first value is all unpack1 reads */
        const uint32_t slen = VAL2STR(slots[1])->len;
        if (d == 'a' || d == 'A' || d == 'Z') {          /* string slice (one value) */
            const uint32_t avail = slen - si;
            uint32_t take = star ? avail : ((uint32_t)cnt < avail ? (uint32_t)cnt : avail);
            uint32_t vlen = take;
            if (d == 'Z') {
                for (uint32_t k = 0; k < take; k++) if (korb_str_ptr(VAL2STR(slots[1]))[si + k] == '\0') { vlen = k; break; }
                /* 'Z*' consumes the NUL too, so the next Z* starts after it */
                if (star && vlen < take) take = vlen + 1;
            } else if (d == 'A') {
                while (vlen > 0) { const char ch = korb_str_ptr(VAL2STR(slots[1]))[si + vlen - 1]; if (ch == ' ' || ch == '\0') vlen--; else break; }
            }
            KorbString *r = korb_str_alloc(c, slots + 3, vlen);   /* may move slots[0..2] */
            memcpy(korb_str_ptr_w(r), korb_str_ptr(VAL2STR(slots[1])) + si, vlen);   /* re-read subject */
            slots[3] = (korb_value)r;
            KORB_STR_ENC_SET(slots[3], KORB_ENC_BINARY);          /* a/A/Z yield ASCII-8BIT */
            CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            si += take;
        } else if (d == 'x') {                            /* skip bytes forward (no value) */
            uint32_t skip = star ? (slen - si) : (uint32_t)cnt;
            if (align) {                                 /* aligned from where this unpack started (offset:) */
                const uint32_t rel = si - (uint32_t)off;
                skip = (uint32_t)((rel + (uint32_t)align - 1) / (uint32_t)align * (uint32_t)align) - rel;
            }
            if (UNLIKELY(si + skip > slen)) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "x outside of string");
            si += skip;
        } else if (d == 'X') {                            /* move the read index back (no value) */
            const uint32_t back = star ? (slen - si) : (uint32_t)cnt;   /* '*' = the bytes left, as CRuby */
            if (UNLIKELY(back > si)) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "X outside of string");
            si -= back;
        } else if (d == '@') {                            /* absolute read index (no value) */
            const uint32_t pos = align ? (si + (uint32_t)align - 1) / (uint32_t)align * (uint32_t)align   /* '@!' from the String's start, 'x!' from offset: */
                                       : (star ? (slen - si) : (uint32_t)cnt);
            if (UNLIKELY(pos > slen || (!ucnt && !star && !align && slen == 0 && ti >= VAL2STR(slots[0])->len)))   /* a trailing bare @ on "" (observed: "C@C" on "" does not raise) */
                return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "@ outside of string");
            si = pos;
        } else if (d == 'C' || d == 'c') {                /* unsigned / signed byte */
            const long reps = star ? (long)(slen - si) : cnt;
            CHECK(korb_unpack_room(c, slots, res, cnt_big > 0 && !star ? cnt_big : reps));
            for (long r = 0; r < reps; r++) {
                if (si >= VAL2STR(slots[1])->len) { PAD_NIL(); continue; }
                int b = (unsigned char)korb_str_ptr(VAL2STR(slots[1]))[si++];
                CHECK(korb_ary_push_val(c, slots + 3, res, LONG2FIX(d == 'c' ? (int8_t)b : b)));
            }
        } else if (d == 'J' || d == 'j' || d == 'Q' || d == 'q') {   /* 8-byte int (J/Q unsigned, j/q signed); < > override */
            const bool sgn = (d == 'j' || d == 'q'), big = force_big;
            const long reps = star ? (long)((slen - si) / 8) : cnt;
            CHECK(korb_unpack_room(c, slots, res, cnt_big > 0 && !star ? cnt_big : reps));
            for (long r = 0; r < reps; r++) {
                const KorbString *s0 = VAL2STR(slots[1]);
                if (si + 8 > s0->len) { PAD_NIL(); continue; }   /* nothing consumed: a later directive may still fit (CRuby) */
                uint64_t v = 0;
                for (int k = 0; k < 8; k++) { const KorbString *s = VAL2STR(slots[1]); v |= (uint64_t)(unsigned char)korb_str_ptr(s)[si + k] << (8 * (big ? (7 - k) : k)); }
                si += 8;
                if (!sgn && (v >> 63)) {                  /* unsigned 64 > INT64_MAX → Bignum */
                    korb_mp_t z; korb_mp_init_set_ui(z, (korb_mp_ui_t)v); RESULT br = korb_big_from_mpz(c, slots + 4, z); korb_mp_clear(z);
                    if (UNLIKELY(br.state != KORB_NORMAL)) return br;
                    CHECK(korb_ary_push_val(c, slots + 3, res, br.value));
                } else
                { slots[4] = UNWRAP(korb_intptr_to_val(c, slots + 4, (korb_sword_t)(int64_t)v)); CHECK(korb_ary_push_val(c, slots + 3, res, slots[4])); }
            }
        } else if (d == 'U') {                            /* UTF-8 codepoints */
            for (long r = 0; (star || r < cnt); r++) {
                const KorbString *s = VAL2STR(slots[1]);
                if (si >= s->len) break;                  /* nothing left: CRuby stops, no nil padding */
                const unsigned char b0 = (unsigned char)korb_str_ptr(s)[si];
                /* CRuby pack.c utf8_to_uv: the extended 5 / 6-byte forms up to 0x7fffffff */
                static const uint32_t lim[7] = { 0x0, 0x80, 0x800, 0x10000, 0x200000, 0x4000000, 0x80000000u };
                uint32_t cp; int len;
                if (b0 < 0x80)                { cp = b0;        len = 1; }
                else if ((b0 & 0xE0) == 0xC0) { cp = b0 & 0x1F; len = 2; }
                else if ((b0 & 0xF0) == 0xE0) { cp = b0 & 0x0F; len = 3; }
                else if ((b0 & 0xF8) == 0xF0) { cp = b0 & 0x07; len = 4; }
                else if ((b0 & 0xFC) == 0xF8) { cp = b0 & 0x03; len = 5; }
                else if ((b0 & 0xFE) == 0xFC) { cp = b0 & 0x01; len = 6; }
                else return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "malformed UTF-8 character");   /* continuation / 0xFE / 0xFF lead */
                if (UNLIKELY(si + (uint32_t)len > s->len))                /* truncated sequence */
                    return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0,
                                      "malformed UTF-8 character (expected %d bytes, given %u bytes)",
                                      len, s->len - si);
                for (int k = 1; k < len; k++) {
                    const unsigned char bk = (unsigned char)korb_str_ptr(s)[si + k];
                    if (UNLIKELY((bk & 0xC0) != 0x80)) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "malformed UTF-8 character");
                    cp = (cp << 6) | (bk & 0x3F);
                }
                if (UNLIKELY(cp < lim[len - 1])) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "redundant UTF-8 sequence");
                si += (uint32_t)len;
                CHECK(korb_ary_push_val(c, slots + 3, res, LONG2FIX((korb_sword_t)cp)));
            }
        } else if (d == 'u') {                            /* uuencode decode (one value, consumes rest) */
            const KorbString *s = VAL2STR(slots[1]);
            const char *const sp = korb_str_ptr(s);
            const uint32_t send = s->len, cap = (uint32_t)(((uint64_t)(send - si) * 3) / 4);   /* pack.c sizes the result this way */
            unsigned char *const out = malloc((size_t)cap + 4);
            uint32_t olen = 0, k = si, total = 0;
            #define UU_CH(ch) ((unsigned char)(ch) >= ' ' && (unsigned char)(ch) < 'a')
            while (k < send && (unsigned char)sp[k] > ' ' && (unsigned char)sp[k] < 'a') {   /* pack.c's 'u' loop */
                uint32_t len = ((unsigned char)sp[k++] - ' ') & 077;
                total += len;
                if (total > cap) { len -= total - cap; total = cap; }
                while (len > 0) {
                    const uint32_t mlen = len > 3 ? 3 : len;
                    int q[4];
                    for (int j = 0; j < 4; j++) q[j] = (k < send && UU_CH(sp[k])) ? (((unsigned char)sp[k++] - ' ') & 077) : 0;
                    const unsigned char hunk[3] = {
                        (unsigned char)(q[0] << 2 | q[1] >> 4), (unsigned char)(q[1] << 4 | q[2] >> 2), (unsigned char)(q[2] << 6 | q[3]),
                    };
                    memcpy(out + olen, hunk, mlen); olen += mlen; len -= mlen;
                }
                if (k < send && sp[k] != '\r' && sp[k] != '\n') k++;   /* a checksum byte */
                if (k < send && sp[k] == '\r') k++;
                if (k < send && sp[k] == '\n') k++;
            }
            #undef UU_CH
            KorbString *r = korb_str_alloc(c, slots + 3, olen);   /* may move slots; out is libc-stable */
            memcpy(korb_str_ptr_w(r), out, olen); free(out);
            slots[3] = (korb_value)r;
            KORB_STR_ENC_SET(slots[3], KORB_ENC_BINARY);
            CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            si = k;
        } else if (d == 'P' || d == 'p') {                /* pointer: recover bytes via side table */
            uint64_t idx = 0;
            if (si + 8 > VAL2STR(slots[1])->len) continue;   /* fewer than a pointer's bytes left: nothing, nothing consumed (CRuby) */
            for (int k = 0; k < 8; k++) { idx |= (uint64_t)(unsigned char)korb_str_ptr(VAL2STR(slots[1]))[si] << (8 * k); si++; }
            uint32_t plen = 0;
            if (idx != 0 && !korb_pack_ptr_associated_p(c, slots[1], idx))
                return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "no associated pointer");
            const char *const pd = korb_pack_ptr_lookup(c, idx, &plen);   /* malloc'd, stable across GC */
            if (!pd) { CHECK(korb_ary_push_val(c, slots + 3, res, KORB_NIL)); }
            else {
                /* 'P' takes cnt bytes (the count is a length; '*' → all); 'p' is
                 * a NUL-terminated pointer → the whole string. */
                const uint32_t take = (d == 'p' || star) ? plen : ((uint32_t)cnt < plen ? (uint32_t)cnt : plen);
                KorbString *r = korb_str_alloc(c, slots + 3, take);       /* may move slots */
                memcpy(korb_str_ptr_w(r), pd, take);
                slots[3] = (korb_value)r;
                CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            }
        } else if (d == 'N' || d == 'n' || d == 'V' || d == 'v') {   /* endian unsigned int (N/n=big, V/v=little) */
            const int sz = (d == 'N' || d == 'V') ? 4 : 2;
            const bool big = (d == 'N' || d == 'n');
            const long reps = star ? (long)((slen - si) / sz) : cnt;
            CHECK(korb_unpack_room(c, slots, res, cnt_big > 0 && !star ? cnt_big : reps));
            for (long r = 0; r < reps; r++) {
                const KorbString *s = VAL2STR(slots[1]);
                if (si + (uint32_t)sz > s->len) { PAD_NIL(); continue; }
                uint32_t v = 0;
                for (int k = 0; k < sz; k++) v |= (uint32_t)(unsigned char)korb_str_ptr(s)[si + k] << (8 * (big ? (sz - 1 - k) : k));
                si += (uint32_t)sz;
                CHECK(korb_ary_push_val(c, slots + 3, res, LONG2FIX((korb_sword_t)v)));
            }
        } else if (d == 'S' || d == 's' || d == 'L' || d == 'l' || d == 'I' || d == 'i') {   /* native-endian int (S/L/I unsigned, s/l/i signed); < > override, ! _ = native long size */
            const int sz = (d == 'S' || d == 's') ? 2 : ((bang && (d == 'L' || d == 'l')) ? 8 : 4);
            const bool sgn = (d == 's' || d == 'l' || d == 'i');
            const bool big = force_big;                  /* default little (native x86); `>` = big */
            (void)force_little;
            const long reps = star ? (long)((slen - si) / sz) : cnt;
            CHECK(korb_unpack_room(c, slots, res, cnt_big > 0 && !star ? cnt_big : reps));
            for (long r = 0; r < reps; r++) {
                const KorbString *s = VAL2STR(slots[1]);
                if (si + (uint32_t)sz > s->len) { PAD_NIL(); continue; }
                uint64_t v = 0;
                for (int k = 0; k < sz; k++) v |= (uint64_t)(unsigned char)korb_str_ptr(s)[si + k] << (8 * (big ? (sz - 1 - k) : k));
                si += (uint32_t)sz;
                if (sz < 8) {                            /* 2/4 bytes always fit a Fixnum */
                    const korb_sword_t iv = sgn ? (sz == 2 ? (korb_sword_t)(int16_t)v : (korb_sword_t)(int32_t)v) : (korb_sword_t)v;
                    CHECK(korb_ary_push_val(c, slots + 3, res, LONG2FIX(iv)));
                }
                else if (!sgn && (v >> 63)) {            /* unsigned 64 > INT64_MAX → Bignum */
                    korb_mp_t z; korb_mp_init_set_ui(z, (korb_mp_ui_t)v); RESULT br = korb_big_from_mpz(c, slots + 4, z); korb_mp_clear(z);
                    if (UNLIKELY(br.state != KORB_NORMAL)) return br;
                    CHECK(korb_ary_push_val(c, slots + 3, res, br.value));
                }
                else {                                   /* signed 64, or unsigned that fits: promote past Fixnum if needed */
                    slots[4] = UNWRAP(korb_intptr_to_val(c, slots + 4, (korb_sword_t)(int64_t)v));
                    CHECK(korb_ary_push_val(c, slots + 3, res, slots[4]));
                }
            }
        } else if (d == 'e' || d == 'E' || d == 'g' || d == 'G' || d == 'f' || d == 'F' || d == 'd' || d == 'D') {   /* IEEE float (e/E=little, g/G=big, f/F/d/D=native; e/g/f/F=32, rest=64) */
            const int sz = (d == 'e' || d == 'g' || d == 'f' || d == 'F') ? 4 : 8;
            const bool big = (d == 'g' || d == 'G');
            const long reps = star ? (long)((slen - si) / sz) : cnt;
            CHECK(korb_unpack_room(c, slots, res, cnt_big > 0 && !star ? cnt_big : reps));
            for (long r = 0; r < reps; r++) {
                const KorbString *s = VAL2STR(slots[1]);
                if (si + (uint32_t)sz > s->len) { PAD_NIL(); continue; }
                unsigned char tmp[8];
                for (int k = 0; k < sz; k++) tmp[k] = (unsigned char)korb_str_ptr(s)[si + (big ? (sz - 1 - k) : k)];   /* → native (LE) order */
                si += (uint32_t)sz;
                double dv; if (sz == 4) { float f; memcpy(&f, tmp, 4); dv = (double)f; } else memcpy(&dv, tmp, 8);
                slots[3] = UNWRAP(korb_float_new(c, slots + 3, dv));
                CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            }
        } else if (d == 'r' || d == 'R') {                /* LEB128: 'r' signed (SLEB128), 'R' unsigned (ULEB128) */
            long reps = star ? (long)(slen - si) : cnt;
            uint32_t s0 = si;
            while (reps > 0 && si < VAL2STR(slots[1])->len) {
                if ((unsigned char)korb_str_ptr(VAL2STR(slots[1]))[si] & 0x80) { si++; continue; }
                si++;
                /* 7-bit words, little-endian; 'r' sign-extends from the last one.
                 * No allocation until the push, so the byte reads stay valid. */
                korb_mp_t z; korb_mp_init(z);
                korb_mp_from_groups7(z, (const unsigned char *)korb_str_ptr(VAL2STR(slots[1])) + s0, si - s0, false);
                if (d == 'r' && ((unsigned char)korb_str_ptr(VAL2STR(slots[1]))[si - 1] & 0x40)) {
                    korb_mp_t m; korb_mp_init_set_ui(m, 1);
                    korb_mp_mul_2exp(m, m, (korb_mp_bitcnt_t)(7 * (si - s0)));
                    korb_mp_sub(z, z, m); korb_mp_clear(m);
                }
                const RESULT br = korb_big_from_mpz(c, slots + 4, z);   /* may GC: si/s0 are indices */
                korb_mp_clear(z);
                if (UNLIKELY(br.state != KORB_NORMAL)) return br;
                CHECK(korb_ary_push_val(c, slots + 3, res, br.value));
                reps--; s0 = si;
            }
            if (!star) {                                  /* a trailing incomplete run, then the unread values, are nil (CRuby) */
                if (s0 != si && reps > 0) { PAD_NIL(); reps--; }
                while (reps-- > 0) PAD_NIL();
            }
        } else if (d == '^') {                            /* the offset the last decode ended at; count / '*' are ignored */
            CHECK(korb_ary_push_val(c, slots + 3, res, LONG2FIX((korb_sword_t)si)));
        } else if (d == 'w') {                            /* BER compressed integer */
            for (long r = 0; (star || r < cnt); r++) {
                const KorbString *s = VAL2STR(slots[1]);
                if (si >= s->len) break;
                uint64_t v = 0;
                bool big = false;
                korb_mp_t z;
                const uint32_t s0 = si;
                bool done = false;
                while (si < s->len) {
                    const unsigned char b = (unsigned char)korb_str_ptr(s)[si++];
                    if (!big && (v >> 57)) big = true;     /* 7 more bits would overflow: the run goes through one import */
                    if (!big) v = (v << 7) | (uint64_t)(b & 0x7f);
                    if (!(b & 0x80)) { done = true; break; }
                }
                if (!done) break;                          /* an unterminated tail is dropped (CRuby) */
                if (big) { korb_mp_init(z); korb_mp_from_groups7(z, (const unsigned char *)korb_str_ptr(s) + s0, si - s0, true); }
                if (!big && v <= (uint64_t)FIXNUM_MAX) CHECK(korb_ary_push_val(c, slots + 3, res, LONG2FIX((korb_sword_t)v)));
                else {
                    if (!big) { korb_mp_init(z); korb_mp_set_ui(z, v); }
                    const RESULT br = korb_big_from_mpz(c, slots + 4, z);
                    korb_mp_clear(z);
                    if (UNLIKELY(br.state != KORB_NORMAL)) return br;
                    slots[4] = br.value;
                    CHECK(korb_ary_push_val(c, slots + 5, res, slots[4]));
                }
            }
        } else if (d == 'b' || d == 'B') {                /* bit string (b=LSB-first, B=MSB-first) */
            const uint32_t avail = (VAL2STR(slots[1])->len - si) * 8;
            const uint32_t nbits = star ? avail : ((uint32_t)cnt < avail ? (uint32_t)cnt : avail);
            KorbString *r = korb_str_alloc(c, slots + 3, nbits);   /* may move slots */
            const KorbString *s = VAL2STR(slots[1]);              /* re-read */
            for (uint32_t k = 0; k < nbits; k++) {
                const unsigned char byte = (unsigned char)korb_str_ptr(s)[si + k / 8];
                const int bit = (d == 'B') ? ((byte >> (7 - (k % 8))) & 1) : ((byte >> (k % 8)) & 1);
                korb_str_ptr_w(r)[k] = (char)('0' + bit);
            }
            korb_str_set_len(r, nbits); korb_str_ptr_w(r)[nbits] = '\0';
            slots[3] = (korb_value)r;
            KORB_STR_ENC_SET(slots[3], KORB_ENC_USASCII);         /* bit strings are US-ASCII */
            CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            si += (nbits + 7) / 8;
        } else if (d == 'h' || d == 'H') {                /* hex string (h=low-nibble-first, H=high-first) */
            const uint32_t avail = (VAL2STR(slots[1])->len - si) * 2;
            const uint32_t nnib = star ? avail : ((uint32_t)cnt < avail ? (uint32_t)cnt : avail);
            KorbString *r = korb_str_alloc(c, slots + 3, nnib);   /* may move slots */
            const KorbString *s = VAL2STR(slots[1]);              /* re-read */
            for (uint32_t k = 0; k < nnib; k++) {
                const unsigned char byte = (unsigned char)korb_str_ptr(s)[si + k / 2];
                const int nib = (d == 'H') ? ((k % 2 == 0) ? (byte >> 4) : (byte & 0xF))
                                           : ((k % 2 == 0) ? (byte & 0xF) : (byte >> 4));
                korb_str_ptr_w(r)[k] = "0123456789abcdef"[nib];
            }
            korb_str_set_len(r, nnib); korb_str_ptr_w(r)[nnib] = '\0';
            slots[3] = (korb_value)r;
            KORB_STR_ENC_SET(slots[3], KORB_ENC_USASCII);         /* hex strings are US-ASCII */
            CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            si += (nnib + 1) / 2;
        } else if (d == 'm') {                            /* base64 decode (one value, consumes rest) */
            /* "m0" is the STRICT form: no line breaks, no stray characters and
             * the padding must be exact (Base64.strict_decode64 relies on it). */
            const bool strict = ucnt && cnt == 0;
            const KorbString *s = VAL2STR(slots[1]);
            unsigned char *const out = malloc((size_t)(s->len - si) * 3 / 4 + 4);
            uint32_t olen = 0; int quad[4], qn = 0;
            bool bad = false, padded = false;
            for (uint32_t k = si; k < s->len; k++) {
                const int ch = (unsigned char)korb_str_ptr(s)[k];
                int v;
                if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
                else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
                else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
                else if (ch == '+') v = 62;
                else if (ch == '/') v = 63;
                else if (ch == '=') {
                    if (!strict) { if (qn < 2) continue; break; }   /* CRuby skips an '=' before the 3rd char of a unit; later it ends the data */
                    padded = true;
                    if (qn < 2) { bad = true; break; }     /* "=" / "a=" is not a unit */
                    /* the rest must be padding only, and the unit must be complete */
                    uint32_t pad = 0;
                    for (uint32_t j = k; j < s->len; j++) {
                        if (korb_str_ptr(s)[j] != '=') { bad = true; break; }
                        pad++;
                    }
                    if (bad || pad != (uint32_t)(4 - qn)) bad = true;
                    break;
                }
                else if (strict) { bad = true; break; }    /* newline / junk */
                else continue;                            /* lenient: skip newlines / non-base64 */
                if (padded) { bad = true; break; }
                quad[qn++] = v;
                if (qn == 4) { out[olen++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4)); out[olen++] = (unsigned char)((quad[1] << 4) | (quad[2] >> 2)); out[olen++] = (unsigned char)((quad[2] << 6) | quad[3]); qn = 0; }
            }
            if (strict && !bad && qn != 0 && !padded) bad = true;   /* unpadded tail */
            /* a partial unit's unused low bits must be zero ("AB==" / "AAB=") */
            if (strict && !bad && ((qn == 2 && (quad[1] & 0x0F)) || (qn == 3 && (quad[2] & 0x03)))) bad = true;
            if (bad) { free(out); return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid base64"); }
            if (qn >= 2) { out[olen++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4)); if (qn >= 3) out[olen++] = (unsigned char)((quad[1] << 4) | (quad[2] >> 2)); }
            KorbString *r = korb_str_alloc(c, slots + 3, olen);   /* may move slots; out is libc-stable */
            memcpy(korb_str_ptr_w(r), out, olen); free(out);
            slots[3] = (korb_value)r;
            KORB_STR_ENC_SET(slots[3], KORB_ENC_BINARY);          /* decoded payload is ASCII-8BIT */
            CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            si = VAL2STR(slots[1])->len;
        } else if (d == 'M') {                            /* quoted-printable decode (count/`*` ignored) */
            const KorbString *s = VAL2STR(slots[1]);
            unsigned char *const out = malloc((size_t)(s->len - si) + 4);
            /* CRuby's qpdecode: an escape that does not decode stops it, and the rest from that '=' is kept as is */
            #define KORB_HEXV(x) ((x) >= '0' && (x) <= '9' ? (x) - '0' : (x) >= 'A' && (x) <= 'F' ? (x) - 'A' + 10 : (x) >= 'a' && (x) <= 'f' ? (x) - 'a' + 10 : -1)
            const char *const qp = korb_str_ptr(s);
            uint32_t olen = 0, k = si, ss = si;
            while (k < s->len) {
                if (qp[k] == '=') {
                    if (++k == s->len) break;
                    if (k + 1 < s->len && qp[k] == '\r' && qp[k + 1] == '\n') k++;
                    if (qp[k] != '\n') {
                        const int hi = KORB_HEXV((unsigned char)qp[k]);
                        if (hi < 0 || ++k == s->len) break;
                        const int lo = KORB_HEXV((unsigned char)qp[k]);
                        if (lo < 0) break;
                        out[olen++] = (unsigned char)(hi * 16 + lo);
                    }
                } else out[olen++] = (unsigned char)qp[k];
                k++;
                ss = k;
            }
            #undef KORB_HEXV
            memcpy(out + olen, qp + ss, s->len - ss); olen += s->len - ss;
            KorbString *r = korb_str_alloc(c, slots + 3, olen);   /* may move slots; out is libc-stable */
            memcpy(korb_str_ptr_w(r), out, olen); free(out);
            slots[3] = (korb_value)r;
            KORB_STR_ENC_SET(slots[3], KORB_ENC_BINARY);          /* decoded payload is ASCII-8BIT */
            CHECK(korb_ary_push_val(c, slots + 4, res, slots[3]));
            si = VAL2STR(slots[1])->len;
        } else {                                          /* unknown directive → ArgumentError (CRuby) */
            const KorbString *tt = VAL2STR(slots[0]);
            if (d == '%') return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "%% is not supported");
            return korb_pack_unknown_directive(c, slots + 3, "unpack", (unsigned char)d, tt);
        }
    }
    return RESULT_OK(KORB_REF_GET(res));
    #undef PAD_NIL
}
static RESULT korb_m_str_unpack(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_unpack_impl(c, slots, self, a, false);
}
/* String#unpack1(template) — the first value of unpack (or nil). */
/* String#unpack with a block yields each value instead (CRuby), and returns nil. */
static RESULT korb_m_str_unpack_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block == NULL) return korb_m_str_unpack(c, slots, self, a);
    const korb_value tv = KORB_SLICE_GET(a, 0);          /* nil is only padding for a short input, which a block does not get — unless p/P made it */
    const bool ptrs = !KORB_STRING_P(tv) || memchr(korb_str_ptr(VAL2STR(tv)), 'p', VAL2STR(tv)->len) || memchr(korb_str_ptr(VAL2STR(tv)), 'P', VAL2STR(tv)->len);
    const uint32_t slen0 = VAL2STR(KORB_REF_GET(self))->len, flen0 = KORB_STRING_P(tv) ? VAL2STR(tv)->len : 0;
    slots[2] = tv;                                       /* the format, rooted across the yields */
    slots[0] = UNWRAP(korb_m_str_unpack(c, slots + 3, self, a));
    for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i++) {
        if (i > 0 && KORB_STRING_P(slots[2]) && VAL2STR(slots[2])->len != flen0)
            return korb_raise(c, slots + 3, KORB_E_RUNTIME, 0, "format string modified");
        if (i > 0 && VAL2STR(KORB_REF_GET(self))->len != slen0)
            return korb_raise(c, slots + 3, KORB_E_RUNTIME, 0, "string modified");
        slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[i];
        if (slots[1] == KORB_NIL && !ptrs) continue;
        CHECK(korb_block_yield(c, slots + 3, block, def_env, &slots[1], 1, cself));
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_str_unpack1(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    RESULT r = korb_unpack_impl(c, slots, self, a, true);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    const KorbArray *arr = VAL2ARY(r.value);
    return RESULT_OK(arr->len > 0 ? korb_ary_ptr(arr)[0] : KORB_NIL);
}
/* EXPERIMENT KWTWIN: the general bodies read their keyword from a trailing Hash: { name: v } after the template */
static RESULT korb_pack_kw_hash(CTX *c, korb_value *slots, korb_slice a, const char *name, size_t nlen) {
    slots[0] = KORB_SLICE_GET(a, 0);
    slots[1] = UNWRAP(korb_hash_new(c, slots + 2, 1));
    slots[2] = ID2SYM(korb_intern_lit(c->vm, name, nlen));
    slots[3] = KORB_SLICE_GET(a, 1);   /* staged as korb_kw_hashify does */
    const RESULT r = korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), slots[3]);
    ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_KWARGS;   /* korb_m_ary_pack accepts only a kwargs Hash after the template */
    return r;
}
/* String#unpack1(fmt, offset: v) as (fmt, v) — korb_send_kw's twin call: the keyword arrives as a positional, so the
 * call builds no Hash; one float at an in-range offset needs no result Array either (protoboeuf) */
static RESULT korb_m_str_unpack1_off(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value ov = KORB_SLICE_GET(a, 1);
    if (LIKELY(FIXNUM_P(ov))) {
        const char d = korb_pack_float1(KORB_SLICE_GET(a, 0));
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));
        const korb_sword_t off = FIX2LONG(ov);
        const uint32_t sz = (d == 'E' || d == 'G') ? 8 : 4;
        if (d && off >= 0 && (uint64_t)off + sz <= s->len) {   /* a negative / short offset: the general path decides */
            unsigned char tmp[8];
            const unsigned char *const p = (const unsigned char *)korb_str_ptr(s) + off;
            for (uint32_t k = 0; k < sz; k++) tmp[k] = p[(d == 'G' || d == 'g') ? sz - 1 - k : k];
            double dv;
            if (sz == 4) { float f; memcpy(&f, tmp, 4); dv = (double)f; } else memcpy(&dv, tmp, 8);
            return korb_float_new(c, slots, dv);
        }
        if (off == 0) return korb_m_str_unpack1(c, slots, self, KORB_SLICE_MAKE(a.p, 1));
    }
    CHECK(korb_pack_kw_hash(c, slots, a, "offset", 6));
    return korb_m_str_unpack1(c, slots + 2, self, KORB_SLICE_MAKE(&slots[0], 2));
}
/* Array#pack(fmt, buffer: v) as (fmt, v): nil = no buffer; one float into a binary buffer is appended in place
 * (protoboeuf-encode) */
static RESULT korb_m_ary_pack_buf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value bv = KORB_SLICE_GET(a, 1);
    if (bv == KORB_NIL) return korb_m_ary_pack(c, slots, self, KORB_SLICE_MAKE(a.p, 1));
    const char d = korb_pack_float1(KORB_SLICE_GET(a, 0));
    const KorbArray *const ary = SELF_ARY;
    if (d && ary->len == 1 && KORB_FLOAT_P(korb_ary_ptr(ary)[0]) && KORB_STRING_P(bv) && KORB_STR_ENC(bv) == KORB_ENC_BINARY &&
        !(((const AroObjectHeader *)(uintptr_t)bv)->flags & KORB_FL_FROZEN)) {
        const double dv = korb_float_val(korb_ary_ptr(ary)[0]);
        const int sz = (d == 'E' || d == 'G') ? 8 : 4;
        unsigned char tmp[8], out[8];
        if (sz == 4) { const float f = korb_pack_f32(dv); memcpy(tmp, &f, 4); } else memcpy(tmp, &dv, 8);
        for (int k = 0; k < sz; k++) out[k] = tmp[(d == 'G' || d == 'g') ? sz - 1 - k : k];
        CHECK(korb_str_cat(c, slots, KORB_REF_AT(&a.p[1]), (const char *)out, (uint32_t)sz));
        return RESULT_OK(KORB_SLICE_GET(a, 1));
    }
    CHECK(korb_pack_kw_hash(c, slots, a, "buffer", 6));
    return korb_m_ary_pack(c, slots + 2, self, KORB_SLICE_MAKE(&slots[0], 2));
}
/* EXPERIMENT KWTWIN (korb_send_kw): the body of C method m that takes its one keyword `kw` as a positional, or NULL */
korb_method_fn korb_kw1_twin(struct korb_vm *vm, const struct korb_method *m, uint32_t kw) {
    if (m->kind != KORB_METHOD_CFUNC || m->uses_block) return NULL;
    if (m->rfn == korb_m_str_unpack1 && kw == korb_intern_lit(vm, "offset", 6)) return korb_m_str_unpack1_off;
    if (m->rfn == korb_m_ary_pack && kw == korb_intern_lit(vm, "buffer", 6)) return korb_m_ary_pack_buf;
    return NULL;
}

static RESULT korb_m_ary_take(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t n;
    if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));   /* #to_int; NaN / Inf / Bignum are RangeError */
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "attempt to take negative size");
    uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
    if (n > (korb_sword_t)len) n = (korb_sword_t)len;   /* clamp before narrowing */
    return korb_ary_subseq_ro(c, slots, self, 0, (uint32_t)n);
}
/* Array#sample([n][, random:]) — CRuby-exact via the MT19937 generator.
 * sample (no arg): one random element.  sample(n), n<=10: CRuby's rnds[] +
 * sorted-insertion distinct-index algorithm (bit-exact).  n>10: copy + partial
 * Fisher-Yates (random but not CRuby-bit-exact). */
/* shuffle / sample: the positional count, the trailing options Hash checked as CRuby's keywords (only random:) */
static RESULT korb_rand_opts_argc(CTX *c, korb_value *slots, korb_slice a, uint32_t *npos) {
    uint32_t n = KORB_SLICE_LEN(a);
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) {
        slots[0] = KORB_SLICE_GET(a, n - 1);
        const korb_value rk = ID2SYM(korb_intern_lit(c->vm, "random", 6));
        char msg[256]; uint32_t o = 0, bad = 0;
        for (uint32_t i = 0; i < VAL2HASH(slots[0])->len; i++) {
            const korb_value k = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i];
            if (k == rk) continue;
            slots[1] = k;
            const RESULT ir = korb_send(c, slots + 2, korb_intern_lit(c->vm, "inspect", 7), 0, 0);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
            const KorbString *const is = VAL2STR(ir.value);
            const int w = snprintf(msg + o, sizeof msg - o, "%s%.*s", bad++ ? ", " : "", (int)is->len, korb_str_ptr(is));
            if (w > 0 && (uint32_t)w < sizeof msg - o) o += (uint32_t)w;
        }
        if (bad) return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "unknown keyword%s: %s", bad > 1 ? "s" : "", msg);
        n--;
    }
    *npos = n;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_sample(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t argc;
    CHECK(korb_rand_opts_argc(c, slots, a, &argc));   /* random: kwargs */
    KORB_ARGC_CHECK(c, slots, argc, 0, 1);
    if (argc == 0) {   /* one random element */
        const uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
        if (len == 0) return RESULT_OK(KORB_NIL);
        uint32_t idx; CHECK(korb_rand_upto(c, slots, a, len - 1, &idx));
        /* re-read self after #rand: it may have run Ruby that shrank the array (CRuby: nil past the end) */
        if (idx >= VAL2ARY(KORB_REF_GET(self))->len) return RESULT_OK(KORB_NIL);
        return RESULT_OK(korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[idx]);
    }
    korb_sword_t n;
    if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n)))   /* count: NUM2LONG (#to_int, Bignum → RangeError) */
        CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative sample number");
    const uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;   /* after #to_int, which may resize self */
    if (n > (korb_sword_t)len) n = (korb_sword_t)len;   /* clamp before narrowing */
    if (n == 0) return korb_ary_new(c, slots, 0);

    if (n <= 10) {
        /* CRuby ary_sample n<=10: draw all randoms FIRST (alloc would move the
         * rng buffer), then build distinct indices, then materialize. */
        long rnds[10], idx[10], sorted[10];
        for (korb_sword_t i = 0; i < n; i++) { uint32_t rv; CHECK(korb_rand_upto(c, slots, a, (uint32_t)(len - i - 1), &rv)); rnds[i] = (long)rv; }
        {   /* #rand may have run Ruby that shrank the array: CRuby answers [] for a draw past the new end */
            const uint32_t nl = VAL2ARY(KORB_REF_GET(self))->len;
            if (nl < len) for (korb_sword_t i = 0; i < n; i++) if (rnds[i] >= (long)nl) return korb_ary_new(c, slots, 0);
        }
        sorted[0] = idx[0] = rnds[0];
        for (korb_sword_t i = 1; i < n; i++) {
            long k = rnds[i], j;
            for (j = 0; j < i; ++j) { if (k < sorted[j]) break; ++k; }
            memmove(&sorted[j+1], &sorted[j], sizeof(sorted[0]) * (size_t)(i - j));
            sorted[j] = idx[i] = k;
        }
        const RESULT rr = korb_ary_new(c, slots, (uint32_t)n);   /* may GC; self re-read below */
        if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
        slots[0] = rr.value;
        korb_ref dst = KORB_REF_AT(&slots[0]);
        for (korb_sword_t i = 0; i < n; i++) {
            const KorbArray *const src = VAL2ARY(KORB_REF_GET(self));   /* re-read: the push may GC */
            if (UNLIKELY(idx[i] >= (long)src->len)) return korb_ary_new(c, slots + 1, 0);
            CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(src)[idx[i]]));
        }
        return RESULT_OK(KORB_REF_GET(dst));
    }
    /* n>10: copy then partial Fisher-Yates (random, not CRuby-bit-exact). */
    const RESULT cp = korb_ary_subseq(c, slots, self, 0, len);
    if (UNLIKELY(cp.state != KORB_NORMAL)) return cp;
    slots[0] = cp.value;
    for (korb_sword_t i = 0; i < n; i++) {
        uint32_t rj; CHECK(korb_rand_upto(c, slots + 1, a, (uint32_t)(len - i - 1), &rj));   /* slots+1: keep the copy at slots[0] */
        const uint32_t j = i + rj;
        korb_value *const it_d = korb_ary_ptr(VAL2ARY(slots[0]));   /* re-read after any #rand GC */
        const korb_value t = it_d[i]; it_d[i] = it_d[j]; it_d[j] = t;
    }
    VAL2ARY(slots[0])->len = (uint32_t)n;
    return RESULT_OK(slots[0]);
}
/* Array#shuffle([random:]) — CRuby-exact Fisher-Yates over a copy, driven by the
 * MT19937 generator (the `random:` kwarg's Random, else the default). */
static RESULT korb_m_ary_shuffle(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t argc;
    CHECK(korb_rand_opts_argc(c, slots, a, &argc));
    KORB_ARGC_CHECK(c, slots, argc, 0, 0);
    const uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
    const RESULT cp = korb_ary_subseq(c, slots, self, 0, len);   /* copy (may GC) */
    if (UNLIKELY(cp.state != KORB_NORMAL)) return cp;
    slots[0] = cp.value;                                          /* root the copy */
    for (uint32_t i = len; i > 1; i--) {                          /* j in [0, i-1]; swap (i-1, j) */
        uint32_t j; CHECK(korb_rand_upto(c, slots + 1, a, i - 1, &j));   /* slots+1: keep the copy at slots[0] */
        korb_value *const it_d = korb_ary_ptr(VAL2ARY(slots[0]));      /* re-read after any #rand GC */
        const korb_value t = it_d[i - 1]; it_d[i - 1] = it_d[j]; it_d[j] = t;
    }
    return RESULT_OK(slots[0]);
}
static RESULT korb_m_ary_shuffle_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t argc;
    CHECK(korb_rand_opts_argc(c, slots, a, &argc));
    KORB_ARGC_CHECK(c, slots, argc, 0, 0);
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
    for (uint32_t i = len; i > 1; i--) {                          /* in-place Fisher-Yates */
        uint32_t j; CHECK(korb_rand_upto(c, slots, a, i - 1, &j));
        if (UNLIKELY(VAL2ARY(KORB_REF_GET(self))->len != len))     /* #rand ran Ruby that resized it */
            return korb_raise(c, slots, KORB_E_RUNTIME, 0, "modified during shuffle");
        korb_value *const it_d = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)));   /* re-read after any #rand GC */
        const korb_value t = it_d[i - 1]; it_d[i - 1] = it_d[j]; it_d[j] = t;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_drop(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t n;
    if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));   /* #to_int; NaN / Inf / Bignum are RangeError */
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "attempt to drop negative size");
    uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
    if (n > (korb_sword_t)len) n = (korb_sword_t)len;   /* clamp before narrowing */
    return korb_ary_subseq_ro(c, slots, self, (uint32_t)n, len - (uint32_t)n);
}
static RESULT korb_m_ary_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    /* Two passes: collect the survivors (dispatching a user element's #== is
     * GC-unsafe against in-place compaction, so build a fresh `kept` array first,
     * then copy it back with no intervening dispatch). */
    korb_kwargs_unmark(KORB_SLICE_GET(a, 0));           /* positional: given to #== and yielded */
    slots[0] = KORB_SLICE_GET(a, 0);                    /* needle (rooted) */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 3, VAL2ARY(KORB_REF_GET(self))->len));   /* survivors (rooted) */
    slots[2] = KORB_NIL;                                 /* last deleted element (rooted) */
    bool found = false;
    const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        bool eq;
        if (korb_eq_send_p_(eqr, e, slots[0])) {   /* user #== → dispatch element == needle */
            slots[3] = e; slots[4] = slots[0];
            RESULT r = korb_send_impl(c, slots + 5, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            eq = KORB_TRUTHY(r.value);
            e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* re-read after the (GC-capable) dispatch */
        } else {
            eq = (e == slots[0] || korb_value_eq(e, slots[0]));   /* rb_equal: the same object is equal (a shared NaN) */
        }
        if (eq) { slots[2] = e; found = true; }
        else CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), e));
    }
    if (!found) {
        if (block != NULL) return korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
        return RESULT_OK(KORB_NIL);
    }
    KORB_CHECK_FROZEN(c, slots + 3, KORB_REF_GET(self));    /* it would modify → FrozenError if frozen */
    KorbArray *const ary = VAL2ARY(KORB_REF_GET(self));
    const KorbArray *const kept = VAL2ARY(slots[1]);
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);                   /* copy survivors back in place (no dispatch → GC-safe) */
    for (uint32_t i = 0; i < kept->len; i++)      ARO_STORE(c, it, &it_d[i], korb_ary_ptr(kept)[i]);
    for (uint32_t i = kept->len; i < ary->len; i++) ARO_STORE(c, it, &it_d[i], KORB_NIL);
    ary->len = kept->len;
    return RESULT_OK(slots[2]);
}
static RESULT korb_m_ary_delete_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value iv = KORB_SLICE_GET(a, 0);
    korb_sword_t i;
    if (!korb_to_index(iv, &i)) {                        /* coerce index via #to_int */
        RESULT cr = korb_coerce_to_int(c, slots, &iv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(iv, &i)) return korb_raise_no_int(c, slots, iv);
    }
    const KorbArray *const ary0 = VAL2ARY(KORB_REF_GET(self));   /* re-read after possible dispatch */
    if (i < 0) i += ary0->len;
    if (i < 0 || (uintptr_t)i >= (uintptr_t)ary0->len) return RESULT_OK(KORB_NIL);   /* an index past the end is nil even when frozen (rb_ary_delete_at) */
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    KorbArray *const ary = VAL2ARY(KORB_REF_GET(self));
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
    korb_value removed = it_d[i];
    if (i == 0 && korb_ary_deque_ok(ary)) { korb_ary_drop_front(c, ary, 1); return RESULT_OK(removed); }   /* ARYDEQUE, as shift */
    for (uint32_t r = (uint32_t)i; r + 1 < ary->len; r++) ARO_STORE(c, it, &it_d[r], it_d[r + 1]);
    ary->len--; ARO_STORE(c, it, &it_d[ary->len], KORB_NIL);
    return RESULT_OK(removed);
}
static RESULT korb_m_ary_rindex(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    int32_t start = -1;                              /* -1: the last element */
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && korb_kwargs_hash_p(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1)))) {
        if (KORB_SLICE_LEN(a) == 1 && block == NULL) return korb_ary_to_enum_unsized(c, slots, self, "rindex", a);   /* RETURN_ENUMERATOR: offset: is replayed, not checked yet */
        bool has; korb_sword_t off;                  /* rb_ary_rindex's offset: where the backward search starts (negative → from the end) */
        CHECK(korb_ary_offset_kw(c, slots, &a, &has, &off));
        if (has) {
            const korb_sword_t len = (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len;
            if (off < 0 && (off += len) < 0) return RESULT_OK(KORB_NIL);
            if (off < len - 1) start = (int32_t)off;   /* past the end clamps to the last element */
        }
    }
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (block != NULL && KORB_SLICE_LEN(a) > 0) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* arg wins */
    if (block == NULL && KORB_SLICE_LEN(a) == 0)     /* no needle, no block → Enumerator (no size fn) */
        return korb_ary_to_enum_unsized(c, slots, self, "rindex", a);
    if (block != NULL && KORB_SLICE_LEN(a) == 0) {   /* block form (arg, if given, wins per CRuby) */
        for (int32_t i = start >= 0 ? start : (int32_t)VAL2ARY(KORB_REF_GET(self))->len - 1; i >= 0; i--) {
            if (i >= (int32_t)VAL2ARY(KORB_REF_GET(self))->len) continue;   /* re-check size: the block may have shrunk self */
            slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
            RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (r.value != KORB_NIL && r.value != KORB_FALSE) return RESULT_OK(LONG2FIX(i));
        }
        return RESULT_OK(KORB_NIL);
    }
    slots[0] = KORB_SLICE_GET(a, 0);                    /* needle (root across element == dispatch) */
    const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
    for (int32_t i = start >= 0 ? start : (int32_t)VAL2ARY(KORB_REF_GET(self))->len - 1; i >= 0; i--) {
        if (UNLIKELY(i >= (int32_t)VAL2ARY(KORB_REF_GET(self))->len)) continue;   /* an element's == may shrink self */
        const korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        if (korb_eq_send_p_(eqr, e, slots[0])) {  /* user == → dispatch (element == needle) */
            slots[1] = e; slots[2] = slots[0];
            RESULT r = korb_send_impl(c, slots + 3, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) return RESULT_OK(LONG2FIX(i));
        } else if (e == slots[0] || korb_value_eq(e, slots[0])) {   /* rb_equal: the same object is equal (a shared NaN) */
            return RESULT_OK(LONG2FIX(i));
        }
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_rotate(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    korb_sword_t sh = 1;
    if (KORB_SLICE_LEN(a) >= 1) {
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &sh))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &sh));   /* #to_int; NaN / Inf / Bignum are RangeError */
    }
    const uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;   /* read after any coercion dispatch */
    if (len == 0) return korb_ary_subseq(c, slots, self, 0, 0);
    korb_sword_t s = ((sh % (korb_sword_t)len) + (korb_sword_t)len) % (korb_sword_t)len;   /* normalized left rotation */
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, len)));
    for (uint32_t i = 0; i < len; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[(s + i) % len];
        CHECK(korb_ary_push_val(c, slots + 1, dst, e));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* zip rows: [ self[i], other0[i], other1[i], ... ]. With a block, yield each row
 * and return nil; otherwise collect rows into an array. dst lives at slots[1]
 * (block path leaves it nil/unused), rows built at slots[2]. */
static RESULT korb_m_ary_zip(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_m_ary_zip_core(c, slots, self, a, block, def_env, cself, false);
}
static RESULT korb_m_ary_zip_core(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, const bool en) {
    /* rb_block_arity() > 1: a lambda / Method that requires 2+ gets the row spread, any other the row */
    const korb_sword_t lam_ar = !en && UNLIKELY(korb_blk_lambda_p(block, def_env, cself)) ? korb_proc_arity_of(c, VAL2PROC(KORB_CSELF_VAL(cself))) : 0;
    const bool spread = lam_ar > 1;
    const uint32_t k = KORB_SLICE_LEN(a);
    if (!en && VAL2ARY(KORB_REF_GET(self))->len == 0)    /* empty Array: no rows; only #to_ary is asked (CRuby take_items); Enumerable#zip validates the rest */
    {   /* take_items still asks each argument #to_ary (a wrong-typed answer raises) */
        for (uint32_t j = 0; j < k; j++) {
            korb_value av = KORB_SLICE_GET(a, j);
            if (KORB_ARRAY_P(av) || !KORB_OBJECT_P(av)) continue;
            const RESULT cr = korb_coerce_to_ary_x(c, slots, &av, true);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        }
        return block != NULL ? RESULT_OK(KORB_NIL) : korb_ary_new(c, slots, 0);
    }
    /* coerce each arg: Array/Range/ArithSeq stay as-is (korb_zip_elem indexes them
     * lazily, so infinite sequences don't materialize); a user object with #to_ary
     * (or #to_a) is converted up-front. */
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, k));
    korb_ref cargs = KORB_REF_AT(&slots[0]);
    const uint32_t to_ary_id = korb_intern_lit(c->vm, "to_ary", 6);
    const uint32_t each_id = korb_intern_lit(c->vm, "each", 4), to_enum_id = korb_intern_lit(c->vm, "to_enum", 7);
    for (uint32_t j = 0; j < k; j++) {
        slots[1] = KORB_SLICE_GET(a, j);                     /* candidate (rooted) */
        /* Array/Range/ArithSeq index lazily via korb_zip_elem; anything else is
         * materialized here (#to_ary, else #each via #to_enum → #to_a). */
        if (!KORB_ARRAY_P(slots[1]) && !(KORB_RANGE_P(slots[1]) && FIXNUM_P(VAL2RANGE(slots[1])->rbegin) && KORB_PLAIN_BUILTIN(slots[1])) && !KORB_ARITHSEQ_P(slots[1])) {   /* korb_zip_elem indexes plain Integer ranges only (a subclass: #to_ary, then #each) */
            bool done = false;
            {   /* #to_ary (rb_check_array_type: respond_to? and a user method_missing count) */
                korb_value cv = slots[1];
                const RESULT r = korb_check_funcall(c, slots + 2, &cv, to_ary_id);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                if (r.value == KORB_TRUE && KORB_ARRAY_P(cv)) { slots[1] = cv; done = true; }
                else if (UNLIKELY(r.value == KORB_TRUE && cv != KORB_NIL && cv != slots[1]))   /* #to_ary gave a non-Array */
                    return korb_raise_conv_mismatch(c, slots + 2, slots[1], cv, "Array", "to_ary");
            }
            bool each_ok = false, each_sw = false;
            if (!done) {   /* rb_check_block_call(each): rb_check_funcall — #respond_to? / #respond_to_missing? / a user #method_missing */
                korb_value ev = slots[1]; RESULT perr; bool sw;
                const int pr = korb_check_funcall_probe(c, slots + 2, &ev, each_id, &perr, &sw);
                if (UNLIKELY(pr < 0)) return perr;
                each_ok = pr > 0; each_sw = sw;
            }
            if (!done && each_ok) {   /* #each (or method_missing) → arg.to_enum(:each).first(self.size) */
                slots[2] = ID2SYM(each_id);                   /* the :each argument to #to_enum */
                RESULT er = korb_send_impl(c, slots + 3, to_enum_id, 0, 1, NULL, NULL, NULL);   /* recv=slots[1], arg=slots[2] */
                if (UNLIKELY(er.state != KORB_NORMAL)) return er;
                slots[2] = er.value;                          /* the enumerator (rooted) */
                if (en) { slots[1] = slots[2]; done = true; }   /* Enumerable#zip (CRuby zip_i): read with #next, row by row; the source is not run to the end (its ensure stays) */
                else {
                /* only as many as self has (CRuby take_items): an endless one stops, a shared one resumes (Bug #17814) */
                slots[3] = LONG2FIX((korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len);
                RESULT r = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "first", 5), 0, 1, NULL, NULL, NULL);   /* recv at slots[2] */
                if (UNLIKELY(r.state != KORB_NORMAL)) {   /* check_funcall_failed: a #method_missing-only each that raises NoMethodError means "no #each" */
                    if (!(each_sw && r.state == KORB_RAISE && KORB_EXC_P(r.value) && VAL2EXC(r.value)->etype == KORB_E_NOMETHOD)) return r;
                }
                else if (KORB_ARRAY_P(r.value)) { slots[1] = r.value; done = true; }
                }
            }
            if (UNLIKELY(!done))                              /* neither Array-like nor iterable */
            {
                char cn[256];                                 /* the class as inspect shows it ("#<Class:0x…>" when anonymous) */
                slots[2] = KORB_SLICE_GET(a, j);
                const korb_value kc = korb_class_obj_of(c, slots[2]);   /* not a send: a BasicObject has no #class */
                if (KORB_CLASS_P(kc)) korb_class_desc_into(c, kc, cn, sizeof cn);
                else snprintf(cn, sizeof cn, "%s", korb_type_name(KORB_SLICE_GET(a, j)));
                return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "wrong argument type %s (must respond to :each)", cn);
            }
        }
        CHECK(korb_ary_push_val(c, slots + 2, cargs, slots[1]));
    }
    const uint32_t n = VAL2ARY(KORB_REF_GET(self))->len;
    slots[1] = (block == NULL) ? UNWRAP(korb_ary_new(c, slots + 2, n)) : KORB_NIL;   /* dst */
    korb_ref dst = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; i < n && i < VAL2ARY(KORB_REF_GET(self))->len; i++) {   /* the block may shrink self (CRuby stops) */
        slots[2] = UNWRAP(korb_ary_new(c, slots + 3, k + 1));              /* row at slots[2] */
        korb_ref row = KORB_REF_AT(&slots[2]);
        CHECK(korb_ary_push_val(c, slots + 3, row, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
        for (uint32_t j = 0; j < k; j++) {
            const korb_value cj = korb_ary_ptr(VAL2ARY(KORB_REF_GET(cargs)))[j];
            if (UNLIKELY(en && cj == KORB_NIL))         /* its source ended: CRuby's zip_i does not call #next again */
                CHECK(korb_ary_push_val(c, slots + 3, row, KORB_NIL));
            else if (UNLIKELY(en && KORB_ENUM_P(cj))) { /* an each-source kept as an Enumerator: its next value, nil once it ended */
                slots[3] = cj;
                const RESULT nr = korb_send(c, slots + 4, korb_intern_lit(c->vm, "next", 4), 0, 0);   /* recv slots[3] */
                if (UNLIKELY(nr.state != KORB_NORMAL)) {
                    if (!(nr.state == KORB_RAISE && KORB_EXC_P(nr.value) && VAL2EXC(nr.value)->etype == KORB_E_STOP_ITERATION)) return nr;
                    const KorbArray *const ca = VAL2ARY(KORB_REF_GET(cargs));
                    ARO_STORE(c, korb_ary_owner(ca), &korb_ary_ptr(ca)[j], KORB_NIL);   /* nil: ended (a coerced arg is never nil) */
                    CHECK(korb_ary_push_val(c, slots + 3, row, KORB_NIL));
                } else {
                    slots[3] = nr.value;
                    CHECK(korb_ary_push_val(c, slots + 4, row, slots[3]));
                }
            } else
                CHECK(korb_ary_push_val(c, slots + 3, row, korb_zip_elem(cj, i)));
        }
        if (block != NULL) {
            const KorbArray *const ra = VAL2ARY(slots[2]);
            RESULT r;
            if (UNLIKELY(en)) r = korb_zip_en_yield(c, slots + 3, slots[2], block, def_env, cself);
            else if (UNLIKELY(k == 0 && !(def_env == KORB_BLK_FWD && VAL2PROC(*cself)->is_lambda) && korb_entry_params_cnt(block) >= 2 &&
                              !korb_entry_has_rest(block) && korb_entry_opt_defaults(block) == NULL)) {   /* arity > 1: yield_values(elt), a proc splats it */
                slots[3] = korb_ary_ptr(ra)[0];
                r = korb_block_yield(c, slots + 4, block, def_env, &slots[3], 1, cself);
            } else
            if (UNLIKELY(spread && ra->len > 8 && lam_ar != (korb_sword_t)ra->len))   /* too wide to spread in the slots: the arity error CRuby gives */
                return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected %d)", ra->len, (int)lam_ar);
            else if (UNLIKELY(spread && ra->len <= 8)) {
                const uint32_t rn = ra->len;
                for (uint32_t j = 0; j < rn; j++) slots[3 + j] = korb_ary_ptr(ra)[j];   /* the row spread in rooted cells */
                r = korb_block_yield(c, slots + 3 + rn, block, def_env, &slots[3], rn, cself);
            } else r = korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        } else {
            CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        }
    }
    return RESULT_OK(block != NULL ? KORB_NIL : KORB_REF_GET(dst));
}

/* `|` union (in self then other, deduped) / `&` intersection (in both, self order, deduped) */
static RESULT korb_m_ary_union(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {  /* coerce each operand via #to_ary before building */
        korb_value ov = KORB_SLICE_GET(a, k);
        if (UNLIKELY(!KORB_ARRAY_P(ov))) {
            RESULT cr = korb_coerce_to_ary(c, slots, &ov);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, KORB_SLICE_GET(a, k)));
            KORB_REF_SET(KORB_SLICE_REF(a, k), ov);
        }
    }
    uint64_t sum = VAL2ARY(KORB_REF_GET(self))->len;
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) sum += VAL2ARY(KORB_SLICE_GET(a, k))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    if (sum <= KORB_ARY_SMALL) {                         /* rb_ary_union: a linear scan of the result */
        CHECK(korb_ary_union_into(c, slots, dst, NULL, self));
        for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) CHECK(korb_ary_union_into(c, slots, dst, NULL, KORB_SLICE_REF(a, k)));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    struct korb_hset s; korb_hset_init(&s, sum > UINT32_MAX / 4 ? UINT32_MAX / 4 : (uint32_t)sum);
    RESULT r = korb_ary_union_into(c, slots, dst, &s, self);
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a) && r.state == KORB_NORMAL; k++) r = korb_ary_union_into(c, slots, dst, &s, KORB_SLICE_REF(a, k));
    korb_hset_free(&s);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(KORB_REF_GET(dst));
}
/* dup: rb_ary_intersection_multi starts from a copy of self, rb_ary_and reads self as #hash / #eql? leave it */
static inline __attribute__((always_inline)) RESULT korb_ary_intersect(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const bool dup) {
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {  /* coerce each operand via #to_ary */
        korb_value ov = KORB_SLICE_GET(a, k);
        if (UNLIKELY(!KORB_ARRAY_P(ov))) {
            RESULT cr = korb_coerce_to_ary(c, slots, &ov);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, KORB_SLICE_GET(a, k)));
            KORB_REF_SET(KORB_SLICE_REF(a, k), ov);
        }
    }
    korb_ref dst = SLOTS_PUSH(slots, KORB_REF_GET(self));
    if (dup) {
        KORB_REF_SET(dst, UNWRAP(korb_ary_new(c, slots, VAL2ARY(KORB_REF_GET(self))->len)));
        for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++)
            CHECK(korb_ary_push_val(c, slots, dst, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
    }
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {
        korb_ref src = SLOTS_PUSH(slots, KORB_REF_GET(dst));      /* the previous result */
        korb_ref oth = KORB_SLICE_REF(a, k);
        KORB_REF_SET(dst, UNWRAP(korb_ary_new(c, slots, 4)));
        const uint32_t n1 = VAL2ARY(KORB_REF_GET(src))->len, n2 = VAL2ARY(KORB_REF_GET(oth))->len;
        if (n1 == 0 || n2 == 0) { slots--; continue; }
        if (n1 <= KORB_ARY_SMALL && n2 <= KORB_ARY_SMALL) {     /* rb_ary_and: in other, and not yet in the result */
            for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(src))->len; i++) {
                slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i];
                bool has; CHECK(korb_ary_includes_eql(c, slots + 1, oth, slots[0], &has));
                if (!has) continue;
                CHECK(korb_ary_includes_eql(c, slots + 1, dst, slots[0], &has));
                if (!has) CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
            }
        } else {                                                 /* a set of other; each member taken out once */
            struct korb_hset s; CHECK(korb_hset_of(c, slots, &s, oth));
            for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(src))->len; i++) {
                slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i];
                uint64_t h; uint32_t j; bool f;
                RESULT r = korb_hset_find(c, slots + 1, &s, oth, slots[0], &h, &j, &f);
                if (LIKELY(r.state == KORB_NORMAL) && f) { s.ix[j] = UINT32_MAX; r = korb_ary_push_val(c, slots + 1, dst, slots[0]); }
                if (UNLIKELY(r.state != KORB_NORMAL)) { korb_hset_free(&s); return r; }
            }
            korb_hset_free(&s);
        }
        slots--;                                                 /* pop src */
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_intersect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ary_intersect(c, slots, self, a, false); }
static RESULT korb_m_ary_intersection(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ary_intersect(c, slots, self, a, true); }

