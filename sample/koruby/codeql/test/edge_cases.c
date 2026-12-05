/* edge_store_nowb.ql: a plain store into a GC object's ARO_GC_EDGE field.  One BAD. */
#include <stdint.h>
typedef intptr_t korb_value;
typedef struct AroObjectHeader { uint32_t flags, gc; } AroObjectHeader;
#define ARO_GC_EDGE
#define KORB_NIL ((korb_value)8)
typedef struct {
    AroObjectHeader head;
    korb_value ARO_GC_EDGE a;
    korb_value n;                 /* not an edge (ARO_GC_EDGE is found by its declarator line) */
} Obj;
struct roots { uint32_t k; korb_value ARO_GC_EDGE r; };   /* a VM table: scanned as a root */
void aro_gc_store(void *c, void *h, korb_value *slot, korb_value v);

void bad(Obj *o, korb_value v) { o->a = v; }                                   /* BAD: no barrier */
void ok_wb(void *c, Obj *o, korb_value v) { aro_gc_store(c, o, &o->a, v); }   /* GOOD: ARO_STORE */
void ok_const(Obj *o) { o->a = KORB_NIL; }                                    /* GOOD: no young object */
void ok_nonedge(Obj *o, korb_value v) { o->n = v; }                            /* GOOD: not an edge */
void ok_root(struct roots *t, korb_value v) { t->r = v; }                      /* GOOD: not a GC object */
