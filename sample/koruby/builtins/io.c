#include <sys/ioctl.h>
#include <termios.h>
#include <limits.h>
#include <sys/socket.h>
#include <errno.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <sys/file.h>
/* koruby — io.c: the IO/File object layer, driven straight from a file
 * descriptor.  An IO/File instance stores its slot index (into vm->io_reps) in
 * the @__io_fp ivar; the rep itself is a raw C pointer kept off-heap, so no GC
 * scanning is needed.  #included into korb_runtime.c after file.c.
 *
 * No stdio: a FILE* keeps buffered bytes the scheduler cannot see and only
 * offers blocking reads, so a green thread parked inside one would stall every
 * other thread.  Owning the buffers is what makes a park possible. */

/* One open stream.  libc-allocated and never moved (like KorbFiberRep), so the
 * read-ahead and write-behind buffers living here stay put across a park — the
 * IO object holds only the table index, and a String never lends its (movable)
 * bytes to an operation that can suspend. */
typedef struct KorbIORep {
    int      fd;                     /* -1 = closed; KORB_IO_FD_MEM = in-memory sink */
    uint8_t  eof;                    /* a read(2) returned 0 */
    uint8_t  sync;                   /* flush after every write */
    uint8_t  nonblk;                 /* O_NONBLOCK: block by parking, not by stalling */
    uint8_t  fifo_rd;                /* a FIFO opened read-only: the first read waits for a writer */
    uint8_t  slow;                   /* fd (as of slow_fd1) is a pipe/tty/socket: see korb_io_slow_p */
    uint8_t  tty;                    /* fd (as of slow_fd1) is a terminal: writes go out at once (CRuby FMODE_TTY) */
    uint8_t  sig_epipe;              /* the process's own STDOUT: an uncaught EPIPE ends by SIGPIPE (reopen drops it) */
    uint8_t  univ;                   /* universal newline on read ("rt", newline: :universal): text readers see \r\n / \r as \n */
    uint8_t  nl_skip;                /* univ: the last converted chunk ended in a \r, so a leading \n is dropped */
    uint8_t  line_rd;                /* the last read was by line: its read-ahead is what CRuby keeps buffered */
    uint8_t  noseek;                 /* duplex stream or lseek gave ESPIPE */
    int8_t   wnl;                    /* memo of the write decorator (korb_io_write_newline); -1 = not read yet */
    int      slow_fd1;               /* fd + 1 that `slow` was worked out for; 0 = not yet */
    int32_t  lineno;                 /* IO#lineno: lines handed out by #gets (a C int in CRuby: may be set negative) */
    int      enc_idx;                /* memo: the encoding a read result carries (-1 = ask the prelude) */
    int      benc_idx;               /* memo: the encoding the raw bytes arrive in (the external one) */
    int      wenc_idx;               /* memo: what writes transcode into (-1 = nothing; see korb_io_write_enc) */
    char    *path;                   /* NUL-terminated copy of the opened path, NULL if unnamed (errno messages) */
    char    *rbuf; uint32_t rpos, rlen, rcapa;   /* read-ahead: live bytes are [rpos, rlen) */
    uint32_t cvt;                    /* univ: rbuf[..cvt) is already newline-converted */
    char    *uraw; uint32_t uraw_len, uraw_capa, uraw_out;   /* univ: the raw bytes rbuf[0..uraw_out) was converted from (binmode puts back the unread rest) */
    uint8_t  uraw_skip;              /* the nl_skip that conversion started with */
    uint32_t ugend, ugorig;          /* univ: after #ungetc, rbuf[ugend..) is the converted text from index ugorig on (rbuf[..ugend) is pushed back; 0, 0 = none) */
    char    *wbuf; uint32_t wpos, wlen, wcapa;   /* pending output: wbuf[wpos...wlen] */
    struct korb_io_rconv *rconv;     /* ext→int on read: rbuf then holds converted text (CRuby's cbuf); NULL = none */
    uint8_t  popen_duplex;           /* an "r+" IO.popen over a socketpair: the child closing with input unread is EOF, not ECONNRESET */
    uint8_t  wr_shut;                /* popen_duplex: #close_write was called on this IO */
    uint8_t  xml;                    /* opened with xml: — every write goes through the prelude's escaping converter */
    uint8_t  has_timeout;            /* IO#timeout is set: a park waits at most timeout_s, then IO::TimeoutError */
    uint8_t  timed_out;              /* the last park gave up: a read puts back what it had (CRuby keeps it buffered) */
    uint8_t  keep_fd;                /* autoclose = false: an IO collected unclosed leaves the descriptor open */
    uint8_t  nl_added;               /* in-memory sink: korb_puts_one_to appended the line's "\n" itself (the text did not end in one) */
    double   timeout_s;
} KorbIORep;
/* read(2) failed: a duplex popen's ECONNRESET reads as EOF (CRuby's two pipes give EOF) */
#define KORB_IO_DUPLEX_EOF(rep_) (errno == ECONNRESET && (rep_)->popen_duplex)

/* The read side of a transcoding stream (CRuby's readconv).  Raw bytes wait in
 * `raw` (a split character, or what follows an error); an error is raised once
 * the text converted before it has been read. */
struct korb_io_rconv {
    struct korb_tc from, to;
    char fromb[64], tob[64];
    uint8_t smode, dmode;            /* ISO-2022-JP shift states */
    uint32_t flags;                  /* __transcode's invalid: / undef: :replace bits */
    char repl[32]; uint32_t repl_len;   /* the replacement, in the internal encoding */
    uint8_t starved;                 /* raw ends in a split character: read more before converting */
    uint8_t chunk;                   /* convert all there is (a read to the end); else one character per fill,
                                        CRuby's ECONV_AFTER_OUTPUT: what follows stays raw for set_encoding / byte reads */
    uint8_t rbuf_raw;                /* rbuf holds raw bytes handed to a byte reader (not converted text) */
    int8_t pend;                     /* -1, or the __transcode code of the waiting error */
    char pend_bytes[16]; uint32_t pend_len;
    char pend_after[16]; uint32_t pend_alen;
    uint32_t pend_cp;                /* the codepoint of an undefined conversion */
    unsigned char *raw; uint32_t rawlen, rawcapa;
};
static void korb_io_rconv_reset(KorbIORep *const rep) {   /* a seek: the stream starts over */
    struct korb_io_rconv *const rc = rep->rconv;
    if (!rc) return;
    rc->rawlen = 0; rc->pend = -1; rc->starved = 0;
    rc->smode = rc->dmode = KTC_JIS_ASCII;
}
/* A byte reader on a converting stream: an empty text buffer lets it read on in the raw
 * bytes (CRuby reads them from rbuf); text in the buffer is CRuby's "byte oriented read
 * for character buffered IO".  Returns false for the latter. */
static bool korb_io_rconv_bytes(KorbIORep *const rep) {
    struct korb_io_rconv *const rc = rep->rconv;
    if (rc == NULL || rc->rbuf_raw) return true;
    if (rep->rpos < rep->rlen) return false;
    if (rc->rawlen > 0) {
        if (rc->rawlen > rep->rcapa) {
            char *const nb = realloc(rep->rbuf, rc->rawlen);
            if (!nb) { fprintf(stderr, "koruby: oom (read converter)\n"); abort(); }
            rep->rbuf = nb; rep->rcapa = rc->rawlen;
        }
        memcpy(rep->rbuf, rc->raw, rc->rawlen);
        rep->rpos = 0; rep->rlen = rc->rawlen; rep->cvt = 0;
        rc->rawlen = 0; rc->starved = 0;
    }
    rc->rbuf_raw = 1;
    return true;
}
static void korb_io_rconv_free(KorbIORep *const rep) {
    if (!rep->rconv) return;
    free(rep->rconv->raw); free(rep->rconv); rep->rconv = NULL;
}

/* An in-memory sink: writes accumulate in wbuf and are never flushed.  Used
 * where output has to be captured as a String (a reassigned $stdout) rather
 * than reaching a descriptor — same writer code, no descriptor involved. */
#define KORB_IO_FD_MEM (-2)
#define KORB_IO_BUFSZ  8192u
#define KORB_IO_ENC_UNSET (-2)   /* wenc_idx: not asked yet (-1 = asked, no transcoding) */

static uint32_t korb_io_register_rep(struct korb_vm *vm, KorbIORep *rep) {
    if (vm->io_cnt == vm->io_capa) {
        vm->io_capa = vm->io_capa ? vm->io_capa * 2 : 8;
        vm->io_reps = realloc(vm->io_reps, sizeof(KorbIORep *) * vm->io_capa);
        if (!vm->io_reps) { fprintf(stderr, "koruby: oom (io table)\n"); abort(); }
    }
    vm->io_reps[vm->io_cnt] = rep;
    return vm->io_cnt++;
}

/* The IO object `idx` belongs to, held weakly: when the GC finds it dead, its descriptor is
 * flushed and closed (CRuby's fptr finalizer), so a program that drops Files unclosed does not run out. */
static bool korb_io_flush_rep(KorbIORep *const rep);   /* fwd */
static void korb_io_own(struct korb_vm *const vm, const uint32_t idx, const korb_value obj) {
    if (idx < 3) return;                                 /* STDIN / STDOUT / STDERR stay open */
    if (idx >= vm->io_owner_capa) {
        const uint32_t nc = vm->io_capa > idx ? vm->io_capa : idx + 1;
        korb_value *const no = realloc(vm->io_owner, sizeof(korb_value) * nc);
        if (!no) { fprintf(stderr, "koruby: oom (io owners)\n"); abort(); }
        memset(no + vm->io_owner_capa, 0, sizeof(korb_value) * (nc - vm->io_owner_capa));
        vm->io_owner = no; vm->io_owner_capa = nc;
    }
    vm->io_owner[idx] = obj;
}
static void korb_io_weak_walk(CTX *c) {
    struct korb_vm *const vm = c->vm;
    const uint32_t n = vm->io_cnt < vm->io_owner_capa ? vm->io_cnt : vm->io_owner_capa;
    for (uint32_t i = 3; i < n; i++) {
        const korb_value o = vm->io_owner[i];
        if (o == 0) continue;
        void *const np = aro_gc_finalize_check(c, (void *)(uintptr_t)o);
        if (np != NULL) { vm->io_owner[i] = (korb_value)(uintptr_t)np; continue; }
        vm->io_owner[i] = 0;
        KorbIORep *const rep = vm->io_reps[i];
        if (rep == NULL || rep->fd < 0 || rep->keep_fd) continue;
        (void)korb_io_flush_rep(rep);                    /* libc only: no allocation inside the GC */
        if (rep->fd <= 2) continue;                      /* IO.open(1) dropped: stdio stays open (CRuby's finalizer) */
        korb_blop_eng_closed(vm, rep->fd);               /* epoll: its record of the number goes with it (the next file there is ADDed) */
        close(rep->fd);
        rep->fd = -1;
    }
}
static uint32_t korb_io_register(struct korb_vm *vm, int fd, bool sync) {
    KorbIORep *rep = calloc(1, sizeof(KorbIORep));
    if (!rep) { fprintf(stderr, "koruby: oom (io rep)\n"); abort(); }
    rep->fd = fd;
    rep->sync = sync ? 1 : 0;
    rep->enc_idx = rep->benc_idx = -1;                  /* unresolved (see korb_io_read_enc) */
    rep->wnl = -1;
    rep->wenc_idx = KORB_IO_ENC_UNSET;                  /* -1 already means "do not transcode" */
    return korb_io_register_rep(vm, rep);
}
static void korb_io_rep_set_path(KorbIORep *const rep, const char *const path) {
    free(rep->path);
    rep->path = path ? strdup(path) : NULL;
}

/* CRuby names the stream differently per layer: the buffered fill prints
 * "fd:N path", the bulk read just the path. */
static const char *korb_io_err_where(const KorbIORep *const rep, const bool with_fd,
                                     char *const buf, const size_t n) {
    if (!with_fd) return rep->path ? rep->path : "";
    if (rep->path) snprintf(buf, n, "fd:%d %s", rep->fd, rep->path);
    else           snprintf(buf, n, "fd:%d", rep->fd);
    return buf;
}

static uint32_t korb_io_fp_mid(CTX *c) { return korb_intern_lit(c->vm, "__io_fp", 7); }
static uint32_t korb_io_mode_mid(CTX *c) { return korb_intern_lit(c->vm, "__io_mode", 9); }
static uint32_t korb_io_bin_mid(CTX *c) { return korb_intern_lit(c->vm, "__io_bin", 8); }
/* true if the stream was opened in binary mode (the 'b' flag) — its reads yield
 * ASCII-8BIT (byte-indexed) strings, like CRuby, so binary parsing works. */
static bool korb_io_is_binary(CTX *c, korb_value self) {
    return korb_ivar_get(c, self, ID2SYM(korb_io_bin_mid(c))) == KORB_TRUE;
}
/* read/write permission bits from the @__io_mode ivar: 1 = readable, 2 = writable. */
static int korb_io_rw(CTX *c, korb_value self) {
    const korb_value v = korb_ivar_get(c, self, ID2SYM(korb_io_mode_mid(c)));
    return FIXNUM_P(v) ? (int)FIX2LONG(v) : 3;   /* unknown ⇒ assume read+write */
}
#define KORB_IO_NEED_READ(c, slots, self)  do { if (UNLIKELY(!(korb_io_rw(c, KORB_REF_GET(self)) & 1))) \
    return korb_raise(c, slots, KORB_E_IOERROR, 0, "not opened for reading"); } while (0)
#define KORB_IO_NEED_WRITE(c, slots, self) do { if (UNLIKELY(!(korb_io_rw(c, KORB_REF_GET(self)) & 2))) \
    return korb_raise(c, slots, KORB_E_IOERROR, 0, "not opened for writing"); } while (0)
static KorbIORep *korb_io_rep(CTX *c, korb_value self) {
    const korb_value idxv = korb_ivar_get(c, self, ID2SYM(korb_io_fp_mid(c)));
    if (!FIXNUM_P(idxv)) return NULL;
    const korb_sword_t idx = FIX2LONG(idxv);
    if (idx < 0 || (uint32_t)idx >= c->vm->io_cnt) return NULL;
    return c->vm->io_reps[idx];
}
static bool korb_io_read_pending_p(CTX *c, korb_value self) {
    const KorbIORep *const rep = korb_io_rep(c, self);
    return rep != NULL && rep->rpos < rep->rlen;
}
/* Fill a caller-supplied read buffer.  CRuby's read/readpartial/sysread keep the
 * buffer's own encoding (only its bytes are replaced), while String#replace
 * adopts the source's — so put it back. */
static RESULT korb_io_fill_buf(CTX *c, korb_value *slots, korb_ref dst, korb_slice src) {
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(dst));
    CHECK(korb_m_str_replace(c, slots, dst, src));
    KORB_STR_ENC_SET(KORB_REF_GET(dst), enc);
    return RESULT_OK(KORB_REF_GET(dst));
}
/* Empty a String buffer argument, keeping its own encoding (CRuby clears the
 * caller's buffer before a read can fail). */
static void korb_io_clear_buf(korb_value bufv) {
    if (KORB_STRING_P(bufv)) korb_str_set_len(VAL2STR(bufv), 0);
}
/* rb_str_locktmp on the caller's buffer while a read parks: another thread's mutation raises "temporarily locked" */
static bool korb_io_buf_lock(korb_value bufv) {
    if (!KORB_STRING_P(bufv)) return false;
    AroObjectHeader *const h = (AroObjectHeader *)(uintptr_t)bufv;
    if (h->flags & (KORB_FL_FROZEN | KORB_FL_CHILLED)) return false;
    h->flags |= KORB_FL_FROZEN | KORB_FL_CHILLED_SYM;
    return true;
}
static void korb_io_buf_unlock(korb_value bufv, const bool locked) {
    if (locked && KORB_STRING_P(bufv) && KORB_STR_TMPLOCKED_P(((AroObjectHeader *)(uintptr_t)bufv)->flags))
        ((AroObjectHeader *)(uintptr_t)bufv)->flags &= (uint16_t)~(KORB_FL_FROZEN | KORB_FL_CHILLED_SYM);
}
/* IO.allocate has no stream at all (CRuby's rb_io_check_initialized), a closed one had */
static bool korb_io_uninit_p(CTX *c, const korb_value self) {
    if (!KORB_OBJECT_P(self)) return false;
    const korb_value v = korb_ivar_get(c, self, ID2SYM(korb_io_fp_mid(c)));
    return v == KORB_NIL || v == KORB_UNDEF;
}
static RESULT korb_io_raise_closed(CTX *c, korb_value *slots, const korb_value self) {
    return korb_raise(c, slots, KORB_E_IOERROR, 0, korb_io_uninit_p(c, self) ? "uninitialized stream" : "closed stream");
}
#define KORB_IO_NEED_OPEN(c, slots, self) do { if (UNLIKELY(!korb_io_open_p(korb_io_rep((c), KORB_REF_GET(self))))) \
    return korb_io_raise_closed((c), (slots), KORB_REF_GET(self)); } while (0)
/* Put a stream into the parking regime: its descriptor goes non-blocking, so a
 * would-be blocking read/write parks the green thread instead of stalling every
 * thread in the process.  Only for descriptors koruby owns both ends of the
 * policy for (pipes, sockets) — a shared std stream keeps kernel blocking, since
 * O_NONBLOCK there is visible to whatever else holds the same open file. */
/* `fd`'s open file lost O_NONBLOCK behind our back (a spawned child is handed it blocking): every IO on it reads and
 * writes as a blocking one again (wait, then the call) until something sets it back — read_nonblock does */
static void korb_io_nonblk_forget(struct korb_vm *const vm, const int fd) {
    for (uint32_t i = 0; i < vm->io_cnt; i++) {
        KorbIORep *const rep = vm->io_reps[i];
        if (rep != NULL && rep->fd == fd) rep->nonblk = 0;
    }
}
static void korb_io_set_nonblock(KorbIORep *const rep) {
    if (!rep || rep->fd < 0) return;
    const int fl = fcntl(rep->fd, F_GETFL);
    if (fl >= 0 && fcntl(rep->fd, F_SETFL, fl | O_NONBLOCK) == 0) rep->nonblk = 1;
}

/* The descriptor, straight from the rep — no stdio needed.  -1 when closed. */
static int korb_io_fd(CTX *c, korb_value self) {
    const KorbIORep *const rep = korb_io_rep(c, self);
    return rep ? rep->fd : -1;
}
/* true while the stream is usable (an in-memory sink counts as open). */
static bool korb_io_open_p(const KorbIORep *const rep) { return rep != NULL && rep->fd != -1; }

/* The std streams occupy the first three rep slots: 0 = stdin, 1 = stdout,
 * 2 = stderr.  Kernel#puts and friends write through these rather than through
 * stdio, so their output interleaves correctly with $stdout.write. */
static KorbIORep *korb_io_std_rep(struct korb_vm *const vm, uint32_t which) {
    return which < vm->io_cnt ? vm->io_reps[which] : NULL;
}
/* A scratch in-memory sink: `KorbIORep mem = KORB_IO_MEM_SINK;`, write into it,
 * read the bytes off mem.wbuf/mem.wlen, then free(mem.wbuf). */
#define KORB_IO_MEM_SINK ((KorbIORep){ .fd = KORB_IO_FD_MEM })

/* ---- the byte layer -----------------------------------------------------
 * Every read and write in the interpreter funnels through these.  They are the
 * only place that touches a descriptor, which is what keeps the eventual
 * "try → EAGAIN → park → retry" change confined to two functions. */

/* Wait for `fd` to become ready, letting every other green thread run.
 *
 * Discipline, and the reason it is spelled out here: the order is always
 * "try the syscall → EAGAIN → park → retry", never "park → syscall".  poll
 * reporting a descriptor readable does not promise the next read will not
 * block (a spurious wakeup, or another thread draining the same fd first),
 * so a blocking call after a park would stall every thread in the process.
 *
 * Parking may GC — other threads allocate while we are away — so no caller
 * may hold a pointer into a movable object across this.  That is why the
 * transfer buffers live in the rep, which libc allocated and never moves. */
/* IO::TimeoutError — a Ruby-side class, so raise a plain exception carrying it. */
static RESULT
korb_raise_io_timeout(CTX *c, korb_value *slots, const char *msg)
{
    const korb_value io = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));
    korb_value cls = KORB_NIL;
    if (KORB_CLASS_P(io)) {
        const uint32_t ix = korb_const_index_owned(c->vm, korb_intern_lit(c->vm, "TimeoutError", 12), io);
        if (ix != UINT32_MAX) cls = c->vm->const_vals[ix];
    }
    slots[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "%s", msg);
    if (KORB_CLASS_P(slots[0]) && KORB_EXC_P(r.value))
        korb_exc_class_set(c, VAL2EXC(r.value), slots[0]);
    return r;
}
/* A non-blocking fiber's park: scheduler.io_wait when one is set (rb_io_wait); false = none, poll as usual */
static __attribute__((noinline, cold)) RESULT
korb_io_park_sched(CTX *c, korb_value *slots, const KorbIORep *const rep, short events, bool *const done) {
    slots[1] = UNWRAP(korb_fiber_current_scheduler(c, slots + 2));
    if (slots[1] == KORB_NIL) return RESULT_OK(KORB_NIL);
    *done = true;
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));
    slots[2] = LONG2FIX(rep->fd);
    slots[3] = LONG2FIX(events == POLLOUT ? 4 : 1);   /* IO::WRITABLE / IO::READABLE */
    slots[4] = KORB_NIL;
    if (rep->has_timeout) slots[4] = UNWRAP(korb_float_new(c, slots + 5, rep->timeout_s));
    return korb_send(c, slots + 5, korb_intern_lit(c->vm, "__sched_park", 12), 0, 4);
}
static RESULT korb_io_park(CTX *c, korb_value *slots, const KorbIORep *const rep, short events) {
    if (UNLIKELY(c->vm->running_fiber != NULL && !c->vm->running_fiber->blocking)) {
        bool done = false;
        const RESULT sr = korb_io_park_sched(c, slots, rep, events, &done);
        if (done || sr.state != KORB_NORMAL) return sr;
    }
    struct pollfd pf; pf.fd = rep->fd; pf.events = events; pf.revents = 0;
    ssize_t ready = 0;
    const double tmo = rep->has_timeout ? rep->timeout_s : -1.0;
    CHECK(korb_blop_poll_wait(c, slots, &pf, 1, tmo, &ready));
    if (UNLIKELY(tmo >= 0.0 && ready == 0)) {
        ((KorbIORep *)(uintptr_t)rep)->timed_out = 1;
        return korb_raise_io_timeout(c, slots, "Blocking operation timed out!");
    }
    return RESULT_OK(KORB_NIL);
}
/* true when the errno from a just-failed syscall means "would block". */
static bool korb_io_would_block(int e) { return e == EAGAIN || e == EWOULDBLOCK; }
/* The open of a read-only FIFO returned without waiting for a writer (it cannot
 * stall the scheduler), and read(2) there says EOF while none has attached.
 * Park until data or a hang-up instead: Linux reports neither before a writer. */
static RESULT korb_io_fifo_wait(CTX *c, korb_value *slots, KorbIORep *const rep) {
    if (LIKELY(!rep->fifo_rd) || c == NULL) return RESULT_OK(KORB_NIL);
    rep->fifo_rd = 0;
    return korb_io_park(c, slots, rep, POLLIN);
}

/* Push the pending output out.  false (with errno set) on a write error; an
 * in-memory sink never flushes, so its bytes simply accumulate.
 *
 * `c` NULL means "must not park" (exit and close paths, where suspending is
 * either impossible or pointless); such a call falls back to blocking.
 * `perr` collects a raise delivered while parked (Thread#raise / #kill). */
static bool korb_io_flush_rep_p(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr) {
    if (rep->fd == KORB_IO_FD_MEM) return true;
    if (UNLIKELY(rep->fd < 0)) return false;
    while (rep->wpos < rep->wlen) {
        const ssize_t w = write(rep->fd, rep->wbuf + rep->wpos, rep->wlen - rep->wpos);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (korb_io_would_block(errno) && rep->nonblk && c != NULL) {
                const RESULT pr = korb_io_park(c, slots, rep, POLLOUT);   /* may GC */
                if (UNLIKELY(pr.state != KORB_NORMAL)) {
                    if (perr) *perr = pr;
                    return false;
                }
                if (UNLIKELY(rep->fd < 0)) { errno = EBADF; return false; }
                continue;
            }
            /* A vanished reader keeps the bytes: nothing can ever be emitted
               out of order, and #close must still report the EPIPE (CRuby).
               Any other failure drops them, or a retry would reorder output.
               A sync stream never buffers in CRuby, so it has nothing left. */
            if (errno != EPIPE || rep->sync) rep->wpos = rep->wlen = 0;
            return false;
        }
        rep->wpos += (uint32_t)w;                       /* another writer may drain the buffer while we park */
    }
    rep->wpos = rep->wlen = 0;
    return true;
}
/* non-parking shorthand for the paths that cannot suspend */
static bool korb_io_flush_rep(KorbIORep *const rep) { return korb_io_flush_rep_p(NULL, NULL, rep, NULL); }

/* Grow the write-behind buffer to hold at least `need` bytes. */
static bool korb_io_wbuf_grow(KorbIORep *const rep, uint32_t need) {
    uint32_t capa = rep->wcapa ? rep->wcapa : KORB_IO_BUFSZ;
    while (capa < need) capa *= 2;
    char *const nb = realloc(rep->wbuf, capa);
    if (!nb) return false;
    rep->wbuf = nb; rep->wcapa = capa;
    return true;
}

static inline bool korb_io_tty_p(KorbIORep *rep);
static void korb_io_unconvert_rest(KorbIORep *const rep);
/* Write where the reader is, using raw byte offsets. */
static inline void korb_io_unread(KorbIORep *const rep, const bool discard_rbuf) {
    if (UNLIKELY(rep->rpos < rep->rlen) && !rep->noseek && rep->fd >= 0 && (!rep->univ || (korb_io_unconvert_rest(rep), rep->cvt == 0))) {
        if (lseek(rep->fd, -(off_t)(rep->rlen - rep->rpos), SEEK_CUR) < 0) {
            if (errno == ESPIPE) {
                rep->noseek = 1;
                if (discard_rbuf && (rep->popen_duplex || korb_io_tty_p(rep))) return;
            }
            if (!discard_rbuf) return;
        }
        rep->rpos = rep->rlen = rep->cvt = 0;
    }
}

/* Buffer n bytes for output.
 *
 * `p` typically points into a String, so it must not be read across a park: a
 * GC there would move it.  For a stream that can park we therefore take the
 * whole run into the rep's buffer first and only then drain, so every park
 * happens with no borrowed pointer live. */
static bool korb_io_wr_p(CTX *c, korb_value *slots, KorbIORep *const rep, const char *p, size_t n, RESULT *perr) {
    if (UNLIKELY(!korb_io_open_p(rep))) return false;
    korb_io_unread(rep, false);
    const bool parks = rep->nonblk && c != NULL;
    if (rep->fd == KORB_IO_FD_MEM || parks) {            /* capture, or copy-then-drain */
        if (rep->wlen + n > rep->wcapa) {
            if (rep->wpos > 0) {
                rep->wlen -= rep->wpos;
                memmove(rep->wbuf, rep->wbuf + rep->wpos, rep->wlen);
                rep->wpos = 0;
            }
            if (rep->wlen + n > rep->wcapa && !korb_io_wbuf_grow(rep, (uint32_t)(rep->wlen + n))) return false;
        }
        const uint32_t old = rep->wlen;
        memcpy(rep->wbuf + rep->wlen, p, n);
        rep->wlen += (uint32_t)n;                        /* `p` is dead from here on */
        if (rep->fd == KORB_IO_FD_MEM) return true;
        if (!(rep->sync || rep->wlen - rep->wpos >= KORB_IO_BUFSZ || korb_io_tty_p(rep))) return true;
        if (korb_io_flush_rep_p(c, slots, rep, perr)) return true;
        /* CRuby writes a bulk run directly, so an EPIPE leaves it out of the buffer #close re-flushes */
        if ((!perr || perr->state == KORB_NORMAL) && errno == EPIPE && n >= KORB_IO_BUFSZ && rep->wlen == old + n) {
            if (rep->wpos < old) rep->wlen = old;
            else rep->wpos = rep->wlen = 0;
        }
        return false;
    }
    /* A bulk write goes straight to the descriptor: copying it through the
       buffer would cost a memcpy per byte and buy nothing. */
    if (n >= KORB_IO_BUFSZ) {
        if (!korb_io_flush_rep_p(c, slots, rep, perr)) return false;
        size_t off = 0;
        while (off < n) {
            const ssize_t w = write(rep->fd, p + off, n - off);
            if (w < 0) { if (errno == EINTR) continue; return false; }
            off += (size_t)w;
        }
        return true;
    }
    if (rep->wcapa == 0 && !korb_io_wbuf_grow(rep, KORB_IO_BUFSZ)) return false;
    while (n > 0) {
        if (rep->wlen == rep->wcapa && !korb_io_flush_rep_p(c, slots, rep, perr)) return false;
        const uint32_t room = rep->wcapa - rep->wlen;
        const uint32_t take = n < room ? (uint32_t)n : room;
        memcpy(rep->wbuf + rep->wlen, p, take);
        rep->wlen += take; p += take; n -= take;
    }
    return (rep->sync || korb_io_tty_p(rep)) ? korb_io_flush_rep_p(c, slots, rep, perr) : true;
}
/* non-parking shorthand (diagnostics, exit paths, in-memory sinks) */
static bool korb_io_wr(KorbIORep *const rep, const char *p, size_t n) {
    return korb_io_wr_p(NULL, NULL, rep, p, n, NULL);
}

/* Bytes available in the read-ahead buffer, refilling it when empty.  0 = EOF.
 *
 * MAY GC when it parks (see korb_io_park): a caller must re-derive any pointer
 * into a movable object afterwards.  The destination buffer here is the rep's
 * own, which is why the refill itself is safe.  `c` NULL = must not park. */
/* A blocking read(2) on a pipe / tty / socket can wait forever, and nothing
 * interrupts it: waiting in the pump first lets a signal (Ctrl-C) and the
 * other green threads through.  Regular files are always ready. */
static bool korb_io_slow_p(KorbIORep *const rep) {
    if (rep->slow_fd1 != rep->fd + 1) {
        struct stat st;
        rep->slow = fstat(rep->fd, &st) == 0 && !S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode) && !S_ISBLK(st.st_mode);
        rep->tty = rep->slow && S_ISCHR(st.st_mode) && isatty(rep->fd);
        rep->slow_fd1 = rep->fd + 1;
    }
    return rep->slow;
}
static inline bool korb_io_tty_p(KorbIORep *const rep) {
    if (LIKELY(rep->slow_fd1 == rep->fd + 1)) return rep->tty;   /* memo hit: no call on every write */
    return korb_io_slow_p(rep) && rep->tty;
}
/* Before a read(2) on a blocking pipe / tty / socket: a blocking read would
 * stop every green thread, so wait in the pump, and cap *want at what is
 * there — readiness is no reservation, another reader (thread or process) may
 * drain the fd first.  No-op for regular files. */
static RESULT korb_io_slow_wait(CTX *c, korb_value *slots, KorbIORep *const rep, size_t *const want) {
    if (!korb_io_slow_p(rep)) return RESULT_OK(KORB_NIL);
    for (;;) {
        struct pollfd now = { .fd = rep->fd, .events = POLLIN, .revents = 0 };
        if (poll(&now, 1, 0) == 1) {                      /* EINTR / nothing yet: park below */
            int avail = 0;   /* ready and empty is EOF / error (a half-closed socket has no POLLHUP): read reports it */
            if (ioctl(rep->fd, FIONREAD, &avail) == 0 && avail > 0 && (size_t)avail < *want) *want = (size_t)avail;
            return RESULT_OK(KORB_NIL);
        }
        CHECK(korb_io_park(c, slots, rep, POLLIN));      /* may GC */
        if (UNLIKELY(!korb_io_open_p(rep)))
            return korb_raise(c, slots, KORB_E_IOERROR, 0, "stream closed in another thread");
    }
}
#if KORB_BLOP_ENGINE == 2
static void *korb_io_rbuf_dst(void *rep);   /* fwd */
#endif
/* errfn: the CRuby function a failed read(2) is reported from (NULL: io_fillbuf, which also shows the fd). */
static uint32_t korb_io_fill_fn(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr, const char *const errfn) {
    if (rep->rpos < rep->rlen) return rep->rlen - rep->rpos;
    rep->rpos = rep->rlen = rep->cvt = 0;
    if (UNLIKELY(!korb_io_open_p(rep)) || rep->fd == KORB_IO_FD_MEM || rep->eof) return 0;
    /* A duplex stream (socketpair, "r+" popen, a socket) may hold buffered
     * output that the peer is waiting for; blocking in read(2) without sending
     * it first deadlocks both sides. */
    if (rep->wlen > 0) (void)korb_io_flush_rep(rep);
    if (rep->rcapa == 0) {
        rep->rbuf = malloc(KORB_IO_BUFSZ);
        if (!rep->rbuf) return 0;
        rep->rcapa = KORB_IO_BUFSZ;
    }
    { const RESULT fr = korb_io_fifo_wait(c, slots, rep); if (UNLIKELY(fr.state != KORB_NORMAL)) { if (perr) *perr = fr; return 0; } }
    size_t want = rep->rcapa;
    if (!rep->nonblk && c != NULL) {
        const RESULT wr = korb_io_slow_wait(c, slots, rep, &want);   /* may GC */
        if (UNLIKELY(wr.state != KORB_NORMAL)) { if (perr) *perr = wr; return 0; }
    }
    for (;;) {
        ssize_t n0 = read(rep->fd, rep->rbuf, want);
#if KORB_BLOP_ENGINE == 2
        if (n0 < 0 && korb_io_would_block(errno) && rep->nonblk && c != NULL && korb_blop_rw_ok(c->vm)) {
            ssize_t got = 0;                         /* io_uring: the read itself waits on the ring (no POLL + read again) */
            const RESULT pr = korb_blop_read_wait(c, slots, rep->fd, want, rep->has_timeout ? rep->timeout_s : -1.0,
                                                  korb_io_rbuf_dst, rep, &got);   /* may GC */
            if (UNLIKELY(pr.state != KORB_NORMAL)) { if (perr) *perr = pr; return 0; }
            if (UNLIKELY(!korb_io_open_p(rep))) {
                if (perr) *perr = korb_raise(c, slots, KORB_E_IOERROR, 0, "stream closed in another thread");
                return 0;
            }
            if (UNLIKELY(got == -ETIMEDOUT)) {
                rep->timed_out = 1;
                if (perr) *perr = korb_raise_io_timeout(c, slots, "Blocking operation timed out!");
                return 0;
            }
            if (got >= 0) n0 = got; else { errno = (int)-got; n0 = -1; }
        }
#endif
        const ssize_t n = (n0 < 0 && KORB_IO_DUPLEX_EOF(rep)) ? 0 : n0;
        if (n < 0) {
            if (errno == EINTR) continue;
            if (korb_io_would_block(errno) && rep->nonblk && c != NULL) {
                const RESULT pr = korb_io_park(c, slots, rep, POLLIN);   /* may GC */
                if (UNLIKELY(pr.state != KORB_NORMAL)) { if (perr) *perr = pr; return 0; }
                if (UNLIKELY(!korb_io_open_p(rep))) {    /* closed by another green thread */
                    if (perr) *perr = korb_raise(c, slots, KORB_E_IOERROR, 0, "stream closed in another thread");
                    return 0;
                }
                continue;                                /* ready (maybe) → try again, never block */
            }
            /* a real read(2) failure (EISDIR, EIO, EBADF, ...) is an exception,
             * not EOF — swallowing it made `File.open(dir).read` return nil */
            if (perr && c != NULL && !korb_io_would_block(errno)) {
                char wb[PATH_MAX + 32];
                *perr = korb_raise_errno(c, slots, errno, errfn ? errfn : "io_fillbuf", korb_io_err_where(rep, errfn == NULL, wb, sizeof wb));
            }
            return 0;
        }
        if (n == 0) { if (!korb_io_tty_p(rep)) rep->eof = 1; return 0; }   /* a terminal's ^D is not the end: it reads on */
        rep->rlen = (uint32_t)n;
        return rep->rlen;
    }
}
static inline uint32_t korb_io_fill_p(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr) {
    return korb_io_fill_fn(c, slots, rep, perr, NULL);
}

/* One byte, or -1 at EOF.  Parks rather than stalling when the stream can. */
static int korb_io_getb_p(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr) {
    if (rep->rpos >= rep->rlen && korb_io_fill_p(c, slots, rep, perr) == 0) return -1;
    return (unsigned char)rep->rbuf[rep->rpos++];
}

/* korb_io_fill_p for the text readers of a universal-newline stream: the bytes
 * handed out are converted (the byte readers keep using the raw fill). */
static uint32_t korb_io_fill_conv_p(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr);
static __attribute__((noinline)) uint32_t korb_io_fill_text_fn(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr, const char *const errfn) {
    if (rep->rconv) return korb_io_fill_conv_p(c, slots, rep, perr);
    for (;;) {
        const uint32_t avail = korb_io_fill_fn(c, slots, rep, perr, errfn);
        if (avail == 0 || rep->cvt >= rep->rlen) return avail;
        const uint32_t from = rep->cvt > rep->rpos ? rep->cvt : rep->rpos;
        uint8_t skip = (from == 0) ? rep->nl_skip : 0;
        rep->uraw_len = 0;                                /* a fresh chunk keeps its raw form for #binmode */
        if (from == 0) {
            rep->ugend = rep->ugorig = 0;
            if (rep->rlen > rep->uraw_capa) {
                char *const nb = realloc(rep->uraw, rep->rlen);
                if (nb) { rep->uraw = nb; rep->uraw_capa = rep->rlen; }
            }
            if (rep->rlen <= rep->uraw_capa) { memcpy(rep->uraw, rep->rbuf, rep->rlen); rep->uraw_len = rep->rlen; rep->uraw_skip = skip; }
        }
        const uint32_t n = korb_univ_nl_inplace(rep->rbuf + from, rep->rlen - from, &skip);
        rep->uraw_out = from == 0 ? n : 0;
        rep->nl_skip = skip;
        rep->rlen = from + n;
        rep->cvt = rep->rlen;
        if (rep->rlen > rep->rpos) return rep->rlen - rep->rpos;   /* else the chunk was a lone skipped \n: read on */
    }
}
#define KORB_IO_FILL_TXT_FN(c_, slots_, rep_, perr_, fn_) \
    (UNLIKELY((rep_)->univ || (rep_)->rconv) ? korb_io_fill_text_fn((c_), (slots_), (rep_), (perr_), (fn_)) : korb_io_fill_fn((c_), (slots_), (rep_), (perr_), (fn_)))
#define KORB_IO_FILL_TXT(c_, slots_, rep_, perr_) KORB_IO_FILL_TXT_FN(c_, slots_, rep_, perr_, NULL)
/* The converting fill: rbuf holds converted text only.  When it runs dry, convert the raw
 * bytes waiting (reading more when they end inside a character); an error found
 * while converting is raised after the text before it has been read, as CRuby does. */
static uint32_t korb_io_fill_conv_p(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr) {
    struct korb_io_rconv *const rc = rep->rconv;
    if (UNLIKELY(rc->rbuf_raw)) {                         /* back to text after a byte read: the raw rest is converted */
        rc->rbuf_raw = 0;
        const uint32_t n = rep->rlen - rep->rpos;
        if (n > 0) {
            if (rc->rawlen + n > rc->rawcapa) {
                uint32_t nc = rc->rawcapa ? rc->rawcapa : 64;
                while (nc < rc->rawlen + n) nc *= 2;
                unsigned char *const nr = realloc(rc->raw, nc);
                if (!nr) { fprintf(stderr, "koruby: oom (read converter)\n"); abort(); }
                rc->raw = nr; rc->rawcapa = nc;
            }
            memmove(rc->raw + n, rc->raw, rc->rawlen);
            memcpy(rc->raw, rep->rbuf + rep->rpos, n);
            rc->rawlen += n; rc->starved = 0;
        }
        rep->rpos = rep->rlen = rep->cvt = 0;
    }
    for (;;) {
        if (rep->rpos < rep->rlen) {
            if (rep->cvt < rep->rlen) rep->cvt = rep->rlen;   /* pushed-back text is already converted */
            return rep->rlen - rep->rpos;
        }
        rep->rpos = rep->rlen = rep->cvt = 0;
        if (rc->pend >= 0) {                              /* Encoding::InvalidByteSequenceError / UndefinedConversionError */
            const int code = rc->pend;
            rc->pend = -1;
            if (perr && c != NULL) {
                slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));
                slots[1] = LONG2FIX(code);
                const char *const sv[4] = { rc->fromb, rc->tob, rc->pend_bytes, rc->pend_after };
                const uint32_t sl[4] = { (uint32_t)strlen(rc->fromb), (uint32_t)strlen(rc->tob), rc->pend_len, rc->pend_alen };
                for (int k = 0; k < 4; k++) {
                    const RESULT sr = korb_str_new(c, slots + 2 + k, sv[k], sl[k]);
                    if (UNLIKELY(sr.state != KORB_NORMAL)) { *perr = sr; return 0; }
                    slots[2 + k] = sr.value;
                }
                slots[6] = LONG2FIX((korb_sword_t)rc->pend_cp);
                *perr = korb_send(c, slots + 7, korb_intern_lit(c->vm, "__rconv_error", 13), 0, 6);
            }
            return 0;
        }
        if (rc->rawlen > 0 && !rc->starved) {
            struct korb_tc_out out = { rep->rbuf, 0, rep->rcapa };   /* straight into rbuf (empty here) */
            int ec = -1; size_t epos = 0; uint32_t ecp = 0, elen = 0;
            const size_t used = korb_tc_run(&rc->from, rc->fromb, &rc->to, rc->raw, rc->rawlen, (rc->chunk ? 16u : 48u) | rc->flags, rc->repl, rc->repl_len, -1, &out,
                                            &rc->smode, &rc->dmode, &ec, &epos, &ecp, &elen);
            size_t drop = used;
            if (ec == 3) rc->starved = 1;                 /* a split character: wait for the rest */
            else if (ec >= 0) {                           /* the error, after the text before it */
                rc->pend = (int8_t)ec; rc->pend_cp = ecp;
                rc->pend_len = elen < sizeof rc->pend_bytes ? elen : (uint32_t)sizeof rc->pend_bytes;
                memcpy(rc->pend_bytes, rc->raw + epos, rc->pend_len);
                const size_t rest = rc->rawlen - (epos + elen);
                rc->pend_alen = 0;
                if (ec == 0 && rest > 0 && (rc->from.kind != KTC_ISO2022JP || (rc->raw[epos] >= 0x21 && rc->raw[epos] <= 0x7E))) {   /* CRuby names one byte of what follows (ISO-2022-JP: only after a valid lead byte) */
                    rc->pend_after[0] = (char)rc->raw[epos + elen]; rc->pend_alen = 1;
                }
                drop = epos + elen;
            }
            memmove(rc->raw, rc->raw + drop, rc->rawlen - drop);
            rc->rawlen -= (uint32_t)drop;
            rep->rbuf = out.b; rep->rcapa = (uint32_t)out.capa;   /* korb_tc_put may have grown it */
            if (out.len > 0) {
                rep->rpos = 0; rep->rlen = (uint32_t)out.len;
                if (rep->univ) {
                    uint8_t skip = rep->nl_skip;
                    rep->rlen = korb_univ_nl_inplace(rep->rbuf, rep->rlen, &skip);
                    rep->nl_skip = skip;
                }
                rep->cvt = rep->rlen;
            }
            continue;
        }
        const uint32_t n = korb_io_fill_p(c, slots, rep, perr);   /* raw bytes into rbuf */
        if (perr && perr->state != KORB_NORMAL) return 0;
        if (n == 0) {                                     /* EOF */
            if (rc->rawlen > 0) {                         /* a character cut off at the end */
                rc->pend = 3;
                rc->pend_len = rc->rawlen < sizeof rc->pend_bytes ? rc->rawlen : (uint32_t)sizeof rc->pend_bytes;
                memcpy(rc->pend_bytes, rc->raw, rc->pend_len);
                rc->pend_alen = 0; rc->rawlen = 0; rc->starved = 0;
                continue;
            }
            return 0;
        }
        if (rc->rawlen + n > rc->rawcapa) {
            uint32_t nc = rc->rawcapa ? rc->rawcapa : 64;
            while (nc < rc->rawlen + n) nc *= 2;
            unsigned char *const nr = realloc(rc->raw, nc);
            if (!nr) { fprintf(stderr, "koruby: oom (read converter)\n"); abort(); }
            rc->raw = nr; rc->rawcapa = nc;
        }
        memcpy(rc->raw + rc->rawlen, rep->rbuf + rep->rpos, n);
        rc->rawlen += n;
        rep->rpos = rep->rlen = rep->cvt = 0;
        rc->starved = 0;
    }
}
/* "rt" / "r+t": a readable text-mode stream reads with universal newline (CRuby, also on Unix) */
static uint8_t korb_mode_univ(const char *const m) {
    bool t = false, b = false, plus = false;
    for (const char *p = m; p && *p && *p != ':'; p++) { t |= *p == 't'; b |= *p == 'b'; plus |= *p == '+'; }
    return (uint8_t)(t && !b && m != NULL && (m[0] == 'r' || plus));
}
static int korb_io_getb_text_p(CTX *c, korb_value *slots, KorbIORep *const rep, RESULT *perr) {
    if ((rep->rpos >= rep->rlen || UNLIKELY((rep->univ || rep->rconv) && rep->cvt < rep->rlen)) && KORB_IO_FILL_TXT(c, slots, rep, perr) == 0) return -1;
    return (unsigned char)rep->rbuf[rep->rpos++];
}

/* Raise a write error.  EPIPE on stdout carries SIGPIPE: uncaught, the process
 * then dies by that signal without a message (CRuby's FMODE_SIGNAL_ON_EPIPE). */
/* the path CRuby names in a write error: the opened file's, <STDOUT> / <STDERR> for the standard streams, none for a pipe */
static const char *korb_io_err_path(const KorbIORep *const rep) {
    if (rep == NULL) return NULL;
    if (rep->path != NULL) return rep->path;
    return rep->fd == 1 ? "<STDOUT>" : rep->fd == 2 ? "<STDERR>" : NULL;
}
static RESULT korb_raise_write_errno_f(CTX *c, korb_value *slots, const KorbIORep *const rep, const int e, const char *const func) {
    const char *const path = korb_io_err_path(rep);
    RESULT r = path != NULL ? korb_raise_errno(c, slots, e, func, path) : korb_raise_errno(c, slots, e, NULL, NULL);
    if (e == EPIPE && rep != NULL && rep->sig_epipe && KORB_EXC_P(r.value)) {
        slots[0] = r.value;
        CHECK(korb_exc_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_intern_lit(c->vm, "__signo", 7)), LONG2FIX(SIGPIPE)));
        r.value = slots[0];
    }
    return r;
}
static RESULT korb_raise_write_errno(CTX *c, korb_value *slots, const KorbIORep *const rep, const int e) {
    return korb_raise_write_errno_f(c, slots, rep, e, "rb_sys_fail_on_write");
}

static RESULT korb_io_flush_checked(CTX *c, korb_value *slots, KorbIORep *const rep,
                                   const KorbIORep *const error_rep) {
    RESULT err = RESULT_OK(KORB_NIL);
    if (korb_io_flush_rep_p(c, slots, rep, &err)) return err;
    if (err.state != KORB_NORMAL) return err;
    return korb_raise_write_errno(c, slots, error_rep, errno);
}

/* Write to a sink, reporting a vanished reader as Errno::EPIPE.
 *
 * SIGPIPE is caught by a no-op (see korb_init_io), so nothing kills us on a
 * broken pipe any more — the write path itself has to notice.  Without this a
 * `loop { puts }` into a closed pipe would spin forever instead of ending the
 * program, which is what CRuby does. */
static RESULT korb_io_wr_checked(CTX *c, korb_value *slots, KorbIORep *const rep, const char *p, size_t n) {
    RESULT werr = RESULT_OK(KORB_NIL);
    errno = 0;
    if (!korb_io_wr_p(c, slots, rep, p, n, &werr)) {
        if (UNLIKELY(werr.state != KORB_NORMAL)) return werr;
        if (errno != 0) return korb_raise_write_errno(c, slots, rep, errno);   /* any failure, as CRuby (EBADF: fd closed under us) */
    }
    return RESULT_OK(KORB_NIL);
}

/* Write, propagating a raise delivered while parked (Thread#raise / #kill). */
#define KORB_IO_WR(c_, slots_, rep_, p_, n_) do {                              \
    RESULT werr__ = RESULT_OK(KORB_NIL);                                       \
    errno = 0;                                                                 \
    const bool wok__ = korb_io_wr_p((c_), (slots_), (rep_), (p_), (n_), &werr__); \
    if (UNLIKELY(werr__.state != KORB_NORMAL)) return werr__;                  \
    /* Only EPIPE (a vanished reader) and EMSGSIZE (an oversized datagram):    \
       a write that fails for any other reason has always been silent          \
       here, and turning those into raises changes unrelated paths. */          \
    if (UNLIKELY(!wok__ && errno != 0)) {   /* any failed write raises (CRuby); a dropped one lost data */ \
        (rep_)->wpos = (rep_)->wlen = 0;                                          \
        return korb_raise_write_errno((c_), (slots_), (rep_), errno);          \
    }                                                                          \
} while (0)

/* Push bytes back so the next read returns them.  Unlike a FILE*'s one-byte
 * pushback this takes a whole run, because the buffer is ours to shift. */
static bool korb_io_unget(KorbIORep *const rep, const char *p, uint32_t n) {
    if (n == 0) return true;
    if (n <= rep->rpos) {                                /* fits in the space already consumed */
        rep->rpos -= n;
        memcpy(rep->rbuf + rep->rpos, p, n);
        return true;
    }
    const uint32_t live = rep->rlen - rep->rpos;
    if (live + n > rep->rcapa) {                         /* make room ahead of the live bytes */
        uint32_t capa = rep->rcapa ? rep->rcapa : KORB_IO_BUFSZ;
        while (capa < live + n) capa *= 2;
        char *const nb = realloc(rep->rbuf, capa);
        if (!nb) return false;
        rep->rbuf = nb; rep->rcapa = capa;
    }
    memmove(rep->rbuf + n, rep->rbuf + rep->rpos, live);
    memcpy(rep->rbuf, p, n);
    rep->cvt = rep->cvt > rep->rpos ? n + rep->cvt - rep->rpos : n;   /* pushed-back bytes count as converted (CRuby) */
    rep->rpos = 0; rep->rlen = live + n;
    rep->eof = 0;                                        /* there is data again */
    return true;
}

/* IO#ungetc / #ungetbyte: CRuby sizes the buffer once (at least the first run), so pushing back past it fails. */
static bool korb_io_unget_user(KorbIORep *const rep, const char *p, uint32_t n) {
    if (rep->rcapa && rep->rlen - rep->rpos + n > rep->rcapa) return false;
    const uint32_t old_rpos = rep->rpos, oend = rep->ugend, oorig = rep->ugorig;
    if (!korb_io_unget(rep, p, n)) return false;
    if (UNLIKELY(rep->univ)) {                           /* CRuby keeps the pushed-back text in cbuf: it is not part of the raw position */
        rep->ugorig = old_rpos >= oend ? oorig + (old_rpos - oend) : oorig;
        rep->ugend = old_rpos < oend ? oend + (rep->rpos + n - old_rpos) : rep->rpos + n;
    }
    return true;
}

/* Discard the read-ahead — the descriptor is about to move under us. */
static void korb_io_drop_rbuf(KorbIORep *const rep) { rep->rpos = rep->rlen = rep->cvt = 0; rep->ugend = rep->ugorig = 0; rep->eof = 0; rep->nl_skip = 0; rep->noseek = 0; korb_io_rconv_reset(rep); }

/* univ: how many raw bytes of the last chunk the text read so far came from (the \r\n of a converted \n counts once it is read) */
static bool korb_io_univ_raw_used(const KorbIORep *const rep, uint32_t *const used) {
    if (rep->rconv || rep->uraw_len == 0 || rep->cvt < rep->ugend || rep->ugorig + (rep->cvt - rep->ugend) != rep->uraw_out) return false;
    const uint32_t k = rep->rpos >= rep->ugend ? rep->ugorig + (rep->rpos - rep->ugend) : rep->ugorig;
    if (k > rep->uraw_out) return false;
    uint32_t i = 0, o = 0;
    if (rep->uraw_skip && rep->uraw[0] == '\n') i = 1;
    while (i < rep->uraw_len && o < k) {
        if (rep->uraw[i] == '\r' && i + 1 < rep->uraw_len && rep->uraw[i + 1] == '\n') i += 2; else i++;
        o++;
    }
    *used = i;
    return true;
}
/* the bytes the descriptor is ahead of the caller by (CRuby: rbuf.len, raw) */
static off_t korb_io_unread_back(const KorbIORep *const rep) {
    uint32_t used;
    if (UNLIKELY(rep->univ) && rep->cvt == rep->rlen && korb_io_univ_raw_used(rep, &used)) return (off_t)(rep->uraw_len - used);
    return (off_t)(rep->rlen - rep->rpos);
}

/* Subtract read-ahead from the descriptor offset after flushing output. */
static off_t korb_io_tell_rep(const KorbIORep *const rep, const off_t at) {
    const struct korb_io_rconv *const rc = rep->rconv;
    if (UNLIKELY(rc != NULL) && !rc->rbuf_raw) {          /* unread converted text and unconverted bytes count by their raw size */
        size_t back = rc->rawlen;
        if (rep->rlen > rep->rpos) {
            struct korb_tc_out out = { NULL, 0, 0 };
            uint8_t sm = KTC_JIS_ASCII, dm = KTC_JIS_ASCII;
            int ec = -1; size_t epos = 0; uint32_t ecp = 0, elen = 0;
            (void)korb_tc_run(&rc->to, rc->tob, &rc->from, (const unsigned char *)rep->rbuf + rep->rpos, rep->rlen - rep->rpos, 0, NULL, 0, -1, &out,
                              &sm, &dm, &ec, &epos, &ecp, &elen);
            back += ec < 0 ? out.len : rep->rlen - rep->rpos;
            free(out.b);
        }
        return at - (off_t)back;
    }
    return at - korb_io_unread_back(rep);
}

static off_t korb_io_seek_rep(KorbIORep *const rep, off_t off, int whence) {
    if (UNLIKELY(!korb_io_open_p(rep)) || rep->fd == KORB_IO_FD_MEM) return -1;
    if (!korb_io_flush_rep(rep)) return -1;
    /* SEEK_CUR is relative to what the caller has seen, not to where the
       descriptor sits after a refill. */
    if (whence == SEEK_CUR) off -= korb_io_unread_back(rep);
    korb_io_drop_rbuf(rep);
    return lseek(rep->fd, off, whence);
}

/* Flush, close the descriptor and release the buffers.  Idempotent. */
/* keep_fd: `autoclose = false` detaches the object from the descriptor without
 * closing it (webrick hands the fd to TCPServer.for_fd, then closes the Socket). */
/* Case-insensitive "bom|" in a mode string ("r:bom|utf-8").  CRuby consumes the
 * BOM at OPEN time, so a plain binary read has to already be past it. */
static bool korb_modestr_has_bom(const char *m)
{
    const char *const colon = strchr(m, ':');             /* only the external-encoding field of "r:BOM|enc" counts ("r:xBOM|UTF-8" does not) */
    return colon != NULL && strncasecmp(colon + 1, "bom|", 4) == 0;
}
/* → the errno of a failed close(2) (EBADF: someone else closed the descriptor), else 0 */
static int korb_io_close_rep_fd(struct korb_vm *const vm, KorbIORep *const rep, const bool keep_fd) {
    if (!rep) return 0;
    int err = 0;
    if (rep->fd >= 0) {
        (void)korb_io_flush_rep(rep);
        korb_blop_wake_fd(vm, rep->fd);   /* 閉じる前に: 番号が再利用されると起こせない */
        if (!keep_fd && close(rep->fd) < 0 && errno == EBADF) err = EBADF;
    }
    rep->fd = -1;
    free(rep->rbuf); rep->rbuf = NULL; rep->rcapa = rep->rpos = rep->rlen = 0;
    free(rep->uraw); rep->uraw = NULL; rep->uraw_len = rep->uraw_capa = rep->uraw_out = 0;
    free(rep->wbuf); rep->wbuf = NULL; rep->wcapa = rep->wpos = rep->wlen = 0;
    korb_io_rconv_free(rep);
    rep->eof = 0;
    return err;
}

/* Push out whatever the std streams still hold.  With stdio gone nothing does
 * this for us at exit, so every path that leaves the process goes through it. */
void korb_io_stdin_unread(struct korb_vm *const vm, const char *const p, const size_t n) {
    if (vm->io_cnt > 0 && vm->io_reps[0] && n <= UINT32_MAX) (void)korb_io_unget(vm->io_reps[0], p, (uint32_t)n);
}
void korb_io_flush_std(struct korb_vm *const vm) {
    for (uint32_t i = 0; i < 3 && i < vm->io_cnt; i++)
        if (vm->io_reps[i]) (void)korb_io_flush_rep(vm->io_reps[i]);
}
/* At exit every stream still open gets its pending output out (CRuby finalizes
 * each IO), not only the std ones: `IO.open(3).puts` in a spawned child. */
/* A sync-mode stream's leftover is abandoned, as #close does (CRuby's fptr_finalize_flush). */
void korb_io_flush_all(struct korb_vm *const vm) {
    for (uint32_t i = 0; i < vm->io_cnt; i++) {        /* the std streams first, as in CRuby */
        KorbIORep *const rep = vm->io_reps[i];
        if (rep && rep->wlen > 0 && rep->fd >= 0 && !rep->sync) (void)korb_io_flush_rep(rep);
    }
}
/* new IO/File instance of `klass` bound to `fd`.  slots[0..] scratch; result rooted by caller. */
static uint32_t korb_io_read_enc(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep);   /* fwd */
static uint32_t korb_io_byte_enc(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep);   /* fwd */
static int korb_io_write_enc(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep);       /* fwd */
static bool korb_io_wconv(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep);          /* fwd */
static RESULT korb_io_apply_read_enc(CTX *c, korb_value *slots, korb_ref io, korb_value *vslot, uint32_t tag);   /* fwd */
static RESULT korb_io_make_on_rep(CTX *c, korb_value *slots, const korb_value klass, const uint32_t idx, const int rw) {
    slots[0] = UNWRAP(korb_obj_new(c, slots, klass));
    CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_io_fp_mid(c)), LONG2FIX((korb_sword_t)idx)));
    CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_io_mode_mid(c)), LONG2FIX(rw)));
    korb_io_own(c->vm, idx, slots[0]);
    return RESULT_OK(slots[0]);
}
static RESULT korb_io_make(CTX *c, korb_value *slots, korb_value klass, int fd, int rw) {
    return korb_io_make_on_rep(c, slots, klass, korb_io_register(c->vm, fd, false), rw);
}

/* Each standard stream's global has a value per Ractor. */
static const struct {
    const char *gvar, *name;
    int fd, mode;
    bool sync, sig_epipe;
} korb_ractor_stdio[] = {
    {"$stdin",  "STDIN",  STDIN_FILENO,  1, false, false},
    {"$stdout", "STDOUT", STDOUT_FILENO, 2, false, true},
    {"$stderr", "STDERR", STDERR_FILENO, 2, true,  false},
};
enum { KORB_RACTOR_STDIO_COUNT = sizeof(korb_ractor_stdio) / sizeof(*korb_ractor_stdio) };

static RESULT
korb_io_std_object(CTX *c, korb_value *slots, const korb_value klass, const uint32_t i, const bool main)
{
    const uint32_t idx = main ? i : korb_io_register(c->vm, korb_ractor_stdio[i].fd, korb_ractor_stdio[i].sync);
    if (!main) {
        KorbIORep *const rep = c->vm->io_reps[idx];
        rep->keep_fd = 1;
        rep->sig_epipe = korb_ractor_stdio[i].sig_epipe;
    }
    slots[0] = UNWRAP(korb_io_make_on_rep(c, slots, klass, idx, korb_ractor_stdio[i].mode));
    const char *const name = korb_ractor_stdio[i].name;
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, name, (uint32_t)strlen(name)));
    CHECK(korb_ivar_set(c, slots + 2, KORB_REF_AT(&slots[0]),
                        ID2SYM(korb_intern_lit(c->vm, "@__io_std_name", 14)), slots[1]));
    if (!main)
        CHECK(korb_ivar_set(c, slots + 2, KORB_REF_AT(&slots[0]),
                            ID2SYM(korb_intern_lit(c->vm, "@autoclose", 10)), KORB_FALSE));
    return RESULT_OK(slots[0]);
}

#if KORB_BLOP_ENGINE == 2
/* where a ring READ's bytes go, asked once the reader runs again */
static void *korb_io_rbuf_dst(void *rep) { return ((KorbIORep *)rep)->rbuf; }
struct korb_io_strdst { korb_ref sref; uint32_t len; };
static void *korb_io_str_dst(void *p) { const struct korb_io_strdst *const d = p; return korb_str_ptr_w(VAL2STR(KORB_REF_GET(d->sref))) + d->len; }
#endif
/* ---- String-facing read helpers -----------------------------------------
 * The transfer target is a freshly allocated String's buffer: korb_str_alloc
 * hands back an uninitialized run of bytes and korb_io_rd allocates nothing, so
 * that (movable) buffer cannot be relocated underneath the copy.  The stream's
 * own read-ahead lives in the rep, which never moves — so once a read learns to
 * park, only the rep-side buffer is in play and this stays correct. */

/* Read up to `want` bytes.  *got_out is the byte count actually transferred. */
static RESULT korb_io_read_bytes(CTX *c, korb_value *slots, KorbIORep *rep, uint32_t want, uint32_t *got_out) {
    slots[0] = (korb_value)korb_str_alloc(c, slots, want);     /* root before any later alloc */
    const korb_ref sref = KORB_REF_AT(&slots[0]);
    uint32_t len = 0;
    RESULT err = RESULT_OK(KORB_NIL);
    /* an IO#timeout mid-read leaves what was read in the stream (CRuby keeps it buffered) */
    #define KORB_RB_FAIL(r_) do { const RESULT fr_ = (r_); \
        if (rep->timed_out && len > 0) { (void)korb_io_unget(rep, korb_str_ptr(VAL2STR(KORB_REF_GET(sref))), len); } \
        rep->timed_out = 0; return fr_; } while (0)
    while (len < want) {
        /* Buffer empty and a real descriptor: read straight into the result so
         * the descriptor is left exactly `want` bytes in.  Reading ahead here
         * would make a following #sysread skip what we buffered (CRuby). */
        if (rep->rpos >= rep->rlen && !rep->eof && korb_io_open_p(rep) && rep->fd >= 0) {
            if (rep->wlen > 0) (void)korb_io_flush_rep(rep);        /* duplex: don't deadlock the peer */
            { const RESULT fr = korb_io_fifo_wait(c, slots + 1, rep); if (UNLIKELY(fr.state != KORB_NORMAL)) KORB_RB_FAIL(fr); }   /* may GC: sref is rooted */
            size_t chunk = want - len;
            if (!rep->nonblk) { const RESULT wr = korb_io_slow_wait(c, slots + 1, rep, &chunk); if (UNLIKELY(wr.state != KORB_NORMAL)) KORB_RB_FAIL(wr); }
            KorbString *const s = VAL2STR(KORB_REF_GET(sref));
            ssize_t n0 = read(rep->fd, korb_str_ptr_w(s) + len, chunk);
#if KORB_BLOP_ENGINE == 2
            if (n0 < 0 && korb_io_would_block(errno) && rep->nonblk && korb_blop_rw_ok(c->vm)) {
                /* io_uring: the read waits on the ring.  It lands in the rep's (empty, unmoving) buffer — the String may
                 * move while we are parked — and is copied in after; at most `chunk`, so the fd is still left `want` in */
                struct korb_io_strdst sd = { sref, len };
                ssize_t got = 0;
                const RESULT pr = korb_blop_read_wait(c, slots + 1, rep->fd, chunk, rep->has_timeout ? rep->timeout_s : -1.0,
                                                      korb_io_str_dst, &sd, &got);   /* may GC */
                if (UNLIKELY(pr.state != KORB_NORMAL)) KORB_RB_FAIL(pr);
                if (UNLIKELY(!korb_io_open_p(rep)))
                    return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "stream closed in another thread");
                if (UNLIKELY(got == -ETIMEDOUT)) { rep->timed_out = 1; KORB_RB_FAIL(korb_raise_io_timeout(c, slots + 1, "Blocking operation timed out!")); }
                if (got >= 0) n0 = got; else { errno = (int)-got; n0 = -1; }
            }
#endif
            const ssize_t n = (n0 < 0 && KORB_IO_DUPLEX_EOF(rep)) ? 0 : n0;
            if (n < 0) {
                if (errno == EINTR) continue;
                if (korb_io_would_block(errno) && rep->nonblk) {
                    const RESULT pr = korb_io_park(c, slots + 1, rep, POLLIN);   /* may GC */
                    if (UNLIKELY(pr.state != KORB_NORMAL)) KORB_RB_FAIL(pr);
                    if (UNLIKELY(!korb_io_open_p(rep)))   /* closed by another green thread */
                        return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "stream closed in another thread");
                    continue;
                }
                { char wb[PATH_MAX + 32];
                  return korb_raise_errno(c, slots + 1, errno, "io_fread", korb_io_err_where(rep, false, wb, sizeof wb)); }
            }
            if (n == 0) { rep->eof = 1; break; }
            len += (uint32_t)n;
            korb_str_set_len(VAL2STR(KORB_REF_GET(sref)), len);                /* re-derive: park may have moved it */
            continue;
        }
        const uint32_t avail = korb_io_fill_p(c, slots + 1, rep, &err);   /* may park → may GC */
        if (UNLIKELY(err.state != KORB_NORMAL)) KORB_RB_FAIL(err);
        if (avail == 0) break;
        const uint32_t take = (want - len) < avail ? (want - len) : avail;
        KorbString *const s = VAL2STR(KORB_REF_GET(sref));   /* re-derive: the fill may have moved it */
        memcpy(korb_str_ptr_w(s) + len, rep->rbuf + rep->rpos, take);
        rep->rpos += take;
        len += take;
        korb_str_set_len(s, len);
    }
    KorbString *const s = VAL2STR(KORB_REF_GET(sref));
    korb_str_set_len(s, len);                                         /* shrink in place; capa stays */
    korb_str_ptr_w(s)[len] = '\0';
    *got_out = len;
    return RESULT_OK(KORB_REF_GET(sref));
    #undef KORB_RB_FAIL
}

/* Read to EOF into one String, growing as needed. */
static RESULT korb_io_read_all_bytes(CTX *c, korb_value *slots, KorbIORep *rep) {
    slots[0] = (korb_value)korb_str_alloc(c, slots, 0);
    korb_ref sref = KORB_REF_AT(&slots[0]);
    uint32_t len = 0;
    RESULT err = RESULT_OK(KORB_NIL);
    for (;;) {
        const uint32_t avail = LIKELY(!rep->univ && !rep->rconv) ? korb_io_fill_fn(c, slots + 1, rep, &err, "io_fread")   /* may park → may GC */
                                                                 : korb_io_fill_text_fn(c, slots + 1, rep, &err, NULL);   /* CRuby reads a universal-newline stream through io_fillbuf */
        if (UNLIKELY(err.state != KORB_NORMAL)) {         /* a timeout: what was read stays in the stream (CRuby) */
            if (rep->timed_out && len > 0) (void)korb_io_unget(rep, korb_str_ptr(VAL2STR(KORB_REF_GET(sref))), len);
            rep->timed_out = 0;
            return err;
        }
        if (avail == 0) break;
        /* keep s->len in step: korb_str_ensure's grow copies only s->len bytes,
           so a stale 0 here would drop everything read so far. */
        KorbString *const s = korb_str_ensure(c, slots + 1, sref, len + avail);
        memcpy(korb_str_ptr_w(s) + len, rep->rbuf + rep->rpos, avail);
        rep->rpos += avail;
        len += avail;
        korb_str_set_len(s, len);
    }
    KorbString *s = VAL2STR(KORB_REF_GET(sref));
    korb_str_set_len(s, len);
    korb_str_ptr_w(s)[len] = '\0';
    return RESULT_OK(KORB_REF_GET(sref));
}

/* Read one line, up to and including '\n' (nil at EOF).  The scan runs over the
 * rep's buffer, which stays put across the String growth below. */

/* obj.to_s as a String for a write (CRuby's rb_obj_as_string): a non-String #to_s gives rb_any_to_s's "#<C:0x…>".  The object is in slots[0]. */
static RESULT korb_io_obj_as_string(CTX *c, korb_value *slots) {
    RESULT r = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0);
    if (UNLIKELY(r.state != KORB_NORMAL) || LIKELY(KORB_STRING_P(r.value))) return r;
    if (!AROH_IS_GC_OBJECT(slots[0])) {
        char cn[192], b[240];
        korb_class_qname_into(c, korb_class_obj_of(c, slots[0]), cn, sizeof cn);
        const int bl = snprintf(b, sizeof b, "#<%s:0x%016zx>", cn, (size_t)(uintptr_t)slots[0]);
        return korb_str_new(c, slots + 1, b, (uint32_t)bl);
    }
    return korb_m_obj_to_s(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(slots + 1, 0));
}

/* coerce v to a String (to_s if needed) and write it; accumulate bytes. */
static RESULT korb_io_emit(CTX *c, korb_value *slots, korb_value v, KorbIORep *rep, size_t *nbytes) {
    if (!KORB_STRING_P(v)) {
        slots[0] = v;
        const RESULT r = korb_io_obj_as_string(c, slots);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        v = r.value;
    }
    if (KORB_STRING_P(v)) {
        const KorbString *const s = VAL2STR(v);
        const uint32_t n = s->len;                       /* a parked write may GC */
        KORB_IO_WR(c, slots, rep, korb_str_ptr(s), n);
        *nbytes += n;
    }
    return RESULT_OK(KORB_NIL);
}

/* The name CRuby gives a value in a conversion message: nil / true / false by value, a user instance by its class. */
static void korb_io_class_name(CTX *c, korb_value v, char *const buf, size_t sz) {
    snprintf(buf, sz, "%s", korb_coerce_name(c, v));
}

/* Integer argument of an IO method: Integer / Float (truncated) as-is, anything
 * else through #to_int (CRuby's rb_to_int).  May dispatch → may GC, so callers
 * must re-read any korb_value they still need afterwards. */
static RESULT korb_io_arg_int(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out) {
    if (LIKELY(korb_to_index(v, out))) return RESULT_OK(KORB_TRUE);
    CHECK(korb_num2long(c, slots, v, out));            /* rb_num2long: #to_int, Rational, its RangeError / TypeError messages */
    return RESULT_OK(KORB_TRUE);
}

/* IO#truncate(len) → 0 (ftruncate the descriptor). */
static RESULT korb_m_io_truncate(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_WRITE(c, slots, self);
    korb_sword_t len;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &len));
    (void)korb_io_flush_rep(rep);
    if (rep->rpos < rep->rlen) {                         /* CRuby's io_unread: the read-ahead may be cut off */
        if (lseek(rep->fd, -(off_t)(rep->rlen - rep->rpos), SEEK_CUR) >= 0) rep->rpos = rep->rlen = 0;
    }
    if (ftruncate(korb_io_fd(c, KORB_REF_GET(self)), (off_t)len) != 0) return korb_raise_errno(c, slots, errno, rep->path ? "rb_file_truncate" : NULL, rep->path);
    return RESULT_OK(LONG2FIX(0));
}
/* ---- io/console on the IO's own descriptor (termios) ------------------------
 * lib/io/console.rb builds raw / cooked / noecho / echo= / winsize on these.
 * The modes are CRuby io/console's (set_rawmode / set_cookedmode / set_noecho). */
static RESULT korb_io_tty_fd(CTX *c, korb_value *slots, korb_ref self, int *out) {
    KORB_IO_NEED_OPEN(c, slots, self);
    *out = korb_io_fd(c, KORB_REF_GET(self));
    return RESULT_OK(KORB_NIL);
}
/* IO#__tty_get → the terminal state as an opaque String (for __tty_set) */
static RESULT korb_m_io_tty_get(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    struct termios t;
    if (tcgetattr(fd, &t) != 0) return korb_raise_errno(c, slots, errno, "tcgetattr", "");
    return korb_str_new(c, slots, (const char *)&t, (uint32_t)sizeof t);
}
/* IO#__tty_set(state) — restore a state __tty_get returned */
static RESULT korb_m_io_tty_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    const korb_value sv = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(sv) || VAL2STR(sv)->len != sizeof(struct termios))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid terminal state");
    struct termios t;
    memcpy(&t, korb_str_ptr(VAL2STR(sv)), sizeof t);
    if (tcsetattr(fd, TCSANOW, &t) != 0) return korb_raise_errno(c, slots, errno, "tcsetattr", "");
    return RESULT_OK(KORB_REF_GET(self));
}
/* IO#__tty_mode(mode, intr) — 0 raw, 1 cooked, 2 noecho, 3 echo */
static RESULT korb_m_io_tty_mode(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    const long mode = FIXNUM_P(KORB_SLICE_GET(a, 0)) ? FIX2LONG(KORB_SLICE_GET(a, 0)) : -1;
    const bool intr = KORB_SLICE_LEN(a) > 1 && KORB_TRUTHY(KORB_SLICE_GET(a, 1));
    struct termios t;
    if (tcgetattr(fd, &t) != 0) return korb_raise_errno(c, slots, errno, "tcgetattr", "");
    switch (mode) {
      case 0:
        t.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF | IXANY | IMAXBEL);
        t.c_oflag &= (tcflag_t)~OPOST;
        t.c_lflag &= (tcflag_t)~(ECHO | ECHOE | ECHOK | ECHONL | ICANON | ISIG | IEXTEN);
        t.c_cflag &= (tcflag_t)~(CSIZE | PARENB);
        t.c_cflag |= CS8;
        t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0;
        if (intr) { t.c_iflag |= BRKINT; t.c_lflag |= ISIG; t.c_oflag |= OPOST; }
        break;
      case 1:
        t.c_iflag |= (BRKINT | ISTRIP | ICRNL | IXON);
        t.c_oflag |= OPOST;
        t.c_lflag |= (ECHO | ECHOE | ECHOK | ECHONL | ICANON | ISIG | IEXTEN);
        break;
      case 2: t.c_lflag &= (tcflag_t)~(ECHO | ECHOE | ECHOK | ECHONL); break;
      case 3: t.c_lflag |= (ECHO | ECHOE | ECHOK | ECHONL); break;
      default: return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown terminal mode");
    }
    if (tcsetattr(fd, TCSANOW, &t) != 0) return korb_raise_errno(c, slots, errno, "tcsetattr", "");
    return RESULT_OK(KORB_REF_GET(self));
}
/* IO#__tty_ttyname → the terminal's device name, or nil when not a tty */
static RESULT korb_m_io_tty_ttyname(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    if (!isatty(fd)) return RESULT_OK(KORB_NIL);
    char buf[256];
    if (ttyname_r(fd, buf, sizeof buf) != 0) return korb_raise_errno(c, slots, errno, "ttyname", "");
    return korb_str_new(c, slots, buf, (uint32_t)strlen(buf));
}
/* IO#__fionread → bytes the kernel has ready to read (io/console's input_pending?) */
static RESULT korb_m_io_fionread(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    int n = 0;
    if (ioctl(fd, FIONREAD, &n) != 0) return korb_raise_errno(c, slots, errno, "ioctl(FIONREAD)", "");
    return RESULT_OK(LONG2FIX(n));
}
/* __termios_op(state, op, arg) — IO::ConsoleMode on the bytes __tty_get returned:
 * 0 echo? / 1 echo=arg / 2 VMIN / 3 VMIN=arg / 4 VTIME / 5 VTIME=arg / 6 raw (arg: intr).
 * The setters answer a new state String. */
static RESULT korb_bi_termios_op(CTX *c, korb_value *slots, korb_slice args) {
    const korb_value sv = KORB_SLICE_GET(args, 0);
    if (!KORB_STRING_P(sv) || VAL2STR(sv)->len != sizeof(struct termios) || !FIXNUM_P(KORB_SLICE_GET(args, 1)))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid terminal state");
    struct termios t;
    memcpy(&t, korb_str_ptr(VAL2STR(sv)), sizeof t);
    const korb_value arg = KORB_SLICE_GET(args, 2);
    switch (FIX2LONG(KORB_SLICE_GET(args, 1))) {
      case 0: return RESULT_OK((t.c_lflag & ECHO) ? KORB_TRUE : KORB_FALSE);
      case 1:
        if (KORB_TRUTHY(arg)) t.c_lflag |= (ECHO | ECHOE | ECHOK | ECHONL);
        else t.c_lflag &= (tcflag_t)~(ECHO | ECHOE | ECHOK | ECHONL);
        break;
      case 2: return RESULT_OK(LONG2FIX(t.c_cc[VMIN]));
      case 3: t.c_cc[VMIN] = (cc_t)(FIXNUM_P(arg) ? FIX2LONG(arg) : 0); break;
      case 4: return RESULT_OK(LONG2FIX(t.c_cc[VTIME]));
      case 5: t.c_cc[VTIME] = (cc_t)(FIXNUM_P(arg) ? FIX2LONG(arg) : 0); break;
      case 6:
        t.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF | IXANY | IMAXBEL);
        t.c_oflag &= (tcflag_t)~OPOST;
        t.c_lflag &= (tcflag_t)~(ECHO | ECHOE | ECHOK | ECHONL | ICANON | ISIG | IEXTEN);
        t.c_cflag &= (tcflag_t)~(CSIZE | PARENB);
        t.c_cflag |= CS8;
        t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0;
        if (KORB_TRUTHY(arg)) { t.c_iflag |= BRKINT; t.c_lflag |= ISIG; t.c_oflag |= OPOST; }
        break;
      default: return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown terminal operation");
    }
    return korb_str_new(c, slots, (const char *)&t, (uint32_t)sizeof t);
}
/* IO#__tty_echo_p → the ECHO bit */
static RESULT korb_m_io_tty_echo_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    struct termios t;
    if (tcgetattr(fd, &t) != 0) return korb_raise_errno(c, slots, errno, "tcgetattr", "");
    return RESULT_OK((t.c_lflag & ECHO) ? KORB_TRUE : KORB_FALSE);
}
/* IO#__tty_winsize([rows, cols]) → [rows, cols]; with an argument, sets it first */
static RESULT korb_m_io_tty_winsize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    int fd;
    CHECK(korb_io_tty_fd(c, slots, self, &fd));
    struct winsize w;
    if (KORB_SLICE_LEN(a) >= 2) {
        memset(&w, 0, sizeof w);
        w.ws_row = (unsigned short)(FIXNUM_P(KORB_SLICE_GET(a, 0)) ? FIX2LONG(KORB_SLICE_GET(a, 0)) : 0);
        w.ws_col = (unsigned short)(FIXNUM_P(KORB_SLICE_GET(a, 1)) ? FIX2LONG(KORB_SLICE_GET(a, 1)) : 0);
        if (ioctl(fd, TIOCSWINSZ, &w) != 0) return korb_raise_errno(c, slots, errno, "ioctl(TIOCSWINSZ)", "");
    }
    if (ioctl(fd, TIOCGWINSZ, &w) != 0) return korb_raise_errno(c, slots, errno, "ioctl(TIOCGWINSZ)", "");
    slots[0] = UNWRAP(korb_ary_new(c, slots, 2));
    CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), LONG2FIX(w.ws_row)));
    CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), LONG2FIX(w.ws_col)));
    return RESULT_OK(slots[0]);
}

/* IO#fileno → the integer file descriptor. */
static RESULT korb_m_io_fileno(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    return RESULT_OK(LONG2FIX(korb_io_fd(c, KORB_REF_GET(self))));
}
static RESULT korb_m_io_tty_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_IO_NEED_OPEN(c, slots, self);
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    return RESULT_OK(isatty(rep->fd) ? KORB_TRUE : KORB_FALSE);
}
/* IO#stat → File::Stat of the open descriptor (fstat). */
static RESULT korb_m_io_stat(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    struct stat st;
    if (fstat(korb_io_fd(c, KORB_REF_GET(self)), &st) != 0) return korb_raise_errno(c, slots, errno, "fstat", "");
    return korb_stat_make(c, slots, &st);
}
static RESULT korb_bi_format(CTX *c, korb_value *slots, korb_slice args);   /* fwd (korb_runtime.c) */
/* IO#printf(format, *args) → nil: write the sprintf-formatted string to self
 * (was falling back to Kernel#printf, which writes to $stdout, not the file). */
static RESULT korb_m_io_printf(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too few arguments");
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_WRITE(c, slots, self);
    slots[0] = KORB_REF_GET(self);                      /* root self across the format dispatch (may GC) */
    RESULT fr = korb_bi_format(c, slots + 1, a);
    if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
    KorbIORep *const rep2 = korb_io_rep(c, slots[0]);    /* re-fetch after possible GC */
    if (!korb_io_open_p(rep2)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    slots[1] = fr.value;                                 /* korb_io_wconv may GC */
    if (KORB_STRING_P(slots[1]) && UNLIKELY(korb_io_wconv(c, slots + 2, KORB_REF_AT(&slots[0]), rep2)))
        CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "write", 5), 0, 1));
    else if (KORB_STRING_P(slots[1])) { const KorbString *const s = VAL2STR(slots[1]); KORB_IO_WR(c, slots + 2, rep2, korb_str_ptr(s), s->len); }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_io_capture_default_internal(CTX *c, korb_value *slots, korb_ref io);   /* fwd (defined below) */
/* IO.pipe → [r, w]  (block form: yield r, w; ensure both closed).
 * 書き込み側は sync (buffer に溜めない) にして「write → 相手が即 read できる」
 * という pipe の期待通りに振る舞わせる。 */
static RESULT korb_m_io_s_pipe(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               NODE *block, korb_value *def_env, korb_value *cself) {
    {   const uint32_t an = KORB_SLICE_LEN(a);
        const uint32_t np = (an > 0 && KORB_HASH_P(KORB_SLICE_GET(a, an - 1))) ? an - 1 : an;
        if (UNLIKELY(np > 2))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..2)", np); }
    int fds[2];
    if (pipe(fds) != 0) return korb_raise_errno(c, slots, errno, "pipe", "");
    (void)fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    slots[0] = KORB_REF_GET(self);                       /* IO class (root) */
    const korb_value base = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));
    const uint32_t init = c->vm->mid_initialize;
    if (UNLIKELY(korb_class_find_method(slots[0], init, NULL) != korb_class_find_method(base, init, NULL))) {
        /* a subclass's own #initialize runs for each end (allocate + initialize, never .new: CRuby) */
        slots[1] = slots[2] = KORB_NIL;
        for (int e = 0; e < 2; e++) {
            slots[3] = slots[0];
            RESULT r = korb_send(c, slots + 4, korb_intern_lit(c->vm, "allocate", 8), 0, 0);
            if (r.state == KORB_NORMAL) {
                slots[1 + e] = slots[3] = r.value;
                slots[4] = LONG2FIX(fds[e]);
                slots[5] = LONG2FIX(e == 0 ? O_RDONLY : O_WRONLY);
                r = korb_send(c, slots + 6, init, 0, 2);
            }
            if (UNLIKELY(r.state != KORB_NORMAL)) {
                for (int i = 0; i < 2; i++) {
                    KorbIORep *const end = korb_io_rep(c, slots[1 + i]);
                    if (end && end->fd == fds[i]) (void)korb_io_close_rep_fd(c->vm, end, false);
                    else if (!end || i >= e) (void)close(fds[i]);
                }
                return r;
            }
        }
    } else {
        slots[1] = UNWRAP(korb_io_make(c, slots + 2, slots[0], fds[0], 1));   /* r (read) */
        slots[2] = UNWRAP(korb_io_make(c, slots + 3, slots[0], fds[1], 2));   /* w (write) */
    }
    { KorbIORep *const rd = korb_io_rep(c, slots[1]);
      KorbIORep *const wr = korb_io_rep(c, slots[2]);
      if (wr) wr->sync = 1;                              /* write → the peer can read it now */
      korb_io_set_nonblock(rd); korb_io_set_nonblock(wr); }
    /* the encoding arguments (and any options Hash) apply to the read end */
    CHECK(korb_io_capture_default_internal(c, slots + 3, KORB_REF_AT(&slots[1])));
    CHECK(korb_io_capture_default_internal(c, slots + 3, KORB_REF_AT(&slots[2])));   /* the write end gets the same pair (a BINARY String then needs converting, CRuby) */
    {
        const uint32_t an = KORB_SLICE_LEN(a);
        uint32_t pos = an;                                /* positional encoding args */
        bool has_opts = false;
        if (pos > 0 && KORB_HASH_P(KORB_SLICE_GET(a, pos - 1))) { pos--; has_opts = true; }
        if (pos > 2) pos = 2;
        if (pos > 0) {
            slots[3] = slots[1];                          /* recv */
            for (uint32_t i = 0; i < pos; i++) slots[4 + i] = KORB_SLICE_GET(a, i);
            const RESULT sr = korb_send(c, slots + 4 + pos, korb_intern_lit(c->vm, "set_encoding", 12), 0, pos);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        }
        if (has_opts) {
            slots[3] = slots[1];
            slots[4] = KORB_SLICE_GET(a, an - 1);
            slots[5] = ID2SYM(korb_intern_lit(c->vm, "pipe", 4));   /* IO.pipe does not validate the encoding against binmode (CRuby) */
            const RESULT or_ = korb_send(c, slots + 6, korb_intern_lit(c->vm, "__apply_open_opts", 17), 0, 2);
            if (UNLIKELY(or_.state != KORB_NORMAL)) return or_;
            /* autoclose: is not a pipe option; both ends still close their descriptor (CRuby) */
            CHECK(korb_ivar_set(c, slots + 3, KORB_REF_AT(&slots[1]), ID2SYM(korb_intern_lit(c->vm, "@autoclose", 10)), KORB_TRUE));
            { KorbIORep *const rd = korb_io_rep(c, slots[1]); if (rd) rd->keep_fd = 0; }
            slots[3] = slots[1];                          /* binmode: true applies to the write end too (CRuby) */
            const RESULT br = korb_send(c, slots + 4, korb_intern_lit(c->vm, "binmode?", 8), 0, 0);
            if (UNLIKELY(br.state != KORB_NORMAL)) return br;
            if (br.value == KORB_TRUE) {
                slots[3] = slots[2];
                /* with an encoding the write end is binmode but not ASCII-8BIT (CRuby) */
                CHECK(pos > 0 ? korb_send(c, slots + 4, korb_intern_lit(c->vm, "__binmode_flag", 14), 0, 0)
                              : korb_send(c, slots + 4, korb_intern_lit(c->vm, "binmode", 7), 0, 0));
                if (pos > 0) CHECK(korb_ivar_set(c, slots + 3, KORB_REF_AT(&slots[2]), ID2SYM(korb_intern_lit(c->vm, "@__enc_done", 11)), KORB_TRUE));
            }
        }
    }
    if (KORB_DEFEXT_INCOMPAT(c) && KORB_SLICE_LEN(a) == 0) {   /* no encoding given: the read end is text in default_external */
        slots[3] = slots[1];
        const RESULT dr = korb_send(c, slots + 4, korb_intern_lit(c->vm, "__check_defext_binmode", 22), 0, 0);
        if (UNLIKELY(dr.state != KORB_NORMAL)) {
            (void)korb_io_close_rep_fd(c->vm, korb_io_rep(c, slots[2]), 0);
            return dr;
        }
    }
    slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 2));
    { korb_ref pr = KORB_REF_AT(&slots[3]);
      CHECK(korb_ary_push_val(c, slots + 4, pr, slots[1]));
      CHECK(korb_ary_push_val(c, slots + 4, pr, slots[2])); }
    if (block == NULL) return RESULT_OK(slots[3]);
    /* block form: yield(r, w) して ensure 相当で両方 close */
    RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[1], 2, cself);
    const korb_value acid = ID2SYM(korb_intern_lit(c->vm, "@autoclose", 10));   /* autoclose = false keeps the descriptor */
    const int e1 = korb_io_close_rep_fd(c->vm, korb_io_rep(c, slots[1]), korb_ivar_get(c, slots[1], acid) == KORB_FALSE);
    const int e2 = korb_io_close_rep_fd(c->vm, korb_io_rep(c, slots[2]), korb_ivar_get(c, slots[2], acid) == KORB_FALSE);
    if (UNLIKELY((e1 || e2) && r.state == KORB_NORMAL)) return korb_raise_errno(c, slots, e1 ? e1 : e2, NULL, NULL);   /* no path: the bare strerror */
    return r;
}

/* IO#write(*args) → total bytes written. */
/* IO#initialize(fd[, mode][, **opts]) (private) — re-associate this IO object
 * with `fd`.  CRuby lets a subclass (or a re-init) point an existing IO at a
 * different descriptor; the object identity is kept. */
static RESULT korb_m_io_s_new_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                 struct Node *block, korb_value *def_env, korb_value *cself);   /* fwd (below) */
/* k = 0: the 3rd positional (perm), 1: the options Hash's perm:, 2: its flags: (else nil) */
static korb_value korb_file_open_optval(const korb_slice a, const uint32_t npos, const int32_t fopts_idx, const int k, CTX *const c) {
    if (k == 0) return npos >= 3 ? KORB_SLICE_GET(a, 2) : KORB_NIL;
    if (fopts_idx < 0 || !KORB_HASH_P(KORB_SLICE_GET(a, (uint32_t)fopts_idx))) return KORB_NIL;
    const KorbHash *const oh = VAL2HASH(KORB_SLICE_GET(a, (uint32_t)fopts_idx));
    const int32_t i = korb_hash_find(oh, ID2SYM(k == 1 ? korb_intern_lit(c->vm, "perm", 4) : korb_intern_lit(c->vm, "flags", 5)));
    return i >= 0 ? korb_hash_pairs(oh)[2 * i + 1] : KORB_NIL;
}
static RESULT korb_m_file_open(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               struct Node *block, korb_value *def_env, korb_value *captured_self);   /* fwd (below) */

/* IO#initialize — `super` from an IO subclass's own #initialize.  An IO's whole
 * state is ivars, so wrap the descriptor the same way IO.new does and adopt it;
 * doing it by hand here dropped mode: / binmode: / path:. */
/* File#initialize on an open stream: CRuby's "reinitializing File" (IO#initialize may re-associate) */
static RESULT korb_io_reinit_check(CTX *c, korb_value *slots, korb_ref self) {
    if (FIXNUM_P(korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_io_fp_mid(c)))))
        return korb_raise(c, slots, KORB_E_RUNTIME, 0, "reinitializing %s", korb_coerce_name(c, KORB_REF_GET(self)));
    return RESULT_OK(KORB_NIL);
}
/* #initialize built a fresh IO and took over its ivars: the descriptor now belongs to `obj`, or the GC
 * would close it with the dropped temporary */
static void korb_io_own_adopted(CTX *c, const korb_value obj) {
    const korb_value idxv = korb_ivar_get(c, obj, ID2SYM(korb_io_fp_mid(c)));
    if (FIXNUM_P(idxv) && FIX2LONG(idxv) >= 0) korb_io_own(c->vm, (uint32_t)FIX2LONG(idxv), obj);
}
static RESULT korb_m_io_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));   /* IO, not the subclass: that re-enters here */
    const RESULT nr = korb_m_io_s_new_fd(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL);
    if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
    slots[1] = nr.value;
    CHECK(korb_adopt_ivars(c, slots + 2, self, KORB_REF_AT(&slots[1])));
    korb_io_own_adopted(c, KORB_REF_GET(self));
    return RESULT_OK(KORB_REF_GET(self));
}

/* File#initialize — `super` from a File subclass's own #initialize.  File.open
 * (no block) does the path/mode work; the fresh IO's ivars are the whole state. */
static RESULT korb_m_file_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_io_reinit_check(c, slots, self));
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..3)");
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "File", 4));   /* File, not the subclass: that re-enters here */
    const RESULT fr = korb_m_file_open(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL);
    if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
    slots[1] = fr.value;
    CHECK(korb_adopt_ivars(c, slots + 2, self, KORB_REF_AT(&slots[1])));
    korb_io_own_adopted(c, KORB_REF_GET(self));
    return RESULT_OK(KORB_REF_GET(self));
}

/* An ASCII-8BIT String on its way into a transcoding stream: CRuby routes every
 * conversion through UTF-8, where a byte above 0x7F is undefined. */
static RESULT korb_io_check_ascii_only(CTX *c, korb_value *slots, korb_value v, const char *const wenc) {
    const KorbString *const s = VAL2STR(v);
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    for (uint32_t k = 0; k < s->len; k++) {
        if (p[k] < 0x80) continue;
        char em[160];
        if (strcasecmp(wenc, "UTF-8") == 0 || strncasecmp(wenc, "UTF-16", 6) == 0 || strncasecmp(wenc, "UTF-32", 6) == 0) snprintf(em, sizeof em, "\"\\x%02X\" from ASCII-8BIT to UTF-8", p[k]);
        else snprintf(em, sizeof em, "\"\\x%02X\" to UTF-8 in conversion from ASCII-8BIT to UTF-8 to %s", p[k], wenc);   /* the pivot leg fails */
        return korb_raise_nested(c, slots, "Encoding", "UndefinedConversionError", em);
    }
    return RESULT_OK(KORB_NIL);
}
/* The `newline:` write decorator: 0 = none, 1 = :crlf, 2 = :cr, 3 = :lf.  Only
 * the open options set it, so the plain ivar is authoritative without resolving. */
static int korb_io_write_newline(CTX *c, korb_value io, KorbIORep *const rep) {
    if (LIKELY(rep != NULL && rep->wnl >= 0)) return rep->wnl;
    const korb_value v = korb_ivar_get(c, io, ID2SYM(korb_intern_lit(c->vm, "@__nl", 5)));
    const char *const n = SYMBOL_P(v) ? korb_sym_name(c->vm, SYM2ID(v)) : "";
    const int k = strcmp(n, "crlf") == 0 ? 1 : strcmp(n, "cr") == 0 ? 2 : strcmp(n, "lf") == 0 ? 3 : 0;
    if (rep != NULL) rep->wnl = (int8_t)k;
    return k;
}
/* IO#__io_wnl_reset — the prelude changed @__nl */
static RESULT korb_m_io_wnl_reset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep != NULL) rep->wnl = -1;
    return RESULT_OK(KORB_NIL);
}
/* "\n" → "\r\n" (crlf) or "\r" (cr); "\r\n" / "\r" → "\n" (lf).  Returns the
 * argument untouched when there is nothing to convert, so that case allocates nothing. */
static RESULT korb_io_apply_newline(CTX *c, korb_value *slots, korb_value v, int nl) {
    const KorbString *s = VAL2STR(v);
    const char *const d = korb_str_ptr(s);
    const char hit = nl == 3 ? '\r' : '\n';
    uint32_t nlf = 0;
    for (uint32_t k = 0; k < s->len; k++) if (d[k] == hit) nlf++;
    if (nlf == 0) return RESULT_OK(v);
    slots[0] = v;                                        /* the alloc below moves the source */
    KorbString *const r = korb_str_alloc(c, slots + 1, s->len + (nl == 1 ? nlf : 0));
    s = VAL2STR(slots[0]);
    const char *const src = korb_str_ptr(s);
    char *const out = korb_str_ptr_w(r);
    uint32_t o = 0;
    for (uint32_t k = 0; k < s->len; k++) {
        if (src[k] != hit) { out[o++] = src[k]; continue; }
        if (nl == 3) { out[o++] = '\n'; if (k + 1 < s->len && src[k + 1] == '\n') k++; continue; }
        if (nl == 1) out[o++] = '\r';
        out[o++] = (nl == 1) ? '\n' : '\r';
    }
    korb_str_set_len(r, o);
    korb_str_ptr_w(r)[o] = '\0';
    KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(slots[0]));
    return RESULT_OK((korb_value)r);
}
/* Does a write to this stream convert (newline decorator or external encoding)?
 * print / puts / << / printf then go through #write's converting path. */
static bool korb_io_wconv(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep) {
    return (rep != NULL && rep->xml) || korb_io_write_newline(c, KORB_REF_GET(io), rep) != 0 || korb_io_write_enc(c, slots, io, rep) >= 0;
}
static RESULT korb_thread_check_ints(CTX *c, korb_value *slots);   /* fwd (thread.c) */
/* write / print / puts are interrupt points (an :on_blocking Thread#raise lands before the text; Kernel#p is not) */
#define KORB_IO_WRITE_CHECK_INTS(c_, slots_) do { \
    if (UNLIKELY((c_)->vm->cur_thread != NULL && (c_)->vm->cur_thread->pending_ints != KORB_NIL)) \
        CHECK(korb_thread_check_ints((c_), (slots_))); } while (0)
static RESULT korb_m_io_write(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_WRITE_CHECK_INTS(c, slots);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    {   /* writing nothing never checks writability (CRuby) */
        bool empty = true;
        for (uint32_t i = 0; i < KORB_SLICE_LEN(a) && empty; i++) {
            const korb_value v = KORB_SLICE_GET(a, i);
            if (!KORB_STRING_P(v) || VAL2STR(v)->len != 0) empty = false;
        }
        if (empty) return RESULT_OK(LONG2FIX(0));
    }
    KORB_IO_NEED_WRITE(c, slots, self);
    /* A stream with an explicit external encoding transcodes what it is given. */
    const int wenc_idx = korb_io_write_enc(c, slots, self, rep);
    const bool xcode = wenc_idx >= 0;
    const char *const wenc = xcode ? korb_enc_name_of(c->vm, (uint32_t)wenc_idx) : NULL;
    const int nl = korb_io_write_newline(c, KORB_REF_GET(self), rep);
    /* a stateful target keeps one converter across writes (CRuby's writeconv_asciicompat), so every string goes there */
    const bool stateful = wenc && (!korb_enc_ascii_compat_idx(c->vm, (uint32_t)wenc_idx) ||
                           strncasecmp(wenc, "ISO-2022-JP", 11) == 0 || strncasecmp(wenc, "CP5022", 6) == 0
                           || strcasecmp(wenc, "UTF-16") == 0 || strcasecmp(wenc, "UTF-32") == 0);   /* BOM state: via __wencode */
    size_t nb = 0;
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        korb_value v = KORB_SLICE_GET(a, i);
        if (UNLIKELY(xcode) && !KORB_STRING_P(v)) {      /* a converting stream decorates and converts what #to_s gives (CRuby) */
            slots[2] = v;
            v = UNWRAP(korb_io_obj_as_string(c, slots + 2));
        }
        if (nl != 0 && KORB_STRING_P(v)) {             /* CRuby decorates first, then transcodes */
            slots[1] = v;
            v = UNWRAP(korb_io_apply_newline(c, slots + 2, slots[1], nl));
        }
        if (UNLIKELY(rep->xml) && KORB_STRING_P(v)) {   /* xml: escapes (and quotes) the whole stream, transcoding included */
            slots[2] = KORB_REF_GET(self); slots[3] = v;
            v = UNWRAP(korb_send(c, slots + 4, korb_intern_lit(c->vm, "__wxml", 6), 0, 1));
        }
        else if (xcode && KORB_STRING_P(v)) {
            const uint32_t se = KORB_STR_ENC(v);
            /* CRuby pivots every conversion through UTF-8, and an ASCII-8BIT
             * byte above 0x7F has no meaning there — hence the raise. */
            if (se == KORB_ENC_BINARY) CHECK(korb_io_check_ascii_only(c, slots + 1, v, wenc));
            if (stateful || strcasecmp(korb_enc_name_of(c->vm, se), wenc) != 0) {
                slots[1] = v; bool ok = false;
                const bool ecopts = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__ecopts", 9))) != KORB_NIL;
                if (!ecopts && !stateful) {
                    const RESULT tr = korb_tc_convert(c, slots + 2, slots[1], korb_enc_name_of(c->vm, se), wenc, &ok);
                    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
                    v = ok ? tr.value : slots[1];
                }
                if (!ok) {   /* invalid:/undef:/replace: or a failed conversion: String#encode's options and errors */
                    slots[2] = KORB_REF_GET(self); slots[3] = slots[1];
                    slots[4] = UNWRAP(korb_str_new(c, slots + 4, wenc, (uint32_t)strlen(wenc)));
                    v = UNWRAP(korb_send(c, slots + 5, korb_intern_lit(c->vm, "__wencode", 9), 0, 2));
                }
            }
        }
        slots[1] = v;
        const RESULT r = korb_io_emit(c, slots + 2, slots[1], rep, &nb);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(LONG2FIX((korb_sword_t)nb));
}
/* IO#print(*args) → nil. */
/* Is the receiver's #write something other than the builtin?  CRuby routes
 * IO#puts through #write, which is what lets `def io.write` (or a subclass)
 * capture the output; the builtin case writes straight to the descriptor. */
static bool korb_io_write_redefined(CTX *c, korb_value io) {
    korb_value def = KORB_NIL;
    const struct korb_method *const m =
        korb_class_find_method(korb_dispatch_class(c, io), korb_intern_lit(c->vm, "write", 5), &def);
    return m != NULL && !(m->kind == KORB_METHOD_CFUNC && m->rfn == korb_m_io_write);
}
/* The String value of a global ($, / $\), or NULL when unset. */
static korb_value korb_io_sep_global(CTX *c, const char *name, uint32_t len) {
    const korb_value v = korb_const_get(c->vm, korb_intern(c->vm, name, len));
    return KORB_STRING_P(v) ? v : KORB_NIL;
}
/* a converting stream (and #write not redefined): each String goes to #write on its own, in its own
 * encoding — CRuby's rb_io_writev converts the pieces one by one (a UTF-16BE string, then the ASCII "\n") */
static RESULT korb_io_write_piece(CTX *c, korb_value *slots, korb_ref self, korb_value v) {
    slots[0] = KORB_REF_GET(self); slots[1] = v;
    CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "write", 5), 0, 1));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_io_print_pieces(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool puts) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (puts && n == 0) return korb_io_write_piece(c, slots, self, UNWRAP(korb_str_new(c, slots, "\n", 1)));
    for (uint32_t i = 0; i < n; i++) {
        if (!puts && i > 0) {
            slots[0] = korb_io_sep_global(c, "$,", 2);
            if (slots[0] != KORB_NIL) CHECK(korb_io_write_piece(c, slots + 1, self, slots[0]));
        }
        const korb_value v = KORB_SLICE_GET(a, i);
        if (KORB_STRING_P(v)) {
            CHECK(korb_io_write_piece(c, slots, self, v));
            if (puts) {
                const korb_value v2 = KORB_SLICE_GET(a, i);      /* re-read: the write may have moved it */
                const KorbString *const vs = VAL2STR(v2);
                bool be = true;
                const uint32_t u = korb_enc_fixed_unit(c->vm, KORB_STR_ENC(v2), &be);
                const bool nl = u ? (vs->len >= u && vs->len % u == 0 &&
                                     korb_fixed_ascget((const unsigned char *)korb_str_ptr(vs), vs->len - u, u, be) == '\n')
                                  : (vs->len > 0 && korb_str_ptr(vs)[vs->len - 1] == '\n');
                if (!nl) CHECK(korb_io_write_piece(c, slots, self, UNWRAP(korb_str_new(c, slots, "\n", 1))));
            }
            continue;
        }
        KorbIORep mem = KORB_IO_MEM_SINK;
        size_t nb = 0;
        const RESULT r = puts ? korb_puts_one_to(c, slots, v, &mem) : korb_io_emit(c, slots, v, &mem, &nb);
        if (UNLIKELY(r.state != KORB_NORMAL)) { free(mem.wbuf); return r; }
        if (mem.wlen == 0) { free(mem.wbuf); continue; }
        const RESULT sr = korb_str_new(c, slots, mem.wbuf, (uint32_t)mem.wlen);
        free(mem.wbuf);
        CHECK(korb_io_write_piece(c, slots, self, UNWRAP(sr)));
    }
    if (!puts) {
        slots[0] = korb_io_sep_global(c, "$\\", 2);
        if (slots[0] != KORB_NIL) CHECK(korb_io_write_piece(c, slots + 1, self, slots[0]));
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_io_print(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_WRITE_CHECK_INTS(c, slots);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_write_redefined(c, KORB_REF_GET(self)) && korb_io_open_p(rep) && KORB_SLICE_LEN(a) > 0 &&
        korb_io_wconv(c, slots, self, rep))
        return korb_io_print_pieces(c, slots, self, a, false);
    const bool via_write = korb_io_write_redefined(c, KORB_REF_GET(self)) ||
                           (korb_io_open_p(rep) && korb_io_wconv(c, slots, self, rep));
    if (!via_write) {
        if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
        KORB_IO_NEED_WRITE(c, slots, self);
    }
    KorbIORep mem = KORB_IO_MEM_SINK;
    KorbIORep *const out = via_write ? &mem : rep;
    size_t nb = 0;
    RESULT r = RESULT_OK(KORB_NIL);
    if (KORB_SLICE_LEN(a) == 0) {                     /* no args → the last line read ($_) */
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "$_", 2));
        if (slots[0] != KORB_NIL) r = korb_io_emit(c, slots + 1, slots[0], out, &nb);
    }
    for (uint32_t i = 0; r.state == KORB_NORMAL && i < KORB_SLICE_LEN(a); i++) {
        if (i > 0) {                                   /* $, separates the fields */
            slots[0] = korb_io_sep_global(c, "$,", 2);
            if (slots[0] != KORB_NIL) { r = korb_io_emit(c, slots + 1, slots[0], out, &nb); if (r.state != KORB_NORMAL) break; }
        }
        r = korb_io_emit(c, slots, KORB_SLICE_GET(a, i), out, &nb);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
    }
    if (r.state == KORB_NORMAL) {                      /* $\ terminates the record */
        slots[0] = korb_io_sep_global(c, "$\\", 2);
        if (slots[0] != KORB_NIL) r = korb_io_emit(c, slots + 1, slots[0], out, &nb);
    }
    if (!via_write) return r.state == KORB_NORMAL ? RESULT_OK(KORB_NIL) : r;
    if (UNLIKELY(r.state != KORB_NORMAL)) { free(mem.wbuf); return r; }
    if (mem.wlen == 0) { free(mem.wbuf); return RESULT_OK(KORB_NIL); }
    slots[0] = KORB_REF_GET(self);                    /* recv */
    RESULT sr = korb_str_new(c, slots + 1, mem.wbuf, (uint32_t)mem.wlen);
    free(mem.wbuf);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    slots[1] = sr.value;
    CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "write", 5), 0, 1));
    return RESULT_OK(KORB_NIL);
}
/* IO#<<(obj) → self. */
static RESULT korb_m_io_lshift(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_WRITE(c, slots, self);
    if (UNLIKELY(korb_io_wconv(c, slots, self, rep))) {   /* newline / transcoding: #write's path */
        slots[0] = KORB_REF_GET(self); slots[1] = KORB_SLICE_GET(a, 0);
        CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "write", 5), 0, 1));
        return RESULT_OK(KORB_REF_GET(self));
    }
    size_t nb = 0;
    const RESULT r = korb_io_emit(c, slots, KORB_SLICE_GET(a, 0), rep, &nb);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(KORB_REF_GET(self));
}
/* StringIO's puts probes the same implicit array conversion as IO#puts. */
static RESULT korb_m_io_s_puts_array(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_value value = KORB_SLICE_GET(a, 0);
    if (KORB_STRING_P(value)) return RESULT_OK(KORB_NIL);
    const RESULT r = korb_coerce_to_ary_x(c, slots, &value, true);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(r.value == KORB_TRUE ? value : KORB_NIL);
}

/* IO#puts(*args) → nil. */
static RESULT korb_m_io_puts(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_WRITE_CHECK_INTS(c, slots);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    const uint32_t n = KORB_SLICE_LEN(a);
    /* an empty puts still goes through the stream's newline: decorator */
    const char *const eol = "\n";                      /* a converting stream decorates it in #write */
    const size_t eoln = 1;
    if (!korb_io_write_redefined(c, KORB_REF_GET(self)) && korb_io_open_p(rep) && korb_io_wconv(c, slots, self, rep))
        return korb_io_print_pieces(c, slots, self, a, true);
    if (korb_io_write_redefined(c, KORB_REF_GET(self)) ||   /* render into memory, hand the text to #write */
        (korb_io_open_p(rep) && korb_io_wconv(c, slots, self, rep))) {
        KorbIORep mem = KORB_IO_MEM_SINK;
        if (n == 0) (void)korb_io_wr(&mem, eol, eoln);
        else for (uint32_t i = 0; i < n; i++) {
            RESULT pr = korb_puts_one_to(c, slots, KORB_SLICE_GET(a, i), &mem);
            if (UNLIKELY(pr.state != KORB_NORMAL)) { free(mem.wbuf); return pr; }
        }
        if (mem.wlen == 0) { free(mem.wbuf); return RESULT_OK(KORB_NIL); }   /* e.g. puts([]) writes nothing at all */
        slots[0] = KORB_REF_GET(self);                      /* recv */
        RESULT sr = korb_str_new(c, slots + 1, mem.wbuf ? mem.wbuf : "", (uint32_t)mem.wlen);
        free(mem.wbuf);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        slots[1] = sr.value;
        CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "write", 5), 0, 1));
        return RESULT_OK(KORB_NIL);
    }
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_WRITE(c, slots, self);
    if (n == 0) { KORB_IO_WR(c, slots, rep, eol, eoln); return RESULT_OK(KORB_NIL); }
    for (uint32_t i = 0; i < n; i++)
        CHECK(korb_puts_one_to(c, slots, KORB_SLICE_GET(a, i), rep));
    return RESULT_OK(KORB_NIL);
}
/* IO#read([length[, outbuf]]) → `length` bytes (nil at EOF), or the whole rest.
 * With `outbuf` the data replaces that String's contents and the buffer itself is
 * returned; it is cleared (and nil returned) when the read hits EOF. */
/* A length past what a String can hold (KORB_STR_CAPA_MAX) is CRuby's allocation failure, not an abort here: NoMemoryError, or
 * ArgumentError "string size too big" when the buffer is UTF-16 / 32 and length * its code unit overflows */
static RESULT korb_io_len_huge(CTX *c, korb_value *slots, const korb_sword_t want, const korb_value buf) {
    if (LIKELY(want <= (korb_sword_t)KORB_STR_CAPA_MAX)) return RESULT_OK(KORB_NIL);
    bool be = true;
    const uint32_t unit = KORB_STRING_P(buf) ? korb_enc_fixed_unit(c->vm, KORB_STR_ENC(buf), &be) : 0;
    if (unit > 1 && want > LONG_MAX / (korb_sword_t)unit) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string size too big");
    return korb_raise_nested(c, slots, "Object", "NoMemoryError", want == LONG_MAX ? "too large allocation size" : "failed to allocate memory");   /* len + 1 overflows only at LONG_MAX */
}
static RESULT korb_m_io_read(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 2);
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_READ(c, slots, self);
    rep->line_rd = 0;
    const uint32_t na = KORB_SLICE_LEN(a);
    bool bounded = false;
    korb_sword_t want = 0;
    if (na >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
        const korb_value lv = KORB_SLICE_GET(a, 0);
        if (FIXNUM_P(lv)) want = FIX2LONG(lv);
        else CHECK(korb_io_arg_int(c, slots, lv, &want));   /* NUM2LONG: #to_int, its mismatch message */
        if (UNLIKELY(want < 0))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length %ld given", (long)want);
        CHECK(korb_io_len_huge(c, slots, want, na >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL));
        bounded = true;
    }
    /* the output buffer is checked (and its #to_str run) before any read, so a
     * frozen buffer raises even when nothing would be read */
    slots[0] = (na >= 2) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    if (slots[0] != KORB_NIL) {
        if (!KORB_STRING_P(slots[0])) {
            if (!KORB_OBJECT_P(slots[0]) || !korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "to_str", 6)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, slots[0]));
            slots[1] = slots[0];
            const RESULT sr = korb_send(c, slots + 2, korb_intern_lit(c->vm, "to_str", 6), 0, 0);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");   /* nil too */
            slots[0] = sr.value;
        }
        KORB_CHECK_FROZEN(c, slots + 1, slots[0]);
    }
    const korb_ref bufref = KORB_REF_AT(&slots[0]);
    if (!bounded)                                        /* sets up the read converter before reading */
        (void)korb_io_read_enc(c, slots + 1, self, korb_io_rep(c, KORB_REF_GET(self)));
    rep = korb_io_rep(c, KORB_REF_GET(self));          /* the coercions above dispatch */
    if (bounded && UNLIKELY(rep->rconv != NULL) && !korb_io_rconv_bytes(rep))
        return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "byte oriented read for character buffered IO");
    uint32_t got = 0;
    const bool locked = korb_io_buf_lock(KORB_REF_GET(bufref));   /* the read may park */
    if (!bounded && rep->rconv) rep->rconv->chunk = 1;
    RESULT r = bounded ? korb_io_read_bytes(c, slots + 1, rep, (uint32_t)want, &got)
                       : korb_io_read_all_bytes(c, slots + 1, rep);
    if (rep->rconv) rep->rconv->chunk = 0;
    korb_io_buf_unlock(KORB_REF_GET(bufref), locked);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    slots[1] = r.value;
    const bool eof = bounded && got == 0 && want > 0;
    /* a read with a size is always ASCII-8BIT (it counts bytes, not characters);
     * an unbounded read carries the stream's own encoding */
    if (bounded)                                         /* "rb" with no encoding resolves to ASCII-8BIT below */
        KORB_STR_ENC_SET(slots[1], KORB_ENC_BINARY);
    else {
        const uint32_t re = korb_io_read_enc(c, slots + 2, self, korb_io_rep(c, KORB_REF_GET(self)));
        CHECK(korb_io_apply_read_enc(c, slots + 2, self, &slots[1], re));   /* tag + transcode ext→int */
    }
    if (KORB_REF_GET(bufref) == KORB_NIL)
        return eof ? RESULT_OK(KORB_NIL) : RESULT_OK(slots[1]);
    korb_str_set_len(VAL2STR(KORB_REF_GET(bufref)), 0);            /* replace the buffer's contents */
    if (!eof) CHECK(korb_str_append_str(c, slots + 2, bufref, KORB_REF_AT(&slots[1])));
    /* a bounded read leaves the buffer's own encoding alone, and so does hitting
     * EOF; an unbounded read takes the encoding of what it read (ruby-lang #20416) */
    if (!bounded && !eof) KORB_STR_ENC_SET(KORB_REF_GET(bufref), KORB_STR_ENC(slots[1]));
    return eof ? RESULT_OK(KORB_NIL) : RESULT_OK(KORB_REF_GET(bufref));
}
/* Read one record: bytes up to and including the separator held in `sepref`
 * (nil = slurp to EOF), at most `la->limit` bytes when that is >= 0.  Paragraph
 * mode matches "\n\n" and then swallows the run of newlines that follows, so the
 * next read starts at the next paragraph.  nil at EOF.
 *
 * Both the separator and the accumulating result are read back through their
 * slots on every pass: filling the buffer and growing the String are GC points,
 * and a cached `char *` into either would go stale under a moving collector. */
/* Make at least `need` (<= 8) bytes readable on a raw stream, carrying a partial
 * code unit at the end of the buffer into the next fill. */
static uint32_t korb_io_fill_atleast(CTX *c, korb_value *slots, KorbIORep *const rep, const uint32_t need, RESULT *perr) {
    for (;;) {
        const uint32_t have = rep->rlen - rep->rpos;
        if (have >= need) return have;
        char carry[8];
        memcpy(carry, rep->rbuf + rep->rpos, have);
        rep->rpos = rep->rlen;
        const uint32_t got = korb_io_fill_p(c, slots, rep, perr);
        if (rep->rcapa < rep->rlen + have) {
            char *const nb = realloc(rep->rbuf, rep->rlen + have);
            if (nb == NULL) return got;
            rep->rbuf = nb; rep->rcapa = rep->rlen + have;
        }
        memmove(rep->rbuf + have, rep->rbuf, rep->rlen);
        memcpy(rep->rbuf, carry, have);
        rep->rlen += have; rep->rpos = 0; rep->cvt = 0;
        if (got == 0) return have;                     /* EOF (or an error in *perr): the carried bytes stay readable */
    }
}
/* A newline code unit of a UTF-16/32 stream at p (n bytes there). */
static inline bool korb_io_wide_nl(const char *const restrict p, const uint32_t n, const struct korb_line_args *const la) {
    if (n < la->wu) return false;
    const uint32_t lsb = la->wbe ? la->wu - 1 : 0;
    for (uint32_t k = 0; k < la->wu; k++)
        if ((unsigned char)p[k] != (k == lsb ? '\n' : 0)) return false;
    return true;
}
static inline bool korb_io_nl_at(const char *const restrict p, const uint32_t n, const struct korb_line_args *const la) {
    return la->wu ? korb_io_wide_nl(p, n, la) : (n > 0 && p[0] == '\n');
}
static bool korb_io_char_boundary_p(const char *const enc, const char *const data, const uint32_t off) {
    uint32_t i = 0, cl;
    while (i < off && (cl = korb_tc_char_len(enc, (const unsigned char *)data + i, off - i)) != 0) i += cl;
    return i == off;
}
static RESULT
korb_io_read_sep(CTX *c, korb_value *slots, KorbIORep *rep, korb_ref sepref, struct korb_line_args *la)
{
    RESULT err = RESULT_OK(KORB_NIL);
    if (la->limit == 0) { la->limit_hit = true; return korb_str_new(c, slots, "", 0); }   /* even at EOF (CRuby); no record, no lineno */
    if (la->paragraph) {                               /* skip a leading run of blank lines */
        for (;;) {
            const uint32_t avail = KORB_IO_FILL_TXT(c, slots, rep, &err);
            if (UNLIKELY(err.state != KORB_NORMAL)) return err;
            if (avail == 0) break;
            const uint32_t step = la->wu ? la->wu : 1;
            uint32_t i = 0;
            while (i < avail && korb_io_nl_at(rep->rbuf + rep->rpos + i, avail - i, la)) i += step;
            rep->rpos += i;
            if (i < avail && la->wu && avail - i < la->wu && !rep->univ && !rep->rconv) {   /* a unit cut by the read: read on */
                const uint32_t h = korb_io_fill_atleast(c, slots + 1, rep, la->wu, &err);
                if (UNLIKELY(err.state != KORB_NORMAL)) return err;
                if (h >= la->wu) continue;
            }
            if (i < avail) break;
        }
    }
    const char *const errfn = la->slurp ? "io_fread" : NULL;   /* gets(nil) / readlines(nil) read it all like IO#read */
    if (KORB_IO_FILL_TXT_FN(c, slots, rep, &err, errfn) == 0)
        return UNLIKELY(err.state != KORB_NORMAL) ? err : RESULT_OK(KORB_NIL);
    slots[0] = (korb_value)korb_str_alloc(c, slots, 0);
    const korb_ref sref = KORB_REF_AT(&slots[0]);
    uint32_t len = 0;
    bool hit_sep = false;
    for (;;) {
        const uint32_t avail = KORB_IO_FILL_TXT_FN(c, slots + 1, rep, &err, errfn);
        if (UNLIKELY(err.state != KORB_NORMAL)) return err;
        if (avail == 0) break;
        uint32_t take = avail;
        if (la->limit >= 0 && len + take > (uint32_t)la->limit) take = (uint32_t)la->limit - len;
        if (!la->slurp) {   /* copy only up to a separator inside this chunk, not the whole buffer */
            const KorbString *const sp = VAL2STR(KORB_REF_GET(sepref));
            const char *const at = rep->rbuf + rep->rpos;
            const char *const hit = sp->len ? memmem(at, take, korb_str_ptr(sp), sp->len) : NULL;
            if (hit) take = (uint32_t)(hit - at) + sp->len;
        }
        KorbString *s = korb_str_ensure(c, slots + 1, sref, len + take);   /* may GC; rep is libc-stable */
        memcpy(korb_str_ptr_w(s) + len, rep->rbuf + rep->rpos, take);
        rep->rpos += take;
        len += take;
        korb_str_set_len(s, len);
        if (!la->slurp) {
            const KorbString *const sp = VAL2STR(KORB_REF_GET(sepref));
            const uint32_t sl = sp->len;
            if (len >= sl) {
                /* a match may straddle the chunk boundary, so start (sl-1) bytes
                 * back into what was already accumulated */
                const char *const data = korb_str_ptr(VAL2STR(KORB_REF_GET(sref)));
                const uint32_t from = (len - take >= sl - 1) ? (len - take) - (sl - 1) : 0;
                const char *hit = memmem(data + from, len - from, korb_str_ptr(sp), sl);
                /* EUC-JP / Shift_JIS ...: a match across two characters is no separator (CRuby) */
                while (hit != NULL && ((la->mbenc != NULL && !korb_io_char_boundary_p(la->mbenc, data, (uint32_t)(hit - data))) ||
                                       (la->wu && (uint32_t)(hit - data) % la->wu != 0))) {   /* a UTF-16/32 match must start on a unit */
                    const uint32_t next = (uint32_t)(hit - data) + 1;
                    hit = next + sl <= len ? memmem(data + next, len - next, korb_str_ptr(sp), sl) : NULL;
                }
                if (hit) {
                    const uint32_t end = (uint32_t)(hit - data) + sl;
                    rep->rpos -= len - end;            /* hand the overshoot back to the buffer */
                    len = end;
                    hit_sep = true;
                    break;
                }
            }
        }
        if (la->limit >= 0 && len >= (uint32_t)la->limit) break;
    }
    if (la->limit >= 0 && len == (uint32_t)la->limit && la->unit > 1 && len % la->unit != 0) {
        /* a UTF-16/32 stream: round the limit up to the whole unit */
        uint32_t need = la->unit - len % la->unit;
        while (need > 0) {
            const uint32_t avail = KORB_IO_FILL_TXT(c, slots + 1, rep, &err);
            if (UNLIKELY(err.state != KORB_NORMAL)) return err;
            if (avail == 0) break;
            const uint32_t take = need < avail ? need : avail;
            KorbString *const s2 = korb_str_ensure(c, slots + 1, sref, len + take);
            memcpy(korb_str_ptr_w(s2) + len, rep->rbuf + rep->rpos, take);
            rep->rpos += take; len += take; need -= take; korb_str_set_len(s2, len);
        }
    } else if (la->limit >= 0 && len == (uint32_t)la->limit && la->mbenc != NULL) {
        for (int guard = 0; guard < 8; guard++) {           /* at most a few bytes: the last character's tail */
            const unsigned char *const d = (const unsigned char *)korb_str_ptr(VAL2STR(KORB_REF_GET(sref)));
            uint32_t i = 0, cl = 1;
            while (i < len && (cl = korb_tc_char_len(la->mbenc, d + i, len - i)) != 0) i += cl;
            if (i >= len) break;                            /* ends on a character boundary */
            const uint32_t avail = KORB_IO_FILL_TXT(c, slots + 1, rep, &err);
            if (UNLIKELY(err.state != KORB_NORMAL)) return err;
            if (avail == 0) break;
            KorbString *const s2 = korb_str_ensure(c, slots + 1, sref, len + 1);
            korb_str_ptr_w(s2)[len] = rep->rbuf[rep->rpos];
            rep->rpos += 1; len += 1; korb_str_set_len(s2, len);
        }
    } else if (la->limit >= 0 && len == (uint32_t)la->limit && !la->bin) {
        /* a byte limit must not split a character: take the continuation bytes of
         * a truncated UTF-8 sequence as well (CRuby) */
        /* …again while the bytes taken leave another sequence open, at most 16 extra bytes in all */
        const uint32_t base_len = len;
        for (bool more = true; more && len - base_len < 16; ) {
            more = false;
            const char *d = korb_str_ptr(VAL2STR(KORB_REF_GET(sref)));
            uint32_t st = len;                              /* start of the last sequence */
            while (st > 0 && len - st < 3 && ((unsigned char)d[st - 1] & 0xC0) == 0x80) st--;
            if (st == 0) break;
            const unsigned char lead = (unsigned char)d[st - 1];
            const uint32_t need = (lead >= 0xF0) ? 4 : (lead >= 0xE0) ? 3 : (lead >= 0xC0) ? 2 : 1;
            uint32_t have = len - (st - 1);
            while (have < need && len - base_len < 16) {
                const uint32_t avail = KORB_IO_FILL_TXT(c, slots + 1, rep, &err);
                if (UNLIKELY(err.state != KORB_NORMAL)) return err;
                if (avail == 0) break;
                uint32_t take = need - have;
                if (take > avail) take = avail;
                if (take > 16 - (len - base_len)) take = 16 - (len - base_len);
                KorbString *const s2 = korb_str_ensure(c, slots + 1, sref, len + take);
                memcpy(korb_str_ptr_w(s2) + len, rep->rbuf + rep->rpos, take);
                rep->rpos += take; len += take; have += take; korb_str_set_len(s2, len);
                more = true;
            }
        }
    }
    la->limit_hit = !hit_sep && la->limit >= 0 && len >= (uint32_t)la->limit;   /* lineno counts records only */
    if (la->paragraph) {                               /* swallow the blank lines after the record, also after a limit */
        for (;;) {
            const uint32_t avail = KORB_IO_FILL_TXT(c, slots + 1, rep, &err);
            if (UNLIKELY(err.state != KORB_NORMAL)) return err;
            if (avail == 0) break;
            const uint32_t step = la->wu ? la->wu : 1;
            uint32_t i = 0;
            while (i < avail && korb_io_nl_at(rep->rbuf + rep->rpos + i, avail - i, la)) i += step;
            rep->rpos += i;
            if (i < avail && la->wu && avail - i < la->wu && !rep->univ && !rep->rconv) {   /* a unit cut by the read: read on */
                const uint32_t h = korb_io_fill_atleast(c, slots + 1, rep, la->wu, &err);
                if (UNLIKELY(err.state != KORB_NORMAL)) return err;
                if (h >= la->wu) continue;
            }
            if (i < avail) break;
        }
    }
    if (la->chomp && !la->slurp) {                     /* drop the separator we just matched */
        const uint32_t sl = VAL2STR(KORB_REF_GET(sepref))->len;
        const char *const data = korb_str_ptr(VAL2STR(KORB_REF_GET(sref)));
        if (la->paragraph) {                           /* the last record keeps its "\n" */
            const uint32_t step = la->wu ? la->wu : 1;
            if (hit_sep) while (len >= step && korb_io_nl_at(data + len - step, step, la)) len -= step;
        }
        else if (len >= sl && !memcmp(data + len - sl, korb_str_ptr(VAL2STR(KORB_REF_GET(sepref))), sl)) {
            len -= sl;
            if (sl == 1 && data[len] == '\n' && len > 0 && data[len - 1] == '\r') len--;   /* "\r\n" */
        }
    }
    KorbString *const s = VAL2STR(KORB_REF_GET(sref));
    korb_str_set_len(s, len);
    korb_str_ptr_w(s)[len] = '\0';
    return RESULT_OK(KORB_REF_GET(sref));
}

/* The record's code unit; on a transcoding stream the limit counts result bytes, so read about that many characters. */
static void korb_io_line_unit(CTX *c, korb_value *slots, korb_ref self, korb_ref sepref, struct korb_line_args *la) {
    bool be_;
    const uint32_t re = korb_io_read_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self)));
    la->unit = korb_re_enc_unit(c->vm, re, &be_);
    /* a single-byte stream (binary, US-ASCII, ISO-8859-x): the limit counts bytes; read only with a limit, so a plain gets skips the table */
    la->bin = re == KORB_ENC_BINARY || (la->limit >= 0 && KORB_ENC_SB(c->vm, re));
    /* the default "\n" (and paragraph mode's "\n\n") match in the UTF-16/32 the buffered bytes are in (CRuby's prepare_getline_args) */
    bool wbe = true;
    const uint32_t xe = la->unit > 1 && !la->slurp ? korb_io_byte_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self))) : re;
    const uint32_t xu = xe == re ? la->unit : korb_re_enc_unit(c->vm, xe, &wbe);
    if (xe == re) wbe = be_;
    const korb_value sep = KORB_REF_GET(sepref);
    if (la->unit > 1 && xu > 1 && !la->slurp && KORB_STRING_P(sep) && KORB_STR_ENC(sep) != xe && korb_str_ascii_only_p(c->vm, sep)) {
        const KorbString *const ss = VAL2STR(sep);
        const uint32_t sl = ss->len, u = xu;
        char w[64];
        if (sl * u <= sizeof w) {
            memset(w, 0, sl * u);
            for (uint32_t i = 0; i < sl; i++) w[i * u + (wbe ? u - 1 : 0)] = korb_str_ptr(ss)[i];
            const RESULT wr = korb_str_new(c, slots, w, sl * u);
            if (LIKELY(wr.state == KORB_NORMAL)) {
                KORB_STR_ENC_SET(wr.value, xe);
                KORB_REF_SET(sepref, wr.value);
                la->wu = u; la->wbe = wbe;
            }
        }
    }
    if (re != KORB_ENC_UTF8 && !KORB_ENC_SB(c->vm, re) && la->unit <= 1 && korb_enc_ascii_compat_idx(c->vm, re))
        la->mbenc = korb_enc_name_of(c->vm, re);       /* EUC-JP, Shift_JIS ...: a limit rounds up to a whole character */
    if (la->unit > 1 && la->limit > 0) {
        const uint32_t xe = korb_io_byte_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self)));
        if (xe != re && korb_re_enc_unit(c->vm, xe, &be_) <= 1) {
            la->limit = (la->limit + la->unit - 1) / la->unit;
            la->unit = 1;
        }
    }
}
/* rb_io_getline's check: a non-ASCII separator in another encoding than the stream's cannot match */
static RESULT korb_io_rs_check(CTX *c, korb_value *slots, korb_ref self, korb_ref sepref, korb_slice a) {
    if (!KORB_STRING_P(KORB_REF_GET(sepref))) return RESULT_OK(KORB_NIL);
    {
        const korb_value a0 = KORB_SLICE_LEN(a) ? KORB_SLICE_GET(a, 0) : KORB_UNDEF;   /* the default $/ becomes the stream's "\n" */
        if (a0 == KORB_UNDEF || FIXNUM_P(a0) || (KORB_HASH_P(a0) && korb_kwargs_hash_p(a0))) return RESULT_OK(KORB_NIL);
    }
    const uint32_t re = korb_io_read_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self)));   /* may GC: read the values after it */
    korb_value sep = KORB_REF_GET(sepref);
    const korb_value a0 = KORB_SLICE_GET(a, 0);
    if (KORB_STRING_P(a0) && VAL2STR(a0)->len == 0) sep = a0;   /* paragraph mode: the "" as given, not its "\n\n" */
    if (re == KORB_STR_ENC(sep)) return RESULT_OK(KORB_NIL);
    if (korb_str_ascii_only_p(c->vm, sep) && (VAL2STR(sep)->len == 0 || korb_enc_ascii_compat(c->vm, re)))
        return RESULT_OK(KORB_NIL);                       /* an ASCII separator suits an ASCII-compatible stream */
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "encoding mismatch: %s IO with %s RS",
                      korb_enc_name_of(c->vm, re), korb_enc_name_of(c->vm, KORB_STR_ENC(sep)));
}
/* IO#gets(sep = $/, limit = nil, chomp: false) → the next record, nil at EOF. */
static RESULT korb_m_io_gets(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    struct korb_line_args la;
    CHECK(korb_io_line_args(c, slots, a, 0, &la));      /* separator → slots[0]; before the open / readable checks (prepare_getline_args) */
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_READ(c, slots, self);
    CHECK(korb_io_rs_check(c, slots + 1, self, KORB_REF_AT(&slots[0]), a));
    korb_io_line_unit(c, slots + 1, self, KORB_REF_AT(&slots[0]), &la);
    rep = korb_io_rep(c, KORB_REF_GET(self));          /* the parse may dispatch #to_str/#to_int */
    rep->line_rd = 1;
    RESULT r = korb_io_read_sep(c, slots + 1, rep, KORB_REF_AT(&slots[0]), &la);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (KORB_STRING_P(r.value)) {                        /* the record carries the stream's encoding */
        slots[1] = r.value;
        const uint32_t re = korb_io_read_enc(c, slots + 2, self, korb_io_rep(c, KORB_REF_GET(self)));
        CHECK(korb_io_apply_read_enc(c, slots + 2, self, &slots[1], re));   /* tag + transcode ext→int */
        r.value = slots[1];
    }
    /* IO#lineno counts the records #gets handed out; $. mirrors it and $_ holds
     * the last line (nil once the stream is exhausted).  Re-fetch the rep: the
     * read may have GC'd, and it lives in a libc allocation the IO points at. */
    if (r.value != KORB_NIL && !la.limit_hit) {           /* a read cut off by the limit is no record (CRuby nolimit) */
        const int32_t ln = ++korb_io_rep(c, KORB_REF_GET(self))->lineno;
        korb_const_define(c, korb_intern_lit(c->vm, "$.", 2), LONG2FIX((korb_sword_t)ln));
    }
    korb_const_define(c, korb_intern_lit(c->vm, "$_", 2), r.value);
    return r;
}
/* IO#lineno / IO#lineno= — the #gets counter (not affected by other reads). */
static RESULT korb_m_io_lineno(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_READ(c, slots, self);                  /* #lineno is about records read */
    return RESULT_OK(LONG2FIX((korb_sword_t)rep->lineno));
}
static RESULT korb_m_io_lineno_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (!korb_io_open_p(korb_io_rep(c, KORB_REF_GET(self))))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_READ(c, slots, self);                  /* #lineno is about records read */
    slots[0] = KORB_SLICE_GET(a, 0);                   /* root: #to_int below can GC */
    korb_sword_t n;
    if (KORB_FLOAT_P(slots[0])) n = (korb_sword_t)korb_float_val(slots[0]);
    else CHECK(korb_io_arg_int(c, slots + 1, slots[0], &n));
    if (UNLIKELY(n > INT32_MAX || n < INT32_MIN))       /* CRuby stores it in a C int */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", (long)n);
    korb_io_rep(c, KORB_REF_GET(self))->lineno = (int32_t)n;   /* re-fetch: #to_int may have GC'd */
    return RESULT_OK(slots[0]);
}
/* IO#readlines / IO#each_line — the remaining records, same arguments as #gets. */
static RESULT korb_m_io_readlines(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    struct korb_line_args la;
    CHECK(korb_io_line_args(c, slots, a, 0, &la));      /* separator → slots[0]; before the open / readable checks (prepare_getline_args) */
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_READ(c, slots, self);
    CHECK(korb_io_rs_check(c, slots + 1, self, KORB_REF_AT(&slots[0]), a));
    korb_io_line_unit(c, slots + 1, self, KORB_REF_AT(&slots[0]), &la);
    if (UNLIKELY(la.limit == 0))                        /* would yield "" forever */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid limit: 0 for readlines");
    const korb_ref sepref = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 16));
    const korb_ref arr = KORB_REF_AT(&slots[1]);
    bool bumped = false;
    for (;;) {
        rep = korb_io_rep(c, KORB_REF_GET(self));
        slots[2] = UNWRAP(korb_io_read_sep(c, slots + 2, rep, sepref, &la));
        if (slots[2] == KORB_NIL) break;
        if (!la.limit_hit) { korb_io_rep(c, KORB_REF_GET(self))->lineno++; bumped = true; }   /* #readlines advances #lineno (CRuby): whole records only */
        { const uint32_t re = korb_io_read_enc(c, slots + 3, self, korb_io_rep(c, KORB_REF_GET(self)));
          CHECK(korb_io_apply_read_enc(c, slots + 3, self, &slots[2], re)); }   /* tag + transcode ext→int */
        CHECK(korb_ary_push_val(c, slots + 3, arr, slots[2]));
    }
    if (bumped)                                         /* $. follows a record that moved the count (CRuby) */
        korb_const_define(c, korb_intern_lit(c->vm, "$.", 2),
                          LONG2FIX((korb_sword_t)korb_io_rep(c, KORB_REF_GET(self))->lineno));
    return RESULT_OK(KORB_REF_GET(arr));
}
static RESULT korb_m_io_each_line(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                  struct Node *block, korb_value *def_env, korb_value *captured_self) {
    struct korb_line_args la;
    CHECK(korb_io_line_args(c, slots, a, 0, &la));      /* separator → slots[0]; before the open / readable checks (prepare_getline_args) */
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_READ(c, slots, self);
    CHECK(korb_io_rs_check(c, slots + 1, self, KORB_REF_AT(&slots[0]), a));
    korb_io_line_unit(c, slots + 1, self, KORB_REF_AT(&slots[0]), &la);
    if (UNLIKELY(la.limit == 0))                        /* would yield "" forever */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid limit: 0 for each_line");
    const korb_ref sepref = KORB_REF_AT(&slots[0]);
    if (block == NULL) {   /* no block → an Enumerator that reads as it is driven (so #lineno moves then, as in CRuby) */
        const uint32_t n = KORB_SLICE_LEN(a);
        slots[1] = KORB_REF_GET(self);
        slots[2] = ID2SYM(korb_intern_lit(c->vm, "each_line", 9));
        for (uint32_t i = 0; i < n; i++) slots[3 + i] = KORB_SLICE_GET(a, i);
        return korb_send(c, slots + 3 + n, korb_intern_lit(c->vm, "to_enum", 7), 0, 1 + n);
    }
    RESULT rr = RESULT_OK(KORB_NIL);
    for (;;) {
        /* the rep pointer stays valid across the yield (libc-allocated); a block
           that closes the stream just makes the next read report EOF. */
        rep = korb_io_rep(c, KORB_REF_GET(self));
        slots[1] = UNWRAP(korb_io_read_sep(c, slots + 1, rep, sepref, &la));
        if (slots[1] == KORB_NIL) break;
        if (!la.limit_hit) korb_io_rep(c, KORB_REF_GET(self))->lineno++;   /* whole records only */
        { const uint32_t re = korb_io_read_enc(c, slots + 2, self, korb_io_rep(c, KORB_REF_GET(self)));
          CHECK(korb_io_apply_read_enc(c, slots + 2, self, &slots[1], re)); }   /* tag + transcode ext→int */
        if (!la.limit_hit)                                      /* $. follows #each_line too, when a record moved the count */
            korb_const_define(c, korb_intern_lit(c->vm, "$.", 2),
                              LONG2FIX((korb_sword_t)korb_io_rep(c, KORB_REF_GET(self))->lineno));
        rr = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
        if (rr.state != KORB_NORMAL) break;
    }
    if (rr.state != KORB_NORMAL) return rr;
    return RESULT_OK(KORB_REF_GET(self));
}
/* IO#close — fclose (never on the std streams); marks the slot closed. */
/* IO#close_read / IO#close_write — drop one direction of a duplex stream.  koruby
 * has a single descriptor per IO, so the direction bits in @__io_mode are cleared
 * and the descriptor is closed once neither direction is left (which is what a
 * pipe end or a one-way File does on the first call). */
static RESULT korb_m_io_close(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
/* Another open IO on the same duplex-popen socket still writes (a #dup): CRuby's two pipes keep the child's
 * input open until every writer closes, so shutting the shared socket down now would cut that one off. */
static bool korb_io_duplex_other_writer(const struct korb_vm *const vm, const KorbIORep *const rep) {
    struct stat a, b;
    if (fstat(rep->fd, &a) != 0) return false;
    for (uint32_t i = 0; i < vm->io_cnt; i++) {
        const KorbIORep *const r = vm->io_reps[i];
        if (r == NULL || r == rep || !korb_io_open_p(r) || !r->popen_duplex || r->wr_shut) continue;
        if (fstat(r->fd, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino) return true;
    }
    return false;
}
static RESULT korb_io_close_half(CTX *c, korb_value *slots, korb_ref self, int keep_bit, const char *what) {
    const int rw = korb_io_rw(c, KORB_REF_GET(self));
    const int drop_bit = (keep_bit == 1) ? 2 : 1;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (korb_io_uninit_p(c, KORB_REF_GET(self))) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    if (!korb_io_open_p(rep) || rw == 0) return RESULT_OK(KORB_NIL);
    struct stat st;
    if (rep->fd >= 0 && fstat(rep->fd, &st) != 0)
        return korb_raise_errno(c, slots, errno, NULL, rep->path);
    const bool sock = rep->fd >= 0 && S_ISSOCK(st.st_mode);
    const bool popen = FIXNUM_P(korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__io_pid", 9))));
    if (!sock && !popen && (rw == 3 || !(rw & drop_bit)))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "closing non-duplex IO for %s", what);
    int flush_error = 0;
    if (sock) {
        if (!(rw & drop_bit) && rep->popen_duplex) return RESULT_OK(KORB_NIL);
        if (drop_bit == 2 && (rw & 2) && !korb_io_flush_rep(rep)) {
            flush_error = errno;
            if (!rep->popen_duplex) return korb_raise_write_errno(c, slots, rep, flush_error);
            rep->wpos = rep->wlen = 0;
        }
        const bool shared = drop_bit == 2 && rep->popen_duplex && korb_io_duplex_other_writer(c->vm, rep);
        if (!shared && shutdown(rep->fd, drop_bit == 2 ? SHUT_WR : SHUT_RD) < 0 && !rep->popen_duplex)
            return korb_raise_errno(c, slots, errno, NULL, rep->path);
        if (drop_bit == 2) rep->wr_shut = 1;
    }
    if (!(rw & drop_bit)) return RESULT_OK(KORB_NIL);
    const int left = rw & ~drop_bit;
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_io_mode_mid(c)), LONG2FIX(left)));
    if (left == 0) return korb_m_io_close(c, slots, self, KORB_SLICE_MAKE(NULL, 0));
    if (flush_error) return korb_raise_write_errno(c, slots, rep, flush_error);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_io_close_read(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_io_close_half(c, slots, self, 2, "reading");
}
static RESULT korb_m_io_close_write(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_io_close_half(c, slots, self, 1, "writing");
}
static RESULT korb_m_io_close(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value idxv = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_io_fp_mid(c)));
    if (UNLIKELY(idxv == KORB_NIL || idxv == KORB_UNDEF) && KORB_OBJECT_P(KORB_REF_GET(self)))   /* IO.allocate.close */
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "uninitialized stream");
    if (FIXNUM_P(idxv)) {
        const korb_sword_t idx = FIX2LONG(idxv);
        KorbIORep *const rep = ((uint32_t)idx < c->vm->io_cnt) ? c->vm->io_reps[idx] : NULL;
        if (idx >= 3 && korb_io_open_p(rep)) {   /* 0/1/2 = std streams, never close */
            /* A popen'd stream needs pclose so the child is reaped; keep its
               exit status for $? the way IO.popen's caller expects. */
            const korb_value pidv = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__io_pid", 9)));
            RESULT finish = RESULT_OK(KORB_NIL);
            if (korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__wconv", 8))) != KORB_NIL) {
                slots[1] = KORB_REF_GET(self);
                finish = korb_send(c, slots + 2, korb_intern_lit(c->vm, "__wfinish", 9), 0, 0);
                if (finish.state == KORB_NORMAL && KORB_STRING_P(finish.value) && VAL2STR(finish.value)->len > 0) {
                    slots[1] = finish.value;
                    size_t fnb = 0;
                    finish = korb_io_emit(c, slots + 2, slots[1], rep, &fnb);
                }
            }
            slots[0] = finish.value;
            errno = 0;
            if (rep->sync) rep->wpos = rep->wlen = 0;   /* sync mode: what is left was written before it, abandoned (CRuby 4.1) */
            const int fe = korb_io_flush_rep(rep) ? 0 : errno;   /* the pending bytes' write error, raised after the close */
            /* autoclose = false leaves the descriptor open for whoever else holds it */
            const korb_value acv = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@autoclose", 10)));
            if (rep->popen_duplex && !rep->wr_shut && acv != KORB_FALSE && !korb_io_duplex_other_writer(c->vm, rep))
                (void)shutdown(rep->fd, SHUT_WR);  /* the last writer: a dup that only half-closed keeps the socket open */
            const int ce = korb_io_close_rep_fd(c->vm, rep, acv == KORB_FALSE);
            if (FIXNUM_P(pidv)) {          /* popen'd: reap the child and publish $? */
                int raw = 0; pid_t got;
                CHECK(korb_waitpid_park(c, slots + 1, (pid_t)FIX2LONG(pidv), 0, &raw, &got));
                if (got > 0) {
                    slots[1] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Process", 7));
                    if (slots[1] != KORB_NIL) {
                        slots[2] = LONG2FIX(got);
                        slots[3] = LONG2FIX(raw);
                        const RESULT sr = korb_send(c, slots + 4, korb_intern_lit(c->vm, "__mkstatus", 10), 0, 2);
                        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                        korb_const_define(c, korb_intern_lit(c->vm, "$?", 2), sr.value);
                    }
                }
            }
            if (UNLIKELY(finish.state != KORB_NORMAL)) { finish.value = slots[0]; return finish; }
            if (fe != 0 && !(fe == EPIPE && rep->popen_duplex && !rep->wr_shut))
                return korb_raise_write_errno_f(c, slots, rep, fe, "fptr_finalize_flush");
            if (UNLIKELY(ce)) return korb_raise_errno(c, slots, ce, rep->path ? "fptr_finalize_flush" : NULL, rep->path);
        }
    }
    return RESULT_OK(KORB_NIL);
}
/* IO#__io_timeout_set(seconds | nil): the limit korb_io_park waits for (IO#timeout= validates) */
static RESULT korb_m_io_timeout_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    const korb_value v = KORB_SLICE_GET(a, 0);
    double d = 0;
    if (rep != NULL) {
        rep->has_timeout = v != KORB_NIL && korb_num_to_d(v, &d);
        rep->timeout_s = d;
    }
    (void)slots;
    return RESULT_OK(v);
}
/* IO#__keep_fd(flag): autoclose = false, mirrored on the rep, where the finalizer of a collected IO reads it */
static RESULT korb_m_io_keep_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep) rep->keep_fd = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) ? 1u : 0u;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_io_uninit_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    return RESULT_OK(korb_io_uninit_p(c, KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_io_closed_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (UNLIKELY(korb_io_uninit_p(c, KORB_REF_GET(self)))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "uninitialized stream");
    return RESULT_OK(korb_io_open_p(korb_io_rep(c, KORB_REF_GET(self))) ? KORB_FALSE : KORB_TRUE);
}
static RESULT korb_m_io_flush(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_IO_NEED_OPEN(c, slots, self);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    errno = 0;
    if (rep && !korb_io_flush_rep(rep) && errno != 0)   /* any failure, like KORB_IO_WR */
        return korb_raise_write_errno(c, slots, rep, errno);
    return RESULT_OK(KORB_REF_GET(self));
}

/* IO#__copy_flush(unread_only = false) */
static RESULT korb_m_io_copy_flush(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_NEED_OPEN(c, slots, self);
    KORB_IO_NEED_WRITE(c, slots, self);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    korb_io_unread(rep, true);
    RESULT err = RESULT_OK(KORB_NIL);
    if (KORB_SLICE_LEN(a) && KORB_TRUTHY(KORB_SLICE_GET(a, 0))) return err;
    if (korb_io_flush_rep_p(c, slots, rep, &err)) return err;
    if (err.state != KORB_NORMAL) return err;
    return korb_raise(c, slots, KORB_E_IOERROR, 0, "flush failed");
}

static RESULT korb_m_io_copy_buffered(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_NEED_OPEN(c, slots, self);
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    return RESULT_OK(LONG2FIX(rep->rlen - rep->rpos));
}

static RESULT korb_m_io_copy_write(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_NEED_OPEN(c, slots, self);
    KORB_IO_NEED_WRITE(c, slots, self);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    slots[0] = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(slots[0])))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "expected String");
    const uint32_t len = VAL2STR(slots[0])->len;
    if (rep->fd == KORB_IO_FD_MEM)
        return korb_io_wr_checked(c, slots + 1, rep, korb_str_ptr(VAL2STR(slots[0])), len);
    for (uint32_t off = 0; off < len;) {
        const ssize_t n = write(rep->fd, korb_str_ptr(VAL2STR(slots[0])) + off, len - off);
        if (n > 0) {
            off += (uint32_t)n;
            continue;
        }
        const int e = n == 0 ? EIO : errno;
        if (e == EINTR) continue;
        if (korb_io_would_block(e) && rep->nonblk) {
            CHECK(korb_io_park(c, slots + 1, rep, POLLOUT));
            if (UNLIKELY(rep->fd < 0)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
            continue;
        }
        return korb_raise_errno(c, slots + 1, e, "write", NULL);
    }
    return RESULT_OK(LONG2FIX(len));
}

static RESULT korb_m_io_eof_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_IO_NEED_OPEN(c, slots, self);
    KORB_IO_NEED_READ(c, slots, self);
    (void)korb_io_read_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self)));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    RESULT err = RESULT_OK(KORB_NIL);
    const uint32_t avail = KORB_IO_FILL_TXT(c, slots, rep, &err);   /* blocks (by parking) until data or EOF */
    if (UNLIKELY(err.state != KORB_NORMAL)) return err;
    return RESULT_OK(avail == 0 ? KORB_TRUE : KORB_FALSE);
}
/* IO#sync → whether every write goes straight to the descriptor. */
static RESULT korb_m_io_sync(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_IO_NEED_OPEN(c, slots, self);
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    return RESULT_OK((rep && rep->sync) ? KORB_TRUE : KORB_FALSE);
}
/* IO#sync=(bool) — turning it on drains what is already buffered, so the
 * setting takes effect for output written before the assignment too. */
static RESULT korb_m_io_sync_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_NEED_OPEN(c, slots, self);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    const korb_value v = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_TRUE;
    if (rep) {
        rep->sync = KORB_TRUTHY(v) ? 1 : 0;   /* no flush (rb_io_set_sync): the next write or close decides */
    }
    return RESULT_OK(v);
}
/* IO#getc → the next UTF-8 character, or nil at EOF. */
static RESULT korb_m_io_getc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (!korb_io_open_p(korb_io_rep(c, KORB_REF_GET(self))))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_READ(c, slots, self);
    KorbIORep *const input = korb_io_rep(c, KORB_REF_GET(self));
    if (input->wpos < input->wlen) CHECK(korb_io_flush_checked(c, slots, input, input));
    /* the tag a character carries and the encoding its bytes arrive in differ
     * only on a transcoding stream; both are memoized on the rep */
    const uint32_t tag  = korb_io_read_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self)));
    const uint32_t benc = korb_io_byte_enc(c, slots, self, korb_io_rep(c, KORB_REF_GET(self)));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));   /* after the sends above */
    RESULT gerr = RESULT_OK(KORB_NIL);
    const int b0 = korb_io_getb_text_p(c, slots, rep, &gerr);   /* cbuf below is a C local: safe across a park */
    if (UNLIKELY(gerr.state != KORB_NORMAL)) return gerr;
    if (b0 < 0) return RESULT_OK(KORB_NIL);
    char cbuf[8]; cbuf[0] = (char)b0;
    uint32_t cl;
    if (KORB_ENC_SB(c->vm, benc)) {
        cl = 1;
    } else if (benc == KORB_ENC_UTF8) {
        const unsigned char u = (unsigned char)b0;
        cl = u < 0x80 ? 1 : u >= 0xF8 ? 1 : u >= 0xF0 ? 4 : u >= 0xE0 ? 3 : u >= 0xC2 ? 2 : 1;
        uint32_t have = 1;
        for (uint32_t k = 1; k < cl; k++) {
            const int b = korb_io_getb_text_p(c, slots, rep, &gerr);
            if (b < 0) break;
            cbuf[have++] = (char)b;
            if (((unsigned char)b & 0xC0) != 0x80) break;   /* not a continuation: the lead stands alone */
        }
        if (UNLIKELY(gerr.state != KORB_NORMAL)) return gerr;
        const bool broken = have > 1 && ((unsigned char)cbuf[have - 1] & 0xC0) != 0x80;
        if (broken || (have < cl && rep->univ)) {        /* broken, or cut off on a text-mode stream: one byte (CRuby) */
            if (have > 1 && !korb_io_unget(rep, cbuf + 1, have - 1))
                return korb_raise(c, slots, KORB_E_IOERROR, 0, "getc failed");
            cl = 1;
        } else cl = have;                                /* cut off at EOF on a plain stream: what there is */
    } else {
        /* a table-driven encoding: keep pulling bytes until they form a
         * character, then push back whatever the lead byte did not need */
        const char *const bn = korb_enc_name_of(c->vm, benc);
        uint32_t have = 1;
        while ((cl = korb_tc_char_len(bn, (const unsigned char *)cbuf, have)) == 0 && have < sizeof cbuf) {
            const int b = korb_io_getb_text_p(c, slots, rep, &gerr);
            if (UNLIKELY(gerr.state != KORB_NORMAL)) return gerr;
            if (b < 0) break;
            cbuf[have++] = (char)b;
        }
        if (cl == 0 || cl > have) cl = have;               /* truncated at EOF: hand back what there is */
        if (have > cl && !korb_io_unget(rep, cbuf + cl, have - cl))
            return korb_raise(c, slots, KORB_E_IOERROR, 0, "getc failed");
    }
    slots[0] = UNWRAP(korb_str_new(c, slots, cbuf, cl));
    KORB_STR_ENC_SET(slots[0], benc);
    if (tag != benc)                                       /* ext → int on a transcoding stream (an invalid byte raises, or invalid: :replace) */
        return korb_io_apply_read_enc(c, slots + 1, self, &slots[0], tag);
    return RESULT_OK(slots[0]);
}
static RESULT korb_io_raise_eof(CTX *c, korb_value *slots) {
    const korb_value cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "EOFError", 8));
    slots[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "end of file reached");
    if (KORB_CLASS_P(slots[0]) && KORB_EXC_P(r.value))
        korb_exc_class_set(c, VAL2EXC(r.value), slots[0]);
    return r;
}
/* IO#getbyte — one byte as an Integer, nil at EOF. */
static RESULT korb_m_io_getbyte(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    KORB_IO_NEED_READ(c, slots, self);
    if (UNLIKELY(rep->rconv != NULL)) (void)korb_io_rconv_bytes(rep);   /* CRuby's getbyte takes a buffered character's bytes too */
    RESULT gerr = RESULT_OK(KORB_NIL);
    const int b = korb_io_getb_p(c, slots, rep, &gerr);
    if (UNLIKELY(gerr.state != KORB_NORMAL)) return gerr;
    return RESULT_OK(b < 0 ? KORB_NIL : LONG2FIX(b));
}

/* IO#sysseek — lseek(2) without touching the buffers; CRuby raises when there
 * are unread buffered bytes rather than silently desyncing them. */
static RESULT korb_m_io_sysseek(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");
    /* CRuby converts whence, then offset, and only then looks at the IO's state */
    int whence = SEEK_SET;
    if (KORB_SLICE_LEN(a) >= 2) {
        const korb_value wv = KORB_SLICE_GET(a, 1);
        const char *const wn = SYMBOL_P(wv) ? korb_sym_name(c->vm, SYM2ID(wv)) : NULL;
        if (FIXNUM_P(wv)) whence = (int)FIX2LONG(wv);
        else if (wn && strcmp(wn, "SET") == 0)  whence = SEEK_SET;
        else if (wn && strcmp(wn, "CUR") == 0)  whence = SEEK_CUR;
        else if (wn && strcmp(wn, "END") == 0)  whence = SEEK_END;
        else if (wn && strcmp(wn, "DATA") == 0) whence = 3;
        else if (wn && strcmp(wn, "HOLE") == 0) whence = 4;
        else {                                               /* NUM2INT: any other Symbol is a TypeError */
            korb_sword_t w;
            CHECK(korb_io_arg_int(c, slots, wv, &w));
            whence = (int)w;
        }
    }
    if (UNLIKELY(korb_big_over_long(KORB_SLICE_GET(a, 0))))   /* wider than off_t */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    korb_sword_t off;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &off));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    if (UNLIKELY(rep->rbuf != NULL && rep->rpos < rep->rlen))   /* read-ahead (an ungetc too) would be lost (CRuby) */
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "sysseek for buffered IO");
    /* CRuby's length-limited reads leave nothing buffered, so a sysseek right
     * after one works.  koruby buffers more eagerly; rewind the descriptor by
     * the unread remainder first so the offsets agree. */
    if (rep->rpos < rep->rlen && rep->line_rd)
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "sysseek for buffered IO");
    if (rep->rpos < rep->rlen) {
        const off_t back = (off_t)(rep->rlen - rep->rpos);
        if (lseek(rep->fd, -back, SEEK_CUR) < 0)
            return korb_raise(c, slots, KORB_E_IOERROR, 0, "sysseek for buffered IO");   /* unseekable (pipe) */
        rep->rpos = rep->rlen = 0;
    }
    korb_io_flush_rep(rep);
    const off_t r = lseek(rep->fd, (off_t)off, whence);
    if (r < 0) {   /* CRuby: "msg @ rb_io_sysseek - path", the bare message for a pathless IO */
        const int e = errno;
        return rep->path ? korb_raise_errno(c, slots, e, "rb_io_sysseek", rep->path) : korb_raise_errno(c, slots, e, NULL, NULL);
    }
    return korb_intptr_to_val(c, slots, (korb_sword_t)r);
}

/* IO#fsync / #fdatasync — flush our buffer, then ask the kernel. */
static RESULT korb_io_sync_common(CTX *c, korb_value *slots, korb_ref self, const bool data) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    CHECK(korb_io_flush_checked(c, slots, rep, rep));
    if (rep->fd >= 0 && (data ? fdatasync(rep->fd) : fsync(rep->fd)) != 0)   /* EINVAL (a pipe / tty / /dev/null) is raised too, as CRuby does */
        return korb_raise_write_errno_f(c, slots, rep, errno, "rb_io_fsync");   /* fdatasync reports as rb_io_fsync too (CRuby) */
    return RESULT_OK(LONG2FIX(0));
}
static RESULT korb_m_io_fsync(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_io_sync_common(c, slots, self, false); }
static RESULT korb_m_io_fdatasync(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)a; return korb_io_sync_common(c, slots, self, true); }

/* IO#advise(advice, offset = 0, len = 0) — posix_fadvise. */
static RESULT korb_m_io_advise(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 3);   /* before the closed check (CRuby) */
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    const korb_value av = KORB_SLICE_GET(a, 0);
    if (!SYMBOL_P(av)) return korb_raise(c, slots, KORB_E_TYPE, 0, "advice must be a Symbol");
    const char *const nm = korb_sym_name(c->vm, SYM2ID(av));
    int adv;
    if      (!strcmp(nm, "normal"))     adv = POSIX_FADV_NORMAL;
    else if (!strcmp(nm, "sequential")) adv = POSIX_FADV_SEQUENTIAL;
    else if (!strcmp(nm, "random"))     adv = POSIX_FADV_RANDOM;
    else if (!strcmp(nm, "willneed"))   adv = POSIX_FADV_WILLNEED;
    else if (!strcmp(nm, "dontneed"))   adv = POSIX_FADV_DONTNEED;
    else if (!strcmp(nm, "noreuse"))    adv = POSIX_FADV_NOREUSE;
    else return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "Unsupported advice: :%s", nm);
    off_t off = 0, len = 0;                            /* offset/len take #to_int, and must fit a long */
    for (uint32_t i = 1; i <= 2 && i < KORB_SLICE_LEN(a); i++) {
        const korb_value v = KORB_SLICE_GET(a, i);
        if (v == KORB_NIL) continue;
        korb_sword_t n;
        if (UNLIKELY(KORB_BIGNUM_P(v)))
            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        if (UNLIKELY(KORB_FLOAT_P(v))) {                 /* NUM2OFFT truncates a Float that fits */
            const double d = korb_float_val(v);
            if (!(d > -9223372036854775808.0 && d < 9223372036854775808.0)) {
                char fb[40]; korb_float_range_str(d, fb, sizeof fb);
                return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", fb);
            }
            n = (korb_sword_t)d;
        } else CHECK(korb_io_arg_int(c, slots, v, &n));
        if (i == 1) off = (off_t)n; else len = (off_t)n;
    }
    const KorbIORep *const current = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(current)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    if (current->fd >= 0) {
        const int err = posix_fadvise(current->fd, off, len, adv);
        if (err && err != ENOSYS) {
            char where[PATH_MAX + 96];
            snprintf(where, sizeof where, "%s (%jd, %jd, %s)", current->path ? current->path : "",
                     (intmax_t)off, (intmax_t)len, nm);
            return korb_raise_errno(c, slots, err, NULL, where);
        }
    }
    return RESULT_OK(KORB_NIL);
}

/* IO#readline — like gets but raises EOFError at end of file. */
static RESULT korb_m_io_readline(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_io_line_kw_check(c, slots, a));
    RESULT r = korb_m_io_gets(c, slots, self, a);
    if (r.state == KORB_NORMAL && r.value == KORB_NIL) return korb_io_raise_eof(c, slots);
    return r;
}
/* IO#readchar — like getc but raises EOFError at end of file. */
static RESULT korb_m_io_readchar(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    RESULT r = korb_m_io_getc(c, slots, self, a);
    if (r.state == KORB_NORMAL && r.value == KORB_NIL) return korb_io_raise_eof(c, slots);
    return r;
}
static RESULT korb_io_seek_whence(CTX *c, korb_value *slots, const korb_value value, int *const whence) {
    if (!SYMBOL_P(value)) return korb_num2int(c, slots, value, whence);
    const char *const name = korb_sym_name(c->vm, SYM2ID(value));
    if      (strcmp(name, "SET") == 0)  *whence = SEEK_SET;
    else if (strcmp(name, "CUR") == 0)  *whence = SEEK_CUR;
    else if (strcmp(name, "END") == 0)  *whence = SEEK_END;
    else if (strcmp(name, "DATA") == 0) *whence = 3;
    else if (strcmp(name, "HOLE") == 0) *whence = 4;
    else return korb_raise_no_int(c, slots, value);
    return RESULT_OK(KORB_NIL);
}

/* IO#seek(offset, whence = SEEK_SET) → 0. */
static RESULT korb_m_io_seek(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));   /* any mode may seek */
    korb_sword_t off;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &off));   /* #to_int coercion */
    int whence = SEEK_SET;
    if (KORB_SLICE_LEN(a) >= 2) {
        const korb_value wv = KORB_SLICE_GET(a, 1);
        if (FIXNUM_P(wv)) whence = (int)FIX2LONG(wv);
        else CHECK(korb_io_seek_whence(c, slots, wv, &whence));
    }
    if (korb_io_seek_rep(rep, (off_t)off, whence) < 0) return korb_raise_write_errno_f(c, slots, rep, errno, "rb_io_seek");
    return RESULT_OK(LONG2FIX(0));
}
static RESULT korb_m_io_pos(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    if (rep->fd == KORB_IO_FD_MEM) return RESULT_OK(LONG2FIX(0));
    CHECK(korb_io_flush_checked(c, slots, rep, rep));
    const off_t at = lseek(rep->fd, 0, SEEK_CUR);
    if (at < 0) return korb_raise_errno(c, slots, errno, rep->path ? "rb_io_tell" : NULL, rep->path);
    return korb_intptr_to_val(c, slots, (korb_sword_t)korb_io_tell_rep(rep, at));
}
static RESULT korb_m_io_pos_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_NEED_OPEN(c, slots, self);
    korb_sword_t off;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &off));   /* #to_int coercion */
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep && korb_io_seek_rep(rep, (off_t)off, SEEK_SET) < 0) return korb_raise_write_errno_f(c, slots, rep, errno, "rb_io_set_pos");
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}
/* ARGF calls rb_io_seek_m/rb_io_set_pos, which coerce before checking the IO. */
static RESULT korb_io_argf_seek(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const bool set_pos) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, set_pos ? 1 : 2);
    int whence = SEEK_SET;
    if (KORB_SLICE_LEN(a) == 2) CHECK(korb_io_seek_whence(c, slots, KORB_SLICE_GET(a, 1), &whence));
    korb_sword_t off;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &off));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep)) return korb_io_raise_closed(c, slots, KORB_REF_GET(self));
    const off_t pos = korb_io_seek_rep(rep, (off_t)off, whence);
    if (pos < 0) return korb_raise_write_errno_f(c, slots, rep, errno, set_pos ? "rb_io_set_pos" : "rb_io_seek");
    return korb_intptr_to_val(c, slots, set_pos ? (korb_sword_t)pos : 0);
}

static RESULT korb_m_io_argf_seek(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_io_argf_seek(c, slots, self, a, false);
}

static RESULT korb_m_io_argf_pos_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_io_argf_seek(c, slots, self, a, true);
}

static RESULT korb_m_io_argf_lineno(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    return RESULT_OK(LONG2FIX(rep ? rep->lineno : 0));
}

static RESULT korb_m_io_argf_universal_newline_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    return RESULT_OK(rep && rep->univ ? KORB_TRUE : KORB_FALSE);
}

static RESULT korb_m_io_rewind(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_IO_NEED_OPEN(c, slots, self);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (korb_io_seek_rep(rep, 0, SEEK_SET) < 0)
        return korb_raise_errno(c, slots, errno, NULL, rep->path);
    rep->lineno = 0;
    return RESULT_OK(LONG2FIX(0));
}
/* IO#each_char { |ch| } — yield each UTF-8 character (of the rest); no block → Enumerator. */
/* The length of the character at p[i] in `enc`, as String#each_char splits: an
 * invalid or cut-off sequence is one byte. */
static uint32_t korb_io_char_len(CTX *c, const uint32_t enc, const unsigned char *const p, const uint32_t i, const uint32_t len) {
    if (KORB_ENC_SB(c->vm, enc)) return 1;
    if (enc == KORB_ENC_UTF8) {
        const unsigned char b = p[i];
        const uint32_t cl = b < 0x80 ? 1 : b >= 0xF8 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC2 ? 2 : 1;
        if (i + cl > len) return 1;
        for (uint32_t k = 1; k < cl; k++) if ((p[i + k] & 0xC0) != 0x80) return 1;
        return cl;
    }
    const uint32_t cl = korb_tc_char_len(korb_enc_name_of(c->vm, enc), p + i, len - i);
    return cl == 0 || i + cl > len ? 1 : cl;
}
static RESULT korb_m_io_each_char(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                  struct Node *block, korb_value *def_env, korb_value *captured_self) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    /* without a block CRuby hands back an Enumerator even on a closed stream —
       the IOError only surfaces when it is iterated */
    if (!korb_io_open_p(rep)) {
        if (block != NULL) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
        slots[0] = UNWRAP(korb_ary_new(c, slots, 0));
        return korb_enum_new(c, slots + 1, slots[0], KORB_NIL);
    }
    KORB_IO_NEED_READ(c, slots, self);
    RESULT collect = korb_m_io_read(c, slots, self, a);   /* slurp the rest */
    if (UNLIKELY(collect.state != KORB_NORMAL)) return collect;
    slots[0] = collect.value;                             /* the String (rooted) */
    korb_ref sref = KORB_REF_AT(&slots[0]);
    if (block == NULL) {                                  /* Enumerator over the characters */
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 16));
        korb_ref arr = KORB_REF_AT(&slots[1]);
        const KorbString *s = VAL2STR(KORB_REF_GET(sref));
        for (uint32_t i = 0; i < s->len; ) {
            const uint32_t cl = korb_io_char_len(c, KORB_STR_ENC(KORB_REF_GET(sref)), (const unsigned char *)korb_str_ptr(s), i, s->len);
            char cbuf[8]; memcpy(cbuf, korb_str_ptr(s) + i, cl);   /* copy before str_new's alloc moves `s` */
            slots[2] = UNWRAP(korb_str_new(c, slots + 2, cbuf, cl));
            KORB_STR_ENC_SET(slots[2], KORB_STR_ENC(KORB_REF_GET(sref)));
            CHECK(korb_ary_push_val(c, slots + 3, arr, slots[2]));
            s = VAL2STR(KORB_REF_GET(sref));            /* re-read: push GC'd */
            i += cl;
        }
        return korb_enum_new(c, slots + 2, KORB_REF_GET(arr), KORB_NIL);
    }
    const KorbString *s = VAL2STR(KORB_REF_GET(sref));
    for (uint32_t i = 0; i < s->len; ) {
        const uint32_t cl = korb_io_char_len(c, KORB_STR_ENC(KORB_REF_GET(sref)), (const unsigned char *)korb_str_ptr(s), i, s->len);
        char cbuf[8]; memcpy(cbuf, korb_str_ptr(s) + i, cl);   /* copy before str_new's alloc moves `s` */
        slots[1] = korb_str_new(c, slots + 1, cbuf, cl).value;
        KORB_STR_ENC_SET(slots[1], KORB_STR_ENC(KORB_REF_GET(sref)));
        RESULT yr = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
        if (yr.state != KORB_NORMAL) return yr;
        s = VAL2STR(KORB_REF_GET(sref));                /* re-read after yield GC */
        i += cl;
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* A leading byte-order mark, if the buffered bytes hold one: returns its
 * encoding name and length, else NULL.  `n` is how many bytes are readable. */
static const char *korb_io_bom_at(const char *p, uint32_t n, uint32_t *blen) {
    if (n >= 4 && !memcmp(p, "\xFF\xFE\x00\x00", 4)) { *blen = 4; return "UTF-32LE"; }
    if (n >= 4 && !memcmp(p, "\x00\x00\xFE\xFF", 4)) { *blen = 4; return "UTF-32BE"; }
    if (n >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3))      { *blen = 3; return "UTF-8"; }
    if (n >= 2 && !memcmp(p, "\xFF\xFE", 2))           { *blen = 2; return "UTF-16LE"; }
    if (n >= 2 && !memcmp(p, "\xFE\xFF", 2))           { *blen = 2; return "UTF-16BE"; }
    return NULL;
}

/* IO#__io_bom_encoding — consume a leading BOM and return its encoding NAME
 * (nil when there is none, or the stream cannot be read).  A partial BOM is left
 * in the buffer untouched.  The prelude wraps this with CRuby's guard checks. */
static RESULT korb_m_io_set_enc_by_bom(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (!korb_io_open_p(rep) || !(korb_io_rw(c, KORB_REF_GET(self)) & 1)) return RESULT_OK(KORB_NIL);
    RESULT err = RESULT_OK(KORB_NIL);
    const uint32_t avail = korb_io_fill_p(c, slots, rep, &err);   /* may GC */
    if (UNLIKELY(err.state != KORB_NORMAL)) return err;
    rep = korb_io_rep(c, KORB_REF_GET(self));
    if (avail == 0) return RESULT_OK(KORB_NIL);
    uint32_t blen = 0;
    const char *const name = korb_io_bom_at(rep->rbuf + rep->rpos, avail, &blen);
    if (name == NULL) return RESULT_OK(KORB_NIL);
    rep->rpos += blen;                                            /* the BOM is consumed */
    return korb_str_new(c, slots, name, (uint32_t)strlen(name));
}

/* The encoding a read result carries: the stream's internal encoding if it has
 * one, else its external one.  Memoized on the rep; #set_encoding clears it. */
/* The external encoding a transcoding stream reads BYTES in (nil when there is
 * no ext→int pair, in which case the result is just tagged). */
static RESULT korb_io_apply_read_enc(CTX *c, korb_value *slots, korb_ref io, korb_value *vslot, uint32_t tag) {
    KORB_STR_ENC_SET(*vslot, tag);
    { const KorbIORep *const rp = korb_io_rep(c, KORB_REF_GET(io)); if (rp && rp->rconv) return RESULT_OK(*vslot); }   /* converted as read */
    slots[0] = KORB_REF_GET(io);
    const RESULT xr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "__io_read_xenc_name", 19), 0, 0);
    if (UNLIKELY(xr.state != KORB_NORMAL)) return xr;
    if (!KORB_STRING_P(xr.value)) return RESULT_OK(*vslot);          /* no transcoding pair */
    char xb[64]; korb_tc_cstr(xr.value, xb, sizeof xb);
    if (strcasecmp(xb, korb_enc_name_of(c->vm, tag)) == 0) return RESULT_OK(*vslot);
    if (UNLIKELY(korb_ivar_get(c, KORB_REF_GET(io), ID2SYM(korb_intern_lit(c->vm, "@__ecopts", 9))) != KORB_NIL)) {
        /* invalid: / undef: / replace: given (open or #set_encoding): String#encode applies them */
        slots[0] = KORB_REF_GET(io); slots[1] = *vslot; slots[2] = xr.value;
        const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "__rencode", 9), 0, 2);
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        *vslot = er.value;
        return RESULT_OK(*vslot);
    }
    bool ok = false;
    const RESULT tr = korb_tc_convert(c, slots + 1, *vslot, xb, korb_enc_name_of(c->vm, tag), &ok);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    if (ok) *vslot = tr.value;
    else if (!strcasestr(xb, "2022") && !strcasestr(xb, "UTF-7")) {   /* a conversion error: String#encode raises it (a stateful source starts mid-state per read) */
        slots[0] = KORB_REF_GET(io); slots[1] = *vslot; slots[2] = xr.value;
        const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "__rencode", 9), 0, 2);
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        *vslot = er.value;
    }
    return RESULT_OK(*vslot);
}
static uint32_t korb_io_ask_enc(CTX *c, korb_value *slots, korb_ref io, const char *const mname, uint32_t mlen) {
    slots[0] = KORB_REF_GET(io);
    const RESULT r = korb_send(c, slots + 1, korb_intern(c->vm, mname, mlen), 0, 0);
    uint32_t idx = KORB_ENC_UTF8;
    if (r.state == KORB_NORMAL && KORB_STRING_P(r.value)) {
        char nb[64];
        const KorbString *const ns = VAL2STR(r.value);
        uint32_t n = ns->len < sizeof nb - 1 ? ns->len : (uint32_t)(sizeof nb - 1);
        memcpy(nb, korb_str_ptr(ns), n); nb[n] = '\0';
        idx = korb_enc_index_pub(c->vm, nb);
    }
    return idx;
}
/* With an ext→int pair the stream converts as it reads (korb_io_fill_conv_p), so every
 * text reader sees the internal encoding.  The invalid: / undef: / replace: options keep
 * String#encode's path (korb_io_apply_read_enc). */
static void korb_io_rconv_setup(CTX *c, korb_value *slots, korb_ref io, const uint32_t tag) {
    slots[0] = KORB_REF_GET(io);
    const RESULT xr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "__io_read_xenc_name", 19), 0, 0);
    if (xr.state != KORB_NORMAL || !KORB_STRING_P(xr.value)) return;
    char xb[64]; korb_tc_cstr(xr.value, xb, sizeof xb);
    const char *const tb = korb_enc_name_of(c->vm, tag);
    if (strcasecmp(xb, tb) == 0) return;
    slots[0] = KORB_REF_GET(io);
    { const RESULT tr = korb_str_new(c, slots + 2, tb, (uint32_t)strlen(tb)); if (tr.state != KORB_NORMAL) return; slots[1] = tr.value; }
    const RESULT orr = korb_send(c, slots + 2, korb_intern_lit(c->vm, "__io_rconv_opts", 15), 0, 1);
    if (orr.state != KORB_NORMAL || !KORB_ARRAY_P(orr.value) || VAL2ARY(orr.value)->len != 2) return;
    const korb_value fv = korb_ary_ptr(VAL2ARY(orr.value))[0], rv = korb_ary_ptr(VAL2ARY(orr.value))[1];
    if (!FIXNUM_P(fv) || !KORB_STRING_P(rv) || VAL2STR(rv)->len > 32) return;
    char replb[32]; const uint32_t repl_len = VAL2STR(rv)->len;
    memcpy(replb, korb_str_ptr(VAL2STR(rv)), repl_len);
    const uint32_t oflags = (uint32_t)FIX2LONG(fv) & 3u;
    struct korb_tc from, to;
    if (!korb_tc_find(xb, &from) || !korb_tc_find(tb, &to)) return;
    /* the line readers look for ASCII separators: a UTF-16/32 or stateful internal encoding keeps the per-read path */
    if (to.kind == KTC_ISO2022JP || !korb_enc_ascii_compat_idx(c->vm, tag)) return;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(io));
    if (rep == NULL || rep->rconv != NULL) return;
    struct korb_io_rconv *const rc = calloc(1, sizeof *rc);
    if (!rc) { fprintf(stderr, "koruby: oom (read converter)\n"); abort(); }
    rc->from = from; rc->to = to;
    snprintf(rc->fromb, sizeof rc->fromb, "%s", xb); snprintf(rc->tob, sizeof rc->tob, "%s", tb);
    rc->smode = rc->dmode = KTC_JIS_ASCII; rc->pend = -1;
    rc->flags = oflags; memcpy(rc->repl, replb, repl_len); rc->repl_len = repl_len;
    rep->rconv = rc;
    rep->benc_idx = (int)tag;
    if (rep->rpos < rep->rlen) {                         /* bytes read ahead raw: they are converted first */
        const uint32_t n = rep->rlen - rep->rpos;
        rc->raw = malloc(n > 64 ? n : 64);
        if (!rc->raw) { fprintf(stderr, "koruby: oom (read converter)\n"); abort(); }
        memcpy(rc->raw, rep->rbuf + rep->rpos, n); rc->rawlen = n; rc->rawcapa = n > 64 ? n : 64;
        rep->rpos = rep->rlen = rep->cvt = 0;
    }
}
static uint32_t korb_io_read_enc(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep) {
    if (rep == NULL) return KORB_ENC_UTF8;
    if (rep->enc_idx >= 0) return (uint32_t)rep->enc_idx;
    const uint32_t idx = korb_io_ask_enc(c, slots, io, "__io_read_enc_name", 18);
    rep = korb_io_rep(c, KORB_REF_GET(io));            /* the dispatch may have moved things */
    if (rep) rep->enc_idx = (int)idx;
    if (rep && rep->rconv == NULL && (korb_io_rw(c, KORB_REF_GET(io)) & 1)) korb_io_rconv_setup(c, slots, io, idx);
    return idx;
}
/* The encoding the stream's raw BYTES are in — the external one.  #getc needs
 * it to size a character before it can tag (and transcode) the result. */
static uint32_t korb_io_byte_enc(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep) {
    if (rep == NULL) return KORB_ENC_UTF8;
    if (rep->enc_idx < 0) {                              /* resolves the read converter too */
        (void)korb_io_read_enc(c, slots, io, rep);
        rep = korb_io_rep(c, KORB_REF_GET(io));
        if (rep == NULL) return KORB_ENC_UTF8;
    }
    if (rep->benc_idx >= 0) return (uint32_t)rep->benc_idx;
    const uint32_t idx = korb_io_ask_enc(c, slots, io, "__io_byte_enc_name", 18);
    rep = korb_io_rep(c, KORB_REF_GET(io));
    if (rep) rep->benc_idx = (int)idx;
    return idx;
}
/* The encoding a write transcodes INTO, or -1 when the stream passes bytes
 * through unchanged.  Resolved lazily: a "w:ENC" mode string is only parsed on
 * first use, so the ivars are not trustworthy until the prelude is asked. */
static int korb_io_write_enc(CTX *c, korb_value *slots, korb_ref io, KorbIORep *rep) {
    if (rep == NULL) return -1;
    if (rep->wenc_idx != KORB_IO_ENC_UNSET) return rep->wenc_idx;
    slots[0] = KORB_REF_GET(io);
    const RESULT r = korb_send(c, slots + 1, korb_intern_lit(c->vm, "__io_write_enc_name", 19), 0, 0);
    rep = korb_io_rep(c, KORB_REF_GET(io));
    int idx = -1;
    if (r.state == KORB_NORMAL && KORB_STRING_P(r.value)) {
        char nb[64];
        korb_tc_cstr(r.value, nb, sizeof nb);
        idx = (int)korb_enc_index_pub(c->vm, nb);
    }
    if (rep) rep->wenc_idx = idx;
    return idx;
}
/* IO#__io_enc_reset — the prelude calls this whenever the encodings change. */
static RESULT korb_m_io_enc_reset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep) {
        rep->enc_idx = rep->benc_idx = -1; rep->wenc_idx = KORB_IO_ENC_UNSET;
        struct korb_io_rconv *const rc = rep->rconv;
        if (rc && rc->rawlen > 0) {                     /* the bytes not converted yet are read again under the new encodings */
            const uint32_t live = rep->rlen - rep->rpos;
            if (live + rc->rawlen > rep->rcapa) {
                char *const nb = realloc(rep->rbuf, live + rc->rawlen);
                if (!nb) { fprintf(stderr, "koruby: oom (read converter)\n"); abort(); }
                rep->rbuf = nb; rep->rcapa = live + rc->rawlen;
            }
            memmove(rep->rbuf, rep->rbuf + rep->rpos, live);
            memcpy(rep->rbuf + live, rc->raw, rc->rawlen);
            rep->rpos = 0; rep->rlen = live + rc->rawlen; rep->cvt = 0; rep->eof = 0;
        }
        korb_io_rconv_free(rep);
    }
    return RESULT_OK(KORB_NIL);
}

/* IO#binmode? — the prelude's encoding accessors need to see the 'b' flag,
 * which lives in a non-@ internal ivar. */
static RESULT korb_m_io_binmode_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (!korb_io_open_p(korb_io_rep(c, KORB_REF_GET(self))))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    return RESULT_OK(korb_io_is_binary(c, KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE);
}
/* the same bit without the open check: #external_encoding is readable on a
 * closed stream, so the prelude's encoding accessors must not raise here. */
static RESULT korb_m_io_binmode_raw_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    return RESULT_OK(korb_io_is_binary(c, KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE);
}

/* IO#__io_writable? — the encoding accessors need the write permission bit,
 * which lives in the same non-@ internal ivar as the mode. */
static RESULT korb_m_io_writable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    return RESULT_OK((korb_io_rw(c, KORB_REF_GET(self)) & 2) ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_io_readable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    return RESULT_OK((korb_io_rw(c, KORB_REF_GET(self)) & 1) ? KORB_TRUE : KORB_FALSE);
}

static RESULT korb_m_io_tied_writer_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    return RESULT_OK(rep && rep->popen_duplex && korb_io_rw(c, KORB_REF_GET(self)) == 3
                     ? KORB_TRUE : KORB_FALSE);
}

/* A Ruby mode string ("r", "w+", "ab", …) → open(2) flags.  false = not a mode
 * string koruby understands. */
static bool korb_io_mode_to_flags(const char *mode, int *out) {
    const bool plus = strchr(mode, '+') != NULL;
    /* 'x' means O_EXCL, and only makes sense when creating */
    const bool excl = strchr(mode, 'x') != NULL;
    switch (mode[0]) {
      case 'r': *out = plus ? O_RDWR : O_RDONLY;                          break;
      case 'w': *out = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC;    break;
      case 'a': *out = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND;   break;
      default:  return false;
    }
    if (excl) *out |= O_EXCL;
    return true;
}

/* The rw bits korb_io_make wants: 1 read, 2 write, 3 both. */
static int korb_io_mode_rw(const char *mode) {
    const bool plus = strchr(mode, '+') != NULL;
    if (mode[0] == 'r') return plus ? 3 : 1;
    return plus ? 3 : 2;
}

/* open(2) flags for a fopen(3)-style mode string ("r", "w+", "ab", …). */
static int korb_io_open_flags(const char *mode) {
    const bool plus = strchr(mode, '+') != NULL;
    const int excl = (strchr(mode, 'x') != NULL) ? O_EXCL : 0;
    switch (mode[0]) {
      case 'w': return (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC | excl;
      case 'a': return (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND | excl;
      default:  return (plus ? O_RDWR : O_RDONLY) | excl;
    }
}

/* Read a mode argument (String or Integer O_* flags) into a fopen(3)-style
 * string.  Returns false for a mode koruby rejects. */
static bool korb_io_mode_arg(korb_value mv, char *mode, size_t cap) {
    if (FIXNUM_P(mv)) {
        const int fl = (int)FIX2LONG(mv);
        const int acc = fl & 3;
        const char *m = acc == 1 ? ((fl & O_APPEND) ? "a" : "w") : acc == 2 ? "r+" : "r";
        if (strlen(m) >= cap) return false;
        strcpy(mode, m);
        return true;
    }
    if (!KORB_STRING_P(mv)) return false;
    uint32_t ml; const char *m = korb_str_cstr_len(mv, &ml);
    /* "r:utf-8:euc-jp" — only the part before the first ':' is the access mode;
       the encoding suffix is resolved by the prelude from @__io_modestr. */
    for (uint32_t i = 0; i < ml; i++) if (m[i] == ':') { ml = i; break; }
    if (ml == 0 || ml >= cap) return false;
    memcpy(mode, m, ml); mode[ml] = '\0';
    if (strchr("rwa", mode[0]) == NULL) return false;
    /* 'x' (O_EXCL) only means anything when the open creates the file */
    if (strchr(mode, 'x') != NULL && mode[0] != 'w') return false;
    return true;
}

/* korb_io_mode_arg for an arbitrary object: a String / Integer is used as is,
 * anything else goes through #to_str then #to_int (CRuby's rb_io_extract_modeenc).
 * *mv is updated to the coerced value (the caller may want to record it). */
static RESULT korb_io_mode_coerce(CTX *c, korb_value *slots, korb_value *mv, char *mode, size_t cap) {
#define KORB_IO_BAD_MODE(sl)                                                              \
    (KORB_STRING_P(*mv)                                                                   \
       ? korb_raise(c, (sl), KORB_E_ARGUMENT, 0, "invalid access mode %.*s",               \
                    (int)VAL2STR(*mv)->len, korb_str_ptr(VAL2STR(*mv)))          \
       : korb_raise(c, (sl), KORB_E_ARGUMENT, 0, "invalid access mode"))
    if (UNLIKELY(FIXNUM_P(*mv) || KORB_BIGNUM_P(*mv))) CHECK(korb_mode_int_check(c, slots + 1, *mv));
    if (UNLIKELY(KORB_STRING_P(*mv) && korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(*mv)) && memchr(korb_str_ptr(VAL2STR(*mv)), '\0', VAL2STR(*mv)->len) != NULL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");   /* StringValueCStr */
    if (LIKELY(korb_io_mode_arg(*mv, mode, cap))) return RESULT_OK(KORB_TRUE);
    if (KORB_STRING_P(*mv) || FIXNUM_P(*mv)) return KORB_IO_BAD_MODE(slots);
    if (KORB_OBJECT_P(*mv) || KORB_FLOAT_P(*mv) || KORB_BIGNUM_P(*mv)) {   /* a Float / Bignum mode goes through #to_int like CRuby */
        korb_value recv = *mv;
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (korb_responds_to_coerce_p(c, slots, &recv, to_str)) {
            slots[0] = recv;
            const RESULT r = korb_send(c, slots + 1, to_str, 0, 0);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");   /* nil too (StringValue) */
            *mv = r.value;
            if (KORB_STRING_P(*mv) && korb_io_mode_arg(*mv, mode, cap)) return RESULT_OK(KORB_TRUE);
            return KORB_IO_BAD_MODE(slots + 1);
        }
        recv = *mv;
        const uint32_t to_int = korb_intern_lit(c->vm, "to_int", 6);
        if (korb_responds_to_coerce_p(c, slots, &recv, to_int)) {
            slots[0] = recv;
            const RESULT r = korb_send(c, slots + 1, to_int, 0, 0);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            *mv = r.value;
            if (UNLIKELY(KORB_BIGNUM_P(*mv))) return korb_raise(c, slots + 1, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
            if (FIXNUM_P(*mv) && korb_io_mode_arg(*mv, mode, cap)) return RESULT_OK(KORB_TRUE);
            return KORB_IO_BAD_MODE(slots + 1);
        }
    }
    /* neither a mode string/Integer nor convertible to one */
    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, *mv));
#undef KORB_IO_BAD_MODE
}

/* rb_io_fmode_modestr: "r" "rb" "r+" "w" "wb" "wx" "w+" "a" "ab+" … from a mode string and its rw bits */
static void korb_io_fmode_str(const char *const ms, const int rw, char *const out) {
    const bool app = ms[0] == 'a', bin = strchr(ms, 'b') != NULL, excl = strchr(ms, 'x') != NULL;
    const bool create = ms[0] == 'w' || ms[0] == 'a';
    char *o = out;
    *o++ = app ? 'a' : (rw == 3 ? (create ? 'w' : 'r') : (rw == 1 ? 'r' : 'w'));
    if (bin) *o++ = 'b';
    if (rw == 3) *o++ = '+';
    if (excl && !app && (rw & 2)) *o++ = 'x';
    *o = '\0';
}

/* the rw bits of an IO: its @__io_mode, else (a std stream carries none) what its fd number implies */
static int korb_io_rw_by_fd(CTX *c, const korb_value io, const int fd) {
    const korb_value v = korb_ivar_get(c, io, ID2SYM(korb_io_mode_mid(c)));
    if (FIXNUM_P(v)) return (int)FIX2LONG(v);
    return fd == 0 ? 1 : fd <= 2 ? 2 : 3;
}

/* the mode string of an IO as CRuby prints it (@__io_modestr when set) */
static void korb_io_cur_fmode_str(CTX *c, const korb_value io, const int fd, char *const out) {
    char ms[16] = "";
    const korb_value m = korb_ivar_get(c, io, ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)));
    if (KORB_STRING_P(m)) (void)korb_io_mode_arg(m, ms, sizeof ms);
    korb_io_fmode_str(ms, korb_io_rw_by_fd(c, io, fd), out);
}

static RESULT korb_io_clear_writeconv(CTX *c, korb_value *slots, korb_ref self) {
    static const char *const ivars[] = { "@__wconv", "@__wxconv", "@__wbom" };
    for (size_t i = 0; i < sizeof ivars / sizeof ivars[0]; i++) {
        const korb_value id = ID2SYM(korb_intern_lit(c->vm, ivars[i], (uint32_t)strlen(ivars[i])));
        if (korb_ivar_get(c, KORB_REF_GET(self), id) != KORB_NIL)
            CHECK(korb_ivar_set(c, slots, self, id, KORB_NIL));
    }
    return RESULT_OK(KORB_NIL);
}

/* IO#reopen(path, mode) / IO#reopen(io) — make this stream refer to another
 * file or descriptor, keeping the same IO object identity. */
static RESULT korb_m_io_reopen(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(rep == NULL && korb_io_uninit_p(c, KORB_REF_GET(self))))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "uninitialized stream");
    const bool was_closed = !korb_io_open_p(rep);      /* a path can reopen a closed stream (CRuby) */
    if (rep != NULL) {
        rep->sig_epipe = 0;                             /* CRuby's reopen drops FMODE_SIGNAL_ON_EPIPE */
        rep->slow_fd1 = 0;                              /* same fd number, another file: ask again */
    }
    const uint32_t na_ = KORB_SLICE_LEN(a);
    if (UNLIKELY(na_ < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");
    if (UNLIKELY(na_ > 2 && !KORB_HASH_P(KORB_SLICE_GET(a, na_ - 1))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", na_);
    slots[0] = KORB_SLICE_GET(a, 0);
    /* A non-String, non-IO target is an IO when it answers #to_io (CRuby's
       rb_io_check_io, one-argument form only), else a path via #to_path. */
    if (!KORB_STRING_P(slots[0]) && KORB_OBJECT_P(slots[0]) && korb_io_rep(c, slots[0]) == NULL &&
        !(na_ == 1 && korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "to_io", 5))) &&
        korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "to_path", 7))) {
        const RESULT pr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_path", 7), 0, 0);
        if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
        if (KORB_STRING_P(pr.value)) slots[0] = pr.value;
    }
    /* StringValue last: a #to_str answering nil / a non-String is "can't convert" (cold: only a non-String, non-IO target) */
    if (!KORB_STRING_P(slots[0]) && KORB_OBJECT_P(slots[0]) && korb_io_rep(c, slots[0]) == NULL &&
        !(na_ == 1 && korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "to_io", 5))) &&
        korb_responds_to(c, slots[0], korb_intern_lit(c->vm, "to_str", 6))) {
        const RESULT sr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
        slots[0] = sr.value;
    }
    if (KORB_STRING_P(slots[0])) {
        /* Take the path onto the stack: the flush below can park (and so GC),
           which would move the String's bytes out from under a borrow. */
        uint32_t pl; const char *const pbytes = korb_str_cstr_len(slots[0], &pl);
        char path[4096];
        if (UNLIKELY(pl >= sizeof path)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "path too long");
        memcpy(path, pbytes, pl); path[pl] = '\0';
        /* No mode given → keep the receiver's own mode: reopening a write-only
           IO onto a path must still write (and create), not switch to reading. */
        char mode[16] = "r";
        const korb_value ms_ = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)));
        if (KORB_STRING_P(ms_)) (void)korb_io_mode_arg(ms_, mode, sizeof mode);
        else { const int rw_ = korb_io_rw(c, KORB_REF_GET(self));
               if (rw_ == 2) strcpy(mode, "w"); else if (rw_ == 3) strcpy(mode, "r+"); }
        if (na_ >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL && !KORB_HASH_P(KORB_SLICE_GET(a, 1)) &&
            !korb_io_mode_arg(KORB_SLICE_GET(a, 1), mode, sizeof mode))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode");
        if (rep != NULL && rep->fd >= 0 && rep->fd <= 2 && na_ >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL && !KORB_HASH_P(KORB_SLICE_GET(a, 1))) {
            const int srw = korb_io_rw_by_fd(c, KORB_REF_GET(self), rep->fd), nrw = korb_io_mode_rw(mode);
            if ((srw & nrw) != srw) {   /* CRuby: a std stream cannot lose a direction */
                char from[16], to[16];
                korb_io_cur_fmode_str(c, KORB_REF_GET(self), rep->fd, from);
                korb_io_fmode_str(mode, nrw, to);
                return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "<STD%s> can't change access mode from \"%s\" to \"%s\"",
                                  rep->fd == 0 ? "IN" : rep->fd == 1 ? "OUT" : "ERR", from, to);
            }
        }
        if (rep != NULL && rep->fd >= 0 && rep->fd <= 2 && (korb_io_open_flags(mode) & O_EXCL))   /* CRuby's freopen of a std stream */
            return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "exclusive access mode is not supported");
        if (!was_closed) {
            RESULT err = RESULT_OK(KORB_NIL);
            if (!korb_io_flush_rep_p(c, slots + 1, rep, &err)) {
                if (err.state != KORB_NORMAL) return err;
                return korb_raise_errno(c, slots, errno, "rb_sys_fail_on_write", path);
            }
        }
        /* Re-point the same descriptor at another file, keeping the fd number
           (a reopened $stdout must stay fd 1).  dup2 does that atomically. */
        const int nfd = open(path, korb_io_open_flags(mode), 0666);
        if (nfd < 0) return korb_raise_errno(c, slots, errno, !was_closed && rep->fd <= 2 ? "rb_io_reopen" : "rb_sysopen", path);
        if (was_closed) {
            rep->fd = nfd;                             /* nothing to keep: adopt the new descriptor */
            rep->eof = 0;
        } else {
            if (dup2(nfd, rep->fd) < 0) { const int e = errno; close(nfd); return korb_raise_errno(c, slots, e, "dup2", path); }
            close(nfd);
        }
        korb_io_drop_rbuf(rep);
        CHECK(korb_io_clear_writeconv(c, slots + 1, self));
        rep->univ = korb_mode_univ(mode);
        korb_io_rep_set_path(rep, path);
        if (rep->fd > 2) (void)fcntl(rep->fd, F_SETFD, FD_CLOEXEC);   /* fd 0/1/2 must survive exec: `STDOUT.reopen path` then system() */
        /* the reopened stream takes the new mode's direction: `f.reopen(p, "r")`
           on a write-only IO is readable afterwards */
        CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(korb_io_mode_mid(c)), LONG2FIX(korb_io_mode_rw(mode))));
        if (na_ >= 2 && KORB_STRING_P(KORB_SLICE_GET(a, 1))) slots[1] = KORB_SLICE_GET(a, 1);   /* keeps "r:ext:int" for the prelude */
        else slots[1] = UNWRAP(korb_str_new(c, slots + 1, mode, (uint32_t)strlen(mode)));
        CHECK(korb_ivar_set(c, slots + 2, self, ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)), slots[1]));
        const bool has_opts = na_ >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, na_ - 1));
        if ((na_ >= 2 && !KORB_HASH_P(KORB_SLICE_GET(a, 1))) || has_opts) {   /* a new mode or options: new encodings too (CRuby) */
            static const char *const encs[] = { "@__enc_done", "@__enc", "@__enc2" };
            for (size_t i = 0; i < sizeof encs / sizeof encs[0]; i++)
                CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(korb_intern_lit(c->vm, encs[i], (uint32_t)strlen(encs[i]))), KORB_NIL));
            CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(korb_io_bin_mid(c)), strchr(mode, 'b') ? KORB_TRUE : KORB_FALSE));
            KorbIORep *const rp = korb_io_rep(c, KORB_REF_GET(self));
            if (rp) { rp->enc_idx = rp->benc_idx = -1; rp->wenc_idx = KORB_IO_ENC_UNSET; }
            if (has_opts) {
                slots[1] = KORB_REF_GET(self); slots[2] = KORB_SLICE_GET(a, na_ - 1);
                CHECK(korb_send(c, slots + 3, korb_intern_lit(c->vm, "__apply_open_opts", 17), 0, 1));
            }
        }
        return RESULT_OK(KORB_REF_GET(self));
    }
    /* Not a path: an IO, or anything that converts to one via #to_io.  The
       conversion runs even on a closed receiver — CRuby asks first, then raises. */
    if (!KORB_OBJECT_P(slots[0]) || korb_io_rep(c, slots[0]) == NULL) {
        const uint32_t to_io = korb_intern_lit(c->vm, "to_io", 5);
        char cls[192];                                            /* the class name, captured before dispatch */
        korb_io_class_name(c, slots[0], cls, sizeof cls);
        korb_value recv = slots[0];
        if (UNLIKELY(!(KORB_OBJECT_P(recv) && korb_responds_to_coerce_p(c, slots + 1, &recv, to_io))))
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", cls);
        slots[0] = recv;
        const RESULT cr = korb_send(c, slots + 1, to_io, 0, 0);   /* receiver at slots[0] */
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        slots[0] = cr.value;
        if (UNLIKELY(!KORB_OBJECT_P(slots[0]) || korb_io_rep(c, slots[0]) == NULL))
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into IO (%s#to_io gives %s)",
                              cls, cls, korb_coerce_name(c, slots[0]));
    }
    if (UNLIKELY(was_closed)) return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "closed stream");
    KorbIORep *const other = korb_io_rep(c, slots[0]);
    if (UNLIKELY(!korb_io_open_p(other))) return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "closed stream");
    if (rep == other) return RESULT_OK(KORB_REF_GET(self));
    if (rep->fd >= 0 && rep->fd <= 2) {
        const int orw = korb_io_rw_by_fd(c, slots[0], other->fd);
        if ((rep->fd == 0 && !(orw & 1)) || (rep->fd != 0 && !(orw & 2))) {   /* CRuby: std stream keeps its direction */
            char from[16], to[16];
            korb_io_cur_fmode_str(c, KORB_REF_GET(self), rep->fd, from);
            korb_io_cur_fmode_str(c, slots[0], other->fd, to);
            return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "<STD%s> can't change access mode from \"%s\" to \"%s\"",
                              rep->fd == 0 ? "IN" : rep->fd == 1 ? "OUT" : "ERR", from, to);
        }
    }
    CHECK(korb_io_flush_checked(c, slots + 1, rep, rep));
    const bool other_readable = (korb_io_rw(c, slots[0]) & 1) != 0;
    CHECK(korb_io_flush_checked(c, slots + 1, other, other_readable ? other : rep));
    /* the other stream's *logical* position (fd offset minus its read-ahead) —
       dup2 below shares the offset, so unread buffered bytes must be given back */
    if (rep->rpos < rep->rlen && lseek(rep->fd, -(off_t)(rep->rlen - rep->rpos), SEEK_CUR) >= 0)
        korb_io_drop_rbuf(rep);                          /* io_unread first: the two may share one file offset */
    const uint32_t opend = (other->rlen > other->rpos) ? other->rlen - other->rpos : 0;
    const off_t ooff = opend ? lseek(other->fd, 0, SEEK_CUR) : (off_t)-1;
    if (dup2(other->fd, rep->fd) < 0) return korb_raise_errno(c, slots, errno, "dup2", "");
    if (ooff >= 0 && (off_t)opend <= ooff) (void)lseek(rep->fd, ooff - (off_t)opend, SEEK_SET);
    korb_io_drop_rbuf(rep);
    CHECK(korb_io_clear_writeconv(c, slots + 1, self));
    if (other->path != NULL) korb_io_rep_set_path(rep, other->path);   /* CRuby takes the other's path (a pipe has none: the name stays) */
    rep->sync = other->sync;                             /* CRuby copies the donor's mode, FMODE_SYNC included */
    if (rep->fd > 2) (void)fcntl(rep->fd, F_SETFD, FD_CLOEXEC);   /* non-STDIO only: fd 0/1/2 must survive exec */
    /* The receiver takes on the other stream's mode and path, so a read after
     * `w.reopen(r)` works and #path reports the new file. */
    {
        const uint32_t mode_mid = korb_io_mode_mid(c);
        const korb_value orw = korb_ivar_get(c, slots[0], ID2SYM(mode_mid));   /* a Fixnum; the Strings below are read at their store */
        if (orw != KORB_NIL) CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(mode_mid), orw));
        else {                                          /* std streams carry no ivar: ask the fd */
            const int fl = fcntl(rep->fd, F_GETFL);
            const int acc = (fl < 0) ? O_RDONLY : (fl & O_ACCMODE);
            CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(mode_mid),
                                LONG2FIX(acc == O_WRONLY ? 2 : acc == O_RDWR ? 3 : 1)));
        }
        slots[1] = korb_ivar_get(c, slots[0], ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)));
        if (slots[1] != KORB_NIL) CHECK(korb_ivar_set(c, slots + 2, self, ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)), slots[1]));
        slots[1] = korb_ivar_get(c, slots[0], ID2SYM(korb_intern_lit(c->vm, "@__io_path", 10)));
        if (slots[1] != KORB_NIL) CHECK(korb_ivar_set(c, slots + 2, self, ID2SYM(korb_intern_lit(c->vm, "@__io_path", 10)), slots[1]));
        CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(korb_io_bin_mid(c)), korb_io_is_binary(c, slots[0]) ? KORB_TRUE : KORB_FALSE));
        {   /* the other stream's encodings come along (CRuby copies fptr->encs) */
            static const char *const encs[] = { "@__enc_done", "@__enc", "@__enc2" };
            for (size_t i = 0; i < sizeof encs / sizeof encs[0]; i++) {
                const korb_value ek = ID2SYM(korb_intern_lit(c->vm, encs[i], (uint32_t)strlen(encs[i])));
                slots[1] = korb_ivar_get(c, slots[0], ek);
                CHECK(korb_ivar_set(c, slots + 2, self, ek, slots[1]));
            }
            KorbIORep *const erp = korb_io_rep(c, KORB_REF_GET(self));
            if (erp) { erp->enc_idx = erp->benc_idx = -1; erp->wenc_idx = KORB_IO_ENC_UNSET; korb_io_rconv_free(erp); }
        }
    }
    /* CRuby retags the receiver with the donor's class (File.open(..).reopen(io) is an IO) */
    if (KORB_OBJECT_P(KORB_REF_GET(self))) {
        const korb_value ocls = korb_class_obj_of(c, slots[0]);
        KorbObject *const so = VAL2OBJ(KORB_REF_GET(self));
        if (KORB_CLASS_P(ocls) && so->klass != ocls)
            ARO_STORE(c, so, (korb_value *)(uintptr_t)&so->klass, ocls);
        /* RBASIC_SET_CLASS: a singleton class the receiver had goes away with the old class */
        if (KORB_CLASS_P(ocls) && (so->head.flags & KORB_FL_HAS_KLASS))
            korb_klass_override_set(c, KORB_REF_GET(self), ocls);
    }
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_io_dup(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
/* IO#clone(freeze: nil) — the dup below, frozen like the receiver unless freeze: says otherwise */
static RESULT korb_m_io_clone(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    korb_value fz = KORB_NIL;
    if (n == 1 && KORB_HASH_P(KORB_SLICE_GET(a, 0))) {
        const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, 0));
        const int32_t fi = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "freeze", 6)));
        if (fi >= 0) fz = korb_hash_pairs(h)[2 * fi + 1];
    } else if (n != 0) {
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", n);
    }
    if (fz != KORB_NIL && fz != KORB_TRUE && fz != KORB_FALSE)
        return korb_raise_bad_freeze(c, slots, fz);
    const bool freeze = fz == KORB_NIL ? (((const AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags & KORB_FL_FROZEN) != 0
                                       : fz == KORB_TRUE;
    slots[0] = UNWRAP(korb_m_io_dup(c, slots + 1, self, KORB_SLICE_MAKE(NULL, 0)));
    if (freeze) ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_FROZEN;
    return RESULT_OK(slots[0]);
}
/* IO#dup / IO#clone — a genuine descriptor dup (dup(2)), not just a copy of the
 * wrapper object: mspec's output_to_fd saves a stream this way and restores it
 * with #reopen, which only works if the saved IO owns its own fd. */
static RESULT korb_m_io_dup(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    (void)korb_io_flush_rep(rep);
    /* Take the access mode from the descriptor itself: the std streams are built
       without the rw ivar. */
    const int fl = fcntl(rep->fd, F_GETFL);
    const int acc = (fl < 0) ? O_RDONLY : (fl & O_ACCMODE);
    const int rw = acc == O_WRONLY ? 2 : acc == O_RDWR ? 3 : 1;
    const int fd = dup(rep->fd);
    if (fd < 0) return korb_raise_errno(c, slots, errno, "dup", "");
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    const bool bin = korb_io_is_binary(c, KORB_REF_GET(self));
    const uint8_t univ = rep->univ;
    slots[0] = UNWRAP(korb_io_make(c, slots, korb_class_obj_of(c, KORB_REF_GET(self)), fd, rw));
    korb_io_rep(c, slots[0])->univ = univ;
    korb_io_rep(c, slots[0])->noseek = korb_io_rep(c, KORB_REF_GET(self))->noseek;
    korb_io_rep(c, slots[0])->popen_duplex = korb_io_rep(c, KORB_REF_GET(self))->popen_duplex;   /* re-read: the make may move reps */
    {   /* the user's ivars too (an IO is a plain object with shapes); its own fp / mode ivars stay the copy's */
        const bool obj = KORB_OBJECT_P(KORB_REF_GET(self));
        const uint32_t sid0 = obj ? VAL2OBJ(KORB_REF_GET(self))->shape_id : 0;
        const uint32_t nv = obj ? c->vm->shapes[sid0].ivar_count : 0;
        uint32_t *const syms = nv ? (uint32_t *)malloc((size_t)nv * sizeof(uint32_t)) : NULL;   /* libc: stable across GC */
        if (UNLIKELY(nv && !syms)) return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "out of memory");
        for (uint32_t sid = sid0; sid; ) { const struct korb_shape *sh = &c->vm->shapes[sid]; if (sh->ivar_count >= 1 && sh->ivar_count <= nv) syms[sh->ivar_count - 1] = sh->edge_sym; sid = sh->parent; }
        const uint32_t fp_id = korb_io_fp_mid(c), mode_id = korb_io_mode_mid(c);
        for (uint32_t i = 0; i < nv; i++) {
            const char *const nm = korb_sym_name(c->vm, syms[i]);   /* the internal @__io_* ivars: only the list below is copied (a dup is autoclose again) */
            if (syms[i] == fp_id || syms[i] == mode_id || strncmp(nm, "@__", 3) == 0 || strncmp(nm, "__", 2) == 0 || strcmp(nm, "@autoclose") == 0) continue;
            slots[1] = korb_obj_iv(VAL2OBJ(KORB_REF_GET(self)))[i];   /* re-read self (ivar_set GCs) */
            const RESULT ir = korb_ivar_set(c, slots + 2, KORB_REF_AT(&slots[0]), ID2SYM(syms[i]), slots[1]);
            if (UNLIKELY(ir.state != KORB_NORMAL)) { free(syms); return ir; }
        }
        free(syms);
    }
    /* the copy keeps the original byte semantics and name (CRuby copies the fptr) */
    if (bin) CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(korb_io_bin_mid(c)), KORB_TRUE));
    static const char *const copied[] = { "@__io_path", "@__io_timeout", "@__io_modestr", "@__enc", "@__enc2", "@__enc_done",
                                          "@__ecopts", "@__ext_enc0", "@__int_enc0", "@__nl" };
    for (size_t i = 0; i < sizeof copied / sizeof copied[0]; i++) {
        const uint32_t id = korb_intern_lit(c->vm, copied[i], (uint32_t)strlen(copied[i]));
        const korb_value v = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(id));
        if (v != KORB_NIL) { slots[1] = v; CHECK(korb_ivar_set(c, slots + 2, KORB_REF_AT(&slots[0]), ID2SYM(id), slots[1])); }
    }
    return RESULT_OK(slots[0]);
}

/* Put the unread part of a universal-newline chunk back in its raw form: replay the conversion over the saved
 * raw bytes up to what was read (CRuby's binmode leaves the rest of the read buffer unconverted). */
static void korb_io_unconvert_rest(KorbIORep *const rep) {
    uint32_t i;
    if (rep->rpos >= rep->cvt || !korb_io_univ_raw_used(rep, &i)) return;
    const uint32_t raw_rest = rep->uraw_len - i, tail = rep->rlen - rep->cvt;   /* tail: bytes past cvt are raw already */
    char *const nb = malloc((size_t)raw_rest + tail + 1);
    if (!nb) return;
    memcpy(nb, rep->uraw + i, raw_rest);
    memcpy(nb + raw_rest, rep->rbuf + rep->cvt, tail);
    if (raw_rest + tail > rep->rcapa) {
        char *const g = realloc(rep->rbuf, (size_t)raw_rest + tail);
        if (!g) { free(nb); return; }
        rep->rbuf = g; rep->rcapa = raw_rest + tail;
    }
    memcpy(rep->rbuf, nb, (size_t)raw_rest + tail);
    free(nb);
    rep->rpos = 0; rep->rlen = raw_rest + tail; rep->cvt = 0;
    rep->uraw_len = rep->uraw_out = 0; rep->nl_skip = 0; rep->ugend = rep->ugorig = 0;
}
/* IO#binmode — switch to byte semantics (reads produce ASCII-8BIT). */
static RESULT korb_m_io_binmode(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (!korb_io_open_p(korb_io_rep(c, KORB_REF_GET(self))))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_io_bin_mid(c)), KORB_TRUE));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep->univ) korb_io_unconvert_rest(rep);           /* the read-ahead not read yet is handed out raw from now on */
    rep->univ = 0;                                         /* binmode ends newline conversion */
    return RESULT_OK(KORB_REF_GET(self));
}
/* IO#__io_set_univ(bool) — the prelude's newline:/universal_newline:/textmode: rule */
/* IO#__io_set_xml(bool) — the open options had xml: (prelude's __record_ecopts) */
static RESULT korb_m_io_set_xml(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep != NULL) rep->xml = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) ? 1 : 0;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_io_set_univ(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (rep != NULL) rep->univ = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) && (korb_io_rw(c, KORB_REF_GET(self)) & 1) ? 1 : 0;
    return RESULT_OK(KORB_NIL);
}

/* IO#ungetc / IO#ungetbyte — push one byte back onto the read buffer. */
static RESULT korb_m_io_ungetc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(!korb_io_open_p(korb_io_rep(c, KORB_REF_GET(self))))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_READ(c, slots, self);
    slots[0] = KORB_SLICE_GET(a, 0);                    /* the converter goes up before the push-back (it is text) */
    (void)korb_io_read_enc(c, slots + 1, self, korb_io_rep(c, KORB_REF_GET(self)));
    a = KORB_SLICE_MAKE(&slots[0], 1);
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    const korb_value v = KORB_SLICE_GET(a, 0);
    if (KORB_INTEGER_P(v)) {                          /* rb_enc_uint_chr */
        unsigned int u;
        CHECK(korb_num2uint(c, slots, v, &u));
        const uint32_t be = u > 0x7f ? korb_io_byte_enc(c, slots + 1, self, rep) : KORB_ENC_UTF8;
        KorbIORep *const rp = korb_io_rep(c, KORB_REF_GET(self));   /* the encoding lookup may dispatch */
        char b[8]; uint32_t bn = 1;
        /* rb_enc_uint_chr: Onigmo's code_to_mbclen decides between the two messages */
        const bool sb = be != KORB_ENC_UTF8 && KORB_ENC_SB(c->vm, be);
        if ((be == KORB_ENC_UTF8 && (u >= 0xfffffffeu || (u >= 0xd800 && u <= 0xdfff))) || (sb && u > 0xff))
            return korb_raise(c, slots, KORB_E_RANGE, 0, "invalid codepoint 0x%X in %s", (unsigned)u, korb_enc_name_of(c->vm, be));
        if (be == KORB_ENC_UTF8 && u > 0x10ffff) return korb_raise(c, slots, KORB_E_RANGE, 0, "%u out of char range", (unsigned)u);
        if (be == KORB_ENC_UTF8 && u > 0x7f) bn = korb_utf8_encode(u, b);
        else if (u > 0xff && !sb) {   /* a multibyte character of the stream's encoding: Integer#chr */
            slots[1] = slots[0];
            const char *const en = korb_enc_name_of(c->vm, be);
            slots[2] = UNWRAP(korb_str_new(c, slots + 3, en, (uint32_t)strlen(en)));
            const korb_value ch = UNWRAP(korb_send(c, slots + 3, korb_intern_lit(c->vm, "chr", 3), 0, 1));
            if (!KORB_STRING_P(ch) || VAL2STR(ch)->len > sizeof b) return korb_raise(c, slots, KORB_E_RANGE, 0, "%u out of char range", u);
            bn = VAL2STR(ch)->len; memcpy(b, korb_str_ptr(VAL2STR(ch)), bn);
        }
        else b[0] = (char)(u & 0xff);
        KorbIORep *const rp2 = korb_io_rep(c, KORB_REF_GET(self));
        if (!korb_io_unget_user(rp2 ? rp2 : rp, b, bn)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "ungetbyte failed");
    } else if (KORB_STRING_P(v)) {
        uint32_t n; const char *const p = korb_str_cstr_len(v, &n);
        if (n == 0) return RESULT_OK(KORB_NIL);
        /* the whole run goes back — the pushback buffer is ours, so unlike a
           FILE* this is not limited to a single byte */
        if (!korb_io_unget_user(rep, p, n)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "ungetbyte failed");
    } else {                                          /* anything else: #to_str, else TypeError (nil included) */
        const char *const cls = korb_coerce_name(c, v);   /* capture before the dispatch can move v */
        slots[0] = v;
        const RESULT cr = korb_coerce_to_str(c, slots + 1, &slots[0]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", cls);
        uint32_t n; const char *const p = korb_str_cstr_len(slots[0], &n);
        if (n == 0) return RESULT_OK(KORB_NIL);
        if (!korb_io_unget_user(korb_io_rep(c, KORB_REF_GET(self)), p, n))   /* re-fetch: the dispatch may have GC'd */
            return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "ungetbyte failed");
    }
    return RESULT_OK(KORB_NIL);
}

/* IO#ungetbyte — bytes, not characters: nil is a no-op and an Integer is taken
 * modulo 256 (so, unlike #ungetc, it never raises TypeError/RangeError). */
static RESULT korb_m_io_ungetbyte(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_READ(c, slots, self);
    const korb_value v = KORB_SLICE_GET(a, 0);
    if (v == KORB_NIL) return RESULT_OK(KORB_NIL);
    if (KORB_INTEGER_P(v)) {
        korb_sword_t b;
        if (FIXNUM_P(v)) b = FIX2LONG(v);
        else {                                        /* a bignum: only the low byte matters */
            slots[0] = v; slots[1] = LONG2FIX(0xff);
            const RESULT r = korb_send(c, slots + 2, korb_intern_lit(c->vm, "&", 1), 0, 1);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            b = FIXNUM_P(r.value) ? FIX2LONG(r.value) : 0;
        }
        const char ch = (char)(b & 0xff);
        if (!korb_io_unget_user(korb_io_rep(c, KORB_REF_GET(self)), &ch, 1))
            return korb_raise(c, slots, KORB_E_IOERROR, 0, "ungetbyte failed");
        return RESULT_OK(KORB_NIL);
    }
    return korb_m_io_ungetc(c, slots, self, a);       /* String / #to_str */
}

/* IO#syswrite / IO#sysread — unbuffered write(2)/read(2) on the descriptor. */
static RESULT korb_m_io_syswrite(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_WRITE(c, slots, self);
    slots[0] = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(slots[0])) {                       /* #to_s first (may GC) */
        const RESULT r = korb_io_obj_as_string(c, slots);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;
    }
    if (rep->wlen > 0) CHECK(korb_warn_caller_r(c, slots + 1, a.p + KORB_FLINK_OFF, "syswrite for buffered IO"));   /* CRuby warns, then flushes */
    (void)korb_io_flush_rep(rep);
    ssize_t w;
    for (;;) {
        uint32_t n; const char *const p = korb_str_cstr_len(slots[0], &n);   /* re-derive after any park */
        w = write(rep->fd, p, n);
        if (w >= 0) break;
        if (errno == EINTR) continue;
        if (korb_io_would_block(errno) && rep->nonblk) {
            const RESULT pr = korb_io_park(c, slots + 1, rep, POLLOUT);
            if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
            continue;
        }
        return korb_raise_write_errno_f(c, slots, rep, errno, "rb_io_syswrite");
    }
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}
static RESULT korb_io_into_buf(CTX *c, korb_value *slots);   /* below */
static RESULT korb_m_io_sysread(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    /* sysread bypasses the buffer, so unread buffered bytes would be skipped —
     * CRuby refuses rather than silently losing them */
    if (UNLIKELY(rep->rpos < rep->rlen))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "sysread for buffered IO");
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", KORB_SLICE_LEN(a));
    if (UNLIKELY(KORB_SLICE_GET(a, 0) == KORB_NIL))   /* the length is required (CRuby) */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of nil into Integer");
    korb_sword_t want;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &want));
    if (want < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length %ld given", (long)want);
    CHECK(korb_io_len_huge(c, slots, want, KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL));
    if (want == 0) {                          /* a zero-length sysread reads nothing; 4.1 empties a given buffer */
        if (KORB_SLICE_LEN(a) < 2 || KORB_SLICE_GET(a, 1) == KORB_NIL) return korb_str_new(c, slots, "", 0);
        slots[0] = UNWRAP(korb_str_new(c, slots, "", 0));
        slots[1] = KORB_SLICE_GET(a, 1);
        return korb_io_into_buf(c, slots);
    }
    slots[0] = (korb_value)korb_str_alloc(c, slots, (uint32_t)want);
    CHECK(korb_io_fifo_wait(c, slots + 1, rep));
    if (UNLIKELY(!rep->nonblk)) {   /* a pipe / socket: park until readable (a close from another thread surfaces as IOError) */
        size_t wl = (size_t)want;
        CHECK(korb_io_slow_wait(c, slots + 1, rep, &wl));
    }
    ssize_t r;
    for (;;) {
        /* re-derive each round: the park below may GC and move the String.
           read(2) itself allocates nothing, so the borrow is safe up to it. */
        KorbString *const sb = VAL2STR(slots[0]);
        r = read(rep->fd, korb_str_ptr_w(sb), (size_t)want);
        if (r < 0 && KORB_IO_DUPLEX_EOF(rep)) r = 0;
        if (r >= 0) break;
        if (errno == EINTR) continue;
        /* sysread blocks in CRuby; on a descriptor koruby made non-blocking we
           reproduce that by parking rather than surfacing EAGAIN. */
        if (korb_io_would_block(errno) && rep->nonblk) {
            const korb_value bufv = KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL;
            const bool locked = korb_io_buf_lock(bufv);
            const RESULT pr = korb_io_park(c, slots + 1, rep, POLLIN);
            korb_io_buf_unlock(KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL, locked);   /* re-read: the park may move it */
            if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
            if (UNLIKELY(!korb_io_open_p(rep)))   /* closed by another green thread */
                return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "stream closed in another thread");
            continue;
        }
        if (errno == EBADF && !(korb_io_rw(c, KORB_REF_GET(self)) & 1))   /* a write-only IO (CRuby checks up front) */
            return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "not opened for reading");
        return korb_raise_errno(c, slots + 1, errno, korb_io_rep(c, KORB_REF_GET(self))->path ? "rb_io_sysread" : NULL, korb_io_rep(c, KORB_REF_GET(self))->path);
    }
    if (r == 0 && want > 0) {                 /* EOF: the caller's buffer is emptied first (CRuby) */
        if (KORB_SLICE_LEN(a) >= 2) korb_io_clear_buf(KORB_SLICE_GET(a, 1));
        return korb_io_raise_eof(c, slots + 1);
    }
    KorbString *const s = VAL2STR(slots[0]);
    korb_str_set_len(s, (uint32_t)r);
    korb_str_ptr_w(s)[r] = '\0';
    KORB_STR_ENC_SET(slots[0], KORB_ENC_BINARY);
    if (KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL) {   /* sysread(n, buf) fills and returns buf */
        korb_value bv = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(!KORB_STRING_P(bv))) {                              /* #to_str coercion */
            if (!korb_responds_to_coerce_p(c, slots + 1, &bv, korb_intern_lit(c->vm, "to_str", 6)))
                return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, bv));
            slots[1] = bv;
            RESULT br = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(br.state != KORB_NORMAL)) return br;
            if (UNLIKELY(!KORB_STRING_P(br.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], br.value, "String", "to_str");
            bv = br.value;
        }
        slots[1] = bv;
        korb_ref bref = KORB_REF_AT(&slots[1]);
        KORB_CHECK_FROZEN(c, slots + 2, KORB_REF_GET(bref));
        KorbString *const dst = korb_str_ensure(c, slots + 2, bref, (uint32_t)r);   /* may move slots[0] */
        memcpy(korb_str_ptr_w(dst), korb_str_ptr(VAL2STR(slots[0])), (size_t)r);
        korb_str_set_len(dst, (uint32_t)r); korb_str_ptr_w(dst)[r] = '\0';   /* the buffer keeps its encoding (CRuby) */
        return RESULT_OK(KORB_REF_GET(bref));
    }
    return RESULT_OK(slots[0]);
}

/* IO#__init_fd(fd, mode) — wire an already-allocated IO (or subclass) to a
 * descriptor.  IO.new is a C singleton, so a subclass that needs a real
 * #initialize (the socket classes) allocates and calls this instead. */
static RESULT korb_m_io_init_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");
    korb_sword_t fdv;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &fdv));
    const int fd = (int)fdv;
    char mode[16] = "r";
    if (KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL &&
        !korb_io_mode_arg(KORB_SLICE_GET(a, 1), mode, sizeof mode))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode");
    if (fcntl(fd, F_GETFD) < 0) return korb_raise_errno(c, slots, errno, "", "");
    const uint32_t idx = korb_io_register(c->vm, fd, false);
    c->vm->io_reps[idx]->noseek = 1; /* BasicSocket starts in FMODE_DUPLEX. */
    /* A socket is the case where blocking really costs: it can stay unreadable
       for as long as the peer likes.  Detect it from the descriptor rather than
       from the class, so IO.new(socket_fd) benefits too. */
    { int sty; socklen_t stl = sizeof sty;
      if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &sty, &stl) == 0) {
          korb_io_set_nonblock(c->vm->io_reps[idx]);
          c->vm->io_reps[idx]->sync = 1;   /* BasicSocket is sync in CRuby: a buffered
                                              write the peer never sees is a deadlock */
      } }
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_io_fp_mid(c)), LONG2FIX((korb_sword_t)idx)));
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_io_mode_mid(c)), LONG2FIX(korb_io_mode_rw(mode))));
    korb_io_own(c->vm, idx, KORB_REF_GET(self));
    if (strchr(mode, 'b'))
        CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_io_bin_mid(c)), KORB_TRUE));
    return RESULT_OK(KORB_REF_GET(self));
}

/* IO#pid — the child's pid for a popen'd stream, else nil. */
static RESULT korb_m_io_pid(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_IO_NEED_OPEN(c, slots, self);
    return RESULT_OK(korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_intern_lit(c->vm, "@__io_pid", 9))));
}

static RESULT korb_m_io_close_on_exec_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    const int fl = fcntl(korb_io_fd(c, KORB_REF_GET(self)), F_GETFD);
    if (fl < 0) return korb_raise_errno(c, slots, errno, "fcntl", "");
    return RESULT_OK((fl & FD_CLOEXEC) ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_io_close_on_exec_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    const int fd = rep->fd;
    int fl = fcntl(fd, F_GETFD);
    if (fl < 0) return korb_raise_errno(c, slots, errno, "fcntl", "");
    if (KORB_TRUTHY(KORB_SLICE_GET(a, 0))) fl |= FD_CLOEXEC; else fl &= ~FD_CLOEXEC;
    if (fcntl(fd, F_SETFD, fl) < 0) return korb_raise_errno(c, slots, errno, "fcntl", "");
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

/* Encoding.default_external / default_internal are captured when the stream is
 * created: changing them afterwards must not affect an already-open IO (the
 * prelude resolves the pair from these). */
static RESULT korb_io_capture_default_internal(CTX *c, korb_value *slots, korb_ref io) {
    /* the pair is read from the VM, not through Encoding.default_internal / default_external: CRuby never calls a user's override of them */
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
    if (!KORB_CLASS_P(slots[0])) return RESULT_OK(KORB_NIL);
    for (int k = 0; k < 2; k++) {
        const uint32_t ix = k == 0 ? c->vm->enc_internal : c->vm->enc_external;
        slots[1] = KORB_NIL;
        if (ix != UINT32_MAX) {
            const char *const nm = korb_enc_name_of(c->vm, ix);
            slots[2] = slots[0];
            slots[3] = UNWRAP(korb_str_new(c, slots + 3, nm, (uint32_t)strlen(nm)));
            const RESULT fr = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "find", 4), 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            slots[1] = fr.value;
        }
        CHECK(korb_ivar_set(c, slots + 4, io, ID2SYM(korb_intern_lit(c->vm, k == 0 ? "@__int_enc0" : "@__ext_enc0", 11)), slots[1]));
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
    }
    return RESULT_OK(KORB_NIL);
}

/* Hand back up to `want` bytes already sitting in the read buffer as a String,
 * optionally replacing the caller's buffer.  Assumes the buffer is non-empty. */
static RESULT korb_io_take_buffered(CTX *c, korb_value *slots, KorbIORep *const rep,
                                    uint32_t want, korb_value bufv) {
    const uint32_t avail = rep->rlen - rep->rpos;
    const uint32_t take = want < avail ? want : avail;
    slots[1] = bufv;                                     /* park: the alloc below moves it */
    const RESULT sr = korb_str_new(c, slots + 2, rep->rbuf + rep->rpos, take);   /* copies before any GC */
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    rep->rpos += take;
    KORB_STR_ENC_SET(sr.value, KORB_ENC_BINARY);
    if (slots[1] == KORB_NIL) return sr;
    if (UNLIKELY(!KORB_STRING_P(slots[1]))) return korb_raise_no_conv(c, slots + 2, slots[1], "String");
    slots[0] = sr.value;
    return korb_io_fill_buf(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(&slots[0], 1));
}

/* IO#readpartial(maxlen[, buf]) — at least one byte, but only what is already
 * there: buffered bytes win, otherwise one read(2) (parking rather than
 * stalling on a stream koruby made non-blocking).  EOF raises EOFError. */
static RESULT korb_m_io_readpartial(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);    /* no keywords: `exception: false` is one more positional */
    if (UNLIKELY(KORB_SLICE_LEN(a) == 2 && KORB_HASH_P(KORB_SLICE_GET(a, 1))))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Hash into String");
    korb_sword_t want;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &want));
    rep = korb_io_rep(c, KORB_REF_GET(self));                    /* #to_int may have GC'd */
    if (UNLIKELY(rep->rconv != NULL) && !korb_io_rconv_bytes(rep))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "byte oriented read for character buffered IO");
    if (UNLIKELY(want < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length %ld given", (long)want);
    CHECK(korb_io_len_huge(c, slots, want, KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL));
    slots[0] = KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL;   /* park the buffer argument */
    if (want == 0) {
        if (slots[0] == KORB_NIL) return korb_str_new(c, slots + 1, "", 0);
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, "", 0));
        return korb_io_fill_buf(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1));
    }
    if (UNLIKELY(KORB_STRING_P(slots[0]) && (((const AroObjectHeader *)(uintptr_t)slots[0])->flags & KORB_FL_FROZEN)))
        KORB_CHECK_FROZEN(c, slots + 1, slots[0]);
    const bool locked = rep->rpos >= rep->rlen && korb_io_buf_lock(slots[0]);   /* only a read that may park */
    RESULT err = RESULT_OK(KORB_NIL);
    const uint32_t avail = korb_io_fill_fn(c, slots + 1, rep, &err, "io_getpartial");   /* may park → may GC */
    korb_io_buf_unlock(slots[0], locked);
    korb_io_clear_buf(slots[0]);                                  /* CRuby empties it before the read can fail */
    if (UNLIKELY(err.state != KORB_NORMAL)) return err;
    rep = korb_io_rep(c, KORB_REF_GET(self));                    /* re-fetch after a possible GC */
    if (avail == 0) return korb_io_raise_eof(c, slots + 1);
    return korb_io_take_buffered(c, slots + 1, rep, (uint32_t)want, slots[0]);
}

/* Raise IO::EAGAINWaitReadable / ::EAGAINWaitWritable (both are Errno::EAGAIN
 * subclasses that include IO::WaitReadable / IO::WaitWritable). */
static RESULT korb_io_raise_wait(CTX *c, korb_value *slots, bool readable) {
    const char *const nm = readable ? "EAGAINWaitReadable" : "EAGAINWaitWritable";
    const uint32_t sym = korb_intern(c->vm, nm, (uint32_t)strlen(nm));
    const korb_value iocls = korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2));
    korb_value cls = KORB_NIL;
    if (KORB_CLASS_P(iocls)) {
        const uint32_t ci = korb_const_index_owned(c->vm, sym, iocls);
        if (ci != UINT32_MAX) cls = c->vm->const_vals[ci];
    }
    if (!KORB_CLASS_P(cls)) cls = korb_const_get(c->vm, sym);   /* flat namespace fallback */
    if (!KORB_CLASS_P(cls)) return korb_raise_errno(c, slots, EAGAIN, readable ? "read" : "write", "");
    slots[0] = cls;
    RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, readable ? "Resource temporarily unavailable - read would block" : "Resource temporarily unavailable - write would block");
    if (KORB_CLASS_P(slots[0]) && KORB_EXC_P(r.value))
        korb_exc_class_set(c, VAL2EXC(r.value), slots[0]);
    return r;
}

/* The `exception:` option of the *_nonblock methods.  It is strictly a boolean;
 * CRuby refuses anything else rather than taking its truthiness. */
static RESULT korb_io_exception_opt(CTX *c, korb_value *slots, korb_value h, bool *exc) {
    const int32_t hx = korb_hash_find(VAL2HASH(h), ID2SYM(korb_intern_lit(c->vm, "exception", 9)));
    if (hx < 0) return RESULT_OK(KORB_NIL);
    const korb_value v = korb_hash_pairs(VAL2HASH(h))[2 * hx + 1];
    if (UNLIKELY(v != KORB_TRUE && v != KORB_FALSE)) {
        char *ib = NULL; size_t il = 0;
        FILE *const ms = open_memstream(&ib, &il);
        if (ms) { korb_fprint_inspect_s(c, slots, ms, v); fclose(ms); }
        const RESULT er = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true or false as exception: %s", ib ? ib : "");
        free(ib);
        return er;
    }
    *exc = v == KORB_TRUE;
    return RESULT_OK(KORB_NIL);
}
/* IO#__flock_nb(op) → 0, or false when the lock is held elsewhere.  Always
 * LOCK_NB: the blocking form is a retry loop in the prelude (File#flock), so
 * the scheduler keeps running. */
static RESULT korb_m_io_flock_nb(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    korb_sword_t op;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &op));
    if (flock(rep->fd, (int)op | LOCK_NB) == 0) return RESULT_OK(LONG2FIX(0));
    if (errno == EWOULDBLOCK || errno == EAGAIN) return RESULT_OK(KORB_FALSE);
    return korb_raise_errno(c, slots, errno, "flock", "");
}

/* IO#read_nonblock(maxlen[, buf][, exception: true]) — never parks: EAGAIN
 * surfaces as IO::EAGAINWaitReadable (or :wait_readable). */
static RESULT korb_m_io_read_nonblock(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");
    {   /* the positionals: all but a trailing keyword Hash */
        const uint32_t n = KORB_SLICE_LEN(a);
        const uint32_t np = (n > 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) ? n - 1 : n;
        if (UNLIKELY(np > 2)) return korb_raise_argc(c, slots, np, 1, 2);
    }
    korb_sword_t want;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &want));
    rep = korb_io_rep(c, KORB_REF_GET(self));                    /* #to_int may have GC'd */
    if (UNLIKELY(rep->rconv != NULL) && !korb_io_rconv_bytes(rep))
        return korb_raise(c, slots, KORB_E_IOERROR, 0, "byte oriented read for character buffered IO");
    if (UNLIKELY(want < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length %ld given", (long)want);
    CHECK(korb_io_len_huge(c, slots, want, KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL));
    bool exc = true;
    slots[0] = KORB_NIL;                       /* park the buffer argument: every alloc below moves it */
    for (uint32_t i = 1; i < KORB_SLICE_LEN(a); i++) {
        const korb_value v = KORB_SLICE_GET(a, i);
        if (KORB_HASH_P(v)) CHECK(korb_io_exception_opt(c, slots + 1, v, &exc));
        else slots[0] = v;
    }
    if (UNLIKELY(slots[0] != KORB_NIL && !KORB_STRING_P(slots[0])))
        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, slots[0]));
    if (want == 0) {
        korb_io_clear_buf(slots[0]);
        return slots[0] == KORB_NIL ? korb_str_new(c, slots + 1, "", 0) : RESULT_OK(slots[0]);
    }
    if (rep->rpos < rep->rlen) return korb_io_take_buffered(c, slots + 1, rep, (uint32_t)want, slots[0]);
    if (rep->eof) {
        korb_io_clear_buf(slots[0]);                              /* emptied at EOF and on errors, kept while it would block (CRuby) */
        if (!exc) return RESULT_OK(KORB_NIL);
        return korb_io_raise_eof(c, slots + 1);
    }
    char stackbuf[8192];
    char *const heap = (size_t)want > sizeof stackbuf ? malloc((size_t)want) : NULL;   /* CRuby reads up to maxlen at once */
    char *const buf = heap ? heap : stackbuf;
    const size_t cap = heap ? (size_t)want : ((size_t)want < sizeof stackbuf ? (size_t)want : sizeof stackbuf);
    if (!rep->nonblk) korb_io_set_nonblock(rep);      /* CRuby's read_nonblock puts the fd in O_NONBLOCK for good */
    ssize_t n;
    do { n = read(rep->fd, buf, cap); } while (n < 0 && errno == EINTR);
    if (n < 0 && KORB_IO_DUPLEX_EOF(rep)) n = 0;
    const int e = errno;
    if (n <= 0) free(heap);
    if (n < 0) {
        if (korb_io_would_block(e))
            return exc ? korb_io_raise_wait(c, slots + 1, true)
                       : RESULT_OK(ID2SYM(korb_intern_lit(c->vm, "wait_readable", 13)));
        korb_io_clear_buf(slots[0]);
        if (e == EBADF) KORB_IO_NEED_READ(c, slots + 1, self);   /* a write-only File: IOError, not EBADF (CRuby) */
        return korb_raise_errno(c, slots + 1, e, "io_getpartial", rep->path ? rep->path : "");
    }
    if (n == 0) {
        rep->eof = 1;
        korb_io_clear_buf(slots[0]);
        if (!exc) return RESULT_OK(KORB_NIL);
        return korb_io_raise_eof(c, slots + 1);
    }
    const RESULT sr = korb_str_new(c, slots + 1, buf, (uint32_t)n);
    free(heap);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    KORB_STR_ENC_SET(sr.value, KORB_ENC_BINARY);
    if (slots[0] == KORB_NIL) return sr;
    if (UNLIKELY(!KORB_STRING_P(slots[0]))) return korb_raise_no_conv(c, slots + 1, slots[0], "String");
    slots[1] = sr.value;
    return korb_io_fill_buf(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1));
}

/* IO#write_nonblock(string[, exception: true]) */
static RESULT korb_m_io_write_nonblock(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1)");
    {   /* the positionals: all but a trailing keyword Hash */
        const uint32_t n = KORB_SLICE_LEN(a);
        const korb_value last = KORB_SLICE_GET(a, n - 1);
        const uint32_t np = (n > 1 && KORB_HASH_P(last)) ? n - 1 : n;
        if (UNLIKELY(np > 1)) return korb_raise_argc(c, slots, np, 1, 1);
    }
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_WRITE(c, slots, self);
    bool exc = true;
    slots[0] = KORB_SLICE_GET(a, 0);
    for (uint32_t i = 1; i < KORB_SLICE_LEN(a); i++) {
        const korb_value v = KORB_SLICE_GET(a, i);
        if (KORB_HASH_P(v)) CHECK(korb_io_exception_opt(c, slots + 1, v, &exc));
    }
    if (!KORB_STRING_P(slots[0])) {
        const RESULT sr = korb_io_obj_as_string(c, slots);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        slots[0] = sr.value;
    }
    korb_io_flush_rep(rep);                         /* keep ordering with buffered writes */
    if (!rep->nonblk) korb_io_set_nonblock(rep);    /* a full pipe must give EAGAIN, not block */
    uint32_t n; const char *const p = korb_str_cstr_len(slots[0], &n);
    ssize_t w;
    do { w = write(rep->fd, p, n); } while (w < 0 && errno == EINTR);
    if (w < 0) {
        if (korb_io_would_block(errno))
            return exc ? korb_io_raise_wait(c, slots + 1, false)
                       : RESULT_OK(ID2SYM(korb_intern_lit(c->vm, "wait_writable", 13)));
        return korb_raise_errno(c, slots + 1, errno, NULL, NULL);
    }
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}

/* slots[0] (the bytes read) into the caller's buffer slots[1], a String or #to_str object */
static RESULT korb_io_into_buf(CTX *c, korb_value *slots) {
    if (UNLIKELY(!KORB_STRING_P(slots[1]))) {
        const char *const cls = korb_coerce_name(c, slots[1]);
        const RESULT cr = korb_coerce_to_str(c, slots + 2, &slots[1]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "no implicit conversion of %s into String", cls);
    }
    return korb_io_fill_buf(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(&slots[0], 1));
}
/* IO#pread(maxlen, offset[, buf]) — read at an absolute offset without moving
 * the file position.  Buffered writes are drained first so the descriptor holds
 * everything the program has written; the read buffer is untouched (pread does
 * not consume the sequential stream). */
static RESULT korb_m_io_pread(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 2, 3);
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_READ(c, slots, self);
    if (UNLIKELY(KORB_SLICE_LEN(a) < 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2..3)", KORB_SLICE_LEN(a));
    korb_sword_t want, off;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &want));
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 1), &off));
    rep = korb_io_rep(c, KORB_REF_GET(self));                    /* #to_int may have GC'd */
    if (want < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length %ld given", (long)want);
    CHECK(korb_io_len_huge(c, slots, want, KORB_SLICE_LEN(a) >= 3 ? KORB_SLICE_GET(a, 2) : KORB_NIL));
    korb_io_flush_rep(rep);
    const korb_value bufv = KORB_SLICE_LEN(a) >= 3 ? KORB_SLICE_GET(a, 2) : KORB_NIL;
    if (want == 0) {        /* reads nothing; 4.1 empties a given buffer */
        if (bufv == KORB_NIL) return korb_str_new(c, slots, "", 0);
        slots[0] = UNWRAP(korb_str_new(c, slots, "", 0));
        slots[1] = KORB_SLICE_GET(a, 2);
        return korb_io_into_buf(c, slots);
    }
    slots[0] = (korb_value)korb_str_alloc(c, slots, (uint32_t)want);   /* scratch, rooted */
    ssize_t r;
    do {
        KorbString *const sb = VAL2STR(slots[0]);                 /* re-derive: nothing allocs in between */
        r = pread(rep->fd, korb_str_ptr_w(sb), (size_t)want, (off_t)off);
    } while (r < 0 && errno == EINTR);
    if (r < 0) {
        const int e = errno;
        return rep->path ? korb_raise_errno(c, slots + 1, e, "rb_io_pread", rep->path) : korb_raise_errno(c, slots + 1, e, NULL, NULL);
    }
    /* re-read the buffer argument: the alloc above may have moved it */
    const korb_value bufv2 = KORB_SLICE_LEN(a) >= 3 ? KORB_SLICE_GET(a, 2) : KORB_NIL;
    if (r == 0 && want > 0) {                 /* EOF: the caller's buffer is emptied first (CRuby) */
        if (KORB_STRING_P(bufv2)) korb_io_clear_buf(bufv2);
        return korb_io_raise_eof(c, slots + 1);
    }
    { KorbString *const s = VAL2STR(slots[0]);
      korb_str_set_len(s, (uint32_t)r);
      korb_str_ptr_w(s)[r] = '\0'; }
    if (bufv2 == KORB_NIL) { KORB_STR_ENC_SET(slots[0], KORB_ENC_BINARY); return RESULT_OK(slots[0]); }   /* bytes, not text (CRuby) */
    slots[1] = bufv2;                                             /* replace into the caller's buffer, keeping its encoding */
    return korb_io_into_buf(c, slots);
}

/* IO#ioctl(request[, arg]) — arg nil/Integer is passed by value, a String is
 * passed as a buffer and updated in place (CRuby grows an empty one first). */
static RESULT korb_m_io_ioctl(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", (unsigned)KORB_SLICE_LEN(a));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    korb_sword_t req;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &req));
    const korb_value av = KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    int r;
    if (KORB_STRING_P(av)) {
        slots[0] = av;
        /* CRuby hands the kernel at least a machine word of room */
        if (VAL2STR(slots[0])->len < sizeof(long)) {
            char pad[sizeof(long)];
            memset(pad, 0, sizeof pad);
            slots[1] = UNWRAP(korb_str_new(c, slots + 1, pad, (uint32_t)sizeof pad));
            CHECK(korb_io_fill_buf(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1)));
        }
        KorbString *const sb = VAL2STR(slots[0]);      /* no alloc from here to the call */
        r = ioctl(rep->fd, (unsigned long)req, korb_str_ptr(sb));
    } else {
        korb_sword_t iv = 0;
        if (av != KORB_NIL) CHECK(korb_io_arg_int(c, slots, av, &iv));
        r = ioctl(korb_io_rep(c, KORB_REF_GET(self))->fd, (unsigned long)req, (void *)(uintptr_t)iv);
    }
    if (r < 0) return korb_raise_errno(c, slots + 2, errno, korb_io_rep(c, KORB_REF_GET(self))->path ? "finish_narg" : NULL, korb_io_rep(c, KORB_REF_GET(self))->path);
    return RESULT_OK(LONG2FIX(r));
}

/* IO#fcntl(cmd[, arg]) — same arg conventions as #ioctl.  Not an alias of it:
 * F_GETFL & friends are a different request space. */
static RESULT korb_m_io_fcntl(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", (unsigned)KORB_SLICE_LEN(a));
    KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    korb_sword_t cmd;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &cmd));
    const korb_value av = KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    int r;
    if (KORB_STRING_P(av)) {
        slots[0] = av;
        if (VAL2STR(slots[0])->len < sizeof(long)) {              /* as in #ioctl: give the kernel a word of room */
            char pad[sizeof(long)];
            memset(pad, 0, sizeof pad);
            slots[1] = UNWRAP(korb_str_new(c, slots + 1, pad, (uint32_t)sizeof pad));
            CHECK(korb_io_fill_buf(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], 1)));
        }
        KorbString *const sb = VAL2STR(slots[0]);                 /* no alloc from here to the call */
        const int ffd = korb_io_rep(c, KORB_REF_GET(self))->fd;
        if (sb->len < 256) {                                      /* a struct flock longer than the String reads zeros, not heap (CRuby's 256-byte buffer) */
            char buf[256];
            memset(buf, 0, sizeof buf);
            memcpy(buf, korb_str_ptr(sb), sb->len);
            r = fcntl(ffd, (int)cmd, buf);
            if (r >= 0 && memcmp(korb_str_ptr(sb), buf, sb->len) != 0) memcpy(korb_str_ptr_w(sb), buf, sb->len);   /* F_GETLK writes the struct back */
        } else {
            r = fcntl(ffd, (int)cmd, korb_str_ptr(sb));
        }
    } else {
        korb_sword_t iv = 0;
        if (av == KORB_TRUE) iv = 1;
        else if (av != KORB_NIL && av != KORB_FALSE) CHECK(korb_io_arg_int(c, slots, av, &iv));
        r = fcntl(korb_io_rep(c, KORB_REF_GET(self))->fd, (int)cmd, (long)iv);
    }
    if (r < 0) return korb_raise_errno(c, slots + 2, errno, korb_io_rep(c, KORB_REF_GET(self))->path ? "finish_narg" : NULL, korb_io_rep(c, KORB_REF_GET(self))->path);
#ifdef F_DUPFD
    if (cmd == F_DUPFD && r > 2) (void)fcntl(r, F_SETFD, fcntl(r, F_GETFD) | FD_CLOEXEC);   /* rb_maygvl_fd_fix_cloexec */
#endif
    return RESULT_OK(LONG2FIX(r));
}

/* IO#pwrite(string, offset) — write at an absolute offset without moving the
 * file position. */
static RESULT korb_m_io_pwrite(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 2, 2);
    KorbIORep *rep = korb_io_rep(c, KORB_REF_GET(self));
    if (UNLIKELY(!korb_io_open_p(rep))) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    KORB_IO_NEED_WRITE(c, slots, self);
    slots[0] = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(slots[0])) {                               /* CRuby writes obj.to_s */
        const RESULT sr = korb_io_obj_as_string(c, slots);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        slots[0] = sr.value;
    }
    korb_sword_t off;
    CHECK(korb_io_arg_int(c, slots + 1, KORB_SLICE_GET(a, 1), &off));   /* slots[0] holds the String */
    rep = korb_io_rep(c, KORB_REF_GET(self));                           /* #to_int / #to_s may have GC'd */
    korb_io_flush_rep(rep);
    uint32_t n; const char *const p = korb_str_cstr_len(slots[0], &n);   /* no alloc before the write */
    ssize_t w;
    do { w = pwrite(rep->fd, p, n, (off_t)off); } while (w < 0 && errno == EINTR);
    if (w < 0) return korb_raise_errno(c, slots + 1, errno, rep->path ? "rb_io_pwrite" : NULL, rep->path);
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}

/* IO.__openpty(rw = false) → [master reader, master writer, slave fd, slave path]
 * (lib/pty.rb); with rw one read-write master and nil.  The master ends are
 * non-blocking IOs so a reader thread parks instead of stalling every green thread. */
static RESULT korb_m_io_s_openpty(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const bool rw = KORB_SLICE_LEN(a) > 0 && KORB_TRUTHY(KORB_SLICE_GET(a, 0));
    const int m = posix_openpt(O_RDWR | O_NOCTTY);
    if (m < 0) return korb_raise_errno(c, slots, errno, "posix_openpt", "");
    char path[128];
    if (grantpt(m) != 0 || unlockpt(m) != 0 || ptsname_r(m, path, sizeof path) != 0) {
        const int e = errno; close(m);
        return korb_raise_errno(c, slots, e, "openpty", "");
    }
    const int sfd = open(path, O_RDWR | O_NOCTTY);
    const int m2 = (sfd < 0 || rw) ? -1 : dup(m);
    if (sfd < 0 || (!rw && m2 < 0)) {
        const int e = errno; close(m); if (sfd >= 0) close(sfd);
        return korb_raise_errno(c, slots, e, "openpty", path);
    }
    (void)fcntl(m, F_SETFD, FD_CLOEXEC);
    if (!rw) (void)fcntl(m2, F_SETFD, FD_CLOEXEC);
    (void)fcntl(sfd, F_SETFD, FD_CLOEXEC);
    slots[0] = KORB_REF_GET(self);
    slots[1] = UNWRAP(korb_io_make(c, slots + 2, slots[0], m, rw ? 3 : 1));
    slots[2] = rw ? KORB_NIL : UNWRAP(korb_io_make(c, slots + 3, slots[0], m2, 2));
    { KorbIORep *const rd = korb_io_rep(c, slots[1]);
      KorbIORep *const wr = rw ? rd : korb_io_rep(c, slots[2]);
      if (wr) wr->sync = 1;
      korb_io_set_nonblock(rd);
      if (!rw) korb_io_set_nonblock(wr); }
    slots[3] = UNWRAP(korb_str_new(c, slots + 3, path, (uint32_t)strlen(path)));
    slots[4] = UNWRAP(korb_ary_new(c, slots + 4, 4));
    { korb_ref ar = KORB_REF_AT(&slots[4]);
      CHECK(korb_ary_push_val(c, slots + 5, ar, slots[1]));
      CHECK(korb_ary_push_val(c, slots + 5, ar, slots[2]));
      CHECK(korb_ary_push_val(c, slots + 5, ar, LONG2FIX(sfd)));
      CHECK(korb_ary_push_val(c, slots + 5, ar, slots[3])); }
    return RESULT_OK(slots[4]);
}

/* IO.sysopen(path, mode = "r", perm = 0666) → the raw fd, unwrapped. */
static RESULT korb_m_io_s_sysopen(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 3);
    (void)self;
    korb_value pv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(pv))) {                    /* #to_path then #to_str */
        CHECK(korb_file_path_arg(c, slots, &pv));
        slots[0] = pv;                                     /* root the coerced path */
    }
    slots[0] = pv;
    int flags = O_RDONLY;
    if (KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL) {
        slots[1] = KORB_SLICE_GET(a, 1);
        if (FIXNUM_P(slots[1])) { CHECK(korb_mode_int_check(c, slots + 2, slots[1])); flags = (int)FIX2LONG(slots[1]); }
        else {
            char mode[16];
            CHECK(korb_io_mode_coerce(c, slots + 2, &slots[1], mode, sizeof mode));   /* #to_str / #to_int (Float, Rational) may run Ruby */
            if (FIXNUM_P(slots[1])) flags = (int)FIX2LONG(slots[1]);
            else if (!korb_io_mode_to_flags(mode, &flags))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode");
        }
    }
    mode_t perm = 0666;
    if (KORB_SLICE_LEN(a) >= 3 && KORB_SLICE_GET(a, 2) != KORB_NIL) {
        unsigned int pu;
        CHECK(korb_num2uint(c, slots + 2, KORB_SLICE_GET(a, 2), &pu));   /* NUM2MODET */
        perm = (mode_t)pu;
    }
    pv = slots[0];
    uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
    int fd = open(path, flags, perm);
    char pcopy[PATH_MAX]; const char *rp;
    if (fd < 0 && (rp = korb_gc_for_fd_path(c, slots, errno, path, pcopy, sizeof pcopy)) != NULL) { path = rp; fd = open(path, flags, perm); }
    if (fd < 0) return korb_raise_errno(c, slots, errno, "rb_sysopen", path);
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    return RESULT_OK(LONG2FIX(fd));
}

/* IO.new(fd, mode = "r") / IO.for_fd — wrap an already-open descriptor.  A
 * trailing options Hash (autoclose:, encoding:, …) is accepted and ignored. */
/* IO.new(fd) — Class#new, so a subclass's own #initialize runs.  IO.for_fd does
 * not (CRuby's rb_io_s_for_fd calls rb_io_initialize in C), so it keeps
 * korb_m_io_s_new_fd directly. */
static RESULT korb_m_io_s_new(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *cself) {
    if (UNLIKELY(korb_sub_overrides_init_p(c, KORB_REF_GET(self),
                                           korb_const_get(c->vm, korb_intern_lit(c->vm, "IO", 2))))) {
        slots[0] = UNWRAP(korb_obj_new(c, slots, KORB_REF_GET(self)));   /* an IO is all ivars */
        return korb_sub_new_init(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL);
    }
    return korb_m_io_s_new_fd(c, slots, self, a, block, def_env, cself);
}
static RESULT korb_m_io_s_new_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                 struct Node *block, korb_value *def_env, korb_value *cself) {
    (void)def_env; (void)cself;
    if (UNLIKELY(block != NULL)) {                      /* IO.new ignores a block; IO.open is the one that takes it */
        char cls[192] = "IO";
        if (KORB_CLASS_P(KORB_REF_GET(self))) korb_class_qname_into(c, KORB_REF_GET(self), cls, sizeof cls);
        CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "%s::new() does not take block; use %s::open() instead", cls, cls));
    }
    uint32_t n = KORB_SLICE_LEN(a);
    const bool has_opts = n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, n - 1));
    if (has_opts) n--;                                   /* only a kwargs Hash; a positional one is an arity error */
    if (UNLIKELY(n < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..2)");
    if (UNLIKELY(n > 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", n);
    korb_sword_t fdv;
    CHECK(korb_io_arg_int(c, slots, KORB_SLICE_GET(a, 0), &fdv));
    korb_value opts = has_opts ? KORB_SLICE_GET(a, n) : KORB_NIL;   /* after the fd's #to_int (it may GC) */
    const int fd = (int)fdv;   /* a negative or stale fd falls out of the fcntl check below as EBADF */
    /* The mode may come from the positional argument or from `mode:`; a
     * positional nil defers to the option (CRuby accepts both spellings). */
    korb_value modev = (n >= 2) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    if (KORB_HASH_P(opts)) {
        const KorbHash *const oh = VAL2HASH(opts);
        const int32_t mi = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "mode", 4)));
        if (mi >= 0) {
            const korb_value mo = korb_hash_pairs(oh)[2 * mi + 1];
            if (UNLIKELY(modev != KORB_NIL && mo != KORB_NIL))      /* CRuby: only one spelling */
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "mode specified twice");
            if (modev == KORB_NIL) modev = mo;
        }
        /* a "w:ENC" mode string and an encoding option are also mutually exclusive */
        if (KORB_STRING_P(modev) && memchr(korb_str_ptr(VAL2STR(modev)), ':', VAL2STR(modev)->len)) {
            static const struct { const char *nm; uint32_t len; } ek[] = {
                { "encoding", 8 }, { "external_encoding", 17 }, { "internal_encoding", 17 } };
            for (size_t k = 0; k < 3; k++)
                if (korb_hash_find(oh, ID2SYM(korb_intern(c->vm, ek[k].nm, ek[k].len))) >= 0)
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "encoding specified twice");
        }
        char mbuf[32] = "";                                        /* "wb" + binmode: / "wt" + textmode: / both */
        if (KORB_STRING_P(modev))
            snprintf(mbuf, sizeof mbuf, "%.*s", (int)VAL2STR(modev)->len, korb_str_ptr(VAL2STR(modev)));
        CHECK(korb_io_check_bt_opts(c, slots, mbuf, opts));
    }
    /* slots[0] = opts, slots[1] = the (possibly coerced) mode value — both
     * rooted from here on, since the coercion and korb_io_make below allocate. */
    slots[0] = opts;
    slots[1] = modev;
    char mode[16] = "r";
    if (slots[1] != KORB_NIL) {
        CHECK(korb_io_mode_coerce(c, slots + 2, &slots[1], mode, sizeof mode));
    } else {                            /* no mode given: take the descriptor's own */
        const int fl = fcntl(fd, F_GETFL);
        if (fl >= 0) {
            if ((fl & O_ACCMODE) == O_WRONLY) strcpy(mode, "w");
            else if ((fl & O_ACCMODE) == O_RDWR) strcpy(mode, "r+");
        }
    }
    if (KORB_HASH_P(slots[0])) {                                   /* binmode: true → 'b' */
        const int32_t bi = korb_hash_find(VAL2HASH(slots[0]), ID2SYM(korb_intern_lit(c->vm, "binmode", 7)));
        if (bi >= 0 && KORB_TRUTHY(korb_hash_pairs(VAL2HASH(slots[0]))[2 * bi + 1]) &&
            strchr(mode, 'b') == NULL && strlen(mode) + 1 < sizeof mode)
            strcat(mode, "b");
    }
    if (fcntl(fd, F_GETFD) < 0) return korb_raise_errno(c, slots + 2, errno, NULL, NULL);
    { /* the requested mode has to fit the descriptor's own access mode (CRuby) */
      const int fl = fcntl(fd, F_GETFL);
      if (fl >= 0) {
          const int acc = fl & O_ACCMODE;
          const int rw = korb_io_mode_rw(mode);                    /* bit0 = read, bit1 = write */
          if (((rw & 1) && acc == O_WRONLY) || ((rw & 2) && acc == O_RDONLY))
              return korb_raise_errno(c, slots + 2, EINVAL, NULL, NULL);
      } }
    /* the IO wraps the caller's descriptor; nothing is duplicated */
    const bool binary = strchr(mode, 'b') != NULL;
    slots[2] = UNWRAP(korb_io_make(c, slots + 2, KORB_REF_GET(self), fd, korb_io_mode_rw(mode)));
    korb_ref nio = KORB_REF_AT(&slots[2]);
    if (binary)
        CHECK(korb_ivar_set(c, slots + 3, nio, ID2SYM(korb_io_bin_mid(c)), KORB_TRUE));
    if (KORB_STRING_P(slots[1]))
        CHECK(korb_ivar_set(c, slots + 3, nio, ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)), slots[1]));
    if (KORB_STRING_P(slots[1])) korb_io_rep(c, KORB_REF_GET(nio))->univ = korb_mode_univ(mode);   /* no mode given: CRuby drops the text flag */
    CHECK(korb_io_capture_default_internal(c, slots + 3, nio));
    if (KORB_HASH_P(slots[0])) {                                   /* path: names the stream for #inspect */
        const int32_t pi = korb_hash_find(VAL2HASH(slots[0]), ID2SYM(korb_intern_lit(c->vm, "path", 4)));
        if (pi >= 0) {
            slots[3] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * pi + 1];
            CHECK(korb_ivar_set(c, slots + 4, nio, ID2SYM(korb_intern_lit(c->vm, "@__io_path", 10)), slots[3]));
        }
    }
    if (KORB_HASH_P(slots[0])) {                                   /* encoding: / autoclose: → prelude */
        slots[3] = KORB_REF_GET(nio);
        slots[4] = slots[0];
        CHECK(korb_send(c, slots + 5, korb_intern_lit(c->vm, "__apply_open_opts", 17), 0, 1));
        /* no mode: CRuby's io_initialize takes the fd's flags and drops the text/newline setting */
        if (slots[1] == KORB_NIL) korb_io_rep(c, KORB_REF_GET(nio))->univ = 0;
    }
    if (KORB_DEFEXT_INCOMPAT(c)) {
        slots[3] = KORB_REF_GET(nio);
        CHECK(korb_send(c, slots + 4, korb_intern_lit(c->vm, "__check_defext_binmode", 22), 0, 0));
    }
    return RESULT_OK(KORB_REF_GET(nio));
}

/* File.open(path, mode = "r") [ { |io| ... } ] — with a block, yields the IO and
 * closes it after (returning the block value); without, returns the IO. */
/* open(2) that never stalls the scheduler on a FIFO.  Opening a FIFO blocks
 * until the other end appears — inside one native thread that would freeze
 * every green thread, including the one that was about to open the other end.
 * So FIFOs are opened O_NONBLOCK: reads succeed immediately; writes get ENXIO
 * until a reader exists, which we turn into park-and-retry.  The flag is
 * cleared again after the open (the rep layer manages its own nonblocking). */
static int korb_open_no_stall_1(CTX *c, korb_value *slots, const char *path, int flags, mode_t perm, RESULT *perr);
/* out of descriptors: collect once (unreferenced IOs close theirs) and try again */
static int korb_open_no_stall(CTX *c, korb_value *slots, const char *path, int flags, mode_t perm, RESULT *perr) {
    const int fd = korb_open_no_stall_1(c, slots, path, flags, perm, perr);
    if (fd < 0 && korb_gc_for_fd(c, slots, errno)) return korb_open_no_stall_1(c, slots, path, flags, perm, perr);
    return fd;
}
static int korb_open_no_stall_1(CTX *c, korb_value *slots, const char *path, int flags, mode_t perm, RESULT *perr) {
    perr->state = KORB_NORMAL;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISFIFO(st.st_mode))
        return open(path, flags, perm);                    /* not a FIFO — plain open */
    for (;;) {
        const int fd = open(path, flags | O_NONBLOCK, perm);
        if (fd >= 0) {
            if ((flags & O_ACCMODE) == O_RDONLY) {
                /* A blocking read-open waits for a writer.  POLLHUP without
                 * POLLIN means "no writer attached (yet)" — park and re-poll
                 * until a writer opens (POLLHUP clears) or data arrives. */
                for (;;) {
                    struct pollfd pf; pf.fd = fd; pf.events = POLLIN; pf.revents = 0;
                    ssize_t ready = 0;
                    const RESULT pr = korb_blop_poll_wait(c, slots, &pf, 1, 0.02, &ready);
                    if (UNLIKELY(pr.state != KORB_NORMAL)) { *perr = pr; close(fd); return -1; }
                    if (!(ready > 0 && (pf.revents & POLLHUP) && !(pf.revents & POLLIN))) break;
                }
            }
            const int fl = fcntl(fd, F_GETFL);
            if (fl >= 0) (void)fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
            return fd;
        }
        if (errno != ENXIO) return -1;                     /* writer with no reader yet → wait */
        struct pollfd pf; pf.fd = -1; pf.events = 0; pf.revents = 0;   /* fd -1 is ignored: pure timed park */
        ssize_t ready = 0;
        const RESULT pr = korb_blop_poll_wait(c, slots, &pf, 1, 0.02, &ready);
        if (UNLIKELY(pr.state != KORB_NORMAL)) { *perr = pr; return -1; }
    }
}

static RESULT korb_m_io_s_new_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                 struct Node *block, korb_value *def_env, korb_value *cself);   /* fwd (below) */
/* File.new/open の mode: positional にあればそれ、無ければ options Hash の
 * mode:.  Hash から引き直すのは、間の open が park して GC を通しうるので
 * C local に持ち越した korb_value が stale になるため。 */
static korb_value korb_file_mode_val(CTX *const c, const korb_slice a, const uint32_t npos, const int32_t fopts_idx) {
    if (npos >= 2) return KORB_SLICE_GET(a, 1);
    if (fopts_idx < 0) return KORB_NIL;
    const korb_value h = KORB_SLICE_GET(a, (uint32_t)fopts_idx);
    if (!KORB_HASH_P(h)) return KORB_NIL;
    const int32_t mi = korb_hash_find(VAL2HASH(h), ID2SYM(korb_intern_lit(c->vm, "mode", 4)));
    return mi >= 0 ? korb_hash_pairs(VAL2HASH(h))[2 * mi + 1] : KORB_NIL;
}
/* 同様に perm: 3 番目の positional が無ければ options Hash の perm: を見る。 */
static mode_t korb_file_perm_val(CTX *const c, const korb_slice a, const uint32_t npos, const int32_t fopts_idx, const long perm_cv) {
    if (perm_cv >= 0) return (mode_t)perm_cv;
    if (npos >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2))) return (mode_t)FIX2LONG(KORB_SLICE_GET(a, 2));
    if (fopts_idx < 0) return 0666;
    const korb_value h = KORB_SLICE_GET(a, (uint32_t)fopts_idx);
    if (!KORB_HASH_P(h)) return 0666;
    const int32_t pi = korb_hash_find(VAL2HASH(h), ID2SYM(korb_intern_lit(c->vm, "perm", 4)));
    if (pi < 0) return 0666;
    const korb_value pv = korb_hash_pairs(VAL2HASH(h))[2 * pi + 1];
    return FIXNUM_P(pv) ? (mode_t)FIX2LONG(pv) : 0666;
}
/* The block form of IO.open uses the stream's own closed? and close methods. */
static RESULT korb_io_open_yield(CTX *c, korb_value *slots, korb_ref io,
                                 struct Node *block, korb_value *def_env, korb_value *captured_self) {
    slots[1] = KORB_REF_GET(io);
    RESULT br = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
    slots[1] = br.value;
    slots[2] = KORB_REF_GET(io);
    const RESULT closed = korb_send(c, slots + 3, korb_intern_lit(c->vm, "closed?", 7), 0, 0);
    if (closed.state != KORB_NORMAL) return closed;
    if (!KORB_TRUTHY(closed.value)) {
        slots[2] = KORB_REF_GET(io);
        const RESULT cr = korb_send(c, slots + 3, korb_intern_lit(c->vm, "close", 5), 0, 0);
        if (cr.state != KORB_NORMAL) {
            if (cr.state != KORB_RAISE || !KORB_EXC_P(cr.value)) return cr;
            const KorbException *const e = VAL2EXC(cr.value);
            const korb_value ioerror = korb_const_get(c->vm, c->vm->exc_name[KORB_E_IOERROR]);
            if (e->etype != KORB_E_IOERROR &&
                !(KORB_CLASS_P(e->exc_class) && KORB_CLASS_P(ioerror) && korb_class_has_ancestor(e->exc_class, ioerror))) return cr;
            static const char message[] = "closed stream";
            if (!KORB_STRING_P(e->msg) || VAL2STR(e->msg)->len != sizeof message - 1 ||
                memcmp(korb_str_ptr(VAL2STR(e->msg)), message, sizeof message - 1) != 0) return cr;
        }
    }
    br.value = slots[1];
    return br;
}

/* perm / flags: nil or an Integer; anything else is CRuby's NUM2INT TypeError. */
static RESULT korb_file_int_opt_check(CTX *c, korb_value *slots, const korb_value v) {
    if (LIKELY(v == KORB_NIL || FIXNUM_P(v)) || korb_responds_to(c, v, korb_intern_lit(c->vm, "to_int", 6)))
        return RESULT_OK(KORB_NIL);
    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, v));
}

/* does the open option hash carry a truthy binmode: ? */
static bool korb_opts_binmode_p(CTX *c, const korb_value fopts) {
    if (!KORB_HASH_P(fopts)) return false;
    const KorbHash *const oh = VAL2HASH(fopts);
    const int32_t bi = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "binmode", 7)));
    return bi >= 0 && KORB_TRUTHY(korb_hash_pairs(oh)[2 * bi + 1]);
}
/* File.open's option-hash checks that CRuby makes before open(2) (the prelude's run after it, past the truncate).
 * `bin`: the mode says binary; a truthy binmode: says it too. */
static RESULT korb_open_pre_opts_check(CTX *c, korb_value *slots, const korb_value fopts, bool bin, const bool has_flags) {
    const KorbHash *const oh = VAL2HASH(fopts);
    if (has_flags) bin = false;                    /* flags: rebuilds fmode from the O_* bits alone: "wb" is no longer binmode (CRuby) */
    const int32_t bi = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "binmode", 7)));
    if (bi >= 0 && KORB_TRUTHY(korb_hash_pairs(oh)[2 * bi + 1])) bin = true;
    const int32_t nli = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "newline", 7)));
    if (nli >= 0) {                                /* the value is judged before the binmode conflict (CRuby: rb_econv_prepare_options first) */
        const korb_value nv = korb_hash_pairs(oh)[2 * nli + 1];
        if (nv != KORB_NIL) {
            const char *const sn = SYMBOL_P(nv) ? korb_sym_name(c->vm, SYM2ID(nv)) : NULL;
            if (sn == NULL) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unexpected value for newline option");
            if (strcmp(sn, "lf") != 0 && strcmp(sn, "crlf") != 0 && strcmp(sn, "cr") != 0 && strcmp(sn, "universal") != 0)
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unexpected value for newline option: %s", sn);
        }
    }
    if (bin) {
        static const char *const nk[] = { "newline", "universal_newline", "crlf_newline", "cr_newline" };
        for (size_t k = 0; k < 4; k++) {
            const int32_t ni = korb_hash_find(oh, ID2SYM(korb_intern(c->vm, nk[k], (uint32_t)strlen(nk[k]))));
            if (ni >= 0 && KORB_TRUTHY(korb_hash_pairs(oh)[2 * ni + 1]))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "newline decorator with binary mode");
        }
    }
    return RESULT_OK(KORB_NIL);
}

static RESULT korb_m_file_open(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               struct Node *block, korb_value *def_env, korb_value *captured_self) {
    if (UNLIKELY(korb_sub_overrides_init_p(c, KORB_REF_GET(self),
                                           korb_const_get(c->vm, korb_intern_lit(c->vm, "File", 4))))) {
        slots[0] = UNWRAP(korb_obj_new(c, slots, KORB_REF_GET(self)));   /* a File is all ivars */
        CHECK(korb_sub_new_init(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL));
        if (block == NULL) return RESULT_OK(slots[0]);
        return korb_io_open_yield(c, slots + 1, KORB_REF_AT(&slots[0]), block, def_env, captured_self);
    }
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0)) return korb_raise_argc(c, slots, 0, 1, 3);   /* else slice[0] is a stale slot */
    korb_value pv = KORB_SLICE_GET(a, 0);
    /* File.open(fd[, mode]) wraps an existing descriptor, exactly like IO.new. */
    if (FIXNUM_P(pv)) {
        const RESULT nr = korb_m_io_s_new_fd(c, slots, self, a, NULL, NULL, NULL);
        if (block == NULL || nr.state != KORB_NORMAL) return nr;
        slots[0] = nr.value;
        return korb_io_open_yield(c, slots + 1, KORB_REF_AT(&slots[0]), block, def_env, captured_self);
    }
    CHECK(korb_file_path_arg(c, slots, &pv));              /* #to_path then #to_str; also the encoding check */
    slots[0] = pv;                                         /* root the coerced path */
    KORB_REF_SET(KORB_SLICE_REF(a, 0), pv);              /* #path reports the coerced String, not the wrapper */
    /* A trailing Hash is keyword options (mode:, flags:, encoding: …), not a
     * positional argument; only 3 positionals are allowed. */
    uint32_t npos = KORB_SLICE_LEN(a);
    korb_value fopts = KORB_NIL;
    int32_t fopts_idx = -1;   /* index, not the korb_value: the allocations below move it */
    if (npos >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, npos - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, npos - 1)))
        { fopts_idx = (int32_t)npos - 1; fopts = KORB_SLICE_GET(a, npos - 1); npos--; }   /* kwargs only */
    if (UNLIKELY(npos > 3))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..3)", npos);
    if (npos == 3 && KORB_SLICE_GET(a, 2) != KORB_NIL && KORB_HASH_P(fopts)) {
        const int32_t pi = korb_hash_find(VAL2HASH(fopts), ID2SYM(korb_intern_lit(c->vm, "perm", 4)));
        if (pi >= 0 && korb_hash_pairs(VAL2HASH(fopts))[2 * pi + 1] != KORB_NIL)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "perm specified twice");
    }
    if (npos >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL && KORB_HASH_P(fopts)) {   /* File.open(path, "w", mode: "r") */
        const int32_t mi = korb_hash_find(VAL2HASH(fopts), ID2SYM(korb_intern_lit(c->vm, "mode", 4)));
        if (mi >= 0 && korb_hash_pairs(VAL2HASH(fopts))[2 * mi + 1] != KORB_NIL)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "mode specified twice");
    }
    int extra_flags = 0; bool has_flags = false;
    long perm_cv = -1;                                   /* perm converted by NUM2INT (Float / #to_int), else -1 */
    if (KORB_HASH_P(fopts)) {                              /* flags: OR'd into the open(2) flags */
        const int32_t fi = korb_hash_find(VAL2HASH(fopts), ID2SYM(korb_intern_lit(c->vm, "flags", 5)));
        if (fi >= 0) {
            const korb_value fv = korb_hash_pairs(VAL2HASH(fopts))[2 * fi + 1];
            has_flags = fv != KORB_NIL;
            if (FIXNUM_P(fv)) { CHECK(korb_mode_int_check(c, slots, fv)); extra_flags = (int)FIX2LONG(fv); }
            else CHECK(korb_file_int_opt_check(c, slots, fv));
        }
        const int32_t pi = korb_hash_find(VAL2HASH(fopts), ID2SYM(korb_intern_lit(c->vm, "perm", 4)));
        if (pi >= 0) CHECK(korb_file_int_opt_check(c, slots, korb_hash_pairs(VAL2HASH(fopts))[2 * pi + 1]));
    }
    if (npos >= 3) CHECK(korb_file_int_opt_check(c, slots, KORB_SLICE_GET(a, 2)));
    /* Settle the mode ONCE, here.  CRuby asks a non-String, non-Integer mode for
     * #to_str and treats a wrong-typed answer as an error; koruby used to ignore
     * such a mode and open "r" silently.  The result is snapshotted into C
     * storage, so nothing below holds a korb_value across the allocations that follow
     * (which is why the reads used to re-look-up the argument every time). */
    char modestr[128] = ""; bool have_modestr = false;
    bool mode_is_int = false; long mode_int = 0;
    {   /* perm (3rd positional / perm:) and flags: are NUM2INT: an Integer or #to_int, else TypeError (CRuby) */
        for (int k = 0; k < 3; k++) {
            const korb_value pk = korb_file_open_optval(a, npos, fopts_idx, k, c);   /* re-read: an earlier #to_int may have moved things */
            if (pk == KORB_NIL) continue;
            if (k == 2) {
                if (LIKELY(FIXNUM_P(pk))) continue;
                korb_sword_t n;
                CHECK(korb_num2long(c, slots + 1, pk, &n));   /* rb_num2long: a Float truncates */
                CHECK(korb_mode_int_check(c, slots + 1, pk));
                extra_flags = (int)n;
            } else {
                unsigned int u;
                CHECK(korb_num2uint(c, slots + 1, pk, &u));   /* NUM2MODET */
                if (k == (npos >= 3 ? 0 : 1)) perm_cv = (long)u;
            }
        }
        if (fopts_idx >= 0) fopts = KORB_SLICE_GET(a, (uint32_t)fopts_idx);   /* the coercion may have run Ruby */
        pv = KORB_SLICE_GET(a, 0); slots[0] = pv;
    }
    {
        korb_value mv = korb_file_mode_val(c, a, npos, fopts_idx);
        if (FIXNUM_P(mv)) { CHECK(korb_mode_int_check(c, slots + 1, mv)); mode_is_int = true; mode_int = (long)FIX2LONG(mv); }
        else if (mv != KORB_NIL) {
            bool via_int = false;
            if (!KORB_STRING_P(mv)) {
                const char *const tn = korb_coerce_name(c, mv);   /* before any Ruby runs */
                char tnb[96]; snprintf(tnb, sizeof tnb, "%s", tn);
                const RESULT mr = korb_coerce_to_str(c, slots + 1, &mv);
                if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
                if (mr.value != KORB_TRUE) {                   /* not a String: Float / Rational / #to_int mode = O_* flags (CRuby) */
                    korb_value iv = mv;
                    const uint32_t to_int = korb_intern_lit(c->vm, "to_int", 6);
                    if (!korb_responds_to_coerce_p(c, slots + 1, &iv, to_int))
                        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", tnb);
                    slots[1] = iv;
                    const RESULT ir = korb_send(c, slots + 2, to_int, 0, 0);
                    if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                    if (UNLIKELY(KORB_BIGNUM_P(ir.value))) CHECK(korb_mode_int_check(c, slots + 1, ir.value));
                    if (UNLIKELY(!FIXNUM_P(ir.value)))
                        return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", tnb);
                    mode_is_int = true; mode_int = (long)FIX2LONG(ir.value); via_int = true;
                } else
                    slots[1] = mv;
                mv = slots[1];                                 /* the String (unused when via_int) */
                pv = KORB_SLICE_GET(a, 0); slots[0] = pv;   /* the probe ran Ruby: re-read */
                if (fopts_idx >= 0) fopts = KORB_SLICE_GET(a, (uint32_t)fopts_idx);
            }
            if (!via_int) {
                const KorbString *const ms = VAL2STR(mv);
                if (UNLIKELY(korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(mv)) && memchr(korb_str_ptr(ms), '\0', ms->len) != NULL))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");   /* StringValueCStr */
                const uint32_t ml = ms->len < sizeof modestr - 1 ? ms->len : (uint32_t)(sizeof modestr - 1);
                memcpy(modestr, korb_str_ptr(ms), ml); modestr[ml] = '\0';
                have_modestr = true;
            }
        }
    }
    {   /* binmode:/textmode: must not restate what the mode string already says */
        CHECK(korb_io_check_bt_opts(c, slots + 2, modestr, fopts_idx >= 0 ? KORB_SLICE_GET(a, fopts_idx) : KORB_NIL));   /* re-read: the mode coercion may GC */
    }
    if (have_modestr && fopts_idx >= 0 && strchr(modestr, ':') != NULL) {   /* "r:utf-8" plus encoding: (CRuby) */
        const KorbHash *const oh = VAL2HASH(KORB_SLICE_GET(a, (uint32_t)fopts_idx));
        static const struct { const char *nm; uint32_t len; } ek[] = {
            { "encoding", 8 }, { "external_encoding", 17 }, { "internal_encoding", 17 } };
        for (size_t k = 0; k < 3; k++)
            if (korb_hash_find(oh, ID2SYM(korb_intern(c->vm, ek[k].nm, ek[k].len))) >= 0)
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "encoding specified twice");
    }
    pv = slots[0];                                         /* the checks may GC: the rooted copy */
    uint32_t plen;
    const uint32_t penc = KORB_STR_ENC(pv);
    int rw = 0; bool binary = false; int fd;
    bool anon = false;                                     /* O_TMPFILE: an unnamed file, #path is nil (CRuby) */
    char pbuf[4096];                                       /* stack copy: the open may park → GC moves the String */
    if (mode_is_int) {                                          /* integer O_* flags → open(2) */
        const int fl = (int)mode_int;
#ifdef O_TMPFILE
        anon = (fl & O_TMPFILE) == O_TMPFILE;
#endif
        if (UNLIKELY(fopts_idx >= 0 && KORB_HASH_P(KORB_SLICE_GET(a, (uint32_t)fopts_idx))))
            CHECK(korb_open_pre_opts_check(c, slots, KORB_SLICE_GET(a, (uint32_t)fopts_idx), false, false));
        const mode_t perm = korb_file_perm_val(c, a, npos, fopts_idx, perm_cv);
        const int acc = (fl | extra_flags) & 3;   /* O_RDONLY=0 / O_WRONLY=1 / O_RDWR=2, 3 = neither (flags: is OR'd in first, CRuby) */
        rw = acc == 1 ? 2 : acc == 2 ? 3 : acc == 3 ? 0 : 1;
        const char *const path = korb_str_cstr_len(slots[0], &plen);   /* re-read: the checks above may GC */
        korb_path_os_copy(c->vm, path, plen, penc, pbuf, sizeof pbuf);   /* in the OS's encoding (CRuby) */
        RESULT operr;
        fd = korb_open_no_stall(c, slots, pbuf, fl | extra_flags, perm, &operr);
        if (UNLIKELY(operr.state != KORB_NORMAL)) return operr;
        if (fd < 0) return korb_raise_errno_enc(c, slots, errno, "rb_sysopen", pbuf, penc);
        (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    } else {
        char mode[8] = "r";
        if (have_modestr) {
            uint32_t ml = (uint32_t)strlen(modestr); const char *const m = modestr;
            /* "r:utf-8:euc-jp" — the encoding suffix is not part of the fopen
               mode; the prelude reads it back off @__io_modestr. */
            for (uint32_t i = 0; i < ml; i++) if (m[i] == ':') { ml = i; break; }
            /* CRuby's rb_io_modestr_fmode: r/w/a, then only + b t x (b and t exclusive) */
            bool okm = ml > 0 && ml < sizeof(mode) && (m[0] == 'r' || m[0] == 'w' || m[0] == 'a');
            for (uint32_t i = 1; okm && i < ml; i++) okm = strchr("+btx", m[i]) != NULL;
            if (okm && memchr(m, 'b', ml) && memchr(m, 't', ml)) okm = false;
            if (!okm) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode %s", modestr);
            memcpy(mode, m, ml); mode[ml] = '\0';
        }
        const char b = mode[0]; const bool plus = strchr(mode, '+') != NULL;   /* validate + derive rw bits */
        binary = strchr(mode, 'b') != NULL;                                     /* 'rb'/'wb'/… → byte-encoded reads */
        if (b == 'r') rw = plus ? 3 : 1;
        else if (b == 'w' || b == 'a') rw = plus ? 3 : 2;
        else return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode %s", mode);
        if (UNLIKELY(fopts_idx >= 0 && KORB_HASH_P(KORB_SLICE_GET(a, (uint32_t)fopts_idx))))
            CHECK(korb_open_pre_opts_check(c, slots, KORB_SLICE_GET(a, (uint32_t)fopts_idx), binary, has_flags));
        /* flags: rebuilds fmode from the O_* bits alone, so "b" does not exempt the UTF-16 check (the IO itself stays binmode, CRuby) */
        if (UNLIKELY(have_modestr && (mode[0] == 'r' || plus) && (!binary || has_flags))) {
            /* "w+:UTF-16": a readable stream in an ASCII-incompatible encoding needs binmode — CRuby says so before the open truncates */
            const char *const col = strchr(modestr, ':');
            if (col != NULL && (strncasecmp(col + 1, "utf-16", 6) == 0 || strncasecmp(col + 1, "utf-32", 6) == 0)) {
                const char *const e = col + 7;
                bool bad = e[0] == '\0' || e[0] == ':' || ((strncasecmp(e, "le", 2) == 0 || strncasecmp(e, "be", 2) == 0) && (e[2] == '\0' || e[2] == ':'));
                const char *const c2 = strchr(col + 1, ':');
                if (c2 != NULL && c2[1] != '\0' && c2[1] != '-') bad = false;   /* an internal encoding to convert to */
                if (bad && c->vm->enc_internal != UINT32_MAX && c2 == NULL) {   /* Encoding.default_internal converts unless it is the external one */
                    char en[40]; const size_t n = (size_t)(strchr(col + 1, ':') ? strchr(col + 1, ':') - (col + 1) : (long)strlen(col + 1));
                    snprintf(en, sizeof en, "%.*s", (int)(n < sizeof en - 1 ? n : sizeof en - 1), col + 1);
                    if (korb_enc_index_pub(c->vm, en) != c->vm->enc_internal) bad = false;
                }
                if (bad && fopts_idx >= 0 && KORB_HASH_P(KORB_SLICE_GET(a, (uint32_t)fopts_idx))) {
                    const KorbHash *const oh = VAL2HASH(KORB_SLICE_GET(a, (uint32_t)fopts_idx));
                    const int32_t bi = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "binmode", 7)));
                    if (bi >= 0 && KORB_TRUTHY(korb_hash_pairs(oh)[2 * bi + 1])) bad = false;
                }
                if (bad) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "ASCII incompatible encoding needs binmode");
            }
        }
        /* 'x' (O_EXCL) is only meaningful when the open creates the file */
        if (strchr(mode, 'x') != NULL && b != 'w')
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid access mode %s", mode);
        const char *const path = korb_str_cstr_len(slots[0], &plen);   /* re-read: the checks above may GC */
        korb_path_os_copy(c->vm, path, plen, penc, pbuf, sizeof pbuf);   /* in the OS's encoding (CRuby) */
        RESULT operr;
        const mode_t perm2 = korb_file_perm_val(c, a, npos, fopts_idx, perm_cv);
        if (UNLIKELY(extra_flags != 0)) { const int xacc = (korb_io_open_flags(mode) | extra_flags) & 3; rw = xacc == 1 ? 2 : xacc == 2 ? 3 : xacc == 3 ? 0 : 1; }
        fd = korb_open_no_stall(c, slots, pbuf, korb_io_open_flags(mode) | extra_flags, perm2, &operr);
        if (UNLIKELY(operr.state != KORB_NORMAL)) return operr;
        if (fd < 0) return korb_raise_errno_enc(c, slots, errno, "rb_sysopen", pbuf, penc);
        (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    slots[0] = UNWRAP(korb_io_make(c, slots, KORB_REF_GET(self), fd, rw));   /* self = the File class */
    korb_io_rep_set_path(korb_io_rep(c, slots[0]), pbuf);
    { struct stat fst;
      if (rw == 1 && fstat(fd, &fst) == 0 && S_ISFIFO(fst.st_mode)) korb_io_rep(c, slots[0])->fifo_rd = 1; }
    korb_ref io = KORB_REF_AT(&slots[0]);
    if (binary)   /* remember binary mode → reads produce ASCII-8BIT strings */
        CHECK(korb_ivar_set(c, slots + 1, io, ID2SYM(korb_io_bin_mid(c)), KORB_TRUE));
    if (UNLIKELY(binary && has_flags))   /* flags: the mode's "b" only picks the BINARY encoding, it is not binmode (newline decorators stay legal, CRuby) */
        CHECK(korb_ivar_set(c, slots + 1, io, ID2SYM(korb_intern_lit(c->vm, "@__io_flagsbin", 14)), KORB_TRUE));
    if (!anon)
        CHECK(korb_ivar_set(c, slots + 1, io, ID2SYM(korb_intern_lit(c->vm, "@__io_path", 10)),
                            KORB_SLICE_GET(a, 0)));   /* File#path / #to_path */
    CHECK(korb_io_capture_default_internal(c, slots + 1, io));   /* before any prelude check below resolves the pair */
    if (have_modestr) {                                  /* the prelude parses the encoding suffix back off this */
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, modestr, (uint32_t)strlen(modestr)));
        CHECK(korb_ivar_set(c, slots + 2, io, ID2SYM(korb_intern_lit(c->vm, "@__io_modestr", 13)), slots[1]));
        korb_io_rep(c, KORB_REF_GET(io))->univ = has_flags ? 0 : korb_mode_univ(modestr);   /* flags: drops the text flag (CRuby) */
        if (strchr(modestr, ':') != NULL && !(UNLIKELY(fopts_idx >= 0) && korb_opts_binmode_p(c, KORB_SLICE_GET(a, (uint32_t)fopts_idx)))) {   /* "r:UTF-16BE" needs binmode (CRuby checks at open; binmode: true counts) */
            slots[1] = KORB_REF_GET(io);
            CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "__check_open_enc", 16), 0, 0));
        }
        if (UNLIKELY(korb_modestr_has_bom(modestr))) {   /* eat the BOM now, not on the first encoding query */
            const char *const bp = strchr(modestr, ':') + 1;
            CHECK(korb_open_bom_warn(c, slots + 1, bp + 4, a.p + KORB_FLINK_OFF));
            if (strncasecmp(bp + 4, "utf-", 4) == 0) {   /* "BOM|bogus" / "BOM|ASCII-8BIT" / "BOM|": nonsense, no BOM is looked for (parse_mode_enc) */
                slots[1] = KORB_REF_GET(io);
                CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "__apply_bom_opt", 15), 0, 0));
            }
        }
    }
    if (fopts_idx >= 0) {                                /* encoding: / autoclose: → the prelude */
        slots[1] = KORB_REF_GET(io);
        slots[2] = KORB_SLICE_GET(a, (uint32_t)fopts_idx);   /* re-read: the slice is rooted, the C local was not */
        slots[3] = KORB_TRUE;                            /* a path open: autoclose: is not an option here (CRuby) */
        CHECK(korb_send(c, slots + 4, korb_intern_lit(c->vm, "__apply_open_opts", 17), 0, 2));
    }
    if (KORB_DEFEXT_INCOMPAT(c)) {
        slots[1] = KORB_REF_GET(io);
        CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "__check_defext_binmode", 22), 0, 0));
    }
    if (block == NULL) return RESULT_OK(KORB_REF_GET(io));
    return korb_io_open_yield(c, slots, io, block, def_env, captured_self);
}

static RESULT korb_m_io_s_open(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               struct Node *block, korb_value *def_env, korb_value *captured_self) {
    const korb_value file = korb_const_get(c->vm, korb_intern_lit(c->vm, "File", 4));
    if (KORB_CLASS_P(file) && korb_class_has_ancestor(KORB_REF_GET(self), file))
        return korb_m_file_open(c, slots, self, a, block, def_env, captured_self);
    const RESULT r = korb_m_io_s_new(c, slots, self, a, NULL, NULL, NULL);
    if (r.state != KORB_NORMAL || block == NULL) return r;
    slots[0] = r.value;
    return korb_io_open_yield(c, slots + 1, KORB_REF_AT(&slots[0]), block, def_env, captured_self);
}

/* File.new: like File.open, but a block is ignored with CRuby's warning. */
static RESULT korb_m_file_new(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)def_env; (void)captured_self;
    if (UNLIKELY(block != NULL)) {
        char cls[192] = "File";                        /* the receiver is the class itself */
        if (KORB_CLASS_P(KORB_REF_GET(self))) korb_class_qname_into(c, KORB_REF_GET(self), cls, sizeof cls);
        char msg[256];
        snprintf(msg, sizeof msg, "%s::new() does not take block; use %s::open() instead", cls, cls);
        CHECK(korb_warn_caller_r(c, slots, a.p, msg));
    }
    return korb_m_file_open(c, slots, self, a, NULL, NULL, NULL);
}

#ifndef KORB_WASI
static void korb_sigpipe_noop(int sig) { (void)sig; }

/* A write to a pipe whose reader has gone must surface as Errno::EPIPE, not
 * kill the interpreter.  Caught rather than ignored (as CRuby does): execve
 * resets a caught signal, so `yes | head` in a child isn't left with EPIPE. */
static void korb_sigpipe_catch(void) {
    const struct sigaction sa = { .sa_handler = korb_sigpipe_noop, .sa_flags = SA_RESTART };
    (void)sigaction(SIGPIPE, &sa, NULL);
}
#endif

static RESULT korb_out_writev(CTX *c, korb_value *slots, const korb_value *link, const char *data, size_t len, size_t nl);

static RESULT korb_p_write(CTX *c, korb_value *slots, const korb_value *link) {
    bool def;
    slots[1] = korb_out_target(c, "$stdout", 7, &def);
    KorbIORep *const rep = def ? korb_io_std_rep(c->vm, 1) : NULL;
    const bool direct = def && !korb_io_write_redefined(c, slots[1]) &&
        !korb_io_wconv(c, slots + 2, KORB_REF_AT(&slots[1]), rep);
    const uint32_t mid = korb_intern_lit(c->vm, "write", 5);
    const struct korb_method *const method = AROH_IS_GC_OBJECT(slots[1]) ?
        korb_class_find_method(korb_dispatch_class(c, slots[1]), mid, NULL) : NULL;
    if (direct || method == NULL || korb_method_arity(method) == 1) {
        const KorbString *const str = VAL2STR(slots[0]);
        const uint32_t len = str->len;
        char *const line = malloc((size_t)len + 1);
        if (UNLIKELY(!line)) return korb_raise_nested(c, slots + 2, "Object", "NoMemoryError", "failed to allocate memory");
        memcpy(line, korb_str_ptr(str), len);
        line[len] = '\n';
        const RESULT r = direct ? korb_io_wr_checked(c, slots + 2, rep, line, (size_t)len + 1)
                                : korb_out_writev(c, slots + 2, link, line, len, 1);
        free(line);
        return r;
    }

    slots[2] = slots[0];
    slots[3] = UNWRAP(korb_str_new(c, slots + 3, "\n", 1));
    KORB_STR_ENC_SET(slots[3], KORB_ENC_USASCII);
    return korb_send_impl(c, slots + 4, mid, 0, 2, NULL, NULL, NULL);
}

static RESULT korb_bi_io_p(CTX *c, korb_value *slots, korb_slice args) {
    const uint32_t n = KORB_SLICE_LEN(args);
    if (n == 0) return RESULT_OK(KORB_NIL);
    const uint32_t mid = korb_intern_lit(c->vm, "inspect", 7);
    for (uint32_t i = 0; i < n; i++) {
        slots[0] = KORB_SLICE_GET(args, i);
        slots[0] = UNWRAP(korb_inspect_value(c, slots, mid));
        CHECK(korb_p_write(c, slots, args.p + KORB_FLINK_OFF));
    }
    bool def;
    slots[0] = korb_out_target(c, "$stdout", 7, &def);
    if (korb_io_rep(c, slots[0]) != NULL)
        CHECK(korb_m_io_flush(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(NULL, 0)));
    if (n == 1) return RESULT_OK(KORB_SLICE_GET(args, 0));
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, n));
    for (uint32_t i = 0; i < n; i++)
        CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_GET(args, i)));
    return RESULT_OK(slots[0]);
}

void korb_init_io(CTX *c, korb_value *slots) {
    struct korb_vm *const vm = c->vm;
    /* index 0/1/2 = the std streams (never closed).  stderr is sync so a
       diagnostic is on the descriptor before anything that follows it. */
#ifdef KORB_WASI
    signal(SIGPIPE, SIG_IGN);
#else
    korb_sigpipe_catch();
#endif
    korb_io_register(vm, STDIN_FILENO, false);
    /* On a terminal stdout is sync so a prompt written without a newline is
       visible before the read that follows it; piped output stays buffered. */
    korb_io_register(vm, STDOUT_FILENO, isatty(STDOUT_FILENO) != 0);
    korb_io_std_rep(vm, 1)->sig_epipe = 1;
    korb_io_register(vm, STDERR_FILENO, true);
    /* Replace the printer before the builtin is copied to Kernel. */
    korb_builtin_define(c, "p", korb_bi_io_p, -1);

    const korb_value obj_cls = korb_builtin_class_obj(vm, KORB_C_OBJECT);   /* IO < Object → inherits class/inspect/... */
    slots[0] = (korb_class_new(c, slots, korb_intern_lit(vm, "IO", 2), obj_cls)).value;
    korb_const_define(c, korb_intern_lit(vm, "IO", 2), slots[0]);
    const korb_value io_cls = slots[0];
#define IOM(nm, fn, ar)  korb_class_def_cfn(c, io_cls, nm, korb_m_io_##fn, ar)
#define IOB(nm, fn, ar)  korb_class_def_cfn_blk(c, io_cls, nm, korb_m_io_##fn, ar)
    IOM("write", write, -1);     IOM("print", print, -1);   IOM("<<", lshift, 1);
    IOM("printf", printf, -1);
    IOM("puts", puts, -1);       IOM("read", read, -1);     IOM("gets", gets, -1);
    IOM("readlines", readlines, -1);                        IOB("each_line", each_line, -1);
    IOB("each", each_line, -1);
    IOM("close", close, 0);      IOM("closed?", closed_p, 0);   IOM("__io_uninit?", uninit_p, 0);   IOM("__keep_fd", keep_fd, 1);
    IOM("__io_timeout_set", timeout_set, 1);
    IOM("close_read", close_read, 0);   IOM("close_write", close_write, 0);
    IOM("stat", stat, 0);        IOM("fileno", fileno, 0);   IOM("to_i", fileno, 0);
    IOM("tty?", tty_p, 0);       IOM("isatty", tty_p, 0);
    IOM("__tty_get", tty_get, 0);  IOM("__tty_set", tty_set, 1);  IOM("__tty_mode", tty_mode, -1);
    IOM("__tty_echo_p", tty_echo_p, 0);  IOM("__tty_winsize", tty_winsize, -1);
    IOM("__tty_ttyname", tty_ttyname, 0);  IOM("__fionread", fionread, 0);
    IOM("flush", flush, 0);      IOM("eof?", eof_p, 0);     IOM("eof", eof_p, 0);
    IOM("__copy_flush", copy_flush, -1);
    IOM("__copy_buffered", copy_buffered, 0);
    IOM("__copy_write", copy_write, 1);
    IOM("sync", sync, 0);        IOM("sync=", sync_set, 1);
    IOM("seek", seek, -1);       IOM("pos", pos, 0);        IOM("tell", pos, 0);
    IOM("__argf_seek", argf_seek, -1); IOM("__argf_pos_set", argf_pos_set, 1);
    IOM("__argf_lineno", argf_lineno, 0); IOM("__argf_universal_newline?", argf_universal_newline_p, 0);
    IOM("pos=", pos_set, 1);     IOM("rewind", rewind, 0);
    IOB("each_char", each_char, 0);   IOM("getc", getc, 0);
    IOM("getbyte", getbyte, 0);
    IOM("sysseek", sysseek, -1);      IOM("fsync", fsync, 0);
    IOM("fdatasync", fdatasync, 0);       IOM("advise", advise, -1);
    IOM("readline", readline, -1);    IOM("readchar", readchar, 0);
    IOM("binmode?", binmode_p, 0);   IOM("__io_binmode_raw?", binmode_raw_p, 0);
    IOM("__io_enc_reset", enc_reset, 0);
    IOM("__io_bom_encoding", set_enc_by_bom, 0);
    IOM("__io_writable?", writable_p, 0);   IOM("__io_readable?", readable_p, 0);
    IOM("__io_tied_writer?", tied_writer_p, 0);
    IOM("reopen", reopen, -1);       IOM("pid", pid, 0);
    IOM("dup", dup, 0);              IOM("clone", clone, -1);
    IOM("__init_fd", init_fd, -1);
    IOM("ioctl", ioctl, -1);   IOM("fcntl", fcntl, -1);
    IOM("binmode", binmode, 0);      IOM("ungetc", ungetc, 1);
    IOM("__io_set_univ", set_univ, 1); IOM("__io_wnl_reset", wnl_reset, 0); IOM("__io_set_xml", set_xml, 1);
    IOM("ungetbyte", ungetbyte, 1);
    IOM("syswrite", syswrite, 1);    IOM("sysread", sysread, -1);
    IOM("pread", pread, -1);         IOM("pwrite", pwrite, 2);
    IOM("readpartial", readpartial, -1);
    IOM("read_nonblock", read_nonblock, -1);
    IOM("__flock_nb", flock_nb, 1);
    IOM("write_nonblock", write_nonblock, -1);
    IOM("initialize", initialize, -1);
    IOM("lineno", lineno, 0);        IOM("lineno=", lineno_set, 1);
    IOM("close_on_exec?", close_on_exec_p, 0);
    IOM("close_on_exec=", close_on_exec_set, 1);
    IOM("wait_readable", wait_readable, -1);   /* POLL blop (builtins/thread.c) */
    IOM("wait_writable", wait_writable, -1);
    IOM("__io_poll", poll_raw, -1);
    IOM("__read_pending?", read_pending, 0);   /* io/wait's IO#wait: buffered bytes are ready */            /* 汎用 events poll (IO#wait 用) */
    korb_const_define_owned(c, korb_intern_lit(vm, "SEEK_SET", 8),  LONG2FIX(SEEK_SET), io_cls);
    korb_const_define_owned(c, korb_intern_lit(vm, "SEEK_CUR", 8),  LONG2FIX(SEEK_CUR), io_cls);
    korb_const_define_owned(c, korb_intern_lit(vm, "SEEK_END", 8),  LONG2FIX(SEEK_END), io_cls);
    korb_const_define_owned(c, korb_intern_lit(vm, "SEEK_DATA", 9), LONG2FIX(3), io_cls);
    korb_const_define_owned(c, korb_intern_lit(vm, "SEEK_HOLE", 9), LONG2FIX(4), io_cls);
    /* File inherits IO's class methods. */
    const korb_value io_sing = korb_obj_singleton(c, slots + 1, io_cls).value;
    korb_class_def_cfn(c, io_sing, "__puts_array", korb_m_io_s_puts_array, 1);
    korb_class_def_cfn_blk(c, io_sing, "open", korb_m_io_s_open, -1);
    korb_class_def_cfn(c, io_sing, "read",      korb_m_file_read,      -1);
    korb_class_def_cfn(c, io_sing, "binread",   korb_m_file_binread,   -1);
    korb_class_def_cfn(c, io_sing, "write",     korb_m_file_write,     -1);
    korb_class_def_cfn(c, io_sing, "binwrite",  korb_m_file_binwrite,     -1);
    korb_class_def_cfn(c, io_sing, "readlines", korb_m_file_readlines, -1);
    korb_class_def_cfn_blk(c, io_sing, "foreach", korb_m_file_foreach, -1);
    korb_class_def_cfn(c, io_sing, "select",    korb_m_io_s_select,    -1);   /* POLL blop (thread.c) */
    korb_class_def_cfn_blk(c, io_sing, "pipe",  korb_m_io_s_pipe,      -1);
    korb_class_def_cfn(c, io_sing, "sysopen",   korb_m_io_s_sysopen,   -1);
    korb_class_def_cfn(c, io_sing, "__openpty", korb_m_io_s_openpty,   -1);
    korb_class_def_cfn_blk(c, io_sing, "new",   korb_m_io_s_new,       -1);
    korb_class_def_cfn_blk(c, io_sing, "for_fd", korb_m_io_s_new_fd, -1);
#undef IOM
#undef IOB
    /* reparent File under IO so File.open's instances inherit these methods.
     * Re-fetch IO from the (rooted) const table: the `io_cls` C local was cached
     * at line ~430 and the korb_obj_singleton allocations above can move the IO
     * class under a moving GC, leaving `io_cls` stale — writing that stale value
     * into File.superclass loses the edge under STRESS+PURGE. */
    const korb_value file_cls = korb_const_get(vm, korb_intern_lit(vm, "File", 4));
    const korb_value io_cls_live = korb_const_get(vm, korb_intern_lit(vm, "IO", 2));
    if (KORB_CLASS_P(file_cls) && KORB_CLASS_P(io_cls_live)) {
        ARO_STORE(c, VAL2CLASS(file_cls), (korb_value *)(uintptr_t)&VAL2CLASS(file_cls)->superclass, io_cls_live);   /* GC edge: barriered write */
        korb_caches_flush(vm);
        slots[3] = korb_obj_singleton(c, slots + 4, file_cls).value;
        /* File's singleton was built back in file.c, while File still inherited
         * from Object, so its metaclass still points at Object's singleton and
         * File.for_fd / File.sysopen / File.pipe would miss.  Re-parent the
         * metaclass to match the class re-parenting above. */
        slots[4] = korb_obj_singleton(c, slots + 5, korb_const_get(vm, korb_intern_lit(vm, "IO", 2))).value;
        ARO_STORE(c, VAL2CLASS(slots[3]), (korb_value *)(uintptr_t)&VAL2CLASS(slots[3])->superclass, slots[4]);
        korb_caches_flush(vm);
        const korb_value fsing = slots[3];
        korb_class_def_cfn_blk(c, fsing, "new", korb_m_file_new, -1);     /* File.new = open, a block only warns */
        korb_class_def_cfn(c, file_cls, "initialize", korb_m_file_initialize, -1);
        korb_class_def_cfn(c, file_cls, "truncate", korb_m_io_truncate, 1);   /* File#truncate: IO has none (CRuby) */
        { struct korb_method *const mi = korb_class_own_method(file_cls, korb_intern_lit(vm, "initialize", 10));
          if (mi) mi->visibility = 1; }                /* #initialize is private */
    }
    for (uint32_t i = 0; i < KORB_RACTOR_STDIO_COUNT; i++) {
        slots[1] = korb_io_std_object(c, slots + 1, slots[0], i, true).value;
        const char *const gv = korb_ractor_stdio[i].gvar, *const name = korb_ractor_stdio[i].name;
        korb_const_define(c, korb_intern(vm, gv, (uint32_t)strlen(gv)), slots[1]);
        korb_const_define(c, korb_intern(vm, name, (uint32_t)strlen(name)), slots[1]);
        if (korb_ractor_stdio[i].mode & 2)
            ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_DEFAULT_IO;
    }
    {   /* IO includes File::Constants too (IO::SEEK_SET, IO::RDONLY, ...) */
        const korb_value filec = korb_const_get(vm, korb_intern_lit(vm, "File", 4));
        const uint32_t ci = KORB_CLASS_P(filec)
                              ? korb_const_index_owned(vm, korb_intern_lit(vm, "Constants", 9), filec) : UINT32_MAX;
        if (ci != UINT32_MAX) {
            slots[1] = vm->const_vals[ci];
            slots[2] = korb_const_get(vm, korb_intern_lit(vm, "IO", 2));
            if (KORB_CLASS_P(slots[2])) (void)korb_do_include(c, slots + 3, slots[2], KORB_SLICE_MAKE(&slots[1], 1));
        }
    }
}
