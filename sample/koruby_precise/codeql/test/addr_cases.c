/* Time.at (a28dfa568): a local whose address is also handed to a callee that
 * READS *p before it re-roots.  value_read_after_gc.ql missed it. */
#include <stdint.h>
typedef intptr_t korb_value;
void  *korb_alloc(unsigned long n);
void   sink(korb_value v);
korb_value  slots[64];
void   may_gc(void) { korb_alloc(1); }
/* reads *v first (as korb_respond_to_p does with *selfp), then re-roots */
int    peek_reroot(korb_value *v) { int r = (int)(*v & 1); slots[9] = *v; korb_alloc(1); *v = slots[9]; return r; }
/* only writes *v (an out-parameter) */
void   out_only(korb_value *v) { *v = slots[3]; }

/* BAD: a collection between the read and the call that reads *v */
void bad_addr_read(void) { korb_value v = slots[0]; may_gc(); peek_reroot(&v); sink(v); }
/* GOOD: no collection before the call; the callee writes the moved value back */
void ok_addr(void) { korb_value v = slots[0]; peek_reroot(&v); sink(v); }
/* GOOD: re-read from the slot after the collection */
void ok_addr_reread(void) { korb_value v = slots[0]; may_gc(); v = slots[0]; peek_reroot(&v); sink(v); }
/* GOOD: the callee only writes */
void ok_out_only(void) { korb_value v = slots[0]; may_gc(); out_only(&v); sink(v); }
/* BAD (the Time.at shape): written back by the first call, collected, handed on (read first) */
void bad_writeback_then_gc(void) { korb_value v = slots[0]; peek_reroot(&v); may_gc(); peek_reroot(&v); }
/* BAD: written back, collected, used plainly */
void bad_writeback_plain(void) { korb_value v = slots[0]; peek_reroot(&v); may_gc(); sink(v); }
/* GOOD: written back, collected, re-read from the slot */
void ok_writeback_reread(void) { korb_value v = slots[0]; peek_reroot(&v); may_gc(); v = slots[0]; sink(v); }
/* GOOD: written back, collected, re-read through an out-parameter */
void ok_writeback_out(void) { korb_value v = slots[0]; peek_reroot(&v); may_gc(); out_only(&v); sink(v); }
/* GOOD: an immediate declared afresh each iteration, handed as argv (korb_send_new_cascade) */
void ok_loop_decl(int n) { for (int i = 0; i < n; i++) { korb_value iv = (korb_value)i * 2 + 1; peek_reroot(&iv); may_gc(); } }
/* GOOD: a lookup's defining class (pinned) */
void *lookup(korb_value k, korb_value *out_def);
void ok_pinned(void) { korb_value d = 8; lookup(slots[0], &d); may_gc(); sink(d); }
/* BAD: a plain use of an address-taken local after a collection */
void bad_addr_plain(void) { korb_value v = slots[0]; may_gc(); sink(v); out_only(&v); }
