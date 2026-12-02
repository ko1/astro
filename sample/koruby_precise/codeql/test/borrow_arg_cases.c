/* CodeQL fixture for koruby/borrow-into-gc-call: BUG = expect an alert, OK = none. */
#include <string.h>

typedef long korb_value;
typedef struct KorbStrBuf { unsigned len; char data[]; } KorbStrBuf;
typedef struct KorbString { unsigned len; KorbStrBuf *buf; } KorbString;
typedef struct CTX CTX;
#define VAL2STR(v) ((KorbString *)(v))
#define ARO_BORROW

void *korb_alloc(CTX *c, korb_value *s, unsigned long n, unsigned t);
void sink(char c);
ARO_BORROW static char *sb_data(korb_value v) { return VAL2STR(v)->buf->data; }

/* reads bytes after allocating: what korb_str_new does */
korb_value mk_str(CTX *c, korb_value *s, const char *bytes, unsigned len) {
  char *d = korb_alloc(c, s, len, 1);
  memcpy(d, bytes, len);
  return (korb_value)d;
}
/* hands bytes on to mk_str: what korb_out_emit does */
korb_value emit(CTX *c, korb_value *s, const char *data, unsigned len) { return mk_str(c, s, data, len); }
/* reads bytes before allocating */
korb_value peek_then_alloc(CTX *c, korb_value *s, const char *bytes) {
  sink(bytes[0]);
  return (korb_value)korb_alloc(c, s, 8, 1);
}

/* BUG: borrow straight into the call */
korb_value case_bug_direct(CTX *c, korb_value *s, korb_value str) { return mk_str(c, s, sb_data(str), 3); }
/* BUG: through a local and one more call */
korb_value case_bug_local(CTX *c, korb_value *s, korb_value str) { const char *p = sb_data(str) + 1; return emit(c, s, p, 2); }
/* OK: a literal */
korb_value case_ok_lit(CTX *c, korb_value *s) { return mk_str(c, s, "lit", 3); }
/* OK: the callee reads before it allocates */
korb_value case_ok_peek(CTX *c, korb_value *s, korb_value str) { return peek_then_alloc(c, s, sb_data(str)); }
/* OK: copied to a stack buffer first */
korb_value case_ok_copy(CTX *c, korb_value *s, korb_value str) { char b[4]; memcpy(b, sb_data(str), 3); return mk_str(c, s, b, 3); }
/* only tests the pointer after allocating: what korb_raise_errno does */
korb_value fmt_then_alloc(CTX *c, korb_value *s, const char *path) {
  char m[8]; m[0] = path ? path[0] : 0;
  void *x = korb_alloc(c, s, 8, 1);
  if (path && x) sink(m[0]);
  return (korb_value)x;
}
/* OK: the callee only NULL-tests after its allocation */
korb_value case_ok_test_only(CTX *c, korb_value *s, korb_value str) { return fmt_then_alloc(c, s, sb_data(str)); }
/* re-finds its pointer after allocating: what korb_rand_core does with the generator state */
korb_value refind_after_alloc(CTX *c, korb_value *s, korb_value owner, const char *st) {
  void *x = korb_alloc(c, s, 8, 1);
  st = sb_data(owner);
  sink(st[0]);
  return (korb_value)x;
}
/* OK: the callee re-derives the pointer after its allocation */
korb_value case_ok_refind(CTX *c, korb_value *s, korb_value str) { return refind_after_alloc(c, s, str, sb_data(str)); }

/* missed until 2026-12-02: the parameter copied to a local was not followed (found writing the Lean model of borrow) */
/* the callee copies the parameter to a local, allocates, then reads through the local */
korb_value alias_then_alloc(CTX *c, korb_value *s, const char *bytes) {
  const char *q = bytes;
  void *x = korb_alloc(c, s, 8, 1);
  sink(q[0]);
  return (korb_value)x;
}
/* BUG: the callee reads its local copy after allocating */
korb_value case_gap_alias(CTX *c, korb_value *s, korb_value str) { return alias_then_alloc(c, s, sb_data(str)); }
/* the callee copies the parameter to a local and hands the local on to a reader-after-alloc */
korb_value alias_then_pass(CTX *c, korb_value *s, const char *bytes, unsigned n) {
  const char *q = bytes;
  return mk_str(c, s, q, n);
}
/* BUG: the callee hands its local copy on to mk_str */
korb_value case_gap_alias_pass(CTX *c, korb_value *s, korb_value str) { return alias_then_pass(c, s, sb_data(str), 3); }
