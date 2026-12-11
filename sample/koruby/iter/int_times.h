/* Integer#times for a Fixnum self: 0, 1, ..., self - 1 (iters.h) */
#define KORB_ITER_TIMES(X) X(TIMES, "times", 0, KORB_C_INTEGER, \
    const korb_value rv = KORB_ITER_RECV; korb_sword_t i = 0;, \
    FIXNUM_P(rv), \
    i < FIX2LONG(rv), LONG2FIX(i), i++)
