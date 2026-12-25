/* koruby — enumerator.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* Streaming-each sink (see korb_vm::gen_sink): the yielder feeds each generated
 * value to `block` (evaluated in def_env/cself).  On a block-level break the
 * value is parked in *break_slot and `broke` is set so the driver returns it.
 * kind 0 = each (block for side effects); kind 1 = take_while (collect the
 * value into *collect while the block is truthy, stop at the first falsy). */
struct korb_gen_sink {
    NODE  *block;
    korb_value *def_env;
    korb_value *cself;
    korb_value *break_slot;   /* rooted slot on the driver's frame for the break value */
    korb_value *collect;      /* take_while / map / select / …: rooted slot holding the result Array */
    int    kind;
    bool   broke;
    bool   passthru;     /* an unowned break went through: it belongs to an outer call site */
    struct korb_gen_sink *prev;   /* the sink this one suspended (drives nest) */
    uint32_t depth;               /* 1-based; a yielder records the depth it was created at */
};
/* The sink a yielder belongs to.  One VM-global `gen_sink` is not enough: a
 * generator whose body drives ANOTHER generator leaves its own yielder live
 * while the inner drive's sink is installed, and the outer `y.yield` would then
 * feed the inner block (Lazy#eager: `Enumerator.new { |y| lazy.each { |*a|
 * y.yield(*a) } }` fed itself and recursed).  Each yielder records its depth. */
static struct korb_gen_sink *korb_gen_sink_at(const CTX *c, korb_value depth) {
    if (!FIXNUM_P(depth) || FIX2LONG(depth) <= 0) return NULL;
    struct korb_gen_sink *s = c->vm->gen_sink;
    while (s != NULL && s->depth != (uint32_t)FIX2LONG(depth)) s = s->prev;
    return s;
}
/* a consumer block's break is passing out through the running generator drive (its call site is live) */
bool korb_gen_break_passing(const CTX *c) {
    for (const struct korb_gen_sink *s = c->vm->gen_sink; s != NULL; s = s->prev)   /* an outer sink's, seen before the inner drives */
        if (s->passthru) return true;
    return false;
}
/* ---- Enumerator (eager): values materialized at creation ----------------- */
/* Build from a values Array + a desc String (or nil).  vals/desc must be rooted
 * by the caller's slots region; we root-copy into the new object. */
static RESULT
korb_enum_new(CTX *c, korb_value *slots, korb_value vals, korb_value desc)
{
    slots[0] = vals; slots[1] = desc;                  /* root across alloc */
    KorbEnumerator *e = korb_alloc(c, slots + 2, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->values, slots[0]);
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->desc,   slots[1]);
    return RESULT_OK((korb_value)e);
}
/* `recv.each.each {}` / `.with_index {}` return what `recv.each {}` does: recv.
 * recv must be read after the enumerator's allocation (moving GC). */
static RESULT korb_enum_each_like(CTX *c, const RESULT er, const korb_value recv) {
    if (LIKELY(er.state == KORB_NORMAL)) {
        KorbEnumerator *const e = VAL2ENUM(er.value);
        e->op = 6;
        ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->source, recv);
    }
    return er;
}
static RESULT korb_enum_map_like(const RESULT er) {
    if (LIKELY(er.state == KORB_NORMAL)) VAL2ENUM(er.value)->op = 5;
    return er;
}
/* A materialized element that came from a MULTI-value yield keeps its arity:
 * `each_with_index.map { |x| }` must see the element, not the [elem, i] pair
 * (CRuby re-drives the source, which keeps the arity naturally).  `cur` is free
 * scratch; returns what the block returned. */
static bool korb_enum_el_multi(const korb_value v) {
    return KORB_ARRAY_P(v) && (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_ENUM_MULTI) != 0;
}
static void korb_enum_mark_multi(const korb_value v) {
    if (KORB_ARRAY_P(v)) ((AroObjectHeader *)(uintptr_t)v)->flags |= KORB_FL_ENUM_MULTI;
}
static RESULT
korb_enum_yield_el(CTX *c, korb_value *const cur, NODE *block, korb_value *def_env, korb_value *cself, const korb_value el)
{
    if (UNLIKELY(korb_enum_el_multi(el))) {
        const KorbArray *const a = VAL2ARY(el);
        const uint32_t n = a->len;
        if (UNLIKELY(n > (size_t)(c->slots_limit - cur))) return korb_raise(c, cur, KORB_E_SYSSTACK, 0, "stack level too deep");
        for (uint32_t i = 0; i < n; i++) cur[i] = korb_ary_ptr(a)[i];
        return korb_block_yield(c, cur + n, block, def_env, cur, n, cself);
    }
    cur[0] = el;
    return korb_block_yield(c, cur + 1, block, def_env, cur, 1, cself);
}

/* Enumerator::Yielder#yield / #<< — append the yielded value(s) to the collector
 * array stashed in the yielder's @__c ivar.  Multiple args → an array element;
 * none → nil.  Returns self (`y << v << w` chains).  Eager model: the block runs
 * once at Enumerator.new, so an unbounded generator (`loop { y << ... }`) would
 * not terminate — only finite generators are supported. */
/* Apply the deferred lazy `ops` chain to a candidate value while driving a
 * generator.  slots[voff]=value (transformed in place by map/filter_map),
 * slots[voff+1]=ops Array, slots[voff+2]=op_state Array (per-op Fixnum counters,
 * mutated).  Sets *keep (value survives the chain) and *term (a take/take_while
 * bound was reached → stop the whole drive).  Uses slots[voff+3..] as scratch. */
static RESULT korb_lazy_apply(CTX *c, korb_value *slots, uint32_t voff, uint32_t src_ac, uint32_t start, bool *keep, bool *term);
/* Shared body.  `want_value` distinguishes Yielder#yield (returns whatever the
 * consumer sent back — that becomes the source's `yield` value, which is what
 * Enumerator#feed sets) from Yielder#<< (returns self so `y << a << b` chains). */
static RESULT korb_m_yielder_push_impl(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool want_value);
static RESULT korb_m_yielder_push(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) != 1))                 /* #<< is unary; #yield is the variadic one */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)", KORB_SLICE_LEN(a));
    return korb_m_yielder_push_impl(c, slots, self, a, false);
}
static RESULT korb_m_yielder_yield(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_m_yielder_push_impl(c, slots, self, a, true);
}
/* Yielder#__packed(v, i) — one packed [v, i] (CRuby's LAZY_MEMO_PACKED, Lazy#with_index): a 2-param lambda
 * downstream takes it apart, a final #each sees the one Array */
static RESULT korb_m_yielder_packed(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = UNWRAP(korb_ary_new(c, slots, KORB_SLICE_LEN(a)));
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_GET(a, i)));
    korb_enum_mark_multi(slots[0]);
    return korb_m_yielder_push_impl(c, slots + 1, self, KORB_SLICE_MAKE(&slots[0], 1), false);
}
/* Yielder#__multi?(x) — x is a packed / multi-value element (see korb_enum_yield_el) */
static RESULT korb_m_yielder_multi_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 1);
    return RESULT_OK(korb_enum_el_multi(KORB_SLICE_GET(a, 0)) ? KORB_TRUE : KORB_FALSE);
}
/* The yielder hit its bound: a KORB_THROW tagged with this yielder's tuple
 * (slots[1]) that only the drive owning it catches — not a generator nested
 * inside it, a `loop` or a rescue in the body (CRuby stops with rb_iter_break). */
static korb_value korb_gen_thread_id(const struct korb_vm *const vm) {   /* the green thread a drive runs in (0 = main) */
    return LONG2FIX((korb_sword_t)((vm->cur_thread == vm->main_thread ? 0 : (uintptr_t)vm->cur_thread) >> 3));
}
/* past = the count bound was already reached before this value.  NORMAL = no stop (the caller goes on). */
static korb_value korb_gen_fiber_id(const struct korb_vm *const vm) {   /* the fiber a drive runs in (0 = the thread's own stack) */
    return LONG2FIX((korb_sword_t)((uintptr_t)vm->running_fiber >> 3));
}
static const char *korb_lazy_canon(const char *const op);
static RESULT korb_gen_bound_raise_n(CTX *c, korb_value *slots, const bool past) {
    /* the value came from another thread (`Thread.new { yield v }` under first): CRuby's break across threads */
    const KorbArray *const tup = VAL2ARY(slots[1]);
    if (tup->len > 5 && korb_ary_ptr(tup)[5] != korb_gen_thread_id(c->vm))
        return korb_raise(c, slots + 2, KORB_E_LOCALJUMP, 0, "unexpected break");   /* CRuby's rb_iter_break from another thread */
    if (tup->len > 8 && korb_ary_ptr(tup)[6] == LONG2FIX(1)) return RESULT_OK(KORB_NIL);   /* stopped once from another fiber: CRuby's counter is past its count, the drive goes on */
    if (tup->len > 8 && korb_ary_ptr(tup)[6] == KORB_TRUE && korb_ary_ptr(tup)[8] != korb_gen_fiber_id(c->vm)) {   /* the drive waits in another fiber */
        ARO_STORE(c, korb_ary_owner(VAL2ARY(slots[1])), &korb_ary_ptr(VAL2ARY(slots[1]))[6], LONG2FIX(1));   /* [6]: running, already stopped */
        return korb_raise(c, slots + 2, KORB_E_LOCALJUMP, 0, "unexpected break");
    }
    if (tup->len > 7 && korb_ary_ptr(tup)[6] == KORB_FALSE) {   /* the drive has returned: nobody would catch the throw */
        if (past && korb_ary_ptr(tup)[7] == KORB_FALSE) return RESULT_OK(KORB_NIL);   /* CRuby's take_i past its count: no break */
        return korb_raise(c, slots + 2, KORB_E_LOCALJUMP, 0, "unexpected break");
    }
    c->throw_tag = slots[1];   /* a throw, not StopIteration: the body's rescue must not see it, its ensure runs */
    return (RESULT){ KORB_NIL, KORB_THROW };
}
static RESULT korb_gen_bound_raise(CTX *c, korb_value *slots) { return korb_gen_bound_raise_n(c, slots, false); }

static RESULT korb_gen_lazy_late_take(CTX *c, korb_value *slots, korb_ref self, const bool want_value,
                                      const korb_value limv, korb_value resume) {
    bool keep, term, stop = false;
    do {
        const korb_sword_t next = FIX2LONG(resume);
        stop |= next < 0;
        const RESULT ar = korb_lazy_apply(c, slots, 3, 0, (uint32_t)(next < 0 ? -next : next), &keep, &term);
        if (ar.state != KORB_NORMAL) return ar;
        resume = ar.value;
    } while (FIXNUM_P(resume));
    /* A take that exhausted during the drive lets later values reach the sink. */
    slots[2] = slots[3];
    if (keep) CHECK(korb_ary_push_val(c, slots + 6, KORB_REF_AT(&slots[0]), slots[2]));
    if (stop || term) CHECK(korb_gen_bound_raise(c, slots));
    if (FIXNUM_P(limv) && FIX2LONG(limv) >= 0 && VAL2ARY(slots[0])->len >= (uint32_t)FIX2LONG(limv))
        CHECK(korb_gen_bound_raise_n(c, slots, VAL2ARY(slots[0])->len > (uint32_t)FIX2LONG(limv)));
    return RESULT_OK(want_value ? slots[2] : KORB_REF_GET(self));
}

static RESULT korb_m_yielder_push_impl(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool want_value) {
    const uint32_t ac = KORB_SLICE_LEN(a);
    const korb_value csym = ID2SYM(korb_intern_lit(c->vm, "@__c", 4));   /* @__c = [collector, limit, ops, op_state] */
    slots[1] = korb_ivar_get(c, KORB_REF_GET(self), csym);     /* the tuple (rooted) */
    if (UNLIKELY(!KORB_ARRAY_P(slots[1]))) {                   /* a Yielder.new { } of the program's own: its block gets the values */
        slots[2] = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__blk", 6)));
        if (!KORB_PROC_P(slots[2])) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "uninitialized yielder");
        for (uint32_t i = 0; i < ac; i++) slots[3 + i] = KORB_SLICE_GET(a, i);
        const RESULT br = korb_send_impl(c, slots + 3 + ac, korb_intern_lit(c->vm, "call", 4), 0, ac, NULL, NULL, NULL);
        if (UNLIKELY(br.state != KORB_NORMAL) || want_value) return br;
        return RESULT_OK(KORB_REF_GET(self));
    }
    slots[0] = korb_ary_ptr(VAL2ARY(slots[1]))[0];              /* collector (rooted in slots[0]) */
    const korb_value limv = korb_ary_ptr(VAL2ARY(slots[1]))[1];     /* limit (fixnum, immediate) */
    korb_value v;
    if (ac == 1) v = KORB_SLICE_GET(a, 0);
    else if (ac == 0) v = KORB_NIL;
    else {                                                      /* y.yield(a, b) → [a, b] */
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, ac));
        for (uint32_t i = 0; i < ac; i++)
            CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), KORB_SLICE_GET(a, i)));
        korb_enum_mark_multi(slots[2]);          /* the pair keeps its arity (see korb_enum_yield_el) */
        v = slots[2];
    }
    /* y.yield(a,b) keeps its arity for a streaming block: `each { |x| }` must
     * see the first value, not the packed array.  ac == 0 likewise reaches the
     * block with no value at all (`each { |*a| }` → []), while the collector
     * still stores nil. */
    bool multi = (ac != 1 && ac <= 8);
    /* apply any deferred lazy ops (select/map/reject/filter_map/take_while/...) */
    bool keep = true, term = false;
    RESULT ar;
    const korb_value ops = korb_ary_ptr(VAL2ARY(slots[1]))[2];      /* nil for a raw generator */
    if (ops != KORB_NIL && VAL2ARY(ops)->len) {
        slots[3] = v;                                          /* value (transformed by map) */
        slots[4] = ops;                                        /* ops (rooted) */
        slots[5] = korb_ary_ptr(VAL2ARY(slots[1]))[3];         /* op_state (rooted) */
        ar = korb_lazy_apply(c, slots, 3, (ac > 1 && ac <= 8) ? ac : 0, 0, &keep, &term);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        multi = false;                                        /* the chain defines the value now */
        v = slots[3];                                         /* possibly mapped */
        slots[1] = korb_ivar_get(c, KORB_REF_GET(self), csym);   /* re-read after op dispatch GC */
        slots[0] = korb_ary_ptr(VAL2ARY(slots[1]))[0];
    }
    struct korb_gen_sink *const sink =
        (VAL2ARY(slots[1])->len >= 5) ? korb_gen_sink_at(c, korb_ary_ptr(VAL2ARY(slots[1]))[4]) : NULL;
    if (keep && FIXNUM_P(limv) && FIX2LONG(limv) == -2 && sink != NULL) {
        /* streaming-each sink: hand the value to the user block instead of
         * collecting.  A block break / StopIteration stops the whole drive. */
        slots[2] = v;                                         /* root across the yield */
        uint32_t yn = 1;
        multi &= (unsigned)(sink->kind - 3) > 1;              /* select / reject (3, 4) get the packed value (CRuby) */
        if (multi) {                                          /* re-spread so block arity rules apply */
            for (uint32_t i = 0; i < ac; i++) slots[3 + i] = korb_ary_ptr(VAL2ARY(slots[2]))[i];
            yn = ac;
        }
        RESULT yr = korb_block_yield_c(c, slots + 3 + yn, sink->block, sink->def_env,   /* y.yield(k: 1): keywords, as CRuby */
                                       multi ? &slots[3] : &slots[2], yn, sink->cself);
        if (yr.state == KORB_BREAK && korb_break_owned(c, sink->block, sink->def_env)) { sink->broke = true; *sink->break_slot = yr.value;
            return korb_gen_bound_raise(c, slots); }
        /* Not ours: the prelude's Enumerator#each forwards the caller's literal
         * block (`&block`), so the break belongs to the `enum.each { break }`
         * site.  Mark it so the driver re-raises instead of ending the drive. */
        if (yr.state == KORB_BREAK) sink->passthru = true;
        if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;     /* StopIteration / real error propagates */
        slots[4] = yr.value;                                  /* rooted: the pushes below may move it */
        if (sink->kind == 1) {                                /* take_while: collect while truthy */
            if (!KORB_TRUTHY(yr.value))
                return korb_gen_bound_raise(c, slots);
            slots[3] = slots[2];                              /* the value (block result was the predicate) */
            CHECK(korb_ary_push_val(c, slots + 5, KORB_REF_AT(sink->collect), slots[3]));
        } else if (sink->kind >= 2) {                         /* map(2) / select(3) / reject(4) / filter_map(5) */
            bool push = true;
            switch (sink->kind) {
              case 2: slots[3] = yr.value; break;
              case 3: push = KORB_TRUTHY(yr.value);  slots[3] = slots[2]; break;
              case 4: push = !KORB_TRUTHY(yr.value); slots[3] = slots[2]; break;
              default: push = KORB_TRUTHY(yr.value); slots[3] = yr.value; break;
            }
            if (push) CHECK(korb_ary_push_val(c, slots + 5, KORB_REF_AT(sink->collect), slots[3]));
        }
        if (term) return korb_gen_bound_raise(c, slots);   /* take's last value: streamed, now stop */
        return RESULT_OK(want_value ? slots[4] : KORB_REF_GET(self));
    }
    slots[2] = v;                                             /* root across the push alloc, and for the return below */
    if (keep) CHECK(korb_ary_push_val(c, slots + 6, KORB_REF_AT(&slots[0]), slots[2]));
    /* bounded: stop on a take/take_while bound, or once `limit` values collected
     * (a throw that korb_enum_gen_run catches). */
    if (term) {
        const KorbArray *const tup = VAL2ARY(slots[1]);
        const bool done = tup->len > 7 && korb_ary_ptr(tup)[6] == KORB_FALSE;
        if (done && FIXNUM_P(ar.value) && limv != LONG2FIX(-2))
            return korb_gen_lazy_late_take(c, slots, self, want_value, limv, ar.value);
        CHECK(korb_gen_bound_raise_n(c, slots, done && FIXNUM_P(ar.value)));
    }
    if (FIXNUM_P(limv) && FIX2LONG(limv) >= 0 && VAL2ARY(slots[0])->len >= (uint32_t)FIX2LONG(limv)) {
        const RESULT br = korb_gen_bound_raise_n(c, slots, VAL2ARY(slots[0])->len > (uint32_t)FIX2LONG(limv));
        if (br.state != KORB_NORMAL) return br;
    }
    /* #yield hands back what the consumer produced; a plain collect has none, so
     * nil — same as CRuby's collector, which is what stops a driven take_while. */
    return RESULT_OK(want_value ? KORB_NIL : KORB_REF_GET(self));
}
/* A deferred generator enumerator: stores the block as a proc in `source`, mode 3.
 * Terminals re-run the proc (bounded by a limit via the yielder) — so infinite
 * generators work for first/take/next without eager materialization. */
/* CRuby's convert_to_feasible_size_value: nil, a callable, Float::INFINITY, else #to_int (TypeError otherwise).
 * *szp is updated in place (it must be a rooted cell). */
static RESULT korb_enum_size_arg(CTX *c, korb_value *slots, korb_value *const szp) {
    korb_value sz = *szp;
    if (sz == KORB_NIL || FIXNUM_P(sz) || KORB_BIGNUM_P(sz)) return RESULT_OK(KORB_NIL);
    if (KORB_FLOAT_P(sz) && isinf(korb_float_val(sz)) && korb_float_val(sz) > 0) return RESULT_OK(KORB_NIL);
    if (korb_responds_to_coerce(c, slots, sz, korb_intern_lit(c->vm, "call", 4))) return RESULT_OK(KORB_NIL);
    sz = *szp;                                           /* the respond_to? probe may GC */
    if (KORB_FLOAT_P(sz) && isfinite(korb_float_val(sz)) && fabs(korb_float_val(sz)) < 4.6e18) {   /* Float#to_int */
        *szp = LONG2FIX((korb_sword_t)korb_float_val(sz));
        return RESULT_OK(KORB_NIL);
    }
    if (KORB_FLOAT_P(sz)) {                              /* rb_to_int calls Float#to_int: FloatDomainError (not NUM2LONG's RangeError) */
        const double d = korb_float_val(sz);
        if (!isfinite(d)) return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(d) ? "NaN" : d < 0 ? "-Infinity" : "Infinity");
        slots[0] = sz;                                   /* a huge finite Float: Float#to_int gives a Bignum */
        const RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        *szp = r.value;
        return RESULT_OK(KORB_NIL);
    }
    const char *const nm = korb_coerce_name(c, sz);      /* interned: names the original after the conversion */
    CHECK(korb_coerce_to_int_pub(c, slots, szp));
    if (!KORB_INTEGER_P(*szp))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", nm);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_enum_gen_new(CTX *c, korb_value *slots, korb_value proc, korb_value size) {
    slots[0] = proc; slots[1] = size;                    /* root both across alloc */
    KorbEnumerator *e = korb_alloc(c, slots + 2, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    slots[2] = (korb_value)e;                                 /* root the new enum across the respond_to? dispatch below */
    e->mode = 3;
    size = slots[1];                                     /* re-read after alloc */
    e->size = FIXNUM_P(size) ? size : KORB_NIL;          /* known Fixnum size → Enumerator#size directly */
    if (KORB_FLOAT_P(size) && isinf(korb_float_val(size)) && korb_float_val(size) > 0) e->size_inf = 1;   /* +Infinity size */
    else if (!FIXNUM_P(size) && size != KORB_NIL &&
             (KORB_BIGNUM_P(size) || korb_responds_to_coerce(c, slots + 3, size, korb_intern_lit(c->vm, "call", 4)))) {   /* honors #respond_to?/mocks */
        e = VAL2ENUM(slots[2]); size = slots[1];         /* re-read enum + size after the (GC-capable) respond_to? dispatch */
        ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->size_proc, size);   /* a callable size → invoked lazily by #size */
    }
    e = VAL2ENUM(slots[2]);
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->source, slots[0]);
    return RESULT_OK((korb_value)e);
}
/* Run the generator proc, collecting up to `limit` values (limit < 0 = unbounded,
 * finite only).  Returns the collector Array. */
/* the op a chained alias runs as (the alias itself is kept for #inspect) */
static const char *korb_lazy_canon(const char *const op) {
    if (!strcmp(op, "collect")) return "map";
    if (!strcmp(op, "filter") || !strcmp(op, "find_all")) return "select";
    return op;
}
static RESULT korb_m_ary_each_wi(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self);
static RESULT korb_m_ary_each_slice(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self);
/* A korb_enum_live enumerator whose method is still the builtin: returns KORB_LIVE_* and slots[0] = the Array
 * it reads (Array#each_with_index / #each_slice(*n): the receiver; Enumerator#with_index(*n) of an Array's
 * #each: that Array, the each-like enumerator's values).  KORB_LIVE_NONE → run the generator. */
enum { KORB_LIVE_NONE, KORB_LIVE_EWI, KORB_LIVE_SLICE, KORB_LIVE_WI };
static int korb_enum_live_src(CTX *c, korb_value *slots, const korb_ref self, korb_sword_t *const n) {
    struct korb_vm *const vm = c->vm;
    slots[0] = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(vm, "@__src_recv", 11)));
    const korb_value ms = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(vm, "@__src_meth", 11)));
    const korb_value av = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(vm, "@__src_args", 11)));
    if (!SYMBOL_P(ms) || !KORB_ARRAY_P(av) || !(KORB_ARRAY_P(slots[0]) || KORB_ENUM_P(slots[0]))) return KORB_LIVE_NONE;
    const korb_value dcls = korb_dispatch_class(c, slots[0]);
    if (!KORB_CLASS_P(dcls)) return KORB_LIVE_NONE;
    korb_value def = KORB_NIL;
    const struct korb_method *const m = korb_find_method_c(vm, dcls, SYM2ID(ms), &def);
    if (m == NULL) return KORB_LIVE_NONE;
    const KorbArray *const args = VAL2ARY(av);
    const korb_value a0 = args->len == 1 ? korb_ary_ptr(args)[0] : KORB_NIL;
    if (KORB_ENUM_P(slots[0])) {   /* the prelude's own Enumerator#with_index over an each-like enumerator of an Array */
        const KorbEnumerator *const e = VAL2ENUM(slots[0]);
        if (!m->core || def != korb_builtin_class_obj(vm, KORB_C_ENUMERATOR) || ms != ID2SYM(korb_intern_lit(vm, "with_index", 10)) ||
            e->mode != 0 || e->op != 6 || e->lazy || !KORB_ARRAY_P(e->values) || e->values != e->source || args->len > 1 ||
            (args->len == 1 && !(FIXNUM_P(a0) && FIX2LONG(a0) >= -(1L << 61) && FIX2LONG(a0) <= (1L << 61))))
            return KORB_LIVE_NONE;
        slots[0] = e->values;
        *n = args->len == 1 ? FIX2LONG(a0) : 0;
        return KORB_LIVE_WI;
    }
    if (m->kind != KORB_METHOD_CFUNC) return KORB_LIVE_NONE;
    if (m->rbfn == korb_m_ary_each_wi && args->len == 0) { *n = 0; return KORB_LIVE_EWI; }
    if (m->rbfn == korb_m_ary_each_slice && FIXNUM_P(a0) && FIX2LONG(a0) > 0) { *n = FIX2LONG(a0); return KORB_LIVE_SLICE; }
    return KORB_LIVE_NONE;
}
/* Run such an enumerator's builtin here, feeding the yielder (slots[0]) as the generator's
 * `{ |*vs| y.yield(*vs) }` would; reads the length every step as the builtin does.
 * KORB_UNDEF → not one of them. */
static RESULT korb_enum_live_drive(CTX *c, korb_value *slots, const korb_ref self) {
    korb_sword_t n = 0;
    const int k = korb_enum_live_src(c, slots + 1, self, &n);
    if (k == KORB_LIVE_NONE) return RESULT_OK(KORB_UNDEF);
    slots[2] = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__src_recv", 11)));   /* the builtin's return */
    for (uint32_t i = 0; i < VAL2ARY(slots[1])->len; ) {
        if (k != KORB_LIVE_SLICE) {
            slots[3] = korb_ary_ptr(VAL2ARY(slots[1]))[i];
            slots[4] = LONG2FIX((korb_sword_t)i + n);
            i++;
            CHECK(korb_m_yielder_push_impl(c, slots + 5, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[3], 2), true));
            continue;
        }
        const uint32_t room = VAL2ARY(slots[1])->len - i;
        slots[3] = UNWRAP(korb_ary_new(c, slots + 3, (korb_sword_t)room < n ? room : (uint32_t)n));
        for (korb_sword_t j = 0; j < n && i < VAL2ARY(slots[1])->len; j++, i++)
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), korb_ary_ptr(VAL2ARY(slots[1]))[i]));
        CHECK(korb_m_yielder_push_impl(c, slots + 4, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[3], 1), true));
    }
    return RESULT_OK(k == KORB_LIVE_WI ? slots[1] : slots[2]);   /* Array#each's return / the receiver */
}
static RESULT korb_enum_gen_run_x(CTX *c, korb_value *slots, korb_ref self, korb_sword_t limit, const bool brk_always) {
    struct korb_vm *const vm = c->vm;
    if (vm->yielder_class == KORB_NIL) {                        /* bind Enumerator::Yielder (a GC root) */
        const korb_value ec = korb_const_get(vm, korb_intern_lit(vm, "Enumerator", 10));
        const uint32_t yi = KORB_CLASS_P(ec) ? korb_const_index_owned(vm, korb_intern_lit(vm, "Yielder", 7), ec) : UINT32_MAX;
        slots[0] = yi != UINT32_MAX ? vm->const_vals[yi] : KORB_NIL;
        if (!KORB_CLASS_P(slots[0]))                            /* prelude absent (bootstrap) */
            slots[0] = UNWRAP(korb_class_new(c, slots, 0, korb_builtin_class_obj(vm, KORB_C_OBJECT)));
        korb_class_def_cfn(c, slots[0], "yield", korb_m_yielder_yield, -1);
        korb_class_def_cfn(c, slots[0], "<<",    korb_m_yielder_push, -1);
        korb_class_def_cfn(c, slots[0], "__packed", korb_m_yielder_packed, -1);
        korb_class_def_cfn(c, slots[0], "__multi?", korb_m_yielder_multi_p, -1);
        vm->yielder_class = slots[0];
    }
    /* deferred lazy ops carried by the generator + a fresh per-run op_state
     * (Fixnum counters: take/drop init to the count, drop_while to 1). */
    slots[0] = SELF_ENUM->ops;                                /* ops (nil for a raw generator) */
    slots[1] = KORB_NIL;                                      /* op_state */
    if (slots[0] != KORB_NIL && VAL2ARY(slots[0])->len) {
        const uint32_t no = VAL2ARY(slots[0])->len;
        slots[1] = UNWRAP(korb_ary_new(c, slots + 2, no));
        korb_ref st = KORB_REF_AT(&slots[1]);
        for (uint32_t i = 0; i < no; i++) {
            const KorbArray *pair = VAL2ARY(korb_ary_ptr(VAL2ARY(slots[0]))[i]);
            const char *const opn = korb_lazy_canon(korb_sym_name(vm, SYM2ID(korb_ary_ptr(pair)[0])));
            if (!strcmp(opn, "uniq")) { slots[4] = UNWRAP(korb_hash_new(c, slots + 5, 8)); CHECK(korb_ary_push_val(c, slots + 5, st, slots[4])); continue; }   /* uniq: seen-Hash state */
            korb_sword_t init = 0;
            if (!strcmp(opn, "take") || !strcmp(opn, "drop")) init = FIX2LONG(korb_ary_ptr(pair)[1]);
            else if (!strcmp(opn, "with_index")) init = FIX2LONG(korb_ary_ptr(pair)[1]);   /* running index (starts at the offset) */
            else if (!strcmp(opn, "drop_while")) init = 1;
            CHECK(korb_ary_push_val(c, slots + 2, st, LONG2FIX(init)));
        }
    }
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 8));         /* collector (returned) */
    slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 5));        /* @__c = [collector, limit, ops, op_state, sink_depth] */
    { korb_ref pr = KORB_REF_AT(&slots[3]);
      CHECK(korb_ary_push_val(c, slots + 4, pr, slots[2]));
      CHECK(korb_ary_push_val(c, slots + 4, pr, LONG2FIX(limit)));
      CHECK(korb_ary_push_val(c, slots + 4, pr, slots[0]));
      CHECK(korb_ary_push_val(c, slots + 4, pr, slots[1]));
      /* this run's sink is the one installed now; a nested drive gets its own */
      CHECK(korb_ary_push_val(c, slots + 4, pr,
                              LONG2FIX(vm->gen_sink ? (korb_sword_t)vm->gen_sink->depth : 0)));
      CHECK(korb_ary_push_val(c, slots + 4, pr, korb_gen_thread_id(vm)));
      CHECK(korb_ary_push_val(c, slots + 4, pr, KORB_TRUE));          /* [6] the drive is running (a kept block may push later) */
      CHECK(korb_ary_push_val(c, slots + 4, pr, brk_always ? KORB_TRUE : KORB_FALSE));
      CHECK(korb_ary_push_val(c, slots + 4, pr, korb_gen_fiber_id(vm))); }   /* [8] */   /* [7] first: every bound is a break */
    slots[4] = UNWRAP(korb_obj_new(c, slots + 4, vm->yielder_class));
    /* korb_ivar_set/get take a SYMBOL, not a raw ID: passing the ID stored the
     * tuple under SYM2ID(id), so reflection named it after an unrelated symbol. */
    CHECK(korb_ivar_set(c, slots + 5, KORB_REF_AT(&slots[4]), ID2SYM(korb_intern_lit(vm, "@__c", 4)), slots[3]));
    if (limit == 0) return RESULT_OK(slots[2]);               /* take(0): no run */
    slots[5] = SELF_ENUM->source;                            /* the generator proc */
    slots[6] = slots[4];                                     /* arg0 = yielder */
    RESULT br = SELF_ENUM->live ? korb_enum_live_drive(c, slots + 6, self) : RESULT_OK(KORB_UNDEF);
    /* called directly (rb_proc_call): a refined or redefined Proc#call is not what runs the source */
    if (br.state == KORB_NORMAL && br.value == KORB_UNDEF)
        br = KORB_PROC_P(slots[5]) ? korb_m_proc_call(c, slots + 7, KORB_REF_AT(&slots[5]), KORB_SLICE_MAKE(&slots[6], 1), NULL, NULL, NULL)
                                      : korb_send_impl(c, slots + 7, korb_intern_lit(vm, "call", 4), 0, 1, NULL, NULL, NULL);
    { KorbArray *const tup = VAL2ARY(slots[3]); ARO_STORE(c, korb_ary_owner(tup), &korb_ary_ptr(tup)[6], KORB_FALSE); }
    if (br.state == KORB_THROW && c->throw_tag == slots[3]) {   /* our bound; an outer drive's passes through */
        c->throw_tag = KORB_NIL;
        return RESULT_OK(slots[2]);
    }
    /* A break the consumer's block raised is not this drive's to swallow — it
     * has to reach the call site that wrote the literal block.  Only a `break`
     * inside the generator body itself (break_blk = the generator's block) ends
     * the run with the collector.  The sink's passthru flag cannot tell: with
     * nested drives the break passes through other sinks first.  Collecting drives
     * too: a block the generator body yields to can break (ice_cube's each_occurrence),
     * and swallowing it left break_blk set, so every later break looked foreign. */
    if (br.state == KORB_BREAK) {
        const korb_value gp = SELF_ENUM->source;
        const NODE *const gbody = KORB_PROC_P(gp) ? VAL2PROC(gp)->iseq : NULL;
        if (c->break_blk != NULL && c->break_blk != gbody) return br;
        c->break_blk = NULL;
        return korb_raise_break_lje_pub(c, slots + 7, br.value, 0);   /* the generator's block has no frame to break out of */
    }
    if (UNLIKELY(br.state != KORB_NORMAL && br.state != KORB_BREAK)) return br;
    /* Streaming each (limit -2) wants the generator block's OWN return value —
     * for a to_enum generator that is the underlying method's return (CRuby
     * Enumerator#each semantics).  Materializing callers want the collector. */
    if (limit == -2 && br.state == KORB_NORMAL) return RESULT_OK(br.value);
    return RESULT_OK(slots[2]);                               /* finished naturally (finite) */
}
static RESULT korb_enum_gen_run(CTX *c, korb_value *slots, korb_ref self, korb_sword_t limit) {
    return korb_enum_gen_run_x(c, slots, self, limit, false);
}
/* Stream a (possibly infinite) generator's values straight to `block`, stopping
 * on a block break or StopIteration.  Uses the limit=-2 sink protocol so the
 * yielder feeds the block per value without materializing — this is what lets
 * `Enumerator.produce{…}.each{ … break }` / take_while / detect terminate. */
static RESULT korb_enum_gen_drive_block(CTX *c, korb_value *slots, korb_ref self, int kind,
                                        NODE *block, korb_value *def_env, korb_value *cself) {
    slots[0] = KORB_NIL;                                      /* [0] = rooted break-value slot */
    slots[1] = (kind >= 1) ? UNWRAP(korb_ary_new(c, slots + 1, 8)) : KORB_NIL;   /* [1] = result collector */
    /* the yielder yields under the generator body's set (the prelude's: nil), so the block must restore its own */
    if (UNLIKELY(c->refinements != KORB_NIL) && block != NULL && block != KORB_BLK_CPROC && block->head.kind == &kind_node_entry)
        korb_refine_cross_mark(c->vm, block);
    struct korb_gen_sink *const prev = c->vm->gen_sink;       /* save (nesting) */
    struct korb_gen_sink sink = { block, def_env, cself, &slots[0], &slots[1], kind, false, false,
                                  prev, prev ? prev->depth + 1u : 1u };
    c->vm->gen_sink = &sink;
    RESULT r = korb_enum_gen_run(c, slots + 2, self, -2);
    c->vm->gen_sink = prev;                                   /* restore */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (kind == 1) return sink.broke ? RESULT_OK(slots[0]) : RESULT_OK(slots[1]);   /* take_while → the collected Array (a break wins) */
    if (kind >= 2) return sink.broke ? RESULT_OK(slots[0]) : RESULT_OK(slots[1]);   /* map/select/… → collected (a break wins) */
    return sink.broke ? RESULT_OK(slots[0]) : RESULT_OK(r.value);   /* natural end → the generator block's return value */
}
static RESULT korb_enum_gen_each_stream(CTX *c, korb_value *slots, korb_ref self,
                                        NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_enum_gen_drive_block(c, slots, self, 0, block, def_env, cself);
}
/* ---- lazy / cycle enumerators (deferred, possibly-infinite source) -------- */
/* A lazy enumerator carries a `source` (Array/Range) + a chain of deferred `ops`
 * (Array of [op_sym, proc] pairs) + a mode (1 lazy, 2 cycle).  Terminal methods
 * (first/take/force/to_a/each) drive the source, applying ops, bounded by a
 * limit (required for an infinite source). */
static bool korb_range_each_own_p(CTX *c, korb_ref self);   /* range.c */
static RESULT korb_lazy_new(CTX *c, korb_value *slots, korb_value source, uint8_t mode) {
    slots[0] = source;
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));            /* empty ops */
    /* source size (Enumerator#size): Array → len; finite integer Range → count;
     * else unknown (nil).  Only immediate (Fixnum) sizes are stored — e->size is
     * not a GC-scanned field, so a heap-boxed Float (an endless range's Infinity)
     * would go stale; those report nil for now. */
    slots[2] = KORB_NIL;
    bool src_inf = false;
    if (KORB_ARRAY_P(slots[0])) slots[2] = LONG2FIX(VAL2ARY(slots[0])->len);
    else if (KORB_RANGE_P(slots[0])) {
        const KorbRange *r = VAL2RANGE(slots[0]);
        if (FIXNUM_P(r->rbegin) && FIXNUM_P(r->rend)) {
            korb_sword_t n = FIX2LONG(r->rend) - FIX2LONG(r->rbegin) + (r->exclude_end ? 0 : 1);
            slots[2] = LONG2FIX(n < 0 ? 0 : n);
        } else if (KORB_INTEGER_P(r->rbegin) &&                 /* endless / +Infinity integer range → #size is Infinity */
                   (r->rend == KORB_NIL || (KORB_FLOAT_P(r->rend) && isinf(korb_float_val(r->rend)) && korb_float_val(r->rend) > 0))) {
            src_inf = true;
        }
    }
    KorbEnumerator *e = korb_alloc(c, slots + 3, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    e->mode = mode;
    e->lazy = (mode == 1);
    korb_klass_word_sync(c, (korb_value)(uintptr_t)e);   /* Enumerator::Lazy */
    e->size_inf = src_inf;
    e->size = slots[2];                                         /* re-read after alloc */
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->source, slots[0]);
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->ops, slots[1]);
    return RESULT_OK((korb_value)e);
}
/* the ops korb_lazy_size can derive a size through */
static bool korb_lazy_size_kept(const char *op) {
    op = korb_lazy_canon(op);
    return !strcmp(op, "map") || !strcmp(op, "with_index") || !strcmp(op, "take") || !strcmp(op, "drop");
}
/* Size of a chained lazy enum: map/collect preserve it, take(n)=min(size,n),
 * drop(n)=max(0,size-n), everything else is unknown (nil).  blk_proc carries the
 * count for take/drop. */
static korb_value korb_lazy_size(const char *op, korb_value osz, bool src_inf, korb_value blk_proc, bool *dst_inf) {
    op = korb_lazy_canon(op);
    const bool inf = src_inf || (KORB_FLOAT_P(osz) && isinf(korb_float_val(osz)));
    *dst_inf = false;
    if (!strcmp(op, "take")) { if (inf) return blk_proc; if (!FIXNUM_P(osz)) return KORB_NIL; korb_sword_t n = FIX2LONG(blk_proc), s = FIX2LONG(osz); return LONG2FIX(n < s ? n : s); }
    if (!strcmp(op, "map") || !strcmp(op, "collect") || !strcmp(op, "with_index")) { *dst_inf = inf; return osz; }   /* size-preserving */
    if (!strcmp(op, "drop")) { if (inf) { *dst_inf = true; return KORB_NIL; } if (!FIXNUM_P(osz)) return KORB_NIL; korb_sword_t n = FIX2LONG(blk_proc), s = FIX2LONG(osz); return LONG2FIX(s > n ? s - n : 0); }
    return KORB_NIL;   /* filtering ops (select/reject/grep/…) make the size unknowable */
}
/* A stage block runs after its call returned: its `break` has no target (LocalJumpError), a forwarded &b keeps its own. */
static inline void korb_lazy_stage_orphan(const korb_value pr, const korb_value *const def_env) {
    if (def_env != KORB_BLK_FWD && KORB_PROC_P(pr)) VAL2PROC(pr)->brk_orphan = 1;
}
/* Return a new lazy enum = self with one more op appended (op_sym, blk_proc). */
/* A Lazy mid external iteration (next / peek) cannot be extended: CRuby dups it and a started Fiber / cursor refuses.  KORB_UNDEF = fine. */
static RESULT korb_lazy_ext_check(CTX *c, korb_value *slots, const korb_ref self) {
    const korb_value stop = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__stop_exc", 11)));
    const korb_value fib = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__ext_fiber", 12)));
    bool started = false;
    if (fib != KORB_NIL && fib != KORB_UNDEF) {
        slots[0] = fib;
        const RESULT ar = korb_send(c, slots + 1, korb_intern_lit(c->vm, "alive?", 6), 0, 0);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        started = KORB_TRUTHY(ar.value);
    } else if (stop == KORB_NIL || stop == KORB_UNDEF) {
        const korb_value pk = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__c_peeked", 11)));
        started = SELF_ENUM->cursor > 0 || KORB_TRUTHY(pk);
    }
    if (started) return korb_raise(c, slots, KORB_E_TYPE, 0, "can't copy execution context");
    return RESULT_OK(KORB_UNDEF);
}
static RESULT korb_lazy_chain(CTX *c, korb_value *slots, korb_ref self, const char *op, korb_value blk_proc) {
    if (SELF_ENUM->lazy) {
        slots[0] = blk_proc;   /* rooted across the check's alive? send (moving GC) */
        const RESULT xr = korb_lazy_ext_check(c, slots + 1, self);
        if (UNLIKELY(xr.state != KORB_NORMAL)) return xr;
        blk_proc = slots[0];
    }
    const KorbEnumerator *e = SELF_ENUM;
    slots[0] = e->source; slots[1] = blk_proc;
    const uint32_t oldn = (SELF_ENUM->ops == KORB_NIL) ? 0 : VAL2ARY(SELF_ENUM->ops)->len;   /* raw generator → nil ops */
    slots[2] = UNWRAP(korb_ary_new(c, slots + 3, oldn + 1));   /* clone ops */
    korb_ref nops = KORB_REF_AT(&slots[2]);
    for (uint32_t i = 0; i < oldn; i++) CHECK(korb_ary_push_val(c, slots + 3, nops, korb_ary_ptr(VAL2ARY(SELF_ENUM->ops))[i]));
    /* new pair [op_sym, proc] */
    slots[3] = ID2SYM(korb_intern(c->vm, op, (uint32_t)strlen(op)));
    slots[4] = slots[1];                                          /* blk_proc */
    korb_value pair = UNWRAP(korb_ary_new(c, slots + 5, 2));
    slots[5] = pair;
    korb_ref pr = KORB_REF_AT(&slots[5]);
    CHECK(korb_ary_push_val(c, slots + 6, pr, slots[3]));
    CHECK(korb_ary_push_val(c, slots + 6, pr, slots[4]));
    CHECK(korb_ary_push_val(c, slots + 6, nops, KORB_REF_GET(pr)));
    bool dst_inf;
    KorbEnumerator *ne = korb_alloc(c, slots + 6, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    const korb_value nsz = korb_lazy_size(op, SELF_ENUM->size, SELF_ENUM->size_inf, slots[4], &dst_inf);   /* after the alloc: a Bignum size moves */
    ne->mode = SELF_ENUM->mode; ne->lazy = SELF_ENUM->lazy;
    korb_klass_word_sync(c, (korb_value)(uintptr_t)ne);
    ne->size_inf = dst_inf;
    ne->size = nsz;
    if (!KORB_STRING_P(SELF_ENUM->desc)) ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->desc, SELF_ENUM->desc);   /* the shown source */
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->source, slots[0]);
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->ops, KORB_REF_GET(nops));
    if (UNLIKELY(nsz == KORB_NIL && !dst_inf && korb_lazy_size_kept(op))) {
        slots[6] = (korb_value)ne;                               /* the source's #size is asked on #size (lazy_size): [source, op, count] */
        slots[7] = UNWRAP(korb_ary_new(c, slots + 7, 3));
        CHECK(korb_ary_push_val(c, slots + 8, KORB_REF_AT(&slots[7]), KORB_REF_GET(self)));
        CHECK(korb_ary_push_val(c, slots + 8, KORB_REF_AT(&slots[7]), slots[3]));
        CHECK(korb_ary_push_val(c, slots + 8, KORB_REF_AT(&slots[7]), slots[4]));
        ARO_STORE(c, VAL2ENUM(slots[6]), (korb_value *)(uintptr_t)&VAL2ENUM(slots[6])->size_proc, slots[7]);
        return RESULT_OK(slots[6]);
    }
    return RESULT_OK((korb_value)ne);
}
/* Like korb_lazy_chain but the op pair carries two payload values (e.g. grep's
 * [op_sym, pattern, block_proc]) instead of a single proc. */
static RESULT korb_lazy_chain2(CTX *c, korb_value *slots, korb_ref self, const char *op, korb_value v1, korb_value v2) {
    const KorbEnumerator *e = SELF_ENUM;
    slots[0] = e->source; slots[1] = v1; slots[2] = v2;
    const uint32_t oldn = (SELF_ENUM->ops == KORB_NIL) ? 0 : VAL2ARY(SELF_ENUM->ops)->len;
    slots[3] = UNWRAP(korb_ary_new(c, slots + 4, oldn + 1));   /* clone ops */
    korb_ref nops = KORB_REF_AT(&slots[3]);
    for (uint32_t i = 0; i < oldn; i++) CHECK(korb_ary_push_val(c, slots + 4, nops, korb_ary_ptr(VAL2ARY(SELF_ENUM->ops))[i]));
    slots[4] = ID2SYM(korb_intern(c->vm, op, (uint32_t)strlen(op)));   /* op_sym */
    korb_value pair = UNWRAP(korb_ary_new(c, slots + 5, 3));
    slots[5] = pair;
    korb_ref pr = KORB_REF_AT(&slots[5]);
    CHECK(korb_ary_push_val(c, slots + 6, pr, slots[4]));      /* op_sym */
    CHECK(korb_ary_push_val(c, slots + 6, pr, slots[1]));      /* pattern */
    CHECK(korb_ary_push_val(c, slots + 6, pr, slots[2]));      /* block proc (or nil) */
    CHECK(korb_ary_push_val(c, slots + 6, nops, KORB_REF_GET(pr)));
    KorbEnumerator *ne = korb_alloc(c, slots + 6, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    ne->mode = SELF_ENUM->mode; ne->lazy = SELF_ENUM->lazy;
    korb_klass_word_sync(c, (korb_value)(uintptr_t)ne);
    ne->size = KORB_NIL;                                          /* grep/grep_v: size unknown */
    if (!KORB_STRING_P(SELF_ENUM->desc)) ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->desc, SELF_ENUM->desc);
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->source, slots[0]);
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->ops, KORB_REF_GET(nops));
    return RESULT_OK((korb_value)ne);
}
/* pattern === val via a real dispatch (Regexp/Class/Range/Proc/user #===), so a
 * grep with a Proc or custom pattern behaves correctly (korb_case_eq can't call
 * a Proc).  pat/val staged + rooted; *m = truthiness of the result. */
static RESULT korb_grep_eqq(CTX *c, korb_value *slots, korb_value pat, korb_value val, bool *m) {
    slots[0] = pat; slots[1] = val;
    RESULT r = korb_send(c, slots + 2, c->vm->mid_eqq, 0, 1);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    *m = KORB_TRUTHY(r.value);
    return RESULT_OK(KORB_NIL);
}
/* call proc.call(v) — proc/v staged + rooted. */
static RESULT korb_call1(CTX *c, korb_value *slots, korb_value proc, korb_value v) {
    slots[0] = proc; slots[1] = v;
    return korb_send(c, slots + 2, korb_intern_lit(c->vm, "call", 4), 0, 1);
}
/* call proc.call(v1, v2) — proc + 2 args staged + rooted. */
static RESULT korb_call2(CTX *c, korb_value *slots, korb_value proc, korb_value v1, korb_value v2) {
    slots[0] = proc; slots[1] = v1; slots[2] = v2;
    return korb_send(c, slots + 3, korb_intern_lit(c->vm, "call", 4), 0, 2);
}
/* call proc.call(*ary[0, n]) — the caller keeps `ary` rooted, and nothing here
 * allocates before the values are staged, so the raw KorbArray stays valid. */
static RESULT korb_call_spread(CTX *c, korb_value *slots, korb_value proc, korb_value ary, uint32_t n) {
    slots[0] = proc;
    const KorbArray *const a = VAL2ARY(ary);
    for (uint32_t i = 0; i < n; i++) slots[1 + i] = korb_ary_ptr(a)[i];
    return korb_send(c, slots + 1 + n, korb_intern_lit(c->vm, "call", 4), 0, n);
}
/* Ops whose block CRuby calls with a multi-yield's raw values (so a
 * 1-parameter block sees the first one); the rest get the gathered Array. */
static bool korb_lazy_op_raw_values(const char *opn) {
    return !strcmp(opn, "map") || !strcmp(opn, "collect") || !strcmp(opn, "filter_map")
        || !strcmp(opn, "flat_map") || !strcmp(opn, "collect_concat")
        || !strcmp(opn, "take_while") || !strcmp(opn, "drop_while");
}
/* Apply the lazy `ops` chain to slots[voff] (value; transformed in place by
 * map/filter_map).  slots[voff+1]=ops, slots[voff+2]=op_state (per-op Fixnum
 * counters, mutated).  *keep = value survives; *term = a take/take_while bound
 * hit (stop the drive).  ops/op_state are re-read from their slots after every
 * proc dispatch (GC-safe).  Uses slots[voff+3..] as scratch. */
static RESULT korb_lazy_apply(CTX *c, korb_value *slots, uint32_t voff, uint32_t src_ac, uint32_t start, bool *keep, bool *term) {
    *keep = true; *term = false;
    const uint32_t n = VAL2ARY(slots[voff + 1])->len;
    for (uint32_t oi = start; oi < n; oi++) {
        const KorbArray *pair = VAL2ARY(korb_ary_ptr(VAL2ARY(slots[voff + 1]))[oi]);
        const char *const opn = korb_lazy_canon(korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(pair)[0])));
        if (!strcmp(opn, "drop")) {                             /* skip the first N */
            const korb_sword_t s = FIX2LONG(korb_ary_ptr(VAL2ARY(slots[voff + 2]))[oi]);
            if (s > 0) { korb_ary_store_at(c, slots[voff + 2], oi, LONG2FIX(s - 1)); *keep = false; return RESULT_OK(KORB_NIL); }
            continue;
        }
        if (!strcmp(opn, "take")) {                             /* keep the first N, then terminate */
            const korb_sword_t s = FIX2LONG(korb_ary_ptr(VAL2ARY(slots[voff + 2]))[oi]);
            if (s <= 0) {
                /* A finished drive can resume after this op. A negative index carries an earlier stop. */
                const korb_sword_t next = (korb_sword_t)oi + 1;
                const korb_value resume = LONG2FIX(*term ? -next : next);
                *keep = false;
                *term = true;
                return RESULT_OK(resume);
            }
            korb_ary_store_at(c, slots[voff + 2], oi, LONG2FIX(s - 1));
            if (s == 1) *term = true;                           /* the N-th value: emit it, then stop the source */
            continue;
        }
        if (!strcmp(opn, "compact")) { if (slots[voff] == KORB_NIL) { *keep = false; return RESULT_OK(KORB_NIL); } continue; }
        if (!strcmp(opn, "grep") || !strcmp(opn, "grep_v")) {   /* pattern === value (grep_v: NOT), optional block maps the match */
            const bool want = (opn[4] == '\0');                 /* "grep" wants a match; "grep_v" wants none */
            bool m; RESULT mr = korb_grep_eqq(c, slots + voff + 3, korb_ary_ptr(pair)[1], slots[voff], &m);
            if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
            if (m != want) { *keep = false; return RESULT_OK(KORB_NIL); }
            const KorbArray *pair2 = VAL2ARY(korb_ary_ptr(VAL2ARY(slots[voff + 1]))[oi]);   /* re-read: === may have GC'd */
            if (pair2->len >= 3 && korb_ary_ptr(pair2)[2] != KORB_NIL) {   /* block: transform the kept value */
                slots[voff + 3] = korb_ary_ptr(pair2)[2];        /* proc (rooted before the dispatch) */
                RESULT cr = korb_call1(c, slots + voff + 4, slots[voff + 3], slots[voff]);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                slots[voff] = cr.value;
            }
            continue;
        }
        if (!strcmp(opn, "with_index")) {                       /* value → [value, idx], or block(value, idx) */
            const korb_sword_t idx = FIX2LONG(korb_ary_ptr(VAL2ARY(slots[voff + 2]))[oi]);
            korb_ary_store_at(c, slots[voff + 2], oi, LONG2FIX(idx + 1));
            slots[voff + 3] = (pair->len >= 3) ? korb_ary_ptr(pair)[2] : KORB_NIL;   /* proc (rooted: the call GCs) */
            if (slots[voff + 3] != KORB_NIL) {
                /* Lazy#with_index runs the block for its side effect only — the
                 * element that flows on is the ORIGINAL one (CRuby). */
                RESULT wr = korb_call2(c, slots + voff + 4, slots[voff + 3], slots[voff], LONG2FIX(idx));
                if (UNLIKELY(wr.state != KORB_NORMAL)) return wr;
            } else {
                slots[voff + 3] = UNWRAP(korb_ary_new(c, slots + voff + 4, 2));
                CHECK(korb_ary_push_val(c, slots + voff + 4, KORB_REF_AT(&slots[voff + 3]), slots[voff]));
                CHECK(korb_ary_push_val(c, slots + voff + 4, KORB_REF_AT(&slots[voff + 3]), LONG2FIX(idx)));
                slots[voff] = slots[voff + 3];
            }
            continue;
        }
        if (!strcmp(opn, "uniq")) {                             /* dedup by value (or block result); op_state[oi] holds a seen-Hash */
            slots[voff + 3] = slots[voff];                      /* key = value */
            if (korb_ary_ptr(pair)[1] != KORB_NIL) {             /* uniq(&block): key = block.call(value) */
                slots[voff + 4] = korb_ary_ptr(pair)[1];
                RESULT ur = korb_call1(c, slots + voff + 5, slots[voff + 4], slots[voff]);
                if (UNLIKELY(ur.state != KORB_NORMAL)) return ur;
                slots[voff + 3] = ur.value;
            }
            slots[voff + 4] = korb_ary_ptr(VAL2ARY(slots[voff + 2]))[oi];   /* this op's seen-Hash */
            if (korb_hash_find(VAL2HASH(slots[voff + 4]), slots[voff + 3]) >= 0) { *keep = false; return RESULT_OK(KORB_NIL); }
            CHECK(korb_hash_set(c, slots + voff + 5, KORB_REF_AT(&slots[voff + 4]), KORB_REF_AT(&slots[voff + 3]), KORB_TRUE));
            continue;
        }
        /* block ops: proc.call(value) — slots[voff] held across the dispatch (rooted).
         * Only the head op still sees the source's raw values; from there on the
         * chain carries one value (same as CRuby's stage-to-stage yielding). */
        slots[voff + 3] = korb_ary_ptr(pair)[1];                /* proc */
        /* a packed pair (Lazy#with_index's) is raw values as well, at any stage */
        const bool packed = korb_enum_el_multi(slots[voff]) && VAL2ARY(slots[voff])->len <= 8;
        const bool raw = korb_lazy_op_raw_values(opn) && ((oi == 0 && src_ac > 1) || packed);
        RESULT cr = raw ? korb_call_spread(c, slots + voff + 4, slots[voff + 3], slots[voff], packed ? VAL2ARY(slots[voff])->len : src_ac)
                        : korb_call1(c, slots + voff + 4, slots[voff + 3], slots[voff]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        const korb_value rv = cr.value;
        if (!strcmp(opn, "select") || !strcmp(opn, "filter")) { if (!KORB_TRUTHY(rv)) { *keep = false; return RESULT_OK(KORB_NIL); } }
        else if (!strcmp(opn, "reject")) { if (KORB_TRUTHY(rv)) { *keep = false; return RESULT_OK(KORB_NIL); } }
        else if (!strcmp(opn, "map") || !strcmp(opn, "collect")) { slots[voff] = rv; }
        else if (!strcmp(opn, "filter_map")) { if (!KORB_TRUTHY(rv)) { *keep = false; return RESULT_OK(KORB_NIL); } slots[voff] = rv; }
        else if (!strcmp(opn, "take_while")) { if (!KORB_TRUTHY(rv)) { *keep = false; *term = true; return RESULT_OK(KORB_NIL); } }
        else if (!strcmp(opn, "drop_while")) {
            if (FIX2LONG(korb_ary_ptr(VAL2ARY(slots[voff + 2]))[oi])) {   /* still dropping */
                if (KORB_TRUTHY(rv)) { *keep = false; return RESULT_OK(KORB_NIL); }
                korb_ary_store_at(c, slots[voff + 2], oi, LONG2FIX(0));
            }
        }
    }
    return RESULT_OK(KORB_NIL);
}
/* Feed one candidate `value` through the source enum's op chain starting at
 * `start_oi`, pushing surviving values to `res` (bounded by `limit`).  flat_map
 * fans out: each element of an Array block-result re-enters ops[oi+1..] via a
 * recursive call — the only op that produces 0..N outputs per input.  Shared
 * state: op_state[] (take/drop counters), `seen` (per-op uniq Hash array).
 * slots[0] holds the current value; slots[1+] is op scratch. */
/* When a lazy chain is iterated with a block (Enumerator::Lazy#each) the values
 * are streamed to that block instead of being collected — that is what lets an
 * infinite source terminate on `break`. */
struct korb_lazy_sink { NODE *block; korb_value *def_env; korb_value *cself; RESULT out; bool broke; };

static RESULT korb_lazy_run(CTX *c, korb_value *slots, korb_ref self, korb_value value, uint32_t start_oi,
                            korb_sword_t *op_state, korb_ref seen, korb_ref res, korb_sword_t limit,
                            korb_sword_t *produced, bool *term, struct korb_lazy_sink *sink) {
    char cstack_probe;
    if (UNLIKELY(&cstack_probe < c->cstack_limit)) return korb_raise(c, slots, KORB_E_SYSSTACK, 0, "stack level too deep");
    slots[0] = value;                                          /* candidate (rooted) */
    for (uint32_t oi = start_oi; ; oi++) {
        const KorbArray *ops = VAL2ARY(SELF_ENUM->ops);        /* re-read: op dispatch GCs */
        if (oi >= ops->len) break;
        const KorbArray *pair = VAL2ARY(korb_ary_ptr(ops)[oi]);
        const char *const opn = korb_lazy_canon(korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(pair)[0])));
        if (!strcmp(opn, "drop")) { if (oi < 64 && op_state[oi] > 0) { op_state[oi]--; return RESULT_OK(KORB_NIL); } continue; }
        if (!strcmp(opn, "take")) {                            /* the N-th value finishes the chain, then the source stops */
            if (oi >= 64 || op_state[oi] <= 0) { *term = true; return RESULT_OK(KORB_NIL); }
            if (--op_state[oi] == 0) *term = true;             /* no N+1-th value through the earlier ops (CRuby) */
            continue;
        }
        if (!strcmp(opn, "compact")) { if (slots[0] == KORB_NIL) return RESULT_OK(KORB_NIL); continue; }
        if (!strcmp(opn, "grep") || !strcmp(opn, "grep_v")) {
            const bool gwant = (opn[4] == '\0');
            bool gm; RESULT gmr = korb_grep_eqq(c, slots + 1, korb_ary_ptr(pair)[1], slots[0], &gm);
            if (UNLIKELY(gmr.state != KORB_NORMAL)) return gmr;
            if (gm != gwant) return RESULT_OK(KORB_NIL);
            const KorbArray *gpair = VAL2ARY(korb_ary_ptr(VAL2ARY(SELF_ENUM->ops))[oi]);   /* re-read after GC */
            if (gpair->len >= 3 && korb_ary_ptr(gpair)[2] != KORB_NIL) {
                slots[1] = korb_ary_ptr(gpair)[2];
                RESULT gr = korb_call1(c, slots + 2, slots[1], slots[0]);
                if (UNLIKELY(gr.state != KORB_NORMAL)) return gr;
                slots[0] = gr.value;
            }
            continue;
        }
        if (!strcmp(opn, "uniq")) {
            slots[1] = slots[0];                               /* dedup key */
            if (korb_ary_ptr(pair)[1] != KORB_NIL) {
                slots[2] = korb_ary_ptr(pair)[1];
                RESULT ur = korb_call1(c, slots + 3, slots[2], slots[0]);
                if (UNLIKELY(ur.state != KORB_NORMAL)) return ur;
                slots[1] = ur.value;
            }
            slots[2] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(seen)))[oi];
            if (korb_hash_find(VAL2HASH(slots[2]), slots[1]) >= 0) return RESULT_OK(KORB_NIL);
            CHECK(korb_hash_set(c, slots + 3, KORB_REF_AT(&slots[2]), KORB_REF_AT(&slots[1]), KORB_TRUE));
            continue;
        }
        if (!strcmp(opn, "with_index")) {                     /* value → [value, idx] (no block) or block(value, idx) */
            const korb_sword_t idx = (oi < 64) ? op_state[oi]++ : 0;
            const korb_value blk = (pair->len >= 3) ? korb_ary_ptr(pair)[2] : KORB_NIL;
            if (blk != KORB_NIL) {
                slots[1] = blk;                               /* block is a side effect; the value passes through */
                RESULT wr = korb_call2(c, slots + 2, slots[1], slots[0], LONG2FIX(idx));
                if (UNLIKELY(wr.state != KORB_NORMAL)) return wr;
            } else {
                slots[1] = LONG2FIX(idx);
                korb_value p = UNWRAP(korb_ary_new(c, slots + 2, 2));   /* [value, idx] */
                slots[2] = p;
                CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
                CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
                slots[0] = slots[2];
            }
            continue;
        }
        if (!strcmp(opn, "flat_map") || !strcmp(opn, "collect_concat")) {
            slots[1] = korb_ary_ptr(pair)[1];                  /* proc */
            RESULT fr = korb_call1(c, slots + 2, slots[1], slots[0]);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            slots[1] = fr.value;                              /* block result (rooted) */
            /* CRuby also decomposes anything answering both #force and #each
             * (i.e. another lazy enumerator).  koruby registers #force on
             * Enumerator itself, so an Enumerator must additionally be lazy —
             * a plain one stays a single value, as in CRuby.  The decomposition
             * materializes, so an *infinite* inner lazy is not supported. */
            if (!KORB_ARRAY_P(slots[1]) && AROH_IS_GC_OBJECT(slots[1]) &&
                (KORB_ENUM_P(slots[1]) ? VAL2ENUM(slots[1])->lazy
                                       : (korb_responds_to(c, slots[1], korb_intern_lit(c->vm, "force", 5)) &&
                                          korb_responds_to(c, slots[1], korb_intern_lit(c->vm, "each", 4))))) {
                slots[2] = slots[1];
                RESULT ir = korb_send(c, slots + 3, korb_intern_lit(c->vm, "force", 5), 0, 0);
                if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                if (KORB_ARRAY_P(ir.value)) slots[1] = ir.value;
            }
            if (!KORB_ARRAY_P(slots[1]) && KORB_OBJECT_P(slots[1]) &&   /* CRuby's rb_check_array_type: #to_ary */
                korb_responds_to(c, slots[1], korb_intern_lit(c->vm, "to_ary", 6))) {
                slots[2] = slots[1];
                RESULT ar = korb_send(c, slots + 3, korb_intern_lit(c->vm, "to_ary", 6), 0, 0);
                if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
                if (KORB_ARRAY_P(ar.value)) slots[1] = ar.value;
            }
            if (KORB_ARRAY_P(slots[1])) {                     /* Array → flatten one level: each elem re-enters ops[oi+1..] */
                const bool outer_term = *term;                /* an earlier take's last value: still fanned out in full */
                *term = false;
                for (uint32_t k = 0; !*term && k < VAL2ARY(slots[1])->len; k++) {   /* re-read len/elem each iter (recursion GCs) */
                    RESULT r = korb_lazy_run(c, slots + 2, self, korb_ary_ptr(VAL2ARY(slots[1]))[k], oi + 1, op_state, seen, res, limit, produced, term, sink);
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                }
                *term = *term || outer_term;
                return RESULT_OK(KORB_NIL);                   /* fanout handled here; don't push slots[0] */
            }
            slots[0] = slots[1];                              /* non-Array → a single value; continue downstream */
            continue;
        }
        /* block ops (select/reject/map/filter_map/take_while/drop_while) */
        slots[1] = korb_ary_ptr(pair)[1];
        const bool packed = korb_enum_el_multi(slots[0]) && VAL2ARY(slots[0])->len <= 8 && korb_lazy_op_raw_values(opn);   /* see korb_lazy_apply */
        RESULT cr = packed ? korb_call_spread(c, slots + 2, slots[1], slots[0], VAL2ARY(slots[0])->len)
                           : korb_call1(c, slots + 2, slots[1], slots[0]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        const korb_value rv = cr.value;
        if (!strcmp(opn, "select") || !strcmp(opn, "filter")) { if (!KORB_TRUTHY(rv)) return RESULT_OK(KORB_NIL); }
        else if (!strcmp(opn, "reject")) { if (KORB_TRUTHY(rv)) return RESULT_OK(KORB_NIL); }
        else if (!strcmp(opn, "map") || !strcmp(opn, "collect")) { slots[0] = rv; }
        else if (!strcmp(opn, "filter_map")) { if (!KORB_TRUTHY(rv)) return RESULT_OK(KORB_NIL); slots[0] = rv; }
        else if (!strcmp(opn, "take_while")) { if (!KORB_TRUTHY(rv)) { *term = true; return RESULT_OK(KORB_NIL); } }
        else if (!strcmp(opn, "drop_while")) { if (oi < 64 && op_state[oi]) { if (KORB_TRUTHY(rv)) return RESULT_OK(KORB_NIL); op_state[oi] = 0; } }
    }
    if (sink) {                                              /* stream to the block (none: drop the value) */
        if (sink->block == NULL) goto produced;
        slots[1] = slots[0];
        RESULT br = korb_block_yield(c, slots + 2, sink->block, sink->def_env, &slots[1], 1, sink->cself);
        if (UNLIKELY(br.state != KORB_NORMAL)) { sink->out = br; sink->broke = true; *term = true; return RESULT_OK(KORB_NIL); }
    } else {
        CHECK(korb_ary_push_val(c, slots + 1, res, slots[0]));    /* survived all ops → keep */
    }
  produced:
    (*produced)++;
    if (limit >= 0 && *produced >= limit) *term = true;
    return RESULT_OK(KORB_NIL);
}
/* Drive a lazy/cycle enum: produce values, apply ops, push up to `limit` (or all
 * if limit<0) into a fresh Array.  `self` rooted.  `sink` (non-null) yields each
 * instead of collecting (for lazy#each). */
static RESULT korb_enum_gen_run(CTX *c, korb_value *slots, korb_ref self, korb_sword_t limit);   /* fwd */
/* The op chain has a take(0): nothing is wanted from the source. */
static bool korb_lazy_take0_p(CTX *c, const korb_value ops) {
    if (!KORB_ARRAY_P(ops)) return false;
    const KorbArray *const oa = VAL2ARY(ops);
    for (uint32_t oi = 0; oi < oa->len; oi++) {
        const KorbArray *const pr = VAL2ARY(korb_ary_ptr(oa)[oi]);
        if (!strcmp(korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(pr)[0])), "take") && korb_ary_ptr(pr)[1] == LONG2FIX(0))
            return true;
    }
    return false;
}
static RESULT korb_lazy_drive_sink(CTX *c, korb_value *slots, korb_ref self, korb_sword_t limit, struct korb_lazy_sink *sink) {
    /* A `take(0)` (or first(0)) wants nothing, so the source must not run at
     * all — CRuby never enters the generator. */
    if (korb_lazy_take0_p(c, SELF_ENUM->ops)) return korb_ary_new(c, slots, 0);
    if (SELF_ENUM->mode == 3) return korb_enum_gen_run(c, slots, self, limit);   /* (lazy) generator */
    slots[0] = UNWRAP(korb_ary_new(c, slots, limit > 0 ? (uint32_t)limit : 8));
    korb_ref res = KORB_REF_AT(&slots[0]);                     /* result (rooted) */
    const uint8_t mode = SELF_ENUM->mode;
    /* per-op state for stateful ops: drop/take counter, drop_while "still dropping"
     * flag.  Indexed by op position; bounded so we can use a C-stack array. */
    korb_sword_t op_state[64];
    bool has_terminator = false;   /* a take/take_while op bounds an otherwise-infinite source */
    /* slots[1] = a per-op seen-hash array for `uniq` (a Hash at each uniq op's
     * index, nil elsewhere) — rooted below the working cursor.  The candidate
     * value lives in slots[2]; op scratch is slots[3+]. */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 2, 0));
    korb_ref seen = KORB_REF_AT(&slots[1]);
    { const KorbArray *ops0 = VAL2ARY(SELF_ENUM->ops);
      uint32_t nop = ops0->len < 64 ? ops0->len : 64;
      for (uint32_t oi = 0; oi < nop; oi++) {
          const KorbArray *pair = VAL2ARY(korb_ary_ptr(VAL2ARY(SELF_ENUM->ops))[oi]);   /* re-read: hash_new GCs */
          const char *opn = korb_lazy_canon(korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(pair)[0])));
          if (!strcmp(opn, "drop") || !strcmp(opn, "take")) op_state[oi] = FIX2LONG(korb_ary_ptr(pair)[1]);
          else if (!strcmp(opn, "with_index")) op_state[oi] = FIX2LONG(korb_ary_ptr(pair)[1]);   /* running index (starts at the offset) */
          else if (!strcmp(opn, "drop_while")) op_state[oi] = 1;            /* 1 = still dropping */
          else op_state[oi] = 0;
          if (!strcmp(opn, "take") || !strcmp(opn, "take_while")) has_terminator = true;
          if (!strcmp(opn, "uniq")) { slots[2] = UNWRAP(korb_hash_new(c, slots + 3, 8)); CHECK(korb_ary_push_val(c, slots + 3, seen, slots[2])); }
          else CHECK(korb_ary_push_val(c, slots + 3, seen, KORB_NIL));
      } }
    korb_sword_t produced = 0;
    bool term = false;   /* a take/take_while bound (or the limit) was hit → stop the source */
    /* Feed one source value through the op chain; flat_map fanout + all state is
     * handled by korb_lazy_run.  Candidate + op scratch live at slots[2+]. */
    #define LAZY_FEED(cand_expr) do {                                                      \
        RESULT _r = korb_lazy_run(c, slots + 2, self, (cand_expr), 0, op_state, seen, res, limit, &produced, &term, sink); \
        if (UNLIKELY(_r.state != KORB_NORMAL)) return _r;                                  \
        if (term) goto lazy_done;                                                          \
    } while (0)

    if (mode == 2) {                                            /* cycle: repeat the array */
        const korb_value src = SELF_ENUM->source;
        if (!KORB_ARRAY_P(src) || VAL2ARY(src)->len == 0) goto lazy_done;
        if (limit < 0 && sink == NULL && !has_terminator) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "cycle without a count");
        while (limit < 0 || produced < limit) {                  /* a block (sink) or take bounds it: runs until it breaks */
            uint32_t n = VAL2ARY(SELF_ENUM->source)->len;
            for (uint32_t i = 0; i < n && (limit < 0 || produced < limit); i++) LAZY_FEED(korb_ary_ptr(VAL2ARY(SELF_ENUM->source))[i]);
        }
    } else {                                                    /* lazy */
        const korb_value src = SELF_ENUM->source;
        if (KORB_RANGE_P(src)) {
            korb_value bv = VAL2RANGE(src)->rbegin, ev = VAL2RANGE(src)->rend;
            const bool excl = VAL2RANGE(src)->exclude_end != 0;
            if (!FIXNUM_P(bv)) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "lazy over a non-integer range");
            korb_sword_t i = FIX2LONG(bv);
            const bool inf = (ev == KORB_NIL) || (KORB_FLOAT_P(ev) && (isnan(korb_float_val(ev)) || korb_float_val(ev) == INFINITY));   /* nil or Float::INFINITY → unbounded */
            korb_sword_t end = 0;
            if (KORB_FLOAT_P(ev) && !inf) {   /* a finite Float end: i < 2.0 is i < ceil, i <= 2.5 is i <= floor */
                double d = excl ? ceil(korb_float_val(ev)) : floor(korb_float_val(ev));
                d = d > 4.0e18 ? 4.0e18 : d < -4.0e18 ? -4.0e18 : d;
                end = (korb_sword_t)d;
            } else if (!inf) end = FIX2LONG(ev);
            for (;; i++) {
                if (!inf) { if (excl ? (i >= end) : (i > end)) break; }
                else if (limit < 0 && !has_terminator && sink == NULL) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "lazy.force on an infinite range");
                LAZY_FEED(LONG2FIX(i));
            }
        } else if (KORB_ARRAY_P(src)) {
            /* the length is read every step: the op blocks may change the array (Array#each) */
            for (uint32_t i = 0; i < VAL2ARY(SELF_ENUM->source)->len; i++) LAZY_FEED(korb_ary_ptr(VAL2ARY(SELF_ENUM->source))[i]);
        }
    }
  lazy_done:
    #undef LAZY_FEED
    if (sink && sink->broke) return sink->out;               /* the block broke / raised */
    return RESULT_OK(KORB_REF_GET(res));
}
static RESULT korb_lazy_drive(CTX *c, korb_value *slots, korb_ref self, korb_sword_t limit) {
    return korb_lazy_drive_sink(c, slots, self, limit, NULL);
}
/* A Lazy appends the op; a plain (non-lazy) cycle runs the op eagerly now.  Its
 * result is never complete, so unless take_while bounds it, only the block's
 * break / raise ends the run (CRuby loops): the values are dropped meanwhile. */
static RESULT korb_lazy_chain_or_run(CTX *c, korb_value *slots, korb_ref self, const char *op, korb_value blk_proc) {
    if (SELF_ENUM->lazy) return korb_lazy_chain(c, slots, self, op, blk_proc);
    const bool block_only_exit = KORB_PROC_P(blk_proc) && strcmp(op, "take_while") != 0;
    slots[0] = UNWRAP(korb_lazy_chain(c, slots + 1, self, op, blk_proc));
    if (!block_only_exit) return korb_lazy_drive(c, slots + 1, KORB_REF_AT(&slots[0]), -1);
    struct korb_lazy_sink drop = { NULL, NULL, NULL, RESULT_OK(KORB_NIL), false };
    return korb_lazy_drive_sink(c, slots + 1, KORB_REF_AT(&slots[0]), -1, &drop);
}

static bool korb_fprint_user_inspect(CTX *c, korb_value *slots, FILE *fp, korb_value v);   /* fwd (korb_runtime.c) */
/* The name an alias was CALLED under, for the inspect desc: a C method running under a C frame whose receiver is recv
 * and whose name is a known alias of `meth`.  Cold (Enumerator creation only); an unframed call keeps `meth`. */
const char *korb_enum_called_name(const CTX *c, const korb_value recv, const char *const meth) {
    static const char *const al[][2] = {
        {"select", "filter"}, {"select", "find_all"}, {"map", "collect"}, {"flat_map", "collect_concat"}, {"select!", "filter!"},
        {"map!", "collect!"}, {"each", "each_pair"}, {"find", "detect"}, {"index", "find_index"}, {"find_index", "index"},
    };
    const korb_value fl = c->cfunc_link;
    if (fl == 0) return meth;
    const korb_value *const base = korb_flink_ptr(fl);
    const korb_value id = korb_id_get(base);
    if ((id & 7u) != KORB_FID_CFUNC || base[-1] != recv) return meth;
    const struct korb_method *const m = (const struct korb_method *)(uintptr_t)(id & ~(korb_value)7u);
    const char *const nm = korb_sym_name(c->vm, m->mid);
    for (size_t i = 0; i < sizeof al / sizeof al[0]; i++)
        if (!strcmp(al[i][0], meth) && !strcmp(al[i][1], nm)) return al[i][1];
    return meth;
}
/* build the inspect desc "#<Enumerator: RECV:meth(args)>" (no koruby alloc during print). */
static RESULT korb_enum_desc_fmt(CTX *c, korb_value *slots, korb_value recv, const char *meth, korb_slice args);
static RESULT korb_enum_desc_args(CTX *c, korb_value *slots, korb_value recv, const char *meth, korb_slice args) {
    meth = korb_enum_called_name(c, recv, meth);
    if (KORB_SLICE_LEN(args) == 0 && KORB_OBJECT_P(recv)) {   /* the receiver's #inspect (Struct etc.) runs at Enumerator#inspect, not here (CRuby) */
        slots[0] = recv;
        slots[1] = ID2SYM(korb_intern(c->vm, meth, (uint32_t)strlen(meth)));
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 3));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), ID2SYM(korb_intern_lit(c->vm, "__enum_desc", 11))));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        return RESULT_OK(slots[2]);
    }
    return korb_enum_desc_fmt(c, slots, recv, meth, args);
}
static RESULT korb_enum_desc_fmt(CTX *c, korb_value *slots, korb_value recv, const char *meth, korb_slice args) {
    char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
    if (ms) {
        const uint32_t n = KORB_SLICE_LEN(args);
        fputs("#<Enumerator: ", ms); if (n != 0 || !KORB_OBJECT_P(recv) || !korb_fprint_user_inspect(c, slots, ms, recv)) korb_fprint_inspect(c, ms, recv);   /* no args: slots is free scratch, so an object's (Struct's) #inspect runs */
        fprintf(ms, ":%s", meth);
        /* a last non-empty Hash with only Symbol keys prints as keywords (CRuby's append_method_args) */
        const korb_value last = n ? KORB_SLICE_GET(args, n - 1) : KORB_NIL;
        bool kw = KORB_HASH_P(last) && VAL2HASH(last)->len > 0;
        for (uint32_t j = 0; kw && j < VAL2HASH(last)->len; j++) kw = SYMBOL_P(korb_hash_pairs(VAL2HASH(last))[2 * j]);
        for (uint32_t i = 0; i < n - (kw ? 1u : 0u); i++) {
            fputs(i ? ", " : "(", ms);
            korb_fprint_inspect(c, ms, KORB_SLICE_GET(args, i));
        }
        for (uint32_t j = 0; kw && j < VAL2HASH(last)->len; j++) {
            fputs(j || n > 1 ? ", " : "(", ms);
            const uint32_t id = SYM2ID(korb_hash_pairs(VAL2HASH(last))[2 * j]);
            fwrite(korb_sym_name(c->vm, id), 1, c->vm->sym_lens[id], ms);   /* the bare name, unquoted (CRuby) */
            fputs(": ", ms);
            korb_fprint_to_s(c, ms, korb_hash_pairs(VAL2HASH(last))[2 * j + 1]);   /* a keyword's value prints with #to_s (CRuby's %"PRIsVALUE") */
        }
        if (n) fputc(')', ms);
        fputc('>', ms);
        fclose(ms);
    }
    RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
    free(buf);
    return r;
}
static RESULT korb_enum_desc(CTX *c, korb_value *slots, korb_value recv, const char *meth) {
    return korb_enum_desc_args(c, slots, recv, meth, KORB_SLICE_MAKE(NULL, 0));
}
static RESULT korb_m_enum_to_a(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode != 0) return korb_lazy_drive(c, slots, self, -1);   /* lazy: force (finite only) */
    return RESULT_OK(SELF_ENUM->values);
}
/* to_a(*args) / entries / force with arguments: Enumerable's, i.e. each(*args).to_a */
__attribute__((cold, noinline)) static RESULT korb_m_enum_to_a_args(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    const KorbEnumerator *const e = SELF_ENUM;
    if (e->mode == 0)                                   /* a builtin's own each takes no arguments (CRuby hands them to it) */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", n);
    if (e->lazy) {
        if ((e->head.flags & KORB_FL_HAS_IVARS) &&   /* Array / Hash / Range#lazy base: marked by the prelude, its #each takes no arguments */
            KORB_TRUTHY(korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__lazy_builtin", 15)))))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", n);
        /* Lazy: only a bare `enum.lazy` hands them on to enum's each */
        const bool bare = (e->ops == KORB_NIL || (KORB_ARRAY_P(e->ops) && VAL2ARY(e->ops)->len == 0)) &&
                          (e->head.flags & KORB_FL_HAS_IVARS);
        const korb_value origin = bare ? korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "__lazy_origin", 13))) : KORB_NIL;
        if (!KORB_ENUM_P(origin)) return korb_m_enum_to_a(c, slots, self, a);
        slots[0] = origin;
        for (uint32_t i = 0; i < n; i++) slots[1 + i] = KORB_SLICE_GET(a, i);
        return korb_send(c, slots + 1 + n, korb_intern_lit(c->vm, "to_a", 4), 0, n);
    }
    slots[0] = KORB_REF_GET(self);
    for (uint32_t i = 0; i < n; i++) slots[1 + i] = KORB_SLICE_GET(a, i);
    slots[0] = UNWRAP(korb_send(c, slots + 1 + n, korb_intern_lit(c->vm, "each", 4), 0, n));
    return korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_a", 4), 0, 0);
}
/* Enumerator#to_a: a new Array each call (the buffer itself would let `e.to_a << x` change e), and a packed
 * multi-value pair is a new plain Array, as rb_enum_values_pack makes one — the marked one stays inside */
static RESULT korb_m_enum_to_a_m(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) != 0)) return korb_m_enum_to_a_args(c, slots, self, a);
    slots[0] = UNWRAP(korb_m_enum_to_a(c, slots, self, a));
    if (SELF_ENUM->mode != 0 || !KORB_ARRAY_P(slots[0])) return RESULT_OK(slots[0]);   /* lazy: already a fresh Array */
    const uint32_t n = VAL2ARY(slots[0])->len;
    korb_ref dst = KORB_REF_AT(&slots[1]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 2, n));
    for (uint32_t i = 0; i < n && i < VAL2ARY(slots[0])->len; i++) {
        slots[2] = korb_ary_ptr(VAL2ARY(slots[0]))[i];
        if (UNLIKELY(korb_enum_el_multi(slots[2]))) {
            const uint32_t m = VAL2ARY(slots[2])->len;
            slots[3] = UNWRAP(korb_ary_new(c, slots + 4, m));
            for (uint32_t k = 0; k < m && k < VAL2ARY(slots[2])->len; k++)
                CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), korb_ary_ptr(VAL2ARY(slots[2]))[k]));
            slots[2] = slots[3];
        }
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Enumerator#__set_size(n) — the size a block-less builtin knows for its own
 * enumerator (Object#__to_enum_sized).  Returns self so it can tail a to_enum. */
static RESULT korb_m_enum_set_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    KorbEnumerator *const e = SELF_ENUM;
    const korb_value n = KORB_SLICE_GET(a, 0);
    if (KORB_BIGNUM_P(n)) ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->size_proc, n);   /* the size slot is not a GC edge (Enumerator#size) */
    else ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->size, n);
    e->size_unknown = 0;
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_enum_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    const KorbEnumerator *const e = SELF_ENUM;
    if (e->size_inf) {   /* infinite source (endless / Float::INFINITY range) */
        /* Hand back the Float::INFINITY object itself: heap Floats are not
         * interned, so a fresh one would fail the #equal? the specs make. */
        const korb_value inf = korb_const_get(c->vm, korb_intern_lit(c->vm, "INFINITY", 8));
        if (KORB_FLOAT_P(inf) && isinf(korb_float_val(inf))) return RESULT_OK(inf);
        return korb_float_new(c, slots, (double)INFINITY);
    }
    if (e->size_proc != KORB_NIL) {                                             /* a callable size — call it fresh each time */
        if (KORB_BIGNUM_P(e->size_proc)) return RESULT_OK(e->size_proc);       /* Enumerator.new(1 << 70) (the size slot is not a GC edge) */
        if (KORB_ARRAY_P(e->size_proc)) {                                       /* a lazy op over a source whose size is asked (korb_lazy_chain) */
            slots[0] = e->size_proc;
            slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[0];
            const korb_value psz = UNWRAP(korb_send(c, slots + 2, korb_intern_lit(c->vm, "size", 4), 0, 0));
            const korb_value *const d = korb_ary_ptr(VAL2ARY(slots[0]));
            bool inf;
            const korb_value r = korb_lazy_size(korb_sym_name(c->vm, SYM2ID(d[1])), psz, false, d[2], &inf);
            if (!inf) return RESULT_OK(r);
            const korb_value fi = korb_const_get(c->vm, korb_intern_lit(c->vm, "INFINITY", 8));
            return KORB_FLOAT_P(fi) ? RESULT_OK(fi) : korb_float_new(c, slots, (double)INFINITY);
        }
        slots[0] = e->size_proc;
        return korb_send(c, slots + 1, korb_intern_lit(c->vm, "call", 4), 0, 0);
    }
    if (FIXNUM_P(e->size) || KORB_FLOAT_P(e->size) || KORB_BIGNUM_P(e->size)) return RESULT_OK(e->size);   /* explicit size (Enumerator.new(size)/to_enum, a Bignum range's) or Infinity */
    /* generator (mode 3) / lazy / cycle have no materialized `values`; CRuby
     * returns nil when the size is unknown (no size given to Enumerator.new). */
    if (e->mode != 0 || e->size_unknown || !KORB_ARRAY_P(e->values)) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX(VAL2ARY(e->values)->len));
}
static void korb_fwrite_inspected(CTX *const c, FILE *const fp, const korb_value s);   /* fwd */
/* a lazy's shown source through its own #inspect (a custom Enumerable's, a to_enum's) */
static RESULT korb_lazy_fprint_shown(CTX *c, korb_value *slots, FILE *ms, const korb_value v) {
    slots[0] = v;
    const RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0, NULL, NULL, NULL);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (KORB_STRING_P(r.value)) korb_fwrite_inspected(c, ms, r.value);
    else korb_fprint_inspect(c, ms, slots[0]);
    return RESULT_OK(KORB_NIL);
}
/* the innermost level of a lazy's #inspect: "#<Lazy: src>", or "#<Lazy: recv:op(args)>" for a prelude op */
static RESULT korb_lazy_fprint_base(CTX *c, korb_value *slots, FILE *ms, const char *nm, const korb_ref self) {
    fprintf(ms, "#<%s: ", nm);
    const korb_value d = SELF_ENUM->desc;
    if (KORB_ARRAY_P(d) && VAL2ARY(d)->len >= 3 && korb_ary_ptr(VAL2ARY(d))[0] == ID2SYM(korb_intern_lit(c->vm, "__lazy_op", 9)) &&
        SYMBOL_P(korb_ary_ptr(VAL2ARY(d))[2])) {
        CHECK(korb_lazy_fprint_shown(c, slots, ms, korb_ary_ptr(VAL2ARY(d))[1]));
        fprintf(ms, ":%s", korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(VAL2ARY(SELF_ENUM->desc))[2])));   /* re-read: #inspect ran */
        for (uint32_t i = 3; i < VAL2ARY(SELF_ENUM->desc)->len; i++) {
            fputs(i == 3 ? "(" : ", ", ms);
            CHECK(korb_lazy_fprint_shown(c, slots, ms, korb_ary_ptr(VAL2ARY(SELF_ENUM->desc))[i]));
        }
        if (VAL2ARY(SELF_ENUM->desc)->len > 3) fputc(')', ms);
    }
    else if (d != KORB_NIL) CHECK(korb_lazy_fprint_shown(c, slots, ms, d));
    else korb_fprint_inspect(c, ms, SELF_ENUM->source);
    fputc('>', ms);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_enum_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    korb_value d = SELF_ENUM->desc;
    if (KORB_STRING_P(d)) return RESULT_OK(d);
    if (!SELF_ENUM->lazy && KORB_ARRAY_P(d) && VAL2ARY(d)->len == 3 && korb_ary_ptr(VAL2ARY(d))[0] == ID2SYM(korb_intern_lit(c->vm, "__enum_desc", 11))) {
        const char *const mn = korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(VAL2ARY(d))[2]));
        return korb_enum_desc_fmt(c, slots, korb_ary_ptr(VAL2ARY(d))[1], mn, KORB_SLICE_MAKE(NULL, 0));
    }
    char nm[192];                                     /* the real class: Enumerator::Lazy prints as itself */
    korb_class_qname_into(c, korb_dispatch_class(c, KORB_REF_GET(self)), nm, sizeof nm);
    char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
    RESULT err = RESULT_OK(KORB_NIL);
    if (ms) {
        /* Enumerator.allocate without #initialize has no source at all */
        if (SELF_ENUM->values == KORB_NIL && SELF_ENUM->source == KORB_NIL) fprintf(ms, "#<%s: uninitialized>", nm);
        else if (SELF_ENUM->mode == 3 && !SELF_ENUM->lazy && KORB_PROC_P(SELF_ENUM->source))
            /* Enumerator.new { |y| … }: CRuby wraps the block in an
             * Enumerator::Generator and names the enumerator after it. */
            fprintf(ms, "#<%s: #<Enumerator::Generator:0x%016zx>:each>", nm, korb_inspect_addr(c, SELF_ENUM->source));
        else if (SELF_ENUM->lazy && KORB_ARRAY_P(SELF_ENUM->ops) && VAL2ARY(SELF_ENUM->ops)->len > 0) {
            /* a lazy chain: each op wraps the one before it, "#<Enumerator::Lazy: #<…: 1..10>:map>" (CRuby) */
            const uint32_t nops = VAL2ARY(SELF_ENUM->ops)->len;
            for (uint32_t i = 0; i < nops; i++) fprintf(ms, "#<%s: ", nm);
            err = korb_lazy_fprint_base(c, slots, ms, nm, self);
            for (uint32_t i = 0; i < nops; i++) {           /* re-read each time: an #inspect runs Ruby (GC moves) */
                const korb_value ov = SELF_ENUM->ops;
                const korb_value pr = KORB_ARRAY_P(ov) && i < VAL2ARY(ov)->len ? korb_ary_ptr(VAL2ARY(ov))[i] : KORB_NIL;
                if (!KORB_ARRAY_P(pr) || VAL2ARY(pr)->len < 2 || !SYMBOL_P(korb_ary_ptr(VAL2ARY(pr))[0])) { fputc('>', ms); continue; }
                const char *const op = korb_sym_name(c->vm, SYM2ID(korb_ary_ptr(VAL2ARY(pr))[0]));
                const korb_value arg = korb_ary_ptr(VAL2ARY(pr))[1];
                fprintf(ms, ":%s", op);
                const bool shown = !strcmp(op, "take") || !strcmp(op, "drop") || !strcmp(op, "grep") ||
                                   !strcmp(op, "grep_v") || !strcmp(op, "with_index");
                if (shown && !KORB_PROC_P(arg)) { fputc('(', ms); korb_fprint_inspect(c, ms, arg); fputc(')', ms); }
                fputc('>', ms);
            }
        }
        else if (SELF_ENUM->lazy && SELF_ENUM->desc != KORB_NIL) {   /* the receiver of #lazy */
            err = korb_lazy_fprint_base(c, slots, ms, nm, self);
        }
        else if (SELF_ENUM->source != KORB_NIL) { fprintf(ms, "#<%s: ", nm); korb_fprint_inspect(c, ms, SELF_ENUM->source); fputc('>', ms); }
        else fprintf(ms, "#<%s>", nm);
        fclose(ms);
    }
    if (UNLIKELY(err.state != KORB_NORMAL)) { free(buf); return err; }
    RESULT r = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
    free(buf);
    return r;
}
/* each: yield every materialized value; with no block, return self. */
static RESULT korb_m_enum_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    if (block == NULL) return RESULT_OK(KORB_REF_GET(self));
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode == 3) {  /* generator: stream (break/StopIteration safe on infinite sources) */
        if (korb_lazy_take0_p(c, SELF_ENUM->ops))        /* take(0): the generator never runs */
            return RESULT_OK(KORB_NIL);
        RESULT r = korb_enum_gen_each_stream(c, slots, self, block, def_env, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        /* the source's each value; a lazy chain answers nil (CRuby) */
        if (SELF_ENUM->lazy && KORB_ARRAY_P(SELF_ENUM->ops) && VAL2ARY(SELF_ENUM->ops)->len) return RESULT_OK(KORB_NIL);
        return r;
    }
    if (SELF_ENUM->mode != 0) {                       /* lazy/cycle: stream each value to the block */
        struct korb_lazy_sink sink = { block, def_env, cself, RESULT_OK(KORB_NIL), false };
        RESULT vr = korb_lazy_drive_sink(c, slots, self, -1, &sink);
        if (UNLIKELY(vr.state != KORB_NORMAL)) return vr;
        if (SELF_ENUM->mode == 1)                     /* CRuby: a chain answers nil, a bare `src.lazy` its source */
            return RESULT_OK(VAL2ARY(SELF_ENUM->ops)->len ? KORB_NIL : SELF_ENUM->source);
        return RESULT_OK(KORB_REF_GET(self));
    }
    const uint8_t op = SELF_ENUM->op;
    if (op == 5 || op == 6) {                         /* map: the block results; each-like: the receiver */
        korb_ref dst = SLOTS_PUSH(slots, op == 5 ? UNWRAP(korb_ary_new(c, slots, 4)) : KORB_NIL);
        for (uint32_t i = 0; ; i++) {
            const KorbArray *v = VAL2ARY(SELF_ENUM->values);
            if (i >= v->len) break;
            slots[0] = korb_ary_ptr(v)[i];
            const RESULT r = korb_enum_yield_el(c, slots + 1, block, def_env, cself, slots[0]);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (op == 5) CHECK(korb_ary_push_val(c, slots + 1, dst, r.value));
        }
        return RESULT_OK(op == 5 ? KORB_REF_GET(dst) : SELF_ENUM->source);
    }
    if (op != 0) {                                    /* select/reject/flat_map enum: re-drive the op, collect results */
        korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
        for (uint32_t i = 0; ; i++) {
            const KorbArray *v = VAL2ARY(SELF_ENUM->values);
            if (i >= v->len) break;
            slots[0] = korb_ary_ptr(v)[i];            /* slots advanced by SLOTS_PUSH; dst is below */
            RESULT r = (op == 3) ? korb_enum_yield_el(c, slots + 1, block, def_env, cself, slots[0])
                                 : korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);   /* flat_map spreads; select/reject/find gather */
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (op == 3) {                            /* flat_map: flatten the block result one level */
                slots[1] = r.value;
                if (KORB_ARRAY_P(slots[1])) {
                    korb_ref fr = KORB_REF_AT(&slots[1]);
                    for (uint32_t k = 0; k < VAL2ARY(KORB_REF_GET(fr))->len; k++)
                        CHECK(korb_ary_push_val(c, slots + 2, dst, korb_ary_ptr(VAL2ARY(KORB_REF_GET(fr)))[k]));
                } else {
                    CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
                }
            }
            else if (op == 4) { if (KORB_TRUTHY(r.value)) return RESULT_OK(slots[0]); }   /* find/detect: first match, early-stop */
            else if (KORB_TRUTHY(r.value) == (op == 1)) CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        }
        return (op == 4) ? RESULT_OK(KORB_NIL) : RESULT_OK(KORB_REF_GET(dst));   /* find: nil if no match */
    }
    if (!KORB_ARRAY_P(SELF_ENUM->values)) return RESULT_OK(KORB_REF_GET(self));   /* allocate'd but uninitialized → empty */
    for (uint32_t i = 0; ; i++) {
        const KorbArray *v = VAL2ARY(SELF_ENUM->values);
        if (i >= v->len) break;
        slots[0] = korb_ary_ptr(v)[i];
        RESULT r = korb_enum_yield_el(c, slots + 1, block, def_env, cself, slots[0]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* Enumerator#initialize([size]) { |yielder| ... } — set up a deferred generator
 * on an allocate'd enumerator.  koruby's Enumerator.new is special-cased in
 * korb_send_impl, so this is reached via `allocate` + send(:initialize) or a
 * subclass's generic .new.  (The size argument is accepted but not stored.) */
static RESULT korb_m_enum_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    const korb_value ev = KORB_REF_GET(self);
    /* blockless first (rb_block_proc, before the arity check): `Enumerator.new(1, :upto, 3)` never reaches
     * allocate's enumerator, so the type test would mask it. */
    if (UNLIKELY(block == NULL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to create Proc object without a block");
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (UNLIKELY(!KORB_ENUM_P(ev))) return korb_raise(c, slots, KORB_E_TYPE, 0, "not an enumerator");
    KORB_CHECK_FROZEN(c, slots, ev);
    slots[0] = ev;                                          /* root across make_proc alloc */
    slots[1] = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_NIL;   /* declared #size */
    CHECK(korb_enum_size_arg(c, slots + 2, &slots[1]));
    const korb_value proc = UNWRAP(korb_block_to_proc(c, slots + 2, block, def_env, cself));
    KorbEnumerator *const e = VAL2ENUM(slots[0]);           /* re-derive: make_proc may have moved it */
    e->mode = 3; e->cursor = 0;
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->source, proc);
    /* Enumerator.new(size) { } — an Integer/Float::INFINITY is stored directly,
     * anything callable is kept and asked at #size time. */
    const korb_value sz = slots[1];
    if (FIXNUM_P(sz)) e->size = sz;
    else if (KORB_FLOAT_P(sz) && isinf(korb_float_val(sz)) && korb_float_val(sz) > 0) e->size_inf = 1;
    else if (KORB_BIGNUM_P(sz) || (sz != KORB_NIL && korb_responds_to_coerce(c, slots + 2, sz, korb_intern_lit(c->vm, "call", 4))))
        ARO_STORE(c, VAL2ENUM(slots[0]), (korb_value *)(uintptr_t)&VAL2ENUM(slots[0])->size_proc, slots[1]);
    return RESULT_OK(slots[0]);
}
/* map: collect block results over the materialized values; no block → self. */
static RESULT korb_lazy_gen_new(CTX *c, korb_value *slots, korb_value proc, bool src_inf);   /* fwd */
/* x.lazy — a lazy enumerator over x (Array/Range), or self if already lazy. */
static RESULT korb_lazy_gen_new(CTX *c, korb_value *slots, korb_value proc, bool src_inf);
/* a to_enum generator's lazy remembers the enumerator, so force(*args) can drive
 * the receiver's method with them (Enumerable#to_a(*args)) */
__attribute__((cold, noinline)) static RESULT korb_lazy_gen_origin(CTX *c, korb_value *slots, korb_ref self) {
    const bool si = VAL2ENUM(KORB_REF_GET(self))->size_inf;
    slots[1] = VAL2ENUM(KORB_REF_GET(self))->source;
    slots[0] = UNWRAP(korb_lazy_gen_new(c, slots + 2, slots[1], si));
    ARO_STORE(c, VAL2ENUM(slots[0]), (korb_value *)(uintptr_t)&VAL2ENUM(slots[0])->desc, KORB_REF_GET(self));
    CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(c->vm, "__lazy_origin", 13)), KORB_REF_GET(self)));
    return RESULT_OK(slots[0]);
}
static RESULT korb_lazy_shown(CTX *c, const RESULT r, const korb_ref self) {   /* #inspect names the receiver of #lazy */
    if (LIKELY(r.state == KORB_NORMAL) && KORB_ENUM_P(r.value))
        ARO_STORE(c, VAL2ENUM(r.value), (korb_value *)(uintptr_t)&VAL2ENUM(r.value)->desc, KORB_REF_GET(self));
    return r;
}
/* a Lazy over self's source and op chain (ops are never mutated in place, so they are shared) */
static RESULT korb_lazy_wrap(CTX *c, korb_value *slots, const korb_ref self) {
    KorbEnumerator *const ne = korb_alloc(c, slots, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    const KorbEnumerator *const se = SELF_ENUM;                 /* after the alloc: it may have moved */
    ne->mode = se->mode; ne->op = se->op; ne->lazy = 1;
    korb_klass_word_sync(c, (korb_value)(uintptr_t)ne);
    ne->size_inf = se->size_inf; ne->size_unknown = se->size_unknown;
    ne->size = se->size;
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->values, se->values);
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->source, se->source);
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->ops, se->ops);
    ARO_STORE(c, ne, (korb_value *)(uintptr_t)&ne->size_proc, se->size_proc);
    return RESULT_OK((korb_value)ne);
}
static RESULT korb_m_to_lazy(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value v = KORB_REF_GET(self);
    if (KORB_ENUM_P(v)) {
        const uint8_t m = VAL2ENUM(v)->mode;
        if (VAL2ENUM(v)->lazy) return RESULT_OK(v);
        if (m == 2) return korb_lazy_shown(c, korb_lazy_wrap(c, slots, self), self);   /* cycle: the same source and chain, as a Lazy */
        if (m == 3) {                                            /* generator → lazy generator (carry infinite size) */
            if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_IVARS)) return korb_lazy_gen_origin(c, slots, self);
            const bool si = VAL2ENUM(v)->size_inf; slots[0] = VAL2ENUM(v)->source;
            return korb_lazy_shown(c, korb_lazy_gen_new(c, slots + 1, slots[0], si), self);
        }
    }
    if (KORB_HASH_P(v)) {                                        /* lazy over the [k,v] pairs (the driver iterates Arrays) */
        slots[0] = v;
        RESULT ta = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_a", 4), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(ta.state != KORB_NORMAL)) return ta;
        slots[0] = ta.value;
        return korb_lazy_shown(c, korb_lazy_new(c, slots + 1, slots[0], 1), self);
    }
    if (KORB_RANGE_P(v) && (!FIXNUM_P(VAL2RANGE(v)->rbegin) || !(VAL2RANGE(v)->rend == KORB_NIL || FIXNUM_P(VAL2RANGE(v)->rend) || KORB_FLOAT_P(VAL2RANGE(v)->rend)) || (!KORB_PLAIN_BUILTIN(v) && !korb_range_each_own_p(c, self)))) {   /* String / #succ range, or an overridden #each: stream Range#each */
        slots[0] = v;
        return korb_lazy_shown(c, korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "__lazy_each", 11), 0, 0, NULL, NULL, NULL), self);
    }
    slots[0] = (KORB_ENUM_P(v)) ? VAL2ENUM(v)->values : v;       /* eager enum → its values */
    const RESULT r = korb_lazy_new(c, slots + 1, slots[0], 1);
    return KORB_ENUM_P(KORB_REF_GET(self)) ? korb_lazy_shown(c, r, self) : r;
}
/* Enumerable#lazy (prelude): the custom receiver is what #inspect shows */
static RESULT korb_m_lazy_show(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    const korb_value v = KORB_REF_GET(self);
    if (KORB_ENUM_P(v) && VAL2ENUM(v)->lazy)
        ARO_STORE(c, VAL2ENUM(v), (korb_value *)(uintptr_t)&VAL2ENUM(v)->desc, KORB_SLICE_GET(a, 0));
    return RESULT_OK(v);
}
/* gen.lazy → a lazy generator (mode 4): the block proc as `source` + an empty
 * `ops` chain, driven incrementally (bounded) by the ops-aware yielder — so
 * `select`/`map`/... on an infinite generator stay deferred. */
static RESULT korb_lazy_gen_new(CTX *c, korb_value *slots, korb_value proc, bool src_inf) {
    slots[0] = proc;
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 4));           /* empty ops */
    KorbEnumerator *e = korb_alloc(c, slots + 2, sizeof(KorbEnumerator), KORB_OBJ_ENUMERATOR);
    e->mode = 3; e->lazy = 1;
    korb_klass_word_sync(c, (korb_value)(uintptr_t)e);
    e->size_inf = src_inf;                                       /* infinite source (e.g. loop.lazy) */
    e->size = KORB_NIL;                                          /* generator: size unknown unless set by Lazy.new(obj, size) */
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->source, slots[0]);
    ARO_STORE(c, e, (korb_value *)(uintptr_t)&e->ops, slots[1]);
    return RESULT_OK((korb_value)e);
}
/* For a plain (mode-3) generator: run it to the end (finite only) into a mode-0 Enumerator of its values in
 * slots[0], and point *selfp at it (callers then use slots + 1).  The generator is left as it is, so its next
 * cursor and a later run (which reads the source again) are untouched, as in CRuby. */
static RESULT korb_enum_snap_gen(CTX *c, korb_value *slots, korb_ref *const selfp) {
    RESULT vr = korb_enum_gen_run(c, slots + 1, *selfp, -1);   /* infinite → hang, as expected */
    if (UNLIKELY(vr.state != KORB_NORMAL)) return vr;
    const RESULT er = korb_enum_new(c, slots + 1, vr.value, KORB_NIL);
    if (UNLIKELY(er.state != KORB_NORMAL)) return er;
    slots[0] = er.value;
    *selfp = KORB_REF_AT(&slots[0]);
    return RESULT_OK(KORB_NIL);
}
/* A lazy chain op (select/map/reject/filter_map/take_while): on a lazy enum (1),
 * cycle (2) or lazy generator (4), reify the block to a Proc and append the op;
 * on a plain generator (3) materialize eagerly first, then collect like an eager
 * enum (0). */
static RESULT korb_range_via_enum(CTX *c, korb_value *slots, korb_ref self, const char *name, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd (range.c) */
/* a lambda / Method block (a Symbol's binds the same either way): its binding depends on how many values each yield had, which the materialized Array has lost */
static inline bool korb_blk_lambda_p(NODE *const block, korb_value *const def_env, korb_value *const cself) {
    return block != NULL && (def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC) && KORB_PROC_P(KORB_CSELF_VAL(cself)) &&
           VAL2PROC(KORB_CSELF_VAL(cself))->is_lambda && !korb_proc_symbol_p(VAL2PROC(KORB_CSELF_VAL(cself)));
}
static bool korb_enum_has_multi(const korb_value ary) {
    const KorbArray *const v = VAL2ARY(ary);
    for (uint32_t i = 0; i < v->len; i++) if (korb_enum_el_multi(korb_ary_ptr(v)[i])) return true;
    return false;
}
/* …so Enumerable's own method takes such a block, unless every value held is a single one (3.times: the C loop hands it over as it is) */
static bool korb_enum_lambda_via_p(const KorbEnumerator *const e, NODE *const block, korb_value *const def_env, korb_value *const cself) {
    return UNLIKELY(korb_blk_lambda_p(block, def_env, cself)) && (e->mode != 0 || e->lazy || korb_enum_has_multi(e->values));
}
static RESULT korb_lazy_op(CTX *c, korb_value *slots, korb_ref self, const char *op, bool is_map,
                           NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(block == NULL)) {
        if (SELF_ENUM->lazy)                                     /* CRuby: Lazy#select/map/... require a block */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to call lazy %s without a block", korb_lazy_canon(op));
        slots[0] = KORB_REF_GET(self);                          /* eager Enumerator → to_enum(:op) */
        slots[1] = ID2SYM(korb_intern(c->vm, op, (uint32_t)strlen(op)));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    if (!SELF_ENUM->lazy && korb_enum_lambda_via_p(SELF_ENUM, block, def_env, cself)) {
        const korb_sword_t ar = is_map ? korb_proc_arity_of(c, VAL2PROC(KORB_CSELF_VAL(cself))) : 0;
        if (is_map ? ar > 1 || ar < -2 : strcmp(op, "take_while") != 0)   /* map: Hash#each looks at the arity ({k: v}.each.map(&->(k, v) { })) */
            return korb_range_via_enum(c, slots, self, op, KORB_SLICE_MAKE(NULL, 0), block, def_env, cself);
    }
    if (SELF_ENUM->mode == 3 && !SELF_ENUM->lazy) {
        /* Stream the generator and apply the op per value: CRuby runs the block
         * INSIDE the source's yield, and the interleaving is observable when the
         * source keeps state between yields (rubocop-ast's NodePattern counts
         * captures across union branches that way).  Forcing first would run the
         * whole source before the first block call. */
        const int k = !strcmp(op, "map") || !strcmp(op, "collect")            ? 2
                    : !strcmp(op, "select") || !strcmp(op, "filter") || !strcmp(op, "find_all") ? 3
                    : !strcmp(op, "reject")                                   ? 4
                    : !strcmp(op, "filter_map")                               ? 5 : 0;
        if (k != 0) return korb_enum_gen_drive_block(c, slots, self, k, block, def_env, cself);
        RESULT fr = korb_enum_snap_gen(c, slots, &self); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        slots += 1;
    }
    if (SELF_ENUM->mode != 0) {                                  /* a Lazy defers (chain); a plain cycle runs it now */
        slots[0] = UNWRAP(korb_block_to_proc(c, slots, block, def_env, cself));
        if (SELF_ENUM->lazy) korb_lazy_stage_orphan(slots[0], def_env);
        return korb_lazy_chain_or_run(c, slots + 1, self, op, slots[0]);
    }
    slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2ARY(SELF_ENUM->values)->len));   /* eager */
    korb_ref dst = KORB_REF_AT(&slots[0]);
    const bool is_take_while = !strcmp(op, "take_while");
    const bool is_drop_while = !strcmp(op, "drop_while");
    bool dropping = is_drop_while;
    for (uint32_t i = 0; ; i++) {
        const KorbArray *v = VAL2ARY(SELF_ENUM->values);
        if (i >= v->len) break;
        slots[1] = korb_ary_ptr(v)[i];
        if (is_drop_while && !dropping) {                 /* past the prefix: no more block calls */
            CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
            continue;
        }
        /* map / filter_map SPREAD a multi-value element (a 1-param block sees the
         * first value); select / reject / take_while / drop_while GATHER it. */
        RESULT r = (is_map || !strcmp(op, "filter_map"))
                 ? korb_enum_yield_el(c, slots + 2, block, def_env, cself, slots[1])
                 : korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        const bool sel = (op[0] == 's' || op[0] == 'f');   /* select / filter / filter_map */
        if (is_map) CHECK(korb_ary_push_val(c, slots + 2, dst, r.value));
        else if (is_take_while) { if (!KORB_TRUTHY(r.value)) break; CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1])); }
        else if (is_drop_while) { if (KORB_TRUTHY(r.value)) continue; dropping = false; CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1])); }
        else if (!strcmp(op, "reject")) { if (!KORB_TRUTHY(r.value)) CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1])); }
        else if (!strcmp(op, "filter_map")) { if (KORB_TRUTHY(r.value)) CHECK(korb_ary_push_val(c, slots + 2, dst, r.value)); }
        else if (sel) { if (KORB_TRUTHY(r.value)) CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1])); }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_enum_select(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_lazy_op(c, slots, self, "select", false, block, def_env, cself);
}
/* the aliases: a Lazy chain shows the name it was called by (#inspect) */
static RESULT korb_m_enum_filter(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_lazy_op(c, slots, self, "filter", false, block, def_env, cself);
}
static RESULT korb_m_enum_find_all(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_lazy_op(c, slots, self, "find_all", false, block, def_env, cself);
}
/* Enumerator::Lazy#grep / #grep_v — on a lazy enum, chain the op (stays lazy, so
 * an infinite source + .first(n) never over-iterates); on an eager enum,
 * materialize and delegate to Array#grep.  `op` is "grep" or "grep_v". */
static RESULT korb_m_ary_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);      /* fwd (array_enum.c) */
static RESULT korb_m_ary_grep_v(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);    /* fwd */
static RESULT korb_enum_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, const char *op) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->lazy) {          /* lazy (1) / lazy-generator (4) → defer (chain) */
        slots[0] = KORB_SLICE_GET(a, 0);                        /* pattern */
        slots[1] = KORB_NIL;
        if (block != NULL) {                                     /* optional block transforms each match */
            slots[1] = UNWRAP(korb_block_to_proc(c, slots + 1, block, def_env, cself));
            korb_lazy_stage_orphan(slots[1], def_env);
        }
        return korb_lazy_chain2(c, slots + 2, self, op, slots[0], slots[1]);
    }
    if (korb_enum_lambda_via_p(SELF_ENUM, block, def_env, cself)) return korb_range_via_enum(c, slots, self, op, a, block, def_env, cself);
    RESULT av = korb_m_enum_to_a(c, slots, self, a);             /* eager (0/2/3): materialize + Array#grep */
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    return (op[4] == '\0' ? korb_m_ary_grep : korb_m_ary_grep_v)(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
static RESULT korb_m_enum_grep(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_enum_grep(c, slots, self, a, block, def_env, cself, "grep"); }
static RESULT korb_m_enum_grep_v(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_enum_grep(c, slots, self, a, block, def_env, cself, "grep_v"); }
/* Enumerator#uniq { } over values with multi-value yields: the key is the block's answer to the spread values (cold) */
__attribute__((noinline, cold)) static RESULT
korb_enum_uniq_multi(CTX *c, korb_value *slots, const korb_ref src, NODE *block, korb_value *def_env, korb_value *cself) {
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    slots[1] = UNWRAP(korb_hash_new(c, slots + 1, 8));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *const v = VAL2ARY(KORB_REF_GET(src));
        if (i >= v->len) break;
        slots[2] = korb_ary_ptr(v)[i];
        slots[3] = UNWRAP(korb_enum_yield_el(c, slots + 3, block, def_env, cself, slots[2]));
        const uint32_t seen = VAL2HASH(slots[1])->len;
        CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[3]), KORB_TRUE));   /* may send #hash / #eql? */
        if (VAL2HASH(slots[1])->len != seen) CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[0]), slots[2]));
    }
    return RESULT_OK(slots[0]);
}
/* Enumerator::Lazy#uniq — lazy: chain (a per-drive seen-Hash dedups, so an
 * infinite source stays productive); eager: delegate to Array#uniq. */
static RESULT korb_m_ary_uniq_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd (array_ext.c) */
static RESULT korb_m_enum_uniq(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->lazy) {          /* lazy → chain "uniq" (proc = block or nil) */
        slots[0] = KORB_NIL;
        if (block != NULL) {
            slots[0] = UNWRAP(korb_block_to_proc(c, slots, block, def_env, cself));
            korb_lazy_stage_orphan(slots[0], def_env);
        }
        return korb_lazy_chain(c, slots + 1, self, "uniq", slots[0]);
    }
    if (korb_enum_lambda_via_p(SELF_ENUM, block, def_env, cself)) return korb_range_via_enum(c, slots, self, "uniq", a, block, def_env, cself);
    RESULT av = korb_m_enum_to_a(c, slots, self, a);             /* eager */
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    if (block != NULL && UNLIKELY(korb_enum_has_multi(slots[0])))   /* a multi-value yield: the block gets the values spread */
        return korb_enum_uniq_multi(c, slots + 1, KORB_REF_AT(&slots[0]), block, def_env, cself);
    return korb_m_ary_uniq_b(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
/* Enumerator::Lazy#flat_map / #collect_concat — lazy: chain (korb_lazy_run fans
 * out an Array block result one level); eager: delegate to Array#flat_map. */
static RESULT korb_m_ary_flat_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself);   /* fwd */
static RESULT korb_flat_map_to_ary(CTX *c, korb_value *slots);   /* fwd (array_enum.c) */
/* Enumerator#flat_map over materialized values that include multi-value yields: re-yield each spread (cold) */
__attribute__((noinline, cold)) static RESULT
korb_enum_flat_map_multi(CTX *c, korb_value *slots, const korb_ref src, NODE *block, korb_value *def_env, korb_value *cself) {
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t i = 0; ; i++) {
        const KorbArray *const v = VAL2ARY(KORB_REF_GET(src));
        if (i >= v->len) break;
        slots[0] = korb_ary_ptr(v)[i];
        const RESULT r = korb_enum_yield_el(c, slots + 1, block, def_env, cself, slots[0]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[1] = r.value;
        CHECK(korb_flat_map_to_ary(c, slots + 2));
        if (KORB_ARRAY_P(slots[1])) {
            for (uint32_t k = 0; k < VAL2ARY(slots[1])->len; k++)
                CHECK(korb_ary_push_val(c, slots + 2, dst, korb_ary_ptr(VAL2ARY(slots[1]))[k]));
        } else {
            CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
        }
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_enum_flat_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(block == NULL)) {
        if (SELF_ENUM->lazy) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to call lazy flat_map without a block");
        slots[0] = KORB_REF_GET(self);                          /* eager Enumerator → to_enum(:flat_map) */
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "flat_map", 8));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    if (SELF_ENUM->lazy) {          /* lazy → chain */
        slots[0] = UNWRAP(korb_block_to_proc(c, slots, block, def_env, cself));
        korb_lazy_stage_orphan(slots[0], def_env);
        return korb_lazy_chain(c, slots + 1, self, "flat_map", slots[0]);
    }
    if (SELF_ENUM->mode == 2) {                                  /* plain cycle: eager, streamed (a break ends it) */
        slots[0] = UNWRAP(korb_block_to_proc(c, slots, block, def_env, cself));
        return korb_lazy_chain_or_run(c, slots + 1, self, "flat_map", slots[0]);
    }
    RESULT av = korb_m_enum_to_a(c, slots, self, a);             /* eager (0/3): materialize + Array#flat_map */
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    if (UNLIKELY(korb_enum_has_multi(slots[0])))                 /* a multi-value yield: the block gets the values spread */
        return korb_enum_flat_map_multi(c, slots + 1, KORB_REF_AT(&slots[0]), block, def_env, cself);
    return korb_m_ary_flat_map(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
static RESULT korb_m_enum_reject(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_lazy_op(c, slots, self, "reject", false, block, def_env, cself);
}
static RESULT korb_m_enum_filter_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_lazy_op(c, slots, self, "filter_map", false, block, def_env, cself);
}
static RESULT korb_m_enum_take_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (block != NULL && SELF_ENUM->mode == 3 && !SELF_ENUM->lazy)                 /* plain generator: eager, but self-bounded — stream + collect (infinite-safe) */
        return korb_enum_gen_drive_block(c, slots, self, 1, block, def_env, cself);
    return korb_lazy_op(c, slots, self, "take_while", false, block, def_env, cself);
}
static RESULT korb_m_enum_compact(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode == 3 && !SELF_ENUM->lazy) { CHECK(korb_enum_snap_gen(c, slots, &self)); slots += 1; }   /* plain generator: Enumerable#compact is eager */
    if (SELF_ENUM->mode != 0)
        return korb_lazy_chain_or_run(c, slots, self, "compact", KORB_NIL);   /* no-block: drop nils */
    /* eager Enumerator (Enumerable#compact): materialize the non-nil values into a new Array. */
    slots[0] = SELF_ENUM->values;                                      /* root source */
    RESULT ar = korb_ary_new(c, slots + 1, KORB_ARRAY_P(slots[0]) ? VAL2ARY(slots[0])->len : 0);
    if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
    slots[1] = ar.value;
    korb_ref dst = KORB_REF_AT(&slots[1]);
    if (KORB_ARRAY_P(slots[0]))
        for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i++) {
            const korb_value v = korb_ary_ptr(VAL2ARY(slots[0]))[i];
            if (v != KORB_NIL) CHECK(korb_ary_push_val(c, slots + 2, dst, v));
        }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_enum_drop_while(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_lazy_op(c, slots, self, "drop_while", false, block, def_env, cself);
}
/* lazy drop(n) / take(n): chain a counted op (lazy); eager → slice the values. */
static RESULT korb_lazy_count_op(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const char *op) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    korb_sword_t n; CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
    if (n < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "attempt to %s negative size", op);
    if (n > FIXNUM_MAX) n = FIXNUM_MAX;                  /* a count past a Fixnum (2**62 ..) is only "all of them": LONG2FIX would wrap */
    if (SELF_ENUM->mode == 3 && !SELF_ENUM->lazy) {      /* plain generator: take = bounded, drop = materialize */
        if (!strcmp(op, "take")) return korb_enum_gen_run(c, slots, self, n);
        RESULT fr = korb_enum_snap_gen(c, slots, &self); if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        slots += 1;
    }
    if (SELF_ENUM->mode == 2 && !SELF_ENUM->lazy && !strcmp(op, "take"))     /* cycle#take(n) is eager (only Lazy#take is deferred) */
        return korb_lazy_drive(c, slots, self, n);
    if (SELF_ENUM->mode != 0) { slots[0] = LONG2FIX(n); return korb_lazy_chain_or_run(c, slots + 1, self, op, slots[0]); }
    const bool is_take = !strcmp(op, "take");                    /* eager: slice values into a plain Array */
    const KorbArray *v = VAL2ARY(SELF_ENUM->values);
    const uint32_t len = v->len, lo = is_take ? 0 : (uint32_t)(n < (korb_sword_t)len ? n : len);
    const uint32_t hi = is_take ? (uint32_t)(n < (korb_sword_t)len ? n : len) : len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, hi - lo));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = lo; i < hi; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, korb_ary_ptr(VAL2ARY(SELF_ENUM->values))[i]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_enum_drop(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_lazy_count_op(c, slots, self, a, "drop"); }
static RESULT korb_m_enum_take_l(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_lazy_count_op(c, slots, self, a, "take"); }
/* Enumerator#first([n]) — lazy: drive up to n; eager: head of values. */
static RESULT korb_m_enum_first(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    const bool has_n = KORB_SLICE_LEN(a) >= 1;
    korb_sword_t n = 1;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (has_n) CHECK(korb_num2long(c, slots, KORB_SLICE_GET(a, 0), &n));
    if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "attempt to take negative size");
    if (UNLIKELY(n > (korb_sword_t)(INT64_MAX / (korb_sword_t)sizeof(korb_value))))   /* CRuby preallocates the result */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "array size too big");
    if (has_n && n == 0 && SELF_ENUM->mode != 0) return korb_ary_new(c, slots, 0);   /* first(0) pulls nothing (drive(0) would read one) */
    if (SELF_ENUM->mode != 0) {
        /* a generator's #first breaks on every value (first_i), first(n) only on the n-th (a kept block's later call) */
        RESULT d = (!has_n && SELF_ENUM->mode == 3 && !korb_lazy_take0_p(c, SELF_ENUM->ops))
                       ? korb_enum_gen_run_x(c, slots, self, 1, true) : korb_lazy_drive(c, slots, self, n < 0 ? 0 : n);
        if (UNLIKELY(d.state != KORB_NORMAL)) return d;
        if (!has_n) { const KorbArray *r = VAL2ARY(d.value); return RESULT_OK(r->len ? korb_ary_ptr(r)[0] : KORB_NIL); }
        return d;
    }
    const KorbArray *vals = VAL2ARY(SELF_ENUM->values);
    if (!has_n) return RESULT_OK(vals->len ? korb_ary_ptr(vals)[0] : KORB_NIL);
    uint32_t take = (n < 0) ? 0 : ((uint32_t)n < vals->len ? (uint32_t)n : vals->len);
    slots[0] = UNWRAP(korb_ary_new(c, slots, take));
    korb_ref res = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < take; i++) CHECK(korb_ary_push_val(c, slots + 1, res, korb_ary_ptr(VAL2ARY(SELF_ENUM->values))[i]));
    return RESULT_OK(KORB_REF_GET(res));
}

static RESULT korb_m_enum_map_as(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, const char *const nm) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode != 0) return korb_lazy_op(c, slots, self, nm, true, block, def_env, cself);
    (void)a;
    if (block == NULL) {                                        /* CRuby: a new Enumerator over this one, named map / collect */
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm)));
        return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
    }
    slots[0] = UNWRAP(korb_ary_new(c, slots, VAL2ARY(SELF_ENUM->values)->len));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *v = VAL2ARY(SELF_ENUM->values);
        if (i >= v->len) break;
        slots[1] = korb_ary_ptr(v)[i];
        RESULT r = korb_enum_yield_el(c, slots + 2, block, def_env, cself, slots[1]);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        CHECK(korb_ary_push_val(c, slots + 2, dst, r.value));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* with_index(off=0): yield (value, off+i).  With a block → mapped array;
 * without → a new Enumerator of [value, off+i] pairs. */
/* a 128-bit value as an Integer: a Fixnum, else a Bignum (hi * 2**64 + lo) */
static RESULT korb_int_from_i128(CTX *c, korb_value *slots, const __int128 v) {
    if (LIKELY(v >= FIXNUM_MIN && v <= FIXNUM_MAX)) return RESULT_OK(LONG2FIX((korb_sword_t)v));
    korb_mp_t z; korb_mp_init_set_si(z, (korb_mp_si_t)(v >> 64));
    korb_mp_mul_2exp(z, z, 64);
    korb_mp_add_ui(z, z, (korb_mp_ui_t)(uint64_t)v);
    const RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}
/* off + i as an Integer (with_index from an offset past 2**62) */
static RESULT korb_int_off_add(CTX *c, korb_value *slots, const korb_sword_t off, const uint64_t i) {
    return korb_int_from_i128(c, slots, (__int128)off + (__int128)i);
}
static RESULT korb_m_enum_with_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    korb_sword_t off = 0;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {   /* nil ≡ no argument (offset 0) */
        korb_value ov = KORB_SLICE_GET(a, 0);
        if (FIXNUM_P(ov)) off = FIX2LONG(ov);
        else {                                                            /* Float/#to_int coercion; String etc → TypeError */
            RESULT cr = korb_coerce_to_int(c, slots, &ov);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
            korb_to_index(ov, &off);   /* ov is now Integer/Float — extract (truncating Float) */
        }
    }
    if (SELF_ENUM->lazy) {          /* lazy (source or generator): chain "with_index" [offset, block] */
        const RESULT xr = korb_lazy_ext_check(c, slots, self);
        if (UNLIKELY(xr.state != KORB_NORMAL)) return xr;
        slots[0] = LONG2FIX(off);
        slots[1] = KORB_NIL;
        if (block != NULL) { slots[1] = UNWRAP(korb_block_to_proc(c, slots + 1, block, def_env, cself)); korb_lazy_stage_orphan(slots[1], def_env); }
        return korb_lazy_chain2(c, slots + 2, self, "with_index", slots[0], slots[1]);
    }
    /* Lazy#with_index pairs a PACKED value with the index (one yielded value),
     * while the plain Enumerator#with_index yields two — only the latter's pair
     * carries the multi mark. */
    const bool lazy_src = SELF_ENUM->lazy;
    /* lazy/cycle enums carry no materialized `values`; force them first (finite). */
    if (SELF_ENUM->mode != 0) { RESULT vr = korb_lazy_drive(c, slots, self, -1); if (UNLIKELY(vr.state != KORB_NORMAL)) return vr; slots[0] = vr.value; }
    else slots[0] = SELF_ENUM->values;
    korb_ref vals = KORB_REF_AT(&slots[0]);          /* materialized values (rooted) */
    const uint8_t opc = SELF_ENUM->op;
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, VAL2ARY(KORB_REF_GET(vals))->len));
    korb_ref dst = KORB_REF_AT(&slots[1]);
    for (uint32_t i = 0; ; i++) {
        const KorbArray *v = VAL2ARY(KORB_REF_GET(vals));
        if (i >= v->len) break;
        slots[2] = korb_ary_ptr(v)[i];
        if (block != NULL) {
            const korb_value idx = UNWRAP(korb_int_off_add(c, slots + 3, off, i));   /* may allocate: before reading slots[2] */
            RESULT r = korb_block_yield2(c, slots + 3, block, def_env, slots[2], idx, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (opc == 0 || opc == 5) CHECK(korb_ary_push_val(c, slots + 3, dst, r.value));   /* map/each: collect block result */
            else if (opc == 6) { }                                               /* each-like: the receiver, below */
            else if (opc == 3) {                                                 /* flat_map: flatten the block result one level */
                slots[3] = r.value;
                if (KORB_ARRAY_P(slots[3])) {
                    korb_ref fr = KORB_REF_AT(&slots[3]);
                    for (uint32_t k = 0; k < VAL2ARY(KORB_REF_GET(fr))->len; k++)
                        CHECK(korb_ary_push_val(c, slots + 4, dst, korb_ary_ptr(VAL2ARY(KORB_REF_GET(fr)))[k]));
                } else {
                    CHECK(korb_ary_push_val(c, slots + 4, dst, slots[3]));
                }
            }
            else if (opc == 4) { if (KORB_TRUTHY(r.value)) return RESULT_OK(slots[2]); }   /* find/detect: return the first match, early-stop */
            else if (KORB_TRUTHY(r.value) == (opc == 1)) CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));   /* select/reject: keep value */
        } else {                                       /* build [value, idx] pair */
            slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 2));
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
            slots[4] = UNWRAP(korb_int_off_add(c, slots + 4, off, i));
            CHECK(korb_ary_push_val(c, slots + 5, KORB_REF_AT(&slots[3]), slots[4]));
            if (!lazy_src) korb_enum_mark_multi(slots[3]);  /* [value, idx] keeps its arity (not for Lazy) */
            CHECK(korb_ary_push_val(c, slots + 4, dst, slots[3]));
        }
    }
    if (block != NULL && opc == 4) return RESULT_OK(KORB_NIL);   /* find with no match */
    if (block != NULL && opc == 6) return RESULT_OK(SELF_ENUM->source);
    if (block == NULL) {
        const RESULT er = korb_enum_new(c, slots + 2, KORB_REF_GET(dst), KORB_NIL);
        return opc == 6 ? korb_enum_each_like(c, er, SELF_ENUM->source) : er;   /* `.each {}` on it returns what the source's each does */
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
/* with_object(o): yield (value, o) for each; return o. */
static RESULT korb_m_enum_with_object(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    korb_kwargs_unmark(KORB_SLICE_GET(a, 0));             /* positional: yielded with every element */
    /* Materialize the receiver into a rooted array we can iterate over:
       - eager (0): `values` already holds the array
       - generator (3): force in place, then read `values`
       - lazy/cycle/lazy-gen (1/2/4): drive to a finite array (infinite → NotImplementedError).
       A lazy enum has no materialized `values` field, so reading it would deref garbage. */
    if (SELF_ENUM->mode == 3 && !SELF_ENUM->lazy) { CHECK(korb_enum_snap_gen(c, slots, &self)); slots += 1; }
    if (SELF_ENUM->mode != 0) {
        RESULT dv = korb_lazy_drive(c, slots, self, -1);
        if (UNLIKELY(dv.state != KORB_NORMAL)) return dv;
        slots[0] = dv.value;
    } else {
        slots[0] = SELF_ENUM->values;
    }
    korb_ref vals = KORB_REF_AT(&slots[0]);       /* rooted: re-read after every may-GC call */
    if (UNLIKELY(block == NULL)) {                     /* no block → Enumerator over [elem, obj] pairs */
        slots[1] = KORB_SLICE_GET(a, 0);             /* obj (rooted) */
        const uint32_t n = VAL2ARY(KORB_REF_GET(vals))->len;
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, n));   /* pairs (rooted) */
        korb_ref dst = KORB_REF_AT(&slots[2]);
        for (uint32_t i = 0; i < n; i++) {
            slots[3] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(vals)))[i];   /* elem (rooted) */
            slots[4] = UNWRAP(korb_ary_new(c, slots + 4, 2));        /* [elem, obj] */
            korb_ref pr = KORB_REF_AT(&slots[4]);
            CHECK(korb_ary_push_val(c, slots + 5, pr, slots[3]));
            CHECK(korb_ary_push_val(c, slots + 5, pr, slots[1]));
            korb_enum_mark_multi(KORB_REF_GET(pr));                 /* the pair keeps its arity */
            CHECK(korb_ary_push_val(c, slots + 5, dst, KORB_REF_GET(pr)));
        }
        slots[3] = UNWRAP(korb_enum_desc(c, slots + 3, KORB_REF_GET(self), "with_object"));
        return korb_enum_new(c, slots + 4, KORB_REF_GET(dst), slots[3]);
    }
    slots[1] = KORB_SLICE_GET(a, 0);                  /* the memo object (rooted) */
    for (uint32_t i = 0; ; i++) {
        const KorbArray *v = VAL2ARY(KORB_REF_GET(vals));
        if (i >= v->len) break;
        RESULT r = korb_block_yield2(c, slots + 2, block, def_env, korb_ary_ptr(v)[i], slots[1], cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(slots[1]);
}
/* non-eager next/peek: re-drive bounded to cursor+1, return the value there.
 * Generators (mode 3/4) run their proc; lazy chains / cycle (mode 1/2) drive the
 * lazy pipeline (finite only). */
static RESULT korb_enum_gen_at_cursor(CTX *c, korb_value *slots, korb_ref self, bool advance) {
    const uint32_t cur = SELF_ENUM->cursor;
    if (SELF_ENUM->mode == 2 && VAL2ARY(SELF_ENUM->ops)->len == 0 &&   /* a bare `ary.cycle`: no re-drive (it made next O(n)) */
        KORB_ARRAY_P(SELF_ENUM->source) && VAL2ARY(SELF_ENUM->source)->len > 0) {
        const KorbArray *const src = VAL2ARY(SELF_ENUM->source);
        const korb_value v = korb_ary_ptr(src)[cur % src->len];
        if (advance) SELF_ENUM->cursor = cur + 1;
        return RESULT_OK(v);
    }
    RESULT vr = (SELF_ENUM->mode == 3)
                    ? korb_enum_gen_run(c, slots, self, (korb_sword_t)cur + 1)
                    : korb_lazy_drive(c, slots, self, (korb_sword_t)cur + 1);
    if (UNLIKELY(vr.state != KORB_NORMAL)) return vr;
    slots[0] = vr.value;
    if (cur >= VAL2ARY(slots[0])->len) return korb_raise(c, slots, KORB_E_STOP_ITERATION, 0, "iteration reached an end");
    const korb_value v = korb_ary_ptr(VAL2ARY(slots[0]))[cur];
    if (advance) SELF_ENUM->cursor = cur + 1;
    return RESULT_OK(v);
}
/* __enum_mode: the source kind (0 values, 1 Array/Range, 2 cycle, 3 generator) + 8 if lazy.
 * Exposed to the prelude, which drives external iteration (next/peek) of a
 * non-eager enumerator through a Fiber: those `each` bodies are not restartable
 * (a generator may have side effects), so re-driving to cursor+1 loses values. */
static RESULT korb_m_enum_mode(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    return RESULT_OK(LONG2FIX(SELF_ENUM->mode + (SELF_ENUM->lazy ? 8 : 0)));
}
/* __enum_started?: next has moved the C external iteration's cursor (Enumerator#initialize_copy) */
static RESULT korb_m_enum_started_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    return RESULT_OK(SELF_ENUM->cursor > 0 ? KORB_TRUE : KORB_FALSE);
}
/* __enum_uninit?: allocate-d, never initialized (Enumerator#initialize_copy) */
static RESULT korb_m_enum_uninit_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    return RESULT_OK(KORB_ENUM_UNINIT_P(KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE);
}
/* __enum_cursor: how many elements the C external iteration has handed out (Enumerator#feed replays them) */
static RESULT korb_m_enum_cursor(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    return RESULT_OK(LONG2FIX((long)SELF_ENUM->cursor));
}
/* __enum_op: the builtin op it stands for (6 = each-like: `each {}` on it returns the source) */
static RESULT korb_m_enum_op(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c;(void)slots;(void)a;
    return RESULT_OK(LONG2FIX((long)SELF_ENUM->op));
}
/* An eager enumerator ran out: StopIteration whose #result is what `each` returned (the receiver, for the
 * each-like ones; unknown otherwise, nil) */
static RESULT korb_enum_stop(CTX *c, korb_value *slots, korb_ref self) {
    const korb_value stop_sym = ID2SYM(korb_intern_lit(c->vm, "@__stop_exc", 11));
    slots[0] = (SELF_ENUM->op == 6) ? SELF_ENUM->source
             : SELF_ENUM->live ? korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__src_recv", 11))) : KORB_NIL;   /* the builtin's return */
    slots[2] = korb_ivar_get(c, KORB_REF_GET(self), stop_sym);   /* the first StopIteration, once there was one */
    /* the block's value is nil for every element (next feeds nothing): map / flat_map keep n nils, select nothing, reject all */
    if (slots[0] == KORB_NIL && !SELF_ENUM->live && !SELF_ENUM->lazy && SELF_ENUM->mode == 0 && KORB_ARRAY_P(SELF_ENUM->values) &&
        (SELF_ENUM->op == 5 || SELF_ENUM->op == 1 || SELF_ENUM->op == 3 || SELF_ENUM->op == 2)) {
        const uint8_t eop = SELF_ENUM->op;
        const uint32_t n = VAL2ARY(SELF_ENUM->values)->len;
        slots[3] = SELF_ENUM->values;
        const RESULT ar = (eop == 2) ? korb_send(c, slots + 4, korb_intern_lit(c->vm, "dup", 3), 0, 0) : korb_ary_new(c, slots + 3, n);
        if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
        slots[0] = ar.value;
        for (uint32_t i = 0; (eop == 5 || eop == 3) && i < n; i++) { slots[3] = slots[0]; CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), KORB_NIL)); }
    }
    RESULT r = korb_raise(c, slots + 3, KORB_E_STOP_ITERATION, 0, "iteration reached an end");
    if (UNLIKELY(!KORB_EXC_P(r.value))) return r;
    slots[1] = r.value;
    if (KORB_EXC_P(slots[2])) {
        ARO_STORE(c, VAL2EXC(slots[1]), (korb_value *)(uintptr_t)&VAL2EXC(slots[1])->cause, slots[2]);
    } else {
        RESULT sr = korb_ivar_set(c, slots + 3, self, stop_sym, slots[1]);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    }
    if (slots[0] != KORB_NIL)
        korb_exc_ivar_set(c, slots + 3, KORB_REF_AT(&slots[1]), ID2SYM(korb_intern_lit(c->vm, "@__result", 9)), slots[0]);
    r.value = slots[1];
    return r;
}
/* next / peek of a live each_with_index over an Array: the pair at the cursor, read from the receiver now
 * (what the builtin's next yield would give).  KORB_UNDEF → not one. */
static RESULT korb_enum_live_at(CTX *c, korb_value *slots, korb_ref self, bool advance) {
    korb_sword_t n = 0;
    if (!SELF_ENUM->live || SELF_ENUM->mode != 3 || SELF_ENUM->lazy) return RESULT_OK(KORB_UNDEF);
    if (SELF_ENUM->cursor > 0) {   /* started here: the method was checked at the first step (__live_c?) */
        slots[0] = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__src_recv", 11)));
        if (!KORB_ARRAY_P(slots[0]) || korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__src_meth", 11))) !=
                                           ID2SYM(korb_intern_lit(c->vm, "each_with_index", 15))) return RESULT_OK(KORB_UNDEF);
    } else if (korb_enum_live_src(c, slots, self, &n) != KORB_LIVE_EWI) return RESULT_OK(KORB_UNDEF);
    const uint32_t i = SELF_ENUM->cursor;
    if (i >= VAL2ARY(slots[0])->len) return korb_enum_stop(c, slots, self);
    slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[i];
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), LONG2FIX((korb_sword_t)i)));
    if (advance) SELF_ENUM->cursor = i + 1;
    return RESULT_OK(slots[2]);
}
/* __live_c?: next / peek run in C (korb_enum_live_at); once started they stay there, as the Fiber would keep its method */
static RESULT korb_m_enum_live_c_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    korb_sword_t n;
    if (!SELF_ENUM->live || SELF_ENUM->mode != 3 || SELF_ENUM->lazy) return RESULT_OK(KORB_FALSE);
    if (SELF_ENUM->cursor > 0) return RESULT_OK(KORB_TRUE);
    return RESULT_OK(korb_enum_live_src(c, slots, self, &n) == KORB_LIVE_EWI ? KORB_TRUE : KORB_FALSE);
}
/* __live!(e): marks a to_enum enumerator the prelude built over a builtin for korb_enum_live_drive; returns e */
static RESULT korb_m_enum_live_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)self;
    const korb_value e = KORB_SLICE_GET(a, 0);
    if (KORB_ENUM_P(e) && VAL2ENUM(e)->mode == 3) VAL2ENUM(e)->live = 1;
    return RESULT_OK(e);
}
/* __values_src?: an each-like enumerator whose values are its Array receiver itself (Array#each) */
static RESULT korb_m_enum_values_src_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    const KorbEnumerator *const e = SELF_ENUM;
    return RESULT_OK(e->mode == 0 && e->op == 6 && KORB_ARRAY_P(e->values) && e->values == e->source ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_enum_next(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode != 0) {
        const RESULT lr = korb_enum_live_at(c, slots, self, true);
        if (lr.state != KORB_NORMAL || lr.value != KORB_UNDEF) return lr;
        return korb_enum_gen_at_cursor(c, slots, self, true);
    }
    KorbEnumerator *e = SELF_ENUM;
    const KorbArray *v = VAL2ARY(e->values);
    if (e->cursor >= v->len) return korb_enum_stop(c, slots, self);
    return RESULT_OK(korb_ary_ptr(v)[e->cursor++]);
}
static RESULT korb_m_enum_peek(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode != 0) {
        const RESULT lr = korb_enum_live_at(c, slots, self, false);
        if (lr.state != KORB_NORMAL || lr.value != KORB_UNDEF) return lr;
        return korb_enum_gen_at_cursor(c, slots, self, false);
    }
    const KorbEnumerator *e = SELF_ENUM;
    const KorbArray *v = VAL2ARY(e->values);
    if (e->cursor >= v->len) return korb_enum_stop(c, slots, self);
    return RESULT_OK(korb_ary_ptr(v)[e->cursor]);
}
static RESULT korb_m_enum_rewind(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    SELF_ENUM->cursor = 0;
    if (korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__stop_exc", 11))) != KORB_NIL)
        CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_intern_lit(c->vm, "@__stop_exc", 11)), KORB_NIL));
    return RESULT_OK(KORB_REF_GET(self));
}
/* next_values / peek_values: the yielded value(s) as an Array.  A multi-value
 * yield is stored as an Array already (return it); a single value is wrapped. */
static RESULT korb_enum_values_at_cursor(CTX *c, korb_value *slots, korb_ref self, bool advance) {
    KORB_ENUM_INIT_CHECK(c, slots, KORB_REF_GET(self));
    if (SELF_ENUM->mode != 0) {   /* generator / lazy / cycle: drive to the cursor, wrap the value */
        const RESULT lr = korb_enum_live_at(c, slots, self, advance);   /* the pair is the yielded values */
        if (lr.state != KORB_NORMAL || lr.value != KORB_UNDEF) return lr;
        slots[0] = UNWRAP(korb_enum_gen_at_cursor(c, slots, self, advance));
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]));
        return RESULT_OK(slots[1]);
    }
    KorbEnumerator *const e = SELF_ENUM;
    const KorbArray *const v = VAL2ARY(e->values);
    if (e->cursor >= v->len) return korb_raise(c, slots, KORB_E_STOP_ITERATION, 0, "iteration reached an end");
    slots[0] = korb_ary_ptr(v)[e->cursor];             /* the single stored value (park before alloc) */
    if (advance) e->cursor++;
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));
    CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[1]), slots[0]));
    return RESULT_OK(slots[1]);
}
static RESULT korb_m_enum_next_values(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_enum_values_at_cursor(c, slots, self, true); }
static RESULT korb_m_enum_peek_values(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_enum_values_at_cursor(c, slots, self, false); }

static RESULT korb_m_enum_map(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_enum_map_as(c, slots, self, a, block, def_env, cself, "map"); }
static RESULT korb_m_enum_collect(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_enum_map_as(c, slots, self, a, block, def_env, cself, "collect"); }
