// Architecture backend for the loader path (docs/idea_code_store.md §2.6).
//
// The pool path is portable C and needs nothing from here.  The loader path —
// copy an SD's object per AST node and write the hole values into the code as
// immediates — is architecture work, and this header is the seam: everything
// that knows about an instruction set lives in one `arch_<isa>.h`, everything
// else (ELF reading, the arena, symbol resolution, the hot policy) is shared.
//
// A backend supplies two halves:
//
//   compile side (in the SD translation unit, under ASTRO_SD_PATCH)
//     ASTRO_ARCH_HOLE_IMM(k)   materialise hole k as an immediate whose
//                              relocation carries k as its addend, in a form
//                              the compiler cannot fold into another hole's
//                              (see arch_x86_64.h for why that matters)
//     ASTRO_ARCH_HOLE_IMM32(k) optional: the same for a hole whose value fits
//                              32 unsigned bits, in a shorter form; the load
//                              side must refuse a value that does not fit.
//                              Not defined: such holes use ASTRO_ARCH_HOLE_IMM
//     ASTRO_ARCH_HOLE_STORE32(k, lv)  optional: store a hole that fits the
//                              backend's immediate-store form straight to lv
//     ASTRO_ARCH_HOLE_SYM32(k) optional: hole k (a literal number, 32 bits) as a
//                              link-time constant of the symbol _astro_hole_eq_<k>,
//                              so that the compiler sees every read as one value;
//                              the load side then has ASTRO_ARCH_RELOC_LOW32 and
//                              astro_arch_reloc_apply_low32(t, where, wherex, v, A)
//     ASTRO_ARCH_HOLE_FN(k)    optional: hole k (a literal number, a function's
//                              address) as the extern function _astro_hole_fn_<k>,
//                              so that the SD's call is direct; the loader resolves
//                              the symbol to the hole's value like any other
//     ASTRO_ARCH_CFLAGS        flags the store must use for op/*.o so the
//                              holes survive as relocations (no jump tables, ...)
//
//   load side (in the loader)
//     ASTRO_ARCH_ELF_MACHINE   EM_* this backend accepts
//     ASTRO_ARCH_STUB_SIZE     bytes of a far-call stub (0 = none: every
//                              pc-relative call must reach as placed)
//     astro_arch_reloc_width(t)      bytes a relocation of type t writes (0 = unsupported)
//     astro_arch_reloc_needs_got(t)  true if t resolves through a GOT slot
//     astro_arch_reloc_apply(...)    write one relocation; false = out of range
//
// A backend that cannot do this yet sets ASTRO_ARCH_SUPPORTED 0: the loader
// then reports "unsupported" for every node and every body keeps running on
// its pool-mode dispatcher, which is always correct — the loader is an
// optimisation, never a requirement.

// No outer include guard on purpose: this header is included once for the
// compile side (macros) and again by the loader with ASTRO_LOADER_IMPL defined
// for the load side.  Each arch header guards its two phases separately.

// ASTRO_ARCH_FORCE_NONE builds as if this machine had no backend — the way a
// newly-added architecture starts, and the cheapest way to check that the
// pool-only fallback still works on a machine that does have one.
#if defined(ASTRO_ARCH_FORCE_NONE)
#  include "loader/arch_none.h"
#elif defined(__x86_64__)
#  include "loader/arch_x86_64.h"
#elif defined(__aarch64__)
#  include "loader/arch_aarch64.h"
#else
#  include "loader/arch_none.h"
#endif

#ifndef ASTRO_ARCH_DEFAULTS_DONE
#define ASTRO_ARCH_DEFAULTS_DONE
#ifndef ASTRO_ARCH_SUPPORTED
#define ASTRO_ARCH_SUPPORTED 0
#endif
#ifndef ASTRO_ARCH_NAME
#define ASTRO_ARCH_NAME "unknown"
#endif
#ifndef ASTRO_ARCH_GOT_SLOT
#define ASTRO_ARCH_GOT_SLOT 8
#endif
#ifndef ASTRO_ARCH_STUB_SIZE
#define ASTRO_ARCH_STUB_SIZE 0
#endif
#endif

// Backends without far-call trampolines: every pc-relative call is assumed to reach.
#if defined(ASTRO_LOADER_IMPL) && ASTRO_ARCH_STUB_SIZE == 0
#define astro_arch_reloc_is_pcrel32(t)          (false)
#define astro_arch_reloc_pcrel32_fits(S, A, w)  (true)
#define astro_arch_make_stub(w, t)              ((void)0)
#endif
