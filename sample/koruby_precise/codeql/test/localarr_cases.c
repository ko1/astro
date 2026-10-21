/* A C-local korb_value array passed to a callee that may collect before reading it
 * (2026-10-21 yaml_bridge.c e[6] → korb_yaml_ev). */
#include <stdint.h>
typedef intptr_t korb_value;
void *korb_alloc(unsigned long n);
korb_value slots[64];
korb_value sink;
void push_all(const korb_value *v, int n) { korb_alloc(1); for (int i = 0; i < n; i++) sink = v[i]; }
korb_value sum(const korb_value *v, int n) { korb_value s = 0; for (int i = 0; i < n; i++) s += v[i]; return s; }

/* BAD: the array is a bare copy the GC never sees. */
void bad_arr(void) { korb_value e[2]; e[0] = slots[0]; e[1] = slots[1]; push_all(e, 2); }
/* GOOD: the values live in slots. */
void ok_slots(void) { slots[3] = slots[0]; slots[4] = slots[1]; push_all(&slots[3], 2); }
/* GOOD: the callee never collects. */
void ok_nogc(void) { korb_value e[2]; e[0] = slots[0]; e[1] = slots[1]; sink = sum(e, 2); }
