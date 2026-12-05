/* nogc_fn.ql / nogc.qll fixture: 3 BAD wrap sites, 1 BAD store, 2 ok, 1 trusted */
#include <stddef.h>
#define ARO_NOGC_FN(T, f)    ((T){ .fn = (f) })
#define ARO_NOGC_TRUST(T, p) ((T){ .fn = (p) })
typedef struct { void (*fn)(void *, void **); } visit_t;

void *korb_alloc(size_t n);
void (*some_ptr)(void *, void **);
void (*raw_hook)(void);

static void ok_edge(void *c, void **p) { *p = c; }
static void gc_edge(void *c, void **p) { *p = korb_alloc(16); }            /* BAD: allocates */
static void via_raw(void *c, void **p) { raw_hook(); }                      /* BAD: plain indirect call may GC */
static void via_nogc(void *c, void **p, visit_t v) { v.fn(c, p); }          /* no-GC call */
static void ok_through(void *c, void **p) { visit_t v = ARO_NOGC_FN(visit_t, ok_edge); via_nogc(c, p, v); }

visit_t g1(void) { return ARO_NOGC_FN(visit_t, gc_edge); }
visit_t g2(void) { return ARO_NOGC_FN(visit_t, via_raw); }
visit_t g3(void) { return ARO_NOGC_FN(visit_t, some_ptr); }                /* BAD: not a function name */
visit_t g4(void) { return ARO_NOGC_FN(visit_t, ok_edge); }
visit_t g5(void) { return ARO_NOGC_FN(visit_t, ok_through); }
visit_t g6(void) { return ARO_NOGC_TRUST(visit_t, some_ptr); }
void g7(visit_t *v) { v->fn = gc_edge; }                                     /* BAD: store outside the macro */
void g8(visit_t *v) { v->fn = NULL; }
