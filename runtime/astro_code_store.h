#ifndef ASTRO_CODE_STORE_H
#define ASTRO_CODE_STORE_H

// ASTro Code Store
//
// Manages specialized dispatchers: lookup from shared objects,
// generate specialized C source, and build into all.so.
//
// Requires: NODE, node_hash_t, node_dispatcher_func_t
// defined before including this header.

#include <stdbool.h>
#include <stdint.h>

/* EXPERIMENT acct48: bind the instance call returning to `ret` (now calling host `expect`) to `target`; undo it. */
bool astro_ld_patch_call(const void *ret, uintptr_t target, uintptr_t expect);
bool astro_ld_call_reset(const void *ret, uintptr_t host);

// Initialize code store and load all.so from store_dir (if it exists).
// src_dir: directory containing node.h, node_eval.c etc. (used for #include in generated .c)
//          Can be overridden by ASTRO_CS_SRC_DIR environment variable.
// version: cache version (e.g., mtime of host binary). 0 to skip version check.
//          If changed from stored version, code store is cleared and rebuilt.
void astro_cs_init(const char *store_dir, const char *src_dir, uint64_t version);
// Read-only: does store_dir (or $ASTRO_CS_STORE_DIR) hold a store stamped with version?  Unlike astro_cs_init,
// never clears a mismatched store; false for version 0 or no store.
bool astro_cs_store_version_matches(const char *store_dir, uint64_t version);

// Look up specialized code for node's hash in code store.
// If found, replaces the node's dispatcher and returns true.
// `file` (nullable) is the source filename of the entry — needed for
// PGC (Hopt) lookup.  Pass NULL to force AOT-only (SD_<Horg>) lookup.
bool astro_cs_load(NODE *n, const char *file);

// Generate specialized C source for entry node.
//   file == NULL: AOT — writes <store_dir>/c/SD_<Horg>.c
//   file != NULL: PGC — writes <store_dir>/c/SD_<Hopt>.c and appends
//                 (Horg, file, line) → Hopt to hopt_index.txt
void astro_cs_compile(NODE *entry, const char *file);

// Build all SD_*.c in store_dir into all.so (make -j).
// extra_cflags: additional compiler flags (e.g., Ruby include paths). Can be NULL.
void astro_cs_build(const char *extra_cflags);
// The same, false when the Makefile could not be written or make failed.
bool astro_cs_build_ok(const char *extra_cflags);

// Compile SD_*.c → o/*.o in parallel without linking all.so — for exe builds
// that link the objects themselves.  Environment CC / CFLAGS override the
// store Makefile's defaults (cross builds substitute their toolchain here).
void astro_cs_build_objs(const char *extra_cflags);

// Reload all.so (dlclose + dlopen). Use after build to apply immediately.
void astro_cs_reload(void);
// The same, false when the new all.so could not be opened.
bool astro_cs_reload_ok(void);

// Register a secondary "preload" shared object whose SD_<hash> symbols are
// searched as a fallback when the primary all.so does not provide them.  This
// lets an embedder host a fixed prelude's specialized dispatchers in their own
// .so so they need not be re-baked into every program's code store.  Opt-in:
// samples that never call this are entirely unaffected.  `path` NULL clears the
// handle; a dlopen failure simply leaves no preload handle (the SDs are then
// not found, exactly as before).
void astro_cs_set_preload(const char *path);

// Does the preload already hold n's SD_<Horg> (its dispatcher, or a loader-only store's descriptor)?  An embedder's
// bake skips such a node: the consuming run binds the preload's.
bool astro_cs_preload_has(NODE *n);

// ---------------------------------------------------------------------------
// Static SD table (dlopen-free hosts, e.g. wasm32-wasip1)
// ---------------------------------------------------------------------------
//
// Instead of dlopen'ing all.so, a build may link the SD_*.c directly into the
// program together with one generated translation unit that defines these two
// functions.  astro_cs_load then resolves through the table, so the AOT flow is
// unchanged apart from *when* the C compiler runs: the SD sources are emitted
// by an earlier run (astro_cs_compile writes plain files — no toolchain needed)
// and compiled by the host build, not by astro_cs_build.
//
// Both have weak no-table defaults, so a build that links no generated table
// behaves exactly as before.
//
//   lookup: "SD_<hash>"/"PGSD_<hash>" → dispatcher, or NULL if absent.
//   count:  number of entries; 0 means "no static table linked".

node_dispatcher_func_t astro_cs_static_sd_lookup(const char *sym);
uint32_t               astro_cs_static_sd_count(void);

// Pool mode (ASTRO_NODEHEAD_POOL, docs/idea_code_store.md §2.5): a static table
// must also resolve "SD_<hash>_desc", the shape's hole descriptor —
// astro_cs_load aborts on an SD that has none.  Weak no-table default.
// (koruby's wasm --build bypasses the table: the emitted AST builder names
// SD_<h> and SD_<h>_desc directly.)
#ifdef ASTRO_NODEHEAD_POOL
const uint8_t *astro_cs_static_desc_lookup(const char *sym);
#endif

// Loader-only store: all.so carries only the shape descriptors and the code
// lives in op/<SD>.o.  astro_cs_load then binds the name and the pool but
// leaves the interpreter dispatcher in place, so the embedder must weave the
// body (astro_cs_instantiate) before it can run compiled.
bool astro_cs_is_loader_only(void);

// Entries in the store's hopt_index.txt (0: the store has no PGSD_ to find by location).
uint32_t astro_cs_hopt_index_count(void);

// Forget the index and remove the store's hopt_index.txt (a re-bake rewrites it from scratch).
void astro_cs_hopt_index_reset(void);

// Loader path (docs/idea_code_store.md §2.6, pool mode, x86-64 Linux): copy the
// SD's op/<SD>.o per instance with n's hole values patched in as immediates
// and install the copy as n->head.dispatcher.  Needs op/ built (ASTRO_CS_PATCH=1
// at bake) and n already bound by astro_cs_load.  Returns false — leaving the
// pool-mode SD in place — on any unsupported input (no object, relocation
// type, arena exhausted).  Instances are immortal.
bool astro_cs_instantiate(NODE *n);
void astro_cs_instantiate_stats(uint32_t *n, uint32_t *failed, size_t *bytes);

// Print disassembly of the specialized dispatcher for node (via objdump).
// Does nothing if the node is not specialized.
void astro_cs_disasm(NODE *n);

// ---------------------------------------------------------------------------
// Per-process SD compile log (--generate-executable support)
// ---------------------------------------------------------------------------
//
// When `astro_cs_log_compiles` is true, every astro_cs_compile call —
// whether it freshly emits the SD source or hits the on-disk cache —
// records `(hash, SD_<hash>)` in an internal log.  The exe-build
// helper iterates this log to know which SD_*.c files to link and
// which SD symbols to bake into the embedded AST's dispatcher slots.
//
// Off by default (recording costs memory and is irrelevant for the
// REPL / JIT / dlopen paths).  astro_build_aot_executable turns it
// on internally before its bake pass.

extern bool astro_cs_log_compiles;

uint32_t astro_cs_compile_log_size(void);
void     astro_cs_compile_log_get(uint32_t i,
                                  node_hash_t *out_hash,
                                  const char **out_name);
void     astro_cs_reset_compile_log(void);

#endif
