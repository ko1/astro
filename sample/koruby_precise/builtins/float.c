/* koruby_precise — float.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- Float methods ------------------------------------------------------- */
static RESULT korb_m_flt_to_f(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
static RESULT korb_m_flt_to_r(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_flt_to_rat(c, slots, SELF_FLT); }
/* unary minus `-@` (also node_neg's deopt target under basic-op redefinition). */
static RESULT korb_m_flt_uminus(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_float_new(c, slots, -SELF_FLT); }
/* Float#rationalize(eps=nil): simplest rational within eps (or within the
 * float's own rounding interval if no eps) of self. */
static RESULT korb_m_flt_rationalize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    double f = SELF_FLT;
    if (UNLIKELY(!isfinite(f)))
        return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(f) ? "NaN" : (f < 0 ? "-Infinity" : "Infinity"));
    int64_t n, d;
    if (KORB_SLICE_LEN(a) >= 1) {
        double eps;
        if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &eps))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not a real");
        eps = fabs(eps);
        if (eps == 0.0) return korb_flt_to_rat(c, slots, f);          /* exact */
        /* the ceil-based CF needs a positive interval → rationalize |f| and
         * negate the numerator (matches CRuby float_rationalize). */
        const bool neg = f < 0.0;
        const double af = neg ? -f : f;
        if (!korb_rationalize_internal(af - eps, af + eps, &n, &d)) return korb_flt_to_rat(c, slots, f);
        if (neg) n = -n;
    } else {
        if (!korb_flt_simplest_roundtrip(f, &n, &d)) return korb_flt_to_rat(c, slots, f);
    }
    return korb_rat_new(c, slots, (korb_sword_t)n, (korb_sword_t)d);
}
/* Rational#rationalize(eps=nil): the simplest rational within eps of self (no
 * eps → self unchanged); >1 arg → ArgumentError. */
static RESULT korb_m_rat_rationalize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL) return RESULT_OK(KORB_REF_GET(self));
    double f = 0, eps = 0;
    korb_num_to_d(KORB_REF_GET(self), &f);
    if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &eps))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not a real");
    eps = fabs(eps);
    if (eps == 0.0) return RESULT_OK(KORB_REF_GET(self));
    const bool neg = f < 0.0; const double af = neg ? -f : f;
    int64_t n, d;
    if (!korb_rationalize_internal(af - eps, af + eps, &n, &d)) return RESULT_OK(KORB_REF_GET(self));
    if (neg) n = -n;
    return korb_rat_new(c, slots, (korb_sword_t)n, (korb_sword_t)d);
}
static RESULT korb_m_flt_numerator(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; if (UNLIKELY(!isfinite(SELF_FLT))) return RESULT_OK(KORB_REF_GET(self));   /* NaN/±Infinity → self (CRuby) */
    RESULT r = korb_flt_to_rat(c, slots, SELF_FLT); if (r.state != KORB_NORMAL) return r; return RESULT_OK(VAL2RAT(r.value)->num);
}
static RESULT korb_m_flt_denominator(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; if (UNLIKELY(!isfinite(SELF_FLT))) return RESULT_OK(LONG2FIX(1));           /* NaN/±Infinity → 1 (CRuby) */
    RESULT r = korb_flt_to_rat(c, slots, SELF_FLT); if (r.state != KORB_NORMAL) return r; return RESULT_OK(VAL2RAT(r.value)->den);
}
static RESULT korb_m_flt_abs(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)a; return korb_float_new(c, slots, fabs(SELF_FLT)); }
static RESULT korb_m_flt_zero(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(SELF_FLT == 0.0 ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_flt_nan(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)c;(void)slots;(void)a; return RESULT_OK(isnan(SELF_FLT) ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_flt_inf(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)c;(void)slots;(void)a; double d = SELF_FLT; return RESULT_OK(isinf(d) ? LONG2FIX(d < 0 ? -1 : 1) : KORB_NIL); }
static RESULT korb_m_flt_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value ov = KORB_SLICE_GET(a, 0);
    if (KORB_COMPLEX_P(ov) && !korb_cpx_real_part(ov, &ov)) return RESULT_OK(KORB_NIL);
    double o;
    if (!korb_num_to_d(ov, &o)) {                            /* coercible object → a, b = o.coerce(self); a <=> b */
        const double si = SELF_FLT;
        if (isinf(si) && KORB_OBJECT_P(ov)) {                /* ±Inf <=> obj#infinite? (1=+Inf, -1=-Inf, nil=finite) */
            const uint32_t inf_mid = korb_intern_lit(c->vm, "infinite?", 9);
            if (korb_responds_to(c, ov, inf_mid)) {
                slots[0] = ov;
                RESULT ir = korb_send_impl(c, slots + 1, inf_mid, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                const int self_level = si > 0 ? 1 : -1;
                const int other_level = (ir.value == LONG2FIX(1)) ? 1 : (ir.value == LONG2FIX(-1)) ? -1 : 0;
                return RESULT_OK(LONG2FIX((self_level > other_level) - (self_level < other_level)));
            }
        }
        if (KORB_OBJECT_P(ov)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &ov, "<=>", 0, &h); if (h) return cr; }
        return RESULT_OK(KORB_NIL);
    }
    double s = SELF_FLT;
    if (UNLIKELY(isnan(s) || isnan(o))) return RESULT_OK(KORB_NIL);   /* NaN is unordered */
    if (KORB_BIGNUM_P(ov)) {                                 /* Float <=> Bignum: exact (invert Integer<=>Float) */
        const int cmp = korb_big_flo_cmp(ov, s);
        return RESULT_OK(cmp == 2 ? KORB_NIL : LONG2FIX(-cmp));
    }
    if (FIXNUM_P(ov) && fabs(s) >= 9007199254740992.0 && fabs(s) < 9223372036854775808.0) {   /* past 2**53 the Fixnum is not exact as a double */
        const int64_t sv = (int64_t)s, iv = (int64_t)FIX2LONG(ov);                            /* s is integral there */
        return RESULT_OK(LONG2FIX((sv > iv) - (sv < iv)));
    }
    return RESULT_OK(LONG2FIX((s > o) - (s < o)));
}
/* An integer-valued double → Fixnum, or Bignum when it exceeds the Fixnum range. */
static RESULT korb_flt_int_result(CTX *c, korb_value *slots, double t) {
    /* [-2^62, 2^62): (double)FIXNUM_MAX rounds UP to 2^62, so `<=` it would wrap 2^62 into a negative Fixnum */
    if (LIKELY(t >= -4611686018427387904.0 && t < 4611686018427387904.0)) return RESULT_OK(LONG2FIX((korb_sword_t)t));
    korb_mp_t z; korb_mp_init(z); korb_mp_set_d(z, t);            /* t is already integer-valued (floor/ceil/round/trunc) */
    RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}
/* round/floor/ceil/truncate → Integer (kind 0=floor 1=ceil 2=round 3=trunc) */
static RESULT korb_flt_toint(CTX *c, korb_value *slots, double d, int kind) {
    if (UNLIKELY(!isfinite(d)))                          /* Infinity / NaN → Integer is out of domain */
        return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, isnan(d) ? "NaN" : (d < 0 ? "-Infinity" : "Infinity"));
    double t = kind == 0 ? floor(d) : kind == 1 ? ceil(d) : kind == 2 ? round(d) : trunc(d);
    return korb_flt_int_result(c, slots, t);
}
/* round/floor/ceil/trunc with an optional digit count.
 * ndig>0 → Float to ndig decimals; ndig<=0 → Integer (rounded to 10^-ndig). */
/* round()'s `half:` keyword → 0=up (default, ties away from zero), 1=even
 * (banker's), 2=down (ties toward zero).  *npos = positional arg count with any
 * trailing keyword Hash excluded. */
/* npos = positional count (excl. trailing kwargs Hash).  *bad ← the invalid
 * `half:` value if any (else KORB_NIL), for the caller to raise ArgumentError. */
static int korb_round_half_v(CTX *c, korb_slice a, uint32_t *npos, korb_value *bad) {
    *bad = KORB_NIL;
    const uint32_t n = KORB_SLICE_LEN(a);
    *npos = n;
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) &&
        (((const AroObjectHeader *)(uintptr_t)KORB_SLICE_GET(a, n - 1))->flags & KORB_FL_KWARGS)) {     /* trailing kwargs Hash (a braced one is a digit count) */
        *npos = n - 1;
        const KorbHash *h = VAL2HASH(KORB_SLICE_GET(a, n - 1));
        const int32_t idx = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "half", 4)));
        if (idx >= 0) {
            const korb_value hv = korb_hash_pairs(h)[2 * idx + 1];
            if (KORB_STRING_P(hv) && !korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(hv))) { *bad = hv; return 0; }
            const char *nm = SYMBOL_P(hv) ? korb_sym_name(c->vm, SYM2ID(hv))
                           : (KORB_STRING_P(hv) ? korb_str_ptr(VAL2STR(hv)) : NULL);
            if (nm) {
                if (!strcasecmp(nm, "even")) return 1;
                if (!strcasecmp(nm, "down")) return 2;
                if (!strcasecmp(nm, "up"))   return 0;
                *bad = hv;                                     /* unknown mode name → ArgumentError */
            } else if (hv != KORB_NIL) *bad = hv;              /* non-Symbol/String → ArgumentError */
        }
    }
    return 0;
}
static int korb_round_half(CTX *c, korb_slice a, uint32_t *npos) { korb_value bad; return korb_round_half_v(c, a, npos, &bad); }
/* "invalid rounding mode: xxx" — CRuby's "% "PRIsVALUE: a String/Symbol shown as its inspect without the quotes ("\\0xxx"),
 * anything else as its inspect ("Object") */
static RESULT korb_raise_bad_rounding(CTX *c, korb_value *slots, korb_value bad) {
    if (KORB_STRING_P(bad) && !korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(bad))) {   /* rb_must_asciicompat */
        char m[96]; snprintf(m, sizeof m, "ASCII incompatible encoding: %s", korb_enc_name_of(c->vm, KORB_STR_ENC(bad)));
        return korb_raise_enc_compat_msg(c, slots, m);
    }
    char *buf = NULL; size_t sz = 0;
    FILE *const ms = open_memstream(&buf, &sz);
    if (!ms) { fprintf(stderr, "koruby_precise: open_memstream failed\n"); abort(); }
    if (SYMBOL_P(bad)) bad = UNWRAP(korb_str_new(c, slots, korb_sym_name(c->vm, SYM2ID(bad)), (uint32_t)strlen(korb_sym_name(c->vm, SYM2ID(bad)))));
    const bool is_str = KORB_STRING_P(bad);           /* before the print (a may-GC call to the analysis) */
    korb_fprint_inspect(c, ms, bad);
    fclose(ms);
    const bool q = is_str && sz >= 2 && buf[0] == '"' && buf[sz - 1] == '"';
    const RESULT r = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid rounding mode: %.*s", (int)(q ? sz - 2 : sz), q ? buf + 1 : buf);
    free(buf);
    return r;
}
#define KORB_ROUND_CHECK_HALF(c, slots, a, npos) do { \
    korb_value _bad; (void)korb_round_half_v((c), (a), (npos), &_bad); \
    if (UNLIKELY(_bad != KORB_NIL)) return korb_raise_bad_rounding((c), (slots), _bad); \
} while (0)
/* round called with keywords (cold): unknown keys, then the half: mode; an Integer receiver ignores keywords given alone (int_round) */
static __attribute__((noinline)) RESULT korb_round_kw_args(CTX *c, korb_value *slots, korb_slice a, const bool int_recv, int *half, uint32_t *npos) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (int_recv && n == 1) { *half = 0; *npos = 0; return RESULT_OK(KORB_NIL); }
    CHECK(korb_round_kw_unknown(c, slots, KORB_SLICE_GET(a, n - 1)));
    *half = korb_round_half(c, a, npos);
    KORB_ROUND_CHECK_HALF(c, slots, a, npos);
    return RESULT_OK(KORB_NIL);
}
/* round takes a `half:` keyword; floor / ceil / truncate take none, so a trailing Hash is a (bad) digit count and a second argument is an error (CRuby) */
static inline __attribute__((always_inline)) RESULT korb_round_args(CTX *c, korb_value *slots, korb_slice a, const int kind, const bool int_recv, int *half, uint32_t *npos) {
    *half = 0;
    *npos = KORB_SLICE_LEN(a);
    if (kind == 2 && UNLIKELY(*npos >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, *npos - 1)) &&
        (((const AroObjectHeader *)(uintptr_t)KORB_SLICE_GET(a, *npos - 1))->flags & KORB_FL_KWARGS)))
        CHECK(korb_round_kw_args(c, slots, a, int_recv, half, npos));
    if (UNLIKELY(*npos > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", *npos);
    return RESULT_OK(KORB_NIL);
}
/* CRuby's round_half_up / _down / _even (numeric.c): x * s rounded, then corrected
 * by the decimal the result stands for, so 1.005.round(2) is 1.01 and a value just
 * past a tie is not taken for one. */
static double korb_round_half_up_s(double x, const double s) {
    double f = round(x * s);
    if (s == 1.0) return f;
    if (x > 0) { if ((double)((f + 0.5) / s) <= x) f += 1; }
    else       { if ((double)((f - 0.5) / s) >= x) f -= 1; }
    return f;
}
static double korb_round_half_down_s(double x, const double s) {
    double f = round(x * s);
    if (x > 0) { if ((double)((f - 0.5) / s) >= x) f -= 1; }
    else       { if ((double)((f + 0.5) / s) <= x) f += 1; }
    return f;
}
static double korb_round_half_even_s(double x, const double s) {
    double u, d;
    const double v = modf(x, &u), us = u * s, vs = v * s;
    if (x > 0.0) {
        const double f = floor(vs), uf = us + f;
        d = vs - f;
        if (d > 0.5) d = 1.0;
        else if (d == 0.5 || ((double)((uf + 0.5) / s) <= x)) d = fmod(uf, 2.0);
        else d = 0.0;
        x = f + d;
    } else if (x < 0.0) {
        const double f = ceil(vs), uf = us + f;
        d = f - vs;
        if (d > 0.5) d = 1.0;
        else if (d == 0.5 || ((double)((uf - 0.5) / s) >= x)) d = fmod(-uf, 2.0);
        else d = 0.0;
        x = f - d;
    }
    return us + x;
}
static double korb_round_half_s(const double x, const double s, const int half) {
    return half == 1 ? korb_round_half_even_s(x, s) : half == 2 ? korb_round_half_down_s(x, s) : korb_round_half_up_s(x, s);
}
static RESULT korb_m_int_round(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (below) */
/* Float#round with ndigits != 0, as CRuby's flo_round: a negative count rounds the
 * exact Integer; 15+ digits go through the exact Rational. */
static RESULT korb_flt_round_nd(CTX *c, korb_value *slots, const double d, const korb_sword_t ndig, const int half, korb_slice a) {
    if (d == 0.0) return ndig > 0 ? korb_float_new(c, slots, d) : RESULT_OK(LONG2FIX(0));
    if (ndig < 0) {
        slots[0] = UNWRAP(korb_flt_toint(c, slots, d, 3));
        return korb_m_int_round(c, slots + 1, KORB_REF_AT(&slots[0]), a);   /* same (ndigits, half:) */
    }
    if (!isfinite(d)) return korb_float_new(c, slots, d);
    int binexp; frexp(d, &binexp);
    if (ndig >= DBL_DIG + 2 - (binexp > 0 ? binexp / 4 : binexp / 3 - 1)) return korb_float_new(c, slots, d);   /* float_round_overflow */
    if (ndig < -(binexp > 0 ? binexp / 3 + 1 : binexp / 4)) return korb_float_new(c, slots, 0.0);             /* float_round_underflow */
    if (ndig >= DBL_DIG) {                                  /* pow(10, n) is inexact: round the exact Rational */
        slots[0] = UNWRAP(korb_flt_to_rat(c, slots, d));
        const korb_value r = UNWRAP(korb_m_rat_round(c, slots + 1, KORB_REF_AT(&slots[0]), a));
        double rd = 0; korb_num_to_d(r, &rd);
        return korb_float_new(c, slots, rd);
    }
    const double f = pow(10.0, (double)ndig);
    return korb_float_new(c, slots, korb_round_half_s(d, f, half) / f);
}
static RESULT korb_m_int_floor(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_int_ceil(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_flt_round_to(CTX *c, korb_value *slots, double d, int kind, korb_slice a) {
    uint32_t npos; int half; CHECK(korb_round_args(c, slots, a, kind, false, &half, &npos));
    korb_sword_t ndig = 0;
    if (npos >= 1 && UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &ndig))) {
        korb_value dv = KORB_SLICE_GET(a, 0);
        if (KORB_STRING_P(dv) || dv == KORB_NIL || !AROH_IS_GC_OBJECT(dv)) return korb_raise_no_int(c, slots, dv);
        const RESULT cr = korb_coerce_to_int(c, slots, &dv);   /* an object with #to_int (CRuby's NUM2INT) */
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(dv, &ndig)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
    }
    if (ndig <= 0 && UNLIKELY(!isfinite(d)))                    /* Inf/NaN → Integer-returning form is out of domain */
        return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, isnan(d) ? "NaN" : (d < 0 ? "-Infinity" : "Infinity"));
    if (ndig == 0) {
        if (kind == 2 && half != 0) {                          /* round to integer with explicit half mode */
            const double t = korb_round_half_s(d, 1.0, half);
            return korb_flt_int_result(c, slots, t);
        }
        return korb_flt_toint(c, slots, d, kind);
    }
    if (kind == 2) return korb_flt_round_nd(c, slots, d, ndig, half, a);
    if (ndig < 0) {                                        /* CRuby: to an Integer first, then Integer#floor/ceil exactly */
        const int ik = kind == 3 ? (d < 0 ? 1 : 0) : kind;
        slots[0] = UNWRAP(korb_flt_toint(c, slots, d, ik));
        return ik == 0 ? korb_m_int_floor(c, slots + 1, KORB_REF_AT(&slots[0]), a)
                       : korb_m_int_ceil(c, slots + 1, KORB_REF_AT(&slots[0]), a);
    }
    if (ndig > 0 && isfinite(d)) {                         /* CRuby's rb_float_floor / rb_float_ceil, step for step */
        const int fk = kind == 3 ? (d < 0 ? 1 : 0) : kind;   /* truncate: toward zero */
        if (d == 0.0) return korb_float_new(c, slots, d);
        int binexp; (void)frexp(d, &binexp);
        if (ndig >= (DBL_DIG + 2) - (binexp > 0 ? binexp / 4 : binexp / 3 - 1)) return korb_float_new(c, slots, d);   /* float_round_overflow */
        if ((fk == 0 ? d > 0.0 : d < 0.0) && ndig < -(binexp > 0 ? binexp / 3 + 1 : binexp / 4))
            return korb_float_new(c, slots, 0.0);                                                                  /* float_round_underflow */
        if (ndig >= DBL_DIG) {                             /* !ACCURATE_POW10: through the exact Rational */
            slots[0] = UNWRAP(korb_flt_to_rat(c, slots, d));
            slots[1] = LONG2FIX(ndig);
            slots[0] = UNWRAP(korb_send(c, slots + 2, korb_intern_lit(c->vm, fk == 0 ? "floor" : "ceil", fk == 0 ? 5 : 4), 0, 1));
            return korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_f", 4), 0, 0);
        }
        const double f10 = pow(10.0, (double)ndig);
        if (fk == 1) return korb_float_new(c, slots, ceil(d * f10) / f10);
        const double mul = floor(d * f10);
        double res = (mul + 1) / f10;
        if (res > d) res = mul / f10;
        return korb_float_new(c, slots, res);
    }
    double f = pow(10.0, (double)(ndig < 0 ? -ndig : ndig));
    if (ndig > 0 && (isinf(f) || !isfinite(d * f))) return korb_float_new(c, slots, d);   /* beyond float precision → self */
    double scaled = ndig > 0 ? d * f : d / f;
    double t = kind == 0 ? floor(scaled) : kind == 1 ? ceil(scaled) : trunc(scaled);   /* round (kind 2) returned above */
    if (ndig > 0) return korb_float_new(c, slots, t / f);
    double res = t * f;
    return korb_flt_int_result(c, slots, res);
}
static RESULT korb_m_flt_to_i(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)a; return korb_flt_toint(c, slots, SELF_FLT, 3); }
static RESULT korb_m_flt_floor(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_flt_round_to(c, slots, SELF_FLT, 0, a); }
static RESULT korb_m_flt_ceil(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_flt_round_to(c, slots, SELF_FLT, 1, a); }
static RESULT korb_m_flt_round(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_flt_round_to(c, slots, SELF_FLT, 2, a); }
static RESULT korb_m_flt_truncate(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_flt_round_to(c, slots, SELF_FLT, 3, a); }
static RESULT korb_m_flt_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; char b[40]; uint32_t n = korb_float_to_s(SELF_FLT, b);
    korb_value s = UNWRAP(korb_str_new(c, slots, b, n));   /* CRuby: always US-ASCII */
    KORB_STR_ENC_SET(s, KORB_ENC_USASCII);
    return RESULT_OK(s);
}
static RESULT korb_m_flt_div(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double o; if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &o))) {
        korb_value ov = KORB_SLICE_GET(a, 0);
        if (KORB_OBJECT_P(ov)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &ov, "div", 0, &h); if (h) return cr; }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Float", korb_coerce_fail_name(c, ov));
    }
    if (UNLIKELY(o == 0.0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    return korb_flt_toint(c, slots, floor(SELF_FLT / o), 3);   /* floor → Integer */
}
static RESULT korb_m_flt_modulo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double o; if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &o))) {
        korb_value ov = KORB_SLICE_GET(a, 0);
        if (KORB_OBJECT_P(ov)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &ov, "%", 0, &h); if (h) return cr; }   /* obj#coerce → a % b */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Float", korb_coerce_fail_name(c, ov));
    }
    if (UNLIKELY(o == 0.0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    double r = fmod(SELF_FLT, o);
    if (r != 0.0 && ((r < 0) != (o < 0))) r += o;             /* floored division remainder */
    return korb_float_new(c, slots, r);
}
static RESULT korb_m_flt_remainder(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double o; if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &o))) {
        korb_value ov = KORB_SLICE_GET(a, 0);
        if (KORB_OBJECT_P(ov)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &ov, "remainder", 0, &h); if (h) return cr; }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Float", korb_coerce_fail_name(c, ov));
    }
    /* CRuby Numeric#remainder: z = self % o (floored), then z - o when the signs
     * of self and o differ.  This reconstruction (not a plain fmod) reproduces
     * CRuby's exact rounding, e.g. 0.333.remainder(-1) == 0.33299999999999996. */
    const double x = SELF_FLT;
    if (isinf(o) && isfinite(x)) return korb_float_new(c, slots, x);   /* x.remainder(±Infinity) is x (CRuby) */
    double z = fmod(x, o);
    if (z != 0.0 && ((z < 0) != (o < 0))) z += o;             /* → floored mod */
    if (z != 0.0 && ((x < 0) != (o < 0))) z -= o;             /* differ-sign adjust back to dividend-signed */
    return korb_float_new(c, slots, z);
}
static RESULT korb_m_flt_finite(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(isfinite(SELF_FLT) ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_flt_next(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_float_new(c, slots, nextafter(SELF_FLT, (double)INFINITY)); }
static RESULT korb_m_flt_prev(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_float_new(c, slots, nextafter(SELF_FLT, (double)-INFINITY)); }
static RESULT korb_m_flt_divmod(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double o; if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &o))) {
        korb_value ov = KORB_SLICE_GET(a, 0);
        if (KORB_OBJECT_P(ov)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &ov, "divmod", 0, &h); if (h) return cr; }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Float", korb_coerce_fail_name(c, ov));
    }
    if (UNLIKELY(o == 0.0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    /* CRuby's flodivmod: -4.2.divmod(Float::INFINITY) is [-1, Infinity] */
    const double s = SELF_FLT;
    double r = (s == 0.0 || (isinf(o) && !isinf(s))) ? s : fmod(s, o);   /* fmod keeps -0.0's sign */
    double q = (isinf(s) && !isinf(o)) ? s : round((s - r) / o);
    if (o * r < 0) { r += o; q -= 1.0; }
    RESULT qr = korb_flt_toint(c, slots, q, 3);          /* quotient → Integer */
    if (UNLIKELY(qr.state != KORB_NORMAL)) return qr;
    slots[0] = qr.value;
    slots[1] = UNWRAP(korb_float_new(c, slots + 1, r));
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref dst = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[1]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_flt_nonzero(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(SELF_FLT != 0.0 ? KORB_REF_GET(self) : KORB_NIL); }
static RESULT korb_m_flt_neg_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(SELF_FLT < 0 ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_flt_pos_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(SELF_FLT > 0 ? KORB_TRUE : KORB_FALSE); }
/* coerce(other) → [Float(other), Float(self)] */
static RESULT korb_m_flt_coerce(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double o;
    if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &o))) {
        /* CRuby coerces via Float(): a numeric String parses, else TypeError. */
        if (KORB_STRING_P(KORB_SLICE_GET(a, 0))) {
            RESULT fr = korb_bi_float(c, slots, a);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            o = korb_float_val(fr.value);
        } else if (KORB_OBJECT_P(KORB_SLICE_GET(a, 0)) && korb_responds_to(c, KORB_SLICE_GET(a, 0), korb_intern_lit(c->vm, "to_f", 4))) {
            slots[0] = KORB_SLICE_GET(a, 0);             /* rb_Float: #to_f, which must give a Float */
            const RESULT fr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_f", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            if (UNLIKELY(!KORB_FLOAT_P(fr.value)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float", korb_coerce_name(c, slots[0]));
            o = korb_float_val(fr.value);
        } else {
            return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        }
    }
    double s = SELF_FLT;
    slots[0] = UNWRAP(korb_float_new(c, slots, o));
    slots[1] = UNWRAP(korb_float_new(c, slots + 1, s));
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref dst = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[1]));
    return RESULT_OK(KORB_REF_GET(dst));
}

/* Comparable#between?(min, max): short-circuits like CRuby — compare to min
 * first, return false if self < min before ever touching max (so a bad max with
 * self already below min is NOT an error). */
static RESULT korb_num_between(CTX *c, korb_value *slots, korb_value self, korb_value lo, korb_value hi) {
    int c1 = korb_cmp_full(c, self, lo);
    if (UNLIKELY(c1 == 2)) return korb_raise_cmperr(c, slots, 0, self, lo, false);
    if (c1 < 0) return RESULT_OK(KORB_FALSE);
    int c2 = korb_cmp_full(c, self, hi);
    if (UNLIKELY(c2 == 2)) return korb_raise_cmperr(c, slots, 0, self, hi, false);
    return RESULT_OK(c2 <= 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_int_between(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_num_between(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), KORB_SLICE_GET(a, 1));
}

/* Integer round/floor/ceil/truncate(ndigits). ndig>=0 → self; ndig<0 → snap to 10^-ndig.
 * kind: 0=floor 1=ceil 2=round 3=trunc */
static RESULT korb_int_round_to(CTX *c, korb_value *slots, korb_sword_t v, int kind, korb_slice a) {
    uint32_t npos; int half; CHECK(korb_round_args(c, slots, a, kind, true, &half, &npos));
    korb_sword_t ndig = 0;
    if (npos >= 1) {
        korb_value dv = KORB_SLICE_GET(a, 0);
        if (KORB_FLOAT_P(dv)) {                        /* a non-finite Float digits count is out of range */
            const double d = korb_float_val(dv);
            if (UNLIKELY(isinf(d) || isnan(d))) return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", isnan(d) ? "NaN" : "Infinity");
            ndig = (korb_sword_t)d;
        } else if (UNLIKELY(KORB_BIGNUM_P(dv))) {      /* a Bignum digits count can't fit */
            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        } else if (UNLIKELY(!korb_to_index(dv, &ndig))) {
            RESULT cr = korb_coerce_to_int(c, slots, &dv);   /* coerce via #to_int */
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(dv, &ndig)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
        }
    }
    if (UNLIKELY(ndig > INT32_MAX || ndig < INT32_MIN)) /* ndigits must fit in a C int (CRuby) */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", (long)ndig);
    if (ndig >= 0) return RESULT_OK(LONG2FIX(v));      /* no fractional digits in an Integer */
    korb_sword_t f = 1;
    for (korb_sword_t k = 0; k < -ndig; k++) {
        if (UNLIKELY(f > FIXNUM_MAX / 10)) {
            /* 10^-ndig exceeds every Fixnum, so |v| < 10^-ndig / 2: the result is
             * 0, or ±10^-ndig for a floor/ceil that moves away from zero. */
            const int sign = (kind == 0 && v < 0) ? -1 : (kind == 1 && v > 0) ? 1 : 0;
            if (sign == 0) return RESULT_OK(LONG2FIX(0));
            slots[0] = UNWRAP(korb_int_pow(c, slots, LONG2FIX(10), LONG2FIX(-ndig), 0));
            return sign > 0 ? RESULT_OK(slots[0]) : korb_send(c, slots + 1, korb_intern_lit(c->vm, "-@", 2), 0, 0);
        }
        f *= 10;
    }
    korb_sword_t q = v / f, r = v % f, res;
    switch (kind) {
      case 0:  res = (r != 0 && v < 0) ? (q - 1) * f : q * f; break;   /* floor */
      case 1:  res = (r != 0 && v > 0) ? (q + 1) * f : q * f; break;   /* ceil */
      case 3:  res = q * f; break;                                     /* truncate */
      default: {                                                       /* round (half: mode) */
        korb_sword_t ar = r < 0 ? -r : r;
        res = q * f;
        const korb_sword_t twice = ar * 2;
        if (twice > f) res += (v < 0 ? -f : f);                        /* clear majority → away from zero */
        else if (twice == f) {                                         /* exact tie */
            if (half == 1) { if (q & 1) res += (v < 0 ? -f : f); }     /* :even → nearest even multiple */
            else if (half != 2) res += (v < 0 ? -f : f);              /* :up (default); :down keeps q (toward zero) */
        }
        break;
      }
    }
    if (UNLIKELY(!FIXABLE(res))) {   /* snapping a Fixnum near the edge can leave the Fixnum range */
        korb_mp_t z; korb_mp_init_set_si(z, (korb_mp_si_t)res);
        const RESULT r = korb_big_from_mpz(c, slots, z);
        korb_mp_clear(z);
        return r;
    }
    return RESULT_OK(LONG2FIX(res));
}
/* round/floor/ceil/truncate for a Bignum receiver with a negative digit count —
 * done in GMP so it doesn't overflow the korb_sword_t fixnum path (kind: 0 floor,
 * 1 ceil, 2 round, 3 truncate). */
static RESULT korb_bigint_round_to(CTX *c, korb_value *slots, korb_value bigself, int kind, korb_slice a) {
    slots[0] = bigself;                                  /* root across a possible #to_int digit coercion */
    uint32_t npos; int half; CHECK(korb_round_args(c, slots, a, kind, true, &half, &npos));
    korb_sword_t ndig = 0;
    if (npos >= 1) {
        korb_value dv = KORB_SLICE_GET(a, 0);
        if (KORB_FLOAT_P(dv)) {
            const double d = korb_float_val(dv);
            if (UNLIKELY(isinf(d) || isnan(d))) return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", isnan(d) ? "NaN" : "Infinity");
            ndig = (korb_sword_t)d;
        } else if (UNLIKELY(KORB_BIGNUM_P(dv))) {
            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        } else if (UNLIKELY(!korb_to_index(dv, &ndig))) {
            RESULT cr = korb_coerce_to_int(c, slots + 1, &dv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(dv, &ndig)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
        }
    }
    if (ndig >= 0) return RESULT_OK(slots[0]);            /* an Integer has no fractional digits */
    korb_mp_t z, f, q, r, res;
    korb_to_mpz(slots[0], z);
    korb_mp_init(f); korb_mp_ui_pow_ui(f, 10, (unsigned long)(-ndig));
    korb_mp_init(q); korb_mp_init(r); korb_mp_init(res);
    korb_mp_tdiv_qr(q, r, z, f);                              /* truncated: q toward 0, r has sign of z */
    const int rsgn = korb_mp_sgn(r), zsgn = korb_mp_sgn(z);
    switch (kind) {
      case 0:  if (rsgn != 0 && zsgn < 0) korb_mp_sub_ui(q, q, 1); korb_mp_mul(res, q, f); break;   /* floor */
      case 1:  if (rsgn != 0 && zsgn > 0) korb_mp_add_ui(q, q, 1); korb_mp_mul(res, q, f); break;   /* ceil  */
      case 3:  korb_mp_mul(res, q, f); break;                                                   /* truncate */
      default: {                                                                            /* round */
        korb_mp_mul(res, q, f);
        korb_mp_t ar; korb_mp_init(ar); korb_mp_abs(ar, r); korb_mp_mul_ui(ar, ar, 2);   /* twice = 2|r| */
        const int cmp = korb_mp_cmp(ar, f);
        bool away = false;
        if (cmp > 0) away = true;                                        /* clear majority */
        else if (cmp == 0) away = (half == 1) ? (korb_mp_odd_p(q) != 0) : (half != 2);   /* tie: even/up/down */
        if (away) { if (zsgn < 0) korb_mp_sub(res, res, f); else korb_mp_add(res, res, f); }
        korb_mp_clear(ar);
        break;
      }
    }
    RESULT out = korb_big_from_mpz(c, slots + 1, res);
    korb_mp_clear(z); korb_mp_clear(f); korb_mp_clear(q); korb_mp_clear(r); korb_mp_clear(res);
    return out;
}
static RESULT korb_m_int_floor(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { return KORB_BIGNUM_P(KORB_REF_GET(self)) ? korb_bigint_round_to(c, slots, KORB_REF_GET(self), 0, a) : korb_int_round_to(c, slots, SELF_INT, 0, a); }
static RESULT korb_m_int_ceil(CTX *c, korb_value *slots, korb_ref self, korb_slice a)     { return KORB_BIGNUM_P(KORB_REF_GET(self)) ? korb_bigint_round_to(c, slots, KORB_REF_GET(self), 1, a) : korb_int_round_to(c, slots, SELF_INT, 1, a); }
static RESULT korb_m_int_round(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { return KORB_BIGNUM_P(KORB_REF_GET(self)) ? korb_bigint_round_to(c, slots, KORB_REF_GET(self), 2, a) : korb_int_round_to(c, slots, SELF_INT, 2, a); }
static RESULT korb_m_int_truncate(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return KORB_BIGNUM_P(KORB_REF_GET(self)) ? korb_bigint_round_to(c, slots, KORB_REF_GET(self), 3, a) : korb_int_round_to(c, slots, SELF_INT, 3, a); }
/* Exact ordering for Integer#clamp: the generic korb_cmp_values routes two
 * Fixnums through double, which loses the low bits near 2**62, and a Bignum
 * bound compared as a double rounds 2**63-1 up to 2**63 -- liquid's `slice`
 * filter clamps to exactly that and retried forever when clamp returned the
 * value unchanged.  2 = incomparable. */
static int korb_int_clamp_cmp(korb_value a, korb_value b) {
    if (FIXNUM_P(a) && FIXNUM_P(b)) { const korb_sword_t x = FIX2LONG(a), y = FIX2LONG(b); return (x > y) - (x < y); }
    if (KORB_INTEGER_P(a) && KORB_INTEGER_P(b)) return korb_int_cmp(a, b);
    return korb_cmp_values(a, b);
}
/* clamp's argument checks (arity 1..2, duck-typed range, TypeError) live in Ruby; only the cold shapes get here */
#define KORB_CLAMP_SLOW_P(a) (KORB_SLICE_LEN(a) != 2 && !(KORB_SLICE_LEN(a) == 1 && KORB_RANGE_P(KORB_SLICE_GET(a, 0))))
static RESULT korb_clamp_slow(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t n = (uint32_t)KORB_SLICE_LEN(a);
    if (UNLIKELY(n == 0 || n > 8)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", n);
    slots[0] = KORB_REF_GET(self);
    for (uint32_t i = 0; i < n; i++) slots[1 + i] = KORB_SLICE_GET(a, i);
    return korb_send(c, slots + 1 + n, korb_intern_lit(c->vm, "__clamp_slow", 12), 0, n);
}
static RESULT korb_m_int_clamp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value lo, hi;
    if (UNLIKELY(KORB_CLAMP_SLOW_P(a))) return korb_clamp_slow(c, slots, self, a);
    if (KORB_SLICE_LEN(a) == 1 && KORB_RANGE_P(KORB_SLICE_GET(a, 0))) {   /* clamp(lo..hi) */
        const KorbRange *r = VAL2RANGE(KORB_SLICE_GET(a, 0));
        if (UNLIKELY(r->exclude_end && r->rend != KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "cannot clamp with an exclusive range");
        lo = r->rbegin; hi = r->rend;
    } else { lo = KORB_SLICE_GET(a, 0); hi = KORB_SLICE_GET(a, 1); }
    if (lo != KORB_NIL && hi != KORB_NIL) {            /* CRuby: min must be <= max */
        const int lh = korb_int_clamp_cmp(lo, hi);
        if (UNLIKELY(lh == 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "min argument must be less than or equal to max argument");
    }
    const korb_value sv = KORB_REF_GET(self);
    if (lo != KORB_NIL) {                              /* nil bound = unbounded on that side */
        const int cl = korb_int_clamp_cmp(sv, lo);
        if (UNLIKELY(cl == 2)) return korb_raise_cmperr(c, slots, 0, sv, lo, false);
        if (cl < 0) return RESULT_OK(lo);
    }
    if (hi != KORB_NIL) {
        const int ch = korb_int_clamp_cmp(sv, hi);
        if (UNLIKELY(ch == 2)) return korb_raise_cmperr(c, slots, 0, sv, hi, false);
        if (ch > 0) return RESULT_OK(hi);
    }
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_int_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) {              /* Bignum: bytes needed to hold |self| */
        korb_mp_t z; korb_to_mpz(KORB_REF_GET(self), z);
        const size_t bytes = (korb_mp_sizeinbase(z, 2) + 7) / 8;
        korb_mp_clear(z);
        return RESULT_OK(LONG2FIX((korb_sword_t)bytes));
    }
    return RESULT_OK(LONG2FIX(8));   /* a Fixnum occupies a machine word */
}
static RESULT korb_m_int_bit_length(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) {   /* in place, no copy: O(1) unless a negative's low limbs are zero */
        const KorbBignum *const b = VAL2BIG(KORB_REF_GET(self));
        size_t len = korb_mp_sizeinbase(b->z, 2);
        if (korb_mp_sgn(b->z) < 0) {   /* ~z = |z|-1: one bit less when |z| is a power of two */
            const size_t n = korb_mp_size(b->z);
            size_t i = 0;
            while (i + 1 < n && korb_mp_getlimbn(b->z, (korb_mp_size_t)i) == 0) i++;
            const uint64_t top = (uint64_t)korb_mp_getlimbn(b->z, (korb_mp_size_t)i);
            if (i + 1 == n && (top & (top - 1)) == 0) len--;
        }
        return RESULT_OK(LONG2FIX((korb_sword_t)len));
    }
    korb_sword_t n = FIX2LONG(KORB_REF_GET(self));
    if (n < 0) n = ~n;                                 /* -n-1: bits of the two's-complement magnitude */
    korb_sword_t len = 0;
    while (n > 0) { len++; n >>= 1; }
    return RESULT_OK(LONG2FIX(len));
}
/* Ruby 4.1 population count.  A negative Integer has infinitely many set bits
 * in two's complement, so CRuby rejects it rather than picking a width. */
static RESULT korb_m_int_bit_count(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) {
        korb_mp_t z; korb_to_mpz(KORB_REF_GET(self), z);
        if (korb_mp_sgn(z) < 0) { korb_mp_clear(z); goto negative; }
        korb_sword_t n = 0;
        const size_t limbs = korb_mp_size(z);
        for (size_t i = 0; i < limbs; i++)
            n += __builtin_popcountll((unsigned long long)korb_mp_getlimbn(z, (korb_mp_size_t)i));
        korb_mp_clear(z);
        return RESULT_OK(LONG2FIX(n));
    }
    if (FIX2LONG(KORB_REF_GET(self)) >= 0)
        return RESULT_OK(LONG2FIX(__builtin_popcountll((unsigned long long)FIX2LONG(KORB_REF_GET(self)))));
  negative:
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit_count is undefined for negative integers");
}
static RESULT korb_m_int_digits(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t base = 10;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_BIGNUM_P(KORB_SLICE_GET(a, 0))) {   /* a Bignum radix: divmod by it (CRuby) */
        korb_mp_t bz; korb_to_mpz(KORB_SLICE_GET(a, 0), bz);
        if (korb_mp_sgn(bz) < 0) { korb_mp_clear(bz); return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative radix"); }
        if (KORB_BIGNUM_P(KORB_REF_GET(self)) ? korb_mp_sgn(VAL2BIG(KORB_REF_GET(self))->z) < 0 : SELF_INT < 0) {
            korb_mp_clear(bz); return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "out of domain");
        }
        korb_mp_t z, r; korb_to_mpz(KORB_REF_GET(self), z); korb_mp_init(r);
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
        do {
            korb_mp_fdiv_qr(z, r, z, bz);
            const RESULT dr = korb_big_from_mpz(c, slots + 1, r);
            if (UNLIKELY(dr.state != KORB_NORMAL)) { korb_mp_clear(z); korb_mp_clear(r); korb_mp_clear(bz); return dr; }
            slots[1] = dr.value;
            const RESULT pr = korb_ary_push_val(c, slots + 2, dst, slots[1]);
            if (UNLIKELY(pr.state != KORB_NORMAL)) { korb_mp_clear(z); korb_mp_clear(r); korb_mp_clear(bz); return pr; }
        } while (korb_mp_sgn(z) > 0);
        korb_mp_clear(z); korb_mp_clear(r); korb_mp_clear(bz);
        return RESULT_OK(KORB_REF_GET(dst));
    }
    if (KORB_SLICE_LEN(a) >= 1) {
        korb_value bv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_to_index(bv, &base))) {       /* coerce the radix via #to_int (before self is read) */
            RESULT cr = korb_coerce_to_int(c, slots, &bv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(bv, &base)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
        }
        if (base < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative radix");
        if (base < 2) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid radix %ld", (long)base);
    }
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) {
        korb_mp_t z; korb_to_mpz(KORB_REF_GET(self), z);   /* GMP copy: independent of the GC heap, survives the allocs below */
        if (korb_mp_sgn(z) < 0) { korb_mp_clear(z); return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "out of domain"); }
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 8)));
        if (korb_mp_sgn(z) == 0) {
            CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(0)));
        } else if ((base & (base - 1)) == 0 && base <= ((korb_sword_t)1 << 32)) {   /* a power of two: bit slices of one export */
            const int bits = __builtin_ctzll((unsigned long long)base);
            size_t nb = 0;
            uint8_t *const by = (uint8_t *)korb_mp_export(NULL, &nb, -1, 1, 0, 0, z);
            const uint64_t total = (uint64_t)nb * 8;
            uint64_t top = total;                       /* past the highest set bit */
            while (top > 0 && !((by[(top - 1) / 8] >> ((top - 1) % 8)) & 1)) top--;
            for (uint64_t at = 0; at < top; at += (uint64_t)bits) {
                uint64_t v = 0;
                for (int k = 0; k < bits && at + (uint64_t)k < top; k++)
                    v |= (uint64_t)((by[(at + (uint64_t)k) / 8] >> ((at + (uint64_t)k) % 8)) & 1) << k;
                const RESULT pr = korb_ary_push_val(c, slots + 1, dst, LONG2FIX((korb_sword_t)v));
                if (UNLIKELY(pr.state != KORB_NORMAL)) { free(by); korb_mp_clear(z); return pr; }
            }
            free(by);
        } else {
            /* base^k per division (k digits of one remainder): a tenth of the passes over z for base 10 */
            unsigned long bk = (unsigned long)base; int k = 1;
            while (bk <= ULONG_MAX / (unsigned long)base) { bk *= (unsigned long)base; k++; }
            while (korb_mp_sgn(z) > 0) {
                unsigned long r = korb_mp_fdiv_q_ui(z, z, bk);   /* z = z/base^k, returns z%base^k */
                for (int j = 0; j < k && (r > 0 || korb_mp_sgn(z) > 0); j++) {
                    const RESULT pr = korb_ary_push_val(c, slots + 1, dst, LONG2FIX((korb_sword_t)(r % (unsigned long)base)));
                    if (UNLIKELY(pr.state != KORB_NORMAL)) { korb_mp_clear(z); return pr; }
                    r /= (unsigned long)base;
                }
            }
        }
        korb_mp_clear(z);
        return RESULT_OK(KORB_REF_GET(dst));
    }
    korb_sword_t n = SELF_INT;
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "out of domain");
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    do {
        CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(n % base)));
        n /= base;
    } while (n > 0);
    return RESULT_OK(KORB_REF_GET(dst));
}

