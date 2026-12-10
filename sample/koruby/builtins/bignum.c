/* koruby — bignum.c: Integer の多倍長意味論。
 *
 * 多倍長そのものは backend (korb_mp_*, bignum_backend.h) が持ち、このファイルは
 * その上に Ruby の Integer を組み立てる。backend には依存しない。
 *
 * #included into korb_runtime.c's TU. */

/* Digits past a word's worth, kept as text and converted once: z = z*base + d per digit is quadratic. */
typedef struct { char *p; uint32_t n, cap; } KorbDigits;
static void korb_digits_push(KorbDigits *const dg, const char ch) {
    if (dg->n + 1 >= dg->cap) {
        dg->cap = dg->cap ? dg->cap * 2 : 64;
        char *const np = realloc(dg->p, dg->cap);
        if (!np) { fprintf(stderr, "koruby: out of memory (digits)\n"); abort(); }
        dg->p = np;
    }
    dg->p[dg->n++] = ch;
}
/* z (initialised here) = head * base^n + the pushed digits; frees the buffer */
static void korb_digits_finish_si(korb_mp_ptr z, const korb_sword_t head, KorbDigits *const dg, const int base) {
    korb_mp_init_set_si(z, (korb_mp_si_t)head);
    if (dg->n) {
        dg->p[dg->n] = 0;
        korb_mp_t rest, pw;
        korb_mp_init_set_str(rest, dg->p, base);
        korb_mp_init(pw); korb_mp_ui_pow_ui(pw, (unsigned long)base, dg->n);
        korb_mp_mul(z, z, pw); korb_mp_add(z, z, rest);
        korb_mp_clear(rest); korb_mp_clear(pw);
    }
    free(dg->p); dg->p = NULL; dg->n = dg->cap = 0;
}

/* Initialise a local temp mpz from a Fixnum / Bignum korb_value.  Caller korb_mp_clear's
 * it.  The copy is independent of the GC heap, so it survives later allocs. */
static void korb_to_mpz(korb_value v, korb_mp_t out) {
    if (FIXNUM_P(v)) korb_mp_init_set_si(out, (korb_mp_si_t)FIX2LONG(v));
    else if (KORB_BIGNUM_P(v)) korb_mp_init_set(out, VAL2BIG(v)->z);
    else __builtin_unreachable();   /* callers pass an Integer: drops the path gcc warned on with mini-gmp inlined (-Wstringop-overread) */
}
/* Normalise an mpz result → Fixnum when it fits, else a fresh Bignum object. */
static RESULT korb_big_from_mpz(CTX *c, korb_value *slots, const korb_mp_t src) {
    if (korb_mp_fits_slong_p(src)) {
        const korb_mp_si_t v = korb_mp_get_si(src);
        if (FIXABLE((korb_sword_t)v)) return RESULT_OK(LONG2FIX((korb_sword_t)v));
    }
    KorbBignum *b = korb_alloc(c, slots, sizeof(KorbBignum), KORB_OBJ_BIGNUM);   /* may GC; src is local */
    korb_mp_init_set(b->z, src);
    aro_gc_finalize_register(c, b);   /* free the mpz limbs (AROH_FINALIZE → korb_mp_clear) when b is collected */
    aro_gc_account_external(c, (ssize_t)korb_mp_extbytes(b->z));   /* limbs are external malloc → GC pressure (immutable, so the matching -delta is in AROH_FINALIZE) */
    return RESULT_OK((korb_value)b);
}
/* n / d (Integers, d != 0) as the nearest double: a 128-bit quotient with the
 * remainder folded in as a sticky bit, then one round to 53 bits.  (mpq_get_d
 * truncates, and n.to_d / d.to_d rounds twice or overflows.) */
double korb_int_ratio_to_d(korb_value num, korb_value den) {
    korb_mp_t a, b, q, r;
    korb_to_mpz(num, a); korb_to_mpz(den, b);
    const int sg = korb_mp_sgn(a) * korb_mp_sgn(b);
    korb_mp_abs(a, a); korb_mp_abs(b, b);
    if (sg == 0) { korb_mp_clear(a); korb_mp_clear(b); return 0.0; }
    const long s = 128 + (long)korb_mp_sizeinbase(b, 2) - (long)korb_mp_sizeinbase(a, 2);
    if (s > 0) korb_mp_mul_2exp(a, a, (korb_mp_bitcnt_t)s);
    else if (s < 0) korb_mp_mul_2exp(b, b, (korb_mp_bitcnt_t)(-s));
    korb_mp_init(q); korb_mp_init(r);
    korb_mp_tdiv_qr(q, r, a, b);                        /* n/d = q * 2^-s, q has 128..129 bits */
    const long nb = (long)korb_mp_sizeinbase(q, 2);
    korb_mp_fdiv_q_2exp(a, q, (korb_mp_bitcnt_t)(nb - 64));   /* the top 64 bits */
    uint64_t t = (uint64_t)korb_mp_get_ui(a);
    korb_mp_mul_2exp(b, a, (korb_mp_bitcnt_t)(nb - 64));
    if (korb_mp_sgn(r) != 0 || korb_mp_cmp(b, q) != 0) t |= 1;   /* sticky: below the rounding bit */
    korb_mp_clear(a); korb_mp_clear(b); korb_mp_clear(q); korb_mp_clear(r);
    const double m = ldexp((double)t, (int)(nb - 64 - s));
    return sg < 0 ? -m : m;
}
/* korb_mp_get_d truncates toward zero; CRuby rounds an Integer to the nearest double
 * (ties to even), so (10**308).to_f == 1.0e308, not 9.999...e307.  Take the
 * truncated value and its neighbour toward ±Inf, then pick whichever is closer
 * by exact mpz distance (tie → the candidate with an even significand bit). */
double korb_big_to_d(korb_value v) {
    korb_mp_srcptr z = VAL2BIG(v)->z;
    const double lo = korb_mp_get_d(z);                       /* |lo| <= |z| (toward zero) */
    if (isinf(lo)) return lo;                             /* magnitude overflows double */
    const double hi = nextafter(lo, lo < 0 ? -HUGE_VAL : HUGE_VAL);
    if (isinf(hi)) {                                      /* lo is the max finite: from half an ulp above (tie → even) it is Inf */
        korb_mp_t zh2, dl2, dh2;
        korb_mp_init(zh2); korb_mp_init(dl2); korb_mp_init(dh2);
        korb_mp_set_ui(zh2, 1); korb_mp_mul_2exp(zh2, zh2, DBL_MAX_EXP);
        korb_mp_set_d(dl2, fabs(lo)); korb_mp_abs(dh2, z);
        korb_mp_sub(dl2, dh2, dl2);                       /* |z| - |lo| */
        korb_mp_sub(dh2, zh2, dh2);                       /* 2^1024 - |z| */
        const bool over = korb_mp_cmp(dh2, dl2) <= 0;
        korb_mp_clear(zh2); korb_mp_clear(dl2); korb_mp_clear(dh2);
        return over ? (lo < 0 ? -HUGE_VAL : HUGE_VAL) : lo;
    }
    korb_mp_t zl, zh, dl, dh;
    korb_mp_init(zl); korb_mp_init(zh); korb_mp_init(dl); korb_mp_init(dh);
    korb_mp_set_d(zl, lo); korb_mp_set_d(zh, hi);
    korb_mp_sub(dl, z, zl); korb_mp_abs(dl, dl);                  /* |z - lo| */
    korb_mp_sub(dh, zh, z); korb_mp_abs(dh, dh);                  /* |hi - z| */
    const int cmp = korb_mp_cmp(dh, dl);                      /* <0: hi nearer, >0: lo nearer */
    double r = lo;
    if (cmp < 0) r = hi;
    else if (cmp == 0) {                                  /* exact tie → round to even significand */
        uint64_t hbits; __builtin_memcpy(&hbits, &hi, sizeof hbits);
        r = (hbits & 1u) == 0 ? hi : lo;
    }
    korb_mp_clear(zl); korb_mp_clear(zh); korb_mp_clear(dl); korb_mp_clear(dh);
    return r;
}

/* Integer +,-,*,/,% (op 0..4) over Fixnum/Bignum; result normalised. */
RESULT korb_int_arith(CTX *c, korb_value *slots, korb_value a, korb_value b, int op, uint32_t line) {
    korb_mp_t za, zb, zr;
    korb_to_mpz(a, za); korb_to_mpz(b, zb); korb_mp_init(zr);
    bool ok = true;
    switch (op) {
      case 0: korb_mp_add(zr, za, zb); break;
      case 1: korb_mp_sub(zr, za, zb); break;
      case 2: korb_mp_mul(zr, za, zb); break;
      case 3: case 4:
        if (korb_mp_sgn(zb) == 0) { ok = false; break; }
        if (op == 3) korb_mp_fdiv_q(zr, za, zb);    /* Ruby floor division */
        else         korb_mp_fdiv_r(zr, za, zb);    /* floored modulo (sign of divisor) */
        break;
      default: ok = false; break;
    }
    korb_mp_clear(za); korb_mp_clear(zb);
    if (UNLIKELY(!ok)) { korb_mp_clear(zr); return korb_raise(c, slots, KORB_E_ZERODIV, line, "divided by 0"); }
    RESULT r = korb_big_from_mpz(c, slots, zr);
    korb_mp_clear(zr);
    return r;
}
/* Integer &,|,^ (op 0..2) over Fixnum/Bignum; two's-complement semantics for
 * negatives (GMP matches Ruby).  Result normalised back to Fixnum when it fits. */
RESULT korb_int_bitwise(CTX *c, korb_value *slots, korb_value a, korb_value b, int op) {
    korb_mp_t za, zb, zr;
    korb_to_mpz(a, za); korb_to_mpz(b, zb); korb_mp_init(zr);
    switch (op) {
      case 0: korb_mp_and(zr, za, zb); break;
      case 1: korb_mp_ior(zr, za, zb); break;
      default: korb_mp_xor(zr, za, zb); break;
    }
    korb_mp_clear(za); korb_mp_clear(zb);
    RESULT r = korb_big_from_mpz(c, slots, zr);
    korb_mp_clear(zr);
    return r;
}
/* Integer divmod family over Fixnum/Bignum operands (op 0 div=floor quotient,
 * 1 modulo=floored remainder, 2 divmod=[q,r], 3 remainder=truncated remainder).
 * Results normalised back to Fixnum when they fit. */
RESULT korb_int_intdiv(CTX *c, korb_value *slots, korb_value a, korb_value b, int op) {
    korb_mp_t za, zb, zq, zr;
    korb_to_mpz(a, za); korb_to_mpz(b, zb);
    if (UNLIKELY(korb_mp_sgn(zb) == 0)) { korb_mp_clear(za); korb_mp_clear(zb); return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0"); }
    korb_mp_init(zq); korb_mp_init(zr);
    if (op == 3) korb_mp_tdiv_qr(zq, zr, za, zb);          /* truncated (remainder) */
    else         korb_mp_fdiv_qr(zq, zr, za, zb);          /* floored (div / modulo / divmod) */
    korb_mp_clear(za); korb_mp_clear(zb);
    RESULT r;
    if (op == 0)                  r = korb_big_from_mpz(c, slots, zq);
    else if (op == 1 || op == 3)  r = korb_big_from_mpz(c, slots, zr);
    else {                                              /* divmod → [q, r] */
        slots[0] = korb_big_from_mpz(c, slots, zq).value;        /* park (rooted across next alloc) */
        slots[1] = korb_big_from_mpz(c, slots + 1, zr).value;
        slots[2] = korb_ary_new(c, slots + 2, 2).value;
        korb_ref dst = KORB_REF_AT(&slots[2]);
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[1]));
        r = RESULT_OK(slots[2]);
    }
    korb_mp_clear(zq); korb_mp_clear(zr);
    return r;
}
/* base ** exp (both Integer).  Negative exp → Rational (delegated by caller for
 * the Fixnum case; here exp>=0 expected — negative falls back to a float-free
 * Rational via korb_rat_new). */
RESULT korb_int_pow(CTX *c, korb_value *slots, korb_value base, korb_value expv, uint32_t line) {
    (void)line;
    if (FIXNUM_P(expv) && FIX2LONG(expv) < 0) {           /* a ** -n → Rational(1, a**n) */
        korb_mp_t zb, zr; korb_to_mpz(base, zb);
        const korb_mp_ui_t e = (korb_mp_ui_t)(-FIX2LONG(expv));
        if (korb_mp_cmpabs_ui(zb, 1) > 0 && (double)e * (double)korb_mp_sizeinbase(zb, 2) > 1073741824.0) {
            korb_mp_clear(zb);
            return korb_raise(c, slots, KORB_E_ARGUMENT, line, "exponent is too large");
        }
        korb_mp_init(zr);
        korb_mp_pow_ui(zr, zb, e);
        korb_mp_clear(zb);
        RESULT denr = korb_big_from_mpz(c, slots, zr);     /* a**n (normalised) */
        korb_mp_clear(zr);
        if (UNLIKELY(denr.state != KORB_NORMAL)) return denr;
        if (FIXNUM_P(denr.value)) {
            korb_sword_t d = FIX2LONG(denr.value);
            if (d == 1 || d == -1) return RESULT_OK(LONG2FIX(d));   /* 1/±1 → Integer (CRuby) */
            return korb_rat_new(c, slots, 1, d);
        }
        slots[0] = denr.value;                             /* a Bignum denominator */
        return korb_rat_new_v(c, slots + 1, LONG2FIX(1), slots[0]);
    }
    korb_mp_t zb; korb_to_mpz(base, zb);
    const int base_mag = korb_mp_cmpabs_ui(zb, 1);            /* <0: |base|=0, ==0: |base|=1, >0: |base|>=2 */
    if (base_mag <= 0) {                                  /* 0/1/-1 ** e is trivial even for a huge e */
        int res;
        if (korb_mp_sgn(zb) == 0) {                       /* 0**0 = 1, 0 ** (e>0) = 0, 0 ** (e<0) divides by zero */
            const bool neg = FIXNUM_P(expv) ? FIX2LONG(expv) < 0 : (KORB_BIGNUM_P(expv) && korb_mp_sgn(VAL2BIG(expv)->z) < 0);
            if (neg) { korb_mp_clear(zb); return korb_raise(c, slots, KORB_E_ZERODIV, line, "divided by 0"); }
            res = (expv == LONG2FIX(0)) ? 1 : 0;
        }
        else if (base_mag == 0 && korb_mp_sgn(zb) > 0) res = 1;   /* 1 ** e = 1 */
        else { bool even = FIXNUM_P(expv) ? (FIX2LONG(expv) % 2 == 0)   /* -1 ** e */
                                          : ({ korb_mp_t ze; korb_to_mpz(expv, ze); bool ev = korb_mp_even_p(ze); korb_mp_clear(ze); ev; });
               res = even ? 1 : -1; }
        korb_mp_clear(zb);
        return RESULT_OK(LONG2FIX(res));
    }
    korb_mp_ui_t e;
    if (FIXNUM_P(expv)) e = (korb_mp_ui_t)FIX2LONG(expv);
    else {
        korb_mp_t ze; korb_to_mpz(expv, ze);
        const bool fits = korb_mp_fits_ulong_p(ze) != 0;
        if (fits) e = korb_mp_get_ui(ze);
        korb_mp_clear(ze);
        if (!fits) { korb_mp_clear(zb); return korb_raise(c, slots, KORB_E_ARGUMENT, line, "exponent is too large"); }
    }
    /* |base|>=2: guard against an astronomically large result (CRuby raises rather
     * than trying to allocate it) — estimated result is e * bit_length(base) bits. */
    if ((double)e * (double)korb_mp_sizeinbase(zb, 2) > 1073741824.0) {   /* > 2^30 bits (~128 MB) */
        korb_mp_clear(zb);
        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "exponent is too large");
    }
    korb_mp_t zr; korb_mp_init(zr);
    korb_mp_pow_ui(zr, zb, e);
    korb_mp_clear(zb);
    RESULT r = korb_big_from_mpz(c, slots, zr);
    korb_mp_clear(zr);
    return r;
}
/* a << n (n>0) / a >> -n.  `amount` may be negative to shift right. */
RESULT korb_int_shift(CTX *c, korb_value *slots, korb_value a, korb_sword_t amount) {
    korb_mp_t za, zr; korb_to_mpz(a, za); korb_mp_init(zr);
    if (amount >= 0) korb_mp_mul_2exp(zr, za, (korb_mp_bitcnt_t)amount);
    else             korb_mp_fdiv_q_2exp(zr, za, (korb_mp_bitcnt_t)(-amount));
    korb_mp_clear(za);
    RESULT r = korb_big_from_mpz(c, slots, zr);
    korb_mp_clear(zr);
    return r;
}
/* compare two Integers (Fixnum/Bignum) → -1 / 0 / 1. */
int korb_int_cmp(korb_value a, korb_value b) {
    if (FIXNUM_P(a) && FIXNUM_P(b)) { korb_sword_t x = FIX2LONG(a), y = FIX2LONG(b); return x < y ? -1 : x > y ? 1 : 0; }
    korb_mp_t za, zb; korb_to_mpz(a, za); korb_to_mpz(b, zb);
    int r = korb_mp_cmp(za, zb);
    korb_mp_clear(za); korb_mp_clear(zb);
    return r < 0 ? -1 : r > 0 ? 1 : 0;
}
/* Exact <=> of an Integer `bi` against a double `d` (no precision loss from
 * casting a Bignum to double).  Returns -1/0/1, or 2 when d is NaN. */
int korb_big_flo_cmp(korb_value bi, double d) {
    if (d != d) return 2;                            /* NaN: incomparable */
    if (isinf(d)) return d > 0 ? -1 : 1;
    korb_mp_t z; korb_to_mpz(bi, z);
    const double fl = floor(d);
    korb_mp_t zd; korb_mp_init(zd); korb_mp_set_d(zd, fl);       /* fl integral → exact */
    const int c = korb_mp_cmp(z, zd);
    korb_mp_clear(zd); korb_mp_clear(z);
    if (c != 0) return c > 0 ? 1 : -1;
    return (d > fl) ? -1 : 0;                        /* bi == floor(d); a fractional d is larger */
}
/* unary minus of a Bignum (normalised). */
RESULT korb_big_neg(CTX *c, korb_value *slots, korb_value v) {
    korb_mp_t z; korb_to_mpz(v, z); korb_mp_neg(z, z);
    RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}

/* Integer.sqrt(n) — exact integer square root (floor of √n) for any non-negative
 * Integer; via korb_mp_sqrt so Bignums are exact (no Float rounding).  Class method. */
static RESULT korb_m_integer_sqrt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    korb_value n = KORB_SLICE_GET(a, 0);
    korb_mp_t z, r;
    if (UNLIKELY(KORB_COMPLEX_P(n))) {   /* Numeric#to_int: an exact-0 imaginary is its real part, else RangeError */
        if (VAL2CPX(n)->im != LONG2FIX(0)) return korb_raise_complex_conv(c, slots, n, "Integer");
        n = VAL2CPX(n)->re;
    }
    if (KORB_FLOAT_P(n)) {   /* Integer.sqrt(8.5) → isqrt(8) (CRuby truncates; NaN / Infinity raise) */
        const double d = korb_float_val(n);
        if (UNLIKELY(!isfinite(d)))
            return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(d) ? "NaN" : (d < 0 ? "-Infinity" : "Infinity"));
        korb_mp_init(z); korb_mp_set_d(z, trunc(d));
    } else {
        if (!KORB_INTEGER_P(n)) CHECK(korb_coerce_to_int(c, slots, &n));   /* #to_int */
        if (UNLIKELY(!KORB_INTEGER_P(n)))   /* Integer.sqrt words this one "of X into Integer" */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        korb_to_mpz(n, z);
    }
    if (UNLIKELY(korb_mp_sgn(z) < 0)) { korb_mp_clear(z); return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - \"isqrt\""); }
    korb_mp_init(r);
    korb_mp_sqrt(r, z);
    RESULT res = korb_big_from_mpz(c, slots, r);
    korb_mp_clear(z); korb_mp_clear(r);
    return res;
}
