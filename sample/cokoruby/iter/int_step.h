/* Integer#step(limit, by) for Fixnums whose last step stays a Fixnum; a zero step is the builtin's error (iters.h) */
#define KORB_ITER_STEP(X) X(STEP, "step", 2, KORB_C_INTEGER, \
    const korb_value rv = KORB_ITER_RECV; const korb_value lv = KORB_ITER_ARG(0); const korb_value sv = KORB_ITER_ARG(1); \
    const korb_sword_t lim = FIXNUM_P(lv) ? FIX2LONG(lv) : 0; const korb_sword_t by = FIXNUM_P(sv) ? FIX2LONG(sv) : 0; \
    korb_sword_t i = FIXNUM_P(rv) ? FIX2LONG(rv) : 0;, \
    FIXNUM_P(rv) && FIXNUM_P(lv) && FIXNUM_P(sv) && by != 0 && (by > 0 ? lim <= FIXNUM_MAX - by : lim >= FIXNUM_MIN - by), \
    (by > 0 ? i <= lim : i >= lim), LONG2FIX(i), i += by)
