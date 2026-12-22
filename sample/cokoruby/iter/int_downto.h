/* Integer#downto for Fixnums; a user's Integer#< is numeric.rb's loop (korb_int_iter) (iters.h) */
#define KORB_ITER_DOWNTO(X) X(DOWNTO, "downto", 1, KORB_C_INTEGER, \
    const korb_value rv = KORB_ITER_RECV; const korb_value lv = KORB_ITER_ARG(0); \
    korb_sword_t i = FIXNUM_P(rv) ? FIX2LONG(rv) : 0;, \
    FIXNUM_P(rv) && FIXNUM_P(lv) && !c->basic_op_redefined, \
    i >= FIX2LONG(lv), LONG2FIX(i), i--)
