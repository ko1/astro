/* String#empty? / Array#empty? / Hash#empty? (cinls.h) */
#define KORB_CINL_STR_EMPTY(X)  X(STR_EMPTY,  korb_m_str_empty,  0, { return KORB_CINL_BOOL(VAL2STR(cinl_self)->len == 0); })
#define KORB_CINL_ARY_EMPTY(X)  X(ARY_EMPTY,  korb_m_ary_empty,  0, { return KORB_CINL_BOOL(VAL2ARY(cinl_self)->len == 0); })
#define KORB_CINL_HASH_EMPTY(X) X(HASH_EMPTY, korb_m_hash_empty, 0, { return KORB_CINL_BOOL(VAL2HASH(cinl_self)->len == 0); })
