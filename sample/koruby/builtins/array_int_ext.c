/* koruby — array_int_ext.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- more Array (query/mutate) + Integer (bit) methods ------------------- */

static RESULT korb_m_ary_unshift(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    uint32_t k = KORB_SLICE_LEN(a);
    if (k == 0) return RESULT_OK(KORB_REF_GET(self));
    {
        KorbArray *const a0 = VAL2ARY(KORB_REF_GET(self));
        if (a0->len + (size_t)k >= KORB_ARY_DEQUE_MIN && korb_ary_deque_ok(a0)) {   /* O(1) amortized: room at the front */
            CHECK(korb_ary_open_front(c, slots, self, k));
            KorbArray *const ad = VAL2ARY(KORB_REF_GET(self));
            korb_value *const d = korb_ary_ptr(ad);
            for (uint32_t i = 0; i < k; i++) ARO_STORE(c, ad, &d[i], KORB_SLICE_GET(a, i));
            return RESULT_OK(KORB_REF_GET(self));
        }
    }
    CHECK(korb_ary_ensure(c, slots, self, k));
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
    for (int32_t i = (int32_t)ary->len - 1; i >= 0; i--)        /* shift right by k */
        ARO_STORE(c, it, &it_d[i + k], it_d[i]);
    for (uint32_t i = 0; i < k; i++)
        ARO_STORE(c, it, &it_d[i], KORB_SLICE_GET(a, i));
    ary->len += k;
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_ary_shift(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    if (KORB_SLICE_LEN(a) >= 1) {                    /* shift(n): remove & return first n as array */
        korb_sword_t n;
        korb_value nv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_to_index(nv, &n))) {       /* coerce the count via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots, &nv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(nv, &n)) return korb_raise_no_int(c, slots, nv);
        }
        if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative array size");
        if (n > (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len) n = (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len;   /* clamp before narrowing */
        const uint32_t take = (uint32_t)n;
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, take)));
        for (uint32_t i = 0; i < take; i++)
            CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i]));
        KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* #to_int ran Ruby (rb_ary_modify) */
        KorbArray *ary2 = VAL2ARY(KORB_REF_GET(self));   /* now compact self in place */
        if (korb_ary_deque_ok(ary2)) { korb_ary_drop_front(c, ary2, take); return RESULT_OK(KORB_REF_GET(dst)); }
        void *const it2 = korb_ary_owner(ary2); korb_value *const it2_d = korb_ary_ptr(ary2);
        for (uint32_t i = take; i < ary2->len; i++) ARO_STORE(c, it2, &it2_d[i - take], it2_d[i]);
        for (uint32_t i = ary2->len - take; i < ary2->len; i++) ARO_STORE(c, it2, &it2_d[i], KORB_NIL);
        ary2->len -= take;
        return RESULT_OK(KORB_REF_GET(dst));
    }
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    if (ary->len == 0) return RESULT_OK(KORB_NIL);
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
    korb_value first = it_d[0];
    if (korb_ary_deque_ok(ary)) { korb_ary_drop_front(c, ary, 1); return RESULT_OK(first); }
    for (uint32_t i = 1; i < ary->len; i++) ARO_STORE(c, it, &it_d[i - 1], it_d[i]);
    ary->len--;
    ARO_STORE(c, it, &it_d[ary->len], KORB_NIL);
    return RESULT_OK(first);
}

/* assoc (idx 0) / rassoc (idx 1): find the sub-array whose [idx] == key */
static RESULT korb_ary_assoc(CTX *c, korb_value *slots, korb_ref self, korb_value key, uint32_t idx) {
    slots[0] = key;                                          /* root key across element == dispatches */
    const uint32_t to_ary = korb_intern_lit(c->vm, "to_ary", 6);
    const uint32_t n = VAL2ARY(KORB_REF_GET(self))->len;
    const bool eqr = KORB_EQ_REDEF(c);   /* read once: the loop calls out of line */
    for (uint32_t i = 0; i < n; i++) {
        slots[1] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* element (rooted; returned on match) */
        if (!KORB_ARRAY_P(slots[1])) {                       /* coerce a non-Array element via #to_ary */
            if (!KORB_CONV_CANDIDATE_C(c, slots[1]) || !korb_responds_to_coerce(c, slots + 2, slots[1], to_ary)) continue;
            RESULT cr = korb_send_impl(c, slots + 2, to_ary, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value == KORB_NIL) continue;
            if (UNLIKELY(!KORB_ARRAY_P(cr.value)))           /* rb_check_array_type: a non-nil non-Array is a TypeError */
                return korb_raise_conv_mismatch(c, slots + 2, slots[1], cr.value, "Array", "to_ary");
            slots[1] = cr.value;
        }
        if (VAL2ARY(slots[1])->len <= idx) continue;
        const korb_value el = korb_ary_ptr(VAL2ARY(slots[1]))[idx];
        if (korb_eq_send_p_(eqr, el, slots[0])) {  /* user == → dispatch (el == key) */
            slots[2] = el; slots[3] = slots[0];              /* recv, arg */
            RESULT r = korb_send_impl(c, slots + 4, c->vm->mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) return RESULT_OK(slots[1]);
        } else if (korb_value_eq(el, slots[0])) {
            return RESULT_OK(slots[1]);
        }
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_assoc(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_ary_assoc(c, slots, self, KORB_SLICE_GET(a, 0), 0); }
static RESULT korb_m_ary_rassoc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ary_assoc(c, slots, self, KORB_SLICE_GET(a, 0), 1); }

static RESULT korb_m_ary_fetch(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    const bool have_default = KORB_SLICE_LEN(a) >= 2;
    if (UNLIKELY(have_default && block != NULL)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "block supersedes default value argument"));
    slots[0] = KORB_SLICE_GET(a, 0);                     /* original index arg (rooted; yielded to the block as-is) */
    slots[1] = have_default ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    korb_sword_t i;
    if (UNLIKELY(!korb_to_index(slots[0], &i))) {         /* coerce a non-Integer index via #to_int */
        korb_value iv2 = slots[0];
        RESULT cr = korb_coerce_to_int(c, slots + 2, &iv2);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(iv2, &i)) return korb_raise_no_int(c, slots, iv2);
    }
    const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));  /* re-read after possible dispatch */
    korb_sword_t orig = i;
    if (i < 0) i += ary->len;
    if (i >= 0 && (uintptr_t)i < (uintptr_t)ary->len) return RESULT_OK(korb_ary_ptr(ary)[i]);   /* not (uint32_t)i: 2**32 read as 0 */
    if (block != NULL)                                    /* out of range: block yields the ORIGINAL arg (wins over a default) */
        return korb_block_yield(c, slots + 2, block, def_env, &slots[0], 1, cself);
    if (have_default) return RESULT_OK(slots[1]);
    return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld outside of array bounds: %ld...%u",
                      (long)orig, ary->len ? -(long)ary->len : 0L, ary->len);
}

/* Continue digging through a non-Hash/Array value: cur.dig(remaining keys) if it
 * defines #dig (e.g. a Struct or a user object), else TypeError. */
static RESULT korb_dig_dispatch(CTX *c, korb_value *slots, korb_value cur, korb_slice a, uint32_t k) {
    const uint32_t dig_id = korb_intern_lit(c->vm, "dig", 3);
    bool can = korb_responds_to(c, cur, dig_id);
    if (!can) {                                           /* rb_check_funcall: a user #method_missing answers too */
        const korb_value cls = korb_dispatch_class(c, cur);
        korb_value mm_def = KORB_NIL;
        const struct korb_method *const mm =
            KORB_CLASS_P(cls) ? korb_mcache_find(c->vm, cls, korb_intern_lit(c->vm, "method_missing", 14), &mm_def) : NULL;
        can = mm != NULL && !(mm->kind == KORB_METHOD_CFUNC && mm->rfn == korb_m_obj_method_missing);
    }
    if (LIKELY(can)) {
        const uint32_t rest = KORB_SLICE_LEN(a) - k;
        slots[0] = cur;                                   /* receiver at base[-(rest+1)] */
        for (uint32_t j = 0; j < rest; j++) slots[1 + j] = KORB_SLICE_GET(a, k + j);   /* args at base[-rest..-1] */
        if (rest != 0) korb_kwargs_unmark(slots[rest]);   /* rb_obj_dig passes positionals: a `**h` arrives as a Hash */
        return korb_send_impl(c, slots + rest + 1, dig_id, 0, rest, NULL, NULL, NULL);
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "%s does not have #dig method", cur == KORB_TRUE || cur == KORB_FALSE ? korb_type_name(cur) : korb_coerce_name(c, cur));
}
/* dig: recursive index into nested Array/Hash */
static RESULT korb_m_ary_dig(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    korb_value cur = KORB_REF_GET(self);
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {
        korb_value key = KORB_SLICE_GET(a, k);
        if (cur == KORB_NIL) return RESULT_OK(KORB_NIL);
        /* an intermediate value with its own class (singleton / builtin subclass)
         * may redefine #dig — CRuby dispatches instead of indexing directly */
        if (k > 0 && AROH_IS_GC_OBJECT(cur) && (((const AroObjectHeader *)(uintptr_t)cur)->flags & KORB_FL_HAS_KLASS))
            return korb_dig_dispatch(c, slots, cur, a, k);
        if (KORB_ARRAY_P(cur)) {
            korb_sword_t i;
            if (UNLIKELY(!korb_to_index(key, &i))) {           /* a non-Integer index goes through #to_int */
                slots[0] = cur; korb_value iv2 = key;
                const RESULT cr = korb_coerce_to_int(c, slots + 1, &iv2);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(iv2, &i)) return korb_raise_no_int(c, slots, iv2);   /* re-read: #to_int may have moved key */
                cur = slots[0];
            }
            KorbArray *ar = VAL2ARY(cur);
            if (i < 0) i += ar->len;
            cur = (i < 0 || (uintptr_t)i >= (uintptr_t)ar->len) ? KORB_NIL : korb_ary_ptr(ar)[i];
        } else if (KORB_HASH_P(cur)) {
            int32_t idx = korb_hash_find(VAL2HASH(cur), key);
            cur = idx < 0 ? KORB_NIL : korb_hash_pairs(VAL2HASH(cur))[2 * idx + 1];
        } else {
            return korb_dig_dispatch(c, slots, cur, a, k);   /* user object → cur.dig(rest...), else TypeError */
        }
    }
    return RESULT_OK(cur);
}

/* Coerce a shift amount to an Integer (Fixnum/Bignum) via #to_int, rooting self
 * in slots[0].  A Bignum amount that doesn't fit a word is an extreme shift:
 * right by a huge count → 0 (or -1 for negative self); left by a huge count of a
 * nonzero value → RangeError.  dir = +1 for `<<`, -1 for `>>`. */
static RESULT korb_int_shift_arg(CTX *c, korb_value *slots, korb_ref self, korb_value o, int dir, korb_sword_t *sh_out, bool *extreme, korb_value *ext_val) {
    slots[0] = KORB_REF_GET(self);
    *extreme = false;
    for (;;) {
        if (KORB_BIGNUM_P(o)) {                          /* amount doesn't fit a word → extreme shift */
            const int osign = korb_mp_sgn(VAL2BIG(o)->z);
            const bool right = (osign * dir) < 0;        /* left<<neg or right>>pos → shrink toward 0/-1 */
            const bool self_neg = KORB_BIGNUM_P(slots[0]) ? (korb_mp_sgn(VAL2BIG(slots[0])->z) < 0) : (FIX2LONG(slots[0]) < 0);
            const bool self_zero = !KORB_BIGNUM_P(slots[0]) && FIX2LONG(slots[0]) == 0;
            *extreme = true;
            if (right) { *ext_val = self_neg ? LONG2FIX(-1) : LONG2FIX(0); return RESULT_OK(KORB_NIL); }
            if (self_zero) { *ext_val = LONG2FIX(0); return RESULT_OK(KORB_NIL); }
            {   /* rb_big_lshift / big_shift3: only a width whose digit count passes LONG_MAX/8 is "too big"; a smaller one fails to allocate */
                const bool big_x = KORB_BIGNUM_P(slots[0]);
                const size_t xn = big_x ? korb_mp_size(VAL2BIG(slots[0])->z) : 1;
                if (korb_mp_sizeinbase(VAL2BIG(o)->z, 2) > 66) return korb_raise(c, slots, KORB_E_RANGE, 0, "shift width too big");
                korb_mp_t q; korb_mp_init(q); korb_mp_fdiv_q_2exp(q, VAL2BIG(o)->z, 6);
                const unsigned long s1 = korb_mp_get_ui(q); korb_mp_clear(q);
                if ((unsigned long)(LONG_MAX / 8) <= xn + s1) return korb_raise(c, slots, KORB_E_RANGE, 0, "shift width too big");
                return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
            }
        }
        if (LIKELY(korb_to_index(o, sh_out))) return RESULT_OK(KORB_NIL);   /* Fixnum / Float / ... */
        slots[1] = o;
        const RESULT cr = korb_check_funcall(c, slots + 2, &o, korb_intern_lit(c->vm, "to_int", 6));
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, slots[1]));
        if (UNLIKELY(!KORB_INTEGER_P(o)))
            return korb_raise_conv_mismatch(c, slots, slots[1], o, "Integer", "to_int");
    }
}
static RESULT korb_m_int_lshift(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t sh; bool extreme = false; korb_value ext = KORB_NIL;
    { RESULT cr = korb_int_shift_arg(c, slots, self, KORB_SLICE_GET(a, 0), +1, &sh, &extreme, &ext); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    if (extreme) return RESULT_OK(ext);
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) return korb_int_shift(c, slots, KORB_REF_GET(self), sh);
    korb_sword_t n = FIX2LONG(KORB_REF_GET(self));
    korb_sword_t r = sh >= 0 ? (sh < 62 ? (n << sh) : 0) : (n >> (-sh < 63 ? -sh : 62));
    if (sh >= 0 && (sh >= 62 || (r >> sh) != n || !FIXABLE(r)))
        return korb_int_shift(c, slots, KORB_REF_GET(self), sh);
    return RESULT_OK(LONG2FIX(r));
}
static RESULT korb_m_int_rshift(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t sh; bool extreme = false; korb_value ext = KORB_NIL;
    { RESULT cr = korb_int_shift_arg(c, slots, self, KORB_SLICE_GET(a, 0), -1, &sh, &extreme, &ext); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    if (extreme) return RESULT_OK(ext);
    if (KORB_BIGNUM_P(KORB_REF_GET(self))) return korb_int_shift(c, slots, KORB_REF_GET(self), -sh);   /* x >> sh == shift by -sh */
    korb_sword_t n = FIX2LONG(KORB_REF_GET(self));
    if (sh >= 0)   /* arithmetic right shift — always fits in a Fixnum */
        return RESULT_OK(LONG2FIX(sh < 63 ? (n >> sh) : (n < 0 ? -1 : 0)));
    /* sh < 0 → left shift by -sh; may overflow into Bignum */
    const korb_sword_t ls = -sh;
    const korb_sword_t r = (ls < 62) ? (n << ls) : 0;
    if (ls >= 62 || (r >> ls) != n || !FIXABLE(r))
        return korb_int_shift(c, slots, KORB_REF_GET(self), ls);
    return RESULT_OK(LONG2FIX(r));
}
/* int_aref2's cold side (beg / len a Bignum, a huge Float or an object): rb_to_int both, a Bignum receiver
 * (rb_big_aref2) needs beg, len and beg + len inside long long; the bits come from prelude's __aref2 */
static RESULT korb_int_aref2_cold(CTX *c, korb_value *slots, const korb_ref self, const korb_value beg, const korb_value len) {
    slots[0] = KORB_REF_GET(self); slots[1] = beg; slots[2] = len;
    for (int k = 1; k <= 2; k++) {
        RESULT cr = korb_coerce_to_int_rb(c, slots + 3, &slots[k]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value != KORB_TRUE && !KORB_BIGNUM_P(slots[k])) return korb_raise_no_int(c, slots + 3, slots[k]);
    }
    slots[0] = KORB_REF_GET(self);
    korb_sword_t b, l, e;
    if (KORB_BIGNUM_P(slots[0]) &&
        (!korb_to_index(slots[1], &b) || !korb_to_index(slots[2], &l) || __builtin_add_overflow(b, l, &e)))
        return korb_raise(c, slots + 3, KORB_E_RANGE, 0, "bignum too big to convert into 'long long'");
    return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__aref2", 7), 0, 2);
}
/* Integer#[] — bit reference: int[i] (single bit), int[i, len] (len-bit field),
 * int[range] (bits in range).  Two's-complement semantics for negatives. */
static RESULT korb_m_int_bitref(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value selfv = KORB_REF_GET(self);
    /* result = (self >> i), then: single_bit → &1 (n[i]); zero → 0; mask_len>0 →
     * low mask_len bits; mask_len==0 → all bits from the offset (endless/reversed
     * range, or n[i] with no length). */
    korb_sword_t i = 0, mask_len = 0; bool single_bit = false, zero = false;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    if (KORB_RANGE_P(KORB_SLICE_GET(a, 0))) {   /* int[i..j] */
        const KorbRange *rg = VAL2RANGE(KORB_SLICE_GET(a, 0));
        if (UNLIKELY((!FIXNUM_P(rg->rbegin) && rg->rbegin != KORB_NIL) || (!FIXNUM_P(rg->rend) && rg->rend != KORB_NIL))) {
          range_slow:
            slots[0] = selfv; slots[1] = KORB_SLICE_GET(a, 0);   /* Float / Bignum / other bounds: prelude's int_aref1 */
            return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__aref_range", 12), 0, 1);
        }
        if (UNLIKELY(rg->rbegin == KORB_NIL && rg->rend == KORB_NIL))      /* (nil..nil): CRuby compares the end with 0 */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "comparison of NilClass with 0 failed: unable to compare with zero");
        if (rg->rbegin == KORB_NIL) {                                       /* beginless (..j): result is 0 unless a bit in [0,j] is set */
            /* nz = self has any set bit in positions 0..j (two's-complement).
             * j<0 ⇒ empty range ⇒ 0; endless j ⇒ all bits ⇒ any nonzero self. */
            bool nz;
            const bool endless = (rg->rend == KORB_NIL);
            const korb_sword_t xe = rg->exclude_end ? 1 : 0;              /* ..j covers bits [0,j], ...j bits [0,j-1] */
            const bool small_j = !endless && FIXNUM_P(rg->rend) && FIX2LONG(rg->rend) - xe < 62;
            if (small_j && FIXNUM_P(selfv)) {
                const korb_sword_t j = FIX2LONG(rg->rend) - xe;
                nz = (j < 0) ? false : (FIX2LONG(selfv) & ((((korb_sword_t)1) << (j + 1)) - 1)) != 0;
            } else if (small_j && FIX2LONG(rg->rend) - xe < 0) {
                nz = false;                                                 /* Bignum self, empty range */
            } else {
                korb_mp_t zn; korb_to_mpz(selfv, zn);                            /* Fixnum or Bignum self, into two's-complement mpz */
                if (endless) {
                    nz = korb_mp_sgn(zn) != 0;
                } else {                                                    /* mask = (1<<(j+1))-1, nz = (self & mask) != 0 */
                    korb_mp_t mask, tmp; korb_mp_init(mask); korb_mp_init(tmp);
                    korb_mp_ui_pow_ui(mask, 2, (unsigned long)(FIX2LONG(rg->rend) - xe + 1)); korb_mp_sub_ui(mask, mask, 1);
                    korb_mp_and(tmp, zn, mask); nz = korb_mp_sgn(tmp) != 0;
                    korb_mp_clear(mask); korb_mp_clear(tmp);
                }
                korb_mp_clear(zn);
            }
            if (nz) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "The beginless range for Integer#[] results in infinity");
            zero = true;                                                    /* not raised ⇒ bits [0,j] all clear ⇒ result is 0 */
        }
        i = (rg->rbegin == KORB_NIL) ? 0 : (FIXNUM_P(rg->rbegin) ? FIX2LONG(rg->rbegin) : 0);   /* beginless ⇒ 0 */
        if (rg->rend != KORB_NIL && FIXNUM_P(rg->rend)) {
            korb_sword_t len;
            if (UNLIKELY(__builtin_sub_overflow(FIX2LONG(rg->rend), i, &len) || __builtin_add_overflow(len, rg->exclude_end ? 0 : 1, &len)))
                goto range_slow;                                            /* the length is a Bignum for CRuby */
            if (len == 0 && rg->exclude_end) zero = true;                   /* i...i ⇒ 0 (5[0...0], -16[-66...-66]); 1..0 stays all bits */
            else if (len > 0) mask_len = len;                               /* reversed ⇒ no upper mask */
        }                                                                  /* endless ⇒ no upper mask */
    } else {
        korb_value iv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_to_index(iv, &i))) {                            /* coerce the bit index via #to_int */
            if (KORB_SLICE_LEN(a) >= 2) return korb_int_aref2_cold(c, slots, self, iv, KORB_SLICE_GET(a, 1));
            if (KORB_OBJECT_P(iv) && !KORB_FLOAT_P(iv)) {                  /* rb_range_values: #begin / #end / #exclude_end? before #to_int */
                slots[0] = selfv;
                const RESULT dr = korb_duck_range(c, slots + 1, iv);
                if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
                if (dr.value != KORB_NIL) {
                    slots[1] = dr.value;
                    return korb_m_int_bitref(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(slots + 1, 1));
                }
                selfv = slots[0];
                iv = KORB_SLICE_GET(a, 0);
            }
            const bool was_big = KORB_BIGNUM_P(iv);
            RESULT cr = KORB_BIGNUM_P(selfv) ? korb_coerce_to_int(c, slots, &iv) : korb_coerce_to_int_rb(c, slots, &iv);   /* rb_big_aref is NUM2LONG */
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            selfv = KORB_REF_GET(self);                                    /* re-read: coercion may have moved a Bignum self */
            if (!korb_to_index(iv, &i)) {
                /* an index past `long` (Bignum, or a Float that big): every such
                 * bit is the sign bit; a negative one is below bit 0 → 0 */
                int sgn = 0;
                if (KORB_BIGNUM_P(iv)) {
                    if (KORB_BIGNUM_P(selfv) && !was_big)   /* rb_big_aref: NUM2LONG of a #to_int answer */
                        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
                    sgn = korb_mp_sgn(VAL2BIG(iv)->z);
                }
                else if (KORB_FLOAT_P(iv) && isfinite(korb_float_val(iv))) sgn = korb_float_val(iv) < 0 ? -1 : 1;
                else return korb_raise_no_int(c, slots, iv);
                if (sgn < 0) return RESULT_OK(LONG2FIX(0));
                const bool neg = FIXNUM_P(selfv) ? FIX2LONG(selfv) < 0 : korb_mp_sgn(VAL2BIG(selfv)->z) < 0;
                return RESULT_OK(LONG2FIX(neg ? 1 : 0));
            }
        }
        if (KORB_SLICE_LEN(a) >= 2) {                                      /* n[i, len] */
            korb_sword_t len;
            const korb_value lv = KORB_SLICE_GET(a, 1);
            if (UNLIKELY(!korb_to_index(lv, &len))) return korb_int_aref2_cold(c, slots, self, iv, lv);
            korb_sword_t e;
            if (UNLIKELY(KORB_BIGNUM_P(selfv)) && UNLIKELY(__builtin_add_overflow(i, len, &e)))   /* rb_big_aref2: NUM2SSIZET(beg + len) */
                return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long long'");
            if (len == 0) zero = true; else if (len > 0) mask_len = len;   /* len<0 ⇒ no upper mask (all bits) */
        } else single_bit = true;                                          /* n[i] */
    }
    if (LIKELY(FIXNUM_P(selfv) && single_bit)) {              /* n[i] on a Fixnum — bit test, no GMP alloc */
        const korb_sword_t n = FIX2LONG(selfv);
        if (i < 0)   return RESULT_OK(LONG2FIX(0));           /* bits below 0 don't exist */
        if (i >= 63) return RESULT_OK(LONG2FIX(n < 0 ? 1 : 0));   /* beyond Fixnum width = sign extension */
        return RESULT_OK(LONG2FIX((n >> i) & 1));
    }
    /* bits below 0 are zero: a negative offset no wider than the mask needs no shift (GMP aborts on a huge one) */
    if (i < 0 && (single_bit || zero || (mask_len > 0 && -(i + 1) >= mask_len - 1))) return RESULT_OK(LONG2FIX(0));
    {
        korb_mp_t z, r; korb_to_mpz(selfv, z); korb_mp_init(r);
        if (i >= 0) korb_mp_fdiv_q_2exp(r, z, (korb_mp_bitcnt_t)i);     /* self >> i (arith) */
        else        korb_mp_mul_2exp(r, z, (korb_mp_bitcnt_t)(-i));     /* self << -i */
        if (zero) korb_mp_set_ui(r, 0);
        else if (single_bit) { korb_mp_t one; korb_mp_init_set_ui(one, 1); korb_mp_and(r, r, one); korb_mp_clear(one); }
        else if (mask_len > 0) { korb_mp_t m; korb_mp_init_set_ui(m, 1); korb_mp_mul_2exp(m, m, (korb_mp_bitcnt_t)mask_len); korb_mp_sub_ui(m, m, 1); korb_mp_and(r, r, m); korb_mp_clear(m); }
        /* else (mask_len==0, range no-mask): all bits from offset */
        korb_mp_clear(z);
        RESULT res = korb_big_from_mpz(c, slots, r); korb_mp_clear(r); return res;
    }
}
/* bitwise & | ^ (kind 0/1/2) */
static RESULT korb_int_bitop(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int kind) {
    korb_value o = KORB_SLICE_GET(a, 0);
    korb_value s = KORB_REF_GET(self);
    if (LIKELY(FIXNUM_P(s) && FIXNUM_P(o))) {
        korb_sword_t x = FIX2LONG(s), y = FIX2LONG(o);
        return RESULT_OK(LONG2FIX(kind == 0 ? (x & y) : kind == 1 ? (x | y) : (x ^ y)));
    }
    if (UNLIKELY(!KORB_INTEGER_P(o))) {                /* user object → #coerce protocol; Float/etc. → TypeError */
        if (KORB_OBJECT_P(o)) {
            bool h; RESULT cr = korb_try_coerce(c, slots, s, &o, kind == 0 ? "&" : kind == 1 ? "|" : "^", 0, &h);
            if (h) return cr;
        }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, o));
    }
    return korb_int_bitwise(c, slots, s, o, kind);     /* Bignum operand → GMP two's-complement bitop */
}
static RESULT korb_m_int_and(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_int_bitop(c, slots, self, a, 0); }
static RESULT korb_m_int_or (CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_int_bitop(c, slots, self, a, 1); }
static RESULT korb_m_int_xor(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_int_bitop(c, slots, self, a, 2); }
static RESULT korb_m_int_inv(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    const korb_value v = KORB_REF_GET(self);
    if (LIKELY(FIXNUM_P(v))) return RESULT_OK(LONG2FIX(~FIX2LONG(v)));
    korb_mp_t z; korb_to_mpz(v, z);          /* Bignum: ~z = -z-1 (two's complement) */
    korb_mp_com(z, z);
    const RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}
static RESULT korb_m_int_remainder(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (KORB_FLOAT_P(o) && FIXNUM_P(KORB_REF_GET(self))) {
        slots[0] = KORB_REF_GET(self); slots[1] = o;
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__num_remainder", 15), 0, 1);
    }
    if (KORB_RATIONAL_P(o)) return korb_int_rat_divmod(c, slots, KORB_REF_GET(self), o, 3);
    if (UNLIKELY(!KORB_INTEGER_P(o))) {                /* non-numeric arg → the coerce protocol */
        if (FIXNUM_P(KORB_REF_GET(self))) {
            slots[0] = KORB_REF_GET(self); slots[1] = o;
            return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__num_remainder", 15), 0, 1);
        }
        bool handled;
        const RESULT r = korb_try_coerce(c, slots, KORB_REF_GET(self), &o, "remainder", 0, &handled);
        if (handled) return r;
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, o));
    }
    if (UNLIKELY(!FIXNUM_P(KORB_REF_GET(self)) || !FIXNUM_P(o)))   /* Bignum operand/self → GMP truncated */
        return korb_int_intdiv(c, slots, KORB_REF_GET(self), o, 3);
    korb_sword_t b = FIX2LONG(o);
    if (UNLIKELY(b == 0)) return korb_raise(c, slots, KORB_E_ZERODIV, 0, "divided by 0");
    return RESULT_OK(LONG2FIX(FIX2LONG(KORB_REF_GET(self)) % b));   /* truncated (sign of dividend) */
}
static RESULT korb_m_true_lit2(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_TRUE); }
static RESULT korb_m_flt_abs2(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; double d = korb_float_val(KORB_REF_GET(self)); return korb_float_new(c, slots, d * d); }

/* CRuby's append_values_at_single: a Range (or #begin/#end/#exclude_end? duck) is resolved against the
 * length at entry (rb_range_beg_len, err 1), then copied from self as it is after the bound conversions. */
static RESULT korb_m_ary_values_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t k = KORB_SLICE_LEN(a);
    const korb_sword_t olen = VAL2ARY(KORB_REF_GET(self))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, k)));
    for (uint32_t j = 0; j < k; j++) {
        korb_value iv = KORB_SLICE_GET(a, j);
        if (!FIXNUM_P(iv) && !KORB_RANGE_P(iv)) {
            const korb_value dr = UNWRAP(korb_duck_range(c, slots, iv));
            if (dr != KORB_NIL) iv = dr;
            else iv = KORB_SLICE_GET(a, j);
        }
        if (KORB_RANGE_P(iv)) {
            slots[0] = iv;
            const KorbRange *r = VAL2RANGE(iv);
            const bool excl = r->exclude_end != 0 && r->rend != KORB_NIL;
            slots[1] = r->rend;
            korb_sword_t beg = 0, end = -1;
            if (r->rbegin != KORB_NIL) CHECK(korb_index_coerce(c, slots + 2, r->rbegin, &beg));
            if (slots[1] != KORB_NIL) CHECK(korb_index_coerce(c, slots + 2, slots[1], &end));
            if (beg < 0) {
                beg += olen;
                if (beg < 0) {
                    char *ib = NULL; size_t isz = 0; FILE *im = open_memstream(&ib, &isz);
                    if (im) { korb_fprint_inspect(c, im, KORB_SLICE_GET(a, j)); fclose(im); }
                    const RESULT rr = korb_raise(c, slots + 2, KORB_E_RANGE, 0, "%s out of range", ib ? ib : "");
                    free(ib);
                    return rr;
                }
            }
            if (end < 0) end += olen;
            if (!excl && end < LONG_MAX) end++;             /* rb_range_component_beg_len: no ++ past LONG_MAX */
            if (UNLIKELY(end > olen && end - beg > 0 &&     /* rb_ary_store(result, prevlen + len - 1, nil) */
                         (end - beg) - 1 >= (korb_sword_t)INT32_MAX - (korb_sword_t)VAL2ARY(KORB_REF_GET(dst))->len))   /* compare without overflowing len + (end - beg) */
                return korb_raise(c, slots + 2, KORB_E_INDEX, 0, "index %ld too big",
                                  (long)((unsigned long)VAL2ARY(KORB_REF_GET(dst))->len + (unsigned long)((end - beg) - 1)));
            for (korb_sword_t i = beg; i < end; i++) {   /* self's current length: the conversions may have resized it */
                const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
                CHECK(korb_ary_push_val(c, slots + 2, dst, i < (korb_sword_t)ary->len ? korb_ary_ptr(ary)[i] : KORB_NIL));
            }
            continue;
        }
        korb_sword_t i;
        if (!korb_to_index(iv, &i)) {                 /* coerce a non-Integer index via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots + 1, &iv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(iv, &i))
                return korb_raise_no_int(c, slots, iv);
        }
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));   /* re-read after possible dispatch */
        korb_value e = KORB_NIL;
        if (i < 0) i += ary->len;
        if (i >= 0 && (uintptr_t)i < (uintptr_t)ary->len) e = korb_ary_ptr(ary)[i];
        CHECK(korb_ary_push_val(c, slots + 1, dst, e));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_fill(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    korb_sword_t n = VAL2ARY(KORB_REF_GET(self))->len;
    uint32_t base = block ? 0 : 1;                        /* position args start here */
    if (UNLIKELY(!block && KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..3)");
    if (UNLIKELY(!block && KORB_SLICE_LEN(a) > 3))        /* filler + start + length */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..3)", KORB_SLICE_LEN(a));
    if (UNLIKELY(block && KORB_SLICE_LEN(a) > 2))         /* start + length */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..2)", KORB_SLICE_LEN(a));
    korb_value v = block ? KORB_NIL : KORB_SLICE_GET(a, 0);
    /* compute fill region [beg, beg+len) following MRI rb_ary_fill order */
    korb_sword_t beg = 0, len = n; bool have_len = false;
    korb_value pos0 = KORB_SLICE_LEN(a) > base ? KORB_SLICE_GET(a, base) : KORB_NIL;
    if (UNLIKELY(KORB_RANGE_P(pos0) && KORB_SLICE_LEN(a) > base + 1))   /* fill(x, range, length) is invalid */
        return korb_raise_no_int(c, slots, pos0);        /* CRuby NUM2LONGs the Range as a start */
    if (KORB_RANGE_P(pos0)) {
        korb_sword_t b = 0, e = 0;
        slots[0] = v;                                    /* root the filler across the #to_int dispatch */
        slots[1] = VAL2RANGE(pos0)->rbegin;              /* stage bounds (rooted too) */
        slots[2] = VAL2RANGE(pos0)->rend;
        const bool excl = VAL2RANGE(pos0)->exclude_end != 0;
        const bool endless = (slots[2] == KORB_NIL);
        if (slots[1] != KORB_NIL && UNLIKELY(!korb_to_index(slots[1], &b))) {   /* beginless → 0; else coerce via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots + 3, &slots[1]);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(slots[1], &b)) return korb_raise_no_int(c, slots, slots[1]);
            n = VAL2ARY(KORB_REF_GET(self))->len;
        }
        if (!endless && UNLIKELY(!korb_to_index(slots[2], &e))) {   /* both ends are NUM2LONG'd before the range check */
            RESULT cr = korb_coerce_to_int(c, slots + 3, &slots[2]);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(slots[2], &e)) return korb_raise_no_int(c, slots, slots[2]);
            n = VAL2ARY(KORB_REF_GET(self))->len;
        }
        if (b < 0) b += n;
        if (b < 0) {                                     /* begin before array start: CRuby shows the Range itself */
            char *ib = NULL; size_t isz = 0; FILE *const im = open_memstream(&ib, &isz);
            if (im) { korb_fprint_inspect(c, im, KORB_SLICE_GET(a, base)); fclose(im); }
            const RESULT rr = korb_raise(c, slots + 3, KORB_E_RANGE, 0, "%s out of range", ib ? ib : "");
            free(ib);
            return rr;
        }
        if (endless) {                                   /* endless range → to end of array */
            beg = b; len = n - b; have_len = true;
            if (len < 0) len = 0;                        /* rb_range_beg_len clamps */
        } else {
            if (e < 0) e += n;
            beg = b; have_len = true;
            if (__builtin_sub_overflow((excl || e == LONG_MAX ? e : e + 1), b, &len)) len = 0;   /* no ++ past LONG_MAX (rb_range_component_beg_len); e = LONG_MIN wraps */
            if (len < 0) len = 0;                        /* rb_range_beg_len clamps; only a plain negative length returns early */
        }
        v = slots[0];                                    /* reload the (possibly GC-moved) filler */
    } else {
        slots[0] = v;                                    /* root the filler across the #to_int dispatch */
        if (pos0 != KORB_NIL) {
            if (UNLIKELY(!korb_to_index(pos0, &beg))) {   /* coerce start via #to_int (self is a korb_ref; n is a value) */
                RESULT cr = korb_coerce_to_int(c, slots + 1, &pos0);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(pos0, &beg)) return korb_raise_no_int(c, slots, pos0);
                n = VAL2ARY(KORB_REF_GET(self))->len;
            }
        }
        korb_value pos1 = KORB_SLICE_LEN(a) > base + 1 ? KORB_SLICE_GET(a, base + 1) : KORB_NIL;
        if (pos1 != KORB_NIL) {
            if (UNLIKELY(korb_big_over_long(pos1)))      /* a length no long holds → RangeError; one that fits is "too big" below */
                return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
            if (UNLIKELY(!korb_to_index(pos1, &len))) {
                RESULT cr = korb_coerce_to_int(c, slots + 1, &pos1);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(pos1, &len)) return korb_raise_no_int(c, slots, pos1);
                n = VAL2ARY(KORB_REF_GET(self))->len;
            }
            have_len = true;
        }
        if (beg < 0) { beg += n; if (beg < 0) beg = 0; }
        if (!have_len) len = n - beg;                    /* default: to end of array */
        v = slots[0];
    }
    if (len < 0) return RESULT_OK(KORB_REF_GET(self));   /* rb_ary_fill: a negative length is a no-op, checked before "argument too big" */
    /* a fill region that would grow the array past what its uint32 index can hold
     * (koruby cap) is refused rather than looped to exhaustion. */
    if (UNLIKELY(beg > 0 && len > INTPTR_MAX - beg)) len = INTPTR_MAX;
    if (UNLIKELY(beg + len > (korb_sword_t)0x7fffffff))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "argument too big");
    slots[0] = v;                                        /* root value across any grow */
    KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* the coercions ran Ruby (rb_ary_modify) */
    if (len == 0 && beg > (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len) {   /* fill(x, 5, 0) still grows to beg (rb_ary_fill) */
        const uint32_t cur = VAL2ARY(KORB_REF_GET(self))->len;
        CHECK(korb_ary_ensure(c, slots + 1, self, (uint32_t)beg - cur));
        KorbArray *const ga = VAL2ARY(KORB_REF_GET(self));
        for (uint32_t k = ga->len; k < (uint32_t)beg; k++) ARO_STORE(c, korb_ary_owner(ga), &korb_ary_ptr(ga)[k], KORB_NIL);
        ga->len = (uint32_t)beg;
    }
    /* No block and a region already inside the array: nothing in the loop can
     * allocate, so the array cannot move — hoist the per-element re-read and
     * the grow check out (they cost more than the store itself). */
    if (block == NULL && beg >= 0 && len > 0 &&
        beg + len <= (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len) {
        KorbArray *const ary = VAL2ARY(KORB_REF_GET(self));
        korb_value *const data = korb_ary_ptr(ary);
        const korb_value fv = slots[0];
        for (korb_sword_t i = beg; i < beg + len; i++) ARO_STORE(c, korb_ary_owner(ary), &data[i], fv);
        return RESULT_OK(KORB_REF_GET(self));
    }
    if (block != NULL && len > 0 && beg + len > (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len) {   /* CRuby grows to beg+len with nils before yielding */
        const uint32_t cur = VAL2ARY(KORB_REF_GET(self))->len;
        CHECK(korb_ary_ensure(c, slots + 1, self, (uint32_t)(beg + len) - cur));
        KorbArray *const ga = VAL2ARY(KORB_REF_GET(self));
        for (uint32_t k = ga->len; k < (uint32_t)(beg + len); k++) ARO_STORE(c, korb_ary_owner(ga), &korb_ary_ptr(ga)[k], KORB_NIL);
        ga->len = (uint32_t)(beg + len);
    }
    for (korb_sword_t i = beg; i < beg + len; i++) {
        if (i < 0) continue;
        if (block != NULL) {
            korb_value iv = LONG2FIX(i);
            RESULT r = korb_block_yield(c, slots + 1, block, def_env, &iv, 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[0] = r.value;                          /* root before grow GC */
            KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* the block may have frozen it (rb_ary_store) */
            if (UNLIKELY(i >= (korb_sword_t)VAL2ARY(KORB_REF_GET(self))->len)) break;   /* the block shrank the array */
        }
        KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if ((uint32_t)i >= ary->len) {
            CHECK(korb_ary_ensure(c, slots + 1, self, (uint32_t)i + 1 - ary->len));
            ary = VAL2ARY(KORB_REF_GET(self));
            for (uint32_t k = ary->len; k <= (uint32_t)i; k++) ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[k], KORB_NIL);
            ary->len = (uint32_t)i + 1;
        }
        ary = VAL2ARY(KORB_REF_GET(self));
        ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[i], slots[0]);
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* Hash dig / values_at / slice / except */
static RESULT korb_m_hash_dig(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    korb_value cur = KORB_REF_GET(self);
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {
        korb_value key = KORB_SLICE_GET(a, k);
        if (cur == KORB_NIL) return RESULT_OK(KORB_NIL);
        if (k > 0 && AROH_IS_GC_OBJECT(cur) && (((const AroObjectHeader *)(uintptr_t)cur)->flags & KORB_FL_HAS_KLASS))
            return korb_dig_dispatch(c, slots, cur, a, k);   /* may redefine #dig (see Array#dig) */
        if (KORB_HASH_P(cur)) {
            slots[0] = cur;                                   /* rooted: a user key's #hash / #eql? run Ruby (as #[] does) */
            RESULT ferr = RESULT_OK(KORB_NIL); int32_t idx = -1;
            if (VAL2HASH(cur)->len != 0) idx = korb_hash_find_ctx(c, slots + 1, KORB_REF_AT(&slots[0]), key, &ferr);   /* an empty hash never hashes the key (rb_hash_aref) */
            if (UNLIKELY(ferr.state != KORB_NORMAL)) return ferr;
            cur = slots[0]; key = KORB_SLICE_GET(a, k);       /* re-read: they may have moved */
            if (idx >= 0) cur = korb_hash_pairs(VAL2HASH(cur))[2 * idx + 1];
            else {                                            /* miss → Hash's default (value or proc), as #[] would */
                KorbHash *const hc = VAL2HASH(cur);
                if (hc->default_proc != KORB_NIL) {
                    slots[0] = hc->default_proc; slots[1] = cur; slots[2] = key;   /* default_proc.call(hash, key) */
                    RESULT r = korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "call", 4), 0, 2, NULL, NULL, NULL);
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                    cur = r.value;
                }
                else if (UNLIKELY(c->vm->hash_aref_redefined)) {      /* a Ruby-level #default override answers (rb_hash_default_value) */
                    const uint32_t dmid = korb_intern_lit(c->vm, "default", 7);
                    const korb_value cls = korb_dispatch_class(c, cur);
                    const struct korb_method *const dm = KORB_CLASS_P(cls) ? korb_find_method_c(c->vm, cls, dmid, NULL) : NULL;
                    if (dm != NULL && dm->kind == KORB_METHOD_ISEQ) {
                        slots[0] = cur; slots[1] = key;
                        const RESULT r = korb_send_impl(c, slots + 2, dmid, 0, 1, NULL, NULL, NULL);
                        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                        cur = r.value;
                    } else cur = hc->default_val;
                }
                else cur = hc->default_val;
            }
        }
        else if (KORB_ARRAY_P(cur)) {
            korb_sword_t i;
            if (UNLIKELY(!korb_to_index(key, &i))) {          /* a non-Integer index goes through #to_int */
                slots[0] = cur; korb_value iv2 = key;
                const RESULT cr = korb_coerce_to_int(c, slots + 1, &iv2);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(iv2, &i)) return korb_raise_no_int(c, slots, iv2);   /* re-read: #to_int may have moved key */
                cur = slots[0];
            }
            KorbArray *ar = VAL2ARY(cur); if (i < 0) i += ar->len; cur = (i < 0 || (uintptr_t)i >= (uintptr_t)ar->len) ? KORB_NIL : korb_ary_ptr(ar)[i];
        }
        else return korb_dig_dispatch(c, slots, cur, a, k);   /* user object → cur.dig(rest...), else TypeError */
    }
    return RESULT_OK(cur);
}
static RESULT korb_m_hash_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (hash.c) */
static RESULT korb_m_hash_values_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t k = KORB_SLICE_LEN(a);
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, k)));
    for (uint32_t j = 0; j < k; j++) {
        RESULT ferr; int32_t idx = korb_hash_find_ctx(c, slots, self, KORB_SLICE_GET(a, j), &ferr);   /* CTX-aware key */
        if (UNLIKELY(ferr.state != KORB_NORMAL)) return ferr;
        if (idx < 0) {   /* a miss takes the same default path as #[] — a default_proc runs (CRuby) */
            slots[1] = KORB_SLICE_GET(a, j);
            const RESULT dr = korb_hash_miss_default(c, slots + 2, self, slots[1]);
            if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
            CHECK(korb_ary_push_val(c, slots + 1, dst, dr.value));
            continue;
        }
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));   /* re-read after possible eql? dispatch */
        CHECK(korb_ary_push_val(c, slots + 1, dst, korb_hash_pairs(h)[2 * idx + 1]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* slice (keep==true) / except (keep==false) the listed keys */
static RESULT korb_hash_pick(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool keep) {
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_hash_new(c, slots, 4)));
    if (VAL2HASH(KORB_REF_GET(self))->head.flags & KORB_FL_CMP_BY_ID)   /* except/slice keep compare_by_identity */
        ((AroObjectHeader *)(uintptr_t)KORB_REF_GET(dst))->flags |= KORB_FL_CMP_BY_ID;
    if (keep) {                                           /* slice: walk the requested keys (preserve their order) */
        for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
            RESULT ferr; const int32_t idx = korb_hash_find_ctx(c, slots + 1, self, KORB_SLICE_GET(a, j), &ferr);   /* user hash / eql? */
            if (UNLIKELY(ferr.state != KORB_NORMAL)) return ferr;
            if (idx < 0) continue;
            const KorbHash *h = VAL2HASH(KORB_REF_GET(self));   /* re-read after possible eql? dispatch */
            slots[0] = korb_hash_pairs(h)[2 * idx];           /* the hash's own key (root) */
            korb_value val = korb_hash_pairs(h)[2 * idx + 1];
            CHECK(korb_hash_set(c, slots + 1, dst, KORB_REF_AT(&slots[0]), val));
        }
    } else {                                              /* except: walk self, drop listed keys (self's order) */
        const uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
        uint8_t *const drop = (uint8_t *)calloc(n ? n : 1, 1);   /* indices hit by the listed keys (looked up with user hash / eql?) */
        if (UNLIKELY(drop == NULL)) return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
        for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
            RESULT ferr; const int32_t idx = korb_hash_find_ctx(c, slots + 1, self, KORB_SLICE_GET(a, j), &ferr);
            if (UNLIKELY(ferr.state != KORB_NORMAL)) { free(drop); return ferr; }
            if (idx >= 0 && (uint32_t)idx < n) drop[idx] = 1;
        }
        for (uint32_t i = 0; i < n && i < VAL2HASH(KORB_REF_GET(self))->len; i++) {
            if (drop[i]) continue;
            slots[0] = korb_hash_pairs(VAL2HASH(KORB_REF_GET(self)))[2 * i];   /* root key (scratch above dst) */
            const korb_value val = korb_hash_pairs(VAL2HASH(KORB_REF_GET(self)))[2 * i + 1];
            const RESULT sr = korb_hash_set(c, slots + 1, dst, KORB_REF_AT(&slots[0]), val);
            if (UNLIKELY(sr.state != KORB_NORMAL)) { free(drop); return sr; }
        }
        free(drop);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* build an array of the first `limit` pairs ([k,v]) of the hash. */
static RESULT korb_hash_first_n(CTX *c, korb_value *slots, korb_ref self, uint32_t limit) {
    uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
    if (n > limit) n = limit;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n)));
    for (uint32_t i = 0; i < n; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        slots[0] = korb_hash_pairs(h)[2 * i];
        slots[1] = korb_hash_pairs(h)[2 * i + 1];
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_take(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t n;
    if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "attempt to take negative size");
    return korb_hash_first_n(c, slots, self, (uint32_t)n);
}
static RESULT korb_m_hash_first(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1) return korb_m_hash_take(c, slots, self, a);
    const KorbHash *h = VAL2HASH(KORB_REF_GET(self));   /* no arg → first pair or nil */
    if (h->len == 0) return RESULT_OK(KORB_NIL);
    slots[0] = korb_hash_pairs(h)[0];
    slots[1] = korb_hash_pairs(h)[1];
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    return RESULT_OK(slots[2]);
}
static RESULT korb_m_hash_clear(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    (void)c;(void)slots;(void)a;
    KORB_HASH_DROP_INDEX(VAL2HASH(KORB_REF_GET(self)));
    VAL2HASH(KORB_REF_GET(self))->len = 0;     /* drop all pairs (payload kept, becomes garbage) */
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_hash_default_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    korb_value v = KORB_SLICE_GET(a, 0);
    KorbHash *const h = VAL2HASH(KORB_REF_GET(self));
    ARO_STORE(c, h, (korb_value *)(uintptr_t)&h->default_val, v);
    ARO_STORE(c, h, (korb_value *)(uintptr_t)&h->default_proc, KORB_NIL);   /* default= clears any default_proc */
    return RESULT_OK(v);
}
/* a lambda default_proc must accept exactly 2 args (Hash.new(&l) and Hash#default_proc=) */
/* Enumerable-style Hash methods yield ONE [k, v] pair, so a forwarded lambda (&->(k, v) {}) is an arity error (CRuby) */
static RESULT korb_hash_pair_lambda_check(CTX *c, korb_value *slots, const korb_ref self, const NODE *const block, korb_value *const def_env, korb_value *const cself) {
    if (LIKELY(block == NULL || def_env != KORB_BLK_FWD || !KORB_PROC_P(*cself) || VAL2HASH(KORB_REF_GET(self))->len == 0)) return RESULT_OK(KORB_NIL);
    const KorbProc *const pp = VAL2PROC(*cself);
    if (!pp->is_lambda || pp->iseq == NULL) return RESULT_OK(KORB_NIL);
    const NODE *const e = pp->iseq;
    const bool var = (e->u.node_entry.opt_defaults != NULL) || (e->u.node_entry.rest_slot >= 0 || e->u.node_entry.rest_slot == -2);
    const uint32_t reqc = var ? e->u.node_entry.req_cnt + e->u.node_entry.post_cnt : e->u.node_entry.params_cnt;   /* post params are required too */
    if (var ? reqc <= 1 : reqc == 1) return RESULT_OK(KORB_NIL);
    char exp[32];
    korb_format_expected_arity(exp, sizeof exp, e->u.node_entry.rest_slot >= 0 || e->u.node_entry.rest_slot == -2,
                               reqc, e->u.node_entry.params_cnt);
    char *const rk = korb_req_kw_suffix(c->vm, (const struct korb_kw_info *)e->u.node_entry.kw_info);
    const RESULT r = korb_raise(c, slots, KORB_E_ARGUMENT, 0,
                               "wrong number of arguments (given 1, expected %s%s)", exp, rk ? rk : "");
    free(rk);
    return r;
}
/* A forwarded lambda gets ONE [k, v] pair: with an optional or rest param it binds the pair to the first (CRuby) */
static inline uint32_t korb_hash_pair_np(NODE *const block, korb_value *const def_env, korb_value *const cself) {
    const uint32_t np = korb_entry_params_cnt(block);
    if (LIKELY(np < 2 || def_env != KORB_BLK_FWD)) return np;
    return KORB_PROC_P(*cself) && VAL2PROC(*cself)->is_lambda ? 1u : np;
}
/* Hash#map: a forwarded lambda with 2+ required params takes |k, v|, any other lambda the pair (CRuby) */
static inline uint32_t korb_hash_splat_np(NODE *const block, korb_value *const def_env, korb_value *const cself) {
    const uint32_t np = korb_entry_params_cnt(block);
    if (LIKELY(def_env != KORB_BLK_FWD || !KORB_PROC_P(*cself))) return np;
    const KorbProc *const pp = VAL2PROC(*cself);
    if (!pp->is_lambda || pp->iseq == NULL) return np;
    const NODE *const e = pp->iseq;
    const bool var = (e->u.node_entry.opt_defaults != NULL) || (e->u.node_entry.rest_slot >= 0 || e->u.node_entry.rest_slot == -2);
    const struct korb_kw_info *const kw = (const struct korb_kw_info *)e->u.node_entry.kw_info;
    uint32_t req = var ? e->u.node_entry.req_cnt + e->u.node_entry.post_cnt : e->u.node_entry.params_cnt;   /* post params count as required */
    for (uint32_t i = 0; kw != NULL && i < kw->count; i++) if (kw->entries[i].deflt == NULL) { req++; break; }   /* CRuby: required keywords count as one more */
    return req >= 2 ? 2u : (np < 2 ? np : 1u);
}
/* a forwarded lambda with no positional param (-> {}, |k:|, |k: 1|): CRuby's Hash#find passes it no argument */
static bool korb_hash_kwonly_lambda(const korb_value *const cself) {
    if (!KORB_PROC_P(*cself)) return false;
    const KorbProc *const pp = VAL2PROC(*cself);
    if (!pp->is_lambda || pp->iseq == NULL) return false;
    const NODE *const e = pp->iseq;
    return e->u.node_entry.params_cnt == 0 && e->u.node_entry.opt_defaults == NULL &&
           !(e->u.node_entry.rest_slot >= 0 || e->u.node_entry.rest_slot == -2);
}
RESULT korb_hash_dp_arity_check(CTX *c, korb_value *slots, const korb_value p) {
    if (p != KORB_NIL && KORB_PROC_P(p) && VAL2PROC(p)->is_lambda) {
        korb_sword_t n = korb_proc_arity_of(c, VAL2PROC(p));   /* CRuby: rb_proc_arity (kw, post, Method#to_proc included) */
        if (n != 2 && (n >= 0 || n < -3)) {                  /* fixed arity != 2, or needs >2 before a splat */
            if (n < 0) n = -n - 1;
            return korb_raise(c, slots, KORB_E_TYPE, 0, "default_proc takes two arguments (2 for %ld)", (long)n);
        }
    }
    return RESULT_OK(KORB_NIL);
}
/* Hash#initialize (private) — resets ONLY the default value / default_proc;
 * the storage is untouched, so a subclass may fill it before calling super. */
static RESULT korb_m_hash_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    uint32_t n = KORB_SLICE_LEN(a);
    if (UNLIKELY(n >= 1) && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) &&
        (((const AroObjectHeader *)(uintptr_t)KORB_SLICE_GET(a, n - 1))->flags & KORB_FL_KWARGS)) {   /* capacity: only (as Hash.new) */
        slots[0] = KORB_SLICE_GET(a, n - 1);
        CHECK(korb_hash_init_kw_check(c, slots + 1, &slots[0], 0));
        n--;
    }
    if (UNLIKELY(block != NULL && n > 0))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", n);
    if (UNLIKELY(n > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", n);
    korb_value dv = KORB_NIL, dp = KORB_NIL;
    if (block != NULL) {
        slots[0] = KORB_REF_GET(self);                  /* park across korb_make_proc's alloc */
        dp = UNWRAP(korb_block_to_proc(c, slots + 1, block, def_env, cself));
        if (def_env != KORB_BLK_FWD && KORB_PROC_P(dp)) VAL2PROC(dp)->brk_orphan = 1;   /* runs after Hash.new returned: its break has no target (CRuby LocalJumpError) */
        CHECK(korb_hash_dp_arity_check(c, slots + 1, dp));
        KorbHash *const h0 = VAL2HASH(slots[0]);
        ARO_STORE(c, h0, (korb_value *)(uintptr_t)&h0->default_val, KORB_NIL);
        ARO_STORE(c, h0, (korb_value *)(uintptr_t)&h0->default_proc, dp);
        return RESULT_OK(slots[0]);
    }
    if (n == 1) dv = KORB_SLICE_GET(a, 0);
    KorbHash *const h = VAL2HASH(KORB_REF_GET(self));
    ARO_STORE(c, h, (korb_value *)(uintptr_t)&h->default_val, dv);
    ARO_STORE(c, h, (korb_value *)(uintptr_t)&h->default_proc, KORB_NIL);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_hash_compact_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    KorbHash *h = VAL2HASH(KORB_REF_GET(self));
    void *const it = korb_hash_owner(h); korb_value *const it_d = korb_hash_pairs(h);
    uint64_t *const hints = h->khints && h->khint_len == h->len ? (uint64_t *)korb_strbuf_data(h->khints) : NULL;
    uint32_t w = 0;
    for (uint32_t i = 0; i < h->len; i++) {
        if (it_d[2*i+1] == KORB_NIL) continue;
        if (w != i) {
            ARO_STORE(c, it, &it_d[2*w], it_d[2*i]); ARO_STORE(c, it, &it_d[2*w+1], it_d[2*i+1]);
            if (hints) hints[w] = hints[i];
        }
        w++;
    }
    if (w == h->len) return RESULT_OK(KORB_NIL);          /* unchanged → nil */
    for (uint32_t r = 2*w; r < 2*h->len; r++) ARO_STORE(c, it, &it_d[r], KORB_NIL);
    h->len = w;
    korb_hash_compacted(h, hints != NULL);
    return RESULT_OK(KORB_REF_GET(self));
}
static inline uint32_t korb_hash_adv_i(const KorbHash *const h, const uint32_t i, const korb_value key);   /* fwd */
static RESULT korb_hash_copy_table(CTX *c, korb_value *slots, korb_ref self);   /* fwd */
static RESULT korb_m_hash_transform_values(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "transform_values", 16)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    CHECK(korb_hash_copy_table(c, slots, self));   /* CRuby copies self, then replaces the copy's values in place: the block's changes to self do not reach it */
    korb_ref dst = KORB_REF_AT(&slots[0]);
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 3, &ys, block, def_env, cself));
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(dst));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2*i+1];
        RESULT r = korb_yseq_call(c, &ys, &slots[2], 1);   /* yield value */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        h = VAL2HASH(KORB_REF_GET(dst));
        ARO_STORE(c, korb_hash_owner(h), &korb_hash_pairs(h)[2*i+1], r.value);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Build a key-transformed copy of self into a fresh hash (returned).  An optional
 * Hash arg renames listed keys; remaining keys go through the block; with neither
 * the key is kept.  Later collisions overwrite (last wins). */
static RESULT korb_hash_xform_keys(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    const bool has_arg = KORB_SLICE_LEN(a) >= 1;   /* an explicit nil is a TypeError, unlike no arg at all */
    korb_value mapv = has_arg ? KORB_SLICE_GET(a, 0) : KORB_NIL;
    if (UNLIKELY(has_arg && !KORB_HASH_P(mapv))) {              /* rb_to_hash_type */
        slots[0] = mapv;
        const RESULT cr = korb_coerce_to_hash(c, slots + 1, &slots[0]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value != KORB_TRUE)
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Hash", korb_coerce_name(c, slots[0]));
        mapv = slots[0];
    }
    if (UNLIKELY(!has_arg && block == NULL))
        { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "transform_keys", 14)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    slots[0] = mapv;                                           /* root the rename map BEFORE any alloc moves it */
    slots[1] = UNWRAP(korb_hash_new(c, slots + 1, VAL2HASH(KORB_REF_GET(self))->len));
    korb_ref dst = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[2])) {   /* a delete / shift in the block compacts the slots */
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2 * i];                      /* old key */
        slots[3] = korb_hash_pairs(h)[2 * i + 1];                  /* value */
        slots[4] = slots[2];                                   /* new key (default = old) */
        bool mapped = false;
        if (slots[0] != KORB_NIL) {
            int32_t j = korb_hash_find(VAL2HASH(slots[0]), slots[2]);
            if (j >= 0) { slots[4] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * j + 1]; mapped = true; }
        }
        if (!mapped && block != NULL) {
            RESULT r = korb_block_yield(c, slots + 5, block, def_env, &slots[2], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[4] = r.value;
        }
        CHECK(korb_hash_set(c, slots + 5, dst, KORB_REF_AT(&slots[4]), slots[3]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_transform_keys(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    return korb_hash_xform_keys(c, slots, self, a, block, def_env, cself);
}
/* transform_keys! — CRuby renames pair by pair over a snapshot of the entries,
 * so a `break` out of the block leaves the already-renamed keys in place and the
 * rest of the hash untouched (rebuilding into a temp would lose both). */
static RESULT korb_m_hash_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd (hash.c) */
static RESULT korb_m_hash_transform_keys_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(block == NULL && KORB_SLICE_LEN(a) == 0)) {   /* no block/arg → Enumerator over the bang form (its #each mutates self) */
        slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "transform_keys!", 15));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    const bool has_arg = KORB_SLICE_LEN(a) >= 1;
    if (has_arg && !KORB_HASH_P(KORB_SLICE_GET(a, 0)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Hash", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    slots[0] = has_arg ? KORB_SLICE_GET(a, 0) : KORB_NIL;      /* rename map (rooted) */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, VAL2HASH(KORB_REF_GET(self))->len * 2));
    korb_ref pairs = KORB_REF_AT(&slots[1]);                  /* flat [k, v, …] snapshot */
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2 * i];
        slots[3] = korb_hash_pairs(h)[2 * i + 1];
        CHECK(korb_ary_push_val(c, slots + 4, pairs, slots[2]));
        CHECK(korb_ary_push_val(c, slots + 4, pairs, slots[3]));
    }
    slots[2] = UNWRAP(korb_hash_new(c, slots + 2, 8));          /* the keys produced so far */
    korb_ref seen = KORB_REF_AT(&slots[2]);
    const uint32_t np = VAL2ARY(KORB_REF_GET(pairs))->len;
    for (uint32_t i = 0; i + 1 < np; i += 2) {
        slots[3] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(pairs)))[i];       /* old key */
        slots[4] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(pairs)))[i + 1];   /* value */
        slots[5] = slots[3];                                                       /* new key (default = old) */
        bool mapped = false;
        if (slots[0] != KORB_NIL) {
            const int32_t j = korb_hash_find(VAL2HASH(slots[0]), slots[3]);
            if (j >= 0) { slots[5] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * j + 1]; mapped = true; }
        }
        if (!mapped && block != NULL) {
            RESULT r = korb_block_yield(c, slots + 6, block, def_env, &slots[3], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;     /* break/raise: keep the partial rename */
            slots[5] = r.value;
        }
        if (korb_hash_find(VAL2HASH(KORB_REF_GET(seen)), slots[3]) < 0) {   /* the old key was not re-created → drop it */
            slots[6] = slots[3];
            CHECK(korb_m_hash_delete(c, slots + 7, self, KORB_SLICE_MAKE(&slots[6], 1), NULL, NULL, NULL));
        }
        CHECK(korb_hash_set(c, slots + 6, self, KORB_REF_AT(&slots[5]), slots[4]));
        slots[6] = slots[5];
        CHECK(korb_hash_set(c, slots + 7, seen, KORB_REF_AT(&slots[6]), KORB_NIL));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* transform_values! — replace each value in place with block(value); keys unchanged. */
static RESULT korb_m_hash_transform_values_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) {   /* Enumerator over the bang form: its #each mutates self */
        slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "transform_values!", 17));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    for (uint32_t i = 0; ; i++) {
        KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2 * i + 1];
        slots[1] = korb_hash_pairs(h)[2 * i];
        const uint32_t len1 = h->len;
        RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[0], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        KORB_CHECK_FROZEN(c, slots + 2, KORB_REF_GET(self));   /* the block may freeze it */
        h = VAL2HASH(KORB_REF_GET(self));                 /* re-read after yield */
        if (UNLIKELY(h->len != len1 || i >= h->len || korb_hash_pairs(h)[2 * i] != slots[1])) {
            /* the block reshaped it: CRuby's entries keep their slots when one is deleted, so follow the key, and
             * when it is gone the next entry now sits where the visited one was */
            const int32_t j = korb_hash_find(h, slots[1]);
            if (j < 0) { i--; continue; }
            i = (uint32_t)j;
        }
        ARO_STORE(c, korb_hash_owner(h), &korb_hash_pairs(h)[2 * i + 1], r.value);
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_minmax(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_hash_minmax(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));   /* all pairs, then Array#minmax */
    return korb_m_ary_minmax(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
static RESULT korb_m_hash_default_proc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a; return RESULT_OK(VAL2HASH(KORB_REF_GET(self))->default_proc);
}
static RESULT korb_m_hash_default_proc_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    korb_value p = KORB_SLICE_GET(a, 0);
    if (p != KORB_NIL && !KORB_PROC_P(p)) {                   /* coerce via #to_proc, else TypeError */
        const uint32_t to_proc = korb_intern_lit(c->vm, "to_proc", 7);
        if (!korb_responds_to_coerce_p(c, slots, &p, to_proc))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong default_proc type %s (expected Proc)", korb_coerce_name(c, p));
        slots[0] = p;
        RESULT pr = korb_send_impl(c, slots + 1, to_proc, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
        if (UNLIKELY(!KORB_PROC_P(pr.value)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Proc", korb_coerce_name(c, slots[0]));
        p = pr.value;
    }
    CHECK(korb_hash_dp_arity_check(c, slots, p));
    KorbHash *const h = VAL2HASH(KORB_REF_GET(self));        /* re-read after the dispatch */
    ARO_STORE(c, h, (korb_value *)(uintptr_t)&h->default_proc, p);
    ARO_STORE(c, h, (korb_value *)(uintptr_t)&h->default_val, KORB_NIL);   /* setting a proc clears the static default */
    return RESULT_OK(KORB_SLICE_GET(a, 0));   /* a setter call evaluates to its argument */
}
static RESULT korb_copy_gen_ivars(CTX *c, korb_value *slots, korb_ref self, korb_value *pdst);   /* fwd (int_float_ext.c) */
static RESULT korb_m_hash_compact(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, VAL2HASH(KORB_REF_GET(self))->len));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags & KORB_FL_HAS_KLASS)) {   /* rb_hash_dup: a subclass instance, with its ivars */
        const korb_value ov = korb_copy_klass(c, korb_klass_override_get(c->vm, KORB_REF_GET(self)), KORB_REF_GET(self));
        if (ov != KORB_NIL) korb_klass_override_set(c, KORB_REF_GET(dst), ov);
        CHECK(korb_copy_gen_ivars(c, slots + 1, self, &slots[0]));
    }
    if (VAL2HASH(KORB_REF_GET(self))->head.flags & KORB_FL_CMP_BY_ID)   /* compact retains compare_by_identity */
        ((AroObjectHeader *)(uintptr_t)KORB_REF_GET(dst))->flags |= KORB_FL_CMP_BY_ID;
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        if (korb_hash_pairs(h)[2*i+1] == KORB_NIL) continue;      /* drop nil values */
        slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];
        CHECK(korb_hash_set(c, slots + 3, dst, KORB_REF_AT(&slots[1]), slots[2]));
    }
    KorbHash *const dh = VAL2HASH(KORB_REF_GET(dst));        /* retain default value / default_proc */
    const KorbHash *const sh = VAL2HASH(KORB_REF_GET(self));
    ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->default_val, sh->default_val);
    ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->default_proc, sh->default_proc);
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_flatten(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t depth = 1;                                   /* default flattens one level (pairs → k,v,...) */
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1) {                             /* flatten(nil) is a TypeError, as is any non-Integer */
        korb_value dv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_to_index(dv, &depth))) {       /* coerce depth via #to_int, else TypeError */
            RESULT cr = korb_coerce_to_int(c, slots, &dv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(dv, &depth)) return korb_raise_no_int(c, slots, dv);
        }
    }
    uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n * 2)));
    for (uint32_t i = 0; i < n; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        slots[0] = korb_hash_pairs(h)[2 * i];
        slots[1] = korb_hash_pairs(h)[2 * i + 1];
        if (depth == 0) {                                /* depth 0 only: keep [k,v] pairs (negative = full) */
            slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
            CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        } else {
            CHECK(korb_ary_push_val(c, slots + 2, dst, slots[0]));
            CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
        }
    }
    if (depth > 1 || depth < 0) {                         /* flatten the k/v values further */
        slots[0] = LONG2FIX(depth < 0 ? -1 : depth - 1);
        return korb_m_ary_flatten(c, slots + 1, dst, KORB_SLICE_MAKE(&slots[0], 1));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Hash#invert — new hash with keys and values swapped (later dups win, like CRuby). */
static RESULT korb_m_hash_invert(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, VAL2HASH(KORB_REF_GET(self))->len));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2*i];                /* old key → new value */
        slots[2] = korb_hash_pairs(h)[2*i+1];              /* old value → new key */
        CHECK(korb_hash_set(c, slots + 3, dst, KORB_REF_AT(&slots[2]), slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
/* Hash#rehash — re-bucket after keys were mutated; equal keys collapse to the last pair.  The pairs go into a
 * fresh Hash while self still holds them (a key that contains self hashes as CRuby's does), then move back. */
static RESULT korb_m_hash_rehash(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(VAL2HASH(KORB_REF_GET(self))->iter_lev != 0)) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "rehash during iteration");
    const uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
    slots[0] = UNWRAP(korb_hash_new(c, slots, n));
    if (((const AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags & KORB_FL_CMP_BY_ID)
        ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_CMP_BY_ID;
    korb_ref tmp = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < n && i < VAL2HASH(KORB_REF_GET(self))->len; i++) {
        slots[1] = korb_hash_pairs(VAL2HASH(KORB_REF_GET(self)))[2 * i];          /* key (rooted across set) */
        const korb_value val = korb_hash_pairs(VAL2HASH(KORB_REF_GET(self)))[2 * i + 1];
        CHECK(korb_hash_set(c, slots + 2, tmp, KORB_REF_AT(&slots[1]), val));
    }
    KORB_HASH_DROP_INDEX(VAL2HASH(KORB_REF_GET(self)));
    VAL2HASH(KORB_REF_GET(self))->len = 0;
    const uint32_t m = VAL2HASH(KORB_REF_GET(tmp))->len;
    CHECK(korb_hash_ensure(c, slots + 1, self, m));
    {
        KorbHash *const h = VAL2HASH(KORB_REF_GET(self));
        const KorbHash *const t = VAL2HASH(KORB_REF_GET(tmp));
        ARO_STORE_BULK(c, korb_hash_owner(h), korb_hash_pairs(h), korb_hash_pairs(t), (size_t)m * 2);
        h->len = m;
        h->head.flags = (uint16_t)((h->head.flags & ~KORB_FL_HASH_NOINDEX) | (t->head.flags & KORB_FL_HASH_NOINDEX));
    }
    if (VAL2HASH(KORB_REF_GET(tmp))->khints && VAL2HASH(KORB_REF_GET(tmp))->khint_len == m)
        for (uint32_t i = 0; i < m; i++)                  /* the hints computed above, in the same order */
            CHECK(korb_hash_khint_put(c, slots + 1, self, i, ((const uint64_t *)korb_strbuf_data(VAL2HASH(KORB_REF_GET(tmp))->khints))[i]));
    if (m >= KORB_HASH_INDEX_THRESHOLD && !(VAL2HASH(KORB_REF_GET(self))->head.flags & KORB_FL_HASH_NOINDEX))
        CHECK(korb_hash_index_build(c, slots + 1, self));
    return RESULT_OK(KORB_REF_GET(self));
}
/* Hash#replace(other) — replace self's contents with other's, in place; returns self. */
static RESULT korb_m_hash_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    korb_value ov = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(VAL2HASH(KORB_REF_GET(self))->iter_lev != 0) && ov != KORB_REF_GET(self))
        return korb_raise(c, slots, KORB_E_RUNTIME, 0, "can't replace hash during iteration");
    if (UNLIKELY(!KORB_HASH_P(ov))) {                            /* rb_to_hash_type: a wrong-typed #to_hash answer is its own TypeError */
        const RESULT cr = korb_coerce_to_hash(c, slots, &ov);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Hash", korb_coerce_name(c, ov));
    }
    slots[0] = ov;
    KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));        /* re-check (self could move under the dispatch) */
    if (slots[0] == KORB_REF_GET(self)) return RESULT_OK(KORB_REF_GET(self));   /* h.replace(h) is a no-op (clear-then-copy would empty it) */
    KORB_HASH_DROP_INDEX(VAL2HASH(KORB_REF_GET(self)));
    VAL2HASH(KORB_REF_GET(self))->len = 0;                       /* clear, then copy other's pairs */
    {   /* replace adopts the source's compare_by_identity setting (set or clear) */
        AroObjectHeader *const sh = (AroObjectHeader *)(uintptr_t)KORB_REF_GET(self);
        if (VAL2HASH(slots[0])->head.flags & KORB_FL_CMP_BY_ID) sh->flags |= KORB_FL_CMP_BY_ID;
        else                                              sh->flags &= (uint16_t)~KORB_FL_CMP_BY_ID;
    }
    for (uint32_t i = 0; ; i++) {
        const KorbHash *oh = VAL2HASH(slots[0]);
        if (i >= oh->len) break;
        slots[1] = korb_hash_pairs(oh)[2 * i];
        korb_value val = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i + 1];
        CHECK(korb_hash_set(c, slots + 2, self, KORB_REF_AT(&slots[1]), val));
    }
    /* replace also transfers the source's default value + default_proc. */
    KorbHash *const dst = VAL2HASH(KORB_REF_GET(self));
    const korb_value dv = VAL2HASH(slots[0])->default_val;
    const korb_value dp = VAL2HASH(slots[0])->default_proc;
    ARO_STORE(c, dst, (korb_value *)(uintptr_t)&dst->default_val, dv);
    ARO_STORE(c, dst, (korb_value *)(uintptr_t)&dst->default_proc, dp);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_hash_yield(CTX *c, korb_value *slots, NODE *block, korb_value *def_env, korb_value *cself, uint32_t np, korb_value k, korb_value v);   /* fwd (defined below) */
/* Hash#drop_while { |k,v| } — drop leading pairs while the block is true, return
 * the remaining pairs as an Array of [k,v]. */
static RESULT korb_m_hash_drop_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "drop_while", 10)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    const uint32_t np = korb_hash_pair_np(block, def_env, cself);   /* gather the [k,v] pair for a 1-param block */
    slots[0] = UNWRAP(korb_ary_new(c, slots, 0));                 /* result pairs (rooted) */
    korb_ref out = KORB_REF_AT(&slots[0]);
    bool dropping = true;
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2 * i];                        /* k */
        slots[2] = korb_hash_pairs(h)[2 * i + 1];                    /* v */
        if (dropping) {
            RESULT r = korb_hash_yield(c, slots + 3, block, def_env, cself, np, slots[1], slots[2]);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) continue;                  /* still dropping */
            dropping = false;
        }
        slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 2));        /* [k,v] pair */
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
        CHECK(korb_ary_push_val(c, slots + 4, out, slots[3]));
    }
    return RESULT_OK(KORB_REF_GET(out));
}
static RESULT korb_m_ary_tally(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_hash_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
/* Hash#tally — Enumerable#tally over [k,v] pairs (each unique → count 1). */
static RESULT korb_m_hash_tally(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = UNWRAP(korb_m_hash_to_a(c, slots, self, KORB_SLICE_MAKE(NULL, 0)));   /* pairs array */
    return korb_m_ary_tally(c, slots + 1, KORB_REF_AT(&slots[0]), a);
}
static RESULT korb_m_hash_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n)));
    for (uint32_t i = 0; i < n; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        slots[0] = korb_hash_pairs(h)[2 * i];      /* k */
        slots[1] = korb_hash_pairs(h)[2 * i + 1];  /* v */
        korb_value pair = UNWRAP(korb_ary_new(c, slots + 2, 2));
        slots[2] = pair;
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_uniq(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_hash_uniq(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {   /* Enumerable#uniq over [k,v] pairs */
    slots[0] = UNWRAP(korb_m_hash_to_a(c, slots, self, KORB_SLICE_MAKE(NULL, 0)));
    return korb_m_ary_uniq_b(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
static RESULT korb_m_hash_slice(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_hash_pick(c, slots, self, a, true); }
static RESULT korb_m_hash_except(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_hash_pick(c, slots, self, a, false); }

/* yield (k, v) to a Hash block: np>=2 → two args; else a single [k, v] pair. */
static RESULT korb_hash_yield(CTX *c, korb_value *slots, NODE *block, korb_value *def_env, korb_value *cself, uint32_t np, korb_value k, korb_value v) {
    if (np >= 2) return korb_block_yield2(c, slots, block, def_env, k, v, cself);
    slots[0] = k; slots[1] = v;
    korb_value pair = UNWRAP(korb_ary_new(c, slots + 2, 2));
    slots[2] = pair;
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    korb_value parg = slots[2];
    return korb_block_yield(c, slots + 3, block, def_env, &parg, 1, cself);
}
/* korb_hash_yield for a loop: |k, v| through the hoisted yield (ys set up on `slots` by the caller), a pair otherwise */
static inline RESULT korb_hash_yield_ys(CTX *c, const struct korb_yseq *ys, korb_value *slots, NODE *block, korb_value *def_env,
                                        korb_value *cself, uint32_t np, korb_value k, korb_value v) {
    if (np >= 2) { korb_value argv[2] = { k, v }; return korb_yseq_call(c, ys, argv, 2); }
    return korb_hash_yield(c, slots, block, def_env, cself, np, k, v);
}
/* no block → an Enumerator (with a size), built by the prelude's Hash#__enum_nb */
static RESULT korb_hash_enum_nb(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const char *meth) {
    const uint32_t n = KORB_SLICE_LEN(a);
    slots[0] = KORB_REF_GET(self);
    meth = korb_enum_called_name(c, slots[0], meth);
    slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
    for (uint32_t i = 0; i < n; i++) slots[2 + i] = KORB_SLICE_GET(a, i);
    return korb_send_impl(c, slots + 2 + n, korb_intern_lit(c->vm, "__enum_nb", 9), 0, 1 + n, NULL, NULL, NULL);
}
#define HASH_REQ_BLOCK(meth) do { if (UNLIKELY(block == NULL)) return korb_hash_enum_nb(c, slots, self, a, meth); } while (0)

/* Hash#reverse_each — yield (k,v) pairs in reverse insertion order; return self. */
static RESULT korb_m_hash_reverse_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_EACH_ARGS_COLD("reverse_each");
    HASH_REQ_BLOCK("reverse_each");
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    const uint32_t np = korb_hash_pair_np(block, def_env, cself);
    /* CRuby's Enumerable#reverse_each walks a to_a snapshot: the block's changes to self do not reach it */
    slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2HASH(KORB_REF_GET(self))->len * 2));
    for (uint32_t i = 0; i < VAL2HASH(KORB_REF_GET(self))->len; i++) {
        const KorbHash *const h = VAL2HASH(KORB_REF_GET(self));
        slots[1] = korb_hash_pairs(h)[2 * i]; slots[2] = korb_hash_pairs(h)[2 * i + 1];
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[0]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[0]), slots[2]));
    }
    for (uint32_t i = VAL2ARY(slots[0])->len; i >= 2; i -= 2) {
        const korb_value *const pr = korb_ary_ptr(VAL2ARY(slots[0]));
        slots[1] = pr[i - 2]; slots[2] = pr[i - 1];
        CHECK(korb_hash_yield(c, slots + 3, block, def_env, cself, np, slots[1], slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_enum_redesc(CTX *c, korb_value *slots, korb_ref self, RESULT r, const char *meth, korb_slice a);   /* fwd (array_enum.c) */
/* Hash#each_with_index — yield ([k,v], index); return self. */
static RESULT korb_m_hash_each_with_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_EACH_ARGS_COLD("each_with_index");
    if (block == NULL) return korb_enum_live(c, slots, KORB_REF_GET(self), "each_with_index", a);
    korb_sword_t idx = 0;                                           /* the call count, not the slot (a delete compacts the slots) */
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0]), idx++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2 * i];                      /* k (rooted) */
        slots[1] = korb_hash_pairs(h)[2 * i + 1];                  /* v (rooted) */
        korb_value pair = UNWRAP(korb_ary_new(c, slots + 2, 2));
        slots[2] = pair;
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        CHECK(korb_block_yield2(c, slots + 3, block, def_env, slots[2], LONG2FIX(idx), cself));
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* Hash#cycle([n]) — yield (k,v) pairs n times (forever if n omitted); return nil. */
static RESULT korb_m_hash_cycle(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    HASH_REQ_BLOCK("cycle");
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    const uint32_t np = korb_hash_pair_np(block, def_env, cself);
    bool bounded = KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL;
    korb_sword_t n = 0;
    if (bounded) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
    if (bounded && n <= 0) return RESULT_OK(KORB_NIL);
    if (VAL2HASH(KORB_REF_GET(self))->len == 0) return RESULT_OK(KORB_NIL);
    for (korb_sword_t pass = 0; !bounded || pass < n; pass++) {
        for (uint32_t i = 0; ; ) {
            const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
            if (i >= h->len) break;
            slots[0] = korb_hash_pairs(h)[2 * i];              /* key, rooted for the post-yield advance */
            CHECK(korb_hash_yield(c, slots + 1, block, def_env, cself, np, slots[0], korb_hash_pairs(h)[2 * i + 1]));
            i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0]);
        }
    }
    return RESULT_OK(KORB_NIL);
}

/* After a yield at slot i: if the block deleted the current key the next pair was compacted into i (CRuby sees it), else advance */
static inline uint32_t korb_hash_adv_i(const KorbHash *const h, const uint32_t i, const korb_value key) {
    return i < h->len && korb_hash_pairs(h)[2 * i] == key ? i + 1 : i;
}
static RESULT korb_m_hash_flat_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, captured_self));
    HASH_REQ_BLOCK("flat_map");
    uint32_t np = korb_hash_pair_np(block, def_env, captured_self);
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; ) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2*i];                /* key, rooted for the post-yield advance */
        RESULT r = korb_hash_yield(c, slots + 3, block, def_env, captured_self, np, slots[2], korb_hash_pairs(h)[2*i+1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[3] = r.value;
        CHECK(korb_flat_map_to_ary(c, slots + 4));
        r.value = slots[3];
        if (KORB_ARRAY_P(r.value)) {                 /* flatten one level */
            slots[1] = r.value;
            uint32_t sublen = VAL2ARY(slots[1])->len;
            for (uint32_t j = 0; j < sublen; j++)
                CHECK(korb_ary_push_val(c, slots + 3, dst, korb_ary_ptr(VAL2ARY(slots[1]))[j]));
        } else {
            CHECK(korb_ary_push_val(c, slots + 3, dst, r.value));
        }
        i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[2]);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    HASH_REQ_BLOCK("map");
    uint32_t np = korb_hash_splat_np(block, def_env, captured_self);
    if (block == KORB_BLK_CPROC && KORB_PROC_P(KORB_CSELF_VAL(captured_self))) {   /* &method(:m): m's arity decides (CRuby) */
        slots[0] = KORB_CSELF_VAL(captured_self);
        const RESULT ar = korb_send(c, slots + 1, korb_intern_lit(c->vm, "arity", 5), 0, 0);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        if (FIXNUM_P(ar.value) && (FIX2LONG(ar.value) >= 2 || FIX2LONG(ar.value) <= -3)) np = 2;
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    struct korb_yseq ys = { 0 };                       /* set up only for |k, v| */
    if (np >= 2) CHECK(korb_yseq_init(c, slots + 2, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; ) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2*i];                /* key, rooted for the post-yield advance */
        RESULT r = korb_hash_yield_ys(c, &ys, slots + 2, block, def_env, captured_self, np, slots[1], korb_hash_pairs(h)[2*i+1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK(korb_ary_push_val(c, slots + 2, dst, r.value));
        i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1]);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* select(keep=1)/reject(keep=0) → new Hash */
/* A copy of one of a Hash's raw side buffers (index / key hints): `bytes` long, the first `used` from the
 * source's field at `field`, re-read after the alloc.  NULL when the GC dropped the source's buffer meanwhile. */
static KorbStrBuf *korb_hash_side_copy(CTX *c, korb_value *slots, korb_ref self, const size_t field, const size_t bytes, const size_t used) {
    KorbStrBuf *const nb = korb_alloc(c, slots, sizeof(KorbStrBuf) + bytes, KORB_OBJ_STR_BUF);
    KorbStrBuf *const sb = *(KorbStrBuf *const *)(const void *)((const char *)VAL2HASH(KORB_REF_GET(self)) + field);
    if (sb == NULL) return NULL;
    memcpy(korb_strbuf_data(nb), korb_strbuf_data(sb), used);
    memset((char *)korb_strbuf_data(nb) + used, 0, bytes - used);
    return nb;
}
/* A new plain Hash with self's pairs, compare_by_identity, index and key hints as they are (CRuby's st_copy:
 * no key is re-hashed, and a key mutated in the source stays lost).  Not the default value / proc. */
static RESULT korb_hash_copy_table(CTX *c, korb_value *slots, korb_ref self) {
    const uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
    slots[0] = UNWRAP(korb_hash_new(c, slots, n));
    if (VAL2HASH(KORB_REF_GET(self))->head.flags & KORB_FL_CMP_BY_ID)   /* re-fetch: korb_hash_new may have moved it */
        ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_CMP_BY_ID;
    {   /* pairs, index and key hints as they are (CRuby st_copy: a key mutated in the source stays lost) */
        KorbHash *dh = VAL2HASH(slots[0]);
        const KorbHash *const sh = VAL2HASH(KORB_REF_GET(self));
        dh->head.flags |= sh->head.flags & KORB_FL_HASH_NOINDEX;
        ARO_STORE_BULK(c, korb_hash_owner(dh), korb_hash_pairs(dh), korb_hash_pairs(sh), (size_t)n * 2);
        dh->len = n;
        const uint32_t imask = sh->idx_mask | sh->id_mask, kmask = sh->kidx_mask;
        const bool hints = sh->khints && sh->khint_len == n && n;
        if (sh->off && imask) {                      /* its positions count from the source's base: index afresh */
            CHECK(korb_hash_index_build(c, slots + 1, KORB_REF_AT(&slots[0])));
            dh = VAL2HASH(slots[0]);
        } else if (sh->index && imask) {
            KorbStrBuf *const b = korb_hash_side_copy(c, slots + 1, self, offsetof(KorbHash, index), (size_t)(imask + 1) * sizeof(uint32_t), (size_t)(imask + 1) * sizeof(uint32_t));
            dh = VAL2HASH(slots[0]);
            const KorbHash *const sh2 = VAL2HASH(KORB_REF_GET(self));
            /* a GC in the alloc moves the keys and drops the source's address index: the copy is stale then */
            if (b && (sh2->idx_mask | sh2->id_mask) == imask) { ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->index, (korb_value)(uintptr_t)b);
                     if (dh->head.flags & KORB_FL_CMP_BY_ID) dh->id_mask = imask; else dh->idx_mask = imask; }
        }
        if (hints) {
            KorbStrBuf *const b = korb_hash_side_copy(c, slots + 1, self, offsetof(KorbHash, khints), (size_t)dh->capa * sizeof(uint64_t), (size_t)n * sizeof(uint64_t));
            dh = VAL2HASH(slots[0]);
            if (b) { ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->khints, (korb_value)(uintptr_t)b); dh->khint_len = n; dh->khint_capa = dh->capa; }
        }
        if (hints && dh->khints && kmask && VAL2HASH(KORB_REF_GET(self))->kindex) {
            KorbStrBuf *const b = korb_hash_side_copy(c, slots + 1, self, offsetof(KorbHash, kindex), (size_t)(kmask + 1) * sizeof(uint32_t), (size_t)(kmask + 1) * sizeof(uint32_t));
            dh = VAL2HASH(slots[0]);
            if (b) { ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->kindex, (korb_value)(uintptr_t)b); dh->kidx_mask = kmask; }
        }
    }
    return RESULT_OK(slots[0]);
}
/* Hash#select / #reject: CRuby copies the table and drops pairs from the copy, so no key is re-hashed and
 * what the block does to self does not reach the result. */
static RESULT korb_hash_filter(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *captured_self, bool keep, const char *meth) {
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); const char *const nm = korb_enum_called_name(c, slots[0], meth); slots[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm))); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_hash_copy_table(c, slots, self)));
    struct korb_yseq ys;                                  /* its frame is above the k, v kept in slots[0..1] */
    CHECK(korb_yseq_init(c, slots + 2, &ys, block, def_env, captured_self));
    const uint32_t n = VAL2HASH(KORB_REF_GET(dst))->len;
    bool hints_moved = VAL2HASH(KORB_REF_GET(dst))->khints && VAL2HASH(KORB_REF_GET(dst))->khint_len == n;
    uint32_t w = 0;
    for (uint32_t r = 0; r < n; r++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(dst));
        slots[0] = korb_hash_pairs(h)[2*r];               /* root k, v across the yield (dst only shrinks at the end) */
        slots[1] = korb_hash_pairs(h)[2*r+1];
        /* CRuby Hash#select/reject yield |key, value| as TWO values (a 1-param
         * block gets the key), unlike each/map which gather the [k,v] pair. */
        RESULT res = korb_hash_yield_ys(c, &ys, slots + 2, block, def_env, captured_self, 2, slots[0], slots[1]);
        if (UNLIKELY(res.state != KORB_NORMAL)) return res;
        if (KORB_TRUTHY(res.value) == keep) {
            KorbHash *const h2 = VAL2HASH(KORB_REF_GET(dst));
            if (w != r) {
                ARO_STORE(c, korb_hash_owner(h2), &korb_hash_pairs(h2)[2*w],   slots[0]);
                ARO_STORE(c, korb_hash_owner(h2), &korb_hash_pairs(h2)[2*w+1], slots[1]);
                if (hints_moved) { uint64_t *const hints = (uint64_t *)korb_strbuf_data(h2->khints); hints[w] = hints[r]; }
            }
            w++;
        }
    }
    if (w != n) {
        KorbHash *const h = VAL2HASH(KORB_REF_GET(dst));
        for (uint32_t i = 2*w; i < 2*n; i++) ARO_STORE(c, korb_hash_owner(h), &korb_hash_pairs(h)[i], KORB_NIL);
        h->len = w;
        korb_hash_compacted(h, hints_moved);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_select(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_hash_filter(c, slots, self, block, def_env, captured_self, true, "select"); }
static RESULT korb_m_hash_reject(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_hash_filter(c, slots, self, block, def_env, captured_self, false, "reject"); }
/* any?(0)/all?(1)/none?(2) */
static RESULT korb_hash_quant(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self, int mode) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, captured_self));
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))                 /* all?/any?/none?/one? take at most one pattern arg */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) >= 1) {                        /* pattern === [k,v] pair */
        if (UNLIKELY(block != NULL)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* the pattern wins */
        for (uint32_t i = 0; ; i++) {
            const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
            if (i >= h->len) break;
            slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
            slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
            bool t; CHECK(korb_pat_eq(c, slots + 3, KORB_SLICE_GET(a, 0), slots[2], &t));
            if (mode == 0 && t) return RESULT_OK(KORB_TRUE);
            if (mode == 1 && !t) return RESULT_OK(KORB_FALSE);
            if (mode == 2 && t) return RESULT_OK(KORB_FALSE);
        }
        return RESULT_OK(mode == 0 ? KORB_FALSE : KORB_TRUE);
    }
    if (block == NULL) {                                  /* pairs are always truthy */
        uint32_t len = VAL2HASH(KORB_REF_GET(self))->len;
        if (mode == 0) return RESULT_OK(len > 0 ? KORB_TRUE : KORB_FALSE);   /* any? */
        if (mode == 2) return RESULT_OK(len == 0 ? KORB_TRUE : KORB_FALSE);  /* none? */
        return RESULT_OK(KORB_TRUE);                                          /* all? */
    }
    uint32_t np = korb_entry_params_cnt(block);
    struct korb_yseq ys = { 0 };                       /* set up only for |k, v| */
    if (np >= 2) CHECK(korb_yseq_init(c, slots + 1, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; ) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2*i];                /* key, rooted for the post-yield advance */
        RESULT r = korb_hash_yield_ys(c, &ys, slots + 1, block, def_env, captured_self, np, slots[0], korb_hash_pairs(h)[2*i+1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        bool t = KORB_TRUTHY(r.value);
        if (mode == 0 && t) return RESULT_OK(KORB_TRUE);
        if (mode == 1 && !t) return RESULT_OK(KORB_FALSE);
        if (mode == 2 && t) return RESULT_OK(KORB_FALSE);
        i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0]);
    }
    return RESULT_OK(mode == 0 ? KORB_FALSE : KORB_TRUE);
}
static RESULT korb_m_hash_any(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)  { return korb_hash_quant(c, slots, self, a, block, def_env, captured_self, 0); }
static RESULT korb_m_hash_all(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)  { return korb_hash_quant(c, slots, self, a, block, def_env, captured_self, 1); }
static RESULT korb_m_hash_none(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { return korb_hash_quant(c, slots, self, a, block, def_env, captured_self, 2); }
/* in-place select!/filter!(keep_truthy=1) and reject!/delete_if(keep_truthy=0) */
/* select!/keep_if/reject!/delete_if compact in place: pairs [0, w) are kept, [w, r) are stale until the end.
 * Every way out (the end, break/raise, a FrozenError) moves the unvisited [r, len) down to w first. */
static void korb_hash_filter_flush(CTX *c, KorbHash *const h, const uint32_t w, const uint32_t r, bool hints_moved, const uint32_t len0) {
    hints_moved = hints_moved && h->len == len0 && h->khints && h->khint_len == len0;
    void *const own = korb_hash_owner(h); korb_value *const p = korb_hash_pairs(h);
    uint32_t d = w;
    if (w != r) {
        for (uint32_t i = r; i < h->len; i++, d++) {
            ARO_STORE(c, own, &p[2*d], p[2*i]); ARO_STORE(c, own, &p[2*d+1], p[2*i+1]);
            if (hints_moved) { uint64_t *const hints = (uint64_t *)korb_strbuf_data(h->khints); hints[d] = hints[i]; }
        }
    } else d = h->len;
    for (uint32_t i = 2*d; i < 2*h->len; i++) ARO_STORE(c, own, &p[i], KORB_NIL);
    h->len = d;
    korb_hash_compacted(h, hints_moved);
}
static RESULT korb_hash_filter_bang(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *cself, bool keep_truthy, bool ret_nil_if_unchanged, const char *meth) {
    if (UNLIKELY(block == NULL)) {                       /* no block → an Enumerator (to_enum(:meth)) — even when frozen */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));    /* a block-bearing modify on a frozen Hash → FrozenError */
    uint32_t w = 0;
    const uint32_t len0 = VAL2HASH(KORB_REF_GET(self))->len;
    bool hints_moved = VAL2HASH(KORB_REF_GET(self))->khints && VAL2HASH(KORB_REF_GET(self))->khint_len == len0;
    for (uint32_t r = 0; ; ) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (r >= h->len) break;
        const uint32_t len1 = h->len;
        slots[0] = korb_hash_pairs(h)[2*r];                    /* root k,v across the yield */
        slots[1] = korb_hash_pairs(h)[2*r+1];
        /* select!/reject!/keep_if/delete_if yield |key, value| as TWO values */
        RESULT res = korb_hash_yield(c, slots + 2, block, def_env, cself, 2, slots[0], slots[1]);
        KorbHash *h2 = VAL2HASH(KORB_REF_GET(self));
        if (UNLIKELY(res.state != KORB_NORMAL)) { korb_hash_filter_flush(c, h2, w, r, hints_moved, len0); return res; }
        if (UNLIKELY(h2->len != len1 || korb_hash_pairs(h2)[2*r] != slots[0])) {   /* the block reshaped it */
            if (w != r) { korb_hash_filter_flush(c, h2, w, r, hints_moved, len0);
                          return korb_raise(c, slots, KORB_E_RUNTIME, 0, "hash modified during iteration"); }
            hints_moved = false;
            if (r >= h2->len || korb_hash_pairs(h2)[2*r] != slots[0]) { w = r = (r < h2->len ? r : h2->len); continue; }   /* the current pair is gone (a clear / delete-all leaves fewer than r) */
        }
        if (KORB_TRUTHY(res.value) == keep_truthy) {
            if (w != r) {
                ARO_STORE(c, korb_hash_owner(h2), &korb_hash_pairs(h2)[2*w],   slots[0]);
                ARO_STORE(c, korb_hash_owner(h2), &korb_hash_pairs(h2)[2*w+1], slots[1]);
                if (hints_moved && h2->khints && h2->khint_len == len0) { uint64_t *const hints = (uint64_t *)korb_strbuf_data(h2->khints); hints[w] = hints[r]; }
            }
            w++;
        } else {
            if (UNLIKELY(h2->head.flags & KORB_FL_FROZEN)) {     /* frozen by the block: what is dropped so far stays dropped */
                korb_hash_filter_flush(c, h2, w, r, hints_moved, len0);
                KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
            }
        }
        r++;
    }
    {
        KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        korb_hash_filter_flush(c, h, w, h->len, hints_moved, len0);
    }
    if (ret_nil_if_unchanged && VAL2HASH(KORB_REF_GET(self))->len == len0) return RESULT_OK(KORB_NIL);   /* CRuby: nil iff the size is unchanged, whoever removed the entries */
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_hash_select_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_hash_filter_bang(c, slots, self, block, def_env, cself, true, true, "select!"); }
static RESULT korb_m_hash_keep_if(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { (void)a; return korb_hash_filter_bang(c, slots, self, block, def_env, cself, true, false, "keep_if"); }
static RESULT korb_m_hash_reject_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_hash_filter_bang(c, slots, self, block, def_env, cself, false, true, "reject!"); }
static RESULT korb_m_hash_delete_if(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { (void)a; return korb_hash_filter_bang(c, slots, self, block, def_env, cself, false, false, "delete_if"); }
static RESULT korb_hash_pair_at(CTX *c, korb_value *slots, korb_ref self, uint32_t i, korb_value *out);
static RESULT korb_m_hash_one(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    bool has_pat = KORB_SLICE_LEN(a) >= 1;
    if (UNLIKELY(has_pat && block != NULL)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* the pattern wins */
    if (!has_pat && UNLIKELY(block == NULL)) {        /* no block, no pattern → exactly one pair */
        return RESULT_OK(VAL2HASH(KORB_REF_GET(self))->len == 1 ? KORB_TRUE : KORB_FALSE);
    }
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    uint32_t np = block ? korb_hash_pair_np(block, def_env, cself) : 0;
    uint32_t cnt = 0;
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        bool t;
        if (has_pat) {
            CHECK(korb_hash_pair_at(c, slots, self, i, &slots[2]));
            CHECK(korb_pat_eq(c, slots + 3, KORB_SLICE_GET(a, 0), slots[2], &t));
        } else {
            RESULT r = korb_hash_yield(c, slots, block, def_env, cself, np, korb_hash_pairs(h)[2*i], korb_hash_pairs(h)[2*i+1]);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            t = KORB_TRUTHY(r.value);
        }
        if (t && ++cnt > 1) return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(cnt == 1 ? KORB_TRUE : KORB_FALSE);
}
/* Build a fresh [k,v] pair array at *out (a rooted slot). cursor = scratch above it. */
static RESULT korb_hash_make_pair(CTX *c, korb_value *cursor, korb_value *kslot, korb_value *vslot, korb_value *out) {
    *out = UNWRAP(korb_ary_new(c, cursor, 2));
    CHECK(korb_ary_push_val(c, cursor + 1, KORB_REF_AT(out), *kslot));
    CHECK(korb_ary_push_val(c, cursor + 1, KORB_REF_AT(out), *vslot));
    return RESULT_OK(*out);
}
/* sort_by → array of [k,v] pairs sorted by block key */
static RESULT korb_m_hash_sort_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    (void)a; if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "sort_by", 7)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));        korb_ref vals = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));    korb_ref keys = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[2])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2*i]; slots[3] = korb_hash_pairs(h)[2*i+1];
        CHECK(korb_hash_make_pair(c, slots + 5, &slots[2], &slots[3], &slots[4]));  /* pair at slots[4] */
        RESULT r = korb_hash_yield(c, slots + 5, block, def_env, cself, np, slots[2], slots[3]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[5] = r.value;
        CHECK(korb_ary_push_val(c, slots + 6, vals, slots[4]));
        CHECK(korb_ary_push_val(c, slots + 6, keys, slots[5]));
    }
    return korb_sort_by_cols(c, slots, vals, keys);      /* as Array#sort_by: reorder both columns by the keys */
}
/* min_by/max_by → the [k,v] pair with the extreme block key */
static RESULT korb_hash_minmax_by(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *cself, int want) {
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = want < 0 ? ID2SYM(korb_intern_lit(c->vm, "min_by", 6)) : ID2SYM(korb_intern_lit(c->vm, "max_by", 6)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    slots[0] = KORB_NIL; slots[1] = KORB_NIL; bool have = false;   /* best pair / best key */
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[2])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2*i]; slots[3] = korb_hash_pairs(h)[2*i+1];
        CHECK(korb_hash_make_pair(c, slots + 5, &slots[2], &slots[3], &slots[4]));
        RESULT r = korb_hash_yield(c, slots + 5, block, def_env, cself, np, slots[2], slots[3]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[5] = r.value;
        if (!have) { slots[0] = slots[4]; slots[1] = slots[5]; have = true; continue; }
        int cmp = korb_cmp_full(c, slots[5], slots[1]);
        if (UNLIKELY(cmp == 2)) CHECK(korb_cmp_spaceship(c, slots + 6, slots[5], slots[1], &cmp));   /* user object key → <=> */
        if ((want < 0 && cmp < 0) || (want > 0 && cmp > 0)) { slots[0] = slots[4]; slots[1] = slots[5]; }
    }
    return RESULT_OK(slots[0]);
}
/* min_by(n) / max_by(n): the pairs as an Array, then Array's n-extreme (the Enumerable form) */
static RESULT korb_hash_by_n(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, const bool want_max) {
    slots[0] = UNWRAP(korb_m_hash_to_a(c, slots, self, KORB_SLICE_MAKE(NULL, 0)));
    return (want_max ? korb_m_ary_max_by : korb_m_ary_min_by)(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
static RESULT korb_m_hash_min_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL && block != NULL)) return korb_hash_by_n(c, slots, self, a, block, def_env, cself, false);
    return korb_hash_minmax_by(c, slots, self, block, def_env, cself, -1);
}
static RESULT korb_m_hash_max_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL && block != NULL)) return korb_hash_by_n(c, slots, self, a, block, def_env, cself, true);
    return korb_hash_minmax_by(c, slots, self, block, def_env, cself, 1);
}
static RESULT korb_m_hash_minmax_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "minmax_by", 9)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    slots[0] = UNWRAP(korb_hash_minmax_by(c, slots, self, block, def_env, cself, -1));      /* min pair */
    slots[1] = UNWRAP(korb_hash_minmax_by(c, slots + 1, self, block, def_env, cself, 1));   /* max pair */
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    return RESULT_OK(slots[2]);
}
/* filter_map → collect truthy block results */
static RESULT korb_m_hash_filter_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    (void)a; if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "filter_map", 10)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; ) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2*i];                /* key, rooted for the post-yield advance */
        RESULT r = korb_hash_yield(c, slots + 2, block, def_env, cself, np, slots[1], korb_hash_pairs(h)[2*i+1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) CHECK(korb_ary_push_val(c, slots + 2, dst, r.value));
        i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1]);
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* partition → [yes_pairs, no_pairs] */
static RESULT korb_m_hash_partition(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    (void)a; if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "partition", 9)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));        korb_ref yes = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));    korb_ref no  = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[2])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2*i]; slots[3] = korb_hash_pairs(h)[2*i+1];
        CHECK(korb_hash_make_pair(c, slots + 5, &slots[2], &slots[3], &slots[4]));
        RESULT r = korb_hash_yield(c, slots + 5, block, def_env, cself, np, slots[2], slots[3]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK(korb_ary_push_val(c, slots + 5, KORB_TRUTHY(r.value) ? yes : no, slots[4]));
    }
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));    korb_ref out = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, out, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, out, slots[1]));
    return RESULT_OK(KORB_REF_GET(out));
}
/* find/detect → the first [k,v] pair whose block is truthy; find(ifnone) calls
 * that proc when nothing matched (rspec's include matcher passes one). */
static RESULT korb_find_ifnone(CTX *c, korb_value *slots, korb_slice a);   /* fwd (builtins/array_enum.c) */
static RESULT korb_m_hash_find(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(block == NULL)) {
        slots[0] = KORB_REF_GET(self); { const char *const nm = korb_enum_called_name(c, slots[0], "find"); slots[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm))); }
        if (KORB_SLICE_LEN(a) >= 1) { slots[2] = KORB_SLICE_GET(a, 0); return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 2); }
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    uint32_t np = korb_entry_params_cnt(block);
    const bool kwonly = UNLIKELY(np == 0 && def_env == KORB_BLK_FWD && korb_hash_kwonly_lambda(cself));
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
        RESULT r = UNLIKELY(kwonly) ? korb_block_yield(c, slots + 3, block, def_env, &slots[2], 0, cself)   /* CRuby passes no positional: "missing keyword" */
                                    : korb_hash_yield(c, slots + 3, block, def_env, cself, np, slots[0], slots[1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) {
            CHECK(korb_hash_make_pair(c, slots + 3, &slots[0], &slots[1], &slots[2]));
            return RESULT_OK(slots[2]);
        }
    }
    return korb_find_ifnone(c, slots, a);
}
/* find_all/select(Enumerable) → array of [k,v] pairs where block truthy */
static RESULT korb_m_hash_find_all(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    (void)a; if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "find_all", 8)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
        RESULT r = korb_hash_yield(c, slots + 3, block, def_env, cself, np, slots[0], slots[1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) {
            CHECK(korb_hash_make_pair(c, slots + 3, &slots[0], &slots[1], &slots[2]));
            CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* grep/grep_v(pattern): pairs where (pattern === [k,v]) == keep, as [k,v] array. */
static RESULT korb_hash_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool keep) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
        CHECK(korb_hash_make_pair(c, slots + 3, &slots[0], &slots[1], &slots[2]));   /* pair at slots[2] */
        bool gm; CHECK(korb_pat_eq(c, slots + 3, KORB_SLICE_GET(a, 0), slots[2], &gm));
        if (gm == keep) CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_hash_grep(c, slots, self, a, true); }
static RESULT korb_m_hash_grep_v(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_hash_grep(c, slots, self, a, false); }
/* zip → array of rows: [ [k,v], other0[i], other1[i], ... ] per pair i */
/* i-th element of a zip source arg: Array → data[i], Range → lo+i (in bounds), else nil. */
static korb_value korb_zip_elem(korb_value arg, uint32_t i) {
    if (KORB_ARRAY_P(arg)) return i < VAL2ARY(arg)->len ? korb_ary_ptr(VAL2ARY(arg))[i] : KORB_NIL;
    if (KORB_RANGE_P(arg)) {
        korb_sword_t lo, hi;
        if (korb_range_int_bounds(VAL2RANGE(arg), &lo, &hi)) { korb_sword_t v = lo + (korb_sword_t)i; if (v < hi) return LONG2FIX(v); }
        else {   /* an Integer start with an endless / Float end (0..Float::INFINITY): by index too */
            const KorbRange *const rg = VAL2RANGE(arg);
            if (FIXNUM_P(rg->rbegin)) {
                const korb_sword_t v = FIX2LONG(rg->rbegin) + (korb_sword_t)i;
                double e;
                if (rg->rend == KORB_NIL) return LONG2FIX(v);
                if (KORB_FLOAT_P(rg->rend) && korb_num_to_d(rg->rend, &e) && (rg->exclude_end ? (double)v < e : (double)v <= e)) return LONG2FIX(v);
            }
        }
    }
    if (KORB_ARITHSEQ_P(arg)) {   /* e.g. n.upto(∞): begin + i*step, lazily by index */
        korb_value beginv, limv, stepv; bool excl;
        korb_aseq_params(VAL2ASEQ(arg), &beginv, &limv, &stepv, &excl);
        if (FIXNUM_P(beginv) && FIXNUM_P(stepv)) {
            const korb_sword_t v = FIX2LONG(beginv) + (korb_sword_t)i * FIX2LONG(stepv);
            if (limv == KORB_NIL) return LONG2FIX(v);                       /* endless */
            double dl;
            if (korb_num_to_d(limv, &dl) && isinf(dl) && dl > 0) return LONG2FIX(v);   /* +∞ limit */
            if (FIXNUM_P(limv)) {   /* finite: 7.step(9) includes 9; a negative step counts down */
                const korb_sword_t lim = FIX2LONG(limv), st = FIX2LONG(stepv);
                const bool in = st > 0 ? (excl ? v < lim : v <= lim) : st < 0 ? (excl ? v > lim : v >= lim) : true;
                if (in) return LONG2FIX(v);
            }
        }
    }
    return KORB_NIL;
}
static RESULT korb_m_hash_zip(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    uint32_t k = KORB_SLICE_LEN(a);
    bool deleg = false;
    for (uint32_t j = 0; j < k && !deleg; j++) {
        const korb_value aj = KORB_SLICE_GET(a, j);
        if (!(KORB_ARRAY_P(aj) || KORB_RANGE_P(aj) || KORB_ARITHSEQ_P(aj))) deleg = true;
    }
    if (UNLIKELY(deleg)) {
        slots[0] = KORB_REF_GET(self);                    /* a Hash / Enumerable argument: to_a, then Enumerable#zip's rules */
        slots[0] = UNWRAP(korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_a", 4), 0, 0));
        return korb_m_ary_zip_core(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself, true);
    }
    uint32_t n = VAL2HASH(KORB_REF_GET(self))->len;
    slots[0] = (block == NULL) ? UNWRAP(korb_ary_new(c, slots, n)) : KORB_NIL;   /* dst (unused w/ block) */
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < n; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];
        CHECK(korb_hash_make_pair(c, slots + 5, &slots[1], &slots[2], &slots[3]));  /* pair at slots[3] */
        slots[4] = UNWRAP(korb_ary_new(c, slots + 5, k + 1));                /* row at slots[4] */
        korb_ref row = KORB_REF_AT(&slots[4]);
        CHECK(korb_ary_push_val(c, slots + 5, row, slots[3]));
        for (uint32_t j = 0; j < k; j++)
            CHECK(korb_ary_push_val(c, slots + 5, row, korb_zip_elem(KORB_SLICE_GET(a, j), i)));
        if (block != NULL) {
            RESULT r = korb_zip_en_yield(c, slots + 5, slots[4], block, def_env, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        } else {
            CHECK(korb_ary_push_val(c, slots + 5, dst, slots[4]));
        }
    }
    return RESULT_OK(block != NULL ? KORB_NIL : KORB_REF_GET(dst));
}
/* max/min over [k,v] pairs (Array#<=>: key then value). want: 1 max, -1 min. */
static RESULT korb_hash_minmax(CTX *c, korb_value *slots, korb_ref self, int want) {
    const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
    if (h->len == 0) return RESULT_OK(KORB_NIL);
    uint32_t best = 0;
    for (uint32_t i = 1; i < h->len; i++) {
        h = VAL2HASH(KORB_REF_GET(self));
        int kc = korb_cmp_full(c, korb_hash_pairs(h)[2*i], korb_hash_pairs(h)[2*best]);
        int cmp = (kc != 0) ? kc : korb_cmp_full(c, korb_hash_pairs(h)[2*i+1], korb_hash_pairs(h)[2*best+1]);
        if (UNLIKELY(cmp == 2)) {   /* a key / value with its own <=> (Gem::Version): compare the pairs as Array#<=> */
            slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
            CHECK(korb_hash_make_pair(c, slots + 5, &slots[0], &slots[1], &slots[2]));
            h = VAL2HASH(KORB_REF_GET(self));
            slots[0] = korb_hash_pairs(h)[2*best]; slots[1] = korb_hash_pairs(h)[2*best+1];
            CHECK(korb_hash_make_pair(c, slots + 5, &slots[0], &slots[1], &slots[3]));
            CHECK(korb_cmp_spaceship(c, slots + 5, slots[2], slots[3], &cmp));
            h = VAL2HASH(KORB_REF_GET(self));
        }
        if ((want > 0 && cmp > 0) || (want < 0 && cmp < 0)) best = i;
    }
    h = VAL2HASH(KORB_REF_GET(self));
    slots[0] = korb_hash_pairs(h)[2*best]; slots[1] = korb_hash_pairs(h)[2*best+1];
    CHECK(korb_hash_make_pair(c, slots + 3, &slots[0], &slots[1], &slots[2]));
    return RESULT_OK(slots[2]);
}
static RESULT korb_m_ary_min(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_hash_max(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (block != NULL) {   /* the block compares the pairs: Array#max */
        slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));
        return korb_m_ary_max(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
    }
    korb_sword_t n;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL && korb_to_index(KORB_SLICE_GET(a, 0), &n)) {  /* max(n) → n largest pairs */
        slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));
        return korb_ary_minmax_n(c, slots + 1, KORB_REF_AT(&slots[0]), 1, n, NULL, NULL, NULL);
    }
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* not an Integer count: Array#max coerces / raises */
        slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));
        return korb_m_ary_max(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL);
    }
    return korb_hash_minmax(c, slots, self,  1);
}
static RESULT korb_m_hash_min(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (block != NULL) {
        slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));
        return korb_m_ary_min(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
    }
    korb_sword_t n;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL && korb_to_index(KORB_SLICE_GET(a, 0), &n)) {  /* min(n) → n smallest pairs */
        slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));
        return korb_ary_minmax_n(c, slots + 1, KORB_REF_AT(&slots[0]), -1, n, NULL, NULL, NULL);
    }
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* not an Integer count: Array#min coerces / raises */
        slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));
        return korb_m_ary_min(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL);
    }
    return korb_hash_minmax(c, slots, self, -1);
}
/* group_by → Hash{ block_key => [[k,v], ...] } over pairs */
static RESULT korb_m_hash_group_by(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    (void)a; if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "group_by", 8)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    slots[0] = UNWRAP(korb_hash_new(c, slots, 4));     korb_ref h = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1])) {
        const KorbHash *hh = VAL2HASH(KORB_REF_GET(self));
        if (i >= hh->len) break;
        slots[1] = korb_hash_pairs(hh)[2*i]; slots[2] = korb_hash_pairs(hh)[2*i+1];
        CHECK(korb_hash_make_pair(c, slots + 5, &slots[1], &slots[2], &slots[3]));   /* pair at slots[3] */
        RESULT r = korb_hash_yield(c, slots + 5, block, def_env, cself, np, slots[1], slots[2]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[4] = r.value;                            /* key */
        int32_t idx = korb_hash_find(VAL2HASH(KORB_REF_GET(h)), slots[4]);
        if (idx < 0) {
            slots[5] = UNWRAP(korb_ary_new(c, slots + 6, 4));
            CHECK(korb_ary_push_val(c, slots + 6, KORB_REF_AT(&slots[5]), slots[3]));
            CHECK(korb_hash_set(c, slots + 6, h, KORB_REF_AT(&slots[4]), slots[5]));
        } else {
            slots[5] = korb_hash_pairs(VAL2HASH(KORB_REF_GET(h)))[2*idx+1];
            CHECK(korb_ary_push_val(c, slots + 6, KORB_REF_AT(&slots[5]), slots[3]));
        }
    }
    return RESULT_OK(KORB_REF_GET(h));
}
/* find_index → integer index of first pair where block truthy, else nil */
/* build [k,v] for pair i into slots[base..]; returns the pair korb_value rooted at slots[base+2]. */
static RESULT korb_hash_pair_at(CTX *c, korb_value *slots, korb_ref self, uint32_t i, korb_value *out) {
    const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
    slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    *out = slots[2];
    return RESULT_OK(slots[2]);
}
static RESULT korb_m_hash_find_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK_OPT1(c, slots, KORB_SLICE_LEN(a));
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    if (KORB_SLICE_LEN(a) >= 1) {                    /* find_index(pair): first index of matching [k,v] */
        for (uint32_t i = 0; i < VAL2HASH(KORB_REF_GET(self))->len; i++) {
            korb_value pair; CHECK(korb_hash_pair_at(c, slots, self, i, &pair));
            if (korb_value_eq(slots[2], KORB_SLICE_GET(a, 0))) return RESULT_OK(LONG2FIX(i));
        }
        return RESULT_OK(KORB_NIL);
    }
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "find_index", 10)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    korb_sword_t idx = 0;                                /* the call count, not the slot (a delete compacts the slots) */
    for (uint32_t i = 0; ; idx++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2*i];              /* key, rooted for the post-yield advance */
        RESULT r = korb_hash_yield(c, slots + 1, block, def_env, cself, np, slots[0], korb_hash_pairs(h)[2*i+1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) return RESULT_OK(LONG2FIX(idx));
        i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0]);
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_hash_count(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK_OPT1(c, slots, KORB_SLICE_LEN(a));
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    if (block != NULL && KORB_SLICE_LEN(a) == 0) {   /* count { |k,v| ... } */
        uint32_t np = korb_hash_pair_np(block, def_env, cself);
        korb_sword_t n = 0;
        for (uint32_t i = 0; ; ) {
            const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
            if (i >= h->len) break;
            slots[0] = korb_hash_pairs(h)[2*i];          /* key, rooted for the post-yield advance */
            RESULT r = korb_hash_yield(c, slots + 1, block, def_env, cself, np, slots[0], korb_hash_pairs(h)[2*i+1]);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) n++;
            i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[0]);
        }
        return RESULT_OK(LONG2FIX(n));
    }
    if (KORB_SLICE_LEN(a) >= 1) {                    /* count(pair): pairs == arg */
        korb_sword_t n = 0;
        for (uint32_t i = 0; i < VAL2HASH(KORB_REF_GET(self))->len; i++) {
            korb_value pair; CHECK(korb_hash_pair_at(c, slots, self, i, &pair));
            if (korb_value_eq(slots[2], KORB_SLICE_GET(a, 0))) n++;
        }
        return RESULT_OK(LONG2FIX(n));
    }
    return RESULT_OK(LONG2FIX(VAL2HASH(KORB_REF_GET(self))->len));
}
static RESULT korb_m_hash_reduce(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    uint32_t op_mid;
    /* argc 2 → sym form (op=a[1], init=a[0]), block IGNORED; argc 1 + no block →
     * sym form (op=a[0]); argc 1 + block → block form with init (the arg is the
     * seed even when it is a String — `h.inject("") { … }`); argc 0 → block. */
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
    if (sym_form) {                               /* reduce(:+) / reduce(init, :+) on [k,v] pairs [block ignored] */
        uint32_t na = na0;
        bool have_acc = (na >= 2);
        if (have_acc) slots[0] = KORB_SLICE_GET(a, 0);
        for (uint32_t i = 0; ; i++) {
            const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
            if (i >= h->len) break;
            slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];
            slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 2));   /* [k,v] pair */
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
            if (!have_acc) { slots[0] = slots[3]; have_acc = true; continue; }
            slots[4] = slots[0]; slots[5] = slots[3];           /* recv=acc, arg=pair */
            RESULT r = korb_send_impl_vis(c, slots + 6, op_mid, 0, 1, NULL, NULL, NULL, KORB_VIS_OUTSIDE);   /* public only (Bug #13592) */
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[0] = r.value;
        }
        return RESULT_OK(have_acc ? slots[0] : KORB_NIL);
    }
    uint32_t np = korb_entry_params_cnt(block);   /* acc + pair: block takes |acc, (k,v)| */
    const bool lam = def_env == KORB_BLK_FWD && KORB_PROC_P(*captured_self) && VAL2PROC(*captured_self)->is_lambda;   /* a lambda always gets (acc, pair) */
    bool have_acc = (KORB_SLICE_LEN(a) >= 1);     /* no init → first [k,v] pair seeds the accumulator */
    if (have_acc) slots[0] = KORB_SLICE_GET(a, 0);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        /* build [k,v] pair and yield (acc, pair) */
        slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];
        korb_value pair = UNWRAP(korb_ary_new(c, slots + 3, 2));
        slots[3] = pair;
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
        if (!have_acc) { slots[0] = slots[3]; have_acc = true; continue; }
        slots[4] = slots[0]; slots[5] = slots[3];
        RESULT r = korb_block_yield(c, slots + 6, block, def_env, &slots[4], (np >= 2 || lam || (block != KORB_BLK_CPROC && korb_entry_has_rest(block))) ? 2 : 1, captured_self);   /* |*a| gets acc and pair */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;
    }
    return RESULT_OK(have_acc ? slots[0] : KORB_NIL);
}
static RESULT korb_m_hash_each_wo(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (KORB_SLICE_LEN(a) < 1) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
    korb_kwargs_unmark(KORB_SLICE_GET(a, 0));    /* positional: yielded with every pair (to_enum keeps it too) */
    if (UNLIKELY(block == NULL)) {                /* no block → self.to_enum(:each_with_object, memo) */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "each_with_object", 16));
        slots[2] = KORB_SLICE_GET(a, 0);
        return korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 2, NULL, NULL, NULL);
    }
    slots[0] = KORB_SLICE_GET(a, 0);             /* memo */
    struct korb_yseq ys;
    CHECK(korb_yseq_init(c, slots + 4, &ys, block, def_env, captured_self));
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];
        korb_value pair = UNWRAP(korb_ary_new(c, slots + 3, 2));
        slots[3] = pair;
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
        korb_value argv[2] = { slots[3], slots[0] };   /* (pair, memo): korb_yseq_call copies them before anything collects */
        RESULT r = korb_yseq_call(c, &ys, argv, 2);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(slots[0]);
}
#undef HASH_REQ_BLOCK

