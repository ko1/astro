/* koruby — process.c: fork/exec based Process.spawn, Kernel#system,
 * Kernel#` and Process.wait, plus the Process::Status object behind $?.
 * #included into korb_runtime.c's TU.
 *
 * A command is either a single String (run through /bin/sh when it contains
 * shell metacharacters, else split on whitespace and exec'd directly) or an
 * Array of argv strings, matching CRuby's rule.  Supported spawn options:
 * an env Hash before the command, and :in / :out / :err redirections to a
 * filename String, an Integer fd, an IO, [:child, fd] or :close.
 */
#include <sys/wait.h>
#include <sys/resource.h>   /* setrlimit: spawn's rlimit_* and Process.setrlimit */
#include <fcntl.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <grp.h>        /* setgroups(2) */
#include <pwd.h>
#include <sys/syscall.h>


/* ---- signal delivery -------------------------------------------------------
 * koruby delivers signals at interpreter check points rather than from a C
 * handler: a signal it wants to deliver is *blocked*, so it stays pending in
 * the kernel until korb_signal_deliver reaps it with sigtimedwait(2).  With no
 * async handler there is no handler-side global state and no reentrancy
 * hazard; the cost is that delivery waits for the next check point (a blocking
 * operation, Thread.pass, or the kill(2) that raised it).  Policy — ignore /
 * run a Proc / raise SignalException — lives in Signal.__deliver in the prelude.
 *
 * The signal mask survives execve, so every fork site clears it in the child
 * (korb_child_reset_signals) or the child would start with signals blocked. */
/* Nothing is blocked at startup.  A blocked signal waits for the next check
 * point and a pure-CPU loop has none, so blocking up front would make
 * `timeout`, Ctrl-C and `kill` unable to stop a runaway script — a worse bug
 * than the one this delivers.  A signal becomes koruby-delivered when the
 * program asks for it (Signal.trap blocks it, see __signal_block), around a
 * send to our own pid (korb_kill_self), and — for the ones CRuby arms at
 * startup — while the process sleeps in the pump (korb_signal_sleep_begin).
 * Anything else arriving from outside keeps the OS default. */
/* a Float that NUM2LONG truncates (finite, within a long): the spawn / rlimit / test arguments accept it */
static inline bool korb_proc_float_fits(const korb_value v) { return KORB_FLOAT_P(v) && fabs(korb_float_val(v)) < 4.0e18; }
/* NUM2PIDT / NUM2CHR on a non-Fixnum: a long past an int is a RangeError, anything else a failed conversion */
static RESULT korb_proc_int_err(CTX *c, korb_value *slots, const korb_value v) {
    if (KORB_BIGNUM_P(v) && !korb_big_over_long(v)) {
        const char *const s = KORB_INSPECT_TMP(c, v);
        return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %s too %s to convert to 'int'", s, s[0] == '-' ? "small" : "big");
    }
    return korb_raise_no_int(c, slots, v);
}

static void korb_fork_child_threads(struct korb_vm *vm);   /* fwd: every child that goes on running Ruby */
static void korb_timer_start(struct korb_vm *vm);          /* fwd (thread.c): it also watches the signalfd */
static const int korb_sig_deliverable[] = {
    SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGUSR1, SIGUSR2, SIGALRM,
    SIGVTALRM, SIGXCPU, SIGXFSZ, SIGPROF, SIGWINCH, SIGCONT, SIGCHLD, SIGABRT,   /* ABRT: only once trapped (abort(3) unblocks it) */
};

/* Everything koruby is willing to reap.  Reaping is by wait-set, so listing an
 * unblocked signal here is harmless — it can never be pending. */
static void korb_sigset_deliverable(sigset_t *const set) {
    sigemptyset(set);
    for (size_t i = 0; i < sizeof korb_sig_deliverable / sizeof korb_sig_deliverable[0]; i++)
        sigaddset(set, korb_sig_deliverable[i]);
}

static void korb_child_reset_signals(void) {
    sigset_t empty;
    sigemptyset(&empty);
    (void)pthread_sigmask(SIG_SETMASK, &empty, NULL);
    (void)signal(SIGPIPE, SIG_DFL);   /* even under trap("PIPE", "IGNORE"), as CRuby */
}

/* poll(2) is blind to a blocked signal, so the blop pump (thread.c) waits on
 * this fd as well: a signalfd reads as readable exactly while one of its
 * signals is pending.  Nothing ever read(2)s it — korb_signal_reap dequeues
 * with sigtimedwait(2), and that is what clears the readiness.  Without it a
 * `sleep` in a process that trapped TERM would never see the kill(2). */
/* The signalfd itself, above the low numbers so a script's fds don't shift by one.  Made at boot too (a test
 * runner's fd-leak check saw it appear in whichever test first trapped or waited for a child, CRuby's timer fds
 * exist from the start); it only ever reads signals that are blocked. */
static void korb_signal_open_fd(struct korb_vm *vm) {
    if (vm->sigfd >= 0) return;
    sigset_t set;
    korb_sigset_deliverable(&set);
    const int fd = signalfd(-1, &set, SFD_NONBLOCK | SFD_CLOEXEC);
    const int hi = fd >= 0 ? fcntl(fd, F_DUPFD_CLOEXEC, 100) : -1;
    if (hi >= 0) { close(fd); vm->sigfd = hi; }
    else vm->sigfd = fd;
}
static int korb_signal_wait_fd(struct korb_vm *vm) {
    if (vm->sigfd < 0) {
        /* Nothing is blocked until the program traps something, and taking a
           descriptor before then would shift every fd number a script sees. */
        sigset_t blocked;
        if (pthread_sigmask(SIG_BLOCK, NULL, &blocked) != 0) return -1;
        bool any = false;
        for (size_t i = 0; i < sizeof korb_sig_deliverable / sizeof korb_sig_deliverable[0]; i++)
            if (sigismember(&blocked, korb_sig_deliverable[i])) { any = true; break; }
        if (!any) return -1;
        korb_signal_open_fd(vm);
    }
    return vm->sigfd;
}

/* CRuby arms these at startup, so one arriving from outside raises
 * SignalException (Interrupt for INT) — unless inherited as ignored (nohup). */
static const int korb_sig_armed_default[] = { SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGALRM, SIGUSR1, SIGUSR2 };

/* Record the blocked set after changing it (see vm->sigmask). */
static void korb_sigmask_sync(struct korb_vm *vm) {
    (void)pthread_sigmask(SIG_SETMASK, NULL, &vm->sigmask);
    vm->sigmask_gen++;
    /* sticky: a fiber / thread switched out under an older mask can come back blocking one */
    for (size_t i = 0; i < sizeof korb_sig_deliverable / sizeof korb_sig_deliverable[0] && !vm->sig_blocked_any; i++)
        if (sigismember(&vm->sigmask, korb_sig_deliverable[i])) vm->sig_blocked_any = true;
}

static void korb_signal_open_fd(struct korb_vm *vm);   /* fwd */
static void korb_signal_arm_init(struct korb_vm *vm) {
    korb_signal_open_fd(vm);   /* at boot: not a descriptor that appears mid-run */
    korb_sigmask_sync(vm);
    vm->sig_armed = vm->sig_caught = 0;
    for (size_t i = 0; i < sizeof korb_sig_armed_default / sizeof korb_sig_armed_default[0]; i++) {
        const int s = korb_sig_armed_default[i];
        struct sigaction sa;
        if (sigaction(s, NULL, &sa) == 0 && sa.sa_handler == SIG_DFL) vm->sig_armed |= 1u << s;
    }
}

static void korb_sigset_of_bits(sigset_t *const set, uint32_t bits) {
    sigemptyset(set);
    for (int s = 1; bits != 0 && s < 32; s++)
        if (bits & (1u << s)) { sigaddset(set, s); bits &= ~(1u << s); }
}

/* Around the pump's native sleep the armed signals are blocked, so one that
 * arrives lands on the signalfd and is raised instead of killing us.  Outside a
 * sleep they keep the OS default: a CPU-bound loop has no check point, and
 * `timeout` / Ctrl-C must still stop it. */
static bool korb_signal_sleep_begin(struct korb_vm *vm, sigset_t *const old) {
    if (vm->sig_armed == 0) return false;
    sigset_t set;
    korb_sigset_of_bits(&set, vm->sig_armed);
    return pthread_sigmask(SIG_BLOCK, &set, old) == 0;
}

/* Take `sig` off the pending set if it is there (it must be blocked). */
static bool korb_signal_take(int sig) {
    sigset_t one;
    sigemptyset(&one);
    sigaddset(&one, sig);
    const struct timespec zero = { 0, 0 };
    return sigtimedwait(&one, NULL, &zero) == sig;
}

/* One that arrived is reaped into vm->sig_caught before the rest go back to the
 * default: left pending, a context switch restoring an older mask would let it
 * kill us.  Trapped ones were blocked before and stay. */
static void korb_signal_sleep_end(struct korb_vm *vm, const sigset_t *const old) {
    sigset_t un;                                 /* the ones this sleep blocked: armed and not trapped */
    korb_sigset_of_bits(&un, 0);
    for (int s = 1; s < 32; s++)
        if ((vm->sig_armed & (1u << s)) && !sigismember(old, s)) sigaddset(&un, s);
    const struct timespec zero = { 0, 0 };
    int s;
    while ((s = sigtimedwait(&un, NULL, &zero)) > 0)   /* one call when nothing came; right before the unblock */
        if (s < 32) vm->sig_caught |= 1u << s;
    (void)pthread_sigmask(SIG_UNBLOCK, &un, NULL);
}

/* Before switching into a context whose saved signal mask is older than the
 * current one (a trap came since): swapcontext would unblock what the trap
 * blocked, so take anything pending now and deliver it from vm->sig_caught. */
static void korb_signal_park_pending(struct korb_vm *vm) {
    sigset_t set;
    korb_sigset_deliverable(&set);
    const struct timespec zero = { 0, 0 };
    int s;
    while ((s = sigtimedwait(&set, NULL, &zero)) > 0)
        if (s < 32) vm->sig_caught |= 1u << s;
}

/* Reap one pending deliverable signal without blocking; 0 = none pending. */
static int korb_signal_reap(void) {
    sigset_t set;
    korb_sigset_deliverable(&set);
    const struct timespec zero = { 0, 0 };
    siginfo_t info;
    const int s = sigtimedwait(&set, &info, &zero);
    return s > 0 ? s : 0;
}

static int korb_blop_signal_wake(struct korb_vm *vm);   /* fwd (thread.c) */
RESULT korb_signal_deliver(CTX *c, korb_value *slots);   /* fwd (defined just below korb_kill_self) */

/* __signal_block(signo, flag) — add/remove one signal from the blocked (i.e.
 * koruby-delivered) set.  Signal.trap uses it to take over INT/QUIT. */
static RESULT korb_m_signal_block(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int sig = korb_signo_of(c, KORB_SLICE_GET(a, 0));
    if (sig <= 0 || sig == SIGKILL || sig == SIGSTOP) return RESULT_OK(KORB_FALSE);
    const bool on = KORB_SLICE_LEN(a) < 2 || KORB_TRUTHY(KORB_SLICE_GET(a, 1));
    sigset_t one;
    sigemptyset(&one);
    sigaddset(&one, sig);
    (void)pthread_sigmask(on ? SIG_BLOCK : SIG_UNBLOCK, &one, NULL);
    if (sig < 32 && !on) c->vm->sig_armed &= ~(1u << sig);   /* IGNORE / SYSTEM_DEFAULT: the OS decides now */
    korb_sigmask_sync(c->vm);
    if (on && korb_signal_wait_fd(c->vm) >= 0) korb_timer_start(c->vm);   /* a computing program has no other check point */
    (void)slots;
    return RESULT_OK(on ? KORB_TRUE : KORB_FALSE);
}

/* Process.kill to our own pid.  The signal is blocked across the send so it
 * lands as *pending* and is reaped here, instead of taking its default action
 * — that is what makes `Process.kill(:TERM, Process.pid)` raise SignalException
 * the way CRuby's handler-based delivery does.  The previous mask is restored,
 * so a signal the program trapped stays blocked and one it did not goes back to
 * its default disposition for anything arriving from outside. */
static RESULT korb_kill_self(CTX *c, korb_value *slots, int sig) {
    if (sig == 0 || sig == SIGKILL || sig == SIGSTOP) {          /* cannot be blocked/deferred */
        if (kill(getpid(), sig) != 0) return korb_raise_errno(c, slots, errno, "kill", "");
        return RESULT_OK(KORB_NIL);
    }
    sigset_t one, old;
    if (sig == SIGABRT) {                                        /* untrapped (not blocked): the crash report, as CRuby */
        (void)pthread_sigmask(SIG_BLOCK, NULL, &old);
        if (!sigismember(&old, SIGABRT)) {
            if (kill(getpid(), sig) != 0) return korb_raise_errno(c, slots, errno, "kill", "");
            return RESULT_OK(KORB_NIL);
        }
    }
    sigemptyset(&one);
    sigaddset(&one, sig);
    (void)pthread_sigmask(SIG_BLOCK, &one, &old);
    if ((c->vm->cur_thread != NULL && c->vm->cur_thread != c->vm->main_thread) || c->vm->sig_in_trap) {
        /* for the main thread to deliver at its next check point (after the running trap) */
        const int r = kill(getpid(), sig);
        const int e = errno;
        if (r == 0 && korb_signal_take(sig) && sig < 32) {
            c->vm->sig_caught |= 1u << sig;
            (void)korb_blop_signal_wake(c->vm);
        }
        (void)pthread_sigmask(SIG_SETMASK, &old, NULL);
        if (r != 0) return korb_raise_errno(c, slots, e, "kill", "");
        return RESULT_OK(KORB_NIL);
    }
    const int r = kill(getpid(), sig);
    const int e = errno;
    c->vm->sig_reap_force = true;
    RESULT d = (r == 0) ? korb_signal_deliver(c, slots) : RESULT_OK(KORB_NIL);
    c->vm->sig_reap_force = false;
    (void)pthread_sigmask(SIG_SETMASK, &old, NULL);               /* restore before propagating a raise */
    if (r != 0) return korb_raise_errno(c, slots, e, "kill", "");
    return d;
}

/* Interpreter check point: hand one pending signal to Signal.__deliver, which
 * runs the trap handler or raises.  RESULT_OK(nil) when nothing was pending. */
RESULT korb_signal_deliver(CTX *c, korb_value *slots) {
    /* CRuby runs traps and raises on the main thread only; others leave it pending */
    if (c->vm->cur_thread != NULL && c->vm->cur_thread != c->vm->main_thread) return RESULT_OK(KORB_NIL);
    if (c->vm->sig_in_trap) return RESULT_OK(KORB_NIL);   /* still pending: the timer flags it again */
    int sig = 0;
    if (UNLIKELY(c->vm->sig_caught != 0)) {
        sig = __builtin_ctz(c->vm->sig_caught);
        c->vm->sig_caught &= ~(1u << sig);
    } else if (c->vm->sig_blocked_any || c->vm->sig_reap_force) {
        sig = korb_signal_reap();   /* nothing blocked = nothing can be pending: no sigtimedwait per check point */
    }
    if (LIKELY(sig == 0)) return RESULT_OK(KORB_NIL);
    struct sigaction sa;   /* Linux queues an ignored signal while it is blocked (nohup's HUP to $$) */
    if (sigaction(sig, NULL, &sa) == 0 && sa.sa_handler == SIG_IGN) return RESULT_OK(KORB_NIL);
    const korb_value sigmod = korb_const_get(c->vm, korb_intern_lit(c->vm, "Signal", 6));
    if (UNLIKELY(!KORB_CLASS_P(sigmod))) return RESULT_OK(KORB_NIL);   /* prelude not up yet */
    slots[0] = sigmod;
    slots[1] = LONG2FIX(sig);
    struct korb_thread *const cur = c->vm->cur_thread;
    const uint8_t was = cur ? cur->sig_delivering : 0;
    if (cur) cur->sig_delivering = 1;
    c->vm->sig_in_trap = true;
    const RESULT r = korb_send(c, slots + 2, korb_intern_lit(c->vm, "__deliver", 9), 0, 1);
    c->vm->sig_in_trap = false;
    if (cur) cur->sig_delivering = was;
    if (c->vm->sig_caught != 0) __atomic_or_fetch(&c->interrupt_flag, KORB_INT_TRAP, __ATOMIC_RELAXED);   /* one taken meanwhile */
    return r;
}

/* One parsed redirection: the child's fd `from` becomes `to` (an fd) or is
 * opened from `path`. */
struct korb_redir {
    int from;
    int to;                 /* -1 = use path, -2 = close */
    char path[512];
    int  oflags;
    bool child;             /* [:child, fd]: `to` is the child's fd after the other redirects */
    bool shared;            /* [:out, :err] => x: the rest take the first one's fd */
    int  perm;              /* open(2)'s mode for a path */
};

struct korb_spawn_plan {
    char  chdir[512];
    bool  close_others;
    char **argv;                            /* heap, NULL-terminated; freed by korb_spawn_plan_free */
    uint32_t argc, argv_cap;
    char  *argbuf;
    size_t argbuf_len, argbuf_cap;
    bool  use_shell;
    char **envp;                            /* heap, NULL-terminated, each entry malloc'd "K=V" (no count / size limit, as in CRuby) */
    uint32_t envc, env_cap;
    bool  have_env;
    bool  unsetenv_others;                  /* start the child from an empty environment */
    char **unsetv;                          /* names to remove (a nil value in the env Hash), malloc'd */
    uint32_t nunset, unset_cap;
    struct korb_redir redir[32];
    uint32_t nredir;
    int   pgroup;                           /* setpgid(0, pgroup) in the child; -1 = inherit */
    int   umask_val;                        /* umask() in the child; -1 = keep ours */
    long  uid, gid;                         /* uid: / gid: — set in the child; -1 = keep ours */
    struct { int res; rlim_t cur, max; } rlim[16];   /* rlimit_<name>: setrlimit in the child */
    uint32_t nrlim;
    char  exec_path[512];                   /* [cmdname, argv0] form; empty = argv[0] */
    bool  exception;                        /* Kernel#system's exception: true */
};

/* Copy `s` into the plan's argument arena and record it as the next argv slot. */
/* CRuby rejects an argument containing a NUL before it ever reaches execve. */
static bool korb_spawn_arg_has_nul(const char *s, uint32_t n) { return memchr(s, '\0', n) != NULL; }

/* No length limit of our own: an over-long command fails in execve with E2BIG, as in CRuby. */
static bool korb_spawn_push_arg(struct korb_spawn_plan *p, const char *s, uint32_t n) {
    if (p->argc + 2 > p->argv_cap) {
        const uint32_t cap = p->argv_cap ? p->argv_cap * 2 : 16;
        char **const nv = realloc(p->argv, sizeof(char *) * cap);
        if (nv == NULL) return false;
        p->argv = nv; p->argv_cap = cap;
    }
    if (p->argbuf_len + n + 1 > p->argbuf_cap) {
        size_t cap = p->argbuf_cap ? p->argbuf_cap * 2 : 1024;
        while (cap < p->argbuf_len + n + 1) cap *= 2;
        char *const nb = malloc(cap);
        if (nb == NULL) return false;
        if (p->argbuf_len) memcpy(nb, p->argbuf, p->argbuf_len);
        for (uint32_t i = 0; i < p->argc; i++) p->argv[i] = nb + (p->argv[i] - p->argbuf);
        free(p->argbuf);
        p->argbuf = nb; p->argbuf_cap = cap;
    }
    char *const dst = p->argbuf + p->argbuf_len;
    memcpy(dst, s, n); dst[n] = '\0';
    p->argbuf_len += n + 1;
    p->argv[p->argc++] = dst;
    p->argv[p->argc] = NULL;
    return true;
}

static void korb_spawn_plan_free(struct korb_spawn_plan *const p) {
    free(p->argv);
    free(p->argbuf);
    for (uint32_t i = 0; i < p->envc; i++) free(p->envp[i]);
    free(p->envp);
    for (uint32_t i = 0; i < p->nunset; i++) free(p->unsetv[i]);
    free(p->unsetv);
}
#define KORB_SPAWN_PLAN __attribute__((cleanup(korb_spawn_plan_free))) struct korb_spawn_plan

static bool korb_spawn_push_env(struct korb_spawn_plan *p, const char *k, uint32_t kn,
                                const char *v, uint32_t vn) {
    if (p->envc + 2 > p->env_cap) {
        const uint32_t cap = p->env_cap ? p->env_cap * 2 : 16;
        char **const ne = realloc(p->envp, sizeof(char *) * cap);
        if (ne == NULL) return false;
        p->envp = ne; p->env_cap = cap;
    }
    char *const dst = malloc((size_t)kn + vn + 2);
    if (dst == NULL) return false;
    memcpy(dst, k, kn); dst[kn] = '=';
    memcpy(dst + kn + 1, v, vn); dst[kn + 1 + vn] = '\0';
    p->envp[p->envc++] = dst;
    p->envp[p->envc] = NULL;
    return true;
}

/* Record a name the child should drop from its environment (`{"FOO" => nil}`). */
static bool korb_spawn_push_unset(struct korb_spawn_plan *p, const char *k, uint32_t kn) {
    if (p->nunset + 1 > p->unset_cap) {
        const uint32_t cap = p->unset_cap ? p->unset_cap * 2 : 16;
        char **const nu = realloc(p->unsetv, sizeof(char *) * cap);
        if (nu == NULL) return false;
        p->unsetv = nu; p->unset_cap = cap;
    }
    char *const dst = malloc((size_t)kn + 1);
    if (dst == NULL) return false;
    memcpy(dst, k, kn); dst[kn] = '\0';
    p->unsetv[p->nunset++] = dst;
    return true;
}

/* CRuby runs a single-String command through the shell only when it contains a
 * metacharacter; otherwise it splits and execs directly. */
static bool korb_cmd_needs_shell(const char *s, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        if (s[i] != '\0' && strchr("*?{}[]<>()~&|\\$;'`\"\n#", s[i]) != NULL) return true;
    uint32_t b = 0;                                   /* the command word, past leading blanks */
    while (b < n && (s[b] == ' ' || s[b] == '\t')) b++;
    uint32_t w = b;
    while (w < n && s[w] != ' ' && s[w] != '\t') w++;
    if (memchr(s + b, '=', w - b) != NULL) return true;   /* `VAR=v cmd`: an assignment only sh understands */
    if (memchr(s + b, '/', w - b) != NULL) return false;
    /* a shell built-in as the command word is no file to exec, so CRuby keeps a
       table of them and hands those to the shell too */
    static const char *const builtins[] = {           /* CRuby's posix_sh_cmds */
        "!", ".", ":", "break", "case", "continue", "do", "done", "elif", "else", "esac",
        "eval", "exec", "exit", "export", "fi", "for", "if", "in", "readonly", "return",
        "set", "shift", "then", "times", "trap", "unset", "until", "while", NULL };
    for (uint32_t i = 0; builtins[i] != NULL; i++)
        if (strlen(builtins[i]) == w - b && memcmp(s + b, builtins[i], w - b) == 0) return true;
    return false;
}

/* Split a shell-free command string on whitespace into argv. */
static bool korb_spawn_split(struct korb_spawn_plan *p, const char *s, uint32_t n) {
    uint32_t i = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
        if (i >= n) break;
        const uint32_t start = i;
        while (i < n && s[i] != ' ' && s[i] != '\t') i++;
        if (!korb_spawn_push_arg(p, s + start, i - start)) return false;
    }
    return p->argc > 0;
}

/* :in / :out / :err (or an Integer fd) → the child fd it names. */
static int korb_redir_key_fd(CTX *c, korb_value k) {
    if (FIXNUM_P(k)) return (int)FIX2LONG(k);
    if (SYMBOL_P(k)) {
        const uint32_t id = (uint32_t)SYM2ID(k);
        if (id == korb_intern_lit(c->vm, "in", 2))  return 0;
        if (id == korb_intern_lit(c->vm, "out", 3)) return 1;
        if (id == korb_intern_lit(c->vm, "err", 3)) return 2;
    }
    if (KORB_OBJECT_P(k) && korb_io_open_p(korb_io_rep(c, k))) return korb_io_rep(c, k)->fd;   /* [STDOUT, STDERR] => … */
    return -1;
}

/* Record one redirection target.  Returns false for a form CRuby rejects (ArgumentError). */
static bool korb_redir_value(CTX *c, struct korb_spawn_plan *p, int from, korb_value v) {
    if (p->nredir >= sizeof p->redir / sizeof p->redir[0]) return false;
    struct korb_redir *r = &p->redir[p->nredir];
    r->from = from; r->to = -1; r->path[0] = '\0'; r->oflags = 0; r->child = false; r->shared = false; r->perm = 0644;
    if (FIXNUM_P(v)) {
        if (UNLIKELY(FIX2LONG(v) > INT_MAX || FIX2LONG(v) < INT_MIN)) return false;   /* korb_redir_fail raises the RangeError */
        r->to = (int)FIX2LONG(v); p->nredir++; return true;
    }
    if (SYMBOL_P(v)) {
        const uint32_t id = (uint32_t)SYM2ID(v);
        if (id == korb_intern_lit(c->vm, "close", 5)) { r->to = -2; p->nredir++; return true; }
        if (id == korb_intern_lit(c->vm, "in", 2))  { r->to = 0; p->nredir++; return true; }
        if (id == korb_intern_lit(c->vm, "out", 3)) { r->to = 1; p->nredir++; return true; }
        if (id == korb_intern_lit(c->vm, "err", 3)) { r->to = 2; p->nredir++; return true; }
        return false;
    }
    if (KORB_STRING_P(v)) {
        uint32_t n; const char *s = korb_str_cstr_len(v, &n);
        if (n >= sizeof r->path) return false;
        memcpy(r->path, s, n); r->path[n] = '\0';
        r->oflags = (from == 1 || from == 2) ? (O_WRONLY | O_CREAT | O_TRUNC) : O_RDONLY;   /* CRuby: other fds read */
        p->nredir++;
        return true;
    }
    if (KORB_ARRAY_P(v)) {                       /* [:child, fd] or [path, mode] */
        const KorbArray *ar = VAL2ARY(v);
        if (ar->len == 0) return false;
        const korb_value first = korb_ary_ptr(ar)[0];
        if (SYMBOL_P(first) && (uint32_t)SYM2ID(first) == korb_intern_lit(c->vm, "child", 5)) {
            if (ar->len < 2) return false;
            const korb_value tv = korb_ary_ptr(ar)[1];
            if (FIXNUM_P(tv)) {
                if (UNLIKELY(FIX2LONG(tv) < 0 || FIX2LONG(tv) > INT_MAX)) return false;   /* korb_redir_fail: negative / RangeError */
                r->to = (int)FIX2LONG(tv);
            }
            else if (SYMBOL_P(tv)) {                 /* [:child, :out] — the standard streams by name */
                const uint32_t tid = (uint32_t)SYM2ID(tv);
                if      (tid == korb_intern_lit(c->vm, "in", 2))  r->to = 0;
                else if (tid == korb_intern_lit(c->vm, "out", 3)) r->to = 1;
                else if (tid == korb_intern_lit(c->vm, "err", 3)) r->to = 2;
                else return false;
            } else if (KORB_OBJECT_P(tv) && korb_io_open_p(korb_io_rep(c, tv))) {
                r->to = korb_io_rep(c, tv)->fd;                /* [:child, STDOUT] */
            } else return false;
            r->child = true;
            p->nredir++;
            return true;
        }
        if (KORB_STRING_P(first)) {
            uint32_t n; const char *s = korb_str_cstr_len(first, &n);
            if (n >= sizeof r->path) return false;
            memcpy(r->path, s, n); r->path[n] = '\0';
            r->oflags = O_RDONLY;                              /* [path] without a mode reads, whatever the fd */
            if (ar->len >= 2 && KORB_STRING_P(korb_ary_ptr(ar)[1])) {
                uint32_t ml; const char *m = korb_str_cstr_len(korb_ary_ptr(ar)[1], &ml);
                if (ml > 0 && m[0] == 'a') r->oflags = O_WRONLY | O_CREAT | O_APPEND;
                else if (ml > 0 && m[0] == 'r') r->oflags = O_RDONLY;
                else if (ml > 0 && m[0] == 'w') r->oflags = O_WRONLY | O_CREAT | O_TRUNC;
                if (ml > 1 && memchr(m, '+', ml) != NULL) r->oflags = (r->oflags & ~(O_RDONLY | O_WRONLY)) | O_RDWR;
            } else if (ar->len >= 2 && FIXNUM_P(korb_ary_ptr(ar)[1])) {
                r->oflags = (int)FIX2LONG(korb_ary_ptr(ar)[1]);      /* File::WRONLY|File::APPEND… */
            }
            if (ar->len >= 3 && FIXNUM_P(korb_ary_ptr(ar)[2])) r->perm = (int)FIX2LONG(korb_ary_ptr(ar)[2]);
            p->nredir++;
            return true;
        }
        return false;
    }
    /* an IO → its descriptor */
    if (KORB_OBJECT_P(v)) {
        const KorbIORep *const rep = korb_io_rep(c, v);
        if (korb_io_open_p(rep)) { r->to = rep->fd; p->nredir++; return true; }
    }
    return false;
}

/* an Integer fd that does not fit an int (FIX2INT's RangeError) or is negative */
static RESULT korb_redir_fd_range_fail(CTX *c, korb_value *slots, const long kk) {
    if (kk > INT_MAX) return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", kk);
    if (kk < INT_MIN) return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too small to convert to 'int'", kk);
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative file descriptor");
}

/* CRuby's check_exec_redirect picks the error by the value's kind: a Symbol names itself, a closed IO is an IOError,
 * an Array's path goes through FilePathValue, [:child, x] checks x as an fd.  slots[0..1] are live; slots + 2 is scratch. */
static RESULT korb_redir_fail(CTX *c, korb_value *slots, const korb_value v) {
    if (SYMBOL_P(v)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec redirect symbol: %s", korb_sym_name(c->vm, SYM2ID(v)));
    if (FIXNUM_P(v)) return korb_redir_fd_range_fail(c, slots, FIX2LONG(v));
    if (KORB_OBJECT_P(v) && !KORB_STRING_P(v) && !KORB_ARRAY_P(v)) {
        const KorbIORep *const rep = korb_io_rep(c, v);
        if (rep != NULL && !korb_io_open_p(rep)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    } else if (KORB_ARRAY_P(v)) {
        const KorbArray *const ar = VAL2ARY(v);
        const korb_value first = ar->len > 0 ? korb_ary_ptr(ar)[0] : KORB_NIL;
        if (ar->len == 2 && SYMBOL_P(first) && (uint32_t)SYM2ID(first) == korb_intern_lit(c->vm, "child", 5)) {
            const korb_value tv = korb_ary_ptr(ar)[1];
            if (FIXNUM_P(tv)) return korb_redir_fd_range_fail(c, slots, FIX2LONG(tv));
            if (KORB_OBJECT_P(tv) && !KORB_STRING_P(tv) && !KORB_ARRAY_P(tv)) {
                const KorbIORep *const rep = korb_io_rep(c, tv);
                if (rep != NULL && !korb_io_open_p(rep)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
            }
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec redirect");
        }
        if (!KORB_STRING_P(first)) {
            korb_value pv = first;
            const RESULT pr = korb_file_path_arg(c, slots + 2, &pv);
            if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
        }
    }
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec redirect action");
}

/* a descriptor key that is not usable: CRuby's FIX2INT / check_exec_redirect_fd errors, else the generic "wrong exec option" */
static RESULT korb_redir_key_fail(CTX *c, korb_value *slots, const korb_value k) {
    if (FIXNUM_P(k)) {
        return korb_redir_fd_range_fail(c, slots, FIX2LONG(k));
    }
    if (KORB_OBJECT_P(k) && !KORB_STRING_P(k) && !KORB_ARRAY_P(k)) {
        const KorbIORep *const rep = korb_io_rep(c, k);
        if (rep != NULL && !korb_io_open_p(rep)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    }
    if (SYMBOL_P(k)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec option symbol: %s", korb_sym_name(c->vm, SYM2ID(k)));
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec option: %s",
                      k == KORB_NIL ? "NilClass" : k == KORB_TRUE ? "TrueClass" : k == KORB_FALSE ? "FalseClass" : korb_coerce_name(c, k));
}

/* [path, "mode"] redirect value: a mode CRuby's rb_io_modestr_fmode rejects raises here, before anything is forked */
static RESULT korb_redir_mode_check(CTX *c, korb_value *slots, const korb_value v) {
    if (!KORB_ARRAY_P(v) || VAL2ARY(v)->len < 2 || !KORB_STRING_P(korb_ary_ptr(VAL2ARY(v))[0]) || !KORB_STRING_P(korb_ary_ptr(VAL2ARY(v))[1])) return RESULT_OK(KORB_NIL);
    uint32_t ml; const char *const m = korb_str_cstr_len(korb_ary_ptr(VAL2ARY(v))[1], &ml);
    bool ok = ml > 0 && (m[0] == 'r' || m[0] == 'w' || m[0] == 'a');
    for (uint32_t i = 1; ok && i < ml && m[i] != ':'; i++)
        ok = m[i] == '+' || m[i] == 'b' || m[i] == 't' || (m[i] == 'x' && m[0] == 'w');
    if (UNLIKELY(!ok)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode %.*s", (int)ml, m);
    return RESULT_OK(KORB_NIL);
}

/* CRuby opens a redirect's file in the parent: a missing file / directory is the caller's Errno, not a silent failure of the child. */
static RESULT korb_redir_probe_open(CTX *c, korb_value *slots, const struct korb_spawn_plan *const p) {
    for (uint32_t i = 0; i < p->nredir; i++) {
        if (p->redir[i].path[0] == '\0') continue;
        const char *const path = p->redir[i].path;
        const int acc = p->redir[i].oflags & O_ACCMODE;
        struct stat sb;
        if (stat(path, &sb) == 0 && S_ISDIR(sb.st_mode) && acc != O_RDONLY) return korb_raise_errno(c, slots, EISDIR, NULL, path);
        if (access(path, F_OK) == 0) {            /* never open it here: a FIFO would block until the child's side */
            if (access(path, acc == O_RDONLY ? R_OK : acc == O_WRONLY ? W_OK : (R_OK | W_OK)) != 0) { const int e = errno; return korb_raise_errno(c, slots, e, NULL, path); }
        } else if (errno == ENOENT && (p->redir[i].oflags & O_CREAT)) {
            const int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, p->redir[i].perm);
            if (fd < 0) { const int e = errno; return korb_raise_errno(c, slots, e, NULL, path); }
            close(fd);
        } else {
            const int e = errno; return korb_raise_errno(c, slots, e, NULL, path);
        }
    }
    return RESULT_OK(KORB_NIL);
}

/* Convert one command argument to a String with #to_str, in place at s[0].
 * s[1] and s+2 are the helper's scratch. */
static RESULT korb_spawn_to_str(CTX *c, korb_value *s) {
    if (KORB_STRING_P(s[0])) return RESULT_OK(s[0]);
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    if (UNLIKELY(!KORB_OBJECT_P(s[0]) || !korb_responds_to(c, s[0], to_str)))
        return korb_raise(c, s, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, s[0]));
    s[1] = s[0];
    const RESULT r = korb_send(c, s + 2, to_str, 0, 0);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, s + 2, (s + 2)[-1], r.value, "String", "to_str");   /* StringValue: nil too */
    s[0] = r.value;
    return RESULT_OK(s[0]);
}

/* Build a spawn plan from the Ruby argument list.  Returns a raised RESULT on a
 * type error; `*ok` is false when the arguments are not a command at all. */
static RESULT korb_spawn_plan_build_x(CTX *c, korb_value *slots, korb_slice a, struct korb_spawn_plan *p, bool argv_form, bool allow_exc, bool popen);
static RESULT korb_spawn_plan_build(CTX *c, korb_value *slots, korb_slice a, struct korb_spawn_plan *p, const bool allow_exc) {
    return korb_spawn_plan_build_x(c, slots, a, p, false, allow_exc, false);
}
/* argv_form: IO.popen's Array command — even a lone String is the program, never a shell line. */
/* NUM2UINT for the umask: option (rb_num2uint): a Float truncates, #to_int is asked, out of range is a RangeError */
static RESULT
korb_spawn_num2uint(CTX *c, korb_value *slots, korb_value v, unsigned int *out)
{
    if (KORB_FLOAT_P(v)) {
        const double d = korb_float_val(v);
        if (isnan(d)) return korb_raise(c, slots, KORB_E_RANGE, 0, "float NaN out of range of integer");
        if (isinf(d)) return korb_raise(c, slots, KORB_E_RANGE, 0, "float %sInf out of range of integer", d < 0 ? "-" : "");
        if (d >= 9223372036854775808.0 || d < -9223372036854775808.0) {
            char fb[32]; snprintf(fb, sizeof fb, "%-.10g", d);
            return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", fb);
        }
        v = LONG2FIX((long)d);
    }
    if (!FIXNUM_P(v) && !KORB_BIGNUM_P(v)) {
        if (v == KORB_NIL || !korb_responds_to(c, v, korb_intern_lit(c->vm, "to_int", 6)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, v));
        korb_value t = v;
        const char *const tn = korb_coerce_name(c, v);   /* before #to_int can move it */
        CHECK(korb_coerce_to_int_pub(c, slots, &t));
        if (!FIXNUM_P(t) && !KORB_BIGNUM_P(t)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", tn);
        v = t;
    }
    if (KORB_BIGNUM_P(v)) {
        korb_mp_srcptr z = VAL2BIG(v)->z;
        if (korb_mp_sgn(z) < 0 && korb_mp_sizeinbase(z, 2) <= 64) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum out of range of unsigned long");   /* big2ulong: one word → "out of range", longer → "too big" */
        if (korb_mp_sgn(z) < 0 || !korb_mp_fits_ulong_p(z)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
        return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %lu too big to convert to 'unsigned int'", (unsigned long)korb_mp_get_ui(z));
    }
    const long l = FIX2LONG(v);
    if (l > (long)UINT_MAX) return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too big to convert to 'unsigned int'", l);
    if (l < (long)INT_MIN) return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too small to convert to 'unsigned int'", l);
    *out = (unsigned int)l;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_spawn_plan_build_x(CTX *c, korb_value *slots, korb_slice a, struct korb_spawn_plan *p, const bool argv_form, const bool allow_exc, const bool popen) {
    korb_spawn_plan_free(p);
    memset(p, 0, sizeof *p);
    p->pgroup = -1;
    p->umask_val = -1;
    p->uid = p->gid = -1;
    uint32_t lo = 0, hi = KORB_SLICE_LEN(a);
    /* a leading Hash (or anything with #to_hash) is the environment */
    if (hi > 0 && !KORB_HASH_P(KORB_SLICE_GET(a, 0)) && KORB_OBJECT_P(KORB_SLICE_GET(a, 0)) &&
        korb_responds_to(c, KORB_SLICE_GET(a, 0), korb_intern_lit(c->vm, "to_hash", 7))) {
        slots[0] = KORB_SLICE_GET(a, 0);
        const RESULT hr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_hash", 7), 0, 0);
        if (UNLIKELY(hr.state != KORB_NORMAL)) return hr;
        if (KORB_HASH_P(hr.value)) KORB_REF_SET(KORB_SLICE_REF(a, 0), hr.value);
    }
    if (hi > 0 && KORB_HASH_P(KORB_SLICE_GET(a, 0)) && !(hi == 1 && korb_kwargs_hash_p(KORB_SLICE_GET(a, 0)))) {   /* leading env Hash (a lone keywords Hash is the options) */
        slots[0] = KORB_SLICE_GET(a, 0);                        /* park: #to_str below dispatches */
        const uint32_t n = VAL2HASH(slots[0])->len;
        for (uint32_t i = 0; i < n; i++) {
            slots[1] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i];
            slots[2] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i + 1];
            for (uint32_t w = 1; w <= 2; w++) {                  /* keys and values take #to_str */
                if (KORB_STRING_P(slots[w]) || (w == 2 && slots[2] == KORB_NIL)) continue;
                if (!KORB_OBJECT_P(slots[w]) || !korb_responds_to(c, slots[w], korb_intern_lit(c->vm, "to_str", 6)))
                    return korb_raise(c, slots + 3, KORB_E_TYPE, 0, "no implicit conversion of %s into String",
                                      korb_coerce_name(c, slots[w]));
                slots[3] = slots[w];                            /* receiver sits just below the cursor */
                const RESULT sr = korb_send(c, slots + 4, korb_intern_lit(c->vm, "to_str", 6), 0, 0);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 4, (slots + 4)[-1], sr.value, "String", "to_str");   /* nil too */
                slots[w] = sr.value;
            }
            uint32_t kn; const char *ks = korb_str_cstr_len(slots[1], &kn);
            if (UNLIKELY(memchr(ks, '\0', kn) != NULL))
                return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "string contains null byte");
            if (UNLIKELY(memchr(ks, '=', kn) != NULL))
                return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "environment name contains a equal : %.*s", (int)kn, ks);
            if (slots[2] == KORB_NIL) { if (!korb_spawn_push_unset(p, ks, kn)) break; continue; }
            uint32_t vn; const char *vs = korb_str_cstr_len(slots[2], &vn);
            if (UNLIKELY(memchr(vs, '\0', vn) != NULL))
                return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "string contains null byte");
            ks = korb_str_cstr_len(slots[1], &kn);                /* re-read: the value coercion may have moved it */
            if (!korb_spawn_push_env(p, ks, kn, vs, vn)) break;
        }
        p->have_env = true;
        lo = 1;
    }
    if (hi > lo && KORB_HASH_P(KORB_SLICE_GET(a, hi - 1))) {    /* trailing options Hash */
        const uint32_t chdir_id = korb_intern_lit(c->vm, "chdir", 5);
        const uint32_t close_others_id = korb_intern_lit(c->vm, "close_others", 12);
        const uint32_t unsetenv_id = korb_intern_lit(c->vm, "unsetenv_others", 15);
        const uint32_t pgroup_id = korb_intern_lit(c->vm, "pgroup", 6);
        const uint32_t umask_id = korb_intern_lit(c->vm, "umask", 5);
        const uint32_t exception_id = korb_intern_lit(c->vm, "exception", 9);
        for (uint32_t i = 0; ; i++) {
            /* #to_path / #to_io below can move the Hash, so re-read the pair
               through the scanned argument slice on every round */
            const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, hi - 1));
            if (i >= h->len) break;
            slots[0] = korb_hash_pairs(h)[2 * i];         /* key   (parked) */
            slots[1] = korb_hash_pairs(h)[2 * i + 1];     /* value (parked) */
            korb_value k = slots[0];
            korb_value v = slots[1];
            if (SYMBOL_P(k) && UNLIKELY(strlen(korb_sym_name(c->vm, SYM2ID(k))) != c->vm->sym_lens[SYM2ID(k)])) {
                char nm[256]; uint32_t o = 0;                   /* a NUL in the name shows as \0 */
                const char *const sn = korb_sym_name(c->vm, SYM2ID(k));
                for (uint32_t i = 0; i < c->vm->sym_lens[SYM2ID(k)] && o + 3 < sizeof nm; i++) {
                    if (sn[i] == '\0') { nm[o++] = '\\'; nm[o++] = '0'; } else nm[o++] = sn[i];
                }
                nm[o] = '\0';
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec option symbol: %s", nm);
            }
            if (SYMBOL_P(k) && UNLIKELY(!allow_exc && (uint32_t)SYM2ID(k) == exception_id))   /* only Kernel#system takes it */
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "exception option is not allowed");
            /* these two are strictly boolean; CRuby rejects anything else before
               it forks (and Process.exec would otherwise replace this process) */
            if (SYMBOL_P(k) && ((uint32_t)SYM2ID(k) == close_others_id || (uint32_t)SYM2ID(k) == unsetenv_id ||
                                (uint32_t)SYM2ID(k) == exception_id)) {
                if (UNLIKELY(v != KORB_TRUE && v != KORB_FALSE && v != KORB_NIL)) {
                    char *ib = NULL; size_t il = 0;
                    FILE *const ms = open_memstream(&ib, &il);
                    if (ms) { korb_fprint_inspect_s(c, slots, ms, v); fclose(ms); }
                    const RESULT er = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true or false as %s: %s",
                                                 korb_sym_name(c->vm, SYM2ID(k)), ib ? ib : "");
                    free(ib);
                    return er;
                }
                if ((uint32_t)SYM2ID(k) == close_others_id) p->close_others = KORB_TRUTHY(v);
                else if ((uint32_t)SYM2ID(k) == exception_id) p->exception = KORB_TRUTHY(v);
                else p->unsetenv_others = KORB_TRUTHY(v);
                continue;
            }
            /* pgroup: true (or 0) starts a new group, an Integer joins that group */
            if (SYMBOL_P(k) && (uint32_t)SYM2ID(k) == pgroup_id) {
                if (v == KORB_TRUE) p->pgroup = 0;
                else if (FIXNUM_P(v) || korb_proc_float_fits(v)) {
                    const long g = FIXNUM_P(v) ? FIX2LONG(v) : (long)korb_float_val(v);   /* NUM2PIDT: a Float truncates */
                    if (UNLIKELY(g < 0))
                        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative process group ID : %ld", g);
                    p->pgroup = (int)g;
                } else if (UNLIKELY(v != KORB_FALSE && v != KORB_NIL)) {
                    return korb_proc_int_err(c, slots, v);
                }
                continue;
            }
            if (SYMBOL_P(k)) {   /* IO.popen's encoding options are handled by the IO layer, not exec */
                const char *const kn = korb_sym_name(c->vm, SYM2ID(k));
                if (popen && strcmp(kn, "perm") == 0) continue;
                if (popen && (strcmp(kn, "encoding") == 0 || strcmp(kn, "external_encoding") == 0 ||
                    strcmp(kn, "internal_encoding") == 0 || strcmp(kn, "textmode") == 0 ||
                    strcmp(kn, "binmode") == 0 || strcmp(kn, "autoclose") == 0 ||
                    strcmp(kn, "mode") == 0 || strcmp(kn, "invalid") == 0 ||
                    strcmp(kn, "undef") == 0 || strcmp(kn, "replace") == 0 ||
                    strcmp(kn, "newline") == 0 || strcmp(kn, "universal_newline") == 0 ||
                    strcmp(kn, "cr_newline") == 0 || strcmp(kn, "crlf_newline") == 0)) continue;   /* spawn / system / exec reject them */
            }
            if (SYMBOL_P(k) && strncmp(korb_sym_name(c->vm, SYM2ID(k)), "rlimit_", 7) == 0) {   /* rlimit_core: n / [cur, max] */
                static const struct { const char *n; int r; } rl[] = {
                    {"as", RLIMIT_AS}, {"core", RLIMIT_CORE}, {"cpu", RLIMIT_CPU}, {"data", RLIMIT_DATA},
                    {"fsize", RLIMIT_FSIZE}, {"memlock", RLIMIT_MEMLOCK}, {"msgqueue", RLIMIT_MSGQUEUE},
                    {"nice", RLIMIT_NICE}, {"nofile", RLIMIT_NOFILE}, {"rttime", RLIMIT_RTTIME}, {"nproc", RLIMIT_NPROC}, {"rss", RLIMIT_RSS},
                    {"rtprio", RLIMIT_RTPRIO}, {"sigpending", RLIMIT_SIGPENDING}, {"stack", RLIMIT_STACK},
                };
                const char *const rn = korb_sym_name(c->vm, SYM2ID(k)) + 7;
                int res = -1;
                for (size_t r = 0; r < sizeof rl / sizeof rl[0]; r++) if (strcmp(rn, rl[r].n) == 0) { res = rl[r].r; break; }
                if (res < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec option symbol: %s", korb_sym_name(c->vm, SYM2ID(k)));
                korb_value cv = v, mv = v;
                if (KORB_ARRAY_P(v) && (VAL2ARY(v)->len == 0 || VAL2ARY(v)->len > 2))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec rlimit option");
                if (KORB_ARRAY_P(v)) { cv = korb_ary_ptr(VAL2ARY(v))[0]; mv = VAL2ARY(v)->len >= 2 ? korb_ary_ptr(VAL2ARY(v))[1] : cv; }
                rlim_t lim[2];
                for (int w = 0; w < 2; w++) {     /* NUM2RLIM (spawn takes no INFINITY symbol) */
                    korb_value x = w ? mv : cv;
                    if (KORB_BIGNUM_P(x)) {           /* RLIM_INFINITY itself is a bignum here */
                        korb_mp_srcptr z = VAL2BIG(x)->z;
                        if (korb_mp_sgn(z) < 0 || !korb_mp_fits_ulong_p(z))
                            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
                        lim[w] = (rlim_t)korb_mp_get_ui(z);
                        continue;
                    }
                    if (korb_proc_float_fits(x)) x = LONG2FIX((long)korb_float_val(x));   /* NUM2RLIM: a Float truncates */
                    if (!FIXNUM_P(x)) return korb_raise_no_int(c, slots, x);
                    lim[w] = FIX2LONG(x) < 0 ? RLIM_INFINITY : (rlim_t)FIX2LONG(x);
                }
                if (p->nrlim < sizeof p->rlim / sizeof p->rlim[0]) {
                    p->rlim[p->nrlim].res = res;
                    p->rlim[p->nrlim].cur = lim[0];
                    p->rlim[p->nrlim].max = lim[1];
                    p->nrlim++;
                }
                continue;
            }
            if (SYMBOL_P(k) && (strcmp(korb_sym_name(c->vm, SYM2ID(k)), "uid") == 0 ||
                                strcmp(korb_sym_name(c->vm, SYM2ID(k)), "gid") == 0)) {
                const bool is_uid = korb_sym_name(c->vm, SYM2ID(k))[0] == 'u';
                long id;
                if (FIXNUM_P(v)) id = FIX2LONG(v);
                else if (KORB_STRING_P(v)) {                 /* a name: looked up here, not in the (vfork) child */
                    char nm[256];
                    uint32_t nl; const char *const ns = korb_str_cstr_len(v, &nl);
                    snprintf(nm, sizeof nm, "%.*s", (int)nl, ns);
                    if (is_uid) { const struct passwd *const pw = getpwnam(nm); id = pw ? (long)pw->pw_uid : -1; }
                    else { const struct group *const gr = getgrnam(nm); id = gr ? (long)gr->gr_gid : -1; }
                    if (UNLIKELY(id < 0))
                        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "can't find %s for %s", is_uid ? "user" : "group", nm);
                } else {
                    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, v));
                }
                if (is_uid) p->uid = id; else p->gid = id;
                continue;
            }
            if (SYMBOL_P(k) && (uint32_t)SYM2ID(k) == umask_id) {
                unsigned int um = 0;
                CHECK(korb_spawn_num2uint(c, slots, v, &um));
                p->umask_val = (int)(um & 0777);
                continue;
            }
            if (SYMBOL_P(k) && (uint32_t)SYM2ID(k) == chdir_id) {
                if (!KORB_STRING_P(v)) {                         /* FilePathValue: #to_path / #to_str, else TypeError */
                    korb_value pv = v;
                    slots[1] = v;
                    const RESULT pr = korb_file_path_arg(c, slots + 2, &pv);
                    if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
                    slots[1] = pv; v = pv;
                }
                if (KORB_STRING_P(v)) {
                    uint32_t dn; const char *ds = korb_str_cstr_len(v, &dn);
                    if (dn < sizeof p->chdir) { memcpy(p->chdir, ds, dn); p->chdir[dn] = '\0'; }
                    continue;
                }
            }
            /* an IO (or a #to_io wrapper) as the *value* redirects to its descriptor */
            if (KORB_OBJECT_P(v) && !KORB_STRING_P(v) && !KORB_ARRAY_P(v) && !korb_io_open_p(korb_io_rep(c, v)) &&
                korb_responds_to(c, v, korb_intern_lit(c->vm, "to_io", 5))) {
                slots[2] = v;
                const RESULT ir = korb_send(c, slots + 3, korb_intern_lit(c->vm, "to_io", 5), 0, 0);
                if (ir.state == KORB_NORMAL) slots[1] = ir.value;
            }
            v = slots[1]; k = slots[0];                   /* the checks and the send above may have moved both */
            {   /* an "r+" popen is one fd for two directions: CRuby refuses it on either side */
                const KorbIORep *const kr = KORB_OBJECT_P(k) && !KORB_STRING_P(k) && !KORB_ARRAY_P(k) ? korb_io_rep(c, k) : NULL;
                const KorbIORep *const vr = KORB_OBJECT_P(v) && !KORB_STRING_P(v) && !KORB_ARRAY_P(v) ? korb_io_rep(c, v) : NULL;
                if (UNLIKELY((kr && kr->popen_duplex) || (vr && vr->popen_duplex)))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "duplex IO redirection");
            }
            /* [:out, :err] => target sets up each listed descriptor */
            if (KORB_ARRAY_P(k)) {
                const KorbArray *const ka = VAL2ARY(k);
                int first = -1;
                for (uint32_t j = 0; j < ka->len; j++) {
                    const int fd = korb_redir_key_fd(c, korb_ary_ptr(ka)[j]);
                    if (UNLIKELY(fd < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec redirect");
                    /* the rest share the first descriptor: opening the file twice
                       would give the two streams independent offsets */
                    const bool shared = first >= 0;
                    if (korb_redir_value(c, p, fd, shared ? LONG2FIX(first) : slots[1])) {
                        if (shared) p->redir[p->nredir - 1].child = p->redir[p->nredir - 1].shared = true;   /* the child's `first`, once it is set up */
                        else first = fd;
                    }
                }
                continue;
            }
            int from = FIXNUM_P(k) && (FIX2LONG(k) > INT_MAX || FIX2LONG(k) < INT_MIN) ? -1 : korb_redir_key_fd(c, k);
            if (from < 0 && KORB_OBJECT_P(k)) {          /* an IO as the key: its own descriptor */
                const KorbIORep *const kr = korb_io_rep(c, k);
                if (korb_io_open_p(kr)) from = kr->fd;
            }
            if (UNLIKELY(from < 0)) return korb_redir_key_fail(c, slots, k);   /* CRuby refuses to guess */
            CHECK(korb_redir_mode_check(c, slots, v));
            if (UNLIKELY(!korb_redir_value(c, p, from, v)))
                return korb_redir_fail(c, slots, v);
        }
        hi--;
        CHECK(korb_redir_probe_open(c, slots, p));
    }
    if (UNLIKELY(hi <= lo)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");

    if (hi - lo == 1 && !KORB_STRING_P(KORB_SLICE_GET(a, lo)) && KORB_OBJECT_P(KORB_SLICE_GET(a, lo)) &&
        !korb_responds_to(c, KORB_SLICE_GET(a, lo), korb_intern_lit(c->vm, "to_ary", 6)) &&
        korb_responds_to(c, KORB_SLICE_GET(a, lo), korb_intern_lit(c->vm, "to_str", 6))) {
        /* a lone #to_str command is the shell command line its String would be */
        slots[1] = KORB_SLICE_GET(a, lo);
        UNWRAP(korb_spawn_to_str(c, slots + 1));
        KORB_REF_SET(KORB_SLICE_REF(a, lo), slots[1]);
    }
    if (hi - lo == 1 && KORB_STRING_P(KORB_SLICE_GET(a, lo)) && !argv_form) {
        uint32_t n; const char *s = korb_str_cstr_len(KORB_SLICE_GET(a, lo), &n);
        if (UNLIKELY(korb_spawn_arg_has_nul(s, n)))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
        uint32_t nb = 0;
        while (nb < n && (s[nb] == ' ' || s[nb] == '\t' || s[nb] == '\n')) nb++;
        if (nb == n && n > 0 && korb_cmd_needs_shell(s, n)) {   /* blank with a newline: CRuby's proc_exec_sh gives ENOENT, no shell */
            if (!korb_spawn_push_arg(p, s, n)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "command too long");
        } else if (korb_cmd_needs_shell(s, n)) {
            p->use_shell = true;
            memcpy(p->exec_path, "/bin/sh", 8);            /* argv[0] is plain "sh", as in CRuby */
            if (!korb_spawn_push_arg(p, "sh", 2) || !korb_spawn_push_arg(p, "-c", 2) ||
                !korb_spawn_push_arg(p, s, n))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "command too long");
        } else if (!korb_spawn_split(p, s, n)) {
            /* an all-blank command: keep it as the (empty) argv[0] so exec can
               report ENOENT for it the way CRuby does */
            if (!korb_spawn_push_arg(p, "", 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "command too long");
        }
        return RESULT_OK(KORB_NIL);
    }
    for (uint32_t i = lo; i < hi; i++) {
        slots[0] = KORB_SLICE_GET(a, i);
        const uint32_t to_ary = korb_intern_lit(c->vm, "to_ary", 6);
        if (i == lo && !KORB_ARRAY_P(slots[0]) && !KORB_STRING_P(slots[0]) && KORB_OBJECT_P(slots[0]) &&
            korb_responds_to(c, slots[0], to_ary)) {            /* the command may be a #to_ary object */
            slots[1] = slots[0];
            const RESULT ar = korb_send(c, slots + 2, to_ary, 0, 0);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
            if (KORB_ARRAY_P(ar.value)) slots[0] = ar.value;
        }
        if (i == lo && KORB_ARRAY_P(slots[0])) {                /* [cmdname, argv0]: the command only */
            if (UNLIKELY(VAL2ARY(slots[0])->len != 2))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong first argument");
            for (uint32_t j = 0; j < 2; j++) {
                slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[j];
                UNWRAP(korb_spawn_to_str(c, slots + 1));        /* can move the Array: parked in slots[0] */
                uint32_t n; const char *const cs = korb_str_cstr_len(slots[1], &n);
                if (UNLIKELY(korb_spawn_arg_has_nul(cs, n)))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
                if (j == 0) {                                   /* the file to exec, not argv[0] */
                    if (UNLIKELY(n >= sizeof p->exec_path))
                        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "command too long");
                    memcpy(p->exec_path, cs, n); p->exec_path[n] = '\0';
                } else if (!korb_spawn_push_arg(p, cs, n)) {
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "command too long");
                }
            }
            continue;
        }
        slots[1] = slots[0];
        UNWRAP(korb_spawn_to_str(c, slots + 1));
        uint32_t n; const char *const s = korb_str_cstr_len(slots[1], &n);
        if (UNLIKELY(korb_spawn_arg_has_nul(s, n)))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
        if (!korb_spawn_push_arg(p, s, n)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "command too long");
    }
    if (UNLIKELY(p->argc == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no command given");
    return RESULT_OK(KORB_NIL);
}

/* The highest descriptor a redirect sets up in the child (2 at least). */
static int korb_spawn_max_from(const struct korb_spawn_plan *const p) {
    int top = 2;
    for (uint32_t i = 0; i < p->nredir; i++) if (p->redir[i].from > top) top = p->redir[i].from;
    return top;
}

/* [:child, fd] names the child's fd after the other redirects: follow a chain of them to the plain redirect at
 * its end (CRuby raises for a target nothing sets up, and for a cycle). */
static RESULT korb_spawn_resolve_child(CTX *c, korb_value *slots, struct korb_spawn_plan *const p) {
    for (uint32_t i = 0; i < p->nredir; i++)            /* IO.popen's own pipe counts: popen(cmd, out: x) */
        for (uint32_t j = 0; j < i; j++)
            if (UNLIKELY(p->redir[j].from == p->redir[i].from))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "fd %d specified twice", p->redir[i].from);
    for (uint32_t i = 0; i < p->nredir; i++) {
        struct korb_redir *const r = &p->redir[i];
        if (!r->child || r->shared) continue;
        int to = r->to;
        for (uint32_t hops = 0; ; hops++) {
            const struct korb_redir *hit = NULL;
            for (uint32_t j = 0; j < p->nredir; j++) if (p->redir[j].from == to) { hit = &p->redir[j]; break; }
            if (UNLIKELY(hit == NULL))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "child fd %d is not redirected", r->to);
            if (UNLIKELY(hit == r || hops > p->nredir))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "cyclic child fd redirection from %d", r->to);
            if (hit->shared) { to = hit->to; break; }          /* the first of [:out, :err]: a plain one */
            if (!hit->child) break;
            to = hit->to;
        }
        r->to = to;
    }
    return RESULT_OK(KORB_NIL);
}

/* pgroup / umask / gid / uid / rlimit: steps that fail with a permission error even when the command is missing */
static bool korb_spawn_priv_setup(const struct korb_spawn_plan *const p, int *const fail_at) {
    if (p->pgroup >= 0 && setpgid(0, p->pgroup) != 0) { if (fail_at != NULL) *fail_at = -2; return false; }
    if (p->umask_val >= 0) umask((mode_t)p->umask_val);
    /* raw syscalls: glibc's setuid would signal every thread to follow, and a vfork child shares them with us */
    if (p->gid >= 0 && syscall(SYS_setgid, (gid_t)p->gid) != 0) { if (fail_at != NULL) *fail_at = -5; return false; }
    if (p->uid >= 0 && syscall(SYS_setuid, (uid_t)p->uid) != 0) { if (fail_at != NULL) *fail_at = -6; return false; }
    for (uint32_t r = 0; r < p->nrlim; r++) {
        const struct rlimit rl = { p->rlim[r].cur, p->rlim[r].max };
        if (setrlimit(p->rlim[r].res, &rl) != 0) { if (fail_at != NULL) *fail_at = -3; return false; }
    }
    return true;
}

/* Everything a child does between fork and exec: signal mask, chdir, redirects,
 * descriptor hygiene, environment.  Returns false with errno set instead of
 * exiting, because Process.exec runs this in the calling process itself. */
static bool korb_spawn_child_setup(const struct korb_spawn_plan *p, int keep_fd, int *fail_at, const bool apply_env) {
    korb_child_reset_signals();                     /* the mask survives execve — the child must not start with signals blocked */
    if (!korb_spawn_priv_setup(p, fail_at)) return false;
    /* fd → fd redirects act at once, as CRuby's: a cycle (3→4, 4→3) must not see an fd already overwritten,
     * so every source is first copied above them all (close-on-exec copies, gone after the exec) */
    const int top = korb_spawn_max_from(p);
    int src[sizeof p->redir / sizeof p->redir[0]];
    for (uint32_t i = 0; i < p->nredir; i++) {
        const int to = p->redir[i].to;
        src[i] = to;
        if (to < 0 || p->redir[i].child) continue;
        if (fcntl(to, F_GETFD) < 0) {                /* EBADF: CRuby checks before it execs */
            if (fail_at != NULL) *fail_at = to == p->redir[i].from ? -4 : -1;   /* fd => fd: CRuby's fcntl check; else dup2 fails */
            return false;
        }
        if (to == p->redir[i].from) continue;
        bool clobbered = false;
        for (uint32_t j = 0; j < p->nredir; j++) if (p->redir[j].from == to) { clobbered = true; break; }
        if (clobbered && (src[i] = fcntl(to, F_DUPFD_CLOEXEC, top + 1)) < 0) return false;
    }
    /* files open before the chdir (CRuby opens them in the parent), above every target so none is clobbered */
    for (uint32_t i = 0; i < p->nredir; i++) {
        if (p->redir[i].to != -1) continue;
        const int fd = open(p->redir[i].path, p->redir[i].oflags | O_CLOEXEC, p->redir[i].perm);
        if (fd < 0) {
            if (fail_at != NULL) *fail_at = 2 + (int)i;
            return false;
        }
        src[i] = fd > top ? fd : fcntl(fd, F_DUPFD_CLOEXEC, top + 1);
        if (src[i] != fd) close(fd);
        if (src[i] < 0) return false;
    }
    if (p->chdir[0] != '\0' && chdir(p->chdir) != 0) {
        if (fail_at != NULL) *fail_at = 1;          /* the parent names the directory, not the command */
        return false;
    }
    for (uint32_t k = 0; k < 2 * p->nredir; k++) {            /* the [:child, fd] ones last */
        const uint32_t i = k % p->nredir;
        const struct korb_redir *r = &p->redir[i];
        if (r->child != (k >= p->nredir)) continue;
        if (r->to == -2) { close(r->from); continue; }
        const int fd = src[i];
        if (fd != r->from) dup2(fd, r->from);
        if (r->to == -1) close(fd);
        /* An explicitly redirected descriptor must survive the exec even though
           koruby opens everything close-on-exec. */
        (void)fcntl(r->from, F_SETFD, 0);
        /* Hand the child a blocking descriptor.  O_NONBLOCK is a property of the
           open file description, so a koruby pipe (which parks rather than
           blocks) would otherwise surface as EAGAIN inside a program that has
           no idea what to do with it. */
        { const int fl = fcntl(r->from, F_GETFL);
          if (fl >= 0 && (fl & O_NONBLOCK)) (void)fcntl(r->from, F_SETFL, fl & ~O_NONBLOCK); }
    }
    if (p->close_others) {              /* close every descriptor above stderr */
        for (int fd = 3; fd < 1024; fd++) {
            bool kept = false;
            if (fd == keep_fd) continue;            /* the error-report pipe */
            for (uint32_t i = 0; i < p->nredir; i++) if (p->redir[i].from == fd) { kept = true; break; }
            if (!kept) close(fd);
        }
    }
    if (!apply_env) return true;                    /* a vfork child execs with an env built by the parent */
    for (uint32_t i = 0; i < p->envc; i++) putenv(p->envp[i]);
    if (p->unsetenv_others) { extern char **environ; environ = NULL; }   /* start from nothing */
    for (uint32_t i = 0; i < p->nunset; i++) unsetenv(p->unsetv[i]);
    for (uint32_t i = 0; i < p->envc; i++) putenv(p->envp[i]);
    return true;
}

/* The file to execute: the [cmdname, argv0] form names it separately. */
static const char *korb_spawn_file(const struct korb_spawn_plan *p) {
    return p->exec_path[0] != '\0' ? p->exec_path : p->argv[0];
}

/* The child's environment, built in the parent: a vfork child shares our
 * memory, so it must not putenv into our environ.  Ours minus the unset and
 * overridden names, then the plan's own (the last one of a name wins). */
static char **korb_spawn_build_env(const struct korb_spawn_plan *p) {
    extern char **environ;
    size_t n = 0, m = 0;
    if (!p->unsetenv_others && environ != NULL) while (environ[n] != NULL) n++;
    m = p->envc;
    char **const env = malloc(sizeof(char *) * (n + m + 1));
    if (env == NULL) return NULL;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        const char *const e = environ[i];
        const char *const eq = strchr(e, '=');
        const size_t nl = eq ? (size_t)(eq - e) : strlen(e);
        bool drop = false;
        for (uint32_t u = 0; u < p->nunset && !drop; u++)
            drop = strlen(p->unsetv[u]) == nl && memcmp(p->unsetv[u], e, nl) == 0;
        for (size_t j = 0; j < m && !drop; j++)
            drop = strncmp(p->envp[j], e, nl) == 0 && p->envp[j][nl] == '=';
        if (!drop) env[k++] = environ[i];
    }
    for (size_t j = 0; j < m; j++) {
        const char *const eq = strchr(p->envp[j], '=');
        const size_t nl = eq ? (size_t)(eq - p->envp[j]) : strlen(p->envp[j]);
        bool later = false;
        for (size_t l = j + 1; l < m && !later; l++)
            later = strncmp(p->envp[l], p->envp[j], nl) == 0 && p->envp[l][nl] == '=';
        if (!later) env[k++] = p->envp[j];
    }
    env[k] = NULL;
    return env;
}

/* execvp's PATH search, done in the parent against the child's environment.
 * 0 and the file in buf, or ENOENT (CRuby reports a found-but-not-executable
 * name as not found too). */
static int korb_spawn_resolve(const char *const file, char *const *env, char *const buf, const size_t cap) {
    if (strchr(file, '/') != NULL) {
        if (strlen(file) >= cap) return ENAMETOOLONG;
        memcpy(buf, file, strlen(file) + 1);
        return 0;
    }
    if (file[0] == '\0') return ENOENT;
    const char *path = "/bin:/usr/bin";                  /* glibc's default when PATH is unset */
    for (size_t i = 0; env[i] != NULL; i++)
        if (strncmp(env[i], "PATH=", 5) == 0) { path = env[i] + 5; break; }
    const size_t fl = strlen(file);
    for (const char *s = path; ; ) {
        const char *const e = strchr(s, ':');
        const size_t dl = e ? (size_t)(e - s) : strlen(s);
        if (dl + 1 + fl < cap) {
            if (dl == 0) memcpy(buf, file, fl + 1);          /* an empty entry is the current directory */
            else { memcpy(buf, s, dl); buf[dl] = '/'; memcpy(buf + dl + 1, file, fl + 1); }
            struct stat st;
            if (stat(buf, &st) == 0 && S_ISREG(st.st_mode) && access(buf, X_OK) == 0) return 0;
        }
        if (e == NULL) break;
        s = e + 1;
    }
    return ENOENT;
}

/* A relative PATH entry names a directory relative to the child's cwd, which a
 * chdir: option changes after the parent's lookup: leave those to execvp. */
static bool korb_spawn_needs_fork(const struct korb_spawn_plan *p) {
    for (uint32_t i = 0; i < p->nredir; i++) {             /* opening a FIFO waits for its other end: under vfork that */
        struct stat st;                                     /* would stop us too, the thread that will open it included */
        if (p->redir[i].to == -1 && stat(p->redir[i].path, &st) == 0 && S_ISFIFO(st.st_mode)) return true;
    }
    if (p->chdir[0] == '\0' || strchr(korb_spawn_file(p), '/') != NULL) return false;
    const char *const path = getenv("PATH");
    if (path == NULL || p->have_env) return true;          /* can't tell cheaply: stay on the old path */
    for (const char *s = path; ; ) {
        const char *const e = strchr(s, ':');
        if (s[0] != '/') return true;
        if (e == NULL) return false;
        s = e + 1;
    }
}

/* fork + exec.  Returns the child pid, or -1 with errno set.  *cerr (when the
 * caller wants it) receives the errno the child died of, 0 when the exec took.
 * Only the child can see a chdir or a PATH-from-env failure, so it reports one
 * through a close-on-exec pipe — the same trick CRuby uses. */
/* The child's report pipe: wait for it (EOF = the exec took) letting the other green threads run, since the
 * child may sit in a redirect's open(2) until one of them opens the FIFO's other end. */
static ssize_t korb_spawn_read_report(CTX *c, korb_value *slots, const int fd, int msg[2], RESULT *const intr) {
    for (;;) {
        struct pollfd pf = { .fd = fd, .events = POLLIN, .revents = 0 };
        if (poll(&pf, 1, 0) > 0) break;
        ssize_t ready = 0;
        const RESULT pr = korb_blop_poll_wait(c, slots, &pf, 1, -1.0, &ready);
        if (UNLIKELY(pr.state != KORB_NORMAL)) { *intr = pr; return 0; }   /* a trap raised: the caller gives up on the child */
    }
    ssize_t n;
    do { n = read(fd, msg, 2 * sizeof(int)); } while (n < 0 && errno == EINTR);
    return n;
}
static pid_t korb_spawn_run_r(CTX *c, korb_value *slots, const struct korb_spawn_plan *p, int *cerr, int *cchdir, RESULT *const intr) {
    *intr = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; i < p->nredir; i++)   /* the child clears O_NONBLOCK on what it is handed: the same open file as ours */
        if (p->redir[i].to >= 0 && !p->redir[i].child) korb_io_nonblk_forget(c->vm, p->redir[i].to);
    int ep[2] = { -1, -1 };
    if (cerr != NULL) {
        *cerr = 0;
        if (cchdir != NULL) *cchdir = 0;
        if (pipe2(ep, O_CLOEXEC) != 0) { ep[0] = ep[1] = -1; }
        else {                                      /* out of the redirects' way */
            const int top = korb_spawn_max_from(p);
            for (int e = 0; e < 2; e++) if (ep[e] <= top) {
                const int nfd = fcntl(ep[e], F_DUPFD_CLOEXEC, top + 1);
                if (nfd >= 0) { close(ep[e]); ep[e] = nfd; }
            }
        }
    }
    fflush(NULL);
    if (!korb_spawn_needs_fork(p)) {
        /* vfork: the child borrows our memory until it execs, so a big heap costs
         * nothing to spawn (fork copied its page tables: ~11 ms per spawn), and
         * the PATH search happens here once instead of as failed execs there */
        char **volatile const env = korb_spawn_build_env(p);   /* volatile: -Wclobbered over vfork (the child never writes them) */
        uint32_t argc = 0;
        while (p->argv[argc] != NULL) argc++;
        char **volatile const sh_argv = malloc(sizeof(char *) * (argc + 2));   /* no #! line: run it with /bin/sh, as execvp does */
        char path[PATH_MAX];
        if (env != NULL && sh_argv != NULL) {
            const int rerr = korb_spawn_resolve(korb_spawn_file(p), env, path, sizeof path);
            sh_argv[0] = (char *)"/bin/sh"; sh_argv[1] = path;
            for (uint32_t i = 1; i <= argc; i++) sh_argv[i + 1] = p->argv[i];
            const pid_t vpid = vfork();
            if (vpid == 0) {                                  /* only syscalls from here: our memory is shared */
                if (ep[0] >= 0) close(ep[0]);
                int msg[2] = { 0, 0 };
                int fail_at = 0;
                if (!korb_spawn_child_setup(p, ep[1], &fail_at, false)) msg[0] = errno;
                else if (rerr != 0) msg[0] = rerr;
                else {
                    execve(path, p->argv, env);
                    if (errno == ENOEXEC) execve("/bin/sh", sh_argv, env);
                    msg[0] = errno;
                }
                msg[1] = fail_at;
                if (ep[1] >= 0) { const ssize_t w = write(ep[1], msg, sizeof msg); (void)w; }
                _exit(127);
            }
            free(sh_argv);
            free(env);
            if (vpid < 0) {
                if (ep[0] >= 0) { close(ep[0]); close(ep[1]); }
                return vpid;
            }
            if (ep[1] >= 0) {
                close(ep[1]);
                int msg[2] = { 0, 0 };
                const ssize_t n = korb_spawn_read_report(c, slots, ep[0], msg, intr);   /* EOF: the exec took */
                close(ep[0]);
                if (n == (ssize_t)sizeof msg) {
                    *cerr = msg[0];
                    if (cchdir != NULL) *cchdir = msg[1];
                }
            }
            return vpid;
        }
        free(sh_argv);
        free(env);                                            /* out of memory: the fork path below */
    }
    const pid_t pid = fork();
    if (pid < 0) {
        if (ep[0] >= 0) { close(ep[0]); close(ep[1]); }
        return pid;
    }
    if (pid == 0) {
        if (ep[0] >= 0) close(ep[0]);
        int msg[2] = { 0, 0 };
        int fail_at = 0;
        if (!korb_spawn_child_setup(p, ep[1], &fail_at, true)) msg[0] = errno;
        else {
            execvp(korb_spawn_file(p), p->argv);
            /* CRuby searches PATH itself, so a file that is there but not
               executable counts as "not found" rather than as a permission error */
            msg[0] = (errno == EACCES && strchr(korb_spawn_file(p), '/') == NULL) ? ENOENT : errno;
        }
        msg[1] = fail_at;
        if (ep[1] >= 0) { const ssize_t w = write(ep[1], msg, sizeof msg); (void)w; }
        _exit(127);
    }
    if (ep[1] >= 0) {
        close(ep[1]);
        int msg[2] = { 0, 0 };
        const ssize_t n = korb_spawn_read_report(c, slots, ep[0], msg, intr);   /* EOF: the exec took */
        close(ep[0]);
        if (UNLIKELY(intr->state != KORB_NORMAL)) {          /* not exec'd yet (still in a redirect's open): as if never started */
            kill(pid, SIGKILL);
            while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
            return -1;
        }
        if (n == (ssize_t)sizeof msg) {
            *cerr = msg[0];
            if (cchdir != NULL) *cchdir = msg[1];
        }
    }
    return pid;
}


/* Would execvp(cmd) work?  0, or the errno it would fail with.  Process.exec
 * checks this before applying any redirect, so a bad command raises without
 * having first disturbed the calling process (CRuby behaves the same). */
static int korb_exec_probe(const char *cmd) {
    if (cmd == NULL || cmd[0] == '\0') return ENOENT;
    struct stat st;
    if (strchr(cmd, '/') != NULL) {
        if (stat(cmd, &st) != 0) return errno;
        if (S_ISDIR(st.st_mode)) return EACCES;
        return access(cmd, X_OK) == 0 ? 0 : errno;
    }
    const char *path = getenv("PATH");
    if (path == NULL || path[0] == '\0') path = "/bin:/usr/bin";
    int last = ENOENT;
    for (const char *q = path; *q; ) {
        const char *const colon = strchr(q, ':');
        const size_t dlen = colon ? (size_t)(colon - q) : strlen(q);
        char cand[PATH_MAX];
        if (dlen == 0) snprintf(cand, sizeof cand, "./%s", cmd);
        else snprintf(cand, sizeof cand, "%.*s/%s", (int)dlen, q, cmd);
        if (stat(cand, &st) == 0) {
            if (S_ISDIR(st.st_mode)) last = EACCES;
            else if (access(cand, X_OK) == 0) return 0;
            else last = EACCES;
        }
        if (!colon) break;
        q = colon + 1;
    }
    return last;
}

/* ---- Process::Status ------------------------------------------------------ */

/* Build a Process::Status (the prelude owns the class) and publish it as $?. */
static RESULT korb_status_make(CTX *c, korb_value *slots, pid_t pid, int raw) {
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Process", 7));
    if (slots[0] == KORB_NIL) return RESULT_OK(KORB_NIL);
    slots[1] = LONG2FIX(pid);
    slots[2] = LONG2FIX(raw);
    const RESULT r = korb_send(c, slots + 3, korb_intern_lit(c->vm, "__mkstatus", 10), 0, 2);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    slots[0] = r.value;
    korb_const_define(c, korb_intern_lit(c->vm, "$?", 2), slots[0]);
    return RESULT_OK(slots[0]);
}

/* Process.__set_last_status(st) — write $? directly (Process::Status.wait must
 * leave the caller's $? untouched, so the prelude restores it). */
static RESULT korb_m_process_set_last_status(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)slots;
    korb_const_define(c, korb_intern_lit(c->vm, "$?", 2), KORB_SLICE_GET(a, 0));
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

/* ---- Ruby entry points ---------------------------------------------------- */

/* What a child's failure names: the chdir directory, a redirect's file or descriptor, or the command. */
static const char *korb_spawn_fail_name(const struct korb_spawn_plan *const p, const int at) {
    if (at == 1) return p->chdir;
    if (at == -1) return "dup2";               /* CRuby names the redirect step, not our probe */
    if (at == -4) return "fcntl(F_GETFD)";
    if (at == -2) return "setpgid";
    if (at == -3) return "setrlimit";
    if (at == -5) return "setgid";
    if (at == -6) return "setuid";
    if (at >= 2 && (uint32_t)(at - 2) < p->nredir) return p->redir[at - 2].path;
    return korb_spawn_file(p);
}

/* Process.exec / Kernel#exec — spawn's arguments, but this process is replaced.
 * Only the failure path returns. */
static RESULT korb_m_process_exec(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_SPAWN_PLAN plan = {0};
    CHECK(korb_spawn_plan_build(c, slots, a, &plan, false));
    CHECK(korb_spawn_resolve_child(c, slots, &plan));
    /* `fd => fd` keeps that descriptor across the exec: CRuby clears its close-on-exec in this
     * process before trying, so the change stays even when the exec fails */
    for (uint32_t i = 0; i < plan.nredir; i++)
        if (plan.redir[i].to >= 0 && plan.redir[i].to == plan.redir[i].from) (void)fcntl(plan.redir[i].from, F_SETFD, 0);
    const int probe = korb_exec_probe(korb_spawn_file(&plan));   /* before any other redirect is applied */
    if (probe != 0) {   /* CRuby applies pgroup / uid / rlimit before exec fails: their EPERM wins over ENOENT */
        int pat = 0;
        if (!korb_spawn_priv_setup(&plan, &pat)) return korb_raise_errno(c, slots, errno, NULL, korb_spawn_fail_name(&plan, pat));
        return korb_raise_errno(c, slots, probe, NULL, korb_spawn_file(&plan));
    }
    korb_io_flush_std(c->vm);   /* our write buffer would otherwise die with the image */
    fflush(NULL);
    /* the child setup resets SIGPIPE and the mask for the new image; if exec
       fails we are still this process and put back exactly what was there */
    struct sigaction pipe_old;
    sigset_t mask_old;
    (void)sigaction(SIGPIPE, NULL, &pipe_old);
    (void)pthread_sigmask(SIG_SETMASK, NULL, &mask_old);
    int fail_at = 0;
    const bool setup_ok = korb_spawn_child_setup(&plan, -1, &fail_at, true);
    for (int fd = 0; setup_ok && fd <= 2; fd++) {   /* the new image gets blocking standard I/O (a reopened koruby pipe is not) */
        const int fl = fcntl(fd, F_GETFL);
        if (fl >= 0 && (fl & O_NONBLOCK)) (void)fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    }
    if (setup_ok) execvp(korb_spawn_file(&plan), plan.argv);
    const int e = errno;
    (void)sigaction(SIGPIPE, &pipe_old, NULL);
    (void)pthread_sigmask(SIG_SETMASK, &mask_old, NULL);
    return korb_raise_errno(c, slots, e, NULL, korb_spawn_fail_name(&plan, fail_at));
}

static RESULT korb_m_process_spawn(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_SPAWN_PLAN plan = {0};
    CHECK(korb_spawn_plan_build(c, slots, a, &plan, false));
    CHECK(korb_spawn_resolve_child(c, slots, &plan));
    korb_io_flush_std(c->vm);   /* the child inherits our write buffer: drain it first */
    int cerr = 0;
    int cchdir = 0;
    RESULT intr;
    const pid_t pid = korb_spawn_run_r(c, slots, &plan, &cerr, &cchdir, &intr);
    if (UNLIKELY(intr.state != KORB_NORMAL)) return intr;
    if (pid < 0) return korb_raise_errno(c, slots, errno, "spawn", plan.argv[0]);
    if (cerr != 0) {            /* the fork happened, so its 127 exit still lands in $? */
        int raw = 0;
        while (waitpid(pid, &raw, 0) < 0 && errno == EINTR) { }
        CHECK(korb_status_make(c, slots, pid, raw));
        return korb_raise_errno(c, slots, cerr, NULL, korb_spawn_fail_name(&plan, cchdir));
    }
    return RESULT_OK(LONG2FIX(pid));
}

/* A pid / flags argument: CRuby coerces it with #to_int, and rejects anything
 * else — silently falling back to "any child" would wait on the wrong process. */
static RESULT korb_process_int_arg(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out) {
    if (LIKELY(FIXNUM_P(v)) && FIX2LONG(v) >= INT_MIN && FIX2LONG(v) <= INT_MAX) { *out = FIX2LONG(v); return RESULT_OK(KORB_NIL); }
    int iv;
    CHECK(korb_num2int(c, slots, v, &iv));    /* NUM2INT / NUM2PIDT: #to_int, a Float truncates, outside int is RangeError */
    *out = iv;
    return RESULT_OK(KORB_NIL);
}

/* Process.wait(pid = -1) → pid ($? gets the status).  wait2 returns [pid, status]. */
static RESULT korb_process_wait_common(CTX *c, korb_value *slots, korb_slice a, bool pair) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 2);   /* before waiting for a child */
    korb_sword_t want = -1, flags = 0;
    if (KORB_SLICE_LEN(a) >= 1)                           /* NUM2PIDT: nil is a TypeError, a Float truncates */
        CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &want));
    if (KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL) {
        unsigned int fl;
        CHECK(korb_num2uint(c, slots, KORB_SLICE_GET(a, 1), &fl));   /* NUM2UINT */
        flags = (korb_sword_t)fl;
    }
    int raw = 0; pid_t got;
    CHECK(korb_waitpid_park(c, slots, (pid_t)want, (int)flags, &raw, &got));
    if (got < 0) return korb_raise_errno(c, slots, errno, NULL, NULL);
    if (got == 0) return RESULT_OK(KORB_NIL);            /* WNOHANG, still running */
    slots[0] = UNWRAP(korb_status_make(c, slots, got, raw));
    if (!pair) return RESULT_OK(LONG2FIX(got));
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 2));
    korb_ref ar = KORB_REF_AT(&slots[1]);
    CHECK(korb_ary_push_val(c, slots + 2, ar, LONG2FIX(got)));
    CHECK(korb_ary_push_val(c, slots + 2, ar, slots[0]));
    return RESULT_OK(KORB_REF_GET(ar));
}
static RESULT korb_m_process_wait(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; return korb_process_wait_common(c, slots, a, false);
}
static RESULT korb_m_process_wait2(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; return korb_process_wait_common(c, slots, a, true);
}

/* Kernel#system → true (exit 0), false (non-zero), nil (could not run). */
static RESULT korb_m_kernel_system(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_SPAWN_PLAN plan = {0};
    CHECK(korb_spawn_plan_build(c, slots, a, &plan, true));
    CHECK(korb_spawn_resolve_child(c, slots, &plan));
    /* a failure to run comes back through the exec-error pipe (cerr), as CRuby's: a 127 exit is
       just a status (the shell's "not found" is false, `exit 127` too) */
    korb_io_flush_std(c->vm);   /* the child inherits our write buffer: drain it first */
    int cerr = 0, fail_at = 0;
    RESULT intr;
    const pid_t pid = korb_spawn_run_r(c, slots, &plan, &cerr, &fail_at, &intr);
    if (UNLIKELY(intr.state != KORB_NORMAL)) return intr;
    if (pid < 0) return RESULT_OK(KORB_NIL);
    int raw = 0; pid_t got;
    CHECK(korb_waitpid_park(c, slots, pid, 0, &raw, &got));
    if (got < 0) return RESULT_OK(KORB_NIL);
    CHECK(korb_status_make(c, slots, pid, raw));
    if (cerr != 0) {                                                            /* never ran */
        if (plan.exception) {   /* rb_f_system names a redirect's file, but the command for chdir / dup2 / pgroup / rlimit / gid / uid */
            const bool by_cmd = fail_at == 1 || fail_at == -1 || fail_at == -2 || fail_at == -3 || fail_at == -5 || fail_at == -6;
            return korb_raise_errno(c, slots, cerr, NULL, by_cmd ? korb_spawn_file(&plan) : korb_spawn_fail_name(&plan, fail_at));
        }
        return RESULT_OK(KORB_NIL);
    }
    if (plan.exception && !(WIFEXITED(raw) && WEXITSTATUS(raw) == 0)) {
        const char *const cmd = plan.use_shell ? plan.argv[2] : plan.argv[0];
        if (WIFSIGNALED(raw)) {
            const char *const sn = sigabbrev_np(WTERMSIG(raw));   /* "Command failed with SIGKILL (signal 9)" */
            if (sn != NULL) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "Command failed with SIG%s (signal %d): %s", sn, WTERMSIG(raw), cmd);
            return korb_raise(c, slots, KORB_E_RUNTIME, 0, "Command failed with signal %d: %s", WTERMSIG(raw), cmd);
        }
        return korb_raise(c, slots, KORB_E_RUNTIME, 0, "Command failed with exit %d: %s", WEXITSTATUS(raw), cmd);
    }
    return RESULT_OK((WIFEXITED(raw) && WEXITSTATUS(raw) == 0) ? KORB_TRUE : KORB_FALSE);
}

/* Kernel#` — run the command through the shell and return its stdout. */
static RESULT korb_m_kernel_backtick(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(c->vm->running_fiber != NULL && !c->vm->running_fiber->blocking)) {
        slots[1] = UNWRAP(korb_fiber_current_scheduler(c, slots + 2));
        if (slots[1] != KORB_NIL) {           /* the pipe read waits in scheduler.io_wait (prelude) */
            slots[0] = KORB_REF_GET(self); slots[2] = KORB_SLICE_GET(a, 0);
            return korb_send(c, slots + 3, korb_intern_lit(c->vm, "__sched_backtick", 16), 0, 2);
        }
    }
    slots[0] = KORB_SLICE_GET(a, 0);
    CHECK(korb_spawn_to_str(c, slots));                        /* the command may be a #to_str object */
    char cmd[8192];
    uint32_t n; const char *s = korb_str_cstr_len(slots[0], &n);
    if (UNLIKELY(korb_spawn_arg_has_nul(s, n))) return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "string contains null byte");
    if (n >= sizeof cmd) n = sizeof cmd - 1;
    memcpy(cmd, s, n); cmd[n] = '\0';
    /* CRuby only goes through the shell when the command has a metacharacter;
     * a plain command is exec'd directly, so a missing binary is ENOENT rather
     * than sh's exit 127.  argv points into `cmd`, which the split NUL-terminates. */
    char *argv[64];
    const bool shell = korb_cmd_needs_shell(cmd, n);
    if (!shell) {
        size_t ac = 0;
        for (char *p = cmd; *p && ac + 1 < sizeof argv / sizeof argv[0]; ) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            argv[ac++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = '\0';
        }
        argv[ac] = NULL;
        if (ac == 0) { argv[0] = cmd; argv[1] = NULL; }       /* all blank: let exec report ENOENT */
    }
    int fds[2], efd[2];
    if (pipe(fds) != 0) return korb_raise_errno(c, slots, errno, "pipe", "");
    /* close-on-exec status pipe: the child reports a failed exec through it, so
     * the parent can raise the child's errno instead of returning "". */
    if (pipe(efd) != 0) { close(fds[0]); close(fds[1]); return korb_raise_errno(c, slots, errno, "pipe", ""); }
    fcntl(efd[0], F_SETFD, FD_CLOEXEC);
    fcntl(efd[1], F_SETFD, FD_CLOEXEC);
    fflush(NULL);
    korb_io_flush_std(c->vm);   /* the child inherits our write buffer: drain it first */
    /* everything the child needs is prepared here: it is a vfork child (see korb_spawn_run_r) */
    extern char **environ;
    char path[PATH_MAX];
    char *sh_argv[sizeof argv / sizeof argv[0] + 2];      /* no #! line: /bin/sh FILE ARGS…, as execvp does */
    char *const shell_argv[] = { (char *)"sh", (char *)"-c", cmd, NULL };
    int rerr = 0;
    if (!shell) {
        rerr = korb_spawn_resolve(argv[0], environ, path, sizeof path);
        size_t n = 0;
        sh_argv[n++] = (char *)"/bin/sh"; sh_argv[n++] = path;
        for (size_t i = 1; argv[i] != NULL && n + 1 < sizeof sh_argv / sizeof sh_argv[0]; i++) sh_argv[n++] = argv[i];
        sh_argv[n] = NULL;
    }
    const pid_t pid = vfork();
    if (pid < 0) { const int e = errno; close(fds[0]); close(fds[1]); close(efd[0]); close(efd[1]);
                   return korb_raise_errno(c, slots, e, "fork", ""); }
    if (pid == 0) {                                       /* only syscalls from here: our memory is shared */
        korb_child_reset_signals();
        close(fds[0]); close(efd[0]);
        if (fds[1] != 1) { dup2(fds[1], 1); close(fds[1]); }
        int e = rerr;
        if (shell) { execve("/bin/sh", shell_argv, environ); e = errno; }
        else if (rerr == 0) {
            execve(path, argv, environ);
            if (errno == ENOEXEC) execve("/bin/sh", sh_argv, environ);
            e = errno;
        }
        ssize_t wr = write(efd[1], &e, sizeof e);
        (void)wr;
        _exit(127);
    }
    close(fds[1]);
    close(efd[1]);
    int cerr = 0;
    if (read(efd[0], &cerr, sizeof cerr) != (ssize_t)sizeof cerr) cerr = 0;
    close(efd[0]);
    if (cerr != 0) {
        int raw = 0;
        close(fds[0]);
        waitpid(pid, &raw, 0);
        return korb_raise_errno(c, slots, cerr, NULL, argv[0] ? argv[0] : cmd);
    }
    /* Accumulate into a malloc'd buffer: no Ruby allocation until the child is
       done, so nothing can move underneath us. */
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (!buf) { close(fds[0]); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); }
    { const int fl = fcntl(fds[0], F_GETFL); if (fl >= 0) (void)fcntl(fds[0], F_SETFL, fl | O_NONBLOCK); }   /* park, don't stall the other threads */
    for (;;) {
        if (len + 4096 > cap) {
            char *nb = realloc(buf, cap * 2);
            if (!nb) break;
            buf = nb; cap *= 2;
        }
        const ssize_t r = read(fds[0], buf + len, cap - len);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 && korb_io_would_block(errno)) {
            struct pollfd pf; pf.fd = fds[0]; pf.events = POLLIN; pf.revents = 0;
            ssize_t ready = 0;
            const RESULT pr = korb_blop_poll_wait(c, slots, &pf, 1, -1.0, &ready);
            if (UNLIKELY(pr.state != KORB_NORMAL)) { free(buf); close(fds[0]); return pr; }
            continue;
        }
        if (r <= 0) break;
        len += (size_t)r;
    }
    close(fds[0]);
    int raw = 0; pid_t got;
    CHECK(korb_waitpid_park(c, slots, pid, 0, &raw, &got));
    CHECK(korb_status_make(c, slots, pid, raw));
    const RESULT sr = korb_str_new(c, slots, buf, (uint32_t)len);
    free(buf);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    /* CRuby tags the output with the default external encoding, not UTF-8 */
    slots[0] = sr.value;
    slots[1] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
    if (KORB_CLASS_P(slots[1])) {
        slots[2] = slots[1];
        const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "default_external", 16), 0, 0);
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        slots[2] = er.value;
        if (KORB_OBJECT_P(slots[2])) {
            const RESULT nr = korb_send(c, slots + 3, korb_intern_lit(c->vm, "name", 4), 0, 0);
            if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
            if (KORB_STRING_P(nr.value)) {
                char eb[64]; uint32_t el = VAL2STR(nr.value)->len;
                if (el >= sizeof eb) el = sizeof eb - 1;
                memcpy(eb, korb_str_ptr(VAL2STR(nr.value)), el); eb[el] = '\0';
                KORB_STR_ENC_SET(slots[0], korb_enc_index_pub(c->vm, eb));   /* slots[0] survived the sends */
            }
        }
    }
    return RESULT_OK(slots[0]);
}

/* Process.kill(sig, *pids) → the number of signalled processes.  A negative
 * signal number, or a name with a leading '-', targets each pid's process group
 * instead; kill(2) spells that as a negative pid. */
static RESULT korb_m_process_kill(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) < 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2+)", (unsigned)KORB_SLICE_LEN(a));
    int sig = 0;
    bool group = false;
    const korb_value sv = KORB_SLICE_GET(a, 0);
    if (FIXNUM_P(sv)) {
        CHECK(korb_num2int(c, slots, sv, &sig));          /* FIX2INT: RangeError outside int */
        if (sig < 0) { sig = -sig; group = true; }
    } else {
        char nm[32];
        korb_value sn = sv;
        if (KORB_OBJECT_P(sn)) {                          /* a #to_str-able name (CRuby's rb_check_string_type) */
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            if (korb_responds_to(c, sn, to_str)) {
                slots[0] = sn;
                sn = UNWRAP(korb_send(c, slots + 1, to_str, 0, 0));
            }
        }
        if (!korb_signal_name_arg(c, sn, nm, sizeof nm))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bad signal type %s", KORB_SLICE_GET(a, 0) == KORB_NIL ? "NilClass" : KORB_SLICE_GET(a, 0) == KORB_TRUE ? "TrueClass" : KORB_SLICE_GET(a, 0) == KORB_FALSE ? "FalseClass" : korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        const char *base = nm;
        if (*base == '-') { group = true; base++; }
        sig = strcmp(base, "0") == 0 ? 0 : korb_signo_of_name(base);
        if (sig < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unsupported signal 'SIG%s'", strncmp(base, "SIG", 3) == 0 ? base + 3 : base);
    }
    uint32_t n = 0;
    for (uint32_t i = 1; i < KORB_SLICE_LEN(a); i++) {
        korb_sword_t pid_arg = 0;
        CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, i), &pid_arg));
        const pid_t target = group ? (pid_t)-pid_arg : (pid_t)pid_arg;
        /* a group send reaches us too, but only kill(2) reaches the others; our
           own copy stays pending (blocked) until the next check point */
        if (!group && target == getpid()) CHECK(korb_kill_self(c, slots, sig));   /* deliver to ourselves, don't die */
        else if (kill(target, sig) != 0) return korb_raise_errno(c, slots, errno, NULL, NULL);
        n++;
    }
    return RESULT_OK(LONG2FIX(n));
}

/* A forked child's uncaught `exc`: its exit status, reported unless CRuby is
 * quiet about it; *die_sig = the signal it should end by instead (or 0). */
static RESULT korb_fork_hook_result(CTX *c, korb_value *slots, const RESULT fr, const pid_t parent, const korb_value *link, const char *frame);   /* fwd */
static int korb_child_uncaught(CTX *c, korb_value exc, int *die_sig, bool *report) {
    *report = false;
    const int se = korb_system_exit_status(c, exc);      /* exit(n) in the block: n is the status */
    if (se >= 0) return se;
    bool quiet = false;
    *die_sig = korb_uncaught_signo(c, exc, &quiet);
    *report = !quiet;
    return 1;
}

/* `report`: the escaped exception, written after at_exit to $stderr (CRuby's ruby_cleanup), or nil */
void korb_drain_at_exit_forked(void);   /* korb_runtime.c */
static _Noreturn void korb_child_end(CTX *c, korb_value *slots, int status, int die_sig, const korb_value report) {
    slots[0] = report;                                   /* rooted across the at_exit blocks */
    korb_drain_at_exit_forked();
    int hsig = 0;
    const int hs = korb_drain_at_exit_x(c, slots + 1, NULL, &hsig);
    if (hs >= 0) status = hs;                            /* a handler's exit wins */
    if (hsig > 0) die_sig = hsig;
    if (slots[0] != KORB_NIL) korb_report_uncaught_detailed(c, slots + 1, slots[0]);   /* even after a handler's exit (CRuby) */
    korb_io_flush_std(c->vm);
    if (die_sig > 0) korb_die_by_signal(die_sig);
    _exit(status);
}

/* IO.popen(cmd, mode = "r") [ { |io| ... } ] — pipe + fork + exec, so the IO
 * carries the child's #pid and #close reaps it into $?.  `cmd` is one positional
 * (String or argv Array); an env Hash may precede it and an options Hash follow. */
static RESULT korb_m_io_s_popen(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                struct Node *block, korb_value *def_env, korb_value *captured_self) {
    uint32_t lo = 0, hi = KORB_SLICE_LEN(a);
    if (hi > 0 && KORB_HASH_P(KORB_SLICE_GET(a, 0))) lo = 1;
    if (hi > lo && KORB_HASH_P(KORB_SLICE_GET(a, hi - 1))) hi--;
    if (UNLIKELY(hi <= lo || hi - lo > 2)) {             /* rb_io_s_popen: rb_error_arity(argc + ex, 1 + ex, 2 + ex), ex = a trailing options Hash */
        const uint32_t ex = hi < KORB_SLICE_LEN(a) ? 1u : 0u;
        return korb_raise_argc(c, slots, hi - lo + ex, 1 + ex, 2 + ex);
    }
    char mode[16] = "r";
    char modestr[64] = "";                               /* "r:ext:int" in full: the prelude resolves the encodings */
    if (hi - lo >= 2) {
        korb_value mv = KORB_SLICE_GET(a, lo + 1);
        if (mv != KORB_NIL) CHECK(korb_io_mode_coerce(c, slots, &mv, mode, sizeof mode));   /* #to_str / #to_int */
        if (FIXNUM_P(mv)) {
            const unsigned int flags = (unsigned int)FIX2LONG(mv);
            if (flags & O_EXCL)
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "exclusive access mode is not supported");
            if ((flags & O_ACCMODE) == O_ACCMODE)
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access oflags 0x%x", flags);
        }
        if (strchr(mode, 'x'))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "exclusive access mode is not supported");
        if (KORB_STRING_P(mv)) {
            uint32_t ml; const char *const ms = korb_str_cstr_len(mv, &ml);
            if (memchr(ms, ':', ml) != NULL && ml < sizeof modestr) { memcpy(modestr, ms, ml); modestr[ml] = '\0'; }
        }
    }
    /* `IO.popen("-")` forks without exec: the child continues here and gets nil
     * back, with the pipe wired to its std stream. */
    bool dash = false;
    {
        const korb_value cv = KORB_SLICE_GET(a, lo);
        if (KORB_STRING_P(cv)) {
            uint32_t cl; const char *const cs = korb_str_cstr_len(cv, &cl);
            dash = (cl == 1 && cs[0] == '-');
        }
    }
    /* `[cmd…, exec-opts], mode, io-opts` puts a Hash at both ends; the plan
     * builder only reads one, so fold them together first (it skips IO-only
     * keys itself).  Done before av is filled: this is the one allocation. */
    korb_value merged = KORB_NIL;
    if (!dash) {
        const korb_value cmdv0 = KORB_SLICE_GET(a, lo);
        const uint32_t cn0 = KORB_ARRAY_P(cmdv0) ? VAL2ARY(cmdv0)->len : 0;
        const korb_value inner = cn0 ? korb_ary_ptr(VAL2ARY(cmdv0))[cn0 - 1] : KORB_NIL;
        if (KORB_HASH_P(inner) && korb_hash_find(VAL2HASH(inner), ID2SYM(korb_intern_lit(c->vm, "exception", 9))) >= 0)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "exception option is not allowed");   /* the command Array's own options; popen's outer exception: is only validated */
        if (KORB_HASH_P(inner) && korb_hash_find(VAL2HASH(inner), ID2SYM(korb_intern_lit(c->vm, "perm", 4))) >= 0)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong exec option symbol: perm");
        if (hi < KORB_SLICE_LEN(a) && KORB_HASH_P(inner)) {
            slots[0] = inner;
            slots[1] = KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1);
            slots[2] = UNWRAP(korb_hash_new(c, slots + 2, VAL2HASH(slots[0])->len + VAL2HASH(slots[1])->len));
            for (uint32_t w = 0; w <= 1; w++) {
                for (uint32_t i = 0; ; i++) {
                    const KorbHash *const h = VAL2HASH(slots[w]);
                    if (i >= h->len) break;
                    slots[3] = korb_hash_pairs(h)[2 * i];
                    if (w == 1 && SYMBOL_P(slots[3])) {   /* the same exec option in both Hashes: rb_execarg_addopt refuses the second */
                        static const char *const once[] = { "pgroup", "umask", "chdir", "uid", "gid", "close_others", "unsetenv_others" };
                        const char *const kn = korb_sym_name(c->vm, SYM2ID(slots[3]));
                        for (size_t q = 0; q < sizeof once / sizeof once[0]; q++) {
                            if (strcmp(kn, once[q]) == 0 && korb_hash_find(VAL2HASH(slots[2]), slots[3]) >= 0)
                                return korb_raise(c, slots + 4, KORB_E_ARGUMENT, 0, "%s option specified twice", kn);
                        }
                    }
                    CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[2]), KORB_REF_AT(&slots[3]),
                                        korb_hash_pairs(VAL2HASH(slots[w]))[2 * i + 1]));
                }
            }
            merged = slots[2];
        }
    }
    KORB_SPAWN_PLAN plan = {0};
    if (!dash) {
        /* Re-slice to (env?, cmd…, opts?) so the plan builder sees no mode word.  For
         * IO.popen an Array command IS the argv list (unlike spawn's [cmd, argv0]),
         * so expand it. */
        /* the plan builder dispatches #to_path / #to_io, so the argument slice
         * must live in scanned slots — a C array would go stale under a move */
        uint32_t an = 0;
        const korb_value cmdv = KORB_SLICE_GET(a, lo);
        const korb_value merged_v = merged;
        if (lo == 1) slots[an++] = KORB_SLICE_GET(a, 0);
        if (KORB_ARRAY_P(cmdv)) {
            const uint32_t cn = VAL2ARY(cmdv)->len;
            for (uint32_t i = 0; i < cn; i++) slots[an++] = korb_ary_ptr(VAL2ARY(cmdv))[i];
            if (merged_v != KORB_NIL) slots[an - 1] = merged_v;      /* replaces the array's own opts Hash */
        } else {
            slots[an++] = cmdv;
        }
        if (hi < KORB_SLICE_LEN(a) && merged_v == KORB_NIL) slots[an++] = KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1);
        CHECK(korb_spawn_plan_build_x(c, slots + an, KORB_SLICE_MAKE(slots, an), &plan, KORB_ARRAY_P(cmdv), true, true));
    }

    const bool reading = (mode[0] == 'r');
    const bool duplex = strchr(mode, '+') != NULL;       /* "r+" — the parent both reads and writes */
    int fds[2];
    /* A duplex popen needs traffic in both directions over ONE parent fd, which a
     * pipe(2) cannot give; a socketpair can (the child gets the peer as both its
     * stdin and stdout). */
    if (duplex) {
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0)
            return korb_raise_errno(c, slots, errno, "socketpair", "");
    } else if (pipe(fds) != 0) {
        return korb_raise_errno(c, slots, errno, "pipe", "");
    }
    /* The child gets the raw end it needs; ours stays close-on-exec. */
    (void)fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    pid_t pid;
    if (dash) {
        korb_io_flush_std(c->vm);   /* the child would otherwise re-emit our buffer */
        const pid_t parent = getpid();
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Process", 7));   /* through Process._fork: a hook sees it (Feature #17795) */
        const RESULT fr = korb_fork_hook_result(c, slots + 1, korb_send(c, slots + 1, korb_intern_lit(c->vm, "_fork", 5), 0, 0), parent, a.p - 3, "IO.popen");
        if (UNLIKELY(fr.state != KORB_NORMAL)) { close(fds[0]); close(fds[1]); return fr; }
        if (UNLIKELY(!FIXNUM_P(fr.value))) { close(fds[0]); close(fds[1]); return korb_raise_no_int(c, slots, fr.value); }
        pid = (pid_t)FIX2LONG(fr.value);
        if (pid == 0) {                                  /* child: nil back, pipe as its std stream (_fork reset the threads) */
            const int keep = duplex ? fds[1] : fds[reading ? 1 : 0];
            const int drop = duplex ? fds[0] : fds[reading ? 0 : 1];
            if (duplex) { (void)dup2(keep, 0); (void)dup2(keep, 1); }
            else (void)dup2(keep, reading ? 1 : 0);
            if (keep > 2) close(keep);
            if (drop > 2) close(drop);
            korb_io_std_rep(c->vm, 1)->sync = 1;          /* CRuby synchronizes the child's stdout: `puts; exit!` arrives */
            if (block == NULL) return RESULT_OK(KORB_NIL);
            slots[0] = KORB_NIL;
            /* CRuby's rb_protect(rb_yield) + _exit(0): whatever ends the block (exit, raise, throw, a signal) is
             * dropped and at_exit does not run; only exit! keeps its status */
            (void)korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
            korb_io_flush_std(c->vm);
            _exit(0);
        }
    } else {
        /* The pipe redirect is applied BEFORE the option ones, so `err: [:child, :out]`
         * (mspec's 2>&1) sees the pipe as the child's stdout, not our terminal. */
        const uint32_t pipe_n = duplex ? 2u : 1u;
        if (plan.nredir + pipe_n > sizeof plan.redir / sizeof plan.redir[0]) {
            close(fds[0]); close(fds[1]);
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too many redirects");
        }
        memmove(&plan.redir[pipe_n], &plan.redir[0], plan.nredir * sizeof plan.redir[0]);
        plan.nredir += pipe_n;
        if (duplex) {
            struct korb_redir *const r0 = &plan.redir[0];
            r0->from = 0; r0->to = fds[1]; r0->path[0] = '\0'; r0->oflags = 0; r0->child = r0->shared = false;
            struct korb_redir *const r1 = &plan.redir[1];
            r1->from = 1; r1->to = fds[1]; r1->path[0] = '\0'; r1->oflags = 0; r1->child = r1->shared = false;
        } else {
            (void)fcntl(fds[reading ? 0 : 1], F_SETFD, FD_CLOEXEC);
            struct korb_redir *const r = &plan.redir[0];
            r->from = reading ? 1 : 0;
            r->to = fds[reading ? 1 : 0];
            r->path[0] = '\0'; r->oflags = 0; r->child = r->shared = false;
        }
        const RESULT rr = korb_spawn_resolve_child(c, slots, &plan);
        if (UNLIKELY(rr.state != KORB_NORMAL)) { close(fds[0]); close(fds[1]); return rr; }
        korb_io_flush_std(c->vm);   /* the child inherits our write buffer: drain it first */
        int cerr = 0, fail_at = 0;
        RESULT intr;
        pid = korb_spawn_run_r(c, slots, &plan, &cerr, &fail_at, &intr);
        if (UNLIKELY(intr.state != KORB_NORMAL)) { close(fds[0]); close(fds[1]); return intr; }
        if (pid > 0 && cerr != 0) {                     /* exec failed: CRuby raises, e.g. EACCES */
            close(fds[0]); close(fds[1]);
            int raw = 0; pid_t got;
            CHECK(korb_waitpid_park(c, slots, pid, 0, &raw, &got));
            if (got == pid) CHECK(korb_status_make(c, slots, pid, raw));
            return korb_raise_errno(c, slots, cerr, NULL, korb_spawn_fail_name(&plan, fail_at));
        }
    }
    if (pid < 0) { close(fds[0]); close(fds[1]); return korb_raise_errno(c, slots, errno, "fork", ""); }
    close(duplex ? fds[1] : fds[reading ? 1 : 0]);
    slots[0] = UNWRAP(korb_io_make(c, slots, KORB_REF_GET(self),
                                   duplex ? fds[0] : fds[reading ? 0 : 1],
                                   duplex ? 3 : (reading ? 1 : 2)));
    korb_io_set_nonblock(korb_io_rep(c, slots[0]));   /* our end only; the child got the other */
    korb_io_rep(c, slots[0])->sync = 1;                /* popen is FMODE_SYNC in CRuby */
    if (duplex) korb_io_rep(c, slots[0])->popen_duplex = 1;
    korb_ref io = KORB_REF_AT(&slots[0]);
    CHECK(korb_ivar_set(c, slots + 1, io, ID2SYM(korb_intern_lit(c->vm, "@__io_pid", 9)), LONG2FIX(pid)));
    CHECK(korb_io_capture_default_internal(c, slots + 1, io));   /* the pair resolves against the defaults at popen time */
    if (hi < KORB_SLICE_LEN(a)) {                    /* encoding: / autoclose: → the prelude */
        slots[1] = KORB_REF_GET(io);
        slots[2] = KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1);
        if (KORB_HASH_P(slots[2])) CHECK(korb_send(c, slots + 3, korb_intern_lit(c->vm, "__apply_open_opts", 17), 0, 1));
    }
    if (reading && KORB_DEFEXT_INCOMPAT(c) && !strchr(mode, 'b')) {   /* default_external is ASCII-incompatible: a text read end needs binmode */
        slots[1] = KORB_REF_GET(io);
        CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "__check_defext_binmode", 22), 0, 0));
    }
    if (strchr(mode, 'b'))
        CHECK(korb_ivar_set(c, slots + 1, io, ID2SYM(korb_io_bin_mid(c)), KORB_TRUE));
    if (modestr[0] != '\0') {
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, modestr, (uint32_t)strlen(modestr)));
        CHECK(korb_ivar_set(c, slots + 2, io, ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)), slots[1]));
    }
    if (korb_mode_univ(mode)) korb_io_rep(c, KORB_REF_GET(io))->univ = 1;   /* popen "rt" */
    if (block == NULL) return RESULT_OK(KORB_REF_GET(io));
    slots[1] = KORB_REF_GET(io);
    RESULT br = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
    slots[1] = br.value;                        /* root across close's GC */
    slots[2] = KORB_REF_GET(io);
    RESULT cr = korb_send(c, slots + 3, korb_intern_lit(c->vm, "close", 5), 0, 0);
    if (br.state != KORB_NORMAL) { br.value = slots[1]; return br; }
    if (cr.state != KORB_NORMAL) return cr;
    return RESULT_OK(slots[1]);
}

/* ---- resource limits ------------------------------------------------------ */

static const struct { const char *name; int res; } korb_rlimit_tab[] = {
    { "RLIMIT_CPU", RLIMIT_CPU }, { "RLIMIT_FSIZE", RLIMIT_FSIZE },
    { "RLIMIT_DATA", RLIMIT_DATA }, { "RLIMIT_STACK", RLIMIT_STACK },
    { "RLIMIT_CORE", RLIMIT_CORE }, { "RLIMIT_NOFILE", RLIMIT_NOFILE },
    { "RLIMIT_AS", RLIMIT_AS },
#ifdef RLIMIT_RSS
    { "RLIMIT_RSS", RLIMIT_RSS },
#endif
#ifdef RLIMIT_NPROC
    { "RLIMIT_NPROC", RLIMIT_NPROC },
#endif
#ifdef RLIMIT_MEMLOCK
    { "RLIMIT_MEMLOCK", RLIMIT_MEMLOCK },
#endif
#ifdef RLIMIT_SIGPENDING
    { "RLIMIT_SIGPENDING", RLIMIT_SIGPENDING },
#endif
#ifdef RLIMIT_MSGQUEUE
    { "RLIMIT_MSGQUEUE", RLIMIT_MSGQUEUE },
#endif
#ifdef RLIMIT_NICE
    { "RLIMIT_NICE", RLIMIT_NICE },
#endif
#ifdef RLIMIT_RTPRIO
    { "RLIMIT_RTPRIO", RLIMIT_RTPRIO },
#endif
#ifdef RLIMIT_RTTIME
    { "RLIMIT_RTTIME", RLIMIT_RTTIME },
#endif
};

/* __rlimit_table → { "RLIMIT_CORE" => 4, ... } plus RLIM_INFINITY under "INFINITY". */
static RESULT korb_m_rlimit_table(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, 24));
    korb_ref h = KORB_REF_AT(&slots[0]);
    for (size_t i = 0; i < sizeof korb_rlimit_tab / sizeof korb_rlimit_tab[0]; i++) {
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, korb_rlimit_tab[i].name,
                                       (uint32_t)strlen(korb_rlimit_tab[i].name)));
        CHECK(korb_hash_set(c, slots + 2, h, KORB_REF_AT(&slots[1]), LONG2FIX(korb_rlimit_tab[i].res)));
    }
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, "INFINITY", 8));
    CHECK(korb_hash_set(c, slots + 2, h, KORB_REF_AT(&slots[1]), LONG2FIX((korb_sword_t)RLIM_INFINITY)));
    return RESULT_OK(KORB_REF_GET(h));
}

/* __process_times() → [utime, stime, cutime, cstime] in seconds (getrusage(2)). */
static RESULT korb_m_process_times(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    struct rusage ru, rc;
    const bool ok_self = getrusage(RUSAGE_SELF, &ru) == 0;
    const bool ok_kids = getrusage(RUSAGE_CHILDREN, &rc) == 0;
    const double t[4] = {
        ok_self ? (double)ru.ru_utime.tv_sec + (double)ru.ru_utime.tv_usec / 1e6 : 0.0,
        ok_self ? (double)ru.ru_stime.tv_sec + (double)ru.ru_stime.tv_usec / 1e6 : 0.0,
        ok_kids ? (double)rc.ru_utime.tv_sec + (double)rc.ru_utime.tv_usec / 1e6 : 0.0,
        ok_kids ? (double)rc.ru_stime.tv_sec + (double)rc.ru_stime.tv_usec / 1e6 : 0.0,
    };
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref ar = KORB_REF_AT(&slots[0]);
    for (int i = 0; i < 4; i++) {
        slots[1] = UNWRAP(korb_float_new(c, slots + 1, t[i]));
        CHECK(korb_ary_push_val(c, slots + 2, ar, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(ar));
}

/* __getpriority(which, who) → the nice value (getpriority(2); errno 0-reset so a
 * legitimate -1 is not mistaken for failure). */
static RESULT korb_m_getpriority(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t which, who;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &which));
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 1), &who));
    errno = 0;
    const int pr = getpriority((int)which, (id_t)who);
    if (pr == -1 && errno != 0) return korb_raise_errno(c, slots, errno, NULL, NULL);
    return RESULT_OK(LONG2FIX((korb_sword_t)pr));
}
/* __setpriority(which, who, prio) → 0 */
static RESULT korb_m_setpriority(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t which, who, prio;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &which));
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 1), &who));
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 2), &prio));
    if (setpriority((int)which, (id_t)who, (int)prio) != 0)
        return korb_raise_errno(c, slots, errno, NULL, NULL);
    return RESULT_OK(LONG2FIX(0));
}

/* __getrlimit(resource) → [soft, hard] */
static RESULT korb_m_getrlimit(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t res;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &res));
    struct rlimit rl;
    if (getrlimit((int)res, &rl) != 0)
        return korb_raise_errno(c, slots, errno, NULL, "getrlimit");
    slots[0] = UNWRAP(korb_ary_new(c, slots, 2));
    korb_ref ar = KORB_REF_AT(&slots[0]);
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX((korb_sword_t)rl.rlim_cur)));
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX((korb_sword_t)rl.rlim_max)));
    return RESULT_OK(KORB_REF_GET(ar));
}

/* __setrlimit(resource, soft[, hard]) → nil */
static RESULT korb_m_setrlimit(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    for (uint32_t i = 1; i < KORB_SLICE_LEN(a) && i < 3; i++)   /* NUM2RLIM */
        if (KORB_BIGNUM_P(KORB_SLICE_GET(a, i))) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
    korb_value rv = KORB_SLICE_GET(a, 0), cur = KORB_SLICE_GET(a, 1);
    if (korb_proc_float_fits(rv)) rv = LONG2FIX((long)korb_float_val(rv));   /* NUM2INT / NUM2RLIM: a Float truncates */
    if (korb_proc_float_fits(cur)) cur = LONG2FIX((long)korb_float_val(cur));
    if (!FIXNUM_P(rv) || !FIXNUM_P(cur))
        return korb_raise_no_int(c, slots, FIXNUM_P(rv) ? cur : rv);
    struct rlimit rl;
    const int res = (int)FIX2LONG(rv);
    if (getrlimit(res, &rl) != 0) return korb_raise_errno(c, slots, errno, NULL, "getrlimit");
    rl.rlim_cur = (rlim_t)FIX2LONG(cur);
    if (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2)))
        rl.rlim_max = (rlim_t)FIX2LONG(KORB_SLICE_GET(a, 2));
    if (setrlimit(res, &rl) != 0) return korb_raise_errno(c, slots, errno, NULL, "setrlimit");
    return RESULT_OK(KORB_NIL);
}

/* Copy a String argument into a NUL-terminated stack buffer (nil → ""). */
static bool korb_cstr_arg(korb_value v, char *buf, size_t cap) {
    if (v == KORB_NIL) { buf[0] = '\0'; return true; }
    if (!KORB_STRING_P(v)) return false;
    uint32_t n; const char *const s = korb_str_cstr_len(v, &n);
    if (n >= cap) n = (uint32_t)cap - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    return true;
}

/* __process_test(cmd_char, path[, path2]) — Kernel#test's file predicates. */
static RESULT korb_m_process_test(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value cv = KORB_SLICE_GET(a, 0);
    int cmd = 0;
    if (FIXNUM_P(cv)) cmd = (int)FIX2LONG(cv);
    else if (KORB_STRING_P(cv) && VAL2STR(cv)->len >= 1) cmd = (unsigned char)korb_str_ptr(VAL2STR(cv))[0];
    else if (korb_proc_float_fits(cv)) cmd = (int)korb_float_val(cv);   /* NUM2CHR: a Float truncates */
    else return korb_proc_int_err(c, slots, cv);
    char path[4096];
    if (!korb_cstr_arg(KORB_SLICE_GET(a, 1), path, sizeof path))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 1), "String");
    struct stat st;
    const bool ok = stat(path, &st) == 0;
    struct stat lst;
    const bool lok = lstat(path, &lst) == 0;
    switch (cmd) {
      case 'e': return RESULT_OK(ok ? KORB_TRUE : KORB_FALSE);
      case 'f': return RESULT_OK((ok && S_ISREG(st.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'd': return RESULT_OK((ok && S_ISDIR(st.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'l': return RESULT_OK((lok && S_ISLNK(lst.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'p': return RESULT_OK((ok && S_ISFIFO(st.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'S': return RESULT_OK((ok && S_ISSOCK(st.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'b': return RESULT_OK((ok && S_ISBLK(st.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'c': return RESULT_OK((ok && S_ISCHR(st.st_mode)) ? KORB_TRUE : KORB_FALSE);
      case 'r': case 'R': return RESULT_OK(access(path, R_OK) == 0 ? KORB_TRUE : KORB_FALSE);
      case 'w': case 'W': return RESULT_OK(access(path, W_OK) == 0 ? KORB_TRUE : KORB_FALSE);
      case 'x': case 'X': return RESULT_OK(access(path, X_OK) == 0 ? KORB_TRUE : KORB_FALSE);
      case 'z': return RESULT_OK((ok && st.st_size == 0) ? KORB_TRUE : KORB_FALSE);
      case 's': return RESULT_OK((ok && st.st_size > 0) ? LONG2FIX((korb_sword_t)st.st_size) : KORB_NIL);
      case 'u': return RESULT_OK((ok && (st.st_mode & S_ISUID)) ? KORB_TRUE : KORB_FALSE);
      case 'g': return RESULT_OK((ok && (st.st_mode & S_ISGID)) ? KORB_TRUE : KORB_FALSE);
      case 'k': return RESULT_OK((ok && (st.st_mode & S_ISVTX)) ? KORB_TRUE : KORB_FALSE);
      case 'o': return RESULT_OK((ok && st.st_uid == geteuid()) ? KORB_TRUE : KORB_FALSE);
      case 'O': return RESULT_OK((ok && st.st_uid == getuid()) ? KORB_TRUE : KORB_FALSE);
      case 'G': {                                        /* the effective gid or a supplementary group (File.grpowned?) */
        if (!ok) return RESULT_OK(KORB_FALSE);
        if (st.st_gid == getegid()) return RESULT_OK(KORB_TRUE);
        gid_t groups[256];
        const int n = getgroups((int)(sizeof groups / sizeof groups[0]), groups);
        for (int i = 0; i < n; i++) if (groups[i] == st.st_gid) return RESULT_OK(KORB_TRUE);
        return RESULT_OK(KORB_FALSE);
      }
      case 'M': case 'A': case 'C': {
        if (!ok) return korb_raise_errno(c, slots, ENOENT, "stat", path);
        /* File.{m,a,c}time に委譲: 秒だけの Time.at では sub-second が落ちる */
        const char *const m = cmd == 'M' ? "mtime" : cmd == 'A' ? "atime" : "ctime";
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "File", 4));
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, path, (uint32_t)strlen(path)));
        return korb_send(c, slots + 2, korb_intern(c->vm, m, (uint32_t)strlen(m)), 0, 1);
      }
      default: break;
    }
    /* two-path comparisons */
    if (cmd == '=' || cmd == '<' || cmd == '>' || cmd == '-') {
        char p2[4096];
        if (KORB_SLICE_LEN(a) < 3 || !korb_cstr_arg(KORB_SLICE_GET(a, 2), p2, sizeof p2))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
        struct stat s2;
        if (!ok || stat(p2, &s2) != 0) return korb_raise_errno(c, slots, ENOENT, "stat", path);
        if (cmd == '=') return RESULT_OK(st.st_mtime == s2.st_mtime ? KORB_TRUE : KORB_FALSE);
        if (cmd == '<') return RESULT_OK(st.st_mtime <  s2.st_mtime ? KORB_TRUE : KORB_FALSE);
        if (cmd == '>') return RESULT_OK(st.st_mtime >  s2.st_mtime ? KORB_TRUE : KORB_FALSE);
        return RESULT_OK((st.st_dev == s2.st_dev && st.st_ino == s2.st_ino) ? KORB_TRUE : KORB_FALSE);
    }
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown command '%c'", (char)cmd);
}

static RESULT korb_m_process_getpgid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    int pid = 0;
    if (KORB_SLICE_LEN(a) != 1) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)", KORB_SLICE_LEN(a));
    CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 0), &pid));   /* NUM2PIDT */
    const pid_t g = getpgid((pid_t)pid);
    if (g < 0) return korb_raise_errno(c, slots, errno, NULL, NULL);
    return RESULT_OK(LONG2FIX(g));
}
static RESULT korb_m_process_getsid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    int pid = 0;
    if (KORB_SLICE_LEN(a) != 1) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)", KORB_SLICE_LEN(a));
    CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 0), &pid));
    const pid_t g = getsid((pid_t)pid);
    if (g < 0) return korb_raise_errno(c, slots, errno, NULL, NULL);
    return RESULT_OK(LONG2FIX(g));
}
static RESULT korb_m_process_setpgid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t pid = 0, pg = 0;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &pid));
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 1), &pg));
    if (setpgid((pid_t)pid, (pid_t)pg) < 0)
        return korb_raise_errno(c, slots, errno, NULL, NULL);
    return RESULT_OK(LONG2FIX(0));
}
/* __set_id(which, id) — which: 0 uid, 1 euid, 2 gid, 3 egid. */
static RESULT korb_m_process_set_id(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const long which = FIX2LONG(KORB_SLICE_GET(a, 0));
    const long id = FIX2LONG(KORB_SLICE_GET(a, 1));
    int r = -1;
    const char *nm = "setuid";
    switch (which) {
      case 0: r = setuid((uid_t)id); nm = "setuid"; break;
      case 1: r = seteuid((uid_t)id); nm = "seteuid"; break;
      case 2: r = setgid((gid_t)id); nm = "setgid"; break;
      default: r = setegid((gid_t)id); nm = "setegid"; break;
    }
    if (r != 0) return korb_raise_errno(c, slots, errno, nm, "");
    return RESULT_OK(LONG2FIX(id));
}
/* __set_reid(which, rid, eid) — which: 0 setreuid, 1 setregid. */
static RESULT korb_m_process_set_reid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const long which = FIX2LONG(KORB_SLICE_GET(a, 0));
    const long r0 = FIX2LONG(KORB_SLICE_GET(a, 1)), e0 = FIX2LONG(KORB_SLICE_GET(a, 2));
    const int r = which == 0 ? setreuid((uid_t)r0, (uid_t)e0) : setregid((gid_t)r0, (gid_t)e0);
    if (r != 0) return korb_raise_errno(c, slots, errno, which == 0 ? "setreuid" : "setregid", "");
    return RESULT_OK(KORB_NIL);
}
/* __set_resid(which, r, e, s) — which: 0 setresuid, 1 setresgid (Process::Sys). */
static RESULT korb_m_process_set_resid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const long which = FIX2LONG(KORB_SLICE_GET(a, 0));
    const long r0 = FIX2LONG(KORB_SLICE_GET(a, 1)), e0 = FIX2LONG(KORB_SLICE_GET(a, 2)), s0 = FIX2LONG(KORB_SLICE_GET(a, 3));
    const int r = which == 0 ? setresuid((uid_t)r0, (uid_t)e0, (uid_t)s0) : setresgid((gid_t)r0, (gid_t)e0, (gid_t)s0);
    if (r != 0) return korb_raise_errno(c, slots, errno, NULL, NULL);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_process_setsid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    const pid_t s = setsid();
    if (s < 0) return korb_raise_errno(c, slots, errno, "setsid", "");
    return RESULT_OK(LONG2FIX(s));
}
/* Process.pid must re-read: $$ is captured at boot and is stale after fork. */
/* cached like CRuby's: AR's pool asks every request, and getpid(2) is a syscall */
static RESULT korb_m_process_getpid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)self; (void)a;
    if (UNLIKELY(c->vm->pid_cache == 0)) c->vm->pid_cache = (int32_t)getpid();
    return RESULT_OK(LONG2FIX((korb_sword_t)c->vm->pid_cache));
}

/* true / false / nil only — CRuby's rb_bool_expected. */
static RESULT korb_bool_arg(CTX *c, korb_value *slots, korb_value v, const char *name, int *out) {
    if (v == KORB_TRUE)  { *out = 1; return RESULT_OK(KORB_NIL); }
    if (v == KORB_FALSE || v == KORB_NIL) { *out = 0; return RESULT_OK(KORB_NIL); }
    char *b = NULL; size_t bl = 0;
    FILE *ms = open_memstream(&b, &bl);
    if (ms) { korb_fprint_inspect(c, ms, v); fclose(ms); }
    char ib[128]; snprintf(ib, sizeof ib, "%s", b ? b : "?"); free(b);
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true or false as %s: %s", name, ib);
}

/* Process.daemon(nochdir = false, noclose = false) — fork, let the parent leave
 * without running at_exit, then detach the child from its controlling tty. */
static RESULT korb_m_process_daemon(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    int nochdir = 0, noclose = 0;
    if (KORB_SLICE_LEN(a) >= 1) CHECK(korb_bool_arg(c, slots, KORB_SLICE_GET(a, 0), "nochdir", &nochdir));
    if (KORB_SLICE_LEN(a) >= 2) CHECK(korb_bool_arg(c, slots, KORB_SLICE_GET(a, 1), "noclose", &noclose));
    korb_io_flush_std(c->vm);
    const pid_t pid = fork();
    if (pid < 0) return korb_raise_errno(c, slots, errno, "fork", "");
    if (pid > 0) _exit(0);                          /* parent: no at_exit handlers */
    korb_fork_child_threads(c->vm);
    if (setsid() < 0) return korb_raise_errno(c, slots, errno, "setsid", "");
    if (!nochdir && chdir("/") != 0) return korb_raise_errno(c, slots, errno, "chdir", "/");
    if (!noclose) {
        const int nfd = open("/dev/null", O_RDWR);
        if (nfd < 0) return korb_raise_errno(c, slots, errno, "open", "/dev/null");
        for (int i = 0; i <= 2; i++) (void)dup2(nfd, i);
        if (nfd > 2) close(nfd);
    }
    return RESULT_OK(LONG2FIX(0));
}

/* __signal_trap(sig, command) → the previous command String.
 * "IGNORE"/"SIG_IGN" and "DEFAULT"/"SIG_DFL" are installed for real; a Proc or
 * "" is accepted and the signal ignored, because koruby has no safe point to run
 * Ruby from a signal handler yet (see docs/todo.md).  Without this a spec that
 * signals its own process just kills the interpreter. */
static RESULT korb_m_signal_trap(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int sig = korb_signo_of(c, KORB_SLICE_GET(a, 0));
    if (sig < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unsupported signal");
    if (sig == 0 || sig == SIGKILL || sig == SIGSTOP)   /* not trappable */
        return korb_str_new(c, slots, "DEFAULT", 7);
    const korb_value cmd = KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    bool dflt = false, sysdflt = false;
    if (KORB_STRING_P(cmd)) {
        uint32_t n; const char *p = korb_str_cstr_len(cmd, &n);
        dflt = (n == 7 && !memcmp(p, "DEFAULT", 7)) || (n == 7 && !memcmp(p, "SIG_DFL", 7));
        sysdflt = n == 14 && !memcmp(p, "SYSTEM_DEFAULT", 14);
    }
    void (*prev)(int) = signal(sig, (dflt || sysdflt) ? SIG_DFL : SIG_IGN);
    if (sig == SIGPIPE && dflt) korb_sigpipe_catch();   /* CRuby's DEFAULT here is its own no-op, not death (SYSTEM_DEFAULT is death) */
    const char *pname = prev == SIG_DFL ? "DEFAULT" : prev == SIG_IGN ? "IGNORE" : "DEFAULT";
    return korb_str_new(c, slots, pname, (uint32_t)strlen(pname));
}





/* Kernel#fork / Process.fork — fork(2).  With a block the child runs it and
 * exits with 0 (or 1 on an uncaught exception); the parent gets the pid.
 * Without a block the child gets nil, the parent the pid. */
/* In the child only the forking thread survives (CRuby): every other green
 * thread is marked dead, its pending blop dropped, and the run queue emptied. */
static void korb_blop_cancel(struct korb_vm *vm, struct korb_blop *b, int neg_errno);   /* fwd (thread.c) */
static void korb_blop_engine_atfork(struct korb_vm *vm);   /* fwd (thread.c) */
static void korb_fork_child_threads(struct korb_vm *vm) {
    korb_blop_engine_atfork(vm);   /* first: cancelling a parked blop must not touch the parent's epoll set / ring */
    if (vm->running_fiber != NULL) {   /* rb_fiber_atfork: the root now, so a finished transfer comes back to it */
        vm->running_fiber->fork_root = 1;
        vm->running_fiber->transferred = 0;
    }
    vm->default_rng_seeded = false; vm->default_rng_seed = LONG2FIX(0);   /* a child draws its own default numbers (CRuby) */
    /* $$ is a constant set at boot; the child has its own pid (concurrent-ruby's
       pools detect a fork by comparing it) */
    vm->pid_cache = (int32_t)getpid();
    const uint32_t pix = korb_const_index(vm, korb_intern_lit(vm, "$$", 2));
    if (pix != UINT32_MAX) vm->const_vals[pix] = LONG2FIX((korb_sword_t)vm->pid_cache);
    /* a signalfd reports the *reader's* pending signals, but the parent may
       still hold one queued in it — re-arm ours rather than reason about that */
    if (vm->sigfd >= 0) { close(vm->sigfd); vm->sigfd = -1; }
    vm->sig_caught = 0;   /* the parent's, as pending signals are */
    if (vm->sig_blocked_any && korb_signal_wait_fd(vm) >= 0) korb_timer_start(vm);   /* the parent's timer thread is not here */
    struct korb_thread *const me = vm->cur_thread;
    if (me == NULL) return;
    me->fork_root = 1;   /* rb_thread_atfork: the forking thread is the child's main */
    for (struct korb_thread *t = vm->thread_list; t; t = t->next) {
        if (t == me) continue;
        if (t->blop) korb_blop_cancel(vm, t->blop, -ECANCELED);
        if (t->state != KORB_TH_DEAD) t->fork_orphan = 1;   /* its stack stays: an at_exit block may read main's locals */
        t->state = KORB_TH_DEAD;
        t->joiners = NULL;
    }
    vm->runq_head = vm->runq_tail = NULL;
    vm->ctx->sched_busy = vm->blop_npending != 0;   /* runq just emptied (korb_sched_refresh is in thread.c) */
    vm->main_thread = me;
}

/* Process._fork → __fork_raw: fork(2) and nothing else (0 in the child). */
static RESULT korb_m_process_fork_raw(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    korb_io_flush_std(c->vm);                       /* the child must not re-emit buffered output */
    fflush(NULL);
    const pid_t pid = fork();
    if (pid < 0) return korb_raise_errno(c, slots, errno, "fork", "");
    if (pid == 0) korb_fork_child_threads(c->vm);
    return RESULT_OK(LONG2FIX((korb_sword_t)pid));
}

/* __fork_finish(v): end the child after its block — v is an exit status or the
 * exception that escaped the block (reported, status 1).  at_exit runs. */
static RESULT korb_m_process_fork_finish(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value v = KORB_SLICE_GET(a, 0);
    int status = 0, die_sig = 0; bool rep = false;
    if (FIXNUM_P(v)) status = (int)FIX2LONG(v);
    else if (KORB_EXC_P(v)) status = korb_child_uncaught(c, v, &die_sig, &rep);
    korb_child_end(c, slots, status, die_sig, rep ? v : KORB_NIL);
}

/* Process._fork (a hook) did not return in the child: the child ends there, as CRuby's rb_call_proc__fork does
 * (ruby_stop) — the exception must not unwind into the parent's code the child is a copy of. */
static RESULT korb_fork_hook_result(CTX *c, korb_value *slots, const RESULT fr, const pid_t parent, const korb_value *link, const char *frame) {
    if (LIKELY(fr.state == KORB_NORMAL) || getpid() == parent) return fr;
    int status = 1, die_sig = 0; bool rep = false;
    slots[0] = fr.value;
    if (fr.state == KORB_RAISE && KORB_EXC_P(slots[0])) {
        uint32_t fs = 0, ln = 0;                       /* as the block's raise below: name this C frame, fix the trace now */
        if (korb_caller_pos(c, link, &fs, &ln)) {
            korb_bt_push(c->vm, NULL, ln, frame);
            VAL2EXC(slots[0])->line = ln;
            (void)korb_capture_backtrace(c, slots, korb_link_base(c, link));
        }
        status = korb_child_uncaught(c, slots[0], &die_sig, &rep);
    }
    korb_child_end(c, slots + 1, status, die_sig, rep ? slots[0] : KORB_NIL);
}
static RESULT korb_m_process_fork(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                  NODE *block, korb_value *def_env, korb_value *cself) {
    (void)self;
    /* the fork itself is Process._fork, so a prepended hook sees Kernel#fork too
     * (connection_pool drops its connections in the child that way) */
    const pid_t parent = getpid();
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Process", 7));
    const RESULT fr = korb_fork_hook_result(c, slots + 1, korb_send(c, slots + 1, korb_intern_lit(c->vm, "_fork", 5), 0, 0), parent, a.p - 3, "Kernel#fork");
    if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
    if (UNLIKELY(!FIXNUM_P(fr.value))) return korb_raise(c, slots, KORB_E_TYPE, 0, "Process._fork must return an Integer");
    const pid_t pid = (pid_t)FIX2LONG(fr.value);
    if (pid == 0) {                                 /* child */
        if (block == NULL) return RESULT_OK(KORB_NIL);
        RESULT r = korb_block_yield(c, slots, block, def_env, NULL, 0, cself);
        int status = 0, die_sig = 0; bool rep = false;
        if (r.state == KORB_BREAK) {                        /* CRuby's rb_protect(rb_yield) + ruby_stop: TAG_BREAK's report */
            uint32_t fs = 0, ln = 0;
            const bool at = korb_caller_pos(c, a.p - 3, &fs, &ln);
            korb_io_flush_std(c->vm);
            fprintf(stderr, "%s:%u:in 'fork': unexpected break\n", at ? korb_sym_name(c->vm, fs) : "-", ln);
            status = 1;
        }
        if (r.state == KORB_RAISE) {
            uint32_t fs = 0, ln = 0;                       /* the raise stops here: name this C frame as a return through it would */
            if (korb_caller_pos(c, a.p - 3, &fs, &ln) && KORB_EXC_P(r.value)) {
                korb_bt_push(c->vm, NULL, ln, "Kernel#fork");
                VAL2EXC(r.value)->line = ln;
                slots[0] = r.value;                        /* fixed now, with the live frames below the fork */
                (void)korb_capture_backtrace(c, slots, korb_link_base(c, a.p - 3));
                r.value = slots[0];
            }
            status = korb_child_uncaught(c, r.value, &die_sig, &rep);
        }
        korb_child_end(c, slots, status, die_sig, rep ? r.value : KORB_NIL);
    }
    /* Process._fork's hook point in CRuby; koruby has no at_fork callbacks. */
    return RESULT_OK(LONG2FIX((korb_sword_t)pid));
}

/* Process.groups — the supplemental group access list (getgroups(2)). */
static RESULT korb_m_process_getgroups(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    gid_t buf[NGROUPS_MAX];
    const int n = getgroups((int)(sizeof buf / sizeof buf[0]), buf);
    if (n < 0) return korb_raise_errno(c, slots, errno, "getgroups", "");
    slots[0] = UNWRAP(korb_ary_new(c, slots, n > 0 ? (uint32_t)n : 1));
    const korb_ref ary = KORB_REF_AT(&slots[0]);
    for (int i = 0; i < n; i++) CHECK(korb_ary_push_val(c, slots + 1, ary, LONG2FIX((korb_sword_t)buf[i])));
    return RESULT_OK(slots[0]);
}
/* Process.groups= — setgroups(2) (EPERM for an unprivileged process). */
static RESULT korb_m_process_setgroups(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value av = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_ARRAY_P(av))) return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Array)", korb_coerce_name(c, av));   /* Check_Type */
    const KorbArray *const ar = VAL2ARY(av);
    if (UNLIKELY(ar->len > NGROUPS_MAX)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too many groups, %d max", (int)NGROUPS_MAX);
    gid_t buf[NGROUPS_MAX];
    for (uint32_t i = 0; i < ar->len; i++) {
        const korb_value g = korb_ary_ptr(ar)[i];
        if (UNLIKELY(!FIXNUM_P(g))) return korb_raise_no_int(c, slots, g);
        buf[i] = (gid_t)FIX2LONG(g);
    }
    if (setgroups((size_t)ar->len, buf) != 0) return korb_raise_errno(c, slots, errno, "setgroups", "");
    return RESULT_OK(av);
}

/* Process.initgroups(user, gid) — initgroups(3), then report the new list. */
static RESULT korb_m_process_initgroups(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    char user[256];
    if (KORB_STRING_P(KORB_SLICE_GET(a, 0)) &&
        memchr(korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0))), 0, VAL2STR(KORB_SLICE_GET(a, 0))->len) != NULL)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");   /* StringValueCStr */
    if (!korb_cstr_arg(KORB_SLICE_GET(a, 0), user, sizeof user))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 0), "String");
    korb_value g = KORB_SLICE_GET(a, 1);
    if (UNLIKELY(!FIXNUM_P(g))) {                      /* OBJ2GID: a Float truncates, a Bignum is out of range, else #to_int */
        if (KORB_FLOAT_P(g)) g = LONG2FIX((korb_sword_t)korb_float_val(g));
        else if (KORB_BIGNUM_P(g)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
        else {
            slots[0] = g;
            const RESULT cr = korb_coerce_to_int(c, slots + 1, &slots[0]);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE || !FIXNUM_P(slots[0])) return korb_raise_no_int(c, slots + 1, KORB_SLICE_GET(a, 1));   /* re-read: #to_int ran */
            g = slots[0];
        }
    }
    if (initgroups(user, (gid_t)FIX2LONG(g)) != 0)
        return korb_raise_errno(c, slots, errno, NULL, NULL);   /* CRuby: the bare strerror text */
    return korb_m_process_getgroups(c, slots, self, a);
}

/* Real/effective ids + parent pid — prelude/system.rb used to hard-code 0. */
static RESULT korb_m_process_ids(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_ary_new(c, slots, 5));
    const korb_ref ary = KORB_REF_AT(&slots[0]);
    const korb_sword_t ids[5] = { (korb_sword_t)getuid(), (korb_sword_t)geteuid(),
                                  (korb_sword_t)getgid(), (korb_sword_t)getegid(),
                                  (korb_sword_t)getppid() };
    for (int i = 0; i < 5; i++) CHECK(korb_ary_push_val(c, slots + 1, ary, LONG2FIX(ids[i])));
    return RESULT_OK(slots[0]);
}

/* ---- Etc primitives (lib/etc.rb builds the module on top) ---------------- */
#include <sys/utsname.h>

/* Etc.uname → { sysname:, nodename:, release:, version:, machine: } */
static RESULT korb_m_etc_uname(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    (void)a;
    struct utsname u;
    if (uname(&u) != 0) return korb_raise_errno(c, slots, errno, "uname", "");
    slots[0] = UNWRAP(korb_hash_new(c, slots, 5));
    const korb_ref h = KORB_REF_AT(&slots[0]);
    static const char *const keys[5] = { "sysname", "nodename", "release", "version", "machine" };
    const char *const vals[5] = { u.sysname, u.nodename, u.release, u.version, u.machine };
    for (int i = 0; i < 5; i++) {
        slots[1] = ID2SYM(korb_intern(c->vm, keys[i], (uint32_t)strlen(keys[i])));
        slots[2] = UNWRAP(korb_str_new(c, slots + 2, vals[i], (uint32_t)strlen(vals[i])));
        CHECK(korb_hash_set(c, slots + 3, h, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[0]);
}

/* name → _SC_* / _CS_* / _PC_* number, so lib/etc.rb can define the constants without
 * hard-coding platform numbers.  Unknown names are simply absent. */
static const struct { const char *nm; int val; } korb_etc_conf[] = {
#define CENT(n) { #n, _##n }
    CENT(CS_GNU_LIBC_VERSION), CENT(CS_GNU_LIBPTHREAD_VERSION), CENT(CS_PATH), CENT(CS_POSIX_V6_ILP32_OFF32_CFLAGS),
    CENT(CS_POSIX_V6_ILP32_OFF32_LDFLAGS), CENT(CS_POSIX_V6_ILP32_OFF32_LIBS), CENT(CS_POSIX_V6_ILP32_OFFBIG_CFLAGS), CENT(CS_POSIX_V6_ILP32_OFFBIG_LDFLAGS),
    CENT(CS_POSIX_V6_ILP32_OFFBIG_LIBS), CENT(CS_POSIX_V6_LP64_OFF64_CFLAGS), CENT(CS_POSIX_V6_LP64_OFF64_LDFLAGS), CENT(CS_POSIX_V6_LP64_OFF64_LIBS),
    CENT(CS_POSIX_V6_LPBIG_OFFBIG_CFLAGS), CENT(CS_POSIX_V6_LPBIG_OFFBIG_LDFLAGS), CENT(CS_POSIX_V6_LPBIG_OFFBIG_LIBS), CENT(CS_POSIX_V6_WIDTH_RESTRICTED_ENVS),
    CENT(CS_POSIX_V7_ILP32_OFF32_CFLAGS), CENT(CS_POSIX_V7_ILP32_OFF32_LDFLAGS), CENT(CS_POSIX_V7_ILP32_OFF32_LIBS), CENT(CS_POSIX_V7_ILP32_OFFBIG_CFLAGS),
    CENT(CS_POSIX_V7_ILP32_OFFBIG_LDFLAGS), CENT(CS_POSIX_V7_ILP32_OFFBIG_LIBS), CENT(CS_POSIX_V7_LP64_OFF64_CFLAGS), CENT(CS_POSIX_V7_LP64_OFF64_LDFLAGS),
    CENT(CS_POSIX_V7_LP64_OFF64_LIBS), CENT(CS_POSIX_V7_LPBIG_OFFBIG_CFLAGS), CENT(CS_POSIX_V7_LPBIG_OFFBIG_LDFLAGS), CENT(CS_POSIX_V7_LPBIG_OFFBIG_LIBS),
    CENT(CS_POSIX_V7_WIDTH_RESTRICTED_ENVS), CENT(CS_V6_ENV), CENT(CS_V7_ENV), CENT(PC_2_SYMLINKS),
    CENT(PC_ALLOC_SIZE_MIN), CENT(PC_ASYNC_IO), CENT(PC_CHOWN_RESTRICTED), CENT(PC_FILESIZEBITS),
    CENT(PC_LINK_MAX), CENT(PC_MAX_CANON), CENT(PC_MAX_INPUT), CENT(PC_NAME_MAX),
    CENT(PC_NO_TRUNC), CENT(PC_PATH_MAX), CENT(PC_PIPE_BUF), CENT(PC_PRIO_IO),
    CENT(PC_REC_INCR_XFER_SIZE), CENT(PC_REC_MAX_XFER_SIZE), CENT(PC_REC_MIN_XFER_SIZE), CENT(PC_REC_XFER_ALIGN),
    CENT(PC_SYMLINK_MAX), CENT(PC_SYNC_IO), CENT(PC_VDISABLE), CENT(SC_2_CHAR_TERM),
    CENT(SC_2_C_BIND), CENT(SC_2_C_DEV), CENT(SC_2_FORT_DEV), CENT(SC_2_FORT_RUN),
    CENT(SC_2_LOCALEDEF), CENT(SC_2_PBS), CENT(SC_2_PBS_ACCOUNTING), CENT(SC_2_PBS_CHECKPOINT),
    CENT(SC_2_PBS_LOCATE), CENT(SC_2_PBS_MESSAGE), CENT(SC_2_PBS_TRACK), CENT(SC_2_SW_DEV),
    CENT(SC_2_UPE), CENT(SC_2_VERSION), CENT(SC_ADVISORY_INFO), CENT(SC_AIO_LISTIO_MAX),
    CENT(SC_AIO_MAX), CENT(SC_AIO_PRIO_DELTA_MAX), CENT(SC_ARG_MAX), CENT(SC_ASYNCHRONOUS_IO),
    CENT(SC_ATEXIT_MAX), CENT(SC_AVPHYS_PAGES), CENT(SC_BARRIERS), CENT(SC_BC_BASE_MAX),
    CENT(SC_BC_DIM_MAX), CENT(SC_BC_SCALE_MAX), CENT(SC_BC_STRING_MAX), CENT(SC_CHILD_MAX),
    CENT(SC_CLK_TCK), CENT(SC_CLOCK_SELECTION), CENT(SC_COLL_WEIGHTS_MAX), CENT(SC_CPUTIME),
    CENT(SC_DELAYTIMER_MAX), CENT(SC_EXPR_NEST_MAX), CENT(SC_FSYNC), CENT(SC_GETGR_R_SIZE_MAX),
    CENT(SC_GETPW_R_SIZE_MAX), CENT(SC_HOST_NAME_MAX), CENT(SC_IOV_MAX), CENT(SC_IPV6),
    CENT(SC_JOB_CONTROL), CENT(SC_LINE_MAX), CENT(SC_LOGIN_NAME_MAX), CENT(SC_MAPPED_FILES),
    CENT(SC_MEMLOCK), CENT(SC_MEMLOCK_RANGE), CENT(SC_MEMORY_PROTECTION), CENT(SC_MESSAGE_PASSING),
    CENT(SC_MONOTONIC_CLOCK), CENT(SC_MQ_OPEN_MAX), CENT(SC_MQ_PRIO_MAX), CENT(SC_NGROUPS_MAX),
    CENT(SC_NPROCESSORS_CONF), CENT(SC_NPROCESSORS_ONLN), CENT(SC_OPEN_MAX), CENT(SC_PAGESIZE),
    CENT(SC_PAGE_SIZE), CENT(SC_PHYS_PAGES), CENT(SC_PRIORITIZED_IO), CENT(SC_PRIORITY_SCHEDULING),
    CENT(SC_RAW_SOCKETS), CENT(SC_READER_WRITER_LOCKS), CENT(SC_REALTIME_SIGNALS), CENT(SC_REGEXP),
    CENT(SC_RE_DUP_MAX), CENT(SC_RTSIG_MAX), CENT(SC_SAVED_IDS), CENT(SC_SEMAPHORES),
    CENT(SC_SEM_NSEMS_MAX), CENT(SC_SEM_VALUE_MAX), CENT(SC_SHARED_MEMORY_OBJECTS), CENT(SC_SHELL),
    CENT(SC_SIGQUEUE_MAX), CENT(SC_SPAWN), CENT(SC_SPIN_LOCKS), CENT(SC_SPORADIC_SERVER),
    CENT(SC_SS_REPL_MAX), CENT(SC_STREAM_MAX), CENT(SC_SYMLOOP_MAX), CENT(SC_SYNCHRONIZED_IO),
    CENT(SC_THREADS), CENT(SC_THREAD_ATTR_STACKADDR), CENT(SC_THREAD_ATTR_STACKSIZE), CENT(SC_THREAD_CPUTIME),
    CENT(SC_THREAD_DESTRUCTOR_ITERATIONS), CENT(SC_THREAD_KEYS_MAX), CENT(SC_THREAD_PRIORITY_SCHEDULING), CENT(SC_THREAD_PRIO_INHERIT),
    CENT(SC_THREAD_PRIO_PROTECT), CENT(SC_THREAD_PROCESS_SHARED), CENT(SC_THREAD_ROBUST_PRIO_INHERIT), CENT(SC_THREAD_ROBUST_PRIO_PROTECT),
    CENT(SC_THREAD_SAFE_FUNCTIONS), CENT(SC_THREAD_SPORADIC_SERVER), CENT(SC_THREAD_STACK_MIN), CENT(SC_THREAD_THREADS_MAX),
    CENT(SC_TIMEOUTS), CENT(SC_TIMERS), CENT(SC_TIMER_MAX), CENT(SC_TRACE),
    CENT(SC_TRACE_EVENT_FILTER), CENT(SC_TRACE_EVENT_NAME_MAX), CENT(SC_TRACE_INHERIT), CENT(SC_TRACE_LOG),
    CENT(SC_TRACE_NAME_MAX), CENT(SC_TRACE_SYS_MAX), CENT(SC_TRACE_USER_EVENT_MAX), CENT(SC_TTY_NAME_MAX),
    CENT(SC_TYPED_MEMORY_OBJECTS), CENT(SC_TZNAME_MAX), CENT(SC_V6_ILP32_OFF32), CENT(SC_V6_ILP32_OFFBIG),
    CENT(SC_V6_LP64_OFF64), CENT(SC_V6_LPBIG_OFFBIG), CENT(SC_V7_ILP32_OFF32), CENT(SC_V7_ILP32_OFFBIG),
    CENT(SC_V7_LP64_OFF64), CENT(SC_V7_LPBIG_OFFBIG), CENT(SC_VERSION), CENT(SC_XOPEN_CRYPT),
    CENT(SC_XOPEN_ENH_I18N), CENT(SC_XOPEN_REALTIME), CENT(SC_XOPEN_REALTIME_THREADS), CENT(SC_XOPEN_SHM),
    CENT(SC_XOPEN_STREAMS), CENT(SC_XOPEN_UNIX), CENT(SC_XOPEN_VERSION),
#undef CENT
};

static RESULT korb_m_etc_conf_table(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    (void)a;
    const uint32_t n = (uint32_t)(sizeof korb_etc_conf / sizeof korb_etc_conf[0]);
    slots[0] = UNWRAP(korb_hash_new(c, slots, n));
    const korb_ref h = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < n; i++) {
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, korb_etc_conf[i].nm, (uint32_t)strlen(korb_etc_conf[i].nm)));
        CHECK(korb_hash_set(c, slots + 2, h, KORB_REF_AT(&slots[1]), LONG2FIX(korb_etc_conf[i].val)));
    }
    return RESULT_OK(slots[0]);
}

static RESULT korb_m_etc_sysconf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t nv;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &nv));   /* NUM2INT */
    errno = 0;
    const long r = sysconf((int)nv);
    if (r == -1) {
        if (errno != 0) return korb_raise_errno(c, slots, errno, NULL, "sysconf");
        return RESULT_OK(KORB_NIL);                    /* no limit / not supported */
    }
    return RESULT_OK(LONG2FIX((korb_sword_t)r));
}

static RESULT korb_m_etc_fpathconf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t fd, nv;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &fd));
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 1), &nv));   /* NUM2INT */
    errno = 0;
    const long r = fpathconf((int)fd, (int)nv);
    if (r == -1) {
        if (errno != 0) return korb_raise_errno(c, slots, errno, NULL, "fpathconf");
        return RESULT_OK(KORB_NIL);                    /* no limit */
    }
    return RESULT_OK(LONG2FIX((korb_sword_t)r));
}

static RESULT korb_m_etc_confstr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t nv;
    CHECK(korb_process_int_arg(c, slots, KORB_SLICE_GET(a, 0), &nv));   /* NUM2INT */
    errno = 0;
    char buf[4096];
    const size_t r = confstr((int)nv, buf, sizeof buf);
    if (r == 0) return korb_raise_errno(c, slots, errno ? errno : EINVAL, NULL, "confstr");
    slots[0] = UNWRAP(korb_str_new(c, slots, buf, (uint32_t)(r > 0 ? r - 1 : 0)));
    KORB_STR_ENC_SET(slots[0], KORB_ENC_BINARY);   /* rb_str_new: ASCII-8BIT */
    return RESULT_OK(slots[0]);
}

/* Etc.getpwuid / getgrgid argument: NUM2UIDT (#to_int, then the unsigned int range) -> the id as a signed int, as the "can't find" message prints it */
static RESULT korb_m_etc_uid_arg(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    unsigned int u;
    CHECK(korb_num2uint(c, slots, KORB_SLICE_GET(a, 0), &u));
    return RESULT_OK(LONG2FIX((korb_sword_t)(int)u));
}

static RESULT korb_m_etc_getlogin(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    (void)a;
    const char *const l = getlogin();
    if (l == NULL) return RESULT_OK(KORB_NIL);         /* lib/etc.rb falls back to ENV */
    return korb_str_new(c, slots, l, (uint32_t)strlen(l));
}

void korb_init_process(CTX *c, korb_value *slots) {
    (void)slots;
    /* The Process module itself comes from the prelude, which loads after this,
     * so the primitives go on Object and prelude/system.rb wires Process.spawn /
     * .wait / .kill to them. */
    const korb_value obj = korb_builtin_class_obj(c->vm, KORB_C_OBJECT);
    korb_class_def_cfn(c, obj, "system",     korb_m_kernel_system,   -1);
    korb_class_def_cfn(c, obj, "spawn",      korb_m_process_spawn,   -1);
    korb_class_def_cfn(c, obj, "exec",       korb_m_process_exec,    -1);
    korb_class_def_cfn(c, obj, "`",          korb_m_kernel_backtick,  1);
    korb_class_def_cfn(c, obj, "__system",   korb_m_kernel_system,   -1);
    korb_class_def_cfn(c, obj, "__spawn",    korb_m_process_spawn,   -1);
    korb_class_def_cfn(c, obj, "__exec",     korb_m_process_exec,    -1);
    korb_class_def_cfn(c, obj, "__waitpid",  korb_m_process_wait,    -1);
    korb_class_def_cfn(c, obj, "__waitpid2", korb_m_process_wait2,   -1);
    korb_class_def_cfn(c, obj, "__set_last_status", korb_m_process_set_last_status, 1);
    korb_class_def_cfn(c, obj, "__kill",     korb_m_process_kill,    -1);
    korb_class_def_cfn(c, obj, "__getpgid",  korb_m_process_getpgid, -1);
    korb_class_def_cfn(c, obj, "__getsid",   korb_m_process_getsid,  -1);
    korb_class_def_cfn(c, obj, "__setpgid",  korb_m_process_setpgid,  2);
    korb_class_def_cfn(c, obj, "__setsid",   korb_m_process_setsid,   0);
    korb_class_def_cfn(c, obj, "__set_id",   korb_m_process_set_id,   2);
    korb_class_def_cfn(c, obj, "__set_reid", korb_m_process_set_reid, 3);
    korb_class_def_cfn(c, obj, "__set_resid", korb_m_process_set_resid, 4);
    korb_class_def_cfn(c, obj, "__getpid",   korb_m_process_getpid,   0);
    korb_class_def_cfn(c, obj, "__daemon",   korb_m_process_daemon,  -1);
    korb_class_def_cfn(c, obj, "__getgroups", korb_m_process_getgroups, 0);
    korb_class_def_cfn(c, obj, "__setgroups", korb_m_process_setgroups, 1);
    korb_class_def_cfn(c, obj, "__initgroups", korb_m_process_initgroups, 2);
    korb_class_def_cfn(c, obj, "__signal_trap",    korb_m_signal_trap,    -1);
    korb_class_def_cfn(c, obj, "__signal_block",   korb_m_signal_block,   -1);
    korb_class_def_cfn(c, obj, "__rlimit_table",   korb_m_rlimit_table,    0);
    korb_class_def_cfn(c, obj, "__process_times",  korb_m_process_times,   0);
    korb_class_def_cfn(c, obj, "__getpriority",    korb_m_getpriority,     2);
    korb_class_def_cfn(c, obj, "__setpriority",    korb_m_setpriority,     3);
    korb_class_def_cfn(c, obj, "__getrlimit",      korb_m_getrlimit,       1);
    korb_class_def_cfn(c, obj, "__setrlimit",      korb_m_setrlimit,      -1);
    korb_class_def_cfn(c, obj, "__process_test",   korb_m_process_test,   -1);
    korb_class_def_cfn(c, obj, "__signal_signame", korb_m_signal_signame,  1);
    korb_class_def_cfn(c, obj, "__signal_signo",   korb_m_signal_signo,    1);
    korb_class_def_cfn(c, obj, "__process_ids",    korb_m_process_ids,     0);
    korb_class_def_cfn_blk(c, obj, "fork",         korb_m_process_fork,    0);
    korb_class_def_cfn(c, obj, "__fork_raw",       korb_m_process_fork_raw, 0);
    korb_class_def_cfn(c, obj, "__fork_finish",    korb_m_process_fork_finish, 1);
    korb_class_def_cfn(c, obj, "__etc_uname",      korb_m_etc_uname,       0);
    korb_class_def_cfn(c, obj, "__etc_conf_table", korb_m_etc_conf_table,  0);
    korb_class_def_cfn(c, obj, "__etc_sysconf",    korb_m_etc_sysconf,     1);
    korb_class_def_cfn(c, obj, "__etc_confstr",    korb_m_etc_confstr,     1);
    korb_class_def_cfn(c, obj, "__etc_fpathconf",  korb_m_etc_fpathconf,   2);
    korb_class_def_cfn(c, obj, "__etc_getlogin",   korb_m_etc_getlogin,    0);
    korb_class_def_cfn(c, obj, "__etc_uid_arg",    korb_m_etc_uid_arg,     1);
    const korb_value io_cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));
    if (KORB_CLASS_P(io_cls)) {
        slots[0] = io_cls;                                /* scratch: the caller's slots, not a C array */
        const korb_value io_sing = korb_obj_singleton(c, slots + 1, slots[0]).value;
        korb_class_def_cfn_blk(c, io_sing, "popen", korb_m_io_s_popen, -1);
    }
}
