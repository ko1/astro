/* Hand-written emit-time helpers for `--build` AST embedding.  Included into
 * node.c BEFORE node_emit_ast.c; the generated EMIT_AST_* functions call these
 * (via koruby_gen.rb's Operand#build_emit_ast overrides) to print expressions
 * for operands the framework default cannot embed:
 *
 *   - symbol IDs (per-process; re-interned at exe startup via `_ectx`)
 *   - byte arrays with embedded NULs (length-aware C literals)
 *   - the parse-built side structures behind `void *` operands
 *
 * The printed expressions call korb_embed_* (korb_runtime.c) inside the
 * generated builder function `NODE *fn(CTX *_ectx)`.  Anything genuinely
 * unsupported prints an undeclared identifier so the exe build fails loudly
 * instead of silently mis-embedding. */

/* Emit runs in the bake process, where symbol names must be resolved from the
 * live VM.  Set once by the --build driver before emitting. */
static const struct korb_vm *koruby_emit_vm;

void
koruby_emit_set_vm(const struct korb_vm *vm)
{
    koruby_emit_vm = vm;
}

/* "..." with octal escapes; NUL-safe (a C literal may contain \000, and octal
 * escapes are capped at 3 digits so a following digit can't extend them).
 * Non-static: the --build driver (main.c) also uses it for metadata strings. */
void
koruby_emit_cstr_len(FILE *fp, const char *p, uint32_t len)
{
    fputc('"', fp);
    for (uint32_t i = 0; i < len; i++) {
        const unsigned char ch = (unsigned char)p[i];
        if (ch == '"' || ch == '\\') { fputc('\\', fp); fputc(ch, fp); }
        else if (ch >= 0x20 && ch < 0x7f) fputc(ch, fp);
        else fprintf(fp, "\\%03o", ch);
    }
    fputc('"', fp);
}

/* `"name", <len>` — the argument pair every re-interning helper takes. */
static void
koruby_emit_sym_args(FILE *fp, uint32_t id)
{
    const char *const name = korb_sym_name(koruby_emit_vm, id);
    if (name == NULL) {
        fprintf(stderr, "koruby_emit: symbol id %u has no name\n", id);
        fprintf(fp, "KORUBY_EMBED_UNKNOWN_SYMBOL");
        return;
    }
    const uint32_t len = (uint32_t)strlen(name);
    koruby_emit_cstr_len(fp, name, len);
    fprintf(fp, ", %uU", len);
}

/* A prelude_ast / req_ast builder names a symbol by its slot in `_ectx->vm->emb_ids`: [base, end) is its own syms table's
 * (the parse's new names, k = id - base), anything else an extra row after them.  Emit time only. */
static struct { bool on; uint32_t base, end, n, cap; uint32_t *extra, *slot_of; uint32_t slot_cap; } koruby_emit_symk;
void
koruby_emit_symk_begin(const uint32_t base, const uint32_t end)
{
    koruby_emit_symk.on = true;
    koruby_emit_symk.base = base; koruby_emit_symk.end = end; koruby_emit_symk.n = 0;
    if (koruby_emit_symk.slot_cap) memset(koruby_emit_symk.slot_of, 0, koruby_emit_symk.slot_cap * sizeof(uint32_t));
}
/* the extra rows' ids, in slot order; ends the mode */
uint32_t
koruby_emit_symk_end(const uint32_t **const extra)
{
    koruby_emit_symk.on = false;
    *extra = koruby_emit_symk.extra;
    return koruby_emit_symk.n;
}
static uint32_t
koruby_emit_symk_slot(const uint32_t id)
{
    if (id >= koruby_emit_symk.base && id < koruby_emit_symk.end) return id - koruby_emit_symk.base;
    if (id >= koruby_emit_symk.slot_cap) {
        const uint32_t nc = id + 1024;
        if (!(koruby_emit_symk.slot_of = realloc(koruby_emit_symk.slot_of, nc * sizeof(uint32_t)))) abort();
        memset(koruby_emit_symk.slot_of + koruby_emit_symk.slot_cap, 0, (nc - koruby_emit_symk.slot_cap) * sizeof(uint32_t));
        koruby_emit_symk.slot_cap = nc;
    }
    if (koruby_emit_symk.slot_of[id] == 0) {
        if (koruby_emit_symk.n == koruby_emit_symk.cap
            && !(koruby_emit_symk.extra = realloc(koruby_emit_symk.extra, (koruby_emit_symk.cap = koruby_emit_symk.cap ? 2 * koruby_emit_symk.cap : 256) * sizeof(uint32_t))))
            abort();
        koruby_emit_symk.extra[koruby_emit_symk.n++] = id;
        koruby_emit_symk.slot_of[id] = koruby_emit_symk.n;
    }
    return koruby_emit_symk.end - koruby_emit_symk.base + koruby_emit_symk.slot_of[id] - 1;
}

/* korb_id operand: `korb_intern(_ectx->vm, "name", len)` (a prebuilt builder: its emb_ids slot); 0 stays 0. */
void
koruby_emit_intern(FILE *fp, uint32_t id)
{
    if (id == 0) { fprintf(fp, "0U"); return; }
    if (koruby_emit_symk.on && id < koruby_emit_vm->sym_cnt) { fprintf(fp, "_ectx->vm->emb_ids[%uU]", koruby_emit_symk_slot(id)); return; }
    fprintf(fp, "korb_intern(_ectx->vm, ");
    koruby_emit_sym_args(fp, id);
    fprintf(fp, ")");
}

/* korb_lit operand: `NAME_cell(_ectx->vm, "<NAME_dump's bytes>", len)`; the builder's caller fills the cells. */
void
koruby_emit_serialized(FILE *fp, const char *name, void (*dump)(astro_buf *, korb_value), korb_value v)
{
    astro_buf b = { 0 };
    dump(&b, v);
    fprintf(fp, "%s_cell(_ectx->vm, ", name);
    koruby_emit_cstr_len(fp, b.p, b.len);
    fprintf(fp, ", %uU)", b.len);
    astro_buf_free(&b);
}

/* korb_value operand (node_lit): immediates are process-independent bit patterns;
 * symbols re-intern.  Heap korb_values go through node_lit_obj (korb_lit) — fail loudly if one is here. */
void
koruby_emit_value(FILE *fp, korb_value v)
{
    if (SYMBOL_P(v) && koruby_emit_symk.on && SYM2ID(v) != 0 && SYM2ID(v) < koruby_emit_vm->sym_cnt) {
        fprintf(fp, "ID2SYM(_ectx->vm->emb_ids[%uU])", koruby_emit_symk_slot(SYM2ID(v)));
    }
    else if (SYMBOL_P(v)) {
        fprintf(fp, "ID2SYM(korb_intern(_ectx->vm, ");
        koruby_emit_sym_args(fp, SYM2ID(v));
        fprintf(fp, "))");
    }
    else if (v == KORB_NIL || FIXNUM_P(v) || FLONUM_P(v) || KORB_SPECIAL_P(v)) {
        fprintf(fp, "(korb_value)0x%llxLL", (unsigned long long)KORB_WORD(v));
    }
    else {
        fprintf(stderr, "koruby_emit: heap korb_value operand cannot be embedded\n");
        fprintf(fp, "KORUBY_EMBED_HEAP_VALUE");
    }
}

/* @eval_all operand: prints BOTH ALLOC arguments (`<argv>, <cnt>`). */
void
koruby_emit_children(FILE *fp, NODE **argv, uint32_t cnt)
{
    if (cnt == 0) { fprintf(fp, "NULL, 0U"); return; }
    fprintf(fp, "korb_embed_nodes(%uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        fprintf(fp, ", ");
        astro_emit_ast_c_child(fp, argv[i]);
    }
    fprintf(fp, "), %uU", cnt);
}

/* korb_id_list operand (kw_syms / mids / name_syms / nest_syms). */
void
koruby_emit_syms(FILE *fp, const char *ptr, uint32_t cnt)
{
    if (ptr == NULL || cnt == 0) { fprintf(fp, "NULL"); return; }
    const uint32_t *const ids = (const uint32_t *)(const void *)ptr;
    fprintf(fp, "(const char *)korb_embed_syms(_ectx, %uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        fprintf(fp, ", ");
        if (ids[i] >= KORB_NEST_OBJ) { fprintf(fp, "(const char *)0, %uU", ids[i]); continue; }   /* a level with no name: as is */
        koruby_emit_sym_args(fp, ids[i]);
    }
    fprintf(fp, ")");
}

/* opt_defaults: NODE *[cnt] (default-value expression per optional param). */
void
koruby_emit_opt_defaults(FILE *fp, void *p, uint32_t cnt)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    NODE **const defs = (NODE **)p;
    fprintf(fp, "(void *)korb_embed_nodes(%uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        fprintf(fp, ", ");
        astro_emit_ast_c_child(fp, defs[i]);
    }
    fprintf(fp, ")");
}

/* kw_info: {count, kwrest_slot, entries[mid, slot, deflt]} */
void
koruby_emit_kw_info(FILE *fp, void *p)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const struct korb_kw_info *const kw = (const struct korb_kw_info *)p;
    fprintf(fp, "korb_embed_kw_info(_ectx, %uU, %d", kw->count, kw->kwrest_slot);
    for (uint32_t i = 0; i < kw->count; i++) {
        fprintf(fp, ", ");
        koruby_emit_sym_args(fp, kw->entries[i].mid);
        fprintf(fp, ", %uU, ", kw->entries[i].slot);
        astro_emit_ast_c_child(fp, kw->entries[i].deflt);
    }
    fprintf(fp, ")");
}

/* param_info: {n, e[kind, name]} — #parameters metadata (cold). */
void
koruby_emit_param_info(FILE *fp, void *p)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const struct korb_param_info *const pi = (const struct korb_param_info *)p;
    fprintf(fp, "korb_embed_param_info(_ectx, %uU", pi->n);
    for (uint32_t i = 0; i < pi->n; i++) {
        fprintf(fp, ", %uU, ", (unsigned)pi->e[i].kind);
        if (pi->e[i].name == 0) fprintf(fp, "NULL, 0U");
        else koruby_emit_sym_args(fp, pi->e[i].name);
    }
    fprintf(fp, ")");
}

/* locals_info: {n, names[]} - the scope's local names by slot (cold). */
void
koruby_emit_locals_info(FILE *fp, void *p)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const struct korb_locals_info *const li = (const struct korb_locals_info *)p;
    fprintf(fp, "korb_embed_locals_info(_ectx, %uU", li->n);
    for (uint32_t i = 0; i < li->n; i++) {
        fprintf(fp, ", ");
        if (li->names[i] == 0) fprintf(fp, "NULL, 0U");
        else koruby_emit_sym_args(fp, li->names[i]);
    }
    fprintf(fp, ")");
}

/* Small scalar arrays behind void* operands. */
void
koruby_emit_u8s(FILE *fp, const void *p, uint32_t cnt)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const uint8_t *const a = (const uint8_t *)p;
    fprintf(fp, "korb_embed_u8(%uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) fprintf(fp, ", %u", a[i]);
    fprintf(fp, ")");
}

void
koruby_emit_u16s(FILE *fp, const void *p, uint32_t cnt)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const uint16_t *const a = (const uint16_t *)p;
    fprintf(fp, "korb_embed_u16(%uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) fprintf(fp, ", %u", a[i]);
    fprintf(fp, ")");
}

void
koruby_emit_i32s(FILE *fp, const void *p, uint32_t cnt)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const int32_t *const a = (const int32_t *)p;
    fprintf(fp, "korb_embed_i32(%uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) fprintf(fp, ", %d", a[i]);
    fprintf(fp, ")");
}

/* node_massign_het descs: {kind, data}[cnt]; data is a slot for kind 0 but a
 * symbol ID for kinds 1 (@ivar) / 2 (CONST) — re-intern those. */
void
koruby_emit_het_descs(FILE *fp, const void *p, uint32_t cnt)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const struct { int32_t kind; int32_t data; } *const d = p;
    fprintf(fp, "korb_embed_het_descs(_ectx, %uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        fprintf(fp, ", %d, ", d[i].kind);
        if (d[i].kind == 0) fprintf(fp, "%d, NULL, 0U", d[i].data);
        else { fprintf(fp, "0, "); koruby_emit_sym_args(fp, (uint32_t)d[i].data); }
    }
    fprintf(fp, ")");
}

/* node_attr descs: {mid, ivar, is_writer}[cnt] — both IDs re-intern. */
void
koruby_emit_attr_descs(FILE *fp, const void *p, uint32_t cnt)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const struct korb_attr_desc *const d = (const struct korb_attr_desc *)p;
    fprintf(fp, "korb_embed_attr_descs(_ectx, %uU", cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        fprintf(fp, ", ");
        koruby_emit_sym_args(fp, d[i].mid);
        fprintf(fp, ", ");
        koruby_emit_sym_args(fp, d[i].ivar);
        fprintf(fp, ", %u", (unsigned)d[i].is_writer);
    }
    fprintf(fp, ")");
}

/* Pattern-matching descriptor: recursive struct korb_pat.  Sub-patterns and
 * the value NODE nest as expressions; hash keys are symbol korb_values. */
void
koruby_emit_pat(FILE *fp, const void *p)
{
    if (p == NULL) { fprintf(fp, "NULL"); return; }
    const struct korb_pat *const pat = (const struct korb_pat *)p;
    fprintf(fp, "korb_embed_pat(_ectx, %u, %d, ", (unsigned)pat->kind, pat->bind_off);
    astro_emit_ast_c_child(fp, pat->value_node);
    fprintf(fp, ", ");
    astro_emit_ast_c_child(fp, pat->outw);
    fprintf(fp, ", %d, %uU, %uU, %uU", pat->dc_off, pat->n, pat->npost, pat->line);
    /* elems count by kind (korb_pat_match): 2/3/5/8 → n, 4 → 1, 6 → n+npost. */
    uint32_t ecnt = 0;
    if (pat->elems != NULL) {
        switch (pat->kind) {
          case 2: case 3: case 5: case 8: ecnt = pat->n; break;
          case 4: ecnt = 1; break;
          case 6: ecnt = pat->n + pat->npost; break;
          default: ecnt = 0; break;
        }
    }
    fprintf(fp, ", %uU", ecnt);
    for (uint32_t i = 0; i < ecnt; i++) {
        fprintf(fp, ", ");
        koruby_emit_pat(fp, pat->elems[i]);
    }
    const uint32_t kcnt = (pat->kind == 3 && pat->keys != NULL) ? pat->n : 0;
    fprintf(fp, ", %uU", kcnt);
    for (uint32_t i = 0; i < kcnt; i++) {
        fprintf(fp, ", ");
        koruby_emit_value(fp, pat->keys[i]);
    }
    fprintf(fp, ")");
}

/* korb_id_scope operand (node_binding.name_syms): [L, ns..., (sym,depth,slot)*cnt] — syms re-intern. */
void
koruby_emit_binding_scope(FILE *fp, const char *ptr, uint32_t name_cnt)
{
    const uint32_t *t = (const uint32_t *)(const void *)ptr;
    const uint32_t L = t[0];
    fprintf(fp, "(const char *)korb_embed_binding_scope(_ectx, %uU", L);
    for (uint32_t d = 0; d < L; d++) fprintf(fp, ", %uU", t[1 + d]);
    fprintf(fp, ", %uU", name_cnt);
    for (uint32_t i = 0; i < name_cnt; i++) {
        const uint32_t *tr = t + 1 + L + 3 * i;
        fprintf(fp, ", ");
        koruby_emit_sym_args(fp, tr[0]);
        fprintf(fp, ", %uU, %uU", tr[1], tr[2]);
    }
    fprintf(fp, ")");
}

/* The slot each node got in the builder being emitted (astro_emit_ast_c_program numbers them): the prelude builder's
 * replay (main.c, --emit-prelude-ast) names nodes by it.  Emit time only. */
static struct { const struct Node **k; int *v; uint32_t n, cap; } koruby_emit_ids;
static void
koruby_emit_id_put(const struct Node *const n, const int id)
{
    if (2 * (koruby_emit_ids.n + 1) > koruby_emit_ids.cap) {
        const uint32_t oc = koruby_emit_ids.cap, nc = oc ? 2 * oc : 65536;
        const struct Node **const ok = koruby_emit_ids.k; int *const ov = koruby_emit_ids.v;
        koruby_emit_ids.k = calloc(nc, sizeof *ok); koruby_emit_ids.v = malloc(nc * sizeof *ov);
        if (!koruby_emit_ids.k || !koruby_emit_ids.v) abort();
        koruby_emit_ids.cap = nc; koruby_emit_ids.n = 0;
        for (uint32_t i = 0; i < oc; i++) if (ok[i]) koruby_emit_id_put(ok[i], ov[i]);
        free(ok); free(ov);
    }
    uint32_t i = (uint32_t)((uintptr_t)n >> 4) & (koruby_emit_ids.cap - 1);
    while (koruby_emit_ids.k[i] != NULL && koruby_emit_ids.k[i] != n) i = (i + 1) & (koruby_emit_ids.cap - 1);
    if (koruby_emit_ids.k[i] == NULL) koruby_emit_ids.n++;
    koruby_emit_ids.k[i] = n; koruby_emit_ids.v[i] = id;
}
/* a builder of its own: the ids of the last one would name nodes this one shares */
void
koruby_emit_ids_reset(void)
{
    if (koruby_emit_ids.cap) memset(koruby_emit_ids.k, 0, koruby_emit_ids.cap * sizeof *koruby_emit_ids.k);
    koruby_emit_ids.n = 0;
}
/* the emitted builder's nodes */
void
koruby_emit_ids_each(void (*const fn)(const struct Node *, int, void *), void *const a)
{
    for (uint32_t i = 0; i < koruby_emit_ids.cap; i++) if (koruby_emit_ids.k[i]) fn(koruby_emit_ids.k[i], koruby_emit_ids.v[i], a);
}
/* -1: not in the emitted builder */
int
koruby_emit_id_of(const struct Node *const n)
{
    if (n == NULL || koruby_emit_ids.cap == 0) return -1;
    for (uint32_t i = (uint32_t)((uintptr_t)n >> 4) & (koruby_emit_ids.cap - 1); koruby_emit_ids.k[i] != NULL; i = (i + 1) & (koruby_emit_ids.cap - 1))
        if (koruby_emit_ids.k[i] == n) return koruby_emit_ids.v[i];
    return -1;
}
void
astro_emit_ast_node_extra(FILE *fp, const char *arr, int id, struct Node *n)
{
    koruby_emit_id_put(n, id);
    const struct NodeFlags *const f = &n->head.flags;
    if (f->is_vcall)    fprintf(fp, "    %s[%d]->head.flags.is_vcall = 1;\n", arr, id);
    if (f->lambda_lit)  fprintf(fp, "    %s[%d]->head.flags.lambda_lit = 1;\n", arr, id);
    if (f->thread_body) fprintf(fp, "    %s[%d]->head.flags.thread_body = 1;\n", arr, id);
    if (f->has_def)     fprintf(fp, "    %s[%d]->head.flags.has_def = 1;\n", arr, id);
    if (f->sd_inl)      fprintf(fp, "    %s[%d]->head.flags.sd_inl = %uU;\n", arr, id, (unsigned)f->sd_inl);
}
