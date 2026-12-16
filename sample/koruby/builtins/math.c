/* koruby — math.c: the Math module (module functions on Math's singleton).
 * #included into korb_runtime.c's TU (after set.c, for korb_obj_singleton). */
#include <math.h>
#include <float.h>   /* DBL_MAX / DBL_MIN / DBL_EPSILON for Float:: constants */

/* Coerce v to a double for a Math function: fast numeric path, else Float(v) via
 * #to_f (CRuby rb_to_float semantics — accepts any object that defines #to_f).
 * Returns a RAISE result (TypeError, or whatever #to_f raised) on failure. */
static RESULT korb_math_coerce_d(CTX *c, korb_value *slots, korb_value v, double *out) {
    if (UNLIKELY(c->vm->num_to_f_redefined) && !KORB_FLOAT_P(v) && korb_num_to_d(v, out)) {   /* an Integer / Rational */
        slots[0] = v;
        const RESULT fr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_f", 4), 0, 0);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        if (LIKELY(korb_num_to_d(fr.value, out))) return RESULT_OK(KORB_NIL);
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s to Float (%s#to_f gives %s)",
                          korb_coerce_name(c, slots[0]), korb_coerce_name(c, slots[0]), korb_coerce_name(c, fr.value));
    }
    if (LIKELY(korb_num2dbl_conv(v, out))) return RESULT_OK(KORB_NIL);
    slots[0] = v;                                   /* root for the dispatch + error message */
    /* CRuby rb_to_float: only a Numeric (subclass) is coerced via #to_f — a plain
     * object that merely defines #to_f is still rejected with TypeError. */
    bool numeric_to_f = KORB_COMPLEX_P(v);               /* Complex#to_f: the real part when the imaginary part is an exact 0, else RangeError */
    const uint32_t to_f = korb_intern_lit(c->vm, "to_f", 4);
    if (KORB_OBJECT_P(v)) {
        const korb_value numeric = korb_const_get(c->vm, korb_intern_lit(c->vm, "Numeric", 7));
        const korb_value vcls = korb_class_obj_of(c, v);
        const bool is_num = KORB_CLASS_P(numeric) && KORB_CLASS_P(vcls) && korb_class_le(vcls, numeric);
        numeric_to_f = is_num && korb_responds_to(c, v, to_f);
        if (is_num && !numeric_to_f) {                   /* rb_check_funcall: a #method_missing answering #to_f counts too */
            slots[1] = slots[0];                         /* v may be stale: respond_to_missing? ran Ruby */
            const RESULT cr = korb_check_funcall(c, slots + 2, &slots[1], to_f);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (KORB_TRUTHY(cr.value)) {
                if (LIKELY(korb_num_to_d(slots[1], out))) return RESULT_OK(KORB_NIL);
                const char *const on = korb_coerce_name(c, slots[0]);
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float (%s#to_f gives %s)", on, on, korb_coerce_name(c, slots[1]));
            }
        }
    }
    if (numeric_to_f) {
        RESULT fr = korb_send_impl(c, slots + 1, to_f, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        if (LIKELY(korb_num_to_d(fr.value, out))) return RESULT_OK(KORB_NIL);
        const char *const on = korb_coerce_name(c, slots[0]);   /* rb_to_float's conversion_mismatch */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float (%s#to_f gives %s)", on, on, korb_coerce_name(c, fr.value));
    }
    /* CRuby names nil/true/false literally, other types by class */
    const char *const tn = korb_coerce_name(c, slots[0]);
    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float", tn);
}

/* CRuby refines glibc's cbrt with one Newton step for correct rounding. */
static double korb_cbrt(double f) {
    double r = cbrt(f);
#if defined __GLIBC__
    if (isfinite(r) && r != 0.0) r = (2.0 * r + (f / r / r)) / 3.0;   /* Newton step (skip r==0: avoids 0/0) */
#endif
    return r;
}

/* inf_dom: ±Infinity input that gives NaN is out of domain too (asin / acos / acosh / atanh; sin / cos / tan of Infinity are plain NaN) */
#define KORB_MATH1X(nm, fn, inf_dom)                                                    \
    static RESULT korb_m_math_##nm(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
        (void)self; double x;                                                           \
        { RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &x); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; } \
        const double r_ = fn(x);                                                        \
        if (UNLIKELY(isnan(r_) && !isnan(x) && ((inf_dom) || !isinf(x))))   /* non-NaN input → NaN = out of domain */ \
            return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - %s", #nm); \
        return korb_float_new(c, slots, r_);                                            \
    }
#define KORB_MATH1(nm, fn) KORB_MATH1X(nm, fn, false)
#define KORB_MATH2(nm, fn)                                                              \
    static RESULT korb_m_math_##nm(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
        (void)self; double x, y;                                                        \
        { RESULT _c2 = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 1), &y); if (UNLIKELY(_c2.state != KORB_NORMAL)) return _c2; } /* the 2nd argument first (C's evaluation order in CRuby) */ \
        { RESULT _c1 = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &x); if (UNLIKELY(_c1.state != KORB_NORMAL)) return _c1; } \
        return korb_float_new(c, slots, fn(x, y));                                      \
    }

KORB_MATH1(cbrt, korb_cbrt)
/* CRuby rb_math_sqrt: a Complex gets its principal root; ±0.0 → 0.0 */
static RESULT korb_m_math_sqrt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value v = KORB_SLICE_GET(a, 0);
    double x;
    if (KORB_COMPLEX_P(v)) {
        double re, im;
        slots[0] = v;                                /* a Rational part's #to_f may move it */
        { RESULT _cr = korb_math_coerce_d(c, slots + 1, VAL2CPX(slots[0])->re, &re); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; }
        { RESULT _cr = korb_math_coerce_d(c, slots + 1, VAL2CPX(slots[0])->im, &im); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; }
        const double d = hypot(re, im);
        const double rr = sqrt((d + re) / 2.0), ri = sqrt((d - re) / 2.0);
        slots[0] = UNWRAP(korb_float_new(c, slots, rr));
        slots[1] = UNWRAP(korb_float_new(c, slots + 1, (!isnan(im) && signbit(im)) ? -ri : ri));
        return korb_cpx_new(c, slots + 2, slots[0], slots[1]);
    }
    { RESULT _cr = korb_math_coerce_d(c, slots, v, &x); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; }
    if (UNLIKELY(x < 0.0))
        return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - sqrt");
    return korb_float_new(c, slots, x == 0.0 ? 0.0 : sqrt(x));
}
KORB_MATH1(sin, sin)     KORB_MATH1(cos, cos)     KORB_MATH1(tan, tan)
KORB_MATH1X(asin, asin, true) KORB_MATH1X(acos, acos, true) KORB_MATH1(atan, atan)
KORB_MATH1(sinh, sinh)   KORB_MATH1(cosh, cosh)   KORB_MATH1(tanh, tanh)
KORB_MATH1(asinh, asinh) KORB_MATH1X(acosh, acosh, true) KORB_MATH1X(atanh, atanh, true)
KORB_MATH1(exp, exp)
KORB_MATH1(erf, erf)      KORB_MATH1(erfc, erfc)
KORB_MATH1(expm1, expm1)

/* n! for n = 0..22 — the range where a double is still exact.  CRuby returns
 * these verbatim so Math.gamma(n) == (n-1)! holds for small integer n. */
static const double korb_fact_table[] = {
    1.0, 1.0, 2.0, 6.0, 24.0, 120.0, 720.0, 5040.0, 40320.0, 362880.0,
    3628800.0, 39916800.0, 479001600.0, 6227020800.0, 87178291200.0,
    1307674368000.0, 20922789888000.0, 355687428096000.0, 6402373705728000.0,
    121645100408832000.0, 2432902008176640000.0, 51090942171709440000.0,
    1124000727777607680000.0,
};
static RESULT korb_m_math_gamma(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double x;
    { RESULT cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &x); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    if (isinf(x)) {
        if (signbit(x)) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - gamma");
        return korb_float_new(c, slots, HUGE_VAL);
    }
    double ip;
    if (modf(x, &ip) == 0.0) {                    /* integral argument */
        if (ip < 0) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - gamma");
        if (ip > 0 && ip - 1 < (double)(sizeof korb_fact_table / sizeof korb_fact_table[0]))
            return korb_float_new(c, slots, korb_fact_table[(int)ip - 1]);
    }
    return korb_float_new(c, slots, tgamma(x));
}

/* Decompose v into mantissa `d` and binary exponent `e` so v == d * 2**e, with
 * |d| in [0.5, 1) for a Bignum (via GMP, no double overflow) or the plain double
 * (e = 0) otherwise.  This lets Math.log{,2,10} stay finite for Bignums that
 * exceed the double range (e.g. Math.log2(2**10000) == 10000.0, not Infinity). */
/* false (coerce via #to_f) also when a reopened to_f must be called: a value a double holds */
static bool korb_math_frexp_val(const CTX *const c, const korb_value v, double *const d, long *const e) {
    if (KORB_BIGNUM_P(v)) {                                   /* v = d·2^e */
        *d = korb_mp_get_d_2exp(e, VAL2BIG(v)->z);
        if (*e < DBL_MAX_EXP) { *d = korb_big_to_d(v); *e = 0; }   /* a double holds it: rounded (big2dbl), as CRuby */
        else { *d = ldexp(*d, DBL_MANT_DIG); *e -= DBL_MANT_DIG; }
        return !(UNLIKELY(c->vm->num_to_f_redefined) && *e == 0);
    }
    double x;
    if (!korb_num_to_d(v, &x) || (UNLIKELY(c->vm->num_to_f_redefined) && !KORB_FLOAT_P(v))) return false;
    *d = x; *e = 0;
    return true;
}
static RESULT korb_m_math_log2(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double d; long e;
    if (UNLIKELY(!korb_math_frexp_val(c, KORB_SLICE_GET(a, 0), &d, &e))) {
        RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &d); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; e = 0;
    }
    const double r2 = log2(d) + (double)e;
    if (UNLIKELY(isnan(r2) && !isnan(d))) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - log2");
    return korb_float_new(c, slots, r2);
}
static RESULT korb_m_math_log10(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double d; long e;
    if (UNLIKELY(!korb_math_frexp_val(c, KORB_SLICE_GET(a, 0), &d, &e))) {
        RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &d); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; e = 0;
    }
    const double r10 = log10(d) + (double)e * 0.301029995663981195213738894724; /* + e·log10(2) */
    if (UNLIKELY(isnan(r10) && !isnan(d))) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - log10");
    return korb_float_new(c, slots, r10);
}
KORB_MATH2(atan2, atan2) KORB_MATH2(hypot, hypot)

/* Math.log1p: a Bignum past the double range is ln(d·2^e) (CRuby shifts it down and adds numbits·ln2) */
static RESULT korb_m_math_log1p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double d; long e;
    if (UNLIKELY(!korb_math_frexp_val(c, KORB_SLICE_GET(a, 0), &d, &e))) {
        RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &d); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; e = 0;
    }
    if (UNLIKELY(e != 0)) {
        if (UNLIKELY(d < 0)) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - log1p");   /* a negative Bignum */
        return korb_float_new(c, slots, log(d) + (double)e * M_LN2);
    }
    const double r = log1p(d);
    if (UNLIKELY(isnan(r) && !isnan(d))) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - log1p");
    return korb_float_new(c, slots, r);
}
/* Math.log(x) = ln; Math.log(x, base) = log_base(x).  Bignum-aware via frexp
 * decomposition so ln stays finite past the double range. */
static RESULT korb_m_math_log(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double d; long e;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    if (UNLIKELY(!korb_math_frexp_val(c, KORB_SLICE_GET(a, 0), &d, &e))) {
        RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &d); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; e = 0;
    }
    const double lnx = log(d) + (double)e * M_LN2;   /* ln(d·2^e) */
    if (UNLIKELY(isnan(lnx) && !isnan(d))) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - log");
    if (KORB_SLICE_LEN(a) >= 2) {
        double db; long eb;
        if (UNLIKELY(!korb_math_frexp_val(c, KORB_SLICE_GET(a, 1), &db, &eb))) {
            RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 1), &db); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; eb = 0;
        }
        /* CRuby's rb_math_log: a value a double holds is used as is (so log(2**101 + 1, 2) is 101.0; korb_math_frexp_val) */
        if (UNLIKELY(db < 0)) return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - log");
        if (d == 0.0) return korb_float_new(c, slots, db != 0.0 ? -HUGE_VAL : NAN);
        if (db == 0.0) return korb_float_new(c, slots, -0.0);
        if (e || eb) return korb_float_new(c, slots, (log2(d) + (double)e) / (log2(db) + (double)eb));   /* a shift of the base belongs to the denominator (CRuby ea478fb205) */
        return korb_float_new(c, slots, log2(d) / log2(db));
    }
    return korb_float_new(c, slots, lnx);
}
/* Math.ldexp(frac, exp) = frac * 2**exp. */
static RESULT korb_m_math_ldexp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double x; int ni;
    CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 1), &ni));   /* NUM2INT first (CRuby's evaluation order): #to_int, then the int range ("integer 2147483648 too big to convert to 'int'") */
    { RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &x); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; }
    return korb_float_new(c, slots, ldexp(x, ni));
}
/* Math.frexp(x) → [fraction, exponent]. */
static RESULT korb_m_math_frexp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double x; int e = 0;
    { RESULT _cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &x); if (UNLIKELY(_cr.state != KORB_NORMAL)) return _cr; }
    double frac = frexp(x, &e);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 2));
    korb_ref arr = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_float_new(c, slots + 1, frac));
    CHECK(korb_ary_push_val(c, slots + 2, arr, slots[1]));
    CHECK(korb_ary_push_val(c, slots + 2, arr, LONG2FIX(e)));
    return RESULT_OK(KORB_REF_GET(arr));
}
/* Math.lgamma(x) → [log|gamma(x)|, sign]. */
static RESULT korb_m_math_lgamma(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; double x;
    { RESULT cr = korb_math_coerce_d(c, slots, KORB_SLICE_GET(a, 0), &x); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    if (isinf(x) && signbit(x))                   /* CRuby: -Infinity is out of domain */
        return korb_raise(c, slots, KORB_E_MATH_DOMAIN, 0, "Numerical argument is out of domain - lgamma");
    int sign = 1;
    double v;
    if (isinf(x)) v = HUGE_VAL;                          /* CRuby math_lgamma: +Inf and ±0 before lgamma_r */
    else if (x == 0.0) { v = HUGE_VAL; sign = signbit(x) ? -1 : 1; }
    else v = lgamma_r(x, &sign);                         /* the sign of gamma, also at the poles (-1.0 → -1) */
    slots[0] = UNWRAP(korb_ary_new(c, slots, 2));
    korb_ref arr = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_float_new(c, slots + 1, v));
    CHECK(korb_ary_push_val(c, slots + 2, arr, slots[1]));
    CHECK(korb_ary_push_val(c, slots + 2, arr, LONG2FIX(sign)));
    return RESULT_OK(KORB_REF_GET(arr));
}

/* Register a Math module function (module_function semantics): a CFUNC both on
 * Math's singleton class (Math.sqrt) AND as an instance method on the module
 * itself, so `include Math` makes it callable (sqrt(x) / obj.send(:sqrt, x)). */
static void korb_def_modfunc_vis(CTX *c, korb_value *slots, korb_value modobj, const char *name, korb_method_fn fn, int32_t arity, uint8_t vis) {
    const uint32_t mid = korb_intern(c->vm, name, strlen(name));
    slots[0] = modobj;                                         /* root across the singleton/table allocs */
    korb_value sing = korb_obj_singleton(c, slots + 1, slots[0]).value;   /* created once, reused after */
    struct korb_method *m = korb_class_method_slot(c->vm, VAL2CLASS(sing), mid);
    m->kind = KORB_METHOD_CFUNC; m->owner = sing; m->params_cnt = arity; m->rfn = fn; m->rbfn = NULL; m->uses_block = 0;
    struct korb_method *im = korb_class_method_slot(c->vm, VAL2CLASS(slots[0]), mid);   /* slots[0] = (re-read) Math module */
    im->kind = KORB_METHOD_CFUNC; im->owner = slots[0]; im->params_cnt = arity; im->rfn = fn; im->rbfn = NULL; im->uses_block = 0;
    im->visibility = vis;   /* module_function makes the instance half private; a plain
                             * class method (Random.bytes, Thread.pass, …) does not */
}
/* A plain class method (Thread.current, Integer.sqrt, ...): the SINGLETON half
 * only.  A Class is not a Module you can `include`, so a module_function-style
 * instance half would make `some_thread.current` answer — CRuby raises
 * NoMethodError, and the name shows up in Thread#methods either way. */
static void korb_def_classfunc(CTX *c, korb_value *slots, korb_value clsobj, const char *name, korb_method_fn fn, int32_t arity) {
    slots[0] = clsobj;                                         /* root across the singleton alloc */
    const korb_value sing = korb_obj_singleton(c, slots + 1, slots[0]).value;
    struct korb_method *const m = korb_class_method_slot(c->vm, VAL2CLASS(sing), korb_intern(c->vm, name, strlen(name)));
    m->kind = KORB_METHOD_CFUNC; m->owner = sing; m->params_cnt = arity; m->rfn = fn; m->rbfn = NULL; m->uses_block = 0;
    m->hidden = korb_internal_helper_name_p(name);   /* Thread.__current and the like: not listed by reflection */
}

void korb_init_math(CTX *c, korb_value *slots) {
    struct korb_vm *const vm = c->vm;
    slots[0] = (korb_class_new(c, slots, korb_intern_lit(vm, "Math", 4), KORB_NIL)).value;
    VAL2CLASS(slots[0])->is_module = 1;
    korb_const_define(c, korb_intern_lit(vm, "Math", 4), slots[0]);
    /* Owned so `Float.constants` / `Math.constants` report them; a bare read
     * still finds them, since the by-name lookup ignores the owner. */
    /* The owner must be re-read AFTER the value's alloc: a moving GC there would
     * strand a class korb_value captured in a C local (the constant would then be
     * registered under a stale owner and never found). */
#define KORB_MATH_MOD  slots[0]
#define KORB_FLOAT_CLS korb_builtin_class_obj(vm, KORB_C_FLOAT)
#define KORB_CPX_CLS   korb_builtin_class_obj(vm, KORB_C_COMPLEX)
#define MCONST(o, nm, n, v) do { slots[2] = (v); korb_const_define_owned(c, korb_intern(vm, nm, n), slots[2], (o)); } while (0)
    MCONST(KORB_MATH_MOD, "PI", 2, korb_float_new(c, slots + 1, M_PI).value);
    MCONST(KORB_MATH_MOD, "E",  1, korb_float_new(c, slots + 1, M_E).value);
    MCONST(KORB_FLOAT_CLS, "INFINITY", 8, korb_float_new(c, slots + 1, INFINITY).value);
    MCONST(KORB_FLOAT_CLS, "NAN", 3,      korb_float_new(c, slots + 1, NAN).value);
    MCONST(KORB_FLOAT_CLS, "MAX", 3,      korb_float_new(c, slots + 1, DBL_MAX).value);
    MCONST(KORB_FLOAT_CLS, "MIN", 3,      korb_float_new(c, slots + 1, DBL_MIN).value);
    MCONST(KORB_FLOAT_CLS, "EPSILON", 7,  korb_float_new(c, slots + 1, DBL_EPSILON).value);
    MCONST(KORB_CPX_CLS, "I", 1,        korb_cpx_new(c, slots + 1, LONG2FIX(0), LONG2FIX(1)).value);
    /* integer-valued Float:: constants (IEEE-754 double properties). */
    MCONST(KORB_FLOAT_CLS, "DIG", 3,         LONG2FIX(DBL_DIG));
    MCONST(KORB_FLOAT_CLS, "MANT_DIG", 8,    LONG2FIX(DBL_MANT_DIG));
    MCONST(KORB_FLOAT_CLS, "MIN_EXP", 7,     LONG2FIX(DBL_MIN_EXP));
    MCONST(KORB_FLOAT_CLS, "MAX_EXP", 7,     LONG2FIX(DBL_MAX_EXP));
    MCONST(KORB_FLOAT_CLS, "MIN_10_EXP", 10, LONG2FIX(DBL_MIN_10_EXP));
    MCONST(KORB_FLOAT_CLS, "MAX_10_EXP", 10, LONG2FIX(DBL_MAX_10_EXP));
    MCONST(KORB_FLOAT_CLS, "RADIX", 5,       LONG2FIX(FLT_RADIX));
#undef MCONST
#undef KORB_MATH_MOD
#undef KORB_FLOAT_CLS
#undef KORB_CPX_CLS
    {   /* Math::DomainError is created with the exception classes, before Math
         * exists; re-own the existing entry rather than adding a second one. */
        const uint32_t de = korb_intern_lit(vm, "DomainError", 11);
        for (uint32_t i = 0; i < vm->const_cnt; i++)
            if (vm->const_names[i] == de && vm->const_owners[i] == KORB_NIL) {
                vm->const_owners[i] = slots[0];
                const korb_value dec = vm->const_vals[i];                     /* also gives it the Math:: qualified name */
                if (KORB_CLASS_P(dec)) ARO_STORE(c, VAL2CLASS(dec), (korb_value *)(uintptr_t)&VAL2CLASS(dec)->enclosing, slots[0]);
                KORB_NAMING_CHANGED(c->vm);   /* the qualified name may have changed */
                break;
            }
    }
    /* slots[0] holds Math; re-read it each call — singleton alloc may move it. */
#define MF(name, fn, ar) korb_def_modfunc_vis(c, slots + 1, slots[0], name, korb_m_math_##fn, ar, 1)
    MF("sqrt", sqrt, 1); MF("cbrt", cbrt, 1);
    MF("sin", sin, 1); MF("cos", cos, 1); MF("tan", tan, 1);
    MF("asin", asin, 1); MF("acos", acos, 1); MF("atan", atan, 1);
    MF("sinh", sinh, 1); MF("cosh", cosh, 1); MF("tanh", tanh, 1);
    MF("asinh", asinh, 1); MF("acosh", acosh, 1); MF("atanh", atanh, 1);
    MF("exp", exp, 1); MF("log2", log2, 1); MF("log10", log10, 1);
    MF("gamma", gamma, 1); MF("erf", erf, 1); MF("erfc", erfc, 1);
    MF("expm1", expm1, 1); MF("log1p", log1p, 1);
    MF("atan2", atan2, 2); MF("hypot", hypot, 2);   /* no Math.pow / Math.copysign — CRuby has neither */
    MF("log", log, -1); MF("ldexp", ldexp, 2); MF("frexp", frexp, 1); MF("lgamma", lgamma, 1);
#undef MF
}
