/* Fixture for koruby/wb-holder-buffer and koruby/side-table-wb. */
typedef long korb_value;
typedef struct CTX CTX;
typedef struct AroObjectHeader { unsigned short flags, gc_flags; unsigned gc_size; } AroObjectHeader;
typedef struct KorbArrayItems { AroObjectHeader head; korb_value data_priv[]; } KorbArrayItems;
typedef struct KorbArray { AroObjectHeader head; unsigned len, capa; KorbArrayItems *items_priv; } KorbArray;
typedef struct KorbObject { AroObjectHeader head; KorbArrayItems *ivars; } KorbObject;
void aro_gc_store(CTX *c, void *holder, korb_value *slot, korb_value v);
void aro_gc_store_bulk(CTX *c, void *holder, korb_value *dst, const korb_value *src, unsigned long n);
#define ARO_STORE(c, holder, slot, v) aro_gc_store((c), (holder), (korb_value *)(slot), (v))
#define ARO_STORE_BULK(c, holder, dst, src, n) aro_gc_store_bulk((c), (holder), (korb_value *)(dst), (src), (n))
void *korb_alloc(CTX *c, unsigned long size);

static void *bad_owner(const KorbArray *a) { return (void *)a->items_priv; }
static void *good_owner(const KorbArray *a) { return (void *)a; }

/* BAD 1: the ivars buffer as the holder */
void bad_ivar(CTX *c, KorbObject *o, korb_value v) { ARO_STORE(c, o->ivars, &o->ivars->data_priv[0], v); }
/* BAD 2: through an accessor that returns the buffer */
void bad_accessor(CTX *c, KorbArray *a, korb_value v) { ARO_STORE(c, bad_owner(a), &a->items_priv->data_priv[0], v); }
/* BAD 3: a bulk copy barriered against the fresh buffer */
void bad_bulk(CTX *c, KorbArray *a, KorbArrayItems *nit) { ARO_STORE_BULK(c, nit, nit->data_priv, a->items_priv->data_priv, a->len); }

/* OK: the owner */
void ok_ivar(CTX *c, KorbObject *o, korb_value v) { ARO_STORE(c, o, &o->ivars->data_priv[0], v); }
void ok_accessor(CTX *c, KorbArray *a, korb_value v) { ARO_STORE(c, good_owner(a), &a->items_priv->data_priv[0], v); }
void ok_bulk(CTX *c, KorbArray *a, KorbArrayItems *nit) { ARO_STORE_BULK(c, a, nit->data_priv, a->items_priv->data_priv, a->len); }

/* ---- koruby/side-table-wb ---- */
struct korb_method { unsigned mid; korb_value owner, dm_proc; };
struct korb_cmc_ent { unsigned mid_plus1; struct korb_method *m; korb_value def_class; };
struct korb_cmc { unsigned mask; struct korb_cmc_ent e[]; };
typedef struct KorbClass { AroObjectHeader head; struct korb_method **methods; struct korb_cmc *cmc; korb_value *mro_c; } KorbClass;
struct korb_method *korb_class_method_slot(KorbClass *k, unsigned mid);
#define KORB_SIDE_WB(c, kc) aro_gc_store_bulk((c), (kc), 0, 0, 0)

/* BAD 4: an entry's edge set with no barrier */
void bad_entry(KorbClass *k, korb_value p) { k->methods[0]->dm_proc = p; }
/* BAD 5: the slot's barrier, then an allocation, then the store */
void bad_gap(CTX *c, KorbClass *k, korb_value p) { struct korb_method *m = korb_class_method_slot(k, 1); korb_alloc(c, 8); m->owner = p; }
/* BAD 6: a cmc entry filled, the barrier only after an allocation */
void bad_cmc(CTX *c, KorbClass *k, struct korb_method *m, korb_value d) { k->cmc->e[0] = (struct korb_cmc_ent){ 1, m, d }; korb_alloc(c, 8); KORB_SIDE_WB(c, k); }

/* OK: right after the slot */
void ok_slot(KorbClass *k, korb_value p) { struct korb_method *m = korb_class_method_slot(k, 1); m->owner = p; m->dm_proc = p; }
/* OK: barrier after the stores */
void ok_after(CTX *c, KorbClass *k, korb_value *nc) { k->mro_c = nc; KORB_SIDE_WB(c, k); }
/* OK: a constant (nil / 0) is no edge */
void ok_const(KorbClass *k) { k->methods[0]->dm_proc = 8; }
/* OK: a struct on the C stack */
void ok_local(korb_value p) { struct korb_method tmp; tmp.owner = p; (void)tmp; }

/* ---- koruby/side-table-wb: an ended thread rep's edges (scanned through its Thread object) ---- */
struct korb_thread { korb_value thval, tls, name, tl_gv[3]; int state; };
#define KORB_THREAD_REP_WB(c, t) do { if ((t)->state) aro_gc_store_bulk((c), (void *)(t)->thval, 0, 0, 0); } while (0)
korb_value korb_hash_new(CTX *c);
static void tset(CTX *c, korb_value *hp) { if (*hp == 8) *hp = korb_hash_new(c); }

/* BAD 7: the 0f6d4e751 shape: the table made through &t->tls, no barrier */
void bad_thread_tls(CTX *c, struct korb_thread *t) { tset(c, &t->tls); }
/* BAD 8: a direct store, no barrier */
void bad_thread_name(struct korb_thread *t, korb_value v) { t->name = v; }
/* OK: the store, then the barrier */
void ok_thread_name(CTX *c, struct korb_thread *t, korb_value v) { t->name = v; KORB_THREAD_REP_WB(c, t); }
