/* koruby — array_enum.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- Array enumerable / aggregate methods -------------------------------- */
static RESULT korb_lazy_new(CTX *c, korb_value *slots, korb_value source, uint8_t mode);   /* enumerator.c */
static RESULT korb_arithseq_new(CTX *c, korb_value *slots, korb_value recv, korb_value a0, korb_value a1, uint8_t nargs, uint8_t is_pct);   /* arithseq.c */


/* Array#index and #find_index share korb_ary_find_index_named (two cfuncs; Method#== sees them as aliases). */

static RESULT korb_m_ary_count(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (block != NULL && KORB_SLICE_LEN(a) > 0) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* arg wins */
    if (block != NULL && KORB_SLICE_LEN(a) == 0) {  /* block form: count truthy yields */
        korb_sword_t n = 0;
        for (uint32_t i = 0; ; i++) {
            const KorbArray *ary = SELF_ARY;
            if (i >= ary->len) break;
            slots[0] = korb_ary_ptr(ary)[i];
            RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) n++;
        }
        return RESULT_OK(LONG2FIX(n));
    }
    if (KORB_SLICE_LEN(a) == 0) return RESULT_OK(LONG2FIX(SELF_ARY->len));
    slots[0] = KORB_SLICE_GET(a, 0);                    /* needle (root across element == dispatch) */
    korb_sword_t cnt = 0;
    const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {   /* a user #== may shrink the array */
        const korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        if (korb_eq_send_p_(eqr, e, slots[0])) {  /* user == → dispatch (element == needle) */
            slots[1] = e; slots[2] = slots[0];
            RESULT r = korb_send_impl(c, slots + 3, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) cnt++;
        } else if (korb_value_eq(e, slots[0])) {
            cnt++;
        }
    }
    return RESULT_OK(LONG2FIX(cnt));
}

static RESULT korb_ary_sum_fold(CTX *c, korb_value *slots, korb_ref self, korb_value acc, uint32_t from);
static RESULT korb_m_ary_sum(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    /* CRuby's rb_ary_sum: Integers and Rationals exactly, then from the first Float a Kahan-Babuska
     * compensated sum, and from the first non-number the plain `+` fold */
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    const korb_value init = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : LONG2FIX(0);
    if (SELF_ARY->len == 0) return RESULT_OK(init);
    const bool init_float = KORB_FLOAT_P(init);
    if (!init_float && !FIXNUM_P(init) && !KORB_BIGNUM_P(init) && !KORB_RATIONAL_P(init))
        return korb_ary_sum_fold(c, slots, self, init, 0);
    slots[0] = init_float ? LONG2FIX(0) : init;      /* v: the exact sum */
    slots[1] = KORB_UNDEF;                           /* r: the Rationals' sum */
    slots[2] = init;
    korb_sword_t n = 0;
    uint32_t i = 0;
    for (; i < SELF_ARY->len; i++) {
        const korb_value e = korb_ary_ptr(SELF_ARY)[i];
        if (FIXNUM_P(e)) {
            const korb_sword_t nx = n + FIX2LONG(e);   /* two Fixnums never overflow int64 */
            if (LIKELY(FIXABLE(nx))) { n = nx; continue; }
            slots[0] = UNWRAP(korb_plus_slow(c, slots + 3, KORB_REF_AT(&slots[0]), LONG2FIX(n), 0));
            n = FIX2LONG(e);
        } else if (KORB_BIGNUM_P(e)) {
            slots[0] = UNWRAP(korb_plus_slow(c, slots + 3, KORB_REF_AT(&slots[0]), e, 0));
        } else if (KORB_RATIONAL_P(e)) {
            slots[1] = slots[1] == KORB_UNDEF ? e : UNWRAP(korb_plus_slow(c, slots + 3, KORB_REF_AT(&slots[1]), e, 0));
        } else break;
    }
    /* finish_exact_sum */
    if (n != 0 && FIXNUM_P(slots[0]) && FIXABLE(FIX2LONG(slots[0]) + n)) slots[0] = LONG2FIX(FIX2LONG(slots[0]) + n);   /* rb_fix_plus: a redefined Integer#+ is not asked */
    else if (n != 0) slots[0] = UNWRAP(korb_plus_slow(c, slots + 3, KORB_REF_AT(&slots[0]), LONG2FIX(n), 0));
    if (slots[1] != KORB_UNDEF) slots[0] = UNWRAP(korb_plus_slow(c, slots + 3, KORB_REF_AT(&slots[1]), slots[0], 0));
    if (i == SELF_ARY->len) {
        if (init_float) return korb_plus_slow(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0], 0);
        return RESULT_OK(slots[0]);
    }
    const korb_value e0 = korb_ary_ptr(SELF_ARY)[i];
    if (init_float || KORB_FLOAT_P(e0)) {            /* Kahan-Babuska from here */
        double f, cmp = 0.0;
        korb_num_to_d(slots[0], &f);
        bool from_init = init_float;
        for (;;) {
            double x;
            if (from_init) { x = korb_float_val(slots[2]); from_init = false; }   /* a boxed Float moves */
            else {
                if (i >= SELF_ARY->len) break;
                const korb_value e = korb_ary_ptr(SELF_ARY)[i];
                if (!(KORB_FLOAT_P(e) || FIXNUM_P(e) || KORB_BIGNUM_P(e) || KORB_RATIONAL_P(e))) {
                    slots[0] = UNWRAP(korb_float_new(c, slots + 3, f));   /* the rest by `+` (CRuby drops c here) */
                    return korb_ary_sum_fold(c, slots + 3, self, slots[0], i);
                }
                korb_num_to_d(e, &x);
                i++;
            }
            if (isnan(f)) continue;
            if (isnan(x)) { f = x; continue; }
            if (isinf(x)) { f = (isinf(f) && signbit(x) != signbit(f)) ? NAN : x; continue; }
            if (isinf(f)) continue;
            const double t = f + x;
            cmp += fabs(f) >= fabs(x) ? ((f - t) + x) : ((x - t) + f);
            f = t;
        }
        return korb_float_new(c, slots + 3, f + cmp);
    }
    return korb_ary_sum_fold(c, slots + 3, self, slots[0], i);
}
/* the general fold from element `from`: acc + e[from] + ... via + (Bignum, Rational, user objects) */
static RESULT korb_ary_sum_fold(CTX *c, korb_value *slots, korb_ref self, korb_value acc, uint32_t from) {
    slots[0] = acc;
    for (uint32_t i = from; ; i++) {
        const KorbArray *ar = SELF_ARY;
        if (i >= ar->len) break;
        slots[1] = korb_ary_ptr(ar)[i];
        RESULT r = korb_plus_slow(c, slots + 2, KORB_REF_AT(&slots[0]), slots[1], 0);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;
    }
    return RESULT_OK(slots[0]);
}
/* Array#sum with a block: init + block(e0) + block(e1) + ... (+ via dispatch).  Once the
 * running sum and a block value are both Float/Integer, switch to the compensated Float
 * sum as the block-less form (CRuby does; hexapdf's line widths came out 49.99 not 50). */
static RESULT korb_m_ary_sum_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block == NULL) return korb_m_ary_sum(c, slots, self, a);
    const uint32_t plus = korb_intern_lit(c->vm, "+", 1);
    slots[0] = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : LONG2FIX(0);   /* acc (recv) */
    bool fmode = false;
    double sum = 0.0, comp = 0.0;
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ar = SELF_ARY;
        if (i >= ar->len) break;
        slots[1] = korb_ary_ptr(ar)[i];
        RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        const korb_value e = r.value;
        if (!fmode && KORB_FLOAT_P(e) && (FIXNUM_P(slots[0]) || KORB_FLOAT_P(slots[0]))) {
            korb_num_to_d(slots[0], &sum);
            comp = 0.0;
            fmode = true;
        }
        if (fmode) {
            if (KORB_FLOAT_P(e) || FIXNUM_P(e)) {
                double x; korb_num_to_d(e, &x);
                const double t = sum + x;
                if (t - t == 0.0) {                  /* as korb_m_ary_sum: compensate only while finite */
                    const double as = sum < 0 ? -sum : sum, ax = x < 0 ? -x : x;
                    comp += (as >= ax) ? ((sum - t) + x) : ((x - t) + sum);
                }
                sum = t;
                continue;
            }
            slots[1] = e;                            /* root across the Float alloc */
            slots[0] = UNWRAP(korb_float_new(c, slots + 2, sum + comp));
            fmode = false;
        } else {
            slots[1] = e;
        }
        r = korb_send(c, slots + 2, plus, 0, 1);     /* acc = acc + block(e) */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;
    }
    if (fmode) return korb_float_new(c, slots, sum + comp);
    return RESULT_OK(slots[0]);
}

/* min (want=-1) / max (want=1) by <=> */
static RESULT korb_cmp_spaceship(CTX *c, korb_value *slots, korb_value a, korb_value b, int *out);   /* fwd */
/* Is v's <=> possibly Ruby's own?  Any instance of a builtin's subclass counts, a String's too (OPTIMIZED_CMP takes
 * only rb_cString itself); so do user objects, classes and containers of them. */
static inline bool korb_cmp_needs_send(const korb_value v) {
    if (!AROH_IS_GC_OBJECT(v)) return false;
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS)) return true;
    const unsigned t = KORB_OBJ_TYPE(v);
    if (LIKELY(t == KORB_OBJ_STRING || t == KORB_OBJ_FLOAT || t == KORB_OBJ_BIGNUM)) return false;
    return t == KORB_OBJ_OBJECT || t == KORB_OBJ_CLASS || korb_eq_needs_send_slow(v);
}
/* a String that is no subclass's instance (one test of the type and the klass bit) */
static inline bool korb_plain_str_p(const korb_value v) {
    return AROH_IS_GC_OBJECT(v) && (((const AroObjectHeader *)(uintptr_t)v)->flags & (KORB_OBJ_TYPE_MASK | KORB_FL_HAS_KLASS)) == KORB_OBJ_STRING;
}
/* korb_cmp_full of two such Strings, without its type cascade; equal bytes leave the encodings to it */
static inline int korb_cmp_plain_str(CTX *const c, const korb_value a, const korb_value b) {
    const KorbString *const x = VAL2STR(a), *const y = VAL2STR(b);
    const uint32_t xl = x->len, yl = y->len;
    const int r = memcmp(korb_str_ptr(x), korb_str_ptr(y), xl < yl ? xl : yl);
    if (LIKELY(r != 0)) return r < 0 ? -1 : 1;
    if (xl != yl) return xl < yl ? -1 : 1;
    return korb_cmp_full(c, a, b);
}
/* min_by / max_by / minmax_by: a <=> b of two keys */
static inline RESULT korb_cmp_keys(CTX *const c, korb_value *const slots, const korb_value a, const korb_value b, int *const out) {
    if (FIXNUM_P(a) && FIXNUM_P(b)) {
        *out = ((korb_sword_t)a > (korb_sword_t)b) - ((korb_sword_t)a < (korb_sword_t)b);
        return RESULT_OK(KORB_NIL);
    }
    if (korb_plain_str_p(a) && korb_plain_str_p(b)) { *out = korb_cmp_plain_str(c, a, b); return RESULT_OK(KORB_NIL); }
    if (LIKELY(!korb_cmp_needs_send(a) && !korb_cmp_needs_send(b))) {
        *out = korb_cmp_full(c, a, b);
        if (LIKELY(*out != 2)) return RESULT_OK(KORB_NIL);
    }
    return korb_cmp_spaceship(c, slots, a, b, out);
}
struct korb_sort_blk { NODE *block; korb_value *def_env; korb_value *cself; };
typedef RESULT (*korb_sort_cmp_fn)(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out);
static RESULT korb_ary_sort_ref(CTX *c, korb_value *slots, korb_ref aref, korb_sort_cmp_fn cmp, const void *ud);   /* fwd */
static RESULT korb_sort_cmp_block(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out);       /* fwd */
static RESULT korb_sort_cmp_spaceship(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out);   /* fwd */
static RESULT korb_cmpint_slots(CTX *c, korb_value *slots, const korb_value v, int *out);   /* fwd (below) */
/* A failed `best <=> e` in Array#max / #min names (best, e), as rb_ary_max's ary_max_generic does.  (CRuby's
 * opt_newarray_send for a literal `[x, y].max` compares `e <=> best` instead; koruby has no such instruction.) */
static RESULT korb_minmax_cmperr(CTX *c, korb_value *slots, const korb_value best, const korb_value e) {
    return korb_raise_cmperr(c, slots, 0, best, e, false);
}
/* opt: opt_newarray_send's `[x, y].max` (vm_opt_newarray_max) compares `e <=> best`, so a failure names (e, best) */
static RESULT korb_ary_minmax_x(CTX *c, korb_value *slots, korb_ref self, int want, const bool opt) {
    const uint32_t len = SELF_ARY->len;
    if (len == 0) return RESULT_OK(KORB_NIL);
    slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[0];   /* best (rooted across any <=> dispatch GC) */
    for (uint32_t i = 1; i < len; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        int cmp;
        /* CRuby's ary_max_generic / ary_min_generic: `best <=> e`, replaced only when strictly better */
        if (UNLIKELY(korb_cmp_needs_send(e) || korb_cmp_needs_send(slots[0]))) {   /* user/Comparable/class → dispatch <=> */
            slots[1] = e;                                             /* root e across the dispatch */
            if (opt) { slots[2] = slots[1]; slots[3] = slots[0]; } else { slots[2] = slots[0]; slots[3] = slots[1]; }
            const RESULT r = korb_send(c, slots + 4, c->vm->mid_cmp, 0, 1);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (UNLIKELY(r.value == KORB_NIL)) return korb_minmax_cmperr(c, slots + 2, slots[2], slots[3]);
            if (FIXNUM_P(r.value)) cmp = FIX2LONG(r.value) > 0 ? 1 : FIX2LONG(r.value) < 0 ? -1 : 0;
            else {
                if (opt) { slots[2] = slots[1]; slots[3] = slots[0]; } else { slots[2] = slots[0]; slots[3] = slots[1]; }
                CHECK(korb_cmpint_slots(c, slots + 2, r.value, &cmp));
            }
            e = slots[1];                                            /* re-read (may have moved) */
        } else {
            cmp = opt ? korb_cmp_full(c, e, slots[0]) : korb_cmp_full(c, slots[0], e);
            if (UNLIKELY(cmp == 2)) return opt ? korb_minmax_cmperr(c, slots + 1, e, slots[0]) : korb_minmax_cmperr(c, slots + 1, slots[0], e);
        }
        if (cmp == (opt ? want : -want)) slots[0] = e;
    }
    return RESULT_OK(slots[0]);
}
static RESULT korb_ary_minmax(CTX *c, korb_value *slots, korb_ref self, int want) { return korb_ary_minmax_x(c, slots, self, want, false); }
static RESULT korb_cmp_block(CTX *c, korb_value *slots, korb_value lhs, korb_value rhs,
                             NODE *block, korb_value *def_env, korb_value *cself, int *out);
/* min (want=-1) / max (want=1) via a comparator block.  The running best lives
 * in slots[0] (rooted); each yield may GC, so the element is re-read from the
 * rooted array after the compare. */
static RESULT korb_ary_minmax_blk(CTX *c, korb_value *slots, korb_ref self, int want,
                                  NODE *block, korb_value *def_env, korb_value *cself) {
    /* CRuby re-reads the length each round and takes the element before the compare; slots[0] = best, slots[1] = e (both rooted) */
    bool have = false;
    slots[0] = KORB_NIL;
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {
        slots[1] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        if (!have) { slots[0] = slots[1]; have = true; continue; }
        int cmp;
        CHECK(korb_cmp_block(c, slots + 2, slots[1], slots[0], block, def_env, cself, &cmp));
        if (cmp == want) slots[0] = slots[1];
    }
    return RESULT_OK(slots[0]);
}
/* min(n)/max(n): the n smallest (want=-1) / largest (want=1), sorted accordingly. */
/* A count that sizes an Array up front (first(n) / take(n) / min(n) / max(n)): CRuby's rb_ary_new_capa refuses past ARY_MAX_SIZE
 * (ArgumentError) and fails to allocate far below it (NoMemoryError); koruby's arrays are 32-bit, so past INT32_MAX it is the latter. */
static RESULT korb_count_alloc_check(CTX *const c, korb_value *const slots, const korb_sword_t n)
{
    if (UNLIKELY(n >= ((korb_sword_t)1 << 60))) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "array size too big");
    if (UNLIKELY(n > (korb_sword_t)INT32_MAX)) return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
    return RESULT_OK(KORB_NIL);
}
/* the class name rb_obj_class gives: nil / true / false by their classes, not their literals */
static const char *korb_class_name_of(CTX *const c, const korb_value v) {
    return v == KORB_NIL ? "NilClass" : v == KORB_TRUE ? "TrueClass" : v == KORB_FALSE ? "FalseClass" : korb_coerce_name(c, v);
}
static RESULT korb_nmin_run(CTX *c, korb_value *slots, korb_ref self, bool rev, bool by, korb_sword_t n, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd */
static RESULT korb_ary_minmax_n(CTX *c, korb_value *slots, korb_ref self, int want, korb_sword_t n, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_nmin_run(c, slots, self, want > 0, false, n, block, def_env, cself);
}
static RESULT korb_m_ary_min(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                             NODE *block, korb_value *def_env, korb_value *cself) {
    korb_sword_t n;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* NUM2LONG: TypeError / RangeError for a non-Integer / huge count */
        CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
        return korb_ary_minmax_n(c, slots, self, -1, n, block, def_env, cself);
    }
    if (block != NULL) return korb_ary_minmax_blk(c, slots, self, -1, block, def_env, cself);
    return korb_ary_minmax(c, slots, self, -1);
}
static RESULT korb_m_ary_max(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                             NODE *block, korb_value *def_env, korb_value *cself) {
    korb_sword_t n;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* NUM2LONG: TypeError / RangeError for a non-Integer / huge count */
        CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
        return korb_ary_minmax_n(c, slots, self, 1, n, block, def_env, cself);
    }
    if (block != NULL) return korb_ary_minmax_blk(c, slots, self, 1, block, def_env, cself);
    return korb_ary_minmax(c, slots, self,  1);
}
/* parse.c lowers a literal `[x, y].max` / `.min` (CRuby's opt_newarray_send) to BasicObject#__nmax / __nmin(x, y).
 * An Array#max / #min the program redefined or refined is called on a real Array, as vm_opt_newarray_max's else branch does. */
static RESULT korb_newarray_minmax(CTX *c, korb_value *slots, korb_slice args, const int want) {
    const uint32_t n = KORB_SLICE_LEN(args);
    const uint32_t mid = want > 0 ? korb_intern_lit(c->vm, "max", 3) : korb_intern_lit(c->vm, "min", 3);
    for (uint32_t i = 0; i < n; i++) slots[i] = KORB_SLICE_GET(args, i);
    slots[n] = UNWRAP(korb_ary_new_vals(c, slots + n, n));   /* the n values staged at slots[0..n-1] */
    const korb_value k = korb_dispatch_class(c, slots[n]);
    const struct korb_method *const m = KORB_CLASS_P(k) ? korb_class_find_method(k, mid, NULL) : NULL;
    if (c->refinements == KORB_NIL && m != NULL && m->kind == KORB_METHOD_CFUNC && m->rbfn == (want > 0 ? korb_m_ary_max : korb_m_ary_min))
        return korb_ary_minmax_x(c, slots + n + 1, KORB_REF_AT(&slots[n]), want, true);
    slots[0] = slots[n];
    return korb_send(c, slots + 1, mid, 0, 0);
}
static RESULT korb_m_nmax(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_newarray_minmax(c, slots, a, 1); }
static RESULT korb_m_nmin(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_newarray_minmax(c, slots, a, -1); }
static RESULT korb_m_ary_transpose(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    uint32_t rows = SELF_ARY->len;
    if (rows == 0) return korb_ary_new(c, slots, 0);
    /* coerce each row to an Array via #to_ary into a rooted src array. */
    korb_ref src = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, rows)));
    for (uint32_t i = 0; i < rows; i++) {
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        if (!KORB_ARRAY_P(slots[0])) {
            if (KORB_CONV_CANDIDATE_C(c, slots[0])) {
                korb_value cv = slots[0];
                const RESULT cr = korb_coerce_to_ary_x(c, slots + 1, &cv, false);   /* respond_to? / method_missing aware; a wrong-typed answer raises */
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (cr.value == KORB_TRUE) slots[0] = cv;
            }
            if (UNLIKELY(!KORB_ARRAY_P(slots[0]))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
        }
        CHECK(korb_ary_push_val(c, slots + 1, src, slots[0]));
    }
    #define SRC_I(i) (VAL2ARY(korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[(i)]))
    const uint32_t cols = SRC_I(0)->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, cols));           /* result rows */
    korb_ref out = KORB_REF_AT(&slots[0]);
    for (uint32_t j = 0; j < cols; j++) {
        slots[1] = UNWRAP(korb_ary_new(c, slots + 2, rows));       /* one output row */
        korb_ref row = KORB_REF_AT(&slots[1]);
        for (uint32_t i = 0; i < rows; i++) {
            const KorbArray *e = SRC_I(i);
            if (UNLIKELY(e->len != cols)) return korb_raise(c, slots, KORB_E_INDEX, 0, "element size differs (%u should be %u)", e->len, cols);
            CHECK(korb_ary_push_val(c, slots + 2, row, korb_ary_ptr(e)[j]));
        }
        CHECK(korb_ary_push_val(c, slots + 2, out, KORB_REF_GET(row)));
    }
    #undef SRC_I
    return RESULT_OK(KORB_REF_GET(out));
}
/* minmax via comparator block — replicates CRuby's pairwise scan: seed min/max
 * from the first pair, then for each subsequent pair route the smaller against
 * min and the larger against max.  This reproduces CRuby's exact behaviour even
 * for a non-antisymmetric comparator (e.g. the degenerate `{|x| x}`).  min/max
 * land in slots[0]/slots[1]; A(i) re-reads the (possibly moved) element. */
static RESULT korb_ary_minmax_pair_blk(CTX *c, korb_value *slots, korb_ref self,
                                       NODE *block, korb_value *def_env, korb_value *cself) {
#define A(idx) (korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[(idx)])
    /* CRuby's minmax_ii: an equal pair keeps its first element for both; the length is re-read
     * each step (the block may shrink the array).  slots[2] = pending / larger, slots[3] = smaller */
    slots[0] = KORB_NIL; slots[1] = KORB_NIL;
    bool init = false, pend = false;
    int cmp;
    for (uint32_t k = 0; k < VAL2ARY(KORB_REF_GET(self))->len; k++) {
        if (!pend) { slots[2] = A(k); pend = true; continue; }
        slots[3] = A(k); pend = false;
        CHECK(korb_cmp_block(c, slots + 4, slots[2], slots[3], block, def_env, cself, &cmp));
        if (cmp == 0) slots[3] = slots[2];
        else if (cmp < 0) { const korb_value t = slots[2]; slots[2] = slots[3]; slots[3] = t; }
        if (!init) { slots[0] = slots[3]; slots[1] = slots[2]; init = true; continue; }
        CHECK(korb_cmp_block(c, slots + 4, slots[3], slots[0], block, def_env, cself, &cmp));
        if (cmp < 0) slots[0] = slots[3];
        CHECK(korb_cmp_block(c, slots + 4, slots[2], slots[1], block, def_env, cself, &cmp));
        if (cmp > 0) slots[1] = slots[2];
    }
    if (pend) {                                               /* odd leftover element */
        if (!init) { slots[0] = slots[1] = slots[2]; return RESULT_OK(KORB_NIL); }
        CHECK(korb_cmp_block(c, slots + 4, slots[2], slots[0], block, def_env, cself, &cmp));
        if (cmp < 0) slots[0] = slots[2];
        CHECK(korb_cmp_block(c, slots + 4, slots[2], slots[1], block, def_env, cself, &cmp));
        if (cmp > 0) slots[1] = slots[2];
    }
    return RESULT_OK(KORB_NIL);
#undef A
}
static RESULT korb_m_ary_minmax(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (block != NULL) {
        CHECK(korb_ary_minmax_pair_blk(c, slots, self, block, def_env, cself));  /* fills slots[0..1] */
    } else {
        /* max first: CRuby's rb_assoc_new(rb_ary_min(..), rb_ary_max(..)) evaluates its arguments right to left
         * (a user's <=> sees that order, and the error is the first one) */
        slots[1] = UNWRAP(korb_ary_minmax(c, slots + 1, self, 1));     /* max (nil if empty) */
        slots[0] = UNWRAP(korb_ary_minmax(c, slots + 2, self, -1));    /* min */
    }
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    return RESULT_OK(KORB_REF_GET(KORB_REF_AT(&slots[2])));
}

/* Comparator-block helper: yield (lhs, rhs) to `block`, reduce the result to a
 * sign in *out (-1/0/1) with <=> semantics.  A nil / non-numeric result raises
 * ArgumentError; a block exception propagates.  slots[0]/slots[1] hold the two
 * (rooted) operands across the yield, so the caller need not root them. */
/* CRuby's rb_cmpint: a <=> result to -1/0/1; slots[0], slots[1] hold the operands (the error names them) */
static RESULT korb_cmpint_slots(CTX *c, korb_value *slots, const korb_value v, int *out) {
    double d;
    if (LIKELY(korb_num_to_d(v, &d))) { *out = d < 0 ? -1 : d > 0 ? 1 : 0; return RESULT_OK(KORB_NIL); }
    if (UNLIKELY(v == KORB_NIL))
        return korb_raise_cmperr(c, slots, 0, slots[0], slots[1], false);
    /* a non-numeric result is asked `> 0`, then `< 0` */
    slots[2] = v; slots[3] = LONG2FIX(0);
    RESULT gr = korb_send(c, slots + 4, korb_intern_lit(c->vm, ">", 1), 0, 1);
    if (UNLIKELY(gr.state != KORB_NORMAL)) return gr;
    if (KORB_TRUTHY(gr.value)) { *out = 1; return RESULT_OK(KORB_NIL); }
    slots[3] = LONG2FIX(0);
    RESULT lr = korb_send(c, slots + 4, korb_intern_lit(c->vm, "<", 1), 0, 1);
    if (UNLIKELY(lr.state != KORB_NORMAL)) return lr;
    *out = KORB_TRUTHY(lr.value) ? -1 : 0;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_cmp_block(CTX *c, korb_value *slots, korb_value lhs, korb_value rhs,
                             NODE *block, korb_value *def_env, korb_value *cself, int *out) {
    slots[0] = lhs; slots[1] = rhs;                       /* stage + root args */
    RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[0], 2, cself);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return korb_cmpint_slots(c, slots, r.value, out);
}

/* util.c's rb_qsort_in_place (mm.c): an in-place quick sort, so a comparator that logs or raises sees CRuby's pairs in
 * CRuby's order and ties land where CRuby puts them.  CMP(st, p, q) takes element pointers and gives the sign, or
 * KORB_QS_ABORT to stop (NAME returns false).  chklim: from 63 elements on, a run that looks ordered is checked once. */
#define KORB_QS_ABORT INT_MIN
#define KORB_QS_CMP(t, p, q) do { (t) = KORB_QS_CMPFN(st, (p), (q)); if (UNLIKELY((t) == KORB_QS_ABORT)) return false; } while (0)
#define KORB_QS_DEFINE(NAME, T, ST) \
static inline void NAME##_swap(T *const p, T *const q) { const T t = *p; *p = *q; *q = t; } \
static inline void NAME##_rot3(T *const p, T *const q, T *const r) { const T t = *p; *p = *q; *q = *r; *r = t; } \
/* the median of three; NULL = aborted */ \
static T *NAME##_med3(ST *const st, T *const a, T *const b, T *const c) { \
    const int ab = KORB_QS_CMPFN(st, a, b); if (UNLIKELY(ab == KORB_QS_ABORT)) return NULL; \
    const int bc = KORB_QS_CMPFN(st, b, c); if (UNLIKELY(bc == KORB_QS_ABORT)) return NULL; \
    if (ab < 0 ? bc < 0 : bc > 0) return b; \
    const int ac = KORB_QS_CMPFN(st, a, c); if (UNLIKELY(ac == KORB_QS_ABORT)) return NULL; \
    return ab < 0 ? (ac < 0 ? c : a) : (ac < 0 ? a : c); \
} \
static bool NAME(ST *const st, T *const base, const size_t nel) { \
    if (nel <= 1) return true; \
    struct { T *L, *R; } stack[64], *top = stack; \
    T *L = base, *R = base + nel - 1, *l, *r, *m; \
    size_t chklim = 63; \
    int t; \
    bool eq_l, eq_r;                                      /* every element of that side equals the median */ \
    for (;;) { \
        if (L + 1 == R) { \
            KORB_QS_CMP(t, L, R); \
            if (t > 0) NAME##_swap(L, R); \
            goto nxt; \
        } \
        l = L; r = R; \
        size_t n = (size_t)(r - l) + 1; \
        m = l + (n >> 1); \
        if (n >= 60) { \
            T *m1, *m3; \
            if (n >= 200) { \
                n >>= 3; \
                m1 = NAME##_med3(st, l + n, l + 2 * n, l + 3 * n); if (UNLIKELY(!m1)) return false; \
                m3 = NAME##_med3(st, m + n, m + 2 * n, m + 3 * n); if (UNLIKELY(!m3)) return false; \
            } else { n >>= 2; m1 = l + n; m3 = m + n; } \
            m = NAME##_med3(st, m1, m, m3); if (UNLIKELY(!m)) return false; \
        } \
        KORB_QS_CMP(t, l, m); \
        if (t < 0) { \
            KORB_QS_CMP(t, m, r); \
            if (t < 0) {                                  /* 3-5-7: already ascending? */ \
                if (chklim && nel >= chklim) { \
                    chklim = 0; \
                    T *p = l; \
                    for (; p < r; p++) { KORB_QS_CMP(t, p, p + 1); if (t > 0) break; } \
                    if (p >= r) goto nxt; \
                } \
                goto loopA; \
            } \
            if (t > 0) { \
                KORB_QS_CMP(t, l, r); \
                if (t <= 0) NAME##_swap(m, r);            /* 3-5-4 */ \
                else NAME##_rot3(r, m, l);                /* 3-5-2 */ \
                goto loopA; \
            } \
            goto loopB;                                   /* 3-5-5 */ \
        } \
        if (t > 0) { \
            KORB_QS_CMP(t, m, r); \
            if (t > 0) {                                  /* 7-5-3: already descending? */ \
                if (chklim && nel >= chklim) { \
                    chklim = 0; \
                    T *p = l; \
                    for (; p < r; p++) { KORB_QS_CMP(t, p, p + 1); if (t < 0) break; } \
                    if (p >= r) { while (l < r) NAME##_swap(l++, r--); goto nxt; } \
                } \
                NAME##_swap(l, r); goto loopA; \
            } \
            if (t < 0) { \
                KORB_QS_CMP(t, l, r); \
                if (t <= 0) { NAME##_swap(l, m); goto loopB; }   /* 7-5-8 */ \
                NAME##_rot3(l, m, r); goto loopA;         /* 7-5-6 */ \
            } \
            NAME##_swap(l, r); goto loopA;                /* 7-5-5 */ \
        } \
        KORB_QS_CMP(t, m, r); \
        if (t < 0) goto loopA;                            /* 5-5-7 */ \
        if (t > 0) { NAME##_swap(l, r); goto loopB; }     /* 5-5-3 */ \
        for (;;) {                                        /* 5-5-5: find an element that differs */ \
            if (++l == r) goto nxt; \
            if (l == m) continue; \
            KORB_QS_CMP(t, l, m); \
            if (t > 0) { NAME##_swap(l, r); l = L; goto loopA; } \
            if (t < 0) { NAME##_swap(L, l); l = L; goto loopB; } \
        } \
    loopA:                                                /* left <= median < right */ \
        eq_l = true; eq_r = true; \
        for (;;) { \
            for (;;) { \
                if (++l == r) { l--; if (l != m) NAME##_swap(m, l); l--; goto fin; } \
                if (l == m) continue; \
                KORB_QS_CMP(t, l, m); \
                if (t > 0) { eq_r = false; break; } \
                if (t < 0) eq_l = false; \
            } \
            for (;;) { \
                if (l == --r) { l--; if (l != m) NAME##_swap(m, l); l--; goto fin; } \
                if (r == m) { m = l; break; } \
                KORB_QS_CMP(t, r, m); \
                if (t < 0) { eq_l = false; break; } \
                if (t == 0) break; \
            } \
            NAME##_swap(l, r); \
        } \
    loopB:                                                /* left < median <= right */ \
        eq_l = true; eq_r = true; \
        for (;;) { \
            for (;;) { \
                if (l == --r) { r++; if (r != m) NAME##_swap(r, m); r++; goto fin; } \
                if (r == m) continue; \
                KORB_QS_CMP(t, r, m); \
                if (t < 0) { eq_l = false; break; } \
                if (t > 0) eq_r = false; \
            } \
            for (;;) { \
                if (++l == r) { r++; if (r != m) NAME##_swap(r, m); r++; goto fin; } \
                if (l == m) { m = r; break; } \
                KORB_QS_CMP(t, l, m); \
                if (t > 0) { eq_r = false; break; } \
                if (t == 0) break; \
            } \
            NAME##_swap(l, r); \
        } \
    fin: \
        if (!eq_l && !eq_r) {                             /* the smaller side first */ \
            if (l - L < R - r) { top->L = r; top->R = R; top++; R = l; } \
            else               { top->L = L; top->R = l; top++; L = r; } \
            continue; \
        } \
        if (!eq_l) { R = l; continue; } \
        if (!eq_r) { L = r; continue; } \
    nxt: \
        if (top == stack) return true; \
        top--; L = top->L; R = top->R; \
    } \
}

/* The default <=> by value: korb_cmp_full doesn't allocate for builtin-comparable types, so the elements are sorted
 * in place.  A pair it can't compare stops the sort and is kept in bad_l / bad_r for the error. */
struct korb_sortctx { CTX *c; korb_value bad_l, bad_r; };
static inline int korb_sort_cmp(struct korb_sortctx *const sc, const korb_value *const p, const korb_value *const q) {
    const int r = korb_cmp_full(sc->c, *p, *q);
    if (UNLIKELY(r == 2)) { sc->bad_l = *p; sc->bad_r = *q; return KORB_QS_ABORT; }
    return r;
}
#define KORB_QS_CMPFN korb_sort_cmp
KORB_QS_DEFINE(korb_qs_value, korb_value, struct korb_sortctx)
#undef KORB_QS_CMPFN

/* Typed in-place sort for an all-Fixnum array.  A Fixnum korb_value is `(n<<1)|1`,
 * a strictly monotonic map of n, so comparing the raw korb_values as signed
 * korb_sword_t yields integer order — no per-compare korb_cmp_full
 * type dispatch, which dominates the generic path; equal Fixnums can't be told apart, so CRuby's order needs no copying.
 * Median-of-three quicksort with an insertion-sort cutoff; tail-recursion on
 * the larger side is looped to bound stack depth.  Reordering existing Fixnums
 * creates no heap edges → no write barrier needed (matches korb_m_ary_sort). */
static inline void korb_fix_insort(korb_value *const d, const korb_sword_t lo, const korb_sword_t hi) {
    for (korb_sword_t i = lo + 1; i <= hi; i++) {
        const korb_value k = d[i]; korb_sword_t j = i - 1;
        while (j >= lo && (korb_sword_t)d[j] > (korb_sword_t)k) { d[j + 1] = d[j]; j--; }
        d[j + 1] = k;
    }
}
static void korb_fix_qsort(korb_value *const d, korb_sword_t lo, korb_sword_t hi) {
    while (hi - lo > 16) {
        const korb_sword_t mid = lo + ((hi - lo) >> 1);   /* median-of-three pivot into d[hi-1] */
        if ((korb_sword_t)d[mid] < (korb_sword_t)d[lo])     { korb_value t = d[mid]; d[mid] = d[lo]; d[lo] = t; }
        if ((korb_sword_t)d[hi]  < (korb_sword_t)d[lo])     { korb_value t = d[hi];  d[hi]  = d[lo]; d[lo] = t; }
        if ((korb_sword_t)d[hi]  < (korb_sword_t)d[mid])    { korb_value t = d[hi];  d[hi]  = d[mid]; d[mid] = t; }
        const korb_value pivot = d[mid];
        { korb_value t = d[mid]; d[mid] = d[hi - 1]; d[hi - 1] = t; }   /* park pivot at hi-1 */
        korb_sword_t i = lo, j = hi - 1;
        for (;;) {
            do i++; while ((korb_sword_t)d[i] < (korb_sword_t)pivot);
            do j--; while ((korb_sword_t)d[j] > (korb_sword_t)pivot);
            if (i >= j) break;
            korb_value t = d[i]; d[i] = d[j]; d[j] = t;
        }
        { korb_value t = d[i]; d[i] = d[hi - 1]; d[hi - 1] = t; }       /* restore pivot to its seat */
        if (i - lo < hi - i) { korb_fix_qsort(d, lo, i - 1); lo = i + 1; }   /* recurse smaller side */
        else                 { korb_fix_qsort(d, i + 1, hi); hi = i - 1; }
    }
    korb_fix_insort(d, lo, hi);
}
/* Dispatch `a <=> b` (user / Comparable) → *out = sign(-1/0/1).  May GC (caller
 * re-fetches the array after the call).  nil result = incomparable → raise. */
static RESULT korb_cmp_spaceship(CTX *c, korb_value *slots, korb_value a, korb_value b, int *out) {
    slots[0] = a; slots[1] = b;
    RESULT r = korb_send(c, slots + 2, c->vm->mid_cmp, 0, 1);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(!FIXNUM_P(r.value))) return korb_cmpint_slots(c, slots, r.value, out);
    const korb_sword_t v = FIX2LONG(r.value);
    *out = (v > 0) - (v < 0);
    return RESULT_OK(KORB_NIL);
}

/* ---- the sort whose comparisons may run Ruby -------------------------------
 * The order lives in a libc index permutation, so a comparison that yields / GCs
 * moves nothing it depends on: both operands are re-read from the rooted array
 * before every call, and the array is rewritten once at the end. */
/* The permutation of *aref's indices, or NULL after a raise (*err).  The caller
 * frees it.  Uses slots[0..1] + the callee's. */
struct korb_qs_st { CTX *c; korb_value *slots; korb_ref aref; korb_sort_cmp_fn cmp; const void *ud; RESULT err; };
static inline int korb_qs_perm_cmp(struct korb_qs_st *const st, const uint32_t *const p, const uint32_t *const q) {
    korb_value *const slots = st->slots;
    const korb_value *const d = korb_ary_ptr(VAL2ARY(KORB_REF_GET(st->aref)));   /* re-read: the last compare may have GC'd */
    slots[0] = d[*p];
    slots[1] = d[*q];
    int r = 0;
    const RESULT cr = st->cmp(st->c, slots + 2, slots[0], slots[1], st->ud, &r);
    if (UNLIKELY(cr.state != KORB_NORMAL)) { st->err = cr; return KORB_QS_ABORT; }
    return r;
}
#define KORB_QS_CMPFN korb_qs_perm_cmp
KORB_QS_DEFINE(korb_qs_perm, uint32_t, struct korb_qs_st)
#undef KORB_QS_CMPFN
static uint32_t *korb_ary_sort_perm(CTX *c, korb_value *slots, korb_ref aref, korb_sort_cmp_fn cmp,
                                     const void *ud, RESULT *err) {
    const uint32_t n = VAL2ARY(KORB_REF_GET(aref))->len;
    uint32_t *const perm = malloc(sizeof(uint32_t) * (n ? n : 1));
    if (!perm) { *err = korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); return NULL; }
    for (uint32_t i = 0; i < n; i++) perm[i] = i;
    struct korb_qs_st st = { c, slots, aref, cmp, ud, RESULT_OK(KORB_NIL) };
    if (!korb_qs_perm(&st, perm, n)) { free(perm); *err = st.err; return NULL; }
    return perm;
}
/* Reorder *aref by perm (from korb_ary_sort_perm on an array of the same length).
 * Nothing here allocates on the GC heap. */
static bool korb_ary_apply_perm(CTX *c, korb_ref aref, const uint32_t *const perm) {
    KorbArray *const ar = VAL2ARY(KORB_REF_GET(aref));
    const uint32_t n = ar->len;
    korb_value *const snap = malloc(sizeof(korb_value) * (n ? n : 1));
    if (!snap) return false;
    memcpy(snap, korb_ary_ptr(ar), sizeof(korb_value) * n);
    for (uint32_t i = 0; i < n; i++) ARO_STORE(c, korb_ary_owner(ar), &korb_ary_ptr(ar)[i], snap[perm[i]]);
    free(snap);
    return true;
}
/* Sort the rooted *aref in place. */
static RESULT korb_ary_sort_ref(CTX *c, korb_value *slots, korb_ref aref, korb_sort_cmp_fn cmp, const void *ud) {
    RESULT err = RESULT_OK(KORB_NIL);
    uint32_t *const perm = korb_ary_sort_perm(c, slots, aref, cmp, ud, &err);
    if (!perm) return err;
    const bool ok = korb_ary_apply_perm(c, aref, perm);
    free(perm);
    return ok ? RESULT_OK(KORB_NIL) : korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
}
/* comparators */
static RESULT korb_sort_cmp_block(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out) {
    const struct korb_sort_blk *const k = ud;
    return korb_cmp_block(c, slots, a, b, k->block, k->def_env, k->cself, out);
}
static RESULT korb_sort_cmp_spaceship(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out) {
    (void)ud;
    if (UNLIKELY(korb_cmp_needs_send(a) || korb_cmp_needs_send(b)))
        return korb_cmp_spaceship(c, slots, a, b, out);
    const int r = korb_cmp_full(c, a, b);
    if (UNLIKELY(r == 2)) return korb_raise_cmperr(c, slots, 0, a, b, false);
    *out = r;
    return RESULT_OK(KORB_NIL);
}
/* sort!'s comparators: after a compare that ran Ruby, a receiver it froze stops the sort (array.c's sort_cmpint).
 * COW only marks the header the same way, so that is told apart in the cold part. */
struct korb_sort_bang { struct korb_sort_blk k; korb_ref recv; };
/* v: the compare's result (its operands still in slots[0..1]) */
static __attribute__((noinline, cold)) RESULT korb_sort_bang_frozen(CTX *const c, korb_value *const slots, const korb_ref recv, const korb_value v, int *const out) {
    CHECK(korb_cmpint_slots(c, slots, v, out));
    if (korb_ary_cow_p(KORB_REF_GET(recv))) return RESULT_OK(KORB_NIL);
    return korb_raise(c, slots, KORB_E_FROZEN, 0, "array frozen during sort");
}
#define KORB_SORT_RECV_FROZEN(g) (((const AroObjectHeader *)(uintptr_t)KORB_REF_GET((g)->recv))->flags & KORB_FL_FROZEN)
static RESULT korb_sort_cmp_block_bang(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out) {
    const struct korb_sort_bang *const g = ud;
    slots[0] = a; slots[1] = b;
    const RESULT r = korb_block_yield(c, slots + 2, g->k.block, g->k.def_env, &slots[0], 2, g->k.cself);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(KORB_SORT_RECV_FROZEN(g))) return korb_sort_bang_frozen(c, slots, g->recv, r.value, out);
    return korb_cmpint_slots(c, slots, r.value, out);
}
static RESULT korb_sort_cmp_spaceship_bang(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out) {
    const struct korb_sort_bang *const g = ud;
    CHECK(korb_sort_cmp_spaceship(c, slots, a, b, NULL, out));
    if (UNLIKELY(KORB_SORT_RECV_FROZEN(g))) return korb_sort_bang_frozen(c, slots, g->recv, LONG2FIX(*out), out);
    return RESULT_OK(KORB_NIL);
}
/* The one-pass part of korb_cmp_needs_send: a user object, a class (Module#<=>, Rails::Railtie.<=>) or an instance of a
 * builtin's subclass.  Containers are left out: korb_cmp_full stops at what it can't compare. */
static inline bool korb_own_cmp_p(const korb_value v) {
    if (!AROH_IS_GC_OBJECT(v)) return false;
    const unsigned t = KORB_OBJ_TYPE(v);
    return (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS) || t == KORB_OBJ_OBJECT || t == KORB_OBJ_CLASS;
}
/* Sort *dst by the default <=>; bang: sort!'s receiver, else NULL.  `slots` is free above dst. */
static inline __attribute__((always_inline)) RESULT korb_ary_sort_default(CTX *const c, korb_value *const slots, const korb_ref dst, const korb_ref *const bang) {
    /* korb_cmp_full is GC-free for builtin types so the items pointer stays valid; reordering existing
     * elements creates no new heap edges (all already tracked) → no write barrier. */
    KorbArray *const d = VAL2ARY(KORB_REF_GET(dst));
    korb_value *const dd0 = korb_ary_ptr(d);
    const uint32_t dn = d->len;
    bool all_fix = true, has_obj = false;
    for (uint32_t i = 0; i < dn; i++) {
        const korb_value e = dd0[i];
        if (!FIXNUM_P(e)) all_fix = false;
        if (korb_own_cmp_p(e)) { has_obj = true; break; }   /* → dispatch */
    }
    if (all_fix) {                      /* homogeneous Fixnum → callback-free typed sort */
        if (dn > 1) korb_fix_qsort(dd0, 0, (korb_sword_t)dn - 1);
        return RESULT_OK(KORB_NIL);
    }
    if (!has_obj) {
        struct korb_sortctx sc = { c, KORB_NIL, KORB_NIL };
        if (LIKELY(korb_qs_value(&sc, dd0, dn))) return RESULT_OK(KORB_NIL);
        if (!korb_eq_needs_send(sc.bad_l) && !korb_eq_needs_send(sc.bad_r))
            return korb_raise_cmperr(c, slots, 0, sc.bad_l, sc.bad_r, false);
        /* not comparable by value (arrays holding objects with their own <=>, e.g. [Date, name]):
         * sort again dispatching <=>, which also raises CRuby's error for a truly incomparable pair */
    }
    if (bang != NULL) {                 /* user/Comparable objects: <=> per compare (may GC) */
        const struct korb_sort_bang g = { { NULL, NULL, NULL }, *bang };
        return korb_ary_sort_ref(c, slots, dst, korb_sort_cmp_spaceship_bang, &g);
    }
    return korb_ary_sort_ref(c, slots, dst, korb_sort_cmp_spaceship, NULL);
}

/* rb_nmin_run (enum.c): min(n) / max(n) / min_by(n) / max_by(n) over *self's elements, comparing in CRuby's order
 * (a buffer of 4n elements, nmin_filter's quickselect when it fills, then rb_qsort_in_place of what is left).
 * The buffer (an Array of the elements, or of key, element pairs for _by) and the limit live in slots; every
 * compare or yield may GC / run Ruby, so all values are re-read from there by index.
 * slots: 0 buf, 1 limit, 2 / 3 comparator operands, 4 element, 5 key; callees use slots + 6. */
struct korb_nmin {
    korb_sword_t n;
    uint32_t elt;               /* 2 for _by (key, element), else 1 */
    bool rev, by, have_limit;
    NODE *block; korb_value *def_env; korb_value *cself;
};
/* the sign of cmp(slots[2], slots[3]), negated for max */
static RESULT korb_nmin_cmp(CTX *const c, korb_value *const slots, const struct korb_nmin *const st, int *const out) {
    int r = 0;
    if (!st->by && st->block != NULL) CHECK(korb_cmp_block(c, slots + 6, slots[2], slots[3], st->block, st->def_env, st->cself, &r));
    else CHECK(korb_sort_cmp_spaceship(c, slots + 6, slots[2], slots[3], NULL, &r));
    *out = r;
    return RESULT_OK(KORB_NIL);
}
/* buf[i * elt] vs buf[j * elt] (an element, or its key) */
static RESULT korb_nmin_cmp_idx(CTX *const c, korb_value *const slots, const struct korb_nmin *const st, const korb_sword_t i, const korb_sword_t j, int *const out) {
    const korb_value *const p = korb_ary_ptr(VAL2ARY(slots[0]));
    slots[2] = p[i * st->elt]; slots[3] = p[j * st->elt];
    CHECK(korb_nmin_cmp(c, slots, st, out));
    if (st->rev) *out = -*out;
    return RESULT_OK(KORB_NIL);
}
static void korb_nmin_swap(CTX *const c, const korb_value buf, const uint32_t elt, const korb_sword_t i, const korb_sword_t j) {
    KorbArray *const ar = VAL2ARY(buf);
    korb_value *const p = korb_ary_ptr(ar);
    for (uint32_t k = 0; k < elt; k++) {
        const korb_value t = p[i * elt + k], u = p[j * elt + k];
        ARO_STORE(c, korb_ary_owner(ar), &p[i * elt + k], u);
        ARO_STORE(c, korb_ary_owner(ar), &p[j * elt + k], t);
    }
}
/* nmin_filter: quickselect so that the n smallest (largest for max) are in front; the nth becomes the limit */
static RESULT korb_nmin_filter(CTX *const c, korb_value *const slots, struct korb_nmin *const st) {
    const korb_sword_t n = st->n;
    const korb_sword_t numelts = (korb_sword_t)(VAL2ARY(slots[0])->len / st->elt);
    if (numelts <= n) return RESULT_OK(KORB_NIL);
    korb_sword_t left = 0, right = numelts - 1, store_index;
    for (;;) {
        korb_sword_t pivot_index = left + (right - left) / 2, num_pivots = 1;
        korb_nmin_swap(c, slots[0], st->elt, pivot_index, right);
        pivot_index = right;
        store_index = left;
        korb_sword_t i = left;
        while (i <= right - num_pivots) {
            int r;
            CHECK(korb_nmin_cmp_idx(c, slots, st, i, pivot_index, &r));
            if (r == 0) {
                korb_nmin_swap(c, slots[0], st->elt, i, right - num_pivots);
                num_pivots++;
                continue;
            }
            if (r < 0) {
                korb_nmin_swap(c, slots[0], st->elt, i, store_index);
                store_index++;
            }
            i++;
        }
        korb_sword_t j = store_index;
        for (i = right; right - num_pivots < i; i--) {
            if (i <= j) break;
            korb_nmin_swap(c, slots[0], st->elt, j, i);
            j++;
        }
        if (store_index <= n && n <= store_index + num_pivots) break;
        if (n < store_index) right = store_index - 1;
        else left = store_index + num_pivots;
    }
    slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[store_index * st->elt];   /* the last pivot */
    st->have_limit = true;
    VAL2ARY(slots[0])->len = (uint32_t)(n * st->elt);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_nmin_run(CTX *const c, korb_value *const slots, const korb_ref self, const bool rev, const bool by, const korb_sword_t n,
                            NODE *const block, korb_value *const def_env, korb_value *const cself) {
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative size (%ld)", (long)n);   /* rb_nmin_run */
    if (UNLIKELY(n > LONG_MAX / 4 / (by ? 2 : 1))) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too big size");
    CHECK(korb_count_alloc_check(c, slots, n));
    if (n == 0) return korb_ary_new(c, slots, 0);          /* nothing is compared or yielded */
    struct korb_nmin st = { n, by ? 2u : 1u, rev, by, false, block, def_env, cself };
    const korb_sword_t bufmax = n * 4;
    const uint32_t len0 = VAL2ARY(KORB_REF_GET(self))->len;
    const korb_sword_t want = (korb_sword_t)len0 < bufmax ? (korb_sword_t)len0 : bufmax;
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, (uint32_t)(want * st.elt)));
    slots[1] = KORB_NIL;
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {   /* the length is read again: the block may change self */
        slots[4] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        if (by) {
            const RESULT r = korb_block_yield(c, slots + 6, block, def_env, &slots[4], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[5] = r.value;
        } else slots[5] = slots[4];
        if (st.have_limit) {
            slots[2] = slots[5]; slots[3] = slots[1];
            int r;
            CHECK(korb_nmin_cmp(c, slots, &st, &r));
            if (rev) r = -r;
            if (r >= 0) continue;
        }
        if (by) CHECK(korb_ary_push_val(c, slots + 6, KORB_REF_AT(&slots[0]), slots[5]));
        CHECK(korb_ary_push_val(c, slots + 6, KORB_REF_AT(&slots[0]), slots[4]));
        if ((korb_sword_t)(VAL2ARY(slots[0])->len / st.elt) == bufmax) CHECK(korb_nmin_filter(c, slots, &st));
    }
    CHECK(korb_nmin_filter(c, slots, &st));
    const uint32_t cnt = VAL2ARY(slots[0])->len / st.elt;
    slots[2] = UNWRAP(korb_ary_new(c, slots + 3, cnt));    /* the result */
    if (by) {                                              /* sort the keys, then the elements by the same order */
        slots[3] = UNWRAP(korb_ary_new(c, slots + 4, cnt));
        for (uint32_t i = 0; i < cnt; i++) CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), korb_ary_ptr(VAL2ARY(slots[0]))[i * 2]));
        RESULT err = RESULT_OK(KORB_NIL);
        uint32_t *const perm = korb_ary_sort_perm(c, slots + 6, KORB_REF_AT(&slots[3]), korb_sort_cmp_spaceship, NULL, &err);
        if (!perm) return err;
        for (uint32_t k = 0; k < cnt; k++) {
            const uint32_t i = perm[rev ? cnt - 1 - k : k];
            const RESULT r = korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[2]), korb_ary_ptr(VAL2ARY(slots[0]))[i * 2 + 1]);
            if (UNLIKELY(r.state != KORB_NORMAL)) { free(perm); return r; }
        }
        free(perm);
    } else {
        if (block != NULL) { const struct korb_sort_blk k = { block, def_env, cself }; CHECK(korb_ary_sort_ref(c, slots + 6, KORB_REF_AT(&slots[0]), korb_sort_cmp_block, &k)); }
        else CHECK(korb_ary_sort_default(c, slots + 6, KORB_REF_AT(&slots[0]), NULL));
        for (uint32_t k = 0; k < cnt; k++)
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[2]), korb_ary_ptr(VAL2ARY(slots[0]))[rev ? cnt - 1 - k : k]));
    }
    return RESULT_OK(slots[2]);
}

static inline __attribute__((always_inline)) RESULT korb_ary_sort_copy(CTX *const c, korb_value *const slots, const korb_ref self, const korb_ref *const bang,
                                 NODE *const block, korb_value *const def_env, korb_value *const cself) {
    uint32_t n = SELF_ARY->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < n; i++) {
        korb_value e = korb_ary_ptr(SELF_ARY)[i];
        CHECK(korb_ary_push_val(c, slots + 2, dst, e));   /* scratch above key slot */
    }
    if (block == NULL) CHECK(korb_ary_sort_default(c, slots + 1, dst, bang));
    else if (bang != NULL) {            /* comparator block: each compare yields (may GC) */
        const struct korb_sort_bang g = { { block, def_env, cself }, *bang };
        CHECK(korb_ary_sort_ref(c, slots + 1, dst, korb_sort_cmp_block_bang, &g));
    } else {
        const struct korb_sort_blk k = { block, def_env, cself };
        CHECK(korb_ary_sort_ref(c, slots + 1, dst, korb_sort_cmp_block, &k));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_sort(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    return korb_ary_sort_copy(c, slots, self, NULL, block, def_env, cself);
}

/* sort_by's scalar keys: a permutation ordered by korb_cmp_full; stops at a pair not comparable by value. */
struct korb_qs_keyst { CTX *c; const korb_value *k; };
static inline int korb_qs_key_cmp(struct korb_qs_keyst *const st, const uint32_t *const p, const uint32_t *const q) {
    const int r = korb_cmp_full(st->c, st->k[*p], st->k[*q]);
    return UNLIKELY(r == 2) ? KORB_QS_ABORT : r;
}
#define KORB_QS_CMPFN korb_qs_key_cmp
KORB_QS_DEFINE(korb_qs_key, uint32_t, struct korb_qs_keyst)
#undef KORB_QS_CMPFN
/* the same when every key is a plain String */
static inline int korb_qs_strkey_cmp(struct korb_qs_keyst *const st, const uint32_t *const p, const uint32_t *const q) {
    return korb_cmp_plain_str(st->c, st->k[*p], st->k[*q]);
}
#define KORB_QS_CMPFN korb_qs_strkey_cmp
KORB_QS_DEFINE(korb_qs_strkey, uint32_t, struct korb_qs_keyst)
#undef KORB_QS_CMPFN
/* enum.c's rb_uniform_intro_sort_2: sort_by over keys that are all Fixnum / Float is an (unstable) intro sort of the
 * (key, element) pairs, not rb_qsort_in_place, so ties come out in CRuby's order and a NaN is blamed on CRuby's pair. */
struct korb_usd { korb_value v, i; };
struct korb_ustate { CTX *c; bool err; korb_value bad_a, bad_b; };
static int korb_ucmp(struct korb_ustate *const u, const korb_value a, const korb_value b) {   /* rb_float_cmp(a, b) */
    const int r = korb_cmp_full(u->c, a, b);
    if (UNLIKELY(r == 2)) { if (!u->err) { u->err = true; u->bad_a = a; u->bad_b = b; } return 0; }
    return r;
}
static bool korb_uless(struct korb_ustate *const u, const korb_value a, const korb_value b) {
    if (FIXNUM_P(a) && FIXNUM_P(b)) return FIX2LONG(a) < FIX2LONG(b);
    if (FIXNUM_P(a)) return korb_ucmp(u, b, a) > 0;
    return korb_ucmp(u, a, b) < 0;
}
static bool korb_ularger(struct korb_ustate *const u, const korb_value a, const korb_value b) {
    if (FIXNUM_P(a) && FIXNUM_P(b)) return FIX2LONG(a) > FIX2LONG(b);
    if (FIXNUM_P(a)) return korb_ucmp(u, b, a) < 0;
    return korb_ucmp(u, a, b) > 0;
}
static void korb_uinsertion(struct korb_ustate *const u, struct korb_usd *const beg, struct korb_usd *const end) {
    if (end - beg < 2) return;
    for (struct korb_usd *index = beg + 1; index < end; index++) {
        const struct korb_usd tmp = *index;
        struct korb_usd *j = index, *k = index;
        if (korb_uless(u, tmp.v, beg->v)) {
            while (beg < j) { *j = *(--k); j = k; }
        } else {
            while (korb_uless(u, tmp.v, (--k)->v)) { *j = *k; j = k; }
        }
        *j = tmp;
    }
}
static void korb_uheap_down(struct korb_ustate *const u, struct korb_usd *const beg, size_t offset, const size_t len) {
    const struct korb_usd tmp = beg[offset];
    size_t c;
    while ((c = (offset << 1) + 1) <= len) {
        if (c < len && korb_uless(u, beg[c].v, beg[c + 1].v)) c++;
        if (!korb_uless(u, tmp.v, beg[c].v)) break;
        beg[offset] = beg[c];
        offset = c;
    }
    beg[offset] = tmp;
}
static void korb_uheapsort(struct korb_ustate *const u, struct korb_usd *const beg, struct korb_usd *const end) {
    const size_t n = (size_t)(end - beg);
    if (n < 2) return;
    for (size_t offset = n >> 1; offset > 0;) korb_uheap_down(u, beg, --offset, n - 1);
    for (size_t offset = n - 1; offset > 0;) {
        const struct korb_usd t = *beg; *beg = beg[offset]; beg[offset] = t;
        korb_uheap_down(u, beg, 0, --offset);
    }
}
static korb_value korb_umed3(struct korb_ustate *const u, const korb_value a, const korb_value b, const korb_value c3) {
    return korb_uless(u, a, b) ? (korb_uless(u, b, c3) ? b : korb_uless(u, c3, a) ? a : c3)
                               : (korb_uless(u, c3, b) ? b : korb_uless(u, a, c3) ? a : c3);
}
static void korb_uquick(struct korb_ustate *const u, struct korb_usd *const beg, struct korb_usd *const end, const size_t d) {
    if (end - beg <= 16) { korb_uinsertion(u, beg, end); return; }
    if (d == 0) { korb_uheapsort(u, beg, end); return; }
    const korb_value x = korb_umed3(u, beg->v, beg[(end - beg) >> 1].v, end[-1].v);
    struct korb_usd *i = beg, *j = end - 1;
    do {
        while (korb_uless(u, i->v, x)) i++;
        while (korb_uless(u, x, j->v)) j--;
        if (i <= j) { const struct korb_usd t = *i; *i = *j; *j = t; i++; j--; }
    } while (i <= j);
    j++;
    if (end - j > 1)   korb_uquick(u, j, end, d - 1);
    if (i - beg > 1)   korb_uquick(u, beg, i, d - 1);
}
static void korb_uniform_intro_sort(struct korb_ustate *const u, struct korb_usd *const p, const size_t n) {
    size_t d = 0;
    for (size_t m = n; m > 1; m >>= 1) d++;                        /* floor(log2 n) */
    bool sorted = true;
    for (struct korb_usd *q = p + 1; q < p + n; q++)
        if (korb_ularger(u, (q - 1)->v, q->v)) { sorted = false; break; }
    if (sorted) return;
    korb_uquick(u, p, p + n, d << 1);
}

/* sort_by after the keys are computed: reorders the parallel *vals / *keys by key (slots[2..] are free). */
static RESULT korb_sort_by_cols(CTX *c, korb_value *slots, korb_ref vals, korb_ref keys) {
    {   /* scalar keys: sort an index permutation — korb_cmp_full allocates
         * nothing, so no GC can move the arrays until the write-back below */
        KorbArray *const vd = VAL2ARY(KORB_REF_GET(vals)), *const kd = VAL2ARY(KORB_REF_GET(keys));
        const uint32_t n = vd->len;
        const korb_value *const kdat = korb_ary_ptr(kd);
        bool uniform = n >= 2;
        for (uint32_t i = 0; uniform && i < n; i++) if (!FIXNUM_P(kdat[i]) && !KORB_FLOAT_P(kdat[i])) uniform = false;
        if (uniform) {
            struct korb_usd *const pr = malloc(sizeof(struct korb_usd) * n);
            if (!pr) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
            for (uint32_t i = 0; i < n; i++) { pr[i].v = kdat[i]; pr[i].i = korb_ary_ptr(vd)[i]; }
            struct korb_ustate us = { c, false, KORB_NIL, KORB_NIL };
            korb_uniform_intro_sort(&us, pr, n);
            if (UNLIKELY(us.err)) {                          /* nothing was written back: the keys are still in *keys */
                free(pr);
                slots[2] = us.bad_a; slots[3] = us.bad_b;
                return korb_raise_cmperr(c, slots + 4, 0, slots[2], slots[3], false);
            }
            void *const vit = korb_ary_owner(vd), *const kit = korb_ary_owner(kd);
            korb_value *const vdat = korb_ary_ptr(vd), *const kdw = korb_ary_ptr(kd);
            for (uint32_t i = 0; i < n; i++) {
                ARO_STORE(c, vit, &vdat[i], pr[i].i);
                ARO_STORE(c, kit, &kdw[i], pr[i].v);
            }
            free(pr);
            return RESULT_OK(KORB_REF_GET(vals));
        }
        bool all_str = true;
        for (uint32_t i = 0; i < n; i++) {
            if (LIKELY(korb_plain_str_p(kdat[i]))) continue;
            all_str = false;
            if (korb_own_cmp_p(kdat[i])) goto dispatch_sort;
        }
        uint32_t *const perm = malloc(sizeof(uint32_t) * (n ? n : 1));
        if (!perm) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
        uint32_t *const src = perm;
        for (uint32_t i = 0; i < n; i++) src[i] = i;
        struct korb_qs_keyst ks = { c, kdat };
        const bool bail = !(all_str ? korb_qs_strkey : korb_qs_key)(&ks, perm, n);   /* not comparable by value: <=> below */
        if (bail) { free(perm); goto dispatch_sort; }
        korb_value *const old = malloc(sizeof(korb_value) * 2u * (n ? n : 1));   /* libc copy of both columns */
        if (!old) { free(perm); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); }
        memcpy(old, korb_ary_ptr(vd), sizeof(korb_value) * n);
        memcpy(old + n, kdat, sizeof(korb_value) * n);
        void *const vit = korb_ary_owner(vd), *const kit = korb_ary_owner(kd);
        korb_value *const vdat = korb_ary_ptr(vd), *const kdw = korb_ary_ptr(kd);
        for (uint32_t i = 0; i < n; i++) {
            ARO_STORE(c, vit, &vdat[i], old[src[i]]);
            ARO_STORE(c, kit, &kdw[i], old[n + src[i]]);
        }
        free(old);
        free(perm);
        return RESULT_OK(KORB_REF_GET(vals));
    }

  dispatch_sort:;   /* a key needs <=> dispatch (Comparable user object): sort the keys'
                     * indices, then reorder both columns the same way */
    {
        RESULT err = RESULT_OK(KORB_NIL);
        uint32_t *const perm = korb_ary_sort_perm(c, slots + 2, keys, korb_sort_cmp_spaceship, NULL, &err);
        if (!perm) return err;
        const bool ok = korb_ary_apply_perm(c, vals, perm) && korb_ary_apply_perm(c, keys, perm);
        free(perm);
        if (!ok) return korb_raise(c, slots + 2, KORB_E_RUNTIME, 0, "out of memory");
        return RESULT_OK(KORB_REF_GET(vals));
    }
}
/* sort_by: build parallel value+key arrays via the block, insertion-sort by key. */
static RESULT korb_m_ary_sort_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; ARY_REQUIRE_BLOCK("Array#sort_by");
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));        korb_ref vals = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));    korb_ref keys = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[2] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[2], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[3] = r.value;                              /* root key */
        CHECK(korb_ary_push_val(c, slots + 4, vals, slots[2]));
        CHECK(korb_ary_push_val(c, slots + 4, keys, slots[3]));
    }
    return korb_sort_by_cols(c, slots, vals, keys);
}
/* self.to_enum(:meth) — sized twin below; used where CRuby has no size fn. */
static RESULT korb_ary_to_enum(CTX *c, korb_value *slots, korb_ref self, const char *meth);

/* sort_by!: sort in place by block key (sort_by then copy back into self). */
static RESULT korb_m_ary_sort_by_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    /* No block → an Enumerator; the frozen check happens when it is driven. */
    if (UNLIKELY(block == NULL)) return korb_ary_to_enum(c, slots, self, "sort_by!");
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* CRuby raises FrozenError upfront, even on an empty array */
    RESULT sr = korb_m_ary_sort_by(c, slots, self, a, block, def_env, cself);   /* sorted copy at slots[0] */
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    slots[0] = sr.value;                                  /* root the sorted array */
    korb_ref sorted = KORB_REF_AT(&slots[0]);
    KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* frozen by the block: CRuby's replace raises (once, after the sort) */
    VAL2ARY(KORB_REF_GET(self))->len = 0;
    uint32_t n = VAL2ARY(KORB_REF_GET(sorted))->len;
    for (uint32_t i = 0; i < n; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(sorted)))[i];
        CHECK(korb_ary_push_val(c, slots + 1, self, e));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* self.to_enum(:meth) — for no-block enumerator returns. */
static RESULT korb_ary_to_enum(CTX *c, korb_value *slots, korb_ref self, const char *meth) {
    slots[0] = KORB_REF_GET(self);
    meth = korb_enum_called_name(c, slots[0], meth);
    slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
    return korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1, NULL, NULL, NULL);
}
/* self.to_enum(:meth[, arg]) — the predicate-driven methods (find/rfind/rindex/
 * bsearch/…) have no size function in CRuby, and find's `ifnone` has to be
 * replayed when the enumerator is driven.  `arg` is KORB_NIL when absent. */
static RESULT korb_ary_to_enum_unsized(CTX *c, korb_value *slots, korb_ref self, const char *meth, korb_slice a) {
    const bool has_arg = KORB_SLICE_LEN(a) > 0;
    slots[0] = KORB_REF_GET(self);
    meth = korb_enum_called_name(c, slots[0], meth);   /* detect */
    slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
    if (has_arg) slots[2] = KORB_SLICE_GET(a, 0);
    return korb_send_impl(c, slots + (has_arg ? 3 : 2), korb_intern_lit(c->vm, "to_enum", 7), 0, has_arg ? 2 : 1, NULL, NULL, NULL);
}
/* min_by(want=-1) / max_by(want=1): element with the extreme block key. */
static RESULT korb_ary_minmax_by(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *cself, int want) {
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "min_by", 6)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    slots[0] = KORB_NIL;   /* best value */
    slots[1] = KORB_NIL;   /* best key */
    bool have = false;
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[2] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[2], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[3] = r.value;
        if (!have) { slots[0] = slots[2]; slots[1] = slots[3]; have = true; continue; }
        int cmp;
        CHECK(korb_cmp_keys(c, slots + 4, slots[3], slots[1], &cmp));
        if ((want < 0 && cmp < 0) || (want > 0 && cmp > 0)) { slots[0] = slots[2]; slots[1] = slots[3]; }
    }
    return RESULT_OK(slots[0]);
}
/* A count argument (NUM2LONG): #to_int, a Bignum is a RangeError, anything else TypeError naming the class. */
static RESULT korb_ary_count_arg(CTX *c, korb_value *slots, const korb_value v, korb_sword_t *out) {
    if (LIKELY(korb_to_index(v, out))) return RESULT_OK(KORB_NIL);
    slots[0] = v;                                         /* the original, rooted for the message */
    korb_value iv = v;
    if (!KORB_INTEGER_P(v)) {
        const RESULT cr = korb_coerce_to_int(c, slots + 1, &iv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE) return korb_raise_no_int(c, slots + 1, iv);
    }
    if (!korb_to_index(iv, out)) return korb_raise(c, slots + 1, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    return RESULT_OK(KORB_NIL);
}
/* min_by(n)/max_by(n): rb_nmin_run with the block as the key function. */
static RESULT korb_ary_minmax_by_n(CTX *c, korb_value *slots, korb_ref self, korb_value nv, NODE *block, korb_value *def_env, korb_value *cself, bool want_max) {
    korb_sword_t n;
    CHECK(korb_ary_count_arg(c, slots, nv, &n));
    return korb_nmin_run(c, slots, self, want_max, true, n, block, def_env, cself);
}
static RESULT korb_m_ary_min_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (block == NULL) return korb_ary_to_enum(c, slots, self, "min_by");
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) return korb_ary_minmax_by_n(c, slots, self, KORB_SLICE_GET(a, 0), block, def_env, cself, false);
    return korb_ary_minmax_by(c, slots, self, block, def_env, cself, -1);
}
static RESULT korb_m_ary_max_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (block == NULL) return korb_ary_to_enum(c, slots, self, "max_by");
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) return korb_ary_minmax_by_n(c, slots, self, KORB_SLICE_GET(a, 0), block, def_env, cself, true);
    return korb_ary_minmax_by(c, slots, self, block, def_env, cself,  1);
}
/* OPTIMIZED_CMP(a, b): a nil `<=>` raises naming (a, b). */
static RESULT korb_mmb_cmp(CTX *c, korb_value *slots, const korb_value a, const korb_value b, int *out) {
    if (korb_plain_str_p(a) && korb_plain_str_p(b)) { *out = korb_cmp_plain_str(c, a, b); return RESULT_OK(KORB_NIL); }
    if (LIKELY(!korb_cmp_needs_send(a) && !korb_cmp_needs_send(b))) {
        const int cmp = korb_cmp_full(c, a, b);
        if (LIKELY(cmp != 2)) { *out = cmp; return RESULT_OK(KORB_NIL); }
    }
    slots[0] = slots[2] = a; slots[1] = slots[3] = b;   /* 2, 3 keep the pair for the message */
    RESULT r = korb_send(c, slots + 4, c->vm->mid_cmp, 0, 1);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(r.value == KORB_NIL)) return korb_raise_cmperr(c, slots + 4, 0, slots[2], slots[3], false);
    return korb_cmpint_slots(c, slots + 4, r.value, out);
}
/* minmax_by_i_update: slots[6,7] is the pair's low (elem, key), slots[8,9] its high. */
static RESULT korb_mmb_update(CTX *c, korb_value *slots, bool *have) {
    int cmp;
    if (!*have) { slots[0] = slots[6]; slots[1] = slots[7]; slots[2] = slots[8]; slots[3] = slots[9]; *have = true; return RESULT_OK(KORB_NIL); }
    CHECK(korb_mmb_cmp(c, slots + 10, slots[7], slots[1], &cmp));
    if (cmp < 0) { slots[0] = slots[6]; slots[1] = slots[7]; }
    CHECK(korb_mmb_cmp(c, slots + 10, slots[9], slots[3], &cmp));
    if (cmp > 0) { slots[2] = slots[8]; slots[3] = slots[9]; }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_minmax_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (block == NULL) return korb_ary_to_enum(c, slots, self, "minmax_by");
    /* One yield per element, elements taken in pairs as enum.c minmax_by_i does
     * (the comparison order shows in "comparison of X with Y failed"). */
    /* slots: 0 min 1 min_key 2 max 3 max_key 4 held 5 held_key 6 lo 7 lo_key 8 hi 9 hi_key */
    bool have = false, held = false;
    int cmp;
    slots[0] = slots[2] = KORB_NIL;   /* an empty array yields [nil, nil] */
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[8] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 10, block, def_env, &slots[8], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[9] = r.value;
        if (!held) { slots[4] = slots[8]; slots[5] = slots[9]; held = true; continue; }
        held = false;
        CHECK(korb_mmb_cmp(c, slots + 10, slots[5], slots[9], &cmp));   /* held <=> new */
        if (cmp == 0) { slots[6] = slots[8] = slots[4]; slots[7] = slots[9] = slots[5]; }
        else if (cmp < 0) { slots[6] = slots[4]; slots[7] = slots[5]; }
        else { slots[6] = slots[8]; slots[7] = slots[9]; slots[8] = slots[4]; slots[9] = slots[5]; }
        CHECK(korb_mmb_update(c, slots, &have));
    }
    if (held) { slots[6] = slots[8] = slots[4]; slots[7] = slots[9] = slots[5]; CHECK(korb_mmb_update(c, slots, &have)); }
    slots[4] = UNWRAP(korb_ary_new(c, slots + 4, 2));
    CHECK(korb_ary_push_val(c, slots + 5, KORB_REF_AT(&slots[4]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 5, KORB_REF_AT(&slots[4]), slots[2]));
    return RESULT_OK(slots[4]);
}
/* filter_map: collect block results that are truthy. */
static RESULT korb_m_ary_filter_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; ARY_REQUIRE_BLOCK("Array#filter_map");
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) CHECK(korb_ary_push_val(c, slots + 1, dst, r.value));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* flat_map: a non-Array block result (at slots[-1], rooted) tries #to_ary; nil keeps it.  slots[-1] is updated in place. */
static RESULT korb_flat_map_to_ary(CTX *c, korb_value *slots) {
    if (!KORB_ARRAY_P(slots[-1]) && KORB_CONV_CANDIDATE_C(c, slots[-1])) {
        const uint32_t to_ary = korb_intern_lit(c->vm, "to_ary", 6);
        if (korb_responds_to_coerce(c, slots, slots[-1], to_ary)) {   /* an overridden #respond_to? decides */
            RESULT tr = korb_send_impl(c, slots, to_ary, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
            if (UNLIKELY(tr.value != KORB_NIL && !KORB_ARRAY_P(tr.value)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Array (%s#to_ary gives %s)",
                                  korb_coerce_name(c, slots[-1]), korb_coerce_name(c, slots[-1]), korb_coerce_name(c, tr.value));
            if (KORB_ARRAY_P(tr.value)) slots[-1] = tr.value;
        }
    }
    return RESULT_OK(slots[-1]);
}
/* flat_map: map then flatten one level (Array results spliced). */
static RESULT korb_m_ary_flat_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) {                          /* no block → Enumerator tagged op=3 so .with_index/.each flat-map */
        slots[0] = UNWRAP(korb_enum_desc(c, slots, KORB_REF_GET(self), "flat_map"));
        RESULT er = korb_enum_new(c, slots + 1, KORB_REF_GET(self), slots[0]);
        if (er.state == KORB_NORMAL) VAL2ENUM(er.value)->op = 3;
        return er;
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, cself));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];
        RESULT r = korb_yseq_call(c, &ys, &slots[0], 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;                              /* root result */
        CHECK(korb_flat_map_to_ary(c, slots + 1));
        if (KORB_ARRAY_P(slots[0])) {
            uint32_t m = VAL2ARY(slots[0])->len;
            for (uint32_t j = 0; j < m; j++) {
                korb_value e = korb_ary_ptr(VAL2ARY(slots[0]))[j];
                CHECK(korb_ary_push_val(c, slots + 1, dst, e));
            }
        } else {
            CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* partition: [truthy_elems, falsy_elems]. */
static RESULT korb_m_ary_partition(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; ARY_REQUIRE_BLOCK("Array#partition");
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));        korb_ref yes = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));    korb_ref no  = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[2] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK(korb_ary_push_val(c, slots + 3, KORB_TRUTHY(r.value) ? yes : no, slots[2]));
    }
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));    korb_ref out = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, out, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, out, slots[1]));
    return RESULT_OK(KORB_REF_GET(out));
}
/* group_by: Hash{ block_key => [elems...] }. */
static RESULT korb_m_ary_group_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; ARY_REQUIRE_BLOCK("Array#group_by");
    slots[0] = UNWRAP(korb_hash_new(c, slots, 4));       korb_ref h = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[1] = korb_ary_ptr(ary)[i];                  /* element */
        RESULT r = korb_block_yield(c, slots + 3, block, def_env, &slots[1], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[2] = r.value;                              /* key */
        RESULT ferr; int32_t idx = korb_hash_find_ctx(c, slots + 4, h, slots[2], &ferr);   /* CTX-aware (custom eql?/hash key) */
        if (UNLIKELY(ferr.state != KORB_NORMAL)) return ferr;
        if (idx < 0) {                                   /* new bucket array */
            slots[3] = UNWRAP(korb_ary_new(c, slots + 4, 4));
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
            CHECK(korb_hash_set(c, slots + 4, h, KORB_REF_AT(&slots[2]), slots[3]));
        } else {
            korb_value bucket = korb_hash_pairs(VAL2HASH(KORB_REF_GET(h)))[2 * idx + 1];
            slots[3] = bucket;
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
        }
    }
    return RESULT_OK(KORB_REF_GET(h));
}

/* grep(pat)(keep=1) / grep_v(pat)(keep=0): select by `pat === elem`, optional block map. */
static RESULT korb_ary_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool keep) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    const bool restore_md = (block == NULL);                        /* CRuby leaves $~ alone unless a block runs */
    korb_ref saved_md = SLOTS_PUSH(slots, restore_md ? korb_re_get_lastmatch(c) : KORB_NIL);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];                  /* root elem across yield */
        const korb_value _grep_pat = KORB_SLICE_GET(a, 0);
        bool _m;
        if (KORB_REGEXP_P(_grep_pat)) {
            slots[1] = _grep_pat;                                   /* root the pattern (a Regexp is movable) across the build */
            if (LIKELY(KORB_STRING_P(slots[0]) || SYMBOL_P(slots[0]))) {
                CHECK(korb_re_check_subject(c, slots + 2, slots[0]));   /* broken subject → ArgumentError, as Regexp#=== */
                _m = korb_re_caseeq_backref(c, slots + 2, KORB_REF_GET(KORB_REF_AT(&slots[1])), slots[0]);
            } else {                                                /* anything else: full Regexp#===, which coerces through #to_str */
                slots[2] = slots[0];
                const RESULT er = korb_send(c, slots + 3, c->vm->mid_eqq, 0, 1);
                if (UNLIKELY(er.state != KORB_NORMAL)) return er;
                _m = KORB_TRUTHY(er.value);
            }
        } else {
            CHECK(korb_pat_eq(c, slots + 1, _grep_pat, slots[0], &_m));
        }
        if (_m == keep) {
            if (block != NULL) {
                RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                CHECK(korb_ary_push_val(c, slots + 1, dst, r.value));
            } else {
                CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
            }
        }
    }
    if (restore_md) korb_re_set_lastmatch(c, KORB_REF_GET(saved_md));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_ary_grep(c, slots, self, a, block, def_env, cself, true); }
static RESULT korb_m_ary_grep_v(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_ary_grep(c, slots, self, a, block, def_env, cself, false); }

static RESULT korb_m_ary_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* int_float_ext.c */
static RESULT korb_m_ary_sort_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                   NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    /* sort a copy (O(n log n); dispatches <=> or yields as needed, which may GC) and adopt its order */
    (void)a;
    RESULT sr = korb_ary_sort_copy(c, slots, self, &self, block, def_env, cself);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    slots[0] = sr.value;
    /* the block may have frozen or replaced self: CRuby checks, then the sorted copy wins whole */
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags & KORB_FL_FROZEN)) {
        if (!korb_ary_cow_p(KORB_REF_GET(self))) return korb_raise(c, slots + 1, KORB_E_FROZEN, 0, "array frozen during sort");
        CHECK(korb_ary_unshare(c, slots + 1, KORB_REF_GET(self)));   /* the block sliced it (ARYSHARE) */
    }
    if (UNLIKELY(VAL2ARY(KORB_REF_GET(self))->len != VAL2ARY(slots[0])->len))
        return korb_m_ary_replace(c, slots + 1, self, KORB_SLICE_MAKE(slots, 1));
    KorbArray *const dst = VAL2ARY(KORB_REF_GET(self));
    void *const dstit = korb_ary_owner(dst); korb_value *const dstit_d = korb_ary_ptr(dst);
    const KorbArray *const src = VAL2ARY(slots[0]);
    for (uint32_t i = 0; i < dst->len && i < src->len; i++)
        ARO_STORE(c, dstit, &dstit_d[i], korb_ary_ptr(src)[i]);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_tally(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1) {                     /* tally(hash): accumulate into it (rb_to_hash_type, then frozen?) */
        korb_value hv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!KORB_HASH_P(hv))) {
            const RESULT cr = korb_coerce_to_hash(c, slots, &hv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (UNLIKELY(cr.value != KORB_TRUE))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Hash", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        }
        slots[0] = hv;
        KORB_CHECK_FROZEN(c, slots + 1, slots[0]);
    } else
        slots[0] = UNWRAP(korb_hash_new(c, slots, 4));
    korb_ref h = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[1] = korb_ary_ptr(ary)[i];                 /* elem (root) */
        RESULT ferr; int32_t idx = korb_hash_find_ctx(c, slots + 2, h, slots[1], &ferr);   /* CTX-aware key */
        if (UNLIKELY(ferr.state != KORB_NORMAL)) return ferr;
        if (idx < 0) slots[2] = LONG2FIX(1);
        else {
            const korb_value cur = korb_hash_pairs(VAL2HASH(KORB_REF_GET(h)))[2*idx+1];
            if (FIXNUM_P(cur) && FIX2LONG(cur) >= 0 && FIX2LONG(cur) < FIXNUM_MAX) slots[2] = LONG2FIX(FIX2LONG(cur) + 1);   /* CRuby compares VALUEs unsigned: negatives raise */
            else if (KORB_INTEGER_P(cur) && !FIXNUM_P(cur)) slots[2] = UNWRAP(korb_int_arith(c, slots + 3, cur, LONG2FIX(1), 0, 0));
            else return korb_raise(c, slots + 3, KORB_E_TYPE, 0, "wrong argument type %s (expected Integer)", korb_coerce_name(c, cur));
        }
        CHECK(korb_hash_set(c, slots + 3, h, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(h));
}
/* Join `aref`'s array into `ms`, recursing into nested arrays, with each non-array
 * element rendered via #to_s — dispatched for user objects (which can GC), so the
 * array is re-read each step and cycle detection uses the KORB_FL_JOIN_VISITING
 * header flag (survives GC moves) rather than raw pointers.  Returns RAISE on a
 * recursive-array cycle or a propagated #to_s error.  `sepref` roots the (String
 * or nil) separator; `slots` is a fresh rooted region. */
/* Merge one element's encoding into the join result's: an ASCII-only element
 * never forces one, two different real ones give up (UINT32_MAX = keep UTF-8). */
#define KORB_JOIN_ENC_NONE (UINT32_MAX - 1u)   /* no non-ASCII element seen yet */
/* Fold one element into the running result encoding, exactly as rb_str_append
 * would: the result starts US-ASCII and widens to the first non-7-bit
 * element's encoding.  UINT32_MAX marks an incompatible pair (CompatibilityError). */
/* `acc` = the length of the result so far: an empty one takes a non-ASCII-compatible piece's encoding. */
static void korb_join_enc_merge(CTX *c, korb_value str, size_t acc, uint32_t *enc, bool *asc, uint32_t bad[2]) {
    if (*enc == UINT32_MAX) return;
    /* CRuby appends into a copy of the FIRST element, so that element's encoding
     * seeds the result and a later 7-bit piece never changes it. */
    if (*enc == KORB_JOIN_ENC_NONE) {
        *enc = KORB_STR_ENC(str);
        *asc = korb_str_ascii_only_p(c->vm, str);
        return;
    }
    const uint32_t e = KORB_STR_ENC(str);
    if (e == *enc) { if (!korb_str_ascii_only_p(c->vm, str)) *asc = false; return; }
    if (korb_enc_ascii_compat_idx(c->vm, e) && korb_enc_ascii_compat_idx(c->vm, *enc)) {   /* UTF-16 etc. never mix */
        if (korb_str_ascii_only_p(c->vm, str)) return;  /* 7-bit: fits any ASCII-compatible destination */
        if (*asc) { *enc = e; *asc = false; return; }   /* nothing non-7-bit yet → adopt */
    }
    if (VAL2STR(str)->len == 0) return;                  /* an empty piece never conflicts */
    if (acc == 0) { *enc = e; *asc = korb_str_ascii_only_p(c->vm, str); return; }   /* ["", utf32].join (CRuby) */
    bad[0] = *enc; bad[1] = e; *enc = UINT32_MAX;
}
/* `enc`: the negotiated result encoding (KORB_ENC_USASCII until a non-ASCII-only
 * element sets it; UINT32_MAX once two incompatible ones meet). */
static RESULT korb_join_rec(CTX *c, korb_value *slots, struct korb_bb *const ms, korb_ref aref, korb_ref sepref, bool *first, uint32_t *enc, bool *asc, uint32_t bad[2]) {
    if (((AroObjectHeader *)(uintptr_t)KORB_REF_GET(aref))->flags & KORB_FL_JOIN_VISITING)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "recursive array join");
    ((AroObjectHeader *)(uintptr_t)KORB_REF_GET(aref))->flags |= KORB_FL_JOIN_VISITING;
    RESULT rr = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(aref))->len; i++) {
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(aref)))[i];   /* root the element (re-read: a prior #to_s may have moved the array) */
        /* Element order per CRuby: an Array (or an object with #to_ary but no
         * #to_str) recurses; otherwise #to_str, then #to_s.  The recursion happens
         * before the separator so a nested array isn't given a leading one.  The
         * #to_str/#to_ary probes honor #respond_to_missing? (proxies/mocks); the
         * element stays rooted in slots[0] across those dispatches. */
        const uint32_t to_str_id = korb_intern_lit(c->vm, "to_str", 6), to_ary_id = korb_intern_lit(c->vm, "to_ary", 6);
        /* Resolve the element to either an array (recurse, no separator) or a
         * scalar String (write with separator), following CRuby's #to_str →
         * #to_ary → #to_s chain where a nil conversion falls through to the next.
         * The receiver stays at slots[0]; `scalar` is captured last (no GC before
         * the fwrite).  korb_send_impl takes the element as receiver via slots+1. */
        korb_value scalar = KORB_NIL;
        bool recurse = KORB_ARRAY_P(slots[0]), conv = false;   /* conv: slots[1] holds the element #to_ary came from */
        bool any_s = false;
        /* a Regexp / Hash / Range ... goes through its #to_s too (rb_obj_as_string): its text may be non-ASCII */
        const bool via_send = KORB_OBJECT_P(slots[0]) || (UNLIKELY(c->vm->imm_to_str_defined) && !AROH_IS_GC_OBJECT(slots[0]) && korb_imm_class_has_conv(c, slots[0], true)) ||
                              (AROH_IS_GC_OBJECT(slots[0]) && !KORB_STRING_P(slots[0]) && !KORB_FLOAT_P(slots[0]) && !KORB_BIGNUM_P(slots[0]));
        if (!recurse && via_send) {
            if (korb_responds_to_coerce(c, slots + 1, slots[0], to_str_id)) {   /* #to_str: String, else fall through */
                RESULT r = korb_send_impl(c, slots + 1, to_str_id, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(r.state != KORB_NORMAL)) { rr = r; goto done; }
                if (KORB_STRING_P(r.value)) scalar = r.value;
                else if (UNLIKELY(r.value != KORB_NIL)) { rr = korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "String", "to_str"); goto done; }   /* rb_check_string_type */
            }
            if (scalar == KORB_NIL) {   /* #to_ary (rb_check_funcall: #respond_to? / method_missing aware): Array → recurse */
                korb_value cv = slots[0];
                const RESULT r = korb_check_funcall(c, slots + 1, &cv, to_ary_id);
                if (UNLIKELY(r.state != KORB_NORMAL)) { rr = r; goto done; }
                if (r.value == KORB_TRUE && UNLIKELY(cv != KORB_NIL && !KORB_ARRAY_P(cv))) { rr = korb_raise_conv_mismatch(c, slots + 1, slots[0], cv, "Array", "to_ary"); goto done; }
                if (r.value == KORB_TRUE && KORB_ARRAY_P(cv)) {
                    /* CRuby detects the recursion on the element itself: a #to_ary that answers a fresh [self] */
                    if (((AroObjectHeader *)(uintptr_t)slots[0])->flags & KORB_FL_JOIN_VISITING) { rr = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "recursive array join"); goto done; }
                    slots[1] = slots[0]; slots[0] = cv; recurse = true; conv = true;
                }
            }
            if (!recurse && scalar == KORB_NIL && AROH_IS_GC_OBJECT(slots[0])) {   /* #to_s last (an immediate's own path below) */
                RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(r.state != KORB_NORMAL)) { rr = r; goto done; }
                if (KORB_STRING_P(r.value)) scalar = r.value;           /* non-String → fprint below */
                else any_s = true;                                      /* rb_obj_as_string → rb_any_to_s */
            }
        }
        if (!recurse && scalar == KORB_NIL && SYMBOL_P(slots[0])) {   /* a Symbol's name keeps its own encoding */
            RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) { rr = r; goto done; }
            scalar = r.value;
        }
        if (recurse) {                                                 /* a nested array is ONE element: [[], []].join("-") is "-" */
            if (!*first && KORB_STRING_P(KORB_REF_GET(sepref))) {
                korb_join_enc_merge(c, KORB_REF_GET(sepref), ms->len, enc, asc, bad);
                const KorbString *const sep = VAL2STR(KORB_REF_GET(sepref));
                korb_bb_put(ms, korb_str_ptr(sep), sep->len);
            }
            bool inner_first = true;
            if (!conv) slots[1] = KORB_NIL;
            else ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_JOIN_VISITING;
            rr = korb_join_rec(c, slots + 2, ms, KORB_REF_AT(&slots[0]), sepref, &inner_first, enc, asc, bad);
            if (conv) ((AroObjectHeader *)(uintptr_t)slots[1])->flags &= ~(uint32_t)KORB_FL_JOIN_VISITING;   /* re-read: may have moved */
            if (UNLIKELY(rr.state != KORB_NORMAL)) goto done;
            if (*enc == KORB_JOIN_ENC_NONE) { *enc = KORB_ENC_USASCII; *asc = true; }   /* an empty nested result is US-ASCII */
            *first = false;
            continue;
        }
        if (!*first && KORB_STRING_P(KORB_REF_GET(sepref))) {
            korb_join_enc_merge(c, KORB_REF_GET(sepref), ms->len, enc, asc, bad);
            const KorbString *const sep = VAL2STR(KORB_REF_GET(sepref));
            korb_bb_put(ms, korb_str_ptr(sep), sep->len);
        }
        const korb_value sv = KORB_STRING_P(scalar) ? scalar : (KORB_STRING_P(slots[0]) ? slots[0] : KORB_NIL);
        if (sv != KORB_NIL) {
            korb_join_enc_merge(c, sv, ms->len, enc, asc, bad);
            korb_bb_put(ms, korb_str_ptr(VAL2STR(sv)), VAL2STR(sv)->len);   /* String element / #to_str result */
        }
        else {
            /* Integer / nil / Symbol ... #to_s is US-ASCII: as the first piece it starts the result there (ary_join_1_str) */
            if (*enc == KORB_JOIN_ENC_NONE) { *enc = KORB_ENC_USASCII; *asc = true; }
            if (FIXNUM_P(slots[0])) { char nb[24]; korb_bb_put(ms, nb, korb_fix_dec(nb, FIX2LONG(slots[0]))); }
            else if (UNLIKELY(any_s)) {
                korb_value k = korb_dispatch_class(c, slots[0]);
                while (KORB_CLASS_P(k) && VAL2CLASS(k)->is_singleton) k = VAL2CLASS(k)->superclass;   /* rb_obj_class */
                KORB_BB_VIA_FILE(ms, (fputs("#<", vf_), korb_fprint_class_desc(c, vf_, k), fprintf(vf_, ":0x%016lx>", korb_inspect_addr(c, slots[0]))));
            }
            else KORB_BB_VIA_FILE(ms, korb_fprint_to_s_s(c, slots + 1, vf_, slots[0]));       /* immediate / builtin / non-String #to_s (slots: a Class may override it) */
        }
        *first = false;
    }
  done:
    ((AroObjectHeader *)(uintptr_t)KORB_REF_GET(aref))->flags &= ~(uint32_t)KORB_FL_JOIN_VISITING;   /* re-read (may have moved) */
    return rr;
}
static RESULT korb_m_ary_join(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    /* CRuby warns about a non-nil $, before it looks at self, so `[].join` warns too */
    if ((KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL) &&
        KORB_STRING_P(korb_const_get(c->vm, korb_intern_lit(c->vm, "$,", 2))))
        CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "$, is set to non-nil value"));
    /* coerced separator parked in slots[0] so it survives the per-element to_s allocs */
    slots[0] = KORB_NIL;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
        korb_value sv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!KORB_STRING_P(sv))) {                         /* coerce a #to_str separator */
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            const korb_value scls = korb_dispatch_class(c, sv);
            if ((KORB_OBJECT_P(sv) || (KORB_CLASS_P(scls) && korb_find_method_c(c->vm, scls, to_str, NULL) != NULL)) &&   /* an immediate: class-level #to_str only, not a refinement's */
                korb_responds_to_coerce_p(c, slots, &sv, to_str)) {
                slots[0] = sv;
                const RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");   /* nil too: "gives nil" */
                sv = sr.value;
            }
            if (UNLIKELY(!KORB_STRING_P(sv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        }
        slots[0] = sv;                                              /* the (possibly coerced) String sep */
    }
    if (SELF_ARY->len == 0) {                                       /* [].join → "" (the separator is still validated above) */
        RESULT e = korb_str_new(c, slots, "", 0);
        if (LIKELY(e.state == KORB_NORMAL)) KORB_STR_ENC_SET(e.value, KORB_ENC_USASCII);   /* CRuby starts at US-ASCII */
        return e;
    }
    if (slots[0] == KORB_NIL) {                                    /* no explicit separator → fall back to $, */
        const korb_value ofs = korb_const_get(c->vm, korb_intern_lit(c->vm, "$,", 2));
        if (KORB_STRING_P(ofs)) slots[0] = ofs;                    /* warned above */
    }
    {   /* all elements Strings (the usual case): size it, allocate once and copy — no stdio stream, no dispatch */
        const KorbArray *const ar = SELF_ARY;
        const korb_value *const it = korb_ary_ptr(ar);
        const uint32_t seplen = KORB_STRING_P(slots[0]) ? VAL2STR(slots[0])->len : 0;
        uint64_t total = (uint64_t)seplen * (ar->len - 1);
        uint32_t i = 0;
        /* EXPERIMENT JOINENC: every piece in one encoding is the result's — no 7-bit scan of each (etanni: 5% in the scans) */
        const uint32_t enc0 = KORB_STRING_P(it[0]) ? KORB_STR_ENC(it[0]) : 0;
        bool one_enc = seplen == 0 || KORB_STR_ENC(slots[0]) == enc0;
        for (; i < ar->len && KORB_STRING_P(it[i]); i++) { total += VAL2STR(it[i])->len; one_enc &= KORB_STR_ENC(it[i]) == enc0; }
        if (i == ar->len && total < (1u << 31)) {
            uint32_t jenc = one_enc ? enc0 : KORB_JOIN_ENC_NONE, jbad[2] = {0, 0};
            bool jasc = true;
            size_t acc = 0;
            for (uint32_t k = 0; k < ar->len && !one_enc; k++) {   /* the order korb_join_rec merges them in */
                if (k != 0 && seplen != 0) { korb_join_enc_merge(c, slots[0], acc, &jenc, &jasc, jbad); acc += seplen; }
                korb_join_enc_merge(c, it[k], acc, &jenc, &jasc, jbad);
                acc += VAL2STR(it[k])->len;
            }
            if (UNLIKELY(jenc == UINT32_MAX)) return korb_raise_enc_compat(c, slots + 1, jbad[0], jbad[1]);
            slots[1] = KORB_REF_GET(self);
            KorbString *const out = korb_str_alloc(c, slots + 2, (uint32_t)total);
            const KorbArray *const a2 = VAL2ARY(slots[1]);       /* re-read after the alloc */
            const korb_value *const it2 = korb_ary_ptr(a2);
            char *dst = korb_str_ptr_w(out);
            for (uint32_t k = 0; k < a2->len; k++) {
                if (k != 0 && seplen != 0) { memcpy(dst, korb_str_ptr(VAL2STR(slots[0])), seplen); dst += seplen; }
                const KorbString *const e = VAL2STR(it2[k]);
                memcpy(dst, korb_str_ptr(e), e->len); dst += e->len;
            }
            if (jenc != KORB_JOIN_ENC_NONE) KORB_STR_ENC_SET((korb_value)out, jenc);
            return RESULT_OK((korb_value)out);
        }
    }
    {   /* rb_ary_join's sizing scan calls #to_str on the first non-String element, and the join calls it again */
        const KorbArray *const ar = SELF_ARY;
        uint32_t i = 0;
        while (i < ar->len && KORB_STRING_P(korb_ary_ptr(ar)[i])) i++;
        if (i < ar->len && ((KORB_OBJECT_P(korb_ary_ptr(ar)[i]) && !KORB_ARRAY_P(korb_ary_ptr(ar)[i])) ||
                           (UNLIKELY(c->vm->imm_to_str_defined) && !AROH_IS_GC_OBJECT(korb_ary_ptr(ar)[i]) && korb_imm_class_has_conv(c, korb_ary_ptr(ar)[i], true)))) {
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            slots[1] = korb_ary_ptr(ar)[i];
            if (korb_responds_to_coerce(c, slots + 2, slots[1], to_str))
                CHECK(korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL));
        }
    }
    struct korb_bb bb; korb_bb_init(&bb);
    slots[1] = KORB_REF_GET(self);                                 /* root the array across element #to_s GC */
    bool first = true;
    /* slots[0] = separator (String|nil), slots[1] = self; join drives from slots+2.
     * The buffer is C memory, unaffected by GC during #to_s dispatch. */
    uint32_t jenc = KORB_JOIN_ENC_NONE, jbad[2] = {0, 0};
    bool jasc = true;
    /* the separator participates, but only after the first element has seeded
       the encoding — it is appended between elements, never in front */
    RESULT jr = korb_join_rec(c, slots + 2, &bb, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[0]), &first, &jenc, &jasc, jbad);
    if (UNLIKELY(jr.state != KORB_NORMAL)) { korb_bb_free(&bb); return jr; }
    if (UNLIKELY(jenc == UINT32_MAX)) { korb_bb_free(&bb); return korb_raise_enc_compat(c, slots + 2, jbad[0], jbad[1]); }
    RESULT r = korb_str_new(c, slots + 2, bb.p, bb.len);
    korb_bb_free(&bb);
    /* no String piece seeded it: the result is CRuby's US-ASCII start ([1, 2].join, [[]].join) */
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, jenc != KORB_JOIN_ENC_NONE ? jenc : KORB_ENC_USASCII);
    return r;
}

/* How many permutations (n! / (n-k)!) or combinations (C(n, k)) a blockless call would yield, without making
 * them: (1..42).to_a.permutation(30).size is a 43-digit Integer.  0 when k is outside 0..n. */
static RESULT korb_ary_npk(CTX *c, korb_value *slots, const korb_sword_t n, korb_sword_t k, const bool comb) {
    if (k < 0 || k > n) return RESULT_OK(LONG2FIX(0));
    if (comb && k > n - k) k = n - k;
    korb_mp_t z; korb_mp_init_set_ui(z, 1);
    for (korb_sword_t i = 0; i < k; i++) {
        korb_mp_mul_ui(z, z, (unsigned long)(n - i));
        if (comb) korb_mp_fdiv_q_ui(z, z, (unsigned long)(i + 1));   /* exact: i+1 consecutive factors */
    }
    RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}
/* A blockless permutation / combination / repeated_*: prelude's Array#__comb_enum makes
 * to_enum(meth, *args) { __comb_size(meth, *args) }, so #size counts the array as it is when asked (CRuby). */
static RESULT korb_ary_comb_enum(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const char *meth) {
    const uint32_t n = KORB_SLICE_LEN(a);
    slots[0] = KORB_REF_GET(self);
    slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
    for (uint32_t i = 0; i < n; i++) slots[2 + i] = KORB_SLICE_GET(a, i);
    return korb_send_impl(c, slots + 2 + n, korb_intern_lit(c->vm, "__comb_enum", 11), 0, 1 + n, NULL, NULL, NULL);
}
/* Array#__comb_size(meth [, k]) → the count meth(k) would yield now */
static RESULT korb_m_ary_comb_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_sword_t n = (korb_sword_t)SELF_ARY->len;
    const char *const meth = KORB_SLICE_LEN(a) >= 1 && SYMBOL_P(KORB_SLICE_GET(a, 0)) ? korb_sym_name(c->vm, SYM2ID(KORB_SLICE_GET(a, 0))) : "";
    korb_sword_t k = n;
    if (KORB_SLICE_LEN(a) >= 2) {   /* #size does NUM2LONG(args[0]): nil is a TypeError, unlike running it */
        CHECK(korb_ary_count_arg(c, slots, KORB_SLICE_GET(a, 1), &k));
    }
    if (strcmp(meth, "permutation") == 0) return korb_ary_npk(c, slots, n, k, false);
    if (meth[0] == 'c' && strcmp(meth, "combination") == 0) return korb_ary_npk(c, slots, n, k, true);
    if (k < 0) return RESULT_OK(LONG2FIX(0));
    if (strcmp(meth, "repeated_permutation") == 0) {   /* n ** k */
        const korb_value kv = UNWRAP(korb_intptr_to_val(c, slots, k));   /* korb_int_pow raises "exponent is too large" like CRuby */
        return korb_int_pow(c, slots, LONG2FIX(n), kv, 0);
    }
    if (k == 0) return RESULT_OK(LONG2FIX(1));                  /* repeated_combination: C(n+k-1, k) */
    return n == 0 ? RESULT_OK(LONG2FIX(0)) : korb_ary_npk(c, slots, n + k - 1, k, true);
}
/* combination / permutation / repeated_* with a block: one tuple at a time over a snapshot (CRuby
 * yields from a hidden copy too), so `(0..100).to_a.combination(50) { break }` never builds them all.
 * kind: 0 combination, 1 permutation, 2 repeated_combination, 3 repeated_permutation.  Index order = CRuby's. */
static RESULT korb_ary_tuples_stream(CTX *c, korb_value *slots, korb_ref self, korb_sword_t want, int kind,
                                     NODE *block, korb_value *def_env, korb_value *cself) {
    const uint32_t n = VAL2ARY(KORB_REF_GET(self))->len;
    if (want < 0 || ((kind == 0 || kind == 1) && (uint64_t)want > n) || (kind >= 2 && n == 0 && want > 0))
        return RESULT_OK(KORB_REF_GET(self));
    const uint32_t k = (uint32_t)want;
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, n));             /* snapshot */
    for (uint32_t i = 0; i < n && i < VAL2ARY(KORB_REF_GET(self))->len; i++)
        CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
    uint32_t *const idx = malloc(sizeof(uint32_t) * (k ? k : 1));
    bool *const used = calloc(n ? n : 1, sizeof(bool));
    if (!idx || !used) { fprintf(stderr, "koruby: oom (combinatorics)\n"); abort(); }
    for (uint32_t i = 0; i < k; i++) { idx[i] = (kind == 0 || kind == 1) ? i : 0; if (kind == 1) used[i] = true; }
    RESULT r = RESULT_OK(KORB_REF_GET(self));
    for (;;) {
        slots[1] = UNWRAP(korb_ary_new(c, slots + 2, k));
        for (uint32_t i = 0; i < k; i++)
            if ((r = korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), korb_ary_ptr(VAL2ARY(slots[0]))[idx[i]])).state != KORB_NORMAL) goto done;
        r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) goto done;
        /* advance to the next index tuple */
        int64_t i = (int64_t)k - 1;
        if (kind == 0) {
            while (i >= 0 && idx[i] == n - k + (uint32_t)i) i--;
            if (i < 0) break;
            idx[i]++;
            for (uint32_t j = (uint32_t)i + 1; j < k; j++) idx[j] = idx[j - 1] + 1;
        } else if (kind == 1) {
            for (; i >= 0; i--) {
                used[idx[i]] = false;
                uint32_t j = idx[i] + 1;
                while (j < n && used[j]) j++;
                if (j < n) { idx[i] = j; used[j] = true; break; }
            }
            if (i < 0) break;
            for (uint32_t p = (uint32_t)i + 1, j = 0; p < k; p++) { while (used[j]) j++; idx[p] = j; used[j] = true; }
        } else if (kind == 2) {
            while (i >= 0 && idx[i] == n - 1) i--;
            if (i < 0) break;
            idx[i]++;
            for (uint32_t j = (uint32_t)i + 1; j < k; j++) idx[j] = idx[i];
        } else {
            while (i >= 0 && idx[i] == n - 1) { idx[i] = 0; i--; }
            if (i < 0) break;
            idx[i]++;
        }
    }
    r = RESULT_OK(KORB_REF_GET(self));
done:
    free(idx); free(used);
    return r;
}
static RESULT korb_m_ary_permutation(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    uint32_t len = SELF_ARY->len;
    korb_sword_t want = len;
    if (block == NULL) return korb_ary_comb_enum(c, slots, self, a, "permutation");   /* CRuby checks the count lazily */
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
        CHECK(korb_ary_count_arg(c, slots, KORB_SLICE_GET(a, 0), &want)); len = SELF_ARY->len;
    }
    return korb_ary_tuples_stream(c, slots, self, want, 1, block, def_env, cself);
}
static RESULT korb_m_ary_combination(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_sword_t want = 0;
    if (KORB_SLICE_LEN(a) >= 1) {                         /* nil is a TypeError here (CRuby) */
        CHECK(korb_ary_count_arg(c, slots, KORB_SLICE_GET(a, 0), &want));
    }
    if (block == NULL) return korb_ary_comb_enum(c, slots, self, a, "combination");
    return korb_ary_tuples_stream(c, slots, self, want, 0, block, def_env, cself);
}
static RESULT korb_m_ary_repeated(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool perm) {
    korb_sword_t want = 0;
    if (block == NULL && perm) return korb_ary_comb_enum(c, slots, self, a, "repeated_permutation");   /* CRuby checks the count lazily; repeated_combination eagerly */
    if (KORB_SLICE_LEN(a) >= 1) {                         /* nil is a TypeError (CRuby) */
        CHECK(korb_ary_count_arg(c, slots, KORB_SLICE_GET(a, 0), &want));
    }
    if (block == NULL) return korb_ary_comb_enum(c, slots, self, a, "repeated_combination");
    return korb_ary_tuples_stream(c, slots, self, want, perm ? 3 : 2, block, def_env, cself);
}
static RESULT korb_m_ary_repeated_combination(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_ary_repeated(c, slots, self, a, block, def_env, cself, false); }
static RESULT korb_m_ary_repeated_permutation(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_ary_repeated(c, slots, self, a, block, def_env, cself, true); }
/* Array#to_h — elements (or block results) must be 2-element arrays → Hash. */
static RESULT korb_m_ary_to_h(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(korb_blk_lambda_p(block, def_env, cself))) return korb_range_via_enum(c, slots, self, "to_h", a, block, def_env, cself);   /* rb_yield_force_blockarg */
    slots[0] = UNWRAP(korb_hash_new(c, slots, SELF_ARY->len));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[1] = korb_ary_ptr(ary)[i];                        /* element / pair */
        if (block != NULL) {
            RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[1] = r.value;
        }
        if (UNLIKELY(!KORB_ARRAY_P(slots[1]))) {               /* rb_check_array_type: #to_ary answering a non-Array is its own TypeError, nil is "wrong element type" */
            korb_value ev = slots[1];
            const RESULT ar = korb_coerce_to_ary_x(c, slots + 2, &ev, true);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
            if (ar.value == KORB_FALSE)
                return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "wrong element type %s at %u (expected array)", korb_class_name_of(c, slots[1]), i);
            slots[1] = ev;
        }
        if (UNLIKELY(VAL2ARY(slots[1])->len != 2))
            return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "wrong array length at %u (expected 2, was %u)", i, VAL2ARY(slots[1])->len);
        slots[2] = korb_ary_ptr(VAL2ARY(slots[1]))[0];          /* key */
        korb_value val = korb_ary_ptr(VAL2ARY(slots[1]))[1];
        CHECK(korb_hash_set(c, slots + 3, dst, KORB_REF_AT(&slots[2]), val));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_enum_desc_args(CTX *c, korb_value *slots, korb_value recv, const char *meth, korb_slice args);
/* Array#cycle([n]) — yield elements n times (forever if n omitted); → nil. */
static RESULT korb_m_ary_cycle(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    const bool bounded = KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL;
    korb_sword_t n = 0;
    korb_value nv = KORB_NIL;
    if (bounded) {
        nv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(block != NULL && !korb_to_index(nv, &n))) {   /* coerce count via #to_int (without a block the enumerator takes any count: RETURN_SIZED_ENUMERATOR first) */
            RESULT cr = korb_coerce_to_int(c, slots, &nv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(nv, &n)) {
                if (KORB_BIGNUM_P(nv) && korb_big_over_long(nv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
                return korb_raise_no_int(c, slots, nv);
            }
        }
    }
    if (block == NULL) {
        if (bounded) {                                  /* finite → a sized enumerator that cycles when run (never n copies up front) */
            slots[0] = KORB_REF_GET(self); slots[1] = nv;   /* the Integer itself: a count past a Fixnum stays exact */
            return korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "__cycle_nb", 10), 0, 1, NULL, NULL, NULL);
        }
        {   /* unbounded → infinite lazy enum; #size is Infinity unless self is empty */
            RESULT lr = korb_lazy_new(c, slots, KORB_REF_GET(self), 2);
            if (lr.state == KORB_NORMAL && VAL2ARY(KORB_REF_GET(self))->len > 0) {
                VAL2ENUM(lr.value)->size_inf = 1;
            } else if (lr.state == KORB_NORMAL) {
                VAL2ENUM(lr.value)->size = LONG2FIX(0);
            }
            if (UNLIKELY(lr.state != KORB_NORMAL)) return lr;
            slots[0] = lr.value;
            slots[1] = UNWRAP(korb_enum_desc_args(c, slots + 1, KORB_REF_GET(self), "cycle", a));   /* "#<Enumerator: [1, 2]:cycle>", cycle(nil) when nil was passed */
            ARO_STORE(c, VAL2ENUM(slots[0]), (korb_value *)(uintptr_t)&VAL2ENUM(slots[0])->desc, slots[1]);
            return RESULT_OK(slots[0]);
        }
    }
    if (bounded && n <= 0) return RESULT_OK(KORB_NIL);
    if (SELF_ARY->len == 0) return RESULT_OK(KORB_NIL);
    for (korb_sword_t pass = 0; !bounded || pass < n; pass++) {
        if (VAL2ARY(KORB_REF_GET(self))->len == 0) break;   /* emptied by the block (CRuby stops) */
        for (uint32_t i = 0; ; i++) {
            const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
            if (i >= ary->len) break;
            korb_value e = korb_ary_ptr(ary)[i];
            RESULT r = korb_block_yield(c, slots, block, def_env, &e, 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        }
    }
    return RESULT_OK(KORB_NIL);
}

static RESULT korb_m_ary_compact(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    uint32_t n = SELF_ARY->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n)));
    for (uint32_t i = 0; i < n; i++) {
        korb_value e = korb_ary_ptr(SELF_ARY)[i];
        if (e != KORB_NIL) CHECK(korb_ary_push_val(c, slots + 1, dst, e));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_ary_compact_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    (void)slots;(void)a;
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
    uint32_t w = 0; bool changed = false;
    for (uint32_t r = 0; r < ary->len; r++) {
        if (it_d[r] == KORB_NIL) { changed = true; continue; }
        if (w != r) ARO_STORE(c, it, &it_d[w], it_d[r]);
        w++;
    }
    for (uint32_t r = w; r < ary->len; r++) ARO_STORE(c, it, &it_d[r], KORB_NIL);
    ary->len = w;
    return RESULT_OK(changed ? KORB_REF_GET(self) : KORB_NIL);
}
static RESULT korb_m_ary_each_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) {                                  /* → Enumerator of indices */
        const uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
        slots[0] = UNWRAP(korb_ary_new(c, slots, len));
        korb_ref idx = KORB_REF_AT(&slots[0]);
        for (uint32_t i = 0; i < len; i++) CHECK(korb_ary_push_val(c, slots + 1, idx, LONG2FIX(i)));
        slots[1] = UNWRAP(korb_enum_desc(c, slots + 1, KORB_REF_GET(self), "each_index"));
        const RESULT er = korb_enum_new(c, slots + 2, KORB_REF_GET(idx), slots[1]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));
    }
    for (uint32_t i = 0; ; i++) {
        if (i >= VAL2ARY(KORB_REF_GET(self))->len) break;
        korb_value iv = LONG2FIX(i);
        RESULT r = korb_block_yield(c, slots, block, def_env, &iv, 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_ary_uniq(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
static bool korb_has_user_hash(CTX *c, korb_value v);   /* fwd (hash.c) */
/* The C hash of an Array whose leaves are immediates / String / Float / Bignum; false: some element's #hash must be asked */
static bool korb_ary_plain_hash(CTX *const c, const korb_value v, const int depth, uint64_t *const restrict out) {
    if (depth > 3) return false;                          /* deep (or holding itself): #hash has the cycle guard */
    if (UNLIKELY(!KORB_PLAIN_BUILTIN(v)) && !korb_ary_sub_plain_key_p(c, v)) return false;
    const KorbArray *const a = VAL2ARY(v);
    const korb_value *const p = korb_ary_ptr(a);
    const uint32_t len = a->len;
    uint64_t h = 0x345678ULL ^ ((uint64_t)len * 0x9e3779b97f4a7c15ULL);
    for (uint32_t i = 0; i < len; i++) {
        const korb_value e = p[i];
        uint64_t eh;
        if (AROH_IS_GC_OBJECT(e) && !KORB_STRING_P(e) && !KORB_FLOAT_P(e) && !KORB_BIGNUM_P(e)) {
            if (!KORB_ARRAY_P(e) || !korb_ary_plain_hash(c, e, depth + 1, &eh)) return false;
        }
        else eh = korb_value_hash(e);
        h ^= eh; h *= 1099511628211ULL;
    }
    *out = h | 1u;
    return true;
}
/* The C hash of an element no Ruby #hash has a say in; false: korb_elem_hash_vis */
static inline bool korb_elem_hash_plain(CTX *const c, const korb_value v, uint64_t *const restrict out) {
    if (UNLIKELY(KORB_ARRAY_P(v))) return !korb_key_hash_redef_p(c->vm, v) && korb_ary_plain_hash(c, v, 0, out);
    if (AROH_IS_GC_OBJECT(v) && !KORB_STRING_P(v) && !KORB_FLOAT_P(v) && !KORB_BIGNUM_P(v)) return false;
    *out = korb_value_hash(v);
    return true;
}
/* korb_has_user_hash of a plain object, its class's recorded answer read here (one test per element) */
static inline bool korb_elem_user_hash(CTX *const c, const korb_value v) {
    if (LIKELY(KORB_OBJECT_P(v)) && LIKELY(VAL2OBJ(v)->klass != KORB_NIL)) {
        const KorbClass *const k = VAL2CLASS(VAL2OBJ(v)->klass);
        if (LIKELY(k->hash_user_serial == (uint32_t)c->vm->method_serial + 1u)) return k->hash_user;
    }
    return korb_has_user_hash(c, v);
}
/* The number #hash answers (rb_any_hash): what an object's own #hash shares with 1.hash or [1].hash */
static inline __attribute__((always_inline)) RESULT korb_elem_hash_vis(CTX *c, korb_value *slots, const korb_value v, uint64_t *out) {
    slots[0] = v;
    RESULT r = korb_elem_user_hash(c, v) ? korb_send_impl(c, slots + 1, c->vm->mid_hash, 0, 0, NULL, NULL, NULL)
                                         : korb_m_obj_hash(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(NULL, 0));
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(!FIXNUM_P(r.value) && !KORB_BIGNUM_P(r.value))) {   /* rb_to_int (a Float truncates, a String / nil is a TypeError) */
        r = korb_hash_result_int(c, slots + 1, r.value);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    if (FIXNUM_P(r.value)) *out = (uint64_t)FIX2LONG(r.value);
    else {                                                /* the low word, cut to a Fixnum */
        const uint64_t lo = (uint64_t)korb_mp_get_ui(VAL2BIG(r.value)->z), top = (uint64_t)3 << 62;
        *out = korb_mp_sgn(VAL2BIG(r.value)->z) < 0 ? (0 - lo) | top : lo & ~top;
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_uniq_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd */
static RESULT korb_m_ary_uniq_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const uint32_t before = SELF_ARY->len;
    const RESULT ur = block ? korb_m_ary_uniq_b(c, slots, self, a, block, def_env, cself)
                            : korb_m_ary_uniq(c, slots, self, a);   /* CTX-aware (dispatches eql? for user objects) */
    if (UNLIKELY(ur.state != KORB_NORMAL)) return ur;
    slots[0] = ur.value;                                    /* the deduped array (rooted) */
    KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));    /* frozen by the block / #hash / #eql? (CRuby) */
    const uint32_t after = VAL2ARY(slots[0])->len;
    if (after == SELF_ARY->len) return RESULT_OK(KORB_NIL);   /* no dups removed; against the length the block left (CRuby) */
    if (UNLIKELY(before != SELF_ARY->len)) return korb_m_ary_replace(c, slots + 1, self, KORB_SLICE_MAKE(slots, 1));   /* Ruby resized it: the room may not do */
    KorbArray *const ary = SELF_ARY;                        /* re-read after uniq's allocs */
    const KorbArray *const u = VAL2ARY(slots[0]);
    for (uint32_t i = 0; i < after; i++) ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[i], korb_ary_ptr(u)[i]);
    ary->len = after;
    return RESULT_OK(KORB_REF_GET(self));
}
/* uniq's seen-set: dst positions + 1 by hash, open addressing (a scan of every kept element made uniq quadratic) */
static uint32_t korb_uniq_tab_mask(const uint32_t n) { uint32_t m = 16; while (m < 2u * n) m <<= 1; return m - 1; }
static void korb_uniq_tab_put(uint32_t *restrict tab, const uint32_t mask, const uint64_t he, const uint32_t j) {
    uint32_t s = (uint32_t)(he ^ (he >> 29)) & mask;
    while (tab[s]) s = (s + 1) & mask;
    tab[s] = j + 1;
}
static __attribute__((noinline)) RESULT korb_ary_uniq_vis(CTX *c, korb_value *slots, korb_ref self);   /* below */
static RESULT korb_m_ary_uniq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t n0 = SELF_ARY->len;
    if (UNLIKELY(n0 <= 1)) {                              /* CRuby dups 0 / 1 elements without asking #hash */
        korb_ref d1 = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n0)));
        if (n0) CHECK(korb_ary_push_val(c, slots + 1, d1, korb_ary_ptr(SELF_ARY)[0]));
        return RESULT_OK(KORB_REF_GET(d1));
    }
    uint64_t *const hashes = n0 ? (uint64_t *)malloc((size_t)n0 * sizeof(uint64_t)) : NULL;   /* stored elems' hashes (parallel to dst) */
    if (n0 && UNLIKELY(!hashes)) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "out of memory");
    const uint32_t tmask = korb_uniq_tab_mask(n0);
    uint32_t *const tab = (uint32_t *)calloc((size_t)tmask + 1, sizeof(uint32_t));
    if (UNLIKELY(!tab)) { free(hashes); return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "out of memory"); }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n0)));
    const uint32_t eqm = korb_intern_lit(c->vm, "eql?", 4);
    RESULT ret = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; i < n0; i++) {                   /* bound to the snapshot (hashes[] size); a mutating #eql? can't overflow */
        if (i >= VAL2ARY(KORB_REF_GET(self))->len) break;   /* array shrank during iteration */
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* e, rooted across hash/eql? dispatch + push */
        uint64_t he;
        if (UNLIKELY(!korb_elem_hash_plain(c, slots[0], &he))) {   /* start over: the elements so far had no #hash to ask */
            free(hashes); free(tab);
            return korb_ary_uniq_vis(c, slots, self);
        }
        const KorbArray *d = VAL2ARY(KORB_REF_GET(dst));
        bool seen = false;
        for (uint32_t s = (uint32_t)(he ^ (he >> 29)) & tmask; tab[s]; s = (s + 1) & tmask) {
            const uint32_t j = tab[s] - 1;
            if (hashes[j] != he) continue;               /* hash mismatch → never call #eql? */
            const korb_value existing = korb_ary_ptr(d)[j];
            if (existing == slots[0]) { seen = true; break; }   /* identity short-circuit (CRuby rb_any_cmp), even when #eql? is non-reflexive */
            if (korb_eq_needs_send(existing) || korb_eq_needs_send(slots[0]) || korb_key_hash_redef_p(c->vm, slots[0])) {   /* same hash → e.eql?(existing) */
                slots[1] = slots[0]; slots[2] = slots[0]; slots[3] = existing;
                const RESULT r = korb_send_impl(c, slots + 4, eqm, 0, 1, NULL, NULL, NULL);
                if (UNLIKELY(r.state != KORB_NORMAL)) { ret = r; goto done; }
                if (KORB_TRUTHY(r.value)) { seen = true; break; }
                d = VAL2ARY(KORB_REF_GET(dst));         /* re-read after dispatch GC */
            } else if (korb_value_eql(existing, slots[0])) { seen = true; break; }
        }
        if (!seen) {
            const uint32_t idx = VAL2ARY(KORB_REF_GET(dst))->len;
            RESULT pr = korb_ary_push_val(c, slots + 1, dst, slots[0]);
            if (UNLIKELY(pr.state != KORB_NORMAL)) { ret = pr; goto done; }
            hashes[idx] = he;
            korb_uniq_tab_put(tab, tmask, he, idx);
        }
    }
    ret = RESULT_OK(KORB_REF_GET(dst));
done:
    free(hashes);
    free(tab);
    return ret;
}
/* ---- CRuby's Array set operations (rb_ary_diff / and / or / intersect_p): up to KORB_ARY_SMALL elements a linear
 * #eql? scan with no #hash, above that a hash set (ary_to_set: one #hash an element, #eql? on equal hashes). */
#define KORB_ARY_SMALL 16
/* rb_eql(a, b): identity, then a.eql?(b); uses slots[0..] */
static RESULT korb_eql_p(CTX *c, korb_value *slots, const korb_value a, const korb_value b, bool *out) {
    if (a == b) { *out = true; return RESULT_OK(KORB_NIL); }
    if (!korb_eq_needs_send(a) && !korb_eq_needs_send(b)) { *out = korb_value_eql(a, b); return RESULT_OK(KORB_NIL); }
    slots[0] = a; slots[1] = b;
    const RESULT r = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "eql?", 4), 0, 1, NULL, NULL, NULL);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    *out = KORB_TRUTHY(r.value);
    return RESULT_OK(KORB_NIL);
}
/* rb_ary_includes_by_eql: item.eql?(e) for each e of the rooted array, in order */
static RESULT korb_ary_includes_eql(CTX *c, korb_value *slots, korb_ref ary, const korb_value item, bool *out) {
    *out = false;
    slots[0] = item;
    for (uint32_t j = 0; j < VAL2ARY(KORB_REF_GET(ary))->len; j++) {
        CHECK(korb_eql_p(c, slots + 1, slots[0], korb_ary_ptr(VAL2ARY(KORB_REF_GET(ary)))[j], out));
        if (*out) break;
    }
    return RESULT_OK(KORB_NIL);
}
/* A transient hash set over one rooted Array: the entries are indexes into it, so a moving GC during a #hash / #eql?
 * leaves them valid.  ix[j]: index + 1, 0 = empty, UINT32_MAX = taken out (Array#&). */
struct korb_hset { uint64_t *hs; uint32_t *ix; uint32_t mask, cap_left; bool vis; };   /* vis: hs[] are what #hash answers, else the C hash */
static void korb_hset_init(struct korb_hset *const s, const uint32_t n) {
    uint32_t cap = 8;
    while (cap < 2 * n + 2) cap <<= 1;
    s->hs = malloc(sizeof(uint64_t) * cap); s->ix = calloc(cap, sizeof(uint32_t));
    if (!s->hs || !s->ix) abort();
    s->mask = cap - 1; s->cap_left = cap / 2; s->vis = false;
}
static void korb_hset_free(struct korb_hset *const s) { free(s->hs); free(s->ix); s->hs = NULL; s->ix = NULL; }
/* the entry e (hash eh) is eql? to — e.eql?(member), as st's rb_any_cmp — else the empty slot for it; uses slots[0..] */
static inline __attribute__((always_inline)) RESULT korb_hset_probe(CTX *c, korb_value *slots, const struct korb_hset *const s, korb_ref src, const korb_value e,
                              const uint64_t eh, uint32_t *slot, bool *found) {
    slots[0] = e;
    *found = false;
    for (uint32_t j = (uint32_t)eh & s->mask; ; j = (j + 1) & s->mask) {
        const uint32_t x = s->ix[j];
        if (x == 0) { *slot = j; return RESULT_OK(KORB_NIL); }
        if (x == UINT32_MAX || s->hs[j] != eh || x - 1 >= VAL2ARY(KORB_REF_GET(src))->len) continue;
        CHECK(korb_eql_p(c, slots + 1, slots[0], korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[x - 1], found));
        if (*found) { *slot = j; return RESULT_OK(KORB_NIL); }
    }
}
/* room for twice as many (a #hash / #eql? / block grew the array being added); entries go in by index, so that the
 * earlier of two with one hash is still met first */
static __attribute__((noinline, cold)) void korb_hset_grow(struct korb_hset *const s) {
    struct korb_hset t;
    korb_hset_init(&t, s->mask + 1);
    uint32_t top = 0;
    for (uint32_t i = 0; i <= s->mask; i++) if (s->ix[i] != UINT32_MAX && s->ix[i] > top) top = s->ix[i];
    uint32_t *const at = calloc((size_t)top + 1, sizeof(uint32_t));   /* at[x]: 1 + the slot of the entry x */
    if (!at) abort();
    for (uint32_t i = 0; i <= s->mask; i++) if (s->ix[i] != 0 && s->ix[i] != UINT32_MAX) at[s->ix[i]] = i + 1;
    for (uint32_t x = 1; x <= top; x++) {
        if (at[x] == 0) continue;
        const uint64_t h = s->hs[at[x] - 1];
        uint32_t j = (uint32_t)h & t.mask;
        while (t.ix[j]) j = (j + 1) & t.mask;
        t.hs[j] = h; t.ix[j] = x; t.cap_left--;
    }
    free(at);
    t.vis = s->vis;
    korb_hset_free(s);
    *s = t;
}
/* The first element whose #hash is asked: the entries so far (whose #hash runs no Ruby) are hashed again as #hash answers.
 * src becomes a copy, as Ruby may change the array from now on and the set keeps its members. */
static RESULT korb_hset_to_vis(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src) {
    const uint32_t n = VAL2ARY(KORB_REF_GET(src))->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n));
    for (uint32_t i = 0; i < n; i++) CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i]));
    KORB_REF_SET(src, slots[0]);
    for (uint32_t i = 0; i <= s->mask; i++) {
        if (s->ix[i] == 0 || s->ix[i] == UINT32_MAX) continue;
        CHECK(korb_elem_hash_vis(c, slots, korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[s->ix[i] - 1], &s->hs[i]));
    }
    s->vis = true;
    korb_hset_grow(s);                                    /* put each at its new hash */
    return RESULT_OK(KORB_NIL);
}
/* korb_hset_find once an element's #hash has been asked (src: the set's own array) */
static inline __attribute__((always_inline)) RESULT korb_hset_find_vis_i(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src,
                                                                         const korb_value e, uint64_t *eh, uint32_t *slot, bool *found) {
    slots[0] = e;
    if (!s->vis) CHECK(korb_hset_to_vis(c, slots + 1, s, src));
    CHECK(korb_elem_hash_vis(c, slots + 1, slots[0], eh));
    *found = false;
    for (uint32_t j = (uint32_t)*eh & s->mask; ; j = (j + 1) & s->mask) {
        const uint32_t x = s->ix[j];
        *slot = j;
        if (x == 0) return RESULT_OK(KORB_NIL);
        if (x == UINT32_MAX || s->hs[j] != *eh) continue;
        const korb_value m = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[x - 1];
        if (m == slots[0]) *found = true;
        else if (!korb_eq_needs_send(m) && !korb_eq_needs_send(slots[0]) && !korb_key_hash_redef_p(c->vm, slots[0])) *found = korb_value_eql(slots[0], m);
        else {
            slots[1] = slots[0]; slots[2] = m;
            const RESULT r = korb_send_impl(c, slots + 3, c->vm->mid_eql, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            *found = KORB_TRUTHY(r.value);
        }
        if (*found) return RESULT_OK(KORB_NIL);
    }
}
static __attribute__((noinline)) RESULT korb_hset_find_vis(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src,
                                                                const korb_value e, uint64_t *eh, uint32_t *slot, bool *found) {
    return korb_hset_find_vis_i(c, slots, s, src, e, eh, slot, found);
}
/* e's entry (hash computed here) or where it goes; may replace src's array with a copy; uses slots[0..] */
static inline __attribute__((always_inline)) RESULT korb_hset_find(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src, const korb_value e,
                             uint64_t *eh, uint32_t *slot, bool *found) {
    if (UNLIKELY(s->vis || !korb_elem_hash_plain(c, e, eh))) return korb_hset_find_vis(c, slots, s, src, e, eh, slot, found);
    return korb_hset_probe(c, slots, s, src, e, *eh, slot, found);
}
/* korb_hset_of an array with elements whose #hash is asked: src becomes the set's own array */
static __attribute__((noinline)) RESULT korb_hset_of_vis(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src);
/* a set of the rooted array's elements, the first of eql? ones kept (ary_to_set); freed on error */
static RESULT korb_hset_of(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src) {
    const uint32_t n = VAL2ARY(KORB_REF_GET(src))->len;
    korb_hset_init(s, n);
    for (uint32_t i = 0; i < n; i++) {
        const korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i];
        uint64_t h; uint32_t j; bool f;
        if (UNLIKELY(!korb_elem_hash_plain(c, e, &h))) return korb_hset_of_vis(c, slots, s, src);
        const RESULT r = korb_hset_probe(c, slots, s, src, e, h, &j, &f);
        if (UNLIKELY(r.state != KORB_NORMAL)) { korb_hset_free(s); return r; }
        if (!f) { s->hs[j] = h; s->ix[j] = i + 1; s->cap_left--; }
    }
    return RESULT_OK(KORB_NIL);
}
/* korb_ary_union_into from src[i] on, once an element's #hash is asked */
static __attribute__((noinline)) RESULT korb_ary_union_vis(CTX *c, korb_value *slots, korb_ref dst, struct korb_hset *const s, korb_ref src, uint32_t i) {
    for (; i < VAL2ARY(KORB_REF_GET(src))->len; i++) {
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i];
        if (UNLIKELY(s->cap_left == 0)) korb_hset_grow(s);
        uint64_t h; uint32_t j; bool f;
        CHECK(korb_hset_find_vis_i(c, slots + 1, s, dst, slots[0], &h, &j, &f));
        if (f) continue;
        CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        s->hs[j] = h; s->ix[j] = VAL2ARY(KORB_REF_GET(dst))->len; s->cap_left--;
    }
    return RESULT_OK(KORB_NIL);
}
/* rb_ary_union / rb_ary_union_set: each element of the rooted src not yet in dst is pushed (s: dst's set, or NULL to scan) */
static RESULT korb_ary_union_into(CTX *c, korb_value *slots, korb_ref dst, struct korb_hset *const s, korb_ref src) {
    if (s != NULL && s->vis) return korb_ary_union_vis(c, slots, dst, s, src, 0);
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(src))->len; i++) {
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i];
        if (s == NULL) {
            bool has; CHECK(korb_ary_includes_eql(c, slots + 1, dst, slots[0], &has));
            if (!has) CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
            continue;
        }
        uint64_t h; uint32_t j; bool f;
        if (UNLIKELY(!korb_elem_hash_plain(c, slots[0], &h))) return korb_ary_union_vis(c, slots, dst, s, src, i);
        if (UNLIKELY(s->cap_left == 0)) korb_hset_grow(s);
        CHECK(korb_hset_probe(c, slots + 1, s, dst, slots[0], h, &j, &f));
        if (f) continue;
        CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        s->hs[j] = h; s->ix[j] = VAL2ARY(KORB_REF_GET(dst))->len; s->cap_left--;
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_ary_uniq_vis(CTX *c, korb_value *slots, korb_ref self) {
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    struct korb_hset s;
    korb_hset_init(&s, SELF_ARY->len);
    s.vis = true;
    const RESULT r = korb_ary_union_vis(c, slots, dst, &s, self, 0);
    korb_hset_free(&s);
    return UNLIKELY(r.state != KORB_NORMAL) ? r : RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_hset_of_vis(CTX *c, korb_value *slots, struct korb_hset *const s, korb_ref src) {
    korb_hset_free(s);
    korb_ref own = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    korb_hset_init(s, VAL2ARY(KORB_REF_GET(src))->len);
    s->vis = true;
    const RESULT r = korb_ary_union_vis(c, slots, own, s, src, 0);
    if (UNLIKELY(r.state != KORB_NORMAL)) { korb_hset_free(s); return r; }
    KORB_REF_SET(src, KORB_REF_GET(own));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_uniq_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd */
/* Array#uniq itself: 0 / 1 elements are dup'd without the block (rb_ary_uniq); Enumerable#uniq through to_a still yields */
static RESULT korb_m_ary_uniq_m(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (UNLIKELY(block != NULL && SELF_ARY->len <= 1)) return korb_m_ary_uniq(c, slots, self, a);
    return korb_m_ary_uniq_b(c, slots, self, a, block, def_env, cself);
}
/* Array#uniq — block form dedups by yield(x); keeps the first element per key. */
static RESULT korb_m_ary_uniq_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block == NULL) return korb_m_ary_uniq(c, slots, self, a);
    slots[0] = UNWRAP(korb_ary_new(c, slots, SELF_ARY->len));       /* result */
    korb_ref dst = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));              /* seen keys */
    korb_ref keys = KORB_REF_AT(&slots[1]);
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 3, &ys, block, def_env, cself));
    struct korb_hset hs;   /* the keys by hash (a scan of every key made it quadratic); a block that grows self past it grows the table */
    korb_hset_init(&hs, SELF_ARY->len);
    RESULT ret = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; ; i++) {
        if (i >= VAL2ARY(KORB_REF_GET(self))->len) break;
        slots[2] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* element */
        ret = korb_yseq_call(c, &ys, &slots[2], 1);
        if (UNLIKELY(ret.state != KORB_NORMAL)) goto done;
        slots[3] = ret.value;                                      /* key */
        bool seen; uint64_t h = 0; uint32_t j = 0;
        if (UNLIKELY(hs.cap_left == 0)) korb_hset_grow(&hs);
        ret = korb_hset_find(c, slots + 4, &hs, keys, slots[3], &h, &j, &seen);
        if (UNLIKELY(ret.state != KORB_NORMAL)) goto done;
        if (!seen) {
            ret = korb_ary_push_val(c, slots + 4, keys, slots[3]);
            if (UNLIKELY(ret.state != KORB_NORMAL)) goto done;
            hs.hs[j] = h; hs.ix[j] = VAL2ARY(KORB_REF_GET(keys))->len; hs.cap_left--;
            ret = korb_ary_push_val(c, slots + 4, dst, slots[2]);
            if (UNLIKELY(ret.state != KORB_NORMAL)) goto done;
        }
    }
    ret = RESULT_OK(KORB_REF_GET(dst));
done:
    korb_hset_free(&hs);
    return ret;
}

/* recursive flatten helper: append all leaves of `src` into dst */
/* depth-limited flatten: depth<0 = full, 0 = copy as-is, >0 = that many levels. */
/* guard = the arrays on the current recursion path (seeded with the top-level
 * self); a child already present means a cycle → ArgumentError, not a SEGV. */
static RESULT korb_ary_flatten_depth(CTX *c, korb_value *slots, korb_ref dst, korb_ref src, int depth, korb_ref guard) {
    uint32_t n = VAL2ARY(KORB_REF_GET(src))->len;
    for (uint32_t i = 0; i < n; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i];
        if (depth != 0 && !KORB_ARRAY_P(e) && KORB_CONV_CANDIDATE_C(c, e)) {  /* non-Array element with #to_ary → flatten its result */
            slots[0] = e;                                    /* park: the probe below runs Ruby, so `e` cannot stay a C local */
            korb_value cv = e;                                    /* rb_check_array_type: respond_to?- and method_missing-aware */
            const RESULT cr = korb_check_funcall(c, slots + 1, &cv, korb_intern_lit(c->vm, "to_ary", 6));
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            e = slots[0];                                    /* re-read the (possibly moved) element */
            if (cr.value == KORB_TRUE && cv != KORB_NIL) {   /* nil → not coercible: leave the element as a leaf */
                if (UNLIKELY(!KORB_ARRAY_P(cv)))
                    return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into Array (%s#to_ary gives %s)", korb_coerce_name(c, e), korb_coerce_name(c, e), korb_coerce_name(c, cv));
                e = cv;
            }
        }
        if (KORB_ARRAY_P(e) && depth != 0) {
            const KorbArray *const g = VAL2ARY(KORB_REF_GET(guard));
            /* only unlimited flatten can loop; a finite depth bounds it (and CRuby doesn't raise).  The path is looked at
             * when its length is a power of two: a cycle repeats, so it is caught at most twice as deep, and a deep
             * chain costs log(depth) scans instead of one a level (20k levels were 14x CRuby) */
            if (depth < 0 && (g->len & (g->len - 1)) == 0) {
                for (uint32_t j = 0; j < g->len; j++)
                    if (korb_ary_ptr(g)[j] == e) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to flatten recursive array");
            }
            slots[0] = e;
            CHECK(korb_ary_push_val(c, slots + 1, guard, e));            /* push e onto the path */
            CHECK(korb_ary_flatten_depth(c, slots + 1, dst, KORB_REF_AT(&slots[0]), depth < 0 ? depth : depth - 1, guard));
            VAL2ARY(KORB_REF_GET(guard))->len--;                        /* pop (e stays rooted in slots[0] until here) */
        } else {
            CHECK(korb_ary_push_val(c, slots, dst, e));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_flatten(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    int depth = -1;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* depth arg → #to_int, else TypeError */
        CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 0), &depth));
    }
    uint32_t n = SELF_ARY->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));                    /* guard (arrays on the path) */
    korb_ref guard = KORB_REF_AT(&slots[1]);
    CHECK(korb_ary_push_val(c, slots + 2, guard, KORB_REF_GET(self)));
    CHECK(korb_ary_flatten_depth(c, slots + 2, dst, self, depth, guard));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_flatten_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    korb_sword_t depth = -1;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) (void)korb_to_index(KORB_SLICE_GET(a, 0), &depth);
    const uint32_t len0 = VAL2ARY(KORB_REF_GET(self))->len;
    RESULT fr = korb_m_ary_flatten(c, slots, self, a);   /* flattened copy */
    if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
    slots[0] = fr.value;
    /* "changed" means the copy differs, which covers a #to_ary element as well
     * as a nested Array (a length change, or an element replaced in place) */
    bool changed = depth != 0 && VAL2ARY(slots[0])->len != len0;
    if (!changed && depth != 0) {
        const KorbArray *const src = VAL2ARY(KORB_REF_GET(self));
        const KorbArray *const cp  = VAL2ARY(slots[0]);
        for (uint32_t i = 0; i < len0 && !changed; i++)
            if (korb_ary_ptr(src)[i] != korb_ary_ptr(cp)[i]) changed = true;
    }
    korb_ref flat = KORB_REF_AT(&slots[0]);
    VAL2ARY(KORB_REF_GET(self))->len = 0;
    uint32_t fn = VAL2ARY(KORB_REF_GET(flat))->len;
    for (uint32_t i = 0; i < fn; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(flat)))[i];
        CHECK(korb_ary_push_val(c, slots + 1, self, e));
    }
    return RESULT_OK(changed ? KORB_REF_GET(self) : KORB_NIL);
}

/* concat's argument as an Array: itself, else #to_ary (a wrong-typed one raises) */
static RESULT korb_concat_arg_ary(CTX *c, korb_value *slots, const korb_value v) {
    if (LIKELY(KORB_ARRAY_P(v))) return RESULT_OK(v);
    slots[0] = v;                                        /* root */
    korb_value av = v;
    const RESULT cr = korb_coerce_to_ary(c, slots + 1, &av);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    if (cr.value != KORB_TRUE) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, av));
    return RESULT_OK(av);
}
static RESULT korb_m_ary_concat(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const uint32_t argc = KORB_SLICE_LEN(a);
    const uint32_t self_len0 = VAL2ARY(KORB_REF_GET(self))->len;   /* initial length: concat(self, self) appends the original, not the growing, self */
    slots[0] = KORB_NIL;
    if (argc > 1) {                                       /* rb_ary_concat_multi: every argument is converted before self changes */
        slots[0] = UNWRAP(korb_ary_new(c, slots + 1, argc));
        for (uint32_t k = 0; k < argc; k++) {
            const RESULT r = korb_concat_arg_ary(c, slots + 1, KORB_SLICE_GET(a, k));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), r.value));
        }
    }
    for (uint32_t k = 0; k < argc; k++) {                 /* concat(*arrays) */
        slots[1] = slots[0] != KORB_NIL ? korb_ary_ptr(VAL2ARY(slots[0]))[k] : UNWRAP(korb_concat_arg_ary(c, slots + 2, KORB_SLICE_GET(a, k)));   /* arg (rooted) */
        const uint32_t n = (slots[1] == KORB_REF_GET(self)) ? self_len0 : VAL2ARY(slots[1])->len;   /* self-arg → its original length */
        for (uint32_t i = 0; i < n; i++)
            CHECK(korb_ary_push_val(c, slots + 2, self, korb_ary_ptr(VAL2ARY(slots[1]))[i]));   /* re-read other (rooted) */
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* select (keep==true) / reject (keep==false) */
static RESULT korb_ary_filter(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *captured_self, bool keep, bool reread) {
    /* No block → an Enumerator tagged with the filter op (e->op), so a later
     * .each / .with_index block filters rather than maps. */
    if (UNLIKELY(block == NULL)) {
        slots[0] = UNWRAP(korb_enum_desc(c, slots, KORB_REF_GET(self), keep ? "select" : "reject"));
        RESULT er = korb_enum_new(c, slots + 1, KORB_REF_GET(self), slots[0]);
        if (er.state == KORB_NORMAL) VAL2ENUM(er.value)->op = keep ? 1 : 2;
        return er;
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = SELF_ARY;
        if (i >= ary->len) break;
        korb_value e = korb_ary_ptr(ary)[i];
        slots[0] = e;                                       /* root e across the yield */
        RESULT r = korb_yseq_call(c, &ys, &slots[0], 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value) == keep) {
            if (reread) {                                   /* rb_ary_select pushes rb_ary_elt(ary, i), read again after the block (nil past the end); Enumerable#find_all keeps the yielded value */
                const KorbArray *const cur = SELF_ARY;
                slots[0] = i < cur->len ? korb_ary_ptr(cur)[i] : KORB_NIL;
            }
            CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_select(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_ary_filter(c, slots, self, block, def_env, captured_self, true, true); }
static RESULT korb_m_ary_find_all(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_ary_filter(c, slots, self, block, def_env, captured_self, true, false); }
static RESULT korb_m_ary_reject(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_ary_filter(c, slots, self, block, def_env, captured_self, false, false); }

/* Enumerable#find / #detect take an optional `ifnone` callable, invoked when no
 * element matched (nil → nil). */
static RESULT korb_find_ifnone(CTX *c, korb_value *slots, korb_slice a) {
    if (KORB_SLICE_LEN(a) < 1 || KORB_SLICE_GET(a, 0) == KORB_NIL) return RESULT_OK(KORB_NIL);
    slots[0] = KORB_SLICE_GET(a, 0);
    return korb_send(c, slots + 1, korb_intern_lit(c->vm, "call", 4), 0, 0);
}
static RESULT korb_m_ary_find(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);   /* find([ifnone]) */
    /* no block → to_enum(:find, ifnone): re-driving replays the ifnone proc */
    if (UNLIKELY(block == NULL)) return korb_ary_to_enum_unsized(c, slots, self, "find", a);
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = SELF_ARY;
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];
        RESULT r = korb_yseq_call(c, &ys, &slots[0], 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) return RESULT_OK(slots[0]);
    }
    return korb_find_ifnone(c, slots, a);   /* find(ifnone): nothing matched → ifnone.call */
}

static RESULT korb_m_ary_rfind(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);   /* rfind([ifnone]) */
    if (UNLIKELY(block == NULL)) return korb_ary_to_enum_unsized(c, slots, self, "rfind", a);
    for (int64_t i = (int64_t)VAL2ARY(KORB_REF_GET(self))->len - 1; i >= 0; i--) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if ((uint64_t)i >= ary->len) continue;
        slots[0] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) return RESULT_OK(slots[0]);
    }
    return korb_find_ifnone(c, slots, a);   /* rfind(ifnone) — same contract as #find */
}
/* `offset:` of Array#index / #rindex / #find_index (offset_option): drops the keyword Hash from *a.
 * *has = whether it was given; *off = its #to_int value. */
static __attribute__((noinline, cold)) RESULT
korb_ary_offset_kw(CTX *c, korb_value *slots, korb_slice *const a, bool *const has, korb_sword_t *const off) {
    const korb_value h = KORB_SLICE_GET(*a, KORB_SLICE_LEN(*a) - 1);
    a->cnt--;
    *has = false;
    const KorbHash *const hh = VAL2HASH(h);
    const uint32_t oid = korb_intern_lit(c->vm, "offset", 6);
    for (uint32_t i = 0; i < hh->len; i++) {
        const korb_value k = korb_hash_pairs(hh)[2 * i];
        if (!SYMBOL_P(k) || SYM2ID(k) != oid) {
            if (SYMBOL_P(k)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword");
        }
    }
    const int32_t hx = korb_hash_find(VAL2HASH(h), ID2SYM(oid));
    if (hx < 0) return RESULT_OK(KORB_NIL);
    korb_value v = korb_hash_pairs(VAL2HASH(h))[2 * hx + 1];
    if (!korb_to_index(v, off)) {
        const char *const tn = korb_coerce_name(c, v);   /* before #to_int can move it */
        CHECK(korb_coerce_to_int_pub(c, slots, &v));
        if (!korb_to_index(v, off)) return KORB_BIGNUM_P(v) ? korb_raise_no_int(c, slots, v)   /* #to_int gave a Bignum: RangeError */
                                                           : korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", tn);
    }
    *has = true;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_ary_find_index_named(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self, const char *const nm) {
    uint32_t pos = 0;
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && korb_kwargs_hash_p(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1)))) {
        if (KORB_SLICE_LEN(a) == 1 && block == NULL) return korb_ary_to_enum_unsized(c, slots, self, nm, a);   /* RETURN_ENUMERATOR: offset: is replayed, not checked yet */
        bool has; korb_sword_t off;
        CHECK(korb_ary_offset_kw(c, slots, &a, &has, &off));
        if (has) {
            const korb_sword_t len = (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len;
            if (off < 0 && (off += len) < 0) return RESULT_OK(KORB_NIL);
            pos = off > (korb_sword_t)UINT32_MAX ? UINT32_MAX : (uint32_t)off;
        }
    }
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1) {                    /* find_index(obj): first index == obj */
        if (block != NULL) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* arg wins */
        slots[0] = KORB_SLICE_GET(a, 0);            /* needle (root across element == dispatch) */
        const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
        for (uint32_t i = pos; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {
            const korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* re-read each iter (dispatch may GC) */
            if (korb_eq_send_p_(eqr, e, slots[0])) {   /* user #== → dispatch element == needle */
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
    ARY_REQUIRE_BLOCK(nm);
    for (uint32_t i = pos; ; i++) {
        const KorbArray *ary = SELF_ARY;
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];
        RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) return RESULT_OK(LONG2FIX(i));
    }
    return RESULT_OK(KORB_NIL);
}

/* #index is its own cfunc so an Enumerator names the called method; Method#== treats the pair as one definition (korb_rbfn_canon) */
static RESULT korb_m_ary_find_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    return korb_ary_find_index_named(c, slots, self, a, block, def_env, captured_self, "find_index");
}
static RESULT korb_m_ary_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    return korb_ary_find_index_named(c, slots, self, a, block, def_env, captured_self, "index");
}

static RESULT korb_m_ary_take_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a; ARY_REQUIRE_BLOCK("Array#take_while");
    uint32_t n = 0;
    for (;; n++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (n >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[n];
        RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (!KORB_TRUTHY(r.value)) break;
    }
    /* CRuby: rb_ary_take(ary, i), the first i elements of the array as it is now (the block may have changed it) */
    if (n > VAL2ARY(KORB_REF_GET(self))->len) n = VAL2ARY(KORB_REF_GET(self))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n)));
    for (uint32_t i = 0; i < n; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_drop_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a; ARY_REQUIRE_BLOCK("Array#drop_while");
    uint32_t start = 0; bool dropping = true;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];
        if (dropping) {
            RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) { start = i + 1; continue; }
            dropping = false;
        }
        CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
    }
    (void)start;
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_clear(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    (void)c;(void)slots;(void)a;
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    for (uint32_t i = 0; i < ary->len; i++) ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[i], KORB_NIL);
    ary->len = 0;
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_intersect_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value ov = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_ARRAY_P(ov))) {                /* coerce via #to_ary */
        if (KORB_CONV_CANDIDATE_C(c, ov)) {
            const RESULT cr = korb_coerce_to_ary_x(c, slots, &ov, false);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        }
        if (UNLIKELY(!KORB_ARRAY_P(ov))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    slots[0] = ov;                                   /* root the (possibly coerced) other across #eql? dispatch */
    const uint32_t n1 = VAL2ARY(KORB_REF_GET(self))->len, n2 = VAL2ARY(ov)->len;
    if (n1 == 0 || n2 == 0) return RESULT_OK(KORB_FALSE);
    if (n1 <= KORB_ARY_SMALL && n2 <= KORB_ARY_SMALL) {
        for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {
            bool has; CHECK(korb_ary_includes_eql(c, slots + 1, KORB_REF_AT(&slots[0]), korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i], &has));
            if (has) return RESULT_OK(KORB_TRUE);
        }
        return RESULT_OK(KORB_FALSE);
    }
    slots[1] = n1 > n2 ? KORB_REF_GET(self) : ov;    /* the longer is scanned against a set of the shorter */
    slots[2] = n1 > n2 ? ov : KORB_REF_GET(self);
    struct korb_hset s; CHECK(korb_hset_of(c, slots + 3, &s, KORB_REF_AT(&slots[2])));
    for (uint32_t i = 0; i < VAL2ARY(slots[1])->len; i++) {
        uint64_t h; uint32_t j; bool f;
        const RESULT r = korb_hset_find(c, slots + 3, &s, KORB_REF_AT(&slots[2]), korb_ary_ptr(VAL2ARY(slots[1]))[i], &h, &j, &f);
        if (UNLIKELY(r.state != KORB_NORMAL)) { korb_hset_free(&s); return r; }
        if (f) { korb_hset_free(&s); return RESULT_OK(KORB_TRUE); }
    }
    korb_hset_free(&s);
    return RESULT_OK(KORB_FALSE);
}
/* find-any mode: only the sign of the block's numeric result matters, so a
 * Bignum (whose magnitude no double can hold) is as good as a Fixnum. */
static bool korb_bsearch_num_sign(korb_value rv, int *const sign) {
    if (KORB_BIGNUM_P(rv)) { *sign = korb_mp_sgn(VAL2BIG(rv)->z); return true; }
    double d;
    if (!(FIXNUM_P(rv) || KORB_FLOAT_P(rv) || KORB_RATIONAL_P(rv)) || !korb_num_to_d(rv, &d)) return false;
    *sign = (d < 0) ? -1 : (d > 0) ? 1 : isnan(d) ? 2 : 0;   /* 2: NaN, an incomparable answer (the caller raises) */
    return true;
}

/* bsearch: find-minimum (boolean block) or find-any (Integer block). Returns the
 * matching element, or nil. Array must be sorted for meaningful results. */
static RESULT korb_m_ary_bsearch_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self);
/* CRuby: rb_ary_entry(ary, bsearch_index): the hit is re-read after the block ran (it may have changed the array) */
static RESULT korb_m_ary_bsearch(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (UNLIKELY(block == NULL)) return korb_ary_to_enum_unsized(c, slots, self, "bsearch", a);   /* CRuby: no size fn */
    const RESULT r = korb_m_ary_bsearch_index(c, slots, self, a, block, def_env, captured_self);
    if (UNLIKELY(r.state != KORB_NORMAL) || r.value == KORB_NIL) return r;
    const KorbArray *const ary = VAL2ARY(KORB_REF_GET(self));
    const uint32_t i = (uint32_t)FIX2LONG(r.value);
    return RESULT_OK(i < ary->len ? korb_ary_ptr(ary)[i] : KORB_NIL);
}

static RESULT korb_m_ary_bsearch_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (UNLIKELY(block == NULL)) return korb_ary_to_enum_unsized(c, slots, self, "bsearch_index", a);   /* CRuby: no size fn */
    uint32_t lo = 0, hi = VAL2ARY(KORB_REF_GET(self))->len;
    uint32_t found = 0; bool have = false;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        slots[0] = mid < VAL2ARY(KORB_REF_GET(self))->len ? korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[mid] : KORB_NIL;   /* rb_ary_entry */
        RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        korb_value rv = r.value;
        int cmp;
        if (rv == KORB_TRUE || rv == KORB_FALSE || rv == KORB_NIL) {
            if (KORB_TRUTHY(rv)) { found = mid; have = true; hi = mid; } else lo = mid + 1;
        } else if (korb_bsearch_num_sign(rv, &cmp)) {
            if (UNLIKELY(cmp == 2)) return korb_raise_cmperr(c, slots + 1, 0, rv, LONG2FIX(0), false);
            if (cmp == 0) return RESULT_OK(LONG2FIX(mid));
            else if (cmp < 0) hi = mid; else lo = mid + 1;
        } else {
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (must be numeric, true, false or nil)", korb_coerce_name(c, rv));
        }
    }
    return RESULT_OK(have ? LONG2FIX(found) : KORB_NIL);
}
static RESULT korb_m_ary_map_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a; ARY_REQUIRE_BLOCK("Array#map!");   /* no block → Enumerator; frozen only bites when driven */
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[i];
        RESULT r = korb_yseq_call(c, &ys, &slots[0], 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* the block may have frozen it (rb_ary_store); raw r.value: no collection here */
        KorbArray *a2 = VAL2ARY(KORB_REF_GET(self));
        if (UNLIKELY(i >= a2->len)) {   /* the block shrank it: rb_ary_store grows it back (nil-padded) */
            slots[0] = r.value;
            while (VAL2ARY(KORB_REF_GET(self))->len < i) CHECK(korb_ary_push_val(c, slots + 1, self, KORB_NIL));
            CHECK(korb_ary_push_val(c, slots + 1, self, slots[0]));
            continue;
        }
        ARO_STORE(c, korb_ary_owner(a2), &korb_ary_ptr(a2)[i], r.value);
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* Integer#step / Float#step (generic over numeric self) */
static RESULT korb_enum_new(CTX *c, korb_value *slots, korb_value vals, korb_value desc);
static RESULT korb_enum_desc(CTX *c, korb_value *slots, korb_value recv, const char *meth);
/* Integer#step where a value leaves the Fixnum range (a Bignum end point or
 * step, or a limit within one step of the edge): Integer#+ and #> / #< widen. */
static RESULT korb_int_step_wide_x(CTX *c, korb_value *slots, korb_ref self, korb_value limv, korb_value stepv,
                                   NODE *block, korb_value *def_env, korb_value *cself, bool collect, bool excl, bool want_ary) {
    struct korb_vm *const vm = c->vm;
    slots[0] = KORB_REF_GET(self);                   /* i */
    slots[1] = limv;
    slots[2] = stepv;
    slots[3] = collect ? UNWRAP(korb_ary_new(c, slots + 3, 8)) : KORB_NIL;
    slots[4] = slots[2]; slots[5] = LONG2FIX(0);         /* the step from its slot: a Bignum moves */
    if (KORB_TRUTHY(UNWRAP(korb_send(c, slots + 6, korb_intern_lit(vm, "==", 2), 0, 1))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step can't be 0");
    slots[4] = slots[2]; slots[5] = LONG2FIX(0);
    const bool down = KORB_TRUTHY(UNWRAP(korb_send(c, slots + 6, korb_intern_lit(vm, "<", 1), 0, 1)));
    const uint32_t past = excl ? korb_intern(vm, down ? "<=" : ">=", 2) : korb_intern(vm, down ? "<" : ">", 1);
    const uint32_t plus = korb_intern_lit(vm, "+", 1);
    for (;;) {
        if (slots[1] != KORB_NIL) {
            slots[4] = slots[0]; slots[5] = slots[1];
            if (KORB_TRUTHY(UNWRAP(korb_send(c, slots + 6, past, 0, 1)))) break;
        }
        if (collect) CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[0]));
        else CHECK(korb_block_yield(c, slots + 4, block, def_env, &slots[0], 1, cself));
        slots[4] = slots[0]; slots[5] = slots[2];
        slots[0] = UNWRAP(korb_send(c, slots + 6, plus, 0, 1));
    }
    if (!collect) return RESULT_OK(KORB_REF_GET(self));
    if (want_ary) return RESULT_OK(slots[3]);
    slots[4] = UNWRAP(korb_enum_desc(c, slots + 4, KORB_REF_GET(self), "step"));
    return korb_enum_new(c, slots + 5, slots[3], slots[4]);
}
static RESULT korb_int_step_wide(CTX *c, korb_value *slots, korb_ref self, korb_value limv, korb_value stepv,
                                 NODE *block, korb_value *def_env, korb_value *cself, bool collect) {
    return korb_int_step_wide_x(c, slots, self, limv, stepv, block, def_env, cself, collect, false, false);
}
static RESULT korb_m_num_step(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (KORB_SLICE_LEN(a) == 2) { KORB_ITER_STEP(KORB_ITER_YSEQ) }
    /* keyword form `step(to:, by:)`: a trailing Hash with :to / :by maps to the
     * limit / step (limit nil ⇒ endless). */
    uint32_t na = KORB_SLICE_LEN(a);
    korb_value kwlim = KORB_NIL, kwstep = KORB_NIL; bool kw = false;
    uint8_t kwbits = 0;
    if (na >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1)) &&
        (((const AroObjectHeader *)(uintptr_t)KORB_SLICE_GET(a, na - 1))->flags & KORB_FL_KWARGS)) {   /* a braced Hash is the step */
        const korb_value h = KORB_SLICE_GET(a, na - 1);
        const int32_t ti = korb_hash_find(VAL2HASH(h), ID2SYM(korb_intern_lit(c->vm, "to", 2)));
        const int32_t bi = korb_hash_find(VAL2HASH(h), ID2SYM(korb_intern_lit(c->vm, "by", 2)));
        const KorbHash *const kh = VAL2HASH(h);
        if (UNLIKELY(kh->len > (uint32_t)(ti >= 0) + (uint32_t)(bi >= 0))) {   /* rb_get_kwargs: the rest are unknown */
            char buf[256]; int off = 0; uint32_t nu = 0;
            for (uint32_t i = 0; i < kh->len; i++) {
                if ((int32_t)i == ti || (int32_t)i == bi) continue;
                const korb_value key = korb_hash_pairs(kh)[2 * i];
                if (off < (int)sizeof buf - 1)
                    off += snprintf(buf + off, sizeof buf - off, "%s%s%s", nu ? ", " : "", SYMBOL_P(key) ? ":" : "",
                                    SYMBOL_P(key) ? korb_sym_name(c->vm, SYM2ID(key)) : korb_coerce_name(c, key));
                nu++;
            }
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword%s: %s", nu > 1 ? "s" : "", buf);
        }
        na--;
        kw = ti >= 0 || bi >= 0;
        if (kw) kwbits = (uint8_t)((ti >= 0 ? KORB_ASEQ_KW_TO : 0u) | (bi >= 0 ? KORB_ASEQ_KW_BY : 0u) |
                                   (bi >= 0 && ti >= 0 && bi < ti ? KORB_ASEQ_KW_BYTO : 0u) | (na << KORB_ASEQ_POS_SHIFT));
        if (ti >= 0) kwlim  = korb_hash_pairs(kh)[2 * ti + 1];
        if (bi >= 0) kwstep = korb_hash_pairs(kh)[2 * bi + 1];
        if (na >= 1 && ti >= 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "to is given twice");   /* positional limit + to: */
        if (na >= 2 && bi >= 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step is given twice"); /* positional step + by: */
    }
    if (UNLIKELY(na > 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..2)", na);
    korb_value limv0 = na >= 1 ? KORB_SLICE_GET(a, 0) : kwlim;                       /* limit (nil ⇒ endless) */
    korb_value stepv0 = na >= 2 ? KORB_SLICE_GET(a, 1) : (kwstep != KORB_NIL ? kwstep : LONG2FIX(1));
    /* a non-nil non-Numeric step — a String (even a numeric-looking "1") — is an
     * ArgumentError in CRuby.  nil is allowed and means a default step of 1 (but
     * is preserved verbatim for the ArithmeticSequence's inspect). */
    #define KORB_NUM_P(v) (FIXNUM_P(v) || KORB_FLOAT_P(v) || KORB_BIGNUM_P(v) || KORB_RATIONAL_P(v) || KORB_COMPLEX_P(v))
    /* blockless: a user-defined Numeric subclass makes an ArithmeticSequence too (num_step: rb_obj_is_kind_of(_, rb_cNumeric)) */
    #define KORB_NUMK_P(v) (KORB_NUM_P(v) || (KORB_OBJECT_P(v) && korb_obj_kind_of_p(c, (v), korb_const_get(c->vm, korb_intern_lit(c->vm, "Numeric", 7)))))
    const bool numeric_step = ((stepv0 == KORB_NIL) || KORB_NUM_P(stepv0)) && (limv0 == KORB_NIL || KORB_NUM_P(limv0));
    const bool numeric_kind = (stepv0 == KORB_NIL || KORB_NUMK_P(stepv0)) && (limv0 == KORB_NIL || KORB_NUMK_P(limv0));
    #undef KORB_NUMK_P
    #undef KORB_NUM_P
    if (block == NULL) {
        /* a non-numeric step defers the error to iteration time, so the result is
         * a plain Enumerator rather than an ArithmeticSequence (CRuby) */
        if (stepv0 == LONG2FIX(0) || (KORB_FLOAT_P(stepv0) && korb_float_val(stepv0) == 0.0))   /* Feature #15573 */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step can't be 0");
        if (UNLIKELY(KORB_OBJECT_P(stepv0))) {            /* rb_equal(step, 0) asks the object's own #== */
            slots[0] = limv0; slots[1] = stepv0; slots[2] = LONG2FIX(0);   /* receiver and argument sit just below the scratch pointer */
            const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "==", 2), 0, 1);
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
            if (KORB_TRUTHY(er.value)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step can't be 0");
            limv0 = slots[0]; stepv0 = slots[1];          /* the send may have moved them */
        }
        if (!numeric_kind) {
            slots[0] = KORB_REF_GET(self);
            slots[1] = limv0;
            slots[2] = stepv0;
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__step_bad_enum", 15), 0, 2);
        }
        return korb_arithseq_new(c, slots, KORB_REF_GET(self), limv0, stepv0, (uint8_t)((kw || na >= 2) ? 2 : na), kwbits);
    }
    if (na >= 2 && KORB_SLICE_GET(a, 1) == KORB_NIL && kwstep == KORB_NIL)   /* a positional nil step (`by: nil` is fine) */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "step must be numeric");
    if (!numeric_step) {                              /* the operands' own comparisons decide (num_step's generic loop) */
        slots[0] = KORB_REF_GET(self);
        slots[1] = limv0;
        slots[2] = stepv0;
        return korb_send_blk(c, slots + 3, korb_intern_lit(c->vm, "__step_generic", 14), 0, 2, block, def_env, cself, 0, KORB_UNDEF);
    }
    korb_value selfv = KORB_REF_GET(self);
    korb_value limv = limv0;
    korb_value stepv = (stepv0 == KORB_NIL) ? LONG2FIX(1) : stepv0;   /* nil step ⇒ 1 for iteration */
    if (UNLIKELY(KORB_FLOAT_P(limv) && FIXNUM_P(selfv) && FIXNUM_P(stepv) && isinf(korb_float_val(limv)) &&
                 (korb_float_val(limv) > 0) == (FIX2LONG(stepv) > 0)))
        limv = KORB_NIL;                              /* num_step: an infinite limit in the step's direction is an endless Integer loop */
    bool use_float = KORB_FLOAT_P(selfv) || KORB_FLOAT_P(limv) || KORB_FLOAT_P(stepv);
    const bool collect = (block == NULL);             /* no block → materialize into an Enumerator */
    korb_ref dst = {0};
    if (use_float) {
        double s, lim, st;
        if (!korb_num_to_d(selfv, &s) || !korb_num_to_d(stepv, &st) || (limv != KORB_NIL && !korb_num_to_d(limv, &lim))) {
            if (KORB_COMPLEX_P(limv) || KORB_COMPLEX_P(stepv)) {   /* cold: Float + Complex limit / step, NUM2DBL in Ruby (to_f) */
                slots[0] = selfv; slots[1] = limv; slots[2] = stepv;
                return korb_send_blk(c, slots + 3, korb_intern_lit(c->vm, "__step_cplx_float", 17), 0, 2, block, def_env, cself, 0, KORB_UNDEF);
            }
            return korb_raise(c, slots, KORB_E_TYPE, 0, "step requires numeric arguments");
        }
        if (limv == KORB_NIL) lim = st < 0 ? -HUGE_VAL : HUGE_VAL;   /* endless */
        if (st == 0.0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step can't be 0");
        if (collect) { slots[0] = UNWRAP(korb_ary_new(c, slots, 8)); dst = KORB_REF_AT(&slots[0]); }  /* after reading the doubles */
        /* An infinite/NaN step (`s + 0*Inf = NaN`) can make no progress, so yield
         * the start at most once.  An infinite/NaN *start* yields nothing at all
         * (CRuby: `Float::INFINITY.step(Float::INFINITY, 1) { }` never yields). */
        const bool once_only = isinf(st) || isnan(st);
        const bool no_yield  = (isinf(s) || isnan(s)) && !once_only;   /* Inf start + Inf step still yields once */
        /* CRuby ruby_float_step: fixed count with an epsilon fudge, so a limit
         * that is "one step away up to fp error" is still yielded (1.0.step(12.7,
         * 1.3) ends on 12.7). */
        long n = -1;
        if (!no_yield && !once_only && !isnan(lim)) {
            if (isinf(lim)) n = (st > 0) == (lim > 0) ? -2 : -1;   /* -2 = endless */
            else {
                double err = (fabs(s) + fabs(lim) + fabs(lim - s)) / fabs(st) * DBL_EPSILON;
                if (err > 0.5) err = 0.5;
                const double nf = floor((lim - s) / st + err);
                n = (nf < 0) ? -1 : (nf > 9e15 ? (long)9e15 : (long)nf);
            }
        } else if (once_only && !no_yield) {
            n = (isnan(lim) || (st > 0 ? s > lim : s < lim)) ? -1 : 0;   /* the start element only (if within limit) */
        }
        for (long i = 0; n == -2 || i <= n; i++) {
            double d = (i == 0) ? s : s + (double)i * st;
            if (n >= 0 && !isinf(lim) && (st > 0 ? d > lim : d < lim)) d = lim;   /* clamp fp overshoot to the limit */
            if (collect) { slots[1] = UNWRAP(korb_float_new(c, slots + 1, d)); CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1])); continue; }
            slots[0] = UNWRAP(korb_float_new(c, slots, d));
            RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        }
    } else {
        /* A nil limit means ENDLESS (`1.step { }`), and a non-numeric one is
         * CRuby's comparison ArgumentError — FIX2LONG on a String pointer used
         * to make `1.step("a") { }` spin instead of raising. */
        const bool endless = (limv == KORB_NIL);
        if (UNLIKELY(KORB_COMPLEX_P(limv))) {         /* the loop's own `limit < i` test is sent to the Complex: NoMethodError */
            slots[0] = stepv; slots[1] = limv; slots[2] = selfv;   /* rooted across the send (limv is the receiver, selfv the argument): re-read after it (moving GC) */
            const RESULT cr = korb_send(c, slots + 3, korb_intern_lit(c->vm, FIXNUM_P(stepv) && FIX2LONG(stepv) < 0 ? "<" : ">", 1), 0, 1);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            stepv = slots[0]; limv = slots[1]; selfv = slots[2];
        }
        if (UNLIKELY(KORB_RATIONAL_P(limv) || KORB_RATIONAL_P(stepv))) {   /* Integer ± Rational: the operands' own arithmetic (num_step's generic loop) */
            slots[0] = selfv;
            slots[1] = limv;
            slots[2] = stepv;
            return korb_send_blk(c, slots + 3, korb_intern_lit(c->vm, "__step_generic", 14), 0, 2, block, def_env, cself, 0, KORB_UNDEF);
        }
        if (!endless && !FIXNUM_P(limv) && !KORB_BIGNUM_P(limv))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0,
                              "comparison of %s with %s failed: coercion was not possible",
                              korb_coerce_name(c, selfv), korb_coerce_name(c, limv));
        if (UNLIKELY(!FIXNUM_P(selfv) || !FIXNUM_P(stepv) || (!endless && !FIXNUM_P(limv)) ||
                     (!endless && (FIX2LONG(stepv) > 0 ? FIX2LONG(limv) > FIXNUM_MAX - FIX2LONG(stepv)
                                                       : FIX2LONG(limv) < FIXNUM_MIN - FIX2LONG(stepv)))))
            return korb_int_step_wide(c, slots, self, limv, stepv, block, def_env, cself, collect);
        korb_sword_t s = FIX2LONG(selfv), lim = endless ? 0 : FIX2LONG(limv), st = FIX2LONG(stepv);
        if (st == 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step can't be 0");
        if (collect) { slots[0] = UNWRAP(korb_ary_new(c, slots, 8)); dst = KORB_REF_AT(&slots[0]); }
        struct korb_yseq ys;
        if (!collect) CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, cself));
        for (korb_sword_t i = s; endless || (st > 0 ? i <= lim : i >= lim); i += st) {
            if (collect) { CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(i))); continue; }
            slots[0] = LONG2FIX(i);
            RESULT r = korb_yseq_call(c, &ys, &slots[0], 1);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        }
    }
    if (collect) {
        slots[1] = UNWRAP(korb_enum_desc(c, slots + 1, KORB_REF_GET(self), "step"));   /* dst at slots[0] still rooted */
        return korb_enum_new(c, slots + 2, KORB_REF_GET(dst), slots[1]);
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* any? (mode 0) / all? (1) / none? (2). A pattern arg (case ===) wins over a block. */
static RESULT korb_ary_quant(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self, int mode) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    const bool has_pat = KORB_SLICE_LEN(a) >= 1;
    if (has_pat && block != NULL) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* pattern arg wins */
    slots[0] = has_pat ? KORB_SLICE_GET(a, 0) : KORB_NIL;           /* pattern (rooted across dispatch) */
    struct korb_yseq ys = { 0 };                                    /* set up only for the block form (the only one that calls it) */
    if (!has_pat && block != NULL) CHECK(korb_yseq_init(c, slots + 2, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        if (i >= VAL2ARY(KORB_REF_GET(self))->len) break;           /* re-read len each iter (dispatch may GC) */
        slots[1] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        bool t;
        if (has_pat) {
            CHECK(korb_pat_eq(c, slots + 2, slots[0], slots[1], &t));   /* pattern === element */
        } else if (block != NULL) {                                 /* truthiness of block result */
            RESULT r = korb_yseq_call(c, &ys, &slots[1], 1);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            t = KORB_TRUTHY(r.value);
        } else {
            t = KORB_TRUTHY(slots[1]);                              /* no block → element truthiness */
        }
        if (mode == 0 && t) return RESULT_OK(KORB_TRUE);     /* any? */
        if (mode == 1 && !t) return RESULT_OK(KORB_FALSE);   /* all? */
        if (mode == 2 && t) return RESULT_OK(KORB_FALSE);    /* none? */
    }
    return RESULT_OK(mode == 0 ? KORB_FALSE : KORB_TRUE);
}
static RESULT korb_m_ary_any(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)  { return korb_ary_quant(c, slots, self, a, block, def_env, captured_self, 0); }
static RESULT korb_m_ary_all(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)  { return korb_ary_quant(c, slots, self, a, block, def_env, captured_self, 1); }
static RESULT korb_m_ary_none(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { return korb_ary_quant(c, slots, self, a, block, def_env, captured_self, 2); }

/* Numeric binop for send/symbol dispatch (op: 0+ 1- 2* 3/ 4%). Int op int → Int
 * (overflow→error), Float involved → Float; matches the node_opt_plus/minus/... paths. */
static RESULT korb_num_binop(CTX *c, korb_value *slots, korb_value l, korb_value r, int op) {
    if (FIXNUM_P(l) && FIXNUM_P(r)) {
        korb_sword_t a = FIX2LONG(l), b = FIX2LONG(r), res;
        switch (op) {
          case 0: if (LIKELY(!__builtin_add_overflow(a, b, &res) && FIXABLE(res))) return RESULT_OK(LONG2FIX(res)); break;
          case 1: if (LIKELY(!__builtin_sub_overflow(a, b, &res) && FIXABLE(res))) return RESULT_OK(LONG2FIX(res)); break;
          case 2: if (LIKELY(!__builtin_mul_overflow(a, b, &res) && FIXABLE(res))) return RESULT_OK(LONG2FIX(res)); break;
          case 3: if (UNLIKELY(b == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0"); if (UNLIKELY(b == -1 && a == FIXNUM_MIN)) break; return RESULT_OK(LONG2FIX(korb_int_fdiv(a, b)));
          default: if (UNLIKELY(b == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0"); return RESULT_OK(LONG2FIX(korb_int_fmod(a, b)));
        }
        return korb_int_arith(c, slots, l, r, op, 0);    /* overflow (and -2**62 / -1) → promote to Bignum */
    }
    if (KORB_INTEGER_P(l) && KORB_INTEGER_P(r))          /* Bignum operand(s) → exact integer arith */
        return korb_int_arith(c, slots, l, r, op, 0);
    /* exact Complex/Rational — the operator slow-paths do this; the method-dispatch
     * path (Integer#+(rat) via send/sum/reduce(:+)) must match, not coerce to Float. */
    if (KORB_COMPLEX_P(l) || KORB_COMPLEX_P(r)) return korb_cpx_arith(c, slots, l, r, op);
    if (KORB_RATIONAL_P(l) || KORB_RATIONAL_P(r)) return korb_rat_arith(c, slots, l, r, op);
    return korb_num_arith(c, slots, l, r, op, 0);
}
static RESULT korb_m_num_add(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_num_binop(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 0); }
static RESULT korb_m_num_sub(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_num_binop(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 1); }
static RESULT korb_m_num_mul(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_num_binop(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 2); }
static RESULT korb_m_num_div(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_num_binop(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 3); }
static RESULT korb_m_num_mod(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value l = KORB_REF_GET(self), r = KORB_SLICE_GET(a, 0);
    if (!KORB_FLOAT_P(r)) return korb_num_binop(c, slots, l, r, 4);
    if (FIXNUM_P(l)) {
        double mod;
        CHECK(korb_float_divmod(c, slots, (double)FIX2LONG(l), korb_float_val(r), NULL, &mod));
        return korb_float_new(c, slots, mod);
    }
    bool handled;
    const RESULT result = korb_try_coerce_p(c, slots, &l, &r, "%", 0, &handled);
    if (handled) return result;
    return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, r));
}
static RESULT korb_m_num_lt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_cmp_slow(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 0, 0); }
static RESULT korb_m_num_le(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_cmp_slow(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 1, 0); }
static RESULT korb_m_num_gt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_cmp_slow(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 2, 0); }
static RESULT korb_m_num_ge(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_cmp_slow(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), 3, 0); }
/* extract the operator mid from a sym-form reduce arg (Symbol or String). */
static bool korb_reduce_op(CTX *c, korb_value v, uint32_t *op_mid) {
    if (SYMBOL_P(v))       { *op_mid = SYM2ID(v); return true; }
    if (KORB_STRING_P(v))  { *op_mid = korb_intern_enc(c->vm, korb_str_ptr(VAL2STR(v)), VAL2STR(v)->len, KORB_STR_ENC(v)); return true; }
    return false;
}
/* Resolve a reduce/inject operator arg → mid: Symbol/String, or #to_str-coercible
 * (else TypeError).  *ok set false only on the raise path. */
static RESULT korb_reduce_resolve_op(CTX *c, korb_value *slots, korb_value v, uint32_t *op_mid, bool *ok) {
    *ok = true;
    if (korb_reduce_op(c, v, op_mid)) return RESULT_OK(KORB_NIL);
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    if (KORB_OBJECT_P(v) && korb_responds_to_coerce_p(c, slots, &v, to_str)) {
        slots[0] = v;
        RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(sr.state != KORB_NORMAL)) { *ok = false; return sr; }
        if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) { *ok = false; return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str"); }
        if (KORB_STRING_P(sr.value)) { *op_mid = korb_intern_enc(c->vm, korb_str_ptr(VAL2STR(sr.value)), VAL2STR(sr.value)->len, KORB_STR_ENC(sr.value)); return RESULT_OK(KORB_NIL); }
        v = slots[0];                                    /* the send may have moved it */
    }
    *ok = false;
    return korb_raise_not_sym(c, slots, v);
}
static RESULT korb_m_ary_reduce(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    uint32_t op_mid;
    /* argc 2 → sym form (op=a[1], init=a[0]), block IGNORED; argc 1 + no block →
     * sym form (op=a[0]); argc 1 + block → block form with init; argc 0 → block. */
    const uint32_t na0 = KORB_SLICE_LEN(a);
    if (UNLIKELY(na0 > 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", na0);
    if (na0 != 0) korb_kwargs_unmark(KORB_SLICE_GET(a, na0 - 1));   /* positional: the seed may be yielded */
    bool sym_form = false;
    if (UNLIKELY(na0 >= 2 && block != NULL)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));
    if (na0 >= 2 || (na0 == 1 && block == NULL)) {
        bool ok; RESULT rr = korb_reduce_resolve_op(c, slots, KORB_SLICE_GET(a, na0 - 1), &op_mid, &ok);
        if (UNLIKELY(!ok)) return rr;
        sym_form = true;
    }
    if (block == NULL && !sym_form)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");   /* rb_check_arity, as CRuby */
    if (sym_form) {                                        /* reduce(:+) / reduce(init, :+) [block ignored] */
        uint32_t na = na0;
        uint32_t i = 0;
        if (na >= 2) slots[0] = KORB_SLICE_GET(a, 0);     /* explicit init */
        else { const KorbArray *ary = SELF_ARY; if (ary->len == 0) return RESULT_OK(KORB_NIL); slots[0] = korb_ary_ptr(ary)[0]; i = 1; }
        for (; ; i++) {
            const KorbArray *ary = SELF_ARY;
            if (i >= ary->len) break;
            slots[1] = slots[0]; slots[2] = korb_ary_ptr(ary)[i];   /* acc, elem (recv+arg) */
            RESULT r = korb_send_impl_vis(c, slots + 3, op_mid, 0, 1, NULL, NULL, NULL, KORB_VIS_OUTSIDE);   /* public only (Bug #13592) */
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[0] = r.value;
        }
        return RESULT_OK(slots[0]);
    }
    uint32_t i = 0;
    if (KORB_SLICE_LEN(a) >= 1) {
        slots[0] = KORB_SLICE_GET(a, 0);                  /* acc = initial */
    } else {
        const KorbArray *ary = SELF_ARY;
        if (ary->len == 0) return RESULT_OK(KORB_NIL);
        slots[0] = korb_ary_ptr(ary)[0];
        i = 1;
    }
    for (; ; i++) {
        const KorbArray *ary = SELF_ARY;
        if (i >= ary->len) break;
        RESULT r = korb_block_yield2(c, slots + 1, block, def_env, slots[0], korb_ary_ptr(ary)[i], captured_self);   /* acc, elem */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;                                /* root new acc */
    }
    return RESULT_OK(slots[0]);
}

static RESULT korb_m_ary_each_with_object(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    korb_kwargs_unmark(KORB_SLICE_GET(a, 0));             /* positional: yielded with every element (to_enum keeps it too) */
    if (UNLIKELY(block == NULL)) {                        /* no block → self.to_enum(:each_with_object, memo) */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "each_with_object", 16));
        slots[2] = KORB_SLICE_GET(a, 0);
        return korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 2, NULL, NULL, NULL);
    }
    slots[0] = KORB_SLICE_GET(a, 0);                      /* the memo object (rooted) */
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = SELF_ARY;
        if (i >= ary->len) break;
        korb_value argv[2] = { korb_ary_ptr(ary)[i], slots[0] };  /* elem, memo */
        RESULT r = korb_yseq_call(c, &ys, argv, 2);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(slots[0]);
}


/* An Enumerator built by delegating to the Array version describes itself with
 * the forced value array; name the enumerator we were called on instead. */
static RESULT korb_enum_redesc(CTX *c, korb_value *slots, korb_ref self, RESULT r, const char *meth, korb_slice a) {
    if (r.state != KORB_NORMAL || !KORB_ENUM_P(r.value)) return r;
    slots[0] = r.value;
    slots[1] = UNWRAP(korb_enum_desc_args(c, slots + 1, KORB_REF_GET(self), meth, a));
    KorbEnumerator *const e = VAL2ENUM(slots[0]);
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->desc, slots[1]);
    const korb_value sm = ID2SYM(korb_intern_lit(c->vm, "@__src_meth", 11));
    if (SYMBOL_P(korb_ivar_get(c, slots[0], sm)))   /* built by the prelude's to_enum: its #inspect reads this name */
        CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), sm, ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)))));
    return RESULT_OK(slots[0]);
}

/* Enumerator#each_slice / each_cons — delegate to the Array versions on the
 * enumerator's (eager-forced) value array, so Enumerable chains like
 * `str.each_char.each_slice(2)` work.  No block → an Enumerator of the
 * slices/windows (Array#each_slice handles that). */
static RESULT korb_m_enum_each_slice(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    RESULT av = korb_m_enum_to_a(c, slots, self, a);     /* eager array (forces a finite lazy enum) */
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    RESULT r = korb_m_ary_each_slice(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
    if (r.state != KORB_NORMAL) return r;
    if (block != NULL) return RESULT_OK(KORB_REF_GET(self));   /* block form returns the enumerator */
    return korb_enum_live(c, slots, KORB_REF_GET(self), "each_slice", a);   /* wraps this enumerator (CRuby) */
}
static RESULT korb_m_enum_each_cons(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    RESULT av = korb_m_enum_to_a(c, slots, self, a);
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    RESULT r = korb_m_ary_each_cons(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
    if (r.state != KORB_NORMAL) return r;
    if (block != NULL) return RESULT_OK(KORB_REF_GET(self));   /* block form returns the enumerator */
    return korb_enum_live(c, slots, KORB_REF_GET(self), "each_cons", a);   /* wraps this enumerator (CRuby) */
}
