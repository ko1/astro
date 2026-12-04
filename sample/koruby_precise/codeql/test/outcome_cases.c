/* What value_read_after_gc can tell apart since 2026-12-04 (gc_outcome.qll, gc_reach.qll): a collection only on
 * a raise path the caller returns from, a value known to be an immediate / constant / class, a GC-off region,
 * a callee handed NULL for the scratch it would dispatch with.  Each BAD has one use the query must report. */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef intptr_t korb_value;
typedef struct { korb_value value; uintptr_t state; } RESULT;
enum korb_state { KORB_NORMAL, KORB_RAISE };
#define RESULT_OK(v)     ((RESULT){ (v), KORB_NORMAL })
#define RESULT_RAISE_(v) ((RESULT){ (v), KORB_RAISE })
#define UNLIKELY(e) __builtin_expect(!!(e), 0)
#define KORB_NIL ((korb_value)0)
#define FIXNUM_P(v) (((uint64_t)(v) & 1u) != 0)
#define FIX2LONG(v) (((int64_t)(v)) >> 1)
#define LONG2FIX(i) ((korb_value)(((uint64_t)(i) << 1) | 1u))
#define AROH_IS_GC_OBJECT(v) ((((uint64_t)(v)) & 7u) == 0 && (v) != 0)
#define KORB_OBJ_TYPE(v) (*(const int *)(uintptr_t)(v))
#define KORB_CLASS_P(v) (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == 3)
void *korb_alloc(unsigned long n);
void  sink(korb_value v);
int   cond(void);
korb_value slots[64];
struct gcs { bool disabled; } gcstate;

RESULT raise_it(int k) { korb_alloc(16); return RESULT_RAISE_(LONG2FIX(k)); }   /* always a raise */
RESULT check(korb_value v) { if (v == LONG2FIX(7)) return raise_it(1); return RESULT_OK(KORB_NIL); }   /* collects only to raise */
RESULT warn_then_go(korb_value v) { korb_alloc(16); return RESULT_OK(v); }      /* collects, returns normally */
void  printer(korb_value *sl, korb_value v) { if (sl) { sl[0] = v; korb_alloc(16); } }   /* dispatches only with scratch */
void  may_gc(void) { korb_alloc(1); }

/* GOOD: tested, and the abnormal branch returns at once */
RESULT ok_tested(void) { korb_value v = slots[0]; RESULT r = check(v); if (UNLIKELY(r.state != KORB_NORMAL)) return r; sink(v); return r; }
/* BAD: used on the abnormal branch itself */
RESULT bad_abn_branch(void) { korb_value v = slots[0]; RESULT r = check(v); if (UNLIKELY(r.state != KORB_NORMAL)) { sink(v); return r; } return r; }
/* BAD: the RESULT is dropped, so a raise is swallowed and the code goes on */
void bad_untested(void) { korb_value v = slots[0]; (void)check(v); sink(v); }
/* BAD: the callee collects and still returns normally */
RESULT bad_normal_gc(void) { korb_value v = slots[0]; RESULT r = warn_then_go(v); if (UNLIKELY(r.state != KORB_NORMAL)) return r; sink(v); return r; }
/* GOOD: only the tag bits are read */
int ok_tag_only(void) { korb_value v = slots[0]; may_gc(); return FIXNUM_P(v); }
/* GOOD: a Fixnum on this branch */
void ok_fix_guard(void) { korb_value e = slots[0]; if (FIXNUM_P(e)) { may_gc(); sink(e); } }
/* GOOD: collects only when the value is nil */
void ok_nil_guard(void) { korb_value s = slots[0]; if (s == KORB_NIL && cond()) may_gc(); if (s != KORB_NIL) sink(s); }
/* GOOD: re-read unless it is nil */
void ok_reread_unless_nil(void) { korb_value o = slots[0]; may_gc(); if (o != KORB_NIL) o = slots[0]; sink(o); }
/* BAD: re-read only on a flag the query cannot relate to the value */
void bad_reread_flag(int flag) { korb_value o = slots[0]; may_gc(); if (flag) o = slots[0]; sink(o); }
/* GOOD: the collections are inside the value's own definition */
void ok_ternary_def(void) { const korb_value v = cond() ? (may_gc(), slots[1]) : slots[2]; sink(v); }
/* GOOD: a class (the pin space) */
void ok_class(void) { korb_value k = slots[0]; if (!KORB_CLASS_P(k)) return; may_gc(); sink(k); }
/* GOOD: printer without scratch cannot collect */
void ok_null_scratch(void) { korb_value v = slots[0]; printer(NULL, slots[1]); sink(v); }
/* BAD: with scratch it can */
void bad_with_scratch(void) { korb_value v = slots[0]; printer(slots + 4, slots[1]); sink(v); }
/* GOOD: an allocation with the collector off */
void ok_gc_off(void) { korb_value v = slots[0]; const bool was = gcstate.disabled; gcstate.disabled = true; korb_alloc(8); gcstate.disabled = was; sink(v); }
/* collects only on its way to `return true` (korb_refined_dispatch's shape) */
bool handled(korb_value *out) { if (cond()) return false; korb_alloc(16); *out = slots[1]; return true; }
/* collects, then may still answer false */
bool maybe(korb_value *out) { korb_alloc(16); if (cond()) return false; *out = slots[1]; return true; }
/* GOOD: the fall-through path never saw a collection */
korb_value ok_bool_handled(void) { korb_value v = slots[0], r; if (handled(&r)) return r; sink(v); return v; }
/* BAD: a false answer can come after the collection */
korb_value bad_bool_maybe(void) { korb_value v = slots[0], r; if (maybe(&r)) return r; sink(v); return v; }
