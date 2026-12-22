/* koruby — arithseq.c: Enumerator::ArithmeticSequence (step / %).
 * #included into korb_runtime.c's TU.  A lazy numeric sequence created by
 * Numeric#step / Range#step / Range#% without a block. */

/* recv = begin (Numeric) or source Range; a0/a1 = literal call args. */
static RESULT korb_arithseq_new(CTX *c, korb_value recv, korb_value a0, korb_value a1, uint8_t nargs, uint8_t is_pct) {
    korb_value sv[3];
    sv[0] = recv; sv[1] = a0; sv[2] = a1;            /* root across alloc */
    KorbArithSeq *as = korb_alloc(c, sizeof(KorbArithSeq), KORB_OBJ_ARITHSEQ);
    as->nargs = nargs; as->is_pct = is_pct;
    ARO_STORE(c, as, (korb_value *)(uintptr_t)&as->recv, sv[0]);
    ARO_STORE(c, as, (korb_value *)(uintptr_t)&as->a0,   sv[1]);
    ARO_STORE(c, as, (korb_value *)(uintptr_t)&as->a1,   sv[2]);
    return RESULT_OK((korb_value)as);
}

/* Resolve (begin, limit, step, exclusive) for the sequence.  limit == KORB_NIL
 * means endless.  Returns false on a non-numeric component (caller raises). */
static void korb_aseq_params(const KorbArithSeq *as, korb_value *beginv, korb_value *limv, korb_value *stepv, bool *excl) {
    if (KORB_RANGE_P(as->recv)) {
        const KorbRange *rg = VAL2RANGE(as->recv);
        *beginv = rg->rbegin; *limv = rg->rend; *excl = rg->exclude_end != 0;
        *stepv = as->nargs >= 1 ? as->a0 : LONG2FIX(1);
    } else {
        *beginv = as->recv; *excl = false;
        *limv  = as->nargs >= 1 ? as->a0 : KORB_NIL;
        *stepv = as->nargs >= 2 && as->a1 != KORB_NIL ? as->a1 : LONG2FIX(1);   /* step(0, nil): inspect keeps the nil */
    }
}

/* A component that is neither Integer nor Float: the prelude's generic path
 * (which raises the TypeError for a non-Numeric). */
/* Rational / BigDecimal / ...: a heap Numeric the C paths do not compute with. */
static bool korb_aseq_generic_p(const korb_value v) {
    return AROH_IS_GC_OBJECT(v) && !KORB_FLOAT_P(v) && !KORB_INTEGER_P(v) && !KORB_STRING_P(v);
}
/* a user-defined Numeric (a plain object) among the operands: CRuby's arith_seq_each runs its own operators (prelude __u_each / __u_first) */
static inline bool korb_aseq_user_p(const korb_value v) { return KORB_OBJECT_P(v); }
/* cold: a Float sequence whose operand is not a number; a user-defined object is rb_num2dbl's "can't convert X into Float" */
static RESULT korb_aseq_notfloat(CTX *c, const korb_value b, const korb_value l, const korb_value s) {
    const korb_value bad = korb_aseq_user_p(b) ? b : korb_aseq_user_p(l) ? l : korb_aseq_user_p(s) ? s : KORB_UNDEF;
    if (bad != KORB_UNDEF) return korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into Float", korb_coerce_name(c, bad));
    return korb_raise(c, KORB_E_TYPE, 0, "step requires numeric arguments");
}
/* cold: a beginless sequence computes with nil: a Float end / step → NUM2DBL(nil), else nil is coerced into the end's class (num_minus(e, nil)) */
static RESULT korb_aseq_nilbegin(CTX *c, const korb_value l, const korb_value s) {
    if (KORB_FLOAT_P(l) || KORB_FLOAT_P(s)) return korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of nil into Float");
    return korb_raise(c, KORB_E_TYPE, 0, "nil can't be coerced into %s", korb_type_name(l == KORB_NIL ? s : l));
}
/* COKORUBY-LEGACY(m3): left:orb_send(c, slots + 1 + argc,;cursor-io */

static RESULT korb_aseq_generic(CTX *c, korb_value self, const char *const meth, const uint32_t argc, const korb_value arg) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = self;
    if (argc) slots[1] = arg;
    return korb_send_sp(c, slots + 1 + argc, korb_intern(c->vm, meth, (uint32_t)strlen(meth)), 0, argc);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* Materialize the sequence into a fresh Array (rooted via return).  Raises
 * RangeError for an endless sequence (limit nil), matching CRuby. */
static RESULT korb_aseq_to_array(CTX *c, korb_value self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const KorbArithSeq *as = VAL2ASEQ(self);
    korb_value beginv, limv, stepv; bool excl;
    korb_aseq_params(as, &beginv, &limv, &stepv, &excl);
    if (limv == KORB_NIL)
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot convert endless arithmetic sequence to an array"));
    /* Non-numeric (e.g. String) range stepped by a positive Integer: materialize
     * the whole range via #succ (Range#to_a), then stride by the step.  Numeric
     * ranges fall through to the scalar paths below. */
    if (KORB_RANGE_P(as->recv) && !FIXNUM_P(beginv) && !KORB_FLOAT_P(beginv) && !korb_range_num_p(c, beginv)
        && FIXNUM_P(stepv) && FIX2LONG(stepv) > 0) {
        const uintptr_t st = (uintptr_t)FIX2LONG(stepv);
        slots[0] = VAL2ASEQ(self)->recv;            /* root the range across to_a's alloc */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_m_range_to_a(c, slots[0], KORB_SLICE_MAKE(NULL, 0))));
        korb_ref full = KORB_REF_AT(&slots[0]);
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_ary_new(c, 0)));
        korb_ref dst = KORB_REF_AT(&slots[1]);
        for (uintptr_t i = 0; i < VAL2ARY(KORB_REF_GET(full))->len; i += st) {
            korb_value ev = korb_ary_ptr(VAL2ARY(KORB_REF_GET(full)))[i];   /* push_val roots ev on its grow path */
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(dst), ev)));
        }
        return RESULT_OK(KORB_REF_GET(dst));
    }
    if (UNLIKELY(KORB_COMPLEX_P(beginv) || KORB_COMPLEX_P(limv) || KORB_COMPLEX_P(stepv))) {
        /* arith_seq_each skips ruby_float_step for a Complex step. */
        const bool float_step = !KORB_COMPLEX_P(stepv) && (KORB_FLOAT_P(beginv) || KORB_FLOAT_P(limv) || KORB_FLOAT_P(stepv));
        return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, float_step ? "__generic_to_a" : "__u_to_a", 0, KORB_NIL));
    }
    const bool use_float = KORB_FLOAT_P(beginv) || KORB_FLOAT_P(limv) || KORB_FLOAT_P(stepv);
    /* Extract all scalars BEFORE allocating — under STRESS the array alloc GCs and
     * would move the Float operands (beginv/limv/stepv) out from under us. */
    double s = 0, lim = 0, st = 0; korb_sword_t is = 0, ilim = 0, ist = 0;
    if (use_float) {
        if (!korb_num_to_d(beginv, &s) || !korb_num_to_d(limv, &lim) || !korb_num_to_d(stepv, &st))
            return (KORB_PUBLISH(c, slots), korb_aseq_notfloat(c, beginv, limv, stepv));
        if (st == 0.0) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));
    } else {
        if (UNLIKELY(!FIXNUM_P(beginv) || !FIXNUM_P(limv) || !FIXNUM_P(stepv) ||
                     (FIX2LONG(stepv) > 0 ? FIX2LONG(limv) > FIXNUM_MAX - FIX2LONG(stepv)
                                          : FIX2LONG(limv) < FIXNUM_MIN - FIX2LONG(stepv)))) {
            if (korb_aseq_user_p(beginv) || korb_aseq_user_p(limv) || korb_aseq_user_p(stepv))
                return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, "__u_to_a", 0, KORB_NIL));   /* each over the operands' own operators */
            if (!KORB_INTEGER_P(beginv) || !KORB_INTEGER_P(limv) || !KORB_INTEGER_P(stepv))
                return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, "__generic_to_a", 0, KORB_NIL));   /* Rational, BigDecimal, ... */
            slots[0] = beginv;                                        /* a value leaves the Fixnum range */
            return (KORB_PUBLISH(c, slots + 1), korb_int_step_wide_x(c, slots[0], limv, stepv, NULL, NULL, NULL, true, excl, true));
        }
        is = FIX2LONG(beginv); ilim = FIX2LONG(limv); ist = FIX2LONG(stepv);
        if (ist == 0) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));
    }
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, 8)));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    if (use_float) {
        const korb_sword_t cnt = korb_float_step_n(s, lim, st, excl);   /* CRuby's count formula (+ clamp) */
        for (korb_sword_t i = 0; i < cnt; i++) {
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_float_new(c, korb_float_step_at(s, lim, st, i, excl))));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(dst), slots[1])));
        }
    } else {
        for (korb_sword_t i = is; ist > 0 ? (excl ? i < ilim : i <= ilim) : (excl ? i > ilim : i >= ilim); i += ist)
            CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), LONG2FIX(i))));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_aseq_to_a(CTX *c, korb_value self, korb_slice a) {
    (void)a; return korb_aseq_to_array(c, self);
}
/* ArithmeticSequence#size — analytic (never materializes): an endless or
 * step-toward-infinity sequence is Infinity; finite counts use the closed form
 * (integer exact; float with CRuby's epsilon fudge to avoid drift off-by-one). */
static RESULT korb_m_aseq_size(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    const KorbArithSeq *as = VAL2ASEQ(self);
    korb_value beginv, limv, stepv; bool excl;
    korb_aseq_params(as, &beginv, &limv, &stepv, &excl);
    double bd, ld, sd;
    if (!korb_num_to_d(beginv, &bd) || !korb_num_to_d(stepv, &sd) || (limv != KORB_NIL && !korb_num_to_d(limv, &ld))) {
        if (UNLIKELY(beginv == KORB_NIL && (FIXNUM_P(stepv) || KORB_FLOAT_P(stepv) || KORB_BIGNUM_P(stepv) || KORB_RATIONAL_P(stepv)) &&
                     (limv == KORB_NIL || FIXNUM_P(limv) || KORB_FLOAT_P(limv) || KORB_BIGNUM_P(limv) || KORB_RATIONAL_P(limv)))) {   /* (..10).step(n).size: arith_seq_size computes with the nil begin */
            if (limv == KORB_NIL || (stepv == LONG2FIX(0) && !KORB_FLOAT_P(limv))) return korb_float_new(c, INFINITY);
            return korb_aseq_nilbegin(c, limv, stepv);
        }
        if (UNLIKELY(korb_aseq_user_p(beginv) || korb_aseq_user_p(stepv) || korb_aseq_user_p(limv))) {   /* arith_seq_size: NUM2DBL for a Float sequence, else rb_int_* with coerce */
            if (KORB_FLOAT_P(beginv) || KORB_FLOAT_P(stepv) || KORB_FLOAT_P(limv)) return korb_aseq_notfloat(c, beginv, limv, stepv);
            return korb_aseq_generic(c, self, "__u_size", 0, KORB_NIL);
        }
        if (korb_aseq_generic_p(beginv) || korb_aseq_generic_p(stepv) || korb_aseq_generic_p(limv))
            return korb_aseq_generic(c, self, "__generic_size", 0, KORB_NIL);
        return RESULT_OK(KORB_NIL);                                            /* non-numeric (e.g. String range) */
    }
    if (limv == KORB_NIL) return korb_float_new(c, INFINITY);          /* endless numeric */
    if (UNLIKELY(sd == 0.0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0");
    if ((KORB_RATIONAL_P(beginv) || KORB_RATIONAL_P(limv) || KORB_RATIONAL_P(stepv))   /* exact Rational count, not through doubles */
        && !KORB_FLOAT_P(beginv) && !KORB_FLOAT_P(limv) && !KORB_FLOAT_P(stepv))
        return korb_aseq_generic(c, self, "__generic_size", 0, KORB_NIL);
    if (FIXNUM_P(beginv) && FIXNUM_P(limv) && FIXNUM_P(stepv)) {              /* exact integer count */
        const __int128 span = (__int128)FIX2LONG(limv) - FIX2LONG(beginv), st = FIX2LONG(stepv);
        __int128 cnt;
        if (st > 0) cnt = span < 0 ? 0 : span / st + 1;
        else        cnt = span > 0 ? 0 : (-span) / (-st) + 1;
        if (excl && cnt > 0 && span % st == 0) cnt--;                        /* endpoint excluded when hit exactly */
        if (LIKELY(cnt <= FIXNUM_MAX)) return RESULT_OK(LONG2FIX((korb_sword_t)cnt));
        return korb_aseq_generic(c, self, "__generic_size", 0, KORB_NIL);   /* a Bignum count */
    }
    if (KORB_INTEGER_P(beginv) && KORB_INTEGER_P(limv) && KORB_INTEGER_P(stepv))   /* a Bignum end: exact, not through doubles */
        return korb_aseq_generic(c, self, "__generic_size", 0, KORB_NIL);
    if (isinf(sd))                                                            /* infinite step: at most the first element */
        return RESULT_OK(LONG2FIX((sd > 0 ? bd <= ld : bd >= ld) ? 1 : 0));
    if (isinf(ld)) return ((sd > 0) == (ld > 0)) ? korb_float_new(c, INFINITY) : RESULT_OK(LONG2FIX(0));
    const double cnt = korb_float_step_nd(bd, ld, sd, excl);                  /* CRuby's ruby_float_step_size */
    if (UNLIKELY(isinf(cnt))) return korb_float_new(c, cnt);          /* (end - begin) / step overflows: CRuby returns Infinity */
    return korb_flt_toint(c, cnt > 0 ? cnt : 0, 0);                   /* rb_dbl2ival: a Bignum past the Fixnum range */
}
/* COKORUBY-LEGACY(m3): calls-core:korb_send_blk;left:send_blk(c, slots + 1, korb_i */

static RESULT korb_m_aseq_each(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    if (block == NULL) return RESULT_OK(self);
    {   /* a user-defined Numeric operand (and no Float): the operands' own operators, in CRuby's order */
        korb_value bv, lv, sv; bool excl;
        korb_aseq_params(VAL2ASEQ(self), &bv, &lv, &sv, &excl);
        if (UNLIKELY(!(KORB_FLOAT_P(bv) || KORB_FLOAT_P(lv) || KORB_FLOAT_P(sv)) &&
                     (korb_aseq_user_p(bv) || korb_aseq_user_p(lv) || korb_aseq_user_p(sv)))) {
            slots[0] = self;
            return korb_send_blk(c, slots + 1, korb_intern_lit(c->vm, "__u_each", 8), 0, 0, block, def_env, cself, 0, KORB_UNDEF);
        }
    }
    {   /* an Integer sequence streams: a long (or endless) one must not materialize first */
        korb_value bv, lv, sv; bool excl;
        korb_aseq_params(VAL2ASEQ(self), &bv, &lv, &sv, &excl);
        if (FIXNUM_P(bv) && FIXNUM_P(sv) && FIX2LONG(sv) != 0 && (lv == KORB_NIL || FIXNUM_P(lv))) {
            const korb_sword_t st = FIX2LONG(sv), lim = lv == KORB_NIL ? 0 : FIX2LONG(lv);
            const bool endless = (lv == KORB_NIL);
            korb_sword_t i = FIX2LONG(bv);
            for (; FIXABLE(i); i += st) {                 /* |i|, |st| <= 2**62: no int64 overflow */
                if (!endless && (st > 0 ? (excl ? i >= lim : i > lim) : (excl ? i <= lim : i < lim))) return RESULT_OK(self);
                korb_value iv = LONG2FIX(i);
                const RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, cself));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            }
            if (!endless) return RESULT_OK(self);   /* a Fixnum limit was passed first */
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_int_from_i128(c, (__int128)i))); slots[1] = LONG2FIX(st);   /* endless: on as Bignums */
            for (;;) {
                const RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_plus_slow(c, slots[0], slots[1], 0)));
            }
        }
    }
    {   /* an endless Float sequence streams too (ruby_float_step: begin + i * step) */
        korb_value bv, lv, sv; bool excl;
        korb_aseq_params(VAL2ASEQ(self), &bv, &lv, &sv, &excl);
        double b, st;
        if (lv == KORB_NIL && (KORB_FLOAT_P(bv) || KORB_FLOAT_P(sv)) && korb_num_to_d(bv, &b) && korb_num_to_d(sv, &st) && st != 0.0) {
            for (double i = 0;; i++) {
                slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_float_new(c, i * st + b)));
                const RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            }
        }
        if (lv == KORB_NIL && (korb_aseq_generic_p(bv) || korb_aseq_generic_p(sv))) {   /* endless Rational / ...: begin + i * step, streamed */
            for (korb_sword_t i = 0;; i++) {
                korb_aseq_params(VAL2ASEQ(self), &bv, &lv, &sv, &excl);   /* the block may have moved them */
                slots[1] = sv; slots[2] = LONG2FIX(i);
                slots[1] = UNWRAP(korb_send_sp(c, slots + 3, korb_intern_lit(c->vm, "*", 1), 0, 1));
                korb_aseq_params(VAL2ASEQ(self), &bv, &lv, &sv, &excl);
                slots[2] = slots[1]; slots[1] = bv;
                slots[0] = UNWRAP(korb_send_sp(c, slots + 3, korb_intern_lit(c->vm, "+", 1), 0, 1));
                const RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            }
        }
    }
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_aseq_to_array(c, self)));     /* materialize (rooted) */
    korb_ref arr = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *v = VAL2ARY(KORB_REF_GET(arr));
        if (i >= v->len) break;
        slots[1] = korb_ary_ptr(v)[i];
        RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[1], 1, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(self);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* first / first(n): lazy — take from the front without materializing the whole seq. */
static RESULT korb_m_aseq_first(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const bool want_n = KORB_SLICE_LEN(a) >= 1;
    korb_sword_t n = 1;
    if (want_n) {
        if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) { do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0); }
        CHECK((KORB_PUBLISH(c, slots), korb_num2long(c, KORB_SLICE_GET(a, 0), &n)));
        if (UNLIKELY(n < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to take negative size"));
    }
    const KorbArithSeq *as = VAL2ASEQ(self);   /* after the #to_int: it may have moved them */
    korb_value beginv, limv, stepv; bool excl;
    korb_aseq_params(as, &beginv, &limv, &stepv, &excl);
    if (UNLIKELY(beginv == KORB_NIL)) {                  /* (..10).step(2): no first element; taking one adds to nil */
        if (!want_n) return RESULT_OK(KORB_NIL);
        if (n == 0) return (KORB_PUBLISH(c, slots), korb_ary_new(c, 0));
        if (!KORB_FLOAT_P(limv) && !KORB_FLOAT_P(stepv) && stepv == LONG2FIX(0)) {   /* each yields the (nil) begin forever */
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)n)));
            for (korb_sword_t i = 0; i < n; i++) CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, slots[0], KORB_NIL)));
            return RESULT_OK(slots[0]);
        }
        return (KORB_PUBLISH(c, slots), korb_aseq_nilbegin(c, limv, stepv));
    }
    if (UNLIKELY(KORB_COMPLEX_P(beginv) || KORB_COMPLEX_P(limv) || KORB_COMPLEX_P(stepv)))
        return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, KORB_FLOAT_P(beginv) || KORB_FLOAT_P(limv) || KORB_FLOAT_P(stepv) ? "__generic_first" : "__u_first", want_n ? 1 : 0, want_n ? LONG2FIX(n) : KORB_NIL));
    const bool use_float = KORB_FLOAT_P(beginv) || KORB_FLOAT_P(limv) || KORB_FLOAT_P(stepv);
    if (UNLIKELY(!use_float && (korb_aseq_user_p(beginv) || korb_aseq_user_p(limv) || korb_aseq_user_p(stepv))))
        return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, "__u_first", want_n ? 1 : 0, want_n ? LONG2FIX(n) : KORB_NIL));
    double s = 0, lim = 0, st = 0; korb_sword_t is = 0, ilim = 0, ist = 0; bool endless = (limv == KORB_NIL);
    if (use_float) {
        if (!korb_num_to_d(beginv, &s) || !korb_num_to_d(stepv, &st) || (!endless && !korb_num_to_d(limv, &lim)))
            return (KORB_PUBLISH(c, slots), korb_aseq_notfloat(c, beginv, limv, stepv));
    } else {
        if (UNLIKELY(!FIXNUM_P(beginv) || !FIXNUM_P(stepv) || (!endless && !FIXNUM_P(limv)))) {
            if (korb_aseq_generic_p(beginv) || korb_aseq_generic_p(stepv) || korb_aseq_generic_p(limv)
                || KORB_BIGNUM_P(beginv) || KORB_BIGNUM_P(stepv) || KORB_BIGNUM_P(limv))   /* an Integer past a Fixnum: begin + i*step in Ruby */
                return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, "__generic_first", want_n ? 1 : 0, want_n ? LONG2FIX(n) : KORB_NIL));
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "step requires numeric arguments"));
        }
        is = FIX2LONG(beginv); ist = FIX2LONG(stepv); if (!endless) ilim = FIX2LONG(limv);
    }
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(n > 0 ? n : 0))));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (korb_sword_t i = 0; (want_n ? (korb_sword_t)VAL2ARY(KORB_REF_GET(dst))->len < n : i < 1); i++) {
        if (use_float) {
            if (!endless && i >= korb_float_step_n(s, lim, st, excl)) break;
            const double d = endless ? s + (double)i * st : korb_float_step_at(s, lim, st, i, excl);
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_float_new(c, d)));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(dst), slots[1])));
        } else {
            const __int128 d = (__int128)is + (__int128)i * ist;   /* exact: past a Fixnum it goes on as a Bignum */
            if (!endless && (ist > 0 ? (excl ? d >= ilim : d > ilim) : (excl ? d <= ilim : d < ilim))) break;
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_int_from_i128(c, d)));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(dst), slots[1])));
        }
    }
    if (!want_n) {   /* first → element or nil */
        const KorbArray *d = VAL2ARY(KORB_REF_GET(dst));
        if (use_float && d->len) {   /* CRuby's arith_seq_first returns the begin itself (an Integer begin stays Integer); re-read: the allocations may have moved it */
            korb_value b2, l2, s2; bool e2;
            korb_aseq_params(VAL2ASEQ(self), &b2, &l2, &s2, &e2);
            return RESULT_OK(b2);
        }
        return RESULT_OK(d->len ? korb_ary_ptr(d)[0] : KORB_NIL);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_aseq_last(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a)); } while (0);
    {   /* an all-Integer sequence: CRuby's closed form (no walk: (1..2**62).step(2).last is instant) */
        korb_value b0, l0, s0; bool e0;
        korb_aseq_params(VAL2ASEQ(self), &b0, &l0, &s0, &e0);
        if (UNLIKELY(l0 == KORB_NIL)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot get the last element of endless arithmetic sequence"));
        if ((KORB_INTEGER_P(b0) || KORB_FLOAT_P(b0) || KORB_RATIONAL_P(b0)) && (KORB_INTEGER_P(l0) || KORB_FLOAT_P(l0) || KORB_RATIONAL_P(l0)) && (KORB_INTEGER_P(s0) || KORB_FLOAT_P(s0) || KORB_RATIONAL_P(s0)) && s0 != LONG2FIX(0))   /* CRuby has one generic closed form */
            return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, "__int_last", KORB_SLICE_LEN(a) >= 1 ? 1 : 0, KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_NIL));
        if (KORB_COMPLEX_P(b0) || KORB_COMPLEX_P(l0) || KORB_COMPLEX_P(s0))
            return (KORB_PUBLISH(c, slots), korb_aseq_generic(c, self, "__u_last", KORB_SLICE_LEN(a), KORB_SLICE_LEN(a) ? KORB_SLICE_GET(a, 0) : KORB_NIL));
    }
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_aseq_to_array(c, self)));
    if (KORB_SLICE_LEN(a) >= 1) {                      /* last(n): an Array, as Array#last(n) */
        slots[1] = KORB_SLICE_GET(a, 0);
        return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "last", 4), 0, 1);
    }
    const KorbArray *d = VAL2ARY(slots[0]);
    return RESULT_OK(d->len ? korb_ary_ptr(d)[d->len - 1] : KORB_NIL);
}
static RESULT korb_m_aseq_begin(CTX *c, korb_value self, korb_slice a) {
    (void)c;(void)a; korb_value b, l, s; bool e; korb_aseq_params(VAL2ASEQ(self), &b, &l, &s, &e); return RESULT_OK(b);
}
static RESULT korb_m_aseq_end(CTX *c, korb_value self, korb_slice a) {
    (void)c;(void)a; korb_value b, l, s; bool e; korb_aseq_params(VAL2ASEQ(self), &b, &l, &s, &e); return RESULT_OK(l);
}
static RESULT korb_m_aseq_exclude_end(CTX *c, korb_value self, korb_slice a) {
    (void)c;(void)a; korb_value b, l, s; bool e; korb_aseq_params(VAL2ASEQ(self), &b, &l, &s, &e); return RESULT_OK(e ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_aseq_step_acc(CTX *c, korb_value self, korb_slice a) {
    (void)c;(void)a; korb_value b, l, s; bool e; korb_aseq_params(VAL2ASEQ(self), &b, &l, &s, &e); return RESULT_OK(s);
}

/* __arith_seq(recv, limit, step, nargs) — Numeric#step without a block (prelude) */
static RESULT korb_bi_arith_seq(CTX *c, korb_slice args) {
    const korb_value na = KORB_SLICE_GET(args, 3);
    return korb_arithseq_new(c, KORB_SLICE_GET(args, 0), KORB_SLICE_GET(args, 1), KORB_SLICE_GET(args, 2),
                             (uint8_t)(FIXNUM_P(na) ? FIX2LONG(na) : 2), 0);
}
