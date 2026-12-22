/* koruby — range.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */

/* CRuby's ruby_float_step: how many values a float step yields, and the i-th one
 * (an inclusive range clamps an overshooting last value back to `end`). */
/* the count as CRuby's double (no int64 clamp: a size past 2**63 is a Bignum) */
double korb_float_step_nd(double beg, double end, double unit, bool excl) {
    if (UNLIKELY(isinf(unit))) return (unit > 0 ? beg <= end : beg >= end) ? 1 : 0;
    double n = (end - beg) / unit;
    if (UNLIKELY(isnan(n))) return 0;             /* both ends the same infinity */
    double err = (fabs(beg) + fabs(end) + fabs(end - beg)) / fabs(unit) * DBL_EPSILON;
    if (err > 0.5) err = 0.5;
    if (excl) {
        if (n <= 0) return 0;
        n = (n < 1) ? 0 : floor(n - err);
    } else {
        if (n < 0) return 0;
        n = floor(n + err);
    }
    if (UNLIKELY(isinf(n))) return n;             /* an infinite endpoint: yield until the block breaks */
    /* one more step may still fit within the rounding error (CRuby) */
    const double d = (n + 1) * unit + beg;
    if (beg < end) { if (excl ? d < end : d <= end) n++; }
    else if (beg > end) { if (excl ? d > end : d >= end) n++; }
    return n + 1;                                 /* in doubles, as CRuby: past 2**53 the +1 can vanish */
}
korb_sword_t korb_float_step_n(double beg, double end, double unit, bool excl) {   /* not long: 32 bits on wasm32 */
    const double r = korb_float_step_nd(beg, end, unit, excl);
    return r >= (double)INT64_MAX ? INT64_MAX : (korb_sword_t)r;
}
double korb_float_step_at(double beg, double end, double unit, korb_sword_t i, bool excl) {
    if (UNLIKELY(isinf(unit))) return beg;        /* only i == 0 exists; 0 * inf is NaN */
    const double d = beg + (double)i * unit;
    if (!excl && (unit >= 0 ? end < d : d < end)) return end;
    return d;
}
/* ---- Range methods ------------------------------------------------------- */


/* Numeric? — CRuby's rb_obj_is_kind_of(v, rb_cNumeric), immediates included. */
static bool korb_range_num_p(CTX *c, korb_value v) {
    if (FIXNUM_P(v) || KORB_FLOAT_P(v) || KORB_BIGNUM_P(v) || KORB_RATIONAL_P(v) || KORB_COMPLEX_P(v)) return true;
    return korb_obj_is_numeric(c, v);
}

/* "can't iterate from X" names the value's *class* (CRuby), not its builtin type. */
static const char *korb_range_iter_name(CTX *c, korb_value v, char *buf, size_t sz) {
    korb_value k = KORB_CLASS_P(v) ? korb_class_obj_of(c, v) : korb_dispatch_class(c, v);   /* a Class's dispatch class is its singleton: name Class / Module */
    while (KORB_CLASS_P(k) && VAL2CLASS(k)->is_singleton) k = VAL2CLASS(k)->superclass;      /* rb_obj_classname skips singletons */
    korb_class_desc_into(c, k, buf, sz);                 /* an anonymous class is #<Class:0x...> */
    return buf;
}
/* COKORUBY-LEGACY(m3): cursor-io */


static RESULT korb_range_cant_iterate(CTX *c, korb_value v) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    char nm[192];
    korb_range_iter_name(c, v, nm, sizeof nm);
    return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from %s", nm));
}

/* A count argument (first(n)/last(n)/take(n)): Integer, else #to_int (CRuby). */
static RESULT korb_range_count_arg(CTX *c, korb_value v, korb_sword_t *out) {
    korb_value sv[2];
    if (LIKELY(korb_to_index(v, out))) return RESULT_OK(KORB_TRUE);
    if (KORB_BIGNUM_P(v) && korb_big_over_long(v)) return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (KORB_FLOAT_P(v)) {                               /* rb_num2long: a Float out of long's range is a RangeError */
        const double d = korb_float_val(v);
        if (d >= -9223372036854775808.0 && d < 9223372036854775808.0) { *out = (korb_sword_t)d; return RESULT_OK(KORB_TRUE); }
        char buf[64];
        if (isnan(d)) snprintf(buf, sizeof buf, "NaN");
        else if (isinf(d)) snprintf(buf, sizeof buf, d > 0 ? "Inf" : "-Inf");
        else snprintf(buf, sizeof buf, "%-.10g", d);
        return korb_raise(c, KORB_E_RANGE, 0, "float %s out of range of integer", buf);
    }
    sv[0] = v; sv[1] = v;                          /* the original stays in slots[0] for the message */
    RESULT cr = korb_coerce_to_int(c, &sv[1]);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    if (cr.value == KORB_TRUE && KORB_BIGNUM_P(sv[1])) return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (cr.value != KORB_TRUE || !korb_to_index(sv[1], out))
        return korb_raise_no_int(c, sv[0]);
    return RESULT_OK(KORB_TRUE);
}
/* COKORUBY-LEGACY(m3): left: slots[w] = w == 0 | RB_STRING_P(slots[w]) || (w =;cursor-io */


/* CRuby's range_each asks a begin that is no Integer/Symbol for #to_str before #succ
 * ((SimpleDelegator.new("9").."10") counts like "9".."10"); the end then takes #to_str too.
 * KORB_NIL when the range needs no such conversion or cannot have one. */
static RESULT korb_range_strish(CTX *c, korb_value self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const KorbRange *const r = SELF_RANGE;
    if (KORB_STRING_P(r->rbegin) && (r->rend == KORB_NIL || KORB_STRING_P(r->rend))) return RESULT_OK(KORB_NIL);
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    for (int w = 0; w < 2; w++) {
        slots[w] = w == 0 ? SELF_RANGE->rbegin : SELF_RANGE->rend;
        if (KORB_STRING_P(slots[w]) || (w == 1 && slots[w] == KORB_NIL)) continue;
        korb_value recv = slots[w];
        if (!KORB_OBJECT_P(recv) || !(KORB_PUBLISH(c, slots + 2), korb_responds_to_coerce_p(c, &recv, to_str))) return RESULT_OK(KORB_NIL);
        slots[2] = slots[w];
        slots[w] = UNWRAP(korb_send_sp(c, slots + 3, to_str, 0, 0));
        if (!KORB_STRING_P(slots[w])) return RESULT_OK(KORB_NIL);
    }
    return (KORB_PUBLISH(c, slots + 2), korb_range_new(c, slots[0], slots[1], SELF_RANGE->exclude_end));
}

/* integer iteration bounds [lo, hi) ; false if endpoints aren't both Integer */
static bool korb_range_int_bounds(const KorbRange *r, korb_sword_t *lo, korb_sword_t *hi) {
    if (!FIXNUM_P(r->rbegin)) return false;
    if (FIXNUM_P(r->rend)) {
        const korb_sword_t e = FIX2LONG(r->rend);
        *lo = FIX2LONG(r->rbegin);
        *hi = r->exclude_end ? e : e + 1;
        return true;
    }
    /* An Integer begin with a Float end still iterates over integers
     * ((2..3.7).to_a == [2, 3]); only the stop point is derived from the float. */
    if (KORB_FLOAT_P(r->rend)) {
        const double e = korb_float_val(r->rend);
        if (isnan(e) || isinf(e) || e >= 9.2e18 || e <= -9.2e18) return false;
        const double fl = floor(e);
        *lo = FIX2LONG(r->rbegin);
        *hi = (r->exclude_end && fl == e) ? (korb_sword_t)e : (korb_sword_t)fl + 1;
        return true;
    }
    /* a Rational end likewise: (1...5r) is 1..4, (1..9/2r) is 1..4 */
    if (KORB_RATIONAL_P(r->rend) && FIXNUM_P(VAL2RAT(r->rend)->num) && FIXNUM_P(VAL2RAT(r->rend)->den)) {
        const korb_sword_t n = FIX2LONG(VAL2RAT(r->rend)->num), d = FIX2LONG(VAL2RAT(r->rend)->den);   /* d > 0 */
        const korb_sword_t fl = n >= 0 ? n / d : -((-n + d - 1) / d);
        *lo = FIX2LONG(r->rbegin);
        *hi = (r->exclude_end && fl * d == n) ? fl : fl + 1;
        return true;
    }
    return false;
}

static RESULT korb_m_range_each(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self);   /* fwd */
/* A subclass's or singleton's receiver: is its #each still Range's own (CRuby: rb_method_basic_definition_p(CLASS_OF(range), id_each))? */
static bool korb_range_each_own_p(CTX *const c, const korb_value self) {
    const korb_value dcls = korb_dispatch_class(c, self);
    if (!KORB_CLASS_P(dcls)) return true;
    const struct korb_method *const m = korb_find_method_c(c->vm, dcls, korb_intern_lit(c->vm, "each", 4), NULL);
    return m != NULL && m->kind == KORB_METHOD_CFUNC && m->rbfn == korb_m_range_each;
}
/* self's #each was overridden (subclass / singleton): the Enumerable method over it, as CRuby's rb_method_basic_definition_p fallthrough */
static inline bool korb_range_each_over_p(CTX *const c, const korb_value self) {
    return !KORB_PLAIN_BUILTIN(self) && !korb_range_each_own_p(c, self);
}
/* Enumerable-style methods: int bounds are counted in C only while self's #each is Range's own (a plain Range skips the lookup). */
static inline bool korb_range_int_bounds_e(CTX *const c, const korb_value self, korb_sword_t *const lo, korb_sword_t *const hi) {
    return korb_range_int_bounds(SELF_RANGE, lo, hi) && (KORB_PLAIN_BUILTIN(self) || korb_range_each_own_p(c, self));
}

static RESULT korb_m_range_begin(CTX *c, korb_value self, korb_slice a)  { (void)c;(void)a; return RESULT_OK(SELF_RANGE->rbegin); }
static RESULT korb_m_range_end(CTX *c, korb_value self, korb_slice a)    { (void)c;(void)a; return RESULT_OK(SELF_RANGE->rend); }
static RESULT korb_m_range_exclude(CTX *c, korb_value self, korb_slice a){ (void)c;(void)a; return RESULT_OK(SELF_RANGE->exclude_end ? KORB_TRUE : KORB_FALSE); }

/* end - begin (+1 unless exclusive), at least 0, for Integer ends one of which is a Bignum */
static RESULT korb_range_big_size(CTX *c, const KorbRange *const r) {
    korb_mp_t b, e; korb_to_mpz(r->rbegin, b); korb_to_mpz(r->rend, e);
    korb_mp_sub(e, e, b);
    if (!r->exclude_end) korb_mp_add_ui(e, e, 1);
    if (korb_mp_sgn(e) < 0) korb_mp_set_ui(e, 0);
    korb_mp_clear(b);
    RESULT res = korb_big_from_mpz(c, e);
    korb_mp_clear(e);
    return res;
}
static RESULT korb_m_range_size(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[1];
    (void)a;
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {
        const KorbRange *const r = SELF_RANGE;
        if (KORB_FLOAT_P(r->rbegin))                     /* Float begin → not iterable (even endless) */
            return korb_range_cant_iterate(c, r->rbegin);
        if ((r->rend == KORB_NIL || (KORB_FLOAT_P(r->rend) && korb_float_val(r->rend) == INFINITY)) && KORB_INTEGER_P(r->rbegin))   /* endless / +∞-end Integer → Infinity */
            return korb_float_new(c, INFINITY);
        if (KORB_INTEGER_P(r->rbegin) && KORB_FLOAT_P(r->rend) && korb_float_val(r->rend) == -INFINITY)
            return RESULT_OK(LONG2FIX(0));               /* nothing lies below an Integer begin and -Infinity */
        if (r->rbegin == KORB_NIL)                       /* Ruby 3.4+: a beginless range is not iterable */
            return korb_raise(c, KORB_E_TYPE, 0, "can't iterate from NilClass");
        if (KORB_INTEGER_P(r->rbegin) && KORB_INTEGER_P(r->rend)) return korb_range_big_size(c, r);   /* a Bignum end */
        if (KORB_INTEGER_P(r->rbegin) && KORB_FLOAT_P(r->rend)) {   /* ruby_float_step_size(b, e, 1.0) */
            double bd; korb_num_to_d(r->rbegin, &bd);
            return korb_flt_toint(c, korb_float_step_nd(bd, korb_float_val(r->rend), 1.0, r->exclude_end), 0);
        }
        if (KORB_INTEGER_P(r->rbegin))
            return RESULT_OK(KORB_NIL);
        /* other begin: iterable-by-succ (String/Symbol) → nil; else (nil/Array/…) can't iterate → TypeError */
        sv[0] = r->rbegin;                            /* root across the respond_to check */
        if (korb_responds_to(c, sv[0], korb_intern_lit(c->vm, "succ", 4)))
            return RESULT_OK(KORB_NIL);
        return korb_range_cant_iterate(c, sv[0]);
    }
    return RESULT_OK(LONG2FIX(hi > lo ? hi - lo : 0));
}
static RESULT korb_m_range_to_a(CTX *c, korb_value self, korb_slice a);
/* COKORUBY-LEGACY(m3): cursor-io */
   /* defined below */
/* each-based methods on nil..nil are a TypeError (Range#to_a itself says RangeError) */
static RESULT korb_range_iter_to_a(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (SELF_RANGE->rbegin == KORB_NIL && SELF_RANGE->rend == KORB_NIL) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from NilClass"));
    return (KORB_PUBLISH(c, slots), korb_m_range_to_a(c, self, a));
}
static RESULT korb_m_ary_count(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_last(CTX *c, korb_value self, korb_slice a);
static inline bool korb_range_endless_p(const KorbRange *r);   /* fwd */
static RESULT korb_range_via_enum(CTX *c, korb_value self, const char *name, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */
   /* fwd */
static RESULT korb_m_range_count(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a)); } while (0);
    korb_sword_t lo, hi;
    if (block == NULL && KORB_SLICE_LEN(a) == 0 &&
        (SELF_RANGE->rend == KORB_NIL || SELF_RANGE->rbegin == KORB_NIL))   /* (n..) / (..n): infinite → Float::INFINITY */
        return (KORB_PUBLISH(c, slots), korb_flo(c, (double)INFINITY));
    if (block == NULL && KORB_SLICE_LEN(a) == 0 && KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_INTEGER_P(SELF_RANGE->rend) &&
        !korb_range_int_bounds(SELF_RANGE, &lo, &hi))
        return (KORB_PUBLISH(c, slots), korb_range_big_size(c, SELF_RANGE));   /* (1..2**100).count: counted, not iterated */
    if (block == NULL && KORB_SLICE_LEN(a) == 0 && KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_FLOAT_P(SELF_RANGE->rend) &&
        !korb_range_int_bounds(SELF_RANGE, &lo, &hi))
        return (KORB_PUBLISH(c, slots), korb_m_range_size(c, self, a));   /* CRuby: an Integer begin counts by #size (Bignum begin / huge Float end) */
    if (block != NULL && korb_range_endless_p(SELF_RANGE)) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "count", a, block, def_env, cself));
    if (block != NULL || !korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {   /* block or non-int → via to_a */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_count(c, slots[0], a, block, def_env, cself));
    }
    if (KORB_SLICE_LEN(a) >= 1) {                    /* count(obj): 1 if obj in the integer range else 0 */
        korb_value o = KORB_SLICE_GET(a, 0);
        if (!FIXNUM_P(o)) return RESULT_OK(LONG2FIX(0));
        korb_sword_t v = FIX2LONG(o);
        return RESULT_OK(LONG2FIX(v >= lo && v < hi ? 1 : 0));
    }
    return RESULT_OK(LONG2FIX(hi > lo ? hi - lo : 0));
}

/* Ordered compare a <=> b for Range#cover?: the GC-free fast path (numeric/
 * string), falling back to dispatching #<=> for anything else (custom
 * Comparable, Bignum, ...).  *out = -1/0/1, or 2 when incomparable. */
static RESULT korb_range_cmp(CTX *c, korb_value a, korb_value b, int *out) {
    const int fast = korb_cmp_values(a, b);
    if (fast != 2) { *out = fast; return RESULT_OK(KORB_NIL); }
    return korb_comparable_cmp(c, a, b, out);   /* dispatch a.<=>(b) */
}
/* Does the range [beg,end] (excl for right-open) cover the single value x?
 * nil begin/end = unbounded on that side.  slots[0..] are scratch.  beg/end/x
 * are SLOT POINTERS into the caller's rooted region, not values: the #<=> below
 * runs Ruby, so the lower-bound compare can move all three before the upper one
 * reads them.  *out set. */
static RESULT korb_range_cover_value(CTX *c, const korb_value *beg, const korb_value *end, bool excl, const korb_value *x, bool *out) {
    /* short-circuit like CRuby's r_cover_p: once the lower bound rules x out,
     * the upper #<=> is never dispatched (it may raise for a foreign type). */
    *out = false;
    if (*beg != KORB_NIL) {
        int lc; RESULT cl = korb_range_cmp(c, *beg, *x, &lc);
        if (UNLIKELY(cl.state != KORB_NORMAL)) return cl;
        if (UNLIKELY(lc == 2 && KORB_FLOAT_P(*beg) && KORB_FLOAT_P(*x) && isnan(korb_float_val(*x))))   /* a Float begin vs NaN raises (CRuby) */
            return korb_raise_cmperr(c, 0, *beg, *x, false);
        if (lc == 2 || lc > 0) return RESULT_OK(KORB_NIL);
    }
    if (*end != KORB_NIL) {                       /* re-read: the compare above may have moved them */
        int uc; RESULT cu = korb_range_cmp(c, *x, *end, &uc);
        if (UNLIKELY(cu.state != KORB_NORMAL)) return cu;
        if (UNLIKELY(uc == 2 && *beg == KORB_NIL && KORB_FLOAT_P(*end) && KORB_FLOAT_P(*x) && isnan(korb_float_val(*x))))
            return korb_raise_cmperr(c, 0, *x, *end, false);
        if (uc == 2 || (excl ? uc >= 0 : uc > 0)) return RESULT_OK(KORB_NIL);
    }
    *out = true;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_range_cover(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[7];
    const KorbRange *r = SELF_RANGE;
    const bool excl = r->exclude_end;
    sv[0] = r->rbegin; sv[1] = r->rend; sv[2] = KORB_SLICE_GET(a, 0);   /* [0]beg [1]end [2]arg — rooted */
    if (KORB_RANGE_P(sv[2])) {                /* cover?(other_range): self contains the whole range (CRuby r_cover_range_p) */
        const bool o_excl = VAL2RANGE(sv[2])->exclude_end;
        sv[3] = VAL2RANGE(sv[2])->rbegin; sv[4] = VAL2RANGE(sv[2])->rend;   /* [3]val_beg [4]val_end */
        const bool beg_nil = sv[0] == KORB_NIL, end_nil = sv[1] == KORB_NIL;
        const bool vb_nil  = sv[3] == KORB_NIL, ve_nil  = sv[4] == KORB_NIL;
        if (!end_nil && ve_nil) return RESULT_OK(KORB_FALSE);   /* self bounded above, other endless */
        if (!beg_nil && vb_nil) return RESULT_OK(KORB_FALSE);   /* self bounded below, other beginless */
        if (!vb_nil && !ve_nil) {                                /* other empty / backward → false */
            int cbe; RESULT cc = korb_range_cmp(c, sv[3], sv[4], &cbe);
            if (UNLIKELY(cc.state != KORB_NORMAL)) return cc;
            if (cbe == 2 || cbe > (o_excl ? -1 : 0)) return RESULT_OK(KORB_FALSE);
        }
        if (!vb_nil) {                                           /* other.begin must fall inside self */
            bool cov; RESULT cc = korb_range_cover_value(c, &sv[0], &sv[1], excl, &sv[3], &cov);
            if (UNLIKELY(cc.state != KORB_NORMAL)) return cc;
            if (!cov) return RESULT_OK(KORB_FALSE);
        }
        int cmp_end;                                            /* self.end <=> other.end (nil handled per CRuby r_less) */
        if (!ve_nil && !end_nil) {
            RESULT cc = korb_range_cmp(c, sv[1], sv[4], &cmp_end);
            if (UNLIKELY(cc.state != KORB_NORMAL)) return cc;
            if (cmp_end == 2) return RESULT_OK(KORB_FALSE);     /* incomparable ends */
        } else if (end_nil && ve_nil) cmp_end = 0;              /* both endless */
        else cmp_end = 1;                                       /* endless self vs bounded other → +∞ */
        bool res;
        if (excl == o_excl)      res = (cmp_end >= 0);
        else if (excl)           res = (cmp_end > 0);
        else if (cmp_end >= 0)   res = true;
        else {                                                   /* incl self, excl other, self.end < other.end: cover other.max */
            sv[5] = sv[2];                                 /* root the other range */
            RESULT mr = korb_send_impl(c, sv[5], korb_intern_lit(c->vm, "max", 3), 0, 0, NULL, NULL, NULL, NULL);
            if (mr.state == KORB_RAISE && KORB_EXC_P(mr.value) && VAL2EXC(mr.value)->etype == KORB_E_TYPE) res = false;   /* max undeterminable → false */
            else if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
            else if (mr.value == KORB_NIL) res = false;
            else {
                sv[6] = mr.value; int ce;
                RESULT cc = korb_range_cmp(c, sv[1], sv[6], &ce);
                if (UNLIKELY(cc.state != KORB_NORMAL)) return cc;
                res = (ce != 2 && ce >= 0);
            }
        }
        return RESULT_OK(res ? KORB_TRUE : KORB_FALSE);
    }
    bool cov; RESULT cc = korb_range_cover_value(c, &sv[0], &sv[1], excl, &sv[2], &cov);
    if (UNLIKELY(cc.state != KORB_NORMAL)) return cc;
    return RESULT_OK(cov ? KORB_TRUE : KORB_FALSE);
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* range_integer_edge_p: rb_check_to_integer(beg, "to_int") (a missing or non-Integer answer is nil), then end's if beg's was nil */
static RESULT korb_range_integer_edge_p(CTX *c, const korb_value self, bool *out) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    *out = false;
    for (int k = 0; k < 2; k++) {
        const KorbRange *const r = VAL2RANGE(self);   /* re-read: #to_int may have moved it */
        slots[0] = self;
        slots[1] = k == 0 ? r->rbegin : r->rend;
        if (KORB_INTEGER_P(slots[1])) { *out = true; return RESULT_OK(KORB_NIL); }
        if (!KORB_OBJECT_P(slots[1])) continue;
        const RESULT cr = (KORB_PUBLISH(c, slots + 2), korb_check_funcall(c, &slots[1], korb_intern_lit(c->vm, "to_int", 6)));
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (KORB_TRUTHY(cr.value) && KORB_INTEGER_P(slots[1])) { *out = true; return RESULT_OK(KORB_NIL); }
    }
    return RESULT_OK(KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* include?/member?: membership of a single value (a Range/other container is not an element). */
static RESULT korb_m_range_include(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    korb_value x = KORB_SLICE_GET(a, 0);
    const KorbRange *const r = VAL2RANGE(self);
    /* Fully-open (nil..nil): true for a Numeric/Time value, TypeError otherwise —
     * checked before the container-argument short-circuit so (nil..nil).include?([])
     * raises rather than returning false. */
    if (r->rbegin == KORB_NIL && r->rend == KORB_NIL) {
        bool linear = FIXNUM_P(x) || KORB_FLOAT_P(x) || KORB_BIGNUM_P(x) || KORB_RATIONAL_P(x) || KORB_COMPLEX_P(x);
        if (!linear && KORB_OBJECT_P(x)) {
            const korb_value dcls = korb_dispatch_class(c, x);
            const korb_value num = korb_const_get(c->vm, korb_intern_lit(c->vm, "Numeric", 7));
            const korb_value tim = korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4));
            linear = (num != KORB_NIL && korb_class_has_ancestor(dcls, num)) ||
                     (tim != KORB_NIL && korb_class_has_ancestor(dcls, tim));
        }
        if (linear) return RESULT_OK(KORB_TRUE);
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "cannot determine inclusion in beginless/endless ranges"));
    }
    /* a container never matches, but CRuby checks the bounds first: a String range with a nil end, and a begin without #succ, raise */
    if ((KORB_RANGE_P(x) || KORB_ARRAY_P(x) || KORB_HASH_P(x)) &&
        !KORB_STRING_P(r->rbegin) && !KORB_STRING_P(r->rend) && !KORB_OBJECT_P(r->rbegin) && !KORB_OBJECT_P(r->rend) &&
        !KORB_ARRAY_P(r->rbegin) && !KORB_HASH_P(r->rbegin) && !KORB_CLASS_P(r->rbegin)) return RESULT_OK(KORB_FALSE);
    /* String-element range: CRuby uses #succ-membership (a value is in the range
     * iff it appears in the begin, begin.succ, … , end sequence), with #to_str
     * coercion of the argument, and raises TypeError for an open (nil) bound. */
    if (KORB_STRING_P(r->rbegin) || KORB_STRING_P(r->rend)) {
        if (r->rbegin == KORB_NIL || r->rend == KORB_NIL)
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "cannot determine inclusion in beginless/endless ranges"));
        if (!(KORB_STRING_P(r->rbegin) && KORB_STRING_P(r->rend))) goto not_both_strings;   /* only one end is a String: the generic path (the loop below reads both as strings) */
        slots[0] = self;                  /* root the range (holds begin/end) */
        slots[1] = x;                                    /* the (maybe to_str-coerced) argument */
        if (!KORB_STRING_P(slots[1])) {                  /* coerce via #to_str; non-convertible → false */
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            if (KORB_OBJECT_P(slots[1]) && (KORB_PUBLISH(c, slots + 2), korb_responds_to_coerce(c, slots[1], to_str))) {
                RESULT sr = korb_send_impl_sp(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return (KORB_PUBLISH(c, slots + 2), korb_raise_conv_mismatch(c, (slots + 2)[-1], sr.value, "String", "to_str"));
                if (!KORB_STRING_P(sr.value)) return RESULT_OK(KORB_FALSE);   /* to_str gives nil: not a String (CRuby false) */
                slots[1] = sr.value;
            } else return RESULT_OK(KORB_FALSE);
        }
        const bool excl = VAL2RANGE(slots[0])->exclude_end;
        slots[2] = VAL2RANGE(slots[0])->rbegin;          /* current = begin (rooted) */
        const korb_value end = VAL2RANGE(slots[0])->rend;
        {   /* single ASCII bytes compare by code, not by #succ ("A".."z" holds "_") — CRuby */
            const KorbString *const bs = VAL2STR(slots[2]), *const es = VAL2STR(end), *const vs = VAL2STR(slots[1]);
            if (bs->len == 1 && es->len == 1 && vs->len <= 1) {
                if (vs->len == 0) return RESULT_OK(KORB_FALSE);
                const unsigned char b = (unsigned char)korb_str_ptr(bs)[0], e = (unsigned char)korb_str_ptr(es)[0],
                                    v = (unsigned char)korb_str_ptr(vs)[0];
                if (b < 0x80 && e < 0x80 && v < 0x80)
                    return RESULT_OK(b <= e && ((b <= v && v < e) || (!excl && v == e)) ? KORB_TRUE : KORB_FALSE);
            }
            /* rb_str_upto_each: a begin past the end (or equal to an excluded end) yields nothing — unless both
             * are digit strings, which it counts as numbers ("9".."10") */
            bool digits = bs->len > 0 && es->len > 0;
            for (uint32_t k = 0; digits && k < bs->len; k++) digits = korb_str_ptr(bs)[k] >= '0' && korb_str_ptr(bs)[k] <= '9';
            for (uint32_t k = 0; digits && k < es->len; k++) digits = korb_str_ptr(es)[k] >= '0' && korb_str_ptr(es)[k] <= '9';
            const char *bp = korb_str_ptr(bs), *ep = korb_str_ptr(es);
            uint32_t bl = bs->len, ell = es->len;
            if (digits) {                                /* as numbers: drop leading zeros, then the longer is larger */
                while (bl > 1 && *bp == '0') { bp++; bl--; }
                while (ell > 1 && *ep == '0') { ep++; ell--; }
            }
            const int cmp = digits && bl != ell ? (bl > ell ? 1 : -1) : memcmp(bp, ep, bl < ell ? bl : ell);
            const int ord = cmp != 0 ? cmp : (bl > ell) - (bl < ell);
            if (ord > 0 || (excl && ord == 0) || (bs->len == 0 && es->len == 0)) return RESULT_OK(KORB_FALSE);   /* "".succ is "": the walk ends at once */
        }
        slots[3] = end;                                  /* end (rooted) */
        const uint32_t el = korb_utf8_count(korb_str_ptr(VAL2STR(end)), VAL2STR(end)->len);
        const uint32_t mid_succ = korb_intern_lit(c->vm, "succ", 4);
        for (int guard = 0; guard < 10000000; guard++) {
            const KorbString *cur = VAL2STR(slots[2]), *xs = VAL2STR(slots[1]);
            const bool cur_eq_end = (cur->len == VAL2STR(slots[3])->len && memcmp(korb_str_ptr(cur), korb_str_ptr(VAL2STR(slots[3])), cur->len) == 0);
            if (!(excl && cur_eq_end)) {                  /* check membership (skip end itself when exclusive) */
                if (cur->len == xs->len && memcmp(korb_str_ptr(cur), korb_str_ptr(xs), cur->len) == 0) return RESULT_OK(KORB_TRUE);
            }
            if (cur_eq_end) return RESULT_OK(KORB_FALSE); /* reached end without a match */
            if (korb_utf8_count(korb_str_ptr(cur), cur->len) > el) return RESULT_OK(KORB_FALSE);   /* overshot end length */
            slots[4] = slots[2];                          /* stage current as the #succ receiver */
            RESULT sc = korb_send_impl_sp(c, slots + 5, mid_succ, 0, 0, NULL, NULL, NULL);   /* current = current.succ */
            if (UNLIKELY(sc.state != KORB_NORMAL)) return sc;
            if (UNLIKELY(!KORB_STRING_P(sc.value))) return RESULT_OK(KORB_FALSE);
            slots[2] = sc.value;
        }
        return RESULT_OK(KORB_FALSE);
    }
not_both_strings: ;
    /* Non-string range: classify by the DEFINED bound (either may be nil for an
     * open range).  Numeric → cover (works for open ranges).  Custom Comparable
     * → succ-membership, but an open bound can't be walked → TypeError. */
    const korb_value defb = (r->rbegin != KORB_NIL) ? r->rbegin : r->rend;
    if (KORB_ARRAY_P(defb) || KORB_HASH_P(defb) || KORB_CLASS_P(defb)) {   /* not linear, no #succ: Enumerable#include? iterates */
        char nm[128];
        if (r->rbegin == KORB_NIL || r->rend == KORB_NIL) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "cannot determine inclusion in beginless/endless ranges"));
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from %s", korb_range_iter_name(c, defb, nm, sizeof nm)));
    }
    if (!KORB_OBJECT_P(defb)) {
        return (KORB_PUBLISH(c, slots), korb_m_range_cover(c, self, a));        /* numeric/other → cover-based (fast) */
    }
    /* CRuby treats Numeric (incl. subclasses) and Time bounds as "linear objects"
     * → #cover? logic (works for open ranges), never #succ iteration. */
    else if (({ const korb_value dcls = korb_dispatch_class(c, defb);
                const korb_value num = korb_const_get(c->vm, korb_intern_lit(c->vm, "Numeric", 7));
                const korb_value tim = korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4));
                (num != KORB_NIL && korb_class_has_ancestor(dcls, num)) ||
                (tim != KORB_NIL && korb_class_has_ancestor(dcls, tim)); })) {
        return (KORB_PUBLISH(c, slots), korb_m_range_cover(c, self, a));
    }
    else if (({ bool edge; const RESULT er = (KORB_PUBLISH(c, slots), korb_range_integer_edge_p(c, self, &edge));
                if (UNLIKELY(er.state != KORB_NORMAL)) return er;
                edge; })) {
        /* range_integer_edge_p: an endpoint that converts to an Integer makes the range linear: cover?, never #succ */
        return (KORB_PUBLISH(c, slots), korb_m_range_cover(c, self, a));
    }
    /* below here r / defb are stale: #to_int (or #method_missing) may have run Ruby and moved the Range */
    else if (({ const KorbRange *const r2 = VAL2RANGE(self);
                korb_responds_to(c, r2->rbegin != KORB_NIL ? r2->rbegin : r2->rend, korb_intern_lit(c->vm, "to_str", 6)); })) {
        /* a String-coercible Comparable bound (e.g. mspec's SpecVersion) is treated
         * like a String range by CRuby's #include?, which for such objects reduces
         * to #cover? (a <=> comparison) rather than #succ iteration. */
        return (KORB_PUBLISH(c, slots), korb_m_range_cover(c, self, a));
    }
    else if (VAL2RANGE(self)->rbegin == KORB_NIL || VAL2RANGE(self)->rend == KORB_NIL) {
        /* custom-object range with an open bound → can't succ-walk → TypeError. */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "cannot determine inclusion in beginless/endless ranges"));
    }
    else {
        /* custom-object range → succ-membership: walk begin, begin.succ, ...
         * checking == x, until current passes end (CRuby: include? ≠ cover here). */
        if (!korb_responds_to(c, VAL2RANGE(self)->rbegin, korb_intern_lit(c->vm, "succ", 4))) {   /* range_each: no #succ is a TypeError */
            char nm[128];
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from %s", korb_range_iter_name(c, VAL2RANGE(self)->rbegin, nm, sizeof nm)));
        }
        slots[0] = VAL2RANGE(self)->rbegin;    /* current (rooted; re-read: respond_to? ran Ruby) */
        slots[1] = KORB_SLICE_GET(a, 0);                     /* target */
        slots[2] = VAL2RANGE(self)->rend;                                  /* end (may be nil) */
        const bool excl = VAL2RANGE(self)->exclude_end;
        const uint32_t mid_eq = korb_intern_lit(c->vm, "==", 2);
        const uint32_t mid_succ = korb_intern_lit(c->vm, "succ", 4);
        for (int guard = 0; guard < 10000000; guard++) {
            if (slots[2] != KORB_NIL) {                      /* current <=> end → stop once past the end */
                int cv;                                      /* r_less: rb_cmpint (a Float or any #> / #< result too) */
                CHECK((KORB_PUBLISH(c, slots + 5), korb_comparable_cmp(c, slots[0], slots[2], &cv)));
                if (cv == 2) return RESULT_OK(KORB_FALSE);   /* nil ends the walk */
                if (excl ? (cv >= 0) : (cv > 0)) return RESULT_OK(KORB_FALSE);
            }
            slots[3] = slots[0]; slots[4] = slots[1];        /* current == x */
            RESULT eq = korb_send_impl_sp(c, slots + 5, mid_eq, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(eq.state != KORB_NORMAL)) return eq;
            if (KORB_TRUTHY(eq.value)) return RESULT_OK(KORB_TRUE);
            slots[3] = slots[0];                             /* current = current.succ */
            RESULT sc = korb_send_impl_sp(c, slots + 4, mid_succ, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sc.state != KORB_NORMAL)) return sc;
            slots[0] = sc.value;
        }
        return RESULT_OK(KORB_FALSE);
    }
}
/* COKORUBY-LEGACY(m3): left:b_value x = slots[2 * k], y = |  slots[2 * k + 1], */

/* Range#== — another Range with == begin / == end and the same exclude_end. */
/* Range#== / #eql?: equal iff exclude_end matches and both endpoints compare
 * equal — via `mid` (== or eql?) so a custom-object endpoint's own operator is
 * honoured; korb_value_eq handles nil/cross-numeric fast without a dispatch. */
static RESULT korb_range_eq_via(CTX *c, korb_value self, korb_slice a, uint32_t mid, bool strict) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_RANGE_P(o)) return RESULT_OK(KORB_FALSE);
    if (SELF_RANGE->exclude_end != VAL2RANGE(o)->exclude_end) return RESULT_OK(KORB_FALSE);
    slots[0] = SELF_RANGE->rbegin; slots[1] = VAL2RANGE(o)->rbegin;   /* stage endpoints below the send area (GC-rooted) */
    slots[2] = SELF_RANGE->rend;   slots[3] = VAL2RANGE(o)->rend;
    for (int k = 0; k < 2; k++) {                                     /* k=0 begins, k=1 ends */
        const korb_value x = slots[2 * k], y = slots[2 * k + 1];
        bool eq;
        if (x == y && KORB_OBJECT_P(x)) {                             /* rb_equal / rb_eql: the same object is equal without a call */
            eq = true;
        } else if (KORB_OBJECT_P(x) || KORB_OBJECT_P(y)) {            /* dispatch the endpoint's own operator */
            slots[4] = x; slots[5] = y;                              /* recv, arg */
            RESULT r = korb_send_impl_sp(c, slots + 6, mid, 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            eq = KORB_TRUTHY(r.value);
        } else {                                                     /* eql? is type-strict (1.eql?(1.0)=false); == is cross-numeric */
            eq = strict ? korb_value_eql(x, y) : korb_value_eq(x, y);
        }
        if (!eq) return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_m_range_eq(CTX *c, korb_value self, korb_slice a) {
    return korb_range_eq_via(c, self, a, c->vm->mid_eq, false);
}
static RESULT korb_m_range_eql(CTX *c, korb_value self, korb_slice a) {
    return korb_range_eq_via(c, self, a, korb_intern_lit(c->vm, "eql?", 4), true);
}
/* build an array of `take` consecutive ints from `from`, step +1 (asc) or -1 (desc). */
static RESULT korb_range_seq(CTX *c, korb_sword_t from, uint32_t take, int step) {
    korb_value sv[2];
    korb_value dst = UNWRAP(korb_ary_new(c, take));
    for (uint32_t i = 0; i < take; i++) {               /* past a Fixnum the values go on as Bignums */
        sv[1] = UNWRAP(korb_int_from_i128(c, (__int128)from + (__int128)step * i));
        CHECK(korb_ary_push_val(c, dst, sv[1]));
    }
    return RESULT_OK(dst);
}
static RESULT korb_m_range_first(CTX *c, korb_value self, korb_slice a);
static RESULT korb_m_range_min(CTX *c, korb_value self, korb_slice a) {
    const KorbRange *r = SELF_RANGE;
    if (UNLIKELY(r->rbegin == KORB_NIL)) return korb_raise(c, KORB_E_RANGE, 0, "cannot get the minimum of beginless range");
    if (KORB_SLICE_LEN(a) != 0) return korb_m_range_first(c, self, a);
    korb_sword_t lo, hi;
    if (korb_range_int_bounds(r, &lo, &hi)) return RESULT_OK(hi > lo ? LONG2FIX(lo) : KORB_NIL);
    if (r->rend != KORB_NIL) {                            /* non-int: begin, unless begin > end → empty → nil */
        int cmp; const RESULT cr = korb_range_cmp(c, r->rbegin, r->rend, &cmp);   /* r_less: a nil <=> counts as greater */
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        r = SELF_RANGE;
        if (cmp == 1 || cmp == 2 || (r->exclude_end && cmp == 0)) return RESULT_OK(KORB_NIL);
    }
    return RESULT_OK(r->rbegin);
}
static RESULT korb_m_ary_max(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_range_max(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[3];
    const KorbRange *r = SELF_RANGE;
    if (UNLIKELY(r->rend == KORB_NIL)) return korb_raise(c, KORB_E_RANGE, 0, "cannot get the maximum of endless range");
    if (UNLIKELY(r->rbegin == KORB_NIL && r->exclude_end && !korb_range_num_p(c, r->rend)))
        return korb_raise(c, KORB_E_RANGE, 0, "cannot get the maximum of beginless range with custom comparison method");
    KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a));
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) == KORB_NIL && !(r->exclude_end && !korb_range_num_p(c, r->rend))))
        return korb_raise_no_int(c, KORB_NIL);   /* max(nil): only an exclusive range with a non-numeric end goes to Enumerable#max, which ignores nil (CRuby) */
    if (UNLIKELY(r->rbegin != KORB_NIL && (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL)   /* max of a non-Integer numeric end: the end itself (CRuby range_max: cmp first) */
                 && !KORB_INTEGER_P(r->rend) && korb_range_num_p(c, r->rend) && korb_range_num_p(c, r->rbegin))) {
        int cmp; RESULT cr = korb_range_cmp(c, r->rbegin, r->rend, &cmp);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        r = SELF_RANGE;
        if (cmp == 1) return RESULT_OK(KORB_NIL);
        if (cmp != 2) {
            if (r->exclude_end) return korb_raise(c, KORB_E_TYPE, 0, "cannot exclude non Integer end value");
            return RESULT_OK(r->rend);
        }
    }
    /* An exclusive numeric range needs end-1, which only exists for an Integer end (max(n) goes to reverse_each instead). */
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0 && r->exclude_end && !KORB_INTEGER_P(r->rend) && korb_range_num_p(c, r->rend)))
        return korb_raise(c, KORB_E_TYPE, 0, "cannot exclude non Integer end value");
    if (UNLIKELY(r->exclude_end && KORB_INTEGER_P(r->rend) && r->rbegin != KORB_NIL && !KORB_INTEGER_P(r->rbegin)
                 && (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL) && korb_range_num_p(c, r->rbegin))) {
        int cmp; RESULT cr = korb_range_cmp(c, r->rbegin, r->rend, &cmp);   /* (1.0...3).max: CRuby range_max */
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cmp == 1 || cmp == 0) return RESULT_OK(KORB_NIL);
        if (cmp != 2) return korb_raise(c, KORB_E_TYPE, 0, "cannot exclude end value with non Integer begin value");
        r = SELF_RANGE;
    }
    if (KORB_SLICE_LEN(a) >= 1 && FIXNUM_P(KORB_SLICE_GET(a, 0)) && FIX2LONG(KORB_SLICE_GET(a, 0)) < 0)   /* any range, before Enumerable#max's wording */
        return korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size (or size too big)");
    { korb_sword_t cn; if (KORB_SLICE_LEN(a) >= 1 && korb_to_index(KORB_SLICE_GET(a, 0), &cn)) CHECK(korb_count_alloc_check(c, cn)); }
    if (UNLIKELY(SELF_RANGE->rbegin == KORB_NIL)) {       /* beginless: count down from the end */
        r = SELF_RANGE;
        if (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL) {   /* max → the end */
            if (!r->exclude_end) return RESULT_OK(r->rend);
            if (FIXNUM_P(r->rend)) return RESULT_OK(LONG2FIX(FIX2LONG(r->rend) - 1));
            if (KORB_BIGNUM_P(r->rend)) return korb_int_arith(c, r->rend, LONG2FIX(1), 1, 0);
            return korb_raise(c, KORB_E_TYPE, 0, "cannot exclude non Integer end value");
        }
        if (FIXNUM_P(r->rend)) {                          /* max(n) → [end, end-1, ...] */
            korb_sword_t n;
            CHECK(korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n));   /* NUM2LONG */
            r = SELF_RANGE;                               /* #to_int on n may have moved it */
            if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size (or size too big)");   /* range_first */
            const korb_sword_t top = FIX2LONG(r->rend) - (r->exclude_end ? 1 : 0);
            return korb_range_seq(c, top, (uint32_t)n, -1);
        }
    }
    r = SELF_RANGE;                                       /* after korb_count_alloc_check (it allocates to raise) */
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds(r, &lo, &hi)) {            /* non-fixnum bounds */
        /* Bignum-bounded Integer range (e.g. 0...2**64): max is end / end-1 with
         * no materialization (korb_range_int_bounds only recognises Fixnum). */
        if (KORB_INTEGER_P(r->rbegin) && KORB_INTEGER_P(r->rend) &&
            (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL)) {
            const int cmp = korb_int_cmp(r->rbegin, r->rend);
            if (cmp > 0 || (r->exclude_end && cmp == 0)) return RESULT_OK(KORB_NIL);   /* empty */
            if (!r->exclude_end) return RESULT_OK(r->rend);
            return korb_int_arith(c, r->rend, LONG2FIX(1), 1, 0);              /* exclusive: end - 1 */
        }
        /* max(n) on the same Bignum-bounded range: count down from the top. */
        if ((r->rbegin == KORB_NIL || KORB_INTEGER_P(r->rbegin)) && KORB_INTEGER_P(r->rend) &&
            KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
            korb_sword_t n;
            CHECK(korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n));
            if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size (or size too big)");   /* range_first */
            CHECK(korb_count_alloc_check(c, n));
            const bool bounded = SELF_RANGE->rbegin != KORB_NIL;
            if (bounded) {
                const int cmp = korb_int_cmp(SELF_RANGE->rbegin, SELF_RANGE->rend);
                if (cmp > 0 || (SELF_RANGE->exclude_end && cmp == 0)) return korb_ary_new(c, 0);
            }
            sv[0] = SELF_RANGE->rend;                  /* rooted: bignum arithmetic allocates */
            if (SELF_RANGE->exclude_end) sv[0] = UNWRAP(korb_int_arith(c, sv[0], LONG2FIX(1), 1, 0));
            sv[1] = UNWRAP(korb_ary_new(c, (uint32_t)n));
            korb_value dst = sv[1];
            for (korb_sword_t i = 0; i < n; i++) {
                sv[2] = UNWRAP(korb_int_arith(c, sv[0], LONG2FIX(i), 1, 0));
                if (bounded && korb_int_cmp(sv[2], SELF_RANGE->rbegin) < 0) break;
                CHECK(korb_ary_push_val(c, dst, sv[2]));
            }
            return RESULT_OK(dst);
        }
        /* Non-numeric INCLUSIVE range (Time..Time, 'f'..'l'): the max is simply
         * the end (when begin <= end) — no #succ / to_a materialization needed.
         * Exclusive non-numeric still needs the succ-strided to_a below. */
        if (!r->exclude_end && r->rend != KORB_NIL &&
            (KORB_SLICE_LEN(a) == 0 || KORB_SLICE_GET(a, 0) == KORB_NIL)) {
            int cmp; RESULT cr = korb_range_cmp(c, r->rbegin, r->rend, &cmp);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            r = SELF_RANGE;   /* #<=> ran Ruby: the range may have moved */
            if (cmp != 2) return RESULT_OK(cmp <= 0 ? r->rend : KORB_NIL);
        }
        if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* range_max: NUM2LEN(n) comes before reverse_each iterates (Float begin: "can't iterate") */
            korb_sword_t cn;
            CHECK(korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &cn));
            if (UNLIKELY(cn < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size (or size too big)");
            if (!KORB_INTEGER_P(KORB_SLICE_GET(a, 0)) && FIXABLE(cn)) a = (sv[1] = LONG2FIX(cn), KORB_SLICE_MAKE(&sv[1], 1));   /* #to_int is called once; an Integer n (2**62 is past a Fixnum) is passed as is */
        }
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));   /* non-integer (String …) → via to_a */
        return korb_m_ary_max(c, sv[0], a, NULL, NULL, NULL);
    }
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* max(n) → last n descending */
        korb_sword_t n;
        CHECK(korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n));   /* NUM2LONG */
        if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size (or size too big)");   /* range_max */
        r = SELF_RANGE;                                   /* #to_int on n may have moved it */
        if (!korb_range_int_bounds(r, &lo, &hi)) return korb_raise(c, KORB_E_TYPE, 0, "can't iterate");
        if (n > hi - lo) n = hi > lo ? hi - lo : 0;   /* clamp before narrowing */
        const uint32_t take = (uint32_t)n;
        return korb_range_seq(c, hi - 1, take, -1);
    }
    if (korb_range_int_bounds(r, &lo, &hi)) return RESULT_OK(hi > lo ? LONG2FIX(hi - 1) : KORB_NIL);
    if (r->exclude_end) return korb_raise(c, KORB_E_TYPE, 0, "cannot exclude non Integer end value");
    return RESULT_OK(r->rend);
}
static RESULT korb_m_ary_take(CTX *c, korb_value self, korb_slice a);
static RESULT korb_range_seq(CTX *c, korb_sword_t from, uint32_t take, int step);   /* fwd */
static inline bool korb_range_endless_p(const KorbRange *r);   /* fwd */
static RESULT korb_range_via_enum(CTX *c, korb_value self, const char *name, korb_slice a,
                                  NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */
   /* fwd */
static RESULT korb_m_range_take(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    { korb_sword_t cn; if (KORB_SLICE_LEN(a) >= 1 && korb_to_index(KORB_SLICE_GET(a, 0), &cn)) CHECK((KORB_PUBLISH(c, slots), korb_count_alloc_check(c, cn))); }
    const bool inf_end = KORB_FLOAT_P(SELF_RANGE->rend) && isinf(korb_float_val(SELF_RANGE->rend)) && korb_float_val(SELF_RANGE->rend) > 0;
    if (SELF_RANGE->rend == KORB_NIL || inf_end) {      /* endless / +Infinity end: take n consecutive from begin */
        korb_sword_t n;
        if (KORB_BIGNUM_P(SELF_RANGE->rbegin)) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "take", a, NULL, NULL, NULL));   /* (2**70..).take(n) */
        if (!FIXNUM_P(SELF_RANGE->rbegin)) {             /* ("a"..).take(n): n #succ steps (String, Symbol, any #succ) */
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_strish(c, self)));
            if (slots[0] == KORB_NIL) slots[0] = SELF_RANGE->rbegin;
            else slots[0] = VAL2RANGE(slots[0])->rbegin;
            if (!KORB_OBJECT_P(slots[0]) && !KORB_STRING_P(slots[0]) && !SYMBOL_P(slots[0]))
                return (KORB_PUBLISH(c, slots), korb_range_cant_iterate(c, slots[0]));
            if (!korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "succ", 4)))
                return (KORB_PUBLISH(c, slots), korb_range_cant_iterate(c, slots[0]));
            CHECK((KORB_PUBLISH(c, slots + 1), korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n)));
            if (UNLIKELY(n < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to take negative size"));
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_ary_new(c, n < 16 ? (uint32_t)n : 16)));
            for (korb_sword_t i = 0; i < n; i++) {
                CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, slots[1], slots[0])));
                if (i + 1 == n) break;
                slots[2] = slots[0];
                slots[0] = UNWRAP(korb_send_sp(c, slots + 3, korb_intern_lit(c->vm, "succ", 4), 0, 0));
            }
            return RESULT_OK(slots[1]);
        }
        CHECK((KORB_PUBLISH(c, slots), korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n)));
        if (UNLIKELY(n < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to take negative size"));
        return (KORB_PUBLISH(c, slots), korb_range_seq(c, FIX2LONG(SELF_RANGE->rbegin), (uint32_t)n, +1));
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        if (KORB_BIGNUM_P(SELF_RANGE->rend) && (FIXNUM_P(SELF_RANGE->rbegin) || KORB_BIGNUM_P(SELF_RANGE->rbegin))) {   /* (1..2**70).take(n): n elements, not the whole to_a */
            korb_sword_t n;
            CHECK((KORB_PUBLISH(c, slots), korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n)));   /* a Bignum n: RangeError as in CRuby */
            return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "take", a, NULL, NULL, NULL));
        }
        if (korb_range_endless_p(SELF_RANGE) || (KORB_BIGNUM_P(SELF_RANGE->rbegin) && KORB_FLOAT_P(SELF_RANGE->rend))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "take", a, NULL, NULL, NULL));
        if (KORB_OBJECT_P(SELF_RANGE->rbegin)) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "take", a, NULL, NULL, NULL));   /* a #succ that never ends: take n, not to_a */
        { korb_sword_t cn;                                /* Enumerable#take checks n before it iterates: (1.0..2.0).take(0) is [] */
          CHECK((KORB_PUBLISH(c, slots), korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &cn)));
          if (UNLIKELY(cn < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to take negative size"));
          if (UNLIKELY(cn == 0)) return (KORB_PUBLISH(c, slots), korb_ary_new(c, 0));
          if (!KORB_INTEGER_P(KORB_SLICE_GET(a, 0)) && FIXABLE(cn)) a = (slots[1] = LONG2FIX(cn), KORB_SLICE_MAKE(&slots[1], 1));   /* the converted n: #to_int is called once; an Integer n (2**62 is past a Fixnum) is passed as is */
          }
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 2), korb_m_ary_take(c, slots[0], a));
    }
    korb_sword_t n;
    CHECK((KORB_PUBLISH(c, slots), korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n)));
    if (UNLIKELY(n < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to take negative size"));
    korb_sword_t end = lo + n; if (end > hi) end = hi;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(end > lo ? end - lo : 0)))));
    for (korb_sword_t i = lo; i < end; i++) CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), LONG2FIX(i))));
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Range#initialize(begin, end, exclude_end = false) — private; only usable on a
 * freshly allocated Range (CRuby raises NameError/FrozenError on a live one). */
static RESULT korb_m_range_initialize(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[2];
    const uint32_t n = KORB_SLICE_LEN(a);
    if (UNLIKELY(n < 2 || n > 3))
        return korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2..3)", n);
    const korb_value rv = self;
    if (UNLIKELY(!KORB_RANGE_P(rv))) return korb_raise(c, KORB_E_TYPE, 0, "not a range");
    /* "already initialized" for a subclass / singleton Range (unfrozen) is (begin, end) != (nil, nil). */
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)rv)->flags & KORB_FL_FROZEN))   /* an initialized exact Range, or Range.allocate.freeze */
        return korb_raise_frozen_at(c, rv, 0);   /* "can't modify frozen Range: 1..2" (CRuby) */
    if (UNLIKELY(!(((const AroObjectHeader *)(uintptr_t)rv)->flags & KORB_FL_RANGE_UNINIT)))   /* only Range.allocate's result is uninitialized */
        return korb_raise(c, KORB_E_NAME, 0, "'initialize' called twice");
    /* both endpoints must be mutually comparable (nil is the beginless/endless mark) */
    const korb_value bv = KORB_SLICE_GET(a, 0), ev = KORB_SLICE_GET(a, 1);
    if (bv != KORB_NIL && ev != KORB_NIL) {
        sv[0] = bv; sv[1] = ev;
        RESULT cr = korb_send(c, sv[0], korb_intern_lit(c->vm, "<=>", 3), 0, 1, &sv[1]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value == KORB_NIL)) return korb_raise(c, KORB_E_ARGUMENT, 0, "bad value for range");
    }
    KorbRange *const r = VAL2RANGE(self);   /* `<=>` may have moved it */
    ARO_STORE(c, r, &r->rbegin, KORB_SLICE_GET(a, 0));
    ARO_STORE(c, r, &r->rend,   KORB_SLICE_GET(a, 1));
    r->exclude_end = (n >= 3 && KORB_TRUTHY(KORB_SLICE_GET(a, 2))) ? 1u : 0u;
    AroObjectHeader *const h = (AroObjectHeader *)(uintptr_t)r;
    h->flags &= ~(uint32_t)KORB_FL_RANGE_UNINIT;
    if (!(h->flags & KORB_FL_HAS_KLASS)) h->flags |= KORB_FL_FROZEN;   /* exactly Range (no subclass / singleton): frozen once initialized (CRuby range_init) */
    return RESULT_OK(KORB_NIL);
}
/* range_first reads n with NUM2LONG, then Enumerable#first (rb_call_super) reads it again: #to_int runs twice */
static __attribute__((noinline, cold)) RESULT korb_range_first_arg_again(CTX *c, korb_value v, korb_sword_t *out) {
    return korb_range_count_arg(c, v, out);
}
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots, 1), NULL,  | _SLICE_MAKE(slots, 1)),;cursor-io */

static RESULT korb_m_range_first(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(SELF_RANGE->rbegin == KORB_NIL))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot get the first element of beginless range"));
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a)); } while (0);
    if (KORB_SLICE_LEN(a) >= 1) {                         /* range_first's own check, before #take's wording */
        korb_sword_t n;
        CHECK((KORB_PUBLISH(c, slots), korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n)));
        if (UNLIKELY(!FIXNUM_P(KORB_SLICE_GET(a, 0)))) CHECK((KORB_PUBLISH(c, slots), korb_range_first_arg_again(c, KORB_SLICE_GET(a, 0), &n)));
        if (UNLIKELY(n < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size (or size too big)"));
        CHECK((KORB_PUBLISH(c, slots), korb_count_alloc_check(c, n)));
        if (n > 0 && KORB_OBJECT_P(SELF_RANGE->rbegin) && SELF_RANGE->rend != KORB_NIL) {   /* CRuby's first_i stops at the (n+1)th yield, so #succ runs n times */
            slots[0] = LONG2FIX(n + 1);
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_range_via_enum(c, self, "take", KORB_SLICE_MAKE(slots, 1), NULL, NULL, NULL)));
            if (VAL2ARY(slots[0])->len <= (uint32_t)n) return RESULT_OK(slots[0]);
            slots[1] = LONG2FIX(n);
            return (KORB_PUBLISH(c, slots + 2), korb_m_ary_take(c, slots[0], KORB_SLICE_MAKE(&slots[1], 1)));
        }
        if (UNLIKELY(n == 0)) {                           /* first(0) still calls #each, which refuses a begin without #succ (take(0) does not iterate) */
            const korb_value b = SELF_RANGE->rbegin;
            if (!KORB_INTEGER_P(b) && !KORB_STRING_P(b) && !korb_responds_to(c, b, korb_intern_lit(c->vm, "succ", 4)))
                return (KORB_PUBLISH(c, slots), korb_range_cant_iterate(c, b));
        }
        slots[0] = LONG2FIX(n);
        return (KORB_PUBLISH(c, slots + 1), korb_m_range_take(c, self, KORB_SLICE_MAKE(slots, 1)));
    }
    return RESULT_OK(SELF_RANGE->rbegin);
}
static RESULT korb_range_each_to_a(CTX *c, korb_value self);  /* fwd */
static RESULT korb_range_big_last(CTX *c, korb_value lo, korb_value hi, bool excl, korb_sword_t n);   /* below */
static RESULT korb_m_range_last(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[1];
    const KorbRange *const range = SELF_RANGE;
    if (UNLIKELY(range->rend == KORB_NIL))
        return korb_raise(c, KORB_E_RANGE, 0, "cannot get the last element of endless range");
    const uint32_t argc = KORB_SLICE_LEN(a);
    if (argc == 0) return RESULT_OK(range->rend);

    if (UNLIKELY(!korb_range_each_booted(c->vm) || (!KORB_PLAIN_BUILTIN(self) && !korb_range_each_own_p(c, self)))) {
        sv[0] = self;
        sv[0] = UNWRAP(korb_send(c, sv[0], korb_intern_lit(c->vm, "__last_ary", 10), 0, 0, NULL));
        return korb_m_ary_last(c, sv[0], a);
    }
    if (!KORB_INTEGER_P(range->rend) || (range->rbegin != KORB_NIL && !KORB_INTEGER_P(range->rbegin))) {
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_last(c, sv[0], a);
    }

    if (range->rbegin != KORB_NIL) {  /* rb_int_range_last checks emptiness before argc. */
        const int cmp = korb_int_cmp(range->rbegin, range->rend);
        if (cmp > 0 || (cmp == 0 && range->exclude_end)) return korb_ary_new(c, 0);
    }
    KORB_ARGC_CHECK(c, argc, 1, 1);
    korb_sword_t n;
    CHECK(korb_num2long(c, KORB_SLICE_GET(a, 0), &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "negative array size");

    const KorbRange *const converted = SELF_RANGE;
    const korb_value lo = converted->rbegin, hi = converted->rend;
    const bool excl = converted->exclude_end;
    if (!FIXNUM_P(hi) || (lo != KORB_NIL && !FIXNUM_P(lo)))
        return korb_range_big_last(c, lo, hi, excl, n);

    const korb_sword_t last = FIX2LONG(hi) - excl;
    if (lo != KORB_NIL) {
        const korb_sword_t span = last - FIX2LONG(lo);
        if (n - 1 > span) n = span + 1;
    }
    CHECK(korb_count_alloc_check(c, n));
    return korb_range_seq(c, last - n + 1, (uint32_t)n, +1);
}

static RESULT korb_m_ary_sum_b(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

/* (lo..hi).sum on Integers past a Fixnum: n * (lo + last) / 2 + init through Integer sends (GC-safe: operands live in slots) */
/* COKORUBY-TODO(m3): macro: left */
#define KORB_BIGOP(dst, x, op, y) do { const korb_value _bx = (x); const korb_value _by[1] = { (y) }; \
    const RESULT _br = korb_send(c, _bx, korb_intern_lit(c->vm, op, sizeof(op) - 1), 0, 1, _by); \
    if (UNLIKELY(_br.state != KORB_NORMAL)) { return _br; } \
    (dst) = _br.value; } while (0)
/* for legacy bodies whose live cells are slots[0..5]: publish above them before the plain-C send (it pushes at c->slots_top) */
#define KORB_BIGOP_L(dst, x, op, y) do { const korb_value _bx = (x); const korb_value _by[1] = { (y) }; KORB_PUBLISH(c, slots + 6); \
    const RESULT _br = korb_send(c, _bx, korb_intern_lit(c->vm, op, sizeof(op) - 1), 0, 1, _by); \
    if (UNLIKELY(_br.state != KORB_NORMAL)) { return _br; } \
    (dst) = _br.value; } while (0)
static RESULT korb_range_big_sum(CTX *c, const korb_value lo, const korb_value hi, const bool excl, const korb_value initv) {
    korb_value sv[8];
    sv[0] = lo; sv[1] = hi; sv[2] = initv;
    KORB_BIGOP(sv[3], sv[1], "<=>", sv[0]);                    /* hi <=> lo */
    if (sv[3] == LONG2FIX(-1) || (sv[3] == LONG2FIX(0) && excl)) return RESULT_OK(sv[2]);   /* empty */
    if (excl) { KORB_BIGOP(sv[4], sv[1], "-", LONG2FIX(1)); }   /* last */
    else sv[4] = sv[1];
    KORB_BIGOP(sv[5], sv[4], "-", sv[0]);
    KORB_BIGOP(sv[5], sv[5], "+", LONG2FIX(1));                    /* n */
    KORB_BIGOP(sv[6], sv[0], "+", sv[4]);                       /* lo + last */
    KORB_BIGOP(sv[5], sv[5], "*", sv[6]);
    KORB_BIGOP(sv[5], sv[5], "/", LONG2FIX(2));
    KORB_BIGOP(sv[5], sv[5], "+", sv[2]);
    return RESULT_OK(sv[5]);
}
static RESULT korb_range_big_last(CTX *c, const korb_value lo, const korb_value hi,
                                  const bool excl, korb_sword_t n) {
    korb_value sv[4];
    const korb_value one = LONG2FIX(1);
    sv[0] = lo;
    sv[1] = hi;
    if (excl) sv[1] = UNWRAP(korb_int_arith(c, sv[1], one, 1, 0));
    if (lo != KORB_NIL) {
        sv[2] = UNWRAP(korb_int_arith(c, sv[1], sv[0], 1, 0));
        sv[2] = UNWRAP(korb_int_arith(c, sv[2], one, 0, 0));
        korb_sword_t size;
        if (korb_to_index(sv[2], &size) && n > size) n = size;
    }
    CHECK(korb_count_alloc_check(c, n));
    sv[2] = UNWRAP(korb_int_from_i128(c, (__int128)n));
    sv[2] = UNWRAP(korb_int_arith(c, sv[1], sv[2], 1, 0));
    sv[3] = UNWRAP(korb_ary_new(c, (uint32_t)n));
    const korb_value dst = sv[3];
    for (korb_sword_t i = 0; i < n; i++) {
        sv[2] = UNWRAP(korb_int_arith(c, sv[2], one, 0, 0));
        CHECK(korb_ary_push_val(c, dst, sv[2]));
    }
    return RESULT_OK(dst);
}
static inline bool korb_range_endless_p(const KorbRange *r);   /* below */
static RESULT korb_range_via_enum(CTX *c, korb_value self, const char *name, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */
   /* below */
static RESULT korb_m_range_sum(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    korb_sword_t lo, hi;
    if (UNLIKELY(SELF_RANGE->rend == KORB_NIL || (block != NULL && korb_range_endless_p(SELF_RANGE))))
        return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "sum", a, block, def_env, cself));
    /* non-fixnum init (e.g. Float, Rational) must accumulate via "+" so the type
     * is preserved: (1..5).sum(0.5) => 15.5, not 15. */
    const bool nonint_init = KORB_SLICE_LEN(a) >= 1 && !FIXNUM_P(KORB_SLICE_GET(a, 0));
    if (block == NULL && (KORB_SLICE_LEN(a) == 0 || KORB_INTEGER_P(KORB_SLICE_GET(a, 0))) &&
        KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_INTEGER_P(SELF_RANGE->rend) && !korb_range_int_bounds(SELF_RANGE, &lo, &hi))
        return (KORB_PUBLISH(c, slots), korb_range_big_sum(c, SELF_RANGE->rbegin, SELF_RANGE->rend, SELF_RANGE->exclude_end,
                                  KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : LONG2FIX(0)));   /* a Bignum end: the series in closed form too */
    if (UNLIKELY(nonint_init && block == NULL && !KORB_INTEGER_P(KORB_SLICE_GET(a, 0)) && !KORB_FLOAT_P(KORB_SLICE_GET(a, 0)) && KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_INTEGER_P(SELF_RANGE->rend))) {
        if (korb_range_int_bounds(SELF_RANGE, &lo, &hi) && lo >= hi) return RESULT_OK(KORB_SLICE_GET(a, 0));   /* int_range_sum: an empty series is init as is */
        slots[0] = KORB_SLICE_GET(a, 0);                 /* CRuby's range_sum: rb_int_plus(init, series), so the series' #coerce takes init */
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_m_range_sum(c, self, KORB_SLICE_MAKE(NULL, 0), NULL, NULL, NULL)));
        bool handled;
        const RESULT cr = (KORB_PUBLISH(c, slots + 2), korb_try_coerce_p(c, &slots[0], &slots[1], "+", 0, &handled));
        if (handled || UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_TYPE, 0, "%s can't be coerced into Integer", korb_coerce_fail_name(c, slots[0])));
    }
    if (block != NULL || nonint_init || !korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {   /* block / non-int init / non-int range → via to_a */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_sum_b(c, slots[0], a, block, def_env, cself));
    }
    const korb_sword_t init_n = KORB_SLICE_LEN(a) >= 1 ? FIX2LONG(KORB_SLICE_GET(a, 0)) : 0;   /* a Fixnum here (nonint_init above) */
    if (hi <= lo) return RESULT_OK(LONG2FIX(init_n));
    /* the arithmetic series in closed form (CRuby): n * (lo + last) / 2, exact in 128 bits */
    const __int128 sum = (__int128)(hi - lo) * ((__int128)lo + (hi - 1)) / 2 + init_n;
    if (LIKELY(sum >= FIXNUM_MIN && sum <= FIXNUM_MAX)) return RESULT_OK(LONG2FIX((korb_sword_t)sum));
    /* past a Fixnum: the same formula on Integers (Bignum); recv at slots[0], arg at slots[1] */
    const uint32_t plus = korb_intern_lit(c->vm, "+", 1);
    slots[0] = LONG2FIX(hi - 1); slots[1] = LONG2FIX(lo);
    slots[0] = UNWRAP(korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "-", 1), 0, 1));   /* last - lo */
    slots[1] = LONG2FIX(1);
    slots[0] = UNWRAP(korb_send_sp(c, slots + 2, plus, 0, 1));                              /* n */
    slots[1] = LONG2FIX(lo); slots[2] = LONG2FIX(hi - 1);
    slots[1] = UNWRAP(korb_send_sp(c, slots + 3, plus, 0, 1));                              /* lo + last */
    slots[0] = UNWRAP(korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "*", 1), 0, 1));
    slots[1] = LONG2FIX(2);
    slots[0] = UNWRAP(korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "/", 1), 0, 1));
    slots[1] = LONG2FIX(init_n);
    return korb_send_sp(c, slots + 2, plus, 0, 1);
}
static RESULT korb_m_range_uninitialized(CTX *c, korb_value self, korb_slice a) {
    (void)c;(void)a;                          /* Marshal: Range.allocate dumps excl nil */
    return RESULT_OK((((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_RANGE_UNINIT) ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_range_frozen(CTX *c, korb_value self, korb_slice a) {
    (void)c;(void)a;                          /* frozen literals/Range.new carry the flag; a dup'd Range does not */
    return RESULT_OK((((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_FROZEN) ? KORB_TRUE : KORB_FALSE);
}

static RESULT korb_m_range_to_a(CTX *c, korb_value self, korb_slice a);
static RESULT korb_enum_new(CTX *c, korb_value vals, korb_value desc);
static RESULT korb_enum_desc(CTX *c, korb_value recv, const char *meth);
/* A #succ object range: begin, begin.succ, ... until #<=> passes end.  With a
 * block each value is yielded as it is made (an unbounded-looking range streams,
 * CRuby range_each_func); without one they are collected (#to_a).  Everything
 * lives in scanned slots so the #succ / #<=> dispatches are GC-safe. */
static RESULT korb_range_succ_iter(CTX *c, korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self) {
    korb_value sv[4];
    const uint32_t mid_succ = korb_intern_lit(c->vm, "succ", 4);
    const bool excl = SELF_RANGE->exclude_end;
    sv[0] = block ? KORB_NIL : UNWRAP(korb_ary_new(c, 8));   /* out (to_a) */
    sv[1] = SELF_RANGE->rbegin;                       /* cur */
    sv[2] = SELF_RANGE->rend;                         /* end */
    for (;;) {
        int cmp;                                         /* r_less: rb_cmpint of cur <=> end (a Float or any #> / #< result too) */
        CHECK(korb_comparable_cmp(c, sv[1], sv[2], &cmp));
        if (cmp == 2) break;                             /* nil: incomparable ends the walk */
        if (cmp > 0 || (excl && cmp == 0)) break;
        if (block) {
            sv[3] = sv[1];
            const RESULT yr = korb_block_yield(c, block, def_env, &sv[3], 1, captured_self);
            if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
        } else CHECK(korb_ary_push_val(c, sv[0], sv[1]));
        if (cmp == 0) break;
        sv[3] = sv[1];                             /* cur = cur.succ */
        RESULT sr = korb_send_impl(c, sv[3], mid_succ, 0, 0, NULL, NULL, NULL, NULL);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        sv[1] = sr.value;
    }
    return RESULT_OK(block ? self : sv[0]);
}
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots + 1, 2), bl;cursor-io */

static RESULT korb_m_range_each(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    if (block == NULL) {                              /* → Enumerator over the range's elements */
        /* Anything with no upper bound — `(1..)` as much as `(1..Float::INFINITY)`
         * — must NOT be materialized: hand back a #succ-driven generator
         * (prelude __each_endless_enum), as CRuby's lazily-sized enumerator does. */
        const korb_value rb0 = SELF_RANGE->rbegin, re0 = SELF_RANGE->rend;
        const bool numeric_begin = FIXNUM_P(rb0) || KORB_BIGNUM_P(rb0) || KORB_FLOAT_P(rb0);
        if (rb0 != KORB_NIL &&
            (re0 == KORB_NIL || (KORB_FLOAT_P(re0) && isinf(korb_float_val(re0)) && korb_float_val(re0) > 0))) {
            slots[0] = self;
            return korb_send_impl_sp(c, slots + 1, korb_intern_lit(c->vm, "__each_endless_enum", 19), 0, 0, NULL, NULL, NULL);
        }
        if (rb0 == KORB_NIL || KORB_FLOAT_P(rb0) || (re0 != KORB_NIL && (korb_range_endless_p(SELF_RANGE) || (KORB_BIGNUM_P(rb0) && KORB_FLOAT_P(re0))))) {   /* a Float begin: #each raises only when driven */   /* a Bignum bound (or a beginless range, whose #each raises): drive #each, sized by #size */
            slots[0] = self; slots[1] = ID2SYM(korb_intern_lit(c->vm, "each", 4));
            return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
        }
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, a)));
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_enum_desc(c, self, "each")));
        const RESULT er0 = (KORB_PUBLISH(c, slots + 2), korb_enum_new(c, slots[0], slots[1]));
        const RESULT er = korb_enum_each_like(c, er0, self);
        /* CRuby's Range#each enumerator answers #size only for a NUMERIC range
         * (`("a".."c").each.size` is nil, not 3). */
        if (LIKELY(er.state == KORB_NORMAL) && !numeric_begin) VAL2ENUM(er.value)->size_unknown = 1;
        return er;
    }
    if (UNLIKELY(KORB_FLOAT_P(SELF_RANGE->rend))) {   /* Float end: kept off the Fixnum..Fixnum path */
        if (KORB_INTEGER_P(SELF_RANGE->rbegin) && korb_float_val(SELF_RANGE->rend) == -INFINITY)
            return RESULT_OK(self);   /* nothing lies below an Integer begin and -Infinity */
        if (KORB_BIGNUM_P(SELF_RANGE->rbegin) && isfinite(korb_float_val(SELF_RANGE->rend))) {
            /* (2**70..2.0**71).each: iterate the equivalent Integer range (end floored; an integral end stays exclusive when asked) */
            const double ed = korb_float_val(SELF_RANGE->rend);
            const bool ex = SELF_RANGE->exclude_end && floor(ed) == ed;
            slots[0] = SELF_RANGE->rbegin;
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_flt_toint(c, floor(ed), 0)));
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_range_new(c, slots[0], slots[1], ex)));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_m_range_each(c, slots[1], a, block, def_env, captured_self)));
            return RESULT_OK(self);
        }
    }
    if (!FIXNUM_P(SELF_RANGE->rbegin) && !SYMBOL_P(SELF_RANGE->rbegin)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_strish(c, self)));
        if (slots[0] != KORB_NIL) {
            CHECK((KORB_PUBLISH(c, slots + 1), korb_m_range_each(c, slots[0], a, block, def_env, captured_self)));
            return RESULT_OK(self);
        }
    }
    if ((SELF_RANGE->rend == KORB_NIL || (KORB_BIGNUM_P(SELF_RANGE->rbegin) && KORB_FLOAT_P(SELF_RANGE->rend) && korb_float_val(SELF_RANGE->rend) == INFINITY)) && !FIXNUM_P(SELF_RANGE->rbegin)) {
        if (UNLIKELY(SELF_RANGE->rbegin == KORB_NIL)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from NilClass"));   /* nil..nil */
        /* endless String/etc. range with a block: drive by #succ, re-reading the
         * current value from a rooted slot each round (succ allocates). */
        slots[0] = SELF_RANGE->rbegin;
        if (UNLIKELY(KORB_FLOAT_P(slots[0]))) {                     /* error path only: Float has no #succ */
            char nm[192];
            return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from %s", korb_range_iter_name(c, slots[0], nm, sizeof nm)));
        }
        for (;;) {
            slots[1] = slots[0];
            RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[1], 1, captured_self));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[1] = slots[0];                       /* receiver for #succ */
            RESULT sr = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "succ", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            slots[0] = sr.value;
        }
    }
    /* endless (1..) or +∞-end (1..Float::INFINITY) integer range: iterate from
     * begin upward indefinitely — the block is expected to break. */
    if (FIXNUM_P(SELF_RANGE->rbegin) &&
        (SELF_RANGE->rend == KORB_NIL ||
         (KORB_FLOAT_P(SELF_RANGE->rend) && isinf(korb_float_val(SELF_RANGE->rend)) && korb_float_val(SELF_RANGE->rend) > 0))) {
        struct korb_yseq ys;
        CHECK((KORB_PUBLISH(c, slots), korb_yseq_init(c, &ys, block, def_env, captured_self)));
        korb_sword_t i = FIX2LONG(SELF_RANGE->rbegin);              /* i is a plain C int → GC-safe */
        for (;;) {
            korb_value iv = LONG2FIX(i);
            RESULT r = korb_yseq_call(c, &ys, &iv, 1);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;        /* break/return/raise exits here */
            if (UNLIKELY(i == FIXNUM_MAX)) break;
            i++;
        }
        slots[0] = LONG2FIX(i);                                     /* past a Fixnum: on Integers (Bignum) */
        for (;;) {
            slots[1] = LONG2FIX(1);
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_plus_slow(c, slots[0], slots[1], 0)));
            RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        }
    }
    if (KORB_STRING_P(SELF_RANGE->rbegin) && KORB_STRING_P(SELF_RANGE->rend)) {   /* rb_str_upto_each, as String#upto */
        slots[0] = SELF_RANGE->rbegin; slots[1] = SELF_RANGE->rend; slots[2] = SELF_RANGE->exclude_end ? KORB_TRUE : KORB_FALSE;
        CHECK((KORB_PUBLISH(c, slots + 3), korb_m_str_upto(c, slots[0], KORB_SLICE_MAKE(slots + 1, 2), block, def_env, captured_self)));
        return RESULT_OK(self);
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds(SELF_RANGE, &lo, &hi) && KORB_OBJECT_P(SELF_RANGE->rbegin) &&
        korb_responds_to(c, SELF_RANGE->rbegin, korb_intern_lit(c->vm, "succ", 4)))
        return (KORB_PUBLISH(c, slots), korb_range_succ_iter(c, self, block, def_env, captured_self));
    if ((FIXNUM_P(SELF_RANGE->rbegin) || KORB_BIGNUM_P(SELF_RANGE->rbegin)) &&
        (FIXNUM_P(SELF_RANGE->rend) || KORB_BIGNUM_P(SELF_RANGE->rend)) && !korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {
        /* a Bignum bound ((1...2**224).find): count up without materializing the range */
        slots[0] = SELF_RANGE->rbegin;
        for (;;) {
            const int cmp = korb_int_cmp(slots[0], SELF_RANGE->rend);
            if (cmp > 0 || (cmp == 0 && SELF_RANGE->exclude_end)) break;
            slots[1] = slots[0];
            const RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[1], 1, captured_self));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_plus_slow(c, slots[0], LONG2FIX(1), 0)));
        }
        return RESULT_OK(self);
    }
    if (!korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {   /* non-integer (e.g. String) range → via to_a */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, a)));
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_m_ary_each(c, slots[0], a, block, def_env, captured_self));
        return (r.state == KORB_NORMAL) ? RESULT_OK(self) : r;
    }
    struct korb_yseq ys;
    CHECK((KORB_PUBLISH(c, slots), korb_yseq_init(c, &ys, block, def_env, captured_self)));
    for (korb_sword_t i = lo; i < hi; i++) {           /* bounds are plain ints — GC-safe */
        korb_value iv = LONG2FIX(i);
        RESULT r = korb_yseq_call(c, &ys, &iv, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(self);
}
static RESULT korb_m_range_to_a(CTX *c, korb_value self, korb_slice a);   /* fwd (defined below) */

/* CRuby counts in C only while Range#each is rb_cRange's own (range_last); else Enumerable#to_a over the new each. */
bool korb_range_each_booted(struct korb_vm *const vm) {
    if (LIKELY(vm->reach_serial == vm->method_serial)) return vm->reach_ok;
    const uint32_t mid = korb_intern_lit(vm, "each", 4);
    korb_value d = KORB_NIL;
    const struct korb_method *const m = korb_class_find_method(korb_builtin_class_obj(vm, KORB_C_RANGE), mid, &d);
    korb_mid_looked(vm, mid);
    vm->reach_serial = vm->method_serial;
    vm->reach_ok = !vm->boot_done || (m != NULL && m->kind == KORB_METHOD_CFUNC && m->rbfn == korb_m_range_each);
    return vm->reach_ok;
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_range_each_to_a(CTX *c, korb_value self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = self;
    return korb_send_sp(c, slots + 1, korb_intern_lit(c->vm, "__each_to_a", 11), 0, 0);   /* prelude/enumerable.rb */
}

static RESULT korb_range_to_a_x(CTX *c, korb_value self, const bool via_each);
static RESULT korb_m_range_to_a(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    return korb_range_to_a_x(c, self, true);
}
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots + 1, 2), NU;cursor-io */

/* via_each: an overridden #each is walked (Range#to_a); step's String stride reads the range itself (CRuby's range_step) */
static RESULT korb_range_to_a_x(CTX *c, korb_value self, const bool via_each) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (SELF_RANGE->rend == KORB_NIL)   /* endless range (also nil..nil) → can't materialize */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot convert endless range to an array"));
    if (UNLIKELY(via_each && (!korb_range_each_booted(c->vm) || (!KORB_PLAIN_BUILTIN(self) && !korb_range_each_own_p(c, self))))) return (KORB_PUBLISH(c, slots), korb_range_each_to_a(c, self));
    if (KORB_OBJECT_P(SELF_RANGE->rbegin) || KORB_OBJECT_P(SELF_RANGE->rend)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_strish(c, self)));
        if (slots[0] != KORB_NIL) return (KORB_PUBLISH(c, slots + 1), korb_m_range_to_a(c, slots[0], KORB_SLICE_MAKE(NULL, 0)));
    }
    korb_sword_t lo, hi;
    if (korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(hi > lo ? hi - lo : 0)))));
        for (korb_sword_t i = lo; i < hi; i++) CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), LONG2FIX(i))));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    if (UNLIKELY(KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_FLOAT_P(SELF_RANGE->rend) && korb_float_val(SELF_RANGE->rend) == -INFINITY))
        return (KORB_PUBLISH(c, slots), korb_ary_new(c, 0));
    if (UNLIKELY(KORB_BIGNUM_P(SELF_RANGE->rbegin) && KORB_FLOAT_P(SELF_RANGE->rend) && isfinite(korb_float_val(SELF_RANGE->rend)))) {
        const double ed = korb_float_val(SELF_RANGE->rend);   /* the equivalent Integer range (end floored) */
        const bool ex = SELF_RANGE->exclude_end && floor(ed) == ed;
        slots[0] = SELF_RANGE->rbegin;
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_flt_toint(c, floor(ed), 0)));
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_range_new(c, slots[0], slots[1], ex)));
        return (KORB_PUBLISH(c, slots + 2), korb_m_range_to_a(c, slots[1], KORB_SLICE_MAKE(NULL, 0)));
    }
    if (KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_INTEGER_P(SELF_RANGE->rend)) {   /* a Bignum end: widen as it goes */
        slots[0] = SELF_RANGE->rbegin;
        return (KORB_PUBLISH(c, slots + 1), korb_int_iter_wide_x(c, slots[0], SELF_RANGE->rend, NULL, NULL, NULL,
                                    true, "to_a", SELF_RANGE->exclude_end, true));
    }
    if (KORB_STRING_P(SELF_RANGE->rbegin) && KORB_STRING_P(SELF_RANGE->rend)) {   /* String range via succ */
        if (VAL2STR(SELF_RANGE->rbegin)->len == 1 && VAL2STR(SELF_RANGE->rend)->len == 1) {   /* single byte → codepoint iterate (CRuby: "A".."z" spans 58, incl. punctuation) */
            const uint8_t b0 = (uint8_t)korb_str_ptr(VAL2STR(SELF_RANGE->rbegin))[0];
            const uint8_t e0 = (uint8_t)korb_str_ptr(VAL2STR(SELF_RANGE->rend))[0];
            const uint32_t end_ch = SELF_RANGE->exclude_end ? e0 : (uint32_t)e0 + 1;
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_ary_new(c, b0 < end_ch ? end_ch - b0 : 0)));
            korb_ref out = KORB_REF_AT(&slots[0]);
            for (uint32_t ch = b0; ch < end_ch; ch++) {
                const char cc = (char)ch;
                slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_str_new(c, &cc, 1)));
                KORB_STR_ENC_SET(slots[1], KORB_STR_ENC(SELF_RANGE->rbegin));   /* the bound's encoding ("a".b.."c".b is BINARY) */
                CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(out), slots[1])));
            }
            return RESULT_OK(KORB_REF_GET(out));
        }
        /* CRuby's rb_str_upto_each ("9".."10" counts as numbers): String#upto's enumerator, collected */
        slots[0] = SELF_RANGE->rbegin; slots[1] = SELF_RANGE->rend; slots[2] = SELF_RANGE->exclude_end ? KORB_TRUE : KORB_FALSE;
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 3), korb_m_str_upto(c, slots[0], KORB_SLICE_MAKE(slots + 1, 2), NULL, NULL, NULL)));
        return korb_send_sp(c, slots + 1, korb_intern_lit(c->vm, "to_a", 4), 0, 0);
    }
    if (SYMBOL_P(SELF_RANGE->rbegin) && SYMBOL_P(SELF_RANGE->rend)) {   /* Symbol range → succ over the names, collect Symbols */
        const char *const bn = korb_sym_name(c->vm, SYM2ID(SELF_RANGE->rbegin));
        const char *const en = korb_sym_name(c->vm, SYM2ID(SELF_RANGE->rend));
        const bool excl = SELF_RANGE->exclude_end != 0;
        if (strlen(bn) == 1 && strlen(en) == 1) {          /* single byte → codepoint iterate (:A..:z = 58) */
            const uint8_t b0 = (uint8_t)bn[0], e0 = (uint8_t)en[0];
            const uint32_t end_ch = excl ? e0 : (uint32_t)e0 + 1;
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_ary_new(c, b0 < end_ch ? end_ch - b0 : 0)));
            korb_ref out = KORB_REF_AT(&slots[0]);
            for (uint32_t ch = b0; ch < end_ch; ch++) {
                const char cc = (char)ch;
                CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(out), ID2SYM(korb_intern(c->vm, &cc, 1)))));
            }
            return RESULT_OK(KORB_REF_GET(out));
        }
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_str_new(c, bn, (uint32_t)strlen(bn))));   /* cur (String) */
        slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_str_new(c, en, (uint32_t)strlen(en))));   /* end (String) */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 3), korb_ary_new(c, 8)));
        korb_ref out = KORB_REF_AT(&slots[0]);
        for (int guard = 0; guard < 100000000; guard++) {
            const uint32_t curlen = VAL2STR(slots[1])->len, endlen = VAL2STR(slots[2])->len;
            if (curlen > endlen) break;
            const int cmp = korb_cmp_values(slots[1], slots[2]);
            if (cmp > 0) break;
            if (excl && cmp == 0) break;
            const KorbString *const cs = VAL2STR(slots[1]);
            CHECK((KORB_PUBLISH(c, slots + 3), korb_ary_push_val(c, KORB_REF_GET(out), ID2SYM(korb_intern(c->vm, korb_str_ptr(cs), cs->len)))));
            if (cmp == 0) break;
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 3), korb_m_str_succ(c, slots[1], KORB_SLICE_MAKE(NULL, 0))));
        }
        return RESULT_OK(KORB_REF_GET(out));
    }
    /* a custom object with #succ (and #<=> for the bound test) */
    if (KORB_OBJECT_P(SELF_RANGE->rbegin) && korb_responds_to(c, SELF_RANGE->rbegin, korb_intern_lit(c->vm, "succ", 4)))
        return (KORB_PUBLISH(c, slots), korb_range_succ_iter(c, self, NULL, NULL, NULL));
    { char nm[192];
      return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't iterate from %s",
                        korb_range_iter_name(c, SELF_RANGE->rbegin, nm, sizeof nm))); }
}
/* COKORUBY-LEGACY(m3): cursor-io */


static RESULT korb_m_range_map(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    if (block == NULL) {                              /* → Enumerator over the range's elements */
        if (SELF_RANGE->rend == KORB_NIL || korb_range_endless_p(SELF_RANGE)) {   /* endless / too long: a lazy-sized Enumerator, not to_a */
            slots[0] = self;
            slots[1] = ID2SYM(korb_intern_lit(c->vm, "map", 3));
            return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
        }
        if (UNLIKELY(KORB_FLOAT_P(SELF_RANGE->rbegin))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "map", a, NULL, NULL, NULL));   /* an Enumerator that raises only when iterated */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, a)));
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_enum_desc(c, self, "map")));
        return korb_enum_map_like((KORB_PUBLISH(c, slots + 2), korb_enum_new(c, slots[0], slots[1])));
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {   /* non-integer range → map over to_a */
        if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "map", a, block, def_env, captured_self));   /* the block's break ends it */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, a)));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_map(c, slots[0], a, block, def_env, captured_self));
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(hi > lo ? hi - lo : 0)))));
    struct korb_yseq ys;
    CHECK((KORB_PUBLISH(c, slots + 1), korb_yseq_init(c, &ys, block, def_env, captured_self)));
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = korb_yseq_call(c, &ys, &iv, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), r.value)));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT korb_m_ary_tally(CTX *c, korb_value self, korb_slice a);
static RESULT korb_m_range_tally(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[2];
    if (KORB_SLICE_LEN(a) >= 1) {                    /* tally(hash) or String range → via to_a */
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_tally(c, sv[0], a);
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_tally(c, sv[0], a);
    }
    sv[0] = UNWRAP(korb_hash_new(c, (uint32_t)(hi > lo ? hi - lo : 0)));
    korb_value h = sv[0];
    for (korb_sword_t i = lo; i < hi; i++) {              /* int range elements are unique → count 1 each */
        sv[1] = LONG2FIX(i);
        CHECK(korb_hash_set(c, h, sv[1], LONG2FIX(1)));
    }
    return RESULT_OK(h);
}
static RESULT korb_m_range_each_with_object(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value sv[3];
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments");
    korb_kwargs_unmark(KORB_SLICE_GET(a, 0));             /* positional: yielded with every element */
    if (UNLIKELY(block == NULL)) {                        /* no block → self.to_enum(:each_with_object, memo) */
        sv[0] = self;
        sv[1] = ID2SYM(korb_intern_lit(c->vm, "each_with_object", 16));
        sv[2] = KORB_SLICE_GET(a, 0);
        return korb_send_impl(c, sv[0], korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 2, &sv[1], NULL, NULL, NULL);
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_each_with_object(c, sv[0], a, block, def_env, cself);
    }
    sv[0] = KORB_SLICE_GET(a, 0);                 /* memo (rooted) */
    for (korb_sword_t i = lo; i < hi; i++) {
        RESULT r = korb_block_yield2(c, block, def_env, LONG2FIX(i), sv[0], cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(sv[0]);
}
/* Range#=== (range_eqq): r_cover_p on the value itself, so a Range argument is one value, not a sub-range */
static RESULT korb_m_range_eqq(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[3];
    if (LIKELY(!KORB_RANGE_P(KORB_SLICE_GET(a, 0)))) return korb_m_range_cover(c, self, a);
    sv[0] = SELF_RANGE->rbegin; sv[1] = SELF_RANGE->rend; sv[2] = KORB_SLICE_GET(a, 0);
    bool cov;
    CHECK(korb_range_cover_value(c, &sv[0], &sv[1], SELF_RANGE->exclude_end, &sv[2], &cov));
    return RESULT_OK(cov ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_range_overlap(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[4];
    korb_value o = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_RANGE_P(o))) return korb_raise(c, KORB_E_TYPE, 0, "wrong argument type %s (expected Range)", korb_type_name(o));
    korb_sword_t lo1, hi1, lo2, hi2;
    if (!korb_range_int_bounds(SELF_RANGE, &lo1, &hi1) || !korb_range_int_bounds(VAL2RANGE(o), &lo2, &hi2)) {
        /* non-integer: compare the endpoints by #<=> (a Time range; korb_cmp_values knows only C's types).  A nil
         * begin is -inf and a nil end +inf: begin-vs-end with either side infinite is always "<", and a range with
         * an infinite endpoint is never empty.  [0] beg1 [1] end1 [2] beg2 [3] end2, rooted across the sends. */
        const bool x1 = SELF_RANGE->exclude_end, x2 = VAL2RANGE(o)->exclude_end;
        sv[0] = SELF_RANGE->rbegin; sv[1] = SELF_RANGE->rend; sv[2] = VAL2RANGE(o)->rbegin; sv[3] = VAL2RANGE(o)->rend;
        int c1 = -1, c2 = -1, e1 = -1, e2 = -1, cb = 0, ce = 0;
        /* COKORUBY-TODO(m3): macro: left */
#define KORB_OVC(dst, i, j) do { if (sv[i] != KORB_NIL && sv[j] != KORB_NIL) CHECK(korb_range_cmp(c, sv[i], sv[j], &(dst))); } while (0)
        KORB_OVC(c1, 0, 3); KORB_OVC(c2, 2, 1);
        if (c1 == 2 || c2 == 2) return RESULT_OK(KORB_FALSE);   /* incomparable */
        /* range_overlap also needs the two begins and the two ends comparable: (1..).overlap?("a"..) is false */
        KORB_OVC(cb, 0, 2); if (cb == 2) return RESULT_OK(KORB_FALSE);
        KORB_OVC(ce, 1, 3); if (ce == 2) return RESULT_OK(KORB_FALSE);
        KORB_OVC(e1, 0, 1); KORB_OVC(e2, 2, 3);
        #undef KORB_OVC
        if (e1 == 2 || e2 == 2) return RESULT_OK(KORB_FALSE);
        bool a_ok = x2 ? (c1 < 0) : (c1 <= 0);
        bool b_ok = x1 ? (c2 < 0) : (c2 <= 0);
        bool ne1  = x1 ? (e1 < 0) : (e1 <= 0);
        bool ne2  = x2 ? (e2 < 0) : (e2 <= 0);
        return RESULT_OK((a_ok && b_ok && ne1 && ne2) ? KORB_TRUE : KORB_FALSE);
    }
    bool ov = lo1 < hi2 && lo2 < hi1 && hi1 > lo1 && hi2 > lo2;   /* half-open [lo,hi) overlap, non-empty */
    return RESULT_OK(ov ? KORB_TRUE : KORB_FALSE);
}
/* min_by(want=-1)/max_by(want=1): element whose block key is the extreme. */
static RESULT korb_m_ary_min_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_max_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): left:_max_by)(c, slots + 1, SVPH[0 */

static RESULT korb_range_by(CTX *c, korb_value self, NODE *block, korb_value *def_env, korb_value *cself, int want) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(block == NULL)) { slots[0] = self; slots[1] = want < 0 ? ID2SYM(korb_intern_lit(c->vm, "min_by", 6)) : ID2SYM(korb_intern_lit(c->vm, "max_by", 6)); return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {     /* non-integer range → via to_a */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        c->slots_top = slots + 1; return (want < 0 ? korb_m_ary_min_by : korb_m_ary_max_by)(c, slots[0], KORB_SLICE_MAKE(NULL, 0), block, def_env, cself);
    }
    if (hi <= lo) return RESULT_OK(KORB_NIL);
    bool have = false;
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &iv, 1, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (!have) { slots[0] = LONG2FIX(i); slots[1] = r.value; have = true; continue; }
        int cmp = korb_cmp_full(c, r.value, slots[1]);
        if (cmp == want) { slots[0] = LONG2FIX(i); slots[1] = r.value; }
    }
    return RESULT_OK(slots[0]);
}
/* COKORUBY-LEGACY(m3): left:_min_by)(c, slots + 1, SVPH[0 */

/* min_by(n) / max_by(n): the elements as an Array, then Array's n-extreme (the Enumerable form) */
static RESULT korb_range_by_n(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, const bool want_max) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
    c->slots_top = slots + 1; return (want_max ? korb_m_ary_max_by : korb_m_ary_min_by)(c, slots[0], a, block, def_env, cself);
}
static RESULT korb_m_range_min_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL && block != NULL)) return korb_range_by_n(c, self, a, block, def_env, cself, false);
    return korb_range_by(c, self, block, def_env, cself, -1);
}
static RESULT korb_m_range_max_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL && block != NULL)) return korb_range_by_n(c, self, a, block, def_env, cself, true);
    return korb_range_by(c, self, block, def_env, cself, 1);
}
static RESULT korb_m_ary_sort_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_sort_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(block == NULL)) { slots[0] = self; slots[1] = ID2SYM(korb_intern_lit(c->vm, "sort_by", 7)); return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "sort_by", a, block, def_env, cself));
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, a)));      /* materialize, then Array#sort_by */
    return (KORB_PUBLISH(c, slots + 1), korb_m_ary_sort_by(c, slots[0], a, block, def_env, cself));
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_reverse_each(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    if (UNLIKELY(block == NULL)) {
        /* Reverse iteration starts at the end, so the size rule is its own: an
         * Integer end counts down (Infinity when beginless), any other numeric
         * or nil end can't be iterated, and a #succ-able end has unknown size. */
        const KorbRange *const rr = SELF_RANGE;
        korb_value sz = KORB_NIL; bool inf = false, bigint = false;
        korb_sword_t lo, hi;
        if (korb_range_int_bounds(rr, &lo, &hi)) sz = LONG2FIX(hi > lo ? hi - lo : 0);
        else if (rr->rbegin == KORB_NIL && KORB_INTEGER_P(rr->rend)) inf = true;
        else if (KORB_INTEGER_P(rr->rbegin) && KORB_INTEGER_P(rr->rend)) bigint = true;   /* a Bignum bound: sized below, by Integer arithmetic */
        else if (rr->rend == KORB_NIL || korb_range_num_p(c, rr->rend) || rr->rbegin == KORB_NIL) {
            char nm[192], msg[224];
            snprintf(msg, sizeof msg, "can't iterate from %s", korb_range_iter_name(c, SELF_RANGE->rend, nm, sizeof nm));
            slots[0] = self;
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_str_new(c, msg, (uint32_t)strlen(msg))));
            return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__reverse_each_bad_enum", 23), 0, 1);
        }
        slots[0] = self;
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "reverse_each", 12));
        RESULT er = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "to_enum", 7), 0, 1, NULL, NULL, NULL);
        if (UNLIKELY(er.state != KORB_NORMAL) || !KORB_ENUM_P(er.value)) return er;
        slots[0] = er.value;
        if (bigint) {   /* size = end - begin (+ 1 unless exclusive), at least 0; the enumerator is rooted in slots[0] */
            slots[4] = SELF_RANGE->rend;
            if (!SELF_RANGE->exclude_end) { KORB_BIGOP_L(slots[4], slots[4], "+", LONG2FIX(1)); }
            KORB_BIGOP_L(slots[4], slots[4], "-", SELF_RANGE->rbegin);
            KORB_BIGOP_L(slots[5], slots[4], "<=>", LONG2FIX(0));
            sz = slots[5] == LONG2FIX(-1) ? LONG2FIX(0) : slots[4];
        }
        KorbEnumerator *const e = VAL2ENUM(slots[0]);
        if (inf) e->size_inf = 1;
        else if (sz != KORB_NIL) { ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->size, sz); e->size_unknown = 0; }
        return RESULT_OK(slots[0]);
    }
    if (UNLIKELY(SELF_RANGE->rend == KORB_NIL))           /* endless range → can't reverse-iterate from infinity */
        return (KORB_PUBLISH(c, slots), korb_range_cant_iterate(c, SELF_RANGE->rend));
    if (UNLIKELY(SELF_RANGE->rbegin == KORB_NIL && KORB_INTEGER_P(SELF_RANGE->rend))) {
        /* beginless: count down from the end forever (the block is expected to break; CRuby iterates the
         * same way), on Integers so a Bignum end or a run past Fixnum's bottom stays exact */
        slots[0] = SELF_RANGE->rend; slots[1] = LONG2FIX(1);
        if (SELF_RANGE->exclude_end) slots[0] = UNWRAP(korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "-", 1), 0, 1));
        for (;;) {
            if (FIXNUM_P(slots[0]) && FIX2LONG(slots[0]) > FIXNUM_MIN) {   /* the Fixnum stretch without allocation */
                for (korb_sword_t i = FIX2LONG(slots[0]); i > FIXNUM_MIN; i--) {
                    korb_value iv = LONG2FIX(i);
                    RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &iv, 1, cself));
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                }
                slots[0] = LONG2FIX(FIXNUM_MIN);
            }
            RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            slots[1] = LONG2FIX(1);
            slots[0] = UNWRAP(korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "-", 1), 0, 1));
        }
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds(SELF_RANGE, &lo, &hi) && KORB_INTEGER_P(SELF_RANGE->rbegin) && KORB_INTEGER_P(SELF_RANGE->rend)) {
        /* a Bignum bound: count down from the end on Integers, stopping at the begin (not the whole range as an Array) */
        slots[0] = SELF_RANGE->rend; slots[2] = SELF_RANGE->rbegin;
        if (SELF_RANGE->exclude_end) { KORB_BIGOP_L(slots[0], slots[0], "-", LONG2FIX(1)); }
        for (;;) {
            KORB_BIGOP_L(slots[3], slots[0], "<=>", slots[2]);
            if (slots[3] == LONG2FIX(-1)) break;
            RESULT r = (KORB_PUBLISH(c, slots + 4), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            KORB_BIGOP_L(slots[0], slots[0], "-", LONG2FIX(1));
        }
        return RESULT_OK(self);
    }
    if (!korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {   /* non-int (e.g. String) range → via to_a */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_m_ary_reverse_each(c, slots[0], a, block, def_env, cself));
        return (r.state == KORB_NORMAL) ? RESULT_OK(self) : r;
    }
    for (korb_sword_t i = hi - 1; i >= lo; i--) {
        korb_value iv = LONG2FIX(i);
        RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(self);
}
/* Range#each_slice(n) — consecutive n-element slices over the integer range.
 * block → yield each slice (returns self); no block → Enumerator over the slices.
 * Slices are pre-built into a rooted array so yielding is GC-safe. */
/* An endless range cannot become an array: Enumerable's own version (the prelude's,
 * kept as __enum_<name>) walks it with #each and stops where the block does, as CRuby's. */
/* iterate through #each (the Enumerable version) rather than materialize: endless, or an Integer range with a
 * Bignum bound ((1...2**224).find stops early, its to_a never ends) */
static inline bool korb_range_endless_p(const KorbRange *r) {
    return (r->rend == KORB_NIL && r->rbegin != KORB_NIL) ||
           ((FIXNUM_P(r->rbegin) || KORB_BIGNUM_P(r->rbegin)) && (KORB_BIGNUM_P(r->rbegin) || KORB_BIGNUM_P(r->rend)) &&
            (FIXNUM_P(r->rend) || KORB_BIGNUM_P(r->rend))) ||
           (FIXNUM_P(r->rbegin) && KORB_FLOAT_P(r->rend) && korb_float_val(r->rend) == INFINITY) ||   /* (1..Float::INFINITY) */
           (FIXNUM_P(r->rbegin) && FIXNUM_P(r->rend) && FIX2LONG(r->rend) - FIX2LONG(r->rbegin) > (1 << 20));   /* (1..2**40): too long to build */
}
/* COKORUBY-LEGACY(m3): left: argc, i++) slots[1 + i] = KO | send_blk(c, slots + 1 + argc,;cursor-io */

static RESULT
korb_range_via_enum(CTX *c, korb_value self, const char *name, korb_slice a,
                    NODE *block, korb_value *def_env, korb_value *cself)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    char nm[64];
    const int n = snprintf(nm, sizeof nm, "__enum_%s", name);
    const uint32_t argc = KORB_SLICE_LEN(a);
    slots[0] = self;
    for (uint32_t i = 0; i < argc; i++) slots[1 + i] = KORB_SLICE_GET(a, i);
    return korb_send_blk(c, slots + 1 + argc, korb_intern(c->vm, nm, (size_t)n), 0, argc, block, def_env, cself, 0, KORB_UNDEF);
}
/* COKORUBY-LEGACY(m3): cursor-io */


static RESULT korb_m_range_each_slice(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE) || korb_range_each_over_p(c, self))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "each_slice", a, block, def_env, cself));
    korb_sword_t n;
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)"));
    CHECK((KORB_PUBLISH(c, slots), korb_num2long(c, KORB_SLICE_GET(a, 0), &n)));
    if (UNLIKELY(n <= 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "invalid slice size"));
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        if (UNLIKELY(block == NULL && KORB_FLOAT_P(SELF_RANGE->rbegin))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "each_slice", a, NULL, NULL, NULL));
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        if (block == NULL) return (KORB_PUBLISH(c, slots), korb_enum_live(c, self, "each_slice", a));   /* names the range (CRuby) */
        slots[1] = LONG2FIX(n);                                   /* #to_int is called once */
        return (KORB_PUBLISH(c, slots + 2), korb_m_ary_each_slice(c, slots[0], KORB_SLICE_MAKE(&slots[1], 1), block, def_env, cself));
    }
    if (block == NULL) return (KORB_PUBLISH(c, slots), korb_enum_live(c, self, "each_slice", a));   /* each { } answers the range (CRuby) */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, 0)));                 /* array of slices */
    korb_ref out = KORB_REF_AT(&slots[0]);
    for (korb_sword_t i = lo; i < hi; i += n) {
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_ary_new(c, (uint32_t)n)));
        korb_ref slice = KORB_REF_AT(&slots[1]);
        for (korb_sword_t j = 0; j < n && i + j < hi; j++)
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(slice), LONG2FIX(i + j))));
        CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(out), KORB_REF_GET(slice))));
    }
    for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(out))->len; i++) {
        korb_value sl = korb_ary_ptr(VAL2ARY(KORB_REF_GET(out)))[i];
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &sl, 1, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(self);
}
/* CRuby's double_as_int64 / int64_as_double_to_num: |d|'s bits, negated for a negative d (so -0.0 and 0.0 are one point) */
static int64_t korb_d2i(const double d) {
    const double a = fabs(d);
    int64_t i; memcpy(&i, &a, 8);
    return d < 0 ? -i : i;
}
static double korb_i2d(const int64_t i) {
    const int64_t m = i < 0 ? -i : i;
    double d; memcpy(&d, &m, 8);
    return i < 0 ? -d : d;
}
/* classify a bsearch block result: 0=exact hit, -1=go left (smaller), +1=go right
 * (bigger), with *cand set when this index is a find-minimum candidate. */
static int korb_bsearch_dir(korb_value v, bool *cand, bool *valid) {
    *cand = false; *valid = true;
    if (FIXNUM_P(v)) { korb_sword_t n = FIX2LONG(v); return n == 0 ? 0 : (n < 0 ? -1 : 1); }
    if (KORB_FLOAT_P(v)) { double d = korb_float_val(v); return isnan(d) ? 2 : d == 0 ? 0 : (d < 0 ? -1 : 1); }   /* 2: NaN (the caller raises) */
    if (KORB_BIGNUM_P(v)) { const int sg = korb_mp_sgn(VAL2BIG(v)->z); return sg < 0 ? -1 : 1; }   /* a Bignum is never 0 */
    if (KORB_RATIONAL_P(v)) {                          /* by the numerator's sign (a tiny Rational is not 0) */
        const korb_value num = VAL2RAT(v)->num;
        const int sg = FIXNUM_P(num) ? (FIX2LONG(num) > 0) - (FIX2LONG(num) < 0) : korb_mp_sgn(VAL2BIG(num)->z);
        return sg;
    }
    if (v == KORB_TRUE) { *cand = true; return -1; }   /* find-minimum: true → record + go left */
    if (v == KORB_FALSE || v == KORB_NIL) return 1;    /* go right */
    *valid = false; return 1;                          /* Object/String/etc. → invalid (caller raises) */
}
/* COKORUBY-LEGACY(m3): calls-core:korb_send_blk;left:send_blk(c, slots + 1, korb_i */

static RESULT korb_m_range_bsearch(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    const KorbRange *rg = SELF_RANGE;
    /* bsearch is only defined for Integer/Float ranges (nil bound = ±∞); any
     * other endpoint (String/Array/Rational/…) → TypeError, reported against the
     * begin's class (CRuby quirk), and before the no-block Enumerator is built. */
    {
        const korb_value bb = rg->rbegin, ee = rg->rend;
        const bool bok = bb == KORB_NIL || KORB_INTEGER_P(bb) || KORB_FLOAT_P(bb);
        const bool eok = ee == KORB_NIL || KORB_INTEGER_P(ee) || KORB_FLOAT_P(ee);
        if (UNLIKELY(!bok || !eok || (bb == KORB_NIL && ee == KORB_NIL))) {   /* nil..nil has no type to search */
            char nm[192]; korb_range_iter_name(c, bb, nm, sizeof nm);
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't do binary search for %s", nm));
        }
    }
    if (UNLIKELY(block == NULL)) {                        /* no block → to_enum(:bsearch): its #each searches */
        slots[0] = self;
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "bsearch", 7));
        return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "to_enum", 7), 0, 1);
    }
    const korb_value bv = rg->rbegin, ev = rg->rend;
    const bool excl = rg->exclude_end != 0;
    /* ---- Float range (begin or end is a Float; nil bound → ±Infinity) ---- */
    if (KORB_FLOAT_P(bv) || KORB_FLOAT_P(ev)) {
        double bd = (bv == KORB_NIL) ? -INFINITY : (KORB_FLOAT_P(bv) ? korb_float_val(bv) : (double)FIX2LONG(bv));
        double ed = (ev == KORB_NIL) ?  INFINITY : (KORB_FLOAT_P(ev) ? korb_float_val(ev) : (double)FIX2LONG(ev));
        /* CRuby's BSEARCH over double_as_int64, probe for probe: (low - 1, high] open on the left, the midpoint
         * taken by the signs, so the find-any mode hits the same zero */
        int64_t low = korb_d2i(bd), high = korb_d2i(ed);
        if (!excl) high++;
        low--;
        bool found = false; double ans = 0;
        while (low + 1 < high) {
            const int64_t mid = ((high < 0) == (low < 0)) ? low + ((high - low) / 2) : (low + high) / 2;
            korb_value fv = UNWRAP((KORB_PUBLISH(c, slots), korb_float_new(c, korb_i2d(mid))));
            RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &fv, 1, cself));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            bool cand, valid; int dir = korb_bsearch_dir(r.value, &cand, &valid); if (UNLIKELY(dir == 2)) return (KORB_PUBLISH(c, slots), korb_raise_cmperr(c, 0, r.value, LONG2FIX(0), false)); if (UNLIKELY(!valid)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "wrong argument type %s (must be numeric, true, false or nil)", korb_coerce_name(c, r.value)));
            if (dir == 0) return (KORB_PUBLISH(c, slots), korb_float_new(c, korb_i2d(mid)));
            if (dir < 0) { high = mid; if (cand) { found = true; ans = korb_i2d(mid); } }
            else low = mid;
        }
        return found ? (KORB_PUBLISH(c, slots), korb_float_new(c, ans)) : RESULT_OK(KORB_NIL);
    }
    /* ---- Integer range ---- */
    if (!FIXNUM_P(bv) || !FIXNUM_P(ev)) {   /* a Bignum or open bound (the probe can pass a Fixnum): Integer arithmetic in Ruby */
        slots[0] = self;
        return korb_send_blk(c, slots + 1, korb_intern_lit(c->vm, "__bsearch_int", 13), 0, 0, block, def_env, cself, 0, KORB_UNDEF);
    }
    korb_sword_t lo = FIX2LONG(bv) - 1, hi = excl ? FIX2LONG(ev) : FIX2LONG(ev) + 1;   /* CRuby's BSEARCH (above) */
    bool found = false; korb_sword_t ans = 0;
    while (lo + 1 < hi) {
        const korb_sword_t mid = ((hi < 0) == (lo < 0)) ? lo + ((hi - lo) / 2) : (lo + hi) / 2;
        korb_value iv = LONG2FIX(mid);
        RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        bool cand, valid; int dir = korb_bsearch_dir(r.value, &cand, &valid); if (UNLIKELY(dir == 2)) return (KORB_PUBLISH(c, slots), korb_raise_cmperr(c, 0, r.value, LONG2FIX(0), false)); if (UNLIKELY(!valid)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "wrong argument type %s (must be numeric, true, false or nil)", korb_coerce_name(c, r.value)));
        if (dir == 0) return RESULT_OK(LONG2FIX(mid));
        if (dir < 0) { hi = mid; if (cand) { found = true; ans = mid; } }
        else lo = mid;
    }
    return RESULT_OK(found ? LONG2FIX(ans) : KORB_NIL);
}
static RESULT korb_m_ary_minmax(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_minmax(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    /* Bounded range: decide via a single begin<=>end, no iteration.
     *   inclusive  → begin>end ? [nil,nil] : [begin, end]
     *   exclusive  → begin>=end ? [nil,nil] : (non-empty → min/max path: the max
     *                is the predecessor of end, needs Integer step / iteration)   */
    {
        const KorbRange *r = VAL2RANGE(self);
        if (r->rbegin != KORB_NIL && r->rend != KORB_NIL) {
            slots[0] = self;
            int cmp = 0;
            RESULT cr = (KORB_PUBLISH(c, slots + 1), korb_cmp_spaceship(c, VAL2RANGE(slots[0])->rbegin, VAL2RANGE(slots[0])->rend, &cmp));
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            const KorbRange *rr = VAL2RANGE(slots[0]);
            const bool empty = rr->exclude_end ? (cmp >= 0) : (cmp > 0);
            if (!rr->exclude_end || (empty && KORB_INTEGER_P(rr->rend))) {   /* inclusive fully resolved; exclusive only when empty (a non-Integer end is Range#max's TypeError) */
                slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_ary_new(c, 2)));
                korb_ref dst = KORB_REF_AT(&slots[1]);
                rr = VAL2RANGE(slots[0]);
                slots[2] = empty ? KORB_NIL : rr->rbegin; CHECK((KORB_PUBLISH(c, slots + 3), korb_ary_push_val(c, KORB_REF_GET(dst), slots[2])));
                slots[2] = empty ? KORB_NIL : VAL2RANGE(slots[0])->rend; CHECK((KORB_PUBLISH(c, slots + 3), korb_ary_push_val(c, KORB_REF_GET(dst), slots[2])));   /* re-read: the push may GC */
                return RESULT_OK(KORB_REF_GET(dst));
            }
            /* non-empty exclusive → fall through to the min/max path */
        }
    }
    /* [min, max] via #min/#max so endless/beginless raise RangeError (not iterate). */
    RESULT mx = (KORB_PUBLISH(c, slots + 1), korb_m_range_max(c, self, KORB_SLICE_MAKE(NULL, 0)));   /* max first: CRuby's rb_assoc_new(min, max) evaluates its arguments right to left */
    if (UNLIKELY(mx.state != KORB_NORMAL)) return mx;
    slots[1] = mx.value;
    RESULT mn = (KORB_PUBLISH(c, slots + 2), korb_m_range_min(c, self, KORB_SLICE_MAKE(NULL, 0)));
    if (UNLIKELY(mn.state != KORB_NORMAL)) return mn;
    slots[0] = mn.value;
    slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_ary_new(c, 2)));
    korb_ref dst = KORB_REF_AT(&slots[2]);
    CHECK((KORB_PUBLISH(c, slots + 3), korb_ary_push_val(c, KORB_REF_GET(dst), slots[0])));
    CHECK((KORB_PUBLISH(c, slots + 3), korb_ary_push_val(c, KORB_REF_GET(dst), slots[1])));
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Range#sort/min/max/minmax with a comparator block: materialize to_a (ascending)
 * then delegate to the block-aware Array method.  No block → the integer-range
 * fast paths.  A count arg on min/max (e.g. min(2)) also keeps the fast path. */
static RESULT korb_m_range_sort_cmp(CTX *c, korb_value self, korb_slice a,
                                    NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value sv[1];
    sv[0] = UNWRAP(korb_range_iter_to_a(c, self, a));
    if (block == NULL) return RESULT_OK(sv[0]);
    return korb_m_ary_sort(c, sv[0], KORB_SLICE_MAKE(NULL, 0), block, def_env, cself);
}
/* rb_call_super from Range#<name>: the next <name> in self's ancestry after Range's own.  The prelude's
 * Enumerable one is not what CRuby runs there (its C version compares via rb_cmpint and walks once), so
 * that target keeps the C path; only a user's method (or none: NoMethodError) gets the real super. */
static bool korb_range_super_core_p(CTX *c, korb_value self, const uint32_t mid, korb_value *const entry) {
    const struct korb_method *const me = korb_class_find_method(korb_builtin_class_obj(c->vm, KORB_C_RANGE), mid, NULL);
    *entry = (korb_value)((uintptr_t)me | KORB_FID_METHOD);
    const struct korb_method *const sm = korb_super_find(c, mid, *entry, self, NULL);
    return sm != NULL && sm->core;
}
/* COKORUBY-LEGACY(m3): left:i < n, i++) slots[i] = KORB_S | rb_super(c, slots + n, mid, 0 */

static RESULT korb_range_super(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env,
                               korb_value *cself, const uint32_t mid, const korb_value entry) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const uint32_t n = KORB_SLICE_LEN(a);
    for (uint32_t i = 0; i < n; i++) slots[i] = KORB_SLICE_GET(a, i);
    return korb_super(c, slots + n, mid, 0, n, entry, self, block, def_env, cself ? *cself : KORB_NIL, NULL, NULL);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_min_cmp(CTX *c, korb_value self, korb_slice a,
                                   NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (block == NULL) return (KORB_PUBLISH(c, slots), korb_m_range_min(c, self, a));
    if (UNLIKELY(SELF_RANGE->rbegin == KORB_NIL))     /* an open side can't be scanned with a comparator */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot get the minimum of beginless range"));
    if (UNLIKELY(SELF_RANGE->rend == KORB_NIL))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot get the minimum of endless range with custom comparison method"));
    korb_value entry;
    if (!korb_range_super_core_p(c, self, korb_intern_lit(c->vm, "min", 3), &entry))
        return (KORB_PUBLISH(c, slots), korb_range_super(c, self, a, block, def_env, cself, korb_intern_lit(c->vm, "min", 3), entry));
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a)); } while (0);
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "min", a, block, def_env, cself));   /* a huge range: the block stops it */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
    return (KORB_PUBLISH(c, slots + 1), korb_m_ary_min(c, slots[0], a, block, def_env, cself));   /* min(n) { } too */
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_max_cmp(CTX *c, korb_value self, korb_slice a,
                                   NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (block == NULL) return (KORB_PUBLISH(c, slots), korb_m_range_max(c, self, a));
    if (UNLIKELY(SELF_RANGE->rend == KORB_NIL))       /* an open side can't be scanned with a comparator */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot get the maximum of endless range"));
    if (UNLIKELY(SELF_RANGE->rbegin == KORB_NIL))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "cannot get the maximum of beginless range with custom comparison method"));
    korb_value entry;
    if (!korb_range_super_core_p(c, self, korb_intern_lit(c->vm, "max", 3), &entry))
        return (KORB_PUBLISH(c, slots), korb_range_super(c, self, a, block, def_env, cself, korb_intern_lit(c->vm, "max", 3), entry));
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a)); } while (0);
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "max", a, block, def_env, cself));   /* a huge range: the block stops it */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
    return (KORB_PUBLISH(c, slots + 1), korb_m_ary_max(c, slots[0], a, block, def_env, cself));   /* max(n) { } too */
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_minmax_cmp(CTX *c, korb_value self, korb_slice a,
                                      NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (block == NULL) return (KORB_PUBLISH(c, slots), korb_m_range_minmax(c, self, a));
    korb_value entry;
    if (!korb_range_super_core_p(c, self, korb_intern_lit(c->vm, "minmax", 6), &entry))
        return (KORB_PUBLISH(c, slots), korb_range_super(c, self, a, block, def_env, cself, korb_intern_lit(c->vm, "minmax", 6), entry));
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "minmax", a, block, def_env, cself));   /* a huge range: the block stops it */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
    return (KORB_PUBLISH(c, slots + 1), korb_m_ary_minmax(c, slots[0], KORB_SLICE_MAKE(NULL, 0), block, def_env, cself));
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_each_cons(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE) || korb_range_each_over_p(c, self))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "each_cons", a, block, def_env, cself));
    korb_slice ca = a;                                     /* what the Array side converts: n once, already a Fixnum */
    if (UNLIKELY(KORB_SLICE_LEN(a) == 1)) {                /* the size is checked before the iteration */
        korb_sword_t cn;
        CHECK((KORB_PUBLISH(c, slots), korb_num2long(c, KORB_SLICE_GET(a, 0), &cn)));
        if (UNLIKELY(cn <= 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "invalid size"));
        if (UNLIKELY(block == NULL && KORB_FLOAT_P(SELF_RANGE->rbegin))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "each_cons", a, NULL, NULL, NULL));
        if (!KORB_INTEGER_P(KORB_SLICE_GET(a, 0)) && FIXABLE(cn)) ca = (slots[1] = LONG2FIX(cn), KORB_SLICE_MAKE(&slots[1], 1));   /* #to_int is called once; an Integer n (2**62 is past a Fixnum) is passed as is */
    }
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
    RESULT r = (KORB_PUBLISH(c, slots + 2), korb_m_ary_each_cons(c, slots[0], ca, block, def_env, cself));
    if (r.state != KORB_NORMAL) return r;
    if (block != NULL) return RESULT_OK(self);   /* block form → self (the range) */
    return (KORB_PUBLISH(c, slots), korb_enum_live(c, self, "each_cons", a));   /* names the range (CRuby) */
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_uniq(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(block != NULL && korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "uniq", a, block, def_env, cself));
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
    return (KORB_PUBLISH(c, slots + 1), korb_m_ary_uniq_b(c, slots[0], a, block, def_env, cself));
}
static RESULT korb_m_range_minmax_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value sv[3];
    (void)a;
    if (UNLIKELY(block == NULL)) { sv[0] = self; sv[1] = ID2SYM(korb_intern_lit(c->vm, "minmax_by", 9)); return korb_send(c, sv[0], korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1, &sv[1]); }
    sv[0] = UNWRAP(korb_range_by(c, self, block, def_env, cself, -1));   /* min_by */
    sv[1] = UNWRAP(korb_range_by(c, self, block, def_env, cself, 1)); /* max_by */
    sv[2] = UNWRAP(korb_ary_new(c, 2));
    CHECK(korb_ary_push_val(c, sv[2], sv[0]));
    CHECK(korb_ary_push_val(c, sv[2], sv[1]));
    return RESULT_OK(sv[2]);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* no block → the prelude's sized enumerator for `meth` */
static RESULT korb_range_enum_nb(CTX *c, korb_value self, const char *meth) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = self;
    meth = korb_enum_called_name(c, slots[0], meth);   /* collect_concat */
    slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
    return korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1, NULL, NULL, NULL);
}
/* COKORUBY-LEGACY(m3): calls-core:korb_flat_map_to_ary;left:p_to_ary(c, slots + 2)),;cursor-io */

static RESULT korb_m_range_flat_map(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    if (UNLIKELY(block == NULL)) return (KORB_PUBLISH(c, slots), korb_range_enum_nb(c, self, "flat_map"));
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_flat_map(c, slots[0], a, block, def_env, captured_self));
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(hi > lo ? hi - lo : 0)))));
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &iv, 1, captured_self));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[1] = r.value;
        CHECK(korb_flat_map_to_ary(c, slots + 2));
        r.value = slots[1];
        if (KORB_ARRAY_P(r.value)) {                 /* one level of flattening */
            slots[1] = r.value;
            uint32_t sublen = VAL2ARY(slots[1])->len;
            for (uint32_t j = 0; j < sublen; j++)    /* re-read sub each push (GC may move it) */
                CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(dst), korb_ary_ptr(VAL2ARY(slots[1]))[j])));
        } else {
            CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), r.value)));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_drop(CTX *c, korb_value self, korb_slice a);
static RESULT korb_m_range_drop(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[2];
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        { korb_sword_t cn;                                /* n is checked before the iteration (Enumerable#drop) */
          CHECK(korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &cn));
          if (UNLIKELY(cn < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to drop negative size");
          if (!KORB_INTEGER_P(KORB_SLICE_GET(a, 0)) && FIXABLE(cn)) a = (sv[1] = LONG2FIX(cn), KORB_SLICE_MAKE(&sv[1], 1));   /* #to_int is called once; an Integer n (2**62 is past a Fixnum) is passed as is */
          }
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_drop(c, sv[0], a);
    }
    korb_sword_t n;
    CHECK(korb_range_count_arg(c, KORB_SLICE_GET(a, 0), &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, KORB_E_ARGUMENT, 0, "attempt to drop negative size");
    korb_value dst = UNWRAP(korb_ary_new(c, 4));
    for (korb_sword_t i = lo + n; i < hi; i++) CHECK(korb_ary_push_val(c, dst, LONG2FIX(i)));
    return RESULT_OK(dst);
}
static RESULT korb_m_range_drop_while(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value sv[2];
    (void)a;
    if (UNLIKELY(block == NULL)) { sv[0] = self; sv[1] = ID2SYM(korb_intern_lit(c->vm, "drop_while", 10)); return korb_send(c, sv[0], korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1, &sv[1]); }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_drop_while(c, sv[0], a, block, def_env, cself);
    }
    korb_value dst = UNWRAP(korb_ary_new(c, 4));
    bool dropping = true;
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        if (dropping) {
            RESULT r = korb_block_yield(c, block, def_env, &iv, 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) continue;
            dropping = false;
        }
        CHECK(korb_ary_push_val(c, dst, LONG2FIX(i)));
    }
    return RESULT_OK(dst);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_take_while(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "take_while", a, block, def_env, cself));
    (void)a;
    if (UNLIKELY(block == NULL)) { slots[0] = self; slots[1] = ID2SYM(korb_intern_lit(c->vm, "take_while", 10)); return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {   /* non-int (e.g. String) range → via to_a */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_take_while(c, slots[0], a, block, def_env, cself));
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, 4))));
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &iv, 1, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (!KORB_TRUTHY(r.value)) break;
        CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), LONG2FIX(i))));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_ary_grep(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_grep_v(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): left:_grep_v)(c, slots + 1, SVPH[0 */

static RESULT korb_range_grep(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool keep) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)"));
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        c->slots_top = slots + 1; return (keep ? korb_m_ary_grep : korb_m_ary_grep_v)(c, slots[0], a, block, def_env, cself);
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, 4))));
    for (korb_sword_t i = lo; i < hi; i++) {
        slots[0] = LONG2FIX(i);
        bool gm; CHECK((KORB_PUBLISH(c, slots + 1), korb_pat_eq(c, KORB_SLICE_GET(a, 0), slots[0], &gm)));
        if (gm == keep) {
            if (block != NULL) {
                RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), r.value)));
            } else CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), slots[0])));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_range_grep(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_range_grep(c, self, a, block, def_env, cself, true); }
static RESULT korb_m_range_grep_v(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_range_grep(c, self, a, block, def_env, cself, false); }
static RESULT korb_m_range_group_by(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value sv[4];
    (void)a;
    if (UNLIKELY(block == NULL)) { sv[0] = self; sv[1] = ID2SYM(korb_intern_lit(c->vm, "group_by", 8)); return korb_send(c, sv[0], korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1, &sv[1]); }
    korb_sword_t lo, hi;
    if (SELF_RANGE->rend == KORB_NIL && FIXNUM_P(SELF_RANGE->rbegin)) {   /* (1..): streams until the block breaks (CRuby) */
        lo = FIX2LONG(SELF_RANGE->rbegin); hi = FIXNUM_MAX;
    } else if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_group_by(c, sv[0], a, block, def_env, cself);
    }
    sv[0] = UNWRAP(korb_hash_new(c, 4));     korb_value h = sv[0];
    for (korb_sword_t i = lo; i < hi; i++) {
        sv[1] = LONG2FIX(i);                        /* element */
        RESULT r = korb_block_yield(c, block, def_env, &sv[1], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        sv[2] = r.value;                            /* key */
        int32_t idx = korb_hash_find(VAL2HASH(h), sv[2]);
        if (idx < 0) {
            sv[3] = UNWRAP(korb_ary_new(c, 4));
            CHECK(korb_ary_push_val(c, sv[3], sv[1]));
            CHECK(korb_hash_set(c, h, sv[2], sv[3]));
        } else {
            sv[3] = korb_hash_pairs(VAL2HASH(h))[2 * idx + 1];
            CHECK(korb_ary_push_val(c, sv[3], sv[1]));
        }
    }
    return RESULT_OK(h);
}
static RESULT korb_m_range_filter_map(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_value sv[2];
    (void)a;
    if (UNLIKELY(block == NULL)) { sv[0] = self; sv[1] = ID2SYM(korb_intern_lit(c->vm, "filter_map", 10)); return korb_send(c, sv[0], korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1, &sv[1]); }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_filter_map(c, sv[0], a, block, def_env, cself);
    }
    korb_value dst = UNWRAP(korb_ary_new(c, 4));
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = korb_block_yield(c, block, def_env, &iv, 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) CHECK(korb_ary_push_val(c, dst, r.value));
    }
    return RESULT_OK(dst);
}
static RESULT korb_m_ary_each_wi(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_each_wi(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    KORB_EACH_ARGS_COLD("each_with_index");
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "each_with_index", a, block, def_env, cself));
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        if (UNLIKELY(block == NULL && KORB_FLOAT_P(SELF_RANGE->rbegin))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "each_with_index", a, NULL, NULL, NULL));
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        if (block == NULL) return (KORB_PUBLISH(c, slots), korb_enum_live(c, self, "each_with_index", a));   /* names the range (CRuby) */
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_m_ary_each_wi(c, slots[0], a, block, def_env, cself));
        return (r.state == KORB_NORMAL) ? RESULT_OK(self) : r;
    }
    if (block == NULL) {                              /* → Enumerator of [elem, index] pairs */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(hi > lo ? hi - lo : 0))));
        korb_ref pairs = KORB_REF_AT(&slots[0]);
        for (korb_sword_t i = lo; i < hi; i++) {
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_ary_new(c, 2)));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, slots[1], LONG2FIX(i))));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, slots[1], LONG2FIX(i - lo))));
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(pairs), slots[1])));
        }
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_enum_desc(c, self, "each_with_index")));
        const RESULT er = (KORB_PUBLISH(c, slots + 2), korb_enum_new(c, KORB_REF_GET(pairs), slots[1]));
        return korb_enum_each_like(c, er, self);
    }
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value argv[2] = { LONG2FIX(i), LONG2FIX(i - lo) };
        RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, argv, 2, cself));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(self);
}
static korb_value korb_zip_elem(korb_value arg, uint32_t i);    /* array_int_ext.c */
/* Enumerable#zip's yield (enum_yield_array): a 1-value row yields the value itself, a lambda takes the row like a proc */
static RESULT korb_zip_en_yield(CTX *c, const korb_value row, NODE *const block, korb_value *const def_env, korb_value *const cself) {
    korb_value sv[2];
    const KorbArray *const ra = VAL2ARY(row);
    sv[0] = row;
    if (ra->len == 1) {
        sv[0] = korb_ary_ptr(ra)[0];
        return korb_block_yield(c, block, def_env, &sv[0], 1, cself);
    }
    if (UNLIKELY(def_env == KORB_BLK_FWD && KORB_PROC_P(*cself) && VAL2PROC(*cself)->is_lambda && VAL2PROC(*cself)->iseq != NULL)) {   /* a method / symbol proc takes the row whole */
        sv[1] = row;
        sv[0] = *cself;
        return korb_send(c, sv[0], korb_intern_lit(c->vm, "__zip_row", 9), 0, 1, &sv[1]);
    }
    return korb_block_yield(c, block, def_env, &sv[0], 1, cself);
}
static RESULT korb_m_ary_zip_core(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool en);
static RESULT korb_m_ary_zip(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_zip(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(korb_range_each_over_p(c, self))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "zip", a, block, def_env, cself));
    uint32_t k = KORB_SLICE_LEN(a);
    korb_sword_t lo, hi;
    bool plain = true;                                      /* the index walk reads Arrays and Integer ranges only */
    for (uint32_t j = 0; j < k && plain; j++) {
        const korb_value av = KORB_SLICE_GET(a, j);
        plain = (KORB_ARRAY_P(av) || (KORB_RANGE_P(av) && FIXNUM_P(VAL2RANGE(av)->rbegin))) && KORB_PLAIN_BUILTIN(av);   /* a subclass's #to_ary / #each is called by the generic path */
    }
    if (!plain || !korb_range_int_bounds_e(c, self, &lo, &hi)) {   /* else via to_a and Array#zip's coercions */
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_zip_core(c, slots[0], a, block, def_env, cself, true));
    }
    slots[0] = (block == NULL) ? UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, (uint32_t)(hi > lo ? hi - lo : 0)))) : KORB_NIL;
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (korb_sword_t i = lo; i < hi; i++) {
        uint32_t idx = (uint32_t)(i - lo);
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_ary_new(c, k + 1)));
        korb_ref row = KORB_REF_AT(&slots[1]);
        CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(row), LONG2FIX(i))));
        for (uint32_t j = 0; j < k; j++)
            CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(row), korb_zip_elem(KORB_SLICE_GET(a, j), idx))));   /* Array/Range arg */
        if (block != NULL) {
            RESULT r = (KORB_PUBLISH(c, slots + 2), korb_zip_en_yield(c, slots[1], block, def_env, cself));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        } else CHECK((KORB_PUBLISH(c, slots + 2), korb_ary_push_val(c, KORB_REF_GET(dst), slots[1])));
    }
    return RESULT_OK(block != NULL ? KORB_NIL : KORB_REF_GET(dst));
}
static RESULT korb_m_ary_one(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_one(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "one?", a, block, def_env, cself));
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a)));
    bool has_pat = KORB_SLICE_LEN(a) >= 1;
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_one(c, slots[0], a, block, def_env, cself));
    }
    if (UNLIKELY(has_pat && block != NULL)) CHECK((KORB_PUBLISH(c, slots), korb_warn_caller_r(c, a.p + KORB_FLINK_OFF, "given block not used")));   /* the pattern wins */
    uint32_t cnt = 0;
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        bool t;
        if (has_pat) {
            CHECK((KORB_PUBLISH(c, slots), korb_pat_eq(c, KORB_SLICE_GET(a, 0), iv, &t)));
        } else if (block != NULL) {
            RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, cself));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            t = KORB_TRUTHY(r.value);
        } else t = true;                              /* every Integer is truthy */
        if (t && ++cnt > 1) return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(cnt == 1 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_ary_find_index(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_range_find_index(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK_OPT1(c, KORB_SLICE_LEN(a)); } while (0);
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "find_index", a, block, def_env, cself));
    if (KORB_SLICE_LEN(a) == 0 && block == NULL) return (KORB_PUBLISH(c, slots), korb_range_enum_nb(c, self, "find_index"));
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        return (KORB_PUBLISH(c, slots + 1), korb_m_ary_find_index(c, slots[0], a, block, def_env, cself));
    }
    bool has_arg = KORB_SLICE_LEN(a) >= 1;
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        bool hit;
        if (has_arg) hit = korb_value_eq(iv, KORB_SLICE_GET(a, 0));
        else {
            RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, cself));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            hit = KORB_TRUTHY(r.value);
        }
        if (hit) return RESULT_OK(LONG2FIX(i - lo));
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_ary_reduce(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self);
static RESULT korb_m_range_reduce(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    korb_value sv[3];
    korb_sword_t lo, hi;
    if (UNLIKELY(KORB_SLICE_LEN(a) > 2)) return korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) != 0) korb_kwargs_unmark(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1));   /* positional: the seed may be yielded */
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 2 && block != NULL)) {   /* (init, sym) wins over the block */
        CHECK(korb_warn_caller_r(c, a.p + KORB_FLINK_OFF, "given block not used"));
        block = NULL;
    }
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {     /* non-integer range → reduce over to_a */
        sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
        return korb_m_ary_reduce(c, sv[0], a, block, def_env, captured_self);
    }
    if (block == NULL) {                                   /* symbol form */
        uint32_t na = KORB_SLICE_LEN(a), op_mid;
        if (UNLIKELY(na < 1 || !korb_reduce_op(c, KORB_SLICE_GET(a, na - 1), &op_mid))) {   /* arity / #to_str / TypeError: Array's */
            sv[0] = UNWRAP(korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0)));
            return korb_m_ary_reduce(c, sv[0], a, block, def_env, captured_self);
        }
        korb_sword_t i = lo;
        if (na >= 2) sv[0] = KORB_SLICE_GET(a, 0);
        else { if (lo >= hi) return RESULT_OK(KORB_NIL); sv[0] = LONG2FIX(lo); i = lo + 1; }
        for (; i < hi; i++) {
            sv[1] = sv[0]; sv[2] = LONG2FIX(i);
            RESULT r = korb_send_impl_vis(c, sv[1], op_mid, 0, 1, &sv[2], NULL, NULL, NULL, KORB_VIS_OUTSIDE);   /* public only (Bug #13592) */
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            sv[0] = r.value;
        }
        return RESULT_OK(sv[0]);
    }
    korb_sword_t i = lo;
    if (KORB_SLICE_LEN(a) >= 1) {
        sv[0] = KORB_SLICE_GET(a, 0);
    } else {
        if (lo >= hi) return RESULT_OK(KORB_NIL);
        sv[0] = LONG2FIX(lo); i = lo + 1;
    }
    for (; i < hi; i++) {
        RESULT r = korb_block_yield2(c, block, def_env, sv[0], LONG2FIX(i), captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        sv[0] = r.value;
    }
    return RESULT_OK(sv[0]);
}

/* select (keep==true) / reject (keep==false) over an integer range */
static RESULT korb_m_ary_select(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_reject(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
/* COKORUBY-LEGACY(m3): left:_reject)(c, slots + 1, SVPH[0 */

static RESULT korb_range_filter(CTX *c, korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self, bool keep) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(block == NULL)) { slots[0] = self; const char *const nm = korb_enum_called_name(c, slots[0], keep ? "select" : "reject"); slots[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm))); return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1); }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi)) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_iter_to_a(c, self, KORB_SLICE_MAKE(NULL, 0))));
        c->slots_top = slots + 1; return (keep ? korb_m_ary_select : korb_m_ary_reject)(c, slots[0], KORB_SLICE_MAKE(NULL, 0), block, def_env, captured_self);
    }
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP((KORB_PUBLISH(c, slots), korb_ary_new(c, 4))));
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &iv, 1, captured_self));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value) == keep) CHECK((KORB_PUBLISH(c, slots + 1), korb_ary_push_val(c, KORB_REF_GET(dst), LONG2FIX(i))));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_range_select(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_range_filter(c, self, block, def_env, captured_self, true); }
static RESULT korb_m_range_reject(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { (void)a; return korb_range_filter(c, self, block, def_env, captured_self, false); }
/* COKORUBY-LEGACY(m3): cursor-io */


static RESULT korb_m_range_find(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    if (UNLIKELY(block != NULL && korb_range_endless_p(SELF_RANGE))) return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "find", a, block, def_env, captured_self));   /* no block: the enumerator below, named find / detect */
    if (UNLIKELY(block == NULL)) {
        slots[0] = self;
        { const char *const nm = korb_enum_called_name(c, slots[0], "find"); slots[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm))); }
        if (KORB_SLICE_LEN(a) >= 1) { slots[2] = KORB_SLICE_GET(a, 0); return korb_send_sp(c, slots + 3, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 2); }
        return korb_send_sp(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi))
        return (KORB_PUBLISH(c, slots), korb_range_via_enum(c, self, "find", a, block, def_env, captured_self));
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, captured_self));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (KORB_TRUTHY(r.value)) return RESULT_OK(LONG2FIX(i));
    }
    return (KORB_PUBLISH(c, slots), korb_find_ifnone(c, a));   /* find(ifnone) — same contract as Array#find */
}

/* any? (0) / all? (1) / none? (2) over an integer range, with block */
static RESULT korb_m_ary_any(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_all(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_m_ary_none(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);
static RESULT korb_range_quant(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self, int mode) {
    if (UNLIKELY(korb_range_endless_p(SELF_RANGE))) return korb_range_via_enum(c, self, mode == 0 ? "any?" : mode == 1 ? "all?" : "none?", a, block, def_env, captured_self);
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(a));
    bool has_pat = KORB_SLICE_LEN(a) >= 1;
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds_e(c, self, &lo, &hi))       /* Enumerable's, over #each: it stops at the answer (0..Float::INFINITY) */
        return korb_range_via_enum(c, self, mode == 0 ? "any?" : mode == 1 ? "all?" : "none?", a, block, def_env, captured_self);
    if (UNLIKELY(has_pat && block != NULL)) CHECK(korb_warn_caller_r(c, a.p + KORB_FLINK_OFF, "given block not used"));   /* the pattern wins */
    for (korb_sword_t i = lo; i < hi; i++) {
        korb_value iv = LONG2FIX(i);
        bool t;
        if (has_pat) {
            CHECK(korb_pat_eq(c, KORB_SLICE_GET(a, 0), iv, &t));     /* pattern === element */
        } else if (block != NULL) {
            RESULT r = korb_block_yield(c, block, def_env, &iv, 1, captured_self);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            t = KORB_TRUTHY(r.value);
        } else {
            t = KORB_TRUTHY(iv);                                /* int elements are always truthy */
        }
        if (mode == 0 && t) return RESULT_OK(KORB_TRUE);
        if (mode == 1 && !t) return RESULT_OK(KORB_FALSE);
        if (mode == 2 && t) return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(mode == 0 ? KORB_FALSE : KORB_TRUE);
}
static RESULT korb_m_range_any(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)  { return korb_range_quant(c, self, a, block, def_env, captured_self, 0); }
static RESULT korb_m_range_all(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)  { return korb_range_quant(c, self, a, block, def_env, captured_self, 1); }
static RESULT korb_m_range_none(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) { return korb_range_quant(c, self, a, block, def_env, captured_self, 2); }
/* COKORUBY-LEGACY(m3): left:orb_send(c, slots + 2 + na, k;cursor-io */


static RESULT korb_range_step_impl(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self, uint8_t is_pct) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    uint8_t na = KORB_SLICE_LEN(a) >= 1 ? 1 : 0;
    korb_value sv = na ? KORB_SLICE_GET(a, 0) : LONG2FIX(1);
    bool coerced = false;   /* a #coerce-only step: block-less it is a plain Enumerator, not an ArithmeticSequence */
    if (na && !FIXNUM_P(sv) && !KORB_FLOAT_P(sv) && !KORB_BIGNUM_P(sv) && !KORB_RATIONAL_P(sv) && !KORB_COMPLEX_P(sv)) {   /* a non-numeric step */
        /* CRuby accepts a step that only knows #coerce (not #to_int): the pair's 2nd
         * element is the step in the range's own numeric domain. */
        const uint32_t co = korb_intern_lit(c->vm, "coerce", 6);
        if (block != NULL && KORB_OBJECT_P(sv) && (KORB_PUBLISH(c, slots), korb_responds_to_coerce_p(c, &sv, co))) {   /* block-less: the Enumerator keeps the step object itself */
            coerced = true;
            slots[0] = sv;
            slots[1] = SELF_RANGE->rbegin != KORB_NIL ? SELF_RANGE->rbegin : LONG2FIX(1);
            RESULT cr = korb_send_impl_sp(c, slots + 2, co, 0, 1, NULL, NULL, NULL);
            sv = slots[0];   /* #coerce ran Ruby: reload the moved step */
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (KORB_ARRAY_P(cr.value) && VAL2ARY(cr.value)->len == 2)
                sv = korb_ary_ptr(VAL2ARY(cr.value))[1];
        }
    }
    /* An ArithmeticSequence describes a *numeric* progression; a String (or any
     * other Comparable) range steps through #succ / #+ and is a plain Enumerator.
     * CRuby (range_step) decides from begin/end/step all three. */
    const bool b_num = korb_range_num_p(c, SELF_RANGE->rbegin);
    const bool e_num = korb_range_num_p(c, SELF_RANGE->rend);
    const bool s_num = korb_range_num_p(c, sv);
    const bool beginless = SELF_RANGE->rbegin == KORB_NIL;
    if (!na && !b_num && !(beginless && e_num) &&
        !KORB_STRING_P(SELF_RANGE->rbegin) && !SYMBOL_P(SELF_RANGE->rbegin))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step is required for non-numeric ranges"));
    if (UNLIKELY(s_num && b_num &&
                 ((FIXNUM_P(sv) && sv == LONG2FIX(0)) || (KORB_FLOAT_P(sv) && korb_float_val(sv) == 0.0))))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));
    if (block == NULL) {
        /* a beginless ArithmeticSequence is still useful (e.g. ary[(..-1) % 3]) */
        if (!coerced && s_num && ((b_num && (SELF_RANGE->rend == KORB_NIL || e_num)) || (beginless && e_num)))
            return (KORB_PUBLISH(c, slots), korb_arithseq_new(c, self, sv, KORB_NIL, na, is_pct));
        if (UNLIKELY(beginless))                      /* a generic beginless Enumerator is useless */
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "#step for non-numeric beginless ranges is meaningless"));
        slots[0] = self;               /* → Enumerator over the stepped values (lazy) */
        slots[1] = ID2SYM(korb_intern(c->vm, is_pct ? "%" : "step", is_pct ? 1 : 4));
        if (na) slots[2] = sv;
        return korb_send_sp(c, slots + 2 + na, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1 + na);
    }
    if (UNLIKELY(beginless))                          /* iterating a beginless range is undefined */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "#step iteration for beginless ranges is meaningless"));
    {   /* Endless numeric range (no end): iterate from begin upward by a positive
         * step forever — the block is expected to break.  Yields Float when either
         * the begin or the step is a Float, else Integer (CRuby semantics). */
        const KorbRange *const rng = SELF_RANGE;
        if (rng->rend == KORB_NIL && rng->rbegin != KORB_NIL
            && (FIXNUM_P(rng->rbegin) || KORB_FLOAT_P(rng->rbegin))) {
            const bool flo = KORB_FLOAT_P(sv) || KORB_FLOAT_P(rng->rbegin);
            if (flo) {
                double dbeg, dstep;
                if (!korb_num_to_d(rng->rbegin, &dbeg) || !korb_num_to_d(sv, &dstep)) {
                    /* cold; CRuby yields the begin first, then begin + step (Float#+) fails */
                    slots[0] = rng->rbegin; slots[1] = sv;
                    const RESULT yr = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                    if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
                    return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "%s can't be coerced into Float", korb_coerce_fail_name(c, slots[1])));
                }
                if (UNLIKELY(dstep == 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));
                {                                     /* either direction, forever */
                    for (long i = 0; ; i++) {         /* count-based: no float-error accumulation */
                        slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_float_new(c, dbeg + (double)i * dstep)));
                        RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                    }
                }
            }
            else if (FIXNUM_P(sv) && sv != LONG2FIX(0)) {   /* either direction, forever: the block breaks */
                const korb_sword_t st = FIX2LONG(sv);
                korb_sword_t i = FIX2LONG(rng->rbegin);
                for (;;) {
                    korb_value iv = LONG2FIX(i);
                    RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, captured_self));
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                    if (UNLIKELY(!FIXABLE(i + st))) break;   /* |i|, |st| <= 2**62: no int64 overflow */
                    i += st;
                }
                slots[0] = LONG2FIX(i); slots[1] = LONG2FIX(st);   /* past a Fixnum: on Integers (Bignum); sv is this Fixnum */
                for (;;) {
                    slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_plus_slow(c, slots[0], slots[1], 0)));
                    RESULT r = (KORB_PUBLISH(c, slots + 2), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                }
            }
            else if (UNLIKELY(sv == LONG2FIX(0))) {
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));
            }
            /* non-positive / non-numeric step → fall through to the bounded paths below */
        }
    }
    {   /* Float step OR Float range bounds → iterate over doubles (count-based, like CRuby). */
        const KorbRange *const rng = SELF_RANGE;
        if ((KORB_FLOAT_P(sv) || KORB_FLOAT_P(rng->rbegin) || KORB_FLOAT_P(rng->rend))
            && rng->rbegin != KORB_NIL && rng->rend != KORB_NIL) {
            double dbeg, dend, dstep;
            if (korb_num_to_d(rng->rbegin, &dbeg) && korb_num_to_d(rng->rend, &dend) && korb_num_to_d(sv, &dstep)) {
                if (UNLIKELY(dstep == 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));   /* negative → count formula gives empty/backward */
                const bool excl = rng->exclude_end;
                const korb_sword_t lim = korb_float_step_n(dbeg, dend, dstep, excl);
                for (korb_sword_t i = 0; i < lim; i++) {
                    slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_float_new(c, korb_float_step_at(dbeg, dend, dstep, i, excl))));
                    RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                }
                return RESULT_OK(self);
            }
        }
    }
    /* Generic non-numeric range with a block (String range, or any element that
     * defines #+ and #<=>): iterate v = begin; yield; v = v + step — while
     * v <=> end stays in range (CRuby range_step for comparable+addable values).
     * A step that doesn't advance toward end (e.g. 0) yields nothing. */
    {
        const KorbRange *const rng = SELF_RANGE;
        const korb_value bg = rng->rbegin;
        const bool numeric_begin = FIXNUM_P(bg) || KORB_FLOAT_P(bg) || KORB_BIGNUM_P(bg) || KORB_RATIONAL_P(bg);
        /* An Integer step over a String range means "#succ that many times" and
         * falls through; anything else goes through #+, which is also how a Float
         * step gets the element type's own TypeError ("Float into String"). */
        /* CRuby walks with #+ / #<=> unless all three are numbers the Fixnum/Float paths cover (a Rational/Bignum walks too) */
        const bool all_num = numeric_begin && (rng->rend == KORB_NIL || FIXNUM_P(rng->rend) || KORB_FLOAT_P(rng->rend)) && s_num &&   /* a Bignum end walks with #+ (the Fixnum loop below can't hold it) */
                             FIXNUM_P(bg) && (FIXNUM_P(sv) || KORB_FLOAT_P(sv));
        /* a Bignum step over String/Symbol goes through #+ too (CRuby: TypeError / NoMethodError) */
        if (block != NULL && bg != KORB_NIL && !all_num && !(FIXNUM_P(sv) && (KORB_STRING_P(bg) || SYMBOL_P(bg)))) {   /* #succ stepping is String/Symbol only */
            const bool excl = rng->exclude_end;       /* value copy — safe across GC */
            if (rng->rend == KORB_NIL && KORB_FLOAT_P(sv)) {
                const double unit = korb_float_val(sv);
                double beg;
                if (korb_num2dbl_conv(bg, &beg)) {
                    const double end = unit < 0 ? -INFINITY : INFINITY;
                    const korb_sword_t count = korb_float_step_n(beg, end, unit, excl);
                    for (korb_sword_t i = 0; i < count; i++) {
                        slots[0] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_float_new(c, korb_float_step_at(beg, end, unit, i, false))));
                        CHECK((KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self)));
                    }
                    return RESULT_OK(self);
                }
            }
            const uint32_t mid_plus = korb_intern_lit(c->vm, "+", 1);
            slots[0] = bg;                            /* v    — all rooted (moving GC): the range,   */
            slots[1] = sv;                            /* step   its end, v, step, next may all move   */
            slots[2] = rng->rend;                     /* endv   under the #+/#<=>/yield dispatches.   */
            /* CRuby decides the direction once, from begin <=> end, and only
             * checks that the step advances the right way on the FIRST step. */
            int forward = 1;
            if (slots[2] != KORB_NIL) {
                int dcmp; RESULT dr = (KORB_PUBLISH(c, slots + 3), korb_range_cmp(c, slots[0], slots[2], &dcmp));
                if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
                if (dcmp == 2) return RESULT_OK(self);   /* incomparable ends → nothing */
                forward = dcmp <= 0;
            }
            bool first = true;
            for (;;) {
                if (slots[2] != KORB_NIL) {           /* bounded: stop once v passes end */
                    int cmp; RESULT cr = (KORB_PUBLISH(c, slots + 3), korb_range_cmp(c, slots[0], slots[2], &cmp));
                    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                    if (cmp == 2) break;
                    if (forward ? (excl ? cmp >= 0 : cmp > 0) : (excl ? cmp <= 0 : cmp < 0)) break;
                    if (cmp == 0) {                   /* the last element: yield it without a further #+ */
                        if (!excl) { RESULT yr = (KORB_PUBLISH(c, slots + 3), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                                     if (UNLIKELY(yr.state != KORB_NORMAL)) return yr; }
                        break;
                    }
                }
                if (slots[2] == KORB_NIL) {           /* endless: yield v before v + step (CRuby) */
                    RESULT yr = (KORB_PUBLISH(c, slots + 3), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                    if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
                }
                slots[3] = slots[0];                  /* recv for v+step */
                slots[4] = slots[1];
                RESULT nr = korb_send_sp(c, slots + 5, mid_plus, 0, 1);   /* next = v + step */
                if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
                slots[3] = nr.value;                  /* park next (rooted) before the <=> dispatch may GC */
                if (first && slots[2] != KORB_NIL) {  /* does the step move toward end at all? (endless: no end to move to) */
                    int pc; RESULT pr = (KORB_PUBLISH(c, slots + 4), korb_range_cmp(c, slots[0], slots[3], &pc));   /* v <=> next */
                    if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
                    if (pc == 2 || (forward ? pc >= 0 : pc <= 0)) break;   /* no progress → stop, no yield */
                    first = false;
                }
                if (slots[2] != KORB_NIL) {
                    RESULT yr = (KORB_PUBLISH(c, slots + 5), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
                    if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
                }
                slots[0] = slots[3];                  /* v = next */
            }
            return RESULT_OK(self);
        }
    }
    if (UNLIKELY(!FIXNUM_P(sv))) return (KORB_PUBLISH(c, slots), korb_raise_no_int(c, sv));
    korb_sword_t st = FIX2LONG(sv);
    if (UNLIKELY(st <= 0)) {   /* one compare on the positive-step path, as before */
        if (KORB_STRING_P(SELF_RANGE->rbegin) || SYMBOL_P(SELF_RANGE->rbegin))   /* master raises when the String / Symbol range is iterated */
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, st == 0 ? "step can't be 0" : "step can't be negative"));
        if (st == 0) {
            if (!b_num) st = -1;                            /* CRuby: a non-numeric range yields just its first element, no error */
            else return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "step can't be 0"));
        }
    }
    /* Endless non-numeric range (e.g. ("a"..)): walk with #succ forever — the
     * block is expected to break.  Materializing it would be a RangeError. */
    if (SELF_RANGE->rend == KORB_NIL && st > 0 && !b_num) {
        const uint32_t mid_succ = korb_intern_lit(c->vm, "succ", 4);
        slots[0] = SELF_RANGE->rbegin;                /* v (rooted across the dispatches) */
        for (;;) {
            RESULT yr = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, captured_self));
            if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
            for (korb_sword_t k = 0; k < st; k++) {
                slots[1] = slots[0];
                RESULT sr = korb_send_sp(c, slots + 2, mid_succ, 0, 0);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                slots[0] = sr.value;
            }
        }
    }
    korb_sword_t lo, hi;
    if (!korb_range_int_bounds(SELF_RANGE, &lo, &hi)) {   /* non-int (e.g. String) range → stride over to_a */
        {                                                /* a negative step yields just the first element, if any (CRuby) */
            const uint32_t stride = st > 0 && (uint64_t)st < UINT32_MAX ? (uint32_t)st : UINT32_MAX;   /* no truncation to 0 */
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_range_to_a_x(c, self, false)));
            for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i = i > UINT32_MAX - stride ? UINT32_MAX : i + stride) {
                korb_value ev = korb_ary_ptr(VAL2ARY(slots[0]))[i];
                RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &ev, 1, captured_self));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            }
        }
        return RESULT_OK(self);
    }
    if (st > 0) {
        for (korb_sword_t i = lo; i < hi; i += st) {
            korb_value iv = LONG2FIX(i);
            RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, captured_self));
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        }
    } else {                                              /* negative step → iterate downward from begin */
        const KorbRange *const rng = SELF_RANGE;
        if (FIXNUM_P(rng->rbegin) && FIXNUM_P(rng->rend)) {
            const korb_sword_t b = FIX2LONG(rng->rbegin), e = FIX2LONG(rng->rend);
            const korb_sword_t limit = rng->exclude_end ? e : e - 1;   /* loop while i > limit */
            for (korb_sword_t i = b; i > limit; i += st) {
                korb_value iv = LONG2FIX(i);
                RESULT r = (KORB_PUBLISH(c, slots), korb_block_yield(c, block, def_env, &iv, 1, captured_self));
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            }
        }
    }
    return RESULT_OK(self);
}
static RESULT korb_m_range_step(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_range_step_impl(c, self, a, block, def_env, cself, 0);
}
static RESULT korb_m_range_pct(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_range_step_impl(c, self, a, block, def_env, cself, 1);
}

