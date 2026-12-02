/* koruby_precise — bignum backend: mini-gmp (vendor/mini-gmp, GMP 6.3.0).
 *
 * Real arbitrary precision like the GMP backend, with no outside library: for
 * builds that cannot bring libgmp (wasm32).  mini-gmp has GMP's mpz/mpq API, so
 * most of this is the same rename as bignum_gmp.h.  The differences:
 *   - _si / _ui take long, which is 32-bit on wasm32; koruby's values are
 *     64-bit (korb_mp_si_t), so those go through the korb_mpg_* wrappers below
 *   - mpz_get_d_2exp and gmp_fprintf are not in mini-gmp
 * See bignum_backend.h for the backend contract. */
#ifndef KORB_BIGNUM_MINIGMP_H
#define KORB_BIGNUM_MINIGMP_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <float.h>
#include "vendor/mini-gmp/mini-gmp.h"
#include "vendor/mini-gmp/mini-mpq.h"
#include "aro_gc_effect.h"   /* ARO_NOGC_TRUST */

typedef mpz_t       korb_mp_t;
typedef mpz_srcptr  korb_mp_srcptr;
typedef mpz_ptr     korb_mp_ptr;
typedef mp_limb_t   korb_mp_limb_t;
typedef mp_size_t   korb_mp_size_t;
typedef mp_bitcnt_t korb_mp_bitcnt_t;
typedef int64_t     korb_mp_si_t;   /* not long: wasm32 has a 32-bit long */
typedef uint64_t    korb_mp_ui_t;

/* The long range mini-gmp takes directly.  KORB_MINIGMP_NARROW: a test hook that
 * takes the wasm32 paths on a 64-bit host. */
#ifdef KORB_MINIGMP_NARROW
#  define KORB_MPG_LMIN  ((int64_t)INT32_MIN)
#  define KORB_MPG_LMAX  ((int64_t)INT32_MAX)
#  define KORB_MPG_ULMAX ((uint64_t)UINT32_MAX)
#else
#  define KORB_MPG_LMIN  ((int64_t)LONG_MIN)
#  define KORB_MPG_LMAX  ((int64_t)LONG_MAX)
#  define KORB_MPG_ULMAX ((uint64_t)ULONG_MAX)
#endif

static inline void korb_mpg_set_u64(mpz_ptr r, const uint64_t v) {
    if (v <= KORB_MPG_ULMAX) {
        mpz_set_ui(r, (unsigned long)v);
    } else {
        mpz_set_ui(r, (unsigned long)(v >> 32));
        mpz_mul_2exp(r, r, 32);
        mpz_add_ui(r, r, (unsigned long)(v & 0xffffffffu));
    }
}
static inline void korb_mpg_set_s64(mpz_ptr r, const int64_t v) {
    if (v >= KORB_MPG_LMIN && v <= KORB_MPG_LMAX) {
        mpz_set_si(r, (long)v);
    } else {
        korb_mpg_set_u64(r, v < 0 ? 0u - (uint64_t)v : (uint64_t)v);
        if (v < 0) mpz_neg(r, r);
    }
}
/* the low 64 bits of |z|, as mpz_get_ui does with a 64-bit long */
static inline uint64_t korb_mpg_get_u64(mpz_srcptr z) {
    if (sizeof(mp_limb_t) >= sizeof(uint64_t)) return (uint64_t)mpz_getlimbn(z, 0);
    return (uint64_t)mpz_getlimbn(z, 0) | (uint64_t)mpz_getlimbn(z, 1) << 32;
}
static inline int64_t korb_mpg_get_s64(mpz_srcptr z) {
    const uint64_t u = korb_mpg_get_u64(z);
    return (int64_t)(mpz_sgn(z) < 0 ? 0u - u : u);
}
static inline int korb_mpg_fits_s64(mpz_srcptr z) {
    const size_t bits = mpz_sizeinbase(z, 2);
    return bits <= 63 || (bits == 64 && mpz_sgn(z) < 0 && mpz_scan1(z, 0) == 63);   /* the last: INT64_MIN */
}
static inline int korb_mpg_fits_u64(mpz_srcptr z) {
    return mpz_sgn(z) >= 0 && mpz_sizeinbase(z, 2) <= 64;
}

static inline void korb_mp_init_set_si(mpz_ptr r, const korb_mp_si_t v) { mpz_init(r); korb_mpg_set_s64(r, v); }
static inline void korb_mp_init_set_ui(mpz_ptr r, const korb_mp_ui_t v) { mpz_init(r); korb_mpg_set_u64(r, v); }
static inline void korb_mp_set_ui(mpz_ptr r, const korb_mp_ui_t v)      { korb_mpg_set_u64(r, v); }
static inline korb_mp_si_t korb_mp_get_si(mpz_srcptr z)      { return korb_mpg_get_s64(z); }
static inline korb_mp_ui_t korb_mp_get_ui(mpz_srcptr z)      { return korb_mpg_get_u64(z); }
static inline int korb_mp_fits_slong_p(mpz_srcptr z)         { return korb_mpg_fits_s64(z); }
static inline int korb_mp_fits_ulong_p(mpz_srcptr z)         { return korb_mpg_fits_u64(z); }

#define KORB_MPG_UI_OP(name, full)                                                  \
static inline void korb_mp_##name(mpz_ptr r, mpz_srcptr a, const korb_mp_ui_t b) {   \
    if (b <= KORB_MPG_ULMAX) {                                                      \
        mpz_##name(r, a, (unsigned long)b);                                         \
    } else {                                                                        \
        mpz_t t; mpz_init(t); korb_mpg_set_u64(t, b); full(r, a, t); mpz_clear(t);  \
    }                                                                               \
}
KORB_MPG_UI_OP(add_ui, mpz_add)
KORB_MPG_UI_OP(sub_ui, mpz_sub)
KORB_MPG_UI_OP(mul_ui, mpz_mul)
#undef KORB_MPG_UI_OP

static inline int korb_mp_cmp_ui(mpz_srcptr a, const korb_mp_ui_t b) {
    if (b <= KORB_MPG_ULMAX) return mpz_cmp_ui(a, (unsigned long)b);
    mpz_t t; mpz_init(t); korb_mpg_set_u64(t, b);
    const int c = mpz_cmp(a, t);
    mpz_clear(t);
    return c;
}
static inline int korb_mp_cmpabs_ui(mpz_srcptr a, const korb_mp_ui_t b) {
    if (b <= KORB_MPG_ULMAX) return mpz_cmpabs_ui(a, (unsigned long)b);
    mpz_t t; mpz_init(t); korb_mpg_set_u64(t, b);
    const int c = mpz_cmpabs(a, t);
    mpz_clear(t);
    return c;
}
static inline korb_mp_ui_t korb_mp_fdiv_q_ui(mpz_ptr q, mpz_srcptr a, const korb_mp_ui_t b) {
    if (b <= KORB_MPG_ULMAX) return mpz_fdiv_q_ui(q, a, (unsigned long)b);
    mpz_t d, r; mpz_init(d); mpz_init(r); korb_mpg_set_u64(d, b);
    mpz_fdiv_qr(q, r, a, d);
    const uint64_t u = korb_mpg_get_u64(r);
    mpz_clear(d); mpz_clear(r);
    return u;
}
/* a**e for an e past ULONG_MAX: a**e == (a**hi)**(2**32) * a**lo */
static inline void korb_mp_pow_ui(mpz_ptr r, mpz_srcptr a, const korb_mp_ui_t e) {
    if (e <= KORB_MPG_ULMAX) {
        mpz_pow_ui(r, a, (unsigned long)e);
    } else {
        mpz_t hi, lo; mpz_init(hi); mpz_init(lo);
        mpz_pow_ui(hi, a, (unsigned long)(e >> 32));
        mpz_pow_ui(hi, hi, 1ul << 16);
        mpz_pow_ui(hi, hi, 1ul << 16);
        mpz_pow_ui(lo, a, (unsigned long)(e & 0xffffffffu));
        mpz_mul(r, hi, lo);
        mpz_clear(hi); mpz_clear(lo);
    }
}
static inline void korb_mp_ui_pow_ui(mpz_ptr r, const korb_mp_ui_t b, const korb_mp_ui_t e) {
    korb_mpg_set_u64(r, b);
    korb_mp_pow_ui(r, r, e);
}

/* v == d * 2**e, |d| in [0.5, 1), truncated as GMP's */
static inline double korb_mp_get_d_2exp(long *const e, mpz_srcptr z) {
    if (mpz_sgn(z) == 0) { *e = 0; return 0.0; }
    const size_t bits = mpz_sizeinbase(z, 2);
    *e = (long)bits;
    if (bits <= DBL_MANT_DIG) return ldexp(mpz_get_d(z), -(int)bits);
    mpz_t t; mpz_init(t);
    mpz_tdiv_q_2exp(t, z, (mp_bitcnt_t)(bits - DBL_MANT_DIG));
    const double d = ldexp(mpz_get_d(t), -DBL_MANT_DIG);
    mpz_clear(t);
    return d;
}

/* gmp_fprintf's "%<flags><width>[.<prec>]Zd", the only form koruby passes */
static inline int korb_mp_fprintf(FILE *const f, const char *spec, mpz_srcptr z) {
    bool minus = false, plus = false, space = false, zero = false;
    for (spec++; *spec && strchr("-+ 0#", *spec); spec++) {
        if (*spec == '-') minus = true;
        else if (*spec == '+') plus = true;
        else if (*spec == ' ') space = true;
        else if (*spec == '0') zero = true;
    }
    long width = 0, prec = -1;
    for (; *spec >= '0' && *spec <= '9'; spec++) width = width * 10 + (*spec - '0');
    if (*spec == '.') {
        prec = 0;
        for (spec++; *spec >= '0' && *spec <= '9'; spec++) prec = prec * 10 + (*spec - '0');
    }
    char *const digits = mpz_get_str(NULL, 10, z);
    const char *ds = digits[0] == '-' ? digits + 1 : digits;
    if (prec == 0 && mpz_sgn(z) == 0) ds = "";
    const long nd = (long)strlen(ds);
    const char sign = mpz_sgn(z) < 0 ? '-' : plus ? '+' : space ? ' ' : 0;
    const long nz = prec > nd ? prec - nd : 0;                      /* zeros from the precision */
    const long body = (sign ? 1 : 0) + nz + nd;
    const long pad = width > body ? width - body : 0;
    const bool zpad = zero && !minus && prec < 0;
    long n = 0;
    if (!minus && !zpad) for (long i = 0; i < pad; i++) n += fputc(' ', f) != EOF;
    if (sign) n += fputc(sign, f) != EOF;
    if (zpad) for (long i = 0; i < pad; i++) n += fputc('0', f) != EOF;
    for (long i = 0; i < nz; i++) n += fputc('0', f) != EOF;
    n += (long)fwrite(ds, 1, (size_t)nd, f);
    if (minus) for (long i = 0; i < pad; i++) n += fputc(' ', f) != EOF;
    void (*freefn)(void *, size_t);
    mp_get_memory_functions(NULL, NULL, &freefn);
    freefn(digits, strlen(digits) + 1);
    return (int)n;
}

#define korb_mp_abs          mpz_abs
#define korb_mp_add          mpz_add
#define korb_mp_and          mpz_and
#define korb_mp_cdiv_q       mpz_cdiv_q
#define korb_mp_cdiv_qr      mpz_cdiv_qr
#define korb_mp_clear        mpz_clear
#define korb_mp_cmp          mpz_cmp
#define korb_mp_com          mpz_com
#define korb_mp_divexact     mpz_divexact
#define korb_mp_even_p       mpz_even_p
#define korb_mp_export       mpz_export
#define korb_mp_fdiv_q       mpz_fdiv_q
#define korb_mp_fdiv_q_2exp  mpz_fdiv_q_2exp
#define korb_mp_fdiv_qr      mpz_fdiv_qr
#define korb_mp_fdiv_r       mpz_fdiv_r
#define korb_mp_gcd          mpz_gcd
#define korb_mp_get_d        mpz_get_d
#define korb_mp_get_str      mpz_get_str
#define korb_mp_getlimbn     mpz_getlimbn
#define korb_mp_import       mpz_import
#define korb_mp_init         mpz_init
#define korb_mp_init_set     mpz_init_set
#define korb_mp_init_set_d   mpz_init_set_d
#define korb_mp_init_set_str mpz_init_set_str
#define korb_mp_ior          mpz_ior
#define korb_mp_lcm          mpz_lcm
#define korb_mp_mul          mpz_mul
#define korb_mp_mul_2exp     mpz_mul_2exp
#define korb_mp_neg          mpz_neg
#define korb_mp_odd_p        mpz_odd_p
#define korb_mp_powm         mpz_powm
#define korb_mp_set_d        mpz_set_d
#define korb_mp_sgn          mpz_sgn
#define korb_mp_size         mpz_size
#define korb_mp_sizeinbase   mpz_sizeinbase
#define korb_mp_sqrt         mpz_sqrt
#define korb_mp_sub          mpz_sub
#define korb_mp_swap         mpz_swap
#define korb_mp_tdiv_qr      mpz_tdiv_qr
#define korb_mp_xor          mpz_xor

/* 有理数 (Rational の内部計算で使う)。 */
typedef mpq_t      korb_mq_t;
typedef mpq_srcptr korb_mq_srcptr;
typedef mpq_ptr    korb_mq_ptr;
#define korb_mq_add            mpq_add
#define korb_mq_canonicalize   mpq_canonicalize
#define korb_mq_clear          mpq_clear
#define korb_mq_cmp            mpq_cmp
#define korb_mq_denref         mpq_denref
#define korb_mq_div            mpq_div
#define korb_mq_div_2exp       mpq_div_2exp
#define korb_mq_get_d          mpq_get_d
#define korb_mq_init           mpq_init
#define korb_mq_numref         mpq_numref
#define korb_mq_set_d          mpq_set_d
#define korb_mq_set_den        mpq_set_den
#define korb_mq_set_num        mpq_set_num
#define korb_mq_set_str        mpq_set_str
#define korb_mq_set_z          mpq_set_z
#define korb_mq_sgn            mpq_sgn
static inline void korb_mq_set_si(mpq_ptr q, const korb_mp_si_t n, const korb_mp_ui_t d) {
    korb_mpg_set_s64(mpq_numref(q), n);
    korb_mpg_set_u64(mpq_denref(q), d);
}

typedef struct { void (*fn)(void *, size_t); } korb_nogc_mp_free;   /* GMP's allocator: koruby installs none, so libc's */
static inline void korb_mp_strfree(char *s, size_t n) {
    void (*freefn)(void *, size_t);
    mp_get_memory_functions(NULL, NULL, &freefn);
    ARO_NOGC_TRUST(korb_nogc_mp_free, freefn).fn(s, n);
}

static inline size_t korb_mp_extbytes(korb_mp_srcptr z) {
    return (size_t)mpz_size(z) * sizeof(mp_limb_t);
}
static inline void korb_mp_free(korb_mp_ptr z) { mpz_clear(z); }

#endif
