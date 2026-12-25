/* C methods whose common case is written once and expanded both in the method's own C function (KORB_CINL_FN,
 * builtins/) and as a body node (node.def node_m_<K>) of a send site whose profile names that function.
 * Each file defines KORB_CINL_<K>(X) as X(K, function, argc, BODY): BODY returns a RESULT for the cases it covers and
 * falls through otherwise (having done nothing the general code would see); it reads the receiver as cinl_self and
 * the first argument as cinl_a0, and may use `c`.  It must not allocate or call Ruby.  The site runs it once the
 * receiver's class is the cache's ckey, i.e. exactly when the function itself would run. */
#ifndef KORB_CINL_CINLS_H
#define KORB_CINL_CINLS_H
/* true / false without a branch */
#define KORB_CINL_BOOL(x) RESULT_OK(KORB_FALSE + ((korb_value)(unsigned)!!(x) << 4))
#include "nil_q.h"
#include "empty_q.h"
#include "hash_key.h"
#include "simple.h"
/* every one, in enum korb_cinl's order: the functions without a block parameter, then those with one */
#define KORB_CINLS(X) KORB_CINLS_PLAIN(X) KORB_CINLS_BLK(X)
#define KORB_CINLS_BLK(X) KORB_CINL_HASH_FETCH(X)
#define KORB_CINLS_PLAIN(X) KORB_CINL_OBJ_NIL_Q(X) KORB_CINL_NIL_NIL_Q(X) \
    KORB_CINL_STR_EMPTY(X) KORB_CINL_ARY_EMPTY(X) KORB_CINL_HASH_EMPTY(X) \
    KORB_CINL_HASH_KEY_Q(X) KORB_CINL_HASH_AREF(X) \
    KORB_CINL_OBJ_EQUAL(X) KORB_CINL_SYM_TO_SYM(X) KORB_CINL_INT_SELF(X) KORB_CINL_ARY_LEN(X) \
    KORB_CINL_OBJ_IS_A(X) KORB_CINL_STR_TO_S(X) KORB_CINL_STR_GETBYTE(X) KORB_CINL_ARY_FIRST(X) KORB_CINL_ARY_LAST(X) KORB_CINL_MOD_CASE_EQ(X) KORB_CINLS_W79(X)
#ifdef KORB_W79_SQRT
#define KORB_CINLS_W79(X) KORB_CINL_MATH_SQRT(X)
#else
#define KORB_CINLS_W79(X)
#endif
#define KORB_CINL_E(K, FN, AC, ...) KORB_CINL_##K,
enum korb_cinl { KORB_CINL_NONE = 0, KORB_CINLS(KORB_CINL_E) KORB_CINL_N };
#undef KORB_CINL_E
/* in the method's own function (self, a): the body, then (when it falls through) the general code that follows */
#define KORB_CINL_FN(K, FN, AC, ...) { \
        const korb_value cinl_self = KORB_REF_GET(self); const korb_value cinl_a0 = (AC) >= 1 ? KORB_SLICE_GET(a, 0) : 0; \
        (void)cinl_self; (void)cinl_a0; __VA_ARGS__ }
/* the same in a variadic function: only a call with the body's argument count */
#define KORB_CINL_FNV(K, FN, AC, ...) if (KORB_SLICE_LEN(a) == (AC)) KORB_CINL_FN(K, FN, AC, __VA_ARGS__)
/* a body node: the receiver and the arguments staged below the cursor; KORB_UNDEF = not this case */
#define KORB_CINL_NODE(K, FN, AC, ...) { \
        const korb_value cinl_self = slots[-(AC) - 1]; const korb_value cinl_a0 = (AC) >= 1 ? slots[-(AC)] : 0; \
        (void)cinl_self; (void)cinl_a0; __VA_ARGS__ } return RESULT_OK(KORB_UNDEF);
#endif
