/*
 * koruby v2 — context.h
 *
 * Value representation, CTX, RESULT, and the precise-GC contract macros.
 * Design source: docs/v2_design.md (slots ABI) + docs/v2_spec.md.
 *
 * Core ABI invariants (v2_design §1):
 *   1. The `slots` cursor passed to every function is the FIRST FREE slot.
 *      Live values sit below it; above is the callee's scratch.
 *   2. `c->slots_top` is written ONLY by korb_alloc (the publish point).
 *      GC scans [c->slots, c->slots_top).
 *   3. No raw korb_value is held across a GC point — values that must survive
 *      live in a slot and are accessed through korb_ref.
 */

/* attr_writer sites and Math.sqrt's body (W79) are on; -DKORB_NO_W79 turns both off */
#ifndef KORB_NO_W79
#ifndef KORB_W79_ATTRW
#define KORB_W79_ATTRW 1
#endif
#ifndef KORB_W79_SQRT
#define KORB_W79_SQRT 1
#endif
#endif

#ifndef KORUBY_CONTEXT_H
#define KORUBY_CONTEXT_H 1

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdbool.h>
#include <signal.h>
#include "builtins/bignum_backend.h"   /* korb_mp_*: 多倍長整数 backend (KORB_OBJ_BIGNUM) */
#include <string.h>
#include <stdlib.h>

#ifndef ASTRO_DEBUG
#  define ASTRO_DEBUG 0
#endif
#include "astro_debug.h"
#include "precise_gc/gc_types.h"
#include "aro_gc_effect.h"   /* ARO_MAYGC / ARO_NOGC / ARO_BORROW markers */

#define LIKELY(expr)   __builtin_expect(!!(expr), 1)
#define UNLIKELY(expr) __builtin_expect(!!(expr), 0)

/* -----------------------------------------------------------------------------
 * Tagged korb_value.
 *
 *   LSB == 1                          fixnum (signed int63)
 *   (raw & 3) == 2                    flonum
 *   raw == 0                          nil  singleton
 *   (raw & 0xF) == 0x4                specials: false 0x04, true 0x14, undef 0x24
 *   (raw & 0xF) == 0xC                Symbol immediate: (sym_id << 4) | 0xC
 *   (raw & 7) == 0, raw != 0          heap object pointer (8-byte aligned)
 * (cext/include/ruby.h mirrors these for C extensions.)
 *
 * nil == 0 deliberately: freshly zero-filled slots / payloads read as nil,
 * so the mmap'd zero pages of the slots buffer and AROH zero-init are
 * already in a valid state.  The two falsy values are 0 (nil) and 4
 * (false), giving the one-instruction truthiness test below.
 *
 * The GC edge filter (ARO_GC_VISIT_EDGE in precise_gc/gc.h) skips values
 * with (v & 7) != 0 or v == 0 — exactly the non-heap encodings above.
 * --------------------------------------------------------------------------- */
typedef int64_t  korb_value;
typedef const korb_value *korb_cell;   /* a site's class cell (its cache's ckey), read by a baked condition node */
typedef korb_value korb_flink;   /* a frame link word (node.h, KORB_FLINK_*): bit 0 set, never a reference (the CodeQL queries skip it) */
#define ARO_VALUE korb_value
/* A korb_value stored in an object's ivar area, read and written only as this type: a C type other than korb_value
 * (int64_t is long on LP64), so gcc's type-based alias analysis knows an ivar store does not touch slots. */
typedef long long korb_field_value;
_Static_assert(sizeof(korb_field_value) == sizeof(korb_value), "korb_field_value");
/* korb_value is a 64-bit word, NOT a pointer: on a 32-bit target (wasm32) a tagged
 * Float still needs all 64 bits.  Tag arithmetic therefore goes through
 * korb_word_t; only the VAL2* casts below may narrow to a real pointer. */
typedef uint64_t korb_word_t;
typedef int64_t  korb_sword_t;
#define KORB_WORD(v)  ((korb_word_t)(v))

#define KORB_NIL       ((korb_value)0)
/* Special singletons live in the low-nibble 0b0100 quadrant, with a variant
 * selector in the upper bits — leaving room for Qundef-style sentinels beyond
 * the false/true booleans.  (v & 0xF) == 4 tags the quadrant; (v >> 4) selects.
 * All have (v & 7) == 4 ≠ 0, so the GC never mistakes one for a heap pointer. */
#define KORB_SPECIAL(n)    ((korb_value)((KORB_WORD(n) << 4) | 0x4u))
#define KORB_SPECIAL_P(v)  ((KORB_WORD(v) & 0xFu) == 0x4u)
#define KORB_FALSE     KORB_SPECIAL(0)   /* 0b000100 =  4 */
#define KORB_TRUE      KORB_SPECIAL(1)   /* 0b010100 = 20 */
#define KORB_UNDEF     KORB_SPECIAL(2)   /* 0b100100 = 36 — never a valid Ruby value (uninitialized / removed marker) */
#define KORB_VIS_OUTSIDE KORB_SPECIAL(3) /* a send's caller_self that reaches public methods only (Symbol#to_proc) */

#define FIXNUM_P(v)    ((KORB_WORD(v) & 1u) != 0)
#define LONG2FIX(i)    ((korb_value)((KORB_WORD((korb_sword_t)(i)) << 1) | 1u))
#define FIX2LONG(v)    (((korb_sword_t)(v)) >> 1)
#define FIXNUM_MAX     (INT64_MAX >> 1)
#define FIXNUM_MIN     (INT64_MIN >> 1)
#define FIXABLE(i)     ((i) >= FIXNUM_MIN && (i) <= FIXNUM_MAX)

/* Symbol — low nibble 0b1100 (static-symbol id in the upper bits). */
#define SYMBOL_P(v)    ((KORB_WORD(v) & 0xFu) == 0xCu)
#define ID2SYM(id)     ((korb_value)((KORB_WORD(id) << 4) | 0xCu))
#define SYM2ID(v)      ((uint32_t)(KORB_WORD(v) >> 4))

/* -----------------------------------------------------------------------------
 * Flonum — immediate Float, no heap box.  Now that Symbol has vacated the
 * low-3-bit 110 quadrant, Flonum uses CRuby's clean 2-bit tag: low2 == 10
 * (i.e. (v & 3) == 2), occupying quadrants {010, 110} with bit2 = sign — no
 * remap needed.  Representable: top-3 exponent bits ∈ {3,4} → |d| ∈ roughly
 * [2^-255, 2^256), both signs (covers all ordinary floats); ±0.0 use a magic
 * constant; out-of-range doubles heap-box.
 * GC-safe: (flonum & 7) ∈ {2,6} ≠ 0, so the edge filter / AROH_IS_GC_OBJECT
 * never treat a flonum as a heap pointer. --------------------------------- */
#define FLONUM_P(v)    ((KORB_WORD(v) & 3u) == 2u)
#define KORB_FLO_ZERO  ((korb_value)(korb_sword_t)0x8000000000000002ULL)

static inline korb_value korb_d2flo(double d) {   /* 0 → not representable (caller heap-boxes) */
    union { double d; korb_word_t v; } t; t.d = d;
    if (t.v == 0u) return KORB_FLO_ZERO;          /* +0.0 (−0.0 falls through → heap-box, keeps sign) */
    unsigned top3 = (unsigned)((t.v >> 60) & 7u);
    if (top3 != 3u && top3 != 4u) return 0;
    korb_word_t e = ((t.v << 3 | t.v >> 61) & ~(korb_word_t)1u) | 2u;       /* rotl3, low2=10, bit2=sign */
    if (e == KORB_WORD(KORB_FLO_ZERO)) return 0;                            /* the lone non-zero double colliding with the +0.0 magic → heap-box */
    return (korb_value)e;
}
static inline double korb_flo2d(korb_value fv) {
    korb_word_t v = KORB_WORD(fv);
    if (v == KORB_WORD(KORB_FLO_ZERO)) return 0.0;
    korb_word_t b63 = v >> 63;
    union { double d; korb_word_t v; } t;
    korb_word_t x = (2u - b63) | (v & ~(korb_word_t)3u);
    t.v = (x >> 3) | (x << 61);                                            /* rotr3 */
    return t.d;
}

/* Falsy = nil (0) or false (4): clearing bit2 maps both to 0. */
#define KORB_TRUTHY(v)   ((KORB_WORD(v) & ~(korb_word_t)4u) != 0)

/* Heap pointer test — also the GC contract macro (singletons / fixnums /
 * symbols have non-zero low bits or are 0, so they never look like heap
 * pointers). */
#define AROH_IS_GC_OBJECT(v)  ((KORB_WORD(v) & 7u) == 0 && (v) != 0)   /* an immediate (the common argument) leaves at the first test */

/* -----------------------------------------------------------------------------
 * RESULT — 2-register return carrying korb_value + control state (v2_design §4.6).
 * No c->state / c->errinfo exist; a raised exception object travels in
 * RESULT.value.  The UNWRAP / CHECK propagation path contains no GC point,
 * so register transport is safe.
 * --------------------------------------------------------------------------- */
enum korb_state {
    KORB_NORMAL = 0,
    KORB_RETURN = 1,    /* `return` — caught at the method-call boundary */
    KORB_RAISE  = 2,    /* exception in .value — unwinds to a handler / main */
    KORB_NEXT   = 3,    /* `next` in a block — caught at the yield boundary */
    KORB_BREAK  = 4,    /* `break` — caught at the nearest loop / block-call boundary */
    KORB_RETRY  = 5,    /* `retry` in a rescue — re-runs the begin body (caught by node_begin) */
    KORB_THROW  = 6,    /* `throw tag, val` — unwinds (past rescue) to the matching `catch`; tag in c->throw_tag */
    KORB_REDO   = 7,    /* `redo` in a block/loop — re-runs the body with the same bindings */
};

typedef struct {
    korb_value     value;
    uintptr_t state;    /* enum korb_state */
} RESULT;

#define RESULT_OK(v)      ((RESULT){ (v), KORB_NORMAL })
#define RESULT_RETURN_(v) ((RESULT){ (v), KORB_RETURN })
#define RESULT_RAISE_(v)  ((RESULT){ (v), KORB_RAISE })
#define RESULT_NEXT_(v)   ((RESULT){ (v), KORB_NEXT })
#define RESULT_BREAK_(v)  ((RESULT){ (v), KORB_BREAK })
#define RESULT_RETRY_     ((RESULT){ KORB_NIL, KORB_RETRY })
#define RESULT_REDO_      ((RESULT){ KORB_NIL, KORB_REDO })

/* UNWRAP(expr): take the korb_value out of a RESULT expression, early-returning
 * the RESULT from the *caller* when non-NORMAL.  CHECK(expr): same but the
 * value is discarded.  Hand-spelling `RESULT chk = ...; if (...) return chk;`
 * is forbidden (v2_design §4.6). */
#define UNWRAP(r) ({ RESULT _r = (r); if (UNLIKELY(_r.state != KORB_NORMAL)) return _r; _r.value; })
#define CHECK(r) do { RESULT _r = (r); if (UNLIKELY(_r.state != KORB_NORMAL)) return _r; } while (0)

/* -----------------------------------------------------------------------------
 * korb_ref / korb_slice — rooted references (v2_design §5).
 * Generated from the value type name by the framework template.
 * --------------------------------------------------------------------------- */
#define ASTRO_REF_VALUE  korb_value
#define ASTRO_REF_TYPE   korb_ref
#define ASTRO_SLICE_TYPE korb_slice
#define ASTRO_REF_PREFIX KORB
#include "astro_ref_template.h"

/* SLOTS_PUSH(slots, v): store v at the cursor, advance the (local) cursor
 * by one, return a korb_ref to the now-rooted cell.  The cursor is a
 * value-passed local, so returning from the function auto-pops. */
#define SLOTS_PUSH(slots, v) (*(slots) = (v), KORB_REF_AT((slots)++))

/* -----------------------------------------------------------------------------
 * Heap objects.  All GC-managed objects embed AroObjectHeader first;
 * head.flags low bits carry the sample type tag.
 * --------------------------------------------------------------------------- */
enum korb_obj_type {
    KORB_OBJ_STRING      = 1,
    KORB_OBJ_EXCEPTION   = 2,
    KORB_OBJ_ARRAY       = 3,
    KORB_OBJ_VALUE_ARRAY = 4,   /* raw korb_value[] payload backing a KorbArray / KorbHash */
    KORB_OBJ_HASH        = 5,
    KORB_OBJ_RANGE       = 6,
    KORB_OBJ_OBJECT      = 7,   /* user object (incl. top-level `main`) */
    KORB_OBJ_CLASS       = 8,   /* user class */
    KORB_OBJ_FLOAT       = 9,   /* heap-boxed double */
    KORB_OBJ_STR_BUF     = 10,  /* raw char[] payload backing a (mutable) KorbString */
    KORB_OBJ_RATIONAL    = 11,  /* exact rational num/den (no GC edges) */
    KORB_OBJ_COMPLEX     = 12,  /* complex re + im*i (re/im are GC edges) */
    KORB_OBJ_ENUMERATOR  = 13,  /* eager Enumerator: materialized values + inspect desc */
    KORB_OBJ_SET         = 14,  /* Set: backed by an array of unique elements */
    KORB_OBJ_REGEXP      = 15,  /* Regexp: source string + flags (matching via astrogre .so) */
    KORB_OBJ_METHOD      = 16,  /* bound Method: receiver + method id (needs 5-bit tag) */
    KORB_OBJ_FIBER       = 17,  /* stackful coroutine (separate value/C stacks) */
    KORB_OBJ_ARITHSEQ    = 18,  /* Enumerator::ArithmeticSequence (step/% lazy seq) */
    KORB_OBJ_BIGNUM      = 19,  /* arbitrary-precision Integer (.class is Integer; no GC edges) */
    KORB_OBJ_ENV         = 20,  /* closure env: [prev|loc|vals], open(loc→slots)/closed(loc→vals) */
    KORB_OBJ_PROC        = 21,  /* Proc/lambda: iseq(immortal) + captured env + self */
    KORB_OBJ_MATCHDATA   = 22,  /* MatchData (whole-match substring; no captures) */
    KORB_OBJ_BINDING     = 23,  /* Binding: captured local scope (env) + self + name table */
    KORB_OBJ_THREAD      = 24,  /* green thread handle (rep is libc; docs/io_design.md) */
    KORB_OBJ_MUTEX       = 25,  /* Thread::Mutex (owner/waiters は libc thread rep へのポインタ; no GC edges) */
    KORB_OBJ_CONDVAR     = 26,  /* Thread::ConditionVariable (waiters のみ; no GC edges) */
};
/* `flags` is a dedicated 16-bit sample-owned field; low 5 bits = type tag
 * (1..16; widened from 4 bits to make room for KORB_OBJ_METHOD). */
#define KORB_OBJ_TYPE_MASK 0x1Fu
/* bit 5: not its type's plain class — a builtin's klass word holds a subclass or singleton, an object's klass is its
 * singleton, a class's is its metaclass.  The builtin fast paths test it with the type (one bit test). */
#define KORB_FL_HAS_KLASS  0x20u
/* bit 6: object has been frozen (koruby does not enforce immutability, but
 * tracks the bit so frozen? is accurate). */
#define KORB_FL_FROZEN     0x40u
/* bit 7 (Hash only): compare_by_identity — key lookup uses object identity (==)
 * instead of value equality. */
#define KORB_FL_CMP_BY_ID  0x80u
/* bit 7 (KORB_OBJ_OBJECT only): a C extension's T_DATA — a KorbCData (builtins/cext.c). */
#define KORB_FL_CDATA      0x80u
/* bit 8 (IO only): this is the init-time default $stdout/$stderr — output methods
 * take the fast direct-fwrite path while $stdout/$stderr still holds it. */
#define KORB_FL_DEFAULT_IO 0x100u
/* bit 8 (Range only): Range.allocate's result, not yet #initialize'd (cleared by it) — nil..nil alone can't tell. */
#define KORB_FL_RANGE_UNINIT 0x100u
/* bit 15 (avoids the STR_ENC field 0x7000 so strings can use it too): a
 * non-KorbObject (String/Array/Hash/Proc/...) carries @ivars in the vm generic-ivar
 * side table.  Cheap "has ivars?" gate before the linear scan. */
/* #object_id has been assigned and lives in the vm's oid side table.  Not on a
 * String: 0x2000 is inside KORB_STR_ENC_MASK there. */
#define KORB_FL_HAS_OID    0x2000u
#define KORB_FL_HAS_IVARS  0x8000u
/* bit 9 (Hash only): the lookup index is permanently disabled because a key
 * with ambiguous hash/equality (Float / heap object) was inserted — stay linear. */
/* bit 12 (Hash only — the 0x7000 field is the String encoding, which a Hash has
 * no use for): this Hash was written as keyword arguments at a call site, so the
 * callee binds it to keyword parameters.  A plain trailing Hash argument is
 * positional (Ruby 3 semantics). */
#define KORB_FL_KWARGS     0x1000u
/* bit 14 (Hash only — free for the same reason KWARGS is: the 0x7000 field is
 * the String encoding): the PERSISTENT ruby2_keywords mark, what
 * Hash.ruby2_keywords_hash? reports.  KWARGS above is a property of the call in
 * flight and is dropped the moment the Hash binds to a positional parameter;
 * this one rides on the object and is what makes a `*rest` element become
 * keywords again at a splat call site. */
#define KORB_FL_R2K        0x4000u
#define KORB_FL_HASH_NOINDEX 0x200u
/* bit 9 (String only — shares the bit with Hash's HASH_NOINDEX, which is never
 * examined here): the String is CHILLED (Ruby 3.4+).  A chilled String also has
 * KORB_FL_FROZEN set, so every existing mutation guard already stops on it; the
 * single choke point korb_raise_frozen then warns, clears both bits and lets the
 * mutation through instead of raising.  #frozen? reports false while it is set. */
#define KORB_FL_CHILLED    0x200u
/* bit 10 (String only — shares the bit with Array/Hash's JOIN_VISITING, which is
 * never set on a String): this chilled String came from Symbol#to_s rather than
 * from a literal, which only selects a different warning text.  It is always set
 * together with KORB_FL_CHILLED, so the mutation guards still test one bit.
 * NOTE the high bits are NOT free here: a String keeps its encoding in
 * KORB_STR_ENC_MASK (0x7000) *and* KORB_STR_ENC_HI_MASK (0x0180). */
#define KORB_FL_CHILLED_SYM 0x400u
/* FROZEN | CHILLED_SYM without CHILLED (a pair nothing else sets): a String temporarily locked by
 * IO::Buffer.for { } (CRuby's rb_str_locktmp).  The mutation guards' FROZEN test catches it; the raise
 * then says "temporarily locked", and #frozen? answers false. */
#define KORB_STR_TMPLOCKED_P(fl) (((fl) & (KORB_FL_FROZEN | KORB_FL_CHILLED | KORB_FL_CHILLED_SYM)) == (KORB_FL_FROZEN | KORB_FL_CHILLED_SYM))

/* EXPERIMENT ARYSHARE (Array only).  ARY_COW (CHILLED's bit, so the mutation guards' second test finds it): FROZEN is
 * only the guards' mark — the elements are lent to, or borrowed from, another Array, and the first write re-homes
 * them (korb_ary_unshare); #frozen? answers false.  ARY_VIEW: `items_priv` points into a payload another Array
 * made, and the first inline word holds that payload (the edge); VIEW without COW is the owner's own payload with
 * the front dropped by shift (ARYDEQUE). */
#define KORB_FL_ARY_COW    0x200u
#define KORB_FL_ARY_VIEW   0x80u
#define KORB_FL_ARY_KWEMPTY 0x4000u   /* a call's staged args Array whose `**h` was empty and dropped (node_ary_push_kw) */
/* bit 10 (Array, transient): array is on the current Array#join recursion path.
 * GC-safe cycle detection (survives moves) so join can dispatch element #to_s. */
#define KORB_FL_JOIN_VISITING 0x400u
/* bit 11 (transient): object is on the current Comparable#== path — breaks the
 * Comparable#== → #<=> → Object#<=> → #== recursion for a Comparable with no #<=>. */
#define KORB_FL_CMP_VISITING 0x800u
/* bit 12 (Array only — 0x1000 is Hash's KWARGS and part of String's encoding
 * field, and an Array has neither): this Array is the PACKED form of a
 * MULTI-value yield (`y.yield(a, b)`, each_with_index, with_object), so an
 * Enumerator re-spreads it when it feeds a block.  CRuby keeps the arity by
 * re-driving the source; koruby materializes, so the arity rides on the pair. */
#define KORB_FL_ENUM_MULTI 0x1000u
/* bits 12-14 (String only): the string's encoding, as a 3-bit index.  Header
 * flags survive GC (copied with the object), so this needs no GC support.  The
 * index drives every character-level operation (length / [] / each_char / …):
 *   0 UTF-8 (default)   1 US-ASCII   2 ASCII-8BIT   3..7 "other"
 * The three concrete encodings are handled directly; an "other" index names an
 * entry in vm->str_enc_names (an interned encoding name) and character-level ops
 * on it raise NotImplementedError until per-encoding hooks are filled in. */
#define KORB_STR_ENC_MASK   0x7000u
#define KORB_STR_ENC_SHIFT  12u
/* String only: bits 7-8 (KORB_FL_CMP_BY_ID / KORB_FL_DEFAULT_IO, which belong to
 * Hash and IO), bit 11 (KORB_FL_CMP_VISITING, never set on a String) and the top bit of
 * KorbString.capa_enc extend the index to 7 bits: CRuby's 100 named encodings fit. */
#define KORB_STR_ENC_HI_MASK 0x0180u
#define KORB_STR_ENC_HI2     0x0800u
#define KORB_STR_CAPA_ENCBIT 0x80000000u
/* bits 29-30 of capa_enc: the coderange (CRuby's ENC_CODERANGE), 0 = not known.  Cleared by every byte write
 * (korb_str_ptr_w), length change (korb_str_set_len) and encoding change; codeql/str_write_cr.ql holds the line. */
#define KORB_STR_CR_MASK     0x60000000u
#define KORB_STR_CR_UNKNOWN  0x00000000u
#define KORB_STR_CR_7BIT     0x20000000u
#define KORB_STR_CR_VALID    0x40000000u
#define KORB_STR_CR_BROKEN   0x60000000u
#define KORB_STR_CAPA_MAX    0x1fffffffu   /* 512 MiB: the top 3 bits are the encoding bit and the coderange */
#define KORB_STR_ENC_MAX    128u
#define KORB_ENC_UTF8       0u
#define KORB_ENC_USASCII    1u
#define KORB_ENC_BINARY     2u
#define KORB_ENC_OTHER_MIN  3u
#define KORB_ENC_NONASCII_MIN 112u   /* [112, 128): the ASCII-incompatible encodings (korb_enc_index_for_name), known without vm */
#define KORB_STR_ENC(v)     korb_str_enc_of((korb_value)(uintptr_t)KORB_SC(v))   /* v read once (korb_str_enc_of below KorbString) */
#define KORB_STR_ENC_SET(v, idx) do { AroObjectHeader *h__ = (AroObjectHeader *)(uintptr_t)KORB_SC(v); \
    const uint32_t i__ = (uint32_t)(idx); \
    const uint32_t cr__ = !(((const KorbString *)(uintptr_t)h__)->capa_enc & KORB_STR_CR_MASK) ? 0u   /* no mark (a fresh String): nothing to keep */ \
                        : korb_str_enc_of((korb_value)(uintptr_t)h__) == i__ ? 0u : KORB_STR_CR_MASK;   /* the same encoding keeps it */ \
    h__->flags = (uint16_t)((h__->flags & ~(KORB_STR_ENC_MASK | KORB_STR_ENC_HI_MASK | KORB_STR_ENC_HI2)) | \
                            ((i__ << KORB_STR_ENC_SHIFT) & KORB_STR_ENC_MASK) | \
                            ((i__ << 4) & KORB_STR_ENC_HI_MASK) | ((i__ << 6) & KORB_STR_ENC_HI2)); \
    KorbString *s__ = (KorbString *)(uintptr_t)h__; \
    s__->capa_enc = (s__->capa_enc & ~(KORB_STR_CAPA_ENCBIT | cr__)) | ((i__ << 25) & KORB_STR_CAPA_ENCBIT); } while (0)
/* the buffer capacity, without the encoding bit that shares the field */
#define KORB_STR_CAPA(s)        ((s)->capa_enc & KORB_STR_CAPA_MAX)
#define KORB_STR_CAPA_SET(s, n) ((s)->capa_enc = ((s)->capa_enc & (KORB_STR_CAPA_ENCBIT | KORB_STR_CR_MASK)) | ((uint32_t)(n) & KORB_STR_CAPA_MAX))
#define KORB_STR_CR(s)          ((s)->capa_enc & KORB_STR_CR_MASK)
#define KORB_STR_CR_SET(s, cr)  ((s)->capa_enc = ((s)->capa_enc & ~KORB_STR_CR_MASK) | (uint32_t)(cr))
/* single-byte encodings: 1 byte = 1 character.  US-ASCII / ASCII-8BIT always,
 * plus any "other" slot holding a single-byte encoding (Latin-1 family, KOI8,
 * Windows-125x, 8-bit code pages) — vm->str_enc_sb records which. */
#define KORB_ENC_SB(vm, idx)         ((idx) == KORB_ENC_USASCII || (idx) == KORB_ENC_BINARY || \
                                      ((idx) < KORB_STR_ENC_MAX && (vm)->str_enc_sb[(idx)] != 0))
/* character-level ops on this encoding need hooks koruby does not have yet */
#define KORB_ENC_NEEDS_HOOK(vm, idx) ((idx) >= KORB_ENC_OTHER_MIN && !KORB_ENC_SB(vm, idx))

/* growable byte buffer for a KorbString (header never moves on grow). */
typedef struct KorbStrBuf {
    AroObjectHeader head;        /* KORB_OBJ_STR_BUF */
    char data_priv[];                 /* capa + 1 bytes, NUL-terminated; no GC edges */
} KorbStrBuf;

typedef struct KorbString {
    AroObjectHeader head;
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t len;                /* byte length */
    uint32_t capa_enc;           /* buffer capacity (excl. NUL; KORB_STR_CAPA) | the encoding index's top bit */
    KorbStrBuf *ARO_GC_EDGE buf; /* separately-alloc'd so <<,[]= can grow in place, or the String itself (bytes inline) */
} KorbString;
static inline uint32_t korb_str_enc_of(const korb_value v) {
    const KorbString *const s = (const KorbString *)(uintptr_t)v;
    const uint32_t fl = s->head.flags;
    return ((fl & KORB_STR_ENC_MASK) >> KORB_STR_ENC_SHIFT) | ((fl & KORB_STR_ENC_HI_MASK) >> 4) | ((fl & KORB_STR_ENC_HI2) >> 6) |
           ((s->capa_enc & KORB_STR_CAPA_ENCBIT) >> 25);
}
/* A String of up to this many bytes keeps them in the object (CRuby's embedded RString): one allocation. */
#define KORB_STR_EMBED_MAX 39u
/* the bytes' offset in the object `buf` points at (a String's payload is padded to match): no test to read them */
#define KORB_STR_DATA_OFF sizeof(KorbString)

/* heap-boxed double (no GC edges). */
typedef struct KorbFloat {
    AroObjectHeader head;            /* KORB_OBJ_FLOAT */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    double val;
} KorbFloat;

/* exact rational (always reduced, den > 0; no GC edges). */
typedef struct KorbRational {
    AroObjectHeader head;            /* KORB_OBJ_RATIONAL */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE num, den;      /* Integer (Fixnum or Bignum); den > 0, reduced */
} KorbRational;

/* complex number re + im*i; components are arbitrary numerics (GC edges). */
typedef struct KorbComplex {
    AroObjectHeader head;            /* KORB_OBJ_COMPLEX */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE re, im;
} KorbComplex;

/* eager Enumerator: `values` is the fully materialized array of yielded items;
 * `desc` is the inspect string (or nil); `cursor` drives next/peek. */
typedef struct KorbEnumerator {
    AroObjectHeader head;            /* KORB_OBJ_ENUMERATOR */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t cursor;
    uint8_t  mode;                   /* the source kind: 0 values materialized, 1 Array/Range, 2 cycle, 3 generator proc */
    uint8_t  op;                     /* eager reduce when finally given a block: 0 map/each, 1 select, 2 reject,
                                      * 3 flat_map, 4 find, 5 map, 6 each-like (returns `source` = the receiver) */
    uint8_t  size_inf : 1;           /* 1 → #size is Float::INFINITY (can't be stored in the immediate `size` slot) */
    uint8_t  size_unknown : 1;       /* 1 → #size is nil even though `values` is materialized (String#gsub's enumerator) */
    uint8_t  lazy : 1;               /* 1 → an Enumerator::Lazy over any source kind (orthogonal to `mode`) */
    uint8_t  live : 1;               /* 1 → korb_enum_live's to_enum over a builtin: C may run the builtin itself (korb_enum_live_src) */
    korb_value ARO_GC_EDGE values;
    korb_value ARO_GC_EDGE desc;
    korb_value ARO_GC_EDGE source;        /* lazy/cycle: the underlying Array/Range */
    korb_value ARO_GC_EDGE ops;           /* lazy: Array of [op_sym, block_proc] pairs */
    korb_value size;                      /* known #size (Fixnum) or nil/0 (unknown); immediate → not a GC edge */
    korb_value ARO_GC_EDGE size_proc;     /* generator: a callable #size (Enumerator.new(->{…}){…}); nil otherwise */
} KorbEnumerator;

/* Enumerator::ArithmeticSequence — a lazy step/% sequence.  `recv` is the begin
 * (Numeric) or the source Range; `a0`/`a1` are the literal call args (reproduced
 * by inspect); `nargs` 0..2; `is_pct` selects the `%` vs `step` method name. */
typedef struct KorbArithSeq {
    AroObjectHeader head;            /* KORB_OBJ_ARITHSEQ */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint8_t nargs;
    uint8_t is_pct;                  /* bit 0: `%`; KORB_ASEQ_KW_*: what Integer#step was handed as keywords */
    korb_value ARO_GC_EDGE recv;
    korb_value ARO_GC_EDGE a0;
    korb_value ARO_GC_EDGE a1;
} KorbArithSeq;
#define KORB_ASEQ_KW_TO     2u   /* a0 came as to: */
#define KORB_ASEQ_KW_BY     4u   /* a1 came as by: */
#define KORB_ASEQ_KW_BYTO   8u   /* by: was written before to: */
#define KORB_ASEQ_POS_SHIFT 4    /* the positional count (0..2) when a keyword was given */

/* Arbitrary-precision Integer.  .class reports Integer (CRuby-unified).  The
 * payload type belongs to the backend (bignum_backend.h); with GMP the limbs are
 * external malloc — a moving GC copies this struct (limb pointer stays valid).
 * Collected bignums release the payload via AROH_FINALIZE, and its bytes are
 * tracked as GC external pressure so the GC fires on bignum-heavy load. */
typedef struct KorbBignum {
    AroObjectHeader head;            /* KORB_OBJ_BIGNUM */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_mp_t z;                     /* backend-owned payload */
} KorbBignum;

/* Set: a thin wrapper over an array of unique elements (dedup by korb_value_eq). */
typedef struct KorbSet {
    AroObjectHeader head;            /* KORB_OBJ_SET */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE elems;         /* KorbArray of unique members */
    korb_value ARO_GC_EDGE tbl;           /* KorbHash member → true, same order as elems (CRuby's buckets) */
    uint8_t by_identity;             /* compare_by_identity: members compared by object identity */
    uint8_t iter_lev;                /* inside #each (saturating): adding a new member is a RuntimeError (CRuby) */
} KorbSet;

typedef struct KorbRegexp {
    AroObjectHeader head;            /* KORB_OBJ_REGEXP */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE source;        /* the pattern as a String */
    uint8_t ci;                      /* case-insensitive flag (== flags & 4) */
    uint32_t flags;                  /* prism regex flags (IGNORE_CASE=4/EXTENDED=8/MULTI_LINE=16) */
    /* Regexp.new(src, timeout:) — nil when unset; its matches run under it
     * instead of Regexp.timeout (korb_re_run). */
    korb_value ARO_GC_EDGE timeout;
    korb_value ARO_GC_EDGE to_s;          /* #to_s's String, kept (a pattern never changes; each call returns a copy), 0 / nil = not yet */
    uint32_t rslot, rgen, rflags;    /* the engine's handle for (source, rflags): run without re-hashing the source; rvalid = set */
    uint8_t rvalid;
    korb_value ARO_GC_EDGE ss_g;     /* EXPERIMENT SSCAN: StringScanner's \G form of this pattern, 0 = not known */
} KorbRegexp;
/* the flag bits that take part in Regexp identity (bit 7 is the "source is
 * already the literal's encoding" marker, not part of ==) */
#define KORB_RE_ID_FLAGS(f) ((f) & ~(128u | KORB_RE_DERIVED))

/* MatchData: the subject, the source Regexp, and per-group byte spans.
 * `offsets` is a KorbArray of Integers [b0,e0,b1,e1,...] (byte offsets into
 * `subject`, -1 for a group that did not participate). */
typedef struct KorbMatchData {
    AroObjectHeader head;            /* KORB_OBJ_MATCHDATA */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE subject;       /* the string that was matched against */
    korb_value ARO_GC_EDGE regexp;        /* the source Regexp (or nil) */
    korb_value ARO_GC_EDGE offsets;       /* KorbArray of Integer byte offsets, 2*(n_groups+1) */
    korb_value ARO_GC_EDGE sbuf;          /* the subject's buffer at the match (marked KORB_FL_SBUF_MD); 0: the bytes follow */
    uint32_t slen;                        /* the subject's length at the match */
    uint32_t pad_;
} KorbMatchData;
/* a STR_BUF a MatchData reads (FROZEN's bit: an inline String reaching a mutation guard has it clear) */
#define KORB_FL_SBUF_MD KORB_FL_FROZEN

/* Binding: a captured local scope.  `env` is the frame's closure env (open →
 * live slots, or closed → heap vals after the frame returned), `self` the
 * captured receiver, `names` an immortal NODE carrying the (name_sym, index)
 * table for that scope.  KORB_OBJ_BINDING. */
typedef struct KorbBinding {
    AroObjectHeader head;            /* KORB_OBJ_BINDING */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE env;           /* KorbEnv (open → live slots, closed → heap vals) */
    korb_value ARO_GC_EDGE self;          /* captured self */
    korb_value ARO_GC_EDGE extra;         /* Hash {sym=>val} of locals added after capture (nil until used) */
    korb_value ARO_GC_EDGE cref;          /* the lexical class/module the binding was taken in (nil at top level).
                                      * `eval(str)` lowers to eval(str, <hidden binding>), so this is what
                                      * makes `def` / `class` / a constant inside the eval'd string land in
                                      * the enclosing class instead of at top level. */
    korb_value ARO_GC_EDGE refine_set;    /* the refinements active where it was taken (`using` scope): an eval
                                      * through it sees them; nil = none */
    korb_value ARO_GC_EDGE outer_cref;    /* taken in a class_eval(String): the caller's cref, which CRuby's cref
                                      * chain still holds under the receiver — a later eval searches it too */
    korb_value ARO_GC_EDGE definee;       /* taken in a block an instance_exec / class_exec runs: where a `def` of an
                                      * eval through it lands (that frame's cref in CRuby); 0 = none */
    korb_value ARO_GC_EDGE cvar;          /* taken where an instance_eval / instance_exec set @@'s class (c->cvar_cref): an eval
                                      * through it reads @@ there too; 0 = none */
    const uint32_t *name_syms;       /* immortal: name_syms[i] = sym of local at env index i */
    uint32_t name_cnt;
    const struct Node *src_node;     /* immortal: the `binding` call node (for #source_location); NULL if unknown */
    uint32_t src_file, src_line;     /* the same position when there is no node: `Kernel.binding` / `send(:binding)`
                                      * reach the C builtin, whose caller frame is the only record of the site */
    uint32_t method_mid;             /* the method this binding was taken in, resolved at capture (an eval'd
                                      * `__method__` answers it); 0 at top level */
    const uint32_t *nest;            /* immortal: the lexical nesting at the `binding` call (node_nesting's form); NULL = unknown */
    uint32_t nest_cnt;
} KorbBinding;

/* bound Method object (obj.method(:sym)): receiver + interned method id. */
typedef struct KorbMethod {
    AroObjectHeader head;            /* KORB_OBJ_METHOD */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    korb_value ARO_GC_EDGE recv;          /* bound: the receiver; unbound: the owner class */
    korb_value ARO_GC_EDGE owner;         /* the class to invoke from (fixed, not virtual); nil = virtual re-dispatch by mid */
    struct korb_method *entry;       /* the definition this Method was pinned to at capture (immortal, never
                                      * moved/freed); NULL = none was found.  Not a GC edge. */
    uint32_t mid;                    /* interned method name */
    uint8_t  unbound;                /* 1 = UnboundMethod (recv holds the owner class) */
    uint8_t  missing;                /* 1 = name has no definition; respond_to_missing? vouched for it,
                                      * so #call always routes through method_missing (CRuby mnew_missing) */
    uint8_t  default_new;            /* `new` on a class: a dispatch special case with no table entry, so
                                      * #call must run the default allocator even if `def self.new` came later */
    uint8_t  from_super;             /* made by #super_method or #bind: #inspect names the class it was found in */
    uint16_t mro_pos;                /* #super_method: 1 + where in the walked class's MRO the owner was met (a module
                                      * prepended twice is there twice; 0 = search by owner) */
    uint32_t occ_ser;                /* the serial of the owner's occurrence (iclass) it was found at, 0 = unknown: a later mix moves mro_pos */
} KorbMethod;

/* Closure env (one captured scope activation), materialized when a Proc escapes
 * (docs/v2_blocks_design.md).  open: the defining frame is still live; `loc`
 * points at the frame's slots locals base and outer reads/writes go straight to
 * the live slots (shared with the frame's own direct writes — correct mutation).
 * closed: the frame has returned; values were copied into `vals` (a separate
 * KORB_OBJ_VALUE_ARRAY, the codebase pattern — no self-pointer to fix up) and
 * access goes through it.  `loc` is not a GC edge (open=slots root; unused when
 * closed); `vals` is the only forwarded edge (closed only). */
typedef struct KorbEnv {
    AroObjectHeader head;            /* KORB_OBJ_ENV */
    korb_value ARO_GC_EDGE prev;          /* parent env handle (tagged KorbEnv* or tagged slots*, 0=top) */
    korb_value ARO_GC_EDGE vals;          /* closed: KORB_OBJ_VALUE_ARRAY of the captured locals; 0 when open */
    korb_value *loc;                      /* open: frame slots locals base; unused when closed */
    korb_value id;                        /* the captured frame's identity cell (tagged KORB_FID_*, never a bare
                                      * pointer → not a GC edge).  A backtrace names the owner of a block
                                      * whose defining frame has already returned through this. */
    const void *home;                /* the method (struct korb_method *) this scope's code was written in,
                                      * recorded while the chain is live: a later walk must not follow a raw
                                      * link into a returned frame.  NULL = unknown / not in a method. */
    korb_value ARO_GC_EDGE blk;           /* the method activation's own block, reified as a Proc when a closure
                                      * over this scope yields: the trio lives at the frame top, outside the
                                      * captured locals, so `closed` would otherwise lose it.  0 = never
                                      * needed, nil = the activation was handed no block. */
    uint32_t n;                      /* number of locals captured */
    uint8_t  closed;                 /* 0 = open (use loc), 1 = closed (use vals) */
} KorbEnv;

/* Proc / lambda: an immortal body descriptor (node_entry) + the captured env +
 * the captured self.  KORB_OBJ_PROC. */
/* KorbProc.builtin_params of a builtin iterator's block (rb_lambda_call / rb_block_call2): low 5 bits = required args,
 * REST: takes any number more, PAIR: Hash#each yields it key and value (IFUNC_YIELD_OPTIMIZABLE) */
enum { KORB_BPARAMS_ITER = 0x80, KORB_BPARAMS_REST = 0x40, KORB_BPARAMS_PAIR = 0x20, KORB_BPARAMS_REQ = 0x1f };
typedef struct KorbProc {
    AroObjectHeader head;            /* KORB_OBJ_PROC */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    struct Node *iseq;               /* block node_entry (immortal; not scanned); NULL for a symbol proc */
    korb_value ARO_GC_EDGE env;           /* captured env handle (KorbEnv* tagged) or 0 */
    korb_value ARO_GC_EDGE self;          /* captured lexical self */
    korb_value ARO_GC_EDGE refine_set;    /* the refinement activation set this proc's body runs under (same shape
                                      * as CTX.refinements): captured lexically at creation, or handed over by
                                      * Proc#refined.  KORB_NIL = none. */
    korb_value ARO_GC_EDGE meth;          /* Method#to_proc: the Method (its captured definition), else 0 */
    korb_value ARO_GC_EDGE eval_cref, eval_outer_cref;   /* written in an instance_eval/class_eval(String): its crefs, else 0 */
    uint32_t sym_mid;                /* Symbol#to_proc: send this mid to arg0 (iseq==NULL) */
    uint8_t  is_lambda;              /* lambda semantics (strict arity, return-from-proc) */
    uint8_t  refined_copy;           /* refine_set came from Proc#refined, not from the defining scope */
    uint8_t  ruby2_kw;               /* Proc#ruby2_keywords — same meaning as korb_method.ruby2_kw */
    uint8_t  brk_orphan;             /* made by `proc { }` / Proc.new: its `break` target (that call) is gone */
    uint8_t  builtin_params;         /* 1: Proc#parameters is [[:rest]], 2: [[:req]] (a builtin's, e.g. a composed Proc / Hash#to_proc); 0: from the body;
                                      * KORB_BPARAMS_ITER | bits: the block a builtin iterator hands to #each (CRuby's ifunc arity) */
    uint8_t  brk_own;                /* made by a method's `&b`: brk_ctx names the thread / fiber its `break` target runs on */
    uintptr_t brk_ctx;
    const korb_value *brk_base;           /* …and brk_base / brk_id that method's frame: the break is orphaned once it is gone */
    korb_value brk_id;
} KorbProc;

/* Fiber: a stackful coroutine.  The moving GC object is a thin handle; all
 * mutable state + GC roots live in a libc-malloc'd (stable) KorbFiberRep, so
 * the VM's C-side fiber pointers never dangle when the handle moves. */
/* A running Binding#eval / eval(str, b) frame: a nested eval on the same Binding syncs the frame's own locals
 * (they live in the frame, not the Binding, while the string runs).  Linked through the C stack, per fiber. */
struct korb_eval_act {
    struct korb_eval_act *prev;
    const korb_value *bind_slot;     /* rooted slot holding the Binding */
    korb_value *fb;                  /* the eval frame's locals */
    const uint32_t *nsyms;           /* their names */
    uint32_t ncnt;
    bool env_mode;                   /* the Binding has an env: every own local lives in `extra` */
};
/* A switched-out green thread's / fiber's own scope save stacks (CTX refine_saved /
 * cref_saved / bref_saved, and the `$!` stack).  Each returns from its scopes in its own order, so they
 * cannot share one stack: a switch exchanges them with CTX. */
struct korb_scope_stacks {
    korb_value *refine_saved; uint32_t refine_n, refine_cap;
    korb_value *cref_saved;   uint32_t cref_n, cref_cap;
    korb_value *bref_saved;   uint32_t bref_n, bref_cap;
    const korb_value **bref_base;
    korb_value *bref_ll;
    korb_value *errinfo;      uint32_t errinfo_n, errinfo_cap;
    /* the current cref state (what korb_cref_push saves): a fiber that yields
     * inside class_eval must not leave its definee to the resumer */
    korb_value def_definee, cvar_cref, eval_cref, eval_outer_cref, kwargs_park, exec_blk;
    const struct korb_method *dm_entry;   /* the running define_method'd method (`super` in its body) */
    struct korb_eval_act *eval_act;
};

/* The flip-flop states of a thread / fiber whose start block's home method env is the one a flip-flop belongs
 * to (CRuby: ec->root_lep / root_svar).  proc_p names the start Proc's field (the GC keeps it current). */
struct korb_ffc {
    const korb_value *proc_p;
    uint8_t *bits;                        /* one byte per flip-flop slot index, grown on demand (no GC values) */
    uint32_t n;
};
typedef struct KorbFiberRep {
    uint64_t fid;                         /* never reused (vm->fiber_serial): a Mutex names its owner fiber by it, not by the reusable rep address */
    struct korb_ffc ff;
    uint32_t mask_gen, resumer_mask_gen;   /* vm->sigmask_gen when this fiber / its resumer switched out */
    korb_value transfer;                  /* value passed across resume/yield (root) */
    korb_value captured_self;             /* the block's lexical self (root) */
    korb_value fibobj;                    /* the Fiber object owning this rep (root) — Fiber.current */
    korb_value storage;                   /* Fiber#storage: fiber-local Hash (root; nil until used) */
    korb_value tls;                       /* Thread#[] storage — CRuby's "thread locals" are FIBER-local (root; nil until used) */
    korb_value *vslots;                   /* fiber value-stack base (fixed mmap) */
    korb_value *vslots_top;               /* saved scan top while suspended */
    korb_value *vslots_limit;
    korb_value *vslots_hw;                /* saved high-water while suspended */
    korb_value vcfunc_link;               /* saved c->cfunc_link — it names a frame INSIDE this fiber's own
                                      * slot stack, so it must travel with it */
    const korb_value *vcarry_base;        /* saved c->carry_base — same reason (a staged link into this
                                      * fiber's stack); the line bits travel with it */
    uint32_t vcarry_line_bits;
    korb_value *def_env;                  /* unused (NULL): the body runs through `proc` */
    struct Node *body;               /* block entry (node_entry, immortal): #inspect's location, blocking? */
    korb_value proc;                      /* the block as a Proc (root): its env is closed, so the fiber can run
                                      * after the creating method returned */
    void  *uctx;                     /* ucontext_t * (fiber's saved context) */
    void  *resume_uctx;              /* ucontext_t * to switch back to on yield (korb_fctx: the resumer's saved rsp cell) */
    void  *fsp;                      /* korb_fctx: its saved rsp while it is not running */
    void  *cstack;                   /* malloc'd native stack for the fiber */
    struct korb_scope_stacks ss;     /* its scope save stacks while it is not running */
    korb_value tilde;                     /* its `$~` while it is not running (root; nil at start) */
    struct korb_gen_sink *gen_sink;  /* its generator-sink chain while it is not running (NULL at start) */
    struct korb_cext_frame *cext_top; struct korb_cext_jmp *cext_jmp;   /* its C-extension frames / unwind points, likewise */
    uint8_t fstate;                  /* 0 created, 1 running, 2 suspended, 3 done */
    uint8_t raised;                  /* block raised → resume re-raises transfer */
    uint8_t pending_raise;           /* Fiber#raise: yield raises transfer instead of returning it */
    uint8_t transferred;             /* entered via #transfer — #resume is then a FiberError */
    uint8_t start_splat;             /* the first resume passed several values (`transfer` is their Array); 2 = none */
    uint8_t killing;                 /* Fiber#kill: unwind the fiber at its suspension point */
    uint8_t killed;                  /* Fiber#kill was called once (a second call returns false) */
    uint8_t blocking;                /* Fiber.new(blocking: true) — #blocking? and Fiber.blocking? */
    uint8_t init_done;               /* Fiber#initialize ran (a plain Fiber.new counts): a second one is "cannot initialize twice" */
    uint8_t fork_root;               /* a fork's child was made in it: it is that process's root, its end ends the process */
    uint8_t gc_seen;                 /* this GC reached its Fiber object and went through its edges (korb_fiber_ephemerons) */
    uint32_t loc_fsym, loc_line;     /* a finished fiber's block position (its body pointer is gone) */
    struct KorbFiberRep *link;       /* vm fiber list (stable ptrs) */
    struct KorbFiberRep *resumer;    /* the fiber below it on the C stack while it runs (NULL = the root) */
    struct korb_thread *owner;       /* creating green thread — resume from another is a FiberError */
} KorbFiberRep;

typedef struct KorbFiber {
    AroObjectHeader head;            /* KORB_OBJ_FIBER (no GC edges; rep is libc) */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    struct KorbFiberRep *rep;
} KorbFiber;

/* korb_thread — a Ruby Thread (green thread; docs/io_design.md).  Phase 1:
 * native 1 本 + M green threads、切替は blocking 点のみ (協調)。全 mutable 状態と
 * GC roots はこの libc-stable な rep に置き、vm->thread_list 経由で scan する。
 * KorbThread heap object は薄い可動 handle。 */
struct korb_blop;                    /* blop 層 (M2) — fwd */
enum korb_thread_state { KORB_TH_READY = 0, KORB_TH_RUNNING, KORB_TH_PENDED, KORB_TH_DEAD };
struct korb_thread {
    struct korb_ffc ff;
    uint32_t mask_gen;               /* vm->sigmask_gen when it switched out (its saved uc_sigmask's age) */
    /* GC roots (AROH_VISIT_ROOTS が thread_list 経由で visit) */
    korb_value thval;                     /* KorbThread handle (movable) */
    korb_value args;                      /* Thread.new の引数 Array (起動後 nil) */
    korb_value blk;                       /* body の Proc (escape-safe に env を close 済) —
                                        生 def_env 保持は作成フレームが thread 実行前に
                                        死ぬパターン (n.times { Thread.new{…} }) で壊れる */
    korb_value ractor;                    /* owning Ractor (nil: main); its $stdin/$stdout/$stderr are swapped in on a cross-Ractor switch */
    korb_value result;                    /* body の戻り値 (#join / #value) */
    korb_value exc;                       /* thread を殺した例外 (raised=1 のとき) */
    korb_value tls;                       /* fiber-local storage Hash (#[] / #[]=) */
    korb_value tvars;                     /* thread_variable_get/set の Hash (tls とは別空間; CRuby 準拠) */
    korb_value tl_gv[3];                  /* $_ / $? / $~ while the thread is switched out (they are thread-local) */
    korb_value name;                      /* Thread#name */
    korb_value pending_ints;              /* pending interrupt queue (M3) */
    korb_value tgroup;                    /* ThreadGroup (NIL = Default; 生成時に親から継承) */
    /* stacks / context */
    korb_value *vslots;                   /* 自分の value stack base (main: main slots) */
    korb_value *vslots_limit;
    korb_value *saved_main_hw;       /* suspended inside a fiber: vm->main_slots_hw of the root stack it parked */
    korb_value *saved_base, *saved_top, *saved_hw;   /* suspend 中の c->slots tuple (fiber 内なら root stack の範囲) */
    const char *saved_cstack_limit;
    struct KorbFiberRep *saved_fiber;   /* fiber の中で suspend した: 再開時に running_fiber へ戻す (stack tuple は fiber 側) */
    struct KorbFiberRep *root_fiber;    /* この thread の root fiber 代役 (Fiber.current / storage; 遅延生成) */
    korb_value int_masks;                 /* handle_interrupt のマスク列 [klass, sym, ..., n] (root; nil まで未使用) */
    korb_value saved_cfunc_link;          /* c->cfunc_link while suspended: it names a frame in THIS thread's
                                      * slot stack, so leaving it loaded across a switch would let a
                                      * backtrace walk into another thread's frames */
    const korb_value *saved_carry_base;   /* c->carry_base while suspended — same reason: a staged link names
                                      * a frame in THIS thread's stack */
    uint32_t saved_carry_line_bits;
    struct korb_scope_stacks ss;     /* its scope save stacks while it is switched out */
    void  *uctx;                     /* ucontext_t* */
    void  *fsp;                      /* korb_fctx_switch (fiber.c): its saved rsp while switched out */
    void  *cstack;                   /* malloc native stack (NULL = main/process stack) */
    /* scheduling */
    uint8_t state;                   /* enum korb_thread_state */
    uint8_t started;                 /* trampoline が走るまで 0 */
    uint8_t ended;                   /* KORB_THREAD_REP_ENDED */
    uint8_t raised;                  /* body が例外で終了 */
    uint8_t roe;                     /* Thread#report_on_exception (default 1) */
    uint8_t fork_root;               /* a fork's child was made in it: that process's main, its end ends the process */
    uint8_t fork_orphan;             /* stopped by a fork in the child: dead, but closures may still read its frames */
    uint8_t aoe;                     /* Thread#abort_on_exception (死時に main へ例外転送) */
    uint8_t defer_ints;              /* >0 = handle_interrupt(:never) 区間 (配送延期) */
    uint8_t aborting;                /* #kill 配送済みで ensure を走行中 (#status "aborting") */
    uint8_t park_timed;              /* join(timeout) で park 中: #inspect は sleep_forever でなく sleep */
    uint8_t in_trap;                 /* >0 = Signal.trap のハンドラを実行中 (Mutex#lock は ThreadError) */
    uint8_t sig_delivering;          /* Signal.__deliver を走行中 (ハンドラの外では Thread#raise を配らない) */
    const char *waiting_feature;     /* require 待ち: 対象 feature の abspath (待機側の
                                        stack 上バッファ; PENDED の間だけ有効)。 */
    const char *blocked_in;          /* C-level cooperative wait の label ("require" 等)。
                                        NULL 以外の間は #stop? が true になり、#backtrace に
                                        `in '<label>'` フレームが 1 枚見える (busy-yield でも
                                        観測上は blocked として振る舞う)。 */
    int     priority;                /* Thread#priority (保持のみ; scheduler は無視) */
    uint32_t mutex_held;             /* Mutexes naming this rep as owner: it is not freed while one may read it (korb_mutex_owner) */
    struct korb_thread *rq_next;     /* run queue link (READY FIFO) */
    struct korb_thread *next;        /* vm->thread_list link (全 rep; 終わった rep は korb_thread_weak_walk が外す) */
    struct korb_thread *joiners;     /* 自分の死を #join で待つ thread 群 */
    struct korb_thread *join_next;
    struct korb_blop *blop;          /* PENDED 中に待っている blop (M2)、他は NULL */
    struct korb_cext_frame *saved_cext_top;   /* C 拡張のフレームと unwind 先 (CTX のものを suspend 中に退避) */
    struct korb_cext_jmp   *saved_cext_jmp;
};

/* its body ran to the end or it was killed before it started (not one a fork stopped): its rep is no root any
 * more, the Thread object holds its fields */
#define KORB_THREAD_REP_ENDED(t) ((t)->ended && !(t)->fork_orphan)
#define KORB_THREAD_GONE ((struct korb_thread *)(uintptr_t)8)   /* an owner whose rep was freed: compared, never read */
typedef struct KorbThread {
    AroObjectHeader head;            /* KORB_OBJ_THREAD (no GC edges; rep is libc) */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    struct korb_thread *rep;
} KorbThread;

/* Mutex / ConditionVariable — 純 green-thread プリミティブ (OS lock 不要)。
 * owner / waiters は libc-stable な korb_thread rep へのポインタなので GC edge
 * なし (payload が動いてもポインタ値ごと写るだけ)。待ち行列のリンクは
 * korb_thread.join_next を流用 (thread は同時に 1 つしか待てない)。 */
typedef struct KorbMutex {
    AroObjectHeader head;            /* KORB_OBJ_MUTEX */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    struct korb_thread *owner;       /* NULL = unlocked */
    uint64_t owner_fid;              /* KorbFiberRep.fid of the fiber of `owner` holding it (never reused): Ruby 3.0+ locks per fiber */
    struct korb_thread *wq_head, *wq_tail;
} KorbMutex;

typedef struct KorbCondVar {
    AroObjectHeader head;            /* KORB_OBJ_CONDVAR */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    struct korb_thread *wq_head, *wq_tail;
} KorbCondVar;

typedef struct KorbException {
    AroObjectHeader head;
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t etype;          /* enum korb_etype (korb_runtime.c) */
    uint32_t line;           /* current unwind line (raise site, then each
                              * call site as the unwind passes it) */
    korb_value ARO_GC_EDGE msg;   /* KorbString | nil */
    korb_value ARO_GC_EDGE exc_class;  /* user exception Class (raise MyError) | nil → builtin etype class */
    korb_value ARO_GC_EDGE cause; /* the in-flight exception ($!) at raise time, or nil */
    korb_value ARO_GC_EDGE ivars; /* instance variables side-hash {sym→val} | nil (custom Exception subclass data) */
    korb_value ARO_GC_EDGE backtrace; /* Array<String> captured when first rescued/set, or nil (never raised) */
    uint8_t bt_user;         /* 1 = #backtrace came from set_backtrace, so there are no real
                              * positions behind it and #backtrace_locations stays nil (CRuby)
                              * 2 = an overriding #backtrace answered (non-nil or raised) at the raise: no positions either */
    uint8_t raise_traced;    /* 1 = its :raise event fired (a C method passing it on does not fire it again) */
} KorbException;

/* Array: a header + its korb_value[] elements.  A small array keeps them in the object itself, after
 * `items_priv` (CRuby's embedded RArray: one allocation); one that outgrows that capacity — or was made
 * bigger — has a separately-allocated growable payload, so push can grow it without moving the KorbArray.
 * Either way the elements start KORB_ARY_DATA_OFF bytes into the object `items_priv` points at (the array
 * itself, or the payload, which is padded to match), so reading them takes no test.  Reach the elements
 * only through korb_ary_ptr and the write-barrier holder through korb_ary_owner. */
typedef struct KorbArrayItems {
    AroObjectHeader head;            /* KORB_OBJ_VALUE_ARRAY */
    korb_value ARO_GC_EDGE data_priv[];   /* private: reach only via korb_items_data() */
} KorbArrayItems;

typedef struct KorbArray {
    AroObjectHeader head;            /* KORB_OBJ_ARRAY */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t len, capa;
    KorbArrayItems *ARO_GC_EDGE items_priv;   /* the payload, or the array itself (an ordinary edge to a live object) */
} KorbArray;
#define KORB_ARY_DATA_OFF   sizeof(KorbArray)   /* the elements' offset in the object items_priv points at */
#define KORB_ARY_EMBED_MAX  6u       /* largest capacity made inline (a 64-byte object) */
#define KORB_ARY_EMBED_MIN  3u       /* inline room given to a smaller one (a 40-byte object, as CRuby's) */

/* Hash: header + a growable korb_value[] payload of [k0,v0,k1,v1,...] pairs, kept in
 * insertion order (Ruby semantics).  Lookup is a linear scan — fine for the
 * small hashes the corpus exercises; a real table can replace the storage
 * later without changing the object shape. */
typedef struct KorbHash {
    AroObjectHeader head;            /* KORB_OBJ_HASH */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t len, capa;              /* pair count / pair capacity */
    KorbArrayItems *ARO_GC_EDGE items_priv;  /* 2*capa korb_values: the payload, or the Hash itself (pairs inline) */
    uint32_t off;                    /* pairs shifted off the front (O(1) #shift); `index` holds positions from the base */
    uint32_t iter_lev;               /* block iterations running over it: adding a key is a RuntimeError (CRuby) */
    korb_value ARO_GC_EDGE default_val;   /* [] miss result (nil unless set) */
    korb_value ARO_GC_EDGE default_proc;  /* Hash.new { |h,k| } block (nil unless set); called on [] miss */
    /* O(1) lookup index for large hashes: open-addressing table of pair indices
     * (slot = off + pair_idx + 1; 0 = empty), a raw KORB_OBJ_STR_BUF of uint32.  NULL
     * for small hashes (linear scan is faster) or when KORB_FL_HASH_NOINDEX is
     * set (a key whose value-equality is ambiguous to hash, e.g. Float/heap). */
    KorbStrBuf *ARO_GC_EDGE index;
    uint32_t idx_mask;               /* index capacity - 1 (0 = no index) */
    uint32_t id_mask;                /* compare_by_identity: the same `index` bucketed by address (idx_mask stays 0) */
    /* Insertion-time #hash of each pair's key (uint64, 0 = not recorded), a raw
     * KORB_OBJ_STR_BUF.  Only keys whose equality Ruby owns record one; it lets
     * a lookup skip a pair whose key hashed differently when it was stored,
     * which is how CRuby loses an entry whose key was mutated after insertion
     * (rubocop's --auto-gen-config depends on exactly that).  Usable only while
     * khint_len == len; any structural mutation drops the buffer. */
    KorbStrBuf *ARO_GC_EDGE khints;
    uint32_t khint_len, khint_capa;
    /* Open-addressing index over khints (pair_idx + 1; 0 = empty) for keys whose
     * equality Ruby owns — the dispatching lookup probes it instead of scanning.
     * Valid only while every pair has a recorded hint (kidx_mask != 0). */
    KorbStrBuf *ARO_GC_EDGE kindex;
    uint32_t kidx_mask;
} KorbHash;
/* Drop the lookup index — call after any structural mutation that removes or
 * reorders pairs (delete/shift/clear/reject!) so pair indices can't go stale.
 * korb_hash_find falls back to linear; the next insert past the threshold
 * rebuilds.  (NOINDEX, if set, stays set.) */
#define KORB_HASH_DROP_INDEX(h) do { ARO_GC_RAW_STORE(&(h)->index, NULL); (h)->idx_mask = 0; (h)->id_mask = 0; \
                                     KORB_HASH_DROP_KHINTS(h); } while (0)
#define KORB_HASH_INDEX_THRESHOLD 16u   /* pairs below this are found by a linear scan (no index) */
#define KORB_HASH_DROP_KHINTS(h) do { ARO_GC_RAW_STORE(&(h)->khints, NULL); \
                                      (h)->khint_len = 0; (h)->khint_capa = 0; \
                                      KORB_HASH_DROP_KINDEX(h); } while (0)
#define KORB_HASH_DROP_KINDEX(h) do { ARO_GC_RAW_STORE(&(h)->kindex, NULL); (h)->kidx_mask = 0; } while (0)

/* Range: begin/end + exclusivity.  Endpoints are arbitrary values (GC edges). */
typedef struct KorbRange {
    AroObjectHeader head;            /* KORB_OBJ_RANGE */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t exclude_end;
    korb_value ARO_GC_EDGE rbegin;
    korb_value ARO_GC_EDGE rend;
} KorbRange;

/* User object: class pointer (nil for top-level `main`) + lazily-allocated
 * instance-variable store ([name_sym, val, ...] pairs in a korb_value[] payload). */
typedef struct KorbObject {
    AroObjectHeader head;            /* KORB_OBJ_OBJECT */
    korb_value ARO_GC_EDGE klass;         /* KorbClass (its singleton when it has one) | nil */
    uint32_t shape_id;               /* ivar layout (vm->shapes index; 1 = root) */
    uint32_t ivar_capa;              /* values-array capacity (korb_value count) */
    KorbArrayItems *ARO_GC_EDGE ivars;   /* ivar_capa korb_values (values only), or NULL; EXPERIMENT OBJEMBED: or the object itself */
} KorbObject;
/* EXPERIMENT OBJEMBED: the ivar values sit KORB_OBJ_IV_OFF bytes into the object `ivars` points at — the object itself
 * (allocated with them inline, as CRuby's embedded RObject), or a separate payload padded to match: no test to read them */
#define KORB_OBJ_IV_OFF sizeof(KorbObject)
static inline korb_field_value *korb_obj_iv(const KorbObject *o) { return (korb_field_value *)(uintptr_t)((char *)o->ivars + KORB_OBJ_IV_OFF); }
/* an ivar store with the write barrier (ARO_STORE writes as korb_value) */
#define KORB_FIELD_STORE(c, o, p, v) do { *(p) = (v); ARO_WB_HOLDER((c), (o)); } while (0)
/* the same for a value that may be an immediate (no barrier): store, test the holder (old and clean: rare), then look at the value */
#if defined(ARO_GC_HAS_WB) && defined(ARO_GC_WB_OLD_MASK)
#define KORB_FIELD_STORE_ANY(c, o, p, v) do { \
    *(p) = (v); \
    if (UNLIKELY((((const AroObjectHeader *)(o))->gc_flags & (ARO_GC_WB_OLD_MASK | ARO_GC_WB_DIRTY_MASK)) == ARO_GC_WB_OLD_MASK) && AROH_IS_GC_OBJECT(v)) \
        aro_gc_remember((c), (AroObjectHeader *)(o)); } while (0)
#else
#define KORB_FIELD_STORE_ANY(c, o, p, v) do { if (AROH_IS_GC_OBJECT(v)) KORB_FIELD_STORE(c, o, p, v); else *(p) = (v); } while (0)
#endif

/* Object shape: a node in the ivar-layout transition tree (VM-side, libc-stable;
 * objects hold an integer shape_id so the GC can't invalidate it).  Adding an
 * ivar transitions shape→child(edge_sym).  ivar index = depth-1 at the shape
 * whose edge_sym matches; the inline cache keys on shape_id. */
struct korb_shape {
    uint32_t parent;                 /* parent shape id (0 = none, root's parent) */
    uint32_t edge_sym;               /* ivar id added vs parent (UINT32_MAX at root) */
    uint32_t ivar_count;             /* = depth = number of ivars */
    struct korb_shape_edge { uint32_t sym, child; } *edges;   /* sym → child shape */
    uint32_t edge_cnt, edge_capa;
};

/* User class.  The instance-method table is a libc side-array (method bodies
 * are immortal NODEs, names interned ints → no GC edges), so `methods` is a
 * raw non-edge pointer; only `superclass` and `name` are GC-visible. */
struct korb_method;
/* KorbClass.cmc: the class's own resolved (mid → entry, defining class) answers, as CRuby keeps per class.
 * Valid while epoch == the vm's non-GC method_serial bumps (korb_cmc_epoch), so a GC no longer empties it; a
 * current table's def_class column is forwarded by the GC.  libc, freed with the class. */
struct korb_cmc {
    const struct korb_vm *vm;
    uint64_t epoch;
    uint32_t mask, cnt;
    struct korb_cmc_ent { uint32_t mid_plus1; struct korb_method *m; korb_value def_class; } e[];
};
#define KORB_MRO_MAX 1024   /* ancestors of one class, at most (the linearizer's buffers) */
/* a whole-capacity buffer (8KB) from malloc, not the C stack: a rescue of SystemStackError has 48KB of it left.
 * Only for callers that refill it; readers take KORB_MRO_PEEK / KORB_MRO_OF (korb_runtime.c) */
static inline korb_value *korb_mro_buf_new(void) {
    korb_value *const p = malloc(sizeof(korb_value) * KORB_MRO_MAX);
    if (p == NULL) { perror("koruby: malloc mro buffer"); abort(); }
    return p;
}
static inline void korb_mro_buf_free(korb_value *const *const p) { free(*p); }
#define KORB_MRO_BUF(name) korb_value *const name __attribute__((cleanup(korb_mro_buf_free))) = korb_mro_buf_new()
typedef struct KorbClass {
    AroObjectHeader head;            /* KORB_OBJ_CLASS */
    korb_value ARO_GC_EDGE klass;    /* korb_hdr_klass: the dispatch class (0 = not known yet) */
    uint32_t name_sym;               /* class name (interned), 0 = anonymous */
    uint32_t temp_name_sym;          /* Module#set_temporary_name, 0 = none.  Kept apart from
                                      * name_sym so it can be discarded once the module becomes
                                      * reachable through a permanent constant path. */
    int32_t  exc_etype;              /* builtin exception class → its etype, else -1 */
    uint32_t method_cnt, method_capa;
    uint8_t  is_module;              /* 1 = module (mixin, not instantiable) */
    uint8_t  no_new;                 /* 1 = ::new is undefined (Integer, Rational, BigDecimal, ...); 2 = on this class only, not its subclasses (Data) */
    uint8_t  dup_base;               /* a dup of a builtin class (String.dup): that builtin's enum + 1, else 0 */
    uint8_t  is_singleton;           /* 1 = per-object singleton class (transparent to .class) */
    uint8_t  sing_plain;             /* singleton of an object that is not a class / module / main: no other
                                      * class's lookup passes through it */
    uint8_t  eval_only;              /* singleton materialized ONLY to be instance_eval's definee.  CRuby
                                      * does not materialize one for that, so a NameError raised inside
                                      * still names the object's real class ("an instance of Foo"). */
    uint8_t  new_kind;               /* .new dispatch cache: 0=unknown, 1=plain user class, 2=special (Fiber/Struct/builtin/module), 3=String/Array/Hash family */
    uint8_t  marshal_plain;          /* the Ruby dumper wrote an instance as a plain 'o' record (not Struct/Data/Set/C data):
                                      * __marshal_fast_dump may then write this class's instances itself */
    uint8_t  alloc_plain;            /* Class#allocate: 0=unknown, 1=a generic object (Object-based user class), 2=special, 3=no allocator (Encoding: Kernel#dup / clone raise), 6=a Method / UnboundMethod / Encoding copy, 7=a Struct copy (korb_class_dup) */
    uint8_t  ivar_isolated;          /* a shareable non-class object standing as a module here (ENV): no ivar may be set */
    uint8_t  exc_builtin;            /* a builtin exception class (the table in korb_runtime.c), etype or not: a user #initialize on it is sent by korb_raise */
    uint8_t  is_main;                /* the singleton of a `main` (top-level self) */
    uint8_t  kernel_copy;            /* Kernel.dup (delegate.rb): its includers have #send / #public_send */
    uint32_t new_kind_serial;        /* method_serial the new_kind above was classified at: a later `def self.new`
                                      * (or an rspec stub) turns a plain class into a special one */
    struct korb_method *new_init;    /* EXPERIMENT NEWFAST: the initialize a new_kind 1 class's (or a plain Struct class's built-in) new runs,
                                      * as of new_kind_serial (node_new_entry's check) */
    uint32_t struct_shape;           /* EXPERIMENT NEWFAST: a Struct class's: the shape of an instance with every member set (0: not yet) */
    uint8_t  sp_undef_known, sp_undef_ans;   /* korb_method_undefed_p's answer for new / send / __send__ / public_send
                                      * (bits 0..3), valid while sp_undef_serial == the vm's method_serial */
    uint32_t sp_undef_serial;
    uint8_t  send_user;              /* 0x80 valid | bit 0/1/2: the chain defines its own send / __send__ / public_send */
    uint8_t  hash_user;              /* korb_has_user_hash's answer, valid while hash_user_serial == the vm's method_serial + 1 */
    uint32_t hash_user_serial;
    uint8_t  eq_dflt;                /* korb_obj_eq_default_p's answers (bit 0: #==, bit 1: #== and #!=), valid while eq_dflt_serial == method_serial + 1 */
    uint32_t eq_dflt_serial;
    uint32_t bang_dflt_serial;       /* == method_serial + 1: an instance's `!` is BasicObject's (korb_obj_bang_default_p) */
    uint8_t  ivar_hint;              /* the most ivars an instance has grown to (0: none yet): korb_obj_new sizes the next ones' values array (CRuby's max_iv_count) */
    uint8_t  bi_base;                /* korb_builtin_base_class's answer + 1 (0 = not asked since boot): the superclass chain is fixed */
    uint64_t name_epoch;             /* Module#name's frozen String below is valid while this == the vm's naming_epoch + 1 */
    korb_value ARO_GC_EDGE name_fstr;
    korb_value ARO_GC_EDGE ext_skip;   /* singleton: Array of modules an extend found already in the superclass chain (0 = none) */
    uint32_t send_serial;            /* method_serial send_user was computed at */
    uint8_t  struct_kwinit;          /* Struct.new(..., keyword_init: true) → .new takes a kwargs hash */
    uint8_t  is_data;                /* 1 = Data.define class (immutable; .new accepts positional OR keyword) */
    uint8_t  uninit;                 /* Class.allocate's: no superclass yet, so no instances or subclasses (TypeError) */
    uint8_t  cur_visibility;         /* default visibility for `def` in this class body: 0 pub / 1 priv / 2 prot */
    uintptr_t cur_vis_frame;         /* identity of the frame whose bare private/protected set cur_visibility (0 = unknown) */
    uint8_t  owns_consts;            /* a row of the constant table was ever owned by this class (sticky) */
    uint8_t  mro_dup;                /* a module landed at two depths in this chain (rake, dry-types): the
                                      * segment DFS would answer from the shallow copy, so lookups here must
                                      * walk the deduped linearization.  Sticky, propagated on include. */
    uint8_t  cext_alloc_yes;         /* korb_cext_has_alloc's answer, valid while cext_alloc_n == the vm's alloc_n */
    uint32_t cext_alloc_n;           /* alloc_n + 1 at the time (0 = not asked); allocators are only added, superclasses fixed */
    uint64_t looked_mids;            /* bit (mid & 63): a method cache may hold mid resolved from this class */
    uint32_t serial;                 /* monotonic per-class id (GC-stable identity for #hash of anonymous Struct/Data classes) */
    struct korb_method **methods;    /* libc array of immortal entry ptrs (owner edge GC-forwarded) */
    uint32_t *mid_idx;               /* libc index mid → slot+1 of a big table, else NULL (korb_mtab_slot) */
    uint32_t mid_idx_mask;
    /* the linearized MRO (korb_linearize_mro), libc; valid while mro_ser == vm->mro_serial
     * (include / prepend / singleton bump it; the GC forwards a current one). */
    struct korb_cmc *cmc;           /* resolved-method answers kept across GCs (korb_class_find_method_cmc) */
    korb_value *mro_c;
    uint32_t mro_n;
    uint64_t mro_ser;
    struct korb_vm *vm;             /* the owner: mro_serial, and vm->ctx for the side tables' write barrier */
    /* which AOT inline sends (enum korb_sdi bits) resolve to their builtin on this class, valid while
     * sdi_serial == vm->method_serial: a site whose own cache holds another class still answers inline */
    uint64_t sdi_ok[2], sdi_known[2], sdi_serial;   /* bit k of the 128 */
    korb_value ARO_GC_EDGE superclass;    /* KorbClass | nil (nil ⇒ Object) */
    korb_value ARO_GC_EDGE included;      /* KorbArray of included modules | nil */
    korb_value ARO_GC_EDGE prepended;     /* KorbArray of prepended modules | nil (searched before own methods) */
    korb_value ARO_GC_EDGE chain;         /* stage 1 of the iclass chain (observation only): CRuby's run of iclasses behind this class as a KorbArray of
                                      * modules — prepended ones, the class itself at chain_origin, included ones — built by CRuby's do_include_modules_at;
                                      * nil = just [itself].  Nothing reads it but KORUBY_MRO_CHAIN_CHECK. */
    uint32_t chain_origin;
    korb_value ARO_GC_EDGE members;       /* Struct member-name Array (symbols), or nil */
    korb_value ARO_GC_EDGE cvars;         /* class variables: KorbHash sym→value, or nil */
    korb_value ARO_GC_EDGE class_ivars;   /* the class object's own instance variables: KorbHash sym→value, or nil */
    korb_value ARO_GC_EDGE enclosing;     /* lexically-enclosing module/class (for M::C names), or nil (top-level / anonymous) */
    korb_value ARO_GC_EDGE subclasses;    /* KorbArray of direct subclasses, each tagged by KORB_SUBCLS_ENC (weak: korb_weak_walk), or nil */
    korb_value ARO_GC_EDGE lex_parent;    /* the module whose body first defined it (nil: top level / not by a body); renaming leaves it.
                                      * `class A::B`: the body it was written in */
    uint32_t lex_name;                   /* name_sym at that definition ("A::B" written compact), 0 = not defined by a class / module body */
    korb_value ARO_GC_EDGE attached;      /* a singleton's object, held strongly (it holds its singleton in its klass word), or 0 */
} KorbClass;

#define KORB_OBJ_TYPE(v)   (((AroObjectHeader *)(uintptr_t)KORB_SC(v))->flags & KORB_OBJ_TYPE_MASK)
#define KORB_STRING_P(v)   (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_STRING)
#define KORB_EXC_P(v)      (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_EXCEPTION)
#define KORB_ARRAY_P(v)    (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_ARRAY)
#define KORB_HASH_P(v)     (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_HASH)
/* A builtin instance with no subclass / singleton override, i.e. one whose
 * operators can only have been redefined on the builtin class itself (which the
 * vm-wide deopt flags already see).  The type test that precedes every use has
 * already loaded `flags`, so this costs one test on a live word. */
#define KORB_PLAIN_BUILTIN(v) (!(((const AroObjectHeader *)(uintptr_t)(v))->flags & KORB_FL_HAS_KLASS))
/* a value a conversion probe (#to_ary …) asks: a plain object, or a builtin of a subclass / with a singleton */
#define KORB_CONV_CANDIDATE(v) (KORB_OBJECT_P(v) || (AROH_IS_GC_OBJECT(v) && !KORB_PLAIN_BUILTIN(v)))
/* + an immediate, once some class / module defines #to_ary (a module may be included into an immediate's class later) */
#define KORB_CONV_CANDIDATE_C(c, v) (KORB_CONV_CANDIDATE(v) || (UNLIKELY((c)->vm->imm_to_ary_defined) && !AROH_IS_GC_OBJECT(v) && korb_imm_class_has_conv(c, v, false)))
#define KORB_RANGE_P(v)    (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_RANGE)
#define KORB_OBJECT_P(v)   (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_OBJECT)
/* every Ruby value's object has its dispatch class at offset 8 (CRuby's RBasic.klass); the payloads do not */
#define KORB_KLASS_WORD_P(t) ((t) != KORB_OBJ_VALUE_ARRAY && (t) != KORB_OBJ_STR_BUF && (t) != KORB_OBJ_ENV)
static inline korb_value korb_hdr_klass(const korb_value v) { return ((const korb_value *)(uintptr_t)v)[1]; }
#define KORB_CLASS_P(v)    (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_CLASS)
/* `x == x` can still have to dispatch: a user instance, or a Class/Module whose
 * singleton mixes in a #==.  One header load for both (see node_opt_eq). */
#define KORB_USER_EQ_CANDIDATE(v) \
    (AROH_IS_GC_OBJECT(v) && (KORB_OBJ_TYPE(v) == KORB_OBJ_OBJECT || KORB_OBJ_TYPE(v) == KORB_OBJ_CLASS))
#define KORB_FLOAT_P(v)    (FLONUM_P(v) || (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_FLOAT))
#define KORB_HEAP_FLOAT_P(v) (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_FLOAT)
/* KORB_STALE_CHECK (debug build): ask the collector, at every dereference,
 * whether this korb_value is a heap pointer it has already moved out from under us.
 * value_read_after_gc.ql can only say "this COULD be stale" — it cannot tell an
 * immediate from a heap object, nor whether the allocating path is the one
 * taken.  This answers the same question at runtime, and the answer is exact:
 * a report is always a real stale dereference.
 *
 * Silence is NOT a clean bill of health.  It only covers paths the run actually
 * executes, so pair it with ASTRO_GC_STRESS=1 (collect at every allocation),
 * which removes the "only if a GC happened to land there" luck and leaves
 * coverage as the sole gap.  Off by default; costs a call per dereference. */
/* KORB_NOT_REF — "this korb_value is not a reference, so a collection cannot
 * invalidate it".  Used as a REASSIGNMENT, before the may-GC call that
 * value_read_after_gc.ql named:
 *
 *     v = KORB_NOT_REF(v);
 *     ... may-GC call ...
 *     use(v);
 *
 * korb_not_ref is a REAL function in EVERY build (the identity in release, so
 * the optimiser drops it).  That is deliberate: the CodeQL database is
 * extracted from a release build, and an annotation that expands to nothing —
 * or to a bare `(v)` — leaves the analysis blind to it.  The query keys on this
 * call and treats the definition it creates as not movable, so an annotated
 * site leaves the report for good instead of living in a baseline number.
 *
 * Reassignment rather than a fresh name because C has no shadowing: a second
 * `korb_value v = ...` beside an existing `v` is a redefinition error, and inventing
 * a name per site is worse than reusing the one already there.
 *
 * Under -DKORB_STALE_CHECK the same call CHECKS the claim, and a heap value
 * simply ARRIVING refutes it — no collection and no particular timing needed.
 * Run real applications under it: the app supplies the paths and the values,
 * which a hand-written probe cannot. */
korb_value korb_not_ref(korb_value v, const char *file, int line);
#define KORB_NOT_REF(v) korb_not_ref((korb_value)(uintptr_t)(v), __FILE__, __LINE__)

#ifdef KORB_STALE_CHECK
korb_value korb_stale_check(korb_value v, const char *file, int line);
#define KORB_SC(v) korb_stale_check((korb_value)(uintptr_t)(v), __FILE__, __LINE__)
/* KORB_GC_HERE — collect right here, in a debug build only.
 *
 * ASTRO_GC_STRESS=1 collects at EVERY allocation, which removes the "did a GC
 * happen to land there" luck but costs orders of magnitude in time — too slow to
 * run a whole suite under.  value_read_after_gc.ql already names the exact
 * may-GC call each hazard hangs off, so drop this immediately after that call
 * instead: the one collection that matters happens, deterministically, and the
 * rest of the run goes at normal speed.
 *
 * What it does NOT remove is value luck: if the slot happens to hold a Fixnum
 * on the path the test takes, nothing moves and nothing is learned.  The query's
 * type context tells you what to feed (a Bignum, a String, an object with
 * #to_int); that part is test-input work, not tooling. */
void korb_gc_here(void *c);          /* CTX is not declared yet at this point */
#define KORB_GC_HERE(c) korb_gc_here((void *)(c))
#else
#define KORB_SC(v) (v)
#define KORB_GC_HERE(c) ((void)0)
#endif

#define VAL2STR(v)         ((KorbString *)(uintptr_t)KORB_SC(v))
#define VAL2EXC(v)         ((KorbException *)(uintptr_t)KORB_SC(v))
#define VAL2ARY(v)         ((KorbArray *)(uintptr_t)KORB_SC(v))
#define VAL2HASH(v)        ((KorbHash *)(uintptr_t)KORB_SC(v))

/* ARO_BORROW: the sanctioned accessor for a String's movable byte buffer.  Only
 * ARO_BORROW-marked functions may reach into the raw layout, so the internal
 * representation can change by editing accessors alone (docs/c_ext_api_design.md
 * §4.1).  The returned pointer is valid only until the next allocation. */
/* ARO_BORROW: the ONLY sanctioned reach into the raw movable payload buffers.
 * The `data_priv` fields are named to force all other access through these
 * accessors (docs/c_ext_api_design.md §4.1).  Result valid until next alloc. */
static inline ARO_BORROW char  *korb_strbuf_data(KorbStrBuf *b)      { return b->data_priv; }
static inline ARO_BORROW korb_value *korb_items_data (KorbArrayItems *it) { return it->data_priv; }
/* An Array's elements (inline or the payload's) and the object a write into them is barriered against. */
static inline ARO_BORROW korb_value *korb_ary_ptr(const KorbArray *a) {
    return (korb_value *)(uintptr_t)((char *)a->items_priv + KORB_ARY_DATA_OFF);
}
/* the Array, not the payload: a VALUE_ARRAY is scanned by its owner, so only the owner's barrier is seen */
#ifdef KORB_ARYSHARE_AUDIT   /* debug: a write into a lent / borrowed payload (one that skipped the frozen guard) */
#include <stdio.h>
static inline void *korb_ary_owner(const KorbArray *a) {
    if (a->head.flags & KORB_FL_ARY_COW) { fprintf(stderr, "ARYSHARE_AUDIT: write into a shared payload\n"); __builtin_trap(); }   /* VIEW alone: its own (ARYDEQUE) */
    return (void *)(uintptr_t)a;
}
#else
static inline void *korb_ary_owner(const KorbArray *a) { return (void *)(uintptr_t)a; }
#endif
/* A Hash's [k0,v0,k1,v1,...] (inline after the object, or the payload's) and the object a write into them is barriered against. */
#define KORB_HASH_EMBED_MAX 4u   /* pairs */
#define KORB_HASH_DATA_OFF sizeof(KorbHash)   /* the pairs' offset in the object items_priv points at (payload padded to match) */
static inline ARO_BORROW korb_value *korb_hash_pairs_base(const KorbHash *h) {   /* before `off` (index positions) */
    return (korb_value *)(uintptr_t)((char *)h->items_priv + KORB_HASH_DATA_OFF);
}
static inline ARO_BORROW korb_value *korb_hash_pairs(const KorbHash *h) { return korb_hash_pairs_base(h) + 2 * (size_t)h->off; }
static inline void *korb_hash_owner(const KorbHash *h) { return (void *)(uintptr_t)h; }
static inline ARO_BORROW char *korb_str_ptr(const KorbString *s) {
    return (char *)(uintptr_t)s->buf + KORB_STR_DATA_OFF;
}
/* the subject's bytes at the match (md->slen of them) */
static inline ARO_BORROW const char *korb_md_bytes(const KorbMatchData *md) {
    /* through the buffer accessor (codeql aro_borrow_unused: a borrow reaches the payload by an accessor); same address as buf + KORB_STR_DATA_OFF */
    return md->sbuf ? korb_strbuf_data((KorbStrBuf *)(uintptr_t)md->sbuf) + (KORB_STR_DATA_OFF - offsetof(KorbStrBuf, data_priv)) : (const char *)(md + 1);
}
static inline ARO_BORROW char  *korb_str_data   (korb_value v)           { return korb_str_ptr(VAL2STR(v)); }
/* the bytes for writing: the coderange is no longer known (reads take korb_str_ptr) */
static inline ARO_BORROW char *korb_str_ptr_w(KorbString *s) {
    s->capa_enc &= ~KORB_STR_CR_MASK;
    return (char *)(uintptr_t)s->buf + KORB_STR_DATA_OFF;
}
static inline ARO_BORROW char *korb_str_data_w(korb_value v) { return korb_str_ptr_w(VAL2STR(v)); }
/* the bytes / length for a writer that sets the coderange right itself (append fast paths); grep for these to audit */
static inline ARO_BORROW char *korb_str_ptr_keep(KorbString *s) { return (char *)(uintptr_t)s->buf + KORB_STR_DATA_OFF; }
static inline void korb_str_len_keep(KorbString *s, const uint32_t len) { s->len = len; }
/* the coderange of a ++ b from theirs: 7bit only from two 7bit halves (VALID ++ VALID needs no char cut, but is not proved here) */
static inline uint32_t korb_str_cr_cat(const uint32_t a, const uint32_t b) {
    return (a == KORB_STR_CR_7BIT && b == KORB_STR_CR_7BIT) ? KORB_STR_CR_7BIT : KORB_STR_CR_UNKNOWN;
}
/* a new byte length: 7bit stays 7bit when it shrinks, otherwise the coderange is no longer known */
static inline void korb_str_set_len(KorbString *s, const uint32_t len) {
    if (!(len <= s->len && KORB_STR_CR(s) == KORB_STR_CR_7BIT)) s->capa_enc &= ~KORB_STR_CR_MASK;
    s->len = len;
}
#define VAL2RANGE(v)       ((KorbRange *)(uintptr_t)KORB_SC(v))
#define VAL2OBJ(v)         ((KorbObject *)(uintptr_t)KORB_SC(v))
#define VAL2CLASS(v)       ((KorbClass *)(uintptr_t)KORB_SC(v))
/* a KorbObject's klass is its singleton class once it has one (CRuby's RBasic.klass) */
#define KORB_OBJ_MAIN_P(v) (VAL2OBJ(v)->klass == KORB_NIL || VAL2CLASS(VAL2OBJ(v)->klass)->is_main)
static inline korb_value korb_obj_real_klass(const korb_value v) {   /* .class's: past the singleton; nil for main as before */
    korb_value k = VAL2OBJ(v)->klass;
    while (k != KORB_NIL && VAL2CLASS(k)->is_singleton) k = VAL2CLASS(k)->is_main ? KORB_NIL : VAL2CLASS(k)->superclass;
    return k;
}
#define VAL2FLT(v)         ((KorbFloat *)(uintptr_t)KORB_SC(v))
/* the double value of any Float (flonum immediate or heap KorbFloat). */
#define korb_float_val(v)  (FLONUM_P(v) ? korb_flo2d(v) : VAL2FLT(v)->val)
#define KORB_RATIONAL_P(v) (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_RATIONAL)
#define VAL2RAT(v)         ((KorbRational *)(uintptr_t)KORB_SC(v))
#define KORB_COMPLEX_P(v)  (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_COMPLEX)
#define VAL2CPX(v)         ((KorbComplex *)(uintptr_t)KORB_SC(v))
#define KORB_ENUM_P(v)     (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_ENUMERATOR)
#define VAL2ENUM(v)        ((KorbEnumerator *)(uintptr_t)KORB_SC(v))
#define KORB_SET_P(v)      (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_SET)

/* True when only Ruby code can decide `a == b` / `a.eql? b` for this value: a
 * user object (Struct / Data / Time / anything with its own ==), or a container
 * that holds one.  korb_value_eq settles everything else from its type cascade,
 * so the callers keep their CTX-free fast path for everything this rejects.
 *
 * Arrays are scanned element-wise so an all-immediate array key (hot: optcarrot
 * uses them) stays on the fast path; a Hash / Set as a member is rare enough to
 * take the slow path outright.  `depth` bounds the walk — a self-referential
 * array answers "yes" and is then decided by the dispatching comparison, which
 * carries its own cycle guard. */
static inline bool korb_eq_needs_send_d(korb_value v, int depth)
{
    if (!AROH_IS_GC_OBJECT(v)) return false;             /* immediates (array elements reach here) */
    if (KORB_OBJECT_P(v) || KORB_EXC_P(v) || KORB_OBJ_TYPE(v) == KORB_OBJ_PROC || KORB_OBJ_TYPE(v) == KORB_OBJ_METHOD) return true;
    if (KORB_OBJ_TYPE(v) == KORB_OBJ_REGEXP) return true;   /* its identity (#options, encoding) is derived lazily, per VM */
    /* a builtin subclass's instance (Sexp < Array) may define #hash / #eql? / #==; CRuby
     * hashes a String subclass directly, so that one stays on the fast path */
    if ((((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS) && KORB_OBJ_TYPE(v) != KORB_OBJ_STRING) return true;
    if (KORB_ARRAY_P(v)) {
        if (depth >= 4) return true;
        const KorbArray *const arr__ = VAL2ARY(v);
        for (uint32_t i = 0; i < arr__->len; i++)
            if (korb_eq_needs_send_d(korb_ary_ptr(arr__)[i], depth + 1)) return true;
        return false;
    }
    if (KORB_RANGE_P(v))                                  /* Range#== compares its ends with == */
        return depth >= 4 || korb_eq_needs_send_d(VAL2RANGE(v)->rbegin, depth + 1) || korb_eq_needs_send_d(VAL2RANGE(v)->rend, depth + 1);
    return KORB_HASH_P(v) || KORB_SET_P(v);
}
/* defined once in korb_runtime.c: a static noinline copy here was compiled into every SD object that compares
 * (railsbench's store: 1 MB of 5.9 MB, sdi21) */
bool korb_eq_needs_send_slow(korb_value v);
/* Called per element / per comparison: the common answers are settled inline,
 * only containers and the rarer types take the out-of-line walk. */
static inline bool korb_eq_needs_send(korb_value v) {
    if (!AROH_IS_GC_OBJECT(v)) return false;                        /* immediates never dispatch */
    const uint16_t fl = ((const AroObjectHeader *)(uintptr_t)v)->flags;
    const unsigned t = KORB_OBJ_TYPE(v);
    if (LIKELY(!(fl & KORB_FL_HAS_KLASS)) && (t == KORB_OBJ_STRING || t == KORB_OBJ_FLOAT || t == KORB_OBJ_BIGNUM))
        return false;
    if (t == KORB_OBJ_OBJECT) return true;
    return korb_eq_needs_send_slow(v);
}
/* `a == b` must be sent (rb_equal): not for the same object, which is equal
 * without asking — a user #== answering false for itself still matches.
 * `redef`: a builtin's #== was reopened, so no structural shortcut holds. */
/* A String subclass's instance: hashing keeps it on the String fast path (CRuby
 * does), but `==` (rb_equal) asks its own #== */
static inline bool korb_str_sub_p(korb_value v) {
    return AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_STRING &&
           (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_HAS_KLASS);
}
static inline bool korb_eq_send_p_(bool redef, korb_value a, korb_value b) {
    return a != b && (UNLIKELY(redef) || korb_eq_needs_send(a) || korb_eq_needs_send(b) ||
                      korb_str_sub_p(a) || korb_str_sub_p(b));
}
#define KORB_EQ_REDEF(c) ((c)->value_eq_redefined || (c)->basic_op_redefined)
/* vm->hash_key_redef bits: whose #hash / #eql? a user reopened, so such a key is hashed by a send */
#define KORB_HKR_SING  1u   /* some singleton: Class / Module keys */
#define KORB_HKR_ARRAY 2u   /* Array itself: plain Array keys */
static inline bool korb_key_hash_redef_bits(const unsigned f, const korb_value v) {
    return ((f & KORB_HKR_SING) && KORB_CLASS_P(v)) || ((f & KORB_HKR_ARRAY) && KORB_ARRAY_P(v));
}
#define korb_key_hash_redef_p(vm, v) (UNLIKELY((vm)->hash_key_redef) && korb_key_hash_redef_bits((vm)->hash_key_redef, (v)))
#define VAL2SET(v)         ((KorbSet *)(uintptr_t)KORB_SC(v))
#define KORB_REGEXP_P(v)   (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_REGEXP)
/* KorbRegexp::flags bit for an allocated-but-not-yet-#initialize'd payload (a
 * Regexp subclass whose own #initialize runs before `super`).  The source is a
 * valid empty String so nothing dereferences nil; the bit is what makes Regexp
 * methods refuse it, and it is invisible to #options. */
#define KORB_RE_UNINIT     0x20000u
/* Regexp::FIXEDENCODING passed to Regexp.new: no prism flag says "fixed to the
 * source's own encoding", so koruby carries it in a private bit. */
#define KORB_RE_FIXENC     0x10000u
/* Derived from the source on first need (U8CHK = computed): CRuby fixes the pattern
 * to UTF-8 (\u >= 0x80, \p, a non-ASCII UTF-8 source), so a single-byte subject
 * must not switch it to byte mode.  Neither is part of the Regexp's identity. */
#define KORB_RE_U8FIX      0x40000u
#define KORB_RE_U8CHK      0x80000u
#define KORB_RE_DERIVED    (KORB_RE_U8FIX | KORB_RE_U8CHK)
/* A literal's node only: the source file's encoding (Shift_JIS, ISO-8859-*...) rides in bits 24.. */
#define KORB_RE_SRCENC     0x100000u
/* A dynamic regexp's first concat step only (an /e /s /u pattern whose first piece is a literal or that has a single piece):
 * a 7-bit result starts in the modifier's encoding, as CRuby's leading literal does. */
#define KORB_RE_DREGX_LEAD 0x200000u
#define KORB_RE_SRCENC_IDX(f) ((f) >> 24)
#define KORB_RE_SRCENC_MASK (KORB_RE_SRCENC | 0xFF000000u)
#define VAL2RE(v)          ((KorbRegexp *)(uintptr_t)KORB_SC(v))
#define KORB_METHOD_P(v)   (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_METHOD)
#define VAL2METH(v)        ((KorbMethod *)(uintptr_t)KORB_SC(v))
#define KORB_BINDING_P(v)  (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_BINDING)
#define VAL2BIND(v)        ((KorbBinding *)(uintptr_t)KORB_SC(v))
#define KORB_FIBER_P(v)    (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_FIBER)
#define VAL2FIBER(v)       ((KorbFiber *)(uintptr_t)KORB_SC(v))
#define KORB_THREAD_P(v)   (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_THREAD)
#define VAL2THREAD(v)      ((KorbThread *)(uintptr_t)KORB_SC(v))
#define KORB_MUTEX_P(v)    (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_MUTEX)
#define VAL2MUTEX(v)       ((KorbMutex *)(uintptr_t)KORB_SC(v))
#define KORB_CONDVAR_P(v)  (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_CONDVAR)
#define VAL2CONDVAR(v)     ((KorbCondVar *)(uintptr_t)KORB_SC(v))
#define KORB_ARITHSEQ_P(v) (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_ARITHSEQ)
#define VAL2ASEQ(v)        ((KorbArithSeq *)(uintptr_t)KORB_SC(v))
#define KORB_MATCHDATA_P(v) (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_MATCHDATA)
#define VAL2MD(v)          ((KorbMatchData *)(uintptr_t)KORB_SC(v))
#define KORB_BIGNUM_P(v)   (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_BIGNUM)
#define VAL2BIG(v)         ((KorbBignum *)(uintptr_t)KORB_SC(v))
#define KORB_ENV_P(v)      (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_ENV)
#define VAL2ENV(v)         ((KorbEnv *)(uintptr_t)KORB_SC(v))
#define KORB_PROC_P(v)     (AROH_IS_GC_OBJECT(v) && KORB_OBJ_TYPE(v) == KORB_OBJ_PROC)
#define VAL2PROC(v)        ((KorbProc *)(uintptr_t)KORB_SC(v))
/* any Integer: immediate Fixnum or heap Bignum */
#define KORB_INTEGER_P(v)  (FIXNUM_P(v) || KORB_BIGNUM_P(v))

/* -----------------------------------------------------------------------------
 * VM — interned symbols, the method table, and the unwind backtrace buffer.
 * Lives behind CTX (one VM per CTX in M0); no globals (strict rule).
 * All VM-internal storage is libc-malloc'd runtime infrastructure with no
 * GC-visible korb_value edges (method bodies are immortal NODEs, names are
 * interned C strings).
 * --------------------------------------------------------------------------- */
struct Node;

enum korb_method_kind {
    KORB_METHOD_ISEQ = 0,
    KORB_METHOD_BUILTIN = 1,  /* global C fn (puts/p/...): bfn(c, slots, args), no self */
    KORB_METHOD_ATTR_R = 2,   /* attr reader: return @ivar */
    KORB_METHOD_ATTR_W = 3,   /* attr writer: @ivar = arg0 */
    KORB_METHOD_CFUNC = 4,    /* receiver-dispatch C method (Array#push, ...): rfn/rbfn with self ref */
    KORB_METHOD_DM = 5,       /* define_method: body is a Proc (dm_proc) run with self = receiver */
    KORB_METHOD_UNDEF = 6,    /* undef_method: a tombstone that STOPS the MRO walk (unlike remove_method) */
};

struct CTX_struct;
typedef struct CTX_struct CTX;
/* an immediate's class-level #to_ary (to_str when to_str_p): a refinement's is invisible to C */
bool korb_imm_class_has_conv(CTX *c, korb_value v, bool to_str_p);

/* Builtin C method: receives the staged argument cells as a rooted slice
 * (the cells live in the caller's frame area, below `slots`). */
typedef RESULT (*korb_builtin_fn)(CTX *c, korb_value *slots, korb_slice args);

/* Receiver-dispatch core classes + built-in method fn.  `self` is a korb_ref
 * (the staged recv slot) so allocating methods re-read it through the ref
 * after GC.  KORB_NCLASS must match the korb_vm.cmethods[] array size. */
enum korb_class {
    KORB_C_INTEGER = 0, KORB_C_STRING, KORB_C_SYMBOL, KORB_C_ARRAY, KORB_C_HASH,
    KORB_C_RANGE, KORB_C_NIL, KORB_C_TRUE, KORB_C_FALSE, KORB_C_CLASS,
    KORB_C_EXCEPTION, KORB_C_FLOAT, KORB_C_RATIONAL, KORB_C_COMPLEX, KORB_C_OBJECT,
    KORB_C_ENUMERATOR, KORB_C_SET, KORB_C_REGEXP, KORB_C_METHOD, KORB_C_FIBER,
    KORB_C_ARITHSEQ, KORB_C_PROC, KORB_C_MATCHDATA, KORB_C_BINDING,
    KORB_C_RANDOM, KORB_C_UNBOUND_METHOD, KORB_C_THREAD, KORB_C_MUTEX, KORB_C_CONDVAR,
    KORB_NCLASS
};
typedef RESULT (*korb_method_fn)(CTX *c, korb_value *slots, korb_ref self, korb_slice args);
/* AOT-only inline bodies for hot builtin sends (korb_sdi_tab, node.def EVAL_node_send_inl_*):
 * a node_send naming one gets its own SD, which runs the body when the site's cache holds
 * exactly that builtin (vm->sdi_fn) and calls the plain send otherwise.  The interpreter
 * never looks at it. */
#include "iter/iters.h"
#include "cinl/cinls.h"
#define KORB_SDI_BLK_E(K, ...) KORB_SDI_BLK_##K,
enum korb_sdi {
    KORB_SDI_NONE = 0,
    KORB_SDI_GETBYTE, KORB_SDI_SETBYTE, KORB_SDI_EQUAL_P, KORB_SDI_NIL_P, KORB_SDI_CLASS, KORB_SDI_INSTANCE_OF_P,
    KORB_SDI_EMPTY_P, KORB_SDI_BYTESIZE, KORB_SDI_SIZE, KORB_SDI_LENGTH, KORB_SDI_FIRST, KORB_SDI_LAST,
    KORB_SDI_ABS, KORB_SDI_EVEN_P, KORB_SDI_ODD_P, KORB_SDI_ZERO_P,
    /* called directly (no body of its own): korb_send_cached skipped, the builtin runs as is */
    KORB_SDI_IS_A_P, KORB_SDI_KIND_OF_P, KORB_SDI_START_WITH_P, KORB_SDI_END_WITH_P, KORB_SDI_KEY_P,
    KORB_SDI_INCLUDE_P, KORB_SDI_RESPOND_TO_P, KORB_SDI_TO_S, KORB_SDI_HASH, KORB_SDI_FROZEN_P,
    KORB_SDI_MATCH_P, KORB_SDI_UPCASE, KORB_SDI_DOWNCASE, KORB_SDI_DUP, KORB_SDI_FORCE_ENCODING, KORB_SDI_FREEZE,
    KORB_SDI_TO_I, KORB_SDI_PUSH, KORB_SDI_POP, KORB_SDI_JOIN0, KORB_SDI_JOIN1, KORB_SDI_CMP, KORB_SDI_TO_SYM,
    KORB_SDI_AREF1, KORB_SDI_AREF2, KORB_SDI_ASET2, KORB_SDI_ASET3, KORB_SDI_POW, KORB_SDI_TO_F, KORB_SDI_TO_INT,
    KORB_SDI_ROTATE_BANG, KORB_SDI_CHOMP_BANG, KORB_SDI_BYTESLICE2, KORB_SDI_UPLUS, KORB_SDI_RINDEX, KORB_SDI_ASCII_ONLY_P,
    KORB_SDI_INSERT, KORB_SDI_B, KORB_SDI_MATCH_OP, KORB_SDI_CASECMP, KORB_SDI_ORD, KORB_SDI_RJUST2, KORB_SDI_KEYS,
    KORB_SDI_IVAR_GET, KORB_SDI_DELETE_AT, KORB_SDI_REVERSE_BANG, KORB_SDI_ENCODING,
    KORB_SDI_ITSELF, KORB_SDI_ALLOCATE,
    /* Proc#call of a plain block run in place (korb_proc_call_inl), any argc; the builtin itself is never called from it */
    KORB_SDI_PROC_CALL,
    /* a literal block's builtin iterator, its loop in the site's SD (node_send_blk only; iter/iters.h) */
    KORB_ITERS(KORB_SDI_BLK_E)
    KORB_SDI_N
};
#undef KORB_SDI_BLK_E
#define KORB_SDI_BLK_FIRST KORB_SDI_BLK_TIMES
#define KORB_SDI_FN_MAX 4   /* builtins one name may stand for (empty?: String / Array / Hash ...) */

/* Block-taking built-in (Array#each, Integer#times, ...).  `block` is a
 * node_entry NODE (NULL = no block given); `def_env` is the caller frame base
 * holding the block's captured outer vars.  The method drives the block via
 * korb_block_yield. */
typedef RESULT (*korb_method_blk_fn)(CTX *c, korb_value *slots, korb_ref self,
                                     korb_slice args, struct Node *block, korb_value *def_env,
                                     korb_value *captured_self);

struct korb_node_arena;
struct korb_method {
    uint32_t mid;            /* interned name (current; changes on alias) */
    uint32_t orig_mid;       /* name at original definition; survives alias (for #original_name) */
    uint8_t  visibility;     /* 0 public / 1 private / 2 protected */
    uint8_t  kind;           /* enum korb_method_kind */
    uint8_t  uses_block;     /* ISEQ: reserves 2 frame-top cells for yield/block_given? */
    uint8_t  uses_backref;   /* ISEQ: the body can touch `$~`, so the invoke saves the caller's */
    uint8_t  is_simple;      /* ISEQ: fixed positional arity, no rest/opt/post/kw/block —
                              * eligible for the streamlined korb_invoke_simple path. */
    uint8_t  sdef;           /* written `def recv.m`: a def/undef in its body acts on the lexical
                              * cref, not on this singleton (korb_body_cref).  In is_simple's pad. */
    uint8_t  simple_blk;     /* ISEQ: is_simple's shape but uses the block (korb_invoke_blk).  In the pad too. */
    int32_t  params_cnt;     /* total positional (req+opt); -1 = variadic (builtins only) */
    uint32_t req_cnt;        /* ISEQ: required positional count (== params_cnt if no opts) */
    uint32_t post_cnt;       /* ISEQ: post (after-rest) required params; slots at rest_slot+1.. */
    int32_t  rest_slot;      /* ISEQ: *rest local slot (collects surplus positionals), -1 none */
    uint32_t locals_cnt;     /* ISEQ: frame size (params first, +2 if uses_block) */
    uint32_t attr_ivar;      /* ATTR_R/W: the @ivar symbol id */
    uint8_t  hidden;         /* koruby's own `__` plumbing (C builtins, prelude defs at boot): reflection skips it */
    uint8_t  vis_clone;      /* made by `public :m` & co. for an inherited m: a redefinition in its owner
                              * reaches it (CRuby's ZSUPER entry), see korb_vis_clone_refresh */
    uint8_t  zsuper_gone;    /* a vis_clone whose source is gone: an UNDEF to dispatch, still listed (CRuby's ZSUPER) */
    uint8_t  gc_named;       /* an orphan a frame / env named during this major GC (korb_node_gc_orphan) */
    uint8_t  pinned;         /* a live Method/UnboundMethod was made from this entry: a redefinition
                              * must leave it intact (korb_class_method_slot orphans it instead) */
    uint8_t  retired;        /* a top-level `def` this entry shadowed is gone: a bare-name call must
                              * fall through to Object/Kernel.  The entry STAYS in vm->methods so the
                              * GC keeps forwarding its owner / dm_proc / refine_set — live frames and
                              * envs still name it through their identity cell. */
    uint8_t  no_block;       /* ISEQ: declared `&nil` (Ruby 4.1) — passing a block is an ArgumentError.
                              * Sits in the pad before `body` so no other field's offset moves. */
    uint8_t  ruby2_kw;       /* Module#ruby2_keywords: a kwargs Hash this method collects into its
                              * *rest keeps the persistent R2K mark, so re-splatting it is keywords.
                              * KORB_R2K_FWD: `def m(a, ...)` — the Hash never fills a positional parameter. */
#define KORB_R2K_FWD 2u
    uint8_t  mro_occ;        /* nonzero only on the copies korb_method_occ makes (occ_key says which occurrence of `owner`);
                              * 2: a copy a late mix took off its chain (korb_occ_split_late) */
    uint8_t  core;           /* defined by the prelude: a redefinition gets a fresh entry (a frame may be running it) */
    uint8_t  c_like;         /* a prelude method that is C in CRuby: reflection shows it as one (no names, no location) */
    int8_t   c_arity;        /* with c_like: CRuby's arity (n, or -1 / -2) */
    uint8_t  sdi_k;          /* the AOT inline send (enum korb_sdi) this entry is the builtin of, 0 = none (korb_sdi_init);
                              * every write of kind / rfn / rbfn clears it.  In the pad before `body`. */
    uint8_t  blk_unused;     /* ISEQ: never yields / takes &b / ... / super: a block passed to it may be ignored (warning) */
    uint8_t  aliased;        /* an alias shares this definition: redefining either name does not warn (CRuby's alias_count) */
    struct Node *body;       /* ISEQ */
    /* 呼び出しの入口。どちらも同じ本体ノードを指し、AOT が焼くのはこちら側。
     * 充填時に (site の argc, callee の形状) で片方を選んで cc/ic に載せる。 */
    struct Node *simple_entry;   /* node_simple_entry: 固定位置引数のみ。無ければ NULL */
    struct Node *blk_entry;      /* simple_blk の、ブロック付きの呼び出し用の node_simple_entry（上の 3 セルは呼ぶ側が書く）。無ければ NULL */
    struct Node *kw_entry;       /* 全キーワードを宣言順に渡す呼び出し用の node_simple_entry（キーワードのセルを位置引数として数える）。無ければ NULL */
    struct Node *kwd_entry;      /* キーワードを 1 つも渡さない呼び出し用の node_simple_entry（各キーワードに既定値を入れてから本体）。無ければ NULL */
    struct Node **rest_entries;  /* rest を持つメソッドの、位置引数 req_cnt + i 個の呼び出し用の入口（[i]、i < KORB_REST_ENTRIES）。充填で作る */
    uint8_t occ_k;               /* with KORB_OCC_BEFORE in occ_key: which of the occurrences mixed in by serial s it runs as (0 = the first) */
    uint8_t entry_lazy;          /* bit 0: blk_entry、bit 1: kw_entry を最初にそれを使う充填で作ってよい（korb_blk_entry_of / korb_kw_entry_of） */
#define KORB_ELAZY_REFSIMPLE 4u   /* EXPERIMENT REFIC: is_simple's shape, cleared because the method has a refine_set */
    /* struct Node *complex_entry;  — opt/rest/post/kw 用 (未実装、次段) */
    korb_value owner;             /* defining class/module (super's def_class), nil for a global fn.
                              * Manually GC-forwarded (entry is immortal libc, so the class
                              * visitor + roots forward this field — like const_vals).  owner/mid
                              * never change, so a frame-held entry yields a live owner + stable mid. */
    korb_value super_owner;       /* where `super` resumes from, when that is NOT `owner`: an alias
                              * keeps the ORIGINAL defining class here (CRuby's defined_class),
                              * so `super` from Alias3#name3 continues after Alias2, not after
                              * Alias3.  nil = use owner.  Manually GC-forwarded next to owner. */
    korb_value dm_proc;           /* KORB_METHOD_DM: the define_method Proc (env pre-closed). nil otherwise.
                              * Manually GC-forwarded next to owner (entry is immortal libc). */
    korb_value refine_set;        /* refinements active where this method was defined (CTX.refinements
                              * snapshot), nil for the usual case.  Installed on the callee by
                              * korb_invoke_method.  Manually GC-forwarded next to owner. */
    korb_value def_cref;          /* the cref an eval'd String installed while this `def` ran (nil otherwise).
                              * It is what `eval("def ...", binding)` inside the method must land on, and
                              * the ONLY thing separating `obj.instance_eval("def m; binding; end")` (cref =
                              * obj's singleton) from `TOPLEVEL_BINDING.eval("def self.m; binding; end")`
                              * (cref = Object, though the owner is main's singleton).  Forwarded next to owner. */
    korb_value cvar_cref;         /* defined in instance_eval(String) code: @@'s class there (false = toplevel), nil otherwise */
    struct Node **opt_defaults;  /* ISEQ: default-value exprs for optionals (len = params_cnt-req_cnt), NULL if none */
    struct Node **opt_entries;   /* ISEQ with optionals only: [argc - req_cnt] = a node_simple_entry that sets the missing
                                  * defaults, then runs the body (korb_opt_entries_build); NULL if none */
    void *kw_info;           /* ISEQ: struct korb_kw_info * (keyword params), NULL if none */
    void *param_info;        /* ISEQ: struct korb_param_info * (full param list for #parameters), NULL if none — cold-read only */
    void *locals_info;       /* ISEQ: struct korb_locals_info * (local names by slot), NULL if none — cold-read only */
    korb_builtin_fn bfn;     /* BUILTIN (global C fn) */
    /* CFUNC (receiver-dispatch builtin): arity in params_cnt (-1 = variadic),
     * takes_block in uses_block.  rbfn used when uses_block, else rfn. */
    korb_method_fn     rfn;
    korb_method_blk_fn rbfn;
    /* Backtrace memos, both on the unwind path (a raise-heavy program walks the
     * same frames over and over).  bt_file: the def's source file — resolving it
     * scans the srcloc table.  bt_label: the interned "Owner#name", rebuilt when
     * an alias or a constant assignment may have (re)named the owner. */
    const char *bt_file;
    const struct Node *bt_file_node;   /* the body bt_file was resolved from: a redefinition reuses this entry with a new body */
    const char *bt_label;
    const char *label_src;   /* define_method(name, other_method): that method's label (interned), which a
                              * backtrace shows instead of this entry's own (CRuby 4.1) */
    uint32_t    bt_label_mid;
    korb_value       bt_label_owner;   /* compared only, never dereferenced (a copy re-owned by alias / module_function must not keep the memo) */
    uint64_t    bt_label_serial;
    struct korb_method *occ_next;   /* the copy running as the next occurrence (korb_method_occ), or NULL */
    const char *def_file;    /* attr_*: where the call that made it was written (#source_location); NULL otherwise */
    uint32_t    def_line;
    uint32_t    occ_key;     /* a copy's occurrence: KORB_OCC_POS | k (the k-th of owner in the receiver's MRO), or KORB_OCC_BEFORE | s:
                              * the occ_k-th of those mixed in by serial s (one a frame was running when a later mix put another in front) */
};
#define KORB_OCC_POS    0x80000000u
#define KORB_OCC_BEFORE 0x40000000u
#define KORB_OCC_SPLIT  0x20000000u   /* with BEFORE: the entry itself the mix moved out (not a copy on an occ_next chain) */

struct korb_bt_entry {       /* one unwind frame for the uncaught-exception report */
    uint32_t line;
    const char *name;        /* CRuby 3.4 frame label: "Object#foo" / "C.bar" / "<main>" */
    const char *file;        /* the frame's source file (NULL = the file being run) */
    uint8_t borrow_line;     /* a prelude frame: takes the line, not just the file, of the frame below */
};

/* One live Ruby frame, as the backtrace walk reads it back out of the frames
 * themselves (node.h, "Frame link").  Nothing on the call path maintains a
 * copy: the walk IS the record. */
struct korb_frame_rec {
    const char *file;    /* the frame's source file; NULL = the file being run */
    const char *label;   /* interned (immortal): "Object#foo", "block in C#bar", "<main>" */
    uint32_t line;       /* this frame's own position */
    uint32_t kind;       /* the KORB_FID_* tag in the frame's identity cell */
    uint32_t mid;        /* a method frame's name id (0 for every other kind) */
};
#define KORB_FSTACK_MAX 4096u      /* backtrace depth cap, like CRuby's */

/* CRuby-compatible MT19937 state (624-word vector + cursor); defined here so the
 * vm can embed the Kernel#rand default generator.  Operations: builtins/random.c. */
typedef struct KorbMT { uint32_t mt[624]; uint32_t mti; } KorbMT;

/* Weak identity side table: obj[i] is a weak key (dropped after the GC that
 * finds it dead, moved otherwise — korb_weak_walk), val[i] is a strong edge, or in objivar an
 * ephemeron: reached only while its key is (korb_ephemeron_walk), renamed with the key.
 * idx maps an address to i + 1 and is rebuilt once addresses are final. */
typedef struct korb_wtab {
    korb_value    *obj;
    korb_value    *val;
    uint32_t  cnt, capa;
    uint32_t *idx;
    uint32_t  idx_mask;
} korb_wtab;

/* ObjectSpace::WeakMap entries of every map, as (map, key, value) rows where all
 * three are weak: korb_weak_walk drops a row once any of them is collected.
 * idx maps hash(map, key) to row + 1 (open addressing), rebuilt after a GC. */
#define KORB_ORPHAN_GC_BYTES ((size_t)8 << 20)   /* entry bytes orphaned since the last major GC before one is asked for (korb_vm_orphan_method) */
#define KORB_FIBER_GC_EVERY 4096u   /* fibers made since the last GC before one is asked for (builtins/fiber.c) */
/* dead stacks kept for the next fiber / thread: as many as a GC frees at once, or each new one maps again (trials/2026-11-22-koruby-fiber-pool) */
#define KORB_STACK_POOL_N KORB_FIBER_GC_EVERY
typedef struct korb_wmap {
    korb_value    *map, *key, *val;
    uint32_t  cnt, capa;
    uint32_t *idx;
    uint32_t  idx_mask;
} korb_wmap;
/* ObjectSpace::WeakKeyMap rows: the map and the key are weak (the post-mark sweep moves or drops them), `hash` is the key's #hash taken at
 * insert, `cell` is the 1-element Array that holds the value (the map's @cells keeps it alive; the sweep empties it when the key dies).
 * idx maps (map, hash) to row + 1 (open addressing, backward-shift delete), rebuilt after a GC. */
typedef struct korb_wkmap {
    korb_value *map, *key, *cell;
    uint64_t   *hash;
    uint32_t    cnt, capa;
    uint32_t   *idx;
    uint32_t    idx_mask;
} korb_wkmap;
/* The reverse index of the iclass chain (stage 4): a row (mod, klass) for every module that entered klass's chain, so that a later
 * include / prepend into mod can reach every class and module that has it (CRuby's RCLASS_SUBCLASSES of a module).  Both are weak (the
 * post-mark sweep drops dead ones and renames moved ones); rows of one mod are kept in the order they were added, linked by `next`. */
typedef struct korb_incl {
    korb_value *mod, *klass;
    uint32_t   *next;                 /* the next row of the same mod + 1, 0 = last */
    uint32_t   *ser;                  /* the serial of the entry in the includer's run (each entry of a run carries one: its iclass identity) */
    uint32_t    cnt, capa;
    korb_value *hmod;                 /* open addressing by mod: its first / last row + 1 */
    uint32_t   *hhead, *htail;
    uint32_t    hmask, hcnt;
} korb_incl;

struct korb_noderow { const void *key; korb_value val; };
struct korb_nodetab { struct korb_noderow *rows; uint32_t cnt, cap; };   /* keyed by node address; rows die with the node's unit */
/* the regex library's entry points (koruby_regex.so): it cannot reach koruby's heap */
struct korb_re_match;
typedef struct { int (*fn)(const char *, size_t, unsigned); } korb_nogc_re_valid;
typedef struct { const char *(*fn)(void); } korb_nogc_re_msg;
typedef struct { int (*fn)(const char *, size_t, unsigned, const char *, size_t, size_t, struct korb_re_match *); } korb_re_exec_fn_t;
typedef struct { int (*fn)(const char *, size_t, unsigned, unsigned *, unsigned *); } korb_re_handle_fn_t;
typedef struct { int (*fn)(unsigned, unsigned, const char *, size_t, size_t, struct korb_re_match *, const void *); } korb_re_exec_h_fn_t;
typedef struct { const char *(*fn)(const char *, size_t, unsigned, int, int *, uint32_t *); } korb_re_named_fn_t;
typedef struct { int (*fn)(const char *, size_t, unsigned, const char *, size_t, int *, int); } korb_re_name_groups_fn_t;
typedef struct { void (*fn)(const void *); } korb_nogc_re_floor;
typedef struct { void (*fn)(double); } korb_nogc_re_timeout;
typedef struct { int (*fn)(const char *, size_t, unsigned, unsigned, const char *, size_t, size_t, struct korb_re_match *); } korb_re_exec_sch_fn_t;
typedef struct { int (*fn)(const char *); } korb_nogc_re_scheme_of;
/* node.def operand types handled by type (koruby_gen.rb OPERAND_TYPES); korb_lit is korb_lit_slot_t below */
typedef uint32_t korb_id;               /* an interned symbol ID */
typedef uint32_t korb_line;             /* a source line, for diagnostics only (korb_flink is the frame link word) */
typedef const char *korb_id_list;       /* korb_id[] packed in bytes; its length is another operand */
typedef const char *korb_id_scope;      /* node_binding's [L, ns..., (korb_id, depth, slot)*] */
/* literal table: a GC root per literal object, owner NULL = free.  `v` first (a cell's address is &v). */
#define KORB_LIT_CHUNK 254
struct korb_lit_cell { korb_value v; void *owner; };   /* owner: the node's field; free: the next free cell | 1 */
#define KORB_LIT_FREE_P(cell) (((uintptr_t)(cell)->owner & 1) != 0)
struct korb_lit_chunk { struct korb_lit_chunk *next; uint32_t used; struct korb_lit_cell cells[KORB_LIT_CHUNK]; };
#if ARO_GC_HAS_PIN_SPACE
typedef korb_value korb_lit_slot_t;    /* the object is pinned: the node holds the value, the cell only roots it */
#define KORB_LIT_GET(f) (f)
#else
typedef korb_value *korb_lit_slot_t;   /* the object moves: the node holds its cell */
#define KORB_LIT_GET(f) (*(f))
#endif
struct korb_lit_pend { korb_value *cell; char *bytes; uint32_t len; };
struct korb_vm {
    /* symbol intern table: id -> name (libc strings, never freed).  `sym_lens`
     * caches each name's length; `sym_hash` is an open-addressing index
     * (slot -> id+1, 0 = empty) for O(1) intern instead of a linear strlen scan. */
    const char **sym_names;
    uint32_t *sym_lens;
    /* Per-symbol encoding (a KORB_ENC_* index).  A Symbol keeps the encoding of
     * the String it came from, and the intern key is (bytes, encoding) — the same
     * bytes tagged ISO-8859-1 and BINARY are two distinct Symbols.  An ASCII-only
     * name is always US-ASCII whatever its source String was tagged (CRuby), so
     * every name interned from C lands on a single canonical id. */
    uint8_t *sym_encs;
    uint32_t *sym_hash;
    uint32_t sym_cnt, sym_capa, sym_hash_cap;
    uint16_t *sym_memo, sym_memo_none; uint32_t sym_memo_capa;   /* per-symbol KORB_SYMM_* bits: the parse's name-table lookups, once per name */
    /* korb_intern_lit: a C string literal's (address, length) → its id; symbols are never freed */
    struct korb_ilit_ent { const char *p; uint32_t len, id; } ilit[512];

    /* IO fd table: an IO/File object holds its index in the @__io_fp ivar; the
     * FILE* lives here (raw C pointers, not korb_values → no GC scan/forward). */
    struct KorbIORep **io_reps;   /* open streams (libc-stable reps; the IO object holds the index) */
    uint32_t io_cnt, io_capa;
    korb_value *io_owner;         /* io_owner[idx]: the IO object (weak: korb_weak_walk closes a dead one's fd), 0 = none */
    uint32_t io_owner_capa;

    /* global function table (no-receiver calls: puts, p, user `def foo`) */
    struct korb_method **methods;
    uint32_t method_cnt, method_capa;
    /* entries a redefinition pushed out of a class table while a Method still
     * pins them: immortal, and their korb_value fields stay roots (AROH_VISIT_ROOTS) */
    struct korb_method **orphans;
    uint32_t orphan_cnt, orphan_capa;
    size_t orphan_ext;   /* entry bytes orphaned since the last major GC, counted as external pressure (korb_vm_orphan_method) */
    struct korb_node_arena *node_arena;   /* where AST nodes live (node.c) */
    struct korb_method **orphan_sorted;   /* major GC: the orphans by address (korb_node_gc_orphan) */
    uint32_t orphan_sorted_cnt;
    uint64_t method_serial;  /* bumped by def — invalidates the caches that are not in the registry below */
    uint32_t quar_max;       /* dead classes held back before their addresses are released (KORUBY_QUAR) */
    uint64_t quar_flushes;   /* releases: each clears the caches keyed on a class address (korb_quar_release) */
    struct korb_supcache **screg;   /* the super sites' caches, from their first fill */
    uint32_t screg_n, screg_cap;
    struct korb_inlcache **icreg;   /* by mid: the inline caches that resolve it (korb_ic_register), flushed when it changes */
    struct korb_inlcache *icreg_any;   /* send(:name) sites' caches: flushed by every change */
    uint32_t icreg_cap;
    uint32_t *icreg_used, icreg_used_n, icreg_used_cap;   /* the mids whose list is listed (not NULL) since the last flush_all: what it walks */
    uint32_t vis_clone_cnt;  /* korb_method.vis_clone entries made: 0 → a def need not look for them */
    uint32_t perf_warn_mid;  /* an Integer/Float basic op just redefined: method_added warns (Warning[:performance]) */
    const char *perf_warn_cname;   /* … and its class's name */
    uint8_t  perf_warned[16];      /* korb_perf_bops already redefined: CRuby warns once each */
    uint8_t *mid_looked;     /* [mid]: some method lookup asked for it, so a cache may hold it (korb_mid_looked) */
    uint8_t *mid_undefed;    /* [mid]: an undef tombstone named mid exists somewhere (korb_method_undefed_p's fast no) */
    uint32_t mid_undefed_cap;
    uint32_t mid_looked_cap;
    uint8_t *mid_refined;    /* [mid]: some refinement module has an entry named mid (korb_refined_find's fast no; EXPERIMENT REFMID) */
    uint32_t mid_refined_cap;
    /* how many `undef :send` / :__send__ / :public_send (send_undef_cnt) and
     * `undef :new` (new_undef_cnt) tombstones exist.  Those names are
     * special-dispatched (no table entry), so the dispatch has to look for a
     * tombstone — but only once a program has actually made one. */
    uint32_t send_undef_cnt;
    uint32_t undef_cnt;      /* every undef tombstone ever made: 0 = korb_method_undefed_p is false everywhere */
    /* korb_const_index (first row named `name`, any owner): the table only appends and
     * tombstones, so a hit stays valid while that row keeps the name; a miss while
     * const_cnt is unchanged */
    struct { uint32_t name, idx, cnt; } cgc[512];
    uint32_t new_undef_cnt;
    /* Integer/Float/Symbol/nil/true/false #to_s as booted: "#{x}" formats those in C while every one is still
     * that function (rechecked when method_serial moves; s2s_ok caches the answer for s2s_serial). */
    korb_method_fn s2s_fn[6];
    uint64_t s2s_serial;
    bool     s2s_ok;
    uint32_t depw_verbose_ci1, depw_cats_ci1, depw_sym;   /* EXPERIMENT UNCHILLQ: const rows (+1) of $VERBOSE / Warning::CATEGORIES__, :deprecated */
    uint64_t reach_serial;   /* Range#each still the booted one (to_a / last(n) count in C), cached for that method_serial */
    bool     reach_ok;
    /* bumped whenever constant *resolution* could change: a new (name, owner)
     * entry, a remove_const, or an include/prepend/extend that alters an
     * ancestry.  Reassigning an existing constant does not move its index, so it
     * does not need one. */
    uint64_t const_serial;
    korb_value puts_fwd_out;      /* transient: the $stdout whose own #puts Kernel#puts is running (its `super` must write) */
    korb_value super_new_skip;    /* transient: the singleton whose `def self.new` is
                              * super-ing right now — korb_send_impl skips that
                              * override once so the default allocator runs.
                              * Set/cleared around one send; never live across GC
                              * user code (GC-visited as a root regardless). */
    korb_value top_self;          /* the one `main` every file's top level runs as (CRuby's ruby_top_self),
                              * so `def self.x` in a required file lands on TOPLEVEL_BINDING.receiver.
                              * 0 until the program's frame is built. */
    uint32_t class_serial;   /* monotonic id handed to each new class (see KorbClass.serial) */
    uint32_t boot_class_serial;   /* class_serial when the prelude finished: classes up to it are koruby's own */
    bool c_subclasses_filed;      /* Class#subclasses has filed the classes made in C (set.c) */
    struct Node **refine_cross;   /* blocks handed to a method under another refinement set (their yields switch back) */
    uint32_t refine_cross_cnt, refine_cross_cap;
    uint32_t boot_sym_cnt;        /* sym_cnt when the prelude finished: an @__x named before it is koruby's own */
    uint32_t boot_repo_from, boot_repo_end;   /* code repo the boot registered (rubygems, -r): a PG bake makes them no PGSD */
    bool parse_inst_eval;         /* the eval(String) being parsed is instance_eval's: its Module.nesting is headed by the receiver */
    bool parse_anon_cref;        /* the eval(String) being parsed runs under an unnamed class (class_eval) */
    bool parse_wide_call;         /* the eval'd string has a call with more arguments than CRuby's VM stack holds */
    bool parse_cref_top;          /* … or under the top-level cref (Kernel#eval of a top-level binding) */
    int32_t parse_eval_trio;      /* … in a method keeping its block: that block trio's frame offset (-1: none) */
    struct korb_file_locals { uint32_t fsym; const struct korb_locals_info *li; } *file_locals;   /* a file's top-level local names (Proc#binding) */
    uint32_t file_locals_cnt, file_locals_cap;
    const struct korb_locals_info **eval_locals;   /* an eval string's own locals, by KORB_FID_EVAL_LOCALS */
    uint32_t eval_locals_cnt, eval_locals_cap;
    uint32_t *eval_locals_epoch;      /* the last major GC that saw a frame / env with this number */
    uint32_t *eval_locals_free; uint32_t eval_locals_nfree, eval_locals_free_cap;
    struct korb_shtrans_ent { uint32_t shape, sym, child; } *shtrans;   /* (shape, ivar) → child shape (korb_shape_transition) */
    uint32_t time_iv[8];        /* @__t / @__ns / @__subns / @__utc / @__off / @__tz / @__offx / @__s: interned once (every Time method reads them; korb_intern_lit's address-keyed cache can thrash on two of them) */
    bool num_to_f_redefined;        /* Integer#to_f / Rational#to_f reopened: Math sends it (rb_to_float's basic_to_f_p) */
    bool exc_backtrace_redefined;   /* some Exception class reopened #backtrace: raise sends it (rb_get_backtrace) */
    bool exc_set_backtrace_redefined;   /* … or #set_backtrace: the captured backtrace is handed to it (setup_exception) */
    bool exc_initialize_redefined;   /* #initialize defined on a builtin exception class: korb_raise sends it (rb_class_new_instance) */
    bool class_new_redefined;   /* Class#new defined again or in a refinement of Class: traced, `X.new` is Class#new's c_call */
    bool str_freeze_redefined;      /* String#freeze reopened: "lit".freeze sends it (opt_str_freeze) */
    bool str_uminus_redefined;      /* String#-@ reopened: -"lit" sends it (opt_str_uminus) */
    bool cmp_redefined;             /* <=> reopened on Integer/Float/String/...: Array#<=> sends it per element */
    /* the newest parse of every path (korb_note_source): Location#source_range */
    struct korb_srcrec { uint32_t fsym; uint8_t kind; int32_t first_line; uint64_t digest; char *src; uint32_t len; } *srcrecs;
    uint32_t srcrec_cnt, srcrec_cap;
    uint32_t *srcrec_ix, srcrec_ix_cap;   /* path symbol -> its record + 1 */
    bool keep_script_lines;      /* RubyVM.keep_script_lines: eval keeps its source */
    /* set the first time a `using` activates a refinement (docs/refinements.md).
     * Same deopt-flag pattern as basic_op_redefined: while false the dispatch
     * paths are untouched; once true the inline/call caches stop being filled so
     * every site re-resolves and can consult the active refinements. */
    bool refinements_active;
    bool cfunc_sigs_done;   /* prelude/cfunc_sigs.rb applied (at the first reflection read: KORB_CFUNC_SIGS_ENSURE) */
    bool copy_hook_user;    /* a user defined initialize_copy / _dup / _clone somewhere (after boot) */
    /* set once ObjectSpace.define_finalizer has registered anything.  Same
     * deopt-flag shape: while false, #clone never calls back into the Ruby-side
     * finalizer registry to copy an entry. */
    bool finalizers_active;
    /* prelude has finished: user code may now shadow a global builtin
     * (`module Kernel; def require`) — see korb_class_method_slot. */
    bool boot_done;
    /* user code defined, on Enumerable/Comparable/..., a method koruby keeps on a
     * core class (reflect_owner.h): dispatch must look there (korb_mcache_find) */
    bool reflect_owner_redef;
    korb_value kernel_mod;        /* the Kernel module, cached by korb_relocate_object_methods */
    korb_value cfunc_sigs;        /* prelude/cfunc_sigs.rb's [mod, "#name arity .name arity ...", ...] until applied (0 = none) */

    /* constants (class names): parallel name→value arrays.  `const_vals` holds
     * GC objects (classes) and is root-scanned by AROH_VISIT_ROOTS.
     * `const_owners` is the lexically-defining module/class (nil = top-level),
     * for Module#constants; also root-scanned (owners are classes). */
    uint32_t *const_names;
    korb_value    *const_vals;
    uint32_t  tilde_idx1;            /* const-table index of "$~", +1 (0 = not resolved yet) */
    uint32_t  litre_idx1;            /* same for "$__litre", the String patterns' Regexps (builtins/regexp.c) */
    uint32_t  litre_next;            /* its next slot to replace once full */
    uint32_t  lastline_idx1;         /* the same for "$_" */
    korb_value    *const_owners;
    uint32_t  const_cnt, const_capa;
    uint32_t *const_free;            /* tombstoned rows (remove_const, a dead owner): reused by the next new constant */
    uint32_t  const_nfree, const_free_capa;
    /* Open-addressed index over the table above: (name_sym, owner class serial)
     * → entry+1.  The table is append-only apart from remove_const, so the index
     * is grown in step with it and only trusted while `cidx_n == const_cnt`.
     * Without it every miss walks the whole table — 65% of a rouge spec's time,
     * because a `class X < BasicObject` body reaches Object only through
     * const_missing → Object.const_get (delegate.rb's `case target when Object`). */
    uint32_t *cidx;
    uint32_t  cidx_mask, cidx_n;
    /* literal table (docs/literal_serialize.md): one cell per node_lit_obj.  Chunked: a cell never moves. */
    struct korb_lit_chunk *lit_chunks;
    struct korb_lit_pend *lit_pend;   /* cells registered by a parse, not filled yet (korb_lit_fill) */
    uint32_t  lit_pend_cnt, lit_pend_capa;
    struct korb_lit_cell *lit_free;   /* released cells: the scan for one was quadratic in a loop of evals */
    /* frozen String-literal pool (--enable-frozen-string-literal / the magic
     * comment): equal literals share one frozen object, as CRuby's fstring
     * table does.  Root-scanned alongside flit_vals. */
    korb_value    *fstr_vals;
    uint32_t  fstr_cnt, fstr_capa;
    uint8_t  *fstr_pin;               /* [slot]: a node / a symbol holds this slot's number (korb_fstr_slot): a root.  Others are weak (korb_fstr_sweep) */
    uint32_t *fstr_free;              /* slots whose String died: reused by the next entry */
    uint32_t  fstr_nfree, fstr_free_capa;
    uint32_t  fstr_idx_used;          /* index slots taken, live or tombstone (a dead entry's slot stays) */
    uint32_t *fstr_idx;               /* open-addressing index into fstr_vals (entry+1, 0 = empty) */
    korb_value hkey_cache[256];       /* frozen copies of short mutable String hash keys, shared by content (0 = empty) */
    uint32_t *sym_fstr;               /* [symbol id]: its name's fstr_vals slot + 1 (Symbol#name / #to_s), 0 = not yet */
    uint32_t sym_fstr_cap;
    /* `/#{x}/o`: the Regexp each such node built the first time, keyed by the node */
    const struct Node **once_keys;
    korb_value    *once_vals;
    uint32_t  once_cnt, once_capa, once_nfree;
    uint32_t  fstr_idx_mask;
    uint32_t *lit_hs;                 /* hashes of every string literal parsed (0 = empty): -str adopts a receiver no literal has */
    uint32_t  lit_hs_cnt, lit_hs_mask;

    /* Per-object data with no slot in the object, as weak identity tables
     * (korb_wtab): generic @ivars of String/Array/Hash/...
     * (val = a Hash {sym=>val}), and #object_id (val = the Fixnum id). */
    korb_wtab sub_owners;         /* classes with a #subclasses list: weak keys; their lists hold tagged (weak) entries */
    korb_wtab objivar;
    korb_wtab oid;
    korb_wmap wmap;           /* ObjectSpace::WeakMap (no GC edges at all) */
    korb_wkmap wk;            /* ObjectSpace::WeakKeyMap rows (weak map / key, see korb_wkmap) */
    korb_incl incl;           /* chain reverse index (see korb_incl) */
    uint32_t incl_serial;     /* the last serial given to an entry of a chain run */
    korb_wtab fin;            /* define_finalizer: weak obj => [id, callable, ...] */
    korb_value *fin_ready;    /* the lists of the objects a GC found dead, to run (GC roots) */
    uint32_t  fin_ready_n, fin_ready_capa;
    bool      fin_running;
    uint64_t  oid_next;
    /* cached frozen result of nil/true/false #to_s (CRuby returns the same frozen
     * object each call).  KORB_NIL until first use; GC roots (AROH_VISIT_ROOTS). */
    korb_value     str_nil_to_s, str_true_to_s, str_false_to_s;

    /* B3 escape: a frame's open KorbEnv (if any) lives in its EP cell base[-2]
     * (clean even pointer, GC-rooted via the slot scan); closed (slots->vals
     * copied) by that frame's return.  No global registry. */

    /* Regexp engine: lazily dlopen'd koruby_regex.so (→ libastrogre.so).  re_fn is
     * the koruby_re_exec entry, or (void*)-1 if the .so failed to load; the named/
     * valid helpers share the same handle. */
    korb_re_exec_fn_t re_fn;         /* koruby_re_exec */
    korb_re_named_fn_t re_named_fn;   /* koruby_re_named */
    korb_re_name_groups_fn_t re_name_groups_fn;   /* koruby_re_name_groups */
    korb_nogc_re_valid re_valid_fn;   /* koruby_re_valid */
    korb_nogc_re_msg re_err_fn;       /* koruby_re_error — why the last compile failed */
    korb_nogc_re_floor re_floor_fn;   /* koruby_re_set_stack_floor */
    korb_re_handle_fn_t re_handle_fn;  /* koruby_re_handle (NULL with an older engine) */
    korb_re_exec_h_fn_t re_exec_h_fn;  /* koruby_re_exec_h */

    /* exception etype → constant name (class looked up via the const table, so
     * no separate GC root needed).  Index by enum korb_etype. */
    uint32_t  exc_name[24];
    /* korb_class enum → builtin class constant name (Integer/String/...). */
    uint32_t  class_name[KORB_NCLASS];
    /* korb_class enum → const-table index of its class object (append-only table,
     * so the index is stable; const_vals[idx] is forwarded by GC).  O(1) access
     * to a builtin's class object for receiver dispatch. */
    uint32_t  class_obj_idx[KORB_NCLASS];

    /* Enumerator::Yielder class (block arg of Enumerator.new); KORB_NIL until
     * the enum init runs.  A GC root (forwarded in AROH_VISIT_ROOTS). */
    korb_value     yielder_class;
    korb_value     vis_clone_holders;    /* Array of the classes / refinements holding a korb_method.vis_clone (or nil) */
    korb_value     top_refinements;      /* Hash: file symbol (Integer) => the set its top-level `using` made (or nil) */
    struct korb_nodetab dmref;           /* block body entry => its lexical set: a define_method'd body, a block / class body that ran `using` */
    struct korb_nodetab blkdef;          /* has_def block entry => the eval definee it was handed under (korb_note_blk_definee) */
    korb_value     sym_proc_cache[64];   /* Symbol#to_proc's Procs by id (CRuby's sym_proc_cache: the same Proc back) */
    uint32_t       sym_proc_mid[64];
    /* Active streaming-each sink for a (possibly infinite) generator enumerator.
     * When non-NULL, Enumerator::Yielder#<< feeds each value straight to a user
     * block and honours break/StopIteration instead of materializing into an
     * array.  Points at a C struct on the driving frame's stack (save/restore
     * for nesting); the pointer is not GC-visited — the sink's break value is
     * written to a rooted slot the struct references. */
    struct korb_gen_sink *gen_sink;
    /* Enumerator::Lazy class (reported as the class of lazy-mode enumerators);
     * set once at init.  A GC root (forwarded in AROH_VISIT_ROOTS). */
    korb_value     lazy_class;

    /* per-core-class built-in method tables (receiver dispatch x.foo).
     * Each a flat {mid, fn, arity} list. */
    struct korb_cmethod {
        uint32_t mid; korb_method_fn fn; korb_method_blk_fn bfn;
        int32_t arity; uint8_t takes_block;
    } *cmethods[KORB_NCLASS];
    uint32_t cmethod_cnt[KORB_NCLASS], cmethod_capa[KORB_NCLASS];

    /* in-flight raise backtrace (filled during unwind; libc only — the
     * unwind path must not allocate GC memory while the exception rides
     * in RESULT.value) */
    struct korb_bt_entry *bt;
    uint32_t bt_cnt, bt_capa;
    bool fscratch0_internal;   /* the innermost live frame sat in an <internal:...> file (rubygems' require wrapper) */

    /* Fiber support: list of all live fibers (suspended ones' value-stacks are
     * GC roots), the currently-running fiber (NULL = main), the main stack's
     * saved scan bounds while a fiber runs, and the trampoline hand-off. */
    struct KorbFiberRep *fiber_list;
    uint32_t fiber_new_since_gc;       /* Fiber.new calls since the last GC (korb_fiber_new asks for one) */
    uint32_t fiber_stacks_live;        /* fibers holding stacks (taken in korb_fiber_new, given back on release / destroy) */
    uint32_t hw_check;                 /* KORUBY_HW_CHECK=N: every GC, abort on a non-zero slot in [high water, +N) */
    uint32_t fiber_pool_max;           /* RUBY_SHARED_FIBER_POOL_MAXIMUM_COUNT, 0 = none; UINT32_MAX until read */
#define KORB_FNAME_ENC_EVAL 0x80000000u   /* load_fname_enc flag: set by eval and friends (an ASCII-only name keeps the encoding) */
    uint32_t load_fname_enc;         /* while require runs: its name's encoding (__FILE__ of the file it parses), else 0 */
    uint64_t fiber_serial;             /* last KorbFiberRep.fid handed out */
    struct KorbFiberRep *root_fiber;   /* stand-in rep for the main stack (Fiber.current) */
    struct KorbFiberRep *running_fiber;
    struct KorbFiberRep *starting_fiber;
    korb_value *main_slots, *main_slots_top;
    korb_value *main_slots_hw;        /* the parked root stack's high water (its residue above the top is cleared at GC) */

    /* green threads (Thread) — docs/io_design.md。cur_thread == NULL は
     * thread サブシステム未起動 (最初の Thread API 使用で boot): それまで
     * fast path はゼロコスト。rep は libc-stable、解放しない。 */
    struct korb_thread *thread_list;   /* 全 rep (GC scan 用) */
    struct korb_thread *cur_thread;    /* RUNNING (NULL = single-threaded) */
    struct korb_thread *reap_thread;   /* died and switched away: its stacks are freed by whoever runs next */
    struct { korb_value *vslots, *hw; void *cstack, *uctx; } thread_stack_pool[KORB_STACK_POOL_N];   /* a dead thread's / fiber's, for the next Thread.new / Fiber.new */
    uint32_t thread_stack_pool_n;
    struct korb_thread *main_thread;
    struct korb_thread *runq_head, *runq_tail;   /* READY FIFO */
    uint32_t name_thread;              /* interned "Thread" */
    /* blop 層 (blocking operations; docs/io_design.md)。pending は engine に
     * 登録済みで完了待ちの blop の連結リスト (rep 同様 C スタック上の実体)。 */
    struct korb_blop *blop_pending;
    struct korb_blop *blop_timed;      /* the pending ones with a deadline (tm_next): expiry and the sleep length walk only these */
    uint32_t blop_npending;
    int64_t blop_next_poll_ns;         /* earliest next non-blocking pump while others are runnable */
    void *blop_eng;                    /* the epoll / io_uring engine's state (builtins/blop_engine.h), made at the first fd wait */
    uint8_t blop_eng_failed;           /* it could not be set up (io_uring_disabled, seccomp): poll(2) */
    uint8_t ignore_deadlock;           /* Thread.ignore_deadlock = true: no `fatal`, the pump waits (for a signal) */
    uint8_t main_exiting;              /* the main thread is past its program, killing the others (alive? false) */
    uint64_t slice_start_ns;           /* when the running thread was switched in: preemption waits out a quantum */
    int32_t timer_pid;                 /* the process the timer thread runs in (a forked child starts its own) */
    uint32_t tl_gv_sym[3];             /* $_ / $? / $~ — swapped per thread at a switch */
    int sigfd;                         /* signalfd(2): pending-signal readiness for the pump. -1 = not armed */
    uint32_t sig_armed;                /* bit s: untrapped, raises SignalException when it arrives during a sleep */
    uint32_t sig_caught;               /* bit s: reaped (during a sleep / from another thread), for the main thread to deliver */
    sigset_t sigmask;                  /* the blocked set: swapcontext restores a stale one, so resumers re-apply it */
    uint8_t  fctx_mode;                /* fiber switches: 0 not decided, 1 korb_fctx_switch, 2 ucontext (a shadow stack is on) */
    uint32_t sigmask_gen;              /* bumped whenever sigmask changes */
    bool     sig_blocked_any;          /* a deliverable signal has been blocked (ever): until then none can be pending to reap */
    bool     sig_reap_force;           /* korb_kill_self's own short block: reap even though sigmask says none */
    bool     sig_in_trap;              /* a trap handler runs: the others wait for it to end (CRuby's TRAP_INTERRUPT_MASK) */
    int32_t  pid_cache;                /* Process.pid (0 = not read yet); a child running Ruby re-reads it (korb_fork_child_threads) */
    uint8_t thread_aoe_global;         /* Thread.abort_on_exception (class-level) */
    uint8_t thread_roe_off;            /* !Thread.report_on_exception (class-level; zero = CRuby's default true) */

    /* direct-mapped user-object method cache (klass,mid)→method.  Valid while
     * serial == method_serial; a moved / reused class address is dropped by KORB_GC_CACHES. */
    struct korb_mcache_ent {
        uint64_t serial; korb_value klass; uint32_t mid;
        struct korb_method *m; korb_value def_class;
    } *mcache;
    /* `super` resolution (receiver's dispatch class, calling entry, mid) → method; saves re-linearizing
     * the MRO per super call.  Valid while serial == method_serial - gc_serial_bumps: a GC forwards the
     * current entries' classes instead of dropping them (it did at every GC: railsbench 95k misses per iteration) */
    uint64_t naming_epoch;   /* bumped whenever a module's name / temporary name / lexical parent changes (Module#name caches) */
#define KORB_NAMING_CHANGED(vm) ((vm)->naming_epoch++)
#define KORB_SCACHE_N 1024u
    struct korb_scache_ent {
        uint64_t serial; korb_value klass; const struct korb_method *cur; uint32_t mid;
        struct korb_method *m; korb_value def_class;
    } scache[KORB_SCACHE_N];
    /* korb_method_undefed_p's answer for (dispatch class, mid), same validity rule: a name some undef named
     * (Rails undefs common ones) made every send / new dispatch walk the whole ancestry (railsbench 3.7%) */
    struct korb_ucache_ent { uint64_t serial; korb_value klass; uint32_t mid; bool ans; } ucache[512];

    /* object shape table (ivar-layout tree).  shapes[0]=unused, shapes[1]=root. */
    struct korb_shape *shapes;
    uint32_t shape_cnt, shape_capa;

    /* interned ids of dispatch-hot method names, resolved once at init so the
     * send path tests them with integer compares instead of korb_sym_name+strcmp
     * on every call (send/__send__/public_send check ran for every arg call). */
    uint32_t mid_send, mid___send__, mid_public_send, mid_new, mid_initialize, mid_eqq;
    struct korb_method *public_send_m;   /* in no table: the C frame public_send's redispatch runs under */
    uint32_t mid_include, mid_prepend, mid_ruby2_keywords;   /* korb_call_impl's class-body / main forms */
    uint64_t mro_serial;     /* bumped when any MRO may change: validates KorbClass.mro_c (the GC forwards a current one) */
    int8_t   mro_chk_state;  /* KORUBY_MRO_CHAIN_CHECK: 0 not read yet, 1 off, 2 on (stage 1 of the iclass chain) */
    void    *mro_chk;        /* its FILE * */
    uint64_t *mro_chk_seen;  /* hashes of the mismatches already logged (open addressing) */
    uint32_t mro_chk_cap;
    uint32_t mro_chk_cnt;
    korb_value *mro_scratch;   /* the linearizer's KORB_MRO_MAX buffer on a cache miss (korb_mro_scratch) */
    uint64_t gc_serial_bumps;   /* how many method_serial bumps were GCs: method_serial - this changes only on a def / undef / include ... */
    korb_value utf8_ok[8];   /* frozen (not chilled) Strings already found valid UTF-8, by address;
                              * cleared at every GC (addresses move / get reused) */
    uint32_t mid_autoloads;          /* @__autoloads: every A::B lookup asks it once private_constant is in play */
    uint32_t mid___id__, mid_object_id;   /* the identity primitives CRuby warns about redefining */
    uint32_t mid_method_missing;
    uint32_t mid_respond_to_missing;
    uint32_t sym_cref_toplevel;   /* node_cvar_get / _set's cref_name for a block written at a file's top level */
    const struct korb_method *rtm_default;   /* the prelude Kernel#respond_to_missing? (always false): respond_to? skips dispatching it */
    /* #respond_to? answers by (dispatch class, name, include_all), valid while method_serial holds (KORB_GC_CACHES
     * drops a moved / reused class).  Only answers no user #respond_to_missing? was asked for. */
    struct korb_rt_entry { uint64_t serial; korb_value klass; uint32_t mid; uint8_t priv, ans; } rt_cache[256];   /* 128 sets x 2 ways */
    uint32_t mid_dm_super;   /* sentinel name a `super` with no lexical `def` is baked with:
                              * a define_method body IS a method, but only at run time. */
    uint32_t mid_band, mid_bor, mid_bxor, mid_shl, mid_shr;   /* bit-op dispatch fallbacks (avoid per-call korb_intern) */
    uint32_t mid_eq;                                          /* "==" — node_opt_eq/node_opt_neq user-object dispatch (avoid per-call korb_intern) */
    struct korb_inlcache *op_ic;                              /* EXPERIMENT OPALL: [enum korb_opic] a user binary operator's cache */
    uint32_t ss_ids[9];                                       /* EXPERIMENT SSCAN: strscan.rb ivar names, interned on first use (0 = not yet) */
    uint32_t ss_shape[9], ss_slot[9];                         /* EXPERIMENT SSCAN: the last scanner shape each name was found in */
    uint32_t mid_hash;                                        /* "hash" — Array#hash / Hash#hash deciding per element */
    uint32_t mid_eql;                                         /* "eql?" — Hash key lookup with a user #hash */
    uint32_t *member_ivar;   /* [member sym id] → its "@!name" ivar id, 0 = not made yet (korb_member_ivar_sym) */
    uint32_t member_ivar_cap;
    uint32_t mid_cmp;                                         /* "<=>" — Array#sort of user/Comparable objects */
    uint32_t name_fiber;   /* class name_sym of Fiber (class-receiver fast check) */
    uint32_t name_struct;  /* class name_sym of Struct (class-receiver fast check) */
    uint32_t name_module;  /* class name_sym of Module (Module.new anonymous module) */
    uint32_t mid_aref, mid_aset;   /* "[]" / "[]=" — node_opt_aref/node_opt_aset deopt target */
    uint32_t mid_uminus;           /* "-@" — node_neg deopt target */
    korb_method_fn sdi_fn[KORB_SDI_N][KORB_SDI_FN_MAX];   /* the builtins each AOT inline send stands for (korb_sdi_init) */
    uint32_t sdi_mid[KORB_SDI_N];                          /* the name each AOT inline send stands for */
    /* korb_sdi_klass's branch-free class table for an immediate by (v & 63) (korb_sdi_init; a heap value reads its
     * klass word).  GC roots. */
    korb_value sdi_cls[64];
    korb_value type_klass[32];      /* korb_alloc's klass word by type tag: the class it fixes, else 0 (korb_type_klass_fill) */
    struct korb_optent { const struct Node *body; struct Node **es; struct Node *blk, *kw, *kwd, *dm; struct Node **res; uint32_t es_n; struct Node *dmb; } *optent_tab;   /* the parser's per-argc entries of a method with
                                                                              * optionals, by body (korb_opt_entries_build reuses them) */
    uint32_t optent_cap, optent_n;
    uint32_t optent_hits, optent_builds;   /* KORUBY_CC_STATS: korb_opt_entries_build reused the parser's / built its own */
    KorbObject sdi_imm_obj;        /* what korb_sdi_klass dereferences for an immediate (klass word 0) */
    /* set when Array#[] / Array#[]= is redefined: node_opt_aref/node_opt_aset then deopt
     * to a real send so the redefinition is honored (CRuby compat). */
    bool aref_redefined;
    /* set when Array#<< is redefined: node_opt_ltlt's Array fast path then deopts. */
    bool arr_shl_redefined;
    bool str_shl_redefined;                                   /* String#<< reopened: node_opt_ltlt stops appending in place */
    /* C calls traced: CTX's op deopt flags are forced on, their own values parked here (korb_trace_force_ops) */
    bool ops_trace_forced;
    uint16_t ops_trace_saved;
    bool module_in_module;   /* some module includes / prepends a module: is_a? must look through nested ones */
    /* set when Hash#[] is redefined: node_opt_aref's Hash fast path then deopts. */
    bool hash_aref_redefined;
    bool imm_to_ary_defined;   /* #to_ary defined on an immediate's class / ancestor / any module: String#% then looks it up */
    bool imm_to_str_defined;   /* #to_str defined on an immediate's class / ancestor / any module: join then asks the immediates */
    /* set when Method#[] is redefined: node_opt_aref's Method fast path then deopts.
     * optcarrot's memory dispatch is `@fetch[addr][addr]` = Method#[] (= .call),
     * megamorphic and ~7M/run; the fast path collapses the [] + meth_call double
     * dispatch into a single recv.mid send. */
    bool method_aref_redefined;
    bool ty_observe;     /* a KORUBY_PROFILE collecting run: kind sites record every operand pair (korb_ty_observe) */
    bool site_observe;   /* a KORUBY_PROFILE collecting run: send / call sites record their cache category */
    struct korb_dc_ent *dc_tab; uint32_t dc_cap, dc_n; uint64_t dc_calls, dc_patches, dc_unbound, dc_resets;   /* dc_*: EXPERIMENT acct48 (direct entry calls) */
    uint8_t tz_known;   /* tzset() ran since ENV last changed: a local Time skips it (glibc re-stats /etc/localtime each call; sequel 8k an iteration) */
    uint8_t dc_check; struct korb_dc_chk *dc_chk; uint32_t dc_chk_cap, dc_chk_n; uint64_t dc_conflicts;   /* KORUBY_DC_CHECK: a call instruction reached for two callees */
#if KORB_BONSAI_TRACE
    /* EXPERIMENT KORB_BONSAI: a sample every bonsai_period dispatches; bonsai_keys/ids map a node to its dump id */
    uint32_t bonsai_left, bonsai_period, bonsai_mask, bonsai_nbuf, bonsai_rng;
    const struct Node **bonsai_keys; int32_t *bonsai_ids, *bonsai_buf;
    const struct Node *bonsai_last;   /* the last node dispatched: where a graft grows from */
    uint32_t bonsai_nkeys, bonsai_grafted, bonsai_nsites, bonsai_sites_capa; int32_t bonsai_nid;
    struct korb_bonsai_site *bonsai_sites;
#endif
    struct korb_prof *prof;   /* KORUBY_PROFILE (korb_prof.c), NULL = off */
    struct korb_sck_map *sck_leads;   /* def bodies' LEAD sites: the body and its frame size (korb_prof.c, profile_spec 13.7) */
    struct korb_lazy_bind *lazy;   /* KORUBY_BIND=lazy (main.c): bodies that bind SD_<H> at their first run, NULL = eager */
    char *prof_app;           /* the app's P (korb_prof_app_dest), fixed before the program runs; NULL = none */
    uint64_t prof_app_key;    /* the main script's real path, hashed at the same time */
    double pg_emit_s;   /* a bake's time in astro_cs_compile at load (C emission) */
    /* set when Integer#[] is redefined: node_opt_aref's Integer bit-test fast path
     * then deopts.  optcarrot does ~5M Fixnum n[bit] tests/run; the fast path
     * computes (n>>i)&1 inline, skipping the send + dispatch + builtin. */
    bool int_aref_redefined;

    /* Kernel#rand / srand default PRNG (CRuby-compatible MT19937; no GC edges so
     * it lives inline in the vm).  Random instances keep their own state in a
     * binary String ivar — see builtins/random.c. */
    KorbMT default_rng;
    bool   default_rng_seeded;
    korb_value  default_rng_seed;   /* last srand seed (for srand's return), FIX 0 initially; KORB_UNDEF = still default_rng_key */
    uint32_t    default_rng_key[4]; /* the 128-bit entropy seed, made an Integer only when asked for */
    const char *warn_category;      /* the category the next korb_warn_emit passes to Warning.warn (deprecated / performance) */

    /* String#pack("P"/"p") side table.  CRuby packs a raw pointer to the
     * string's bytes; under our moving collector a real pointer would dangle,
     * so pack copies the bytes here (malloc'd, never korb_values → needs no GC root
     * scanning) and embeds a 1-based index in the packed 8 bytes (0 = nil).
     * unpack("P"/"p") recovers the bytes by that index.  Bounded leak, mirrors
     * CRuby pinning the pointed memory; freed only at process exit. */
    char     **pack_ptr_bufs;
    uint32_t  *pack_ptr_lens;
    uint32_t   pack_ptr_count;
    uint32_t   pack_ptr_cap;
    uint64_t  *pack_ptr_oids;    /* object_id of the String each slot came from (the same String packs to the same index) */
    uint32_t  *pack_ptr_ht;      /* open-addressing oid -> index+1 (0 = empty) */
    uint32_t   pack_ptr_htcap;   /* power of two, 0 until first use */

    /* Reusable open_memstream for String#% / format / sprintf.  Opening a fresh
     * memstream per call mallocs + zeroes a stdio buffer every time (~35% of a
     * format-heavy loop).  Cache one stream and rewind it instead.  `fmt_busy`
     * guards against re-entry (a nested format via a user #to_s/#inspect) — the
     * nested call falls back to its own open_memstream.  Not a GC edge (libc
     * buffer, no korb_values); freed only at process exit. */
    FILE   *fmt_stream;
    char   *fmt_buf;
    size_t  fmt_sz;
    bool    fmt_busy;

    const char *script_name; /* for error messages */
    uint32_t main_fsym;      /* the script named on the command line: the one file whose top frame is '<main>' */
    /* require/require_relative: the file currently being loaded (for
     * require_relative's base dir) and the set of already-loaded absolute paths
     * (libc-side strings, no GC). */
    const char *cur_load_file;
    bool main_public;        /* a bare `public` at this file's top level: its later defs are public */
    uint8_t hash_key_redef;  /* KORB_HKR_*: Class/Module or Array keys dispatch #hash / #eql? too */
    bool sym_to_proc_redef;  /* Symbol#to_proc reopened: a literal `&:sym` sends it (korb_symproc_redef_call) */
    bool core_each_redef;    /* Array / Hash / Range#each reopened: their Enumerable methods go through it (korb_core_each_enum_method) */
    /* Same file, realpath'd when it was read: the CWD may move (Dir.chdir) and a
     * main script named relatively cannot be resolved again afterwards. */
    const char *cur_load_abs;
    char **loaded_files; uint32_t loaded_cnt, loaded_capa;
    /* Features currently being loaded, with the green thread that owns each
     * load: a concurrent require of the same feature from another thread
     * WAITS (yielding the scheduler) instead of seeing the pre-eval
     * $LOADED_FEATURES mark and returning false (CRuby's per-feature lock). */
    struct korb_load_claim { const char *path; struct korb_thread *owner; }
        *loading; uint32_t loading_cnt, loading_capa;
    /* "other" string encodings (index 3..7 in the header enc field): the interned
     * encoding-name symbol per index (0 = free).  Character-level ops on these
     * raise NotImplementedError; #encoding still round-trips via the name. */
    const char *last_syntax_msg;     /* parse-time SyntaxError detail (static string), NULL if none */
    bool        parse_debug_fsl;     /* RubyVM::InstructionSequence#eval of a debug_frozen_string_literal compile */
    bool        parsing_main;        /* the main script is being parsed: -K sets its source encoding (not the prelude's, a require's) */
    bool        last_syntax_argerr;  /* that detail is an ArgumentError in CRuby (PM_ERROR_LEVEL_ARGUMENT: a bad magic comment) */
    bool        last_syntax_compile; /* …a compile-time error (Invalid yield): the backtrace is only the path */
    bool        last_syntax_sysstack; /* the parse failed on cstack_limit: SystemStackError, not SyntaxError */
    char *title_area;                /* the original argv strings' memory, which ps shows ($0 = / setproctitle) */
    size_t title_len;
    bool defer_syntax_exit;          /* main script: a SyntaxError is reported after -r and at_exit run, not at once */
    char *syntax_report;             /* that report (malloc'd), NULL = none */
    const char *report_bare_file;    /* the error report's "file: " for an exception with no frames (the main script's SyntaxError) */
    char *syntax_main_msg;           /* the main script's SyntaxError message (malloc'd), for a #detailed_message a -r library overrides */
    char *parse_warns;               /* prism's warnings from the last parse, emitted by the caller: "V"/"D" + line + '\n' each */
    size_t parse_warns_len;
    /* Module#const_source_location: where each (name, owner) constant was assigned. */
    /* owner is keyed by the class's GC-stable `serial` (0 = top-level), not by a
     * korb_value: this table is libc memory the collector does not scan, so a moving
     * GC would otherwise turn a class-owned location into "no location". */
    struct korb_constloc { uint32_t name; uint32_t owner_serial; uint32_t file_sym; uint32_t line; } *constlocs;
    uint32_t constloc_cnt, constloc_capa;
    /* private_constant: (owner, name) pairs unreachable through an explicit
     * `Owner::NAME`.  A linear scan behind a bloom by name (Rails has many). */
    struct korb_privconst { uint32_t name; korb_value ARO_GC_EDGE owner; } *privconsts;
    uint32_t privconst_cnt, privconst_capa;
    uint64_t privconst_bloom[64];      /* names ever made private (never cleared): most A::B lookups skip the scan */
    /* deprecate_constant: same shape — reading such a constant warns. */
    struct korb_privconst *deprconsts;
    uint32_t deprconst_cnt, deprconst_capa;
    uint32_t str_enc_names[KORB_STR_ENC_MAX];
    uint8_t str_enc_sb[KORB_STR_ENC_MAX];   /* [i] != 0: index i is a single-byte encoding (byte == character) */
    uint8_t str_enc_mb[KORB_STR_ENC_MAX];      /* index i's multi-byte rules (builtins/enc_mb.h korb_mb_t), 0 = none */
    /* The OS boundary (ENV, readdir): bytes arrive in `enc_locale` and are
     * converted to `enc_internal` (UINT32_MAX = Encoding.default_internal is
     * nil).  Kept here rather than read back from the prelude's class variables
     * so a listing costs no sends; Encoding.__enc_sync__ writes both. */
    uint32_t enc_locale, enc_internal;
    /* Encoding.default_external, mirrored here because #inspect needs it on a
     * path that must not send Ruby: CRuby renders a string whose encoding is not
     * the default external with \uXXXX escapes (rb_str_inspect's enc != resenc). */
    uint32_t enc_external;
    /* source_location: def/block body NODE → (file symbol, line), populated at
     * parse time.  Node ptrs are immortal (AST); no GC. */
    struct korb_srcloc { struct Node *node; uint32_t file_sym; uint32_t line; } *srclocs;
    uint32_t srcloc_cnt, srcloc_capa;
    uint32_t *srcloc_idx;             /* node pointer → newest srclocs entry + 1 (open addressing) */
    uint32_t  srcloc_idx_mask;
    /* Thread::Backtrace::Location#absolute_path: the realpath each file had when
     * it was read.  A name no file was ever read under (an eval's filename) has
     * no entry — which is the nil CRuby reports for it. */
    struct korb_abspath { uint32_t file_sym; uint32_t abs_sym; } *abspaths;
    uint32_t abspath_cnt, abspath_capa;
    /* Backtrace scratch and bounds.  At the END of the struct on purpose: every
     * field above keeps the offset it had, so the dispatch path's loads keep
     * their cache lines. */
    struct korb_frame_rec *fscratch;   /* the frame walk materializes into this (one allocation, reused) */
    uintptr_t bt_lo, bt_hi;            /* address range a frame-top marker may point into (method entries,
                                        * AST nodes — immortal libc): the cheap reject before the set below */
    uintptr_t *bt_ptrs;                /* open-addressed set of the registered addresses themselves (0 = empty).
                                        * The range alone has holes, so it answered "known" for unrelated
                                        * allocations and the label a backtrace printed moved with libc's
                                        * layout (ideas/idea/koruby-frame-identity-address-range.md) */
    uint32_t bt_ptr_cap, bt_ptr_cnt;
    /* Scope tables built by the RUNTIME `binding` (the method form: send /
     * Kernel.binding).  A Binding keeps its table forever, so they are interned
     * per calling ISEQ here rather than malloc'd per call.  `id` is a frame
     * identity cell = a tagged pointer into immortal libc, never a GC object. */
    struct korb_bind_tbl { const uint32_t *tbl; uint32_t words; korb_value id; } *bind_tbls;
    uint32_t bind_tbl_cnt, bind_tbl_capa;
    /* Ruby 4.1 #source_range: the full extent of a def/block/lambda node.  Kept
     * apart from `srclocs` because only three of its nine registrants have an
     * extent, and because srclocs is linear-scanned on the unwind path — a wider
     * stride there would cost every backtrace.  Last in the struct, like the
     * fields above, so no existing offset moves.  Columns are 0-based byte
     * offsets into the line; end_col is exclusive (CRuby's rb_code_location_t). */
    struct korb_srcrange { struct Node *node; uint32_t start_col, end_line, end_col; } *srcranges;
    uint32_t srcrange_cnt, srcrange_capa;
    /* the last UTF-16/32 regexp subject decoded to UTF-8 (regexp.c); last so no offset moves */
    void *re_wide_cache;
    struct korb_cext_vm *cext;   /* C-extension handle table (builtins/cext.c), NULL until one loads */
    /* bumped when a class variable is defined / removed anywhere: validates node_cvar_get's cache.
     * Last so no offset moves: inserted after mro_serial it shifted the fields below by 8 bytes
     * and optcarrot AOT took +4% cycles at the same instruction count. */
    uint64_t cvar_serial;
    bool hash_aset_redefined;   /* Hash#[]= redefined: node_opt_aset's plain-Hash store sends again (at the end: no layout shift) */
    /* the regexp bridge, kept at the tail so the hot fields above keep their offsets */
    korb_nogc_re_msg re_warn_fn;      /* koruby_re_warning — Onigmo's compile warning for the last compile */
    korb_nogc_re_timeout re_timeout_fn; /* koruby_re_set_timeout — the engine's match time limit */
    double    re_timeout_sec;/* Regexp.timeout (0 = none) */
    struct KorbFiberRep *xfer_to;      /* a transfer down to the root fiber in flight: each fiber it passes steps aside */
    struct korb_gvar_alias { uint32_t nw, old; } *gvar_alias;   /* `alias $new $old` run so far (one hop to the entry's name); NULL until one runs */
    uint32_t gvar_alias_cnt, gvar_alias_cap;
    bool gvar_traced;                  /* some global has a trace_var hook: assignments go through korb_gvar_trace_fire */
    /* $LOAD_PATH dir → its realpath (korb_lp_real); malloc'd strings, open addressing */
    struct korb_lp_real_ent { char *dir; char *real; } *lpr_tab;
    uint32_t lpr_cap, lpr_n;
    /* Coverage (lib/coverage.rb): files parsed while it is set up get counter
     * nodes (node_cov_line / node_cov_method); they count only while running. */
    struct korb_cov_file *cov_files;
    uint32_t cov_n, cov_cap;
    uint8_t cov_state;                 /* 0 idle, 1 set up (instrument, do not count), 2 running */
    bool cov_eval, cov_methods, cov_branches;
    bool cov_stub;                     /* Coverage.line_stub's parse: a private entry, never live (korb_bi_cov_line_stub) */
    struct korb_cov_dm { const void *entry; uint32_t mid; uint64_t count; } *cov_dms;   /* define_method'd calls, by (body, name) */
    uint32_t cov_dm_n, cov_dm_cap;     /* open addressing, cap a power of two */
    /* autoloads in progress: the constant a thread is loading stays undefined to the others
     * (const_get / const_source_location), which wait in require instead */
    struct korb_ald { uint32_t owner_serial, name, reg_fsym, reg_line; const struct korb_thread *th; bool reg_loc; } *ald;
    uint32_t ald_n, ald_cap;
    struct korb_twin { struct Node *orig, *twin; } *twins;   /* korb_entry_plain_twin */
    uint32_t twin_n, twin_cap;
    bool lambda_lit_any;               /* some block body is a lambda by a call (`lambda {}` / send(:lambda)): a
                                        * block's `return` checks for one on its way out (node_return_outer) */
    bool thread_body_any;              /* some block is a thread's body: node_block_break checks its frame */
    /* req_ast.so (main.c koruby_ra_load): its files once opened (ra_tried), and the emit's state (KORUBY_REQ_AST_EMIT) */
    const struct koruby_ra_file *const *ra_files;
    const uint32_t *emb_ids;           /* a prebuilt builder's symbol ids while it runs (its korb_id operands index it) */
    bool ra_tried, ra_verbose;
    struct koruby_ra_emit *ra_emit;
    /* the builders' node hashes (main.c koruby_ast_hash_apply): the prelude's wait until P is known, a file's until its lits */
    void (*pa_hash_apply)(CTX *);
    /* prelude_ast.so's method bodies built at their first use (main.c korb_pa_build): its builder by body, the names they read */
    void (*pa_body)(CTX *, uint32_t);
    const uint32_t *pa_ids;
    const void *pa_in;                 /* a node of the prelude's unit: its bodies are made there */
    uint8_t *pa_built;
    uint32_t pa_nbodies, pa_nbuilt;
    bool pa_hashed, pa_plain;          /* a body built now gets the bake's hashes / its SDs (--plain) */
    const struct koruby_ra_file *ra_built;
    struct koruby_ahc *ahc;            /* KORUBY_AST_HASH_CHECK: the tables kept aside, compared at exit */
    uint32_t ahc_n, ahc_cap;
    uint64_t *ub_seen;                 /* unused-block warnings given: (method, class, call shape) keys, 0 = empty */
    uint32_t ub_n, ub_cap;
    uint8_t *ub_mid_used;              /* by mid: some def parsed after boot uses its block (no unused-block warning for the name) */
    uint32_t ub_mid_cap;
    /* TracePoint (korb_trace_*): what parse recorded about user code, and the dispatchers swapped while tracing */
    struct korb_trace_rec **tr_chunk;  /* chunks of KORB_TR_CHUNK records (cells stay put: parse bakes into them) */
    uint32_t tr_n, tr_nchunk;
    struct korb_trace_save { struct Node *n; void *d; } *tr_saved;   /* d: the node_dispatcher_func_t it had */
    uint32_t tr_saved_n, tr_saved_cap;
    uint32_t *tr_free; uint32_t tr_free_n, tr_free_cap;   /* records whose node died: reused */
    uint32_t trace_mask;               /* KORB_TRE_* of the enabled TracePoints */
    bool trace_swapped;                /* user nodes run on the interpreter, records on korb_trace_dispatch */
    /* ObjectSpace.trace_object_allocations: object -> FIX(index into alloc_recs), weak (korb_weak_walk) */
    korb_wtab alloc_tab;
    struct korb_alloc_rec { uint32_t file, line; const struct korb_method *m; uint64_t gen; } *alloc_recs;
    uint32_t alloc_n, alloc_cap;
    uint32_t alloc_depth;              /* trace_object_allocations_start nesting */
    bool alloc_saved_stress;
    uint64_t alloc_saved_iv;
    /* method_serial bumps for a change only a plain object's singleton sees (korb_sing_flush): the other classes'
     * cmc answers stay (their chains never pass through it).  Last so no offset moves. */
    uint64_t sing_serial_bumps;
    struct CTX_struct *ctx;          /* the one CTX on this VM: write barriers from paths that hold only a class */
    /* a polymorphic site's other classes (korb_ptab_*): (site, klass) → method and entry, valid while method_serial holds;
     * korb_quar_release clears it.  Allocated at the first use; last so no offset moves. */
    struct korb_ptab_ent {
        uint64_t serial; const struct korb_inlcache *ic; korb_value klass;
        struct korb_method *m; korb_value def_class; struct Node *body;
        uint32_t mid, argc;   /* a splat / empty-** site calls with several argc: the entry is this one's */
    } *ptab;
    struct Node *send_entries[2][8]; /* node_selfsend_entry for a bare `send` / `__send__` of argc arguments, made at the first fill */
    struct Node *new_entries[8];     /* EXPERIMENT NEWFAST: node_new_entry for `Klass.new` of argc arguments, made at the first fill */
    uint64_t cfn_checked;   /* a KORUBY_CFN_CHECK build: ckey hits whose function was compared with the site's cfn */
    /* the regexp bridge's own-bytes path (koruby_re_exec_sch): an ASCII-compatible multibyte encoding astrogre reads
     * without transcoding to UTF-8.  re_enc_sch[enc]: 0 not asked yet, scheme + 1, or -1 none.  Last so no offset moves. */
    korb_re_exec_sch_fn_t re_exec_sch_fn;
    korb_nogc_re_scheme_of re_scheme_of_fn;
    int8_t re_enc_sch[KORB_STR_ENC_MAX];
    char *desc_big;         /* a receiver text too long for its caller's buffer (korb_desc_put); valid until the next one */
};
#define KORB_PTAB_N 4096u
void korb_ic_flush_all(struct korb_vm *vm);   /* korb_runtime.c */
void korb_ic_flush_mid(struct korb_vm *vm, uint32_t mid);
/* every method cache: the inline caches by their registry, the rest by the serial */
static inline void korb_caches_flush(struct korb_vm *vm) { vm->method_serial++; korb_ic_flush_all(vm); }
#if ARO_GC_HAS_PIN_SPACE
void korb_quar_release(CTX *c);   /* korb_runtime.c */
/* classes never move and a dead one's address is held back: only its release clears the caches */
#define KORB_GC_CACHES(c) do { if (aro_gc_quarantine_n(c) >= (c)->vm->quar_max) korb_quar_release(c); } while (0)
#else
/* classes move / their addresses are reused: every GC drops the caches */
#define KORB_GC_CACHES(c) do { korb_caches_flush((c)->vm); (c)->vm->gc_serial_bumps++; } while (0)
#endif
/* the epoch a struct korb_cmc is valid in: GCs forward the entries, singleton-only changes drop just that class's */
#define KORB_CMC_EPOCH(vm) ((vm)->method_serial - (vm)->gc_serial_bumps - (vm)->sing_serial_bumps)
/* a class gained edges in a table its SCAN_EDGES walks outside the payload (mro_c, cmc, method entries) */
#define KORB_SIDE_WB(kc) ARO_WB_HOLDER((kc)->vm->ctx, (kc))
/* marks a method-entry write whose entry no class owns (vm->methods / vm->orphans are roots): no barrier (codeql side_table_wb) */
#define KORB_SIDE_ROOTED() ((void)0)
/* an ended rep's edges are its Thread object's (SCAN_EDGES): the end, and a write after it, barrier that */
#define KORB_THREAD_REP_WB(c, t) do { if (KORB_THREAD_REP_ENDED(t) && (t)->thval != KORB_NIL) ARO_WB_HOLDER((c), (void *)(uintptr_t)(t)->thval); } while (0)
struct korb_cov_meth { uint32_t name, sl, sc, el, ec; uint64_t count; const void *entry; };
/* branches: a construct's record (base) then its branches', in CRuby's id order (the record's index is its id) */
struct korb_cov_br { uint32_t type, sl, sc, el, ec; bool base; uint64_t count; };   /* name 0: a block (its entry), a method once define_method'd */
struct korb_cov_file {
    char *path;
    int64_t *lines;                    /* per line: -1 = not a line event (nil), else its count */
    uint32_t nlines;
    struct korb_cov_meth *meths;
    uint32_t nmeths, meths_cap;
    struct korb_cov_br *brs;
    uint32_t nbrs, brs_cap;
    uint32_t *first;                   /* lines in the order they first ran (oneshot_lines) */
    uint32_t nfirst, first_cap;
    bool live;                         /* false once Coverage.result stopped / cleared it away */
};

/* builtins/cext.c — reached from the AROH_* hooks, i.e. from the GC backends' TUs */
typedef struct { void (*fn)(void *, void **); } korb_nogc_visit;   /* a GC's edge visitor (ARO_NOGC_FN) */
void korb_cext_visit_roots(CTX *c, void *ctx, korb_nogc_visit visit);
void korb_cext_weak_walk(CTX *c);
void korb_cext_scan(void *payload, void *ctx, korb_nogc_visit visit);
void korb_cext_finalize(void *payload);
size_t korb_cext_dsize(const void *payload);
/* The thread / fiber running now, as one word (main thread and root fiber are 0,
 * so a Proc made before the thread subsystem booted still matches the main thread). */
static inline uintptr_t korb_exec_ctx_key(const struct korb_vm *const vm) {
    const uintptr_t t = vm->cur_thread == vm->main_thread ? 0 : (uintptr_t)vm->cur_thread;
    const uintptr_t f = vm->running_fiber == vm->root_fiber ? 0 : (uintptr_t)vm->running_fiber;
    return t ^ (f * 31u);
}

/* -----------------------------------------------------------------------------
 * CTX
 * --------------------------------------------------------------------------- */
struct ASTroGC;

struct CTX_struct {
    struct korb_ffc *ff;          /* the running thread / fiber's flip-flop store; NULL on the main thread outside a fiber */
    korb_value *slots;            /* base of the slot stack (fixed mmap — never moves) */
    korb_value *slots_top;        /* GC scan upper bound; written ONLY by korb_alloc */
    korb_value *slots_limit;      /* overflow check bound (frame push compares) */
    korb_value *slots_high_water; /* highest published top — see AROH_VISIT_ROOTS */
    const char *cstack_limit;/* native C stack floor + margin — the AST walker
                              * recurses on the C stack, so frame push checks
                              * this too (CRuby-style machine stack check) */
    /* builtin op reopened: the node computing it in place sends instead.  VM-wide; here (one CTX per VM) so a node reads it off c */
    bool basic_op_redefined;    /* Integer/Float/Rational + - * / % < <= > >= == != -@ & | ^ << >> === (korb_check_basic_op_redef) */
    bool strary_op_redefined;   /* a String/Array basic operator, after boot */
    bool value_eq_redefined;    /* `==` on another builtin (String, Complex, …): node_opt_eq's korb_value_eq shortcut */
    bool eqq_redefined;         /* `===` on a builtin that case/when and `in` compare without a send (Symbol, String, nil, …) */
    bool eqq_defined_any;       /* some `===` defined after boot (`def self.===`): a pattern looks its #=== up (korb_pat_caseeq) */
    uint8_t sched_busy;         /* VM-wide: runq_head || blop_npending — a method entry / block return / loop must yield now and then */
    uint32_t interrupt_flag;    /* CRuby's ec->interrupt_flag: the timer thread (korb_timer_start) sets it while others wait;
                                 * method entries, block returns and loop back edges poll it (korb_interrupts) */
#define KORB_INT_TIMER 1u       /* a timeslice tick: pump, maybe switch */
#define KORB_INT_STACK 2u       /* the C stack's soft guard faulted (korb_cstack_guard_hit): SystemStackError */
#define KORB_INT_GC    8u       /* node units piled up (korb_node_unit_frame_word): a major GC frees the dead ones */
#define KORB_INT_GUARD 16u      /* the soft guard is still open: every poll point tries to close it (korb_interrupts) */
#define KORB_INT_TRAP  4u       /* a trapped signal is pending (the timer saw the signalfd ready): deliver it */
    uint8_t cstack_guard_off;   /* soft guards open (after a hit, until korb_cstack_guard_rearm): the count in cstack_guard_open */
    korb_word_t bang_mask;      /* node_opt_not sends when `v & bang_mask` is 0 (and v is not nil): which values can find a `!` other than BasicObject's */
#define KORB_BANG_NONE (~(korb_word_t)0)
#define KORB_BANG_HEAP ((korb_word_t)7)   /* heap objects only (Delegator's) */
#define KORB_BANG_ALL  ((korb_word_t)0)   /* immediates and nil too (a module's, Object's, Numeric's ...), or C calls are traced */
    char *cstack_guard_open[8]; /* those pages: one is closed only by a poll on its own stack (Threads / Fibers switch stacks) */
    uint32_t cstack_pg;         /* the page size the soft guard is cut in (0: no guard, node_simple_entry compares rsp) */
    struct ASTroGC *astro_gc;
    /* Non-local-return target: the home method frame base a block's `return`
     * should unwind to (NULL = a plain method-level return, consumed by the
     * nearest method).  A method boundary consumes KORB_RETURN only when this is
     * NULL or equals its own frame base, else it propagates — so a block's
     * `return` skips intermediate USER methods (e.g. Enumerable#find via each).
     * It is a transient stack pointer: set the instant a return is raised and
     * cleared when consumed; never read across a GC. */
    korb_value *return_target;
    /* The method entry whose define_method body is running, so a `super` inside
     * that body can find the name and owner it was defined under (a block frame
     * carries no method entry).  Saved/restored around the body call. */
    const struct korb_method *dm_entry;
    const struct korb_method *dm_traced;   /* the define_method'd method whose :call just fired (korb_dm_traced) */
    const struct korb_method *clike_traced;   /* the prelude stand-in for a C method whose :c_call just fired (korb_clike_traced) */
    bool raise_defer;             /* Kernel#raise's :raise fires after its c_return (korb_builtin_call_traced) */
    bool new_traced;                       /* korb_new_traced fired :new's c_call: the Class#new branch it re-enters runs */
    struct korb_eval_act *eval_act;    /* innermost running eval-with-Binding frame (nested evals on one Binding) */
    uint32_t eval_mid;                 /* eval(str, binding): the method the binding was taken in, so an
                                        * eval'd `::Kernel.__method__` (explicit receiver — the bare form is
                                        * baked at parse time) answers it.  0 outside such an eval. */
    /* Break target: a `break` in a block body belongs to the call that was
     * *given* that block, not to whatever intermediate call happens to be
     * running it (`m { break }` where m does `arr.each { b.call(x) }` must
     * return from m, not from each).  The innermost block yield a KORB_BREAK
     * passes through is the one whose body raised it, so that yield claims the
     * break by recording which block entry it came from.  A call site swallows
     * the break only when it handed over that same entry *as a literal block*
     * (a forwarded `&b` never owns it); NULL means unclaimed, which the
     * pre-identity C paths still rely on, so it is treated as "mine".
     * Transient like return_target: set when a break is raised, cleared when
     * consumed, never read across a GC. */
    struct Node *break_blk;
    /* `$!` stack (per-CTX): the chain of exceptions currently being handled, one
     * pushed per active rescue body (top == `$!`).  GC-visited as a root by
     * AROH_VISIT_ROOTS, so parked exceptions survive the body's GC; nesting and
     * restore-on-exit fall out of push/pop. */
    /* `def` inside instance_eval/instance_exec attaches to the receiver's
     * SINGLETON class, not to self's class — the "default definee" CRuby tracks
     * per frame.  KORB_NIL means "use self", which is every other case. */
    /* A kwargs Hash parked across the optional-default expressions of the call
     * in flight.  Those run Ruby, and a method with keyword params but no
     * **kwrest has no frame slot to keep the Hash in (the kwrest slot is what
     * roots it otherwise).  Saved/restored around each use, so recursion nests. */
    korb_value     kwargs_park;
    korb_value     def_definee;
    struct korb_node_unit *parsed_unit;   /* the unit the last parse on this context made (read right after it) */
    /* the block an instance_exec / class_exec runs in the current cref scope (LONG2FIX of its NODE*), else nil:
     * a Binding taken in that frame later finds the definee the exec installed (korb_exec_definee_at) */
    korb_value     exec_blk;
    /* The cref an eval'd STRING runs under (instance_eval → the receiver's
     * singleton class, class_eval/module_eval → the module itself).  KORB_NIL
     * outside such an eval; a constant assignment with no parse-time cref uses
     * it as the owner, which is how `mod.module_eval("X = 1")` lands in mod. */
    korb_value     eval_cref;
    /* …and the caller's cref it sits on (class_eval(String) on a named
     * receiver): a `binding` taken there keeps it (KorbBinding.outer_cref). */
    korb_value     eval_outer_cref;
    /* instance_eval/instance_exec rebind self to a non-class receiver, which
     * loses the class scope @@vars resolve against.  CRuby keeps the caller's
     * (block definition's) cref for them; this is that cref, KORB_NIL outside. */
    korb_value     cvar_cref;
    /* refinements active in the running lexical scope: a flat Array
     * [target, refinement, owner_module, ...] (later entries win), KORB_NIL when
     * none.  Saved/restored by every scope-ish construct — see docs/refinements.md. */
    korb_value     refinements;
    /* Scope save stack for `refinements`.  A C local must not hold a korb_value across
     * a GC (the moving collector would leave it stale), so a scope parks the
     * enclosing set here, where the root visitor forwards it. */
    korb_value    *refine_saved;
    uint32_t  refine_n, refine_cap;
    /* The set a Proc#refined body installed, while that body is running.  `using`
     * is not permitted there (CRuby: the proc's cref is not a toplevel one), and
     * identity is the test — any nested scope that installs its own set clears it. */
    korb_value     refine_sealed;
    /* Saved (def_definee, cvar_cref, eval_cref, kwargs_park) frames for scopes
     * that rebind them around Ruby execution.  They cannot be kept in C locals:
     * a moving collection during the body would leave the restore writing a
     * stale pointer back into the context.  Same shape as refine_saved above. */
    korb_value    *cref_saved;
    uint32_t  cref_n, cref_cap;
    /* `$~` is per METHOD frame in Ruby: a callee's match must not overwrite the
     * caller's.  The invoke paths park the caller's MatchData here (a C local
     * would go stale across a moving collection) and put it back on the way out. */
    korb_value    *bref_saved;
    uint32_t  bref_n, bref_cap;
    const korb_value **bref_base;   /* per entry: the frame that parked it (a block finds its home's $~ by it) */
    korb_value    *bref_ll;         /* per entry: the caller's `$_`, parked with its `$~` (both are per method frame) */
    korb_value    *errinfo;
    uint32_t  errinfo_n, errinfo_cap;
    /* An exception a container's element #inspect / #to_s raised.  The formatter
     * chain writes to a FILE* and cannot return a RESULT, so it parks the
     * exception here and the #inspect entry point re-raises it (CRuby does not
     * swallow it).  KORB_NIL = none. */
    /* building a FrozenError message runs the object's own #inspect, which can
     * modify it again (rake's FileList#to_s resolves lazily) — the second
     * FrozenError would then inspect it again, forever.  Name the class only
     * while one is already being built. */
    bool      in_frozen_msg;
    korb_value     inspect_exc;
    bool      inspect_text;     /* the #inspect being built showed a String (or a non-US-ASCII element result): not US-ASCII */
    korb_value     throw_tag;     /* active `throw` tag while a KORB_THROW unwinds (GC-visited) */
    /* the containers #hash is working on, outermost first (rooted cells), and the green thread of each: a
     * cycle back to an outer one ends the inner calls (CRuby's rb_exec_recursive_outer) */
    korb_ref       hash_outer[64];
    const void    *hash_outer_owner[64];
    uint32_t       hash_outer_n;
    uint32_t       hash_cycle_min;  /* outermost hash_outer index a cycle reached (UINT32_MAX: none) */
    korb_ref       seteq_pair[32][2];   /* the Set#== pairs being compared (rooted cells), and each one's green thread */
    const void    *seteq_owner[32];
    uint32_t       seteq_n;
    korb_value    *catch_tags;    /* stack of tags of the active `catch` blocks (GC-visited) */
    const void **catch_owner;   /* the green thread each tag's catch runs in: the CTX is shared, so a
                                 * thread's throw looks only at its own, and pops only its own */
    uint32_t  catch_n, catch_cap;
    /* Symbol id of the key a hash pattern could not find (0 = none), so the
     * NoMatchingPatternError raised at the end of a `case/in` chain can be
     * upgraded to NoMatchingPatternKeyError.  A plain id, not a korb_value, so it
     * needs no GC root.  Cleared on every top-level korb_pat_match. */
    uint32_t  pat_key_mid;
    korb_value    *pat_dc;           /* the running case/in's [subject, #deconstruct result] frame cells, or NULL */
    /* Why the last `in` clause failed, for NoMatchingPatternError's message
     * (CRuby appends ": <reason>").  Recorded without allocating — a failing
     * clause is the common case — and rendered only if a raise happens.
     * 0 = none, 1 = length mismatch, 2 = `===` returned false, 3.. see korb_pat_note. */
    uint8_t   pat_fail_kind;
    uint32_t  pat_fail_given, pat_fail_expected;
    korb_value     pat_fail_a;     /* kind 1: the deconstructed Array; kind 2: the pattern */
    korb_value     pat_fail_b;     /* kind 2: the subject */
    korb_value     pat_key_hash;   /* the Hash pat_key_mid was missing from (NoMatchingPatternKeyError#matchee) */
    struct korb_vm *vm;
    /* Backtrace bookkeeping.  At the END of the struct on purpose: every field
     * above keeps the offset it had, so the dispatch path's loads (slots_limit,
     * cstack_limit, vm, ...) keep their cache lines.
     * cfunc_link: the innermost running C method (`each`, `Array()`, ...), as a
     *   ready CFRAME link to its argument window; 0 = none.  A block frame it starts has no parse-time link - a C
     *   method, not a call node, placed it - so the block frame gets this one.
     *   Kept pre-tagged because a yield stores it as-is: the block path then
     *   loads and stores, with no arithmetic per yield.  Written by every C call
     *   from a framed site (korb_cframe_enter: save on entry, restore on return).
     * carry_base / carry_line_bits: single use - the frame a call comes from, for
     *   a dispatch that rebuilds the callee window (korb_send_impl) or reserves no
     *   header cells (a splat call, a yield), and so cannot be handed a link in
     *   the window.  Set immediately before that dispatch, cleared as read.  The
     *   line is kept PACKED (a link's 17-bit field, not a signed line) so that
     *   rebuilding a link from the pair is shifts and ORs - no clamp. */
    korb_value cfunc_link;
    const korb_value *carry_base;
    uint32_t     carry_line_bits;
    /* bi_caller_base: the Ruby frame a GLOBAL C function (korb_bi_*) was reached
     *   from, for the four that ask who called them (Kernel#binding,
     *   #block_given?, the frame-local primitives).  They normally read the link
     *   cell the call site baked at args[-3]; `super` into a C global rebuilds
     *   no header cells, so there is nothing there and `def binding; super; end`
     *   (rubocop's HTMLFormatter::ERBContext) could not build a Binding.  NULL
     *   when the caller is not known; saved/restored around every builtin
     *   dispatch so a stale frame never leaks into an unrelated call. */
    const korb_value *bi_caller_base;
    uint32_t     bi_caller_line;   /* the `super` line, for Binding#source_location */
    /* `zork` with no receiver misses as NameError, not NoMethodError — the mark
     * is on the call node.  A USER #method_missing that hands it on with `super`
     * reaches the default raiser with no node in sight, so pass the mid here
     * (CRuby's ec->method_missing_reason).  Matching the mid keeps a stale value
     * inert; the default raiser clears it. */
    uint32_t     mm_vcall_mid;
    uint32_t     mm_fcall_mid;            /* any receiverless miss: NoMethodError#private_call? */
    /* same for a private/protected call routed to a user #method_missing: `super`
     * there reports "private method 'x' called" (ostruct) */
    uint32_t     mm_vis_mid;
    uint32_t     mm_super_mid;            /* `super` found nothing and handed a user #method_missing the miss */
    uint8_t      mm_vis;                  /* 1 private, 2 protected */
    /* C extensions (builtins/cext.c): the running extension frames and their unwind targets */
    struct korb_cext_frame *cext_top;
    struct korb_cext_jmp   *cext_jmp;
    struct kcx_recursion   *cext_recursion;   /* rb_exec_recursive's calls in progress on this context */
    bool         trace_in_hook;           /* a TracePoint hook is running on this thread: no events from it */
    const korb_value *eval_link;          /* while :script_compiled is traced: the link of the eval / instance_eval call (its caller's frame) */
    const struct korb_trace_rec *trace_cur_rec;   /* while swapped: the statement running (its file / line) … */
    korb_value  *trace_cur_base;          /* … and its frame's base (an allocation's position) */
    uint8_t      blk_site;                /* korb_send_blk_x → korb_dispatch_method: 1 a literal block's call, 2 `&blk` passing one on */
    uint32_t     trace_ret_line;          /* the line of the `return` unwinding to the traced body (its :return lineno) */
};

/* Point c->ff at the flip-flop store of the thread / fiber now running (NULL: the main thread outside a fiber). */
static inline void korb_ff_sync(CTX *const c)
{
    const struct korb_vm *const vm = c->vm;
    if (vm->running_fiber != NULL && vm->running_fiber != vm->root_fiber) c->ff = &vm->running_fiber->ff;
    else if (vm->cur_thread != NULL && vm->cur_thread != vm->main_thread) c->ff = &vm->cur_thread->ff;
    else c->ff = NULL;
}

/* Exchange CTX's scope save stacks with a switched-out thread's / fiber's. */
static inline void korb_scope_stacks_swap(CTX *const c, struct korb_scope_stacks *const s) {
    const struct korb_scope_stacks t = *s;
    s->refine_saved = c->refine_saved; s->refine_n = c->refine_n; s->refine_cap = c->refine_cap;
    s->cref_saved = c->cref_saved;     s->cref_n = c->cref_n;     s->cref_cap = c->cref_cap;
    s->bref_saved = c->bref_saved;     s->bref_n = c->bref_n;     s->bref_cap = c->bref_cap; s->bref_base = c->bref_base; s->bref_ll = c->bref_ll;
    s->errinfo = c->errinfo;           s->errinfo_n = c->errinfo_n; s->errinfo_cap = c->errinfo_cap;
    s->def_definee = c->def_definee; s->cvar_cref = c->cvar_cref; s->eval_cref = c->eval_cref;
    s->eval_outer_cref = c->eval_outer_cref; s->kwargs_park = c->kwargs_park; s->dm_entry = c->dm_entry; s->exec_blk = c->exec_blk;
    s->eval_act = c->eval_act;
    c->refine_saved = t.refine_saved; c->refine_n = t.refine_n; c->refine_cap = t.refine_cap;
    c->cref_saved = t.cref_saved;     c->cref_n = t.cref_n;     c->cref_cap = t.cref_cap;
    c->bref_saved = t.bref_saved;     c->bref_n = t.bref_n;     c->bref_cap = t.bref_cap; c->bref_base = t.bref_base; c->bref_ll = t.bref_ll;
    c->errinfo = t.errinfo;           c->errinfo_n = t.errinfo_n; c->errinfo_cap = t.errinfo_cap;
    c->def_definee = t.def_definee; c->cvar_cref = t.cvar_cref; c->eval_cref = t.eval_cref;
    c->eval_outer_cref = t.eval_outer_cref; c->kwargs_park = t.kwargs_park; c->dm_entry = t.dm_entry; c->exec_blk = t.exec_blk;
    c->eval_act = t.eval_act;
}
/* A new thread / fiber starts in its creator's cref (its block was written there). */
static inline void korb_scope_stacks_init(const CTX *const c, struct korb_scope_stacks *const s) {
    s->def_definee = c->def_definee; s->cvar_cref = c->cvar_cref; s->eval_cref = c->eval_cref;
    s->eval_outer_cref = c->eval_outer_cref; s->kwargs_park = KORB_NIL; s->dm_entry = c->dm_entry; s->exec_blk = KORB_NIL;
}

/* The block handed to a method lives in the callee's frame (slots), not in
 * CTX — see docs/v2_blocks_design.md (no CTX mutable state, strict
 * no-globals).  Frame top 2 cells: { node_entry|1, def_env|1 } (odd-tagged
 * so the GC root scan skips these non-heap pointers). */

#define ARO_GC_INSTANCE(c)  ((c)->astro_gc)

/* -----------------------------------------------------------------------------
 * GC contract macros (consumed by runtime/precise_gc backends).
 * --------------------------------------------------------------------------- */

/* Root scan = the published slot range, plus stale-residue hygiene:
 * any slot in (top, high_water) may hold a korb_value that was live before an
 * earlier pop and has NOT been fixed up by intervening GCs (it was above
 * top then).  If the mutator later claims such a slot and publishes past
 * it without storing first, the stale bits would be scanned.  Zeroing
 * [top, high_water) at every collection makes unwritten claimed slots
 * read as nil (= 0, skipped by the edge filter).
 *
 * `slots_high_water` therefore has to be the deepest point the MUTATOR has
 * reached, not the deepest top seen at a collection: korb_alloc and every
 * frame reservation raise it.  Tracking only collection tops left the region
 * between them dirty, and a deep expression chain (a 27k-element array
 * literal in the parser gem) published a top above it — the scan then read
 * dangling pointers and the collector copied garbage without bound
 * (rubocop: 240 MB -> 25 GB in seconds). */
#define KORB_SCOPE_STACKS_VISIT(s, ctx, edge_visit) do {                     \
    for (uint32_t _k = 0; _k < (s)->refine_n; _k++)                          \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(s)->refine_saved[_k]);        \
    for (uint32_t _k = 0; _k < (s)->cref_n; _k++)                            \
        if ((s)->cref_saved[_k] != KORB_NIL)                                 \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(s)->cref_saved[_k]);      \
    for (uint32_t _k = 0; _k < (s)->bref_n; _k++) {                          \
        if ((s)->bref_saved[_k] != KORB_NIL && (s)->bref_saved[_k] != 0)     \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(s)->bref_saved[_k]);      \
        if (((uintptr_t)(s)->bref_base[_k] & 2u) && (s)->bref_ll[_k] != KORB_NIL) \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(s)->bref_ll[_k]);         \
    }                                                                        \
    for (uint32_t _k = 0; _k < (s)->errinfo_n; _k++)                         \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(s)->errinfo[_k]);             \
    korb_value *const _cr[5] = { &(s)->def_definee, &(s)->cvar_cref, &(s)->eval_cref, \
                            &(s)->eval_outer_cref, &(s)->kwargs_park };       \
    for (int _k = 0; _k < 5; _k++)                                           \
        if (*_cr[_k] != 0 && *_cr[_k] != KORB_NIL)                           \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, _cr[_k]);                   \
} while (0)

/* AST node units (node.c): a major GC marks the units in use and frees the rest */
struct korb_node_arena;
extern struct korb_node_arena *korb_node_gc_tracing;   /* non-NULL while a major GC traces */
void korb_node_gc_touch(const void *p);
bool korb_node_gc_live_p(const void *p);
bool korb_nodetab_weak_p(const CTX *c);
korb_value korb_nodetab_get(const struct korb_nodetab *t, const void *key);
void korb_nodetab_set(struct korb_nodetab *t, const void *key, korb_value val);
void korb_node_gc_scan_words(const uintptr_t *lo, const uintptr_t *hi);
void korb_node_gc_begin(CTX *c);
void korb_node_gc_orphan(CTX *c, const void *p);
void korb_node_gc_end(CTX *c);
bool korb_node_dead_p(struct korb_node_arena *na, const void *p);
struct Node *korb_node_dead_dummy(struct korb_node_arena *na);
void korb_node_gc_purge(CTX *c);
bool korb_node_gc_allowed(const CTX *c);
uint32_t korb_node_gc_epoch(const struct korb_node_arena *na);
void korb_eval_locals_mark(CTX *c, uint32_t ix);
void korb_eval_locals_sweep(CTX *c);
void *korb_node_unit_alloc(struct korb_node_arena *na, size_t size);
void code_repo_purge_dead(struct korb_node_arena *na, uint32_t floor);
void code_repo_window(struct korb_node_arena *na, bool open);
int korb_node_gc_mode(const struct korb_node_arena *na);
void korb_node_gc_class(const KorbClass *k);
void korb_node_gc_roots(CTX *c);
void korb_hw_check(const CTX *c);   /* KORUBY_HW_CHECK (korb_runtime.c) */
#define AROH_MAJOR_BEGIN(c) korb_node_gc_begin(c)
#define AROH_MAJOR_END(c) korb_node_gc_end(c)
#define AROH_VISIT_ROOTS(c, ctx, edge_visit) do {                            \
    if (korb_node_gc_tracing) korb_node_gc_roots(c);                           \
    if ((c)->vm->cext) korb_cext_visit_roots((c), (ctx), ARO_NOGC_FN(korb_nogc_visit, (void (*)(void *, void **))(edge_visit))); \
    korb_value *_aro_top = (c)->slots_top;                                        \
    if (_aro_top > (c)->slots_high_water) (c)->slots_high_water = _aro_top;  \
    for (korb_value *_p = _aro_top; _p < (c)->slots_high_water; _p++) *_p = 0;    \
    if (UNLIKELY((c)->vm->hw_check)) korb_hw_check(c);                        \
    /* start four cells early: bottom-header frames keep self at base[-1], the   \
     * EP at base[-2], the link at base[-3] and the identity at base[-4]; the     \
     * toplevel frame sits at c->slots, so those four lie below it (every other   \
     * frame's are inside the range already). */                                  \
    for (korb_value *_p = (c)->slots - 4; _p < _aro_top; _p++) {                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, _p);                            \
    }                                                                        \
    for (uint32_t _oi = 0; _oi < (c)->vm->orphan_cnt; _oi++) {               \
        /* a replaced `def`: in a major GC it is a root only while a frame names it (korb_orphan_ephemerons) */ \
        if (korb_node_gc_tracing != NULL && KORB_ORPHAN_WEAK_P((c)->vm->orphans[_oi])) continue; \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->orphans[_oi]->owner);  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->orphans[_oi]->super_owner); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->orphans[_oi]->dm_proc); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->orphans[_oi]->refine_set); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->orphans[_oi]->def_cref); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->orphans[_oi]->cvar_cref); \
    }                                                                        \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->super_new_skip);         \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->puts_fwd_out);           \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->kernel_mod);            \
    if ((c)->vm->cfunc_sigs != 0)                                            \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->cfunc_sigs);         \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->pat_fail_a);                \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->pat_fail_b);                \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->pat_key_hash);              \
    if ((c)->vm->top_self != 0)                                              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->top_self);           \
    for (unsigned _si = 0; _si < 64; _si++)                                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->sdi_cls[_si]);          \
    for (unsigned _si = 0; _si < 32; _si++)                                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->type_klass[_si]);       \
    /* top-level constants (and gvars) are roots; a row owned by a class lives with that class: it is an    \
     * ephemeron (korb_const_ephemerons) and goes when the class does (korb_const_sweep) */                 \
    for (uint32_t _ci = 0; _ci < (c)->vm->const_cnt; _ci++) {                \
        if (AROH_IS_GC_OBJECT((c)->vm->const_owners[_ci])) continue;         \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->const_vals[_ci]);     \
    }                                                                        \
    /* literal table: an unfilled or released cell is 0 */                   \
    for (struct korb_lit_chunk *_lc = (c)->vm->lit_chunks; _lc != NULL; _lc = _lc->next) \
        for (uint32_t _li = 0; _li < _lc->used; _li++)                       \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_lc->cells[_li].v);        \
    /* frozen String-literal pool: same rule */                              \
    for (uint32_t _si = 0; _si < (c)->vm->fstr_cnt; _si++) {                 \
        if ((c)->vm->fstr_pin[_si])                                          \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->fstr_vals[_si]);  \
    }                                                                        \
    for (uint32_t _hi = 0; _hi < 256; _hi++)                                 \
        if ((c)->vm->hkey_cache[_hi] != 0)                                   \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->hkey_cache[_hi]); \
    for (uint32_t _oi2 = 0; _oi2 < (c)->vm->once_cnt; _oi2++) {              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->once_vals[_oi2]);     \
    }                                                                        \
    /* privconsts / deprconsts name their owner weakly (korb_const_sweep) */  \
    /* `$!` stack: exceptions being handled (a suspended thread's / fiber's    \
     * own stack is in its korb_scope_stacks, visited with it). */            \
    for (uint32_t _xi = 0; _xi < (c)->errinfo_n; _xi++) {                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->errinfo[_xi]);            \
    }                                                                        \
    if ((c)->throw_tag != KORB_NIL)                                          \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->throw_tag);              \
    if ((c)->kwargs_park != KORB_NIL)                                        \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->kwargs_park);            \
    if ((c)->def_definee != KORB_NIL)                                        \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->def_definee);            \
    if ((c)->eval_cref != KORB_NIL)                                          \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->eval_cref);              \
    if ((c)->eval_outer_cref != KORB_NIL)                                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->eval_outer_cref);        \
    if ((c)->cvar_cref != KORB_NIL)                                          \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->cvar_cref);              \
    if ((c)->refinements != KORB_NIL)                                        \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->refinements);            \
    if ((c)->refine_sealed != KORB_NIL)                                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->refine_sealed);          \
    if ((c)->inspect_exc != KORB_NIL)                                        \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->inspect_exc);            \
    for (uint32_t _ci = 0; _ci < (c)->cref_n; _ci++)                         \
        if ((c)->cref_saved[_ci] != KORB_NIL)                                \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->cref_saved[_ci]);     \
    for (uint32_t _bi = 0; _bi < (c)->bref_n; _bi++) {                       \
        if ((c)->bref_saved[_bi] != KORB_NIL && (c)->bref_saved[_bi] != 0)   \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->bref_saved[_bi]);     \
        if (((uintptr_t)(c)->bref_base[_bi] & 2u) && (c)->bref_ll[_bi] != KORB_NIL) \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->bref_ll[_bi]);        \
    }                                                                        \
    for (uint32_t _ri = 0; _ri < (c)->refine_n; _ri++) {                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->refine_saved[_ri]);       \
    }                                                                        \
    for (uint32_t _ti = 0; _ti < (c)->catch_n; _ti++) {                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->catch_tags[_ti]);         \
    }                                                                        \
    /* Kernel#srand's remembered last seed (may be a Bignum). */             \
    if ((c)->vm->default_rng_seeded)                                         \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->default_rng_seed);    \
    /* global fn entries (immortal libc): forward each entry's owner edge. */ \
    for (uint32_t _mi = 0; _mi < (c)->vm->method_cnt; _mi++) {               \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->methods[_mi]->owner); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->methods[_mi]->super_owner); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->methods[_mi]->dm_proc); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->methods[_mi]->refine_set); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->methods[_mi]->def_cref); \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->methods[_mi]->cvar_cref); \
    }                                                                        \
    /* weak side tables: objivar is an ephemeron (AROH_EPHEMERON_WALK), \
     * the define_finalizer values are strong; #object_id values are Fixnums. */ \
    for (uint32_t _fi = 0; _fi < (c)->vm->fin.cnt; _fi++)                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->fin.val[_fi]);        \
    for (uint32_t _fi = 0; _fi < (c)->vm->fin_ready_n; _fi++)                \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->fin_ready[_fi]);      \
    /* open closure envs now live in each frame's EP cell (base[-2]), scanned    \
     * as part of the slot range above — no separate registry. */               \
    /* Enumerator::Yielder class object (KORB_NIL before enum init). */        \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->yielder_class);            \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->vis_clone_holders);        \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->top_refinements);          \
    /* dmref / blkdef: a major GC that frees units keeps a row only while its node's unit lives (korb_nodetab_ephemerons) */ \
    if (!korb_nodetab_weak_p(c)) {                                            \
        struct korb_nodetab *const _nt[2] = { &(c)->vm->dmref, &(c)->vm->blkdef }; \
        for (int _ti = 0; _ti < 2; _ti++)                                     \
            for (uint32_t _di = 0; _di < _nt[_ti]->cap; _di++)                \
                if (_nt[_ti]->rows[_di].key != NULL)                          \
                    ARO_GC_VISIT_EDGE((ctx), edge_visit, &_nt[_ti]->rows[_di].val); \
    }                                                                         \
    for (uint32_t _pi = 0; _pi < 64; _pi++)                                  \
        if ((c)->vm->sym_proc_mid[_pi] != 0)                                 \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->sym_proc_cache[_pi]); \
    /* Enumerator::Lazy class object. */                                       \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->lazy_class);               \
    /* cached frozen nil/true/false #to_s strings. */                          \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->str_nil_to_s);             \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->str_true_to_s);            \
    ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->str_false_to_s);           \
    /* the super cache's current entries survive the GC (their classes forwarded) */ \
    for (uint32_t _si = 0; _si < KORB_SCACHE_N; _si++)                       \
        if ((c)->vm->scache[_si].serial == (c)->vm->method_serial - (c)->vm->gc_serial_bumps) { \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->scache[_si].klass); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &(c)->vm->scache[_si].def_class); \
        }                                                                    \
    KORB_GC_CACHES(c);                                                       \
    memset((c)->vm->utf8_ok, 0, sizeof (c)->vm->utf8_ok);                    \
    /* main value-stack, suspended while a fiber runs (active stack scanned   \
     * above as c->slots..slots_top). */                                      \
    /* A suspended stack gets the same stale-residue hygiene as the running one (above): what lies   \
     * between its top and its high water was not fixed up by this collection either. */            \
    if ((c)->vm->running_fiber != NULL && (c)->vm->main_slots != NULL) {      \
        for (korb_value *_p = (c)->vm->main_slots - 4; _p < (c)->vm->main_slots_top; _p++) \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, _p);                         \
        for (korb_value *_p = (c)->vm->main_slots_top; _p < (c)->vm->main_slots_hw; _p++) *_p = 0; \
    }                                                                        \
    /* every live fiber's transfer/captured_self roots + (suspended) value    \
     * stack.  The rep is libc-stable; the active fiber's stack is the         \
     * c->slots scan above. */                                                \
    for (struct KorbFiberRep *_fr = (c)->vm->fiber_list; _fr; _fr = _fr->link) { \
        /* a fiber that is not running lives with its Fiber object: korb_fiber_ephemerons / korb_fiber_sweep */ \
        if (KORB_FIBER_WEAK_P(_fr)) continue;                                \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->transfer);                \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->captured_self);           \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->proc);                    \
        /* a finished fiber that gave its stacks back is not a root: it goes with its Fiber (korb_fiber_sweep) */ \
        if (!(_fr->fstate == 3 && _fr->vslots == NULL))                      \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->fibobj);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->storage);                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->tls);                     \
        KORB_SCOPE_STACKS_VISIT(&_fr->ss, ctx, edge_visit);                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_fr->tilde);                   \
        /* suspended (2) fibers, and running (1) ones that are not on the CPU: \
         * resume-chain ancestors and fibers whose thread is parked keep their   \
         * top in vslots_top (fiber switch_in / thread ctx_save).  The root      \
         * stand-in has no stack (vslots NULL). */                               \
        if (_fr->vslots != NULL && _fr != (c)->vm->running_fiber &&              \
            (_fr->fstate == 2 || _fr->fstate == 1)) {                            \
            for (korb_value *_p = _fr->vslots - 4; _p < _fr->vslots_top; _p++)         \
                ARO_GC_VISIT_EDGE((ctx), edge_visit, _p);                     \
            for (korb_value *_p = _fr->vslots_top; _p < _fr->vslots_hw; _p++) *_p = 0; \
        }                                                                    \
    }                                                                        \
    /* every green thread rep's roots + (suspended) stack range.  The running \
     * thread's stack is the c->slots scan above; an unstarted thread has no  \
     * stack yet (args root covers its inputs); a DEAD thread's stack is      \
     * freed (result/exc stay as roots), except one a fork stopped. */         \
    for (struct korb_thread *_t = (c)->vm->thread_list; _t; _t = _t->next) {  \
        if (!KORB_THREAD_REP_ENDED(_t)) {   /* an ended one's: from its Thread object */ \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->thval);                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->args);                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->blk);                       \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->ractor);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->result);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->exc);                       \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->tls);                       \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->tvars);                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->tl_gv[0]);                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->tl_gv[1]);                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->tl_gv[2]);                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->name);                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->pending_ints);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->tgroup);                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_t->int_masks);                  \
        KORB_SCOPE_STACKS_VISIT(&_t->ss, ctx, edge_visit);                    \
        }                                                                    \
        if (_t != (c)->vm->cur_thread && _t->started && (_t->state != KORB_TH_DEAD || _t->fork_orphan)) { \
            for (korb_value *_p = _t->saved_base - 4; _p < _t->saved_top; _p++)    \
                ARO_GC_VISIT_EDGE((ctx), edge_visit, _p);                     \
            {   /* its own stack, or (suspended inside a fiber) the root stack it parked */ \
                korb_value *const _hw = _t->saved_hw ? _t->saved_hw : _t->saved_main_hw; \
                for (korb_value *_p = _t->saved_top; _p < _hw; _p++) *_p = 0;  \
            }                                                                \
        }                                                                    \
    }                                                                        \
} while (0)

#define AROH_SCAN_EDGES(payload, payload_size, ctx, edge_visit) do {         \
    AroObjectHeader *_h = (AroObjectHeader *)(payload);                      \
    if (KORB_KLASS_WORD_P(_h->flags & KORB_OBJ_TYPE_MASK))                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &((korb_value *)(void *)_h)[1]); \
    switch (_h->flags & KORB_OBJ_TYPE_MASK) {                                \
      case KORB_OBJ_FLOAT:                                                    \
      case KORB_OBJ_STR_BUF:                                                  \
        /* raw double / char[] — no edges */                                 \
        (void)(payload_size);                                               \
        break;                                                               \
      case KORB_OBJ_RATIONAL: {                                              \
        KorbRational *_rt = (KorbRational *)(payload);                       \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_rt->num);                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_rt->den);                     \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_STRING: {                                                \
        KorbString *_s = (KorbString *)(payload);                            \
        ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_s->buf);  /* may be _s itself */ \
        (void)(payload_size);                                                \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_EXCEPTION: {                                             \
        KorbException *_e = (KorbException *)(payload);                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_e->msg);                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_e->exc_class);               \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_e->cause);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_e->ivars);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_e->backtrace);                \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_ARRAY: {                                                 \
        KorbArray *_a = (KorbArray *)(payload);                             \
        KorbArrayItems *_ai0 = _a->items_priv;                              \
        KorbArrayItems *_ai1;                                                \
        if (__builtin_expect(_a->head.flags & KORB_FL_ARY_VIEW, 0)) {   /* ARYSHARE: follow the payload, keep the offset */ \
            void **const _vs = (void **)(uintptr_t)((char *)_a + KORB_ARY_DATA_OFF); \
            void *const _vb0 = *_vs;                                         \
            const ptrdiff_t _vo = (const char *)_ai0 - (const char *)_vb0;  \
            ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, _vs);                   \
            _ai1 = (KorbArrayItems *)(uintptr_t)((char *)*_vs + _vo);        \
            ARO_GC_RAW_STORE(&_a->items_priv, _ai1);                         \
            _ai1 = (KorbArrayItems *)(uintptr_t)((char *)ARO_GC_INTERIOR_AT(edge_visit, _vb0, *_vs) + _vo); \
        } else {                                                             \
            ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_a->items_priv);  /* may be _a itself */ \
            _ai1 = ARO_GC_INTERIOR_AT(edge_visit, _ai0, _a->items_priv);    \
        }                                                                    \
        {   /* the elements are wherever the visit left the payload's contents */ \
            korb_value *const _ad = (korb_value *)(uintptr_t)((char *)_ai1 + KORB_ARY_DATA_OFF); \
            for (uint32_t _ai2 = 0; _ai2 < _a->len; _ai2++)                 \
                ARO_GC_VISIT_EDGE((ctx), edge_visit, &_ad[_ai2]);           \
        }                                                                    \
        (void)(payload_size);                                                \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_VALUE_ARRAY:                                             \
        /* Deliberately NOT self-scanned.  payload_size gives the CAPACITY;   \
         * the logical length lives in the owner, and the slots past it are   \
         * dead.  Walking them keeps garbage alive and — worse — hands the    \
         * collector words that are not korb_values at all (the edge filter admits \
         * any 8-aligned non-zero word), which is how a plain integer reached \
         * forward_payload.  Each owner walks its own live prefix: Array by   \
         * len, Hash by 2*len, Object by ivar_capa (whose tail is kept nil),  \
         * Env by n.  An items buffer has exactly one owner — the four sites  \
         * that assign it all allocate it fresh — so nothing is missed and    \
         * nothing is scanned twice.  (EXPERIMENT ARYSHARE: an Array's is     \
         * also walked by the views that borrow it, each its own range — a    \
         * second visit of a slot must be a no-op, as a Cheney forward's is.) */ \
        (void)(payload_size);                                                \
        break;                                                               \
      case KORB_OBJ_HASH: {                                                  \
        KorbHash *_hh = (KorbHash *)(payload);                              \
        KorbArrayItems *const _hi0 = _hh->items_priv;                       \
        ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_hh->items_priv);  /* may be _hh itself */ \
        {  /* pairs: [k0,v0,k1,v1,...], 2 per live pair, wherever the visit left them */ \
            korb_value *const _hd = (korb_value *)(uintptr_t)((char *)ARO_GC_INTERIOR_AT(edge_visit, _hi0, _hh->items_priv) + KORB_HASH_DATA_OFF) + 2 * (size_t)_hh->off; \
            const uint32_t _hn = _hh->len * 2u;                             \
            for (uint32_t _hi = 0; _hi < _hn; _hi++)                        \
                ARO_GC_VISIT_EDGE((ctx), edge_visit, &_hd[_hi]);            \
        }                                                                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_hh->default_val);            \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_hh->default_proc);           \
        if (_hh->index) ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_hh->index); /* raw uint32 table */ \
        _hh->id_mask = 0;  /* the address index: keys may have moved */ \
        if (_hh->khints) ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_hh->khints); /* raw uint64 table */ \
        if (_hh->kindex) ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_hh->kindex); /* raw uint32 table */ \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_RANGE: {                                                 \
        KorbRange *_rg = (KorbRange *)(payload);                            \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_rg->rbegin);                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_rg->rend);                   \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_COMPLEX: {                                               \
        KorbComplex *_cx = (KorbComplex *)(payload);                         \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cx->re);                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cx->im);                      \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_ENUMERATOR: {                                            \
        KorbEnumerator *_en = (KorbEnumerator *)(payload);                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_en->values);                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_en->desc);                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_en->source);                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_en->ops);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_en->size_proc);              \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_SET: {                                                   \
        KorbSet *_st = (KorbSet *)(payload);                                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_st->elems);                  \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_st->tbl);                    \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_REGEXP: {                                                \
        KorbRegexp *_re = (KorbRegexp *)(payload);                          \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_re->source);                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_re->timeout);                \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_re->to_s);                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_re->ss_g);                   \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_MATCHDATA: {                                             \
        KorbMatchData *_md = (KorbMatchData *)(payload);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_md->subject);               \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_md->regexp);                \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_md->offsets);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_md->sbuf);                 \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_METHOD: {                                                \
        KorbMethod *_m = (KorbMethod *)(payload);                           \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_m->recv);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_m->owner);                   \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_BINDING: {                                              \
        KorbBinding *_b = (KorbBinding *)(payload);                         \
        if (korb_node_gc_tracing) korb_node_gc_touch(_b->src_node);           \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->env);                     \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->self);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->extra);                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->cref);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->outer_cref);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->refine_set);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->definee);                 \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_b->cvar);                    \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_FIBER:   /* its KorbFiberRep is a root (vm->fiber_list), not a korb_thread */ \
        (void)(payload_size);                                               \
        break;                                                               \
      case KORB_OBJ_THREAD: {                                                \
        struct korb_thread *const _tr = ((KorbThread *)(payload))->rep;       \
        if (_tr != NULL && KORB_THREAD_REP_ENDED(_tr)) {                     \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->args); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->blk); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->ractor); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->result); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->exc); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->tls); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->tvars); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->tl_gv[0]); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->tl_gv[1]); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->tl_gv[2]); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->name); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->pending_ints); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->tgroup); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_tr->int_masks); \
        }                                                                    \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_MUTEX:                                                   \
      case KORB_OBJ_CONDVAR:                                                 \
        /* handle / libc-ptr のみ (fiber・thread rep は vm list 経由で scan) */ \
        (void)(payload_size);                                               \
        break;                                                               \
      case KORB_OBJ_ARITHSEQ: {                                              \
        KorbArithSeq *_as = (KorbArithSeq *)(payload);                       \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_as->recv);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_as->a0);                      \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_as->a1);                      \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_BIGNUM:                                                  \
        /* no korb_value edges; mpz limbs are external malloc (copied as a raw    \
         * pointer when this object moves). */                               \
        (void)(payload_size);                                                \
        break;                                                               \
      case KORB_OBJ_OBJECT: {                                                \
        KorbObject *_ob = (KorbObject *)(payload);                          \
        KorbArrayItems *const _iv0 = _ob->ivars;                            \
        ARO_GC_VISIT_EDGE_PTR((ctx), edge_visit, &_ob->ivars);             \
        /* The live count is vm->shapes[shape_id].ivar_count, which this      \
         * macro has no CTX to reach — so walk ivar_capa instead.  That is    \
         * exact, not conservative: the store is zero-filled at alloc, only   \
         * ever grows, and korb_ivar_remove nils the slot it vacates. */      \
        if (_ob->ivars) {                                                    \
            korb_value *const _od = (korb_value *)(uintptr_t)((char *)ARO_GC_INTERIOR_AT(edge_visit, _iv0, _ob->ivars) + KORB_OBJ_IV_OFF); \
            for (uint32_t _oi2 = 0; _oi2 < _ob->ivar_capa; _oi2++)          \
                ARO_GC_VISIT_EDGE((ctx), edge_visit, &_od[_oi2]);           \
        }                                                                    \
        if (UNLIKELY(_ob->head.flags & KORB_FL_CDATA))   /* the extension's dmark */ \
            korb_cext_scan(_ob, (ctx), ARO_NOGC_FN(korb_nogc_visit, (void (*)(void *, void **))(edge_visit))); \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_CLASS: {                                                 \
        KorbClass *_cl = (KorbClass *)(payload);                            \
        if (korb_node_gc_tracing) korb_node_gc_class(_cl);                    \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->superclass);            \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->included);             \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->prepended);           \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->chain);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->members);             \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->cvars);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->class_ivars);        \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->enclosing);          \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->subclasses);         \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->lex_parent);         \
        if (_cl->attached) ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->attached); \
        if (_cl->name_fstr) ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->name_fstr); \
        if (_cl->ext_skip) ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->ext_skip); \
        /* a current cached MRO is forwarded rather than dropped at every GC (railsbench re-linearized \
         * on each super after a GC: 3% of its instructions); a stale one is never read again. */ \
        if (_cl->cmc && _cl->cmc->epoch == KORB_CMC_EPOCH(_cl->cmc->vm)) \
            for (uint32_t _ci = 0; _ci <= _cl->cmc->mask; _ci++)                 \
                if (_cl->cmc->e[_ci].mid_plus1)                                  \
                    ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->cmc->e[_ci].def_class); \
        if (_cl->mro_c && _cl->mro_ser == _cl->vm->mro_serial) \
            for (uint32_t _ri = 0; _ri < _cl->mro_n; _ri++)                 \
                ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->mro_c[_ri]);     \
        /* method entries are immortal libc; forward each entry's owner edge. */ \
        for (uint32_t _mi = 0; _mi < _cl->method_cnt; _mi++) {              \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->methods[_mi]->owner); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->methods[_mi]->super_owner); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->methods[_mi]->dm_proc); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->methods[_mi]->refine_set); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->methods[_mi]->def_cref); \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_cl->methods[_mi]->cvar_cref); \
        }                                                                  \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_ENV: {                                                   \
        KorbEnv *_ev = (KorbEnv *)(payload);                                \
        if (korb_node_gc_tracing) korb_node_gc_scan_words((const uintptr_t *)&_ev->id, (const uintptr_t *)&_ev->id + 1); \
        if (korb_node_gc_tracing) korb_node_gc_touch(_ev->home);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_ev->prev);   /* odd slots-ptr skipped, KorbEnv* fwd */ \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_ev->blk);    /* 0 / nil skipped, reified block Proc fwd */ \
        if (_ev->closed) {                                                   \
            KorbArrayItems *const _vl0 = (KorbArrayItems *)(uintptr_t)_ev->vals; \
            ARO_GC_VISIT_EDGE((ctx), edge_visit, &_ev->vals);  /* open: loc->slots root */ \
            if (_ev->vals) {   /* allocated with exactly n slots */           \
                korb_value *const _vd = korb_items_data(ARO_GC_INTERIOR_AT(edge_visit, _vl0, (KorbArrayItems *)(uintptr_t)_ev->vals)); \
                for (uint32_t _vi = 0; _vi < _ev->n; _vi++)                 \
                    ARO_GC_VISIT_EDGE((ctx), edge_visit, &_vd[_vi]);        \
            }                                                                \
        }                                                                    \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      case KORB_OBJ_PROC: {                                                  \
        KorbProc *_pr = (KorbProc *)(payload);                              \
        if (korb_node_gc_tracing) korb_node_gc_touch(_pr->iseq);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_pr->env);    /* odd slots-ptr skipped, KorbEnv* fwd */ \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_pr->self);                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_pr->refine_set);             \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_pr->meth);                   \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_pr->eval_cref);              \
        ARO_GC_VISIT_EDGE((ctx), edge_visit, &_pr->eval_outer_cref);        \
        (void)(payload_size);                                               \
        break;                                                               \
      }                                                                      \
      default:                                                               \
        ASTRO_ASSERT(0 && "SCAN_EDGES: unknown head.flags type");            \
    }                                                                        \
} while (0)

/* Scan-safe init for backends that delegate payload init to the sample
 * (gc_copy zero-inits internally; gc_mark_freelist calls this). */
#define AROH_INIT_PAYLOAD(payload, size_bytes)                               \
    memset((char *)(payload) + sizeof(AroObjectHeader), 0,                   \
           (size_bytes) - sizeof(AroObjectHeader))
#define AROH_INIT_BYTE_PAYLOAD(payload, size_bytes) ((void)0)

/* Finalizer: free a collected Bignum's external GMP limbs.  Only KORB_OBJ_BIGNUM
 * is registered (aro_gc_finalize_register in korb_big_from_mpz), so the walk only
 * ever hands this macro a dead bignum — the type check is belt-and-suspenders.
 *
 * Also drops the limb bytes from the GC's external-pressure counter (the malloc-
 * increase analogue) so it tracks live external memory.  `c` here is the CTX
 * parameter of aro_gc_finalize_walk — the macro's ONLY expansion site (gc_common.c)
 * — so no GMP allocator hook / process-global is needed (the create site,
 * korb_big_from_mpz, accounts the matching +delta with its own c). */
/* `c` is the CTX parameter of aro_gc_finalize_walk — the macro's ONLY expansion
 * site (gc_common.c) — so finalizers reach the context without a process-global.
 * Each case frees only memory the object OWNS; shared/immortal data (a method
 * entry's body / opt_defaults / kw_info live in the immortal AST; both copies of
 * a define_method'd entry share them) is NOT freed here. */
#define KORB_FINALIZE_BIGNUM_CASE                                              \
      case KORB_OBJ_BIGNUM: {                                                  \
        KorbBignum *_aro_bz = (KorbBignum *)_aro_h;   /* _aro_h = the payload */ \
        aro_gc_account_external(c, -(ssize_t)korb_mp_extbytes(_aro_bz->z));     \
        korb_mp_free(_aro_bz->z);                                              \
        break;                                                                 \
      }
void korb_weak_walk(CTX *c);
#define AROH_WEAK_WALK(c) (korb_weak_walk(c), korb_cext_weak_walk(c))
bool korb_ephemeron_walk(CTX *c);
void korb_orphan_sweep(CTX *c);
/* An entry out of its table that only a running frame can still name: a replaced Ruby `def` no Method pinned, one a late mix
 * moved out (KORB_OCC_SPLIT) or an occurrence copy that mix took off its chain (mro_occ 2).  Not a copy still on a chain
 * (korb_method_occ): its original names it through occ_next. */
#define KORB_ORPHAN_WEAK_P(m) (!(m)->pinned && !(m)->core && (m)->kind == KORB_METHOD_ISEQ && (m)->body != NULL && \
                               ((m)->mro_occ == 0 || (m)->mro_occ == 2 || ((m)->occ_key & KORB_OCC_SPLIT)) && (m)->occ_next == NULL && !AROH_IS_GC_OBJECT((m)->dm_proc))
void korb_fiber_sweep(CTX *c);
bool korb_fiber_ephemerons(CTX *c);
/* created (0) or suspended (2), with stacks of its own: nothing but its Fiber object can switch into it */
#define KORB_FIBER_WEAK_P(fr) (((fr)->fstate == 0 || (fr)->fstate == 2) && (fr)->vslots != NULL && !(fr)->fork_root && AROH_IS_GC_OBJECT((fr)->fibobj))
#define AROH_EPHEMERON_WALK(c) korb_ephemeron_walk(c)
#define AROH_FINALIZE(payload) do {                                            \
    AroObjectHeader *_aro_h = (AroObjectHeader *)(payload);                    \
    switch (_aro_h->flags & KORB_OBJ_TYPE_MASK) {                              \
      case KORB_OBJ_CLASS: {                                                   \
        KorbClass *_aro_cl = (KorbClass *)_aro_h;                             \
        for (uint32_t _mi = 0; _mi < _aro_cl->method_cnt; _mi++)              \
            free(_aro_cl->methods[_mi]);   /* per-class calloc'd entries */    \
        free(_aro_cl->methods);            /* the libc method-ptr array */     \
        free(_aro_cl->mid_idx);                                                \
        free(_aro_cl->mro_c);                                                  \
        free(_aro_cl->cmc);                                                    \
        break;                                                                 \
      }                                                                        \
      KORB_FINALIZE_BIGNUM_CASE                                                \
      case KORB_OBJ_OBJECT:                                                    \
        if (_aro_h->flags & KORB_FL_CDATA) korb_cext_finalize(_aro_h);         \
        break;                                                                 \
      default: break;                                                          \
    }                                                                          \
  } while (0)

/* -----------------------------------------------------------------------------
 * Options
 * --------------------------------------------------------------------------- */
/* $RUBY_DESCRIPTION — the `-v` banner and the RUBY_DESCRIPTION constant must
 * agree (command_line/rubyopt_spec compares them). */
#define KORUBY_RUBY_DESCRIPTION "ruby 4.1.0 (koruby/ASTro) [x86_64-linux]"

struct koruby_option {
    bool plain;          /* --plain: ignore the code store */
    bool compiled_only;  /* --compiled-only: run only baked SDs; poison unswapped bodies (compile-miss detect) */
    bool bind_lazy;      /* KORUBY_BIND=lazy: bind a body to SD_<H> at its first run, not at startup / load */
    const char *bind_trace;   /* KORUBY_BIND_TRACE: the file korb_bind_body appends "H bound" to */
    bool aot_compile;    /* --aot-compile: run + bake at exit */
    bool pg_compile;     /* --pg-compile: M0 = same bake as AOT */
    bool preload_bake;   /* --preload-bake (internal): the empty run that bakes preload_store (ensure_preload) */
    bool baking;         /* --aot-compile / --pg-compile / --build: the parser also registers the lazily built call entries */
    bool clear_store;    /* --ccs */
    bool dump_ast;       /* --dump-ast */
    const char *emit_prelude_ast;   /* --emit-prelude-ast=FILE: write the prelude's builder (prelude_ast.so's source) and exit */
    bool quiet;
    bool verbose;
    int  verbose_warn;   /* -w/-W2 → 1 ($VERBOSE=true), -W0 → -1 (nil), 0 = default */
    bool debug;          /* -d / --debug: $DEBUG = true */
    bool frozen_literals;/* --enable-frozen-string-literal */
    bool debug_fsl;      /* --debug-frozen-string-literal (or --debug): a frozen literal remembers where it was made */
    bool fsl_off;        /* --disable-frozen-string-literal: literals are plain, not chilled */
    bool no_rubyopt;     /* --disable-rubyopt / --disable-all: ignore $RUBYOPT */
    bool no_gems;        /* --disable-gems: do not define Gem */
    bool no_did_you_mean;/* --disable-did_you_mean: do not define DidYouMean */
    bool no_error_highlight;/* --disable-error_highlight: do not define ErrorHighlight */
    bool no_syntax_suggest; /* --disable-syntax_suggest: do not define SyntaxSuggest */
    bool switch_args;    /* -s: leading -name[=value] args become globals */
    bool loop_gets;      /* -n / -p: wrap the program in a `while gets` loop */
    bool loop_print;     /* -p: also print $_ each iteration */
    bool auto_split;     /* -a: $F = $_.split each iteration */
    bool chomp_lines;    /* -l: chomp $_ and set $\ = $/ */
    const char *inplace; /* -i[ext]: ARGF edits its files in place ("" = no backup); NULL = off */
    bool skip_to_ruby;   /* -x: ignore everything before the first #!...ruby line */
    bool search_path;    /* -S: look the script up in $RUBYPATH, then $PATH */
    bool syntax_check;   /* -c: parse only, print "Syntax OK" */
    uint8_t dump_mode;   /* --dump= / -y: parse only — 1 prints the parse tree, 2 nothing (insns / yydebug have no koruby form) */
    const char *field_sep;   /* -Fpattern: $; becomes Regexp.new(pattern); NULL = not given */
    bool rec_sep_given;  /* -0[octal] was given: rec_sep/rec_sep_len are $/ (NULL = nil) */
    const char *rec_sep;
    uint32_t rec_sep_len;
    const char *wcat[8]; /* -W:[no-]category in order ("no-" kept), applied as Warning[cat] = !no after -w */
    uint32_t wcat_cnt;
    bool backtrace_limit_given;  /* --backtrace-limit=N was passed (0 is a valid N) */
    long backtrace_limit;        /* how many "from" lines an uncaught-exception report may print */
    const char *kcode;   /* -K<letter>: the default external encoding name, or NULL */
    const char *extenc;  /* -E ext[:int] external encoding name, or NULL */
    const char *intenc;  /* -E's internal encoding name, or NULL */

    /* referenced by framework-generated ALLOC_ helpers */
    bool record_all;
    bool prof_run;       /* this run collects a P, bakes with one or reads the app's: known before the script is parsed, when vm->prof is not */
};

/* libastrogre.so has its own global `OPTION` (struct astrogre_option), and the
 * interpreter is linked -rdynamic, so ours preempted the library's: astrogre
 * then read koruby's fields.  `-w` / `-W0` landed on its cs_verbose and spammed
 * "cs_miss: …" onto stderr from every regex.  Give ours a private ABI name; the
 * source (main.c, generated ALLOC_ helpers) keeps writing OPTION. */
#define OPTION korb_option
extern struct koruby_option OPTION;

/* A growable byte buffer for building a String's bytes in C (gsub / join):
 * stack-backed until KORB_BB_SBUF, then malloc.  Replaces open_memstream, whose
 * FILE + 4 KB calloc and per-fwrite locking were ~25 % of railsbench's gsub. */
#define KORB_BB_SBUF 512u
struct korb_bb { char *p; uint32_t len, cap; char sbuf[KORB_BB_SBUF]; };
static inline void korb_bb_init(struct korb_bb *const b) { b->p = b->sbuf; b->len = 0; b->cap = KORB_BB_SBUF; }
static inline void korb_bb_free(struct korb_bb *const b) { if (b->p != b->sbuf) free(b->p); }
static __attribute__((noinline)) void korb_bb_grow(struct korb_bb *const b, const size_t need) {
    size_t cap = (size_t)b->cap * 2; if (cap < (size_t)b->len + need) cap = (size_t)b->len + need;
    if (cap > UINT32_MAX) { fprintf(stderr, "koruby: string too long\n"); abort(); }
    char *const np = b->p == b->sbuf ? memcpy(malloc(cap), b->sbuf, b->len) : realloc(b->p, cap);
    if (!np) { fprintf(stderr, "koruby: out of memory\n"); abort(); }
    b->p = np; b->cap = (uint32_t)cap;
}
static inline void korb_bb_put(struct korb_bb *const b, const void *const restrict src, const size_t n) {
    if (UNLIKELY((size_t)b->len + n > b->cap)) korb_bb_grow(b, n);
    memcpy(b->p + b->len, src, n); b->len += (uint32_t)n;
}
static inline void korb_bb_putc(struct korb_bb *const b, const char ch) {
    if (UNLIKELY(b->len == b->cap)) korb_bb_grow(b, 1);
    b->p[b->len++] = ch;
}
/* Everything written to a memstream by fn lands in b (the slow path for values that only know how to print to a FILE). */
#define KORB_BB_VIA_FILE(b, fn) do { char *vb_ = NULL; size_t vz_ = 0; FILE *const vf_ = open_memstream(&vb_, &vz_); \
    if (!vf_) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); } \
    fn; fclose(vf_); korb_bb_put((b), vb_, vz_); free(vb_); } while (0)

#endif /* KORUBY_CONTEXT_H */
