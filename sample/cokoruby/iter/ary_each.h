/* Array#each: re-reads the array each time, as the block may change or move it (iters.h) */
#define KORB_ITER_EACH(X) X(EACH, "each", 0, KORB_C_ARRAY, \
    uint32_t i = 0;, \
    KORB_ARRAY_P(KORB_ITER_RECV), \
    i < VAL2ARY(KORB_ITER_RECV)->len, korb_ary_ptr(VAL2ARY(KORB_ITER_RECV))[i], i++)
