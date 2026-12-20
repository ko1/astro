/* koruby — socket.c: the raw BSD-socket primitives.  The Ruby class
 * hierarchy (BasicSocket / IPSocket / TCPSocket / TCPServer / UNIXSocket /
 * UNIXServer / Socket / Addrinfo) lives in lib/socket.rb and drives these.
 * #included into korb_runtime.c's TU, after io.c (korb_io_make is used to wrap
 * an accepted descriptor).
 *
 * Addresses cross the boundary as plain Ruby data, never as packed sockaddr
 * blobs: an address is [family_string, port, hostname, numeric_address], the
 * same shape Addrinfo#to_a and BasicSocket#getsockname report.
 */
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/udp.h>
#if defined(AF_PACKET) && defined(__linux__)
#  include <netpacket/packet.h>
#endif
/* UDP_CORK / UDP_GRO live in linux/udp.h, which redefines struct udphdr — take
 * just the numbers rather than the header. */
#if defined(__linux__) && !defined(UDP_CORK)
#  define UDP_CORK 1
#endif
#if defined(__linux__) && !defined(UDP_ENCAP)
#  define UDP_ENCAP 100
#endif

/* Build ["AF_INET"|"AF_INET6"|"AF_UNIX", port, host, addr] for a sockaddr. */
static RESULT korb_sock_addr_ary(CTX *c, korb_value *slots, const struct sockaddr *sa, socklen_t len) {
    char host[NI_MAXHOST] = "", serv[NI_MAXSERV] = "";
    const char *fam = "AF_UNSPEC";
    int port = 0;
    size_t hlen = SIZE_MAX;   /* a UNIX path's length when it may hold NULs (an abstract name), else strlen */
    if (sa->sa_family == AF_INET || sa->sa_family == AF_INET6) {
        fam = sa->sa_family == AF_INET ? "AF_INET" : "AF_INET6";
        /* a caller-supplied sockaddr String may be shorter than the struct
         * (Socket.sockaddr_in packs 28 bytes for IPv6); getnameinfo wants the
         * family's own length */
        const socklen_t want = (sa->sa_family == AF_INET) ? (socklen_t)sizeof(struct sockaddr_in)
                                                          : (socklen_t)sizeof(struct sockaddr_in6);
        if (getnameinfo(sa, want, host, sizeof host, serv, sizeof serv,
                        NI_NUMERICHOST | NI_NUMERICSERV) == 0)
            port = atoi(serv);
        (void)len;
    } else if (sa->sa_family == AF_UNIX) {
        fam = "AF_UNIX";
        const struct sockaddr_un *un = (const struct sockaddr_un *)sa;
        /* An unnamed (or auto-bound) UNIX socket reports only sun_family, so
         * sun_path holds no string at all — reading it yields stack garbage. */
        const size_t off = offsetof(struct sockaddr_un, sun_path);
        if ((size_t)len > off) {
            size_t avail = (size_t)len - off;
            if (avail > sizeof un->sun_path) avail = sizeof un->sun_path;
            /* rsock_unixpath_len: an abstract name (leading NUL) is every byte addrlen covers */
            size_t plen = (un->sun_path[0] == '\0' && avail > 1) ? avail : strnlen(un->sun_path, avail);
            if (plen >= sizeof host) plen = sizeof host - 1;
            memcpy(host, un->sun_path, plen);
            host[plen] = '\0';
            hlen = plen;
        }
    }
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref ar = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, fam, (uint32_t)strlen(fam)));
    CHECK(korb_ary_push_val(c, slots + 2, ar, slots[1]));
    CHECK(korb_ary_push_val(c, slots + 2, ar, LONG2FIX(port)));
    const uint32_t hn = (uint32_t)(hlen != SIZE_MAX ? hlen : strlen(host));
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, host, hn));
    CHECK(korb_ary_push_val(c, slots + 2, ar, slots[1]));
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, host, hn));
    CHECK(korb_ary_push_val(c, slots + 2, ar, slots[1]));
    return RESULT_OK(KORB_REF_GET(ar));
}

static RESULT korb_raise_resolution_error_code(CTX *c, korb_value *slots, const char *msg, int code);

/* glibc truncates a numeric service to 16 bits; CRuby rejects it (raddrinfo.c ruby_getaddrinfo__port_range) */
static int korb_sock_gai(const char *const host, const char *const serv, const struct addrinfo *const hints, struct addrinfo **const res) {
    if (serv && *serv && strspn(serv, "0123456789") == strlen(serv) && strtoul(serv, NULL, 10) > 65535) return EAI_SERVICE;
    return getaddrinfo(host, serv, hints, res);
}

/* Fill a sockaddr from (family, host, service).  `serv` is what getaddrinfo(3)
 * calls a service: a port number in decimal *or* a name from /etc/services
 * ("smtp").  AF_UNIX uses `host` as the path.  Host follows CRuby's host_str:
 * "" / "<any>" are INADDR_ANY, "<broadcast>" the broadcast address, and NULL
 * is left to getaddrinfo(3) (wildcard with AI_PASSIVE in `flags`, else
 * loopback).  Answers 0, or the EAI_* code. */
static int korb_sock_fill_addr_s(int family, const char *host, const char *serv, int flags,
                                 struct sockaddr_storage *ss, socklen_t *len) {
    memset(ss, 0, sizeof *ss);
    if (family == AF_UNIX) {
        struct sockaddr_un *un = (struct sockaddr_un *)ss;
        un->sun_family = AF_UNIX;
        if (host && host[0] == '\0' && host[1] != '\0') {   /* Linux abstract name: "\0name", its length exactly ("" stays unnamed) */
            const size_t m = strnlen(host + 1, sizeof un->sun_path - 1);
            memcpy(un->sun_path + 1, host + 1, m);
            *len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + m);
            return 0;
        }
        if (!host || host[0] == '\0') {                  /* rsock_unix_sockaddr_len: "" is autobind, the family alone */
            *len = (socklen_t)sizeof(sa_family_t);
            return 0;
        }
        snprintf(un->sun_path, sizeof un->sun_path, "%s", host);
        *len = (socklen_t)sizeof(struct sockaddr_un);
        return 0;
    }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = family;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = flags;
    if (host && (host[0] == '\0' || !strcmp(host, "<any>"))) {
        host = (family == AF_INET6) ? "::" : "0.0.0.0";
        hints.ai_flags |= AI_NUMERICHOST;
    } else if (host && !strcmp(host, "<broadcast>")) {
        host = "255.255.255.255";
        hints.ai_flags |= AI_NUMERICHOST;
    }
    const int gr = korb_sock_gai(host, (serv && serv[0]) ? serv : NULL, &hints, &res);
    if (gr != 0) return gr;
    if (res == NULL) return EAI_NONAME;
    memcpy(ss, res->ai_addr, res->ai_addrlen);
    *len = res->ai_addrlen;
    freeaddrinfo(res);
    return 0;
}

static int korb_sock_fill_addr(int family, const char *host, int port, int flags,
                               struct sockaddr_storage *ss, socklen_t *len) {
    char portbuf[16];
    snprintf(portbuf, sizeof portbuf, "%d", port);
    return korb_sock_fill_addr_s(family, host, portbuf, flags, ss, len);
}

/* Socket::ResolutionError for a failed getaddrinfo(3), with the host as given appended, inspected
 * (CRuby's rsock_raise_resolution_error_for_host) */
static RESULT korb_sock_raise_gai_host(CTX *c, korb_value *slots, int gr, korb_value hostv) {
    char m[768];
    const int ml = snprintf(m, sizeof m, "getaddrinfo: %s", gai_strerror(gr));
    if (hostv != KORB_NIL && hostv != KORB_FALSE && ml > 0 && (size_t)ml < sizeof m) {
        slots[0] = hostv;
        const RESULT ir = korb_send(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0);
        if (ir.state == KORB_NORMAL && KORB_STRING_P(ir.value)) {
            uint32_t n; const char *const p = korb_str_cstr_len(ir.value, &n);
            snprintf(m + ml, sizeof m - (size_t)ml, " %.*s", (int)n, p);
        }
    }
    return korb_raise_resolution_error_code(c, slots, m, gr);
}

/* Render a port argument as a getaddrinfo service string: an Integer becomes
 * decimal, a String/Symbol passes through as a service name. */
static void korb_sock_serv_arg(CTX *c, korb_value v, char *buf, size_t cap) {
    if (FIXNUM_P(v))            snprintf(buf, cap, "%lld", (long long)FIX2LONG(v));
    else if (KORB_STRING_P(v)) {
        uint32_t n; const char *const p = korb_str_cstr_len(v, &n);
        if (n >= cap) n = (uint32_t)cap - 1;
        memcpy(buf, p, n);
        buf[n] = '\0';
    }
    else if (SYMBOL_P(v))       snprintf(buf, cap, "%s", korb_sym_name(c->vm, SYM2ID(v)));
    else                        buf[0] = '\0';
}

static int korb_sock_family_of(CTX *c, korb_value v) {
    if (FIXNUM_P(v)) return (int)FIX2LONG(v);
    if (KORB_STRING_P(v)) {
        uint32_t n; const char *s = korb_str_cstr_len(v, &n);
        if (n >= 8 && !memcmp(s, "AF_INET6", 8)) return AF_INET6;
        if (n >= 7 && !memcmp(s, "AF_INET", 7))  return AF_INET;
        if (n >= 7 && !memcmp(s, "AF_UNIX", 7))  return AF_UNIX;
    }
    (void)c;
    return AF_INET;
}

/* Copy a String argument into a NUL-terminated stack buffer (nil → ""). */
static bool korb_sock_cstr(korb_value v, char *buf, size_t cap) {
    if (v == KORB_NIL) { buf[0] = '\0'; return true; }
    if (!KORB_STRING_P(v)) return false;
    uint32_t n; const char *s = korb_str_cstr_len(v, &n);
    if (n >= cap) n = (uint32_t)cap - 1;
    memcpy(buf, s, n); buf[n] = '\0';
    if (n + 1 < cap) buf[n + 1] = '\0';   /* "" is not "\0name": fill_addr reads buf[1] for an abstract name */
    return true;
}

/* __sock_open(family, type, protocol) → fd */
static RESULT korb_m_sock_open(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fam = korb_sock_family_of(c, KORB_SLICE_GET(a, 0));
    const int typ = FIXNUM_P(KORB_SLICE_GET(a, 1)) ? (int)FIX2LONG(KORB_SLICE_GET(a, 1)) : SOCK_STREAM;
    const int pro = (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 2)) : 0;
    const int fd = socket(fam, typ, pro);
    if (fd < 0) return korb_raise_errno(c, slots, errno, "socket", "");
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    return RESULT_OK(LONG2FIX(fd));
}

/* CRuby's rsock_syserr_fail_host_port: "<strerror> - <func>(2) for \"<host>\" port <port>" */
static RESULT korb_sock_raise_hp(CTX *c, korb_value *slots, const int e, const char *const func, const int fam,
                                 const char *const host, const char *const serv) {
    char d[700];
    if (fam == AF_UNIX)   /* rsock_syserr_fail_path: "connect(2) for <path>" (bind too), an abstract name as \0name */
        snprintf(d, sizeof d, "connect(2) for %s%s", host[0] == '\0' ? "\\0" : "", host[0] == '\0' ? host + 1 : host);
    else
        snprintf(d, sizeof d, "%s(2) for \"%s\" port %s", func, host, serv);
    return korb_raise_errno(c, slots, e, NULL, d);
}
/* connect(2) on a descriptor koruby made non-blocking returns EINPROGRESS and
 * completes asynchronously.  Park on POLLOUT and then read SO_ERROR — that is
 * the only way to learn whether it actually connected.  `host` is a stack
 * buffer, so it survives the park's GC. */
static RESULT korb_sock_finish_connect(CTX *c, korb_value *slots, int fd, const int fam, const char *host, const char *serv, double timeout) {
    struct pollfd pf; pf.fd = fd; pf.events = POLLOUT; pf.revents = 0;
    ssize_t ready = 0;
    const RESULT pr = korb_blop_poll_wait(c, slots, &pf, 1, timeout, &ready);
    if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
    if (timeout >= 0.0 && ready == 0)                  /* the wait expired before the connect finished */
        return korb_raise_io_timeout(c, slots, "Connect timed out!");
    int err = 0; socklen_t el = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) != 0)
        return korb_sock_raise_hp(c, slots, errno, "connect", fam, host, serv);
    if (err != 0) return korb_sock_raise_hp(c, slots, err, "connect", fam, host, serv);
    return RESULT_OK(LONG2FIX(0));
}

/* __sock_connect(fd, family, host, port_or_service[, timeout[, nonblock]]).
 * nonblock: leave the fd O_NONBLOCK and answer nil (not park) on EINPROGRESS. */
static RESULT korb_m_sock_connect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int fam = korb_sock_family_of(c, KORB_SLICE_GET(a, 1));
    char host[512], serv[64];
    if (!korb_sock_cstr(KORB_SLICE_GET(a, 2), host, sizeof host))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 2), "String");
    korb_sock_serv_arg(c, KORB_SLICE_GET(a, 3), serv, sizeof serv);
    struct sockaddr_storage ss; socklen_t len = 0;
    { const int gr = korb_sock_fill_addr_s(fam, host, serv, 0, &ss, &len);
      if (gr != 0) return korb_sock_raise_gai_host(c, slots, gr, KORB_SLICE_GET(a, 2)); }
    double tmo = -1.0;                                 /* optional 5th arg: seconds, or nil for no limit */
    const korb_value tv = (KORB_SLICE_LEN(a) >= 5) ? KORB_SLICE_GET(a, 4) : KORB_NIL;
    if (tv != KORB_NIL && !korb_num_to_d(tv, &tmo)) tmo = -1.0;
    const bool nonblock = KORB_SLICE_LEN(a) >= 6 && KORB_TRUTHY(KORB_SLICE_GET(a, 5));
    if (nonblock) {
        const int fl = fcntl(fd, F_GETFL);
        if (fl >= 0 && !(fl & O_NONBLOCK)) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        const int cr = connect(fd, (struct sockaddr *)&ss, len);
        if (cr == 0) return RESULT_OK(LONG2FIX(0));
        if (errno == EINPROGRESS || errno == EALREADY || errno == EINTR) return RESULT_OK(KORB_NIL);
        return korb_sock_raise_hp(c, slots, errno, "connect", fam, host, serv);
    }
    /* Always out non-blocking, the flag put back after: a connect blocked in the kernel would stop every green
     * thread (the 7th of 16 clients against a backlog-5 server waited on accepts that could not run), and a
     * bounded one has to be able to give up.  The wait below parks on the blop. */
    int saved_fl = -1;
    {
        saved_fl = fcntl(fd, F_GETFL);
        if (saved_fl >= 0 && !(saved_fl & O_NONBLOCK)) (void)fcntl(fd, F_SETFL, saved_fl | O_NONBLOCK);
        else saved_fl = -1;
    }
    const int cr = connect(fd, (struct sockaddr *)&ss, len);
    const int cerr = errno;
    if (cr == 0) {
        if (saved_fl >= 0) (void)fcntl(fd, F_SETFL, saved_fl);
        return RESULT_OK(LONG2FIX(0));
    }
    if (cerr == EINPROGRESS || cerr == EALREADY || cerr == EINTR) {
        const RESULT r = korb_sock_finish_connect(c, slots, fd, fam, host, serv, tmo);
        if (saved_fl >= 0) (void)fcntl(fd, F_SETFL, saved_fl);
        return r;
    }
    if (saved_fl >= 0) (void)fcntl(fd, F_SETFL, saved_fl);
    return korb_sock_raise_hp(c, slots, cerr, "connect", fam, host, serv);
}

/* __sock_bind(fd, family, host, port) */
static RESULT korb_m_sock_bind(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int fam = korb_sock_family_of(c, KORB_SLICE_GET(a, 1));
    char host[512];
    if (!korb_sock_cstr(KORB_SLICE_GET(a, 2), host, sizeof host))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 2), "String");
    char serv[64];
    korb_sock_serv_arg(c, KORB_SLICE_GET(a, 3), serv, sizeof serv);
    struct sockaddr_storage ss; socklen_t len = 0;
    { const int gr = korb_sock_fill_addr_s(fam, host, serv, AI_PASSIVE, &ss, &len);
      if (gr != 0) return korb_sock_raise_gai_host(c, slots, gr, KORB_SLICE_GET(a, 2)); }
    if (bind(fd, (struct sockaddr *)&ss, len) != 0) return korb_sock_raise_hp(c, slots, errno, "bind", fam, host, serv);
    return RESULT_OK(LONG2FIX(0));
}

static RESULT korb_m_sock_listen(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int bl = FIXNUM_P(KORB_SLICE_GET(a, 1)) ? (int)FIX2LONG(KORB_SLICE_GET(a, 1)) : 5;
    if (listen(fd, bl) != 0) return korb_raise_errno(c, slots, errno, "listen", "");
    /* "poll says readable" does not guarantee accept(2) won't block — a spurious
       wakeup or a connection aborted between poll and accept both do.  Make the
       listening fd non-blocking so accept returns EAGAIN instead of freezing the
       scheduler; lib/socket.rb parks on POLL and retries. */
    const int fl = fcntl(fd, F_GETFL);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    return RESULT_OK(LONG2FIX(0));
}

/* __sock_accept(fd) → [fd, [family, port, host, addr]] */
static RESULT korb_m_sock_accept(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    struct sockaddr_storage ss; socklen_t len = sizeof ss;
    memset(&ss, 0, sizeof ss);
    const int nfd = accept(fd, (struct sockaddr *)&ss, &len);
    if (nfd < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)   /* false: a non-blocking fiber, which may have a scheduler */
            return RESULT_OK(UNLIKELY(c->vm->running_fiber != NULL && !c->vm->running_fiber->blocking) ? KORB_FALSE : KORB_NIL);
        return korb_raise_errno(c, slots, errno, "accept", "");
    }
    (void)fcntl(nfd, F_SETFD, FD_CLOEXEC);
    slots[0] = UNWRAP(korb_sock_addr_ary(c, slots, (struct sockaddr *)&ss, len));
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 2));
    korb_ref pair = KORB_REF_AT(&slots[1]);
    CHECK(korb_ary_push_val(c, slots + 2, pair, LONG2FIX(nfd)));
    CHECK(korb_ary_push_val(c, slots + 2, pair, slots[0]));
    return RESULT_OK(KORB_REF_GET(pair));
}

/* __sock_name(fd, peer?) → [family, port, host, addr] */
static RESULT korb_m_sock_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const bool peer = KORB_TRUTHY(KORB_SLICE_GET(a, 1));
    struct sockaddr_storage ss; socklen_t len = sizeof ss;
    memset(&ss, 0, sizeof ss);
    const int r = peer ? getpeername(fd, (struct sockaddr *)&ss, &len)
                       : getsockname(fd, (struct sockaddr *)&ss, &len);
    if (r != 0) return korb_raise_errno(c, slots, errno, peer ? "getpeername" : "getsockname", "");
    return korb_sock_addr_ary(c, slots, (struct sockaddr *)&ss, len);
}

/* Socket::ResolutionError (Ruby 3.3+, a SocketError) — the class lives in
 * lib/socket.rb, so raise a plain exception carrying it as #class. */
static RESULT
korb_raise_resolution_error_code(CTX *c, korb_value *slots, const char *msg, int code)
{
    const korb_value sock = korb_const_get(c->vm, korb_intern_lit(c->vm, "Socket", 6));
    korb_value cls = KORB_NIL;
    if (KORB_CLASS_P(sock)) {
        const uint32_t nm = korb_intern_lit(c->vm, "ResolutionError", 15);
        const uint32_t ix = korb_const_index_owned(c->vm, nm, sock);
        if (ix != UINT32_MAX) cls = c->vm->const_vals[ix];
    }
    slots[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "%s", msg);
    if (KORB_CLASS_P(slots[0]) && KORB_EXC_P(r.value)) {
        slots[1] = r.value;
        korb_exc_class_set(c, VAL2EXC(slots[1]), slots[0]);
        /* #error_code is the EAI_* value getaddrinfo(3) returned */
        korb_exc_ivar_set(c, slots + 2, KORB_REF_AT(&slots[1]),
                          ID2SYM(korb_intern_lit(c->vm, "@error_code", 11)), LONG2FIX(code));
        r.value = slots[1];
    }
    return r;
}
static RESULT korb_raise_resolution_error(CTX *c, korb_value *slots, const char *msg) {
    return korb_raise_resolution_error_code(c, slots, msg, 0);
}

/* __sock_getaddrinfo(host, port, family, socktype[, flags[, protocol]]) → [[family, port, host, addr, socktype, protocol], …] */
static RESULT korb_m_sock_getaddrinfo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    char host[512], portbuf[64];
    if (!korb_sock_cstr(KORB_SLICE_GET(a, 0), host, sizeof host))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 0), "String");
    const korb_value pv = KORB_SLICE_GET(a, 1);
    if (FIXNUM_P(pv)) snprintf(portbuf, sizeof portbuf, "%lld", (long long)FIX2LONG(pv));
    else if (!korb_sock_cstr(pv, portbuf, sizeof portbuf)) portbuf[0] = '\0';
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = (KORB_SLICE_LEN(a) >= 3 && KORB_SLICE_GET(a, 2) != KORB_NIL)
                        ? korb_sock_family_of(c, KORB_SLICE_GET(a, 2)) : AF_UNSPEC;
    hints.ai_socktype = (KORB_SLICE_LEN(a) >= 4 && FIXNUM_P(KORB_SLICE_GET(a, 3)))
                        ? (int)FIX2LONG(KORB_SLICE_GET(a, 3)) : 0;
    hints.ai_protocol = (KORB_SLICE_LEN(a) >= 6 && FIXNUM_P(KORB_SLICE_GET(a, 5)))
                        ? (int)FIX2LONG(KORB_SLICE_GET(a, 5)) : 0;
    /* the caller's ai_flags decide; with no host and no AI_PASSIVE, getaddrinfo(3)
     * answers the loopback (a client address), which is what CRuby reports */
    if (KORB_SLICE_LEN(a) >= 5 && FIXNUM_P(KORB_SLICE_GET(a, 4))) hints.ai_flags = (int)FIX2LONG(KORB_SLICE_GET(a, 4));
    /* CRuby's host_str: nil is NULL, but "" is INADDR_ANY spelled out */
    const char *hp = host;
    if (KORB_SLICE_GET(a, 0) == KORB_NIL) hp = NULL;
    else if (host[0] == '\0' || !strcmp(host, "<any>")) { hp = "0.0.0.0"; hints.ai_flags |= AI_NUMERICHOST; }
    else if (!strcmp(host, "<broadcast>")) { hp = "255.255.255.255"; hints.ai_flags |= AI_NUMERICHOST; }
    const int gr = korb_sock_gai(hp, portbuf[0] ? portbuf : NULL, &hints, &res);
    if (gr != 0) return korb_sock_raise_gai_host(c, slots, gr, KORB_SLICE_GET(a, 0));
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref list = KORB_REF_AT(&slots[0]);
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        slots[1] = UNWRAP(korb_sock_addr_ary(c, slots + 1, ai->ai_addr, ai->ai_addrlen));
        korb_ref one = KORB_REF_AT(&slots[1]);
        CHECK(korb_ary_push_val(c, slots + 2, one, LONG2FIX(ai->ai_family)));   /* CRuby's 5th element */
        CHECK(korb_ary_push_val(c, slots + 2, one, LONG2FIX(ai->ai_socktype)));
        CHECK(korb_ary_push_val(c, slots + 2, one, LONG2FIX(ai->ai_protocol)));
        if (ai->ai_canonname) {                          /* AI_CANONNAME: the 8th element */
            slots[2] = UNWRAP(korb_str_new(c, slots + 2, ai->ai_canonname, (uint32_t)strlen(ai->ai_canonname)));
            CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        }
        CHECK(korb_ary_push_val(c, slots + 2, list, KORB_REF_GET(one)));
    }
    freeaddrinfo(res);
    return RESULT_OK(KORB_REF_GET(list));
}

/* __sock_servbyname(name, proto) → port (host byte order), or nil. */
static RESULT korb_m_sock_servbyname(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    char nm[128], pr[32];
    if (!korb_sock_cstr(KORB_SLICE_GET(a, 0), nm, sizeof nm))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 0), "String");
    if (KORB_SLICE_LEN(a) < 2 || !korb_sock_cstr(KORB_SLICE_GET(a, 1), pr, sizeof pr)) snprintf(pr, sizeof pr, "tcp");
    const struct servent *const se = getservbyname(nm, pr);
    if (se == NULL) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX((korb_sword_t)ntohs((uint16_t)se->s_port)));
}

/* __sock_servbyport(port, proto) → the service name, or nil. */
static RESULT korb_m_sock_servbyport(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value pv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!FIXNUM_P(pv)))
        return korb_raise_no_conv(c, slots, pv, "Integer");
    char pr[32];
    if (KORB_SLICE_LEN(a) < 2 || !korb_sock_cstr(KORB_SLICE_GET(a, 1), pr, sizeof pr)) snprintf(pr, sizeof pr, "tcp");
    const struct servent *const se = getservbyport(htons((uint16_t)FIX2LONG(pv)), pr);
    if (se == NULL) return RESULT_OK(KORB_NIL);
    return korb_str_new(c, slots, se->s_name, (uint32_t)strlen(se->s_name));
}

/* __sock_hostbyaddr(packed_addr, family) → [name, [aliases], addrtype, packed]. */
static RESULT korb_m_sock_hostbyaddr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value av = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(av)))
        return korb_raise_no_conv(c, slots, av, "String");
    const uint32_t alen = VAL2STR(av)->len;
    int fam = (KORB_SLICE_LEN(a) >= 2 && FIXNUM_P(KORB_SLICE_GET(a, 1)))
                ? (int)FIX2LONG(KORB_SLICE_GET(a, 1)) : (alen == 16 ? AF_INET6 : AF_INET);
    struct sockaddr_storage ss;
    memset(&ss, 0, sizeof ss);
    socklen_t sl;
    if (fam == AF_INET6) {
        if (UNLIKELY(alen != 16)) return korb_raise_resolution_error_code(c, slots, "host not found", 0);
        struct sockaddr_in6 *const s6 = (struct sockaddr_in6 *)&ss;
        s6->sin6_family = AF_INET6;
        memcpy(&s6->sin6_addr, korb_str_ptr(VAL2STR(av)), 16);
        sl = sizeof *s6;
    } else {
        if (UNLIKELY(alen != 4)) return korb_raise_resolution_error_code(c, slots, "host not found", 0);
        struct sockaddr_in *const s4 = (struct sockaddr_in *)&ss;
        s4->sin_family = AF_INET;
        memcpy(&s4->sin_addr, korb_str_ptr(VAL2STR(av)), 4);
        sl = sizeof *s4;
        fam = AF_INET;
    }
    char hbuf[NI_MAXHOST];
    if (getnameinfo((const struct sockaddr *)&ss, sl, hbuf, sizeof hbuf, NULL, 0, NI_NAMEREQD) != 0)
        return korb_raise_resolution_error(c, slots, "gethostbyaddr: address not found");
    slots[0] = UNWRAP(korb_ary_new(c, slots, 4));
    korb_ref out = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, hbuf, (uint32_t)strlen(hbuf)));
    CHECK(korb_ary_push_val(c, slots + 2, out, slots[1]));
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0));                    /* aliases: getnameinfo has none */
    CHECK(korb_ary_push_val(c, slots + 2, out, slots[1]));
    CHECK(korb_ary_push_val(c, slots + 2, out, LONG2FIX(fam)));
    CHECK(korb_ary_push_val(c, slots + 2, out, KORB_SLICE_GET(a, 0)));
    return RESULT_OK(KORB_REF_GET(out));
}

/* __sock_getopt_raw(fd, level, name) → the option's bytes as a String. */
static RESULT korb_m_sock_getopt_raw(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int lv = (int)FIX2LONG(KORB_SLICE_GET(a, 1));
    const int nm = (int)FIX2LONG(KORB_SLICE_GET(a, 2));
    char buf[256];
    socklen_t len = sizeof buf;
    if (getsockopt(fd, lv, nm, buf, &len) != 0) return korb_raise_errno(c, slots, errno, "getsockopt", "");
    return korb_str_new(c, slots, buf, (uint32_t)len);
}

/* __sock_send_fd(fd, payload_fd) — hand a descriptor to the peer over a UNIX
 * socket (SCM_RIGHTS).  One byte of ordinary data goes with it, as CRuby does,
 * because a control message needs a carrier. */
static RESULT korb_m_sock_send_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int payload = (int)FIX2LONG(KORB_SLICE_GET(a, 1));
    char dummy = 0;
    struct iovec iov; iov.iov_base = &dummy; iov.iov_len = 1;
    union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } cm;
    memset(&cm, 0, sizeof cm);
    struct msghdr msg; memset(&msg, 0, sizeof msg);
    msg.msg_iov = &iov; msg.msg_iovlen = 1;
    msg.msg_control = cm.buf; msg.msg_controllen = sizeof cm.buf;
    struct cmsghdr *const h = CMSG_FIRSTHDR(&msg);
    h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(h), &payload, sizeof(int));
    for (;;) {
        const ssize_t n = sendmsg(fd, &msg, 0);
        if (n >= 0) return RESULT_OK(LONG2FIX(n));
        if (errno == EINTR) continue;
        return korb_raise_errno(c, slots, errno, "sendmsg", "");
    }
}

/* __sock_recv_fd(fd) → the descriptor the peer passed, or nil if none came. */
static RESULT korb_m_sock_recv_fd(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    char dummy = 0;
    struct iovec iov; iov.iov_base = &dummy; iov.iov_len = 1;
    union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } cm;
    struct msghdr msg;
    for (;;) {
        memset(&cm, 0, sizeof cm);
        memset(&msg, 0, sizeof msg);
        msg.msg_iov = &iov; msg.msg_iovlen = 1;
        msg.msg_control = cm.buf; msg.msg_controllen = sizeof cm.buf;
#ifdef MSG_CMSG_CLOEXEC
        const ssize_t n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);   /* a received fd is close-on-exec (CRuby) */
#else
        const ssize_t n = recvmsg(fd, &msg, 0);
#endif
        if (n >= 0) break;
        if (errno == EINTR) continue;
        if (korb_io_would_block(errno)) {               /* park like the other reads do */
            struct pollfd pf; pf.fd = fd; pf.events = POLLIN; pf.revents = 0;
            ssize_t ready = 0;
            const RESULT pr = korb_blop_poll_wait(c, slots, &pf, 1, -1.0, &ready);
            if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
            continue;
        }
        return korb_raise_errno(c, slots, errno, "recvmsg", "");
    }
    for (struct cmsghdr *h = CMSG_FIRSTHDR(&msg); h != NULL; h = CMSG_NXTHDR(&msg, h))
        if (h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS) {
            int got; memcpy(&got, CMSG_DATA(h), sizeof got);
            return RESULT_OK(LONG2FIX(got));
        }
    return RESULT_OK(KORB_NIL);
}

/* Control messages cross as a blob of records: int level, int type, uint64 len, data (no padding). */
/* __sock_sendmsg(fd, mesg, flags, sockaddr|nil, blob) → byte count */
static RESULT korb_m_sock_sendmsg(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const korb_value sv = KORB_SLICE_GET(a, 1), dv = KORB_SLICE_GET(a, 3), bv = KORB_SLICE_GET(a, 4);
    if (!KORB_STRING_P(sv) || !KORB_STRING_P(bv)) return korb_raise_no_conv(c, slots, KORB_STRING_P(sv) ? bv : sv, "String");
    const int fl = FIXNUM_P(KORB_SLICE_GET(a, 2)) ? (int)FIX2LONG(KORB_SLICE_GET(a, 2)) : 0;
    uint32_t bn; const char *const bp = korb_str_cstr_len(bv, &bn);
    size_t space = 0;
    for (uint32_t i = 0; i + 16 <= bn;) {
        uint64_t len; memcpy(&len, bp + i + 8, sizeof len);
        if (len > bn - i - 16) break;
        space += CMSG_SPACE((size_t)len);
        i += 16 + (uint32_t)len;
    }
    char *const ctl = space ? calloc(1, space) : NULL;
    if (space && !ctl) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
    struct msghdr msg; memset(&msg, 0, sizeof msg);
    struct cmsghdr *h = NULL;
    if (space) { msg.msg_control = ctl; msg.msg_controllen = space; h = CMSG_FIRSTHDR(&msg); }
    for (uint32_t i = 0; h != NULL && i + 16 <= bn;) {
        int lv, ty; uint64_t len;
        memcpy(&lv, bp + i, 4); memcpy(&ty, bp + i + 4, 4); memcpy(&len, bp + i + 8, 8);
        if (len > bn - i - 16) break;
        h->cmsg_level = lv; h->cmsg_type = ty; h->cmsg_len = CMSG_LEN((size_t)len);
        memcpy(CMSG_DATA(h), bp + i + 16, (size_t)len);
        i += 16 + (uint32_t)len;
        h = CMSG_NXTHDR(&msg, h);
    }
    /* copy out of the borrows: msghdr / iovec fields must not hold a raw String pointer (borrow-escape) */
    uint32_t n; const char *const p = korb_str_cstr_len(sv, &n);
    char *const data = malloc(n ? n : 1);
    uint32_t dn = 0; const char *const dp = KORB_STRING_P(dv) ? korb_str_cstr_len(dv, &dn) : NULL;
    char *const addr = dp ? malloc(dn ? dn : 1) : NULL;
    if (!data || (dp && !addr)) { free(data); free(addr); free(ctl); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); }
    memcpy(data, p, n);
    if (dp) memcpy(addr, dp, dn);
    struct iovec iov; iov.iov_base = data; iov.iov_len = n;
    msg.msg_iov = &iov; msg.msg_iovlen = 1;
    if (addr) { msg.msg_name = addr; msg.msg_namelen = dn; }
    const ssize_t w = sendmsg(fd, &msg, fl);
    const int e = errno;
    free(ctl); free(data); free(addr);
    if (w < 0) return korb_raise_errno(c, slots, e, "sendmsg(2)", NULL);
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}

/* __sock_recvmsg(fd, maxlen, flags, maxctl, keep_rights) → [data, addr tuple|nil, msg_flags, blob],
 * or nil when it would block.  Received fds are closed unless keep_rights (CRuby's scm_rights: false). */
static RESULT korb_m_sock_recvmsg(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const korb_sword_t want = FIX2LONG(KORB_SLICE_GET(a, 1)), wctl = FIX2LONG(KORB_SLICE_GET(a, 3));
    const int fl = (int)FIX2LONG(KORB_SLICE_GET(a, 2));
    const bool keep = KORB_SLICE_GET(a, 4) != KORB_NIL && KORB_SLICE_GET(a, 4) != KORB_FALSE;
    if (want < 0 || wctl < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative string size (or size too big)");
    char *const buf = malloc((size_t)want ? (size_t)want : 1);
    char *const ctl = malloc((size_t)wctl ? (size_t)wctl : 1);
    if (!buf || !ctl) { free(buf); free(ctl); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); }
    struct sockaddr_storage ss; memset(&ss, 0, sizeof ss);
    struct iovec iov; iov.iov_base = buf; iov.iov_len = (size_t)want;
    struct msghdr msg; memset(&msg, 0, sizeof msg);
    msg.msg_name = &ss; msg.msg_namelen = sizeof ss; msg.msg_iov = &iov; msg.msg_iovlen = 1;
    msg.msg_control = ctl; msg.msg_controllen = (size_t)wctl;
    int rfl = fl | MSG_DONTWAIT;
#ifdef MSG_CMSG_CLOEXEC
    rfl |= MSG_CMSG_CLOEXEC;
#endif
    const ssize_t r = recvmsg(fd, &msg, rfl);
    if (r < 0) {
        const int e = errno;
        free(buf); free(ctl);
        if (e == EAGAIN || e == EWOULDBLOCK || e == EINTR) return RESULT_OK(KORB_NIL);
        return korb_raise_errno(c, slots, e, "recvmsg(2)", NULL);
    }
    size_t bl = 0;
    for (struct cmsghdr *h = CMSG_FIRSTHDR(&msg); h != NULL; h = CMSG_NXTHDR(&msg, h)) {
        const size_t dl = h->cmsg_len - CMSG_LEN(0);
        bl += 16 + dl;
        if (!keep && h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS)
            for (size_t k = 0; k + sizeof(int) <= dl; k += sizeof(int)) { int g; memcpy(&g, CMSG_DATA(h) + k, sizeof g); close(g); }
    }
    char *const blob = malloc(bl ? bl : 1);
    if (!blob) { free(buf); free(ctl); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); }
    size_t o = 0;
    for (struct cmsghdr *h = CMSG_FIRSTHDR(&msg); h != NULL; h = CMSG_NXTHDR(&msg, h)) {
        const uint64_t dl = h->cmsg_len - CMSG_LEN(0);
        const int lv = h->cmsg_level, ty = h->cmsg_type;
        memcpy(blob + o, &lv, 4); memcpy(blob + o + 4, &ty, 4); memcpy(blob + o + 8, &dl, 8);
        memcpy(blob + o + 16, CMSG_DATA(h), (size_t)dl);
        o += 16 + (size_t)dl;
    }
    const int mflags = msg.msg_flags;
    const socklen_t slen = msg.msg_namelen;
    RESULT sr = korb_str_new(c, slots, buf, (uint32_t)r);
    free(buf); free(ctl);
    if (UNLIKELY(sr.state != KORB_NORMAL)) { free(blob); return sr; }
    KORB_STR_ENC_SET(sr.value, KORB_ENC_BINARY);
    slots[0] = sr.value;
    if (slen) {                                           /* the address builder's scratch starts at slots[1]: do it before the blob lands in slots[2] */
        sr = korb_sock_addr_ary(c, slots + 1, (struct sockaddr *)&ss, slen);
        if (UNLIKELY(sr.state != KORB_NORMAL)) { free(blob); return sr; }
        slots[1] = sr.value;
    } else slots[1] = KORB_NIL;
    sr = korb_str_new(c, slots + 2, blob, (uint32_t)bl);
    free(blob);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    KORB_STR_ENC_SET(sr.value, KORB_ENC_BINARY);
    slots[2] = sr.value;
    slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 4));
    korb_ref out = KORB_REF_AT(&slots[3]);
    CHECK(korb_ary_push_val(c, slots + 4, out, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 4, out, slots[1]));
    CHECK(korb_ary_push_val(c, slots + 4, out, LONG2FIX(mflags)));
    CHECK(korb_ary_push_val(c, slots + 4, out, slots[2]));
    return RESULT_OK(KORB_REF_GET(out));
}

/* One ifaddrs address as the [family, port, host, addr] tuple, or nil when it
 * is missing or not IP (AF_PACKET has no Addrinfo shape here). */
static RESULT korb_sock_ifaddr_tuple(CTX *c, korb_value *slots, const struct sockaddr *sa) {
    if (sa == NULL || (sa->sa_family != AF_INET && sa->sa_family != AF_INET6)) return RESULT_OK(KORB_NIL);
    struct sockaddr_storage ss;
    const socklen_t sl = (sa->sa_family == AF_INET) ? (socklen_t)sizeof(struct sockaddr_in) : (socklen_t)sizeof(struct sockaddr_in6);
    memcpy(&ss, sa, sl);
    if (sa->sa_family == AF_INET6) ((struct sockaddr_in6 *)&ss)->sin6_scope_id = 0;   /* Addrinfo takes the bare address */
    return korb_sock_addr_ary(c, slots, (const struct sockaddr *)&ss, sl);
}

/* __sock_ifaddrs() → [[name, ifindex, flags, addr, netmask, broadaddr, dstaddr], …]
 * for every interface entry; the three addresses are tuples or nil. */
static RESULT korb_m_sock_ifaddrs(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    struct ifaddrs *head = NULL;
    if (getifaddrs(&head) != 0) return korb_raise_errno(c, slots, errno, "getifaddrs", "");
    slots[0] = UNWRAP(korb_ary_new(c, slots, 8));
    korb_ref list = KORB_REF_AT(&slots[0]);
    RESULT r = RESULT_OK(KORB_NIL);
    for (const struct ifaddrs *p = head; p != NULL && r.state == KORB_NORMAL; p = p->ifa_next) {
        const char *const name = p->ifa_name ? p->ifa_name : "";
        const unsigned ifindex = if_nametoindex(name);
        const struct sockaddr *const brd = (p->ifa_flags & IFF_BROADCAST) ? p->ifa_broadaddr : NULL;
        const struct sockaddr *const dst = (p->ifa_flags & IFF_POINTOPOINT) ? p->ifa_dstaddr : NULL;
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 7));
        korb_ref one = KORB_REF_AT(&slots[1]);
        slots[2] = UNWRAP(korb_str_new(c, slots + 2, name, (uint32_t)strlen(name)));
        CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        CHECK(korb_ary_push_val(c, slots + 3, one, LONG2FIX((korb_sword_t)ifindex)));
        CHECK(korb_ary_push_val(c, slots + 3, one, LONG2FIX((korb_sword_t)p->ifa_flags)));
        slots[2] = UNWRAP(korb_sock_ifaddr_tuple(c, slots + 2, p->ifa_addr));
        CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        slots[2] = UNWRAP(korb_sock_ifaddr_tuple(c, slots + 2, p->ifa_netmask));
        CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        slots[2] = UNWRAP(korb_sock_ifaddr_tuple(c, slots + 2, brd));
        CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        slots[2] = UNWRAP(korb_sock_ifaddr_tuple(c, slots + 2, dst));
        CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        r = korb_ary_push_val(c, slots + 2, list, KORB_REF_GET(one));
    }
    freeifaddrs(head);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(KORB_REF_GET(list));
}

/* __sock_setopt(fd, level, name, int_value) / __sock_getopt(fd, level, name) */
static RESULT korb_m_sock_setopt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int lv = (int)FIX2LONG(KORB_SLICE_GET(a, 1));
    const int nm = (int)FIX2LONG(KORB_SLICE_GET(a, 2));
    const korb_value v = KORB_SLICE_GET(a, 3);
    if (KORB_STRING_P(v)) {   /* a packed struct (SO_LINGER, ip_mreq, …) goes through verbatim */
        const KorbString *const sv = VAL2STR(v);
        if (setsockopt(fd, lv, nm, korb_str_ptr(sv), (socklen_t)sv->len) != 0)
            return korb_raise_errno(c, slots, errno, "setsockopt", "");
        return RESULT_OK(LONG2FIX(0));
    }
    int iv = KORB_TRUTHY(v) ? 1 : 0;
    if (FIXNUM_P(v)) iv = (int)FIX2LONG(v);
    if (setsockopt(fd, lv, nm, &iv, sizeof iv) != 0) return korb_raise_errno(c, slots, errno, "setsockopt", "");
    return RESULT_OK(LONG2FIX(0));
}
static RESULT korb_m_sock_getopt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int lv = (int)FIX2LONG(KORB_SLICE_GET(a, 1));
    const int nm = (int)FIX2LONG(KORB_SLICE_GET(a, 2));
    int iv = 0; socklen_t l = sizeof iv;
    if (getsockopt(fd, lv, nm, &iv, &l) != 0) return korb_raise_errno(c, slots, errno, "getsockopt", "");
    return RESULT_OK(LONG2FIX(iv));
}

static RESULT korb_m_sock_shutdown(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const int how = (KORB_SLICE_LEN(a) >= 2 && FIXNUM_P(KORB_SLICE_GET(a, 1))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 1)) : SHUT_RDWR;
    if (shutdown(fd, how) != 0) return korb_raise_errno(c, slots, errno, "shutdown", "");
    return RESULT_OK(LONG2FIX(0));
}

static RESULT korb_m_sock_close_half(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_IO_NEED_OPEN(c, slots, self);
    const bool writing = KORB_TRUTHY(KORB_SLICE_GET(a, 0));
    const int rw = korb_io_rw(c, KORB_REF_GET(self));
    if (writing) {
        if (!(rw & 1)) return korb_m_io_close(c, slots, self, a);
        CHECK(korb_m_io_flush(c, slots, self, a));
    }
    const KorbIORep *const rep = korb_io_rep(c, KORB_REF_GET(self));
    (void)shutdown(rep->fd, writing ? SHUT_WR : SHUT_RD);
    if (!writing && !(rw & 2)) return korb_m_io_close(c, slots, self, a);
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_io_mode_mid(c)), LONG2FIX(rw & (writing ? 1 : 2))));
    return RESULT_OK(KORB_NIL);
}

/* __sock_recv(fd, maxlen, flags) → String ("" at EOF) */
static RESULT korb_m_sock_recv(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    korb_sword_t want = FIXNUM_P(KORB_SLICE_GET(a, 1)) ? FIX2LONG(KORB_SLICE_GET(a, 1)) : 4096;
    if (want < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length");
    const int fl = (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 2)) : 0;
    char stackbuf[8192];
    char *buf = (size_t)want <= sizeof stackbuf ? stackbuf : malloc((size_t)want);
    if (!buf) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
    const ssize_t r = recv(fd, buf, (size_t)want, fl | MSG_DONTWAIT);
    if (r < 0) {
        const int e = errno;
        if (buf != stackbuf) free(buf);
        if (e == EAGAIN || e == EWOULDBLOCK || e == EINTR) return RESULT_OK(KORB_NIL);   /* caller parks + retries */
        return korb_raise_errno(c, slots, e, "recv", "");
    }
    const RESULT sr = korb_str_new(c, slots, buf, (uint32_t)r);
    if (buf != stackbuf) free(buf);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    KORB_STR_ENC_SET(sr.value, KORB_ENC_BINARY);
    return sr;
}

/* __sock_recvfrom(fd, maxlen, flags) → [String, [family, port, host, addr]],
 * or nil when the call would block (the caller parks and retries).  MSG_DONTWAIT
 * is always added: koruby drives blocking through the scheduler, never by
 * stalling the native thread.  A connected stream reports no sender address
 * (recvfrom(2) leaves the length 0), which CRuby surfaces as nil. */
static RESULT korb_m_sock_recvfrom(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    korb_sword_t want = FIXNUM_P(KORB_SLICE_GET(a, 1)) ? FIX2LONG(KORB_SLICE_GET(a, 1)) : 4096;
    if (want < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative length");
    const int fl = (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 2)) : 0;
    char stackbuf[8192];
    char *const buf = (size_t)want <= sizeof stackbuf ? stackbuf : malloc((size_t)want ? (size_t)want : 1);
    if (!buf) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
    struct sockaddr_storage ss;
    socklen_t slen = sizeof ss;
    memset(&ss, 0, sizeof ss);
    const ssize_t r = recvfrom(fd, buf, (size_t)want, fl | MSG_DONTWAIT, (struct sockaddr *)&ss, &slen);
    if (r < 0) {
        const int e = errno;
        if (buf != stackbuf) free(buf);
        if (e == EAGAIN || e == EWOULDBLOCK || e == EINTR) return RESULT_OK(KORB_NIL);
        return korb_raise_errno(c, slots, e, "recvfrom", "");
    }
    const RESULT sr = korb_str_new(c, slots, buf, (uint32_t)r);
    if (buf != stackbuf) free(buf);
    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
    KORB_STR_ENC_SET(sr.value, KORB_ENC_BINARY);
    slots[0] = sr.value;                                  /* root the payload across the array builds */
    slots[1] = slen ? UNWRAP(korb_sock_addr_ary(c, slots + 1, (struct sockaddr *)&ss, slen)) : KORB_NIL;
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref pair = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, pair, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, pair, slots[1]));
    return RESULT_OK(KORB_REF_GET(pair));
}

/* __sock_sendto(fd, string, flags, family, host, port) → byte count.
 * host nil → plain send(2) on a connected socket. */
static RESULT korb_m_sock_sendto(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const korb_value sv = KORB_SLICE_GET(a, 1);
    if (!KORB_STRING_P(sv)) return korb_raise_no_conv(c, slots, sv, "String");
    const int fl = (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 2)) : 0;
    struct sockaddr_storage ss;
    socklen_t alen = 0;
    char host[512], serv[64];
    int fam = AF_UNSPEC;
    if (KORB_SLICE_LEN(a) >= 5 && KORB_SLICE_GET(a, 4) != KORB_NIL) {
        fam = korb_sock_family_of(c, KORB_SLICE_GET(a, 3));
        if (!korb_sock_cstr(KORB_SLICE_GET(a, 4), host, sizeof host))
            return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 4), "String");
        korb_sock_serv_arg(c, KORB_SLICE_LEN(a) >= 6 ? KORB_SLICE_GET(a, 5) : KORB_NIL, serv, sizeof serv);
        { const int gr = korb_sock_fill_addr_s(fam, host, serv, 0, &ss, &alen);
          if (gr != 0) return korb_sock_raise_gai_host(c, slots, gr, KORB_SLICE_GET(a, 4)); }
    }
    uint32_t n; const char *const p = korb_str_cstr_len(sv, &n);   /* nothing allocates before the send */
    const ssize_t w = alen ? sendto(fd, p, n, fl, (struct sockaddr *)&ss, alen)
                           : send(fd, p, n, fl);
    if (w < 0) return alen ? korb_sock_raise_hp(c, slots, errno, "sendto", fam, host, serv) : korb_raise_errno(c, slots, errno, "send(2)", NULL);
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}

/* __sock_hostent(name) → [canonical_name, [aliases], addrtype,
 *                          [packed address bytes...], [numeric strings...]].
 * Socket.gethostbyname wants the packed bytes, TCPSocket.gethostbyname the
 * dotted strings, so hand back both and let Ruby pick. */
static RESULT korb_m_sock_hostent(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    char host[512];
    if (!korb_sock_cstr(KORB_SLICE_GET(a, 0), host, sizeof host))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 0), "String");
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_CANONNAME;
    const int gr = getaddrinfo(host, NULL, &hints, &res);
    if (gr != 0) return korb_sock_raise_gai_host(c, slots, gr, KORB_SLICE_GET(a, 0));
    const char *const canon = (res && res->ai_canonname) ? res->ai_canonname : host;
    const int fam = res ? res->ai_family : AF_INET;
    slots[0] = UNWRAP(korb_str_new(c, slots, canon, (uint32_t)strlen(canon)));
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 1));                 /* aliases: getaddrinfo exposes none */
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 4));                 /* packed address bytes */
    slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 4));                 /* numeric strings */
    korb_ref packed = KORB_REF_AT(&slots[2]);
    korb_ref numeric = KORB_REF_AT(&slots[3]);
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        char nb[NI_MAXHOST] = "";
        if (getnameinfo(ai->ai_addr, ai->ai_addrlen, nb, sizeof nb, NULL, 0, NI_NUMERICHOST) != 0) continue;
        const void *raw = NULL; uint32_t rawlen = 0;
        if (ai->ai_family == AF_INET)  { raw = &((struct sockaddr_in *)ai->ai_addr)->sin_addr;   rawlen = 4; }
        if (ai->ai_family == AF_INET6) { raw = &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr; rawlen = 16; }
        if (raw) {
            slots[4] = UNWRAP(korb_str_new(c, slots + 4, (const char *)raw, rawlen));
            KORB_STR_ENC_SET(slots[4], KORB_ENC_BINARY);
            CHECK(korb_ary_push_val(c, slots + 5, packed, slots[4]));
        }
        slots[4] = UNWRAP(korb_str_new(c, slots + 4, nb, (uint32_t)strlen(nb)));
        CHECK(korb_ary_push_val(c, slots + 5, numeric, slots[4]));
    }
    freeaddrinfo(res);
    slots[4] = UNWRAP(korb_ary_new(c, slots + 4, 5));
    korb_ref out = KORB_REF_AT(&slots[4]);
    CHECK(korb_ary_push_val(c, slots + 5, out, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 5, out, slots[1]));
    CHECK(korb_ary_push_val(c, slots + 5, out, LONG2FIX(fam)));
    CHECK(korb_ary_push_val(c, slots + 5, out, KORB_REF_GET(packed)));
    CHECK(korb_ary_push_val(c, slots + 5, out, KORB_REF_GET(numeric)));
    return RESULT_OK(KORB_REF_GET(out));
}

/* __sock_send(fd, string, flags) → byte count */
static RESULT korb_m_sock_send(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fd = (int)FIX2LONG(KORB_SLICE_GET(a, 0));
    const korb_value sv = KORB_SLICE_GET(a, 1);
    if (!KORB_STRING_P(sv)) return korb_raise_no_conv(c, slots, sv, "String");
    const int fl = (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 2)) : 0;
    uint32_t n; const char *p = korb_str_cstr_len(sv, &n);
    const ssize_t w = send(fd, p, n, fl);
    if (w < 0) return korb_raise_errno(c, slots, errno, "send(2)", NULL);
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}

/* __sock_pair(family, type) → [fd, fd] */
static RESULT korb_m_sock_pair(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const int fam = (KORB_SLICE_LEN(a) >= 1) ? korb_sock_family_of(c, KORB_SLICE_GET(a, 0)) : AF_UNIX;
    const int typ = (KORB_SLICE_LEN(a) >= 2 && FIXNUM_P(KORB_SLICE_GET(a, 1))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 1)) : SOCK_STREAM;
    int fds[2];
    if (socketpair(fam, typ, 0, fds) != 0) return korb_raise_errno(c, slots, errno, "socketpair", "");
    (void)fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 2));
    korb_ref ar = KORB_REF_AT(&slots[0]);
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX(fds[0])));
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX(fds[1])));
    return RESULT_OK(KORB_REF_GET(ar));
}

static RESULT korb_m_sock_hostname(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    char h[256] = "";
    if (gethostname(h, sizeof h) != 0) return korb_raise_errno(c, slots, errno, "gethostname", "");
    h[sizeof h - 1] = '\0';
    return korb_str_new(c, slots, h, (uint32_t)strlen(h));
}

/* __sock_getnameinfo(packed_sockaddr, flags) → [hostname, service] */
static RESULT korb_m_sock_getnameinfo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value sv = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(sv)) return korb_raise_no_conv(c, slots, sv, "String");
    uint32_t n; const char *const p = korb_str_cstr_len(sv, &n);
    struct sockaddr_storage ss;
    if (n < sizeof(sa_family_t) || n > sizeof ss)
        return korb_raise_resolution_error_code(c, slots, "getnameinfo: ai_family not supported", EAI_FAMILY);
    memset(&ss, 0, sizeof ss);
    memcpy(&ss, p, n);                              /* copy out before anything allocates */
    const int flags = (KORB_SLICE_LEN(a) >= 2 && FIXNUM_P(KORB_SLICE_GET(a, 1))) ? (int)FIX2LONG(KORB_SLICE_GET(a, 1)) : 0;
    char hbuf[NI_MAXHOST] = "", sbuf[NI_MAXSERV] = "";
    const int r = getnameinfo((struct sockaddr *)&ss, (socklen_t)n, hbuf, sizeof hbuf, sbuf, sizeof sbuf, flags);
    if (r != 0) { char m[192]; snprintf(m, sizeof m, "getnameinfo: %s", gai_strerror(r)); return korb_raise_resolution_error_code(c, slots, m, r); }
    slots[0] = UNWRAP(korb_ary_new(c, slots, 2));
    korb_ref ar = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, hbuf, (uint32_t)strlen(hbuf)));
    CHECK(korb_ary_push_val(c, slots + 2, ar, slots[1]));
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, sbuf, (uint32_t)strlen(sbuf)));
    CHECK(korb_ary_push_val(c, slots + 2, ar, slots[1]));
    return RESULT_OK(KORB_REF_GET(ar));
}

static RESULT korb_sock_binary_string(CTX *c, korb_value *slots, const char *const bytes, const uint32_t len) {
    const RESULT result = korb_str_new(c, slots, bytes, len);
    if (result.state == KORB_NORMAL) KORB_STR_ENC_SET(result.value, KORB_ENC_BINARY);
    return result;
}

/* A nil family lets Socket.sockaddr_in infer the address family from the host. */
static RESULT korb_m_sock_pack(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value fv = KORB_SLICE_GET(a, 0);
    const int fam = (fv == KORB_NIL) ? AF_UNSPEC : korb_sock_family_of(c, fv);
    const korb_value pv = KORB_SLICE_GET(a, 1);
    const korb_value hv = KORB_SLICE_GET(a, 2);
    if (fam == AF_UNIX && KORB_STRING_P(hv)) {
        struct sockaddr_un addr = {0};
        uint32_t pathlen;
        const char *const path = korb_str_cstr_len(hv, &pathlen);
        if (pathlen > sizeof addr.sun_path)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too long unix socket path (%u bytes given but %zu bytes max)",
                              pathlen, sizeof addr.sun_path);
        addr.sun_family = AF_UNIX;
        memcpy(addr.sun_path, path, pathlen);
        size_t len = sizeof addr;
#ifdef __linux__
        if (pathlen == 0 || path[0] == '\0') len = offsetof(struct sockaddr_un, sun_path) + pathlen;
#endif
        return korb_sock_binary_string(c, slots, (const char *)&addr, (uint32_t)len);
    }
    int port = FIXNUM_P(pv) ? (int)FIX2LONG(pv) : 0;
    if (!FIXNUM_P(pv) && KORB_STRING_P(pv)) {          /* a service name ("smtp") or a numeric String */
        char sv[64];
        if (korb_sock_cstr(pv, sv, sizeof sv)) {
            char *endp = NULL;
            const long n2 = strtol(sv, &endp, 10);
            if (endp && *endp == '\0' && endp != sv) port = (int)n2;
            else {
                const struct servent *const se = getservbyname(sv, NULL);
                if (se) port = ntohs((uint16_t)se->s_port);
            }
        }
    }
    char host[512];
    if (!korb_sock_cstr(hv, host, sizeof host))
        return korb_raise_no_conv(c, slots, hv, "String");
    struct sockaddr_storage ss; socklen_t len = 0;
    { const int gr = korb_sock_fill_addr(fam, hv == KORB_NIL ? NULL : host, port, 0, &ss, &len);
      if (gr != 0) return korb_sock_raise_gai_host(c, slots, gr, KORB_SLICE_GET(a, 2)); }
    return korb_sock_binary_string(c, slots, (const char *)&ss, (uint32_t)len);
}

typedef union {
    struct sockaddr addr;
    struct sockaddr_in in;
    struct sockaddr_in6 in6;
    struct sockaddr_storage storage;
    unsigned char bytes[2048];
} korb_addrinfo_sockaddr;

#define KORB_SOCK_FIELD_END(type, field) (offsetof(type, field) + sizeof(((type *)0)->field))

static int korb_sock_afamily(const korb_addrinfo_sockaddr *const addr, const size_t len) {
    return len < KORB_SOCK_FIELD_END(struct sockaddr, sa_family) ? AF_UNSPEC : addr->addr.sa_family;
}

static size_t korb_sock_unix_pathlen(const unsigned char *const path, size_t len) {
    while (len > 0 && path[len - 1] == '\0') len--;
    return len;
}

static RESULT korb_m_sock_unix_path(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value raw = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(raw)) return korb_raise_no_conv(c, slots, raw, "String");
    uint32_t len;
    const char *const bytes = korb_str_cstr_len(raw, &len);
    const size_t offset = offsetof(struct sockaddr_un, sun_path);
    const size_t pathlen = len < offset ? 0 : korb_sock_unix_pathlen((const unsigned char *)bytes + offset, len - offset);
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    if (len < offset || pathlen > sizeof path) {
        RESULT error = len < offset
            ? korb_raise(c, slots, KORB_E_RUNTIME, 0, "too short AF_UNIX address: %u bytes given for minimum %zu bytes.", len, offset)
            : korb_raise(c, slots, KORB_E_RUNTIME, 0, "too long AF_UNIX path (%zu bytes given but %zu bytes max)", pathlen, sizeof path);
        slots[0] = error.value;
        const korb_value cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "SocketError", 11));
        if (KORB_CLASS_P(cls) && KORB_EXC_P(slots[0])) korb_exc_class_set(c, VAL2EXC(slots[0]), cls);
        error.value = slots[0];
        return error;
    }
    memcpy(path, bytes + offset, pathlen);
    return korb_sock_binary_string(c, slots, path, (uint32_t)pathlen);
}

static RESULT korb_sock_unpack(CTX *c, korb_value *slots, const korb_value sv, const bool addrinfo) {
    if (!KORB_STRING_P(sv)) return korb_raise_no_conv(c, slots, sv, "String");
    uint32_t n; const char *const p = korb_str_cstr_len(sv, &n);
    /* Copy out before anything can allocate: `p` points into a movable String. */
    korb_addrinfo_sockaddr ss = {0};
    if (addrinfo && n > sizeof ss)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "sockaddr string too big");
    if (!addrinfo && (n < KORB_SOCK_FIELD_END(struct sockaddr, sa_family) || n > sizeof ss.storage))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "not a valid sockaddr (%u bytes)", n);
    memcpy(&ss, p, n);
    const int family = korb_sock_afamily(&ss, n);
    ss.addr.sa_family = (sa_family_t)family;
    if (!addrinfo) return korb_sock_addr_ary(c, slots, &ss.addr, (socklen_t)n);
    slots[0] = UNWRAP(korb_sock_addr_ary(c, slots, &ss.addr, (socklen_t)n));
    const korb_ref row = KORB_REF_AT(&slots[0]);
    CHECK(korb_ary_push_val(c, slots + 1, row, LONG2FIX(family)));
    return RESULT_OK(KORB_REF_GET(row));
}

static RESULT korb_m_sock_unpack(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    return korb_sock_unpack(c, slots, KORB_SLICE_GET(a, 0), false);
}

/* Addrinfo keeps the numeric family even when there is no decoded address. */
static RESULT korb_m_sock_unpack_addrinfo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    return korb_sock_unpack(c, slots, KORB_SLICE_GET(a, 0), true);
}

/* __sock_const("AF_INET") → the platform's numeric value.  A lookup keeps
 * lib/socket.rb free of platform ifdefs without inventing 40 constants whose
 * names Ruby could not spell. */
/* Every constant the platform actually defines; the #ifdef guards keep this
 * portable without a configure step. */
#define KSC(x) { #x, (korb_sword_t)(x) }
static const struct korb_sock_const { const char *n; korb_sword_t v; } korb_sock_consts[] = {
#ifdef AF_ALG
        KSC(AF_ALG),
#endif
#ifdef AF_APPLETALK
        KSC(AF_APPLETALK),
#endif
#ifdef AF_AX25
        KSC(AF_AX25),
#endif
#ifdef AF_BLUETOOTH
        KSC(AF_BLUETOOTH),
#endif
#ifdef AF_CAN
        KSC(AF_CAN),
#endif
#ifdef AF_DECnet
        KSC(AF_DECnet),
#endif
#ifdef AF_IB
        KSC(AF_IB),
#endif
#ifdef AF_IPX
        KSC(AF_IPX),
#endif
#ifdef AF_ISDN
        KSC(AF_ISDN),
#endif
#ifdef AF_KCM
        KSC(AF_KCM),
#endif
#ifdef AF_KEY
        KSC(AF_KEY),
#endif
#ifdef AF_LLC
        KSC(AF_LLC),
#endif
#ifdef AF_LOCAL
        KSC(AF_LOCAL),
#endif
#ifdef AF_MAX
        KSC(AF_MAX),
#endif
#ifdef AF_MPLS
        KSC(AF_MPLS),
#endif
#ifdef AF_NETLINK
        KSC(AF_NETLINK),
#endif
#ifdef AF_PPPOX
        KSC(AF_PPPOX),
#endif
#ifdef AF_RDS
        KSC(AF_RDS),
#endif
#ifdef AF_ROUTE
        KSC(AF_ROUTE),
#endif
#ifdef AF_SNA
        KSC(AF_SNA),
#endif
#ifdef AF_TIPC
        KSC(AF_TIPC),
#endif
#ifdef AF_VSOCK
        KSC(AF_VSOCK),
#endif
#ifdef AF_XDP
        KSC(AF_XDP),
#endif
#ifdef AI_NUMERICSERV
        KSC(AI_NUMERICSERV),
#endif
#ifdef EAI_ADDRFAMILY
        KSC(EAI_ADDRFAMILY),
#endif
#ifdef EAI_BADFLAGS
        KSC(EAI_BADFLAGS),
#endif
#ifdef EAI_MEMORY
        KSC(EAI_MEMORY),
#endif
#ifdef EAI_NODATA
        KSC(EAI_NODATA),
#endif
#ifdef EAI_OVERFLOW
        KSC(EAI_OVERFLOW),
#endif
#ifdef EAI_SYSTEM
        KSC(EAI_SYSTEM),
#endif
#ifdef IFF_ALLMULTI
        KSC(IFF_ALLMULTI),
#endif
#ifdef IFF_AUTOMEDIA
        KSC(IFF_AUTOMEDIA),
#endif
#ifdef IFF_BROADCAST
        KSC(IFF_BROADCAST),
#endif
#ifdef IFF_DEBUG
        KSC(IFF_DEBUG),
#endif
#ifdef IFF_DYNAMIC
        KSC(IFF_DYNAMIC),
#endif
#ifdef IFF_LOOPBACK
        KSC(IFF_LOOPBACK),
#endif
#ifdef IFF_MASTER
        KSC(IFF_MASTER),
#endif
#ifdef IFF_MULTICAST
        KSC(IFF_MULTICAST),
#endif
#ifdef IFF_NOARP
        KSC(IFF_NOARP),
#endif
#ifdef IFF_NOTRAILERS
        KSC(IFF_NOTRAILERS),
#endif
#ifdef IFF_POINTOPOINT
        KSC(IFF_POINTOPOINT),
#endif
#ifdef IFF_PORTSEL
        KSC(IFF_PORTSEL),
#endif
#ifdef IFF_PROMISC
        KSC(IFF_PROMISC),
#endif
#ifdef IFF_RUNNING
        KSC(IFF_RUNNING),
#endif
#ifdef IFF_SLAVE
        KSC(IFF_SLAVE),
#endif
#ifdef IFF_UP
        KSC(IFF_UP),
#endif
#ifdef IFNAMSIZ
        KSC(IFNAMSIZ),
#endif
#ifdef IF_NAMESIZE
        KSC(IF_NAMESIZE),
#endif
#ifdef INADDR_ALLHOSTS_GROUP
        KSC(INADDR_ALLHOSTS_GROUP),
#endif
#ifdef INADDR_BROADCAST
        KSC(INADDR_BROADCAST),
#endif
#ifdef INADDR_MAX_LOCAL_GROUP
        KSC(INADDR_MAX_LOCAL_GROUP),
#endif
#ifdef INADDR_NONE
        KSC(INADDR_NONE),
#endif
#ifdef INADDR_UNSPEC_GROUP
        KSC(INADDR_UNSPEC_GROUP),
#endif
#ifdef INET6_ADDRSTRLEN
        KSC(INET6_ADDRSTRLEN),
#endif
#ifdef INET_ADDRSTRLEN
        KSC(INET_ADDRSTRLEN),
#endif
#ifdef IPPORT_RESERVED
        KSC(IPPORT_RESERVED),
#endif
#ifdef IPPORT_USERRESERVED
        KSC(IPPORT_USERRESERVED),
#endif
#ifdef IPPROTO_AH
        KSC(IPPROTO_AH),
#endif
#ifdef IPPROTO_DSTOPTS
        KSC(IPPROTO_DSTOPTS),
#endif
#ifdef IPPROTO_EGP
        KSC(IPPROTO_EGP),
#endif
#ifdef IPPROTO_ESP
        KSC(IPPROTO_ESP),
#endif
#ifdef IPPROTO_FRAGMENT
        KSC(IPPROTO_FRAGMENT),
#endif
#ifdef IPPROTO_ICMPV6
        KSC(IPPROTO_ICMPV6),
#endif
#ifdef IPPROTO_IDP
        KSC(IPPROTO_IDP),
#endif
#ifdef IPPROTO_IGMP
        KSC(IPPROTO_IGMP),
#endif
#ifdef IPPROTO_NONE
        KSC(IPPROTO_NONE),
#endif
#ifdef IPPROTO_PUP
        KSC(IPPROTO_PUP),
#endif
#ifdef IPPROTO_ROUTING
        KSC(IPPROTO_ROUTING),
#endif
#ifdef IPPROTO_TP
        KSC(IPPROTO_TP),
#endif
#ifdef IPV6_CHECKSUM
        KSC(IPV6_CHECKSUM),
#endif
#ifdef IPV6_DONTFRAG
        KSC(IPV6_DONTFRAG),
#endif
#ifdef IPV6_DSTOPTS
        KSC(IPV6_DSTOPTS),
#endif
#ifdef IPV6_HOPLIMIT
        KSC(IPV6_HOPLIMIT),
#endif
#ifdef IPV6_HOPOPTS
        KSC(IPV6_HOPOPTS),
#endif
#ifdef IPV6_JOIN_GROUP
        KSC(IPV6_JOIN_GROUP),
#endif
#ifdef IPV6_LEAVE_GROUP
        KSC(IPV6_LEAVE_GROUP),
#endif
#ifdef IPV6_MTU_DISCOVER
        KSC(IPV6_MTU_DISCOVER),
#endif
#ifdef IPV6_MULTICAST_HOPS
        KSC(IPV6_MULTICAST_HOPS),
#endif
#ifdef IPV6_MULTICAST_IF
        KSC(IPV6_MULTICAST_IF),
#endif
#ifdef IPV6_MULTICAST_LOOP
        KSC(IPV6_MULTICAST_LOOP),
#endif
#ifdef IPV6_PATHMTU
        KSC(IPV6_PATHMTU),
#endif
#ifdef IPV6_RECVDSTOPTS
        KSC(IPV6_RECVDSTOPTS),
#endif
#ifdef IPV6_RECVERR
        KSC(IPV6_RECVERR),
#endif
#ifdef IPV6_RECVHOPLIMIT
        KSC(IPV6_RECVHOPLIMIT),
#endif
#ifdef IPV6_RECVHOPOPTS
        KSC(IPV6_RECVHOPOPTS),
#endif
#ifdef IPV6_RECVPATHMTU
        KSC(IPV6_RECVPATHMTU),
#endif
#ifdef IPV6_RECVPKTINFO
        KSC(IPV6_RECVPKTINFO),
#endif
#ifdef IPV6_RECVRTHDR
        KSC(IPV6_RECVRTHDR),
#endif
#ifdef IPV6_RECVTCLASS
        KSC(IPV6_RECVTCLASS),
#endif
#ifdef IPV6_RTHDR
        KSC(IPV6_RTHDR),
#endif
#ifdef IPV6_RTHDRDSTOPTS
        KSC(IPV6_RTHDRDSTOPTS),
#endif
#ifdef IPV6_RTHDR_TYPE_0
        KSC(IPV6_RTHDR_TYPE_0),
#endif
#ifdef IPV6_TCLASS
        KSC(IPV6_TCLASS),
#endif
#ifdef IPV6_UNICAST_HOPS
        KSC(IPV6_UNICAST_HOPS),
#endif
#ifdef IP_ADD_MEMBERSHIP
        KSC(IP_ADD_MEMBERSHIP),
#endif
#ifdef IP_ADD_SOURCE_MEMBERSHIP
        KSC(IP_ADD_SOURCE_MEMBERSHIP),
#endif
#ifdef IP_BLOCK_SOURCE
        KSC(IP_BLOCK_SOURCE),
#endif
#ifdef IP_DEFAULT_MULTICAST_LOOP
        KSC(IP_DEFAULT_MULTICAST_LOOP),
#endif
#ifdef IP_DEFAULT_MULTICAST_TTL
        KSC(IP_DEFAULT_MULTICAST_TTL),
#endif
#ifdef IP_DROP_MEMBERSHIP
        KSC(IP_DROP_MEMBERSHIP),
#endif
#ifdef IP_DROP_SOURCE_MEMBERSHIP
        KSC(IP_DROP_SOURCE_MEMBERSHIP),
#endif
#ifdef IP_FREEBIND
        KSC(IP_FREEBIND),
#endif
#ifdef IP_HDRINCL
        KSC(IP_HDRINCL),
#endif
#ifdef IP_IPSEC_POLICY
        KSC(IP_IPSEC_POLICY),
#endif
#ifdef IP_MAX_MEMBERSHIPS
        KSC(IP_MAX_MEMBERSHIPS),
#endif
#ifdef IP_MINTTL
        KSC(IP_MINTTL),
#endif
#ifdef IP_MSFILTER
        KSC(IP_MSFILTER),
#endif
#ifdef IP_MTU_DISCOVER
        KSC(IP_MTU_DISCOVER),
#endif
#ifdef IP_MULTICAST_IF
        KSC(IP_MULTICAST_IF),
#endif
#ifdef IP_OPTIONS
        KSC(IP_OPTIONS),
#endif
#ifdef IP_PASSSEC
        KSC(IP_PASSSEC),
#endif
#ifdef IP_PKTOPTIONS
        KSC(IP_PKTOPTIONS),
#endif
#ifdef IP_PMTUDISC_DO
        KSC(IP_PMTUDISC_DO),
#endif
#ifdef IP_PMTUDISC_DONT
        KSC(IP_PMTUDISC_DONT),
#endif
#ifdef IP_PMTUDISC_WANT
        KSC(IP_PMTUDISC_WANT),
#endif
#ifdef IP_RECVERR
        KSC(IP_RECVERR),
#endif
#ifdef IP_RECVOPTS
        KSC(IP_RECVOPTS),
#endif
#ifdef IP_RECVRETOPTS
        KSC(IP_RECVRETOPTS),
#endif
#ifdef IP_RECVTOS
        KSC(IP_RECVTOS),
#endif
#ifdef IP_RETOPTS
        KSC(IP_RETOPTS),
#endif
#ifdef IP_ROUTER_ALERT
        KSC(IP_ROUTER_ALERT),
#endif
#ifdef IP_TOS
        KSC(IP_TOS),
#endif
#ifdef IP_TRANSPARENT
        KSC(IP_TRANSPARENT),
#endif
#ifdef IP_UNBLOCK_SOURCE
        KSC(IP_UNBLOCK_SOURCE),
#endif
#ifdef IP_XFRM_POLICY
        KSC(IP_XFRM_POLICY),
#endif
#ifdef MCAST_BLOCK_SOURCE
        KSC(MCAST_BLOCK_SOURCE),
#endif
#ifdef MCAST_EXCLUDE
        KSC(MCAST_EXCLUDE),
#endif
#ifdef MCAST_INCLUDE
        KSC(MCAST_INCLUDE),
#endif
#ifdef MCAST_JOIN_GROUP
        KSC(MCAST_JOIN_GROUP),
#endif
#ifdef MCAST_JOIN_SOURCE_GROUP
        KSC(MCAST_JOIN_SOURCE_GROUP),
#endif
#ifdef MCAST_LEAVE_GROUP
        KSC(MCAST_LEAVE_GROUP),
#endif
#ifdef MCAST_LEAVE_SOURCE_GROUP
        KSC(MCAST_LEAVE_SOURCE_GROUP),
#endif
#ifdef MCAST_MSFILTER
        KSC(MCAST_MSFILTER),
#endif
#ifdef MCAST_UNBLOCK_SOURCE
        KSC(MCAST_UNBLOCK_SOURCE),
#endif
#ifdef MSG_CONFIRM
        KSC(MSG_CONFIRM),
#endif
#ifdef MSG_EOR
        KSC(MSG_EOR),
#endif
#ifdef MSG_ERRQUEUE
        KSC(MSG_ERRQUEUE),
#endif
#ifdef MSG_FASTOPEN
        KSC(MSG_FASTOPEN),
#endif
#ifdef MSG_FIN
        KSC(MSG_FIN),
#endif
#ifdef MSG_PROXY
        KSC(MSG_PROXY),
#endif
#ifdef MSG_RST
        KSC(MSG_RST),
#endif
#ifdef MSG_SYN
        KSC(MSG_SYN),
#endif
#ifdef NI_MAXHOST
        KSC(NI_MAXHOST),
#endif
#ifdef NI_MAXSERV
        KSC(NI_MAXSERV),
#endif
#ifdef PF_ALG
        KSC(PF_ALG),
#endif
#ifdef PF_APPLETALK
        KSC(PF_APPLETALK),
#endif
#ifdef PF_AX25
        KSC(PF_AX25),
#endif
#ifdef PF_BLUETOOTH
        KSC(PF_BLUETOOTH),
#endif
#ifdef PF_CAN
        KSC(PF_CAN),
#endif
#ifdef PF_DECnet
        KSC(PF_DECnet),
#endif
#ifdef PF_IB
        KSC(PF_IB),
#endif
#ifdef PF_IPX
        KSC(PF_IPX),
#endif
#ifdef PF_ISDN
        KSC(PF_ISDN),
#endif
#ifdef PF_KCM
        KSC(PF_KCM),
#endif
#ifdef PF_KEY
        KSC(PF_KEY),
#endif
#ifdef PF_LLC
        KSC(PF_LLC),
#endif
#ifdef PF_LOCAL
        KSC(PF_LOCAL),
#endif
#ifdef PF_MAX
        KSC(PF_MAX),
#endif
#ifdef PF_MPLS
        KSC(PF_MPLS),
#endif
#ifdef PF_NETLINK
        KSC(PF_NETLINK),
#endif
#ifdef PF_PPPOX
        KSC(PF_PPPOX),
#endif
#ifdef PF_RDS
        KSC(PF_RDS),
#endif
#ifdef PF_ROUTE
        KSC(PF_ROUTE),
#endif
#ifdef PF_SNA
        KSC(PF_SNA),
#endif
#ifdef PF_TIPC
        KSC(PF_TIPC),
#endif
#ifdef PF_VSOCK
        KSC(PF_VSOCK),
#endif
#ifdef PF_XDP
        KSC(PF_XDP),
#endif
#ifdef SCM_TIMESTAMPING
        KSC(SCM_TIMESTAMPING),
#endif
#ifdef SCM_TIMESTAMPNS
        KSC(SCM_TIMESTAMPNS),
#endif
#ifdef SCM_WIFI_STATUS
        KSC(SCM_WIFI_STATUS),
#endif
#ifdef SOCK_CLOEXEC
        KSC(SOCK_CLOEXEC),
#endif
#ifdef SOCK_NONBLOCK
        KSC(SOCK_NONBLOCK),
#endif
#ifdef SOL_IP
        KSC(SOL_IP),
#endif
#ifdef SOL_TCP
        KSC(SOL_TCP),
#endif
#ifdef SOL_UDP
        KSC(SOL_UDP),
#endif
#ifdef SOMAXCONN
        KSC(SOMAXCONN),
#endif
#ifdef SO_ATTACH_FILTER
        KSC(SO_ATTACH_FILTER),
#endif
#ifdef SO_BINDTODEVICE
        KSC(SO_BINDTODEVICE),
#endif
#ifdef SO_BPF_EXTENSIONS
        KSC(SO_BPF_EXTENSIONS),
#endif
#ifdef SO_BUSY_POLL
        KSC(SO_BUSY_POLL),
#endif
#ifdef SO_DEBUG
        KSC(SO_DEBUG),
#endif
#ifdef SO_DETACH_FILTER
        KSC(SO_DETACH_FILTER),
#endif
#ifdef SO_DOMAIN
        KSC(SO_DOMAIN),
#endif
#ifdef SO_GET_FILTER
        KSC(SO_GET_FILTER),
#endif
#ifdef SO_INCOMING_CPU
        KSC(SO_INCOMING_CPU),
#endif
#ifdef SO_INCOMING_NAPI_ID
        KSC(SO_INCOMING_NAPI_ID),
#endif
#ifdef SO_LOCK_FILTER
        KSC(SO_LOCK_FILTER),
#endif
#ifdef SO_MARK
        KSC(SO_MARK),
#endif
#ifdef SO_MAX_PACING_RATE
        KSC(SO_MAX_PACING_RATE),
#endif
#ifdef SO_NOFCS
        KSC(SO_NOFCS),
#endif
#ifdef SO_NO_CHECK
        KSC(SO_NO_CHECK),
#endif
#ifdef SO_PASSCRED
        KSC(SO_PASSCRED),
#endif
#ifdef SO_PASSSEC
        KSC(SO_PASSSEC),
#endif
#ifdef SO_PEEK_OFF
        KSC(SO_PEEK_OFF),
#endif
#ifdef SO_PEERNAME
        KSC(SO_PEERNAME),
#endif
#ifdef SO_PEERSEC
        KSC(SO_PEERSEC),
#endif
#ifdef SO_PRIORITY
        KSC(SO_PRIORITY),
#endif
#ifdef SO_PROTOCOL
        KSC(SO_PROTOCOL),
#endif
#ifdef SO_RCVBUFFORCE
        KSC(SO_RCVBUFFORCE),
#endif
#ifdef SO_RXQ_OVFL
        KSC(SO_RXQ_OVFL),
#endif
#ifdef SO_SECURITY_AUTHENTICATION
        KSC(SO_SECURITY_AUTHENTICATION),
#endif
#ifdef SO_SECURITY_ENCRYPTION_NETWORK
        KSC(SO_SECURITY_ENCRYPTION_NETWORK),
#endif
#ifdef SO_SECURITY_ENCRYPTION_TRANSPORT
        KSC(SO_SECURITY_ENCRYPTION_TRANSPORT),
#endif
#ifdef SO_SELECT_ERR_QUEUE
        KSC(SO_SELECT_ERR_QUEUE),
#endif
#ifdef SO_SNDBUFFORCE
        KSC(SO_SNDBUFFORCE),
#endif
#ifdef SO_TIMESTAMP
        KSC(SO_TIMESTAMP),
#endif
#ifdef SO_TIMESTAMPING
        KSC(SO_TIMESTAMPING),
#endif
#ifdef SO_TIMESTAMPNS
        KSC(SO_TIMESTAMPNS),
#endif
#ifdef SO_WIFI_STATUS
        KSC(SO_WIFI_STATUS),
#endif
#ifdef TCP_CONGESTION
        KSC(TCP_CONGESTION),
#endif
#ifdef TCP_COOKIE_TRANSACTIONS
        KSC(TCP_COOKIE_TRANSACTIONS),
#endif
#ifdef TCP_DEFER_ACCEPT
        KSC(TCP_DEFER_ACCEPT),
#endif
#ifdef TCP_FASTOPEN
        KSC(TCP_FASTOPEN),
#endif
#ifdef TCP_LINGER2
        KSC(TCP_LINGER2),
#endif
#ifdef TCP_MAXSEG
        KSC(TCP_MAXSEG),
#endif
#ifdef TCP_MD5SIG
        KSC(TCP_MD5SIG),
#endif
#ifdef TCP_QUEUE_SEQ
        KSC(TCP_QUEUE_SEQ),
#endif
#ifdef TCP_QUICKACK
        KSC(TCP_QUICKACK),
#endif
#ifdef TCP_REPAIR
        KSC(TCP_REPAIR),
#endif
#ifdef TCP_REPAIR_OPTIONS
        KSC(TCP_REPAIR_OPTIONS),
#endif
#ifdef TCP_REPAIR_QUEUE
        KSC(TCP_REPAIR_QUEUE),
#endif
#ifdef TCP_SYNCNT
        KSC(TCP_SYNCNT),
#endif
#ifdef TCP_THIN_DUPACK
        KSC(TCP_THIN_DUPACK),
#endif
#ifdef TCP_THIN_LINEAR_TIMEOUTS
        KSC(TCP_THIN_LINEAR_TIMEOUTS),
#endif
#ifdef TCP_TIMESTAMP
        KSC(TCP_TIMESTAMP),
#endif
#ifdef TCP_USER_TIMEOUT
        KSC(TCP_USER_TIMEOUT),
#endif
#ifdef TCP_WINDOW_CLAMP
        KSC(TCP_WINDOW_CLAMP),
#endif
#ifdef UDP_CORK
        KSC(UDP_CORK),
#endif

        {"AF_INET", AF_INET}, {"AF_INET6", AF_INET6}, {"AF_UNIX", AF_UNIX},
        {"AF_UNSPEC", AF_UNSPEC}, {"PF_INET", PF_INET}, {"PF_INET6", PF_INET6},
        {"PF_UNIX", PF_UNIX}, {"SOCK_STREAM", SOCK_STREAM}, {"SOCK_DGRAM", SOCK_DGRAM},
        {"SOCK_RAW", SOCK_RAW}, {"SOCK_SEQPACKET", SOCK_SEQPACKET},
        {"SOL_SOCKET", SOL_SOCKET}, {"IPPROTO_TCP", IPPROTO_TCP}, {"IPPROTO_UDP", IPPROTO_UDP},
        {"IPPROTO_IP", IPPROTO_IP}, {"SO_REUSEADDR", SO_REUSEADDR}, {"SO_KEEPALIVE", SO_KEEPALIVE},
        {"SO_BROADCAST", SO_BROADCAST}, {"SO_LINGER", SO_LINGER}, {"SO_SNDBUF", SO_SNDBUF},
        {"SO_RCVBUF", SO_RCVBUF}, {"SO_TYPE", SO_TYPE}, {"SO_ERROR", SO_ERROR},
        {"TCP_NODELAY", TCP_NODELAY}, {"SHUT_RD", SHUT_RD}, {"SHUT_WR", SHUT_WR},
        {"SHUT_RDWR", SHUT_RDWR}, {"MSG_PEEK", MSG_PEEK}, {"MSG_OOB", MSG_OOB},
        {"MSG_DONTROUTE", MSG_DONTROUTE}, {"MSG_WAITALL", MSG_WAITALL},
        {"MSG_DONTWAIT", MSG_DONTWAIT},
        {"AI_PASSIVE", AI_PASSIVE}, {"AI_CANONNAME", AI_CANONNAME}, {"AI_NUMERICHOST", AI_NUMERICHOST},
        {"NI_NUMERICHOST", NI_NUMERICHOST}, {"NI_NUMERICSERV", NI_NUMERICSERV},
        {"INADDR_ANY", (korb_sword_t)INADDR_ANY}, {"INADDR_LOOPBACK", (korb_sword_t)INADDR_LOOPBACK},
        {"PF_UNSPEC", PF_UNSPEC},
#ifdef SOCK_RDM
        {"SOCK_RDM", SOCK_RDM},
#endif
#ifdef SOCK_PACKET
        {"SOCK_PACKET", SOCK_PACKET},
#endif
#ifdef AF_PACKET
        {"AF_PACKET", AF_PACKET}, {"PF_PACKET", PF_PACKET},
#endif
#ifdef IPPROTO_IPV6
        {"IPPROTO_IPV6", IPPROTO_IPV6},
#endif
#ifdef IPPROTO_ICMP
        {"IPPROTO_ICMP", IPPROTO_ICMP},
#endif
#ifdef IPPROTO_RAW
        {"IPPROTO_RAW", IPPROTO_RAW},
#endif
#ifdef IPPROTO_HOPOPTS
        {"IPPROTO_HOPOPTS", IPPROTO_HOPOPTS},
#endif
#ifdef IP_TTL
        {"IP_TTL", IP_TTL},
#endif
#ifdef IP_RECVTTL
        {"IP_RECVTTL", IP_RECVTTL},
#endif
#ifdef IP_PKTINFO
        {"IP_PKTINFO", IP_PKTINFO},
#endif
#ifdef IP_MTU
        {"IP_MTU", IP_MTU},
#endif
#ifdef IP_MULTICAST_TTL
        {"IP_MULTICAST_TTL", IP_MULTICAST_TTL}, {"IP_MULTICAST_LOOP", IP_MULTICAST_LOOP},
#endif
#ifdef IPV6_PKTINFO
        {"IPV6_PKTINFO", IPV6_PKTINFO},
#endif
#ifdef IPV6_NEXTHOP
        {"IPV6_NEXTHOP", IPV6_NEXTHOP},
#endif
#ifdef IPV6_V6ONLY
        {"IPV6_V6ONLY", IPV6_V6ONLY},
#endif
#ifdef TCP_CORK
        {"TCP_CORK", TCP_CORK},
#endif
#ifdef TCP_INFO
        {"TCP_INFO", TCP_INFO},
#endif
#ifdef TCP_KEEPIDLE
        {"TCP_KEEPIDLE", TCP_KEEPIDLE}, {"TCP_KEEPINTVL", TCP_KEEPINTVL}, {"TCP_KEEPCNT", TCP_KEEPCNT},
#endif
#ifdef UDP_CORK
        {"UDP_CORK", UDP_CORK},
#endif
#ifdef SCM_RIGHTS
        {"SCM_RIGHTS", SCM_RIGHTS},
#endif
#ifdef SCM_CREDENTIALS
        {"SCM_CREDENTIALS", SCM_CREDENTIALS},
#endif
#ifdef SCM_TIMESTAMP
        {"SCM_TIMESTAMP", SCM_TIMESTAMP},
#endif
#ifdef SO_REUSEPORT
        {"SO_REUSEPORT", SO_REUSEPORT},
#endif
#ifdef SO_DONTROUTE
        {"SO_DONTROUTE", SO_DONTROUTE},
#endif
#ifdef SO_OOBINLINE
        {"SO_OOBINLINE", SO_OOBINLINE},
#endif
#ifdef SO_RCVLOWAT
        {"SO_RCVLOWAT", SO_RCVLOWAT}, {"SO_SNDLOWAT", SO_SNDLOWAT},
#endif
#ifdef SO_RCVTIMEO
        {"SO_RCVTIMEO", SO_RCVTIMEO}, {"SO_SNDTIMEO", SO_SNDTIMEO},
#endif
#ifdef SO_ACCEPTCONN
        {"SO_ACCEPTCONN", SO_ACCEPTCONN},
#endif
#ifdef SO_PEERCRED
        {"SO_PEERCRED", SO_PEERCRED},
#endif
#ifdef MSG_TRUNC
        {"MSG_TRUNC", MSG_TRUNC}, {"MSG_CTRUNC", MSG_CTRUNC},
#endif
#ifdef MSG_MORE
        {"MSG_MORE", MSG_MORE},
#endif
#ifdef MSG_NOSIGNAL
        {"MSG_NOSIGNAL", MSG_NOSIGNAL},
#endif
#ifdef AI_ADDRCONFIG
        {"AI_ADDRCONFIG", AI_ADDRCONFIG}, {"AI_ALL", AI_ALL}, {"AI_V4MAPPED", AI_V4MAPPED},
#endif
#ifdef NI_NAMEREQD
        {"NI_NAMEREQD", NI_NAMEREQD}, {"NI_NOFQDN", NI_NOFQDN}, {"NI_DGRAM", NI_DGRAM},
#endif
#ifdef EAI_NONAME
        {"EAI_NONAME", EAI_NONAME}, {"EAI_AGAIN", EAI_AGAIN}, {"EAI_FAIL", EAI_FAIL},
        {"EAI_FAMILY", EAI_FAMILY}, {"EAI_SERVICE", EAI_SERVICE}, {"EAI_SOCKTYPE", EAI_SOCKTYPE},
#endif
};
#undef KSC
#define KORB_SOCK_NCONST (sizeof korb_sock_consts / sizeof korb_sock_consts[0])

static const char *korb_sock_const_name(const char *const prefix, const korb_sword_t value) {
    const size_t len = strlen(prefix);
    for (size_t i = KORB_SOCK_NCONST; i > 0; i--) {
        const struct korb_sock_const *const entry = &korb_sock_consts[i - 1];
        if (entry->v == value && strncmp(entry->n, prefix, len) == 0) return entry->n;
    }
    return NULL;
}

static RESULT korb_m_sock_const_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    char prefix[16];
    const korb_value value = KORB_SLICE_GET(a, 1);
    if (!FIXNUM_P(value) || !korb_sock_cstr(KORB_SLICE_GET(a, 0), prefix, sizeof prefix))
        return RESULT_OK(KORB_NIL);
    const char *const name = korb_sock_const_name(prefix, FIX2LONG(value));
    return name ? korb_str_new(c, slots, name, (uint32_t)strlen(name)) : RESULT_OK(KORB_NIL);
}

typedef struct {
    char text[3 * sizeof(korb_addrinfo_sockaddr) + NI_MAXHOST];
    size_t len;
} korb_sock_inspection;

static void korb_sock_inspect_add(korb_sock_inspection *const out, const char *const fmt, ...) {
    const size_t avail = sizeof out->text - out->len;
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(out->text + out->len, avail, fmt, args);
    va_end(args);
    if (n > 0) out->len += (size_t)n < avail ? (size_t)n : avail - 1;
}

static void korb_sock_inspect_in(korb_sock_inspection *const out,
                                 const struct sockaddr_in *const addr, const size_t len) {
    const unsigned char *const octets = (const unsigned char *)&addr->sin_addr;
    for (size_t i = 0; i < 4; i++) {
        if (i) korb_sock_inspect_add(out, ".");
        if (offsetof(struct sockaddr_in, sin_addr) + i < len)
            korb_sock_inspect_add(out, "%u", (unsigned)octets[i]);
        else
            korb_sock_inspect_add(out, "?");
    }
    if (len <= KORB_SOCK_FIELD_END(struct sockaddr_in, sin_port))
        korb_sock_inspect_add(out, ":?");
    else if (addr->sin_port)
        korb_sock_inspect_add(out, ":%u", (unsigned)ntohs(addr->sin_port));
    if (len != sizeof *addr)
        korb_sock_inspect_add(out, " (%zu bytes for %zu bytes sockaddr_in)", len, sizeof *addr);
}

static void korb_sock_inspect_unix(korb_sock_inspection *const out,
                                   const unsigned char *const path, const size_t avail) {
    const size_t len = korb_sock_unix_pathlen(path, avail);
    if (len == 0) {
        korb_sock_inspect_add(out, "empty-path-AF_UNIX-sockaddr");
        return;
    }
    size_t i = 0;
    while (i < len && path[i] >= '!' && path[i] <= '~') i++;
    if (i == len) {
        korb_sock_inspect_add(out, "%s%.*s", path[0] == '/' ? "" : "UNIX ", (int)len, (const char *)path);
    } else {
        korb_sock_inspect_add(out, "UNIX");
        for (i = 0; i < len; i++) korb_sock_inspect_add(out, ":%02x", (unsigned)path[i]);
    }
}

static RESULT korb_m_sock_inspect_unix_path(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value path = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(path)) return korb_raise_no_conv(c, slots, path, "String");
    uint32_t len;
    const char *const bytes = korb_str_cstr_len(path, &len);
    if (len > sizeof(((struct sockaddr_un *)0)->sun_path))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too long unix socket path (%u bytes given but %zu bytes max)",
                          len, sizeof(((struct sockaddr_un *)0)->sun_path));
    korb_sock_inspection out = {0};
    korb_sock_inspect_unix(&out, (const unsigned char *)bytes, len);
    return korb_sock_binary_string(c, slots, out.text, (uint32_t)out.len);
}

#if defined(AF_PACKET) && defined(__linux__)
static void korb_sock_inspect_packet(korb_sock_inspection *const out,
                                     const korb_addrinfo_sockaddr *const ss, const size_t len) {
    struct sockaddr_ll addr;
    memcpy(&addr, ss->bytes, sizeof addr);
    const size_t hw_offset = offsetof(struct sockaddr_ll, sll_addr);
    const bool has_halen = len >= KORB_SOCK_FIELD_END(struct sockaddr_ll, sll_halen);
    const bool length_matches = has_halen && len == hw_offset + addr.sll_halen;
    korb_sock_inspect_add(out, "PACKET");
    const char *sep = "[";
#define PACKET_ADD(...) do { korb_sock_inspect_add(out, "%s", sep); sep = " "; \
                             korb_sock_inspect_add(out, __VA_ARGS__); } while (0)
    if (len >= KORB_SOCK_FIELD_END(struct sockaddr_ll, sll_protocol))
        PACKET_ADD("protocol=%u", (unsigned)ntohs(addr.sll_protocol));
    if (len >= KORB_SOCK_FIELD_END(struct sockaddr_ll, sll_ifindex)) {
        char iface[IF_NAMESIZE];
        if (addr.sll_ifindex > 0 && if_indextoname((unsigned)addr.sll_ifindex, iface))
            PACKET_ADD("%s", iface);
        else
            PACKET_ADD("ifindex=%d", addr.sll_ifindex);
    }
    if (len >= KORB_SOCK_FIELD_END(struct sockaddr_ll, sll_hatype))
        PACKET_ADD("hatype=%u", (unsigned)addr.sll_hatype);
    if (len >= KORB_SOCK_FIELD_END(struct sockaddr_ll, sll_pkttype)) {
        static const char *const types[] = {
            [PACKET_HOST] = "HOST", [PACKET_BROADCAST] = "BROADCAST", [PACKET_MULTICAST] = "MULTICAST",
            [PACKET_OTHERHOST] = "OTHERHOST", [PACKET_OUTGOING] = "OUTGOING",
        };
        if (addr.sll_pkttype < sizeof types / sizeof types[0] && types[addr.sll_pkttype])
            PACKET_ADD("%s", types[addr.sll_pkttype]);
        else
            PACKET_ADD("pkttype=%u", (unsigned)addr.sll_pkttype);
    }
    if (!length_matches) {
        if (has_halen)
            PACKET_ADD("halen=%u", (unsigned)addr.sll_halen);
        else
            PACKET_ADD("%s", "");
    }
    if (len > hw_offset) {
        PACKET_ADD("hwaddr");
        for (size_t i = 0; i < addr.sll_halen && hw_offset + i < len; i++)
            korb_sock_inspect_add(out, "%c%02x", i == 0 ? '=' : ':', (unsigned)ss->bytes[hw_offset + i]);
    }
    if (!length_matches)
        PACKET_ADD("(%zu bytes for %zu bytes sockaddr_ll)", len, sizeof addr);
    korb_sock_inspect_add(out, "]");
#undef PACKET_ADD
}
#endif

static RESULT korb_m_sock_inspect_sockaddr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value raw = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(raw)) return korb_raise_no_conv(c, slots, raw, "String");
    uint32_t len;
    const char *const bytes = korb_str_cstr_len(raw, &len);
    korb_addrinfo_sockaddr ss = {0};
    if (len > sizeof ss) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "sockaddr string too big");
    memcpy(&ss, bytes, len);
    korb_sock_inspection out = {0};
    if (len == 0) {
        korb_sock_inspect_add(&out, "empty-sockaddr");
    } else if (len < KORB_SOCK_FIELD_END(struct sockaddr, sa_family)) {
        korb_sock_inspect_add(&out, "too-short-sockaddr");
    } else {
        const int family = korb_sock_afamily(&ss, len);
        switch (family) {
        case AF_UNSPEC:
            korb_sock_inspect_add(&out, "UNSPEC");
            break;
        case AF_INET:
            korb_sock_inspect_in(&out, &ss.in, len);
            break;
        case AF_INET6: {
            if (len < sizeof ss.in6) {
                korb_sock_inspect_add(&out, "too-short-AF_INET6-sockaddr %u bytes", len);
                break;
            }
            char host[NI_MAXHOST];
            const int error = getnameinfo(&ss.addr, (socklen_t)len, host, sizeof host, NULL, 0,
                                          NI_NUMERICHOST | NI_NUMERICSERV);
            if (error) {
                char msg[192];
                snprintf(msg, sizeof msg, "getnameinfo: %s", gai_strerror(error));
                return korb_raise_resolution_error_code(c, slots, msg, error);
            }
            if (ss.in6.sin6_port)
                korb_sock_inspect_add(&out, "[%s]:%u", host, (unsigned)ntohs(ss.in6.sin6_port));
            else
                korb_sock_inspect_add(&out, "%s", host);
            if (len > sizeof ss.in6)
                korb_sock_inspect_add(&out, "(sockaddr %zu bytes too long)", len - sizeof ss.in6);
            break;
        }
        case AF_UNIX: {
            const size_t offset = offsetof(struct sockaddr_un, sun_path);
            if (len < offset)
                korb_sock_inspect_add(&out, "too-short-AF_UNIX-sockaddr");
            else
                korb_sock_inspect_unix(&out, ss.bytes + offset, len - offset);
            break;
        }
#if defined(AF_PACKET) && defined(__linux__)
        case AF_PACKET:
            korb_sock_inspect_packet(&out, &ss, len);
            break;
#endif
        default: {
            const char *const name = korb_sock_const_name("AF_", family);
            if (name)
                korb_sock_inspect_add(&out, "%s address format unknown", name);
            else
                korb_sock_inspect_add(&out, "unknown address family %d", family);
            break;
        }
        }
    }
    return korb_sock_binary_string(c, slots, out.text, (uint32_t)out.len);
}
#undef KORB_SOCK_FIELD_END

/* __sock_const(name) → the value, or nil when this platform lacks it. */
static RESULT korb_m_sock_const(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    char nm[64];
    if (!korb_sock_cstr(KORB_SLICE_GET(a, 0), nm, sizeof nm))
        return korb_raise_no_conv(c, slots, KORB_SLICE_GET(a, 0), "String");
    for (size_t i = 0; i < KORB_SOCK_NCONST; i++)
        if (!strcmp(nm, korb_sock_consts[i].n)) return RESULT_OK(LONG2FIX(korb_sock_consts[i].v));
    return RESULT_OK(KORB_NIL);
}

/* __sock_const_list() → [[name, value], …] for every constant this build has,
 * so lib/socket.rb can define them all without listing each name twice. */
static RESULT korb_m_sock_const_list(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_ary_new(c, slots, (uint32_t)KORB_SOCK_NCONST));
    korb_ref list = KORB_REF_AT(&slots[0]);
    for (size_t i = 0; i < KORB_SOCK_NCONST; i++) {
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 2));
        korb_ref one = KORB_REF_AT(&slots[1]);
        slots[2] = UNWRAP(korb_str_new(c, slots + 2, korb_sock_consts[i].n, (uint32_t)strlen(korb_sock_consts[i].n)));
        CHECK(korb_ary_push_val(c, slots + 3, one, slots[2]));
        CHECK(korb_ary_push_val(c, slots + 3, one, LONG2FIX(korb_sock_consts[i].v)));
        CHECK(korb_ary_push_val(c, slots + 2, list, KORB_REF_GET(one)));
    }
    return RESULT_OK(KORB_REF_GET(list));
}

void korb_init_socket(CTX *c, korb_value *slots) {
    (void)slots;
    const korb_value obj = korb_builtin_class_obj(c->vm, KORB_C_OBJECT);
    korb_class_def_cfn(c, obj, "__sock_open",        korb_m_sock_open,        -1);
    korb_class_def_cfn(c, obj, "__sock_connect",     korb_m_sock_connect,     -1);
    korb_class_def_cfn(c, obj, "__sock_bind",        korb_m_sock_bind,         4);
    korb_class_def_cfn(c, obj, "__sock_listen",      korb_m_sock_listen,       2);
    korb_class_def_cfn(c, obj, "__sock_accept",      korb_m_sock_accept,       1);
    korb_class_def_cfn(c, obj, "__sock_servbyname",  korb_m_sock_servbyname,  -1);
    korb_class_def_cfn(c, obj, "__sock_hostbyaddr",  korb_m_sock_hostbyaddr,  -1);
    korb_class_def_cfn(c, obj, "__sock_servbyport",  korb_m_sock_servbyport,  -1);
    korb_class_def_cfn(c, obj, "__sock_ifaddrs",     korb_m_sock_ifaddrs,      0);
    korb_class_def_cfn(c, obj, "__sock_send_fd",     korb_m_sock_send_fd,      2);
    korb_class_def_cfn(c, obj, "__sock_recv_fd",     korb_m_sock_recv_fd,      1);
    korb_class_def_cfn(c, obj, "__sock_sendmsg",     korb_m_sock_sendmsg,      5);
    korb_class_def_cfn(c, obj, "__sock_recvmsg",     korb_m_sock_recvmsg,      5);
    korb_class_def_cfn(c, obj, "__sock_getopt_raw",  korb_m_sock_getopt_raw,   3);
    korb_class_def_cfn(c, obj, "__sock_name",        korb_m_sock_name,         2);
    korb_class_def_cfn(c, obj, "__sock_getaddrinfo", korb_m_sock_getaddrinfo, -1);
    korb_class_def_cfn(c, obj, "__sock_setopt",      korb_m_sock_setopt,       4);
    korb_class_def_cfn(c, obj, "__sock_getopt",      korb_m_sock_getopt,       3);
    korb_class_def_cfn(c, obj, "__sock_shutdown",    korb_m_sock_shutdown,    -1);
    korb_class_def_cfn(c, obj, "__sock_close_half",  korb_m_sock_close_half,   1);
    korb_class_def_cfn(c, obj, "__sock_recv",        korb_m_sock_recv,        -1);
    korb_class_def_cfn(c, obj, "__sock_send",        korb_m_sock_send,        -1);
    korb_class_def_cfn(c, obj, "__sock_pair",        korb_m_sock_pair,        -1);
    korb_class_def_cfn(c, obj, "__sock_hostname",    korb_m_sock_hostname,     0);
    korb_class_def_cfn(c, obj, "__sock_const",       korb_m_sock_const,        1);
    korb_class_def_cfn(c, obj, "__sock_const_list",  korb_m_sock_const_list,   0);
    korb_class_def_cfn(c, obj, "__sock_pack",        korb_m_sock_pack,         3);
    korb_class_def_cfn(c, obj, "__sock_unpack",      korb_m_sock_unpack,       1);
    korb_class_def_cfn(c, obj, "__sock_unpack_addrinfo", korb_m_sock_unpack_addrinfo, 1);
    korb_class_def_cfn(c, obj, "__sock_unix_path",   korb_m_sock_unix_path,    1);
    korb_class_def_cfn(c, obj, "__sock_const_name",  korb_m_sock_const_name,   2);
    korb_class_def_cfn(c, obj, "__sock_inspect_sockaddr", korb_m_sock_inspect_sockaddr, 1);
    korb_class_def_cfn(c, obj, "__sock_inspect_unix_path", korb_m_sock_inspect_unix_path, 1);
    korb_class_def_cfn(c, obj, "__sock_getnameinfo", korb_m_sock_getnameinfo, -1);
    korb_class_def_cfn(c, obj, "__sock_recvfrom",    korb_m_sock_recvfrom,    -1);
    korb_class_def_cfn(c, obj, "__sock_sendto",      korb_m_sock_sendto,      -1);
    korb_class_def_cfn(c, obj, "__sock_hostent",     korb_m_sock_hostent,      1);
}
