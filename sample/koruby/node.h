/* koruby v2 — node.h: AST types + EVAL/DISPATCH declarations. */

#ifndef KORUBY_NODE_H
#define KORUBY_NODE_H 1

#include "context.h"
#include "precise_gc/gc.h"
#include "astro_hole.h"
#include "astro_buf.h"

#ifndef ASTRO_SD_INLINE_ATTR   /* KORUBY_POOL=0: astro_hole.h defines it only for the hole builds */
#define ASTRO_SD_INLINE_ATTR
#endif

typedef struct Node NODE;
typedef RESULT (*node_dispatcher_func_t)(CTX *c, NODE *n, korb_value *slots);
typedef uint64_t node_hash_t;

void INIT(void);
node_hash_t HASH(NODE *n);
RESULT EVAL(CTX *c, NODE *n, korb_value *slots);
void DUMP(FILE *fp, NODE *n, bool oneline);
NODE *OPTIMIZE(NODE *n);
void SPECIALIZE(FILE *fp, NODE *n);

/* one H (h1proto): D (kind hints, cold marks) is in HASH_; the code store's PG naming is never enabled */
#define HORG(n) HASH(n)
#define HOPT(n) HASH(n)

#define ASTRO_SPEC_SKIP(n) ((n)->head.flags.pg_cold)   /* a cold child (D from P): astro_code_store.c's SPECIALIZE */
/* profile spec §6: a PGSD's inline/indirect choices are fixed before its key (node.c's korb_spec_plan) */
bool korb_spec_plan(struct Node *entry, uint32_t budget);
#define ASTRO_SPEC_PLAN(e, budget) korb_spec_plan((e), (budget))
#define ASTRO_SPEC_PLANNED_IND(n) ((n)->head.flags.plan_ind)
#define DISPATCHER_NAME(n) \
    ((n)->head.flags.no_inline ? (#n "->head.dispatcher") : (n)->head.dispatcher_name)

NODE *code_repo_find(node_hash_t h);
void code_repo_add(const char *name, NODE *body, bool force);
/* a row exactly as a parse registered it (a prelude builder's replay: its split rows come along as rows of their own) */
void code_repo_append(const char *name, NODE *body, bool skip);
/* the prelude builder's replay of what the parse noted outside the tree */
void korb_lit_note_hash(struct korb_vm *vm, uint32_t h);
void korb_optent_restore(struct korb_vm *vm, const struct Node *body, struct Node **es, uint32_t es_n, struct Node *blk,
                         struct Node *kw, struct Node *kwd, struct Node *dm, struct Node **res);
/* A required file's parse, prebuilt (main.c koruby_ra_load, req_ast.so): its builder and what the parse noted outside
 * the tree.  Node ids index `nodes`; every list ends with id -1 (or s NULL). */
struct koruby_ra_sym { const char *s; uint32_t n; uint8_t enc; uint32_t h; };   /* h: korb_sym_name_hash at the bake (0: none) */
struct koruby_ra_repo { const char *name; int id; unsigned char skip; };
struct koruby_ra_enc { const char *name; uint32_t idx; };   /* an encoding the parse used beyond the fixed three: its bake index */
struct koruby_ra_srcloc { int id; uint32_t file, line; };
struct koruby_ra_range { int id; uint32_t start_col, end_line, end_col; };
struct koruby_ra_trace { int id; uint32_t line, body_line, end_line; int32_t id_off; uint8_t kind; };
struct koruby_ra_lead { int id; uint32_t fs; };
struct koruby_ra_file {
    const char *path;
    uint64_t size, digest, hash;                 /* hash: HASH of the root (a check compares it) */
    struct Node *(*build)(CTX *);
    struct Node **nodes;
    uint32_t n_nodes, locals;
    int root;
    const struct koruby_ra_sym *syms, *files, *tl_names, *ub_names;
    const struct koruby_ra_repo *repo;
    const struct koruby_ra_srcloc *srclocs;
    const struct koruby_ra_range *ranges;
    const struct koruby_ra_trace *traces;
    const struct koruby_ra_lead *leads;
    const uint32_t *lits;                        /* ends with 0 */
    const int *optent, *dms;                     /* optent rows as the prelude's; dms: define_method blocks' entries */
    const char *warns;
    uint32_t warns_len, n_tl;
    bool lambda_any, thread_any;
    const struct koruby_ra_sym *xsyms;           /* the builder's names from before this file (emb_ids after syms) */
    const struct koruby_ra_enc *encs;            /* ends with name NULL; a run giving one another index parses */
    const uint64_t *hv;                          /* HASH of node i at the bake, where bit i of hok is set */
    const uint32_t *hok;
};
struct korb_vm;
/* the builder's hashes onto its nodes (not under P or a bake); KORUBY_AST_HASH_CHECK=1 compares them instead */
void koruby_ast_hash_apply(struct korb_vm *vm, struct Node *const *nodes, uint32_t n, const uint64_t *hv, const uint32_t *hok, const char *name);
void koruby_pa_hash_apply_tbl(struct korb_vm *vm, struct Node *const *nodes, uint32_t n, const uint64_t *hv, const uint32_t *hok);
struct koruby_ra_snap;
struct koruby_ra_snap *koruby_ra_begin(CTX *c);   /* NULL unless emitting */
NODE *koruby_ra_load(CTX *c, const char *src, size_t len, const char *fname);   /* NULL: not prebuilt, parse it */
void koruby_ra_end(CTX *c, struct koruby_ra_snap *s, NODE *ast, const char *fname, const char *src, size_t len);
void koruby_ra_note_dm(struct korb_vm *vm, NODE *entry);
void koruby_ra_note_lit(struct korb_vm *vm, uint32_t h);    /* emit only: a mark the file sets (req_ast.so replays them all) */
void koruby_ra_note_ub(struct korb_vm *vm, uint32_t mid);
void koruby_ra_note_enc(struct korb_vm *vm, uint32_t idx);
void koruby_parse_replay_toplevel(CTX *c, const char *fname, const struct koruby_ra_sym *names, uint32_t n);
void koruby_parse_replay_lead(struct korb_vm *vm, NODE *body, uint32_t frame_size);

struct NodeHead {
    struct NodeFlags {
        bool has_hash_value : 1;
        bool has_hash_opt : 1;      /* referenced by astro_code_store.c (PGC path) */
        bool is_specialized : 1;
        bool is_specializing : 1;
        bool is_dumping : 1;
        bool no_inline : 1;
        bool is_vcall : 1;          /* bare identifier (`foo`): a miss is NameError */
        bool yield_simple : 1;      /* node_entry block: korb_block_yield's fast path applies (set on first yield) */
        bool lambda_lit : 1;        /* node_entry: a `-> {}` / `lambda {}` literal's body (an eval'd `return` stops there) */
        bool thread_body : 1;       /* node_entry: the block of a Thread.new — a `break` in it has nowhere to go */
        bool has_def : 1;           /* node_entry block: its own body runs a plain `def` (korb_note_blk_definee) */
        bool ty_observed : 1;       /* ty_l / ty_r hold this site's kind observed by a collecting run (K0, send sites) */
        bool pg_cold : 1;           /* D: a cold child — the bake leaves it to its dispatcher (korb_prof.c) */
        bool plan_ind : 1;          /* korb_spec_plan made this child indirect (cold, budget or cycle); its no_inline is the plan's */
        uint8_t ty_l, ty_r;         /* bit (kind - 1) per korb_ty_kind seen (a body can be the site itself, so not head.line) */
        uint8_t sd_inl;             /* node_send: which AOT-only inline body its SD calls (enum korb_sdi, 0 = none) */
        bool ty_poly : 1;           /* @kind_profile: the interp's slot saw two values (ty_hint reads 0) */
        bool pg_room : 1;           /* @pg_variant: allocated at the variant's size (korb_pg_make) */
        bool pa_above : 1;          /* prelude_ast.so: an SD of this node reaches a body not built yet (korb_pa_ready) */
        uint8_t ty_hint;            /* @kind_profile: the interp's slot value (0 = unvisited or poly); not the bake's ty_l / ty_r */
        uint8_t pg_hint;            /* D: the kind slot's value a profile put on this node (0 = generic); in H */
    } flags;
    const struct NodeKind *kind;
    node_hash_t hash_value;
    node_hash_t hash_opt;       /* PGC identity — unused in M0 */
    int32_t line;               /* PGC index key — unused in M0 */
    uint32_t nholes;            /* SPECIALIZE-time: hole count of this subtree's SD */
    const char *dispatcher_name;
    node_dispatcher_func_t dispatcher;
    const astro_hole_t *pool;   /* hole table of this SD instance (idea_code_store.md §2.4) */
};
_Static_assert(sizeof(struct NodeFlags) <= 8, "NodeFlags must not grow the node head");
/* NodeHead carries pool/nholes: enables the framework's pool-mode paths. */
#define ASTRO_NODEHEAD_POOL 1

/* Block/lambda parameter introspection (Proc#parameters) — built once at parse
 * time and hung off node_entry.param_info; read ONLY by the cold #parameters
 * method, so it adds nothing to the call/yield hot path.  kind: 0 req, 1 opt,
 * 2 rest, 3 keyreq, 4 key, 5 keyrest, 6 block, 7 nokey (`**nil`),
 * 8 noblock (`&nil`).  name=0 → anonymous. */
struct korb_param_entry { uint8_t kind; uint32_t name; };
struct korb_param_info  { uint32_t n; uint8_t r2k; struct korb_param_entry e[]; };   /* r2k: Proc#ruby2_keywords — per ISEQ, so a dup'd Proc shares it */

/* `&nil` is always the last entry, so the "refuses a block" test is one load. */
static inline bool
korb_pi_no_block(const void *const param_info)
{
    const struct korb_param_info *const pi = (const struct korb_param_info *)param_info;
    return pi != NULL && pi->n != 0 && pi->e[pi->n - 1].kind == 8;
}

/* Local-variable NAMES of one ISEQ scope, indexed by frame slot — built once at
 * parse time and hung off the scope's entry: korb_method.locals_info for a
 * method, node_entry.locals_info for a block / class body / lambda.  This is
 * what lets C name the locals of an arbitrary live frame (debugger): the frame
 * identity cell gives the entry, the entry gives the names.  names[i] == 0 is an
 * anonymous slot; slots at or past `n` are synthetic temporaries and never
 * named.  Cold-read only, so it costs nothing on any call path. */
struct korb_locals_info { uint32_t n; uint32_t names[]; };

/* Binding scope table (parse.c kp_binding_scope_tbl): set on a triple's DEPTH
 * word for an implicit parameter (`it`), which #implicit_parameter_* reaches
 * but #local_variable_* must not see. */
#define KORB_BIND_IMPLICIT 0x80000000u
/* …and for an anonymous parameter slot (`*`, `**`, `&`, `...`): only an eval'd
 * string's forwarding reaches it, never #local_variable_* */
#define KORB_BIND_ANON     0x40000000u
#define KORB_BIND_DEPTH(t) ((t)[1] & ~(KORB_BIND_IMPLICIT | KORB_BIND_ANON))

/* Inline ivar slot-cache — embedded in @ivar nodes via @ref.  Monomorphic:
 * caches the last hit slot; validated by `ivars[2*slot] == name_sym` so it is
 * GC-safe (no class pointer) and self-correcting across object layouts. */
struct korb_ivcache {
    uint32_t shape_id;   /* object shape this entry is valid for (0 = empty/invalid), or KORB_IVC_CLASS */
    int32_t  slot;       /* ivar index in the values array; for a class, the pair index in its class_ivars hash */
    uint32_t from_shape; /* node_ivar_set: the shape that transitions to shape_id by adding this ivar (0 = none) */
    uint32_t flags;      /* 0, KORB_IVC_MULTI or KORB_IVC_FROM_P */
    uint32_t sck;        /* KORB_SCK_LEAD or 0, put on by the parser (docs/profile_spec.md §13.7); in H with FROM_P */
    const void *home;    /* an SD's copy of a LEAD site only: where the node's cache is (KORB_SCK_HOME) */
};
/* §13.7.  LEAD: a def body's first self ivar site, with nothing before it that a rerun would repeat (the parser marks it
 * by the tree's form, kp_def_lead).  In an SD's copy its miss reruns the body in the interp (korb_selfck_redo), so no
 * path from a miss comes back into the SD: the C compiler sees that the sites after it repeat tests that held. */
#define KORB_SCK_LEAD     1u
#define KORB_SCK_BAKED(ic, b) (__builtin_constant_p((ic)->sck) && ((ic)->sck & (b)))
#define KORB_IVC_MULTI  1u   /* a refill replaced another shape: the profile leaves the site alone */
#define KORB_IVC_FROM_P 2u   /* filled from P: never written again, in H and baked as constants (as KORB_IVG_FROM_P) */
#define KORB_IVC_BAKED(ic) (__builtin_constant_p((ic)->flags) && ((ic)->flags & KORB_IVC_FROM_P))
/* an SD's copy whose site saw no transition: the cached-transition test folds away */
#define KORB_IVC_NO_TR(ic) (__builtin_constant_p((ic)->from_shape) && (ic)->from_shape == 0)
/* an SD's copy whose site saw a transition (from_shape is a hole, not the constant 0): the transition is tested first */
#define KORB_IVC_TR_BAKED(ic) (KORB_IVC_BAKED(ic) && !KORB_IVC_NO_TR(ic))
/* node_cvar_get's: in one method (key = its frame identity, which fixes the lexical cref) the @@x it read —
 * the defining class and the pair's position in its cvars hash.  Valid while no class variable was
 * defined / removed (cvar_serial), no MRO changed and no GC moved the class (method_serial). */
struct korb_cvcache {
    uint64_t   serial;     /* method_serial */
    uint64_t   cvserial;   /* cvar_serial */
    uint64_t   mro;        /* mro_serial */
    korb_value key;        /* the method frame's identity cell (KORB_FID_METHOD) */
    korb_value owner;      /* the class whose cvars hold it */
    int32_t    idx;
};
#define KORB_IVC_CLASS UINT32_MAX   /* never a real shape id: the receiver was a class (validated by the key at `slot`) */
/* node_ivar_get's: four shapes in the order they came (no LRU, a hit writes nothing; a profile reads them as seen).
 * slot -1: the shape has no such ivar (the read is nil; never in entry 0).  Entries 0-1 are tested in the node, 2-3 in
 * korb_ivar_get_alt.  COMPILED_CONST (docs/profile_spec.md §13): filled from P (KORB_IVG_FROM_P) it is read only, in an
 * SD a constant copy (shape ids are holes, slots baked into H). */
struct korb_ivgcache {
    uint32_t shape_id;   /* as korb_ivcache (or KORB_IVC_CLASS) */
    int32_t  slot;
    uint32_t shape_id2;  /* the second shape that came (at a mega site entry 0 is the last one) */
    int32_t  slot2;      /* -1: absent */
    uint32_t shape_id3, shape_id4;
    int32_t  slot3, slot4;
    uint32_t flags;      /* 0, KORB_IVG_MEGA or KORB_IVG_FROM_P (one of them: P fills only a site it saw with at most 4 shapes) */
    uint32_t sck;        /* as korb_ivcache */
    const void *home;
};
#define KORB_IVG_ENTRIES 4
#define KORB_IVG_MEGA   1u   /* a fifth shape came (walked each time): the profile's megamorphic mark */
#define KORB_IVG_FROM_P 2u   /* filled from P: never written again, in H and baked as constants */
/* an SD's constant copy of a P-filled cache (folds to 0 in the interp, where korb_ivar_get_alt writes nothing to it) */
#define KORB_IVG_BAKED(ic) (__builtin_constant_p((ic)->flags) && ((ic)->flags & KORB_IVG_FROM_P))
#define KORB_SHAPE_NONE INT32_MIN   /* slot of an unused entry of a P-filled cache: the SD's test folds away */
/* an operand the interp reads and writes and an SD bakes as of its binding (koruby_gen.rb COMPILED_TYPES) */
#define COMPILED_CONST

/* Inline constant cache — embedded in const-read nodes via @ref.  The VM const
 * table is append-only, so a name's index is permanent once assigned; we cache
 * idx+1 (0 = empty) and never need to revalidate (const_vals[idx] is re-derived
 * each read, so reassignment and GC-forwarding are both seen). */
/* node_gvar_get's cache: the global's cell in vm->const_vals, valid while const_serial is unchanged (0 never matches) */
struct korb_gvarcache {
    const korb_value *cell;
    uint64_t serial;
};
/* node_const_path's cache (`A::B`): the owner by its GC-stable class serial */
struct korb_cpcache {
    uint32_t idx_plus1;
    uint32_t parent_serial;
    uint64_t serial;          /* vm->const_serial; private_constant / deprecate_constant bump it too */
};

struct korb_constcache {
    uint32_t idx_plus1;
    /* vm->const_serial the entry was resolved under: an include/prepend or a
     * newly defined constant can change which entry the name resolves to. */
    uint64_t serial;
    /* Bare (lexical) const reads only: the enclosing class/module names,
     * outermost→innermost (immortal, parse-baked; NULL for explicit paths /
     * top-level).  Resolving this chain owner-scoped yields the UNIQUE innermost
     * cref class even when a same-named class exists in another namespace (a flat
     * name lookup would pick the wrong one).  Cold-path only — idx_plus1 caches
     * the result. */
    const uint32_t *owner_chain;
    uint32_t chain_len;
    uint32_t cref_serial;   /* a read whose cref is unnamed (`class << self`): that cref's KorbClass.serial (GC-stable) */
    /* EXPERIMENT CONSTCELL: the value's cell and the const_serial it holds under (the table moves only when a new
     * constant bumps the serial; 0 never matches a VM's) */
    const korb_value *cell;
    uint64_t cell_serial;
};

/* Per-call-site monomorphic method cache — embedded in send nodes via @ref.
 * `klass` is the receiver's dispatch-start class object (a class receiver's: its metaclass); emptied by
 * korb_ic_flush_mid / korb_ic_flush_all.  kind tells which fill path wrote it. */
/* KORB_IC_INSTANCE_VIS caches a private/protected instance method: like
 * KORB_IC_INSTANCE (resolved, no re-lookup) but node_send's inline fast path
 * deliberately does NOT match it, so the call always routes through
 * korb_send_cached which runs the visibility guard on the cached entry. */
/* KORB_IC_CASEEQ: node_caseeq's `when Klass` cache, keyed on the class itself (korb_caseeq_class_cached) */
enum korb_ic_kind { KORB_IC_INSTANCE = 0, KORB_IC_CASEEQ = 1, KORB_IC_NEW = 2, KORB_IC_INSTANCE_VIS = 3, KORB_IC_SEND = 4,
                    KORB_IC_REFNO = 5 /* EXPERIMENT REFIC: a site under `using` whose class has no refinement for the name */ };
/* one-shot flag for a node that must act only the first time it runs (END { }). */
struct korb_oncecell { uint8_t done; };
/* node_str_frozen: the literal's slot in the fstring pool; node_regexp: in vm->once_vals (+1; 0 = not yet).  The
 * pool is append-only and a GC root, so the index stays valid while the value moves. */
struct korb_fscache { uint32_t idx_plus1; };
/* a super site's last answer: (self's class, the running entry) → method.  Without a pinned class space it dies at
 * every GC (method_serial bumps) and is refilled from the forwarded vm->scache; a site rarely sees a second (class, entry). */
/* What korb_super would do for the site's argc without its cascade — call e (an entry), or m when cfn (a C method of that
 * arity) — keyed by the frame's identity cell: ecell[0] without a block, ecell[1] with one (only when m ignores blocks); 0 for
 * neither.  flink: the link korb_super stores for the site (a function of it: its line and frame distance).  Only the
 * fixed-argc nodes read them (korb_super_sd_ok), on korb_super's own window. */
struct korb_supcache { uint64_t serial; korb_value klass; const struct korb_method *cur; struct korb_method *m; korb_value def_class;
                       korb_value ecell[2]; struct Node *e; korb_flink flink; bool cfn; };
void korb_supcache_register(struct korb_vm *vm, struct korb_supcache *sc);

/* Fat inline cache: besides the resolved entry it copies what the simple-ISEQ
 * fast path needs (body, its dispatcher, frame sizes), so a cached call touches
 * only the site's own cache line — not the korb_method (libc heap) and the body
 * node header as well.  optcarrot: ~1.5 L1d misses per 0-arg self-call, ~30% of
 * them on those two lines.  `simple` is set only for a plain ISEQ that
 * korb_invoke_simple can run; a flush keeps it coherent (a refined fill stays empty; a code-store swap flushes all). */
#define KORB_CASEEQ_MARK 0x8000FFFFu   /* korb_inlcache.smid of a class's Module#=== cache (korb_caseeq_class_cached) */
/* ic->body of a class-answer cache (Module#=== / an SDI is_a?): the last class asked plus its yes bit; flushed with klass */
#define KORB_KIND_MEMO(k, y) ((struct Node *)(uintptr_t)((k) | (korb_value)(y)))
#define KORB_SDI_ANY_ARGC 0xffffffffu   /* korb_sdi_tab: a kind for every argc (its body reads the site's) */
#define KORB_SDI_MARK 0x80000000u   /* korb_inlcache.smid of an instance cache whose method is an SDI builtin: MARK | sdi_k */
/* korb_inlcache.klass / ekey that no key equals (a klass word is a class pointer or 0): an empty or flushed cache,
 * and ekey without an entry.  A cache is kept current by its flush (korb_ic_flush_mid / _all), not a serial. */
#define KORB_IC_NONE ((korb_value)1)
#define KORB_IC_REG_END ((struct korb_inlcache *)(uintptr_t)1)   /* reg_next of a registry list's last cache */
#define KORB_IC_NOREG ((struct korb_inlcache *)(uintptr_t)2)     /* reg_next of a scratch (stack) cache: never registered */
#define KORB_IC_BLK_CFUNC 2u   /* EXPERIMENT BLKSITE: korb_inlcache.cfunc_ok of a block site whose m is a block-taking C method for its argc */
/* a pmulti site's entries 1-3 (entry 0 is the cache's own fields): klass first, then (mid, argc) as one word */
struct korb_ic_ent { korb_value klass; uint64_t key; struct korb_method *m; korb_value def_class; struct Node *body; };
#define KORB_IC_MORE 3u
#define KORB_IC_ENT_KEY(mid, argc) ((uint64_t)(mid) | ((uint64_t)(argc) << 32))
struct korb_inlcache {
    union {
        struct korb_inlcache *reg_next;  /* the link in vm->icreg[mid] (NULL: not registered) */
        struct korb_inlcache *home;      /* an SD's constant copy (KORB_IC_BAKED): the node's cache */
    };
    korb_value    klass;
    struct korb_method *m;
    korb_value    def_class;
    struct Node *body;               /* = m->simple_entry (dispatch の第 2 引数) */
    korb_value ekey;                 /* = klass when body is an entry the SDs jump to, else KORB_IC_NONE: their one compare */
    uint8_t  kind;
    uint8_t  poly : 1,               /* acct48: the site's callee changed KORB_DC_REBINDS times: it never binds a direct call again */
             cflip : 1,              /* the site's class changed once for the same method: further changes keep the key (korb_ic_same_method) */
             pmulti : 1,             /* the site's class changed once to another method: further classes go to `more`, then vm->ptab */
             selfrecv : 1,           /* EXPERIMENT SELFPRIV: the receiver is written `self`: a private / protected method is cached as a plain hit */
             nonself : 1,            /* the receiver is written, and not as `self` (`recv = self; recv.m`): private is a violation even when it
                                      * is self at run time (CRuby's rule is the syntax) */
             cblk : 1,               /* cfn is a block-taking C method's (rbfn) */
             baked : 1;              /* only in an SD's constant copy */
    uint8_t  dc_bound;               /* EXPERIMENT acct48: korb_entry_call bound a call to this cache (vm->dc_tab has it): 1 + the times it was unbound */
    uint8_t  cfunc_ok;               /* EXPERIMENT acct46: 1 = m is a C method callable with this site's argc, or a Ruby method with an
                                      * entry that an immediate receiver reaches: korb_send_alt calls it when korb_recv_ic_hit */
    uint32_t smid;                   /* KORB_IC_SEND: the name `send(:name, ...)` resolved (in kind's pad) */
    korb_value fid;                  /* m | KORB_FID_METHOD: the callee frame's identity, stored with one load */
    struct korb_ic_ent *more;        /* KORB_IC_MORE entries of a pmulti site (malloc'd at the first; the flush frees them) */
    korb_value ckey;                 /* = klass while m is a C method the site may call itself (cfunc_ok, no entry) and, when cfn
                                      * is set, its function is cfn; else KORB_IC_NONE.  Written where klass is. */
    void (*cfn)(void);               /* P's C function for the site (korb_prof_ic), never written after; NULL: none */
};
/* an SD's copy of a cache P named a C function for: cfn / cblk are constants, the rest is read from the node's cache */
#define KORB_IC_BAKED(ic) (__builtin_constant_p((ic)->baked) && (ic)->baked)
#define KORB_IC_LIVE(ic) (KORB_IC_BAKED(ic) ? (ic)->home : (ic))

enum korb_opic { KORB_OPIC_PLUS, KORB_OPIC_MINUS, KORB_OPIC_MUL, KORB_OPIC_LT, KORB_OPIC_LE, KORB_OPIC_GT, KORB_OPIC_GE, KORB_OPIC_NEQ, KORB_OPIC_N };   /* EXPERIMENT OPALL: vm->op_ic */

/* node_head.h provides NodeKind, per-node structs, the Node union, and
 * ALLOC_* declarations. */
#include "node_head.h"
void korb_node_walk(struct Node *n, node_walk_fn_t fn, void *a);   /* pre-order; fn returns "descend" */
/* korb_prof.c: profile P (docs/profile_spec.md), KORUBY_PROFILE */
struct korb_prof;
enum { KORB_PROF_OPEN_COLLECT, KORB_PROF_OPEN_BAKE, KORB_PROF_OPEN_APP };
struct korb_prof *korb_prof_open(const char *path, uint64_t app_key, int mode);
uint64_t korb_prof_app_key(const char *script);
char *korb_prof_app_dest(const char *script);
bool korb_prof_app_publish(const struct korb_prof *p, const char *dest);
void korb_prof_app_drop(const char *dest, uint64_t app_key);
void korb_prof_install(struct Node *ast, uint32_t from);
void korb_prof_exit(const struct korb_vm *vm, struct korb_prof *p, struct Node *ast);
struct korb_prof_record;
uint64_t korb_prof_rec_hn(const struct korb_prof_record *r);
uint64_t korb_prof_rec_h(const struct korb_prof_record *r);
uint64_t korb_prof_rec_calls(const struct korb_prof_record *r);
const struct korb_prof_record *korb_prof_find_rec(const struct korb_vm *vm, struct korb_prof *p, struct Node *b);
int korb_prof_apply(const struct korb_vm *vm, struct korb_prof *p, struct Node *b, const struct korb_prof_record *r, uint32_t *ncount, uint32_t *nkind);
void korb_prof_kind(struct korb_prof_walk *w, struct Node *n);
void korb_prof_site(struct korb_prof_walk *w, struct Node *n);
void korb_prof_arm(struct korb_prof_walk *w, struct Node *n, const uint32_t *ai, uint32_t nai, bool total_first);
void korb_prof_arm_report(const struct korb_prof *p);
void korb_prof_ic(struct korb_prof_walk *w, const struct Node *n, struct korb_inlcache *ic, uint32_t mid);
node_hash_t korb_ic_hash(const struct Node *n, const struct korb_inlcache *ic);
RESULT korb_cfn_unbound(CTX *c, korb_value *slots, korb_ref self, korb_slice args);   /* korb_runtime.c: a name that did not resolve */
void korb_cfn_check(CTX *c, const struct korb_inlcache *ic, const struct korb_method *m);
#ifdef KORUBY_CFN_CHECK
#define KORB_CFN_CHECK(c, ic, m) korb_cfn_check((c), (ic), (m))
#else
#define KORB_CFN_CHECK(c, ic, m) ((void)0)
#endif
void (*korb_cfn_site_fn(struct korb_vm *vm, const char *name, uint32_t mid, bool blk))(void);   /* korb_runtime.c */
bool korb_pg_make(struct Node *n, struct Node *cond, struct Node *body);   /* node_alloc.c (@pg_variant) */
const struct NodeKind *korb_pg_base(const struct NodeKind *k);
struct korb_inlcache *korb_pg_site_ic(struct Node *n, uint32_t *cnt);
void korb_node_pg_room_on(struct korb_node_arena *na);   /* node.c: nodes made from here on can become their variant */
bool korb_node_pg_room_p(const struct korb_node_arena *na);
bool korb_pg_site_make(struct korb_vm *vm, struct Node *n, uint8_t kind);   /* node.c: turn a site into its variant for body `kind` */
bool korb_cfn_entry_name(struct korb_vm *vm, const struct korb_method *m, uint32_t mid, char *out, size_t outsz, bool *blk);
void korb_prof_ivg(struct korb_prof_walk *w, struct korb_ivgcache *ic, uint32_t name);
node_hash_t korb_ivg_hash(const struct korb_ivgcache *ic);
void korb_prof_ivc(struct korb_prof_walk *w, struct korb_ivcache *ic, uint32_t name);
node_hash_t korb_ivc_hash(const struct korb_ivcache *ic);
void korb_sck_lead_each(const struct korb_vm *vm, void (*fn)(struct Node *, uint32_t, void *), void *a);
void korb_sck_lead_add(struct korb_vm *vm, const void *home, struct Node *body, uint32_t locals_cnt);   /* §13.7: a LEAD site's cache, its def's body and frame size */
bool korb_sck_root(const struct korb_vm *vm, const void *home, struct Node **root, uint32_t *locals_cnt);
uint32_t korb_shape_child(struct korb_vm *vm, uint32_t shape, uint32_t sym);   /* find-or-create (D's binding) */
void korb_prof_child(struct korb_prof_walk *w, struct Node *n);
void korb_prof_count_child(struct korb_prof_walk *w, struct Node *n);
void korb_prof_sym(struct korb_prof_walk *w, uint32_t id);
void korb_prof_syms(struct korb_prof_walk *w, const uint32_t *ids, uint32_t cnt);
#if KORB_BONSAI_TRACE
void korb_bonsai_sample(struct CTX_struct *c, struct Node *n);   /* EXPERIMENT KORB_BONSAI (main.c) */
void korb_bonsai_graft(struct CTX_struct *c, struct Node *ast, uint32_t repo_from, const char *file);
#endif


/* ---- runtime helpers (korb_runtime.c) — the slots ABI surface ---------- */

/* korb_alloc: THE publish point (c->slots_top = slots) + allocation.
 * Returns the zero-initialized payload with head.flags = type. */
void *korb_alloc(CTX *c, korb_value *slots, size_t size, unsigned int type);

RESULT korb_str_new(CTX *c, korb_value *slots, const char *bytes, uint32_t len);

/* Float (heap-boxed double).  korb_num_to_d extracts a double from an Integer
 * or Float (returns false if neither). */
RESULT korb_float_new(CTX *c, korb_value *slots, double d);
/* Cold: unconditionally heap-box a double (out-of-flonum-range / ±0.0 sign). */
RESULT korb_float_box(CTX *c, korb_value *slots, double d);
/* the korb_lit operand type (builtins/lit.c): the literal table's cells and their bytes */
korb_lit_slot_t korb_lit_cell(struct korb_vm *vm, const char *bytes, uint32_t len);   /* unfilled; no GC */
void korb_lit_own(korb_lit_slot_t *slot, const struct Node *n);
void korb_lit_dump(astro_buf *out, korb_value v);
korb_value korb_lit_load(CTX *c, korb_value *slots, const char *bytes, uint32_t len);
void korb_lit_fill(CTX *c, korb_value *slots);   /* after every parse / embedded builder, where a GC is allowed */
/* --build: an SD's pool copies the pinned literal's field, so fill it before the builder attaches the pools */
#define ASTRO_EMIT_BEFORE_POOLS(ectx) korb_lit_fill((ectx), (ectx)->slots)
/* Hot float result: inline the flonum encode; PLT-call only on the cold box
 * path so representable results never leave the SD. */
static inline RESULT korb_flo(CTX *c, korb_value *slots, double d) {
    const korb_value imm = korb_d2flo(d);
    if (LIKELY(imm)) return RESULT_OK(imm);
    return korb_float_box(c, slots, d);
}
RESULT korb_rat_new(CTX *c, korb_value *slots, korb_sword_t num, korb_sword_t den);
RESULT korb_rat_new_v(CTX *c, korb_value *slots, korb_value num, korb_value den);   /* num/den Integer (Fixnum or Bignum) */
RESULT korb_cpx_new(CTX *c, korb_value *slots, korb_value re, korb_value im);
RESULT korb_regexp_new(CTX *c, korb_value *slots, korb_value source, uint32_t flags);
/* $~ backref accessor: kind 0=$& 1=$` 2=$' 3=$+ 100+n=$n (from the last match). */
RESULT korb_backref(CTX *c, korb_value *slots, int kind);
bool korb_re_caseeq_backref(CTX *c, korb_value *slots, korb_value pat, korb_value val);   /* Regexp#=== that sets $~ */
void korb_re_sync_floor(CTX *c);   /* push the current C-stack floor to the regex engine */
RESULT korb_method_new(CTX *c, korb_value *slots, korb_value recv, uint32_t mid);
bool   korb_num_to_d(korb_value v, double *out);
/* numeric arithmetic with a Float operand.  op: 0=+ 1=- 2=* 3=/ 4=% */
RESULT korb_num_arith(CTX *c, korb_value *slots, korb_value l, korb_value rhs, int op, uint32_t line);

/* 多倍長 Integer (bignum.c)。Integer 引数は Fixnum か Bignum。 */
RESULT korb_int_arith(CTX *c, korb_value *slots, korb_value a, korb_value b, int op, uint32_t line);  /* op 0+ 1- 2* 3/ 4% */
RESULT korb_int_pow(CTX *c, korb_value *slots, korb_value base, korb_value expv, uint32_t line);
RESULT korb_int_bitwise(CTX *c, korb_value *slots, korb_value a, korb_value b, int op);  /* op 0& 1| 2^ */
RESULT korb_int_rat_divmod(CTX *c, korb_value *slots, korb_value s, korb_value rat, int op);  /* op 0 div 1 modulo 2 divmod 3 remainder */
RESULT korb_int_intdiv(CTX *c, korb_value *slots, korb_value a, korb_value b, int op);  /* Fixnum/Bignum; op 0 div 1 modulo 2 divmod 3 remainder */
RESULT korb_int_shift(CTX *c, korb_value *slots, korb_value a, korb_sword_t amount);
RESULT korb_big_neg(CTX *c, korb_value *slots, korb_value v);
int    korb_int_cmp(korb_value a, korb_value b);
int    korb_big_flo_cmp(korb_value bi, double d);   /* exact Integer<=>double, 2 = NaN */
double korb_big_to_d(korb_value v);
double korb_int_ratio_to_d(korb_value num, korb_value den);   /* nearest double of num/den (Integers) */

/* string interpolation step: acc (String) + to_s(part) → new String */
RESULT korb_str_interp(CTX *c, korb_value *slots, korb_ref acc, korb_value part, uint32_t owned);
#define KORB_DSTR_SEEDED 0x40000000u   /* node_dstr_concat owned: the first step negotiates with the seed */
RESULT korb_dregx_interp(CTX *c, korb_value *slots, korb_ref acc, korb_value part, uint32_t owned, uint32_t flags);

/* Array (korb_runtime.c) */
RESULT korb_ary_new(CTX *c, korb_value *slots, uint32_t capa);
RESULT korb_ary_new_vals(CTX *c, korb_value *slots, uint32_t n);   /* a new Array of the n values staged at slots[-n..-1] */
RESULT korb_capture_backtrace(CTX *c, korb_value *slots, const korb_value *fbase);   /* position list into the exc at slots[0]; fbase = the rescuing frame's base (NULL: unwound frames only) */
RESULT korb_capture_backtrace_thread(CTX *c, korb_value *slots);   /* the same for a thread's uncaught raise (no '<main>' closer) */
RESULT korb_ary_push_val(CTX *c, korb_value *slots, korb_ref aref, korb_value elem);
void   korb_ary_store_at(CTX *c, korb_value ary, uint32_t i, korb_value val);   /* in-range ary[i]=val (WB) */
void   korb_ary_fill_vals(CTX *c, korb_value ary, const korb_value *src, uint32_t n);   /* a new Array of capa >= n: its n elements */
int32_t korb_hash_find(const KorbHash *h, korb_value key);   /* index of key in pair array, or -1 (Hash#[] fast path) */
/* korb_hash_find's immediate-key path without its frame: an immediate is eql? only to itself, so a small
 * (unindexed) Hash is scanned by identity in place (railsbench: 919 of 1,573 lookups a request, 56% misses). */
static inline int32_t korb_hash_find_inl(const KorbHash *const h, const korb_value key) {
    if (LIKELY(h->idx_mask == 0 && (key & 7u) != 0 && !FLONUM_P(key))) {   /* fixnum / symbol / true / false (a flonum is eql? by value: 0.0 and -0.0) */
        const korb_value *const d = korb_hash_pairs(h);
        for (uint32_t i = 0; i < h->len; i++) if (d[2 * i] == key) return (int32_t)i;
        return -1;
    }
    return korb_hash_find(h, key);
}
RESULT korb_ary_concat_val(CTX *c, korb_value *slots, korb_ref aref, korb_value val, uint32_t line);

/* Hash (korb_runtime.c) */
RESULT korb_hash_new(CTX *c, korb_value *slots, uint32_t capa);
RESULT korb_hash_set(CTX *c, korb_value *slots, korb_ref href, korb_ref kref, korb_value val);
RESULT korb_hash_merge_val(CTX *c, korb_value *slots, korb_ref href, korb_value src, uint32_t line);
RESULT korb_hash_kwsplat_dup(CTX *c, korb_value *slots, korb_value src, uint32_t line, uint32_t ident_only);
RESULT korb_kwrest_inherit(CTX *c, korb_value *slots, korb_value *dstp, korb_value src);
struct korb_kw_info;
RESULT korb_kwrest_collect_special(CTX *c, korb_value *cur, korb_value *kslot, const struct korb_kw_info *kw);
/* a Hash whose copy is no plain Hash: another class, compare_by_identity, a default */
static inline bool
korb_hash_special_p(const korb_value h)
{
    const KorbHash *const kh = VAL2HASH(h);
    return ((kh->head.flags & (KORB_FL_HAS_KLASS | KORB_FL_CMP_BY_ID)) != 0) | (kh->default_val != KORB_NIL) | (kh->default_proc != KORB_NIL);
}

/* Range (korb_runtime.c) — begin staged (rooted), end by value */
RESULT korb_range_new(CTX *c, korb_value *slots, korb_ref bref, korb_value end, uint32_t exclude_end);
RESULT korb_range_new_at(CTX *c, korb_value *slots, korb_ref bref, korb_value end, uint32_t exclude_end, uint32_t line);
bool   korb_gc_for_fd(CTX *c, korb_value *slots, int err);   /* EMFILE / ENFILE: collect once (dead IOs close), caller retries */
const char *korb_gc_for_fd_path(CTX *c, korb_value *slots, int err, const char *path, char *buf, size_t bufsz);   /* same, path copied first */

/* alias new old (and Module#alias_method) — copy a method under a new name. */
RESULT korb_do_alias(CTX *c, korb_value *slots, korb_value klass, uint32_t newm, uint32_t oldm,
                     const korb_value *where, uint32_t line);   /* where: the frame base at `line`, or (line 0) the caller's link — for the redefinition warning */

/* Object / instance variables (korb_runtime.c) */
RESULT korb_obj_new(CTX *c, korb_value *slots, korb_value klass);
korb_value  korb_ivar_get(CTX *c, korb_value self, korb_value name_sym);
bool   korb_ivar_defined(CTX *c, korb_value self, korb_value name_sym);
bool   korb_responds_to(CTX *c, korb_value self, uint32_t mid);   /* defined?(method) */
/* write val into an existing ivar slot (cache-hit fast path; routes the WB). */
void   korb_ivar_store_at(CTX *c, struct KorbObject *o, uint32_t slot, korb_value val);
/* ivar index of `sym` (raw id) in object `shape`, or -1 if absent (shape IC).
 * inline (walks the shape parent chain) so it folds into the SDs — node_ivar_*
 * and node_send's attr-reader fast path call it without a cross-module hop. */
static inline int32_t korb_shape_index(struct korb_vm *vm, uint32_t shape, uint32_t sym)
{
    while (shape) {
        const struct korb_shape *s = &vm->shapes[shape];
        if (s->edge_sym == sym) return (int32_t)s->ivar_count - 1;
        shape = s->parent;
    }
    return -1;
}
RESULT korb_ivar_set(CTX *c, korb_value *slots, korb_ref selfref, korb_value name_sym, korb_value val);

/* Classes + constants (korb_runtime.c) */
RESULT korb_class_new(CTX *c, korb_value *slots, uint32_t name_sym, korb_value superclass);
RESULT korb_cvar_get(CTX *c, korb_value *slots, korb_value self, korb_value entry_cell, uint32_t sym_id, uint32_t soft);
RESULT korb_cvar_get_c(CTX *c, korb_value *slots, korb_value self, korb_value entry_cell, uint32_t sym_id, uint32_t soft, struct korb_cvcache *cc, uint32_t line);   /* fills cc */
korb_value  korb_cvar_block_cref(CTX *c, const korb_value *frame_base);
void   korb_method_clear_def_cref(korb_value klass, uint32_t mid);   /* a def in a class body of an eval: no eval cref */   /* a block's lexical class for @@x (nil: no home method) */
void   korb_method_set_block_cref(CTX *c, korb_value klass, uint32_t mid, const korb_value *frame_base, uint32_t cref_name);   /* a def run by a block in a method: that method's class */
RESULT korb_cvar_set(CTX *c, korb_value *slots, korb_value self, korb_value entry_cell, uint32_t sym_id, korb_value val);
void   korb_const_define(CTX *c, uint32_t name_sym, korb_value val);
korb_value  korb_const_get_path(struct korb_vm *vm, uint32_t name_sym);
bool   korb_const_path_missing(struct korb_vm *vm, uint32_t name_sym, char *out, size_t outsz);   /* first unresolvable segment of a dotted path */
korb_value  korb_fstr_get(CTX *c, korb_value *slots, const char *bytes, uint32_t len, uint32_t enc);
korb_value  korb_defined_str(CTX *c, korb_value *slots, const char *s);   /* defined?'s answer: pooled, frozen, US-ASCII */
uint32_t    korb_fstr_slot(struct korb_vm *vm, korb_value v);
korb_value  korb_fstr_find(const struct korb_vm *vm, const char *bytes, uint32_t len, uint32_t enc);   /* the pool entry, or 0 */
void   korb_const_define_owned(CTX *c, uint32_t name_sym, korb_value val, korb_value owner);
bool   korb_mod_hook_custom(CTX *c, korb_value mod, uint32_t mid);
bool   korb_rescue_custom_eqq(CTX *c, korb_value cls);   /* rescue clause must dispatch a user #=== */
bool   korb_default_eq_p(CTX *c, korb_value v, uint32_t mid);   /* #== / #!= is still the identity default */
bool   korb_obj_eq_default_fill(CTX *c, korb_value dcls, bool neq);   /* korb_runtime.c: korb_obj_eq_default_p's miss */
bool   korb_big_over_long(korb_value v);   /* a Bignum no C long can hold (index args refuse only these) */
const char *korb_enc_name_of(const struct korb_vm *vm, uint32_t idx);
const char *korb_enc_inspect_name_of(const struct korb_vm *vm, uint32_t idx);   /* "BINARY (ASCII-8BIT)" in error messages */
uint32_t korb_enc_index_pub(struct korb_vm *vm, const char *name);   /* encoding name → header index (registers) */            /* encoding index → name */
bool   korb_enc_ascii_compat_idx(const struct korb_vm *vm, uint32_t idx);        /* ASCII-compatible encoding? */
bool   korb_str_enc_combine(const struct korb_vm *vm, korb_value a, korb_value b, uint32_t *out);   /* shared encoding */
bool   korb_str_enc_combine_lraw(const struct korb_vm *vm, uint32_t ea, bool a_empty, bool a_asc, korb_value b, uint32_t *out);
/* CRuby rb_cmperr: "comparison of <class of l> with <inspect-or-class of r>
 * failed: <coercion was not possible | comparator returned nil>". */
RESULT korb_raise_cmperr(CTX *c, korb_value *slots, uint32_t line, korb_value l, korb_value r, bool coercion);
/* Fire a pending autoload on an intermediate component of a baked class path. */
RESULT korb_const_path_autoload(CTX *c, korb_value *slots, uint32_t path_sym, bool *fired);
RESULT korb_raise_enc_compat(CTX *c, korb_value *slots, uint32_t ea, uint32_t eb);
RESULT korb_raise_enc_compat_msg(CTX *c, korb_value *slots, const char *msg);
RESULT korb_raise_nested(CTX *c, korb_value *slots, const char *owner, const char *name, const char *msg);   /* Encoding::CompatibilityError */    /* Encoding::CompatibilityError */   /* module overrides a Module hook (const_added) */   /* owner = defining module (nil = top-level) — for Module#constants */
korb_value  korb_const_get(struct korb_vm *vm, uint32_t name_sym);   /* nil if absent */
/* command-line -I / -r: prepend a directory to $LOAD_PATH, and require a
 * feature by name (the same path search `require` itself does) */
void   korb_load_path_unshift(CTX *c, korb_value *slots, const char *dir, bool expand);
RESULT korb_require_feature(CTX *c, korb_value *slots, const char *name);
void korb_seed_provided_features(CTX *c, korb_value *slots);   /* CRuby-parity pre-required features */
/* `$!` stack (per-CTX, GC-visited): push the exception on entering a rescue
 * body, pop on exit; top == `$!`.  See node_resbody / node_errinfo. */
void   korb_errinfo_push(CTX *c, korb_value v);
void   korb_errinfo_pop(CTX *c);
korb_value  korb_errinfo_top(const CTX *c);
uint32_t korb_gvar_resolve_slow(const struct korb_vm *vm, uint32_t id);
/* the global an `alias`ed name stands for (one hop); a gvar-less program pays one load + branch */
static inline uint32_t korb_gvar_resolve(const struct korb_vm *vm, uint32_t id) { return __builtin_expect(vm->gvar_alias_cnt == 0, 1) ? id : korb_gvar_resolve_slow(vm, id); }
void korb_gvar_alias_set(CTX *c, uint32_t nw, uint32_t old);
bool korb_gvar_readonly_p(const char *name);
bool korb_gvar_builtin_p(const char *name);
RESULT korb_gvar_assign(CTX *c, korb_value *slots, uint32_t name_sym, korb_value val);
RESULT korb_gvar_assign_as(CTX *c, korb_value *slots, uint32_t name_sym, korb_value val, korb_value written);
uint32_t korb_const_index(const struct korb_vm *vm, uint32_t name_sym);  /* UINT32_MAX if absent */
uint32_t korb_const_index_owned(const struct korb_vm *vm, uint32_t name_sym, korb_value owner);   /* (name, owner) — owner-aware scoped read */
void korb_const_index_sync(struct korb_vm *vm);   /* rebuild the (name, owner) index after a tombstone */
uint32_t korb_const_in_ancestry(const struct korb_vm *vm, korb_value cref, uint32_t name_sym);    /* cref's ancestry (MRO order) */
uint32_t korb_const_in_ancestry_al(CTX *c, korb_value cref, uint32_t name_sym, korb_value *al_mod);
uint32_t korb_const_in_ancestry_scoped_al(CTX *c, korb_value recv, uint32_t name_sym, korb_value *al_mod);   /* scoped, same */    /* same; stops at a pending autoload */
uint32_t korb_const_in_ancestry_scoped(const struct korb_vm *vm, korb_value recv, uint32_t name_sym);   /* Recv::NAME — skips Object */
RESULT korb_obj_singleton(CTX *c, korb_value *slots, korb_value obj);
/* koruby's own pure-Ruby stdlib.  Under a lib/ruby/ path as CRuby's is: tools match it (rspec's backtrace filter
 * drops `/lib\d*\/ruby\/`, a file of koruby's own lib/ showed up in every failure's backtrace). */
#define KORUBY_LIB_DIR KORUBY_SRC_DIR "/lib/ruby"
bool korb_gen_break_passing(const CTX *c);   /* builtins/enumerator.c */
bool korb_break_blk_prelude_p(CTX *c);   /* the pending break is a prelude block's: CRuby's "unexpected break" */
RESULT korb_cfunc_sigs_apply(CTX *c, korb_value *slots);   /* prelude/cfunc_sigs.rb, once */
void korb_lit_note(struct korb_vm *vm, const char *bytes, uint32_t len);          /* parse: a string literal's bytes */
bool korb_lit_maybe(const struct korb_vm *vm, const char *bytes, uint32_t len);   /* some literal may have these bytes */
void korb_fstr_adopt(struct korb_vm *vm, korb_value v);                            /* v becomes the pool entry */
korb_value *korb_blk_receiver(const CTX *c, korb_value *base, const korb_value *denv);    /* node_blkparam's break target */
#define KORB_CFUNC_SIGS_ENSURE(c_, slots_) do { \
    if (UNLIKELY(!(c_)->vm->cfunc_sigs_done) && (c_)->vm->boot_done) CHECK(korb_cfunc_sigs_apply((c_), (slots_))); } while (0)
RESULT korb_definee_class(CTX *c, korb_value *slots);   /* c->def_definee, an instance_eval receiver's singleton made on first use */
/* `uses_block` operand of node_def/node_singleton_def: a small flags word. */
#define KORB_DEFF_USES_BLOCK   1u
#define KORB_DEFF_USES_BACKREF 2u
/* `def m(...)`: koruby compiles the forwarding parameter to a plain *rest, so the
 * method has to carry keywords through it exactly the way ruby2_keywords does. */
#define KORB_DEFF_FWD_ALL      4u
/* the body never uses a block (no yield / &b / `...` / super): CRuby's unused-block warning */
#define KORB_DEFF_BLK_UNUSED   8u
/* the body touches `$_` (or calls gets / readline): the invoke parks the caller's (uses_backref bit 2) */
#define KORB_DEFF_USES_LASTLINE 16u
/* the unused-block warning for a call to m with a block (shape: how it was passed, KORB_UB_*) */
#define KORB_UB_BLOCKARG 1u
#define KORB_UB_METHOD_CALL 2u
/* "method redefined; discarding old m": worded from the old entry before the replacement, sent by korb_redef_send after it */
struct korb_redef_msg { int len; char *big; char msg[1600]; };   /* big: malloc'd when msg is too short; korb_redef_send frees it */
RESULT korb_redef_send(CTX *c, korb_value *slots, const struct korb_redef_msg *rm);
void korb_warn_method_redef_caller(CTX *c, struct korb_redef_msg *rm, korb_value klass, uint32_t mid, const korb_value *link, uint32_t line);   /* define_method / attr_* over one; link names the caller */
void korb_warn_method_redef_frame(CTX *c, struct korb_redef_msg *rm, korb_value klass, uint32_t mid, const korb_value *fbase, uint32_t line);
void korb_warn_method_redef_def(CTX *c, struct korb_redef_msg *rm, korb_value klass, uint32_t mid, const struct Node *body);   /* `def` over a method of the same table (nil klass: the global one) */
/* TracePoint.  Parse records each user-code statement that starts a line (prism's newline flag, CRuby's line
 * events) and each method / block / class body; head.line = record index + 1.  Nothing reads them until a
 * TracePoint is enabled: then the user nodes go back to their interpreter dispatchers and the recorded ones to
 * korb_trace_dispatch (korb_trace_swap), and back again when the last one is disabled. */
enum { KORB_TR_LINE = 1u, KORB_TR_CALL = 2u, KORB_TR_BCALL = 4u, KORB_TR_CLASS = 8u };
struct korb_trace_rec {
    struct Node *n;
    uint32_t line, body_line, end_line, file;   /* body_line / end_line: the def / block / class extent (call-ish events) */
    int32_t id_off;                    /* from the node's cursor: the frame's identity cell, base[-4] (baked); self is base[-1] */
    uint8_t kind;                      /* KORB_TR_* */
};
#define KORB_TR_CHUNK 1024u
enum {   /* TracePoint events: bit = the index in prelude TracePoint::EVENTS */
    KORB_TRE_LINE = 1u << 0, KORB_TRE_CLASS = 1u << 1, KORB_TRE_END = 1u << 2, KORB_TRE_CALL = 1u << 3,
    KORB_TRE_RETURN = 1u << 4, KORB_TRE_C_CALL = 1u << 5, KORB_TRE_C_RETURN = 1u << 6, KORB_TRE_B_CALL = 1u << 7,
    KORB_TRE_B_RETURN = 1u << 8, KORB_TRE_THREAD_BEGIN = 1u << 11, KORB_TRE_THREAD_END = 1u << 12,
    KORB_TRE_FIBER_SWITCH = 1u << 13, KORB_TRE_RAISE = 1u << 14, KORB_TRE_RESCUE = 1u << 15, KORB_TRE_SCRIPT_COMPILED = 1u << 16,
    KORB_TRE_ALLOC = 1u << 20,   /* not a TracePoint event: ObjectSpace.trace_object_allocations wants the positions */
};
/* C methods traced (:c_call / :c_return, and :call / :return for the ones CRuby writes in Ruby, korb_trace_rb_core): their
 * inline-cache entries never hit (serial 0), so every call reaches korb_dispatch_method / super's C arm, which fire the events */
#define KORB_TRE_CFUNCS (KORB_TRE_C_CALL | KORB_TRE_C_RETURN | KORB_TRE_CALL | KORB_TRE_RETURN | KORB_TRE_RAISE)
/* the kinds CRuby calls C methods: a C function and attr_reader / attr_writer */
#define KORB_TRACE_C_KIND_P(m) ((m)->kind == KORB_METHOD_CFUNC || (m)->kind == KORB_METHOD_ATTR_R || (m)->kind == KORB_METHOD_ATTR_W || \
                                (m)->kind == KORB_METHOD_BUILTIN || (m)->c_like)
RESULT korb_trace_cfunc(CTX *c, korb_value *sc, uint32_t ev, const struct korb_method *m, const korb_value *link,
                        korb_value self, korb_value val);   /* builtins/tracepoint.c */
bool korb_trace_rb_core_p(CTX *c, const struct korb_method *m);
void korb_trace_force_ops(struct korb_vm *vm, bool on);   /* korb_runtime.c */
RESULT korb_trace_class_new(CTX *c, korb_value *sc, uint32_t ev, const korb_value *link, korb_value self, korb_value val);   /* builtins/tracepoint.c */
RESULT korb_trace_bmethod(CTX *c, korb_value *sc, uint32_t ev, const struct korb_method *m, const korb_value *link,
                          korb_value self, korb_value val, uint32_t file, uint32_t line);   /* builtins/tracepoint.c */   /* CRuby writes it in Ruby: :call / :return */
#define KORB_TRE_SWAP (KORB_TRE_LINE | KORB_TRE_CALL | KORB_TRE_RETURN | KORB_TRE_B_CALL | KORB_TRE_B_RETURN | KORB_TRE_CLASS | KORB_TRE_END | KORB_TRE_ALLOC)
struct korb_trace_rec *korb_trace_rec_new(struct korb_vm *vm, struct Node *n, uint8_t kind);   /* parse.c bakes its offsets */
RESULT korb_trace_dispatch(CTX *c, struct Node *n, korb_value *slots);
void korb_trace_new_code(struct korb_vm *vm, struct Node *root);   /* code parsed while tracing joins in */
RESULT korb_trace_event(CTX *c, korb_value *sc, uint32_t ev, korb_value *base, korb_value self, korb_value val);   /* raise / rescue / thread / script events */
RESULT korb_trace_event_at(CTX *c, korb_value *sc, uint32_t ev, korb_value *base, korb_value self, korb_value val, uint32_t line);   /* … at a known line */
void korb_ub_mid_used_note(struct korb_vm *vm, uint32_t mid);   /* a def by this name uses its block */
void korb_unused_block_warn(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line, uint32_t argc, uint32_t shape, bool passed, korb_value *keep);
void   korb_class_def_method(CTX *c, korb_value klass, uint32_t mid, NODE *body, NODE *entry,
                             uint32_t params_cnt, uint32_t req_cnt, uint32_t post_cnt, int32_t rest_slot, uint32_t locals_cnt,
                             uint32_t uses_block, struct Node **opt_defaults, void *kw_info, void *param_info, void *locals_info);
/* attr_reader/writer/accessor: define a getter/setter on the class. */
struct korb_method *korb_class_def_attr(CTX *c, korb_value klass, uint32_t mid, uint32_t ivar_sym, int is_writer);
void korb_perf_warn_predef(CTX *c, korb_value *slots, const korb_value *base, korb_value definee, uint32_t mid, const struct Node *body);
RESULT korb_fire_method_added(CTX *c, korb_value *slots, korb_value definee, uint32_t mid);
korb_value korb_object_class(const struct korb_vm *vm);
RESULT korb_fire_def_hook(CTX *c, korb_value *slots, korb_value mod, uint32_t mid, const char *hook, uint32_t hook_len);
void   korb_class_undef_slot(struct korb_vm *vm, KorbClass *k, korb_value cls, uint32_t mid);
/* parse-time descriptor list for node_attr (one entry per generated method). */
struct korb_attr_desc { uint32_t mid; uint32_t ivar; uint8_t is_writer; };
bool korb_attr_overridden_p(CTX *c, korb_value klass, uint32_t mid);
/* `class Name ... end`: create/find the class + run its body (self = class). */
enum { KORB_CB_MODULE = 1, KORB_CB_TOP = 2 };   /* korb_class_body flags; TOP = `class ::C` */
RESULT korb_class_body(CTX *c, korb_value *slots, uint32_t name_sym, NODE *body_entry, korb_value superclass, int flags, korb_value enclosing, const korb_value *caller_base, uint32_t caller_line, uint32_t lex_path);
RESULT korb_sclass_body(CTX *c, korb_value *slots, NODE *body_entry, korb_value recv, korb_value enclosing, const korb_value *caller_base, uint32_t caller_line);
RESULT korb_do_include(CTX *c, korb_value *slots, korb_value klass, korb_slice mods);
RESULT korb_do_prepend(CTX *c, korb_value *slots, korb_value klass, korb_slice mods);
/* `super`: invoke mid from def_class's superclass, same self.  args at slots[-argc..]. */
RESULT korb_super(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                  korb_value def_class, korb_value self, NODE *block, korb_value *def_env, korb_value captured_self,
                  const korb_value *frame_top, struct korb_supcache *const sc);
/* node_super: argc args staged at slots[-argc..-1]; bi/de/cs are the method's block trio cells */
static inline RESULT korb_super_staged(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                                       korb_value dc, korb_value self, korb_value bi, korb_value de, korb_value cs,
                                       const korb_value *frame_base, struct korb_supcache *const sc) {
    NODE *block = NULL; korb_value *def_env = NULL; korb_value cself = KORB_NIL;
    if ((uintptr_t)bi & 1u) {                             /* a block was passed to this frame */
        block = (NODE *)((uintptr_t)bi & ~(uintptr_t)1u);
        def_env = (korb_value *)(uintptr_t)de;
        cself = cs;
    }
    /* the window node_super_fwd hands korb_super: one cell above the unstaged cursor */
    korb_value *const w = slots - argc + 1;
    for (uint32_t i = argc; i-- > 0; ) w[i] = slots[(korb_sword_t)i - (korb_sword_t)argc];
    return korb_super(c, w + argc, mid, line, argc, dc, self, block, def_env, cself, frame_base, sc);
}

/* Exception hierarchy (korb_runtime.c) */
void korb_init_exception_classes(CTX *c, korb_value *slots);
void korb_init_builtin_classes(CTX *c, korb_value *slots);   /* Object/Integer/String/... class objects */
bool korb_exc_matches(CTX *c, korb_value exc, korb_value rescue_class);   /* exc kind_of? rescue_class */

/* binop slow paths (fast paths live in node.def bodies) */
bool korb_subclass_op_p(CTX *c, korb_value l, uint32_t mid);   /* builtin subclass with a Ruby-level operator */
RESULT korb_plus_slow(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
RESULT korb_mul_slow(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
RESULT korb_sub_slow(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
RESULT korb_minus_slow(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);   /* `-` cold ladder (complex/float/rat/array/user/raise) */
__attribute__((cold)) RESULT korb_selfck_redo(CTX *c, korb_value *slots, int32_t self_off, const void *home);   /* §13.7: a LEAD site's miss in an SD */
/* its state is never KORB_NORMAL: said here so the compiler sees that a LEAD's miss does not come back to the sites after it */
static inline RESULT
korb_selfck_leave(CTX *c, korb_value *slots, int32_t self_off, const void *home)
{
    const RESULT r = korb_selfck_redo(c, slots, self_off, home);
    if (r.state == KORB_NORMAL) __builtin_unreachable();
    return r;
}
RESULT korb_ivar_arith_slow(CTX *c, korb_value *slots, int32_t self_off, uint32_t name, uint32_t sub, korb_value rhs, struct korb_ivcache *ic, uint32_t line);   /* `@x +=`/`-=` off the fixnum fast path */
RESULT korb_user_binop(CTX *c, korb_value *slots, korb_value l, korb_value rhs, const char *op, uint32_t line, korb_value caller_self, bool *handled);
RESULT korb_binop_or_nomethod(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, const char *op, uint32_t line);
RESULT korb_try_coerce(CTX *c, korb_value *slots, korb_value l, korb_value *rhs, const char *op, uint32_t line, bool *handled);   /* node_opt_div coerce path */
RESULT korb_try_coerce_p(CTX *c, korb_value *slots, korb_value *lp, korb_value *rhs, const char *op, uint32_t line, bool *handled);   /* *lp rooted and written back */
RESULT korb_make_proc(CTX *c, korb_value *slots, struct Node *entry, korb_value *def_env, korb_value self_val, uint32_t is_lambda);
RESULT korb_hash_dp_arity_check(CTX *c, korb_value *slots, korb_value p);   /* a lambda default_proc takes exactly 2 args (Hash.new(&l), Hash#default_proc=) */
RESULT korb_make_binding(CTX *c, korb_value *slots, korb_value *frame_base, const uint32_t *scope_tbl, uint32_t name_cnt, korb_value self_val, uint32_t cref_name);
/* `binding` is an ordinary Kernel method: dispatch a class's own #binding when
 * it has one (*handled = true), else leave the node to build the Binding. */
RESULT korb_binding_user_method(CTX *c, korb_value *slots, korb_value self, bool *handled);
/* A Kernel name the parser lowers to a node is still an ordinary method: when the
 * receiver's class defines its own, dispatch that instead (*handled = true). */
RESULT korb_kernel_user_method(CTX *c, korb_value *slots, korb_value self, uint32_t mid,
                               NODE *block, korb_value *def_env, korb_value *cself, bool *handled);
const uint32_t *korb_binding_tbl_flat(const uint32_t *syms, uint32_t cnt);   /* single-level packed scope table */
void   korb_env_store(CTX *c, struct KorbEnv *e, uint32_t index, korb_value v);
RESULT korb_str_mod(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs);
RESULT korb_rat_arith(CTX *c, korb_value *slots, korb_value l, korb_value r, int op);
RESULT korb_cpx_arith(CTX *c, korb_value *slots, korb_value l, korb_value r, int op);
RESULT korb_cmp_slow(CTX *c, korb_value *slots, korb_value l, korb_value r, int op, uint32_t line);
/* the node call sites of the four slow paths: a reopened String/Array operator sends first */
bool korb_cvar_defined_p(CTX *c, korb_value self, korb_value entry_cell, uint32_t sym_id);
RESULT korb_cmp_slow_n(CTX *c, korb_value *slots, korb_value l, korb_value r, int op, uint32_t line);
RESULT korb_plus_slow_n(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
RESULT korb_minus_slow_n(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
RESULT korb_mul_slow_n(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
RESULT korb_str_mod_n(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, uint32_t line);
bool   korb_value_eq(korb_value a, korb_value b);

/* ---- receiver method dispatch (x.foo) — enum/fn in context.h ------------- */
enum korb_class korb_class_of(korb_value v);
bool korb_autoload_in_ancestry_noobj_p(CTX *c, korb_value cls, uint32_t sym);   /* same, without Object */
bool korb_autoload_in_ancestry_p(CTX *c, korb_value cls, uint32_t sym);   /* defined?(A) of a superclass's autoload */
bool korb_range_each_booted(struct korb_vm *vm);   /* Range#each not redefined (for-in, to_a, last(n) count in C) */
korb_value korb_nesting_inner(CTX *c, korb_value self, const korb_value *ecell, uint32_t mode);   /* the class of the innermost Module.nesting level of the running frame */
RESULT korb_eval_nesting_head(CTX *c, korb_value *slots, korb_value recv);   /* instance_eval(String)'s innermost Module.nesting level */
korb_value korb_cref_step_out(const struct korb_vm *vm, korb_value o, uint32_t e);   /* o's lexical outer class when e names o */
korb_value korb_class_obj_of(CTX *c, korb_value self);   /* the class object of a value (NilClass for nil, etc.) */
const char *korb_class_name(enum korb_class cls);
void   korb_def_cmethod(CTX *c, enum korb_class cls, const char *name,
                        korb_method_fn fn, int32_t arity);
void   korb_def_cmethod_blk(CTX *c, enum korb_class cls, const char *name,
                            korb_method_blk_fn fn, int32_t arity);
/* Dispatch `recv.mid(args)`: recv at slots[-argc-1], args at slots[-argc..]. */
RESULT korb_send(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc);
RESULT korb_send_vis(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value caller_self);
korb_value korb_nonself_caller(CTX *c, korb_value recv, uint32_t mid, korb_value caller_self);
RESULT korb_send_op(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_flink flink);
RESULT korb_str_shl_str(CTX *c, korb_value *slots, korb_ref self, korb_ref arg);   /* node_opt_ltlt: String#<< String */
bool korb_caseeq_class_cached(CTX *c, korb_value w, korb_value subj, struct korb_inlcache *ic, RESULT *out);   /* node_caseeq */
RESULT korb_caseeq_memo_miss(CTX *c, korb_value subj, korb_value k, korb_value w, struct korb_inlcache *ic);   /* node_caseeq */
bool korb_kind_of_p(CTX *c, korb_value obj, korb_value klass);   /* obj.is_a?(klass), klass a class / module (AOT inline is_a?) */
RESULT korb_send_blk_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block,
                        korb_value *def_env, korb_value *captured_self, korb_flink flink, korb_value caller_self,
                        struct korb_inlcache *ic);   /* node_send_blk */
RESULT korb_send_blk_fwd(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block,
                         korb_value *def_env, korb_value *captured_self, korb_flink flink, korb_value caller_self,
                         struct korb_inlcache *ic);   /* node_send_blkfwd: the method's own block passed on */
RESULT korb_call_blk_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                        korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic);   /* node_call_blk / _blkproc */
/* EXPERIMENT BLKSITE: node_send_blk / node_call_blk past the entry hit; the node's operands are read back from its cache */
RESULT korb_send_blk_site(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt);
RESULT korb_call_blk_site(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt);
RESULT korb_send_cfunc_hit(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, const struct korb_method *m);   /* EXPERIMENT acct46 */
RESULT korb_send_entry_hit(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argc, uint32_t mid);
RESULT korb_send_alt(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                     struct korb_inlcache *ic, korb_value caller_self);   /* sdi20: node_send's miss side */
struct korb_ivgcache;
korb_value korb_ivar_get_alt(CTX *c, korb_value self, uint32_t name, struct korb_ivgcache *ic);   /* sdi20: node_ivar_get's miss side */
korb_value korb_ivar_get_ro(CTX *c, korb_value self, uint32_t name);   /* the miss of a P-filled cache (no write) */
struct korb_ivcache;
RESULT korb_ivar_set_alt(CTX *c, korb_value *slots, korb_value *selfp, uint32_t name, korb_value val, struct korb_ivcache *ic, uint32_t line);   /* sdi22 */
RESULT korb_ivar_set_ro(CTX *c, korb_value *slots, korb_value *selfp, uint32_t name, korb_value val, uint32_t line);   /* the miss of a P-filled cache's copy */
RESULT korb_ivar_arith_ro(CTX *c, korb_value *slots, int32_t self_off, uint32_t name, uint32_t sub, korb_value rhs, uint32_t line);
RESULT korb_send_cached(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                        struct korb_inlcache *ic, korb_value caller_self);   /* caller_self = KORB_UNDEF → no visibility check (shared-cc patch key) or NULL */
/* `site` is the call node, or NULL when there is none; read ONLY on the
 * method-miss path (for head.flags.is_vcall), never on the hot path. */
RESULT korb_call_cached(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, struct korb_inlcache *ic,
                        uint32_t argc, korb_value self, const NODE *site);
struct korb_inlcache *korb_ic_fill_site(CTX *c, struct korb_inlcache *ic, uint64_t serial, korb_value klass,
                                        struct korb_method *m, korb_value def_class, uint8_t kind, uint32_t argc, uint32_t mid, uint32_t smid);
/* Implicit-self keyword call: positionals at base[0..pos_argc), keyword korb_values at
 * base[pos_argc..+kw_argc) named by kw_syms[]; binds keywords without a Hash when
 * the callee allows (else materializes one). */
RESULT korb_send_kw(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, struct korb_inlcache *ic,
                    uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc, korb_value caller_self);   /* node_send_kw */
RESULT korb_call_kw(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                    struct korb_inlcache *ic, uint32_t pos_argc, const uint32_t *kw_syms,
                    uint32_t kw_argc, korb_value self);
/* Same, with a literal block (recv.mid(args) { ... }) handed to the method.
 * `captured_self` is the caller's self (the block's lexical self). */
uint8_t korb_sdi_kind(const struct korb_vm *vm, uint32_t mid, uint32_t argc);   /* parse: node_send → enum korb_sdi */
uint8_t korb_sdi_kind_call(const struct korb_vm *vm, uint32_t mid, uint32_t argc);   /* parse: node_call → the kinds with an implicit-self body */
uint8_t korb_sdi_kind_blk(const struct korb_vm *vm, uint32_t mid, uint32_t argc, const struct Node *block);   /* parse: node_send_blk → the iterator kinds */
const char *korb_sdi_eval_name(const struct Node *n, const char *base);          /* SPECIALIZE: the EVAL its SD calls */
/* an inline block iterator's loop state (KORB_BLKI_DEF): what korb_yseq_init and the C method's frame keep */
struct korb_blk_inl { const struct korb_method *m; korb_value link, saved; };
bool korb_blk_inl_enter(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt, unsigned k, struct Node *block,
                        korb_value *def_env, uint32_t blocals, struct korb_blk_inl *st);
RESULT korb_blk_inl_tail(CTX *c, korb_value *slots, struct Node *block, korb_value *bf, uint32_t blocals, RESULT r);
RESULT korb_blk_inl_leave_cold(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argv_cnt,
                               const struct korb_blk_inl *st, RESULT r);
uint8_t korb_cinl_kind(void (*fn)(void));   /* korb_runtime.c: enum korb_cinl of a C method's function, 0 = none */
void korb_reflect_mid_init(struct korb_vm *vm);                                   /* after boot: mark the reflect owner table's names */
void korb_sdi_init(CTX *c);                                                      /* after boot: fill vm->sdi_fn */
bool korb_deopt_send_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                       struct korb_inlcache *ic, RESULT *out);   /* the same for any other non-class receiver / public method */
bool korb_deopt_cfunc_cached(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                             struct korb_inlcache *ic, RESULT *out);   /* node_opt_aref / node_opt_aset deopt on String/Array/Hash */
bool korb_deopt_cfunc_cached_any(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                                 struct korb_inlcache *ic, RESULT *out);   /* the same for any receiver (node_caseeq) */
/* A one-argument operator deopt (`==` / `!=` / `===` on a user object) through the node's cache */
static inline RESULT korb_send1_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, struct korb_inlcache *ic)
{
    RESULT dr;
    if (korb_deopt_send_ic(c, slots, mid, line, 1, ic, &dr)) return dr;
    return korb_send(c, slots, mid, 0, 1);
}
RESULT korb_send_blk(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,   /* flink: the site's baked link (0 = staged by the node) */
                     uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
                     korb_value caller_self);   /* caller_self: the private/protected guard (KORB_UNDEF = none) */

/* &block forwarding sentinel: when passed as `def_env`, the block was forwarded
 * from a Proc and `captured_self` points to the (rooted) Proc slot — korb_block_
 * yield re-reads proc->env / proc->self from it each yield (GC-safe; the Proc may
 * move during the call, but its slot is scanned and its iseq is immortal). */
#define KORB_BLK_FWD ((korb_value *)2)

/* `block` sentinel: a forwarded Symbol#to_proc / Method#to_proc proc (iseq == NULL,
 * so there is no block frame to build).  Paired with def_env == KORB_BLK_FWD and a
 * captured_self pointing at the (scanned) Proc slot; korb_block_yield re-reads the
 * proc from *captured_self each yield and dispatches the send (GC-safe). */
#define KORB_BLK_CPROC ((NODE *)2)

/* Invoke a block (node_entry + def_env) with `argc` args from `argv`.  The
 * block frame is laid out at the cursor `slots`; its self cell gets
 * `captured_self`.  NEXT is folded to NORMAL. */
RESULT korb_block_yield(CTX *c, korb_value *slots, NODE *block, korb_value *def_env,
                        const korb_value *argv, uint32_t argc, korb_value *captured_self);
/* the same for a C method forwarding its caller's arguments (they may end in a kwargs-marked Hash) */
RESULT korb_block_yield_c(CTX *c, korb_value *slots, NODE *block, korb_value *def_env,
                          const korb_value *argv, uint32_t argc, korb_value *captured_self);
/* Yield values held in C locals: they go into the cursor's first cells (rooted) before anything can
 * collect.  `argv` itself must not be a C array — the GC does not scan the C stack. */
static inline RESULT korb_block_yield2(CTX *c, korb_value *slots, NODE *block, korb_value *def_env,
                                       const korb_value a0, const korb_value a1, korb_value *captured_self) {
    slots[0] = a0; slots[1] = a1;
    return korb_block_yield(c, slots + 2, block, def_env, slots, 2, captured_self);
}
static inline RESULT korb_block_yield3(CTX *c, korb_value *slots, NODE *block, korb_value *def_env,
                                       const korb_value a0, const korb_value a1, const korb_value a2, korb_value *captured_self) {
    slots[0] = a0; slots[1] = a1; slots[2] = a2;
    return korb_block_yield(c, slots + 3, block, def_env, slots, 3, captured_self);
}

/* `break` ownership — see CTX::break_blk.  The innermost block yield a break
 * passes through claims it by recording which block entry raised it; the call
 * site that was handed that same entry as a *literal* block is the one the
 * break unwinds to.  Identity is the entry node alone: the env a block runs
 * with changes when it is promoted into a Proc (`&b`), so it cannot be part of
 * the key.  `break` in a lambda is a plain return from the lambda. */
static inline RESULT korb_break_claim(CTX *c, RESULT r, struct Node *block, bool is_lambda) {
    if (r.state == KORB_BREAK && c->break_blk == NULL) {   /* a break an inner block claimed passes through */
        if (is_lambda) r.state = KORB_NORMAL;
        else c->break_blk = block;
    }
    return r;
}
/* True when a pending KORB_BREAK is this call's to swallow.  A forwarded block
 * (`m(&b)`) is never this call's — it belongs to whoever wrote the literal.
 * An unclaimed break counts as mine, so C paths that never claim keep working.
 * Clears the claim. */
static inline bool korb_break_owned(CTX *c, const struct Node *block, const korb_value *def_env) {
    if (def_env == KORB_BLK_FWD) return false;
    if (c->break_blk != NULL && c->break_blk != block) return false;
    c->break_blk = NULL;
    return true;
}

/* keyword-parameter metadata for a method (NULL on the method if no keywords).
 * `slot` is the local index; `deflt` NULL = required keyword. */
struct korb_kw_entry { uint32_t mid; uint32_t slot; struct Node *deflt; };
#define KORB_KWPERM_MAX 16
struct korb_kw_info  { uint32_t count; int32_t kwrest_slot; struct korb_kw_entry *entries;
                       uint8_t mixed_defaults;      /* 0 not yet known, 1 no, 2 literal and computed defaults both */
                       /* EXPERIMENT KWPERM: the last out-of-order call shape that bound without an error: its names,
                        * the entry each goes to, the bits of the entries given (pc_n 0 = none) */
                       uint8_t pc_n; uint8_t pc_j[KORB_KWPERM_MAX]; uint32_t pc_sym[KORB_KWPERM_MAX]; uint64_t pc_present; };

/* method machinery */
bool   korb_fstring_p(const struct korb_vm *vm, korb_value v);
bool   korb_singleton_denied_p(const struct korb_vm *vm, korb_value v);
RESULT korb_singleton_new_raise(CTX *c, korb_value *slots, korb_value self, struct Node *block, uint32_t line);
void   korb_builtin_define(CTX *c, const char *name, korb_builtin_fn fn,
                           int32_t params_cnt);
/* `self` is the callee's receiver (the caller's self for a no-receiver call);
 * korb_call writes it into the callee frame's self cell (base[fs-1]). */
RESULT korb_call(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value self);

/* Call with a literal block (docs/v2_blocks_design.md).  `block` is a
 * node_entry NODE; `def_env` is the caller frame base (block's captured outer
 * vars); `captured_self` is the caller's self (the block's lexical self).  All
 * three land in the callee frame's reserved cells for `yield`. */
RESULT korb_call_blk(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                     korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self);
RESULT korb_call_blk_fwd(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                         korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self);   /* node_call_blkfwd_outer */
RESULT korb_call_blk_fwd_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value self, NODE *block,
                            korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic);   /* node_call_blkfwd */

/* Coerce a `&obj` block argument to a Proc (obj.to_proc), writing it back to *pslot. */
RESULT korb_blockarg_to_proc(CTX *c, korb_value *slots, korb_value *pslot, uint32_t line);

/* yield to the current method's block.  `block_entry` / `def_env` /
 * `captured_self` are the (odd-tagged) reserved frame cells; nil (0) = no block. */
RESULT korb_yield_noblock(CTX *c, korb_value *slots, uint32_t line);
static inline RESULT korb_yield(CTX *c, korb_value *slots, uint32_t argc, uint32_t line,
                                korb_value block_entry, korb_value def_env, korb_value *captured_self) {
    if (UNLIKELY(((uintptr_t)block_entry & 1u) == 0)) return korb_yield_noblock(c, slots, line);
    /* def_env holds the raw PREV (odd slots / clean KorbEnv) — pass through */
    return korb_block_yield(c, slots, (NODE *)(uintptr_t)((uintptr_t)block_entry & ~(uintptr_t)1u),
                            (korb_value *)(uintptr_t)def_env, slots - argc, argc, captured_self);
}
RESULT korb_yield_outer(CTX *c, korb_value *slots, uint32_t argc, uint32_t line,
                        const korb_value *ep, uint32_t depth, int32_t trio_base);
/* the same with keywords in the last arg (a marked Hash): bound the slow way (auto-splat and an empty `**` depend on it) */
RESULT korb_yield_kw(CTX *c, korb_value *slots, uint32_t argc, uint32_t line,
                     korb_value block_entry, korb_value def_env, korb_value *captured_self);
RESULT korb_yield_outer_kw(CTX *c, korb_value *slots, uint32_t argc, uint32_t line,
                           const korb_value *ep, uint32_t depth, int32_t trio_base);
korb_value *korb_outer_frame_base(korb_value prev_handle, uint32_t depth);
korb_value *korb_outer_frame_base_at(korb_value *ep_cell, korb_value prev_handle, uint32_t depth);
korb_value *korb_return_lambda_stop(korb_value *frame_base, korb_value prev_handle, uint32_t depth);
#define KORB_RETURN_LAMBDA_GONE ((korb_value *)(uintptr_t)8)   /* korb_return_lambda_stop: the lambda already returned */
#define KORB_RET_NO_HOME 0x80000000u   /* node_return_outer depth bit: written in a class body (no method home) */
#define KORB_RET_EVAL_HOME 0x40000000u   /* …: the home is an eval'd string's top (the target is the binding's method) */
RESULT korb_return_eval_home(CTX *c, korb_value *slots, int32_t prev_off, uint32_t depth, uint32_t line, korb_value v);
RESULT korb_for_each(CTX *c, korb_value *slots, struct Node *blk, korb_value *fbase, korb_value *self_cell, uint32_t line);   /* node_for: slots[0].each { blk }; KORB_UNDEF = ran to the end, else a break's value */
bool korb_block_takes_kw_p(const struct Node *block);   /* korb_runtime.c */
bool korb_block_kwempty_matters_p(const struct Node *block);   /* korb_runtime.c */
bool korb_attr_needs_call(CTX *c, korb_value cls, const void *descs, uint32_t count);   /* node.def */
void korb_block_break_orphan(CTX *c, NODE *b, korb_value cself);   /* b is a literal block whose creating call has returned (proc {}, Fiber.new ...): its `break` raises where it stands; a forwarded `&pr` (cself is the Proc of b) keeps its own call alive */
RESULT korb_raise_break_lje_pub(CTX *c, korb_value *slots, korb_value value, uint32_t line);   /* LocalJumpError "break from proc-closure" */
RESULT korb_raise_return_lje_pub(CTX *c, korb_value *slots, korb_value value, uint32_t line);  /* LocalJumpError "unexpected return" */
struct Node *korb_entry_plain_twin(struct korb_vm *vm, struct Node *entry);
korb_value  korb_outer_handle_at(const korb_value *frame_base, korb_value prev_handle, uint32_t depth);
/* The enclosing method's block trio, or NULL once that frame returned — then
 * *proc_out is the Proc its env kept (0 = there is no such block at all). */
korb_value *korb_outer_trio(const CTX *c, const korb_value *ep, uint32_t depth, int32_t trio_base, korb_value *proc_out);
RESULT korb_exc_ivar_set(CTX *c, korb_value *slots, korb_ref excref, korb_value name_sym, korb_value val);   /* set an exception ivar (e.g. @__name), usable from node_eval.c */

/* Pattern-matching (`expr in/ => pattern`) compiled descriptor + runtime matcher.
 * kind: 0 binding (write base[bind_off]), 1 value (value_node === subject),
 * 2 array ([elems...] exact length), 3 hash ({keys[i]: elems[i]...}). */
struct korb_pat {
    uint8_t  kind;
    int32_t  bind_off;            /* kind 0/4: frame slot offset (baked); kind 6: *rest slot (-1 = anonymous) */
    struct Node *value_node;      /* kind 1: NODE to EVAL → `pat === subject` */
    uint32_t n;                   /* kind 2/3: count; kind 6: pre-rest count */
    uint32_t npost;               /* kind 6: post-rest count (elems[n..n+npost) are the post patterns) */
    struct korb_pat **elems;      /* kind 2/4/5/6: sub-patterns; kind 3: per-key patterns */
    korb_value   *keys;                /* kind 3: symbol keys */
    struct Node *outw;            /* root only: writes the outer-scope binds out after a match (NULL: none) */
    int32_t  dc_off;              /* root of a case/in clause: frame cells [subject, #deconstruct cache] (0: none) */
    uint32_t line;                /* the pattern's line: a #deconstruct(_keys) raise names it */
};
RESULT korb_pat_match(CTX *c, korb_value *base, korb_value *cur, korb_ref subjref, const struct korb_pat *p);

/* node_entry field accessors (block body metadata) — defined in node.def's
 * node_entry struct; korb_yield reads them off the node_entry NODE. */
uint32_t korb_entry_params_cnt(NODE *entry);
uint32_t korb_entry_locals_cnt(NODE *entry);
NODE    *korb_entry_body(NODE *entry);

/* raise + uncaught-exception report */
/* A C method's argument-count check runs before its frame is entered, so a plain
 * korb_raise there unwinds with no frame of its own and the backtrace starts at
 * the caller; CRuby names the method ("Hash#[]=").  Raises ArgumentError and
 * pushes that frame, the same one the post-call unwind pushes. */
RESULT korb_raise_arity(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid,
                        uint32_t line, const char *fmt, ...)
                        __attribute__((format(printf, 6, 7)));
/* An operator node (node_opt_plus / node_opt_div / node_opt_lt …) whose cold path answered
 * with a raise having dispatched nothing: a frame is pushed only at a dispatch
 * site, so the method CRuby shows ("Integer#/") would be missing.  No-op unless
 * nothing has named a frame for this exception yet AND the receiver really has
 * that operator — `nil + 1` raises at the call site in CRuby too. */
void korb_op_bt(CTX *c, RESULT r, korb_value recv, const char *op, uint32_t oplen, uint32_t line);
RESULT korb_raise_op_nomethod(CTX *c, korb_value *slots, uint32_t line, const char *op, korb_value recv, korb_value arg);   /* arg KORB_UNDEF: unary */
RESULT korb_raise_as(CTX *c, korb_value *slots, korb_value cls, uint32_t line, const char *fmt, ...) __attribute__((format(printf, 5, 6)));   /* cls not a class: RuntimeError */
RESULT korb_raise(CTX *c, korb_value *slots, unsigned int etype, uint32_t line,
                  const char *fmt, ...) __attribute__((format(printf, 5, 6)));
void   korb_report_uncaught(CTX *c, korb_value exc);
bool   korb_report_main_syntax(CTX *c, korb_value *slots, const char *fname);   /* via a redefined SyntaxError#detailed_message */
void   korb_report_uncaught_detailed(CTX *c, korb_value *slots, korb_value exc);
int    korb_system_exit_status(CTX *c, korb_value exc);   /* SystemExit → its status, else -1 */
int    korb_uncaught_signo(CTX *c, korb_value exc, bool *quiet);   /* signal an uncaught exc dies by, else 0 */
void   korb_die_by_signal(int sig);   /* returns only if the default action does not kill */
int    korb_drain_at_exit(CTX *c, korb_value *slots);   /* run at_exit blocks (main.c); >=0 = exit status a handler asked for */
int    korb_drain_at_exit_x(CTX *c, korb_value *slots, bool *exited, int *sig);   /* same, plus "a handler called exit" / the signal a handler raised */
void   korb_io_stdin_unread(struct korb_vm *vm, const char *p, size_t n);   /* DATA of a script read from stdin */
void   korb_io_flush_std(struct korb_vm *vm);     /* flush stdout/stderr (no stdio to do it at exit) */
void   korb_io_flush_all(struct korb_vm *vm);     /* every open stream: the process is leaving */

/* a Hash with one of the marks in `mask`.  The mark is tested first: hardly any object has one, so a heap value of any
 * type falls through (type first, a site whose last argument is an object jumped twice) */
static inline bool korb_hash_marked_p(const korb_value v, const uint16_t mask) {
    return LIKELY(AROH_IS_GC_OBJECT(v)) && UNLIKELY((((const AroObjectHeader *)(uintptr_t)v)->flags & mask) != 0) && KORB_OBJ_TYPE(v) == KORB_OBJ_HASH;
}
/* a Hash the call site wrote as keyword arguments (KORB_FL_KWARGS) */
static inline bool korb_kwargs_hash_p(korb_value v) {
    return korb_hash_marked_p(v, KORB_FL_KWARGS);
}

bool korb_sdi_class_ok(CTX *c, korb_value kl, unsigned k);   /* korb_runtime.c: the AOT inline send's miss side */
struct korb_vm;
void korb_sdi_preinit(struct korb_vm *vm);   /* korb_runtime.c */

/* #respond_to?'s answer cache set for (dispatch class, name, include_all): builtins/set.c fills it,
 * the AOT inline send reads it.  2 ways: direct-mapped, a bench's 12 pairs collided by class address (respond_to 368M <-> 961M) */
static inline struct korb_rt_entry *korb_rt_set(struct korb_vm *const vm, const korb_value rk, const uint32_t mid, const bool priv) {
    return &vm->rt_cache[((((uintptr_t)rk >> 4) ^ (mid * 2654435761u) ^ priv) & 127u) << 1];
}
static inline const struct korb_rt_entry *korb_rt_find(const struct korb_vm *const vm, const struct korb_rt_entry *const restrict e,
                                                       const korb_value rk, const uint32_t mid, const bool priv) {
    /* way 0 holds the newer answer: its hit falls through */
    if (LIKELY(e[0].serial == vm->method_serial) && LIKELY(e[0].klass == rk) && LIKELY(e[0].mid == mid) && LIKELY(e[0].priv == priv)) return &e[0];
    if (e[1].serial == vm->method_serial && e[1].klass == rk && e[1].mid == mid && e[1].priv == priv) return &e[1];
    return NULL;
}
static inline void korb_rt_fill(const struct korb_vm *const vm, struct korb_rt_entry *const restrict e,
                                const korb_value rk, const uint32_t mid, const bool priv, const bool ans) {
    if (e[0].serial == vm->method_serial) e[1] = e[0];   /* the newer answer takes way 0 */
    e[0].serial = vm->method_serial; e[0].klass = rk; e[0].mid = mid; e[0].priv = priv; e[0].ans = ans;
}

/* an empty `**h` at a call site: no argument at all (CRuby 3.0) */
static inline bool korb_empty_kwsplat_p(korb_value v) {
    return korb_kwargs_hash_p(v) && VAL2HASH(v)->len == 0;
}

/* CRuby's "these were keywords" is a property of the call, not of the Hash.  We
 * carry it on the object, so a Hash bound to a fixed positional parameter has to
 * lose it here — otherwise `def o(a,h); i(a,h); end; o(1, k => v)` would still
 * reach `i`'s keyword params.  A `*rest` binding keeps the mark: that is exactly
 * what ruby2_keywords forwarding rides on. */
static inline void korb_kwargs_unmark(korb_value v) {
    if (UNLIKELY(korb_kwargs_hash_p(v)))
        ((AroObjectHeader *)(uintptr_t)v)->flags &= (uint16_t)~KORB_FL_KWARGS;
}
RESULT korb_r2k_unmarked_copy(CTX *c, korb_value *slots, korb_value *cell);   /* korb_runtime.c: *cell → a plain copy */
void korb_kwargs_unmark_pos_cold(CTX *c, korb_value *slots, korb_value *cell);   /* korb_runtime.c */
/* korb_kwargs_unmark for a fixed positional parameter: a ruby2_keywords-marked Hash is
 * also replaced by an unmarked copy (CRuby), so the caller's stays marked and distinct.
 * The common path is korb_kwargs_unmark's one test; all else is out of line. */
static inline void korb_kwargs_unmark_pos(CTX *c, korb_value *slots, korb_value *const cell) {
    if (UNLIKELY(korb_kwargs_hash_p(*cell))) korb_kwargs_unmark_pos_cold(c, slots, cell);
}

/* The persistent ruby2_keywords mark (Hash.ruby2_keywords_hash?). */
static inline bool korb_r2k_hash_p(korb_value v) {
    return korb_hash_marked_p(v, KORB_FL_R2K);
}
static inline void korb_r2k_set(korb_value v) {
    ((AroObjectHeader *)(uintptr_t)v)->flags |= KORB_FL_R2K;
}

/* A splat call site (`f(*args)`) is the one place a ruby2_keywords-marked Hash
 * becomes keywords again: re-arm the call-scoped mark on the last spread
 * element.  Everywhere else the persistent mark is inert. */
static inline bool korb_splat_kwmark(korb_value *const last) {   /* true: an empty one, which the caller drops */
    if (LIKELY(!korb_r2k_hash_p(*last))) return false;
    if (VAL2HASH(*last)->len == 0) return true;
    ((AroObjectHeader *)(uintptr_t)*last)->flags |= KORB_FL_KWARGS;
    return false;
}
/* the last spread arg of a yield splat: keywords? (a splatted ruby2_keywords Hash becomes keywords again) */
static inline bool korb_yield_kw_last(korb_value *const last) {
    if (korb_r2k_hash_p(*last)) { ((AroObjectHeader *)(uintptr_t)*last)->flags |= KORB_FL_KWARGS; return true; }
    return korb_kwargs_hash_p(*last);
}

enum korb_etype {
    KORB_E_RUNTIME = 0,
    KORB_E_TYPE,
    KORB_E_ARGUMENT,
    KORB_E_ZERODIV,
    KORB_E_NOMETHOD,
    KORB_E_SYSSTACK,
    KORB_E_NOTIMPL,
    KORB_E_NAME,
    KORB_E_LOCALJUMP,
    KORB_E_RANGE,
    KORB_E_INDEX,
    KORB_E_KEY,
    KORB_E_FROZEN,
    KORB_E_UNCAUGHT_THROW,
    KORB_E_STOP_ITERATION,
    KORB_E_MATH_DOMAIN,
    KORB_E_FLOAT_DOMAIN,
    KORB_E_NO_MATCHING_PATTERN,
    KORB_E_NO_MATCHING_PATTERN_KEY,
    KORB_E_SYNTAX,
    KORB_E_LOADERR,
    KORB_E_IOERROR,
    KORB_E_REGEXP,
};

/* class names for messages: "Integer" / "an instance of String" forms */
const char *korb_type_name(korb_value v);
const char *korb_a_type_name(korb_value v);
/* coercion-error form: nil/true/false spelled out, a user instance as its own
 * class name rather than the generic "Object" */
const char *korb_coerce_name(CTX *c, korb_value v);
const char *korb_coerce_fail_name(CTX *c, korb_value v);   /* inspect for Symbol/Float/Fixnum */
/* a constant name registered for autoload on `mod` but not yet loaded */
bool korb_autoload_registered_p(CTX *c, korb_value mod, uint32_t sym);
bool korb_autoload_busy_other_p(const struct korb_vm *vm, korb_value owner, uint32_t name);
RESULT korb_autoload_fire(CTX *c, korb_value *slots, korb_value mod, uint32_t sym, uint32_t line, const korb_value *fbase);
void korb_const_set_private(CTX *c, korb_value owner, uint32_t sym, bool private_p);   /* private_constant */
bool korb_const_private_p(const struct korb_vm *vm, korb_value owner, uint32_t sym);
RESULT korb_check_const_path_private(CTX *c, korb_value *slots, korb_value enclosing, uint32_t sym, bool scoped);
RESULT korb_check_const_path_chain_private(CTX *c, korb_value *slots, uint32_t path_sym, uint32_t steps);
RESULT korb_undef_one(CTX *c, korb_value *slots, korb_value cls, uint32_t mid);   /* `undef` / undef_method, one name */
const char *korb_re_literal_error(CTX *c, const char *pat, uint32_t len, uint32_t flags);   /* NULL = the engine accepts it */
const char *korb_re_literal_warning(CTX *c);   /* the accepted literal's compile warning, or NULL */
uint32_t korb_re_literal_derived(const char *bytes, uint32_t len, uint32_t flags);
bool korb_re_literal_uesc(const char *bytes, uint32_t len);
bool korb_re_literal_high(const char *bytes, uint32_t len);
const char *korb_re_preprocess_check(const struct korb_vm *vm, const char *bytes, uint32_t len, uint32_t enc, bool extended, uint32_t *fixed);
const char *korb_re_preprocess_check_ex(const struct korb_vm *vm, const char *bytes, uint32_t len, uint32_t enc, bool extended, uint32_t *fixed, char *whybuf, size_t whyn);
korb_value korb_exc_ivar_get_pub(korb_value exc, korb_value name_sym);   /* an Exception's side-hash ivar */
void korb_const_set_deprecated(CTX *c, korb_value owner, uint32_t sym);
bool korb_const_deprecated_p(const struct korb_vm *vm, korb_value owner, uint32_t sym);
void korb_const_deprecated_warn(CTX *c, korb_value *slots, korb_value owner, uint32_t sym, uint32_t line, const korb_value *link);   /* link: a C method's caller */
void korb_const_deprecated_drop(struct korb_vm *vm, korb_value owner, uint32_t sym);
RESULT korb_hash_default_proc_call(CTX *c, korb_value *slots, korb_value proc, korb_value hash, korb_value key);   /* slots: >= 3 free */
void korb_class_desc_into(CTX *c, korb_value cls, char *out, size_t outsz);
void korb_name_error_where(CTX *c, korb_value *slots, korb_value *excp, uint32_t name, korb_value recv);
struct korb_node_unit;
struct korb_node_arena;
struct korb_node_arena *korb_node_arena_new(void);
struct korb_node_unit *korb_node_unit_begin(struct korb_node_arena *na, bool is_eval, size_t src_len);
void korb_node_unit_end(struct korb_node_arena *na, struct korb_node_unit *prev);
void korb_node_arena_stats(const struct korb_node_arena *na, FILE *f);
struct korb_node_unit *korb_node_unit_parsed(const struct korb_node_arena *na);
struct korb_node_unit *korb_node_unit_reopen(struct korb_node_arena *na, const void *in);
void korb_node_unit_restore(struct korb_node_arena *na, struct korb_node_unit *prev);
struct korb_node_unit *korb_node_unit_begin_owned(struct korb_node_arena *na, size_t room);
uintptr_t korb_node_unit_frame_word(CTX *c, struct korb_node_unit *u);
NODE *koruby_parse_source_at(CTX *c, const char *src, size_t len, const char *fname, int32_t first_line, bool exit_on_error,
                             const char *src_enc, uint32_t cref_name,
                             const uint32_t *cref_chain, uint32_t cref_chain_len, bool in_eval);
RESULT korb_rescue_splat_list(CTX *c, korb_value *slots, korb_value *listslot);
bool korb_defined_call_p(CTX *c, korb_value *slots, uint32_t mid, int32_t self_off);
korb_value korb_cvar_cref(korb_value self, korb_value entry_cell);
korb_value korb_cvar_self_class_pub(CTX *c, korb_value self);   /* @@var fallback scope for a rebound self */
korb_value korb_eval_miss_ns(const CTX *c);   /* the class a NameError names for a constant missed in an eval(String) */
korb_value korb_eval_body_ns(const CTX *c, korb_value self);   /* instance_eval(String) on a module: its singleton, not self */
RESULT korb_eval_cref_nosingleton(CTX *c, korb_value *slots);   /* cold: `1.instance_eval "X = 1"` raises TypeError (no singleton) */
RESULT korb_alias_run(CTX *c, korb_value *slots, korb_id newname, korb_id oldname, int32_t self_off, int32_t stage_off, korb_line line);   /* the body of `alias` (node_alias / node_alias_dyn) */
korb_value korb_const_cref(const struct korb_vm *vm, korb_value self, korb_value entry_cell);
korb_value korb_def_cref_at(const struct korb_vm *vm, korb_value self, const korb_value *id_cell);   /* `def`'s: a class_exec'd block's self */
korb_value korb_const_cref_at(const struct korb_vm *vm, korb_value self, const korb_value *id_cell);   /* a block: its home method's cref */   /* like korb_cvar_cref, but keeps a `class << obj` singleton */
korb_value korb_body_cref(CTX *c, korb_value self, korb_value entry_cell, uint32_t cref_name);   /* cref of a def/undef in a method body */
korb_value korb_method_lex_cref(CTX *c, korb_value entry_cell);   /* the cref a Ruby method was written in (nil: unknown) */
korb_value korb_method_cref_target(CTX *c, korb_value entry_cell);   /* where a bare private in that method writes (nil: unknown) */
bool korb_def_in_method_scope_p(const struct korb_vm *vm, const korb_value *base);   /* a def here sees no cref scope: the frame is a method's, or a block written in one */
RESULT korb_undef_cref(CTX *c, korb_value *slots, korb_value self, korb_value entry_cell, uint32_t cref_name);   /* the class an `undef` acts on */
bool korb_user_const_missing_p(CTX *c, korb_value mod);
RESULT korb_const_path_miss(CTX *c, korb_value *slots, uint32_t name, uint32_t line, int32_t fb_off, struct korb_cpcache *cache);   /* node_const_path's slow path */   /* a const_missing other than Module's default */
korb_value korb_once_get(const struct korb_vm *vm, const struct Node *n);   /* `/.../o`: 0 until the first run */
uint32_t korb_once_set(struct korb_vm *vm, const struct Node *n, korb_value v);
void  korb_mark_sdef(korb_value klass, uint32_t mid);   /* the entry was written `def recv.m` */
korb_value korb_cref_from_path(struct korb_vm *vm, uint32_t sym);
void korb_binding_note_exec_definee(CTX *c, KorbBinding *b, korb_value *fbase);   /* a Binding in an instance_exec'd block: its def target */   /* "A::B" (one interned path) → the class/module, nil if unresolved */
korb_value korb_cvar_owner(korb_value cref, korb_value sym, int32_t *idx_out);
korb_value korb_cvar_owner_top(korb_value cref, korb_value sym, int32_t *idx_out, korb_value *front_out);   /* topmost owner + nearest one */
RESULT korb_cvar_check_overtaken(CTX *c, korb_value *slots, korb_value front, korb_value top, uint32_t sym_id);
void korb_cvar_class_name(CTX *c, korb_value cls, char *out, size_t outsz);
struct korb_method *korb_super_find(CTX *c, uint32_t mid, korb_value entry_cell, korb_value self, korb_value *out_def_class);
korb_value korb_cref_resolve(struct korb_vm *vm, const uint32_t *chain, uint32_t chain_len, uint32_t owner_name);
korb_value korb_cref_resolve_at(const struct korb_vm *vm, const uint32_t *chain, uint32_t chain_len, uint32_t upto,
                                uint32_t owner_name, const korb_value *fbase);
korb_value korb_cref_self_if_named(const struct korb_vm *vm, korb_value self, uint32_t path);
bool korb_const_object_fallback_p(const struct korb_vm *vm, korb_value cref);   /* a Class whose chain misses Object gets no top-level fallback */

/* mutation guard: raise FrozenError (returning from the caller) if `v` is a
 * frozen heap object.  Used at the top of in-place mutators. */
RESULT korb_raise_frozen(CTX *c, korb_value *slots, korb_value v);
void   korb_hide_main_only_methods(struct korb_vm *vm);   /* after Object.__korb_main_setup */   /* "can't modify frozen <Type>: <inspect>" */
/* Same, but reported at `line` — for a write done inline, which has no dispatch
 * to re-aim the raise at its call site. */
RESULT korb_raise_frozen_at(CTX *c, korb_value *slots, korb_value v, uint32_t line);
RESULT korb_unchill(CTX *c, korb_value *slots, korb_value v);   /* chilled String: warn once, drop the mark, allow the mutation */
RESULT korb_check_def_frozen(CTX *c, korb_value *slots, korb_value definee);   /* def on a frozen class / singleton-of-frozen-obj → FrozenError */
RESULT korb_check_def_frozen_at(CTX *c, korb_value *slots, korb_value definee, uint32_t line);   /* the same, raised at `line` (0: the current statement) */
/* Rational / Complex / Bignum are frozen in CRuby, but their header flag may not say so */
static inline bool korb_numeric_obj_frozen_p(const korb_value v) {
    return KORB_RATIONAL_P(v) || KORB_COMPLEX_P(v) || KORB_BIGNUM_P(v);
}
/* the ones of those that can have a singleton class (a Bignum cannot: TypeError) */
static inline bool korb_numeric_singleton_frozen_p(const korb_value v) {
    return KORB_RATIONAL_P(v) || KORB_COMPLEX_P(v);
}
/* class_variable_set / @@x= on a frozen class: unlike a def, CRuby names the (singleton) class itself */
RESULT korb_check_cvar_frozen(CTX *c, korb_value *slots, korb_value klass);
/* The genuinely-frozen path stays a plain tail return, so the guard's shape is
 * unchanged for it.  Only a CHILLED String (a Ruby 3.4 literal) takes the second
 * bit test and the warn-then-continue call — and that happens once per object,
 * since korb_unchill clears the mark. */
#define KORB_CHECK_FROZEN_AT(c, slots, v, line) do {                           \
    const korb_value _kf = (v);                                                     \
    if (UNLIKELY(AROH_IS_GC_OBJECT(_kf) &&                                     \
                 (((const AroObjectHeader *)(uintptr_t)_kf)->flags & KORB_FL_FROZEN))) { \
        if (((const AroObjectHeader *)(uintptr_t)_kf)->flags & KORB_FL_CHILLED) \
            { const RESULT _fr = korb_unchill((c), (slots), _kf);              \
              if (UNLIKELY(_fr.state != KORB_NORMAL)) return _fr; }            \
        else return korb_raise_frozen_at((c), (slots), _kf, (line));           \
    }                                                                          \
} while (0)
#define KORB_CHECK_FROZEN(c, slots, v) KORB_CHECK_FROZEN_AT((c), (slots), (v), 0)
/* rb_check_arity for a variadic C method: n positional arguments in lo..hi (one unsigned compare) */
RESULT korb_raise_argc(CTX *c, korb_value *slots, uint32_t n, uint32_t lo, uint32_t hi);
#define KORB_ARGC_CHECK(c, slots, n, lo, hi) do {                                         \
    const uint32_t _an = (n);                                                               \
    if (UNLIKELY(_an - (uint32_t)(lo) > (uint32_t)(hi) - (uint32_t)(lo)))                 \
        return korb_raise_argc((c), (slots), _an, (lo), (hi));                              \
} while (0)
/* Enumerable-style optional argument (count / find_index / first / grep): CRuby's message for 2+ is "expected 1", not 0..1 */
#define KORB_ARGC_CHECK_OPT1(c, slots, n) do {                                                \
    const uint32_t _an1 = (n);                                                                \
    if (UNLIKELY(_an1 > 1u)) return korb_raise_argc((c), (slots), _an1, 1u, 1u);             \
} while (0)
/* leaner variant for hot paths where `v` is already known to be a heap object
 * of a known type (skips the tag check). */
#define KORB_CHECK_FROZEN_HEAP_AT(c, slots, v, tname, line) do {               \
    const uint16_t _hf = ((const AroObjectHeader *)(uintptr_t)(v))->flags;     \
    if (UNLIKELY(_hf & KORB_FL_FROZEN)) {                                      \
        if (_hf & KORB_FL_CHILLED)                                             \
            { const RESULT _fr = korb_unchill((c), (slots), (v));              \
              if (UNLIKELY(_fr.state != KORB_NORMAL)) return _fr; }            \
        else return korb_raise_frozen_at((c), (slots), (v), (line));           \
    }                                                                          \
} while (0)
#define KORB_CHECK_FROZEN_HEAP(c, slots, v, tname) KORB_CHECK_FROZEN_HEAP_AT((c), (slots), (v), (tname), 0)

/* string→integer parse (Fixnum or, on overflow with GMP, a Bignum); base 0 =
 * auto-detect 0x/0b/0o/leading-0.  Used by node_bignum (beyond-Fixnum literal). */
bool korb_str_to_int(CTX *c, korb_value *slots, const char *s, uint32_t len, int base, korb_value *out);

/* symbols */
uint32_t korb_intern(struct korb_vm *vm, const char *name, size_t len);
uint32_t korb_intern_fmt(struct korb_vm *vm, const char *fmt, ...) __attribute__((format(printf, 2, 3)));   /* the formatted name, any length */
/* korb_intern for a C string literal: the same literal is the same name, so its address keys a per-vm cache
 * (Array#join interned "to_str" / "to_ary" per element; railsbench: 1.5% of its instructions in the symbol table) */
static inline uint32_t
korb_intern_lit(struct korb_vm *const vm, const char *const lit, const size_t len)
{
    struct korb_ilit_ent *const e = &vm->ilit[((uintptr_t)lit >> 3 ^ len) & (sizeof vm->ilit / sizeof vm->ilit[0] - 1)];
    if (LIKELY(e->p == lit && e->len == len)) return e->id;
    const uint32_t id = korb_intern(vm, lit, len);
    e->p = lit; e->len = (uint32_t)len; e->id = id;
    return id;
}
/* intern under an explicit encoding (symbol literals carry their file's). */
uint32_t korb_intern_enc(struct korb_vm *vm, const char *name, size_t len, uint32_t enc);
uint32_t korb_sym_name_hash(const char *name, size_t len);
void korb_intern_rows(struct korb_vm *vm, const struct koruby_ra_sym *rows, uint32_t *restrict ids);
bool korb_responds_to_public(CTX *c, korb_value self, uint32_t mid);
bool korb_responds_to_coerce(CTX *c, korb_value *slots, korb_value self, uint32_t mid);
bool korb_dm_body_frame_p(CTX *c, korb_value entry_cell, const korb_value *frame_base);
korb_value korb_sym_proc_cached(CTX *c, korb_value fresh);   /* Symbol#to_proc's per-symbol Proc */   /* a block running as a define_method body */   /* defined in korb_runtime.c; called from node_eval.c (defined?) */
bool korb_responds_to_coerce_p(CTX *c, korb_value *slots, korb_value *selfp, uint32_t mid);
int korb_check_funcall_probe(CTX *c, korb_value *slots, korb_value *v, uint32_t mid, RESULT *err, bool *swallow);   /* rb_check_funcall up to the send */
bool korb_respond_to_pe(CTX *c, korb_value *slots, korb_value *selfp, uint32_t mid, RESULT *err);   /* same; *err = #respond_to?'s raise (then false) */
bool korb_respond_to_p(CTX *c, korb_value *slots, korb_value *selfp, uint32_t mid);   /* rb_respond_to (public only): an own #respond_to? decides */
RESULT korb_massign_coerce(CTX *c, korb_value *slots, uint32_t line);   /* to_ary for multiple assignment (node_eval.c) */
void korb_reg_srcloc(struct korb_vm *vm, struct Node *node, uint32_t file_sym, uint32_t line);
RESULT korb_raise_line_fill(CTX *c, RESULT r, uint32_t line);   /* a raise that named no line gets `line` */
void korb_note_source(struct korb_vm *vm, const char *fname, const char *src, size_t len, int32_t first_line, bool in_eval);
int32_t korb_cov_attach(struct korb_vm *vm, const char *fname, const char *src, size_t len, int32_t first_line, bool in_eval);
bool korb_cov_mark_line(struct korb_vm *vm, uint32_t fi, uint32_t line);
void korb_cov_first_hit(struct korb_cov_file *f, uint32_t line);
int32_t korb_cov_add_method(struct korb_vm *vm, uint32_t fi, uint32_t name, uint32_t sl, uint32_t sc, uint32_t el, uint32_t ec);
int32_t korb_cov_add_branch(struct korb_vm *vm, uint32_t fi, bool base, uint32_t type, uint32_t sl, uint32_t sc, uint32_t el, uint32_t ec);
void korb_cov_dm_hit(CTX *c, const void *entry) __attribute__((cold));
RESULT korb_note_blk_definee(CTX *c, korb_value *slots, const struct Node *block) __attribute__((cold));
RESULT korb_blk_definee(CTX *c, korb_value *slots, korb_value block_id) __attribute__((cold));
bool korb_srcloc_find(const struct korb_vm *vm, const struct Node *node, uint32_t *file_sym, uint32_t *line);
/* Record what `path` resolves to now (Location#absolute_path); NULL if no such file. */
const char *korb_reg_abspath(struct korb_vm *vm, const char *path);
const char *korb_reg_abspath_real(struct korb_vm *vm, const char *path, const char *real);
bool korb_get_srcloc(struct korb_vm *vm, const struct Node *node, uint32_t *file_sym, uint32_t *line);
/* the line a def body was written at (0 = unknown): for a raise from the def statement itself */
static inline uint32_t korb_body_line(struct korb_vm *const vm, const struct Node *const body) {
    uint32_t f = 0, l = 0;
    return korb_get_srcloc(vm, body, &f, &l) ? l : 0;
}
extern const struct NodeKind kind_node_lit;
/* node_def's entry operand: a nil node_lit stands for "none" */
static inline struct Node *korb_def_entry(struct Node *const e) { return e->head.kind == &kind_node_lit ? NULL : e; }
/* the def's line from its body, or its entry (an empty body `def m; end` has none of its own) */
static inline uint32_t korb_def_line(struct korb_vm *const vm, const struct Node *const body, const struct Node *const entry) {
    const uint32_t l = korb_body_line(vm, body);
    return l ? l : korb_body_line(vm, entry);
}
/* Ruby 4.1 #source_range: the extent of a def/block/lambda node (see korb_srcrange). */
void korb_reg_srcrange(struct korb_vm *vm, struct Node *node, uint32_t start_col, uint32_t end_line, uint32_t end_col);
bool korb_get_srcrange(const struct korb_vm *restrict vm, const struct Node *node,
                       uint32_t *restrict start_col, uint32_t *restrict end_line, uint32_t *restrict end_col);
RESULT korb_coerce_to_int_pub(CTX *c, korb_value *slots, korb_value *v);
RESULT korb_hash_init_kw_check(CTX *c, korb_value *slots, korb_value *kwslot, uint32_t line);   /* Hash.new / #initialize capacity: */
RESULT korb_str_dup_pub(CTX *c, korb_value *slots, korb_value *src);
RESULT korb_str_intern_sym(CTX *c, korb_value *slots, korb_value sv, uint32_t line);   /* builtins/string.c */
RESULT korb_str_check_id(CTX *c, korb_value *slots, korb_value sv, uint32_t line);     /* builtins/string.c */
void korb_fprint_inspect_s(CTX *c, korb_value *slots, FILE *fp, korb_value v);
bool korb_find_bang_override(CTX *c, korb_value v);
/* `!v` of a heap object is known to be BasicObject's: korb_find_bang_override answered so for its class (or singleton) and no method changed since. */
static inline bool
korb_obj_bang_default_p(const CTX *const c, const korb_value v)
{
    const korb_value k = korb_hdr_klass(v);
    return KORB_CLASS_P(k) && VAL2CLASS(k)->bang_dflt_serial == (uint32_t)c->vm->method_serial + 1u;
}
void korb_relocate_object_methods(CTX *c, korb_value *slots);
RESULT korb_singleton_copy(CTX *c, korb_value *slots, korb_value dst, korb_value src_sing);
RESULT korb_class_dup(CTX *c, korb_value *slots, korb_value src);
void korb_warn(CTX *c, korb_value *slots, const char *fmt, ...);
RESULT korb_warn_r(CTX *c, korb_value *slots, const char *fmt, ...);   /* a raise from Warning.warn is the RESULT */
RESULT korb_warnf_at_r(CTX *c, korb_value *slots, const char *file, uint32_t line, const char *fmt, ...);   /* printf-style korb_warn_at_r */
void korb_warn_serious(CTX *c, korb_value *slots, uint32_t mid, bool undefining);
void korb_warn_serious_redef(CTX *c, korb_value *slots, korb_value klass, uint32_t mid);
void korb_warn_serious_redef_link(CTX *c, korb_value *slots, korb_value klass, uint32_t mid, const korb_value *link);   /* positioned at the C method's caller */
void korb_warn_serious_redef_node(CTX *c, korb_value *slots, korb_value klass, uint32_t mid, const struct Node *where);   /* positioned at the def / attr_* */   /* only over an existing one */   /* __send__ / __id__ / object_id / initialize */
void korb_warn_ignore_verbose(CTX *c, korb_value *slots, const char *fmt, ...);   /* category warnings ($VERBOSE-independent) */
void korb_warn_deprecated(CTX *c, korb_value *slots, const char *msg);   /* gated on Warning[:deprecated] */
void korb_warn_at(CTX *c, korb_value *slots, const char *file, uint32_t line, const char *fmt, ...);
RESULT korb_warn_at_r(CTX *c, korb_value *slots, const char *file, uint32_t line, const char *body);   /* a raise in Warning.warn handed back */
void korb_warn_refine_outer(CTX *c, korb_value *slots, const struct Node *n, uint32_t line);   /* FOO = / @@x = in a refine block */
void korb_flush_parse_warnings(CTX *c, korb_value *slots);
RESULT korb_flush_parse_warnings_r(CTX *c, korb_value *slots);   /* same, a raise in Warning.warn handed back */
void korb_set_proctitle(struct korb_vm *vm, const char *s, size_t n);   /* $0 = */
RESULT korb_re_validate_pub(CTX *c, korb_value *slots, korb_value src, uint32_t flags);   /* RegexpError for a bad pattern */
bool korb_hook_undefed_p(CTX *c, korb_value obj, uint32_t mid);         /* a hook method undef'd on obj's class */   /* prism's warnings from the last parse */
void korb_warn_caller(CTX *c, korb_value *slots, const korb_value *link, const char *fmt, ...);   /* positioned at the C method's caller */
RESULT korb_warn_caller_r(CTX *c, korb_value *slots, const korb_value *link, const char *fmt, ...);   /* same, a raise handed back */
RESULT korb_warn_caller_text_r(CTX *c, korb_value *slots, const korb_value *link, const char *body);   /* body used as is (no format, no 240-byte cap) */

RESULT korb_const_assign_at(CTX *c, korb_value *slots, const struct Node *n, uint32_t name_sym, korb_value ownc, korb_value val,
                            const korb_value *fbase);
size_t korb_const_redef_msg(CTX *c, uint32_t name_sym, korb_value owner, const char *file, uint32_t line0, char *msg, size_t cap);   /* with the assignment's position */
void korb_const_reg_loc(struct korb_vm *vm, uint32_t name_sym, korb_value owner, uint32_t file_sym, uint32_t line);
bool korb_const_get_loc(const struct korb_vm *vm, uint32_t name_sym, korb_value owner, uint32_t *file_sym, uint32_t *line);
const char *korb_sym_name(const struct korb_vm *vm, uint32_t id);
const char *korb_sym_msg_name(struct korb_vm *vm, uint32_t id);   /* korb_sym_name for a message: NUL shown as \x00 */

/* printing (no GC allocation — writes directly to fp) */
void korb_fprint_to_s(CTX *c, FILE *fp, korb_value v);
void korb_fprint_inspect(CTX *c, FILE *fp, korb_value v);
void korb_fprint_rb_inspect(CTX *c, korb_value *slots, FILE *fp, korb_value v);
void korb_desc_inspect(CTX *c, korb_value v, char *buf, size_t sz);
char *korb_inspect_into(CTX *c, korb_value v, char *buf, size_t sz);
/* v.inspect as a temporary C string for an error message (a compound literal: lives to the end of the enclosing block) */
#define KORB_INSPECT_TMP(c, v) korb_inspect_into((c), (v), (char[256]){0}, 256)
RESULT korb_raise_not_sym(CTX *c, korb_value *slots, korb_value v);
RESULT korb_raise_sym_enc(CTX *c, korb_value *slots, korb_value str);   /* EncodingError: a malformed name String */
RESULT korb_raise_no_int(CTX *c, korb_value *slots, korb_value v);
RESULT korb_raise_no_conv(CTX *c, korb_value *slots, korb_value v, const char *to);   /* "no implicit conversion of <class> into <to>" */
RESULT korb_raise_complex_conv(CTX *c, korb_value *slots, korb_value v, const char *to);
RESULT korb_struct_kw_rekey(CTX *c, korb_value *s, korb_value *hslot, korb_ref obj, uint32_t line);
/* Loop preemption: cheap probe + the actual yield (builtins/thread.c). */
bool   korb_loop_wants_yield(const CTX *c);
RESULT korb_loop_yield(CTX *c, korb_value *slots);
RESULT korb_interrupts(CTX *c, korb_value *slots);   /* builtins/thread.c: a poll point saw c->interrupt_flag */

/* CTX lifecycle (korb_runtime.c) */
CTX *korb_ctx_new(void);
const char *korb_locale_charmap(void);   /* nl_langinfo(CODESET) of the environment locale, "ANSI_X3.4-1968" if unusable */
void korb_argv_recode(CTX *c);   /* re-tag ARGV / $0 with the locale after -E */
void korb_define_argv(CTX *c, int n, char *const *args, const char *prog);   /* top-level ARGV + $0 */
void korb_ctx_free(CTX *c);

/* parser entry (parse.c).  `fname` is used for diagnostics only; the
 * caller (main.c) reads the source (file / -e / stdin). */
NODE *koruby_parse_source(CTX *c, const char *src, size_t len, const char *fname, bool exit_on_error);
/* A nesting level with no name (node_nesting / node_binding's ids): `class << self`, and a class only the running frame knows
 * (`class << obj`, class_eval's unnamed receiver) */
#define KORB_NEST_SELF UINT32_MAX
#define KORB_NEST_OBJ  (UINT32_MAX - 1u)
/* The nesting an eval(String) starts from, innermost first; self_head: its self is the innermost level.  Few strings ask for it:
 * korb_eval_nest_fill makes those three from the rest at the parse's first need (no GC during a parse, so b and recv stay put) */
struct korb_eval_nest {
    uint32_t *ids; uint32_t cnt; bool self_head;
    bool filled, plain;                    /* plain: no self of its own (not class_eval / instance_eval) */
    bool self_level;                       /* self is the class of the innermost level: `class << self` there is that class's */
    korb_value recv;                       /* class_eval's receiver, else nil */
    const struct KorbBinding *b;
};
void korb_eval_nest_fill(CTX *c, struct korb_eval_nest *n);
NODE *koruby_parse_binding_eval(CTX *c, const char *src, size_t len, const char *fname, int32_t first_line, const char *src_enc,
                                const uint32_t *name_syms, uint32_t name_cnt,
                                const uint32_t *outer_names, const uint32_t *outer_cnt, uint32_t outer_levels,
                                uint32_t method_mid,
                                uint32_t cref_name, const uint32_t *cref_chain, uint32_t cref_chain_len,
                                bool cref_is_caller, struct korb_eval_nest *nest, const char *zsuper_args);
extern uint32_t koruby_toplevel_locals_cnt;
extern const uint32_t *koruby_toplevel_local_syms;   /* toplevel local-name table (for TOPLEVEL_BINDING) */
extern uint32_t koruby_toplevel_local_cnt;

/* --build embed support.  korb_embed_* (korb_runtime.c) rebuild parse-built
 * side structures at exe startup — called from the generated _embed.c.
 * koruby_emit_set_vm (node_embed.c) points the emitters at the bake VM. */
NODE **korb_embed_nodes(uint32_t cnt, ...);
uint32_t *korb_embed_syms(CTX *c, uint32_t cnt, ...);
void *korb_embed_kw_info(CTX *c, uint32_t count, int32_t kwrest_slot, ...);
void *korb_embed_param_info(CTX *c, uint32_t n, ...);
void *korb_embed_locals_info(CTX *c, uint32_t n, ...);
void *korb_embed_u8(uint32_t cnt, ...);
void *korb_embed_u16(uint32_t cnt, ...);
void *korb_embed_i32(uint32_t cnt, ...);
void *korb_embed_het_descs(CTX *c, uint32_t cnt, ...);
void *korb_embed_attr_descs(CTX *c, uint32_t cnt, ...);
uint32_t *korb_embed_binding_scope(CTX *c, uint32_t L, ...);
void *korb_embed_pat(CTX *c, uint32_t kind, int32_t bind_off, struct Node *value_node, struct Node *outw, int32_t dc_off,
                     uint32_t n, uint32_t npost, uint32_t line, uint32_t ecnt, ...);
void koruby_emit_set_vm(const struct korb_vm *vm);
void koruby_emit_cstr_len(FILE *fp, const char *p, uint32_t len);

/* code repo iteration (main.c) — every method body is its own AOT entry
 * because call sites dispatch through body->head.dispatcher at runtime. */
/* korb_sym_memo bits: a name's membership in the parse's fixed name tables */
#define KORB_SYMM_SDI_KNOWN   0x01u
#define KORB_SYMM_SDI_NAME    0x02u   /* some korb_sdi_tab entry has this name */
#define KORB_SYMM_BREF_KNOWN  0x04u
#define KORB_SYMM_BREF_SET    0x08u   /* kp_note_backref_call's setters */
#define KORB_SYMM_BREF_LINE   0x10u   /* ... and it sets `$_` */
#define KORB_SYMM_REFL_MID    0x40u   /* some korb_reflect_owner_tab entry has this method name */
#define KORB_SYMM_SDI_SHIFT   8       /* the first korb_sdi_tab index with this name */
uint16_t *korb_sym_memo(struct korb_vm *vm, uint32_t mid);
uint32_t code_repo_count(void);
uint32_t code_repo_gen(void);   /* changes whenever a row is added or dropped */
NODE *code_repo_body_at(uint32_t i);
const char *code_repo_name_at(uint32_t i);
bool code_repo_skip_specialize_at(uint32_t i);

/* Specialize a file loaded after startup (require / eval-string): bind its AST +
 * newly-registered bodies [repo_from, count) to baked SDs, and — under
 * --aot-compile/--pg-compile — compile them first.  Defined in main.c.  Call
 * once, after the file is parsed (offsets finalized).  No-op under --plain. */
void korb_load_time_specialize(CTX *c, NODE *ast, uint32_t repo_from, const char *file);


/* Frame-push headroom: covers in-frame expression staging without a per-node
 * check (v2_design §3.5).  Defined here (not only korb_runtime.h) so the
 * inlined call fast path below sees it in every TU, including the SDs. */
#ifndef KORB_FRAME_SLACK
#define KORB_FRAME_SLACK 1024
#endif

/* Per-frame header cells reserved BELOW the locals base (design A bottom header):
 *   base[-1] = self     (staged receiver, read directly — no copy to a top cell)
 *   base[-2] = EP       (open closure env / block PREV link)
 *   base[-3] = link     (where it was called from — see "Frame link" below)
 *   base[-4] = identity (what frame this is: method / block / file / C method)
 * @eval_all call nodes reserve KORB_FRAME_HDR cells via the dispatcher; internal
 * dispatch (korb_send_impl/korb_call_impl) reserves them by shifting the frame.
 * Nothing is reserved ABOVE the locals: the frame is exactly its locals. */
#define KORB_FRAME_HDR 3
_Static_assert(KORB_FRAME_HDR == 3, "the @framehdr staging reserves base[-2..-4] and writes the link at base[-3]");

/* Offset (from a frame's locals base) of the IDENTITY cell.  The caller stores
 * the callee's method entry here and it STAYS: identity next to the link is what
 * lets the walk step base → base with no per-kind arithmetic, and what lets a C
 * function ask which method it is running in.  Every writer tags the low 3 bits
 * with a KORB_FID_* kind, so the GC root scan reads the cell as an immediate.
 * It sits BELOW the EP so that the EP — which the closure chain reaches on an
 * arbitrary outer frame at run time — keeps a fixed offset. */
#define KORB_ID_OFF (-4)
static inline korb_value korb_id_get(const korb_value *const base) { return base[KORB_ID_OFF]; }
static inline void  korb_id_set(korb_value *const base, const korb_value v) { base[KORB_ID_OFF] = v; }

/* The EP: the frame's open closure env, or a block frame's PREV link. */
#define KORB_EP_OFF (-2)
static inline korb_value korb_ep_get(const korb_value *const base) { return base[KORB_EP_OFF]; }
static inline void  korb_ep_set(korb_value *const base, const korb_value v) { base[KORB_EP_OFF] = v; }

/* Per-frame cell at base[-3]: the frame LINK (see "Frame link" below).
 *
 * base[-3] is the link ONLY where a call site or a re-staging dispatch reserved
 * it.  Everywhere else it holds whatever the caller had there, which is why the
 * walk validates every hop (tag, slot-stack range, and an identity it
 * recognizes) instead of trusting the cell. */
#define KORB_FLINK_OFF (-3)

/* Pool-mode SDs hand a non-@framehdr node's flink to EVAL_<node>_H as its hole's address and the body reads it
 * where it uses it: a hole read is an asm gcc never sinks, so a value passed in sat on the fast path (optcarrot). */
#if defined(ASTRO_SD_PATCH) || defined(ASTRO_SD_POOL)
typedef astro_pool_ptr_t korb_flink_ref;
#define KORB_FLINK_HOLE(k) (P + (k))
#define KORB_FLINK_GET(r) ((uint64_t)__extension__({ astro_pool_ptr_t const P = (r); HOLE_U64(0); }))
/* the same for korb_id / korb_line: mostly the miss side's argument (an ivar's name, a raise's line) */
typedef astro_pool_ptr_t korb_u32_ref;
#define KORB_U32_HOLE(k) (P + (k))
#define KORB_U32_GET(r) ((uint32_t)__extension__({ astro_pool_ptr_t const P = (r); HOLE_U32(0); }))
/* §13.7: a LEAD site's own cache, for its miss only (an SD's copy holds the hole's address, the interp the cache) */
#define KORB_SCK_HOME_GET(r) (__extension__({ astro_pool_ptr_t const P = (astro_pool_ptr_t)(r); (const void *)HOLE_PTR(0); }))
#else
#define KORB_SCK_HOME_GET(r) ((const void *)(r))   /* KORUBY_POOL=0: the copy holds the cache's address */
#endif
#define KORB_SCK_HOME(ic) (__builtin_constant_p((ic)->sck) ? KORB_SCK_HOME_GET((ic)->home) : (const void *)(ic))

/* ---------------------------------------------------------------------------
 * Frame link (backtrace): the caller chain, recorded by no one.
 *
 * A live frame's position is (its method, the line it is currently at).  The
 * method is already in the frame — the tagged marker cell at its top, written
 * for `super` / `__method__`.  The missing halves are the line and a way to get
 * from one frame to the frame below it.
 *
 * Both come from the cell the call site ALREADY stores to: the callee's
 * base[-3], zeroed before the arguments are evaluated (a live GC-scanned cell
 * must not hold stale bits).  That cell sits exactly at the caller's cursor, so
 * the CALLER'S BASE is a parse-time constant `chain + locals_cnt` cells below
 * it — the staging depth of the call site plus its frame size, both of which
 * the parser knows (the frame size only at scope end, so pop_frame folds it in;
 * see parse.c kp_flink).  Storing (line, that distance) instead of 0 is the
 * same store, and it REPLACES the line the call site used to materialize: the
 * cold tails read the line back out of the frame instead of keeping it live
 * across the dispatch.
 *
 * Aiming the distance at the BASE (not at a marker inside the frame) is what
 * makes the walk uniform: from a base, the identity is base[-4] and the next
 * link is base[-3], whatever kind of frame it is and however many locals it has.
 *
 * Layout.  Bit 0 is always 1, so the GC root scan reads the cell as an
 * immediate; bits 1..2 pick the form, and every pointer form is one OR:
 *   bit 1 == 0    DIRECT   dist = bits 2..13 (+ bits 31.. for a run-time one),
 *                          line = bits 14..30, SIGNED (eval(str, file, -100)).
 *                          A baked one stays under 2^31, which is what lets it
 *                          be stored as an immediate.
 *   (v & 7) == 3  FORWARD  a link cell elsewhere: read the link there instead
 *                          (a dispatch that rebuilt the window left it behind).
 *   (v & 7) == 7  CFRAME   a C method's argument window, used as its base: the
 *                          identity is base[-4] like any frame, and its own
 *                          position is the line in base[-3].
 * (Bit 2 belongs to `dist`, so only bit 1 may separate the forms; the pointer
 * forms are 8-aligned addresses, where all three low bits are free.)
 * ------------------------------------------------------------------------- */
#define KORB_FLINK_DIST_LO_BITS 12u
#define KORB_FLINK_DIST_MAX     (1u << KORB_FLINK_DIST_LO_BITS)
#define KORB_FLINK_LINE_BITS    17u
#define KORB_FLINK_SELF         ((korb_value)1 << 47)   /* an operator node whose receiver is written `self` (past the wide distance) */
#define KORB_FLINK_LINE_MIN     (-(1 << (KORB_FLINK_LINE_BITS - 1)))
#define KORB_FLINK_LINE_MAX     ((1 << (KORB_FLINK_LINE_BITS - 1)) - 1)
/* The line is SIGNED: `eval(str, file, -100)` is legal Ruby and its frames
 * report negative positions, so the field round-trips them. */
static inline uint32_t korb_flink_line(const korb_value f) {
    const uint32_t v = (uint32_t)((f >> 14) & ((1u << KORB_FLINK_LINE_BITS) - 1u));
    /* shift in unsigned (a set sign bit would overflow int32), extend as signed */
    return (uint32_t)((int32_t)(v << (32 - KORB_FLINK_LINE_BITS)) >> (32 - KORB_FLINK_LINE_BITS));
}
static inline uint32_t korb_flink_dist(const korb_value f) {
    return (uint32_t)((f >> 2) & (KORB_FLINK_DIST_MAX - 1u)) |
           (uint32_t)(((f >> 31) & 0xFFFFu) << KORB_FLINK_DIST_LO_BITS);
}
static inline uint32_t korb_flink_line_bits(uint32_t line) {
    const int32_t l = (int32_t)line;
    const int32_t c = l < KORB_FLINK_LINE_MIN ? KORB_FLINK_LINE_MIN
                    : l > KORB_FLINK_LINE_MAX ? KORB_FLINK_LINE_MAX : l;
    return (uint32_t)c & ((1u << KORB_FLINK_LINE_BITS) - 1u);
}
/* Parse-time link: fits a signed 32-bit immediate, so the call site stores it
 * without materializing it in a register.  A staging depth past the field (a
 * call buried in a huge literal) drops the link rather than aiming it wrong. */
static inline uint32_t korb_flink_make(uint32_t line, uint32_t dist) {
    if (dist >= KORB_FLINK_DIST_MAX) dist = 0;
    return (korb_flink_line_bits(line) << 14) | (dist << 2) | 1u;
}
/* The packed line field of an existing link.  A line that came out of a link
 * is already clamped, so carrying it in this form (rather than as a signed
 * line) keeps re-clamping off the paths that rebuild a link. */
static inline uint32_t korb_flink_line_bits_of(const korb_value f) {
    return (uint32_t)((f >> 14) & ((1u << KORB_FLINK_LINE_BITS) - 1u));
}
/* Run-time DIRECT link: the distance is a pointer difference, so it gets the
 * wide field too (and no longer fits an immediate — which is fine, nothing
 * stores this one from a call site). */
static inline korb_value korb_flink_make_wide_bits(uint32_t line_bits, uint64_t dist) {
    if (dist >= (1ull << 28)) dist = 0;
    return ((korb_value)(dist >> KORB_FLINK_DIST_LO_BITS) << 31) |
           ((korb_value)line_bits << 14) |
           ((korb_value)(dist & (KORB_FLINK_DIST_MAX - 1u)) << 2) | 1u;
}
static inline korb_value korb_flink_make_wide(uint32_t line, uint64_t dist) {
    return korb_flink_make_wide_bits(korb_flink_line_bits(line), dist);
}

/* The two pointer forms.  Both are one OR on a frame base (8-aligned, so the
 * tag bits are free) — and the CFRAME one is ORed once per block-taking C call
 * (kept in c->cfunc_link), so linking a frame C placed costs a load and a store.
 * FORWARD is the exception: it names a link CELL, not a base. */
static inline korb_value korb_flink_fwd(const korb_value *const cell) { return (korb_value)(uintptr_t)cell | 3u; }
static inline korb_value korb_flink_cframe(const korb_value *const base) { return (korb_value)(uintptr_t)base | 7u; }
static inline const korb_value *korb_flink_ptr(const korb_value f) { return (const korb_value *)(uintptr_t)(f & ~(korb_value)7u); }

/* True when a baked link carries a distance, which a call site only does when it
 * also reserved the callee's header cells (@framehdr).  A site that stages its
 * args flush against its own cursor (node_opt_ltlt) bakes distance 0 — the cells below
 * ITS window are the caller's live slots, not a header to write into.  Only the
 * low field is tested: a baked link never uses the wide one. */
#define KORB_FLINK_FRAMED(f) (((f) & ((korb_value)(KORB_FLINK_DIST_MAX - 1u) << 2)) != 0)

/* Park a parse-baked link for a dispatch that builds the callee window itself
 * (a splat call reserves no header cells to store it in; a yield hands one to
 * korb_block_yield).  `slots` is the node's own cursor, which is what the baked
 * distance is measured from. */
static inline const korb_value *korb_flink_base(const korb_flink flink, const korb_value *const slots)
{
    const uint32_t d = korb_flink_dist(flink);
    return d ? slots - d : NULL;
}
static inline void korb_flink_stage(CTX *c, const korb_flink flink, const korb_value *const slots)
{
    c->carry_base = korb_flink_base(flink, slots);
    c->carry_line_bits = korb_flink_line_bits_of(flink);
}
/* An operator node's caller self for the private/protected check: base[-1] of the frame its deopt staged (UNDEF = unchecked) */
static inline korb_value korb_carry_self(const CTX *c) { return c->carry_base ? c->carry_base[-1] : KORB_UNDEF; }
/* Same, from the baked link and the link cell it is measured from (node_opt_aref / node_opt_aset) */
static inline korb_value korb_flink_self(const korb_flink flink, const korb_value *const cell)
{
    const korb_value *const b = korb_flink_base(flink, cell);
    return b ? b[-1] : KORB_UNDEF;
}
/* An operator send's caller_self: a private operator is reached only through a written `self` */
static inline korb_value
korb_op_caller(CTX *const c, const korb_value recv, const uint32_t mid, const korb_flink flink, const korb_value self)
{
    return UNLIKELY(recv == self) && !(flink & KORB_FLINK_SELF) ? korb_nonself_caller(c, recv, mid, self) : self;
}
/* Same, from a frame base known only at run time (a `yield` inside a block: the
 * block frame's base is where its EP cell is). */
static inline void korb_flink_stage_at(CTX *c, const korb_value *const base, const uint32_t line)
{
    c->carry_base = base;
    c->carry_line_bits = korb_flink_line_bits(line);
}

/* The frame base a node addresses through its baked dc_off (which points at the
 * identity cell, base[-4]), or NULL when the node has none. */
#define KORB_FBASE_AT(slots, dc_off) ((dc_off) != INT32_MIN ? &(slots)[(dc_off) - KORB_ID_OFF] : NULL)

/* Frame identity kinds, in the low 3 bits of base[-4] (every pointer they carry
 * is 8-aligned).  A method frame's identity is its method entry — the cell the
 * caller already fills to hand the callee over. */
#define KORB_FID_METHOD 1u   /* korb_method * | 1 */
#define KORB_FID_UNWOUND 2u  /* a dead frame's: its site's line is on the backtrace already (korb_selfsend_entry_slow) */
#define KORB_FID_BLOCK  3u   /* node_entry NODE * | 3 */
#define KORB_FID_MAIN   5u   /* a file's top-level frame: (file sym << 32) | (locals << 4) | (required << 3) | tag */
#define KORB_FID_CFUNC  7u   /* a C method running a block: korb_method * | 7.  Its "frame" is the argument
                              * window, which has no Ruby locals — so it has no EP. */

/* A file frame's identity: the file, plus whether it was require'd (CRuby labels
 * that frame '<top (required)>'). */
/* The prelude stands in for CRuby's core methods written in Ruby, which live in
 * files named "<internal:...>" — specs test for that prefix. */
#define KORB_PRELUDE_FILE "<internal:prelude>"

#define KORB_FID_MAIN_REQUIRED     8u
/* An eval frame: the symbol is the LABEL it borrows from the scope the string was
 * compiled into (CRuby names the eval iseq after it), not a file. */
#define KORB_FID_MAIN_LABEL       16u
/* an eval's top level (labelled after its scope, or with no file): lexically inside the binding it ran in */
#define KORB_FID_EVAL_P(id) (((id) & 7u) == KORB_FID_MAIN && (((id) & KORB_FID_MAIN_LABEL) || ((id) >> 32) == 0))
/* an eval frame's index (from 1) into vm->eval_locals, 0 = none */
#define KORB_FID_EVAL_LOCALS(id) ((uint32_t)(((id) >> 5) & 0x7ffffffu))
static inline korb_value korb_fid_main(uint32_t fsym, bool required) {
    return ((korb_value)fsym << 32) | (required ? (korb_value)KORB_FID_MAIN_REQUIRED : 0) | KORB_FID_MAIN;
}

/* A C method's argument window IS the frame CRuby shows for it ("Kernel#puts"),
 * and it is what a Ruby method called back into from C has to link to — without
 * it the chain ends at that Ruby method.  So a C dispatch through a framed window
 * names itself here for as long as it runs: a load, three stores and a restore
 * per C call, which is what a backtrace that does not stop at `puts` costs.
 * `base` is the argument window = the callee frame's locals base. */
/* A tagged frame link (odd, or 0): never a heap reference, so the CodeQL GC rules do not follow it. */
typedef korb_value korb_flink_t;
static inline korb_flink_t korb_cframe_enter(CTX *c, korb_value *const base, const struct korb_method *const m) {
    const korb_flink_t saved = c->cfunc_link;
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
    c->cfunc_link = korb_flink_cframe(base);
    return saved;
}
/* The identity is NOT cleared: the cell is the call site's header, and every
 * frame built on it writes its own identity first (the @framehdr dispatcher
 * zeroes it before the args run; korb_invoke_* overwrite it).  It is tagged, so
 * the GC root scan skips it either way.  (Parking `saved` in the frame's unused
 * EP cell instead of a C local was tried and measured WORSE: methodchain
 * +4.01% vs +3.18%.) */
static inline void korb_cframe_leave(CTX *c, const korb_flink_t saved) {
    c->cfunc_link = saved;
}

/* Frame locals by NAME (debugger).  `base` is any live frame's locals base — the
 * backtrace link chain yields one for every frame.  The names come from the
 * frame's ISEQ (struct korb_locals_info), so nothing is baked at the reading
 * site.  A block frame's enclosing scopes are searched too, through the EP
 * chain.  false = the name is not in scope there. */
bool korb_frame_local_get(CTX *c, const korb_value *base, uint32_t name_sym, korb_value *out);
bool korb_frame_local_set(CTX *c, korb_value *base, uint32_t name_sym, korb_value v);
uint32_t korb_frame_local_names(CTX *c, const korb_value *base, uint32_t *out, uint32_t max);

/* Cold helpers used by the inlined simple-call fast path below; defined in
 * korb_runtime.c (the SD / all.so reaches them as exported symbols, only on
 * the rare open-env-close / exception-backtrace paths). */
RESULT korb_close_ret(CTX *c, korb_value *scratch, korb_value *frame_base, RESULT r);
RESULT korb_invoke_ret_cold(CTX *c, korb_value *base, uint32_t locals_cnt, RESULT r, uint32_t line, uint32_t mid);
/* node_simple_entry の冷たい尾: RETURN の消費と脱出フレームのクローズ (callee 側の
 * 事情だけ。line / mid は要らない)。 */
RESULT korb_entry_ret_cold(CTX *c, korb_value *base, uint32_t locals_cnt, RESULT r);
/* 呼び出し側に残る冷たい尾: RAISE のバックトレースだけ。base も locals_cnt も
 * 要らないので、dispatch をまたいで生存させる値が無くなる。 */
RESULT korb_call_ret_cold(CTX *c, RESULT r, korb_flink flink, uint32_t mid, korb_value fid);
/* a C method's function, whichever of the two signatures it has */
static inline void (*korb_method_cfn(const struct korb_method *const m))(void)
{
    return m->uses_block ? (void (*)(void))m->rbfn : (void (*)(void))m->rfn;
}
/* a cached C method's call: under its C frame when the site is framed; a block-taking one is called without a block.
 * fn / blk are m's (korb_method_cfn, uses_block), or an SD's constants for them. */
static inline __attribute__((always_inline)) RESULT
korb_cfunc_call_fn(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, const struct korb_method *m,
                   const bool blk, void (*const fn)(void))
{
    korb_value *const cbase = &slots[-(korb_sword_t)argc];
    const bool framed = KORB_FLINK_FRAMED(flink);
    const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, cbase, m) : 0;
    const RESULT r = blk
        ? ((korb_method_blk_fn)fn)(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), NULL, NULL, NULL)
        : ((korb_method_fn)fn)(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
    if (LIKELY(framed)) korb_cframe_leave(c, saved);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return korb_call_ret_cold(c, r, flink, mid, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
}
/* A hinted site's C call (node_send) is a function of its own in a patch SD (koruby_gen.rb site_fn): inlined, what the
 * call keeps across is saved at the entry of the whole SD; in one helper shared by the SD's sites, gcc calls through a
 * register when they name different functions. */
typedef RESULT (*korb_cfn_out_t)(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, const struct korb_method *m);
#if defined(ASTRO_SD_PATCH) && !defined(KORB_CFN_SITE_INLINE)   /* KORB_CFN_SITE_INLINE: make test-sd-entry's negative control */
#define KORB_CFN_SITE_DEF(sd, e, blk) \
    static __attribute__((noinline)) RESULT \
    sd##_cfn(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, const struct korb_method *m) \
    { return korb_cfunc_call_fn(c, slots, mid, flink, argc, m, blk, HOLE_EQ_FN(0, e)); }
#define KORB_CFN_SITE_REF(sd, k, e) ((void)(k), (void (*)(void))sd##_cfn)
#define KORB_CFN_SITE_CALL(ic, c, slots, mid, flink, argc, m) (((korb_cfn_out_t)(ic)->cfn)(c, slots, mid, flink, argc, m))
#else   /* the hole needs the SD's pool: called in place */
#define KORB_CFN_SITE_DEF(sd, e, blk)
#define KORB_CFN_SITE_REF(sd, k, e) HOLE_EQ_FN(k, e)
#define KORB_CFN_SITE_CALL(ic, c, slots, mid, flink, argc, m) korb_cfunc_call_fn(c, slots, mid, flink, argc, m, (ic)->cblk, (ic)->cfn)
#endif
static inline __attribute__((always_inline)) RESULT
korb_cfunc_call(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, const struct korb_method *m)
{
    return korb_cfunc_call_fn(c, slots, mid, flink, argc, m, m->uses_block, korb_method_cfn(m));
}
RESULT korb_call_ret_cold_s(CTX *c, RESULT r, const korb_value *slots, uint32_t argc, uint32_t mid);   /* sdi28 */
RESULT korb_call_ret_cold_e(CTX *c, RESULT r, const korb_value *slots, uint32_t argc);   /* the name from the callee's identity */
RESULT korb_entry_exit(CTX *c, korb_value *top, uint32_t locals_cnt, RESULT r);   /* sdi28: node_simple_entry's slow exit (base = top - locals_cnt) */
RESULT korb_dm_entry_slow(CTX *c, NODE *n, korb_value *slots);   /* EXPERIMENT DMSD: node_dm_entry's rare entry (korb_send.c) */
RESULT korb_dm_entry_exit(CTX *c, korb_value *base, const struct korb_method *dm_saved, RESULT r);   /* ... and its slow exit */
RESULT korb_selfsend_entry_run(CTX *c, korb_value *slots, uint32_t argc, uint32_t mid);   /* node_selfsend_entry's body (korb_send.c) */
RESULT korb_new_entry_run(CTX *c, korb_value *slots, uint32_t argc);   /* node_new_entry's body (korb_send.c), EXPERIMENT NEWFAST */
RESULT korb_entry_overflow(CTX *c, korb_value *slots);   /* a stack overflow with no frame of its own */
RESULT korb_entry_interrupts(CTX *c, korb_value *slots, uint32_t live_cnt);   /* node_simple_entry's poll: slots is above its args and locals */
RESULT korb_entry_overflow_at(CTX *c, korb_value *slots, uint32_t params_cnt);   /* sdi28: an entry's, its frame is at slots - params_cnt */
/* the C stack's soft guard (korb_runtime.c): a PROT_NONE page under cstack_limit stands in for node_simple_entry's rsp compare */
#define KORB_SIGSTK_HDR 64                                    /* the alternate signal stack's header: the CTX the fault handler serves */
void korb_cstack_guard_arm(CTX *c, const char *limit);
void korb_cstack_guard_forget(CTX *c, const char *limit);   /* a stack given back: drop its open guard from the list */
bool korb_cstack_guard_open_here(const CTX *c);              /* the running stack's guard is one of the open ones */
/* a Thread / Fiber switch: the stack now running may have its guard open, so the next poll tries to close it */
static inline void korb_cstack_guard_switched(CTX *c) {
    if (UNLIKELY(c->cstack_guard_off)) __atomic_or_fetch(&c->interrupt_flag, KORB_INT_GUARD, __ATOMIC_RELAXED);
}
void korb_cstack_guard_start(CTX *c);                        /* main.c: after the CTX, the process stack's guard */
void korb_cstack_guard_rearm(CTX *c);                        /* a rescue well above an opened guard closes it */
bool korb_cstack_guard_hit(const void *addr);                /* the SIGSEGV handler: was it the guard? */
/* the native stack pointer for the C-stack check: gcc 14+ reads rsp; elsewhere (clang, wasi-sdk) the frame address */
#if defined(__has_builtin)
#if __has_builtin(__builtin_stack_address)
#define KORB_STACK_ADDR() ((const char *)__builtin_stack_address())
#endif
#endif
#ifndef KORB_STACK_ADDR
#define KORB_STACK_ADDR() ((const char *)__builtin_frame_address(0))
#endif
RESULT korb_send_site(CTX *c, korb_value *slots, uint32_t mid, int32_t self_off, uint32_t argv_cnt, struct korb_inlcache *ic);   /* sdi28: a whole node_send, out of line (the SDI sends' fallback) */
/* main.c: a node synthesized at runtime (attr_reader entry) — bind to a baked SD / instantiate like a parsed body. */
void   korb_synth_node_ready(const struct korb_vm *vm, NODE *n);
void   korb_synth_node_ready_core(const struct korb_vm *vm, NODE *n);   /* main.c: a prelude method's entry (also under --plain) */
struct Node *korb_blk_entry_of(CTX *c, struct korb_method *m);   /* korb_runtime.c: m->blk_entry, built at the first fill */
struct Node *korb_kw_entry_of(CTX *c, struct korb_method *m);    /* korb_runtime.c: m->kw_entry, the same */
void   korb_optent_put(struct korb_vm *vm, const struct Node *body, struct Node **es, uint32_t es_n);   /* parse.c: the per-argc entries it built */
NODE  *korb_dm_bref_of(struct korb_vm *vm, NODE *entry, bool bind);   /* a define_method block's entry with a `$~` of its own (parse.c: bind = false) */
NODE  *korb_dm_entry_of(struct korb_vm *vm, NODE *iseq, bool bind);   /* EXPERIMENT DMSD: a block's define_method entry (parse.c: bind = false) */
void   korb_optent_blk_put(struct korb_vm *vm, const struct Node *body, struct Node *blk);   /* parse.c: a yielding method's block-call entry */
void   korb_optent_kw_put(struct korb_vm *vm, const struct Node *body, struct Node *kw);   /* parse.c: a keyword method's dense entry */
void   korb_optent_kwd_put(struct korb_vm *vm, const struct Node *body, struct Node *kwd);   /* parse.c: its no-keywords entry */
#define KORB_REST_ENTRIES 4u   /* a rest method's entries: argc = req_cnt .. req_cnt + 3 */
void   korb_optent_rest_put(struct korb_vm *vm, const struct Node *body, struct Node **rs);   /* parse.c: a rest method's entries */
struct Node *korb_rest_entry_build(struct korb_node_arena *na, struct Node *body, uint32_t req_cnt, uint32_t argc, int32_t rest_slot, uint32_t locals_cnt, uint32_t flags);
struct Node *korb_rest_entry_of(const struct korb_vm *vm, struct korb_method *m, uint32_t argc);   /* NULL: not that shape / argc */
struct Node *korb_kwd_entry_build(struct korb_node_arena *na, const struct korb_kw_info *kw, struct Node *body, uint32_t params_cnt, uint32_t locals_cnt, uint32_t flags);
/* ic->ekey of a keyword site's dense entry: the kwargs fallback's korb_send_cached shares the cache and installs a plain
 * entry there (an attr writer, a class's `self.[]`), which the dense test must never take (a klass word is 8-aligned) */
#define KORB_KW_EKEY(klass) ((korb_value)(klass) | 2u)
/* the keyword cells right after the positionals, in declared order, no **rest: a call giving every keyword in that
 * order has them staged where the body reads them (korb_kw_dense_call_p), so a node_simple_entry takes it */
static inline bool korb_kw_dense_layout_p(const struct korb_kw_info *kw, uint32_t params_cnt) {
    if (kw == NULL || kw->kwrest_slot != -1) return false;
    for (uint32_t j = 0; j < kw->count; j++) if (kw->entries[j].slot != params_cnt + j) return false;
    return true;
}
/* korb_kwd_entry_build's shape: the dense layout, every keyword with a default */
static inline bool korb_kwd_layout_p(const struct korb_kw_info *kw, uint32_t params_cnt) {
    if (!korb_kw_dense_layout_p(kw, params_cnt)) return false;
    for (uint32_t j = 0; j < kw->count; j++) if (kw->entries[j].deflt == NULL) return false;
    return true;
}
void   korb_bt_unwind(CTX *c, KorbException *e, uint32_t line, uint32_t mid, const struct korb_method *m);
void   korb_bt_note_ptr(struct korb_vm *vm, const void *p);   /* a frame-top marker target (cold: definition time) */
void   korb_bt_note_method(struct korb_vm *vm, const struct korb_method *m);
const char *korb_bt_cur_file(const struct korb_vm *vm);
void   korb_dispatchers_swapped(struct korb_vm *vm);   /* code-store swap → refill fat inline caches */

/* Streamlined invocation of a "simple" ISEQ method (only required positional
 * params; the caller guarantees m->is_simple).  always_inline so it folds into
 * the dispatch site — both korb_call_cached / korb_send_cached (korb_runtime.c)
 * and node_call's specialized dispatcher (code_store SD) inline it, removing a
 * cross-module call layer on the hot recursive / method-call path. */
/* True if frame `base` owns an OPEN env in its EP cell (a clean even KorbEnv
 * whose loc is this frame) → its return must close it.  `closed` matters: a
 * later frame can land on the same slots address while holding an env that was
 * closed at ITS defining frame's return (a define_method body's EP is the proc's
 * env, whose loc is that long-gone frame).  Re-closing copies the new frame's
 * locals over the captured ones — the values silently change under the closure. */
/* The `$~` cell (builtins/regexp.c).  Ruby scopes the backref to the METHOD
 * frame: an ISEQ invoke parks the caller's and starts at nil. */
korb_value *korb_re_tilde_cell(CTX *c);
void korb_bref_grow(CTX *c);   /* korb_runtime.c: out of line, every method entry with a backref scope inlines the push (sdi29) */
void korb_lastline_resolve(CTX *c);   /* korb_runtime.c */
/* `$_` is per method frame too (CRuby's svar): it rides the same save / restore as `$~`. */
static inline korb_value *korb_lastline_cell(CTX *c) {
    if (UNLIKELY(c->vm->lastline_idx1 == 0)) korb_lastline_resolve(c);
    return &c->vm->const_vals[c->vm->lastline_idx1 - 1];
}
/* bref_base tag bit 2: the entry parked a `$_` too (bref_ll holds it; bit 1 is node_bref_block's marker) */
#define KORB_BREF_LL 2u
/* A marker alias holds a raw index in bref_ll and always leaves KORB_BREF_LL clear. */
#define KORB_BREF_ALIAS 4u
/* On a scope entry, bit 4 marks a running block of a closed class body. */
#define KORB_BREF_CLOSED_CLASS 4u
/* ll: the scope touches `$_` too: park the caller's and start at nil */
static inline void korb_bref_push(CTX *c, korb_value v, const korb_value *const base, const bool ll) {
    if (UNLIKELY(c->bref_n == c->bref_cap)) korb_bref_grow(c);
    if (UNLIKELY(ll)) {
        korb_value *const cell = korb_lastline_cell(c);
        c->bref_ll[c->bref_n] = *cell; *cell = KORB_NIL;
        c->bref_base[c->bref_n] = (const korb_value *)((uintptr_t)base | KORB_BREF_LL);
    }
    else c->bref_base[c->bref_n] = base;
    c->bref_saved[c->bref_n++] = v;
}
const korb_value *korb_block_home_base(const struct korb_vm *vm, const korb_value *base);   /* korb_runtime.c */
const korb_value *korb_block_bref_home(CTX *c, const korb_value *base);   /* korb_runtime.c: the same, the main top level too */
const korb_value *korb_ep_home_base(const struct korb_vm *vm, korb_value h);   /* korb_runtime.c */
uint32_t korb_dregx_src_enc(struct korb_vm *vm, korb_value src, uint32_t flags);   /* korb_runtime.c */
/* The bref entry parking home frame `hb`'s `$~` (UINT32_MAX: the cell is already
 * its own).  From the top: the lowest method entry above the home holds it; a
 * marker node_bref_block left for the same home (tag bit 1) means the cell does. */
static inline uint32_t korb_bref_home_index(const CTX *const c, const korb_value *const hb) {
    uint32_t k = UINT32_MAX, al = UINT32_MAX;
    if (hb == NULL || hb < c->slots || hb >= c->slots_limit) return k;   /* not the stack the entries are on */
    for (uint32_t i = c->bref_n; i-- > 0; ) {
        const uintptr_t eb = (uintptr_t)c->bref_base[i];
        if (eb & 1u) {
            if ((const korb_value *)(eb & ~(uintptr_t)7u) == hb) break;
            if (eb & KORB_BREF_ALIAS) al = (uint32_t)c->bref_ll[i];
            continue;
        }
        if ((const korb_value *)(eb & ~(uintptr_t)(KORB_BREF_LL | KORB_BREF_CLOSED_CLASS)) <= hb) break;
        k = i;
    }
    return k == al ? UINT32_MAX : k;   /* a marker above already put that entry's value on the cell */
}
/* korb_bref_home_index for `$_`: the lowest entry above the home that parked a `$_` (UINT32_MAX: the cell is the home's) */
static inline uint32_t korb_bref_home_index_ll(const CTX *const c, const korb_value *const hb) {
    uint32_t k = UINT32_MAX;
    if (hb == NULL || hb < c->slots || hb >= c->slots_limit) return k;
    for (uint32_t i = c->bref_n; i-- > 0; ) {
        const uintptr_t eb = (uintptr_t)c->bref_base[i];
        if (eb & 1u) { if ((const korb_value *)(eb & ~(uintptr_t)7u) == hb) break; continue; }
        if ((const korb_value *)(eb & ~(uintptr_t)(KORB_BREF_LL | KORB_BREF_CLOSED_CLASS)) <= hb) break;
        if (eb & KORB_BREF_LL) k = i;
    }
    return k;
}
static inline korb_value korb_bref_pop(CTX *c) {
    if (UNLIKELY(c->bref_n == 0)) return KORB_NIL;
    --c->bref_n;
    if (UNLIKELY((uintptr_t)c->bref_base[c->bref_n] & KORB_BREF_LL)) *korb_lastline_cell(c) = c->bref_ll[c->bref_n];
    return c->bref_saved[c->bref_n];
}
const korb_value *korb_bref_returned_home_loc(const CTX *c, const korb_value *base);   /* korb_runtime.c */
uint32_t korb_bref_entry_from(const CTX *c, const korb_value *g);   /* korb_runtime.c */
uint64_t korb_bref_block_enter(CTX *c, const korb_value *base, const korb_value *hb, uint32_t caller_home);   /* korb_runtime.c */
void korb_bref_block_leave(CTX *c, const korb_value *base, uint64_t scope);
korb_value korb_bref_closed_class(const CTX *c, const korb_value *base);
const korb_value *korb_bref_active_class(const CTX *c, korb_value env);
RESULT korb_bref_run_closed_class(CTX *c, const korb_value *base, korb_value env, NODE *body, korb_value *slots);
const korb_value *korb_bref_isolated_outer(CTX *c, const korb_value *base);   /* korb_runtime.c */
bool korb_bref_home_method_returned(const struct korb_vm *vm, const korb_value *base);   /* korb_runtime.c */

static inline bool korb_frame_escaped(const korb_value *base) {
    const korb_value pv = korb_ep_get(base);
    return pv != 0 && (pv & 7u) == 0 && VAL2ENV(pv)->loc == base && !VAL2ENV(pv)->closed;
}

/* a Complex pair with a user Numeric part (SimpleRat): == goes through the parts' #== (f_eqeq_p), not the C compare */
static inline bool
korb_cpx_user_parts_p(const korb_value a, const korb_value b)
{
    const korb_value p[4] = { VAL2CPX(a)->re, VAL2CPX(a)->im, VAL2CPX(b)->re, VAL2CPX(b)->im };
    for (int k = 0; k < 4; k++)
        if (KORB_OBJECT_P(p[k]) && !KORB_RATIONAL_P(p[k]) && !KORB_BIGNUM_P(p[k]) && !KORB_FLOAT_P(p[k])) return true;
    return false;
}

/* A user instance whose #== (and, for !=, also #!=) is still BasicObject's: `a == b` of two distinct objects is
 * then false without the send.  The class's answer (both bits) stays while the method serial does. */
static inline bool
korb_obj_eq_default_p(CTX *c, const korb_value v, const bool neq)
{
    const korb_value dcls = korb_hdr_klass(v);
    if (!KORB_CLASS_P(dcls) || UNLIKELY(c->refinements != KORB_NIL)) return false;   /* a refined == decides per site */
    const KorbClass *const k = VAL2CLASS(dcls);
    if (LIKELY(k->eq_dflt_serial == (uint32_t)c->vm->method_serial + 1u)) return (k->eq_dflt & (neq ? 2u : 1u)) != 0;
    return korb_obj_eq_default_fill(c, dcls, neq);
}
korb_value korb_block_flink_defframe(CTX *c, const NODE *block, korb_value prev, const korb_value *dst);   /* korb_runtime.c */
static inline __attribute__((always_inline)) void
korb_block_nil_locals(korb_value *restrict dst, uint32_t n) {
    switch (n) {
        case 0: return;
        case 4: dst[3] = 0; /* fallthrough */
        case 3: dst[2] = 0; /* fallthrough */
        case 2: dst[1] = 0; /* fallthrough */
        case 1: dst[0] = 0; return;
        default: memset(dst, 0, (size_t)n * sizeof(korb_value)); return;
    }
}

static inline __attribute__((always_inline)) korb_value
korb_block_flink(CTX *c, const NODE *block, korb_value prev, const korb_value *dst, const korb_value *const cb)
{
    /* `top` is the cell above the block frame's self; both tests are against
     * it, so only one address is materialized.  `cb` is the carry the caller
     * took at its entry (a `yield` handed it the frame it is in), or NULL. */
    const korb_value *const top = dst + 2;
    if (UNLIKELY(cb != NULL)) {
        c->carry_base = NULL;                     /* single use (the slow path cleared it already) */
        if (LIKELY(cb + 2 < top)) {
            const uint64_t d = (uint64_t)(top - cb) - 2u;
            return LIKELY(d < KORB_FLINK_DIST_MAX)
                 ? (((korb_value)c->carry_line_bits << 14) | ((korb_value)d << 2) | 1u)
                 : korb_flink_make_wide_bits(c->carry_line_bits, d);
        }
    }
    /* the C method's own window must lie below the frame it is about to run */
    const korb_value fl = c->cfunc_link;               /* already tagged: stored as-is */
    if (LIKELY(fl != 0 && fl < (korb_value)(uintptr_t)top)) return fl;
    return korb_block_flink_defframe(c, block, prev, dst);
}

/* korb_block_flink with the carry in hand (a yield's own baked link): c->carry_base is never armed, so nothing to clear */
static inline __attribute__((always_inline)) korb_value
korb_block_flink_at(CTX *c, const NODE *block, korb_value prev, const korb_value *dst, const korb_value *const cb,
                    const uint32_t line_bits)
{
    const korb_value *const top = dst + 2;
    if (LIKELY(cb != NULL && cb + 2 < top)) {
        const uint64_t d = (uint64_t)(top - cb) - 2u;
        return LIKELY(d < KORB_FLINK_DIST_MAX) ? (((korb_value)line_bits << 14) | ((korb_value)d << 2) | 1u)
                                               : korb_flink_make_wide_bits(line_bits, d);
    }
    const korb_value fl = c->cfunc_link;
    if (LIKELY(fl != 0 && fl < (korb_value)(uintptr_t)top)) return fl;
    return korb_block_flink_defframe(c, block, prev, dst);
}

/* the yield's abnormal or rare tail (korb_runtime.c): redo, next, break / raise, an escaped frame, a preemption */
RESULT korb_block_yield_tail(CTX *c, korb_value *slots, NODE *block, korb_value *bf1, uint32_t blocals, RESULT r, bool is_lambda);
RESULT korb_block_yield_tail_e(CTX *c, korb_value *slots, RESULT r);   /* EXPERIMENT BLKSITE: the block read back from its frame's identity */
/* korb_yield_inl's way out: korb_yield wants the link staged (a raise before the block frame's header names the yield) */
static inline RESULT
korb_yield_staged(CTX *c, korb_value *slots, uint32_t argc, uint32_t line, uint64_t flink,
                  korb_value block_entry, korb_value def_env, korb_value *captured_self)
{
    korb_flink_stage(c, flink, slots);
    return korb_yield(c, slots, argc, line, block_entry, def_env, captured_self);
}
/* korb_yield for node_yield: korb_block_yield's binding in the yield's own SD (argc a constant there) for a literal
 * block whose shape korb_block_yield already found simple, taking exactly argc params; anything else is korb_yield */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_yield_inl(CTX *c, korb_value *slots, const uint32_t argc, uint32_t line, const uint64_t flink,
               korb_value block_entry, korb_value def_env, korb_value *captured_self)
{
    NODE *const block = (NODE *)(uintptr_t)((uintptr_t)block_entry & ~(uintptr_t)1u);
    /* the baked link's distance d (bits 2..13) is 1..4094 (no wide bits): the block frame's link is then the yield's own with d + 1
     * (what korb_block_flink_at computes: cb = slots - d, top = slots + 3), so one add; any other link takes korb_yield */
    if (UNLIKELY(((uintptr_t)block_entry & 1u) == 0 || block == KORB_BLK_CPROC || !block->head.flags.yield_simple ||
                 (korb_value *)(uintptr_t)def_env == KORB_BLK_FWD || block->u.node_entry.params_cnt != argc ||
                 (uint64_t)((flink & 0xFFFFFFFF80003FFCull) - 4u) >= ((uint64_t)4094u << 2)))
        return korb_yield_staged(c, slots, argc, line, flink, block_entry, def_env, captured_self);
    const korb_value *const argv = slots - argc;
    const uint32_t blocals = block->u.node_entry.locals_cnt;
    korb_value *const bf = slots + 3;                             /* block frame: base B = bf+1 (as korb_block_yield) */
    korb_value *const resv = bf + 1 + blocals + KORB_FRAME_SLACK;
    /* as node_simple_entry: under the high-water the limit holds; the C stack is the soft guard's (a compare on wasi) */
    if (UNLIKELY(resv > c->slots_high_water)) {
        if (resv > c->slots_limit) return korb_yield_staged(c, slots, argc, line, flink, block_entry, def_env, captured_self);   /* it raises */
        c->slots_high_water = resv;
    }
#ifdef __wasi__
    if (UNLIKELY(KORB_STACK_ADDR() < c->cstack_limit)) return korb_yield_staged(c, slots, argc, line, flink, block_entry, def_env, captured_self);
#endif
    bf[-3] = (korb_value)(uintptr_t)block + KORB_FID_BLOCK;
    bf[-2] = flink + 4u;
    bf[-1] = def_env;
    for (uint32_t i = 0; i < argc; i++) bf[1 + i] = argv[i];
    if (blocals > argc) korb_block_nil_locals(&bf[1 + argc], blocals - argc);
    bf[0] = *captured_self;
    const RESULT r = (*block->head.dispatcher)(c, block, bf + 1 + blocals);
    /* an escaped frame has its EP cell replaced by its env (korb_frame_escaped), so an EP still def_env is not escaped: one compare, the tail asks the rest */
    if (LIKELY(r.state == KORB_NORMAL) && LIKELY(bf[-1] == def_env) && LIKELY(!c->interrupt_flag)) return r;
    return korb_block_yield_tail_e(c, slots, r);   /* nothing but slots live across the block (2 spills + 2 reloads a yield) */
}

RESULT korb_proc_call_tail(CTX *c, korb_value *slots, uint32_t argc, NODE *block, korb_value *bf1, uint32_t blocals, RESULT r,
                           const korb_value *from, bool is_lam);   /* builtins/symbol.c */
/* Proc#call of a plain block in the call site's SD (KORB_SDI_PROC_CALL<n>): korb_m_proc_call + korb_block_yield's common
 * case, the block frame on the cursor linked straight to the calling frame (no Proc#call frame, as CRuby shows none).
 * A lambda too: with exactly its parameters' argc its strict arity and no auto-splat change nothing, and its `return` /
 * `break` are korb_proc_call_tail's.  false: anything else (a method / symbol proc, refinements, an eval cref,
 * ruby2_keywords, another arity) */
static inline __attribute__((always_inline, no_stack_protector)) bool
korb_proc_call_inl(CTX *c, korb_value *slots, const uint64_t flink, const korb_value pv, const uint32_t argc, RESULT *out)
{
    const KorbProc *p = VAL2PROC(pv);
    NODE *const block = p->iseq;
    if (UNLIKELY(block == NULL || block == KORB_BLK_CPROC || !block->head.flags.yield_simple || p->ruby2_kw ||
                 p->refine_set != KORB_NIL || block->u.node_entry.params_cnt != argc ||
                 (KORB_CLASS_P(p->eval_cref) && p->eval_cref != c->eval_cref)))
        return false;
    const struct korb_param_info *const pi = (const struct korb_param_info *)block->u.node_entry.param_info;
    if (UNLIKELY(pi != NULL && pi->r2k)) return false;
    /* a proc calling itself has no method entry on the way down: poll here (the soft guard's fault raises) */
    if (UNLIKELY(c->interrupt_flag)) {
        const RESULT ir = korb_interrupts(c, slots);
        if (UNLIKELY(ir.state != KORB_NORMAL)) { *out = ir; return true; }
        p = VAL2PROC(slots[-(korb_sword_t)argc - 1]);   /* pv is staged there by both callers; a trap may have GC'd */
    }
    const korb_value *const argv = slots - argc;
    const uint32_t blocals = block->u.node_entry.locals_cnt;
    korb_value *const bf = slots + 3;
    korb_value *const resv = bf + 1 + blocals + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_high_water)) {
        if (resv > c->slots_limit) return false;   /* the send raises */
        c->slots_high_water = resv;
    }
#ifdef __wasi__
    if (UNLIKELY(KORB_STACK_ADDR() < c->cstack_limit)) return false;
#endif
    const korb_value prev = p->env;
    const korb_value *const from = korb_flink_base(flink, slots - argc - 3);   /* a send's link counts from its base[-3] */
    bf[-3] = (korb_value)(uintptr_t)block + KORB_FID_BLOCK;
    bf[-2] = korb_block_flink_at(c, block, prev, bf - 2, from, korb_flink_line_bits_of(flink));
    bf[-1] = prev;
    for (uint32_t i = 0; i < argc; i++) bf[1 + i] = argv[i];
    if (blocals > argc) korb_block_nil_locals(&bf[1 + argc], blocals - argc);
    bf[0] = p->self;
    const RESULT r = (*block->head.dispatcher)(c, block, bf + 1 + blocals);
    if (LIKELY(r.state == KORB_NORMAL) && LIKELY(!korb_frame_escaped(bf + 1)) && LIKELY(!c->interrupt_flag)) *out = r;
    else *out = korb_proc_call_tail(c, slots, argc, block, bf + 1, blocals, r, from, VAL2PROC(slots[-(korb_sword_t)argc - 1])->is_lambda);   /* the body may have GC'd */
    return true;
}

static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_simple_impl(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc,
                        uint32_t line, uint32_t mid, korb_value self, korb_value def_class, const bool poll)
{
    if (UNLIKELY(argc != (uint32_t)m->params_cnt))
        return korb_raise_arity(c, slots, m, mid, line,
                                "wrong number of arguments (given %u, expected %d)", argc, m->params_cnt);
    korb_value *const base = slots - argc;
    if (argc != 0) korb_kwargs_unmark_pos(c, slots, &base[argc - 1]);   /* fixed positional: the call-site kwargs mark stops here */
    korb_ep_set(base, 0);   /* the site writes only the link: EP / identity are the entry's */
    const uint32_t locals_cnt = m->locals_cnt;
    char cstack_probe;
    korb_value *const resv = base + locals_cnt + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit))
        return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    /* zero the genuine locals (body locals + synth temps) that the body may
     * read/GC-scan.  Inline the small counts (the vast majority of methods) to
     * skip the __memset PLT call. */
    if (locals_cnt > argc) {
        const uint32_t nz = locals_cnt - argc;
        korb_value *const z = base + argc;
        switch (nz) {
            case 4: z[3] = 0;   /* fallthrough */
            case 3: z[2] = 0;   /* fallthrough */
            case 2: z[1] = 0;   /* fallthrough */
            case 1: z[0] = 0; break;
            default: memset(z, 0, nz * sizeof(korb_value));
        }
    }
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));   /* identity at base[-4]; super/__method__/backtrace source */
    /* self is already at base[-1] (the caller's staged receiver) — not copied to a
     * top cell.  Every korb_invoke_simple caller stages self there (bottom header). */
    (void)def_class; (void)self;
    NODE *const body = m->body;
    /* preemption point, as node_simple_entry's: a send / public_send recursion never enters through it (poll = the cold copy) */
    if (UNLIKELY(poll) && UNLIKELY(c->interrupt_flag)) CHECK(korb_entry_interrupts(c, base + locals_cnt, locals_cnt));
    const bool bref_scope = UNLIKELY(m->uses_backref != 0);   /* $~ is per method frame */
    if (bref_scope) { korb_value *const bcell = korb_re_tilde_cell(c); korb_bref_push(c, *bcell, base, (m->uses_backref & 2u) != 0); *bcell = KORB_NIL; }
    RESULT r = (*body->head.dispatcher)(c, body, base + locals_cnt);
    if (bref_scope) *korb_re_tilde_cell(c) = korb_bref_pop(c);   /* re-read: the table may have grown */
    if (r.state == KORB_RETURN) {
        /* Consume only a return targeted at this method (NULL = nearest-method,
         * the common case) — a block's `return` aimed at an outer method passes
         * through unchanged. */
        if (c->return_target == NULL || c->return_target == base) {
            r.state = KORB_NORMAL;
            c->return_target = NULL;
        }
    }
    else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value))   /* non-exception RAISE payload (thread kill / throw): no backtrace */
        korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* The pending-interrupt case in one cold out-of-line copy (korb_send.c), so the inlined callers keep only flag test + jne. */
RESULT korb_invoke_simple_polled(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc, uint32_t line, uint32_t mid);
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_simple(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc,
                   uint32_t line, uint32_t mid, korb_value self, korb_value def_class)
{
    if (UNLIKELY(c->interrupt_flag)) return korb_invoke_simple_polled(c, slots, m, argc, line, mid);
    return korb_invoke_simple_impl(c, slots, m, argc, line, mid, self, def_class, false);
}

/* No poll: for a caller whose own entry polls anyway (kcx_send_fast: an rb_funcall from a C extension; any Ruby recursion through it re-enters via node_simple_entry),
 * where one more live value would add a push to a hot prologue. */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_simple_nopoll(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc,
                          uint32_t line, uint32_t mid, korb_value self, korb_value def_class)
{
    return korb_invoke_simple_impl(c, slots, m, argc, line, mid, self, def_class, false);
}

/* EXPERIMENT acct48 (korb_runtime.c): the binding stub an instance calls, and the undo when its cache is refilled. */
RESULT korb_entry_call(CTX *c, NODE *body, korb_value *slots, const struct korb_inlcache *ic);
void korb_dc_refill(struct korb_vm *vm, struct korb_inlcache *ic);
/* after every write of ic->body: a cache left without one is not called through, so its calls can wait for the next */
static inline void
korb_dc_body_set(struct korb_vm *const vm, struct korb_inlcache *const ic)
{
    if (UNLIKELY(ic->dc_bound) && !ic->poly && ic->body != NULL) korb_dc_refill(vm, ic);   /* only a bound site is in vm->dc_tab */
}
void korb_hot_purge_dead(struct korb_node_arena *na);   /* main.c */
node_dispatcher_func_t korb_hot_tramp(void);   /* main.c: the weave trampoline a body may still be on */
RESULT korb_bind_first_dispatch(CTX *c, NODE *n, korb_value *slots);   /* main.c: KORUBY_BIND=lazy, a body before its first run */
/* main.c: prelude_ast.so's method bodies are built at their first use (koruby_pa_load) */
extern const struct NodeKind korb_pa_lazy_kind;
RESULT korb_pa_lazy_dispatch(CTX *c, NODE *n, korb_value *slots);
NODE *korb_pa_hole(struct korb_vm *vm, size_t size, uint32_t body);
void korb_pa_place(struct korb_node_arena *na, NODE *n);
void korb_pa_ready(NODE *n);
void korb_pa_filled(struct korb_vm *vm, NODE *n, node_dispatcher_func_t was);
void korb_pa_hash_ids(const struct korb_vm *vm, NODE *const *nodes, const uint64_t *hv, const uint32_t *hok, const uint32_t *ids, uint32_t n);
NODE *korb_node_alloc_raw(struct korb_node_arena *na, size_t size);
static inline bool korb_pa_unbuilt_p(const NODE *const n) { return n->head.kind == &korb_pa_lazy_kind || n->head.flags.pa_above; }

/* Cache-driven simple invoke.  The frame setup now lives in the callee's
 * node_simple_entry SD (where params_cnt / locals_cnt are constants), so all
 * that remains here is: write the callee's identity into base[-4] — where it
 * stays for the life of the frame — and dispatch.  Nothing stays live across the call: the cold tail reads the line
 * from the link in base[-3] and the name from the identity in base[-4] (the cache matched m by that name). */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_entry_ic(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argc)
{
    korb_id_set(slots - argc, ic->fid);   /* the callee frame's identity */
    /* the body's dispatcher now, not the one cached at fill: a body still on the weave trampoline when the
     * site filled stays there otherwise (each call went through korb_first_dispatch's forward, 16% of o.m0) */
#if defined(ASTRO_SD_PATCH)
    /* EXPERIMENT acct48: in a woven instance the call goes to a host stub that binds this very call to the body's
     * dispatcher (a direct rel32, as a PLT entry would), so later calls are one predicted direct call, not an
     * indirect one through two loads. */
    const RESULT r = korb_entry_call(c, ic->body, slots, ic);
#else
    const RESULT r = (*ic->body->head.dispatcher)(c, ic->body, slots);
#endif
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    /* The site's line rides the frame link it stored in base[-3]; reading it
     * back here keeps it out of the hot path entirely. */
    return korb_call_ret_cold_e(c, r, slots, argc);   /* sdi28: the argument loads in the shared tail */
}


/* a site that stages a keywords Hash (node_kwargs_mark: `m("k" => v)`, `m(k: 1, **h)`) never gets the entry fast path, so
 * every call of it reaches a C invoker that ends the mark: a filled cache knows the site's kind (the user's "cache it") */
static inline void
korb_ic_kwsite(struct korb_inlcache *ic, const korb_value *slots, uint32_t argc)
{
    if (argc != 0 && korb_kwargs_hash_p(slots[-1])) ic->ekey = KORB_IC_NONE;
}

/* korb_invoke_entry_ic from C: the argv a C method or a keywords call staged may end in a marked Hash, which a
 * positional entry must not keep (the entry itself no longer looks) */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_entry_ic_c(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argc)
{
    if (argc != 0) korb_kwargs_unmark_pos(c, slots, &slots[-1]);
    return korb_invoke_entry_ic(c, slots, ic, argc);
}

/* `super` into a C method: its call with the receiver and the block parked in scanned scratch (korb_super_slow's arm,
 * without the trace hooks: the callers test the trace mask) */
static inline __attribute__((always_inline)) RESULT
korb_super_cfunc(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t argc, uint32_t line, uint32_t mid,
                 korb_value self, NODE *block, korb_value *def_env, korb_value captured_self)
{
    slots[0] = self;                          /* receiver in scratch (rooted below the rfn cursor) */
    slots[1] = captured_self;                 /* park in scanned slot for rbfn cself ptr */
    const korb_ref recv = KORB_REF_AT(&slots[0]);
    const korb_slice args = KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc);
    const RESULT r = m->uses_block ? m->rbfn(c, slots + 2, recv, args, block, def_env, &slots[1]) : m->rfn(c, slots + 1, recv, args);
    if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, (struct korb_method *)m);   /* the C frame, at the `super` line */
    return r;
}

/* A fixed-argc super site whose cache holds korb_super's entry or C-method arm for this frame (sc->ecell[block?]) and self's klass word.  A
 * keywords-marked or ruby2_keywords last arg is left to korb_super (it unmarks / copies it). */
static inline __attribute__((always_inline)) bool
korb_super_sd_ok(const CTX *c, const struct korb_supcache *sc, korb_value dc, korb_value self, korb_value bi,
                 const korb_value *const args, uint32_t argc)
{
    /* LIKELY on each test: the callers' one LIKELY over the chain left fwd_lv's hit 3 taken jumps (§20.31) */
    return LIKELY(sc->ecell[(uintptr_t)bi & 1u] == dc) && LIKELY((KORB_WORD(self) & 7u) == 0) && LIKELY(self != 0) &&
           LIKELY(sc->klass == korb_hdr_klass(self)) && LIKELY(sc->serial == c->vm->method_serial) && LIKELY(c->refinements == KORB_NIL) &&
           LIKELY(argc == 0 || !korb_hash_marked_p(args[argc - 1], KORB_FL_KWARGS | KORB_FL_R2K));
}
/* ... and its call: the frame korb_super builds on the window it is handed (header w[0..3], args from w[4]) */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_super_sd(CTX *c, korb_value *const w, const struct korb_supcache *sc, const korb_value *const args, uint32_t argc, korb_value self)
{
    for (uint32_t j = 0; j < argc; j++) w[4 + j] = args[j];
    w[0] = (korb_value)((uintptr_t)sc->m | KORB_FID_METHOD);
    w[1] = sc->flink;
    w[2] = 0;
    w[3] = self;
    NODE *const e = sc->e;
    const RESULT r = (*e->head.dispatcher)(c, e, w + 4 + argc);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return korb_call_ret_cold_e(c, r, w + 4 + argc, argc);
}

/* node_send_blk's hit (korb_blk_ic_find put m->blk_entry in the cache): the block trio into the callee's top 3 cells,
 * its identity, then its entry — what korb_invoke_blk does, with the frame setup in the entry's SD.  An instance_eval'd
 * definee or a frame past the limit takes korb_send_blk_ic. */
/* EXPERIMENT BLKSITE: the cold tail reads mid / block / def_env / self back from the site's node (ic is its field), so
 * the hit keeps no operand live across the call (3 spills + 3 reloads) */
RESULT korb_blk_entry_ret_cold_send(CTX *c, RESULT r, korb_value *slots, const struct korb_inlcache *ic);   /* korb_send.c */
RESULT korb_blk_entry_ret_cold_call(CTX *c, RESULT r, korb_value *slots, const struct korb_inlcache *ic);
static inline __attribute__((always_inline, no_stack_protector)) bool
korb_invoke_blk_entry_ok(const CTX *c, const korb_value *slots, const struct korb_inlcache *ic, uint32_t argc)
{
    /* LIKELY on each test, as korb_super_sd_ok: the callers' one LIKELY left the hit out of line */
    return LIKELY(c->def_definee == KORB_NIL) && LIKELY(c->cvar_cref == KORB_NIL) &&
           LIKELY(slots - argc + ic->m->locals_cnt + KORB_FRAME_SLACK <= c->slots_limit);
}
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_blk_entry_ic(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argc,
                         const NODE *block, korb_value *def_env, const korb_value *captured_self, const bool recv_site)
{
    korb_value *const top = slots - argc + ic->m->locals_cnt;
    if (UNLIKELY(top + KORB_FRAME_SLACK > c->slots_high_water)) c->slots_high_water = top + KORB_FRAME_SLACK;
    top[-3] = (korb_value)((uintptr_t)block | 1u);
    top[-2] = (korb_value)(uintptr_t)def_env;
    top[-1] = *captured_self;
    korb_id_set(slots - argc, (korb_value)((uintptr_t)ic->m | KORB_FID_METHOD));
    const RESULT r = (*ic->body->head.dispatcher)(c, ic->body, slots);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return recv_site ? korb_blk_entry_ret_cold_send(c, r, slots, ic) : korb_blk_entry_ret_cold_call(c, r, slots, ic);
}

/* ---- EXPERIMENT KORB_TYHINT: per-site operand kinds, observed in the interpreter, baked into the SD ---- */
typedef uint32_t korb_tyhint_t;
enum korb_ty_kind { KORB_TY_NONE = 0, KORB_TY_FIX = 1, KORB_TY_FLO, KORB_TY_IMM, KORB_TY_STR, KORB_TY_ARY, KORB_TY_HASH, KORB_TY_OBJ, KORB_TY_OTHER };
#define KORB_TY2(a, b) (((a) << 4) | (b))
#define KORB_TY_IMM_P(v) (!AROH_IS_GC_OBJECT(v) && !FIXNUM_P(v) && !FLONUM_P(v))
static inline unsigned
korb_ty_kind(const korb_value v)
{
    if (FIXNUM_P(v)) return KORB_TY_FIX;
    if (FLONUM_P(v)) return KORB_TY_FLO;
    if (!AROH_IS_GC_OBJECT(v)) return KORB_TY_IMM;
    const uint16_t f = ((const AroObjectHeader *)(uintptr_t)v)->flags & (KORB_OBJ_TYPE_MASK | KORB_FL_HAS_KLASS);
    if (f == KORB_OBJ_STRING) return KORB_TY_STR;
    if (f == KORB_OBJ_ARRAY) return KORB_TY_ARY;
    if (f == KORB_OBJ_HASH) return KORB_TY_HASH;
    if (f == KORB_OBJ_FLOAT) return KORB_TY_FLO;   /* a heap Float is Float too (uniform by type, not boxing) */
    if (f == KORB_OBJ_OBJECT) return KORB_TY_OBJ;
    return KORB_TY_OTHER;
}
/* D: the hint SPECIALIZE bakes and H merges (korb_prof.c puts it on); 0 = the generic body */
static inline korb_tyhint_t korb_tyhint_of(const struct Node *n) { return n->head.flags.pg_hint; }
/* what a K0 collecting run saw: KORB_TY2(lhs kind, rhs kind), each 0 unless exactly one kind was seen */
static inline korb_tyhint_t
korb_ty_seen(const struct Node *n)
{
    if (!n->head.flags.ty_observed) return 0;
    const uint32_t l = n->head.flags.ty_l, r = n->head.flags.ty_r;
    if (__builtin_popcount(l) != 1) return 0;   /* one lhs kind; the rhs kind only when it is one too (else 0) */
    return KORB_TY2(__builtin_ctz(l) + 1, __builtin_popcount(r) == 1 ? __builtin_ctz(r) + 1 : 0);
}
/* EXPERIMENT PGSITE: a send / call site's hint = the one category its cache showed in the producing run (korb_site_observe,
 * the first call's miss ignored).  Only the categories an SD specialises on are kept: every other site bakes the plain SD. */
typedef uint32_t korb_sitehint_t;
extern const struct NodeKind kind_node_send;   /* node_alloc.c */
extern const struct NodeKind kind_node_call;   /* node_alloc.c */
extern const struct NodeKind kind_node_send_blk;   /* node_alloc.c */
extern const struct NodeKind kind_node_new_entry;   /* node_alloc.c (EXPERIMENT NEWFAST) */
enum { KORB_SH_NONE = 0, KORB_SH_ATTR_R = 1, KORB_SH_ENTRY = 2, KORB_SH_CFUNC = 3, KORB_SH_MISS = 4, KORB_SH_ATTR_W = 5 };   /* ATTR_W: -DKORB_W79_ATTRW only */   /* MISS: never an entry hit; the shared function is laid in line */
static inline korb_sitehint_t korb_sitehint_of(const struct Node *n) { return n->head.flags.pg_hint; }   /* D, as korb_tyhint_of */
/* EXPERIMENT PGARM: an if / and / or's hot arm, from the counts of its @count_profile children in P (D; korb_prof_arm).
 * 0 = unknown (the interp, an SD without P, a tie): the body keeps its order.  Only the layout changes, never the result. */
typedef uint32_t korb_armhint_t;
enum { KORB_ARM_NONE = 0, KORB_ARM_TRUE = 1, KORB_ARM_FALSE = 2 };
static inline korb_armhint_t korb_armhint_of(const struct Node *n) { return n->head.flags.pg_hint; }   /* D, as korb_tyhint_of */
/* the condition `x` of an if / and / or body: the plain value here; the generator (koruby_gen.rb build_eval_body) writes the
 * body again as EVAL_<node>_A1 / _A2 with this redefined to __builtin_expect(x, 1 / 0), and an SD with the hint calls that one.
 * (A ternary on __builtin_constant_p(arm) around the expect loses it: gcc drops a predict hint that is not directly the
 * condition before the inliner has folded the ternary, so f(arm = 1) and f(arm = 2) came out the same.) */
#define KORB_ARM(arm, x) (!!(x))
static inline const char *korb_arm_sfx(const korb_armhint_t h) { return h == KORB_ARM_TRUE ? "_A1" : h == KORB_ARM_FALSE ? "_A2" : ""; }
/* the SD of this site takes a constant copy of its cache (koruby_gen.rb COMPILED_TYPES): the plain node_send's C-method hint */
static inline bool korb_ic_bake_p(const struct Node *const n, const struct korb_inlcache *const ic)
{
    return ic->cfn != NULL && korb_sitehint_of(n) == KORB_SH_CFUNC && (n->head.flags.sd_inl == KORB_SDI_NONE || n->head.flags.sd_inl >= KORB_SDI_N);
}
void korb_ty_observe(CTX *c, struct Node *n, unsigned lk, unsigned rk);   /* node.c */
/* EXPERIMENT PGSITE: what a send / call site's cache did with this receiver (the producing run, interpreter only) */
void korb_site_observe(CTX *c, struct Node *n, const struct korb_inlcache *ic, korb_value recv);   /* node.c */
#ifdef ASTRO_SD_POOL
#define KORB_SITE_OBSERVE(c, n, ic, recv) ((void)0)
#else
#define KORB_SITE_OBSERVE(c, n, ic, recv) do { if (UNLIKELY((c)->vm->site_observe)) korb_site_observe((c), (n), (ic), (recv)); } while (0)
#endif
#ifdef ASTRO_SD_POOL
#define KORB_TY_OBSERVE(c, n, l, r) ((void)0)
#else
#define KORB_TY_OBSERVE(c, n, l, r) do { if (UNLIKELY((c)->vm->ty_observe)) korb_ty_observe((c), (n), korb_ty_kind(l), korb_ty_kind(r)); } while (0)
#endif
/* ---- @kind_profile (docs/profile_spec.md §3.2 / §4).  KORB_INTERP_KIND=1: the interp reads its slot and sees only misses ---- */
#ifndef KORB_INTERP_KIND
#define KORB_INTERP_KIND 1
#endif
#define KORB_KIND2(a, b) KORB_TY2(korb_ty_kind(a), korb_ty_kind(b))
/* == on an immediate lhs is identity whatever the rhs: one value for the site */
static inline unsigned korb_kind_eq(const korb_value l, const korb_value r) { const unsigned k = korb_ty_kind(l); return k == KORB_TY_IMM ? KORB_TY2(k, 0) : KORB_TY2(k, korb_ty_kind(r)); }
/* a Hash's [] takes any key */
static inline unsigned korb_kind_aref(const korb_value r, const korb_value i) { const unsigned k = korb_ty_kind(r); return k == KORB_TY_HASH ? KORB_TY2(k, 0) : KORB_TY2(k, korb_ty_kind(i)); }
static inline void
korb_kind_see(struct Node *const n, const unsigned v)
{
    struct NodeFlags *const f = &n->head.flags;
    if (LIKELY(f->ty_hint == v || f->ty_poly)) return;
    if (f->ty_hint == 0) f->ty_hint = (uint8_t)v;
    else { f->ty_hint = 0; f->ty_poly = true; }
}
#define ASTRO_KIND(name) (name)
#if KORB_INTERP_KIND && !defined(ASTRO_SD_POOL)
#define KORB_DISPATCH_KIND(n) ((korb_tyhint_t)(n)->head.flags.ty_hint)
#define ASTRO_KIND_SEE(name, v) korb_kind_see(n, (v))
#define KORB_KIND_EVERY(c, n, l, r) ((void)0)
#else
#define KORB_DISPATCH_KIND(n) ((korb_tyhint_t)0)
#define ASTRO_KIND_SEE(name, v) ((void)0)
/* an interp that does not read its slot never misses on the default path: a collecting run sees every visit */
#define KORB_KIND_EVERY(c, n, l, r) KORB_TY_OBSERVE(c, n, l, r)
#endif
RESULT korb_eq_generic(CTX *c, korb_value *slots, korb_value l, korb_value rhs, uint64_t flink, struct korb_inlcache *ic);   /* node.def, binary only */
RESULT korb_neq_generic(CTX *c, korb_value *slots, korb_value l, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi23) */
RESULT korb_aset_generic(CTX *c, korb_value *slots, uint64_t flink, korb_ref recv, korb_ref idx, korb_value val, struct korb_inlcache *ic);   /* sdi27 */
RESULT korb_caseeq_generic(CTX *c, korb_value *slots, korb_ref wv, korb_value subj, struct korb_inlcache *ic, korb_flink flink);   /* sdi27 */
RESULT korb_plus_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_minus_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_mul_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_div_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only */
RESULT korb_mod_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only */
RESULT korb_neg_generic(CTX *c, korb_value *slots, korb_value v, uint64_t flink, struct korb_inlcache *ic);   /* node.def, binary only */
RESULT korb_for_prepare(CTX *c, korb_value *slots, int32_t orig_off, int32_t iter_off, uint32_t one, NODE *blk, int32_t self_off, int32_t base_off, uint32_t line, bool *done);   /* node.def, binary only */
RESULT korb_errinfo_bt_read(CTX *c, korb_value *slots);   /* node.def, binary only */
RESULT korb_gvar_set_check(CTX *c, korb_value *slots, const char *gn, const char *shown, korb_value val);   /* node.def, binary only */
RESULT korb_regexp_lit_fill(CTX *c, NODE *n, korb_value *slots, const char *bytes, uint32_t len, uint32_t flags, struct korb_fscache *rc);   /* node.def, binary only */
RESULT korb_match_req_fail(CTX *c, korb_value *slots, uint32_t line);   /* node.def, binary only */
bool korb_defined_fcall_p(CTX *c, korb_value *slots, int32_t self_off, uint32_t id);   /* node.def, binary only */
RESULT korb_class_enclosing(CTX *c, NODE *n, korb_value *slots, uint32_t name_sym, int32_t self_off, uint32_t path_owner, uint32_t dyn_base, korb_ref path_base, bool singleton_super);   /* node.def, binary only */
RESULT korb_bitop_generic(CTX *c, korb_value *slots, korb_value rhs, uint32_t mid, uint64_t flink);   /* node.def, binary only */
RESULT korb_return_no_home(CTX *c, korb_value *slots, int32_t prev_off, uint32_t depth, uint32_t line, korb_value v);   /* node.def, binary only */
korb_value korb_cvar_block_self(CTX *c, korb_value *slots, NODE *n, int32_t self_off, int32_t dc_off, uint32_t line, uint32_t cref_name, korb_value *ecell);   /* node.def, binary only */
RESULT korb_str_freeze_send(CTX *c, korb_value *slots, const char *bytes, uint32_t len, uint32_t line, uint32_t uminus);   /* node.def, binary only */
RESULT korb_call_site_miss(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt);   /* korb_send.c: node_call's miss */
RESULT korb_const_set_on_not_module(CTX *c, NODE *n, korb_value *slots, korb_value o);   /* node.def, binary only */
RESULT korb_lt_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_gt_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_le_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_ge_generic(CTX *c, korb_value *below, korb_ref lhs, korb_value rhs, uint64_t flink);   /* node.def, binary only (sdi26) */
RESULT korb_aref_generic(CTX *c, korb_value *slots, korb_value r, korb_value idx, uint64_t flink, struct korb_inlcache *ic);
RESULT korb_aref_hash(CTX *c, korb_value *slots, korb_value r, korb_value idx, uint64_t flink, struct korb_inlcache *ic);   /* node.def: a Hash-hinted site */
RESULT korb_proc_call_site(CTX *c, korb_value *slots, uint32_t mid, uint64_t flink, int32_t self_off, uint32_t argv_cnt, struct korb_inlcache *ic);   /* node.def */
void korb_bref_enter(CTX *c, const korb_value *base, bool ll);   /* node.def: a $~ method's entry / exit */
void korb_bref_leave(CTX *c);
RESULT korb_aref_str_generic(CTX *c, korb_value *slots, korb_ref recv, const char *bytes, uint32_t len, uint32_t chilled, uint64_t flink, struct korb_inlcache *ic);   /* EXPERIMENT AREFSTR */
RESULT korb_shl_generic(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs, struct korb_inlcache *ic, uint64_t flink);   /* sdi29 */
korb_value korb_str_frozen_fill(CTX *c, korb_value *slots, const char *bytes, uint32_t len, struct korb_fscache *fc);   /* sdi29 */
RESULT korb_not_generic(CTX *c, korb_value *slots, korb_value v, uint64_t flink);   /* sdi29 */

/* Builtin receiver → class object (2 loads); mirrors korb_runtime.c's korb_builtin_class_obj. */
static inline korb_value
korb_bi_class(const struct korb_vm *vm, enum korb_class e)
{
    const uint32_t idx = vm->class_obj_idx[e];
    return (idx == UINT32_MAX) ? KORB_NIL : vm->const_vals[idx];
}

/* a value's klass word (an immediate's from the table): its singleton when it has one; nil for a class (its word is
 * 0) or a word not written yet.  Immediates after the heap objects. */
static inline __attribute__((always_inline)) korb_value
korb_value_klass(struct korb_vm *vm, const korb_value recv)
{
    if (UNLIKELY(!AROH_IS_GC_OBJECT(recv))) {
        if (FIXNUM_P(recv)) return korb_bi_class(vm, KORB_C_INTEGER);
        if (FLONUM_P(recv)) return korb_bi_class(vm, KORB_C_FLOAT);
        if (SYMBOL_P(recv)) return korb_bi_class(vm, KORB_C_SYMBOL);
        if (recv == KORB_NIL) return korb_bi_class(vm, KORB_C_NIL);
        if (recv == KORB_TRUE) return korb_bi_class(vm, KORB_C_TRUE);
        if (recv == KORB_FALSE) return korb_bi_class(vm, KORB_C_FALSE);
        return KORB_NIL;
    }
    return korb_hdr_klass(recv);   /* any heap value's own class word (0 = nil: not known yet) */
}


/* Fill an inline cache.  The `simple` fast path is installed only when the
 * callee has a node_simple_entry AND this site's argc matches its arity — the
 * ic is per site, so argc is fixed for it.  That moves the arity check off the
 * hot path entirely: a mismatched site simply never caches, and falls through
 * to the general path which raises ArgumentError. */
/* the receiver is of the cache's class: its class first (a heap value's klass word, an immediate's from korb_sdi_klass's
 * table by its low bits: one load, not korb_value_klass's cascade, which cost korb_send_alt a register), then the one
 * compare every receiver takes */
static inline bool
korb_recv_ic_hit(const struct korb_vm *vm, const korb_value recv, const struct korb_inlcache *const ic)
{
    const korb_value k = LIKELY(AROH_IS_GC_OBJECT(recv)) ? korb_hdr_klass(recv) : vm->sdi_cls[recv & 63u];
    return k == ic->klass;
}
/* class / instance_of? answer with the cache's klass itself: a singleton's is not the receiver's class */
static inline bool
korb_sdi_singleton_off(const korb_value klass, const unsigned k)
{
    return (k == KORB_SDI_CLASS || k == KORB_SDI_INSTANCE_OF_P) && KORB_CLASS_P(klass) && VAL2CLASS(klass)->is_singleton;
}
void korb_ic_register(struct korb_vm *vm, struct korb_inlcache *ic, uint32_t mid);   /* korb_runtime.c */
/* a node's cache as allocated (koruby_gen.rb): empty, no key matches it */
static inline void korb_ic_init(struct korb_inlcache *ic, size_t n)
{
    memset(ic, 0, n);
    ic->klass = KORB_IC_NONE; ic->ekey = KORB_IC_NONE; ic->ckey = KORB_IC_NONE;
}
static inline void korb_ref_zero(void *p, size_t n) { memset(p, 0, n); }
/* a node's @ref field as allocated: an inline cache empty (no key matches it), anything else zero */
#define KORB_REF_INIT(p) _Generic((p), struct korb_inlcache *: korb_ic_init, default: korb_ref_zero)((p), sizeof *(p))
/* a call's throwaway cache on the C stack: filled like any other, never in a registry */
static inline struct korb_inlcache *korb_ic_scratch_init(struct korb_inlcache *ic)
{
    korb_ic_init(ic, sizeof *ic);
    ic->reg_next = KORB_IC_NOREG;
    return ic;
}
/* ... standing in for a site's own cache: how the receiver was written goes with it */
static inline struct korb_inlcache *korb_ic_scratch_site(struct korb_inlcache *const restrict ic, const struct korb_inlcache *const restrict site)
{
    korb_ic_scratch_init(ic);
    ic->nonself = site->nonself;
    return ic;
}
/* mid: the name the cache resolves, whose change flushes it (korb_ic_flush_mid).  valid 0 (a refined site, a traced
 * C method): fill the fields for the caller but leave the cache empty */
/* the kind a site of `argc` arguments marks: one entry stands for two kinds at adjacent arities ("[]" 1 / 2, "[]=" 2 / 3,
 * "join" 0 / 1); m->sdi_k is the first.  With one kind per entry the second overwrote it and the first's sites never hit. */
static inline uint8_t
korb_sdi_kind_at(const struct korb_method *const m, const uint32_t argc)
{
    switch (m->sdi_k) {
      case KORB_SDI_AREF1: return argc == 2 ? KORB_SDI_AREF2 : KORB_SDI_AREF1;
      case KORB_SDI_ASET2: return argc == 3 ? KORB_SDI_ASET3 : KORB_SDI_ASET2;
      case KORB_SDI_JOIN0: return argc == 1 ? KORB_SDI_JOIN1 : KORB_SDI_JOIN0;
      default: return m->sdi_k;
    }
}
static inline void
korb_ic_fill_raw(struct korb_vm *vm, struct korb_inlcache *ic, uint64_t valid, korb_value klass, struct korb_method *m,
                 korb_value def_class, uint8_t kind, uint32_t argc, uint32_t mid)
{
    if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) && m != NULL && KORB_TRACE_C_KIND_P(m)) valid = 0;   /* a C method traced: never hit */
    ic->klass = LIKELY(valid != 0) ? klass : KORB_IC_NONE; ic->m = m; ic->def_class = def_class; ic->kind = kind;
    ic->fid = (korb_value)((uintptr_t)m | KORB_FID_METHOD);
    ic->body = NULL; ic->ekey = KORB_IC_NONE; ic->ckey = KORB_IC_NONE;
    if (UNLIKELY(valid == 0)) { ic->cfunc_ok = 0; ic->smid = 0; return; }
    if (UNLIKELY(ic->reg_next == NULL)) korb_ic_register(vm, ic, mid);
    ic->cfunc_ok = 0;   /* EXPERIMENT acct46: what korb_send_alt may call itself once the receiver's class is the cache's */
    const uint8_t sk = m != NULL ? korb_sdi_kind_at(m, argc) : 0;
    ic->smid = (kind == KORB_IC_INSTANCE && sk && !korb_sdi_singleton_off(klass, sk))
                   ? (KORB_SDI_MARK | sk) : 0;   /* the AOT inline send's one-word hit test (KORB_SDI_HIT) */
    if (m != NULL && m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
        if (kind == KORB_IC_INSTANCE) {
            ic->cfunc_ok = 1;
            /* a site with P's function keys only on that function: its SD calls it without reading m's */
            /* nor on a name some refinement defines (its sites take the common path, using or not): ckey alone says the function runs */
            if ((ic->cfn == NULL || korb_method_cfn(m) == ic->cfn) && (mid >= vm->mid_refined_cap || !vm->mid_refined[mid])) ic->ckey = klass;
        }
    }
    if (m == NULL || kind != KORB_IC_INSTANCE) return;
    if (UNLIKELY(vm->refinements_active) && m->refine_set != KORB_NIL) return;   /* the entry cannot install its refinements */
    if (m->simple_entry != NULL && argc == (uint32_t)m->params_cnt) {   /* ISEQ simple entry or attr_reader (its ivar node) */
        ic->body = m->simple_entry; ic->ekey = klass;
    } else if (m->opt_entries != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt) {   /* none for a refined method (korb_class_def_method) */
        NODE *const e = m->opt_entries[argc - m->req_cnt];   /* optionals left out: korb_opt_entries_build */
        ic->body = e; ic->ekey = klass;
    } else if (m->kwd_entry != NULL && argc == (uint32_t)m->params_cnt) {   /* `o.m(a)` of `def m(a, k: 1)`: the defaults' entry */
        ic->body = m->kwd_entry; ic->ekey = klass;
    } else if (m->rest_slot >= 0 && argc >= m->req_cnt && argc - m->req_cnt < KORB_REST_ENTRIES && m->kind == KORB_METHOD_ISEQ) {
        NODE *const e = korb_rest_entry_of(vm, m, argc);   /* `def m(*a)` / `def m(...)`: the rest Array in one go */
        if (e != NULL) { ic->body = e; ic->ekey = klass; }
    } else if (m->kind == KORB_METHOD_DM && m->simple_entry != NULL && argc == m->simple_entry->u.node_dm_entry.params_cnt &&
               !(vm->trace_mask & (KORB_TRE_CALL | KORB_TRE_RETURN))) {   /* define_method's (params_cnt -1); :call fires in korb_dispatch_method */
        ic->body = m->simple_entry; ic->ekey = klass;
    }
    /* a Ruby method with an entry: an immediate receiver (Integer#minutes) reaches it in korb_send_alt (a heap one hits the
     * site's own klass-word test) */
    if (ic->ekey != KORB_IC_NONE) { ic->cfunc_ok = 1; ic->ckey = KORB_IC_NONE; }
}

static inline void
korb_ic_fill(struct korb_vm *vm, struct korb_inlcache *ic, uint64_t serial, korb_value klass, struct korb_method *m,
             korb_value def_class, uint8_t kind, uint32_t argc, uint32_t mid)
{
    korb_ic_fill_raw(vm, ic, serial, klass, m, def_class, kind, argc, mid);
    korb_dc_body_set(vm, ic);   /* the same callee again (a flush) keeps the site's direct calls */
}

/* A splat site's argc varies call to call: an entry the cache took for another argc (the simple entry needs all the
 * params, an opt entry its own count) would read the arguments shifted.  Such a call goes through a throwaway cache. */
static inline bool korb_ic_entry_fits(const struct korb_inlcache *const ic, const uint32_t argc) {
    if (ic->ekey == KORB_IC_NONE || ic->m == NULL) return true;
    const struct korb_method *const m = ic->m;
    if (ic->body == m->simple_entry) return argc == (uint32_t)m->params_cnt;
    if (m->opt_entries != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt) return ic->body == m->opt_entries[argc - m->req_cnt];
    if (m->rest_entries != NULL && argc >= m->req_cnt && argc - m->req_cnt < KORB_REST_ENTRIES) return ic->body == m->rest_entries[argc - m->req_cnt];
    return false;
}

/* korb_ic_entry_fits for the argv a splat spread below `top`: a marked Hash last (a splatted ruby2_keywords Hash) is
 * keywords for the callee's bind, which an entry does not do (a rest entry dropped the mark a ruby2_keywords callee
 * keeps).  A cache without an entry is the method's only, and serves both. */
static inline bool korb_ic_splat_fits(const struct korb_inlcache *const ic, const korb_value *const top, const uint32_t argc) {
    if (ic->ekey == KORB_IC_NONE) return true;
    return korb_ic_entry_fits(ic, argc) && !(argc != 0 && UNLIKELY(korb_kwargs_hash_p(top[-1])));
}

/* woven SDs (op/): a call to a miss / error / rare-exit helper is cold, so gcc moves its block to .text.unlikely and the
 * loader to the cold chunk, packing the hit paths (§20.38); the binary's callers keep their layout.  Misses railsbench takes
 * often (call site, ivar get / set, sdi alt) stay hot: in the cold chunk they cost +1.5% cycles per instruction (§20.39) */
#if defined(ASTRO_SD_PATCH)
#define KORB_SD_COLD_ATTR __attribute__((cold))
#define KORB_SD_COLD(f) extern __typeof__(f) f __attribute__((cold))
KORB_SD_COLD(korb_call_ret_cold); KORB_SD_COLD(korb_call_ret_cold_e); KORB_SD_COLD(korb_blk_entry_ret_cold_send); KORB_SD_COLD(korb_blk_entry_ret_cold_call); KORB_SD_COLD(korb_block_yield_tail_e);
KORB_SD_COLD(korb_dm_entry_slow); KORB_SD_COLD(korb_dm_entry_exit);
KORB_SD_COLD(korb_entry_overflow); KORB_SD_COLD(korb_entry_overflow_at); KORB_SD_COLD(korb_entry_interrupts); KORB_SD_COLD(korb_invoke_simple_polled); KORB_SD_COLD(korb_interrupts); KORB_SD_COLD(korb_ivar_arith_slow);
KORB_SD_COLD(korb_const_path_miss); KORB_SD_COLD(korb_str_frozen_fill); KORB_SD_COLD(korb_regexp_lit_fill);
KORB_SD_COLD(korb_raise); KORB_SD_COLD(korb_raise_line_fill); KORB_SD_COLD(korb_raise_break_lje_pub);
KORB_SD_COLD(korb_raise_return_lje_pub); KORB_SD_COLD(korb_capture_backtrace); KORB_SD_COLD(korb_bt_unwind);
KORB_SD_COLD(korb_cstack_guard_rearm); KORB_SD_COLD(korb_caseeq_memo_miss); KORB_SD_COLD(korb_cvar_get_c);
KORB_SD_COLD(korb_massign_coerce);
#ifdef ARO_GC_HAS_WB   /* only the backends with a write barrier have it (GC=mark has none) */
KORB_SD_COLD(aro_gc_remember);
#endif
#else
#define KORB_SD_COLD_ATTR
#endif

#endif /* KORUBY_NODE_H */
