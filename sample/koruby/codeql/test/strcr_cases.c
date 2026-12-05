/* Fixture for koruby/str-write-cr: 7 BAD (flagged), 7 OK (not flagged). */
#include <string.h>
typedef struct AroObjectHeader { unsigned short flags, gc_flags; unsigned gc_size; } AroObjectHeader;
typedef struct KorbString { AroObjectHeader head; unsigned len, capa_enc; char *buf; } KorbString;
static inline char *korb_str_ptr(const KorbString *s) { return s->buf; }
static inline char *korb_str_ptr_w(KorbString *s) { s->capa_enc &= ~0x60000000u; return s->buf; }
static inline char *korb_str_ptr_keep(KorbString *s) { return s->buf; }
static inline void korb_str_set_len(KorbString *s, unsigned n) { s->capa_enc &= ~0x60000000u; s->len = n; }
static void fill(char *d, unsigned n) { for (unsigned i = 0; i < n; i++) d[i] = 'x'; }
static unsigned count(char *d, unsigned n) { unsigned k = 0; for (unsigned i = 0; i < n; i++) k += d[i] == 'x'; return k; }
static void fill_via(char *d, unsigned n) { fill(d + 1, n - 1); }

/* BAD 1: a store through the read accessor */
void bad_store(KorbString *s) { korb_str_ptr(s)[0] = 'a'; }
/* BAD 2: through a local copy of it, with an offset */
void bad_local(KorbString *s) { char *const d = korb_str_ptr(s) + 2; d[1] = 'b'; }
/* BAD 3: ++ through it */
void bad_crement(KorbString *s) { (*korb_str_ptr(s))++; }
/* BAD 4: memcpy's destination */
void bad_memcpy(KorbString *s, const char *src) { memcpy(korb_str_ptr(s), src, 3); }
/* BAD 5: handed to a function that writes it, two calls deep */
void bad_callee(KorbString *s) { fill_via(korb_str_ptr(s), s->len); }
/* BAD 6: a direct length store */
void bad_len(KorbString *s) { s->len = 0; }
/* BAD 7: a length ++ */
void bad_len_inc(KorbString *s) { s->len++; }

/* OK: the write accessors */
void ok_store(KorbString *s) { korb_str_ptr_w(s)[0] = 'a'; }
void ok_memcpy(KorbString *s, const char *src) { memcpy(korb_str_ptr_w(s), src, 3); }
void ok_keep(KorbString *s) { korb_str_ptr_keep(s)[0] = 'a'; }
void ok_len(KorbString *s) { korb_str_set_len(s, 0); }
/* OK: reads — as memcpy's source, and handed to a function that only reads (its parameter is not const) */
void ok_src(KorbString *s, char *out) { memcpy(out, korb_str_ptr(s), 3); }
unsigned ok_reader(KorbString *s) { return count(korb_str_ptr(s), s->len); }
int ok_cmp(KorbString *s) { return memcmp(korb_str_ptr(s), "ab", 2); }
