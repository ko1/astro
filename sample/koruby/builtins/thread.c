/* koruby — thread.c: green threads (Ruby Thread), #included into
 * korb_runtime.c's TU after fiber.c (reuses its stack-size constants).
 *
 * Phase 1 (docs/io_design.md): native thread 1 本 + green thread M 本の協調
 * スケジューリング。切替点は blocking 操作 (M1: #join / Thread.pass) のみ。
 * 全 mutable 状態と GC roots は libc-stable な struct korb_thread に置き、
 * vm->thread_list 経由で AROH_VISIT_ROOTS が scan する (suspend 中の value
 * stack 含む)。KorbThread heap object は薄い可動 handle。
 *
 * 制約 (M1):
 *  - Fiber の中からの thread 切替: 走っている fiber の stack top を fiber 側
 *    (vslots_top) に、thread 側には root stack と running_fiber を退避する
 *    (korb_thread_ctx_save / ctx_load)。GC は fiber_list 経由で fstate 1/2 の
 *    非稼働 fiber を全部 scan する。
 *  - Thread#join(timeout) / #kill(実行中) / sleep 連携は M2/M3 (blop 層)。
 *  - dead thread の stack は未回収 (M2 で reap; rep 自体は意図的に不滅)。 */

/* ==== blop 層 — blocking operations (docs/io_design.md) ====================
 * 唯一の suspension point は korb_blop_wait。M2 実装範囲: TIMER (sleep /
 * join timeout) + pump (poll(2) ベース)。POLL/READ/WRITE の fd 系は M3。 */

enum korb_blop_kind  { KORB_BLOP_POLL, KORB_BLOP_READ, KORB_BLOP_WRITE, KORB_BLOP_TIMER, KORB_BLOP_CFUNC };
enum korb_blop_flags { KORB_BLOP_F_TIMEOUT = 1, KORB_BLOP_F_DONE = 2,
                       KORB_BLOP_F_DEADLOCKABLE = 4 /* Mutex#sleep forever: only another thread can end it */,
                       KORB_BLOP_F_SPURIOUS_OK = 8  /* Mutex#sleep: may return after a signal (the caller rechecks) */,
                       KORB_BLOP_F_ENGRES = 16      /* the engine's result (eng_ready) wins: a READ that got bytes before it was cancelled */ };

static void korb_thread_runq_push(struct korb_vm *vm, struct korb_thread *t);   /* fwd (下の scheduler 節) */
static RESULT korb_bi_exit(CTX *c, korb_value *slots, korb_slice args);            /* fwd (korb_runtime.c) */
static RESULT korb_thread_tmo_arg(CTX *c, korb_value *slots, korb_value v, double *out);  /* fwd (下の IO 節) */

#include "blop_engine.h"   /* the engine's record type (make BLOP=poll|epoll|uring) */
struct korb_blop {
    uint8_t  kind, flags;
    struct timespec deadline;         /* 絶対時刻 (CLOCK_MONOTONIC)。F_TIMEOUT 時有効 */
    ssize_t  result;                  /* 完了時: TIMER 0=満了 / -ETIMEDOUT / -ECANCELED */
    struct korb_thread *waiter;
    struct korb_blop *bl_prev, *bl_next;   /* vm->blop_pending 双方向リスト */
    struct korb_blop *tm_prev, *tm_next;   /* vm->blop_timed (F_TIMEOUT のものだけ) */
    union {                           /* op 固有 (M3 で使用) */
        struct { struct pollfd *fds; nfds_t nfds; }             poll;
        struct { int fd; void *buf; size_t len; int64_t off; }  rw;
        struct { void *(*fn)(void *); void *arg;
                 void  (*ubf)(void *); void *ubf_arg; }         cfunc;
    } u;
    KORB_BLOP_ENG_FIELDS
};
static void korb_blop_post(struct korb_vm *vm, struct korb_blop *b, ssize_t result);   /* fwd: the engine posts */
#include "blop_engine.h"

static void
korb_blop_now(struct timespec *ts)
{
    clock_gettime(CLOCK_MONOTONIC, ts);
}

#define KORB_TIME_QUANTUM_NS 100000000ull   /* CRuby's TIME_QUANTUM_MSEC (100) */
/* coarse (a few ms) is plenty for a 100ms slice and costs no syscall */
static uint64_t
korb_mono_coarse_ns(void)
{
    struct timespec ts;
#ifdef CLOCK_MONOTONIC_COARSE
    clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* deadline = now + sec (秒は double) */
static void
korb_blop_deadline_in(struct korb_blop *b, double sec)
{
    struct timespec now; korb_blop_now(&now);
    double whole = 0.0, frac = 0.0;
    if (sec > 1e12) sec = 1e12;             /* (long)1e300 is UB; ~31000 years is "forever" for a deadline */
    frac = sec - (double)(long)sec; whole = (double)(long)sec;
    b->deadline.tv_sec  = now.tv_sec + (time_t)whole;
    b->deadline.tv_nsec = now.tv_nsec + (long)(frac * 1e9);
    if (b->deadline.tv_nsec >= 1000000000L) { b->deadline.tv_sec++; b->deadline.tv_nsec -= 1000000000L; }
    b->flags |= KORB_BLOP_F_TIMEOUT;
}

static bool
korb_blop_deadline_passed(const struct korb_blop *b, const struct timespec *now)
{
    if (!(b->flags & KORB_BLOP_F_TIMEOUT)) return false;
    return now->tv_sec > b->deadline.tv_sec ||
           (now->tv_sec == b->deadline.tv_sec && now->tv_nsec >= b->deadline.tv_nsec);
}

static void korb_timer_start(struct korb_vm *vm);   /* below: the thread that raises interrupt_flag while others wait */
static inline void korb_sched_refresh(struct korb_vm *vm) {
    vm->ctx->sched_busy = vm->runq_head != NULL || vm->blop_npending != 0;
    if (vm->ctx->sched_busy) korb_timer_start(vm);
}

/* engine への登録 (M2: pending リストに繋ぐだけ; fd 系の kernel 登録は M3) */
static void
korb_blop_prep(struct korb_vm *vm, struct korb_blop *b)
{
    b->flags &= (uint8_t)~KORB_BLOP_F_DONE;
    b->bl_prev = NULL; b->bl_next = vm->blop_pending;
    if (vm->blop_pending) vm->blop_pending->bl_prev = b;
    vm->blop_pending = b;
    vm->blop_npending++;
    if (b->flags & KORB_BLOP_F_TIMEOUT) {
        b->tm_prev = NULL; b->tm_next = vm->blop_timed;
        if (vm->blop_timed) vm->blop_timed->tm_prev = b;
        vm->blop_timed = b;
    }
    korb_blop_eng_add(vm, b);
    korb_sched_refresh(vm);
}

/* 完了: 登録を外し result を書き、waiter を runnable に (二重 wake は state 検査で冪等) */
static void
korb_blop_post(struct korb_vm *vm, struct korb_blop *b, ssize_t result)
{
    if (b->flags & KORB_BLOP_F_DONE) return;
    korb_blop_eng_del(vm, b);
#if KORB_BLOP_ENGINE
    if (UNLIKELY(b->flags & KORB_BLOP_F_ENGRES)) { b->flags &= (uint8_t)~KORB_BLOP_F_ENGRES; result = b->eng_ready; }
#endif
    if (b->bl_prev) b->bl_prev->bl_next = b->bl_next; else vm->blop_pending = b->bl_next;
    if (b->bl_next) b->bl_next->bl_prev = b->bl_prev;
    b->bl_prev = b->bl_next = NULL;
    if (b->flags & KORB_BLOP_F_TIMEOUT) {
        if (b->tm_prev) b->tm_prev->tm_next = b->tm_next; else vm->blop_timed = b->tm_next;
        if (b->tm_next) b->tm_next->tm_prev = b->tm_prev;
        b->tm_prev = b->tm_next = NULL;
    }
    vm->blop_npending--;
    korb_sched_refresh(vm);
    b->result = result;
    b->flags |= KORB_BLOP_F_DONE;
    struct korb_thread *const w = b->waiter;
    if (w && w->state == KORB_TH_PENDED) { w->state = KORB_TH_READY; korb_thread_runq_push(vm, w); }
}

static void
korb_blop_cancel(struct korb_vm *vm, struct korb_blop *b, int neg_errno)
{
    korb_blop_post(vm, b, neg_errno);
}

/* 期限切れ deadline を post。戻り値: post した数 */
static int
korb_blop_expire(struct korb_vm *vm)
{
    if (vm->blop_timed == NULL) return 0;   /* no deadline waiting: no clock read per pump (railsbench: 17k per iteration) */
    struct timespec now; korb_blop_now(&now);
    int posted = 0;
    for (struct korb_blop *b = vm->blop_timed, *nx; b; b = nx) {
        nx = b->tm_next;
        if (korb_blop_deadline_passed(b, &now)) {
            korb_blop_post(vm, b, b->kind == KORB_BLOP_TIMER ? 0 : -ETIMEDOUT);
            posted++;
        }
    }
    return posted;
}

/* fd を閉じる側から: その fd で park している POLL blop を POLLNVAL で叩き起こす
 * (waiter は syscall をやり直して EBADF を見る)。閉じるだけでは poll(2) が
 * POLLNVAL を返すことに頼ることになり、番号が別の fd に再利用された瞬間に
 * 永久に起きなくなる。 */
static void korb_blop_wake_fd(struct korb_vm *vm, int fd)
{
    if (fd < 0) return;
    korb_blop_eng_closed(vm, fd);
    for (struct korb_blop *b = vm->blop_pending, *nx; b; b = nx) {
        nx = b->bl_next;
        if (b->kind == KORB_BLOP_READ && b->u.rw.fd == fd) { korb_blop_post(vm, b, -EBADF); continue; }
        if (b->kind != KORB_BLOP_POLL) continue;
        ssize_t hit = 0;
        for (nfds_t i = 0; i < b->u.poll.nfds; i++)
            if (b->u.poll.fds[i].fd == fd) { b->u.poll.fds[i].revents = POLLNVAL; hit++; }
        if (hit) korb_blop_post(vm, b, hit);
    }
}

/* pending signal で main thread を runnable にする。ここでは Ruby は動かせないので、
 * 起こすだけ — 配送は起きた側の check point (korb_blop_wait → check_ints)。
 * CRuby は trap handler を main thread でしか走らせない (他の thread は配送しない)。
 * thread 未起動なら待っているのは main だけ。戻り値: 起こした数。 */
static int
korb_blop_signal_wake(struct korb_vm *vm)
{
    struct korb_thread *t = vm->main_thread;
    if (t == NULL)
        for (const struct korb_blop *b = vm->blop_pending; b && t == NULL; b = b->bl_next)
            if (b->waiter && b->waiter->state == KORB_TH_PENDED) t = b->waiter;
    if (t == NULL || t->state != KORB_TH_PENDED) return 0;
    if (t->blop) korb_blop_post(vm, t->blop, -EINTR);   /* wait 側が配送後に待ち直す */
    else { t->state = KORB_TH_READY; korb_thread_runq_push(vm, t); }
    return 1;
}

/* pump: 完了回収。block=1 なら fd readiness / 次の deadline まで native に眠る —
 * scheduler idle が呼ぶ、native thread が眠る唯一の場所。戻り値: post した数。
 * POLL blop の pollfd 群を 1 本の poll(2) に束ね、revents を書き戻して post。 */
static int
korb_blop_pump(struct korb_vm *vm, int block)
{
    int posted = korb_blop_expire(vm);
    if (UNLIKELY(vm->sig_caught != 0)) posted += korb_blop_signal_wake(vm);   /* reaped before a context switch */
    /* 眠る側だけ signalfd を見る: blocked signal は poll(2) から見えないので、
     * これが無いと trap 済みプロセスの sleep が kill(2) を寝過ごす。 */
    sigset_t sig_old;
    const bool sig_armed = block && korb_signal_sleep_begin(vm, &sig_old);
    const int sigfd = block ? korb_signal_wait_fd(vm) : -1;
    /* 眠る長さ: 既に post 済み or 非 block なら 0、それ以外は最短 deadline (無ければ無期限)。
     * ns で持つ: ms に切り捨てると残り 1 ms 未満が poll(0) の空回りになる */
    int64_t wait_ns = 0;
    if (!posted && block) {
        wait_ns = -1;
        struct timespec now; korb_blop_now(&now);
        for (const struct korb_blop *b = vm->blop_timed; b; b = b->tm_next) {
            int64_t d = (int64_t)(b->deadline.tv_sec - now.tv_sec) * 1000000000
                      + (b->deadline.tv_nsec - now.tv_nsec);
            if (d < 0) d = 0;
            if (wait_ns < 0 || d < wait_ns) wait_ns = d;
        }
    }
#if KORB_BLOP_ENGINE
    if (KORB_BLOP_ENG_ON(vm)) {                     /* the kernel holds the registrations: collect what is ready */
        bool sig_ready_e = false;
        posted += korb_blop_eng_wait(vm, wait_ns, sigfd, &sig_ready_e);
        if (sig_armed) korb_signal_sleep_end(vm, &sig_old);
        posted += korb_blop_expire(vm);
        if (sig_ready_e) posted += korb_blop_signal_wake(vm);
        return posted;
    }
#endif
    /* fd 収集 (POLL blops) */
    nfds_t total = (sigfd >= 0) ? 1 : 0;
    for (const struct korb_blop *b = vm->blop_pending; b; b = b->bl_next)
        if (b->kind == KORB_BLOP_POLL) total += b->u.poll.nfds;
    struct pollfd sbuf[64];
    struct pollfd *pf = (total <= 64) ? sbuf : malloc(sizeof(*pf) * total);
    if (!pf) abort();
    nfds_t k = 0;
    if (sigfd >= 0) { pf[0].fd = sigfd; pf[0].events = POLLIN; pf[0].revents = 0; k = 1; }
    const nfds_t fd0 = k;
    for (const struct korb_blop *b = vm->blop_pending; b; b = b->bl_next)
        if (b->kind == KORB_BLOP_POLL)
            for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
                pf[k] = b->u.poll.fds[i]; pf[k].revents = 0; k++;
            }
    if (total == 0 && wait_ns == 0) {
        if (sig_armed) korb_signal_sleep_end(vm, &sig_old);
        if (pf != sbuf) free(pf);
        return posted;
    }
#ifdef __wasi__
    const int rc = poll(pf, total, wait_ns < 0 ? -1 : (int)((wait_ns + 999999) / 1000000));   /* no ppoll: round up */
#else
    const struct timespec wts = { (time_t)(wait_ns / 1000000000), (long)(wait_ns % 1000000000) };
    const int rc = ppoll(pf, total, wait_ns < 0 ? NULL : &wts, NULL);
#endif
    if (sig_armed) korb_signal_sleep_end(vm, &sig_old);
    /* signal の起床は revents 書き戻しの後: blop を list から外すと pf[] の
       index 対応が崩れる */
    const bool sig_ready = (rc > 0 && sigfd >= 0 && pf[0].revents != 0);
    if (rc > 0) {                                   /* revents を各 blop に書き戻し */
        k = fd0;
        for (struct korb_blop *b = vm->blop_pending, *nx; b; b = nx) {
            nx = b->bl_next;
            if (b->kind != KORB_BLOP_POLL) continue;
            int ready = 0;
            for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
                b->u.poll.fds[i].revents = pf[k + i].revents;
                if (pf[k + i].revents) ready++;
            }
            k += b->u.poll.nfds;
            if (ready) { korb_blop_post(vm, b, ready); posted++; }
        }
    }
    if (pf != sbuf) free(pf);
    posted += korb_blop_expire(vm);
    if (sig_ready) posted += korb_blop_signal_wake(vm);
    return posted;
}

/* Collect finished timers / ready fds without sleeping, at a yield point.  With
 * others runnable the run queue never drains, so without this two spinning
 * threads starve every sleeper; that case is rate-limited to once a millisecond. */
static void
korb_blop_pump_at_yield(struct korb_vm *vm)
{
    if (vm->blop_npending == 0) return;
    if (vm->runq_head != NULL) {
        struct timespec now; korb_blop_now(&now);
        const int64_t ns = (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
        if (ns < vm->blop_next_poll_ns) return;
        vm->blop_next_poll_ns = ns + 1000000;
    }
    (void)korb_blop_pump(vm, 0);
}

/* POLL blop 1 発: fds (stable メモリ) の readiness を待つ。timeout_sec < 0 =
 * 無期限。*out_ready = ready fd 数 (0 = timeout)。per-fd 結果は fds[i].revents。 */
static RESULT korb_blop_wait(CTX *c, korb_value *slots, struct korb_blop *b);   /* fwd */
static RESULT
korb_blop_poll_wait(CTX *c, korb_value *slots, struct pollfd *fds, nfds_t nfds,
                    double timeout_sec, ssize_t *out_ready)
{
    if (timeout_sec == 0.0) {                       /* poll(2) with a zero timeout: one probe, no parking */
        int n;
        do { n = poll(fds, nfds, 0); } while (n < 0 && errno == EINTR);
        *out_ready = (n > 0) ? n : 0;
        return RESULT_OK(KORB_NIL);
    }
    struct korb_blop b; memset(&b, 0, sizeof b);
    b.kind = KORB_BLOP_POLL;
    b.u.poll.fds = fds; b.u.poll.nfds = nfds;
    if (timeout_sec >= 0) korb_blop_deadline_in(&b, timeout_sec);
    CHECK(korb_blop_wait(c, slots, &b));
    *out_ready = (b.result > 0) ? b.result : 0;     /* -ETIMEDOUT / -ECANCELED → 0 */
    return RESULT_OK(KORB_NIL);
}

#if KORB_BLOP_ENGINE == 2
/* READ blop (uring engine only, korb_blop_rw_ok): up to `len` bytes of `fd` through the ring.  The bytes are copied to
 * dst(arg) once this thread runs again (asked then: a String's buffer may have moved while parked).  *out = bytes,
 * 0 = EOF, or -errno (-ETIMEDOUT past timeout_sec >= 0). */
static RESULT
korb_blop_read_wait(CTX *c, korb_value *slots, int fd, size_t len, double timeout_sec, void *(*dst)(void *), void *arg, ssize_t *out)
{
    struct korb_blop b; memset(&b, 0, sizeof b);
    b.kind = KORB_BLOP_READ;
    b.u.rw.fd = fd; b.u.rw.buf = NULL; b.u.rw.len = len; b.u.rw.off = -1;
    if (timeout_sec >= 0) korb_blop_deadline_in(&b, timeout_sec);
    const RESULT r = korb_blop_wait(c, slots, &b);
    const bool ok = r.state == KORB_NORMAL && b.result > 0;
    korb_blop_rw_take(c->vm, &b, ok ? dst(arg) : NULL, ok ? (size_t)b.result : 0);   /* an interrupt drops the bytes */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    *out = b.result;
    return RESULT_OK(KORB_NIL);
}
#endif

/* ---- ThreadError (const-only class) -------------------------------------- */
static RESULT
korb_raise_thread_error(CTX *c, korb_value *slots, const char *msg)
{
    const korb_value cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "ThreadError", 11));
    slots[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "%s", msg);
    if (KORB_CLASS_P(slots[0]) && KORB_EXC_P(r.value))
        korb_exc_class_set(c, VAL2EXC(r.value), slots[0]);
    return r;
}

/* ---- run queue (READY FIFO) ---------------------------------------------- */
static void
korb_thread_runq_push(struct korb_vm *vm, struct korb_thread *t)
{
    t->rq_next = NULL;
    if (vm->runq_tail) vm->runq_tail->rq_next = t; else vm->runq_head = t;
    vm->runq_tail = t;
    vm->ctx->sched_busy = 1;
    korb_timer_start(vm);
}

/* t の #join 待ちを全員起こす。既に runnable な待ち手は queue に入れ直さない:
 * 二重 push は runq を切り詰めて、後ろの thread を丸ごと落とす。 */
static void
korb_thread_joiners_wake(struct korb_vm *vm, struct korb_thread *t)
{
    for (struct korb_thread *j = t->joiners, *nx; j; j = nx) {
        nx = j->join_next;
        j->join_next = NULL;
        if (j->state != KORB_TH_PENDED) continue;      /* 割り込み等で既に起きている */
        j->state = KORB_TH_READY;
        korb_thread_runq_push(vm, j);
    }
    t->joiners = NULL;
}

/* A killed-before-start thread's rep is freed once its handle is gone, so it must not stay on the queue. */
static void
korb_thread_runq_remove(struct korb_vm *const vm, struct korb_thread *const t)
{
    struct korb_thread *prev = NULL;
    for (struct korb_thread *q = vm->runq_head; q != NULL; prev = q, q = q->rq_next) {
        if (q != t) continue;
        if (prev) prev->rq_next = t->rq_next; else vm->runq_head = t->rq_next;
        if (vm->runq_tail == t) vm->runq_tail = prev;
        t->rq_next = NULL;
        korb_sched_refresh(vm);
        return;
    }
}

static struct korb_thread *
korb_thread_runq_pop(struct korb_vm *vm)
{
    for (;;) {
        struct korb_thread *t = vm->runq_head;
        if (t == NULL) return NULL;
        vm->runq_head = t->rq_next;
        if (vm->runq_head == NULL) vm->runq_tail = NULL;
        korb_sched_refresh(vm);
        t->rq_next = NULL;
        if (t->state != KORB_TH_DEAD) return t;   /* killed-before-start: skip */
    }
}

/* ---- boot: main thread rep (lazy, first Thread API use) ------------------ */
static struct korb_thread *
korb_thread_boot(CTX *c)
{
    struct korb_vm *const vm = c->vm;
    if (vm->cur_thread) return vm->cur_thread;
    struct korb_thread *m = calloc(1, sizeof *m);
    if (!m) { fprintf(stderr, "koruby: oom (thread rep)\n"); abort(); }
    vm->slice_start_ns = korb_mono_coarse_ns();   /* main's slice starts with the first thread */
    m->thval = KORB_NIL; m->args = KORB_NIL; m->blk = KORB_NIL; m->ractor = KORB_NIL;
    m->result = KORB_NIL; m->exc = KORB_NIL; m->tls = KORB_NIL; m->tvars = KORB_NIL;
    m->tl_gv[0] = m->tl_gv[1] = m->tl_gv[2] = KORB_NIL;
    m->name = KORB_NIL; m->pending_ints = KORB_NIL; m->tgroup = KORB_NIL;
    KORB_THREAD_REP_WB(c, m);   /* not ended: a no-op the codeql side_table_wb gate reads */
    /* main の stack base: fiber 内から boot されたら c->slots は fiber base なので
     * 保留し、最初の切替 (fiber 外が保証される) で埋める */
    if (vm->running_fiber == NULL) { m->vslots = c->slots; m->vslots_limit = c->slots_limit; }
    m->uctx = calloc(1, sizeof(ucontext_t));
    if (!m->uctx) abort();
    m->int_masks = KORB_NIL;
    m->root_fiber = vm->root_fiber;
    m->state = KORB_TH_RUNNING; m->started = 1; m->roe = 1;
    m->next = vm->thread_list; vm->thread_list = m;
    vm->cur_thread = vm->main_thread = m;
    return m;
}

/* handle (KorbThread) を遅延生成して返す */
static RESULT
korb_thread_handle(CTX *c, korb_value *slots, struct korb_thread *t)
{
    if (t->thval == KORB_NIL) {
        KorbThread *h = korb_alloc(c, slots, sizeof(KorbThread), KORB_OBJ_THREAD);
        h->rep = t;
        t->thval = (korb_value)h;
    }
    return RESULT_OK(t->thval);
}

/* ---- context switch ------------------------------------------------------ */
/* c の stack tuple を t のものに載せ替える (t: これから走る thread) */
/* $_, $? and $~ are per thread but live in the global table: park the running
 * thread's pair at a switch-out and put the next thread's back.  Written in
 * place, not through korb_const_define (a switch must not flush const caches). */
static void
korb_tl_gvars_swap(CTX *c, struct korb_thread *const t, const bool save)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(vm->tl_gv_sym[0] == 0)) {
        vm->tl_gv_sym[0] = korb_intern_lit(vm, "$_", 2);
        vm->tl_gv_sym[1] = korb_intern_lit(vm, "$?", 2);
        vm->tl_gv_sym[2] = korb_intern_lit(vm, "$~", 2);
    }
    for (int k = 0; k < 3; k++) {
        const uint32_t idx = korb_const_index(vm, vm->tl_gv_sym[k]);
        if (save) { t->tl_gv[k] = idx != UINT32_MAX ? vm->const_vals[idx] : KORB_NIL; KORB_THREAD_REP_WB(c, t); }
        else if (idx != UINT32_MAX) vm->const_vals[idx] = t->tl_gv[k];
        else if (t->tl_gv[k] != KORB_NIL) korb_const_define(c, vm->tl_gv_sym[k], t->tl_gv[k]);
    }
}

static void
korb_thread_ctx_load(CTX *c, struct korb_thread *t)
{
    struct korb_vm *const vm = c->vm;
    const korb_value from = vm->cur_thread->ractor, to = t->ractor;
    if (UNLIKELY(from != to)) korb_ractor_gvars_switch(c, from, to);
    vm->cur_thread = t;
    KorbFiberRep *const f = t->saved_fiber;
    vm->slice_start_ns = korb_mono_coarse_ns();
    korb_tl_gvars_swap(c, t, false);
    if (!t->started) {                        /* 初走: 新品の stack */
        c->slots = t->vslots; c->slots_top = t->vslots;
        c->slots_limit = t->vslots_limit; c->slots_high_water = t->vslots;
        c->cstack_limit = (const char *)t->cstack + KORB_FIBER_CSTACK_MARGIN;
        vm->running_fiber = NULL; vm->main_slots = vm->main_slots_top = NULL;
    } else if (f != NULL) {                   /* fiber の中で suspend: fiber の stack tuple + root stack を戻す */
        c->slots = f->vslots; c->slots_top = f->vslots_top;
        c->slots_limit = f->vslots_limit; c->slots_high_water = f->vslots_hw;
        c->cstack_limit = (const char *)f->cstack + KORB_FIBER_CSTACK_MARGIN;
        vm->running_fiber = f;
        vm->main_slots = t->saved_base; vm->main_slots_top = t->saved_top;
        vm->main_slots_hw = t->saved_main_hw;
    } else {                                  /* 再開: suspend 時の tuple */
        c->slots = t->saved_base; c->slots_top = t->saved_top;
        c->slots_limit = t->vslots_limit; c->slots_high_water = t->saved_hw;
        c->cstack_limit = t->saved_cstack_limit;
        vm->running_fiber = NULL; vm->main_slots = vm->main_slots_top = NULL;
    }
    korb_re_sync_floor(c);                    /* astrogre の C-stack floor も切替 */
    korb_cstack_guard_switched(c);
    vm->root_fiber = t->root_fiber;
    korb_ff_sync(c);                          /* flip-flop の thread ごとの置き場 */           /* Fiber.current / storage は thread 毎 */
    /* backtrace: この thread の stack を指すので一緒に載せ替える (未開始なら空) */
    c->cfunc_link = t->started ? t->saved_cfunc_link : 0;
    c->cext_top = t->started ? t->saved_cext_top : NULL;     /* C extension frames live on this thread's C stack */
    c->cext_jmp = t->started ? t->saved_cext_jmp : NULL;
    c->carry_base = t->started ? t->saved_carry_base : NULL;
    c->carry_line_bits = t->started ? t->saved_carry_line_bits : 0;
    korb_scope_stacks_swap(c, &t->ss);        /* its own $! and $~ / cref / refinement save stacks */
}

/* 現 thread の stack tuple を退避する (yield_cpu の直前)。fiber の中なら走っている
 * fiber の top は fiber 側に置き (GC は fiber_list で scan)、thread 側は fiber
 * switch_in が park した root stack の範囲を持つ。 */
static void
korb_thread_ctx_save(CTX *c, struct korb_thread *cur, korb_value *slots)
{
    struct korb_vm *const vm = c->vm;
    KorbFiberRep *const f = vm->running_fiber;
    korb_tl_gvars_swap(c, cur, true);
    if (slots > c->slots_high_water) c->slots_high_water = slots;   /* hw covers the recorded top */
    cur->saved_fiber = f;
    cur->root_fiber = vm->root_fiber;
    if (f != NULL) {
        f->vslots_top = slots; f->vslots_hw = c->slots_high_water;
        cur->saved_base = vm->main_slots; cur->saved_top = vm->main_slots_top;
        cur->saved_hw = NULL; cur->saved_cstack_limit = NULL;
        cur->saved_main_hw = vm->main_slots_hw;
    } else {
        if (cur->vslots == NULL) {            /* boot が fiber 内だった main (遅延分) */
            cur->vslots = c->slots; cur->vslots_limit = c->slots_limit;
        }
        cur->saved_base = c->slots; cur->saved_top = slots;
        cur->saved_hw = c->slots_high_water; cur->saved_cstack_limit = c->cstack_limit;
    }
    korb_scope_stacks_swap(c, &cur->ss);
    cur->saved_cfunc_link = c->cfunc_link;
    cur->saved_cext_top = c->cext_top;
    cur->saved_cext_jmp = c->cext_jmp;
    cur->saved_carry_base = c->carry_base;
    cur->saved_carry_line_bits = c->carry_line_bits;
}

static void
korb_thread_deadlock_fatal(void)
{
    fprintf(stderr, "No live threads left. Deadlock? (fatal)\n");   /* CRuby's fatal */
    exit(1);
}
static RESULT korb_thread_interrupt(CTX *c, korb_value *slots, struct korb_thread *t, korb_value exc);
static RESULT korb_m_thread_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a);        /* fwd */
static RESULT korb_m_thread_backtrace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
/* CRuby raises `fatal` in the main thread, so its ensure / at_exit run.  An
 * interrupt main has not taken (masked) means nothing can change any more. */
static void
korb_thread_deadlock(CTX *c, korb_value *slots)
{
    struct korb_thread *const main = c->vm->main_thread;
    if (main == NULL || main->state == KORB_TH_DEAD
        || (main->pending_ints != KORB_NIL && VAL2ARY(main->pending_ints)->len > 0)) korb_thread_deadlock_fatal();
    const korb_value cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "fatal", 5));
    slots[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    uint32_t n = 0;
    for (const struct korb_thread *t = c->vm->thread_list; t; t = t->next) n += t->state != KORB_TH_DEAD;
    /* CRuby's thread dump: each live thread (main first) as #inspect shows it, then where it waits */
    char *dump = NULL; size_t dsz = 0;
    FILE *const ms = open_memstream(&dump, &dsz);
    if (ms == NULL) korb_thread_deadlock_fatal();
    fprintf(ms, "%u threads, %u sleeps current:%p main thread:%p\n", n, n, (const void *)c->vm->cur_thread, (const void *)main);
    for (int pass = 0; pass < 2; pass++)
        for (const struct korb_thread *t = c->vm->thread_list; t; t = t->next) {
            if (t->state == KORB_TH_DEAD || (pass == 0) != (t == main) || !KORB_THREAD_P(t->thval)) continue;
            slots[1] = t->thval;
            const RESULT ir = korb_m_thread_to_s(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(NULL, 0));
            if (ir.state == KORB_NORMAL && KORB_STRING_P(ir.value))
                fprintf(ms, "* %.*s\n", (int)VAL2STR(ir.value)->len, korb_str_ptr(VAL2STR(ir.value)));
            RESULT br;
            if (t == c->vm->cur_thread && c->cfunc_link != 0) {   /* the one that found the deadlock: its live frames */
                const uint32_t d = korb_frames_snapshot_at(c, c->slots, c->slots_limit, korb_flink_ptr(c->cfunc_link), 0, NULL);
                br = d > 0 ? korb_caller_ary(c, slots + 2, d, 0, d) : RESULT_OK(KORB_NIL);
            }
            else br = korb_m_thread_backtrace(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(NULL, 0));
            if (br.state != KORB_NORMAL || !KORB_ARRAY_P(br.value)) continue;
            slots[2] = br.value;
            for (uint32_t i = 0; i < VAL2ARY(slots[2])->len; i++) {
                const korb_value fl = korb_ary_ptr(VAL2ARY(slots[2]))[i];
                if (KORB_STRING_P(fl)) fprintf(ms, "   %.*s\n", (int)VAL2STR(fl)->len, korb_str_ptr(VAL2STR(fl)));
            }
        }
    fclose(ms);
    const RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "No live threads left. Deadlock?\n%s", dump ? dump : "");
    free(dump);
    if (!KORB_CLASS_P(slots[0]) || !KORB_EXC_P(r.value)) korb_thread_deadlock_fatal();
    korb_exc_class_set(c, VAL2EXC(r.value), slots[0]);
    if (korb_thread_interrupt(c, slots, main, r.value).state != KORB_NORMAL) korb_thread_deadlock_fatal();
}
/* Nothing left that could wake anyone: no pending blop, or only untimed
 * Mutex#sleep ones (Queue#pop, ConditionVariable#wait).  A bare Kernel#sleep is
 * not one of them — CRuby lets `sleep` wait forever. */
static bool
korb_blop_deadlocked(struct korb_vm *const vm)
{
    if (vm->ignore_deadlock) return false;
    korb_signal_park_pending(vm);            /* a trapped signal still pending in the kernel counts too */
    if (vm->sig_caught != 0) return false;   /* a signal is on its way to the main thread */
    for (const struct korb_blop *b = vm->blop_pending; b; b = b->bl_next)
        if (!(b->flags & KORB_BLOP_F_DEADLOCKABLE)) return false;
    return true;
}

static RESULT korb_m_thread_s_ignore_deadlock_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)self;
    c->vm->ignore_deadlock = KORB_TRUTHY(KORB_SLICE_GET(a, 0));
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}
/* 現 thread から離れる。呼び出し側が cur->state を設定済みであること
 * (Thread.pass: READY + runq_push 済 / #join: PENDED + joiners 登録済)。
 * `slots` = 生きた cursor (suspend 中の GC scan top)。
 * 他に走れる thread がいなければ: READY の cur はそのまま続行、
 * PENDED なら deadlock (M2 で blop pump に置き換わる)。 */
static void korb_thread_reap_pending(struct korb_vm *vm);   /* fwd */
static RESULT
korb_thread_yield_cpu(CTX *c, korb_value *slots)
{
    struct korb_vm *const vm = c->vm;
    struct korb_thread *const cur = vm->cur_thread;
    struct korb_thread *next = korb_thread_runq_pop(vm);
    if (next == NULL) {
        if (cur->state == KORB_TH_READY) { cur->state = KORB_TH_RUNNING; return RESULT_OK(KORB_NIL); }
        /* PENDED で他に runnable 無し: blop の完了を pump で待つ (native thread が
         * 眠る唯一の場所)。待てる blop も無ければ本物の deadlock。 */
        for (;;) {
            if (korb_blop_deadlocked(vm)) {       /* wakes main with `fatal` */
                korb_thread_deadlock(c, slots);
                if ((next = korb_thread_runq_pop(vm)) != NULL) break;
                continue;
            }
            korb_blop_pump(vm, 1);
            next = korb_thread_runq_pop(vm);
            if (next) break;
        }
    }
    if (next == cur) { cur->state = KORB_TH_RUNNING; return RESULT_OK(KORB_NIL); }   /* 自分の blop が完了 / 自分だけが runnable（fctx は自分へ切り替えられない） */
    korb_thread_ctx_save(c, cur, slots);
    next->state = KORB_TH_RUNNING;
    korb_thread_ctx_load(c, next);
    const uint32_t mask_gen = vm->sigmask_gen;
    cur->mask_gen = mask_gen;
    if (next->mask_gen != mask_gen) korb_signal_park_pending(vm);   /* next's saved mask predates a trap */
    if (korb_fctx_on(vm)) korb_fctx_switch(&cur->fsp, next->fsp);
    else swapcontext((ucontext_t *)cur->uctx, (ucontext_t *)next->uctx);
    korb_sigmask_resume(vm, mask_gen);
    korb_thread_reap_pending(vm);
    /* === 再開: 切替元が我々の saved_* を c に載せてから swap してきている === */
    return RESULT_OK(KORB_NIL);
}

/* A dead thread's value stack, native stack and context.  Never the stack we
 * run on: a thread that ran is reaped by the next one (korb_thread_reap_pending). */
static void
korb_thread_free_stacks(struct korb_vm *const vm, struct korb_thread *const t, korb_value *const hw)
{
    if (t->cstack == NULL) return;                      /* main: the process stack */
    korb_stacks_give(vm, t->vslots, hw, t->cstack, t->uctx);
    t->vslots = NULL; t->vslots_limit = NULL; t->cstack = NULL; t->uctx = NULL;
    free(t->ff.bits); t->ff.bits = NULL; t->ff.n = 0;
}
static void
korb_thread_reap_pending(struct korb_vm *const vm)
{
    struct korb_thread *const t = vm->reap_thread;
    if (t == NULL) return;
    vm->reap_thread = NULL;
    korb_thread_free_stacks(vm, t, t->saved_hw);
}

/* dead thread からの離脱 (状態保存なし)。戻らない。 */
static void
korb_thread_exit_switch(CTX *c)
{
    struct korb_vm *const vm = c->vm;
    struct korb_thread *next = korb_thread_runq_pop(vm);
    while (next == NULL) {                         /* 残りは全員 blop 待ち → pump */
        if (korb_blop_deadlocked(vm)) { korb_thread_deadlock(c, c->slots); next = korb_thread_runq_pop(vm); continue; }   /* wakes main */
        korb_blop_pump(vm, 1);
        next = korb_thread_runq_pop(vm);
    }
    next->state = KORB_TH_RUNNING;
    korb_thread_ctx_load(c, next);
    if (next->mask_gen != vm->sigmask_gen) korb_signal_park_pending(vm);
    if (korb_fctx_on(vm)) { void *gone; korb_fctx_switch(&gone, next->fsp); }   /* never returns */
    setcontext((ucontext_t *)next->uctx);     /* never returns */
}

/* ==== 割り込み (Thread#raise / #kill) ======================================
 * pending_ints (Array) に例外 korb_value (kill は KORB_FALSE マーカ) を積み、対象が
 * PENDED なら blop cancel / 直接 unpark で蹴り起こす。配送は check_ints
 * (blop_wait 戻り・join/pass/stop の wake 直後) — RUBY_VM_CHECK_INTS 相当。
 * Phase 1 は発行側も green thread なので対象が RUNNING のことはない。 */

/* Thread#kill の unwind payload: 例外でない即値なので rescue に掛からず $! も
 * 変えない (CRuby の TAG_FATAL 相当; ensure だけ走る)。Fiber#kill の KORB_UNDEF
 * とは別物 — fiber を貫いて thread 全体を畳む。 */
#define KORB_THREAD_KILL LONG2FIX(0x4b494c4c)

/* 自 thread を kill: main は exit(0) (CRuby)、他は aborting にして sentinel を投げる */
static RESULT
korb_thread_kill_raise(CTX *c, korb_value *slots)
{
    struct korb_thread *const cur = c->vm->cur_thread;
    if (cur == c->vm->main_thread) return korb_bi_exit(c, slots, KORB_SLICE_MAKE(slots, 0));
    cur->aborting = 1;
    return RESULT_RAISE_(KORB_THREAD_KILL);
}

/* 割り込みを積んで、対象が PENDED なら起こす。exc = 例外 korb_value / KORB_FALSE (kill)。
 * exc は caller が slots に root 済みであること。 */
static RESULT
korb_thread_interrupt(CTX *c, korb_value *slots, struct korb_thread *t, korb_value exc)
{
    struct korb_vm *const vm = c->vm;
    slots[0] = exc;
    if (t->pending_ints == KORB_NIL) {
        t->pending_ints = UNWRAP(korb_ary_new(c, slots + 1, 2));
        KORB_THREAD_REP_WB(c, t);
    }
    CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&t->pending_ints), slots[0]));
    if (t->state == KORB_TH_PENDED) {
        if (t->blop) korb_blop_cancel(vm, t->blop, -ECANCELED);   /* post が unpark する */
        else { t->state = KORB_TH_READY; korb_thread_runq_push(vm, t); }   /* stop / join 待ち */
    }
    return RESULT_OK(KORB_NIL);
}

/* handle_interrupt のマスク: 0 immediate / 1 on_blocking / 2 never。int_masks は
 * [klass, sym, ..., n] のフレーム列 (内側が末尾)。内側のフレームから見て最初に
 * 一致した klass が効く。kill マーカは CRuby と同じく Integer として照合する。 */
static int
korb_thread_int_mask_of(CTX *c, const struct korb_thread *t, korb_value exc)
{
    if (t->int_masks == KORB_NIL) return 0;
    const KorbArray *const ma = VAL2ARY(t->int_masks);
    const korb_value *const d = korb_ary_ptr(ma);
    const korb_value intcls = korb_const_get(c->vm, korb_intern_lit(c->vm, "Integer", 7));
    const uint32_t s_imm = korb_intern_lit(c->vm, "immediate", 9), s_blk = korb_intern_lit(c->vm, "on_blocking", 11);
    uint32_t i = ma->len;
    while (i > 0) {
        const uint32_t n = (uint32_t)FIX2LONG(d[i - 1]);
        const uint32_t base = i - 1 - 2 * n;
        for (uint32_t k = 0; k < n; k++) {
            const korb_value klass = d[base + 2 * k];
            const bool hit = exc == KORB_FALSE ? (KORB_CLASS_P(intcls) && KORB_CLASS_P(klass) && korb_class_le(intcls, klass))
                                               : KORB_CLASS_P(klass) && korb_exc_matches(c, exc, klass);   /* any key is accepted; only a class can match */
            if (!hit) continue;
            const uint32_t sym = (uint32_t)SYM2ID(d[base + 2 * k + 1]);
            return sym == s_imm ? 0 : sym == s_blk ? 1 : 2;
        }
        i = base;
    }
    return 0;
}

/* A signal's SignalException / Interrupt replaces the Thread#raise already queued and deliverable now (CRuby raises
 * that one first, then the signal's at once), so those are dropped. */
static RESULT korb_thread_sig_raise_replaces(CTX *c, const RESULT sr, const bool blocking) {
    struct korb_thread *const cur = c->vm->cur_thread;
    if (cur == NULL || cur->pending_ints == KORB_NIL || cur->defer_ints) return sr;
    const korb_value se = korb_const_get(c->vm, korb_intern_lit(c->vm, "SignalException", 15));
    if (!KORB_EXC_P(sr.value) || !KORB_CLASS_P(se) || !korb_class_le(VAL2EXC(sr.value)->exc_class, se)) return sr;
    KorbArray *const pa = VAL2ARY(cur->pending_ints);
    uint32_t k = 0;
    for (uint32_t i = 0; i < pa->len; i++) {
        const korb_value exc = korb_ary_ptr(pa)[i];
        const int m = exc == KORB_FALSE ? 2 : korb_thread_int_mask_of(c, cur, exc);   /* a kill is never replaced */
        if (m == 2 || (m == 1 && !blocking)) korb_ary_ptr(pa)[k++] = exc;   /* 要素移動のみ; 新 edge なし */
    }
    pa->len = k;
    return sr;
}
/* 配送点: マスクが許す最初の pending を取り出して RAISE で返す (無ければ NORMAL)。
 * blocking = この check 点が blocking 操作か (:on_blocking はそこでだけ配送)。 */
static RESULT
korb_thread_check_ints_at(CTX *c, korb_value *slots, bool blocking)
{
    /* Pending OS signals are delivered here too: they are blocked process-wide
     * (process.c) and only become visible when reaped at a check point. */
    {   const RESULT sr = korb_signal_deliver(c, slots);
        if (UNLIKELY(sr.state == KORB_RAISE)) return korb_thread_sig_raise_replaces(c, sr, blocking);
        CHECK(sr);   }
    CHECK(korb_fin_run_ready(c, slots));
    struct korb_thread *const cur = c->vm->cur_thread;
    if (cur == NULL || cur->pending_ints == KORB_NIL) return RESULT_OK(KORB_NIL);
    if (cur->defer_ints) return RESULT_OK(KORB_NIL);   /* __defer_ints 区間 (旧経路) */
    if (cur->sig_delivering && cur->in_trap == 0) return RESULT_OK(KORB_NIL);   /* the signal's own raise comes first */
    KorbArray *const pa = VAL2ARY(cur->pending_ints);
    for (uint32_t i = 0; i < pa->len; i++) {
        const korb_value exc = korb_ary_ptr(pa)[i];
        const int m = korb_thread_int_mask_of(c, cur, exc);
        if (m == 2 || (m == 1 && !blocking)) continue;
        memmove(&korb_ary_ptr(pa)[i], &korb_ary_ptr(pa)[i + 1],   /* 要素移動のみ; 新 edge なし */
                (size_t)(pa->len - i - 1) * sizeof(korb_value));
        pa->len--;
        if (exc == KORB_FALSE) return korb_thread_kill_raise(c, slots);
        /* Thread#raise の配送: 対象 thread 側でも #exception を呼ぶ (CRuby は
         * rb_make_exception 経由なので、caller / target の両方で呼ばれる)。 */
        slots[0] = exc;
        const RESULT er = korb_send(c, slots + 1, korb_intern_lit(c->vm, "exception", 9), 0, 0);
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        return RESULT_RAISE_(KORB_EXC_P(er.value) ? er.value : slots[0]);
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_thread_check_ints(CTX *c, korb_value *slots) { return korb_thread_check_ints_at(c, slots, true); }
static RESULT korb_thread_check_ints_nb(CTX *c, korb_value *slots) { return korb_thread_check_ints_at(c, slots, false); }

/* Thread#__int_mask_push(hash) / #__int_mask_pop — handle_interrupt のマスク
 * フレーム (prelude が検証済みの {Class => sym} Hash)。 */
static RESULT
korb_m_thread_int_mask_push(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    slots[0] = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_HASH_P(slots[0])))
        return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "unknown mask signature");
    if (t->int_masks == KORB_NIL) { t->int_masks = UNWRAP(korb_ary_new(c, slots + 1, 8)); KORB_THREAD_REP_WB(c, t); }   /* any Thread can be sent it */
    const uint32_t n = VAL2HASH(slots[0])->len;
    for (uint32_t i = 0; i < 2 * n; i++)                 /* Hash は slots[0] で rooted: 毎回読み直す */
        CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&t->int_masks), korb_hash_pairs(VAL2HASH(slots[0]))[i]));
    CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&t->int_masks), LONG2FIX(n)));
    return RESULT_OK(KORB_NIL);
}

static RESULT
korb_m_thread_int_mask_pop(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    if (t->int_masks == KORB_NIL) return RESULT_OK(KORB_NIL);
    KorbArray *const ma = VAL2ARY(t->int_masks);
    if (ma->len == 0) return RESULT_OK(KORB_NIL);
    const uint32_t n = (uint32_t)FIX2LONG(korb_ary_ptr(ma)[ma->len - 1]);
    ma->len -= 2 * n + 1;
    return RESULT_OK(KORB_NIL);
}

/* Thread.__signal_defer(exc) — シグナル既定の例外 (Interrupt / SignalException) を
 * handle_interrupt のマスクが遅らせるなら保留列に積んで true (出口の配送点で投げる)。 */
static RESULT
korb_m_thread_s_signal_defer(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self;
    struct korb_thread *const cur = korb_thread_boot(c);
    const korb_value exc = KORB_SLICE_GET(a, 0);
    if (cur == NULL || cur->int_masks == KORB_NIL || korb_thread_int_mask_of(c, cur, exc) == 0) return RESULT_OK(KORB_FALSE);
    CHECK(korb_thread_interrupt(c, slots, cur, exc));
    return RESULT_OK(KORB_TRUE);
}

/* Thread.__check_ints — 非 blocking の配送点 (handle_interrupt の入口 / 出口) */
static RESULT
korb_m_thread_s_check_ints(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self; (void)a;
    korb_thread_boot(c);
    return korb_thread_check_ints_nb(c, slots);
}

/* ---- korb_blop_wait: 唯一の suspension point ------------------------------ */
/* b を engine に登録し、完了 (F_DONE) まで現 thread を park する。戻ったら
 * b->result 確定。green thread を眠らせるだけで native thread はブロックしない
 * (runnable 皆無時の pump 内を除く)。may-GC (park 中に他 thread が alloc)。 */
static RESULT
korb_blop_wait(CTX *c, korb_value *slots, struct korb_blop *b)
{
    struct korb_vm *const vm = c->vm;
    korb_thread_boot(c);
    b->waiter = vm->cur_thread;
    if (UNLIKELY(vm->cur_thread->pending_ints != KORB_NIL)) {   /* an :on_blocking interrupt waits for this point: before parking */
        const RESULT r0 = korb_thread_check_ints(c, slots);
        if (UNLIKELY(r0.state != KORB_NORMAL)) return r0;
    }
    for (;;) {
        korb_blop_prep(vm, b);
        while (!(b->flags & KORB_BLOP_F_DONE)) {
            struct korb_thread *const cur = vm->cur_thread;
            cur->state = KORB_TH_PENDED; cur->blop = b;
            RESULT r = korb_thread_yield_cpu(c, slots);
            cur->blop = NULL;
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        }
        const RESULT r = korb_thread_check_ints(c, slots);   /* 割り込み配送点 (Thread#raise/#kill/signal) */
        /* -EINTR は signal で起こされただけ。handler が戻ったのなら CRuby と
           同じく操作を続行する (sleep も read も signal では打ち切らない)。 */
        if (LIKELY(b->result != -EINTR) || UNLIKELY(r.state != KORB_NORMAL)) return r;
        /* Mutex#sleep returns instead: a wake posted while the handler ran found
           us not PENDED and was dropped (korb_waitq_wake_one), so waiting again
           could sleep forever.  CV / Queue callers recheck their condition. */
        if (b->flags & KORB_BLOP_F_SPURIOUS_OK) return r;
    }
}

/* Kernel#sleep([sec]) — TIMER blop。他の green thread はその間走れる。
 * 戻り値は眠った秒数 (CRuby 同様、丸めた Integer)。引数なし = 無期限。 */
static RESULT
korb_bi_sleep(CTX *c, korb_value *slots, korb_slice args)
{
    double sec = -1.0;                              /* forever */
    if (UNLIKELY(KORB_SLICE_LEN(args) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", KORB_SLICE_LEN(args));
    if (KORB_SLICE_LEN(args) >= 1 && KORB_SLICE_GET(args, 0) != KORB_NIL)
        CHECK(korb_thread_tmo_arg(c, slots, KORB_SLICE_GET(args, 0), &sec));   /* validates negative / NaN */
    /* A Fiber scheduler takes over sleeping for a NON-blocking fiber (CRuby):
     * `scheduler.kernel_sleep(*args)`, with the duration passed through as
     * written.  The root fiber and a `blocking: true` one keep the timer. */
    if (UNLIKELY(c->vm->running_fiber != NULL && !c->vm->running_fiber->blocking)) {
        const korb_value sched = UNWRAP(korb_fiber_current_scheduler(c, slots));
        if (sched != KORB_NIL) {
            const uint32_t n = KORB_SLICE_LEN(args);
            slots[0] = sched;
            for (uint32_t i = 0; i < n; i++) slots[1 + i] = KORB_SLICE_GET(args, i);
            return korb_send(c, slots + 1 + n, korb_intern_lit(c->vm, "kernel_sleep", 12), 0, n);
        }
    }
    struct korb_blop b; memset(&b, 0, sizeof b);
    b.kind = KORB_BLOP_TIMER;
    if (sec >= 0) korb_blop_deadline_in(&b, sec);
    struct timespec t0; korb_blop_now(&t0);
    CHECK(korb_blop_wait(c, slots, &b));
    struct timespec t1; korb_blop_now(&t1);
    long slept = (long)(t1.tv_sec - t0.tv_sec);
    const long nd = t1.tv_nsec - t0.tv_nsec;
    if (nd > 500000000L) slept++; else if (nd < -500000000L) slept--;
    return RESULT_OK(LONG2FIX(slept < 0 ? 0 : slept));
}

/* ---- thread body (runs on the thread's own stacks) ----------------------- */
static RESULT korb_m_thread_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (defined below) */
static korb_value  korb_out_target(CTX *c, const char *name, uint32_t len, bool *is_default);   /* fwd (korb_runtime.c) */
static RESULT korb_out_emit(CTX *c, korb_value *slots, korb_value out, uint32_t stdidx, const char *data, size_t len);   /* fwd */
static void   korb_report_uncaught_fp(CTX *c, FILE *fp, korb_value exc, bool synth_main, const char *dm);   /* fwd (korb_runtime.c) */
/* report_on_exception: CRuby prefixes the thread's own inspect line and sends the
 * whole thing through $stderr (a test harness replaces it), so render to memory
 * first.  The exception is read back from t->exc — building the inspect String
 * allocates, so a C local would go stale. */
static void
korb_thread_report(CTX *c, korb_value *base, struct korb_thread *t)
{
    base[0] = t->thval;
    const RESULT ts = korb_m_thread_to_s(c, base + 1, KORB_REF_AT(&base[0]), KORB_SLICE_MAKE(NULL, 0));
    char *rbuf = NULL; size_t rlen = 0;
    FILE *const ms = open_memstream(&rbuf, &rlen);
    if (ms == NULL) return;
    if (ts.state == KORB_NORMAL && KORB_STRING_P(ts.value))
        fprintf(ms, "%.*s terminated with exception (report_on_exception is true):\n",
                (int)VAL2STR(ts.value)->len, korb_str_ptr(VAL2STR(ts.value)));
    /* the message is #detailed_message (a user override, did_you_mean), as for the main program's report */
    char *dm = NULL;
    base[0] = t->exc;
    const RESULT mr = KORB_EXC_P(t->exc) ? korb_send(c, base + 1, korb_intern_lit(c->vm, "__korb_thread_report_message", 28), 0, 0) : RESULT_OK(KORB_NIL);
    if (mr.state == KORB_NORMAL && KORB_STRING_P(mr.value)) {
        const KorbString *const dms = VAL2STR(mr.value);
        dm = malloc((size_t)dms->len + 1);
        if (dm) { memcpy(dm, korb_str_ptr(dms), dms->len); dm[dms->len] = '\0'; }
    }
    korb_report_uncaught_fp(c, ms, t->exc, false, dm);   /* no '<main>' closer: a thread's bottom is its block */
    free(dm);
    fclose(ms);
    bool def;
    const korb_value out = korb_out_target(c, "$stderr", 7, &def);
    if (def) { if (rlen) (void)fwrite(rbuf, 1, rlen, stderr); }
    else     { (void)korb_out_emit(c, base, out, 2, rbuf ? rbuf : "", rlen); }
    free(rbuf);
}

static void
korb_thread_run(CTX *const c)
{
    struct korb_thread *const t = c->vm->cur_thread;
    t->started = 1;
    korb_thread_reap_pending(c->vm);
    /* body Proc を自分の (scan される) value stack で proc.call(*args) する。
     * recv = base[0], args = base[1..n] → korb_send(base+1+n, :call, n)。 */
    korb_value *const base = c->slots;
    base[0] = t->blk;
    uint32_t n = 0;
    if (t->args != KORB_NIL) {
        const KorbArray *aa = VAL2ARY(t->args);
        n = aa->len;
        for (uint32_t i = 0; i < n; i++) base[1 + i] = korb_ary_ptr(aa)[i];   /* no alloc in this loop */
        t->args = KORB_NIL;
    }
    if (UNLIKELY(c->vm->trace_mask & KORB_TRE_THREAD_BEGIN)) (void)korb_trace_event(c, base + 1 + n, KORB_TRE_THREAD_BEGIN, NULL, t->thval, KORB_NIL);
    RESULT r = korb_send(c, base + 1 + n, korb_intern_lit(c->vm, "call", 4), 0, n);
    if (UNLIKELY(r.state == KORB_BREAK)) {    /* a break with no loop left (from a class body in the block): CRuby's LocalJumpError */
        c->break_blk = NULL;
        r = korb_raise_break_lje_pub(c, base + 1 + n, r.value, 0);
    }
    base[0] = r.value;                        /* rooted while the scheduler closes */
    if (UNLIKELY(c->vm->trace_mask & KORB_TRE_THREAD_END)) (void)korb_trace_event(c, base + 1, KORB_TRE_THREAD_END, NULL, t->thval, KORB_NIL);
    const RESULT er = korb_fiber_thread_end(c, base + 1);
    r.value = base[0];
    if (UNLIKELY(er.state == KORB_RAISE) && r.state != KORB_RAISE) r = er;
    if (r.state == KORB_RAISE) {
        if (r.value == KORB_THREAD_KILL) {
            t->result = KORB_NIL;             /* #kill: 正常終了扱い (join は self を返す) */
        } else {
            base[0] = r.value;
            (void)korb_capture_backtrace_thread(c, base);   /* fixed now, before a join re-raises it (may GC) */
            r.value = base[0];
            t->raised = 1; t->exc = r.value;
            /* SystemExit ends the whole program, so it is delivered to the main
             * thread even without abort_on_exception (CRuby). */
            const bool sysexit = korb_system_exit_status(c, r.value) >= 0;
            if (t->roe && !sysexit) korb_thread_report(c, base, t);   /* report BEFORE the hand-off (CRuby) */
            if (t->aoe || c->vm->thread_aoe_global || sysexit ||   /* abort_on_exception: main へ転送 */
                KORB_TRUTHY(korb_const_get(c->vm, korb_intern_lit(c->vm, "$DEBUG", 6)))) {   /* -d aborts too (CRuby's ruby_debug) */
                if (c->vm->main_thread != t)
                    (void)korb_thread_interrupt(c, c->slots, c->vm->main_thread, t->exc);
            }
        }
    } else {
        t->result = r.value;                  /* NORMAL (break/return unwinds folded in M1) */
    }
#ifndef KORB_WASI
    if (UNLIKELY(t->fork_root)) {             /* the child's main thread ended: so does the process (CRuby) */
        int die_sig = 0; bool rep = false;
        const int status = r.state == KORB_RAISE && r.value != KORB_THREAD_KILL ? korb_child_uncaught(c, r.value, &die_sig, &rep) : 0;
        korb_child_end(c, base + 1, status, die_sig, rep ? r.value : KORB_NIL);
    }
#endif
    if (t->ractor != KORB_NIL &&
        korb_ivar_get(c, t->thval, ID2SYM(korb_intern_lit(c->vm, "@__ractor", 9))) == t->ractor)
        korb_ractor_gvars_flush(c);
    t->state = KORB_TH_DEAD;
    t->ended = 1;
    KORB_THREAD_REP_WB(c, t);
    korb_thread_joiners_wake(c->vm, t);
    t->saved_hw = c->slots_high_water;        /* how much of the value stack a reuse must clear */
    c->vm->reap_thread = t;                   /* this stack is still in use: the next thread frees it */
    korb_thread_exit_switch(c);               /* never returns */
}
/* ucontext's entry: CTX passed split across two int args */
static void
korb_thread_trampoline(unsigned hi, unsigned lo)
{
    CTX *const c = (CTX *)(uintptr_t)(((uint64_t)hi << 32) | (uint64_t)lo);
    korb_sigmask_resume(c->vm, c->vm->sigmask_gen - 1);   /* the context was built with an older mask */
    korb_thread_run(c);
}

/* ---- Thread.new ----------------------------------------------------------- */
/* 未初期化 thread (rep + handle のみ; stacks なし・未 queue)。blk==NIL が未初期化の印。
 * Thread subclass の .new が user #initialize を走らせる前段。 */
static RESULT
korb_thread_alloc_handle(CTX *c, korb_value *slots)
{
    korb_thread_boot(c);
    struct korb_thread *t = calloc(1, sizeof *t);
    if (!t) { fprintf(stderr, "koruby: oom (thread rep)\n"); abort(); }
    t->thval = KORB_NIL; t->ractor = KORB_NIL; t->args = KORB_NIL; t->blk = KORB_NIL;
    t->result = KORB_NIL; t->exc = KORB_NIL; t->tls = KORB_NIL; t->tvars = KORB_NIL;
    t->tl_gv[0] = t->tl_gv[1] = t->tl_gv[2] = KORB_NIL;   /* a new thread's block starts with no $~ (CRuby) */
    t->name = KORB_NIL; t->pending_ints = KORB_NIL; t->int_masks = KORB_NIL;
    t->tgroup = c->vm->cur_thread ? c->vm->cur_thread->tgroup : KORB_NIL;   /* 親 group を継承 (CRuby) */
    KORB_THREAD_REP_WB(c, t);   /* not ended: a no-op the codeql side_table_wb gate reads */
    t->roe = !c->vm->thread_roe_off;         /* a new thread takes the class-level default (CRuby) */
    t->state = KORB_TH_DEAD;                 /* 初期化まで scheduler から不可視 (queue にも入れない) */
    t->next = c->vm->thread_list; c->vm->thread_list = t;
    if (c->vm->cur_thread && c->vm->cur_thread->int_masks != KORB_NIL) {   /* the creator's handle_interrupt masks */
        slots[0] = c->vm->cur_thread->int_masks;
        t->int_masks = UNWRAP(korb_ary_subseq(c, slots + 1, KORB_REF_AT(&slots[0]), 0, VAL2ARY(slots[0])->len));
        KORB_THREAD_REP_WB(c, t);
    }
    CHECK(korb_thread_handle(c, slots, t));
    return RESULT_OK(t->thval);
}

/* Thread#initialize の実体: body/args を束ね、stacks を作って READY に。
 * Thread class obj 上の cfn としても登録され、subclass の super がここに届く。 */
static RESULT
korb_thread_init_body(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                      NODE *block, korb_value *def_env, korb_value *captured_self)
{
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    if (UNLIKELY(t->blk != KORB_NIL || t->started))
        return korb_raise_thread_error(c, slots, "already initialized thread");
    if (UNLIKELY(block == NULL))
        return korb_raise_thread_error(c, slots, "must be called with a block");
    { const korb_value g = c->vm->cur_thread ? c->vm->cur_thread->tgroup : KORB_NIL;   /* the creator's group (CRuby) */
      if (UNLIKELY(AROH_IS_GC_OBJECT(g) && (((const AroObjectHeader *)(uintptr_t)g)->flags & KORB_FL_FROZEN)))
          return korb_raise_thread_error(c, slots, "can't start a new thread (frozen ThreadGroup)"); }
    const uint32_t n = KORB_SLICE_LEN(a);
    slots[0] = UNWRAP(korb_ary_new(c, slots, n ? n : 1));   /* args (rooted) */
    { korb_ref ar = KORB_REF_AT(&slots[0]);
      for (uint32_t i = 0; i < n; i++) CHECK(korb_ary_push_val(c, slots + 1, ar, KORB_SLICE_GET(a, i))); }
    /* body を Proc に close する: 作成フレームが thread 実行前に死ぬのが普通
     * (n.times { Thread.new {…} }) なので、生の def_env は保持できない。 */
    /* &blk / &method(:m) / &sym: どちらも既に Proc が captured_self にある */
    if (def_env == KORB_BLK_FWD || block == KORB_BLK_CPROC) slots[1] = KORB_CSELF_VAL(captured_self);
    else slots[1] = UNWRAP(korb_make_proc(c, slots + 1, block, def_env, KORB_CSELF_VAL(captured_self), 0));
    {                                                 /* a `break` in the body raises where it stands (node_block_break) */
        NODE *const body = (def_env != KORB_BLK_FWD && block != KORB_BLK_CPROC) ? block
                         : KORB_PROC_P(slots[1]) ? VAL2PROC(slots[1])->iseq : NULL;
        if (body != NULL && body != KORB_BLK_CPROC && body->head.kind == &kind_node_entry && !body->head.flags.thread_body) {
            body->head.flags.thread_body = 1;
            c->vm->thread_body_any = true;
        }
    }
    t->args = slots[0];
    t->blk = slots[1];
    t->ractor = c->vm->cur_thread->ractor;
    KORB_THREAD_REP_WB(c, t);   /* Thread.allocate + #kill ends one before it starts */
    t->ff.proc_p = &t->blk;
    korb_scope_stacks_init(c, &t->ss);
    /* the new thread's root fiber starts with a COPY of the creator fiber's
     * storage (CRuby: Fiber.current.storage is inherited across Thread.new) */
    { const KorbFiberRep *const cf = c->vm->running_fiber ? c->vm->running_fiber : c->vm->root_fiber;
      if (cf != NULL && cf->storage != KORB_NIL && VAL2HASH(cf->storage)->len > 0) {
          slots[2] = cf->storage;
          const RESULT dr = korb_send(c, slots + 3, korb_intern_lit(c->vm, "dup", 3), 0, 0);
          if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
          slots[2] = dr.value;
          t->root_fiber = korb_fiber_root_rep_alloc(c, slots + 3);
          t->root_fiber->storage = slots[2];
      } }
    void *const vs = korb_stacks_take(c, &t->cstack, &t->uctx);
    t->vslots = (korb_value *)vs + 4;              /* bottom-header slack (base[-1]=self, [-2]=EP, [-3]=link, [-4]=identity) */
    t->vslots[-1] = 0; t->vslots[-2] = 0; t->vslots[-3] = 0; t->vslots[-4] = 0;
    t->vslots_limit = (korb_value *)vs + KORB_FIBER_VSLOTS_BYTES / sizeof(korb_value) - KORB_FIBER_VSLOTS_MARGIN;
    if (korb_fctx_on(c->vm)) {                     /* the fibers' switch: no sigprocmask per switch */
        t->fsp = korb_fctx_make(t->cstack, korb_thread_run, c);
    } else {
        getcontext((ucontext_t *)t->uctx);
        ((ucontext_t *)t->uctx)->uc_stack.ss_sp = t->cstack;
        ((ucontext_t *)t->uctx)->uc_stack.ss_size = KORB_FIBER_CSTACK_BYTES;
        ((ucontext_t *)t->uctx)->uc_link = NULL;
        makecontext((ucontext_t *)t->uctx, (void (*)(void))korb_thread_trampoline, 2,
                    (unsigned)((uint64_t)(uintptr_t)c >> 32), (unsigned)((uintptr_t)c & 0xFFFFFFFFu));
    }
    t->state = KORB_TH_READY;
    korb_thread_runq_push(c->vm, t);
    return RESULT_OK(KORB_REF_GET(self));
}

/* Thread.new / Thread.start (exact Thread): alloc + init 一体 (initialize は経由しない) */
static RESULT
korb_thread_s_new(CTX *c, korb_value *slots, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    slots[0] = UNWRAP(korb_thread_alloc_handle(c, slots + 1));
    CHECK(korb_thread_init_body(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, captured_self));
    return RESULT_OK(slots[0]);
}

static RESULT
korb_thread_s_current_ractor(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    const struct korb_thread *const t = c->vm->cur_thread;
    return RESULT_OK(t ? t->ractor : KORB_NIL);
}

static RESULT
korb_thread_s_ractor_start(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                           NODE *block, korb_value *def_env, korb_value *captured_self)
{
    slots[0] = KORB_SLICE_GET(a, 0);
    slots[1] = KORB_SLICE_GET(a, 1);
    slots[2] = korb_ractor_gvars(c, slots[1]);
    if (slots[2] == KORB_NIL)
        slots[2] = UNWRAP(korb_ractor_gvars_init(c, slots + 3, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2])));
    CHECK(korb_ractor_gvars_init(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_REF_AT(&slots[2])));
    slots[3] = UNWRAP(korb_thread_alloc_handle(c, slots + 3));
    const korb_ref thread = KORB_REF_AT(&slots[3]);
    CHECK(korb_ivar_set(c, slots + 4, thread, ID2SYM(korb_intern_lit(c->vm, "@__ractor", 9)), slots[0]));
    CHECK(korb_thread_init_body(c, slots + 4, thread, KORB_SLICE_MAKE(slots, 0), block, def_env, captured_self));
    VAL2THREAD(slots[3])->rep->ractor = slots[0];
    return RESULT_OK(slots[3]);
}

/* Thread.start/fork — subclass でも #initialize を呼ばない (CRuby 意味論) */
static RESULT
korb_m_thread_s_start(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                      NODE *block, korb_value *def_env, korb_value *cself)
{
    /* CRuby: .start / .fork は Proc を作るところで落ちるので ArgumentError
     * (block 無しの .new が出す ThreadError とは別) */
    if (UNLIKELY(block == NULL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "tried to create Proc object without a block");
    slots[0] = KORB_REF_GET(self);                       /* class (root) */
    slots[1] = UNWRAP(korb_thread_s_new(c, slots + 2, a, block, def_env, cself));
    if (KORB_CLASS_P(slots[0]) &&
        VAL2CLASS(slots[0])->name_sym != c->vm->name_thread)
        korb_klass_override_set(c, slots[1], slots[0]);   /* subclass tag */
    return RESULT_OK(slots[1]);
}

/* ---- instance methods ------------------------------------------------------ */
static void
korb_thread_joiners_remove(struct korb_thread *target, struct korb_thread *w)
{
    struct korb_thread **pp = &target->joiners;
    while (*pp && *pp != w) pp = &(*pp)->join_next;
    if (*pp) { *pp = w->join_next; w->join_next = NULL; }
}

static RESULT
korb_m_thread_join(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    struct korb_vm *const vm = c->vm;
    double tmo = -1.0;                              /* < 0: no limit */
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
        korb_value v = KORB_SLICE_GET(a, 0);
        double d = 0;
        if (!korb_num_to_d(v, &d)) {                /* Integer / Float / Rational, else #to_f (CRuby's rb_num2dbl) */
            const uint32_t to_f = korb_intern_lit(c->vm, "to_f", 4);
            if (KORB_STRING_P(v) || SYMBOL_P(v) || !AROH_IS_GC_OBJECT(v))    /* rb_num2dbl: no implicit conversion of String / Symbol / true into Float */
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Float", korb_coerce_name(c, v));
            if (!korb_responds_to(c, v, to_f))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float", korb_coerce_name(c, v));
            slots[0] = v;
            const char *const cn = korb_coerce_name(c, v);
            const korb_value fv = UNWRAP(korb_send(c, slots + 1, to_f, 0, 0));
            if (!korb_num_to_d(fv, &d))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into Float (%s#to_f gives %s)", cn, cn, korb_coerce_name(c, fv));
        }
        if (isnan(d)) d = 0;
        tmo = isinf(d) && d > 0 ? -1.0 : (d < 0 ? 0.0 : d);   /* a negative limit only polls once; +Infinity waits for good */
    }
    korb_thread_boot(c);
    if (UNLIKELY(!t->started && t->blk == KORB_NIL))
        return korb_raise_thread_error(c, slots, "uninitialized thread");
    if (UNLIKELY(t == vm->cur_thread))
        return korb_raise_thread_error(c, slots, "Target thread must not be current thread");
    if (UNLIKELY(t == vm->main_thread))
        return korb_raise_thread_error(c, slots, "Target thread must not be main thread");
    while (t->state != KORB_TH_DEAD) {
        struct korb_thread *const cur = vm->cur_thread;
        struct korb_blop tb;                        /* join(timeout): TIMER blop を併走 */
        if (tmo >= 0) {
            memset(&tb, 0, sizeof tb);
            tb.kind = KORB_BLOP_TIMER; tb.waiter = cur;
            korb_blop_deadline_in(&tb, tmo);
            korb_blop_prep(vm, &tb);
        }
        cur->state = KORB_TH_PENDED;
        cur->park_timed = tmo >= 0;
        cur->join_next = t->joiners; t->joiners = cur;
        RESULT r = korb_thread_yield_cpu(c, slots);
        cur->park_timed = 0;
        korb_thread_joiners_remove(t, cur);   /* 毎周入れ直す: 残すと多重登録になる */
        if (tmo >= 0) {
            if (!(tb.flags & KORB_BLOP_F_DONE))
                korb_blop_cancel(vm, &tb, -ECANCELED);      /* 死亡側が先: timer を回収 */
            else if (t->state != KORB_TH_DEAD) {            /* timeout 側が先 */
                korb_thread_joiners_remove(t, vm->cur_thread);
                RESULT ci = korb_thread_check_ints(c, slots);
                if (UNLIKELY(ci.state != KORB_NORMAL)) return ci;
                return RESULT_OK(KORB_NIL);                 /* CRuby: join(tmo) 失敗 = nil */
            }
        }
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        RESULT ci = korb_thread_check_ints(c, slots);       /* 割り込みで起こされた? */
        if (UNLIKELY(ci.state != KORB_NORMAL)) {
            korb_thread_joiners_remove(t, vm->cur_thread);  /* 登録を残さない */
            return ci;
        }
    }
    if (t->raised) return RESULT_RAISE_(t->exc);   /* CRuby: join は死因の例外を再 raise */
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT
korb_m_thread_value(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    RESULT r = korb_m_thread_join(c, slots, self, KORB_SLICE_MAKE(slots, 0));
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(VAL2THREAD(KORB_REF_GET(self))->rep->result);
}

static RESULT
korb_m_thread_alive(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)a;
    const struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    if (UNLIKELY(c->vm->main_exiting) && t == c->vm->main_thread) return RESULT_OK(KORB_FALSE);
    return RESULT_OK(t->state != KORB_TH_DEAD ? KORB_TRUE : KORB_FALSE);
}
/* Thread.__main_exiting: the main thread has finished; at exit the others see it dead (CRuby's terminate_all) */
static RESULT
korb_m_thread_s_main_exiting(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self; (void)a;
    c->vm->main_exiting = 1;
    return RESULT_OK(KORB_NIL);
}

static RESULT
korb_m_thread_status(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    const struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    if (UNLIKELY(c->vm->main_exiting) && t == c->vm->main_thread) return RESULT_OK(KORB_FALSE);
    if (t->state == KORB_TH_DEAD) return RESULT_OK(t->raised ? KORB_NIL : KORB_FALSE);
    if (t->state == KORB_TH_PENDED) return korb_str_new(c, slots, "sleep", 5);
    if (t->aborting) return korb_str_new(c, slots, "aborting", 8);   /* #kill 済みで ensure 走行中 */
    return korb_str_new(c, slots, "run", 3);
}

static RESULT
korb_m_thread_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    return RESULT_OK(VAL2THREAD(KORB_REF_GET(self))->rep->name);
}

static RESULT
korb_m_thread_name_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    korb_value v = KORB_SLICE_GET(a, 0);
    if (v != KORB_NIL) {
        if (!KORB_STRING_P(v)) {
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            if (KORB_OBJECT_P(v) && korb_responds_to_coerce_p(c, slots, &v, to_str)) {
                slots[0] = v;
                RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
                v = sr.value;
            }
            if (UNLIKELY(!KORB_STRING_P(v)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        }
        const KorbString *const ns = VAL2STR(v);
        if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(v))))   /* before the NUL check: "ab" in UTF-16LE holds NULs */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "ASCII incompatible encoding (%s)", korb_enc_name_of(c->vm, KORB_STR_ENC(v)));
        if (UNLIKELY(memchr(korb_str_ptr(ns), 0, ns->len) != NULL))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
    }
    korb_value nm = v;                      /* CRuby keeps a frozen copy (rb_str_new_frozen); the answer of #name= is the argument */
    if (v != KORB_NIL && !(((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_FROZEN)) {
        slots[0] = v;
        slots[1] = UNWRAP(korb_str_dup_pub(c, slots + 2, &slots[0]));
        nm = slots[1];
        ((AroObjectHeader *)(uintptr_t)nm)->flags |= KORB_FL_FROZEN;
        v = slots[0];
    }
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    t->name = nm;
    KORB_THREAD_REP_WB(c, t);
    return RESULT_OK(v);
}

/* #[] / #[]= / #key? — TLS (CRuby: fiber-local だが Phase 1 は thread-local 一枚)。
 * key は Symbol / String / #to_str。他は TypeError。 */
static RESULT
korb_thread_tls_key(CTX *c, korb_value *slots, korb_value k, korb_value *out)
{
    if (SYMBOL_P(k)) { *out = k; return RESULT_OK(KORB_NIL); }
    if (!KORB_STRING_P(k)) {
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(k) && korb_responds_to_coerce_p(c, slots, &k, to_str)) {
            slots[0] = k;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            k = KORB_STRING_P(sr.value) ? sr.value : slots[0];   /* the send may have moved k */
        }
        if (UNLIKELY(!KORB_STRING_P(k))) {            /* CRuby は inspect 形式で報告 */
            char kb[64]; kb[0] = '?'; kb[1] = 0;
            slots[0] = k;
            RESULT ir = korb_send(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0);
            if (ir.state == KORB_NORMAL && KORB_STRING_P(ir.value)) {
                const uint32_t il = VAL2STR(ir.value)->len < 60 ? VAL2STR(ir.value)->len : 60;
                memcpy(kb, korb_str_ptr(VAL2STR(ir.value)), il); kb[il] = 0;   /* raise (may-GC) 前に copy */
            }
            return korb_raise(c, slots, KORB_E_TYPE, 0, "%s is not a symbol nor a string", kb);
        }
    }
    *out = ID2SYM(korb_intern_enc(c->vm, korb_str_ptr(VAL2STR(k)), VAL2STR(k)->len, KORB_STR_ENC(k)));
    return RESULT_OK(KORB_NIL);
}

/* 汎用 hash-slot ops (tls / tvars 共用; hp は rep 内の Hash root フィールド) */
static RESULT
korb_thread_hget(CTX *c, korb_value *slots, korb_value *hp, korb_value key)
{
    korb_value k; CHECK(korb_thread_tls_key(c, slots, key, &k));
    if (*hp == KORB_NIL) return RESULT_OK(KORB_NIL);
    const int32_t i = korb_hash_find(VAL2HASH(*hp), k);
    return RESULT_OK(i >= 0 ? korb_hash_pairs(VAL2HASH(*hp))[2 * i + 1] : KORB_NIL);
}

/* Drop `k` in place (keys are Symbols here, so no #eql? dispatch / no GC). */
static void
korb_thread_hdel(CTX *c, korb_value *hp, korb_value k)
{
    if (*hp == KORB_NIL) return;
    KorbHash *const h = VAL2HASH(*hp);
    const int32_t idx = korb_hash_find(h, k);
    if (idx < 0) return;
    void *const it = korb_hash_owner(h); korb_value *const it_d = korb_hash_pairs(h);
    for (uint32_t i = (uint32_t)idx; i + 1 < h->len; i++) {          /* shift to keep order */
        ARO_STORE(c, it, &it_d[2 * i],     it_d[2 * (i + 1)]);
        ARO_STORE(c, it, &it_d[2 * i + 1], it_d[2 * (i + 1) + 1]);
    }
    h->len--;
    ARO_STORE(c, it, &it_d[2 * h->len], KORB_NIL);
    ARO_STORE(c, it, &it_d[2 * h->len + 1], KORB_NIL);
    KORB_HASH_DROP_INDEX(h);
}

/* CRuby stores nil by REMOVING the key, so #key? / #thread_variable? go false. */
static RESULT
korb_thread_hset(CTX *c, korb_value *slots, struct korb_thread *const t, korb_value *hp, korb_value key, korb_value val)
{
    slots[0] = val;
    korb_value k; CHECK(korb_thread_tls_key(c, slots + 1, key, &k));
    slots[1] = k;
    if (slots[0] == KORB_NIL) { korb_thread_hdel(c, hp, slots[1]); return RESULT_OK(KORB_NIL); }
    if (*hp == KORB_NIL) {
        *hp = UNWRAP(korb_hash_new(c, slots + 2, 4));
        KORB_THREAD_REP_WB(c, t);                      /* an ended thread's table is reached only from its (old) Thread */
    }
    CHECK(korb_hash_set(c, slots + 2, KORB_REF_AT(hp), KORB_REF_AT(&slots[1]), slots[0]));
    return RESULT_OK(slots[0]);
}

/* Thread#[]= / #thread_variable_set on a frozen Thread (CRuby message). */
static RESULT
korb_thread_check_frozen(CTX *c, korb_value *slots, korb_value th)
{
    if (UNLIKELY(((const AroObjectHeader *)(uintptr_t)th)->flags & KORB_FL_FROZEN))
        return korb_raise(c, slots, KORB_E_FROZEN, 0, "can't modify frozen thread locals");
    return RESULT_OK(KORB_NIL);
}

static RESULT
korb_thread_hkey_p(CTX *c, korb_value *slots, korb_value *hp, korb_value key)
{
    korb_value k; CHECK(korb_thread_tls_key(c, slots, key, &k));
    if (*hp == KORB_NIL) return RESULT_OK(KORB_FALSE);
    return RESULT_OK(korb_hash_find(VAL2HASH(*hp), k) >= 0 ? KORB_TRUE : KORB_FALSE);
}

/* Thread#[] は CRuby では FIBER-local: 走っている fiber がある間はその fiber の
 * 表を使う (root fiber の分は thread rep の tls)。receiver が他 thread のときは
 * その thread が止まった fiber の表 (saved_fiber)、無ければ root 表。表の置き場は
 * どちらも libc-stable な rep 内なので、ポインタとして持ち回してよい。 */
static korb_value *korb_thread_tls_slot(CTX *c, korb_value thv)
{
    struct korb_thread *const t = VAL2THREAD(thv)->rep;
    if (t == c->vm->cur_thread && c->vm->running_fiber != NULL)
        return &c->vm->running_fiber->tls;
    if (t != c->vm->cur_thread && !t->ended && t->saved_fiber != NULL)   /* a suspended thread: the fiber it stopped in (CRuby) */
        return &t->saved_fiber->tls;
    return &t->tls;
}

static RESULT
korb_m_thread_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ return korb_thread_hget(c, slots, korb_thread_tls_slot(c, KORB_REF_GET(self)), KORB_SLICE_GET(a, 0)); }

static RESULT
korb_m_thread_aset(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ CHECK(korb_thread_check_frozen(c, slots, KORB_REF_GET(self)));
  return korb_thread_hset(c, slots, VAL2THREAD(KORB_REF_GET(self))->rep, korb_thread_tls_slot(c, KORB_REF_GET(self)), KORB_SLICE_GET(a, 0), KORB_SLICE_GET(a, 1)); }

static RESULT
korb_m_thread_key_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ return korb_thread_hkey_p(c, slots, korb_thread_tls_slot(c, KORB_REF_GET(self)), KORB_SLICE_GET(a, 0)); }

/* thread_variable_* — CRuby では fiber-local (#[]) と別空間 */
static RESULT
korb_m_thread_tvar_get(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ return korb_thread_hget(c, slots, &VAL2THREAD(KORB_REF_GET(self))->rep->tvars, KORB_SLICE_GET(a, 0)); }

static RESULT
korb_m_thread_tvar_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ CHECK(korb_thread_check_frozen(c, slots, KORB_REF_GET(self)));
  return korb_thread_hset(c, slots, VAL2THREAD(KORB_REF_GET(self))->rep, &VAL2THREAD(KORB_REF_GET(self))->rep->tvars, KORB_SLICE_GET(a, 0), KORB_SLICE_GET(a, 1)); }

static RESULT
korb_m_thread_tvar_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ return korb_thread_hkey_p(c, slots, &VAL2THREAD(KORB_REF_GET(self))->rep->tvars, KORB_SLICE_GET(a, 0)); }

/* #kill / #exit / #terminate — 未起動は即取り消し、自分なら即 unwind、
 * 実行済みの他 thread へは pending interrupt (KORB_FALSE マーカ) で配送。 */
static RESULT
korb_m_thread_kill(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    korb_thread_boot(c);
    if (t->state == KORB_TH_DEAD) return RESULT_OK(KORB_REF_GET(self));
    if (!t->started && t->state == KORB_TH_READY) {    /* 未起動: 走らせず葬る */
        t->state = KORB_TH_DEAD;
        korb_thread_runq_remove(c->vm, t);
        t->ended = 1;
        KORB_THREAD_REP_WB(c, t);
        korb_thread_joiners_wake(c->vm, t);
        korb_thread_free_stacks(c->vm, t, t->vslots);  /* never ran on them */
        return RESULT_OK(KORB_REF_GET(self));
    }
    if (t == c->vm->cur_thread) return korb_thread_kill_raise(c, slots);   /* 自殺: 即 unwind */
    CHECK(korb_thread_interrupt(c, slots, t, KORB_FALSE));
    return RESULT_OK(KORB_REF_GET(self));
}

/* #raise(exc_class_or_instance_or_msg[, msg]) — 対象 thread に例外を配送。 */
static RESULT
korb_m_thread_raise(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    korb_thread_boot(c);
    /* 例外オブジェクトの組み立ては Kernel#raise と共通の builder (cause: kwarg
     * 込み)。bare `Thread#raise` は $! 再送出でなく RuntimeError("") (CRuby)。 */
    if (KORB_SLICE_LEN(a) == 0) {
        RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "%s", "");   /* CRuby: message は "" */
        slots[0] = r.value;
    } else {
        RESULT r = korb_exc_build_with_cause(c, slots, a);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[0] = r.value;
    }
    if (t->state == KORB_TH_DEAD) return RESULT_OK(KORB_NIL);   /* CRuby: dead へは無視 */
    if (t == c->vm->cur_thread) {                          /* 自分: 積んでその場で配送点 (handle_interrupt のマスクなら遅らせる) */
        CHECK(korb_thread_interrupt(c, slots + 1, t, slots[0]));
        return korb_thread_check_ints_at(c, slots + 1, false);
    }
    CHECK(korb_thread_interrupt(c, slots + 1, t, slots[0]));
    return RESULT_OK(KORB_NIL);
}

/* #wakeup / #run — PENDED を起こす (sleep は中断され早期 return、stop は解除)。 */
static RESULT
korb_m_thread_wakeup(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    if (t->state == KORB_TH_DEAD)
        return korb_raise_thread_error(c, slots, "killed thread");
    if (t->state == KORB_TH_PENDED) {
        if (t->blop) korb_blop_cancel(c->vm, t->blop, -ECANCELED);   /* sleep 等を中断 */
        else { t->state = KORB_TH_READY; korb_thread_runq_push(c->vm, t); }
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* Thread.stop — #wakeup / 割り込みまで park。 */
static RESULT
korb_m_thread_s_stop(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self; (void)a;
    struct korb_vm *const vm = c->vm;
    korb_thread_boot(c);
    if (vm->runq_head == NULL && vm->blop_npending == 0)
        return korb_raise_thread_error(c, slots, "stopping only thread");
    struct korb_thread *const cur = vm->cur_thread;
    cur->state = KORB_TH_PENDED;                       /* blop なしの素の park */
    CHECK(korb_thread_yield_cpu(c, slots));
    return korb_thread_check_ints(c, slots);
}

/* ---- class methods --------------------------------------------------------- */
static RESULT
korb_m_thread_s_current(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self; (void)a;
    return korb_thread_handle(c, slots, korb_thread_boot(c));
}

static RESULT
korb_m_thread_s_main(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self; (void)a;
    korb_thread_boot(c);
    return korb_thread_handle(c, slots, c->vm->main_thread);
}

/* Preemption point for a pure-Ruby loop.  Green threads are cooperative, so a
 * `while true; end` starves every other thread: Thread#raise / #kill never get
 * delivered and a sleeping thread's timer never fires.  The loop nodes call
 * this every so often; it is a no-op unless somebody is actually waiting. */
bool korb_loop_wants_yield(const CTX *c) {
    const struct korb_vm *const vm = c->vm;
    if (vm->cur_thread == NULL) return false;
    if (vm->runq_head != NULL || vm->blop_npending != 0) return true;
    const korb_value pi = vm->cur_thread->pending_ints;
    return pi != KORB_NIL && VAL2ARY(pi)->len != 0;
}
/* The timer thread (CRuby's timeslice_scan): while other threads wait it sets the running CTX's interrupt_flag every
 * KORB_TIMER_TICK_NS; the poll points then pump and maybe switch (korb_interrupts).  Started by the first waiter or the
 * first trap, so a single-threaded program without traps has neither the thread nor any cost beyond the flag's load.
 * A trapped signal is blocked and stays pending until a check point reaps it: the signalfd turning readable wakes one. */
#define KORB_TIMER_TICK_NS 10000000L
#ifndef __wasi__
static void *
korb_timer_main(void *const arg)
{
    CTX *const c = arg;
    const struct timespec tick = { 0, KORB_TIMER_TICK_NS };
    for (;;) {
        struct pollfd p = { __atomic_load_n(&c->vm->sigfd, __ATOMIC_RELAXED), POLLIN, 0 };
        if (p.fd < 0) nanosleep(&tick, NULL);
        else if (poll(&p, 1, (int)(KORB_TIMER_TICK_NS / 1000000L)) > 0) {
            __atomic_or_fetch(&c->interrupt_flag, KORB_INT_TRAP, __ATOMIC_RELAXED);
            nanosleep(&tick, NULL);   /* readable until reaped: no spin */
        }
        if (__atomic_load_n(&c->sched_busy, __ATOMIC_RELAXED)) __atomic_or_fetch(&c->interrupt_flag, KORB_INT_TIMER, __ATOMIC_RELAXED);
    }
    return NULL;
}
#endif
#ifdef __wasi__
static void korb_timer_start(struct korb_vm *const vm) { (void)vm; }   /* no threads: loops and block returns only */
#else
static void
korb_timer_start(struct korb_vm *const vm)
{
    const int32_t pid = (int32_t)getpid();
    if (vm->timer_pid == pid) return;
    vm->timer_pid = pid;
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &old);              /* every signal stays with the Ruby thread */
    pthread_attr_t at;
    pthread_t th;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, korb_timer_main, vm->ctx) != 0) vm->timer_pid = 0;
    pthread_attr_destroy(&at);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}
#endif
/* a poll point saw the flag: clear it, then what a yield does (pump, switch after the quantum, pending interrupts) */
RESULT korb_interrupts(CTX *c, korb_value *slots) {
    uint32_t f = __atomic_exchange_n(&c->interrupt_flag, 0u, __ATOMIC_RELAXED);
    if (UNLIKELY(c->cstack_guard_off) && korb_cstack_guard_open_here(c)) {   /* no rescue far enough up closed it */
        korb_cstack_guard_rearm(c);
        if (korb_cstack_guard_open_here(c)) __atomic_or_fetch(&c->interrupt_flag, KORB_INT_GUARD, __ATOMIC_RELAXED);   /* still deep */
        else f &= ~KORB_INT_STACK;   /* closed here: as korb_cstack_guard_rearm drops a pending one */
    }
    if (UNLIKELY(f & KORB_INT_STACK)) return korb_entry_overflow(c, slots);   /* in the margin under the open guard */
    if (f & KORB_INT_TRAP) CHECK(korb_thread_check_ints_nb(c, slots));       /* even before any Thread exists */
    if ((f & KORB_INT_GC) && !aro_gc_auto_disabled(c)) {
        c->slots_top = slots;
        if (slots > c->slots_high_water) c->slots_high_water = slots;
        aro_gc_collect(c);
        CHECK(korb_fin_run_ready(c, slots));
    }
    return korb_loop_yield(c, slots);
}
RESULT korb_loop_yield(CTX *c, korb_value *slots) {
    struct korb_vm *const vm = c->vm;
    if (vm->cur_thread == NULL) return RESULT_OK(KORB_NIL);
    /* somebody waits on a timer or an fd: a spinning loop is the one place that
     * never reaches the blocking pump, so collect what is ready here */
    korb_blop_pump_at_yield(vm);
    /* CRuby's timeslice: a thread keeps the CPU for its quantum, so a new thread
     * does not run until its creator blocks or 100ms pass (code races on it) */
    if (vm->runq_head != NULL && korb_mono_coarse_ns() - vm->slice_start_ns >= KORB_TIME_QUANTUM_NS) {
        struct korb_thread *const cur = vm->cur_thread;
        cur->state = KORB_TH_READY;
        korb_thread_runq_push(vm, cur);
        CHECK(korb_thread_yield_cpu(c, slots));
    }
    return korb_thread_check_ints_nb(c, slots);
}

static RESULT
korb_m_thread_s_pass(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self; (void)a;
    struct korb_vm *const vm = c->vm;
    if (vm->cur_thread == NULL) return RESULT_OK(KORB_NIL);
    /* `Thread.pass while cond` を回す thread が何本いても、blop 待ちの thread を
       飢えさせないよう engine を回す (CRuby の thread は native なので進む)。 */
    korb_blop_pump_at_yield(vm);
    if (vm->runq_head == NULL) return korb_thread_check_ints_nb(c, slots);
    struct korb_thread *const cur = vm->cur_thread;
    cur->state = KORB_TH_READY;
    korb_thread_runq_push(vm, cur);
    CHECK(korb_thread_yield_cpu(c, slots));
    return korb_thread_check_ints_nb(c, slots);
}

static RESULT
korb_m_thread_s_list(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    korb_thread_boot(c);
    /* 協調 scheduler の観測点: CRuby では任意の呼び出しで preempt され得るので、
     * list の度に一回 yield しても意味論上不可視。`while t.alive?; Thread.list; end`
     * 型の busy-poll (preemption 前提の spec 頻出) がこれで前進する。 */
    CHECK(korb_m_thread_s_pass(c, slots, self, a));
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (struct korb_thread *t = c->vm->thread_list; t; t = t->next) {
        if (t->state == KORB_TH_DEAD) continue;
        slots[1] = UNWRAP(korb_thread_handle(c, slots + 1, t));
        CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

/* ---- Thread 小物 ----------------------------------------------------------- */
static RESULT
korb_m_thread_stop_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    const struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    const uint8_t st = t->state;
    return RESULT_OK((st == KORB_TH_PENDED || st == KORB_TH_DEAD || t->blocked_in != NULL)
                     ? KORB_TRUE : KORB_FALSE);
}

/* #fetch(key[, default]) { |key| … } — TLS 版 Hash#fetch (KeyError あり) */
static RESULT
korb_m_thread_fetch(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                    NODE *block, korb_value *def_env, korb_value *cself)
{
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)",
                          (unsigned)KORB_SLICE_LEN(a));
    if (UNLIKELY(block != NULL && KORB_SLICE_LEN(a) >= 2))
        CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "block supersedes default value argument"));
    korb_value k; CHECK(korb_thread_tls_key(c, slots, KORB_SLICE_GET(a, 0), &k));
    k = KORB_NOT_REF(k);   /* a Symbol: immediate */
    const korb_value *const hp = korb_thread_tls_slot(c, KORB_REF_GET(self));
    if (*hp != KORB_NIL) {
        const int32_t i = korb_hash_find(VAL2HASH(*hp), k);
        if (i >= 0) return RESULT_OK(korb_hash_pairs(VAL2HASH(*hp))[2 * i + 1]);
    }
    if (block != NULL) {
        slots[0] = k;
        return korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
    }
    if (KORB_SLICE_LEN(a) >= 2) return RESULT_OK(KORB_SLICE_GET(a, 1));
    char *ib = NULL; size_t il = 0;                    /* "key not found: :name" (CRuby) */
    FILE *const ims = open_memstream(&ib, &il);
    if (ims) { fputs("key not found: ", ims); korb_fprint_inspect(c, ims, k); fclose(ims); }
    const RESULT r = korb_raise_key(c, slots, KORB_REF_GET(self), k, ib ? ib : "key not found");   /* with #receiver / #key */
    free(ib);
    return r;
}

static RESULT
korb_thread_hkeys(CTX *c, korb_value *slots, const korb_value *hp)
{
    const uint32_t n = (*hp == KORB_NIL) ? 0 : VAL2HASH(*hp)->len;
    slots[0] = UNWRAP(korb_ary_new(c, slots, n ? n : 1));
    korb_ref dst = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < n; i++) {
        slots[1] = korb_hash_pairs(VAL2HASH(*hp))[2 * i];   /* hp は libc rep 内: 再読可 */
        CHECK(korb_ary_push_val(c, slots + 2, dst, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

static RESULT
korb_m_thread_keys(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    const RESULT r = korb_thread_hkeys(c, slots, korb_thread_tls_slot(c, KORB_REF_GET(self)));
    if (UNLIKELY(r.state != KORB_NORMAL) || !KORB_ARRAY_P(r.value)) return r;
    KorbArray *const ka = VAL2ARY(r.value);                 /* hide the prelude's autoload bookkeeping key (immediates: no write barrier) */
    const korb_value hidden[4] = { ID2SYM(korb_intern_lit(c->vm, "__autoload_paths", 16)), ID2SYM(korb_intern_lit(c->vm, "__num_rec", 9)),
                                   ID2SYM(korb_intern_lit(c->vm, "__enum_inspect", 14)), ID2SYM(korb_intern_lit(c->vm, "__flo_quo", 9)) };   /* the prelude's own bookkeeping */
    uint32_t w = 0;
    for (uint32_t i = 0; i < ka->len; i++) {
        const korb_value k = korb_ary_ptr(ka)[i];
        if (k != hidden[0] && k != hidden[1] && k != hidden[2] && k != hidden[3]) korb_ary_ptr(ka)[w++] = k;
    }
    ka->len = w;
    return r;
}

static RESULT
korb_m_thread_tvars(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ (void)a; return korb_thread_hkeys(c, slots, &VAL2THREAD(KORB_REF_GET(self))->rep->tvars); }

static RESULT
korb_m_thread_priority(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    return RESULT_OK(LONG2FIX(VAL2THREAD(KORB_REF_GET(self))->rep->priority));
}

static RESULT
korb_m_thread_priority_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    const korb_value v = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!FIXNUM_P(v)))
        return korb_raise_no_int(c, slots, v);
    korb_sword_t p = FIX2LONG(v);                      /* CRuby は -3..3 に clamp して保持 */
    if (p > 3) p = 3; else if (p < -3) p = -3;
    VAL2THREAD(KORB_REF_GET(self))->rep->priority = (int)p;   /* 保持のみ (協調 scheduler) */
    return RESULT_OK(v);                               /* 代入式の値は clamp 前 */
}

static RESULT
korb_m_thread_aoe(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    return RESULT_OK(VAL2THREAD(KORB_REF_GET(self))->rep->aoe ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_thread_aoe_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots;
    VAL2THREAD(KORB_REF_GET(self))->rep->aoe = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) ? 1 : 0;
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

/* class-level (singleton 専用登録) */
static RESULT
korb_m_thread_s_aoe(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self; (void)a;
    return RESULT_OK(c->vm->thread_aoe_global ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_thread_s_aoe_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self;
    c->vm->thread_aoe_global = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) ? 1 : 0;
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

static RESULT
korb_m_thread_s_roe(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self; (void)a;
    return RESULT_OK(c->vm->thread_roe_off ? KORB_FALSE : KORB_TRUE);
}

static RESULT
korb_m_thread_s_roe_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self;
    c->vm->thread_roe_off = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) ? 0 : 1;
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

static RESULT
korb_m_thread_roe(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    return RESULT_OK(VAL2THREAD(KORB_REF_GET(self))->rep->roe ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_thread_roe_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots;
    VAL2THREAD(KORB_REF_GET(self))->rep->roe = KORB_TRUTHY(KORB_SLICE_GET(a, 0)) ? 1 : 0;
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

/* #backtrace / #backtrace_locations — stub: alive → 空配列 / dead → nil
 * (frame 情報の本物は将来; 型だけ CRuby に合わせる) */
static RESULT
korb_m_thread_backtrace(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    const struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    if (t->state == KORB_TH_DEAD) return RESULT_OK(KORB_NIL);
    /* A suspended thread always parked inside a C builtin (__check_ints or a
     * blocking primitive), so its saved cfunc link names the innermost frame and
     * the chain from there is walkable — in ITS stack, hence the explicit bounds. */
    if (t->saved_cfunc_link != 0 && t->saved_base != NULL) {
        const uint32_t d = korb_frames_snapshot_at(c, t->saved_base, t->vslots_limit,
                                                   korb_flink_ptr(t->saved_cfunc_link), 0, NULL);
        if (d > 0) return korb_caller_ary(c, slots, d, 0, d);
    }
    if (t->blocked_in == NULL) return korb_ary_new(c, slots, 1);
    /* Blocked in a C-level wait with no frame chain to walk: one synthetic frame
     * naming the method, so introspection like `bt.any? { |f| f.include?("require") }`
     * (rubyspec's concurrent-require fixture) can see where the thread sits. */
    char frame[128];
    snprintf(frame, sizeof frame, "<internal>:in '%s'", t->blocked_in);
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 1));
    korb_ref arr = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, frame, (uint32_t)strlen(frame)));
    CHECK(korb_ary_push_val(c, slots + 2, arr, slots[1]));
    return RESULT_OK(KORB_REF_GET(arr));
}

static RESULT
korb_m_thread_pending_interrupt_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    const korb_value recv = KORB_REF_GET(self);
    const struct korb_thread *t;
    if (KORB_THREAD_P(recv)) t = VAL2THREAD(recv)->rep;
    else t = c->vm->cur_thread;                            /* Thread.pending_interrupt? (class 経由) */
    if (t == NULL || t->pending_ints == KORB_NIL) return RESULT_OK(KORB_FALSE);
    const KorbArray *const pa = VAL2ARY(t->pending_ints);
    if (KORB_SLICE_LEN(a) >= 1) {                         /* pending_interrupt?(klass): その class のものだけ */
        const korb_value klass = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!KORB_CLASS_P(klass)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "class or module required for rescue clause");
        for (uint32_t i = 0; i < pa->len; i++)
            if (korb_exc_matches(c, korb_ary_ptr(pa)[i], klass)) return RESULT_OK(KORB_TRUE);
        return RESULT_OK(KORB_FALSE);
    }
    return RESULT_OK(pa->len > 0 ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_thread_native_thread_id(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    const struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    /* M:N: native thread に載っているのは「今走っている」green thread だけ。
     * CRuby も M:N scheduler では載っていない thread に nil を返す。 */
    if (t->state == KORB_TH_DEAD || t != c->vm->cur_thread) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX((long)gettid()));
}

/* ThreadGroup 連携 (本体は prelude の Ruby class; 所属だけ rep が持つ) */
static RESULT
korb_m_thread_group_raw(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    return RESULT_OK(VAL2THREAD(KORB_REF_GET(self))->rep->tgroup);
}

static RESULT
korb_m_thread_group_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots;
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    t->tgroup = KORB_SLICE_GET(a, 0);
    KORB_THREAD_REP_WB(c, t);
    return RESULT_OK(KORB_SLICE_GET(a, 0));
}

/* handle_interrupt(:never) の配送延期区間 (prelude が begin/end を呼ぶ) */
static RESULT
korb_m_thread_defer_begin(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self; (void)a;
    korb_thread_boot(c)->defer_ints++;
    return RESULT_OK(KORB_NIL);
}

static RESULT
korb_m_thread_defer_end(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self; (void)a;
    struct korb_thread *const cur = korb_thread_boot(c);
    if (cur->defer_ints) cur->defer_ints--;
    if (cur->defer_ints == 0) return korb_thread_check_ints(c, slots);   /* 区間終了で即配送 (CRuby) */
    return RESULT_OK(KORB_NIL);
}

/* #to_s / #inspect — "#<Thread:0x… name? status>" */
static RESULT
korb_m_thread_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)a;
    struct korb_thread *const t = VAL2THREAD(KORB_REF_GET(self))->rep;
    /* CRuby's inspect says sleep_forever for an untimed wait (stop, join, Mutex#lock,
     * Queue / ConditionVariable through Mutex#sleep) — but plain Kernel#sleep is "sleep" */
    const bool forever = t->state == KORB_TH_PENDED &&
                         (t->blop != NULL ? (t->blop->flags & KORB_BLOP_F_DEADLOCKABLE) != 0 : !t->park_timed);
    const char *st = t->state == KORB_TH_DEAD ? "dead"
                   : forever ? "sleep_forever"
                   : t->state == KORB_TH_PENDED ? "sleep" : t->aborting ? "aborting" : "run";
    char buf[640]; char nb[64]; nb[0] = 0;
    int name_enc = -1;                                /* 非 ASCII の名前ならその encoding が伝播 (CRuby) */
    if (t->name != KORB_NIL && KORB_STRING_P(t->name)) {
        const uint32_t nl = VAL2STR(t->name)->len < 48 ? VAL2STR(t->name)->len : 48;
        memcpy(nb, korb_str_ptr(VAL2STR(t->name)), nl);
        nb[nl] = 0;
        for (uint32_t i = 0; i < nl; i++)
            if ((unsigned char)nb[i] >= 0x80) { name_enc = (int)KORB_STR_ENC(t->name); break; }
    }
    /* CRuby names the source location of the block the thread runs, when it has
     * one: "#<Thread:0x… file:line run>". */
    char loc[512]; loc[0] = 0;   /* file paths can be long */
    if (KORB_PROC_P(t->blk)) {
        const NODE *const body = VAL2PROC(t->blk)->iseq;
        uint32_t fsym, line;
        if (body != NULL && body != KORB_BLK_CPROC && korb_get_srcloc(c->vm, body, &fsym, &line) &&
            strcmp(korb_sym_name(c->vm, fsym), KORB_PRELUDE_FILE) != 0)   /* koruby's own (Process::Waiter): CRuby's is C */
            snprintf(loc, sizeof loc, " %s:%u", korb_sym_name(c->vm, fsym), line);
    }
    char cn[160] = "Thread";                          /* the subclass it is (Process::Waiter) */
    { const korb_value cls = korb_class_obj_of(c, KORB_REF_GET(self));
      if (KORB_CLASS_P(cls) && cls != korb_builtin_class_obj(c->vm, KORB_C_THREAD)) korb_desc_inspect(c, cls, cn, sizeof cn); }
    for (const char *q = cn; name_enc < 0 && *q; q++)   /* a non-ASCII class name makes it UTF-8 too */
        if ((unsigned char)*q >= 0x80) name_enc = (int)KORB_ENC_UTF8;
    const int len = snprintf(buf, sizeof buf, "#<%s:0x%016lx%s%s%s %s>",   /* zero-padded like any #<X:0x…> */
                             cn, (unsigned long)(uintptr_t)t, nb[0] ? "@" : "", nb, loc, st);
    RESULT r = korb_str_new(c, slots, buf, (uint32_t)len);
    if (LIKELY(r.state == KORB_NORMAL))
        KORB_STR_ENC_SET(r.value, name_enc >= 0 ? (uint32_t)name_enc : KORB_ENC_BINARY);   /* CRuby: 既定は ASCII-8BIT */
    return r;
}

/* ==== Mutex / ConditionVariable — 純 green-thread プリミティブ ==============
 * OS lock 不要 (native 1 本 + 協調なので critical section は切替点まで自明)。
 * 待ちは blop なしの素の park。payload (KorbMutex/KorbCondVar) は可動なので
 * park 跨ぎでは必ず rooted korb_ref から再導出する。待ち行列リンクは
 * korb_thread.join_next 流用 (同時に 1 つしか待てない)。 */

static void
korb_waitq_push(struct korb_thread **head, struct korb_thread **tail, struct korb_thread *t)
{
    t->join_next = NULL;
    if (*tail) (*tail)->join_next = t; else *head = t;
    *tail = t;
}

static void
korb_waitq_remove(struct korb_thread **head, struct korb_thread **tail, struct korb_thread *t)
{
    struct korb_thread **pp = head, *prev = NULL;
    while (*pp && *pp != t) { prev = *pp; pp = &(*pp)->join_next; }
    if (*pp) {
        *pp = t->join_next;
        if (*tail == t) *tail = prev;
        t->join_next = NULL;
    }
}

/* 先頭から「まだ PENDED の」waiter を 1 人起こす (interrupt 済みの stale entry は捨てる)。
 * blop で眠っている waiter (CondVar#wait は Mutex#sleep 経由なのでこちら) は blop を
 * cancel しないと wait ループに戻ってしまうので、post して起こす。 */
static void
korb_waitq_wake_one(struct korb_vm *vm, struct korb_thread **head, struct korb_thread **tail)
{
    while (*head) {
        struct korb_thread *t = *head;
        *head = t->join_next;
        if (*head == NULL) *tail = NULL;
        t->join_next = NULL;
        if (t->state == KORB_TH_PENDED) {
            if (t->blop) korb_blop_cancel(vm, t->blop, -ECANCELED);   /* post が unpark する */
            else { t->state = KORB_TH_READY; korb_thread_runq_push(vm, t); }
            return;
        }
    }
}

/* 所有スレッドが死んだ mutex は「未 lock」扱い。CRuby は thread 終了時に
 * その thread が握っていた Mutex を全部解放する。rep は libc 側で回収されない
 * ので、死んだ owner ポインタを読むのは安全。 */
static struct korb_thread *korb_mutex_owner(const KorbMutex *m) {
    return (m->owner != NULL && m->owner->state == KORB_TH_DEAD) ? NULL : m->owner;
}
/* Every write of the owner: a rep a Mutex names is kept (mutex_held), the dead owner it replaces is let go. */
static inline uint64_t korb_cur_fid(const struct korb_vm *const vm) {
    const KorbFiberRep *const f = vm->running_fiber ? vm->running_fiber : vm->root_fiber;
    return f ? f->fid : 0;
}
static inline void korb_mutex_own(KorbMutex *const m, struct korb_thread *const t, const uint64_t f) {
    if (m->owner != NULL && m->owner->mutex_held != 0) m->owner->mutex_held--;
    m->owner = t; m->owner_fid = f;
    if (t != NULL) t->mutex_held++;
}

/* Mutex#lock の芯 (Mutex#sleep の再 lock からも使う)。self は rooted ref。
 * interruptible=false は CRuby の mutex_lock_uninterruptible 相当: Thread#kill /
 * #raise が来ていても先に lock を取り、割り込みは次の check 点まで持ち越す
 * (Mutex#sleep / CondVar#wait は「起きたら必ず lock を持っている」が仕様)。 */
static RESULT
korb_mutex_lock_core(CTX *c, korb_value *slots, korb_ref self, bool interruptible)
{
    struct korb_vm *const vm = c->vm;
    korb_thread_boot(c);
    if (UNLIKELY(interruptible && vm->cur_thread->in_trap))
        return korb_raise_thread_error(c, slots, "can't be called from trap context");
    for (;;) {
        KorbMutex *m = VAL2MUTEX(KORB_REF_GET(self));      /* park 跨ぎ毎に再導出 */
        struct korb_thread *const cur = vm->cur_thread;
        if (korb_mutex_owner(m) == NULL) { korb_mutex_own(m, cur, korb_cur_fid(vm)); return RESULT_OK(KORB_REF_GET(self)); }
        if (UNLIKELY(m->owner == cur))
            return korb_raise_thread_error(c, slots, m->owner_fid == korb_cur_fid(vm)
                                           ? "deadlock; recursive locking"
                                           : "deadlock; lock already owned by another fiber belonging to the same thread");
        korb_waitq_push(&m->wq_head, &m->wq_tail, cur);     /* ここから park まで alloc なし */
        cur->state = KORB_TH_PENDED;
        RESULT r = korb_thread_yield_cpu(c, slots);
        m = VAL2MUTEX(KORB_REF_GET(self));                 /* GC で動いたかもしれない */
        korb_waitq_remove(&m->wq_head, &m->wq_tail, vm->cur_thread);   /* interrupt 起床なら残っている */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (interruptible) {
            RESULT ci = korb_thread_check_ints(c, slots);
            if (UNLIKELY(ci.state != KORB_NORMAL)) return ci;
        }
        /* unlock に起こされた: ループ先頭で再取得を試みる (他が先取りしたら再 wait) */
    }
}

static RESULT
korb_mutex_unlock_core(CTX *c, korb_value *slots, korb_ref self)
{
    struct korb_vm *const vm = c->vm;
    korb_thread_boot(c);
    KorbMutex *const m = VAL2MUTEX(KORB_REF_GET(self));
    if (UNLIKELY(korb_mutex_owner(m) == NULL))
        return korb_raise_thread_error(c, slots, "Attempt to unlock a mutex which is not locked");
    if (UNLIKELY(m->owner != vm->cur_thread || m->owner_fid != korb_cur_fid(vm)))
        return korb_raise_thread_error(c, slots, "Attempt to unlock a mutex which is locked by another thread/fiber");
    korb_mutex_own(m, NULL, 0);
    korb_waitq_wake_one(vm, &m->wq_head, &m->wq_tail);
    return RESULT_OK(KORB_REF_GET(self));
}

/* __in_trap? — inside a trap handler (Queue#push skips its mutex there, as CRuby's C Queue may be pushed to) */
static RESULT
korb_m_in_trap_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self; (void)a;
    korb_thread_boot(c);
    return RESULT_OK(c->vm->cur_thread->in_trap > 0 ? KORB_TRUE : KORB_FALSE);
}
/* __trap_ctx(bool) — Signal.__deliver brackets a trap handler with it */
static RESULT
korb_m_trap_ctx(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)self;
    korb_thread_boot(c);
    struct korb_thread *const cur = c->vm->cur_thread;
    if (KORB_TRUTHY(KORB_SLICE_GET(a, 0))) cur->in_trap++;
    else if (cur->in_trap > 0) cur->in_trap--;
    return RESULT_OK(KORB_NIL);
}

static RESULT
korb_m_mutex_lock(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ (void)a; return korb_mutex_lock_core(c, slots, self, true); }

static RESULT
korb_m_mutex_unlock(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ (void)a; return korb_mutex_unlock_core(c, slots, self); }

static RESULT
korb_m_mutex_try_lock(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)a;
    korb_thread_boot(c);
    KorbMutex *const m = VAL2MUTEX(KORB_REF_GET(self));
    if (korb_mutex_owner(m) != NULL) return RESULT_OK(KORB_FALSE);
    korb_mutex_own(m, c->vm->cur_thread, korb_cur_fid(c->vm));
    return RESULT_OK(KORB_TRUE);
}

static RESULT
korb_m_mutex_locked_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    return RESULT_OK(korb_mutex_owner(VAL2MUTEX(KORB_REF_GET(self))) != NULL ? KORB_TRUE : KORB_FALSE);
}

static RESULT
korb_m_mutex_owned_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)a;
    korb_thread_boot(c);
    const KorbMutex *const m = VAL2MUTEX(KORB_REF_GET(self));
    return RESULT_OK(korb_mutex_owner(m) == c->vm->cur_thread && m->owner_fid == korb_cur_fid(c->vm) ? KORB_TRUE : KORB_FALSE);
}

/* Mutex#synchronize { … } — lock; yield; ensure unlock (block の例外でも解放) */
static RESULT
korb_m_mutex_synchronize(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                         NODE *block, korb_value *def_env, korb_value *cself)
{
    (void)a;
    if (UNLIKELY(block == NULL))
        return korb_raise_thread_error(c, slots, "must be called with a block");
    CHECK(korb_mutex_lock_core(c, slots, self, true));
    RESULT r = korb_block_yield(c, slots, block, def_env, NULL, 0, cself);
    RESULT u = korb_mutex_unlock_core(c, slots, self);
    if (r.state != KORB_NORMAL) return r;                 /* block の unwind が優先 */
    if (UNLIKELY(u.state != KORB_NORMAL)) return u;
    return r;
}

/* Mutex#sleep([sec]) — unlock して sleep、起きたら再 lock (CondVar の素) */
static RESULT
korb_m_mutex_sleep(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    double sec = -1.0;                                 /* -1 = 無期限 (引数なし / nil) */
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
        CHECK(korb_thread_tmo_arg(c, slots, KORB_SLICE_GET(a, 0), &sec));   /* a negative raises there; +Infinity comes back as -1: wait for good */
    }
    CHECK(korb_mutex_unlock_core(c, slots, self));
    struct korb_blop b; memset(&b, 0, sizeof b);
    b.kind = KORB_BLOP_TIMER;
    b.flags = KORB_BLOP_F_SPURIOUS_OK;
    if (sec >= 0) korb_blop_deadline_in(&b, sec);
    else b.flags |= KORB_BLOP_F_DEADLOCKABLE;
    struct timespec t0; korb_blop_now(&t0);
    RESULT sr = korb_blop_wait(c, slots, &b);
    struct timespec t1; korb_blop_now(&t1);
    const bool timed_out = korb_blop_deadline_passed(&b, &t1);   /* CRuby: nil when nothing woke it */
    RESULT lr = korb_mutex_lock_core(c, slots, self, false);     /* raise でも必ず再 lock を試す */
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    if (UNLIKELY(lr.state != KORB_NORMAL)) return lr;
    if (timed_out) return RESULT_OK(KORB_NIL);
    long slept = (long)(t1.tv_sec - t0.tv_sec);
    const long nd = t1.tv_nsec - t0.tv_nsec;
    if (nd > 500000000L) slept++; else if (nd < -500000000L) slept--;
    return RESULT_OK(LONG2FIX(slept < 0 ? 0 : slept));
}

/* ConditionVariable#wait(obj[, timeout]) — cv 待機列に入って obj.sleep(timeout) を
 * 呼ぶ (CRuby も #sleep への funcall なので Mutex 以外でもよい)。起床時の再 lock は
 * Mutex#sleep 側の責務。待機列からの自己除去は ensure 相当で必ず行う。 */
static RESULT
korb_m_condvar_wait(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    struct korb_vm *const vm = c->vm;
    korb_thread_boot(c);
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    struct korb_thread *const cur = vm->cur_thread;
    { KorbCondVar *cv = VAL2CONDVAR(KORB_REF_GET(self));
      korb_waitq_push(&cv->wq_head, &cv->wq_tail, cur); }
    slots[0] = KORB_SLICE_GET(a, 0);                     /* receiver of #sleep */
    slots[1] = KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_NIL;   /* CRuby は常に 1 引数 */
    const RESULT r = korb_send(c, slots + 2, korb_intern_lit(vm, "sleep", 5), 0, 1);
    { KorbCondVar *cv = VAL2CONDVAR(KORB_REF_GET(self));  /* 再導出 + 自己除去 (冪等) */
      korb_waitq_remove(&cv->wq_head, &cv->wq_tail, vm->cur_thread); }
    return r;                                             /* CRuby は #sleep の戻り値をそのまま返す */
}

static RESULT
korb_m_condvar_signal(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)a;
    korb_thread_boot(c);
    KorbCondVar *const cv = VAL2CONDVAR(KORB_REF_GET(self));
    korb_waitq_wake_one(c->vm, &cv->wq_head, &cv->wq_tail);
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT
korb_m_condvar_broadcast(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)a;
    korb_thread_boot(c);
    KorbCondVar *const cv = VAL2CONDVAR(KORB_REF_GET(self));
    while (cv->wq_head) korb_waitq_wake_one(c->vm, &cv->wq_head, &cv->wq_tail);
    return RESULT_OK(KORB_REF_GET(self));
}

/* ConditionVariable の waiter 数 (Queue#num_waiting 用) */
static RESULT
korb_m_condvar_num_waiting(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)c; (void)slots; (void)a;
    long n = 0;
    for (const struct korb_thread *t = VAL2CONDVAR(KORB_REF_GET(self))->wq_head; t; t = t->join_next)
        n += t->state != KORB_TH_DEAD;   /* a forked child's queue: the parent's waiters are gone */
    return RESULT_OK(LONG2FIX(n));
}

/* .new (korb_send_impl の name 特例から) */
static RESULT
korb_mutex_s_new(CTX *c, korb_value *slots)
{
    KorbMutex *m = korb_alloc(c, slots, sizeof(KorbMutex), KORB_OBJ_MUTEX);
    m->owner = NULL; m->wq_head = m->wq_tail = NULL;
    return RESULT_OK((korb_value)m);
}

static RESULT
korb_condvar_s_new(CTX *c, korb_value *slots)
{
    KorbCondVar *cv = korb_alloc(c, slots, sizeof(KorbCondVar), KORB_OBJ_CONDVAR);
    cv->wq_head = cv->wq_tail = NULL;
    return RESULT_OK((korb_value)cv);
}

/* ==== IO 連携 (M3): wait_readable / wait_writable / IO.select ============= */

static RESULT
korb_thread_tmo_arg(CTX *c, korb_value *slots, korb_value v, double *out)
{
    if (v == KORB_NIL) { *out = -1.0; return RESULT_OK(KORB_NIL); }   /* -1 = wait forever */
    if (UNLIKELY(korb_big_over_long(v))) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");   /* NUM2TIMET, before the sign check */
    if (FIXNUM_P(v)) *out = (double)FIX2LONG(v);
    else if (KORB_FLOAT_P(v)) *out = korb_float_val(v);
    else if (!korb_num_to_d(v, out)) {                                /* Rational / Bignum */
        /* CRuby accepts anything with #divmod: seconds = q + r (rb_time_interval) */
        const char *const cls = korb_coerce_name(c, v);
        bool got = false;
        if (KORB_OBJECT_P(v) && korb_responds_to(c, v, korb_intern_lit(c->vm, "divmod", 6))) {
            slots[0] = v; slots[1] = LONG2FIX(1);
            const RESULT dr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "divmod", 6), 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
            if (KORB_ARRAY_P(dr.value) && VAL2ARY(dr.value)->len == 2) {
                double q = 0, r = 0;
                if (korb_num_to_d(korb_ary_ptr(VAL2ARY(dr.value))[0], &q) &&
                    korb_num_to_d(korb_ary_ptr(VAL2ARY(dr.value))[1], &r)) { *out = q + r; got = true; }
            }
        }
        if (!got) return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into time interval", cls);
    }
    /* an unvalidated negative would land on the -1 "forever" sentinel and hang */
    if (isnan(*out)) return korb_raise(c, slots, KORB_E_RANGE, 0, "NaN out of Time range");
    if (*out < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "time interval must not be negative");
    if (isinf(*out)) *out = -1.0;                                     /* +Infinity: no deadline */
    return RESULT_OK(KORB_NIL);
}

/* IO#wait_readable([tmo]) / #wait_writable([tmo]) — POLL blop 1 fd。
 * ready → self、timeout → nil (CRuby)。 */
static RESULT
korb_m_io_wait_ev(CTX *c, korb_value *slots, korb_ref self, korb_slice a, short ev)
{
    const int wfd = korb_io_fd(c, KORB_REF_GET(self));
    if (UNLIKELY(wfd < 0)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    if (ev == POLLIN) KORB_IO_NEED_READ(c, slots, self); else KORB_IO_NEED_WRITE(c, slots, self);   /* rb_io_check_readable / writable */
    double tmo = -1.0;
    if (KORB_SLICE_LEN(a) >= 1) CHECK(korb_thread_tmo_arg(c, slots, KORB_SLICE_GET(a, 0), &tmo));
    if (tmo < 0) { const KorbIORep *const trep = korb_io_rep(c, KORB_REF_GET(self)); if (trep && trep->has_timeout) tmo = trep->timeout_s; }   /* no timeout given: IO#timeout (rb_io_wait) */
    if (ev == POLLIN && korb_io_read_pending_p(c, KORB_REF_GET(self))) return RESULT_OK(KORB_TRUE);   /* io_wait_readable: rb_io_read_pending */
    struct pollfd p; p.fd = wfd; p.events = ev; p.revents = 0;
    ssize_t ready = 0;
    CHECK(korb_blop_poll_wait(c, slots, &p, 1, tmo, &ready));
    if (!ready) return RESULT_OK(KORB_NIL);
    /* io_wait_event: ready, but not for the event asked (a pipe's read end polled for POLLOUT gives POLLHUP) → false */
    const short set = ev == POLLIN ? (POLLIN | POLLHUP | POLLERR) : (POLLOUT | POLLERR);
    return RESULT_OK((p.revents & (set | POLLNVAL)) ? KORB_REF_GET(self) : KORB_FALSE);
}

/* IO#__read_pending? — bytes already read ahead into the buffer (CRuby's rb_io_read_pending) */
static RESULT
korb_m_io_read_pending(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ (void)slots; (void)a; return RESULT_OK(korb_io_read_pending_p(c, KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE); }

static RESULT
korb_m_io_wait_readable(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ return korb_m_io_wait_ev(c, slots, self, a, POLLIN); }

/* IO#__io_poll(events_int, timeout_or_nil) → ready revents mask (0 = timeout)。
 * prelude の IO#wait (io/wait) が使う汎用形。 */
static RESULT
korb_m_io_poll_raw(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    const int wfd = korb_io_fd(c, KORB_REF_GET(self));
    if (UNLIKELY(wfd < 0)) return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || !FIXNUM_P(KORB_SLICE_GET(a, 0))))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "events must be an Integer");
    double tmo = -1.0;
    if (KORB_SLICE_LEN(a) >= 2) CHECK(korb_thread_tmo_arg(c, slots, KORB_SLICE_GET(a, 1), &tmo));
    if (tmo < 0) { const KorbIORep *const trep = korb_io_rep(c, KORB_REF_GET(self)); if (trep && trep->has_timeout) tmo = trep->timeout_s; }   /* rb_io_wait */
    struct pollfd p;
    p.fd = wfd;
    p.events = (short)FIX2LONG(KORB_SLICE_GET(a, 0));
    p.revents = 0;
    ssize_t ready = 0;
    CHECK(korb_blop_poll_wait(c, slots, &p, 1, tmo, &ready));
    return RESULT_OK(LONG2FIX(ready ? p.revents : 0));
}

static RESULT
korb_m_io_wait_writable(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{ return korb_m_io_wait_ev(c, slots, self, a, POLLOUT); }

/* IO.select(reads[, writes[, excepts[, timeout]]]) — pollfd 配列を 1 個の
 * POLL blop に (poll(2) 意味論そのまま: その時点で ready な全部が返る)。 */
static RESULT
korb_m_io_s_select(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)self;
    const uint32_t alen = KORB_SLICE_LEN(a);
    if (UNLIKELY(alen == 0))   /* CRuby: 1..4 arguments; without any it is not "wait forever" */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1..4)");
    double tmo = -1.0;
    if (alen >= 4) CHECK(korb_thread_tmo_arg(c, slots, KORB_SLICE_GET(a, 3), &tmo));
    uint32_t cnt[3] = { 0, 0, 0 };
    for (uint32_t s = 0; s < 3; s++) {
        const korb_value av = (alen > s) ? KORB_SLICE_GET(a, s) : KORB_NIL;
        if (av == KORB_NIL) continue;
        if (UNLIKELY(!KORB_ARRAY_P(av)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Array)", korb_type_name(av));
        cnt[s] = VAL2ARY(av)->len;
    }
    const nfds_t total = cnt[0] + cnt[1] + cnt[2];
    if (total == 0) {                              /* fd なし: ただの (無期限) sleep */
        struct korb_blop b; memset(&b, 0, sizeof b);
        b.kind = KORB_BLOP_TIMER;
        if (tmo >= 0) korb_blop_deadline_in(&b, tmo);
        CHECK(korb_blop_wait(c, slots, &b));
        return RESULT_OK(KORB_NIL);
    }
    struct pollfd pbuf[64];
    struct pollfd *pf = (total <= 64) ? pbuf : malloc(sizeof(*pf) * total);
    if (!pf) abort();
    static const short evs[3] = { POLLIN, POLLOUT, POLLPRI };
    nfds_t k = 0;
    for (uint32_t s = 0; s < 3; s++) {             /* fill (no alloc in this loop) */
        if (cnt[s] == 0) continue;
        const KorbArray *arr = VAL2ARY(KORB_SLICE_GET(a, s));
        for (uint32_t i = 0; i < cnt[s]; i++) {
            const int efd = korb_io_fd(c, korb_ary_ptr(arr)[i]);
            if (UNLIKELY(efd < 0)) {
                if (pf != pbuf) free(pf);
                return korb_raise(c, slots, KORB_E_IOERROR, 0, "closed stream");
            }
            pf[k].fd = efd; pf[k].events = evs[s]; pf[k].revents = 0; k++;
        }
    }
    /* bytes already read ahead into a stream's buffer make it readable without a
     * poll (CRuby rb_io_read_pending): expect's getc-then-select loop depends on it */
    nfds_t buffered = 0;
    for (uint32_t i = 0; i < cnt[0]; i++) {
        const KorbIORep *const rep = korb_io_rep(c, korb_ary_ptr(VAL2ARY(KORB_SLICE_GET(a, 0)))[i]);
        if (rep && rep->rpos < rep->rlen) buffered++;
    }
    ssize_t ready = 0;
    { RESULT r = korb_blop_poll_wait(c, slots, pf, total, buffered ? 0.0 : tmo, &ready);
      if (UNLIKELY(r.state != KORB_NORMAL)) { if (pf != pbuf) free(pf); return r; } }
    for (nfds_t i = 0; i < total; i++) {
        if (UNLIKELY(pf[i].revents & POLLNVAL)) {
            if (pf != pbuf) free(pf);
            return korb_raise_errno(c, slots, EBADF, NULL, NULL);
        }
    }
    for (uint32_t i = 0; buffered && i < cnt[0]; i++) {      /* no GC since the count above */
        const KorbIORep *const rep = korb_io_rep(c, korb_ary_ptr(VAL2ARY(KORB_SLICE_GET(a, 0)))[i]);
        if (rep && rep->rpos < rep->rlen && !(pf[i].revents & POLLIN)) { pf[i].revents |= POLLIN; ready++; }
    }
    if (ready == 0) { if (pf != pbuf) free(pf); return RESULT_OK(KORB_NIL); }   /* timeout */
    /* [[r], [w], [e]] — alloc を跨ぐので IO は毎回 arg 配列 (rooted) から再読出 */
    static const short want[3] = { POLLIN | POLLHUP | POLLERR, POLLOUT | POLLERR, POLLPRI };
    slots[0] = UNWRAP(korb_ary_new(c, slots, 3));
    korb_ref outer = KORB_REF_AT(&slots[0]);
    nfds_t base = 0;
    for (uint32_t s = 0; s < 3; s++) {
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, cnt[s] ? cnt[s] : 1));
        korb_ref sub = KORB_REF_AT(&slots[1]);
        for (uint32_t i = 0; i < cnt[s]; i++) {
            if (!(pf[base + i].revents & want[s])) continue;
            slots[2] = korb_ary_ptr(VAL2ARY(KORB_SLICE_GET(a, s)))[i];   /* 再読出 */
            CHECK(korb_ary_push_val(c, slots + 3, sub, slots[2]));
        }
        base += cnt[s];
        CHECK(korb_ary_push_val(c, slots + 2, outer, KORB_REF_GET(sub)));
    }
    if (pf != pbuf) free(pf);
    return RESULT_OK(KORB_REF_GET(outer));
}
