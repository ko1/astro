/* koruby v2 — main.c: CLI + run + AOT bake (docs/v2_spec.md §3).
 *
 * AOT semantics (koruby pattern, v2_spec §3.4): `--aot-compile` always
 * executes AND bakes at exit; a plain run swaps in cached SDs when the
 * structural hash matches; `--plain` ignores the code store entirely.
 */

#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/resource.h>
#ifndef PATH_MAX
#  define PATH_MAX 4096          /* wasi-libc does not define it */
#endif

#include "node.h"
#include "astro_node.h"      /* astro_emit_ast_c_program_params (--build) */
#include "astro_code_store.h"
#include "astro_build.h"
#include "precise_gc/gc.h"

struct koruby_option OPTION;

/* The prelude (Enumerable mixin, Proc#curry, minimal Encoding/Exception/Errno,
 * Object#to_enum, ...) lives as ordinary Ruby under prelude/.  The files are
 * read + concatenated in this order at startup and run before the user program;
 * their method-body SDs are baked once into preload_store/all.so (ensure_preload),
 * not into every program's code store. */
#define KORUBY_PRELUDE_DIR  KORUBY_SRC_DIR "/prelude"
/* Also the single source of truth for the baked variant: tools/
 * gen_prelude_blob.rb parses this initializer (KORUBY_PRELUDE_BLOB builds
 * read the blob and never touch the list — hence the unused attribute). */
__attribute__((unused)) static const char *const KORUBY_PRELUDE_FILES[] = {
    "enumerable.rb", "enumerator.rb", "proc.rb", "hash.rb", "set.rb", "encoding.rb", "exception.rb", "numeric.rb",
    "module.rb", "time.rb", "io.rb", "io_buffer.rb", "stringio.rb", "marshal.rb", "system.rb",
    "tracepoint.rb", "ractor.rb", "cfunc_sigs.rb",
};

static void
usage(FILE *fp)
{
    fprintf(fp,
        "usage: koruby [flags] [--] [script.rb] [args...]\n"
        "       koruby -e 'code' [args...]\n"
        "\n"
        "sample flags:\n"
        "  -e CODE       execute CODE\n"
        "  --dump-ast    print the parsed AST and exit\n"
        "  --ccs         clear code_store/ before continuing\n"
        "\n");
    astro_print_build_help(fp);
}


/* argv[0], which CRuby's own messages start with ("/usr/bin/ruby: invalid option ...") */
static const char *korb_progname = "ruby";

/* --enable=NAME / --disable-NAME.  CRuby matches NAME as a prefix of a known
 * feature and treats '-' and '_' alike, so `--enable=gem` reaches `gems`. */
#define KORUBY_COPYRIGHT_YEAR 2026   /* RUBY_RELEASE_YEAR of the CRuby it follows */
static bool koruby_fsl_given;   /* --enable/--disable named frozen_string_literal (or all): the cli's then beats RUBYOPT's */
static void
koruby_apply_feature_one(const char *const name, const bool on)
{
    static const char *const features[] = {
        "gems", "error_highlight", "did_you_mean", "syntax_suggest",
        "rubyopt", "frozen_string_literal", "yjit", "zjit",
    };
    char norm[64];
    size_t n = 0;
    for (const char *p = name; *p && n + 1 < sizeof(norm); p++) norm[n++] = *p == '-' ? '_' : *p;
    norm[n] = '\0';
    if (n == 0) return;

    if (strcmp(norm, "all") == 0) {
        OPTION.frozen_literals = on; koruby_fsl_given = true;   /* (CRuby's --disable=all still chills literals) */
        OPTION.no_rubyopt = !on;
        OPTION.no_gems = !on;
        OPTION.no_did_you_mean = !on;
        OPTION.no_error_highlight = !on;
        OPTION.no_syntax_suggest = !on;
        return;
    }
    for (size_t k = 0; k < sizeof(features) / sizeof(features[0]); k++) {
        if (n >= strlen(features[k]) + 1 || strncmp(norm, features[k], n) != 0) continue;
        if (strcmp(features[k], "frozen_string_literal") == 0) { OPTION.frozen_literals = on; OPTION.fsl_off = !on; koruby_fsl_given = true; }
        else if (strcmp(features[k], "rubyopt") == 0)          OPTION.no_rubyopt = !on;
        else if (strcmp(features[k], "gems") == 0)             OPTION.no_gems = !on;
        else if (strcmp(features[k], "did_you_mean") == 0)     OPTION.no_did_you_mean = !on;
        else if (strcmp(features[k], "error_highlight") == 0)  OPTION.no_error_highlight = !on;
        else if (strcmp(features[k], "syntax_suggest") == 0)   OPTION.no_syntax_suggest = !on;
        return;                                          /* the rest are accepted no-ops */
    }
    fprintf(stderr, "%s: warning: unknown argument for --%s: '%s'\n", korb_progname,
            on ? "enable" : "disable", name);
    fprintf(stderr, "%s: warning: features are [gems, error_highlight, did_you_mean, "
                    "syntax_suggest, rubyopt, frozen_string_literal, yjit, zjit].\n", korb_progname);
}

/* CRuby's ruby_each_words: the argument is a list split at blanks and commas (`--disable=did_you_mean,error_highlight`). */
static void
koruby_apply_feature(const char *const names, const bool on)
{
    const char *p = names;
    while (*p) {
        while (isspace((unsigned char)*p) || *p == ',') p++;
        if (!*p) break;
        const char *e = p;
        while (*e && !isspace((unsigned char)*e) && *e != ',') e++;
        char *const word = strndup(p, (size_t)(e - p));
        if (!word) abort();
        koruby_apply_feature_one(word, on);
        free(word);
        p = e;
    }
}

/* -I / -r lists: CRuby caps neither, and a fixed array silently DROPS the
 * extras (a bundler-style invocation easily passes 150 -I flags and then fails
 * with "cannot load such file"). */
struct strvec { const char **v; int n, capa; };
static void
strvec_push(struct strvec *const sv, const char *const s)
{
    if (sv->n == sv->capa) {
        sv->capa = sv->capa ? sv->capa * 2 : 16;
        sv->v = realloc(sv->v, sizeof(*sv->v) * (size_t)sv->capa);
        if (!sv->v) abort();
    }
    sv->v[sv->n++] = s;
}

/* A single -I may carry several directories separated by the platform PATH
 * separator (rspec-support builds `-I#{$LOAD_PATH.join(":")}` that way). */
static void
strvec_push_path_list(struct strvec *const sv, const char *const s)
{
    const char *p = s;
    for (;;) {
        const char *const sep = strchr(p, ':');
        if (sep == NULL) { if (*p) strvec_push(sv, p); return; }
        if (sep != p) {
            char *const dup = malloc((size_t)(sep - p) + 1);
            if (!dup) abort();
            memcpy(dup, p, (size_t)(sep - p));
            dup[sep - p] = '\0';
            strvec_push(sv, dup);
        }
        p = sep + 1;
    }
}

/* CRuby's need_argument: a long option given no value. */
static __attribute__((noreturn)) void koruby_missing_arg(const char *const name, const int n) {
    fprintf(stderr, "%s: missing argument for --%.*s (RuntimeError)\n", korb_progname, n, name);
    exit(1);
}

/* ruby.c's set_option_encoding_once: a different second name for the same default is an error */
static void koruby_enc_once(const bool ext, const char *const e, const size_t n)
{
    const char **const slot = ext ? &OPTION.extenc : &OPTION.intenc;
    if (*slot != NULL && (strlen(*slot) != n || strncasecmp(*slot, e, n) != 0)) {
        fprintf(stderr, "%s: default_%s already set to %s (RuntimeError)\n", korb_progname, ext ? "external" : "internal", *slot);
        exit(1);
    }
    char *const d = strndup(e, n);
    if (!d) abort();
    *slot = d;
}

/* One CRuby-compatible command-line flag.  Shared by the argv loop and RUBYOPT
 * (which accepts a subset).  `next_arg` supplies the separate-word form of
 * -I/-r/-E/--*-encoding when there is one; RUBYOPT passes NULL (only the joined
 * form).  Returns 0 for a flag this build does not accept, 1 when handled, and
 * 2 when handled *and* `next_arg` was consumed. */
static int
koruby_apply_flag(const char *a, const char *next_arg,
                  struct strvec *const load_dirs, struct strvec *const req_libs)
{
    if (strncmp(a, "-I", 2) == 0) {
        const char *const dir = a[2] ? a + 2 : next_arg;
        if (dir) strvec_push_path_list(load_dirs, dir);   /* one -I may carry a PATH-separated list (CRuby) */
        return (a[2] || !dir) ? 1 : 2;
    }
    if (strncmp(a, "-r", 2) == 0) {
        const char *const lib = a[2] ? a + 2 : next_arg;
        if (lib) strvec_push(req_libs, lib);
        return (a[2] || !lib) ? 1 : 2;
    }
    if (strcmp(a, "-w") == 0 || strncmp(a, "-W", 2) == 0) {
        if (strncmp(a, "-W:", 3) == 0) {
            if (OPTION.wcat_cnt < sizeof OPTION.wcat / sizeof OPTION.wcat[0]) OPTION.wcat[OPTION.wcat_cnt++] = a + 3;
            return 1;
        }
        if (strcmp(a, "-w") == 0 || strcmp(a, "-W") == 0 || strcmp(a, "-W2") == 0) {
            OPTION.verbose_warn = 1;
            /* a later -w turns back on what an earlier -W:no-deprecated turned off (CRuby applies them in order) */
            if (OPTION.wcat_cnt != 0 && OPTION.wcat_cnt + 2 <= sizeof OPTION.wcat / sizeof OPTION.wcat[0]) {
                OPTION.wcat[OPTION.wcat_cnt++] = "deprecated";
                OPTION.wcat[OPTION.wcat_cnt++] = "experimental";
            }
        }
        else if (strcmp(a, "-W0") == 0) OPTION.verbose_warn = -1;
        else if (strcmp(a, "-W1") == 0) OPTION.verbose_warn = 2;       /* explicit default ($VERBOSE=false) */
        return 1;
    }
    if (strcmp(a, "-d") == 0 || strcmp(a, "--debug") == 0) { OPTION.debug = true; OPTION.verbose_warn = 1; OPTION.debug_fsl = true; return 1; }
    if (strcmp(a, "--verbose") == 0) { OPTION.verbose_warn = 1; return 1; }   /* RUBYOPT=--verbose */
    /* --debug=frozen-string-literal / --debug-frozen-string-literal: CRuby's "created at" note on a FrozenError
     * (the other --debug= words are CRuby's internal ones, accepted so the run goes on) */
    if (strcmp(a, "--debug-frozen-string-literal") == 0 || strcmp(a, "--debug=frozen-string-literal") == 0) { OPTION.debug_fsl = true; return 1; }
    if (strncmp(a, "--debug=", 8) == 0) return 1;
    if (strncmp(a, "-K", 2) == 0) {
        switch (a[2]) {
          case 'a': case 'A': case 'n': case 'N': case '\0': OPTION.kcode = "ASCII-8BIT"; break;
          case 'e': case 'E': OPTION.kcode = "EUC-JP";  break;
          case 'u': case 'U': OPTION.kcode = "UTF-8";   break;
          case 's': case 'S': OPTION.kcode = "Windows-31J"; break;
          default: break;                                   /* unknown code: ignored, as CRuby does */
        }
        return 1;
    }
    if (strncmp(a, "--external-encoding", 19) == 0 || strncmp(a, "--internal-encoding", 19) == 0) {
        const bool ext = a[2] == 'e';
        if (a[19] != '\0' && a[19] != '=') return 0;
        const char *const spec = a[19] == '=' ? a + 20 : next_arg;
        if (!spec || !*spec) koruby_missing_arg(a + 2, 17);
        koruby_enc_once(ext, spec, strlen(spec));
        return a[19] == '=' ? 1 : 2;
    }
    if (strncmp(a, "--backtrace-limit", 17) == 0 && (a[17] == '\0' || a[17] == '=')) {
        const char *const spec = a[17] == '=' ? a + 18 : next_arg;
        if (!spec || !*spec) koruby_missing_arg("backtrace-limit", 15);
        char *e; errno = 0;
        const long n = strtol(spec, &e, 10);
        if (errno == ERANGE || n < -1 || *e) {           /* CRuby's BACKTRACE_LENGTH_LIMIT_VALID_P */
            fprintf(stderr, "%s: wrong limit for backtrace length (RuntimeError)\n", korb_progname);
            exit(1);
        }
        OPTION.backtrace_limit = n;
        OPTION.backtrace_limit_given = true;
        return a[17] == '=' ? 1 : 2;
    }
    if (strncmp(a, "--dump", 6) == 0 && (a[6] == '\0' || a[6] == '=')) {   /* parse only (and show what koruby can) */
        const char *const spec = a[6] == '=' ? a + 7 : next_arg;
        if (!spec || !*spec) koruby_missing_arg("dump", 4);
        for (const char *w = spec; *w; ) {               /* words: "parsetree+error_tolerant", "syntax,insns" */
            size_t n = strcspn(w, ",+ ");
            if (n == 6 && strncmp(w, "syntax", 6) == 0) OPTION.syntax_check = true;
            else if ((n == 9 && strncmp(w, "parsetree", 9) == 0) || (n == 5 && strncmp(w, "parse", 5) == 0)) OPTION.dump_mode = 1;
            else if (n > 0 && OPTION.dump_mode == 0 && strncmp(w, "error_tolerant", n) != 0) OPTION.dump_mode = 2;
            w += n;
            if (*w) w++;
        }
        return a[6] == '=' ? 1 : 2;
    }
    if (strcmp(a, "-y") == 0 || strcmp(a, "--yydebug") == 0) { if (OPTION.dump_mode == 0) OPTION.dump_mode = 2; return 1; }
    if (strncmp(a, "-E", 2) == 0 || strncmp(a, "--encoding=", 11) == 0 || strcmp(a, "--encoding") == 0) {
        const bool word = strcmp(a, "--encoding") == 0;   /* `--encoding ext:int` */
        const char *spec = word ? next_arg : a[1] == 'E' ? (a[2] ? a + 2 : next_arg) : a + 11;
        const bool used_next = (word || (a[1] == 'E' && !a[2])) && spec;
        if (!spec || !*spec) {
            if (a[1] == 'E') { fprintf(stderr, "%s: missing argument for -E (RuntimeError)\n", korb_progname); exit(1); }
            koruby_missing_arg("encoding", 8);
        }
        const char *const c1 = strchr(spec, ':');
        if (c1 == NULL) { koruby_enc_once(true, spec, strlen(spec)); return used_next ? 2 : 1; }
        if (c1 > spec) koruby_enc_once(true, spec, (size_t)(c1 - spec));
        const char *const in = c1 + 1, *const c2 = strchr(in, ':');
        if (c2 == NULL) { if (*in) koruby_enc_once(false, in, strlen(in)); return used_next ? 2 : 1; }
        if (c2 > in) koruby_enc_once(false, in, (size_t)(c2 - in));
        if (c2[1]) {
            fprintf(stderr, "%s: extra argument for %s: %s (RuntimeError)\n", korb_progname, a[1] == 'E' ? "-E" : "--encoding", c2 + 1);
            exit(1);
        }
        return used_next ? 2 : 1;
    }
    if (strcmp(a, "-U") == 0) { koruby_enc_once(false, "UTF-8", 5); return 1; }
    if (strcmp(a, "-s") == 0) { OPTION.switch_args = true; return 1; }
    if (a[0] == '-' && a[1] == 'i') { OPTION.inplace = a + 2; return 1; }
    if (strcmp(a, "-n") == 0) { OPTION.loop_gets = true; return 1; }
    if (strcmp(a, "-p") == 0) { OPTION.loop_gets = OPTION.loop_print = true; return 1; }
    if (strcmp(a, "-a") == 0) { OPTION.auto_split = true; return 1; }
    /* $-a / $-p / $-l are read-only reflections of the switches; the loop
     * wrapper sets them through __set_gvar. */
    if (strcmp(a, "-l") == 0) { OPTION.chomp_lines = true; return 1; }
    if (a[0] == '-' && a[1] == 'F' && a[2]) { OPTION.field_sep = a + 2; return 1; }   /* -Fpattern (joined only, as CRuby) */
    if (strncmp(a, "-x", 2) == 0) {                     /* -x[DIR]: DIR is chdir'd into first */
        OPTION.skip_to_ruby = true;
        const char *const dir = a[2] ? a + 2 : NULL;
        if (dir && chdir(dir) != 0) { perror("koruby: -x"); exit(1); }
        return 1;
    }
    if (strncmp(a, "-C", 2) == 0 || strncmp(a, "-X", 2) == 0) {   /* chdir before running */
        const char *const dir = a[2] ? a + 2 : next_arg;
        if (!dir) { fprintf(stderr, "%s: Can't chdir (fatal)\n", korb_progname); exit(1); }
        if (chdir(dir) != 0) { fprintf(stderr, "%s: Can't chdir to %s (fatal)\n", korb_progname, dir); exit(1); }
        return a[2] ? 1 : 2;
    }
    if (strcmp(a, "-c") == 0) { OPTION.syntax_check = true; return 1; }
    if (a[0] == '-' && a[1] == '0') {                   /* -0[octal]: the input record separator */
        unsigned v = 0; int nd = 0;
        for (const char *p = a + 2; *p >= '0' && *p <= '7'; p++) { v = v * 8u + (unsigned)(*p - '0'); nd++; }
        if (a[2] && nd == 0) return 0;                  /* -0x… is not a flag */
        OPTION.rec_sep_given = true;
        if (nd == 0)        { OPTION.rec_sep = "\0"; OPTION.rec_sep_len = 1; }   /* bare -0 → NUL */
        else if (v == 0)    { OPTION.rec_sep = ""; OPTION.rec_sep_len = 0; }     /* -00 → paragraph mode ($/ = "") */
        else if (v > 0377u) { OPTION.rec_sep = NULL; OPTION.rec_sep_len = 0; }    /* -0777 → slurp (nil) */
        else { static char sep[2]; sep[0] = (char)v; sep[1] = '\0'; OPTION.rec_sep = sep; OPTION.rec_sep_len = 1; }
        return 1;
    }
    if (strncmp(a, "--disable", 9) == 0 || strncmp(a, "--enable", 8) == 0) {
        const bool on = a[2] == 'e';
        const char *feat = a + (on ? 8 : 9);
        int took = 1;
        if (*feat == '=' || *feat == '-') feat++;
        else if (*feat != '\0') return false;            /* --enablefoo is not a flag */
        else if (next_arg != NULL) { feat = next_arg; took = 2; }   /* `--enable all` */
        else { fprintf(stderr, "%s: missing argument for --%s (RuntimeError)\n", korb_progname, on ? "enable" : "disable"); exit(1); }
        koruby_apply_feature(feat, on);
        return took;
    }
    if (strcmp(a, "--copyright") == 0) {                  /* CRuby's ruby_show_copyright: the line, then exit */
        printf("ruby - Copyright (C) 1993-%d Yukihiro Matsumoto\n", KORUBY_COPYRIGHT_YEAR);
        exit(0);
    }
    if (strncmp(a, "--parser=", 9) == 0) return 1;        /* prism is the only parser here (parse.y is accepted too) */
    if (strcmp(a, "-\r") == 0) return 1;                  /* a lone CR (a DOS shebang line): ignored, as CRuby */
    return 0;
}

/* The switches on a `#!...ruby -s -pi.bak` line (CRuby's load_file_internal): the words after the one naming
 * ruby, clustered the way the command line clusters them, up to the first word that is not a switch. */
static void
koruby_apply_shebang(const char *const line, const size_t n, struct strvec *const load_dirs, struct strvec *const req_libs)
{
    if (n > 0 && line[n - 1] == '\r')
        fprintf(stderr, "%s:1: warning: shebang line ending with \\r may cause problems\n", korb_progname);
    const char *const r = memmem(line, n, "ruby", 4);
    if (r == NULL) return;
    const char *p = r + 4, *const end = line + n;
    while (p < end && *p != ' ' && *p != '\t') p++;     /* the rest of the interpreter's own word */
    for (;;) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) p++;
        if (p >= end || *p != '-') return;
        const char *q = p;
        while (q < end && *q != ' ' && *q != '\t' && *q != '\r') q++;
        if (q - p == 2 && p[1] == '-') return;            /* "--" ends them */
        char *const w0 = strndup(p, (size_t)(q - p));      /* kept: a flag may keep pointing into it (-i.bak) */
        if (!w0) abort();
        char *w = w0;
        while (w[0] == '-' && w[1]) {
            if (w[1] != '-' && w[2] && (strchr("acdlnpsUw", w[1]) || w[1] == '0')) {
                size_t k = 2;
                if (w[1] == '0') while (w[k] >= '0' && w[k] <= '7' && k < 5) k++;
                if (w[k]) {
                    char head[8];
                    memcpy(head, w, k); head[k] = '\0';
                    (void)koruby_apply_flag(head, NULL, load_dirs, req_libs);
                    w += k - 1; w[0] = '-';
                    continue;
                }
            }
            (void)koruby_apply_flag(w, NULL, load_dirs, req_libs);
            break;
        }
        p = q;
    }
}

/* -S: resolve a bare script name against $RUBYPATH then $PATH.  CRuby looks for
 * a readable file here, not an executable one (its own fixtures are mode 644). */
static const char *
koruby_search_script(const char *const name)
{
    if (strchr(name, '/') != NULL) return name;
    for (int src = 0; src < 2; src++) {
        const char *const list = getenv(src == 0 ? "RUBYPATH" : "PATH");
        if (!list) continue;
        for (const char *p = list; *p; ) {
            const char *const sep = strchr(p, ':');
            size_t dlen = sep ? (size_t)(sep - p) : strlen(p);
            const char *dir = p;
            char home_dir[PATH_MAX * 2];
            if (dlen > 0 && p[0] == '~' && (dlen == 1 || p[1] == '/')) {   /* dln_find: "~" is $HOME */
                const char *const home = getenv("HOME");
                if (home != NULL) {
                    const int hl = snprintf(home_dir, sizeof home_dir, "%s%.*s", home, (int)(dlen - 1), p + 1);
                    if (hl > 0 && (size_t)hl < sizeof home_dir) { dir = home_dir; dlen = (size_t)hl; }
                }
            }
            if (dlen > 0 && dlen + strlen(name) + 2 >= PATH_MAX) {
                if (OPTION.verbose_warn == 1) {               /* CRuby's dln_warning, -w only */
                    const size_t nl = strlen(name);
                    fprintf(stderr, "%s: warning: openpath: pathname too long (ignored)\n\tDirectory \"%.*s\"%s\n\tFile \"%.*s\"%s\n",
                            korb_progname, (int)(dlen > 100 ? 100 : dlen), dir, dlen > 100 ? "..." : "",
                            (int)(nl > 100 ? 100 : nl), name, nl > 100 ? "..." : "");
                }
            } else if (dlen > 0) {
                char buf[PATH_MAX];
                memcpy(buf, dir, dlen);
                buf[dlen] = '/';
                strcpy(buf + dlen + 1, name);
                if (access(buf, R_OK) == 0) return strdup(buf);
            }
            if (!sep) break;
            p = sep + 1;
        }
    }
    return name;                                    /* not found: fail as usual */
}

static char *
read_file_all(const char *path, size_t *len_out)
{
    const int fd = strcmp(path, "-") == 0 ? STDIN_FILENO : open(path, O_RDONLY);
    if (fd < 0) {
        /* CRuby's wording, which scripts and specs match on: it is a LoadError */
        fprintf(stderr, "%s: %s -- %s (LoadError)\n", korb_progname, strerror(errno), path);
        exit(1);
    }
    {   struct stat st;                                 /* a directory opens fine but is no script */
        if (fd != STDIN_FILENO && fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
            fprintf(stderr, "%s: %s -- %s (LoadError)\n", korb_progname, strerror(EISDIR), path);
            exit(1);
        } }
    size_t capa = 1 << 16, len = 0, line = 0;   /* line: start of the first line not yet checked for __END__ */
    char *buf = malloc(capa);
    if (!buf) abort();
    for (;;) {
        if (len + 1 >= capa) {
            capa *= 2;
            buf = realloc(buf, capa);
            if (!buf) abort();
        }
        const ssize_t n = read(fd, buf + len, capa - len - 1);
        if (n < 0) { if (errno == EINTR) continue; break; }
        if (n == 0) break;
        len += (size_t)n;
        if (fd != STDIN_FILENO) continue;
        /* stdin stops at a complete __END__ line: the rest stays readable (DATA, or a pipe the parent keeps talking on) */
        bool end_seen = false;
        for (const char *nl; !end_seen && (nl = memchr(buf + line, '\n', len - line)) != NULL; line = (size_t)(nl - buf) + 1) {
            const size_t ll = (size_t)(nl - buf) - line;
            end_seen = (ll == 7 || (ll == 8 && buf[line + 7] == '\r')) && memcmp(buf + line, "__END__", 7) == 0;
        }
        if (end_seen) break;
    }
    if (fd != STDIN_FILENO) close(fd);
    buf[len] = '\0';
    *len_out = len;
    return buf;
}

#define KORUBY_PRELUDE_NFILES (sizeof(KORUBY_PRELUDE_FILES) / sizeof(KORUBY_PRELUDE_FILES[0]))

#ifdef KORUBY_PRELUDE_BLOB
/* Prelude source baked into the binary (tools/gen_prelude_blob.rb — same
 * concatenation as the file path below).  Used by the wasm interpreter so
 * startup needs no filesystem mount; native keeps reading the files so a
 * prelude edit takes effect without a rebuild. */
extern const char koruby_prelude_blob[];
extern const size_t koruby_prelude_blob_len;
static char *
load_prelude_source(size_t *len_out)
{
    char *const buf = malloc(koruby_prelude_blob_len + 1);
    if (!buf) abort();
    memcpy(buf, koruby_prelude_blob, koruby_prelude_blob_len);
    buf[koruby_prelude_blob_len] = '\0';
    *len_out = koruby_prelude_blob_len;
    return buf;
}
#else
/* Read + concatenate the prelude files (in KORUBY_PRELUDE_FILES order) into one
 * malloc'd, NUL-terminated source buffer. */
static char *
load_prelude_source(size_t *len_out)
{
    char *buf = NULL; size_t total = 0;
    for (size_t i = 0; i < KORUBY_PRELUDE_NFILES; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", KORUBY_PRELUDE_DIR, KORUBY_PRELUDE_FILES[i]);
        size_t flen; char *const fsrc = read_file_all(path, &flen);
        buf = realloc(buf, total + flen + 2);
        if (!buf) abort();
        memcpy(buf + total, fsrc, flen); total += flen;
        buf[total++] = '\n';                          /* keep each file's last line terminated */
        free(fsrc);
    }
    if (!buf) { buf = malloc(1); total = 0; }
    buf[total] = '\0';
    *len_out = total;
    return buf;
}
#endif /* KORUBY_PRELUDE_BLOB */

/* CRuby defines Gem / DidYouMean unless the matching feature is switched off, and
 * `defined?(Gem)` is how programs detect them.  Appending to the prelude source
 * keeps this on the one path that both the native and the wasm build share.
 * Nothing here implements rubygems, and a stub with methods would only lure
 * callers further in — except try_activate, whose honest answer is false
 * (irb's locale search runs `defined?(Gem) and Gem.try_activate(path)`). */
static char *
koruby_prelude_features(size_t *const len_out)
{
    static const char gem_src[] = "\nmodule Gem; def self.try_activate(path) = false; end\n";
    static const char dym_src[] = "\nObject.autoload(:DidYouMean, \"did_you_mean\")\n";   /* CRuby 4.1: loaded on the first detailed_message */
    static const char eh_src[] = "\nObject.autoload(:ErrorHighlight, \"error_highlight\")\n";   /* CRuby 4.1 autoloads it too (Rails calls ErrorHighlight.spot) */
    static const char ss_src[] = "\nObject.autoload(:SyntaxSuggest, \"syntax_suggest\")\n";   /* and the third decorator, for SyntaxError */
    const bool dym = !OPTION.no_did_you_mean && !OPTION.no_gems;   /* CRuby: --disable-gems leaves DidYouMean undefined too */
    const bool eh = !OPTION.no_error_highlight && !OPTION.no_gems;
    const bool ss = !OPTION.no_syntax_suggest && !OPTION.no_gems;
    const size_t add = (OPTION.no_gems ? 0 : sizeof gem_src - 1) +
                       (dym ? sizeof dym_src - 1 : 0) + (eh ? sizeof eh_src - 1 : 0) + (ss ? sizeof ss_src - 1 : 0);
    *len_out = 0;
    if (add == 0) return NULL;
    char *const buf = malloc(add + 1);
    if (!buf) abort();
    size_t n = 0;
    if (!OPTION.no_gems)          { memcpy(buf + n, gem_src, sizeof gem_src - 1); n += sizeof gem_src - 1; }
    if (dym)                      { memcpy(buf + n, dym_src, sizeof dym_src - 1); n += sizeof dym_src - 1; }
    if (eh)                       { memcpy(buf + n, eh_src, sizeof eh_src - 1); n += sizeof eh_src - 1; }
    if (ss)                       { memcpy(buf + n, ss_src, sizeof ss_src - 1); n += sizeof ss_src - 1; }
    buf[n] = '\0';
    *len_out = n;
    return buf;
}

/* Newest mtime among the prelude files — folded into the preload-store version so
 * editing a prelude .rb invalidates the baked SDs. */
#ifndef __wasi__
static uint64_t
prelude_mtime(void)
{
    uint64_t newest = 0;
    for (size_t i = 0; i < KORUBY_PRELUDE_NFILES; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", KORUBY_PRELUDE_DIR, KORUBY_PRELUDE_FILES[i]);
        struct stat st;
        if (stat(path, &st) == 0 && (uint64_t)st.st_mtime > newest) newest = (uint64_t)st.st_mtime;
    }
    return newest;
}
#endif /* !__wasi__ */

/* Number of code-repo entries that belong to the Enumerable prelude (recorded
 * right after the prelude is parsed, before the user program registers any
 * methods).  Entries [0, g_prelude_repo_count) are prelude bodies; they are
 * baked once into preload_store/all.so (see ensure_preload) instead of into
 * every program's code store. */
static uint32_t g_prelude_repo_count;

/* The prelude's specialized dispatchers live here — a fixed .so, identical for
 * every program, dlopen'd as the code store's preload handle.  Absolute path so
 * it resolves regardless of CWD and survives the harness's `rm -rf code_store`
 * (it is a sibling directory, not the program's code_store). */
#define KORUBY_PRELOAD_DIR  KORUBY_SRC_DIR "/preload_store"
#define KORUBY_PRELOAD_SO   KORUBY_SRC_DIR "/preload_store/all.so"

/* SD compile flags — identical for the prelude bake and the program bake so the
 * two .so's are ABI-compatible. */
static void
koruby_extra_cflags(char *buf, size_t n)
{
    snprintf(buf, n,
             "--param=early-inlining-insns=100"
             " -fcf-protection=none"
             /* SLP merges the scalar slot loads of staged children into a 16B
              * vector load right after their scalar stores: store-forwarding
              * fails and the loop stalls (nested_loop 3x under pool mode). */
             " -fno-tree-slp-vectorize"
             /* acct48 binds a stub call by its return address: cross-jumping merges two sites' identical
              * call tails into one instruction, which then reaches the first site's callee for both */
             " -fno-crossjumping"
             /* store motion drops the loop's redundant slot stores; wider jump threading cuts the re-checks after a slow path rejoins */
             " -fgcse-sm --param=max-jump-thread-duplication-stmts=100 --param=max-fsm-thread-path-insns=1000"
             " -I" KORUBY_SRC_DIR
             " -I" ASTRO_RUNTIME_DIR
             " -I" ASTRO_PRISM_INC_DIR
#ifdef KORUBY_CFN_CHECK
             " -DKORUBY_CFN_CHECK"
#endif
             " -DKORB_BIGNUM=%d"   /* SD は本体と同じ多倍長 backend で焼く */
             " -DBARUBY_GC=%d"
#ifdef ARO_GC_YOUNG_MB
             " -DARO_GC_YOUNG_MB=%uu"   /* gc.h's inline bump bound must match the runtime's */
#endif
             , KORB_BIGNUM, BARUBY_GC
#ifdef ARO_GC_YOUNG_MB
             , (unsigned)ARO_GC_YOUNG_MB
#endif
             );   /* framework backend-select macros */
}

#ifndef __wasi__
/* mtime of this binary, used both as the staleness reference and as the code
 * store "version" (a rebuilt interpreter changes the SD ABI + the prelude). */
static uint64_t
exe_mtime(void)
{
    struct stat se;
    return stat("/proc/self/exe", &se) == 0 ? (uint64_t)se.st_mtime : 0;
}

/* Code-store version for the preload bake: newest of the binary and the prelude
 * sources, so a rebuilt interpreter OR an edited prelude .rb rebuilds the SDs. */
static uint64_t
preload_version(void)
{
    uint64_t v = exe_mtime(), p = prelude_mtime();
    return p > v ? p : v;
}

/* preload_store/all.so is stale if missing or older than the preload version. */
static bool
preload_stale(void)
{
    struct stat sso;
    if (stat(KORUBY_PRELOAD_SO, &sso) != 0) return true;
    uint64_t v = preload_version();
    return v != 0 && v > (uint64_t)sso.st_mtime;
}
/* The program store's version too: a store another build baked holds SDs of another
 * ABI, and loading one SEGV'd (a railsbench/code_store left by an older binary). */
uint64_t koruby_store_version(void) { return preload_version(); }
#endif /* !__wasi__ */

/* ------------------------------------------------------------------ builder node hashes
 * prelude_ast.so / req_ast.so carry the bake's HASH of each node whose hash takes no equal hole; HASH of a parent reads
 * them in place of walking (astro_node.c hash_node), as after the parse path's first bind (korb_hash_memo_done keeps). */
struct koruby_ahc { const char *name; NODE *const *nodes; uint32_t n; const uint64_t *hv; const uint32_t *hok; };
static bool koruby_ahc_bit(const uint32_t *const ok, const uint32_t i) { return (ok[i / 32] >> (i % 32)) & 1u; }
/* KORUBY_AST_HASH_CHECK=1: no node gets one; each is compared with a fresh HASH now and, at exit, with what the run's bind
 * memoized (korb_ahc_report) */
static void
koruby_ahc_keep(struct korb_vm *const vm, NODE *const *const nodes, const uint32_t n, const uint64_t *const hv,
                const uint32_t *const hok, const char *const name)
{
    uint32_t same = 0, diff = 0;
    astro_hash_memo_begin();
    for (uint32_t i = 0; i < n; i++) {
        if (!koruby_ahc_bit(hok, i) || nodes[i] == NULL) continue;
        const node_hash_t h = HASH(nodes[i]);
        if (h == hv[i]) { same++; continue; }
        if (diff++ < 8) fprintf(stderr, "koruby: ast hash check: %s node %u (%s): bake %llx, now %llx\n", name, i,
                                nodes[i]->head.kind->default_dispatcher_name, (unsigned long long)hv[i], (unsigned long long)h);
    }
    astro_hash_memo_end();
    fprintf(stderr, "koruby: ast hash check: %s: %u nodes, %u with a hash, at build %u same %u differ\n", name, n, same + diff, same, diff);
    if (vm->ahc_n == vm->ahc_cap) {
        vm->ahc_cap = vm->ahc_cap ? vm->ahc_cap * 2 : 64;
        vm->ahc = realloc(vm->ahc, sizeof(*vm->ahc) * vm->ahc_cap);
        if (!vm->ahc) abort();
    }
    vm->ahc[vm->ahc_n++] = (struct koruby_ahc){ name, nodes, n, hv, hok };
}
static void
korb_ahc_report(const struct korb_vm *const vm)
{
    uint32_t bound = 0, diff = 0;
    for (uint32_t k = 0; k < vm->ahc_n; k++) {
        const struct koruby_ahc *const a = &vm->ahc[k];
        for (uint32_t i = 0; i < a->n; i++) {
            const NODE *const x = a->nodes[i];
            if (!koruby_ahc_bit(a->hok, i) || x == NULL || !x->head.flags.has_hash_value) continue;
            bound++;
            if (x->head.hash_value != a->hv[i] && diff++ < 8)
                fprintf(stderr, "koruby: ast hash check: %s node %u (%s): bake %llx, at its bind %llx\n", a->name, i,
                        x->head.kind->default_dispatcher_name, (unsigned long long)a->hv[i], (unsigned long long)x->head.hash_value);
        }
    }
    if (vm->ahc_n) fprintf(stderr, "koruby: ast hash check: %u files, at bind %u nodes compared, %u differ\n", vm->ahc_n, bound, diff);
}
static void
koruby_hash_tbl_set(struct korb_vm *const vm, NODE *const *const nodes, const uint32_t n, const uint64_t *const hv,
                    const uint32_t *const hok, const char *const name)
{
    const char *const ck = getenv("KORUBY_AST_HASH_CHECK");
    if (ck && strcmp(ck, "1") == 0) { koruby_ahc_keep(vm, nodes, n, hv, hok, name); return; }
    for (uint32_t i = 0; i < n; i++)
        if (koruby_ahc_bit(hok, i) && nodes[i] != NULL) {
            nodes[i]->head.hash_value = hv[i];
            nodes[i]->head.flags.has_hash_value = true;
        }
}
void
koruby_ast_hash_apply(struct korb_vm *const vm, NODE *const *const nodes, const uint32_t n, const uint64_t *const hv,
                      const uint32_t *const hok, const char *const name)
{
    if (OPTION.baking || vm->prof) return;   /* D (P, or a bake's marks) may change a node before its bind */
    koruby_hash_tbl_set(vm, nodes, n, hv, hok, name);
}
/* the prelude's: P puts no D on its bodies (korb_prof_body_ok), so a run with P takes the bake's hashes too */
void
koruby_pa_hash_apply_tbl(struct korb_vm *const vm, NODE *const *const nodes, const uint32_t n, const uint64_t *const hv,
                         const uint32_t *const hok)
{
    if (OPTION.baking) return;
    koruby_hash_tbl_set(vm, nodes, n, hv, hok, "<prelude>");
}
#ifndef KORUBY_EMBED
/* the prelude's, once P is known (koruby_pa_load leaves them) */
static void korb_pa_build_all(struct korb_vm *vm);
static void
koruby_pa_hash_now(CTX *const c)
{
    void (*const f)(CTX *) = c->vm->pa_hash_apply;
    c->vm->pa_hash_apply = NULL;
    const char *const ck = getenv("KORUBY_AST_HASH_CHECK");
    const bool apply = !OPTION.baking && !(ck && strcmp(ck, "1") == 0);   /* as koruby_pa_hash_apply_tbl */
    if (!apply || (!OPTION.bind_lazy && !OPTION.plain)) korb_pa_build_all(c->vm);   /* a body built later would get no hash / no bind */
    if (f != NULL) f(c);
    c->vm->pa_hashed = apply;
    c->vm->pa_plain = OPTION.plain;
}
#endif

#if !defined(__wasi__) && !defined(KORUBY_EMBED)
#include <dlfcn.h>
/* ------------------------------------------------------------------ prelude_ast.so
 * The prelude's parse, prebuilt: koruby_emit_prelude_ast writes its builder (astro_emit_ast_c_program) plus a replay of
 * what the parse noted outside the tree; make compiles it into prelude_ast.so; koruby_pa_load runs it instead of the
 * parse when it was made from this prelude text by this binary. */
/* FNV-1a-like over 8-byte words: any edit changes it, at an eighth of the byte loop's cost (the prelude: about 4M) */
static uint64_t
koruby_pa_digest(const char *const p, const size_t n)
{
    uint64_t h = 1469598103934665603ULL ^ (uint64_t)n;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        memcpy(&w, p + i, 8);
        h = (h ^ w) * 1099511628211ULL;
        h ^= h >> 29;
    }
    for (; i < n; i++) h = (h ^ (unsigned char)p[i]) * 1099511628211ULL;
    return h;
}
/* the prelude files as stat(2) sees them: equal means unchanged without reading them (ctime moves on any write); 0 = a file is missing */
static uint64_t
koruby_pa_stat_sig(void)
{
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < KORUBY_PRELUDE_NFILES; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", KORUBY_PRELUDE_DIR, KORUBY_PRELUDE_FILES[i]);
        struct stat st;
        if (stat(path, &st) != 0) return 0;
        const uint64_t w[] = { (uint64_t)st.st_dev, (uint64_t)st.st_ino, (uint64_t)st.st_size,
                               (uint64_t)st.st_mtim.tv_sec, (uint64_t)st.st_mtim.tv_nsec,
                               (uint64_t)st.st_ctim.tv_sec, (uint64_t)st.st_ctim.tv_nsec };
        h = (h ^ koruby_pa_digest(path, strlen(path))) * 1099511628211ULL;
        h = (h ^ koruby_pa_digest((const char *)w, sizeof w)) * 1099511628211ULL;
    }
    return h ? h : 1;
}
int koruby_emit_id_of(const struct Node *n);   /* node_embed.c */
void koruby_emit_symk_begin(uint32_t base, uint32_t end);   /* node_embed.c */
uint32_t koruby_emit_symk_end(const uint32_t **extra);
static void koruby_ra_put_sym(FILE *fp, const struct korb_vm *vm, uint32_t id);
static int
koruby_pa_id(const struct Node *n, uint32_t *missing)
{
    const int id = koruby_emit_id_of(n);
    if (id < 0 && n != NULL) (*missing)++;
    return id;
}
void koruby_emit_ids_each(void (*fn)(const struct Node *, int, void *), void *a);
struct koruby_hash_rows { uint64_t *hv; uint32_t *ok; uint32_t n; };
static void
koruby_hash_max(const struct Node *const n, const int id, void *const a)
{
    (void)n;
    uint32_t *const m = a;
    if (id >= 0 && (uint32_t)id >= *m) *m = (uint32_t)id + 1;
}
static void
koruby_hash_row(const struct Node *const n, const int id, void *const a)
{
    struct koruby_hash_rows *const r = a;
    const node_hash_t h = HASH((NODE *)(uintptr_t)n);
    if (id < 0 || !n->head.flags.has_hash_value) return;   /* the memo skips a hash that took an equal hole */
    r->hv[id] = h;
    r->ok[id / 32] |= 1u << (id % 32);
}
static void
koruby_hash_rows_make(struct koruby_hash_rows *const r)
{
    koruby_emit_ids_each(koruby_hash_max, &r->n);
    r->hv = calloc((size_t)r->n + 1, sizeof *r->hv);
    r->ok = calloc((size_t)r->n / 32 + 1, sizeof *r->ok);
    if (!r->hv || !r->ok) abort();
    astro_hash_memo_begin();
    koruby_emit_ids_each(koruby_hash_row, r);
    astro_hash_memo_end();
}
/* <pre>_hv / <pre>_hok: the emitted builder's node hashes by id (koruby_ast_hash_apply) */
static void
koruby_hash_rows_write(FILE *const fp, const char *const pre, const struct koruby_hash_rows *const r)
{
    fprintf(fp, "static const uint64_t %s_hv[] = {", pre);
    for (uint32_t i = 0; i < r->n; i++) fprintf(fp, "%s0x%llxULL,", i % 8 ? " " : "\n  ", (unsigned long long)r->hv[i]);
    fprintf(fp, " 0 };\nstatic const uint32_t %s_hok[] = {", pre);
    for (uint32_t i = 0; i <= r->n / 32; i++) fprintf(fp, "%s0x%xU,", i % 8 ? " " : "\n  ", r->ok[i]);
    fprintf(fp, " 0 };\n");
}
static void
koruby_emit_hashes(FILE *const fp, const char *const pre)
{
    struct koruby_hash_rows r = { NULL, NULL, 0 };
    koruby_hash_rows_make(&r);
    koruby_hash_rows_write(fp, pre, &r);
    free(r.hv);
    free(r.ok);
}
struct koruby_pal_ids { NODE **v; uint32_t n; };
static void
koruby_pal_by_id(const struct Node *const n, const int id, void *const a)
{
    struct koruby_pal_ids *const b = a;
    if (id >= 0 && (uint32_t)id < b->n) b->v[id] = (NODE *)(uintptr_t)n;
}
/* ------------------------------------------------------------------ prelude_ast.so's lazy bodies (korb_pa_build)
 * The builder's text is cut by method body: a def's body and the nodes only it reaches get a function of their own,
 * run at the body's first use.  The outer builder makes placeholders for its root and the code repo rows inside it.
 * A body stays outer when it is small, makes a literal object (its fill may GC), has a node with no bake hash (an equal
 * hole) or a node that is not an ALLOC where a placeholder goes, or shares a deferred row with another body. */
#define KORUBY_PAL_MIN 16
extern const struct NodeKind kind_node_def, kind_node_singleton_def;   /* node_alloc.c */
struct koruby_pal {
    const char *t;
    uint32_t n, decl_end, syn;
    uint32_t *beg, *end, *kb, *kn, *kv, kv_n, kv_cap;
    uint32_t *kname, *klen;           /* an ALLOC line's kind name (node_xxx) in t */
    uint8_t *lit, *row, *cand, *pre, *outer, *above, *sts;
    int32_t *own, *cnt, *stamp, *bnum;
    uint32_t nb, *broot;              /* the lazy bodies by number: their roots */
    const uint32_t *hok;
    NODE *const *by_id;
    uint32_t n_sl, n_op;
    const int32_t *sl_id;             /* a srcloc row's node */
    const uint32_t *op_at, *op_ids;   /* an optent row's nodes: op_ids[op_at[j] .. op_at[j + 1]) */
    int32_t *sl_def, *op_def;         /* the body that replays the row when built, -1: at load */
};
static bool koruby_pal_hok(const struct koruby_pal *const p, const uint32_t i) { return (p->hok[i / 32] >> (i % 32)) & 1u; }
static void
koruby_pal_kid(struct koruby_pal *const p, const uint32_t k)
{
    if (p->kv_n == p->kv_cap) {
        p->kv_cap = p->kv_cap ? p->kv_cap * 2 : 65536;
        p->kv = realloc(p->kv, sizeof *p->kv * p->kv_cap);
        if (!p->kv) abort();
    }
    p->kv[p->kv_n++] = k;
}
/* each id's lines, the ids they name, its kind; false: not a shape this cuts */
static bool
koruby_pal_parse(struct koruby_pal *const p, const char *const t, const size_t len)
{
    static const char decl[] = "static NODE *koruby_pa_build_nodes[", arr[] = "koruby_pa_build_nodes[", line[] = "    koruby_pa_build_nodes[";
    const char *const d = strstr(t, decl);
    if (!d || strstr(t, "ASTRO_SD_PROTO") || strstr(t, "astro_cs_pool_attach(")) return false;
    p->t = t;
    p->n = (uint32_t)strtoul(d + sizeof decl - 1, NULL, 10);
    const char *const de = strchr(d, '\n');
    if (!de || p->n == 0) return false;
    p->decl_end = (uint32_t)(de + 1 - t);
    const uint32_t n = p->n;
    p->beg = calloc(n, sizeof *p->beg); p->end = calloc(n, sizeof *p->end); p->kb = calloc(n, sizeof *p->kb); p->kn = calloc(n, sizeof *p->kn);
    p->kname = calloc(n, sizeof *p->kname); p->klen = calloc(n, sizeof *p->klen);
    p->lit = calloc(n, 1); p->row = calloc(n, 1); p->cand = calloc(n, 1); p->pre = calloc(n, 1); p->outer = calloc(n, 1);
    p->above = calloc(n, 1); p->sts = calloc(n, 1);
    p->own = malloc(n * sizeof *p->own); p->cnt = malloc(n * sizeof *p->cnt); p->stamp = malloc(n * sizeof *p->stamp);
    p->bnum = malloc(n * sizeof *p->bnum); p->broot = malloc(n * sizeof *p->broot);
    if (!p->beg || !p->end || !p->kb || !p->kn || !p->kname || !p->klen || !p->lit || !p->row || !p->cand || !p->pre ||
        !p->outer || !p->above || !p->sts || !p->own || !p->cnt || !p->stamp || !p->bnum || !p->broot) abort();
    for (const char *l = t + p->decl_end; l < t + len; ) {
        const char *const nl = memchr(l, '\n', (size_t)(t + len - l));
        const char *const le = nl ? nl + 1 : t + len;
        if ((size_t)(le - l) > sizeof line - 1 && memcmp(l, line, sizeof line - 1) == 0) {
            char *q;
            const unsigned long id = strtoul(l + sizeof line - 1, &q, 10);
            if (id >= n || *q != ']') return false;
            if (p->end[id] == 0) { p->beg[id] = (uint32_t)(l - t); p->kb[id] = p->kv_n; }
            else if (p->end[id] != (uint32_t)(l - t)) return false;   /* one id's lines are one run */
            p->end[id] = (uint32_t)(le - t);
            if (q[1] == ' ' && q[2] == '=' && q[3] == ' ') {
                const char *x = q + 4;
                if (strncmp(x, "ALLOC_", 6) == 0) {
                    const char *e = x + 6;
                    while (e < le && (isalnum((unsigned char)*e) || *e == '_')) e++;
                    p->kname[id] = (uint32_t)(x + 6 - t); p->klen[id] = (uint32_t)(e - x - 6);
                }
                for (; x < le; x++) {
                    if (*x == '"' || *x == '\'') {   /* a C literal: its text names no node */
                        const char qc = *x;
                        for (x++; x < le && *x != qc; x++) if (*x == '\\') x++;
                        continue;
                    }
                    if (*x == 'k' && strncmp(x, arr, sizeof arr - 1) == 0) {
                        koruby_pal_kid(p, (uint32_t)strtoul(x + sizeof arr - 1, NULL, 10));
                        x += sizeof arr - 2;
                    }
                    else if (*x == 'k' && strncmp(x, "korb_lit_cell(", 14) == 0) p->lit[id] = 1;
                }
                p->kn[id] = p->kv_n - p->kb[id];
            }
        }
        l = le;
    }
    for (uint32_t i = 0; i < n; i++) if (p->end[i] == 0) return false;
    for (uint32_t k = 0; k < p->kv_n; k++) if (p->kv[k] >= n) return false;
    return true;
}
static void
koruby_pal_push(uint32_t **const st, uint32_t *const sn, uint32_t *const sc, const uint32_t v)
{
    if (*sn == *sc) { *sc = *sc ? *sc * 2 : 4096; *st = realloc(*st, sizeof **st * *sc); if (!*st) abort(); }
    (*st)[(*sn)++] = v;
}
/* outer[]: what the load builds; from x, not into candidate roots nor (stop_rows) rows some body reaches */
static void
koruby_pal_mark_outer(struct koruby_pal *const p, const uint32_t from, const bool stop_rows, uint32_t **const st, uint32_t *const sc)
{
    uint32_t sn = 0;
    koruby_pal_push(st, &sn, sc, from);
    while (sn) {
        const uint32_t x = (*st)[--sn];
        if (p->outer[x] || p->cand[x] || (stop_rows && p->row[x] && p->cnt[x] > 0 && x != from)) continue;
        p->outer[x] = 1;
        for (uint32_t k = 0; k < p->kn[x]; k++) koruby_pal_push(st, &sn, sc, p->kv[p->kb[x] + k]);
    }
}
struct koruby_pal_kids { NODE **v; uint32_t n, cap; };
static bool
koruby_pal_kid_fn(NODE *const n, void *const a)
{
    struct koruby_pal_kids *const k = a;
    if (k->n == k->cap) { k->cap = k->cap ? k->cap * 2 : 16; k->v = realloc(k->v, sizeof *k->v * k->cap); if (!k->v) abort(); }
    k->v[k->n++] = n;
    return false;
}
/* does an SD made from x reach a placeholder (the children it does not call through their dispatchers) */
static bool
koruby_pal_reach(struct koruby_pal *const p, const uint32_t x)
{
    if (p->sts[x]) return p->sts[x] == 3;
    p->sts[x] = 1;
    NODE *const n = p->by_id[x];
    if (n->head.kind == &kind_node_def || n->head.kind == &kind_node_singleton_def) { p->sts[x] = 2; return false; }   /* passes body and entry, runs neither */
    struct koruby_pal_kids k = { NULL, 0, 0 };
    (*n->head.kind->walk_func)(n, koruby_pal_kid_fn, &k);
    bool r = false;
    for (uint32_t i = 0; i < k.n && !r; i++) {
        if (k.v[i]->head.flags.no_inline) continue;
        const int c = koruby_emit_id_of(k.v[i]);
        if (c < 0) continue;
        if (p->pre[c]) r = true;
        else if (p->outer[c] && p->sts[c] != 1) r = koruby_pal_reach(p, (uint32_t)c);
    }
    free(k.v);
    p->sts[x] = r ? 3 : 2;
    return r;
}
static void
koruby_pal_def_rows(struct koruby_pal *const p, uint8_t *const bad)
{
    for (uint32_t i = 0; i < p->n_sl; i++) {
        const int32_t x = p->sl_id[i];
        p->sl_def[i] = (x >= 0 && p->own[x] >= 0 && !p->pre[x]) ? p->own[x] : -1;
    }
    for (uint32_t j = 0; j < p->n_op; j++) {
        int32_t o = -1;
        for (uint32_t k = p->op_at[j]; k < p->op_at[j + 1]; k++) {
            const uint32_t x = p->op_ids[k];
            if (p->own[x] < 0 || p->pre[x]) continue;
            if (o >= 0 && o != p->own[x]) { bad[o] = bad[p->own[x]] = 1; }
            o = p->own[x];
        }
        p->op_def[j] = o;
    }
}
/* own[x] = the root of the lazy body that builds x, or -1 */
static uint32_t
koruby_pal_plan(struct koruby_pal *const p, const bool verbose)
{
    const uint32_t n = p->n;
    uint32_t *st = NULL, sc = 0, rounds = 0;
    uint8_t *const bad = calloc(n, 1);
    uint32_t *const nint = calloc(n, sizeof(uint32_t));
    if (!bad || !nint) abort();
    uint32_t why_small = 0, why_lit = 0, why_hash = 0, why_kind = 0, why_rows = 0;
    for (;;) {
        rounds++;
        for (uint32_t i = 0; i < n; i++) { p->cnt[i] = 0; p->own[i] = -1; p->stamp[i] = -1; p->outer[i] = 0; p->pre[i] = 0; p->sts[i] = 0; }
        for (uint32_t b = 0; b < n; b++) {
            if (!p->cand[b]) continue;
            uint32_t sn = 0;
            koruby_pal_push(&st, &sn, &sc, b);
            while (sn) {
                const uint32_t x = st[--sn];
                if (p->stamp[x] == (int32_t)b || (p->cand[x] && x != b)) continue;
                p->stamp[x] = (int32_t)b;
                p->cnt[x]++;
                p->own[x] = (int32_t)b;
                for (uint32_t k = 0; k < p->kn[x]; k++) koruby_pal_push(&st, &sn, &sc, p->kv[p->kb[x] + k]);
            }
        }
        koruby_pal_mark_outer(p, p->syn, true, &st, &sc);
        for (uint32_t i = 0; i < n; i++) if (p->cnt[i] > 1 && !p->outer[i]) koruby_pal_mark_outer(p, i, false, &st, &sc);
        for (uint32_t i = 0; i < n; i++) {
            if (p->outer[i] || p->cnt[i] != 1) p->own[i] = -1;
            p->pre[i] = p->own[i] >= 0 && (p->cand[i] || p->row[i]);
        }
        memset(bad, 0, n);
        memset(nint, 0, n * sizeof(uint32_t));
        for (uint32_t i = 0; i < n; i++) {
            const int32_t o = p->own[i];
            if (o < 0) continue;
            nint[o]++;
            if (p->lit[i]) { if (!bad[o]) why_lit++; bad[o] = 1; }
            else if (!koruby_pal_hok(p, i)) { if (!bad[o]) why_hash++; bad[o] = 1; }
            else if (p->pre[i] && p->klen[i] == 0) { if (!bad[o]) why_kind++; bad[o] = 1; }
        }
        for (uint32_t b = 0; b < n; b++) if (p->cand[b] && !bad[b] && nint[b] < KORUBY_PAL_MIN) { why_small++; bad[b] = 1; }
        uint8_t *const rb = calloc(n, 1);
        if (!rb) abort();
        koruby_pal_def_rows(p, rb);
        for (uint32_t b = 0; b < n; b++) if (rb[b] && !bad[b]) { why_rows++; bad[b] = 1; }
        free(rb);
        bool any = false;
        for (uint32_t b = 0; b < n; b++) if (p->cand[b] && bad[b]) { p->cand[b] = 0; any = true; }
        if (!any) break;
    }
    p->nb = 0;
    uint32_t lazy_nodes = 0;
    for (uint32_t b = 0; b < n; b++) {
        p->bnum[b] = -1;
        if (p->cand[b]) { p->bnum[b] = (int32_t)p->nb; p->broot[p->nb++] = b; lazy_nodes += nint[b]; }
    }
    for (uint32_t i = 0; i < n; i++) if (p->outer[i] && !p->pre[i]) p->above[i] = koruby_pal_reach(p, i);
    if (verbose)
        fprintf(stderr, "koruby: prelude lazy bodies: %u bodies, %u of %u nodes, rounds %u; kept: small %u, literal %u, hash %u, kind %u, rows %u\n",
                p->nb, lazy_nodes, n, rounds, why_small, why_lit, why_hash, why_kind, why_rows);
    free(st); free(bad); free(nint);
    return p->nb;
}
static void
koruby_pal_hole(FILE *const fp, const struct koruby_pal *const p, const uint32_t x)
{
    const int nl = (int)p->klen[x];
    const char *const k = p->t + p->kname[x];
    char pg[160];
    snprintf(pg, sizeof pg, "kind_%.*s_pg", nl, k);
    fprintf(fp, "    koruby_pa_build_nodes[%u] = korb_pa_hole(_ectx->vm, sizeof(struct NodeHead) + ", x);
    if (dlsym(RTLD_DEFAULT, pg))   /* @pg_variant: ALLOC's size follows the arena */
        fprintf(fp, "(korb_node_pg_room_p(_ectx->vm->node_arena) ? sizeof(struct %.*s_pg_struct) : sizeof(struct %.*s_struct))", nl, k, nl, k);
    else
        fprintf(fp, "sizeof(struct %.*s_struct)", nl, k);
    fprintf(fp, ", %dU);\n", p->bnum[p->own[x]]);
    if (p->by_id[x]->head.flags.no_inline) fprintf(fp, "    koruby_pa_build_nodes[%u]->head.flags.no_inline = 1;\n", x);
}
/* the outer builder: everything but the lazy bodies' nodes, their roots and rows as placeholders */
static void
koruby_pal_write_outer(FILE *const fp, const struct koruby_pal *const p)
{
    fwrite(p->t, 1, p->decl_end, fp);
    fprintf(fp, "\n");
    uint32_t parts = 0, k = 0;
    for (uint32_t x = 0; x < p->n; x++) {
        if (p->own[x] >= 0 && !p->pre[x]) continue;
        if (k == 0) fprintf(fp, "static void\nkoruby_pa_build_part%u(CTX *_ectx)\n{\n    (void)_ectx;\n", parts);
        if (p->pre[x]) koruby_pal_hole(fp, p, x);
        else {
            fwrite(p->t + p->beg[x], 1, p->end[x] - p->beg[x], fp);
            if (p->above[x]) fprintf(fp, "    koruby_pa_build_nodes[%u]->head.flags.pa_above = 1;\n", x);
        }
        if (++k == 1000) { fprintf(fp, "}\n\n"); parts++; k = 0; }
    }
    if (k) { fprintf(fp, "}\n\n"); parts++; }
    fprintf(fp, "NODE *\nkoruby_pa_build(CTX *_ectx)\n{\n    if (koruby_pa_build_nodes[%u]) return koruby_pa_build_nodes[%u];\n", p->syn, p->syn);
    for (uint32_t i = 0; i < parts; i++) fprintf(fp, "    koruby_pa_build_part%u(_ectx);\n", i);
    fprintf(fp, "    return koruby_pa_build_nodes[%u];\n}\n", p->syn);
}
/* the lazy bodies' builders (after the tables they read) and koruby_pa_body */
static void
koruby_pal_write_bodies(FILE *const fp, const struct koruby_pal *const p, const uint32_t *const sl_k, const uint32_t *const sl_line,
                        void (*const put_op)(FILE *, uint32_t, void *), void *const op_arg)
{
    uint32_t *const at = calloc((size_t)p->nb + 1, sizeof *at), *const ids = malloc(sizeof *ids * (p->n + 1));
    if (!at || !ids) abort();
    for (uint32_t x = 0; x < p->n; x++) if (p->own[x] >= 0) at[p->bnum[p->own[x]] + 1]++;
    for (uint32_t b = 0; b < p->nb; b++) at[b + 1] += at[b];
    uint32_t *const fill = malloc(sizeof *fill * (p->nb + 1));
    if (!fill) abort();
    memcpy(fill, at, sizeof *fill * (p->nb + 1));
    for (uint32_t x = 0; x < p->n; x++) if (p->own[x] >= 0) ids[fill[p->bnum[p->own[x]]]++] = x;
    for (uint32_t b = 0; b < p->nb; b++) {
        const int32_t r = (int32_t)p->broot[b];
        fprintf(fp, "static const uint32_t koruby_pa_b%u_ids[] = {", b);
        for (uint32_t i = at[b]; i < at[b + 1]; i++) fprintf(fp, "%s%uU,", (i - at[b]) % 16 ? " " : "\n  ", ids[i]);
        fprintf(fp, " 0 };\n");
        bool any_op = false;
        for (uint32_t j = 0; j < p->n_op; j++) {
            if (p->op_def[j] != r) continue;
            if (!any_op) fprintf(fp, "static const int koruby_pa_b%u_opt[] = {\n", b);
            any_op = true;
            put_op(fp, j, op_arg);
        }
        if (any_op) fprintf(fp, "  -1 };\n");
        uint32_t npre = 0;
        for (uint32_t i = at[b]; i < at[b + 1]; i++) npre += p->pre[ids[i]];
        fprintf(fp, "static void\nkoruby_pa_b%u(CTX *_ectx)\n{\n    node_dispatcher_func_t _d[%u];\n", b, npre);
        for (uint32_t i = at[b], j = 0; i < at[b + 1]; i++)
            if (p->pre[ids[i]]) fprintf(fp, "    _d[%u] = koruby_pa_build_nodes[%u]->head.dispatcher;\n", j++, ids[i]);
        for (uint32_t i = at[b]; i < at[b + 1]; i++) {
            const uint32_t x = ids[i];
            if (p->pre[x]) fprintf(fp, "    korb_pa_place(_ectx->vm->node_arena, koruby_pa_build_nodes[%u]);\n", x);
            fwrite(p->t + p->beg[x], 1, p->end[x] - p->beg[x], fp);
        }
        fprintf(fp, "    korb_pa_hash_ids(_ectx->vm, koruby_pa_build_nodes, koruby_pa_hv, koruby_pa_hok, koruby_pa_b%u_ids, %uU);\n", b, at[b + 1] - at[b]);
        for (uint32_t i = 0; i < p->n_sl; i++)
            if (p->sl_def[i] == r)
                fprintf(fp, "    korb_reg_srcloc(_ectx->vm, koruby_pa_build_nodes[%d], koruby_pa_fsym[%u], %uU);\n", p->sl_id[i], sl_k[i], sl_line[i]);
        if (any_op) fprintf(fp, "    koruby_pa_opt_rows(_ectx->vm, koruby_pa_b%u_opt);\n", b);
        for (uint32_t i = at[b], j = 0; i < at[b + 1]; i++)
            if (p->pre[ids[i]]) fprintf(fp, "    korb_pa_filled(_ectx->vm, koruby_pa_build_nodes[%u], _d[%u]);\n", ids[i], j++);
        fprintf(fp, "}\n");
    }
    fprintf(fp, "static void (*const koruby_pa_bfn[])(CTX *) = {");
    for (uint32_t b = 0; b < p->nb; b++) fprintf(fp, "%skoruby_pa_b%u,", b % 8 ? " " : "\n  ", b);
    fprintf(fp, " NULL };\nvoid koruby_pa_body(CTX *c, uint32_t b) { koruby_pa_bfn[b](c); }\nconst uint32_t koruby_pa_nbodies = %uU;\n", p->nb);
    free(at); free(ids); free(fill);
}
static void
koruby_pal_free(struct koruby_pal *const p)
{
    free(p->beg); free(p->end); free(p->kb); free(p->kn); free(p->kv); free(p->kname); free(p->klen);
    free(p->lit); free(p->row); free(p->cand); free(p->pre); free(p->outer); free(p->above); free(p->sts);
    free(p->own); free(p->cnt); free(p->stamp); free(p->bnum); free(p->broot);
}
/* an optent row: body, blk, kw, kwd, dm, es_n, es ids..., res ids (KORB_REST_ENTRIES, -2 = none) */
static void
koruby_pa_put_optent(FILE *const fp, const struct korb_optent *const o, uint32_t *const missing)
{
    fprintf(fp, "  %d, %d, %d, %d, %d, %d,", koruby_pa_id(o->body, missing), koruby_pa_id(o->blk, missing),
            koruby_pa_id(o->kw, missing), koruby_pa_id(o->kwd, missing), koruby_pa_id(o->dm, missing), o->es ? (int)o->es_n : -1);
    for (uint32_t k = 0; o->es && k < o->es_n; k++) fprintf(fp, " %d,", koruby_pa_id(o->es[k], missing));
    for (uint32_t k = 0; k < KORB_REST_ENTRIES; k++) fprintf(fp, " %d,", o->res ? koruby_pa_id(o->res[k], missing) : -2);
    fprintf(fp, "\n");
}
struct koruby_pa_ops { const struct korb_optent **v; uint32_t *missing; };
static void koruby_pa_put_op(FILE *const fp, const uint32_t j, void *const a) { const struct koruby_pa_ops *const o = a; koruby_pa_put_optent(fp, o->v[j], o->missing); }
static void
koruby_pa_op_id(uint32_t **const v, uint32_t *const n, uint32_t *const cap, const struct Node *const x)
{
    const int id = koruby_emit_id_of(x);
    if (id < 0) return;
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 256; *v = realloc(*v, sizeof **v * *cap); if (!*v) abort(); }
    (*v)[(*n)++] = (uint32_t)id;
}
static int
koruby_emit_prelude_ast(CTX *c, const char *path, NODE *root, uint32_t locals, uint64_t digest, size_t len,
                        uint32_t sym0, uint32_t repo0, uint32_t sl0)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t sym1 = vm->sym_cnt, repo1 = code_repo_count(), sl1 = vm->srcloc_cnt;
    NODE *syn = root;                                 /* one DAG: the tree and every body registered outside it */
    for (uint32_t i = repo0; i < repo1; i++) syn = ALLOC_node_seq(vm->node_arena, code_repo_body_at(i), syn);
    FILE *const fp = fopen(path, "w");
    if (!fp) { perror(path); return 1; }
    for (uint32_t i = KORB_ENC_OTHER_MIN; i < KORB_STR_ENC_MAX; i++)
        if (vm->str_enc_names[i] != 0) {   /* the builder would bake a run-order index */
            fprintf(stderr, "koruby: --emit-prelude-ast: the prelude's parse registered encoding %s\n", korb_enc_name_of(vm, i));
            fclose(fp);
            return 1;
        }
    koruby_emit_set_vm(vm);
    koruby_emit_symk_begin(sym0, sym1);
    char *bt = NULL;
    size_t bl = 0;
    FILE *const bf = open_memstream(&bt, &bl);
    if (!bf) abort();
    astro_hash_memo_begin();   /* the emitter hashes every node: unmemoized it re-walks each subtree */
    astro_emit_ast_c_program_params(bf, syn, "koruby_pa_build", "node.h", "CTX *_ectx");
    astro_hash_memo_end();
    fclose(bf);
    struct koruby_hash_rows hr = { NULL, NULL, 0 };
    koruby_hash_rows_make(&hr);
    uint32_t missing = 0;
    /* a srcloc's file goes by name: the symbol ids below the prelude's parse differ between the bake and a run */
    uint32_t files[16], nfiles = 0;
    uint32_t *const sl_k = calloc((size_t)(sl1 - sl0) + 1, sizeof *sl_k), *const sl_line = calloc((size_t)(sl1 - sl0) + 1, sizeof *sl_line);
    int32_t *const sl_id = calloc((size_t)(sl1 - sl0) + 1, sizeof *sl_id);
    if (!sl_k || !sl_line || !sl_id) abort();
    for (uint32_t i = sl0; i < sl1; i++) {
        const uint32_t fs = vm->srclocs[i].file_sym;
        uint32_t k = 0;
        while (k < nfiles && files[k] != fs) k++;
        if (k == nfiles) {
            if (nfiles == sizeof files / sizeof files[0]) { fprintf(stderr, "koruby: too many prelude source files\n"); fclose(fp); return 1; }
            files[nfiles++] = fs;
        }
        sl_k[i - sl0] = k; sl_line[i - sl0] = vm->srclocs[i].line; sl_id[i - sl0] = koruby_pa_id(vm->srclocs[i].node, &missing);
    }
    const struct korb_optent **const ops = calloc((size_t)vm->optent_cap + 1, sizeof *ops);
    uint32_t *const op_at = calloc((size_t)vm->optent_cap + 2, sizeof *op_at), *op_ids = NULL, op_n = 0, op_cap = 0, nops = 0;
    if (!ops || !op_at) abort();
    for (uint32_t i = 0; i < vm->optent_cap; i++) {
        const struct korb_optent *const o = &vm->optent_tab[i];
        if (o->body == NULL || koruby_emit_id_of(o->body) < 0) continue;
        ops[nops] = o;
        op_at[nops] = op_n;
        const struct Node *const one[] = { o->body, o->blk, o->kw, o->kwd, o->dm };
        for (uint32_t k = 0; k < 5; k++) koruby_pa_op_id(&op_ids, &op_n, &op_cap, one[k]);
        for (uint32_t k = 0; o->es && k < o->es_n; k++) koruby_pa_op_id(&op_ids, &op_n, &op_cap, o->es[k]);
        for (uint32_t k = 0; o->res && k < KORB_REST_ENTRIES; k++) koruby_pa_op_id(&op_ids, &op_n, &op_cap, o->res[k]);
        nops++;
    }
    op_at[nops] = op_n;
    /* the cut by method body (koruby_pal_plan) */
    struct koruby_pal pl;
    memset(&pl, 0, sizeof pl);
    uint32_t nb = 0;
    if (koruby_pal_parse(&pl, bt, bl)) {
        NODE **const by_id = calloc(pl.n, sizeof *by_id);
        if (!by_id) abort();
        koruby_emit_ids_each(koruby_pal_by_id, &(struct koruby_pal_ids){ by_id, pl.n });
        pl.by_id = by_id;
        pl.hok = hr.ok;
        pl.syn = (uint32_t)koruby_emit_id_of(syn);
        for (uint32_t i = repo0; i < repo1; i++) { const int id = koruby_emit_id_of(code_repo_body_at(i)); if (id >= 0) pl.row[id] = 1; }
        for (uint32_t x = 0; x < pl.n; x++) {
            const NODE *const d = by_id[x];
            const NODE *const b = d == NULL ? NULL : d->head.kind == &kind_node_def ? d->u.node_def.body :
                                  d->head.kind == &kind_node_singleton_def ? d->u.node_singleton_def.body : NULL;
            const int id = b ? koruby_emit_id_of(b) : -1;
            if (id >= 0) pl.cand[id] = 1;
        }
        pl.n_sl = sl1 - sl0; pl.sl_id = sl_id; pl.sl_def = calloc((size_t)pl.n_sl + 1, sizeof *pl.sl_def);
        pl.n_op = nops; pl.op_at = op_at; pl.op_ids = op_ids; pl.op_def = calloc((size_t)nops + 1, sizeof *pl.op_def);
        if (!pl.sl_def || !pl.op_def) abort();
        for (uint32_t x = 0; x < pl.n; x++) if (by_id[x] == NULL) { pl.n = 0; break; }
        nb = pl.n ? koruby_pal_plan(&pl, getenv("KORUBY_PRELUDE_LAZY_VERBOSE") != NULL) : 0;
        const int rid = koruby_emit_id_of(root);
        if (nb && rid >= 0 && pl.above[rid]) { fprintf(stderr, "koruby: --emit-prelude-ast: the prelude's top reaches a lazy body: none lazy\n"); nb = 0; }
        free(by_id);
    }
    if (nb) koruby_pal_write_outer(fp, &pl);
    else fwrite(bt, 1, bl, fp);
    koruby_hash_rows_write(fp, "koruby_pa", &hr);
    fprintf(fp, "void\nkoruby_pa_hashes(CTX *c)\n{\n    koruby_pa_hash_apply_tbl(c->vm, koruby_pa_build_nodes, sizeof koruby_pa_build_nodes / sizeof koruby_pa_build_nodes[0], koruby_pa_hv, koruby_pa_hok);\n}\n");
    const uint32_t *xs;
    const uint32_t nx = koruby_emit_symk_end(&xs);
    fprintf(fp, "\nconst uint64_t koruby_pa_digest = 0x%llxULL;\n", (unsigned long long)digest);
    uint64_t sg = koruby_pa_stat_sig();   /* stat first, then the text again: an edit during the emit leaves 0 (never matches) */
    { size_t l2 = 0; char *const s2 = load_prelude_source(&l2); if (!s2 || l2 != len || koruby_pa_digest(s2, l2) != digest) sg = 0; free(s2); }
    fprintf(fp, "const uint64_t koruby_pa_stat = 0x%llxULL, koruby_pa_len = %lluULL;\n",
            (unsigned long long)sg, (unsigned long long)len);
    fprintf(fp, "const uint64_t koruby_pa_exe = %lluULL;\n", (unsigned long long)exe_mtime());
    fprintf(fp, "const uint32_t koruby_pa_locals = %uU, koruby_pa_sym0 = %uU, koruby_pa_sym1 = %uU;\n", locals, sym0, sym1);
    fprintf(fp, "NODE *koruby_pa_root(void) { return koruby_pa_build_nodes[%d]; }\n", koruby_pa_id(root, &missing));
    fprintf(fp, "static const struct koruby_ra_sym koruby_pa_symtab[] = {\n");
    for (uint32_t id = sym0; id < sym1; id++) koruby_ra_put_sym(fp, vm, id);
    fprintf(fp, "  { 0, 0, 0, 0 } };\nstatic const struct koruby_ra_sym koruby_pa_xsyms[] = {\n");
    for (uint32_t i = 0; i < nx; i++) koruby_ra_put_sym(fp, vm, xs[i]);
    fprintf(fp, "  { 0, 0, 0, 0 } };\n");
    fprintf(fp, "static const struct { const char *name; int id; unsigned char skip; } koruby_pa_repo[] = {\n");
    for (uint32_t i = repo0; i < repo1; i++) {
        const char *const nm = code_repo_name_at(i);
        fprintf(fp, "  { ");
        if (nm) koruby_emit_cstr_len(fp, nm, (uint32_t)strlen(nm)); else fprintf(fp, "0");
        fprintf(fp, ", %d, %d },\n", koruby_pa_id(code_repo_body_at(i), &missing), code_repo_skip_specialize_at(i) ? 1 : 0);
    }
    fprintf(fp, "  { 0, -1, 0 } };\n");
    fprintf(fp, "static const struct { int id; uint32_t file, line; } koruby_pa_srcloc[] = {\n");
    for (uint32_t i = 0; i < sl1 - sl0; i++)
        if (!nb || pl.sl_def[i] < 0) fprintf(fp, "  { %d, %uU, %uU },\n", sl_id[i], sl_k[i], sl_line[i]);
    fprintf(fp, "  { -1, 0, 0 } };\n");
    fprintf(fp, "static const struct { const char *s; uint32_t n; uint8_t enc; } koruby_pa_files[] = {\n");
    for (uint32_t k = 0; k < nfiles; k++) {
        fprintf(fp, "  { ");
        koruby_emit_cstr_len(fp, vm->sym_names[files[k]], vm->sym_lens[files[k]]);
        fprintf(fp, ", %uU, %u },\n", vm->sym_lens[files[k]], (unsigned)vm->sym_encs[files[k]]);
    }
    fprintf(fp, "  { 0, 0, 0 } };\nstatic uint32_t koruby_pa_fsym[16];\n");
    fprintf(fp, "static const uint32_t koruby_pa_lits[] = {");
    for (uint32_t i = 0; vm->lit_hs && i <= vm->lit_hs_mask; i++) if (vm->lit_hs[i]) fprintf(fp, " %uU,", vm->lit_hs[i]);
    fprintf(fp, " 0 };\n");
    fprintf(fp, "static const int koruby_pa_optent[] = {\n");
    for (uint32_t j = 0; j < nops; j++) if (!nb || pl.op_def[j] < 0) koruby_pa_put_optent(fp, ops[j], &missing);
    fprintf(fp, "  -1 };\n");
    fprintf(fp, "static void\nkoruby_pa_opt_rows(struct korb_vm *const vm, const int *o)\n{\n    NODE **const n = koruby_pa_build_nodes;\n"
                "    while (o[0] >= 0) {\n"
                "        const int es_n = o[5];\n"
                "        struct Node **es = NULL, **res = NULL;\n"
                "        if (es_n >= 0) { es = calloc((size_t)es_n + 1, sizeof *es); if (!es) abort(); for (int k = 0; k < es_n; k++) es[k] = n[o[6 + k]]; }\n"
                "        const int *const ro = o + 6 + (es_n > 0 ? es_n : 0);\n"
                "        if (ro[0] != -2) { res = calloc(%uU, sizeof *res); if (!res) abort(); for (int k = 0; k < %d; k++) res[k] = ro[k] >= 0 ? n[ro[k]] : NULL; }\n"
                "        korb_optent_restore(vm, n[o[0]], es, es_n > 0 ? (uint32_t)es_n : 0, o[1] >= 0 ? n[o[1]] : NULL, o[2] >= 0 ? n[o[2]] : NULL,\n"
                "                            o[3] >= 0 ? n[o[3]] : NULL, o[4] >= 0 ? n[o[4]] : NULL, res);\n"
                "        o = ro + %d;\n    }\n}\n",
            KORB_REST_ENTRIES, (int)KORB_REST_ENTRIES, (int)KORB_REST_ENTRIES);
    fprintf(fp, "void\nkoruby_pa_syms(CTX *c)\n{\n"
                "    uint32_t *const ids = malloc(sizeof(uint32_t) * %uU);\n    if (!ids) abort();\n"
                "    korb_intern_rows(c->vm, koruby_pa_symtab, ids);\n    korb_intern_rows(c->vm, koruby_pa_xsyms, ids + %uU);\n"
                "    c->vm->emb_ids = ids;\n}\n", sym1 - sym0 + nx + 1, sym1 - sym0);
    fprintf(fp, "void\nkoruby_pa_replay(CTX *c)\n{\n    NODE **const n = koruby_pa_build_nodes;\n    struct korb_vm *const vm = c->vm;\n"
                "    for (uint32_t i = 0; koruby_pa_repo[i].id >= 0; i++) code_repo_append(koruby_pa_repo[i].name, n[koruby_pa_repo[i].id], koruby_pa_repo[i].skip);\n"
                "    for (uint32_t k = 0; koruby_pa_files[k].s; k++) koruby_pa_fsym[k] = korb_intern_enc(vm, koruby_pa_files[k].s, koruby_pa_files[k].n, koruby_pa_files[k].enc);\n"
                "    for (uint32_t i = 0; koruby_pa_srcloc[i].id >= 0; i++) korb_reg_srcloc(vm, n[koruby_pa_srcloc[i].id], koruby_pa_fsym[koruby_pa_srcloc[i].file], koruby_pa_srcloc[i].line);\n"
                "    for (uint32_t i = 0; koruby_pa_lits[i]; i++) korb_lit_note_hash(vm, koruby_pa_lits[i]);\n"
                "    koruby_pa_opt_rows(vm, koruby_pa_optent);\n");
    if (vm->lambda_lit_any) fprintf(fp, "    vm->lambda_lit_any = true;\n");
    fprintf(fp, "}\n");
    if (nb) {
        struct koruby_pa_ops oa = { ops, &missing };
        koruby_pal_write_bodies(fp, &pl, sl_k, sl_line, koruby_pa_put_op, &oa);
    }
    else fprintf(fp, "void koruby_pa_body(CTX *c, uint32_t b) { (void)c; (void)b; }\nconst uint32_t koruby_pa_nbodies = 0;\n");
    fclose(fp);
    free(bt); free(hr.hv); free(hr.ok); free(sl_k); free(sl_line); free(sl_id); free(ops); free(op_at); free(op_ids);
    free(pl.sl_def); free(pl.op_def);
    koruby_pal_free(&pl);
    if (missing) { fprintf(stderr, "koruby: --emit-prelude-ast: %u noted nodes are not in the builder\n", missing); return 1; }
    return 0;
}
/* The prelude from prelude_ast.so: true when it was made from the prelude by this binary and has run (*ast, *locals set).
 * The files are read (*src, *len) only when their stat differs from the build's; then their digest decides. */
static bool
koruby_pa_load(CTX *c, char **const src, size_t *const len, NODE **ast, uint32_t *locals)
{
    const char *const e = getenv("KORUBY_PRELUDE_AST");
    if (e && strcmp(e, "0") == 0) return false;
    void *const h = dlopen(KORUBY_SRC_DIR "/prelude_ast.so", RTLD_NOW | RTLD_LOCAL);
    if (h == NULL) return false;
    const uint64_t *const dg = dlsym(h, "koruby_pa_digest"), *const ex = dlsym(h, "koruby_pa_exe");
    const uint64_t *const sg = dlsym(h, "koruby_pa_stat"), *const pl = dlsym(h, "koruby_pa_len");
    const uint32_t *const lc = dlsym(h, "koruby_pa_locals");
    void (*const syms)(CTX *) = (void (*)(CTX *))dlsym(h, "koruby_pa_syms");
    void (*const replay)(CTX *) = (void (*)(CTX *))dlsym(h, "koruby_pa_replay");
    NODE *(*const build)(CTX *) = (NODE *(*)(CTX *))dlsym(h, "koruby_pa_build");
    NODE *(*const rootf)(void) = (NODE *(*)(void))dlsym(h, "koruby_pa_root");
    void (*const hashes)(CTX *) = (void (*)(CTX *))dlsym(h, "koruby_pa_hashes");
    if (!dg || !ex || !sg || !pl || !lc || !syms || !replay || !build || !rootf || !hashes || *ex != exe_mtime()) {
        dlclose(h);
        return false;
    }
    if (*sg == koruby_pa_stat_sig()) *len = (size_t)*pl;
    else {
        if (*src == NULL) *src = load_prelude_source(len);
        if (*dg != koruby_pa_digest(*src, *len)) { dlclose(h); return false; }
    }
    void (*const body)(CTX *, uint32_t) = (void (*)(CTX *, uint32_t))dlsym(h, "koruby_pa_body");
    const uint32_t *const nb = dlsym(h, "koruby_pa_nbodies");
    struct korb_vm *const vm = c->vm;
    struct korb_node_unit *const prev = korb_node_unit_begin(vm->node_arena, false, *len);
    syms(c);                                          /* the parse's names in its order (ids may start elsewhere: see above) */
    build(c);
    replay(c);
    if (body && nb && *nb) {                          /* the bodies wait for their first use (korb_pa_build) */
        vm->pa_body = body;
        vm->pa_nbodies = *nb;
        vm->pa_built = calloc(*nb, 1);
        if (!vm->pa_built) abort();
        vm->pa_ids = vm->emb_ids;
        vm->pa_in = rootf();
        const char *const lz = getenv("KORUBY_PRELUDE_LAZY");
        if ((lz && strcmp(lz, "0") == 0) || (OPTION.prof_run && OPTION.plain) || OPTION.baking)
            korb_pa_build_all(vm);                    /* a collecting run installs P over them; a bake reads them all */
    } else free((void *)vm->emb_ids);
    vm->emb_ids = NULL;
    c->vm->pa_hash_apply = hashes;                    /* once P is known (koruby_pa_hash_now) */
    c->parsed_unit = korb_node_unit_parsed(c->vm->node_arena);
    korb_node_unit_end(c->vm->node_arena, prev);
    *ast = rootf();
    *locals = *lc;
    if (e && strcmp(e, "v") == 0) fprintf(stderr, "koruby: prelude_ast.so: built, %u lazy bodies\n", vm->pa_nbodies);
    return true;                                      /* never closed: the code repo rows name its strings */
}

/* ------------------------------------------------------------------ req_ast.so
 * The same for the .rb files require / load reads (rubygems at startup, req_ast.list's features).  KORUBY_REQ_AST_EMIT=dir
 * writes a builder per file read (ra_<k>.c) and their index; make compiles them into req_ast.so; koruby_ra_load runs a
 * file's builder in place of its parse when path, size, content and binary match.  KORUBY_REQ_AST=0: always parse.
 * A check: emit from a parsing run and from a building run, then diff the two dirs. */
void koruby_emit_ids_reset(void);
struct koruby_ra_emit { char *dir; uint32_t n; NODE **dms; uint32_t dm_n, dm_cap; uint32_t *lits, lit_n, lit_cap, *ubs, ub_n, ub_cap, *encs, enc_n, enc_cap; };
struct koruby_ra_snap { uint32_t sym0, repo0, sl0, sr0; size_t warn0; };

static void
koruby_ra_open(struct korb_vm *const vm)
{
    vm->ra_tried = true;
    const char *const em = getenv("KORUBY_REQ_AST_EMIT");
    if (em && *em && !OPTION.baking && !OPTION.preload_bake && !OPTION.aot_compile && !OPTION.pg_compile) {   /* a bake's parse differs */
        struct koruby_ra_emit *const e = calloc(1, sizeof *e);
        if (!e || !(e->dir = strdup(em))) abort();
        vm->ra_emit = e;
    }
    const char *const off = getenv("KORUBY_REQ_AST");
    if (off && strcmp(off, "0") == 0) return;
    vm->ra_verbose = off && strcmp(off, "v") == 0;   /* each file: built, or why parsed */
    void *const h = dlopen(KORUBY_SRC_DIR "/req_ast.so", RTLD_NOW | RTLD_LOCAL);
    if (h == NULL) return;
    const uint64_t *const ex = dlsym(h, "koruby_ra_exe");
    const struct koruby_ra_file *const *const files = dlsym(h, "koruby_ra_files");
    if (!ex || !files || *ex != exe_mtime()) { dlclose(h); return; }
    vm->ra_files = files;                             /* never closed: the code repo rows name its strings */
}
/* every mark the file's parse (or a replay) sets, set before or not: a run that reads the files in another order needs them all */
static void
koruby_ra_note_u32(uint32_t **const v, uint32_t *const n, uint32_t *const cap, const uint32_t x)
{
    if (*n == *cap && !(*v = realloc(*v, (*cap = *cap ? 2 * *cap : 64) * sizeof **v))) abort();
    (*v)[(*n)++] = x;
}
void
koruby_ra_note_lit(struct korb_vm *const vm, const uint32_t h)
{
    struct koruby_ra_emit *const e = vm->ra_emit;
    koruby_ra_note_u32(&e->lits, &e->lit_n, &e->lit_cap, h);
}
void
koruby_ra_note_ub(struct korb_vm *const vm, const uint32_t mid)
{
    struct koruby_ra_emit *const e = vm->ra_emit;
    koruby_ra_note_u32(&e->ubs, &e->ub_n, &e->ub_cap, mid);
}
void
koruby_ra_note_enc(struct korb_vm *const vm, const uint32_t idx)
{
    struct koruby_ra_emit *const e = vm->ra_emit;
    koruby_ra_note_u32(&e->encs, &e->enc_n, &e->enc_cap, idx);
}
void
koruby_ra_note_dm(struct korb_vm *const vm, NODE *const entry)
{
    struct koruby_ra_emit *const e = vm->ra_emit;
    if (e->dm_n == e->dm_cap) {
        e->dm_cap = e->dm_cap ? 2 * e->dm_cap : 16;
        if (!(e->dms = realloc(e->dms, e->dm_cap * sizeof *e->dms))) abort();
    }
    e->dms[e->dm_n++] = entry;
}
/* the parse's side tables, in the order koruby_parse_source notes them */
static NODE *
koruby_ra_run(CTX *const c, const struct koruby_ra_file *const f, const char *const fname, const char *const src, const size_t len)
{
    struct korb_vm *const vm = c->vm;
    memset(f->nodes, 0, f->n_nodes * sizeof *f->nodes);   /* a file loaded again gets nodes of its own, as a parse */
    struct korb_node_unit *const prev = korb_node_unit_begin(vm->node_arena, false, len);
    uint32_t ns = 0, nx = 0;
    while (f->syms[ns].s) ns++;
    while (f->xsyms[nx].s) nx++;
    uint32_t *const ids = malloc(sizeof(uint32_t) * (ns + nx + 1));
    if (!ids) abort();
    korb_intern_rows(vm, f->syms, ids);               /* the parse's new names in its order, then the older ones it uses */
    korb_intern_rows(vm, f->xsyms, ids + ns);
    if (f->warns_len) {
        char *const nb = realloc(vm->parse_warns, vm->parse_warns_len + f->warns_len);
        if (!nb) abort();
        memcpy(nb + vm->parse_warns_len, f->warns, f->warns_len);
        vm->parse_warns = nb;
        vm->parse_warns_len += f->warns_len;
    }
    vm->parse_inst_eval = false;
    korb_note_source(vm, fname, src, len, 1, false);
    vm->emb_ids = ids;
    f->build(c);
    vm->emb_ids = NULL;
    free(ids);
    NODE **const n = f->nodes;
    koruby_parse_replay_toplevel(c, fname, f->tl_names, f->n_tl);
    for (const struct koruby_ra_repo *r = f->repo; r->id >= 0; r++) code_repo_append(r->name, n[r->id], r->skip);
    uint32_t fsym[16], nf = 0;
    for (const struct koruby_ra_sym *s = f->files; s->s && nf < 16; s++) fsym[nf++] = korb_intern_enc(vm, s->s, s->n, s->enc);
    for (const struct koruby_ra_srcloc *l = f->srclocs; l->id >= 0; l++) korb_reg_srcloc(vm, n[l->id], fsym[l->file], l->line);
    for (const struct koruby_ra_range *r = f->ranges; r->id >= 0; r++) korb_reg_srcrange(vm, n[r->id], r->start_col, r->end_line, r->end_col);
    const uint32_t tfile = korb_intern(vm, fname, (uint32_t)strlen(fname));
    for (const struct koruby_ra_trace *t = f->traces; t->id >= 0; t++) {
        struct korb_trace_rec *const r = korb_trace_rec_new(vm, n[t->id], t->kind);
        r->line = t->line; r->body_line = t->body_line; r->end_line = t->end_line; r->id_off = t->id_off; r->file = tfile;
    }
    for (const uint32_t *l = f->lits; *l; l++) korb_lit_note_hash(vm, *l);
    for (const int *o = f->optent; o[0] >= 0; ) {
        const int es_n = o[5];
        struct Node **es = NULL, **res = NULL;
        if (es_n >= 0) { es = calloc((size_t)es_n + 1, sizeof *es); if (!es) abort(); for (int k = 0; k < es_n; k++) es[k] = n[o[6 + k]]; }
        const int *const ro = o + 6 + (es_n > 0 ? es_n : 0);
        if (ro[0] != -2) {
            res = calloc(KORB_REST_ENTRIES, sizeof *res);
            if (!res) abort();
            for (int k = 0; k < (int)KORB_REST_ENTRIES; k++) res[k] = ro[k] >= 0 ? n[ro[k]] : NULL;
        }
        korb_optent_restore(vm, n[o[0]], es, es_n > 0 ? (uint32_t)es_n : 0, o[1] >= 0 ? n[o[1]] : NULL, o[2] >= 0 ? n[o[2]] : NULL,
                            o[3] >= 0 ? n[o[3]] : NULL, o[4] >= 0 ? n[o[4]] : NULL, res);
        o = ro + KORB_REST_ENTRIES;
    }
    for (const struct koruby_ra_lead *l = f->leads; l->id >= 0; l++) koruby_parse_replay_lead(vm, n[l->id], l->fs);
    for (const int *d = f->dms; *d >= 0; d++) {
        if (OPTION.prof_run) korb_dm_bref_of(vm, n[*d], false);   /* kp_dm_entries */
        if (UNLIKELY(vm->ra_emit != NULL)) koruby_ra_note_dm(vm, n[*d]);
    }
    for (const struct koruby_ra_sym *s = f->ub_names; s->s; s++) korb_ub_mid_used_note(vm, korb_intern_enc(vm, s->s, s->n, s->enc));
    if (f->lambda_any) vm->lambda_lit_any = true;
    if (f->thread_any) vm->thread_body_any = true;
    c->parsed_unit = korb_node_unit_parsed(vm->node_arena);
    korb_node_unit_end(vm->node_arena, prev);
    koruby_toplevel_locals_cnt = f->locals;
    vm->ra_built = f;                                 /* its hashes after korb_lit_fill (koruby_ra_end) */
    return n[f->root];
}
NODE *
koruby_ra_load(CTX *const c, const char *const src, const size_t len, const char *const fname)
{
    struct korb_vm *const vm = c->vm;
    if (!vm->ra_tried) koruby_ra_open(vm);
    if (vm->ra_files == NULL) return NULL;
    /* what makes a parse differ from the bake's: these parse as they always did */
    if (OPTION.baking || OPTION.frozen_literals || OPTION.fsl_off || OPTION.debug_fsl || vm->parse_debug_fsl || vm->cov_state ||
        vm->trace_swapped || vm->load_fname_enc || vm->parse_inst_eval) {
        if (vm->ra_verbose) fprintf(stderr, "koruby: req_ast: parsed (options) %s\n", fname);
        return NULL;
    }
    for (const struct koruby_ra_file *const *p = vm->ra_files; *p; p++) {
        const struct koruby_ra_file *const f = *p;
        if (f->size != len || strcmp(f->path, fname) != 0) continue;
        if (f->digest != koruby_pa_digest(src, len)) {
            if (vm->ra_verbose) fprintf(stderr, "koruby: req_ast: parsed (changed) %s\n", fname);
            return NULL;
        }
        for (const struct koruby_ra_enc *en = f->encs; en->name; en++)   /* registers it, as the parse would */
            if (korb_enc_index_pub(vm, en->name) != en->idx) {
                if (vm->ra_verbose) fprintf(stderr, "koruby: req_ast: parsed (encoding %s) %s\n", en->name, fname);
                return NULL;
            }
        if (vm->ra_verbose) fprintf(stderr, "koruby: req_ast: built %s\n", fname);
        return koruby_ra_run(c, f, fname, src, len);
    }
    if (vm->ra_verbose) fprintf(stderr, "koruby: req_ast: parsed (no builder of this path and size) %s\n", fname);
    return NULL;
}

static void
koruby_ra_put_sym(FILE *const fp, const struct korb_vm *const vm, const uint32_t id)
{
    fprintf(fp, "  { ");
    koruby_emit_cstr_len(fp, vm->sym_names[id], vm->sym_lens[id]);
    fprintf(fp, ", %uU, %u, %uU },\n", vm->sym_lens[id], (unsigned)vm->sym_encs[id], korb_sym_name_hash(vm->sym_names[id], vm->sym_lens[id]));
}
/* rows by node id: the side tables are hashed by node address, which differs between runs (the check diffs them) */
struct koruby_ra_row { int id; uint32_t v; };
struct koruby_ra_rows { struct koruby_ra_row *r; uint32_t n, cap; };
static void
koruby_ra_row_add(struct koruby_ra_rows *const rs, const int id, const uint32_t v)
{
    if (rs->n == rs->cap && !(rs->r = realloc(rs->r, (rs->cap = rs->cap ? 2 * rs->cap : 64) * sizeof *rs->r))) abort();
    rs->r[rs->n++] = (struct koruby_ra_row){ id, v };
}
static int
koruby_ra_row_cmp(const void *const a, const void *const b)
{
    const struct koruby_ra_row *const x = a, *const y = b;
    return x->id != y->id ? (x->id < y->id ? -1 : 1) : (x->v < y->v ? -1 : x->v > y->v);
}
static void
koruby_ra_put_lead(NODE *const root, const uint32_t fs, void *const a)
{
    const int id = koruby_emit_id_of(root);
    if (id >= 0) koruby_ra_row_add(a, id, fs);
}
static void
koruby_ra_flags(const struct Node *const n, const int id, void *const a)
{
    (void)id;
    bool *const any = a;
    if (n->head.flags.lambda_lit) any[0] = true;
    if (n->head.flags.thread_body) any[1] = true;
}
static int
koruby_ra_u32_cmp(const void *const a, const void *const b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}
/* sorted, without repeats: n after */
static uint32_t
koruby_ra_u32_uniq(uint32_t *const v, const uint32_t n)
{
    if (n == 0) return 0;
    qsort(v, n, sizeof *v, koruby_ra_u32_cmp);
    uint32_t w = 1;
    for (uint32_t i = 1; i < n; i++) if (v[i] != v[w - 1]) v[w++] = v[i];
    return w;
}
static void
koruby_ra_index(const struct koruby_ra_emit *const e)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/ra_index.c", e->dir);
    FILE *const fp = fopen(path, "w");
    if (!fp) { perror(path); return; }
    fprintf(fp, "#include \"node.h\"\n");
    for (uint32_t k = 0; k < e->n; k++) fprintf(fp, "extern const struct koruby_ra_file koruby_ra%u;\n", k);
    fprintf(fp, "const struct koruby_ra_file *const koruby_ra_files[] = {");
    for (uint32_t k = 0; k < e->n; k++) fprintf(fp, " &koruby_ra%u,", k);
    fprintf(fp, " NULL };\nconst uint64_t koruby_ra_exe = %lluULL;\n", (unsigned long long)exe_mtime());
    fclose(fp);
}
/* one file's builder and side tables (the parse's, or a replay's for the check) */
static void
koruby_ra_emit_file(CTX *const c, struct koruby_ra_emit *const e, const struct koruby_ra_snap *const s, NODE *const ast,
                    const char *const fname, const char *const src, const size_t len)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t sym1 = vm->sym_cnt, repo1 = code_repo_count(), sl1 = vm->srcloc_cnt, sr1 = vm->srcrange_cnt;
    NODE *syn = ast;                                  /* one DAG, as the prelude's */
    for (uint32_t i = s->repo0; i < repo1; i++) syn = ALLOC_node_seq(vm->node_arena, code_repo_body_at(i), syn);
    char path[4096], pre[32];
    snprintf(path, sizeof path, "%s/ra_%u.c", e->dir, e->n);
    snprintf(pre, sizeof pre, "koruby_ra%u", e->n);
    FILE *const fp = fopen(path, "w");
    if (!fp) { perror(path); return; }
    koruby_emit_set_vm(vm);
    koruby_emit_ids_reset();
    koruby_emit_symk_begin(s->sym0, sym1);
    astro_hash_memo_begin();
    char fn[64];
    snprintf(fn, sizeof fn, "%s_build", pre);
    astro_emit_ast_c_program_params(fp, syn, fn, "node.h", "CTX *_ectx");
    const node_hash_t root_hash = HASH(ast);
    astro_hash_memo_end();
    koruby_emit_hashes(fp, pre);
    const uint32_t *xs;
    const uint32_t nx = koruby_emit_symk_end(&xs);
    uint32_t missing = 0;
    fprintf(fp, "\nstatic const struct koruby_ra_sym %s_syms[] = {\n", pre);
    for (uint32_t id = s->sym0; id < sym1; id++) koruby_ra_put_sym(fp, vm, id);
    fprintf(fp, "  { 0, 0, 0 } };\nstatic const struct koruby_ra_sym %s_xsyms[] = {\n", pre);
    for (uint32_t i = 0; i < nx; i++) koruby_ra_put_sym(fp, vm, xs[i]);
    fprintf(fp, "  { 0, 0, 0 } };\nstatic const struct koruby_ra_repo %s_repo[] = {\n", pre);
    for (uint32_t i = s->repo0; i < repo1; i++) {
        const char *const nm = code_repo_name_at(i);
        fprintf(fp, "  { ");
        if (nm) koruby_emit_cstr_len(fp, nm, (uint32_t)strlen(nm)); else fprintf(fp, "0");
        fprintf(fp, ", %d, %d },\n", koruby_pa_id(code_repo_body_at(i), &missing), code_repo_skip_specialize_at(i) ? 1 : 0);
    }
    uint32_t files[16], nfiles = 0;
    fprintf(fp, "  { 0, -1, 0 } };\nstatic const struct koruby_ra_srcloc %s_srclocs[] = {\n", pre);
    for (uint32_t i = s->sl0; i < sl1; i++) {
        const uint32_t fs = vm->srclocs[i].file_sym;
        uint32_t k = 0;
        while (k < nfiles && files[k] != fs) k++;
        if (k == nfiles) {
            if (nfiles == 16) { fprintf(stderr, "koruby: req_ast: %s: too many source files\n", fname); missing++; break; }
            files[nfiles++] = fs;
        }
        fprintf(fp, "  { %d, %uU, %uU },\n", koruby_pa_id(vm->srclocs[i].node, &missing), k, vm->srclocs[i].line);
    }
    fprintf(fp, "  { -1, 0, 0 } };\nstatic const struct koruby_ra_sym %s_files[] = {\n", pre);
    for (uint32_t k = 0; k < nfiles; k++) koruby_ra_put_sym(fp, vm, files[k]);
    fprintf(fp, "  { 0, 0, 0 } };\nstatic const struct koruby_ra_range %s_ranges[] = {\n", pre);
    for (uint32_t i = s->sr0; i < sr1; i++)
        fprintf(fp, "  { %d, %uU, %uU, %uU },\n", koruby_pa_id(vm->srcranges[i].node, &missing), vm->srcranges[i].start_col,
                vm->srcranges[i].end_line, vm->srcranges[i].end_col);
    fprintf(fp, "  { -1, 0, 0, 0 } };\nstatic const struct koruby_ra_trace %s_traces[] = {\n", pre);
    const uint32_t tfile = korb_intern(vm, fname, (uint32_t)strlen(fname));
    for (uint32_t i = 0; i < vm->tr_n; i++) {
        const struct korb_trace_rec *const r = &vm->tr_chunk[i / KORB_TR_CHUNK][i % KORB_TR_CHUNK];
        const int id = r->n ? koruby_emit_id_of(r->n) : -1;
        if (id < 0) continue;
        if (r->file != tfile) missing++;
        fprintf(fp, "  { %d, %uU, %uU, %uU, %d, %u },\n", id, r->line, r->body_line, r->end_line, r->id_off, (unsigned)r->kind);
    }
    fprintf(fp, "  { -1, 0, 0, 0, 0, 0 } };\nstatic const struct koruby_ra_lead %s_leads[] = {\n", pre);
    struct koruby_ra_rows rows = { NULL, 0, 0 };
    korb_sck_lead_each(vm, koruby_ra_put_lead, &rows);
    qsort(rows.r, rows.n, sizeof *rows.r, koruby_ra_row_cmp);
    for (uint32_t i = 0; i < rows.n; i++) fprintf(fp, "  { %d, %uU },\n", rows.r[i].id, rows.r[i].v);
    rows.n = 0;
    fprintf(fp, "  { -1, 0 } };\nstatic const uint32_t %s_lits[] = {", pre);
    e->lit_n = koruby_ra_u32_uniq(e->lits, e->lit_n);
    for (uint32_t i = 0; i < e->lit_n; i++) fprintf(fp, " %uU,", e->lits[i]);
    fprintf(fp, " 0 };\nstatic const int %s_optent[] = {\n", pre);
    for (uint32_t i = 0; i < vm->optent_cap; i++) {
        const struct korb_optent *const o = &vm->optent_tab[i];
        if (o->body != NULL && koruby_emit_id_of(o->body) >= 0) koruby_ra_row_add(&rows, koruby_emit_id_of(o->body), i);
    }
    qsort(rows.r, rows.n, sizeof *rows.r, koruby_ra_row_cmp);
    for (uint32_t j = 0; j < rows.n; j++) {
        const struct korb_optent *const o = &vm->optent_tab[rows.r[j].v];
        fprintf(fp, "  %d, %d, %d, %d, %d, %d,", koruby_pa_id(o->body, &missing), koruby_pa_id(o->blk, &missing),
                koruby_pa_id(o->kw, &missing), koruby_pa_id(o->kwd, &missing), koruby_pa_id(o->dm, &missing), o->es ? (int)o->es_n : -1);
        for (uint32_t k = 0; o->es && k < o->es_n; k++) fprintf(fp, " %d,", koruby_pa_id(o->es[k], &missing));
        for (uint32_t k = 0; k < KORB_REST_ENTRIES; k++) fprintf(fp, " %d,", o->res ? koruby_pa_id(o->res[k], &missing) : -2);
        fprintf(fp, "\n");
    }
    free(rows.r);
    fprintf(fp, "  -1 };\nstatic const int %s_dms[] = {", pre);
    for (uint32_t i = 0; i < e->dm_n; i++) fprintf(fp, " %d,", koruby_pa_id(e->dms[i], &missing));
    fprintf(fp, " -1 };\nstatic const struct koruby_ra_sym %s_ub[] = {\n", pre);
    e->ub_n = koruby_ra_u32_uniq(e->ubs, e->ub_n);
    for (uint32_t i = 0; i < e->ub_n; i++) koruby_ra_put_sym(fp, vm, e->ubs[i]);
    fprintf(fp, "  { 0, 0, 0 } };\nstatic const struct koruby_ra_sym %s_tl[] = {\n", pre);
    for (uint32_t i = 0; i < koruby_toplevel_local_cnt; i++) koruby_ra_put_sym(fp, vm, koruby_toplevel_local_syms[i]);
    bool any[2] = { false, false };
    koruby_emit_ids_each(koruby_ra_flags, any);
    fprintf(fp, "  { 0, 0, 0 } };\nstatic const struct koruby_ra_enc %s_encs[] = {\n", pre);
    e->enc_n = koruby_ra_u32_uniq(e->encs, e->enc_n);
    for (uint32_t i = 0; i < e->enc_n; i++) {
        const char *const en = korb_enc_name_of(vm, e->encs[i]);
        fprintf(fp, "  { ");
        koruby_emit_cstr_len(fp, en, (uint32_t)strlen(en));
        fprintf(fp, ", %uU },\n", e->encs[i]);
    }
    fprintf(fp, "  { 0, 0 } };\nconst struct koruby_ra_file %s = {\n  ", pre);
    koruby_emit_cstr_len(fp, fname, (uint32_t)strlen(fname));
    fprintf(fp, ", %zuULL, 0x%llxULL, 0x%llxULL, %s_build, %s_build_nodes, sizeof %s_build_nodes / sizeof %s_build_nodes[0], %uU, %d,\n",
            len, (unsigned long long)koruby_pa_digest(src, len), (unsigned long long)root_hash, pre, pre, pre, pre,
            koruby_toplevel_locals_cnt, koruby_pa_id(ast, &missing));
    fprintf(fp, "  %s_syms, %s_files, %s_tl, %s_ub, %s_repo, %s_srclocs, %s_ranges, %s_traces, %s_leads, %s_lits, %s_optent, %s_dms,\n  ",
            pre, pre, pre, pre, pre, pre, pre, pre, pre, pre, pre, pre);
    koruby_emit_cstr_len(fp, vm->parse_warns ? vm->parse_warns + s->warn0 : "", (uint32_t)(vm->parse_warns_len - s->warn0));
    fprintf(fp, ", %uU, %uU, %s, %s, %s_xsyms, %s_encs, %s_hv, %s_hok };\n", (uint32_t)(vm->parse_warns_len - s->warn0), koruby_toplevel_local_cnt,
            any[0] ? "true" : "false", any[1] ? "true" : "false", pre, pre, pre, pre);
    fclose(fp);
    if (missing) {
        fprintf(stderr, "koruby: req_ast: %s: %u noted nodes are not in the builder (not prebuilt)\n", fname, missing);
        remove(path);
        return;
    }
    e->n++;
    koruby_ra_index(e);
}
struct koruby_ra_snap *
koruby_ra_begin(CTX *const c)
{
    struct korb_vm *const vm = c->vm;
    if (!vm->ra_tried) koruby_ra_open(vm);
    if (vm->ra_emit == NULL) return NULL;
    struct koruby_ra_snap *const s = calloc(1, sizeof *s);
    if (!s) abort();
    *s = (struct koruby_ra_snap){ vm->sym_cnt, code_repo_count(), vm->srcloc_cnt, vm->srcrange_cnt, vm->parse_warns_len };
    vm->ra_emit->dm_n = 0;
    vm->ra_emit->lit_n = 0;
    vm->ra_emit->ub_n = 0;
    vm->ra_emit->enc_n = 0;
    return s;
}
void
koruby_ra_end(CTX *const c, struct koruby_ra_snap *const s, NODE *const ast, const char *const fname, const char *const src, const size_t len)
{
    const struct koruby_ra_file *const f = c->vm->ra_built;
    if (f != NULL) {
        c->vm->ra_built = NULL;
        koruby_ast_hash_apply(c->vm, f->nodes, f->n_nodes, f->hv, f->hok, f->path);
    }
    if (s == NULL) return;
    if (ast != NULL) koruby_ra_emit_file(c, c->vm->ra_emit, s, ast, fname, src, len);
    free(s);
}
#endif
#if defined(__wasi__) && !defined(KORUBY_EMBED)
/* no dlopen on WASI: the prelude is always parsed */
static uint64_t koruby_pa_digest(const char *p, size_t n) { (void)p; (void)n; return 0; }
static int koruby_emit_prelude_ast(CTX *c, const char *path, NODE *root, uint32_t locals, uint64_t digest, size_t len, uint32_t sym0, uint32_t repo0, uint32_t sl0)
{ (void)c; (void)path; (void)root; (void)locals; (void)digest; (void)len; (void)sym0; (void)repo0; (void)sl0; fprintf(stderr, "koruby: --emit-prelude-ast needs dlopen (not on WASI)\n"); return 1; }
static bool koruby_pa_load(CTX *c, char **src, size_t *len, NODE **ast, uint32_t *locals) { (void)c; (void)src; (void)len; (void)ast; (void)locals; return false; }
#endif
#if defined(__wasi__) || defined(KORUBY_EMBED)
/* no req_ast.so: a required file is always parsed */
struct koruby_ra_snap *koruby_ra_begin(CTX *c) { (void)c; return NULL; }
NODE *koruby_ra_load(CTX *c, const char *src, size_t len, const char *fname) { (void)c; (void)src; (void)len; (void)fname; return NULL; }
void koruby_ra_end(CTX *c, struct koruby_ra_snap *s, NODE *ast, const char *fname, const char *src, size_t len)
{ (void)c; (void)s; (void)ast; (void)fname; (void)src; (void)len; }
void koruby_ra_note_dm(struct korb_vm *vm, NODE *entry) { (void)vm; (void)entry; }
void koruby_ra_note_lit(struct korb_vm *vm, uint32_t h) { (void)vm; (void)h; }
void koruby_ra_note_ub(struct korb_vm *vm, uint32_t mid) { (void)vm; (void)mid; }
void koruby_ra_note_enc(struct korb_vm *vm, uint32_t idx) { (void)vm; (void)idx; }
#endif
#ifdef __wasi__
uint64_t koruby_store_version(void) { return 0; }
#endif

/* The preload store holds what an empty program reaches: the prelude and what the boot loads (rubygems, did_you_mean,
 * error_highlight, syntax_suggest), the same for every program.  A child running `-e ''` bakes it (bake_preload). */
#ifndef __wasi__
#include <sys/wait.h>
static bool
korb_preload_bake_child(void)
{
    const pid_t pid = fork();
    if (pid == 0) {
        setenv("ASTRO_CS_STORE_DIR", KORUBY_PRELOAD_DIR, 1);
        unsetenv("KORUBY_PROFILE");   /* the preload store is the same for every program */
        unsetenv("RUBYOPT");   /* bundler's -rbundler/setup would make it the program's */
        unsetenv("ASTRO_AOT_STRICT");   /* its empty store swaps 0: STRICT made it exit 3 and the parent bake the prelude alone */
        execl("/proc/self/exe", korb_progname, "--preload-bake", "-e", "", (char *)NULL);
        _exit(127);
    }
    if (pid < 0) return false;
    int st = 0;
    while (waitpid(pid, &st, 0) < 0)
        if (errno != EINTR) return false;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 && !preload_stale();
}
#endif

/* Bake the fixed prelude's SDs once into preload_store/all.so, then register it
 * as the code store's preload handle.  The prelude is identical across all
 * programs, so this keeps ~70 prelude SDs out of every program's bake (the cold
 * `--aot-compile` cost was almost entirely the prelude — `p 1+2` baked 73
 * prelude SDs vs 1 of its own).  Rebuild only happens during an explicit bake
 * run (`--aot-compile`/PG); a plain cached run just loads the existing .so. */
static void
ensure_preload(void)
{
#ifdef __wasi__
    /* No dlopen, so there is no second .so to split the prelude into: the
     * prelude's SDs are baked into the program's store alongside its own
     * (see bake_from below) and linked into the module by the host build. */
    return;
#else
    if (g_prelude_repo_count == 0) return;
    if (OPTION.preload_bake) {   /* the child: the prelude before it runs, as the in-process bake below */
        astro_cs_init(KORUBY_PRELOAD_DIR, KORUBY_SRC_DIR, preload_version());
        for (uint32_t i = 0; i < g_prelude_repo_count; i++)
            if (!code_repo_skip_specialize_at(i)) astro_cs_compile(code_repo_body_at(i), NULL);
        return;
    }

    bool stale = preload_stale();
    if (stale && (OPTION.aot_compile || OPTION.pg_compile) && korb_preload_bake_child()) stale = false;
    if (stale && (OPTION.aot_compile || OPTION.pg_compile)) {   /* the child failed: the prelude alone, here */
        /* Bake into the preload store (its own store_dir), then switch the code
         * store back to the program's "code_store" in INIT() below.  Passing the
         * binary mtime as the store version makes astro_cs_init clear a stale
         * preload store, so changed prelude/ABI is actually rebuilt (the
         * file-exists skip in astro_cs_compile would otherwise keep stale SDs). */
        /* ASTRO_CS_STORE_DIR redirects astro_cs_init's store: kept, the prelude would be
         * baked into the program's store and preload_store would stay stale, so every
         * bake re-baked all ~2400 prelude SDs (4.5 min) */
        const char *const se = getenv("ASTRO_CS_STORE_DIR");
        char *const saved_store = se ? strdup(se) : NULL;
        if (saved_store) unsetenv("ASTRO_CS_STORE_DIR");
        astro_cs_init(KORUBY_PRELOAD_DIR, KORUBY_SRC_DIR, preload_version());
        for (uint32_t i = 0; i < g_prelude_repo_count; i++) {
            if (code_repo_skip_specialize_at(i)) continue;
            astro_cs_compile(code_repo_body_at(i), NULL);
        }
        char cflags[2048];
        koruby_extra_cflags(cflags, sizeof(cflags));
        setenv("ASTRO_EXTRA_LDFLAGS", "-Wl,-Bsymbolic", 0);
        astro_cs_build(cflags);
        if (saved_store) { setenv("ASTRO_CS_STORE_DIR", saved_store, 1); free(saved_store); }
        stale = false;   /* freshly built */
    }
    /* Only load a preload.so we trust: a stale one (older than this binary) may
     * have a mismatched SD ABI, so leave it unloaded — the prelude then runs on
     * the interpreter (or is reported as a compile-miss under --compiled-only),
     * never on stale specialized code. */
    if (!stale) astro_cs_set_preload(KORUBY_PRELOAD_SO);
#endif
}

/* First code-repo entry a bake covers.  Normally the prelude bodies
 * [0, g_prelude_repo_count) are skipped — they live in preload.so — but a
 * dlopen-free host has no preload.so, so it bakes them here instead. */
static uint32_t
bake_from(void)
{
#ifdef __wasi__
    return 0;
#else
    return g_prelude_repo_count;
#endif
}

bool korb_srcloc_find(const struct korb_vm *vm, const struct Node *node, uint32_t *file_sym, uint32_t *line);   /* korb_runtime.c */
/* --pg-compile with KORUBY_PROFILE (opened at startup): D from P on the bodies, then the app's P is published */
static bool korb_prof_bake_on(const struct korb_vm *vm) { return OPTION.pg_compile && vm->prof != NULL; }
/* which bodies get D, the same in a bake and a run: not the prelude, not the boot's (rubygems, -r: boot_repo_end is 0 while
 * the boot loads), not a duplicate.  The main AST and a loaded file's top get none of their own: they run once. */
static bool korb_prof_body_ok(const struct korb_vm *vm, uint32_t i) { return i >= g_prelude_repo_count && !(i >= vm->boot_repo_from && i < (vm->boot_repo_end ? vm->boot_repo_end : UINT32_MAX)) && !code_repo_skip_specialize_at(i); }
struct korb_prof_mark { const struct korb_prof_record *r; uint32_t marks; };
/* D from P on bodies [from, to): every record is found (by H0) before any body is marked.  One mark per body, caller frees. */
static struct korb_prof_mark *
korb_prof_mark_range(const struct korb_vm *vm, struct korb_prof *p, uint32_t from, uint32_t to, uint32_t *ncount, uint32_t *nkind)
{
    struct korb_prof_mark *const m = calloc(to - from + 1, sizeof(*m));
    if (!m) abort();
    astro_hash_memo_begin();   /* H0 of nested bodies once; dropped before D changes them */
    for (uint32_t i = from; i < to; i++)
        if (korb_prof_body_ok(vm, i)) m[i - from].r = korb_prof_find_rec(vm, p, code_repo_body_at(i));
    astro_hash_memo_end();
    for (uint32_t i = from; i < to; i++)
        if (m[i - from].r) m[i - from].marks = (uint32_t)korb_prof_apply(vm, p, code_repo_body_at(i), m[i - from].r, ncount, nkind);
    if (ncount && getenv("KORUBY_PROFILE_VERBOSE")) korb_prof_arm_report(p);   /* a bake: PGARM numbers, before the .c are emitted */
    return m;
}
/* KORUBY_PROFILE_CHECK=<file>: "<B|R> Hn H0 marks H bound" per body with a P record, so a bake and a run match body by body */
static void
korb_prof_check_lines(char side, const struct korb_prof_mark *m, NODE *const one, uint32_t from, uint32_t to)
{
    const char *const path = getenv("KORUBY_PROFILE_CHECK");
    FILE *const f = path && *path ? fopen(path, "a") : NULL;
    if (!f) return;
    for (uint32_t i = from; i < to; i++) {
        const struct korb_prof_mark *const k = &m[i - from];
        NODE *const b = one ? one : code_repo_body_at(i);
        if (k->r) fprintf(f, "%c %016llx %016llx %u %016llx %d\n", side, (unsigned long long)korb_prof_rec_hn(k->r),
                          (unsigned long long)korb_prof_rec_h(k->r), k->marks, (unsigned long long)HASH(b), (int)b->head.flags.is_specialized);
    }
    fclose(f);
}
struct korb_lazy_ent { NODE *n; node_dispatcher_func_t orig; const struct korb_prof_record *r; uint32_t marks; bool poison; };
struct korb_lazy_bind {
    struct korb_lazy_ent *v; uint32_t n, capa;
    uint32_t *tab, mask;                 /* NODE* -> v's index + 1 (0 = empty) */
    uint32_t top_bound, ran, bound;      /* tops bound at startup / load; bodies that ran, and those bound */
};
static void korb_lazy_add(const struct korb_vm *vm, NODE *n, const struct korb_prof_mark *m, bool poison);
/* astro_cs_load for a body; KORUBY_BIND_TRACE=<file> appends "H bound", so an eager and a lazy run compare (checkbind.rb) */
static bool
korb_bind_body(NODE *n)
{
    const bool ok = astro_cs_load(n, NULL);
    FILE *const f = OPTION.bind_trace ? fopen(OPTION.bind_trace, "a") : NULL;
    if (f) { fprintf(f, "%016llx %d\n", (unsigned long long)HASH(n), (int)ok); fclose(f); }
    return ok;
}
static void
korb_prof_report(char side, const struct korb_prof_mark *m, uint32_t from, uint32_t to)
{
    if (getenv("KORUBY_PROFILE_VERBOSE")) {
        uint32_t nrec = 0, nmarked = 0, nhit = 0;
        for (uint32_t i = from; i < to; i++) {
            nrec += m[i - from].r != NULL;
            nmarked += m[i - from].marks > 0;
            nhit += m[i - from].marks > 0 && code_repo_body_at(i)->head.flags.is_specialized;
        }
        fprintf(stderr, "koruby: profile %s [%u, %u): with a P record %u, with a decision %u, SD_<H> bound %u\n",
                side == 'B' ? "bake" : "bind", from, to, nrec, nmarked, nhit);
    }
    if (side == 'B' || !OPTION.bind_lazy) korb_prof_check_lines(side, m, NULL, from, to);   /* lazy: each body's line at its bind */
}
/* a run of an app with its P: D on [from, to) before the caller binds SD_<H>; korb_prof_bind_done after the binding */
static struct korb_prof_mark *
korb_prof_bind_range(struct korb_vm *vm, uint32_t from, uint32_t to)
{
    if (!vm->prof || OPTION.baking || to <= from) return NULL;   /* a bake finds H0 and marks at exit */
    return korb_prof_mark_range(vm, vm->prof, from, to, NULL, NULL);
}
/* After D a run never changes a hashed node, so H stays for the bodies bound later (lazy); a bake marks D at exit */
static void korb_hash_memo_done(void) { if (OPTION.baking) astro_hash_memo_end(); else astro_hash_memo_end_keep(); }
static void
korb_prof_bind_done(uint32_t from, uint32_t to, struct korb_prof_mark *m)
{
    if (!m) return;
    korb_prof_report('R', m, from, to);
    free(m);
}
/* EXPERIMENT KORB_BONSAI: the whole tree with parent links, for the 3D viewer (trials/2026-10-28-ast-bonsai).
 *   n\t<id>\t<parent id, -1 = root>\t<kind>\t<entry: 1 = a repo body>\t<file sym, 0 = unknown>\t<line>\t<label>
 * label = the node's own symbols / embedded values / strings (LABEL_*, koruby_gen.rb), space separated
 *   f\t<file sym>\t<name>
 * The program's tree; with KORUBY_BONSAI_ALL=1 also every repo body no other body reaches (prelude, required
 * files) as further roots.  A node shared between parents (a def's body under its simple_entry) is listed once.
 * KORUBY_BONSAI_DUMP=path writes it at exit; with --dump-ast it writes the parsed tree and exits without running. */
struct korb_bonsai {
    const struct korb_vm *vm; FILE *f; const NODE **ents; uint32_t nents, id;
    NODE **kids; uint32_t nkids, capa;
    const NODE **seen; uint32_t seen_mask, nseen;   /* open-addressing pointer set */
    uint32_t *files; uint32_t nfiles, fcapa;
    const NODE **order; uint32_t ocapa;   /* order[id] = the node (kept for the trace's node -> id table) */
    bool (*known)(const struct korb_vm *, const NODE *);   /* a graft leaves out what the trace already numbers */
};
static size_t
korb_utf8_len(const unsigned char *p)   /* length of a valid UTF-8 sequence at p, 0 if invalid */
{
    const size_t n = p[0] < 0xc2 ? 0 : p[0] < 0xe0 ? 2 : p[0] < 0xf0 ? 3 : p[0] < 0xf5 ? 4 : 0;
    for (size_t k = 1; k < n; k++) if ((p[k] & 0xc0) != 0x80) return 0;
    return n;
}
static void
korb_label_text(FILE *fp, const char *s, size_t max)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    for (; *p && i < max; i++) {
        const unsigned char ch = *p;
        if (ch == '\t' || ch == '\n' || ch == '\r' || ch == '\\') { fprintf(fp, "\\%c", ch == '\t' ? 't' : ch == '\n' ? 'n' : ch == '\r' ? 'r' : '\\'); p++; }
        else if (ch < 0x20 || ch == 0x7f) { fprintf(fp, "\\x%02x", ch); p++; }
        else if (ch < 0x80) { fputc(ch, fp); p++; }
        else {
            const size_t n = korb_utf8_len(p);
            if (n) { fwrite(p, 1, n, fp); p += n; } else { fprintf(fp, "\\x%02x", ch); p++; }
        }
    }
    if (*p) fputs("...", fp);
}
void korb_label_sym(FILE *fp, const struct korb_vm *vm, korb_id id) { const char *const s = id ? korb_sym_name(vm, id) : NULL; if (s && *s) { fputs(" :", fp); korb_label_text(fp, s, 60); } }
void korb_label_syms(FILE *fp, const struct korb_vm *vm, const uint32_t *const ids, const uint32_t cnt) { for (uint32_t i = 0; ids && i < cnt; i++) korb_label_sym(fp, vm, ids[i]); }
void korb_label_double(FILE *fp, double d) { fprintf(fp, " %.17g", d); }
void korb_label_cstr(FILE *fp, const char *s) { fputs(" \"", fp); korb_label_text(fp, s ? s : "", 40); fputc('"', fp); }
void
korb_label_value(FILE *fp, const struct korb_vm *vm, korb_value v)
{
    if (v == KORB_NIL) fputs(" nil", fp);
    else if (v == KORB_TRUE) fputs(" true", fp);
    else if (v == KORB_FALSE) fputs(" false", fp);
    else if (FIXNUM_P(v)) fprintf(fp, " %lld", (long long)FIX2LONG(v));
    else if (SYMBOL_P(v)) korb_label_sym(fp, vm, SYM2ID(v));
    else if (FLONUM_P(v)) fputs(" <float>", fp);
    else fputs(" <obj>", fp);
}
static int korb_bonsai_ptr_cmp(const void *a, const void *b) { const NODE *const x = *(const NODE *const *)a, *const y = *(const NODE *const *)b; return x < y ? -1 : x > y; }
static bool
korb_bonsai_mark(struct korb_bonsai *w, const NODE *n)   /* true if newly added */
{
    if ((w->nseen + 1) * 2 > w->seen_mask + 1) {
        const uint32_t om = w->seen_mask; const NODE **const os = w->seen;
        w->seen_mask = om ? om * 2 + 1 : 4095;
        w->seen = calloc(w->seen_mask + 1, sizeof(*w->seen));
        for (uint32_t i = 0; os && i <= om; i++) if (os[i]) {
            uint32_t h = (uint32_t)(((uintptr_t)os[i] >> 4) * 2654435761u) & w->seen_mask;
            while (w->seen[h]) h = (h + 1) & w->seen_mask;
            w->seen[h] = os[i];
        }
        free(os);
    }
    uint32_t h = (uint32_t)(((uintptr_t)n >> 4) * 2654435761u) & w->seen_mask;
    while (w->seen[h]) { if (w->seen[h] == n) return false; h = (h + 1) & w->seen_mask; }
    w->seen[h] = n; w->nseen++;
    return true;
}
static bool
korb_bonsai_kid(NODE *n, void *a)
{
    struct korb_bonsai *const w = a;
    if (w->nkids == w->capa) { w->capa = w->capa ? w->capa * 2 : 64; w->kids = realloc(w->kids, w->capa * sizeof(*w->kids)); }
    w->kids[w->nkids++] = n;
    return false;   /* direct children only */
}
static void
korb_bonsai_node(struct korb_bonsai *w, NODE *n, int64_t parent, unsigned depth)
{
    if ((w->known && w->known(w->vm, n)) || !korb_bonsai_mark(w, n)) return;
    const uint32_t id = w->id++;
    if (id == w->ocapa) { w->ocapa = w->ocapa ? w->ocapa * 2 : 1024; w->order = realloc(w->order, w->ocapa * sizeof(*w->order)); }
    w->order[id] = n;
    const bool ent = bsearch(&n, w->ents, w->nents, sizeof(*w->ents), korb_bonsai_ptr_cmp) != NULL;
    uint32_t fs = 0, ln = 0;
    if (korb_srcloc_find(w->vm, n, &fs, &ln)) {
        uint32_t i = 0;
        while (i < w->nfiles && w->files[i] != fs) i++;
        if (i == w->nfiles) {
            if (w->nfiles == w->fcapa) { w->fcapa = w->fcapa ? w->fcapa * 2 : 64; w->files = realloc(w->files, w->fcapa * sizeof(*w->files)); }
            w->files[w->nfiles++] = fs;
        }
    }
    fprintf(w->f, "n\t%u\t%lld\t%s\t%d\t%u\t%u\t", id, (long long)parent, n->head.kind->default_dispatcher_name, ent, fs, ln);
    (*n->head.kind->label_func)(w->f, n, w->vm);
    fputc('\n', w->f);
    if (depth > 10000) return;
    const uint32_t base = w->nkids;
    (*n->head.kind->walk_func)(n, korb_bonsai_kid, w);
    const uint32_t end = w->nkids;
    for (uint32_t i = base; i < end; i++) korb_bonsai_node(w, w->kids[i], id, depth + 1);
    w->nkids = base;
}
static bool korb_bonsai_reach(NODE *n, void *a) { korb_bonsai_mark(a, n); return true; }
/* order (if given) receives the dumped nodes by id; the caller frees it */
static void
korb_bonsai_dump_to(const struct korb_vm *vm, NODE *ast, FILE *f, bool all, const NODE ***order, uint32_t *n)
{
    struct korb_bonsai w = { .vm = vm, .f = f };
    w.nents = code_repo_count();   /* the repo bodies, sorted: a node is an entry if it is one */
    w.ents = calloc(w.nents ? w.nents : 1, sizeof(*w.ents));
    for (uint32_t i = 0; i < w.nents; i++) w.ents[i] = code_repo_body_at(i);
    qsort(w.ents, w.nents, sizeof(*w.ents), korb_bonsai_ptr_cmp);
    /* pass 1: every body reached from another body or the program is not a root */
    korb_node_walk(ast, korb_bonsai_reach, &w);
    const uint32_t nrepo = all ? code_repo_count() : 0;
    for (uint32_t i = 0; i < nrepo; i++) {
        NODE *const b = code_repo_body_at(i);
        if (b) (*b->head.kind->walk_func)(b, korb_bonsai_reach, &w);
    }
    bool *const is_root = calloc(nrepo ? nrepo : 1, sizeof(bool));
    for (uint32_t i = 0; i < nrepo; i++) { NODE *const b = code_repo_body_at(i); is_root[i] = b && korb_bonsai_mark(&w, b); }
    free(w.seen); w.seen = NULL; w.seen_mask = w.nseen = 0;
    fprintf(f, "# koruby bonsai v3\n");
    korb_bonsai_node(&w, ast, -1, 0);
    for (uint32_t i = 0; i < nrepo; i++) if (is_root[i]) korb_bonsai_node(&w, code_repo_body_at(i), -1, 0);
    for (uint32_t i = 0; i < w.nfiles; i++) fprintf(f, "f\t%u\t%s\n", w.files[i], korb_sym_name(vm, w.files[i]));
    fflush(f);
    if (order) { *order = w.order; *n = w.id; } else free(w.order);
    free(is_root); free(w.seen); free(w.files); free(w.kids); free(w.ents);
}
static void
korb_bonsai_dump(const struct korb_vm *vm, NODE *ast, const char *path, bool all)
{
    FILE *const f = strcmp(path, "-") == 0 ? stdout : fopen(path, "w");   /* "-": stdout (the wasm viewer reads it) */
    if (!f) { fprintf(stderr, "koruby: bonsai dump: cannot write %s\n", path); return; }
    korb_bonsai_dump_to(vm, ast, f, all, NULL, NULL);
    if (f != stdout) fclose(f);
}
#if KORB_BONSAI_TRACE
/* KORUBY_BONSAI_TRACE=N: the program's tree goes to stderr as it starts, then "#S id id ..." lines, one id per
 * about N dispatches (jittered over N/2..3N/2; -1 = a node outside the tree: prelude, a node made at run time),
 * and "#E" when it ends.  A tree parsed while it runs (eval, instance_eval/class_eval(String), require) is grafted:
 *   g\t<base id>\t<site id, -1 = unknown>\t<nodes>\t<left out>\t<file>   then its n/f lines, ids relative to base
 *   d\t<base id>\t<nodes>   the previous graft at that site is gone (a different source was parsed there)
 * The site is the last node dispatched before the parse (an argument of the eval; unknown when that ran in the prelude,
 * as Binding#eval does: <file> then names the caller, "(eval at FILE:LINE)"); the same source parsed again at
 * the same site takes the ids it had.  A graft over KORB_BONSAI_GRAFT_MAX nodes, or past KORB_BONSAI_GRAFTS_MAX in
 * all, comes with 0 nodes and its size as <left out>. */
#define KORB_BONSAI_BUF 256
#define KORB_BONSAI_GRAFT_MAX  50000    /* optcarrot's generated PPU is 35,279 */
#define KORB_BONSAI_GRAFTS_MAX 200000
#define KORB_BONSAI_KEYS_MAX   (1u << 22)   /* node -> id entries: evals in a loop parse new nodes every time */
struct korb_bonsai_site { const NODE *site; uint64_t hash; size_t len; int32_t base; uint32_t n; };
static uint32_t korb_bonsai_slot(const NODE *n, uint32_t mask) { return (uint32_t)(((uintptr_t)n >> 4) * 2654435761u) & mask; }
static int32_t
korb_bonsai_id(const struct korb_vm *vm, const NODE *n)
{
    for (uint32_t h = korb_bonsai_slot(n, vm->bonsai_mask); vm->bonsai_keys[h]; h = (h + 1) & vm->bonsai_mask)
        if (vm->bonsai_keys[h] == n) return vm->bonsai_ids[h];
    return -1;
}
static bool korb_bonsai_known(const struct korb_vm *vm, const NODE *n) { return korb_bonsai_id(vm, n) >= 0; }
static void
korb_bonsai_put(struct korb_vm *vm, const NODE *n, int32_t id)
{
    if ((vm->bonsai_nkeys + 1) * 2 > vm->bonsai_mask + 1) {
        const uint32_t om = vm->bonsai_mask;
        const NODE **const ok = vm->bonsai_keys; int32_t *const oi = vm->bonsai_ids;
        vm->bonsai_mask = om * 2 + 1;
        vm->bonsai_keys = calloc(vm->bonsai_mask + 1, sizeof(*vm->bonsai_keys));
        vm->bonsai_ids = malloc((vm->bonsai_mask + 1) * sizeof(*vm->bonsai_ids));
        vm->bonsai_nkeys = 0;
        for (uint32_t i = 0; i <= om; i++) if (ok[i]) korb_bonsai_put(vm, ok[i], oi[i]);
        free(ok); free(oi);
    }
    uint32_t h = korb_bonsai_slot(n, vm->bonsai_mask);
    while (vm->bonsai_keys[h]) h = (h + 1) & vm->bonsai_mask;
    vm->bonsai_keys[h] = n; vm->bonsai_ids[h] = id; vm->bonsai_nkeys++;
}
static void
korb_bonsai_flush(struct korb_vm *vm)
{
    if (!vm->bonsai_nbuf) return;
    char line[KORB_BONSAI_BUF * 12 + 8];
    size_t len = 2;
    memcpy(line, "#S", 2);
    for (uint32_t i = 0; i < vm->bonsai_nbuf; i++) len += (size_t)snprintf(line + len, sizeof(line) - len, " %d", (int)vm->bonsai_buf[i]);
    line[len++] = '\n';
    fwrite(line, 1, len, stderr);
    vm->bonsai_nbuf = 0;
}
void
korb_bonsai_sample(CTX *c, NODE *n)
{
    struct korb_vm *const vm = c->vm;
    if (!vm->bonsai_period) { vm->bonsai_left = UINT32_MAX; return; }
    vm->bonsai_rng = vm->bonsai_rng * 1664525u + 1013904223u;   /* jittered period: a fixed one aliases with loops */
    vm->bonsai_left = vm->bonsai_period / 2 + (vm->bonsai_rng >> 8) % vm->bonsai_period + 1;
    vm->bonsai_buf[vm->bonsai_nbuf++] = korb_bonsai_id(vm, n);
    if (vm->bonsai_nbuf == KORB_BONSAI_BUF) korb_bonsai_flush(vm);
}
void
korb_bonsai_graft(CTX *c, NODE *ast, uint32_t repo_from, const char *file)
{
    struct korb_vm *const vm = c->vm;
    if (!vm->bonsai_period || ast == NULL || korb_bonsai_known(vm, ast)) return;
    struct korb_bonsai w = { .vm = vm, .known = korb_bonsai_known };
    char *text = NULL; size_t len = 0;
    w.f = open_memstream(&text, &len);
    w.nents = code_repo_count() - repo_from;   /* the bodies this parse added */
    w.ents = calloc(w.nents ? w.nents : 1, sizeof(*w.ents));
    for (uint32_t i = 0; i < w.nents; i++) w.ents[i] = code_repo_body_at(repo_from + i);
    qsort(w.ents, w.nents, sizeof(*w.ents), korb_bonsai_ptr_cmp);
    korb_bonsai_node(&w, ast, -1, 0);
    for (uint32_t i = 0; i < w.nfiles; i++) fprintf(w.f, "f\t%u\t%s\n", w.files[i], korb_sym_name(vm, w.files[i]));
    fclose(w.f);
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < len; i++) hash = (hash ^ (unsigned char)text[i]) * 1099511628211ull;
    const NODE *const site = vm->bonsai_last;
    struct korb_bonsai_site *s = NULL;
    for (uint32_t i = 0; i < vm->bonsai_nsites && !s; i++) if (vm->bonsai_sites[i].site == site) s = &vm->bonsai_sites[i];
    korb_bonsai_flush(vm);   /* the samples so far refer to the tree before this graft */
    const bool room = vm->bonsai_nkeys + w.id <= KORB_BONSAI_KEYS_MAX;
    if (s && s->hash == hash && s->len == len) {   /* the same source again */
        for (uint32_t i = 0; i < w.id && s->n && room; i++) korb_bonsai_put(vm, w.order[i], s->base + (int32_t)i);
    }
    else {
        if (s == NULL) {
            if (vm->bonsai_nsites == vm->bonsai_sites_capa) {
                vm->bonsai_sites_capa = vm->bonsai_sites_capa ? vm->bonsai_sites_capa * 2 : 16;
                vm->bonsai_sites = realloc(vm->bonsai_sites, vm->bonsai_sites_capa * sizeof(*vm->bonsai_sites));
            }
            s = &vm->bonsai_sites[vm->bonsai_nsites++];
            s->site = site;
        }
        else if (s->n) {
            fprintf(stderr, "d\t%d\t%u\n", s->base, s->n);
            vm->bonsai_grafted -= s->n;
        }
        s->hash = hash; s->len = len; s->base = vm->bonsai_nid;
        const bool fits = room && w.id <= KORB_BONSAI_GRAFT_MAX && vm->bonsai_grafted + w.id <= KORB_BONSAI_GRAFTS_MAX;
        s->n = fits ? w.id : 0;
        fprintf(stderr, "g\t%d\t%d\t%u\t%u\t", s->base, site ? korb_bonsai_id(vm, site) : -1, s->n, fits ? 0 : w.id);
        korb_label_text(stderr, file ? file : "", 200);
        fputc('\n', stderr);
        if (fits) {
            fwrite(text, 1, len, stderr);
            for (uint32_t i = 0; i < w.id; i++) korb_bonsai_put(vm, w.order[i], s->base + (int32_t)i);
            vm->bonsai_nid += w.id; vm->bonsai_grafted += w.id;
        }
    }
    free(text); free(w.order); free(w.seen); free(w.files); free(w.kids); free(w.ents);
}
static void
korb_bonsai_trace_start(struct korb_vm *vm, NODE *ast, uint32_t period)
{
    const NODE **order; uint32_t n;
    korb_bonsai_dump_to(vm, ast, stderr, false, &order, &n);
    vm->bonsai_mask = 1023;
    vm->bonsai_keys = calloc(vm->bonsai_mask + 1, sizeof(*vm->bonsai_keys));
    vm->bonsai_ids = malloc((vm->bonsai_mask + 1) * sizeof(*vm->bonsai_ids));
    vm->bonsai_buf = malloc(KORB_BONSAI_BUF * sizeof(*vm->bonsai_buf));
    for (uint32_t i = 0; i < n; i++) korb_bonsai_put(vm, order[i], (int32_t)i);
    free(order);
    vm->bonsai_nid = (int32_t)n;
    vm->bonsai_nbuf = 0; vm->bonsai_period = period; vm->bonsai_left = period; vm->bonsai_rng = 12345;
}
static void
korb_bonsai_trace_end(struct korb_vm *vm)
{
    if (!vm->bonsai_period) return;
    korb_bonsai_flush(vm);
    vm->bonsai_period = 0;
    fputs("#E\n", stderr);
}
#endif

/* A program bake leaves out what preload_store already has (the prelude and what the boot loads): the same H is the
 * same SD, so the run binds the preload's.  A body with D has another H, so it is the program's own. */
static void
korb_cs_compile(NODE *n)
{
    if (astro_cs_preload_has(n)) return;
    astro_cs_compile(n, NULL);
}

/* a D bake needs a writable place for the app's P: SDs with D are found only through it */
static bool
korb_prof_app_writable(const struct korb_vm *vm)
{
    char *const dir = vm->prof_app ? strdup(vm->prof_app) : NULL;
    char *const slash = dir ? strrchr(dir, '/') : NULL;
    if (slash) slash[slash == dir] = '\0';   /* "/a.prof": the directory is "/" */
    const bool ok = slash && access(dir, W_OK) == 0;
    if (!ok) fprintf(stderr, "koruby: profile: no writable place for the app's P (%s): an AOT bake (KORUBY_PROF_FILE names another place)\n",
                     vm->prof_app ? vm->prof_app : "-e or stdin");
    free(dir);
    return ok;
}

/* AOT bake: the program AST + every *user* method body (each is its own entry —
 * call sites dispatch through body->head.dispatcher at runtime). */
static double korb_pg_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static double korb_pg_child_cpu(void) { struct rusage u; getrusage(RUSAGE_CHILDREN, &u); return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6; }

/* A D bake marks every body first (D changes H) and publishes the app's P only once the SDs with D are built and bound:
 * a failed or cut bake leaves the previous P, whose SDs the code store still has (it only grows). */
static void
bake_code_store(CTX *c, NODE *ast)
{
    struct korb_vm *const vm = c->vm;
    const double t0 = korb_pg_now();
    const bool pg = korb_prof_bake_on(vm) && korb_prof_app_writable(vm);
    const uint32_t from = bake_from(), cnt = code_repo_count();
    uint32_t ncount = 0, nkind = 0;
    struct korb_prof_mark *const m = pg ? korb_prof_mark_range(vm, vm->prof, from, cnt, &ncount, &nkind) : NULL;
    korb_cs_compile(ast);
    for (uint32_t i = from; i < cnt; i++) {
        if (code_repo_skip_specialize_at(i)) continue;
        korb_cs_compile(code_repo_body_at(i));
    }
    const double t1 = korb_pg_now(), u1 = korb_pg_child_cpu();

    char extra_cflags[2048];
    koruby_extra_cflags(extra_cflags, sizeof(extra_cflags));
    setenv("ASTRO_EXTRA_LDFLAGS", "-Wl,-Bsymbolic", 0);
    const bool built = astro_cs_build_ok(extra_cflags);
    const bool loaded = astro_cs_reload_ok();
    if (pg) {
        uint32_t nmarked = 0, nbound = 0;
        for (uint32_t i = from; i < cnt; i++)
            if (m[i - from].marks) { nmarked++; nbound += astro_cs_load(code_repo_body_at(i), NULL); }
        if (OPTION.verbose || getenv("KORUBY_PROFILE_VERBOSE"))
            fprintf(stderr, "koruby: profile bake: counted children %u, kind sites %u\n", ncount, nkind);
        korb_prof_report('B', m, from, cnt);
        free(m);
        if (built && loaded && nbound == nmarked) (void)korb_prof_app_publish(vm->prof, vm->prof_app);
        else fprintf(stderr, "koruby: profile: bake failed (build %s, load %s, bodies with D bound %u of %u): %s left as it was\n",
                     built ? "ok" : "failed", loaded ? "ok" : "failed", nbound, nmarked, vm->prof_app);
    }
    else if (built && loaded && vm->prof_app) korb_prof_app_drop(vm->prof_app, vm->prof_app_key);
    if (OPTION.verbose)   /* the bake's cost, C emission and the store's make */
        fprintf(stderr, "koruby: bake-time: emit %.2f s (at load %.2f s, at exit %.2f s), make %.2f s wall, %.2f s cpu\n",
                c->vm->pg_emit_s + (t1 - t0), c->vm->pg_emit_s, t1 - t0, korb_pg_now() - t1, korb_pg_child_cpu() - u1);
}

/* Load-time specialization for a file loaded AFTER startup (require /
 * require_relative / eval-string), whose AST is parsed at runtime.  Called by
 * the require path once the file is parsed and its offsets are finalized (so the
 * structural hashes used below are correct — see node.c::OPTIMIZE for why binding
 * must not happen earlier, inside ALLOC).  `repo_from` = code_repo_count() taken
 * just BEFORE the file was parsed, so [repo_from, count) are exactly the bodies
 * this file registered.
 *
 *   - consuming run (default / hybrid / --compiled-only): bind the file's AST +
 *     new bodies to already-baked SDs (astro_cs_load) so require'd code runs on
 *     compiled dispatchers instead of the interpreter.
 *   - producing run (--aot-compile / --pg-compile): compile the file's entries
 *     NOW (emit SD_<hash>.c → build → reload) and then bind.  Baking at load —
 *     rather than only in the end-of-run bake_code_store — means the store grows
 *     as files load and survives an early exit / uncaught exception (main()
 *     returns before bake_code_store on an uncaught raise).  astro_cs_reload is
 *     dlclose-free (generation-unique .so), so rebinding mid-run is safe:
 *     dispatchers already pointing into an older generation stay valid.
 *
 * No-op under --plain (ignore all compiled code) and when no store is loadable. */
static void koruby_instantiate_sds(NODE *ast, uint32_t from);

/* ensure_preload's child (--preload-bake), at its exit: what the boot registered after the prelude (as a program's
 * bake does) into its store, which ASTRO_CS_STORE_DIR made preload_store, then build it.  The prelude was emitted
 * before it ran, the boot's files as they loaded. */
static void
bake_preload(void)
{
    for (uint32_t i = g_prelude_repo_count; i < code_repo_count(); i++) {
        if (code_repo_skip_specialize_at(i)) continue;
        astro_cs_compile(code_repo_body_at(i), NULL);
    }
    char cflags[2048];
    koruby_extra_cflags(cflags, sizeof(cflags));
    setenv("ASTRO_EXTRA_LDFLAGS", "-Wl,-Bsymbolic", 0);
    astro_cs_build(cflags);
}

/* A producing run builds its store once, on whichever way main() ends (normal end,
 * exit, uncaught exception, signal): the files it loaded were only emitted. */
static void
bake_at_exit(CTX *c, NODE *ast)
{
#ifndef KORUBY_EMBED
    if (OPTION.preload_bake) { bake_preload(); return; }
    if (c->vm->prof) korb_prof_exit(c->vm, c->vm->prof, ast);
    if (!(OPTION.aot_compile || OPTION.pg_compile)) return;
    bake_code_store(c, ast);
    if (OPTION.verbose)
        fprintf(stderr, "koruby: aot: baked program + %u method bodies\n", code_repo_count());
#else
    (void)ast;
#endif
}

/* EXPERIMENT EVALBIND (idea koruby-pg-eval-bodies-bind): a binding eval's bodies under PGO.  A collecting run counts them
 * like a file's; a run of the app with its P binds the ones P counted KORUBY_EVALBIND_MIN (100) entries or more of (the
 * bake's exit made their SDs: they are repo rows, and got D by the same record).  Binding costs a body's weave, which a
 * string evaluated once never pays back.  The others, and every one without P (AOT), stay on the interpreter. */
static void
korb_eval_bodies_pg(CTX *c, uint32_t repo_from)
{
    struct korb_vm *const vm = c->vm;
    if (!vm->prof || vm->boot_repo_end == 0 || getenv("KORUBY_EVALBIND_OFF")) return;   /* the boot's (a gemspec's eval) get no D, as its files */
    if (OPTION.plain) { korb_prof_install(NULL, repo_from); return; }
    if (OPTION.baking) return;   /* bake_code_store marks and compiles the rows alive at exit */
    const uint32_t to = code_repo_count();
    struct korb_prof_mark *const pm = korb_prof_bind_range(vm, repo_from, to);
    if (!pm) return;
    const char *const me = getenv("KORUBY_EVALBIND_MIN");
    const uint64_t min = me && *me ? strtoull(me, NULL, 10) : 100;
    astro_hash_memo_begin();
    for (uint32_t i = repo_from; i < to; i++) {
        if (!pm[i - repo_from].r || korb_prof_rec_calls(pm[i - repo_from].r) < min) continue;
        if (OPTION.bind_lazy) korb_lazy_add(vm, code_repo_body_at(i), &pm[i - repo_from], false);
        else korb_bind_body(code_repo_body_at(i));
    }
    korb_hash_memo_done();
    korb_prof_bind_done(repo_from, to, pm);
    koruby_instantiate_sds(NULL, repo_from);
}

void
korb_load_time_specialize(CTX *c, NODE *ast, uint32_t repo_from, const char *file)
{
    (void)file;
    if (ast == NULL) { korb_eval_bodies_pg(c, repo_from); return; }   /* a binding eval's bodies: AOT neither bakes nor binds them */
#if KORB_BONSAI_TRACE
    if (ast != NULL) korb_bonsai_graft(c, ast, repo_from, file);
#endif
    if (OPTION.plain) {
        if (c->vm->prof) korb_prof_install(NULL, repo_from);   /* a loaded file's top runs once: not an entry of P */
        return;
    }
    if (OPTION.aot_compile || OPTION.pg_compile || OPTION.preload_bake) {
        if (korb_prof_bake_on(c->vm)) {   /* the bodies get D and bake at exit; the top has none and bakes now, as a run binds it */
            korb_cs_compile(ast);
            return;
        }
        /* Emit only; the run's exit builds once (bake_at_exit).  Building + reloading
         * here relinked every SD so far per loaded file (O(files x SDs)) and kept each
         * .so generation mapped: rubocop's bake reached 61 GB and addressable's never
         * finished.  The producing run itself does not need compiled code. */
        const double t0 = korb_pg_now();
        if (ast != NULL) korb_cs_compile(ast);
        for (uint32_t i = repo_from; i < code_repo_count(); i++) {
            if (code_repo_skip_specialize_at(i)) continue;
            korb_cs_compile(code_repo_body_at(i));
        }
        c->vm->pg_emit_s += korb_pg_now() - t0;
        return;
    }

    const uint32_t to = code_repo_count();
    struct korb_prof_mark *pm = NULL;
    bool top = false;
    if (c->vm->prof) {   /* the top before D: its H covers its bodies', and a D bake compiled it at load, before any D */
        astro_hash_memo_begin();
        top = astro_cs_load(ast, NULL);
        astro_hash_memo_end();
        pm = korb_prof_bind_range(c->vm, repo_from, to);
    }
    astro_hash_memo_begin();
    if (!c->vm->prof) top = astro_cs_load(ast, NULL);
    if (top && c->vm->lazy) c->vm->lazy->top_bound++;
    for (uint32_t i = repo_from; i < to; i++) {
        if (OPTION.bind_lazy) korb_lazy_add(c->vm, code_repo_body_at(i), pm ? &pm[i - repo_from] : NULL, false);
        else korb_bind_body(code_repo_body_at(i));
    }
    korb_hash_memo_done();
    korb_prof_bind_done(repo_from, to, pm);
    koruby_instantiate_sds(ast, repo_from);
}

/* --compiled-only poison: a body that was NOT swapped to a baked SD gets this
 * dispatcher.  Reaching it means an *avoidable* interpreter dispatch would run —
 * an AOT compile-miss.  Report which body + abort.  Installed only at startup
 * (in swap_in_cached_sds), so normal execution pays nothing: the dispatch site
 * is the same indirect call either way, with no per-call branch.
 *
 * @noinline body roots (a method/lambda whose whole body is a single
 * node_make_proc / node_class / node_module) are *compile-exempt*: their entry
 * operand is a per-process NODE* that the SD machinery can't bake as a literal
 * (needs reload-time fixup — an unimplemented framework feature), so they
 * legitimately run on the interpreter and are NOT poisoned.  Without this
 * exemption any real program with a class or proc would false-positive. */
static RESULT
korb_poison_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    (void)c; (void)slots;
    const char *name = "(program root)";
    for (uint32_t i = 0; i < code_repo_count(); i++)
        if (code_repo_body_at(i) == n) { name = code_repo_name_at(i); break; }
    fprintf(stderr,
            "koruby: --compiled-only: AOT compile-miss — interpreter "
            "dispatch reached for body '%s' (node %s); it was not baked "
            "(hash mismatch or not specialized).\n",
            name, n->head.kind ? n->head.kind->default_dispatcher_name : "?");
    fflush(stderr);
    exit(7);   /* harness convention: 7 = interpreter fallback occurred */
}

/* Cached-SD swap: patch the program root + every method body whose hash
 * matches a baked SD.  Returns the number of swapped dispatchers (gate
 * diagnostic: "bare --aot-compile bakes nothing" must stay caught).  In
 * --compiled-only mode, any body that does NOT match a baked SD is poisoned
 * (no normal-execution overhead — this is a one-time startup pass). */
static unsigned int
swap_in_cached_sds(CTX *c, NODE *ast)
{
    unsigned int swaps = 0;
    const uint32_t pfrom = g_prelude_repo_count, pto = code_repo_count();
    struct korb_prof_mark *const pm = korb_prof_bind_range(c->vm, pfrom, pto);
    astro_hash_memo_begin();   /* a class body's hash covers its methods': each node once */
    if (astro_cs_load(ast, NULL)) { swaps++; if (c->vm->lazy) c->vm->lazy->top_bound++; }
    else if (OPTION.compiled_only && !ast->head.flags.no_inline) ast->head.dispatcher = korb_poison_dispatch;
    for (uint32_t i = 0; i < code_repo_count(); i++) {
        NODE *body = code_repo_body_at(i);
        if (OPTION.bind_lazy) { korb_lazy_add(c->vm, body, pm && i >= pfrom && i < pto ? &pm[i - pfrom] : NULL, OPTION.compiled_only); continue; }
        if (korb_bind_body(body)) swaps++;
        else if (OPTION.compiled_only && !body->head.flags.no_inline) body->head.dispatcher = korb_poison_dispatch;
    }
    korb_hash_memo_done();
    korb_prof_bind_done(pfrom, pto, pm);
    return swaps;
}

/* Loader path (astro_cs_instantiate) policy — KORUBY_INSTANTIATE=
 *   all       every body bound to a baked SD, run or not (upper bound)
 *   first     instantiate a body the first time it is dispatched, via a
 *             one-shot trampoline; bodies that never run cost nothing
 *   boot      second while the boot runs (rubygems ...), first from the main script on (koruby_boot_weave_end)
 *   second    the same, but on the second dispatch: one bit in head.hash_opt
 *             says "seen once", so a body that runs exactly once (46% of the
 *             ones that run at all, on optcarrot) is never woven
 *   hot[:N]   count body invocations through a trampoline for the first N
 *             dispatches (default 200000), then instantiate the bodies with at
 *             least KORUBY_HOT_RATIO (default 0.005) of them and drop the
 *             trampolines.  The count lives in head.hash_opt (unused in M0). */
enum korb_inst_mode { KORB_INST_OFF, KORB_INST_ALL, KORB_INST_FIRST, KORB_INST_SECOND, KORB_INST_HOT, KORB_INST_BOOT };

static enum korb_inst_mode
korb_inst_mode(void)
{
    const char *const m = getenv("KORUBY_INSTANTIATE");
    // unset = boot.  "0" = no weaving; "legacy" = the default before boot (off, first for a loader-only store, which has no dispatchers to fall back on).
    if (!m || !m[0]) return KORB_INST_BOOT;
    if (strcmp(m, "0") == 0) return KORB_INST_OFF;
    if (strcmp(m, "legacy") == 0) return astro_cs_is_loader_only() ? KORB_INST_FIRST : KORB_INST_OFF;
    if (strncmp(m, "hot", 3) == 0)          return KORB_INST_HOT;
    if (strcmp(m, "first") == 0)            return KORB_INST_FIRST;
    if (strcmp(m, "second") == 0)           return KORB_INST_SECOND;
    if (strcmp(m, "boot") == 0)             return KORB_INST_BOOT;
    return KORB_INST_ALL;
}
struct korb_hot_ent { NODE *n; node_dispatcher_func_t orig; bool seen; };
static struct {
    struct korb_hot_ent *v; uint32_t n, capa;
    /* NODE* -> v の添字+1 (0 = 空).  ポインタを持つと korb_hot_add の realloc で
     * 全エントリがダングリングになる (arm 後に追加されると実際に起きる)。 */
    uint32_t *tab; uint32_t mask;
    node_dispatcher_func_t tramp;                /* arm 済みなら、後から足すノードにも被せる */
    uint64_t total, limit;
    bool active;
} g_hot;

static struct korb_hot_ent *
korb_hot_find(const NODE *n)
{
    uint32_t h = (uint32_t)(((uintptr_t)n >> 4) * 2654435761u) & g_hot.mask;
    for (;;) {
        const uint32_t i = g_hot.tab[h];
        if (i == 0) return NULL;
        if (g_hot.v[i - 1].n == n) return &g_hot.v[i - 1];
        h = (h + 1) & g_hot.mask;
    }
}

/* v[i] を表に入れる (表は必ず空きがある状態で呼ぶ)。 */
static void
korb_hot_tab_put(uint32_t i)
{
    uint32_t h = (uint32_t)(((uintptr_t)g_hot.v[i].n >> 4) * 2654435761u) & g_hot.mask;
    while (g_hot.tab[h]) h = (h + 1) & g_hot.mask;
    g_hot.tab[h] = i + 1;
}

/* 全体を作り直す (初回 arm と、負荷率が上がったとき)。 */
static void
korb_hot_tab_build(void)
{
    uint32_t sz = 256;
    while (sz < g_hot.n * 2) sz *= 2;
    free(g_hot.tab);
    g_hot.tab = calloc(sz, sizeof(*g_hot.tab));
    if (!g_hot.tab) { fprintf(stderr, "koruby: out of memory (hot table)\n"); abort(); }
    g_hot.mask = sz - 1;
    for (uint32_t i = 0; i < g_hot.n; i++) korb_hot_tab_put(i);
}

static void korb_hot_finish(CTX *c);

static RESULT
korb_hot_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    const node_dispatcher_func_t orig = korb_hot_find(n)->orig;   /* before finish(): it drops the tables */
    n->head.hash_opt++;
    if (++g_hot.total == g_hot.limit) korb_hot_finish(c);
    return (*orig)(c, n, slots);
}

/* One-shot: weave this body now that it has actually been reached. */
static RESULT
korb_first_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    /* reached again through a cache that still holds the trampoline: already woven */
    if (UNLIKELY(n->head.dispatcher != korb_first_dispatch)) return (*n->head.dispatcher)(c, n, slots);
    n->head.dispatcher = korb_hot_find(n)->orig;   /* drop the trampoline first */
    if (!astro_cs_instantiate(n)                   /* installs the instance on success */
        && OPTION.compiled_only && !n->head.flags.no_inline
        && n->head.dispatcher == n->head.kind->default_dispatcher) {
        /* Nothing to fall back on but the interpreter, which is exactly what
         * --compiled-only forbids.  A pool SD (mixed store) is a fine fallback,
         * so the test is the restored dispatcher, not the store's kind. */
        n->head.dispatcher = korb_poison_dispatch;
    }
    /* No method_serial bump: a fat cache that still holds the trampoline comes back
     * above and is forwarded.  Bumping emptied every cache once per body, and each
     * refill searched the global table: 30k_ifelse's AOT warm-up took 30x the
     * interpreter (35.8 → 8.9 s per iteration as the bodies got woven). */
    return (*n->head.dispatcher)(c, n, slots);
}

// Weave on the second visit: the first one only sets the bit.  Cheap because
// the trampoline is already there; a body just keeps it for one more dispatch.
static RESULT
korb_second_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    if (UNLIKELY(n->head.dispatcher != korb_second_dispatch)) return (*n->head.dispatcher)(c, n, slots);   /* see korb_first_dispatch */
    struct korb_hot_ent *const e = korb_hot_find(n);
    if (n->head.hash_opt == 0) {                   // seen once, stay a trampoline
        n->head.hash_opt = 1;
        return (*e->orig)(c, n, slots);
    }
    n->head.hash_opt = 0;
    n->head.dispatcher = e->orig;
    if (!astro_cs_instantiate(n)
        && OPTION.compiled_only && !n->head.flags.no_inline
        && n->head.dispatcher == n->head.kind->default_dispatcher) {
        n->head.dispatcher = korb_poison_dispatch;
    }
    return (*n->head.dispatcher)(c, n, slots);     /* no serial bump, as in first */
}

// Boot: the first visit runs on the interpreter (a body the boot reaches once is never woven), the second weaves.
// The mark is in the table row, not head.hash_opt (a PGSD's Hopt).
static RESULT
korb_boot_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    if (UNLIKELY(n->head.dispatcher != korb_boot_dispatch)) return (*n->head.dispatcher)(c, n, slots);   /* see korb_first_dispatch */
    struct korb_hot_ent *const e = korb_hot_find(n);
    if (!e->seen) { e->seen = true; return (*e->orig)(c, n, slots); }
    n->head.dispatcher = korb_first_dispatch;
    return korb_first_dispatch(c, n, slots);
}

static void
korb_hot_add(NODE *n)
{
    if (g_hot.n == g_hot.capa) {
        g_hot.capa = g_hot.capa ? g_hot.capa * 2 : 256;
        g_hot.v = realloc(g_hot.v, sizeof(*g_hot.v) * g_hot.capa);
        if (!g_hot.v) { fprintf(stderr, "koruby: out of memory (hot table)\n"); abort(); }
    }
    g_hot.v[g_hot.n].n = n;
    g_hot.v[g_hot.n].orig = n->head.dispatcher;
    g_hot.v[g_hot.n].seen = false;
    g_hot.n++;
    /* arm 済みの後に足されたノードも、トランポリンと表の両方に載せる。
     * (載せ忘れると korb_hot_find が NULL を返して first_dispatch で落ちる) */
    if (g_hot.active) {
        n->head.dispatcher = g_hot.tramp;
        if ((g_hot.mask + 1) < g_hot.n * 2) korb_hot_tab_build();
        else korb_hot_tab_put(g_hot.n - 1);
    }
}

/* Build the lookup table and install the trampolines (after all adds: the
 * entry array must not move once trampolines hand out pointers into it). */
/* EXPERIMENT acct48: the weave trampoline now armed (NULL = none), the one dispatcher a site must not bind to. */
node_dispatcher_func_t
korb_hot_tramp(void)
{
    return g_hot.active ? g_hot.tramp : NULL;
}

/* Major GC: the bodies in units about to go leave the table (finish writes every row's dispatcher back; a later
 * body may get the same address and would find the old row's). */
void
korb_hot_purge_dead(struct korb_node_arena *const na)
{
    uint32_t w = 0;
    for (uint32_t i = 0; i < g_hot.n; i++) if (!korb_node_dead_p(na, g_hot.v[i].n)) g_hot.v[w++] = g_hot.v[i];
    if (w == g_hot.n) return;
    g_hot.n = w;
    if (g_hot.tab) korb_hot_tab_build();
}

static void
korb_hot_arm(const node_dispatcher_func_t tramp)
{
    g_hot.tramp = tramp;
    korb_hot_tab_build();
    for (uint32_t i = 0; i < g_hot.n; i++) g_hot.v[i].n->head.dispatcher = tramp;
    g_hot.active = true;
}

static int
korb_hot_cmp(const void *a, const void *b)
{
    const uint64_t ca = (*(const struct korb_hot_ent *const *)a)->n->head.hash_opt;
    const uint64_t cb = (*(const struct korb_hot_ent *const *)b)->n->head.hash_opt;
    return ca < cb ? 1 : ca > cb ? -1 : 0;
}

static void
korb_hot_finish(CTX *c)
{
    if (!g_hot.active) return;
    g_hot.active = false;
    const char *const r = getenv("KORUBY_HOT_RATIO");
    const double ratio = r && r[0] ? atof(r) : 0.005;
    const uint64_t min = (uint64_t)((double)g_hot.total * ratio);
    for (uint32_t i = 0; i < g_hot.n; i++) g_hot.v[i].n->head.dispatcher = g_hot.v[i].orig;
    /* Sort an index: live trampoline activations may still point into g_hot.v. */
    struct korb_hot_ent **const idx = malloc(sizeof(*idx) * g_hot.n);
    if (!idx) abort();
    for (uint32_t i = 0; i < g_hot.n; i++) idx[i] = &g_hot.v[i];
    qsort(idx, g_hot.n, sizeof(*idx), korb_hot_cmp);
    uint32_t ni = 0;
    for (uint32_t i = 0; i < g_hot.n; i++) {
        NODE *const n = idx[i]->n;
        if (n->head.hash_opt < min || n->head.hash_opt == 0) break;
        if (astro_cs_instantiate(n)) ni++;
        if (OPTION.verbose)
            fprintf(stderr, "koruby: hot: %s calls=%llu -> %s\n", n->head.dispatcher_name,
                    (unsigned long long)n->head.hash_opt, n->head.dispatcher == idx[i]->orig ? "pool" : "instance");
    }
    free(idx);
    for (uint32_t i = 0; i < g_hot.n; i++) g_hot.v[i].n->head.hash_opt = 0;
    korb_dispatchers_swapped(c->vm);       /* fat inline caches hold the old dispatchers */
    if (OPTION.verbose) {
        uint32_t nn, nf; size_t nb;
        astro_cs_instantiate_stats(&nn, &nf, &nb);
        fprintf(stderr, "koruby: hot: %llu dispatches counted, %u/%u bodies instantiated (%zu KB), %u failed\n",
                (unsigned long long)g_hot.total, ni, g_hot.n, nb >> 10, nf);
    }
}

static void
koruby_instantiate_sds(NODE *ast, uint32_t from)
{
    const enum korb_inst_mode mode = korb_inst_mode();
    if (mode == KORB_INST_OFF) return;
    const bool defer = mode != KORB_INST_ALL;      /* hot / first go through a trampoline */
    if (mode == KORB_INST_HOT && g_hot.limit == 0) {
        const char *const m = getenv("KORUBY_INSTANTIATE");
        g_hot.limit = m[3] == ':' ? strtoull(m + 4, NULL, 10) : 200000;
    }
    if (ast && ast->head.flags.is_specialized) { if (defer) korb_hot_add(ast); else astro_cs_instantiate(ast); }
    for (uint32_t i = from; i < code_repo_count(); i++) {
        NODE *const body = code_repo_body_at(i);
        if (!body->head.flags.is_specialized) continue;
        if (defer) korb_hot_add(body); else astro_cs_instantiate(body);
    }
}

/* A node synthesized at runtime (attr_reader's entry): bind it to an already
 * baked SD and instantiate it the way a parsed body is.  Under --aot-compile it
 * is baked by the end-of-run bake_code_store via the code repo. */
void
korb_synth_node_ready(const struct korb_vm *vm, NODE *n)
{
    if (OPTION.plain) return;
    struct korb_prof_mark m = { NULL, 0 };
    if (vm->prof && !OPTION.baking) {   /* the same rule as a body the bake marks at exit: by its row in the repo */
        uint32_t i = code_repo_count();
        while (i > 0 && code_repo_body_at(i - 1) != n) i--;
        if (i > 0 && korb_prof_body_ok(vm, i - 1)) m.r = korb_prof_find_rec(vm, vm->prof, n);
        if (m.r) m.marks = (uint32_t)korb_prof_apply(vm, vm->prof, n, m.r, NULL, NULL);
    }
    if (OPTION.bind_lazy) { korb_lazy_add(vm, n, &m, false); return; }
    korb_bind_body(n);
    if (m.r) korb_prof_check_lines('R', &m, n, 0, 1);
    koruby_instantiate_sds(n, code_repo_count());
}
/* KORUBY_BIND=lazy: startup / load put D on (a top's H covers its bodies' D, and a top binds at once) and give each body
 * korb_bind_first_dispatch; its first run computes H, binds SD_<H> (or restores its dispatcher) and goes on. */
static uint32_t korb_lazy_slot(const NODE *n, uint32_t mask) { return (uint32_t)(((uintptr_t)n >> 4) * 2654435761u) & mask; }
static struct korb_lazy_ent *
korb_lazy_find(const struct korb_lazy_bind *lb, const NODE *n)
{
    if (!lb->tab) return NULL;
    for (uint32_t h = korb_lazy_slot(n, lb->mask); lb->tab[h]; h = (h + 1) & lb->mask)
        if (lb->v[lb->tab[h] - 1].n == n) return &lb->v[lb->tab[h] - 1];
    return NULL;
}
static void
korb_lazy_rehash(struct korb_lazy_bind *lb)
{
    uint32_t sz = 1024;
    while (sz < lb->n * 2 + 2) sz *= 2;
    free(lb->tab);
    lb->tab = calloc(sz, sizeof(*lb->tab));
    if (!lb->tab) { fprintf(stderr, "koruby: out of memory (lazy bind)\n"); abort(); }
    lb->mask = sz - 1;
    for (uint32_t i = 0; i < lb->n; i++) {
        uint32_t h = korb_lazy_slot(lb->v[i].n, lb->mask);
        while (lb->tab[h]) h = (h + 1) & lb->mask;
        lb->tab[h] = i + 1;
    }
}
static void
korb_lazy_add(const struct korb_vm *vm, NODE *n, const struct korb_prof_mark *m, bool poison)
{
    struct korb_lazy_bind *const lb = vm->lazy;
    if (n->head.dispatcher == korb_bind_first_dispatch || n->head.flags.is_specialized) return;   /* a repo duplicate, or bound */
    struct korb_lazy_ent *e = korb_lazy_find(lb, n);   /* a purged body's address reused */
    if (!e) {
        if (lb->n == lb->capa) {
            lb->capa = lb->capa ? lb->capa * 2 : 1024;
            lb->v = realloc(lb->v, sizeof(*lb->v) * lb->capa);
            if (!lb->v) { fprintf(stderr, "koruby: out of memory (lazy bind)\n"); abort(); }
        }
        e = &lb->v[lb->n++];
        e->n = n;
        if ((lb->mask + 1) < lb->n * 2) korb_lazy_rehash(lb);
        else {
            uint32_t h = korb_lazy_slot(n, lb->mask);
            while (lb->tab[h]) h = (h + 1) & lb->mask;
            lb->tab[h] = lb->n;
        }
    }
    e->orig = n->head.dispatcher;
    e->r = m ? m->r : NULL;
    e->marks = m ? m->marks : 0;
    e->poison = poison;   /* --compiled-only poisons what startup binds, as eager does (not a loaded file's bodies) */
    n->head.dispatcher = korb_bind_first_dispatch;
}
/* No cache flush: an inline cache calls ic->body->head.dispatcher, and korb_entry_call never binds a call to this one. */
RESULT
korb_bind_first_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    if (UNLIKELY(n->head.dispatcher != korb_bind_first_dispatch)) return (*n->head.dispatcher)(c, n, slots);   /* a saved pointer */
    if (UNLIKELY(korb_pa_unbuilt_p(n))) korb_pa_ready(n);   /* the SD reads the body */
    struct korb_lazy_bind *const lb = c->vm->lazy;
    const struct korb_lazy_ent e = *korb_lazy_find(lb, n);   /* a copy: instantiation below may add entries */
    n->head.dispatcher = e.orig;
    lb->ran++;
    astro_hash_memo_begin();
    const bool ok = korb_bind_body(n);
    korb_hash_memo_done();
    if (ok) { lb->bound++; koruby_instantiate_sds(n, code_repo_count()); }
    else if (e.poison && !n->head.flags.no_inline) n->head.dispatcher = korb_poison_dispatch;
    if (e.r) { const struct korb_prof_mark k = { e.r, e.marks }; korb_prof_check_lines('R', &k, n, 0, 1); }
    return (*n->head.dispatcher)(c, n, slots);
}
/* ------------------------------------------------------------------ prelude_ast.so's lazy bodies
 * A method body (and the rows inside it) starts as a placeholder at its node's size: kind korb_pa_lazy_kind, the bake's
 * hash, the VM in head.pool, its body's number in head.hash_opt, its size in head.nholes.  The first use (a call, a bind,
 * a walk, any kind function) runs that body's builder, which makes the same nodes in place (korb_pa_place). */
static void
korb_pa_build(struct korb_vm *const vm, const uint32_t b)
{
    if (vm->pa_built[b]) return;
    vm->pa_built[b] = 1;
    vm->pa_nbuilt++;
    CTX *const c = vm->ctx;
    const uint32_t *const ids = vm->emb_ids;
    vm->emb_ids = vm->pa_ids;
    struct korb_node_unit *const prev = korb_node_unit_reopen(vm->node_arena, vm->pa_in);
    (*vm->pa_body)(c, b);
    korb_node_unit_restore(vm->node_arena, prev);
    vm->emb_ids = ids;
}
static bool
korb_pa_above_fn(NODE *const n, void *const a)
{
    (void)a;
    const bool d = n->head.flags.pa_above;   /* korb_node_walk built a placeholder before this */
    n->head.flags.pa_above = false;
    return d;
}
void
korb_pa_ready(NODE *const n)
{
    if (n->head.kind == &korb_pa_lazy_kind) korb_pa_build((struct korb_vm *)(uintptr_t)n->head.pool, (uint32_t)n->head.hash_opt);
    else if (n->head.flags.pa_above) korb_node_walk(n, korb_pa_above_fn, NULL);
}
NODE *
korb_pa_hole(struct korb_vm *const vm, const size_t size, const uint32_t body)
{
    NODE *const n = korb_node_alloc_raw(vm->node_arena, size);
    n->head.kind = &korb_pa_lazy_kind;
    n->head.dispatcher = korb_pa_lazy_dispatch;
    n->head.dispatcher_name = "korb_pa_lazy_dispatch";
    n->head.pool = (const astro_hole_t *)(const void *)vm;
    n->head.hash_opt = body;
    n->head.nholes = (uint32_t)size;
    return n;
}
/* the builder made the placeholder's node: the dispatcher it had is lazy bind's, or its own */
void
korb_pa_filled(struct korb_vm *const vm, NODE *const n, const node_dispatcher_func_t was)
{
    n->head.hash_opt = 0;
    n->head.flags.pa_above = false;
    if (was == korb_bind_first_dispatch) {
        struct korb_lazy_ent *const e = vm->lazy ? korb_lazy_find(vm->lazy, n) : NULL;
        if (e == NULL) { fprintf(stderr, "[BUG] korb_pa_filled: a lazy bind row it does not have\n"); abort(); }
        e->orig = n->head.dispatcher;
        n->head.dispatcher = korb_bind_first_dispatch;
    } else if (was != korb_pa_lazy_dispatch) {
        fprintf(stderr, "[BUG] korb_pa_filled: a placeholder was given dispatcher %p\n", (void *)(uintptr_t)was);
        abort();
    } else if (vm->pa_plain) {
        astro_hash_memo_begin();
        astro_cs_load(n, NULL);
        astro_hash_memo_end();
    }
}
/* the bake's hashes of a body built after koruby_pa_hash_now */
void
korb_pa_hash_ids(const struct korb_vm *const vm, NODE *const *const nodes, const uint64_t *const hv, const uint32_t *const hok,
                 const uint32_t *const ids, const uint32_t n)
{
    if (!vm->pa_hashed) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t k = ids[i];
        if (!((hok[k / 32] >> (k % 32)) & 1u)) continue;
        nodes[k]->head.hash_value = hv[k];
        nodes[k]->head.flags.has_hash_value = true;
    }
}
static void
korb_pa_build_all(struct korb_vm *const vm)
{
    for (uint32_t b = 0; b < vm->pa_nbodies; b++) korb_pa_build(vm, b);
}
/* a placeholder, or (--plain) a row whose SD reaches one: build, then on as the node would have gone */
RESULT
korb_pa_lazy_dispatch(CTX *c, NODE *n, korb_value *slots)
{
    if (UNLIKELY(n->head.dispatcher != korb_pa_lazy_dispatch)) return (*n->head.dispatcher)(c, n, slots);   /* a saved pointer */
    korb_pa_ready(n);
    if (n->head.dispatcher == korb_pa_lazy_dispatch) {   /* a row over the body: its own SD now */
        n->head.dispatcher = n->head.kind->default_dispatcher;
        if (c->vm->pa_plain) {
            astro_hash_memo_begin();
            astro_cs_load(n, NULL);
            astro_hash_memo_end();
        }
    }
    return (*n->head.dispatcher)(c, n, slots);
}
static node_hash_t korb_pa_k_hash(NODE *n) { korb_pa_ready(n); return (*n->head.kind->hash_func)(n); }
static void korb_pa_k_spec(FILE *fp, NODE *n, bool p) { korb_pa_ready(n); (*n->head.kind->specializer)(fp, n, p); }
static void korb_pa_k_dump(FILE *fp, NODE *n, bool o) { korb_pa_ready(n); (*n->head.kind->dumper)(fp, n, o); }
static void korb_pa_k_replace(NODE *p, NODE *o, NODE *x) { korb_pa_ready(p); (*p->head.kind->replacer)(p, o, x); }
static void korb_pa_k_emit(FILE *fp, NODE *n) { korb_pa_ready(n); (*n->head.kind->emit_ast)(fp, n); }
static void korb_pa_k_walk(NODE *n, node_walk_fn_t fn, void *a) { korb_pa_ready(n); (*n->head.kind->walk_func)(n, fn, a); }
static void korb_pa_k_label(FILE *fp, NODE *n, const struct korb_vm *vm) { korb_pa_ready(n); (*n->head.kind->label_func)(fp, n, vm); }
static void korb_pa_k_prof(NODE *n, struct korb_prof_walk *w) { korb_pa_ready(n); (*n->head.kind->prof_func)(n, w); }
const struct NodeKind korb_pa_lazy_kind = {
    .default_dispatcher_name = "korb_pa_lazy_dispatch",
    .default_dispatcher = korb_pa_lazy_dispatch,
    .slot_count = 0,
    .hash_func = korb_pa_k_hash,
    .specializer = korb_pa_k_spec,
    .dumper = korb_pa_k_dump,
    .replacer = korb_pa_k_replace,
    .emit_ast = korb_pa_k_emit,
    .walk_func = korb_pa_k_walk,
    .label_func = korb_pa_k_label,
    .prof_func = korb_pa_k_prof,
};
/* At exit: the counts, and ASTRO_AOT_STRICT's check, which lazy makes over the tops and the bodies that ran */
static bool
korb_lazy_strict_failed(const struct korb_vm *vm)
{
#ifdef KORUBY_CFN_CHECK
    if (getenv("KORUBY_CFN_CHECK_REPORT")) fprintf(stderr, "koruby: cfn check: %llu hits compared, no mismatch\n", (unsigned long long)vm->cfn_checked);
#endif
    korb_ahc_report(vm);
    const struct korb_lazy_bind *const lb = vm->lazy;
    if (!lb || OPTION.baking) return false;
    if (OPTION.verbose || getenv("KORUBY_PROFILE_VERBOSE"))
        fprintf(stderr, "koruby: lazy bind: tops bound %u, bodies waiting %u, ran %u, bound %u, not bound %u\n",
                lb->top_bound, lb->n, lb->ran, lb->bound, lb->ran - lb->bound);
    if (OPTION.verbose || getenv("KORUBY_PROFILE_VERBOSE"))
        fprintf(stderr, "koruby: prelude bodies: %u of %u lazy ones built\n", vm->pa_nbuilt, vm->pa_nbodies);
    if (!getenv("ASTRO_AOT_STRICT") || lb->top_bound + lb->bound > 0) return false;
    fprintf(stderr, "koruby: ASTRO_AOT_STRICT: no cached SD matched a top or a body that ran "
            "(hash mismatch or empty code store)\n");
    return true;
}

/* the same for a prelude method's entry: --plain keeps the prelude on preload.so's SDs too */
void
korb_synth_node_ready_core(const struct korb_vm *vm, NODE *n)
{
    if (OPTION.plain) astro_cs_load(n, NULL);
    else korb_synth_node_ready(vm, n);
}

static const char *korb_inst_label = "first";

static void
korb_first_report(void)
{
    uint32_t ni, nf; size_t nb;
    astro_cs_instantiate_stats(&ni, &nf, &nb);
    fprintf(stderr, "koruby: %s: %u/%u bodies instantiated (%zu KB), %u failed\n",
            korb_inst_label, ni, g_hot.n, nb >> 10, nf);
}

/* The main script starts: what the boot left on korb_boot_dispatch weaves at its next dispatch, as first does.
 * A site never binds to the armed trampoline (korb_hot_tramp), so every row moves to the new one. */
static void
koruby_boot_weave_end(CTX *const c)
{
    if (!g_hot.active || g_hot.tramp != korb_boot_dispatch) return;
    for (uint32_t i = 0; i < g_hot.n; i++) if (g_hot.v[i].n->head.dispatcher == korb_boot_dispatch) g_hot.v[i].n->head.dispatcher = korb_first_dispatch;
    g_hot.tramp = korb_first_dispatch;
    korb_dispatchers_swapped(c->vm);              /* fat inline caches may hold korb_boot_dispatch */
}

/* Called once after the startup swaps: arm the hot trampolines / report. */
static void
koruby_instantiate_report(void)
{
    const enum korb_inst_mode mode = korb_inst_mode();
    if (mode == KORB_INST_OFF) return;
    if (mode == KORB_INST_HOT)   { korb_hot_arm(korb_hot_dispatch); return; }
    if (mode == KORB_INST_FIRST || mode == KORB_INST_SECOND || mode == KORB_INST_BOOT) {
        korb_inst_label = mode == KORB_INST_FIRST ? "first" : mode == KORB_INST_SECOND ? "second" : "boot";
        korb_hot_arm(mode == KORB_INST_FIRST ? korb_first_dispatch : mode == KORB_INST_SECOND ? korb_second_dispatch : korb_boot_dispatch);
        if (OPTION.verbose) atexit(korb_first_report);   /* the count is only known at exit */
        return;
    }
    if (OPTION.verbose) {
        uint32_t ni, nf; size_t nb;
        astro_cs_instantiate_stats(&ni, &nf, &nb);
        fprintf(stderr, "koruby: loader: %u instances (%zu KB), %u failed\n", ni, nb >> 10, nf);
    }
}

#ifndef KORUBY_EMBED
/* ------------------------------------------------------------------ --build
 * Standalone executable.  Bake every entry (prelude + program + method bodies)
 * into the code store with the compile log on, emit _embed.c — DAG AST
 * builders whose dispatchers are pre-bound to SD_<hash>, plus startup
 * metadata — and hand the source list to the framework toolchain driver.
 * The exe rebuilds both ASTs at startup via ALLOC (symbol names re-intern
 * through the builders' CTX parameter), so it parses nothing at startup.
 *
 * KORUBY_BUILD_TARGET=wasi cross-compiles to wasm32-wasip1 with the wasi-sdk
 * (see wasi/README.md): dlopen-free, wrap bignum, emulated POSIX libs. */
/* GC backend source for the exe link — the Makefile bakes the selected
 * backend's path; default matches the default GC (copy). */
#ifndef KORUBY_GC_SRC
#define KORUBY_GC_SRC ASTRO_RUNTIME_DIR "/precise_gc/gc_copy.c"
#endif
/* sample/astrogre/naraku.mk names the same directory for the Makefile */
#define KORUBY_NARAKU_DIR KORUBY_SRC_DIR "/../astrogre/vendor/naraku"
/* wasm has no big reservation (gc_copy_gen's mmap fails): wasi/Makefile's GC_NUM = 5 = gc_copy, whatever the native GC is */
#define KORUBY_WASI_GC 5
#define KORUBY_WASI_GC_SRC ASTRO_RUNTIME_DIR "/precise_gc/gc_copy.c"

static int
koruby_do_build(CTX *c, NODE *prelude_ast, uint32_t prelude_locals,
                NODE *ast, struct astro_build_config *bcfg)
{
    const char *tgt = getenv("KORUBY_BUILD_TARGET");
    const bool wasi = tgt && strcmp(tgt, "wasi") == 0;

    /* 1. Bake all entries; the log records (hash, SD name) for the emitter.
     * The wasm store is separate: its o/ cache holds wasm32 objects, which
     * must never mix with the native ones. */
    const char *const store = wasi ? "code_store_wasi" : "code_store";
    astro_cs_init(store, KORUBY_SRC_DIR, 0);
    astro_build_begin_aot_session();
    astro_cs_compile(prelude_ast, NULL);
    astro_cs_compile(ast, NULL);
    for (uint32_t i = 0; i < code_repo_count(); i++) {
        if (code_repo_skip_specialize_at(i)) continue;
        astro_cs_compile(code_repo_body_at(i), NULL);
    }

    /* SD objects: parallel make into <store>/o/ (a compile cache shared across
     * builds); the exe links the .o files below.  For wasm the environment's
     * CC / CFLAGS override the store Makefile's native defaults. */
    static char wasi_cc[512];
    if (wasi) {
        const char *sdk = getenv("WASI_SDK");
        snprintf(wasi_cc, sizeof wasi_cc, "%s/bin/clang --target=wasm32-wasip1",
                 sdk && sdk[0] ? sdk : "wasi-sdk");
        setenv("CC", wasi_cc, 1);
        static char wasi_cflags[2048];
        snprintf(wasi_cflags, sizeof wasi_cflags,
                 "-O2 -w -I%s -I%s/wasi -I%s/prism/include -I%s"
                 " -include %s/wasi/wasi_decls.h"
                 " -D_WASI_EMULATED_MMAN -D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_PROCESS_CLOCKS -D_WASI_EMULATED_GETPID"
                 " -DKORB_WASI=1 -DKORB_BIGNUM=3 -DBARUBY_GC=%d -DASTRO_DEBUG=0",
                 KORUBY_SRC_DIR, KORUBY_SRC_DIR, KORUBY_SRC_DIR, ASTRO_RUNTIME_DIR,
                 KORUBY_SRC_DIR, KORUBY_WASI_GC);
        setenv("CFLAGS", wasi_cflags, 1);
        astro_cs_build_objs(NULL);
    } else {
        char cflags[2048];
        koruby_extra_cflags(cflags, sizeof cflags);
        astro_cs_build_objs(cflags);
    }

    /* 2. _embed.c: builders + metadata. */
    koruby_emit_set_vm(c->vm);
    const char *embed_path = "_embed.c";
    FILE *fp = fopen(embed_path, "w");
    if (!fp) { perror(embed_path); return 1; }
    astro_emit_ast_c_program_params(fp, prelude_ast, "koruby_embed_prelude_ast",
                                    "node.h", "CTX *_ectx");
    fprintf(fp, "\n");
    astro_emit_ast_c_program_params(fp, ast, "koruby_embed_program_ast",
                                    NULL, "CTX *_ectx");
    fprintf(fp, "\nconst uint32_t koruby_embed_prelude_locals = %uU;\n",
            prelude_locals);
    fprintf(fp, "const char koruby_embed_src_name[] = ");
    koruby_emit_cstr_len(fp, c->vm->script_name,
                         (uint32_t)strlen(c->vm->script_name));
    fprintf(fp, ";\n");
    fprintf(fp, "void\nkoruby_embed_setup(CTX *c)\n{\n");
    fprintf(fp, "    koruby_toplevel_locals_cnt = %uU;\n", koruby_toplevel_locals_cnt);
    fprintf(fp, "    koruby_toplevel_local_cnt = %uU;\n", koruby_toplevel_local_cnt);
    if (koruby_toplevel_local_cnt > 0) {
        fprintf(fp, "    koruby_toplevel_local_syms = korb_embed_syms(c, %uU",
                koruby_toplevel_local_cnt);
        for (uint32_t i = 0; i < koruby_toplevel_local_cnt; i++) {
            const char *nm = korb_sym_name(c->vm, koruby_toplevel_local_syms[i]);
            fprintf(fp, ", ");
            koruby_emit_cstr_len(fp, nm, (uint32_t)strlen(nm));
            fprintf(fp, ", %uU", (uint32_t)strlen(nm));
        }
        fprintf(fp, ");\n");
    } else {
        fprintf(fp, "    (void)c;\n");
    }
    fprintf(fp, "}\n");
    fclose(fp);

    /* 3. Host objects — the interpreter sources compiled for the target,
     * cached in <store>/host/ via a generated host.mk.  Each object depends
     * on this binary (its mtime moves whenever any interpreter source
     * changes), so a warm build compiles only _embed.c and links.  _embed.c
     * is startup-once ALLOC code, so -O0 keeps its (large) compile cheap. */
    {
        char mk[512];
        snprintf(mk, sizeof mk, "%s/host.mk", store);
        FILE *mf = fopen(mk, "w");
        if (!mf) { perror(mk); return 1; }
        if (wasi) {
            const char *sdk = getenv("WASI_SDK");
            fprintf(mf, "HOSTCC := %s/bin/clang --target=wasm32-wasip1\n",
                    sdk && sdk[0] ? sdk : "wasi-sdk");
            fprintf(mf,
                "HOSTCFLAGS := -O2 -w -I%s -I%s/wasi -I%s/prism/include -I%s -I%s/include"
                " -include %s/wasi/wasi_decls.h"
                " -D_WASI_EMULATED_MMAN -D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_PROCESS_CLOCKS -D_WASI_EMULATED_GETPID"
                " -DKORB_WASI=1 -DASTRO_DEBUG=0 -DKORB_BIGNUM=3 -DBARUBY_GC=%d"
                " '-DKORUBY_SRC_DIR=\"/koruby\"' '-DASTRO_RUNTIME_DIR=\"/koruby\"'"
                " '-DASTRO_PRISM_INC_DIR=\"/koruby\"'\n",
                KORUBY_SRC_DIR, KORUBY_SRC_DIR, KORUBY_SRC_DIR, ASTRO_RUNTIME_DIR, KORUBY_NARAKU_DIR,
                KORUBY_SRC_DIR, KORUBY_WASI_GC);
        } else {
            fprintf(mf, "HOSTCC := %s\n", bcfg->cc ? bcfg->cc : "cc");
            fprintf(mf,
                "HOSTCFLAGS := -O2 -w -I%s -I%s/prism/include -I%s -I%s/include"
                " -DASTRO_DEBUG=0 -DKORB_BIGNUM=%d -DBARUBY_GC=%d"
                " '-DKORUBY_SRC_DIR=\"%s\"' '-DASTRO_RUNTIME_DIR=\"%s\"'"
                " '-DASTRO_PRISM_INC_DIR=\"%s\"'\n",
                KORUBY_SRC_DIR, KORUBY_SRC_DIR, ASTRO_RUNTIME_DIR, KORUBY_NARAKU_DIR,
                KORB_BIGNUM, BARUBY_GC,
                KORUBY_SRC_DIR, ASTRO_RUNTIME_DIR, ASTRO_PRISM_INC_DIR);
        }
        char *const cwd = getcwd(NULL, 0);
        fprintf(mf, "BIN := %s/koruby\n\n", KORUBY_SRC_DIR);
        fprintf(mf, "OBJS = host/node.o host/korb_runtime.o host/parse.o host/minigmp.o"
                    " host/gc_common.o host/gc_backend.o host/main_embed.o"
                    " host/nk_next.o host/nk_head.o host/nk_info.o host/_embed.o%s\n",
                wasi ? " host/wasi_missing.o" : "");
        fprintf(mf, "all: $(OBJS)\n");
        fprintf(mf, "host:\n\tmkdir -p host\n");
        fprintf(mf, "host/%%.o: %s/%%.c $(BIN) | host\n"
                    "\t$(HOSTCC) $(HOSTCFLAGS) -c $< -o $@\n", KORUBY_SRC_DIR);
        fprintf(mf, "host/wasi_missing.o: %s/wasi/wasi_missing.c $(BIN) | host\n"
                    "\t$(HOSTCC) $(HOSTCFLAGS) -c $< -o $@\n", KORUBY_SRC_DIR);
        fprintf(mf, "host/gc_common.o: %s/precise_gc/gc_common.c $(BIN) | host\n"
                    "\t$(HOSTCC) $(HOSTCFLAGS) -c $< -o $@\n", ASTRO_RUNTIME_DIR);
        fprintf(mf, "host/gc_backend.o: %s $(BIN) | host\n"
                    "\t$(HOSTCC) $(HOSTCFLAGS) -c $< -o $@\n",
                wasi ? KORUBY_WASI_GC_SRC : KORUBY_GC_SRC);
        fprintf(mf, "host/nk_%%.o: %s/src/encoding/scheme/%%.c $(BIN) | host\n"
                    "\t$(HOSTCC) $(HOSTCFLAGS) -c $< -o $@\n", KORUBY_NARAKU_DIR);
        fprintf(mf, "host/main_embed.o: %s/main.c $(BIN) | host\n"
                    "\t$(HOSTCC) $(HOSTCFLAGS) -DKORUBY_EMBED=1 -c $< -o $@\n",
                KORUBY_SRC_DIR);
        /* _embed.c changes every build; -O0 (startup-once ALLOC code). */
        fprintf(mf, "host/_embed.o: %s/_embed.c | host\n"
                    "\t$(HOSTCC) $(filter-out -O2,$(HOSTCFLAGS)) -O0 -c $< -o $@\n",
                cwd ? cwd : ".");
        fclose(mf);
        free(cwd);

        char cmd[1024];
        snprintf(cmd, sizeof cmd, "make -C %s -f host.mk -j6 --no-print-directory -s",
                 store);
        if (system(cmd) != 0) {
            fprintf(stderr, "koruby: --build: host object build failed\n");
            return 1;
        }
    }

    /* 4. Link: host objects + logged SD objects + libprism. */
    const uint32_t n_sd = astro_cs_compile_log_size();
    /* 11 host + wasi_missing + prism + regex + NULL terminator + slack */
    const char **objs = calloc(n_sd + 16, sizeof(*objs));
    uint32_t no = 0;
    static const char *const host_objs[] = {
        "host/main_embed.o", "host/_embed.o", "host/node.o", "host/korb_runtime.o",
        "host/parse.o", "host/minigmp.o", "host/gc_common.o", "host/gc_backend.o",
        "host/nk_next.o", "host/nk_head.o", "host/nk_info.o",   /* the Makefile's NARAKU_SRCS */
    };
    for (size_t i = 0; i < sizeof(host_objs) / sizeof(host_objs[0]); i++) {
        char *p = malloc(strlen(store) + strlen(host_objs[i]) + 2);
        sprintf(p, "%s/%s", store, host_objs[i]);
        objs[no++] = p;
    }
    if (wasi) {
        char *p = malloc(strlen(store) + 32);
        sprintf(p, "%s/host/wasi_missing.o", store);
        objs[no++] = p;
    }
    for (uint32_t i = 0; i < n_sd; i++) {
        const char *sd_name = NULL;
        node_hash_t h;
        astro_cs_compile_log_get(i, &h, &sd_name);
        (void)h;
        if (!sd_name) continue;
        char *p = malloc(strlen(store) + strlen(sd_name) + 16);
        sprintf(p, "%s/o/%s.o", store, sd_name);
        objs[no++] = p;
    }
    objs[no++] = wasi ? KORUBY_SRC_DIR "/wasi/build/libprism-wasm.a"
                      : KORUBY_SRC_DIR "/prism/build/libprism.a";
    if (wasi)   /* statically linked regex engine (native uses dlopen) */
        objs[no++] = KORUBY_SRC_DIR "/wasi/build/libkoruby-regex-wasm.a";
    bcfg->extra_objects = objs;

    bcfg->src_dir = KORUBY_SRC_DIR;
    bcfg->runtime_dir = ASTRO_RUNTIME_DIR;
    static const char *no_sources[] = { NULL };
    bcfg->sources = no_sources;

    if (wasi) {
        /* Toolchain: wasi-sdk clang (overridable via ASTRO_BUILD_OPTS --cc=). */
        static char cc_path[512];
        if (!bcfg->cc) {
            const char *sdk = getenv("WASI_SDK");
            snprintf(cc_path, sizeof cc_path, "%s/bin/clang",
                     sdk && sdk[0] ? sdk : "wasi-sdk");
            bcfg->cc = cc_path;
        }
        static const char *cflags_wasi[] = { "--target=wasm32-wasip1", NULL };
        static const char *ldflags_wasi[] = {
            "-lwasi-emulated-mman", "-lwasi-emulated-signal",
            "-lwasi-emulated-process-clocks", "-lm",
            "-Wl,-z,stack-size=16777216", NULL,
        };
        bcfg->sample_cflags  = cflags_wasi;
        bcfg->sample_ldflags = ldflags_wasi;
        bcfg->no_libdl = true;
    } else {
        static const char *ldflags_native[] = {
            "-lm",
#if KORB_BIGNUM == 1
            "-lgmp",
#endif
            "-lcrypt", NULL,
        };
        bcfg->sample_ldflags = ldflags_native;
    }

    const int rc = astro_build_executable(bcfg);
    astro_build_end_aot_session();
    if (!bcfg->keep_intermediates) unlink(embed_path);
    return rc;
}
#endif /* !KORUBY_EMBED */

#ifdef KORUBY_EMBED
/* Provided by the generated _embed.c linked into this executable. */
extern NODE *koruby_embed_prelude_ast(CTX *_ectx);
extern NODE *koruby_embed_program_ast(CTX *_ectx);
extern const uint32_t koruby_embed_prelude_locals;
extern const char koruby_embed_src_name[];
extern void koruby_embed_setup(CTX *c);
#endif

#ifndef __wasi__
#include <execinfo.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>

/* A fatal signal's bug report, CRuby's layout (rb_bug_for_fatal_signal): to RUBY_CRASH_REPORT's file or
 * `| command`, else stderr.  The main script's name is read back from /proc (no state kept for the handler). */
static const char *korb_crash_script(char *buf, size_t sz) {
    const int fd = open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0) return "-";
    const ssize_t n = read(fd, buf, sz - 1);
    close(fd);
    if (n <= 0) return "-";
    buf[n] = '\0';
    const char *const end = buf + n;
    const char *a = buf + strlen(buf) + 1;   /* past argv[0] */
    for (; a < end; a += strlen(a) + 1) {
        if (strcmp(a, "--") == 0) { a += strlen(a) + 1; break; }
        if (a[0] != '-' || a[1] == '\0') break;
        if (a[1] == 'e') return "-e";
        if (a[2] == '\0' && strchr("IrCEF", a[1])) a += strlen(a) + 1;   /* takes the next word */
    }
    return a < end ? a : "-";
}

static char *korb_crash_put(char *p, char *const pe, const char *s, bool base, bool bang) {
    if (base) { const char *const sl = strrchr(s, '/'); if (sl) s = sl + 1; }
    for (; *s && p < pe; s++) {
        if (bang && *s == '/') { if (p[-1] != '!') *p++ = '!'; }   /* `/` → `!`, runs squeezed */
        else *p++ = *s;
    }
    return p;
}

/* One word (or the whole template) with %e %E %f %F %p %t %% expanded; NULL at the end. */
static const char *korb_crash_expand(const char *t, char *buf, size_t sz, bool word, const char *script) {
    char *p = buf, *const pe = buf + sz - 1;
    *p++ = '\0';   /* a sentinel for the `!` squeeze */
    char *const start = p;
    if (!*t) return NULL;
    for (; *t && p < pe; t++) {
        if (word && (*t == ' ' || *t == '\t')) break;
        if (*t != '%') { *p++ = *t; continue; }
        switch (*++t) {
          case 'e': p = korb_crash_put(p, pe, korb_progname, true, false); break;
          case 'E': p = korb_crash_put(p, pe, korb_progname, false, true); break;
          case 'f': p = korb_crash_put(p, pe, script, true, false); break;
          case 'F': p = korb_crash_put(p, pe, script, false, true); break;
          case 'p': p += snprintf(p, (size_t)(pe - p), "%d", (int)getpid()); break;
          case 't': p += snprintf(p, (size_t)(pe - p), "%lld", (long long)time(NULL)); break;
          case '\0': t--; break;
          default: *p++ = *t; break;
        }
        if (p > pe) p = pe;
    }
    *p = '\0';
    memmove(buf, start, (size_t)(p - start) + 1);
    return t;
}

/* The report's fd (-1: none, write stderr).  Signal context: open / pipe / fork / execv only — no stdio, whose
 * malloc may be the very call the signal interrupted (glibc then aborts and no report is written). */
static int korb_crash_open(pid_t *child) {
    const char *t = getenv("RUBY_CRASH_REPORT");
    if (!t || !*t) return -1;
    char cmd[4096], words[16][256];
    const char *const script = korb_crash_script(cmd, sizeof cmd);
    if (*t != '|') {
        char path[1024];
        korb_crash_expand(t, path, sizeof path, false, script);
        return open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    }
    char *av[16];
    int ac = 0;
    for (t++; ac < 15; ac++) {
        while (*t == ' ' || *t == '\t') t++;
        if (!*t) break;
        t = korb_crash_expand(t, words[ac], sizeof words[ac], true, script);
        av[ac] = words[ac];
    }
    av[ac] = NULL;
    int fds[2];
    if (ac == 0 || pipe(fds) != 0) return -1;
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(fds[0], 0);
        close(fds[0]); close(fds[1]);
        execv(av[0], av);   /* no PATH search (CRuby's ruby_popen_writer) */
        _exit(127);
    }
    close(fds[0]);
    if (pid < 0) { close(fds[1]); return -1; }
    *child = pid;
    return fds[1];
}
static void korb_crash_write(const int fd, const char *const s) {
    for (size_t n = strlen(s), o = 0; o < n; ) {
        const ssize_t w = write(fd, s + o, n - o);
        if (w <= 0) return;
        o += (size_t)w;
    }
}

static void korb_crash_handler(int sig, siginfo_t *si, void *uc) {
    (void)uc;
    if (sig == SIGSEGV && korb_cstack_guard_hit(si->si_addr)) return;   /* the C stack's soft guard: SystemStackError follows */
    pid_t child = 0;
    const int rep = korb_crash_open(&child);
    const int out = rep >= 0 ? rep : 2;
    const char *const what = sig == SIGSEGV ? "Segmentation fault" : sig == SIGBUS ? "Bus Error" :
                             sig == SIGABRT ? "Aborted" : "Illegal instruction";
    char from[64] = "";   /* kill(2) / tgkill from another process names it */
    if ((si->si_code == SI_USER || si->si_code == SI_TKILL) && si->si_pid != getpid())
        snprintf(from, sizeof from, si->si_pid ? " (sent by pid %d)" : " (sent by another process)", (int)si->si_pid);
    char line[512];
    snprintf(line, sizeof line, "[BUG] %s at %p%s\n%s\n\n", what, si->si_addr, from, KORUBY_RUBY_DESCRIPTION);
    korb_crash_write(out, line);
    korb_crash_write(out, "-- Control frame information -----------------------------------------------\n\n");
    korb_crash_write(out, "-- C level backtrace information -------------------------------------------\n");
    void *bt[64];
    backtrace_symbols_fd(bt, backtrace(bt, 64), out);
    korb_crash_write(out, "\n-- Other runtime information -----------------------------------------------\n\n");
    char cmd[4096];
    korb_crash_write(out, "* Loaded script: ");
    korb_crash_write(out, korb_crash_script(cmd, sizeof cmd));
    korb_crash_write(out, "\n\n");
    if (rep >= 0) {
        close(rep);
        if (child > 0) waitpid(child, NULL, 0);
    }
    signal(sig, SIG_DFL);   /* SIGSEGV has no SA_RESETHAND (the soft guard returns); the others are reset already */
    raise(sig);   /* delivered on return with the default action, so the exit status is the signal's */
}

static void korb_crash_install(void) {
    const size_t sz = 64 * 1024;   /* its own stack: a stack overflow faults on the guard page */
    void *const stk = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stk != MAP_FAILED) {
        *(CTX **)stk = NULL;                                    /* the header korb_cstack_guard_start fills */
        const stack_t ss = { .ss_sp = (char *)stk + KORB_SIGSTK_HDR, .ss_size = sz - KORB_SIGSTK_HDR, .ss_flags = 0 };
        (void)sigaltstack(&ss, NULL);
    }
    void *bt[1];
    (void)backtrace(bt, 1);   /* loads libgcc now: the first call allocates */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = korb_crash_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGBUS, &sa, NULL);
    (void)sigaction(SIGILL, &sa, NULL);
    (void)sigaction(SIGABRT, &sa, NULL);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;                    /* the soft guard's faults return and come again */
    (void)sigaction(SIGSEGV, &sa, NULL);
}
#endif

static const struct korb_node_arena *korb_stats_arena;   /* KORUBY_NODE_STATS (debug): atexit takes no argument */
static void korb_node_stats_exit(void) { if (korb_stats_arena) korb_node_arena_stats(korb_stats_arena, stderr); }

#ifndef KORUBY_EMBED
static int32_t koruby_program_first_line = 1;   /* -n / -p: 1 - the wrapper's lines in front of the program */
#endif
int
main(int argc, char *argv[])
{
    /* ps shows the argv strings' memory: keep the contiguous run for $0 = and work on copies (setproctitle.c) */
    char *title_area = NULL; size_t title_len = 0;
    if (argc > 0 && argv[0] != NULL) {
        char *hi = argv[0] + strlen(argv[0]) + 1;
        for (int k = 1; k < argc && argv[k] == hi; k++) hi = argv[k] + strlen(argv[k]) + 1;
        title_area = argv[0]; title_len = (size_t)(hi - argv[0]);
        for (int k = 0; k < argc; k++) { argv[k] = strdup(argv[k]); if (!argv[k]) abort(); }
    }
    if (argc > 0 && argv[0] != NULL) korb_progname = argv[0];
#ifndef __wasi__
    korb_crash_install();
#endif
    const bool node_stats = getenv("KORUBY_NODE_STATS") != NULL;
    if (getenv("RUBY_FREE_AT_EXIT") && *getenv("RUBY_FREE_AT_EXIT"))   /* accepted and ignored, with CRuby's notice */
        fprintf(stderr, "%s: warning: Free at exit is experimental and may be unstable\n", korb_progname);
    struct astro_build_config bcfg = ASTRO_BUILD_CONFIG_INIT;
    /* `-v` is Ruby's "print the version banner and be verbose" and `--verbose` Ruby's
     * "be verbose"; the ASTro framework's own diagnostics (--verbose to it) are asked for
     * with --astro-verbose, so tell them apart before the framework eats the flag. */
    bool ruby_dash_v = false, framework_verbose = false, ruby_verbose_opt = false;
    for (int k = 1; k < argc; k++) {                 /* the option words only: stop at the script */
        const char *const a = argv[k];
        if (strcmp(a, "--") == 0 || a[0] != '-' || a[1] == '\0') break;
        if (strcmp(a, "-v") == 0 || (a[1] == 'v' && strspn(a + 1, "vwcdlnpsaUe") == strlen(a + 1))) ruby_dash_v = true;   /* -vve */
        else if (strcmp(a, "--astro-verbose") == 0) { framework_verbose = true; argv[k] = (char *)"--verbose"; }
        else if (strcmp(a, "--preload-bake") == 0) {   /* ensure_preload's child: koruby's own, not the framework's */
            OPTION.preload_bake = true;
            for (int j = k; j + 1 < argc; j++) argv[j] = argv[j + 1];
            argc--; k--;
        }
        else if (strcmp(a, "--verbose") == 0) {      /* Ruby's: $VERBOSE = true, no banner; the framework never sees it */
            OPTION.verbose_warn = 1; ruby_verbose_opt = true;
            for (int j = k; j + 1 < argc; j++) argv[j] = argv[j + 1];
            argc--; k--;
        }
        else if (a[2] == '\0' && strchr("eIrCEF", a[1])) k++;   /* takes the next word (`-e CODE -v`) */
    }
    if (astro_build_extract_flags(&argc, argv, &bcfg) != 0) return 2;

    if (bcfg.help_requested)    { usage(stdout); return 0; }
    if (bcfg.version_requested) {
        printf("%s\n", KORUBY_RUBY_DESCRIPTION);   /* RUBY_DESCRIPTION, as `ruby --version` */
        return 0;
    }
    if (ruby_dash_v) {                       /* `-v prog`: banner first, then $VERBOSE = true */
        printf("%s\n", KORUBY_RUBY_DESCRIPTION);
        fflush(stdout);
        OPTION.verbose_warn = 1;
    }

    if (bcfg.plain)         OPTION.plain         = true;
    if (bcfg.compiled_only) OPTION.compiled_only = true;   /* poison unswapped bodies */
    if (bcfg.aot_compile)   OPTION.aot_compile   = true;
    if (bcfg.pg_compile)  OPTION.pg_compile  = true;   /* M0: same bake as AOT */
    OPTION.baking = bcfg.aot_compile || bcfg.pg_compile || bcfg.out_exe != NULL || OPTION.preload_bake;
    if (bcfg.quiet)       OPTION.quiet       = true;
    if (bcfg.verbose && framework_verbose) OPTION.verbose = true;   /* Ruby's -v / --verbose are not the framework's chatter */

    /* Run convention (docs/sample_cli.md): `--aot-compile` alone bakes WITHOUT
     * running; `--run` (or `--pg-compile`) opts the run back in.  koruby
     * registers every body in the code repo at parse time, so a no-run bake
     * still covers the whole program. */
    const bool skip_run = bcfg.aot_compile && !bcfg.run && !bcfg.pg_compile;

    /* sample flags + positional script */
    struct strvec load_dirs = { NULL, 0, 0 };         /* -I */
    struct strvec req_libs  = { NULL, 0, 0 };         /* -r */
    int i = 1;
#ifdef KORUBY_EMBED
    /* Embedded executable: the program is baked in — argv[1..] is Ruby ARGV. */
    if (bcfg.out_exe) {
        fprintf(stderr, "koruby: --build inside a built executable is not supported\n");
        return 2;
    }
    const char *src_name = koruby_embed_src_name;
#else
    const char *eval_code = NULL;
    const char *script = NULL;
    int handled;
    for (; i < argc; i++) {
        const char *a = argv[i];
        /* Ruby's switches cluster: `-we CODE`, `-cw`, `-an`, `-0e`.  An argument-less one is applied and the rest of the
         * word goes round again as its own switch. */
        if (a[0] == '-' && a[1] && a[1] != '-' && a[2] &&
            (strchr("acdlnpsUwvy", a[1]) || a[1] == '0' || (a[1] == 'W' && a[2] != ':'))) {   /* -We is -W -e, -W0c is -W0 -c */
            size_t k = 2;
            if (a[1] == '0') while (a[k] >= '0' && a[k] <= '7' && k < 5) k++;
            else if (a[1] == 'W' && strchr("012", a[2]) != NULL) k = 3;
            if (a[k]) {
                char head[8];
                memcpy(head, a, k); head[k] = '\0';
                (void)koruby_apply_flag(head, NULL, &load_dirs, &req_libs);
                char *const rest = malloc(strlen(a + k) + 2);
                if (!rest) abort();
                rest[0] = '-'; strcpy(rest + 1, a + k);
                argv[i] = rest;
                i--;
                continue;
            }
        }
        if (strncmp(a, "-e", 2) == 0) {
            /* CRuby takes both `-e code` and the JOINED `-ecode` (a gem shelling
             * out writes `-e'...'`), and CONCATENATES repeats with a newline. */
            const char *piece;
            if (a[2]) piece = a + 2;
            else {
                if (i + 1 >= argc) { fprintf(stderr, "%s: no code specified for -e (RuntimeError)\n", korb_progname); return 1; }
                piece = argv[++i];
            }
            if (eval_code == NULL) eval_code = piece;
            else {
                const size_t n0 = strlen(eval_code), n1 = strlen(piece);
                char *const joined = malloc(n0 + n1 + 2);
                if (!joined) { fprintf(stderr, "koruby: out of memory\n"); return 2; }
                memcpy(joined, eval_code, n0); joined[n0] = '\n';
                memcpy(joined + n0 + 1, piece, n1); joined[n0 + 1 + n1] = '\0';
                eval_code = joined;                    /* leaked on purpose: lives for the process */
            }
        }
        else if (strcmp(a, "-v") == 0) {
            /* after `-e CODE` the framework's scan has stopped; the banner and
               $VERBOSE were set up front */
        }
        else if (strcmp(a, "--dump-ast") == 0) {
            OPTION.dump_ast = true;
        }
        else if (strncmp(a, "--emit-prelude-ast=", 19) == 0) {
            OPTION.emit_prelude_ast = a + 19;
        }
        else if (strcmp(a, "--ccs") == 0 || strcmp(a, "--clear-code-store") == 0) {
            OPTION.clear_store = true;
        }
        else if (strncmp(a, "-S", 2) == 0) {
            OPTION.search_path = true;
            if (a[2]) { script = a + 2; i++; break; }    /* joined form: -Sname */
        }
        else if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        /* CRuby flags that scripts and spec harnesses pass through: -I adds to
         * $LOAD_PATH, -r requires, and the warning / feature switches are
         * accepted so an invocation that only decorates itself with them runs. */
        else if (a[0] == '-' && a[1] != '\0' &&
                 (handled = koruby_apply_flag(a, i + 1 < argc ? argv[i + 1] : NULL,
                                              &load_dirs, &req_libs)) != 0) {
            if (handled == 2) i++;                      /* the flag took the next argv word */
        }
        else if (a[0] == '-' && a[1] != '\0') {           /* CRuby's wording */
            fprintf(stderr, "%s: invalid option ", korb_progname);
            /* a long option is named whole; a short one is `-` and its one character (all of a UTF-8 one) */
            const unsigned char *const u = (const unsigned char *)a;
            size_t end = strlen(a);
            if (a[1] != '-') { end = 2; while (u[end] && (u[end] & 0xC0) == 0x80) end++; }
            for (size_t k = 0; k < end; k++) {
                if (u[k] == '\r') fputs("\\r", stderr);
                else if (u[k] == '\n') fputs("\\n", stderr);
                else if (u[k] == '\t') fputs("\\t", stderr);
                else if (u[k] < 0x20 || u[k] == 0x7f) fprintf(stderr, "\\x%02x", u[k]);
                else fputc(u[k], stderr);
            }
            fputs("  (-h will show valid options) (RuntimeError)\n", stderr);
            return 1;
        }
        else {
            break;   /* first positional = script; rest = ARGV */
        }
    }
    /* RUBYOPT is applied AFTER the argv loop so a cli switch wins for the
     * settings ($VERBOSE etc.) and CLI -r runs before RUBYOPT -r.  Only the
     * subset CRuby allows there is accepted; -a/-p/-n are refused. */
    const int cli_verbose_warn = OPTION.verbose_warn;
    const bool cli_bt_given = OPTION.backtrace_limit_given;      /* the cli's --backtrace-limit wins over RUBYOPT's */
    const bool cli_fsl_given = koruby_fsl_given, cli_fsl = OPTION.frozen_literals, cli_fsl_off = OPTION.fsl_off;   /* and so does its frozen_string_literal */
    const long cli_bt = OPTION.backtrace_limit;
    char *rubyopt_buf = NULL;
    {
        const char *const ro = OPTION.no_rubyopt ? NULL : getenv("RUBYOPT");
        /* the command line's -K / -E win over RUBYOPT's (applied after them here) */
        const char *const cli_kcode = OPTION.kcode, *const cli_extenc = OPTION.extenc, *const cli_intenc = OPTION.intenc;
        OPTION.extenc = OPTION.intenc = NULL;                /* RUBYOPT's -E / -U conflict only among themselves */
        if (ro && *ro) {
            rubyopt_buf = strdup(ro);
            if (!rubyopt_buf) abort();
            char *save = NULL;
            for (char *tok = strtok_r(rubyopt_buf, " \t", &save); tok;
                 tok = strtok_r(NULL, " \t", &save)) {
                if (tok[0] != '-') {                         /* `RUBYOPT=w`: the hyphen may be left off (kept: -I / -r hold it) */
                    char *const d = malloc(strlen(tok) + 2);
                    if (!d) abort();
                    d[0] = '-'; strcpy(d + 1, tok); tok = d;
                }
                if (tok[0] != '-' || tok[1] == '\0') continue;   /* a lone "-" is no switch (CRuby skips it) */
                /* RUBYOPT takes only the switches that decorate the run; anything
                 * that drives the program (or exits before it) is refused. */
                static const char *const long_ok[] = {
                    "--debug", "--verbose", "--enable", "--disable", "--encoding",
                    "--external-encoding", "--internal-encoding", "--backtrace-limit", NULL,
                };
                bool allowed = tok[1] != '-' && strchr("dEIrUvwWK", tok[1]) != NULL;
                for (uint32_t k = 0; !allowed && long_ok[k]; k++) {
                    const size_t ln = strlen(long_ok[k]);
                    if (strncmp(tok, long_ok[k], ln) == 0 && (tok[ln] == '\0' || tok[ln] == '=' || tok[ln] == '-'))
                        allowed = true;
                }
                if (!allowed) {
                    fprintf(stderr, "koruby: invalid switch in RUBYOPT: %s (RuntimeError)\n", tok);
                    return 1;
                }
                if (strcmp(tok, "-v") == 0) { printf("%s\n", KORUBY_RUBY_DESCRIPTION); fflush(stdout); continue; }
                const int before = OPTION.verbose_warn;
                if (!koruby_apply_flag(tok, NULL, &load_dirs, &req_libs))
                    { fprintf(stderr, "koruby: invalid switch in RUBYOPT: %s (RuntimeError)\n", tok); return 1; }
                if (cli_verbose_warn != 0) OPTION.verbose_warn = before;   /* the cli switch wins */
            }
        }
        if (cli_kcode) OPTION.kcode = cli_kcode;
        if (cli_extenc) OPTION.extenc = cli_extenc;
        if (cli_intenc) OPTION.intenc = cli_intenc;
    }
    if (cli_bt_given) { OPTION.backtrace_limit = cli_bt; OPTION.backtrace_limit_given = true; }
    if (cli_fsl_given) { OPTION.frozen_literals = cli_fsl; OPTION.fsl_off = cli_fsl_off; }

    if (!eval_code && !script && i < argc) {
        script = argv[i][0] ? argv[i] : "-";             /* `ruby ""` reads stdin (CRuby) */
        i++;
    }
    if (OPTION.kcode && OPTION.verbose_warn == 1)        /* CRuby's -K warning, under -w */
        fprintf(stderr, "%s: warning: -K is specified; it is for 1.8 compatibility and may cause odd behavior\n", korb_progname);
    if ((ruby_dash_v || ruby_verbose_opt) && !eval_code && !script) { fflush(stdout); return 0; }   /* `ruby -v` / `--verbose` alone: no stdin script (CRuby) */
    if (script && OPTION.search_path) script = koruby_search_script(script);
    /* argv[i..] would be Ruby ARGV — M0 has no ARGV object yet. */

    const char *src_name;
    char *src;
    size_t src_len;
    if (eval_code) {
        src_name = "-e";
        src = strdup(eval_code);
        src_len = strlen(src);
    }
    else if (script) {
        src_name = script;
        src = read_file_all(script, &src_len);
    }
    else {
        src_name = "-";
        src = read_file_all("-", &src_len);
    }
    /* DATA: only the main script's own `__END__` defines it, and the offset is
     * into the file on disk, so take it before -x / -n rewrite the buffer. */
    long data_offset = -1;
    const bool stdin_script = !eval_code && (!script || strcmp(script, "-") == 0);
    char *stdin_data = NULL; size_t stdin_data_len = 0;   /* a script from stdin: DATA is $stdin with the rest (CRuby) */
    if (script || stdin_script) {
        for (size_t p = 0; p + 7 <= src_len; ) {
            if ((p == 0 || src[p - 1] == '\n') && memcmp(src + p, "__END__", 7) == 0 &&
                (p + 7 == src_len || src[p + 7] == '\n' || (src[p + 7] == '\r' && p + 8 < src_len && src[p + 8] == '\n'))) {
                data_offset = (long)(p + 7 == src_len ? p + 7 : src[p + 7] == '\r' ? p + 9 : p + 8);
                break;
            }
            const char *const nl = memchr(src + p, '\n', src_len - p);
            if (!nl) break;
            p = (size_t)(nl - src) + 1;
        }
        if (stdin_script && data_offset >= 0) {
            stdin_data_len = src_len - (size_t)data_offset;
            stdin_data = malloc(stdin_data_len + 1);
            if (stdin_data) memcpy(stdin_data, src + data_offset, stdin_data_len);
        }
    }
    /* A script whose shebang names some other interpreter is run from its first
     * `#!...ruby` line onwards, exactly as -x does (CRuby's load_file_internal). */
    const bool xflag = OPTION.skip_to_ruby;
    if (!xflag && (script || stdin_script) && src_len >= 2 && src[0] == '#' && src[1] == '!') {
        const char *const eol = memchr(src, '\n', src_len);
        const size_t first = eol ? (size_t)(eol - src) : src_len;
        if (memmem(src, first, "ruby", 4) == NULL) OPTION.skip_to_ruby = first > 2;   /* a bare "#!" is just a comment */
        else koruby_apply_shebang(src, first, &load_dirs, &req_libs);
    }
    if (OPTION.skip_to_ruby && !eval_code) {            /* -x: start at the first #!...ruby line (never for -e) */
        char *p = src, *found = NULL;
        while (p && *p) {
            char *const nl = strchr(p, '\n');
            /* "ruby" must be on the shebang line itself, not anywhere after it */
            if (p[0] == '#' && p[1] == '!' &&
                memmem(p, nl ? (size_t)(nl - p) : strlen(p), "ruby", 4) != NULL) {
                koruby_apply_shebang(p, nl ? (size_t)(nl - p) : strlen(p), &load_dirs, &req_libs);
                found = nl ? nl + 1 : NULL;
                break;
            }
            p = nl ? nl + 1 : NULL;
        }
        if (found) { for (char *k = src; k < found; k++) if (*k != '\n') *k = ' '; }   /* blanked, not cut: __LINE__ counts them */
        else {
            fprintf(stderr, "%s: no Ruby script found in input (LoadError)\n", src_name);
            return 1;
        }
    }
    if (OPTION.loop_gets) {
        /* prism refuses BEGIN outside the top level, and the loop below IS a
         * nested scope, so lift `BEGIN { ... }` out of the program text first
         * (CRuby runs those once, before the loop, which is where they land). */
        char *pre = malloc(src_len + 1);
        if (!pre) abort();
        size_t pl = 0, w = 0;
        for (size_t r = 0; r < src_len; ) {
            if (src[r] == '#') { while (r < src_len && src[r] != '\n') src[w++] = src[r++]; continue; }
            if (src[r] == '"' || src[r] == '\'') {     /* copy the whole literal verbatim */
                const char q = src[r]; src[w++] = src[r++];
                while (r < src_len && src[r] != q) { if (src[r] == '\\' && r + 1 < src_len) src[w++] = src[r++]; src[w++] = src[r++]; }
                if (r < src_len) src[w++] = src[r++];
                continue;
            }
            if (strncmp(src + r, "BEGIN", 5) == 0 && (r == 0 || !isalnum((unsigned char)src[r-1])) ) {
                size_t k = r + 5;
                while (k < src_len && (src[k] == ' ' || src[k] == '\t')) k++;
                if (k < src_len && src[k] == '{') {
                    size_t depth = 0, b = k;
                    for (; b < src_len; b++) {
                        if (src[b] == '{') depth++;
                        else if (src[b] == '}' && --depth == 0) break;
                    }
                    if (b < src_len) {                  /* copy the body (without the braces) to the prefix */
                        memcpy(pre + pl, src + k + 1, b - k - 1); pl += b - k - 1;
                        pre[pl++] = '\n';
                        for (size_t q = r; q <= b; q++) if (src[q] == '\n') src[w++] = '\n';   /* the program keeps its line numbers */
                        r = b + 1;
                        continue;
                    }
                }
            }
            src[w++] = src[r++];
        }
        src[w] = '\0'; src_len = w;
        pre[pl] = '\0';
        /* -n / -p wrap the program in a gets loop; -a splits, -l chomps. */
        const char *const head = OPTION.chomp_lines
            ? "$\\ = $/; __set_gvar(\"$-l\", true); while gets; $_.chomp!;\n"
            : "while gets;\n";
        const char *const split = OPTION.auto_split ? "$F = $_.split;\n" : "";
        char flagbuf[128];
        snprintf(flagbuf, sizeof flagbuf, "%s%s",
                 OPTION.loop_print ? "__set_gvar(\"$-p\", true);\n" : "",
                 OPTION.auto_split ? "__set_gvar(\"$-a\", true);\n" : "");
        const char *const flags = flagbuf;
        /* -n/-p also give Kernel the $_-editing helpers (CRuby ruby.c), as
         * module functions: private instance methods + public on Kernel. */
        const char *const dollar_us = "Kernel.__send__(:__dash_n_helpers)\n";   /* prelude/io.rb */
        const char *const tail = OPTION.loop_print ? "\n;print $_; end\n" : "\n;end\n";
        const size_t nl = strlen(dollar_us) + strlen(flags) + strlen(head) + strlen(split) + src_len + strlen(tail) + 1;
        char *const wrapped = malloc(nl);
        if (!wrapped) abort();
        char *const wrapped2 = malloc(nl + pl + 2);
        if (!wrapped2) abort();
        snprintf(wrapped, nl, "%s%s%s%s%.*s%s", dollar_us, flags, head, split, (int)src_len, src, tail);
        snprintf(wrapped2, nl + pl + 2, "%s\n%s", pre, wrapped);
        {   /* the wrapper's lines come before the program's line 1 (CRuby reports -e:1) */
            const char *const at = strstr(wrapped2 + pl + 1, head);
            int32_t pfx = 0;
            for (const char *p = wrapped2; at != NULL && p < at + strlen(head) + strlen(split); p++) if (*p == '\n') pfx++;
            if (at != NULL) koruby_program_first_line = 1 - pfx;
        }
        free(wrapped); free(pre); free(src);
        src = wrapped2;
        src_len = strlen(src);
    }
#endif /* !KORUBY_EMBED */

    CTX *c = korb_ctx_new();
    if (node_stats) { korb_stats_arena = c->vm->node_arena; atexit(korb_node_stats_exit); }
    {
        const char *const bind = getenv("KORUBY_BIND");
        if (bind && *bind && strcmp(bind, "eager") != 0 && strcmp(bind, "lazy") != 0) { fprintf(stderr, "koruby: KORUBY_BIND=%s: eager or lazy\n", bind); return 2; }
        /* lazy by default: rails startup −3% on sp4 (trials/2026-12-09-koruby-lazy-bind §8) */
        if (!(bind && strcmp(bind, "eager") == 0) && !OPTION.plain) {   /* --plain binds nothing of the program */
            c->vm->lazy = calloc(1, sizeof(*c->vm->lazy));
            if (!c->vm->lazy) { fprintf(stderr, "koruby: out of memory (lazy bind)\n"); return 1; }
            OPTION.bind_lazy = true;
        }
        const char *const tr = getenv("KORUBY_BIND_TRACE");
        if (tr && *tr) OPTION.bind_trace = tr;
    }
#ifndef __wasi__
    korb_cstack_guard_start(c);
#endif
    c->vm->title_area = title_area; c->vm->title_len = title_len;
    c->vm->script_name = src_name;
    c->vm->main_fsym = korb_intern(c->vm, src_name, strlen(src_name));   /* eval moves script_name; this stays put */
    c->vm->cur_load_file = src_name;   /* __dir__ / require_relative base for top-level code */
    c->vm->cur_load_abs = korb_reg_abspath(c->vm, src_name);   /* before any Dir.chdir: a relative name resolves only now */
    c->vm->prof_app_key = korb_prof_app_key(src_name);   /* the app's P: also fixed before any Dir.chdir */
    c->vm->prof_app = korb_prof_app_dest(src_name);
    {   /* @pg_variant bases get room only when this run will read a profile (the bake's, or the app's) */
        const char *const pf = getenv("KORUBY_PROFILE");
        if (!OPTION.plain && ((OPTION.pg_compile && pf && *pf) || (!OPTION.baking && c->vm->prof_app && access(c->vm->prof_app, R_OK) == 0)))
            { korb_node_pg_room_on(c->vm->node_arena); OPTION.prof_run = true; }
        if (OPTION.plain && pf && *pf) OPTION.prof_run = true;
    }
    /* -s: leading `-name[=value]` arguments become globals and leave ARGV. */
    int argv_start = i;
    if (OPTION.switch_args) {
        while (argv_start < argc && argv[argv_start][0] == '-' && argv[argv_start][1] != '\0') {
            const char *const sw = argv[argv_start] + 1;
            if (strcmp(sw, "-") == 0) { argv_start++; break; }        /* "--" ends the switches */
            const char *const eq = strchr(sw, '=');
            char gname[256];
            const size_t nlen = eq ? (size_t)(eq - sw) : strlen(sw);
            if (nlen == 0 || nlen + 2 >= sizeof gname) break;
            for (size_t k = 0; k < nlen; k++)                    /* rb_gv_set's name check */
                if (!isalnum((unsigned char)sw[k]) && sw[k] != '_' && sw[k] != '-' && !((unsigned char)sw[k] & 0x80)) {
                    fprintf(stderr, "%s: invalid name for global variable - -%.*s (NameError)\n", src_name, (int)nlen, sw);
                    return 1;
                }
            gname[0] = '$';
            memcpy(gname + 1, sw, nlen);
            for (size_t k = 1; k <= nlen; k++) if (gname[k] == '-') gname[k] = '_';
            gname[nlen + 1] = '\0';
            const korb_value val = eq ? korb_str_new(c, c->slots, eq + 1, (uint32_t)strlen(eq + 1)).value : KORB_TRUE;
            korb_const_define(c, korb_intern(c->vm, gname, (uint32_t)(nlen + 1)), val);
            argv_start++;
        }
    }
    korb_define_argv(c, argc - argv_start, &argv[argv_start], src_name);   /* ARGV = remaining args; $0 = script */

#ifdef KORUBY_EMBED
    /* Rebuild the baked ASTs (dispatchers pre-bound; symbols re-intern through
     * `c`).  No parse: the exe starts straight into evaluation. */
    const long data_offset = -1;             /* no __END__ / DATA in an embedded exe (no script file) */
    NODE *prelude_ast = koruby_embed_prelude_ast(c);
    c->vm->boot_sym_cnt = c->vm->sym_cnt;    /* before the program's own names */
    uint32_t prelude_locals = koruby_embed_prelude_locals;
    g_prelude_repo_count = code_repo_count();   /* the exe registers no bodies at build time */
    NODE *ast = koruby_embed_program_ast(c);
    korb_lit_fill(c, c->slots);   /* both builders' literal cells */
    koruby_embed_setup(c);   /* toplevel locals count + TOPLEVEL_BINDING sym table */
#else
    /* Parse the Enumerable prelude first (registers its method bodies in the
     * code repo so AOT bakes/swaps them too); run it after the AOT swap below.
     * Captured here because koruby_toplevel_locals_cnt is overwritten by the
     * user-program parse. */
    size_t prelude_len = 0;
    char *prelude_src = NULL;
    NODE *prelude_ast = NULL;
    uint32_t prelude_locals = 0;
    const bool prelude_built = !OPTION.dump_ast && !OPTION.emit_prelude_ast && koruby_pa_load(c, &prelude_src, &prelude_len, &prelude_ast, &prelude_locals);
    if (!prelude_built && !OPTION.dump_ast && prelude_src == NULL) prelude_src = load_prelude_source(&prelude_len);
    if (!prelude_built) {
        const uint32_t sym0 = c->vm->sym_cnt, repo0 = code_repo_count(), sl0 = c->vm->srcloc_cnt;
        const bool baking = OPTION.baking;
        if (OPTION.emit_prelude_ast || getenv("KORUBY_PRELUDE_PARSE_BAKING")) OPTION.baking = true;   /* the bake's parse: its call entries too, so a bake and a run register the same */
        prelude_ast = OPTION.dump_ast ? NULL : koruby_parse_source(c, prelude_src, prelude_len, KORB_PRELUDE_FILE, true);
        prelude_locals = koruby_toplevel_locals_cnt;
        /* Entries synthesized at runtime (attr_reader: node_ivar_get(-1) with the
         * ivar as a hole) all share one shape; register a prototype so preload.so
         * bakes that SD once and korb_synth_node_ready binds each real entry to it
         * (--aot-compile does not run the program, so it cannot see the real ones). */
        code_repo_add("attr_reader", ALLOC_node_ivar_get(c->vm->node_arena, -1, 0), true);
        code_repo_add("attr_writer", ALLOC_node_ivar_set(c->vm->node_arena, -2, 0, ALLOC_node_lvar_get(c->vm->node_arena, -1), 0), true);
        OPTION.baking = baking;
        korb_lit_fill(c, c->slots);   /* the emit below dumps the values */
        if (OPTION.emit_prelude_ast)
            return koruby_emit_prelude_ast(c, OPTION.emit_prelude_ast, prelude_ast, prelude_locals,
                                           koruby_pa_digest(prelude_src, prelude_len), prelude_len, sym0, repo0, sl0);
    }
    {   /* the option-dependent tail (Gem / DidYouMean ...): its own small parse, on both paths */
        size_t feat_len = 0;
        char *const feat_src = !OPTION.dump_ast ? koruby_prelude_features(&feat_len) : NULL;
        if (feat_src) {
            NODE *const fa = koruby_parse_source(c, feat_src, feat_len, KORB_PRELUDE_FILE, true);
            if (fa) prelude_ast = ALLOC_node_seq(c->vm->node_arena, prelude_ast, fa);
            free(feat_src);
        }
    }
    c->vm->boot_sym_cnt = c->vm->sym_cnt;    /* the prelude's names only: the program's come after */
    /* Prelude method bodies registered so far form [0, g_prelude_repo_count);
     * they are baked into preload.so, not the program's code store. */
    g_prelude_repo_count = code_repo_count();

    c->vm->defer_syntax_exit = true;   /* reported after rubygems / -r through SyntaxError#detailed_message (syntax_suggest), as CRuby */
    c->vm->parsing_main = true;
    const char *const lcm = korb_locale_charmap();   /* a -e script is in the locale's encoding (CRuby), a file in UTF-8 */
    const char *const e_enc = (eval_code && !OPTION.kcode && strcmp(lcm, "UTF-8") != 0) ? (strcmp(lcm, "ANSI_X3.4-1968") == 0 ? "US-ASCII" : lcm) : NULL;
    NODE *ast = koruby_parse_source_at(c, src, src_len, src_name, koruby_program_first_line, true, e_enc, 0, NULL, 0, false);
    c->vm->parsing_main = false;
    korb_lit_fill(c, c->slots);   /* prelude (parsed or prelude_ast.so), its tail and the program */
    c->vm->boot_repo_from = code_repo_count();
    c->vm->defer_syntax_exit = false;
    if (UNLIKELY(c->vm->syntax_report != NULL)) {   /* reported after -r (below); -c / --dump-ast stop here */
        if (OPTION.syntax_check && c->vm->syntax_main_msg) {   /* CRuby's -c: "ruby: file:N: message (SyntaxError)", then the snippet */
            const char *const m = c->vm->syntax_main_msg, *const nl = strchr(m, '\n');
            fprintf(stderr, "%s: %.*s (SyntaxError)\n%s\n", korb_progname, (int)(nl ? nl - m : (long)strlen(m)), m, nl ? nl + 1 : "");
            return 1;
        }
        if (OPTION.syntax_check || OPTION.dump_ast || OPTION.dump_mode) { fputs(c->vm->syntax_report, stderr); return 1; }
        ast = ALLOC_node_lit(c->vm->node_arena, KORB_NIL);
    }
#endif /* KORUBY_EMBED */
    const uint32_t *const main_local_syms = koruby_toplevel_local_syms;   /* a later parse (-r) overwrites these */
    const uint32_t main_local_cnt = koruby_toplevel_local_cnt;
    /* held until $VERBOSE is set: a require on the way (rubygems) flushes the VM's list */
    char *const script_warns = c->vm->parse_warns;
    const size_t script_warns_len = c->vm->parse_warns_len;
    c->vm->parse_warns = NULL; c->vm->parse_warns_len = 0;

    if (OPTION.syntax_check) {              /* -c: the parse above is the check, its warnings too ($VERBOSE as the flags set it) */
        for (size_t i = 0; i < script_warns_len; ) {
            const char *const nl = memchr(script_warns + i, '\n', script_warns_len - i);
            const size_t e = nl ? (size_t)(nl - script_warns) + 1 : script_warns_len;
            if (OPTION.verbose_warn >= 0 && (script_warns[i] == 'D' || OPTION.verbose_warn == 1))
                fwrite(script_warns + i + 1, 1, e - i - 1, stderr);
            i = e;
        }
        free(script_warns);
        printf("Syntax OK\n");
        return 0;
    }
    if (OPTION.dump_mode == 2) return 0;    /* --dump=insns / -y: parsed, nothing to show, never run */

    if (OPTION.dump_ast || OPTION.dump_mode == 1) {   /* --dump=parsetree: koruby's own tree */
        const char *const bd = getenv("KORUBY_BONSAI_DUMP");   /* EXPERIMENT KORB_BONSAI: the static tree */
        if (bd && bd[0]) { korb_bonsai_dump(c->vm, ast, bd, false); return 0; }
        DUMP(stdout, ast, true);
        printf("\n");
        korb_io_flush_all(c->vm);   /* stdio is gone: the std streams flush here */
        return 0;
    }

    if (OPTION.clear_store) {
        int rc = system("rm -rf code_store");
        if (rc != 0) fprintf(stderr, "koruby: --ccs: rm -rf code_store failed\n");
    }

#ifndef KORUBY_EMBED
    /* --build OUT: bake + emit + link a standalone executable, no run
     * (run the built exe instead — same convention as `--aot-compile` alone). */
    if (bcfg.out_exe) {
        const int rc = koruby_do_build(c, prelude_ast, prelude_locals, ast, &bcfg);
        if (rc == 0 && !OPTION.quiet)
            fprintf(stderr, "koruby: built %s (program + prelude + %u bodies embedded)\n",
                    bcfg.out_exe, code_repo_count());
        korb_io_flush_all(c->vm);
        return rc == 0 ? 0 : 1;   /* rc can be a raw system() status (127 << 8), which `exit` would truncate to 0 */
    }

    {   /* KORUBY_PROFILE: a --plain run collects P (korb_prof.c); --pg-compile reads it now, the rule's settings fixed now */
        const char *const pf = getenv("KORUBY_PROFILE");
        if (OPTION.pg_compile && !OPTION.plain && pf && *pf)
            c->vm->prof = korb_prof_open(pf, c->vm->prof_app_key, KORB_PROF_OPEN_BAKE);
        if (OPTION.plain && pf && *pf) {
            c->vm->prof = korb_prof_open(pf, c->vm->prof_app_key, KORB_PROF_OPEN_COLLECT);
            korb_prof_install(ast, g_prelude_repo_count);
            c->vm->ty_observe = !KORB_INTERP_KIND;   /* an interp that reads its slots records misses itself (ASTRO_KIND_SEE) */
            c->vm->site_observe = true;   /* the interp does not read the site slots: every call is seen */
        }
    }
    if (!OPTION.plain) {
        /* the app's P before the code store: a bake publishes P after its SDs, so this P's SDs are in any later store */
        if (!OPTION.baking && c->vm->prof_app) c->vm->prof = korb_prof_open(c->vm->prof_app, c->vm->prof_app_key, KORB_PROF_OPEN_APP);
        koruby_pa_hash_now(c);
        ensure_preload();                        /* bake (if stale) + dlopen preload.so */
        INIT();                                  /* dlopen code_store/all.so if present */
        unsigned int swaps = swap_in_cached_sds(c, ast);
        koruby_instantiate_sds(ast, 0);
        if (prelude_ast && prelude_ast->head.flags.is_specialized) koruby_instantiate_sds(prelude_ast, code_repo_count());
        koruby_instantiate_report();
        korb_dispatchers_swapped(c->vm);         /* fat inline caches must not keep pre-swap dispatchers */
        if (OPTION.verbose) {
            fprintf(stderr, "koruby: aot: swapped %u dispatchers "
                    "(program + %u method bodies)\n", swaps, code_repo_count());
        }
        /* rubyharness aot+cached contract: a cached run must actually run on
         * SDs.  Silent interpreter fallback was the v1 failure mode. */
        if (getenv("ASTRO_AOT_STRICT") && swaps == 0 && !OPTION.bind_lazy) {   /* lazy: checked at exit */
            fprintf(stderr, "koruby: ASTRO_AOT_STRICT: no cached SD matched "
                    "(hash mismatch or empty code store)\n");
            korb_io_flush_all(c->vm);   /* stdio is gone: the std streams flush here */
            return 3;
        }
    } else {
        /* --plain means "don't run USER code compiled"; the fixed prelude is
         * known code and stays on its baked SDs (its per-method behavior is
         * identical either way — this only stops prelude helpers from
         * distorting user-code tree-walk measurements the other direction).
         * No INIT(): the program's code_store stays untouched. */
        koruby_pa_hash_now(c);
        ensure_preload();
        if (prelude_ast) {
            astro_hash_memo_begin();
            unsigned int pswaps = astro_cs_load(prelude_ast, NULL) ? 1 : 0;
            for (uint32_t i = 0; i < g_prelude_repo_count; i++) {
                NODE *const b = code_repo_body_at(i);
                if (UNLIKELY(korb_pa_unbuilt_p(b))) {   /* its SD at its first run (korb_pa_lazy_dispatch) */
                    if (b->head.kind != &korb_pa_lazy_kind) b->head.dispatcher = korb_pa_lazy_dispatch;
                    continue;
                }
                if (astro_cs_load(b, NULL)) pswaps++;
            }
            astro_hash_memo_end();
            korb_dispatchers_swapped(c->vm);
            if (OPTION.verbose)
                fprintf(stderr, "koruby: plain: prelude on %u baked SDs "
                        "(%u bodies)\n", pswaps, g_prelude_repo_count);
        }
    }
#endif /* !KORUBY_EMBED */

    /* Run the Enumerable prelude in its own toplevel frame (self = a throwaway
     * `main`), defining its methods on the global Enumerable module before the
     * user program runs.  Bodies were registered in the code repo at parse time,
     * so the AOT swap above already patched their dispatchers. */
    if (prelude_ast && !skip_run) {
        korb_value *pcur = c->slots + prelude_locals;
        memset(c->slots, 0, (size_t)prelude_locals * sizeof(korb_value));   /* locals + EP start clean */
        RESULT pm = korb_obj_new(c, pcur, KORB_NIL);
        if (pm.state == KORB_RAISE) { korb_report_uncaught(c, pm.value); korb_io_flush_all(c->vm); return 1; }
        c->slots[-1] = pm.value;                  /* prelude self at base[-1] (bottom header) */
        korb_id_set(c->slots, korb_fid_main(korb_intern(c->vm, KORB_PRELUDE_FILE, sizeof KORB_PRELUDE_FILE - 1), true));
        korb_relocate_object_methods(c, pcur);    /* before: the prelude itself asks Kernel for them */
        RESULT pr = EVAL(c, prelude_ast, pcur);
        if (pr.state == KORB_RAISE) { korb_report_uncaught(c, pr.value); korb_io_flush_all(c->vm); return 1; }
        korb_relocate_object_methods(c, pcur);  /* Object's own table is empty in CRuby: move to Kernel/BasicObject */
        korb_reflect_mid_init(c->vm);
        korb_sdi_init(c);                       /* the builtins the AOT inline sends (and C fast paths) stand for */
        c->vm->boot_done = true;                /* user `module Kernel; def require` may now shadow the builtin */
        c->vm->boot_class_serial = c->vm->class_serial;
        c->vm->main_public = false;             /* a bare `public` in the prelude does not reach the script */
        korb_seed_provided_features(c, pcur);   /* CRuby-parity: fiber/pathname preload + pseudo $LOADED_FEATURES */
        if (OPTION.no_gems) {                   /* CRuby: RbConfig / MonitorMixin come with rubygems' requires */
            pcur[0] = c->vm->kernel_mod;
            (void)korb_send(c, pcur + 1, korb_intern_lit(c->vm, "__korb_hide_rbconfig", 20), 0, 0);
        }
        if (OPTION.debug) korb_const_define(c, korb_intern(c->vm, "$DEBUG", 6), KORB_TRUE);
        korb_const_define(c, korb_intern(c->vm, "$-p", 3), OPTION.loop_print ? KORB_TRUE : KORB_FALSE);   /* the switches, false unset */
        korb_const_define(c, korb_intern(c->vm, "$-l", 3), OPTION.chomp_lines ? KORB_TRUE : KORB_FALSE);
        korb_const_define(c, korb_intern(c->vm, "$-a", 3), OPTION.auto_split ? KORB_TRUE : KORB_FALSE);
        if (OPTION.kcode || OPTION.extenc || OPTION.intenc) {   /* -K<letter> / -E ext[:int] / -U */
            const char *const ext = OPTION.extenc ? OPTION.extenc : OPTION.kcode;
            if (ext) {
                pcur[0] = korb_const_get(c->vm, korb_intern(c->vm, "Encoding", 8));
                pcur[1] = korb_str_new(c, pcur + 1, ext, (uint32_t)strlen(ext)).value;
                if (korb_send(c, pcur + 2, korb_intern(c->vm, "default_external=", 17), 0, 1).state != KORB_NORMAL) {
                    fprintf(stderr, "%s: unknown encoding name - %s (RuntimeError)\n", korb_progname, ext);
                    return 1;
                }
            }
            if (OPTION.intenc) {
                pcur[0] = korb_const_get(c->vm, korb_intern(c->vm, "Encoding", 8));
                pcur[1] = korb_str_new(c, pcur + 1, OPTION.intenc, (uint32_t)strlen(OPTION.intenc)).value;
                if (korb_send(c, pcur + 2, korb_intern(c->vm, "default_internal=", 17), 0, 1).state != KORB_NORMAL) {
                    fprintf(stderr, "%s: unknown encoding name - %s (RuntimeError)\n", korb_progname, OPTION.intenc);
                    return 1;
                }
                /* rb_stdio_set_default_encoding: the standard streams take the new defaults (and so transcode) */
                static const char *const stdios[3] = { "STDIN", "STDOUT", "STDERR" };
                for (int k = 0; k < 3; k++) {
                    pcur[0] = korb_const_get(c->vm, korb_intern(c->vm, stdios[k], 5 + (k == 0 ? 0 : 1)));
                    pcur[1] = KORB_NIL;
                    (void)korb_send(c, pcur + 2, korb_intern(c->vm, "set_encoding", 12), 0, 1);
                    /* puts / p / print then go through #write, which transcodes (the fd shortcut would not) */
                    const korb_value io = korb_const_get(c->vm, korb_intern(c->vm, stdios[k], 5 + (k == 0 ? 0 : 1)));
                    if (k > 0 && AROH_IS_GC_OBJECT(io)) ((AroObjectHeader *)(uintptr_t)io)->flags &= (uint16_t)~KORB_FL_DEFAULT_IO;
                }
            }
        }
        korb_argv_recode(c);
        if (OPTION.verbose_warn != 0) {         /* -w / -W2 → $VERBOSE = true, -W0 → nil (categories off), -W1 → false (categories kept) */
            korb_const_define(c, korb_intern(c->vm, "$VERBOSE", 8),
                              OPTION.verbose_warn > 0 ? (OPTION.verbose_warn == 2 ? KORB_FALSE : KORB_TRUE) : KORB_NIL);
            if (OPTION.verbose_warn != 2) {
                const korb_value enabled = OPTION.verbose_warn == 1 ? KORB_TRUE : KORB_FALSE;
                const korb_value wm = korb_const_get(c->vm, korb_intern(c->vm, "Warning", 7));
                if (KORB_CLASS_P(wm)) {
                    static const char *const cats[] = { "deprecated", "experimental", NULL };   /* CRuby's default warning mask */
                    for (uint32_t ci = 0; cats[ci]; ci++) {
                        pcur[0] = korb_const_get(c->vm, korb_intern(c->vm, "Warning", 7));   /* each send may move it */
                        pcur[1] = ID2SYM(korb_intern(c->vm, cats[ci], (uint32_t)strlen(cats[ci])));
                        pcur[2] = enabled;
                        (void)korb_send(c, pcur + 3, korb_intern(c->vm, "[]=", 3), 0, 2);
                    }
                }
            }
        }
        if (OPTION.wcat_cnt != 0) {             /* -W:performance / -W:no-deprecated ... (an unknown name warns, as in CRuby) */
            korb_value wm = korb_const_get(c->vm, korb_intern(c->vm, "Warning", 7));
            for (uint32_t wi = 0; KORB_CLASS_P(wm) && wi < OPTION.wcat_cnt; wi++, wm = korb_const_get(c->vm, korb_intern(c->vm, "Warning", 7))) {   /* each send may move it */
                const char *nm = OPTION.wcat[wi];
                const bool on = strncmp(nm, "no-", 3) != 0;
                if (!on) nm += 3;
                if (strcmp(nm, "deprecated") != 0 && strcmp(nm, "experimental") != 0 && strcmp(nm, "performance") != 0 &&
                    strcmp(nm, "strict_unused_block") != 0) {
                    fprintf(stderr, "%s: warning: unknown warning category: '%s'\n", argv[0], nm);
                    continue;
                }
                pcur[0] = wm;
                pcur[1] = ID2SYM(korb_intern(c->vm, nm, (uint32_t)strlen(nm)));
                pcur[2] = on ? KORB_TRUE : KORB_FALSE;
                (void)korb_send(c, pcur + 3, korb_intern(c->vm, "[]=", 3), 0, 2);
            }
        }
    }

    /* Run (unless `--aot-compile` alone — then we bake below without running).
     * Toplevel frame: locals at c->slots[0..L), self at c->slots[-1] and the
     * frame identity at c->slots[-4]; cursor starts above the locals. */
    if (!skip_run) {
        korb_value *toplevel_cursor = c->slots + koruby_toplevel_locals_cnt;
        /* The prelude ran in this same region with its own frame, so start the
         * program's locals from zero. */
        memset(c->slots, 0, (size_t)koruby_toplevel_locals_cnt * sizeof(korb_value));
        /* builtin/exception class objects are now set up inside korb_ctx_new
         * (they must exist before core-method registration). */
        {
            RESULT mr = korb_obj_new(c, toplevel_cursor, KORB_NIL);   /* klass=nil → `main` */
            if (mr.state == KORB_RAISE) { korb_report_uncaught(c, mr.value); korb_io_flush_all(c->vm); return 1; }
            c->slots[-1] = mr.value;                  /* main self at base[-1] (bottom header) */
            c->vm->top_self = mr.value;               /* every required file's top level runs as this same `main` */
            toplevel_cursor[0] = korb_const_get(c->vm, korb_intern(c->vm, "Object", 6));   /* Object.__korb_main_setup(main) */
            toplevel_cursor[1] = mr.value;
            const RESULT sr = korb_send(c, toplevel_cursor + 2, korb_intern(c->vm, "__korb_main_setup", 17), 0, 1);
            if (sr.state == KORB_RAISE) { korb_report_uncaught(c, sr.value); korb_io_flush_all(c->vm); return 1; }
            korb_hide_main_only_methods(c->vm);
            /* The frame's identity: it names the script and says there is
             * nothing below it (not require'd).  korb_cvar_cref and friends test
             * for the method tag, so this tag reads as "no method frame" — which
             * also clears whatever the prelude left in the cell. */
            korb_id_set(c->slots,
                        korb_fid_main(korb_intern(c->vm, c->vm->script_name ? c->vm->script_name : "?",
                                                  strlen(c->vm->script_name ? c->vm->script_name : "?")), false));
        }
        /* TOPLEVEL_BINDING: a Binding over the (persistent) toplevel frame. */
        {
            /* no locals yet: -r libraries run before the main script is parsed in CRuby (filled in below) */
            RESULT tb = korb_make_binding(c, toplevel_cursor, c->slots,
                                          korb_binding_tbl_flat(main_local_syms, 0), 0,
                                          c->slots[-1], 0);
            if (tb.state == KORB_NORMAL)
                korb_const_define(c, korb_intern(c->vm, "TOPLEVEL_BINDING", 16), tb.value);
        }
        /* -I directories join $LOAD_PATH and -r libraries are required before
         * the program runs, as CRuby does.  RUBYLIB sits below the -I entries,
         * and KORUBY_RUBYLIB (koruby's own: a CRuby child doesn't pick it up)
         * below RUBYLIB. */
        static const char *const lib_envs[] = { "KORUBY_RUBYLIB", "RUBYLIB" };
        for (size_t e = 0; e < sizeof lib_envs / sizeof lib_envs[0]; e++) {
            const char *const rl = getenv(lib_envs[e]);
            if (rl && *rl) {
                char *const dup = strdup(rl);
                if (!dup) abort();
                struct strvec dirs = { NULL, 0, 0 };
                char *save = NULL;
                for (char *t = strtok_r(dup, ":", &save); t; t = strtok_r(NULL, ":", &save))
                    if (*t) strvec_push(&dirs, t);
                while (dirs.n-- > 0) korb_load_path_unshift(c, toplevel_cursor, dirs.v[dirs.n], false);
                free(dirs.v);
                free(dup);
            }
        }
        if (OPTION.field_sep) {                 /* -Fpattern: $; = Regexp.new(pattern) (ruby.c's rb_reg_new) */
            toplevel_cursor[0] = korb_const_get(c->vm, korb_intern(c->vm, "Regexp", 6));
            const RESULT sr = korb_str_new(c, toplevel_cursor + 1, OPTION.field_sep, (uint32_t)strlen(OPTION.field_sep));
            if (sr.state == KORB_NORMAL) {
                toplevel_cursor[1] = sr.value;
                const RESULT rr = korb_send(c, toplevel_cursor + 2, korb_intern(c->vm, "new", 3), 0, 1);
                if (rr.state == KORB_NORMAL) korb_const_define(c, korb_intern(c->vm, "$;", 2), rr.value);
            }
        }
        if (OPTION.rec_sep_given) {             /* -0[octal]: $/ (and its alias $-0), frozen */
            korb_value sep = KORB_NIL;
            if (OPTION.rec_sep) {
                const RESULT sr = korb_str_new(c, toplevel_cursor, OPTION.rec_sep, OPTION.rec_sep_len);
                if (sr.state == KORB_NORMAL) {
                    sep = sr.value;
                    ((AroObjectHeader *)(uintptr_t)sep)->flags |= KORB_FL_FROZEN;
                }
            }
            korb_const_define(c, korb_intern(c->vm, "$/", 2), sep);
            korb_const_define(c, korb_intern(c->vm, "$-0", 3), sep);
        }
        free(c->vm->parse_warns);
        c->vm->parse_warns = script_warns; c->vm->parse_warns_len = script_warns_len;
        korb_flush_parse_warnings(c, toplevel_cursor);   /* the script's parse warnings, now that $VERBOSE is set */
        if (OPTION.inplace) {                   /* -i[ext]: ARGF.inplace_mode = ext */
            toplevel_cursor[0] = korb_const_get(c->vm, korb_intern(c->vm, "ARGF", 4));
            toplevel_cursor[1] = korb_str_new(c, toplevel_cursor + 1, OPTION.inplace, (uint32_t)strlen(OPTION.inplace)).value;
            (void)korb_send(c, toplevel_cursor + 2, korb_intern(c->vm, "inplace_mode=", 13), 0, 1);
        }
#ifndef KORUBY_EMBED   /* an embedded program never comes from stdin */
        if (stdin_script) {
            if (stdin_data) {
                korb_io_stdin_unread(c->vm, stdin_data, stdin_data_len);
                free(stdin_data);
                korb_const_define(c, korb_intern(c->vm, "DATA", 4), korb_const_get(c->vm, korb_intern(c->vm, "STDIN", 5)));
            }
        } else
#endif
        if (data_offset >= 0) {          /* DATA = the script itself, seeked past __END__ */
            toplevel_cursor[0] = korb_const_get(c->vm, korb_intern(c->vm, "File", 4));
            toplevel_cursor[1] = korb_str_new(c, toplevel_cursor + 1, src_name, (uint32_t)strlen(src_name)).value;
            const RESULT fr = korb_send(c, toplevel_cursor + 2, korb_intern(c->vm, "open", 4), 0, 1);
            if (fr.state == KORB_NORMAL) {
                toplevel_cursor[0] = fr.value;
                toplevel_cursor[1] = LONG2FIX(data_offset);
                const RESULT sr = korb_send(c, toplevel_cursor + 2, korb_intern(c->vm, "seek", 4), 0, 1);
                if (sr.state == KORB_NORMAL)
                    korb_const_define(c, korb_intern(c->vm, "DATA", 4), toplevel_cursor[0]);
            }
        }
        for (int k = load_dirs.n; k-- > 0; ) korb_load_path_unshift(c, toplevel_cursor, load_dirs.v[k], true);
        /* CRuby loads rubygems at startup unless --disable-gems, and a program
         * that requires a gem by name needs its Kernel#require hook installed
         * before -r and before the program runs.  A koruby install with no
         * rubygems on the load path simply has none, so a LoadError here is the
         * normal case and stays quiet; anything else is a real failure. */
        if (!OPTION.no_gems) {
            /* quiet: koruby's own operating_system.rb and prelude stand-ins redefine rubygems methods (-w) */
            const uint32_t vsym = korb_intern(c->vm, "$VERBOSE", 8);
            toplevel_cursor[0] = korb_const_get(c->vm, vsym);
            korb_const_define(c, vsym, KORB_NIL);
            const RESULT gr = korb_require_feature(c, toplevel_cursor + 1, "rubygems");
            korb_const_define(c, vsym, toplevel_cursor[0]);
            if (gr.state == KORB_RAISE) {
                char enm[128];
                korb_class_desc_into(c, korb_class_obj_of(c, gr.value), enm, sizeof enm);
                if (strcmp(enm, "LoadError") != 0) {
                    korb_report_uncaught(c, gr.value); korb_io_flush_all(c->vm); return 1;
                }
            }
        }
        for (int k = 0; k < req_libs.n; k++) {
            RESULT rr;
            if (!OPTION.no_gems) {                /* -r goes through Kernel#require (rubygems activates bundled gems: -rdrb/drb) */
                toplevel_cursor[0] = c->slots[-1];   /* main */
                toplevel_cursor[1] = korb_str_new(c, toplevel_cursor + 1, req_libs.v[k], (uint32_t)strlen(req_libs.v[k])).value;
                rr = korb_send(c, toplevel_cursor + 2, korb_intern(c->vm, "require", 7), 0, 1);
            } else {
                rr = korb_require_feature(c, toplevel_cursor, req_libs.v[k]);
            }
            if (rr.state == KORB_RAISE) { korb_report_uncaught(c, rr.value); korb_io_flush_all(c->vm); return 1; }
        }
        if (UNLIKELY(c->vm->syntax_report != NULL)) {   /* the main script did not parse: report, then at_exit */
            if (!korb_report_main_syntax(c, toplevel_cursor + 4, c->vm->script_name ? c->vm->script_name : "-"))
                fputs(c->vm->syntax_report, stderr);
            bool ex = false;
            const int hs = korb_drain_at_exit_x(c, toplevel_cursor + 4, &ex, NULL);
            korb_io_flush_all(c->vm);
            return hs >= 0 ? hs : 1;
        }
        {   /* the main script's locals join TOPLEVEL_BINDING as it starts */
            const korb_value tbv = korb_const_get(c->vm, korb_intern(c->vm, "TOPLEVEL_BINDING", 16));
            if (KORB_BINDING_P(tbv)) {
                VAL2BIND(tbv)->name_syms = korb_binding_tbl_flat(main_local_syms, main_local_cnt);
                VAL2BIND(tbv)->name_cnt = main_local_cnt;
            }
        }
        c->vm->boot_repo_end = code_repo_count();
        koruby_boot_weave_end(c);
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
#if KORB_BONSAI_TRACE
        { const char *const bt = getenv("KORUBY_BONSAI_TRACE"); if (bt && atoi(bt) > 0) korb_bonsai_trace_start(c->vm, ast, (uint32_t)atoi(bt)); }
#endif
        RESULT r = EVAL(c, ast, toplevel_cursor);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        {   /* the main thread's Fiber scheduler runs to completion before at_exit (CRuby) */
            extern RESULT korb_fiber_thread_end(CTX *, korb_value *);
            toplevel_cursor[0] = r.value;
            const RESULT fr = korb_fiber_thread_end(c, toplevel_cursor + 4);
            r.value = toplevel_cursor[0];
            if (UNLIKELY(fr.state == KORB_RAISE) && r.state != KORB_RAISE) r = fr;
        }
        /* Run at_exit blocks (reverse registration order) — this is how mspec and
         * other suites trigger their run.  They execute even after an uncaught
         * exception, matching CRuby (Kernel#exit shares korb_drain_at_exit). */
        /* Kernel#exit raises SystemExit; reaching here uncaught means the program
         * really is ending — take its status and stay quiet (CRuby prints no
         * message for SystemExit).  at_exit still runs, as it does for any exit. */
        int exit_status = -1;
        bool uncaught = false;
        if (r.state == KORB_BREAK) {
            /* A break nobody consumed reached the end of the program.  Ending
             * quietly here hides the bug (and truncates whatever the script was
             * printing), so report it the way CRuby does.  A bare KORB_RETURN is
             * different: `return` at top level legitimately ends the script. */
            RESULT lj = korb_raise(c, toplevel_cursor, KORB_E_LOCALJUMP, 0, "%s",
                                   korb_break_blk_prelude_p(c) ? "unexpected break" : "break from proc-closure");
            r = RESULT_RAISE_(lj.value);
        }
        toplevel_cursor[0] = KORB_NIL;                    /* the main exception, rooted across at_exit */
        if (r.state == KORB_RAISE) {
            exit_status = korb_system_exit_status(c, r.value);
            if (exit_status >= 0) {                       /* exit: the handlers see the SystemExit as $! (CRuby) */
                korb_errinfo_push(c, r.value);
                toplevel_cursor[0] = r.value;
            } else {                                      /* a real error: the handlers see it as $! */
                korb_errinfo_push(c, r.value);
                toplevel_cursor[0] = r.value;
                /* nothing rescued it, so nothing snapshotted its positions: at_exit's $! and the
                 * report's #detailed_message (error_highlight) read #backtrace_locations */
                (void)korb_capture_backtrace(c, toplevel_cursor, NULL);
                uncaught = true;
            }
        }
        int handler_sig = 0;
        const int handler_status = korb_drain_at_exit_x(c, toplevel_cursor + 4, NULL, &handler_sig);
        if (handler_status >= 0) exit_status = handler_status;   /* a handler's exit wins */
        bool other_threads = false;
        for (const struct korb_thread *t = c->vm->thread_list; t; t = t->next)
            if (t != c->vm->main_thread && t->state != KORB_TH_DEAD) { other_threads = true; break; }
        if (other_threads) {   /* the other threads are killed: their current fibers' ensure clauses run (CRuby) */
            toplevel_cursor[4] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Thread", 6));
            (void)korb_send(c, toplevel_cursor + 5, korb_intern_lit(c->vm, "__terminate_all", 15), 0, 0);   /* errors there are dropped (CRuby) */
        }
#if KORB_BONSAI_TRACE
        korb_bonsai_trace_end(c->vm);   /* after at_exit: some programs do their work there */
#endif
        bool sig_quiet = false;
        const int die_sig = handler_sig > 0 ? handler_sig : uncaught ? korb_uncaught_signo(c, toplevel_cursor[0], &sig_quiet) : 0;
        /* CRuby reports the uncaught exception AFTER at_exit, even when a handler called exit or abort
         * (only exit! skips it, by never returning).  Read the (possibly moved) exception back. */
        if (uncaught && !sig_quiet) korb_report_uncaught_detailed(c, toplevel_cursor + 4, toplevel_cursor[0]);
        fflush(stdout);
        if (exit_status >= 0 || uncaught || r.state == KORB_THROW || die_sig > 0) bake_at_exit(c, ast);
        if (die_sig > 0) {   /* even over an at_exit's exit, as CRuby */
            korb_io_flush_all(c->vm);
            korb_die_by_signal(die_sig);
            return 1;   /* the signal's default didn't kill (CHLD, WINCH): CRuby's EXIT_FAILURE */
        }
        if (exit_status >= 0) {
            korb_io_flush_all(c->vm);
            return korb_lazy_strict_failed(c->vm) && exit_status == 0 ? 3 : exit_status;
        }
        if (uncaught) {
            korb_io_flush_all(c->vm);   /* stdio is gone: the std streams flush here */
            return 1;
        }
        if (r.state == KORB_THROW) {
            fprintf(stderr, "uncaught throw\n");
            korb_io_flush_all(c->vm);   /* stdio is gone: the std streams flush here */
            return 1;
        }

        {
            extern void korb_entry_map_dump(const struct korb_vm *vm, const char *path);
            const char *const em = getenv("KORUBY_ENTRY_MAP");   /* EXPERIMENT */
            if (em && em[0]) korb_entry_map_dump(c->vm, em);
            const char *const bd = getenv("KORUBY_BONSAI_DUMP");   /* EXPERIMENT KORB_BONSAI */
            if (bd && bd[0]) korb_bonsai_dump(c->vm, ast, bd, getenv("KORUBY_BONSAI_ALL") != NULL);
            if (getenv("KORUBY_CC_STATS")) fprintf(stderr, "koruby: optent: reused %u built %u table %u\n", c->vm->optent_hits, c->vm->optent_builds, c->vm->optent_n);
            if (getenv("KORUBY_CC_STATS")) fprintf(stderr, "koruby: dc: stub calls %llu, sites bound %llu, unbound calls %llu, resets %llu\n", (unsigned long long)c->vm->dc_calls, (unsigned long long)c->vm->dc_patches, (unsigned long long)c->vm->dc_unbound, (unsigned long long)c->vm->dc_resets);   /* EXPERIMENT acct48 */
            if (c->vm->dc_check) fprintf(stderr, "koruby: DC-CHECK: %llu call instructions seen, %llu reached from two caches\n", (unsigned long long)c->vm->dc_chk_n, (unsigned long long)c->vm->dc_conflicts);
        }
        if (getenv("KORUBY_GC_STATS")) {
            double elapsed = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
            fprintf(stderr, "__KORUBY_GC__ alloc_bytes=%zu gc_count=%zu minor=%zu major=%zu "
                            "gc_seconds=%.6f max_pause=%.6f elapsed=%.6f quar_flushes=%llu cls_moving=%d quar_held=%zu\n",
                    aro_gc_total_bytes(c), aro_gc_count(c), aro_gc_minor_count(c), aro_gc_major_count(c),
                    aro_gc_total_seconds(c), aro_gc_max_pause_seconds(c), elapsed,
                    (unsigned long long)c->vm->quar_flushes, (int)!ARO_GC_HAS_PIN_SPACE, aro_gc_quarantine_n(c));
        }
    }

    /* Bodies were registered in the code repo at parse time, so the whole
     * program bakes whether or not it ran. */
    bake_at_exit(c, ast);
    const bool strict_failed = korb_lazy_strict_failed(c->vm);

    korb_ctx_free(c);
    korb_io_flush_all(c->vm);   /* stdio is gone: the std streams flush here */
    return strict_failed ? 3 : 0;
}
