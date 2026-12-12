// Two phases, two guards: constants + compile-side macros on first inclusion,
// the relocation applier when the loader includes us with ASTRO_LOADER_IMPL.
#ifndef ASTRO_HOLE_ARCH_X86_64_H
#define ASTRO_HOLE_ARCH_X86_64_H

// x86-64 backend for the loader path.  See loader/arch.h for the contract.

#define ASTRO_ARCH_SUPPORTED 1
#define ASTRO_ARCH_NAME      "x86-64"

// op/*.o build flags.  -fno-jump-tables keeps .rodata free of code addresses
// that would need their own relocation pass.
// The hole descriptor stays in the object (section .astro_desc, never copied
// into an instance): the loader reads it from the .o it weaves.
// -fpie: data is rip-relative, so an instance runs correctly at any address
// (an absolute 32-bit datum reference would pin the arena below 4 GB, which
// buys 16 bytes of code per SD and costs the freedom to place it), and host
// calls stay direct rel32.  Holes are 64-bit absolute immediates, which -fpie
// leaves alone.  A call that turns out not to reach goes through an arena stub,
// so the same object is correct whether or not the arena landed near the host.
// Measured on optcarrot (sp4): near 231.0 fps, far (stubs) 228.1, and the
// -fno-plt/GOT shape this replaced 223.7.
#define ASTRO_ARCH_CFLAGS \
    "-fpie -fno-jump-tables -fno-asynchronous-unwind-tables"

// A call whose target is out of rel32 range needs a trampoline, exactly as a
// linker's PLT entry does: movabs $target,%r11 ; jmp *%r11.  %r11 is the ABI's
// scratch register, so no argument or return register is disturbed.
#define ASTRO_ARCH_STUB_SIZE 16

#endif /* ASTRO_HOLE_ARCH_X86_64_H */

// ---- compile side: how a hole becomes an immediate --------------------------
// Own guard: the first include may come from a translation unit that has not
// defined ASTRO_SD_PATCH (the host), and a later one may.
#if defined(ASTRO_SD_PATCH) && !defined(ASTRO_HOLE_ARCH_X86_64_IMM_H)
#define ASTRO_HOLE_ARCH_X86_64_IMM_H
// `P` is `extern char _astro_hole_base[]`, so `P + k` is a link-time constant
// and its relocation carries k as the addend — that addend is the hole number.
//
// The asm is not decoration.  Written as plain C, gcc folds `base + k` into an
// addressing-mode displacement, or derives one hole from another
// (`lea -0x54(%r12)`) — and then patching the immediates independently produces
// code that reads another node's values.  One movabs per hole, opaque to the
// optimiser, is the property the loader depends on.  The "i" constraint is why
// inline SDs are always_inline in this mode.
#define ASTRO_ARCH_HOLE_IMM(k) __extension__({ \
    uintptr_t _hv; __asm__("movabsq $%p1, %0" : "=r"(_hv) : "i"(P + (k))); _hv; })
// A hole whose value fits 32 unsigned bits: `movl $imm32, %r32` (5 bytes against
// movabs's 10) with an R_X86_64_32 relocation, which astro_arch_reloc_apply
// range-checks.  Still one opaque instruction per hole.
#define ASTRO_ARCH_HOLE_IMM32(k) __extension__({ \
    uint32_t _hv; __asm__("movl $%p1, %k0" : "=r"(_hv) : "i"(P + (k))); _hv; })
// Immediate store: `movq $imm32, m64` (8 bytes, no register) carries the hole as
// an R_X86_64_32S relocation, which astro_arch_reloc_apply range-checks.  Only
// for hole values that fit a SIGNED 32-bit immediate; the loader refuses the
// relocation (and the load fails) rather than truncating if one does not.
#define ASTRO_ARCH_HOLE_STORE32(k, lv) \
    __asm__("movq $%p1, %0" : "=m"(lv) : "i"(P + (k)))
// A hole the C compiler can see as one value wherever it is read: the low 32
// bits of the address of the hole's own symbol.  Plain C, so two reads are one
// link-time constant to the optimiser (an asm's result never is), and a symbol
// per hole, so no hole is derived from another.  -fpie materialises it
// pc-relative (`lea sym(%rip)`), and the loader sets the displacement so that
// the low 32 bits come out as the value (astro_arch_reloc_apply_low32); the
// upper bits are not the value's, and the cast keeps the compiler from using them.
#define ASTRO_ARCH_HOLE_SYM32_(k) __extension__({ \
    extern char _astro_hole_eq_##k[] __attribute__((visibility("hidden"))); \
    (uint32_t)(uintptr_t)_astro_hole_eq_##k; })
#define ASTRO_ARCH_HOLE_SYM32(k) ASTRO_ARCH_HOLE_SYM32_(k)
// A hole that is a function: its own symbol again, called as any extern function (`call rel32`).  The loader
// gives the symbol the hole's value, through a stub when rel32 does not reach.
#define ASTRO_ARCH_HOLE_FN_(k) __extension__({ \
    extern void _astro_hole_fn_##k(void) __attribute__((visibility("hidden"))); \
    &_astro_hole_fn_##k; })
#define ASTRO_ARCH_HOLE_FN(k) ASTRO_ARCH_HOLE_FN_(k)
#endif

// ---- load side: relocation application ---------------------------------------
#if defined(ASTRO_LOADER_IMPL) && !defined(ASTRO_HOLE_ARCH_X86_64_LOAD_H)
#define ASTRO_HOLE_ARCH_X86_64_LOAD_H

#define ASTRO_ARCH_ELF_MACHINE EM_X86_64

#ifndef R_X86_64_GOTPCRELX
#define R_X86_64_GOTPCRELX 41
#endif
#ifndef R_X86_64_REX_GOTPCRELX
#define R_X86_64_REX_GOTPCRELX 42
#endif

// Bytes written by a relocation of this type; 0 = this backend cannot do it.
static inline size_t
astro_arch_reloc_width(unsigned type)
{
    switch (type) {
    case R_X86_64_64:  return 8;
    case R_X86_64_32:
    case R_X86_64_32S:
    case R_X86_64_PC32:
    case R_X86_64_PLT32:
    case R_X86_64_GOTPCREL:
    case R_X86_64_GOTPCRELX:
    case R_X86_64_REX_GOTPCRELX: return 4;
    default: return 0;
    }
}

// True when the type resolves through a GOT slot the loader must allocate.
static inline bool
astro_arch_reloc_needs_got(unsigned type)
{
    return type == R_X86_64_GOTPCREL || type == R_X86_64_GOTPCRELX
        || type == R_X86_64_REX_GOTPCRELX;
}

// Apply one relocation.  `where` is in the writable view, `wherex` the address
// the same bytes will run at, `S` the resolved symbol value, `A` the addend,
// `got`/`gotx` the writable/executable address of this relocation's GOT slot
// (only when astro_arch_reloc_needs_got).  false = out of range / unsupported.
static inline bool
astro_arch_reloc_apply(unsigned type, char *where, uintptr_t wherex,
                       uintptr_t S, int64_t A, char *got, uintptr_t gotx)
{
    switch (type) {
    case R_X86_64_64: { uint64_t v = S + (uint64_t)A; memcpy(where, &v, 8); return true; }
    case R_X86_64_32: {
        uint64_t v = S + (uint64_t)A;
        if (v > 0xffffffffu) return false;
        uint32_t w = (uint32_t)v; memcpy(where, &w, 4); return true;
    }
    case R_X86_64_32S: {
        // Wrap-safe: signed overflow in the check itself would be UB.
        const int64_t v = (int64_t)(S + (uint64_t)A);
        if (v < INT32_MIN || v > INT32_MAX) return false;
        int32_t w = (int32_t)v; memcpy(where, &w, 4); return true;
    }
    case R_X86_64_PC32:
    case R_X86_64_PLT32: {
        const int64_t v = (int64_t)(S + (uint64_t)A - wherex);
        if (v < INT32_MIN || v > INT32_MAX) return false;
        int32_t w = (int32_t)v; memcpy(where, &w, 4); return true;
    }
    case R_X86_64_GOTPCREL:
    case R_X86_64_GOTPCRELX:
    case R_X86_64_REX_GOTPCRELX: {
        // -fno-plt turns host calls into `call *sym@GOTPCREL(%rip)`; give each
        // instance its own slot so the target is reachable from anywhere.
        if (!got) return false;                    // caller reserved no slot
        memcpy(got, &S, 8);
        const int64_t v = (int64_t)(gotx + (uint64_t)A - wherex);
        if (v < INT32_MIN || v > INT32_MAX) return false;
        int32_t w = (int32_t)v; memcpy(where, &w, 4); return true;
    }
    default: return false;
    }
}

// A relocation against an ASTRO_ARCH_HOLE_SYM32 symbol: only the low 32 bits of
// the address computed there are read, so the value always fits (mod 2^32).
#define ASTRO_ARCH_RELOC_LOW32 1
static inline bool
astro_arch_reloc_apply_low32(const unsigned type, char *const where, const uintptr_t wherex, const uint32_t v, const int64_t A)
{
    switch (type) {
    case R_X86_64_PC32: { const uint32_t w = (uint32_t)((uint64_t)v + (uint64_t)A - wherex); memcpy(where, &w, 4); return true; }
    case R_X86_64_64:   { const uint64_t w = (uint64_t)v + (uint64_t)A; memcpy(where, &w, 8); return true; }
    default: return false;
    }
}

static inline bool
astro_arch_reloc_is_pcrel32(const unsigned type)
{
    return type == R_X86_64_PC32 || type == R_X86_64_PLT32;
}

static inline bool
astro_arch_reloc_pcrel32_fits(const uintptr_t S, const int64_t A, const uintptr_t wherex)
{
    const int64_t v = (int64_t)(S + (uint64_t)A - wherex);
    return v >= INT32_MIN && v <= INT32_MAX;
}

static inline void
astro_arch_make_stub(char *const w, const uintptr_t target)
{
    static const unsigned char code[ASTRO_ARCH_STUB_SIZE] = {
        0x49, 0xbb, 0, 0, 0, 0, 0, 0, 0, 0,   // movabs $target,%r11
        0x41, 0xff, 0xe3,                      // jmp *%r11
        0xcc, 0xcc, 0xcc                       // pad
    };
    memcpy(w, code, sizeof(code));
    memcpy(w + 2, &target, 8);
}

// The two views alias the same pages; x86 keeps their instruction caches
// coherent, and an instance is only reachable after its dispatcher pointer is
// published, so nothing further is needed here.
static inline void
astro_arch_sync_icache(const char *addr, size_t len) { (void)addr; (void)len; }

#endif /* ASTRO_LOADER_IMPL */
