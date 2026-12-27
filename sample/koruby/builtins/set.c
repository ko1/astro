/* koruby — set.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- Set ------------------------------------------------------------------
 * `elems` is the ordered member Array every reader iterates; `tbl` is a KorbHash
 * (member → true) kept in the same order.  Membership goes through tbl, so it is
 * O(1) and buckets by the insertion-time #hash like CRuby: a member mutated
 * after insertion is found neither by its old nor its new value.  Every write
 * goes through korb_set_add / korb_set_remove to keep the two in step. */
static RESULT korb_set_alloc(CTX *c, korb_value *slots, const bool by_id) {
    slots[0] = UNWRAP(korb_ary_new(c, slots, 0));
    slots[1] = UNWRAP(korb_hash_new(c, slots + 1, 4));
    if (by_id) ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_CMP_BY_ID;
    KorbSet *const s = korb_alloc(c, slots + 2, sizeof(KorbSet), KORB_OBJ_SET);
    s->by_identity = by_id;
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->elems, slots[0]);
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->tbl, slots[1]);
    return RESULT_OK((korb_value)s);
}
/* index of `needle` in set (-1 if absent); may dispatch #hash / #eql?.  Uses slots[0..]. */
static RESULT korb_set_find(CTX *c, korb_value *slots, const korb_value set, const korb_value needle, int32_t *idx) {
    slots[0] = VAL2SET(set)->tbl;
    RESULT err;
    *idx = korb_hash_find_ctx(c, slots + 1, KORB_REF_AT(&slots[0]), needle, &err);
    return err;
}
static RESULT korb_set_add(CTX *c, korb_value *slots, korb_ref sref, const korb_value e, bool *added) {
    if (UNLIKELY(VAL2SET(KORB_REF_GET(sref))->iter_lev != 0)) {   /* during #each only a member already there */
        int32_t idx;
        CHECK(korb_set_find(c, slots, KORB_REF_GET(sref), e, &idx));
        if (idx < 0) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "can't add a new item into set during iteration");
        *added = false;
        return RESULT_OK(KORB_NIL);
    }
    slots[0] = e;
    slots[1] = VAL2SET(KORB_REF_GET(sref))->tbl;
    const uint32_t n0 = VAL2HASH(slots[1])->len;
    CHECK(korb_hash_set(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[0]), KORB_TRUE));
    const KorbHash *const h = VAL2HASH(slots[1]);
    *added = h->len != n0;
    if (!*added) return RESULT_OK(KORB_NIL);
    slots[0] = korb_hash_pairs(h)[2 * (h->len - 1)];   /* the stored key: a String is a frozen copy */
    slots[1] = VAL2SET(KORB_REF_GET(sref))->elems;
    CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]));
    return RESULT_OK(KORB_NIL);
}
static void korb_set_remove_at(CTX *c, const KorbSet *restrict s, const uint32_t idx) {
    korb_hash_remove_at(c, VAL2HASH(s->tbl), idx);
    KorbArray *const ar = VAL2ARY(s->elems);
    void *const it = korb_ary_owner(ar); korb_value *const it_d = korb_ary_ptr(ar);
    for (uint32_t j = idx; j + 1 < ar->len; j++) ARO_STORE(c, it, &it_d[j], it_d[j + 1]);
    ARO_STORE(c, it, &it_d[--ar->len], KORB_NIL);
}
static RESULT korb_set_remove(CTX *c, korb_value *slots, korb_ref sref, const korb_value needle, bool *removed) {
    int32_t idx;
    CHECK(korb_set_find(c, slots, KORB_REF_GET(sref), needle, &idx));
    *removed = idx >= 0;
    if (idx >= 0) korb_set_remove_at(c, VAL2SET(KORB_REF_GET(sref)), (uint32_t)idx);
    return RESULT_OK(KORB_NIL);
}
/* add every member of the rooted Array *src to the rooted set. */
static RESULT korb_set_add_all(CTX *c, korb_value *slots, korb_ref sref, korb_ref src) {
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(src))->len; i++) {
        bool added;
        CHECK(korb_set_add(c, slots, sref, korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i], &added));
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_set_from_array_id(CTX *c, korb_value *slots, korb_ref src, const bool by_id) {
    slots[0] = UNWRAP(korb_set_alloc(c, slots, by_id));
    CHECK(korb_set_add_all(c, slots + 1, KORB_REF_AT(&slots[0]), src));
    return RESULT_OK(slots[0]);
}
/* build a deduped Set from an array of values (src rooted by caller). */
static RESULT korb_set_from_array(CTX *c, korb_value *slots, korb_ref src) {
    return korb_set_from_array_id(c, slots, src, false);
}
static RESULT korb_set_new(CTX *c, korb_value *slots, korb_value elems) {
    slots[0] = elems;
    return korb_set_from_array(c, slots + 1, KORB_REF_AT(&slots[0]));
}
static korb_value korb_set_elems_of(korb_value v) {
    if (KORB_SET_P(v)) return VAL2SET(v)->elems;
    if (KORB_ARRAY_P(v)) return v;
    return KORB_NIL;
}
/* to_a hands out a copy: writes through it must not bypass tbl. */
static RESULT korb_m_set_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t n = VAL2ARY(SELF_SET->elems)->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n));
    if (n == 0) return RESULT_OK(slots[0]);
    KorbArray *const dst = VAL2ARY(slots[0]);
    const KorbArray *const src = VAL2ARY(SELF_SET->elems);      /* re-read after alloc */
    ARO_STORE_BULK(c, korb_ary_owner(dst), korb_ary_ptr(dst), korb_ary_ptr(src), (size_t)n);
    dst->len = n;
    return RESULT_OK(slots[0]);
}
static RESULT korb_m_set_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(LONG2FIX(VAL2ARY(SELF_SET->elems)->len)); }
static RESULT korb_m_set_empty(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(VAL2ARY(SELF_SET->elems)->len == 0 ? KORB_TRUE : KORB_FALSE); }
static RESULT korb_m_set_include(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int32_t idx;
    CHECK(korb_set_find(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), &idx));
    return RESULT_OK(idx >= 0 ? KORB_TRUE : KORB_FALSE);
}
/* Switch the rooted set to identity comparison: re-bucket every member. */
static RESULT korb_set_make_identity(CTX *c, korb_value *slots, korb_ref sref) {
    slots[0] = UNWRAP(korb_hash_new(c, slots, VAL2ARY(VAL2SET(KORB_REF_GET(sref))->elems)->len));
    ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_CMP_BY_ID;
    slots[1] = VAL2SET(KORB_REF_GET(sref))->elems;
    for (uint32_t i = 0; i < VAL2ARY(slots[1])->len; i++) {
        slots[2] = korb_ary_ptr(VAL2ARY(slots[1]))[i];
        CHECK(korb_hash_set(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_REF_AT(&slots[2]), KORB_TRUE));
    }
    KorbSet *const s = VAL2SET(KORB_REF_GET(sref));
    s->by_identity = 1;
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->tbl, slots[0]);
    return RESULT_OK(KORB_NIL);
}
/* compare_by_identity — switch the set to identity comparison (returns self). */
static RESULT korb_m_set_cbi(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (SELF_SET->by_identity) return RESULT_OK(KORB_REF_GET(self));   /* already: a frozen set is fine (CRuby) */
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(SELF_SET->iter_lev)) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "compare_by_identity during iteration");
    CHECK(korb_set_make_identity(c, slots, self));
    return RESULT_OK(KORB_REF_GET(self));
}
/* __set_unidentity — back to value comparison.  Only for an EMPTY set (Set#replace
 * takes its argument's mode after #clear), so the fresh table needs no rehash. */
static RESULT korb_m_set_unidentity(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, 8));
    KorbSet *const s = SELF_SET;
    s->by_identity = 0;
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->tbl, slots[0]);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_set_cbi_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(SELF_SET->by_identity ? KORB_TRUE : KORB_FALSE); }
/* The members of a Set-or-enumerable operand as a plain Array.  A "Set-like"
 * object (Enumerable, answers is_a?(Set)) is materialized with #to_a — CRuby's
 * Set methods accept those transparently.  Result at slots[0] (rooted). */
static RESULT korb_set_other_elems(CTX *c, korb_value *slots, korb_value o, korb_value *out) {
    const korb_value direct = korb_set_elems_of(o);
    if (direct != KORB_NIL) { *out = direct; return RESULT_OK(KORB_NIL); }
    slots[0] = o;                                       /* root across the respond_to?/to_a dispatch */
    if (KORB_OBJECT_P(o)) {                             /* a user object: CRuby asks respond_to?(:each_entry, false) then (:each, false), and drives that one */
        const korb_value ocls = korb_dispatch_class(c, o);   /* no #respond_to? at all (a BasicObject): CRuby raises ArgumentError, so don't send */
        if (KORB_CLASS_P(ocls) && korb_class_find_method(ocls, korb_intern_lit(c->vm, "respond_to?", 11), NULL) == NULL) { *out = KORB_NIL; return RESULT_OK(KORB_NIL); }
        static const struct { const char *n; uint32_t l; } cand[2] = { { "each_entry", 10 }, { "each", 4 } };
        uint32_t drive = 0;
        for (int i = 0; i < 2 && drive == 0; i++) {
            const uint32_t m = korb_intern_lit(c->vm, cand[i].n, cand[i].l);
            slots[1] = slots[0]; slots[2] = ID2SYM(m); slots[3] = KORB_FALSE;
            RESULT rr = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "respond_to?", 11), 0, 2, NULL, NULL, NULL);
            if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
            if (KORB_TRUTHY(rr.value)) drive = m;
        }
        if (drive == 0) { *out = KORB_NIL; return RESULT_OK(KORB_NIL); }
        slots[1] = korb_builtin_class_obj(c->vm, KORB_C_SET); slots[2] = slots[0]; slots[3] = ID2SYM(drive);   /* Set.__enum_to_a(o, drive): o.drive { } collected (prelude/set.rb) */
        RESULT ar = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "__enum_to_a", 11), 0, 2, NULL, NULL, NULL);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        if (KORB_ARRAY_P(ar.value)) { slots[0] = ar.value; *out = slots[0]; return RESULT_OK(KORB_NIL); }
        *out = KORB_NIL;
        return RESULT_OK(KORB_NIL);
    }
    /* Any enumerable, not just a user object: a Range / Hash / Enumerator is a
     * builtin type and answers #each too (`set.merge(1..3)` is rubocop's
     * CodeLengthCalculator). */
    if (korb_responds_to_coerce(c, slots + 1, slots[0], korb_intern_lit(c->vm, "each", 4))) {
        RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_a", 4), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_ARRAY_P(r.value)) { slots[0] = r.value; *out = slots[0]; return RESULT_OK(KORB_NIL); }
    }
    *out = KORB_NIL;
    return RESULT_OK(KORB_NIL);
}
/* The operand as a Set rooted at slots[0]: a Set as is, anything enumerable
 * copied into a fresh one bucketed like the receiver (by_id). */
static RESULT korb_set_other_set(CTX *c, korb_value *slots, const korb_value o, const bool by_id) {
    if (KORB_SET_P(o)) { slots[0] = o; return RESULT_OK(KORB_NIL); }
    korb_value oe;
    CHECK(korb_set_other_elems(c, slots, o, &oe));
    if (UNLIKELY(oe == KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "value must be enumerable");
    slots[1] = oe;
    slots[0] = UNWRAP(korb_set_from_array_id(c, slots + 2, KORB_REF_AT(&slots[1]), by_id));
    return RESULT_OK(KORB_NIL);
}
/* whether every member of the rooted Array *src is in the rooted set *sref. */
static RESULT korb_set_all_in(CTX *c, korb_value *slots, korb_ref src, korb_ref sref, bool *out) {
    *out = true;
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(src))->len; i++) {
        int32_t idx;
        CHECK(korb_set_find(c, slots, KORB_REF_GET(sref), korb_ary_ptr(VAL2ARY(KORB_REF_GET(src)))[i], &idx));
        if (idx < 0) { *out = false; break; }
    }
    return RESULT_OK(KORB_NIL);
}
/* disjoint?(o): no shared elements.  intersect?(o): some shared element. */
static RESULT korb_m_set_disjoint(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_OBJECT_P(KORB_SLICE_GET(a, 0)) &&   /* CRuby: a non-Set must be an Enumerable (kind_of?), before any respond_to? */
                 !korb_obj_kind_of_p(c, KORB_SLICE_GET(a, 0), korb_const_get(c->vm, korb_intern_lit(c->vm, "Enumerable", 10)))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "value must be enumerable");
    korb_value oe; CHECK(korb_set_other_elems(c, slots, KORB_SLICE_GET(a, 0), &oe));   /* Set/enumerable/set-like → elems array */
    if (oe == KORB_NIL) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "value must be enumerable");
    slots[0] = oe;
    for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i++) {
        int32_t idx;
        CHECK(korb_set_find(c, slots + 1, KORB_REF_GET(self), korb_ary_ptr(VAL2ARY(slots[0]))[i], &idx));
        if (idx >= 0) return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_m_set_intersect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const RESULT r = korb_m_set_disjoint(c, slots, self, a);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(r.value == KORB_TRUE ? KORB_FALSE : KORB_TRUE);
}
static RESULT korb_m_set_add(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    bool added;
    CHECK(korb_set_add(c, slots, self, KORB_SLICE_GET(a, 0), &added));
    return RESULT_OK(KORB_REF_GET(self));
}
/* Set#initialize(enum = nil, &block) — private, and only reachable through a
 * subclass's own #initialize calling `super` (Set.new builds the payload
 * itself).  Without it that `super` fell through to BasicObject#initialize,
 * which takes no arguments (concurrent-ruby wraps ::Set exactly this way). */
static RESULT korb_m_set_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                    NODE *block, korb_value *def_env, korb_value *cself) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (UNLIKELY(n > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", n);
    if (n == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL) return RESULT_OK(KORB_REF_GET(self));
    korb_value src;
    CHECK(korb_set_other_elems(c, slots, KORB_SLICE_GET(a, 0), &src));
    if (UNLIKELY(src == KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "value must be enumerable");
    slots[0] = src;                                    /* root: the block below can allocate */
    const uint32_t mid_add = korb_intern_lit(c->vm, "add", 3);
    const struct korb_method *const am = korb_class_find_method(korb_dispatch_class(c, KORB_REF_GET(self)), mid_add, NULL);
    const bool own_add = am != NULL && !(am->kind == KORB_METHOD_CFUNC && am->rfn == korb_m_set_add);   /* a subclass's #add is called (CRuby) */
    for (uint32_t i = 0; ; i++) {
        if (i >= VAL2ARY(slots[0])->len) break;
        slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[i];
        if (block != NULL) {
            const RESULT br = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
            if (UNLIKELY(br.state != KORB_NORMAL)) return br;
            slots[1] = br.value;
        }
        if (UNLIKELY(own_add)) {
            slots[2] = KORB_REF_GET(self); slots[3] = slots[1];
            CHECK(korb_send(c, slots + 4, mid_add, 0, 1));
            continue;
        }
        const RESULT ar = korb_m_set_add(c, slots + 2, self, KORB_SLICE_MAKE(&slots[1], 1));
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_set_add_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    bool added;
    CHECK(korb_set_add(c, slots, self, KORB_SLICE_GET(a, 0), &added));
    return RESULT_OK(added ? KORB_REF_GET(self) : KORB_NIL);
}
static RESULT korb_m_set_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    bool removed;
    CHECK(korb_set_remove(c, slots, self, KORB_SLICE_GET(a, 0), &removed));
    return RESULT_OK(KORB_REF_GET(self));
}
/* Set#delete?(o) — delete o and return self if it was a member, else nil. */
static RESULT korb_m_set_delete_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    bool removed;
    CHECK(korb_set_remove(c, slots, self, KORB_SLICE_GET(a, 0), &removed));
    return RESULT_OK(removed ? KORB_REF_GET(self) : KORB_NIL);
}
/* Set#clear — by storage, not by lookup: a mutated member is unreachable by value. */
static RESULT korb_m_set_clear(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    slots[0] = UNWRAP(korb_set_alloc(c, slots, SELF_SET->by_identity));
    KorbSet *const s = SELF_SET;
    const KorbSet *const e = VAL2SET(slots[0]);
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->elems, e->elems);
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->tbl, e->tbl);
    return RESULT_OK(KORB_REF_GET(self));
}
/* Set#reset — re-bucket every member by its current #hash, dropping the
 * duplicates a mutation created (CRuby rehashes). */
static RESULT korb_m_set_reset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(SELF_SET->iter_lev)) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "reset during iteration");
    slots[0] = SELF_SET->elems;
    slots[1] = UNWRAP(korb_set_from_array_id(c, slots + 1, KORB_REF_AT(&slots[0]), SELF_SET->by_identity));
    KorbSet *const s = SELF_SET;
    const KorbSet *const e = VAL2SET(slots[1]);
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->elems, e->elems);
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->tbl, e->tbl);
    return RESULT_OK(KORB_REF_GET(self));
}
/* __delete_at(i) — drop the i-th member (delete_if & co. remove by position,
 * since a mutated member can no longer be found by value). */
static RESULT korb_m_set_delete_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const korb_value iv = KORB_SLICE_GET(a, 0);
    if (FIXNUM_P(iv) && FIX2LONG(iv) >= 0 && FIX2LONG(iv) < (long)VAL2ARY(SELF_SET->elems)->len)
        korb_set_remove_at(c, SELF_SET, (uint32_t)FIX2LONG(iv));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_set_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (block == NULL) REQUIRE_BLOCK("Set#each");
    const bool up = SELF_SET->iter_lev != UINT8_MAX;   /* only what was raised is lowered */
    if (up) SELF_SET->iter_lev++;
    RESULT r = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; ; ) {
        const KorbArray *ar = VAL2ARY(SELF_SET->elems);
        if (i >= ar->len) break;
        slots[0] = korb_ary_ptr(ar)[i];
        r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
        ar = VAL2ARY(SELF_SET->elems);
        if (i < ar->len && korb_ary_ptr(ar)[i] == slots[0]) i++;   /* deleted by the block: the next member slid into i (CRuby's Hash skips no one) */
    }
    if (up) SELF_SET->iter_lev--;   /* SELF_SET re-reads: the block may have moved it */
    return r.state != KORB_NORMAL ? r : RESULT_OK(KORB_REF_GET(self));
}
/* __iterating? — inside #each (Set#replace refuses then, as CRuby) */
static RESULT korb_m_set_iterating_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    return RESULT_OK(SELF_SET->iter_lev ? KORB_TRUE : KORB_FALSE);
}
/* set ops: op 0=union 1=intersection 2=difference 3=xor.  Member order and the
 * compare_by_identity carry-over follow CRuby 4.1 (every op keeps the flag). */
static RESULT korb_set_binop(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int op) {
    const bool by_id = SELF_SET->by_identity;
    const bool other_is_set = KORB_SET_P(KORB_SLICE_GET(a, 0));
    CHECK(korb_set_other_set(c, slots, KORB_SLICE_GET(a, 0), by_id));     /* slots[0] = other as a Set */
    korb_ref oref = KORB_REF_AT(&slots[0]);
    if (((const AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags & KORB_FL_HAS_KLASS) {   /* a subclass: its own hooks run (CRuby) */
        if (op == 0 || op == 2) {                         /* dup (#initialize_copy), then merge / subtract */
            slots[1] = KORB_REF_GET(self);
            slots[1] = UNWRAP(korb_send(c, slots + 2, korb_intern_lit(c->vm, "dup", 3), 0, 0));
            slots[2] = slots[1]; slots[3] = slots[0];
            CHECK(korb_send(c, slots + 4, op == 0 ? korb_intern_lit(c->vm, "merge", 5) : korb_intern_lit(c->vm, "subtract", 8), 0, 1));
            return RESULT_OK(slots[1]);
        }
        if (op == 3) {                                    /* ^: self.class.new(other), then each member toggled (set_i_xor) */
            slots[1] = korb_dispatch_class(c, KORB_REF_GET(self)); slots[2] = KORB_SLICE_GET(a, 0);
            slots[1] = UNWRAP(korb_send(c, slots + 3, c->vm->mid_new, 0, 1));
            slots[2] = SELF_SET->elems;
            for (uint32_t i = 0; i < VAL2ARY(slots[2])->len; i++) {
                slots[3] = korb_ary_ptr(VAL2ARY(slots[2]))[i];   /* the member, kept across both sends */
                slots[4] = slots[1]; slots[5] = slots[3];
                const RESULT dr = korb_send(c, slots + 6, korb_intern_lit(c->vm, "delete?", 7), 0, 1);
                if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
                if (KORB_TRUTHY(dr.value)) continue;
                slots[4] = slots[1]; slots[5] = slots[3];
                CHECK(korb_send(c, slots + 6, korb_intern_lit(c->vm, "add", 3), 0, 1));
            }
            return RESULT_OK(slots[1]);
        }
        slots[1] = korb_dispatch_class(c, KORB_REF_GET(self));   /* &: from self.class.new (#initialize) */
        slots[1] = UNWRAP(korb_send(c, slots + 2, c->vm->mid_new, 0, 0));
        if (!KORB_SET_P(slots[1])) return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "wrong argument type (expected Set)");
    } else {
        slots[1] = UNWRAP(korb_set_alloc(c, slots + 1, by_id));
    }
    korb_ref dst = KORB_REF_AT(&slots[1]);
    if (op == 0) {
        slots[2] = SELF_SET->elems;
        CHECK(korb_set_add_all(c, slots + 3, dst, KORB_REF_AT(&slots[2])));
        slots[2] = VAL2SET(KORB_REF_GET(oref))->elems;
        CHECK(korb_set_add_all(c, slots + 3, dst, KORB_REF_AT(&slots[2])));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    /* &: walk the smaller Set (the argument on a tie), or the argument's own order */
    const bool walk_self = op != 1 || (other_is_set && VAL2ARY(SELF_SET->elems)->len < VAL2ARY(VAL2SET(KORB_REF_GET(oref))->elems)->len);
    korb_ref probe = walk_self ? oref : self;
    slots[2] = walk_self ? SELF_SET->elems : VAL2SET(KORB_REF_GET(oref))->elems;
    for (uint32_t i = 0; i < VAL2ARY(slots[2])->len; i++) {
        slots[3] = korb_ary_ptr(VAL2ARY(slots[2]))[i];
        int32_t idx;
        CHECK(korb_set_find(c, slots + 4, KORB_REF_GET(probe), slots[3], &idx));
        if ((idx >= 0) == (op == 1)) { bool added; CHECK(korb_set_add(c, slots + 4, dst, slots[3], &added)); }
    }
    if (op == 3) {                                       /* ^: then the argument's members not in self */
        slots[2] = VAL2SET(KORB_REF_GET(oref))->elems;
        for (uint32_t i = 0; i < VAL2ARY(slots[2])->len; i++) {
            slots[3] = korb_ary_ptr(VAL2ARY(slots[2]))[i];
            int32_t idx;
            CHECK(korb_set_find(c, slots + 4, KORB_REF_GET(self), slots[3], &idx));
            if (idx < 0) { bool added; CHECK(korb_set_add(c, slots + 4, dst, slots[3], &added)); }
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_set_union(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_set_binop(c, slots, self, a, 0); }
static RESULT korb_m_set_inter(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_set_binop(c, slots, self, a, 1); }
static RESULT korb_m_set_diff(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_set_binop(c, slots, self, a, 2); }
static RESULT korb_m_set_xor(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_set_binop(c, slots, self, a, 3); }
static RESULT korb_m_set_merge(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(SELF_SET->iter_lev)) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "cannot add to set during iteration");
    const uint32_t na = KORB_SLICE_LEN(a);
    if (UNLIKELY(na >= 1 && korb_kwargs_hash_p(KORB_SLICE_GET(a, na - 1))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no keywords accepted");
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {       /* merge(*enums) — each Set or Array */
        korb_value ov;                                         /* any enumerable, not just a Set/Array */
        CHECK(korb_set_other_elems(c, slots, KORB_SLICE_GET(a, k), &ov));
        if (UNLIKELY(ov == KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "value must be enumerable");
        slots[0] = ov;
        CHECK(korb_set_add_all(c, slots + 1, self, KORB_REF_AT(&slots[0])));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* Set#join(sep="") — delegate to the member Array's join. */
static RESULT korb_m_set_join(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    slots[0] = SELF_SET->elems;                            /* receiver = member Array (slots[0]) */
    for (uint32_t i = 0; i < n; i++) slots[1 + i] = KORB_SLICE_GET(a, i);   /* args at slots[1..n] */
    return korb_send_impl(c, slots + 1 + n, korb_intern_lit(c->vm, "join", 4), 0, n, NULL, NULL, NULL);   /* scratch base is above recv+args */
}
/* sub: self ⊆ other, sup: self ⊇ other (other is a rooted Set). */
static RESULT korb_set_sub_sup(CTX *c, korb_value *slots, korb_ref self, korb_ref oref, bool *sub, bool *sup) {
    slots[0] = SELF_SET->elems;
    CHECK(korb_set_all_in(c, slots + 1, KORB_REF_AT(&slots[0]), oref, sub));
    slots[0] = VAL2SET(KORB_REF_GET(oref))->elems;
    CHECK(korb_set_all_in(c, slots + 1, KORB_REF_AT(&slots[0]), self, sup));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_set_rel(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int rel) {
    if (UNLIKELY(!KORB_SET_P(KORB_SLICE_GET(a, 0))))   /* subset?/superset?/</<= require a Set (not just set-like) */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "value must be a set");
    slots[0] = KORB_SLICE_GET(a, 0);
    bool sub, sup;
    CHECK(korb_set_sub_sup(c, slots + 1, self, KORB_REF_AT(&slots[0]), &sub, &sup));
    const uint32_t mn = VAL2ARY(SELF_SET->elems)->len, on = VAL2ARY(VAL2SET(slots[0])->elems)->len;
    const bool t = rel == 0 ? sub : rel == 1 ? sup : rel == 2 ? (sub && mn < on) : (sup && mn > on);
    return RESULT_OK(t ? KORB_TRUE : KORB_FALSE);
}
/* Set#<=> — 0 equal, -1 proper subset, 1 proper superset, nil otherwise / non-Set. */
static RESULT korb_m_set_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (!KORB_SET_P(KORB_SLICE_GET(a, 0))) return RESULT_OK(KORB_NIL);
    slots[0] = KORB_SLICE_GET(a, 0);
    bool sub, sup;
    CHECK(korb_set_sub_sup(c, slots + 1, self, KORB_REF_AT(&slots[0]), &sub, &sup));
    if (sub && sup) return RESULT_OK(LONG2FIX(0));
    if (sub) return RESULT_OK(LONG2FIX(-1));
    if (sup) return RESULT_OK(LONG2FIX(1));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_set_subset(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_set_rel(c, slots, self, a, 0); }
static RESULT korb_m_set_superset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_set_rel(c, slots, self, a, 1); }
static RESULT korb_m_set_psubset(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_set_rel(c, slots, self, a, 2); }
static RESULT korb_m_set_psuperset(CTX *c, korb_value *slots, korb_ref self, korb_slice a){ return korb_set_rel(c, slots, self, a, 3); }
static RESULT korb_m_set_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (o == KORB_REF_GET(self)) return RESULT_OK(KORB_TRUE);   /* CRuby's set_i_eq: a set that holds itself is not found by its new hash */
    if (!KORB_SET_P(o)) return RESULT_OK(KORB_FALSE);
    if (SELF_SET->by_identity != VAL2SET(o)->by_identity) return RESULT_OK(KORB_FALSE);   /* compare_by_identity differs */
    if (VAL2ARY(SELF_SET->elems)->len != VAL2ARY(VAL2SET(o)->elems)->len) return RESULT_OK(KORB_FALSE);
    const void *const me = c->vm->cur_thread;
    for (uint32_t i = 0; i < c->seteq_n; i++)
        if (c->seteq_owner[i] == me && KORB_REF_GET(c->seteq_pair[i][0]) == KORB_REF_GET(self) &&
            KORB_REF_GET(c->seteq_pair[i][1]) == o) return RESULT_OK(KORB_TRUE);
    slots[0] = o;
    slots[1] = SELF_SET->elems;
    const uint32_t n = c->seteq_n;
    if (n < 32) {
        c->seteq_pair[n][0] = self; c->seteq_pair[n][1] = KORB_REF_AT(&slots[0]); c->seteq_owner[n] = me;
        c->seteq_n = n + 1;
    }
    bool all;
    const RESULT r = korb_set_all_in(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[0]), &all);
    if (n < 32) c->seteq_n = n;
    CHECK(r);
    return RESULT_OK(all ? KORB_TRUE : KORB_FALSE);
}
/* Set Enumerable methods delegate to the elements array's Array method. */
static RESULT korb_m_ary_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_select(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_reject(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_find(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_sort(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_sum_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_count(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_minmax(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
KORB_SET_DELEG_ENUM(korb_m_set_map, korb_m_ary_map, "Set#map")
KORB_SET_DELEG_ENUM(korb_m_set_select, korb_m_ary_select, "Set#select")
KORB_SET_DELEG_ENUM(korb_m_set_reject, korb_m_ary_reject, "Set#reject")
KORB_SET_DELEG_BLK(korb_m_set_find_el, korb_m_ary_find)
/* find([ifnone]): no block is an Enumerator over the Set carrying ifnone */
static RESULT korb_m_set_find(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(block == NULL)) {
        slots[0] = KORB_REF_GET(self);
        const char *const nm = korb_enum_called_name(c, slots[0], "find");
        slots[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm)));
        if (KORB_SLICE_LEN(a) == 1) slots[2] = KORB_SLICE_GET(a, 0);
        return korb_send(c, slots + 2 + KORB_SLICE_LEN(a), korb_intern(c->vm, "__to_enum_sized", 15), 0, 1 + KORB_SLICE_LEN(a));
    }
    return korb_m_set_find_el(c, slots, self, a, block, def_env, cself);
}
KORB_SET_DELEG_BLK(korb_m_set_sort, korb_m_ary_sort)
KORB_SET_DELEG_BLK(korb_m_set_sum, korb_m_ary_sum_b)
KORB_SET_DELEG_BLK(korb_m_set_count, korb_m_ary_count)
KORB_SET_DELEG_BLK(korb_m_set_minmax, korb_m_ary_minmax)
static RESULT korb_hash_first_n(CTX *c, korb_value *slots, korb_ref self, uint32_t limit);
static RESULT korb_m_range_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_ary_to_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (block == NULL) return korb_set_from_array(c, slots, self);
    slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2ARY(KORB_REF_GET(self))->len));   /* map each through block first */
    korb_ref mapped = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *ar = VAL2ARY(KORB_REF_GET(self));
        if (i >= ar->len) break;
        slots[1] = korb_ary_ptr(ar)[i];
        RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK(korb_ary_push_val(c, slots + 2, mapped, r.value));
    }
    return korb_set_from_array(c, slots + 1, mapped);
}
static RESULT korb_m_hash_to_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    slots[0] = UNWRAP(korb_hash_first_n(c, slots, self, 0xFFFFFFFFu));   /* [k,v] pairs */
    if (block != NULL) return korb_m_ary_to_set(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);   /* each pair through the block */
    return korb_set_from_array(c, slots + 1, KORB_REF_AT(&slots[0]));
}
static RESULT korb_m_range_to_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (UNLIKELY(VAL2RANGE(KORB_REF_GET(self))->rend == KORB_NIL))    /* to_a would say "to an array" */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "cannot convert endless range to a set");
    slots[0] = UNWRAP(korb_m_range_to_a(c, slots, self, a));          /* the range's elements as an Array */
    if (block == NULL) return korb_set_from_array(c, slots + 1, KORB_REF_AT(&slots[0]));
    return korb_m_ary_to_set(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);   /* map each element through the block */
}

/* Proc#to_s / #inspect — the default object form, but CRuby tags it BINARY
 * (the text embeds a source path, which has no encoding of its own). */
static RESULT korb_m_obj_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
/* CRuby builds these in a BINARY / US-ASCII buffer: ASCII text takes that encoding, a non-ASCII class name keeps UTF-8. */
static inline void korb_str_tag_if_ascii(const CTX *c, const korb_value s, const uint32_t enc) {
    if (korb_str_ascii_only_p(c->vm, s)) KORB_STR_ENC_SET(s, enc);
}
/* Method / UnboundMethod / ArithmeticSequence and a beginless Range build #inspect in a BINARY buffer */
static inline bool korb_inspect_binary_p(const korb_value v) {
    if (KORB_RANGE_P(v)) return VAL2RANGE(v)->rbegin == KORB_NIL && VAL2RANGE(v)->rend != KORB_NIL;
    return AROH_IS_GC_OBJECT(v) && (KORB_OBJ_TYPE(v) == KORB_OBJ_METHOD || KORB_OBJ_TYPE(v) == KORB_OBJ_ARITHSEQ);
}
static RESULT korb_m_proc_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const RESULT r = korb_m_obj_to_s(c, slots, self, a);
    if (LIKELY(r.state == KORB_NORMAL) && KORB_STRING_P(r.value) && korb_str_ascii_only_p(c->vm, r.value))
        KORB_STR_ENC_SET(r.value, KORB_ENC_BINARY);   /* CRuby: BINARY unless a non-ASCII class name / path made it UTF-8 */
    return r;
}
static RESULT korb_m_obj_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (UNLIKELY(KORB_CLASS_P(KORB_REF_GET(self)))) {   /* Kernel#to_s bound to a class: rb_any_to_s, not Module#to_s */
        char b[48];
        const int n = snprintf(b, sizeof b, "#<%s:0x%016zx>", VAL2CLASS(KORB_REF_GET(self))->is_module ? "Module" : "Class",
                               korb_inspect_addr(c, KORB_REF_GET(self)));
        const RESULT cr = korb_str_new(c, slots, b, (uint32_t)n);
        if (LIKELY(cr.state == KORB_NORMAL)) KORB_STR_ENC_SET(cr.value, KORB_ENC_BINARY);
        return cr;
    }
    c->inspect_exc = KORB_NIL;                            /* see korb_m_obj_inspect */
    bool any_to_s = false;                                /* rb_any_to_s: BINARY */
    const bool bin_to_s = !KORB_RANGE_P(KORB_REF_GET(self)) && korb_inspect_binary_p(KORB_REF_GET(self));
    const bool range_to_s = KORB_RANGE_P(KORB_REF_GET(self)) && !KORB_STRING_P(VAL2RANGE(KORB_REF_GET(self))->rbegin) &&
                            !KORB_STRING_P(VAL2RANGE(KORB_REF_GET(self))->rend),   /* a String end brings its own encoding */
               set_to_s = KORB_SET_P(KORB_REF_GET(self));   /* before the alloc: a moving GC */
    char *buf = NULL; size_t sz = 0;
    FILE *ms = open_memstream(&buf, &sz);
    if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    const korb_value v = KORB_REF_GET(self);
    if (KORB_OBJECT_P(v) && !KORB_OBJ_MAIN_P(v) && !KORB_ARRAY_P(VAL2CLASS(korb_obj_real_klass(v))->members)) {
        fputs("#<", ms);                                  /* rb_any_to_s: this IS Kernel#to_s, so no user #to_s */
        korb_fprint_class_desc(c, ms, korb_obj_real_klass(v));
        fprintf(ms, ":0x%016lx>", korb_inspect_addr(c, v));
        any_to_s = true;
    } else if (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_ARITHSEQ) {   /* its #inspect is its own; this is rb_any_to_s */
        fputs("#<", ms);
        korb_fprint_class_desc(c, ms, korb_dispatch_class(c, v));
        fprintf(ms, ":0x%016lx>", korb_inspect_addr(c, v));
        any_to_s = true;
    } else {
        korb_fprint_to_s_s(c, slots, ms, v);            /* containers dispatch element #inspect (may GC) */
    }
    fclose(ms);
    { const RESULT pe = korb_inspect_take_exc(c);   /* an element's #inspect raised (Set[o]): CRuby does not swallow it */
      if (UNLIKELY(pe.state != KORB_NORMAL)) { free(buf); return pe; } }
    const bool numeric_ascii = KORB_RATIONAL_P(KORB_REF_GET(self)) || KORB_COMPLEX_P(KORB_REF_GET(self));   /* before the alloc: a moving GC */
    RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL) && numeric_ascii) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);   /* CRuby: US-ASCII */
    else if (LIKELY(r.state == KORB_NORMAL) && any_to_s) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);
    else if (LIKELY(r.state == KORB_NORMAL) && bin_to_s) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);
    else if (LIKELY(r.state == KORB_NORMAL) && (range_to_s || set_to_s)) korb_str_tag_if_ascii(c, r.value, set_to_s ? KORB_ENC_BINARY : KORB_ENC_USASCII);
    return r;
}
/* Kernel#to_s / #inspect reached for a core value whose class has its own (String#inspect …): only bind_call,
 * an alias or super get here, and CRuby answers rb_any_to_s / rb_obj_inspect, not the type's own rendering. */
static bool korb_kernel_bypassed(CTX *c, const korb_value v, const char *const name, const uint32_t len) {
    if (KORB_CLASS_P(v)) return false;
    if (KORB_OBJECT_P(v) && (KORB_OBJ_MAIN_P(v) || !KORB_ARRAY_P(VAL2CLASS(korb_obj_real_klass(v))->members))) return false;   /* a plain object: Kernel's own */
    korb_value def = KORB_NIL;
    const korb_value dcls = korb_dispatch_class(c, v);
    const struct korb_method *const m = KORB_CLASS_P(dcls) ? korb_class_find_method(dcls, korb_intern(c->vm, name, len), &def) : NULL;
    return m != NULL && KORB_CLASS_P(def) && def != c->vm->kernel_mod;
}
static RESULT korb_any_to_s(CTX *c, korb_value *slots, const korb_value v) {
    char *buf = NULL; size_t sz = 0;
    FILE *ms = open_memstream(&buf, &sz);
    if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    korb_value k = korb_dispatch_class(c, v);
    while (KORB_CLASS_P(k) && VAL2CLASS(k)->is_singleton) k = VAL2CLASS(k)->superclass;   /* rb_obj_class */
    fputs("#<", ms);
    korb_fprint_class_desc(c, ms, k);
    fprintf(ms, ":0x%016lx>", korb_inspect_addr(c, v));
    fclose(ms);
    const RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);
    return r;
}
static RESULT korb_m_kernel_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value v = KORB_REF_GET(self);
    if (UNLIKELY((KORB_OBJECT_P(v) && KORB_OBJ_MAIN_P(v)) || korb_kernel_bypassed(c, v, "to_s", 4)))
        return korb_any_to_s(c, slots, v);
    return korb_m_obj_to_s(c, slots, self, a);
}
static RESULT korb_m_obj_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (below) */
static RESULT korb_m_kernel_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value v = KORB_REF_GET(self);
    const bool ivars = AROH_IS_GC_OBJECT(v) && !KORB_OBJECT_P(v) && !KORB_CLASS_P(v) &&
                       (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_IVARS) &&
                       KORB_OBJ_TYPE(v) != KORB_OBJ_MATCHDATA && KORB_OBJ_TYPE(v) != KORB_OBJ_ARITHSEQ;   /* own #inspect in CRuby */
    const bool bypassed = korb_kernel_bypassed(c, v, "inspect", 7);
    if (UNLIKELY(KORB_CLASS_P(v) || KORB_EXC_P(v))) {   /* only bind_call / alias / super reach Kernel#inspect with a Module / Exception (own #inspect): rb_obj_inspect lists its ivars */
        slots[0] = c->vm->kernel_mod;
        slots[1] = v;
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__obj_inspect_default", 21), 0, 1);
    }
    if (LIKELY(!bypassed && !ivars)) return korb_m_obj_inspect(c, slots, self, a);
    if (ivars || (bypassed && KORB_OBJECT_P(v))) {
        slots[0] = c->vm->kernel_mod;                    /* rb_obj_inspect with ivars: the prelude lists them */
        slots[1] = v;
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__obj_inspect_default", 21), 0, 1);
    }
    return korb_any_to_s(c, slots, v);
}
/* ArithmeticSequence#inspect: its own entry (Enumerator's #inspect is inherited otherwise); the (recv.step(args)) rendering */
static RESULT korb_m_aseq_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_obj_inspect(c, slots, self, a); }
static bool korb_sym_shows_raw(const struct korb_vm *vm, const char *nm, uint32_t len, uint32_t enc);   /* fwd */
static bool korb_sym_label_bare_enc(const struct korb_vm *vm, const char *nm, uint32_t len, uint32_t enc);   /* fwd */
static uint32_t korb_inspect_resenc(const struct korb_vm *vm);   /* fwd */
static bool korb_sym_label_bare(const char *nm);                                                         /* fwd */
static bool korb_sym_inspect_bare(const char *nm);                                                       /* fwd */
/* CRuby gives a container's #inspect its FIRST element's result encoding (rb_enc_copy):
 * 1 = a String's (text), 0 = US-ASCII, -1 = not known here. */
static int korb_inspect_first_text(const struct korb_vm *const vm, korb_value v, const int depth) {
    for (int d = depth; d < 32; d++) {
        if (KORB_STRING_P(v)) return 1;
        if (SYMBOL_P(v)) return korb_sym_inspect_bare(korb_sym_name(vm, SYM2ID(v))) ? 0 : 1;   /* :"a b" is UTF-8, :a US-ASCII */
        if (FIXNUM_P(v) || KORB_FLOAT_P(v) || KORB_BIGNUM_P(v) || KORB_RATIONAL_P(v) || KORB_COMPLEX_P(v) ||
            v == KORB_NIL || v == KORB_TRUE || v == KORB_FALSE) return 0;
        if (!AROH_IS_GC_OBJECT(v) || (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS)) return -1;
        if (KORB_ARRAY_P(v)) {
            if (VAL2ARY(v)->len == 0) return 0;
            v = korb_ary_ptr(VAL2ARY(v))[0];
        } else if (KORB_HASH_P(v)) {
            if (VAL2HASH(v)->len == 0) return 0;
            v = korb_hash_pairs(VAL2HASH(v))[0];
            if (SYMBOL_P(v)) {                                   /* `name: ` label form, or quoted */
                const char *const nm = korb_sym_name(vm, SYM2ID(v));
                return korb_sym_shows_raw(vm, nm, vm->sym_lens[SYM2ID(v)], vm->sym_encs[SYM2ID(v)]) && korb_sym_label_bare_enc(vm, nm, vm->sym_lens[SYM2ID(v)], vm->sym_encs[SYM2ID(v)]) ? 0 : -1;
            }
        } else if (KORB_RANGE_P(v)) {
            if (VAL2RANGE(v)->rbegin == KORB_NIL) return -1;
            v = VAL2RANGE(v)->rbegin;
        } else return -1;
    }
    return -1;
}
/* An ivar name in Kernel#inspect's UTF-8 result: a name in another encoding is transcoded (CRuby shows `@う=6`). */
static void korb_fput_name_u8(const struct korb_vm *const vm, FILE *const ms, const uint32_t id) {
    const unsigned char *const p = (const unsigned char *)korb_sym_name(vm, id);
    const uint32_t len = vm->sym_lens[id];
    struct korb_tc from, to;
    bool hi = false;
    for (uint32_t i = 0; i < len && !hi; i++) hi = p[i] >= 0x80;
    if (!hi || vm->sym_encs[id] < KORB_ENC_OTHER_MIN || !korb_tc_find(korb_enc_name_of(vm, vm->sym_encs[id]), &from) ||
        from.kind == KTC_ISO2022JP || !korb_tc_find("UTF-8", &to)) { fwrite(p, 1, len, ms); return; }
    for (uint32_t i = 0; i < len; ) {
        uint32_t cp; unsigned char ob[16];
        const uint32_t used = korb_tc_decode(&from, p + i, len - i, &cp);
        const uint32_t wrote = used ? korb_tc_encode_from(&from, &to, cp, ob) : 0;
        if (wrote == 0) { fwrite(p + i, 1, len - i, ms); return; }
        fwrite(ob, 1, wrote, ms);
        i += used;
    }
}
/* an ivar name with non-ASCII bytes in an encoding other than UTF-8 */
static bool korb_sym_foreign_p(const struct korb_vm *const vm, const uint32_t id) {
    if (vm->sym_encs[id] == KORB_ENC_UTF8) return false;
    const unsigned char *const p = (const unsigned char *)korb_sym_name(vm, id);
    for (uint32_t i = 0; i < vm->sym_lens[id]; i++) if (p[i] >= 0x80) return true;
    return false;
}
/* the bytes of name `id` in encoding `to` (n of them); false when it cannot be transcoded */
static bool korb_name_in_enc(const struct korb_vm *const vm, const uint32_t id, const uint32_t to, char *const out, const uint32_t cap, uint32_t *const n) {
    struct korb_tc tf, tt;
    if (!korb_tc_find(korb_enc_name_of(vm, vm->sym_encs[id]), &tf) || !korb_tc_find(korb_enc_name_of(vm, to), &tt) ||
        tf.kind == KTC_ISO2022JP || tt.kind == KTC_ISO2022JP) return false;
    const unsigned char *const p = (const unsigned char *)korb_sym_name(vm, id);
    const uint32_t len = vm->sym_lens[id];
    uint32_t o = 0;
    for (uint32_t i = 0; i < len; ) {
        uint32_t cp; unsigned char ob[16];
        const uint32_t used = korb_tc_decode(&tf, p + i, len - i, &cp);
        const uint32_t wrote = used ? korb_tc_encode_from(&tf, &tt, cp, ob) : 0;
        if (wrote == 0 || o + wrote > cap) return false;
        memcpy(out + o, ob, wrote); o += wrote; i += used;
    }
    *n = o;
    return true;
}
/* "#<C:0x… @a=v, …>" appended piece by piece with encoding negotiation (CRuby's rb_str_buf_append): slots[0] the
 * object, slots[1] its values; `head` the "#<C:0x…" part */
static RESULT korb_obj_inspect_negotiated(CTX *c, korb_value *slots, const char *const head, const uint32_t *const syms, const uint32_t n) {
    slots[2] = UNWRAP(korb_str_new(c, slots + 2, head, (uint32_t)strlen(head)));
    bool head_ascii = true;   /* "#<Inspectあ:0x…": a non-ASCII class name is UTF-8 */
    for (const unsigned char *p = (const unsigned char *)head; *p && head_ascii; p++) head_ascii = *p < 0x80;
    KORB_STR_ENC_SET(slots[2], head_ascii ? KORB_ENC_USASCII : KORB_ENC_UTF8);
    const korb_ref out = KORB_REF_AT(&slots[2]);
    const uint32_t mid_inspect = korb_intern_lit(c->vm, "inspect", 7);
    for (uint32_t i = 0; i < n; i++) {
        CHECK(korb_str_cat(c, slots + 3, out, i == 0 ? " " : ", ", i == 0 ? 1 : 2));
        /* a name: the first non-ASCII one sets the encoding, later ones are transcoded into it (CRuby) */
        bool ascii_so_far = true;
        { const uint32_t ol = VAL2STR(slots[2])->len; const unsigned char *const op = (const unsigned char *)korb_str_ptr(VAL2STR(slots[2]));
          for (uint32_t k = 0; k < ol && ascii_so_far; k++) ascii_so_far = op[k] < 0x80; }
        char nb[512]; uint32_t nl = 0;
        if (!ascii_so_far && c->vm->sym_encs[syms[i]] != KORB_STR_ENC(slots[2]) &&
            korb_name_in_enc(c->vm, syms[i], KORB_STR_ENC(slots[2]), nb, sizeof nb, &nl)) {
            CHECK(korb_str_cat(c, slots + 3, out, nb, nl));
        } else {
            slots[3] = UNWRAP(korb_str_new(c, slots + 3, korb_sym_name(c->vm, syms[i]), c->vm->sym_lens[syms[i]]));
            KORB_STR_ENC_SET(slots[3], c->vm->sym_encs[syms[i]]);
            CHECK(korb_str_append_negotiated(c, slots + 4, out, KORB_REF_AT(&slots[3])));
        }
        CHECK(korb_str_cat(c, slots + 3, out, "=", 1));
        slots[3] = korb_ary_ptr(VAL2ARY(slots[1]))[i];
        const RESULT ir = korb_send_impl(c, slots + 4, mid_inspect, 0, 0, NULL, NULL, NULL);   /* receiver at slots[3] */
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        slots[3] = ir.value;
        if (UNLIKELY(!KORB_STRING_P(slots[3]))) {   /* rb_inspect: a non-String #inspect goes through #to_s */
            const RESULT sr = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            slots[3] = sr.value;
            if (!KORB_STRING_P(slots[3])) continue;
        }
        CHECK(korb_str_append_negotiated(c, slots + 4, out, KORB_REF_AT(&slots[3])));
    }
    CHECK(korb_str_cat(c, slots + 3, out, ">", 1));
    return RESULT_OK(slots[2]);
}
static void korb_fprint_str_escape(const struct korb_vm *vm, FILE *fp, const char *bytes, uint32_t len, uint32_t enc);
static inline bool korb_print_too_deep(const CTX *c, const korb_value *slots, int depth);

static RESULT korb_inspect_call(CTX *c, korb_value *slots, const uint32_t mid) {
    if (LIKELY(c->refinements == KORB_NIL)) return korb_send(c, slots, mid, 0, 0);

    /* rb_inspect dispatches outside the caller's lexical scope. */
    korb_refine_push(c);
    c->refinements = KORB_NIL;
    const RESULT r = korb_send(c, slots, mid, 0, 0);
    korb_refine_pop(c);
    return r;
}

static RESULT korb_send_inspect(CTX *c, korb_value *slots, const uint32_t mid) {
    const korb_value klass = KORB_OBJECT_P(slots[0]) ? korb_obj_real_klass(slots[0]) : KORB_NIL;
    const struct korb_method *const method = KORB_CLASS_P(klass) && KORB_ARRAY_P(VAL2CLASS(klass)->members)
        ? korb_class_find_method(korb_dispatch_class(c, slots[0]), mid, NULL) : NULL;
    const bool track = method && method->kind == KORB_METHOD_CFUNC &&
        (method->rfn == korb_m_struct_inspect || method->rfn == korb_m_data_inspect);
    if (track) {
        /* The Struct/Data member printer needs to see a cycle through its receiver. */
        if (VAL2OBJ(slots[0])->head.flags & KORB_FL_JOIN_VISITING) {
            char *buf = NULL;
            size_t len = 0;
            FILE *const stream = open_memstream(&buf, &len);
            if (!stream) abort();
            korb_fprint_inspect_d(c, NULL, stream, slots[0], 1);
            fclose(stream);
            const RESULT r = korb_str_new(c, slots + 1, buf, (uint32_t)len);
            free(buf);
            if (LIKELY(r.state == KORB_NORMAL)) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);
            return r;
        }
        VAL2OBJ(slots[0])->head.flags |= KORB_FL_JOIN_VISITING;
    }
    const RESULT r = korb_inspect_call(c, slots + 1, mid);
    if (track) VAL2OBJ(slots[0])->head.flags &= (uint16_t)~KORB_FL_JOIN_VISITING;
    return r;
}

/* rb_inspect: keep nonlocal exits and escape text outside the inspect encoding. */
static RESULT korb_inspect_value(CTX *c, korb_value *slots, const uint32_t mid) {
    RESULT r = korb_send_inspect(c, slots, mid);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (!KORB_STRING_P(r.value)) {
        slots[0] = r.value;
        r = korb_inspect_call(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (!KORB_STRING_P(r.value)) r = korb_any_to_s(c, slots + 1, slots[0]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    const uint32_t enc = KORB_STR_ENC(r.value);
    const uint32_t target = c->vm->enc_internal != UINT32_MAX ? c->vm->enc_internal : c->vm->enc_external;
    if ((enc == target && korb_enc_ascii_compat_idx(c->vm, target)) || korb_str_ascii_only_p(c->vm, r.value)) return r;

    char *buf = NULL;
    size_t len = 0;
    FILE *const stream = open_memstream(&buf, &len);
    if (!stream) abort();
    const KorbString *const str = VAL2STR(r.value);
    korb_fprint_str_escape(c->vm, stream, korb_str_ptr(str), str->len, enc);
    fclose(stream);
    r = korb_str_new(c, slots + 1, buf, (uint32_t)len);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
    return r;
}

static RESULT korb_ary_inspect(CTX *c, korb_value *slots, korb_ref self) {
    /* Returning RESULT preserves an element's nonlocal exit across #inspect. */
    const KorbArray *const ary = VAL2ARY(KORB_REF_GET(self));
    const bool recursive = (ary->head.flags & KORB_FL_JOIN_VISITING) || korb_print_too_deep(c, slots, 0);
    if (recursive || ary->len == 0) {
        const RESULT r = recursive ? korb_str_new(c, slots, "[...]", 5) : korb_str_new(c, slots, "[]", 2);
        if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
        return r;
    }

    slots[0] = UNWRAP(korb_str_new(c, slots, "[", 1));
    const korb_ref out = KORB_REF_AT(&slots[0]);
    const uint32_t mid = korb_intern_lit(c->vm, "inspect", 7);
    VAL2ARY(KORB_REF_GET(self))->head.flags |= KORB_FL_JOIN_VISITING;
    RESULT r = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(self))->len; i++) {
        slots[1] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(self)))[i];
        r = korb_inspect_value(c, slots + 1, mid);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
        slots[1] = r.value;
        if (i == 0) KORB_STR_ENC_SET(slots[0], KORB_STR_ENC(slots[1]));
        else {
            r = korb_str_cat(c, slots + 2, out, ", ", 2);
            if (UNLIKELY(r.state != KORB_NORMAL)) break;
        }
        r = korb_str_append_negotiated(c, slots + 2, out, KORB_REF_AT(&slots[1]));
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
    }
    VAL2ARY(KORB_REF_GET(self))->head.flags &= (uint16_t)~KORB_FL_JOIN_VISITING;
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    CHECK(korb_str_cat(c, slots + 1, out, "]", 1));
    return RESULT_OK(slots[0]);
}

static RESULT korb_hash_inspect_label(CTX *c, korb_value *slots, const uint32_t id) {
    const struct korb_vm *const vm = c->vm;
    const char *const name = korb_sym_name(vm, id);
    const uint32_t len = vm->sym_lens[id], enc = vm->sym_encs[id];
    RESULT r = korb_m_sym_name(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(NULL, 0));
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (korb_sym_shows_raw(vm, name, len, enc) && korb_sym_label_bare_enc(vm, name, len, enc)) return r;
    slots[0] = r.value;
    return korb_m_obj_inspect(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(NULL, 0));
}

static RESULT korb_hash_inspect_pairs(CTX *c, korb_value *slots, korb_ref self, korb_ref out) {
    const uint32_t mid = korb_intern_lit(c->vm, "inspect", 7);
    for (uint32_t i = 0; i < VAL2HASH(KORB_REF_GET(self))->len;) {
        const korb_value *const pair = korb_hash_pairs(VAL2HASH(KORB_REF_GET(self))) + 2 * i;
        slots[0] = pair[0];
        slots[1] = pair[1];
        const bool label = SYMBOL_P(slots[0]);
        slots[2] = slots[0];
        slots[2] = label ? UNWRAP(korb_hash_inspect_label(c, slots + 2, SYM2ID(slots[0])))
                         : UNWRAP(korb_inspect_value(c, slots + 2, mid));
        if (VAL2STR(KORB_REF_GET(out))->len == 1) {
            /* rb_enc_copy takes the Symbol name's encoding before quoting. */
            const uint32_t enc = label ? c->vm->sym_encs[SYM2ID(slots[0])] : KORB_STR_ENC(slots[2]);
            KORB_STR_ENC_SET(KORB_REF_GET(out), enc);
        } else {
            CHECK(korb_str_cat(c, slots + 3, out, ", ", 2));
        }
        CHECK(korb_str_append_negotiated(c, slots + 3, out, KORB_REF_AT(&slots[2])));
        CHECK(korb_str_cat(c, slots + 3, out, label ? ": " : " => ", label ? 2 : 4));
        slots[1] = UNWRAP(korb_inspect_value(c, slots + 1, mid));
        CHECK(korb_str_append_negotiated(c, slots + 2, out, KORB_REF_AT(&slots[1])));
        /* A deleted key is replaced at this index by its successor. */
        const KorbHash *const h = VAL2HASH(KORB_REF_GET(self));
        if (i < h->len && korb_hash_pairs(h)[2 * i] == slots[0]) i++;
    }
    return korb_str_cat(c, slots, out, "}", 1);
}

static RESULT korb_hash_inspect(CTX *c, korb_value *slots, korb_ref self) {
    const KorbHash *const h = VAL2HASH(KORB_REF_GET(self));
    if (h->len == 0 || (h->head.flags & KORB_FL_JOIN_VISITING) || korb_print_too_deep(c, slots, 0)) {
        const RESULT r = h->len == 0 ? korb_str_new(c, slots, "{}", 2) : korb_str_new(c, slots, "{...}", 5);
        if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
        return r;
    }

    slots[0] = UNWRAP(korb_str_new(c, slots, "{", 1));
    VAL2HASH(KORB_REF_GET(self))->head.flags |= KORB_FL_JOIN_VISITING;
    VAL2HASH(KORB_REF_GET(self))->iter_lev++;
    const RESULT r = korb_hash_inspect_pairs(c, slots + 1, self, KORB_REF_AT(&slots[0]));
    VAL2HASH(KORB_REF_GET(self))->iter_lev--;
    VAL2HASH(KORB_REF_GET(self))->head.flags &= (uint16_t)~KORB_FL_JOIN_VISITING;
    return r.state == KORB_NORMAL ? RESULT_OK(slots[0]) : r;
}

static RESULT korb_m_obj_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (KORB_ARRAY_P(KORB_REF_GET(self))) return korb_ary_inspect(c, slots, self);
    if (KORB_HASH_P(KORB_REF_GET(self))) return korb_hash_inspect(c, slots, self);
    /* Start clean: a formatter call that does NOT re-raise (korb_raise_frozen_at
     * builds its message this way) can leave one parked, and it must not surface
     * here.  Nested #inspect clears before anything of ours is parked. */
    c->inspect_exc = KORB_NIL;   /* a stale one: an element loop stops at the exception it parks, so no inspect starts while one is due */
    korb_value v0 = KORB_REF_GET(self);
    if (UNLIKELY(KORB_CLASS_P(v0))) return korb_m_obj_to_s(c, slots, self, a);   /* bound to a class: rb_any_to_s */
    /* A plain object inspects as "#<Class:0x.. @a=1, @b=2>" — and as "#<Class:0x..>"
     * with no ivars.  The zero-ivar case must NOT fall through to the generic
     * formatter below: that one ends at #to_s, but CRuby's default #inspect never
     * consults #to_s (`class T; def to_s = "TS"; end; T.new.inspect` is
     * "#<T:0x…>", not "TS").  Struct/Data render their members below. */
    if (KORB_OBJECT_P(v0) && !KORB_OBJ_MAIN_P(v0) &&
        !KORB_ARRAY_P(VAL2CLASS(korb_obj_real_klass(v0))->members)) {
        char *buf = NULL; size_t sz = 0;
        FILE *ms = open_memstream(&buf, &sz);
        if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
        uint32_t syms[64]; uint32_t n = 0;
        /* Ruby 4.x: a private #instance_variables_to_inspect picks which ivars to
         * show.  nil = all (what Kernel's own default answers, so only a real
         * override is dispatched); an Array names them in ITS order, skipping
         * ones the object does not have; anything else is a TypeError. */
        bool listed = false;
        {
            korb_value hook_owner = KORB_NIL;
            const uint32_t mid_ivti = korb_intern_lit(c->vm, "instance_variables_to_inspect", 29);
            /* rb_check_funcall: an overridden #respond_to? is asked first (rspec-mocks' stubbed one recurses on CRuby) */
            slots[0] = v0;
            RESULT rerr;
            const int ur = korb_user_respond_to(c, slots, &slots[0], mid_ivti, &rerr);
            if (UNLIKELY(rerr.state != KORB_NORMAL)) { fclose(ms); free(buf); return rerr; }
            v0 = slots[0];
            const korb_value dcls = korb_dispatch_class(c, v0);
            if (UNLIKELY(ur != 0 && KORB_CLASS_P(dcls) &&
                         korb_class_find_method(dcls, mid_ivti, &hook_owner) != NULL &&
                         hook_owner != korb_const_get(c->vm, korb_intern_lit(c->vm, "Kernel", 6)))) {
                slots[0] = v0;                              /* root across the dispatch */
                const RESULT hr = korb_send_impl(c, slots + 1, mid_ivti, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(hr.state != KORB_NORMAL)) { fclose(ms); free(buf); return hr; }
                v0 = slots[0];                              /* it ran Ruby: re-read */
                if (hr.value != KORB_NIL) {
                    if (UNLIKELY(!KORB_ARRAY_P(hr.value))) {
                        fclose(ms); free(buf);
                        return korb_raise(c, slots + 1, KORB_E_TYPE, 0,
                                          "Expected #instance_variables_to_inspect to return an Array or nil, but it returned %s",
                                          korb_coerce_name(c, hr.value));
                    }
                    /* the list FILTERS; the object's own ivar order is kept (CRuby) */
                    slots[1] = hr.value;                    /* root the list */
                    const uint32_t sid0 = VAL2OBJ(v0)->shape_id;
                    const uint32_t nvv = c->vm->shapes[sid0].ivar_count;
                    const uint32_t nall = nvv < 64 ? nvv : 64;
                    uint32_t all[64];
                    for (uint32_t sid = sid0; sid; ) { const struct korb_shape *sh = &c->vm->shapes[sid]; if (sh->ivar_count >= 1 && sh->ivar_count <= nall) all[sh->ivar_count - 1] = sh->edge_sym; sid = sh->parent; }
                    const KorbArray *const la = VAL2ARY(slots[1]);
                    for (uint32_t i = 0; i < nall; i++) {
                        bool want = false;
                        for (uint32_t j = 0; j < la->len && !want; j++)
                            if (korb_ary_ptr(la)[j] == ID2SYM(all[i])) want = true;
                        if (want) syms[n++] = all[i];
                    }
                    listed = true;
                }
            }
        }
        if (!listed) {
            const uint32_t sid0 = VAL2OBJ(v0)->shape_id;
            const uint32_t nvv = c->vm->shapes[sid0].ivar_count;
            const uint32_t nall = nvv < 64 ? nvv : 64;
            uint32_t all[64];
            for (uint32_t sid = sid0; sid; ) { const struct korb_shape *s = &c->vm->shapes[sid]; if (s->ivar_count >= 1 && s->ivar_count <= nall) all[s->ivar_count - 1] = s->edge_sym; sid = s->parent; }
            for (uint32_t i = 0; i < nall; i++) {           /* the ivars #instance_variables shows (korb_m_obj_ivars) */
                const char *const nm = korb_sym_name(c->vm, all[i]);
                if (nm == NULL || nm[0] != '@') continue;
                if (nm[1] == '_' && nm[2] == '_' && all[i] < c->vm->boot_sym_cnt) continue;
                syms[n++] = all[i];
            }
        }
        fputs("#<", ms);
        korb_fprint_class_desc(c, ms, korb_obj_real_klass(v0));
        fprintf(ms, ":0x%016lx", korb_inspect_addr(c, v0));
        slots[0] = v0;                                       /* root the object across nested #inspect dispatch */
        const bool cyc = (((const AroObjectHeader *)(uintptr_t)v0)->flags & KORB_FL_JOIN_VISITING) != 0;
        if (cyc) {
            fputs(" ...", ms);                               /* already being inspected → recursion marker */
        } else {
            /* the values as they are now: an element's #inspect may remove the others (CRuby iterates a copy) */
            const RESULT ar = korb_ary_new(c, slots + 1, n);
            if (UNLIKELY(ar.state != KORB_NORMAL)) { fclose(ms); free(buf); return ar; }
            slots[1] = ar.value;
            for (uint32_t i = 0; i < n; i++) {
                const RESULT pr = korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), korb_ivar_get(c, slots[0], ID2SYM(syms[i])));
                if (UNLIKELY(pr.state != KORB_NORMAL)) { fclose(ms); free(buf); return pr; }
            }
            bool foreign = false;
            for (uint32_t i = 0; i < n && !foreign; i++) foreign = korb_sym_foreign_p(c->vm, syms[i]);
            if (UNLIKELY(foreign)) {                       /* a non-UTF-8 name: the result takes its encoding (CRuby) */
                fclose(ms);
                char head[256];
                snprintf(head, sizeof head, "%.*s", (int)(sz < sizeof head - 1 ? sz : sizeof head - 1), buf ? buf : "");
                free(buf);
                ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_JOIN_VISITING;
                const RESULT fr = korb_obj_inspect_negotiated(c, slots, head, syms, n);
                ((AroObjectHeader *)(uintptr_t)slots[0])->flags &= ~KORB_FL_JOIN_VISITING;
                return fr;
            }
            ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_JOIN_VISITING;
            for (uint32_t i = 0; i < n; i++) {
                fputs(i == 0 ? " " : ", ", ms);
                korb_fput_name_u8(c->vm, ms, syms[i]); fputc('=', ms);
                /* slots[1] is re-read each step: the element dispatch below moves it */
                korb_fprint_inspect_d(c, slots + 2, ms, korb_ary_ptr(VAL2ARY(slots[1]))[i], 1);
            }
            ((AroObjectHeader *)(uintptr_t)slots[0])->flags &= ~KORB_FL_JOIN_VISITING;
        }
        fputc('>', ms);
        fclose(ms);
        { const RESULT pe = korb_inspect_take_exc(c);   /* an ivar's #inspect raised: CRuby does not swallow it */
          if (UNLIKELY(pe.state != KORB_NORMAL)) { free(buf); return pe; } }
        RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
        free(buf);
        if (LIKELY(r.state == KORB_NORMAL)) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);
        return r;
    }
    char *buf = NULL; size_t sz = 0;
    FILE *ms = open_memstream(&buf, &sz);
    if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    const bool saved_text = c->inspect_text;
    c->inspect_text = false;
    korb_fprint_inspect_s(c, slots, ms, KORB_REF_GET(self));   /* containers dispatch element #inspect */
    const bool text = c->inspect_text;
    c->inspect_text = saved_text;
    fclose(ms);
    { const RESULT pe = korb_inspect_take_exc(c);   /* an element's #inspect raised: CRuby does not swallow it */
      if (UNLIKELY(pe.state != KORB_NORMAL)) { free(buf); return pe; } }
    /* CRuby tags an all-7-bit #inspect result US-ASCII (`[].inspect`, `{}.inspect`) */
    bool ascii = true;
    for (size_t i = 0; i < sz && ascii; i++) if ((unsigned char)buf[i] >= 0x80) ascii = false;
    RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
    free(buf);
    /* CRuby: US-ASCII until an element's inspect brings an encoding of its own (a
     * String's is the default external — US-ASCII when that is not ASCII-compatible) */
    if (LIKELY(r.state == KORB_NORMAL) && !KORB_STRING_P(KORB_REF_GET(self))) {
        const bool set_self = KORB_SET_P(KORB_REF_GET(self));
        const uint32_t resenc = korb_inspect_resenc(c->vm);   /* default_internal, else default_external */
        const bool ext_ok = korb_enc_ascii_compat_idx(c->vm, c->vm->enc_internal != UINT32_MAX ? c->vm->enc_internal : c->vm->enc_external);
        const int first = ascii ? korb_inspect_first_text(c->vm, KORB_REF_GET(self), 0) : -1;
        if (ascii) KORB_STR_ENC_SET(r.value, (first >= 0 ? first == 1 : text) && ext_ok ? resenc : KORB_ENC_USASCII);
        else if (ext_ok) KORB_STR_ENC_SET(r.value, resenc);   /* raw bytes are in the result encoding */
        if (UNLIKELY(set_self)) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);   /* Set#inspect */
        else if (UNLIKELY(korb_inspect_binary_p(KORB_REF_GET(self)))) korb_str_tag_if_ascii(c, r.value, KORB_ENC_BINARY);
    }
    if (LIKELY(r.state == KORB_NORMAL) && KORB_STRING_P(KORB_REF_GET(self)) && UNLIKELY(c->vm->enc_external != KORB_ENC_UTF8 || c->vm->enc_internal != UINT32_MAX))
        KORB_STR_ENC_SET(r.value, korb_inspect_resenc(c->vm));   /* String#inspect: CRuby's resenc */
    return r;
}
static RESULT korb_m_obj_class(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;(void)a; return RESULT_OK(korb_class_obj_of(c, KORB_REF_GET(self)));
}
/* Object#object_id / __id__.  Immediates match CRuby exactly; a heap object gets
 * a serial assigned on first ask (korb_oid_find / korb_oid_assign) — its address
 * is not stable under a moving GC, and Ruby promises the id is. */
static RESULT korb_m_obj_object_id(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;(void)a;
    const korb_value v = KORB_REF_GET(self);
    if (FIXNUM_P(v)) {
        const korb_sword_t n = FIX2LONG(v);
        if (LIKELY(n < FIXNUM_MAX / 2 && n > FIXNUM_MIN / 2)) return RESULT_OK(LONG2FIX(2 * n + 1));
        korb_mp_t z; korb_to_mpz(v, z);                    /* 2n+1 past the Fixnum range → Bignum (CRuby) */
        korb_mp_mul_ui(z, z, 2); korb_mp_add_ui(z, z, 1);
        RESULT r = korb_big_from_mpz(c, slots, z);
        korb_mp_clear(z);
        return r;
    }
    if (v == KORB_NIL)   return RESULT_OK(LONG2FIX(4));
    if (v == KORB_FALSE) return RESULT_OK(LONG2FIX(0));
    if (v == KORB_TRUE)  return RESULT_OK(LONG2FIX(20));
    if (SYMBOL_P(v))     return RESULT_OK(LONG2FIX((korb_sword_t)(((uintptr_t)SYM2ID(v) << 8) | 0x1c)));   /* consistent per symbol */
    if (LIKELY(AROH_IS_GC_OBJECT(v))) {
        const korb_value id = korb_oid_find(c->vm, v);
        return RESULT_OK(id != KORB_NIL ? id : korb_oid_assign(c->vm, v));   /* assign does not GC */
    }
    return RESULT_OK(LONG2FIX((korb_sword_t)((uintptr_t)v >> 2)));   /* Flonum: the value IS the identity */
}
/* `sv is_a? target` — target must already be known to be a class/module.
 * Allocation-free, so the ObjectSpace heap walk can use it as a filter. */
static bool korb_obj_kind_of_p(CTX *c, korb_value sv, korb_value target) {
    /* No `target == Object → true` shortcut: a BasicObject (or a subclass of it)
     * is NOT an Object, and tilt branches on exactly that. */
    /* start from the RAW override (singleton included) so extended modules count.
     * For a class with no own metaclass yet, CRuby still has one (it makes them
     * eagerly), so walk to the nearest materialized one instead of stopping at
     * Class — that is what makes `C.singleton_class.is_a?(Class.singleton_class)`
     * true. */
    korb_value cls;
    if (KORB_OBJECT_P(sv) && !(((const AroObjectHeader *)(uintptr_t)sv)->flags & KORB_FL_HAS_KLASS) &&
        !KORB_OBJ_MAIN_P(sv))
        cls = VAL2OBJ(sv)->klass;                     /* a plain instance: its class, no lookup (is_a? 165, Module#=== 150 a request) */
    else if (AROH_IS_GC_OBJECT(sv) && (((const AroObjectHeader *)(uintptr_t)sv)->flags & KORB_FL_HAS_KLASS))
        cls = korb_klass_override_get(c->vm, sv);
    else if (KORB_CLASS_P(sv) && !VAL2CLASS(sv)->is_module)
        cls = korb_dispatch_class(c, sv);
    else
        cls = korb_class_obj_of(c, sv);
    if (!VAL2CLASS(target)->is_module) {             /* a class is never in an include / prepend list */
        for (; KORB_CLASS_P(cls); cls = VAL2CLASS(cls)->superclass) if (cls == target) return true;
        return false;
    }
    const korb_value start = cls;
    const bool track = c->vm->module_in_module;
    bool nested = false;                              /* a member module carrying modules of its own */
    while (KORB_CLASS_P(cls)) {
        if (cls == target) return true;
        korb_value pre = VAL2CLASS(cls)->prepended;           /* prepended modules count */
        if (pre != KORB_NIL) {
            const KorbArray *pa = VAL2ARY(pre);
            for (uint32_t j = 0; j < pa->len; j++) {
                const korb_value m = korb_ary_ptr(pa)[j];
                if (m == target) return true;
                if (UNLIKELY(track)) nested |= KORB_CLASS_P(m) && (VAL2CLASS(m)->prepended != KORB_NIL || VAL2CLASS(m)->included != KORB_NIL);
            }
        }
        korb_value inc = VAL2CLASS(cls)->included;            /* included/extended modules count */
        if (inc != KORB_NIL) {
            const KorbArray *ia = VAL2ARY(inc);
            for (uint32_t j = 0; j < ia->len; j++) {
                const korb_value m = korb_ary_ptr(ia)[j];
                if (m == target) return true;
                if (UNLIKELY(track)) nested |= KORB_CLASS_P(m) && (VAL2CLASS(m)->prepended != KORB_NIL || VAL2CLASS(m)->included != KORB_NIL);
            }
        }
        cls = VAL2CLASS(cls)->superclass;
    }
    /* rare: a module that only a prepended / included MODULE brings along */
    return nested && korb_class_has_ancestor(start, target);
}
static RESULT korb_m_obj_is_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CINL_OBJ_IS_A(KORB_CINL_FN)
    return korb_raise(c, slots, KORB_E_TYPE, 0, "class or module required");
}
/* cold: keeps respond_to?'s prologue small */
static __attribute__((noinline, cold)) RESULT korb_respond_to_argc_error(CTX *c, korb_value *slots, korb_slice a) {
    return korb_raise_argc(c, slots, (uint32_t)KORB_SLICE_LEN(a), 1, 2);
}
static RESULT korb_m_obj_respond_to(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    struct korb_vm *const vm = c->vm;
    uint32_t mid;   /* Symbol/String, or #to_str-coercible */
    if (UNLIKELY((uint32_t)KORB_SLICE_LEN(a) - 1u > 1u)) return korb_respond_to_argc_error(c, slots, a);   /* given 0 or 3+; before the GET */
    { RESULT nr = korb_arg_to_mid(c, slots, KORB_SLICE_GET(a, 0), &mid); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    const korb_value incv = (KORB_SLICE_LEN(a) >= 2) ? KORB_SLICE_GET(a, 1) : KORB_FALSE;
    const bool include_priv = (incv != KORB_NIL && incv != KORB_FALSE);
    /* a class receiver is left out: classes without a materialized metaclass share Class as their
     * dispatch class, yet answer differently (NilClass has no ::new, Object does) */
    /* a refined scope answers by its own refinements too (korb_responds_to): no cache there */
    const korb_value rk = (KORB_CLASS_P(KORB_REF_GET(self)) || korb_site_refined(c)) ? KORB_NIL : korb_dispatch_class(c, KORB_REF_GET(self));
    struct korb_rt_entry *const rts = korb_rt_set(vm, rk, mid, include_priv);
    if (LIKELY(KORB_CLASS_P(rk))) {
        const struct korb_rt_entry *const e = korb_rt_find(vm, rts, rk, mid, include_priv);
        if (LIKELY(e != NULL)) return RESULT_OK(e->ans ? KORB_TRUE : KORB_FALSE);
    }
#define KORB_RT_ANSWER(b) do { if (KORB_CLASS_P(rk)) korb_rt_fill(vm, rts, rk, mid, include_priv, (b)); \
        return RESULT_OK((b) ? KORB_TRUE : KORB_FALSE); } while (0)
    if (korb_responds_to(c, KORB_REF_GET(self), mid)) {
        /* Private/protected methods are not "responded to" unless include_all —
         * but CRuby still asks #respond_to_missing? about them, so fall through
         * instead of answering false here. */
        const korb_value dcls = korb_dispatch_class(c, KORB_REF_GET(self));
        korb_value mdef = KORB_NIL;
        const struct korb_method *const me = KORB_CLASS_P(dcls) ? korb_find_method_c(c->vm, dcls, mid, &mdef) : NULL;
        if (me == NULL || (me->visibility == 0 && (!me->hidden || mid == korb_intern_lit(vm, "instance_variables", 18))) || include_priv) KORB_RT_ANSWER(true);   /* hidden is plumbing (no such method in CRuby); Struct's instance_variables is real */
    }
    /* respond_to_missing?(name, include_private) fallback (pairs with method_missing). */
    const uint32_t rtm = vm->mid_respond_to_missing;
    const korb_value dcls = korb_dispatch_class(c, KORB_REF_GET(self));
    korb_value rtm_def = KORB_NIL;
    const struct korb_method *const rtm_m = KORB_CLASS_P(dcls) ? korb_find_method_c(c->vm, dcls, rtm, &rtm_def) : NULL;
    if (rtm_m != NULL && rtm_m != vm->rtm_default) {   /* the default answers false: no dispatch (liquid: 750k per run) */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(mid);
        slots[2] = (!KORB_STRING_P(KORB_SLICE_GET(a, 0)) || KORB_SLICE_LEN(a) < 2) ? (include_priv ? KORB_TRUE : KORB_FALSE) : KORB_SLICE_GET(a, 1);   /* a Symbol name: a bool (CRuby); a String name keeps the argument as given (CRuby does so for a name never interned, which koruby cannot tell apart) */
        const RESULT r = korb_send_impl(c, slots + 3, rtm, 0, 2, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        return RESULT_OK(KORB_TRUTHY(r.value) ? KORB_TRUE : KORB_FALSE);   /* #respond_to? answers a boolean (never cached) */
    }
    KORB_RT_ANSWER(false);
#undef KORB_RT_ANSWER
}
static RESULT korb_m_obj_instance_of(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value target = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_CLASS_P(target))) return korb_raise(c, slots, KORB_E_TYPE, 0, "class or module required");
    return RESULT_OK(korb_class_obj_of(c, KORB_REF_GET(self)) == target ? KORB_TRUE : KORB_FALSE);
}
/* main's private singleton #include: into Object.  It is a singleton method in
 * CRuby, so it wins over an #include a module mixed into Object defines. */
static RESULT korb_m_main_include(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;   /* in load(file, true) the wrapper module takes it (CRuby top_include) */
    return korb_do_include(c, slots, KORB_CLASS_P(c->eval_cref) ? c->eval_cref : korb_builtin_class_obj(c->vm, KORB_C_OBJECT), a);
}
/* Get-or-create obj's singleton class (a per-instance class whose superclass is
 * obj's current class, is_singleton=1), recorded in the override table.  obj must
 * be a heap object.  Returns the singleton (rooted via the table). */
RESULT korb_obj_singleton(CTX *c, korb_value *slots, korb_value obj) {
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(!AROH_IS_GC_OBJECT(obj))) {
        /* nil/true/false: the singleton "is" their class (NilClass/TrueClass/FalseClass);
         * other immediates (Integer/Float/Symbol) can't have one (CRuby raises). */
        if (obj == KORB_NIL || obj == KORB_TRUE || obj == KORB_FALSE)
            return RESULT_OK(korb_class_obj_of(c, obj));
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't define singleton");
    }
    if (UNLIKELY(korb_fstring_p(vm, obj))) return korb_raise(c, slots, KORB_E_TYPE, 0, "can't define singleton");
    /* Giving a CHILLED literal a singleton class ends its chilled status, with the
     * same warning a mutation gets (CRuby) — otherwise the singleton would be
     * born frozen and `"lit".extend(M)` would raise. */
    if (UNLIKELY((KORB_STRING_P(obj) || KORB_ARRAY_P(obj)) && (((AroObjectHeader *)(uintptr_t)obj)->flags & KORB_FL_CHILLED))) {   /* or an ARY_COW Array (the same bit) */
        slots[0] = obj;
        CHECK(korb_raise_frozen(c, slots + 1, slots[0]));   /* chilled → warn + unchill, never raises here */
        obj = slots[0];
    }
    {   /* heap Integer (bignum) / Float / Symbol have no singleton either */
        const enum korb_class kc = korb_class_of(obj);
        if (UNLIKELY(kc == KORB_C_INTEGER || kc == KORB_C_FLOAT || kc == KORB_C_SYMBOL))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "can't define singleton");
    }
    if (((const AroObjectHeader *)(uintptr_t)obj)->flags & KORB_FL_HAS_KLASS) {
        korb_value ov = korb_klass_override_get(vm, obj);
        if (KORB_CLASS_P(ov) && VAL2CLASS(ov)->is_singleton) {
            VAL2CLASS(ov)->eval_only = 0;                /* asked for explicitly → a real materialization */
            return RESULT_OK(ov);
        }
    }
    slots[0] = obj;                                                              /* root self across class alloc */
    korb_value cur;
    if (KORB_CLASS_P(obj)) {
        /* metaclass hierarchy: a class's singleton inherits from its PARENT class's
         * singleton (built lazily + memoized), so subclasses inherit class methods.
         * Also for a singleton class: #<Class:BasicObject>'s super is Class, so the
         * meta^n chain terminates at #<Class:Class>. */
        const korb_value parent = VAL2CLASS(obj)->superclass;
        if (KORB_CLASS_P(parent)) {
            cur = UNWRAP(korb_obj_singleton(c, slots + 2, parent));              /* parent metaclass (recursion; GC may move obj) */
            obj = slots[0];                                                      /* re-read */
        } else {
            cur = korb_class_obj_of(c, slots[0]);                               /* top of the chain → Class */
        }
    } else if (!KORB_OBJECT_P(obj) && (((const AroObjectHeader *)(uintptr_t)obj)->flags & KORB_FL_HAS_KLASS)) {
        cur = korb_klass_override_get(vm, obj);
    } else {
        cur = korb_class_obj_of(c, slots[0]);
    }
    slots[1] = cur;
    korb_value sing = UNWRAP(korb_class_new(c, slots + 2, 0, slots[1]));               /* anonymous, super=cur */
    VAL2CLASS(sing)->is_singleton = 1;
    VAL2CLASS(sing)->sing_plain = !KORB_CLASS_P(slots[0]) && slots[0] != vm->top_self;
    const bool is_main = KORB_OBJECT_P(slots[0]) && KORB_OBJ_MAIN_P(slots[0]);
    VAL2CLASS(sing)->is_main = is_main;
    slots[2] = sing;
    ARO_STORE(c, VAL2CLASS(slots[2]), (korb_value *)(uintptr_t)&VAL2CLASS(slots[2])->attached, slots[0]);   /* sing is the holder that scans it */
    if ((((const AroObjectHeader *)(uintptr_t)slots[0])->flags & KORB_FL_FROZEN) || korb_numeric_obj_frozen_p(slots[0]))   /* a frozen object's singleton is frozen */
        ((AroObjectHeader *)(uintptr_t)slots[2])->flags |= KORB_FL_FROZEN;
    korb_klass_override_set(c, slots[0], slots[2]);                               /* obj/sing rooted, no GC in set */
    if (UNLIKELY(is_main)) {
        korb_class_def_cfn(c, slots[2], "include", korb_m_main_include, -1);
        const KorbClass *const sk = VAL2CLASS(slots[2]);
        const uint32_t inc = korb_intern_lit(vm, "include", 7);
        for (uint32_t i = 0; i < sk->method_cnt; i++) if (sk->methods[i]->mid == inc) sk->methods[i]->visibility = 1;
    }
    return RESULT_OK(slots[2]);
}
/* Object#singleton_class — the object's (lazily-created) singleton class. */
static RESULT korb_m_obj_singleton_class(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; korb_value sv = KORB_REF_GET(self);
    if (sv == KORB_NIL || sv == KORB_TRUE || sv == KORB_FALSE)   /* their class IS their singleton */
        return RESULT_OK(korb_class_obj_of(c, sv));
    if (UNLIKELY(!AROH_IS_GC_OBJECT(sv)))                        /* Integer / Symbol / Float */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't define singleton");
    return korb_obj_singleton(c, slots, sv);
}
/* Object#initialize_copy / initialize_clone (private) — the default hook: type-
 * check + return self (the actual ivar copy is done by dup/clone). */
static RESULT korb_m_obj_initialize_copy(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value sv = KORB_REF_GET(self), o = KORB_SLICE_GET(a, 0);
    if (sv == o) return RESULT_OK(sv);
    if (UNLIKELY(!AROH_IS_GC_OBJECT(sv))) return korb_raise_frozen(c, slots, sv);   /* immediates (Integer/Symbol/...) are frozen */
    if (UNLIKELY(korb_numeric_obj_frozen_p(sv))) return korb_raise_frozen(c, slots, sv);
    KORB_CHECK_FROZEN(c, slots, sv);
    sv = KORB_REF_GET(self); o = KORB_SLICE_GET(a, 0);   /* a chilled receiver warns (may GC) */
    if (korb_class_of(sv) != korb_class_of(o) ||
        ((KORB_OBJECT_P(sv) || KORB_CLASS_P(sv)) && korb_class_obj_of(c, sv) != korb_class_obj_of(c, o)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "initialize_copy should take same class object");
    return RESULT_OK(sv);
}
/* Range#initialize_copy: unlike Kernel's, a frozen receiver raises even for `initialize_copy(self)` (CRuby range_modify). */
static RESULT korb_m_range_initialize_copy(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const korb_value rv = KORB_REF_GET(self), ov = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_RANGE_P(rv))) return korb_m_obj_initialize_copy(c, slots, self, a);
    /* dup / clone leave the copy uninitialized and this fills it (range_initialize_copy): a second call is NameError, and a
     * subclass's initialize_copy that skips super keeps an empty Range */
    if (UNLIKELY(!(((const AroObjectHeader *)(uintptr_t)rv)->flags & KORB_FL_RANGE_UNINIT)))
        return korb_raise(c, slots, KORB_E_NAME, 0, "'initialize' called twice");
    if (UNLIKELY(!KORB_RANGE_P(ov))) return korb_m_obj_initialize_copy(c, slots, self, a);   /* TypeError */
    CHECK(korb_m_obj_initialize_copy(c, slots, self, a));   /* the same-class check; no allocation after it */
    KorbRange *const r = VAL2RANGE(KORB_REF_GET(self));
    const KorbRange *const o = VAL2RANGE(KORB_SLICE_GET(a, 0));
    ARO_STORE(c, r, &r->rbegin, o->rbegin);
    ARO_STORE(c, r, &r->rend,   o->rend);
    r->exclude_end = o->exclude_end;
    AroObjectHeader *const h = (AroObjectHeader *)(uintptr_t)r;
    h->flags = (h->flags & ~(uint32_t)KORB_FL_RANGE_UNINIT) | (((const AroObjectHeader *)(uintptr_t)o)->flags & KORB_FL_RANGE_UNINIT);
    return RESULT_OK(KORB_REF_GET(self));
}
/* Set#initialize_copy: a frozen receiver raises even for `initialize_copy(self)`; a non-Set argument is a typed-data TypeError (CRuby). */
static RESULT korb_m_set_initialize_copy(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_SET_P(o)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected set)",
                          o == KORB_NIL ? "nil" : o == KORB_TRUE ? "true" : o == KORB_FALSE ? "false" : KORB_OBJECT_P(o) ? korb_coerce_name(c, o) : korb_type_name(o));
    CHECK(korb_m_obj_initialize_copy(c, slots, self, a));
    if (KORB_REF_GET(self) == KORB_SLICE_GET(a, 0)) return RESULT_OK(KORB_REF_GET(self));
    /* CRuby set_i_initialize_copy: the members and the compare_by_identity flag of the argument replace self's */
    slots[0] = VAL2SET(KORB_SLICE_GET(a, 0))->elems;
    slots[1] = UNWRAP(korb_set_from_array_id(c, slots + 1, KORB_REF_AT(&slots[0]), VAL2SET(KORB_SLICE_GET(a, 0))->by_identity));
    KorbSet *const s = SELF_SET;
    const KorbSet *const e = VAL2SET(slots[1]);
    s->by_identity = e->by_identity;
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->elems, e->elems);
    ARO_STORE(c, s, (korb_value *)(uintptr_t)&s->tbl, e->tbl);
    return RESULT_OK(KORB_REF_GET(self));
}
/* Object#define_singleton_method(name, &block|proc) — define_method on self's
 * singleton class. */
static RESULT korb_m_obj_define_singleton_method(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    RESULT sc = korb_m_obj_singleton_class(c, slots, self, KORB_SLICE_MAKE(NULL, 0));
    if (UNLIKELY(sc.state != KORB_NORMAL)) return sc;
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));    /* the object itself, not its (frozen) singleton class; after the singleton check (a Float: TypeError) */
    if (UNLIKELY(korb_numeric_singleton_frozen_p(KORB_REF_GET(self)))) return korb_raise_frozen(c, slots, KORB_REF_GET(self));
    slots[0] = sc.value;                                  /* root the singleton class across define_method */
    /* always public, even inside that singleton's own `class << x; private` body (CRuby) */
    const uint8_t sv = VAL2CLASS(slots[0])->cur_visibility;
    VAL2CLASS(slots[0])->cur_visibility = 0;
    const RESULT r = korb_m_define_method(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
    VAL2CLASS(slots[0])->cur_visibility = sv;             /* re-read: define_method may have moved it */
    return r;
}
/* (singleton class)#attached_object — reverse the obj→singleton table. */
static RESULT korb_m_class_attached_object(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; struct korb_vm *const vm = c->vm; korb_value cls = KORB_REF_GET(self);
    if (KORB_CLASS_P(cls) && VAL2CLASS(cls)->is_singleton) {
        const korb_value att = korb_sklass_attached(vm, cls);
        if (att != KORB_UNDEF) return RESULT_OK(att);
    }
    char nb[256];
    korb_desc_inspect(c, cls, nb, sizeof nb);
    return korb_raise(c, slots, KORB_E_TYPE, 0, "'%s' is not a singleton class", nb);
}
static RESULT korb_bi_heap_objects(CTX *c, korb_value *slots, korb_slice args);   /* fwd (korb_runtime.c) */
static bool korb_subclass_listed(const korb_value super_cls, const korb_value sub_cls) {
    const korb_value list = VAL2CLASS(super_cls)->subclasses;
    if (list == KORB_NIL) return false;
    const KorbArray *const la = VAL2ARY(list);
    for (uint32_t i = 0; i < la->len; i++)
        if (KORB_SUBCLS_DEC(korb_ary_ptr(la)[i]) == sub_cls) return true;
    return false;
}
/* Classes made in C (boot, lazily built ones) never went through
 * korb_register_subclass: file them on the first #subclasses, not at startup. */
static RESULT korb_file_c_subclasses(CTX *c, korb_value *slots) {
    c->vm->c_subclasses_filed = true;
    slots[0] = korb_builtin_class_obj(c->vm, KORB_C_CLASS);
    const RESULT hr = korb_bi_heap_objects(c, slots + 1, KORB_SLICE_MAKE(slots, 1));
    if (hr.state != KORB_NORMAL) return RESULT_OK(KORB_NIL);   /* backend cannot walk: keep the registered ones */
    slots[0] = hr.value;
    for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i++) {
        const korb_value k = korb_ary_ptr(VAL2ARY(slots[0]))[i];
        if (!KORB_CLASS_P(k) || VAL2CLASS(k)->is_singleton || VAL2CLASS(k)->is_module) continue;
        const korb_value sup = VAL2CLASS(k)->superclass;
        if (!KORB_CLASS_P(sup) || korb_subclass_listed(sup, k)) continue;
        CHECK(korb_register_subclass(c, slots + 1, sup, k));
    }
    return RESULT_OK(KORB_NIL);
}
/* Class#subclasses — direct (immediate) non-singleton subclasses, order unspecified. */
static RESULT korb_m_class_subclasses(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (UNLIKELY(!c->vm->c_subclasses_filed)) CHECK(korb_file_c_subclasses(c, slots));
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    const korb_value list = KORB_CLASS_P(KORB_REF_GET(self)) ? VAL2CLASS(KORB_REF_GET(self))->subclasses : KORB_NIL;
    if (list != KORB_NIL) {
        slots[1] = list;                                   /* root the source list */
        for (uint32_t i = 0; i < VAL2ARY(slots[1])->len; i++) {
            const korb_value sub = KORB_SUBCLS_DEC(korb_ary_ptr(VAL2ARY(slots[1]))[i]);
            if (KORB_CLASS_P(sub) && !VAL2CLASS(sub)->is_singleton)
                CHECK(korb_ary_push_val(c, slots + 2, dst, sub));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Can this value take a singleton class?  nil/true/false borrow their own class;
 * numerics and Symbols cannot (CRuby raises), heap or not. */
static bool korb_singleton_able(const struct korb_vm *const vm, korb_value v) {
    if (!AROH_IS_GC_OBJECT(v)) return v == KORB_NIL || v == KORB_TRUE || v == KORB_FALSE;
    return !(KORB_BIGNUM_P(v) || KORB_FLOAT_P(v) || KORB_RATIONAL_P(v) || KORB_COMPLEX_P(v) || korb_fstring_p(vm, v));
}

/* Object#extend(*mods) — mix the modules into the object's singleton class. */
static RESULT korb_m_obj_extend(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value sv = KORB_REF_GET(self);
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    slots[0] = sv;                                                               /* root self */
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {                           /* all checked before any is mixed in, and before the singleton (1.extend(1) is this TypeError) */
        const korb_value mv = KORB_SLICE_GET(a, i);
        if (UNLIKELY(!KORB_CLASS_P(mv) || !VAL2CLASS(mv)->is_module))
            return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "wrong argument type %s (expected Module)", korb_coerce_name(c, mv));
    }
    if (UNLIKELY(korb_numeric_singleton_frozen_p(sv))) return korb_raise_frozen(c, slots, sv);   /* Rational / Complex are frozen */
    slots[1] = UNWRAP(korb_obj_singleton(c, slots + 2, sv));                      /* singleton (rooted) */
    const uint32_t extended = korb_intern_lit(c->vm, "extended", 8);
    const uint32_t extend_object = korb_intern_lit(c->vm, "extend_object", 13);
    for (uint32_t i = KORB_SLICE_LEN(a); i-- > 0;) {                            /* last first: extend(A, B) puts A nearest (CRuby) */
        slots[2] = KORB_SLICE_GET(a, i);
        if (UNLIKELY(c->vm->refinements_active) && KORB_CLASS_P(korb_refinement_target(c->vm, slots[2])))
            return korb_raise(c, slots + 3, KORB_E_TYPE, 0, "Cannot extend object with refinement");
        /* CRuby routes every extend through the (private, overridable)
         * Module#extend_object; the prelude default does the singleton include. */
        if (LIKELY(korb_responds_to(c, slots[2], extend_object))) {
            slots[3] = slots[2];                                                  /* module = receiver */
            slots[4] = slots[0];                                                  /* the object = arg */
            RESULT er = korb_send_impl(c, slots + 5, extend_object, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        } else if (c->vm->boot_done) {                                           /* undefined on purpose (Singleton) */
            char mn[224]; korb_desc_inspect(c, slots[2], mn, sizeof mn);
            return korb_raise(c, slots + 3, KORB_E_NOMETHOD, 0, "undefined method 'extend_object' for module %s", mn);
        } else {                                                                  /* before the prelude defines it */
            CHECK(korb_do_include(c, slots + 3, slots[1], KORB_SLICE_MAKE(&slots[2], 1)));
        }
        if (UNLIKELY(korb_responds_to(c, slots[2], extended))) {                  /* fire Module#extended(obj) hook */
            slots[3] = slots[2];                                                  /* module = receiver (sp[-2]) */
            slots[4] = slots[0];                                                  /* extended object = arg (sp[-1]) */
            RESULT hr = korb_send_impl(c, slots + 5, extended, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(hr.state != KORB_NORMAL)) return hr;
        }
    }
    return RESULT_OK(slots[0]);
}
/* Module#private/public/protected/module_function — koruby doesn't enforce
 * visibility, so these are no-ops returning the arg (for `private :foo` /
 * `private def foo`) or nil (bare `private`). */
/* Module#deprecate_constant(*names) — mark each so a read warns. */
/* the name's length for the message: a NUL stays in an ASCII-compatible name (CRuby), UTF-16/32 stop at the first one */
static uint32_t korb_const_err_len(struct korb_vm *const vm, const uint32_t id, const char *const nm) {
    const uint32_t e = vm->sym_encs[id];
    return e == KORB_ENC_UTF8 || e == KORB_ENC_USASCII || e == KORB_ENC_BINARY ? vm->sym_lens[id] : (uint32_t)strlen(nm);
}
/* the C format stopped at a NUL in the name: rebuild the message with the whole name (CRuby); slots[0..1] are scratch */
static RESULT korb_nul_name_msg(CTX *const c, korb_value *const slots, const RESULT ne, const char *const pre, const char *const nm, const uint32_t len, const char *const post) {
    if (ne.state != KORB_RAISE || !KORB_EXC_P(ne.value) || memchr(nm, '\0', len) == NULL) return ne;
    slots[0] = ne.value;
    const size_t pl = strlen(pre), tl = strlen(post);
    char *const mb = malloc(pl + len + tl + 1);
    if (mb == NULL) abort();
    memcpy(mb, pre, pl); memcpy(mb + pl, nm, len); memcpy(mb + pl + len, post, tl);
    const RESULT mr = korb_str_new(c, slots + 1, mb, (uint32_t)(pl + len + tl));
    free(mb);
    if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
    if (korb_str_bytes_ascii(mr.value)) KORB_STR_ENC_SET(mr.value, KORB_ENC_USASCII);
    ARO_STORE(c, VAL2EXC(slots[0]), &VAL2EXC(slots[0])->msg, mr.value);
    RESULT out = ne;
    out.value = slots[0];
    return out;
}
/* NameError "constant #<Module:0x…>::Foo not defined" with #name / #receiver (CRuby);
 * a singleton class is shown by its #to_s ("#<Class:#<Class:0x…>>"). */
static RESULT korb_const_not_defined_err(CTX *c, korb_value *slots, const korb_value owner, const uint32_t sym) {
    slots[0] = owner;
    char qn[256];
    if (KORB_CLASS_P(owner) && UNLIKELY(VAL2CLASS(owner)->is_singleton)) {
        const korb_value s = UNWRAP(korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0));
        if (KORB_STRING_P(s)) {
            const uint32_t n = VAL2STR(s)->len < sizeof qn - 1 ? VAL2STR(s)->len : (uint32_t)sizeof qn - 1;
            memcpy(qn, korb_str_ptr(VAL2STR(s)), n); qn[n] = '\0';
        }
        else korb_class_desc_into(c, slots[0], qn, sizeof qn);
    }
    else korb_class_desc_into(c, owner, qn, sizeof qn);
    RESULT ne = korb_raise(c, slots + 1, KORB_E_NAME, 0, "constant %s::%.*s not defined", qn, (int)korb_const_err_len(c->vm, sym, korb_sym_name(c->vm, sym)), korb_sym_name(c->vm, sym));
    { char pre[300]; snprintf(pre, sizeof pre, "constant %s::", qn);
      ne = korb_nul_name_msg(c, slots + 1, ne, pre, korb_sym_name(c->vm, sym), c->vm->sym_lens[sym], " not defined"); }
    return korb_name_err_with(c, slots + 1, ne, ID2SYM(sym), slots[0]);
}
static RESULT korb_m_deprecate_constant(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* even with no names (rb_class_modify_check first) */
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        uint32_t sym;
        { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, i), &sym); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
        const korb_value owner = KORB_REF_GET(self);      /* after the name's #to_str (it may GC) */
        if (UNLIKELY(korb_const_index_owned(c->vm, sym, owner) == UINT32_MAX &&      /* the module's own constant, not an inherited one */
                     !korb_autoload_registered_p(c, owner, sym)))
            return korb_const_not_defined_err(c, slots, owner, sym);
        korb_const_set_deprecated(c, owner, sym);
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static void korb_visibility_class_name(CTX *c, korb_value *slots, korb_value cls, char *buf, size_t size) {
    if (!VAL2CLASS(cls)->is_singleton) {
        if (korb_class_display_name(c, slots, cls, buf, size)) return;   /* a user `def self.name` shows through (CRuby calls #name) */
        korb_class_desc_into(c, slots[0], buf, size);                    /* #name may have moved it */
        return;
    }
    /* NameError falls back to #inspect when #name is nil. */
    if (korb_class_display_name(c, slots, cls, buf, size)) return;
    const RESULT r = korb_send(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0);
    if (r.state == KORB_NORMAL && KORB_STRING_P(r.value)) {
        const KorbString *const str = VAL2STR(r.value);
        snprintf(buf, size, "%.*s", (int)str->len, korb_str_ptr(str));
    } else {
        korb_desc_inspect(c, slots[0], buf, size);
    }
}
/* private/protected/public: with no args set the class body's default visibility;
 * with args set those named methods' visibility.  vis: 1 priv / 2 prot / 0 pub. */
/* One name (Symbol/String) → set its visibility on self; NameError if undefined. */
static RESULT korb_set_visibility1(CTX *c, korb_value *slots, korb_value selfv, KorbClass *k, korb_value arg, uint8_t vis) {
    slots[0] = selfv; slots[1] = arg;                   /* the frozen check may warn (Ruby) */
    KORB_CHECK_FROZEN(c, slots + 2, slots[0]);
    selfv = slots[0]; arg = slots[1];
    uint32_t mid;
    if (SYMBOL_P(arg)) mid = SYM2ID(arg);
    else if (KORB_STRING_P(arg)) { const KorbString *s = VAL2STR(arg); mid = korb_intern_enc(c->vm, korb_str_ptr(s), s->len, KORB_STR_ENC(arg)); }
    else {                                              /* rb_check_id: #to_str (respond_to?(:to_str, true) first); cold */
        const RESULT mr = korb_arg_to_mid(c, slots + 2, arg, &mid);
        if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
        selfv = slots[0]; k = VAL2CLASS(selfv);          /* the conversion ran Ruby: re-read the (moved) class */
    }
    bool undefd = false;
    if (UNLIKELY(c->vm->boot_done) && (selfv == korb_builtin_class_obj(c->vm, KORB_C_INTEGER) || selfv == korb_builtin_class_obj(c->vm, KORB_C_FLOAT) ||
                                       selfv == korb_builtin_class_obj(c->vm, KORB_C_RATIONAL)))
        korb_check_basic_op_redef(c, selfv, mid);   /* a visibility change makes a new method entry: `private :+` takes the operator off the fast path (CRuby) */
    for (uint32_t j = 0; j < k->method_cnt; j++)
        if (k->methods[j]->mid == mid) {
            if (UNLIKELY(k->methods[j]->kind == KORB_METHOD_UNDEF && !k->methods[j]->zsuper_gone && !k->is_module)) { undefd = true; break; }   /* `undef_method :m; public :m`: NameError */
            k->methods[j]->visibility = vis;
            if (UNLIKELY(mid == korb_intern_lit(c->vm, "!", 1))) korb_check_basic_op_redef(c, selfv, mid);
            return RESULT_OK(KORB_NIL);
        }
    /* inherited/included method: CRuby adds a visibility-override entry on this
     * class — copy the ancestor definition into a local slot with the new
     * visibility, keeping the original owner so `super` still resolves above it. */
    korb_value adef = KORB_NIL;
    const struct korb_method *src = undefd ? NULL : korb_class_find_method(selfv, mid, &adef);
    if (src == NULL && !undefd && UNLIKELY(c->vm->refinements_active)) {   /* `refine C do public :m end`: m from C's ancestry (CRuby's zsuper entry) */
        const korb_value tgt = korb_refinement_target(c->vm, selfv);
        if (KORB_CLASS_P(tgt)) src = korb_class_find_method(tgt, mid, &adef);
    }
    if (src == NULL && !undefd) {
        /* a Kernel-level method (they all live on Kernel after boot), an Object
         * instance method, or a top-level def in the global function table:
         * `public :puts` inside a fresh Module has to copy from one of those,
         * since a Module has no ancestors of its own. */
        static const char *const fallbacks[] = { "Kernel", "Object" };
        for (size_t i = 0; i < sizeof fallbacks / sizeof fallbacks[0] && src == NULL; i++) {
            const korb_value m = korb_const_get(c->vm, korb_intern(c->vm, fallbacks[i], (uint32_t)strlen(fallbacks[i])));
            if (KORB_CLASS_P(m)) src = korb_class_find_method(m, mid, &adef);
        }
    }
    if (src == NULL) {
        /* send/__send__/public_send/new/allocate are dispatch special-cases with
         * no table entry, and a singleton class inherits Class's own specials
         * (`class << self; private :new; end`) — no-op those.  Everything else
         * really is undefined here (CRuby: NameError). */
        const char *const nm = korb_sym_name(c->vm, mid);
        if (!strcmp(nm, "send") || !strcmp(nm, "__send__") || !strcmp(nm, "public_send")) return RESULT_OK(KORB_NIL);
        if (k->is_singleton && (!strcmp(nm, "new") || !strcmp(nm, "allocate"))) return RESULT_OK(KORB_NIL);
        const char *const kind = k->is_module ? "module" : "class";
        char cnm[1024]; korb_visibility_class_name(c, slots + 2, selfv, cnm, sizeof cnm);   /* 1024: a deeply nested name is not cut */
        RESULT ne = korb_raise(c, slots, KORB_E_NAME, 0, "undefined method '%s' for %s '%s'",
                               korb_sym_msg_name(c->vm, mid), kind, cnm);
        if (LIKELY(KORB_EXC_P(ne.value))) {                    /* NameError#name */
            slots[0] = ne.value;
            korb_exc_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), ID2SYM(mid));
            ne.value = slots[0];
        }
        return ne;
    }
    if (src->visibility == vis) return RESULT_OK(KORB_NIL);     /* same visibility → CRuby does not clone */
    struct korb_method *dst = korb_class_method_slot(c->vm, k, mid);   /* libc alloc, no GC */
    const struct korb_method tmp = *src;                        /* snapshot (slot array may have grown) */
    *dst = tmp; dst->mid = mid; dst->visibility = vis;          /* keep tmp.owner for super */
    if (UNLIKELY(mid == korb_intern_lit(c->vm, "!", 1))) korb_check_basic_op_redef(c, selfv, mid);   /* `private :!`: node_opt_not must send it now */
    dst->vis_clone = 1; dst->pinned = 0; c->vm->vis_clone_cnt++;
    slots[0] = selfv;                                           /* the hook is Ruby code: root the class */
    {   /* korb_vis_clones_resync's list */
        bool listed = false;
        if (KORB_ARRAY_P(c->vm->vis_clone_holders))
            for (uint32_t i = 0; i < VAL2ARY(c->vm->vis_clone_holders)->len && !listed; i++)
                listed = korb_ary_ptr(VAL2ARY(c->vm->vis_clone_holders))[i] == slots[0];
        if (!listed) {
            if (!KORB_ARRAY_P(c->vm->vis_clone_holders)) c->vm->vis_clone_holders = UNWRAP(korb_ary_new(c, slots + 1, 4));
            slots[1] = c->vm->vis_clone_holders;
            CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]));
        }
    }
    return korb_fire_method_added(c, slots + 1, slots[0], mid); /* cloning an ancestor method IS a definition */
}
static RESULT korb_set_class_visibility(CTX *c, korb_value *slots, korb_ref self, korb_slice a, uint8_t vis);   /* fwd */
/* `class << K; private :new; end`: new / allocate have no table entry on K's
 * singleton, so mark them the way private_class_method does.  *done = handled. */
static RESULT korb_set_visibility_alloc(CTX *c, korb_value *slots, const korb_value target, const korb_value arg, const uint8_t vis, bool *done)
{
    *done = false;
    if (!SYMBOL_P(arg) || !VAL2CLASS(target)->is_singleton) return RESULT_OK(KORB_NIL);
    const uint32_t mid = SYM2ID(arg);
    if (mid != c->vm->mid_new && mid != korb_intern_lit(c->vm, "allocate", 8)) return RESULT_OK(KORB_NIL);
    if (korb_class_find_method(target, mid, NULL) != NULL) return RESULT_OK(KORB_NIL);
    const korb_value at = korb_singleton_attached_vm(c->vm, target);
    if (!KORB_CLASS_P(at) || VAL2CLASS(at)->is_module) return RESULT_OK(KORB_NIL);
    slots[0] = at; slots[1] = arg;
    *done = true;
    return korb_set_class_visibility(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1), vis);
}
/* `public p` / `module_function p`: a lone non-Array object with #to_ary names the list (rb_check_array_type: respond_to?(:to_ary, true) first).
 * *out = the Array or KORB_NIL; cold (only for an object that is not a String / Symbol / Array). */
static RESULT korb_vis_lone_ary(CTX *c, korb_value *slots, const korb_value v, korb_value *out) {
    *out = KORB_NIL;
    if (!KORB_OBJECT_P(v) || KORB_ARRAY_P(v) || KORB_STRING_P(v)) return RESULT_OK(KORB_NIL);
    slots[0] = slots[1] = v;
    const RESULT r = korb_check_funcall(c, slots + 1, &slots[1], korb_intern_lit(c->vm, "to_ary", 6));
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (r.value == KORB_TRUE && KORB_ARRAY_P(slots[1])) *out = slots[1];
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_set_visibility(CTX *c, korb_value *slots, korb_ref self, korb_slice a, uint8_t vis) {
    const korb_value selfv = KORB_REF_GET(self);
    const uint32_t argc = KORB_SLICE_LEN(a);
    /* main.private inside load(file, true) acts on the wrapper module (CRuby warns that it does) */
    const bool wrapped = !KORB_CLASS_P(selfv) && KORB_OBJECT_P(selfv) && KORB_OBJ_MAIN_P(selfv) &&
                         KORB_CLASS_P(c->eval_cref);
    if (UNLIKELY(wrapped) && korb_const_get(c->vm, korb_intern_lit(c->vm, "$VERBOSE", 8)) == KORB_TRUE) {
        static const char *const vn[] = { "public", "private", "protected" };
        CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "main.%s in the wrapped load is effective only in wrapper module", vn[vis < 3 ? vis : 1]));
    }
    if (argc == 0) {                                  /* bare `private` → set the body's default */
        uintptr_t setter = 0;
        {   const korb_value *const fb = korb_link_base(c, a.p + KORB_FLINK_OFF);   /* called from a method's body */
            if (fb != NULL) setter = (uintptr_t)korb_id_get(fb);
            if (fb != NULL && (korb_id_get(fb) & 7u) == KORB_FID_METHOD) {
                static const char *const vn[] = { "public", "private", "protected" };
                CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "calling %s without arguments inside a method may not have the intended effect", vn[vis < 3 ? vis : 1]));
            } }
        korb_value sv = KORB_REF_GET(self);            /* re-read: the warning ran Ruby (Warning.warn) and may have moved it */
        {   /* the calling method's own cref takes it, not self's class (vm_cref_set_visibility) */
            const korb_value *const fb = korb_link_base(c, a.p + KORB_FLINK_OFF);
            if (fb != NULL && (korb_id_get(fb) & 7u) == KORB_FID_METHOD) {
                const korb_value cr = korb_method_cref_target(c, korb_id_get(fb));
                if (KORB_CLASS_P(cr)) sv = cr;
            } }
        if (KORB_CLASS_P(sv)) { VAL2CLASS(sv)->cur_visibility = vis; VAL2CLASS(sv)->cur_vis_frame = setter; }
        else if (wrapped) VAL2CLASS(c->eval_cref)->cur_visibility = vis;
        else c->vm->main_public = (vis == 0);
        return RESULT_OK(KORB_NIL);
    }
    /* `private [:a, :b]` treats a lone Array argument as the list of names. */
    bool array_arg = (argc == 1 && KORB_ARRAY_P(KORB_SLICE_GET(a, 0)));
    korb_value lone_ary = KORB_NIL;                    /* no allocation between the conversion and `slots[1] = ...` below */
    if (UNLIKELY(argc == 1 && !array_arg && KORB_OBJECT_P(KORB_SLICE_GET(a, 0)))) {
        CHECK(korb_vis_lone_ary(c, slots + 2, KORB_SLICE_GET(a, 0), &lone_ary));
        if (lone_ary != KORB_NIL) array_arg = true;
    }
    /* top-level `private :m` runs with self == main (not a class); CRuby defines
     * main#private to act on Object, so aim there when self is not a class. */
    const korb_value selfv2 = KORB_REF_GET(self);       /* the wrapped-load warning above may have moved it */
    const korb_value target = KORB_CLASS_P(selfv2) ? selfv2 : wrapped ? c->eval_cref : korb_builtin_class_obj(c->vm, KORB_C_OBJECT);
    if (KORB_CLASS_P(target)) {
        /* the class and the name array are rooted and re-read each step: a clone, its method_added hook
         * or a NameError allocates */
        slots[0] = target;
        slots[1] = array_arg ? (lone_ary != KORB_NIL ? lone_ary : KORB_SLICE_GET(a, 0)) : KORB_NIL;
        const uint32_t cnt = array_arg ? VAL2ARY(slots[1])->len : argc;
        for (uint32_t i = 0; i < cnt; i++) {
            if (array_arg && i >= VAL2ARY(slots[1])->len) break;
            const korb_value nm = array_arg ? korb_ary_ptr(VAL2ARY(slots[1]))[i] : KORB_SLICE_GET(a, i);
            bool done;
            CHECK(korb_set_visibility_alloc(c, slots + 2, slots[0], nm, vis, &done));
            if (!done) {
                const korb_value nm2 = array_arg ? korb_ary_ptr(VAL2ARY(slots[1]))[i] : KORB_SLICE_GET(a, i);
                CHECK(korb_set_visibility1(c, slots + 2, slots[0], VAL2CLASS(slots[0]), nm2, vis));
            }
        }
        korb_caches_flush(c->vm);
    }
    /* Return value (Ruby 3.0+): the Array arg / lone arg verbatim, else an Array of the args. */
    if (array_arg || argc == 1) return RESULT_OK(KORB_SLICE_GET(a, 0));
    slots[0] = UNWRAP(korb_ary_new(c, slots, argc));
    for (uint32_t i = 0; i < argc; i++) CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_GET(a, i)));
    return RESULT_OK(slots[0]);
}
static RESULT korb_m_private(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_set_visibility(c, slots, self, a, 1); }
static RESULT korb_m_protected(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_set_visibility(c, slots, self, a, 2); }
static RESULT korb_m_public(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { return korb_set_visibility(c, slots, self, a, 0); }
/* Module#module_function([name...]).  No args: switch the body's default so
 * subsequent defs become module functions (visibility mode 3, honoured by the
 * def path).  With names: for each, copy the instance method to the module's
 * singleton (public, so Mod.name works) and make the instance method private —
 * an independent copy, not a redirect.  Returns the name (1 arg) / names array. */
static RESULT korb_m_module_function(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value mod = KORB_REF_GET(self);
    if (UNLIKELY(!KORB_CLASS_P(mod) || !VAL2CLASS(mod)->is_module))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "module_function must be called for modules");
    const uint32_t argc = KORB_SLICE_LEN(a);
    if (argc == 0) {
        uintptr_t setter = 0;
        {   const korb_value *const fb = korb_link_base(c, a.p + KORB_FLINK_OFF);   /* called from a method's body */
            if (fb != NULL) setter = (uintptr_t)korb_id_get(fb);
            if (fb != NULL && (korb_id_get(fb) & 7u) == KORB_FID_METHOD)
                CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "calling module_function without arguments inside a method may not have the intended effect")); }
        slots[0] = KORB_REF_GET(self);
        (void)UNWRAP(korb_obj_singleton(c, slots + 1, slots[0]));   /* create the singleton now so the (slots-less) def path can copy into it without allocating */
        VAL2CLASS(slots[0])->cur_visibility = 3;
        VAL2CLASS(slots[0])->cur_vis_frame = setter;
        return RESULT_OK(KORB_NIL);
    }
    slots[0] = mod;                                            /* root module across singleton alloc */
    slots[1] = UNWRAP(korb_obj_singleton(c, slots + 2, slots[0]));   /* module's singleton (rooted) */
    slots[2] = KORB_NIL;                                       /* a lone object's #to_ary list (rb_check_array_type), else the arguments themselves */
    uint32_t cnt = argc;
    if (UNLIKELY(argc == 1 && KORB_OBJECT_P(KORB_SLICE_GET(a, 0)))) {
        korb_value conv;
        CHECK(korb_vis_lone_ary(c, slots + 3, KORB_SLICE_GET(a, 0), &conv));
        if (conv != KORB_NIL) { slots[2] = conv; cnt = VAL2ARY(conv)->len; }
    }
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t mid = 0;
        { RESULT mr = korb_arg_to_mid(c, slots + 3, slots[2] != KORB_NIL ? korb_ary_ptr(VAL2ARY(slots[2]))[i] : KORB_SLICE_GET(a, i), &mid); if (UNLIKELY(mr.state != KORB_NORMAL)) return mr; }   /* #to_str coercion; slots[0]/[1] preserved */
        korb_value mdef = KORB_NIL;
        const struct korb_method *src = korb_class_find_method(slots[0], mid, &mdef);
        if (src == NULL)                                      /* CRuby then looks in Object (rb_mod_modfunc) */
            src = korb_class_find_method(korb_builtin_class_obj(c->vm, KORB_C_OBJECT), mid, &mdef);
        if (UNLIKELY(src == NULL)) {
            char cnm[256]; korb_class_desc_into(c, slots[0], cnm, sizeof cnm);   /* "#<Module:0x…>" when anonymous */
            return korb_raise(c, slots, KORB_E_NAME, 0, "undefined method '%s' for module '%s'", korb_sym_msg_name(c->vm, mid), cnm);
        }
        const struct korb_method tmp = *src;                  /* snapshot before any slot-array grow */
        struct korb_method *sm = korb_class_method_slot(c->vm, VAL2CLASS(slots[1]), mid);   /* singleton = public copy */
        *sm = tmp; sm->mid = mid; sm->owner = slots[1]; sm->visibility = 0;
        struct korb_method *im = korb_class_method_slot(c->vm, VAL2CLASS(slots[0]), mid);   /* module instance method = private copy */
        *im = tmp; im->mid = mid; im->owner = slots[0]; im->visibility = 1;
        korb_caches_flush(c->vm);                               /* the hook below is Ruby code */
        CHECK(korb_fire_method_added(c, slots + 3, slots[1], mid));   /* the singleton copy fires #singleton_method_added */
    }
    korb_caches_flush(c->vm);
    if (argc == 1) return RESULT_OK(KORB_SLICE_GET(a, 0));
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, argc));
    for (uint32_t i = 0; i < argc; i++)
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), KORB_SLICE_GET(a, i)));
    return RESULT_OK(slots[2]);
}
/* private_class_method / public_class_method :sym... — set the visibility of the
 * named singleton (class) methods, which live on self's singleton class. */
static RESULT korb_set_class_visibility(CTX *c, korb_value *slots, korb_ref self, korb_slice a, uint8_t vis) {
    const korb_value selfv = KORB_REF_GET(self);
    if (!KORB_CLASS_P(selfv)) return RESULT_OK(selfv);            /* CRuby returns self */
    const bool frozen = (((const AroObjectHeader *)(uintptr_t)selfv)->flags & KORB_FL_FROZEN) != 0;
    slots[0] = UNWRAP(korb_obj_singleton(c, slots + 1, selfv));   /* self's OWN singleton (created if absent → copy-down never touches a parent's) */
    if (!KORB_CLASS_P(slots[0])) return RESULT_OK(KORB_REF_GET(self));
    if (UNLIKELY(frozen) && KORB_SLICE_LEN(a) > 0) return korb_raise_frozen_at(c, slots + 1, slots[0], 0);   /* its singleton is frozen with it */
    /* a lone Array argument is the list of names (like private/public) */
    const bool array_arg = KORB_SLICE_LEN(a) == 1 && KORB_ARRAY_P(KORB_SLICE_GET(a, 0));
    slots[1] = array_arg ? KORB_SLICE_GET(a, 0) : KORB_NIL;      /* root the name array across the loop's allocs */
    const uint32_t argc = array_arg ? VAL2ARY(slots[1])->len : KORB_SLICE_LEN(a);
    for (uint32_t i = 0; i < argc; i++) {
        const korb_value arg = array_arg ? korb_ary_ptr(VAL2ARY(slots[1]))[i] : KORB_SLICE_GET(a, i);
        uint32_t mid;
        if (SYMBOL_P(arg)) mid = SYM2ID(arg);
        else if (KORB_STRING_P(arg)) { const KorbString *s = VAL2STR(arg); mid = korb_intern_enc(c->vm, korb_str_ptr(s), s->len, KORB_STR_ENC(arg)); }
        else return korb_raise_not_sym(c, slots + 2, arg);
        KorbClass *const k = VAL2CLASS(slots[0]);          /* re-read (a slot-array grow below may move nothing, but be safe) */
        bool set = false;
        for (uint32_t j = 0; j < k->method_cnt; j++)
            if (k->methods[j]->mid == mid) { k->methods[j]->visibility = vis; set = true; break; }
        if (set) continue;
        /* inherited class method (defined on a superclass' singleton) → copy it
         * down onto self's singleton with the requested visibility (CRuby). */
        const struct korb_method *src = korb_class_find_method(slots[0], mid, NULL);
        if (src != NULL) {
            const struct korb_method tmp = *src;           /* snapshot: the slot-array grow may dangle src */
            struct korb_method *dst = korb_class_method_slot(c->vm, VAL2CLASS(slots[0]), mid);
            *dst = tmp; dst->mid = mid; dst->visibility = vis;
            /* `super` from the copy must resume AFTER the module that really
             * defined it — otherwise it finds the same body again and spins
             * (concurrent-ruby: `private_class_method :new` under a singleton
             * that mixes in SafeInitialization#new, which calls super). */
            if (dst->super_owner == KORB_NIL) dst->super_owner = tmp.owner;
            dst->owner = slots[0];
            continue;
        }
        /* .new / .allocate are dispatch special cases with no table entry, so
         * there is nothing to mark — install the equivalent entry (allocate +
         * #initialize, the same body an `alias` of new gets) and mark THAT, so
         * `private_class_method :new` both enforces and shows up in
         * respond_to? / singleton_methods (Singleton's pattern). */
        { const char *const nm = korb_sym_name(c->vm, mid);
          if (nm && strcmp(nm, "new") == 0) {
              struct korb_method *const dst = korb_class_method_slot(c->vm, VAL2CLASS(slots[0]), mid);
              memset(dst, 0, sizeof *dst);
              dst->mid = mid; dst->orig_mid = mid;
              dst->kind = KORB_METHOD_CFUNC; dst->params_cnt = -1;
              dst->rest_slot = -1; dst->uses_block = 1;
              dst->owner = slots[0]; dst->dm_proc = KORB_NIL;
              dst->rbfn = korb_m_class_new_alias;
              dst->visibility = vis;
              continue;
          }
          if (nm && strcmp(nm, "allocate") == 0) continue; }   /* no equivalent body to install */
        char cnm[1024]; korb_visibility_class_name(c, slots + 2, slots[0], cnm, sizeof cnm);
        return korb_raise(c, slots + 2, KORB_E_NAME, 0, "undefined method '%s' for class '%s'",   /* not a class method → NameError */
                          korb_sym_msg_name(c->vm, mid), cnm);
    }
    korb_caches_flush(c->vm);                                /* invalidate call caches */
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_private_class_method(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_set_class_visibility(c, slots, self, a, 1); }
static RESULT korb_m_public_class_method(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_set_class_visibility(c, slots, self, a, 0); }
/* Kernel#throw(tag[, value]) — unwind (past rescue) to the matching catch.  With
 * no enclosing catch for the tag, raises a (rescuable) UncaughtThrowError. */
/* whose catch stack: a non-root Fiber has its own (CRuby: per-ec tag chain), else the green thread */
static inline const void *korb_catch_owner_now(const CTX *const c) {
    const struct KorbFiberRep *const f = c->vm->running_fiber;
    return (f != NULL && f != c->vm->root_fiber) ? (const void *)f : (const void *)c->vm->cur_thread;
}
static RESULT korb_m_throw(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", (unsigned)KORB_SLICE_LEN(a));
    const korb_value tag = KORB_SLICE_GET(a, 0);
    bool active = false;
    const void *const me = korb_catch_owner_now(c);
    for (uint32_t i = c->catch_n; i-- > 0; ) if (c->catch_tags[i] == tag && c->catch_owner[i] == me) { active = true; break; }
    const korb_value val = (KORB_SLICE_LEN(a) >= 2) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    if (!active) {
        slots[0] = tag; slots[1] = val;
        char tb[200]; char *ib = NULL; size_t il = 0;     /* "uncaught throw :tag" — the tag inspected (CRuby) */
        FILE *const ms = open_memstream(&ib, &il);
        if (ms) { korb_fprint_inspect(c, ms, tag); fclose(ms); }
        snprintf(tb, sizeof tb, "%s", ib ? ib : korb_type_name(KORB_SLICE_GET(a, 0)));   /* the #inspect ran Ruby */
        free(ib);
        RESULT r = korb_raise(c, slots + 2, KORB_E_UNCAUGHT_THROW, 0, "uncaught throw %s", tb);
        if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) {   /* #tag / #value (prelude readers) */
            slots[2] = r.value;
            CHECK(korb_ivar_set(c, slots + 3, KORB_REF_AT(&slots[2]), ID2SYM(korb_intern_lit(c->vm, "@tag", 4)), slots[0]));
            CHECK(korb_ivar_set(c, slots + 3, KORB_REF_AT(&slots[2]), ID2SYM(korb_intern_lit(c->vm, "@value", 6)), slots[1]));
            r.value = slots[2];
        }
        return r;
    }
    c->throw_tag = tag;
    return (RESULT){ val, KORB_THROW };
}
/* Kernel#catch([tag]) { |tag| ... } — a throw with the matching (identity) tag
 * returns its value here.  With no tag a fresh Object is used as the tag. */
static RESULT korb_m_catch(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(block == NULL))
        return korb_raise(c, slots, KORB_E_LOCALJUMP, 0, "no block given");
    if (KORB_SLICE_LEN(a) >= 1) { slots[0] = KORB_SLICE_GET(a, 0); korb_kwargs_unmark(slots[0]); }   /* the tag: yielded */
    else slots[0] = UNWRAP(korb_obj_new(c, slots, korb_builtin_class_obj(c->vm, KORB_C_OBJECT)));
    if (UNLIKELY(c->catch_n == c->catch_cap)) {        /* push our tag (active-catch stack) */
        const uint32_t nc = c->catch_cap ? c->catch_cap * 2 : 8;
        c->catch_tags = realloc(c->catch_tags, sizeof(korb_value) * nc);
        c->catch_owner = realloc(c->catch_owner, sizeof(void *) * nc);
        if (!c->catch_tags || !c->catch_owner) { fprintf(stderr, "koruby: oom (catch)\n"); abort(); }
        c->catch_cap = nc;
    }
    const void *const me = korb_catch_owner_now(c);
    c->catch_owner[c->catch_n] = me;
    c->catch_tags[c->catch_n++] = slots[0];
    RESULT r = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
    for (uint32_t i = c->catch_n; i-- > 0; )           /* pop OUR newest entry: another green thread may have pushed above it */
        if (c->catch_owner[i] == me) {
            memmove(&c->catch_tags[i], &c->catch_tags[i + 1], sizeof(korb_value) * (c->catch_n - i - 1));
            memmove(&c->catch_owner[i], &c->catch_owner[i + 1], sizeof(void *) * (c->catch_n - i - 1));
            c->catch_n--;
            break;
        }
    if (r.state == KORB_THROW && c->throw_tag == slots[0]) {   /* our tag → caught (value in r.value) */
        c->throw_tag = KORB_NIL;
        r.state = KORB_NORMAL;
    }
    return r;
}
/* runtime attr_reader/writer/accessor (the dynamic `attr_reader id` form that
 * the parser can't desugar at parse time; self is the class). */
/* Define reader/writer accessors for a[0..n). Names may be Symbol/String, or a
 * #to_str-coercible object (TypeError otherwise). cls is kept rooted in slots[0]. */
/* An identifier after the sigil(s): a letter, `_` or non-ASCII, then those or digits (CRuby's rb_is_*_name) */
void korb_name_error_where(CTX *c, korb_value *slots, korb_value *excp, uint32_t name, korb_value recv);   /* fwd (below) */
static RESULT korb_m_class_attr_n(CTX *c, korb_value *slots, korb_ref self, korb_slice a, uint32_t n, int reader, int writer) {
    struct korb_vm *const vm = c->vm;
    slots[0] = KORB_REF_GET(self);                          /* cls (rooted) */
    if (UNLIKELY(!KORB_CLASS_P(slots[0]))) return korb_raise(c, slots, KORB_E_TYPE, 0, "attr on a non-class");
    { RESULT fr = korb_check_def_frozen(c, slots, slots[0]); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr; }   /* attr_* on a frozen class → FrozenError */
    /* the calling scope's default visibility, as define_method (ai4r's parameters_info) */
    const uint8_t scope_vis = korb_define_method_scope_vis(c, a.p - 3, VAL2CLASS(slots[0])->cur_visibility);
    uint32_t def_fs = 0, def_ln = 0;                       /* #source_location: the attr_* call (read before any Ruby runs) */
    if (!korb_caller_pos(c, a.p + KORB_FLINK_OFF, &def_fs, &def_ln)) def_fs = 0;
    #define KORB_ATTR_DEF(id, w) do { const uint8_t sv_ = VAL2CLASS(slots[0])->cur_visibility; \
        struct korb_redef_msg rm_; korb_warn_method_redef_caller(c, &rm_, slots[0], (id), a.p + KORB_FLINK_OFF, 0); \
        VAL2CLASS(slots[0])->cur_visibility = scope_vis; struct korb_method *const dm_ = korb_class_def_attr(c, slots[0], (id), ivar, (w)); \
        VAL2CLASS(slots[0])->cur_visibility = sv_; \
        if (def_fs != 0) { dm_->def_file = korb_sym_name(vm, def_fs); dm_->def_line = def_ln; } \
        CHECK(korb_redef_send(c, slots + 2, &rm_)); } while (0)
    slots[1] = UNWRAP(korb_ary_new(c, slots + 2, n * 2));    /* defined method names → return value */
    korb_ref res = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; i < n; i++) {
        korb_value sym = KORB_SLICE_GET(a, i);
        if (!SYMBOL_P(sym) && !KORB_STRING_P(sym)) {          /* coerce name via #to_str */
            const uint32_t to_str = korb_intern_lit(vm, "to_str", 6);
            korb_value nv = sym;
            if (KORB_OBJECT_P(nv) && korb_responds_to_coerce_p(c, slots + 2, &nv, to_str)) {
                slots[2] = nv;
                RESULT sr = korb_send_impl(c, slots + 3, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 3, (slots + 3)[-1], sr.value, "String", "to_str");
                if (!KORB_STRING_P(sr.value)) return korb_raise_not_sym(c, slots, KORB_SLICE_GET(a, i));
                sym = sr.value;
            } else return korb_raise_not_sym(c, slots, KORB_SLICE_GET(a, i));   /* the probe dispatched: re-read */
        }
        if (KORB_STRING_P(sym) && UNLIKELY(!korb_str_enc_valid(vm, VAL2STR(sym), KORB_STR_ENC(sym)))) return korb_raise_sym_enc(c, slots, sym);   /* a broken name (CRuby) */
        if (KORB_STRING_P(sym)) sym = ID2SYM(korb_intern_enc(vm, korb_str_ptr(VAL2STR(sym)), VAL2STR(sym)->len, KORB_STR_ENC(sym)));
        const char *nm = korb_sym_name(vm, SYM2ID(sym));
        if (UNLIKELY(!korb_ident_name_p(vm, (const unsigned char *)nm, vm->sym_lens[SYM2ID(sym)], vm->sym_encs[SYM2ID(sym)]))) {   /* a local or constant name (CRuby) */
            RESULT er = korb_raise(c, slots + 2, KORB_E_NAME, 0, "invalid attribute name '%s'", korb_sym_msg_name(vm, SYM2ID(sym)));
            if (er.state == KORB_RAISE && KORB_EXC_P(er.value)) {   /* #name is the offending name, #receiver the module */
                slots[2] = er.value;
                korb_name_error_where(c, slots + 3, &slots[2], SYM2ID(sym), slots[0]);
                er.value = slots[2];
            }
            return er;
        }
        const uint32_t nenc = vm->sym_encs[SYM2ID(sym)];   /* "@r\xE9sum\xE9" in ISO-8859-1 is the name's ivar, not a UTF-8 one */
        char buf[256]; snprintf(buf, sizeof buf, "@%s", nm); uint32_t ivar = korb_intern_enc(vm, buf, strlen(buf), nenc);
        if (reader) { const uint32_t rid = (uint32_t)SYM2ID(sym); korb_warn_serious_redef_link(c, slots + 2, slots[0], rid, a.p + KORB_FLINK_OFF); KORB_ATTR_DEF(rid, 0); CHECK(korb_ary_push_val(c, slots + 2, res, ID2SYM(rid))); CHECK(korb_fire_method_added(c, slots + 2, slots[0], rid)); }
        if (writer) { snprintf(buf, sizeof buf, "%s=", nm); const uint32_t wid = korb_intern_enc(vm, buf, strlen(buf), nenc); KORB_ATTR_DEF(wid, 1); CHECK(korb_ary_push_val(c, slots + 2, res, ID2SYM(wid))); CHECK(korb_fire_method_added(c, slots + 2, slots[0], wid)); }
    }
    #undef KORB_ATTR_DEF
    return RESULT_OK(KORB_REF_GET(res));
}
static RESULT korb_m_class_attr(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int reader, int writer) {
    return korb_m_class_attr_n(c, slots, self, a, KORB_SLICE_LEN(a), reader, writer);
}
static RESULT korb_m_class_attr_reader(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_m_class_attr(c, slots, self, a, 1, 0); }
static RESULT korb_m_class_attr_writer(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_m_class_attr(c, slots, self, a, 0, 1); }
static RESULT korb_m_class_attr_accessor(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_class_attr(c, slots, self, a, 1, 1); }
/* Module#attr — like attr_reader, but a trailing true/false makes it also (or not) a writer. */
static RESULT korb_m_class_attr1(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t n = KORB_SLICE_LEN(a);
    int writer = 0;
    if (n == 2) {                                             /* attr(name, true|false): only the 2-argument form (CRuby) */
        const korb_value last = KORB_SLICE_GET(a, n - 1);
        if (last == KORB_TRUE || last == KORB_FALSE) {
            writer = (last == KORB_TRUE) ? 1 : 0; n--;
            if (korb_const_get(c->vm, korb_intern_lit(c->vm, "$VERBOSE", 8)) == KORB_TRUE && korb_warn_deprecated_p(c->vm))   /* rb_category_warning */
                CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "optional boolean argument is obsoleted"));
        }
    }
    return korb_m_class_attr_n(c, slots, self, a, n, 1, writer);
}
/* Module#=== (`Klass === obj`): true iff obj.is_a?(Klass) — same test korb_case_eq uses. */
static RESULT korb_m_class_case_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;   /* self is a Class / Module: korb_case_eq's answer is is_a?, so ask it directly */
    KORB_CINL_MOD_CASE_EQ(KORB_CINL_FN)
}
/* Class#superclass — the immediate superclass (nil at the top). */
static RESULT korb_m_class_superclass(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value sup = VAL2CLASS(KORB_REF_GET(self))->superclass;
    if (UNLIKELY(sup == KORB_NIL) && KORB_REF_GET(self) != korb_const_get(c->vm, korb_intern_lit(c->vm, "BasicObject", 11)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "uninitialized class");   /* Class.allocate */
    return RESULT_OK(sup);
}
/* Class#allocate — a bare instance with no #initialize call. */
/* An Object-based user class's allocate is a generic object — none of the checks below
 * apply, and they re-ran for every ActiveRecord row (Struct/Data/Module lookups and
 * ancestry walks: ~1k cycles a row).  Answered once per class: none of it can change. */
/* A Struct.dup with no members of its own (a factory): neither it nor a bare subclass has an allocator; S1 = Struct.dup.new(:a) has */
static bool korb_struct_nomembers_p(const korb_value cls) {
    for (korb_value k = cls; KORB_CLASS_P(k); k = VAL2CLASS(k)->superclass) {
        if (VAL2CLASS(k)->members != KORB_NIL) return false;
        if (VAL2CLASS(k)->alloc_plain == 7) return true;
    }
    return false;
}
static bool korb_class_alloc_plain(CTX *c, korb_value cls) {
    KorbClass *const k = VAL2CLASS(cls);
    if (LIKELY(k->alloc_plain != 0)) return k->alloc_plain == 1;
    struct korb_vm *const vm = c->vm;
    const korb_value st = korb_const_get(vm, vm->name_struct), dt = korb_const_get(vm, korb_intern_lit(vm, "Data", 4));
    const korb_value encc = korb_const_get(vm, korb_intern_lit(vm, "Encoding", 8));   /* no allocator: Class#allocate raises below */
    bool noalloc = KORB_CLASS_P(encc) && korb_class_le(cls, encc);
    for (korb_value sk = k->superclass; !noalloc && KORB_CLASS_P(sk); sk = VAL2CLASS(sk)->superclass) noalloc = VAL2CLASS(sk)->alloc_plain == 6 || (VAL2CLASS(sk)->alloc_plain == 7 && korb_struct_nomembers_p(cls));   /* under a Method.dup (6) / a member-less Struct.dup (7) */
    const korb_value tmc = korb_const_get(vm, korb_intern_lit(vm, "Time", 4));
    bool is_time = KORB_CLASS_P(tmc) && korb_class_le(cls, tmc);   /* Time stays an ordinary object; only dup / clone tell (korb_obj_copy_impl) */
    for (korb_value sk = k->superclass; !is_time && KORB_CLASS_P(sk); sk = VAL2CLASS(sk)->superclass) is_time = VAL2CLASS(sk)->alloc_plain == 5;   /* under a Time.dup (korb_class_dup marks it) */
    const bool plain = !k->is_singleton && !k->is_module && korb_builtin_base_class(vm, cls) == KORB_C_OBJECT && !noalloc && !is_time &&
        korb_class_exc_etype(vm, cls) < 0 && !korb_class_le(cls, korb_const_get(vm, vm->name_module)) &&
        !(KORB_CLASS_P(st) && korb_class_le(cls, st)) && !(KORB_CLASS_P(dt) && korb_class_le(cls, dt));
    k->alloc_plain = plain ? 1 : noalloc ? 3 : (KORB_CLASS_P(st) && korb_class_le(cls, st)) ? 4 : is_time ? 5 : 2;   /* 4 = a Struct, 5 = a Time: 2 for everything else but korb_obj_copy_impl */
    return plain;
}
static RESULT korb_m_class_allocate(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (KORB_CLASS_P(KORB_REF_GET(self)) && korb_class_alloc_plain(c, KORB_REF_GET(self)))
        return korb_obj_new(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(KORB_CLASS_P(KORB_REF_GET(self)) && VAL2CLASS(KORB_REF_GET(self))->uninit))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "can't instantiate uninitialized class");
    if (UNLIKELY(KORB_REF_GET(self) == korb_builtin_class_obj(c->vm, KORB_C_CLASS)))   /* Ruby 4.1: no uninitialized classes */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "allocator undefined for Class");
    if (KORB_CLASS_P(KORB_REF_GET(self))) {             /* immediate classes have no allocator */
        if (UNLIKELY(VAL2CLASS(KORB_REF_GET(self))->is_singleton))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "can't create instance of singleton class");
        /* identity, not name: a user class nested in a namespace may well be
         * called "Float" without being ::Float */
        const korb_value cv = KORB_REF_GET(self);
        const uint32_t cn = VAL2CLASS(cv)->name_sym;
        #define KORB_IS_BC(e) (cv == korb_builtin_class_obj(c->vm, (e)))
        if (KORB_IS_BC(KORB_C_NIL) || KORB_IS_BC(KORB_C_TRUE) || KORB_IS_BC(KORB_C_FALSE) ||
            KORB_IS_BC(KORB_C_INTEGER) || KORB_IS_BC(KORB_C_FLOAT) || KORB_IS_BC(KORB_C_SYMBOL) ||
            KORB_IS_BC(KORB_C_PROC) ||                    /* Proc is built from a block, not allocate'd */
            KORB_IS_BC(KORB_C_THREAD))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "allocator undefined for %s", korb_sym_name(c->vm, cn));
        {   /* a subclass of an immediate-valued class, or Method / UnboundMethod, has no allocator either */
            static const enum korb_class imm[] = { KORB_C_NIL, KORB_C_TRUE, KORB_C_FALSE, KORB_C_INTEGER, KORB_C_FLOAT, KORB_C_SYMBOL, KORB_C_PROC, KORB_C_THREAD };
            bool noalloc = false;   /* not korb_class_no_new_p: Rational / Complex have no new but do allocate (bind_call) */
            const enum korb_class bb = korb_builtin_base_class(c->vm, cv);   /* also Symbol.dup (dup_base): the copy has no allocator either */
            for (size_t i = 0; i < sizeof imm / sizeof imm[0] && !noalloc; i++) noalloc = bb == imm[i] || korb_class_le(cv, korb_builtin_class_obj(c->vm, imm[i]));
            for (int i = 0; i < 3 && !noalloc; i++) {
                const korb_value mc = i == 2 ? korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8)) : i ? korb_const_get(c->vm, korb_intern_lit(c->vm, "UnboundMethod", 13)) : korb_const_get(c->vm, korb_intern_lit(c->vm, "Method", 6));
                noalloc = KORB_CLASS_P(mc) && korb_class_le(cv, mc);
            }
            for (korb_value sk = cv; !noalloc && KORB_CLASS_P(sk); sk = VAL2CLASS(sk)->superclass) noalloc = VAL2CLASS(sk)->alloc_plain == 6 || (VAL2CLASS(sk)->alloc_plain == 7 && korb_struct_nomembers_p(cv));   /* under a Method.dup (6) / a member-less Struct.dup (7) */
            if (noalloc) {
                char cnm[192];
                if (cn) korb_class_qname_into(c, cv, cnm, sizeof cnm); else korb_desc_inspect(c, cv, cnm, sizeof cnm);
                return korb_raise(c, slots, KORB_E_TYPE, 0, "allocator undefined for %s", cnm);
            }
        }
        if (KORB_IS_BC(KORB_C_MATCHDATA))   /* MatchData has no allocator (built only by a match) → NoMethodError */
            return korb_raise(c, slots, KORB_E_NOMETHOD, 0, "undefined method 'allocate' for class %s", korb_sym_name(c->vm, cn));
        {   /* Struct / Data themselves (and bare subclasses) have no members to lay out */
            const korb_value st = korb_const_get(c->vm, c->vm->name_struct), dt = korb_const_get(c->vm, korb_intern_lit(c->vm, "Data", 4));
            if ((KORB_CLASS_P(st) && korb_class_le(cv, st)) || (KORB_CLASS_P(dt) && korb_class_le(cv, dt))) {
                korb_value k = cv;
                while (KORB_CLASS_P(k) && !KORB_ARRAY_P(VAL2CLASS(k)->members)) k = VAL2CLASS(k)->superclass;
                if (!KORB_CLASS_P(k)) {
                    char cnm[192];
                    if (cn) korb_class_qname_into(c, cv, cnm, sizeof cnm); else korb_desc_inspect(c, cv, cnm, sizeof cnm);
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "allocator undefined for %s", cnm);
                }
            }
        }
        if (KORB_IS_BC(KORB_C_MUTEX))   return korb_mutex_s_new(c, slots);     /* 実 payload */
        if (KORB_IS_BC(KORB_C_CONDVAR)) return korb_condvar_s_new(c, slots);
        #undef KORB_IS_BC
    }
    /* Enumerator.allocate must produce a KorbEnumerator (not a generic object),
     * else enumerator methods VAL2ENUM-cast a too-small object → heap corruption.
     * A zeroed enumerator is mode 0 with a nil `values`; Enumerator#initialize
     * (given a block) turns it into a generator. */
    if (KORB_CLASS_P(KORB_REF_GET(self)) &&
        korb_class_le(KORB_REF_GET(self), korb_builtin_class_obj(c->vm, KORB_C_ENUMERATOR)) &&
        !korb_class_le(KORB_REF_GET(self), korb_builtin_class_obj(c->vm, KORB_C_ARITHSEQ))) {
        slots[0] = KORB_REF_GET(self);              /* Enumerator::Lazy and user subclasses (ArithmeticSequence has its own payload) */
        KorbEnumerator *const e = korb_alloc(c, slots + 1, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
        e->mode = 0;                                 /* uninitialized-but-safe: empty eager enumerator */
        slots[1] = (korb_value)e;
        if (slots[0] != korb_builtin_class_obj(c->vm, KORB_C_ENUMERATOR))
            korb_klass_override_set(c, slots[1], slots[0]);
        return RESULT_OK(slots[1]);
    }
    /* A subclass of Module (`Class.new(Module).new`) must be a real module
     * object: prepend/include and the ancestry walk all need KorbClass. */
    if (KORB_CLASS_P(KORB_REF_GET(self)) &&
        korb_class_le(KORB_REF_GET(self), korb_const_get(c->vm, korb_intern_lit(c->vm, "Module", 6))) &&
        !korb_class_le(KORB_REF_GET(self), korb_const_get(c->vm, korb_intern_lit(c->vm, "Class", 5)))) {
        slots[0] = KORB_REF_GET(self);                          /* root the class across the alloc */
        RESULT mr = korb_class_new(c, slots + 1, 0, KORB_NIL);
        if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
        slots[1] = mr.value;
        VAL2CLASS(slots[1])->is_module = 1;
        /* the override table keys on the object, so set it AFTER the module is
         * parked in a scanned slot (STRESS moves it otherwise) */
        if (slots[0] != korb_const_get(c->vm, korb_intern_lit(c->vm, "Module", 6)))
            korb_klass_override_set(c, slots[1], slots[0]);       /* report the subclass as #class */
        return RESULT_OK(slots[1]);
    }
    /* A subclass of a constructible builtin needs that builtin's payload, tagged
     * with the subclass — `SubHash.allocate` must answer a real Hash (Marshal and
     * other libraries build instances this way, bypassing #initialize). */
    if (KORB_CLASS_P(KORB_REF_GET(self))) {
        slots[0] = KORB_REF_GET(self);                  /* root the class across the alloc */
        const enum korb_class base = korb_builtin_base_class(c->vm, slots[0]);
        RESULT inst = RESULT_OK(KORB_NIL);
        switch (base) {
          case KORB_C_STRING: inst = korb_str_new(c, slots + 1, "", 0);   /* rb_str_alloc: BINARY until something sets it */
                              if (inst.state == KORB_NORMAL) KORB_STR_ENC_SET(inst.value, KORB_ENC_BINARY);
                              break;
          case KORB_C_ARRAY:  inst = korb_ary_new(c, slots + 1, 0); break;
          case KORB_C_HASH:   inst = korb_hash_new(c, slots + 1, 0); break;
          case KORB_C_SET:    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 0));   /* an empty KorbSet, not a bare object */
                              inst = korb_set_new(c, slots + 3, slots[2]); break;
          case KORB_C_REGEXP: slots[2] = UNWRAP(korb_str_new(c, slots + 2, "", 0));   /* every method refuses it until #initialize */
                              inst = korb_re_alloc(c, slots + 3, slots[2], KORB_RE_UNINIT);
                              if (inst.state == KORB_NORMAL)
                                  ((AroObjectHeader *)(uintptr_t)inst.value)->flags &= ~(uint32_t)KORB_FL_FROZEN;
                              break;
          case KORB_C_EXCEPTION: {                   /* Marshal / psych build exceptions this way */
            KorbException *const e = korb_alloc(c, slots + 1, sizeof(KorbException), KORB_OBJ_EXCEPTION);
            e->etype = (uint32_t)KORB_E_RUNTIME;     /* exc_class below is what #class / rescue read */
            inst = RESULT_OK((korb_value)e);
            break;
          }
          case KORB_C_FIBER: {                       /* CRuby: an uninitialized Fiber (rep NULL; every use raises FiberError) */
            KorbFiber *const nf = korb_alloc(c, slots + 1, sizeof(KorbFiber), KORB_OBJ_FIBER);
            nf->rep = NULL;
            inst = RESULT_OK((korb_value)nf);
            break;
          }
          case KORB_C_RANGE:  slots[1] = KORB_NIL;   /* nil..nil until #initialize; not frozen yet */
                              inst = korb_range_new(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_NIL, 0);
                              if (inst.state == KORB_NORMAL && inst.value != KORB_NIL)
                                  ((AroObjectHeader *)(uintptr_t)inst.value)->flags = (((AroObjectHeader *)(uintptr_t)inst.value)->flags & ~(uint32_t)KORB_FL_FROZEN) | KORB_FL_RANGE_UNINIT;
                              break;
          default: break;
        }
        if (inst.value != KORB_NIL) {
            if (UNLIKELY(inst.state != KORB_NORMAL)) return inst;
            slots[1] = inst.value;
            /* an exception names its class in its own field, not the side table */
            if (base == KORB_C_EXCEPTION) korb_exc_class_set(c, VAL2EXC(slots[1]), slots[0]);
            else if (slots[0] != korb_builtin_class_obj(c->vm, base))   /* the builtin itself: a plain instance */
                korb_klass_override_set(c, slots[1], slots[0]);
            return RESULT_OK(slots[1]);
        }
    }
    return korb_obj_new(c, slots, KORB_REF_GET(self));
}
/* The user-visible Class#allocate: a Module subclass has no allocator (CRuby NoMethodError); Class#new reaches korb_m_class_allocate directly. */
static RESULT korb_m_class_allocate_pub(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value cv = KORB_REF_GET(self);
    if (UNLIKELY(KORB_CLASS_P(cv) && !VAL2CLASS(cv)->is_singleton &&
                 korb_class_le(cv, korb_const_get(c->vm, korb_intern_lit(c->vm, "Module", 6))) &&
                 !korb_class_le(cv, korb_const_get(c->vm, korb_intern_lit(c->vm, "Class", 5))))) {
        char cnm[192];
        if (VAL2CLASS(cv)->name_sym) korb_class_qname_into(c, cv, cnm, sizeof cnm); else korb_desc_inspect(c, cv, cnm, sizeof cnm);
        return korb_raise(c, slots, KORB_E_NOMETHOD, 0, "undefined method 'allocate' for class %s", cnm);
    }
    return korb_m_class_allocate(c, slots, self, a);
}
/* Clearing a temporary name also unnames the modules named under it (m::N),
 * whose names were temporary through m (CRuby, [Bug #21094]). */
static void korb_unname_nested(struct korb_vm *const vm, const korb_value mod, const uint32_t depth)
{
    if (depth > 64) return;
    for (uint32_t i = 0; i < vm->const_cnt; i++) {
        const korb_value v = vm->const_vals[i];
        if (vm->const_owners[i] != mod || !KORB_CLASS_P(v) || v == mod) continue;
        KorbClass *const k = VAL2CLASS(v);
        if (k->enclosing != mod || k->name_sym != vm->const_names[i]) continue;
        k->name_sym = 0;
        korb_unname_nested(vm, v, depth + 1);
    }
}
/* set_temporary_name gives the nested modules a path again: ones reachable only through a constant of `mod`
 * that a set_temporary_name(nil) (or an anonymous namespace) left nameless ("fake_name::N" in CRuby) */
static void korb_rename_nested(CTX *c, const korb_value mod, const uint32_t depth)
{
    struct korb_vm *const vm = c->vm;
    if (depth > 64 || !VAL2CLASS(mod)->owns_consts) return;   /* a module that owns no constant has nothing to rename: skip the table scan */
    for (uint32_t i = 0; i < vm->const_cnt; i++) {
        const korb_value v = vm->const_vals[i];
        if (vm->const_owners[i] != mod || !KORB_CLASS_P(v) || v == mod) continue;
        KorbClass *const k = VAL2CLASS(v);
        if (k->name_sym != 0 || k->temp_name_sym != 0) continue;
        k->name_sym = vm->const_names[i];
        ARO_STORE(c, k, (korb_value *)(uintptr_t)&k->enclosing, mod);
        korb_rename_nested(c, v, depth + 1);
    }
}
/* Module#set_temporary_name(name|nil) — assign/clear a temporary name on an
 * (anonymous) module; the name may not be a constant path (contain "::"). */
static RESULT korb_m_module_set_temp_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value sv = KORB_REF_GET(self);
    if (!KORB_CLASS_P(sv)) return RESULT_OK(sv);
    if (UNLIKELY(korb_class_permanent_p(sv)))
        return korb_raise(c, slots, KORB_E_RUNTIME, 0, "can't change permanent name");
    korb_value nm = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_NIL;
    /* clear → fully anonymous: CRuby drops the constant-derived name too, so a
     * module that was only reachable through an anonymous namespace has no name */
    if (nm == KORB_NIL) { VAL2CLASS(sv)->temp_name_sym = 0; VAL2CLASS(sv)->name_sym = 0; korb_unname_nested(c->vm, sv, 0); KORB_NAMING_CHANGED(c->vm); return RESULT_OK(sv); }
    if (UNLIKELY(!KORB_STRING_P(nm))) {                /* StringValue: #to_str, else "no implicit conversion of X into String" */
        slots[0] = nm;
        const RESULT cr = korb_coerce_to_str(c, slots, &slots[0]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE) return korb_raise_no_conv(c, slots, slots[0], "String");
        nm = slots[0]; sv = KORB_REF_GET(self);        /* #to_str ran Ruby */
    }
    const KorbString *const s = VAL2STR(nm);
    if (UNLIKELY(s->len == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "empty class/module name");
    {   /* reject a valid constant path (each ::-segment is [A-Z][A-Za-z0-9_]*) to avoid confusion */
        const char *const d = korb_str_ptr(s); const uint32_t len = s->len; uint32_t i = 0; bool cpath = true;
        if (len >= 2 && d[0] == ':' && d[1] == ':') i = 2;          /* "::A" is a constant path too */
        for (;;) {
            if (i >= len || !(d[i] >= 'A' && d[i] <= 'Z')) { cpath = false; break; }
            i++;
            while (i < len && ((d[i]>='A'&&d[i]<='Z')||(d[i]>='a'&&d[i]<='z')||(d[i]>='0'&&d[i]<='9')||d[i]=='_')) i++;
            if (i == len) break;                                   /* ended on a valid segment */
            if (i + 1 < len && d[i] == ':' && d[i+1] == ':') { i += 2; continue; }
            cpath = false; break;
        }
        if (cpath) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "the temporary name must not be a constant path to avoid confusion");
    }
    VAL2CLASS(sv)->temp_name_sym = korb_intern(c->vm, korb_str_ptr(s), s->len);
    korb_rename_nested(c, sv, 0);
    KORB_NAMING_CHANGED(c->vm);
    return RESULT_OK(sv);
}
/* Module#name → the class/module name (a frozen String), nil if anonymous. */
static RESULT korb_m_class_name_build(CTX *c, korb_value *slots, korb_ref self);
static RESULT korb_m_class_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    {   /* the same frozen String until some module's naming changes (each call built the path through a stdio stream) */
        const KorbClass *const k = VAL2CLASS(KORB_REF_GET(self));
        if (k->name_fstr && k->name_epoch == c->vm->naming_epoch + 1) return RESULT_OK(k->name_fstr);
    }
    const RESULT nr = korb_m_class_name_build(c, slots, self);
    if (LIKELY(nr.state == KORB_NORMAL) && KORB_STRING_P(nr.value) && (((const AroObjectHeader *)(uintptr_t)nr.value)->flags & KORB_FL_FROZEN)) {
        KorbClass *const k = VAL2CLASS(KORB_REF_GET(self));   /* re-read: building allocates */
        ARO_STORE(c, k, (korb_value *)(uintptr_t)&k->name_fstr, nr.value);
        k->name_epoch = c->vm->naming_epoch + 1;
    }
    return nr;
}
static RESULT korb_m_class_name_build(CTX *c, korb_value *slots, korb_ref self) {
    const RESULT r = korb_class_qname_str(c, slots, KORB_REF_GET(self));   /* fully-qualified (M::C); nil if anonymous */
    if (LIKELY(r.state == KORB_NORMAL) && KORB_STRING_P(r.value)) {
        /* CRuby hands back the SAME frozen String every time (an fstring).  Copy
         * the name to the stack first: the pool's miss path allocates. */
        char buf[512];
        const KorbString *const s = VAL2STR(r.value);
        const uint32_t len = s->len, enc = KORB_STR_ENC(r.value);
        if (LIKELY(len < sizeof buf)) {
            memcpy(buf, korb_str_ptr(s), len);
            return RESULT_OK(korb_fstr_get(c, slots, buf, len, enc));
        }
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |= KORB_FL_FROZEN;   /* CRuby: Module#name is frozen */
    }
    return r;
}
/* Module#to_s / #inspect → the (qualified) name; an anonymous class stringifies
 * to a placeholder rather than nil. */
/* Class/Module #to_s into a memstream (no alloc — reads only): a named class →
 * its qualified name; a singleton class → "#<Class:<attached>>" where <attached>
 * is the attached class/module's own to_s (recursing) or, for an object, its
 * default "#<ClassName:0xADDR>" (NOT dispatching #inspect); else the anonymous
 * "#<Class:0xADDR>". */
/* The object a singleton class is attached to, or nil when `cls` is not a
 * singleton class (or the pairing was never recorded). */
static korb_value korb_singleton_attached(CTX *c, korb_value cls) {
    if (!KORB_CLASS_P(cls) || !VAL2CLASS(cls)->is_singleton) return KORB_NIL;
    const korb_value att = korb_sklass_attached(c->vm, cls);
    return att == KORB_UNDEF ? KORB_NIL : att;
}
static void korb_fprint_class_tostr(CTX *c, FILE *ms, korb_value cls);
/* ENV is a module inside koruby but a plain Object in CRuby: its singleton class shows "#<Object:0x…>" for it */
static bool korb_env_obj_p(CTX *c, const korb_value v) {
    return KORB_CLASS_P(v) && VAL2CLASS(v)->is_module && VAL2CLASS(v)->name_sym == korb_intern_lit(c->vm, "ENV", 3) &&
           v == korb_const_get(c->vm, korb_intern_lit(c->vm, "ENV", 3));
}
/* Default #inspect rendering without dispatching a user #inspect: a Class/Module
 * uses its own to_s, any other object the bare "#<ClassName:0xADDR>". */
static void korb_fprint_obj_default_inspect(CTX *c, FILE *ms, korb_value v) {
    if (UNLIKELY(korb_env_obj_p(c, v))) { fprintf(ms, "#<Object:0x%016zx>", korb_inspect_addr(c, v)); return; }
    if (KORB_CLASS_P(v)) { korb_fprint_class_tostr(c, ms, v); return; }
    korb_value oc = korb_dispatch_class(c, v);
    while (KORB_CLASS_P(oc) && VAL2CLASS(oc)->is_singleton) oc = VAL2CLASS(oc)->superclass;   /* real class */
    fputs("#<", ms);
    if (KORB_CLASS_P(oc)) korb_fprint_class_tostr(c, ms, oc);   /* named → qname, anonymous → #<Class:0x…> */
    else fputs("Object", ms);
    fprintf(ms, ":0x%016zx>", korb_inspect_addr(c, v));
}
/* A refinement module always prints as "#<refinement:Target@Owner>", even when
 * it is bound to a constant and so has a #name (CRuby). */
static bool korb_fprint_refinement_tostr(CTX *c, FILE *ms, korb_value cls);
static void korb_fprint_class_tostr(CTX *c, FILE *ms, korb_value cls) {
    const KorbClass *const k = VAL2CLASS(cls);
    if (korb_fprint_refinement_tostr(c, ms, cls)) return;
    if (k->name_sym != 0 || k->temp_name_sym != 0) { korb_fprint_class_qname(c, ms, cls); return; }
    if (k->is_singleton) {
        const korb_value att = korb_singleton_attached(c, cls);
        if (att != KORB_NIL) {
            fputs("#<Class:", ms);
            korb_fprint_obj_default_inspect(c, ms, att);
            fputc('>', ms);
            return;
        }
    }
    korb_value meta = (k->is_module && (k->head.flags & KORB_FL_HAS_KLASS)) ? korb_klass_override_get(c->vm, cls) : KORB_NIL;
    while (KORB_CLASS_P(meta) && VAL2CLASS(meta)->is_singleton) meta = VAL2CLASS(meta)->superclass;
    if (KORB_CLASS_P(meta) && meta != korb_const_get(c->vm, korb_intern_lit(c->vm, "Module", 6))) {   /* an instance of a Module subclass names it */
        fputs("#<", ms); korb_fprint_class_tostr(c, ms, meta); fprintf(ms, ":0x%016zx>", korb_inspect_addr(c, cls));
        return;
    }
    fprintf(ms, "#<%s:0x%016zx>", k->is_module ? "Module" : "Class", korb_inspect_addr(c, cls));
}
static bool korb_fprint_refinement_tostr(CTX *c, FILE *ms, korb_value cls) {
    const korb_value tgt = korb_refinement_target(c->vm, cls);
    if (!KORB_CLASS_P(tgt)) return false;
    fputs("#<refinement:", ms);
    korb_fprint_class_tostr(c, ms, tgt);
    const korb_value own = korb_class_ivar_get(cls, ID2SYM(korb_intern_lit(c->vm, "@__refine_owner", 15)));
    if (KORB_CLASS_P(own)) { fputc('@', ms); korb_fprint_class_tostr(c, ms, own); }
    fputc('>', ms);
    return true;
}
static RESULT korb_m_class_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value cls = KORB_REF_GET(self);
    const KorbClass *const k = VAL2CLASS(cls);
    if (UNLIKELY(k->is_singleton)) {   /* a class/module attachee is shown by its own #inspect (CRuby rb_class_path) */
        const korb_value att = korb_sklass_attached(c->vm, cls);
        if (UNLIKELY(korb_env_obj_p(c, att))) {
            char b[64]; const int bl = snprintf(b, sizeof b, "#<Class:#<Object:0x%016zx>>", korb_inspect_addr(c, att));
            return korb_str_new(c, slots, b, (uint32_t)bl);
        }
        if (KORB_CLASS_P(att)) {
            slots[0] = att;
            const korb_value iv = UNWRAP(korb_send(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0));
            slots[0] = iv;
            if (!KORB_STRING_P(slots[0])) { slots[0] = UNWRAP(korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0)); }
            if (!KORB_STRING_P(slots[0])) return RESULT_OK(slots[0]);
            const uint32_t il = VAL2STR(slots[0])->len;
            const char *const ib = korb_str_ptr(VAL2STR(slots[0]));
            char *const b = malloc((size_t)il + 11);
            if (!b) abort();
            memcpy(b, "#<Class:", 8); memcpy(b + 8, ib, il); b[8 + il] = '>';
            const RESULT r = korb_str_new(c, slots + 1, b, il + 9);
            free(b);
            if (LIKELY(r.state == KORB_NORMAL)) korb_str_tag_if_ascii(c, r.value, KORB_ENC_USASCII);
            return r;
        }
    }
    if ((k->name_sym == 0 && k->temp_name_sym == 0) || KORB_CLASS_P(korb_refinement_target(c->vm, cls))) {   /* anonymous / singleton / refinement → formatted form */
        char *buf = NULL; size_t sz = 0;
        FILE *ms = open_memstream(&buf, &sz);
        if (!ms) { char b[48]; int n = snprintf(b, sizeof b, "#<%s:0x%016zx>", k->is_module ? "Module" : "Class", korb_inspect_addr(c, cls)); return korb_str_new(c, slots, b, (uint32_t)n); }
        korb_fprint_class_tostr(c, ms, cls);
        fclose(ms);
        RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
        free(buf);
        if (LIKELY(r.state == KORB_NORMAL) && !KORB_CLASS_P(korb_refinement_target(c->vm, cls)))
            korb_str_tag_if_ascii(c, r.value, k->is_singleton ? KORB_ENC_USASCII : KORB_ENC_BINARY);
        return r;
    }
    return korb_class_qname_str(c, slots, cls);
}
/* Module#constants — the constant names defined directly in this module/class
 * (owner-tagged in the VM const table).  Globals ($) and cvars (@) share the
 * table and are excluded.  (inherit arg / ancestor constants not modelled.) */
/* Is `owner` in klass's own MRO segment (itself + prepended/included, which
 * bring their own mixins along)? */
static bool korb_const_seg_p(korb_value klass, korb_value owner, int depth) {
    if (!KORB_CLASS_P(klass) || depth > 64) return false;
    if (klass == owner) return true;
    const KorbClass *const k = VAL2CLASS(klass);
    const korb_value lists[2] = { k->prepended, k->included };
    for (int t = 0; t < 2; t++) {
        if (lists[t] == KORB_NIL) continue;
        const KorbArray *const l = VAL2ARY(lists[t]);
        for (uint32_t j = 0; j < l->len; j++)
            if (korb_const_seg_p(korb_ary_ptr(l)[j], owner, depth + 1)) return true;
    }
    return false;
}
/* CRuby's rb_mod_const_of stops the ancestor walk AT Object, so neither
 * Object's constants nor those of a module included into Object show up in
 * some unrelated class's #constants. */
static bool korb_const_ancestor_p(korb_value klass, korb_value owner, korb_value objc) {
    for (korb_value k = klass; KORB_CLASS_P(k); k = VAL2CLASS(k)->superclass) {
        if (k == objc && klass != objc) return false;
        if (korb_const_seg_p(k, owner, 0)) return true;
    }
    return false;
}

static RESULT korb_m_mod_constants(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    const bool inherit = KORB_SLICE_LEN(a) < 1 || KORB_TRUTHY(KORB_SLICE_GET(a, 0));   /* default: include ancestors */
    struct korb_vm *const vm = c->vm;
    slots[0] = korb_builtin_class_obj(vm, KORB_C_OBJECT);           /* rooted: the allocs below move it */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 8));
    korb_ref arr = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; i < vm->const_cnt; i++) {
        const korb_value owner = vm->const_owners[i];                    /* owners are root-updated across the push GC */
        const korb_value selfv = KORB_REF_GET(self);
        const korb_value objc = slots[0];
        /* top-level constants (and the builtin classes) carry no owner; they are
         * Object's, which is what `Object.constants` must list. */
        bool match = (owner == selfv) || (owner == KORB_NIL && selfv == objc);
        /* inherit (default): own + included + prepended + ancestors (excl. Object).
         * non-inherit: only constants defined directly in self (owner == self). */
        if (!match && inherit && KORB_CLASS_P(selfv) && KORB_CLASS_P(owner) && owner != objc)
            match = korb_const_ancestor_p(selfv, owner, objc);
        if (!match) continue;
        if (korb_const_private_p(vm, owner, vm->const_names[i])) continue;   /* private_constant */
        const char *const nm = korb_sym_name(vm, vm->const_names[i]);
        /* only real constant names: an internal lowercase entry (CRuby's
         * `fatal`, IO::generic_readable) is not reported by #constants */
        if (!(nm[0] >= 'A' && nm[0] <= 'Z') && !((unsigned char)nm[0] & 0x80u)) continue;
        const korb_value csym = ID2SYM(vm->const_names[i]);
        bool dup = false;                                          /* a subclass constant shadows the ancestor's */
        const KorbArray *const d = VAL2ARY(KORB_REF_GET(arr));
        for (uint32_t j = 0; j < d->len; j++) if (korb_ary_ptr(d)[j] == csym) { dup = true; break; }
        if (dup) continue;
        CHECK(korb_ary_push_val(c, slots + 2, arr, csym));
    }
    /* a pending autoload is already a constant to CRuby — it shows up in
     * #constants before the file is required. */
    slots[0] = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(vm->mid_autoloads));
    if (KORB_HASH_P(slots[0])) {
        for (uint32_t i = 0; i < VAL2HASH(slots[0])->len; i++) {
            const korb_value key = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i];   /* Symbol: immediate, GC-stable */
            if (!SYMBOL_P(key)) continue;
            if (UNLIKELY(vm->privconst_cnt != 0) && korb_const_private_p(vm, KORB_REF_GET(self), SYM2ID(key))) continue;   /* private_constant */
            bool dup = false;
            const KorbArray *const d = VAL2ARY(KORB_REF_GET(arr));
            for (uint32_t j = 0; j < d->len; j++) if (korb_ary_ptr(d)[j] == key) { dup = true; break; }
            if (!dup) CHECK(korb_ary_push_val(c, slots + 2, arr, key));
        }
    }
    /* and those of the ancestors (the tables are re-read each time: the push may move the modules) */
    if (inherit && KORB_CLASS_P(KORB_REF_GET(self))) {
        KORB_MRO_BUF(mro);
        const int n = korb_linearize_mro(KORB_REF_GET(self), mro, KORB_MRO_MAX);
        for (int m = 1; m < n; m++) {
            if (korb_linearize_mro(KORB_REF_GET(self), mro, KORB_MRO_MAX) != n) break;
            if (mro[m] == korb_builtin_class_obj(vm, KORB_C_OBJECT)) continue;
            const korb_value am = mro[m];
            slots[0] = korb_ivar_get(c, am, ID2SYM(vm->mid_autoloads));
            if (!KORB_HASH_P(slots[0])) continue;
            for (uint32_t i = 0; i < VAL2HASH(slots[0])->len; i++) {
                const korb_value key = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i];
                if (!SYMBOL_P(key) || !korb_autoload_registered_p(c, am, SYM2ID(key))) continue;
                if (korb_const_private_p(vm, am, SYM2ID(key))) continue;
                bool dup = false;
                const KorbArray *const d = VAL2ARY(KORB_REF_GET(arr));
                for (uint32_t j = 0; j < d->len; j++) if (korb_ary_ptr(d)[j] == key) { dup = true; break; }
                if (dup) continue;
                CHECK(korb_ary_push_val(c, slots + 2, arr, key));
                if (korb_linearize_mro(KORB_REF_GET(self), mro, KORB_MRO_MAX) != n) break;
                slots[0] = korb_ivar_get(c, mro[m], ID2SYM(vm->mid_autoloads));
                if (!KORB_HASH_P(slots[0])) break;
            }
        }
    }
    return RESULT_OK(KORB_REF_GET(arr));
}
/* Module#ancestors — the linearized MRO (korb_linearize_mro is the same walk
 * korb_mro_seg_find does, so `ancestors` and dispatch agree). */
static RESULT korb_m_class_ancestors(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_MRO_BUF(mro);                                            /* refilled below: the whole capacity */
    const int n = korb_linearize_mro(KORB_REF_GET(self), mro, KORB_MRO_MAX);
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, (uint32_t)n));   /* result (rooted) */
    korb_ref out = KORB_REF_AT(&slots[0]);
    /* the push may GC and MOVE the classes, and mro[] is a C local: re-walk from
     * the (rooted) receiver each time instead of holding the vector */
    for (int i = 0; i < n; i++) {
        if (korb_linearize_mro(KORB_REF_GET(self), mro, KORB_MRO_MAX) != n) break;   /* unreachable: nothing above mutates the MRO */
        CHECK(korb_ary_push_val(c, slots + 1, out, mro[i]));
    }
    return RESULT_OK(KORB_REF_GET(out));
}
static RESULT korb_collect_methods_from(CTX *c, korb_value *slots, korb_value start_class, korb_slice a, uint8_t vis_mask);  /* fwd */
/* Same, for the Module#*instance_methods family: with inherit=false those report
 * ONLY the receiver's own table, even when the receiver is a singleton class
 * (`K.singleton_class.instance_methods(false)` is [:a], not all of Class's). */
static RESULT korb_collect_imethods_own(CTX *c, korb_value *slots, korb_value start_class, korb_slice a, uint8_t vis_mask);  /* fwd */
/* Binding#__lvars_own — only the names of the binding site's OWN scope (baked
 * depth 0), not the enclosing ones #local_variables also reports.  The implicit
 * (numbered / it) parameter API is scope-exact in CRuby and needs this. */
static RESULT korb_m_bind_lvars_own(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2BIND(KORB_REF_GET(self))->name_cnt + 1));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < VAL2BIND(KORB_REF_GET(self))->name_cnt; i++) {
        const uint32_t *const t = KORB_BIND_TRIPLE(VAL2BIND(KORB_REF_GET(self)), i);
        if (KORB_BIND_DEPTH(t) != 0 || (t[1] & KORB_BIND_ANON)) continue;
        CHECK(korb_ary_push_val(c, slots + 1, dst, ID2SYM(t[0])));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* __it_flags: 1 = this scope's `it` is the implicit parameter, 2 = some scope has a local variable named `it` */
static RESULT korb_m_bind_it_flags(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    const KorbBinding *const b = VAL2BIND(KORB_REF_GET(self));
    const uint32_t it = korb_intern_lit(c->vm, "it", 2);
    korb_sword_t f = 0;
    for (uint32_t i = 0; i < b->name_cnt; i++) {
        const uint32_t *const t = KORB_BIND_TRIPLE(b, i);
        if (t[0] != it || (t[1] & KORB_BIND_ANON)) continue;
        if (t[1] & KORB_BIND_IMPLICIT) { if (KORB_BIND_DEPTH(t) == 0) f |= 1; }
        else f |= 2;
    }
    return RESULT_OK(LONG2FIX(f));
}
/* Module#instance_methods(inherit=true) → public/protected method names (symbols).
 * Excludes the private `initialize`; dedups across the ancestor chain. */
static RESULT korb_m_class_instance_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    /* public + protected (not private); walks prepended/included modules + the
     * superclass chain via the shared collector. */
    return korb_collect_imethods_own(c, slots, KORB_REF_GET(self), a, (1u << 0) | (1u << 2));
}
/* the singleton `new` (and Class.allocate) CRuby defines on the core classes (korb_core_new_owner).  `pre`: listed before the
 * class's own entries (CRuby defines `new` first), skipping a name the table holds itself (an undef / redefinition is handled after). */
static RESULT korb_push_core_new_names(CTX *c, korb_value *slots, korb_ref result, korb_ref blocked, korb_ref klass_ref, const uint8_t vis_mask, const bool pre) {
    if ((vis_mask & 1u) && KORB_CLASS_P(KORB_REF_GET(klass_ref)) && VAL2CLASS(KORB_REF_GET(klass_ref))->is_singleton) {
        const korb_value att = korb_singleton_attached_vm(c->vm, KORB_REF_GET(klass_ref));
        if (korb_core_new_owner(c->vm, att) == KORB_REF_GET(klass_ref)) {   /* also a Struct.new class (its own `new`) */
            const uint32_t names[2] = { c->vm->mid_new, korb_intern_lit(c->vm, "allocate", 8) };
            const uint32_t nn = att == korb_builtin_class_obj(c->vm, KORB_C_CLASS) ? 2 : 1;
            for (uint32_t k = 0; k < nn; k++) {
                const korb_value sym = ID2SYM(names[k]);
                bool seen = false;
                if (pre) {
                    const KorbClass *const kc = VAL2CLASS(KORB_REF_GET(klass_ref));
                    for (uint32_t q = 0; q < kc->method_cnt && !seen; q++) seen = kc->methods[q]->mid == names[k];
                }
                const KorbArray *const b = VAL2ARY(KORB_REF_GET(blocked));
                for (uint32_t j = 0; j < b->len && !seen; j++) seen = korb_ary_ptr(b)[j] == sym;
                const KorbArray *const r = VAL2ARY(KORB_REF_GET(result));
                for (uint32_t j = 0; j < r->len && !seen; j++) seen = korb_ary_ptr(r)[j] == sym;
                if (!seen) CHECK(korb_ary_push_val(c, slots, result, sym));
            }
        }
    }
    return RESULT_OK(KORB_NIL);
}
static void korb_order_core_try_convert(CTX *c, const korb_value klass, const korb_value result, const uint32_t start) {
    if (!VAL2CLASS(klass)->is_singleton) return;
    const korb_value attached = korb_singleton_attached_vm(c->vm, klass);
    const bool hash = attached == korb_builtin_class_obj(c->vm, KORB_C_HASH);
    if (!hash && attached != korb_builtin_class_obj(c->vm, KORB_C_ARRAY)) return;

    const uint32_t mid = korb_intern_lit(c->vm, "try_convert", 11);
    const struct korb_method *const entry = korb_class_own_method(klass, mid);
    if (entry == NULL || entry->kind != KORB_METHOD_CFUNC ||
        entry->rfn != (hash ? korb_m_hash_s_try_convert : korb_m_ary_s_try_convert)) return;
    const korb_value convert = ID2SYM(mid), bracket = ID2SYM(c->vm->mid_aref);
    const korb_value kw_p = hash ? ID2SYM(korb_intern_lit(c->vm, "ruby2_keywords_hash?", 20)) : KORB_NIL;
    const korb_value kw = hash ? ID2SYM(korb_intern_lit(c->vm, "ruby2_keywords_hash", 19)) : KORB_NIL;
    const KorbArray *const list = VAL2ARY(result);
    uint32_t from = list->len, to = start;
    for (uint32_t i = start; i < list->len; i++) {
        const korb_value sym = korb_ary_ptr(list)[i];
        if (sym == convert) from = i;
        if (sym == bracket || sym == kw_p || sym == kw) to = i;
    }
    if (from >= to) return;
    /* Bootstrap installs try_convert before the other singleton methods. */
    for (uint32_t i = from; i < to; i++) korb_ary_store_at(c, result, i, korb_ary_ptr(list)[i + 1]);
    korb_ary_store_at(c, result, to, convert);
}

/* Track undef tombstones in blocked so they hide the same name further up the MRO. */
static RESULT korb_push_vis_methods(CTX *c, korb_value *slots, korb_ref result, korb_ref blocked, korb_ref klass_ref, uint8_t vis_mask, const uint32_t *priv_mids, uint32_t priv_n) {
    const uint32_t n = VAL2CLASS(KORB_REF_GET(klass_ref))->method_cnt;
    const uint32_t start = VAL2ARY(KORB_REF_GET(result))->len;
    const bool core = korb_reflect_owner_class_p(c, KORB_REF_GET(klass_ref));   /* methods CRuby owns in an ancestor */
    CHECK(korb_push_core_new_names(c, slots, result, blocked, klass_ref, vis_mask, true));
    for (uint32_t i = 0; i < n; i++) {
        const struct korb_method *const m = VAL2CLASS(KORB_REF_GET(klass_ref))->methods[i];   /* entries are immortal (libc) */
        if (m->mid == UINT32_MAX || m->hidden) continue;
        if (m->mid == c->vm->mid_new && korb_file_new_owner(c->vm, KORB_REF_GET(klass_ref), m, m->mid) != KORB_NIL)
            continue;
        if (UNLIKELY(core) && m->kind != KORB_METHOD_UNDEF && korb_method_boot_p(m) &&
            korb_reflect_owner(c, KORB_REF_GET(klass_ref), m->mid) != KORB_NIL) continue;   /* listed by that ancestor */
        const korb_value sym = ID2SYM(m->mid);
        if (m->kind == KORB_METHOD_UNDEF && !m->zsuper_gone) { CHECK(korb_ary_push_val(c, slots, blocked, sym)); continue; }
        { const KorbArray *const b = VAL2ARY(KORB_REF_GET(blocked));
          bool hid = false;
          for (uint32_t j = 0; j < b->len; j++) if (korb_ary_ptr(b)[j] == sym) { hid = true; break; }
          if (hid) continue; }
        uint8_t v = m->visibility;
        /* initialize/initialize_{copy,clone,dup}/respond_to_missing? etc. read as
         * private wherever they are instance methods — but a singleton copy made
         * by module_function is public, so honour its own visibility there. */
        const bool on_singleton = KORB_CLASS_P(KORB_REF_GET(klass_ref)) && VAL2CLASS(KORB_REF_GET(klass_ref))->is_singleton;
        if (!on_singleton && (m->core || m->kind == KORB_METHOD_BUILTIN || m->kind == KORB_METHOD_CFUNC))
            for (uint32_t p = 0; p < priv_n; p++) if (m->mid == priv_mids[p]) { v = 1; break; }
        /* a definition nearer in the MRO hides the ancestors' — even when its own
         * visibility does not match, so `private :m` here keeps an ancestor's
         * public m out of public_instance_methods (CRuby). */
        if (!(vis_mask & (1u << v))) { CHECK(korb_ary_push_val(c, slots, blocked, sym)); continue; }
        const KorbArray *const r = VAL2ARY(KORB_REF_GET(result));
        bool seen = false;
        for (uint32_t j = 0; j < r->len; j++) if (korb_ary_ptr(r)[j] == sym) { seen = true; break; }
        if (!seen) CHECK(korb_ary_push_val(c, slots, result, sym));
    }
    korb_order_core_try_convert(c, KORB_REF_GET(klass_ref), KORB_REF_GET(result), start);
    /* Class#new has no table entry (the send path builds instances itself), but
     * reflection lists it as Class's public method (irb's `String.ne` completion) */
    if (KORB_REF_GET(klass_ref) == korb_builtin_class_obj(c->vm, KORB_C_CLASS) && (vis_mask & 1u)) {
        const korb_value sym = ID2SYM(korb_intern_lit(c->vm, "new", 3));
        bool seen = false;
        const KorbArray *const b = VAL2ARY(KORB_REF_GET(blocked));
        for (uint32_t j = 0; j < b->len && !seen; j++) seen = korb_ary_ptr(b)[j] == sym;
        const KorbArray *const r = VAL2ARY(KORB_REF_GET(result));
        for (uint32_t j = 0; j < r->len && !seen; j++) seen = korb_ary_ptr(r)[j] == sym;
        if (!seen) CHECK(korb_ary_push_val(c, slots, result, sym));
    }
    /* methods CRuby defines on this very class while koruby inherits them (Array#freeze) */
    if ((vis_mask & 1u) && KORB_CLASS_P(KORB_REF_GET(klass_ref)) && VAL2CLASS(KORB_REF_GET(klass_ref))->name_sym != 0) {
        const char *const kn = korb_sym_name(c->vm, VAL2CLASS(KORB_REF_GET(klass_ref))->name_sym);
        for (size_t i = 0; i < sizeof korb_reflect_own_tab / sizeof korb_reflect_own_tab[0]; i++) {
            if (strcmp(korb_reflect_own_tab[i].klass, kn) != 0) continue;
            if (korb_const_get(c->vm, korb_intern(c->vm, kn, strlen(kn))) != KORB_REF_GET(klass_ref)) break;
            const korb_value sym = ID2SYM(korb_intern(c->vm, korb_reflect_own_tab[i].mid, strlen(korb_reflect_own_tab[i].mid)));
            bool seen = false;
            const KorbArray *const b = VAL2ARY(KORB_REF_GET(blocked));
            for (uint32_t j = 0; j < b->len && !seen; j++) seen = korb_ary_ptr(b)[j] == sym;
            const KorbArray *const r = VAL2ARY(KORB_REF_GET(result));
            for (uint32_t j = 0; j < r->len && !seen; j++) seen = korb_ary_ptr(r)[j] == sym;
            if (!seen) CHECK(korb_ary_push_val(c, slots, result, sym));
        }
    }
    CHECK(korb_push_core_new_names(c, slots, result, blocked, klass_ref, vis_mask, false));
    return RESULT_OK(KORB_NIL);
}
/* Walk the MRO from `start_class` (class → included modules → super …) collecting
 * visibility-matching method names.  With inherit=false: only the singleton
 * class(es) + the first real class's own methods. */
/* Kernel's module_function block-methods (loop/catch/lambda/…) live on Object in
 * koruby for dispatch, so add them to Kernel's own method introspection to match
 * CRuby.  Private set = all; public-singleton set = the module_function subset. */
static RESULT korb_append_names(CTX *c, korb_value *slots, korb_ref result, const char *const *names, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        const korb_value sym = ID2SYM(korb_intern(c->vm, names[i], (uint32_t)strlen(names[i])));
        bool dup = false; const KorbArray *const r = VAL2ARY(KORB_REF_GET(result));
        for (uint32_t j = 0; j < r->len; j++) if (korb_ary_ptr(r)[j] == sym) { dup = true; break; }
        if (!dup) CHECK(korb_ary_push_val(c, slots, result, sym));
    }
    return RESULT_OK(KORB_NIL);
}
static const char *const korb_kernel_priv_funcs[] = { "loop", "catch", "throw", "lambda", "proc", "block_given?", "iterator?" };
static const char *const korb_kernel_pub_funcs[]  = { "loop", "catch", "throw", "lambda", "proc" };
static RESULT korb_collect_methods_ex(CTX *c, korb_value *slots, korb_value start_class, korb_slice a, uint8_t vis_mask, bool own_only);
static RESULT korb_collect_methods_from(CTX *c, korb_value *slots, korb_value start_class, korb_slice a, uint8_t vis_mask) {
    return korb_collect_methods_ex(c, slots, start_class, a, vis_mask, false);
}
static RESULT korb_collect_imethods_own(CTX *c, korb_value *slots, korb_value start_class, korb_slice a, uint8_t vis_mask) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(c->vm->refinements_active) && (KORB_SLICE_LEN(a) < 1 || KORB_TRUTHY(KORB_SLICE_GET(a, 0)))) {
        const korb_value rt = korb_refinement_target(c->vm, start_class);   /* a refinement lists the refined class's methods too */
        if (KORB_CLASS_P(rt)) {
            slots[0] = rt;
            slots[1] = UNWRAP(korb_collect_methods_ex(c, slots + 2, start_class, a, vis_mask, true));
            slots[2] = UNWRAP(korb_collect_methods_ex(c, slots + 3, slots[0], a, vis_mask, true));
            for (uint32_t i = 0; i < VAL2ARY(slots[2])->len; i++) {
                const korb_value sym = korb_ary_ptr(VAL2ARY(slots[2]))[i];
                const KorbArray *const o = VAL2ARY(slots[1]);
                bool seen = false;
                for (uint32_t j = 0; j < o->len && !seen; j++) seen = korb_ary_ptr(o)[j] == sym;
                if (!seen) CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), sym));
            }
            return RESULT_OK(slots[1]);
        }
    }
    return korb_collect_methods_ex(c, slots, start_class, a, vis_mask, true);
}
static RESULT korb_collect_methods_ex(CTX *c, korb_value *slots, korb_value start_class, korb_slice a, uint8_t vis_mask, const bool own_only) {
    const bool inherit = KORB_SLICE_LEN(a) < 1 || KORB_TRUTHY(KORB_SLICE_GET(a, 0));   /* nil counts as false, like CRuby's RTEST */
    const bool und_bsend = korb_method_undefed_p(c->vm, start_class, c->vm->mid___send__);   /* before anything allocates */
    const bool und_send = korb_method_undefed_p(c->vm, start_class, c->vm->mid_send);
    const bool und_psend = korb_method_undefed_p(c->vm, start_class, c->vm->mid_public_send);
    /* The `initialize*` / `respond_to_missing?` family is NOT here: CRuby makes
     * those private at DEFINITION time, which koruby now does too
     * (korb_auto_private_name_p), so the entry's own visibility answers — and an
     * explicit `public def initialize_dup` stays public, which a name filter
     * could not express. */
    const uint32_t priv_mids[] = {                                  /* method names that are always reported private */
        korb_intern_lit(c->vm, "public", 6),                            /* Module's visibility helpers are private instance methods */
        korb_intern_lit(c->vm, "private", 7),
        korb_intern_lit(c->vm, "protected", 9),
        korb_intern_lit(c->vm, "module_function", 15),
        korb_intern_lit(c->vm, "marshal_dump", 12),                     /* Marshal hooks are private wherever defined */
        korb_intern_lit(c->vm, "marshal_load", 12),
        korb_intern_lit(c->vm, "method_added", 12),                     /* Module/Class definition-callback hooks are private */
        korb_intern_lit(c->vm, "method_removed", 14),
        korb_intern_lit(c->vm, "method_undefined", 16),
        korb_intern_lit(c->vm, "included", 8),
        korb_intern_lit(c->vm, "prepended", 9),
        korb_intern_lit(c->vm, "extended", 8),
        korb_intern_lit(c->vm, "inherited", 9),
        korb_intern_lit(c->vm, "const_added", 11),
        korb_intern_lit(c->vm, "append_features", 15),
        korb_intern_lit(c->vm, "prepend_features", 16),
        korb_intern_lit(c->vm, "extend_object", 13),
    };
    const uint32_t priv_n = (uint32_t)(sizeof priv_mids / sizeof priv_mids[0]);
    /* Compute the "bare module" test up front, while start_class is still fresh —
     * the collection loop below allocs (GC), after which start_class is stale. */
    const korb_value kernel_mod = korb_const_get(c->vm, korb_intern_lit(c->vm, "Kernel", 6));
    const bool is_kernel = KORB_CLASS_P(start_class) && start_class == kernel_mod;
    const bool is_bare_module = KORB_CLASS_P(start_class) && VAL2CLASS(start_class)->is_module && !is_kernel;
    const bool is_basicobj = KORB_CLASS_P(start_class) &&
                             start_class == korb_const_get(c->vm, korb_intern_lit(c->vm, "BasicObject", 11));
    /* Does this MRO carry Kernel's API?  Either it reaches Object, or it mixes in
     * a COPY of Kernel — which is what delegate.rb does on top of BasicObject,
     * and Delegator.public_api must list send/public_send or DelegateClass
     * generates a #send that forwards to the not-yet-set delegate. */
    const bool has_kernel = !is_bare_module && KORB_CLASS_P(start_class) &&
        (korb_kernel_reachable_p(c, start_class) ||
         korb_class_find_method(start_class, korb_intern_lit(c->vm, "respond_to?", 11), NULL) != NULL);
    slots[1] = start_class;                                         /* MRO cursor (rooted) — set before any alloc */
    slots[0] = UNWRAP(korb_ary_new(c, slots + 2, 8));              /* result (rooted at slots[0]) */
    const korb_ref result = KORB_REF_AT(&slots[0]);
    slots[2] = KORB_NIL;                                            /* module scratch (rooted; init so GC never scans garbage) */
    slots[3] = UNWRAP(korb_ary_new(c, slots + 4, 4));              /* undef'd names seen so far (rooted) */
    const korb_ref blocked = KORB_REF_AT(&slots[3]);
    while (KORB_CLASS_P(slots[1])) {
        const bool is_sing = VAL2CLASS(slots[1])->is_singleton;
        if (inherit && VAL2CLASS(slots[1])->prepended != KORB_NIL) {   /* prepended modules precede the class (ancestors → only with inherit) */
            const uint32_t plen = VAL2ARY(VAL2CLASS(slots[1])->prepended)->len;
            for (uint32_t j = plen; j-- > 0; ) {
                slots[2] = korb_ary_ptr(VAL2ARY(VAL2CLASS(slots[1])->prepended))[j];   /* re-read (rooted class) */
                CHECK(korb_push_vis_methods(c, slots + 4, result, blocked, KORB_REF_AT(&slots[2]), vis_mask, priv_mids, priv_n));
            }
        }
        CHECK(korb_push_vis_methods(c, slots + 4, result, blocked, KORB_REF_AT(&slots[1]), vis_mask, priv_mids, priv_n));
        if ((inherit || (is_sing && !own_only)) && VAL2CLASS(slots[1])->included != KORB_NIL) {   /* mixed-in modules (a singleton's extends even for false, as CRuby's iclass walk) */
            const uint32_t mlen = VAL2ARY(VAL2CLASS(slots[1])->included)->len;
            for (uint32_t j = mlen; j-- > 0; ) {
                slots[2] = korb_ary_ptr(VAL2ARY(VAL2CLASS(slots[1])->included))[j];   /* re-read (rooted class) */
                CHECK(korb_push_vis_methods(c, slots + 4, result, blocked, KORB_REF_AT(&slots[2]), vis_mask, priv_mids, priv_n));
            }
        }
        if (!inherit && (own_only || !is_sing)) break;              /* false: stop after the first non-singleton class */
        slots[1] = VAL2CLASS(slots[1])->superclass;
    }
    /* Kernel-private builtins (puts/require/... in the global table) are private
     * methods of Kernel, inherited by every object/class — but NOT by a bare
     * module (its ancestors are just itself + its own includes, not Kernel).
     * Kernel itself is the exception: it owns them. (is_bare_module computed at
     * function entry — start_class is stale here after the loop's GCs.) */
    if ((vis_mask & (1u << 1)) && is_kernel)   /* Kernel's own private module_function block-methods (no table entry) */
        CHECK(korb_append_names(c, slots + 3, result, korb_kernel_priv_funcs, (uint32_t)(sizeof korb_kernel_priv_funcs / sizeof *korb_kernel_priv_funcs)));
    /* send / __send__ / public_send are dispatch special cases with no table
     * entry, but every object has them — and a blank-slate class built by
     * `instance_methods.each { |m| undef_method m }` (commander's Options) only
     * gets to hide them if they are listed.  __send__ belongs to BasicObject,
     * send / public_send to Kernel. */
    if ((vis_mask & (1u << 0)) && (is_basicobj || (inherit && !is_bare_module)) && !und_bsend) {
        static const char *const bo_send[] = { "__send__" };
        CHECK(korb_append_names(c, slots + 3, result, bo_send, 1));
    }
    if ((vis_mask & (1u << 0)) && (is_kernel || (inherit && has_kernel))) {
        static const char *const k_send[] = { "send", "public_send" };
        if (!und_send) CHECK(korb_append_names(c, slots + 3, result, k_send, 1));
        if (!und_psend) CHECK(korb_append_names(c, slots + 3, result, k_send + 1, 1));
    }
    return RESULT_OK(KORB_REF_GET(result));
}
/* Object#*: walk the object's dispatch class (singleton + class + …). */
static RESULT korb_m_obj_singleton_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
static RESULT korb_m_obj_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1 && !KORB_TRUTHY(KORB_SLICE_GET(a, 0)))   /* methods(false) → the singleton methods (CRuby) */
        return korb_m_obj_singleton_methods(c, slots, self, a);
    return korb_collect_methods_from(c, slots, korb_dispatch_class(c, KORB_REF_GET(self)), a, (1u<<0)|(1u<<2));
}
static RESULT korb_m_obj_public_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    const korb_value sv = KORB_REF_GET(self);
    RESULT r = korb_collect_methods_from(c, slots, korb_dispatch_class(c, sv), a, (1u << 0));
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (KORB_REF_GET(self) == korb_const_get(c->vm, korb_intern_lit(c->vm, "Kernel", 6))) {   /* Kernel.Array/.puts/... are public singleton methods; self re-read: the collection allocates */
        slots[0] = r.value;
        const korb_ref res = KORB_REF_AT(&slots[0]);
        CHECK(korb_append_names(c, slots + 1, res, korb_kernel_pub_funcs, (uint32_t)(sizeof korb_kernel_pub_funcs / sizeof *korb_kernel_pub_funcs)));   /* module_function block-methods */
        return RESULT_OK(KORB_REF_GET(res));
    }
    return r;
}
static RESULT korb_m_obj_private_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1); return korb_collect_methods_from(c, slots, korb_dispatch_class(c, KORB_REF_GET(self)), a, (1u<<1)); }
static RESULT korb_m_obj_protected_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1); return korb_collect_methods_from(c, slots, korb_dispatch_class(c, KORB_REF_GET(self)), a, (1u<<2)); }
/* Object#singleton_methods(all=true) → only the object's singleton class methods
 * (public/protected); all=false excludes modules extended into the singleton.
 * Never includes the regular class's methods. */
/* The object's singleton class IF IT ALREADY EXISTS, else nil — reflection that
 * must not materialize one.  #singleton_class does materialize, and on a chilled
 * String literal that also unchills it and warns, so the prelude (Marshal, and
 * #singleton_method) asks through here instead. */
static RESULT korb_m_obj_own_singleton(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    const korb_value d = korb_dispatch_class(c, KORB_REF_GET(self));
    return RESULT_OK(KORB_CLASS_P(d) && VAL2CLASS(d)->is_singleton ? d : KORB_NIL);
}
static RESULT korb_m_obj_singleton_methods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    const bool all = !(KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) == KORB_FALSE);
    const uint32_t mid_init = c->vm->mid_initialize;
    const uint8_t mask = (1u << 0) | (1u << 2);                     /* public + protected */
    slots[0] = UNWRAP(korb_ary_new(c, slots + 2, 4));              /* result */
    const korb_ref result = KORB_REF_AT(&slots[0]);
    slots[1] = KORB_NIL;                                            /* singleton (rooted) */
    slots[2] = KORB_NIL;                                            /* module scratch (rooted) */
    slots[3] = KORB_REF_GET(self);                                 /* walk cursor (rooted) */
    slots[4] = UNWRAP(korb_ary_new(c, slots + 5, 4));              /* undef'd names (rooted) */
    const korb_ref blocked = KORB_REF_AT(&slots[4]);
    /* A Class inherits class methods from its superclasses' singleton classes; walk
     * the (user) superclass chain when `all`, stopping before Object so builtin class
     * methods don't leak in. */
    /* an object's singleton class inherits from that object's class, whose class methods count too (CRuby) */
    const bool is_class = KORB_CLASS_P(KORB_REF_GET(self)) &&
                          (!VAL2CLASS(KORB_REF_GET(self))->is_singleton || VAL2CLASS(KORB_REF_GET(self))->sing_plain);
    for (;;) {
        slots[1] = korb_dispatch_class(c, slots[3]);                /* singleton (if any) or real class */
        const bool own = AROH_IS_GC_OBJECT(slots[3]) && (((const AroObjectHeader *)(uintptr_t)slots[3])->flags & KORB_FL_HAS_KLASS) &&
                         korb_klass_override_get(c->vm, slots[3]) == slots[1];   /* not an ancestor's metaclass a class dispatches through */
        if (own && KORB_CLASS_P(slots[1]) && VAL2CLASS(slots[1])->is_singleton) {
            CHECK(korb_push_vis_methods(c, slots + 5, result, blocked, KORB_REF_AT(&slots[1]), mask, &mid_init, 1u));
            if (all && VAL2CLASS(slots[1])->prepended != KORB_NIL) { /* singleton_class.prepend(M) */
                const uint32_t plen = VAL2ARY(VAL2CLASS(slots[1])->prepended)->len;
                for (uint32_t j = 0; j < plen; j++) {
                    slots[2] = korb_ary_ptr(VAL2ARY(VAL2CLASS(slots[1])->prepended))[j];
                    CHECK(korb_push_vis_methods(c, slots + 5, result, blocked, KORB_REF_AT(&slots[2]), mask, &mid_init, 1u));
                }
            }
            if (all && VAL2CLASS(slots[1])->included != KORB_NIL) { /* extended modules */
                const uint32_t mlen = VAL2ARY(VAL2CLASS(slots[1])->included)->len;
                for (uint32_t j = mlen; j-- > 0; ) {
                    slots[2] = korb_ary_ptr(VAL2ARY(VAL2CLASS(slots[1])->included))[j];
                    CHECK(korb_push_vis_methods(c, slots + 5, result, blocked, KORB_REF_AT(&slots[2]), mask, &mid_init, 1u));
                }
            }
        }
        if (!all || !is_class) break;
        const korb_value sup = VAL2CLASS(slots[3])->superclass;
        if (!KORB_CLASS_P(sup) || sup == korb_builtin_class_obj(c->vm, KORB_C_OBJECT)) break;   /* stop before Object (read here: Object moves) */
        slots[3] = sup;
    }
    return RESULT_OK(KORB_REF_GET(result));
}
/* Module#*_instance_methods: walk the module/class itself (not a singleton). */
static RESULT korb_m_class_public_imethods(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { return korb_collect_imethods_own(c, slots, KORB_REF_GET(self), a, (1u<<0)); }
static RESULT korb_m_class_private_imethods(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_collect_imethods_own(c, slots, KORB_REF_GET(self), a, (1u<<1)); }
static RESULT korb_m_class_protected_imethods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_collect_imethods_own(c, slots, KORB_REF_GET(self), a, (1u<<2)); }
/* true if `sub` is `sup` or has `sup` among its ancestors (class chain + modules). */
/* a module prepended into an included module counts too (`c < a` where c includes b, b prepends a) */
static bool korb_class_is_descendant(korb_value sub, korb_value sup) { return korb_class_has_ancestor(sub, sup); }
/* Module#< <= > >= : class/module hierarchy comparison (nil if unrelated).
 * rel: 0 '<', 1 '<=', 2 '>', 3 '>='. */
static RESULT korb_class_cmp_rel(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int rel) {
    korb_value me = KORB_REF_GET(self), other = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_CLASS_P(other)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "compared with non class/module");
    if (me == other) return RESULT_OK((rel == 1 || rel == 3) ? KORB_TRUE : KORB_FALSE);
    if (korb_class_is_descendant(me, other)) return RESULT_OK((rel <= 1) ? KORB_TRUE : KORB_FALSE);   /* me < other */
    if (korb_class_is_descendant(other, me)) return RESULT_OK((rel >= 2) ? KORB_TRUE : KORB_FALSE);   /* me > other */
    return RESULT_OK(KORB_NIL);                                  /* unrelated */
}
static RESULT korb_m_class_lt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_class_cmp_rel(c, slots, self, a, 0); }
/* Module#<=> — 0 if equal, -1 if self is a descendant of (includes/inherits)
 * other, 1 if an ancestor, nil if unrelated or other isn't a Module (no error). */
static RESULT korb_m_class_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    const korb_value me = KORB_REF_GET(self), other = KORB_SLICE_GET(a, 0);
    if (!KORB_CLASS_P(other)) return RESULT_OK(KORB_NIL);
    if (me == other) return RESULT_OK(LONG2FIX(0));
    if (korb_class_is_descendant(me, other)) return RESULT_OK(LONG2FIX(-1));
    if (korb_class_is_descendant(other, me)) return RESULT_OK(LONG2FIX(1));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_class_le(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_class_cmp_rel(c, slots, self, a, 1); }
static RESULT korb_m_class_gt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_class_cmp_rel(c, slots, self, a, 2); }
static RESULT korb_m_class_ge(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_class_cmp_rel(c, slots, self, a, 3); }
/* Comparable mixin: derive </<=/>/>=/==/between?/clamp from the receiver's <=>.
 * `*out` = -1/0/1, or 2 when <=> returns nil (incomparable). */
static RESULT korb_comparable_cmp(CTX *c, korb_value *slots, korb_value self, korb_value other, int *out) {
    slots[0] = self; slots[1] = other;
    RESULT r = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "<=>", 3), 0, 1, NULL, NULL, NULL);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (r.value == KORB_NIL) { *out = 2; return RESULT_OK(KORB_NIL); }
    /* rb_cmpint: Fixnum/Bignum/Float compare by sign; any other value by
     * dispatching > 0 / < 0.  (A NaN Float has neither sign → 0.) */
    if (FIXNUM_P(r.value)) {
        const korb_sword_t v = FIX2LONG(r.value);
        *out = v < 0 ? -1 : v > 0 ? 1 : 0;
        return RESULT_OK(KORB_TRUE);
    }
    double d;
    if (korb_num_to_d(r.value, &d)) {
        *out = d < 0.0 ? -1 : d > 0.0 ? 1 : 0;
        return RESULT_OK(KORB_TRUE);
    }
    /* general object: (val > 0) ? 1 : (val < 0) ? -1 : 0.  Re-stage the receiver
     * before each dispatch (slots[3]) with the literal 0 arg at slots[4]; slots[2] parks the value (a callee frame starts at slots[5]). */
    slots[2] = r.value;                                   /* park across dispatch */
    slots[3] = slots[2]; slots[4] = LONG2FIX(0);
    RESULT g = korb_send_impl(c, slots + 5, korb_intern_lit(c->vm, ">", 1), 0, 1,
                              NULL, NULL, NULL);
    if (UNLIKELY(g.state != KORB_NORMAL)) return g;
    if (g.value != KORB_NIL && g.value != KORB_FALSE) { *out = 1; return RESULT_OK(KORB_TRUE); }
    slots[3] = slots[2]; slots[4] = LONG2FIX(0);
    RESULT l = korb_send_impl(c, slots + 5, korb_intern_lit(c->vm, "<", 1), 0, 1,
                              NULL, NULL, NULL);
    if (UNLIKELY(l.state != KORB_NORMAL)) return l;
    *out = (l.value != KORB_NIL && l.value != KORB_FALSE) ? -1 : 0;
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_m_cmpbl_rel(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int op) {
    int cmp; RESULT r = korb_comparable_cmp(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), &cmp);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (cmp == 2) {                                       /* <=> returned nil */
        if (op == 4) return RESULT_OK(KORB_FALSE);        /* == → false */
        return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), false);
    }
    bool t;
    switch (op) { case 0: t = cmp < 0; break; case 1: t = cmp <= 0; break;
                  case 2: t = cmp > 0; break; case 3: t = cmp >= 0; break; default: t = cmp == 0; break; }
    return RESULT_OK(t ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_cmpbl_lt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_cmpbl_rel(c, slots, self, a, 0); }
static RESULT korb_m_cmpbl_le(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_cmpbl_rel(c, slots, self, a, 1); }
static RESULT korb_m_cmpbl_gt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_cmpbl_rel(c, slots, self, a, 2); }
static RESULT korb_m_cmpbl_ge(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_cmpbl_rel(c, slots, self, a, 3); }
static RESULT korb_m_cmpbl_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value s = KORB_REF_GET(self);   /* guard the == → <=> → Object#<=> → == cycle for a Comparable with no own <=> */
    if (s == KORB_SLICE_GET(a, 0)) return RESULT_OK(KORB_TRUE);   /* the same object: no #<=> (CRuby's cmp_equal) */
    if (AROH_IS_GC_OBJECT(s) && !KORB_STRING_P(s)) {   /* a String's bit 11 is its encoding (and String has its own #<=>) */
        AroObjectHeader *const h = (AroObjectHeader *)(uintptr_t)s;
        if (h->flags & KORB_FL_CMP_VISITING) return RESULT_OK(KORB_FALSE);   /* re-entrant → not comparable → false */
        h->flags |= KORB_FL_CMP_VISITING;
        RESULT r = korb_m_cmpbl_rel(c, slots, self, a, 4);
        ((AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags &= ~KORB_FL_CMP_VISITING;   /* re-read: cmp may have moved self */
        return r;
    }
    return korb_m_cmpbl_rel(c, slots, self, a, 4);
}
/* Numeric#== — numeric value equality, but for a non-numeric object other it is
 * reflexive: `5 == obj` → `obj == 5` (CRuby).  Overrides Comparable#== (which
 * would just return false via <=>), so method-dispatched `num == obj` (e.g. from
 * Array#find_index) honors a custom #== on the other side. */
static RESULT korb_m_num_eq(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value l = KORB_REF_GET(self), r = KORB_SLICE_GET(a, 0);
    if (korb_value_eq(l, r)) return RESULT_OK(KORB_TRUE);
    if (KORB_CONV_CANDIDATE(r)) {                              /* non-numeric other → reflexive delegation */
        slots[0] = r; slots[1] = l;
        RESULT res = korb_send_vis(c, slots + 2, c->vm->mid_eq, 0, 1, r);   /* rb_funcall: a private #== answers too */
        if (UNLIKELY(res.state != KORB_NORMAL)) return res;
        return RESULT_OK(KORB_TRUTHY(res.value) ? KORB_TRUE : KORB_FALSE);
    }
    return RESULT_OK(KORB_FALSE);
}
static RESULT korb_m_cmpbl_between(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int c1; RESULT r = korb_comparable_cmp(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), &c1);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(c1 == 2))                                 /* a nil <=> is an error, not "not between" */
        return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), false);
    if (c1 < 0) return RESULT_OK(KORB_FALSE);              /* self < min */
    int c2; r = korb_comparable_cmp(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 1), &c2);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(c2 == 2))
        return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), KORB_SLICE_GET(a, 1), false);
    return RESULT_OK(c2 <= 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_cmpbl_clamp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_CLAMP_SLOW_P(a))) return korb_clamp_slow(c, slots, self, a);
    if (KORB_SLICE_LEN(a) == 1 && KORB_RANGE_P(KORB_SLICE_GET(a, 0))) {
        const KorbRange *rg = VAL2RANGE(KORB_SLICE_GET(a, 0));
        if (UNLIKELY(rg->exclude_end && rg->rend != KORB_NIL))   /* endless exclusive is fine (no upper bound) */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "cannot clamp with an exclusive range");
        slots[0] = rg->rbegin; slots[1] = rg->rend;
    } else if (KORB_SLICE_LEN(a) >= 2) { slots[0] = KORB_SLICE_GET(a, 0); slots[1] = KORB_SLICE_GET(a, 1); }
    else return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
    /* slots[0]=lo, slots[1]=hi rooted across the (GC-causing) <=> dispatches */
    if (slots[0] != KORB_NIL && slots[1] != KORB_NIL) {  /* both bounds present → min must be <= max */
        int clh; RESULT rb = korb_comparable_cmp(c, slots + 2, slots[0], slots[1], &clh);
        if (UNLIKELY(rb.state != KORB_NORMAL)) return rb;
        if (UNLIKELY(clh == 2))                           /* CRuby blames the two BOUNDS here */
            return korb_raise_cmperr(c, slots + 2, 0, slots[0], slots[1], false);
        if (clh > 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "min argument must be less than or equal to max argument");
    }
    if (slots[0] != KORB_NIL) {
        int cl; RESULT r = korb_comparable_cmp(c, slots + 2, KORB_REF_GET(self), slots[0], &cl);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(cl == 2)) return korb_raise_cmperr(c, slots + 2, 0, KORB_REF_GET(self), slots[0], false);
        if (cl < 0) return RESULT_OK(slots[0]);           /* self < lo → lo */
        if (cl == 0) return RESULT_OK(KORB_REF_GET(self));   /* cmp_clamp: equal to min returns before comparing with max */
    }
    if (slots[1] != KORB_NIL) {
        int ch; RESULT r = korb_comparable_cmp(c, slots + 2, KORB_REF_GET(self), slots[1], &ch);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(ch == 2)) return korb_raise_cmperr(c, slots + 2, 0, KORB_REF_GET(self), slots[1], false);
        if (ch > 0) return RESULT_OK(slots[1]);           /* self > hi → hi */
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* Module#include?(mod) — true if mod is included in self or any ancestor
 * (superclasses themselves don't count, only included modules). */
static RESULT korb_m_class_include_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value target = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_CLASS_P(target) || !VAL2CLASS(target)->is_module))   /* a Class (not Module) or non-class → TypeError, like CRuby */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Module)", korb_coerce_name(c, target));
    /* the ancestry, as #ancestors sees it: a module a module included later (two levels down) and the
     * prepended ones count too (CRuby) — the own `included` lists miss both */
    const korb_value cls = KORB_REF_GET(self);
    if (!KORB_CLASS_P(cls) || cls == target) return RESULT_OK(KORB_FALSE);
    KORB_MRO_PEEK(mro, n, cls);   /* pure reads → no GC, no rooting */
    for (int i = 0; i < n; i++) if (mro[i] == target) return RESULT_OK(KORB_TRUE);
    return RESULT_OK(KORB_FALSE);
}
/* Module#include(mod...) / Module#prepend(mod...) — explicit-receiver form (the
 * bare class-body `include`/`prepend` is special-cased in korb_call_impl). */
static RESULT korb_m_class_include(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_do_include(c, slots, KORB_REF_GET(self), a);
}
static RESULT korb_m_class_prepend(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_do_prepend(c, slots, KORB_REF_GET(self), a);
}
/* A constant name must start UPPERCASE.  For a non-ASCII codepoint that means it
 * has a lowercase mapping (Ж / Ἅ yes; é, ж, あ, થ no) — CRuby's rb_enc_isupper. */
void korb_name_error_where(CTX *c, korb_value *slots, korb_value *excp, uint32_t name, korb_value recv);   /* fwd (below) */
/* NameError "wrong constant name X" with #name = :X and #receiver = recv (CRuby's
 * rb_name_err_raise).  The name is interned before anything allocates. */
/* a String name: its #name is a String unless that Symbol already existed (CRuby rb_check_id); the raise itself does not intern it */
static bool korb_wrong_name_as_str(const struct korb_vm *vm, const bool is_str, const char *const nm, const uint32_t len) {
    return is_str && korb_sym_find(vm, nm, len) == UINT32_MAX;
}
static RESULT korb_raise_wrong_const_name(CTX *c, korb_value *slots, korb_value recv, const char *nm, uint32_t len, const bool as_str) {
    if (as_str && len < 256) {   /* a String name that stays a String: do not intern it (a later raise must still see it as new, CRuby rb_check_id) */
        char nb[256]; bool plain = true;
        for (uint32_t k = 0; k < len; k++) { nb[k] = nm[k]; if ((unsigned char)nm[k] >= 0x80 || nm[k] == '\0') plain = false; }
        if (plain) {
            slots[1] = recv;
            RESULT r = korb_raise(c, slots + 2, KORB_E_NAME, 0, "wrong constant name %.*s", (int)len, nb);
            if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) {
                slots[0] = r.value;
                korb_name_error_where(c, slots + 2, &slots[0], korb_intern_lit(c->vm, "@__name", 7), slots[1]);
                const RESULT sr = korb_str_new(c, slots + 2, nb, len);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                slots[2] = sr.value;
                KORB_STR_ENC_SET(slots[2], KORB_ENC_UTF8);
                korb_exc_ivar_set(c, slots + 3, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), slots[2]);
                r.value = slots[0];
            }
            return r;
        }
    }
    const uint32_t sym = korb_intern(c->vm, nm, len);
    const bool has_nul = memchr(nm, '\0', len) != NULL;   /* before any alloc: nm may be a movable String's bytes */
    slots[1] = recv;
    RESULT r = korb_raise(c, slots + 2, KORB_E_NAME, 0, "wrong constant name %s", korb_sym_name(c->vm, sym));
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) {
        slots[0] = r.value;
        if (UNLIKELY(has_nul)) {   /* the C format stopped at the NUL: keep the whole name (CRuby) */
            const uint32_t sl = c->vm->sym_lens[sym];
            char *const mb = malloc(sl + 32);
            if (mb != NULL) {
                memcpy(mb, "wrong constant name ", 20);
                memcpy(mb + 20, korb_sym_name(c->vm, sym), sl);
                const RESULT mr = korb_str_new(c, slots + 2, mb, 20 + sl);
                free(mb);
                if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
                slots[2] = mr.value;
                if (korb_str_bytes_ascii(slots[2])) KORB_STR_ENC_SET(slots[2], KORB_ENC_USASCII);   /* as CRuby's message */
                ARO_STORE(c, VAL2EXC(slots[0]), &VAL2EXC(slots[0])->msg, slots[2]);
            }
        }
        korb_name_error_where(c, slots + 2, &slots[0], sym, slots[1]);
        if (as_str) {   /* a String argument: #name is a String (CRuby), not the Symbol */
            const uint32_t se = c->vm->sym_encs[sym];
            const RESULT sr = korb_str_new(c, slots + 2, korb_sym_name(c->vm, sym), c->vm->sym_lens[sym]);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            slots[2] = sr.value;
            KORB_STR_ENC_SET(slots[2], se == KORB_ENC_USASCII ? KORB_ENC_UTF8 : se);
            korb_exc_ivar_set(c, slots + 3, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), slots[2]);
        }
        r.value = slots[0];
    }
    return r;
}
static bool korb_const_name_head_upper(const char *nm) {
    const unsigned char b = (unsigned char)nm[0];
    if (b < 0x80) return b >= 'A' && b <= 'Z';
    const uint32_t clen = b >= 0xF0 ? 4u : b >= 0xE0 ? 3u : b >= 0xC0 ? 2u : 1u;
    if (clen == 1) return false;                          /* stray continuation byte */
    uint32_t cp = b & (0xFFu >> (clen + 1));
    for (uint32_t i = 1; i < clen; i++) {
        if ((nm[i] & 0xC0) != 0x80) return false;         /* truncated: not a letter */
        cp = (cp << 6) | ((unsigned char)nm[i] & 0x3F);
    }
    return korb_case_cp(cp, 0) != cp ||
           korb_case_multi(cp, korb_case_down_multi, KORB_CASE_DOWN_MULTI_N) != NULL;
}
/* after the head: ASCII alnum / '_' or any non-ASCII character, stepped by the encoding's characters
 * (a Windows-31J trail byte can be '`') */
static bool korb_const_name_rest_ok(struct korb_vm *const vm, const char *const p, const uint32_t len, const uint32_t enc) {
    const bool legacy = enc != KORB_ENC_UTF8 && enc != KORB_ENC_USASCII && enc != KORB_ENC_BINARY;
    uint32_t i = len ? (legacy ? korb_str_char_bytes(vm, enc, (const unsigned char *)p, 0, len) : 1) : 0;
    while (i < len) {
        const unsigned char ch = (unsigned char)p[i];
        if (ch >= 0x80) { i += legacy ? korb_str_char_bytes(vm, enc, (const unsigned char *)p, i, len) : 1; continue; }
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
        i++;
    }
    return true;
}
/* the same in the name's own encoding: a legacy charset's head (ISO-8859-15 Þ, Windows-31J Ａ) is judged as Unicode */
static bool korb_const_name_head_upper_enc(struct korb_vm *const vm, const char *const nm, const uint32_t len, const uint32_t enc) {
    if (len == 0) return false;
    const unsigned char b = (unsigned char)nm[0];
    if (b < 0x80 || enc == KORB_ENC_UTF8 || enc == KORB_ENC_USASCII || enc == KORB_ENC_BINARY ||
        !korb_enc_ascii_compat_idx(vm, enc) || korb_enc_is_utf8_family(vm, enc)) {
        const uint32_t clen = b >= 0xF0 ? 4u : b >= 0xE0 ? 3u : b >= 0xC0 ? 2u : 1u;   /* read no byte past the name */
        return clen <= len && korb_const_name_head_upper(nm);
    }
    const uint32_t cl = korb_str_char_bytes(vm, enc, (const unsigned char *)nm, 0, len);
    char *const u = korb_tc_to_utf8_dup(korb_enc_name_of(vm, enc), (const unsigned char *)nm, cl);
    const bool up = u != NULL && korb_const_name_head_upper(u);
    free(u);
    return up;
}
/* Module#const_set(name, value) — koruby's const table is flat (global), so this
 * defines/overwrites the named constant. Returns the value. */
static RESULT korb_m_class_const_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t id;   /* Symbol/String, or #to_str-coercible */
    { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &id); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    const char *const cname = korb_sym_name(c->vm, id);   /* [A-Z][A-Za-z0-9_]* (or an uppercase non-ASCII head) */
    if (UNLIKELY(!korb_const_name_head_upper_enc(c->vm, cname, c->vm->sym_lens[id], c->vm->sym_encs[id]) ||
                 c->vm->sym_lens[id] != strlen(cname)))   /* a NUL inside: UTF-16 / UTF-32 */
        return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), cname, korb_const_err_len(c->vm, id, cname), !SYMBOL_P(KORB_SLICE_GET(a, 0)));
    if (UNLIKELY(!korb_const_name_rest_ok(c->vm, cname, c->vm->sym_lens[id], c->vm->sym_encs[id])))   /* '=', '?', etc. */
        return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), cname, korb_const_err_len(c->vm, id, cname), !SYMBOL_P(KORB_SLICE_GET(a, 0)));
    if (UNLIKELY(KORB_CLASS_P(KORB_REF_GET(self)) && VAL2CLASS(KORB_REF_GET(self))->is_singleton)) {   /* a frozen object's singleton: the class itself is the receiver */
        const korb_value att = korb_singleton_attached(c, KORB_REF_GET(self));
        if (korb_numeric_singleton_frozen_p(att) || (AROH_IS_GC_OBJECT(att) && (((const AroObjectHeader *)(uintptr_t)att)->flags & KORB_FL_FROZEN) && !korb_ary_cow_p(att)))
            return korb_raise_frozen_at(c, slots, KORB_REF_GET(self), 0);
    }
    { RESULT fr = korb_check_def_frozen(c, slots, KORB_REF_GET(self)); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr; }   /* const_set on a frozen module → FrozenError */
    /* The warning below allocates, so keep BOTH the value and the owner in
     * scanned slots and re-read them afterwards (a bare korb_value goes stale). */
    slots[0] = KORB_SLICE_GET(a, 1);
    slots[1] = KORB_CLASS_P(KORB_REF_GET(self)) ? KORB_REF_GET(self) : KORB_NIL;   /* cowner */
    char wmsg[1024]; size_t wlen = 0;                     /* CRuby warns on reassignment, at the call, after the store */
    if (UNLIKELY(korb_const_index_owned(c->vm, id, slots[1]) != UINT32_MAX)) {
        uint32_t wfs, wln;
        wlen = korb_caller_pos(c, a.p - 3, &wfs, &wln) ? korb_const_redef_msg(c, id, slots[1], korb_sym_name(c->vm, wfs), wln, wmsg, sizeof wmsg)
                                                       : korb_const_redef_msg(c, id, slots[1], NULL, 0, wmsg, sizeof wmsg);
    }
    korb_const_define_owned(c, id, slots[0], slots[1]);   /* libc realloc only → no GC move */
    {   /* Module#const_source_location reports the const_set CALL site (CRuby) */
        uint32_t fsym, cline;
        if (korb_caller_pos(c, a.p - 3, &fsym, &cline)) korb_const_reg_loc(c->vm, id, slots[1], fsym, cline);
    }
    if (UNLIKELY(wlen != 0)) CHECK(korb_warn_emit_r(c, slots + 2, wmsg, wlen));   /* slots[0..1] root value and owner */
    const korb_value owner = KORB_REF_GET(self);              /* re-read: the warning may have moved it */
    if (UNLIKELY(KORB_CLASS_P(owner) && korb_mod_hook_custom(c, owner, korb_intern_lit(c->vm, "const_added", 11)))) {
        slots[1] = KORB_REF_GET(self); slots[2] = ID2SYM(id);   /* slots[0] still roots the value */
        const RESULT hr = korb_send(c, slots + 3, korb_intern_lit(c->vm, "const_added", 11), 0, 1);
        if (UNLIKELY(hr.state != KORB_NORMAL)) return hr;
        return RESULT_OK(slots[0]);
    }
    return RESULT_OK(slots[0]);
}
/* A class variable name must be @@-prefixed; otherwise NameError (CRuby), with
 * #name (the given name verbatim) and #receiver (self) attached. */
static RESULT korb_cvar_name_check(CTX *c, korb_value *slots, uint32_t id, korb_value self, korb_value orig_name) {
    const char *const nm = korb_sym_name(c->vm, id);
    if (LIKELY(nm[0] == '@' && nm[1] == '@' && korb_ident_name_p(c->vm, (const unsigned char *)nm + 2, c->vm->sym_lens[id] - 2, c->vm->sym_encs[id])))
        return RESULT_OK(KORB_NIL);
    slots[0] = self; slots[1] = orig_name;
    RESULT ne = korb_raise(c, slots + 2, KORB_E_NAME, 0, "'%s' is not allowed as a class variable name", nm);
    if (LIKELY(KORB_EXC_P(ne.value))) {
        slots[2] = ne.value;
        korb_ref eref = KORB_REF_AT(&slots[2]);
        korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), slots[1]);
        korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(c->vm, "@__has_recv", 11)), KORB_TRUE);
        korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(c->vm, "@__receiver", 11)), slots[0]);
        ne.value = slots[2];
    }
    return ne;
}
/* CRuby's cvar_front_klass: the singleton of a Class/Module answers for the class itself */
static korb_value korb_cvar_front(CTX *c, const korb_value cls) {
    if (!KORB_CLASS_P(cls) || !VAL2CLASS(cls)->is_singleton) return cls;
    const korb_value att = korb_singleton_attached_vm(c->vm, cls);
    return (KORB_CLASS_P(att) && !VAL2CLASS(att)->is_singleton) ? att : cls;   /* a singleton of a singleton has no front (CRuby: []) */
}
/* Module#class_variable_get(name) — name is :@@x / "@@x" (koruby keys cvars by
 * the full @@-prefixed symbol); searches self + ancestors, NameError if absent. */
static RESULT korb_m_class_cvar_get(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t id;   /* Symbol/String, or #to_str-coercible */
    { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &id); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    const korb_ref msg_self = self;   /* the receiver the NameError names (the front below only decides where to look) */
    {   /* a Class/Module's singleton reads its own, then the attached one's class variables */
        const int32_t oi = korb_cvar_own_index(KORB_REF_GET(self), ID2SYM(id));
        if (oi >= 0) return RESULT_OK(korb_hash_pairs(VAL2HASH(VAL2CLASS(KORB_REF_GET(self))->cvars))[2 * oi + 1]);
        const korb_value fr = korb_cvar_front(c, KORB_REF_GET(self));
        if (UNLIKELY(fr != KORB_REF_GET(self))) { slots[0] = fr; self = KORB_REF_AT(&slots[0]); slots++; }
    }
    { RESULT r = korb_cvar_name_check(c, slots, id, KORB_REF_GET(self), KORB_SLICE_GET(a, 0)); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    const korb_value cls = KORB_REF_GET(self);
    int32_t idx = -1;
    korb_value front = KORB_NIL;
    const korb_value owner = KORB_CLASS_P(cls) ? korb_cvar_owner_top(cls, ID2SYM(id), &idx, &front) : KORB_NIL;
    if (owner != KORB_NIL) CHECK(korb_cvar_check_overtaken(c, slots, front, owner, id));
    if (owner == KORB_NIL) {
        char cnb[192];
        const char *cn = cnb;
        const bool cls_p = KORB_CLASS_P(cls);             /* tested before #name: cls may be stale after it */
        if (cls_p) cn = korb_cvar_msg_class_name(c, slots, KORB_REF_GET(msg_self), cnb, sizeof cnb);
        else       snprintf(cnb, sizeof cnb, "%s", korb_type_name(cls));
        slots[0] = cls_p ? KORB_REF_GET(self) : cls;      /* root the class across raise + ivar_set (#name may have moved it) */
        RESULT ne = korb_raise(c, slots + 1, KORB_E_NAME, 0, "uninitialized class variable %s in %s",
                          korb_sym_name(c->vm, id), cn);
        if (LIKELY(KORB_EXC_P(ne.value))) {               /* NameError#name → :@@x, #receiver → the class */
            slots[1] = ne.value;
            korb_ref eref = KORB_REF_AT(&slots[1]);
            korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), ID2SYM(id));
            korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(c->vm, "@__has_recv", 11)), KORB_TRUE);
            korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(c->vm, "@__receiver", 11)), slots[0]);
            ne.value = slots[1];
        }
        return ne;
    }
    return RESULT_OK(korb_hash_pairs(VAL2HASH(VAL2CLASS(owner)->cvars))[2 * idx + 1]);
}
/* Module#class_variable_set(name, val) — set on the defining ancestor if one
 * exists, else on the receiver (matches CRuby's rb_cvar_set). */
static RESULT korb_m_class_cvar_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t id;   /* Symbol/String, or #to_str-coercible */
    { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &id); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    { RESULT r = korb_cvar_name_check(c, slots, id, KORB_REF_GET(self), KORB_SLICE_GET(a, 0)); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    const korb_value cls = KORB_REF_GET(self);
    if (UNLIKELY(!KORB_CLASS_P(cls)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "not a class/module");
    return korb_cvar_set(c, slots, cls, KORB_UNDEF, id, KORB_SLICE_GET(a, 1));   /* explicit receiver: cref = cls */
}
static RESULT korb_m_hash_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd (hash.c) */
/* Module#remove_class_variable(name) → removes the class variable from self
 * (not ancestors) and returns its value; NameError if not defined on self. */
static RESULT korb_m_class_remove_cvar(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t id;   /* Symbol/String, or #to_str-coercible */
    { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &id); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    { RESULT r = korb_cvar_name_check(c, slots, id, KORB_REF_GET(self), KORB_SLICE_GET(a, 0)); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    { RESULT fr = korb_check_cvar_frozen(c, slots, KORB_REF_GET(self)); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr; }
    const korb_value cls = KORB_REF_GET(self);
    if (UNLIKELY(!KORB_CLASS_P(cls))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not a class/module");
    const korb_value cvars = VAL2CLASS(cls)->cvars;
    if (!KORB_HASH_P(cvars) || korb_hash_find(VAL2HASH(cvars), ID2SYM(id)) < 0) {
        const korb_value fr = korb_cvar_front(c, cls);   /* a singleton also sees the attached one's */
        char cname[256];
        if (fr != cls) {   /* a class's singleton: "#<Class:Foo>" */
            char an[240]; korb_class_desc_into(c, fr, an, sizeof an);
            snprintf(cname, sizeof cname, "#<Class:%s>", an);
        } else {
            korb_class_desc_into(c, cls, cname, sizeof cname);
        }
        int32_t idx = -1;
        const bool inherited = korb_cvar_own_index(fr, ID2SYM(id)) >= 0 || korb_cvar_owner(fr, ID2SYM(id), &idx) != KORB_NIL;
        return korb_raise(c, slots, KORB_E_NAME, 0, inherited ? "cannot remove %s for %s" : "class variable %s not defined for %s",
                          korb_sym_name(c->vm, id), cname);
    }
    slots[0] = cvars;
    slots[1] = ID2SYM(id);
    c->vm->cvar_serial++;   /* node_cvar_get's caches hold positions in this hash */
    return korb_m_hash_delete(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1), NULL, NULL, NULL);
}
/* Module#class_variable_defined?(name) → true if defined on self or an ancestor. */
static RESULT korb_m_class_cvar_defined(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t id;   /* Symbol/String, or #to_str-coercible */
    { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &id); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    {   /* a Class/Module's singleton reads its own, then the attached one's class variables */
        if (korb_cvar_own_index(KORB_REF_GET(self), ID2SYM(id)) >= 0) return RESULT_OK(KORB_TRUE);
        const korb_value fr = korb_cvar_front(c, KORB_REF_GET(self));
        if (UNLIKELY(fr != KORB_REF_GET(self))) { slots[0] = fr; self = KORB_REF_AT(&slots[0]); slots++; }
    }
    { RESULT r = korb_cvar_name_check(c, slots, id, KORB_REF_GET(self), KORB_SLICE_GET(a, 0)); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    const korb_value cls = KORB_REF_GET(self);
    int32_t idx = -1;
    const korb_value owner = KORB_CLASS_P(cls) ? korb_cvar_owner(cls, ID2SYM(id), &idx) : KORB_NIL;
    return RESULT_OK(owner != KORB_NIL ? KORB_TRUE : KORB_FALSE);
}
/* Module#class_variables(inherit = true) → symbols of the class variables of
 * self (and ancestors unless inherit is false), each listed once. */
static RESULT korb_m_class_cvars(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    {   /* a Class/Module's singleton: its own, then (inherit) the attached one's */
        const korb_value fr = korb_cvar_front(c, KORB_REF_GET(self));
        if (UNLIKELY(fr != KORB_REF_GET(self))) {
            const bool inh = (KORB_SLICE_LEN(a) < 1) || KORB_TRUTHY(KORB_SLICE_GET(a, 0));
            slots[0] = fr;
            slots[1] = inh ? UNWRAP(korb_m_class_cvars(c, slots + 2, KORB_REF_AT(&slots[0]), a)) : UNWRAP(korb_ary_new(c, slots + 2, 0));
            slots[2] = UNWRAP(korb_ary_new(c, slots + 3, 4));
            for (uint32_t i = 0; KORB_HASH_P(VAL2CLASS(KORB_REF_GET(self))->cvars) && i < VAL2HASH(VAL2CLASS(KORB_REF_GET(self))->cvars)->len; i++)
                CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), korb_hash_pairs(VAL2HASH(VAL2CLASS(KORB_REF_GET(self))->cvars))[2 * i]));
            for (uint32_t i = 0; i < VAL2ARY(slots[1])->len; i++) {
                const korb_value k = korb_ary_ptr(VAL2ARY(slots[1]))[i];
                bool dup = false;
                for (uint32_t j = 0; j < VAL2ARY(slots[2])->len && !dup; j++) dup = korb_ary_ptr(VAL2ARY(slots[2]))[j] == k;
                if (!dup) CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), k));
            }
            return RESULT_OK(slots[2]);
        }
    }
    const bool inherit = (KORB_SLICE_LEN(a) < 1) || KORB_TRUTHY(KORB_SLICE_GET(a, 0));
    /* inherited: every ancestor, included modules too (CRuby), in MRO order */
    slots[3] = KORB_NIL;
    if (inherit) {
        slots[4] = KORB_REF_GET(self);
        slots[3] = UNWRAP(korb_send(c, slots + 5, korb_intern_lit(c->vm, "ancestors", 9), 0, 0));
        if (!KORB_ARRAY_P(slots[3])) slots[3] = KORB_NIL;
    }
    slots[0] = UNWRAP(korb_ary_new(c, slots + 4, 8));   /* result (rooted at slots[0]) */
    slots[1] = KORB_ARRAY_P(slots[3]) ? (VAL2ARY(slots[3])->len ? korb_ary_ptr(VAL2ARY(slots[3]))[0] : KORB_NIL)
                                      : KORB_REF_GET(self);   /* current class (rooted; push may move it) */
    uint32_t ai = 0;
    while (KORB_CLASS_P(slots[1])) {
        /* re-derive the cvars hash from the rooted class each iteration: a push
         * below may GC/move both the class and its hash. len never shrinks, so a
         * plain index walk is stable; keys are immediate Symbols (no rooting). */
        for (uint32_t i = 0; VAL2CLASS(slots[1])->cvars != KORB_NIL && i < VAL2HASH(VAL2CLASS(slots[1])->cvars)->len; i++) {
            const korb_value key = korb_hash_pairs(VAL2HASH(VAL2CLASS(slots[1])->cvars))[2 * i];
            if (VAL2CLASS(slots[1])->serial <= c->vm->boot_class_serial && SYMBOL_P(key)) {
                const char *const nm = korb_sym_name(c->vm, SYM2ID(key));   /* the prelude's own @@__ state */
                if (nm != NULL && strncmp(nm, "@@__", 4) == 0) continue;
            }
            bool dup = false;                            /* de-dup across ancestors */
            for (uint32_t j = 0; j < VAL2ARY(slots[0])->len; j++)
                if (korb_ary_ptr(VAL2ARY(slots[0]))[j] == key) { dup = true; break; }
            if (!dup) CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[0]), key));
        }
        if (!KORB_ARRAY_P(slots[3])) break;
        ai++;
        slots[1] = ai < VAL2ARY(slots[3])->len ? korb_ary_ptr(VAL2ARY(slots[3]))[ai] : KORB_NIL;
    }
    return RESULT_OK(slots[0]);
}
/* Module#remove_method(sym...) — drop the named method(s) from THIS class (a
 * sentinel mid retires the slot; lookup then falls through to ancestors). Raises
 * NameError if a name isn't defined on the class itself. */
static RESULT korb_m_class_remove_method(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value cls = KORB_REF_GET(self);
    if (UNLIKELY(!KORB_CLASS_P(cls))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not a class/module");
    for (uint32_t ai = 0; ai < KORB_SLICE_LEN(a); ai++) {
        uint32_t mid;   /* Symbol/String, or #to_str-coercible — checked BEFORE frozen-ness (CRuby order) */
        { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, ai), &mid); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
        { RESULT fr = korb_check_def_frozen(c, slots, KORB_REF_GET(self)); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr; }
        if (UNLIKELY(mid == c->vm->mid_object_id || mid == c->vm->mid___id__ || mid == c->vm->mid___send__ || mid == c->vm->mid_initialize))
            CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "removing '%s' may cause serious problems", korb_sym_name(c->vm, mid)));   /* before the lookup (CRuby) */
        {   /* the performance warning (Warning#warn may use the very op being removed) comes before the table changes, as in CRuby */
            const KorbClass *const k0 = VAL2CLASS(KORB_REF_GET(self));
            bool has = false;
            for (uint32_t i = 0; i < k0->method_cnt && !has; i++) has = k0->methods[i]->mid == mid;
            if (has) {
                slots[0] = KORB_REF_GET(self);
                korb_check_basic_op_redef(c, slots[0], mid);   /* removing Hash#empty? is a redefinition too (CRuby warns) */
                korb_perf_warn_flush_link(c, slots + 1, a.p + KORB_FLINK_OFF);
            }
        }
        KorbClass *const k = VAL2CLASS(KORB_REF_GET(self));   /* re-read: the coercion / the warning may have GC-moved the class */
        bool found = false;
        for (uint32_t i = 0; i < k->method_cnt; i++)
            if (k->methods[i]->mid == mid) {
                if (k->methods[i]->kind == KORB_METHOD_UNDEF) break;   /* an undef tombstone is "not defined" (CRuby) */
                if (UNLIKELY(korb_reflect_owner_class_p(c, KORB_REF_GET(self))) && korb_method_boot_p(k->methods[i]) &&
                    korb_reflect_owner(c, KORB_REF_GET(self), mid) != KORB_NIL) break;   /* koruby's own fast-path copy (Float#nonzero?): CRuby defines it in an ancestor, so not defined here */
                k->methods[i]->mid = UINT32_MAX; found = true; korb_mtab_reindex(k); break;
            }
        if (!found) {
            char cnm[1024];
            const korb_value rt = korb_refinement_target(c->vm, KORB_REF_GET(self));
            if (KORB_CLASS_P(rt)) {                       /* "#<refinement:A@R>" */
                char tn[400], on[400];
                korb_desc_inspect(c, rt, tn, sizeof tn);
                korb_desc_inspect(c, korb_class_ivar_get(KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__refine_owner", 15))), on, sizeof on);
                snprintf(cnm, sizeof cnm, "#<refinement:%s@%s>", tn, on);
            } else korb_class_desc_into(c, KORB_REF_GET(self), cnm, sizeof cnm);
            return korb_raise(c, slots, KORB_E_NAME, 0, "method '%s' not defined in %s", korb_sym_msg_name(c->vm, mid), cnm);
        }
        korb_caches_flush(c->vm);
        if (UNLIKELY(c->vm->vis_clone_cnt != 0)) korb_vis_clones_resync(c->vm, mid);   /* a clone of it falls back to the next one up */
        slots[0] = KORB_REF_GET(self);         /* the hook is Ruby code: re-root the class */
        CHECK(korb_fire_def_hook(c, slots + 1, slots[0], mid, "method_removed", 14));
    }
    korb_caches_flush(c->vm);                     /* method table changed → flush caches */
    return RESULT_OK(KORB_REF_GET(self));
}
/* Module#undef_method(sym...) — prevent the named method(s) from this class.
 * Approximated as remove-if-present (no inherited-block marker); a name absent
 * from this class is tolerated so it doesn't re-block the file. */
/* The class name CRuby's undef/print_undef reports: the singleton class of a
 * class/module is named by that class ("String"), anything else by its #to_s. */
static void korb_undef_class_desc(CTX *c, korb_value cls, char *out, size_t outsz) {
    korb_value named = cls;
    if (VAL2CLASS(cls)->is_singleton) {
        const korb_value att = korb_sklass_attached(c->vm, cls);
        if (KORB_CLASS_P(att)) named = att;
    }
    char *b = NULL; size_t sz = 0;
    FILE *ms = open_memstream(&b, &sz);
    if (ms) { korb_fprint_class_tostr(c, ms, named); fclose(ms); }
    snprintf(out, outsz, "%s", b ? b : "");
    free(b);
}
/* One `undef_method` / `undef` name: NameError when the name exists nowhere,
 * else an undef tombstone on `cls` plus the method_undefined hook.  `slots[0]`
 * and up are used as scratch. */
RESULT korb_undef_one_link(CTX *c, korb_value *slots, korb_value cls, uint32_t mid, const korb_value *link);   /* below */
RESULT
korb_undef_one(CTX *c, korb_value *slots, korb_value cls, uint32_t mid)
{
    return korb_undef_one_link(c, slots, cls, mid, NULL);
}
RESULT
korb_undef_one_link(CTX *c, korb_value *slots, korb_value cls, uint32_t mid, const korb_value *const link)
{
    {
        slots[0] = cls;                               /* the frozen check may warn (Ruby) */
        { RESULT fr = korb_check_def_frozen(c, slots + 1, slots[0]); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr; }    /* undef on a frozen class → FrozenError (even for a missing name; a singleton names its object) */
        cls = slots[0];
        KorbClass *const k = VAL2CLASS(cls);
        korb_value mdef = KORB_NIL;                         /* NameError only when the method exists nowhere (self/ancestors/global/Object/intrinsic) */
        const korb_value rtgt = k->is_module ? korb_class_ivar_get(cls, ID2SYM(korb_intern_lit(c->vm, "@__refine_target", 16))) : KORB_NIL;
        if (UNLIKELY(korb_class_find_method(cls, mid, &mdef) == NULL) &&
            !(KORB_CLASS_P(rtgt) && korb_class_find_method(rtgt, mid, NULL) != NULL &&
              !korb_own_undef_p(k, mid))) {   /* a refinement undefs the refined class's, once */
            const korb_value objc = korb_builtin_class_obj(c->vm, KORB_C_OBJECT);
            const bool on_object = KORB_CLASS_P(objc) && korb_class_find_method(objc, mid, NULL) != NULL;
            const char *const nm = korb_sym_name(c->vm, mid);
            /* send / __send__ / public_send / new are special-dispatched, so they
             * are in no method table — `undef :send` must still be allowed
             * (rspec-core's OutputWrapper spec does exactly that). */
            const bool intrinsic = !strcmp(nm, "to_s") || !strcmp(nm, "inspect") || !strcmp(nm, "!~") ||
                                   !strcmp(nm, "<=>") || !strcmp(nm, "!") || !strcmp(nm, "!=") ||
                                   korb_universal_send_p(c->vm, mid) || mid == c->vm->mid_new;
            if (!on_object && !intrinsic)
            {   char cnm[1024]; korb_undef_class_desc(c, cls, cnm, sizeof cnm);
                return korb_raise(c, slots, KORB_E_NAME, 0, "undefined method '%s' for %s '%s'",
                                  korb_sym_msg_name(c->vm, mid), k->is_module ? "module" : "class", cnm); }
        }
        slots[0] = cls;                              /* the warning is Ruby code (Warning#warn): root the class */
        korb_warn_serious_link(c, slots + 1, mid, true, link);   /* undef_method: at its caller */
        korb_check_basic_op_redef(c, slots[0], mid);   /* `undef -` on Integer is the redefinition CRuby warns about, before the table changes (Warning#warn may use the op) */
        if (UNLIKELY(c->vm->perf_warn_mid != 0)) {   /* at the `undef` node's staged link, or undef_method's caller */
            if (link != NULL) korb_perf_warn_flush_link(c, slots + 1, link);
            else korb_perf_warn_flush(c, slots + 1, true);
        }
        korb_class_undef_slot(c->vm, VAL2CLASS(slots[0]), slots[0], mid);   /* re-read: the warns may have moved it */
        korb_caches_flush(c->vm);
        if (UNLIKELY(c->vm->vis_clone_cnt != 0)) korb_vis_clones_resync(c->vm, mid);   /* a clone of it loses its source */
    }
    CHECK(korb_fire_def_hook(c, slots + 1, slots[0], mid, "method_undefined", 16));   /* the hook is Ruby code too */
    return RESULT_OK(KORB_NIL);
}

static RESULT korb_m_class_undef_method(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(!KORB_CLASS_P(KORB_REF_GET(self)))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not a class/module");
    for (uint32_t ai = 0; ai < KORB_SLICE_LEN(a); ai++) {
        uint32_t mid;                                 /* Symbol/String, or #to_str-coercible (bad type is checked before frozen-ness, CRuby order) */
        { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, ai), &mid); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
        const korb_value cls = KORB_REF_GET(self);        /* re-read: the coercion may have GC-moved the class */
        CHECK(korb_undef_one_link(c, slots, cls, mid, a.p + KORB_FLINK_OFF));
    }
    korb_caches_flush(c->vm);
    return RESULT_OK(KORB_REF_GET(self));
}
/* Module#undefined_instance_methods — the class's own undef tombstones. */
static RESULT korb_m_class_undefined_imethods(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 4));
    const korb_ref res = KORB_REF_AT(&slots[0]);
    if (!KORB_CLASS_P(KORB_REF_GET(self))) return RESULT_OK(KORB_REF_GET(res));
    const uint32_t n = VAL2CLASS(KORB_REF_GET(self))->method_cnt;
    for (uint32_t i = 0; i < n; i++) {
        const struct korb_method *const m = VAL2CLASS(KORB_REF_GET(self))->methods[i];   /* entries are immortal */
        if (m->kind == KORB_METHOD_UNDEF) CHECK(korb_ary_push_val(c, slots + 1, res, ID2SYM(m->mid)));
    }
    return RESULT_OK(KORB_REF_GET(res));
}
/* A public method CRuby defines on `cls` itself that koruby serves from an ancestor or a dispatch special case:
 * the own-table (Float#eql?, Rational#hash, Numeric#<=>) and the universal sends (Kernel#send / #public_send, BasicObject#__send__). */
static bool korb_reflect_own_public_p(struct korb_vm *const vm, const korb_value cls, const uint32_t mid) {
    if (!KORB_CLASS_P(cls) || VAL2CLASS(cls)->name_sym == 0) return false;
    if (korb_universal_send_p(vm, mid)) {
        const korb_value own = korb_const_get(vm, korb_intern_lit(vm, mid == vm->mid___send__ ? "BasicObject" : "Kernel", mid == vm->mid___send__ ? 11 : 6));
        return own == cls && !korb_method_undefed_p(vm, cls, mid);
    }
    const char *const kn = korb_sym_name(vm, VAL2CLASS(cls)->name_sym);
    const char *const mn = korb_sym_name(vm, mid);
    for (size_t i = 0; i < sizeof korb_reflect_own_tab / sizeof korb_reflect_own_tab[0]; i++)
        if (strcmp(korb_reflect_own_tab[i].klass, kn) == 0 && strcmp(korb_reflect_own_tab[i].mid, mn) == 0)
            return korb_const_get(vm, korb_intern(vm, kn, strlen(kn))) == cls;
    return false;
}
/* Module#method_defined?(sym|str[, inherit]) — true if an instance method by
 * that name is defined on the class / its ancestors (koruby doesn't track
 * visibility, so any defined method counts; public_method_defined? aliases it). */
/* want: -1 = method_defined? (public or protected, not private); 0/1/2 = exact. */
static RESULT korb_method_defined_vis(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int want) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, want < 0 ? 3 : 2);   /* CRuby: method_defined? alone takes 1..3 */
    uint32_t mid;                                        /* Symbol/String, or #to_str-coercible */
    { RESULT r = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &mid); if (UNLIKELY(r.state != KORB_NORMAL)) return r; }
    const korb_value cls = KORB_REF_GET(self);
    /* Optional 2nd arg `inherit` (default true): when false, search only the
     * class's own method table — ignoring superclasses AND included/prepended
     * modules (CRuby semantics). */
    const bool inherit = (KORB_SLICE_LEN(a) < 2) || KORB_TRUTHY(KORB_SLICE_GET(a, 1));
    const bool any_vis = want < 0 && KORB_SLICE_LEN(a) >= 3 && KORB_TRUTHY(KORB_SLICE_GET(a, 2));   /* 4.1: private too */
    if (!inherit) {
        if (!KORB_CLASS_P(cls)) return RESULT_OK(KORB_FALSE);
        const KorbClass *const k = VAL2CLASS(cls);
        for (uint32_t j = 0; j < k->method_cnt; j++) {
            const struct korb_method *const om = k->methods[j];
            if (om->mid != mid) continue;
            if (om->kind == KORB_METHOD_UNDEF) return RESULT_OK(KORB_FALSE);
            if (UNLIKELY(korb_reflect_owner_class_p(c, cls)) && korb_method_boot_p(om) &&
                korb_reflect_owner(c, cls, mid) != KORB_NIL) return RESULT_OK(KORB_FALSE);   /* koruby's own fast-path copy: CRuby defines it in an ancestor */
            const bool ok = (want < 0) ? (any_vis || om->visibility != 1) : (om->visibility == want);
            return RESULT_OK(ok ? KORB_TRUE : KORB_FALSE);
        }
        if (cls == korb_builtin_class_obj(c->vm, KORB_C_CLASS) && mid == korb_intern_lit(c->vm, "new", 3))
            return RESULT_OK((want <= 0) ? KORB_TRUE : KORB_FALSE);   /* Class#new: public, no table entry */
        if (want <= 0 && korb_reflect_own_public_p(c->vm, cls, mid)) return RESULT_OK(KORB_TRUE);   /* CRuby defines it on this class, koruby inherits it (the listing says so too) */
        return RESULT_OK(KORB_FALSE);
    }
    korb_value mdef = KORB_NIL;
    const struct korb_method *me = KORB_CLASS_P(cls) ? korb_class_find_method(cls, mid, &mdef) : NULL;
    if (me == NULL && KORB_CLASS_P(cls) && mid == korb_intern_lit(c->vm, "new", 3) &&
        korb_class_le(cls, korb_builtin_class_obj(c->vm, KORB_C_CLASS)) && !korb_method_undefed_p(c->vm, cls, mid))
        return RESULT_OK((want <= 0) ? KORB_TRUE : KORB_FALSE);       /* Class#new (and metaclasses inherit it) */
    if (me == NULL) {
        const bool bsend = mid == c->vm->mid___send__;
        const korb_value own = korb_const_get(c->vm, bsend ? korb_intern_lit(c->vm, "BasicObject", 11) : korb_intern_lit(c->vm, "Kernel", 6));
        if (KORB_CLASS_P(cls) && KORB_CLASS_P(own) && cls != own && !korb_class_has_ancestor(cls, own))
            return RESULT_OK(KORB_FALSE);                        /* a plain module: no Kernel methods */
        /* send / __send__ / public_send have no table entry (dispatch special
         * cases) but are public instance methods of every object in CRuby. */
        if (korb_universal_send_p(c->vm, mid) && !korb_method_undefed_p(c->vm, cls, mid))
            return RESULT_OK((want <= 0) ? KORB_TRUE : KORB_FALSE);
        return RESULT_OK(KORB_FALSE);
    }
    const bool ok = (want < 0) ? (any_vis || me->visibility != 1) : (me->visibility == want);
    return RESULT_OK(ok ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_class_method_defined(CTX *c, korb_value *slots, korb_ref self, korb_slice a)           { return korb_method_defined_vis(c, slots, self, a, -1); }
static RESULT korb_m_class_public_method_defined(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { return korb_method_defined_vis(c, slots, self, a, 0); }
static RESULT korb_m_class_private_method_defined(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_method_defined_vis(c, slots, self, a, 1); }
static RESULT korb_m_class_protected_method_defined(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_method_defined_vis(c, slots, self, a, 2); }
/* Module#const_get(sym|str) — consts are a flat (global) table here, so the
 * receiver's namespace is ignored; rightmost name resolves. */
/* a valid constant name: [A-Z][A-Za-z0-9_]* */
static bool korb_valid_const_name(struct korb_vm *const vm, const char *p, uint32_t len, const uint32_t enc) {
    if (len == 0) return false;
    const unsigned char b = (unsigned char)p[0];
    if (b < 0x80) { if (!(b >= 'A' && b <= 'Z')) return false; }
    else if (enc != KORB_ENC_UTF8 && enc != KORB_ENC_USASCII) {   /* a legacy charset: its own character */
        if (!korb_const_name_head_upper_enc(vm, p, len, enc)) return false;
    } else {                                               /* an uppercase non-ASCII letter (:Ω, :Màxim's head is ASCII) */
        const uint32_t clen = b >= 0xF0 ? 4u : b >= 0xE0 ? 3u : b >= 0xC0 ? 2u : 1u;
        if (clen > len || !korb_const_name_head_upper(p)) return false;
    }
    if (!korb_const_name_rest_ok(vm, p, len, enc)) return false;   /* non-ASCII allowed: CRuby permits unicode identifier chars */
    return true;
}
/* Module#__lexical_parent (private) — the class/module this one was defined
 * inside, nil at top level.  The prelude's autoload lookup walks it: a bare
 * constant is searched in the lexical scopes before the ancestors. */
static RESULT korb_m_mod_lexical_parent(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    const korb_value k = KORB_REF_GET(self);
    if (!KORB_CLASS_P(k)) return RESULT_OK(KORB_NIL);
    const korb_value e = VAL2CLASS(k)->enclosing;
    return RESULT_OK(KORB_CLASS_P(e) ? e : KORB_NIL);
}
/* Module#const_source_location(name, inherit = true) — [file, line] where the
 * constant was assigned, [] for one defined in C (no position recorded), nil
 * when the constant is not defined at all. */
static const struct korb_ald *korb_autoload_busy_other(const struct korb_vm *vm, korb_value owner, uint32_t name);   /* fwd */
static RESULT korb_m_mod_const_source_location(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    struct korb_vm *const vm = c->vm;
    korb_value name = KORB_SLICE_GET(a, 0);
    const bool inherit = !(KORB_SLICE_LEN(a) >= 2 && !KORB_TRUTHY(KORB_SLICE_GET(a, 1)));
    if (!SYMBOL_P(name) && !KORB_STRING_P(name)) {          /* #to_str, else TypeError */
        const uint32_t to_str = korb_intern_lit(vm, "to_str", 6);
        if (!KORB_OBJECT_P(name) || !korb_responds_to(c, name, to_str))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, name));
        slots[0] = name;
        const RESULT r = korb_send(c, slots + 1, to_str, 0, 0);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");   /* nil too */
        name = r.value;
    }
    const char *nm; uint32_t nlen;
    if (SYMBOL_P(name)) { nm = korb_sym_name(vm, SYM2ID(name)); nlen = (uint32_t)strlen(nm); }
    else { const KorbString *const ns = VAL2STR(name); nm = korb_str_ptr(ns); nlen = ns->len; }
    const uint32_t nenc = SYMBOL_P(name) ? vm->sym_encs[SYM2ID(name)] : KORB_STR_ENC(name);
    /* a String name may be scoped ("A::B" / "::Top"): walk to the owner of the
     * final segment and answer for that one */
    korb_value scope = KORB_REF_GET(self);
    if (!SYMBOL_P(name)) {
        if (UNLIKELY(nlen >= 2 && nm[nlen - 2] == ':' && nm[nlen - 1] == ':'))      /* "Kid::" / "::": the whole name is wrong */
            return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), nm, nlen, !SYMBOL_P(name));
        if (nlen >= 2 && nm[0] == ':' && nm[1] == ':') { nm += 2; nlen -= 2; scope = KORB_NIL; }
        for (;;) {
            uint32_t sep = 0;
            while (sep + 1 < nlen && !(nm[sep] == ':' && nm[sep + 1] == ':')) sep++;
            if (sep + 1 >= nlen) break;                    /* last segment */
            if (UNLIKELY(!korb_valid_const_name(vm, nm, sep, nenc)))
                return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), nm, sep, korb_wrong_name_as_str(vm, !SYMBOL_P(name), nm, sep));
            const uint32_t ssym = korb_intern_enc(vm, nm, sep, nenc);
            /* a leading segment resolves as rb_const_get(_at) does: autoload, const_missing,
             * NameError "uninitialized constant X::Inner" (CRuby) */
            const uint32_t off = (uint32_t)(nm - korb_str_ptr(VAL2STR(name)));
            slots[0] = name;                               /* rooted: const_get may run Ruby and move it */
            slots[1] = KORB_CLASS_P(scope) ? scope : korb_builtin_class_obj(vm, KORB_C_OBJECT);
            slots[2] = ID2SYM(ssym); slots[3] = inherit ? KORB_TRUE : KORB_FALSE;
            const RESULT gr = korb_send(c, slots + 4, korb_intern_lit(vm, "const_get", 9), 0, 2);
            if (UNLIKELY(gr.state != KORB_NORMAL)) return gr;
            scope = gr.value;
            name = slots[0];
            nm = korb_str_ptr(VAL2STR(name)) + off;
            nm += sep + 2; nlen -= sep + 2;
            if (UNLIKELY(!KORB_CLASS_P(scope))) {         /* `Math::PI::Foo` (CRuby) */
                const char *const whole = SYMBOL_P(name) ? korb_sym_name(vm, SYM2ID(name)) : korb_str_ptr(VAL2STR(name));
                const int wl = SYMBOL_P(name) ? (int)strlen(whole) : (int)VAL2STR(name)->len;
                return korb_raise(c, slots, KORB_E_TYPE, 0, "%.*s does not refer to class/module", wl, whole);
            }
        }
    }
    if (UNLIKELY(!korb_valid_const_name(vm, nm, nlen, nenc)))
        return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), nm, nlen, (nlen == 0 ? !SYMBOL_P(name) : korb_wrong_name_as_str(vm, !SYMBOL_P(name), nm, nlen)));
    const uint32_t sym = SYMBOL_P(name) ? SYM2ID(name) : korb_intern_enc(vm, nm, nlen, nenc);
    const korb_value owner = scope;
    uint32_t idx = korb_const_index_owned(vm, sym, owner);
    korb_value loc_owner = owner;
    if (idx == UINT32_MAX && inherit) {
        idx = korb_const_in_ancestry(vm, owner, sym);
        if (idx != UINT32_MAX) loc_owner = vm->const_owners[idx];
        else {                                             /* top-level (owner nil) constants */
            idx = korb_const_index_owned(vm, sym, KORB_NIL);
            if (idx != UINT32_MAX) loc_owner = KORB_NIL;
        }
    }
    if (idx == UINT32_MAX && !korb_autoload_registered_p(c, owner, sym)) {
        /* mid-autoload (the file is running, so its feature already counts as loaded): still the registration */
        const korb_value t = KORB_CLASS_P(owner) ? korb_ivar_get(c, owner, ID2SYM(vm->mid_autoloads)) : KORB_NIL;
        if (!KORB_HASH_P(t) || korb_hash_find(VAL2HASH(t), ID2SYM(sym)) < 0) return RESULT_OK(KORB_NIL);
    }
    uint32_t fsym = 0, line = 0;
    /* read the table BEFORE allocating: loc_owner is a bare C local, so the
     * array below would leave it pointing at the pre-GC copy of the module */
    bool have_loc = korb_const_get_loc(vm, sym, loc_owner, &fsym, &line);
    if (UNLIKELY(vm->ald_n != 0)) {                   /* another thread is autoloading it: still the registration */
        const struct korb_ald *const r = korb_autoload_busy_other(vm, loc_owner, sym);
        if (r) { have_loc = r->reg_loc; fsym = r->reg_fsym; line = r->reg_line; }
    }
    if (!have_loc || strncmp(korb_sym_name(vm, fsym), KORUBY_LIB_DIR "/", sizeof(KORUBY_LIB_DIR)) == 0) {
        slots[0] = vm->kernel_mod;                   /* an extension's C constant in CRuby: its .so (Kernel.__ext_const_loc) */
        slots[1] = KORB_CLASS_P(loc_owner) ? loc_owner : KORB_NIL;
        slots[2] = ID2SYM(sym);
        slots[3] = have_loc ? UNWRAP(korb_str_new(c, slots + 3, korb_sym_name(vm, fsym), (uint32_t)strlen(korb_sym_name(vm, fsym)))) : KORB_NIL;
        const RESULT er = korb_send(c, slots + 4, korb_intern_lit(vm, "__ext_const_loc", 15), 0, 3);
        if (UNLIKELY(er.state != KORB_NORMAL) || KORB_ARRAY_P(er.value)) return er;
    }
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 2));
    if (!have_loc) return RESULT_OK(slots[0]);   /* defined in C → [] */
    const char *const f = korb_sym_name(vm, fsym);
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, f, (uint32_t)strlen(f)));
    CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), slots[1]));
    /* the table holds uint32_t; eval(str, file, -7) stores a negative line, so
     * widen through int32_t or it comes back as 4.29e9 (same as source_location) */
    CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), LONG2FIX((korb_sword_t)(int32_t)line)));
    return RESULT_OK(slots[0]);
}
/* The autoload of owner::name being run by ANOTHER thread, or NULL. */
static const struct korb_ald *korb_autoload_busy_other(const struct korb_vm *const vm, korb_value owner, const uint32_t name)
{
    if (owner == KORB_NIL) owner = korb_builtin_class_obj(vm, KORB_C_OBJECT);   /* a top-level constant is Object's */
    if (!KORB_CLASS_P(owner)) return NULL;
    const uint32_t ser = VAL2CLASS(owner)->serial;
    for (uint32_t i = vm->ald_n; i-- > 0; )
        if (vm->ald[i].owner_serial == ser && vm->ald[i].name == name)
            return vm->ald[i].th != vm->cur_thread ? &vm->ald[i] : NULL;
    return NULL;
}
bool korb_autoload_busy_other_p(const struct korb_vm *const vm, const korb_value owner, const uint32_t name) {
    return korb_autoload_busy_other(vm, owner, name) != NULL;
}
/* … and is it this thread that is loading it?  Then the constant is not there yet (CRuby): `class X` in X's own
 * autoload file opens it rather than requiring the file again (circular require). */
static bool korb_autoload_busy_self(const struct korb_vm *const vm, korb_value owner, const uint32_t name)
{
    if (owner == KORB_NIL) owner = korb_builtin_class_obj(vm, KORB_C_OBJECT);
    if (!KORB_CLASS_P(owner)) return false;
    const uint32_t ser = VAL2CLASS(owner)->serial;
    for (uint32_t i = vm->ald_n; i-- > 0; )
        if (vm->ald[i].owner_serial == ser && vm->ald[i].name == name) return vm->ald[i].th == vm->cur_thread;
    return false;
}
/* Module#__autoload_busy(name, on) — the prelude's autoload brackets its require
 * with it; the record keeps the registration's position for the other threads. */
static RESULT korb_m_mod_autoload_busy(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    struct korb_vm *const vm = c->vm;
    const korb_value nv = KORB_SLICE_GET(a, 0);
    if (!KORB_CLASS_P(KORB_REF_GET(self)) || !SYMBOL_P(nv)) return RESULT_OK(KORB_NIL);
    const uint32_t ser = VAL2CLASS(KORB_REF_GET(self))->serial, name = SYM2ID(nv);
    if (KORB_TRUTHY(KORB_SLICE_GET(a, 1))) {
        if (vm->ald_n == vm->ald_cap) {
            vm->ald_cap = vm->ald_cap ? vm->ald_cap * 2 : 8;
            vm->ald = realloc(vm->ald, sizeof *vm->ald * vm->ald_cap);
            if (!vm->ald) abort();
        }
        struct korb_ald *const r = &vm->ald[vm->ald_n++];
        *r = (struct korb_ald){ ser, name, 0, 0, vm->cur_thread, false };
        r->reg_loc = korb_const_get_loc(vm, name, KORB_REF_GET(self), &r->reg_fsym, &r->reg_line);
    } else {
        for (uint32_t i = vm->ald_n; i-- > 0; )
            if (vm->ald[i].owner_serial == ser && vm->ald[i].name == name && vm->ald[i].th == vm->cur_thread) {
                vm->ald[i] = vm->ald[--vm->ald_n];
                break;
            }
    }
    return RESULT_OK(KORB_NIL);
}
/* Module#__const_reg_loc(name, file, line) — the prelude's #autoload records the
 * registration site here, because CRuby's #const_source_location answers that
 * position while the constant is still unresolved.  A later real definition
 * overwrites the entry, so the resolved constant reports its own position. */
/* __const_own_real?(sym, path): self's own constant table has sym (an autoload registration alone does not
 * count) and path is not being loaded by any thread (mid-load, other threads still see the autoload) */
static RESULT korb_m_mod_const_own_real_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    const korb_value sv = KORB_SLICE_GET(a, 0);
    if (!SYMBOL_P(sv)) return RESULT_OK(KORB_FALSE);
    const korb_value pv = KORB_SLICE_GET(a, 1);
    if (KORB_STRING_P(pv)) {
        const KorbString *const p = VAL2STR(pv);
        const size_t plen = p->len;
        const bool has_rb = plen >= 3 && memcmp(korb_str_ptr(p) + plen - 3, ".rb", 3) == 0;
        if (korb_autoload_loading_state(c, korb_str_ptr(p), plen, has_rb, has_rb ? plen : plen + 3) != 0) return RESULT_OK(KORB_FALSE);
    }
    const korb_value owner = KORB_REF_GET(self) == korb_builtin_class_obj(c->vm, KORB_C_OBJECT) ? KORB_NIL : KORB_REF_GET(self);   /* top-level constants are keyed by nil */
    return RESULT_OK(korb_const_index_owned(c->vm, SYM2ID(sv), owner) != UINT32_MAX ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_mod_const_reg_loc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    const korb_value nv = KORB_SLICE_GET(a, 0), fv = KORB_SLICE_GET(a, 1), lv = KORB_SLICE_GET(a, 2);
    /* a constant read cached from further out must look again, but only a name some constant already has can be cached
     * (startup registers many autoloads of new names: flushing for each costs ~56M instructions) */
    if (SYMBOL_P(nv) && korb_const_index(c->vm, SYM2ID(nv)) != UINT32_MAX) c->vm->const_serial++;
    if (SYMBOL_P(nv) && KORB_STRING_P(fv) && FIXNUM_P(lv)) {
        const KorbString *const fs = VAL2STR(fv);
        korb_const_reg_loc(c->vm, SYM2ID(nv), KORB_REF_GET(self),
                           korb_intern(c->vm, korb_str_ptr(fs), fs->len), (uint32_t)FIX2LONG(lv));
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_class_const_get(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    struct korb_vm *const vm = c->vm;
    korb_value name = KORB_SLICE_GET(a, 0);
    /* inherit (2nd arg, default true): false → search only the receiver's own
     * constants (no ancestors / no top-level fallback). */
    const bool inherit = !(KORB_SLICE_LEN(a) >= 2 && !KORB_TRUTHY(KORB_SLICE_GET(a, 1)));
    if (!SYMBOL_P(name) && !KORB_STRING_P(name)) {          /* coerce a name via #to_str */
        if (UNLIKELY(!korb_responds_to_coerce_p(c, slots, &name, korb_intern_lit(vm, "to_str", 6))))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, name));
        slots[0] = name;
        RESULT sr = korb_send(c, slots + 1, korb_intern_lit(vm, "to_str", 6), 0, 0);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value)))
            return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
        name = sr.value;
    }
    if (KORB_STRING_P(name) && UNLIKELY(!korb_str_enc_valid(vm, VAL2STR(name), KORB_STR_ENC(name)))) return korb_raise_sym_enc(c, slots, name);
    /* copy the name bytes off the movable String/interned name; resolution below
     * does no allocation (read-only const-table scans). */
    char buf[512]; uint32_t len;
    if (SYMBOL_P(name)) len = vm->sym_lens[SYM2ID(name)];        /* a NUL inside is part of the name */
    else                len = VAL2STR(name)->len;
    if (len >= sizeof buf) len = sizeof buf - 1;
    if (SYMBOL_P(name)) memcpy(buf, korb_sym_name(vm, SYM2ID(name)), len);
    else                memcpy(buf, korb_str_ptr(VAL2STR(name)), len);
    buf[len] = 0;

    /* Only a String name is parsed for `::` scope separators; a Symbol name is
     * treated atomically (so :"A::B" / :"::A" are "wrong constant name"). */
    const bool is_sym = SYMBOL_P(KORB_SLICE_GET(a, 0));
    const uint32_t sid = is_sym ? SYM2ID(name) : 0;
    const uint32_t nenc = KORB_STRING_P(name) ? KORB_STR_ENC(name) : is_sym ? vm->sym_encs[sid] : KORB_ENC_UTF8;
    const char *p = buf, *const end = buf + len;
    if (!is_sym && p + 2 <= end && p[0] == ':' && p[1] == ':') { p += 2; } /* leading :: → start at top-level */
    korb_value owner = (p != buf) ? KORB_NIL : KORB_REF_GET(self);           /* nil owner = top-level namespace */
    const bool leading_top = (p != buf);
    if (UNLIKELY(p >= end))
        return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), buf, (uint32_t)strlen(buf), !is_sym);
    korb_value result = KORB_NIL;
    bool first = true;
    while (p < end) {
        const char *q = p;
        if (is_sym) q = end;                                             /* atomic: whole Symbol is one component */
        else while (q < end && !(q[0] == ':' && q + 1 < end && q[1] == ':')) q++;
        const uint32_t clen = (uint32_t)(q - p);
        if (UNLIKELY((q < end && q + 2 >= end) || clen == 0 || p[0] == ':'))   /* `String::` / `A::::Y` / `Inner:::Foo`: the whole name */
            return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), buf, len, !is_sym);   /* len: a NUL stays in the name */
        if (UNLIKELY(!korb_valid_const_name(vm, p, clen, nenc)))   /* CRuby names the bad segment: "Inner::foo" → "foo" */
            return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), p, clen, korb_wrong_name_as_str(vm, !is_sym, p, clen));
        if (UNLIKELY(!first && !KORB_CLASS_P(owner)))      /* `Math::PI::Foo` */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "%s does not refer to class/module", buf);
        const uint32_t cid = is_sym ? sid : korb_intern_enc(vm, p, clen, nenc);   /* a name keeps its encoding */
        uint32_t idx = UINT32_MAX;
        if (KORB_CLASS_P(owner)) {
            if (inherit) {   /* the receiver's own first, then the ancestry in order (a superclass's prepended module before it) */
                idx = korb_const_index_owned(vm, cid, owner);
                if (idx == UINT32_MAX)   /* an inner segment is a scoped read: `A::String` does not reach Object's */
                    idx = first ? korb_const_in_ancestry(vm, owner, cid) : korb_const_in_ancestry_scoped(vm, owner, cid);
                if (idx != UINT32_MAX && vm->const_owners[idx] != owner && korb_autoload_registered_p(c, owner, cid))
                    idx = UINT32_MAX;   /* the receiver's own pending autoload beats an inherited constant */
            }
            else         idx = korb_const_index_owned(vm, cid, owner);
        }
        /* being autoloaded by another thread: not there yet — wait in the require below */
        if (UNLIKELY(vm->ald_n != 0) && idx != UINT32_MAX && korb_autoload_busy_other(vm, vm->const_owners[idx], cid))
            idx = UINT32_MAX;
        /* A pending autoload on the receiver fires BEFORE the top-level
         * fallback — otherwise `Kramdown::Converter.const_get(:Kramdown)` hands
         * back the TOP-LEVEL Kramdown instead of loading the nested one. */
        if (idx == UINT32_MAX && KORB_CLASS_P(owner) && korb_autoload_registered_p(c, owner, cid)) {
            slots[0] = owner;                                /* rooted across the require */
            CHECK(korb_autoload_fire(c, slots + 1, slots[0], cid, 0, NULL));
            owner = slots[0];
            idx = korb_const_index_owned(vm, cid, owner);
            if (idx == UINT32_MAX && inherit) idx = korb_const_in_ancestry(vm, owner, cid);
        }
        /* top-level fallback: for a leading `::`, or (with inherit) a first
         * component whose owner search missed — but never for inherit=false. */
        if (idx == UINT32_MAX && first && (leading_top || (inherit &&   /* a BasicObject subclass does not reach Object's */
                                  (!KORB_CLASS_P(owner) || VAL2CLASS(owner)->is_module ||
                                   korb_class_le(owner, korb_builtin_class_obj(vm, KORB_C_OBJECT))))))
            idx = korb_const_index_owned(vm, cid, KORB_NIL);
        /* a module's lookup also walks Object's ancestry (`class Object; include M; end` makes M's constants top-level) */
        if (idx == UINT32_MAX && first && inherit && (leading_top || (KORB_CLASS_P(owner) && VAL2CLASS(owner)->is_module)))
            idx = korb_const_in_ancestry(vm, korb_builtin_class_obj(vm, KORB_C_OBJECT), cid);
        if (idx == UINT32_MAX) {
            /* CRuby fires <namespace>.const_missing(:Name) at EVERY component, not
             * just a bare trailing one — that is how a pending autoload answers
             * `::Top` and the inner segments of `A::B`.  The namespace is the
             * receiver for a bare first component, Object under a leading `::`,
             * and the previous component's value after that. */
            const korb_value hookrecv = !first ? owner
                                 : leading_top ? korb_builtin_class_obj(vm, KORB_C_OBJECT)
                                               : KORB_REF_GET(self);
            const uint32_t cm = korb_intern_lit(vm, "const_missing", 13);
            korb_value cmdef = KORB_NIL;
            if (KORB_CLASS_P(hookrecv) &&
                korb_mcache_find(vm, korb_dispatch_class(c, hookrecv), cm, &cmdef)) {
                slots[0] = hookrecv;
                slots[1] = ID2SYM(cid);
                const RESULT hr = korb_send_impl(c, slots + 2, cm, 0, 1, NULL, NULL, NULL);
                if (UNLIKELY(hr.state != KORB_NORMAL) || q >= end) return hr;
                owner = result = hr.value;                  /* keep walking the path */
                p = q + 2; first = false;
                continue;
            }
            RESULT nr = korb_raise(c, slots, KORB_E_NAME, 0, "uninitialized constant %.*s", (int)clen, buf + (p - buf));
            if (LIKELY(KORB_EXC_P(nr.value))) {           /* NameError#name = the missing constant symbol */
                slots[0] = nr.value;
                korb_value nmv = ID2SYM(cid);
                if (!is_sym && memmem(buf, len, "::", 2) != NULL) {   /* a scoped String argument: #name is the segment as a String (CRuby) */
                    const RESULT sr = korb_str_new(c, slots + 1, p, clen);
                    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                    KORB_STR_ENC_SET(sr.value, nenc == KORB_ENC_USASCII ? KORB_ENC_UTF8 : nenc);
                    nmv = sr.value;
                }
                slots[1] = nmv;
                korb_exc_ivar_set(c, slots + 2, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(vm, "@__name", 7)), slots[1]);
                nr.value = slots[0];
            }
            return nr;
        }
        if (UNLIKELY(vm->deprconst_cnt != 0)) {
            slots[0] = vm->const_vals[idx];                 /* park: the warning path allocates */
            korb_const_deprecated_warn(c, slots + 1, vm->const_owners[idx], cid, 0, a.p + KORB_FLINK_OFF);
            result = slots[0];
        } else result = vm->const_vals[idx];
        owner = result;                                     /* next component resolves within this */
        p = (q < end) ? q + 2 : end;
        first = false;
    }
    return RESULT_OK(result);
}
/* Drop `id` from `mod`'s pending-autoload table, loaded or not.  CRuby keeps the
 * registration in the constant slot itself, so removing the constant drops it
 * too — otherwise restoring $LOADED_FEATURES resurrects a stale autoload. */
static RESULT korb_autoload_unregister(CTX *c, korb_value *slots, korb_value mod, uint32_t id) {
    struct korb_vm *const vm = c->vm;
    const korb_value t = korb_ivar_get(c, mod, ID2SYM(vm->mid_autoloads));
    if (!KORB_HASH_P(t)) return RESULT_OK(KORB_NIL);
    slots[0] = t; slots[1] = ID2SYM(id);
    return korb_send(c, slots + 2, korb_intern_lit(vm, "delete", 6), 0, 1);
}

/* Module#remove_const(sym|str) → the removed value (flat table tombstone). */
/* Is row i the cached constant of a builtin class (korb_builtin_class_obj)? */
static __attribute__((noinline, cold)) bool
korb_const_builtin_row_p(const struct korb_vm *const vm, const uint32_t i)
{
    for (int k = 0; k < KORB_NCLASS; k++) if (vm->class_obj_idx[k] == i) return true;
    return false;
}
static RESULT korb_m_class_remove_const(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t id;
    { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, 0), &id);   /* Symbol / String / #to_str */
      if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
    if (UNLIKELY(!korb_valid_const_name(c->vm, korb_sym_name(c->vm, id), c->vm->sym_lens[id], c->vm->sym_encs[id]))) {   /* id_for_var: before the frozen check (CRuby) */
        slots[0] = KORB_REF_GET(self);
        RESULT ne = korb_raise(c, slots + 1, KORB_E_NAME, 0, "'%.*s' is not allowed as a constant variable name", (int)korb_const_err_len(c->vm, id, korb_sym_name(c->vm, id)), korb_sym_name(c->vm, id));
        if (korb_const_err_len(c->vm, id, korb_sym_name(c->vm, id)) == c->vm->sym_lens[id]) ne = korb_nul_name_msg(c, slots + 1, ne, "'", korb_sym_name(c->vm, id), c->vm->sym_lens[id], "' is not allowed as a constant variable name");
        return korb_name_err_with(c, slots + 1, ne, ID2SYM(id), slots[0]);
    }
    { RESULT fr = korb_check_def_frozen(c, slots, KORB_REF_GET(self)); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr; }
    struct korb_vm *const vm = c->vm;
    /* only a constant defined DIRECTLY in this module can be removed; the
     * top-level ones (owner nil) belong to Object.  A real definition wins over
     * a still-registered autoload: once the file has run, the slot holds the
     * value and that is what CRuby hands back. */
    const korb_value selfv = KORB_REF_GET(self);
    const korb_value objc = korb_builtin_class_obj(vm, KORB_C_OBJECT);
    for (uint32_t i = 0; i < vm->const_cnt; i++)
        if (vm->const_names[i] == id &&
            (vm->const_owners[i] == selfv || (vm->const_owners[i] == KORB_NIL && selfv == objc))) {
            slots[0] = vm->const_vals[i];      /* park: the deprecation warning allocates */
            if (UNLIKELY(vm->deprconst_cnt != 0)) {
                korb_const_deprecated_warn(c, slots + 1, vm->const_owners[i], id, 0, a.p + KORB_FLINK_OFF);
                korb_const_deprecated_drop(vm, vm->const_owners[i], id);
            }
            if (UNLIKELY(vm->privconst_cnt != 0)) korb_const_set_private(c, KORB_REF_GET(self), id, false);   /* a name set again is public */
            vm->const_names[i] = 0;            /* tombstone (interned ids are >0) */
            const bool keep = korb_const_builtin_row_p(vm, i);   /* a builtin class keeps its row (CRuby's rb_cTrueClass): hidden, off the free list */
            if (!keep) korb_const_free_push(vm, i);   /* reused by the next new constant */
            vm->const_owners[i] = KORB_NIL;
            korb_const_index_sync(vm);         /* the (name, owner) index must drop the row */
            if (!keep) vm->const_vals[i] = KORB_NIL;
            korb_caches_flush(vm);
            vm->const_serial++;               /* invalidate const caches */
            CHECK(korb_autoload_unregister(c, slots + 1, KORB_REF_GET(self), id));   /* slots[0] parks the result */
            return RESULT_OK(slots[0]);
        }
    { const RESULT dr = korb_autoload_unregister(c, slots, KORB_REF_GET(self), id);   /* no value yet: drop the registration */
      if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
      if (dr.value != KORB_NIL) {
          if (UNLIKELY(vm->privconst_cnt != 0)) korb_const_set_private(c, KORB_REF_GET(self), id, false);   /* a name set again is public */
          vm->const_serial++; return RESULT_OK(KORB_NIL); } }
    return korb_const_not_defined_err(c, slots, KORB_REF_GET(self), id);
}
/* Module#const_defined?(sym|str) — flat table membership. */
/* Module#private_constant(*names) / #public_constant(*names). */
static RESULT korb_mod_const_vis(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool private_p) {
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        uint32_t sym;
        { RESULT nr = korb_alias_argsym(c, slots, KORB_SLICE_GET(a, i), &sym); if (UNLIKELY(nr.state != KORB_NORMAL)) return nr; }
        const korb_value owner = KORB_REF_GET(self);      /* after the name's #to_str (it may GC) */
        /* the constant must be defined in self — an inherited one is a NameError */
        if (UNLIKELY(korb_const_index_owned(c->vm, sym, owner) == UINT32_MAX &&
                     !korb_autoload_registered_p(c, owner, sym)))
            return korb_const_not_defined_err(c, slots, owner, sym);
        korb_const_set_private(c, owner, sym, private_p);
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_mod_private_constant(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* a frozen class's constants keep their visibility (even with no names) */
    if (KORB_SLICE_LEN(a) == 0 && korb_const_get(c->vm, korb_intern_lit(c->vm, "$VERBOSE", 8)) == KORB_TRUE)   /* rb_warning: -w only */
        CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "private_constant with no argument is just ignored"));
    return korb_mod_const_vis(c, slots, self, a, true);
}
static RESULT korb_m_mod_public_constant(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    return korb_mod_const_vis(c, slots, self, a, false);
}
/* Is `id` a constant of `owner` — its own table, then (with inherit) the whole
 * ancestry, then the top-level constants every class sees through Object?
 * `*val_out`, when asked for, receives the value so a scoped name can descend. */
static bool
korb_const_defined_in(CTX *c, korb_value owner, uint32_t id, bool inherit, korb_value *val_out)
{
    struct korb_vm *const vm = c->vm;
    uint32_t idx = UINT32_MAX;
    if (KORB_CLASS_P(owner)) {
        idx = korb_const_index_owned(vm, id, owner);
        if (idx == UINT32_MAX && inherit) idx = korb_const_in_ancestry(vm, owner, id);
    }
    /* top level (owner nil) = Object's: a module falls back to it, a class only
     * when Object is among its ancestors (not a BasicObject subclass) */
    if (idx == UINT32_MAX && (inherit || !KORB_CLASS_P(owner)) &&
        (!KORB_CLASS_P(owner) || VAL2CLASS(owner)->is_module ||
         korb_class_le(owner, korb_builtin_class_obj(vm, KORB_C_OBJECT))))
        idx = korb_const_index_owned(vm, id, KORB_NIL);
    if (idx == UINT32_MAX && inherit && (!KORB_CLASS_P(owner) || VAL2CLASS(owner)->is_module))   /* a module included into Object */
        idx = korb_const_in_ancestry(vm, korb_builtin_class_obj(vm, KORB_C_OBJECT), id);
    if (idx == UINT32_MAX) return false;
    if (val_out) *val_out = vm->const_vals[idx];
    return true;
}

/* The module holding a pending autoload for `id` as seen from `mod`: itself, then
 * (inherit) its superclasses and Object, which a constant lookup falls back to. */
static korb_value korb_autoload_owner(CTX *c, korb_value mod, uint32_t id, bool inherit) {
    if (korb_autoload_registered_p(c, mod, id)) return mod;
    if (!inherit || !KORB_CLASS_P(mod)) return KORB_NIL;
    korb_value al = KORB_NIL;                            /* the ancestry with included modules, as the constant read walks it */
    if (korb_const_in_ancestry_scoped_al(c, mod, id, &al) == UINT32_MAX && al != KORB_NIL) return al;
    const korb_value objc = korb_const_get(c->vm, c->vm->class_name[KORB_C_OBJECT]);
    return korb_autoload_registered_p(c, objc, id) ? objc : KORB_NIL;
}
static RESULT korb_m_class_const_defined(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    struct korb_vm *const vm = c->vm;
    korb_value name = KORB_SLICE_GET(a, 0);
    if (!SYMBOL_P(name) && !KORB_STRING_P(name)) {         /* coerce a non-Symbol/String name via #to_str */
        const uint32_t to_str = korb_intern_lit(vm, "to_str", 6);
        if (KORB_OBJECT_P(name) && korb_responds_to_coerce_p(c, slots, &name, to_str)) {
            slots[0] = name;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");   /* StringValue: nil too */
            name = sr.value;
        } else return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, name));
    }
    if (KORB_STRING_P(name) && UNLIKELY(!korb_str_enc_valid(vm, VAL2STR(name), KORB_STR_ENC(name)))) return korb_raise_sym_enc(c, slots, name);
    const bool inherit = (KORB_SLICE_LEN(a) < 2) || KORB_TRUTHY(KORB_SLICE_GET(a, 1));   /* coerce the inherit flag to a boolean (nil/false → no inherit) */
    if (SYMBOL_P(name)) {
        const uint32_t id = SYM2ID(name);
        const char *const sn = korb_sym_name(vm, id);      /* a Symbol name is atomic — validate the whole thing */
        if (UNLIKELY(!korb_valid_const_name(vm, sn, (uint32_t)strlen(sn), vm->sym_encs[id])))
            return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), sn, (uint32_t)strlen(sn), false);
        if (korb_autoload_owner(c, KORB_REF_GET(self), id, inherit) != KORB_NIL) return RESULT_OK(KORB_TRUE);
        return RESULT_OK(korb_const_defined_in(c, KORB_REF_GET(self), id, inherit, NULL) ? KORB_TRUE : KORB_FALSE);
    }
    if (KORB_STRING_P(name)) {
        const KorbString *const s = VAL2STR(name);
        const uint32_t nenc = KORB_STR_ENC(name);         /* each segment keeps the name's encoding */
        char nbuf[512];                                   /* a copy: running an autoload below can move the String */
        if (UNLIKELY(s->len >= sizeof nbuf)) return RESULT_OK(KORB_FALSE);
        memcpy(nbuf, korb_str_ptr(s), s->len);
        const char *p = nbuf; uint32_t len = s->len;
        const uint32_t whole_len = s->len;                /* "", "A::", "::" name the whole string in the error */
        /* scoped name "A::B::C" / leading "::Top": each segment is resolved in
         * the namespace the previous one named, exactly like `A::B::C` would. */
        bool top = false;
        if (len >= 2 && p[0] == ':' && p[1] == ':') { p += 2; len -= 2; top = true; }
        if (len == 0 || (len >= 2 && p[len - 2] == ':' && p[len - 1] == ':'))   /* checked before any lookup (CRuby) */
            return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), nbuf, whole_len, true);
        slots[0] = top ? korb_builtin_class_obj(vm, KORB_C_OBJECT) : KORB_REF_GET(self);   /* the current namespace (rooted); a leading :: starts at Object */
        uint32_t seg = 0;
        for (uint32_t i = 0; i <= len; i++) {
            if (i != len && !(i + 1 < len && p[i] == ':' && p[i + 1] == ':')) continue;
            if (i == seg) {                               /* empty segment: at the end it is a bad name (CRuby) */
                if (i == len) return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), nbuf, whole_len, true);
                return RESULT_OK(KORB_FALSE);
            }
            if (UNLIKELY(!korb_valid_const_name(vm, p + seg, i - seg, nenc)))
                return korb_raise_wrong_const_name(c, slots, KORB_REF_GET(self), p + seg, (uint32_t)(i - seg), memmem(nbuf, whole_len, "::", 2) != NULL);
            const uint32_t sid = korb_intern_enc(vm, p + seg, i - seg, nenc);
            korb_value val = KORB_NIL;
            if (seg > 0 && !KORB_CLASS_P(slots[0]))       /* `Math::PI::Foo` */
                return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "%.*s does not refer to class/module", (int)whole_len, nbuf);
            const korb_value owner = korb_autoload_owner(c, slots[0], sid, inherit);
            if (owner == KORB_NIL && seg > 0) {           /* an inner segment never reaches Object's own (rb_const_defined_from) */
                const uint32_t ix = inherit ? korb_const_in_ancestry_scoped(vm, slots[0], sid) : korb_const_index_owned(vm, sid, slots[0]);
                if (ix == UINT32_MAX) return RESULT_OK(KORB_FALSE);
                val = vm->const_vals[ix];
            } else if (owner != KORB_NIL) {
                if (i == len) return RESULT_OK(KORB_TRUE);   /* the last segment: pending counts, nothing runs */
                slots[1] = owner; slots[2] = ID2SYM(sid);   /* an inner segment: CRuby resolves it, which loads it */
                const RESULT gr = korb_send(c, slots + 3, korb_intern_lit(vm, "const_get", 9), 0, 1);
                if (UNLIKELY(gr.state != KORB_NORMAL)) return gr;
                val = gr.value;
            } else if (!korb_const_defined_in(c, slots[0], sid, inherit, &val)) return RESULT_OK(KORB_FALSE);
            slots[0] = val;                               /* the next segment lives in it */
            i++; seg = i + 1;                             /* skip the second ':' */
        }
        return RESULT_OK(KORB_TRUE);
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, name));
}
/* Kernel#loop — yield with no args forever; `break` ends it (and is the value).
 * (StopIteration-based termination isn't modelled; koruby has no such class.) */
static RESULT korb_m_loop(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (UNLIKELY(block == NULL)) {                        /* no block → an Enumerator */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "loop", 4));
        RESULT er = korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
        if (LIKELY(er.state == KORB_NORMAL) && KORB_ENUM_P(er.value)) VAL2ENUM(er.value)->size_inf = 1;   /* loop.size → Infinity */
        return er;
    }
    uint32_t tick = 0;
    for (;;) {
        RESULT r = korb_block_yield(c, slots, block, def_env, NULL, 0, cself);
        if (r.state == KORB_NORMAL) {
            /* same preemption point the while nodes have: a spinning `loop` must
             * not starve the other green threads */
            if (UNLIKELY(c->vm->runq_head != NULL || c->vm->blop_npending != 0) &&
                (++tick & 63u) == 0) CHECK(korb_loop_yield(c, slots));
            continue;
        }
        if (r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) return RESULT_OK(r.value);   /* break [v] → loop value (only ours) */
        if (r.state == KORB_RAISE && KORB_EXC_P(r.value) && VAL2EXC(r.value)->etype == KORB_E_STOP_ITERATION) {   /* StopIteration ends the loop: its #result (a user override counts) is the value */
            slots[0] = r.value;
            return korb_send(c, slots + 1, korb_intern_lit(c->vm, "result", 6), 0, 0);
        }
        return r;
    }
}
/* Kernel#lambda / #proc — turn the given block into a Proc (lambda-flavoured for
 * #lambda).  No block → ArgumentError. */
static RESULT korb_m_kernel_makeproc(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, uint32_t is_lambda) {
    (void)a; (void)self;
    if (UNLIKELY(block == NULL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to create Proc object without a block");
    if (def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC) {   /* `&expr`, not a literal block */
        const korb_value fwd = KORB_CSELF_VAL(cself);
        /* CRuby: proc(&p) IS p; lambda(&p) likewise when p is already a lambda
         * (a Symbol/Method proc counts), and ArgumentError when it is not. */
        if (is_lambda && !(KORB_PROC_P(fwd) && VAL2PROC(fwd)->is_lambda))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "the lambda method requires a literal block");
        return RESULT_OK(fwd);
    }
    korb_value *const denv = (korb_value *)((uintptr_t)def_env & ~(uintptr_t)1u);   /* block-arg def_env arrives tagged (base|1) */
    if (is_lambda && block->head.kind == &kind_node_entry && !block->head.flags.lambda_lit) {
        block->head.flags.lambda_lit = 1;           /* `send(:lambda) { return }`: its `return` ends the lambda */
        c->vm->lambda_lit_any = true;
    }
    RESULT r = korb_make_proc(c, slots, block, denv, KORB_CSELF_VAL(cself), is_lambda);
    if (LIKELY(r.state == KORB_NORMAL) && !is_lambda && KORB_PROC_P(r.value)) VAL2PROC(r.value)->brk_orphan = 1;
    return r;
}
static RESULT korb_m_kernel_lambda(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_kernel_makeproc(c, slots, self, a, block, def_env, cself, 1); }
static RESULT korb_m_kernel_proc(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_m_kernel_makeproc(c, slots, self, a, block, def_env, cself, 0); }

/* instance_exec(*args) { |*args| ... } — run the block with self rebound to the
 * receiver; the block's lexical env (def_env) is preserved so closures still work.
 * Method definitions inside (singleton def) are NOT redirected to the receiver. */
/* CRuby keeps the bare-`private`/`public`/`module_function` default on the
 * cref, so a class_eval/module_eval body starts public and its changes don't
 * leak back out.  koruby stores it on the class, hence the save/reset pair. */
#define KORB_VIS_NONE 0xffu
static uint8_t korb_vis_enter(korb_value cls) {
    if (!KORB_CLASS_P(cls)) return KORB_VIS_NONE;
    const uint8_t sv = VAL2CLASS(cls)->cur_visibility;
    VAL2CLASS(cls)->cur_visibility = 0;
    return sv;
}
static void korb_vis_leave(korb_value cls, uint8_t saved) {
    if (saved != KORB_VIS_NONE && KORB_CLASS_P(cls)) VAL2CLASS(cls)->cur_visibility = saved;
}

/* instance_eval / instance_exec need the singleton as the default definee, but
 * CRuby does not MATERIALIZE one just for that: a NameError raised inside still
 * reads "an instance of Foo", not "#<Foo:0x…>".  Mark a singleton born here so
 * the message helper can tell them apart; korb_obj_singleton clears the mark
 * for every other caller (`class << obj`, `def obj.m`, #extend, …). */
static RESULT korb_obj_singleton_for_eval(CTX *c, korb_value *slots, korb_value obj) {
    const korb_value pre = korb_own_singleton_class(c->vm, obj);
    const bool stays = (pre == KORB_NIL) || VAL2CLASS(pre)->eval_only;
    const RESULT r = korb_obj_singleton(c, slots, obj);
    if (stays && r.state == KORB_NORMAL && KORB_CLASS_P(r.value)) VAL2CLASS(r.value)->eval_only = 1;
    return r;
}
/* A block's instance_eval/instance_exec leaves a non-class receiver itself as the
 * definee; `def` / `alias` / `undef` make its singleton here, when they need it.
 * Materializing it on entry gave Rails' per-request controller a fresh class at
 * every callback, and every method / super cache keyed on it missed (CRuby is lazy too). */
RESULT korb_definee_class(CTX *c, korb_value *slots) {
    const korb_value d = c->def_definee;
    if (d == KORB_NIL || KORB_CLASS_P(d) || !korb_singleton_able(c->vm, d)) return RESULT_OK(d);
    const RESULT r = korb_obj_singleton_for_eval(c, slots, d);
    if (LIKELY(r.state == KORB_NORMAL)) c->def_definee = r.value;
    return r;
}
/* A block whose own body runs `def`, handed to a method while an instance_eval / class_eval's definee is set:
 * remember that definee for it.  A `def` it runs later (the method reset the definee, or a Proc of it is called
 * long after: mdl's RuleSet) lands there, as CRuby's cref of the block. */
RESULT korb_note_blk_definee(CTX *c, korb_value *slots, const NODE *block) {
    struct korb_vm *const vm = c->vm;
    (void)slots;
    korb_nodetab_set(&vm->blkdef, block, c->def_definee);
    return RESULT_OK(KORB_NIL);
}
/* … the class a `def` in that block's frame (identity cell `block_id`) lands on, or nil */
RESULT korb_blk_definee(CTX *c, korb_value *slots, korb_value block_id) {
    const korb_value d = korb_nodetab_get(&c->vm->blkdef, (const void *)(uintptr_t)(block_id & ~(korb_value)7u));
    if (d == KORB_UNDEF) return RESULT_OK(KORB_NIL);
    if (KORB_CLASS_P(d) || !korb_singleton_able(c->vm, d)) return RESULT_OK(KORB_CLASS_P(d) ? d : KORB_NIL);
    return korb_obj_singleton_for_eval(c, slots, d);
}
/* A plain Symbol#to_proc handed as `&pr` (no bound receiver / Method / refinements): its mid, else 0 */
static uint32_t korb_cproc_symproc_mid(const NODE *const block, const korb_value *const cself) {
    if (block != KORB_BLK_CPROC || cself == NULL || !KORB_PROC_P(*cself)) return 0;
    const KorbProc *const p = VAL2PROC(*cself);
    return (p->iseq == NULL && p->meth == 0 && p->self == KORB_NIL && p->refine_set == KORB_NIL) ? p->sym_mid : 0;
}
/* instance_exec / instance_eval's symbol proc: slots[0].mid(slots[1..argc)) called from `caller` (the receiver), so a
 * protected method is reachable; a private one stays out */
static RESULT korb_exec_symproc(CTX *c, korb_value *slots, const uint32_t mid, const uint32_t argc, const korb_value caller) {
    const struct korb_method *const sm = korb_class_find_method(korb_dispatch_class(c, slots[0]), mid, NULL);
    return korb_send_vis(c, slots + argc, mid, 0, argc - 1, sm != NULL && sm->visibility == 1 ? KORB_VIS_OUTSIDE : caller);
}
/* instance_exec / instance_eval / class_exec of a forwarded Proc whose body ended in a return / break: the Proc#call ends
 * (a home method already returned: LocalJumpError) apply to the exec'd call too.  Off the normal path: only a non-NORMAL r gets here. */
static __attribute__((noinline, cold)) RESULT
korb_exec_fwd_ends(CTX *const c, korb_value *const slots, const RESULT r, const korb_value *const cself)
{
    if (!(r.state == KORB_RETURN || r.state == KORB_BREAK) || cself == NULL || !KORB_PROC_P(*cself) || VAL2PROC(*cself)->is_lambda) return r;
    return korb_proc_call_ends(c, slots, *cself, r, false, c->cfunc_link ? korb_flink_ptr(c->cfunc_link) : NULL);
}
static RESULT korb_obj_exec_impl(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool singleton_definee) {
    if (UNLIKELY(block == NULL)) return korb_raise(c, slots, KORB_E_LOCALJUMP, 0, "no block given");
    const uint32_t argc = KORB_SLICE_LEN(a);
    if (block == KORB_BLK_CPROC) {                       /* forwarded Symbol/Method#to_proc: fixed binding, self-rebind is moot */
        for (uint32_t i = 0; i < argc; i++) slots[i] = KORB_SLICE_GET(a, i);
        const uint32_t smid = argc >= 1 ? korb_cproc_symproc_mid(block, cself) : 0;
        if (smid != 0) return korb_exec_symproc(c, slots, smid, argc, KORB_REF_GET(self));
        return korb_block_yield_c(c, slots + argc, block, def_env, slots, argc, cself);
    }
    if (block->head.kind == &kind_node_entry && block->u.node_entry.symproc_mid != 0 && argc >= 1) {
        for (uint32_t i = 0; i < argc; i++) slots[i] = KORB_SLICE_GET(a, i);   /* the receiver calls: protected reachable */
        return korb_exec_symproc(c, slots, block->u.node_entry.symproc_mid, argc, KORB_REF_GET(self));
    }
    slots[0] = KORB_REF_GET(self);                      /* new self = receiver (rooted self cell) */
    for (uint32_t i = 0; i < argc; i++) slots[1 + i] = KORB_SLICE_GET(a, i);
    /* same default definee as instance_eval: `def` lands on the singleton */
    /* a non-class receiver stays the definee itself: korb_definee_class makes its
     * singleton at the first `def` (or raises then for a value that has none) */
    korb_value definee = slots[0];
    if (definee == KORB_NIL) definee = korb_bi_class(c->vm, KORB_C_NIL);   /* nil's singleton is NilClass (a nil definee means none) */
    if (singleton_definee && KORB_CLASS_P(slots[0])) {
        const RESULT sr = korb_obj_singleton_for_eval(c, slots + 1 + argc, slots[0]);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;   /* nothing pushed yet */
        definee = sr.value;
    }
    korb_cref_push(c);                             /* after the probe above, which can return early */
    c->def_definee = definee;              /* class_exec/module_exec: the class itself */
    c->exec_blk = LONG2FIX((korb_sword_t)(uintptr_t)block);   /* a Binding taken in its frame finds the definee */
    const uint8_t saved_vis = korb_vis_enter(slots[0]);
    /* instance_exec(&pr) on a Proc#refined copy runs the body under its set. */
    const bool refined = cself != NULL && def_env == KORB_BLK_FWD &&
                         KORB_PROC_P(*cself) && VAL2PROC(*cself)->refine_set != KORB_NIL;
    if (UNLIKELY(refined)) { korb_refine_push(c); c->refinements = VAL2PROC(*cself)->refine_set;
                             if (VAL2PROC(*cself)->refined_copy) { c->refine_sealed = c->refinements; korb_caches_flush(c->vm); } }
    /* @@vars keep resolving against the block's definition scope, which self no
     * longer names once the receiver is bound in. */
    if (cself != NULL)                /* class_exec too: @@ is lexical (CRuby); a forwarded Proc carries its own captured self */
        c->cvar_cref = korb_cvar_cref_or_top(korb_cvar_self_class_pub(c, def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC
                                                   ? VAL2PROC(*cself)->self : KORB_CSELF_VAL(cself)));
    RESULT r;
    if (def_env == KORB_BLK_FWD) {                        /* forwarded Proc: keep ITS closure env, rebind self only */
        slots[1 + argc] = VAL2PROC(*cself)->env;          /* proc's captured env (used as def_env below, not FWD) */
        if (UNLIKELY(VAL2PROC(*cself)->is_lambda))        /* a lambda keeps its arity check (CRuby) */
            r = korb_block_yield_full(c, slots + 2 + argc, block, (korb_value *)(uintptr_t)slots[1 + argc], &slots[1], argc,
                                      &slots[0], NULL, NULL, NULL, 1);
        else
            r = korb_block_yield_c(c, slots + 2 + argc, block, (korb_value *)(uintptr_t)slots[1 + argc], &slots[1], argc, &slots[0]);
    } else {
        r = korb_block_yield_c(c, slots + 1 + argc, block, def_env, &slots[1], argc, &slots[0]);
    }
    if (UNLIKELY(refined)) korb_refine_pop(c);
    korb_vis_leave(slots[0], saved_vis);
    korb_cref_pop(c);
    if (UNLIKELY(r.state != KORB_NORMAL) && def_env == KORB_BLK_FWD) return korb_exec_fwd_ends(c, slots + 2 + argc, r, cself);
    return r;
}
static RESULT korb_m_obj_instance_exec(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_obj_exec_impl(c, slots, self, a, block, def_env, cself, true);
}
static RESULT korb_m_mod_class_exec(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_obj_exec_impl(c, slots, self, a, block, def_env, cself, false);
}

/* instance_eval { |obj| ... } — like instance_exec but with the receiver as the
 * sole block argument (CRuby passes self).  The String form is not supported. */
static RESULT korb_obj_eval_impl(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool singleton_definee) {
    (void)cself;
    if (UNLIKELY(block == NULL)) {
        korb_value *bind_ptr = NULL;              /* hidden caller binding appended by the parser (caller locals) */
        if (KORB_SLICE_LEN(a) >= 2 && KORB_BINDING_P(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1))) {
            bind_ptr = &a.p[KORB_SLICE_LEN(a) - 1];   /* stays rooted in the arg slots */
            a = KORB_SLICE_MAKE(a.p, KORB_SLICE_LEN(a) - 1);
        }
        if (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_LEN(a) > 3)   /* no block: 1..3 args (CRuby) */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..3)",
                              KORB_SLICE_LEN(a));
        /* String form: eval the source with self = the receiver, so `def` in
         * class_eval/module_eval attaches to the class (self is a Class there),
         * and instance_eval's code sees the receiver as self.  2nd/3rd args
         * (filename, lineno) are accepted and ignored. */
        korb_value src = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!KORB_STRING_P(src))) {
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            const char *const snm = korb_coerce_name(c, src);   /* interned: outlives the dispatch */
            if (KORB_OBJECT_P(src) && korb_responds_to_coerce_p(c, slots, &src, to_str)) {
                slots[0] = KORB_REF_GET(self);              /* root receiver across the dispatch */
                slots[1] = src;
                RESULT sr = korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");
                if (KORB_STRING_P(sr.value)) { KORB_REF_SET(KORB_SLICE_REF(a, 0), sr.value); src = sr.value; }
                else return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into String (%s#to_str gives %s)",
                                       snm, snm, korb_coerce_name(c, sr.value));
            }
            if (UNLIKELY(!KORB_STRING_P(src)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", snm);
        }
        /* optional 2nd/3rd args: the filename and first line the source is
         * reported as (CRuby uses them for __FILE__ / __LINE__ / backtraces) */
        const char *fname = korb_eval_no_name; int32_t line = 1;
        if (KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL) {   /* nil → the default name (CRuby) */
            slots[0] = KORB_SLICE_GET(a, 1);
            if (!KORB_STRING_P(slots[0])) {
                const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
                const char *const fnm = korb_coerce_name(c, slots[0]);   /* interned: outlives the dispatch */
                if (!KORB_OBJECT_P(slots[0]) || !korb_responds_to(c, slots[0], to_str))
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", fnm);
                const RESULT fr = korb_send(c, slots + 1, to_str, 0, 0);
                if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
                if (UNLIKELY(!KORB_STRING_P(fr.value) && fr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], fr.value, "String", "to_str");
                if (!KORB_STRING_P(fr.value))
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into String (%s#to_str gives %s)",
                                      fnm, fnm, korb_coerce_name(c, fr.value));
                slots[0] = fr.value;
            }
            const KorbString *const fs = VAL2STR(slots[0]);
            if (UNLIKELY(memchr(korb_str_ptr(fs), 0, fs->len) != NULL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
            c->vm->load_fname_enc = KORB_FNAME_ENC_EVAL | (KORB_STR_ENC(slots[0]) + 1);
            fname = korb_sym_name(c->vm, korb_intern(c->vm, korb_str_ptr(fs), fs->len));   /* interned → outlives this frame, like the AST */
        }
        if (KORB_SLICE_LEN(a) >= 3) {
            slots[0] = KORB_SLICE_GET(a, 2);
            const bool had_to_int = KORB_OBJECT_P(slots[0]) &&
                                    korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "to_int", 6));
            const char *const lnm = korb_coerce_name(c, slots[0]);   /* interned: outlives the dispatch */
            CHECK(korb_coerce_to_int_pub(c, slots + 1, &slots[0]));   /* #to_int is honoured */
            korb_sword_t l = 1;
            if (!korb_to_index(slots[0], &l)) {   /* CRuby names #to_int only when it was actually called */
                if (had_to_int)
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)",
                                      lnm, lnm, korb_coerce_name(c, slots[0]));
                if (KORB_BIGNUM_P(slots[0])) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", lnm);
            }
            if (UNLIKELY(l > INT_MAX || l < INT_MIN))   /* NUM2INT */
                return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", (long)l, l < 0 ? "small" : "big");
            line = (int32_t)l;
        }
        src = KORB_SLICE_GET(a, 0);                      /* the coercions above may GC; a converted source was stored there */
        /* the eval'd string runs under a cref: instance_eval → the receiver's
         * singleton class, class_eval/module_eval → the module itself */
        korb_value cref = KORB_NIL;
        if (singleton_definee) {
            if (korb_singleton_able(c->vm, KORB_REF_GET(self))) {
                slots[0] = src;                            /* park across the singleton's alloc */
                const RESULT sr = korb_obj_singleton_for_eval(c, slots + 1, KORB_REF_GET(self));
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                cref = sr.value; src = slots[0];
            } else {
                cref = KORB_REF_GET(self);                /* no singleton (Integer/Symbol/Float): a `def` raises */
            }
        } else if (KORB_CLASS_P(KORB_REF_GET(self))) cref = KORB_REF_GET(self);
        const uint8_t saved_vis = korb_vis_enter(KORB_REF_GET(self));
        /* @@vars in the source resolve against the CALLER's class, which the
         * hidden caller binding is the only record of here. */
        korb_cref_push(c);
        korb_refine_push(c);                         /* `using` in the eval'd source ends with it */
        if (singleton_definee && bind_ptr)
            c->cvar_cref = korb_cvar_self_class_pub(c, VAL2BIND(*bind_ptr)->self);
        RESULT er;
        c->vm->parse_inst_eval = singleton_definee;      /* taken by the parse; cleared below if it never got there */
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_SCRIPT_COMPILED)) c->eval_link = a.p + KORB_FLINK_OFF;
        if (bind_ptr) {                                    /* caller binding → its locals are visible + written back */
            slots[0] = src;
            slots[1] = KORB_REF_GET(self);
            slots[2] = cref;
            er = korb_eval_binding_core(c, slots + 3, &slots[0], bind_ptr, fname, line, &slots[1], slots[2], false);   /* instance_eval/class_eval names the definee outright */
        } else {
            char nbuf[512];
            const uint32_t nl = fname == korb_eval_no_name ? korb_eval_call_name(c, a.p - 3, nbuf, sizeof nbuf) : 0;   /* by #send: no binding knows the site */
            if (nl > 0) fname = korb_sym_name(c->vm, korb_intern(c->vm, nbuf, nl));
            if (singleton_definee) c->eval_outer_cref = korb_caller_method_cref(c, a.p - 3);
            er = korb_eval_str_self(c, slots, src, KORB_REF_GET(self), fname, line, cref);
        }
        c->vm->parse_inst_eval = false;
        korb_cref_pop(c);
        korb_refine_pop(c);
        korb_vis_leave(KORB_REF_GET(self), saved_vis);
        return er;
    }
    if (UNLIKELY(KORB_SLICE_LEN(a) > 0))                     /* a block AND positional args → ArgumentError (CRuby) */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", KORB_SLICE_LEN(a));
    slots[0] = KORB_REF_GET(self);
    /* default definee: instance_eval → the receiver's SINGLETON class (a `def`
     * there is a singleton method); class_eval/module_eval → the class itself
     * (a plain instance method).  Restored on the way out. */
    korb_value definee = slots[0];
    if (definee == KORB_NIL) definee = korb_bi_class(c->vm, KORB_C_NIL);   /* nil's singleton is NilClass (a nil definee means none) */
    if (singleton_definee && KORB_CLASS_P(slots[0])) {   /* see korb_obj_exec_impl: other receivers get theirs lazily */
        const RESULT sr = korb_obj_singleton_for_eval(c, slots + 1, slots[0]);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;       /* nothing pushed yet */
        definee = sr.value;
    }
    korb_cref_push(c);                                    /* after the probe above, which can return early */
    c->def_definee = definee;
    if (block != KORB_BLK_CPROC) c->exec_blk = LONG2FIX((korb_sword_t)(uintptr_t)block);   /* see korb_obj_exec_impl */
    const uint8_t saved_vis = korb_vis_enter(slots[0]);
    korb_refine_push(c);                                  /* `using` in the block ends with it */
    /* instance_eval(&pr) / class_eval(&pr) on a Proc#refined copy: its set. */
    if (cself != NULL && (def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC) &&
        KORB_PROC_P(*cself) && VAL2PROC(*cself)->refine_set != KORB_NIL) {
        c->refinements = VAL2PROC(*cself)->refine_set;
        if (VAL2PROC(*cself)->refined_copy) { c->refine_sealed = c->refinements; korb_caches_flush(c->vm); }
    }
    if (cself != NULL)                /* class_exec too: @@ is lexical (CRuby); a forwarded Proc carries its own captured self */
        c->cvar_cref = korb_cvar_cref_or_top(korb_cvar_self_class_pub(c, def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC
                                                   ? VAL2PROC(*cself)->self : KORB_CSELF_VAL(cself)));
    RESULT r;
    if (block == KORB_BLK_CPROC && korb_cproc_symproc_mid(block, cself) != 0)   /* `instance_eval(&:sym.to_proc)`: self.sym */
        r = korb_exec_symproc(c, slots, korb_cproc_symproc_mid(block, cself), 1, slots[0]);
    else if (block == KORB_BLK_CPROC)                     /* forwarded C-proc: fixed binding */
        r = korb_block_yield(c, slots + 1, block, def_env, slots, 1, cself);
    else if (block->head.kind == &kind_node_entry && block->u.node_entry.symproc_mid != 0 && def_env != KORB_BLK_FWD) {
        slots[1] = slots[0];                             /* `instance_eval(&:sym)`: self.sym, called by self */
        r = korb_exec_symproc(c, slots + 1, block->u.node_entry.symproc_mid, 1, slots[0]);
    } else {
        slots[1] = slots[0];                             /* arg0 = receiver */
        if (def_env == KORB_BLK_FWD) {                    /* forwarded Proc: keep ITS closure env, rebind self only */
            slots[2] = VAL2PROC(*cself)->env;
            if (UNLIKELY(VAL2PROC(*cself)->is_lambda))    /* a lambda's return stays in it, and its arity is checked */
                r = korb_block_yield_full(c, slots + 3, block, (korb_value *)(uintptr_t)slots[2], &slots[1], 1,
                                          &slots[0], NULL, NULL, NULL, 1);
            else
                r = korb_block_yield(c, slots + 3, block, (korb_value *)(uintptr_t)slots[2], &slots[1], 1, &slots[0]);
        } else {
            r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, &slots[0]);
        }
    }
    korb_refine_pop(c);
    korb_vis_leave(slots[0], saved_vis);
    korb_cref_pop(c);
    if (UNLIKELY(r.state != KORB_NORMAL) && def_env == KORB_BLK_FWD) return korb_exec_fwd_ends(c, slots + 3, r, cself);
    return r;
}

/* instance_eval / class_eval(src, fname, ...): the fname's encoding rides along to the parse (__FILE__ keeps it, CRuby) */
static RESULT korb_obj_eval_fenc(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, const bool inst) {
    if (LIKELY(block != NULL))
        return korb_obj_eval_impl(c, slots, self, a, block, def_env, cself, inst);
    const uint32_t saved = c->vm->load_fname_enc;   /* a nested eval must not inherit the outer name's encoding */
    c->vm->load_fname_enc = KORB_FNAME_ENC_EVAL;    /* no name yet: the body adds a given one's */
    const RESULT r = korb_obj_eval_impl(c, slots, self, a, block, def_env, cself, inst);
    c->vm->load_fname_enc = saved;
    return r;
}
static RESULT korb_m_obj_instance_eval(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_obj_eval_fenc(c, slots, self, a, block, def_env, cself, true);
}
static RESULT korb_m_mod_class_eval(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_obj_eval_fenc(c, slots, self, a, block, def_env, cself, false);
}

/* Exception#message / to_s — the stored message, or the class name if none. */
static RESULT korb_m_exc_cause(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    const korb_value v = KORB_REF_GET(self);
    return RESULT_OK(KORB_EXC_P(v) ? VAL2EXC(v)->cause : KORB_NIL);
}
/* #backtrace: the Strings.  Set from Locations (set_backtrace(caller_locations)), the
 * list is their #to_s, made once and kept on the exception as CRuby returns one Array. */
static RESULT korb_m_exc_backtrace(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value v = KORB_REF_GET(self);
    if (!KORB_EXC_P(v)) return RESULT_OK(KORB_NIL);
    const korb_value bt = VAL2EXC(v)->backtrace;
    if (!KORB_ARRAY_P(bt) || VAL2ARY(bt)->len == 0 || KORB_STRING_P(korb_ary_ptr(VAL2ARY(bt))[0])) return RESULT_OK(bt);
    const korb_value key = ID2SYM(korb_intern_lit(c->vm, "@__bt_strs", 10));
    const korb_value cached = korb_exc_ivar_get(v, key);
    if (KORB_ARRAY_P(cached)) return RESULT_OK(cached);
    const uint32_t n = VAL2ARY(bt)->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n));
    for (uint32_t i = 0; i < n; i++) {
        slots[1] = korb_ary_ptr(VAL2ARY(VAL2EXC(KORB_REF_GET(self))->backtrace))[i];   /* re-read: to_s may GC */
        const RESULT sr = korb_send(c, slots + 2, korb_intern_lit(c->vm, "to_s", 4), 0, 0);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        slots[1] = sr.value;
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), slots[1]));
    }
    korb_exc_ivar_set(c, slots + 1, self, key, slots[0]);
    return RESULT_OK(slots[0]);
}
/* NameError#name → the missing constant/method/variable name (a Symbol), or nil. */
static RESULT korb_m_exc_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    return RESULT_OK(korb_exc_ivar_get(KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__name", 7))));
}
/* NameError#receiver / NoMethodError#receiver → the object the failed call/lookup
 * targeted.  Raises ArgumentError (like CRuby) when no receiver was recorded. */
/* Tag a NameError with the missing name and the module it was looked up in. */
void korb_name_error_where(CTX *c, korb_value *slots, korb_value *excp, uint32_t name, korb_value recv) {
    slots[0] = recv;                                  /* root: the ivar sets allocate */
    korb_exc_ivar_set(c, slots + 1, KORB_REF_AT(excp), ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), ID2SYM(name));
    korb_exc_ivar_set(c, slots + 1, KORB_REF_AT(excp), ID2SYM(korb_intern_lit(c->vm, "@__receiver", 11)), slots[0]);
    korb_exc_ivar_set(c, slots + 1, KORB_REF_AT(excp), ID2SYM(korb_intern_lit(c->vm, "@__has_recv", 11)), KORB_TRUE);
}
static RESULT korb_m_exc_receiver(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value r = korb_exc_ivar_get(KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__receiver", 11)));
    if (r == KORB_NIL && korb_exc_ivar_get(KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__has_recv", 11))) != KORB_TRUE)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no receiver is available");
    return RESULT_OK(r);
}
/* NoMethodError#args → the arguments passed to the missing method (or []). */
static RESULT korb_m_nme_args(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    (void)slots;
    const korb_value v = korb_exc_ivar_get(KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__args", 7)));
    return RESULT_OK(KORB_ARRAY_P(v) ? v : KORB_NIL);   /* NoMethodError.new(msg, name): nil (CRuby) */
}
/* Exception#backtrace_locations, three answers for the prelude: the Location
 * Array a `raise obj, msg, locs` / set_backtrace stored; `false` when the user
 * set STRINGS (CRuby keeps no positions then); nil = derive from #backtrace. */
static RESULT korb_m_exc_backtrace_locations(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    const korb_value v = KORB_REF_GET(self);
    if (!KORB_EXC_P(v)) return RESULT_OK(KORB_NIL);
    const korb_value bt = VAL2EXC(v)->backtrace;
    if (!KORB_ARRAY_P(bt)) return RESULT_OK(VAL2EXC(v)->bt_user ? KORB_FALSE : KORB_NIL);
    const KorbArray *const ary = VAL2ARY(bt);
    if (ary->len == 0 && VAL2EXC(v)->bt_user) return RESULT_OK(KORB_FALSE);   /* set_backtrace([]): no positions either */
    for (uint32_t i = 0; i < ary->len; i++)
        if (KORB_STRING_P(korb_ary_ptr(ary)[i]))
            return RESULT_OK(VAL2EXC(v)->bt_user ? KORB_FALSE : KORB_NIL);
    return RESULT_OK(bt);
}
static RESULT korb_m_exc_set_backtrace(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value v = KORB_REF_GET(self);
    if (!KORB_EXC_P(v)) return RESULT_OK(KORB_NIL);
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_FROZEN)) return korb_raise_frozen(c, slots, v);
    korb_value bt = KORB_SLICE_GET(a, 0);
    /* nil, a String (wrapped in a one-element Array), or an Array whose elements
     * are all Strings / Thread::Backtrace::Location. */
    if (KORB_STRING_P(bt)) {
        slots[0] = bt;                                    /* root across the Array alloc */
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]));
        bt = slots[1];
    } else if (KORB_ARRAY_P(bt)) {
        const KorbArray *const ary = VAL2ARY(bt);
        uint32_t nstr = 0, nloc = 0;                      /* one kind or the other, not a mix (CRuby) */
        for (uint32_t i = 0; i < ary->len; i++) {
            const korb_value el = korb_ary_ptr(ary)[i];
            if (KORB_STRING_P(el)) { nstr++; continue; }
            if (KORB_OBJECT_P(el) && korb_responds_to(c, el, korb_intern_lit(c->vm, "lineno", 6))) { nloc++; continue; }
            nstr = nloc = 1;
            break;
        }
        if (nstr && nloc)
            return korb_raise(c, slots, KORB_E_TYPE, 0, "backtrace must be an Array of String or an Array of Thread::Backtrace::Location");
    } else if (bt != KORB_NIL) {
        return korb_raise(c, slots, KORB_E_TYPE, 0, "backtrace must be an Array of String or an Array of Thread::Backtrace::Location");
    }
    slots[0] = bt;                                        /* the exception may have moved above */
    if (UNLIKELY(KORB_ARRAY_P(VAL2EXC(KORB_REF_GET(self))->backtrace) && VAL2EXC(KORB_REF_GET(self))->bt_user == 0)) {
        /* a raised exception keeps its positions for #backtrace_locations (CRuby): the captured list moves to a hidden ivar */
        slots[1] = VAL2EXC(KORB_REF_GET(self))->backtrace;
        CHECK(korb_exc_ivar_set(c, slots + 2, self, ID2SYM(korb_intern_lit(c->vm, "@__bt_orig", 10)), slots[1]));
    }
    KorbException *const e = VAL2EXC(KORB_REF_GET(self));
    const bool had_bt = KORB_ARRAY_P(e->backtrace);
    ARO_STORE(c, e, &e->backtrace, slots[0]);
    e->bt_user = (slots[0] == KORB_NIL && !had_bt) ? 0 : 1;   /* set_backtrace(nil) before a raise: the raise captures its own; after one, its positions stay */
    return RESULT_OK(slots[0]);
}
/* The message as STORED (nil when never set) — Marshal dumps that, not the
 * class-name fallback #message produces. */
static RESULT korb_m_exc_raw_mesg(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    const korb_value v = KORB_REF_GET(self);
    return RESULT_OK(KORB_EXC_P(v) ? VAL2EXC(v)->msg : KORB_NIL);
}
/* Exception#__set_message — 生成済みの例外にメッセージだけ入れる。CRuby の
 * 例外はメッセージを (@ の付かない) ivar "mesg" に持つので psych の
 * build_exception が rb_iv_set で直接書ける。koruby は専用フィールドなので
 * 同じことをする入口をここに出す (private)。 */
static RESULT korb_m_exc_set_message(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    KorbException *const e = VAL2EXC(KORB_REF_GET(self));
    ARO_STORE(c, e, &e->msg, KORB_SLICE_GET(a, 0));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_exc_message(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const KorbException *e = VAL2EXC(KORB_REF_GET(self));
    if (e->msg != KORB_NIL) {
        if (KORB_STRING_P(e->msg)) return RESULT_OK(e->msg);
        slots[0] = e->msg;                                /* non-String message → rb_String: #to_str, else #to_s */
        if (KORB_OBJECT_P(slots[0]) && korb_responds_to_coerce(c, slots + 1, slots[0], korb_intern_lit(c->vm, "to_str", 6))) {
            RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL) || KORB_STRING_P(r.value)) return r;
            if (r.value != KORB_NIL) return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "String", "to_str");
        }
        return korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
    }
    /* no explicit message → the class name (exc_class for an abstract/user class,
     * else the builtin etype name), matching CRuby's default.  Use the *qualified*
     * name so a namespaced exception reads "Mod::Err", not "Err". */
    if (e->exc_class != KORB_NIL && KORB_CLASS_P(e->exc_class)) {
        char qn[256]; korb_class_qname_into(c, e->exc_class, qn, sizeof qn);
        bool ascii = true;
        for (const char *q = qn; *q; q++) if ((unsigned char)*q >= 0x80) { ascii = false; break; }
        if (qn[0] == '\0' || !ascii) {                  /* anonymous → its #to_s ("#<Class:0x...>"); non-ASCII keeps the name's encoding */
            slots[0] = e->exc_class;
            return korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
        }
        const RESULT qr = korb_str_new(c, slots, qn, (uint32_t)strlen(qn));
        if (LIKELY(qr.state == KORB_NORMAL)) KORB_STR_ENC_SET(qr.value, KORB_ENC_USASCII);   /* CRuby: the class name, US-ASCII */
        return qr;
    }
    const char *nm = korb_etype_name(e->etype);
    const RESULT nr = korb_str_new(c, slots, nm, (uint32_t)strlen(nm));
    if (LIKELY(nr.state == KORB_NORMAL)) KORB_STR_ENC_SET(nr.value, KORB_ENC_USASCII);
    return nr;
}
/* Exception#message → self.to_s (so a subclass overriding #to_s is honoured;
 * the default #to_s is korb_m_exc_message above, so no recursion). */
static RESULT korb_m_exc_message_via_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = KORB_REF_GET(self);
    return korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
}
/* Exception#inspect → "#<ClassName: message>" (or "#<ClassName>" if #to_s is
 * empty).  Uses the dispatched (overridable) #to_s for the message. */
static RESULT korb_m_exc_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value sv = KORB_REF_GET(self);
    const KorbException *const e = VAL2EXC(sv);
    char cnbuf[256];
    if (e->exc_class != KORB_NIL && KORB_CLASS_P(e->exc_class))   /* rb_class_name: not #name / #to_s, anonymous → "#<Class:0x…>" */
        korb_class_desc_into(c, e->exc_class, cnbuf, sizeof cnbuf);
    else
        snprintf(cnbuf, sizeof cnbuf, "%s", korb_etype_name(e->etype));
    slots[0] = sv;
    RESULT tr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);   /* rb_obj_as_string */
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    if (!KORB_STRING_P(tr.value)) tr = korb_any_to_s(c, slots + 1, slots[0]);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    slots[1] = tr.value;                                /* the message, parked */
    if (VAL2STR(slots[1])->len == 0) {                  /* empty → the class name */
        const RESULT cr = korb_str_new(c, slots + 2, cnbuf, (uint32_t)strlen(cnbuf));
        if (LIKELY(cr.state == KORB_NORMAL) && korb_str_bytes_ascii_p(cnbuf, (uint32_t)strlen(cnbuf)))
            KORB_STR_ENC_SET(cr.value, KORB_ENC_USASCII);
        return cr;
    }
    char head[sizeof cnbuf + 8];
    const int hn = snprintf(head, sizeof head, "#<%s:", cnbuf);
    slots[2] = UNWRAP(korb_str_new(c, slots + 2, head, (uint32_t)hn));
    KORB_STR_ENC_SET(slots[2], korb_str_bytes_ascii_p(head, (uint32_t)hn) ? KORB_ENC_BINARY : KORB_ENC_UTF8);   /* rb_str_buf_new2 is binary */
    slots[3] = UNWRAP(korb_str_new(c, slots + 3, "\n", 1));   /* rb_str_include(exc, "\n") (binary) checks the message's encoding first */
    KORB_STR_ENC_SET(slots[3], KORB_ENC_BINARY);
    uint32_t renc;
    if (!korb_str_enc_combine(c->vm, slots[1], slots[3], &renc))
        return korb_raise_enc_compat(c, slots + 3, KORB_STR_ENC(slots[1]), KORB_ENC_BINARY);
    if (memchr(korb_str_ptr(VAL2STR(slots[1])), '\n', VAL2STR(slots[1])->len)) {   /* a multi-line message is shown quoted: #<Exception:"foo\nbar"> (CRuby 3.4) */
        slots[3] = slots[1];
        const RESULT ir = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "inspect", 7), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        slots[1] = ir.value;
        if (UNLIKELY(!KORB_STRING_P(slots[1]))) {       /* rb_inspect = rb_obj_as_string: #to_s, else rb_any_to_s */
            slots[3] = slots[1];
            RESULT sr = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (!KORB_STRING_P(sr.value)) sr = korb_any_to_s(c, slots + 4, slots[3]);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            slots[1] = sr.value;
        }
    } else {
        CHECK(korb_str_cat(c, slots + 3, KORB_REF_AT(&slots[2]), " ", 1));
    }
    CHECK(korb_str_append_negotiated(c, slots + 3, KORB_REF_AT(&slots[2]), KORB_REF_AT(&slots[1])));
    CHECK(korb_str_cat(c, slots + 3, KORB_REF_AT(&slots[2]), ">", 1));
    return RESULT_OK(slots[2]);
}
/* Exception#initialize([msg]) — stores msg (the super target for a user
 * exception's `def initialize(msg); super; end`). */
static RESULT korb_m_exc_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    const korb_value sv = KORB_REF_GET(self);
    if (KORB_EXC_P(sv) && KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL)
        ARO_STORE(c, VAL2EXC(sv), &VAL2EXC(sv)->msg, KORB_SLICE_GET(a, 0));
    return RESULT_OK(sv);
}

/* ---- refinements (docs/refinements.md) -----------------------------------
 * The owner module M keeps its refinements in the class-ivar @__refinements, a
 * flat Array [target, refinement, ...].  Each refinement module R records what
 * it refines in @__refine_target and reports Refinement as its #class. */
#define KORB_IV_REFINEMENTS   "@__refinements"
#define KORB_IV_REFINE_TARGET "@__refine_target"
#define KORB_IV_REFINE_OWNER  "@__refine_owner"

/* The argument's class name, as CRuby's "wrong argument type %s" wants it. */
static const char *korb_argclass_name(korb_value v) {
    if (KORB_CLASS_P(v)) return VAL2CLASS(v)->is_module ? "Module" : "Class";
    return korb_type_name(v);
}

static korb_value korb_mod_refinements_ary(struct korb_vm *vm, korb_value mod) {
    if (!KORB_CLASS_P(mod)) return KORB_NIL;
    const korb_value v = korb_class_ivar_get(mod, ID2SYM(korb_intern(vm, KORB_IV_REFINEMENTS,
                                                                sizeof KORB_IV_REFINEMENTS - 1)));
    return KORB_ARRAY_P(v) ? v : KORB_NIL;
}

/* Append (target, refinement, owner) triples for `mod` and its ancestors to
 * `dst`; ancestors first so the module's own refinements win. */
static RESULT
korb_refine_collect(CTX *c, korb_value *slots, korb_ref dst, korb_value mod, int depth)
{
    if (!KORB_CLASS_P(mod) || depth > 8) return RESULT_OK(KORB_NIL);
    korb_ref mref = SLOTS_PUSH(slots, mod);        /* rooted: the pushes below allocate */
    const korb_value inc = VAL2CLASS(KORB_REF_GET(mref))->included;
    if (KORB_ARRAY_P(inc)) {
        const uint32_t n = VAL2ARY(inc)->len;
        for (uint32_t i = 0; i < n; i++) {
            const korb_value inc2 = VAL2CLASS(KORB_REF_GET(mref))->included;   /* re-read: the recursion may move it */
            if (!KORB_ARRAY_P(inc2) || i >= VAL2ARY(inc2)->len) break;
            CHECK(korb_refine_collect(c, slots, dst, korb_ary_ptr(VAL2ARY(inc2))[i], depth + 1));
        }
    }
    for (uint32_t i = 0; ; i += 2) {
        const korb_value ra = korb_mod_refinements_ary(c->vm, KORB_REF_GET(mref));
        if (!KORB_ARRAY_P(ra) || i + 1 >= VAL2ARY(ra)->len) break;
        slots[0] = korb_ary_ptr(VAL2ARY(ra))[i];
        slots[1] = korb_ary_ptr(VAL2ARY(ra))[i + 1];
        CHECK(korb_ary_push_val(c, slots + 2, dst, slots[0]));
        CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
        CHECK(korb_ary_push_val(c, slots + 2, dst, KORB_REF_GET(mref)));
    }
    return RESULT_OK(KORB_NIL);
}

/* Module#refine(class_or_module) { ... } */
static RESULT korb_m_mod_refine(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                NODE *block, korb_value *def_env, korb_value *cself)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(!KORB_CLASS_P(KORB_REF_GET(self))))
        return korb_raise(c, slots, KORB_E_NOMETHOD, 0, "undefined method 'refine' for main");
    if (UNLIKELY(!KORB_CLASS_P(KORB_SLICE_GET(a, 0))))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Class or Module)",
                          korb_type_name(KORB_SLICE_GET(a, 0)));
    if (UNLIKELY(block == NULL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no block given");
    if (UNLIKELY(def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC))   /* `refine(C, &pr)` */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "can't pass a Proc as a block to Module#refine");

    korb_ref oref = SLOTS_PUSH(slots, KORB_REF_GET(self));      /* the owner module M */
    korb_ref tref = SLOTS_PUSH(slots, KORB_SLICE_GET(a, 0));    /* the refined class/module */
    const korb_value ivsym = ID2SYM(korb_intern(vm, KORB_IV_REFINEMENTS, sizeof KORB_IV_REFINEMENTS - 1));

    /* find-or-create the anonymous refinement module for this target */
    korb_value refi = KORB_NIL;
    { const korb_value ra = korb_mod_refinements_ary(vm, KORB_REF_GET(oref));
      if (KORB_ARRAY_P(ra))
          for (uint32_t i = 0; i + 1 < VAL2ARY(ra)->len; i += 2)
              if (korb_ary_ptr(VAL2ARY(ra))[i] == KORB_REF_GET(tref))
                  { refi = korb_ary_ptr(VAL2ARY(ra))[i + 1]; break; } }
    if (!KORB_CLASS_P(refi)) {
        refi = UNWRAP(korb_class_new(c, slots, 0, KORB_NIL));     /* anonymous module */
        VAL2CLASS(refi)->is_module = 1;
        korb_ref rref = SLOTS_PUSH(slots, refi);
        { const korb_value rc = korb_const_get(vm, korb_intern_lit(vm, "Refinement", 10));
          if (KORB_CLASS_P(rc)) korb_klass_override_set(c, KORB_REF_GET(rref), rc); }
        CHECK(korb_class_ivar_set(c, slots, rref,
                                  ID2SYM(korb_intern(vm, KORB_IV_REFINE_TARGET, sizeof KORB_IV_REFINE_TARGET - 1)),
                                  KORB_REF_GET(tref)));
        CHECK(korb_class_ivar_set(c, slots, rref,
                                  ID2SYM(korb_intern(vm, KORB_IV_REFINE_OWNER, sizeof KORB_IV_REFINE_OWNER - 1)),
                                  KORB_REF_GET(oref)));
        if (korb_mod_refinements_ary(vm, KORB_REF_GET(oref)) == KORB_NIL) {
            slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 4));
            CHECK(korb_class_ivar_set(c, slots + 1, oref, ivsym, slots[0]));
        }
        slots[0] = korb_mod_refinements_ary(vm, KORB_REF_GET(oref));
        { korb_ref ra = KORB_REF_AT(&slots[0]);
          CHECK(korb_ary_push_val(c, slots + 1, ra, KORB_REF_GET(tref)));
          CHECK(korb_ary_push_val(c, slots + 1, ra, KORB_REF_GET(rref))); }
        refi = KORB_REF_GET(rref);
    }

    slots[0] = refi;                                  /* R: the block's self and the return value */
    korb_ref rref = KORB_REF_AT(&slots[0]);
    /* Inside a refine block ALL of the owner's refinements are active, and a
     * refine that runs LATER joins them (CRuby resolves through the module, not
     * a snapshot) — so record a late-bound (nil, nil, owner) entry. */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 2, 8));
    { korb_ref dst = KORB_REF_AT(&slots[1]);
      for (uint32_t i = 0; ; i++) {
          const korb_value cur = c->refinements;
          if (!KORB_ARRAY_P(cur) || i >= VAL2ARY(cur)->len) break;
          CHECK(korb_ary_push_val(c, slots + 2, dst, korb_ary_ptr(VAL2ARY(cur))[i]));
      }
      CHECK(korb_ary_push_val(c, slots + 2, dst, KORB_NIL));
      CHECK(korb_ary_push_val(c, slots + 2, dst, KORB_NIL));
      CHECK(korb_ary_push_val(c, slots + 2, dst, KORB_REF_GET(oref))); }
    if (block != NULL && block != KORB_BLK_CPROC) {   /* korb_block_home_refinements: the block's own scope */
        korb_nodetab_set(&vm->dmref, block, slots[1]);
    }
    korb_cref_push(c);
    korb_refine_push(c);                              /* nothing may raise between here and the pop */
    c->refinements = slots[1];
    c->def_definee = KORB_REF_GET(rref);             /* `def` lands on the refinement module */
    c->cvar_cref = KORB_NIL;
    vm->refinements_active = true;
    korb_caches_flush(vm);   /* every activation: a site cached while no set was active may now be under one */
    RESULT r;
    slots[2] = KORB_REF_GET(rref);                   /* (unused: CRuby passes no block argument) */
    if (block == KORB_BLK_CPROC)
        r = korb_block_yield(c, slots + 3, block, def_env, &slots[2], 0, cself);
    else if (def_env == KORB_BLK_FWD) {
        slots[3] = VAL2PROC(*cself)->env;
        r = korb_block_yield(c, slots + 4, block, (korb_value *)(uintptr_t)slots[3], &slots[2], 0, &slots[0]);
    } else
        r = korb_block_yield(c, slots + 3, block, def_env, &slots[2], 0, &slots[0]);
    korb_cref_pop(c);
    korb_refine_pop(c);
    if (UNLIKELY(r.state != KORB_NORMAL && r.state != KORB_BREAK)) return r;
    /* a refined basic operator has to deopt the arithmetic/compare nodes, which
     * are keyed on the REFINED class — announce them there. */
    { const KorbClass *const rk = VAL2CLASS(KORB_REF_GET(rref));
      for (uint32_t i = 0; i < rk->method_cnt; i++)
          korb_check_basic_op_redef(c, KORB_REF_GET(tref), rk->methods[i]->mid); }
    return RESULT_OK(KORB_REF_GET(rref));
}

/* Module#using(mod) / main.using(mod) — activate mod's refinements for the rest
 * of the running lexical scope. */
static RESULT korb_m_mod_using(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(KORB_SLICE_LEN(a) != 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)",
                          KORB_SLICE_LEN(a));
    const korb_value mod = KORB_SLICE_GET(a, 0);
    {   /* only main and a module have #using: Kernel has none (CRuby) */
        const korb_value sv = KORB_REF_GET(self);
        if (UNLIKELY(!KORB_CLASS_P(sv) && !(KORB_OBJECT_P(sv) && KORB_OBJ_MAIN_P(sv))))
            return korb_raise(c, slots, KORB_E_NOMETHOD, 0, "undefined method 'using' for %s",
                              korb_recv_desc(c, slots, sv, (char[128]){0}, 128));
    }
    /* A Proc#refined body carries its own activation set and is not a toplevel
     * scope, so `using` there is refused (CRuby raises the same for a method). */
    if (UNLIKELY(c->refine_sealed != KORB_NIL && c->refinements == c->refine_sealed))
        return korb_raise(c, slots, KORB_E_RUNTIME, 0, "%s is not permitted in a proc with refinements",
                          KORB_CLASS_P(KORB_REF_GET(self)) ? "Module#using" : "main.using");
    {   /* called from a method (or a block in one): CRuby refuses — the scope is the method's, not a file / class body */
        const korb_value fl = c->cfunc_link;
        const korb_value *const cf = fl != 0 ? korb_flink_ptr(fl) : NULL;
        const korb_value *const caller = (cf != NULL && cf > c->slots && cf < c->slots_limit) ? korb_link_base(c, cf + KORB_FLINK_OFF) : NULL;
        if (caller != NULL && korb_frame_in_method_p(c, caller))
            return korb_raise(c, slots, KORB_E_RUNTIME, 0, KORB_CLASS_P(KORB_REF_GET(self)) ? "Module#using is not permitted in methods"
                                                                                       : "main.using is permitted only at toplevel");
        if (caller != NULL && KORB_CLASS_P(KORB_REF_GET(self)) && caller[-1] != KORB_REF_GET(self))
            return korb_raise(c, slots, KORB_E_RUNTIME, 0, "Module#using is not called on self");   /* Module.new.send(:using, M) in another body */
        if (caller != NULL && !KORB_CLASS_P(KORB_REF_GET(self)) && (korb_id_get(caller) & 7u) == KORB_FID_BLOCK) {
            const NODE *const e = (const NODE *)(uintptr_t)(korb_id_get(caller) & ~(korb_value)7u);
            if (korb_bt_known_ptr(c->vm, (uintptr_t)e) && e->head.kind == &kind_node_entry && (e->u.node_entry.body_label != 0 || e->u.node_entry.blk_label != 0))
                return korb_raise(c, slots, KORB_E_RUNTIME, 0, "main.using is permitted only at toplevel");   /* a class / module body, or a block in one */
        }
    }
    if (UNLIKELY(!KORB_CLASS_P(mod) || !VAL2CLASS(mod)->is_module))   /* after the scope checks (CRuby) */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Module)",
                          korb_coerce_name(c, mod));
    korb_ref mref = SLOTS_PUSH(slots, mod);
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 8));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {          /* the running scope's set first: a later `using` wins */
        const korb_value cur = c->refinements;
        if (!KORB_ARRAY_P(cur) || i >= VAL2ARY(cur)->len) break;
        CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(VAL2ARY(cur))[i]));
    }
    /* a body's first `using`: a (nil, body's module, nil) mark starts its cref (korb_refined_exact, import_methods) */
    if ((KORB_CLASS_P(KORB_REF_GET(self)) || (KORB_ARRAY_P(c->refinements) && VAL2ARY(c->refinements)->len > 0)) &&
        c->refine_n > 0 && c->refine_saved[c->refine_n - 1] == c->refinements) {
        CHECK(korb_ary_push_val(c, slots + 1, dst, KORB_NIL));
        CHECK(korb_ary_push_val(c, slots + 1, dst, KORB_CLASS_P(KORB_REF_GET(self)) ? KORB_REF_GET(self) : KORB_NIL));
        CHECK(korb_ary_push_val(c, slots + 1, dst, KORB_NIL));
    }
    CHECK(korb_refine_collect(c, slots + 1, dst, KORB_REF_GET(mref), 0));
    c->refinements = KORB_REF_GET(dst);
    vm->refinements_active = true;
    {   /* a file's top level: a block written there and reified in a method of another set (minitest's describe / it
         * in sequel's specs, whose `using` sits in a top-level `if`) takes it back (korb_block_home_refinements) */
        const korb_value fl = c->cfunc_link;
        const korb_value *const cf = fl != 0 ? korb_flink_ptr(fl) : NULL;
        const korb_value *const caller = (cf != NULL && cf > c->slots && cf < c->slots_limit) ? korb_link_base(c, cf + KORB_FLINK_OFF) : NULL;
        if (caller != NULL && !KORB_CLASS_P(KORB_REF_GET(self)) && (korb_id_get(caller) & 7u) == KORB_FID_MAIN) {
            if (vm->top_refinements == KORB_NIL) vm->top_refinements = UNWRAP(korb_hash_new(c, slots + 1, 4));
            slots[1] = vm->top_refinements;
            slots[2] = LONG2FIX((korb_sword_t)(korb_id_get(caller) >> 32));
            CHECK(korb_hash_set(c, slots + 3, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), KORB_REF_GET(dst)));
        } else if (caller != NULL && (korb_id_get(caller) & 7u) == KORB_FID_BLOCK) {
            /* a block's body (hexapdf's `describe ... do using X; it ... end`): its entry → the set, which a block
             * written after it finds walking out (korb_block_home_refinements, as for a define_method'd body) */
            korb_nodetab_set(&vm->dmref, (const void *)(uintptr_t)(korb_id_get(caller) & ~(korb_value)7u), KORB_REF_GET(dst));
        }
    }
    korb_caches_flush(vm);   /* every activation: a site cached while no set was active may now be under one */
    return RESULT_OK(KORB_REF_GET(self));
}

/* Proc#refined(*mods) (Ruby 4.1) — a copy of the receiver whose body runs with
 * `mods`' refinements activated, on top of whatever set the receiver already
 * carries (so chaining accumulates and the last module wins).  No modules at all
 * answers the receiver itself; only a block-backed Proc can be refined. */
static RESULT korb_m_proc_refined(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n == 0) return RESULT_OK(KORB_REF_GET(self));
    for (uint32_t i = 0; i < n; i++) {
        const korb_value m = KORB_SLICE_GET(a, i);
        if (UNLIKELY(!KORB_CLASS_P(m) || !VAL2CLASS(m)->is_module))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Module)",
                              korb_coerce_name(c, m));
    }
    { const struct Node *const iseq = VAL2PROC(KORB_REF_GET(self))->iseq;
      if (UNLIKELY(iseq == NULL || iseq == KORB_BLK_CPROC))
          return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "Proc is not created from a Ruby block"); }

    slots[0] = KORB_REF_GET(self);                   /* the source proc, rooted across every alloc */
    /* The class override a Proc subclass instance carries — read before the
     * copy, dropped when it is a singleton (those methods are not inherited). */
    slots[1] = (((const AroObjectHeader *)(uintptr_t)slots[0])->flags & KORB_FL_HAS_KLASS)
               ? korb_klass_override_get(vm, slots[0]) : KORB_NIL;
    slots[2] = UNWRAP(korb_ary_new(c, slots + 3, 8));
    korb_ref dst = KORB_REF_AT(&slots[2]);
    for (uint32_t i = 0; ; i++) {                     /* the receiver's own set first: a later module wins */
        const korb_value cur = VAL2PROC(slots[0])->refine_set;
        if (!KORB_ARRAY_P(cur) || i >= VAL2ARY(cur)->len) break;
        CHECK(korb_ary_push_val(c, slots + 3, dst, korb_ary_ptr(VAL2ARY(cur))[i]));
    }
    for (uint32_t i = 0; i < n; i++)
        CHECK(korb_refine_collect(c, slots + 3, dst, KORB_SLICE_GET(a, i), 0));

    KorbProc *const np = korb_alloc(c, slots + 3, sizeof(KorbProc), KORB_OBJ_PROC);
    const KorbProc *const sp = VAL2PROC(slots[0]);    /* re-read: the alloc may have moved it */
    np->iseq = sp->iseq; np->sym_mid = sp->sym_mid; np->is_lambda = sp->is_lambda;
    np->refined_copy = 1;
    ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->env,        sp->env);
    ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->self,       sp->self);
    ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->refine_set, KORB_REF_GET(dst));
    ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->eval_cref, sp->eval_cref);
    ARO_STORE(c, np, (korb_value *)(uintptr_t)&np->eval_outer_cref, sp->eval_outer_cref);
    slots[3] = (korb_value)np;
    if (KORB_CLASS_P(slots[1]) && !VAL2CLASS(slots[1])->is_singleton)
        korb_klass_override_set(c, slots[3], slots[1]);
    vm->refinements_active = true;
    korb_caches_flush(vm);   /* every activation: a site cached while no set was active may now be under one */
    return RESULT_OK(slots[3]);
}

/* Module.used_refinements / Module.used_modules — column 1 / column 2 of the
 * active set, de-duplicated (exposed through the prelude). */
static RESULT korb_used_column(CTX *c, korb_value *slots, uint32_t col)
{
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 4));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    /* CRuby keeps one chain per refined class, classes in the order first refined, each chain newest first */
    const uint32_t n = KORB_ARRAY_P(c->refinements) ? VAL2ARY(c->refinements)->len / 3 : 0;
    for (uint32_t g = 0; g < n; g++)
    for (uint32_t t = n; t-- > 0; ) {
        const korb_value cur = c->refinements;
        if (!KORB_ARRAY_P(cur) || 3 * n > VAL2ARY(cur)->len) break;
        const korb_value *const tr = korb_ary_ptr(VAL2ARY(cur));
        bool first = true;                           /* g leads its group: no earlier triple has its target */
        for (uint32_t h = 0; h < g && first; h++) if (tr[3 * h] == tr[3 * g]) first = false;
        if (!first || tr[3 * t] != tr[3 * g]) continue;
        const korb_value v = tr[3 * t + col];
        if (v == KORB_NIL || (tr[3 * t] == KORB_NIL && tr[3 * t + 2] == KORB_NIL)) continue;   /* a late-bound refine-block entry, or a cref mark */
        bool seen = false;
        const KorbArray *const d = VAL2ARY(KORB_REF_GET(dst));
        for (uint32_t j = 0; j < d->len; j++) if (korb_ary_ptr(d)[j] == v) { seen = true; break; }
        if (seen) continue;
        slots[1] = v;
        CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Registered as REAL singleton methods on Module: a prelude wrapper would be an
 * ISEQ frame, and korb_invoke_method resets the scope to the wrapper's own
 * (empty) refinement set before the body runs. */
/* Refinement#import_methods(*mods) — copy each module's OWN Ruby-defined methods
 * into the refinement (they then dispatch with the refinement's scope).  Reached
 * from the prelude wrapper, which passes the refinement and the module Array. */
/* __korb_mark_native(mod) — mod stands in for a CRuby C extension: an internal (no `@`) ivar,
 * so #instance_variables does not show it */
static RESULT korb_bi_mark_native(CTX *c, korb_value *slots, korb_slice a)
{
    if (KORB_SLICE_LEN(a) != 1 || !KORB_CLASS_P(KORB_SLICE_GET(a, 0))) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong arguments");
    slots[0] = KORB_SLICE_GET(a, 0);
    CHECK(korb_class_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(c->vm, "__korb_native", 13)), KORB_TRUE));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_bi_refinement_import(CTX *c, korb_value *slots, korb_slice a)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(KORB_SLICE_LEN(a) != 2 || !KORB_CLASS_P(KORB_SLICE_GET(a, 0)) ||
                 !KORB_ARRAY_P(KORB_SLICE_GET(a, 1))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong arguments");
    korb_ref rref = SLOTS_PUSH(slots, KORB_SLICE_GET(a, 0));   /* the refinement module */
    korb_ref mref = SLOTS_PUSH(slots, KORB_SLICE_GET(a, 1));   /* the argument Array */
    /* An imported body sees the owner's refinements as they are now, not the set around the refine block
     * (CRuby: the method's cref without refinements, then the refine block's activated table). */
    slots[0] = KORB_NIL;
    { const korb_value owner = korb_class_ivar_get(KORB_REF_GET(rref),
                              ID2SYM(korb_intern(vm, KORB_IV_REFINE_OWNER, sizeof KORB_IV_REFINE_OWNER - 1)));
      if (KORB_CLASS_P(owner)) {
          slots[1] = owner;
          slots[0] = UNWRAP(korb_ary_new(c, slots + 2, 6));
          korb_ref sc = KORB_REF_AT(&slots[0]);
          for (uint32_t i = 0; ; i += 2) {
              const korb_value ra = korb_mod_refinements_ary(vm, slots[1]);
              if (!KORB_ARRAY_P(ra) || i + 1 >= VAL2ARY(ra)->len) break;
              slots[2] = korb_ary_ptr(VAL2ARY(ra))[i];
              slots[3] = korb_ary_ptr(VAL2ARY(ra))[i + 1];
              CHECK(korb_ary_push_val(c, slots + 4, sc, slots[2]));
              CHECK(korb_ary_push_val(c, slots + 4, sc, slots[3]));
              CHECK(korb_ary_push_val(c, slots + 4, sc, slots[1]));
          }
      } }
    const uint32_t n = VAL2ARY(KORB_REF_GET(mref))->len;
    if (UNLIKELY(n == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    /* every argument is type-checked BEFORE anything is imported (CRuby) */
    for (uint32_t i = 0; i < n; i++) {
        const korb_value m = korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i];
        if (!KORB_CLASS_P(m) || !VAL2CLASS(m)->is_module)
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Module)",
                              korb_argclass_name(m));
    }
    for (uint32_t i = 0; i < n; i++) {
        { const korb_value m = korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i];
          const KorbClass *const mk = VAL2CLASS(m);
          if (mk->included != KORB_NIL || mk->prepended != KORB_NIL) {
              char nm[224]; korb_class_desc_into(c, m, nm, sizeof nm);
              CHECK(korb_warn_caller_r(c, slots + 1, a.p + KORB_FLINK_OFF, "%s has ancestors, but Refinement#import_methods doesn't import their methods", nm));
          } }
        /* a non-Ruby method aborts here — the modules before this one stay imported */
        { const korb_value m = korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i];   /* re-read: the warn dispatched */
          const KorbClass *const mk = VAL2CLASS(m);
          /* a module koruby writes in Ruby in place of a C extension (lib/zlib.rb) is C to CRuby */
          const bool native = KORB_TRUTHY(korb_class_ivar_get(m, ID2SYM(korb_intern_lit(vm, "__korb_native", 13))));
          for (uint32_t j = 0; j < mk->method_cnt; j++) {
              const uint8_t k = mk->methods[j]->kind;
              if (native || k != KORB_METHOD_ISEQ || mk->methods[j]->orig_mid != mk->methods[j]->mid) {   /* attr_* and an alias are not Ruby code either (CRuby) */
                  char nm[224]; korb_class_desc_into(c, m, nm, sizeof nm);
                  return korb_raise(c, slots, KORB_E_ARGUMENT, 0,
                                    "Can't import method which is not defined with Ruby code: %s#%s",
                                    nm, korb_sym_name(vm, mk->methods[j]->mid));
              }
          } }
        { const korb_value m = korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i];
          const KorbClass *const mk = VAL2CLASS(m);
          const uint32_t mcnt = mk->method_cnt;
          for (uint32_t j = 0; j < mcnt; j++) {
              /* the enclosing scopes' `using`s, then the owner's refinements over them */
              slots[1] = slots[0];
              { const korb_value os = VAL2CLASS(korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i])->methods[j]->refine_set;
                if (KORB_ARRAY_P(os) && VAL2ARY(os)->len > 0 && KORB_ARRAY_P(slots[0])) {
                    slots[2] = os;
                    slots[1] = UNWRAP(korb_ary_new(c, slots + 3, 8));
                    korb_ref dsc = KORB_REF_AT(&slots[1]);
                    /* the defining body's own `using`s are dropped, the enclosing scopes' stay (CRuby: the cref without refinements) */
                    uint32_t lim = VAL2ARY(slots[2])->len;   /* slots[2], not os: korb_ary_new may have moved it */
                    for (uint32_t q = 0; q + 2 < VAL2ARY(slots[2])->len; q += 3) {
                        const korb_value *const ov = korb_ary_ptr(VAL2ARY(slots[2]));
                        if (ov[q] == KORB_NIL && ov[q + 2] == KORB_NIL && ov[q + 1] == korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i]) lim = q;
                    }
                    for (uint32_t q = 0; KORB_ARRAY_P(slots[2]) && q + 2 < lim && q + 2 < VAL2ARY(slots[2])->len; q += 3) {
                        /* a class the owner refines takes only the owner's refinements (CRuby) */
                        const korb_value t = korb_ary_ptr(VAL2ARY(slots[2]))[q];
                        bool owned = false;
                        for (uint32_t r = 0; t != KORB_NIL && r + 2 < VAL2ARY(slots[0])->len && !owned; r += 3)
                            owned = korb_ary_ptr(VAL2ARY(slots[0]))[r] == t;
                        if (owned) continue;
                        for (uint32_t e = 0; e < 3; e++)
                            CHECK(korb_ary_push_val(c, slots + 3, dsc, korb_ary_ptr(VAL2ARY(slots[2]))[q + e]));
                    }
                    for (uint32_t q = 0; KORB_ARRAY_P(slots[0]) && q < VAL2ARY(slots[0])->len; q++)
                        CHECK(korb_ary_push_val(c, slots + 3, dsc, korb_ary_ptr(VAL2ARY(slots[0]))[q]));
                } }
              /* no GC below: method slots are libc; the module is re-read (the pushes above may move it) */
              const struct korb_method tmp = *VAL2CLASS(korb_ary_ptr(VAL2ARY(KORB_REF_GET(mref)))[i])->methods[j];
              struct korb_method *const dst =
                  korb_class_method_slot(c->vm, VAL2CLASS(KORB_REF_GET(rref)), tmp.mid);
              *dst = tmp;
              dst->owner = KORB_REF_GET(rref);
              dst->refine_set = slots[1];
          } }
        korb_caches_flush(vm);
    }
    return RESULT_OK(KORB_REF_GET(rref));
}
static RESULT korb_m_used_refinements(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; (void)a; return korb_used_column(c, slots, 1); }
static RESULT korb_m_used_modules(CTX *c, korb_value *slots, korb_ref self, korb_slice a)     { (void)self; (void)a; return korb_used_column(c, slots, 2); }

