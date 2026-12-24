/* koruby — int_float_ext.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- more Integer / Float methods ---------------------------------------- */
static RESULT korb_m_int_self2(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
/* #clone for an always-frozen immediate (Integer/Float/Symbol/Rational/Complex,
 * nil/true/false): returns self, but honours the freeze: keyword — freeze:false
 * can't unfreeze an immutable value → ArgumentError (CRuby). */
static RESULT korb_m_immed_clone(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n >= 1) {
        const korb_value last = KORB_SLICE_GET(a, n - 1);
        const bool kw = KORB_HASH_P(last) && korb_kwargs_hash_p(last);   /* a braced Hash is a positional argument */
        if (UNLIKELY(!kw || n > 1))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", kw ? n - 1 : n);
        const korb_value freeze_k = ID2SYM(korb_intern_lit(c->vm, "freeze", 6));
        const KorbHash *const lh = VAL2HASH(last);
        for (uint32_t i = 0; i < lh->len; i++) {
            const korb_value k = korb_hash_pairs(lh)[2 * i];
            if (k != freeze_k && SYMBOL_P(k)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
        }
        const int32_t fi = korb_hash_find(VAL2HASH(last), ID2SYM(korb_intern_lit(c->vm, "freeze", 6)));
        if (fi >= 0) {
            const korb_value fv = korb_hash_pairs(VAL2HASH(last))[2 * fi + 1];
            if (UNLIKELY(fv != KORB_NIL && fv != KORB_TRUE && fv != KORB_FALSE))
                return korb_raise_bad_freeze(c, slots, fv);
            if (fv == KORB_FALSE)
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "can't unfreeze %s", korb_type_name(KORB_REF_GET(self)));
        }
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_int_abs2(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; const korb_value sv = KORB_REF_GET(self);
    if (!FIXNUM_P(sv)) { korb_mp_t z; korb_to_mpz(sv, z); korb_mp_mul(z, z, z); RESULT out = korb_big_from_mpz(c, slots, z); korb_mp_clear(z); return out; }
    korb_sword_t n = FIX2LONG(sv), r;
    if (__builtin_mul_overflow(n, n, &r) || !FIXABLE(r)) {
        korb_mp_t z; korb_to_mpz(sv, z); korb_mp_mul(z, z, z); RESULT out = korb_big_from_mpz(c, slots, z); korb_mp_clear(z); return out;
    }
    return RESULT_OK(LONG2FIX(r));
}
static RESULT korb_m_int_bits(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int mode) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_INTEGER_P(o))) {                   /* coerce a Float / #to_int object to an Integer (CRuby rb_to_int) */
        const uint32_t to_int_id = korb_intern_lit(c->vm, "to_int", 6);
        /* honors #respond_to?: without #to_int CRuby raises TypeError, not NoMethodError */
        if ((KORB_OBJECT_P(o) || KORB_FLOAT_P(o) || KORB_RATIONAL_P(o)) && korb_responds_to_coerce_p(c, slots, &o, to_int_id)) {
            slots[0] = o;
            RESULT tr = korb_send_impl(c, slots + 1, to_int_id, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
            if (UNLIKELY(!KORB_INTEGER_P(tr.value)))      /* CRuby rb_to_integer: "can't convert X into Integer (X#to_int gives Y)" */
                return korb_raise_conv_mismatch(c, slots + 1, slots[0], tr.value, "Integer", "to_int");
            o = tr.value;                                 /* the old o may have moved under the send */
        }
        if (UNLIKELY(!KORB_INTEGER_P(o)))
            return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
    }
    const korb_value sv = KORB_REF_GET(self);                 /* re-read: #to_int may have GC'd (self stays rooted) */
    if (LIKELY(FIXNUM_P(sv) && FIXNUM_P(o))) {
        const korb_sword_t m = FIX2LONG(o), n = FIX2LONG(sv) & m;
        const bool r = mode == 0 ? (n == 0) : mode == 1 ? (n != 0) : (n == m);   /* nobits/anybits/allbits */
        return RESULT_OK(r ? KORB_TRUE : KORB_FALSE);
    }
    slots[0] = o;                                         /* root o across the AND alloc + compare */
    RESULT ar = korb_int_bitwise(c, slots + 1, sv, o, 0);   /* self & o */
    if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
    bool r;
    if (mode == 2) r = (korb_int_cmp(ar.value, slots[0]) == 0);       /* allbits: (self & o) == o */
    else { const bool z = (korb_int_cmp(ar.value, LONG2FIX(0)) == 0); r = (mode == 0) ? z : !z; }
    return RESULT_OK(r ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_int_nobits(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_m_int_bits(c, slots, self, a, 0); }
static RESULT korb_m_int_anybits(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_int_bits(c, slots, self, a, 1); }
static RESULT korb_m_int_allbits(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_int_bits(c, slots, self, a, 2); }
/* korb_m_int_gcd / korb_m_int_lcm are defined earlier in the TU (integer.c). */
static RESULT korb_m_int_gcdlcm(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(!KORB_INTEGER_P(KORB_SLICE_GET(a, 0)))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not an integer");
    RESULT gr = korb_m_int_gcd(c, slots, self, a); if (UNLIKELY(gr.state != KORB_NORMAL)) return gr; slots[0] = gr.value;
    RESULT lr = korb_m_int_lcm(c, slots + 1, self, a); if (UNLIKELY(lr.state != KORB_NORMAL)) return lr; slots[1] = lr.value;
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref dst = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[1]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_flt_pow(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double e;
    if (UNLIKELY(!korb_num_to_d(KORB_SLICE_GET(a, 0), &e))) {
        korb_value ev = KORB_SLICE_GET(a, 0);
        if (KORB_OBJECT_P(ev) || KORB_COMPLEX_P(ev)) { bool h; RESULT cr = korb_try_coerce(c, slots, KORB_REF_GET(self), &ev, "**", 0, &h); if (h) return cr; }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "%s can't be coerced into Float", korb_coerce_fail_name(c, ev));
    }
    double base = korb_float_val(KORB_REF_GET(self));
    if (base < 0 && e != floor(e)) {                  /* negative base ^ non-integer → Complex */
        double mag = pow(-base, e);
        return korb_cpx_polar_pi(c, slots, mag, e);
    }
    return korb_float_new(c, slots, pow(base, e));
}
static RESULT korb_m_flt_angle(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; double d = korb_float_val(KORB_REF_GET(self));
    if (isnan(d)) return RESULT_OK(KORB_REF_GET(self));                      /* arg(NaN) = NaN */
    return signbit(d) ? korb_float_new(c, slots, M_PI) : RESULT_OK(LONG2FIX(0));  /* arg: 0 or PI; -0.0 → PI (signbit) */
}
static RESULT korb_num_between(CTX *c, korb_value *slots, korb_value self, korb_value lo, korb_value hi);
static RESULT korb_m_flt_between(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_num_between(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), KORB_SLICE_GET(a, 1));
}
static RESULT korb_m_flt_clamp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    double s = korb_float_val(KORB_REF_GET(self)), lo, hi;
    korb_value vlo, vhi;
    if (UNLIKELY(KORB_CLAMP_SLOW_P(a))) return korb_clamp_slow(c, slots, self, a);
    if (KORB_SLICE_LEN(a) == 1 && KORB_RANGE_P(KORB_SLICE_GET(a, 0))) {   /* clamp(lo..hi) */
        const KorbRange *r = VAL2RANGE(KORB_SLICE_GET(a, 0));
        if (UNLIKELY(r->exclude_end && r->rend != KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "cannot clamp with an exclusive range");
        vlo = r->rbegin; vhi = r->rend;
    } else { vlo = KORB_SLICE_GET(a, 0); vhi = KORB_SLICE_GET(a, 1); }
    if (vlo != KORB_NIL && vhi != KORB_NIL) {          /* CRuby: min must be <= max */
        double al, ah;
        if (UNLIKELY(!korb_num_to_d(vlo, &al) || !korb_num_to_d(vhi, &ah))) return korb_m_cmpbl_clamp(c, slots, self, a);   /* a user object bound: Comparable's <=> path */
        if (korb_num_to_d(vlo, &al) && korb_num_to_d(vhi, &ah) && (isnan(al) || isnan(ah)))   /* min <=> max is nil */
            return korb_raise_cmperr(c, slots, 0, vlo, vhi, false);
        if (korb_num_to_d(vlo, &al) && korb_num_to_d(vhi, &ah) && al > ah)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "min argument must be less than or equal to max argument");
    }
    if (UNLIKELY(isnan(s)) && (vlo != KORB_NIL || vhi != KORB_NIL))   /* NaN can't be compared with the bounds */
        return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), vlo != KORB_NIL ? vlo : vhi, false);
    if (vlo != KORB_NIL) {
        if (UNLIKELY(!korb_num_to_d(vlo, &lo))) return korb_m_cmpbl_clamp(c, slots, self, a);   /* a user object bound: Comparable's <=> path */
        if (UNLIKELY(isnan(lo))) return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), vlo, false);
        if (s < lo) return RESULT_OK(vlo);
    }
    if (vhi != KORB_NIL) {
        if (UNLIKELY(!korb_num_to_d(vhi, &hi))) return korb_m_cmpbl_clamp(c, slots, self, a);
        if (UNLIKELY(isnan(hi))) return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), vhi, false);
        if (s > hi) return RESULT_OK(vhi);
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_insert(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));    /* insert checks frozen upfront (even with no values) */
    korb_value iv = KORB_SLICE_GET(a, 0);
    korb_sword_t idx;
    if (UNLIKELY(!korb_to_index(iv, &idx))) {            /* coerce position via #to_int */
        RESULT cr = korb_coerce_to_int(c, slots, &iv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(iv, &idx)) return korb_raise_no_int(c, slots, iv);
    }
    uint32_t k = KORB_SLICE_LEN(a) - 1;
    if (k == 0) return RESULT_OK(KORB_REF_GET(self));
    if (UNLIKELY(!FIXNUM_P(KORB_SLICE_GET(a, 0)))) KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* #to_int ran Ruby (rb_ary_modify) */
    korb_sword_t orig = idx;
    uint32_t oldlen = VAL2ARY(KORB_REF_GET(self))->len;
    if (idx < 0) idx += (korb_sword_t)oldlen + 1;
    if (UNLIKELY(idx < 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too small for array; minimum: -%ld", (long)orig, (long)oldlen + 1);
    if (UNLIKELY(idx >= (korb_sword_t)INT32_MAX - (korb_sword_t)k)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld too big", (long)idx);   /* koruby's array length is 32-bit (as Array#[]=); (uint32_t)idx wrapped and nil-filled forever */
    uint32_t at = (uint32_t)idx;
    uint32_t pad = at > oldlen ? at - oldlen : 0;
    CHECK(korb_ary_ensure(c, slots, self, pad + k));
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
    if (at <= oldlen) {
        for (int32_t r = (int32_t)oldlen - 1; r >= (int32_t)at; r--) ARO_STORE(c, it, &it_d[r + k], it_d[r]);
        for (uint32_t j = 0; j < k; j++) ARO_STORE(c, it, &it_d[at + j], KORB_SLICE_GET(a, 1 + j));
        ary->len = oldlen + k;
    } else {
        for (uint32_t r = oldlen; r < at; r++) ARO_STORE(c, it, &it_d[r], KORB_NIL);
        for (uint32_t j = 0; j < k; j++) ARO_STORE(c, it, &it_d[at + j], KORB_SLICE_GET(a, 1 + j));
        ary->len = at + k;
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* Hash#sort without a block: by key (CRuby compares the whole [k,v] pairs) */
static RESULT korb_hash_sort_cmp_key(CTX *c, korb_value *slots, korb_value a, korb_value b, const void *ud, int *out) {
    (void)ud;
    const korb_value ka = korb_ary_ptr(VAL2ARY(a))[0], kb = korb_ary_ptr(VAL2ARY(b))[0];
    if (UNLIKELY(korb_cmp_needs_send(ka) || korb_cmp_needs_send(kb)))
        return korb_cmp_spaceship(c, slots, a, b, out);   /* whole pairs: Array#<=> dispatches the keys' own <=> (Gem::Version) */
    const int cmp = korb_cmp_full(c, ka, kb);
    if (UNLIKELY(cmp == 2 || cmp == 0)) return korb_cmp_spaceship(c, slots, a, b, out);   /* incomparable keys fail the whole-pair comparison; equal keys (1 and 1.0) leave it to the values */
    *out = cmp;
    return RESULT_OK(KORB_NIL);
}
/* Hash#sort → array of [k,v] pairs sorted by key; fetch_values(*keys) */
static RESULT korb_m_hash_sort(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    RESULT ar = korb_m_hash_to_a(c, slots, self, a);     /* pairs array (rooted via return) */
    if (ar.state != KORB_NORMAL) return ar;
    korb_ref dst = SLOTS_PUSH(slots, ar.value);
    if (block != NULL) {                                /* compare whole pairs (CRuby yields the [k,v] arrays) */
        const struct korb_sort_blk k = { block, def_env, cself };
        CHECK(korb_ary_sort_ref(c, slots, dst, korb_sort_cmp_block, &k));
    } else {
        CHECK(korb_ary_sort_ref(c, slots, dst, korb_hash_sort_cmp_key, NULL));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Hash#to_h [{ |k,v| [nk,nv] }] — without a block returns self; with a block
 * builds a new Hash from the [new_key, new_value] pairs the block returns. */
static RESULT korb_m_hash_to_h(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (block == NULL) {
        /* a plain Hash is answered as is, but a subclass instance must become a
         * real Hash (CRuby) */
        const korb_value sv = KORB_REF_GET(self);
        if (LIKELY(!(AROH_IS_GC_OBJECT(sv) && (((const AroObjectHeader *)(uintptr_t)sv)->flags & KORB_FL_HAS_KLASS))))
            return RESULT_OK(sv);
        {   /* a singleton class alone (`def h.foo`) leaves the class a plain Hash: self (rb_obj_class) */
            korb_value rk = korb_hdr_klass(sv);
            while (KORB_CLASS_P(rk) && VAL2CLASS(rk)->is_singleton) rk = VAL2CLASS(rk)->superclass;
            if (rk == korb_builtin_class_obj(c->vm, KORB_C_HASH)) return RESULT_OK(sv);
        }
        slots[0] = UNWRAP(korb_hash_new(c, slots, VAL2HASH(sv)->len));
        korb_ref plain = KORB_REF_AT(&slots[0]);
        for (uint32_t i = 0; ; i++) {
            const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
            if (i >= h->len) break;
            slots[1] = korb_hash_pairs(h)[2*i];
            slots[2] = korb_hash_pairs(h)[2*i+1];
            CHECK(korb_hash_set(c, slots + 3, plain, KORB_REF_AT(&slots[1]), slots[2]));
        }
        {   /* the plain copy keeps the default / default_proc / compare_by_identity (CRuby) */
            KorbHash *const d = VAL2HASH(KORB_REF_GET(plain));
            const KorbHash *const s0 = VAL2HASH(KORB_REF_GET(self));
            ARO_STORE(c, d, (korb_value *)(uintptr_t)&d->default_val,  s0->default_val);
            ARO_STORE(c, d, (korb_value *)(uintptr_t)&d->default_proc, s0->default_proc);
            if (s0->head.flags & KORB_FL_CMP_BY_ID) d->head.flags |= KORB_FL_CMP_BY_ID;
        }
        return RESULT_OK(KORB_REF_GET(plain));
    }
    slots[0] = UNWRAP(korb_hash_new(c, slots, 4));
    korb_ref nh = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];
        RESULT r = korb_block_yield(c, slots + 3, block, def_env, &slots[1], 2, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[3] = r.value;
        if (UNLIKELY(!KORB_ARRAY_P(slots[3]))) {          /* a pair may be any #to_ary object */
            const char *const cls = korb_coerce_name(c, slots[3]);
            const RESULT cr = korb_coerce_to_ary_x(c, slots + 4, &slots[3], true);   /* nil → "wrong element type" below */
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (UNLIKELY(cr.value != KORB_TRUE) || !KORB_ARRAY_P(slots[3]))
                return korb_raise(c, slots + 4, KORB_E_TYPE, 0,
                                  "wrong element type %s (expected array)", cls);
        }
        /* the pair must be exactly [key, value] — a different length is an
         * ArgumentError, not a type error */
        if (UNLIKELY(VAL2ARY(slots[3])->len != 2))
            return korb_raise(c, slots + 4, KORB_E_ARGUMENT, 0,
                              "element has wrong array length (expected 2, was %u)", VAL2ARY(slots[3])->len);
        slots[4] = korb_ary_ptr(VAL2ARY(slots[3]))[0];     /* new key */
        slots[5] = korb_ary_ptr(VAL2ARY(slots[3]))[1];     /* new value */
        CHECK(korb_hash_set(c, slots + 6, nh, KORB_REF_AT(&slots[4]), slots[5]));
    }
    return RESULT_OK(KORB_REF_GET(nh));
}
static RESULT korb_m_hash_fetch_values(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, KORB_SLICE_LEN(a))));
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        int32_t idx = korb_hash_find(h, KORB_SLICE_GET(a, j));
        if (idx < 0) {
            if (block != NULL) {                          /* block form: yield the missing key, use its result */
                slots[1] = KORB_SLICE_GET(a, j);         /* root the key across the yield */
                korb_kwargs_unmark(slots[1]);
                RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                CHECK(korb_ary_push_val(c, slots + 2, dst, r.value));
                continue;
            }
            {   char *kb = NULL; size_t ksz = 0; FILE *km = open_memstream(&kb, &ksz);
                if (km) { korb_fprint_inspect(c, km, KORB_SLICE_GET(a, j)); fclose(km); }
                char msg[512]; snprintf(msg, sizeof msg, "key not found: %s", kb ? kb : "");
                free(kb);
                return korb_raise_key(c, slots + 1, KORB_REF_GET(self), KORB_SLICE_GET(a, j), msg);   /* KeyError w/ #receiver + #key */
            }
        }
        CHECK(korb_ary_push_val(c, slots + 1, dst, korb_hash_pairs(h)[2 * idx + 1]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

/* delete_if/reject!(keep_when_false) and keep_if/select!(keep_when_true), in-place */
static RESULT korb_ary_to_enum(CTX *c, korb_value *slots, korb_ref self, const char *meth);   /* fwd (array_enum.c) */
static RESULT korb_ary_filter_bang(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *cself, bool keep_truthy, bool ret_nil_if_unchanged, const char *meth) {
    if (UNLIKELY(block == NULL)) return korb_ary_to_enum(c, slots, self, meth);   /* no block → an Enumerator */
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* CRuby raises FrozenError upfront, even on an empty array */
    uint32_t w = 0; bool changed = false;
    for (uint32_t r = 0; ; r++) {
        KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        if (r >= ary->len) break;
        slots[0] = korb_ary_ptr(ary)[r];                    /* root elem across the yield */
        RESULT res = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
        if (UNLIKELY(res.state != KORB_NORMAL)) {          /* block raised/broke: finalize like CRuby */
            /* keep the survivors decided so far ([0,w)) + the unprocessed tail
             * ([r,len), incl. the current element), dropping the already-deleted
             * ones ([w,r)); then propagate the non-normal state. */
            KorbArray *a2 = VAL2ARY(KORB_REF_GET(self));
            if (w < r && w < a2->len) {                    /* left-shift the tail down over the deleted gap */
                KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* frozen in the block: CRuby's ensure raises */
                a2 = VAL2ARY(KORB_REF_GET(self));              /* the raise path may have collected */
                const uint32_t tail = r < a2->len ? a2->len - r : 0;   /* the block may have shrunk it */
                for (uint32_t k = 0; k < tail; k++) ARO_STORE(c, korb_ary_owner(a2), &korb_ary_ptr(a2)[w + k], korb_ary_ptr(a2)[r + k]);
                const uint32_t newlen = w + tail;
                for (uint32_t k = newlen; k < a2->len; k++) ARO_STORE(c, korb_ary_owner(a2), &korb_ary_ptr(a2)[k], KORB_NIL);
                a2->len = newlen;
            }
            return res;
        }
        bool kept = (KORB_TRUTHY(res.value) == keep_truthy);
        if (kept) {
            KorbArray *a2 = VAL2ARY(KORB_REF_GET(self));
            if (w != r) {
                KORB_CHECK_FROZEN(c, slots + 1, KORB_REF_GET(self));   /* the block may have frozen it (rb_ary_store) */
                a2 = VAL2ARY(KORB_REF_GET(self));
                if (UNLIKELY(w >= a2->len)) {                  /* the block shrank it: rb_ary_store grows it, nil-filled */
                    while (VAL2ARY(KORB_REF_GET(self))->len < w) CHECK(korb_ary_push_val(c, slots + 1, self, KORB_NIL));
                    CHECK(korb_ary_push_val(c, slots + 1, self, slots[0]));
                } else ARO_STORE(c, korb_ary_owner(a2), &korb_ary_ptr(a2)[w], slots[0]);
            }
            w++;
        } else changed = true;
    }
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    if (w < ary->len) {                                    /* a block that shrank it leaves len <= w: nothing to cut (CRuby's ensure) */
        KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
        ary = VAL2ARY(KORB_REF_GET(self));
        for (uint32_t r = w; r < ary->len; r++) ARO_STORE(c, korb_ary_owner(ary), &korb_ary_ptr(ary)[r], KORB_NIL);
        ary->len = w;
    }
    if (ret_nil_if_unchanged && !changed) return RESULT_OK(KORB_NIL);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_ary_delete_if(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { (void)a; return korb_ary_filter_bang(c, slots, self, block, def_env, cself, false, false, "delete_if"); }
static RESULT korb_m_ary_reject_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { (void)a; return korb_ary_filter_bang(c, slots, self, block, def_env, cself, false, true, "reject!"); }
static RESULT korb_m_ary_keep_if(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { (void)a; return korb_ary_filter_bang(c, slots, self, block, def_env, cself, true, false, "keep_if"); }
static RESULT korb_m_ary_select_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { (void)a; return korb_ary_filter_bang(c, slots, self, block, def_env, cself, true, true, "select!"); }

static RESULT korb_hash_pair_at(CTX *c, korb_value *slots, korb_ref self, uint32_t i, korb_value *out);
static RESULT korb_m_hash_take_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) { slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern_lit(c->vm, "take_while", 10)); return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[1])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2*i]; slots[2] = korb_hash_pairs(h)[2*i+1];   /* the block may delete them */
        RESULT r = korb_hash_yield(c, slots + 3, block, def_env, cself, np, slots[1], slots[2]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (!KORB_TRUTHY(r.value)) break;
        slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 2));
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
        CHECK(korb_ary_push_val(c, slots + 4, dst, slots[3]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_hash_sum(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    CHECK(korb_hash_pair_lambda_check(c, slots, self, block, def_env, cself));
    if (block == NULL) {                              /* sum(init): fold init + [k,v] over pairs via + */
        uint32_t plus_mid = korb_intern_lit(c->vm, "+", 1);
        slots[0] = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : LONG2FIX(0);   /* acc = init (default 0), rooted */
        for (uint32_t i = 0; i < VAL2HASH(KORB_REF_GET(self))->len; i++) {
            korb_value pair; CHECK(korb_hash_pair_at(c, slots + 1, self, i, &pair));   /* pair at slots[3] */
            slots[4] = slots[0]; slots[5] = slots[3];                            /* recv=acc, arg=pair */
            RESULT r = korb_send_impl(c, slots + 6, plus_mid, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[0] = r.value;
        }
        return RESULT_OK(slots[0]);
    }
    uint32_t np = korb_hash_pair_np(block, def_env, cself);
    /* Integers fold in C; from the first other value (Float, Rational, an Array, a
     * Bignum) the rest are collected and Array#sum finishes, with its float compensation */
    slots[0] = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : LONG2FIX(0);   /* init (rooted) */
    slots[1] = KORB_NIL;                                                         /* the collected rest */
    korb_sword_t acc = 0;
    if (!FIXNUM_P(slots[0])) slots[1] = UNWRAP(korb_ary_new(c, slots + 2, 8));
    else acc = FIX2LONG(slots[0]);
    for (uint32_t i = 0; ; i = korb_hash_adv_i(VAL2HASH(KORB_REF_GET(self)), i, slots[2])) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[2] = korb_hash_pairs(h)[2*i];           /* key, rooted for the post-yield advance */
        RESULT r = korb_hash_yield(c, slots + 3, block, def_env, cself, np, slots[2], korb_hash_pairs(h)[2*i+1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (LIKELY(slots[1] == KORB_NIL) && FIXNUM_P(r.value) &&
            !__builtin_add_overflow(acc, FIX2LONG(r.value), &acc) && acc >= FIXNUM_MIN && acc <= FIXNUM_MAX)
            continue;
        slots[3] = r.value;
        if (slots[1] == KORB_NIL) {                   /* switch: the Integer total so far is the first element */
            if (FIXNUM_P(r.value)) acc -= FIX2LONG(r.value);   /* undo the add that overflowed */
            slots[1] = UNWRAP(korb_ary_new(c, slots + 4, 8));
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[1]), LONG2FIX(acc)));
            slots[0] = LONG2FIX(0);
        }
        CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[1]), slots[3]));
    }
    if (slots[1] == KORB_NIL) return RESULT_OK(LONG2FIX(acc));
    slots[2] = slots[1]; slots[3] = slots[0];         /* rest.sum(init) */
    return korb_send(c, slots + 4, korb_intern_lit(c->vm, "sum", 3), 0, 1);
}

static RESULT korb_m_obj_false(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)self;(void)a; return RESULT_OK(KORB_FALSE); }

/* minus: rb_ary_diff, which pushes what self holds at i after the lookup in a set (a #hash / #eql? may have changed it) */
static inline __attribute__((always_inline)) RESULT korb_ary_difference(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const bool minus) {
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {  /* difference(*arrays): coerce each via #to_ary */
        korb_value ov = KORB_SLICE_GET(a, k);
        if (UNLIKELY(!KORB_ARRAY_P(ov))) {
            RESULT cr = korb_coerce_to_ary(c, slots, &ov);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, KORB_SLICE_GET(a, k)));
            KORB_REF_SET(KORB_SLICE_REF(a, k), ov);
        }
    }
    /* rb_ary_difference_multi: an argument is a set only when both it and self are longer than KORB_ARY_SMALL */
    const uint32_t na = KORB_SLICE_LEN(a), n = VAL2ARY(KORB_REF_GET(self))->len;
    struct korb_hset *const sets = na ? calloc(na, sizeof(struct korb_hset)) : NULL;   /* hs == NULL: scanned */
    if (na && !sets) abort();
    RESULT r = RESULT_OK(KORB_NIL);
    for (uint32_t k = 0; k < na && r.state == KORB_NORMAL; k++)
        if (n > KORB_ARY_SMALL && VAL2ARY(KORB_SLICE_GET(a, k))->len > KORB_ARY_SMALL) r = korb_hset_of(c, slots, &sets[k], KORB_SLICE_REF(a, k));
    korb_ref dst = SLOTS_PUSH(slots, KORB_NIL);
    if (LIKELY(r.state == KORB_NORMAL)) {
        const RESULT ar = korb_ary_new(c, slots, 4);
        if (LIKELY(ar.state == KORB_NORMAL)) KORB_REF_SET(dst, ar.value); else r = ar;
    }
    for (uint32_t i = 0; r.state == KORB_NORMAL && i < VAL2ARY(KORB_REF_GET(self))->len; i++) {
        slots[0] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];   /* e, rooted across #hash / #eql? + push */
        bool removed = false;
        for (uint32_t k = 0; k < na && !removed && r.state == KORB_NORMAL; k++) {
            if (sets[k].hs) { uint64_t h; uint32_t j; r = korb_hset_find(c, slots + 1, &sets[k], KORB_SLICE_REF(a, k), slots[0], &h, &j, &removed); }
            else r = korb_ary_includes_eql(c, slots + 1, KORB_SLICE_REF(a, k), slots[0], &removed);
        }
        if (r.state == KORB_NORMAL && !removed) {
            if (minus && UNLIKELY(sets[0].vis)) slots[0] = i < VAL2ARY(KORB_REF_GET(self))->len ? korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i] : KORB_NIL;
            r = korb_ary_push_val(c, slots + 1, dst, slots[0]);
        }
    }
    for (uint32_t k = 0; k < na; k++) if (sets[k].hs) korb_hset_free(&sets[k]);
    free(sets);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_difference(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ary_difference(c, slots, self, a, false); }
static RESULT korb_m_ary_minus(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_ary_difference(c, slots, self, a, true); }
RESULT korb_sub_slow(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line) {
    korb_value l = KORB_REF_GET(lhs);
    if (KORB_ARRAY_P(l)) {                            /* Array - Array → set difference */
        slots[0] = rhs;
        return korb_m_ary_minus(c, slots + 1, lhs, KORB_SLICE_MAKE(slots, 1));
    }
    if (KORB_SET_P(l)) { slots[0] = rhs; return korb_m_set_diff(c, slots + 1, lhs, KORB_SLICE_MAKE(&slots[0], 1)); }   /* Set - → difference */
    return korb_binop_or_nomethod(c, slots, lhs, rhs, "-", line);
}
static RESULT korb_m_ary_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));    /* modify-check before coercing the argument */
    slots[0] = KORB_SLICE_GET(a, 0);                    /* other (rooted; possibly coerced) */
    if (UNLIKELY(!KORB_ARRAY_P(slots[0]))) {            /* #to_ary before mutating self (a wrong-typed one raises) */
        korb_value ov = slots[0];
        const RESULT cr = korb_coerce_to_ary(c, slots + 1, &ov);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        slots[0] = ov;
        if (cr.value != KORB_TRUE) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, ov));
    }
    if (slots[0] == KORB_REF_GET(self)) return RESULT_OK(KORB_REF_GET(self));   /* a.replace(a) is a no-op (clear-then-copy would empty it) */
    VAL2ARY(KORB_REF_GET(self))->len = 0;               /* clear, then copy other */
    const uint32_t on = VAL2ARY(slots[0])->len;
    for (uint32_t i = 0; i < on; i++)
        CHECK(korb_ary_push_val(c, slots + 1, self, korb_ary_ptr(VAL2ARY(slots[0]))[i]));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_hash_drop(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_sword_t n;
    if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 0), &n))) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));   /* #to_int; Bignum is RangeError */
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "attempt to drop negative size");
    uint32_t len = VAL2HASH(KORB_REF_GET(self))->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = (uint32_t)n; i < len; i++) {
        const KorbHash *h = VAL2HASH(KORB_REF_GET(self));
        if (i >= h->len) break;
        slots[0] = korb_hash_pairs(h)[2*i]; slots[1] = korb_hash_pairs(h)[2*i+1];
        korb_value pair = UNWRAP(korb_ary_new(c, slots + 2, 2));
        slots[2] = pair;
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

/* dup: shallow copy. Immutables (fixnum/symbol/nil/true/false/float) return self;
 * String/Array/Hash get a fresh shallow copy. */
/* Run the copy hook on the new object at slots[1] with the original as its one
 * positional argument (plus clone's freeze: Hash when there is one). */


static RESULT korb_m_obj_dup(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (below) */
/* Run the copy hook on the new object at slots[1] with the original as its one
 * positional argument (plus clone's freeze: Hash when there is one). */
/* clone: give the copy at slots[1] its own copy of the source's singleton class,
 * unless it already has one.  Uses slots[2..]. */
static RESULT korb_clone_singleton(CTX *c, korb_value *slots, korb_ref self) {
    const korb_value src = KORB_REF_GET(self);
    if (!AROH_IS_GC_OBJECT(src) || KORB_CLASS_P(src) || !AROH_IS_GC_OBJECT(slots[1]) ||
        !(((const AroObjectHeader *)(uintptr_t)src)->flags & KORB_FL_HAS_KLASS)) return RESULT_OK(KORB_NIL);
    const korb_value ov = korb_klass_override_get(c->vm, src);
    if (!KORB_CLASS_P(ov) || !VAL2CLASS(ov)->is_singleton) return RESULT_OK(KORB_NIL);
    if (((const AroObjectHeader *)(uintptr_t)slots[1])->flags & KORB_FL_HAS_KLASS) {
        const korb_value dv = korb_klass_override_get(c->vm, slots[1]);
        if (KORB_CLASS_P(dv) && VAL2CLASS(dv)->is_singleton) return RESULT_OK(KORB_NIL);
    }
    slots[2] = slots[1]; slots[3] = ov;
    CHECK(korb_singleton_copy(c, slots + 4, slots[2], slots[3]));
    slots[1] = slots[2];
    return RESULT_OK(KORB_NIL);
}
/* CRuby's init_copy carries the source's finalizers to the copy (#dup and #clone)
 * before the copy hook, so an #initialize_dup can undefine them (Tempfile does).
 * The registry is Ruby-side; the VM flag keeps this off the path until one exists.
 * The copy is at slots[1]. */
static RESULT korb_copy_finalizers(CTX *c, korb_value *slots, korb_ref self) {
    if (LIKELY(!c->vm->finalizers_active) || !AROH_IS_GC_OBJECT(slots[1])) return RESULT_OK(KORB_NIL);
    /* define_finalizer gives its object an id, so one without has nothing to copy (railsbench dups
     * 110k objects per iteration once Rails registered a single finalizer) */
    const korb_value orig = KORB_REF_GET(self);
    if (!AROH_IS_GC_OBJECT(orig) || korb_oid_find(c->vm, orig) == KORB_NIL) return RESULT_OK(KORB_NIL);
    slots[2] = korb_const_get(c->vm, korb_intern_lit(c->vm, "ObjectSpace", 11));
    slots[3] = KORB_REF_GET(self);
    slots[4] = slots[1];
    const RESULT fr = korb_send_impl(c, slots + 5, korb_intern_lit(c->vm, "__copy_finalizers__", 19),
                                     0, 2, NULL, NULL, NULL);
    if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
    slots[1] = slots[4];   /* re-read: the callback allocates and may have moved the copy */
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_copy_hook(CTX *c, korb_value *slots, korb_ref self, uint32_t hook_mid, const korb_value *hook_kw, bool *fin_done) {
    if (!*fin_done) { *fin_done = true; CHECK(korb_copy_finalizers(c, slots, self)); }
    /* clone copies the singleton class BEFORE the hook: a singleton
     * #initialize_copy runs, and sees its methods (CRuby rb_obj_clone) */
    if (hook_kw != NULL) CHECK(korb_clone_singleton(c, slots, self));
    slots[2] = KORB_REF_GET(self);                      /* orig (arg); recv = the new object at slots[1] */
    if (hook_kw == NULL || *hook_kw == KORB_NIL) return korb_send_impl(c, slots + 3, hook_mid, 0, 1, NULL, NULL, NULL);
    slots[3] = *hook_kw;                                 /* clone's freeze: keywords — read from the caller's rooted slot */
    return korb_send_impl(c, slots + 4, hook_mid, 0, 2, NULL, NULL, NULL);
}
/* Copy the source's generic (side-table) ivars onto the fresh copy at *pdst.
 * CRuby copies ivars before the copy hook, so a user #initialize_copy can still
 * overwrite them.  No-op unless the source has any. */
static RESULT korb_copy_gen_ivars(CTX *c, korb_value *slots, korb_ref self, korb_value *pdst) {
    const korb_value src = KORB_REF_GET(self);
    if (!AROH_IS_GC_OBJECT(src) || !(((const AroObjectHeader *)(uintptr_t)src)->flags & KORB_FL_HAS_IVARS)) return RESULT_OK(*pdst);
    if (!AROH_IS_GC_OBJECT(*pdst)) return RESULT_OK(*pdst);
    for (uint32_t i = 0; ; i++) {
        const korb_value h = korb_objivar_hash_of(c->vm, KORB_REF_GET(self));   /* re-read: ivar_set GCs */
        if (h == KORB_NIL || i >= VAL2HASH(h)->len) break;
        slots[0] = korb_hash_pairs(VAL2HASH(h))[2 * i];
        slots[1] = korb_hash_pairs(VAL2HASH(h))[2 * i + 1];
        CHECK(korb_ivar_set(c, slots + 2, KORB_REF_AT(pdst), slots[0], slots[1]));
    }
    return RESULT_OK(*pdst);
}
/* Shared body of #dup and #clone.  `hook_mid` is the copy hook CRuby runs on the
 * new object (initialize_dup / initialize_clone); `hook_kw` is the freeze: Hash
 * clone passes along, or nil. */
/* The class a copy should carry.  A singleton class is transparent here: #dup
 * drops the singleton but KEEPS the real class under it (CRuby), so a Hash
 * subclass that had `def h.foo` still dups to the subclass — koruby's override
 * table holds only ONE class per object, so the singleton had been hiding it.
 * KORB_NIL when the copy needs no entry (a plain builtin). */
static korb_value korb_copy_klass(CTX *c, korb_value ov, korb_value src)
{
    /* A Module/Class needs no entry: korb_class_dup already gave the copy its
     * OWN singleton holding copies of the source's class methods.  Handing back
     * the source's singleton would share it, so the copy's undef/define would
     * reach the original (rspec-expectations dups RSpec and undefs .configuration). */
    if (KORB_CLASS_P(src)) return KORB_NIL;
    while (KORB_CLASS_P(ov) && VAL2CLASS(ov)->is_singleton) ov = VAL2CLASS(ov)->superclass;
    if (!KORB_CLASS_P(ov)) return KORB_NIL;
    return (ov == korb_builtin_class_obj(c->vm, korb_class_of(src))) ? KORB_NIL : ov;
}
static RESULT korb_mutex_s_new(CTX *c, korb_value *slots);   /* fwd (thread.c) */
/* A String / Array / Hash copy whose content CRuby makes in #initialize_copy (rb_str_replace, rb_ary_replace,
 * rb_hash_replace): a user's #initialize_copy, #initialize_dup or #initialize_clone stands in for it, so the copy
 * starts empty and the hook runs (`class Array; def initialize_copy(*) = nil; end; [1].dup` is []). */
static RESULT korb_m_str_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_ary_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_hash_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static bool korb_copy_hook_user_p(CTX *c, const korb_value v, const uint32_t hook_mid) {
    const korb_value k = korb_dispatch_class(c, v);
    if (!KORB_CLASS_P(k)) return false;
    korb_value def = KORB_NIL;   /* through the method cache: every String / Array / Hash copy asks (railsbench: 2 walks a copy, 1% of instructions) */
    const struct korb_method *const h = korb_mcache_find(c->vm, k, hook_mid, &def);
    if (h != NULL && def != korb_builtin_class_obj(c->vm, KORB_C_OBJECT) && def != c->vm->kernel_mod) return true;   /* a user's initialize_dup / _clone */
    const struct korb_method *const ic = korb_mcache_find(c->vm, k, korb_intern_lit(c->vm, "initialize_copy", 15), &def);
    if (ic == NULL || ic->kind != KORB_METHOD_CFUNC) return ic != NULL;
    return !(ic->rfn == korb_m_str_replace || ic->rfn == korb_m_ary_replace || ic->rfn == korb_m_hash_replace);
}
/* Kernel#dup / clone of a class with no allocator: CRuby's rb_obj_alloc raises (also through bind_call). */
static __attribute__((noinline, cold)) RESULT
korb_raise_noalloc(CTX *const c, korb_value *const slots, const korb_value cls)
{
    char cnm[192];
    korb_class_qname_into(c, cls, cnm, sizeof cnm);
    return korb_raise(c, slots, KORB_E_TYPE, 0, "allocator undefined for %s", cnm);
}
/* A Struct dup / clone with a user copy hook around: the members start nil and Struct#initialize_copy fills them (CRuby
 * rb_struct_init_copy), so a hook that skips super leaves them nil.  Cold: only when such a hook was ever defined. */
static __attribute__((noinline, cold)) int
korb_struct_copy_blank_p(CTX *const c, const korb_value cls, const uint32_t ivar_sym)
{
    const korb_value mem = VAL2CLASS(cls)->members;
    if (!KORB_ARRAY_P(mem)) return 0;
    for (uint32_t i = 0; i < VAL2ARY(mem)->len; i++)
        if (korb_member_ivar_sym(c->vm, korb_ary_ptr(VAL2ARY(mem))[i]) == ID2SYM(ivar_sym)) return 1;   /* a Struct member: nil */
    return 0;
}
static RESULT korb_obj_copy_impl(CTX *c, korb_value *slots, korb_ref self, uint32_t hook_mid, const korb_value *hook_kw) {
    bool klass_done = false;   /* the copy's class was set before its hook ran */
    bool fin_done = false;   /* finalizers copied (korb_copy_hook does it before the hook) */
    const korb_value v = KORB_REF_GET(self);
    if (UNLIKELY(KORB_CLASS_P(v) && !VAL2CLASS(v)->is_module && !VAL2CLASS(v)->is_singleton &&
                 VAL2CLASS(v)->superclass == KORB_NIL))   /* BasicObject */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't copy the root class");
    /* preserve the subclass: a builtin-subclass instance dups to the same class */
    const bool sub = AROH_IS_GC_OBJECT(v) && (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS);
    slots[0] = sub ? korb_klass_override_get(c->vm, v) : KORB_NIL;   /* override class (rooted across the copy) */
    /* String/Array/Hash/Set build the copy without dispatching #initialize_copy
     * (the default is a no-op — a plain builtin can't override it).  A subclass or
     * singleton CAN, so dispatch it in the tail below only when `sub` (zero cost
     * for a plain String#dup). */
    bool need_initcopy = false, gen_done = false;   /* gen_done: generic (side-table) ivars already copied */
    const bool user_hook = UNLIKELY(c->vm->copy_hook_user) && (KORB_STRING_P(v) || KORB_ARRAY_P(v) || KORB_HASH_P(v)) &&
                           korb_copy_hook_user_p(c, v, hook_mid);
    if (user_hook) {                                     /* an empty one of the kind; the hook fills it (or not) */
        if (KORB_STRING_P(v)) { slots[1] = UNWRAP(korb_str_new(c, slots + 1, "", 0)); KORB_STR_ENC_SET(slots[1], KORB_ENC_BINARY); }
        else if (KORB_ARRAY_P(v)) slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));
        else slots[1] = UNWRAP(korb_hash_new(c, slots + 1, 0));
        need_initcopy = true;
    } else if (KORB_STRING_P(v)) {
        uint32_t len = VAL2STR(v)->len;
        KorbString *r = korb_str_alloc(c, slots + 1, len);
        memcpy(korb_str_ptr_w(r), korb_str_ptr(VAL2STR(KORB_REF_GET(self))), len);   /* re-read after alloc */
        KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(KORB_REF_GET(self)));   /* preserve encoding */
        KORB_STR_CR_SET(r, KORB_STR_CR(VAL2STR(KORB_REF_GET(self))));     /* the same bytes: the same coderange */
        slots[1] = (korb_value)r;
        need_initcopy = true;
    } else if (KORB_ARRAY_P(v)) {
        uint32_t n = VAL2ARY(v)->len;
#if KORB_ARY_SHARE
        if (n >= KORB_ARY_SHARE_MIN) slots[1] = UNWRAP(korb_ary_view_new(c, slots + 1, self, 0, n));   /* ARYSHARE: the first write copies */
        else
#endif
        {
            slots[1] = UNWRAP(korb_ary_new(c, slots + 1, n));
            KorbArray *const da = VAL2ARY(slots[1]);
            ARO_STORE_BULK(c, korb_ary_owner(da), korb_ary_ptr(da), korb_ary_ptr(VAL2ARY(KORB_REF_GET(self))), n);
            da->len = n;
        }
        need_initcopy = true;
    } else if (KORB_HASH_P(v)) {
        slots[1] = UNWRAP(korb_hash_copy_table(c, slots + 1, self));
        KorbHash *const dh = VAL2HASH(slots[1]);            /* preserve default value / default_proc */
        const KorbHash *const sh = VAL2HASH(KORB_REF_GET(self));
        ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->default_val, sh->default_val);
        ARO_STORE(c, dh, (korb_value *)(uintptr_t)&dh->default_proc, sh->default_proc);
        need_initcopy = true;
    } else if (KORB_SET_P(v)) {                            /* copy a Set (dup returned self before) */
        const uint32_t sn = UNLIKELY(sub) ? 0 : VAL2ARY(korb_set_elems_of(v))->len;   /* a subclass: empty, Set#initialize_copy fills it (a hook that skips super leaves it empty, CRuby) */
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, sn));   /* fresh element copy */
        korb_ref cp = KORB_REF_AT(&slots[1]);
        for (uint32_t i = 0; i < sn; i++)
            CHECK(korb_ary_push_val(c, slots + 2, cp, korb_ary_ptr(VAL2ARY(korb_set_elems_of(KORB_REF_GET(self))))[i]));
        RESULT sr = korb_set_from_array_id(c, slots + 2, cp, !sub && VAL2SET(KORB_REF_GET(self))->by_identity);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        slots[1] = sr.value;
        need_initcopy = true;
    } else if (KORB_METHOD_P(v)) {                         /* Method/UnboundMethod → fresh (unfrozen) shallow copy */
        slots[1] = v;                                      /* root the source across the alloc */
        KorbMethod *m = korb_alloc(c, slots + 2, sizeof(KorbMethod), KORB_OBJ_METHOD);
        const KorbMethod *src = VAL2METH(slots[1]);        /* re-read: alloc may have GC-moved the source */
        m->mid = src->mid; m->unbound = src->unbound; m->missing = src->missing;
        m->default_new = src->default_new; m->from_super = src->from_super; m->mro_pos = src->mro_pos; m->entry = src->entry;
        korb_klass_word_sync(c, (korb_value)(uintptr_t)m);
        ARO_STORE(c, m, (korb_value *)(uintptr_t)&m->recv,  src->recv);
        ARO_STORE(c, m, (korb_value *)(uintptr_t)&m->owner, src->owner);
        slots[1] = (korb_value)m;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
    } else if (KORB_FIBER_P(v)) {                          /* CRuby: a copy of a Fiber is an uninitialized one (rep NULL; every use raises FiberError) */
        KorbFiber *const nf = korb_alloc(c, slots + 1, sizeof(KorbFiber), KORB_OBJ_FIBER);
        nf->rep = NULL;
        slots[1] = (korb_value)nf;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_REGEXP) {   /* Regexp → fresh copy (was aliasing self) */
        if (UNLIKELY(VAL2RE(v)->flags & KORB_RE_UNINIT)) return korb_raise(c, slots, KORB_E_TYPE, 0, "uninitialized Regexp");
        slots[1] = v;                                      /* root the source across the alloc */
        KorbRegexp *nre = korb_alloc(c, slots + 2, sizeof(KorbRegexp), KORB_OBJ_REGEXP);
        const KorbRegexp *sre = VAL2RE(slots[1]);          /* re-read: alloc may have GC-moved the source */
        nre->ci = sre->ci; nre->flags = sre->flags; nre->to_s = KORB_NIL;
        ARO_STORE(c, nre, (korb_value *)(uintptr_t)&nre->source, sre->source);
        slots[1] = (korb_value)nre;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        if (sub) {   /* a Regexp subclass: its #initialize_copy must see the class */
            const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self));
            if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); }
            klass_done = true;
        }
        slots[2] = KORB_REF_GET(self);                   /* CRuby calls #initialize_copy(orig) after copying */
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_RANGE) {   /* Range → fresh (unfrozen) copy (literals/Range.new are frozen) */
        slots[1] = v;                                      /* root the source across the alloc */
        KorbRange *nr = korb_alloc(c, slots + 2, sizeof(KorbRange), KORB_OBJ_RANGE);
        nr->exclude_end = 0;
        nr->head.flags |= KORB_FL_RANGE_UNINIT;            /* Range#initialize_copy fills it (CRuby), so a hook that skips super leaves it empty */
        ARO_STORE(c, nr, (korb_value *)(uintptr_t)&nr->rbegin, KORB_NIL);
        ARO_STORE(c, nr, (korb_value *)(uintptr_t)&nr->rend,   KORB_NIL);
        slots[1] = (korb_value)nr;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        if (sub) { const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self)); if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); } klass_done = true; }   /* a subclass's #initialize_copy must see the class */
        slots[2] = KORB_REF_GET(self);                    /* CRuby calls #initialize_copy(orig) after copying */
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_MATCHDATA) {   /* MatchData → fresh shallow copy (was aliasing self) */
        slots[1] = v;                                      /* root the source across the alloc */
        const korb_value fv = UNWRAP(korb_md_subject_x(c, slots + 2, slots[1], true));   /* a frozen subject: the copy needs no bytes of its own */
        slots[2] = fv;
        KorbMatchData *nm = korb_alloc(c, slots + 3, sizeof(KorbMatchData), KORB_OBJ_MATCHDATA);
        const KorbMatchData *sm = (const KorbMatchData *)(uintptr_t)slots[1];   /* re-read: alloc may have GC-moved the source */
        ARO_STORE(c, nm, (korb_value *)(uintptr_t)&nm->subject, sm->subject);
        ARO_STORE(c, nm, (korb_value *)(uintptr_t)&nm->regexp,  sm->regexp);
        ARO_STORE(c, nm, (korb_value *)(uintptr_t)&nm->offsets, sm->offsets);
        ARO_STORE(c, nm, (korb_value *)(uintptr_t)&nm->sbuf, (korb_value)(uintptr_t)VAL2STR(sm->subject)->buf);
        nm->slen = sm->slen;
        slots[1] = (korb_value)nm;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        if (sub) { const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self)); if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); } klass_done = true; }   /* a subclass's #initialize_copy must see the class */
        slots[2] = KORB_REF_GET(self);                    /* CRuby calls #initialize_copy(orig) after copying */
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_ENUMERATOR) {   /* Enumerator → fresh copy (was aliasing self, so a dup shared the iteration cursor) */
        /* an uninitialized source is copied as is: #initialize_copy (Chain / Product's own, else Enumerator's) raises with CRuby's message */
        slots[1] = v;                                      /* root the source across the alloc */
        KorbEnumerator *ne = korb_alloc(c, slots + 2, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
        const KorbEnumerator *se = (const KorbEnumerator *)(uintptr_t)slots[1];   /* re-read: alloc may have GC-moved the source */
        ne->cursor = 0;                                    /* a copy starts its own external iteration (CRuby) */
        ne->mode = se->mode; ne->op = se->op; ne->lazy = se->lazy;
        korb_klass_word_sync(c, (korb_value)(uintptr_t)ne);
        ne->size_inf = se->size_inf; ne->size_unknown = se->size_unknown;
        ne->size = se->size;
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->values,    se->values);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->desc,      se->desc);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->source,    se->source);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->ops,       se->ops);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->size_proc, se->size_proc);
        slots[1] = (korb_value)ne;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        if (sub) { const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self)); if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); } klass_done = true; }   /* a subclass's #initialize_copy must see the class */
        slots[2] = KORB_REF_GET(self);                    /* CRuby calls #initialize_copy(orig) after copying */
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_BINDING) {   /* Binding → fresh (unfrozen) shallow copy */
        slots[1] = v;                                      /* root the source across the alloc */
        KorbBinding *nb = korb_alloc(c, slots + 2, sizeof(KorbBinding), KORB_OBJ_BINDING);
        const KorbBinding *sb = VAL2BIND(slots[1]);     /* re-read: alloc may have GC-moved the source */
        nb->name_syms = sb->name_syms; nb->name_cnt = sb->name_cnt; nb->src_node = sb->src_node;
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->env,   sb->env);
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->self,  sb->self);
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->extra, KORB_NIL);
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->cref,  sb->cref);
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->outer_cref, sb->outer_cref);
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->refine_set, sb->refine_set);
        ARO_STORE(c, nb, (korb_value *)(uintptr_t)&nb->cvar, sb->cvar);
        nb->method_mid = sb->method_mid;
        nb->nest = sb->nest; nb->nest_cnt = sb->nest_cnt;
        slots[1] = (korb_value)nb;
        if (VAL2BIND(KORB_REF_GET(self))->extra != KORB_NIL) {   /* own Hash, shared boxes (korb_bind_extra_set) */
            slots[2] = UNWRAP(korb_hash_new(c, slots + 2, 4));
            for (uint32_t i = 0; i < VAL2HASH(VAL2BIND(KORB_REF_GET(self))->extra)->len; i++) {
                const korb_value *const kv = korb_hash_pairs(VAL2HASH(VAL2BIND(KORB_REF_GET(self))->extra));
                slots[3] = kv[2 * i]; slots[4] = kv[2 * i + 1];
                CHECK(korb_hash_set(c, slots + 5, KORB_REF_AT(&slots[2]), KORB_REF_AT(&slots[3]), slots[4]));
            }
            ARO_STORE(c, VAL2BIND(slots[1]), (korb_value *)(uintptr_t)&VAL2BIND(slots[1])->extra, slots[2]);
        }
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_PROC) {   /* Proc → fresh (unfrozen) shallow copy */
        slots[1] = v;                                      /* root the source across the alloc */
        KorbProc *np = korb_alloc(c, slots + 2, sizeof(KorbProc), KORB_OBJ_PROC);
        const KorbProc *sp = VAL2PROC(slots[1]);           /* re-read: alloc may have GC-moved the source */
        np->iseq = sp->iseq; np->sym_mid = sp->sym_mid; np->is_lambda = sp->is_lambda;
        np->refined_copy = sp->refined_copy;
        np->builtin_params = sp->builtin_params;
        ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->env,  sp->env);
        ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->self, sp->self);
        ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->meth, sp->meth);   /* a Method#to_proc copy keeps its Method (== and #hash) */
        ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->refine_set, sp->refine_set);   /* a Proc#refined copy stays refined */
        ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->eval_cref, sp->eval_cref);
        ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->eval_outer_cref, sp->eval_outer_cref);
        slots[1] = (korb_value)np;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        if (sub) {   /* a Proc subclass: its own #initialize_dup/clone must see the class.
                      * self is re-read: the copy's alloc may have moved the source. */
            const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self));
            if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); } }
        /* CRuby calls #initialize_copy(orig) after copying (default no-op; a user override runs). */
        slots[2] = KORB_REF_GET(self);
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_EXCEPTION) {   /* Exception → fresh copy (was aliasing self) */
        slots[1] = v;                                      /* root the source across the alloc */
        KorbException *ne = korb_alloc(c, slots + 2, sizeof(KorbException), KORB_OBJ_EXCEPTION);
        const KorbException *se = VAL2EXC(slots[1]);        /* re-read: alloc may have GC-moved the source */
        ne->etype = se->etype; ne->line = se->line; ne->bt_user = se->bt_user;   /* a set backtrace has no positions, on the copy too */
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->msg,       se->msg);
        korb_exc_class_set(c, ne, se->exc_class);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->cause,     se->cause);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->backtrace, se->backtrace);
        ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->ivars,     KORB_NIL);
        slots[1] = (korb_value)ne;                              /* result (rooted) */
        if (VAL2EXC(KORB_REF_GET(self))->ivars != KORB_NIL) {   /* dup the ivar side-hash so the copy is independent */
            slots[2] = VAL2EXC(KORB_REF_GET(self))->ivars;
            RESULT hd = korb_m_obj_dup(c, slots + 3, KORB_REF_AT(&slots[2]), KORB_SLICE_MAKE(NULL, 0));
            if (UNLIKELY(hd.state != KORB_NORMAL)) return hd;
            ARO_STORE(c, VAL2EXC(slots[1]), (korb_value *)(uintptr_t)&VAL2EXC(slots[1])->ivars, hd.value);
        }
        /* CRuby calls #initialize_copy(orig) after copying (default no-op; a user override runs) */
        slots[2] = KORB_REF_GET(self);
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (KORB_OBJECT_P(v)) {                         /* user object → fresh instance, shallow-copy ivars */
        const korb_value rk0 = korb_obj_real_klass(v);
        bool blank = false;   /* a Struct's members are left to its #initialize_copy */
        if (UNLIKELY(KORB_CLASS_P(rk0) && VAL2CLASS(rk0)->alloc_plain != 1)) {   /* once per class: 3 = no allocator (Encoding) */
            (void)korb_class_alloc_plain(c, rk0);
            if (UNLIKELY(VAL2CLASS(rk0)->alloc_plain == 3)) return korb_raise_noalloc(c, slots, rk0);
            blank = VAL2CLASS(rk0)->alloc_plain == 5 || (VAL2CLASS(rk0)->alloc_plain == 4 && c->vm->copy_hook_user);
        }
        /* a C extension's T_DATA: a fresh one from the class's allocator (CRuby's rb_obj_alloc) */
        const korb_value copy_class = KORB_OBJ_MAIN_P(v) && hook_kw == NULL
            ? korb_builtin_class_obj(c->vm, KORB_C_OBJECT) : rk0;
        slots[1] = UNWRAP(korb_obj_new(c, slots + 1, copy_class));
        korb_ref dst = KORB_REF_AT(&slots[1]);
        const uint32_t sid0 = VAL2OBJ(KORB_REF_GET(self))->shape_id;   /* re-read self (obj_new GC'd; `v` is stale) */
        const uint32_t nv = c->vm->shapes[sid0].ivar_count;
        if (nv) {
            uint32_t *const syms = (uint32_t *)malloc((size_t)nv * sizeof(uint32_t));   /* libc: stable across GC */
            if (UNLIKELY(!syms)) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "out of memory");
            for (uint32_t sid = sid0; sid; ) { const struct korb_shape *s = &c->vm->shapes[sid]; if (s->ivar_count >= 1 && s->ivar_count <= nv) syms[s->ivar_count - 1] = s->edge_sym; sid = s->parent; }
            for (uint32_t i = 0; i < nv; i++) {
                int bk = 0;
                if (UNLIKELY(blank)) {
                    const korb_value bcls = korb_obj_real_klass(KORB_REF_GET(self));
                    if (VAL2CLASS(bcls)->alloc_plain == 5) {   /* a Time: its hidden "@__" ivars are not copied (Time#initialize_copy fills them) */
                        const char *const nm = korb_sym_name(c->vm, syms[i]);
                        if (nm[0] == '@' && nm[1] == '_' && nm[2] == '_') continue;
                    } else bk = korb_struct_copy_blank_p(c, bcls, syms[i]);
                }
                if (UNLIKELY(bk == 2)) continue;
                slots[2] = UNLIKELY(bk == 1) ? KORB_NIL : korb_obj_iv(VAL2OBJ(KORB_REF_GET(self)))[i];   /* re-read self (ivar_set GCs) */
                RESULT ir = korb_ivar_set(c, slots + 3, dst, ID2SYM(syms[i]), slots[2]);
                if (UNLIKELY(ir.state != KORB_NORMAL)) { free(syms); return ir; }
            }
            free(syms);
        }
        if (sub) {                                       /* the class first: what the hook extends the copy with stays */
            const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self));
            if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); }
            klass_done = true;
        }
        /* CRuby calls #initialize_copy(orig) on the new object after copying the
         * ivars — the default is a no-op here, but a user override runs its logic. */
        slots[2] = KORB_REF_GET(self);                   /* orig (arg); recv = the new object at slots[1] */
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    } else if (KORB_MUTEX_P(v)) {                          /* Mutex → a fresh unlocked one, not the same lock */
        slots[1] = UNWRAP(korb_mutex_s_new(c, slots + 1));
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
        gen_done = true;
        if (sub) {
            const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self));
            if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); } }
        CHECK(korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done));
    } else if (KORB_CLASS_P(v)) {                          /* Module/Class → anonymous copy with its own method table */
        if (UNLIKELY(VAL2CLASS(v)->is_singleton)) return korb_raise(c, slots, KORB_E_TYPE, 0, "can't copy singleton class");
        RESULT cr = korb_class_dup(c, slots + 1, v);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        slots[1] = cr.value;
        CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));   /* before the hook, which may read them */
        gen_done = true;
        CHECK(korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done));
    } else if (UNLIKELY(AROH_IS_GC_OBJECT(v) && (KORB_ARITHSEQ_P(v) || KORB_THREAD_P(v)))) {   /* no allocator (CRuby): not a copy of self */
        return korb_raise_noalloc(c, slots, korb_class_obj_of(c, v));
    } else {
        return RESULT_OK(v);   /* immediate / no special copy */
    }
    if (!gen_done) CHECK(korb_copy_gen_ivars(c, slots + 2, self, &slots[1]));
    if (sub && !klass_done) {   /* dup keeps the builtin-subclass class but NOT the singleton.
                  * self is re-read: the copy's alloc may have moved the source. */
        const korb_value dk = korb_copy_klass(c, slots[0], KORB_REF_GET(self));
        if (dk != KORB_NIL) { slots[0] = dk; korb_klass_override_set(c, slots[1], slots[0]); } }
    if (need_initcopy && (sub || user_hook)) {            /* String/Array/Hash/Set subclass, or a user hook: run it now that the class is set */
        RESULT icr = korb_copy_hook(c, slots, self, hook_mid, hook_kw, &fin_done);
        if (UNLIKELY(icr.state != KORB_NORMAL)) return icr;
    }
    if (!fin_done) CHECK(korb_copy_finalizers(c, slots, self));   /* a copy with no hook to run */
    return RESULT_OK(slots[1]);
}
/* A copied Regexp (and Data) comes back frozen: CRuby freezes it in #initialize_copy
 * (re.c reg_copy), so even clone(freeze: false) is frozen.  A subclass instance
 * is the one exception, the same class test as every other Regexp path. */
static RESULT korb_re_copy_freeze(const RESULT r) {
    if (r.state == KORB_NORMAL && AROH_IS_GC_OBJECT(r.value) &&
        KORB_OBJ_TYPE(r.value) == KORB_OBJ_REGEXP &&
        !(((const AroObjectHeader *)(uintptr_t)r.value)->flags & KORB_FL_HAS_KLASS))
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |= KORB_FL_FROZEN;
    else if (r.state == KORB_NORMAL && KORB_OBJECT_P(r.value) && KORB_CLASS_P(korb_obj_real_klass(r.value)) && VAL2CLASS(korb_obj_real_klass(r.value))->is_data)
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |= KORB_FL_FROZEN;   /* so is a Data (data.c's initialize_copy) */
    return r;
}
static RESULT korb_m_obj_dup(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    return korb_re_copy_freeze(korb_obj_copy_impl(c, slots, self, korb_intern_lit(c->vm, "initialize_dup", 14), NULL));
}
/* Object#clone(freeze: nil) — like dup, but copies the frozen state (unless
 * freeze: false), and freeze: true forces it.  (Singleton-class copy not done.) */
static RESULT korb_m_obj_clone(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int fmode = -1;                                       /* -1 preserve, 0 unfreeze, 1 freeze */
    bool kw_nil = false;                                  /* clone(freeze: nil): CRuby hands #initialize_clone no keyword */
    const uint32_t n = KORB_SLICE_LEN(a);
    const bool has_kw = n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, n - 1));   /* a braced Hash is positional */
    if (UNLIKELY(n > (has_kw ? 1u : 0u)))   /* clone(freeze: nil): no positional */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", n - (has_kw ? 1u : 0u));
    if (has_kw) {
        const korb_value h = KORB_SLICE_GET(a, n - 1);
        const korb_value freeze_k = ID2SYM(korb_intern_lit(c->vm, "freeze", 6));
        for (uint32_t i = 0; i < VAL2HASH(h)->len; i++) {
            const korb_value k = korb_hash_pairs(VAL2HASH(h))[2 * i];
            if (UNLIKELY(k != freeze_k && SYMBOL_P(k))) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
        }
        const int32_t fi = korb_hash_find(VAL2HASH(h), ID2SYM(korb_intern_lit(c->vm, "freeze", 6)));
        if (fi >= 0) {
            const korb_value fv = korb_hash_pairs(VAL2HASH(h))[2 * fi + 1];
            if (UNLIKELY(fv != KORB_NIL && fv != KORB_TRUE && fv != KORB_FALSE))   /* clone(freeze:) accepts only true/false/nil */
                return korb_raise_bad_freeze(c, slots, fv);
            fmode = (fv == KORB_NIL) ? -1 : (KORB_TRUTHY(fv) ? 1 : 0);
            kw_nil = fv == KORB_NIL;
        }
    }
    /* CRuby hands #initialize_clone the freeze: keywords it was given, and only
     * those — a plain clone passes none. */
    slots[0] = (has_kw && !kw_nil) ? KORB_SLICE_GET(a, n - 1) : KORB_NIL;
    RESULT r = korb_obj_copy_impl(c, slots + 1, self, korb_intern_lit(c->vm, "initialize_clone", 16), &slots[0]);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    korb_value sv2 = KORB_REF_GET(self);   /* re-fetch: korb_m_obj_dup GC-moved the receiver */
    /* the frozen state is read after the copy hooks (CRuby rb_obj_clone: an #initialize_copy that freezes the original makes the clone frozen) */
    const bool self_frozen = AROH_IS_GC_OBJECT(sv2) && (((const AroObjectHeader *)(uintptr_t)sv2)->flags & KORB_FL_FROZEN) &&
                             !(KORB_STRING_P(sv2) && KORB_STR_TMPLOCKED_P(((const AroObjectHeader *)(uintptr_t)sv2)->flags)) &&   /* locked, not frozen */
                             !korb_ary_cow_p(sv2);
    /* clone (unlike dup) carries the singleton class, so singleton methods
     * survive.  A Module/Class copy already got its own from korb_class_dup. */
    const bool self_sub = AROH_IS_GC_OBJECT(sv2) && !KORB_CLASS_P(sv2) &&
                          (((const AroObjectHeader *)(uintptr_t)sv2)->flags & KORB_FL_HAS_KLASS);
    if (self_sub && AROH_IS_GC_OBJECT(r.value)) {   /* a copy whose kind ran no hook: attach it now */
        slots[1] = r.value;
        CHECK(korb_clone_singleton(c, slots, self));
        r.value = slots[1]; sv2 = KORB_REF_GET(self);     /* the singleton copy allocates */
    }
    if (((fmode == 1) || (fmode == -1 && self_frozen)) && AROH_IS_GC_OBJECT(r.value)) {
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |= KORB_FL_FROZEN;
        if (KORB_ARRAY_P(r.value)) ((AroObjectHeader *)(uintptr_t)r.value)->flags &= (uint16_t)~KORB_FL_ARY_COW;   /* a shared copy (ARYSHARE) becomes really frozen, as #freeze does */
        const korb_value sc = korb_own_singleton_class(c->vm, r.value);   /* its copied singleton too (CRuby rb_freeze_singleton_class) */
        if (KORB_CLASS_P(sc)) ((AroObjectHeader *)(uintptr_t)sc)->flags |= KORB_FL_FROZEN;
    }
    /* #clone preserves chilled status (a plain clone of a literal is still a
     * literal as far as the warning is concerned); an explicit freeze: true
     * ends it, exactly as #freeze does. */
    if (AROH_IS_GC_OBJECT(r.value) && KORB_STRING_P(r.value) && fmode != 1 &&
        AROH_IS_GC_OBJECT(sv2) && (((const AroObjectHeader *)(uintptr_t)sv2)->flags & KORB_FL_CHILLED))
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |=
            (uint16_t)(KORB_FL_CHILLED | KORB_FL_FROZEN |
                       (((const AroObjectHeader *)(uintptr_t)sv2)->flags & KORB_FL_CHILLED_SYM));
    return korb_re_copy_freeze(r);
}

/* in-place reverse of items[lo, hi) — no alloc, so pointers are stable. */
static void korb_ary_rev_range(CTX *c, KorbArray *const ary, uint32_t lo, uint32_t hi) {
    void *const it = korb_ary_owner(ary); korb_value *const d = korb_ary_ptr(ary);
    while (lo + 1 < hi + 1 && lo < hi) {       /* lo < hi (guard wrap) */
        hi--;
        korb_value t = d[lo];
        ARO_STORE(c, it, &d[lo], d[hi]);
        ARO_STORE(c, it, &d[hi], t);
        lo++;
    }
}
static RESULT korb_m_ary_reverse_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    korb_ary_rev_range(c, ary, 0, ary->len);
    return RESULT_OK(KORB_REF_GET(self));
}
/* d[0, k) <-> d[k, 2k) in fixed 4-word copies (vector moves; the two blocks are disjoint). */
static inline void
korb_words_swap_halves(korb_value *const d, const uint32_t k)
{
    uint32_t i = 0;
    for (; i + 4 <= k; i += 4) {
        korb_value lo[4], hi[4];
        memcpy(lo, d + i, sizeof lo); memcpy(hi, d + k + i, sizeof hi);
        memcpy(d + i, hi, sizeof hi); memcpy(d + k + i, lo, sizeof lo);
    }
    for (; i < k; i++) { const korb_value t = d[i]; d[i] = d[k + i]; d[k + i] = t; }
}
static RESULT korb_m_ary_rotate_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    korb_sword_t cnt = 1;
    if (KORB_SLICE_LEN(a) >= 1) {
        korb_value cv = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_to_index(cv, &cnt))) {        /* coerce via #to_int */
            slots[0] = cv;                                /* the original, rooted for the message */
            RESULT cr = korb_coerce_to_int(c, slots + 1, &cv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(cv, &cnt)) return korb_raise_no_int(c, slots + 1, cv);
        }
    }
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));       /* NUM2LONG(arg) comes before rb_ary_modify */
    KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
    uint32_t n = ary->len;
    if (n > 1) {
        const uint32_t k = LIKELY((uint64_t)cnt < n) ? (uint32_t)cnt   /* in range: no division */
                           : (uint32_t)(((cnt % (korb_sword_t)n) + (korb_sword_t)n) % (korb_sword_t)n);   /* normalize */
        if (k == 0) return RESULT_OK(KORB_REF_GET(self));
        void *const it = korb_ary_owner(ary); korb_value *const it_d = korb_ary_ptr(ary);
        if (k == n - k) {                            /* rotate!(n / 2), optcarrot's 16-cell pixel ring by 8: a permutation in place */
            korb_words_swap_halves(it_d, k);
            ARO_WB_HOLDER(c, it);
        } else if (n <= 256) {                       /* small: snapshot + 2 bulk stores */
            korb_value tmp[256];
            memcpy(tmp, it_d, n * sizeof(korb_value));
            ARO_STORE_BULK(c, it, it_d, tmp + k, n - k);
            ARO_STORE_BULK(c, it, it_d + (n - k), tmp, k);
        } else {                                     /* 3-reverse: no scratch */
            korb_ary_rev_range(c, ary, 0, k);
            korb_ary_rev_range(c, ary, k, n);
            korb_ary_rev_range(c, ary, 0, n);
        }
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* A shallow copy of the operand: the block may mutate it, the iteration must not see that (CRuby). */
static RESULT korb_prod_snap(CTX *c, korb_value *slots, const korb_value src) {
    slots[0] = src;
    slots[1] = UNWRAP(korb_ary_new(c, slots + 2, VAL2ARY(slots[0])->len));
    korb_ref d = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i++) CHECK(korb_ary_push_val(c, slots + 2, d, korb_ary_ptr(VAL2ARY(slots[0]))[i]));
    return RESULT_OK(slots[1]);
}
/* product(other, ...) → cartesian product as an array of rows. */
static RESULT korb_m_ary_product(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    const uint32_t na = KORB_SLICE_LEN(a);
    /* collect [self, *args] into a rooted array, coercing each arg via #to_ary. */
    korb_ref cargs = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, na + 1)));
    if (block != NULL) { slots[1] = UNWRAP(korb_prod_snap(c, slots + 1, KORB_REF_GET(self))); CHECK(korb_ary_push_val(c, slots, cargs, slots[1])); }
    else CHECK(korb_ary_push_val(c, slots, cargs, KORB_REF_GET(self)));
    for (uint32_t j = 0; j < na; j++) {
        slots[0] = KORB_SLICE_GET(a, j);
        if (!KORB_ARRAY_P(slots[0])) {                   /* coerce a #to_ary object to an Array (method_missing-aware) */
            if (KORB_OBJECT_P(slots[0])) {
                korb_value cv = slots[0];
                const RESULT cr = korb_check_funcall(c, slots + 1, &cv, korb_intern_lit(c->vm, "to_ary", 6));
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (UNLIKELY(cr.value != KORB_FALSE && !KORB_ARRAY_P(cv)))
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Array (%s#to_ary gives %s)",
                                      korb_coerce_name(c, KORB_SLICE_GET(a, j)), korb_coerce_name(c, KORB_SLICE_GET(a, j)), korb_coerce_name(c, cv));
                slots[0] = cv;
            }
            if (UNLIKELY(!KORB_ARRAY_P(slots[0])))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Array", korb_coerce_name(c, KORB_SLICE_GET(a, j)));
        }
        if (block != NULL) { slots[1] = UNWRAP(korb_prod_snap(c, slots + 1, slots[0])); slots[0] = slots[1]; }
        CHECK(korb_ary_push_val(c, slots + 1, cargs, slots[0]));
    }
    const uint32_t k = na + 1;                            /* self + args */
    korb_ref ibuf;                                        /* lens[k] + idx[k], GC-managed: no cap on the number of arrays (CRuby) */
    {
        char *const z = calloc(k, 2 * sizeof(uint32_t));
        if (UNLIKELY(z == NULL)) abort();
        const RESULT br = korb_str_new(c, slots, z, k * (uint32_t)(2 * sizeof(uint32_t)));
        free(z);
        ibuf = SLOTS_PUSH(slots, UNWRAP(br));
    }
    #define ARR_J(j) (VAL2ARY(korb_ary_ptr(VAL2ARY(KORB_REF_GET(cargs)))[(j)]))
    #define LENS ((uint32_t *)korb_str_data_w(KORB_REF_GET(ibuf)))   /* re-read: an allocation may move it */
    #define IDX (LENS + k)
    uint64_t total = 1;
    for (uint32_t j = 0; j < k; j++) {
        const uint32_t lj = LENS[j] = ARR_J(j)->len;
        /* CRuby raises RangeError when the number of products can't fit; koruby
         * array sizes are uint32, so cap at INT32_MAX (also avoids uint64 overflow
         * silently wrapping and then looping to exhaustion). */
        if (lj != 0 && total > (uint64_t)0x7fffffff / lj) {
            if (block == NULL) {   /* CRuby: RangeError only when the count overflows a long; otherwise the allocation fails */
                uint64_t t = 1; bool ovf = false;
                for (uint32_t r = 0; r < k && !ovf; r++) { const uint64_t l = ARR_J(r)->len; if (l != 0 && t > (uint64_t)INT64_MAX / l) ovf = true; else t *= l; }
                if (ovf) return korb_raise(c, slots, KORB_E_RANGE, 0, "too big to product");
                return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
            }
            total = UINT64_MAX;                       /* with a block nothing is collected: just iterate (CRuby) */
            for (uint32_t r = j; r < k; r++) { LENS[r] = ARR_J(r)->len; if (LENS[r] == 0) total = 0; }
            break;
        }
        total *= lj;
    }
    /* with a block: yield each combination, return self (no result array) */
    if (block != NULL) {
        if (total == 0) return RESULT_OK(KORB_REF_GET(self));
        for (uint64_t t = 0; t < total; t++) {
            slots[0] = UNWRAP(korb_ary_new(c, slots + 1, k));   /* row at slots[0] */
            korb_ref row = KORB_REF_AT(&slots[0]);
            for (uint32_t j = 0; j < k; j++) CHECK(korb_ary_push_val(c, slots + 1, row, korb_ary_ptr(ARR_J(j))[IDX[j]]));
            RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            for (int j = (int)k - 1; j >= 0; j--) { if (++IDX[j] < LENS[j]) break; IDX[j] = 0; }
        }
        return RESULT_OK(KORB_REF_GET(self));
    }
    uint32_t capa = total > 0 && total < 0x40000000ull ? (uint32_t)total : 4;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, capa)));
    if (total == 0) return RESULT_OK(KORB_REF_GET(dst));
    for (uint64_t t = 0; t < total; t++) {
        slots[0] = UNWRAP(korb_ary_new(c, slots, k));    /* row, rooted at slots[0] */
        korb_ref row = KORB_REF_AT(&slots[0]);
        for (uint32_t j = 0; j < k; j++) {
            korb_value e = korb_ary_ptr(ARR_J(j))[IDX[j]];
            CHECK(korb_ary_push_val(c, slots + 1, row, e));
        }
        CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        for (int j = (int)k - 1; j >= 0; j--) { if (++IDX[j] < LENS[j]) break; IDX[j] = 0; }
    }
    #undef LENS
    #undef IDX
    #undef ARR_J
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_ary_fetch_values(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, KORB_SLICE_LEN(a))));
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        slots[1] = KORB_SLICE_GET(a, j);                 /* original index arg (rooted; yielded as-is) */
        korb_sword_t idx;
        if (UNLIKELY(!korb_to_index(slots[1], &idx))) {   /* coerce a non-Integer index via #to_int */
            korb_value iv2 = slots[1];
            RESULT cr = korb_coerce_to_int(c, slots + 2, &iv2);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(iv2, &idx)) return korb_raise_no_int(c, slots, iv2);
        }
        const KorbArray *ary = VAL2ARY(KORB_REF_GET(self));
        korb_sword_t n = ary->len, orig = idx;
        if (idx < 0) idx += n;
        if (idx < 0 || idx >= n) {
            if (block != NULL) {                          /* block form: yield the original index, use its result */
                RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                CHECK(korb_ary_push_val(c, slots + 2, dst, r.value));
                continue;
            }
            return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld outside of array bounds: -%ld...%ld", (long)orig, (long)n, (long)n);
        }
        CHECK(korb_ary_push_val(c, slots + 2, dst, korb_ary_ptr(ary)[idx]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

/* one?: exactly one truthy element (or exactly one block-truthy element). */
static RESULT korb_m_ary_one(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    const bool has_pat = KORB_SLICE_LEN(a) >= 1;
    if (UNLIKELY(has_pat && block != NULL)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "given block not used"));   /* the pattern wins */
    slots[0] = has_pat ? KORB_SLICE_GET(a, 0) : KORB_NIL;           /* pattern (rooted) */
    uint32_t cnt = 0;
    for (uint32_t i = 0; ; i++) {
        if (i >= VAL2ARY(KORB_REF_GET(self))->len) break;
        slots[1] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        bool t;
        if (has_pat) {
            CHECK(korb_pat_eq(c, slots + 2, slots[0], slots[1], &t));   /* pattern === element */
        } else if (block != NULL) {
            RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            t = KORB_TRUTHY(r.value);
        } else {
            t = KORB_TRUTHY(slots[1]);
        }
        if (t && ++cnt > 1) return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(cnt == 1 ? KORB_TRUE : KORB_FALSE);
}

