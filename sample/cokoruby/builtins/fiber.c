/* koruby — fiber.c: stackful coroutines (Fiber), #included into
 * korb_runtime.c's TU.  Each fiber gets its own value-stack (fixed mmap) and
 * native C-stack (malloc) and switches via ucontext.  The moving GC object is a
 * thin handle; all mutable state + roots live in a libc-stable KorbFiberRep,
 * scanned via the vm fiber list (see AROH_VISIT_ROOTS).  <ucontext.h> is
 * included at the top of korb_runtime.c (before koruby macros). */

/* swapcontext brings back the signal mask saved when this context switched
 * out; a trap or a parked signal since then (gen moved) must survive it. */
static inline void korb_sigmask_resume(const struct korb_vm *const vm, const uint32_t gen_out) {
#ifndef KORB_WASI
    if (vm->sigmask_gen != gen_out) (void)pthread_sigmask(SIG_SETMASK, &vm->sigmask, NULL);
#else
    (void)vm; (void)gen_out;
#endif
}

#define KORB_FIBER_VSLOTS_BYTES ((size_t)2 << 20)   /* per-fiber value stack */
/* the margin under cstack_limit is as big as the main stack: node recursion has no poll, and a tree the main thread
 * parsed must evaluate past the soft guard here as there.  MAP_NORESERVE: only touched pages cost memory. */
#define KORB_FIBER_CSTACK_MARGIN ((size_t)8 << 20)  /* native-stack floor margin */
#define KORB_FIBER_CSTACK_BYTES (((size_t)1 << 20) + KORB_FIBER_CSTACK_MARGIN)   /* per-fiber native stack: 1 MiB above the limit */
/* COKORUBY-TODO(m3): macro: left */
#define KORB_FIBER_VSLOTS_MARGIN 1024               /* slots reserved below limit */
#define KORB_CSTACK_GUARD ((size_t)4096)              /* PROT_NONE page under each native stack */

static void
korb_fiber_swap_svars(CTX *const c, const KorbFiberRep *const rep)
{
    ASTRO_ASSERT(rep->tilde != KORB_NIL);   /* root fibers return through the resumer */
    KorbArray *const svars = VAL2ARY(rep->tilde);
    korb_value *const saved = korb_ary_ptr(svars);
    korb_value *const line = korb_lastline_cell(c);
    const korb_value lastline = *line;
    *line = saved[1];
    ARO_STORE(c, svars, &saved[1], lastline);
    korb_value *const tilde = korb_re_tilde_cell(c);
    const korb_value backref = *tilde;
    *tilde = saved[0];
    ARO_STORE(c, svars, &saved[0], backref);
}

/* A fiber's / thread's native stack, with a guard page below it: an unchecked C recursion faults there
 * instead of overwriting the heap (Redmine's PDF in a puma thread, 10/29) */
static void *
korb_cstack_alloc(void)
{
    char *const m = mmap(NULL, KORB_FIBER_CSTACK_BYTES + KORB_CSTACK_GUARD, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (m == MAP_FAILED) { perror("koruby: mmap native stack"); abort(); }
    if (mprotect(m, KORB_CSTACK_GUARD, PROT_NONE) != 0) { perror("koruby: mprotect stack guard"); abort(); }
    return m + KORB_CSTACK_GUARD;
}
static void
korb_cstack_free(void *const cs)
{
    munmap((char *)cs - KORB_CSTACK_GUARD, KORB_FIBER_CSTACK_BYTES + KORB_CSTACK_GUARD);
}

/* A dead fiber's / thread's value stack (used up to `hw`), native stack and context: kept for the next one, else unmapped. */
static void
korb_stacks_give(struct korb_vm *const vm, korb_value *const vslots, korb_value *const hw, void *const cstack, void *const uctx)
{
    korb_cstack_guard_forget(vm->ctx, (const char *)cstack + KORB_FIBER_CSTACK_MARGIN);   /* died with its guard open */
    const uint32_t n = vm->thread_stack_pool_n;
    if (n < sizeof vm->thread_stack_pool / sizeof vm->thread_stack_pool[0]) {
        vm->thread_stack_pool[n].vslots = vslots; vm->thread_stack_pool[n].hw = hw;
        vm->thread_stack_pool[n].cstack = cstack; vm->thread_stack_pool[n].uctx = uctx;
        vm->thread_stack_pool_n = n + 1;
    } else {
        munmap(vslots - 4, KORB_FIBER_VSLOTS_BYTES);
        korb_cstack_free(cstack);
        free(uctx);
    }
}
/* Stacks for a new fiber / thread: a kept set, cleared as a fresh map would be, else new maps.  Returns the value stack's map. */
static void *
korb_stacks_take(CTX *c, void **const cstack, void **const uctx)
{
    struct korb_vm *const vm = c->vm;
    void *vs;
    if (vm->thread_stack_pool_n > 0) {
        const uint32_t n = --vm->thread_stack_pool_n;
        korb_value *const pv = vm->thread_stack_pool[n].vslots;
        korb_value *const hw = vm->thread_stack_pool[n].hw;
        vs = pv - 4;
        memset(vs, 0, (size_t)((hw > pv ? hw : pv) - (korb_value *)vs) * sizeof(korb_value));
        *cstack = vm->thread_stack_pool[n].cstack;
        *uctx = vm->thread_stack_pool[n].uctx;
        memset(*uctx, 0, sizeof(ucontext_t));
    } else {
        vs = mmap(NULL, KORB_FIBER_VSLOTS_BYTES, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (vs == MAP_FAILED) { perror("koruby: mmap vslots"); abort(); }
        *cstack = korb_cstack_alloc();
        *uctx = calloc(1, sizeof(ucontext_t));
        if (!*uctx) abort();
    }
    korb_cstack_guard_arm(c, (const char *)*cstack + KORB_FIBER_CSTACK_MARGIN);
    return vs;
}

#if defined(__x86_64__) && defined(__linux__) && !defined(KORB_WASI)
/* swap rsp with callee-saved registers and the FP control words; the signal mask stays (see fctx.rb in the trial) */
__attribute__((visibility("hidden"))) void korb_fctx_switch(void **save_sp, void *to_sp);
__attribute__((visibility("hidden"))) void korb_fctx_start(void);
__asm__(
    ".text\n"
    ".globl korb_fctx_switch\n.hidden korb_fctx_switch\n.type korb_fctx_switch,@function\n"
    "korb_fctx_switch:\n"
    "    pushq %rbp\n    pushq %rbx\n    pushq %r12\n    pushq %r13\n    pushq %r14\n    pushq %r15\n"
    "    subq $8, %rsp\n    stmxcsr (%rsp)\n    fnstcw 4(%rsp)\n"
    "    movq %rsp, (%rdi)\n    movq %rsi, %rsp\n"
    "    ldmxcsr (%rsp)\n    fldcw 4(%rsp)\n    addq $8, %rsp\n"
    "    popq %r15\n    popq %r14\n    popq %r13\n    popq %r12\n    popq %rbx\n    popq %rbp\n    ret\n"
    ".size korb_fctx_switch, .-korb_fctx_switch\n"
    ".globl korb_fctx_start\n.hidden korb_fctx_start\n.type korb_fctx_start,@function\n"
    "korb_fctx_start:\n"                    /* a new fiber's first switch lands here: rbx = entry, r12 = its argument */
    "    .cfi_startproc\n    .cfi_undefined rip\n"
    "    movq %r12, %rdi\n    call *%rbx\n    ud2\n"
    "    .cfi_endproc\n"
    ".size korb_fctx_start, .-korb_fctx_start\n");
#include <asm/prctl.h>
#include <sys/syscall.h>
/* glibc's switch keeps a shadow stack (CET) in step; this one does not, so it is used only when none is on */
static bool korb_fctx_on(struct korb_vm *const vm) {
    if (LIKELY(vm->fctx_mode != 0)) return vm->fctx_mode == 1;
    unsigned long f = 0;
#ifdef ARCH_SHSTK_STATUS
    if (syscall(SYS_arch_prctl, ARCH_SHSTK_STATUS, &f) != 0) f = 0;
#endif
    vm->fctx_mode = (f & 1) || getenv("KORUBY_FIBER_UCONTEXT") ? 2 : 1;
    return vm->fctx_mode == 1;
}
/* a new fiber's first frame: korb_fctx_switch pops it and returns into korb_fctx_start */
static void *korb_fctx_make(void *const cstack, void (*const entry)(CTX *), CTX *const c) {
    uint64_t *const t = (uint64_t *)(((uintptr_t)cstack + KORB_FIBER_CSTACK_BYTES) & ~(uintptr_t)15);
    t[-1] = (uint64_t)(uintptr_t)korb_fctx_start;
    t[-2] = 0;                                    /* rbp */
    t[-3] = (uint64_t)(uintptr_t)entry;           /* rbx */
    t[-4] = (uint64_t)(uintptr_t)c;               /* r12 */
    t[-5] = t[-6] = t[-7] = 0;                    /* r13 r14 r15 */
    uint32_t ctl[2] = { __builtin_ia32_stmxcsr(), 0 };
    { uint16_t cw; __asm__ volatile("fnstcw %0" : "=m"(cw)); ctl[1] = cw; }
    memcpy(&t[-8], ctl, 8);
    return &t[-8];
}
#else
static bool korb_fctx_on(struct korb_vm *const vm) { (void)vm; return false; }
static void korb_fctx_switch(void **save_sp, void *to_sp) { (void)save_sp; (void)to_sp; abort(); }
static void *korb_fctx_make(void *cstack, void (*entry)(CTX *), CTX *c) { (void)cstack; (void)entry; (void)c; abort(); }
#endif

/* ---- FiberError (const-only class; etype stays RUNTIME, exc_class drives
 * rescue/#class — same pattern as ThreadError) ------------------------------ */
static RESULT
korb_raise_fiber_error(CTX *c, const char *msg)
{
    korb_value sv[1];
    const korb_value cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "FiberError", 10));
    sv[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    RESULT r = korb_raise(c, KORB_E_RUNTIME, 0, "%s", msg);
    if (KORB_CLASS_P(sv[0]) && KORB_EXC_P(r.value))
        korb_exc_class_set(c, VAL2EXC(r.value), sv[0]);
    return r;
}

/* runs on the fiber's native stack (both entries below) */
static void
korb_fiber_run(CTX *const c)
{
    KorbFiberRep *const rep = c->vm->starting_fiber;
    rep->fstate = 1;                                  /* running */
    korb_value *const base = c->slots;                     /* proc.call(first resume's values) */
    base[0] = rep->proc;
    uint32_t n = 1;
    if (rep->start_splat == 2) n = 0;                 /* resume() with no values: no block arguments */
    else if (rep->start_splat && KORB_ARRAY_P(rep->transfer)) {
        const KorbArray *const aa = VAL2ARY(rep->transfer);
        n = aa->len;
        for (uint32_t i = 0; i < n; i++) base[1 + i] = korb_ary_ptr(aa)[i];   /* no alloc in this loop */
    } else {
        base[1] = rep->transfer;
    }
    RESULT r = korb_send_sp(c, base + 1 + n, korb_intern_lit(c->vm, "call", 4), 0, n);
    rep->fstate = 3;                                  /* done */
    if (r.state == KORB_BREAK)                        /* `break` の逃げ場がない (#reason :break) */
        r = korb_raise_break_lje_pub(c, r.value, 0);
    else if (r.state == KORB_RETURN)                  /* `return` の逃げ場がない */
        r = korb_raise(c, KORB_E_LOCALJUMP, 0, "unexpected return");
    if (r.state == KORB_RAISE && r.value == KORB_UNDEF) r = RESULT_OK(KORB_NIL);   /* #kill sentinel */
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) {   /* fixed now: its bottom is the block, not the resumer's frames */
        base[0] = r.value;
        (void)korb_capture_backtrace_thread(c, base);
        r.value = base[0];
    }
#ifndef KORB_WASI
    if (UNLIKELY(rep->fork_root)) {                   /* the child's root fiber ended: so does the process (CRuby) */
        int die_sig = 0; bool rep = false;
        const int status = r.state == KORB_RAISE ? korb_child_uncaught(c, r.value, &die_sig, &rep) : 0;
        korb_child_end(c, status, die_sig, rep ? r.value : KORB_NIL);
    }
#endif
    rep->raised = (r.state == KORB_RAISE) ? 1u : 0u;
    rep->transfer = (r.state == KORB_NORMAL || r.state == KORB_RAISE) ? r.value : KORB_NIL;
    if (korb_fctx_on(c->vm)) korb_fctx_switch(&rep->fsp, *(void **)rep->resume_uctx);   /* never returns */
    if (rep->resumer_mask_gen != c->vm->sigmask_gen) korb_signal_park_pending(c->vm);
    swapcontext((ucontext_t *)rep->uctx, (ucontext_t *)rep->resume_uctx);  /* never returns */
}
static void korb_fiber_fentry(CTX *c) { korb_fiber_run(c); }
/* ucontext's entry: CTX passed split across two int args */
static void
korb_fiber_trampoline(unsigned hi, unsigned lo)
{
    CTX *const c = (CTX *)(uintptr_t)(((uint64_t)hi << 32) | (uint64_t)lo);
    korb_sigmask_resume(c->vm, c->vm->sigmask_gen - 1);   /* the context was built with an older mask */
    korb_fiber_run(c);
}

/* A finished fiber gives back its stacks as soon as control is back in whoever switched into it; the rep itself
 * goes with the Fiber object (korb_fiber_sweep).  Released = fstate 3 with vslots NULL: no edge of it is a root. */
static void
korb_fiber_release(struct korb_vm *const vm, KorbFiberRep *const rep)
{
    if (rep->fstate != 3 || rep->vslots == NULL || rep->fork_root) return;
    if (rep->body == NULL || !korb_get_srcloc(vm, rep->body, &rep->loc_fsym, &rep->loc_line)) rep->loc_fsym = 0;   /* #inspect still shows where its block is */
    korb_stacks_give(vm, rep->vslots, rep->vslots_hw, rep->cstack, rep->uctx);
    vm->fiber_stacks_live--;
    free(rep->ss.refine_saved); free(rep->ss.cref_saved); free(rep->ss.bref_saved); free(rep->ss.bref_base);
    free(rep->ss.bref_ll); free(rep->ss.errinfo);
    memset(&rep->ss, 0, sizeof rep->ss);
    rep->ss.def_definee = rep->ss.cvar_cref = rep->ss.eval_cref = rep->ss.eval_outer_cref = rep->ss.kwargs_park = rep->ss.exec_blk = KORB_NIL;
    rep->vslots = rep->vslots_top = rep->vslots_limit = rep->vslots_hw = NULL;
    rep->cstack = NULL; rep->uctx = NULL; rep->resume_uctx = NULL; rep->resumer = NULL; rep->gen_sink = NULL;
    rep->proc = rep->captured_self = rep->tilde = rep->storage = rep->tls = rep->transfer = KORB_NIL;
    rep->body = NULL; rep->def_env = NULL;
}
/* Every GC edge of a fiber that is not running: its rep's values, its scope save stacks, its value stack. */
static void
korb_fiber_each_edge(CTX *c, KorbFiberRep *const rep, void (*const fn)(CTX *, korb_value *))
{
    korb_value *const es[6] = { &rep->transfer, &rep->captured_self, &rep->proc, &rep->storage, &rep->tls, &rep->tilde };
    for (int i = 0; i < 6; i++) fn(c, es[i]);
    struct korb_scope_stacks *const ss = &rep->ss;   /* as KORB_SCOPE_STACKS_VISIT */
    for (uint32_t k = 0; k < ss->refine_n; k++) fn(c, &ss->refine_saved[k]);
    for (uint32_t k = 0; k < ss->cref_n; k++) if (ss->cref_saved[k] != KORB_NIL) fn(c, &ss->cref_saved[k]);
    for (uint32_t k = 0; k < ss->bref_n; k++) {
        if (ss->bref_saved[k] != KORB_NIL && ss->bref_saved[k] != 0) fn(c, &ss->bref_saved[k]);
        if (((uintptr_t)ss->bref_base[k] & 2u) && ss->bref_ll[k] != KORB_NIL) fn(c, &ss->bref_ll[k]);
    }
    for (uint32_t k = 0; k < ss->errinfo_n; k++) fn(c, &ss->errinfo[k]);
    korb_value *const cr[5] = { &ss->def_definee, &ss->cvar_cref, &ss->eval_cref, &ss->eval_outer_cref, &ss->kwargs_park };
    for (int k = 0; k < 5; k++) if (*cr[k] != 0 && *cr[k] != KORB_NIL) fn(c, cr[k]);
    if (rep->fstate == 2)
        for (korb_value *p = rep->vslots - 4; p < rep->vslots_top; p++) fn(c, p);
}
static void korb_fiber_edge_mark(CTX *c, korb_value *const p) {
    if (AROH_IS_GC_OBJECT(*p) && !aro_gc_reached_p(c, (const void *)(uintptr_t)*p)) aro_gc_ephemeron_mark(c, (void *)(uintptr_t)*p);
}
static void korb_fiber_edge_forward(CTX *c, korb_value *const p) {
    if (!AROH_IS_GC_OBJECT(*p)) return;
    void *const np = aro_gc_finalize_check(c, (void *)(uintptr_t)*p);
    if (np != NULL) *p = (korb_value)(uintptr_t)np;
}
/* AROH_EPHEMERON_WALK: a fiber that is not running is reached through its Fiber object only. */
bool
korb_fiber_ephemerons(CTX *c)
{
    bool more = false;
    for (KorbFiberRep *rep = c->vm->fiber_list; rep != NULL; rep = rep->link) {
        if (rep->gc_seen || !KORB_FIBER_WEAK_P(rep)) continue;
        if (!aro_gc_reached_p(c, (const void *)(uintptr_t)rep->fibobj)) continue;
        rep->gc_seen = 1;
        korb_fiber_each_edge(c, rep, korb_fiber_edge_mark);
        more = true;
    }
    return more;
}
/* A fiber nobody can switch into any more (its Fiber object is dead): its stacks and its rep go.  Its `ensure`s do not run (CRuby). */
static void
korb_fiber_destroy(struct korb_vm *const vm, KorbFiberRep *const rep)
{
    if (rep->vslots != NULL) {
        korb_stacks_give(vm, rep->vslots, rep->fstate == 0 ? rep->vslots : rep->vslots_hw, rep->cstack, rep->uctx);
        vm->fiber_stacks_live--;
        free(rep->ss.refine_saved); free(rep->ss.cref_saved); free(rep->ss.bref_saved); free(rep->ss.bref_base);
        free(rep->ss.bref_ll); free(rep->ss.errinfo);
    }
    free(rep->ff.bits);
    free(rep);
}
/* AROH_WEAK_WALK: the reps whose Fiber object died are unlinked and freed; the live ones follow what they point at. */
void
korb_fiber_sweep(CTX *c)
{
    c->vm->fiber_new_since_gc = 0;
    for (KorbFiberRep **link = &c->vm->fiber_list; *link != NULL; ) {
        KorbFiberRep *const rep = *link;
        const bool released = rep->fstate == 3 && rep->vslots == NULL && AROH_IS_GC_OBJECT(rep->fibobj);
        if (released || KORB_FIBER_WEAK_P(rep)) {
            void *const np = aro_gc_finalize_check(c, (void *)(uintptr_t)rep->fibobj);
            if (np == NULL) { *link = rep->link; korb_fiber_destroy(c->vm, rep); continue; }
            rep->fibobj = (korb_value)(uintptr_t)np;
            if (!released) {
                korb_fiber_each_edge(c, rep, korb_fiber_edge_forward);
                if (rep->fstate == 2) for (korb_value *p = rep->vslots_top; p < rep->vslots_hw; p++) *p = 0;
                rep->gc_seen = 0;
            }
        }
        link = &rep->link;
    }
}

static struct korb_thread *korb_thread_boot(CTX *c);   /* fwd (thread.c, included later) */

static RESULT korb_fiber_fill(CTX *c, NODE *block, korb_value *def_env, korb_value *captured_self);
/* COKORUBY-LEGACY(m3): left:slots_top = slots,  |  if (slots > c->slots_ */
   /* fwd */

/* the pool limit: GC for the stacks of unreachable suspended fibers, else FiberError */
static RESULT
korb_fiber_pool_check(CTX *c)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(vm->fiber_pool_max == UINT32_MAX)) {
        const char *const e = getenv("RUBY_SHARED_FIBER_POOL_MAXIMUM_COUNT");
        const unsigned long v = e != NULL ? strtoul(e, NULL, 10) : 0;
        vm->fiber_pool_max = v < UINT32_MAX ? (uint32_t)v : UINT32_MAX - 1;
    }
    if (UNLIKELY(vm->fiber_pool_max != 0 && vm->fiber_stacks_live >= vm->fiber_pool_max)) {
        c->slots_top = slots;                          /* publish like GC.start: the caller's frame stays live */
        if (slots > c->slots_high_water) c->slots_high_water = slots;
        aro_gc_collect(c);                             /* unreachable suspended fibers give their stacks back (even under GC.disable) */
        CHECK((KORB_PUBLISH(c, slots), korb_fin_run_ready(c)));
        if (vm->fiber_stacks_live >= vm->fiber_pool_max)
            return (KORB_PUBLISH(c, slots), korb_raise_fiber_error(c, "can't allocate fiber stack: the fiber pool is at its maximum count"));
    }
    return RESULT_OK(KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */


static RESULT
korb_fiber_new(CTX *c, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(block == NULL))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "tried to create Proc object without a block"));
    CHECK((KORB_PUBLISH(c, slots), korb_fiber_pool_check(c)));
    slots[0] = 0;   /* below the cells used here: the allocs publish it too */
    /* the block as a Proc: that closes the creating frame's env, which the fiber
     * may outlive (graphql's Dataloader resumes fibers after spawn_fiber returned) */
    if (def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC) slots[1] = KORB_CSELF_VAL(captured_self);   /* &blk: already a Proc */
    else { slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_make_proc(c, block, def_env, KORB_CSELF_VAL(captured_self), 0))); }
    KorbFiber *const fb0 = (KORB_PUBLISH(c, slots + 2), korb_alloc(c, sizeof(KorbFiber), KORB_OBJ_FIBER));
    fb0->rep = NULL;
    slots[0] = (korb_value)fb0;
    return (KORB_PUBLISH(c, slots), korb_fiber_fill(c, block, def_env, captured_self));
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* Give the uninitialized Fiber in slots[0] its rep, running `block` (slots[1] = the block as a Proc, built by the caller). */
static RESULT
korb_fiber_fill(CTX *c, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    struct korb_vm *const vm = c->vm;
    slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_ary_new(c, 2)));
    VAL2ARY(slots[2])->len = 2;   /* both svars start nil and share the existing GC root */
    KorbFiber *const fb = VAL2FIBER(slots[0]);   /* no GC below */
    KorbFiberRep *const rep = calloc(1, sizeof(*rep));
    if (!rep) { fprintf(stderr, "koruby: oom (fiber rep)\n"); abort(); }
    fb->rep = rep;
    rep->fid = ++c->vm->fiber_serial;
    rep->body = block;
    rep->def_env = NULL;
    rep->proc = slots[1];
    rep->ff.proc_p = &rep->proc;
    rep->captured_self = KORB_CSELF_VAL(captured_self);
    rep->transfer = KORB_NIL; rep->tilde = slots[2];
    rep->transferred = 0; rep->killing = 0;
    rep->storage = KORB_NIL;                           /* set below: a copy of the creator's */
    rep->fibobj = (korb_value)fb;                           /* Fiber.current (root; no GC between alloc and here) */
    rep->fstate = 0;
    rep->owner = korb_thread_boot(c);                  /* only this thread may resume/transfer it */
    void *const vs = korb_stacks_take(c, &rep->cstack, &rep->uctx);
    vm->fiber_stacks_live++;
    rep->vslots = (korb_value *)vs + 4;                     /* leading slack: the four bottom-header cells */
    rep->vslots[-1] = 0;                               /* fiber toplevel self cell (base[-1]; step 2) */
    rep->vslots[-2] = 0;                               /* fiber toplevel EP (base[-2]) */
    rep->vslots[-3] = 0;                               /* fiber toplevel link (base[-3]) */
    rep->vslots[-4] = 0;                               /* fiber toplevel identity (base[-4]) */
    rep->vslots_top = rep->vslots;
    rep->vslots_limit = (korb_value *)vs + KORB_FIBER_VSLOTS_BYTES / sizeof(korb_value) - KORB_FIBER_VSLOTS_MARGIN;
    rep->vslots_hw = rep->vslots;
    rep->link = c->vm->fiber_list;                    /* register for GC scanning */
    c->vm->fiber_list = rep;
    /* a fiber is 2 stacks outside the heap the GC counts: without this, a loop that drops suspended fibers never collects them */
    if (UNLIKELY(++c->vm->fiber_new_since_gc >= KORB_FIBER_GC_EVERY)) __atomic_or_fetch(&c->interrupt_flag, KORB_INT_GC, __ATOMIC_RELAXED);
    korb_scope_stacks_init(c, &rep->ss);
    /* a new fiber starts with a COPY of its creator's storage (CRuby), so writes
     * never leak back; Fiber.new(storage:) overwrites it at the call site */
    {
        const KorbFiberRep *const cur = c->vm->running_fiber ? c->vm->running_fiber : c->vm->root_fiber;
        if (cur != NULL && cur->storage != KORB_NIL && VAL2HASH(cur->storage)->len > 0) {
            slots[0] = (korb_value)fb;                      /* park the fiber across the copy's allocs */
            slots[2] = cur->storage;                   /* receiver for #dup (cursor slots+3) */
            const RESULT dr = korb_send_sp(c, slots + 3, korb_intern_lit(c->vm, "dup", 3), 0, 0);   /* slots[2] = recv */
            if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
            VAL2FIBER(slots[0])->rep->storage = dr.value;
            return RESULT_OK(slots[0]);
        }
    }
    return RESULT_OK((korb_value)fb);
}

static korb_value korb_fiber_kill_sentinel(CTX *c);   /* fwd (Fiber#kill unwind payload) */

/* The green thread a Fiber belongs to: CRuby's "fiber called across threads". */
static bool korb_fiber_foreign(CTX *c, const KorbFiberRep *rep) {
    return rep->owner != NULL && c->vm->cur_thread != NULL && rep->owner != c->vm->cur_thread;
}

/* Switch into `rep` (fstate 0 or 2) carrying `xfer` — the shared engine behind
 * Fiber#resume and Fiber#raise.  With deliver_raise, the fiber's Fiber.yield
 * raises xfer instead of returning it.  Returns the value the fiber next
 * yields (or its block's result when it finishes; RAISE if it died raising). */
static RESULT korb_fiber_suspend(CTX *c, KorbFiberRep *const rep);
/* COKORUBY-LEGACY(m3): left: if (slots > c->slots_ | igh_water = slots, */
   /* fwd */
static RESULT
korb_fiber_switch_in(CTX *c, KorbFiberRep *const rep, korb_value xfer, int deliver_raise)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    rep->transfer = xfer;
    rep->pending_raise = deliver_raise ? 1u : 0u;

    KorbFiberRep *const prev = c->vm->running_fiber;
    korb_value *const s_slots = c->slots; korb_value *const s_top = c->slots_top;
    /* the recorded top is `slots`: the high water must cover it, or what lies between is never zeroed */
    if (slots > c->slots_high_water) c->slots_high_water = slots;
    korb_value *const s_limit = c->slots_limit; korb_value *const s_hw = c->slots_high_water;
    const char *const s_cstack = c->cstack_limit;
    const korb_value s_cfunc_link = c->cfunc_link;          /* names a frame in the resumer's stack */
    const korb_value *const s_carry_base = c->carry_base;   /* same, for a staged (not yet consumed) link */
    const uint32_t s_carry_line = c->carry_line_bits;
    /* While this resumer is suspended, the GC scans its stack up to the recorded
     * top.  Use `slots` (the resume frame's true cursor), not the possibly-lagging
     * c->slots_top (== s_top) — same fix as Fiber.yield.  s_top is still used to
     * RESTORE c->slots_top after the fiber returns. */
    if (prev == NULL) { c->vm->main_slots = s_slots; c->vm->main_slots_top = slots; c->vm->main_slots_hw = s_hw; }
    else { prev->vslots_top = slots; prev->vslots_hw = s_hw; }

    const bool fast = korb_fctx_on(c->vm);
    ucontext_t here;
    void *here_sp = NULL;
    rep->resume_uctx = fast ? (void *)&here_sp : (void *)&here;
    rep->resumer = prev;
    if (rep->fstate == 0 && fast) {
        c->vm->starting_fiber = rep;
        rep->fsp = korb_fctx_make(rep->cstack, korb_fiber_fentry, c);
    } else if (rep->fstate == 0) {                     /* first resume → build context */
        getcontext((ucontext_t *)rep->uctx);
        ((ucontext_t *)rep->uctx)->uc_stack.ss_sp = rep->cstack;
        ((ucontext_t *)rep->uctx)->uc_stack.ss_size = KORB_FIBER_CSTACK_BYTES;
        ((ucontext_t *)rep->uctx)->uc_link = NULL;
        c->vm->starting_fiber = rep;
        makecontext((ucontext_t *)rep->uctx, (void (*)(void))korb_fiber_trampoline, 2,
                    (unsigned)((uint64_t)(uintptr_t)c >> 32), (unsigned)((uintptr_t)c & 0xFFFFFFFFu));
    }
    /* activate the fiber's stacks */
    c->slots = rep->vslots; c->slots_top = rep->vslots_top;
    c->slots_limit = rep->vslots_limit; c->slots_high_water = rep->vslots_hw;
    c->cstack_limit = (const char *)rep->cstack + KORB_FIBER_CSTACK_MARGIN;
    c->cfunc_link = rep->vcfunc_link;                  /* 0 on the first resume: no frames yet */
    c->carry_base = rep->vcarry_base; c->carry_line_bits = rep->vcarry_line_bits;
    korb_re_sync_floor(c);   /* astrogre \g<> guard must use the fiber's stack */
    korb_cstack_guard_switched(c);
    c->vm->running_fiber = rep;
    korb_ff_sync(c);

    const uint32_t mask_gen = c->vm->sigmask_gen;
    rep->resumer_mask_gen = mask_gen;
    if (!fast && rep->mask_gen != mask_gen) korb_signal_park_pending(c->vm);   /* its saved mask predates a trap */
    korb_scope_stacks_swap(c, &rep->ss);               /* the fiber's own $!, save stacks and $~ while it runs */
    korb_fiber_swap_svars(c, rep);
    /* the generator sinks live on each fiber's C stack: an `each` driven inside
     * the fiber (external enumeration) must not chain onto the resumer's */
    { struct korb_gen_sink *const g = c->vm->gen_sink; c->vm->gen_sink = rep->gen_sink; rep->gen_sink = g; }
    { struct korb_cext_frame *const t = c->cext_top; c->cext_top = rep->cext_top; rep->cext_top = t; }
    { struct korb_cext_jmp *const j = c->cext_jmp; c->cext_jmp = rep->cext_jmp; rep->cext_jmp = j; }
    if (fast) korb_fctx_switch(&here_sp, rep->fsp);    /* === into the fiber === */
    else swapcontext(&here, (ucontext_t *)rep->uctx);
    if (rep->fstate == 3) rep->vslots_hw = c->slots_high_water;   /* what it used: cleared when its stack is reused */
    korb_sigmask_resume(c->vm, mask_gen);
    korb_scope_stacks_swap(c, &rep->ss);
    korb_fiber_swap_svars(c, rep);
    { struct korb_gen_sink *const g = c->vm->gen_sink; c->vm->gen_sink = rep->gen_sink; rep->gen_sink = g; }
    { struct korb_cext_frame *const t = c->cext_top; c->cext_top = rep->cext_top; rep->cext_top = t; }
    { struct korb_cext_jmp *const j = c->cext_jmp; c->cext_jmp = rep->cext_jmp; rep->cext_jmp = j; }

    /* === back: fiber yielded or finished === */
    c->vm->running_fiber = prev;
    korb_ff_sync(c);
    c->slots = s_slots; c->slots_top = s_top; c->slots_limit = s_limit;
    c->slots_high_water = s_hw; c->cstack_limit = s_cstack;
    c->cfunc_link = s_cfunc_link;
    c->carry_base = s_carry_base; c->carry_line_bits = s_carry_line;
    korb_re_sync_floor(c);   /* restore the outer stack's floor */
    korb_cstack_guard_switched(c);
    if (prev == NULL) c->vm->main_slots = NULL;

    if (UNLIKELY(c->vm->xfer_to != NULL)) {            /* a transfer down the C stack is passing through */
        if (prev == NULL || prev == c->vm->xfer_to) c->vm->xfer_to = NULL;   /* arrived: the target takes the value */
        else { prev->transfer = rep->transfer; return (KORB_PUBLISH(c, slots), korb_fiber_suspend(c, prev)); }   /* step aside too */
    }

    /* While we were away, someone may have killed US (a child fiber calling
     * parent.kill).  We are the one at a switch point, so unwind here. */
    if (prev != NULL && prev->killing) { prev->killing = 0; korb_fiber_release(c->vm, rep); return RESULT_RAISE_(korb_fiber_kill_sentinel(c)); }
    const korb_value xv = rep->transfer;                /* read before a finished fiber is released */
    const bool xraised = rep->raised;
    rep->raised = 0;
    korb_fiber_release(c->vm, rep);
    return xraised ? RESULT_RAISE_(xv) : RESULT_OK(xv);
}

/* The value several arguments travel as between resume and Fiber.yield:
 * none → nil, one → itself, more → an Array (CRuby).  Only a fiber's first values are its block's
 * arguments (keywords included); any other is a plain value, so the call's kwargs mark ends here. */
static RESULT korb_fiber_pack(CTX *c, korb_slice a, bool block_args) {
    korb_value sv[1];
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n == 0) return RESULT_OK(KORB_NIL);
    if (!block_args) korb_kwargs_unmark(KORB_SLICE_GET(a, n - 1));
    if (n == 1) return RESULT_OK(KORB_SLICE_GET(a, 0));
    sv[0] = UNWRAP(korb_ary_new(c, n));
    for (uint32_t i = 0; i < n; i++) CHECK(korb_ary_push_val(c, sv[0], KORB_SLICE_GET(a, i)));
    return RESULT_OK(sv[0]);
}

/* The root fiber is below us on the C stack: "resuming" if the chain down to it is all #resume, else it #transfer-ed away. */
static const char *korb_fiber_root_away_msg(const CTX *c) {
    const KorbFiberRep *k = c->vm->running_fiber;
    while (k != NULL && k->resumer != NULL) k = k->resumer;
    return (k != NULL && k->transferred) ? "attempt to resume a transferring fiber" : "attempt to resume a resuming fiber";
}

/* Fiber#resume([v]) — switch into the fiber; returns the value it yields (or its
 * block's result when it finishes). */
static RESULT
korb_m_fiber_resume(CTX *c, korb_value self, korb_slice a)
{
    KorbFiberRep *const rep = VAL2FIBER(self)->rep;
    if (UNLIKELY(rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");   /* a dup / clone of a Fiber */
    if (UNLIKELY(korb_fiber_foreign(c, rep)))
        return korb_raise_fiber_error(c, "fiber called across threads");
    if (UNLIKELY(rep->fstate == 3)) return korb_raise_fiber_error(c, "attempt to resume a terminated fiber");
    if (UNLIKELY(rep->fstate == 1))   /* 自分自身か、resume 連鎖の祖先か */
        return korb_raise_fiber_error(c,
            (rep == c->vm->running_fiber || (c->vm->running_fiber == NULL && rep == c->vm->root_fiber))
            ? "attempt to resume the current fiber"
            : rep == c->vm->root_fiber ? korb_fiber_root_away_msg(c)
            : rep->transferred ? "attempt to resume a resuming fiber" : "attempt to resume a resumed fiber (double resume)");
    if (UNLIKELY(rep->transferred))   /* CRuby: a transferred fiber is not resumable (fiber_resume_kw) */
        return korb_raise_fiber_error(c, "attempt to resume a transferring fiber");
    if (rep->fstate == 0) rep->start_splat = KORB_SLICE_LEN(a) == 0 ? 2 : KORB_SLICE_LEN(a) > 1;   /* the block takes them as its arguments */
    const korb_value xfer = UNWRAP(korb_fiber_pack(c, a, rep->fstate == 0));
    return korb_fiber_switch_in(c, VAL2FIBER(self)->rep, xfer, 0);
}

/* The value a killed fiber unwinds with.  A plain (non-Exception) payload so no
 * `rescue => e` can intercept it; only `ensure` runs, as CRuby's kill does. */
static korb_value korb_fiber_kill_sentinel(CTX *c) {
    (void)c;
    return KORB_UNDEF;
}

/* Fiber#transfer([v]) — hand control over without becoming the target's resumer.
 * koruby keeps the C-stack discipline of resume (control comes back here when
 * the target yields or finishes); what transfer adds is the bookkeeping that
 * makes #resume on a transferred fiber (and #transfer to a yielding one) the
 * FiberErrors CRuby raises. */
static RESULT
korb_m_fiber_transfer(CTX *c, korb_value self, korb_slice a)
{
    KorbFiberRep *const rep = VAL2FIBER(self)->rep;
    if (UNLIKELY(rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");   /* a dup / clone of a Fiber */
    if (UNLIKELY(korb_fiber_foreign(c, rep)))
        return korb_raise_fiber_error(c, "fiber called across threads");
    KorbFiberRep *const self_rep = c->vm->running_fiber;
    if (UNLIKELY(rep == self_rep || (self_rep == NULL && rep == c->vm->root_fiber)))
        return korb_fiber_pack(c, a, false);       /* to itself: hands the values straight back (CRuby) */
    if (UNLIKELY(rep == c->vm->root_fiber)) {          /* down to the root, which sits at the bottom of the C stack */
        const KorbFiberRep *k = self_rep;
        while (k->resumer != NULL) k = k->resumer;
        if (!k->transferred) return korb_raise_fiber_error(c, "attempt to transfer to a resuming fiber");
        self_rep->transfer = UNWRAP(korb_fiber_pack(c, a, false));
        self_rep->transferred = 1;
        c->vm->xfer_to = rep;
        return korb_fiber_suspend(c, self_rep);
    }
    if (UNLIKELY(rep->fstate == 1)) {                  /* a fiber below us on the C stack: step aside down to it, as for the root */
        for (const KorbFiberRep *k = self_rep; k != NULL; k = k->resumer)
            if (k->resumer == rep) {
                if (!k->transferred) return korb_raise_fiber_error(c, "attempt to transfer to a resuming fiber");
                break;
            }
        self_rep->transfer = UNWRAP(korb_fiber_pack(c, a, false));
        self_rep->transferred = 1;
        c->vm->xfer_to = rep;
        return korb_fiber_suspend(c, self_rep);
    }
    if (UNLIKELY(rep->fstate == 3)) return korb_raise_fiber_error(c, "dead fiber called");
    if (UNLIKELY(rep->fstate == 2 && !rep->transferred))
        return korb_raise_fiber_error(c, "attempt to transfer to a yielding fiber");
    rep->transferred = 1;
    if (rep->fstate == 0) rep->start_splat = KORB_SLICE_LEN(a) == 0 ? 2 : KORB_SLICE_LEN(a) > 1;
    const korb_value xfer = UNWRAP(korb_fiber_pack(c, a, rep->fstate == 0));
    const RESULT r = korb_fiber_switch_in(c, rep, xfer, 0);
    /* A finished transferred fiber hands control to the fiber that was RESUMED,
     * not to whoever transferred to it (CRuby).  If we were ourselves entered by
     * a transfer, step aside to our own resumer with its result; a later
     * transfer back to us returns from here. */
    KorbFiberRep *const cur = c->vm->running_fiber;
    if (UNLIKELY(rep->fstate == 3 && cur != NULL && cur->transferred && (r.state == KORB_NORMAL || r.state == KORB_RAISE))) {
        cur->transfer = r.value;
        cur->raised = r.state == KORB_RAISE ? 1u : 0u;
        const RESULT sr = korb_fiber_suspend(c, cur);
        cur->raised = 0;
        return sr;
    }
    return r;
}

/* Fiber#kill — terminate the fiber at its suspension point (ensure blocks run).
 * An unborn or dead fiber is simply marked dead. */
static RESULT
korb_m_fiber_kill(CTX *c, korb_value self, korb_slice a)
{
    (void)a;
    KorbFiberRep *const rep = VAL2FIBER(self)->rep;
    if (UNLIKELY(rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");   /* a dup / clone of a Fiber */
    if (rep->killed) return RESULT_OK(KORB_FALSE);   /* CRuby: a second kill is false, whatever state the fiber is in */
    if (rep->fstate == 0 || rep->fstate == 3) { rep->killed = 1; rep->fstate = 3; korb_fiber_release(c->vm, rep); return RESULT_OK(self); }   /* never ran: nothing is on its stacks */
    if (UNLIKELY(korb_fiber_foreign(c, rep)))        /* it would be raised into, as #raise does */
        return korb_raise_fiber_error(c, "fiber called across threads");
    rep->killed = 1;
    if (UNLIKELY(rep == c->vm->running_fiber))
        return RESULT_RAISE_(korb_fiber_kill_sentinel(c));   /* killing myself: unwind here */
    if (rep->fstate == 1) {
        /* Running, but not us: it is an ancestor in the resume chain (a child
         * killing its parent).  Flag it — it unwinds when control returns to it,
         * which is the point where it is safe to touch its stack. */
        rep->killing = 1;
        return RESULT_OK(self);
    }
    rep->killing = 1;
    const RESULT r = korb_fiber_switch_in(c, rep, KORB_NIL, 0);
    rep->killing = 0;
    if (r.state == KORB_RAISE && r.value == KORB_UNDEF) { /* the sentinel came back out: swallow it */
        rep->fstate = 3;
        return RESULT_OK(self);
    }
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(self);
}

/* Fiber#raise(...) — build the exception in the calling context (CRuby 4.0
 * semantics: the automatic cause comes from the caller, not the fiber), then
 * deliver it at the fiber's suspension point.  Kernel#raise-style args. */
static RESULT
korb_m_fiber_raise(CTX *c, korb_value self, korb_slice a)
{
    KorbFiberRep *const rep = VAL2FIBER(self)->rep;
    if (UNLIKELY(rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");   /* a dup / clone of a Fiber */
    if (UNLIKELY(korb_fiber_foreign(c, rep)))
        return korb_raise_fiber_error(c, "fiber called across threads");
    const RESULT r = korb_exc_build_with_cause(c, a);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;            /* argument error → caller (before the state checks, as CRuby) */
    if (UNLIKELY(rep->fstate == 0))
        return korb_raise_fiber_error(c, "cannot raise exception on unborn fiber");
    if (UNLIKELY(rep->fstate == 3))
        return korb_raise_fiber_error(c, "attempt to resume a terminated fiber");
    /* fstate 1 is the current fiber or, since koruby keeps resume on the C stack,
     * one of its resume-chain ancestors.  Raising into an ancestor is what
     * Kernel#raise here already does: the exception unwinds out to it. */
    if (rep->fstate == 1 || (c->vm->running_fiber == NULL && rep == c->vm->root_fiber))
        return RESULT_RAISE_(r.value);
    return korb_fiber_switch_in(c, rep, r.value, 1);
}

/* A stand-in rep for a thread's root stack (no body, permanently running).
 * Registered in fiber_list so its fibobj/storage edges are GC roots. */
static KorbFiberRep *
korb_fiber_root_rep_alloc(CTX *c)
{
    KorbFiber *fb = korb_alloc(c, sizeof(KorbFiber), KORB_OBJ_FIBER);   /* no GC below */
    KorbFiberRep *const rp = calloc(1, sizeof(*rp));
    if (!rp) { fprintf(stderr, "koruby: oom (root fiber rep)\n"); abort(); }
    fb->rep = rp;
    rp->fid = ++c->vm->fiber_serial;
    rp->fibobj = (korb_value)fb;
    rp->transfer = KORB_NIL; rp->tilde = KORB_NIL;
    rp->storage = KORB_NIL;
    rp->tls = KORB_NIL;
    rp->captured_self = KORB_NIL;
    rp->fstate = 1;                                    /* running: never resumable */
    rp->link = c->vm->fiber_list;                      /* rooted via the fibobj edge */
    c->vm->fiber_list = rp;
    return rp;
}

/* Fiber.current — the running fiber, or the current thread's root stand-in
 * (vm->root_fiber follows the running thread: thread ctx_save / ctx_load). */
static RESULT
korb_m_fiber_s_current(CTX *c, korb_value self, korb_slice a)
{
    (void)a;
    const KorbFiberRep *const rep = c->vm->running_fiber;
    if (rep) return RESULT_OK(rep->fibobj);
    /* The main stack has no rep of its own; hand out a stand-in Fiber (built
     * once, kept alive through fiber_list's fibobj edge) so callers still get a
     * Fiber.  It is permanently "running", so #resume reports a double resume
     * exactly as resuming the current fiber does. */
    if (c->vm->root_fiber != NULL) return RESULT_OK(c->vm->root_fiber->fibobj);
    c->vm->root_fiber = korb_fiber_root_rep_alloc(c);
    (void)self;
    return RESULT_OK(c->vm->root_fiber->fibobj);
}

static KorbFiberRep *korb_fiber_cur_rep(CTX *c);
/* COKORUBY-LEGACY(m3): cursor-io */
   /* fwd */
/* Fiber.blocking { |fiber| … } — run the block with the current fiber marked
 * blocking (Fiber.blocking? → 1, current_scheduler → nil), then restore. */
static RESULT
korb_m_fiber_s_blocking_blk(CTX *c, korb_value self, korb_slice a,
                            NODE *block, korb_value *def_env, korb_value *cself)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)self; (void)a;
    if (UNLIKELY(block == NULL))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_LOCALJUMP, 0, "no block given"));
    KorbFiberRep *const rep = (KORB_PUBLISH(c, slots), korb_fiber_cur_rep(c));   /* libc-stable */
    slots[0] = rep->fibobj;
    const uint8_t was = rep->blocking;
    rep->blocking = 1;
    RESULT r = (KORB_PUBLISH(c, slots + 1), korb_block_yield(c, block, def_env, &slots[0], 1, cself));
    rep->blocking = was;
    return r;
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* ---- Fiber storage (fiber-local variables) --------------------------------
 * Each fiber owns a Hash, created on first write.  A new fiber inherits a COPY
 * of its creator's storage the first time it is touched (CRuby semantics), so
 * writes never leak back to the parent. */
static KorbFiberRep *korb_fiber_cur_rep(CTX *c) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    KorbFiberRep *rep = c->vm->running_fiber;
    if (rep == NULL) {                                  /* main stack: materialize the root fiber */
        (void)(KORB_PUBLISH(c, slots), korb_m_fiber_s_current(c, slots[0], KORB_SLICE_MAKE(NULL, 0)));
        rep = c->vm->root_fiber;
    }
    return rep;
}
/* The storage Hash of `rep`, or nil when it has none and none is requested. */
static RESULT korb_fiber_storage_of(CTX *c, KorbFiberRep *rep, bool create) {
    if (rep == NULL) return RESULT_OK(KORB_NIL);
    if (rep->storage == KORB_NIL && create) {
        const RESULT hr = korb_hash_new(c, 4);
        if (UNLIKELY(hr.state != KORB_NORMAL)) return hr;
        rep->storage = hr.value;                        /* rep is libc-stable; the field is a GC root */
    }
    return RESULT_OK(rep->storage);
}
/* A storage Hash must be a non-frozen Hash with Symbol keys (CRuby); `true` (inherit) is accepted here and rejected by Fiber#storage=. */
RESULT korb_fiber_check_storage(CTX *c, korb_value h) {
    if (h == KORB_NIL || h == KORB_TRUE) return RESULT_OK(KORB_NIL);
    if (UNLIKELY(!KORB_HASH_P(h)))
        return korb_raise(c, KORB_E_TYPE, 0, "storage must be a hash");
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)h)->flags & KORB_FL_FROZEN))
        return korb_raise(c, KORB_E_FROZEN, 0, "storage must not be frozen");
    const KorbHash *const hh = VAL2HASH(h);
    for (uint32_t i = 0; i < hh->len; i++)
        if (UNLIKELY(!SYMBOL_P(korb_hash_pairs(hh)[2 * i])))
            return korb_raise(c, KORB_E_TYPE, 0, "wrong argument type %s (expected Symbol)", korb_coerce_name(c, korb_hash_pairs(hh)[2 * i]));
    return RESULT_OK(KORB_NIL);
}
/* Fiber.new(storage: sv) / Fiber#initialize: nil = empty (no inheritance), true = keep the inherited copy, a Hash = its (shallow) copy. */
RESULT korb_fiber_apply_storage(CTX *c, korb_value fib, korb_value sv) {
    korb_value sv_[2];
    sv_[0] = fib;                                     /* park across the dup */
    CHECK(korb_fiber_check_storage(c, sv));
    if (sv == KORB_TRUE) return RESULT_OK(sv_[0]);
    if (sv != KORB_NIL) {
        sv_[1] = sv;                                  /* receiver for #dup (cursor slots+2) */
        const RESULT dr = korb_send(c, sv_[1], korb_intern_lit(c->vm, "dup", 3), 0, 0, NULL);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
        sv = dr.value;
    }
    VAL2FIBER(sv_[0])->rep->storage = sv;
    return RESULT_OK(sv_[0]);
}
/* Fiber.new(blocking:, storage:) takes no other keyword. */
RESULT korb_fiber_check_opts(CTX *c, korb_value opts) {
    const KorbHash *const kh = VAL2HASH(opts);
    for (uint32_t k = 0; k < kh->len; k++) {
        const korb_value kk = korb_hash_pairs(kh)[2 * k];
        if (kk != ID2SYM(korb_intern_lit(c->vm, "storage", 7)) && kk != ID2SYM(korb_intern_lit(c->vm, "blocking", 8)))
            return korb_raise(c, KORB_E_ARGUMENT, 0, "unknown keyword: %s", SYMBOL_P(kk) ? KORB_INSPECT_TMP(c, kk) : korb_type_name(kk));
    }
    return RESULT_OK(KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* Fiber#storage / #storage= */
static RESULT korb_m_fiber_storage(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)a;
    KorbFiberRep *const rep = VAL2FIBER(self)->rep;
    if (UNLIKELY(rep == NULL)) return (KORB_PUBLISH(c, slots), korb_raise_fiber_error(c, "uninitialized fiber"));   /* a dup / clone of a Fiber */
    if (UNLIKELY(rep != (KORB_PUBLISH(c, slots), korb_fiber_cur_rep(c))))      /* only its own fiber may read it (CRuby) */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0,
                          "Fiber storage can only be accessed from the Fiber it belongs to"));
    const RESULT sr = (KORB_PUBLISH(c, slots), korb_fiber_storage_of(c, rep, false));
    if (UNLIKELY(sr.state != KORB_NORMAL) || sr.value == KORB_NIL) return sr;
    slots[0] = sr.value;                                /* a copy, so writes to it leave the fiber's own table alone (CRuby) */
    return korb_send_sp(c, slots + 1, korb_intern_lit(c->vm, "dup", 3), 0, 0);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* Fiber#initialize(blocking:, storage:) { }: on a Fiber.allocate'd (rep NULL) fiber it builds the fiber; a subclass's `super(**k, &b)` reaches
 * it after Fiber.new built the fiber (the first call then only applies the keywords); any later call is "cannot initialize twice" (CRuby's order:
 * keywords, block, twice) */
static RESULT korb_m_fiber_initialize(CTX *c, korb_value self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    uint32_t n = KORB_SLICE_LEN(a);
    korb_value sv = KORB_NIL;
    bool has_sv = false, blocking = false;
    uint32_t si = 0;
    const KorbFiberRep *const rep0 = VAL2FIBER(self)->rep;
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) {   /* positional arguments are ignored (CRuby) */
        const KorbHash *const kh = VAL2HASH(KORB_SLICE_GET(a, n - 1));
        for (uint32_t k = 0; k < kh->len; k++) {
            const korb_value kk = korb_hash_pairs(kh)[2 * k];
            if (kk == ID2SYM(korb_intern_lit(c->vm, "storage", 7))) { sv = korb_hash_pairs(kh)[2 * k + 1]; has_sv = true; si = k; }
            else if (kk == ID2SYM(korb_intern_lit(c->vm, "blocking", 8))) blocking = KORB_TRUTHY(korb_hash_pairs(kh)[2 * k + 1]);
            else
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "unknown keyword: %s", SYMBOL_P(kk) ? KORB_INSPECT_TMP(c, kk) : korb_type_name(kk)));
        }
    }
    if (has_sv) CHECK((KORB_PUBLISH(c, slots), korb_fiber_check_storage(c, sv)));
    if (UNLIKELY(block == NULL && (rep0 == NULL || rep0->init_done)))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "tried to create Proc object without a block"));
    if (UNLIKELY(rep0 != NULL && rep0->init_done)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RUNTIME, 0, "cannot initialize twice"));
    if (rep0 == NULL) {
        CHECK((KORB_PUBLISH(c, slots), korb_fiber_pool_check(c)));
        slots[0] = self;
        if (def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC) slots[1] = KORB_CSELF_VAL(cself);
        else { slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_make_proc(c, block, def_env, KORB_CSELF_VAL(cself), 0))); }
        CHECK((KORB_PUBLISH(c, slots), korb_fiber_fill(c, block, def_env, cself)));
    }
    VAL2FIBER(self)->rep->init_done = 1;
    if (blocking) VAL2FIBER(self)->rep->blocking = 1;
    if (has_sv) {
        sv = korb_hash_pairs(VAL2HASH(KORB_SLICE_GET(a, n - 1)))[2 * si + 1];   /* re-read: a GC since the scan (check / fill) may have moved it */
        slots[1] = sv;
        CHECK((KORB_PUBLISH(c, slots + 1), korb_fiber_apply_storage(c, self, sv)));
    }
    return RESULT_OK(self);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_fiber_storage_set(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value h = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(VAL2FIBER(self)->rep == NULL)) return (KORB_PUBLISH(c, slots), korb_raise_fiber_error(c, "uninitialized fiber"));
    if (UNLIKELY(VAL2FIBER(self)->rep != (KORB_PUBLISH(c, slots), korb_fiber_cur_rep(c))))   /* only its own fiber may set it (CRuby) */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "Fiber storage can only be accessed from the Fiber it belongs to"));
    if (UNLIKELY(h == KORB_TRUE)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "storage must be a hash"));
    slots[0] = h;
    CHECK((KORB_PUBLISH(c, slots + 1), korb_fiber_apply_storage(c, self, h)));
    return RESULT_OK(slots[0]);
}
/* Fiber[key] / Fiber[key] = value — the RUNNING fiber's storage. */
static RESULT korb_fiber_storage_key(CTX *c, korb_value k, korb_value *out) {
    korb_value sv[1];
    if (SYMBOL_P(k)) { *out = k; return RESULT_OK(KORB_TRUE); }
    if (!KORB_STRING_P(k) && korb_responds_to(c, k, korb_intern_lit(c->vm, "to_str", 6))) {
        sv[0] = k;                                   /* #to_str-able key (CRuby coerces) */
        const RESULT sr = korb_send(c, sv[0], korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, sv[0], sr.value, "String", "to_str");
        k = KORB_STRING_P(sr.value) ? sr.value : sv[0];   /* the send may have moved k */
    }
    if (KORB_STRING_P(k)) {
        *out = ID2SYM(korb_intern_enc(c->vm, korb_str_ptr(VAL2STR(k)), VAL2STR(k)->len, KORB_STR_ENC(k)));
        return RESULT_OK(KORB_TRUE);
    }
    char ib[128]; char *b = NULL; size_t bl = 0;
    FILE *ms = open_memstream(&b, &bl);
    if (ms) { korb_fprint_inspect(c, ms, k); fclose(ms); }
    snprintf(ib, sizeof ib, "%s", b ? b : "?"); free(b);
    return korb_raise(c, KORB_E_TYPE, 0, "%s is not a symbol nor a string", ib);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_fiber_s_aref(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)self;
    korb_value key;
    CHECK((KORB_PUBLISH(c, slots), korb_fiber_storage_key(c, KORB_SLICE_GET(a, 0), &key)));
    slots[0] = key;
    KorbFiberRep *const rep = (KORB_PUBLISH(c, slots + 1), korb_fiber_cur_rep(c));
    if (rep == NULL || rep->storage == KORB_NIL) return RESULT_OK(KORB_NIL);
    const int32_t i = korb_hash_find(VAL2HASH(rep->storage), slots[0]);
    return RESULT_OK(i >= 0 ? korb_hash_pairs(VAL2HASH(rep->storage))[2 * i + 1] : KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_fiber_s_aset(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    (void)self;
    korb_value key;
    CHECK((KORB_PUBLISH(c, slots), korb_fiber_storage_key(c, KORB_SLICE_GET(a, 0), &key)));
    slots[0] = key; slots[1] = KORB_SLICE_GET(a, 1);
    KorbFiberRep *const rep = (KORB_PUBLISH(c, slots + 2), korb_fiber_cur_rep(c));
    const RESULT sr = (KORB_PUBLISH(c, slots + 2), korb_fiber_storage_of(c, rep, true));
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    slots[2] = sr.value;
    if (slots[1] == KORB_NIL) {                         /* assigning nil deletes the key (CRuby) */
        KorbHash *const h = VAL2HASH(slots[2]);
        const int32_t di = korb_hash_find(h, slots[0]);
        if (di >= 0) {                                  /* shift the pairs down (no alloc → no GC) */
            void *const it = korb_hash_owner(h); korb_value *const it_d = korb_hash_pairs(h);
            for (uint32_t i = (uint32_t)di; i + 1 < h->len; i++) {
                ARO_STORE(c, it, &it_d[2 * i],     it_d[2 * (i + 1)]);
                ARO_STORE(c, it, &it_d[2 * i + 1], it_d[2 * (i + 1) + 1]);
            }
            h->len--;
            ARO_STORE(c, it, &it_d[2 * h->len], KORB_NIL);
            ARO_STORE(c, it, &it_d[2 * h->len + 1], KORB_NIL);
            KORB_HASH_DROP_INDEX(h);
        }
        rep->storage = slots[2];
        return RESULT_OK(KORB_NIL);
    }
    CHECK((KORB_PUBLISH(c, slots + 3), korb_hash_set(c, slots[2], slots[0], slots[1])));
    rep->storage = slots[2];                            /* re-read: the set may have moved it */
    return RESULT_OK(slots[1]);
}
/* Fiber.blocking? — 1 in a blocking fiber (the root, or one created with
 * blocking: true), false otherwise.  koruby has no scheduler, so the flag is
 * purely what the creator asked for. */
static RESULT korb_m_fiber_s_blocking_p(CTX *c, korb_value self, korb_slice a) {
    (void)self; (void)a;
    const KorbFiberRep *const rep = c->vm->running_fiber;
    return RESULT_OK((rep == NULL || rep->blocking) ? LONG2FIX(1) : KORB_FALSE);
}
static RESULT korb_m_fiber_blocking_p(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    const KorbFiberRep *const rep = VAL2FIBER(self)->rep;
    if (UNLIKELY(rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");
    /* the root fiber has no body: it is always blocking (a finished fiber lost its body too: not that) */
    return RESULT_OK(((rep->body == NULL && rep->fstate != 3) || rep->blocking) ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_fiber_alive(CTX *c, korb_value self, korb_slice a)
{
    (void)a;
    if (UNLIKELY(VAL2FIBER(self)->rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");
    return RESULT_OK(VAL2FIBER(self)->rep->fstate != 3 ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_fiber_s_set_scheduler(CTX *c, korb_value self, korb_slice a)
{
    korb_value sv[3];
    static const char *const required[] = { "block", "unblock", "kernel_sleep", "io_wait", "fiber_interrupt" };
    sv[0] = KORB_SLICE_GET(a, 0);
    if (sv[0] != KORB_NIL) {
        const uint32_t respond_to = korb_intern_lit(c->vm, "respond_to?", 11);
        for (size_t i = 0; i < sizeof required / sizeof required[0]; i++) {
            const char *const name = required[i];
            sv[1] = sv[0];
            sv[2] = ID2SYM(korb_intern(c->vm, name, (uint32_t)strlen(name)));
            const korb_value responds = UNWRAP(korb_send(c, sv[1], respond_to, 0, 1, &sv[2]));
            if (!KORB_TRUTHY(responds))
                return korb_raise(c, KORB_E_ARGUMENT, 0, "Scheduler must implement #%s", name);
        }
    }
    sv[1] = sv[0];
    sv[0] = self;
    return korb_send(c, sv[0], korb_intern_lit(c->vm, "__set_scheduler", 15), 0, 1, &sv[1]);
}

/* Fiber#inspect / #to_s — "#<Fiber:0xADDR file:line (status)>" (CRuby's shape).
 * The location is the block's, which is what CRuby shows. */
static RESULT
korb_m_fiber_to_s(CTX *c, korb_value self, korb_slice a)
{
    (void)a;
    const korb_value fv = self;
    const KorbFiberRep *const rep = VAL2FIBER(fv)->rep;
    if (UNLIKELY(rep == NULL)) return korb_raise_fiber_error(c, "uninitialized fiber");
    static const char *const st[4] = { "created", "resumed", "suspended", "terminated" };
    char loc[256] = "";
    uint32_t fsym = 0, line = 0;
    if (rep->body == NULL && rep->loc_fsym != 0) { fsym = rep->loc_fsym; line = rep->loc_line; }   /* finished: kept by korb_fiber_release */
    if (fsym != 0 || (rep->body != NULL && korb_get_srcloc(c->vm, rep->body, &fsym, &line)))   /* a root fiber has none: no location */
        snprintf(loc, sizeof loc, " %s:%u", korb_sym_name(c->vm, fsym), line);
    char buf[320];
    const bool cur = rep == c->vm->running_fiber || (c->vm->running_fiber == NULL && rep == c->vm->root_fiber);
    const int n = snprintf(buf, sizeof buf, "#<Fiber:0x%016zx%s (%s)>",
                           (size_t)(uintptr_t)rep, loc, (rep->fstate == 1 && !cur) ? "suspended by resuming" : st[rep->fstate & 3]);   /* an ancestor in the resume chain */   /* the rep does not move (the object may) */
    return korb_str_new(c, buf, (uint32_t)(n < 0 ? 0 : (n < (int)sizeof buf ? n : (int)sizeof buf - 1)));
}
/* COKORUBY-LEGACY(m3): left: if (slots > c->slots_ | igh_water = slots,  */


/* Suspend the running fiber `rep`, handing rep->transfer to its resumer; returns
 * what the next resume / transfer brings. */
static RESULT
korb_fiber_suspend(CTX *c, KorbFiberRep *const rep)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    rep->fstate = 2;                                   /* suspended */
    /* Capture the TRUE live stack top, not c->slots_top: the latter is only
     * republished by korb_alloc, so between the fiber's last allocation and this
     * yield it can lag the real cursor (under-scan → live objects collected) or,
     * after a deeper call returned, sit stale-high (over-scan dead slots).  `slots`
     * is this yield frame's cursor — above all of the fiber's live data and below
     * its (unscanned) scratch — the same role c->slots_top plays for the active
     * stack at a korb_alloc-triggered GC. */
    if (slots > c->slots_high_water) c->slots_high_water = slots;   /* hw covers the recorded top */
    rep->vslots_top = slots; rep->vslots_hw = c->slots_high_water;
    rep->vcfunc_link = c->cfunc_link;                  /* travels with this fiber's stack */
    rep->vcarry_base = c->carry_base; rep->vcarry_line_bits = c->carry_line_bits;
    const uint32_t mask_gen = c->vm->sigmask_gen;
    rep->mask_gen = mask_gen;
    if (korb_fctx_on(c->vm)) korb_fctx_switch(&rep->fsp, *(void **)rep->resume_uctx);   /* === out === */
    else {
        if (rep->resumer_mask_gen != mask_gen) korb_signal_park_pending(c->vm);
        swapcontext((ucontext_t *)rep->uctx, (ucontext_t *)rep->resume_uctx);
    }
    korb_sigmask_resume(c->vm, mask_gen);
    /* === resumed: resume() restored c->slots to ours === */
    rep->fstate = 1;
    if (UNLIKELY(rep->killing)) {                      /* Fiber#kill: unwind (ensure blocks run) */
        rep->pending_raise = 0;
        return RESULT_RAISE_(korb_fiber_kill_sentinel(c));
    }
    if (UNLIKELY(rep->pending_raise)) {                /* Fiber#raise delivery point */
        rep->pending_raise = 0;
        return RESULT_RAISE_(rep->transfer);
    }
    return RESULT_OK(rep->transfer);                   /* value from the next resume */
}

/* Fiber.yield([v]) — suspend the running fiber, hand `v` to its resumer. */
static RESULT
korb_m_fiber_yield(CTX *c, korb_value self, korb_slice a)
{
    (void)self;
    KorbFiberRep *const rep = c->vm->running_fiber;
    if (UNLIKELY(rep == NULL))
        return korb_raise_fiber_error(c, "attempt to yield on a not resumed fiber");
    if (UNLIKELY(rep->transferred))                    /* entered by #transfer: no resumer to yield to (CRuby) */
        return korb_raise_fiber_error(c, "attempt to yield on a not resumed fiber");
    rep->transfer = UNWRAP(korb_fiber_pack(c, a, false));   /* several values → an Array */
    return korb_fiber_suspend(c, rep);
}

#include <setjmp.h>
/* ---- cokoruby: the conservative part of the root scan ----------------------------------------------------------
 * Every word of a range is asked to the backend (aro_gc_object_containing); an interior address keeps its object
 * alive (a C local may hold only korb_ary_ptr(a), not a).  Nothing moves, so the visit never rewrites the word. */
void
korb_cons_range(CTX *c, void *ctx, void (*fn)(void *, void **), const void *lo, const void *hi)
{
    for (const uintptr_t *p = (const uintptr_t *)(((uintptr_t)lo + 7u) & ~(uintptr_t)7u); (const void *)p < hi; p++) {
        void *o = aro_gc_object_containing(c, (const void *)*p);
        if (o) fn(ctx, &o);
    }
}

/* ---- KORUBY_GC_TRACE: per collection, how much the conservative scan alone keeps alive (stderr) ----------------
 * Slow on purpose (a heap walk per word that reaches a new object); without the env only korb_cons_range runs. */
#include <unwind.h>
#include <dlfcn.h>
#define KORB_GCT_TOP 3
struct korb_gct {
    size_t reached;                      /* bytes reached so far */
    size_t hits, fresh;                  /* words that name an object / one not reached before */
    struct { size_t bytes, osz; const void *at; } top[KORB_GCT_TOP];
};
struct korb_gct_sum { CTX *c; size_t bytes, objs; };
static void
korb_gct_add(void *arg, void *o)
{
    struct korb_gct_sum *const s = arg;
    if (aro_gc_reached_p(s->c, o)) { s->bytes += aro_gc_size_of(o); s->objs++; }
}
static struct korb_gct_sum
korb_gct_reached(CTX *c)
{
    aro_gc_ephemeron_mark(c, NULL);   /* NULL is no object: this only drains the gray stack */
    struct korb_gct_sum s = {c, 0, 0};
    aro_gc_each_object(c, korb_gct_add, &s);
    return s;
}
static void
korb_gct_range(CTX *c, void *ctx, void (*fn)(void *, void **), const void *lo, const void *hi, struct korb_gct *const t)
{
    for (const uintptr_t *p = (const uintptr_t *)(((uintptr_t)lo + 7u) & ~(uintptr_t)7u); (const void *)p < hi; p++) {
        void *o = aro_gc_object_containing(c, (const void *)*p);
        if (!o) continue;
        t->hits++;
        const bool seen = aro_gc_reached_p(c, o);
        fn(ctx, &o);
        if (seen) continue;
        t->fresh++;
        const size_t now = korb_gct_reached(c).bytes, d = now - t->reached;
        t->reached = now;
        int k = KORB_GCT_TOP;
        while (k > 0 && t->top[k - 1].bytes < d) k--;
        if (k == KORB_GCT_TOP) continue;
        memmove(&t->top[k + 1], &t->top[k], (KORB_GCT_TOP - 1 - k) * sizeof t->top[0]);
        t->top[k].bytes = d; t->top[k].osz = aro_gc_size_of(o); t->top[k].at = p;
    }
}
struct korb_gct_frames { int n; uintptr_t cfa[256], ip[256]; };
static _Unwind_Reason_Code
korb_gct_frame(struct _Unwind_Context *u, void *arg)
{
    struct korb_gct_frames *const f = arg;
    if (f->n == 256) return _URC_END_OF_STACK;
    f->cfa[f->n] = _Unwind_GetCFA(u); f->ip[f->n] = _Unwind_GetIP(u); f->n++;
    return _URC_NO_REASON;
}
/* the function whose frame holds the stack word at a (frame i lies in [cfa[i-1], cfa[i])) */
static void
korb_gct_where(const struct korb_gct_frames *const f, const void *const a, char *const buf, const size_t n)
{
    for (int i = 1; i < f->n; i++) {
        if ((uintptr_t)a >= f->cfa[i - 1] && (uintptr_t)a < f->cfa[i]) {
            Dl_info di;
            if (dladdr((void *)(f->ip[i] - 1), &di) && di.dli_sname)
                snprintf(buf, n, "%s+%#lx#%d", di.dli_sname, (unsigned long)(f->ip[i] - (uintptr_t)di.dli_saddr), i);
            else
                snprintf(buf, n, "%s+%#lx#%d", di.dli_fname ? di.dli_fname : "?", (unsigned long)(f->ip[i] - (uintptr_t)di.dli_fbase), i);
            return;
        }
    }
    if ((uintptr_t)a < f->cfa[0]) { snprintf(buf, n, "regs"); return; }
    /* past the unwound frames (AOT code has no unwind info): name the next return address above a */
    for (const uintptr_t *p = (const uintptr_t *)a + 1; p < (const uintptr_t *)a + 128; p++) {
        Dl_info di;
        if (dladdr((void *)*p, &di) && di.dli_sname && *p - (uintptr_t)di.dli_saddr < 0x10000) {
            snprintf(buf, n, "below:%s+%#lx@+%td", di.dli_sname, (unsigned long)(*p - (uintptr_t)di.dli_saddr), (const char *)p - (const char *)a);
            return;
        }
    }
    snprintf(buf, n, "other");
}

/* the C stack range [lo, hi) that holds sp: the process stack, a fiber's or a green thread's */
static bool
korb_cons_stack_of(const CTX *c, const char *sp, const char **hi)
{
    if (sp >= c->cstack_main_lo && sp < c->cstack_main_hi) { *hi = c->cstack_main_hi; return true; }
    for (const KorbFiberRep *f = c->vm->fiber_list; f; f = f->link) {
        const char *const b = (const char *)f->cstack;
        if (b && sp >= b && sp < b + KORB_FIBER_CSTACK_BYTES) { *hi = b + KORB_FIBER_CSTACK_BYTES; return true; }
    }
    for (const struct korb_thread *t = c->vm->thread_list; t; t = t->next) {
        const char *const b = (const char *)t->cstack;
        if (b && sp >= b && sp < b + KORB_FIBER_CSTACK_BYTES) { *hi = b + KORB_FIBER_CSTACK_BYTES; return true; }
    }
    return false;
}

static void
korb_cons_from(CTX *c, void *ctx, void (*fn)(void *, void **), const void *sp, struct korb_gct *const t)
{
    const char *hi;
    if (sp == NULL) return;
    if (!korb_cons_stack_of(c, (const char *)sp, &hi)) {
        fprintf(stderr, "cokoruby: a saved stack pointer %p is on no known C stack\n", sp);
        abort();
    }
    if (t) korb_gct_range(c, ctx, fn, sp, hi, t);
    else korb_cons_range(c, ctx, fn, sp, hi);
}

/* The running C stack (registers spilled by setjmp into this frame) and every switched-out one: a suspended
 * fiber's rep->fsp, a resumed fiber's resumer (its saved rsp cell is rep->resume_uctx), a switched-out thread's
 * t->fsp.  korb_fctx_switch pushes the callee-saved registers before it saves rsp, so [sp, top) holds them. */
__attribute__((noinline)) void
korb_cons_cstacks(CTX *c, void *ctx, void (*fn)(void *, void **))
{
    jmp_buf jb;
    __builtin_unwind_init();   /* spill every callee-saved register here: glibc's setjmp keeps rbp mangled in jb */
    setjmp(jb);
    struct korb_gct gt, *const t = UNLIKELY(c->vm->gc_trace) ? &gt : NULL;
    struct korb_gct_sum pre = {c, 0, 0};
    if (t) { memset(t, 0, sizeof *t); pre = korb_gct_reached(c); t->reached = pre.bytes; }
    korb_cons_from(c, ctx, fn, &jb, t);
    const size_t main_fresh = t ? t->fresh : 0;
    bool other = false;
    for (const KorbFiberRep *f = c->vm->fiber_list; f; f = f->link) {
        if (f->fstate == 2 && f->fsp) { korb_cons_from(c, ctx, fn, f->fsp, t); other = true; }
        /* a finished fiber still allocates (backtrace, LocalJumpError) before it switches back */
        if ((f->fstate == 1 || f == c->vm->running_fiber) && f->resume_uctx) { korb_cons_from(c, ctx, fn, *(void *const *)f->resume_uctx, t); other = true; }
    }
    for (const struct korb_thread *th = c->vm->thread_list; th; th = th->next)
        if (th != c->vm->cur_thread && th->started && th->state != KORB_TH_DEAD && th->fsp) { korb_cons_from(c, ctx, fn, th->fsp, t); other = true; }
    if (other && !korb_fctx_on(c->vm)) {   /* ucontext keeps the registers in the ucontext_t, not on the stack */
        fprintf(stderr, "cokoruby: the conservative scan needs korb_fctx stack switching (no CET shadow stack)\n");
        abort();
    }
    /* korb_value arrays that live in the CTX (malloc'd, not scanned otherwise) */
    if (t) {
        korb_gct_range(c, ctx, fn, c->hash_outer, c->hash_outer + c->hash_outer_n, t);
        korb_gct_range(c, ctx, fn, c->seteq_pair, c->seteq_pair + c->seteq_n, t);
    }
    else {
        korb_cons_range(c, ctx, fn, c->hash_outer, c->hash_outer + c->hash_outer_n);
        korb_cons_range(c, ctx, fn, c->seteq_pair, c->seteq_pair + c->seteq_n);
    }
    if (t) {
        const struct korb_gct_sum all = korb_gct_reached(c);
        struct korb_gct_frames fr = {0};
        _Unwind_Backtrace(korb_gct_frame, &fr);
        fprintf(stderr, "__KORUBY_GCT__ gc=%zu heap=%zu alloc=%zu precise=%zu/%zu cons=%zu/%zu hits=%zu fresh=%zu/%zu frames=%d",
                aro_gc_count(c) + 1, aro_gc_heap_bytes(c), aro_gc_total_bytes(c), pre.bytes, pre.objs,
                all.bytes - pre.bytes, all.objs - pre.objs, t->hits, main_fresh, t->fresh, fr.n);
        for (int k = 0; k < KORB_GCT_TOP && t->top[k].bytes; k++) {
            char w[160];
            if ((const char *)t->top[k].at >= (const char *)&jb && (const char *)t->top[k].at < c->cstack_main_hi)
                korb_gct_where(&fr, t->top[k].at, w, sizeof w);
            else
                snprintf(w, sizeof w, "elsewhere");
            fprintf(stderr, " top%d=%zu:obj%zu@%s+%td/-%td=%#lx", k, t->top[k].bytes, t->top[k].osz, w,
                    (const char *)t->top[k].at - (const char *)&jb, c->cstack_main_hi - (const char *)t->top[k].at,
                    (unsigned long)*(const uintptr_t *)t->top[k].at);
        }
        fputc('\n', stderr);
    }
}
