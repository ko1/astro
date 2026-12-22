# ASTroGen Usage Guide

ASTroGen is a code generator that takes AST node definitions (`node.def`) and produces C code for an interpreter with built-in support for dispatch, hashing, dumping, allocation, and partial evaluation (specialization).

## Quick Start: Minimal Calculator

See `sample/calc/` for a complete minimal example (6 nodes, ~150 lines of user code).

Build and run:

```sh
cd sample/calc
make
./calc
```

## Architecture Overview

ASTroGen generates infrastructure code from your node definitions. You provide the node semantics; ASTroGen handles everything else.

**You write:**

| File | Purpose |
|------|---------|
| `node.def` | Node type definitions (evaluator logic) |
| `context.h` | `VALUE` type, `CTX` struct, global options |
| `node.h` | Type declarations, `EVAL`/`DUMP`/`OPTIMIZE` function signatures |
| `node.c` | Runtime support (hash functions, node allocation, code repository, `INIT`/`EVAL`/`DUMP`/`OPTIMIZE` implementations) |
| `main.c` | Parser, entry point, AST construction |

**ASTroGen generates:**

| File | Contents |
|------|----------|
| `node_head.h` | Function pointer typedefs, `NodeKind` struct, node struct definitions, `Node` union, allocator declarations |
| `node_eval.c` | `EVAL_xxx()` — unwraps node fields and calls your evaluator |
| `node_dispatch.c` | `DISPATCH_xxx()` — dispatcher wrappers (the specialization target) |
| `node_alloc.c` | `ALLOC_xxx()` — node allocators + `NodeKind` tables |
| `node_hash.c` | `HASH_xxx()` — Merkle tree hash for each node type |
| `node_dump.c` | `DUMP_xxx()` — AST pretty-printer |
| `node_specialize.c` | `SPECIALIZE_xxx()` — generates specialized C code |
| `node_replace.c` | `REPLACER_xxx()` — replaces a child node with another node |
| `node_emit_ast.c` | `EMIT_AST_xxx()` — writes a textual `ALLOC_xxx(…)` call (for `--generate-executable`) |

## Writing `node.def`

Each node is defined with `NODE_DEF` followed by a function signature and body:

```c
NODE_DEF
node_num(CTX *c, NODE *n, int32_t num)
{
    return num;
}

NODE_DEF
node_add(CTX *c, NODE *n, NODE *lv, NODE *rv)
{
    return EVAL_ARG(c, lv) + EVAL_ARG(c, rv);
}
```

### Signature rules

- First two parameters are always `CTX *c, NODE *n` (context and self node).
- Remaining parameters are **operands** stored in the node struct.
- `NODE *` operands are child nodes. ASTroGen passes their dispatcher alongside them for direct dispatch.
- Use `EVAL_ARG(c, child)` to evaluate child nodes (calls the child's dispatcher directly).

### Supported operand types (base ASTroGen)

| Type | Hash | Dump | Description |
|------|------|------|-------------|
| `int32_t` | MurmurHash | `%d` | Signed 32-bit integer |
| `uint32_t` | MurmurHash | `%u` | Unsigned 32-bit integer |
| `uint64_t` | MurmurHash | `%llu` | Unsigned 64-bit integer |
| `double` | bit pattern | `%.17g` | Floating-point literal |
| `VALUE` (the language's value type) | as 64-bit scalar | hex | Baked immediate value |
| `void *` | contributes 0 | `<name>` | Per-process pointer (not part of the shape) |
| `NODE *` | Recursive node hash | Recursive dump | Child AST node |
| `const char *` | FNV hash | escaped string | String literal |

The per-type code is in `Operand#hash_call` / `build_dumper` / `build_emit_ast` in `lib/astrogen.rb`.

Additional operand types can be added by subclassing (see [Extending ASTroGen](#extending-astrogen)).

### Node options

Add options after `NODE_DEF`:

```c
NODE_DEF @noinline
node_def(CTX *c, NODE *n, const char *name, NODE *body, uint32_t params_cnt)
{
    // This node will not be inlined during specialization.
}
```

- `@noinline` — prevents specialization from inlining this node's dispatched calls.

Operand-level annotation:

- `<type> <name>@ref` — store the operand by reference rather than embedding its value in the node struct. Use this for mutable side data such as inline method caches that should be shared across specialized copies. `@ref` operands are skipped by the hash function.

- `VALUE <name>@eval` — strict-arg form: the operand is stored as a child `NODE *` in the struct, but the EVAL body receives its **pre-evaluated VALUE**. DISPATCH (and SPECIALIZE-generated SD) calls the child's dispatcher, snapshots the result, and passes the value to EVAL. Use this when the body always evaluates the child and would otherwise spell out `sp[i] = UNWRAP(EVAL_ARG(c, child))` boilerplate.

  Example:
  ```c
  // Lazy (default): body uses EVAL_ARG explicitly.
  NODE_DEF
  node_add(CTX *c, NODE *n, VALUE *fp, VALUE *sp, NODE *lhs, NODE *rhs) {
      sp[0] = UNWRAP(EVAL_ARG(c, lhs));
      sp[1] = UNWRAP(EVAL_ARG(c, rhs));
      return RESULT_OK(INT2VAL(VAL2INT(sp[0]) + VAL2INT(sp[1])));
  }

  // Strict (@eval): DISPATCH pre-evaluates, body receives VALUEs.
  NODE_DEF
  node_add(CTX *c, NODE *n, VALUE *fp, VALUE *sp, VALUE lv@eval, VALUE rv@eval) {
      // sp[0]=lv, sp[1]=rv already snapshotted by DISPATCH.
      // Body scratch starts at sp[N] where N = # of @eval operands.
      return RESULT_OK(INT2VAL(VAL2INT(lv) + VAL2INT(rv)));
  }
  ```

  **Storage strategy** for the snapshot is per-language: override
  `Node#child_storage_decl(slot)` / `Node#child_storage_expr(slot)` in your
  lang_gen.rb (default: spill to `sp[slot]`, suitable for precise GC; a
  conservative-GC sample may return a C-local instead).

  The three `@eval` family annotations share one contract: the generator
  evaluates the children **before** the body, through each child's
  dispatcher (`child_dispatch_args(slot, field)` gives the call's
  arguments), and a non-NORMAL result leaves through the language's `UNWRAP`
  macro (`({ RESULT r = …; if (r.state != NORMAL) return r; r.value; })`; a
  language whose dispatchers return a plain value defines `UNWRAP(x)` as
  `(x)`).

  | annotation | storage in the node | the body gets | who decides where values live |
  |---|---|---|---|
  | `T x@eval` | `NODE *x` | `x`'s value | `child_storage_decl` / `child_storage_expr` / `slot_area_prologue` (default: C locals) |
  | `NODE **xs@eval_all` | `NODE **xs` + `uint32_t xs_cnt` | what `eval_all_param` says | the language's `eval_all_*` hooks (required) |
  | `T x@eval_seq` | `NODE *head` + `NODE *tail` | the last statement's value | nothing to decide |

- `T x@eval_seq` — the node is one link of a statement chain. ASTroGen adds
  two fields `head` (a statement) and `tail` (the next link, or the last
  statement), so the allocator is `ALLOC_<node>(head, tail)`. The body must
  only pass the value on — `return x;`, or `return <seq_return_expr(x)>;` —
  because the interpreter does not run it per link: the DISPATCH runs `head`,
  then loops down the chain while the tail's dispatcher is this same DISPATCH
  (so a profiling / tracing / SD dispatcher swapped onto a link still runs),
  and jumps to the last statement's dispatcher. The SD lays the chain out flat
  while the node budget lasts (`ASTRO_SPEC_INDIRECT`, `astro_spec_budget` from
  `astro_code_store.c`) and calls EVAL once with the last value. Hooks (all
  optional): `seq_check(call)` — the statement that runs a non-last statement
  for its exit check (default `(void)UNWRAP(call)`; koruby: `CHECK(call)`);
  `seq_return_expr(name)` (default `name`; RESULT languages
  `RESULT_OK(name)`); `seq_dispatch_attrs` (extra attributes on the DISPATCH,
  koruby: gcc's `optimize("no-tree-sra")`). The SD marks inline SDs
  `ASTRO_SD_INLINE_ATTR`; a sample without `astro_hole.h` defines it (empty is
  fine). Example (sample/naruby):

  ```c
  NODE_DEF
  node_seq(CTX * restrict c, NODE * restrict n, VALUE * restrict fp, VALUE last_value@eval_seq)
  {
      return RESULT_OK(last_value);
  }
  ```

- `NODE **xs@eval_all` — a variadic run of children (one node for any
  arity: argument lists, array literals). ASTroGen owns the parsing, the
  storage (`NODE **xs` + `uint32_t xs_cnt`, two allocator parameters), the
  hash (each child, then the count), DUMP, and the shape of the code: DISPATCH
  sets `_cnt` and `_av`, runs the prologue hook, then
  `for (_i < _cnt) <slot> = UNWRAP(child _i)`; the SD unrolls the same loop
  with the count baked. **Where the values go and what the body receives
  belong to the language**, through hooks on its `Node` subclass; using
  `@eval_all` without them is a generation-time error. Only one `@eval_all`
  per node, no other `@eval`, no `$tmp` slots. In the hooks `_i` is the child
  index and `_cnt` the count:

  | hook | returns | koruby |
  |---|---|---|
  | `eval_all_param(op)` | the body's parameter | `uint32_t argv_cnt` |
  | `eval_all_body_arg(op)` | DISPATCH's argument for it | `_cnt` |
  | `eval_all_dispatch_prologue(op)` | C run before the children (`""` for none) | `slots += _cnt;` (+ frame header) |
  | `eval_all_slot` | lvalue for child `_i` | `slots[(intptr_t)_i - (intptr_t)_cnt]` |
  | `eval_all_sd_slot` | `[printf format, C arg]` for that lvalue in the SD | `["slots[%d]", "(int)_i - (int)_cnt"]` |
  | `eval_all_sd_prologue_emitter(op)` | C (inside SPECIALIZE_) printing the SD's prologue | `fprintf(fp, "    slots += %u;\n", _cnt);` |
  | `eval_all_sd_body_arg(op)` | C printing the SD's argument for it | `fprintf(fp, "        %u", _cnt);` |
  | `eval_all_sd_eval_name_expr` (optional) | C expression naming the EVAL the SD calls | `korb_sdi_eval_name(n, "EVAL_x")` |

  `--build` embedding (`EMIT_AST`) of `@eval_all` is the language's too
  (override `Operand#build_emit_ast`; the base raises UnsupportedOperand).

## Writing `context.h`

Define the value type, execution context, and global options:

```c
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef int64_t VALUE;

typedef struct {
    int dummy;  // minimal context
} CTX;

struct my_option {
    bool record_all;
    bool no_compiled_code;
    // ...
};

extern struct my_option OPTION;
```

For a language with variables and functions, `CTX` typically contains a value stack and frame pointer:

```c
typedef struct {
    VALUE *fp;              // frame pointer into value stack
    // ... function table, etc.
} CTX;
```

## Writing `node.h`

Declare types and functions that both your code and generated code use.

Note: `node_head.h` (generated) provides function pointer typedefs (`node_hash_func_t`, `node_specializer_func_t`, `node_dumper_func_t`, `node_replacer_func_t`), the `NodeKind` struct, node struct definitions, and `ALLOC` declarations. You only need to define the base types (`NODE`, `node_dispatcher_func_t`, `node_hash_t`) and `NodeHead` before `#include "node_head.h"`.

```c
#include "context.h"

typedef struct Node NODE;
typedef VALUE (*node_dispatcher_func_t)(CTX *c, NODE *n);
typedef uint64_t node_hash_t;

void INIT(void);
node_hash_t HASH(NODE *n);
VALUE EVAL(CTX *c, NODE *n);
void DUMP(FILE *fp, NODE *n, bool oneline);
NODE *OPTIMIZE(NODE *n);
void SPECIALIZE(FILE *fp, NODE *n);

#define DISPATCHER_NAME(n) \
    (n->head.flags.no_inline) ? (#n "->head.dispatcher") : (n->head.dispatcher_name)

NODE *code_repo_find(node_hash_t h);
void code_repo_add(const char *name, NODE *body, bool force);

struct NodeHead {
    struct NodeFlags {
        bool has_hash_value;
        bool has_hash_opt;       // read/written by astro_code_store.c (PG)
        bool is_specialized;
        bool is_specializing;
        bool is_dumping;
        bool no_inline;
    } flags;
    const struct NodeKind *kind;
    struct Node *parent;         // initialised only with ASTRO_NODEHEAD_PARENT
    node_hash_t hash_value;
    node_hash_t hash_opt;        // used by astro_code_store.c (PG)
    const char *dispatcher_name;
    node_dispatcher_func_t dispatcher;

    // Initialised by generated allocators only when the sample defines
    // ASTRO_NODEHEAD_JIT_STATUS / ASTRO_NODEHEAD_DISPATCH_CNT:
    enum jit_status {
        JIT_STATUS_Unknown,
        // JIT_STATUS_Querying, JIT_STATUS_NotFound, etc. (if using JIT)
    } jit_status;
    unsigned int dispatch_cnt;
    int line;                    // used by astro_code_store.c as the PG key
};

// node_head.h provides:
//   - Function pointer typedefs (node_hash_func_t, node_specializer_func_t, etc.)
//   - struct NodeKind { ... };
//   - Node struct definitions and Node union
//   - ALLOC_xxx declarations
#include "node_head.h"
```

Optional `NodeHead` fields are switched on by macros defined before
`#include "node_head.h"`: `ASTRO_NODEHEAD_PARENT`, `_JIT_STATUS`,
`_DISPATCH_CNT`, `_SLOT_COUNT` (`slot_count`), and `_POOL` (`pool` /
`nholes`, the opt-in for load-time node binding — see
[`idea_code_store.md`](./idea_code_store.md) §1.4).  `sample/calc/node.h`
is the smallest working example.

## Writing `node.c`

You provide a small allocator helper and
then `#include` two runtime files plus the generated ones.  The runtime
files (`runtime/astro_node.c` and `runtime/astro_code_store.c`) are
intentionally `#include`-style — they need to see your `NODE`,
`node_hash_t`, and `NodeKind` types, so they can't be a separately-
compiled library.

```c
#include "node.h"

// --- Required by runtime/astro_node.c (#include'd below) ---
static NODE *node_allocate(size_t size) {
    NODE *n = calloc(1, size);
    if (!n) { fprintf(stderr, "out of memory\n"); abort(); }
    return n;
}

// --- Common runtime helpers ---
// Provides hash_merge / hash_cstr / hash_uint32 / hash_node, plus the
// public HASH() / DUMP() implementations and alloc_dispatcher_name().
// Must come AFTER node_allocate above.
#include "astro_node.c"

// --- Code Store (AOT / PG / JIT lookup + build) ---
// Provides astro_cs_init / astro_cs_load / astro_cs_compile /
// astro_cs_build / astro_cs_reload / astro_cs_disasm.
#include "astro_code_store.c"

// --- Generated code ---
#include "node_eval.c"
#include "node_dispatch.c"
#include "node_dump.c"
#include "node_hash.c"
#include "node_specialize.c"
#include "node_replace.c"
#include "node_emit_ast.c"
#include "node_alloc.c"

// --- The two functions that ASTroGen / runtime expect you to provide ---

VALUE EVAL(CTX *c, NODE *n) {
    return (*n->head.dispatcher)(c, n);
}

NODE *OPTIMIZE(NODE *n) {
    // Default: ask the code store; on hit, the dispatcher is patched in
    // place and subsequent EVAL goes straight to the specialised SD.
    astro_cs_load(n, NULL);
    return n;
}

void INIT(void) {
    // Initialise the code store.  store_dir is where SD_<hash>.c and
    // all.so live; src_dir is what specialised .c files will #include
    // (your node.h etc.); the version arg is a cache-busting key — pass
    // 0 to skip version checking.
    astro_cs_init("code_store", ".", 0);
}
```

Larger samples customise `OPTIMIZE` and `INIT` — e.g. `sample/naruby`
launches a JIT submit thread inside `OPTIMIZE`, `sample/astrogre`
collects all entry nodes during parse and walks the list in
`astrogre_pattern_aot_compile` (see [Entry nodes](#entry-nodes) below).

## Build Setup

### Makefile

The build only needs the host binary itself; specialised code is
generated and compiled at runtime by `astro_cs_build`.  Point `-I` at
both your sample directory and `runtime/` so `node.c` can find
`astro_node.c` and `astro_code_store.c` for `#include`.

```makefile
ASTRO_LIB     = path/to/astro/lib
ASTRO_RUNTIME = path/to/astro/runtime

GENERATED = node_eval.c node_dispatch.c node_hash.c \
            node_dump.c node_alloc.c node_specialize.c \
            node_replace.c node_emit_ast.c node_head.h

# Generate from node.def
$(GENERATED): node.def
	ruby -I $(ASTRO_LIB) -r astrogen -e 'ASTroGen.start []'

my_lang: main.c node.c $(GENERATED)
	gcc -O2 -I. -I$(ASTRO_RUNTIME) -o my_lang main.c node.c -ldl
```

`-ldl` is needed because `astro_code_store.c` calls `dlopen` /
`dlsym` to load `code_store/all.so` at runtime.

### Code Store lifecycle

The runtime code store replaces the older two-pass node_specialized.c
flow.  Specialised dispatchers are emitted, compiled, and patched into
the AST at runtime — no second `gcc` invocation on the host source.

```
[1st run, no code_store/all.so present]
  INIT() → astro_cs_init("code_store", ".", 0)   # nothing to load yet
  parse → ALLOC nodes → OPTIMIZE → astro_cs_load # all miss
  EVAL                                           # interpreter path
  astro_cs_compile(entry, NULL)                  # writes code_store/c/SD_<hash>.c
  astro_cs_build(NULL)                           # invokes cc to produce all.so
  astro_cs_reload()                              # dlopen the just-built .so

[2nd run, all.so present]
  INIT() → astro_cs_init(...)                    # dlopen all.so
  parse → ALLOC → OPTIMIZE → astro_cs_load       # hit → dispatcher patched
  EVAL                                           # specialised SD path
```

For AOT mode, samples typically call `astro_cs_compile` →
`astro_cs_build` → `astro_cs_reload` once during the first run, then
re-resolve every NODE's dispatcher so the freshly-baked SDs take
effect immediately (otherwise only the next process invocation
benefits).  See `sample/<lang>/node.c::INIT` and the
`<lang>_reload_all_dispatchers` helper for the standard pattern.

For JIT mode, `OPTIMIZE` submits the entry node to a background
thread that runs `astro_cs_compile` + `astro_cs_build` asynchronously,
then patches the dispatcher when the build completes.  See
`sample/naruby/`.

## Runtime Library — `runtime/astro_node.c` and `runtime/astro_code_store.{h,c}`

The runtime files are framework-supplied helpers that every ASTro
sample pulls in.  They are intentionally `#include`-style (not a
separately compiled library) because they need to see the host's
`NODE`, `node_hash_t`, `NodeKind` types — which are defined per
sample.  Pre-conditions for each include are noted below.

### `runtime/astro_node.c` — common per-node helpers

`#include` it from your `node.c` AFTER defining `node_allocate`
(`dispatch_info` is no longer called by generated code), AFTER `#include "node.h"`, and BEFORE
`#include "astro_code_store.c"` and the generated files.

| Symbol | Purpose |
|--------|---------|
| `node_hash_t hash_merge(h, v)`               | Combine two hashes (FNV-mix variant). |
| `node_hash_t hash_cstr(const char *s)`        | FNV-1a 64-bit string hash. |
| `node_hash_t hash_uint32(uint32_t)`           | MurmurHash3 finaliser. |
| `node_hash_t hash_uint64(uint64_t)`           | Same, on 64-bit. |
| `node_hash_t hash_double(double)`             | Same, on `double` bit-pattern. |
| `node_hash_t hash_node(NODE *)`               | Cached child-node hash; uses `head.flags.has_hash_value`. |
| `node_hash_t HASH(NODE *)`                    | Public hash entry; cycles → 0; cached on first call. |
| `void DUMP(FILE *, NODE *, bool oneline)`     | Public dump entry; cycle-safe via `flags.is_dumping`. |
| `astro_fprintf_cstr(FILE *, const char *)`   | Escape-and-quote a C string for embedding in generated source. |
| `alloc_dispatcher_name(NODE *)`               | Produce `SD_<hash>` (or `PGSD_<hash>` under PG mode). |
| `astro_hash_memo_begin()` / `astro_hash_memo_end()` | Memoise `HASH` for a phase in which no node changes (nestable); used around a code-store load. |

The hash functions are the building blocks ASTroGen's generated
`node_hash.c` calls into — you don't write them yourself, you just
have to provide the file via the include.

### `runtime/astro_code_store.h` — public AOT/PG/JIT API

Include this header before `astro_code_store.c` so your sample's
public-facing code (e.g. `INIT`, `OPTIMIZE`) can call into it.

```c
// Initialise.  Reads `store_dir`/all.so if present, dlopens it.  Subsequent
// astro_cs_load calls hit the in-memory dispatcher table populated from .so
// symbols.  src_dir is what generated SD_<hash>.c will #include — usually
// the directory containing your node.h.  version is a cache-busting key
// (e.g. mtime of host binary); 0 disables the check.
void astro_cs_init(const char *store_dir, const char *src_dir, uint64_t version);

// Look up specialised code for n's hash; on hit, patches n->head.dispatcher
// and returns true.  `file` (nullable) selects PGC mode (Hopt lookup) when
// non-NULL; pass NULL for AOT (Horg) lookup.
bool astro_cs_load(NODE *n, const char *file);

// Generate specialised C source for an entry node.  The entry becomes the
// public extern symbol; its subtree's nodes are emitted as static inline
// children — gcc inlines them through the dispatcher arg, so the chain
// becomes one tight basic block in the SD function.  Writes to
// <store_dir>/c/SD_<hash>.c (or PGSD_<hash>.c if `file != NULL`).
void astro_cs_compile(NODE *entry, const char *file);

// Compile every SD_*.c in store_dir into all.so via `make -j`.  extra_cflags
// is appended to the cc invocation (e.g. `-I/usr/include/ruby` for embedded
// hosts); pass NULL when none.
void astro_cs_build(const char *extra_cflags);

// dlclose + dlopen of all.so.  Use after astro_cs_build to make freshly-
// baked symbols visible in the running process.
void astro_cs_reload(void);

// Disassembly print (via objdump) of the specialised dispatcher for n.
// No-op if n isn't specialised yet.  Diagnostic only.
void astro_cs_disasm(NODE *n);
```

The header also has `astro_cs_build_objs`, the preload store
(`astro_cs_set_preload` / `astro_cs_preload_has`), load-time node binding
(`astro_cs_instantiate` / `astro_cs_is_loader_only` /
`astro_cs_instantiate_stats`), and the static SD table for hosts without
dlopen (`astro_cs_static_sd_lookup` / `_count`).  Their contract is in
[`idea_code_store.md`](./idea_code_store.md) §1.2–§1.4; the excerpt above
covers what a sample without those features needs.

The full design rationale (entry-as-public, hash-keyed dedup, the
PGC vs AOT split, the JIT/AOT/PG mode matrix) is in
[`idea_code_store.md`](./idea_code_store.md).  Known traps with the dlopen-based loader
(path-name caching, mid-run library replacement, etc.) are in
[`code_store_quirks.md`](./code_store_quirks.md).

### Entry nodes — what to register

Most samples have a single entry per top-level execution unit (a
script, a method body, a regex pattern), and a single
`astro_cs_compile(root, NULL)` call covers the whole tree because
every reachable node gets emitted as `static inline` inside the
root's SD file.  The chain of dispatcher pointers passed via
`EVAL_ARG`-style arguments lets gcc inline the entire chain.

But some patterns of dispatch break that assumption: when a NODE's
dispatcher is read at runtime through some indirection — a CTX
field, a stack frame, a runtime selection — the SD specialiser
cannot constant-fold the dispatcher value.  Those sites need the
target NODE registered as its **own** entry so its SD becomes a
public extern symbol that `astro_cs_load` can dlsym.

Concrete examples from `sample/astrogre`:

| Site (in `node.def`)                       | Entry NODE that needs registration |
|--------------------------------------------|-----------------------------------|
| `EVAL(c, c->rep_cont_sentinel)` — global singleton | The rep_cont sentinel itself      |
| `EVAL(c, f->body)` — frame-stored          | Each `node_re_rep`'s body operand |
| `EVAL(c, f->outer_next)` — frame-stored    | Each `node_re_rep`'s outer_next   |
| `EVAL(c, c->sub_chains[idx])` — array lookup | Each subroutine chain root      |
| `EVAL(c, c->sub_top->return_to)` — frame-stored | Each subroutine_call's outer_next |

The convention used by `astrogre` is to push these candidates onto
a list during IR-lower (when the role is locally known: "this is
a rep body", "this is a subroutine target") and iterate the list
in the AOT-compile entry point.  See `sample/astrogre/parse.c::lower_push_entry`
and `astrogre_pattern_aot_compile`.

A previous approach was a post-build file rewrite that turned every
inner SD into an extern weak wrapper (`SD_<hash>` → `SD_<hash>_INL`
+ extern alias).  It worked but was a band-aid — entry registration
is the framework-supported path and yields cleaner dlopen output.

For samples without frame-stored or runtime-indirect dispatch (e.g.
`sample/calc`, `sample/naruby` for the simple cases), one entry per
top-level callable (= per method body, per script root) is enough.

## Command-line interface

The CLI design — the two-axis (attribute × action) flag model, the **run
convention** (note `--aot-compile` does *not* run on its own; add
`--run`), `--compiled-only`, the universal knobs, `ASTRO_BUILD_OPTS`,
build-mode examples, and the per-sample wiring/porting recipe — lives in
**[`sample_cli.md`](./sample_cli.md)**, the single source of truth for the
cross-sample CLI.

## Embedder hooks: language-specific operand emission

`Operand#build_emit_ast` in `lib/astrogen.rb` handles the scalar /
NODE * / const char * cases.  Languages with custom operand types
(struct pointers, opaque handles, function pointers) override in
their `node_def_class` subclass — see `sample/naruby/naruby_gen.rb`
for `struct builtin_func *` and `builtin_func_ptr` examples, and
`sample/cokoruby/backup/koruby/koruby_gen.rb（旧 koruby）` for `ID` re-intern + `struct method_cache *`
re-allocation.

The emitted C is expected to reference functions and tables that
the exe's startup has already set up (e.g.
`find_builtin_func_by_name("p")` in naruby relies on
`define_builtin_functions` having been called first).

## AST embedding (`astro_emit_ast_c_program`)

The flat / DAG emit is the only mode used by the framework's
`astro_build_aot_executable` helper.  For each unique NODE (DFS
post-order ID), it emits one line:

```c
_n[i] = ALLOC_node_xxx(_n[j], ...);
_n[i]->head.dispatcher = (node_dispatcher_func_t)SD_<hash>;
_n[i]->head.flags.is_specialized = true;
```

The dispatcher patch fires only for nodes whose hash is in the compile
log (= the sample called `astro_cs_compile` on it), guaranteeing the
forward declaration matches a real linked-in SD function.  Shared
sub-trees (function bodies referenced from multiple call sites) become
a single allocation; cycle back-edges (recursive `sp_body` etc.)
remain NULL — sample-side `callsite_resolve` (or equivalent) re-links
them at startup.

The legacy `astro_emit_ast_c_file` (nested-ALLOC expression, no
dispatcher patch) is still in `runtime/astro_node.{c,h}` but is no
longer used by any sample; kept for ad-hoc tooling that wants the
single-expression form.

The `ASTRO_SD_PROTO` macro is generated into `node_head.h` from
the first NODE_DEF's `result_type` + prefix args, so each language
gets the right per-sample signature without manual configuration.

## Extending ASTroGen

ASTroGen is designed to be extended via subclassing. The class hierarchy is:

```
ASTroGen (module)
  NodeDef
    Node
      Operand
```

Each level uses `self.class::ClassName` for dispatch, so subclasses are automatically picked up.

### Adding custom generation tasks

Use `register_gen_task` to add new per-node code generation tasks. Each task generates a `node_<name>.c` file and optionally adds a function pointer typedef and a field to `NodeKind`.

For example, `sample/abruby/` adds a GC mark function generator:

```ruby
# abruby_gen.rb
require 'astrogen'

class AbRubyNodeDef < ASTroGen::NodeDef
  register_gen_task :mark,
    func_typedef: "typedef void (*node_marker_func_t)(struct Node *n);",
    func_prefix: "MARKER_",
    kind_field: "node_marker_func_t marker"

  class Node < ASTroGen::NodeDef::Node
    def result_type = "RESULT"

    def build_marker
      node_ops = @operands.reject(&:ref?).select(&:node?)
      marks = node_ops.map { |op| "    MARK(n->u.#{@name}.#{op.name});" }
      <<~C
      static void
      MARKER_#{@name}(NODE *n)
      {
      #{marks.join("\n")}
      }
      C
    end
  end

  def build_mark
    <<~C
    // This file is auto-generated from #{@file}.
    // GC mark functions
    #{@nodes.map{|name, n| n.build_marker}.join("\n")}
    C
  end
end
```

`register_gen_task` options:

| Option | Description |
|--------|-------------|
| `func_typedef:` | C typedef for the function pointer (added to `node_head.h`) |
| `func_prefix:` | Prefix for per-node functions (e.g., `"MARKER_"` → `MARKER_node_if`) |
| `kind_field:` | Field declaration for `NodeKind` struct (e.g., `"node_marker_func_t marker"`) |
| `generate_file:` | Whether to generate `node_<name>.c` (default: `true`) |

The generator looks for a `build_<name>` method on `NodeDef` to produce the file contents, and a `build_<name>` or `build_marker` (etc.) method on `Node` for per-node code.

### Adding custom operand types

Create a subclass of `NodeDef` with a nested `Node::Operand` that handles your types:

```ruby
# my_lang_gen.rb
require 'astrogen'

class MyLangNodeDef < ASTroGen::NodeDef
  class Node < ASTroGen::NodeDef::Node
    class Operand < ASTroGen::NodeDef::Node::Operand
      def hash_call(val)
        case @type
        when 'struct my_cache *'
          '0'  # not hashable
        else
          super
        end
      end

      def build_dumper(name)
        case @type
        when 'struct my_cache *'
          "        fprintf(fp, \"<cache>\");"
        else
          super
        end
      end

      def build_specializer(name)
        case @type
        when 'struct my_cache *'
          arg = "    fprintf(fp, \"        n->u.#{name}.#{self.name}\");"
          return nil, arg
        else
          super
        end
      end
    end
  end
end
```

Invoke with:

```makefile
ASTROGEN = ruby -I path/to/astro/lib -r ./my_lang_gen \
               -e 'ASTroGen.start([], node_def_class: MyLangNodeDef)'

$(GENERATED): node.def path/to/astro/lib/astrogen.rb my_lang_gen.rb
	$(ASTROGEN)
```

### Overriding `result_type`

By default, all generated eval/dispatch functions return `VALUE`. Override `result_type` in a `Node` subclass to change this:

```ruby
class MyLangNodeDef < ASTroGen::NodeDef
  class Node < ASTroGen::NodeDef::Node
    def result_type = "RESULT"
  end
end
```

This changes all generated function signatures and local variable declarations from `VALUE` to `RESULT`.

### Overriding node code generation

For deeper customization (e.g., custom allocators), override methods on `Node`:

```ruby
class MyLangNodeDef < ASTroGen::NodeDef
  class Node < ASTroGen::NodeDef::Node
    def build_allocator
      # Custom allocator using TypedData_Wrap_Struct, arena allocation, etc.
    end
  end
end
```

## Reference

### Key macros and functions in node.def

| Name | Description |
|------|-------------|
| `EVAL_ARG(c, child)` | Evaluate a child node via the dispatcher value passed in as a NODE_DEF parameter.  The SD specialiser folds this into a direct call to the child's inlined SD, so the chain becomes one tight basic block. |
| `EVAL(c, n)` | Evaluate a node via runtime read of `n->head.dispatcher`.  Use when the NODE pointer comes from a CTX field, stack frame, or runtime selection — anywhere the specialiser cannot constant-fold the dispatcher value (e.g. singletons, frame-stored continuations, array lookups).  The target NODE typically needs to be registered with `astro_cs_compile` so it has a public-extern SD that dlsym can find. |
| `OPTIMIZE(n)` | Walk the tree and ask `astro_cs_load` to patch each node's dispatcher to its specialised SD when the code store has one. |
| `OPTION` | Global options struct (user-defined). |

### Runtime API summary

| Function | Header | Purpose |
|----------|--------|---------|
| `astro_cs_init(store_dir, src_dir, ver)` | `astro_code_store.h` | Set up code-store paths; dlopen all.so if present. |
| `astro_cs_load(n, file)`                  | "                    | Try patching n's dispatcher from the dlopen'd SDs. |
| `astro_cs_compile(entry, file)`           | "                    | Emit specialised C source for an entry node's subtree. |
| `astro_cs_build(extra_cflags)`            | "                    | `make -j` all SD_*.c → all.so. |
| `astro_cs_reload()`                       | "                    | dlclose + dlopen of all.so to pick up freshly-baked code. |
| `astro_cs_disasm(n)`                      | "                    | Diagnostic: objdump n's specialised SD. |
| `astro_cs_build_objs(extra_cflags)`       | "                    | Build the `.o` files only (exe build / cross). |
| `astro_cs_set_preload(path)` / `astro_cs_preload_has(n)` | "     | Second store for fixed code (prelude); see `code_store_quirks.md`. |
| `astro_cs_instantiate(n)` / `astro_cs_is_loader_only()` / `astro_cs_instantiate_stats(…)` | " | Load-time node binding (opt-in via `ASTRO_NODEHEAD_POOL`); see `idea_code_store.md` §1.4. |
| `astro_cs_static_sd_lookup(sym)` / `astro_cs_static_sd_count()` | " | SD table linked into the binary for hosts without dlopen (wasm32-wasip1). |
| `HASH(n)`                                 | (via `astro_node.c`) | Cached structural hash, used as the SD lookup key. |
| `DUMP(fp, n, oneline)`                    | "                    | Cycle-safe AST pretty-printer. |
| `EVAL(c, n)` / `EVAL_ARG(c, n)`           | (defined per-sample) | Dispatch macros — see the table above. |
| `astro_emit_ast_c_program(fp, root, name, header)` | `astro_node.h` | Write `<name>(void)` as flat `_n[i] = ALLOC_…` lines + `head.dispatcher = SD_…` patches (the form used by `--generate-executable`). |
| `astro_cs_log_compiles` (bool)            | `astro_code_store.h` | When true, `astro_cs_compile` records `(hash, "SD_<hash>")` to a per-process log.  Used by the exe builder; set indirectly via `astro_build_begin_aot_session`. |
| `astro_cs_compile_log_size/get/reset_compile_log` | "             | Accessors for the log (rarely needed directly; the helper uses them). |
| `astro_build_extract_flags(&argc, argv, &cfg)` | `astro_build.h` | Pre-scan argv (order-free) for framework flags, removing them in place; also loads `ASTRO_BUILD_OPTS` env.  Stops at the first non-flag positional. |
| `astro_build_load_env_opts(&cfg)`          | "                    | Parse `ASTRO_BUILD_OPTS` standalone (called by extract_flags). |
| `astro_build_config_dispose(&cfg)`         | "                    | Free heap arrays in cfg (extra_cflags / extra_ldflags from env). |
| `astro_print_build_help(fp)`               | "                    | Emit the framework's flag-list section.  Sample's usage() should call this. |
| `ASTRO_VERSION` (macro)                    | "                    | Version string embedded in every sample; used by `--version` handlers. |
| `astro_build_executable(&cfg)`             | "                    | Shell out to cc with the configured flags. |
| `astro_build_aot_executable(root, &cfg, code_store_dir)` | " | One-shot: emit `_embed.c`, walk the compile log, link the SDs + the exe.  Sample calls after its bake pass. |
| `astro_build_begin_aot_session()` / `_end_aot_session()` | "    | Bracket the bake-and-link region; toggles `astro_cs_log_compiles` + clears the log. |

### ASTroGen command-line options

```
ruby -r astrogen -e 'ASTroGen.start ARGV' -- [options]
  --input=FILE          Input node.def file (default: node.def)
  --output-prefix=STR   Output file prefix (default: node)
  --output-head=FILE    Header output file (default: node_head.h)
  --output-dir=DIR      Output directory (default: current directory)
  --verbose             Enable verbose output
```

`--output-dir` does not work as of 2026-12-06: the option handler in
`ASTroGen.parse_opt` assigns an undefined `output_file`, and `gen` never
reads `:output_dir`.  Run ASTroGen from the output directory instead.

### Other runtime files

| File | What it is |
|------|------------|
| `runtime/astro_build.{c,h}` | Framework CLI flags and `--build` (exe with the AST and SDs linked in); see [`sample_cli.md`](./sample_cli.md). |
| `runtime/astro_hole.h`, `runtime/astro_loader.c`, `runtime/loader/` | Load-time node binding and the copy loader (x86-64 only); see [`idea_code_store.md`](./idea_code_store.md) chapter 2. |
| `runtime/astro_debug.h` | `ASTRO_ASSERT(expr)`, compiled out unless `-DASTRO_DEBUG=1`. |
| `runtime/precise_gc/` | Precise GC framework, 15 backends; see [`gc_design.md`](./gc_design.md), [`gc_runtime.md`](./gc_runtime.md), [`precise_gc_quickstart.md`](./precise_gc_quickstart.md). |
| `runtime/astro_ref_template.h` | Rooted reference / slice types derived from the sample's value type (koruby's slots ABI). |
| `runtime/aro_gc_effect.h` | `ARO_MAYGC` / `ARO_NOGC` / `ARO_BORROW` markers read by koruby's CodeQL checks. |

### Examples

- `sample/calc/` — Minimal calculator (6 nodes).  Good starting point for understanding the runtime + ASTroGen flow without language-design noise.
- `sample/abc/` — POSIX/GNU `bc`-compatible arbitrary-precision calculator (GMP mantissa + scale, libgc).  The natural step after `calc`: a real value model (incl. an LSB-tagged fixnum fast path) and a differential test harness against the system `bc`.
- `sample/anpy/` — [ChocoPy](https://chocopy.org/) (statically-typed Python 3.6 subset).  Demonstrates a separate **static type checker** pass (conformance / assignment-compat / join) over the AST, an indentation lexer, single-inheritance classes with dynamic dispatch, and `global`/`nonlocal` closures.  Ships a self-contained reimplementation reference (`docs/chocopy_impl_spec.md`) and an implementation-agnostic differential harness vs `python3` (`docs/testing.md`) — see those when you want to reimplement ChocoPy by another method and check it against the same suite.
- `sample/naruby/` — Ruby subset with functions, variables, operators, JIT support.  Standalone C program; the canonical "real language" example.
- `sample/abruby/` — Ruby subset as a CRuby C extension.  Classes, methods, blocks, GC integration, builtins.  Demonstrates `register_gen_task` for custom mark function generation and `@ref` operands for inline caches.
- `sample/ancaml/` — [MinCaml](https://esumii.github.io/min-caml/) (a monomorphic ML subset).  Demonstrates a from-scratch **Hindley–Milner type inferer** (destructive unification, `type.c`), **de Bruijn frame** variable resolution (`node_lref(depth, idx)` resolved at parse time), boxed-float/closure/tuple/array values, tail-call elimination (trampoline) + leaf-frame `alloca`, and a differential harness vs the system `ocaml` (a two-line prelude reconciles the only surface differences).  Ships a self-contained reimplementation reference (`docs/mincaml_impl_spec.md`).  Part of the **An\*** series ("ASTro Nutshell" — bite-sized pedagogical languages; cf. `anpy`).
- `sample/anlox/` — [Lox](https://craftinginterpreters.com/) (the *Crafting Interpreters* teaching language: dynamic typing, closures, single-inheritance classes).  Demonstrates a parse-time **resolver** assigning `(depth, slot)` to locals while globals stay late-bound by name, bound methods via a `this`-frame, and `super` dispatch.  Tested with the book's canonical **`// expect:` annotated format** (self-contained — no system Lox exists), optionally diffed against a reference via `ANLOX_REF`.  Variable-arity children use index-addressed side-tables, so `--build` (AST embedding) is unsupported; interpreter + `--aot-compile` work.  Part of the **An\*** series.
- `sample/baruby_precise/`, `sample/ascheme_precise/`, `sample/koruby/` — samples on the precise GC framework (`baruby_precise` is the smallest reference; `koruby` is the main Ruby, renamed from koruby_precise on 2026-12-05).
- `sample/luastro/`, `sample/jstro/`, `sample/pystro/`, `sample/ascheme/`, `sample/astocaml/`, `sample/asom/`, `sample/pascalast/`, `sample/castro/`, `sample/aforth/`, `sample/astr/`, `sample/wastro/` — additional language fronts using the same framework. See [`samples.md`](./samples.md) for a cross-sample analysis.
- `sample/astrogre/` — Ruby/Onigmo-compatible regex engine with a grep CLI (`are`).  Demonstrates entry-node registration for AST shapes that have multiple runtime-indirect dispatch sites (rep continuations, subroutine chains).  Particularly useful when the AST isn't tree-shaped from a single root.
- `sample/nuq/` — `jq` 1.7-compatible clone (JSON filter DSL).  Demonstrates how DSL-style frontends with their own pipeline operators (`|`, `,`, `try-catch`, `reduce`, `foreach`, `import` / module / call-by-name) map onto ASTro's tree-walking model.
- `sample/arjsv/` — JSON Schema (draft-07 / 2020-12) validator distributed as a CRuby C extension.  Demonstrates a *library*-shaped ASTro use (no CLI; called from Ruby as `Arjsv.schema(...).valid?(value)`), per-schema SD baking, and a `consts[]` indirection for embedding Ruby `VALUE`s (frozen Strings, regexes) without invalidating the structural hash.
