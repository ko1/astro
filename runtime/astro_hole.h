#ifndef ASTRO_HOLE_H
#define ASTRO_HOLE_H

// Holes (docs/idea_code_store.md §2.4): site-specific values an SD template
// used to read from the NODE tree (symbol IDs, line numbers, cache addresses,
// child NODE pointers ...).  In pool mode each SD *instance* owns a table of
// hole values (`n->head.pool`), filled once at load by astro_hole_walk from
// the shape's descriptor (`SD_<h>_desc`) and read by the SD as P[k].
//
// The element type is deliberately NOT uintptr_t / VALUE: on LP64 `unsigned
// long long` is a distinct TBAA class from VALUE (long), so stores into the slot
// area never force P[k] to be reloaded (on wasm32 VALUE is `long long` and the
// two may alias — only the optimisation is lost, never correctness); and it is
// 64-bit on wasm32 as well, so a Symbol VALUE (id << 4 | tag) always fits.

#include <stdint.h>

typedef unsigned long long astro_hole_t;

// The shape descriptor names fields; the compiler that builds the SD supplies
// the layout.  Emitting numbers instead would freeze the baking host's layout
// into the store, which is wrong for a cross build (wasm32 has 4-byte pointers).
#include <stddef.h>
#define ASTRO_OFF(path)      ((uint32_t)offsetof(struct Node, path))
#define ASTRO_SZ(path)       ((uint32_t)sizeof(((struct Node *)0)->path))
#define ASTRO_OFF_B(path, i) ((uint8_t)((ASTRO_OFF(path) >> (8 * (i))) & 0xff))

struct Node;
// A shape's hole table is described by a byte-coded traversal emitted next to
// its dispatcher (`SD_<h>_desc`), replayed by astro_hole_walk against any node
// of that shape — see astro_node.c for the ops.
uint32_t astro_hole_walk(const struct Node *n, const uint8_t *desc, astro_hole_t *pool);
// Build n's pool from the descriptor and install it (astro_code_store.c).
// Pools are immortal: an activation of an older SD generation may still hold P.
void astro_cs_pool_attach(struct Node *n, const uint8_t *desc);

#if defined(ASTRO_SD_PATCH) && defined(ASTRO_SD_PATCH_POOLREAD)
// EXPERIMENT (docs/morevms): a loader-path instance (same flags, inlining, direct calls and per-entry copy as the
// patch build) that reads its slots from the entry's pool instead of immediates: isolates the immediates' effect.
typedef astro_hole_t const *restrict astro_pool_ptr_t;
#define ASTRO_POOL_PARAM astro_pool_ptr_t const P
#define ASTRO_POOL_ROOT  astro_pool_ptr_t const P = n->head.pool
#define HOLE_U32(k) ((uint32_t)P[k])
#define HOLE_I32(k) ((int32_t)(uint32_t)P[k])
#define HOLE_U64(k) ((uint64_t)P[k])
#define HOLE_PTR(k) ((void *)(uintptr_t)P[k])
#define HOLE_EQ_U32(k, c) HOLE_U32(k)
#define HOLE_STORE32(k, lv) ((lv) = P[k])
#define ASTRO_SD_INLINE_ATTR __attribute__((always_inline))
#elif defined(ASTRO_SD_PATCH)
// Loader path: the same SD source compiled a second time with the flags the
// architecture backend asks for, so each hole survives as a relocation the
// loader can write per instance.  `P` is a symbolic base — an extern array of
// unknown size — so `P + k` is a link-time constant whose relocation addend is
// the hole number.  How that constant is materialised is instruction-set work:
// see loader/arch_<isa>.h (ASTRO_ARCH_HOLE_IMM).
#include "loader/arch.h"
extern char _astro_hole_base[];
typedef const char *astro_pool_ptr_t;
#define ASTRO_POOL_PARAM astro_pool_ptr_t const P
#define ASTRO_POOL_ROOT  astro_pool_ptr_t const P = _astro_hole_base
// A 4-byte field's hole value is its bits zero-extended (astro_hole_walk), an
// int32_t's included, so both fit the backend's unsigned 32-bit form if it has one.
#ifdef ASTRO_ARCH_HOLE_IMM32
#define ASTRO_HOLE_IMM32(k) ASTRO_ARCH_HOLE_IMM32(k)
#else
#define ASTRO_HOLE_IMM32(k) ASTRO_ARCH_HOLE_IMM(k)
#endif
#define HOLE_U32(k) ((uint32_t)ASTRO_HOLE_IMM32(k))
#define HOLE_I32(k) ((int32_t)(uint32_t)ASTRO_HOLE_IMM32(k))
#define HOLE_U64(k) ((uint64_t)ASTRO_ARCH_HOLE_IMM(k))
#define HOLE_PTR(k) ((void *)ASTRO_ARCH_HOLE_IMM(k))
// An equal hole (§2.4.6): hole k, whose value has ordinal c in the public SD.  Every hole of one ordinal reads the
// ordinal's first hole in the root's table (the SD file's ASTRO_HOLE_EQ_<c>) as one link-time constant, so the C
// compiler sees one value.  A backend without that form reads the same immediate each time (correct, nothing folds).
#ifdef ASTRO_ARCH_HOLE_SYM32
#define HOLE_EQ_U32(k, c) ((void)(k), ASTRO_ARCH_HOLE_SYM32(ASTRO_HOLE_EQ_##c))
#else
#define HOLE_EQ_U32(k, c) __extension__({ astro_pool_ptr_t const P = _astro_hole_base; (void)(k); HOLE_U32(ASTRO_HOLE_EQ_##c); })
#endif
#define ASTRO_SD_INLINE_ATTR __attribute__((always_inline))
// Store a hole whose value is known to fit the backend's immediate-store form
// straight to memory, with no register and no wide immediate (x86-64: `movq
// $imm32, m64`, 8 bytes, against a 32-bit relocation the applier range-checks —
// versus a 10-byte movabs plus the store).  The VALUE RANGE IS THE CALLER'S
// BUSINESS: a hole that may not fit must use HOLE_U64.
#ifdef ASTRO_ARCH_HOLE_STORE32
#define HOLE_STORE32(k, lv) ASTRO_ARCH_HOLE_STORE32(k, lv)
#else
#define HOLE_STORE32(k, lv) ((lv) = ASTRO_ARCH_HOLE_IMM(k))
#endif
#elif defined(ASTRO_SD_POOL)
// Inside an SD translation unit `P` is the pool of the enclosing public SD
// (root: loaded from n->head.pool; inline SDs receive `P + offset`).
typedef astro_hole_t const *restrict astro_pool_ptr_t;
#define ASTRO_POOL_PARAM astro_pool_ptr_t const P
#define ASTRO_POOL_ROOT  astro_pool_ptr_t const P = n->head.pool
#define HOLE_U32(k) ((uint32_t)P[k])
#define HOLE_I32(k) ((int32_t)(uint32_t)P[k])
#define HOLE_U64(k) ((uint64_t)P[k])
#define HOLE_PTR(k) ((void *)(uintptr_t)P[k])
#define HOLE_EQ_U32(k, c) HOLE_U32(k)   // an inline SD has no root table to read the ordinal's hole from: its own
#define HOLE_STORE32(k, lv) ((lv) = P[k])
#ifdef ASTRO_SD_POOL_ALWAYS_INLINE
// EXPERIMENT: inline like the patch build so a pool-built profile matches its CFG.
#define ASTRO_SD_INLINE_ATTR __attribute__((always_inline))
#else
#define ASTRO_SD_INLINE_ATTR
#endif
#endif

#endif
