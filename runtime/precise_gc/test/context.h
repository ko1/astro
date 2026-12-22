/* Minimal sample contract for the framework unit tests (test/ in this directory).  Roots are a word array the test fills, found
 * conservatively through aro_gc_object_containing — the way a conservative language (cokoruby) will find them. */
#ifndef ARO_TEST_CONTEXT_H
#define ARO_TEST_CONTEXT_H
#include <stdint.h>
#include <stddef.h>
#define ARO_VALUE uintptr_t
#include "gc_types.h"

struct ASTroGC;
typedef struct CTX_struct { struct ASTroGC *astro_gc; } CTX;
#define ARO_GC_INSTANCE(c) ((c)->astro_gc)

/* A test object: header, then one edge (0 or a payload pointer), then opaque bytes. */
typedef struct TNode { AroObjectHeader head; ARO_VALUE next; } TNode;
#define T_NODE 1u

extern uintptr_t t_roots[];
extern size_t    t_nroots;
void *aro_gc_object_containing(CTX *c, const void *addr);

#define AROH_VISIT_ROOTS(c, ctx, edge_visit) do {                                   \
    for (size_t _i = 0; _i < t_nroots; _i++) {                                      \
        void *_o = aro_gc_object_containing((c), (const void *)t_roots[_i]);        \
        if (_o) { ARO_VALUE _v = (ARO_VALUE)_o; ARO_GC_VISIT_EDGE((ctx), edge_visit, &_v); } \
    }                                                                               \
} while (0)

#define AROH_SCAN_EDGES(payload, payload_size, ctx, edge_visit) do {                \
    (void)(payload_size);                                                           \
    if (((AroObjectHeader *)(payload))->flags == T_NODE)                            \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &((TNode *)(payload))->next);          \
} while (0)

#define AROH_ROOT_STACK_TOP(c)        ((ARO_VALUE *)0)
#define AROH_ROOT_STACK_SET_TOP(c, p) ((void)(p))
#define AROH_ROOT_STACK_LIMIT(c)      ((ARO_VALUE *)0)
#define AROH_IS_GC_OBJECT(v)          ((v) != 0)
#define AROH_FINALIZE(payload)        ((void)0)
#endif
