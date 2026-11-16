/* koruby_precise — signal names and numbers (Signal.list / signame / signo).
 * Shared by builtins/process.c and the WASI build (wasi/wasi_stubs.c), which has
 * the numbers (wasi-libc's emulated signal.h) but never receives a signal.
 * #included into korb_runtime.c's TU. */
#include <signal.h>

/* A Symbol/String signal argument into `buf`; false for any other type. */
static bool korb_signal_name_arg(CTX *c, korb_value v, char *const buf, size_t cap) {
    if (SYMBOL_P(v)) {
        const char *const p = korb_sym_name(c->vm, SYM2ID(v));
        snprintf(buf, cap, "%s", p ? p : "");
        return true;
    }
    if (KORB_STRING_P(v)) {
        uint32_t n; const char *const p = korb_str_cstr_len(v, &n);
        if (n >= cap) n = (uint32_t)cap - 1;
        memcpy(buf, p, n); buf[n] = '\0';
        return true;
    }
    return false;
}

/* Signal name ("INT" / "SIGINT") → signal number, or -1. */
static int korb_signo_of_name(const char *const nm) {
    const char *const b = strncmp(nm, "SIG", 3) == 0 ? nm + 3 : nm;
    static const struct { const char *n; int s; } tab[] = {
        {"HUP", SIGHUP}, {"INT", SIGINT}, {"QUIT", SIGQUIT}, {"ILL", SIGILL},
        {"TRAP", SIGTRAP}, {"ABRT", SIGABRT}, {"FPE", SIGFPE}, {"KILL", SIGKILL},
        {"BUS", SIGBUS}, {"SEGV", SIGSEGV}, {"SYS", SIGSYS}, {"PIPE", SIGPIPE},
        {"ALRM", SIGALRM}, {"TERM", SIGTERM}, {"URG", SIGURG}, {"STOP", SIGSTOP},
        {"TSTP", SIGTSTP}, {"CONT", SIGCONT}, {"CHLD", SIGCHLD}, {"TTIN", SIGTTIN},
        {"TTOU", SIGTTOU}, {"XCPU", SIGXCPU}, {"XFSZ", SIGXFSZ}, {"VTALRM", SIGVTALRM},
        {"PROF", SIGPROF}, {"WINCH", SIGWINCH}, {"USR1", SIGUSR1}, {"USR2", SIGUSR2},
#ifdef SIGIO
        {"IO", SIGIO},
#endif
#ifdef SIGPOLL
        {"POLL", SIGPOLL},
#endif
#ifdef SIGPWR
        {"PWR", SIGPWR},
#endif
        {"EXIT", 0},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (!strcmp(b, tab[i].n)) return tab[i].s;
    return -1;
}

/* A signal argument ("INT" / "SIGINT" / :INT / 2) → signal number, or -1. */
static int korb_signo_of(CTX *c, korb_value v) {
    if (FIXNUM_P(v)) return (int)FIX2LONG(v);
    char nm[32] = "";
    if (!korb_signal_name_arg(c, v, nm, sizeof nm)) return -1;
    return korb_signo_of_name(nm);
}

static RESULT korb_m_signal_signame(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    slots[0] = KORB_SLICE_GET(a, 0);
    CHECK(korb_coerce_to_int_pub(c, slots + 1, &slots[0]));   /* #to_int is honoured */
    if (!FIXNUM_P(slots[0]) && !KORB_BIGNUM_P(slots[0]))
        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer",
                          korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    if (!FIXNUM_P(slots[0])) return RESULT_OK(KORB_NIL);       /* a Bignum is never a signal number */
    const int want = (int)FIX2LONG(slots[0]);
    static const struct { const char *n; int s; } tab[] = {
        {"EXIT", 0},                                          /* signal 0 has the reserved name EXIT */
        {"HUP", SIGHUP}, {"INT", SIGINT}, {"QUIT", SIGQUIT}, {"ILL", SIGILL},
        {"TRAP", SIGTRAP}, {"ABRT", SIGABRT}, {"FPE", SIGFPE}, {"KILL", SIGKILL},
        {"BUS", SIGBUS}, {"SEGV", SIGSEGV}, {"SYS", SIGSYS}, {"PIPE", SIGPIPE},
        {"ALRM", SIGALRM}, {"TERM", SIGTERM}, {"URG", SIGURG}, {"STOP", SIGSTOP},
        {"TSTP", SIGTSTP}, {"CONT", SIGCONT}, {"CHLD", SIGCHLD}, {"TTIN", SIGTTIN},
        {"TTOU", SIGTTOU}, {"XCPU", SIGXCPU}, {"XFSZ", SIGXFSZ}, {"VTALRM", SIGVTALRM},
        {"PROF", SIGPROF}, {"WINCH", SIGWINCH}, {"USR1", SIGUSR1}, {"USR2", SIGUSR2},
#ifdef SIGIO
        {"IO", SIGIO},
#endif
#ifdef SIGPWR
        {"PWR", SIGPWR},
#endif
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (tab[i].s == want) return korb_str_new(c, slots, tab[i].n, (uint32_t)strlen(tab[i].n));
    return RESULT_OK(KORB_NIL);
}

static RESULT korb_m_signal_signo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)self;
    const int s = korb_signo_of(c, KORB_SLICE_GET(a, 0));
    return RESULT_OK(s < 0 ? KORB_NIL : LONG2FIX(s));
}
