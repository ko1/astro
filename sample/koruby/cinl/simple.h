/* small C methods (cinls.h): the whole method, or its common case */
#define KORB_CINL_OBJ_EQUAL(X)  X(OBJ_EQUAL,  korb_m_obj_equal,  1, { return KORB_CINL_BOOL(cinl_self == cinl_a0); })
#define KORB_CINL_SYM_TO_SYM(X) X(SYM_TO_SYM, korb_m_sym_to_sym, 0, { return RESULT_OK(cinl_self); })
#define KORB_CINL_INT_SELF(X)   X(INT_SELF,   korb_m_int_self,   0, { return RESULT_OK(cinl_self); })
#define KORB_CINL_ARY_LEN(X)    X(ARY_LEN,    korb_m_ary_len,    0, { return RESULT_OK(LONG2FIX(VAL2ARY(cinl_self)->len)); })
/* Module#===: the receiver is the module */
#define KORB_CINL_MOD_CASE_EQ(X) X(MOD_CASE_EQ, korb_m_class_case_eq, 1, { return KORB_CINL_BOOL(korb_kind_of_p(c, cinl_a0, cinl_self)); })
/* a module argument; anything else raises in the general code */
#define KORB_CINL_OBJ_IS_A(X)   X(OBJ_IS_A,   korb_m_obj_is_a,   1, { \
        if (LIKELY(KORB_CLASS_P(cinl_a0))) return KORB_CINL_BOOL(korb_kind_of_p(c, cinl_self, cinl_a0)); \
    })
/* a String with no class word of its own (no subclass, no singleton) is its own to_s */
#define KORB_CINL_STR_TO_S(X)   X(STR_TO_S,   korb_m_str_to_s,   0, { \
        if (LIKELY(AROH_IS_GC_OBJECT(cinl_self) && KORB_STRING_P(cinl_self) && \
                   !(((const AroObjectHeader *)(uintptr_t)cinl_self)->flags & KORB_FL_HAS_KLASS))) return RESULT_OK(cinl_self); \
    })
/* a Fixnum index; #to_int and the errors are the general code's */
#define KORB_CINL_STR_GETBYTE(X) X(STR_GETBYTE, korb_m_str_getbyte, 1, { \
        if (LIKELY(FIXNUM_P(cinl_a0))) { \
            const KorbString *const s_ = VAL2STR(cinl_self); \
            korb_sword_t i_ = FIX2LONG(cinl_a0); \
            if (i_ < 0) i_ += s_->len; \
            if (i_ < 0 || (uintptr_t)i_ >= (uintptr_t)s_->len) return RESULT_OK(KORB_NIL); \
            return RESULT_OK(LONG2FIX((unsigned char)korb_str_ptr(s_)[i_])); \
        } \
    })
/* Math.sqrt of a positive flonum / Fixnum whose root is a flonum (W79, -DKORB_W79_SQRT): 0, negatives, NaN, the rest are the function's */
#define KORB_CINL_MATH_SQRT(X)  X(MATH_SQRT,  korb_m_math_sqrt,  1, { \
        double d_ = -1.0; \
        if (LIKELY(FLONUM_P(cinl_a0))) d_ = korb_flo2d(cinl_a0); \
        else if (FIXNUM_P(cinl_a0) && LIKELY(!c->vm->num_to_f_redefined)) d_ = (double)FIX2LONG(cinl_a0); \
        if (LIKELY(d_ > 0.0)) { const korb_value r_ = korb_d2flo(__builtin_sqrt(d_)); if (LIKELY(r_ != 0)) return RESULT_OK(r_); } \
    })
/* first / last without a count (the functions are variadic: KORB_CINL_FNV) */
#define KORB_CINL_ARY_FIRST(X)  X(ARY_FIRST,  korb_m_ary_first,  0, { \
        const KorbArray *const a_ = VAL2ARY(cinl_self); return RESULT_OK(a_->len ? korb_ary_ptr(a_)[0] : KORB_NIL); \
    })
#define KORB_CINL_ARY_LAST(X)   X(ARY_LAST,   korb_m_ary_last,   0, { \
        const KorbArray *const a_ = VAL2ARY(cinl_self); return RESULT_OK(a_->len ? korb_ary_ptr(a_)[a_->len - 1] : KORB_NIL); \
    })
