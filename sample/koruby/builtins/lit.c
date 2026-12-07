/* The VM's literal table and the korb_lit bytes behind `@serialize(korb_lit)` (docs/literal_serialize.md).
 * A cell is registered with its bytes while parsing (no GC there) and gets its object in korb_lit_fill. */

/* A new unfilled cell holding a copy of `bytes`.  No GC.  The result goes straight to an ALLOC_ (korb_lit_own). */
korb_value *
korb_lit_cell(struct korb_vm *const vm, const char *const bytes, const uint32_t len)
{
    struct korb_lit_cell *cell = NULL;
    if (vm->lit_nfree) {
        for (struct korb_lit_chunk *ch = vm->lit_chunks; ch != NULL && cell == NULL; ch = ch->next)
            for (uint32_t i = 0; i < ch->used; i++)
                if (ch->cells[i].owner == NULL) { cell = &ch->cells[i]; vm->lit_nfree--; break; }
    }
    if (cell == NULL) {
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
    return &cell->v;
}

/* the node the cell belongs to: the cell is released when that node's unit dies (korb_node_gc_end's sweep) */
void
korb_lit_own(korb_value *const cell, const struct Node *const n)
{
    ((struct korb_lit_cell *)cell)->owner = n;   /* v is the first member */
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
korb_lit_load1(CTX *const c, korb_value *const slots, const uint8_t **const pp, const uint8_t *const end)
{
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
        const RESULT r = korb_big_from_mpz(c, slots, z);   /* a Fixnum when it fits */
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
        return imm ? imm : korb_float_box(c, slots, x.d).value;
      }
      case 'r':
      case 'c': {
        const bool rat = p[-1] == 'r';
        *pp = p;
        slots[0] = korb_lit_load1(c, slots + 1, pp, end);
        slots[1] = korb_lit_load1(c, slots + 2, pp, end);
        const RESULT r = rat ? korb_rat_new_v(c, slots + 2, slots[0], slots[1]) : korb_cpx_new(c, slots + 2, slots[0], slots[1]);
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

/* bytes → value: the object is built here (may GC; `slots` is the caller's free top) */
korb_value
korb_lit_load(CTX *const c, korb_value *const slots, const char *const bytes, const uint32_t len)
{
    const uint8_t *p = (const uint8_t *)bytes;
    return korb_lit_load1(c, slots, &p, p + len);
}

/* Fill the cells the parse (or an embedded builder) registered.  Called right after it, before anything runs. */
void
korb_lit_fill(CTX *const c, korb_value *const slots)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t n = vm->lit_pend_cnt;
    if (n == 0) return;
    struct korb_lit_pend *const pend = vm->lit_pend;
    vm->lit_pend = NULL; vm->lit_pend_cnt = vm->lit_pend_capa = 0;   /* detached: a GC in a load sees none pending */
    for (uint32_t k = 0; k < n; k++) {
        const korb_value v = korb_lit_load(c, slots, pend[k].bytes, pend[k].len);
        *pend[k].cell = v;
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
            if (ch->cells[i].owner != NULL && korb_node_dead_p(vm->node_arena, ch->cells[i].owner)) {
                ch->cells[i].owner = NULL; ch->cells[i].v = 0; vm->lit_nfree++;
            }
}
