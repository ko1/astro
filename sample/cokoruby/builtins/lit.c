/* The VM's literal table and the korb_lit bytes behind `@serialize(korb_lit)` (docs/literal_serialize.md §7.3).
 * A cell is registered with its bytes while parsing (no GC there); korb_lit_fill builds the object after the parse.
 * With a pinned space the object goes there and the node holds the value: the cell is only its root. */

/* A new unfilled cell holding a copy of `bytes`.  No GC.  The result goes straight to an ALLOC_ (korb_lit_own). */
korb_lit_slot_t
korb_lit_cell(struct korb_vm *const vm, const char *const bytes, const uint32_t len)
{
    struct korb_lit_cell *cell = vm->lit_free;
    if (cell != NULL) {
        vm->lit_free = (struct korb_lit_cell *)((uintptr_t)cell->owner & ~(uintptr_t)1);
    }
    else {
        struct korb_lit_chunk *ch = vm->lit_chunks;
        if (ch == NULL || ch->used == KORB_LIT_CHUNK) {
            ch = calloc(1, sizeof(*ch));
            if (!ch) abort();
            ch->next = vm->lit_chunks;
            vm->lit_chunks = ch;
        }
        cell = &ch->cells[ch->used++];
    }
    cell->v = 0;
    cell->owner = NULL;   /* until korb_lit_own */
    if (vm->lit_pend_cnt == vm->lit_pend_capa) {
        vm->lit_pend_capa = vm->lit_pend_capa ? vm->lit_pend_capa * 2 : 8;
        vm->lit_pend = realloc(vm->lit_pend, sizeof(*vm->lit_pend) * vm->lit_pend_capa);
        if (!vm->lit_pend) abort();
    }
    struct korb_lit_pend *const pe = &vm->lit_pend[vm->lit_pend_cnt++];
    pe->cell = &cell->v;
    pe->len = len;
    pe->bytes = malloc(len ? len : 1);
    if (!pe->bytes) abort();
    memcpy(pe->bytes, bytes, len);
    return (korb_lit_slot_t)&cell->v;   /* pinned: the node's field carries the cell only until korb_lit_own */
}

/* `slot` is the node's field: the cell is released when that node's unit dies (korb_node_gc_end's sweep) */
void
korb_lit_own(korb_lit_slot_t *const slot, const struct Node *const n)
{
    (void)n;
    struct korb_lit_cell *const cell = (struct korb_lit_cell *)*slot;   /* v is the first member */
    cell->owner = slot;
#if ARO_GC_HAS_PIN_SPACE
    *slot = 0;   /* unfilled; korb_lit_fill writes the value through cell->owner */
#endif
}

static void
korb_lit_dump_int(astro_buf *const out, const korb_value v)
{
    korb_mp_t z;
    korb_to_mpz(v, z);
    size_t nb = 0;
    uint8_t *const by = korb_mp_sgn(z) ? (uint8_t *)korb_mp_export(NULL, &nb, -1, 1, 0, 0, z) : NULL;
    astro_buf_put1(out, 'i');
    astro_buf_put1(out, korb_mp_sgn(z) < 0);
    astro_buf_put_u32(out, (uint32_t)nb);
    astro_buf_put(out, by, (uint32_t)nb);
    free(by);
    korb_mp_clear(z);
}

/* value → bytes (the --build embedding) */
void
korb_lit_dump(astro_buf *const out, const korb_value v)
{
    if (FIXNUM_P(v) || KORB_BIGNUM_P(v)) {
        korb_lit_dump_int(out, v);
    }
    else if (KORB_FLOAT_P(v)) {
        union { double d; uint64_t u; } x; x.d = korb_float_val(v);
        astro_buf_put1(out, 'f');
        astro_buf_put_u32(out, (uint32_t)x.u);
        astro_buf_put_u32(out, (uint32_t)(x.u >> 32));
    }
    else if (KORB_RATIONAL_P(v)) {
        astro_buf_put1(out, 'r');
        korb_lit_dump_int(out, VAL2RAT(v)->num);
        korb_lit_dump_int(out, VAL2RAT(v)->den);
    }
    else if (KORB_COMPLEX_P(v)) {
        astro_buf_put1(out, 'c');
        korb_lit_dump(out, VAL2CPX(v)->re);
        korb_lit_dump(out, VAL2CPX(v)->im);
    }
    else {
        fprintf(stderr, "[BUG] korb_lit_dump: no form for %#lx\n", (unsigned long)KORB_WORD(v));
        abort();
    }
}

static korb_value
korb_lit_load1(CTX *const c, const uint8_t **const pp, const uint8_t *const end)
{
    korb_value sv[2];
    const uint8_t *p = *pp;
    if (p >= end) goto bad;
    switch (*p++) {
      case 'i': {
        if (end - p < 5) goto bad;
        const bool neg = p[0] != 0;
        const uint32_t n = (uint32_t)p[1] | (uint32_t)p[2] << 8 | (uint32_t)p[3] << 16 | (uint32_t)p[4] << 24;
        p += 5;
        if ((size_t)(end - p) < n) goto bad;
        korb_mp_t z;
        korb_mp_init(z);
        if (n) korb_mp_import(z, n, -1, 1, 0, 0, p);
        if (neg) korb_mp_neg(z, z);
        const RESULT r = korb_big_from_mpz(c, z);   /* a Fixnum when it fits */
        korb_mp_clear(z);
        *pp = p + n;
        return r.value;
      }
      case 'f': {
        if (end - p < 8) goto bad;
        union { double d; uint64_t u; } x; x.u = 0;
        for (int k = 7; k >= 0; k--) x.u = x.u << 8 | p[k];
        *pp = p + 8;
        const korb_value imm = korb_d2flo(x.d);
        return imm ? imm : korb_float_box(c, x.d).value;
      }
      case 'r':
      case 'c': {
        const bool rat = p[-1] == 'r';
        *pp = p;
        sv[0] = korb_lit_load1(c, pp, end);
        sv[1] = korb_lit_load1(c, pp, end);
        const RESULT r = rat ? korb_rat_new_v(c, sv[0], sv[1]) : korb_cpx_new(c, sv[0], sv[1]);
        if (r.state != KORB_NORMAL) goto bad;
        return r.value;
      }
      default:
        break;
    }
  bad:
    fprintf(stderr, "[BUG] korb_lit_load: malformed literal bytes\n");
    abort();
}
/* COKORUBY-LEGACY(m3): left:slots_top = slots, | f (UNLIKELY(slots > c->slots_;cursor-io */


#if ARO_GC_HAS_PIN_SPACE
static void *
korb_lit_alloc(CTX *const c, const size_t size, const unsigned int type)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    c->slots_top = slots;
    if (UNLIKELY(slots > c->slots_high_water)) c->slots_high_water = slots;
    AroObjectHeader *const h = aro_gc_alloc_pinned_raw(c, size);   /* may collect */
    h->flags = (uint16_t)type;
    ((korb_value *)(void *)h)[1] = c->vm->type_klass[type];
    return h;
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* slots[0]'s copy in the pinned space.  The constructors normalise (Fixnum fit, reduction) and build in the moving
 * heap; only the literal's own object is pinned, its parts (a Rational's Bignum) stay ordinary edges. */
static korb_value
korb_lit_pin(CTX *const c)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value v = slots[0];
    if (KORB_BIGNUM_P(v)) {
        KorbBignum *const b = (KORB_PUBLISH(c, slots + 1), korb_lit_alloc(c, sizeof(KorbBignum), KORB_OBJ_BIGNUM));
        korb_mp_init_set(b->z, VAL2BIG(slots[0])->z);   /* its own limbs: each object's finalizer frees its own */
        aro_gc_finalize_register(c, b);
        aro_gc_account_external(c, (ssize_t)korb_mp_extbytes(b->z));
        return (korb_value)b;
    }
    else if (KORB_FLOAT_P(v) && !FLONUM_P(v)) {
        const double d = korb_float_val(v);
        KorbFloat *const f = (KORB_PUBLISH(c, slots + 1), korb_lit_alloc(c, sizeof(KorbFloat), KORB_OBJ_FLOAT));
        f->val = d;
        return (korb_value)f;
    }
    else if (KORB_RATIONAL_P(v)) {
        KorbRational *const r = (KORB_PUBLISH(c, slots + 1), korb_lit_alloc(c, sizeof(KorbRational), KORB_OBJ_RATIONAL));
        ARO_STORE(c, r, (korb_value *)(uintptr_t)&r->num, VAL2RAT(slots[0])->num);
        ARO_STORE(c, r, (korb_value *)(uintptr_t)&r->den, VAL2RAT(slots[0])->den);
        return (korb_value)r;
    }
    else if (KORB_COMPLEX_P(v)) {
        KorbComplex *const x = (KORB_PUBLISH(c, slots + 1), korb_lit_alloc(c, sizeof(KorbComplex), KORB_OBJ_COMPLEX));
        ARO_STORE(c, x, (korb_value *)(uintptr_t)&x->re, VAL2CPX(slots[0])->re);
        ARO_STORE(c, x, (korb_value *)(uintptr_t)&x->im, VAL2CPX(slots[0])->im);
        return (korb_value)x;
    }
    else if (AROH_IS_GC_OBJECT(v)) {
        fprintf(stderr, "[BUG] korb_lit_pin: no pinned form for %#lx\n", (unsigned long)KORB_WORD(v));
        abort();
    }
    else {
        return v;
    }
}
/* COKORUBY-LEGACY(m3): cursor-io */

#endif

/* bytes → value: the object is built here (may GC; `slots` is the caller's free top) */
korb_value
korb_lit_load(CTX *const c, const char *const bytes, const uint32_t len)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const uint8_t *p = (const uint8_t *)bytes;
#if ARO_GC_HAS_PIN_SPACE
    slots[0] = (KORB_PUBLISH(c, slots + 1), korb_lit_load1(c, &p, p + len));
    return (KORB_PUBLISH(c, slots), korb_lit_pin(c));
#else
    return (KORB_PUBLISH(c, slots), korb_lit_load1(c, &p, p + len));
#endif
}

/* Fill the cells the parse (or an embedded builder) registered.  Called right after it, before anything runs. */
void
korb_lit_fill(CTX *const c)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t n = vm->lit_pend_cnt;
    if (n == 0) return;
    struct korb_lit_pend *const pend = vm->lit_pend;
    vm->lit_pend = NULL; vm->lit_pend_cnt = vm->lit_pend_capa = 0;   /* detached: a GC in a load sees none pending */
    for (uint32_t k = 0; k < n; k++) {
        const korb_value v = korb_lit_load(c, pend[k].bytes, pend[k].len);
        *pend[k].cell = v;
#if ARO_GC_HAS_PIN_SPACE
        korb_lit_slot_t *const slot = ((struct korb_lit_cell *)pend[k].cell)->owner;
        if (slot == NULL) { fprintf(stderr, "[BUG] korb_lit_fill: a cell no node owns\n"); abort(); }
        *slot = v;
#endif
        free(pend[k].bytes);
    }
    free(pend);
}

/* release the cells of dead node units (a major GC's end) */
static void
korb_lit_sweep(struct korb_vm *const vm)
{
    for (struct korb_lit_chunk *ch = vm->lit_chunks; ch != NULL; ch = ch->next)
        for (uint32_t i = 0; i < ch->used; i++)
            if (!KORB_LIT_FREE_P(&ch->cells[i]) && korb_node_dead_p(vm->node_arena, ch->cells[i].owner)) {
                ch->cells[i].owner = (void *)((uintptr_t)vm->lit_free | 1); ch->cells[i].v = 0; vm->lit_free = &ch->cells[i];
            }
}
