/* Hash#key? and Hash#[] (cinls.h) for a key whose equality is the VM's own (korb_hash_find_ctx's fast side): the
 * lookup in place.  Hash#[] covers the hit; a miss is the general code's (#default, default_proc). */
#define KORB_CINL_HASH_PLAIN_KEY(h, k) \
    LIKELY(!((h)->head.flags & KORB_FL_CMP_BY_ID) && !korb_eq_needs_send(k) && !korb_key_hash_redef_p(c->vm, (k)))
#define KORB_CINL_HASH_KEY_Q(X) X(HASH_KEY_Q, korb_m_hash_key_q, 1, { \
        const KorbHash *const h_ = VAL2HASH(cinl_self); const korb_value k_ = cinl_a0; \
        if (KORB_CINL_HASH_PLAIN_KEY(h_, k_)) return KORB_CINL_BOOL(korb_hash_find_inl(h_, k_) >= 0); \
    })
/* Hash#fetch(key) on a hit; the miss (block, KeyError) is the general code's */
#define KORB_CINL_HASH_FETCH(X) X(HASH_FETCH, korb_m_hash_fetch, 1, { \
        const KorbHash *const h_ = VAL2HASH(cinl_self); const korb_value k_ = cinl_a0; \
        if (KORB_CINL_HASH_PLAIN_KEY(h_, k_)) { \
            const int32_t i_ = korb_hash_find_inl(h_, k_); \
            if (i_ >= 0) return RESULT_OK(korb_hash_pairs(h_)[2 * i_ + 1]); \
        } \
    })
#define KORB_CINL_HASH_AREF(X) X(HASH_AREF, korb_m_hash_aref, 1, { \
        const KorbHash *const h_ = VAL2HASH(cinl_self); const korb_value k_ = cinl_a0; \
        if (KORB_CINL_HASH_PLAIN_KEY(h_, k_)) { \
            const int32_t i_ = korb_hash_find_inl(h_, k_); \
            if (i_ >= 0) return RESULT_OK(korb_hash_pairs(h_)[2 * i_ + 1]); \
        } \
    })
