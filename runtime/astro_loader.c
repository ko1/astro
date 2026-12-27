// ASTro node-weaving loader (docs/idea_code_store.md §2.6).
//
// A normal loader resolves an object's relocations from a symbol table, once,
// when a module is mapped.  This one instantiates the SAME object once per AST
// node and resolves its relocations from that node's run-time state — the hole
// values the pool already collected: interned IDs, inline-cache addresses, the
// child NODE pointers.  The node is the symbol table, and the values are woven
// into a private copy of the shared template.
//
// #included from astro_code_store.c when the pool path is on, the OS can give
// us aliased W^X mappings, and the architecture has a backend.  Everything
// instruction-set specific — which relocations exist, how a hole becomes an
// immediate, where the code may live, what flags op/*.o needs, i-cache
// coherency — lives in loader/arch_<isa>.h behind the contract in loader/arch.h.
// Anything unsupported returns false and the body keeps its pool-mode SD.

#define ASTRO_LOADER_IMPL 1
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "loader/arch.h"

// memfd_create is behind _GNU_SOURCE, and this file is #included late into the
// host's translation unit — call the syscall directly instead.
#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001U
#endif
static int
astro_ld_memfd(const char *name, unsigned flags)
{
#ifdef SYS_memfd_create
    return (int)syscall(SYS_memfd_create, name, flags);
#else
    (void)name; (void)flags;
    return -1;
#endif
}

// ---- code arena ------------------------------------------------------------
//
// One reservation, two views of the same pages (memfd): a writable one the
// loader patches through, and an executable one in the low 2 GB (the medium
// code model addresses .rodata with 32-bit absolutes, so the address the code
// runs at must fit there).  Aliasing keeps W^X without a single per-chunk
// mprotect, which is what let chunks be page-granular before: instances now
// pack at their own alignment (16 B floor, raised to the object's strictest
// section alignment — 32 B for the .rodata.cst32 the AVX constants land in).

static struct {
    char *w, *x;                 // write view / exec view of the same bytes
    size_t used, prev_used, size;
    size_t cold_lo, prev_cold_lo;   // EXPERIMENT (ASTRO_LD_COLD_SPLIT): .text.unlikely grows down from the top
    bool failed;
    bool wx;                     // default: one private anonymous map (w == x), RX but the blocks being written
    char *open_lo, *open_hi;     // the blocks now RW
    uint64_t wx_opens;
} astro_ld_arena;

// 2 MB pages for the arena (memfd is shmem, no THP where shmem_enabled=never), W^X per 2 MB block; ASTRO_LD_THP=0 is the memfd 2 views.
static bool
astro_ld_thp_wx(void)
{
    const char *const e = getenv("ASTRO_LD_THP");
    return !(e && strcmp(e, "0") == 0);
}

#define ASTRO_LD_BLOCK ((uintptr_t)0x200000)

// RW (not X) the 2 MB blocks over [p, p+len) until wx_close; single-thread, only host code runs meanwhile.
static void
astro_ld_wx_open(const char *const p, const size_t len)
{
    if (!astro_ld_arena.wx || len == 0) return;
    char *lo = (char *)((uintptr_t)p & ~(ASTRO_LD_BLOCK - 1));
    char *hi = (char *)(((uintptr_t)p + len + ASTRO_LD_BLOCK - 1) & ~(ASTRO_LD_BLOCK - 1));
    if (astro_ld_arena.open_lo) {
        if (lo >= astro_ld_arena.open_lo && hi <= astro_ld_arena.open_hi) return;
        if (astro_ld_arena.open_lo < lo) lo = astro_ld_arena.open_lo;
        if (astro_ld_arena.open_hi > hi) hi = astro_ld_arena.open_hi;
    }
    if (mprotect(lo, (size_t)(hi - lo), PROT_READ | PROT_WRITE) != 0) { perror("astro_ld: mprotect(RW)"); abort(); }
    astro_ld_arena.open_lo = lo;
    astro_ld_arena.open_hi = hi;
    astro_ld_arena.wx_opens++;
}

static void
astro_ld_wx_close(void)
{
    if (!astro_ld_arena.open_lo) return;
    if (mprotect(astro_ld_arena.open_lo, (size_t)(astro_ld_arena.open_hi - astro_ld_arena.open_lo), PROT_READ | PROT_EXEC) != 0) {
        perror("astro_ld: mprotect(RX)"); abort();
    }
    astro_ld_arena.open_lo = astro_ld_arena.open_hi = NULL;
}

// The host's executable segments, so "near enough for rel32" is a checked
// property and not a hope.  /proc/self/maps is read rather than link.h's
// dl_iterate_phdr, which needs _GNU_SOURCE this late-included file cannot set.
struct astro_ld_text { uintptr_t lo, hi; };

static struct astro_ld_text
astro_ld_host_text(void)
{
    struct astro_ld_text t = { UINTPTR_MAX, 0 };
    char exe[ASTRO_CS_PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = 0;
        FILE *const f = fopen("/proc/self/maps", "r");
        if (f) {
            char line[1024];
            while (fgets(line, sizeof(line), f)) {
                unsigned long lo = 0, hi = 0;
                char perms[8] = {0}, path[512] = {0};
                if (sscanf(line, "%lx-%lx %7s %*s %*s %*s %511[^\n]", &lo, &hi, perms, path) < 3) continue;
                if (perms[2] != 'x') continue;
                const char *p = path;
                while (*p == ' ' || *p == '\t') p++;
                if (strcmp(p, exe) != 0) continue;
                if ((uintptr_t)lo < t.lo) t.lo = (uintptr_t)lo;
                if ((uintptr_t)hi > t.hi) t.hi = (uintptr_t)hi;
            }
            fclose(f);
        }
    }
    if (t.hi == 0) {              // no maps: fall back to one known address
        const uintptr_t a = (uintptr_t)&astro_ld_host_text;
        t.lo = a; t.hi = a + 1;
    }
    return t;
}

// Can every rel32 between [x, x+size) and the host text fit in 32 bits?
static bool
astro_ld_in_rel32(uintptr_t x, size_t size, struct astro_ld_text t)
{
    const int64_t d1 = (int64_t)(t.hi - x);            // furthest forward jump
    const int64_t d2 = (int64_t)((x + size) - t.lo);   // furthest backward jump
    return d1 < INT32_MAX && d1 > INT32_MIN && d2 < INT32_MAX && d2 > INT32_MIN;
}

// A forked child must not share the arena's pages: both processes keep loading SDs at
// the same `used` offsets, so the child's writes land in the parent's code (fork specs /
// rspec's in_sub_process SEGV'd the parent).  The child copies the arena into a memfd
// of its own and maps it over both views at the same addresses.
static void
astro_ld_arena_after_fork(void)
{
    if (!astro_ld_arena.w || astro_ld_arena.wx) return;   // a private mapping is copied on write already
    const int fd = astro_ld_memfd("astro_sd", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)astro_ld_arena.size) != 0) abort();
    for (size_t off = 0; off < astro_ld_arena.used; ) {
        const ssize_t n = pwrite(fd, astro_ld_arena.w + off, astro_ld_arena.used - off, (off_t)off);
        if (n <= 0) abort();
        off += (size_t)n;
    }
    for (size_t off = astro_ld_arena.cold_lo; off < astro_ld_arena.size; ) {
        const ssize_t n = pwrite(fd, astro_ld_arena.w + off, astro_ld_arena.size - off, (off_t)off);
        if (n <= 0) abort();
        off += (size_t)n;
    }
    if (mmap(astro_ld_arena.x, astro_ld_arena.size, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED ||
        mmap(astro_ld_arena.w, astro_ld_arena.size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED)
        abort();
    close(fd);
}

// One private anonymous RX map, 2 MB aligned, MADV_HUGEPAGE; fork copies on write.
static char *
astro_ld_arena_map_thp(const size_t reserve)
{
    char *x = MAP_FAILED;
    if (astro_ld_arena_near()) {
        const struct astro_ld_text t = astro_ld_host_text();
        const uintptr_t anchor = t.lo & ~(ASTRO_LD_BLOCK - 1);
        for (size_t off = reserve; off < ((size_t)1 << 31) && x == MAP_FAILED; off += reserve)
            for (int up = 0; up < 2 && x == MAP_FAILED; up++) {
                if (!up && anchor < off) continue;
                const uintptr_t hint = up ? (t.hi + off) & ~(ASTRO_LD_BLOCK - 1) : anchor - off;
                if (!astro_ld_in_rel32(hint, reserve, t)) continue;
                void *const p = mmap((void *)hint, reserve, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
                if (p == MAP_FAILED) continue;
                if ((uintptr_t)p != hint) { munmap(p, reserve); continue; }
                x = p;
            }
    }
    if (x == MAP_FAILED) {   // anywhere, trimmed to a 2 MB boundary
        char *const p = mmap(NULL, reserve + ASTRO_LD_BLOCK, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return NULL;
        x = (char *)(((uintptr_t)p + ASTRO_LD_BLOCK - 1) & ~(ASTRO_LD_BLOCK - 1));
        if (x > p) munmap(p, (size_t)(x - p));
        if (x + reserve < p + reserve + ASTRO_LD_BLOCK) munmap(x + reserve, (size_t)(p + reserve + ASTRO_LD_BLOCK - (x + reserve)));
    }
    if (madvise(x, reserve, MADV_HUGEPAGE) != 0 && getenv("ASTRO_LD_TRACE")) perror("astro_ld: madvise(MADV_HUGEPAGE)");   // no THP: still correct, 4 KB pages
    if (getenv("ASTRO_LD_TRACE")) fprintf(stderr, "astro_ld: THP arena %p\n", (void *)x);
    return x;
}

static bool
astro_ld_arena_init(void)
{
    if (astro_ld_arena.w) return true;
    if (astro_ld_arena.failed) return false;
    astro_ld_arena.failed = true;                 // cleared on success

    const size_t reserve = (size_t)256 << 20;
    if (astro_ld_thp_wx()) {
        char *const a = astro_ld_arena_map_thp(reserve);
        if (a) {
            astro_ld_arena.w = astro_ld_arena.x = a;
            astro_ld_arena.wx = true;
            astro_ld_arena.size = reserve;
            astro_ld_arena.used = 0;
            astro_ld_arena.cold_lo = astro_ld_arena.prev_cold_lo = reserve;
            astro_ld_arena.failed = false;
            return true;
        }
    }
    const int fd = astro_ld_memfd("astro_sd", MFD_CLOEXEC);
    if (fd < 0) return false;
    if (ftruncate(fd, (off_t)reserve) != 0) { close(fd); return false; }

    char *x = MAP_FAILED;
    if (astro_ld_arena_near()) {
        // Direct rel32 calls into the host: the arena has to land within ±2GB
        // of its text.  Probe outwards from it — the classic JIT trick —
        // starting below, where a PIE leaves room.  Every candidate is checked
        // against the measured text range, so a hit is a fact, not a hope.
        const struct astro_ld_text t = astro_ld_host_text();
        const uintptr_t anchor = t.lo & ~(uintptr_t)0xfffff;
        for (size_t off = reserve; off < ((size_t)1 << 31) && x == MAP_FAILED; off += reserve) {
            for (int up = 0; up < 2; up++) {
                if (!up && anchor < off) continue;
                const uintptr_t hint = up ? (t.hi + off) & ~(uintptr_t)0xfffff : anchor - off;
                if (!astro_ld_in_rel32(hint, reserve, t)) continue;
                void *p = mmap((void *)hint, reserve, PROT_READ | PROT_EXEC,
                               MAP_SHARED | MAP_FIXED_NOREPLACE, fd, 0);
                if (p == MAP_FAILED) continue;
                if ((uintptr_t)p != hint) { munmap(p, reserve); continue; }
                x = p;
                break;
            }
        }
        if (x != MAP_FAILED && getenv("ASTRO_LD_TRACE"))
            fprintf(stderr, "astro_ld: host text %p-%p, arena %p (+%lld MB)\n",
                    (void *)t.lo, (void *)t.hi, (void *)x,
                    (long long)(((int64_t)(uintptr_t)x - (int64_t)t.lo) >> 20));
    }
    if (x == MAP_FAILED) {
        // Nowhere near the host: any page is still correct, because a call that
        // does not reach is routed through a stub in the arena.
        void *const p = mmap(NULL, reserve, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED) x = p;
    }
    if (x == MAP_FAILED) { close(fd); return false; }

    void *w = mmap(NULL, reserve, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (w == MAP_FAILED) { munmap(x, reserve); return false; }

    astro_ld_arena.w = (char *)w;
    astro_ld_arena.x = x;
    astro_ld_arena.size = reserve;
    astro_ld_arena.used = 0;
    astro_ld_arena.cold_lo = astro_ld_arena.prev_cold_lo = reserve;
    astro_ld_arena.failed = false;
    static bool atfork_set;
    if (!atfork_set) { atfork_set = true; pthread_atfork(NULL, NULL, astro_ld_arena_after_fork); }
    return true;
}

// One GOT slot per host symbol for the whole arena, not one per instance: the
// slot holds the symbol's address, which is the same for every instance that
// refers to it.  Per-instance slots cost 457 KB on optcarrot (58,618 slots for
// 77 distinct symbols).  Open addressing, keyed by the target address.
#define ASTRO_LD_GOT_CAPA 2048
static struct { uintptr_t target; char *w; uintptr_t x; } astro_ld_got[ASTRO_LD_GOT_CAPA];
static uint32_t astro_ld_got_n;

static char *astro_ld_alloc(size_t size, size_t align, char **xp);

// Host symbols by name: a dlsym(RTLD_DEFAULT) per relocation was a tenth of startup (the same ~200 names, again
// per instance).  Only hits are kept: a later dlopen can add a name, never change a found one's address.
#define ASTRO_LD_HSYM_CAPA 2048
static struct { uint32_t h; const char *name; void *p; } astro_ld_hsym[ASTRO_LD_HSYM_CAPA];
static uint32_t astro_ld_hsym_n;

static void *
astro_ld_host_sym(const char *const name)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *s = (const unsigned char *)name; *s; s++) h = (h ^ *s) * 16777619u;
    uint32_t i = h & (ASTRO_LD_HSYM_CAPA - 1);
    for (; astro_ld_hsym[i].name; i = (i + 1) & (ASTRO_LD_HSYM_CAPA - 1))
        if (astro_ld_hsym[i].h == h && strcmp(astro_ld_hsym[i].name, name) == 0) return astro_ld_hsym[i].p;
    void *const p = dlsym(RTLD_DEFAULT, name);
    if (!p || astro_ld_hsym_n >= ASTRO_LD_HSYM_CAPA / 2) return p;   // keep it sparse
    char *const copy = strdup(name);   // name is in the object, closed after this weave
    if (!copy) return p;
    astro_ld_hsym[i].h = h; astro_ld_hsym[i].name = copy; astro_ld_hsym[i].p = p;
    astro_ld_hsym_n++;
    return p;
}

static bool
astro_ld_got_for(const uintptr_t target, char **const wp, uintptr_t *const xp)
{
    uint32_t h = (uint32_t)((target >> 3) * 2654435761u) & (ASTRO_LD_GOT_CAPA - 1);
    for (;;) {
        if (astro_ld_got[h].target == target) {
            static uint64_t sink;   // the slot holds target already: the arch's rewrite need not reopen a sealed block
            *wp = astro_ld_arena.wx ? (char *)&sink : astro_ld_got[h].w; *xp = astro_ld_got[h].x;
            return true;
        }
        if (astro_ld_got[h].w == NULL) break;
        h = (h + 1) & (ASTRO_LD_GOT_CAPA - 1);
    }
    if (astro_ld_got_n >= ASTRO_LD_GOT_CAPA / 2) return false;   // keep it sparse
    char *x = NULL;
    char *const w = astro_ld_alloc(ASTRO_ARCH_GOT_SLOT, ASTRO_ARCH_GOT_SLOT, &x);
    if (!w) return false;
    astro_ld_got[h].target = target;
    astro_ld_got[h].w = w;
    astro_ld_got[h].x = (uintptr_t)x;
    astro_ld_got_n++;
    *wp = w; *xp = (uintptr_t)x;
    return true;
}

#if ASTRO_ARCH_STUB_SIZE
// One trampoline per far target, shared by every instance: the targets are a
// handful of libc entry points, and a stub in the arena is reachable from any
// call site in it.
static struct { uintptr_t target, stub; } astro_ld_stub[512];
static uint32_t astro_ld_stub_n;

static uintptr_t
astro_ld_stub_for(const uintptr_t target)
{
    for (uint32_t i = 0; i < astro_ld_stub_n; i++)
        if (astro_ld_stub[i].target == target) return astro_ld_stub[i].stub;
    if (astro_ld_stub_n == sizeof(astro_ld_stub) / sizeof(astro_ld_stub[0])) return 0;
    char *x = NULL;
    char *const w = astro_ld_alloc(ASTRO_ARCH_STUB_SIZE, 16, &x);
    if (!w) return 0;
    astro_arch_make_stub(w, target);
    astro_ld_stub[astro_ld_stub_n].target = target;
    astro_ld_stub[astro_ld_stub_n].stub = (uintptr_t)x;
    astro_ld_stub_n++;
    return (uintptr_t)x;
}
#endif

// Bump-allocate `size` bytes aligned to `align`; *xp receives the executable
// address of the same bytes.  x86 keeps the two views' i-cache coherent, and an
// instance is only reachable once its dispatcher pointer is published.
static char *
astro_ld_alloc(size_t size, size_t align, char **xp)
{
    if (!astro_ld_arena_init()) return NULL;
    if (align < 16) align = 16;
    if (align > astro_ld_arena.size - astro_ld_arena.used) return NULL;
    const size_t off = (astro_ld_arena.used + align - 1) & ~(align - 1);
    if (off > astro_ld_arena.cold_lo || size > astro_ld_arena.cold_lo - off) return NULL;
    astro_ld_arena.prev_used = astro_ld_arena.used;   // for unalloc (padding too)
    astro_ld_arena.used = off + size;
    astro_ld_wx_open(astro_ld_arena.w + off, size);
    *xp = astro_ld_arena.x + off;
    return astro_ld_arena.w + off;
}

// EXPERIMENT: the same, from the top of the arena downwards (cold sections).
static size_t
astro_ld_alloc_cold(size_t size, size_t align)
{
    if (align < 16) align = 16;
    if (size > astro_ld_arena.cold_lo - astro_ld_arena.used) return 0;
    const size_t off = (astro_ld_arena.cold_lo - size) & ~(align - 1);
    if (off < astro_ld_arena.used) return 0;
    astro_ld_arena.prev_cold_lo = astro_ld_arena.cold_lo;
    astro_ld_arena.cold_lo = off;
    astro_ld_wx_open(astro_ld_arena.w + off, size);
    return off;
}

static bool
astro_ld_cold_split(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("ASTRO_LD_COLD_SPLIT"); on = (e && *e && strcmp(e, "0")) ? 1 : 0; }
    return on;
}

static bool
astro_ld_is_cold(const char *const name)
{
    return strncmp(name, ".text.unlikely", 14) == 0;
}

// Give back the most recent chunk (bump allocator) when patching fails —
// including the padding that was skipped to align it.
static void
astro_ld_unalloc(const char *w, size_t size)
{
    if (w + size == astro_ld_arena.w + astro_ld_arena.used)
        astro_ld_arena.used = astro_ld_arena.prev_used;
}

// ---- object cache: op/<SD>.o read once per SD name --------------------------

struct astro_ld_obj {
    char name[64];
    const uint8_t *data;       // the object: malloc'ed (own) or inside a mapped op.pack
    uint8_t *own;              // free() it, or NULL for a pack
    size_t size;
    const Elf64_Ehdr *eh;
    const Elf64_Shdr *sh;
    const char *shstr;
    const Elf64_Sym *sym;
    size_t nsym;
    const char *str;
    size_t strsz;
};

static char astro_ld_preload_dir[ASTRO_CS_DIR_MAX];   // set by astro_cs_set_preload

// EXPERIMENT (acct48, direct entry calls): rewrite the rel32 of the `call` that returns to `ret` (an instance's call
// of a host stub) so it reaches `target` directly — a woven SD in the arena — like a lazy PLT binding.  The site
// must be in the arena, the opcode a call (E8), and its current target the host function `expect` or the arena
// stub for it.  astro_ld_call_reset puts the host (or its stub) back.  Single-thread: the write is 4 unaligned bytes.
static bool
astro_ld_call_site(const void *ret, char **wp, int32_t *cur)
{
    const char *const x = (const char *)ret;
    if (!astro_ld_arena.w || x < astro_ld_arena.x + 5 || x > astro_ld_arena.x + astro_ld_arena.used) return false;
    char *const w = astro_ld_arena.w + (x - astro_ld_arena.x) - 5;
    if ((unsigned char)w[0] != 0xE8) return false;
    memcpy(cur, w + 1, 4);
    *wp = w + 1;
    return true;
}
static uintptr_t
astro_ld_host_reach(const uintptr_t host, const uintptr_t ret)
{
    const int64_t v = (int64_t)(host - ret);
    if (v >= INT32_MIN && v <= INT32_MAX) return host;
#if ASTRO_ARCH_STUB_SIZE
    return astro_ld_stub_for(host);
#else
    return 0;
#endif
}
static bool
astro_ld_patch_call0(const void *ret, uintptr_t target, uintptr_t expect)
{
    char *w; int32_t cur;
    if (!astro_ld_call_site(ret, &w, &cur)) return false;
    if ((uintptr_t)ret + (int64_t)cur != astro_ld_host_reach(expect, (uintptr_t)ret)) return false;   // not our call any more
    if ((char *)target < astro_ld_arena.x || (char *)target >= astro_ld_arena.x + astro_ld_arena.used) {
        target = astro_ld_host_reach(target, (uintptr_t)ret);   // a host function (an unbaked body's interpreter dispatcher)
        if (!target) return false;
    }
    const int32_t rel = (int32_t)(target - (uintptr_t)ret);
    astro_ld_wx_open(w, 4);
    memcpy(w, &rel, 4);
    return true;
}
static bool
astro_ld_call_reset0(const void *ret, uintptr_t host)
{
    char *w; int32_t cur;
    if (!astro_ld_call_site(ret, &w, &cur)) return false;
    const uintptr_t t = astro_ld_host_reach(host, (uintptr_t)ret);
    if (!t) return false;
    const int32_t rel = (int32_t)(t - (uintptr_t)ret);
    astro_ld_wx_open(w, 4);
    memcpy(w, &rel, 4);
    return true;
}
bool
astro_ld_patch_call(const void *ret, uintptr_t target, uintptr_t expect)
{
    const bool ok = astro_ld_patch_call0(ret, target, expect);
    astro_ld_wx_close();   // also after a stub allocated on the way
    return ok;
}
bool
astro_ld_call_reset(const void *ret, uintptr_t host)
{
    const bool ok = astro_ld_call_reset0(ret, host);
    astro_ld_wx_close();
    return ok;
}

// o->data / o->size are set: check the ELF and index its sections and symbols.
static bool
astro_ld_parse(struct astro_ld_obj *o)
{
    o->eh = (const Elf64_Ehdr *)o->data;
    const Elf64_Ehdr *const eh = o->eh;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS64
        || eh->e_ident[EI_DATA] != ELFDATA2LSB || eh->e_type != ET_REL || eh->e_machine != ASTRO_ARCH_ELF_MACHINE
        || eh->e_shentsize != sizeof(Elf64_Shdr))
        return false;
    // Bounds without overflow: e_shoff is 64-bit and could wrap the addition.
    if (eh->e_shoff > o->size
        || (o->size - eh->e_shoff) / sizeof(Elf64_Shdr) < eh->e_shnum)
        return false;
    o->sh = (const Elf64_Shdr *)(o->data + eh->e_shoff);
    if (eh->e_shstrndx >= eh->e_shnum) return false;
    // Every section this loader reads from must lie inside the file.
    for (unsigned i = 0; i < eh->e_shnum; i++) {
        const Elf64_Shdr *const sh = &o->sh[i];
        if (sh->sh_type == SHT_NOBITS) continue;
        if (sh->sh_offset > o->size || sh->sh_size > o->size - sh->sh_offset) return false;
    }
    o->shstr = (const char *)(o->data + o->sh[eh->e_shstrndx].sh_offset);
    for (unsigned i = 0; i < eh->e_shnum; i++) {
        if (o->sh[i].sh_type != SHT_SYMTAB) continue;
        if (o->sh[i].sh_entsize != sizeof(Elf64_Sym)) return false;
        if (o->sh[i].sh_link >= eh->e_shnum) return false;
        const Elf64_Shdr *const st = &o->sh[o->sh[i].sh_link];
        if (st->sh_type != SHT_STRTAB || st->sh_size == 0) return false;
        o->sym = (const Elf64_Sym *)(o->data + o->sh[i].sh_offset);
        o->nsym = o->sh[i].sh_size / sizeof(Elf64_Sym);
        o->str = (const char *)(o->data + st->sh_offset);
        o->strsz = st->sh_size;
        if (o->str[o->strsz - 1] != '\0') return false;   // names are NUL-terminated in range
    }
    return o->sym != NULL;
}

static bool
astro_ld_read(struct astro_ld_obj *o, const char *path)
{
    // a weave per body reached at startup: plain read(2), no stdio buffer
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= (off_t)sizeof(Elf64_Ehdr)) { close(fd); return false; }
    const size_t len = (size_t)st.st_size;
    o->own = malloc(len);
    size_t got = 0;
    while (o->own && got < len) {
        const ssize_t r = read(fd, o->own + got, len - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (!o->own || got != len) { free(o->own); o->own = NULL; return false; }
    o->data = o->own;
    o->size = len;
    return astro_ld_parse(o);
}

// op.pack of one store directory (written after a build, astro_cs_write_op_pack), mapped on the first weave.
struct astro_ld_pack {
    char dir[ASTRO_CS_DIR_MAX];
    const uint8_t *map;
    size_t size;
    bool tried;
};
static struct astro_ld_pack astro_ld_packs[2];   // [0] store_dir, [1] preload dir

static void
astro_ld_pack_drop(struct astro_ld_pack *const pk)
{
    if (pk->map) munmap((void *)pk->map, pk->size);
    memset(pk, 0, sizeof(*pk));
}

// The pack is used only when it is as long as it says, not older than op/, and written for the all.so that is there now (the last bake's); then a name it lacks is a body that was not baked and op/ is not looked at.
// A bad pack (any of these fails) is not used: every object comes from op/<SD>.o.
static void
astro_ld_pack_open(struct astro_ld_pack *const pk, const char *const dir)
{
    pk->tried = true;
    snprintf(pk->dir, sizeof(pk->dir), "%s", dir);
    char path[ASTRO_CS_PATH_MAX];
    struct stat od, st;
    astro_cs_path(path, sizeof(path), dir, "op");
    if (stat(path, &od) != 0) return;
    astro_cs_path(path, sizeof(path), dir, "op.pack");
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    void *m = MAP_FAILED;
    if (fstat(fd, &st) == 0 && (size_t)st.st_size >= sizeof(struct astro_op_pack_head)
        && (st.st_mtim.tv_sec > od.st_mtim.tv_sec
            || (st.st_mtim.tv_sec == od.st_mtim.tv_sec && st.st_mtim.tv_nsec >= od.st_mtim.tv_nsec)))
        m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return;
    const struct astro_op_pack_head *const h = m;
    const size_t size = (size_t)st.st_size;
    struct stat so;
    astro_cs_path(path, sizeof(path), dir, "all.so");
    if (memcmp(h->magic, ASTRO_OP_PACK_MAGIC, sizeof(ASTRO_OP_PACK_MAGIC)) != 0 || h->total != size
        || (size - sizeof(*h)) / sizeof(struct astro_op_pack_ent) < h->count
        || stat(path, &so) != 0 || h->so_size != (uint64_t)so.st_size
        || h->so_sec != (uint64_t)so.st_mtim.tv_sec || h->so_nsec != (uint64_t)so.st_mtim.tv_nsec) {
        munmap(m, size);
        return;
    }
    pk->map = m;
    pk->size = size;
}

// Binary search by name; the entry's offsets are checked against the file size.
static bool
astro_ld_pack_find(struct astro_ld_pack *const pk, const char *const dir, const char *const name, const uint8_t **const data, size_t *const size)
{
    if (pk->tried && strcmp(pk->dir, dir) != 0) astro_ld_pack_drop(pk);
    if (!pk->tried) astro_ld_pack_open(pk, dir);
    if (!pk->map) return false;
    const struct astro_op_pack_head *const h = (const void *)pk->map;
    const struct astro_op_pack_ent *const ent = (const void *)(pk->map + sizeof(*h));
    const char *const names = (const char *)(ent + h->count);
    uint32_t lo = 0, hi = h->count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const struct astro_op_pack_ent *const e = &ent[mid];
        if ((size_t)(names - (const char *)pk->map) + e->name_off >= pk->size) return false;
        const int c = strcmp(name, names + e->name_off);
        if (c == 0) {
            if (e->obj_off > pk->size || e->obj_size > pk->size - e->obj_off || e->obj_size <= sizeof(Elf64_Ehdr)) return false;
            *data = pk->map + e->obj_off;
            *size = (size_t)e->obj_size;
            return true;
        }
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return false;
}

// 1 ok, 0 the entry fails the ELF check, -1 no entry (or no usable pack: pk->map is NULL)
static int
astro_ld_from_pack(struct astro_ld_obj *const o, struct astro_ld_pack *const pk, const char *const dir)
{
    if (!astro_ld_pack_find(pk, dir, o->name, &o->data, &o->size)) return -1;
    return astro_ld_parse(o) ? 1 : 0;
}

// Read the object for one weave and drop it again.  It was cached once, but
// the reuse is 1.1 instances per object (optcarrot): nodes rarely share a
// shape, so the cache only kept a few MB resident for nothing.  The second
// read of a repeated shape comes from the page cache.
// A store baked for a script with no SD of its own has no op/: one stat per all.so, not an ENOENT per weave.
static bool
astro_ld_store_has_op(void)
{
    if (astro_cs.op_for != astro_cs.all_handle || astro_cs.op_for == NULL) {
        char p[ASTRO_CS_PATH_MAX];
        struct stat st;
        astro_cs_path(p, sizeof(p), astro_cs.store_dir, "op");
        astro_cs.store_op = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
        astro_cs.op_for = astro_cs.all_handle;
        astro_ld_pack_drop(&astro_ld_packs[0]);   // a reload may have rebuilt the store
    }
    return astro_cs.store_op;
}

static bool
astro_ld_obj_open(struct astro_ld_obj *const o, const char *const name)
{
    if (strlen(name) >= sizeof(o->name)) return false;
    memset(o, 0, sizeof(*o));
    strcpy(o->name, name);
    char path[ASTRO_CS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/op/%s.o", astro_cs.store_dir, name);
    // without a program all.so the descriptor came from the preload store: its op/ is the only place
    bool ok = false;
    if ((astro_cs.all_handle || !astro_ld_preload_dir[0]) && astro_ld_store_has_op())
    {
        const int r = astro_ld_from_pack(o, &astro_ld_packs[0], astro_cs.store_dir);
        ok = r > 0 || ((r == 0 || !astro_ld_packs[0].map) && astro_ld_read(o, path));   // op/ only without a usable pack or for a bad entry
    }
    if (!ok && astro_ld_preload_dir[0]) {
        free(o->own); o->own = NULL; o->data = NULL; o->sym = NULL;
        snprintf(path, sizeof(path), "%s/op/%s.o", astro_ld_preload_dir, name);
        const int r = astro_ld_from_pack(o, &astro_ld_packs[1], astro_ld_preload_dir);
        ok = r > 0 || ((r == 0 || !astro_ld_packs[1].map) && astro_ld_read(o, path));
    }
    if (!ok) { free(o->own); o->own = NULL; o->data = NULL; }
    return ok;
}

static void
astro_ld_obj_close(struct astro_ld_obj *const o)
{
    free(o->own);
    o->own = NULL;
    o->data = NULL;
}

// ---- instantiate ------------------------------------------------------------

static struct { uint32_t n, failed; size_t bytes; } astro_ld_stats;

// Per-reason weave statistics (ASTRO_LD_STATS=1 prints a table at exit).
// astro_cs_instantiate wraps the real work: every call is one attempt and ends
// as exactly one of {success, one reason}, so the sum is checked structurally.
enum astro_ld_why {
    ASTRO_LD_OK = 0,
    ASTRO_LD_W_NOT_SPEC,       // early: null / not is_specialized / no dispatcher_name
    ASTRO_LD_W_ALREADY,        // early: already woven (dispatcher inside the arena)
    ASTRO_LD_W_NAME,           // early: name is not SD_ / PGSD_
    ASTRO_LD_W_OBJ_OPEN,       // 1 op/<SD>.o missing or not ELF
    ASTRO_LD_W_VALUES,         // 2 hole values unavailable (no descriptor / malloc)
    ASTRO_LD_W_WRITABLE,       // 3 writable section
    ASTRO_LD_W_ALIGN,          // 3 bad align
    ASTRO_LD_W_SIZE,           // 3 size overflow
    ASTRO_LD_W_RELA_FORM,      // 3 malformed relocation table
    ASTRO_LD_W_MALLOC,         // 4 place / cold malloc
    ASTRO_LD_W_ARENA,          // 4 arena alloc (hot)
    ASTRO_LD_W_ARENA_COLD,     // 4 arena alloc (cold)
    ASTRO_LD_W_RELOC_TYPE,     // 5 unsupported reloc type / out of section / bad symbol
    ASTRO_LD_W_HOLE_GOT,       // 6 hole with GOT-shaped reloc
    ASTRO_LD_W_HOLE_ADDEND,    // 6 hole addend beyond pool
    ASTRO_LD_W_HOLE_RANGE,     // 6 hole value does not fit the immediate
    ASTRO_LD_W_HOLE_SYM,       // 6 symbolic hole: bad number / value over 32 bits / reloc the backend cannot write
    ASTRO_LD_W_SYM_DLSYM,      // 7 dlsym failed
    ASTRO_LD_W_SYM_SECTION,    // 7 undefined / out-of-range section symbol
    ASTRO_LD_W_SYM_STUB,       // 7 far-call stub could not be made
    ASTRO_LD_W_SYM_GOT,        // 7 GOT full
    ASTRO_LD_W_SYM_APPLY,      // 7 reloc apply failed (pc-rel out of reach etc.)
    ASTRO_LD_W_NO_ENTRY,       // 8 entry symbol not found
    ASTRO_LD_W__N
};
static const char *const astro_ld_why_name[ASTRO_LD_W__N] = {
    "success", "not_specialized", "already_woven", "name_not_SD",
    "1_obj_open", "2_values", "3_writable", "3_align", "3_size", "3_rela_form",
    "4_malloc", "4_arena", "4_arena_cold", "5_reloc_type", "6_hole_got",
    "6_hole_addend", "6_hole_range", "6_hole_sym", "7_dlsym", "7_sym_section", "7_sym_stub",
    "7_got_full", "7_apply_fail", "8_no_entry",
};
#define ASTRO_LD_EX 3
static struct {
    uint64_t attempts, success;
    uint64_t cnt[ASTRO_LD_W__N];
    struct { char sd[48]; unsigned rtype; long long val; char sym[40]; } ex[ASTRO_LD_W__N][ASTRO_LD_EX];
} astro_ld_st;
// Set by the failure site, consumed by the wrapper.
static struct { enum astro_ld_why why; unsigned rtype; long long val; const char *sym; } astro_ld_cur;
#define ASTRO_LD_FAIL(w) (astro_ld_cur.why = (w))
#define ASTRO_LD_FAILR(w, t, v, s) (astro_ld_cur.why = (w), astro_ld_cur.rtype = (t), astro_ld_cur.val = (long long)(v), astro_ld_cur.sym = (s))

// Values for the holes.  Normally the pool path already built them on this node;
// if it did not (a policy that weaves at bind time need not keep a pool at all),
// run the same generated filler into a scratch buffer — same traversal, same
// order, same numbers.
struct astro_ld_values { const astro_hole_t *v; uint32_t n; astro_hole_t *owned; };

static bool
astro_ld_is_desc(const struct astro_ld_obj *const o, const Elf64_Shdr *const s)
{
    const Elf64_Shdr *const ss = &o->sh[o->eh->e_shstrndx];
    static const char nm[] = ".astro_desc";
    return s->sh_name < ss->sh_size && ss->sh_size - s->sh_name >= sizeof(nm)
        && memcmp(o->shstr + s->sh_name, nm, sizeof(nm)) == 0;
}

// <name>_desc in the object itself (its .astro_desc section); NULL: an object built without it.
static const uint8_t *
astro_ld_obj_desc(const struct astro_ld_obj *const o, const char *const name)
{
    const size_t len = strlen(name);
    for (size_t k = 0; k < o->nsym; k++) {
        const Elf64_Sym *const sym = &o->sym[k];
        if (sym->st_shndx == SHN_UNDEF || sym->st_shndx >= o->eh->e_shnum || sym->st_name >= o->strsz) continue;
        const char *const s = o->str + sym->st_name;
        if (strncmp(s, name, len) != 0 || strcmp(s + len, "_desc") != 0) continue;
        const Elf64_Shdr *const sh = &o->sh[sym->st_shndx];
        if (sh->sh_type != SHT_PROGBITS || !astro_ld_is_desc(o, sh) || sym->st_size < 6
            || sym->st_value > sh->sh_size || sym->st_size > sh->sh_size - sym->st_value) return NULL;
        return o->data + sh->sh_offset + sym->st_value;
    }
    return NULL;
}

static bool
astro_ld_values_get(NODE *n, const struct astro_ld_obj *const o, struct astro_ld_values *out)
{
    // ASTRO_LD_SCRATCH=1 takes the scratch path even when a pool exists, so the
    // pool-independent route is exercised by the test suite (both must agree).
    static int scratch = -1;
    if (scratch < 0) { const char *e = getenv("ASTRO_LD_SCRATCH"); scratch = (e && *e && strcmp(e, "0")) ? 1 : 0; }
    if (n->head.pool && !scratch) { out->v = n->head.pool; out->n = n->head.nholes; out->owned = NULL; return true; }
    const uint8_t *desc = astro_ld_obj_desc(o, o->name);
    if (!desc) desc = astro_cs_dlsym_desc(o->name);   // an object of an older store
    if (!desc) return false;
    const uint32_t cnt = astro_hole_walk(n, desc, NULL);
    astro_hole_t *buf = malloc(sizeof(*buf) * (cnt ? cnt : 1));
    if (!buf) return false;
    astro_hole_walk(n, desc, buf);
    out->v = buf; out->n = cnt; out->owned = buf;
    return true;
}

static bool
astro_ld_instantiate(NODE *n)
{
    if (!n || !n->head.flags.is_specialized || !n->head.dispatcher_name) { ASTRO_LD_FAIL(ASTRO_LD_W_NOT_SPEC); return false; }
    // Instances are immortal (an activation may still be running in one), so a
    // node is woven at most once: a second call would leak a chunk.
    if (astro_ld_arena.x && (char *)n->head.dispatcher >= astro_ld_arena.x
        && (char *)n->head.dispatcher < astro_ld_arena.x + astro_ld_arena.size) { ASTRO_LD_FAIL(ASTRO_LD_W_ALREADY); return false; }
    const char *const name = n->head.dispatcher_name;
    if (strncmp(name, "SD_", 3) != 0 && strncmp(name, "PGSD_", 5) != 0) { ASTRO_LD_FAIL(ASTRO_LD_W_NAME); return false; }
    struct astro_ld_obj obj;
    struct astro_ld_obj *const o = &obj;
    if (!astro_ld_obj_open(o, name)) { ASTRO_LD_FAIL(ASTRO_LD_W_OBJ_OPEN); astro_ld_stats.failed++; return false; }
    struct astro_ld_values hv;
    if (!astro_ld_values_get(n, o, &hv)) {
        astro_ld_obj_close(o); ASTRO_LD_FAIL(ASTRO_LD_W_VALUES); astro_ld_stats.failed++; return false;
    }
#define ASTRO_LD_RETURN(v) do { free(hv.owned); astro_ld_obj_close(o); return (v); } while (0)

    const unsigned shnum = o->eh->e_shnum;
    // Layout: every SHF_ALLOC section (text / rodata; nothing writable).
    int64_t *place = calloc(shnum, sizeof(*place));
    if (!place) { ASTRO_LD_FAIL(ASTRO_LD_W_MALLOC); ASTRO_LD_RETURN(false); }
    size_t total = 0, maxalign = 16, ctotal = 0, cmaxalign = 16;
    const bool split = astro_ld_cold_split();
    bool *const cold = calloc(shnum, sizeof(*cold));
    if (!cold) { free(place); ASTRO_LD_FAIL(ASTRO_LD_W_MALLOC); ASTRO_LD_RETURN(false); }
    for (unsigned i = 0; i < shnum; i++) {
        const Elf64_Shdr *const s = &o->sh[i];
        place[i] = -1;
        if (!(s->sh_flags & SHF_ALLOC)) continue;
        if (s->sh_type != SHT_PROGBITS && s->sh_type != SHT_NOBITS) continue;
        if (astro_ld_is_desc(o, s)) continue;
        if ((s->sh_flags & SHF_WRITE) && s->sh_size > 0) { free(place); free(cold); ASTRO_LD_FAIL(ASTRO_LD_W_WRITABLE); astro_ld_stats.failed++; ASTRO_LD_RETURN(false); }
        if (s->sh_size == 0) continue;
        const size_t align = s->sh_addralign > 1 ? s->sh_addralign : 1;
        // The arena is page-aligned, so aligning the offset aligns the address
        // only while the requirement is <= a page; and a power of two is what
        // the masking below assumes.  Anything else: leave the node on pool.
        if ((align & (align - 1)) != 0 || align > 4096) { free(place); free(cold); ASTRO_LD_FAIL(ASTRO_LD_W_ALIGN); astro_ld_stats.failed++; ASTRO_LD_RETURN(false); }
        if (split && s->sh_name < o->sh[o->eh->e_shstrndx].sh_size && astro_ld_is_cold(o->shstr + s->sh_name)) {
            if (align > cmaxalign) cmaxalign = align;
            ctotal = (ctotal + align - 1) & ~(align - 1);
            cold[i] = true; place[i] = (int64_t)ctotal;   // relative to the cold chunk until it is placed
            ctotal += s->sh_size;
            continue;
        }
        if (align > maxalign) maxalign = align;   // the chunk carries the strictest one
        if (s->sh_size > SIZE_MAX - total - align) { free(place); free(cold); ASTRO_LD_FAIL(ASTRO_LD_W_SIZE); astro_ld_stats.failed++; ASTRO_LD_RETURN(false); }
        total = (total + align - 1) & ~(align - 1);
        place[i] = (int64_t)total;
        total += s->sh_size;
    }
    // The relocation tables have to be well-formed before anything is copied.
    for (unsigned i = 0; i < shnum; i++) {
        const Elf64_Shdr *const s = &o->sh[i];
        if (s->sh_type != SHT_RELA || s->sh_info >= shnum || place[s->sh_info] < 0) continue;
        if (s->sh_entsize != sizeof(Elf64_Rela) || s->sh_size % sizeof(Elf64_Rela)) {
            free(place); free(cold); ASTRO_LD_FAIL(ASTRO_LD_W_RELA_FORM); astro_ld_stats.failed++; ASTRO_LD_RETURN(false);
        }
    }
    total = (total + 7) & ~(size_t)7;

    char *xbase = NULL;
    char *const base = astro_ld_alloc(total, maxalign, &xbase);   // base: write view, xbase: exec view
    if (!base) { free(place); free(cold); ASTRO_LD_FAIL(ASTRO_LD_W_ARENA); astro_ld_stats.failed++; ASTRO_LD_RETURN(false); }
    if (ctotal) {
        // Cold chunk above the hot one in the same arena: one offset serves both views.
        const size_t coff = astro_ld_alloc_cold(ctotal, cmaxalign);
        if (!coff) { astro_ld_unalloc(base, total); free(place); free(cold); ASTRO_LD_FAIL(ASTRO_LD_W_ARENA_COLD); astro_ld_stats.failed++; ASTRO_LD_RETURN(false); }
        const int64_t delta = (int64_t)coff - (int64_t)(base - astro_ld_arena.w);
        for (unsigned i = 0; i < shnum; i++) if (cold[i]) place[i] += delta;
    }
    for (unsigned i = 0; i < shnum; i++) {
        if (place[i] < 0) continue;
        const Elf64_Shdr *const s = &o->sh[i];
        if (s->sh_type == SHT_NOBITS) memset(base + place[i], 0, s->sh_size);
        else memcpy(base + place[i], o->data + s->sh_offset, s->sh_size);
    }

    // Relocate.
    bool ok = true;
    for (unsigned i = 0; i < shnum && ok; i++) {
        const Elf64_Shdr *const s = &o->sh[i];
        if (s->sh_type != SHT_RELA || s->sh_info >= shnum || place[s->sh_info] < 0) continue;
        const Elf64_Rela *const rel = (const Elf64_Rela *)(o->data + s->sh_offset);
        const size_t nrel = s->sh_size / sizeof(Elf64_Rela);
        const Elf64_Shdr *const tgt = &o->sh[s->sh_info];
        for (size_t k = 0; k < nrel && ok; k++) {
            const Elf64_Rela *const r = &rel[k];
            const unsigned t = ELF64_R_TYPE(r->r_info);
            const size_t si = ELF64_R_SYM(r->r_info);
            // The write must stay inside the copied section.  Width (and
            // whether the type is supported at all) is the backend's answer.
            const size_t rw = astro_arch_reloc_width(t);
            if (rw == 0 || si >= o->nsym || r->r_offset > tgt->sh_size
                || tgt->sh_size - r->r_offset < rw) { ASTRO_LD_FAILR(ASTRO_LD_W_RELOC_TYPE, t, r->r_offset, ""); ok = false; break; }
            const Elf64_Sym *const sym = &o->sym[si];
            if (sym->st_name >= o->strsz) { ASTRO_LD_FAILR(ASTRO_LD_W_RELOC_TYPE, t, si, "(bad st_name)"); ok = false; break; }
            const char *const sname = o->str + sym->st_name;
            char *const where = base + place[s->sh_info] + r->r_offset;         // store here
            const uintptr_t wherex = (uintptr_t)(xbase + place[s->sh_info] + r->r_offset);  // runs here
            const int64_t A = r->r_addend;

            if (sym->st_shndx == SHN_UNDEF && strcmp(sname, "_astro_hole_base") == 0) {
                // Hole: the addend is the index into n's pool.  A mismatch (a
                // stale op/ object against a pool built by another SD version)
                // must fail, never read past the table.
                // No GOT slot is reserved for holes (the value is the datum,
                // not an address to indirect through), so a GOT-shaped hole
                // relocation must fail rather than reach the backend with a
                // null slot.
                if (astro_arch_reloc_needs_got(t)) { ASTRO_LD_FAILR(ASTRO_LD_W_HOLE_GOT, t, A, "_astro_hole_base"); ok = false; break; }
                if (A < 0 || (uint32_t)A >= hv.n) { ASTRO_LD_FAILR(ASTRO_LD_W_HOLE_ADDEND, t, A, "_astro_hole_base"); ok = false; break; }
                // The hole's value IS the symbol value here: the addend picked
                // the slot, so the backend writes it with addend 0.
                ok = astro_arch_reloc_apply(t, where, wherex,
                                            (uintptr_t)hv.v[A], 0, NULL, 0);
                if (!ok) { ASTRO_LD_FAILR(ASTRO_LD_W_HOLE_RANGE, t, (uintptr_t)hv.v[A], "_astro_hole_base"); break; }
                continue;
            }
            if (sym->st_shndx == SHN_UNDEF && strncmp(sname, "_astro_hole_eq_", 15) == 0) {
                // Symbolic hole (ASTRO_ARCH_HOLE_SYM32): the symbol's number is the
                // index into n's pool, the addend is the compiler's own arithmetic.
                char *end = NULL;
                const unsigned long hk = strtoul(sname + 15, &end, 10);
                ok = end != sname + 15 && *end == '\0' && hk < hv.n && hv.v[hk] <= 0xffffffffu;
#ifdef ASTRO_ARCH_RELOC_LOW32
                ok = ok && astro_arch_reloc_apply_low32(t, where, wherex, (uint32_t)hv.v[hk], A);
#else
                ok = false;
#endif
                if (!ok) { ASTRO_LD_FAILR(ASTRO_LD_W_HOLE_SYM, t, A, sname); break; }
                continue;
            }
            uintptr_t S;
            if (sym->st_shndx == SHN_UNDEF && strncmp(sname, "_astro_hole_fn_", 15) == 0) {
                // Function hole (ASTRO_ARCH_HOLE_FN): the symbol's value is the hole's, then as any symbol.
                char *end = NULL;
                const unsigned long hk = strtoul(sname + 15, &end, 10);
                if (end == sname + 15 || *end != '\0' || hk >= hv.n || hv.v[hk] == 0) { ASTRO_LD_FAILR(ASTRO_LD_W_HOLE_SYM, t, A, sname); ok = false; break; }
                S = (uintptr_t)hv.v[hk];
            } else if (sym->st_shndx == SHN_UNDEF) {
                void *const p = astro_ld_host_sym(sname);
                if (!p) { ASTRO_LD_FAILR(ASTRO_LD_W_SYM_DLSYM, t, 0, sname); ok = false; break; }
                S = (uintptr_t)p;
            } else if (sym->st_shndx == SHN_ABS) {
                S = (uintptr_t)sym->st_value;
            } else if (sym->st_shndx < shnum && place[sym->st_shndx] >= 0
                       && sym->st_value <= o->sh[sym->st_shndx].sh_size) {
                S = (uintptr_t)(xbase + place[sym->st_shndx] + sym->st_value);
            } else {
                ASTRO_LD_FAILR(ASTRO_LD_W_SYM_SECTION, t, sym->st_shndx, sname); ok = false; break;
            }
#if ASTRO_ARCH_STUB_SIZE
            // Out of rel32 reach (a libc entry point, say): route the call
            // through a trampoline in the arena instead of failing.
            if (astro_arch_reloc_is_pcrel32(t) && !astro_arch_reloc_pcrel32_fits(S, A, wherex)) {
                S = astro_ld_stub_for(S);
                if (!S) { ASTRO_LD_FAILR(ASTRO_LD_W_SYM_STUB, t, 0, sname); ok = false; break; }
            }
#endif
            char *slot = NULL; uintptr_t slotx = 0;
            if (astro_arch_reloc_needs_got(t) && !astro_ld_got_for(S, &slot, &slotx)) {
                ASTRO_LD_FAILR(ASTRO_LD_W_SYM_GOT, t, S, sname); ok = false; break;
            }
            ok = astro_arch_reloc_apply(t, where, wherex, S, A, slot, slotx);
            if (!ok) ASTRO_LD_FAILR(ASTRO_LD_W_SYM_APPLY, t, S, sname);
        }
    }

    // Entry point.
    void *entry = NULL;
    for (size_t k = 0; ok && k < o->nsym; k++) {
        const Elf64_Sym *const sym = &o->sym[k];
        if (ELF64_ST_TYPE(sym->st_info) == STT_FUNC && sym->st_shndx < shnum && place[sym->st_shndx] >= 0
            && sym->st_value < o->sh[sym->st_shndx].sh_size
            && sym->st_name < o->strsz && strcmp(o->str + sym->st_name, name) == 0) {
            entry = xbase + place[sym->st_shndx] + sym->st_value;
            break;
        }
    }
    free(place); free(cold);
    if (!ok || !entry) {
        if (ok) ASTRO_LD_FAIL(ASTRO_LD_W_NO_ENTRY);   // else the reloc site already said why
        astro_ld_unalloc(base, total);
        if (ctotal) astro_ld_arena.cold_lo = astro_ld_arena.prev_cold_lo;
        astro_ld_stats.failed++; ASTRO_LD_RETURN(false);
    }
    astro_arch_sync_icache(xbase, total);
    if (ctotal) astro_arch_sync_icache(astro_ld_arena.x + astro_ld_arena.cold_lo, ctotal);
    n->head.dispatcher = (node_dispatcher_func_t)entry;
    if (getenv("ASTRO_LD_TRACE"))
        fprintf(stderr, "astro_ld: %s at %p (%zu B, align %zu, shared got %u) pool %p cold %zu\n",
                name, (void *)entry, total, maxalign, astro_ld_got_n, (const void *)n->head.pool, ctotal);
    if (getenv("ASTRO_LD_PERFMAP")) {   // perf's JIT map: name the woven copy (and its cold part) for perf report / annotate
        char path[64];
        snprintf(path, sizeof(path), "/tmp/perf-%d.map", (int)getpid());
        FILE *const pm = fopen(path, "a");
        if (pm) {
            fprintf(pm, "%lx %zx %s\n", (unsigned long)(uintptr_t)xbase, total, name);
            if (ctotal) fprintf(pm, "%lx %zx %s.cold\n", (unsigned long)(uintptr_t)(astro_ld_arena.x + astro_ld_arena.cold_lo), ctotal, name);
            fclose(pm);
        }
    }
    astro_ld_stats.n++;
    astro_ld_stats.bytes += total + ctotal;
    ASTRO_LD_RETURN(true);
#undef ASTRO_LD_RETURN
}

static void
astro_ld_stats_report(void)
{
    uint64_t sum = astro_ld_st.success;
    for (int i = 1; i < ASTRO_LD_W__N; i++) sum += astro_ld_st.cnt[i];
    // ASTRO_LD_STATS=/abs/path appends the report there (one buffered write per process), else stderr.
    const char *const dst = getenv("ASTRO_LD_STATS");
    FILE *out = dst && dst[0] == '/' ? fopen(dst, "a") : NULL;
    if (!out) out = stderr;
    fprintf(out, "astro_ld: pid=%d\n", (int)getpid());
    fprintf(out, "astro_ld: astro_cs_load calls=%llu bound=%llu not_baked(stay interpreter, not a weave failure)=%llu\n",
            (unsigned long long)astro_cs_ld_calls, (unsigned long long)(astro_cs_ld_calls - astro_cs_ld_unbaked),
            (unsigned long long)astro_cs_ld_unbaked);
    fprintf(out, "astro_ld: weave attempts=%llu success=%llu failed=%llu\n",
            (unsigned long long)astro_ld_st.attempts, (unsigned long long)astro_ld_st.success,
            (unsigned long long)(astro_ld_st.attempts - astro_ld_st.success));
    for (int i = 1; i < ASTRO_LD_W__N; i++) {
        if (!astro_ld_st.cnt[i]) continue;
        fprintf(out, "astro_ld:   fail %-16s %llu\n", astro_ld_why_name[i], (unsigned long long)astro_ld_st.cnt[i]);
        for (int k = 0; k < ASTRO_LD_EX && k < (int)astro_ld_st.cnt[i]; k++)
            fprintf(out, "astro_ld:     e.g. %s reloc=%u val=%lld sym=%s\n", astro_ld_st.ex[i][k].sd,
                    astro_ld_st.ex[i][k].rtype, astro_ld_st.ex[i][k].val, astro_ld_st.ex[i][k].sym);
    }
    if (astro_ld_arena.wx) fprintf(out, "astro_ld: thp wx opens=%llu\n", (unsigned long long)astro_ld_arena.wx_opens);
    fprintf(out, "astro_ld: sum check: success+reasons=%llu attempts=%llu legacy(n=%u failed=%u)\n",
            (unsigned long long)sum, (unsigned long long)astro_ld_st.attempts, astro_ld_stats.n, astro_ld_stats.failed);
    if (sum != astro_ld_st.attempts || astro_ld_st.success != astro_ld_stats.n) {
        fprintf(out, "astro_ld: STATS MISMATCH\n");
        fflush(out);
        abort();
    }
    if (out != stderr) fclose(out);
}

bool
astro_cs_instantiate(NODE *n)
{
    static int on = -1;
    if (on < 0) {
        const char *const e = getenv("ASTRO_LD_STATS");
        on = (e && *e && strcmp(e, "0")) ? 1 : 0;
        if (on) atexit(astro_ld_stats_report);
    }
    astro_ld_cur.why = ASTRO_LD_OK; astro_ld_cur.rtype = 0; astro_ld_cur.val = 0; astro_ld_cur.sym = "";
    const bool ok = astro_ld_instantiate(n);
    astro_ld_wx_close();
    if (!on) return ok;
    astro_ld_st.attempts++;
    if (ok) { astro_ld_st.success++; return true; }
    const enum astro_ld_why w = astro_ld_cur.why ? astro_ld_cur.why : ASTRO_LD_W_NO_ENTRY;   // never silently dropped
    const uint64_t k = astro_ld_st.cnt[w]++;
    if (k < ASTRO_LD_EX) {
        snprintf(astro_ld_st.ex[w][k].sd, sizeof(astro_ld_st.ex[w][k].sd), "%s", n && n->head.dispatcher_name ? n->head.dispatcher_name : "?");
        astro_ld_st.ex[w][k].rtype = astro_ld_cur.rtype;
        astro_ld_st.ex[w][k].val = astro_ld_cur.val;
        snprintf(astro_ld_st.ex[w][k].sym, sizeof(astro_ld_st.ex[w][k].sym), "%s", astro_ld_cur.sym ? astro_ld_cur.sym : "");
    }
    return false;
}

void
astro_cs_instantiate_stats(uint32_t *n, uint32_t *failed, size_t *bytes)
{
    if (n) *n = astro_ld_stats.n;
    if (failed) *failed = astro_ld_stats.failed;
    if (bytes) *bytes = astro_ld_stats.bytes;
}

#undef ASTRO_LOADER_IMPL
