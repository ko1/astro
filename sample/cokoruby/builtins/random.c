/* koruby — random.c: CRuby-compatible MT19937 PRNG + Random class.
 * #included into korb_runtime.c's TU.  The per-instance MT state lives in a
 * binary String ivar (@__mt); the Kernel#rand default generator lives inline in
 * the vm (no GC edges).  Bit-exact with CRuby: single-word seeds use
 * init_genrand, multi-word use init_by_array, rand(n) uses mask+reject. */
#include <time.h>

#define KORB_MT_N 624
#define KORB_MT_M 397
/* KorbMT is defined in context.h (so the vm can embed the default generator). */

static void korb_mt_init_genrand(KorbMT *const st, uint32_t s) {
    st->mt[0] = s;
    for (st->mti = 1; st->mti < KORB_MT_N; st->mti++)
        st->mt[st->mti] = 1812433253UL * (st->mt[st->mti - 1] ^ (st->mt[st->mti - 1] >> 30)) + st->mti;
}
static void korb_mt_init_by_array(KorbMT *const st, const uint32_t *const key, int klen) {
    korb_mt_init_genrand(st, 19650218UL);
    int i = 1, j = 0, k = (KORB_MT_N > klen ? KORB_MT_N : klen);
    for (; k; k--) {
        st->mt[i] = (st->mt[i] ^ ((st->mt[i-1] ^ (st->mt[i-1] >> 30)) * 1664525UL)) + key[j] + (uint32_t)j;
        if (++i >= KORB_MT_N) { st->mt[0] = st->mt[KORB_MT_N-1]; i = 1; }
        if (++j >= klen) j = 0;
    }
    for (k = KORB_MT_N - 1; k; k--) {
        st->mt[i] = (st->mt[i] ^ ((st->mt[i-1] ^ (st->mt[i-1] >> 30)) * 1566083941UL)) - (uint32_t)i;
        if (++i >= KORB_MT_N) { st->mt[0] = st->mt[KORB_MT_N-1]; i = 1; }
    }
    st->mt[0] = 0x80000000UL;
}
static uint32_t korb_mt_next(KorbMT *const st) {
    static const uint32_t mag01[2] = { 0, 0x9908b0dfUL };
    uint32_t y;
    if (st->mti >= KORB_MT_N) {
        int kk;
        for (kk = 0; kk < KORB_MT_N - KORB_MT_M; kk++) {
            y = (st->mt[kk] & 0x80000000UL) | (st->mt[kk+1] & 0x7fffffffUL);
            st->mt[kk] = st->mt[kk + KORB_MT_M] ^ (y >> 1) ^ mag01[y & 1];
        }
        for (; kk < KORB_MT_N - 1; kk++) {
            y = (st->mt[kk] & 0x80000000UL) | (st->mt[kk+1] & 0x7fffffffUL);
            st->mt[kk] = st->mt[kk + (KORB_MT_M - KORB_MT_N)] ^ (y >> 1) ^ mag01[y & 1];
        }
        y = (st->mt[KORB_MT_N-1] & 0x80000000UL) | (st->mt[0] & 0x7fffffffUL);
        st->mt[KORB_MT_N-1] = st->mt[KORB_MT_M-1] ^ (y >> 1) ^ mag01[y & 1];
        st->mti = 0;
    }
    y = st->mt[st->mti++];
    y ^= y >> 11; y ^= (y << 7) & 0x9d2c5680UL; y ^= (y << 15) & 0xefc60000UL; y ^= y >> 18;
    return y;
}
static uint32_t korb_mt_make_mask(uint32_t x) { x|=x>>1; x|=x>>2; x|=x>>4; x|=x>>8; x|=x>>16; return x; }
/* uniform in [0, limit] (inclusive), CRuby limited_rand for a single 32-bit word. */
static uint32_t korb_mt_limited(KorbMT *const st, uint32_t limit) {
    if (limit == 0) return 0;
    const uint32_t mask = korb_mt_make_mask(limit);
    uint32_t v;
    do { v = korb_mt_next(st) & mask; } while (v > limit);
    return v;
}
/* real in [0,1) from two draws (CRuby int_pair_to_real_exclusive / genrand_res53). */
static double korb_mt_real(KorbMT *const st) {
    const uint32_t a = korb_mt_next(st) >> 5, b = korb_mt_next(st) >> 6;
    return (a * 67108864.0 + b) * (1.0 / 9007199254740992.0);
}
/* [0,1] with 53-bit resolution — CRuby's int_pair_to_real_inclusive, which an
 * INCLUSIVE Float range draws from (the half-open form above is a shade off). */
static double korb_mt_real_closed(KorbMT *const st) {
    const uint32_t a = korb_mt_next(st), b = korb_mt_next(st);
    const __uint128_t m = ((__uint128_t)1 << 53) | 1;
    const __uint128_t x = ((__uint128_t)a << 32) | b;
    return ldexp((double)(uint64_t)((x * m) >> 64), -53);
}

/* seed an MT from a non-negative Integer (Fixnum or Bignum), CRuby rand_init. */
static void korb_mt_seed_int(KorbMT *const st, korb_value seed) {
    if (FIXNUM_P(seed)) {
        korb_sword_t s = FIX2LONG(seed);
        uint64_t a = (s < 0) ? (~(uint64_t)s + 1u) : (uint64_t)s;   /* abs (two's complement) */
        if (a <= 0xFFFFFFFFULL) korb_mt_init_genrand(st, (uint32_t)a);
        else { uint32_t key[2] = { (uint32_t)(a & 0xFFFFFFFFu), (uint32_t)(a >> 32) }; korb_mt_init_by_array(st, key, key[1] == 1 ? 1 : 2); }   /* a top word of 1 is dropped (rand_init's zero guard) */
        return;
    }
    if (KORB_BIGNUM_P(seed)) {
        korb_mp_t z; korb_mp_init(z); korb_mp_abs(z, VAL2BIG(seed)->z);
        size_t count = 0;
        uint32_t *w = (uint32_t *)korb_mp_export(NULL, &count, -1 /*LSW first*/, sizeof(uint32_t), 0, 0, z);
        korb_mp_clear(z);
        if (count == 0) korb_mt_init_genrand(st, 0);
        else if (count == 1) korb_mt_init_genrand(st, w[0]);
        else korb_mt_init_by_array(st, w, (int)(w[count - 1] == 1 ? count - 1 : count));   /* the leading-zero guard word */
        free(w);
        return;
    }
    korb_mt_init_genrand(st, 0);
}
/* non-deterministic seed for Random.new (no arg) / first Kernel#rand. */
static uint32_t korb_mt_entropy(const void *salt) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_nsec) ^ (uint32_t)(ts.tv_sec * 2654435761u) ^ (uint32_t)(uintptr_t)salt;
}

/* @__mt ivar holds a binary String of one KorbMT. */
/* ivar name as a Symbol korb_value (korb_ivar_get/set take ID2SYM(id), not a raw id). */
static korb_value korb_mt_sym(struct korb_vm *const vm)   { return ID2SYM(korb_intern_lit(vm, "@__mt", 5)); }
static korb_value korb_seed_sym(struct korb_vm *const vm) { return ID2SYM(korb_intern_lit(vm, "@__seed", 7)); }

static KorbMT *korb_default_rng(struct korb_vm *vm);   /* fwd */
static size_t korb_os_random(char *const buf, const size_t n);   /* fwd */
/* CRuby's default seed: 128 bits of OS entropy */
static void korb_entropy_key(uint32_t key[4], const void *salt) {
    if (korb_os_random((char *)key, 4 * sizeof key[0]) != 4 * sizeof key[0])
        for (int i = 0; i < 4; i++) key[i] = korb_mt_entropy((const char *)salt + i) * 2654435761u + (uint32_t)i;
}
static RESULT korb_key_to_int(CTX *c, const uint32_t key[4]) {
    korb_mp_t z; korb_mp_init(z);
    korb_mp_import(z, 4, -1, sizeof(uint32_t), 0, 0, key);
    const RESULT r = korb_big_from_mpz(c, z);
    korb_mp_clear(z);
    return r;
}
/* the default generator's seed as an Integer (materialized from the key on first ask) */
static RESULT korb_default_rng_seed(CTX *c) {
    (void)korb_default_rng(c->vm);
    if (c->vm->default_rng_seed == KORB_UNDEF)
        c->vm->default_rng_seed = UNWRAP(korb_key_to_int(c, c->vm->default_rng_key));
    return RESULT_OK(c->vm->default_rng_seed);
}
ARO_BORROW static KorbMT *korb_rng_of(CTX *const c, korb_value rndobj) {
    const korb_value s = korb_ivar_get(c, rndobj, korb_mt_sym(c->vm));
    return KORB_STRING_P(s) ? (KorbMT *)korb_str_ptr(VAL2STR(s)) : NULL;
}
/* True if v is a Random instance (its class is, or derives from, Random). */
/* n bytes of OS entropy into buf; the bytes it could not get (0 = none) are left to the caller.
 * arc4random_buf / getrandom(2) — open/read/close of /dev/urandom per call was 3.5 us
 * (SecureRandom.uuid per Rails request), CRuby's is 0.3 us. */
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 36))
void arc4random_buf(void *buf, size_t n);   /* stdlib.h hides it from this late-included TU */
#define KORB_HAVE_ARC4RANDOM 1
#endif
static size_t korb_os_random(char *const buf, const size_t n) {
#ifdef KORB_HAVE_ARC4RANDOM
    arc4random_buf(buf, n);   /* CRuby's choice too: the vDSO getrandom where the kernel has it, no syscall per call */
    return n;
#endif
    size_t got = 0;
#ifdef SYS_getrandom
    while (got < n) {
        const long r = syscall(SYS_getrandom, buf + got, n - got, 0);
        if (r > 0) got += (size_t)r;
        else if (r < 0 && errno == EINTR) continue;
        else break;
    }
    if (got == n) return got;
#endif
    const int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) { got += korb_fd_read_n(fd, buf + got, n - got); close(fd); }
    return got;
}
/* The byte count of urandom / bytes as NUM2LONG reads it: a Bignum is a RangeError, else #to_int. */
static RESULT korb_rand_len_arg(CTX *c, korb_slice a, korb_sword_t *const n) {
    if (UNLIKELY(korb_big_over_long(KORB_SLICE_GET(a, 0)))) return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (LIKELY(korb_to_index(KORB_SLICE_GET(a, 0), n))) return RESULT_OK(KORB_NIL);
    if (KORB_FLOAT_P(KORB_SLICE_GET(a, 0)) && !isfinite(korb_float_val(KORB_SLICE_GET(a, 0))))
        return korb_raise(c, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(korb_float_val(KORB_SLICE_GET(a, 0))) ? "NaN" : (korb_float_val(KORB_SLICE_GET(a, 0)) < 0 ? "-Infinity" : "Infinity"));
    korb_value nv = KORB_SLICE_GET(a, 0);
    CHECK(korb_coerce_to_int(c, &nv));
    if (UNLIKELY(korb_big_over_long(nv))) return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (!korb_to_index(nv, n)) return korb_raise_no_int(c, nv);   /* re-read: #to_int ran Ruby */
    return RESULT_OK(KORB_NIL);
}
/* Random.urandom(n) → n bytes of OS entropy as an ASCII-8BIT String. */
static RESULT korb_m_random_urandom(CTX *c, korb_value self, korb_slice a) {
    (void)self;
    korb_sword_t n = 0;
    CHECK(korb_rand_len_arg(c, a, &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative string size (or size too big)");
    char *buf = (char *)malloc((size_t)(n ? n : 1));
    if (!buf) return korb_raise(c, KORB_E_NOTIMPL, 0, "out of memory");
    const size_t got = korb_os_random(buf, (size_t)n);
    for (size_t i = got; i < (size_t)n; i++) buf[i] = 0;   /* pad if the read fell short */
    RESULT r = korb_str_new(c, buf, (uint32_t)n);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_BINARY);
    return r;
}
static bool korb_is_random(CTX *const c, korb_value v) {
    if (!KORB_OBJECT_P(v)) return false;
    korb_value cls = korb_class_obj_of(c, v);
    const korb_value rc = korb_builtin_class_obj(c->vm, KORB_C_RANDOM);
    while (KORB_CLASS_P(cls)) { if (cls == rc) return true; cls = VAL2CLASS(cls)->superclass; }
    return false;
}

/* A random source for shuffle/sample: an MT generator, or a user object passed
 * via `random:` whose #rand(n) is dispatched. */
typedef struct { KorbMT *mt; korb_value obj; } KorbRandSrc;   /* obj == KORB_UNDEF → use mt (nil is a legal custom value) */
static KorbRandSrc korb_rand_src_from_kwargs(CTX *const c, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n >= 1) {
        const korb_value last = KORB_SLICE_GET(a, n - 1);
        if (KORB_HASH_P(last)) {
            const int32_t hi = korb_hash_find(VAL2HASH(last), ID2SYM(korb_intern_lit(c->vm, "random", 6)));
            if (hi >= 0) {
                const korb_value rng = korb_hash_pairs(VAL2HASH(last))[2 * hi + 1];
                if (korb_is_random(c, rng)) { KorbMT *st = korb_rng_of(c, rng); if (st) { KorbRandSrc s = { st, KORB_UNDEF }; return s; } }
                else { KorbRandSrc s = { NULL, rng }; return s; }   /* any other value: CRuby dispatches #rand on it
                                                                     * (a Module counts — ffaker passes FFaker::Random) */
            }
        }
    }
    KorbRandSrc s = { korb_default_rng(c->vm), KORB_UNDEF };
    return s;
}
/* Draw an integer in [0, bound] inclusive.  Re-resolves the source from `a` each
 * call (whose kwargs Hash lives in the caller's rooted slots, so it stays valid
 * across the #rand dispatch's GC); the MT path allocates nothing. */
static RESULT korb_rand_upto(CTX *const c, korb_slice a, uint32_t bound, uint32_t *out) {
    korb_value sv[2];
    KorbRandSrc src = korb_rand_src_from_kwargs(c, a);
    if (src.obj == KORB_UNDEF) { *out = korb_mt_limited(src.mt, bound); return RESULT_OK(KORB_NIL); }
    if (bound == 0) { *out = 0; return RESULT_OK(KORB_NIL); }                 /* rb_random_ulong_limited: a limit of 0 never asks the object (`[1].sample(random: nil)` is 1) */
    {   /* CRuby calls #rand publicly: Kernel#rand is private, so a plain object
         * (nil, 5, Object, …) is a NoMethodError, not a silent fallback. */
        const uint32_t rand_mid = korb_intern_lit(c->vm, "rand", 4);
        const korb_value dcls = korb_dispatch_class(c, src.obj);
        korb_value mdef = KORB_NIL;
        const struct korb_method *const me = KORB_CLASS_P(dcls) ? korb_class_find_method(dcls, rand_mid, &mdef) : NULL;
        if (UNLIKELY(me == NULL)) {
            sv[0] = src.obj;
            char rd[224];
            return korb_raise(c, KORB_E_NOMETHOD, 0, "undefined method 'rand' for %s",
                              korb_nomethod_recv_desc(c, sv[0], rd, sizeof rd));
        }
        if (UNLIKELY(me->visibility != 0)) {
            sv[0] = src.obj;
            char rd[224];
            return korb_raise(c, KORB_E_NOMETHOD, 0, "%s method 'rand' called for %s",
                              me->visibility == 1 ? "private" : "protected",
                              korb_nomethod_recv_desc(c, sv[0], rd, sizeof rd));
        }
    }
    sv[0] = src.obj; sv[1] = LONG2FIX((korb_sword_t)bound + 1);   /* rng.rand(bound+1) → [0, bound] */
    RESULT r = korb_send(c, sv[0], korb_intern_lit(c->vm, "rand", 4), 0, 1, &sv[1]);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    korb_sword_t v;
    if (UNLIKELY(KORB_BIGNUM_P(r.value) && korb_big_over_long(r.value)))
        return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
    if (UNLIKELY(!korb_to_index(r.value, &v))) {          /* #to_int on the returned object (CRuby) */
        korb_value rv = r.value;
        const char *const on = korb_coerce_name(c, rv);
        RESULT ci = korb_coerce_to_int(c, &rv);
        if (UNLIKELY(ci.state != KORB_NORMAL)) return ci;
        if (KORB_BIGNUM_P(rv)) return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
        if (ci.value == KORB_FALSE || !korb_to_index(rv, &v))
            return korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", on);
    }
    if (UNLIKELY(v < 0 || (uintptr_t)v > bound))
        return korb_raise(c, KORB_E_RANGE, 0, "random number too %s %ld", v < 0 ? "small" : "big", (long)v);
    *out = (uint32_t)v;
    return RESULT_OK(KORB_NIL);
}

/* core rand: st is the generator, args is [] | [n] | [range].  Returns a Float
 * in [0,1) for no arg / 0 / Float, an Integer in [0,n) for positive Integer n,
 * or a value within a Range. */
/* draw an integer in [0, n) for n >= 1 (n may exceed 2^32). */
static korb_sword_t korb_rand_below(KorbMT *st, uintptr_t n) {
    if (n <= 0xFFFFFFFFu) return (korb_sword_t)korb_mt_limited(st, (uint32_t)(n - 1));
    const uint64_t lim = (uint64_t)n - 1;
    uint64_t mask = lim;
    mask |= mask>>1; mask |= mask>>2; mask |= mask>>4; mask |= mask>>8; mask |= mask>>16; mask |= mask>>32;
    uint64_t v;                                         /* CRuby's limited_rand: high word first, retry early */
  retry:
    v = 0;
    for (int i = 1; i >= 0; i--) {
        if ((mask >> (i * 32)) & 0xFFFFFFFFu) {
            v = (v | ((uint64_t)korb_mt_next(st) << (i * 32))) & mask;
            if (lim < v) goto retry;
        }
    }
    return (korb_sword_t)v;
}
static RESULT korb_rand_core(CTX *c, KorbMT *st, korb_value rng_owner, korb_slice a, bool strict);   /* fwd */
/* After a call that may collect: the state of Random `owner` again (it lives in a movable String; nil = the default
 * generator, which does not move and keeps `st`). */
#define KORB_RNG_REFIND(c_, slots_, owner_, st_) do { \
    if ((owner_) != KORB_NIL) { \
        (st_) = korb_rng_of((c_), (owner_)); \
        if (UNLIKELY((st_) == NULL)) return korb_raise((c_), (slots_), KORB_E_RUNTIME, 0, "uninitialized Random"); } } while (0)
/* draw an Integer in [0, n) for a Bignum n (rejection sampling on whole limbs). */
static RESULT korb_rand_below_big(CTX *c, KorbMT *st, const korb_mp_t n) {
    /* CRuby's limited_big_rand on limit = n - 1: 32-bit words from the top, the
     * first one masked, retrying as soon as the prefix passes the limit's. */
    korb_mp_t r; korb_mp_init(r); korb_mp_sub_ui(r, n, 1);
    size_t len = 0;
    uint32_t *const lim = (uint32_t *)korb_mp_export(NULL, &len, -1 /*LSW first*/, sizeof(uint32_t), 0, 0, r);
    uint32_t *const out = (uint32_t *)malloc((len ? len : 1) * sizeof(uint32_t));
    if (UNLIKELY(out == NULL)) { free(lim); korb_mp_clear(r); return korb_raise(c, KORB_E_NOTIMPL, 0, "out of memory"); }
  retry:;
    uint32_t mask = 0;
    bool boundary = true;
    for (size_t k = len; k-- > 0; ) {
        uint32_t w = 0;
        if (mask) mask = 0xFFFFFFFFu;
        else { mask = lim[k]; mask |= mask>>1; mask |= mask>>2; mask |= mask>>4; mask |= mask>>8; mask |= mask>>16; }
        if (mask) {
            w = korb_mt_next(st) & mask;
            if (boundary) {
                if (lim[k] < w) goto retry;
                if (w < lim[k]) boundary = false;
            }
        }
        out[k] = w;
    }
    korb_mp_import(r, len, -1, sizeof(uint32_t), 0, 0, out);
    free(out); free(lim);
    RESULT br = korb_big_from_mpz(c, r);
    korb_mp_clear(r);
    return br;
}
/* `strict` = Random#rand: 0 / negative / a reversed Range is an ArgumentError,
 * where Kernel#rand takes the magnitude and treats 0 as "give me a Float". */
static RESULT korb_rand_core_x(CTX *c, KorbMT *st, korb_value rng_owner, korb_slice a, bool strict) {
    korb_value sv[1];
    if (strict && KORB_SLICE_LEN(a) >= 1) {
        const korb_value arg0 = KORB_SLICE_GET(a, 0);
        bool bad = arg0 == KORB_NIL;                   /* CRuby's rand_random: nil is no bound, not "no argument" */
        if (FIXNUM_P(arg0)) bad = FIX2LONG(arg0) <= 0;
        else if (KORB_BIGNUM_P(arg0)) bad = korb_mp_sgn(VAL2BIG(arg0)->z) <= 0;
        else if (KORB_FLOAT_P(arg0)) {                 /* float_value(): non-finite is EDOM; 0.0 is a plain [0, 1) draw */
            const double d = korb_float_val(arg0);
            if (UNLIKELY(!isfinite(d))) return korb_raise_errno(c, EDOM, NULL, NULL);
            if (d == 0) return korb_float_new(c, korb_mt_real(st));
            bad = d < 0;
        }
        if (bad && KORB_BIGNUM_P(arg0)) {                  /* only a negative Bignum gets here: the message carries all its digits */
            char *const bs = korb_mp_get_str(NULL, 10, VAL2BIG(arg0)->z);
            const RESULT br = korb_raise(c, KORB_E_ARGUMENT, 0, "invalid argument - %s", bs);
            free(bs);
            return br;
        }
        if (bad) {
            char db[64];
            if (arg0 == KORB_NIL)        db[0] = '\0';
            else if (FIXNUM_P(arg0))     snprintf(db, sizeof db, "%ld", (long)FIX2LONG(arg0));
            else if (KORB_FLOAT_P(arg0)) korb_float_to_s(korb_float_val(arg0), db);
            else                         snprintf(db, sizeof db, "%s", korb_mp_sgn(VAL2BIG(arg0)->z) < 0 ? "a negative Integer" : "0");
            return korb_raise(c, KORB_E_ARGUMENT, 0, "invalid argument - %s", db);
        }
        if (KORB_BIGNUM_P(arg0)) return korb_rand_below_big(c, st, VAL2BIG(arg0)->z);
        if (KORB_RANGE_P(arg0)) {                  /* an empty/reversed Range is an ArgumentError here */
            sv[0] = arg0;                       /* root: the message below allocates nothing, but the call may */
            const RESULT rr = korb_rand_core(c, st, rng_owner, a, true);
            if (UNLIKELY(rr.state != KORB_NORMAL) || rr.value != KORB_NIL) return rr;
            const RESULT tr = korb_send(c, sv[0], korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL);   /* the bounds' own #to_s (Date) */
            if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
            sv[0] = tr.value;
            char rb[256] = "";
            if (KORB_STRING_P(sv[0])) {                /* copy out: korb_raise allocates */
                const KorbString *const rs = VAL2STR(sv[0]);
                const uint32_t n = rs->len < sizeof rb - 1 ? rs->len : (uint32_t)(sizeof rb - 1);
                memcpy(rb, korb_str_ptr(rs), n); rb[n] = '\0';
            }
            return korb_raise(c, KORB_E_ARGUMENT, 0, "invalid argument - %s", rb);
        }
    }
    return korb_rand_core(c, st, rng_owner, a, strict);
}
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots + 2, 1), st;cursor-io */

/* `rng_owner` is the Random object whose state `st` points INTO (nil for the
 * default generator, which is vm-owned and never moves).  Every path that can
 * dispatch Ruby has to re-resolve `st` through it afterwards: the state lives in
 * a String's payload and a moving GC relocates it. */
static RESULT korb_rand_core(CTX *c, KorbMT *st, korb_value rng_owner, korb_slice a, bool strict) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL)
        return (KORB_PUBLISH(c, slots), korb_float_new(c, korb_mt_real(st)));
    korb_value arg = KORB_SLICE_GET(a, 0);
    if (KORB_BIGNUM_P(arg)) {                         /* Kernel#rand(big): below its magnitude */
        if (korb_mp_sgn(VAL2BIG(arg)->z) > 0) return (KORB_PUBLISH(c, slots), korb_rand_below_big(c, st, VAL2BIG(arg)->z));
        slots[0] = rng_owner;                         /* root: the state String moves under the allocation */
        const RESULT ar = (KORB_PUBLISH(c, slots + 1), korb_big_neg(c, arg));   /* not a send: Integer#abs may be reopened */
        if (UNLIKELY(ar.state != KORB_NORMAL) || !KORB_BIGNUM_P(ar.value)) return ar;
        slots[1] = ar.value;
        do { KORB_PUBLISH(c, slots + 2); KORB_RNG_REFIND(c, slots[0], st); } while (0);
        return (KORB_PUBLISH(c, slots + 2), korb_rand_below_big(c, st, VAL2BIG(slots[1])->z));
    }
    if (KORB_RANGE_P(arg)) {                          /* rand(a..b) / rand(a...b) */
        const KorbRange *const r = VAL2RANGE(arg);
        const korb_value lo = r->rbegin, hi = r->rend;
        const bool excl = r->exclude_end;
        if (UNLIKELY(lo == KORB_NIL || hi == KORB_NIL)) return (KORB_PUBLISH(c, slots), korb_raise_errno(c, EDOM, NULL, NULL));   /* endless (CRuby) */
        if (FIXNUM_P(lo) && FIXNUM_P(hi)) {           /* integer range → Integer */
            const korb_sword_t lv = FIX2LONG(lo), hv = FIX2LONG(hi);
            const korb_sword_t span = hv - lv + (excl ? 0 : 1);
            if (span <= 0) return RESULT_OK(KORB_NIL);
            return RESULT_OK(LONG2FIX(lv + korb_rand_below(st, (uintptr_t)span)));
        }
        /* CRuby decides on `hi - lo`: a Float span draws a Float, anything else
         * that converts to an Integer draws an Integer.  A Float bound is the
         * cheap way to know the span is a Float without a dispatch. */
        double dlo, dhi;
        if ((KORB_FLOAT_P(lo) || KORB_FLOAT_P(hi)) && korb_num_to_d(lo, &dlo) && korb_num_to_d(hi, &dhi)) {
            if (dhi < dlo || (dhi == dlo && excl)) return RESULT_OK(KORB_NIL);
            if (UNLIKELY(isinf(dlo) || isinf(dhi)))   /* CRuby's domain_error() */
                return (KORB_PUBLISH(c, slots), korb_raise_errno(c, EDOM, NULL, NULL));
            if (dhi == dlo) return (KORB_PUBLISH(c, slots), korb_float_new(c, dlo));   /* zero width: no draw at all (CRuby) */
            const double r = excl ? korb_mt_real(st) : korb_mt_real_closed(st);
            if (UNLIKELY(isinf(dhi - dlo))) {   /* the width overflows: CRuby draws over the halves (rand_range) */
                const double hmin = dlo / 2.0, hmax = dhi / 2.0;
                return (KORB_PUBLISH(c, slots), korb_float_new(c, (r - 0.5) * (hmax - hmin) * 2 + (hmax + hmin)));
            }
            return (KORB_PUBLISH(c, slots), korb_float_new(c, r * (dhi - dlo) + dlo));
        }
        /* Everything else (Rational, Bignum, Date, Time, a Comparable of one's
         * own): draw over `hi - lo` and answer `lo + n`. */
        slots[0] = rng_owner;                             /* root: the state String moves under the dispatches */
        slots[1] = arg;                                   /* root the Range too */
        slots[2] = hi; slots[3] = lo;
        if (UNLIKELY(!korb_responds_to(c, hi, korb_intern_lit(c->vm, "-", 1))))   /* CRuby's range_values: no #- means not a numeric range */
            return (KORB_PUBLISH(c, slots + 4), korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of Range into Integer"));
        {
            const RESULT sr = korb_send_sp(c, slots + 4, korb_intern_lit(c->vm, "-", 1), 0, 1);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            slots[2] = sr.value;                          /* the span */
        }
        korb_sword_t n;
        if (!KORB_FLOAT_P(slots[2]) && !korb_to_index(slots[2], &n)) {   /* Date#- gives a Rational; ask for #to_int */
            const uint32_t to_int = korb_intern_lit(c->vm, "to_int", 6);
            slots[3] = slots[2];
            const bool asked = (KORB_PUBLISH(c, slots + 4), korb_responds_to_coerce_p(c, &slots[3], to_int));
            slots[2] = slots[3];
            if (asked) {
                const RESULT ir = korb_send_sp(c, slots + 4, to_int, 0, 0);
                if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                slots[2] = ir.value;
            }
        }
        do { KORB_PUBLISH(c, slots + 4); KORB_RNG_REFIND(c, slots[0], st); } while (0);   /* the dispatches above may have relocated the state */
        if (!KORB_FLOAT_P(slots[2]) && korb_to_index(slots[2], &n)) {
            const korb_sword_t top = n - (excl ? 1 : 0);
            if (top < 0) return RESULT_OK(KORB_NIL);
            slots[3] = LONG2FIX(top == 0 ? 0 : korb_rand_below(st, (uintptr_t)top + 1));   /* limit 0 draws nothing (CRuby) */
        } else if (KORB_BIGNUM_P(slots[2])) {             /* a Bignum span draws an Integer too */
            if (korb_mp_sgn(VAL2BIG(slots[2])->z) < 0) return RESULT_OK(KORB_NIL);
            korb_mp_t lim; korb_mp_init(lim); korb_mp_add_ui(lim, VAL2BIG(slots[2])->z, excl ? 0 : 1);
            const RESULT br = (KORB_PUBLISH(c, slots + 3), korb_rand_below_big(c, st, lim));
            korb_mp_clear(lim);
            if (UNLIKELY(br.state != KORB_NORMAL)) return br;
            slots[3] = br.value;
        } else {
            double dspan;
            if (!korb_num_to_d(slots[2], &dspan)) return RESULT_OK(KORB_NIL);   /* a non-numeric span: the caller's "invalid argument - a..b" */
            if (UNLIKELY(isnan(dspan))) return (KORB_PUBLISH(c, slots + 3), korb_raise_errno(c, EDOM, NULL, NULL));   /* CRuby's domain_error() */
            if (dspan < 0 || (dspan == 0 && excl)) return RESULT_OK(KORB_NIL);
            const double r = excl ? korb_mt_real(st) : korb_mt_real_closed(st);
            const RESULT fr = (KORB_PUBLISH(c, slots + 3), korb_float_new(c, r * dspan));
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            slots[3] = fr.value;
        }
        slots[2] = VAL2RANGE(slots[1])->rbegin;           /* re-read: the dispatches above may have moved it */
        return korb_send_sp(c, slots + 4, korb_intern_lit(c->vm, "+", 1), 0, 1);
    }
    if (UNLIKELY(KORB_COMPLEX_P(arg))) {              /* NUM2LONG: an exact-0 imaginary is its real part, else RangeError */
        if (VAL2CPX(arg)->im != LONG2FIX(0)) return (KORB_PUBLISH(c, slots), korb_raise_complex_conv(c, arg, "Integer"));
        arg = VAL2CPX(arg)->re;
    }
    if (KORB_RATIONAL_P(arg)) {                       /* NUM2LONG truncates a Rational (terminal: nothing below reads rng_owner after this GC) */
        slots[0] = rng_owner; slots[1] = arg;
        const RESULT ir = (KORB_PUBLISH(c, slots + 2), korb_m_rat_to_i(c, slots[1], KORB_SLICE_MAKE(NULL, 0)));
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        do { KORB_PUBLISH(c, slots + 2); KORB_RNG_REFIND(c, slots[0], st); } while (0);
        if (UNLIKELY(!FIXNUM_P(ir.value))) return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'"));
        korb_sword_t rn = FIX2LONG(ir.value);
        if (rn == 0) return (KORB_PUBLISH(c, slots + 2), korb_float_new(c, korb_mt_real(st)));
        if (rn < 0)  rn = -rn;                        /* the sign is ignored */
        return RESULT_OK(LONG2FIX(korb_rand_below(st, (uintptr_t)rn)));
    }
    if (!FIXNUM_P(arg) && !KORB_FLOAT_P(arg) && KORB_OBJECT_P(arg)) {   /* coerce via #to_int */
        slots[0] = rng_owner;                         /* root: the state String moves under the dispatches */
        slots[1] = arg;
        if (!strict) {                                /* Kernel#rand reads a Range-like first (rb_f_rand); Random#rand asks #to_int first */
            const RESULT dr = (KORB_PUBLISH(c, slots + 2), korb_duck_range(c, arg));
            if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
            do { KORB_PUBLISH(c, slots + 2); KORB_RNG_REFIND(c, slots[0], st); } while (0);
            if (dr.value != KORB_NIL) {
                slots[2] = dr.value;
                return (KORB_PUBLISH(c, slots + 3), korb_rand_core(c, st, slots[0], KORB_SLICE_MAKE(slots + 2, 1), strict));
            }
            arg = slots[1];
        }
        if ((KORB_PUBLISH(c, slots + 1), korb_responds_to_coerce_p(c, &arg, korb_intern_lit(c->vm, "to_int", 6)))) {
            slots[1] = arg;
            RESULT ir = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
            if (UNLIKELY(strict && ir.value == KORB_NIL)) {   /* Random#rand: a nil #to_int is "no conversion", then check_random_number's NUM2LONG asks again and the draw is false */
                slots[1] = arg;
                const RESULT ir2 = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(ir2.state != KORB_NORMAL)) return ir2;
                if (UNLIKELY(!KORB_INTEGER_P(ir2.value))) {
                    const char *const on = korb_coerce_name(c, slots[1]);
                    return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)", on, on, korb_coerce_name(c, ir2.value)));
                }
                return RESULT_OK(KORB_FALSE);
            }
            if (UNLIKELY(!KORB_INTEGER_P(ir.value))) {   /* CRuby: rb_check_to_int's conversion failure */
                const char *const on = korb_coerce_name(c, slots[1]);   /* slots[1] still holds the receiver (GC-safe) */
                return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)", on, on, korb_coerce_name(c, ir.value)));
            }
            arg = ir.value;
        }
        slots[1] = arg;
        do { KORB_PUBLISH(c, slots + 2); KORB_RNG_REFIND(c, slots[0], st); } while (0);   /* the respond_to? probe dispatches too */
        arg = slots[1];
    }
    if (FIXNUM_P(arg)) {
        korb_sword_t n = FIX2LONG(arg);
        if (n == 0) return (KORB_PUBLISH(c, slots), korb_float_new(c, korb_mt_real(st)));
        if (n < 0)  n = -n;                           /* the sign is ignored */
        return RESULT_OK(LONG2FIX(korb_rand_below(st, (uintptr_t)n)));
    }
    double f;
    if (korb_num_to_d(arg, &f)) {
        if (f < 0) f = -f;                            /* the sign is ignored */
        if (f == 0) return (KORB_PUBLISH(c, slots), korb_float_new(c, korb_mt_real(st)));
        return (KORB_PUBLISH(c, slots), korb_float_new(c, korb_mt_real(st) * f));
    }
    return (KORB_PUBLISH(c, slots), korb_raise_no_int(c, arg));   /* NUM2LONG (CRuby) */
}
/* COKORUBY-LEGACY(m3): slots-as-data:korb_entropy_key;left:py_key(key, slots),;cursor-io */


/* Random#initialize(seed = nil). */
static RESULT korb_m_random_init(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    do { KORB_PUBLISH(c, slots); KORB_CHECK_FROZEN(c, self); } while (0);
    korb_value seed = (KORB_SLICE_LEN(a) >= 1) ? KORB_SLICE_GET(a, 0) : KORB_NIL;
    if (KORB_SLICE_LEN(a) >= 1 && seed == KORB_NIL) return (KORB_PUBLISH(c, slots), korb_raise_no_int(c, seed));   /* an explicit nil is not "no seed" */
    if (seed != KORB_NIL && !FIXNUM_P(seed) && !KORB_BIGNUM_P(seed)) {
        /* any Numeric seed is truncated to an Integer (Float/Rational/Complex);
         * anything else goes through #to_int */
        slots[0] = seed;
        const char *const on = korb_coerce_name(c, slots[0]);
        const uint32_t mid = (KORB_FLOAT_P(slots[0]) || KORB_RATIONAL_P(slots[0]) || KORB_COMPLEX_P(slots[0])) ? korb_intern_lit(c->vm, "to_i", 4) : korb_intern_lit(c->vm, "to_int", 6);
        if (UNLIKELY(!(KORB_PUBLISH(c, slots + 1), korb_responds_to_coerce_p(c, &slots[0], mid))))
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", on));
        const RESULT ir = korb_send_sp(c, slots + 1, mid, 0, 0);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        if (UNLIKELY(!FIXNUM_P(ir.value) && !KORB_BIGNUM_P(ir.value))) {
            if (mid == korb_intern_lit(c->vm, "to_int", 6))   /* CRuby: rb_to_int's conversion failure */
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)", on, on, korb_coerce_name(c, ir.value)));
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", on));
        }
        seed = ir.value;
    }
    if (seed == KORB_NIL) {                                   /* 128 bits of entropy; #seed reports them */
        uint32_t key[4]; korb_entropy_key(key, slots);
        seed = UNWRAP((KORB_PUBLISH(c, slots), korb_key_to_int(c, key)));
    }
    CHECK((KORB_PUBLISH(c, slots), korb_ivar_set(c, self, korb_seed_sym(c->vm), seed)));   /* @__seed (may GC; seed re-read below) */
    KorbString *const s = (KORB_PUBLISH(c, slots), korb_str_alloc(c, (uint32_t)sizeof(KorbMT)));   /* binary state buffer (may GC) */
    slots[0] = (korb_value)s;                                                /* root */
    KorbMT *const st = (KorbMT *)korb_str_ptr(s);
    const korb_value seed2 = korb_ivar_get(c, self, korb_seed_sym(c->vm));   /* re-read post-GC */
    korb_mt_seed_int(st, seed2);
    CHECK((KORB_PUBLISH(c, slots + 1), korb_ivar_set(c, self, korb_mt_sym(c->vm), slots[0])));
    return RESULT_OK(self);
}
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots, 0)), */

/* CRuby's rand_start: an allocated-but-never-initialized Random seeds itself on first use */
static RESULT korb_rng_lazy(CTX *const c, const korb_value self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value o = self;
    if (KORB_CLASS_P(o) || korb_rng_of(c, o) != NULL) return RESULT_OK(KORB_NIL);
    return (KORB_PUBLISH(c, slots), korb_m_random_init(c, self, KORB_SLICE_MAKE(slots, 0)));
}
static RESULT korb_m_random_rand(CTX *c, korb_value self, korb_slice a) {
    KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1);
    CHECK(korb_rng_lazy(c, self));
    KorbMT *const st = korb_rng_of(c, self);
    if (UNLIKELY(st == NULL)) return korb_raise(c, KORB_E_RUNTIME, 0, "uninitialized Random");
    return korb_rand_core_x(c, st, self, a, true);
}
/* Random.rand — Random#rand's rules on the default generator (Kernel#rand's differ). */
static RESULT korb_m_random_s_rand(CTX *c, korb_value self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    return korb_rand_core_x(c, korb_default_rng(c->vm), KORB_NIL, a, true);
}
static RESULT korb_m_random_s_seed(CTX *c, korb_value self, korb_slice a) {
    (void)self; (void)a; return korb_default_rng_seed(c);
}
static RESULT korb_m_random_seed(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    CHECK(korb_rng_lazy(c, self));
    return RESULT_OK(korb_ivar_get(c, self, korb_seed_sym(c->vm)));
}

/* Random#bytes(n) — n bytes drawn from successive genrand_int32 results, four
 * little-endian bytes per draw (CRuby's rand_mt_bytes; a partial tail word uses
 * its low bytes). */
static RESULT korb_m_random_bytes(CTX *c, korb_value self, korb_slice a) {
    korb_sword_t n = 0;
    CHECK(korb_rand_len_arg(c, a, &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative string size (or size too big)");
    CHECK(korb_rng_lazy(c, self));
    KorbMT *const st = KORB_CLASS_P(self) ? korb_default_rng(c->vm)   /* Random.bytes */
                                                        : korb_rng_of(c, self);
    if (UNLIKELY(st == NULL)) return korb_raise(c, KORB_E_RUNTIME, 0, "uninitialized Random");
    char *buf = (char *)malloc((size_t)(n ? n : 1));
    if (!buf) return korb_raise(c, KORB_E_NOTIMPL, 0, "out of memory");
    for (korb_sword_t i = 0; i < n; ) {
        uint32_t w = korb_mt_next(st);
        for (int b = 0; b < 4 && i < n; b++, i++, w >>= 8) buf[i] = (char)(w & 0xFFu);
    }
    RESULT r = korb_str_new(c, buf, (uint32_t)n);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_BINARY);
    return r;
}

/* Random#state — CRuby exposes the generator's full state as an Integer; two
 * generators compare equal iff their seed AND state match, which is all the
 * specs use it for.  A 624-word mixdown is enough to distinguish them. */
static RESULT korb_m_random_state(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    CHECK(korb_rng_lazy(c, self));
    const KorbMT *const st = KORB_CLASS_P(self) ? korb_default_rng(c->vm) : korb_rng_of(c, self);   /* Random.state: the default generator */
    if (UNLIKELY(st == NULL)) return korb_raise(c, KORB_E_RUNTIME, 0, "uninitialized Random");
    uint64_t h = 1469598103934665603ULL ^ st->mti;
    for (uint32_t i = 0; i < 624; i++) { h ^= st->mt[i]; h *= 1099511628211ULL; }
    return RESULT_OK(LONG2FIX((korb_sword_t)(h >> 3)));   /* >>3 keeps it FIXABLE */
}

/* Random#left: the words not yet consumed since the last twist (the count #marshal_dump carries) */
static RESULT korb_m_random_left(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    CHECK(korb_rng_lazy(c, self));
    const KorbMT *const st = KORB_CLASS_P(self) ? korb_default_rng(c->vm) : korb_rng_of(c, self);
    if (UNLIKELY(st == NULL)) return korb_raise(c, KORB_E_RUNTIME, 0, "uninitialized Random");
    return RESULT_OK(LONG2FIX((korb_sword_t)(625 - st->mti)));
}
/* COKORUBY-LEGACY(m3): slots-as-data:korb_entropy_key;left:py_key(key, slots), */


/* Random.new_seed — a fresh arbitrary seed, independent of Kernel#srand. */
static RESULT korb_m_random_new_seed(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)self; (void)a;
    uint32_t key[4]; korb_entropy_key(key, slots);
    return (KORB_PUBLISH(c, slots), korb_key_to_int(c, key));
}

/* Kernel#rand / srand use a per-vm default generator (no GC edges). */
static KorbMT *korb_default_rng(struct korb_vm *const vm) {
    if (!vm->default_rng_seeded) {                     /* the seed is remembered: the first srand returns it (CRuby) */
        korb_entropy_key(vm->default_rng_key, &vm->default_rng);
        korb_mt_init_by_array(&vm->default_rng, vm->default_rng_key, 4);
        vm->default_rng_seed = KORB_UNDEF;
        vm->default_rng_seeded = true;
    }
    return &vm->default_rng;
}
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots, 1), false) */

static RESULT korb_bi_rand(CTX *c, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    if (KORB_SLICE_LEN(a) >= 1 && KORB_FLOAT_P(KORB_SLICE_GET(a, 0))) {   /* Kernel#rand(1.5) is rand(1): truncated (Random#rand keeps the Float) */
        slots[0] = KORB_SLICE_GET(a, 0);
        const RESULT ir = (KORB_PUBLISH(c, slots + 1), korb_m_flt_to_i(c, slots[0], KORB_SLICE_MAKE(NULL, 0)));   /* not a send: Float#to_i may be reopened */
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        slots[0] = ir.value == LONG2FIX(0) ? KORB_NIL : ir.value;   /* 0 → a Float in [0, 1) */
        return (KORB_PUBLISH(c, slots + 1), korb_rand_core(c, korb_default_rng(c->vm), KORB_NIL, KORB_SLICE_MAKE(slots, 1), false));
    }
    return (KORB_PUBLISH(c, slots), korb_rand_core(c, korb_default_rng(c->vm), KORB_NIL, a, false));
}
/* COKORUBY-LEGACY(m3): slots-as-data:korb_entropy_key;left:py_key(key, slots), */

static RESULT korb_bi_srand(CTX *c, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_default_rng_seed(c)));   /* seeded (and its seed kept) before we replace it */
    korb_value seed;
    if (KORB_SLICE_LEN(a) == 0) {                     /* a fresh seed, remembered for the next srand */
        uint32_t key[4]; korb_entropy_key(key, slots);
        seed = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_key_to_int(c, key)));
        korb_mt_init_by_array(&c->vm->default_rng, key, 4);
    } else {
        seed = KORB_SLICE_GET(a, 0);
        if (seed == KORB_NIL) return (KORB_PUBLISH(c, slots), korb_raise_no_int(c, seed));   /* an explicit nil is not "no seed" */
        if (KORB_FLOAT_P(seed)) {                      /* truncates, like Float#to_int */
            slots[1] = seed;
            seed = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_m_flt_to_i(c, slots[1], KORB_SLICE_MAKE(&slots[2], 0))));
        } else if (!KORB_INTEGER_P(seed)) {            /* #to_int */
            slots[1] = seed;
            const RESULT cr = (KORB_PUBLISH(c, slots + 2), korb_coerce_to_int(c, &slots[1]));
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE || !KORB_INTEGER_P(slots[1])) return (KORB_PUBLISH(c, slots + 2), korb_raise_no_int(c, KORB_SLICE_GET(a, 0)));
            seed = slots[1];
        }
        korb_mt_seed_int(&c->vm->default_rng, seed);
    }
    c->vm->default_rng_seeded = true;
    c->vm->default_rng_seed = seed;
    return RESULT_OK(slots[0]);
}
