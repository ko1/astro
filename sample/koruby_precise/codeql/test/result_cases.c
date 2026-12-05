/* result_value_after_gc.ql: a RESULT local's .value read after a may-GC call.  Two BAD. */
#include <stdint.h>
typedef intptr_t korb_value;
typedef struct korb_result { korb_value value; uintptr_t state; } RESULT;
enum korb_state { KORB_NORMAL, KORB_RAISE };
#define RESULT_OK(v)     ((RESULT){ (v), KORB_NORMAL })
#define RESULT_RAISE_(v) ((RESULT){ (v), KORB_RAISE })
#define UNLIKELY(e) __builtin_expect(!!(e), 0)
void *korb_alloc(unsigned long n);
void sink(korb_value v);
korb_value slots[8];

RESULT mk(void) { korb_alloc(8); return RESULT_OK(slots[0]); }
RESULT raise_only(int k) { if (k) { korb_alloc(8); return RESULT_RAISE_(slots[1]); } return RESULT_OK(slots[0]); }
void may_gc(void) { korb_alloc(1); }

/* BAD: held across a collection */
void bad_held(void) { RESULT r = mk(); may_gc(); sink(r.value); }
/* BAD: a collection on one path only */
void bad_path(int k) { RESULT r = mk(); if (k) may_gc(); sink(r.value); }
/* GOOD: parked, then re-read in place */
void ok_reread(void) { RESULT r = mk(); slots[2] = r.value; may_gc(); r.value = slots[2]; sink(r.value); }
/* GOOD: the call's own collection ran before r existed (it sits on the abnormal branch) */
RESULT ok_own(int k) { RESULT r = raise_only(k); if (UNLIKELY(r.state != KORB_NORMAL)) { sink(r.value); return r; } sink(r.value); return r; }
/* GOOD: no collection in between */
void ok_nogc(void) { RESULT r = mk(); sink(r.value); }
