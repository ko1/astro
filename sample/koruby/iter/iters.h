/* Builtin block iterators whose loop is written once, one file per method, and expanded both in the builtin
 * (KORB_ITER_YSEQ, builtins/) and in node_send_blk's SD (node.def KORB_BLKI_DEF).  Each file defines
 * KORB_ITER_<K>(X) as X(K, name, argc, class, PRE, GUARD, COND, ARG, NEXT): PRE declares the loop's values, GUARD
 * is the fast case (otherwise the builtin's general code runs), and the loop is `for (; COND; NEXT)` yielding ARG.
 * The user defines KORB_ITER_RECV / KORB_ITER_ARG(k), which must re-read a heap value (the block may move it). */
#ifndef KORB_ITER_ITERS_H
#define KORB_ITER_ITERS_H
#include "int_times.h"
#include "ary_each.h"
#include "int_upto.h"
#include "int_downto.h"
#include "int_step.h"
/* a builtin's fast case: the loop through korb_yseq, returning self (needs c, slots, block, def_env, cself and the
 * builtin's KORB_ITER_RECV / KORB_ITER_ARG) */
#define KORB_ITER_YSEQ(K, NM, AC, CLS, PRE, GUARD, COND, ARG, NEXT) \
    if (block != NULL) { \
        PRE \
        if (LIKELY(GUARD)) { \
            struct korb_yseq ys_; \
            CHECK(korb_yseq_init(c, slots, &ys_, block, def_env, cself)); \
            for (; COND; NEXT) { \
                korb_value v_ = (ARG); \
                const RESULT r_ = korb_yseq_call(c, &ys_, &v_, 1); \
                if (UNLIKELY(r_.state != KORB_NORMAL)) return r_; \
            } \
            return RESULT_OK(KORB_ITER_RECV); \
        } \
    }
/* every iterator, in enum korb_sdi's order */
#define KORB_ITERS(X) KORB_ITER_TIMES(X) KORB_ITER_EACH(X) KORB_ITER_UPTO(X) KORB_ITER_DOWNTO(X) KORB_ITER_STEP(X)
#endif
