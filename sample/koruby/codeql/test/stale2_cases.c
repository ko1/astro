/* Shapes the 2026-10-20 STRESS sweep found and value_read_after_gc.ql missed:
 * a const local, a use through an if-merge (phi), a VAL2* object pointer, and a
 * parameter parked in a slot but used bare afterwards. */
#include <stdint.h>
typedef intptr_t korb_value;
typedef struct { korb_value rbegin; } KorbRange;
#define VAL2RANGE(v) ((KorbRange *)(uintptr_t)(v))
void  *korb_alloc(unsigned long n);
void   sink(korb_value v);
int    cond(void);
korb_value  slots[64];
void   may_gc(void) { korb_alloc(1); }
void   reroot(korb_value *v) { slots[9] = *v; korb_alloc(1); *v = slots[9]; }

/* BAD (value_read_after_gc2): a const local is still a bare copy. */
void bad_const(void) { const korb_value v = slots[0]; may_gc(); sink(v); }
/* BAD (value_read_after_gc2): the use reads the if-merge of a stale and a fresh def. */
void bad_phi(void) { korb_value v = slots[0]; may_gc(); if (cond()) v = slots[1]; sink(v); }
/* GOOD: the callee is handed &v and writes the moved value back. */
void ok_addr(void) { korb_value v = slots[0]; reroot(&v); sink(v); }
/* BAD (objptr_after_gc): the Range pointer is taken before the collection. */
void bad_obj(void) { const KorbRange *r = VAL2RANGE(slots[0]); may_gc(); sink(r->rbegin); }
/* BAD (objptr_after_gc): through a SELF_* macro wrapping VAL2* (Range#min, 2026-12-04). */
#define SELF_RANGE VAL2RANGE(slots[0])
void bad_self(void) { const KorbRange *r = SELF_RANGE; may_gc(); sink(r->rbegin); }
/* GOOD: re-derived from the slot after it. */
void ok_obj(void) { const KorbRange *r = VAL2RANGE(slots[0]); may_gc(); r = VAL2RANGE(slots[0]); sink(r->rbegin); }
/* BAD (parked_param_after_gc): parked, collected, then the bare parameter used. */
void bad_param(korb_value v) { slots[0] = v; may_gc(); sink(v); }
/* GOOD: re-read from the slot. */
void ok_param(korb_value v) { slots[0] = v; may_gc(); v = slots[0]; sink(v); }
