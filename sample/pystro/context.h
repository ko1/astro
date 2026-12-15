#ifndef PYS_CONTEXT_H
#define PYS_CONTEXT_H 1

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <assert.h>
#include <setjmp.h>
#include <gmp.h>
#include <ucontext.h>

// Boehm-Demers-Weiser conservative GC.
extern void *GC_malloc(size_t);
extern void *GC_malloc_atomic(size_t);
extern void *GC_realloc(void *, size_t);
extern void  GC_free(void *);
extern void  GC_init(void);
extern void  GC_gcollect(void);
extern int   GC_expand_hp(size_t);
extern void  GC_set_free_space_divisor(unsigned);

#define LIKELY(expr)   __builtin_expect((expr), 1)
#define UNLIKELY(expr) __builtin_expect((expr), 0)

// VALUE encoding (CRuby / ascheme / luastro family):
//   xxxx_xxx1 → fixnum (signed 63-bit, shift-left + OR 1)
//   xxxx_xx10 → flonum (IEEE-754 double encoded inline; 3-bit rotate)
//   xxxx_x000 → ptr to `struct pysobj` (8-byte aligned)
//
// Flonum encoding: doubles whose IEEE-754 exponent top-3-bits ∈ {0b011,
// 0b100} (magnitudes ~[1e-77, 1e+77]) round-trip through a left-rotate-
// by-3 + bit-1 tag.  Everything else (0.0, denormals, NaN/inf, very
// large/small) falls back to the heap PYS_T_FLOAT path.  This eliminates
// per-arithmetic-op heap allocation for the typical numeric workload.
//
// True / False / None are static singleton pysobj's; their addresses are
// the literal VALUE constants PYS_TRUE / PYS_FALSE / PYS_NONE.
typedef int64_t VALUE;

#define PYS_FIXNUM_MAX  ((int64_t)((1LL << 62) - 1))
#define PYS_FIXNUM_MIN  ((int64_t)(-(1LL << 62)))
#define PYS_IS_FIXNUM(v) ((int64_t)(v) & 1LL)
#define PYS_FIX(n)       (((VALUE)(int64_t)(n) << 1) | 1LL)
#define PYS_FIXVAL(v)    ((int64_t)(v) >> 1)

#define PYS_FLONUM_MASK   3LL
#define PYS_FLONUM_TAG    2LL
#define PYS_IS_FLONUM(v)  (((int64_t)(v) & PYS_FLONUM_MASK) == PYS_FLONUM_TAG)

#define PYS_IS_PTR(v)    (((int64_t)(v) & PYS_FLONUM_MASK) == 0)
#define PYS_PTR(v)       ((struct pysobj *)(uintptr_t)(v))
#define PYS_OBJ_VAL(p)   ((VALUE)(uintptr_t)(p))

static inline uint64_t pys_rotl64(uint64_t x, int n) { return (x << n) | (x >> (64 - n)); }
static inline uint64_t pys_rotr64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

// Try to inline-encode `d`.  Returns 0 if `d` falls outside the encodable
// range (caller must heap-box).
static inline VALUE
pys_try_flonum(double d)
{
    union { double d; uint64_t u; } pun;
    pun.d = d;
    int bits = (int)((pun.u >> 60) & 0x7);
    if (__builtin_expect(d == 0.0 || (bits != 3 && bits != 4), 0)) return 0;
    return (VALUE)((pys_rotl64(pun.u, 3) & ~(uint64_t)1) | PYS_FLONUM_TAG);
}

static inline double
pys_flonum_to_double(VALUE v)
{
    union { double d; uint64_t u; } pun;
    uint64_t b63 = ((uint64_t)v >> 63) & 1;
    pun.u = pys_rotr64((2 - b63) | ((uint64_t)v & ~(uint64_t)3), 3);
    return pun.d;
}

enum pyobj_type {
    PYS_T_NONE = 0,
    PYS_T_BOOL,
    PYS_T_FLOAT,
    PYS_T_BIGNUM,            // GMP mpz
    PYS_T_COMPLEX,           // complex (real + imag double pair)
    PYS_T_STR,
    PYS_T_BYTES,             // immutable byte sequence (b"...")
    PYS_T_BYTEARRAY,         // mutable byte sequence
    PYS_T_MODULE,            // imported module (has own globals)

    PYS_T_LIST,
    PYS_T_TUPLE,
    PYS_T_DICT,
    PYS_T_SET,
    PYS_T_FROZENSET,         // immutable + hashable variant of SET
    PYS_T_RANGE,
    PYS_T_FUNC,
    PYS_T_BUILTIN,
    PYS_T_BOUND_METHOD,
    PYS_T_CLASS,
    PYS_T_INSTANCE,
    PYS_T_STATICMETHOD,    // wraps a func; bypasses self binding
    PYS_T_CLASSMETHOD,     // wraps a func; binds the class instead of self
    PYS_T_PROPERTY,        // wraps a getter func; called on attribute read
    PYS_T_ITER,            // built-in iterator wrapper around a struct pys_iter
    PYS_T_GEN,             // generator (ucontext-backed lazy yield)
    PYS_T_FILE,            // text/binary file object (FILE* under the hood)
    PYS_T_SUPER,           // bound super proxy: (start_class, self)
    PYS_T_SLICE,           // slice(start, stop, step)
    PYS_T_ELLIPSIS,        // ...
    PYS_T_NOTIMPL,         // NotImplemented sentinel
    PYS_T_MEMVIEW,         // memoryview wrapping a bytes/bytearray
};

struct pysobj;
struct pysframe;
struct pysclass;
struct pysdict;
struct pysgen;
struct CTX_struct;
struct Node;

typedef VALUE (*pys_builtin_fn)(struct CTX_struct *c, int argc, VALUE *argv);

// Class definition: name + method table + base class.  Methods are
// stored as a small array of (name, value) — fine until classes start
// having dozens of methods, at which point upgrading to a hash table
// is straightforward.  `is_exception` distinguishes user/builtin
// exception classes for `except` matching.
struct pysclass_method {
    const char *name;
    VALUE       value;
};
struct pysclass {
    const char *name;
    // Owning module name for __module__ access; NULL falls back to
    // "__main__".  Set at class creation from the current globals'
    // __name__.
    const char *module_name;
    struct pysclass_method *methods;
    int  nmethods, methods_capa;
    bool is_exception;
    VALUE base;             // first base, or PYS_NONE — kept for super()
    VALUE *bases;           // direct bases (length nbases)
    int   nbases;
    VALUE *mro;             // C3-linearised MRO including self at [0]
    int   nmro;
    // For built-in type classes (int / str / list / ...), `builtin_ctor`
    // is the C constructor function that pys_apply calls when this class
    // is invoked.  NULL for user classes (which use __init__).
    pys_builtin_fn builtin_ctor;
    // The PYS_T_* tag of values produced by this class.  -1 for user classes.
    int builtin_tag;
    // __slots__ declared on the class (NULL = no slots; set means an
    // attempt to set a non-listed attr raises AttributeError).  Walks
    // MRO at lookup time — class is "slotted" iff this OR any base has
    // a non-null slots set.
    const char **slots;
    int          nslots;

    // Pre-resolved common dunder slots — populated by `pyclass_refresh_slots`
    // at class-creation time and after every `pys_class_add_method`.  The
    // value is the result of an MRO walk for the corresponding name, or
    // PYS_NONE if no class along the MRO defines it.  Replaces the per-call
    // strcmp-through-MRO scan with one pointer compare + one load.
    //
    // Subclass invalidation: a method add on a base class doesn't auto-
    // refresh subclasses (pystro classes are normally write-once at module
    // load).  If users mutate base methods at runtime they must trigger
    // a refresh — TODO if it becomes an issue.
    VALUE slot_init, slot_new, slot_eq, slot_lt, slot_hash;
    VALUE slot_bool, slot_len, slot_getitem, slot_setitem, slot_contains;
    VALUE slot_iter, slot_next, slot_call, slot_get;
    VALUE slot_getattr, slot_getattribute, slot_setattr;
    VALUE slot_index, slot_invert, slot_neg;
    VALUE slot_repr, slot_str, slot_metaclass, slot_set_name;
    bool  slots_initialized;
    // True iff pys_apply on this class can skip the __new__ MRO walk
    // and dispatch — slot_new is `bi_object_new` (the default
    // object.__new__), the class is not an exception, has no metaclass,
    // and has no built-in base needing primary-value setup.  Computed
    // from slot_new + flags in pyclass_refresh_slots.  When true,
    // instantiation is a single pys_make_instance + slot_init dispatch.
    bool  fast_new;

    // Bumped whenever the class's method table or layout changes.
    // attr_cache stamps this and trusts the cached eidx as long as it
    // matches — eliminating per-instance attrs_id checks.
    uint32_t shape_version;

    // Direct subclasses registered via pys_class_set_bases.  Used by
    // `cls.__subclasses__()`.  Plain strong refs (no weakref support).
    VALUE *subclasses;
    int    nsubclasses, subclasses_capa;
};

// CPython-style "compact" dict.  Indices table is open-addressed and
// holds dense indices into the entries array; entries[] is appended
// to in insertion order, so `for k in d` simply walks entries[].
//
//   indices[0..icapa)  : int32_t bucket → entry index (DICT_EMPTY=-1, DICT_TOMB=-2)
//   entries[0..elen)   : (key, value, hash) — dense, append-only on new keys.
//                        On delete we mark indices[bucket]=DICT_TOMB and zero out
//                        entries[i].hash → 0 with DICT_DELETED_KEY sentinel as key.
struct pysdict_entry {
    VALUE     key;          // 0 or DICT_DELETED_KEY = deleted slot
    VALUE     value;
    uint64_t  hash;
};
#define DICT_EMPTY_IDX  ((int32_t)-1)
#define DICT_TOMB_IDX   ((int32_t)-2)
#define DICT_DELETED_KEY ((VALUE)0xDEADBEEF1)   // never produced by pys_make_*
struct pysdict {
    int32_t  *indices;      // open-addressed bucket → entries index
    struct pysdict_entry *entries;
    size_t   icapa;         // power of 2; #buckets in indices[]
    size_t   elen;          // # of slots in entries[] (incl. deleted)
    size_t   ecapa;
    size_t   used;          // live entries (= elen - deleted)
    size_t   fill;          // indices[] used (= used + tombstones)
    uint64_t version;       // bumped on every mutation (insert/delete/clear/
                            // resize); iterators capture this and raise
                            // RuntimeError on mismatch (CPython parity for
                            // bpo-46615 — set/dict mutation during iteration).
};

struct pysobj {
    int type;
    union {
        bool b;
        double dbl;
        mpz_t mpz;
        struct { char *chars; size_t len; } str;
        struct { VALUE *items; size_t len; size_t capa; } list;        // also tuple
        struct pysdict *dict;
        struct { int64_t start, stop, step; } range;
        struct {
            struct Node *body;
            struct pysframe *env;
            const char *name;
            int nparams;            // total slots: pos-or-kw + *args + kwonly + **kw
            int n_pos_named;        // # of pos-or-kw params (before any *args)
            int n_pos_only;         // # of pos-only params (before `/`)
            VALUE *defaults;        // length nparams; (VALUE)0 ⇒ "required" sentinel
            const char **param_names;
            // All nlocals names — params first (matches param_names),
            // then non-param locals in slot order.  Used by locals() to
            // map frame slots back to source names.  Set by node_def /
            // node_lambda right after pys_make_func; NULL when nlocals==0.
            const char **local_names;
            int nlocals;
            bool leaf;
            bool has_varargs;       // a `*args` slot is present
            bool has_kwargs;        // a `**kwargs` slot is present
            bool is_generator;      // body contains `yield` — call returns
                                    // a PYS_T_GEN, body runs lazily
            bool is_async;          // `async def` — call returns a fake
                                    // coroutine wrapper (close / send /
                                    // throw / __await__).  Pystro doesn't
                                    // run an event loop, but the return
                                    // shape needs to satisfy code that
                                    // does `(async def f())().close()`
                                    // at module init (CPython types.py /
                                    // _collections_abc.py).
            VALUE defining_class;   // class this method was defined on
                                    // (PYS_NONE for non-method funcs) —
                                    // used for cooperative super()
            struct pysglobals *fglobals;  // captured globals at def time
            struct pysdict *attrs;   // user-set attributes (`f.x = 5`); lazy
            int first_line;          // source line of the `def` / `lambda` keyword
        } func;
        // PYS_T_MODULE: name + its globals.
        struct {
            const char *name;
            struct pysglobals *globals;
        } module;
        struct {
            pys_builtin_fn fn;
            const char *name;
            int min_argc, max_argc;
            // CPython parity: only function-like descriptors bind on
            // instance attribute access.  Free-function builtins (`open`,
            // `len`, ...) registered as class attributes do NOT bind.
            // Methods registered via `pys_class_add_method_as_method` set
            // this flag so they bind like Python functions.
            bool is_method;
        } builtin;
        struct {
            VALUE self;
            VALUE func;             // a func or builtin
        } bound;
        // staticmethod / classmethod / property wrap a single func.
        // For PYS_T_PROPERTY: `wrapped` is the getter; `setter` is the
        // optional setter; `doc_override` is an explicit doc string
        // (PYS_NONE when not set — `__doc__` then falls back to the
        // getter's docstring).
        struct { VALUE wrapped; VALUE setter; VALUE deleter;
                 VALUE doc_override; } wrap;
        // PYS_T_ITER: holds a `struct pys_iter` for stateful iteration.
        struct pys_iter *iter_state;
        // PYS_T_GEN: lazy generator (ucontext + body func + saved state).
        struct pysgen *gen;
        // PYS_T_FILE: a libc FILE* wrapper.
        struct {
            void *fp;          // FILE *
            char *path;        // duplicated for repr/__name
            bool  binary;
            bool  closed;
        } file;
        // PYS_T_COMPLEX: real + imag pair (CPython same).
        struct { double re; double im; } cpx;
        // PYS_T_SUPER: bound super proxy.  start_cls = the class to walk
        // FROM (exclusive); self = the bound instance.
        struct { VALUE start_cls; VALUE self; } super_;
        // PYS_T_SLICE: slice(start, stop, step).  Each VALUE may be PYS_NONE.
        struct { VALUE start; VALUE stop; VALUE step; } slice_;
        // PYS_T_MEMVIEW: borrowed view over bytes/bytearray.
        struct { VALUE source; size_t off; size_t len; } memview;
        struct pysclass cls;
        struct {
            struct pysobj *cls;
            struct pysdict *attrs;
            // For instances of a class that subclasses a built-in type
            // (e.g. `class M(list)`), `primary` holds the underlying
            // built-in value (list/dict/str/etc.).  Method dispatch on
            // builtin-inherited methods passes `primary` as self.
            VALUE primary;
        } inst;
    };
};

struct pysframe {
    struct pysframe *parent;
    // Slot name array (length matches `nslots`), populated by the call
    // dispatch so locals() can map slot index → source name without
    // walking back through the function value.  NULL for env-only frames
    // created outside a function call (e.g. eval).
    const char **slot_names;
    int nslots;
    VALUE slots[];
};

enum pys_state {
    PYS_STATE_NORMAL = 0,
    PYS_STATE_RETURN,
    PYS_STATE_RAISE,
    PYS_STATE_BREAK,
    PYS_STATE_CONTINUE,
};

// ---------------------------------------------------------------------------
// 制御フロー伝播の規約 (state-based、 setjmp/longjmp 不使用):
//
//   EVAL_node_* / pys_apply / 各 helper の戻り値:
//     != 0  → 正常値 (Python value: PYS_NONE/TRUE/FALSE/fixnum/flonum/ptr)
//     == 0  → 異常終了。 c->state を見て何が起きたかを判断:
//               PYS_STATE_RAISE     → 例外伝播中、 c->state_value に exc
//               PYS_STATE_RETURN    → return 中、    c->state_value に値
//               PYS_STATE_BREAK     → break 中
//               PYS_STATE_CONTINUE  → continue 中
//
// VALUE 0 は pystro の encoding 上どの型にも使われていない (fixnum は
// PYS_FIX(0) = 1、 flonum は encoded 0、 ヒープポインタは NULL = 0 を
// 使わない、 PYS_NONE/TRUE/FALSE は静的 singleton ポインタ) ので、
// 安全に "abnormal" sentinel として使える。
//
// hot path のチェックは `if (UNLIKELY(!r)) return 0;` の register-only
// 1 命令 (test rax, rax; je) で済み、 c->state の memory load を
// avoid できる。 c->state は 0 が伝播してきた点でだけ参照する。
// ---------------------------------------------------------------------------

// 0 を伝播 (任意 expression に使える)。 gcc statement expression を使用。
#define PYS_PROP(expr) ({                                       \
    VALUE _pys_prop_r = (expr);                                 \
    if (UNLIKELY(!_pys_prop_r)) return 0;                       \
    _pys_prop_r;                                                \
})

// 例外送出 (既に build 済み exception instance を投げる)。
#define PYS_RAISE(c, exc) do {                                  \
    (c)->state = PYS_STATE_RAISE;                               \
    (c)->state_value = (exc);                                   \
    return 0;                                                   \
} while (0)

// 例外送出 (class + format で build しつつ投げる)。 pys_raise_exc を
// statement-position で呼ぶ箇所を全部こちらに。 longjmp 経路なし。
#define PYS_RAISE_EXC(c, cls, ...) do {                         \
    pys_raise_exc((c), (cls), __VA_ARGS__);                     \
    return 0;                                                   \
} while (0)

// PYS_RAISE_EXC の void 関数版 (gcc 15 の -Wreturn-mismatch)。
#define PYS_RAISE_EXC_VOID(c, cls, ...) do {                    \
    pys_raise_exc((c), (cls), __VA_ARGS__);                     \
    return;                                                     \
} while (0)

// return value 設定。 pys_apply 出口で state == RETURN を見て unwrap。
#define PYS_RETURN(c, val) do {                                 \
    (c)->state = PYS_STATE_RETURN;                              \
    (c)->state_value = (val);                                   \
    return 0;                                                   \
} while (0)

// break / continue (loop body 内のみ valid)
#define PYS_BREAK(c)    do { (c)->state = PYS_STATE_BREAK;    return 0; } while (0)
#define PYS_CONTINUE(c) do { (c)->state = PYS_STATE_CONTINUE; return 0; } while (0)

struct pys_option {
    bool quiet;
    bool dump_ast;
    bool no_compiled_code;
    bool compile_first;
    bool aot_only;
    bool record_all;
};
extern struct pys_option OPTION;

struct gentry {
    const char *name;
    VALUE value;
    bool defined;
};

// Globals namespace (module-level).  Each module has its own
// `pysglobals`; functions capture a pointer to the one in scope at
// def-time, so cross-module calls see the right names.
struct pysglobals {
    struct gentry *entries;
    size_t size, capa;
    uint64_t serial;
};

// Inline cache stamped at every node_gref / node_gset call site.  The
// cache holds (serial, value): hot path is two 8-byte loads + a compare.
// Mutated by `pys_global_set` / `pys_global_define` via globals_serial bump.
struct gref_cache {
    uint64_t serial;
    int      idx;          // index into c->globals (-1 if not yet resolved)
};

// Inline cache for `o.method(args)`.  Hot path: if `recv` has the same
// type-tag as `type_tag`, call `fn` directly with `recv` prepended to
// argv.  This skips both the bound-method heap allocation and the
// strcmp scan through the per-type method registry.  Cache miss falls
// through to `pys_getattr` + `pys_apply`.
// Two layouts coexist (builtin vs polymorphic user-class instance):
//
//   type_tag != PYS_T_INSTANCE → builtin entry:
//       fn  = pys_builtin_fn called directly with [self, args]
//       u_cls[*] / u_fn[*] unused
//
//   type_tag == PYS_T_INSTANCE → polymorphic user-class entry:
//       fn  = unused (kept for backwards layout compatibility)
//       u_cls[i] = PYS_PTR(inst.cls), u_fn[i] = method VALUE for each
//       cached class.  4 entries with linear scan.  When all slots are
//       full and a new class arrives the oldest (slot 0) is evicted and
//       the rest shift down.
//
// Why 4 entries: deltablue/richards style polymorphism has 2-4 sibling
// subclasses (StayConstraint/EditConstraint/EqualityConstraint/...) at
// each `d.recalculate()` call site.  Monomorphic IC (1 slot) thrashes
// 100% on richards (measured 4.93M/4.93M).  A 4-way scheme captures
// virtually all call patterns we observe.
// Inline cache for binary operators (`a + b`, `a - b`, ...) when LHS
// is a user-class instance.  Stamped at each node_add / node_sub / etc.
// site.  Hot path: same class as last time → call the cached `__op__`
// directly, no MRO walk + strcmp.  raytrace's `Vector + Vector` was
// the motivating case (strcmp 22% of total runtime → IC reduces).
struct binop_cache {
    void *cls_ptr;          // PYS_PTR(a->inst.cls), or NULL if uninitialised
    void *fn;               // resolved __op__ method (PYS_T_FUNC VALUE cast)
};

#define PYS_METHOD_PIC_WAYS 4
struct method_cache {
    int   type_tag;        // PYS_T_xxx; -1 ⇒ uninitialised; PYS_T_INSTANCE ⇒ user-class PIC
    void *fn;              // builtin path only
    void *u_cls[PYS_METHOD_PIC_WAYS];   // user-class PIC: PYS_PTR(inst.cls) per slot
    void *u_fn [PYS_METHOD_PIC_WAYS];   // user-class PIC: method VALUE per slot
};

// 4-way polymorphic IC for `o.attr` on instances (see PYS_METHOD_PIC_WAYS
// in struct method_cache for the same pattern).  Per-class entries
// keyed by `(cls, shape_version)`; the stored eidx is the index in
// inst.attrs->entries[] for the attribute name this site looks up.
//
// Why 4-way + shape_version: the previous design used (cls_ptr, attrs_id,
// eidx) which caused 90% miss on deltablue / 55% on richards because
// every instance has its own attrs dict.  shape_version captures the
// "class layout unchanged" notion without per-instance noise.
// Polymorphic recv (mixed Constraint subclasses, etc.) needed 4-way to
// avoid thrashing.
#define PYS_ATTR_PIC_WAYS 4
struct attr_cache {
    void *u_cls [PYS_ATTR_PIC_WAYS];
    int32_t  u_eidx[PYS_ATTR_PIC_WAYS];
    uint32_t u_sv  [PYS_ATTR_PIC_WAYS];

    // Class-data attr cache (monomorphic).  When `recv` itself is a
    // class object (`Strength.WEAKEST`, `Strength.weakest_of`), there's
    // no instance dict to index — we want to memoize the resolved value
    // directly.  cls_recv is PYS_PTR(recv) (the class), valid iff
    // class_value != 0; bumped together with class shape_version.
    void *cls_recv;
    void *class_value;       // VALUE cast — the resolved class attr
    uint32_t cls_recv_sv;    // shape_version snapshot for invalidation

    // Instance-receiver, class-data attr cache (monomorphic).  When
    // `aes.T1` looks up a class-level table on an instance, pys_getattr
    // walks the MRO every time.  inst_ca_cls is the recv's class
    // pointer; inst_ca_val holds the cached lookup result (a stable
    // class data attr — list / dict / int etc., never a bound method
    // or property).  Bumped on class shape_version change.  Was 9% of
    // pyaes runtime in pys_class_lookup_method_slow.
    void *inst_ca_cls;
    void *inst_ca_val;
    uint32_t inst_ca_sv;

    // Per-call-site cached (key VALUE, hash) for the source-position's
    // attribute name.  pystro previously called `pys_make_str(name, ...)`
    // + `pys_hash(...)` on every fresh-instance attr_set, even though the
    // name is fixed at that source line.  Lazily filled on first slow
    // path (key_val == 0).  Invalidated never — name strings are immutable
    // for the life of the AST.
    void    *key_val;
    uint64_t key_hash;
};

typedef struct CTX_struct {
    struct pysframe *env;

    // Currently-active globals (= the running module's namespace).
    // Switched on cross-module function call.
    struct pysglobals *globals;

    int    state;
    VALUE  state_value;             // return value / raised exception
    VALUE  current_handling_exc;    // exception being handled (for __context__ chaining)
    int    raise_line;              // source line of the raise (best-effort)

    // While executing a `class C:` body, `current_class` holds the
    // class object so nested `def` ALLOC nodes register methods there
    // instead of globals.  PYS_NONE outside class-body scope.
    VALUE  current_class;

    // Updated on every node dispatch (via EVAL_ARG_CHECK in node.c).
    // Read by pys_raise_exc to stamp traceback frames.
    int    current_line;

    // While executing a method body, `method_class` is the class on
    // which the method was lexically defined — read by node_super
    // for cooperative MRO walking.  Saved/restored across nested
    // method calls.
    VALUE  method_class;

    // Currently-executing generator (NULL if not inside one).  yield
    // expressions read this to know which gen to swap back to.
    struct pysgen *current_gen;

    // Built-in exception classes (constructed once at install_builtins).
    // PYS_EXC_LIST(X) below enumerates every EXC_* field — useful for
    // save/restore across module imports (so caught exceptions match
    // by identity).
    VALUE EXC_Exception;
    VALUE EXC_TypeError;
    VALUE EXC_ValueError;
    VALUE EXC_NameError;
    VALUE EXC_IndexError;
    VALUE EXC_KeyError;
    VALUE EXC_ZeroDivisionError;
    VALUE EXC_AttributeError;
    VALUE EXC_RuntimeError;
    VALUE EXC_StopIteration;
    VALUE EXC_AssertionError;
    VALUE EXC_ImportError;
    VALUE EXC_ModuleNotFoundError;
    VALUE EXC_NotImplementedError;
    VALUE EXC_OSError;
    VALUE EXC_FileNotFoundError;
    VALUE EXC_FileExistsError;
    VALUE EXC_ProcessLookupError;
    VALUE EXC_ConnectionAbortedError;
    VALUE EXC_ConnectionRefusedError;
    VALUE EXC_ConnectionResetError;
    VALUE EXC_OverflowError;
    VALUE EXC_ArithmeticError;
    VALUE EXC_BaseException;
    VALUE EXC_SystemExit;
    VALUE EXC_KeyboardInterrupt;
    VALUE EXC_GeneratorExit;
    VALUE EXC_UnicodeError;
    VALUE EXC_UnicodeDecodeError;
    VALUE EXC_UnicodeEncodeError;
    VALUE EXC_UnicodeTranslateError;
    VALUE EXC_LookupError;
    VALUE EXC_FloatingPointError;
    VALUE EXC_ZeroDivisionError2;   // alias slot — unused
    VALUE EXC_RecursionError;
    VALUE EXC_MemoryError;
    VALUE EXC_BufferError;
    VALUE EXC_ReferenceError;
    VALUE EXC_SyntaxError;
    VALUE EXC_IndentationError;
    VALUE EXC_TabError;
    VALUE EXC_PermissionError;
    VALUE EXC_NotADirectoryError;
    VALUE EXC_IsADirectoryError;
    VALUE EXC_TimeoutError;
    VALUE EXC_BrokenPipeError;
    VALUE EXC_InterruptedError;
    VALUE EXC_ConnectionError;
    VALUE EXC_BlockingIOError;
    VALUE EXC_ChildProcessError;
    VALUE EXC_EOFError;
    VALUE EXC_StopAsyncIteration;
    VALUE EXC_UnboundLocalError;
    VALUE EXC_SystemError;
    VALUE EXC_PendingDeprecationWarning;
    VALUE EXC_BaseExceptionGroup;
    VALUE EXC_ExceptionGroup;
    VALUE EXC_Warning;
    VALUE EXC_DeprecationWarning;
    VALUE EXC_UserWarning;
    VALUE EXC_FutureWarning;
    VALUE EXC_RuntimeWarning;
    VALUE EXC_SyntaxWarning;
    VALUE EXC_ImportWarning;
    VALUE EXC_UnicodeWarning;
    VALUE EXC_BytesWarning;
    VALUE EXC_ResourceWarning;
    VALUE EXC_EncodingWarning;

#define PYS_EXC_LIST(X) \
    X(BaseException) X(Exception) X(SystemExit) X(KeyboardInterrupt) \
    X(GeneratorExit) X(StopIteration) X(StopAsyncIteration) \
    X(ArithmeticError) X(OverflowError) X(ZeroDivisionError) \
    X(FloatingPointError) X(AssertionError) X(AttributeError) \
    X(BufferError) X(EOFError) X(ImportError) X(ModuleNotFoundError) \
    X(LookupError) X(IndexError) X(KeyError) X(MemoryError) \
    X(NameError) X(UnboundLocalError) X(SystemError) X(RuntimeError) X(NotImplementedError) X(RecursionError) \
    X(SyntaxError) X(IndentationError) X(TabError) \
    X(TypeError) X(ValueError) X(UnicodeError) X(UnicodeDecodeError) \
    X(UnicodeEncodeError) X(UnicodeTranslateError) X(ReferenceError) X(OSError) X(FileNotFoundError) \
    X(FileExistsError) X(ProcessLookupError) X(ConnectionAbortedError) \
    X(ConnectionRefusedError) X(ConnectionResetError) \
    X(PermissionError) X(NotADirectoryError) X(IsADirectoryError) \
    X(TimeoutError) X(BrokenPipeError) X(InterruptedError) \
    X(ConnectionError) X(BlockingIOError) X(ChildProcessError) \
    X(Warning) X(DeprecationWarning) X(UserWarning) X(FutureWarning) \
    X(RuntimeWarning) X(SyntaxWarning) X(ImportWarning) X(UnicodeWarning) \
    X(BytesWarning) X(ResourceWarning) X(EncodingWarning) X(PendingDeprecationWarning) \
    X(BaseExceptionGroup) X(ExceptionGroup)

    // Synthetic type classes for things that don't have a builtin_ctor:
    VALUE TYPE_NoneType;
    VALUE TYPE_function;
    VALUE TYPE_builtin_function_or_method;
    VALUE TYPE_method;          // bound method
    VALUE TYPE_module;
    VALUE TYPE_slice;
    VALUE TYPE_ellipsis;
    VALUE TYPE_NotImplementedType;
    VALUE TYPE_memoryview;
    VALUE TYPE_generator;
    VALUE TYPE_property;
    VALUE TYPE_staticmethod;
    VALUE TYPE_classmethod;
    VALUE TYPE_super;
    VALUE TYPE_cell;
    VALUE TYPE_traceback;
    VALUE TYPE_frame;

    // True class objects for built-in types — set by install_builtins.
    // type(5) returns TYPE_int; isinstance(5, int) compares against
    // TYPE_int; class M(int): pass takes TYPE_int as its base.  These
    // are stored both here (for fast access) and in `globals` under
    // their normal names ("int", "str", ...).
    VALUE TYPE_type;
    VALUE TYPE_object;
    VALUE TYPE_int;
    VALUE TYPE_float;
    VALUE TYPE_complex;
    VALUE TYPE_bool;
    VALUE TYPE_str;
    VALUE TYPE_bytes;
    VALUE TYPE_bytearray;
    VALUE TYPE_list;
    VALUE TYPE_tuple;
    VALUE TYPE_dict;
    VALUE TYPE_set;
    VALUE TYPE_frozenset;
    VALUE TYPE_range;

    // Mini call-stack for traceback on uncaught exception.  pys_apply
    // pushes the function name on entry and pops on exit.  Capped to
    // 1024 frames; deeper recursion just truncates.
    const char *call_stack[1024];
    int         call_stack_line[1024];  // line where this frame is currently executing
    int         call_top;
    int         recursion_limit;       // raises RecursionError when exceeded
} CTX;

extern struct pysobj PYS_NONE_OBJ, PYS_TRUE_OBJ, PYS_FALSE_OBJ;
#define PYS_NONE  PYS_OBJ_VAL(&PYS_NONE_OBJ)
#define PYS_TRUE  PYS_OBJ_VAL(&PYS_TRUE_OBJ)
#define PYS_FALSE PYS_OBJ_VAL(&PYS_FALSE_OBJ)

// Type predicates.
static inline bool pys_is_none(VALUE v)    { return v == PYS_NONE; }
static inline bool pys_is_bool(VALUE v)    { return v == PYS_TRUE || v == PYS_FALSE; }
static inline bool pys_is_fix(VALUE v)     { return PYS_IS_FIXNUM(v); }
static inline bool pys_is_heap_float(VALUE v) { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_FLOAT; }
static inline bool pys_is_float(VALUE v)   { return PYS_IS_FLONUM(v) || pys_is_heap_float(v); }
static inline bool pys_is_bignum(VALUE v)  { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_BIGNUM; }
static inline bool pys_is_int(VALUE v)     { return pys_is_fix(v) || pys_is_bignum(v); }
static inline bool pys_is_str(VALUE v)     { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_STR; }
static inline bool pys_is_bytes(VALUE v)   { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_BYTES; }
static inline bool pys_is_bytearray(VALUE v){ return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_BYTEARRAY; }
static inline bool pys_is_byteseq(VALUE v) { return pys_is_bytes(v) || pys_is_bytearray(v); }
static inline bool pys_is_module(VALUE v)  { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_MODULE; }
static inline bool pys_is_list(VALUE v)    { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_LIST; }
static inline bool pys_is_tuple(VALUE v)   { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_TUPLE; }
static inline bool pys_is_dict(VALUE v)    { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_DICT; }
static inline bool pys_is_set(VALUE v)     { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_SET; }
static inline bool pys_is_frozenset(VALUE v){ return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_FROZENSET; }
static inline bool pys_is_any_set(VALUE v) { return pys_is_set(v) || pys_is_frozenset(v); }
static inline bool pys_is_range(VALUE v)   { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_RANGE; }
static inline bool pys_is_file(VALUE v)    { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_FILE; }
static inline bool pys_is_complex(VALUE v) { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_COMPLEX; }
static inline bool pys_is_super(VALUE v)   { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_SUPER; }
static inline bool pys_is_func(VALUE v)    { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_FUNC; }
static inline bool pys_is_builtin(VALUE v) { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_BUILTIN; }
static inline bool pys_is_bound(VALUE v)   { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_BOUND_METHOD; }
static inline bool pys_is_class(VALUE v)   { return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_CLASS; }
static inline bool pys_is_instance(VALUE v){ return PYS_IS_PTR(v) && PYS_PTR(v)->type == PYS_T_INSTANCE; }
static inline bool pys_is_callable(VALUE v) {
    return pys_is_func(v) || pys_is_builtin(v) || pys_is_bound(v) || pys_is_class(v);
}

// Python truthiness.
extern bool pys_is_truthy_instance(VALUE v);     // dispatches __bool__/__len__
static inline bool
pys_is_truthy(VALUE v)
{
    if (v == PYS_NONE || v == PYS_FALSE) return false;
    if (PYS_IS_FIXNUM(v)) return PYS_FIXVAL(v) != 0;
    if (PYS_IS_FLONUM(v)) return pys_flonum_to_double(v) != 0.0;
    struct pysobj *o = PYS_PTR(v);
    switch (o->type) {
      case PYS_T_FLOAT:  return o->dbl != 0.0;
      case PYS_T_BIGNUM: return mpz_sgn(o->mpz) != 0;
      case PYS_T_COMPLEX: return o->cpx.re != 0.0 || o->cpx.im != 0.0;
      case PYS_T_STR:    return o->str.len != 0;
      case PYS_T_BYTES:
      case PYS_T_BYTEARRAY: return o->str.len != 0;
      case PYS_T_LIST:
      case PYS_T_TUPLE:  return o->list.len != 0;
      case PYS_T_DICT:   return o->dict->used != 0;
      case PYS_T_SET:
      case PYS_T_FROZENSET: return o->dict->used != 0;
      case PYS_T_RANGE: {
          if (o->range.step > 0) return o->range.start < o->range.stop;
          return o->range.start > o->range.stop;
      }
      case PYS_T_INSTANCE: return pys_is_truthy_instance(v);
      default:          return true;
    }
}

// Allocators / builders.
struct pysobj *pys_alloc(int type);
VALUE pys_make_float (double d);
VALUE pys_make_int_bignum(int64_t v);              // out-of-line bignum slow path
VALUE pys_make_bignum(mpz_srcptr z);

// Inlinable int boxing.  Almost all `pys_make_int` calls produce
// fixnums; the bignum path only runs on actual overflow.  Keeps
// SD-baked range / counter loops off a PLT call into runtime.c.
static inline VALUE
pys_make_int(int64_t v)
{
    if (LIKELY(v >= PYS_FIXNUM_MIN && v <= PYS_FIXNUM_MAX)) return PYS_FIX(v);
    return pys_make_int_bignum(v);
}
VALUE pys_make_str   (const char *s, size_t len);
VALUE pys_make_str_take(char *s, size_t len);      // takes ownership
VALUE pys_make_bytes (const char *s, size_t len);
VALUE pys_make_bytearray(const char *s, size_t len);
VALUE pys_make_list  (VALUE *items, size_t n);     // copies items; capa=max(n,4)
VALUE pys_make_tuple (VALUE *items, size_t n);
VALUE pys_make_dict  (void);
VALUE pys_make_set   (void);
VALUE pys_make_frozenset(void);
VALUE pys_make_range (int64_t start, int64_t stop, int64_t step);
VALUE pys_make_func  (struct Node *body, struct pysframe *env,
                     const char *name, int nparams, int n_pos_named,
                     int nlocals, VALUE *defaults_per_slot, bool leaf,
                     const char **param_names,
                     bool has_varargs, bool has_kwargs,
                     bool is_generator);
VALUE pys_make_builtin(const char *name, pys_builtin_fn fn, int min_argc, int max_argc);
VALUE pys_make_bound (VALUE self, VALUE func);
VALUE pys_make_class (const char *name, VALUE base, bool is_exception);
VALUE pys_make_instance(VALUE cls);

// Frame.
struct pysframe *pys_new_frame(struct pysframe *parent, int nslots);

// Globals.
void  pys_global_define(CTX *c, const char *name, VALUE v);
VALUE pys_global_ref   (CTX *c, const char *name);
void  pys_global_set   (CTX *c, const char *name, VALUE v);
bool  pys_global_has   (CTX *c, const char *name);

// Apply.  The fast path (closure with matching arity) is `static inline`
// in node.h; everything else routes here.
VALUE pys_apply_slow(CTX *c, VALUE fn, int argc, VALUE *argv);

// Display + repr.
void  pys_display(FILE *fp, VALUE v, bool repr);
VALUE pys_to_str(CTX *c, VALUE v);
VALUE pys_to_repr(CTX *c, VALUE v);

// Error / raise.
__attribute__((noreturn,format(printf,2,3)))
void pys_error(CTX *c, const char *fmt, ...);
// pys_raise_exc — set state=RAISE, state_value=new exception, no longjmp.
// Caller (or PYS_RAISE_EXC macro) is responsible for early return.
__attribute__((format(printf,3,4)))
void pys_raise_exc(CTX *c, VALUE cls, const char *fmt, ...);

// Numeric tower.
VALUE pys_add (CTX *c, VALUE a, VALUE b);
VALUE pys_sub (CTX *c, VALUE a, VALUE b);
VALUE pys_mul (CTX *c, VALUE a, VALUE b);
VALUE pys_truediv(CTX *c, VALUE a, VALUE b);
VALUE pys_fdiv(CTX *c, VALUE a, VALUE b);
VALUE pys_mod (CTX *c, VALUE a, VALUE b);
VALUE pys_pow (CTX *c, VALUE a, VALUE b);
VALUE pys_neg (CTX *c, VALUE a);
VALUE pys_bit_and(CTX *c, VALUE a, VALUE b);
VALUE pys_bit_or (CTX *c, VALUE a, VALUE b);
VALUE pys_bit_xor(CTX *c, VALUE a, VALUE b);
VALUE pys_bit_inv(CTX *c, VALUE a);
VALUE pys_lshift (CTX *c, VALUE a, VALUE b);
VALUE pys_rshift (CTX *c, VALUE a, VALUE b);
int   pys_cmp (CTX *c, VALUE a, VALUE b);
VALUE pys_eq  (CTX *c, VALUE a, VALUE b);
bool  pys_eq_bool(CTX *c, VALUE a, VALUE b);

// Containers.
VALUE pys_list_get   (CTX *c, VALUE list, VALUE idx);    // also tuple/str
VALUE pys_list_set   (CTX *c, VALUE list, VALUE idx, VALUE val);
VALUE pys_list_slice (CTX *c, VALUE seq, VALUE start, VALUE stop, VALUE step);
void  pys_list_slice_set(CTX *c, VALUE seq, VALUE start, VALUE stop, VALUE step, VALUE val);
void  pys_list_append(CTX *c, VALUE list, VALUE v);
size_t pys_seq_len   (CTX *c, VALUE v);
VALUE pys_dict_get   (CTX *c, VALUE d, VALUE key);
void  pys_dict_set   (CTX *c, VALUE d, VALUE key, VALUE val);
bool  pys_dict_has   (CTX *c, VALUE d, VALUE key);
bool  pys_dict_remove(CTX *c, VALUE d, VALUE key);
uint64_t pys_hash_slow(CTX *c, VALUE v);

// Inlinable fast-path hash.  CPython parity: `hash(int) == int` (with
// -1 → -2 special case), so user classes that override __hash__ to
// return a value matching another key's hash collide as expected.
// Whole-int floats / Decimal / Fraction normalise to int before hashing.
static inline uint64_t
pys_hash(CTX *c, VALUE v)
{
    if (PYS_IS_FIXNUM(v)) {
        int64_t k = PYS_FIXVAL(v);
        // CPython: hash(-1) == -2 to keep -1 reserved as the "error"
        // sentinel.  We don't use -1 for errors, but matching keeps
        // mixed-key dicts (where one key is hash(-1) from CPython
        // userland and another is hash(BadCmp)=-2) consistent.
        if (k == -1) k = -2;
        return (uint64_t)k;
    }
    return pys_hash_slow(c, v);
}

// Membership: `x in y`.
bool pys_contains(CTX *c, VALUE container, VALUE v);

// Attribute access.
VALUE pys_getattr(CTX *c, VALUE v, const char *name);
VALUE pys_getattr_optional(CTX *c, VALUE v, const char *name);
void  pys_setattr(CTX *c, VALUE v, const char *name, VALUE val);

// Method-call support: `o.m(...)` resolves to a callable; for instance
// methods we wrap as bound; for built-in type methods (str.split, ...)
// we look up via an opaque per-type table.
VALUE pys_builtin_method(CTX *c, VALUE recv, const char *name);

// Iteration: returns an opaque iterator handle; `pys_iter_next` returns
// PYS_NONE on stop (and sets *done=true), else the next element.
struct pys_iter {
    int kind;               // 0=list/tuple, 1=str, 2=range, 3=dict, 4=callable+sentinel,
                            // 8=enumerate, 9=zip, 10=map, 11=filter, 5=user-iter, 13=__getitem__
    VALUE container;        // callable for kind=4; inner func for kind=10/11
    int64_t i;
    int64_t end;
    int64_t step;
    VALUE sentinel;         // kind=4 only
    // For wrapping iterators (enumerate/zip/map/filter): inner pys_iter array.
    struct pys_iter *inner;  // NULL for non-wrapping kinds
    int n_inner;            // # of inner iters (zip)
    // Cache for kind=5 (user iter): __next__ method, resolved once at
    // init.  Without this every call to pys_iter_next does a strcmp
    // scan through the class methods table.
    VALUE next_m;
    // Snapshot of pysdict.version at iteration start (kind=3 dict/set).
    // pys_iter_next checks against the live container and raises
    // RuntimeError on mismatch — CPython parity for bpo-46615.
    uint64_t version_snapshot;
};
void pys_iter_init(CTX *c, struct pys_iter *it, VALUE iterable);
bool pys_iter_next(CTX *c, struct pys_iter *it, VALUE *out);

// Try-handler descriptor.  The parser packs an array of these into the
// global PYS_HANDLERS table; node_try walks `nhandlers` of them
// starting at `handlers_idx`.
struct pyshandler {
    struct Node *exc_class;     // NULL ⇒ bare except (catch all)
    struct Node *body;
    const char  *name;          // NULL ⇒ no `as name`
    bool         name_is_global;
    int          name_slot;
    bool         is_star;       // `except*` — PEP 654 exception group
};

// Unpack-assignment target.
struct pyunpack_target {
    bool        is_local;
    bool        is_starred;     // `*rest` — captures the slice
    int         slot;
    const char *global_name;
};

bool pys_exc_matches(CTX *c, VALUE exc, VALUE cls);
void pys_unpack_assign(CTX *c, struct pyunpack_target *t, uint32_t n, VALUE rhs);
void pys_class_add_method(CTX *c, VALUE cls, const char *name, VALUE fn);

// Side tables populated by the parser, consumed by node_eval.c.
struct Node;
extern struct Node            **PYS_NODE_TABLE;
extern struct pyshandler        *PYS_HANDLERS;
extern struct pyunpack_target  *PYS_UNPACK_TARGETS;
extern const char             **PYS_NAME_TABLE;     // bag of param name lists for node_def
extern const char             **PYS_LOCAL_NAMES_TABLE; // bag of all-locals name lists for node_def/lambda

// One kwarg entry: a name and the AST node producing the value.  Both
// node_call_kw and the `**dict` expansion path share the type.
struct pyskwarg {
    const char *name;
    struct Node *value;
};
extern struct pyskwarg          *PYS_KWARGS;

// Call-site argument with spread support.  kind:
//   0 = positional (single value)
//   1 = `*expr` — expand iterable into positional slots
//   2 = `name=expr` (single kwarg)
//   3 = `**expr` — expand dict into kwargs
struct pyspread_arg {
    int          kind;
    const char  *name;
    struct Node *node;
};
extern struct pyspread_arg     *PYS_SPREADS;

// One default-arg entry: a slot index in the param list plus the AST
// node producing the default value.  Used by node_def / node_lambda.
struct pysdefault {
    int          slot;
    struct Node *expr;
};
extern struct pysdefault        *PYS_DEFAULTS;

// match / case patterns.  The parser packs a tree of patterns into
// PYS_PATTERNS and gives node_match a starting index per case.
enum pys_pat_kind {
    PYPAT_LITERAL = 0,    // pre-evaluated literal value
    PYPAT_CAPTURE,        // name binding (any value matches)
    PYPAT_WILDCARD,       // `_`
    PYPAT_OR,             // children union — first matching wins
    PYPAT_SEQUENCE,       // [a, b, ...] / (a, b, ...)
    PYPAT_CLASS,          // ClassName() — isinstance check
    PYPAT_CLASS_ARGS,     // ClassName(attr=pat, ...) — isinstance + attr check
    PYPAT_MAPPING,        // {"k": pat, ...} — dict with required keys
    PYPAT_VALUE,          // dotted name read at match time (e.g. Color.RED)
    PYPAT_STAR,           // *NAME inside a sequence — captures the rest
    PYPAT_AS,             // pat as NAME — bind NAME if pat matches
};
struct pyspat {
    int kind;
    struct Node *literal;       // PYPAT_LITERAL / PYPAT_VALUE / PYPAT_CLASS / PYPAT_CLASS_ARGS
    int slot;                   // PYPAT_CAPTURE: local slot, -1 if global
    const char *name;           // PYPAT_CAPTURE: global name (when slot=-1)
    int first_child;            // OR / SEQUENCE / CLASS_ARGS / MAPPING: index into PYS_PATTERNS
    int nchildren;
    struct Node **keys;         // PYPAT_MAPPING: key NODE *exprs, length nchildren
    const char **attrs;         // PYPAT_CLASS_ARGS: attr name per child
    // PYPAT_MAPPING: **rest capture.  rest_slot = -2 ⇒ absent, -1 ⇒
    // global name (in rest_name), >=0 ⇒ local slot.  rest_name is also
    // -1 for **_ (allowed but doesn't bind).
    int          rest_slot;
    const char  *rest_name;
};
extern struct pyspat *PYS_PATTERNS;

struct pyscase {
    int          pat_idx;       // root pattern in PYS_PATTERNS
    struct Node *guard;         // optional `if guard` (NULL = none)
    struct Node *body;
};
extern struct pyscase *PYS_CASES;

#endif // PYS_CONTEXT_H
