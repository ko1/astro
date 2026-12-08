/* koruby — array.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- Array methods ------------------------------------------------------- */
static RESULT korb_lazy_new(CTX *c, korb_value *slots, korb_value source, uint8_t mode);   /* enumerator.c */

/* Array#initialize — callable via send/super; Array.new uses its own fast path.
 * (), (size[, default]), (size){|i| ...}, (other_array). */
static RESULT korb_m_ary_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    const uint32_t argc = KORB_SLICE_LEN(a);
    if (UNLIKELY(argc > 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..2)", argc);
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    VAL2ARY(KORB_REF_GET(self))->len = 0;               /* reset */
    if (argc == 0) {
        if (UNLIKELY(block != NULL)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));
        return RESULT_OK(KORB_REF_GET(self));
    }
    slots[0] = KORB_SLICE_GET(a, 0);                    /* a0 (rooted across #to_ary/#to_int dispatch) */
    if (argc == 1 && !FIXNUM_P(slots[0])) {              /* 1-arg form may be an Array copy (Array or #to_ary) */
        if (!KORB_ARRAY_P(slots[0]) && KORB_OBJECT_P(slots[0])) {
            {   /* #to_ary; nil → fall through to the size form (CRuby) */
                korb_value av = slots[0];
                const RESULT ar = korb_coerce_to_ary_x(c, slots + 1, &av, true);
                if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
                slots[0] = av;
            }
        }
        if (KORB_ARRAY_P(slots[0])) {                    /* copy another array */
            const uint32_t n = VAL2ARY(slots[0])->len;
            for (uint32_t i = 0; i < n; i++) CHECK(korb_ary_push_val(c, slots + 1, self, korb_ary_ptr(VAL2ARY(slots[0]))[i]));
            return RESULT_OK(KORB_REF_GET(self));
        }
    }
    korb_sword_t n;
    if (UNLIKELY(!korb_to_index(slots[0], &n))) {        /* size form */
        if (KORB_BIGNUM_P(slots[0])) {                   /* a real Integer, just too large for an array size */
            return korb_raise_no_int(c, slots, slots[0]);   /* CRuby: NUM2LONG's RangeError, also for a negative one */
        }
        korb_value sz = slots[0];                             /* else coerce via #to_int */
        RESULT ci = korb_coerce_to_int(c, slots + 1, &sz);
        if (UNLIKELY(ci.state != KORB_NORMAL)) return ci;
        if (ci.value != KORB_TRUE || !korb_to_index(sz, &n))
            return korb_raise_no_int(c, slots, slots[0]);
    }
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative array size");
    if (UNLIKELY(n > (korb_sword_t)UINT32_MAX)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "array size too big");   /* koruby's array length is 32-bit */
    if (block != NULL && argc >= 2) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "block supersedes default value argument"));
    slots[0] = (!block && argc >= 2) ? KORB_SLICE_GET(a, 1) : KORB_NIL;   /* default (rooted) */
    for (korb_sword_t i = 0; i < n; i++) {
        korb_value el = slots[0];
        if (block != NULL) {
            korb_value iv = LONG2FIX(i);
            RESULT y = korb_block_yield(c, slots + 1, block, def_env, &iv, 1, cself);
            if (y.state == KORB_BREAK && korb_break_owned(c, block, def_env)) return RESULT_OK(y.value);   /* break v → the value (only ours) */
            if (UNLIKELY(y.state != KORB_NORMAL)) return y;
            el = y.value;
        }
        slots[1] = el;
        CHECK(korb_ary_push_val(c, slots + 2, self, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_len(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { (void)c;(void)slots;(void)a; return RESULT_OK(LONG2FIX(SELF_ARY->len)); }
static RESULT korb_m_ary_empty(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(SELF_ARY->len == 0 ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_ary_cmp_body(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_ARRAY_P(o)) {                            /* coerce via #to_ary, else nil */
        const uint32_t to_ary = korb_intern_lit(c->vm, "to_ary", 6);
        if (!KORB_CONV_CANDIDATE(o) || !korb_responds_to_coerce_p(c, slots, &o, to_ary)) return RESULT_OK(KORB_NIL);
        slots[0] = o;
        RESULT ar = korb_send_impl(c, slots + 1, to_ary, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        if (ar.value == KORB_NIL) return RESULT_OK(KORB_NIL);
        if (UNLIKELY(!KORB_ARRAY_P(ar.value)))            /* rb_check_array_type: a non-nil non-Array is a TypeError */
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into Array (%s#to_ary gives %s)", korb_coerce_name(c, slots[0]), korb_coerce_name(c, slots[0]), korb_coerce_name(c, ar.value));
        o = ar.value;
    }
    slots[0] = KORB_REF_GET(self);                    /* root both across any <=> dispatch GC */
    slots[1] = o;
    const uint32_t xl0 = VAL2ARY(slots[0])->len, yl0 = VAL2ARY(slots[1])->len;
    const uint32_t m = xl0 < yl0 ? xl0 : yl0;
    for (uint32_t i = 0; i < m; i++) {
        const korb_value xi = korb_ary_ptr(VAL2ARY(slots[0]))[i], yi = korb_ary_ptr(VAL2ARY(slots[1]))[i];
        if (xi == yi && !KORB_FLOAT_P(xi) && (LIKELY(!c->vm->cmp_redefined) || KORB_ARRAY_P(xi)) && !korb_str_sub_p(xi)) continue;   /* identical (also breaks self-referential); CRuby sends <=> even then */
        if (UNLIKELY(c->vm->cmp_redefined || korb_eq_needs_send(xi) || korb_eq_needs_send(yi) || korb_str_sub_p(xi) || korb_str_sub_p(yi))) {   /* user/Comparable element → dispatch <=> */
            slots[2] = xi; slots[3] = yi;
            RESULT cr = korb_send(c, slots + 4, c->vm->mid_cmp, 0, 1);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value == KORB_NIL) return RESULT_OK(KORB_NIL);      /* element uncomparable → nil */
            if (cr.value == LONG2FIX(0)) continue;                     /* equal → next element */
            return RESULT_OK(cr.value);                                /* first non-zero → the element's raw result */
        }
        const int cmp = korb_cmp_full(c, xi, yi);
        if (UNLIKELY(cmp == 2)) return RESULT_OK(KORB_NIL);
        if (cmp != 0) return RESULT_OK(LONG2FIX(cmp));
    }
    const uint32_t xl = VAL2ARY(slots[0])->len, yl = VAL2ARY(slots[1])->len;   /* re-read post-dispatch */
    return RESULT_OK(LONG2FIX((xl > yl) - (xl < yl)));
}
/* separate cycles (x = [1, x] <=> y = [1, y]) recurse through the element <=> dispatch: a recursive pair answers by length (CRuby's rb_exec_recursive_paired) */
static RESULT korb_m_ary_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbArray *const x = SELF_ARY;
    if (UNLIKELY(x->head.flags & KORB_FL_JOIN_VISITING)) {
        const korb_value o = KORB_SLICE_GET(a, 0);
        if (KORB_ARRAY_P(o)) { const uint32_t yl = VAL2ARY(o)->len; return RESULT_OK(LONG2FIX((x->len > yl) - (x->len < yl))); }
    }
    const bool mine = !(x->head.flags & KORB_FL_JOIN_VISITING);
    if (mine) x->head.flags |= KORB_FL_JOIN_VISITING;
    const RESULT r = korb_m_ary_cmp_body(c, slots, self, a);
    if (mine) SELF_ARY->head.flags &= (uint16_t)~KORB_FL_JOIN_VISITING;   /* re-read: the dispatch may have moved self */
    return r;
}
static RESULT korb_m_ary_self(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
/* True when `v`'s class (singletons peeled) is exactly the builtin `cls`. */
static bool korb_exact_class_p(CTX *c, korb_value v, int cls) {
    /* a builtin-typed value without an override (no subclass / singleton) is exactly its builtin class:
     * String#to_s / Array#to_a / Hash#to_h on a plain receiver (railsbench: 131 String#to_s a request) */
    if (AROH_IS_GC_OBJECT(v) && !(((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS) &&
        ((cls == KORB_C_STRING && KORB_STRING_P(v)) || (cls == KORB_C_ARRAY && KORB_ARRAY_P(v)) || (cls == KORB_C_HASH && KORB_HASH_P(v))))
        return true;
    korb_value k = korb_class_obj_of(c, v);
    while (KORB_CLASS_P(k) && VAL2CLASS(k)->is_singleton) k = VAL2CLASS(k)->superclass;
    return k == korb_builtin_class_obj(c->vm, cls);
}
/* Array#entries (Enumerable's) — a new plain Array of the elements, also for a subclass instance */
static RESULT korb_m_ary_entries(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t n = VAL2ARY(KORB_REF_GET(self))->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n ? n : 1));
    for (uint32_t i = 0; i < n; i++)                      /* re-read self: the push can GC-move it */
        CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
    return RESULT_OK(slots[0]);
}
/* Array#to_a — self, but a SUBCLASS instance converts to a plain Array (CRuby). */
static RESULT korb_m_ary_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (LIKELY(korb_exact_class_p(c, KORB_REF_GET(self), KORB_C_ARRAY))) return RESULT_OK(KORB_REF_GET(self));
    return korb_m_ary_entries(c, slots, self, a);
}
static RESULT korb_m_ary_first(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    /* registered variadic (-1) so the upper bound is not checked for us;
     * without this `[1,2,3].first(1, 2)` quietly answered [1]. */
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) >= 1) {                    /* first(n) → first n as array */
        korb_sword_t n;
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));   /* #to_int, NaN / Inf / Bignum are RangeError */
        if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative array size");
        if (n > (korb_sword_t)SELF_ARY->len) n = (korb_sword_t)SELF_ARY->len;   /* clamp BEFORE narrowing: a 62-bit count truncates to 0 */
        const uint32_t take = (uint32_t)n;
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, take)));
        for (uint32_t i = 0; i < take; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(SELF_ARY)[i]));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    const KorbArray *ary = SELF_ARY; return RESULT_OK(ary->len ? korb_ary_ptr(ary)[0] : KORB_NIL);
}
static RESULT korb_m_ary_last(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  {
    /* registered variadic (-1) so the upper bound is not checked for us;
     * without this `[1,2,3].first(1, 2)` quietly answered [1]. */
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) >= 1) {                    /* last(n) → last n as array */
        korb_sword_t n;
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));   /* #to_int, NaN / Inf / Bignum are RangeError */
        if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative array size");
        uint32_t len = SELF_ARY->len;
        if (n > (korb_sword_t)len) n = (korb_sword_t)len;   /* clamp before narrowing */
        const uint32_t take = (uint32_t)n;
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, take)));
        for (uint32_t i = len - take; i < len; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(SELF_ARY)[i]));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    const KorbArray *ary = SELF_ARY; return RESULT_OK(ary->len ? korb_ary_ptr(ary)[ary->len - 1] : KORB_NIL);
}

/* fresh array = self[start, len) */
static RESULT korb_ary_subseq(CTX *c, korb_value *slots, korb_ref self, uint32_t start, uint32_t len) {
    /* EXPERIMENT ARYSUBSEQ: one copy + one barrier (hexapdf: 300M elements an iteration pushed one by one) */
    const korb_value d = UNWRAP(korb_ary_new(c, slots, len));
    KorbArray *const da = VAL2ARY(d);
    ARO_STORE_BULK(c, korb_ary_owner(da), korb_ary_ptr(da), korb_ary_ptr(VAL2ARY(KORB_REF_GET(self))) + start, (size_t)len);
    da->len = len;
    return RESULT_OK(d);
}
/* self[start, len) handed straight to Ruby: a long one borrows (EXPERIMENT ARYSHARE: a write copies at most twice what this saves) */
static RESULT korb_ary_subseq_ro(CTX *c, korb_value *slots, korb_ref self, uint32_t start, uint32_t len) {
#if KORB_ARY_SHARE
    if (len >= KORB_ARY_SHARE_MIN && (size_t)len * 2 >= VAL2ARY(KORB_REF_GET(self))->len)
        return korb_ary_view_new(c, slots, self, start, len);
#endif
    return korb_ary_subseq(c, slots, self, start, len);
}
static RESULT korb_index_coerce(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out);   /* fwd (defined below) */
static RESULT korb_m_ary_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    uint32_t n = SELF_ARY->len;
    korb_value i0 = KORB_SLICE_GET(a, 0);
    if (KORB_RANGE_P(i0)) {                                 /* a[b..e] → subarray (incl. beginless/endless) */
        if (UNLIKELY(KORB_SLICE_LEN(a) >= 2))             /* a[range, len] is invalid */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Range into Integer");
        const KorbRange *r = VAL2RANGE(i0);
        const bool beginless = (r->rbegin == KORB_NIL);    /* a[..e] → from 0 */
        const bool endless   = (r->rend   == KORB_NIL);    /* a[b..] → to the end */
        const bool excl      = (r->exclude_end != 0);      /* before #to_int moves r */
        slots[0] = r->rend;
        korb_sword_t b = 0, e;                                 /* coerce endpoints via #to_int */
        if (!beginless) CHECK(korb_index_coerce(c, slots + 1, r->rbegin, &b));
        if (!endless)   CHECK(korb_index_coerce(c, slots + 1, slots[0], &e));
        if (endless) e = (korb_sword_t)n;                  /* n: the length before #to_int (rb_range_beg_len) */
        if (b < 0) b += n;
        if (!endless && e < 0) e += n;
        if (b < 0 || b > (korb_sword_t)n) return RESULT_OK(KORB_NIL);
        if (e > (korb_sword_t)n) e = (korb_sword_t)n;      /* a[0..2**63-1]: last - b + 1 would overflow */
        else if (e < -1) e = -1;
        korb_sword_t last = (endless || excl) ? e - 1 : e, cnt = last - b + 1;   /* endless end is exclusive of n */
        if (cnt < 0) cnt = 0;
        if (b + cnt > (korb_sword_t)n) cnt = (korb_sword_t)n - b;
        const korb_sword_t cur = SELF_ARY->len;            /* #to_int may have shrunk self: ary_subseq_len */
        if (b > cur) cnt = 0, b = 0;
        else if (b + cnt > cur) cnt = cur - b;
        return korb_ary_subseq_ro(c, slots, self, (uint32_t)b, (uint32_t)cnt);
    }
    if (KORB_ARITHSEQ_P(i0)) {                             /* a[(b..e).step(s)] → strided subarray */
        if (UNLIKELY(KORB_SLICE_LEN(a) >= 2))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Enumerator::ArithmeticSequence into Integer");
        korb_value bv, ev, sv; bool excl;
        korb_aseq_params(VAL2ASEQ(i0), &bv, &ev, &sv, &excl);
        slots[0] = i0;
        korb_sword_t s;
        if (LIKELY(FIXNUM_P(sv))) s = FIX2LONG(sv);
        else if (korb_to_index(sv, &s) && KORB_BIGNUM_P(sv)) s = s > 0 ? (1L << 40) : -(1L << 40);   /* a long past Fixnum: longer than any array either way */
        else return korb_raise_no_int(c, slots, sv);
        if (UNLIKELY(s == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "step can't be 0");
        if ((bv != KORB_NIL && !FIXNUM_P(bv)) || (ev != KORB_NIL && !FIXNUM_P(ev))) {   /* bounds via #to_int (NUM2LONG) */
            slots[1] = ev; slots[2] = bv;
            korb_sword_t t;
            /* a long past Fixnum (2**63-1) is far past any array either way: kept beyond it, not truncated */
#define KORB_ASEQ_FIX(t) LONG2FIX((t) > (1L << 40) ? (1L << 40) : (t) < -(1L << 40) ? -(1L << 40) : (t))
            if (slots[2] != KORB_NIL && !FIXNUM_P(slots[2])) { CHECK(korb_index_coerce(c, slots + 3, slots[2], &t)); slots[2] = KORB_ASEQ_FIX(t); }
            if (slots[1] != KORB_NIL && !FIXNUM_P(slots[1])) { CHECK(korb_index_coerce(c, slots + 3, slots[1], &t)); slots[1] = KORB_ASEQ_FIX(t); }
#undef KORB_ASEQ_FIX
            ev = slots[1]; bv = slots[2];
        }
        /* CRuby (rb_arithmetic_sequence_beg_len_step): a negative step reverses the
         * range first, folding the exclusion into the new begin.  The usual
         * range→(begin,len) conversion then runs *unclamped* when |step| > 1, so a
         * range reaching past the array is a RangeError there but a clamp (or a
         * plain nil) when |step| <= 1. */
        if (s < 0) {
            if (excl && ev != KORB_NIL) { ev = LONG2FIX(FIX2LONG(ev) + 1); excl = false; }
            const korb_value t = bv; bv = ev; ev = t;
        }
        const bool strict = (s < -1 || s > 1);
        korb_sword_t beg = (bv == KORB_NIL) ? 0 : FIX2LONG(bv);
        korb_sword_t end = (ev == KORB_NIL) ? -1 : FIX2LONG(ev);
        if (ev == KORB_NIL) excl = false;
        bool oor = false;
        if (beg < 0) { beg += (korb_sword_t)n; if (beg < 0) oor = true; }
        if (end < 0) end += (korb_sword_t)n;
        if (!excl) end++;
        if (!strict) {
            if (beg > (korb_sword_t)n) oor = true;
            if (end > (korb_sword_t)n) end = (korb_sword_t)n;
        }
        korb_sword_t slen = end - beg; if (slen < 0) slen = 0;
        if (strict && (beg > (korb_sword_t)n || slen > (korb_sword_t)n)) oor = true;
        if (UNLIKELY(oor)) {
            if (!strict) return RESULT_OK(KORB_NIL);        /* |step| <= 1 → nil, not an error */
            char *ib = NULL; size_t isz = 0; FILE *im = open_memstream(&ib, &isz);
            if (im) { korb_fprint_inspect(c, im, slots[0]); fclose(im); }   /* parked above: the #to_int calls may have moved it */
            RESULT rr = korb_raise(c, slots, KORB_E_RANGE, 0, "%s out of range", ib ? ib : "");
            free(ib);
            return rr;
        }
        {   /* ary_subseq_len against the current length: #to_int may have shrunk self */
            const korb_sword_t cur = SELF_ARY->len;
            if (beg > cur) slen = -1;
            else if (beg + slen > cur) slen = cur - beg;
        }
        if (slen <= 0) return korb_ary_new(c, slots, 0);
        /* ary_make_partial_step: a step at least as long as the slice yields just
         * the first element; a too-negative step is clamped to the slice length. */
        const korb_sword_t orig = slen;
        if (s > 0 && s >= slen) {
            slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[beg];
            slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));
            CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]));
            return RESULT_OK(slots[1]);
        }
        if (s < 0 && s < -slen) s = -slen;
        const korb_sword_t us = (s < 0) ? -s : s;
        const korb_sword_t cnt = (slen + us - 1) / us;
        korb_sword_t j = beg + ((s > 0) ? 0 : orig - 1);
        slots[0] = UNWRAP(korb_ary_new(c, slots, (uint32_t)cnt));   /* result (rooted) */
        korb_ref out = KORB_REF_AT(&slots[0]);
        for (korb_sword_t k = 0; k < cnt; k++, j += s) {
            slots[1] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[j];   /* re-read self: push GCs */
            CHECK(korb_ary_push_val(c, slots + 2, out, slots[1]));
        }
        return RESULT_OK(KORB_REF_GET(out));
    }
    if (KORB_SLICE_LEN(a) == 1 && !FIXNUM_P(i0)) {                 /* a[duck_range] */
        slots[0] = UNWRAP(korb_duck_range(c, slots, i0));
        if (slots[0] != KORB_NIL) return korb_m_ary_aref(c, slots + 1, self, KORB_SLICE_MAKE(slots, 1));
        i0 = KORB_SLICE_GET(a, 0);                       /* the duck-range probe dispatched */
    }
    korb_sword_t i;
    if (UNLIKELY(!korb_to_index(i0, &i))) {
        if (KORB_INTEGER_P(i0)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        if (KORB_FLOAT_P(i0)) { char fb[40]; korb_float_range_str(korb_float_val(i0), fb, sizeof fb);
                                return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", fb); }
        RESULT cr = korb_coerce_to_int(c, slots, &i0);     /* coerce via #to_int */
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(i0, &i)) {
            if (KORB_INTEGER_P(i0)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        if (KORB_FLOAT_P(i0)) { char fb[40]; korb_float_range_str(korb_float_val(i0), fb, sizeof fb);
                                return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", fb); }
            return korb_raise_no_int(c, slots, i0);
        }
        n = SELF_ARY->len;                                 /* re-read after dispatch */
    }
    if (i < 0) i += n;
    if (KORB_SLICE_LEN(a) >= 2) {                          /* a[start, len] → subarray */
        korb_value lv = KORB_SLICE_GET(a, 1);
        korb_sword_t len;
        if (UNLIKELY(!korb_to_index(lv, &len))) {
            if (KORB_INTEGER_P(lv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
            if (KORB_FLOAT_P(lv)) { char fb[40]; korb_float_range_str(korb_float_val(lv), fb, sizeof fb);
                                    return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", fb); }
            RESULT cr = korb_coerce_to_int(c, slots, &lv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(lv, &len)) {
            if (KORB_INTEGER_P(lv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
            if (KORB_FLOAT_P(lv)) { char fb[40]; korb_float_range_str(korb_float_val(lv), fb, sizeof fb);
                                    return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", fb); }
            return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
        }
            n = SELF_ARY->len;
        }
        if (len < 0 || i < 0 || i > (korb_sword_t)n) return RESULT_OK(KORB_NIL);
        if (len > (korb_sword_t)n - i) len = (korb_sword_t)n - i;   /* i + len overflowed at len = 2**63-1 */
        return korb_ary_subseq_ro(c, slots, self, (uint32_t)i, (uint32_t)len);
    }
    if (i < 0 || (uintptr_t)i >= (uintptr_t)n) return RESULT_OK(KORB_NIL);
    return RESULT_OK(korb_ary_ptr(SELF_ARY)[i]);
}
/* Array#at takes only an Integer: a Range / step is a TypeError (unlike #[]) */
static RESULT korb_m_ary_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value i0 = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(KORB_RANGE_P(i0))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Range into Integer");
    if (UNLIKELY(KORB_ARITHSEQ_P(i0))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Enumerator::ArithmeticSequence into Integer");
    return korb_m_ary_aref(c, slots, self, a);
}

/* Replace self[start, dellen) with valref (spliced if Array, else single element).
 * `valref` must be a rooted slot. Returns the replacement value. */
static RESULT korb_ary_splice(CTX *c, korb_value *slots, korb_ref self, korb_sword_t start, korb_sword_t dellen, korb_ref valref) {
    korb_sword_t len = VAL2ARY(KORB_REF_GET(self))->len;
    const korb_sword_t start0 = start;
    if (start < 0) start += len;
    if (UNLIKELY(start < 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too small for array; minimum: %ld", (long)start0, (long)-len);   /* CRuby prints -len, so an empty Array says 0 */
    if (UNLIKELY(start >= (korb_sword_t)INT32_MAX)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too big", (long)start);   /* before start + n can overflow */
    if (dellen < 0) dellen = 0;
    if (dellen > len) dellen = len;                    /* a[i, 2**63-1]: start + dellen below must not overflow (start < INT32_MAX here) */
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* the callers' coercions ran Ruby since their check (rb_ary_modify) */
    bool splat = KORB_ARRAY_P(KORB_REF_GET(valref));
    /* fast path: same-length in-range replacement (a[i, n] = n-elem array, or a[i]=v).
     * No length change → overwrite in place: O(n), no temp array, no full rebuild.
     * Hot in optcarrot (`@bg_pixels[x, 8] = lut_entry` per tile). */
    const korb_sword_t repl = splat ? (korb_sword_t)VAL2ARY(KORB_REF_GET(valref))->len : 1;
    if (start <= len && start + dellen <= len && repl == dellen &&
        KORB_REF_GET(self) != KORB_REF_GET(valref)) {   /* in-place; aliasing → slow path */
        if (splat) {
            void *const dit = korb_ary_owner(VAL2ARY(KORB_REF_GET(self))); korb_value *const dit_d = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)));
            ARO_STORE_BULK(c, dit, dit_d + start,
                           korb_ary_ptr(VAL2ARY(KORB_REF_GET(valref))), (size_t)repl);
        } else {
            korb_ary_store_at(c, KORB_REF_GET(self), (uint32_t)start, KORB_REF_GET(valref));
        }
        return RESULT_OK(KORB_REF_GET(valref));
    }
    if (KORB_REF_GET(self) != KORB_REF_GET(valref)) {   /* in place: grow, shift the tail, pad, copy */
        const korb_sword_t eff_del = start >= len ? 0 : (start + dellen > len ? len - start : dellen);
        const korb_sword_t nlen = (start > len ? start : len) - eff_del + repl;
        if (UNLIKELY(nlen > (korb_sword_t)INT32_MAX))
            return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too big", (long)start);
        if (nlen > len) CHECK(korb_ary_ensure(c, slots, self, (uint32_t)(nlen - len)));
        KorbArray *const a = VAL2ARY(KORB_REF_GET(self));
        void *const it = korb_ary_owner(a); korb_value *const it_d = korb_ary_ptr(a);
        korb_value *const d = it_d;
        const korb_sword_t from = start + eff_del, to = start + repl, tail = len - from;
        if (tail > 0 && from != to) {                     /* move the kept tail (overlap-safe direction) */
            /* EXPERIMENT ARYSUBSEQ: a right shift loses no value (SATB-safe), so one memmove + one holder barrier
             * (hexapdf `rest[0..i] = items`: 738 shifts of ~113k elements an iteration) */
            if (to > from) { memmove((void *)(uintptr_t)&d[to], &d[from], (size_t)tail * sizeof(korb_value)); ARO_WB_HOLDER(c, it); }
            else           for (korb_sword_t k = 0; k < tail; k++)      ARO_STORE(c, it, &d[to + k], d[from + k]);
        }
        for (korb_sword_t k = len; k < start; k++) ARO_STORE(c, it, &d[k], KORB_NIL);   /* gap past the end */
        if (splat) {
            const KorbArray *const v = VAL2ARY(KORB_REF_GET(valref));
            for (korb_sword_t k = 0; k < repl; k++) ARO_STORE(c, it, &d[start + k], korb_ary_ptr(v)[k]);
        } else {
            ARO_STORE(c, it, &d[start], KORB_REF_GET(valref));
        }
        for (korb_sword_t k = nlen; k < len; k++) ARO_STORE(c, it, &d[k], KORB_NIL);   /* vacated tail */
        a->len = (uint32_t)nlen;
        return RESULT_OK(KORB_REF_GET(valref));
    }
    /* self spliced into itself: build the new sequence in a temp array (rooted), then copy back */
    slots[0] = UNWRAP(korb_ary_new(c, slots, 8));
    korb_ref tmp = KORB_REF_AT(&slots[0]);
    for (korb_sword_t i = 0; i < start; i++) {
        korb_value e = (i < len) ? korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i] : KORB_NIL;   /* pad gap with nil */
        CHECK(korb_ary_push_val(c, slots + 1, tmp, e));
    }
    if (splat) {
        uint32_t vn = VAL2ARY(KORB_REF_GET(valref))->len;
        for (uint32_t j = 0; j < vn; j++) {
            korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(valref)))[j];
            CHECK(korb_ary_push_val(c, slots + 1, tmp, e));
        }
    } else {
        CHECK(korb_ary_push_val(c, slots + 1, tmp, KORB_REF_GET(valref)));
    }
    for (korb_sword_t i = start + dellen; i < len; i++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        CHECK(korb_ary_push_val(c, slots + 1, tmp, e));
    }
    /* overwrite self with tmp */
    VAL2ARY(KORB_REF_GET(self))->len = 0;
    uint32_t tn = VAL2ARY(KORB_REF_GET(tmp))->len;
    for (uint32_t j = 0; j < tn; j++) {
        korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(tmp)))[j];
        CHECK(korb_ary_push_val(c, slots + 1, self, e));
    }
    return RESULT_OK(KORB_REF_GET(valref));
}
/* Coerce an index arg to an korb_sword_t, dispatching #to_int (may GC); TypeError otherwise. */
static RESULT korb_index_coerce(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out) {
    if (korb_to_index(v, out)) return RESULT_OK(KORB_TRUE);
    if (UNLIKELY(KORB_BIGNUM_P(v)))                   /* a real Integer, just past `long` (CRuby: RangeError) */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    korb_value cv = v;
    RESULT ci = korb_coerce_to_int(c, slots, &cv);
    if (UNLIKELY(ci.state != KORB_NORMAL)) return ci;
    if (ci.value == KORB_TRUE && korb_to_index(cv, out)) return RESULT_OK(KORB_TRUE);
    if (UNLIKELY(ci.value == KORB_TRUE && KORB_BIGNUM_P(cv)))
        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    return korb_raise_no_int(c, slots, cv);            /* cv: re-read by the coercion (v is stale after it) */
}
/* The rhs of a multi-element `a[i, n] = rhs` / `a[r] = rhs`: an Array is spread;
 * a #to_ary object (respond_to?/method_missing-aware) spreads its result; any
 * other value is stored as one element.  Leaves the (rooted) rhs in slots[0]. */
static RESULT korb_ary_aset_rhs(CTX *c, korb_value *slots, korb_value rhs) {
    slots[0] = rhs;
    if (KORB_ARRAY_P(rhs) || !KORB_OBJECT_P(rhs)) return RESULT_OK(rhs);
    korb_value cv = rhs;
    const RESULT cr = korb_check_funcall(c, slots + 1, &cv, korb_intern_lit(c->vm, "to_ary", 6));
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    if (cr.value == KORB_FALSE || cv == KORB_NIL) return RESULT_OK(slots[0]);   /* not convertible → one element */
    if (UNLIKELY(!KORB_ARRAY_P(cv)))
        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into Array (%s#to_ary gives %s)", korb_coerce_name(c, slots[0]), korb_coerce_name(c, slots[0]), korb_coerce_name(c, cv));
    slots[0] = cv;
    return RESULT_OK(cv);
}
static RESULT korb_m_ary_aset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 2, 3);   /* rb_ary_aset: arity before the frozen check */
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    korb_value iv = KORB_SLICE_GET(a, 0);
    if (KORB_SLICE_LEN(a) >= 3) {                        /* a[start, len] = val */
        korb_sword_t start, dellen;
        CHECK(korb_index_coerce(c, slots, iv, &start));
        CHECK(korb_index_coerce(c, slots, KORB_SLICE_GET(a, 1), &dellen));
        if (UNLIKELY(dellen < 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "negative length (%ld)", (long)dellen);
        CHECK(korb_ary_aset_rhs(c, slots, KORB_SLICE_GET(a, 2)));   /* → slots[0] */
        return korb_ary_splice(c, slots + 1, self, start, dellen, KORB_REF_AT(&slots[0]));
    }
    if (!FIXNUM_P(iv) && !KORB_RANGE_P(iv)) {             /* a[duck_range] = val */
        slots[0] = UNWRAP(korb_duck_range(c, slots, iv));
        if (slots[0] != KORB_NIL) { slots[1] = KORB_SLICE_GET(a, 1); return korb_m_ary_aset(c, slots + 2, self, KORB_SLICE_MAKE(slots, 2)); }
        iv = KORB_SLICE_GET(a, 0);                       /* the duck-range probe dispatched */
    }
    if (KORB_RANGE_P(iv)) {                               /* a[b..e] = val (incl. beginless/endless) */
        const KorbRange *r = VAL2RANGE(iv);
        const bool beginless = (r->rbegin == KORB_NIL);
        const bool endless   = (r->rend   == KORB_NIL);
        const bool excl      = (r->exclude_end != 0);      /* capture before any #to_int GC (r may move) */
        const korb_sword_t len = VAL2ARY(KORB_REF_GET(self))->len;
        korb_sword_t b, e;
        if (beginless) b = 0;
        else CHECK(korb_index_coerce(c, slots, r->rbegin, &b));
        const korb_sword_t braw = b;                           /* original begin (for the out-of-range message) */
        if (endless) e = len;
        else CHECK(korb_index_coerce(c, slots, VAL2RANGE(KORB_SLICE_GET(a, 0))->rend, &e));   /* the begin's #to_int may have moved r */
        const korb_sword_t eraw = e;
        if (b < 0) b += len;
        if (UNLIKELY(b < 0)) {                              /* begin below the array start → RangeError */
            if (endless) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld.. out of range", (long)braw);
            return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld%s%ld out of range", (long)braw, excl ? "..." : "..", (long)eraw);
        }
        if (!endless && e < 0) e += len;
        if (e > len) e = len;                               /* a[1..2**63-1] = x: last - b + 1 would overflow */
        else if (e < -1) e = -1;
        korb_sword_t last = (endless || excl) ? e - 1 : e, dellen = last - b + 1;
        if (dellen < 0) dellen = 0;
        CHECK(korb_ary_aset_rhs(c, slots, KORB_SLICE_GET(a, 1)));   /* → slots[0] */
        return korb_ary_splice(c, slots + 1, self, b, dellen, KORB_REF_AT(&slots[0]));
    }
    korb_sword_t i;
    CHECK(korb_index_coerce(c, slots, iv, &i));          /* may GC (via #to_int) → read ary after */
    if (UNLIKELY(!FIXNUM_P(iv))) KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* #to_int ran Ruby (rb_ary_modify) */
    KorbArray *ary = SELF_ARY;
    const korb_sword_t i0 = i;
    if (i < 0) i += ary->len;
    if (UNLIKELY(i < 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too small for array; minimum: %ld", (long)i0, -(long)ary->len);
    if (UNLIKELY(i >= (korb_sword_t)INT32_MAX)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too big", (long)i);   /* koruby's array length is 32-bit */
    if ((uint32_t)i >= ary->len) {
        CHECK(korb_ary_ensure(c, slots, self, (uint32_t)i + 1 - ary->len));
        ary = SELF_ARY;                                  /* re-read after grow GC */
        for (uint32_t k = ary->len; k <= (uint32_t)i; k++) ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[k], KORB_NIL);
        ary->len = (uint32_t)i + 1;
    }
    korb_value val = KORB_SLICE_GET(a, 1);                    /* re-read (rooted) after GC */
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
    ARO_STORE(c, it, &it_d[i], val);
    return RESULT_OK(val);
}

/* slice!: remove and return element (single index) or subarray (range/start,len). */
static RESULT korb_m_ary_slice_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* CRuby raises FrozenError upfront */
    korb_value iv = KORB_SLICE_GET(a, 0);
    korb_sword_t n = VAL2ARY(KORB_REF_GET(self))->len;
    korb_sword_t start, dellen; bool subseq_form = false;
    if (KORB_RANGE_P(iv)) {
        slots[0] = iv;                                     /* root the Range across #to_int dispatch */
        const bool beginless = (VAL2RANGE(slots[0])->rbegin == KORB_NIL);
        const bool endless   = (VAL2RANGE(slots[0])->rend   == KORB_NIL);
        const bool excl      = (VAL2RANGE(slots[0])->exclude_end != 0);
        korb_sword_t b, e;
        if (beginless) b = 0;
        else CHECK(korb_index_coerce(c, slots + 1, VAL2RANGE(slots[0])->rbegin, &b));
        if (endless) e = n;
        else CHECK(korb_index_coerce(c, slots + 1, VAL2RANGE(slots[0])->rend, &e));
        n = VAL2ARY(KORB_REF_GET(self))->len;             /* re-read after any #to_int GC */
        if (endless) e = n;
        if (b < 0) b += n;
        if (!endless && e < 0) e += n;
        if (e > (korb_sword_t)n) e = (korb_sword_t)n;      /* slice!(1..2**63-1): last - b + 1 would overflow */
        else if (e < -1) e = -1;
        korb_sword_t last = (endless || excl) ? e - 1 : e;
        start = b; dellen = last - b + 1; if (dellen < 0) dellen = 0;
        subseq_form = true;
    } else if (KORB_SLICE_LEN(a) >= 2) {
        if (UNLIKELY(!korb_to_index(iv, &start))) {        /* coerce start via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots, &iv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(iv, &start)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
        }
        korb_value lv = KORB_SLICE_GET(a, 1);              /* after the start's #to_int (it may have moved) */
        if (UNLIKELY(!korb_to_index(lv, &dellen))) {       /* coerce length via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots, &lv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(lv, &dellen)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
        }
        n = VAL2ARY(KORB_REF_GET(self))->len;             /* re-read after any dispatch */
        if (UNLIKELY(dellen < 0)) return RESULT_OK(KORB_NIL);   /* (start, negative len) → nil */
        if (start < 0) start += n;
        subseq_form = true;
    } else {
        if (UNLIKELY(!korb_to_index(iv, &start))) {        /* coerce index via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots, &iv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(iv, &start)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
            n = VAL2ARY(KORB_REF_GET(self))->len;
        }
        if (start < 0) start += n;
        if (start < 0 || start >= n) return RESULT_OK(KORB_NIL);
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[start];   /* removed elem */
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));              /* empty replacement */
        CHECK(korb_ary_splice(c, slots + 2, self, start, 1, KORB_REF_AT(&slots[1])));
        return RESULT_OK(slots[0]);
    }
    if (start < 0 || start > n) return RESULT_OK(KORB_NIL);
    if (dellen < 0) dellen = 0;
    if (dellen > n - start) dellen = n - start;      /* start + dellen overflowed at dellen = 2**63-1 */
    slots[0] = UNWRAP(korb_ary_subseq(c, slots, self, (uint32_t)start, (uint32_t)dellen));
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));
    CHECK(korb_ary_splice(c, slots + 2, self, start, dellen, KORB_REF_AT(&slots[1])));
    (void)subseq_form;
    return RESULT_OK(slots[0]);
}

static RESULT korb_m_ary_ltlt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    CHECK(korb_ary_push_val(c, slots, self, KORB_SLICE_GET(a, 0)));
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_ary_push(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    uint32_t n = KORB_SLICE_LEN(a);
    for (uint32_t i = 0; i < n; i++)
        CHECK(korb_ary_push_val(c, slots, self, KORB_SLICE_GET(a, i)));   /* slice rooted across grow */
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_ary_pop(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    if (KORB_SLICE_LEN(a) >= 1) {                    /* pop(n): remove & return last n as array */
        korb_sword_t n;
        korb_value nv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_to_index(nv, &n))) {       /* coerce the count via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots, &nv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(nv, &n)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
        }
        if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative array size");
        if (n > (korb_sword_t)SELF_ARY->len) n = (korb_sword_t)SELF_ARY->len;   /* clamp before narrowing */
        const uint32_t take = (uint32_t)n;
        uint32_t start = SELF_ARY->len - take;
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, take)));
        for (uint32_t i = 0; i < take; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(SELF_ARY)[start + i]));
        KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* #to_int ran Ruby (rb_ary_modify) */
        KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        for (uint32_t i = start; i < ary->len; i++) ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[i], KORB_NIL);
        ary->len = start;
        return RESULT_OK(KORB_REF_GET(dst));
    }
    (void)slots;
    KorbArray *ary = SELF_ARY;
    if (ary->len == 0) return RESULT_OK(KORB_NIL);
    ary->len--;
    korb_value v = korb_ary_ptr(ary)[ary->len];
    ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[ary->len], KORB_NIL); /* drop the reference (nil needs no WB) */
    return RESULT_OK(v);
}

/* korb_value_eq/_eql compare the value types structurally but have no case for
 * Regexp / Exception / MatchData / Proc / …, where they simply answer "not
 * equal".  Those elements must go through a real #== (#eql?) dispatch before an
 * array may be called unequal.  Only the not-equal path consults this. */
static inline bool korb_eq_opaque(korb_value v) {
    if (!AROH_IS_GC_OBJECT(v)) return false;              /* fixnum / symbol / flonum / singleton */
    switch (KORB_OBJ_TYPE(v)) {
      case KORB_OBJ_STRING:   case KORB_OBJ_ARRAY:  case KORB_OBJ_HASH:
      case KORB_OBJ_RANGE:    case KORB_OBJ_FLOAT:  case KORB_OBJ_RATIONAL:
      case KORB_OBJ_COMPLEX:  case KORB_OBJ_SET:    case KORB_OBJ_BIGNUM:
      case KORB_OBJ_OBJECT:
        return false;
      default:
        return true;
    }
}

/* CRuby's rb_respond_to: a *public* check that hands #respond_to? the name only.
 * korb_responds_to_coerce_p passes the include_all flag too, which an
 * `expects(:respond_to?).with(:to_ary)` stub (mspec's mocks) does not match. */
static bool korb_ary_respond_to_pub(CTX *c, korb_value *slots, korb_value *selfp, uint32_t mid) {
    const bool has = korb_responds_to(c, *selfp, mid);
    if (has && LIKELY(!KORB_OBJECT_P(*selfp))) return true;
    const korb_value dcls = korb_dispatch_class(c, *selfp);
    if (!KORB_CLASS_P(dcls)) return has;
    if (has && !korb_respond_to_overridden_p(c->vm, dcls)) return true;   /* rb_respond_to asks an overridden #respond_to? even when the method exists */
    korb_value rtm_def = KORB_NIL;   /* a #respond_to_missing? override answers too (rb_respond_to; a proxy's to_ary: bindata) */
    const bool has_rtm = korb_find_method_c(c->vm, dcls, c->vm->mid_respond_to_missing, &rtm_def) != NULL &&
                         rtm_def != korb_const_get(c->vm, korb_intern_lit(c->vm, "Kernel", 6));
    if (!korb_respond_to_overridden_p(c->vm, dcls) && !has_rtm) return false;   /* the default #respond_to? already said no */
    slots[0] = *selfp; slots[1] = ID2SYM(mid);
    const RESULT r = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "respond_to?", 11), 0, 1, NULL, NULL, NULL);
    *selfp = slots[0];                                    /* writeback: the dispatch may have moved it */
    return r.state == KORB_NORMAL && KORB_TRUTHY(r.value);
}
/* Array#== — same length, elements compared with #== (object/array/hash elements
 * dispatch, so user == and nested value-equality are honoured; korb_value_eq alone
 * cannot dispatch without a CTX). */
/* A C method that recurses through element #== / #eql? runs no Ruby frame, so it checks the stacks itself */
#define KORB_ARY_RECUR_GUARD(c, slots) do { \
        if (UNLIKELY(KORB_STACK_ADDR() < (c)->cstack_limit || (slots) + 64 > (c)->slots_limit)) \
            return korb_raise((c), (slots), KORB_E_SYSSTACK, 0, "stack level too deep"); } while (0)
static RESULT korb_m_ary_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value other = KORB_SLICE_GET(a, 0);
    if (KORB_REF_GET(self) == other) return RESULT_OK(KORB_TRUE);
    if (!KORB_ARRAY_P(other)) {                            /* Array-like (responds to #to_ary) → delegate other == self */
        korb_value o = other;
        if (korb_ary_respond_to_pub(c, slots, &o, korb_intern_lit(c->vm, "to_ary", 6))) {   /* any receiver: a class, a String reopened, … (rb_respond_to) */
            slots[0] = o; slots[1] = KORB_REF_GET(self);
            return korb_send_impl(c, slots + 2, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
        }
        return RESULT_OK(KORB_FALSE);
    }
    if (VAL2ARY(KORB_REF_GET(self))->len != VAL2ARY(other)->len) return RESULT_OK(KORB_FALSE);
    if (VAL2ARY(KORB_REF_GET(self))->head.flags & KORB_FL_JOIN_VISITING) return RESULT_OK(KORB_TRUE);   /* recursive: CRuby assumes equal */
    KORB_ARY_RECUR_GUARD(c, slots);
    slots[0] = KORB_REF_GET(self); slots[1] = other;     /* root both across element == dispatch */
    uint32_t n = VAL2ARY(slots[0])->len;
    VAL2ARY(slots[0])->head.flags |= KORB_FL_JOIN_VISITING;
    korb_value result = KORB_TRUE;
    const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
    for (uint32_t i = 0; i < n; i++) {
        const korb_value v = korb_ary_ptr(VAL2ARY(slots[0]))[i], v2 = korb_ary_ptr(VAL2ARY(slots[1]))[i];
        if (v == v2) continue;                                            /* rb_equal's identity shortcut ([NaN] == [NaN] is true) */
        if (korb_eq_send_p_(eqr, v, v2)) {   /* dispatch == (recurses for nested) */
            slots[2] = v; slots[3] = v2;
            RESULT r = korb_send_impl(c, slots + 4, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) { VAL2ARY(slots[0])->head.flags &= ~KORB_FL_JOIN_VISITING; return r; }
            if (!KORB_TRUTHY(r.value)) { result = KORB_FALSE; break; }
            n = VAL2ARY(slots[0])->len;                  /* the element's method may resize either array */
            if (n != VAL2ARY(slots[1])->len) { result = KORB_FALSE; break; }
        } else if (!korb_value_eq(v, v2)) {
            if (!korb_eq_opaque(v) && !korb_eq_opaque(v2)) { result = KORB_FALSE; break; }
            slots[2] = v; slots[3] = v2;
            RESULT r = korb_send_impl(c, slots + 4, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) { VAL2ARY(slots[0])->head.flags &= ~KORB_FL_JOIN_VISITING; return r; }
            if (!KORB_TRUTHY(r.value)) { result = KORB_FALSE; break; }
            n = VAL2ARY(slots[0])->len;                  /* the element's method may resize either array */
            if (n != VAL2ARY(slots[1])->len) { result = KORB_FALSE; break; }
        }
    }
    VAL2ARY(slots[0])->head.flags &= ~KORB_FL_JOIN_VISITING;   /* re-deref: dispatch may have moved self */
    return RESULT_OK(result);
}
/* Array#eql? — same length, elements compared with #eql? (type-strict: 1 ≠ 1.0).
 * Object/array/hash elements dispatch #eql?; primitives use korb_value_eql. */
static RESULT korb_m_ary_eql(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value other = KORB_SLICE_GET(a, 0);
    if (KORB_REF_GET(self) == other) return RESULT_OK(KORB_TRUE);
    if (!KORB_ARRAY_P(other)) return RESULT_OK(KORB_FALSE);
    if (VAL2ARY(KORB_REF_GET(self))->len != VAL2ARY(other)->len) return RESULT_OK(KORB_FALSE);
    if (VAL2ARY(KORB_REF_GET(self))->head.flags & KORB_FL_JOIN_VISITING) return RESULT_OK(KORB_TRUE);   /* recursive */
    KORB_ARY_RECUR_GUARD(c, slots);
    slots[0] = KORB_REF_GET(self); slots[1] = other;
    const uint32_t mid_eql = korb_intern_lit(c->vm, "eql?", 4);
    uint32_t n = VAL2ARY(slots[0])->len;
    VAL2ARY(slots[0])->head.flags |= KORB_FL_JOIN_VISITING;
    korb_value result = KORB_TRUE;
    for (uint32_t i = 0; i < n; i++) {
        const korb_value v = korb_ary_ptr(VAL2ARY(slots[0]))[i], v2 = korb_ary_ptr(VAL2ARY(slots[1]))[i];
        if (v == v2) continue;                           /* rb_eql: the same object is eql? (a shared NaN) */
        if (korb_eq_needs_send(v) || korb_eq_needs_send(v2)) {
            slots[2] = v; slots[3] = v2;
            RESULT r = korb_send_impl(c, slots + 4, mid_eql, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) { VAL2ARY(slots[0])->head.flags &= ~KORB_FL_JOIN_VISITING; return r; }
            if (!KORB_TRUTHY(r.value)) { result = KORB_FALSE; break; }
            n = VAL2ARY(slots[0])->len;                  /* the element's method may resize either array */
            if (n != VAL2ARY(slots[1])->len) { result = KORB_FALSE; break; }
        } else if (!korb_value_eql(v, v2)) {
            if (!korb_eq_opaque(v) && !korb_eq_opaque(v2)) { result = KORB_FALSE; break; }
            slots[2] = v; slots[3] = v2;
            RESULT r = korb_send_impl(c, slots + 4, mid_eql, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) { VAL2ARY(slots[0])->head.flags &= ~KORB_FL_JOIN_VISITING; return r; }
            if (!KORB_TRUTHY(r.value)) { result = KORB_FALSE; break; }
            n = VAL2ARY(slots[0])->len;                  /* the element's method may resize either array */
            if (n != VAL2ARY(slots[1])->len) { result = KORB_FALSE; break; }
        }
    }
    VAL2ARY(slots[0])->head.flags &= ~KORB_FL_JOIN_VISITING;
    if (result == KORB_FALSE) return RESULT_OK(KORB_FALSE);
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_m_ary_include(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = KORB_SLICE_GET(a, 0);                    /* needle (root across element == dispatches) */
    const uint32_t n = VAL2ARY(KORB_REF_GET(self))->len;
    const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
    for (uint32_t i = 0; i < n; i++) {
        const korb_value e = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* re-read each iter */
        if (e == slots[0]) return RESULT_OK(KORB_TRUE);     /* identity short-circuit (CRuby rb_equal; catches NaN's own bits) */
        if (korb_eq_send_p_(eqr, e, slots[0])) {  /* user == → dispatch (element == needle) */
            slots[1] = e; slots[2] = slots[0];
            RESULT r = korb_send_impl(c, slots + 3, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) return RESULT_OK(KORB_TRUE);
        } else if (korb_value_eq(e, slots[0])) {
            return RESULT_OK(KORB_TRUE);
        }
    }
    return RESULT_OK(KORB_FALSE);
}

static RESULT korb_m_ary_reverse(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    uint32_t n = SELF_ARY->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n)));
    for (uint32_t i = 0; i < n; i++) {
        korb_value elem = korb_ary_ptr(SELF_ARY)[n - 1 - i];   /* push_val roots elem before any GC */
        CHECK(korb_ary_push_val(c, slots, dst, elem));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_ary_plus(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value ov = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_ARRAY_P(ov))) {                   /* coerce the operand via #to_ary (self is a korb_ref) */
        RESULT cr = korb_coerce_to_ary(c, slots, &ov);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        slots[0] = ov;
        return korb_ary_plus_ref(c, slots + 1, self, KORB_REF_AT(&slots[0]));
    }
    return korb_ary_plus_ref(c, slots, self, KORB_SLICE_REF(a, 0));
}
static RESULT korb_m_ary_mul(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_mul_slow(c, slots, self, KORB_SLICE_GET(a, 0), 0);   /* n→repeat, String→join */
}
static RESULT korb_m_str_mul(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_mul_slow(c, slots, self, KORB_SLICE_GET(a, 0), 0);   /* String * n → repeat */
}
static RESULT korb_m_str_plus(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_plus_slow(c, slots, self, KORB_SLICE_GET(a, 0), 0);  /* String + String → concat */
}

/* ---- yielding methods (drive a block) ------------------------------------ */

static RESULT korb_enum_new(CTX *c, korb_value *slots, korb_value vals, korb_value desc);
static RESULT korb_enum_desc(CTX *c, korb_value *slots, korb_value recv, const char *meth);
static RESULT korb_enum_desc_args(CTX *c, korb_value *slots, korb_value recv, const char *meth, korb_slice args);
static RESULT korb_m_ary_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) {                              /* → Enumerator over the elements */
        slots[0] = UNWRAP(korb_enum_desc(c, slots, KORB_REF_GET(self), "each"));
        const RESULT er = korb_enum_new(c, slots + 1, KORB_REF_GET(self), slots[0]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));
    }
    return korb_ary_each_yield(c, slots, self, block, def_env, captured_self);
}

/* each_entry / each_with_index / Hash#reverse_each take *args for #each: no block → an Enumerator holding them, a block → #each's arity error */
static RESULT korb_each_args_cold(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const NODE *block, const char *name) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (block != NULL) return korb_raise_argc(c, slots, n, 0, 0);
    slots[0] = KORB_REF_GET(self);
    slots[1] = ID2SYM(korb_intern(c->vm, name, (uint32_t)strlen(name)));
    for (uint32_t i = 0; i < n; i++) slots[2 + i] = KORB_SLICE_GET(a, i);
    return korb_send(c, slots + 2 + n, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1 + n);
}
#define KORB_EACH_ARGS_COLD(name) \
    do { if (UNLIKELY(KORB_SLICE_LEN(a) != 0)) return korb_each_args_cold(c, slots, self, a, block, name); } while (0)
static RESULT korb_m_ary_reverse_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) {                                        /* no block → Enumerator over reversed elements */
        slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2ARY(KORB_REF_GET(self))->len));
        korb_ref rev = KORB_REF_AT(&slots[0]);
        for (int32_t k = (int32_t)VAL2ARY(KORB_REF_GET(self))->len - 1; k >= 0; k--)
            CHECK(korb_ary_push_val(c, slots + 1, rev, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[k]));
        slots[1] = UNWRAP(korb_enum_desc(c, slots + 1, KORB_REF_GET(self), "reverse_each"));
        const RESULT er = korb_enum_new(c, slots + 2, KORB_REF_GET(rev), slots[1]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));
    }
    uint32_t i = VAL2ARY(KORB_REF_GET(self))->len;
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots, &ys, block, def_env, captured_self));
    while (i > 0) {
        i--;
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) continue;                           /* shrunk during iteration */
        korb_value elem = korb_ary_ptr(ary)[i];
        RESULT r = korb_yseq_call(c, &ys, &elem, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* each_slice(n): consecutive n-element slices.  block → yield each slice (nil);
 * no block → an Enumerator over the slices.  The slices are pre-built into a
 * rooted array so yielding is GC-safe. */
static RESULT korb_m_ary_each_slice(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    korb_sword_t n;
    korb_value nv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!korb_to_index(nv, &n))) {              /* coerce the size via #to_int */
        RESULT cr = korb_coerce_to_int(c, slots, &nv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(nv, &n)) return korb_raise_no_int(c, slots, nv);
    }
    if (UNLIKELY(n <= 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid slice size");
    /* a window wider than the array is one slice of everything; clamp before
     * narrowing, or a 62-bit size truncates to 0 and the loop never advances */
    if (n > (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len) n = (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len;
    if (n <= 0) n = 1;
    /* slots[0]=out, slots[1]=captured_self (heap korb_value — must be rooted across the
     * slice-building allocs, else STRESS GC moves `main` and the later yield uses a
     * stale self), slots[2]=current slice, yield/scratch at slots+3. */
    slots[0] = UNWRAP(korb_ary_new(c, slots, 0));                 /* array of slices */
    slots[1] = KORB_CSELF_VAL(captured_self);
    korb_ref out = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i += (uint32_t)n) {
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, (uint32_t)n));   /* one slice; slots_top now covers [0..2] */
        korb_ref slice = KORB_REF_AT(&slots[2]);
        for (uint32_t j = 0; j < (uint32_t)n && i + j < VAL2ARY(KORB_REF_GET(self))->len; j++)
            CHECK(korb_ary_push_val(c, slots + 3, slice, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i + j]));
        CHECK(korb_ary_push_val(c, slots + 3, out, KORB_REF_GET(slice)));
    }
    if (block == NULL) {
        slots[2] = UNWRAP(korb_enum_desc_args(c, slots + 2, KORB_REF_GET(self), "each_slice", a));   /* CRuby shows the size: "…:each_slice(2)" */
        const RESULT er = korb_enum_new(c, slots + 3, KORB_REF_GET(out), slots[2]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));   /* self read after the alloc */
    }
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 3, &ys, block, def_env, &slots[1]));   /* rooted self */
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(out))->len; i++) {
        korb_value sl = korb_ary_ptr(VAL2ARY(KORB_REF_GET(out)))[i];
        RESULT r = korb_yseq_call(c, &ys, &sl, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));    /* Ruby 4.0: block form returns the receiver */
}
/* each_cons(n): overlapping n-element windows.  block → yield each (nil); no block
 * → Enumerator.  Windows pre-built into a rooted array (GC-safe yields). */
static RESULT korb_m_ary_each_cons(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    korb_sword_t n;
    korb_value nv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!korb_to_index(nv, &n))) {              /* coerce the size via #to_int */
        RESULT cr = korb_coerce_to_int(c, slots, &nv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(nv, &n)) return korb_raise_no_int(c, slots, nv);
    }
    if (UNLIKELY(n <= 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid size");
    if (n > (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len) n = (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len + 1;   /* clamp before narrowing: no window fits */
    slots[0] = UNWRAP(korb_ary_new(c, slots, 0));
    slots[1] = KORB_CSELF_VAL(captured_self);                                    /* rooted across the build allocs */
    korb_ref out = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i + (uint32_t)n <= VAL2ARY(KORB_REF_GET(self))->len; i++) {
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, (uint32_t)n));   /* one window */
        korb_ref win = KORB_REF_AT(&slots[2]);
        for (uint32_t j = 0; j < (uint32_t)n; j++)
            CHECK(korb_ary_push_val(c, slots + 3, win, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i + j]));
        CHECK(korb_ary_push_val(c, slots + 3, out, KORB_REF_GET(win)));
    }
    if (block == NULL) {
        slots[2] = UNWRAP(korb_enum_desc_args(c, slots + 2, KORB_REF_GET(self), "each_cons", a));   /* CRuby shows the size: "…:each_cons(2)" */
        const RESULT er = korb_enum_new(c, slots + 3, KORB_REF_GET(out), slots[2]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));   /* self read after the alloc */
    }
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(out))->len; i++) {
        korb_value w = korb_ary_ptr(VAL2ARY(KORB_REF_GET(out)))[i];
        RESULT r = korb_block_yield(c, slots + 3, block, def_env, &w, 1, &slots[1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));    /* Ruby 4.0: block form returns the receiver */
}
/* chunk_while { |prev, cur| } — split between elements where the block is false;
 * returns an Enumerator over the chunks.  Block yields each adjacent pair. */
static RESULT korb_enum_new(CTX *c, korb_value *slots, korb_value vals, korb_value desc);
static RESULT korb_enum_desc(CTX *c, korb_value *slots, korb_value recv, const char *meth);
/* shared engine: chunk_while closes a chunk where the block is FALSE; slice_when
 * closes where it is TRUE (slice_when = chunk_while with the predicate negated). */
static RESULT korb_ary_chunk_impl(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *captured_self, bool slice_when, const char *desc) {
    if (UNLIKELY(block == NULL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to create Proc object without a block");
    /* slots[0]=out (chunks), slots[1]=captured_self (root across yields/allocs),
     * slots[2]=current chunk, yield args + scratch at slots+3. */
    slots[0] = UNWRAP(korb_ary_new(c, slots, 0));
    slots[1] = KORB_CSELF_VAL(captured_self);
    korb_ref out = KORB_REF_AT(&slots[0]);
    uint32_t len = VAL2ARY(KORB_REF_GET(self))->len;
    if (len > 0) {
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 1));            /* current chunk */
        korb_ref cur = KORB_REF_AT(&slots[2]);
        CHECK(korb_ary_push_val(c, slots + 3, cur, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[0]));
        for (uint32_t i = 1; i < len; i++) {
            RESULT r = korb_block_yield2(c, slots + 3, block, def_env, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i - 1],
                                         korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i], &slots[1]);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            bool boundary = KORB_TRUTHY(r.value) ? slice_when : !slice_when;
            if (boundary) {                                         /* close chunk */
                CHECK(korb_ary_push_val(c, slots + 3, out, KORB_REF_GET(cur)));
                slots[2] = UNWRAP(korb_ary_new(c, slots + 3, 1));
                cur = KORB_REF_AT(&slots[2]);
            }
            CHECK(korb_ary_push_val(c, slots + 3, cur, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
        }
        CHECK(korb_ary_push_val(c, slots + 3, out, KORB_REF_GET(cur)));
    }
    slots[2] = UNWRAP(korb_enum_desc(c, slots + 2, KORB_REF_GET(self), desc));
    return korb_enum_new(c, slots + 3, KORB_REF_GET(out), slots[2]);
}
static RESULT korb_m_ary_chunk_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a; return korb_ary_chunk_impl(c, slots, self, block, def_env, captured_self, false, "chunk_while");
}
static RESULT korb_m_ary_slice_when(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a; return korb_ary_chunk_impl(c, slots, self, block, def_env, captured_self, true, "slice_when");
}
static RESULT korb_m_ary_each_wi(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_EACH_ARGS_COLD("each_with_index");
    if (block == NULL) {                              /* → Enumerator of [elem, index] pairs */
        slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2ARY(KORB_REF_GET(self))->len));
        korb_ref pairs = KORB_REF_AT(&slots[0]);
        for (uint32_t i = 0; ; i++) {
            const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
            if (i >= ary->len) break;
            slots[1] = korb_ary_ptr(ary)[i];
            slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), LONG2FIX(i)));
            korb_enum_mark_multi(slots[2]);                 /* [elem, i] keeps its arity for a 1-param block */
            CHECK(korb_ary_push_val(c, slots + 3, pairs, slots[2]));
        }
        slots[1] = UNWRAP(korb_enum_desc(c, slots + 1, KORB_REF_GET(self), "each_with_index"));
        const RESULT er = korb_enum_new(c, slots + 2, KORB_REF_GET(pairs), slots[1]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));
    }
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        korb_value argv[2] = { korb_ary_ptr(ary)[i], LONG2FIX(i) };
        RESULT r = korb_yseq_call(c, &ys, argv, 2);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_ary_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) {                              /* → Enumerator over the elements (for .with_index) */
        slots[0] = UNWRAP(korb_enum_desc(c, slots, KORB_REF_GET(self), "map"));
        return korb_enum_map_like(korb_enum_new(c, slots + 1, KORB_REF_GET(self), slots[0]));
    }
    uint32_t n0 = VAL2ARY(KORB_REF_GET(self))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n0)));  /* slots now past dst */
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (i >= ary->len) break;
        korb_value elem = korb_ary_ptr(ary)[i];
        RESULT r = korb_yseq_call(c, &ys, &elem, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK(korb_ary_push_val(c, slots, dst, r.value));      /* push roots r.value */
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_int_times(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    const bool big = KORB_BIGNUM_P(KORB_REF_GET(self));
    const bool neg = big ? korb_mp_sgn(VAL2BIG(KORB_REF_GET(self))->z) < 0 : FIX2LONG(KORB_REF_GET(self)) < 0;
    if (block == NULL && !big && FIX2LONG(KORB_REF_GET(self)) <= (1 << 20)) {   /* small: an Enumerator over a 0...n array (4x faster to drive than to_enum) */
        const korb_sword_t n = FIX2LONG(KORB_REF_GET(self));
        slots[0] = UNWRAP(korb_ary_new(c, slots, (uint32_t)(n > 0 ? n : 0)));
        korb_ref dst = KORB_REF_AT(&slots[0]);
        for (korb_sword_t i = 0; i < n; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(i)));
        slots[1] = UNWRAP(korb_enum_desc(c, slots + 1, KORB_REF_GET(self), "times"));
        const RESULT er = korb_enum_new(c, slots + 2, KORB_REF_GET(dst), slots[1]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));
    }
    if (block == NULL) {                              /* large: to_enum(:times), size max(self, 0) (int_dotimes_size), driven lazily */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "times", 5));
        slots[0] = UNWRAP(korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_enum", 7), 0, 1, NULL, NULL, NULL));
        slots[1] = neg ? LONG2FIX(0) : KORB_REF_GET(self);
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__set_size", 10), 0, 1);
    }
    if (neg) return RESULT_OK(KORB_REF_GET(self));
    const korb_sword_t n = big ? FIXNUM_MAX : FIX2LONG(KORB_REF_GET(self));   /* a positive Bignum count never ends: run the Fixnums */
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots, &ys, block, def_env, captured_self));
    for (korb_sword_t i = 0; i < n; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = korb_yseq_call(c, &ys, &iv, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* upto / downto past the Fixnum range (a Bignum receiver or limit): step with
 * Integer#+ / #- and test with #> / #< so the values widen into Bignums. */
static RESULT korb_int_iter_wide_x(CTX *c, korb_value *slots, korb_ref self, korb_value lim, NODE *block, korb_value *def_env, korb_value *cself,
                                   bool up, const char *meth, bool excl, bool want_ary) {
    struct korb_vm *const vm = c->vm;
    const uint32_t past = excl ? korb_intern(vm, up ? ">=" : "<=", 2) : korb_intern(vm, up ? ">" : "<", 1);
    const uint32_t step = korb_intern(vm, up ? "+" : "-", 1);
    slots[0] = KORB_REF_GET(self);                   /* i */
    slots[1] = lim;
    slots[2] = block == NULL ? UNWRAP(korb_ary_new(c, slots + 2, 8)) : KORB_NIL;
    for (;;) {
        slots[3] = slots[0]; slots[4] = slots[1];
        const korb_value done = UNWRAP(korb_send(c, slots + 5, past, 0, 1));
        if (KORB_TRUTHY(done)) break;
        if (block == NULL) CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        else CHECK(korb_block_yield(c, slots + 3, block, def_env, &slots[0], 1, cself));
        slots[3] = slots[0]; slots[4] = LONG2FIX(1);
        slots[0] = UNWRAP(korb_send(c, slots + 5, step, 0, 1));
    }
    if (block != NULL) return RESULT_OK(KORB_REF_GET(self));
    if (want_ary) return RESULT_OK(slots[2]);
    slots[3] = UNWRAP(korb_enum_desc_args(c, slots + 3, KORB_REF_GET(self), meth, KORB_SLICE_MAKE(&slots[1], 1)));
    return korb_enum_new(c, slots + 4, slots[2], slots[3]);
}
static RESULT korb_int_iter_wide(CTX *c, korb_value *slots, korb_ref self, korb_value lim, NODE *block, korb_value *def_env, korb_value *cself, bool up, const char *meth) {
    return korb_int_iter_wide_x(c, slots, self, lim, block, def_env, cself, up, meth, false, false);
}

/* up==true: self upto to (ascending); else downto (descending). */
static RESULT korb_int_iter(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool up, const char *meth) {
    korb_value lv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(c->basic_op_redefined) && block != NULL) {   /* a user's Integer#> / #<: numeric.rb's loop (until from > to) */
        slots[0] = KORB_REF_GET(self); slots[1] = lv; slots[2] = up ? KORB_TRUE : KORB_FALSE;
        return korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "__iter_generic", 14), 0, 2, block, def_env, cself);
    }
    if (UNLIKELY(!FIXNUM_P(KORB_REF_GET(self)) || KORB_BIGNUM_P(lv) ||
                 (KORB_FLOAT_P(lv) && isfinite(korb_float_val(lv)) && fabs(korb_float_val(lv)) >= 4.0e18)))
    {
        if (block == NULL && (KORB_INTEGER_P(lv) || KORB_FLOAT_P(lv))) {   /* 1.upto(2**70): streamed with #size, not materialized (it never ended) */
            slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth))); slots[2] = lv;
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__iter_enum_gen", 15), 0, 2);
        }
        if (block == NULL) {   /* a non-numeric limit: the Enumerator is fine, #size / #each raise (as for a Fixnum receiver) */
            slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth))); slots[2] = lv;
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__iter_enum_bad", 15), 0, 2);
        }
        return korb_int_iter_wide(c, slots, self, lv, block, def_env, cself, up, meth);
    }
    /* n.upto(Float::INFINITY) without a block → an endless Integer
     * ArithmeticSequence (begin=n, no end, step=+1); zip/first/take pull it
     * lazily by index without materializing.  (CRuby returns an Enumerator.) */
    if (block == NULL && up && KORB_FLOAT_P(lv) && isinf(korb_float_val(lv)) && korb_float_val(lv) > 0)
        return korb_arithseq_new(c, slots, KORB_REF_GET(self), KORB_NIL, LONG2FIX(1), 2, 0);
    korb_sword_t to, from = FIX2LONG(KORB_REF_GET(self));
    if (UNLIKELY(KORB_FLOAT_P(lv) && !isfinite(korb_float_val(lv)))) {   /* ±Infinity limit: endless one way, empty the other; NaN: endless (from > NaN is never true) */
        if (!isnan(korb_float_val(lv)) && (korb_float_val(lv) > 0) != up) to = up ? from - 1 : from + 1;
        else if (block == NULL) {
            slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth))); slots[2] = lv;
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__iter_enum_gen", 15), 0, 2);
        } else {
            for (korb_sword_t i = from; FIXABLE(i); i += up ? 1 : -1) {   /* the block is expected to break */
                korb_value iv = LONG2FIX(i);
                const RESULT r = korb_block_yield(c, slots, block, def_env, &iv, 1, cself);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            }
            return RESULT_OK(KORB_REF_GET(self));
        }
    } else if (LIKELY(FIXNUM_P(lv))) {
        to = FIX2LONG(lv);
    } else if (KORB_FLOAT_P(lv) && isfinite(korb_float_val(lv))) {   /* Float endpoint: floor (upto) / ceil (downto) */
        const double d = korb_float_val(lv);
        to = (korb_sword_t)(up ? floor(d) : ceil(d));
    } else {
        double d;
        if (korb_num_to_d(lv, &d)) to = (korb_sword_t)(up ? floor(d) : ceil(d));   /* Bignum/Rational endpoint */
        else if (block == NULL) {                       /* CRuby: the Enumerator is fine; #size / #each raise */
            slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth))); slots[2] = lv;
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__iter_enum_bad", 15), 0, 2);
        }
        else return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), lv, true);   /* non-numeric limit: CRuby blames the refused coerce */
    }
    if (block == NULL) {                              /* → Enumerator of the sequence */
        const korb_sword_t cnt = up ? to - from : from - to;
        if (UNLIKELY(cnt >= 65536)) {                 /* a long span streams through to_enum (biz: Week#downto) */
            slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth))); slots[2] = lv;
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__iter_enum_gen", 15), 0, 2);
        }
        slots[0] = UNWRAP(korb_ary_new(c, slots, 8));
        korb_ref dst = KORB_REF_AT(&slots[0]);
        if (up) for (korb_sword_t i = from; i <= to; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(i)));
        else    for (korb_sword_t i = from; i >= to; i--) CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(i)));
        korb_value lim = lv;
        slots[1] = UNWRAP(korb_enum_desc_args(c, slots + 1, KORB_REF_GET(self), meth, KORB_SLICE_MAKE(&lim, 1)));
        const RESULT er = korb_enum_new(c, slots + 2, KORB_REF_GET(dst), slots[1]);
        return korb_enum_each_like(c, er, KORB_REF_GET(self));   /* `.each {}` / `.with_index {}` give the receiver back, as times does */
    }
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots, &ys, block, def_env, cself));
    if (up) for (korb_sword_t i = from; i <= to; i++) { korb_value iv = LONG2FIX(i); RESULT r = korb_yseq_call(c, &ys, &iv, 1); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    else    for (korb_sword_t i = from; i >= to; i--) { korb_value iv = LONG2FIX(i); RESULT r = korb_yseq_call(c, &ys, &iv, 1); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_int_upto(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_int_iter(c, slots, self, a, block, def_env, cself, true, "upto"); }
static RESULT korb_m_int_downto(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_int_iter(c, slots, self, a, block, def_env, cself, false, "downto"); }

