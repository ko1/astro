/* Fixture for koruby/scan-case-type, koruby/scan-interior-after-visit and koruby/weak-walk-contents. */
typedef long korb_value;
typedef struct CTX CTX;
typedef struct AroObjectHeader { unsigned short flags, gc_flags; unsigned gc_size; } AroObjectHeader;
enum korb_obj_type { KORB_OBJ_ARRAY = 3, KORB_OBJ_CLASS = 8, KORB_OBJ_FIBER = 17, KORB_OBJ_THREAD = 24 };
typedef struct KorbArrayItems { AroObjectHeader head; korb_value data_priv[]; } KorbArrayItems;
typedef struct KorbArray { AroObjectHeader head; unsigned len, capa; KorbArrayItems *items_priv; } KorbArray;
typedef struct KorbThread { AroObjectHeader head; void *rep; } KorbThread;
typedef struct KorbFiber { AroObjectHeader head; void *rep; } KorbFiber;
typedef struct KorbClass { AroObjectHeader head; korb_value subclasses; } KorbClass;
#define ARO_GC_INTERIOR_AT(fn, old, new) ((void)(old), (new))
static korb_value *ary_ptr(const KorbArray *a) { return a->items_priv->data_priv; }
void visit(void *ctx, void **slot);

/* BAD case-type 1: the fiber falls into the thread's view.
 * BAD interior 1: the elements through an accessor that re-reads items_priv;
 * BAD interior 2: the elements through items_priv read directly. */
void scan_bad(void *payload, void *ctx)
{
    AroObjectHeader *_h = (AroObjectHeader *)payload;
    switch (_h->flags & 0x1f) {
      case KORB_OBJ_FIBER:
      case KORB_OBJ_THREAD: { void *rep = ((KorbThread *)payload)->rep; (void)rep; break; }
      case KORB_OBJ_ARRAY: {
        KorbArray *_a = (KorbArray *)payload;
        visit(ctx, (void **)&_a->items_priv);
        korb_value *const d = ary_ptr(_a);
        for (unsigned i = 0; i < _a->len; i++) visit(ctx, (void **)&d[i]);
        korb_value *const d2 = _a->items_priv->data_priv;
        visit(ctx, (void **)&d2[0]);
        break;
      }
    }
}

/* OK: each tag its own view; the elements from where the visit left them. */
void scan_ok(void *payload, void *ctx)
{
    AroObjectHeader *_h = (AroObjectHeader *)payload;
    switch (_h->flags & 0x1f) {
      case KORB_OBJ_FIBER: { void *rep = ((KorbFiber *)payload)->rep; (void)rep; break; }
      case KORB_OBJ_THREAD: { void *rep = ((KorbThread *)payload)->rep; (void)rep; break; }
      case KORB_OBJ_ARRAY: {
        KorbArray *_a = (KorbArray *)payload;
        KorbArrayItems *const _ai0 = _a->items_priv;
        visit(ctx, (void **)&_a->items_priv);
        korb_value *const d = ARO_GC_INTERIOR_AT(visit, _ai0, _a->items_priv)->data_priv;
        for (unsigned i = 0; i < _a->len; i++) visit(ctx, (void **)&d[i]);
        if (_a->items_priv) d[0] = 0;
        break;
      }
    }
}

/* ---- koruby/weak-walk-contents ---- */
typedef struct { unsigned cnt; korb_value *obj; } korb_wtab;
void *aro_gc_finalize_check(CTX *c, void *payload);
void *aro_gc_finalize_contents(CTX *c, void *payload);
static korb_wtab owners;
/* BAD weak 1: the owner renamed first, then read at the new address */
static void korb_bad_sweep(CTX *c)
{
    for (unsigned i = 0; i < owners.cnt; i++) {
        owners.obj[i] = (korb_value)aro_gc_finalize_check(c, (void *)owners.obj[i]);
        const korb_value l = ((KorbClass *)owners.obj[i])->subclasses;
        (void)l;
    }
}
/* OK: read where the GC left the contents, then rename */
static void korb_ok_sweep(CTX *c)
{
    for (unsigned i = 0; i < owners.cnt; i++) {
        const KorbClass *const k = aro_gc_finalize_contents(c, (void *)owners.obj[i]);
        if (k == 0) continue;
        const KorbArray *const a = (const KorbArray *)k->subclasses;
        (void)a->len;
        owners.obj[i] = (korb_value)aro_gc_finalize_check(c, (void *)owners.obj[i]);
    }
}
void korb_weak_walk(CTX *c) { korb_bad_sweep(c); korb_ok_sweep(c); }
