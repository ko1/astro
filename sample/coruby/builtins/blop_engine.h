/* blop engines for POLL blops (docs/io_design.md), chosen at build time: make BLOP=poll|epoll|uring.
 * poll (0) gathers every parked pollfd into one ppoll(2) per pump.  epoll (1) and io_uring (2) keep the
 * registrations in the kernel: korb_blop_eng_add at park, korb_blop_eng_del at post, and the pump only
 * collects what is ready.  Either falls back to poll(2) when it cannot be set up (vm->blop_eng_failed). */
#ifndef KORB_BLOP_ENGINE
#define KORB_BLOP_ENGINE 0
#endif
#if KORB_BLOP_ENGINE != 0 && (!defined(__linux__) || defined(__wasi__))
#undef KORB_BLOP_ENGINE
#define KORB_BLOP_ENGINE 0
#endif

#ifndef KORB_BLOP_ENG_DECLS   /* first #include (before struct korb_blop): the record type and its fields */
#define KORB_BLOP_ENG_DECLS
#if KORB_BLOP_ENGINE == 0
#define KORB_BLOP_ENG_FIELDS
#else
/* one parked pollfd: which blop and which of its fds */
struct korb_blop_fdrec {
    struct korb_blop *b;
    struct korb_blop_fdrec *next;   /* epoll: the other waiters on the same fd */
    uint32_t idx;
    uint32_t slot;                  /* io_uring: its request slot + 1, 0 = none in flight */
};
#define KORB_BLOP_ENG_FIELDS \
    struct korb_blop_fdrec rec1;            /* nfds == 1: no malloc */ \
    struct korb_blop_fdrec *recs;           /* NULL = not registered */ \
    struct korb_blop *rd_next;              /* the pump's ready list */ \
    int32_t eng_ready; \
    uint32_t eng_held;                      /* io_uring READ: the slot + 1 whose bounce buffer holds its bytes for the waiter */
#endif
#else   /* second #include (after korb_blop_post's declaration): the engine */
#if KORB_BLOP_ENGINE == 0
static inline void korb_blop_eng_add(struct korb_vm *vm, struct korb_blop *b) { (void)vm; (void)b; }
static inline void korb_blop_eng_del(struct korb_vm *vm, struct korb_blop *b) { (void)vm; (void)b; }
static void korb_blop_engine_atfork(struct korb_vm *vm) { (void)vm; }
#define KORB_BLOP_ENG_ON(vm) 0
static void korb_blop_eng_closed(struct korb_vm *vm, int fd) { (void)vm; (void)fd; }
#else

#define KORB_BLOP_ENG_ON(vm) ((vm)->blop_eng != NULL)

static int korb_blop_eng_dup_hi(int fd)   /* above the low numbers, as vm->sigfd: a script's fds don't shift */
{
    const int hi = fd >= 0 ? fcntl(fd, F_DUPFD_CLOEXEC, 100) : -1;
    if (hi < 0) return fd;
    close(fd);
    return hi;
}

static struct korb_blop_fdrec *
korb_blop_eng_recs(struct korb_blop *b)
{
    struct korb_blop_fdrec *const r = b->u.poll.nfds == 1 ? &b->rec1 : calloc(b->u.poll.nfds, sizeof *r);
    if (r == NULL) abort();
    for (nfds_t i = 0; i < b->u.poll.nfds; i++) { r[i].b = b; r[i].idx = (uint32_t)i; r[i].next = NULL; r[i].slot = 0; }
    b->eng_ready = 0;
    return r;
}
static void korb_blop_eng_recs_free(struct korb_blop *b)
{
    if (b->recs != &b->rec1) free(b->recs);
    b->recs = NULL;
}

/* the ready list → posts; each blop's result is its ready fd count */
static int
korb_blop_eng_post_ready(struct korb_vm *vm, struct korb_blop *head)
{
    int posted = 0;
    for (struct korb_blop *b = head, *nx; b; b = nx) {
        nx = b->rd_next; b->rd_next = NULL;
        korb_blop_post(vm, b, b->eng_ready);
        posted++;
    }
    return posted;
}
static inline void korb_blop_eng_mark(struct korb_blop **head, struct korb_blop_fdrec *r, short revents)
{
    struct pollfd *const pf = &r->b->u.poll.fds[r->idx];
    if (revents == 0 || pf->revents != 0) return;
    pf->revents = revents;
    if (r->b->eng_ready++ == 0) { r->b->rd_next = *head; *head = r->b; }
}

static bool korb_blop_eng_init(struct korb_vm *vm);
static void korb_blop_eng_fini(struct korb_vm *vm);
static void korb_blop_eng_reg(struct korb_vm *vm, struct korb_blop *b);
static void korb_blop_eng_unreg(struct korb_vm *vm, struct korb_blop *b);

static void korb_blop_eng_rw_reg(struct korb_vm *vm, struct korb_blop *b);
static void korb_blop_eng_rw_unreg(struct korb_vm *vm, struct korb_blop *b);
static void
korb_blop_eng_add(struct korb_vm *vm, struct korb_blop *b)
{
    if (b->kind == KORB_BLOP_READ) {               /* made only while the uring engine is on (korb_blop_rw_ok) */
        if (vm->blop_eng == NULL && (vm->blop_eng_failed || !korb_blop_eng_init(vm))) abort();   /* a fork child re-adds after making its ring */
        b->recs = &b->rec1; b->rec1.b = b; b->rec1.idx = 0; b->rec1.next = NULL; b->rec1.slot = 0;
        korb_blop_eng_rw_reg(vm, b);
        return;
    }
    if (b->kind != KORB_BLOP_POLL || b->u.poll.nfds == 0) return;
    if (vm->blop_eng == NULL && (vm->blop_eng_failed || !korb_blop_eng_init(vm))) return;
    b->recs = korb_blop_eng_recs(b);
    for (nfds_t i = 0; i < b->u.poll.nfds; i++) b->u.poll.fds[i].revents = 0;
    korb_blop_eng_reg(vm, b);
}
static void
korb_blop_eng_del(struct korb_vm *vm, struct korb_blop *b)
{
    if (b->recs == NULL) return;
    if (b->kind == KORB_BLOP_READ) { korb_blop_eng_rw_unreg(vm, b); b->recs = NULL; return; }
    korb_blop_eng_unreg(vm, b);
    korb_blop_eng_recs_free(b);
}

/* fork child: the epoll set / ring is shared with the parent — a new one, and what is still parked registers again */
static void
korb_blop_engine_atfork(struct korb_vm *vm)
{
    if (vm->blop_eng == NULL) return;
    for (struct korb_blop *b = vm->blop_pending; b; b = b->bl_next)
        if (b->recs) korb_blop_eng_recs_free(b);
    korb_blop_eng_fini(vm);
    for (struct korb_blop *b = vm->blop_pending; b; b = b->bl_next) korb_blop_eng_add(vm, b);
}

#if KORB_BLOP_ENGINE == 1   /* ---------------- epoll (EPOLLONESHOT) ---------------- */
#include <sys/epoll.h>

/* A fd stays in the set once added; each park re-arms it (one epoll_ctl), an event disarms it.  An arm
 * left by a wait that ended otherwise (timeout, another fd) may fire once later and finds no waiter. */
struct korb_ep_fd { struct korb_blop_fdrec *head; uint32_t armed; uint8_t known, always; };
struct korb_ep {
    int epfd, sigfd;
    uint32_t cap, narmed, nalways;   /* nalways: parked recs on fds epoll refuses (regular files) */
    struct korb_ep_fd *tab;          /* by fd number */
};
#define KORB_EP_SIG UINT64_MAX
#define KORB_EP_MASK (POLLIN | POLLOUT | POLLPRI | POLLRDHUP)

static bool
korb_blop_eng_init(struct korb_vm *vm)
{
    const int fd = epoll_create1(EPOLL_CLOEXEC);
    if (fd < 0) { vm->blop_eng_failed = 1; return false; }
    struct korb_ep *const ep = calloc(1, sizeof *ep);
    if (ep == NULL) abort();
    ep->epfd = korb_blop_eng_dup_hi(fd); ep->sigfd = -1;
    vm->blop_eng = ep;
    return true;
}
static void
korb_blop_eng_fini(struct korb_vm *vm)
{
    struct korb_ep *const ep = vm->blop_eng;
    close(ep->epfd); free(ep->tab); free(ep);
    vm->blop_eng = NULL;
}

/* arm `fd` for what its waiters want; a fd epoll refuses becomes `always` (probed by poll(2)) */
static void
korb_ep_arm(struct korb_ep *ep, int fd)
{
    struct korb_ep_fd *const e = &ep->tab[fd];
    uint32_t want = 0;
    for (const struct korb_blop_fdrec *r = e->head; r; r = r->next) want |= (uint32_t)r->b->u.poll.fds[r->idx].events & KORB_EP_MASK;
    want |= e->armed & KORB_EP_MASK;           /* always MOD: a number whose file closed under us (GC, C code) must not look armed */
    struct epoll_event ev = { .events = want | EPOLLONESHOT, .data.u64 = (uint64_t)fd };
    int rc = epoll_ctl(ep->epfd, e->known ? EPOLL_CTL_MOD : EPOLL_CTL_ADD, fd, &ev);
    if (rc < 0 && errno == ENOENT) rc = epoll_ctl(ep->epfd, EPOLL_CTL_ADD, fd, &ev);   /* closed and reopened under us */
    else if (rc < 0 && errno == EEXIST) rc = epoll_ctl(ep->epfd, EPOLL_CTL_MOD, fd, &ev);
    if (rc < 0) {                                  /* EPERM (regular file) / EBADF: poll(2) answers for it */
        e->always = 1; e->known = 0;
        if (e->armed) { e->armed = 0; ep->narmed--; }
        for (const struct korb_blop_fdrec *r = e->head; r; r = r->next) ep->nalways++;
        return;
    }
    e->known = 1;
    if (e->armed == 0) ep->narmed++;
    e->armed = want | POLLERR;
}

static void
korb_blop_eng_reg(struct korb_vm *vm, struct korb_blop *b)
{
    struct korb_ep *const ep = vm->blop_eng;
    for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
        const int fd = b->u.poll.fds[i].fd;
        if (fd < 0) continue;
        if ((uint32_t)fd >= ep->cap) {
            uint32_t n = ep->cap ? ep->cap : 64;
            while (n <= (uint32_t)fd) n *= 2;
            struct korb_ep_fd *const t = realloc(ep->tab, n * sizeof *t);
            if (t == NULL) abort();
            memset(t + ep->cap, 0, (n - ep->cap) * sizeof *t);
            ep->tab = t; ep->cap = n;
        }
        struct korb_ep_fd *const e = &ep->tab[fd];
        b->recs[i].next = e->head; e->head = &b->recs[i];
        if (e->always) ep->nalways++;
        else korb_ep_arm(ep, fd);
    }
}
static void
korb_blop_eng_unreg(struct korb_vm *vm, struct korb_blop *b)
{
    struct korb_ep *const ep = vm->blop_eng;
    for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
        const int fd = b->u.poll.fds[i].fd;
        if (fd < 0 || (uint32_t)fd >= ep->cap) continue;
        struct korb_ep_fd *const e = &ep->tab[fd];
        for (struct korb_blop_fdrec **pp = &e->head; *pp; pp = &(*pp)->next)
            if (*pp == &b->recs[i]) { *pp = b->recs[i].next; break; }
        if (e->always) { ep->nalways--; if (e->head == NULL) e->always = 0; }
    }
}

static void korb_blop_eng_rw_reg(struct korb_vm *vm, struct korb_blop *b) { (void)vm; (void)b; abort(); }
static void korb_blop_eng_rw_unreg(struct korb_vm *vm, struct korb_blop *b) { (void)vm; (void)b; }
/* fd closed: forget it (a new file under the same number is ADDed afresh) */
static void
korb_blop_eng_closed(struct korb_vm *vm, int fd)
{
    struct korb_ep *const ep = vm->blop_eng;
    if (ep == NULL || fd < 0 || (uint32_t)fd >= ep->cap) return;
    struct korb_ep_fd *const e = &ep->tab[fd];
    if (e->known) (void)epoll_ctl(ep->epfd, EPOLL_CTL_DEL, fd, NULL);   /* a dup'ed description keeps it otherwise */
    if (e->armed) ep->narmed--;
    e->known = 0; e->armed = 0;
}

static int
korb_blop_eng_wait(struct korb_vm *vm, int64_t wait_ns, int sigfd, bool *sig_ready)
{
    struct korb_ep *const ep = vm->blop_eng;
    if (sigfd >= 0 && ep->sigfd != sigfd) {        /* level-triggered, stays in the set; only a blocking pump reads it */
        struct epoll_event ev = { .events = EPOLLIN, .data.u64 = KORB_EP_SIG };
        if (epoll_ctl(ep->epfd, EPOLL_CTL_ADD, sigfd, &ev) == 0 || errno == EEXIST) ep->sigfd = sigfd;
    }
    if (ep->nalways) wait_ns = 0;
    if (wait_ns == 0 && ep->narmed == 0 && ep->nalways == 0 && sigfd < 0) return 0;
    struct epoll_event evs[64];
    const struct timespec ts = { (time_t)(wait_ns / 1000000000), (long)(wait_ns % 1000000000) };
    const int n = epoll_pwait2(ep->epfd, evs, 64, wait_ns < 0 ? NULL : &ts, NULL);
    struct korb_blop *ready = NULL;
    for (int k = 0; k < n; k++) {
        if (evs[k].data.u64 == KORB_EP_SIG) { if (sigfd >= 0) *sig_ready = true; continue; }
        const int fd = (int)evs[k].data.u64;
        if ((uint32_t)fd >= ep->cap) continue;
        struct korb_ep_fd *const e = &ep->tab[fd];
        if (e->armed) { e->armed = 0; ep->narmed--; }   /* oneshot: disarmed by the event */
        bool rest = false;
        for (struct korb_blop_fdrec *r = e->head; r; r = r->next) {
            const short m = (short)(evs[k].events & ((uint32_t)r->b->u.poll.fds[r->idx].events | POLLERR | POLLHUP));
            if (m) korb_blop_eng_mark(&ready, r, m); else rest = true;
        }
        if (rest) korb_ep_arm(ep, fd);             /* a waiter for another event is still parked */
    }
    if (ep->nalways)
        for (struct korb_blop *b = vm->blop_pending; b; b = b->bl_next) {
            if (b->recs == NULL) continue;
            for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
                const int fd = b->u.poll.fds[i].fd;
                if (fd < 0 || (uint32_t)fd >= ep->cap || !ep->tab[fd].always) continue;
                struct pollfd p = b->u.poll.fds[i]; p.revents = 0;
                if (poll(&p, 1, 0) > 0) korb_blop_eng_mark(&ready, &b->recs[i], p.revents);
            }
        }
    return korb_blop_eng_post_ready(vm, ready);
}

#else   /* ---------------- io_uring (IORING_OP_POLL_ADD, single shot) ---------------- */
#include <linux/io_uring.h>
#include <sys/mman.h>
#include <sys/syscall.h>

struct korb_ur {
    int fd, sigfd;
    unsigned *sq_head, *sq_tail, *sq_mask, *sq_array, *cq_head, *cq_tail, *cq_mask;
    struct io_uring_sqe *sqes;
    struct io_uring_cqe *cqes;
    unsigned sq_entries, to_submit;
    void *sq_ptr, *cq_ptr; size_t sq_sz, cq_sz, sqes_sz;
    struct korb_blop_fdrec **slot;   /* request slot → its rec; NULL = cancelled (freed when its CQE comes) */
    uint32_t nslot, *freel, nfree, inflight;
    void **sbuf; uint32_t *scap;     /* a READ slot's bounce buffer (kept with the slot) */
    struct korb_blop *deferred;      /* completions reaped while cancelling: posted by the next pump */
    uint32_t cancel_k1;              /* the READ slot + 1 being cancelled; its CQE is caught, not posted */
    int32_t cancel_res; uint8_t cancel_seen;
    uint8_t sig_polling, sig_fired;
};
#define KORB_UR_CANCEL UINT64_MAX
#define KORB_UR_SIG    (UINT64_MAX - 1)
static void korb_blop_eng_closed(struct korb_vm *vm, int fd) { (void)vm; (void)fd; }   /* a poll on a closed file completes by itself */

static int korb_ur_enter(int fd, unsigned sub, unsigned minc, unsigned flags, void *arg, size_t argsz)
{
    return (int)syscall(__NR_io_uring_enter, fd, sub, minc, flags, arg, argsz);
}

static bool
korb_blop_eng_init(struct korb_vm *vm)
{
    struct io_uring_params p; memset(&p, 0, sizeof p);
    int fd = (int)syscall(__NR_io_uring_setup, 256, &p);
    if (fd < 0) { vm->blop_eng_failed = 1; return false; }
    fd = korb_blop_eng_dup_hi(fd);
    struct korb_ur *const u = calloc(1, sizeof *u);
    if (u == NULL) abort();
    u->fd = fd; u->sigfd = -1; u->sq_entries = p.sq_entries;
    u->sq_sz = p.sq_off.array + p.sq_entries * sizeof(unsigned);
    u->cq_sz = p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe);
    const bool single = (p.features & IORING_FEAT_SINGLE_MMAP) != 0;
    if (single && u->cq_sz > u->sq_sz) u->sq_sz = u->cq_sz;
    u->sq_ptr = mmap(NULL, u->sq_sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, IORING_OFF_SQ_RING);
    u->cq_ptr = single ? u->sq_ptr : mmap(NULL, u->cq_sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, IORING_OFF_CQ_RING);
    u->sqes_sz = p.sq_entries * sizeof(struct io_uring_sqe);
    u->sqes = mmap(NULL, u->sqes_sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, IORING_OFF_SQES);
    if (u->sq_ptr == MAP_FAILED || u->cq_ptr == MAP_FAILED || u->sqes == MAP_FAILED) {
        close(fd); free(u); vm->blop_eng_failed = 1; return false;
    }
    char *const sq = u->sq_ptr, *const cq = u->cq_ptr;
    u->sq_head = (unsigned *)(sq + p.sq_off.head); u->sq_tail = (unsigned *)(sq + p.sq_off.tail);
    u->sq_mask = (unsigned *)(sq + p.sq_off.ring_mask); u->sq_array = (unsigned *)(sq + p.sq_off.array);
    u->cq_head = (unsigned *)(cq + p.cq_off.head); u->cq_tail = (unsigned *)(cq + p.cq_off.tail);
    u->cq_mask = (unsigned *)(cq + p.cq_off.ring_mask);
    u->cqes = (struct io_uring_cqe *)(cq + p.cq_off.cqes);
    vm->blop_eng = u;
    return true;
}
static void
korb_blop_eng_fini(struct korb_vm *vm)
{
    struct korb_ur *const u = vm->blop_eng;
    munmap(u->sqes, u->sqes_sz);
    if (u->cq_ptr != u->sq_ptr) munmap(u->cq_ptr, u->cq_sz);
    munmap(u->sq_ptr, u->sq_sz);
    for (uint32_t k = 0; k < u->nslot; k++) free(u->sbuf[k]);
    close(u->fd); free(u->slot); free(u->freel); free(u->sbuf); free(u->scap); free(u);
    vm->blop_eng = NULL;
}

static void korb_ur_flush(struct korb_ur *u)
{
    while (u->to_submit) {
        const int n = korb_ur_enter(u->fd, u->to_submit, 0, 0, NULL, 0);
        if (n < 0) { if (errno == EINTR) continue; break; }
        u->to_submit -= (unsigned)n;
        if (n == 0) break;
    }
}
static struct io_uring_sqe *
korb_ur_sqe(struct korb_ur *u)
{
    unsigned tail = *u->sq_tail;
    if (tail - __atomic_load_n(u->sq_head, __ATOMIC_ACQUIRE) >= u->sq_entries) {
        korb_ur_flush(u);
        if (tail - __atomic_load_n(u->sq_head, __ATOMIC_ACQUIRE) >= u->sq_entries) abort();
    }
    const unsigned i = tail & *u->sq_mask;
    struct io_uring_sqe *const s = &u->sqes[i];
    memset(s, 0, sizeof *s);
    u->sq_array[i] = i;
    return s;
}
static void korb_ur_push(struct korb_ur *u)
{
    __atomic_store_n(u->sq_tail, *u->sq_tail + 1, __ATOMIC_RELEASE);
    u->to_submit++;
}
static uint32_t korb_ur_slot(struct korb_ur *u, struct korb_blop_fdrec *r)
{
    if (u->nfree == 0) {
        const uint32_t n = u->nslot ? u->nslot * 2 : 64;
        struct korb_blop_fdrec **const s = realloc(u->slot, n * sizeof *s);
        uint32_t *const f = realloc(u->freel, n * sizeof *f);
        void **const sb = realloc(u->sbuf, n * sizeof *sb);
        uint32_t *const sc = realloc(u->scap, n * sizeof *sc);
        if (s == NULL || f == NULL || sb == NULL || sc == NULL) abort();
        for (uint32_t k = u->nslot; k < n; k++) { sb[k] = NULL; sc[k] = 0; }
        u->slot = s; u->freel = f; u->sbuf = sb; u->scap = sc;
        for (uint32_t k = n; k > u->nslot; k--) u->freel[u->nfree++] = k - 1;
        u->nslot = n;
    }
    const uint32_t k = u->freel[--u->nfree];
    u->slot[k] = r;
    u->inflight++;
    return k;
}

static void
korb_blop_eng_reg(struct korb_vm *vm, struct korb_blop *b)
{
    struct korb_ur *const u = vm->blop_eng;
    for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
        const int fd = b->u.poll.fds[i].fd;
        if (fd < 0) continue;
        const uint32_t k = korb_ur_slot(u, &b->recs[i]);
        struct io_uring_sqe *const s = korb_ur_sqe(u);
        s->opcode = IORING_OP_POLL_ADD; s->fd = fd;
        s->poll32_events = (uint32_t)(unsigned short)b->u.poll.fds[i].events;
        s->user_data = (uint64_t)k + 1;
        korb_ur_push(u);
        b->recs[i].slot = k + 1;
    }
}
static void
korb_blop_eng_unreg(struct korb_vm *vm, struct korb_blop *b)
{
    struct korb_ur *const u = vm->blop_eng;
    for (nfds_t i = 0; i < b->u.poll.nfds; i++) {
        const uint32_t k1 = b->recs[i].slot;
        if (k1 == 0) continue;
        u->slot[k1 - 1] = NULL;                    /* its CQE (fired or cancelled) frees the slot */
        struct io_uring_sqe *const s = korb_ur_sqe(u);
        s->opcode = IORING_OP_POLL_REMOVE; s->fd = -1; s->addr = k1;
        s->user_data = KORB_UR_CANCEL;
        korb_ur_push(u);
        b->recs[i].slot = 0;
    }
}

static void
korb_ur_reap(struct korb_ur *u, struct korb_blop **ready)
{
    unsigned head = *u->cq_head;
    const unsigned tail = __atomic_load_n(u->cq_tail, __ATOMIC_ACQUIRE);
    for (; head != tail; head++) {
        const struct io_uring_cqe *const e = &u->cqes[head & *u->cq_mask];
        if (e->user_data == KORB_UR_CANCEL) continue;
        if (e->user_data == KORB_UR_SIG) { u->sig_polling = 0; u->sig_fired = 1; continue; }
        const uint32_t k = (uint32_t)(e->user_data - 1);
        struct korb_blop_fdrec *const r = u->slot[k];
        u->slot[k] = NULL; u->inflight--;
        if (u->cancel_k1 == k + 1) {               /* the READ being cancelled: what it got is the result */
            u->cancel_seen = 1; u->cancel_res = e->res;
            if (e->res <= 0) u->freel[u->nfree++] = k;   /* bytes stay with the slot for the waiter */
            continue;
        }
        if (r == NULL || r->b->kind != KORB_BLOP_READ || e->res <= 0) u->freel[u->nfree++] = k;
        if (r == NULL) continue;                  /* cancelled */
        r->slot = 0;
        if (r->b->kind == KORB_BLOP_READ) {        /* the waiter copies out of the slot when it runs (korb_blop_rw_take) */
            r->b->eng_held = e->res > 0 ? k + 1 : 0;
            r->b->eng_ready = e->res;
            r->b->rd_next = *ready; *ready = r->b;
            continue;
        }
        korb_blop_eng_mark(ready, r, e->res < 0 ? POLLNVAL : (short)e->res);
    }
    __atomic_store_n(u->cq_head, head, __ATOMIC_RELEASE);
}

/* a READ's bytes, once its waiter runs: copied to wherever they go now (a String may have moved), the slot given back */
static void
korb_blop_rw_take(struct korb_vm *vm, struct korb_blop *b, void *dst, size_t n)
{
    struct korb_ur *const u = vm->blop_eng;
    if (b->eng_held == 0) return;
    if (dst != NULL && n > 0) memcpy(dst, u->sbuf[b->eng_held - 1], n);
    u->freel[u->nfree++] = b->eng_held - 1;
    b->eng_held = 0;
}
/* io.c may read through the ring: the engine is (or can be) up */
static bool korb_blop_rw_ok(struct korb_vm *vm) { return vm->blop_eng != NULL || (!vm->blop_eng_failed && korb_blop_eng_init(vm)); }

static void
korb_blop_eng_rw_reg(struct korb_vm *vm, struct korb_blop *b)
{
    struct korb_ur *const u = vm->blop_eng;
    const uint32_t k = korb_ur_slot(u, &b->rec1);
    const size_t len = b->u.rw.len;
    if (u->scap[k] < len) {
        const uint32_t cap = len < 65536 ? 65536 : (uint32_t)len;
        free(u->sbuf[k]);
        if ((u->sbuf[k] = malloc(cap)) == NULL) abort();
        u->scap[k] = cap;
    }
    struct io_uring_sqe *const s = korb_ur_sqe(u);
    s->opcode = IORING_OP_READ; s->fd = b->u.rw.fd;
    s->addr = (uint64_t)(uintptr_t)u->sbuf[k]; s->len = (uint32_t)len; s->off = (uint64_t)-1;   /* the file position */
    s->user_data = (uint64_t)k + 1;
    korb_ur_push(u);
    b->rec1.slot = k + 1;
    b->eng_ready = 0; b->eng_held = 0;
}
/* the blop is being posted for another reason: take it off the deferred list (its stack goes away), and stop a READ
 * still in flight — waiting for its CQE here, so bytes it already took become the result (KORB_BLOP_F_ENGRES) */
static void
korb_blop_eng_rw_unreg(struct korb_vm *vm, struct korb_blop *b)
{
    struct korb_ur *const u = vm->blop_eng;
    for (struct korb_blop **pp = &u->deferred; *pp; pp = &(*pp)->rd_next)
        if (*pp == b) { *pp = b->rd_next; b->rd_next = NULL; b->flags |= KORB_BLOP_F_ENGRES; return; }   /* completed, not yet posted */
    const uint32_t k1 = b->rec1.slot;
    if (k1 == 0) return;
    b->rec1.slot = 0;
    u->slot[k1 - 1] = NULL;
    struct io_uring_sqe *const s = korb_ur_sqe(u);
    s->opcode = IORING_OP_ASYNC_CANCEL; s->fd = -1; s->addr = k1;
    s->user_data = KORB_UR_CANCEL;
    korb_ur_push(u);
    u->cancel_k1 = k1; u->cancel_seen = 0;
    while (!u->cancel_seen) {
        const int n = korb_ur_enter(u->fd, u->to_submit, 1, IORING_ENTER_GETEVENTS, NULL, 0);
        if (n > 0) u->to_submit -= (unsigned)n < u->to_submit ? (unsigned)n : u->to_submit;
        else if (n < 0 && errno != EINTR && errno != EBUSY) break;
        korb_ur_reap(u, &u->deferred);
    }
    u->cancel_k1 = 0;
    if (u->cancel_seen && u->cancel_res >= 0) {    /* data (or EOF) before the cancel reached it */
        b->eng_held = u->cancel_res > 0 ? k1 : 0;
        b->eng_ready = u->cancel_res;
        b->flags |= KORB_BLOP_F_ENGRES;
    }
}

static int
korb_blop_eng_wait(struct korb_vm *vm, int64_t wait_ns, int sigfd, bool *sig_ready)
{
    struct korb_ur *const u = vm->blop_eng;
    if (sigfd >= 0 && !u->sig_polling) {
        struct io_uring_sqe *const s = korb_ur_sqe(u);
        s->opcode = IORING_OP_POLL_ADD; s->fd = sigfd; s->poll32_events = POLLIN;
        s->user_data = KORB_UR_SIG;
        korb_ur_push(u);
        u->sig_polling = 1;
    }
    struct korb_blop *ready = u->deferred;          /* reaped while a READ was being cancelled */
    u->deferred = NULL;
    korb_ur_reap(u, &ready);                       /* the ring is shared memory: no syscall when something is there */
    if (ready != NULL || (sigfd >= 0 && u->sig_fired)) wait_ns = 0;
    if (wait_ns == 0) {
        if (u->to_submit) { korb_ur_flush(u); korb_ur_reap(u, &ready); }
    } else {
        struct __kernel_timespec ts = { wait_ns / 1000000000, wait_ns % 1000000000 };
        struct io_uring_getevents_arg arg; memset(&arg, 0, sizeof arg);
        arg.ts = wait_ns < 0 ? 0 : (uint64_t)(uintptr_t)&ts;
        const unsigned sub = u->to_submit;
        const int n = korb_ur_enter(u->fd, sub, 1, IORING_ENTER_GETEVENTS | IORING_ENTER_EXT_ARG, &arg, sizeof arg);
        if (n > 0) u->to_submit -= (unsigned)n < sub ? (unsigned)n : sub;
        else if (n < 0 && errno != ETIME && errno != EINTR && errno != EBUSY) u->to_submit = 0;
        korb_ur_reap(u, &ready);
    }
    if (sigfd >= 0 && u->sig_fired) { *sig_ready = true; u->sig_fired = 0; }
    return korb_blop_eng_post_ready(vm, ready);
}
#endif
#endif
#endif
