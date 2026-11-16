/* koruby_precise — the BIGNUM=minigmp backend's library (builtins/bignum_minigmp.h).
 * Its own TU so vendor/mini-gmp stays unmodified; empty for the other backends. */
#include "builtins/bignum_backend.h"

#if KORB_BIGNUM == KORB_BIGNUM_MINIGMP
#pragma GCC diagnostic ignored "-Wsign-compare"   /* GMP's gmp_clz compares size_t with int */
#include "vendor/mini-gmp/mini-gmp.c"
#include "vendor/mini-gmp/mini-mpq.c"
#endif
