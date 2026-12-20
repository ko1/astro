#ifdef __wasi__
/* wasi-libc has no user database.  ~ expansion then rests on HOME alone, and
   ~user has no answer to give. */
struct passwd { const char *pw_dir; };
#  define getpwuid(uid) ((const struct passwd *)NULL)
#  define getpwnam(name) ((const struct passwd *)NULL)
#  define getuid()       0
#else
#include <pwd.h>
#endif
#include <fcntl.h>
/* koruby — file.c: a minimal File class (POSIX path-string methods only,
 * no real I/O yet).  #included into korb_runtime.c's TU.  Enough to unblock the
 * mspec `fixture()` helper and the File path specs (expand_path / join / dirname
 * / basename / extname).  Paths are byte strings; '/' is the only separator. */
#include <unistd.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>   /* major() / minor() for File::Stat#dev_major etc. */
#include <dirent.h>
#include <glob.h>
#include <errno.h>


/* --- libc の差の吸収 ---------------------------------------------------
 * 「このプラットフォームは何か」ではなく「この libc に X はあるか」で書く。
 * そうすると WASI だけでなく musl / macOS の差も同じ仕組みで吸収される。 */
#ifndef PATH_MAX
#  define PATH_MAX 4096
#endif

/* The Errno::* names: CRuby's whole list, one table for both directions — the
 * errno → class-name lookup used when raising, and the __errno_table builtin the
 * prelude defines the constants from (a name this libc lacks becomes NOERROR). */
static const struct { const char *name; int num; } korb_errno_tab[] = {
#include "errno_known.h"
};

/* map an errno to its Errno::* constant name (NULL → generic).  Several names
 * share a number on Linux (EAGAIN/EWOULDBLOCK, ENOTSUP/EOPNOTSUPP); the first
 * listed wins, which is the one CRuby reports. */
static const char *korb_errno_name(int e) {
    for (size_t i = 0; i < sizeof korb_errno_tab / sizeof korb_errno_tab[0]; i++) {
        if (korb_errno_tab[i].num < 0) continue;                  /* この libc に無い名前 (番兵) */
        if (korb_errno_tab[i].num == e) return korb_errno_tab[i].name;
    }
    return NULL;
}

/* __strerror(num) → the platform's message for that errno (the default message
 * of an Errno::* exception raised without one). */
static RESULT korb_m_strerror(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value v = KORB_SLICE_GET(a, 0);
    if (!FIXNUM_P(v)) return RESULT_OK(KORB_NIL);
    const char *const m = strerror((int)FIX2LONG(v));
    return korb_str_new(c, slots, m ? m : "", m ? (uint32_t)strlen(m) : 0);
}

/* __errno_table → { "ENOENT" => 2, ... }; the prelude turns it into the
 * Errno::* SystemCallError subclasses. */
static RESULT korb_m_errno_table(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, 96));
    korb_ref h = KORB_REF_AT(&slots[0]);
    for (size_t i = 0; i < sizeof korb_errno_tab / sizeof korb_errno_tab[0]; i++) {
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, korb_errno_tab[i].name,
                                       (uint32_t)strlen(korb_errno_tab[i].name)));
        CHECK(korb_hash_set(c, slots + 2, h, KORB_REF_AT(&slots[1]), LONG2FIX(korb_errno_tab[i].num)));
    }
    return RESULT_OK(KORB_REF_GET(h));
}
/* raise Errno::<errno> with CRuby's "<strerror> @ <func> - <path>" message; falls
 * back to SystemCallError/RuntimeError if the Errno class is absent. */
/* `func` NULL → CRuby's plain "message - path" shape (exec / kill / …); with a
 * func it is the "message @ func - path" shape the IO/File layer uses. */
static RESULT korb_raise_errno(CTX *c, korb_value *slots, int e, const char *func, const char *path) {
    char msg[4096];
    /* CRuby: "msg @ func - path" with a path, "msg - func" without one, the
     * bare strerror text when neither is given (domain_error()). */
    if (!func && !path)       snprintf(msg, sizeof msg, "%s", strerror(e));
    else if (func && path == NULL) snprintf(msg, sizeof msg, "%s - %s", strerror(e), func);
    else if (func)            snprintf(msg, sizeof msg, "%s @ %s - %s", strerror(e), func, path);   /* format now: path is a movable-String interior ptr, korb_raise allocs */
    else                      snprintf(msg, sizeof msg, "%s - %s", strerror(e), path);
    const char *cn = korb_errno_name(e);
    const korb_value cls = cn ? korb_const_get(c->vm, korb_intern(c->vm, cn, (uint32_t)strlen(cn))) : KORB_NIL;
    slots[0] = KORB_CLASS_P(cls) ? cls : KORB_NIL;
    RESULT r = korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "%s", msg);
    if (KORB_CLASS_P(slots[0]) && KORB_EXC_P(r.value))
        korb_exc_class_set(c, VAL2EXC(r.value), slots[0]);
    if (path && KORB_EXC_P(r.value) && KORB_STRING_P(VAL2EXC(r.value)->msg) &&
        !korb_str_enc_valid(c->vm, VAL2STR(VAL2EXC(r.value)->msg), KORB_ENC_UTF8))
        KORB_STR_ENC_SET(VAL2EXC(r.value)->msg, KORB_ENC_BINARY);   /* a binary path's bytes: the message is binary (CRuby) */
    return r;
}
/* korb_raise_errno for a path String's bytes: a non-ASCII path in an ASCII-compatible
 * encoding tags the message with it (CRuby's rb_syserr_fail_path). */
static RESULT korb_raise_errno_enc(CTX *c, korb_value *slots, int e, const char *func, const char *path, const uint32_t penc) {
    const RESULT r = korb_raise_errno(c, slots, e, func, path);
    if (KORB_EXC_P(r.value) && KORB_STRING_P(VAL2EXC(r.value)->msg) && penc != KORB_ENC_UTF8 &&
        korb_enc_ascii_compat_idx(c->vm, penc) && !korb_str_bytes_ascii(VAL2EXC(r.value)->msg))
        KORB_STR_ENC_SET(VAL2EXC(r.value)->msg, penc);
    return r;
}

/* Coerce a path argument to a String the way CRuby does: a String passes
 * through, otherwise #to_path is tried (Pathname, and mspec's mock_to_path),
 * then #to_str.  The result is written back into the argument cell — that cell
 * is rooted, so callers can keep reading the path through the slice after this
 * (possibly GC-ing) dispatch.  `a` must be the caller's own argument slice.  */
/* A path is handed to the OS as bytes, so a wide/stateful encoding cannot name
 * one.  CRuby quotes the offending string. */
static RESULT korb_path_enc_check(CTX *c, korb_value *slots, korb_value pv) {
    const uint32_t e = KORB_STR_ENC(pv);
    if (LIKELY(korb_enc_ascii_compat_idx(c->vm, e))) return RESULT_OK(KORB_NIL);
    char *ib = NULL; size_t il = 0;
    FILE *const ms = open_memstream(&ib, &il);
    if (ms) { korb_fprint_inspect_s(c, slots, ms, pv); fclose(ms); }
    char msg[512];
    snprintf(msg, sizeof msg, "path name must be ASCII-compatible (%s): %s",
             korb_enc_name_of(c->vm, e), ib ? ib : "");
    free(ib);
    return korb_raise_enc_compat_msg(c, slots, msg);
}

/* CRuby's rb_get_path: an embedded NUL would silently truncate the path handed
 * to the syscall (CVE-2018-8780), so every path argument is rejected outright. */
static RESULT korb_path_nul_check(CTX *c, korb_value *slots, korb_value v) {
    const KorbString *const s = VAL2STR(v);
    if (UNLIKELY(memchr(korb_str_ptr(s), '\0', s->len) != NULL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "path name contains null byte");
    return RESULT_OK(v);
}
static RESULT korb_path_to_os(CTX *c, korb_value *slots, korb_value v);   /* fwd (below korb_path_os_copy) */
static RESULT korb_path_coerce(CTX *c, korb_value *slots, korb_slice a, uint32_t idx) {
    korb_value v = KORB_SLICE_GET(a, idx);
    if (LIKELY(KORB_STRING_P(v))) {
        if (UNLIKELY(c->vm->enc_internal != UINT32_MAX)) { v = UNWRAP(korb_path_to_os(c, slots, v)); KORB_REF_SET(KORB_SLICE_REF(a, idx), v); }
        CHECK(korb_path_enc_check(c, slots, v)); return korb_path_nul_check(c, slots, KORB_SLICE_GET(a, idx));
    }
    const char *const tname = korb_coerce_name(c, v);   /* interned: capture before any dispatch can move `v` */
    static const struct { const char *name; uint32_t len; } conv[] = { { "to_path", 7 }, { "to_str", 6 } };
    for (size_t i = 0; i < sizeof conv / sizeof conv[0] && !KORB_STRING_P(v); i++) {
        const uint32_t mid = korb_intern(c->vm, conv[i].name, conv[i].len);
        if (!korb_responds_to_coerce_p(c, slots, &v, mid)) continue;   /* respond_to_missing? too (rb_check_funcall) */
        slots[0] = v;                              /* receiver, rooted across the dispatch */
        const RESULT r = korb_send_impl(c, slots + 1, mid, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        v = r.value;
        if (UNLIKELY(!KORB_STRING_P(v)))           /* the wrong type: #to_str names itself, #to_path's result goes through StringValue (CRuby) */
            return i == 1 ? korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into String (%s#%s gives %s)",
                                       tname, tname, conv[i].name, korb_coerce_name(c, v))
                          : korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, v));
    }
    if (UNLIKELY(!KORB_STRING_P(v)))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", tname);
    if (UNLIKELY(c->vm->enc_internal != UINT32_MAX)) v = UNWRAP(korb_path_to_os(c, slots, v));
    KORB_REF_SET(KORB_SLICE_REF(a, idx), v);     /* keep the coerced String where the caller reads it */
    CHECK(korb_path_enc_check(c, slots, v));
    return korb_path_nul_check(c, slots, KORB_SLICE_GET(a, idx));
}

/* Coerce argument `idx` to a path String, propagating a raise. */
static RESULT korb_file_path_arg(CTX *c, korb_value *slots, korb_value *v);   /* fwd (defined below) */
#define KORB_PATH_ARG(c, slots, a, idx, out)                                   \
    do {                                                                       \
        const RESULT _pr = korb_path_coerce((c), (slots), (a), (idx));         \
        if (UNLIKELY(_pr.state != KORB_NORMAL)) return _pr;                    \
        (out) = _pr.value;                                                     \
    } while (0)

ARO_BORROW static const char *korb_str_cstr_len(korb_value v, uint32_t *len) {
    *len = VAL2STR(v)->len;
    return korb_str_ptr(VAL2STR(v));
}

/* File.expand_path(path, base = Dir.pwd) → an absolute, normalized path. */
/* Collapse "." and "x/.." components lexically, in place.  realpath(3) refuses
 * "dir/file/.." with ENOTDIR; CRuby's own resolver just pops the component. */
static void korb_path_clean(char *const p) {
    char *out = p;
    const bool abs = p[0] == '/';
    if (abs) out++;
    char *seg = p + (abs ? 1 : 0);
    char *w = out;
    while (*seg) {
        char *const end = strchr(seg, '/');
        const size_t n = end ? (size_t)(end - seg) : strlen(seg);
        if (n == 0 || (n == 1 && seg[0] == '.')) {
            /* skip */
        } else if (n == 2 && seg[0] == '.' && seg[1] == '.' && w > out) {
            w--;                                          /* step back over the trailing '/' */
            while (w > out && w[-1] != '/') w--;
        } else {
            memmove(w, seg, n); w += n; *w++ = '/';
        }
        if (!end) break;
        seg = end + 1;
    }
    if (w > out && w[-1] == '/') w--;
    *w = '\0';
    if (!abs && p[0] == '\0') { p[0] = '.'; p[1] = '\0'; }
}

/* File.realpath(path[, dir]) — canonical absolute path with symlinks resolved;
 * every component (incl. the last) must exist, else Errno::ENOENT.
 * File.realdirpath only requires the directory part to exist. */
static RESULT korb_file_realpath(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool dironly) {
    (void)self;
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
    char joined[4096];
    if (path[0] != '/' && KORB_SLICE_LEN(a) >= 2 && KORB_STRING_P(KORB_SLICE_GET(a, 1))) {
        const char *const d = korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 1)));
        const int n = snprintf(joined, sizeof joined, "%s/%s", d, path);
        if (n < 0 || (size_t)n >= sizeof joined)
            return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", path);
    } else {
        if (plen >= sizeof joined)
            return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", path);
        memcpy(joined, path, plen);
        joined[plen] = '\0';
    }
    char real[4096];
    /* The result keeps the path's encoding — but an all-ASCII path carries no
     * encoding of its own, so the base directory's wins (CRuby). */
    const uint32_t penc = KORB_STR_ENC(pv);            /* rb_check_realpath_internal's origenc: the PATH's */
    if (!realpath(joined, real)) {
        const int e1 = errno;
        bool ok = false;
        if (e1 == ENOTDIR) {                                       /* "dir/file/.." — pop it lexically */
            char cleaned[4096];
            snprintf(cleaned, sizeof cleaned, "%s", joined);
            korb_path_clean(cleaned);
            ok = realpath(cleaned, real) != NULL;
        }
        /* glibc's realpath(3) fails with ENOENT on a path that exists (/dev/fd/N of a pipe): resolve the last
         * component by hand, and a link whose target is not a path ("pipe:[…]") stands for itself (CRuby). */
        struct stat est;
        if (!ok && e1 == ENOENT && stat(joined, &est) == 0) {
            char cur[4096];
            snprintf(cur, sizeof cur, "%s", joined);
            for (int i = 0; i < 32 && !ok; i++) {
                char head[4096];
                snprintf(head, sizeof head, "%s", cur);
                char *const slash = strrchr(head, '/');
                if (slash == NULL) break;
                const char *const tail = cur + (slash - head) + 1;
                if (slash == head) head[1] = '\0'; else *slash = '\0';
                char dreal[4096];
                if (!realpath(head, dreal)) break;
                char full[4096];
                const int fl = snprintf(full, sizeof full, "%s%s%s", dreal, strcmp(dreal, "/") ? "/" : "", tail);
                if (fl < 0 || (size_t)fl >= sizeof full)
                    return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", joined);
                struct stat lst;
                if (lstat(full, &lst) != 0) break;
                if (S_ISLNK(lst.st_mode)) {
                    char lnk[4096];
                    const ssize_t n = readlink(full, lnk, sizeof lnk);
                    if (n < 0) break;
                    if ((size_t)n >= sizeof lnk)
                        return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", joined);
                    lnk[n] = '\0';
                    char next[4096];
                    if (lnk[0] == '/') snprintf(next, sizeof next, "%s", lnk);
                    else {
                        const int nl = snprintf(next, sizeof next, "%s/%s", dreal, lnk);
                        if (nl < 0 || (size_t)nl >= sizeof next)
                            return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", joined);
                    }
                    if (lstat(next, &lst) == 0) { snprintf(cur, sizeof cur, "%s", next); continue; }
                }
                snprintf(real, sizeof real, "%s", full);
                ok = true;
            }
        }
        /* realdirpath: only the directory part has to exist.  The last component
         * is still followed if it is a symlink, so a dangling link resolves to
         * its (absent) target — and a link whose *directory* is absent still
         * raises ENOENT.  ELOOP and friends are never softened. */
        if (!ok && dironly && e1 == ENOENT) {
            char cur[4096];
            snprintf(cur, sizeof cur, "%s", joined);
            for (int i = 0; i < 32 && !ok; i++) {
                char head[4096];
                snprintf(head, sizeof head, "%s", cur);
                char *const slash = strrchr(head, '/');
                const char *tail;
                if (slash == NULL) { tail = cur; head[0] = '.'; head[1] = '\0'; }
                else if (slash == head) { tail = cur + 1; head[1] = '\0'; }   /* not head + 1: the NUL would cut the tail */
                else { tail = slash + 1; *slash = '\0'; }
                char dreal[4096];
                if (!realpath(head, dreal)) break;                 /* the directory part is the real ENOENT */
                char full[4096];
                const int fl = snprintf(full, sizeof full, "%s%s%s", dreal, strcmp(dreal, "/") ? "/" : "", tail);
                if (fl < 0 || (size_t)fl >= sizeof full)
                    return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", joined);
                struct stat lst;
                if (lstat(full, &lst) == 0 && S_ISLNK(lst.st_mode)) {
                    char lnk[4096];
                    const ssize_t n = readlink(full, lnk, sizeof lnk);
                    if (n < 0) break;
                    if ((size_t)n >= sizeof lnk)
                        return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", joined);
                    lnk[n] = '\0';
                    if (lnk[0] == '/') snprintf(cur, sizeof cur, "%s", lnk);
                    else {
                        const int nl = snprintf(cur, sizeof cur, "%s/%s", dreal, lnk);
                        if (nl < 0 || (size_t)nl >= sizeof cur)
                            return korb_raise_errno(c, slots, ENAMETOOLONG, "rb_check_realpath_internal", joined);
                    }
                    continue;
                }
                snprintf(real, sizeof real, "%s", full);
                ok = true;
            }
        }
        if (!ok) return korb_raise_errno(c, slots, e1, "rb_check_realpath_internal", joined);
    }
    RESULT rr = korb_str_new(c, slots, real, (uint32_t)strlen(real));
    if (LIKELY(rr.state == KORB_NORMAL) && penc != KORB_ENC_UTF8) {   /* tagged with it; broken there → fs (UTF-8) → BINARY */
        if (dironly) {                                  /* rb_check_realpath_emulate: only an ASCII result takes it */
            bool ascii = true;
            for (const char *q = real; *q; q++) if ((unsigned char)*q >= 0x80) { ascii = false; break; }
            if (ascii) KORB_STR_ENC_SET(rr.value, penc);
            return rr;
        }
        KORB_STR_ENC_SET(rr.value, penc);
        if (!korb_str_enc_valid(c->vm, VAL2STR(rr.value), penc)) {
            KORB_STR_ENC_SET(rr.value, KORB_ENC_UTF8);
            if (!korb_str_enc_valid(c->vm, VAL2STR(rr.value), KORB_ENC_UTF8)) KORB_STR_ENC_SET(rr.value, KORB_ENC_BINARY);
        }
    }
    return rr;
}
static RESULT korb_m_file_realpath(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    return korb_file_realpath(c, slots, self, a, false);
}
static RESULT korb_m_file_realdirpath(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    return korb_file_realpath(c, slots, self, a, true);
}
static void korb_file_free_charp(char **const p) { free(*p); }
static void korb_file_free_szp(size_t **const p) { free(*p); }

/* `tilde`: File.expand_path expands ~ / ~user; File.absolute_path does not. */
static RESULT korb_file_expand(CTX *c, korb_value *slots, korb_slice a, bool tilde) {
    /* both arguments take a #to_path object; coerce (and root) them up front so
     * the dispatch cannot move the byte pointers read below */
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    slots[0] = pv;
    if (KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_GET(a, 1) != KORB_NIL) {
        korb_value bv;
        KORB_PATH_ARG(c, slots + 1, a, 1, bv);
        slots[1] = bv;
    } else slots[1] = KORB_NIL;
    pv = slots[0];
    uint32_t penc = KORB_STR_ENC(pv);                  /* the result keeps the path's encoding (CRuby) */
    uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
    if (tilde && plen > 0 && path[0] == '~') penc = KORB_ENC_UTF8;   /* a home directory is in the filesystem's */
    else if ((plen == 0 || path[0] != '/') && KORB_STRING_P(slots[1]) && VAL2STR(slots[1])->len > 0 && korb_str_ptr(VAL2STR(slots[1]))[0] == '/') {
        /* CRuby fs_enc_check(base, path): an ASCII-only path takes the absolute base's encoding */
        const uint32_t benc = KORB_STR_ENC(slots[1]);
        if (benc != KORB_ENC_USASCII && korb_enc_ascii_compat_idx(c->vm, benc) && korb_str_ascii_only_p(c->vm, pv)) penc = benc;
    }

    /* heap buffers sized from the inputs (no fixed path limit): the path, the base, HOME or a pw_dir (clamped), a cwd */
    const char *const home_env = getenv("HOME");
    const size_t cap = (size_t)plen + (KORB_STRING_P(slots[1]) ? VAL2STR(slots[1])->len : 0) + (home_env ? strlen(home_env) : 0) + 3 * (size_t)PATH_MAX + 64;
    char *raw __attribute__((cleanup(korb_file_free_charp))) = malloc(cap);
    char *basebuf __attribute__((cleanup(korb_file_free_charp))) = malloc(cap);
    char *out __attribute__((cleanup(korb_file_free_charp))) = malloc(cap + 2);
    size_t *starts __attribute__((cleanup(korb_file_free_szp))) = malloc(sizeof(size_t) * (cap / 2 + 2));
    char *res __attribute__((cleanup(korb_file_free_charp))) = malloc(cap + 2 + 64);
    if (UNLIKELY(!raw || !basebuf || !out || !starts || !res)) return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
    size_t r = 0;
    if (plen > 0 && path[0] == '/') {                 /* already absolute */
        memcpy(raw, path, plen); r = plen;
    } else if (tilde && plen > 0 && path[0] == '~' && (plen == 1 || path[1] == '/')) {
        const char *home = getenv("HOME");
        if (!home) { const struct passwd *const pw = getpwuid(getuid()); home = pw ? pw->pw_dir : NULL; }   /* CRuby falls back to the user database */
        if (!home) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "couldn't find HOME environment -- expanding '~'");
        if (home[0] != '/') return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "non-absolute home");   /* empty counts */
        size_t hl = strlen(home);
        memcpy(raw, home, hl); r = hl;
        if (plen > 1) { memcpy(raw + r, path + 1, plen - 1); r += plen - 1; }
    } else if (tilde && plen > 1 && path[0] == '~') {  /* ~user → that user's home */
        size_t nl = 1;
        while (nl < plen && path[nl] != '/') nl++;
        char user[256];
        if (nl - 1 >= sizeof user) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "user %.*s doesn't exist", (int)(nl - 1), path + 1);   /* longer than any login name */
        memcpy(user, path + 1, nl - 1); user[nl - 1] = '\0';
        const struct passwd *const pw = getpwnam(user);
        if (!pw) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "user %s doesn't exist", user);
        size_t hl = strlen(pw->pw_dir);
        if (hl > PATH_MAX) hl = PATH_MAX;
        memcpy(raw, pw->pw_dir, hl); r = hl;
        if (nl < plen) { memcpy(raw + r, path + nl, plen - nl); r += plen - nl; }
    } else {                                          /* relative → resolve against base (or cwd) */
        size_t bl = 0;
        const bool have_base = KORB_STRING_P(slots[1]);
        if (have_base) {
            uint32_t blen; const char *base = korb_str_cstr_len(slots[1], &blen);
            if (blen > 0 && base[0] == '/') { memcpy(basebuf, base, blen); bl = blen; }
            else if (blen > 0 && base[0] == '~' && (blen == 1 || base[1] == '/')) {
                const char *home = getenv("HOME");
                if (!home) { const struct passwd *const pw = getpwuid(getuid()); home = pw ? pw->pw_dir : NULL; }
                if (!home) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "couldn't find HOME environment -- expanding '~'");
                if (home[0] != '/') return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "non-absolute home");
                size_t hl = strlen(home);
                memcpy(basebuf, home, hl); bl = hl;
                if (blen > 1) { memcpy(basebuf + bl, base + 1, blen - 1); bl += blen - 1; }
            } else if (blen > 1 && base[0] == '~') {  /* ~user as the base */
                size_t nl = 1;
                while (nl < blen && base[nl] != '/') nl++;
                char user[256];
                if (nl - 1 >= sizeof user) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "user %.*s doesn't exist", (int)(nl - 1), base + 1);
                memcpy(user, base + 1, nl - 1); user[nl - 1] = '\0';
                const struct passwd *const pw = getpwnam(user);
                if (!pw) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "user %s doesn't exist", user);
                bl = strlen(pw->pw_dir);
                if (bl > PATH_MAX) bl = PATH_MAX;
                memcpy(basebuf, pw->pw_dir, bl);
                memcpy(basebuf + bl, base + nl, blen - nl); bl += blen - nl;
            } else {                                  /* relative base → cwd + base */
                if (getcwd(basebuf, 2 * PATH_MAX)) bl = strlen(basebuf); else { basebuf[0] = '/'; bl = 1; }
                basebuf[bl++] = '/'; memcpy(basebuf + bl, base, blen); bl += blen;
            }
        } else {
            if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, c->vm->enc_external)))   /* the cwd is in the fs encoding */
                return korb_raise_enc_compat(c, slots + 2, KORB_ENC_UTF8, c->vm->enc_external);
            if (getcwd(basebuf, 2 * PATH_MAX)) bl = strlen(basebuf); else { basebuf[0] = '/'; bl = 1; }
        }
        memcpy(raw, basebuf, bl); r = bl;
        if (r == 0 || raw[r - 1] != '/') raw[r++] = '/';   /* base "/" must not become "//" */
        memcpy(raw + r, path, plen); r += plen;
    }
    /* CRuby keeps the leading run of separators as the root ("//", "////a") until a ".." pops the
     * first component under it ("//a/.." is "/"); a ".." at the root itself stays there */
    size_t lead = 0;
    while (lead < r && raw[lead] == '/') lead++;
    size_t ol = 0;
    uint32_t depth = 0;
    bool collapsed = false;
    for (size_t i = lead; i < r; ) {
        size_t j = i;
        while (j < r && raw[j] != '/') j++;
        const size_t n = j - i;
        if (n == 0 || (n == 1 && raw[i] == '.')) {
            /* skip */
        } else if (n == 2 && raw[i] == '.' && raw[i + 1] == '.') {
            if (depth > 0) { ol = starts[--depth]; if (depth == 0) collapsed = true; }
        } else {
            starts[depth++] = ol;
            if (ol > 0) out[ol++] = '/';
            memcpy(out + ol, raw + i, n); ol += n;
        }
        i = j + 1;
    }
    const size_t root = (lead >= 2 && !collapsed) ? lead : 1;
    size_t olen = 0;
    for (size_t k = 0; k < root && olen < 64; k++) res[olen++] = '/';
    memcpy(res + olen, out, ol); olen += ol;
    RESULT er = korb_str_new(c, slots, res, (uint32_t)olen);
    if (LIKELY(er.state == KORB_NORMAL)) KORB_STR_ENC_SET(er.value, penc);
    return er;
}
static RESULT korb_m_file_expand_path(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2); return korb_file_expand(c, slots, a, true);
}
static RESULT korb_m_file_absolute_path(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2); return korb_file_expand(c, slots, a, false);   /* no ~ expansion (CRuby) */
}

/* File.join(*parts) → parts joined with a single '/'. */
/* Append one File.join component.  Separator rule (CRuby's rb_file_join): for
 * every component after the first, a leading separator on the right absorbs any
 * trailing separators on the left, otherwise one is inserted when the left does
 * not already end with it.  No allocation happens here, so the interior string
 * pointers stay valid for the whole walk. */
/* CRuby's fs_enc_check(result, part) for File.join: rb_enc_check, then a US-ASCII
 * answer taken from either side.  The result so far is buf[0, rlen). */
static RESULT korb_join_enc_step(CTX *c, korb_value *slots, uint32_t *const enc, const char *const buf, const size_t rlen,
                                 const uint32_t e, const size_t plen, const bool pa) {
    const uint32_t r = *enc;
    uint32_t m = r;
    if (r != e && plen != 0) {
        bool ra = true;
        for (size_t i = 0; i < rlen && ra; i++) ra = (unsigned char)buf[i] < 0x80;
        if (rlen == 0 || pa) m = (rlen == 0 && !pa) ? e : r;
        else if (ra) m = e;
        else return korb_raise_enc_compat(c, slots, r, e);
    }
    *enc = m == KORB_ENC_USASCII ? (r != KORB_ENC_USASCII ? r : e) : m;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_file_join_str(CTX *c, korb_value *slots, korb_value pv, char *buf, size_t cap, size_t *d, bool *first, uint32_t *enc) {
    if (UNLIKELY(!KORB_STRING_P(pv))) {
        /* #to_path first, then #to_str (CRuby's rb_get_path_check).  The result
         * is parked so the borrowed bytes below stay valid. */
        static const char *const conv[2] = { "to_path", "to_str" };
        const char *const tname = korb_coerce_name(c, pv);   /* interned: before any dispatch */
        for (uint32_t k = 0; k < 2 && !KORB_STRING_P(pv); k++) {
            const uint32_t mid = korb_intern(c->vm, conv[k], (uint32_t)strlen(conv[k]));
            if (!AROH_IS_GC_OBJECT(pv) || !korb_responds_to_coerce_p(c, slots, &pv, mid)) continue;   /* respond_to_missing? too (rb_check_funcall) */
            slots[0] = pv;
            const RESULT r = korb_send(c, slots + 1, mid, 0, 0);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            pv = r.value;
            if (UNLIKELY(!KORB_STRING_P(pv) && (pv != KORB_NIL || k == 1)))   /* as korb_file_path_arg; #to_str answering nil is a "gives nil" TypeError too */
                return k == 1 ? korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into String (%s#%s gives %s)", tname, tname, conv[k], korb_coerce_name(c, pv))
                              : korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, pv));
        }
        if (UNLIKELY(!KORB_STRING_P(pv)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, pv));
        slots[0] = pv;                                  /* root: buf below borrows its bytes */
    }
    CHECK(korb_path_enc_check(c, slots + 1, slots[0] = pv));   /* rooted for the message's #inspect */
    pv = slots[0];
    CHECK(korb_join_enc_step(c, slots + 1, enc, buf, *d, KORB_STR_ENC(pv), VAL2STR(pv)->len,   /* before borrowing the bytes: it may raise */
                             VAL2STR(pv)->len == 0 || korb_str_ascii_only_p(c->vm, pv)));
    pv = slots[0];
    uint32_t plen; const char *p = korb_str_cstr_len(pv, &plen);
    if (UNLIKELY(memchr(p, '\0', plen) != NULL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
    if (!*first) {
        if (plen > 0 && p[0] == '/') { while (*d > 0 && buf[*d - 1] == '/') (*d)--; }
        else if (!(*d > 0 && buf[*d - 1] == '/') && *d + 1 < cap) buf[(*d)++] = '/';
    }
    *first = false;
    if (*d + plen >= cap) plen = (uint32_t)(cap - 1 - *d);
    memcpy(buf + *d, p, plen); *d += plen;
    return RESULT_OK(KORB_NIL);
}

/* Arrays are flattened; an empty one still counts as an (empty) component, so
 * File.join("a", []) is "a/" just as in CRuby. */
static RESULT korb_file_join_val(CTX *c, korb_value *slots, korb_value pv, char *buf, size_t cap, size_t *d, bool *first, uint32_t depth, uint32_t *enc) {
    if (!KORB_ARRAY_P(pv)) return korb_file_join_str(c, slots, pv, buf, cap, d, first, enc);
    if (UNLIKELY(depth > 16)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "recursive array");
    const uint32_t n = VAL2ARY(pv)->len;
    if (n == 0) {
        if (!*first && !(*d > 0 && buf[*d - 1] == '/') && *d + 1 < cap) buf[(*d)++] = '/';
        *first = false;
        return korb_join_enc_step(c, slots, enc, buf, *d, KORB_ENC_BINARY, 0, true);   /* joins to rb_str_new(0, 0) */
    }
    /* the array joins on its own first (CRuby recurses), then meets the result as one part */
    const size_t d0 = *d;
    uint32_t sub = KORB_ENC_USASCII;
    slots[0] = pv;                                     /* park: an element's #to_path / #to_str may GC */
    for (uint32_t i = 0; i < n; i++)
        CHECK(korb_file_join_val(c, slots + 1, korb_ary_ptr(VAL2ARY(slots[0]))[i], buf, cap, d, first, depth + 1, &sub));
    bool sa = true;
    for (size_t i = d0; i < *d && sa; i++) sa = (unsigned char)buf[i] < 0x80;
    return korb_join_enc_step(c, slots, enc, buf, d0, sub, *d - d0, sa);
}

static RESULT korb_m_file_join(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    char buf[8192]; size_t d = 0; bool first = true;
    uint32_t enc = KORB_SLICE_LEN(a) == 0 ? KORB_ENC_BINARY : KORB_ENC_USASCII;   /* rb_str_new(0, 0) / the buffer's */
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++)
        CHECK(korb_file_join_val(c, slots, KORB_SLICE_GET(a, i), buf, sizeof buf, &d, &first, 0, &enc));
    RESULT r = korb_str_new(c, slots, buf, (uint32_t)d);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, enc);
    return r;
}

/* File.dirname(path) → everything before the last '/', or "." if none. */
static RESULT korb_m_file_dirname(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    korb_sword_t level = 1;                            /* optional 2nd arg: strip that many components (nil is a TypeError, as NUM2LONG) */
    if (KORB_SLICE_LEN(a) >= 2) {
        slots[1] = KORB_SLICE_GET(a, 1);               /* rooted across #to_int */
        CHECK(korb_num2long(c, slots + 2, slots[1], &level));
        if (UNLIKELY(level < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative level: %ld", (long)level);
        KORB_PATH_ARG(c, slots, a, 0, pv);             /* re-read: the coercion may have moved it */
    }
    uint32_t n0; const char *p0 = korb_str_cstr_len(pv, &n0);
    char out[8192];
    size_t n = n0 < sizeof out ? n0 : sizeof out - 1;
    memcpy(out, p0, n);                                /* copy off the movable source once */
    const uint32_t enc = KORB_STR_ENC(pv);
    if (n == 0) { n = 1; out[0] = '.'; }                /* "" is "." at any level (CRuby) */
    for (korb_sword_t lv = 0; lv < level; lv++) {
        while (n > 1 && out[n - 1] == '/') n--;        /* strip trailing slashes */
        size_t last = (size_t)-1;
        for (size_t i = 0; i < n; i++) if (out[i] == '/') last = i;
        if (last == (size_t)-1) { n = 1; out[0] = '.'; break; }
        while (last > 0 && out[last - 1] == '/') last--;   /* collapse the separator run */
        if (last == 0) { n = 1; out[0] = '/'; break; }
        n = last;
    }
    size_t off = 0;                                    /* a leading "//..." run collapses to one "/" (CRuby) */
    while (off + 1 < n && out[off] == '/' && out[off + 1] == '/') off++;
    RESULT r = korb_str_new(c, slots, out + off, (uint32_t)(n - off));
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, enc);   /* dirname keeps the path's encoding */
    return r;
}

static RESULT korb_m_file_basename(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
/* File.split(path) → [File.dirname(path), File.basename(path)]. */
static RESULT korb_m_file_split(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    RESULT dr = korb_m_file_dirname(c, slots, self, a);
    if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
    slots[0] = dr.value;                                  /* dirname (rooted across basename's alloc) */
    RESULT br = korb_m_file_basename(c, slots + 1, self, a);
    if (UNLIKELY(br.state != KORB_NORMAL)) return br;
    slots[1] = br.value;
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    korb_ref arr = KORB_REF_AT(&slots[2]);
    CHECK(korb_ary_push_val(c, slots + 3, arr, slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, arr, slots[1]));
    return RESULT_OK(KORB_REF_GET(arr));
}

/* File.basename(path, suffix = nil) → last component, optionally minus a suffix
 * (".*" strips any extension). */
static RESULT korb_m_file_basename(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)",
                          KORB_SLICE_LEN(a));
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    if (KORB_SLICE_LEN(a) >= 2 && !KORB_STRING_P(KORB_SLICE_GET(a, 1))) {   /* the suffix takes #to_str only */
        korb_value sv = KORB_SLICE_GET(a, 1);
        const char *const cls = korb_coerce_name(c, sv);
        slots[0] = sv;
        const RESULT cr = korb_coerce_to_str(c, slots + 1, &slots[0]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", cls);
        KORB_REF_SET(KORB_SLICE_REF(a, 1), slots[0]);
        KORB_PATH_ARG(c, slots, a, 0, pv);              /* re-read: the coercion may have moved it */
    }
    if (KORB_SLICE_LEN(a) >= 2 && KORB_STRING_P(KORB_SLICE_GET(a, 1))) {   /* the suffix: ASCII-compatible, no NUL */
        CHECK(korb_path_enc_check(c, slots, KORB_SLICE_GET(a, 1)));
        const KorbString *const ss = VAL2STR(KORB_SLICE_GET(a, 1));
        if (UNLIKELY(memchr(korb_str_ptr(ss), '\0', ss->len) != NULL))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
        KORB_PATH_ARG(c, slots, a, 0, pv);              /* re-read: the message may have moved it */
    }
    uint32_t n; const char *p = korb_str_cstr_len(pv, &n);
    if (n == 0) return korb_str_new(c, slots, "", 0);   /* basename("") → "" */
    while (n > 1 && p[n - 1] == '/') n--;             /* strip trailing slashes */
    size_t s = 0;
    for (size_t i = 0; i < n; i++) if (p[i] == '/') s = i + 1;
    const char *base = p + s; uint32_t blen = (uint32_t)(n - s);
    if (blen == 0) return korb_str_new(c, slots, "/", 1);
    if (KORB_SLICE_LEN(a) >= 2 && KORB_STRING_P(KORB_SLICE_GET(a, 1))) {
        uint32_t sl; const char *suf = korb_str_cstr_len(KORB_SLICE_GET(a, 1), &sl);
        if (sl == 2 && suf[0] == '.' && suf[1] == '*') {           /* ".*" → drop any extension */
            uint32_t lead = 0;                                     /* leading dots are no extension (CRuby's find_basename) */
            while (lead < blen && base[lead] == '.') lead++;
            for (uint32_t i = blen; i-- > lead; ) if (base[i] == '.') { blen = i; break; }
        } else if (sl > 0 && sl < blen && memcmp(base + blen - sl, suf, sl) == 0 &&
                   korb_str_char_head_p(c->vm, pv, (uint32_t)(s + blen - sl))) {   /* not from inside a character */
            blen -= sl;
        }
    }
    char *out __attribute__((cleanup(korb_file_free_charp))) = malloc(blen + 1);   /* copy off the (movable) source before alloc */
    if (UNLIKELY(!out)) return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
    memcpy(out, base, blen);
    const uint32_t penc = KORB_STR_ENC(pv);
    RESULT r = korb_str_new(c, slots, out, blen);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, penc);   /* basename keeps the path's encoding */
    return r;
}

/* File.extname(path) → ".ext" of the basename, or "" (a leading dot is not one). */
static RESULT korb_m_file_extname(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    uint32_t n; const char *p = korb_str_cstr_len(pv, &n);
    while (n > 1 && p[n - 1] == '/') n--;
    size_t s = 0;
    for (size_t i = 0; i < n; i++) if (p[i] == '/') s = i + 1;
    const char *base = p + s; uint32_t blen = (uint32_t)(n - s);
    size_t st = 0;
    while (st < blen && base[st] == '.') st++;          /* a leading dot run is not an extension */
    size_t dot = (size_t)-1;
    for (size_t i = st; i < blen; i++) if (base[i] == '.') dot = i;
    char *out __attribute__((cleanup(korb_file_free_charp))) = malloc(blen + 1);
    if (UNLIKELY(!out)) return korb_raise_nested(c, slots, "Object", "NoMemoryError", "failed to allocate memory");
    uint32_t el = 0;
    if (dot == (size_t)-1) el = 0;                                /* no dot after the leading run */
    else if (dot == (size_t)blen - 1) { out[0] = '.'; el = 1; }   /* a trailing dot run collapses to "." */
    else { el = (uint32_t)(blen - dot);
           memcpy(out, base + dot, el); }              /* copy off the (movable) source before alloc */
    const uint32_t penc = KORB_STR_ENC(pv);
    RESULT r = korb_str_new(c, slots, out, el);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, penc);   /* extname keeps the path's encoding */
    return r;
}

/* File.fnmatch — Ruby semantics implemented directly (POSIX fnmatch(3) lacks
 * `**` recursion and `{a,b}` FNM_EXTGLOB, and differs on unterminated `[`). */
#define KFNM_NOESCAPE 1
#define KFNM_PATHNAME 2
#define KFNM_DOTMATCH 4
#define KFNM_CASEFOLD 8
#define KFNM_EXTGLOB  16
/* the pattern's encoding: `?`, `[...]` and literals step whole characters (CRuby's rb_enc_mbclen) */
struct kfnm_enc { const struct korb_vm *vm; uint32_t enc; };
static inline uint32_t kfnm_cl(const struct kfnm_enc *const x, const char *const p, const char *const pe) {
    return p < pe ? korb_str_char_bytes(x->vm, x->enc, (const unsigned char *)p, 0, (uint32_t)(pe - p)) : 0;
}
/* byte-sequence order of two characters (UTF-8's is the codepoint order) */
static int kfnm_ccmp(const char *const a, const uint32_t la, const char *const b, const uint32_t lb) {
    const int r = memcmp(a, b, la < lb ? la : lb);
    return r != 0 ? r : (int)la - (int)lb;
}
static bool kfnm_core(const struct kfnm_enc *x, const char *p, const char *pe, const char *s, const char *se, int flags);
/* one segment (or the whole string when !PATHNAME): leading-dot guard + core. */
static bool kfnm_helper(const struct kfnm_enc *x, const char *p, const char *pe, const char *s, const char *se, int flags) {
    if (!(flags & KFNM_DOTMATCH) && s < se && *s == '.') {
        const char *q = p; char pc = 0;                /* pattern must OPEN with a literal '.' */
        if (q < pe) { pc = *q; if (pc == '\\' && !(flags & KFNM_NOESCAPE) && q + 1 < pe) pc = q[1]; }
        if (pc != '.' && q < pe && (*q == '*' || *q == '?' || *q == '[')) return false;
    }
    return kfnm_core(x, p, pe, s, se, flags);
}
static bool kfnm_core(const struct kfnm_enc *x, const char *p, const char *pe, const char *s, const char *se, int flags) {
    const bool noesc = flags & KFNM_NOESCAPE, fold = flags & KFNM_CASEFOLD;
    const char *star_p = NULL, *star_s = NULL;   /* only the last star is retried, so matching stays polynomial */
    for (;;) {
    while (p < pe) {
        char pc = *p;
        if (pc == '\\' && !noesc && p + 1 == pe) break;   /* a lone trailing backslash is dropped (CRuby) */
        if (pc == '*') {
            while (p < pe && *p == '*') p++;           /* collapse runs of '*' */
            if (p == pe) return true;
            star_p = p; star_s = s;
            continue;
        }
        if (pc == '[') {
            if (s >= se) goto fail;
            const char *q = p + 1; bool neg = false;
            if (q < pe && (*q == '!' || *q == '^')) { neg = true; q++; }
            const uint32_t sl = kfnm_cl(x, s, se);
            char sc[8]; memcpy(sc, s, sl < 8 ? sl : 8);
            if (fold && sl == 1) sc[0] = (char)tolower((unsigned char)sc[0]);
            bool matched = false, closed = false, first = true;
            const char *r = q;
            while (r < pe) {
                if (*r == ']' && !first) { closed = true; break; }
                first = false;
                if (*r == '\\' && !noesc && r + 1 < pe) r++;
                const char *const lo = r; const uint32_t ll = kfnm_cl(x, r, pe);
                const char *hi = lo; uint32_t hl = ll;
                r += ll;
                if (r + 1 < pe && r[0] == '-' && r[1] != ']') {
                    r++;
                    if (*r == '\\' && !noesc && r + 1 < pe) r++;
                    hi = r; hl = kfnm_cl(x, r, pe); r += hl;
                }
                char flo[8], fhi[8];
                memcpy(flo, lo, ll < 8 ? ll : 8); memcpy(fhi, hi, hl < 8 ? hl : 8);
                if (fold && ll == 1) flo[0] = (char)tolower((unsigned char)flo[0]);
                if (fold && hl == 1) fhi[0] = (char)tolower((unsigned char)fhi[0]);
                if (kfnm_ccmp(sc, sl, flo, ll) >= 0 && kfnm_ccmp(sc, sl, fhi, hl) <= 0) matched = true;
            }
            if (!closed) goto fail;                 /* unterminated '[' never matches (CRuby) */
            if (matched == neg) goto fail;
            p = r + 1; s += sl; continue;
        }
        if (s >= se) goto fail;
        if (pc == '?') { p += kfnm_cl(x, p, pe); s += kfnm_cl(x, s, se); continue; }
        if (pc == '\\' && !noesc && p + 1 < pe) p++;
        {
            const uint32_t pl = kfnm_cl(x, p, pe), sl = kfnm_cl(x, s, se);
            if (pl == 1 && sl == 1) {
                const char b = fold ? (char)tolower((unsigned char)*s) : *s;
                const char a2 = fold ? (char)tolower((unsigned char)*p) : *p;
                if (a2 != b) goto fail;
            } else if (pl != sl || memcmp(p, s, pl) != 0) goto fail;
            p += pl; s += sl;
        }
    }
    if (s == se) return true;
fail:
    if (!star_p || star_s >= se) return false;
    star_s += kfnm_cl(x, star_s, se); p = star_p; s = star_s;
    }
}
/* PATHNAME: match '/'-separated segments; a "**\/" pattern segment matches zero
 * or more directories. */
static bool kfnm_segs(const struct kfnm_enc *x, const char *p, const char *pe, const char *s, const char *se, int flags) {
    const char *psl = memchr(p, '/', (size_t)(pe - p));
    const char *pend1 = psl ? psl : pe;
    if (pend1 - p == 2 && p[0] == '*' && p[1] == '*' && psl) {   /* "**\/rest" */
        const char *t = s;
        for (;;) {
            if (kfnm_segs(x, psl + 1, pe, t, se, flags)) return true;
            if (!(flags & KFNM_DOTMATCH) && t < se && *t == '.') return false;   /* don't recurse into dot-dirs */
            const char *sl = memchr(t, '/', (size_t)(se - t));
            if (!sl) return false;
            t = sl + 1;
        }
    }
    const char *ssl = memchr(s, '/', (size_t)(se - s));
    const char *send1 = ssl ? ssl : se;
    if (!kfnm_helper(x, p, pend1, s, send1, flags)) return false;
    if (psl && ssl) return kfnm_segs(x, psl + 1, pe, ssl + 1, se, flags);
    return !psl && !ssl;
}
/* FNM_EXTGLOB {a,b} brace alternation (nesting-aware), then match. */
static bool kfnm_match(const struct kfnm_enc *x, const char *p, uint32_t plen, const char *s, uint32_t slen, int flags, int depth) {
    if ((flags & KFNM_EXTGLOB) && depth < 16) {
        const bool noesc = flags & KFNM_NOESCAPE;
        for (uint32_t i = 0; i < plen; i++) {
            if (p[i] == '\\' && !noesc) { i++; continue; }
            if (p[i] != '{') continue;
            int nest = 0; uint32_t close = 0;
            for (uint32_t j = i; j < plen; j++) {
                if (p[j] == '\\' && !noesc) { j++; continue; }
                if (p[j] == '{') nest++;
                else if (p[j] == '}') { nest--; if (nest == 0) { close = j; break; } }
            }
            if (close == 0) break;                     /* unmatched '{' → literal */
            /* try each top-level comma alternative */
            uint32_t alt = i + 1;
            for (uint32_t j = i + 1; j <= close; j++) {
                if (p[j] == '\\' && !noesc) { j++; continue; }
                if (p[j] == '{') { int n2 = 1; while (++j <= close && n2) { if (p[j]=='{') n2++; else if (p[j]=='}') n2--; else if (p[j]=='\\' && !noesc) j++; } j--; continue; }
                if (j == close || p[j] == ',') {
                    char buf[4096];
                    const uint32_t al = j - alt;
                    if (i + al + (plen - close - 1) + 1 < sizeof buf) {
                        memcpy(buf, p, i);
                        memcpy(buf + i, p + alt, al);
                        memcpy(buf + i + al, p + close + 1, plen - close - 1);
                        if (kfnm_match(x, buf, i + al + (plen - close - 1), s, slen, flags, depth + 1)) return true;
                    }
                    alt = j + 1;
                }
            }
            return false;
        }
    }
    if (flags & KFNM_PATHNAME) return kfnm_segs(x, p, p + plen, s, s + slen, flags);
    return kfnm_helper(x, p, p + plen, s, s + slen, flags);
}
static RESULT korb_m_file_fnmatch(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) < 2 || KORB_SLICE_LEN(a) > 3))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2..3)", KORB_SLICE_LEN(a));
    for (int i = 0; i < 2; i++) {                      /* #to_path / #to_str coercion */
        korb_value v = KORB_SLICE_GET(a, i);
        if (KORB_STRING_P(v)) continue;
        if (KORB_OBJECT_P(v)) {
            static const char *const mids[2] = { "to_path", "to_str" };
            for (int m = i == 0 ? 1 : 0; m < 2; m++) {     /* the pattern is StringValue: no #to_path (CRuby) */
                korb_value cv = KORB_SLICE_GET(a, i);   /* re-read: the previous probe may have run Ruby */
                if (korb_responds_to_coerce_p(c, slots, &cv, korb_intern(c->vm, mids[m], (uint32_t)strlen(mids[m])))) {
                    slots[0] = cv;
                    RESULT sr = korb_send_impl(c, slots + 1, korb_intern(c->vm, mids[m], (uint32_t)strlen(mids[m])), 0, 0, NULL, NULL, NULL);
                    if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                    if (KORB_STRING_P(sr.value)) { KORB_REF_SET(KORB_SLICE_REF(a, i), sr.value); break; }
                    if (sr.value != KORB_NIL || m == 1) {   /* #to_str's nil is "gives nil" too (StringValue) */
                        const char *const tn = korb_coerce_name(c, slots[0]);
                        return m == 1 ? korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into String (%s#%s gives %s)", tn, tn, mids[m], korb_coerce_name(c, sr.value))
                                      : korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, sr.value));
                    }
                }
            }
        }
        if (UNLIKELY(!KORB_STRING_P(KORB_SLICE_GET(a, i))))   /* the cell, not `v`: the probes dispatched */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, i)));
    }
    if (UNLIKELY(memchr(korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0))), '\0', VAL2STR(KORB_SLICE_GET(a, 0))->len) != NULL))   /* StringValueCStr */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
    if (UNLIKELY(memchr(korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 1))), '\0', VAL2STR(KORB_SLICE_GET(a, 1))->len) != NULL))   /* FilePathValue */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "path name contains null byte");
    long rf = 0;
    if (KORB_SLICE_LEN(a) >= 3) {                     /* the flags are NUM2INT: #to_int only */
        korb_value fv = KORB_SLICE_GET(a, 2);
        if (!FIXNUM_P(fv)) {
            if (KORB_BIGNUM_P(fv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
            const uint32_t toi = korb_intern_lit(c->vm, "to_int", 6);
            if (!korb_responds_to_coerce_p(c, slots, &fv, toi))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, fv));
            slots[0] = fv;
            const RESULT cr = korb_send_impl(c, slots + 1, toi, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (KORB_BIGNUM_P(cr.value)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
            if (!FIXNUM_P(cr.value))
                return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)",
                                  korb_coerce_name(c, slots[0]), korb_coerce_name(c, slots[0]), korb_coerce_name(c, cr.value));
            fv = cr.value;
        }
        rf = FIX2LONG(fv);
        if (UNLIKELY(rf > INT_MAX || rf < INT_MIN))           /* NUM2INT */
            return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", rf, rf < 0 ? "small" : "big");
    }
    const KorbString *const pat = VAL2STR(KORB_SLICE_GET(a, 0));
    const KorbString *const str = VAL2STR(KORB_SLICE_GET(a, 1));
    char pst[4096], sst[4096];                         /* long operands go to the heap (CRuby has no length cap) */
    char *const pbuf = pat->len < sizeof pst ? pst : malloc(pat->len);
    char *const sbuf = str->len < sizeof sst ? sst : malloc(str->len);
    if (UNLIKELY(pbuf == NULL || sbuf == NULL)) abort();
    memcpy(pbuf, korb_str_ptr(pat), pat->len);
    memcpy(sbuf, korb_str_ptr(str), str->len);
    const struct kfnm_enc x = { c->vm, KORB_STR_ENC(KORB_SLICE_GET(a, 0)) };
    const bool m = kfnm_match(&x, pbuf, pat->len, sbuf, str->len, (int)rf, 0);
    if (pbuf != pst) free(pbuf);
    if (sbuf != sst) free(sbuf);
    return RESULT_OK(m ? KORB_TRUE : KORB_FALSE);
}

typedef struct KorbIORep KorbIORep;
static KorbIORep *korb_io_rep(CTX *c, korb_value self);   /* fwd (io.c) */
/* stat-based File predicates.  The path pointer is used before any allocation,
 * so it stays valid (no moving-GC hazard). */
static RESULT korb_m_file_stat_pred(CTX *c, korb_value *slots, korb_slice a, int kind) {
    korb_value pv = KORB_SLICE_GET(a, 0);
    struct stat st;
    const uint32_t to_io = korb_intern_lit(c->vm, "to_io", 5);
    if (!KORB_STRING_P(pv) && KORB_OBJECT_P(pv) && korb_responds_to(c, pv, to_io)) {
        slots[0] = pv;                                   /* an IO-like: #to_io, then fstat its #fileno */
        const RESULT ir = korb_send_impl(c, slots + 1, to_io, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        if (UNLIKELY(!KORB_OBJECT_P(ir.value) || korb_io_rep(c, ir.value) == NULL))   /* rb_io_check_io: a non-IO answer is its own TypeError */
            return korb_raise_conv_mismatch(c, slots + 1, slots[0], ir.value, "IO", "to_io");
        slots[0] = ir.value;
        const RESULT fr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "fileno", 6), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        if (!FIXNUM_P(fr.value) || fstat((int)FIX2LONG(fr.value), &st) != 0)
            return RESULT_OK(kind == 3 ? KORB_NIL : KORB_FALSE);
    } else {
        KORB_PATH_ARG(c, slots, a, 0, pv);
        uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
        if (stat(path, &st) != 0) return RESULT_OK(kind == 3 ? KORB_NIL : KORB_FALSE);
    }
    switch (kind) {
      case 0: return RESULT_OK(KORB_TRUE);                                  /* exist? */
      case 1: return RESULT_OK(S_ISREG(st.st_mode) ? KORB_TRUE : KORB_FALSE);/* file? */
      case 2: return RESULT_OK(S_ISDIR(st.st_mode) ? KORB_TRUE : KORB_FALSE);/* directory? */
      default: return RESULT_OK(LONG2FIX((korb_sword_t)st.st_size));            /* size */
    }
}
static RESULT korb_m_file_symlink_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
    struct stat st;
    if (lstat(path, &st) != 0) return RESULT_OK(KORB_FALSE);
    return RESULT_OK(S_ISLNK(st.st_mode) ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_file_exist_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)     { (void)self; return korb_m_file_stat_pred(c, slots, a, 0); }
static RESULT korb_m_file_file_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)      { (void)self; return korb_m_file_stat_pred(c, slots, a, 1); }
static RESULT korb_m_file_directory_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_m_file_stat_pred(c, slots, a, 2); }
/* File.size(f) / File.size?(f) — f is a path or anything with #to_io.  #size
 * raises on a missing file; #size? answers nil for missing *and* for empty. */
/* mode: 0 = #size, 1 = #size? */
static RESULT korb_file_size_of(CTX *c, korb_value *slots, korb_slice a, int mode) {
    const bool query = mode != 0;
    const korb_value arg = KORB_SLICE_GET(a, 0);
    struct stat st;
    const uint32_t to_io = korb_intern_lit(c->vm, "to_io", 5);
    if (!KORB_STRING_P(arg) && KORB_OBJECT_P(arg) && korb_responds_to(c, arg, to_io)) {
        slots[0] = arg;
        RESULT ir = korb_send_impl(c, slots + 1, to_io, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        if (UNLIKELY(!KORB_OBJECT_P(ir.value) || korb_io_rep(c, ir.value) == NULL))   /* rb_io_check_io: a non-IO answer is its own TypeError */
            return korb_raise_conv_mismatch(c, slots + 1, slots[0], ir.value, "IO", "to_io");
        slots[0] = ir.value;
        RESULT fr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "fileno", 6), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        if (!FIXNUM_P(fr.value) || fstat((int)FIX2LONG(fr.value), &st) != 0)
            return korb_raise_errno(c, slots, errno, "fstat", "");
    } else {
        korb_value pv;
        KORB_PATH_ARG(c, slots, a, 0, pv);
        uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
        if (plen == 0 || stat(path, &st) != 0) {
            if (query) return RESULT_OK(KORB_NIL);
            return korb_raise_errno(c, slots, plen == 0 ? ENOENT : errno, "rb_file_s_size", path);
        }
    }
    if (query && st.st_size == 0) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX((korb_sword_t)st.st_size));
}
static RESULT korb_m_file_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a)        { (void)self; return korb_file_size_of(c, slots, a, 0); }
static RESULT korb_m_file_size_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a)      { (void)self; return korb_file_size_of(c, slots, a, 1); }
/* File.readable?/writable?/executable?(path) → access(2) with R_OK/W_OK/X_OK. */
static RESULT korb_m_file_access(CTX *c, korb_value *slots, korb_slice a, int amode) {
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
    return RESULT_OK(access(path, amode) == 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_file_readable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { (void)self; return korb_m_file_access(c, slots, a, R_OK); }
static RESULT korb_m_file_writable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { (void)self; return korb_m_file_access(c, slots, a, W_OK); }
static RESULT korb_m_file_executable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_m_file_access(c, slots, a, X_OK); }
/* File.chown / File.lchown(owner, group, *paths) — nil/-1 for "leave unchanged". */
static RESULT korb_file_chown_impl(CTX *c, korb_value *slots, korb_slice a, const bool follow) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 2, UINT32_MAX);   /* owner, group, *files */
    long idv[2];
    for (int k = 0; k < 2; k++) {                        /* nil → -1 (unchanged); else NUM2UIDT: #to_int, RangeError past a long */
        if (KORB_SLICE_GET(a, k) == KORB_NIL) { idv[k] = -1; continue; }
        if (KORB_FLOAT_P(KORB_SLICE_GET(a, k))) {           /* NUM2LONG truncates a Float */
            const double d = korb_float_val(KORB_SLICE_GET(a, k));
            if (UNLIKELY(!(fabs(d) < 9.2e18))) return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", isnan(d) ? "NaN" : d < 0 ? "-Inf" : "Inf");
            idv[k] = (long)d; continue;
        }
        slots[0] = KORB_SLICE_GET(a, k);
        CHECK(korb_coerce_to_int_pub(c, slots + 1, &slots[0]));
        if (UNLIKELY(KORB_BIGNUM_P(slots[0]))) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'unsigned long'");
        if (UNLIKELY(!FIXNUM_P(slots[0]))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, KORB_SLICE_GET(a, k)));
        idv[k] = FIX2LONG(slots[0]);
    }
    const uid_t uid = (uid_t)idv[0];
    const gid_t gid = (gid_t)idv[1];
    uint32_t n = 0;
    for (uint32_t i = 2; i < KORB_SLICE_LEN(a); i++) {
        korb_value pv;
        KORB_PATH_ARG(c, slots, a, i, pv);
        char pb[4096]; uint32_t plen; const char *const path = korb_str_cstr_len(pv, &plen);
        if (plen >= sizeof pb) plen = sizeof pb - 1;
        memcpy(pb, path, plen); pb[plen] = '\0';                   /* the raise below can move the source */
        if ((follow ? chown(pb, uid, gid) : lchown(pb, uid, gid)) != 0)
            return korb_raise_errno(c, slots, errno, "apply2files", pb);
        n++;
    }
    return RESULT_OK(LONG2FIX(n));
}
static RESULT korb_m_file_chown(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)self; return korb_file_chown_impl(c, slots, a, true); }
static RESULT korb_m_file_lchown(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_file_chown_impl(c, slots, a, false); }

/* __file_utime(atime, mtime, follow, *paths) — File.utime / File.lutime.
 * Times arrive as [sec, nsec] (a Time) or epoch Floats (nil → now). */
static RESULT korb_m_file_utime(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    struct timespec ts[2];
    for (int i = 0; i < 2; i++) {
        const korb_value tv = KORB_SLICE_GET(a, i);
        double d;
        if (tv == KORB_NIL) { ts[i].tv_nsec = UTIME_NOW; ts[i].tv_sec = 0; }
        else if (KORB_ARRAY_P(tv) && VAL2ARY(tv)->len == 2 && FIXNUM_P(korb_ary_ptr(VAL2ARY(tv))[0]) && FIXNUM_P(korb_ary_ptr(VAL2ARY(tv))[1])) {
            ts[i].tv_sec = (time_t)FIX2LONG(korb_ary_ptr(VAL2ARY(tv))[0]);   /* a Time's exact [sec, nsec] (prelude __utime_t) */
            ts[i].tv_nsec = (long)FIX2LONG(korb_ary_ptr(VAL2ARY(tv))[1]);
        }
        else if (KORB_BIGNUM_P(tv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        else if (korb_num_to_d(tv, &d) && !isfinite(d)) return korb_raise(c, slots, KORB_E_RANGE, 0, "%s out of Time range", isnan(d) ? "NaN" : d < 0 ? "-Inf" : "Inf");
        else if (korb_num_to_d(tv, &d)) { ts[i].tv_sec = (time_t)d; ts[i].tv_nsec = (long)((d - (double)(time_t)d) * 1e9); }
        else return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into time", korb_coerce_name(c, tv));
    }
    const bool follow = KORB_TRUTHY(KORB_SLICE_GET(a, 2));
    uint32_t n = 0;
    for (uint32_t i = 3; i < KORB_SLICE_LEN(a); i++) {
        korb_value pv;
        KORB_PATH_ARG(c, slots, a, i, pv);
        uint32_t plen; const char *const path = korb_str_cstr_len(pv, &plen);
        if (utimensat(AT_FDCWD, path, ts, follow ? 0 : AT_SYMLINK_NOFOLLOW) != 0)
            return korb_raise_errno(c, slots, errno, "apply2files", path);
        n++;
    }
    return RESULT_OK(LONG2FIX(n));
}

/* File.mkfifo(path, mode = 0666) */
static RESULT korb_m_file_mkfifo(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    uint32_t plen; const char *const path = korb_str_cstr_len(pv, &plen);
    const mode_t m = (KORB_SLICE_LEN(a) >= 2 && FIXNUM_P(KORB_SLICE_GET(a, 1)))
                       ? (mode_t)FIX2LONG(KORB_SLICE_GET(a, 1)) : 0666;
    if (mkfifo(path, m) != 0) return korb_raise_errno(c, slots, errno, "rb_file_s_mkfifo", path);
    return RESULT_OK(LONG2FIX(0));
}

/* __file_mode_bits(path, follow) → [mode, uid, gid] or nil (for the
 * world_readable?/world_writable? family, which reports the permission bits). */
static RESULT korb_m_file_mode_bits(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    uint32_t plen; const char *const path = korb_str_cstr_len(pv, &plen);
    struct stat st;
    const bool follow = KORB_SLICE_LEN(a) < 2 || KORB_TRUTHY(KORB_SLICE_GET(a, 1));
    if ((follow ? stat(path, &st) : lstat(path, &st)) != 0) return RESULT_OK(KORB_NIL);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 3));
    korb_ref ar = KORB_REF_AT(&slots[0]);
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX((korb_sword_t)st.st_mode)));
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX((korb_sword_t)st.st_uid)));
    CHECK(korb_ary_push_val(c, slots + 1, ar, LONG2FIX((korb_sword_t)st.st_gid)));
    return RESULT_OK(KORB_REF_GET(ar));
}

/* File.chmod(mode, *paths) → chmod each; returns the number of files. */
/* A mode argument as NUM2UINT / NUM2MODET reads it: #to_int (a Float truncates), then the 32-bit range. */
static RESULT korb_file_mode_arg(CTX *c, korb_value *slots, korb_value v, mode_t *out) {
    unsigned int u;
    CHECK(korb_num2uint(c, slots, v, &u));
    *out = (mode_t)u;
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_file_chmod_impl(CTX *c, korb_value *slots, korb_slice a, const bool follow) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    mode_t m = 0;
    CHECK(korb_file_mode_arg(c, slots, KORB_SLICE_GET(a, 0), &m));
    uint32_t n = 0;
    for (uint32_t i = 1; i < KORB_SLICE_LEN(a); i++) {
        korb_value pv = KORB_SLICE_GET(a, i);
        CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;   /* #to_path / #to_str */
        char pb[4096]; uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
        if (plen >= sizeof pb) plen = sizeof pb - 1;
        memcpy(pb, path, plen); pb[plen] = '\0';                   /* the raise below can move the source */
        /* lchmod: Linux has none; fchmodat(NOFOLLOW) is ENOTSUP on a symlink, as in CRuby */
        if ((follow ? chmod(pb, m) : fchmodat(AT_FDCWD, pb, m, AT_SYMLINK_NOFOLLOW)) != 0)
            return korb_raise_errno(c, slots, errno, "apply2files", pb);
        n++;
    }
    return RESULT_OK(LONG2FIX(n));
}
static RESULT korb_m_file_chmod(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)self; return korb_file_chmod_impl(c, slots, a, true); }
static RESULT korb_m_file_lchmod(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_file_chmod_impl(c, slots, a, false); }
/* File.umask([mask]) → sets and/or returns the process file-creation mask. */
static RESULT korb_m_file_umask(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)",
                          KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) >= 1) {                              /* NUM2MODET = NUM2UINT: #to_int, then the 32-bit range (the kernel keeps 0777) */
        unsigned int m;
        CHECK(korb_num2uint(c, slots, KORB_SLICE_GET(a, 0), &m));
        return RESULT_OK(LONG2FIX((korb_sword_t)umask((mode_t)m)));
    }
    const mode_t cur = umask(0); umask(cur);                  /* read current without changing it */
    return RESULT_OK(LONG2FIX((korb_sword_t)cur));
}

/* ---- one-shot descriptor I/O ---------------------------------------------
 * These slurp or spill a whole file in one call and close it again.  They use
 * read(2)/write(2) directly for the same reason the stream layer does: a FILE*
 * would reintroduce a buffer the interpreter does not control. */

/* Read `fd` to EOF into a malloc'd, NUL-terminated buffer (caller frees). */
static char *korb_fd_slurp(int fd, size_t *out_len) {
    char *buf = NULL; size_t cap = 0, len = 0;
    for (;;) {
        if (len + 65536 + 1 > cap) {
            cap = cap ? cap * 2 : 131072;
            char *const nb = realloc(buf, cap);
            if (!nb) { free(buf); *out_len = 0; return NULL; }
            buf = nb;
        }
        const ssize_t got = read(fd, buf + len, cap - len - 1);
        /* a real read(2) failure is an exception, not EOF: reading a DIRECTORY
         * fails with EISDIR after open(2) succeeds, and swallowing it made
         * File.readlines(dir) answer [] instead of raising. */
        if (got < 0) { if (errno == EINTR) continue; free(buf); *out_len = 0; return NULL; }
        if (got == 0) break;
        len += (size_t)got;
    }
    if (!buf) { buf = malloc(1); if (!buf) { *out_len = 0; return NULL; } }
    buf[len] = '\0';
    *out_len = len;
    return buf;
}

/* Read exactly up to `want` bytes into `dst`; returns the count transferred. */
static size_t korb_fd_read_n(int fd, char *dst, size_t want) {
    size_t got = 0;
    while (got < want) {
        const ssize_t n = read(fd, dst + got, want - got);
        if (n < 0) { if (errno == EINTR) continue; break; }
        if (n == 0) break;
        got += (size_t)n;
    }
    return got;
}

/* Write all n bytes, retrying short writes; returns the count written. */
static size_t korb_fd_write_all(int fd, const char *p, size_t n) {
    size_t off = 0;
    while (off < n) {
        const ssize_t w = write(fd, p + off, n - off);
        if (w < 0) { if (errno == EINTR) continue; break; }
        off += (size_t)w;
    }
    return off;
}

/* ---- open options for the IO class methods -------------------------------
 *
 * IO.read / IO.write and friends open the file themselves, so they take the
 * options `open` would: `mode:`, `encoding:` / `external_encoding:`, and
 * `open_args:` (an Array of literal arguments to `open`, which supersedes every
 * other option).  An `open_args:` without a mode leaves the default "r" in
 * place — that is exactly why `IO.write(f, s, open_args: [{…}])` is an IOError. */
static const char *korb_io_bom_at(const char *p, uint32_t n, uint32_t *blen);   /* fwd (builtins/io.c) */
/* Encoding.default_external is ASCII-incompatible (rare): an unset external encoding then needs binmode when reading (validate_enc_binmode) */
#define KORB_DEFEXT_INCOMPAT(c) UNLIKELY((c)->vm->enc_external != KORB_ENC_UTF8 && !korb_enc_ascii_compat_idx((c)->vm, (c)->vm->enc_external))
struct korb_open_args { char mode[32]; int enc; int enc2; bool intnone; bool bom; int8_t univ; bool text; bool bin; int8_t wnl; int iflags; int mflags; bool mset; int xflags; bool xset; };   /* mflags / xflags: `mode:` Integer / `flags:` (-1 = none), used by IO.write */   /* iflags: an Integer open_args mode (-1 = none) */   /* wnl: write decorator 0 / 1 crlf / 2 cr / 3 lf */
static RESULT korb_io_apply_newline(CTX *c, korb_value *slots, korb_value v, int nl);   /* fwd (builtins/io.c) */   /* enc2: internal (transcode target); bom: a "BOM|enc" mode prefix; univ: -1 unset / newline option says 0|1; text: textmode: true */

/* Universal newline in place: \r\n and \r become \n.  *nl_skip carries a trailing
 * \r into the next chunk, whose leading \n it then drops.  Returns the new length. */
static uint32_t korb_univ_nl_inplace(char *restrict p, const uint32_t n, uint8_t *restrict nl_skip) {
    uint32_t i = 0, o = 0;
    if (*nl_skip && n > 0 && p[0] == '\n') i = 1;
    *nl_skip = 0;
    for (; i < n; i++) {
        const char ch = p[i];
        if (ch == '\r') {
            p[o++] = '\n';
            if (i + 1 < n) { if (p[i + 1] == '\n') i++; }
            else *nl_skip = 1;
        }
        else p[o++] = ch;
    }
    return o;
}
/* universal newline on read: an explicit newline option decides, else "t" in the mode / textmode: true */
static bool korb_open_univ(const struct korb_open_args *const o) {
    if (o->univ >= 0) return o->univ != 0;
    bool t = o->text, b = false;
    for (const char *p = o->mode; *p && *p != ':'; p++) { t |= *p == 't'; b |= *p == 'b'; }
    return t && !b;
}

/* the encoding name of an `encoding:` value (an Encoding or a String) */
static RESULT korb_open_enc_name(CTX *c, korb_value *slots, korb_value v, char *out, size_t cap) {
    out[0] = '\0';
    if (KORB_STRING_P(v)) { snprintf(out, cap, "%.*s", (int)VAL2STR(v)->len, korb_str_ptr(VAL2STR(v))); return RESULT_OK(KORB_NIL); }
    if (v == KORB_NIL) return RESULT_OK(KORB_NIL);
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);   /* rb_to_encoding: an Encoding, or a String via #to_str */
    if (KORB_OBJECT_P(v) && korb_responds_to_coerce_p(c, slots, &v, to_str)) {
        slots[0] = v;
        const RESULT r = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (!KORB_STRING_P(r.value)) return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "String", "to_str");
        snprintf(out, cap, "%.*s", (int)VAL2STR(r.value)->len, korb_str_ptr(VAL2STR(r.value)));
        return RESULT_OK(KORB_NIL);
    }
    const korb_value nm = KORB_OBJECT_P(v) ? korb_ivar_get(c, v, ID2SYM(korb_intern_lit(c->vm, "@name", 5))) : KORB_NIL;   /* an Encoding */
    if (!KORB_STRING_P(nm)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, v));
    snprintf(out, cap, "%.*s", (int)VAL2STR(nm)->len, korb_str_ptr(VAL2STR(nm)));
    return RESULT_OK(KORB_NIL);
}

/* mode / encoding out of one options Hash (also used for an open_args element) */
static RESULT korb_open_bom_warn(CTX *c, korb_value *slots, const char *ename, const korb_value *link);   /* fwd */
static RESULT korb_io_check_bt_opts(CTX *c, korb_value *slots, const char *mode, korb_value opts);   /* fwd */
/* an encoding name in open options: an unknown one only warns and is ignored (-1), like rb_io_extract_modeenc */
static RESULT korb_open_enc_idx(CTX *c, korb_value *slots, const char *const name, const korb_value *const link, int *const out) {
    *out = -1;
    if (korb_enc_index_known(c->vm, name) != UINT32_MAX) { *out = (int)korb_enc_index_for_name(c->vm, name); return RESULT_OK(KORB_NIL); }
    bool known = false;
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
    const RESULT nr = korb_str_new(c, slots + 1, name, (uint32_t)strlen(name));
    if (nr.state == KORB_NORMAL) {
        slots[1] = nr.value;
        const RESULT fr = korb_send(c, slots + 2, korb_intern_lit(c->vm, "__find_or_nil", 13), 0, 1);
        known = fr.state == KORB_NORMAL && fr.value != KORB_NIL;
    }
    if (known) { *out = (int)korb_enc_index_for_name(c->vm, name); return RESULT_OK(KORB_NIL); }
    return korb_warn_caller_r(c, slots, link, "Unsupported encoding %.200s ignored", name);
}

static RESULT korb_io_mode_coerce(CTX *c, korb_value *slots, korb_value *mv, char *mode, size_t cap);   /* fwd (io.c) */
/* an Integer mode / flags goes through a C int (NUM2INT) */
static RESULT korb_mode_int_check(CTX *c, korb_value *slots, const korb_value v) {
    korb_sword_t n;
    if (UNLIKELY(korb_big_over_long(v))) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (korb_to_index(v, &n) && UNLIKELY(n > INT_MAX || n < INT_MIN))
        return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", (long)n, n < 0 ? "small" : "big");
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_open_args_hash(CTX *c, korb_value *slots, korb_value h, struct korb_open_args *o, const korb_value *link) {
    slots[0] = h;                                      /* park: an encoding's #to_s and the BOM warning may GC */
    const KorbHash *hh = VAL2HASH(h);
    bool mode_has_enc = false;
    {   /* newline: wins over the *_newline: flags; nil means not given (CRuby) */
        const int32_t nx = korb_hash_find(hh, ID2SYM(korb_intern_lit(c->vm, "newline", 7)));
        const korb_value nv = nx >= 0 ? korb_hash_pairs(hh)[2 * nx + 1] : KORB_NIL;
        if (nv != KORB_NIL) {
            o->univ = (nv == ID2SYM(korb_intern_lit(c->vm, "universal", 9))) ? 1 : 0;
            o->wnl = nv == ID2SYM(korb_intern_lit(c->vm, "crlf", 4)) ? 1 : nv == ID2SYM(korb_intern_lit(c->vm, "cr", 2)) ? 2
                   : nv == ID2SYM(korb_intern_lit(c->vm, "lf", 2)) ? 3 : 0;
        }
        else {
            static const char *const nk[] = { "universal_newline", "crlf_newline", "cr_newline", "lf_newline" };
            for (size_t i = 0; i < 4; i++) {
                const int32_t kx = korb_hash_find(hh, ID2SYM(korb_intern(c->vm, nk[i], (uint32_t)strlen(nk[i]))));
                if (kx < 0 || korb_hash_pairs(hh)[2 * kx + 1] == KORB_NIL) continue;
                if (o->univ < 0) o->univ = 0;
                if (!KORB_TRUTHY(korb_hash_pairs(hh)[2 * kx + 1])) continue;
                if (i == 0) o->univ = 1;
                else if (o->wnl == 0) o->wnl = (int8_t)i;   /* crlf 1, cr 2, lf 3 */
            }
        }
        const int32_t tx = korb_hash_find(hh, ID2SYM(korb_intern_lit(c->vm, "textmode", 8)));
        if (tx >= 0 && KORB_TRUTHY(korb_hash_pairs(hh)[2 * tx + 1])) o->text = true;
        const int32_t bx = korb_hash_find(hh, ID2SYM(korb_intern_lit(c->vm, "binmode", 7)));
        if (bx >= 0 && KORB_TRUTHY(korb_hash_pairs(hh)[2 * bx + 1])) o->bin = true;
    }
    int32_t ix = korb_hash_find(hh, ID2SYM(korb_intern_lit(c->vm, "mode", 4)));
    if (ix >= 0) {
        const korb_value mv = korb_hash_pairs(hh)[2 * ix + 1];
        if (KORB_STRING_P(mv)) {
            snprintf(o->mode, sizeof o->mode, "%.*s", (int)VAL2STR(mv)->len, korb_str_ptr(VAL2STR(mv)));
            mode_has_enc = strchr(o->mode, ':') != NULL;
        }
        else if (FIXNUM_P(mv)) {
            CHECK(korb_mode_int_check(c, slots + 1, mv));
            o->mflags = (int)FIX2LONG(mv); o->mset = true;
            snprintf(o->mode, sizeof o->mode, "%s", (o->mflags & O_APPEND) ? "a" : (o->mflags & 3) == O_WRONLY ? "w" : (o->mflags & 3) == O_RDWR ? "r+" : "r");
        }
        else if (UNLIKELY(mv != KORB_NIL)) {                /* #to_str, then #to_int (rb_io_extract_modeenc); a Bignum is RangeError */
            korb_value mv2 = mv;
            CHECK(korb_io_mode_coerce(c, slots + 1, &mv2, o->mode, sizeof o->mode));
            hh = VAL2HASH(slots[0]);                        /* #to_str / #to_int ran Ruby */
            if (FIXNUM_P(mv2)) { o->mflags = (int)FIX2LONG(mv2); o->mset = true; }
            else mode_has_enc = strchr(o->mode, ':') != NULL;
        }
    }
    CHECK(korb_io_check_bt_opts(c, slots + 1, o->mode, slots[0]));   /* h is stale once #to_str / #to_int ran */
    {
        const int32_t fx = korb_hash_find(hh, ID2SYM(korb_intern_lit(c->vm, "flags", 5)));
        if (fx >= 0 && (FIXNUM_P(korb_hash_pairs(hh)[2 * fx + 1]) || KORB_BIGNUM_P(korb_hash_pairs(hh)[2 * fx + 1]))) {
            CHECK(korb_mode_int_check(c, slots + 1, korb_hash_pairs(hh)[2 * fx + 1]));
            o->xflags = (int)FIX2LONG(korb_hash_pairs(hh)[2 * fx + 1]); o->xset = true;
        }
    }
    static const struct { const char *nm; uint32_t len; } ek[] = {
        { "encoding", 8 }, { "external_encoding", 17 }, { "internal_encoding", 17 } };
    for (size_t i = 0; i < 3; i++) {
        ix = korb_hash_find(VAL2HASH(slots[0]), ID2SYM(korb_intern(c->vm, ek[i].nm, ek[i].len)));
        if (ix < 0) continue;
        if (mode_has_enc)                              /* "w:UTF-16BE" plus encoding: (CRuby) */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "encoding specified twice");
        char nm[64];
        CHECK(korb_open_enc_name(c, slots + 1, korb_hash_pairs(VAL2HASH(slots[0]))[2 * ix + 1], nm, sizeof nm));
        if (!nm[0]) continue;
        if (i == 2) { CHECK(korb_open_enc_idx(c, slots + 1, nm, link, &o->enc2)); continue; }   /* internal_encoding: */
        /* `encoding: "EUC-JP:UTF-8"` names BOTH sides — the read is tagged with
         * the first and transcoded into the second (CRuby rb_io_ext_int_to_encs). */
        char *en = nm;
        if (i == 0 && strncasecmp(en, "BOM|", 4) == 0) { en += 4; o->bom = strncasecmp(en, "utf-", 4) == 0; CHECK(korb_open_bom_warn(c, slots + 1, en, link)); }   /* encoding: "BOM|UTF-8" as in a mode string */
        char *const colon = strchr(en, ':');
        if (colon) { *colon = '\0'; if (strcmp(colon + 1, "-") == 0) o->intnone = true; else if (colon[1]) CHECK(korb_open_enc_idx(c, slots + 1, colon + 1, link, &o->enc2)); }
        CHECK(korb_open_enc_idx(c, slots + 1, en, link, &o->enc));
    }
    return RESULT_OK(KORB_NIL);
}

/* CRuby refuses a binmode/textmode that is stated both in the mode string and in
 * the options, and refuses stating both kinds at once.  `mode` may be NULL. */
static RESULT
korb_io_check_bt_opts(CTX *c, korb_value *slots, const char *mode, korb_value opts) {
    if (!KORB_HASH_P(opts)) return RESULT_OK(KORB_NIL);
    const int32_t bi = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(c->vm, "binmode", 7)));
    const int32_t ti = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(c->vm, "textmode", 8)));
    if (bi < 0 && ti < 0) return RESULT_OK(KORB_NIL);
    bool fb = false, ft = false;
    for (const char *p = mode; p && *p && *p != ':'; p++) {
        if (*p == 'b') fb = true;
        else if (*p == 't') ft = true;
    }
    /* rb_io_extract_modeenc: textmode: first, then binmode:; a nil value is "not given" */
    const korb_value tv = ti >= 0 ? korb_hash_pairs(VAL2HASH(opts))[2 * ti + 1] : KORB_NIL;
    if (tv != KORB_NIL) {
        if (ft) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "textmode specified twice");
        if (fb) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "both textmode and binmode specified");
        if (KORB_TRUTHY(tv)) ft = true;
    }
    const korb_value bv = bi >= 0 ? korb_hash_pairs(VAL2HASH(opts))[2 * bi + 1] : KORB_NIL;
    if (bv != KORB_NIL) {
        if (fb) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "binmode specified twice");
        if (ft) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "both textmode and binmode specified");
    }
    return RESULT_OK(KORB_NIL);
}

/* parse_mode_enc's warnings for a "BOM|" prefix: only a UTF encoding has a BOM to look for */
static RESULT korb_open_bom_warn(CTX *c, korb_value *slots, const char *const ename, const korb_value *const link) {
    if (strncasecmp(ename, "utf-", 4) != 0) return korb_warn_caller_r(c, slots, link, "BOM with non-UTF encoding %s is nonsense", ename);
    else {
        const char *const colon = strchr(ename, ':');
        const size_t n = colon ? (size_t)(colon - ename) : strlen(ename);
        bool known = false;
        if (n < 64) {                                    /* ENCODING_MAXNAMELEN */
            slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
            const RESULT nr = korb_str_new(c, slots + 1, ename, (uint32_t)n);
            if (nr.state == KORB_NORMAL) {
                slots[1] = nr.value;
                const RESULT fr = korb_send(c, slots + 2, korb_intern_lit(c->vm, "__find_or_nil", 13), 0, 1);
                known = fr.state == KORB_NORMAL && fr.value != KORB_NIL;
            }
        }
        if (!known) return korb_warn_caller_r(c, slots, link, "Unsupported encoding %.*s ignored", (int)(n > 200 ? 200 : n), ename);
    }
    return RESULT_OK(KORB_NIL);
}

static RESULT
korb_io_open_args(CTX *c, korb_value *slots, korb_value opts, const char *defmode, struct korb_open_args *o, const korb_value *link) {
    snprintf(o->mode, sizeof o->mode, "%s", defmode);
    o->enc = -1;
    o->enc2 = -1;
    o->intnone = false;
    o->bom = false;
    o->univ = -1;
    o->text = false;
    o->bin = false;
    o->wnl = 0;
    o->iflags = -1;
    o->mflags = -1; o->mset = false;
    o->xflags = -1; o->xset = false;
    if (!KORB_HASH_P(opts)) {
        if (KORB_DEFEXT_INCOMPAT(c) && defmode[0] == 'r' && strchr(defmode, 'b') == NULL && strchr(defmode, '+') == NULL)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "ASCII incompatible encoding needs binmode");
        return RESULT_OK(KORB_NIL);
    }
    const int32_t ox = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(c->vm, "open_args", 9)));
    if (ox >= 0 && KORB_ARRAY_P(korb_hash_pairs(VAL2HASH(opts))[2 * ox + 1])) {
        slots[0] = korb_hash_pairs(VAL2HASH(opts))[2 * ox + 1];   /* park: the Hash walk dispatches */
        snprintf(o->mode, sizeof o->mode, "r");                          /* `open`'s own default */
        const uint32_t n = VAL2ARY(slots[0])->len;
        for (uint32_t i = 0; i < n; i++) {
            const korb_value el = korb_ary_ptr(VAL2ARY(slots[0]))[i];
            if (KORB_STRING_P(el)) snprintf(o->mode, sizeof o->mode, "%.*s", (int)VAL2STR(el)->len, korb_str_ptr(VAL2STR(el)));
            else if (FIXNUM_P(el)) {
                o->iflags = (int)FIX2LONG(el);
                snprintf(o->mode, sizeof o->mode, "%s", (o->iflags & 3) == O_WRONLY ? "w" : (o->iflags & 3) == O_RDWR ? "r+" : "r");
            }
            else if (KORB_HASH_P(el)) CHECK(korb_open_args_hash(c, slots + 1, el, o, link));
        }
    } else {
        CHECK(korb_open_args_hash(c, slots, opts, o, link));
    }
    /* a "r:UTF-8" style mode carries the external encoding; a "BOM|" prefix on it
     * asks that a byte-order mark decide (and be stripped) instead */
    char *const colon = strchr(o->mode, ':');
    if (colon) {
        *colon = '\0';
        char *ename = colon + 1;
        if (strncasecmp(ename, "BOM|", 4) == 0) { ename += 4; o->bom = strncasecmp(ename, "utf-", 4) == 0; CHECK(korb_open_bom_warn(c, slots, ename, link)); }
        char *const colon2 = strchr(ename, ':');       /* "r:ext:int" — the second names the internal one */
        if (colon2) { *colon2 = '\0'; if (strcmp(colon2 + 1, "-") == 0) o->intnone = true; else if (colon2[1]) CHECK(korb_open_enc_idx(c, slots, colon2 + 1, link, &o->enc2)); }   /* "-": no internal encoding, not the default one */
        if (*ename) CHECK(korb_open_enc_idx(c, slots, ename, link, &o->enc));
    }
    if (o->enc == (int)KORB_ENC_BINARY) o->enc2 = -1;   /* no transcoding from binary (rb_io_ext_int_to_encs) */
    /* CRuby's validate_enc_binmode (a "BOM|" prefix does not exempt it) */
    if (UNLIKELY((o->enc >= 0 ? !korb_enc_ascii_compat_idx(c->vm, (uint32_t)o->enc) : KORB_DEFEXT_INCOMPAT(c)) &&
                 o->enc2 < 0 && !o->bin && strchr(o->mode, 'b') == NULL &&
                 (o->mode[0] == 'r' || strchr(o->mode, '+') != NULL)))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "ASCII incompatible encoding needs binmode");
    return RESULT_OK(KORB_NIL);
}

static bool korb_mode_readable(const char *m) { return m[0] == 'r' || strchr(m, '+') != NULL; }
static bool korb_mode_writable(const char *m) { return m[0] == 'w' || m[0] == 'a' || strchr(m, '+') != NULL; }

/* One optional Integer argument (length / offset), with #to_int coercion. */
static RESULT korb_io_int_arg(CTX *c, korb_value *slots, korb_value v, bool *given, korb_sword_t *out) {
    *given = false;
    if (v == KORB_NIL) return RESULT_OK(KORB_NIL);
    CHECK(korb_num2long(c, slots, v, out));   /* #to_int, Rational, Bignum / Float RangeError, CRuby's messages */
    *given = true;
    return RESULT_OK(KORB_NIL);
}

/* IO.read(path[, length[, offset]], **opts) → the file (or a slice) as a String. */
static RESULT korb_io_len_huge(CTX *c, korb_value *slots, const korb_sword_t want, const korb_value buf);   /* builtins/io.c */
static bool korb_io_mode_to_flags(const char *mode, int *out);   /* builtins/io.c */
/* positional argument count: a trailing keyword Hash is not one (rb_scan_args "...:") */
static uint32_t korb_file_pos_argc(const korb_slice a) {
    uint32_t n = KORB_SLICE_LEN(a);
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, n - 1))) n--;
    return n;
}
/* readers given an Integer mode: / flags: open with exactly those flags first (CRuby), so ENOTDIR etc. surface */
static RESULT korb_read_int_flags_probe(CTX *c, korb_value *slots, const struct korb_open_args *const oa, const char *const path) {
    if (LIKELY(!oa->mset && !oa->xset)) return RESULT_OK(KORB_NIL);
    const int fl = (oa->mset ? oa->mflags : O_RDONLY) | (oa->xset ? oa->xflags : 0);
    const int pfd = open(path, fl | O_CLOEXEC, 0666);
    if (pfd < 0) return korb_raise_errno(c, slots, errno, "rb_sysopen", path);
    close(pfd);
    if ((fl & O_ACCMODE) == O_WRONLY || (fl & O_ACCMODE) == O_ACCMODE) return korb_raise(c, slots, KORB_E_IOERROR, 0, "not opened for reading");
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_file_read_impl(CTX *c, korb_value *slots, korb_slice a, const char *defmode) {   /* defmode "rb" for binread: binary needs no binmode check */
    KORB_ARGC_CHECK(c, slots, korb_file_pos_argc(a), 1, 4);
    uint32_t na = KORB_SLICE_LEN(a);
    korb_value opts = KORB_NIL;
    if (na >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, na - 1)))
        { opts = KORB_SLICE_GET(a, na - 1); na--; }   /* keyword options, not a positional */
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    slots[0] = pv;                                     /* park: the option walk dispatches */
    struct korb_open_args oa;
    if (opts != KORB_NIL) opts = KORB_SLICE_GET(a, na);   /* the path's #to_path / #to_str may GC */
    CHECK(korb_io_open_args(c, slots + 1, opts, defmode, &oa, a.p + KORB_FLINK_OFF));
    if (UNLIKELY(oa.mset || oa.xset)) {
        uint32_t ql; const char *const qp = korb_str_cstr_len(slots[0], &ql);
        CHECK(korb_read_int_flags_probe(c, slots + 1, &oa, qp));
    }
    if (UNLIKELY(!korb_mode_readable(oa.mode))) {      /* CRuby opens first: "w" truncates, then the read fails */
        int fl;
        if (korb_io_mode_to_flags(oa.mode, &fl)) {
            uint32_t wl; const char *const wp = korb_str_cstr_len(slots[0], &wl);
            const int wfd = open(wp, fl | O_CLOEXEC, 0666);
            if (wfd < 0) return korb_raise_errno(c, slots + 1, errno, "rb_sysopen", wp);
            close(wfd);
        }
        return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "not opened for reading");
    }
    bool has_len = false, has_off = false;
    korb_sword_t want = 0, off = 0;
    if (na >= 2) CHECK(korb_io_int_arg(c, slots + 1, KORB_SLICE_GET(a, 1), &has_len, &want));
    if (na >= 3) CHECK(korb_io_int_arg(c, slots + 1, KORB_SLICE_GET(a, 2), &has_off, &off));
    if (UNLIKELY(has_off && off < 0))
        return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "negative offset %ld given", (long)off);
    if (UNLIKELY(has_len && want < 0))
        return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "negative length %ld given", (long)want);
    if (has_len) CHECK(korb_io_len_huge(c, slots + 1, want, KORB_NIL));   /* past a String's size: NoMemoryError, not an abort */
    uint32_t plen; const char *path = korb_str_cstr_len(slots[0], &plen);   /* re-read: it may have moved */
    int fd = open(path, O_RDONLY);
    char pcopy[PATH_MAX]; const char *rp;
    if (fd < 0 && (rp = korb_gc_for_fd_path(c, slots + 1, errno, path, pcopy, sizeof pcopy)) != NULL) { path = rp; fd = open(path, O_RDONLY); }
    if (fd < 0) return korb_raise_errno_enc(c, slots + 1, errno, "rb_sysopen", path, KORB_STR_ENC(slots[0]));
    { struct stat rst;                                 /* open(2) opens a directory; read(2) is what fails */
      if (fstat(fd, &rst) == 0 && S_ISDIR(rst.st_mode)) { close(fd); return korb_raise_errno(c, slots + 1, EISDIR, "io_fread", path); } }
    if (has_off && lseek(fd, (off_t)off, SEEK_SET) < 0) {   /* a negative offset: EINVAL (CRuby's rb_io_seek) */
        const int e = errno;
        close(fd);
        return korb_raise_errno(c, slots + 2, e, "rb_io_seek", path);
    }
    if (UNLIKELY(na > 3)) {                            /* CRuby's io_read counts the args after the path, once opened */
        close(fd);
        return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..2)", na - 1);
    }
    RESULT r;
    if (has_len) {                                                    /* bounded read */
        char *const b = malloc((size_t)want + 1);
        if (!b) { close(fd); return korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "out of memory"); }
        const size_t got = korb_fd_read_n(fd, b, (size_t)want); close(fd);
        if (got == 0 && want > 0) { free(b); return RESULT_OK(KORB_NIL); }   /* EOF */
        r = korb_str_new(c, slots + 1, b, (uint32_t)got);
        free(b);
        if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_BINARY);   /* a sized read counts bytes */
        return r;
    }
    size_t len = 0;
    char *const buf = korb_fd_slurp(fd, &len);
    close(fd);
    if (!buf) return korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "out of memory reading %s", path);
    char *data = buf;
    int enc = oa.enc;
    if (enc < 0 && (oa.bin || strchr(oa.mode, 'b') != NULL)) enc = KORB_ENC_BINARY;   /* "rb" / binmode: with no encoding named */
    if (enc < 0) enc = (int)c->vm->enc_external;   /* Encoding.default_external, read from the VM as CRuby does (no Ruby call) */
    const bool univ = korb_open_univ(&oa);
    if (oa.bom) {                                        /* "r:BOM|enc": the mark decides and is dropped */
        uint32_t blen = 0;
        const char *const bname = korb_io_bom_at(buf, (uint32_t)len, &blen);
        if (bname) { data += blen; len -= blen; enc = (int)korb_enc_index_for_name(c->vm, bname); }
    }
    int intr = oa.enc2;                                  /* an unnamed internal one is Encoding.default_internal (BINARY, "ext:-" and a BOM mode ignore it) */
    if (intr < 0 && !oa.intnone && !oa.bom && c->vm->enc_internal != UINT32_MAX && enc != (int)KORB_ENC_BINARY) intr = (int)c->vm->enc_internal;
    /* CRuby decorates an ASCII-compatible source before transcoding, UTF-16 etc. after */
    const bool univ_after = univ && intr >= 0 && intr != enc && !korb_enc_ascii_compat_idx(c->vm, (uint32_t)enc);
    if (univ && !univ_after) { uint8_t skip = 0; len = korb_univ_nl_inplace(data, (uint32_t)len, &skip); }
    r = korb_str_new(c, slots + 1, data, (uint32_t)len);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL) && enc >= 0) KORB_STR_ENC_SET(r.value, (uint32_t)enc);
    /* an ext→int pair transcodes the bytes, it does not merely tag them */
    if (LIKELY(r.state == KORB_NORMAL) && enc >= 0 && intr >= 0 && intr != enc) {
        slots[1] = r.value;                            /* rooted across the converter's allocs */
        bool ok = false;
        const RESULT tr = korb_tc_convert(c, slots + 2, slots[1], korb_enc_name_of(c->vm, (uint32_t)enc),
                                          korb_enc_name_of(c->vm, (uint32_t)intr), &ok);
        if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
        if (ok) r = RESULT_OK(tr.value);
        else {                                         /* no direct table (UTF-16 ...): String#encode, which also raises the conversion errors */
            const char *const tn = korb_enc_name_of(c->vm, (uint32_t)intr);
            slots[2] = UNWRAP(korb_str_new(c, slots + 2, tn, (uint32_t)strlen(tn)));
            const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "encode", 6), 0, 1);
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
            r = er;
            ok = true;
        }
        if (univ_after && ok && KORB_STRING_P(r.value)) {
            KorbString *const ts = VAL2STR(r.value);
            uint8_t skip = 0;
            korb_str_set_len(ts, korb_univ_nl_inplace(korb_str_ptr_w(ts), ts->len, &skip));
            korb_str_ptr_w(ts)[ts->len] = '\0';
        }
    }
    return r;
}

/* slurp the whole file into a malloc'd buffer (caller frees); NULL on open fail. */
/* `read_err` (optional) tells apart "could not open" from "opened but the read
 * failed", which CRuby labels differently in the message. */
static char *korb_file_slurp_e(const char *path, size_t *out_len, int *read_err_fd) {
    if (read_err_fd) *read_err_fd = -1;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) { *out_len = 0; return NULL; }
    char *const buf = korb_fd_slurp(fd, out_len);
    const int e = errno;
    close(fd);
    if (!buf && read_err_fd) *read_err_fd = fd;
    errno = e;
    return buf;
}
static char *korb_file_slurp(const char *path, size_t *out_len) {
    return korb_file_slurp_e(path, out_len, NULL);
}

/* IO.write(path, string[, offset], **opts) → the byte count.  An offset writes
 * into the existing file instead of truncating it. */
static RESULT korb_io_check_ascii_only(CTX *c, korb_value *slots, korb_value v, const char *const wenc);   /* fwd (builtins/io.c) */
static RESULT korb_file_write_impl(CTX *c, korb_value *slots, korb_slice a, const bool binw) {
    KORB_ARGC_CHECK(c, slots, korb_file_pos_argc(a), 2, 3);
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    slots[0] = pv;                                     /* park: the coercions below dispatch */
    uint32_t na = KORB_SLICE_LEN(a);
    korb_value opts = KORB_NIL;
    if (na >= 3 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, na - 1)))
        { opts = KORB_SLICE_GET(a, na - 1); na--; }   /* keyword options, not a positional */
    if (UNLIKELY(na > 3))                              /* path, string[, offset] */
        return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2..3)", na);
    bool has_off = false; korb_sword_t off = 0;
    if (na >= 3) CHECK(korb_io_int_arg(c, slots + 1, KORB_SLICE_GET(a, 2), &has_off, &off));
    struct korb_open_args oa;
    /* an offset without an explicit mode means "r+": writing at a position is
     * meant to leave the rest of the file alone */
    if (opts != KORB_NIL) opts = KORB_SLICE_GET(a, na);   /* the offset's #to_int may GC */
    CHECK(korb_io_open_args(c, slots + 1, opts, has_off ? "r+" : "w", &oa, a.p + KORB_FLINK_OFF));
    int xbase = O_RDONLY;                              /* flags: is OR'd into the open flags first, its access bits decide writable (CRuby) */
    bool wok = korb_mode_writable(oa.mode);
    if (UNLIKELY(oa.xset)) {
        if (oa.mset) xbase = oa.mflags;
        else if (has_off && strcmp(oa.mode, "r+") == 0) xbase = O_WRONLY | O_CREAT;   /* the default with an offset */
        else if (!korb_io_mode_to_flags(oa.mode, &xbase)) xbase = O_WRONLY;
        const int xacc = (xbase | oa.xflags) & O_ACCMODE;
        wok = xacc == O_WRONLY || xacc == O_RDWR;
    }
    if (UNLIKELY(!wok)) {      /* CRuby opens first (ENOENT), then the write fails */
        uint32_t rl; const char *const rpath = korb_str_cstr_len(slots[0], &rl);
        const int rfd = open(rpath, (oa.xset ? xbase : oa.mset ? oa.mflags : O_RDONLY) | (oa.xset ? oa.xflags : 0), 0666);
        if (rfd < 0) return korb_raise_errno_enc(c, slots + 1, errno, "rb_sysopen", rpath, KORB_STR_ENC(slots[0]));
        close(rfd);
        return korb_raise(c, slots + 1, KORB_E_IOERROR, 0, "not opened for writing");
    }
    slots[1] = KORB_SLICE_GET(a, 1);
    if (!KORB_STRING_P(slots[1])) {                    /* CRuby writes obj.to_s */
        RESULT sr = korb_send(c, slots + 2, korb_intern_lit(c->vm, "to_s", 4), 0, 0);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value)) && AROH_IS_GC_OBJECT(slots[1]))   /* rb_obj_as_string: rb_any_to_s */
            sr = korb_m_obj_to_s(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(slots + 2, 0));
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value)))
            return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 1)));
        slots[1] = sr.value;
    }
    if (oa.wnl != 0) slots[1] = UNWRAP(korb_io_apply_newline(c, slots + 2, slots[1], oa.wnl));   /* before transcoding (CRuby) */
    /* IO.write opens the file itself, so the external encoding has to be applied
     * here — there is no IO object whose write path would do it.  binwrite never converts. */
    int tenc = oa.enc;
    /* no encoding named: Encoding.default_internal set means the write is converted to default_external (rb_io_ext_int_to_encs) */
    if (UNLIKELY(tenc < 0 && !binw && c->vm->enc_internal != UINT32_MAX && !oa.intnone && !oa.bin && strchr(oa.mode, 'b') == NULL))
        tenc = (int)c->vm->enc_external;
    mode_t perm = 0666;
    if (na < KORB_SLICE_LEN(a)) {                     /* re-read opts from the slice: the sends above may GC */
        const KorbHash *const oh = VAL2HASH(KORB_SLICE_GET(a, na));
        const int32_t pi = korb_hash_find(oh, ID2SYM(korb_intern_lit(c->vm, "perm", 4)));
        if (pi >= 0 && FIXNUM_P(korb_hash_pairs(oh)[2 * pi + 1]))
            perm = (mode_t)FIX2LONG(korb_hash_pairs(oh)[2 * pi + 1]);
    }
    uint32_t plen; const char *path = korb_str_cstr_len(slots[0], &plen);   /* re-read: they may have moved */
    const int oflags = oa.xset ? (xbase | oa.xflags)   /* flags: ORs into the mode's own open flags (CRuby) */
                       : (oa.mset ? oa.mflags     /* an Integer mode is used as it is (CRuby) */
                        : (O_WRONLY | O_CREAT | (oa.mode[0] == 'a' ? O_APPEND : (oa.mode[0] == 'w' ? O_TRUNC : 0))
                           | (strchr(oa.mode, 'x') != NULL ? O_EXCL : 0)))
                       | (oa.xset ? oa.xflags : 0);
    int fd = open(path, oflags, perm);
    char pcopy[PATH_MAX]; const char *rp;
    if (fd < 0 && (rp = korb_gc_for_fd_path(c, slots + 2, errno, path, pcopy, sizeof pcopy)) != NULL) { path = rp; fd = open(path, oflags, perm); }
    if (fd < 0) return korb_raise_errno_enc(c, slots + 2, errno, "rb_sysopen", path, KORB_STR_ENC(slots[0]));
    if (has_off && lseek(fd, (off_t)off, SEEK_SET) < 0) {   /* a negative offset: EINVAL (CRuby's rb_io_seek) */
        const int e = errno;
        close(fd);
        return korb_raise_errno(c, slots + 2, e, "rb_io_seek", path);
    }
    if (!binw && tenc >= 0 && (uint32_t)tenc != KORB_ENC_BINARY) {
        const uint32_t se = KORB_STR_ENC(slots[1]);
        const char *const dn = korb_enc_name_of(c->vm, (uint32_t)tenc);
        if (se == KORB_ENC_BINARY) { const RESULT cr = korb_io_check_ascii_only(c, slots + 2, slots[1], dn); if (UNLIKELY(cr.state != KORB_NORMAL)) { close(fd); return cr; } }   /* a byte above 0x7F has no meaning in UTF-8 */
        if (strcasecmp(korb_enc_name_of(c->vm, se), dn) != 0) {
            bool ok = false;
            const RESULT tr = korb_tc_convert(c, slots + 2, slots[1], korb_enc_name_of(c->vm, se), dn, &ok);
            if (UNLIKELY(tr.state != KORB_NORMAL)) { close(fd); return tr; }
            if (ok) slots[1] = tr.value;
            else {                                     /* no direct table: String#encode, which also raises the conversion errors */
                const RESULT nr = korb_str_new(c, slots + 3, dn, (uint32_t)strlen(dn));
                if (UNLIKELY(nr.state != KORB_NORMAL)) { close(fd); return nr; }
                slots[2] = nr.value;
                const RESULT er = korb_send(c, slots + 3, korb_intern_lit(c->vm, "encode", 6), 0, 1);
                if (UNLIKELY(er.state != KORB_NORMAL)) { close(fd); return er; }
                slots[1] = er.value;
            }
        }
    }
    const KorbString *const ds = VAL2STR(slots[1]);
    const size_t w = korb_fd_write_all(fd, korb_str_ptr(ds), ds->len);   /* libc only: no GC below */
    close(fd);
    return RESULT_OK(LONG2FIX((korb_sword_t)w));
}
static RESULT korb_m_file_write(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    return korb_file_write_impl(c, slots, a, false);
}
static RESULT korb_m_file_binwrite(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    return korb_file_write_impl(c, slots, a, true);
}

/* ---- line arguments (IO#gets / #readlines / #each_line, IO.foreach, …) -----
 *
 * Every line reader takes the same `(sep = $/, limit = nil, chomp: false)`.  A
 * lone argument is the separator when it is (or converts to) a String and the
 * byte limit otherwise; `nil` slurps to EOF and `""` selects paragraph mode
 * (records end at a blank line, and the run of newlines after it is consumed).
 * The limit counts bytes of the returned String, separator included. */
struct korb_line_args { bool slurp, paragraph, chomp, limit_hit, wbe, bin; korb_sword_t limit; uint32_t unit, wu; const char *mbenc; };   /* wu: 2/4 when the separator was widened to the UTF-16/32 stream (wbe: big-endian) */   /* limit_hit: out, the read stopped at the limit; unit: 2/4 for a UTF-16/32 stream (else 0); mbenc: a table-driven multibyte encoding a limit must not split */

/* IO#readline alone rejects keywords other than chomp: (CRuby; #gets / #readlines / #each_line ignore them) */
static RESULT
korb_io_line_kw_check(CTX *c, korb_value *slots, korb_slice a)
{
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n == 0 || !KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) || !korb_kwargs_hash_p(KORB_SLICE_GET(a, n - 1))) return RESULT_OK(KORB_NIL);
    const korb_value ck = ID2SYM(korb_intern_lit(c->vm, "chomp", 5));
    char msg[256]; uint32_t mo = 0, bad = 0;
    for (uint32_t i = 0; i < VAL2HASH(KORB_SLICE_GET(a, n - 1))->len; i++) {
        const korb_value k = korb_hash_pairs(VAL2HASH(KORB_SLICE_GET(a, n - 1)))[2 * i];
        if (k == ck) continue;
        slots[0] = k;                                /* root it across #inspect */
        const RESULT ir = korb_send(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        const KorbString *const is = VAL2STR(ir.value);
        const int w = snprintf(msg + mo, sizeof msg - mo, "%s%.*s", bad++ ? ", " : "", (int)is->len, korb_str_ptr(is));
        if (w > 0 && (uint32_t)w < sizeof msg - mo) mo += (uint32_t)w;
    }
    if (bad) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword%s: %s", bad > 1 ? "s" : "", msg);
    return RESULT_OK(KORB_NIL);
}

/* Parse them, starting at positional index `from`.  The separator is left in
 * slots[0] (rooted, so a reader that allocates can re-read its bytes through the
 * slot instead of caching a pointer across a GC); paragraph mode leaves the
 * "\n\n" it actually matches there.  The caller therefore works from slots+1. */
static RESULT
korb_io_line_args(CTX *c, korb_value *slots, korb_slice a, uint32_t from, struct korb_line_args *o)
{
    o->slurp = o->paragraph = o->chomp = o->limit_hit = false;
    o->limit = -1; o->unit = 0; o->mbenc = NULL; o->wu = 0; o->wbe = true;
    uint32_t n = KORB_SLICE_LEN(a);
    /* only real keyword args are options — a positional Hash falls through to
     * the limit position and TypeErrors there (CRuby) */
    if (n > from && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, n - 1))) {
        const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, n - 1));
        const int32_t hx = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "chomp", 5)));
        if (hx >= 0) o->chomp = KORB_TRUTHY(korb_hash_pairs(h)[2 * hx + 1]);
        n--;
    }
    const uint32_t np = (n > from) ? n - from : 0;
    if (UNLIKELY(np > 2))   /* File.foreach / readlines count the path too (CRuby) */
        return from ? korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected %u..%u)", np + from, from, from + 2)
                    : korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..2)", np);
    korb_value sep = KORB_UNDEF, lim = KORB_NIL;
    if (np == 1) {
        const korb_value v = KORB_SLICE_GET(a, from);
        /* String-ish → separator, anything else → limit (CRuby tries the String
         * conversion first, non-raising) */
        if (v == KORB_NIL || KORB_STRING_P(v)) sep = v;
        else if (KORB_OBJECT_P(v) && korb_responds_to(c, v, korb_intern_lit(c->vm, "to_str", 6))) {
            slots[0] = v;                                   /* rb_check_string_type: a #to_str answering nil makes it the limit (NUM2INT's message) */
            const RESULT sr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (sr.value == KORB_NIL) lim = KORB_SLICE_GET(a, from);
            else if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
            else sep = sr.value;
        }
        else lim = v;
    } else if (np == 2) {
        sep = KORB_SLICE_GET(a, from);
        lim = KORB_SLICE_GET(a, from + 1);
    }
    if (lim != KORB_NIL) {
        korb_sword_t n2;
        if (FIXNUM_P(lim)) n2 = FIX2LONG(lim);
        else CHECK(korb_num2long(c, slots, lim, &n2));   /* rb_num2long: #to_int, Rational, CRuby's messages */
        if (n2 > INT32_MAX) n2 = INT32_MAX;              /* no String is longer; the readers cast the limit to uint32 */
        o->limit = n2 < 0 ? -1 : n2;                                  /* a negative limit means "no limit" */
        if (sep != KORB_UNDEF) sep = KORB_SLICE_GET(a, from);      /* from the args: re-read, the #to_int above ran Ruby */
    }
    if (sep == KORB_NIL) { o->slurp = true; slots[0] = KORB_NIL; return RESULT_OK(KORB_NIL); }
    if (sep == KORB_UNDEF) {                                           /* default: $/ */
        const korb_value rs = korb_const_get(c->vm, korb_intern_lit(c->vm, "$/", 2));
        if (rs == KORB_NIL) { o->slurp = true; slots[0] = KORB_NIL; return RESULT_OK(KORB_NIL); }
        sep = KORB_STRING_P(rs) ? rs : KORB_UNDEF;
        if (sep == KORB_UNDEF) {                                       /* $/ unset → "\n" */
            slots[0] = UNWRAP(korb_str_new(c, slots, "\n", 1));
            return RESULT_OK(slots[0]);
        }
        if (VAL2STR(sep)->len != 0) { slots[0] = sep; return RESULT_OK(sep); }   /* $/ = "" falls through: paragraph mode */
    }
    if (!KORB_STRING_P(sep)) {                                         /* #to_str */
        slots[0] = sep;
        if (!AROH_IS_GC_OBJECT(sep) || !korb_responds_to(c, sep, korb_intern_lit(c->vm, "to_str", 6)))   /* gets(3, nil): TypeError */
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, sep));
        const RESULT sr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
        if (!KORB_STRING_P(sr.value))   /* the dispatch ran Ruby: name the receiver from the rooted slot */
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, slots[0]));
        sep = sr.value;
    }
    if (VAL2STR(sep)->len == 0) {                                      /* "" → paragraph mode */
        o->paragraph = true;
        slots[0] = UNWRAP(korb_str_new(c, slots, "\n\n", 2));
        return RESULT_OK(slots[0]);
    }
    slots[0] = sep;
    return RESULT_OK(sep);
}

/* Next record in `buf` from *pos, per `la` and the separator [sep, seplen).
 * false at EOF; otherwise [*rs, *re) is the record (separator and all) and *pos
 * moves past everything consumed — in paragraph mode that includes the run of
 * blank lines after the record, which belongs to no record at all. */
static bool
korb_line_next(const char *buf, size_t len, size_t *pos, const char *sep, size_t seplen,
               const struct korb_line_args *la, size_t *rs, size_t *re)
{
    size_t i = *pos;
    if (la->paragraph) while (i < len && buf[i] == '\n') i++;
    if (i >= len) { *pos = len; return false; }
    size_t end;
    bool matched = false;
    if (la->slurp) end = len;
    else {
        const char *const h = memmem(buf + i, len - i, sep, seplen);
        if (h) { end = (size_t)(h - buf) + seplen; matched = true; }
        else end = len;
    }
    if (la->limit >= 0 && end - i > (size_t)la->limit) {
        end = i + (size_t)la->limit; matched = false;
        /* a byte limit must not split a UTF-8 character (CRuby extends past it) */
        size_t st = end;
        while (st > i && ((unsigned char)buf[st - 1] & 0xC0) == 0x80) st--;
        if (st > i) {
            const unsigned char lead = (unsigned char)buf[st - 1];
            const size_t need = (lead >= 0xF0) ? 4 : (lead >= 0xE0) ? 3 : (lead >= 0xC0) ? 2 : 1;
            const size_t have = end - (st - 1);
            if (have < need && st - 1 + need <= len) end = st - 1 + need;
        }
    }
    *rs = i; *re = end; *pos = end;
    if (matched && la->paragraph) while (*pos < len && buf[*pos] == '\n') (*pos)++;
    if (la->chomp && !la->slurp) {                     /* drop the separator we matched */
        if (la->paragraph) { if (matched) while (*re > *rs && buf[*re - 1] == '\n') (*re)--; }   /* the last record keeps its "\n" */
        else if (matched) {
            *re -= seplen;
            if (seplen == 1 && sep[0] == '\n' && *re > *rs && buf[*re - 1] == '\r') (*re)--;
        }
    }
    return true;
}


/* File.readlines(path, sep = $/, limit = nil, chomp: false) → the records. */
static RESULT korb_m_file_read(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    return korb_file_read_impl(c, slots, a, "r");
}
/* File.binread / IO.binread — same read, but the result is ASCII-8BIT. */
/* two-path calls (rename / link / symlink) name "(src, dst)" in the message */
static RESULT korb_raise_errno_pair(CTX *const c, korb_value *const slots, const int e, const char *const fn,
                                    const char *const a, const char *const b) {
    char pp[2 * 4096 + 8];
    if (e == EEXIST) return korb_raise_errno(c, slots, e, "syserr_fail2_in", b);   /* CRuby names only the destination */
    snprintf(pp, sizeof pp, "(%s, %s)", a, b);
    return korb_raise_errno(c, slots, e, fn, pp);
}
/* File.rename(old, new) → 0 */
static RESULT korb_m_file_rename(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_value ov, nv;
    KORB_PATH_ARG(c, slots, a, 0, ov);
    slots[0] = ov;                                     /* park: the second coercion dispatches */
    KORB_PATH_ARG(c, slots + 1, a, 1, nv);
    slots[1] = nv;
    char ob[PATH_MAX], nb[PATH_MAX];                   /* stack copies: rename(2) must not see moved buffers */
    snprintf(ob, sizeof ob, "%.*s", (int)VAL2STR(slots[0])->len, korb_str_ptr(VAL2STR(slots[0])));
    snprintf(nb, sizeof nb, "%.*s", (int)VAL2STR(slots[1])->len, korb_str_ptr(VAL2STR(slots[1])));
    if (rename(ob, nb) != 0) return korb_raise_errno_pair(c, slots + 2, errno, "rb_file_s_rename", ob, nb);
    return RESULT_OK(LONG2FIX(0));
}

static RESULT korb_m_file_binread(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 3);
    if (KORB_SLICE_LEN(a) >= 3 && FIXNUM_P(KORB_SLICE_GET(a, 2)) && FIX2LONG(KORB_SLICE_GET(a, 2)) < 0)
    {   /* binread seeks, it does not validate */
        korb_value pv;
        KORB_PATH_ARG(c, slots, a, 0, pv);
        char pb[PATH_MAX];
        snprintf(pb, sizeof pb, "%.*s", (int)VAL2STR(pv)->len, korb_str_ptr(VAL2STR(pv)));
        return korb_raise_errno(c, slots, EINVAL, "rb_io_seek", pb);
    }
    RESULT r = korb_file_read_impl(c, slots, a, "rb");
    if (LIKELY(r.state == KORB_NORMAL) && KORB_STRING_P(r.value)) KORB_STR_ENC_SET(r.value, KORB_ENC_BINARY);
    return r;
}
/* IO.foreach / IO.readlines take the same options as IO.read.  Only `mode:`
 * changes what happens: a write-only mode still opens (and creates) the file,
 * then fails as "not opened for reading" — CRuby's order, which programs rely
 * on for the side effect. */
static RESULT korb_io_lines_mode_check(CTX *c, korb_value *slots, korb_slice a, const char *path, const bool opens) {   /* opens: false for foreach without a block (an Enumerator opens later) */
    const uint32_t n = KORB_SLICE_LEN(a);
    const korb_value last = n >= 2 ? KORB_SLICE_GET(a, n - 1) : KORB_NIL;
    if (n < 2 || !KORB_HASH_P(last) || !korb_kwargs_hash_p(last)) {   /* no options: a text read in default_external */
        if (opens && KORB_DEFEXT_INCOMPAT(c)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "ASCII incompatible encoding needs binmode");
        return RESULT_OK(KORB_NIL);
    }
    struct korb_open_args oa;
    CHECK(korb_io_open_args(c, slots, last, "r", &oa, a.p + KORB_FLINK_OFF));
    char pb[PATH_MAX];
    snprintf(pb, sizeof pb, "%s", path);
    if (UNLIKELY(oa.mset || oa.xset)) CHECK(korb_read_int_flags_probe(c, slots, &oa, pb));
    if (UNLIKELY(oa.iflags >= 0) && korb_mode_readable(oa.mode)) {   /* O_NOFOLLOW and the like: the open itself must fail */
        const int pfd = open(pb, oa.iflags & ~(O_TRUNC | O_CREAT), 0666);
        if (pfd < 0) return korb_raise_errno(c, slots, errno, "rb_sysopen", pb);
        close(pfd);
    }
    if (korb_mode_readable(oa.mode)) return RESULT_OK(KORB_NIL);
    const bool plus = strchr(oa.mode, '+') != NULL;
    const int fl = (oa.mode[0] == 'a') ? ((plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND)
                                       : ((plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC);
    const int fd = open(pb, fl, 0666);
    if (fd < 0) return korb_raise_errno(c, slots, errno, "rb_sysopen", pb);
    close(fd);
    return korb_raise(c, slots, KORB_E_IOERROR, 0, "not opened for reading");
}

/* File.readlines / File.foreach slurp and split the file themselves, so the
 * `encoding:` option has to be honoured HERE: tag each record with the external
 * encoding and transcode it into the internal one when a pair was given. */
static void korb_file_line_enc_defaults(const struct korb_vm *const vm, int *ext, int *intr, const bool intnone) {
    /* no encoding given: the defaults (UTF-8 and none, the usual case, need nothing) */
    if (*ext < 0 && vm->enc_external != KORB_ENC_UTF8) *ext = (int)vm->enc_external;
    if (*intr < 0 && !intnone && vm->enc_internal != UINT32_MAX && *ext != (int)KORB_ENC_BINARY) {   /* BINARY ignores the internal one */
        if (*ext < 0) *ext = (int)vm->enc_external;
        *intr = (int)vm->enc_internal;
    }
}
static RESULT korb_file_line_enc(CTX *c, korb_value *slots, korb_slice a, int *ext, int *intr, bool *univ) {
    *ext = -1; *intr = -1; *univ = false;
    bool intnone = false;
    const uint32_t na = KORB_SLICE_LEN(a);
    const korb_value last = na >= 2 ? KORB_SLICE_GET(a, na - 1) : KORB_NIL;
    if (na >= 2 && KORB_HASH_P(last) && korb_kwargs_hash_p(last)) {
        struct korb_open_args oa;
        CHECK(korb_io_open_args(c, slots, last, "r", &oa, a.p + KORB_FLINK_OFF));
        *ext = oa.enc; *intr = oa.enc2; *univ = korb_open_univ(&oa); intnone = oa.intnone;
        if (*ext < 0 && (oa.bin || strchr(oa.mode, 'b') != NULL)) *ext = (int)KORB_ENC_BINARY;   /* "rb" / binmode: */
    }
    korb_file_line_enc_defaults(c->vm, ext, intr, intnone);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_file_line_apply_enc(CTX *c, korb_value *slots, korb_value *vslot, int ext, int intr) {
    if (ext < 0) return RESULT_OK(*vslot);
    KORB_STR_ENC_SET(*vslot, (uint32_t)ext);
    if (intr < 0 || intr == ext) return RESULT_OK(*vslot);
    bool ok = false;
    const RESULT tr = korb_tc_convert(c, slots, *vslot, korb_enc_name_of(c->vm, (uint32_t)ext),
                                      korb_enc_name_of(c->vm, (uint32_t)intr), &ok);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    if (ok) { *vslot = tr.value; return RESULT_OK(*vslot); }
    /* a target the direct converter has no table for (the dummy UTF-16 / UTF-32 with a BOM): String#encode */
    const char *const tn = korb_enc_name_of(c->vm, (uint32_t)intr);
    slots[0] = *vslot;
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, tn, (uint32_t)strlen(tn)));
    const RESULT er = korb_send(c, slots + 2, korb_intern_lit(c->vm, "encode", 6), 0, 1);
    if (UNLIKELY(er.state != KORB_NORMAL)) return er;
    *vslot = er.value;
    return RESULT_OK(*vslot);
}
static RESULT korb_m_file_readlines(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, korb_file_pos_argc(a), 1, 3);
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    slots[0] = pv;                                     /* park: parsing the arguments dispatches */
    struct korb_line_args la;
    /* the separator is coerced BEFORE the mode is judged: CRuby calls #to_str on
     * it even when `mode:` makes the stream unreadable */
    CHECK(korb_io_line_args(c, slots + 1, a, 1, &la));  /* separator → slots[1] */
    {   const uint32_t pl0 = VAL2STR(slots[0])->len;
        char pb0[PATH_MAX];
        snprintf(pb0, sizeof pb0, "%.*s", (int)pl0, korb_str_ptr(VAL2STR(slots[0])));
        CHECK(korb_io_lines_mode_check(c, slots + 2, a, pb0, true)); }
    if (UNLIKELY(la.limit == 0))
        return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "invalid limit: 0 for readlines");
    int lext = -1, lint = -1; bool luniv = false;
    CHECK(korb_file_line_enc(c, slots + 2, a, &lext, &lint, &luniv));
    const korb_ref sepref = KORB_REF_AT(&slots[1]);
    uint32_t plen; const char *const path = korb_str_cstr_len(slots[0], &plen);   /* re-read: it may have moved */
    size_t len; int rdfd = -1;
    char *const buf = korb_file_slurp_e(path, &len, &rdfd);                       /* libc only, no GC */
    if (!buf) {
        if (rdfd < 0) return korb_raise_errno_enc(c, slots + 2, errno, "rb_sysopen", path, KORB_STR_ENC(slots[0]));
        char wb[4160]; snprintf(wb, sizeof wb, "fd:%d %s", rdfd, path);           /* CRuby's io_fillbuf shape */
        return korb_raise_errno(c, slots + 2, errno, "io_fillbuf", wb);
    }
    if (luniv) { uint8_t skip = 0; len = korb_univ_nl_inplace(buf, (uint32_t)len, &skip); }   /* raw bytes; UTF-16 + univ is not handled here */
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 16));
    const korb_ref arr = KORB_REF_AT(&slots[2]);
    RESULT r = RESULT_OK(KORB_NIL);
    size_t pos = 0, rs, re;
    /* the separator's bytes are re-read every pass: pushing a String can GC */
    while (korb_line_next(buf, len, &pos,
                          la.slurp ? "" : korb_str_ptr(VAL2STR(KORB_REF_GET(sepref))),
                          la.slurp ? 0 : VAL2STR(KORB_REF_GET(sepref))->len, &la, &rs, &re)) {
        slots[3] = UNWRAP(korb_str_new(c, slots + 3, buf + rs, (uint32_t)(re - rs)));
        r = korb_file_line_apply_enc(c, slots + 4, &slots[3], lext, lint);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
        r = korb_ary_push_val(c, slots + 4, arr, slots[3]);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
    }
    free(buf);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return RESULT_OK(KORB_REF_GET(arr));
}

/* File.foreach(path, sep = $/, limit = nil, chomp: false) { |rec| … } → nil. */
static RESULT korb_m_file_foreach(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                  struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)self;
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0 || (KORB_SLICE_LEN(a) == 1 && KORB_HASH_P(KORB_SLICE_GET(a, 0)) && korb_kwargs_hash_p(KORB_SLICE_GET(a, 0)))))
        return korb_raise_argc(c, slots, 0, 1, 3);
    korb_value pv;
    KORB_PATH_ARG(c, slots, a, 0, pv);
    slots[0] = pv;                                     /* park: parsing the arguments dispatches */
    struct korb_line_args la;
    /* the separator is coerced BEFORE the mode is judged: CRuby calls #to_str on
     * it even when `mode:` makes the stream unreadable */
    CHECK(korb_io_line_args(c, slots + 1, a, 1, &la));  /* separator → slots[1] */
    {   const uint32_t pl0 = VAL2STR(slots[0])->len;
        char pb0[PATH_MAX];
        snprintf(pb0, sizeof pb0, "%.*s", (int)pl0, korb_str_ptr(VAL2STR(slots[0])));
        CHECK(korb_io_lines_mode_check(c, slots + 2, a, pb0, block != NULL)); }
    if (UNLIKELY(la.limit == 0))
        return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "invalid limit: 0 for foreach");
    int lext = -1, lint = -1; bool luniv = false;
    CHECK(korb_file_line_enc(c, slots + 2, a, &lext, &lint, &luniv));
    const korb_ref sepref = KORB_REF_AT(&slots[1]);
    uint32_t plen; const char *const path = korb_str_cstr_len(slots[0], &plen);   /* re-read: it may have moved */
    size_t len; int rdfd = -1;
    char *const buf = korb_file_slurp_e(path, &len, &rdfd);                       /* libc only, no GC */
    if (!buf) {
        if (rdfd < 0) return korb_raise_errno_enc(c, slots + 2, errno, "rb_sysopen", path, KORB_STR_ENC(slots[0]));
        char wb[4160]; snprintf(wb, sizeof wb, "fd:%d %s", rdfd, path);           /* CRuby's io_fillbuf shape */
        return korb_raise_errno(c, slots + 2, errno, "io_fillbuf", wb);
    }
    if (luniv) { uint8_t skip = 0; len = korb_univ_nl_inplace(buf, (uint32_t)len, &skip); }   /* raw bytes; UTF-16 + univ is not handled here */
    slots[2] = KORB_NIL;
    korb_ref arr = KORB_REF_AT(&slots[2]);
    if (block == NULL) {                               /* no block → an Enumerator of the records */
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 16));
        arr = KORB_REF_AT(&slots[2]);
    }
    RESULT r = RESULT_OK(KORB_NIL);
    size_t pos = 0, rs, re;
    uint32_t lineno = 0;
    while (korb_line_next(buf, len, &pos,
                          la.slurp ? "" : korb_str_ptr(VAL2STR(KORB_REF_GET(sepref))),
                          la.slurp ? 0 : VAL2STR(KORB_REF_GET(sepref))->len, &la, &rs, &re)) {
        slots[3] = UNWRAP(korb_str_new(c, slots + 3, buf + rs, (uint32_t)(re - rs)));
        r = korb_file_line_apply_enc(c, slots + 4, &slots[3], lext, lint);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
        if (block) korb_const_define(c, korb_intern_lit(c->vm, "$.", 2), LONG2FIX((korb_sword_t)++lineno));   /* CRuby updates $. per yield */
        r = block ? korb_block_yield(c, slots + 4, block, def_env, &slots[3], 1, captured_self)
                  : korb_ary_push_val(c, slots + 4, arr, slots[3]);
        if (UNLIKELY(r.state != KORB_NORMAL)) break;
    }
    free(buf);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (block) korb_const_define(c, korb_intern_lit(c->vm, "$_", 2), KORB_NIL);   /* foreach leaves $_ nil */
    if (block == NULL) {
        slots[3] = UNWRAP(korb_enum_desc_args(c, slots + 3, KORB_REF_GET(self), "foreach", a));   /* "#<Enumerator: File:foreach(path, ...)>" */
        const RESULT er = korb_enum_new(c, slots + 4, KORB_REF_GET(arr), slots[3]);
        if (LIKELY(er.state == KORB_NORMAL)) VAL2ENUM(er.value)->size_unknown = 1;   /* CRuby: #size is nil */
        return er;
    }
    return RESULT_OK(KORB_NIL);
}

/* a trailing keyword Hash of a is split off: *n = positional count, vals[i] = value of names[i] (bit i of *has set when given);
 * any other key is an ArgumentError. vals point into the Hash, so they are valid until the next allocation. */
static RESULT korb_fs_kwargs(CTX *c, korb_value *slots, const korb_slice a, uint32_t *n, const char *const *names, const uint32_t nn, korb_value *vals, uint32_t *has) {
    *n = KORB_SLICE_LEN(a); *has = 0;
    if (*n == 0 || !KORB_HASH_P(KORB_SLICE_GET(a, *n - 1)) || !korb_kwargs_hash_p(KORB_SLICE_GET(a, *n - 1))) return RESULT_OK(KORB_NIL);
    (*n)--;
    const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, *n));
    char ubuf[256]; size_t ulen = 0; uint32_t ucnt = 0;
    for (uint32_t hi = 0; hi < h->len; hi++) {
        const korb_value key = korb_hash_pairs(h)[2 * hi];
        const char *const kn = SYMBOL_P(key) ? korb_sym_name(c->vm, SYM2ID(key)) : NULL;
        uint32_t k = 0;
        while (kn && k < nn && strcmp(kn, names[k]) != 0) k++;
        if (kn && k < nn) { vals[k] = korb_hash_pairs(h)[2 * hi + 1]; *has |= 1u << k; continue; }
        ucnt++;
        if (ulen < sizeof ubuf - 1)
            ulen += (size_t)snprintf(ubuf + ulen, sizeof ubuf - ulen, "%s%s%s", ucnt > 1 ? ", " : "", kn ? ":" : "", kn ? kn : korb_type_name(key));
    }
    if (UNLIKELY(ucnt > 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword%s: %s", ucnt > 1 ? "s" : "", ubuf);
    return RESULT_OK(KORB_NIL);
}
/* rb_bool_expected(v, name, raise): only true / false. */
static RESULT korb_fs_bool(CTX *c, korb_value *slots, const char *const name, const korb_value v, bool *out) {
    if (LIKELY(v == KORB_TRUE || v == KORB_FALSE)) { *out = (v == KORB_TRUE); return RESULT_OK(KORB_NIL); }
    char *ib = NULL; size_t il = 0;
    FILE *const ms = open_memstream(&ib, &il);
    if (ms) { korb_fprint_inspect_s(c, slots, ms, v); fclose(ms); }
    const RESULT er = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true or false as %s: %s", name, ib ? ib : "");
    free(ib);
    return er;
}

/* remove name under dfd; a directory is emptied first. lstat-based and openat(O_NOFOLLOW) so a symlink is removed, never followed. */
static int korb_rm_tree_at(const int dfd, const char *const name) {
    struct stat st;
    if (fstatat(dfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) return -1;
    if (!S_ISDIR(st.st_mode)) return unlinkat(dfd, name, 0);
    const int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    DIR *const d = fdopendir(fd);
    if (!d) { const int e = errno; close(fd); errno = e; return -1; }
    int ret = 0;
    const struct dirent *de;
    while (ret == 0 && (de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        ret = korb_rm_tree_at(fd, de->d_name);
    }
    const int e = errno;
    closedir(d);
    if (ret != 0) { errno = e; return -1; }
    return unlinkat(dfd, name, AT_REMOVEDIR);
}
/* File.unlink(path, recursive: true) for one path: the root and a trailing "." / ".." are refused as CRuby does. */
static int korb_unlink_recursive(const char *const path) {
    char *const copy = strdup(path);
    if (!copy) return -1;
    char *end = copy + strlen(copy);
    char *const root = copy + strspn(copy, "/");
    while (end > root && end[-1] == '/') end--;
    *end = '\0';
    int e = 0, ret = -1;
    if (end == root) { e = *path ? EBUSY : ENOENT; goto done; }
    char *name = end;
    while (name > root && name[-1] != '/') name--;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) { e = EINVAL; goto done; }
    const char *parent = ".";
    if (name > copy) {
        char *slash = name - 1;
        while (slash > copy && slash[-1] == '/') slash--;
        if (slash == copy) parent = "/";   /* only leading slashes before name */
        else { *slash = '\0'; parent = copy; }
    }
    const int base = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (base < 0) { e = errno; goto done; }
    ret = korb_rm_tree_at(base, name);
    e = errno;
    close(base);
done:
    free(copy);
    errno = e;
    return ret;
}

/* File.delete(*paths, recursive: false) / File.unlink → number removed. */
static RESULT korb_m_file_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_sword_t cnt = 0;
    static const char *const kwn[] = { "recursive" };
    korb_value kwv[1] = { KORB_NIL }; uint32_t npos, has; bool recursive = false;
    CHECK(korb_fs_kwargs(c, slots, a, &npos, kwn, 1, kwv, &has));
    if (has) CHECK(korb_fs_bool(c, slots, "recursive", kwv[0], &recursive));
    for (uint32_t i = 0; i < npos; i++) {
        korb_value pv = KORB_SLICE_GET(a, i);
        CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;   /* #to_path / #to_str + the encoding check */
        char pb[4096]; uint32_t plen; const char *path = korb_str_cstr_len(pv, &plen);
        if (plen >= sizeof pb) plen = sizeof pb - 1;
        memcpy(pb, path, plen); pb[plen] = '\0';               /* the interior pointer must survive the raise below */
        if ((recursive ? korb_unlink_recursive(pb) : unlink(pb)) != 0)   /* CRuby raises Errno::ENOENT; koruby has no Errno, so RuntimeError (still a StandardError) */
            return korb_raise_errno(c, slots, errno, "apply2files", pb);
        cnt++;
    }
    return RESULT_OK(LONG2FIX(cnt));
}

/* the bytes the OS gets for path p[0, n) in encoding enc, NUL-terminated in out: a non-ASCII path in an ASCII-compatible
 * default_internal (under -Eext:int) is converted to the filesystem's, default_external on Linux; any other path keeps its bytes */
static void korb_path_os_copy(struct korb_vm *const vm, const char *const p, uint32_t n, const uint32_t enc, char *const out, const size_t cap)
{
    bool hi = false;
    for (uint32_t i = 0; i < n && !hi; i++) hi = (unsigned char)p[i] >= 0x80;
    struct korb_tc tf, tt;
    const uint32_t fs = vm->enc_external;
    if (hi && vm->enc_internal != UINT32_MAX && enc == vm->enc_internal && enc != fs && enc != KORB_ENC_BINARY && enc != KORB_ENC_USASCII && korb_enc_ascii_compat_idx(vm, enc) &&
        korb_enc_ascii_compat_idx(vm, fs) && korb_tc_find(korb_enc_name_of(vm, enc), &tf) && tf.kind != KTC_ISO2022JP &&
        korb_tc_find(korb_enc_name_of(vm, fs), &tt) && tt.kind != KTC_ISO2022JP) {
        size_t o = 0;
        bool ok = true;
        for (uint32_t i = 0; i < n && ok; ) {
            uint32_t cp; unsigned char ob[8];
            const uint32_t used = korb_tc_decode(&tf, (const unsigned char *)p + i, n - i, &cp);
            const uint32_t wrote = used ? korb_tc_encode(&tt, cp, ob) : 0;
            if (wrote == 0 || o + wrote >= cap) ok = false;
            else { memcpy(out + o, ob, wrote); o += wrote; i += used; }
        }
        if (ok) { out[o] = '\0'; return; }
    }
    if (n >= cap) n = (uint32_t)cap - 1;
    memcpy(out, p, n); out[n] = '\0';
}
/* path String v in default_internal with non-ASCII bytes → a new String of its bytes in the filesystem's encoding; else v */
static RESULT korb_path_to_os(CTX *c, korb_value *slots, const korb_value v) {
    const uint32_t enc = KORB_STR_ENC(v);
    if (enc != c->vm->enc_internal || enc == c->vm->enc_external) return RESULT_OK(v);
    uint32_t l; const char *const p = korb_str_cstr_len(v, &l);
    if (korb_str_bytes_ascii_p(p, l)) return RESULT_OK(v);
    char ob[4096];
    korb_path_os_copy(c->vm, p, l, enc, ob, sizeof ob);
    if (strlen(ob) == l && memcmp(ob, p, l) == 0) return RESULT_OK(v);   /* nothing converted */
    slots[0] = UNWRAP(korb_str_new(c, slots, ob, (uint32_t)strlen(ob)));
    KORB_STR_ENC_SET(slots[0], c->vm->enc_external);
    return RESULT_OK(slots[0]);
}
/* copy a String arg into a stack buffer (path args are movable interior ptrs), in the OS's encoding */
static bool korb_file_pathbuf(struct korb_vm *const vm, korb_value v, char *buf, size_t bufsz) {
    if (!KORB_STRING_P(v)) return false;
    uint32_t l; const char *p = korb_str_cstr_len(v, &l);
    korb_path_os_copy(vm, p, l, KORB_STR_ENC(v), buf, bufsz);
    return true;
}
/* File.link(old, new) → 0 (hard link). */
static RESULT korb_m_file_link(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; char ob[4096], nb[4096];
    korb_value ov = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &ov)); slots[0] = ov;
    korb_value nv = KORB_SLICE_GET(a, 1);                  /* after the first coercion's dispatch */
    CHECK(korb_file_path_arg(c, slots + 1, &nv)); slots[1] = nv;
    if (!korb_file_pathbuf(c->vm, slots[0], ob, sizeof ob) || !korb_file_pathbuf(c->vm, slots[1], nb, sizeof nb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    if (link(ob, nb) != 0) return korb_raise_errno_pair(c, slots, errno, "rb_file_s_link", ob, nb);
    return RESULT_OK(LONG2FIX(0));
}
/* File.symlink(old, new) → 0 (symbolic link). */
static RESULT korb_m_file_symlink(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; char ob[4096], nb[4096];
    korb_value ov = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &ov)); slots[0] = ov;
    korb_value nv = KORB_SLICE_GET(a, 1);                  /* after the first coercion's dispatch */
    CHECK(korb_file_path_arg(c, slots + 1, &nv)); slots[1] = nv;
    if (!korb_file_pathbuf(c->vm, slots[0], ob, sizeof ob) || !korb_file_pathbuf(c->vm, slots[1], nb, sizeof nb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    if (symlink(ob, nb) != 0) return korb_raise_errno_pair(c, slots, errno, "rb_file_s_symlink", ob, nb);
    return RESULT_OK(LONG2FIX(0));
}
/* File.readlink(path) → the symlink's target. */
static RESULT korb_m_file_readlink(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; char pb[4096], buf[4096];
    korb_value pv = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;
    if (!korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    const ssize_t n = readlink(pb, buf, sizeof buf - 1);
    if (n < 0) return korb_raise_errno(c, slots, errno, "rb_readlink", pb);
    return korb_str_new(c, slots, buf, (uint32_t)n);
}
static RESULT korb_time_make_ns(CTX *c, korb_value *slots, korb_value cls, double sec_int, long nsec, bool utc);   /* fwd (time.c, same TU) */
/* --- File::Stat --- a stat(2)/lstat(2) result.  Fields are stored as ivars at
 * construction (numeric fields as Fixnums, the three times as epoch seconds);
 * methods read them back.  No live handle, so nothing to GC-scan. */
static korb_value korb_stat_iv(CTX *c, const char *n) { return ID2SYM(korb_intern(c->vm, n, (uint32_t)strlen(n))); }
/* `path` (may be NULL) is remembered so #birthtime can re-query it via statx. */
static RESULT korb_stat_make_path(CTX *c, korb_value *slots, const struct stat *st, const char *path) {
    const korb_value cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "Stat", 4));
    if (!KORB_CLASS_P(cls)) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "File::Stat is not defined");
    slots[0] = UNWRAP(korb_obj_new(c, slots, cls));
    korb_ref o = KORB_REF_AT(&slots[0]);
    #define SETI(nm, v) CHECK(korb_ivar_set(c, slots + 1, o, korb_stat_iv(c, nm), LONG2FIX((korb_sword_t)(v))))
    SETI("@__size", st->st_size);   SETI("@__mode", st->st_mode);   SETI("@__ino", st->st_ino);
    SETI("@__dev",  st->st_dev);    SETI("@__nlink", st->st_nlink); SETI("@__uid", st->st_uid);
    SETI("@__gid",  st->st_gid);    SETI("@__blksize", st->st_blksize); SETI("@__blocks", st->st_blocks);
    SETI("@__rdev", st->st_rdev);   SETI("@__mtime", st->st_mtime); SETI("@__atime", st->st_atime);
    SETI("@__ctime", st->st_ctime);
    SETI("@__mtime_ns", st->st_mtim.tv_nsec); SETI("@__atime_ns", st->st_atim.tv_nsec);
    SETI("@__ctime_ns", st->st_ctim.tv_nsec);
    #undef SETI
    if (path != NULL) {
        slots[1] = UNWRAP(korb_str_new(c, slots + 1, path, (uint32_t)strlen(path)));
        CHECK(korb_ivar_set(c, slots + 2, o, korb_stat_iv(c, "@__path"), slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(o));
}
static RESULT korb_stat_make(CTX *c, korb_value *slots, const struct stat *st) {
    return korb_stat_make_path(c, slots, st, NULL);
}
/* File::Stat.new(path) — fill an already-allocated Stat from stat(2). */
static RESULT korb_m_stat_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    char pb[4096];
    korb_value pv = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;   /* #to_path / #to_str */
    if (!korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    struct stat st;
    if (stat(pb, &st) != 0) return korb_raise_errno(c, slots, errno, "rb_stat_init", pb);
    #define SETI(nm, v) CHECK(korb_ivar_set(c, slots + 1, self, korb_stat_iv(c, nm), LONG2FIX((korb_sword_t)(v))))
    SETI("@__size", st.st_size);   SETI("@__mode", st.st_mode);   SETI("@__ino", st.st_ino);
    SETI("@__dev",  st.st_dev);    SETI("@__nlink", st.st_nlink); SETI("@__uid", st.st_uid);
    SETI("@__gid",  st.st_gid);    SETI("@__blksize", st.st_blksize); SETI("@__blocks", st.st_blocks);
    SETI("@__rdev", st.st_rdev);   SETI("@__mtime", st.st_mtime); SETI("@__atime", st.st_atime);
    SETI("@__ctime", st.st_ctime);
    SETI("@__mtime_ns", st.st_mtim.tv_nsec); SETI("@__atime_ns", st.st_atim.tv_nsec);
    SETI("@__ctime_ns", st.st_ctim.tv_nsec);
    #undef SETI
    slots[1] = UNWRAP(korb_str_new(c, slots + 1, pb, (uint32_t)strlen(pb)));
    CHECK(korb_ivar_set(c, slots + 2, self, korb_stat_iv(c, "@__path"), slots[1]));
    return RESULT_OK(KORB_REF_GET(self));
}
static korb_sword_t korb_stat_field(CTX *c, korb_value self, const char *nm) {
    const korb_value v = korb_ivar_get(c, self, korb_stat_iv(c, nm));
    return FIXNUM_P(v) ? FIX2LONG(v) : 0;
}
#define STAT_INT_M(fn, field) static RESULT fn(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
    (void)slots; (void)a; return RESULT_OK(LONG2FIX(korb_stat_field(c, KORB_REF_GET(self), field))); }
STAT_INT_M(korb_m_stat_size,    "@__size")
STAT_INT_M(korb_m_stat_mode,    "@__mode")
STAT_INT_M(korb_m_stat_ino,     "@__ino")
STAT_INT_M(korb_m_stat_dev,     "@__dev")
STAT_INT_M(korb_m_stat_nlink,   "@__nlink")
STAT_INT_M(korb_m_stat_uid,     "@__uid")
STAT_INT_M(korb_m_stat_gid,     "@__gid")
STAT_INT_M(korb_m_stat_blksize, "@__blksize")
STAT_INT_M(korb_m_stat_blocks,  "@__blocks")
STAT_INT_M(korb_m_stat_rdev,    "@__rdev")
#undef STAT_INT_M
/* the sub-second part lives in a parallel "…_ns" field, so File.mtime(path) and
 * File.stat(path).mtime compare equal */
#define STAT_TIME_M(fn, field, nsfield) static RESULT fn(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
    (void)a; const korb_sword_t t = korb_stat_field(c, KORB_REF_GET(self), field); \
    const korb_sword_t ns = korb_stat_field(c, KORB_REF_GET(self), nsfield); \
    return korb_time_make_ns(c, slots, korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4)), (double)t, (long)ns, false); }
STAT_TIME_M(korb_m_stat_mtime, "@__mtime", "@__mtime_ns")
STAT_TIME_M(korb_m_stat_atime, "@__atime", "@__atime_ns")
STAT_TIME_M(korb_m_stat_ctime, "@__ctime", "@__ctime_ns")
#undef STAT_TIME_M
#define STAT_PRED_M(fn, expr) static RESULT fn(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
    (void)slots; (void)a; const mode_t m = (mode_t)korb_stat_field(c, KORB_REF_GET(self), "@__mode"); \
    return RESULT_OK((expr) ? KORB_TRUE : KORB_FALSE); }
STAT_PRED_M(korb_m_stat_dir_p,   S_ISDIR(m))
STAT_PRED_M(korb_m_stat_file_p,  S_ISREG(m))
STAT_PRED_M(korb_m_stat_link_p,  S_ISLNK(m))
STAT_PRED_M(korb_m_stat_sock_p,  S_ISSOCK(m))
STAT_PRED_M(korb_m_stat_blk_p,   S_ISBLK(m))
STAT_PRED_M(korb_m_stat_chr_p,   S_ISCHR(m))
STAT_PRED_M(korb_m_stat_pipe_p,  S_ISFIFO(m))
STAT_PRED_M(korb_m_stat_setuid_p, (m & S_ISUID) != 0)
STAT_PRED_M(korb_m_stat_setgid_p, (m & S_ISGID) != 0)
STAT_PRED_M(korb_m_stat_sticky_p, (m & S_ISVTX) != 0)
#undef STAT_PRED_M
/* world_readable? / world_writable? are NOT predicates: CRuby returns the
 * permission bits (an Integer) when the bit is set, and nil when it is not. */
static RESULT korb_stat_world_bits(CTX *c, korb_value *slots, korb_ref self, mode_t bit) {
    (void)slots;
    const korb_sword_t m = korb_stat_field(c, KORB_REF_GET(self), "@__mode");
    if (((mode_t)m & bit) == 0) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX(m & 0777));
}
static RESULT korb_m_stat_wreadable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_stat_world_bits(c, slots, self, S_IROTH);
}
static RESULT korb_m_stat_wwritable_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_stat_world_bits(c, slots, self, S_IWOTH);
}
static RESULT korb_m_stat_zero_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a; return RESULT_OK(korb_stat_field(c, KORB_REF_GET(self), "@__size") == 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_stat_owned_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a; return RESULT_OK(korb_stat_field(c, KORB_REF_GET(self), "@__uid") == (korb_sword_t)geteuid() ? KORB_TRUE : KORB_FALSE);
}
/* #grpowned? — the file's group is one of the process's (effective gid here). */
static RESULT korb_m_stat_grouped_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    const gid_t gid = (gid_t)korb_stat_field(c, KORB_REF_GET(self), "@__gid");
    if (gid == getegid()) return RESULT_OK(KORB_TRUE);
    gid_t groups[256];                                   /* supplementary groups (CRuby's rb_group_member) */
    const int n = getgroups((int)(sizeof groups / sizeof groups[0]), groups);
    for (int i = 0; i < n; i++) if (groups[i] == gid) return RESULT_OK(KORB_TRUE);
    return RESULT_OK(KORB_FALSE);
}
/* Permission predicates.  CRuby answers them from the cached stat fields, not
 * from access(2): pick the owner / group / other triad by comparing the file's
 * uid+gid against the process's effective (or real, for the *_real? variants)
 * ids, then test the requested bits.  root reads and writes anything, and can
 * execute a file with any x bit set. */
static bool korb_stat_permits(CTX *c, korb_value self, mode_t owner_bit, mode_t group_bit, mode_t other_bit, bool real_ids) {
    const uid_t uid = real_ids ? getuid() : geteuid();
    const gid_t gid = real_ids ? getgid() : getegid();
    const mode_t m = (mode_t)korb_stat_field(c, self, "@__mode");
    if (uid == 0) {                                   /* root */
        if (owner_bit == S_IXUSR) return (m & (S_IXUSR | S_IXGRP | S_IXOTH)) != 0;
        return true;
    }
    if ((uid_t)korb_stat_field(c, self, "@__uid") == uid) return (m & owner_bit) != 0;
    if ((gid_t)korb_stat_field(c, self, "@__gid") == gid) return (m & group_bit) != 0;
    {   /* supplementary groups count too */
        gid_t gs[64];
        const int n = getgroups((int)(sizeof gs / sizeof gs[0]), gs);
        const gid_t fgid = (gid_t)korb_stat_field(c, self, "@__gid");
        for (int i = 0; i < n; i++) if (gs[i] == fgid) return (m & group_bit) != 0;
    }
    return (m & other_bit) != 0;
}
#define STAT_PERM_M(fn, ob, gb, xb, real) static RESULT fn(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
    (void)slots; (void)a; \
    return RESULT_OK(korb_stat_permits(c, KORB_REF_GET(self), ob, gb, xb, real) ? KORB_TRUE : KORB_FALSE); }
STAT_PERM_M(korb_m_stat_readable_p,        S_IRUSR, S_IRGRP, S_IROTH, false)
STAT_PERM_M(korb_m_stat_readable_real_p,   S_IRUSR, S_IRGRP, S_IROTH, true)
STAT_PERM_M(korb_m_stat_writable_p,        S_IWUSR, S_IWGRP, S_IWOTH, false)
STAT_PERM_M(korb_m_stat_writable_real_p,   S_IWUSR, S_IWGRP, S_IWOTH, true)
STAT_PERM_M(korb_m_stat_executable_p,      S_IXUSR, S_IXGRP, S_IXOTH, false)
STAT_PERM_M(korb_m_stat_executable_real_p, S_IXUSR, S_IXGRP, S_IXOTH, true)
#undef STAT_PERM_M
/* #size? — the size, or nil for an empty file (so `if stat.size?` works). */
static RESULT korb_m_stat_size_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    const korb_sword_t sz = korb_stat_field(c, KORB_REF_GET(self), "@__size");
    return RESULT_OK(sz == 0 ? KORB_NIL : LONG2FIX(sz));
}
#define STAT_DEVPART_M(fn, field, part) static RESULT fn(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { \
    (void)slots; (void)a; const dev_t d = (dev_t)korb_stat_field(c, KORB_REF_GET(self), field); \
    return RESULT_OK(LONG2FIX((korb_sword_t)part(d))); }
STAT_DEVPART_M(korb_m_stat_dev_major,  "@__dev",  major)
STAT_DEVPART_M(korb_m_stat_dev_minor,  "@__dev",  minor)
STAT_DEVPART_M(korb_m_stat_rdev_major, "@__rdev", major)
STAT_DEVPART_M(korb_m_stat_rdev_minor, "@__rdev", minor)
#undef STAT_DEVPART_M
/* Birth ("creation") time.  stat(2) has no such field on Linux; statx(2) does,
 * but only some filesystems fill it in.  Kernel/filesystem without it →
 * NotImplementedError, exactly as CRuby reports. */
static RESULT korb_birthtime_of(CTX *c, korb_value *slots, const char *path) {
#if defined(__linux__) && defined(STATX_BTIME)
    struct statx stx;
    if (statx(AT_FDCWD, path, 0, STATX_BTIME, &stx) == 0) {
        if (stx.stx_mask & STATX_BTIME)
            return korb_time_make(c, slots, korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4)),
                                  (double)stx.stx_btime.tv_sec + (double)stx.stx_btime.tv_nsec / 1e9, false);
        return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "birthtime is unimplemented on this filesystem");
    }
#else
    (void)path;
#endif
    return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "birthtime() function is unimplemented on this machine");
}
/* File::Stat#birthtime — the stat was taken from a path we no longer hold, so
 * re-query it by the path recorded at construction (absent → unimplemented). */
static RESULT korb_m_stat_birthtime(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value pv = korb_ivar_get(c, KORB_REF_GET(self), korb_stat_iv(c, "@__path"));
    char pb[4096];
    if (!KORB_STRING_P(pv) || !korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "birthtime() function is unimplemented on this machine");
    return korb_birthtime_of(c, slots, pb);
}
static RESULT korb_m_stat_ftype(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; const mode_t m = (mode_t)korb_stat_field(c, KORB_REF_GET(self), "@__mode");
    const char *t = S_ISDIR(m) ? "directory" : S_ISCHR(m) ? "characterSpecial" : S_ISBLK(m) ? "blockSpecial"
                  : S_ISFIFO(m) ? "fifo" : S_ISLNK(m) ? "link" : S_ISSOCK(m) ? "socket" : S_ISREG(m) ? "file" : "unknown";
    return korb_str_new(c, slots, t, (uint32_t)strlen(t));
}
static RESULT korb_m_stat_spaceship(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; const korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_OBJECT_P(o)) return RESULT_OK(KORB_NIL);
    const korb_sword_t m1 = korb_stat_field(c, KORB_REF_GET(self), "@__mtime"), m2 = korb_stat_field(c, o, "@__mtime");
    return RESULT_OK(LONG2FIX(m1 < m2 ? -1 : m1 > m2 ? 1 : 0));
}
/* A path argument: a String as is, otherwise #to_path then #to_str (CRuby's
 * FilePathValue).  Dispatches → may GC, so the caller must re-read its korb_values. */
static RESULT korb_file_path_arg(CTX *c, korb_value *slots, korb_value *v) {
    if (KORB_STRING_P(*v) && UNLIKELY(c->vm->enc_internal != UINT32_MAX)) *v = UNWRAP(korb_path_to_os(c, slots, *v));
    if (LIKELY(KORB_STRING_P(*v))) { CHECK(korb_path_enc_check(c, slots, *v)); CHECK(korb_path_nul_check(c, slots, *v)); return RESULT_OK(KORB_TRUE); }
    const char *const cls = korb_coerce_name(c, *v);       /* the class name (interned), captured before dispatch */
    static const char *const conv[2] = { "to_path", "to_str" };
    static const uint32_t convlen[2] = { 7, 6 };
    for (int i = 0; i < 2; i++) {
        korb_value recv = *v;
        const uint32_t mid = korb_intern(c->vm, conv[i], convlen[i]);
        if (!(KORB_OBJECT_P(recv) && korb_responds_to_coerce_p(c, slots, &recv, mid))) continue;
        slots[0] = recv;
        const RESULT pr = korb_send(c, slots + 1, mid, 0, 0);
        if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
        *v = pr.value;
        if (UNLIKELY(!KORB_STRING_P(*v) && (*v != KORB_NIL || i == 1)))   /* the wrong type (nil from #to_str too): #to_str names itself, #to_path's result goes through StringValue (CRuby) */
            return i == 1 ? korb_raise(c, slots + 1, KORB_E_TYPE, 0, "can't convert %s into String (%s#%s gives %s)", cls, cls, conv[i], korb_coerce_name(c, *v))
                          : korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, *v));
        if (KORB_STRING_P(*v)) { slots[0] = *v; CHECK(korb_path_enc_check(c, slots + 1, slots[0])); CHECK(korb_path_nul_check(c, slots + 1, slots[0])); *v = slots[0]; return RESULT_OK(KORB_TRUE); }
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, *v));   /* nil / true / false by value (CRuby) */
}

/* File.stat(path) / File.lstat(path) → a File::Stat. */
static RESULT korb_file_stat_impl(CTX *c, korb_value *slots, korb_slice a, bool is_l) {
    char pb[4096];
    korb_value pv = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;   /* also rejects a non-ASCII-compatible path */
    if (!korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    struct stat st;
    if ((is_l ? lstat(pb, &st) : stat(pb, &st)) != 0) return korb_raise_errno(c, slots, errno, is_l ? "rb_file_s_lstat" : "rb_file_s_stat", pb);
    return korb_stat_make_path(c, slots, &st, pb);
}
static RESULT korb_m_file_stat(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)self; return korb_file_stat_impl(c, slots, a, false); }
static RESULT korb_m_file_lstat(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_file_stat_impl(c, slots, a, true); }
/* rb_stat's rb_check_io: an object whose #to_io answers a non-IO is its own TypeError (the error path only; a good IO falls through). */
static RESULT korb_file_check_to_io(CTX *c, korb_value *slots, korb_slice a) {
    const korb_value pv = KORB_SLICE_GET(a, 0);
    const uint32_t to_io = korb_intern_lit(c->vm, "to_io", 5);
    if (KORB_STRING_P(pv) || !KORB_OBJECT_P(pv) || !korb_responds_to(c, pv, to_io)) return RESULT_OK(KORB_NIL);
    slots[0] = pv;
    const RESULT ir = korb_send_impl(c, slots + 1, to_io, 0, 0, NULL, NULL, NULL);
    if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
    if (UNLIKELY(!KORB_OBJECT_P(ir.value) || korb_io_rep(c, ir.value) == NULL))
        return korb_raise_conv_mismatch(c, slots + 1, slots[0], ir.value, "IO", "to_io");
    return RESULT_OK(KORB_NIL);
}
/* File.atime/ctime/mtime(path) → the corresponding Time (via stat). */
static RESULT korb_file_time_impl(CTX *c, korb_value *slots, korb_slice a, int which) {
    char pb[4096];
    CHECK(korb_file_check_to_io(c, slots, a));
    korb_value pv = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;   /* #to_path / #to_str */
    if (!korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    struct stat st;
    if (stat(pb, &st) != 0) return korb_raise_errno(c, slots, errno, which == 0 ? "rb_file_s_atime" : which == 1 ? "rb_file_s_ctime" : "rb_file_s_mtime", pb);
    const struct timespec ts = which == 0 ? st.st_atim : which == 1 ? st.st_ctim : st.st_mtim;
    /* the sub-second part is what File.mtime "with microseconds" checks */
    return korb_time_make_ns(c, slots, korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4)),
                             (double)ts.tv_sec, ts.tv_nsec, false);
}
/* File.truncate(path, len) → 0 (resize the file). */
static RESULT korb_m_file_truncate(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; char pb[4096];
    korb_value pv = KORB_SLICE_GET(a, 0);
    CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv;
    if (!korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    korb_sword_t len;
    CHECK(korb_num2long(c, slots + 1, KORB_SLICE_GET(a, 1), &len));   /* NUM2OFFT */
    if (truncate(pb, (off_t)len) != 0) return korb_raise_errno(c, slots, errno, "rb_file_s_truncate", pb);
    return RESULT_OK(LONG2FIX(0));
}
/* File.absolute_path?(path) → true iff `path` is an absolute path. */
static RESULT korb_m_file_abs_path_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    korb_value pv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(pv))) { CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv; }   /* #to_path / #to_str */
    const KorbString *const s = VAL2STR(pv);
    if (UNLIKELY(memchr(korb_str_ptr(s), '\0', s->len) != NULL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "path name contains null byte");
    return RESULT_OK((s->len > 0 && korb_str_ptr(s)[0] == '/') ? KORB_TRUE : KORB_FALSE);
}
/* File.birthtime(path) — statx's birth time (NotImplementedError without it). */
static RESULT korb_m_file_birthtime(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; char pb[4096];
    CHECK(korb_file_check_to_io(c, slots, a));
    korb_value pv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(pv))) { CHECK(korb_file_path_arg(c, slots, &pv)); slots[0] = pv; }
    if (!korb_file_pathbuf(c->vm, pv, pb, sizeof pb))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into String");
    struct stat st;                                    /* ENOENT etc. surface as CRuby's errno */
    if (stat(pb, &st) != 0) return korb_raise_errno(c, slots, errno, "rb_file_s_birthtime", pb);
    return korb_birthtime_of(c, slots + 1, pb);
}
static RESULT korb_m_file_atime(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_file_time_impl(c, slots, a, 0); }
static RESULT korb_m_file_ctime(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_file_time_impl(c, slots, a, 1); }
static RESULT korb_m_file_mtime(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_file_time_impl(c, slots, a, 2); }

/* Dir.pwd → getcwd; Dir.exist?(path) → stat + S_ISDIR. */
static RESULT korb_m_dir_pwd(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    char buf[8192];
    if (!getcwd(buf, sizeof buf)) return RESULT_OK(KORB_NIL);
    return korb_str_new(c, slots, buf, (uint32_t)strlen(buf));
}
static RESULT korb_m_dir_exist_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; return korb_m_file_stat_pred(c, slots, a, 2);
}
/* the sole String path arg as a NUL-terminated cstr (TypeError otherwise). */
ARO_BORROW static const char *korb_path_arg(CTX *c, korb_value *slots, korb_slice a, RESULT *err) {
    const RESULT pr = korb_path_coerce(c, slots, a, 0);   /* String / #to_path / #to_str */
    if (UNLIKELY(pr.state != KORB_NORMAL)) { *err = pr; return NULL; }
    err->state = KORB_NORMAL; uint32_t plen; const char *const ps = korb_str_cstr_len(pr.value, &plen);
    return ps;
}
/* mode argument: nil → 0777, else Integer / #to_int. */
static RESULT korb_dir_mode_arg(CTX *c, korb_value *slots, korb_value mv, long *mode) {
    if (mv == KORB_NIL) { *mode = 0777; return RESULT_OK(KORB_NIL); }
    unsigned int u;
    CHECK(korb_num2uint(c, slots, mv, &u));         /* NUM2MODET */
    *mode = (long)u;
    return RESULT_OK(KORB_NIL);
}
/* mkdir that accepts an existing directory (parents: true). */
static int korb_makedirs_1(const char *const p, const mode_t m) {
    if (mkdir(p, m) == 0) return 0;
    if (errno != EEXIST) return -1;
    struct stat st;
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) return 0;
    errno = EEXIST;
    return -1;
}
/* mkdir -p on the writable copy path[0, len); only the last component gets mode (CRuby nogvl_makedirs). */
static int korb_makedirs(char *const path, const size_t len, const mode_t mode) {
    char *pend = path + len;
    while (pend > path + 1 && pend[-1] == '/') pend--;
    const char pend_ch = *pend; *pend = '\0';
    char *const root = path + strspn(path, "/");
    char *p = pend;
    int ret = korb_makedirs_1(path, mode);
    while (ret != 0 && errno == ENOENT) {
        char *q = p;
        while (q > root && q[-1] != '/') q--;
        if (q == root) break;
        while (q > root && q[-1] == '/') q--;
        p = q;
        const char sep = *p; *p = '\0';
        ret = korb_makedirs_1(path, 0777);
        *p = sep;
    }
    while (ret == 0 && p < pend) {
        while (p < pend && *p == '/') p++;
        while (p < pend && *p != '/') p++;
        const char sep = *p; *p = '\0';
        ret = korb_makedirs_1(path, p < pend ? 0777 : mode);
        *p = sep;
    }
    const int e = errno;
    *pend = pend_ch;
    errno = e;
    return ret;
}
/* Dir.mkdir(path[, mode], perm: mode, parents: false) → 0 (raises on failure). */
static RESULT korb_m_dir_mkdir(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    static const char *const kwn[] = { "perm", "parents" };
    korb_value kwv[2] = { KORB_NIL, KORB_NIL }; uint32_t npos, has; bool parents = false;
    CHECK(korb_fs_kwargs(c, slots, a, &npos, kwn, 2, kwv, &has));
    KORB_ARGC_CHECK(c, slots, npos, 1, 2);
    long mode = 0777;
    slots[0] = kwv[1];                                 /* parents: rooted across #to_int of the mode */
    if (has & 1u) CHECK(korb_dir_mode_arg(c, slots + 1, kwv[0], &mode));
    else if (npos >= 2) CHECK(korb_dir_mode_arg(c, slots + 1, KORB_SLICE_GET(a, 1), &mode));
    if (has & 2u) CHECK(korb_fs_bool(c, slots + 1, "parents", slots[0], &parents));
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    if (parents) {
        const size_t len = strlen(path);
        char *const buf = malloc(len + 1);
        if (!buf) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "failed to allocate memory");
        memcpy(buf, path, len + 1);                    /* path is an interior pointer; the raise may move it */
        const int r = korb_makedirs(buf, len, (mode_t)mode);
        const int e = errno;
        RESULT rr = RESULT_OK(LONG2FIX(0));
        if (r != 0) rr = korb_raise_errno(c, slots, e, "dir_s_mkdir", buf);
        free(buf);
        return rr;
    }
    if (mkdir(path, (mode_t)mode) != 0) return korb_raise_errno(c, slots, errno, "dir_s_mkdir", path);
    return RESULT_OK(LONG2FIX(0));
}
/* rmdir path and then each parent in turn (CRuby nogvl_rmdirs); the writable copy is truncated in place. */
static int korb_rmdirs(char *const path, const size_t len, const bool ignore_parents) {
    char *p = path + len;
    const char *const root = path + strspn(path, "/");
    int ret = rmdir(path);
    while (ret == 0) {
        const char *q = root, *last = NULL;            /* first slash of the last separator run that has a name after it */
        while (q < p) {
            if (*q == '/') { const char *const s = q; while (q < p && *q == '/') q++; if (q >= p) break; last = s; }
            else q++;
        }
        if (!last) break;
        p = path + (last - path);
        if (p == path + 1 && path[0] == '.') break;
        const char sep = *p; *p = '\0';
        ret = rmdir(path);
        const int e = errno;
        *p = sep;
        errno = e;
        if (ret < 0 && ignore_parents && (e == ENOTEMPTY || e == EEXIST || e == ENOENT)) return 0;
    }
    return ret;
}
/* Dir.rmdir(path, parents: false, ignore_non_empty: false) → 0 (raises on failure). */
static RESULT korb_m_dir_rmdir(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    static const char *const kwn[] = { "parents", "ignore_non_empty" };
    korb_value kwv[2] = { KORB_NIL, KORB_NIL }; uint32_t npos, has; bool parents = false, ignore = false, ignore_parents = false;
    CHECK(korb_fs_kwargs(c, slots, a, &npos, kwn, 2, kwv, &has));
    KORB_ARGC_CHECK(c, slots, npos, 1, 1);
    if (has & 2u) {
        const korb_value iv = kwv[1];
        ignore = (iv == KORB_TRUE);
        ignore_parents = SYMBOL_P(iv) && strcmp(korb_sym_name(c->vm, SYM2ID(iv)), "parents") == 0;
        if (!ignore && !ignore_parents && iv != KORB_FALSE) {
            char *ib = NULL; size_t il = 0;
            FILE *const ms = open_memstream(&ib, &il);
            if (ms) { korb_fprint_inspect_s(c, slots, ms, iv); fclose(ms); }
            const RESULT er = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true, false or :parents as ignore_non_empty: %s", ib ? ib : "");
            free(ib);
            return er;
        }
    }
    if (has & 1u) CHECK(korb_fs_bool(c, slots, "parents", kwv[0], &parents));
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    const size_t len = strlen(path);
    char *const buf = malloc(len + 1);
    if (!buf) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "failed to allocate memory");
    memcpy(buf, path, len + 1);                        /* path is an interior pointer; the raise may move it */
    const int r = parents ? korb_rmdirs(buf, len, ignore_parents) : rmdir(buf);
    const int e = errno;
    RESULT rr = RESULT_OK(LONG2FIX(0));
    if (r < 0 && !(ignore && (e == ENOTEMPTY || e == EEXIST))) rr = korb_raise_errno(c, slots, e, "dir_s_rmdir", buf);
    free(buf);
    return rr;
}
/* Dir.entries(path) [with_dots] / Dir.children(path) [without]. */
/* `encoding:` from a trailing kwargs Hash → encoding index, UINT32_MAX if absent. */
static RESULT korb_dir_enc_kw(CTX *c, korb_value *slots, korb_value h, uint32_t *out) {
    *out = UINT32_MAX;
    const korb_value enc_sym = ID2SYM(korb_intern_lit(c->vm, "encoding", 8));
    for (uint32_t i = 0; i < VAL2HASH(h)->len; i++) {        /* encoding: is the only keyword */
        const korb_value k = korb_hash_pairs(VAL2HASH(h))[2 * i];
        if (UNLIKELY(k != enc_sym)) {
            if (SYMBOL_P(k)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
        }
    }
    const int32_t ix = korb_hash_find(VAL2HASH(h), enc_sym);
    if (ix < 0) return RESULT_OK(KORB_NIL);
    const korb_value v = korb_hash_pairs(VAL2HASH(h))[2 * ix + 1];
    if (v == KORB_NIL) return RESULT_OK(KORB_NIL);
    char nm[64];
    const bool by_name = KORB_STRING_P(v);
    slots[1] = v;                                             /* rooted for Encoding.find below */
    CHECK(korb_open_enc_name(c, slots + 2, v, nm, sizeof nm));
    if (by_name) {                                            /* a name no encoding has: Encoding.find raises ArgumentError */
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
        CHECK(korb_send(c, slots + 2, korb_intern_lit(c->vm, "find", 4), 0, 1));
    }
    if (nm[0]) *out = korb_enc_index_for_name(c->vm, nm);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_dir_list(CTX *c, korb_value *slots, korb_slice a, bool with_dots) {
    /* a trailing kwargs Hash carries `encoding:`, which names the result strings'
     * encoding — the listing itself is the same either way */
    uint32_t enc = UINT32_MAX;
    if (KORB_SLICE_LEN(a) >= 2 && korb_kwargs_hash_p(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1))) {   /* a braced Hash is a positional argument */
        CHECK(korb_dir_enc_kw(c, slots, KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1), &enc));
        a = KORB_SLICE_MAKE(a.p, KORB_SLICE_LEN(a) - 1);
    }
    if (UNLIKELY(KORB_SLICE_LEN(a) != 1))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1)", KORB_SLICE_LEN(a));
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    DIR *d = opendir(path);
    char pcopy[PATH_MAX]; const char *rp;
    if (!d && (rp = korb_gc_for_fd_path(c, slots, errno, path, pcopy, sizeof pcopy)) != NULL) { path = rp; d = opendir(path); }
    if (!d) return korb_raise_errno(c, slots, errno, "dir_initialize", path);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 16));
    korb_ref arr = KORB_REF_AT(&slots[0]);
    /* names come from the OS: the `encoding:` option (or the locale) says what
     * they are, Encoding.default_internal says what they must become */
    const uint32_t from = (enc == UINT32_MAX) ? c->vm->enc_external : enc;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (!with_dots && (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)) continue;
        if (korb_ext_str_new(c, slots + 1, ent->d_name, (uint32_t)strlen(ent->d_name), from).state != KORB_NORMAL) break;
        if (korb_ary_push_val(c, slots + 2, arr, slots[1]).state != KORB_NORMAL) break;
    }
    closedir(d);
    return RESULT_OK(KORB_REF_GET(arr));
}
/* Dir.chroot(path) → 0 (needs privileges; EPERM otherwise) */
static RESULT korb_m_dir_chroot(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    char pb[PATH_MAX];
    snprintf(pb, sizeof pb, "%s", path);               /* stack copy: chroot(2) after any GC */
    if (chroot(pb) != 0) return korb_raise_errno(c, slots, errno, "dir_s_chroot", pb);
    return RESULT_OK(LONG2FIX(0));
}
static RESULT korb_m_dir_entries(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { (void)self; return korb_dir_list(c, slots, a, true); }
static RESULT korb_m_dir_children(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; return korb_dir_list(c, slots, a, false); }

/* --- Dir instance objects (Dir.open / Dir.new / #read / #each / …) ---
 * A Dir reads all its entries eagerly at open into an @__dir_entries array and
 * keeps a cursor @__dir_pos; @__dir_path holds the path.  No live DIR* handle,
 * so nothing to GC-scan and #close is a no-op. */
static uint32_t korb_dir_ents_id(CTX *c) { return korb_intern_lit(c->vm, "__dir_entries", 13); }
static uint32_t korb_dir_pos_id(CTX *c)  { return korb_intern_lit(c->vm, "__dir_pos", 9); }
static uint32_t korb_dir_path_id(CTX *c) { return korb_intern_lit(c->vm, "__dir_path", 10); }
/* #close only marks the object: the entries were read at open, but every cursor
 * operation must still fail afterwards the way a live DIR* would. */
/* spelled with the '@' the siblings omit: prelude's Dir#fileno checks it too */
static uint32_t korb_dir_closed_id(CTX *c) { return korb_intern_lit(c->vm, "@__dir_closed", 13); }
/* Dir#fileno opens an fd on the path lazily (@__dir_fd, the prelude): closing the Dir closes it. */
static RESULT korb_dir_mark_closed(CTX *c, korb_value *slots, korb_ref dir) {
    const korb_value fd = korb_ivar_get(c, KORB_REF_GET(dir), ID2SYM(korb_intern_lit(c->vm, "@__dir_fd", 9)));
    if (FIXNUM_P(fd)) {
        const int cr = close((int)FIX2LONG(fd));
        const int ce = errno;
        CHECK(korb_ivar_set(c, slots, dir, ID2SYM(korb_intern_lit(c->vm, "@__dir_fd", 9)), KORB_NIL));
        if (cr != 0 && ce == EBADF) {                  /* another Dir (Dir.for_fd) closed it first */
            CHECK(korb_ivar_set(c, slots, dir, ID2SYM(korb_dir_closed_id(c)), KORB_TRUE));
            return korb_raise_errno(c, slots, ce, NULL, "closedir");
        }
    }
    return korb_ivar_set(c, slots, dir, ID2SYM(korb_dir_closed_id(c)), KORB_TRUE);
}
static bool korb_dir_closed_p(CTX *c, korb_value s) { return korb_ivar_get(c, s, ID2SYM(korb_dir_closed_id(c))) == KORB_TRUE; }
#define KORB_DIR_CHECK_OPEN(c, slots, self)                                            \
    do { if (UNLIKELY(korb_dir_closed_p((c), KORB_REF_GET(self))))                    \
             return korb_raise((c), (slots), KORB_E_IOERROR, 0, "closed directory"); } while (0)
/* Read `path` into the cursor ivars of an existing Dir (or subclass) instance. */
/* a failed Dir.open/new names the path in the message, in the path's own encoding */
static RESULT korb_dir_open_err(CTX *c, korb_value *slots, const int e, const char *path, const uint32_t enc) {
    RESULT r = korb_raise_errno(c, slots, e, "dir_initialize", path);
    if (enc != UINT32_MAX && LIKELY(KORB_EXC_P(r.value)) && KORB_STRING_P(VAL2EXC(r.value)->msg))
        KORB_STR_ENC_SET(VAL2EXC(r.value)->msg, enc);
    return r;
}
/* aenc: the path argument's encoding (UINT32_MAX: not a String), taken by the caller before anything allocates */
static RESULT korb_dir_fill(CTX *c, korb_value *slots, korb_ref obj, const char *path, uint32_t plen, uint32_t enc,
                            const uint32_t aenc) {
    DIR *d = opendir(path);
    char pcopy[PATH_MAX]; const char *rp;
    if (!d && (rp = korb_gc_for_fd_path(c, slots, errno, path, pcopy, sizeof pcopy)) != NULL) { path = rp; d = opendir(path); }
    if (!d) return korb_dir_open_err(c, slots, errno, path, aenc);
    slots[0] = UNWRAP(korb_ary_new(c, slots, 16));            /* entries (rooted) */
    /* names come from the OS: the `encoding:` option (or the locale) says what
     * they are, Encoding.default_internal says what they must become */
    const uint32_t from = (enc == UINT32_MAX) ? c->vm->enc_external : enc;   /* rb_filesystem_encoding: the external one */
    { korb_ref arr = KORB_REF_AT(&slots[0]); struct dirent *ent;
      while ((ent = readdir(d)) != NULL) {
        if (korb_ext_str_new(c, slots + 1, ent->d_name, (uint32_t)strlen(ent->d_name), from).state != KORB_NORMAL) break;
        if (korb_ary_push_val(c, slots + 2, arr, slots[1]).state != KORB_NORMAL) break;
      } }
    closedir(d);
    slots[1] = UNWRAP(korb_str_new(c, slots + 2, path, plen));   /* path (rooted) */
    CHECK(korb_ivar_set(c, slots + 2, obj, ID2SYM(korb_dir_ents_id(c)), slots[0]));
    CHECK(korb_ivar_set(c, slots + 2, obj, ID2SYM(korb_dir_path_id(c)), slots[1]));
    CHECK(korb_ivar_set(c, slots + 2, obj, ID2SYM(korb_dir_pos_id(c)),  LONG2FIX(0)));
    return RESULT_OK(KORB_REF_GET(obj));
}
/* Build a Dir instance over `path` (rooted in the caller's slots on return). */
static RESULT korb_dir_make(CTX *c, korb_value *slots, korb_value cls, const char *path, uint32_t plen, uint32_t enc,
                            const uint32_t aenc) {
    if (!KORB_CLASS_P(cls)) cls = korb_const_get(c->vm, korb_intern_lit(c->vm, "Dir", 3));
    slots[0] = UNWRAP(korb_obj_new(c, slots + 1, cls));          /* the Dir (rooted); a subclass keeps its class */
    return korb_dir_fill(c, slots + 1, KORB_REF_AT(&slots[0]), path, plen, enc, aenc);
}
/* Dir#initialize(path) — Dir.new goes through the C builder, but Marshal's 'd'
 * record and a subclass's own #initialize need this entry point. */
static RESULT korb_m_dir_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t denc = UINT32_MAX;
    if (KORB_SLICE_LEN(a) >= 2 && KORB_HASH_P(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1))) {
        CHECK(korb_dir_enc_kw(c, slots, KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1), &denc));
        a = KORB_SLICE_MAKE(a.p, KORB_SLICE_LEN(a) - 1);
    }
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    char pbuf[4096]; size_t pl = strlen(path); if (pl >= sizeof pbuf) pl = sizeof pbuf - 1;
    memcpy(pbuf, path, pl); pbuf[pl] = '\0';                     /* path is a movable interior ptr */
    CHECK(korb_dir_fill(c, slots, self, pbuf, (uint32_t)pl, denc,
                        KORB_STRING_P(KORB_SLICE_GET(a, 0)) ? KORB_STR_ENC(KORB_SLICE_GET(a, 0)) : UINT32_MAX));
    if (KORB_STRING_P(KORB_SLICE_GET(a, 0))) {                  /* #to_path answers in the argument's encoding */
        const korb_value pv = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_dir_path_id(c)));
        if (KORB_STRING_P(pv)) KORB_STR_ENC_SET(pv, KORB_STR_ENC(KORB_SLICE_GET(a, 0)));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* Dir.new(path) / Dir.open(path) [ { |dir| } ] */
/* Dir.open's block tail: yield the directory, then close it whatever happened. */
static RESULT korb_dir_open_yield(CTX *c, korb_value *slots, korb_ref dir,
                                  struct Node *block, korb_value *def_env, korb_value *captured_self) {
    slots[0] = KORB_REF_GET(dir);                               /* Dir.open(block) → block value, dir closed after */
    RESULT br = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
    slots[0] = br.value;                                         /* root across the ivar write (raised value included) */
    const RESULT cr = korb_dir_mark_closed(c, slots + 1, dir);
    br.value = slots[0];
    if (br.state != KORB_NORMAL) return br;
    CHECK(cr);
    return br;
}
/* Dir.open — CRuby's dir_s_open allocates the receiver class and runs Dir's own
 * C #initialize, so a subclass's #initialize does NOT run here (only Dir.new,
 * which goes through Class#new, reaches it). */
static RESULT korb_m_dir_open(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *captured_self) {
    uint32_t denc = UINT32_MAX;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1)) &&
        (KORB_SLICE_LEN(a) >= 2 || korb_kwargs_hash_p(KORB_SLICE_GET(a, 0)))) {
        CHECK(korb_dir_enc_kw(c, slots, KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1), &denc));
        a = KORB_SLICE_MAKE(a.p, KORB_SLICE_LEN(a) - 1);
    }
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 1);
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    char pbuf[4096]; size_t pl = strlen(path); if (pl >= sizeof pbuf) pl = sizeof pbuf - 1;
    memcpy(pbuf, path, pl); pbuf[pl] = '\0';                     /* path is a movable interior ptr */
    slots[0] = UNWRAP(korb_dir_make(c, slots, KORB_REF_GET(self), pbuf, (uint32_t)pl, denc,
                                    KORB_STRING_P(KORB_SLICE_GET(a, 0)) ? KORB_STR_ENC(KORB_SLICE_GET(a, 0)) : UINT32_MAX));
    korb_ref dir = KORB_REF_AT(&slots[0]);
    if (KORB_STRING_P(KORB_SLICE_GET(a, 0))) {                  /* #to_path answers in the argument's encoding */
        const korb_value pv = korb_ivar_get(c, KORB_REF_GET(dir), ID2SYM(korb_dir_path_id(c)));
        if (KORB_STRING_P(pv)) KORB_STR_ENC_SET(pv, KORB_STR_ENC(KORB_SLICE_GET(a, 0)));
    }
    if (block == NULL) return RESULT_OK(KORB_REF_GET(dir));
    return korb_dir_open_yield(c, slots + 1, dir, block, def_env, captured_self);
}
/* Dir.new(path) — Class#new, so a subclass's own #initialize runs (`super`
 * reaches Dir#initialize) and a block is ignored, unlike Dir.open. */
static RESULT korb_m_dir_s_new(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               struct Node *block, korb_value *def_env, korb_value *cself) {
    (void)block; (void)def_env; (void)cself;
    if (UNLIKELY(korb_sub_overrides_init_p(c, KORB_REF_GET(self),
                                           korb_const_get(c->vm, korb_intern_lit(c->vm, "Dir", 3))))) {
        slots[0] = UNWRAP(korb_obj_new(c, slots, KORB_REF_GET(self)));   /* a Dir is all ivars */
        return korb_sub_new_init(c, slots + 1, KORB_REF_AT(&slots[0]), a, NULL, NULL, NULL);
    }
    return korb_m_dir_open(c, slots, self, a, NULL, NULL, NULL);
}
static const KorbArray *korb_dir_ents(CTX *c, korb_value self) { const korb_value e = korb_ivar_get(c, self, ID2SYM(korb_dir_ents_id(c))); return KORB_ARRAY_P(e) ? VAL2ARY(e) : NULL; }
/* Dir#read → next entry name (advancing the cursor), or nil at end. */
static RESULT korb_m_dir_read(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_DIR_CHECK_OPEN(c, slots, self); const korb_value s = KORB_REF_GET(self);
    const KorbArray *ents = korb_dir_ents(c, s); if (!ents) return RESULT_OK(KORB_NIL);
    const korb_value posv = korb_ivar_get(c, s, ID2SYM(korb_dir_pos_id(c)));
    const korb_sword_t pos = FIXNUM_P(posv) ? FIX2LONG(posv) : 0;
    if (pos < 0 || (uint32_t)pos >= ents->len) return RESULT_OK(KORB_NIL);
    slots[0] = korb_ary_ptr(ents)[pos];                          /* the entry (rooted) */
    CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(korb_dir_pos_id(c)), LONG2FIX(pos + 1)));
    return RESULT_OK(slots[0]);
}
/* Dir#each { |name| } → self (Enumerator over entries if no block). */
static RESULT korb_m_dir_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)a; KORB_DIR_CHECK_OPEN(c, slots, self); const korb_value s = KORB_REF_GET(self);
    const korb_value ev = korb_ivar_get(c, s, ID2SYM(korb_dir_ents_id(c)));
    if (block == NULL) return korb_enum_new(c, slots, KORB_ARRAY_P(ev) ? ev : KORB_NIL, KORB_NIL);
    slots[0] = KORB_ARRAY_P(ev) ? ev : KORB_NIL;                 /* root the entries array */
    if (!KORB_ARRAY_P(slots[0])) return RESULT_OK(KORB_REF_GET(self));
    const uint32_t n = VAL2ARY(slots[0])->len;
    for (uint32_t i = 0; i < n; i++) {
        slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[i];           /* re-read: yield may GC */
        RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        KORB_DIR_CHECK_OPEN(c, slots + 2, self);              /* the next readdir of a Dir the block closed */
    }
    /* the walk consumed the directory: #read afterwards is at EOF (CRuby) */
    CHECK(korb_ivar_set(c, slots + 1, self, ID2SYM(korb_dir_pos_id(c)), LONG2FIX(n)));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_dir_path(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a; return RESULT_OK(korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_dir_path_id(c))));
}
/* Dir#inspect -> "#<Dir:/etc>" (CRuby dir.c: the REAL class name, and the path
 * survives #close).  Without a path (an uninitialized Dir) CRuby falls back to
 * #to_s, which is Object's. */
static RESULT korb_m_dir_inspect(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value pv = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_dir_path_id(c)));
    if (!KORB_STRING_P(pv)) return korb_send_impl(c, slots, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
    char nm[192];
    korb_cvar_class_name(c, korb_dispatch_class(c, KORB_REF_GET(self)), nm, sizeof nm);
    slots[0] = pv;                                   /* root the path across the alloc below */
    const KorbString *const ps = VAL2STR(slots[0]);
    const size_t need = strlen(nm) + ps->len + 5;    /* "#<" ":" ">" NUL */
    char *const buf = malloc(need);
    if (buf == NULL) { fprintf(stderr, "koruby: out of memory (Dir#inspect)\n"); abort(); }
    int n = snprintf(buf, need, "#<%s:%.*s>", nm, (int)ps->len, korb_str_ptr(ps));
    if (n < 0) n = 0;
    const RESULT r = korb_str_new(c, slots + 1, buf, (uint32_t)n);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) {               /* CRuby's buffer is ASCII-8BIT until a non-ASCII path joins it */
        const KorbString *const ps2 = VAL2STR(slots[0]);
        const unsigned char *const pp = (const unsigned char *)korb_str_ptr(ps2);
        bool ascii = true;
        for (uint32_t i = 0; i < ps2->len && ascii; i++) ascii = pp[i] < 0x80;
        KORB_STR_ENC_SET(r.value, ascii ? KORB_ENC_BINARY : KORB_STR_ENC(slots[0]));
    }
    return r;
}
static RESULT korb_m_dir_pos(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_DIR_CHECK_OPEN(c, slots, self); const korb_value p = korb_ivar_get(c, KORB_REF_GET(self), ID2SYM(korb_dir_pos_id(c)));
    return RESULT_OK(FIXNUM_P(p) ? p : LONG2FIX(0));
}
static RESULT korb_m_dir_rewind(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_DIR_CHECK_OPEN(c, slots, self); CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_dir_pos_id(c)), LONG2FIX(0)));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_dir_seek(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_DIR_CHECK_OPEN(c, slots, self);
    const korb_value nv = KORB_SLICE_GET(a, 0);
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_dir_pos_id(c)), FIXNUM_P(nv) ? nv : LONG2FIX(0)));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_dir_pos_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_DIR_CHECK_OPEN(c, slots, self);
    const korb_value nv = KORB_SLICE_GET(a, 0);
    CHECK(korb_ivar_set(c, slots, self, ID2SYM(korb_dir_pos_id(c)), FIXNUM_P(nv) ? nv : LONG2FIX(0)));
    return RESULT_OK(KORB_SLICE_GET(a, 0));              /* the ivar store may GC */
}
static RESULT korb_m_dir_close(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;                                     /* closing twice is not an error (CRuby) */
    CHECK(korb_dir_mark_closed(c, slots, self));
    return RESULT_OK(KORB_NIL);
}
/* Dir#children / #each_child — entries excluding "." and "..". */
static RESULT korb_m_dir_i_children(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; KORB_DIR_CHECK_OPEN(c, slots, self);
    const KorbArray *ents = korb_dir_ents(c, KORB_REF_GET(self));
    const uint32_t n = ents ? ents->len : 0;                 /* read len BEFORE korb_ary_new GCs `ents` away */
    slots[0] = UNWRAP(korb_ary_new(c, slots, n));
    if (n == 0) return RESULT_OK(slots[0]);
    korb_ref out = KORB_REF_AT(&slots[0]);
    for (uint32_t i = 0; i < n; i++) {
        const KorbArray *e = korb_dir_ents(c, KORB_REF_GET(self));   /* re-read: push GCs */
        const korb_value nm = korb_ary_ptr(e)[i];
        if (KORB_STRING_P(nm)) { const KorbString *s = VAL2STR(nm);
            if ((s->len == 1 && korb_str_ptr(s)[0] == '.') || (s->len == 2 && korb_str_ptr(s)[0] == '.' && korb_str_ptr(s)[1] == '.')) continue; }
        slots[1] = nm; CHECK(korb_ary_push_val(c, slots + 2, out, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(out));
}
/* ---- Dir.glob --------------------------------------------------------------
 *
 * A directory walk rather than glob(3): Ruby's `**` (recursive), its dotfile
 * rules and the `base:` option have no POSIX equivalent.  The pattern is split
 * on '/' into segments matched one directory level at a time; a "**" segment
 * that is followed by a '/' consumes zero or more directory levels.
 *
 * Results are relative to `base` (the process cwd when there is none), which is
 * what CRuby returns, so the walk keeps the result path and the filesystem path
 * separate. */
struct korb_glob {
    CTX *c;
    korb_ref arr;                     /* the result array (rooted by the caller) */
    int fnm;                           /* fnmatch(3) flags */
    bool dotmatch;
    const char *base;                  /* "" = the process cwd */
    bool has_base;                     /* an explicit base: is itself a double-star hit, spelled "/" */
    const korb_value *link;            /* the caller's link cell: where a sys_warning is positioned */
    char *tmp;                         /* PATH_MAX: a level's fs paths, dead by its recursion (a frame each would be 16 KB) */
};

/* the filesystem path for a result path (which is relative to base) */
static void korb_glob_fspath(const struct korb_glob *g, const char *rel, char *out, size_t outsz) {
    if (g->base[0] == '\0') snprintf(out, outsz, "%s", rel[0] ? rel : ".");
    else if (rel[0] == '\0')  snprintf(out, outsz, "%s", g->base);
    else                      snprintf(out, outsz, "%s/%s", g->base, rel);
}

static __attribute__((noinline)) bool korb_glob_isdir(const struct korb_glob *g, const char *rel) {   /* its buffer out of korb_glob_walk's frame */
    char fp[PATH_MAX]; korb_glob_fspath(g, rel, fp, sizeof fp);
    struct stat st;
    return stat(fp, &st) == 0 && S_ISDIR(st.st_mode);
}

/* A failed lstat / stat of a looked-up path, other than its absence, is CRuby's sys_warning ($VERBOSE only):
 * `do_lstat: dir/x: Permission denied`. */
static RESULT korb_glob_stat_warn(struct korb_glob *g, korb_value *slots, const char *what, const char *rel, const int err) {
    if (err == ENOENT || err == ENOTDIR) return RESULT_OK(KORB_NIL);
    if (korb_const_get(g->c->vm, korb_intern_lit(g->c->vm, "$VERBOSE", 8)) != KORB_TRUE) return RESULT_OK(KORB_NIL);
    char fp[PATH_MAX]; korb_glob_fspath(g, rel, fp, sizeof fp);
    return korb_warn_caller_r(g->c, slots, g->link, "%s: %s: %s", what, fp, strerror(err));
}
static RESULT korb_glob_emit(struct korb_glob *g, korb_value *slots, const char *rel, bool dir_only) {
    char buf[PATH_MAX];
    if (dir_only) snprintf(buf, sizeof buf, "%s/", rel);      /* empty rel becomes "./", for a dot double-star */
    else if (rel[0] == '\0') return RESULT_OK(KORB_NIL);
    else snprintf(buf, sizeof buf, "%s", rel);
    if (dir_only && rel[0] == '\0') snprintf(buf, sizeof buf, g->has_base ? "/" : "./");
    slots[0] = UNWRAP(korb_str_new(g->c, slots, buf, (uint32_t)strlen(buf)));
    return korb_ary_push_val(g->c, slots + 1, g->arr, slots[0]);
}

/* A result path below `rel` (rlen bytes): 0 when its first component there is `nm`
 * (nm NULL: when it has none, i.e. it is the level itself), else nonzero. */
static int korb_glob_comp_cmp(const korb_value v, const size_t rlen, const char *const nm) {
    const KorbString *const s = VAL2STR(v);
    const char *const p = korb_str_ptr(s);
    size_t i = rlen < s->len ? rlen : s->len;
    while (i < s->len && p[i] == '/') i++;
    size_t e = i;
    while (e < s->len && p[e] != '/') e++;
    if (nm == NULL) return e == i || (e - i == 1 && p[i] == '.') ? 0 : 1;
    return (strlen(nm) == e - i && memcmp(p + i, nm, e - i) == 0) ? 0 : 1;
}

/* "." and ".." are only ever produced by a segment that spells them out (".*"
 * counts as spelling "." — CRuby returns it, but never ".."). */
static bool korb_glob_skip_dot(const char *name, const char *seg, bool dotmatch) {
    if (name[0] != '.') return false;
    if (name[1] == '\0') return seg[0] != '.' && !dotmatch;             /* "."  */
    if (name[1] == '.' && name[2] == '\0') return strcmp(seg, "..");    /* ".." */
    return false;
}

static int korb_glob_dsel(const struct dirent *d) { (void)d; return 1; }

/* Append the separator that precedes segment `si` (the run of '/' written after
 * segment si-1 in the pattern).  Returns the new length. */
static bool korb_glob_rec_p(const char *const seg);
static size_t korb_glob_sep(char *rel, size_t rlen, char *const *segs, const uint8_t *slashed, int si, bool at_base)
{
    if (rlen == 0) return rlen;
    uint32_t n = (si > 0) ? slashed[si - 1] : 1;
    /* after `**` the pattern's run is dropped (CRuby): a level it walked into
     * gets one '/', and zero levels keep the run written before the `**` */
    if (si > 0 && slashed[si - 1] && korb_glob_rec_p(segs[si - 1])) n = !at_base ? 1 : si > 1 ? slashed[si - 2] : 1;
    if (n == 0) n = 1;
    while (n-- && rlen + 1 < PATH_MAX) rel[rlen++] = '/';
    rel[rlen] = '\0';
    return rlen;
}

/* `***`: the directories on the current walk (CRuby's glob_directory), so a symlink back to one is not entered */
struct korb_glob_anc { dev_t dev; ino_t ino; const struct korb_glob_anc *parent; };
static bool korb_glob_anc_seen(const struct korb_glob_anc *a, const struct stat *const st) {
    for (; a; a = a->parent) if (a->dev == st->st_dev && a->ino == st->st_ino) return true;
    return false;
}
static bool korb_glob_rec_p(const char *const seg) { return !strcmp(seg, "**") || !strcmp(seg, "***"); }

static RESULT
korb_glob_walk(struct korb_glob *g, korb_value *slots, char *rel, size_t rlen,
               char *const *segs, const uint8_t *slashed, int nseg, int si, bool dir_only,
               bool at_base, bool via_star2, const struct korb_glob_anc *anc)
{
    if (UNLIKELY(KORB_STACK_ADDR() < g->c->cstack_limit)) return korb_entry_overflow(g->c, slots);   /* a deep tree in a Fiber */
    if (si == nseg) {                                  /* pattern exhausted → a hit */
        if (dir_only && !korb_glob_isdir(g, rel)) {
            const int err = errno;   /* korb_glob_isdir's stat */
            return korb_glob_stat_warn(g, slots, "do_stat", rel, err);   /* a raise in Warning.warn is the result */
        }
        return korb_glob_emit(g, slots, rel, dir_only);
    }
    const char *const seg = segs[si];
    /* a double star recurses only when a '/' follows it; a trailing one is just a
     * star, and ".**" is a plain pattern (CRuby's ".**" + slash yields only "./") */
    const bool rec = slashed[si] && korb_glob_rec_p(seg);
    const bool follow = rec && seg[2] == '*';           /* `***`: into directory symlinks too */
    bool after_star2 = via_star2;                       /* anywhere behind a `**`, CRuby lists */
    for (int j = 0; j < si && !after_star2; j++) after_star2 = slashed[j] && korb_glob_rec_p(segs[j]);
    struct korb_glob_anc here;
    if (follow || anc != NULL) {                        /* this level joins the walk's ancestors */
        char *const dp = g->tmp; korb_glob_fspath(g, rel, dp, PATH_MAX);
        struct stat dst;
        if (stat(dp, &dst) != 0 || !S_ISDIR(dst.st_mode)) return RESULT_OK(KORB_NIL);
        here.dev = dst.st_dev; here.ino = dst.st_ino; here.parent = anc;
        anc = &here;
    }
    if (!rec && !after_star2 && strpbrk(seg, "*?[\\") == NULL) {
        /* a segment without magic is looked up, not listed (CRuby's plain segment, casefold or not):
         * a directory that can be searched but not read still leads on (mode 0300) */
        const size_t nl = strlen(seg);
        if (rlen + nl + 2 >= PATH_MAX) return RESULT_OK(KORB_NIL);
        const size_t save = rlen;
        rlen = korb_glob_sep(rel, rlen, segs, slashed, si, at_base);
        memcpy(rel + rlen, seg, nl); rlen += nl; rel[rlen] = '\0';
        char *const lp = g->tmp; korb_glob_fspath(g, rel, lp, PATH_MAX);
        struct stat lst;
        RESULT lr = RESULT_OK(KORB_NIL);
        if (lstat(lp, &lst) == 0 && (si + 1 == nseg || korb_glob_isdir(g, rel)))
            lr = korb_glob_walk(g, slots, rel, rlen, segs, slashed, nseg, si + 1, dir_only, at_base, false, anc);
        else if (errno == ENAMETOOLONG) lr = korb_raise_errno(g->c, slots, errno, NULL, lp);   /* CRuby raises, not skips */
        else if (errno != 0) lr = korb_glob_stat_warn(g, slots, dir_only && si + 1 == nseg ? "do_stat" : "do_lstat", rel, errno);   /* `x/` is stat'ed; a raise in Warning.warn is the result */
        rlen = save; rel[rlen] = '\0';
        return lr;
    }
    char *const fp = g->tmp; korb_glob_fspath(g, rel, fp, PATH_MAX);   /* only up to the first recursion */
    struct dirent **ents = NULL;
    int nent = scandir(fp, &ents, korb_glob_dsel, alphasort);           /* sorted, as CRuby lists */
    if (nent < 0 && korb_gc_for_fd(g->c, slots, errno)) nent = scandir(fp, &ents, korb_glob_dsel, alphasort);
    if (nent < 0 && (errno == EMFILE || errno == ENFILE))               /* still out of descriptors: CRuby raises, not skips */
        return korb_raise_errno(g->c, slots, errno, NULL, "");
    if (nent < 0 && errno == EACCES &&                                   /* CRuby's sys_warning, $VERBOSE only */
        korb_const_get(g->c->vm, korb_intern_lit(g->c->vm, "$VERBOSE", 8)) == KORB_TRUE)
        CHECK(korb_warn_caller_r(g->c, slots, g->link, "%s: Permission denied", fp[0] == '/' && fp[1] == '/' ? fp + 1 : fp));
    RESULT r = RESULT_OK(KORB_NIL);
    if (rec) {
        /* zero directories: an explicit base: is itself a hit ("/"); without one
         * the process cwd is not, so at the base only a longer pattern continues.
         * CRuby takes each entry in turn — its own match, then the walk into it —
         * so this level's matches are held back and handed out entry by entry. */
        const uint32_t z0 = VAL2ARY(KORB_REF_GET(g->arr))->len;
        if (si + 1 < nseg || g->has_base || rel[0] != '\0')
            r = korb_glob_walk(g, slots + 1, rel, rlen, segs, slashed, nseg, si + 1, dir_only, at_base, true, anc);
        slots[0] = KORB_NIL;
        uint32_t zj = 0, zn = 0;
        if (r.state == KORB_NORMAL && VAL2ARY(KORB_REF_GET(g->arr))->len > z0 && nent > 0) {
            zn = VAL2ARY(KORB_REF_GET(g->arr))->len - z0;
            slots[0] = UNWRAP(korb_ary_new(g->c, slots + 1, zn));
            for (uint32_t k = 0; k < zn; k++)
                CHECK(korb_ary_push_val(g->c, slots + 1, KORB_REF_AT(&slots[0]), korb_ary_ptr(VAL2ARY(KORB_REF_GET(g->arr)))[z0 + k]));
            VAL2ARY(KORB_REF_GET(g->arr))->len = z0;
            /* a match that is not under an entry (the level itself) comes first */
            while (zj < zn && korb_glob_comp_cmp(korb_ary_ptr(VAL2ARY(slots[0]))[zj], rlen, NULL) == 0)
                CHECK(korb_ary_push_val(g->c, slots + 1, g->arr, korb_ary_ptr(VAL2ARY(slots[0]))[zj++]));
        }
        for (int i = 0; nent > 0 && i < nent && r.state == KORB_NORMAL; i++) {
            const char *const nm = ents[i]->d_name;
            while (zj < zn && korb_glob_comp_cmp(korb_ary_ptr(VAL2ARY(slots[0]))[zj], rlen, nm) == 0)
                CHECK(korb_ary_push_val(g->c, slots + 1, g->arr, korb_ary_ptr(VAL2ARY(slots[0]))[zj++]));
            if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
            if (!g->dotmatch && nm[0] == '.') continue;
            const size_t nl = strlen(nm);
            if (rlen + nl + 2 >= PATH_MAX) continue;
            char *const sub = g->tmp; struct stat lst;   /* this level's path again: a walk below reused the buffer */
            korb_glob_fspath(g, rel, sub, PATH_MAX);
            const size_t fl = strlen(sub);
            snprintf(sub + fl, PATH_MAX - fl, "/%s", nm);
            if (lstat(sub, &lst) != 0) continue;
            bool cycle = false;
            if (!S_ISDIR(lst.st_mode)) {                   /* `**` never follows a symlink; `***` one to a directory */
                struct stat tst;
                if (!follow || !S_ISLNK(lst.st_mode) || stat(sub, &tst) != 0 || !S_ISDIR(tst.st_mode)) continue;
                cycle = korb_glob_anc_seen(anc, &tst);
                if (cycle && !(dir_only && si + 1 == nseg)) continue;   /* a link to an ancestor: matched as a directory, not entered */
            }
            const size_t save = rlen;
            /* the pattern's separator run applies once, entering `**`; the levels
             * `**` then walks are plain single slashes */
            rlen = korb_glob_sep(rel, rlen, segs, slashed, at_base ? si : 0, at_base);
            memcpy(rel + rlen, nm, nl); rlen += nl; rel[rlen] = '\0';
            /* CRuby lists "." only for the level the pattern names, never for a
             * directory `**` walked into */
            r = cycle ? korb_glob_walk(g, slots + 1, rel, rlen, segs, slashed, nseg, si + 1, dir_only, false, true, anc)
                      : korb_glob_walk(g, slots + 1, rel, rlen, segs, slashed, nseg, si, dir_only, false, true, anc);   /* still `**` */
            rlen = save; rel[rlen] = '\0';
        }
        while (r.state == KORB_NORMAL && zj < zn)          /* matches the entries did not account for */
            CHECK(korb_ary_push_val(g->c, slots + 1, g->arr, korb_ary_ptr(VAL2ARY(slots[0]))[zj++]));
    } else {
        bool seg_unclosed = false;                         /* an unclosed "[" matches nothing (CRuby's bracket) */
        for (const char *p = seg; *p && !seg_unclosed; p++) {
            if (*p == '\\' && !(g->fnm & FNM_NOESCAPE) && p[1]) { p++; continue; }
            if (*p != '[') continue;
            const char *q = p + 1;
            if (*q == '!' || *q == '^') q++;
            if (*q == ']') q++;                            /* a leading ] is a member */
            while (*q && *q != ']') q++;
            if (*q == '\0') seg_unclosed = true; else p = q;
        }
        for (int i = 0; nent > 0 && i < nent && r.state == KORB_NORMAL; i++) {
            const char *const nm = ents[i]->d_name;
            if (korb_glob_skip_dot(nm, seg, g->dotmatch)) continue;
            if (nm[0] == '.' && nm[1] == '\0') {
                /* "." is listed only for the level the pattern names, and behind
                 * a `**` only when FNM_DOTMATCH asked for dot entries at all */
                if (!at_base) continue;
                if (via_star2 && !g->dotmatch) continue;
            }
            if (seg_unclosed || fnmatch(seg, nm, g->fnm) != 0) continue;
            const size_t nl = strlen(nm);
            if (rlen + nl + 2 >= PATH_MAX) continue;
            const size_t save = rlen;
            rlen = korb_glob_sep(rel, rlen, segs, slashed, si, at_base);
            memcpy(rel + rlen, nm, nl); rlen += nl; rel[rlen] = '\0';
            if (si + 1 == nseg || korb_glob_isdir(g, rel))                  /* only a dir can carry more */
                r = korb_glob_walk(g, slots, rel, rlen, segs, slashed, nseg, si + 1, dir_only, at_base, false, anc);
            rlen = save; rel[rlen] = '\0';
        }
    }
    if (nent > 0) { for (int i = 0; i < nent; i++) free(ents[i]); }
    free(ents);
    return r;
}

/* Glob one brace-free pattern.  A leading '/' makes the walk absolute (the base
 * is then the root and the results carry it). */
static RESULT korb_glob_one(struct korb_glob *g, korb_value *slots, const char *pat) {
    char segbuf[PATH_MAX];
    snprintf(segbuf, sizeof segbuf, "%s", pat);
    char *p = segbuf;
    const bool absolute = (p[0] == '/');
    struct korb_glob gl = *g;
    char abase[PATH_MAX];
    if (absolute) {
        while (*p == '/') p++;
        snprintf(abase, sizeof abase, "/");
        gl.base = abase;
        gl.has_base = false;                           /* an absolute pattern ignores base: */
    }
    const size_t plen = strlen(p);
    const bool dir_only = plen > 0 && p[plen - 1] == '/';
    char *segs[256]; uint8_t slashed[256];
    int nseg = 0;
    for (char *q = p; *q && nseg < 256; ) {
        char *sl = q;                                  /* the next '/' outside a closed [...] ("[abc/def]" is one class) */
        while (*sl && *sl != '/') {
            if (*sl == '\\' && sl[1] && sl[1] != '/') { sl += 2; continue; }   /* "\\/" is a separator */
            if (*sl == '[') { char *const cb = strchr(sl + 1, ']'); if (cb) { sl = cb + 1; continue; } }
            sl++;
        }
        if (*sl) *sl = '\0'; else sl = NULL;
        if (*q) {
            size_t ql = strlen(q), nb = 0;              /* a trailing lone '\\' escapes nothing: CRuby drops it */
            while (nb < ql && q[ql - 1 - nb] == '\\') nb++;
            if (nb % 2 == 1) q[ql - 1] = '\0';
            segs[nseg] = q;
            /* CRuby echoes a repeated separator back in the result, so keep the
             * run length rather than collapsing it to one '/' */
            uint32_t run = 0;
            if (sl) { char *t = sl + 1; run = 1; while (*t == '/') { t++; run++; } }
            slashed[nseg] = (uint8_t)(run > 255 ? 255 : run);
            nseg++;
        }
        if (!sl) break;
        q = sl + 1;
        while (*q == '/') q++;
    }
    {   /* adjacent recursive segments are one (CRuby's glob_make_pattern); any `***` among them follows symlinks */
        int w = 0;
        for (int r = 0; r < nseg; r++) {
            if (w > 0 && slashed[w - 1] && slashed[r] && korb_glob_rec_p(segs[w - 1]) && korb_glob_rec_p(segs[r])) {
                if (segs[r][2] == '*') segs[w - 1] = (char *)"***";
                slashed[w - 1] = 1;
                continue;
            }
            segs[w] = segs[r]; slashed[w] = slashed[r]; w++;
        }
        nseg = w;
    }
    if (nseg == 0) {   /* "/" and "//" name the root itself (CRuby) */
        if (absolute && *p == '\0') CHECK(korb_glob_emit(g, slots, segbuf, false));
        return RESULT_OK(KORB_NIL);
    }
    char rel[PATH_MAX]; rel[0] = '\0';
    char tmp[PATH_MAX];
    gl.tmp = tmp;
    RESULT r = korb_glob_walk(&gl,slots, rel, 0, segs, slashed, nseg, 0, dir_only, true, false, NULL);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (absolute) {                                    /* re-prefix the '/' the walk dropped */
        const uint32_t n = VAL2ARY(KORB_REF_GET(g->arr))->len;
        for (uint32_t i = 0; i < n; i++) {
            const korb_value v = korb_ary_ptr(VAL2ARY(KORB_REF_GET(g->arr)))[i];
            if (!KORB_STRING_P(v) || korb_str_ptr(VAL2STR(v))[0] == '/') continue;
            char buf[PATH_MAX];
            snprintf(buf, sizeof buf, "/%.*s", (int)VAL2STR(v)->len, korb_str_ptr(VAL2STR(v)));
            slots[0] = UNWRAP(korb_str_new(g->c, slots, buf, (uint32_t)strlen(buf)));
            ARO_STORE(g->c, korb_ary_owner(VAL2ARY(KORB_REF_GET(g->arr))),
                      &korb_ary_ptr(VAL2ARY(KORB_REF_GET(g->arr)))[i], slots[0]);
        }
    }
    return RESULT_OK(KORB_NIL);
}

/* Expand `{a,b}` left-to-right (CRuby's order) and glob each result. */
static RESULT korb_glob_brace(struct korb_glob *g, korb_value *slots, const char *pat, int depth) {
    const char *ob = NULL;
    int nest = 0;
    for (const char *q = pat; *q; q++) {               /* the left-most outermost brace group */
        if (*q == '\\' && q[1]) { q++; continue; }
        if (*q == '{') { if (nest++ == 0) ob = q; }
        else if (*q == '}' && nest && --nest == 0) {
            char head[PATH_MAX], alt[PATH_MAX], out[PATH_MAX];
            const size_t hl = (size_t)(ob - pat);
            if (hl >= sizeof head || depth > 16) break;
            memcpy(head, pat, hl); head[hl] = '\0';
            const char *const tail = q + 1;
            const char *a = ob + 1;
            int an = 0;
            for (const char *e = a;; e++) {            /* split the group on top-level commas */
                if (*e == '\\' && e[1]) { e++; continue; }
                if (*e == '{') an++;
                else if (*e == '}' && an) an--;
                if ((*e == ',' && an == 0) || e == q) {
                    const size_t al = (size_t)(e - a);
                    if (al < sizeof alt) {
                        memcpy(alt, a, al); alt[al] = '\0';
                        const int n = snprintf(out, sizeof out, "%s%s%s", head, alt, tail);
                        if (n >= 0 && (size_t)n < sizeof out)
                            CHECK(korb_glob_brace(g, slots, out, depth + 1));
                    }
                    if (e == q) break;
                    a = e + 1;
                }
            }
            return RESULT_OK(KORB_NIL);
        }
    }
    return korb_glob_one(g, slots, pat);
}

/* Dir.glob(pattern | [patterns] [, flags] [, base:, sort:, flags:]) [ { |p| } ]
 * / Dir[...] → the matching paths. */
/* #to_path / #to_str returned a non-String: CRuby words #to_str's failure by the receiver, #to_path's by the result */
static RESULT korb_glob_bad_conv(CTX *c, korb_value *slots, const char *const tn, const bool via_path, const korb_value got) {
    return via_path ? korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, got))
                    : korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into String (%s#to_str gives %s)", tn, tn, korb_coerce_name(c, got));
}
/* Dir.glob's flags are NUM2INT: an Integer or #to_int, nothing else */
static RESULT korb_glob_flags(CTX *c, korb_value *slots, const korb_value fv, long *const out) {
    if (FIXNUM_P(fv)) { *out = FIX2LONG(fv); return RESULT_OK(KORB_NIL); }
    slots[0] = fv;
    CHECK(korb_coerce_to_int_pub(c, slots + 1, &slots[0]));
    if (UNLIKELY(!FIXNUM_P(slots[0]))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, fv));
    *out = FIX2LONG(slots[0]);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_dir_glob_impl(CTX *c, korb_value *slots, korb_slice a,
                                 struct Node *block, korb_value *def_env, korb_value *captured_self, const bool aref) {
    uint32_t na = KORB_SLICE_LEN(a);
    long rflags = 0;
    char basebuf[PATH_MAX]; basebuf[0] = '\0';
    if (na >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, na - 1))) {          /* base: / sort: / flags: */
        const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, na - 1));
        { /* reject anything but the three accepted keywords, as CRuby does */
            char ubuf[256]; size_t ulen = 0; uint32_t ucnt = 0;
            for (uint32_t hi = 0; hi < h->len; hi++) {
                const korb_value key = korb_hash_pairs(h)[2 * hi];
                const char *const kn = SYMBOL_P(key) ? korb_sym_name(c->vm, SYM2ID(key)) : NULL;
                if (kn && (strcmp(kn, "base") == 0 || strcmp(kn, "sort") == 0 || strcmp(kn, "flags") == 0)) continue;
                ucnt++;
                char *kib = NULL; size_t kil = 0;           /* a non-Symbol key is shown by its #inspect */
                if (!kn) { FILE *const ms = open_memstream(&kib, &kil); if (ms) { korb_fprint_inspect_s(c, slots, ms, key); fclose(ms); } }
                if (ulen < sizeof ubuf - 1)
                    ulen += (size_t)snprintf(ubuf + ulen, sizeof ubuf - ulen, "%s%s%s", ucnt > 1 ? ", " : "",
                                             kn ? ":" : "", kn ? kn : (kib ? kib : korb_type_name(key)));
                free(kib);
            }
            if (UNLIKELY(ucnt > 0))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword%s: %s", ucnt > 1 ? "s" : "", ubuf);
        }
        int32_t ix = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "sort", 4)));
        if (ix >= 0) {
            const korb_value sv = korb_hash_pairs(h)[2 * ix + 1];
            if (UNLIKELY(sv != KORB_TRUE && sv != KORB_FALSE)) {
                char *ib = NULL; size_t il = 0;
                FILE *const ms = open_memstream(&ib, &il);
                if (ms) { korb_fprint_inspect_s(c, slots, ms, sv); fclose(ms); }
                const RESULT er = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true or false as sort: %s", ib ? ib : "");
                free(ib);
                return er;
            }
        }
        ix = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "flags", 5)));
        if (ix >= 0) {
            const korb_value fv = korb_hash_pairs(h)[2 * ix + 1];
            if (FIXNUM_P(fv)) rflags = FIX2LONG(fv);
            else CHECK(korb_glob_flags(c, slots, fv, &rflags));
        } else if (na >= 3 && !aref) {   /* na counts the options hash */
            CHECK(korb_glob_flags(c, slots, KORB_SLICE_GET(a, 1), &rflags));
        }
        ix = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "base", 4)));
        if (ix >= 0) {
            korb_value bv = korb_hash_pairs(h)[2 * ix + 1];
            if (bv != KORB_NIL) {
                if (!KORB_STRING_P(bv)) {
                    slots[0] = bv;
                    const uint32_t to_path = korb_intern_lit(c->vm, "to_path", 7);
                    const uint32_t mid = korb_responds_to(c, bv, to_path) ? to_path : korb_intern_lit(c->vm, "to_str", 6);
                    const char *const tn0 = korb_coerce_name(c, bv);
                    if (!korb_responds_to(c, bv, mid))
                        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", tn0);
                    const RESULT br = korb_send(c, slots + 1, mid, 0, 0);
                    if (UNLIKELY(br.state != KORB_NORMAL)) return br;
                    bv = br.value;
                    if (!KORB_STRING_P(bv))
                        return korb_glob_bad_conv(c, slots, tn0, mid == to_path, bv);
                }
                if (VAL2STR(bv)->len > 0)
                    snprintf(basebuf, sizeof basebuf, "%.*s", (int)VAL2STR(bv)->len, korb_str_ptr(VAL2STR(bv)));
            }
        }
        na--;
    } else if (na >= 2 && !aref) {
        CHECK(korb_glob_flags(c, slots, KORB_SLICE_GET(a, 1), &rflags));
    }
    if (UNLIKELY(!aref && (na < 1 || na > 2)))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", na);
    /* a base: that is not a directory matches nothing */
    if (basebuf[0]) { struct stat bst; if (stat(basebuf, &bst) != 0 || !S_ISDIR(bst.st_mode)) return korb_ary_new(c, slots, 0); }

    slots[0] = UNWRAP(korb_ary_new(c, slots, 8));
    struct korb_glob g = { c, KORB_REF_AT(&slots[0]), 0, (rflags & 4) != 0, basebuf, basebuf[0] != '\0', a.p + KORB_FLINK_OFF, NULL };
    if (rflags & 1) g.fnm |= FNM_NOESCAPE;             /* Ruby's bits differ from glibc's */
    /* FNM_CASEFOLD does nothing in Dir.glob on Linux (CRuby: only on case-insensitive filesystems) */
    if (!(rflags & 4)) g.fnm |= FNM_PERIOD;           /* no FNM_DOTMATCH → '*' skips a leading '.' */

    /* the patterns: every positional argument (Dir[] takes *patterns), each a
     * String, an Array of them, or anything with #to_path.  A Fixnum is
     * Dir.glob's flags argument, not a pattern. */
    for (uint32_t ai = 0; ai < (aref ? na : 1u); ai++) {   /* Dir.glob: the 2nd positional is the flags, already taken */
    slots[1] = KORB_SLICE_GET(a, ai);
    for (uint32_t i = 0; i < (KORB_ARRAY_P(slots[1]) ? VAL2ARY(slots[1])->len : 1u); i++) {   /* re-read: a #to_path may shrink it */
        korb_value pv = KORB_ARRAY_P(slots[1]) ? korb_ary_ptr(VAL2ARY(slots[1]))[i] : slots[1];
        if (!KORB_STRING_P(pv)) {
            slots[2] = pv;
            const uint32_t to_path = korb_intern_lit(c->vm, "to_path", 7);
            const uint32_t mid = korb_responds_to(c, pv, to_path) ? to_path : korb_intern_lit(c->vm, "to_str", 6);
            const char *const tn0 = korb_coerce_name(c, pv);
            if (!korb_responds_to(c, pv, mid))
                return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "no implicit conversion of %s into String", tn0);
            const RESULT pr = korb_send(c, slots + 3, mid, 0, 0);
            if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
            pv = pr.value;
            if (!KORB_STRING_P(pv))
                return korb_glob_bad_conv(c, slots + 2, tn0, mid == to_path, pv);
        }
        /* CRuby reads the pattern as bytes, so a stateful/wide encoding cannot
         * be a pattern at all, and the hits carry the pattern's encoding */
        const uint32_t penc = KORB_STR_ENC(pv);
        if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, penc)))
            return korb_raise_enc_compat(c, slots + 2, penc, KORB_ENC_USASCII);
        const KorbString *const ps = VAL2STR(pv);
        if (UNLIKELY(memchr(korb_str_ptr(ps), '\0', ps->len) != NULL))   /* only the single-String form ever meant "several patterns" */
            return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0,
                              KORB_ARRAY_P(slots[1]) ? "path name contains null byte"
                                                     : "nul-separated glob pattern is deprecated");
        char pbuf[PATH_MAX];
        if (ps->len >= sizeof pbuf) continue;
        memcpy(pbuf, korb_str_ptr(ps), ps->len); pbuf[ps->len] = '\0';   /* copy: the walk allocs */
        const uint32_t nbefore = VAL2ARY(slots[0])->len;
        CHECK(korb_glob_brace(&g, slots + 2, pbuf, 0));
        if (penc != KORB_ENC_UTF8 && penc != KORB_ENC_USASCII) {   /* US-ASCII yields filesystem-encoded paths */
            const KorbArray *const ra = VAL2ARY(slots[0]);
            for (uint32_t k = nbefore; k < ra->len; k++) {
                const korb_value rv = korb_ary_ptr(ra)[k];
                if (KORB_STRING_P(rv)) KORB_STR_ENC_SET(rv, penc);
            }
        }
    }
    }
    if (block != NULL) {                                            /* yield each, return nil */
        const uint32_t n = VAL2ARY(slots[0])->len;
        for (uint32_t i = 0; i < n; i++) {
            slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[i];
            CHECK(korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self));
        }
        return RESULT_OK(KORB_NIL);
    }
    return RESULT_OK(slots[0]);
}
static RESULT korb_m_dir_glob(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)self;
    return korb_dir_glob_impl(c, slots, a, block, def_env, captured_self, false);
}
static RESULT korb_m_dir_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)self;
    return korb_dir_glob_impl(c, slots, a, block, def_env, captured_self, true);
}
/* Dir.chdir(path) [ { ... } ] — with a block, restores the old cwd after. */
static RESULT korb_m_dir_chdir(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)self;
    RESULT err; const char *path = korb_path_arg(c, slots, a, &err); if (!path) return err;
    char old[8192];
    if (block != NULL && !getcwd(old, sizeof old)) old[0] = '\0';
    if (chdir(path) != 0) return korb_raise_errno(c, slots, errno, block != NULL ? "dir_chdir0" : "chdir_path", path);
    if (block == NULL) return RESULT_OK(LONG2FIX(0));
    slots[0] = KORB_SLICE_GET(a, 0);   /* block arg = the path String itself (no re-alloc — str_new from the arg's interior would use a moved pointer) */
    RESULT br = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
    if (old[0] && chdir(old) != 0 && br.state == KORB_NORMAL)
        return korb_raise_errno(c, slots + 1, errno, "chdir", old);
    return br;
}

/* Dir.fchdir(fd) [ { ... } ] — chdir(2) by descriptor; with a block, restores
 * the previous directory afterwards and returns the block's value. */
static RESULT korb_m_dir_fchdir(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                struct Node *block, korb_value *def_env, korb_value *captured_self) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 1);
    (void)self;
    int fd = -1;
    CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 0), &fd));   /* NUM2INT: #to_int, RangeError outside int */
    char old[8192];
    if (block != NULL && !getcwd(old, sizeof old)) old[0] = '\0';
    if (fchdir((int)fd) != 0) return korb_raise_errno(c, slots, errno, "fchdir", NULL);
    if (block == NULL) return RESULT_OK(LONG2FIX(0));
    RESULT br = korb_block_yield(c, slots, block, def_env, NULL, 0, captured_self);
    if (old[0]) { int rc = chdir(old); (void)rc; }
    return br;
}

void korb_init_file(CTX *c, korb_value *slots) {
    struct korb_vm *const vm = c->vm;
    slots[0] = (korb_class_new(c, slots, korb_intern_lit(vm, "File", 4), KORB_NIL)).value;
    korb_const_define(c, korb_intern_lit(vm, "File", 4), slots[0]);
    korb_class_def_cfn(c, korb_builtin_class_obj(vm, KORB_C_OBJECT), "__errno_table", korb_m_errno_table, 0);
    korb_class_def_cfn(c, korb_builtin_class_obj(vm, KORB_C_OBJECT), "__strerror",    korb_m_strerror,     1);
    slots[1] = korb_obj_singleton(c, slots + 1, slots[0]).value;   /* class methods on File's singleton */
    korb_class_def_cfn(c, slots[1], "expand_path", korb_m_file_expand_path, -1);
    korb_class_def_cfn(c, slots[1], "realpath", korb_m_file_realpath, -1);
    korb_class_def_cfn(c, slots[1], "realdirpath", korb_m_file_realdirpath, -1);
    korb_class_def_cfn(c, slots[1], "join",        korb_m_file_join,        -1);
    korb_class_def_cfn(c, slots[1], "dirname",     korb_m_file_dirname,     -1);
    korb_class_def_cfn(c, slots[1], "basename",    korb_m_file_basename,    -1);
    korb_class_def_cfn(c, slots[1], "split",       korb_m_file_split,        1);
    korb_class_def_cfn(c, slots[1], "extname",     korb_m_file_extname,     1);
    korb_class_def_cfn(c, slots[1], "fnmatch",     korb_m_file_fnmatch,     -1);
    korb_class_def_cfn(c, slots[1], "fnmatch?",    korb_m_file_fnmatch,     -1);
    korb_class_def_cfn(c, slots[1], "exist?",      korb_m_file_exist_p,     1);
    korb_class_def_cfn(c, slots[1], "chown",       korb_m_file_chown,      -1);
    korb_class_def_cfn(c, slots[1], "lchown",      korb_m_file_lchown,     -1);
    korb_class_def_cfn(c, slots[1], "__utime",     korb_m_file_utime,      -1);
    korb_class_def_cfn(c, slots[1], "mkfifo",      korb_m_file_mkfifo,     -1);
    korb_class_def_cfn(c, slots[1], "__mode_bits", korb_m_file_mode_bits,  -1);
    korb_class_def_cfn(c, slots[1], "symlink?",    korb_m_file_symlink_p,   1);
    korb_class_def_cfn(c, slots[1], "file?",       korb_m_file_file_p,      1);
    korb_class_def_cfn(c, slots[1], "directory?",  korb_m_file_directory_p, 1);
    korb_class_def_cfn(c, slots[1], "size",        korb_m_file_size,        1);
    korb_class_def_cfn(c, slots[1], "size?",       korb_m_file_size_q,      1);
    korb_class_def_cfn(c, slots[1], "readable?",   korb_m_file_readable_p,  1);
    korb_class_def_cfn(c, slots[1], "writable?",   korb_m_file_writable_p,  1);
    korb_class_def_cfn(c, slots[1], "executable?", korb_m_file_executable_p, 1);
    korb_class_def_cfn(c, slots[1], "chmod",       korb_m_file_chmod,       -1);
    korb_class_def_cfn(c, slots[1], "lchmod",      korb_m_file_lchmod,      -1);
    korb_class_def_cfn(c, slots[1], "umask",       korb_m_file_umask,       -1);
    korb_class_def_cfn(c, slots[1], "delete",      korb_m_file_delete,      -1);
    korb_class_def_cfn(c, slots[1], "unlink",      korb_m_file_delete,      -1);
    korb_class_def_cfn(c, slots[1], "rename",      korb_m_file_rename,       2);
    korb_class_def_cfn(c, slots[1], "link",        korb_m_file_link,         2);
    korb_class_def_cfn(c, slots[1], "symlink",     korb_m_file_symlink,      2);
    korb_class_def_cfn(c, slots[1], "readlink",    korb_m_file_readlink,     1);
    korb_class_def_cfn(c, slots[1], "stat",        korb_m_file_stat,         1);
    korb_class_def_cfn(c, slots[1], "lstat",       korb_m_file_lstat,        1);
    korb_class_def_cfn(c, slots[1], "atime",       korb_m_file_atime,        1);
    korb_class_def_cfn(c, slots[1], "ctime",       korb_m_file_ctime,        1);
    korb_class_def_cfn(c, slots[1], "mtime",       korb_m_file_mtime,        1);
    korb_class_def_cfn(c, slots[1], "birthtime",   korb_m_file_birthtime,    1);
    korb_class_def_cfn(c, slots[1], "truncate",    korb_m_file_truncate,     2);
    korb_class_def_cfn(c, slots[1], "absolute_path?", korb_m_file_abs_path_p, 1);
    korb_class_def_cfn(c, slots[1], "absolute_path", korb_m_file_absolute_path, -1);
    /* File::Stat — a stat(2) result value class (Object subclass). */
    slots[2] = (korb_class_new(c, slots + 2, korb_intern_lit(vm, "Stat", 4),   /* enclosing=File gives the "File::Stat" qname */
                               korb_const_get(vm, korb_intern_lit(vm, "Object", 6)))).value;
    korb_const_define_owned(c, korb_intern_lit(vm, "Stat", 4), slots[2], slots[0]);   /* File::Stat */
    ARO_STORE(c, VAL2CLASS(slots[2]), (korb_value *)(uintptr_t)&VAL2CLASS(slots[2])->enclosing, slots[0]); KORB_NAMING_CHANGED(c->vm);
    korb_class_def_cfn(c, slots[2], "size",      korb_m_stat_size,     0);
    korb_class_def_cfn(c, slots[2], "mode",      korb_m_stat_mode,     0);
    korb_class_def_cfn(c, slots[2], "ino",       korb_m_stat_ino,      0);
    korb_class_def_cfn(c, slots[2], "dev",       korb_m_stat_dev,      0);
    korb_class_def_cfn(c, slots[2], "nlink",     korb_m_stat_nlink,    0);
    korb_class_def_cfn(c, slots[2], "uid",       korb_m_stat_uid,      0);
    korb_class_def_cfn(c, slots[2], "gid",       korb_m_stat_gid,      0);
    korb_class_def_cfn(c, slots[2], "blksize",   korb_m_stat_blksize,  0);
    korb_class_def_cfn(c, slots[2], "blocks",    korb_m_stat_blocks,   0);
    korb_class_def_cfn(c, slots[2], "rdev",      korb_m_stat_rdev,     0);
    korb_class_def_cfn(c, slots[2], "mtime",     korb_m_stat_mtime,    0);
    korb_class_def_cfn(c, slots[2], "atime",     korb_m_stat_atime,    0);
    korb_class_def_cfn(c, slots[2], "ctime",     korb_m_stat_ctime,    0);
    korb_class_def_cfn(c, slots[2], "ftype",     korb_m_stat_ftype,    0);
    korb_class_def_cfn(c, slots[2], "directory?", korb_m_stat_dir_p,   0);
    korb_class_def_cfn(c, slots[2], "file?",     korb_m_stat_file_p,   0);
    korb_class_def_cfn(c, slots[2], "symlink?",  korb_m_stat_link_p,   0);
    korb_class_def_cfn(c, slots[2], "socket?",   korb_m_stat_sock_p,   0);
    korb_class_def_cfn(c, slots[2], "blockdev?", korb_m_stat_blk_p,    0);
    korb_class_def_cfn(c, slots[2], "chardev?",  korb_m_stat_chr_p,    0);
    korb_class_def_cfn(c, slots[2], "pipe?",     korb_m_stat_pipe_p,   0);
    korb_class_def_cfn(c, slots[2], "setuid?",   korb_m_stat_setuid_p, 0);
    korb_class_def_cfn(c, slots[2], "setgid?",   korb_m_stat_setgid_p, 0);
    korb_class_def_cfn(c, slots[2], "sticky?",   korb_m_stat_sticky_p, 0);
    korb_class_def_cfn(c, slots[2], "world_readable?", korb_m_stat_wreadable_p, 0);
    korb_class_def_cfn(c, slots[2], "world_writable?", korb_m_stat_wwritable_p, 0);
    korb_class_def_cfn(c, slots[2], "zero?",     korb_m_stat_zero_p,   0);
    korb_class_def_cfn(c, slots[2], "owned?",    korb_m_stat_owned_p,  0);
    korb_class_def_cfn(c, slots[2], "grpowned?", korb_m_stat_grouped_p, 0);
    korb_class_def_cfn(c, slots[2], "initialize", korb_m_stat_initialize, 1);
    korb_class_def_cfn(c, slots[2], "<=>",       korb_m_stat_spaceship, 1);
    korb_class_def_cfn(c, slots[2], "readable?",        korb_m_stat_readable_p,        0);
    korb_class_def_cfn(c, slots[2], "readable_real?",   korb_m_stat_readable_real_p,   0);
    korb_class_def_cfn(c, slots[2], "writable?",        korb_m_stat_writable_p,        0);
    korb_class_def_cfn(c, slots[2], "writable_real?",   korb_m_stat_writable_real_p,   0);
    korb_class_def_cfn(c, slots[2], "executable?",      korb_m_stat_executable_p,      0);
    korb_class_def_cfn(c, slots[2], "executable_real?", korb_m_stat_executable_real_p, 0);
    korb_class_def_cfn(c, slots[2], "size?",      korb_m_stat_size_p,    0);
    korb_class_def_cfn(c, slots[2], "dev_major",  korb_m_stat_dev_major, 0);
    korb_class_def_cfn(c, slots[2], "dev_minor",  korb_m_stat_dev_minor, 0);
    korb_class_def_cfn(c, slots[2], "rdev_major", korb_m_stat_rdev_major, 0);
    korb_class_def_cfn(c, slots[2], "rdev_minor", korb_m_stat_rdev_minor, 0);
    korb_class_def_cfn(c, slots[2], "birthtime",  korb_m_stat_birthtime, 0);
    /* Dir — pwd / exist? + instance objects (Dir.open/new).  Superclass = Object
     * so Dir instances inherit the universal methods (class, is_a?, …). */
    slots[2] = (korb_class_new(c, slots + 2, korb_intern_lit(vm, "Dir", 3),
                               korb_const_get(vm, korb_intern_lit(vm, "Object", 6)))).value;
    korb_const_define(c, korb_intern_lit(vm, "Dir", 3), slots[2]);
    slots[3] = korb_obj_singleton(c, slots + 3, slots[2]).value;
    korb_class_def_cfn(c, slots[3], "pwd",     korb_m_dir_pwd,     0);
    korb_class_def_cfn(c, slots[3], "getwd",   korb_m_dir_pwd,     0);
    korb_class_def_cfn(c, slots[3], "exist?",  korb_m_dir_exist_p, 1);
    korb_class_def_cfn(c, slots[3], "mkdir",    korb_m_dir_mkdir,    -1);
    korb_class_def_cfn(c, slots[3], "rmdir",    korb_m_dir_rmdir,    -1);
    korb_class_def_cfn(c, slots[3], "delete",   korb_m_dir_rmdir,    -1);
    korb_class_def_cfn(c, slots[3], "unlink",   korb_m_dir_rmdir,    -1);
    korb_class_def_cfn(c, slots[3], "entries",  korb_m_dir_entries,  -1);
    korb_class_def_cfn(c, slots[3], "children", korb_m_dir_children, -1);
    korb_class_def_cfn_blk(c, slots[3], "glob", korb_m_dir_glob, -1);
    korb_class_def_cfn_blk(c, slots[3], "[]",   korb_m_dir_aref, -1);
    korb_class_def_cfn_blk(c, slots[3], "__chdir", korb_m_dir_chdir, -1);   /* the prelude wraps it to default to Dir.home */
    korb_class_def_cfn_blk(c, slots[3], "fchdir", korb_m_dir_fchdir, -1);
    korb_class_def_cfn(c, slots[3], "chroot",    korb_m_dir_chroot,    1);
    korb_class_def_cfn_blk(c, slots[3], "open", korb_m_dir_open,    -1);   /* Dir.open [ {|d|} ] */
    korb_class_def_cfn_blk(c, slots[3], "new",  korb_m_dir_s_new,   -1);   /* Dir.new (Class#new: no block, runs #initialize) */
    /* Dir instance methods (eager-entry cursor object). */
    korb_class_def_cfn(c, slots[2], "initialize", korb_m_dir_initialize, -1);
    korb_class_def_cfn(c, slots[2], "read",       korb_m_dir_read,       0);
    korb_class_def_cfn_blk(c, slots[2], "each",   korb_m_dir_each,       0);
    korb_class_def_cfn(c, slots[2], "path",       korb_m_dir_path,       0);
    korb_class_def_cfn(c, slots[2], "to_path",    korb_m_dir_path,       0);
    korb_class_def_cfn(c, slots[2], "inspect",    korb_m_dir_inspect,    0);
    korb_class_def_cfn(c, slots[2], "pos",        korb_m_dir_pos,        0);
    korb_class_def_cfn(c, slots[2], "tell",       korb_m_dir_pos,        0);
    korb_class_def_cfn(c, slots[2], "pos=",       korb_m_dir_pos_set,    1);
    korb_class_def_cfn(c, slots[2], "seek",       korb_m_dir_seek,       1);
    korb_class_def_cfn(c, slots[2], "rewind",     korb_m_dir_rewind,     0);
    korb_class_def_cfn(c, slots[2], "close",      korb_m_dir_close,      0);
    korb_class_def_cfn(c, slots[2], "children",   korb_m_dir_i_children, 0);
    /* File::Constants module + open/seek/fnmatch/lock flags (Linux values).
     * Owned by the module and included into File/IO, so File::RDONLY,
     * IO::SEEK_SET and File::Constants.constants all behave like CRuby. */
    slots[1] = (korb_class_new(c, slots + 1, korb_intern_lit(vm, "Constants", 9), KORB_NIL)).value;
    VAL2CLASS(slots[1])->is_module = 1;                /* File::Constants is a module */
    ARO_STORE(c, VAL2CLASS(slots[1]), (korb_value *)(uintptr_t)&VAL2CLASS(slots[1])->enclosing, slots[0]); KORB_NAMING_CHANGED(c->vm);
    korb_const_define_owned(c, korb_intern_lit(vm, "Constants", 9), slots[1], slots[0]);
    static const struct { const char *n; long v; } fc[] = {
        {"RDONLY",0},{"WRONLY",1},{"RDWR",2},{"APPEND",1024},{"CREAT",64},{"EXCL",128},
        {"NOCTTY",256},{"TRUNC",512},{"NONBLOCK",2048},{"SYNC",1052672},{"DSYNC",4096},
        {"RSYNC",1052672},{"DIRECT",16384},{"NOFOLLOW",131072},{"BINARY",0},
        {"SHARE_DELETE",0},{"TMPFILE",4259840},{"NOATIME",262144},
        {"FNM_NOESCAPE",1},{"FNM_PATHNAME",2},{"FNM_DOTMATCH",4},{"FNM_CASEFOLD",8},
        {"FNM_EXTGLOB",16},{"FNM_SYSCASE",0},{"FNM_SHORTNAME",0},
        {"LOCK_SH",1},{"LOCK_EX",2},{"LOCK_UN",8},{"LOCK_NB",4},
        {"NULL",-1},   /* placeholder: overwritten by the String below */
    };
    for (size_t i = 0; i < sizeof(fc) / sizeof(fc[0]); i++)
        korb_const_define_owned(c, korb_intern(vm, fc[i].n, (uint32_t)strlen(fc[i].n)), LONG2FIX(fc[i].v), slots[1]);
    /* Stage each String in a slot first.  C does not order argument evaluation,
     * and gcc evaluates right-to-left: written as one call, `slots[N]` (the
     * owner) is loaded BEFORE korb_str_new runs, so a collection inside the
     * allocation moves the owner and the pre-loaded, now-stale pointer is what
     * gets baked into vm->const_owners.  It stays there forever (the root scan
     * forwards the slot, not the copy that was already taken), and once the
     * address is reused it points into the middle of an unrelated object. */
    slots[4] = korb_str_new(c, slots + 5, "/dev/null", 9).value;
    korb_const_define_owned(c, korb_intern_lit(vm, "NULL", 4), slots[4], slots[1]);
    slots[4] = korb_str_new(c, slots + 5, "/", 1).value;
    korb_const_define_owned(c, korb_intern_lit(vm, "SEPARATOR", 9), slots[4], slots[0]);
    slots[4] = korb_str_new(c, slots + 5, "/", 1).value;
    korb_const_define_owned(c, korb_intern_lit(vm, "Separator", 9), slots[4], slots[0]);
    slots[4] = korb_str_new(c, slots + 5, ":", 1).value;
    korb_const_define_owned(c, korb_intern_lit(vm, "PATH_SEPARATOR", 14), slots[4], slots[0]);
    korb_const_define_owned(c, korb_intern_lit(vm, "ALT_SEPARATOR", 13),  KORB_NIL, slots[0]);   /* nil on POSIX */
    /* File includes File::Constants (IO does too — see korb_init_io, which
     * runs after this and creates the IO class). */
    (void)korb_do_include(c, slots + 3, slots[0], KORB_SLICE_MAKE(&slots[1], 1));
}
