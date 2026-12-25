/* koruby — string_ext.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- more String methods ------------------------------------------------- */

/* String#% : printf-style formatting. Single arg or an Array of args.
 * Supports d/i/u, f/e/E/g/G, x/X/o, b, s, c, p, %% with C flags/width/precision,
 * `*` dynamic width/precision, `N$` positional refs, and `%<name>spec` / `%{name}`
 * named refs from a Hash arg (binary `b` honors width/0-flag manually). */
/* Render an Integer (Fixnum or Bignum) in base 2/8/16 for sprintf %b/%o/%x.
 * Negatives use CRuby's two's-complement ".." notation: the digits of
 * base^(d+1) - |z| (d = digit count of |z|), prefixed with "..", which the
 * leading fill digit (f/7/1) makes an unambiguous infinite sign extension. */
static void korb_fmt_radix(FILE *ms, const korb_mp_t z, int base, bool upper,
                           bool left, bool zero, bool alt, bool plus, bool space,
                           int width, bool has_prec, int prec) {
    const bool neg = korb_mp_sgn(z) < 0;
    /* An explicit + / space flag forces a *signed* representation (-|n|);
     * otherwise a negative uses the two's-complement ".." notation. */
    const bool signed_mode = neg && (plus || space);
    const bool tc = neg && !signed_mode;
    char *digits;
    if (tc) {
        korb_mp_t a; korb_mp_init(a); korb_mp_abs(a, z);
        const size_t d = korb_mp_sizeinbase(a, base);
        korb_mp_t p; korb_mp_init(p);
        korb_mp_ui_pow_ui(p, (unsigned long)base, (unsigned long)(d + 1));
        korb_mp_sub(p, p, a);
        digits = korb_mp_get_str(NULL, base, p);          /* d+1 chars; leading run of fill digits */
        korb_mp_clear(a); korb_mp_clear(p);
        /* collapse the leading fill-digit run to a single one (CRuby keeps exactly
         * one sign digit: -256 → "f00", not "ff00"). */
        const char fd = base == 16 ? 'f' : base == 8 ? '7' : '1';
        size_t skip = 0, dl = strlen(digits);
        while (skip + 1 < dl && digits[skip] == fd && digits[skip + 1] == fd) skip++;
        if (skip) memmove(digits, digits + skip, dl - skip + 1);
    } else if (signed_mode) {
        korb_mp_t a; korb_mp_init(a); korb_mp_abs(a, z);
        digits = korb_mp_get_str(NULL, base, a);          /* magnitude only; sign added below */
        korb_mp_clear(a);
    } else {
        digits = korb_mp_get_str(NULL, base, z);
    }
    size_t dlen = strlen(digits);
    if (has_prec && prec == 0 && korb_mp_sgn(z) == 0) dlen = 0;   /* %.0x/%.0o/%.0b of 0 → no digits (CRuby) */
    const char fill = base == 16 ? 'f' : base == 8 ? '7' : '1';
    if (upper) for (size_t k = 0; k < dlen; k++) digits[k] = (char)toupper((unsigned char)digits[k]);
    const char ufill = upper ? (char)toupper((unsigned char)fill) : fill;

    /* precision = minimum digit count; CRuby counts the leading ".." within it. */
    int min_digits = 0;
    if (has_prec) min_digits = tc ? (prec > 2 ? prec - 2 : 0) : prec;
    const int pad_digits = (int)dlen < min_digits ? min_digits - (int)dlen : 0;

    char pre[2] = { 0, 0 }; int pi = 0;                  /* explicit sign character */
    if (signed_mode)      pre[pi++] = '-';
    else if (!neg) { if (plus) pre[pi++] = '+'; else if (space) pre[pi++] = ' '; }
    char altb[2] = { 0, 0 }; int altn = 0;              /* # alternate-form prefix */
    if (alt) {
        if (base == 16)     { if (korb_mp_sgn(z) != 0) { altb[0] = '0'; altb[1] = upper ? 'X' : 'x'; altn = 2; } }
        else if (base == 2) { if (korb_mp_sgn(z) != 0) { altb[0] = '0'; altb[1] = upper ? 'B' : 'b'; altn = 2; } }
        /* octal `#` means "starts with 0", so it applies to 0 as well — but only
         * when the digits do not already begin with one ("%#o" % 0 is "0", not
         * "00", while "%#.0o" % 0 renders no digits and so needs the prefix). */
        else if (!tc && pad_digits == 0 && (dlen == 0 || digits[0] != '0')) { altb[0] = '0'; altn = 1; }   /* the precision's zeros lead already */
    }
    const int dots = tc ? 2 : 0;
    const int content = pi + altn + dots + pad_digits + (int)dlen;
    int spad = 0, zpad = 0;
    if (width > content) {
        if (left)                    spad = width - content;
        else if (zero && !has_prec)  zpad = width - content;   /* pad with fill digits */
        else                         spad = width - content;
    }
    if (!left) for (int k = 0; k < spad; k++) fputc(' ', ms);
    for (int k = 0; k < pi; k++)   fputc(pre[k], ms);
    for (int k = 0; k < altn; k++) fputc(altb[k], ms);
    if (tc) { fputc('.', ms); fputc('.', ms); }
    for (int k = 0; k < zpad; k++) fputc(tc ? ufill : '0', ms);
    for (int k = 0; k < pad_digits; k++) fputc(tc ? ufill : '0', ms);
    fwrite(digits, 1, dlen, ms);
    if (left) for (int k = 0; k < spad; k++) fputc(' ', ms);
    free(digits);
}

/* Emit `nbytes` of a single %c character to `ms`, honouring width + '-' parsed
 * from `spec` (a %c pads to `width` characters, one char here). */
static void korb_fmt_emit_c(FILE *ms, const char *bytes, int nbytes, const char *spec, int si) {
    bool left = false, dot = false; int width = 0;
    for (int k = 1; k < si; k++) {
        const char sc = spec[k];
        if (sc == '.') dot = true;                            /* a precision does not widen %c */
        else if (sc == '-') left = true;
        else if (!dot && isdigit((unsigned char)sc)) width = width * 10 + (sc - '0');
    }
    const int pad = width > (nbytes > 0 ? 1 : 0) ? width - (nbytes > 0 ? 1 : 0) : 0;   /* an empty %c still pads the whole width */
    if (left) { fwrite(bytes, 1, (size_t)nbytes, ms); for (int p = 0; p < pad; p++) fputc(' ', ms); }
    else      { for (int p = 0; p < pad; p++) fputc(' ', ms); fwrite(bytes, 1, (size_t)nbytes, ms); }
}

/* Coerce a format argument to an Integer exactly as Kernel#Integer would
 * (String "0x.."/"0b.."/underscores, #to_int→#to_i, Float trunc); `arg` is
 * rooted in slots[1] across the call.  Returns a Fixnum/Bignum or raises. */
static RESULT korb_fmt_integer(CTX *c, korb_value *slots, korb_value arg) {
    slots[1] = arg;
    return korb_bi_integer(c, slots + 2, KORB_SLICE_MAKE(&slots[1], 1));
}
/* Coerce a format argument to a double as Kernel#Float would. */
static RESULT korb_fmt_float(CTX *c, korb_value *slots, korb_value arg, double *out) {
    slots[1] = arg;
    RESULT r = korb_bi_float(c, slots + 2, KORB_SLICE_MAKE(&slots[1], 1));
    if (r.state == KORB_NORMAL) (void)korb_num_to_d(r.value, out);
    return r;
}

/* %f of an Integer / Rational, exactly (CRuby's sprintf.c): |num| * 10**prec / den rounded half away from zero, then
 * the sign, the point and the width.  spec[1 .. si) holds the flags, width and precision as written. */
/* CRuby's BSD__dtoa (missing/dtoa.c) tries floating-point digit generation first; when the dropped part is
 * within its error bound of one half it rounds half-to-even on the digits, so sprintf("%.2f", 5.015) is "5.02"
 * and "%.2f" of 5.025 (5.02500000000000035...) is "5.02" where glibc rounds exactly.  Returns the double to hand
 * glibc so that it prints CRuby's digits: `v` itself unless that quick path hit the half case.  For %g a kept
 * (not bumped) half case leaves its trailing zeros, which glibc would strip: *g_keep is then the digit count and
 * *g_exp the decimal exponent, else *g_keep is 0. */
static double
korb_fmt_cruby_round(const double v, const char conv, const int prec, int *const g_keep, int *const g_exp)
{
    static const double tens[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                   1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22 };
    static const double bigtens[] = { 1e16, 1e32, 1e64, 1e128, 1e256 };
    const double x = fabs(v);
    *g_keep = 0;
    if (x == 0.0 || !isfinite(x)) return v;
    const bool is_g = conv == 'g' || conv == 'G';
    const bool integral = x == floor(x);
    if (integral && x < 1e15 && !is_g) return v;               /* dtoa's exact small-integer path: glibc agrees */
    char eb[40];
    int bexp;
    const double m2 = 2.0 * frexp(x, &bexp);                   /* dtoa's estimate of floor(log10(x)), maybe 1 high */
    const double kd = (m2 - 1.5) * 0.289529654602168 + 0.1760912590558 + (bexp - 1) * 0.301029995663981;
    int k = (int)kd;
    if (kd < 0.0 && kd != k) k--;
    bool k_check = true;
    if (k >= 0 && k <= 22) { if (x < tens[k]) k--; k_check = false; }
    int ilim, ilim1;
    if (conv == 'f') { ilim = prec + k + 1; ilim1 = ilim - 1; }
    else ilim = ilim1 = (conv == 'e' || conv == 'E') ? prec + 1 : (prec <= 0 ? 1 : prec);
    if (ilim <= 0 || ilim > 14) return v;                      /* no quick path (Quick_max), or ilim 0: no half case */
    double d = x;
    int ieps = 2, i = 0;
    if (k > 0) {
        double ds = tens[k & 0xf];
        int j = k >> 4;
        if (j & 0x10) { j &= 0x10 - 1; d /= bigtens[4]; ieps++; }
        for (; j; j >>= 1, i++) if (j & 1) { ieps++; ds *= bigtens[i]; }
        d /= ds;
    } else if (k < 0) {
        const int j1 = -k;
        d *= tens[j1 & 0xf];
        for (int j = j1 >> 4; j; j >>= 1, i++) if (j & 1) { ieps++; d *= bigtens[i]; }
    }
    if (k_check && d < 1.0) { if (ilim1 <= 0) return v; ilim = ilim1; k--; d *= 10.0; ieps++; }
    double eps = ldexp(ieps * d + 7.0, -52) * tens[ilim - 1];
    char dg[16];
    for (i = 1;; i++, d *= 10.0) {
        const long L = (long)d;
        d -= (double)L;
        dg[i - 1] = (char)('0' + L);
        if (d == 0.0 || i == ilim) break;
    }
    if (i < ilim || d > 0.5 + eps || d < 0.5 - eps) return v;   /* not the half case: dtoa rounds exactly, as glibc */
    const bool up = (dg[ilim - 1] - '0') & 1;                  /* half-even: an odd last digit goes up */
    if (up) {
        int q = ilim - 1;
        while (q >= 0 && dg[q] == '9') dg[q--] = '0';
        if (q < 0) { dg[0] = '1'; k++; } else dg[q]++;
    }
    /* step to the neighbouring double glibc rounds to those digits (the value is within a few ulps of the tie) */
    char want[40];
    {
        int wl = 0;
        want[wl++] = dg[0];
        if (ilim > 1) { want[wl++] = '.'; memcpy(want + wl, dg + 1, (size_t)(ilim - 1)); wl += ilim - 1; }
        snprintf(want + wl, sizeof want - (size_t)wl, "e%+03d", k);
    }
    if (is_g && !up && ilim > 1) {
        /* the small-integer path never trims; the big-number path keeps them when the exact value is above the tie */
        snprintf(eb, sizeof eb, "%.*e", ilim - 1, x);
        if ((integral && k <= 14) || strcmp(eb, want) != 0) { *g_keep = ilim; *g_exp = k; }
    }
    double y = x;
    for (int step = 0; step < 64; step++) {
        snprintf(eb, sizeof eb, "%.*e", ilim - 1, y);
        if (strcmp(eb, want) == 0) return v < 0 ? -y : y;
        y = nextafter(y, up ? INFINITY : 0.0);
    }
    return v;
}

static void korb_fmt_exact_f(FILE *ms, const char *spec, int si, korb_value arg) {
    bool left = false, plus = false, space = false, zero = false, alt = false;
    int k = 1, width = 0, prec = 6;
    for (; k < si && strchr("-+ 0#", spec[k]); k++)
        switch (spec[k]) { case '-': left = true; break; case '+': plus = true; break; case ' ': space = true; break;
                           case '0': zero = true; break; default: alt = true; }
    for (; k < si && isdigit((unsigned char)spec[k]); k++) width = width * 10 + (spec[k] - '0');
    if (k < si && spec[k] == '.') { prec = 0; for (k++; k < si && isdigit((unsigned char)spec[k]); k++) prec = prec * 10 + (spec[k] - '0'); }
    korb_mp_t num, den, t;
    korb_mp_init(t);
    if (KORB_RATIONAL_P(arg)) { korb_to_mpz(VAL2RAT(arg)->num, num); korb_to_mpz(VAL2RAT(arg)->den, den); }
    else { korb_to_mpz(arg, num); korb_mp_init_set_ui(den, 1); }
    const bool neg = korb_mp_sgn(num) < 0;
    korb_mp_abs(num, num);
    korb_mp_ui_pow_ui(t, 10, (unsigned long)prec);
    korb_mp_mul(num, num, t);
    korb_mp_fdiv_q_2exp(t, den, 1);                       /* + den / 2, then floor-divide: half away from zero */
    korb_mp_add(num, num, t);
    korb_mp_fdiv_q(num, num, den);
    char *const d = korb_mp_get_str(NULL, 10, num);
    korb_mp_clear(num); korb_mp_clear(den); korb_mp_clear(t);
    size_t dl = strlen(d);
    const int ilen = (int)dl > prec ? (int)dl - prec : 1;   /* integer digits ("0" when the value is below 1) */
    (void)alt;                                            /* CRuby's exact path ignores `#`: no lone trailing point */
    const int body = ilen + (prec > 0 ? 1 : 0) + prec;
    const char sign = neg ? '-' : plus ? '+' : space ? ' ' : 0;
    const int content = body + (sign ? 1 : 0);
    const int pad = width > content ? width - content : 0;
    if (!left && !zero) for (int p = 0; p < pad; p++) fputc(' ', ms);
    if (sign) fputc(sign, ms);
    if (!left && zero) for (int p = 0; p < pad; p++) fputc('0', ms);
    if ((int)dl > prec) fwrite(d, 1, dl - (size_t)prec, ms); else fputc('0', ms);
    if (prec > 0) fputc('.', ms);
    for (int p = (int)dl; p < prec; p++) fputc('0', ms);   /* leading fraction zeros */
    fwrite(d + ((int)dl > prec ? dl - (size_t)prec : 0), 1, (int)dl > prec ? (size_t)prec : dl, ms);
    if (left) for (int p = 0; p < pad; p++) fputc(' ', ms);
    free(d);
}

/* Parse a `%<name>` reference at fmt[*pi] (which must be '<').  The named
 * value comes from args[0] (a Hash).  Returns 1 and sets *out_arg on success
 * (advancing *pi past '>'); returns -1 with *out_err set on a bad-hash or
 * missing-key error.  `<name>` may appear anywhere in a directive (before or
 * after flags/width/precision), so this is called at each parse point. */
/* An error naming a %<name> / %{name}: its message is in the format's encoding, as CRuby's. */
static RESULT korb_fmt_msg_enc(RESULT r, const uint32_t fenc) {
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value) && KORB_STRING_P(VAL2EXC(r.value)->msg)) {
        const korb_value m = VAL2EXC(r.value)->msg;
        const unsigned char *const mp = (const unsigned char *)korb_str_ptr(VAL2STR(m));
        for (uint32_t j = 0; j < VAL2STR(m)->len; j++)
            if (mp[j] >= 0x80) { KORB_STR_ENC_SET(m, fenc); break; }
    }
    return r;
}


/* a miss is answered by a default value, a default proc, or a Ruby-level #default override (rb_hash_default_value) */
static bool korb_fmt_hash_default_p(CTX *const c, const korb_value h) {
    if (VAL2HASH(h)->default_proc != KORB_NIL || VAL2HASH(h)->default_val != KORB_NIL) return true;
    const korb_value cls = korb_dispatch_class(c, h);
    const struct korb_method *const dm = KORB_CLASS_P(cls) ? korb_find_method_c(c->vm, cls, korb_intern_lit(c->vm, "default", 7), NULL) : NULL;
    return dm != NULL && dm->kind == KORB_METHOD_ISEQ;
}

static int korb_fmt_named_arg(CTX *c, korb_value *slots, const char *fmt, uint32_t flen, const uint32_t fenc,
                              uint32_t *const pi, const korb_value *args, uint32_t argn,
                              korb_value *const out_arg, RESULT *const out_err) {
    uint32_t i = *pi;
    i++; const uint32_t nstart = i;                      /* caller guarantees fmt[i] == '<' */
    while (i < flen && fmt[i] != '>') i++;
    korb_value nh = (argn >= 1) ? args[0] : KORB_NIL;
    if (i >= flen || argn != 1) {                        /* CRuby's get_hash: exactly (fmt, hash) */
        *out_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, i >= flen ? "malformed name - unmatched parenthesis" : "one hash required");
        return -1;
    }
    if (!KORB_HASH_P(nh)) {                              /* rb_check_hash_type: #to_hash, nil = "one hash required" */
        slots[1] = nh;
        const RESULT hr = korb_coerce_to_hash_x(c, slots + 1, &slots[1], true);
        if (UNLIKELY(hr.state != KORB_NORMAL)) { *out_err = hr; return -1; }
        if (hr.value != KORB_TRUE) { *out_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "one hash required"); return -1; }
        nh = slots[1];
    }
    const korb_value key_sym = ID2SYM(korb_intern_enc(c->vm, fmt + nstart, i - nstart, fenc));
    const int32_t hidx = korb_hash_find(VAL2HASH(nh), key_sym);
    if (UNLIKELY(hidx < 0)) {
        if (korb_fmt_hash_default_p(c, nh)) {   /* a default answers (as %{name}) */
            slots[1] = nh; slots[2] = key_sym;
            const RESULT dr = korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "[]", 2), 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(dr.state != KORB_NORMAL)) { *out_err = dr; return -1; }
            if (dr.value != KORB_NIL) { *out_arg = dr.value; *pi = i + 1; return 2; }   /* 2: the caller re-reads its args */
            nh = slots[1];                                /* the receiver cell: the default ran Ruby */
        }
        char km[256]; snprintf(km, sizeof km, "key<%.*s> not found", (int)(i - nstart), fmt + nstart);
        *out_err = korb_fmt_msg_enc(korb_raise_key(c, slots + 1, nh, key_sym, km), fenc);  /* KeyError w/ #receiver + #key */
        return -1;
    }
    *out_arg = korb_hash_pairs(VAL2HASH(nh))[2 * hidx + 1];
    *pi = i + 1;                                          /* step past '>' */
    return 1;
}

/* CRuby's check_name_arg: a %{name} / %<name> after a positional directive.
 * fmt[open] is the opening brace; the name is quoted with its braces. */
static const char *korb_fmt_name_mix(char *buf, size_t bsz, const char *fmt, uint32_t flen, uint32_t open,
                                     bool saw_unnumbered, bool saw_numbered, uint32_t unnumbered_cnt) {
    if (!saw_unnumbered && !saw_numbered) return NULL;
    const char closer = fmt[open] == '{' ? '}' : '>';
    uint32_t e = open + 1;
    while (e < flen && fmt[e] != closer) e++;
    if (e >= flen) return NULL;                          /* unterminated: "malformed name" wins over the mix (CRuby scans the name first) */
    const int nl = (int)(e + 1 - open);
    if (saw_unnumbered) snprintf(buf, bsz, "named%.*s after unnumbered(%u)", nl, fmt + open, unnumbered_cnt);
    else                snprintf(buf, bsz, "named%.*s after numbered", nl, fmt + open);
    return buf;
}

/* `link` is the calling frame's link cell, or NULL when an operator node staged
 * the frame in c->carry_base instead — only needed to place a warning.
 * spread: `a` is the operand list itself (Kernel#format), not String#%'s one operand. */
static void korb_free_charp(char **const p) { free(*p); }
/* an immediate answers #to_ary only through a class-level method (a refinement's is invisible to C) */
static bool korb_imm_to_ary_p(CTX *const c, const korb_value v) {
    const korb_value cls = korb_dispatch_class(c, v);
    return KORB_CLASS_P(cls) && korb_find_method_c(c->vm, cls, korb_intern_lit(c->vm, "to_ary", 6), NULL) != NULL;
}
static RESULT korb_str_format_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const korb_value *link, const bool spread) {
    if (UNLIKELY(KORB_STRING_P(KORB_REF_GET(self)) && !korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_REF_GET(self))))) {
        char msg[96];
        snprintf(msg, sizeof msg, "ASCII incompatible encoding: %s", korb_enc_name_of(c->vm, KORB_STR_ENC(KORB_REF_GET(self))));
        return korb_raise_enc_compat_msg(c, slots, msg);
    }
    const korb_value *const carry = link ? NULL : c->carry_base;
    const uint32_t carry_lb = c->carry_line_bits;
    korb_value single = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_NIL;
    if (!spread && KORB_SLICE_LEN(a) == 1 && !KORB_ARRAY_P(single) && (KORB_OBJECT_P(single) || (UNLIKELY(c->vm->imm_to_ary_defined) && korb_imm_to_ary_p(c, single)))) {   /* a single non-Array arg is coerced via #to_ary (before caching fmt → GC-safe) */
        slots[0] = KORB_REF_GET(self);                  /* root self across the dispatch */
        slots[1] = single;
        if (korb_responds_to_coerce(c, slots + 2, slots[1], korb_intern_lit(c->vm, "to_ary", 6))) {
            const char *onm = korb_type_name(slots[1]);
            RESULT ar = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_ary", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
            if (KORB_ARRAY_P(ar.value)) slots[1] = ar.value;   /* use the array (rooted in slots[1]) */
            else if (ar.value != KORB_NIL)                     /* to_ary gave a non-Array → TypeError (CRuby) */
                return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "can't convert %s into Array (%s#to_ary gives %s)",
                                  onm, onm, korb_coerce_name(c, ar.value));
            /* to_ary → nil: keep the object itself (slots[1] auto-forwarded by GC) as the single arg */
        }
        self = KORB_REF_AT(&slots[0]);                  /* self re-rooted after the possible GC */
        single = slots[1];                               /* array or the (GC-forwarded) object */
        slots++;                                         /* keep self's slot: slots[0] below holds the args */
    }
    const KorbString *fs = VAL2STR(KORB_REF_GET(self));
    uint32_t flen = fs->len;
    /* Copy the format string to a stack buffer so it is immune to any GC a
     * per-directive #to_int/#to_f arg coercion may trigger; a format > the buffer
     * (essentially never) keeps the raw pointer and skips that coercion. */
    char fmtbuf[1024]; const char *fmt;
    char *fmtheap __attribute__((cleanup(korb_free_charp))) = NULL;   /* a longer format: a heap copy, freed on any return */
    if (flen >= sizeof(fmtbuf)) fmtheap = malloc((size_t)flen + 1);
    const bool fmt_stable = flen < sizeof(fmtbuf) || fmtheap != NULL;
    char *const fdst = flen < sizeof(fmtbuf) ? fmtbuf : fmtheap;
    if (fmt_stable) { memcpy(fdst, korb_str_ptr(fs), flen); fdst[flen] = '\0'; fmt = fdst; }
    else fmt = korb_str_ptr(fs);
    slots[0] = spread ? KORB_NIL : single;               /* root the args source for the whole loop (spread: the caller's window) */
    const korb_value *args; uint32_t argn;
    /* an Array operand list resized by a conversion is "array modified during formatting" (CRuby's format_args_check) */
    uint32_t ary_len0 = UINT32_MAX; bool ary_mod = false;
    #define FMT_REREAD_ARGS() do { if (KORB_ARRAY_P(slots[0])) { args = korb_ary_ptr(VAL2ARY(slots[0])); argn = VAL2ARY(slots[0])->len; \
                                       if (argn != ary_len0 && ary_len0 != UINT32_MAX) ary_mod = true; } \
                                   else { args = spread ? a.p : &slots[0]; argn = KORB_SLICE_LEN(a); } } while (0)
    FMT_REREAD_ARGS();
    if (KORB_ARRAY_P(slots[0])) ary_len0 = argn;
    /* Reuse the vm's cached memstream (rewind) instead of mallocing+zeroing a
     * fresh stdio buffer per call.  A re-entrant format (via a user #to_s /
     * #inspect inside %s/%p) takes its own open_memstream. */
    struct korb_vm *const vm = c->vm;
    char *buf = NULL; size_t sz = 0; FILE *ms; const bool shared = !vm->fmt_busy;
    if (shared) {
        if (!vm->fmt_stream) {
            vm->fmt_stream = open_memstream(&vm->fmt_buf, &vm->fmt_sz);
            if (!vm->fmt_stream) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
        }
        vm->fmt_busy = true;
        ms = vm->fmt_stream;
        rewind(ms);                                      /* reuse buffer from offset 0 */
    } else {
        ms = open_memstream(&buf, &sz);
        if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    }
    uint32_t ai = 0; bool err = false; const char *errmsg = NULL;
    /* the result's encoding: the format's, widened by every String argument that
     * is not plain 7-bit (CRuby's rb_enc_check per argument) */
    uint32_t renc = KORB_STR_ENC(KORB_REF_GET(self)), enc_a = 0, enc_b = 0;
    const uint32_t fenc = renc;                          /* the format's own (a %<name>'s Symbol, the error messages) */
    /* the String that decided renc, as (encoding, empty, 7-bit): the String itself would go stale across the %p / %s dispatches */
    uint32_t src_enc = KORB_STR_ENC(KORB_REF_GET(self));
    bool src_empty = VAL2STR(KORB_REF_GET(self))->len == 0, src_asc = korb_str_ascii_only_p(c->vm, KORB_REF_GET(self));
    bool enc_err = false;
    /* CRuby refuses to mix `%1$s` with `%s` in one format string; which one came
     * first decides the wording of the error. */
    bool saw_numbered = false, saw_unnumbered = false, saw_named = false;
    char mixmsg[128];
    RESULT coerce_err = RESULT_OK(KORB_NIL); bool has_coerce_err = false;   /* a #to_int/#to_f arg coercion that raised */
    const uint32_t fmt_to_int = korb_intern_lit(c->vm, "to_int", 6);   /* %c fallback coercion */
    for (uint32_t i = 0; i < flen; i++) {
        if (fmt[i] != '%') { fputc(fmt[i], ms); continue; }
        char spec[80]; int si = 0; spec[si++] = '%';
        bool saw_prec = false;
        bool saw_width_digits = false;   /* CRuby names %*[0-9] when a width is all it got */
        i++;
        if (i < flen && fmt[i] == '%') { fputc('%', ms); continue; }
        /* %<name>spec / %{name}: pull the arg from a Hash by name.  A `<name>`
         * reference may sit anywhere in the directive (before/after any of
         * flags, width, precision) — see TRY_NAMED, applied at each stage. */
        korb_value named_arg = KORB_NIL; bool has_named = false;
        uint32_t named_open = 0, named_end = 0;            /* the `<name>` this directive already took (for a second one's error) */
        #define TRY_NAMED() do { \
            if (has_named && i < flen && (fmt[i] == '<' || fmt[i] == '{')) {   /* "named<key2> after <key>" (CRuby) */ \
                const char cl_ = fmt[i] == '<' ? '>' : '}'; uint32_t e_ = i + 1; \
                while (e_ < flen && fmt[e_] != cl_) e_++; \
                snprintf(mixmsg, sizeof mixmsg, "named%.*s after %.*s", (int)((e_ < flen ? e_ + 1 : flen) - i), fmt + i, \
                         (int)(named_end - named_open), fmt + named_open); \
                errmsg = mixmsg; err = true; \
            } else if (!has_named && i < flen && fmt[i] == '<' && \
                (errmsg = korb_fmt_name_mix(mixmsg, sizeof mixmsg, fmt, flen, i, saw_unnumbered, saw_numbered, ai))) \
                err = true; \
            else if (!has_named && i < flen && fmt[i] == '<') { \
                named_open = i; \
                int _nr = korb_fmt_named_arg(c, slots, fmt, flen, fenc, &i, args, argn, &named_arg, &coerce_err); \
                named_end = i; \
                if (_nr < 0) { has_coerce_err = true; err = true; } \
                else if (_nr > 0) { has_named = true; if (_nr == 2) FMT_REREAD_ARGS(); } \
            } \
        } while (0)
        if (i < flen && fmt[i] == '{') {                   /* %{name}: to_s, no type/width/precision */
            if ((errmsg = korb_fmt_name_mix(mixmsg, sizeof mixmsg, fmt, flen, i, saw_unnumbered, saw_numbered, ai))) { err = true; break; }
            saw_named = true;                              /* named: the Hash argument is not "unused" */
            i++; const uint32_t nstart = i;
            while (i < flen && fmt[i] != '}') i++;
            korb_value nh = (argn >= 1) ? args[0] : KORB_NIL;
            if (i >= flen) { err = true; errmsg = "malformed name - unmatched parenthesis"; break; }
            if (argn != 1) { err = true; errmsg = "one hash required"; break; }
            if (!KORB_HASH_P(nh)) {                        /* CRuby's get_hash: rb_check_hash_type (#to_hash; nil = "one hash required") */
                slots[1] = nh;
                const RESULT hr = korb_coerce_to_hash_x(c, slots + 1, &slots[1], true);
                if (UNLIKELY(hr.state != KORB_NORMAL)) { coerce_err = hr; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
                if (hr.value != KORB_TRUE) { err = true; errmsg = "one hash required"; break; }
                nh = slots[1];
            }
            const korb_value key_sym = ID2SYM(korb_intern_enc(c->vm, fmt + nstart, i - nstart, fenc));
            const int32_t hidx = korb_hash_find(VAL2HASH(nh), key_sym);
            if (hidx >= 0) {
                named_arg = korb_hash_pairs(VAL2HASH(nh))[2 * hidx + 1];
            } else {
                korb_value dv = KORB_NIL;                        /* absent key: honor a non-nil default */
                if (korb_fmt_hash_default_p(c, nh)) {
                    slots[1] = nh; slots[2] = key_sym;     /* nh[key] (proc / value) */
                    RESULT dr = korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "[]", 2), 0, 1, NULL, NULL, NULL);
                    if (UNLIKELY(dr.state != KORB_NORMAL)) { coerce_err = dr; has_coerce_err = true; err = true; break; }
                    FMT_REREAD_ARGS();
                    dv = dr.value; nh = slots[1];          /* the receiver cell: the default ran Ruby */
                }
                if (dv == KORB_NIL) {                       /* no default, or default gave nil → KeyError (w/ #receiver + #key) */
                    char km[256]; snprintf(km, sizeof km, "key{%.*s} not found", (int)(i - nstart), fmt + nstart);
                    coerce_err = korb_fmt_msg_enc(korb_raise_key(c, slots + 1, nh, key_sym, km), fenc);
                    has_coerce_err = true; err = true; break;
                }
                named_arg = dv;
            }
            if (KORB_STRING_P(named_arg)) fwrite(korb_str_ptr(VAL2STR(named_arg)), 1, VAL2STR(named_arg)->len, ms);
            else if (KORB_OBJECT_P(named_arg) && fmt_stable) {   /* user object: dispatch #to_s (honours overrides) */
                slots[1] = named_arg;
                RESULT sr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) { coerce_err = sr; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
                if (KORB_STRING_P(sr.value)) fwrite(korb_str_ptr(VAL2STR(sr.value)), 1, VAL2STR(sr.value)->len, ms);
                else korb_fprint_to_s(c, ms, slots[1]);               /* a #to_s that gives a non-String: rb_any_to_s of the receiver */
            }
            else korb_fprint_to_s(c, ms, named_arg);
            continue;                                      /* for-loop i++ steps past the close */
        }
        TRY_NAMED(); if (err) break;                       /* %<name> right after '%' */
        /* %N$ positional index (1-based); only when not named. */
        int explicit_idx = -1;
        if (!has_named) {
            const uint32_t save = i; int num = 0; bool any = false;
            while (i < flen && isdigit((unsigned char)fmt[i])) { if (__builtin_mul_overflow(num, 10, &num) || __builtin_add_overflow(num, fmt[i] - '0', &num)) { err = true; errmsg = "width too big"; break; } any = true; i++; }
            if (err) break;
            if (any && i < flen && fmt[i] == '$') { explicit_idx = num ? num - 1 : -2; i++; }
            else i = save;                                 /* plain width digits → reparse below */
        }
        if (explicit_idx == -2) { err = true; errmsg = "malformed format string - %$"; break; }   /* `%0$s`: indexes are 1-based */
        #define FMT_NOTE_NUMBERED() do { if (explicit_idx >= 0 && !saw_unnumbered && !saw_named) saw_numbered = true; } while (0)
        FMT_NOTE_NUMBERED();                               /* a `*` / <name> later in this directive sees it (CRuby's posarg) */
        if (explicit_idx >= 0 && (uint32_t)explicit_idx >= argn && !saw_unnumbered && !saw_named) { err = true; errmsg = "too few arguments"; break; }   /* CRuby's GETNTHARG runs at the `N$` */
        if (explicit_idx >= 0 && i < flen && fmt[i] == '{' &&
            (errmsg = korb_fmt_name_mix(mixmsg, sizeof mixmsg, fmt, flen, i, saw_unnumbered, saw_numbered, ai))) { err = true; break; }
        while (i < flen && fmt[i] != '\0' && strchr("-+ 0#", fmt[i])) { if (si < 70) spec[si++] = fmt[i]; i++; }   /* strchr matches the terminator */
        if (explicit_idx < 0 && !has_named && i < flen && isdigit((unsigned char)fmt[i])) {
            const uint32_t save = i; int num = 0;          /* %-N$… : N$ may follow the flags */
            while (i < flen && isdigit((unsigned char)fmt[i])) { if (__builtin_mul_overflow(num, 10, &num) || __builtin_add_overflow(num, fmt[i] - '0', &num)) { err = true; errmsg = "width too big"; break; } i++; }
            if (err) break;
            if (i < flen && fmt[i] == '$') { explicit_idx = num ? num - 1 : -2; i++; }
            else i = save;                                 /* plain width digits → reparse below */
        }
        if (explicit_idx == -2) { err = true; errmsg = "malformed format string - %$"; break; }
        FMT_NOTE_NUMBERED();
        if (explicit_idx >= 0 && (uint32_t)explicit_idx >= argn && !saw_unnumbered && !saw_named) { err = true; errmsg = "too few arguments"; break; }   /* CRuby's GETNTHARG runs at the `N$` */
        TRY_NAMED(); if (err) break;                       /* %flags<name>… */
        if (i < flen && fmt[i] == '*') {                   /* dynamic width: `*` (next arg) or `*N$` (positional) */
            i++;
            if (i >= flen) { err = true; errmsg = "malformed format string - %*[0-9]"; break; }   /* CRuby's GETNUM runs before the argument is fetched */
            korb_value wv; bool wmiss = false;                 /* wmiss: no argument was there for the width (not a nil one) */
            { int wnum = 0; long long wl = 0; bool wany = false; const uint32_t sv = i;
              while (i < flen && isdigit((unsigned char)fmt[i])) { if (wl <= 2147483647LL) wl = wl * 10 + (fmt[i]-'0'); wany = true; i++; }
              if (wany && i < flen && fmt[i] == '$' && wl > 2147483647LL) { err = true; errmsg = "width too big"; break; }   /* the index does not fit (CRuby's GETNUM) */
              if (wany && i < flen && fmt[i] == '$' && wl == 0) { err = true; errmsg = "invalid index - 0$"; break; }
              if (has_named && wany && i < flen && fmt[i] == '$') { snprintf(mixmsg, sizeof mixmsg, "numbered(%d) after named", (int)wl); errmsg = mixmsg; err = true; break; }   /* CRuby's GETPOSARG, before any #to_int */
              if (has_named && !(wany && i < flen && fmt[i] == '$')) { snprintf(mixmsg, sizeof mixmsg, "unnumbered(%u) mixed with named", ai + 1); errmsg = mixmsg; err = true; break; }
              if (wany && i < flen && fmt[i] == '$' && saw_unnumbered) { snprintf(mixmsg, sizeof mixmsg, "numbered(%d) after unnumbered(%u)", (int)wl, ai); errmsg = mixmsg; err = true; break; }
              if (wany && i < flen && fmt[i] == '$') { wnum = (int)wl; i++; wmiss = !((uint32_t)(wnum-1) < argn); wv = !wmiss ? args[wnum-1] : KORB_NIL; saw_numbered = true; }
              else {
                  if (saw_numbered) { snprintf(mixmsg, sizeof mixmsg, "unnumbered(%u) mixed with numbered", ai + 1); errmsg = mixmsg; err = true; break; }
                  i = sv; wmiss = !(ai < argn); wv = !wmiss ? args[ai++] : KORB_NIL; saw_unnumbered = true;
              } }
            named_arg = KORB_NIL;                           /* none here (a named one broke out above); codeql addr_value_after_gc */
            korb_sword_t w;
            slots[1] = wv;                                  /* a `*` width may be any #to_int object */
            const bool wask = !korb_to_index(wv, &w) && (KORB_OBJECT_P(wv) || KORB_RATIONAL_P(wv)) && korb_responds_to_coerce_p(c, slots + 2, &slots[1], fmt_to_int);
            wv = slots[1];
            if (UNLIKELY(KORB_COMPLEX_P(wv))) {             /* Numeric#to_int: an exact-0 imaginary is its real part, else RangeError */
                if (VAL2CPX(wv)->im != LONG2FIX(0)) { coerce_err = korb_raise_complex_conv(c, slots + 2, wv, "Integer"); has_coerce_err = true; err = true; break; }
                wv = VAL2CPX(wv)->re;
            }
            if (wask) {
                FMT_REREAD_ARGS();
                const char *const wnm = korb_coerce_name(c, slots[1]);   /* interned: outlives the dispatch */
                RESULT wr = korb_send_impl(c, slots + 2, fmt_to_int, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(wr.state != KORB_NORMAL)) { coerce_err = wr; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
                if (UNLIKELY(!KORB_INTEGER_P(wr.value))) {   /* rb_to_int names the converter */
                    coerce_err = korb_raise(c, slots + 2, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)",
                                            wnm, wnm, korb_coerce_name(c, wr.value));
                    has_coerce_err = true; err = true; break;
                }
                wv = wr.value;
            }
            if (!korb_to_index(wv, &w)) {
                if (wmiss) { err = true; errmsg = i >= flen ? "malformed format string - %*[0-9]" : "too few arguments"; break; }   /* no argument for the width */
                if (!KORB_INTEGER_P(wv)) { coerce_err = korb_raise_no_int(c, slots + 1, wv); has_coerce_err = true; err = true; break; }   /* "a" for `*`: not an Integer */
                if (korb_big_over_long(wv)) { coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "bignum too big to convert into 'long'"); has_coerce_err = true; err = true; break; }
                err = true; errmsg = "width too big"; break;
            }
            if (w > 2147483647L || w < -2147483647L - 1) {   /* NUM2INT (CRuby) */
                coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", (long)w, w > 0 ? "big" : "small");
                has_coerce_err = true; err = true; break;
            }
            if (w == -2147483647L - 1) { err = true; errmsg = "width too big"; break; }
            if (w < 0) { if (si < 70) spec[si++] = '-'; w = -w; }                           /* negative width → left-justify */
            si += snprintf(spec + si, sizeof(spec) - (size_t)si, "%ld", (long)w);
            saw_width_digits = true;                        /* a `*` width counts for the %*[0-9] message too */
            if (i < flen && (fmt[i] == '*' || (fmt[i] >= '1' && fmt[i] <= '9'))) { err = true; errmsg = "width given twice"; break; }   /* %**d / %*5d (CHECK_FOR_WIDTH) */
        } else {
            long long wv = 0;                               /* a literal width must fit an int (CRuby's GETNUM) */
            while (i < flen && isdigit((unsigned char)fmt[i])) { if (wv < 100000000000LL) wv = wv * 10 + (fmt[i] - '0'); if (si < 70) spec[si++] = fmt[i]; i++; saw_width_digits = true; }
            if (wv > 2147483647LL) { err = true; errmsg = "width too big"; break; }
            if (saw_width_digits && i < flen && fmt[i] == '*') { err = true; errmsg = "width given twice"; break; }   /* %5*d */
            if (saw_width_digits && i < flen && fmt[i] == '$' && (has_named || explicit_idx >= 0)) {   /* %<a>1$d / %1$2$d */
                snprintf(mixmsg, sizeof mixmsg, "value given twice - %lld$", wv); errmsg = mixmsg; err = true; break;
            }
        }
        if (i < flen && fmt[i] != '\0' && strchr("-+ 0#", fmt[i])) { err = true; errmsg = "flag after width"; break; }   /* CRuby's CHECK_FOR_FLAGS */
        TRY_NAMED(); if (err) break;                       /* %flagsWIDTH<name>… */
        if (i < flen && fmt[i] == '.') {
            i++; saw_prec = true;
            if (i < flen && fmt[i] == '*') {               /* dynamic precision: `*` or `*N$` */
                i++;
                if (i >= flen) { err = true; errmsg = "malformed format string - %*[0-9]"; break; }   /* CRuby's GETNUM runs before the argument is fetched */
                korb_value pv; bool pmiss = false;                 /* no argument was there for the precision */
                { int pnum = 0; bool pany = false; const uint32_t sv = i;
                  while (i < flen && isdigit((unsigned char)fmt[i])) { pnum = pnum * 10 + (fmt[i]-'0'); pany = true; i++; }
                  if (pany && i < flen && fmt[i] == '$' && (i - sv > 9)) { err = true; errmsg = "prec too big"; break; }   /* the index does not fit (CRuby) */
                  if (pany && i < flen && fmt[i] == '$' && pnum == 0) { err = true; errmsg = "invalid index - 0$"; break; }
                  if (has_named && pany && i < flen && fmt[i] == '$') { snprintf(mixmsg, sizeof mixmsg, "numbered(%d) after named", pnum); errmsg = mixmsg; err = true; break; }   /* CRuby's GETPOSARG, before any #to_int */
                  if (has_named && !(pany && i < flen && fmt[i] == '$')) { snprintf(mixmsg, sizeof mixmsg, "unnumbered(%u) mixed with named", ai + 1); errmsg = mixmsg; err = true; break; }
                  if (pany && i < flen && fmt[i] == '$' && saw_unnumbered) { snprintf(mixmsg, sizeof mixmsg, "numbered(%d) after unnumbered(%u)", pnum, ai); errmsg = mixmsg; err = true; break; }
                  if (pany && i < flen && fmt[i] == '$') { i++; pmiss = !((uint32_t)(pnum-1) < argn); pv = !pmiss ? args[pnum-1] : KORB_NIL; saw_numbered = true; }
                  else {
                      if (saw_numbered) { snprintf(mixmsg, sizeof mixmsg, "unnumbered(%u) mixed with numbered", ai + 1); errmsg = mixmsg; err = true; break; }
                      i = sv; pmiss = !(ai < argn); pv = !pmiss ? args[ai++] : KORB_NIL; saw_unnumbered = true;
                  } }
                named_arg = KORB_NIL;                       /* as for the width */
                korb_sword_t pl;
                slots[1] = pv;                              /* a `*` precision may be any #to_int object, like the width */
                const bool pask = !korb_to_index(pv, &pl) && (KORB_OBJECT_P(pv) || KORB_RATIONAL_P(pv)) && korb_responds_to_coerce_p(c, slots + 2, &slots[1], fmt_to_int);
                pv = slots[1];
                if (UNLIKELY(KORB_COMPLEX_P(pv))) {
                    if (VAL2CPX(pv)->im != LONG2FIX(0)) { coerce_err = korb_raise_complex_conv(c, slots + 2, pv, "Integer"); has_coerce_err = true; err = true; break; }
                    pv = VAL2CPX(pv)->re;
                }
                if (pask) {
                    FMT_REREAD_ARGS();
                    const char *const pnm = korb_coerce_name(c, slots[1]);
                    RESULT pr = korb_send_impl(c, slots + 2, fmt_to_int, 0, 0, NULL, NULL, NULL);
                    if (UNLIKELY(pr.state != KORB_NORMAL)) { coerce_err = pr; has_coerce_err = true; err = true; break; }
                    FMT_REREAD_ARGS();
                    if (UNLIKELY(!KORB_INTEGER_P(pr.value))) {
                        coerce_err = korb_raise(c, slots + 2, KORB_E_TYPE, 0, "can't convert %s into Integer (%s#to_int gives %s)",
                                                pnm, pnm, korb_coerce_name(c, pr.value));
                        has_coerce_err = true; err = true; break;
                    }
                    pv = pr.value;
                }
                if (!korb_to_index(pv, &pl)) {
                    if (pmiss) { err = true; errmsg = i >= flen ? "malformed format string - %*[0-9]" : "too few arguments"; break; }
                    if (!KORB_INTEGER_P(pv)) { coerce_err = korb_raise_no_int(c, slots + 1, pv); has_coerce_err = true; err = true; break; }   /* nil / String: not an Integer */
                    if (korb_big_over_long(pv)) { coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "bignum too big to convert into 'long'"); has_coerce_err = true; err = true; break; }
                    err = true; errmsg = "precision too big"; break;
                }
                if (pl > 2147483647L || pl < -2147483647L - 1) {   /* NUM2INT (CRuby) */
                    coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", (long)pl, pl > 0 ? "big" : "small");
                    has_coerce_err = true; err = true; break;
                }
                if (pl >= 0) si += snprintf(spec + si, sizeof(spec) - (size_t)si, ".%ld", (long)pl);   /* negative precision → ignored (CRuby) */
            } else {
                { const uint32_t ps = i; long long pv2 = 0;      /* a literal precision must fit an int */
                  while (i < flen && isdigit((unsigned char)fmt[i])) { if (pv2 < 1000000000LL) pv2 = pv2 * 10 + (fmt[i]-'0'); i++; }
                  if (pv2 > 2147483647LL / 2) { err = true; errmsg = "precision too big"; break; }
                  i = ps; }
                if (si < 70) spec[si++] = '.';
                saw_width_digits = true;                          /* an unfinished `%.` names %*[0-9] as well (CRuby) */
                while (i < flen && isdigit((unsigned char)fmt[i])) { if (si < 70) spec[si++] = fmt[i]; i++; }
            }
        }
        if (i < flen && fmt[i] != '\0' && strchr("-+ 0#", fmt[i])) { err = true; errmsg = saw_prec ? "flag after precision" : "flag after width"; break; }
        /* trailing positional value index `N$` (after width/precision), e.g.
         * `%*1$.*2$3$d` — the value comes from arg N.  Only digits here can be
         * this index (plain width digits were consumed above). */
        if (explicit_idx < 0 && !has_named && i < flen && isdigit((unsigned char)fmt[i])) {
            const uint32_t save = i; int num = 0;
            while (i < flen && isdigit((unsigned char)fmt[i])) { if (__builtin_mul_overflow(num, 10, &num) || __builtin_add_overflow(num, fmt[i] - '0', &num)) { err = true; errmsg = "width too big"; break; } i++; }
            if (err) break;
            if (i < flen && fmt[i] == '$') { explicit_idx = num ? num - 1 : -2; i++; }
            else i = save;
        } else if (explicit_idx >= 0 && i < flen && isdigit((unsigned char)fmt[i])) {   /* a second N$ for the value */
            const uint32_t save = i; long long num = 0;
            while (i < flen && isdigit((unsigned char)fmt[i])) { if (num < 100000000000LL) num = num * 10 + (fmt[i] - '0'); i++; }
            if (i < flen && fmt[i] == '$') { snprintf(mixmsg, sizeof mixmsg, "value given twice - %lld$", num); errmsg = mixmsg; err = true; break; }
            i = save;
        }
        TRY_NAMED(); if (err) break;                       /* %flagsWIDTH.PREC<name>type */
        #undef TRY_NAMED
        if (i >= flen) {
            err = true;
            errmsg = (si == 1 && explicit_idx < 0 && !has_named) ? "incomplete format specifier; use %% (double %) instead"
                  : saw_width_digits                       ? "malformed format string - %*[0-9]"
                                                           : "malformed format string";
            break;
        }
        char conv;
        if (fmt[i] == '{') {                               /* %[flags][width][.prec]{name}: named value to_s (implicit 's') */
            if ((errmsg = korb_fmt_name_mix(mixmsg, sizeof mixmsg, fmt, flen, i, saw_unnumbered, saw_numbered, ai))) { err = true; break; }
            saw_named = true;
            i++; const uint32_t nstart = i;
            while (i < flen && fmt[i] != '}') i++;
            korb_value nh = (argn >= 1) ? args[0] : KORB_NIL;
            if (i >= flen) { err = true; errmsg = "malformed name - unmatched parenthesis"; break; }
            if (argn != 1) { err = true; errmsg = "one hash required"; break; }
            if (!KORB_HASH_P(nh)) {                        /* CRuby's get_hash: rb_check_hash_type (#to_hash; nil = "one hash required") */
                slots[1] = nh;
                const RESULT hr = korb_coerce_to_hash_x(c, slots + 1, &slots[1], true);
                if (UNLIKELY(hr.state != KORB_NORMAL)) { coerce_err = hr; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
                if (hr.value != KORB_TRUE) { err = true; errmsg = "one hash required"; break; }
                nh = slots[1];
            }
            const korb_value ksym = ID2SYM(korb_intern_enc(c->vm, fmt + nstart, i - nstart, fenc));
            const int32_t hidx = korb_hash_find(VAL2HASH(nh), ksym);
            if (UNLIKELY(hidx < 0)) {
                char km[256]; snprintf(km, sizeof km, "key{%.*s} not found", (int)(i - nstart), fmt + nstart);
                coerce_err = korb_fmt_msg_enc(korb_raise_key(c, slots + 1, nh, ksym, km), fenc);  /* KeyError w/ #receiver + #key */
                has_coerce_err = true; err = true; break;
            }
            named_arg = korb_hash_pairs(VAL2HASH(nh))[2 * hidx + 1]; has_named = true; conv = 's';   /* i at '}'; loop i++ steps past it */
        } else conv = fmt[i];
        /* strchr matches the terminator, so a NUL conversion char must be rejected first */
        if (!has_named && conv != '%' && (conv == '\0' || !strchr("diufeEgGaAxXoBbcsp", conv))) {   /* bad conversion beats arity errors */
            if (isprint((unsigned char)conv)) snprintf(mixmsg, sizeof mixmsg, "malformed format string - %%%c", conv);
            else                              snprintf(mixmsg, sizeof mixmsg, "malformed format string");
            errmsg = mixmsg; err = true; break;
        }
        const bool sequential = (!has_named && explicit_idx < 0);
        if (conv != '%' && !has_named) {
            if (explicit_idx >= 0) {
                if (saw_unnumbered) { snprintf(mixmsg, sizeof mixmsg, "numbered(%d) after unnumbered(%u)", explicit_idx + 1, ai); errmsg = mixmsg; err = true; break; }
                if (saw_named) { snprintf(mixmsg, sizeof mixmsg, "numbered(%d) after named", explicit_idx + 1); errmsg = mixmsg; err = true; break; }
                saw_numbered = true;
            } else {
                if (saw_numbered) { snprintf(mixmsg, sizeof mixmsg, "unnumbered(%u) mixed with numbered", ai + 1); errmsg = mixmsg; err = true; break; }
                if (saw_named) { snprintf(mixmsg, sizeof mixmsg, "unnumbered(%u) mixed with named", ai + 1); errmsg = mixmsg; err = true; break; }
                saw_unnumbered = true;
            }
        } else if (has_named) saw_named = true;
        if (sequential && conv != '%' && ai >= argn) { err = true; errmsg = "too few arguments"; break; }
        if (explicit_idx >= 0 && (uint32_t)explicit_idx >= argn && conv != '%') { err = true; errmsg = "too few arguments"; break; }
        korb_value arg = has_named ? named_arg
                  : (explicit_idx >= 0 ? ((uint32_t)explicit_idx < argn ? args[explicit_idx] : KORB_NIL)
                                       : ((ai < argn) ? args[ai] : KORB_NIL));
        if (sequential && conv != '%') ai++;               /* advance only for a sequential arg */
        switch (conv) {
          case 'd': case 'i': case 'u': {
            /* Coerce to an Integer as Kernel#Integer (String base-0 / #to_int→#to_i
             * / Float trunc / Rational trunc), then render Fixnum or Bignum. */
            if (!FIXNUM_P(arg) && !KORB_BIGNUM_P(arg)) {
                RESULT ir = korb_fmt_integer(c, slots, arg);
                if (UNLIKELY(ir.state != KORB_NORMAL)) { coerce_err = ir; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS(); arg = ir.value;
            }
            if (KORB_BIGNUM_P(arg)) {                     /* Bignum: let GMP honour the flags/width via %Zd */
                if (memchr(spec, '.', (size_t)si) != NULL) {   /* a precision cancels the 0 flag, as C does for a Fixnum (GMP pads with 0) */
                    for (int k = 1; k < si && strchr("-+ #0", spec[k]); k++)
                        if (spec[k] == '0') { memmove(spec + k, spec + k + 1, (size_t)(si - k)); si--; k--; }
                }
                spec[si++] = 'Z'; spec[si++] = 'd'; spec[si] = '\0';
                korb_mp_t z; korb_to_mpz(arg, z);
                korb_mp_fprintf(ms, spec, z);
                korb_mp_clear(z);
                break;
            }
            spec[si++] = 'l'; spec[si++] = 'l'; spec[si++] = 'd'; spec[si] = '\0';   /* ll: long is 32 bits on wasm32 */
            fprintf(ms, spec, (long long)FIX2LONG(arg));
            break;
          }
          case 'f': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {   /* a/A = hex float (C printf) */
            if (conv == 'f' && (KORB_BIGNUM_P(arg) || KORB_RATIONAL_P(arg) ||   /* exact, not via a double (CRuby) */
                                (FIXNUM_P(arg) && (FIX2LONG(arg) > ((korb_sword_t)1 << 53) || FIX2LONG(arg) < -((korb_sword_t)1 << 53) ||
                                                   memchr(spec, '#', (size_t)si) != NULL)))) {   /* a smaller one is exact in a double, but takes no `#` */
                korb_fmt_exact_f(ms, spec, si, arg);
                break;
            }
            double v;
            if (UNLIKELY(!korb_num2dbl_conv(arg, &v))) {     /* coerce via Kernel#Float (String parse / #to_f) */
                RESULT fr = korb_fmt_float(c, slots, arg, &v);
                if (UNLIKELY(fr.state != KORB_NORMAL)) { coerce_err = fr; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
            }
            if (UNLIKELY(isinf(v) || isnan(v))) {
                /* CRuby renders non-finite floats as "Inf"/"NaN" (fixed casing,
                 * never C's inf/INF/nan), honouring sign + width but ignoring
                 * precision and the 0-pad flag (width is space-padded). */
                bool left = false, plus = false, space = false; int width = 0;
                for (int k = 1; k < si; k++) {
                    const char sc = spec[k];
                    if (sc == '-') left = true;
                    else if (sc == '+') plus = true;
                    else if (sc == ' ') space = true;
                    else if (sc == '.') break;                 /* precision: stop scanning width */
                    else if (isdigit((unsigned char)sc)) { if (sc != '0' || width) width = width * 10 + (sc - '0'); }
                }
                char body[8]; int bi = 0;
                if (v < 0)               body[bi++] = '-';   /* false for a NaN: "+NaN" / " NaN" take the flags (CRuby) */
                else if (plus)           body[bi++] = '+';
                else if (space)          body[bi++] = ' ';
                const char *word = isnan(v) ? "NaN" : "Inf";
                body[bi++] = word[0]; body[bi++] = word[1]; body[bi++] = word[2];
                const int pad = width > bi ? width - bi : 0;
                if (left) { fwrite(body, 1, (size_t)bi, ms); for (int p = 0; p < pad; p++) fputc(' ', ms); }
                else      { for (int p = 0; p < pad; p++) fputc(' ', ms); fwrite(body, 1, (size_t)bi, ms); }
                break;
            }
            spec[si++] = conv; spec[si] = '\0';
            if (UNLIKELY(conv == 'a' || conv == 'A')) {
                /* CRuby keeps the leading hex digit 1: a subnormal is normalized (0x1p-1074, glibc 0x0.0000000000001p-1022)
                 * and a rounding carry moves into the exponent (%.0a of 1.5 is 0x1p+1, glibc 0x2p+0).  Format (a subnormal
                 * times 2**64) with glibc, then fix the exponent. */
                const bool sub = fpclassify(v) == FP_SUBNORMAL;
                char hb[160];
                const int hl = snprintf(hb, sizeof hb, spec, sub ? ldexp(v, 64) : v);
                char *const x = hl > 0 && hl < (int)sizeof hb ? strpbrk(hb, "xX") : NULL;
                char *const pp = x ? strpbrk(x, "pP") : NULL;
                char *dg = x ? x + 1 : NULL;                       /* the leading digit; a 0 flag puts zeros before it */
                while (dg && pp && dg[0] == '0' && dg + 1 < pp && dg[1] != '.') dg++;
                if (pp && dg && dg[0] && (sub || dg[0] == '2')) {
                    long ex = strtol(pp + 1, NULL, 10) - (sub ? 64 : 0);
                    if (dg[0] == '2') { dg[0] = '1'; ex += 1; }
                    char eb[24]; const int el = snprintf(eb, sizeof eb, "%+ld", ex);
                    char *after = pp + 1; while (*after == '+' || *after == '-' || isdigit((unsigned char)*after)) after++;
                    const int grow = el - (int)(after - (pp + 1));     /* a longer exponent eats leading blanks (right-justified width) */
                    int lead = 0;
                    while (grow > 0 && hb[lead] == ' ' && lead < grow) lead++;
                    fwrite(hb + lead, 1, (size_t)(pp + 1 - (hb + lead)), ms);
                    fwrite(eb, 1, (size_t)el, ms);
                    fputs(after, ms);
                    break;
                }
                if (hl > 0 && hl < (int)sizeof hb) { fwrite(hb, 1, (size_t)hl, ms); break; }
            }
            {
                int fprec = 6, g_keep, g_exp;
                char *const dot = memchr(spec, '.', (size_t)si);
                if (dot != NULL) fprec = atoi(dot + 1);
                v = korb_fmt_cruby_round(v, conv, fprec, &g_keep, &g_exp);
                if (g_keep > 0 && memchr(spec, '#', (size_t)si) == NULL) {   /* print exactly those digits */
                    const int expt = g_exp + 1;
                    const bool estyle = expt <= -4 || (expt > fprec && expt > 1);
                    char *const at = dot != NULL ? dot : spec + si - 1;
                    sprintf(at, ".%d%c", estyle ? g_keep - 1 : (g_keep - expt > 0 ? g_keep - expt : 0),
                            estyle ? (conv == 'G' ? 'E' : 'e') : 'f');
                } else if ((conv == 'g' || conv == 'G') && isfinite(v) && fprec <= 300 && memchr(spec, '#', (size_t)si) != NULL) {
                    /* glibc's %#g drops the zeros after a rounding carry (999999.5 → "1.e+06"); pick e / f by the rounded exponent */
                    const int P = fprec == 0 ? 1 : fprec;
                    char eb[400]; snprintf(eb, sizeof eb, "%.*e", P - 1, v);
                    const char *const ep = strchr(eb, 'e');
                    const int X = ep ? atoi(ep + 1) : 0;
                    const bool estyle = X < -4 || X >= P;
                    char *const at = dot != NULL ? dot : spec + si - 1;
                    sprintf(at, ".%d%c", estyle ? P - 1 : P - 1 - X, estyle ? (conv == 'G' ? 'E' : 'e') : 'f');
                }
            }
            fprintf(ms, spec, v);
            break;
          }
          case 'x': case 'X': case 'o': case 'b': case 'B': {
            if (!FIXNUM_P(arg) && !KORB_BIGNUM_P(arg)) {  /* coerce via Kernel#Integer (String / #to_int→#to_i / Rational trunc) */
                RESULT ir = korb_fmt_integer(c, slots, arg);
                if (UNLIKELY(ir.state != KORB_NORMAL)) { coerce_err = ir; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS(); arg = ir.value;
            }
            const int base = (conv == 'o') ? 8 : (conv == 'b' || conv == 'B') ? 2 : 16;
            const bool upper = (conv == 'X' || conv == 'B');
            bool left = false, zero = false, alt = false, plus = false, space = false, has_prec = false;
            int width = 0, prec = 0; bool in_prec = false;   /* parse flags / width / precision from spec */
            for (int k = 1; k < si; k++) {
                const char sc = spec[k];
                if (sc == '.') { in_prec = true; has_prec = true; }
                else if (isdigit((unsigned char)sc)) {
                    if (in_prec) prec = prec * 10 + (sc - '0');
                    else if (sc != '0' || width) width = width * 10 + (sc - '0');
                    else zero = true;                                    /* leading 0 = pad flag */
                }
                else if (sc == '-') left = true;
                else if (sc == '#') alt = true;
                else if (sc == '+') plus = true;
                else if (sc == ' ') space = true;
            }
            korb_mp_t z; korb_to_mpz(arg, z);
            korb_fmt_radix(ms, z, base, upper, left, zero, alt, plus, space, width, has_prec, prec);
            korb_mp_clear(z);
            break;
          }
          case 'p':
          case 's': {
            if (conv == 'p') {
                if (UNLIKELY(!fmt_stable)) {
                    coerce_err = korb_raise_nested(c, slots + 1, "Object", "NoMemoryError", "failed to allocate memory");
                    has_coerce_err = true;
                    err = true;
                    break;
                }
                slots[1] = arg;
                const RESULT ir = korb_inspect_value(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7));
                if (UNLIKELY(ir.state != KORB_NORMAL)) { coerce_err = ir; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
                arg = ir.value;
            }
            /* Thread / Fiber: the C printer has no form for them (irb's jobs prints threads with %s);
             * Array / Hash: the C printer would not call the elements' own #inspect */
            #define KORB_FMT_ASK_P(v) (AROH_IS_GC_OBJECT(v) && (KORB_OBJ_TYPE(v) == KORB_OBJ_THREAD || KORB_OBJ_TYPE(v) == KORB_OBJ_FIBER || \
                                                             KORB_OBJ_TYPE(v) == KORB_OBJ_ARRAY || KORB_OBJ_TYPE(v) == KORB_OBJ_HASH))
            /* fprintf stops at a NUL; a Ruby String may carry one.  A bare "%s"
             * (no width/precision) can write the bytes straight through. */
            #define KORB_FMT_S_WRITE(out, sp, buf, len) do { \
                if ((buf) != NULL && strcmp((sp), "%s") == 0) fwrite((buf), 1, (len), (out)); \
                else fprintf((out), (sp), (buf) ? (buf) : ""); \
            } while (0)
            spec[si++] = 's'; spec[si] = '\0';
            if (KORB_STRING_P(arg)) {
                if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, src_enc)) && VAL2STR(arg)->len > 0 && KORB_STR_ENC(arg) != src_enc &&
                    korb_str_ascii_only_p(c->vm, arg)) {   /* a wide result (UTF-16 / 32) takes only its own encoding after the first piece */
                    enc_a = src_enc; enc_b = KORB_STR_ENC(arg);
                    enc_err = true; err = true; break;
                }
                if (!korb_str_ascii_only_p(c->vm, arg)) {   /* only a non-7-bit argument decides */
                    uint32_t ne;
                    if (UNLIKELY(!korb_str_enc_combine_lraw(c->vm, src_enc, src_empty || ftell(ms) == 0, src_asc, arg, &ne))) {
                        enc_a = src_enc; enc_b = KORB_STR_ENC(arg);
                        enc_err = true; err = true; break;
                    }
                    renc = ne;                             /* later arguments check against it */
                    src_enc = KORB_STR_ENC(arg); src_empty = VAL2STR(arg)->len == 0; src_asc = false;
                }
                /* a precision counts CHARACTERS (CRuby); fprintf would count
                 * bytes, so a multi-byte argument is pre-truncated and the
                 * precision dropped from the spec. */
                /* Width AND precision count CHARACTERS (CRuby); fprintf counts
                 * bytes, so a multi-byte argument is padded/truncated here. */
                int pdot = -1;
                for (int k = 1; k < si; k++) if (spec[k] == '.') { pdot = k; break; }
                bool left = false; int width = 0;
                for (int k = 1; k < (pdot >= 0 ? pdot : si - 1); k++) {
                    if (spec[k] == '-') left = true;
                    else if (isdigit((unsigned char)spec[k])) width = width * 10 + (spec[k] - '0');
                }
                if ((pdot >= 0 || width > 0) && !KORB_ENC_SB(c->vm, KORB_STR_ENC(arg)) &&
                    !korb_str_ascii_only_p(c->vm, arg)) {
                    int prec = -1;                            /* -1 = no precision → whole string */
                    if (pdot >= 0) { prec = 0;
                        for (int k = pdot + 1; k < si && isdigit((unsigned char)spec[k]); k++) prec = prec * 10 + (spec[k] - '0'); }
                    const KorbString *const as = VAL2STR(arg);
                    const char *const ab = korb_str_ptr(as);
                    const uint32_t aenc = KORB_STR_ENC(arg);
                    uint32_t bl = as->len;                    /* byte length of the first `prec` characters */
                    if (prec >= 0) {
                        bl = 0;
                        for (int ch = 0; ch < prec && bl < as->len; ch++)
                            bl += korb_re_char_len(c->vm, aenc, (const unsigned char *)ab, bl, as->len);
                    }
                    uint32_t cc = 0;                          /* characters kept */
                    for (uint32_t bi2 = 0; bi2 < bl; cc++)
                        bi2 += korb_re_char_len(c->vm, aenc, (const unsigned char *)ab, bi2, bl);
                    const int pad = (width > (int)cc) ? width - (int)cc : 0;
                    if (!left) for (int p2 = 0; p2 < pad; p2++) fputc(' ', ms);
                    fwrite(ab, 1, bl, ms);
                    if (left) for (int p2 = 0; p2 < pad; p2++) fputc(' ', ms);
                    break;
                }
                KORB_FMT_S_WRITE(ms, spec, korb_str_ptr(VAL2STR(arg)), VAL2STR(arg)->len);
            }
            else if ((KORB_OBJECT_P(arg) || KORB_CLASS_P(arg) || KORB_REGEXP_P(arg) ||
                      KORB_MATCHDATA_P(arg) || KORB_FMT_ASK_P(arg)) && fmt_stable) {   /* user object / class / the types the C printer has no form for: dispatch #to_s */
                slots[1] = arg;
                RESULT sr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) { coerce_err = sr; has_coerce_err = true; err = true; break; }
                FMT_REREAD_ARGS();
                char *tb = NULL; size_t tsz = 0; FILE *tms = open_memstream(&tb, &tsz);
                if (tms) {
                    if (KORB_STRING_P(sr.value)) fwrite(korb_str_ptr(VAL2STR(sr.value)), 1, VAL2STR(sr.value)->len, tms);
                    else korb_fprint_to_s(c, tms, slots[1]);   /* non-String #to_s: rb_any_to_s */
                    fclose(tms);
                }
                KORB_FMT_S_WRITE(ms, spec, tb, tsz); free(tb);
            }
            else {
                char *tb = NULL; size_t tsz = 0; FILE *tms = open_memstream(&tb, &tsz);
                if (tms) { korb_fprint_to_s(c, tms, arg); fclose(tms); }
                KORB_FMT_S_WRITE(ms, spec, tb, tsz); free(tb);
            }
            break;
          }
          case 'c': {
            /* %c: Integer → codepoint; String → first char; else #to_str, then
             * #to_ary (single elem), then #to_int; nothing → TypeError. */
            long cp = -1;                                  /* codepoint, or -1 → use `cbytes` */
            const char *cbytes = NULL; int cnbytes = 0;
            if (FIXNUM_P(arg)) {
                cp = FIX2LONG(arg);
                if (UNLIKELY(cp < -2147483647L - 1)) { coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "integer %ld too small to convert to 'int'", cp); has_coerce_err = true; err = true; break; }   /* NUM2INT first */
                if (cp < 0) { coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "invalid character"); has_coerce_err = true; err = true; break; }
            }
            else if (KORB_BIGNUM_P(arg) && korb_mp_fits_slong_p(VAL2BIG(arg)->z)) {   /* a long past koruby's Fixnum: NUM2INT's RangeError */
                const long bl = (long)korb_mp_get_si(VAL2BIG(arg)->z);
                coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", bl, bl > 0 ? "big" : "small");
                has_coerce_err = true; err = true; break;
            }
            else if (KORB_FLOAT_P(arg)) {                   /* %c of a Float: truncated, then NUM2INT's range */
                const double dv = korb_float_val(arg);
                if (UNLIKELY(!(dv < 9223372036854775808.0 && dv >= -9223372036854775808.0))) {   /* NaN / Infinity / past a long: Float#to_i's RangeError */
                    char fb[40];
                    if (isnan(dv)) snprintf(fb, sizeof fb, "NaN");
                    else if (isinf(dv)) snprintf(fb, sizeof fb, "%s", dv > 0 ? "Inf" : "-Inf");
                    else snprintf(fb, sizeof fb, "%-.10g", dv);
                    coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "float %s out of range of integer", fb);
                    has_coerce_err = true; err = true; break;
                }
                const long fv = (long)dv;
                if (fv > 2147483647L || fv < -2147483647L - 1) {
                    coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", fv, fv > 0 ? "big" : "small");
                    has_coerce_err = true; err = true; break;
                }
                if (fv < 0) { coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "invalid character"); has_coerce_err = true; err = true; break; }
                cp = fv;
            }
            else if (KORB_STRING_P(arg)) {
                const KorbString *cs = VAL2STR(arg);
                if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, src_enc)) && cs->len > 0 && KORB_STR_ENC(arg) != src_enc &&
                    korb_str_ascii_only_p(c->vm, arg)) {   /* a wide result takes only its own encoding, as for %s */
                    enc_a = src_enc; enc_b = KORB_STR_ENC(arg);
                    enc_err = true; err = true; break;
                }
                if (!korb_str_ascii_only_p(c->vm, arg)) {     /* the character's encoding decides, as for %s */
                    uint32_t ne;
                    if (UNLIKELY(!korb_str_enc_combine_lraw(c->vm, src_enc, src_empty || ftell(ms) == 0, src_asc, arg, &ne))) {
                        enc_a = src_enc; enc_b = KORB_STR_ENC(arg);
                        enc_err = true; err = true; break;
                    }
                    renc = ne;
                    src_enc = KORB_STR_ENC(arg); src_empty = VAL2STR(arg)->len == 0; src_asc = false;
                }
                if (cs->len == 0) { cbytes = ""; cnbytes = 0; }   /* %c of "" → no character (still pads to width) */
                else { cnbytes = KORB_ENC_SB(c->vm, renc) ? 1   /* the result's encoding measures the character (CRuby: "é".b is one byte) */
                               : (int)korb_re_char_len(c->vm, KORB_STR_ENC(arg), (const unsigned char *)korb_str_ptr(cs), 0, cs->len);
                       cbytes = korb_str_ptr(cs); }
            }
            else if ((KORB_OBJECT_P(arg) || KORB_RATIONAL_P(arg) || KORB_COMPLEX_P(arg)) && fmt_stable) {
                /* Root arg in slots[1] across the (GC-point) respond_to?/coerce
                 * dispatches — a bare C-local would go stale when a prior arg's
                 * allocation triggers a moving GC (real bug, hit by mock chains). */
                slots[1] = arg;
                const char *const cnm = korb_coerce_name(c, slots[1]);   /* interned: outlives the dispatches below */
                /* CRuby: rb_check_string_type (#to_str, nil = none), else NUM2INT (#to_int); #to_ary is not asked */
                const uint32_t c_to_str = korb_intern_lit(c->vm, "to_str", 6);
                uint32_t cm = 0; korb_value cv = KORB_NIL;
                if (korb_responds_to_coerce(c, slots + 2, slots[1], c_to_str)) {
                    RESULT cr = korb_send_impl(c, slots + 2, c_to_str, 0, 0, NULL, NULL, NULL);
                    if (UNLIKELY(cr.state != KORB_NORMAL)) { coerce_err = cr; has_coerce_err = true; err = true; break; }
                    FMT_REREAD_ARGS();
                    if (cr.value != KORB_NIL) { cm = c_to_str; cv = cr.value; }
                }
                if (!cm) {
                    if (!korb_responds_to_coerce(c, slots + 2, slots[1], fmt_to_int)) { coerce_err = korb_raise_no_int(c, slots + 2, slots[1]); has_coerce_err = true; err = true; break; }
                    RESULT cr = korb_send_impl(c, slots + 2, fmt_to_int, 0, 0, NULL, NULL, NULL);
                    if (UNLIKELY(cr.state != KORB_NORMAL)) { coerce_err = cr; has_coerce_err = true; err = true; break; }
                    FMT_REREAD_ARGS();
                    cm = fmt_to_int; cv = cr.value;
                }
                if (FIXNUM_P(cv) && cm == fmt_to_int) {
                    cp = FIX2LONG(cv);
                    if (cp < 0) { coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "invalid character"); has_coerce_err = true; err = true; break; }
                }
                else if (cm == c_to_str && KORB_STRING_P(cv)) { slots[1] = cv;  /* root the coerced String */
                    const KorbString *cs = VAL2STR(slots[1]);
                    if (cs->len == 0) { coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "%%c requires a character"); has_coerce_err = true; err = true; break; }
                    cnbytes = (int)korb_utf8_seq_len((const unsigned char *)korb_str_ptr(cs), 0, cs->len); if (cnbytes <= 0) cnbytes = 1;
                    cbytes = korb_str_ptr(cs); }
                else if (cm == fmt_to_int && KORB_BIGNUM_P(cv)) {   /* #to_int gave a Bignum: NUM2INT's RangeError, as for a bare Bignum */
                    slots[1] = cv;
                    if (korb_mp_fits_slong_p(VAL2BIG(slots[1])->z)) {
                        const long bl = (long)korb_mp_get_si(VAL2BIG(slots[1])->z);
                        coerce_err = korb_raise(c, slots + 2, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", bl, bl > 0 ? "big" : "small");
                    } else coerce_err = korb_raise_no_int(c, slots + 2, slots[1]);
                    has_coerce_err = true; err = true; break; }
                else if (cm == c_to_str || cm == fmt_to_int) {   /* CRuby names the converter it actually called */
                    const char *const want = (cm == c_to_str) ? "String" : "Integer";
                    const char *const meth = (cm == c_to_str) ? "to_str" : "to_int";
                    coerce_err = korb_raise(c, slots + 2, KORB_E_TYPE, 0, "can't convert %s into %s (%s#%s gives %s)",
                                            cnm, want, cnm, meth, korb_coerce_name(c, cv));
                    has_coerce_err = true; err = true; break; }
                else { coerce_err = korb_raise_no_int(c, slots + 1, slots[1]); has_coerce_err = true; err = true; break; }
            }
            else { coerce_err = korb_raise_no_int(c, slots + 1, arg); has_coerce_err = true; err = true; break; }
            char enc[4];
            if (cp >= 0) {                                 /* CRuby: NUM2INT, then rb_enc_codelen in the FORMAT's encoding */
                const uint32_t fenc = KORB_STR_ENC(KORB_REF_GET(self));
                if (cp > 0x7FFFFFFFL) { coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", cp); has_coerce_err = true; err = true; break; }
                if (fenc == KORB_ENC_UTF8) {
                    if (cp > 0x10FFFF) { coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "invalid character"); has_coerce_err = true; err = true; break; }
                    cnbytes = (int)korb_utf8_encode((uint32_t)cp, enc); cbytes = enc;
                } else if ((fenc == KORB_ENC_USASCII || fenc == KORB_ENC_BINARY) && cp > 0xFF) {   /* the one-byte ASCII encodings: RangeError */
                    coerce_err = korb_raise(c, slots + 1, KORB_E_RANGE, 0, "%ld out of char range", cp); has_coerce_err = true; err = true; break;
                } else {                                   /* rb_enc_codelen + rb_enc_mbcput: the code's bytes, unchecked; none = ArgumentError */
                    unsigned char mb[8];
                    const int ml = korb_cp_mbcput(c->vm, fenc, (uint32_t)cp, mb);
                    if (ml > 0) { memcpy(enc, mb, (size_t)ml); cnbytes = ml; cbytes = enc; }
                    else if (ml != -2) { coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "invalid character"); has_coerce_err = true; err = true; break; }
                    else {                                 /* no rule for this encoding: the code IS the byte sequence (big-endian) */
                        cnbytes = 0;
                        for (int sh = 24; sh >= 0; sh -= 8) { const int b = (int)((cp >> sh) & 0xFF); if (b || cnbytes || sh == 0) enc[cnbytes++] = (char)b; }
                        cbytes = enc;
                        const korb_mb_t tr = korb_enc_mb_of(c->vm, fenc);   /* Shift_JIS 0xC2 is one (kana) character */
                        if (tr != 0 ? korb_mb_len(tr, (const unsigned char *)enc, 0, (uint32_t)cnbytes) != cnbytes : (cp >= 0x80 && cp <= 0xFF)) {
                            coerce_err = korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "invalid character"); has_coerce_err = true; err = true; break;
                        }
                    }
                }
            }
            {   /* the padded character must fit an int (CRuby's CHECK): `%*c` of INT_MAX and a 2-byte char */
                int k = 1; int64_t w = 0;
                while (k < si && strchr("-+ 0#", spec[k])) k++;
                while (k < si && isdigit((unsigned char)spec[k])) { if (w < 4294967296LL) w = w * 10 + (spec[k] - '0'); k++; }
                if (w > 0 && w - 1 + cnbytes > 2147483647LL) { err = true; errmsg = "width too big"; break; }
            }
            korb_fmt_emit_c(ms, cbytes, cnbytes, spec, si);
            break;
          }
          default:
            if (conv == '%' && si == 1 && !saw_prec) { fputc('%', ms); break; }   /* %1$% / %<a>%: no flags, so a plain % (CRuby) */
            if (conv == '%') snprintf(mixmsg, sizeof mixmsg, "invalid format character - %%");   /* flags / width on `%%` (master) */
            else snprintf(mixmsg, sizeof mixmsg, "malformed format string - %%%c", conv);
            errmsg = mixmsg; err = true; break;
        }
        if (err || ary_mod) break;
    }
    /* A lone trailing Hash is keyword arguments, never a surplus operand (CRuby
     * bug #20593): `format("test", k: 1)` must not complain. */
    FMT_REREAD_ARGS();                                   /* an Array operand list moves with the GC (the loop dispatched) */
    const bool lone_kwargs = argn == 1 && KORB_HASH_P(args[0]);
    #undef FMT_REREAD_ARGS
    if (UNLIKELY(ary_mod) && !has_coerce_err) {
        if (shared) vm->fmt_busy = false; else { fclose(ms); free(buf); }
        return korb_raise(c, slots, KORB_E_RUNTIME, 0, "array modified during formatting");
    }
    if (has_coerce_err) {                                /* a #to_int/#to_f arg coercion raised → propagate it */
        if (shared) vm->fmt_busy = false; else free(buf);
        return coerce_err;
    }
    /* Finalize: for the shared stream, flush + take the byte count from ftell
     * (current write position) and read from the cached buffer without closing;
     * for a nested stream, close to populate buf/sz. */
    const char *out; size_t outlen;
    if (shared) {
        fflush(ms);
        long pos = ftell(ms);
        out = vm->fmt_buf; outlen = pos > 0 ? (size_t)pos : 0;
    } else {
        fclose(ms);
        out = buf; outlen = sz;
    }
    if (err) {
        if (shared) vm->fmt_busy = false; else free(buf);
        if (enc_err) return korb_raise_enc_compat(c, slots, enc_a, enc_b);
        return korb_fmt_msg_enc(korb_raise(c, slots, KORB_E_ARGUMENT, 0, "%s", errmsg ? errmsg : "format error"), fenc);
    }
    if (UNLIKELY(!saw_numbered && !saw_named && !lone_kwargs && ai < argn &&
                 korb_const_get(vm, korb_intern_lit(vm, "$VERBOSE", 8)) == KORB_TRUE))   /* only in verbose mode (CRuby) */
    {
        uint32_t wf, wl;
        if (korb_cur_pos(c, slots + 1, link, carry, carry_lb, &wf, &wl))
            CHECK(korb_warnf_at_r(c, slots + 1, korb_sym_name(vm, wf), wl, "too many arguments for format string"));
        else
            CHECK(korb_warn_caller_r(c, slots + 1, link, "too many arguments for format string"));
    }
    RESULT r = korb_str_new(c, slots, out ? out : "", (uint32_t)outlen);
    if (UNLIKELY(renc == KORB_ENC_USASCII) && LIKELY(r.state == KORB_NORMAL) && !korb_str_ascii_only_p(vm, r.value))
        renc = KORB_ENC_BINARY;                           /* a US-ASCII format given "%c" % 0x80 is ASCII-8BIT (CRuby) */
    if (shared) vm->fmt_busy = false; else free(buf);
    /* the result carries the format's encoding, widened by the arguments (CRuby) */
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, renc);
    return r;
}

static RESULT korb_m_str_format(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    return korb_str_format_at(c, slots, self, a, a.p + KORB_FLINK_OFF, false);
}

RESULT korb_str_mod(CTX *c, korb_value *slots, korb_ref lhs, korb_value rhs) {
    slots[0] = rhs;
    return korb_str_format_at(c, slots + 1, lhs, KORB_SLICE_MAKE(slots, 1), NULL, false);
}

static int korb_ci_cmp(const char *a, uint32_t al, const char *b, uint32_t bl) {
    uint32_t m = al < bl ? al : bl;
    for (uint32_t i = 0; i < m; i++) {
        int ca = tolower((unsigned char)a[i]), cb = tolower((unsigned char)b[i]);
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    return (al > bl) - (al < bl);
}
/* korb_ci_cmp for UTF-16/32 (CRuby's str_casecmp): two ASCII code units fold, anything else compares as bytes */
static int korb_ci_cmp_wide(const char *const a, const uint32_t al, const char *const b, const uint32_t bl, const uint32_t u, const bool be) {
    uint32_t i = 0;
    for (; i + u <= al && i + u <= bl; i += u) {
        const uint32_t ca = korb_split_unit(a, i, u, be), cb = korb_split_unit(b, i, u, be);
        if (ca < 0x80 && cb < 0x80) {
            const int la = tolower((int)ca), lb = tolower((int)cb);
            if (la != lb) return la < lb ? -1 : 1;
        } else {
            const int r = memcmp(a + i, b + i, u);
            if (r != 0) return r < 0 ? -1 : 1;
        }
    }
    return (al - i > bl - i) - (al - i < bl - i);
}
/* korb_ci_cmp for EUC-JP / Shift_JIS …: only a one-byte character folds, so a trail byte ("\x81\x61") stays */
static int korb_ci_cmp_mb(const struct korb_vm *vm, const uint32_t enc, const char *a, uint32_t al, const char *b, uint32_t bl) {
    uint32_t i = 0, j = 0;
    while (i < al && j < bl) {
        const uint32_t ca = korb_str_char_bytes(vm, enc, (const unsigned char *)a, i, al);
        const uint32_t cb = korb_str_char_bytes(vm, enc, (const unsigned char *)b, j, bl);
        if (ca == 1 && cb == 1) {
            const int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[j]);
            if (x != y) return x < y ? -1 : 1;
        } else {
            const int r = memcmp(a + i, b + j, ca < cb ? ca : cb);
            if (r != 0) return r < 0 ? -1 : 1;
            if (ca != cb) return ca < cb ? -1 : 1;
        }
        i += ca; j += cb;
    }
    return (i < al) - (j < bl);
}
/* coerce `o` to a String via #to_str for casecmp; returns false (→ caller yields
 * nil) when not a String and not #to_str-coercible.  GC-safe: parks `o` in slots[0]. */
static bool korb_casecmp_coerce(CTX *c, korb_value *slots, korb_value *o, RESULT *err) {
    if (LIKELY(KORB_STRING_P(*o))) return true;
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    slots[0] = *o;                                    /* root before respond_to?/to_str dispatch */
    if (!korb_responds_to_coerce(c, slots + 1, slots[0], to_str)) { *o = slots[0]; return false; }
    RESULT cr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
    if (UNLIKELY(cr.state != KORB_NORMAL)) { *err = cr; return false; }
    if (UNLIKELY(!KORB_STRING_P(cr.value) && cr.value != KORB_NIL)) { *err = korb_raise_conv_mismatch(c, slots + 1, slots[0], cr.value, "String", "to_str"); return false; }
    if (!KORB_STRING_P(cr.value)) return false;
    *o = cr.value;
    return true;
}
/* Both #casecmp and #casecmp? answer nil when the two encodings cannot be
 * compared at all (CRuby: rb_enc_compatible == 0). */
static bool korb_casecmp_compatible(CTX *c, korb_value a, korb_value b) {
    uint32_t out;
    return korb_str_enc_combine(c->vm, a, b, &out);
}
/* korb_case_transform_buf mode for casecmp?: Unicode folding when the combined
 * encoding is UTF-8 (CRuby folds in rb_enc_compatible's result), else ASCII only. */
static int korb_casecmp_fold_mode(CTX *c, korb_value a, korb_value b) {
    uint32_t out;
    return (korb_str_enc_combine(c->vm, a, b, &out) && out == KORB_ENC_UTF8) ? 2 : 1;
}
/* Latin-1 & co. and UTF-16/32 fold in their own repertoire (CRuby: downcase(:fold) of both, then eql?),
 * which korb_case_transform_buf (UTF-8 or ASCII only) cannot read. */
static bool korb_casecmp_xform_p(CTX *c, korb_value v) {
    const uint32_t e = KORB_STR_ENC(v);
    if (e == KORB_ENC_UTF8 || e == KORB_ENC_BINARY || e == KORB_ENC_USASCII) return false;
    if (!korb_enc_ascii_compat_idx(c->vm, e)) return true;       /* UTF-16/32: ASCII text is not ASCII bytes */
    return KORB_ENC_SB(c->vm, e) && !korb_str_bytes_ascii(v);
}
static RESULT korb_casecmp_fold_eq(CTX *c, korb_value *slots, korb_value a, korb_value b) {
    slots[0] = a; slots[1] = b;
    slots[2] = UNWRAP(korb_str_transform(c, slots + 4, KORB_REF_AT(&slots[0]), 1, 2));
    slots[3] = UNWRAP(korb_str_transform(c, slots + 4, KORB_REF_AT(&slots[1]), 1, 2));
    const KorbString *const fa = VAL2STR(slots[2]), *const fb = VAL2STR(slots[3]);
    return RESULT_OK(fa->len == fb->len && memcmp(korb_str_ptr(fa), korb_str_ptr(fb), fa->len) == 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_str_casecmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    RESULT err = RESULT_OK(KORB_NIL);
    if (!korb_casecmp_coerce(c, slots, &o, &err)) return err.state != KORB_NORMAL ? err : RESULT_OK(KORB_NIL);
    if (!korb_casecmp_compatible(c, KORB_REF_GET(self), o)) return RESULT_OK(KORB_NIL);
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *t = VAL2STR(o);
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    bool be = true;
    const uint32_t u = UNLIKELY(enc >= KORB_ENC_OTHER_MIN) ? korb_enc_fixed_unit(c->vm, enc, &be) : 0;
    if (UNLIKELY(u != 0)) return RESULT_OK(LONG2FIX(korb_ci_cmp_wide(korb_str_ptr(s), s->len, korb_str_ptr(t), t->len, u, be)));
    if (UNLIKELY(enc >= KORB_ENC_OTHER_MIN) && !KORB_ENC_SB(c->vm, enc) && korb_enc_char_steppable(c->vm, enc))
        return RESULT_OK(LONG2FIX(korb_ci_cmp_mb(c->vm, enc, korb_str_ptr(s), s->len, korb_str_ptr(t), t->len)));
    return RESULT_OK(LONG2FIX(korb_ci_cmp(korb_str_ptr(s), s->len, korb_str_ptr(t), t->len)));
}
static RESULT korb_m_str_casecmp_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    RESULT err = RESULT_OK(KORB_NIL);
    if (!korb_casecmp_coerce(c, slots, &o, &err)) return err.state != KORB_NORMAL ? err : RESULT_OK(KORB_NIL);
    if (!korb_casecmp_compatible(c, KORB_REF_GET(self), o)) return RESULT_OK(KORB_NIL);
    /* #casecmp? is full case FOLDING ("ß".casecmp?("ss") is true), unlike
     * #casecmp which compares the simple lowercase forms.  Non-Unicode
     * encodings fold ASCII only. */
    const int mode = korb_casecmp_fold_mode(c, KORB_REF_GET(self), o);
    if (UNLIKELY(mode == 2 && (korb_str_case_invalid(c, KORB_REF_GET(self)) || korb_str_case_invalid(c, o))))   /* folding reads every character */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "input string invalid");
    if (UNLIKELY(korb_casecmp_xform_p(c, KORB_REF_GET(self)) || korb_casecmp_xform_p(c, o)))
        return korb_casecmp_fold_eq(c, slots, KORB_REF_GET(self), o);
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *t = VAL2STR(o);
    char *fa, *fb; uint32_t la, lb;
    korb_case_transform_buf(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), korb_str_ptr(s), s->len, 1, mode, &fa, &la);
    korb_case_transform_buf(c->vm, KORB_STR_ENC(o), korb_str_ptr(t), t->len, 1, mode, &fb, &lb);
    const bool eq = (la == lb) && memcmp(fa, fb, la) == 0;
    free(fa); free(fb);
    return RESULT_OK(eq ? KORB_TRUE : KORB_FALSE);
}
/* One Range bound for #byteslice: Integer, a Bignum that does not fit (RangeError),
 * else #to_int.  `v` must be reachable from a rooted slot in the caller. */
static RESULT korb_byteslice_bound(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out) {
    if (UNLIKELY(KORB_BIGNUM_P(v) && !korb_mp_fits_slong_p(VAL2BIG(v)->z)))
        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    if (LIKELY(korb_to_index(v, out))) return RESULT_OK(KORB_NIL);
    slots[0] = v; slots[1] = v;                          /* the original stays in slots[0] for the message */
    RESULT cr = korb_coerce_to_int(c, slots + 2, &slots[1]);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    if (cr.value != KORB_TRUE || !korb_to_index(slots[1], out))
        return korb_raise_no_int(c, slots + 2, slots[0]);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_str_byteslice(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", (unsigned)KORB_SLICE_LEN(a));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t bn = s->len;
    korb_value iv = KORB_SLICE_GET(a, 0);
    if (KORB_RANGE_P(iv)) {                            /* byteslice(range) — a length argument makes it an index */
        if (UNLIKELY(KORB_SLICE_LEN(a) >= 2))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Range into Integer");
        slots[0] = iv;                                 /* root the Range across the #to_int dispatches */
        korb_sword_t b = 0, e = 0;
        {   const korb_value bv = VAL2RANGE(slots[0])->rbegin;
            if (bv != KORB_NIL) { CHECK(korb_byteslice_bound(c, slots + 1, bv, &b)); } }
        const bool endless = (VAL2RANGE(slots[0])->rend == KORB_NIL);
        if (!endless) CHECK(korb_byteslice_bound(c, slots + 1, VAL2RANGE(slots[0])->rend, &e));   /* both ends are NUM2LONG'd before the range check */
        bn = VAL2STR(KORB_REF_GET(self))->len;        /* the dispatch may have moved / grown it */
        if (b < 0) b += bn;
        if (b < 0 || b > (korb_sword_t)bn) return RESULT_OK(KORB_NIL);
        if (endless) e = bn;
        else { if (e < 0) e += bn;
               if (e > (korb_sword_t)bn) e = bn;          /* byteslice(1..2**63-1): the +1 would overflow */
               else if (!VAL2RANGE(slots[0])->exclude_end) e += 1; }
        korb_sword_t len = e - b; if (len < 0) len = 0; if (len > (korb_sword_t)bn - b) len = (korb_sword_t)bn - b;
        return korb_str_slice_new(c, slots, self, (uint32_t)b, (uint32_t)len);
    }
    korb_sword_t i;
    /* A Bignum offset/length that still fits a C long is just a (far) out-of-range
     * position → nil; one that does not fit is the conversion failure CRuby
     * reports as RangeError. */
    if (UNLIKELY(KORB_BIGNUM_P(iv))) {
        if (!korb_mp_fits_slong_p(VAL2BIG(iv)->z))
            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        if (KORB_SLICE_LEN(a) >= 2 && korb_big_over_long(KORB_SLICE_GET(a, 1)))   /* the length is NUM2LONG'd too */
            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        return RESULT_OK(KORB_NIL);                      /* |index| > bytesize */
    }
    if (KORB_SLICE_LEN(a) >= 2 && KORB_BIGNUM_P(KORB_SLICE_GET(a, 1))) {
        const korb_value lv = KORB_SLICE_GET(a, 1);
        if (!korb_mp_fits_slong_p(VAL2BIG(lv)->z))
            return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        if (korb_mp_sgn(VAL2BIG(lv)->z) < 0) return RESULT_OK(KORB_NIL);
    }
    if (UNLIKELY(!korb_to_index(iv, &i))) {              /* coerce index via #to_int (self via korb_ref; bn is a value) */
        if (KORB_SLICE_LEN(a) == 1 && KORB_OBJECT_P(iv)) {   /* rb_range_beg_len: a duck Range before #to_int */
            slots[0] = UNWRAP(korb_duck_range(c, slots, iv));
            if (slots[0] != KORB_NIL) return korb_m_str_byteslice(c, slots + 1, self, KORB_SLICE_MAKE(slots, 1));
            iv = KORB_SLICE_GET(a, 0);
        }
        RESULT cr = korb_coerce_to_int(c, slots, &iv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(iv, &i)) return korb_raise_no_int(c, slots, iv);
        bn = VAL2STR(KORB_REF_GET(self))->len;
    }
    if (i < 0) i += bn;
    const bool two_arg = KORB_SLICE_LEN(a) >= 2;
    if (i < 0 || i > (korb_sword_t)bn || (!two_arg && i == (korb_sword_t)bn)) return RESULT_OK(KORB_NIL);   /* byteslice(i): nil at end */
    korb_sword_t lentmp = 1;
    if (two_arg && !korb_to_index(KORB_SLICE_GET(a, 1), &lentmp)) {   /* #to_int on the length */
        korb_value lv = KORB_SLICE_GET(a, 1);
        RESULT cr = korb_coerce_to_int(c, slots, &lv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(lv, &lentmp))
            return korb_raise_no_int(c, slots, lv);
    }
    const korb_sword_t len0 = two_arg ? lentmp : 1;
    korb_sword_t len = len0;
    if (len < 0) return RESULT_OK(KORB_NIL);
    if (len > (korb_sword_t)bn - i) len = (korb_sword_t)bn - i;   /* not i + len: a length near LONG_MAX overflows */
    return korb_str_slice_new(c, slots, self, (uint32_t)i, (uint32_t)len);
}
/* String#insert(index, str) — insert str before the char at index (negative
 * index counts from the end, inserting after); mutates and returns self. */
static RESULT korb_m_str_insert(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    slots[0] = KORB_SLICE_GET(a, 0);                    /* index arg */
    slots[1] = KORB_SLICE_GET(a, 1);                    /* other string (rooted across coercions) */
    korb_sword_t idx;
    if (UNLIKELY(!korb_to_index(slots[0], &idx))) {      /* coerce index via #to_int */
        korb_value iv0 = slots[0];
        RESULT cr = korb_coerce_to_int(c, slots + 2, &iv0);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (!korb_to_index(iv0, &idx)) return korb_raise_no_int(c, slots, iv0);
    }
    if (UNLIKELY(!KORB_STRING_P(slots[1]))) {            /* coerce other via #to_str */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(slots[1]) && korb_responds_to_coerce(c, slots + 2, slots[1], to_str)) {
            RESULT sr = korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");
            slots[1] = sr.value;
        }
        if (!KORB_STRING_P(slots[1])) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 1)));
    }
    uint32_t renc;                                       /* self takes the union encoding */
    if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), slots[1], &renc)))
        return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(slots[1]));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t ncp = korb_str_bchars(c, KORB_REF_GET(self), s->len);
    korb_sword_t pos = idx >= 0 ? idx : (korb_sword_t)ncp + idx + 1;
    if (UNLIKELY(pos < 0 || pos > (korb_sword_t)ncp)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld out of string", (long)(idx < 0 ? idx + 1 : idx));   /* CRuby reports the pos++ of a negative index */
    uint32_t boff = korb_str_cbyte(c, KORB_REF_GET(self), pos);
    uint32_t inn = VAL2STR(slots[1])->len, newlen = s->len + inn;
    char *out = malloc(newlen ? newlen : 1);
    s = VAL2STR(KORB_REF_GET(self));
    memcpy(out, korb_str_ptr(s), boff);
    memcpy(out + boff, korb_str_ptr(VAL2STR(slots[1])), inn);
    memcpy(out + boff + inn, korb_str_ptr(s) + boff, s->len - boff);
    KorbString *ns = korb_str_ensure(c, slots, self, newlen);
    memcpy(korb_str_ptr_w(ns), out, newlen); korb_str_set_len(ns, newlen); korb_str_ptr_w(ns)[newlen] = '\0';
    free(out);
    KORB_STR_ENC_SET(KORB_REF_GET(self), renc);
    return RESULT_OK(KORB_REF_GET(self));
}
/* Render a Range as "<begin><..|...><end>" (for bytesplice's RangeError text). */
static void korb_range_desc(CTX *c, korb_value rng, char *buf, size_t sz) {
    const KorbRange *r = VAL2RANGE(rng);
    char *b = NULL; size_t z = 0; FILE *ms = open_memstream(&b, &z);
    if (ms) {
        if (r->rbegin != KORB_NIL) korb_fprint_inspect(c, ms, r->rbegin);
        fputs(r->exclude_end ? "..." : "..", ms);
        if (r->rend != KORB_NIL) korb_fprint_inspect(c, ms, r->rend);
        fclose(ms);
    }
    snprintf(buf, sz, "%s", b ? b : "");
    free(b);
}
/* String#bytesplice(index, length, str) / (range, str) [+ str_range | str_index,str_length]
 * — replace bytes in place, return self. */
/* A byte offset lands on a UTF-8 codepoint boundary iff it's the end, or the
 * byte there is not a continuation byte (0b10xxxxxx). */
static bool korb_str_bpos_ok(const KorbString *s, uint32_t p) {
    return p >= s->len || ((unsigned char)korb_str_ptr(s)[p] & 0xC0) != 0x80;
}
static RESULT korb_m_str_bytesplice(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 2 || KORB_SLICE_LEN(a) > 5))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2..5)", KORB_SLICE_LEN(a));
    if (UNLIKELY(KORB_SLICE_LEN(a) == 4))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 4, expected 2, 3, or 5)");
    /* the index form's NUM2LEN, StringValue(str), then the sub-span's NUM2LEN, in CRuby's order: each can run Ruby
     * (which may change self), so nothing is measured before; the converted values replace the arguments (rooted by the caller) */
    const uint32_t na = KORB_SLICE_LEN(a);
    const bool ixform = na == 5 || (na == 3 && (FIXNUM_P(KORB_SLICE_GET(a, 0)) || KORB_BIGNUM_P(KORB_SLICE_GET(a, 0))));
    const uint32_t ri = ixform ? 2 : (KORB_RANGE_P(KORB_SLICE_GET(a, 0)) ? 1 : 0);
    for (uint32_t k = 0; k < na; k++) {
        const korb_value v = KORB_SLICE_GET(a, k);
        RESULT cr;
        if (k == ri && ri != 0) {
            if (KORB_STRING_P(v)) continue;
            slots[0] = v;
            cr = korb_coerce_to_str(c, slots + 1, &slots[0]);
        } else if (ixform && k != ri && !FIXNUM_P(v) && !KORB_BIGNUM_P(v)) {
            slots[0] = v;
            cr = korb_coerce_to_int(c, slots + 1, &slots[0]);
        } else continue;
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_TRUE) KORB_SLICE_SET(a, k, slots[0]);
    }
    KORB_STR_MODIFY(c, slots, self);
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t bn = s->len;
    korb_sword_t start = 0, dellen = 0; korb_value repl; uint32_t repl_pos;
    korb_sword_t start_arg = 0;                    /* index as written (for the error text) */
    if (KORB_SLICE_LEN(a) >= 2 && KORB_RANGE_P(KORB_SLICE_GET(a, 0))) {
        const KorbRange *r = VAL2RANGE(KORB_SLICE_GET(a, 0));
        if (r->rbegin != KORB_NIL && UNLIKELY(!korb_to_index(r->rbegin, &start))) return korb_raise_no_int(c, slots, r->rbegin);
        if (start < 0) start += bn;
        korb_sword_t e; if (r->rend == KORB_NIL) e = bn; else { if (UNLIKELY(!korb_to_index(r->rend, &e))) return korb_raise_no_int(c, slots, r->rend); if (e < 0) e += bn; if (e > (korb_sword_t)bn) e = bn; else if (!r->exclude_end) e += 1; }   /* clamp first: LONG_MAX + 1 wraps */
        dellen = e - start;
        if (dellen < 0) dellen = 0;                /* a range whose end is before its begin deletes nothing */
        repl = KORB_SLICE_GET(a, 1); repl_pos = 1;
    } else {
        /* 2-arg form requires a Range first argument (an Integer there means the
         * caller forgot the length) */
        if (UNLIKELY(KORB_SLICE_LEN(a) == 2 || (KORB_SLICE_LEN(a) == 3 && !FIXNUM_P(KORB_SLICE_GET(a, 0)) && !KORB_BIGNUM_P(KORB_SLICE_GET(a, 0)))))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Range)",
                              korb_coerce_name(c, KORB_SLICE_GET(a, 0)));   /* nil / true / false by name (CRuby) */
        if (UNLIKELY(KORB_SLICE_LEN(a) < 3 || !korb_to_index(KORB_SLICE_GET(a, 0), &start) || !korb_to_index(KORB_SLICE_GET(a, 1), &dellen))) {
            korb_sword_t dummy;
            for (uint32_t k = 0; k < 2 && KORB_SLICE_LEN(a) >= 3; k++)
                if (!korb_to_index(KORB_SLICE_GET(a, k), &dummy)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, k));
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion into Integer");
        }
        start_arg = start;
        if (start < 0) start += bn;
        repl = KORB_SLICE_GET(a, 2); repl_pos = 2;
    }

    /* Trailing args after the replacement select a sub-span of it:
     *   0 extra          → the whole replacement
     *   1 extra (Range)  → str_range
     *   2 extra (Int,Int)→ str_index, str_length (index form only). */
    const uint32_t nafter = KORB_SLICE_LEN(a) - (repl_pos + 1);
    const bool src_is_range = (nafter == 1 && KORB_RANGE_P(KORB_SLICE_GET(a, repl_pos + 1)));
    if (UNLIKELY(nafter == 1 && repl_pos == 1 && !src_is_range))   /* (range, str, X): X must be a Range */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Range)", korb_coerce_name(c, KORB_SLICE_GET(a, 2)));
    if (UNLIKELY(!(nafter == 0 || src_is_range || (nafter == 2 && repl_pos == 2))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2, 3, or 5)", (unsigned)KORB_SLICE_LEN(a));
    if (UNLIKELY(dellen < 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "negative length %ld", (long)dellen);   /* str_check_beg_len: before the index */
    /* index form uses IndexError; range form uses RangeError (with the range's text). */
    if (UNLIKELY(start < 0 || start > (korb_sword_t)bn)) {
        if (repl_pos == 1) { char rb[96]; korb_range_desc(c, KORB_SLICE_GET(a, 0), rb, sizeof rb); return korb_raise(c, slots, KORB_E_RANGE, 0, "%s out of range", rb); }
        /* CRuby names the index as written, not the one adjusted by bytesize */
        return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld out of string", (long)start_arg);
    }
    if (dellen > (korb_sword_t)bn - start) dellen = (korb_sword_t)bn - start;   /* start + dellen wraps for LONG_MAX */
    if (KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8) {   /* the deleted span must be whole codepoints */
        s = VAL2STR(KORB_REF_GET(self));
        if (UNLIKELY(!korb_str_bpos_ok(s, (uint32_t)start)))
            return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %ld does not land on character boundary", (long)start);
        if (UNLIKELY(!korb_str_bpos_ok(s, (uint32_t)(start + dellen))))
            return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %ld does not land on character boundary", (long)(start + dellen));
    } else {   /* UTF-16 / UTF-32: the span must start and end on a code unit (a surrogate pair is not looked at) */
        bool be_; const uint32_t unit = korb_enc_fixed_unit(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), &be_);
        if (UNLIKELY(unit != 0)) {
            if (UNLIKELY((uint32_t)start % unit != 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %ld does not land on character boundary", (long)start);
            if (UNLIKELY((uint32_t)(start + dellen) % unit != 0 && (uint32_t)(start + dellen) < VAL2STR(KORB_REF_GET(self))->len))
                return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %ld does not land on character boundary", (long)(start + dellen));
        }
    }
    if (UNLIKELY(!KORB_STRING_P(repl))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, repl));
    const KorbString *rs = VAL2STR(repl); uint32_t rn = rs->len, roff = 0;
    if (src_is_range) {                                    /* replacement sub-span given as a Range */
        const KorbRange *sr = VAL2RANGE(KORB_SLICE_GET(a, repl_pos + 1));
        korb_sword_t si = 0, e;
        if (sr->rbegin != KORB_NIL && UNLIKELY(!korb_to_index(sr->rbegin, &si))) return korb_raise_no_int(c, slots, sr->rbegin);
        if (si < 0) si += rn;
        if (sr->rend == KORB_NIL) e = rn; else { if (UNLIKELY(!korb_to_index(sr->rend, &e))) return korb_raise_no_int(c, slots, sr->rend); if (e < 0) e += rn; if (e > (korb_sword_t)rn) e = rn; else if (!sr->exclude_end) e += 1; }
        if (UNLIKELY(si < 0 || si > (korb_sword_t)rn)) { char rb[96]; korb_range_desc(c, KORB_SLICE_GET(a, repl_pos + 1), rb, sizeof rb); return korb_raise(c, slots, KORB_E_RANGE, 0, "%s out of range", rb); }
        korb_sword_t sl = e - si; if (sl < 0) sl = 0;
        if (si + sl > (korb_sword_t)rn) sl = (korb_sword_t)rn - si;
        roff = (uint32_t)si; rn = (uint32_t)sl;
    } else if (nafter == 2) {                              /* 5-arg form: str[str_index, str_length] */
        korb_sword_t si, sl;
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, repl_pos + 1), &si)))
            return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, repl_pos + 1));
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, repl_pos + 2), &sl)))
            return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, repl_pos + 2));
        const korb_sword_t si_arg = si;                    /* CRuby names the index as written */
        if (si < 0) si += rn;
        if (UNLIKELY(si < 0 || si > (korb_sword_t)rn)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld out of string", (long)si_arg);
        if (UNLIKELY(sl < 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "negative length %ld", (long)sl);
        if (si + sl > (korb_sword_t)rn) sl = (korb_sword_t)rn - si;
        roff = (uint32_t)si; rn = (uint32_t)sl;
    }
    if (KORB_STR_ENC(repl) == KORB_ENC_UTF8) {             /* the replacement sub-span must be whole codepoints */
        if (UNLIKELY(!korb_str_bpos_ok(rs, roff)))
            return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %u does not land on character boundary", roff);
        if (UNLIKELY(!korb_str_bpos_ok(rs, roff + rn)))
            return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %u does not land on character boundary", roff + rn);
    } else {   /* UTF-16 / UTF-32 replacement: the sub-span must land on code units too */
        bool be_; const uint32_t unit = korb_enc_fixed_unit(c->vm, KORB_STR_ENC(repl), &be_);
        if (UNLIKELY(unit != 0)) {
            if (UNLIKELY(roff % unit != 0)) return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %u does not land on character boundary", roff);
            if (UNLIKELY((roff + rn) % unit != 0 && roff + rn < rs->len)) return korb_raise(c, slots, KORB_E_INDEX, 0, "offset %u does not land on character boundary", roff + rn);
        }
    }
    /* CRuby associates rb_enc_check(str, val): splicing a UTF-8 run into a
     * US-ASCII receiver leaves the result UTF-8.  Computed before the splice,
     * while both operands still hold their original bytes. */
    uint32_t newenc = KORB_STR_ENC(KORB_REF_GET(self));
    const bool enc_ok = korb_str_enc_combine(c->vm, KORB_REF_GET(self), repl, &newenc);
    if (UNLIKELY(!enc_ok)) return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(repl));
    uint32_t sufoff = (uint32_t)(start + dellen), suflen = bn - sufoff;
    uint32_t newlen = (uint32_t)start + rn + suflen;
    if (KORB_SLICE_GET(a, repl_pos) != KORB_REF_GET(self)) {   /* EXPERIMENT BYTESPLICE: in place, only the suffix moves (protoboeuf: the whole buffer twice a submessage) */
        KorbString *const ns = korb_str_ensure(c, slots, self, newlen);   /* may GC: repl re-read from its rooted arg */
        char *const p = korb_str_ptr_w(ns);
        memmove(p + start + rn, p + sufoff, suflen);
        memcpy(p + start, korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, repl_pos))) + roff, rn);
        korb_str_set_len(ns, newlen); p[newlen] = '\0';
        if (enc_ok) KORB_STR_ENC_SET(KORB_REF_GET(self), newenc);
        return RESULT_OK(KORB_REF_GET(self));
    }
    char *out = malloc(newlen ? newlen : 1);                /* assemble full new content (no GC) */
    s = VAL2STR(KORB_REF_GET(self));
    memcpy(out, korb_str_ptr(s), (size_t)start);
    memcpy(out + start, korb_str_ptr(VAL2STR(repl)) + roff, rn);
    memcpy(out + start + rn, korb_str_ptr(s) + sufoff, suflen);
    KorbString *ns = korb_str_ensure(c, slots, self, newlen);   /* may move; out is libc-stable */
    memcpy(korb_str_ptr_w(ns), out, newlen); korb_str_set_len(ns, newlen); korb_str_ptr_w(ns)[newlen] = '\0';
    free(out);
    if (enc_ok) KORB_STR_ENC_SET(KORB_REF_GET(self), newenc);
    return RESULT_OK(KORB_REF_GET(self));
}
/* buf.__copy_bytes(src, pos, len): buf's bytes become src's [pos, pos + len), buf keeps its encoding (StringIO#read) */
static RESULT korb_m_str_copy_bytes(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    const korb_value src = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(src) || !FIXNUM_P(KORB_SLICE_GET(a, 1)) || !FIXNUM_P(KORB_SLICE_GET(a, 2))))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "__copy_bytes(String, Integer, Integer)");
    const uint32_t sn = VAL2STR(src)->len;
    const korb_sword_t pos = FIX2LONG(KORB_SLICE_GET(a, 1)), want = FIX2LONG(KORB_SLICE_GET(a, 2));
    const uint32_t off = pos < 0 ? 0 : (pos > (korb_sword_t)sn ? sn : (uint32_t)pos);
    const uint32_t n = want < 0 ? 0 : (want > (korb_sword_t)(sn - off) ? sn - off : (uint32_t)want);
    char *const tmp = malloc(n ? n : 1);                  /* src may move in korb_str_ensure */
    if (!tmp) abort();
    memcpy(tmp, korb_str_ptr(VAL2STR(src)) + off, n);
    KorbString *const ns = korb_str_ensure(c, slots, self, n);
    memcpy(korb_str_ptr_w(ns), tmp, n); korb_str_set_len(ns, n); korb_str_ptr_w(ns)[n] = '\0';
    free(tmp);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_getbyte(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CINL_STR_GETBYTE(KORB_CINL_FN)
    korb_sword_t i;
    korb_value iv = KORB_SLICE_GET(a, 0);
    if (!korb_to_index(iv, &i)) {
        if (KORB_BIGNUM_P(iv) && korb_big_over_long(iv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        slots[0] = KORB_REF_GET(self);                        /* root self across #to_int (Rational / Complex / user objects: NUM2LONG) */
        const RESULT cr = korb_coerce_to_int(c, slots + 1, &iv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE || !korb_to_index(iv, &i)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
    }
    const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* read after the coercion (it may move) */
    if (i < 0) i += s->len;
    if (i < 0 || (uintptr_t)i >= (uintptr_t)s->len) return RESULT_OK(KORB_NIL);   /* not (uint32_t)i: 2**32 read as 0, 2**62 went past the buffer */
    return RESULT_OK(LONG2FIX((unsigned char)korb_str_ptr(s)[i]));
}
static RESULT korb_m_str_setbyte(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value iv = KORB_SLICE_GET(a, 0), bv = KORB_SLICE_GET(a, 1);
    korb_sword_t i, b;                                          /* index/value coerce via #to_int (Float truncates) */
    slots[0] = KORB_REF_GET(self);                         /* root self across the coercion dispatches */
    if (UNLIKELY(!korb_to_index(iv, &i))) {
        if (KORB_BIGNUM_P(iv) && korb_big_over_long(iv)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        RESULT cr = korb_coerce_to_int(c, slots + 1, &iv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE || !korb_to_index(iv, &i)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
    }
    bv = KORB_SLICE_GET(a, 1);                             /* the index's #to_int may have moved it */
    if (UNLIKELY(KORB_BIGNUM_P(bv))) {                   /* only the low byte matters (rb_int_and(w, 0xff)) */
        slots[1] = bv; slots[2] = LONG2FIX(0xff);
        bv = UNWRAP(korb_send(c, slots + 3, korb_intern_lit(c->vm, "&", 1), 0, 1));
    }
    if (UNLIKELY(!korb_to_index(bv, &b))) {
        RESULT cr = korb_coerce_to_int(c, slots + 1, &bv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE || !korb_to_index(bv, &b)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
    }
    self = KORB_REF_AT(&slots[0]);                         /* re-root after possible GC */
    KORB_STR_MODIFY(c, slots + 1, self);                   /* after the conversions, which may freeze self (CRuby) */
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    korb_sword_t idx = i; if (idx < 0) idx += s->len;
    if (UNLIKELY(idx < 0 || (uintptr_t)idx >= (uintptr_t)s->len)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld out of string", (long)i);
    korb_str_ptr_w(s)[idx] = (char)(b & 0xFF);
    return RESULT_OK(KORB_SLICE_GET(a, 1));                /* returns the original value argument */
}
/* --- Ruby 4.1: the byte string as a bit vector ------------------------------
 * A bit offset counts across the whole byte string: bit `off` lives in byte
 * off/8.  LSB-first (the default) numbers bit 0 of a byte as its least
 * significant bit, MSB-first as its most significant; byte order is the same
 * either way. */
#define KORB_STR_BITMASK(off, lsb) \
    ((unsigned char)(1u << ((lsb) ? ((off) & 7u) : (7u - ((off) & 7u)))))

static korb_sword_t korb_popcount_bytes(const unsigned char *const restrict p, const uint32_t len) {
    korb_sword_t n = 0;
    uint32_t i = 0;
    for (; i + 8 <= len; i += 8) { uint64_t w; memcpy(&w, p + i, 8); n += __builtin_popcountll(w); }
    for (; i < len; i++) n += __builtin_popcount(p[i]);
    return n;
}

/* The optional `lsb_first:` keyword (trailing Hash).  CRuby demands literally
 * true or false — anything else is an ArgumentError, not truthiness. */
static RESULT korb_str_bit_kw(CTX *c, korb_value *slots, const korb_value kw, bool *const lsb_first) {
    const korb_value want = ID2SYM(korb_intern_lit(c->vm, "lsb_first", 9));   /* may intern: before items_data */
    const KorbHash *const h = VAL2HASH(kw);
    const korb_value *const d = korb_hash_pairs(h);
    for (uint32_t i = 0; i < h->len; i++) {
        const korb_value k = d[2 * i], v = d[2 * i + 1];
        if (k != want) {
            if (SYMBOL_P(k)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword");
        }
        if (v != KORB_TRUE && v != KORB_FALSE) {
            char *ib = NULL; size_t il = 0;
            FILE *const ms = open_memstream(&ib, &il);
            if (ms) { korb_fprint_inspect_s(c, slots, ms, v); fclose(ms); }
            const RESULT er = korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected true or false as lsb_first: %s", ib ? ib : "");
            free(ib);
            return er;
        }
        *lsb_first = (v == KORB_TRUE);
    }
    return RESULT_OK(KORB_NIL);
}

/* CRuby's str_bit_range_out_of_string: the Range is named only when both endpoints are short to inspect. */
static RESULT korb_str_bit_range_oos(CTX *c, korb_value *slots, const korb_value range) {
    char b[2][32];
    const korb_value e[2] = { VAL2RANGE(range)->rbegin, VAL2RANGE(range)->rend };
    for (int i = 0; i < 2; i++) {
        b[i][0] = 0;
        if (e[i] == KORB_NIL) continue;
        if (FIXNUM_P(e[i])) snprintf(b[i], sizeof b[i], "%ld", (long)FIX2LONG(e[i]));
        else if (KORB_BIGNUM_P(e[i]) && korb_mp_sgn(VAL2BIG(e[i])->z) >= 0 && korb_mp_sizeinbase(VAL2BIG(e[i])->z, 2) <= 64)
            snprintf(b[i], sizeof b[i], "%lu", (unsigned long)korb_mp_get_ui(VAL2BIG(e[i])->z));
        else return korb_raise(c, slots, KORB_E_INDEX, 0, "bit range out of string");
    }
    const bool both_nil = e[0] == KORB_NIL && e[1] == KORB_NIL;
    return korb_raise(c, slots, KORB_E_INDEX, 0, "bit range %s%s%s out of string", both_nil ? "nil" : b[0],
                      VAL2RANGE(range)->exclude_end ? "..." : "..", both_nil ? "nil" : b[1]);
}
/* CRuby's str_bit_offset_from_index / str_bit_length_from_index: #to_int, then a non-negative
 * offset (a length when is_len); a Bignum within uint64 is exact.  rslot holds the Range whose
 * endpoint v is (the messages name the range), or NULL. */
static RESULT korb_str_bit_u64(CTX *c, korb_value *slots, korb_value v, const bool is_len, const korb_value *const rslot, uint64_t *const out) {
    if (KORB_FLOAT_P(v)) {                                /* rb_to_int: Float#to_int truncates */
        const RESULT fr = korb_flt_toint(c, slots, korb_float_val(v), 3);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        v = fr.value;
    } else if (!KORB_INTEGER_P(v)) {
        slots[0] = v;                                     /* the original, rooted for the message */
        const RESULT cr = korb_coerce_to_int(c, slots + 1, &v);   /* Float truncates; #to_int otherwise */
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(!KORB_INTEGER_P(v))) return korb_raise_no_int(c, slots + 1, slots[0]);   /* a Bignum answer is FALSE here but is an Integer */
    }
    const char *const what = rslot ? "range" : "offset";
    if (UNLIKELY(FIXNUM_P(v) ? FIX2LONG(v) < 0 : korb_mp_sgn(VAL2BIG(v)->z) < 0)) {
        if (is_len) {
            if (FIXNUM_P(v)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative bit length %ld", (long)FIX2LONG(v));
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "negative bit length");
        }
        if (rslot && FIXNUM_P(v)) return korb_str_bit_range_oos(c, slots, *rslot);
        if (FIXNUM_P(v)) return korb_raise(c, slots, KORB_E_INDEX, 0, "bit offset %ld out of string", (long)FIX2LONG(v));
        return korb_raise(c, slots, KORB_E_INDEX, 0, "bit %s out of string", what);
    }
    if (FIXNUM_P(v)) { *out = (uint64_t)FIX2LONG(v); return RESULT_OK(KORB_NIL); }
    if (UNLIKELY(korb_mp_sizeinbase(VAL2BIG(v)->z, 2) > 64))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit %s out of representable range", is_len ? "length" : what);
    *out = (uint64_t)korb_mp_get_ui(VAL2BIG(v)->z);
    return RESULT_OK(KORB_NIL);
}
/* The positional count and lsb_first: of a bit_* call (a trailing keyword Hash). */
static RESULT korb_str_bit_split(CTX *c, korb_value *slots, korb_slice a, uint32_t *const npos, bool *const lsb_first) {
    uint32_t n = KORB_SLICE_LEN(a);
    *lsb_first = true;
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1)) &&
        (((const AroObjectHeader *)(uintptr_t)KORB_SLICE_GET(a, n - 1))->flags & KORB_FL_KWARGS)) {
        CHECK(korb_str_bit_kw(c, slots, KORB_SLICE_GET(a, n - 1), lsb_first));
        n--;
    }
    *npos = n;
    return RESULT_OK(KORB_NIL);
}
/* str_bit_range_to_offsets: the Range's endpoints as bit offsets; the string's length is read only after. */
static RESULT korb_str_bit_range(CTX *c, korb_value *slots, const korb_value range, uint64_t *const beg,
                                 uint64_t *const end_excl, bool *const end_open) {
    slots[0] = range;
    *beg = 0;
    if (VAL2RANGE(slots[0])->rbegin != KORB_NIL) CHECK(korb_str_bit_u64(c, slots + 1, VAL2RANGE(slots[0])->rbegin, false, &slots[0], beg));
    const korb_value e = VAL2RANGE(slots[0])->rend;
    *end_open = (e == KORB_NIL);
    *end_excl = 0;
    if (e != KORB_NIL) {
        uint64_t ev;
        CHECK(korb_str_bit_u64(c, slots + 1, e, false, &slots[0], &ev));
        *end_excl = (VAL2RANGE(slots[0])->exclude_end || ev == UINT64_MAX) ? ev : ev + 1;
    }
    return RESULT_OK(KORB_NIL);
}
/* str_bit_region_byte_mask: logical in-byte positions lo..hi of one byte. */
static inline unsigned char korb_str_bit_mask(const unsigned lo, const unsigned hi, const bool lsb) {
    return lsb ? (unsigned char)((0xFFu >> (7 - hi)) & (0xFFu << lo)) : (unsigned char)((0xFFu >> lo) & (0xFFu << (7 - hi)));
}
static inline void korb_str_bit_apply(unsigned char *const p, const unsigned char m, const int op) {
    *p = (unsigned char)(op > 0 ? (*p | m) : op < 0 ? (*p & (unsigned char)~m) : (*p ^ m));
}

/* bit_get → 0/1, bit_set? → true/false; past the end is nil for both. */
static RESULT korb_str_bit_read(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const bool as_bool) {
    uint32_t pos; bool lsb;
    CHECK(korb_str_bit_split(c, slots, a, &pos, &lsb));
    KORB_ARGC_CHECK(c, slots, pos, 1, 1);
    uint64_t off;
    CHECK(korb_str_bit_u64(c, slots, KORB_SLICE_GET(a, 0), false, NULL, &off));
    const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* after #to_int */
    if (off / 8 >= (uint64_t)s->len) return RESULT_OK(KORB_NIL);
    const bool on = ((unsigned char)korb_str_ptr(s)[off >> 3] & KORB_STR_BITMASK(off, lsb)) != 0;
    return RESULT_OK(as_bool ? (on ? KORB_TRUE : KORB_FALSE) : LONG2FIX(on ? 1 : 0));
}
/* CRuby's str_bit_region_read: the logical bits beg..beg+len-1 as an Integer, first bit least significant. */
static RESULT korb_str_bit_region(CTX *c, korb_value *slots, const KorbString *const s, const uint64_t beg, const uint64_t len, const bool lsb) {
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    const uint64_t end = beg + len;
    uint64_t word = 0;
    unsigned char *buf = NULL;
    if (len > 62) {
        buf = calloc((size_t)((len + 7) / 8), 1);   /* libc-stable: the bignum alloc below may move s */
        if (!buf) abort();
    }
    for (uint64_t pos = beg; pos < end; ) {
        const uint64_t bi = pos / 8;
        const unsigned lo = (unsigned)(pos % 8);
        const unsigned hi = ((end - 1) / 8 == bi) ? (unsigned)((end - 1) % 8) : 7;
        const unsigned n = hi - lo + 1;
        unsigned chunk; uint64_t shift;
        if (lsb) { chunk = (p[bi] >> lo) & ((1u << n) - 1); shift = pos - beg; }
        else     { chunk = (p[bi] >> (7 - hi)) & ((1u << n) - 1); shift = (end - 1) - (pos + n - 1); }
        if (buf) {
            const size_t i = (size_t)(shift / 8); const unsigned off = (unsigned)(shift % 8);
            buf[i] |= (unsigned char)(chunk << off);
            if (off + n > 8) buf[i + 1] |= (unsigned char)(chunk >> (8 - off));
        } else {
            word |= (uint64_t)chunk << shift;
        }
        pos += n;
    }
    if (!buf) return RESULT_OK(LONG2FIX((korb_sword_t)word));
    korb_mp_t z; korb_mp_init(z);
    korb_mp_import(z, (size_t)((len + 7) / 8), -1, 1, 0, 0, buf);
    free(buf);
    const RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}
/* bit_get(offset) / bit_get(offset, length) / bit_get(range): a region that does not fit is nil (no clamp). */
static RESULT korb_m_str_bit_get(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t pos; bool lsb;
    CHECK(korb_str_bit_split(c, slots, a, &pos, &lsb));
    KORB_ARGC_CHECK(c, slots, pos, 1, 2);
    const korb_value target = KORB_SLICE_GET(a, 0);
    const bool is_range = KORB_RANGE_P(target);
    uint64_t beg = 0, len = 0, end_excl = 0;
    bool end_open = false;
    if (pos == 1 && !is_range) {
        CHECK(korb_str_bit_u64(c, slots, target, false, NULL, &beg));
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* after #to_int */
        if (beg / 8 >= (uint64_t)s->len) return RESULT_OK(KORB_NIL);
        const bool on = ((unsigned char)korb_str_ptr(s)[beg >> 3] & KORB_STR_BITMASK(beg, lsb)) != 0;
        return RESULT_OK(LONG2FIX(on ? 1 : 0));
    }
    if (is_range) {
        if (UNLIKELY(pos == 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit length not allowed with a Range");
        CHECK(korb_str_bit_range(c, slots, target, &beg, &end_excl, &end_open));
    } else {
        CHECK(korb_str_bit_u64(c, slots, target, false, NULL, &beg));
        CHECK(korb_str_bit_u64(c, slots, KORB_SLICE_GET(a, 1), true, NULL, &len));
    }
    const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* after #to_int */
    const uint64_t total = (uint64_t)s->len * 8u;
    if (beg > total) return RESULT_OK(KORB_NIL);
    if (is_range) {
        uint64_t e = end_open ? total : end_excl;
        if (e < beg) e = beg;
        len = e - beg;
    }
    if (len > total - beg) return RESULT_OK(KORB_NIL);
    if (len == 0) return RESULT_OK(LONG2FIX(0));
    return korb_str_bit_region(c, slots, s, beg, len, lsb);
}
static RESULT korb_m_str_bit_setp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_bit_read(c, slots, self, a, true); }

/* op: +1 set, -1 clear, 0 flip (CRuby's str_mutate_bit).  The frozen check (a chilled string's warning
 * can run Ruby that resizes self) and the bounds check both come after the arguments' #to_int. */
static RESULT korb_str_bit_write(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const int op) {
    uint32_t pos; bool lsb;
    CHECK(korb_str_bit_split(c, slots, a, &pos, &lsb));
    KORB_ARGC_CHECK(c, slots, pos, 1, 2);
    const korb_value target = KORB_SLICE_GET(a, 0);
    const bool is_range = KORB_RANGE_P(target);
    uint64_t beg = 0, len = 0, end_excl = 0;
    bool end_open = false;
    if (pos == 1 && !is_range) {
        CHECK(korb_str_bit_u64(c, slots, target, false, NULL, &beg));
        KORB_STR_MODIFY(c, slots, self);
        KorbString *const s = VAL2STR(KORB_REF_GET(self));
        if (beg / 8 >= (uint64_t)s->len) return korb_raise(c, slots, KORB_E_INDEX, 0, "bit offset %lu out of string", (unsigned long)beg);
        korb_str_bit_apply((unsigned char *)&korb_str_ptr_w(s)[beg >> 3], KORB_STR_BITMASK(beg, lsb), op);
        return RESULT_OK(KORB_REF_GET(self));
    }
    if (is_range) {
        if (UNLIKELY(pos == 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit length not allowed with a Range");
        CHECK(korb_str_bit_range(c, slots, target, &beg, &end_excl, &end_open));
    } else {
        CHECK(korb_str_bit_u64(c, slots, target, false, NULL, &beg));
        CHECK(korb_str_bit_u64(c, slots, KORB_SLICE_GET(a, 1), true, NULL, &len));
    }
    KORB_STR_MODIFY(c, slots, self);   /* even for an empty region */
    KorbString *const s = VAL2STR(KORB_REF_GET(self));
    const uint64_t total = (uint64_t)s->len * 8u;
    if (is_range) {   /* str_bit_range_resolve */
        uint64_t e = end_open ? total : end_excl;
        if (e < beg) e = beg;
        len = e - beg;
    }
    if (beg > total || len > total - beg) {
        if (is_range) return korb_str_bit_range_oos(c, slots, KORB_SLICE_GET(a, 0));
        if (beg > total) return korb_raise(c, slots, KORB_E_INDEX, 0, "bit offset %lu out of string", (unsigned long)beg);
        return korb_raise(c, slots, KORB_E_INDEX, 0, "bit offset %lu with length %lu out of string", (unsigned long)beg, (unsigned long)len);
    }
    if (len == 0) return RESULT_OK(KORB_REF_GET(self));
    unsigned char *const p = (unsigned char *)korb_str_ptr_w(s);
    const uint64_t last = beg + len - 1, fb = beg / 8, lb = last / 8;
    if (fb == lb) {
        korb_str_bit_apply(p + fb, korb_str_bit_mask((unsigned)(beg & 7), (unsigned)(last & 7), lsb), op);
        return RESULT_OK(KORB_REF_GET(self));
    }
    korb_str_bit_apply(p + fb, korb_str_bit_mask((unsigned)(beg & 7), 7, lsb), op);
    for (uint64_t i = fb + 1; i < lb; i++) p[i] = op > 0 ? 0xFF : op < 0 ? 0 : (unsigned char)~p[i];
    korb_str_bit_apply(p + lb, korb_str_bit_mask(0, (unsigned)(last & 7), lsb), op);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_bit_set(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_str_bit_write(c, slots, self, a, +1); }
static RESULT korb_m_str_bit_clear(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_bit_write(c, slots, self, a, -1); }
static RESULT korb_m_str_bit_flip(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_str_bit_write(c, slots, self, a, 0); }
/* bit_count / bit_count(offset, length) / bit_count(range): reads clamp to the bits that exist. */
static RESULT korb_m_str_bit_count(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t pos; bool lsb;
    CHECK(korb_str_bit_split(c, slots, a, &pos, &lsb));
    KORB_ARGC_CHECK(c, slots, pos, 0, 2);
    if (pos == 0) {
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));
        return RESULT_OK(LONG2FIX(korb_popcount_bytes((const unsigned char *)korb_str_ptr(s), s->len)));
    }
    const korb_value target = KORB_SLICE_GET(a, 0);
    const bool is_range = KORB_RANGE_P(target);
    uint64_t beg = 0, len = 0, end_excl = 0;
    bool end_open = false;
    if (is_range) {
        if (UNLIKELY(pos == 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit length not allowed with a Range");
        CHECK(korb_str_bit_range(c, slots, target, &beg, &end_excl, &end_open));
    } else if (pos == 1) {
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no bit length given");
    } else {
        CHECK(korb_str_bit_u64(c, slots, target, false, NULL, &beg));
        CHECK(korb_str_bit_u64(c, slots, KORB_SLICE_GET(a, 1), true, NULL, &len));
    }
    const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* after #to_int */
    const uint64_t total = (uint64_t)s->len * 8u;
    if (is_range) {
        if (beg > total) return RESULT_OK(LONG2FIX(0));
        uint64_t e = end_open ? total : end_excl;
        if (e < beg) e = beg;
        len = e - beg;
    } else if (beg >= total) return RESULT_OK(LONG2FIX(0));
    if (len > total - beg) len = total - beg;
    if (len == 0) return RESULT_OK(LONG2FIX(0));
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    const uint64_t last = beg + len - 1, fb = beg / 8, lb = last / 8;
    if (fb == lb) return RESULT_OK(LONG2FIX(__builtin_popcount(p[fb] & korb_str_bit_mask((unsigned)(beg & 7), (unsigned)(last & 7), lsb))));
    korb_sword_t n = __builtin_popcount(p[fb] & korb_str_bit_mask((unsigned)(beg & 7), 7, lsb));
    n += korb_popcount_bytes(p + fb + 1, (uint32_t)(lb - fb - 1));
    n += __builtin_popcount(p[lb] & korb_str_bit_mask(0, (unsigned)(last & 7), lsb));
    return RESULT_OK(LONG2FIX(n));
}


/* rb_to_int for bit_put's value / bit_index's bit: Float truncates, #to_int otherwise.  The original is parked in
 * slots[0] for the message; *out is the Integer (the caller roots it). */
static RESULT korb_str_bit_toint(CTX *c, korb_value *slots, const korb_value v, korb_value *const out) {
    *out = v;
    if (KORB_INTEGER_P(v)) return RESULT_OK(KORB_NIL);
    if (KORB_FLOAT_P(v)) {
        const RESULT fr = korb_flt_toint(c, slots, korb_float_val(v), 3);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        *out = fr.value;
        return RESULT_OK(KORB_NIL);
    }
    slots[0] = v;
    korb_value t = v;
    const RESULT cr = korb_coerce_to_int(c, slots + 1, &t);
    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    if (UNLIKELY(!KORB_INTEGER_P(t))) return korb_raise_no_int(c, slots + 1, slots[0]);
    *out = t;
    return RESULT_OK(KORB_NIL);
}

/* CRuby's str_bit_value_out_of_range: a Bignum is not expanded into the message. */
static RESULT korb_str_bit_value_oor(CTX *c, korb_value *slots, const korb_value v, const uint64_t len) {
    if (FIXNUM_P(v)) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of %lu-bit range", (long)FIX2LONG(v), (unsigned long)len);
    return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum out of %lu-bit range", (unsigned long)len);
}

/* bit_put(offset, value) / bit_put(offset, length, value) / bit_put(range, value): CRuby's rb_str_bit_put.
 * The region rules are bit_set's (no clamp, never extends self); the value is a non-negative Integer that fits. */
static RESULT korb_m_str_bit_put(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t pos; bool lsb;
    CHECK(korb_str_bit_split(c, slots, a, &pos, &lsb));
    KORB_ARGC_CHECK(c, slots, pos, 2, 3);
    const korb_value target = KORB_SLICE_GET(a, 0);
    const bool is_range = KORB_RANGE_P(target);
    const bool is_single = (pos == 2 && !is_range);
    uint64_t beg = 0, len = 1, end_excl = 0;
    bool end_open = false;
    /* slots[0] roots the value; the helpers use slots + 1 on */
    if (is_range) {
        if (UNLIKELY(pos == 3)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit length not allowed with a Range");
        CHECK(korb_str_bit_range(c, slots + 1, target, &beg, &end_excl, &end_open));
    } else {
        CHECK(korb_str_bit_u64(c, slots + 1, target, false, NULL, &beg));
        if (pos == 3) CHECK(korb_str_bit_u64(c, slots + 1, KORB_SLICE_GET(a, 1), true, NULL, &len));
    }
    korb_value value;
    CHECK(korb_str_bit_toint(c, slots + 1, KORB_SLICE_GET(a, pos - 1), &value));
    slots[0] = value;
    KORB_STR_MODIFY(c, slots + 1, self);   /* even for an empty region */
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    const uint64_t total = (uint64_t)s->len * 8u;
    if (is_range) {
        uint64_t e = end_open ? total : end_excl;
        if (beg > total) return korb_str_bit_range_oos(c, slots + 1, KORB_SLICE_GET(a, 0));
        if (e < beg) e = beg;
        len = e - beg;
        if (len > total - beg) return korb_str_bit_range_oos(c, slots + 1, KORB_SLICE_GET(a, 0));
    } else if (beg > total || (is_single && beg == total)) {
        return korb_raise(c, slots + 1, KORB_E_INDEX, 0, "bit offset %lu out of string", (unsigned long)beg);
    } else if (len > total - beg) {
        return korb_raise(c, slots + 1, KORB_E_INDEX, 0, "bit offset %lu with length %lu out of string", (unsigned long)beg, (unsigned long)len);
    }
    value = slots[0];
    const bool big = !FIXNUM_P(value);
    if (len == 0) {
        if (value != LONG2FIX(0)) return korb_str_bit_value_oor(c, slots + 1, value, len);
        return RESULT_OK(KORB_REF_GET(self));
    }
    uint64_t nbits;
    if (big) {
        if (korb_mp_sgn(VAL2BIG(value)->z) < 0) return korb_str_bit_value_oor(c, slots + 1, value, len);
        nbits = korb_mp_sizeinbase(VAL2BIG(value)->z, 2);
    } else {
        if (FIX2LONG(value) < 0) return korb_str_bit_value_oor(c, slots + 1, value, len);
        nbits = FIX2LONG(value) == 0 ? 0 : 64 - (unsigned)__builtin_clzll((unsigned long long)FIX2LONG(value));
    }
    if (nbits > len) return korb_str_bit_value_oor(c, slots + 1, value, len);
    /* the value as little-endian bytes (nothing below can raise or move the heap) */
    unsigned char *vbuf = NULL;
    uint64_t fixv = 0;
    const size_t nb = (size_t)((nbits + 7) / 8);
    if (big) {
        vbuf = calloc(nb ? nb : 1, 1);
        if (!vbuf) abort();
        size_t cnt = 0;
        korb_mp_export(vbuf, &cnt, -1, 1, 0, 0, VAL2BIG(value)->z);
    } else {
        fixv = (uint64_t)FIX2LONG(value);
    }
    s = VAL2STR(KORB_REF_GET(self));
    unsigned char *const p = (unsigned char *)korb_str_ptr_w(s);
    const uint64_t end = beg + len;
    for (uint64_t ps = beg; ps < end; ) {
        const uint64_t bi = ps / 8;
        const unsigned lo = (unsigned)(ps % 8);
        const unsigned hi = ((end - 1) / 8 == bi) ? (unsigned)((end - 1) % 8) : 7;
        const unsigned n = hi - lo + 1;
        const unsigned field = (1u << n) - 1;
        const uint64_t shift = lsb ? ps - beg : (end - 1) - (ps + n - 1);
        const size_t i = (size_t)(shift / 8);
        const unsigned off = (unsigned)(shift % 8);
        unsigned b0, b1;
        if (big) { b0 = i < nb ? vbuf[i] : 0; b1 = i + 1 < nb ? vbuf[i + 1] : 0; }
        else     { b0 = i < 8 ? (unsigned)((fixv >> (8 * i)) & 0xFF) : 0; b1 = i + 1 < 8 ? (unsigned)((fixv >> (8 * (i + 1))) & 0xFF) : 0; }
        unsigned chunk = b0 >> off;
        if (off + n > 8) chunk |= b1 << (8 - off);
        chunk &= field;
        const unsigned phys = lsb ? lo : 7 - hi;
        p[bi] = (unsigned char)((p[bi] & ~(field << phys)) | (chunk << phys));
        ps += n;
    }
    free(vbuf);
    return RESULT_OK(KORB_REF_GET(self));
}

/* bit_index(bit, offset = 0) / bit_index(bit, offset, length) / bit_index(bit, range): CRuby's rb_str_bit_index.
 * Reads clamp to the bits that exist; nil when no bit of the window matches. */
static RESULT korb_m_str_bit_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    uint32_t pos; bool lsb;
    CHECK(korb_str_bit_split(c, slots, a, &pos, &lsb));
    KORB_ARGC_CHECK(c, slots, pos, 1, 3);
    korb_value bv;
    CHECK(korb_str_bit_toint(c, slots, KORB_SLICE_GET(a, 0), &bv));
    int bit;
    if (bv == LONG2FIX(0)) bit = 0;
    else if (bv == LONG2FIX(1)) bit = 1;
    else if (!FIXNUM_P(bv)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected 0 or 1 as bit");
    else return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "expected 0 or 1 as bit: %ld", (long)FIX2LONG(bv));
    uint64_t beg = 0, len = 0, end_excl = 0;
    bool end_open = false;
    const bool is_range = pos >= 2 && KORB_RANGE_P(KORB_SLICE_GET(a, 1));
    if (is_range) {
        if (UNLIKELY(pos == 3)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "bit length not allowed with a Range");
        CHECK(korb_str_bit_range(c, slots, KORB_SLICE_GET(a, 1), &beg, &end_excl, &end_open));
    } else if (pos >= 2) {
        CHECK(korb_str_bit_u64(c, slots, KORB_SLICE_GET(a, 1), false, NULL, &beg));
        if (pos == 3) CHECK(korb_str_bit_u64(c, slots, KORB_SLICE_GET(a, 2), true, NULL, &len));
    }
    const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* after #to_int */
    const uint64_t total = (uint64_t)s->len * 8u;
    if (is_range) {
        if (beg > total) return RESULT_OK(KORB_NIL);
        uint64_t e = end_open ? total : end_excl;
        if (e < beg) e = beg;
        len = e - beg;
    } else {
        if (beg >= total) return RESULT_OK(KORB_NIL);
        if (pos < 3) len = total - beg;
    }
    if (len > total - beg) len = total - beg;
    if (len == 0) return RESULT_OK(KORB_NIL);
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    const uint64_t end = beg + len;
    const unsigned char invert = bit ? 0 : 0xFF;
    const uint64_t no_match = bit ? 0 : UINT64_MAX;
    uint64_t bi = beg / 8;
    const uint64_t lb = (end - 1) / 8;
    unsigned lo = (unsigned)(beg % 8);
    for (; bi <= lb; bi++, lo = 0) {
        while (lo == 0 && lb - bi >= 8) {   /* skip whole words without a match */
            uint64_t w; memcpy(&w, p + bi, 8);
            if (w != no_match) break;
            bi += 8;
        }
        const unsigned hi = bi == lb ? (unsigned)((end - 1) % 8) : 7;
        const unsigned m = (unsigned)((p[bi] ^ invert) & korb_str_bit_mask(lo, hi, lsb));
        if (m == 0) continue;
        const unsigned logical = lsb ? (unsigned)__builtin_ctz(m) : 7 - (31 - (unsigned)__builtin_clz(m));
        return RESULT_OK(LONG2FIX((korb_sword_t)(bi * 8 + logical)));
    }
    return RESULT_OK(KORB_NIL);
}

/* op: 0 and, 1 or, 2 xor, 3 not (no operand).  The non-bang forms always answer
 * a fresh BINARY String; the bang forms rewrite self and keep its encoding. */
static RESULT korb_str_bitwise(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               const int op, const bool in_place) {
    slots[0] = KORB_REF_GET(self);                  /* self and the operand are parked: */
    slots[1] = (op == 3) ? KORB_NIL : KORB_SLICE_GET(a, 0);   /* both the coercion and the result alloc may move them */
    if (op != 3 && UNLIKELY(!KORB_STRING_P(slots[1]))) {
        const char *const cls = korb_coerce_name(c, slots[1]);
        RESULT cr = korb_coerce_to_str(c, slots + 2, &slots[1]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots + 2, KORB_E_TYPE, 0, "no implicit conversion of %s into String", cls);
    }
    const uint32_t n = VAL2STR(slots[0])->len;
    if (op != 3) {
        const uint32_t on = VAL2STR(slots[1])->len;
        if (UNLIKELY(n != on))                       /* checked before frozenness, like CRuby */
            return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0,
                              "operands must have the same length (%u vs %u)", n, on);
    }
    if (in_place) {
        KORB_CHECK_FROZEN(c, slots + 2, slots[0]);
        unsigned char *const d = (unsigned char *)korb_str_ptr_w(VAL2STR(slots[0]));
        const unsigned char *const o = (op == 3) ? NULL : (const unsigned char *)korb_str_ptr(VAL2STR(slots[1]));
        for (uint32_t i = 0; i < n; i++)
            d[i] = (unsigned char)(op == 0 ? (d[i] & o[i]) : op == 1 ? (d[i] | o[i]) : op == 2 ? (d[i] ^ o[i]) : (unsigned char)~d[i]);
        return RESULT_OK(slots[0]);
    }
    unsigned char *const out = malloc(n ? n : 1);    /* libc-stable: outlives the alloc below */
    {
        const unsigned char *const s = (const unsigned char *)korb_str_ptr(VAL2STR(slots[0]));
        const unsigned char *const o = (op == 3) ? NULL : (const unsigned char *)korb_str_ptr(VAL2STR(slots[1]));
        for (uint32_t i = 0; i < n; i++)
            out[i] = (unsigned char)(op == 0 ? (s[i] & o[i]) : op == 1 ? (s[i] | o[i]) : op == 2 ? (s[i] ^ o[i]) : (unsigned char)~s[i]);
    }
    RESULT r = korb_str_new(c, slots + 2, (const char *)out, n);
    free(out);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_BINARY);
    return r;
}
static RESULT korb_m_str_bitwise_and(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_str_bitwise(c, slots, self, a, 0, false); }
static RESULT korb_m_str_bitwise_or(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { return korb_str_bitwise(c, slots, self, a, 1, false); }
static RESULT korb_m_str_bitwise_xor(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_str_bitwise(c, slots, self, a, 2, false); }
static RESULT korb_m_str_bitwise_not(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_str_bitwise(c, slots, self, a, 3, false); }
static RESULT korb_m_str_bitwise_and_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_bitwise(c, slots, self, a, 0, true); }
static RESULT korb_m_str_bitwise_or_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_str_bitwise(c, slots, self, a, 1, true); }
static RESULT korb_m_str_bitwise_xor_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_bitwise(c, slots, self, a, 2, true); }
static RESULT korb_m_str_bitwise_not_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_bitwise(c, slots, self, a, 3, true); }
/* a Symbol with bytes that are no UTF-8 is a binary / legacy-encoding one in CRuby, never a broken one: a Regexp must not raise on it */
static void korb_sym_str_unbroken(const korb_value sv, const korb_slice a)
{
    if (KORB_SLICE_LEN(a) >= 1 && KORB_REGEXP_P(KORB_SLICE_GET(a, 0)) && KORB_STR_ENC(sv) == KORB_ENC_UTF8 && !korb_str_utf8_valid(VAL2STR(sv)))
        KORB_STR_ENC_SET(sv, KORB_ENC_BINARY);
}
static RESULT korb_sym_case_src(CTX *c, korb_value *slots, korb_ref self);
static RESULT korb_sym_case_intern(CTX *c, korb_value *slots, const korb_value str);
static RESULT korb_m_sym_slice(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_sym_case_src(c, slots, self));
    korb_sym_str_unbroken(slots[0], a);
    return korb_m_str_aref(c, slots + 1, KORB_REF_AT(&slots[0]), a);
}
static RESULT korb_m_str_succ(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_sym_succ(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_sym_case_src(c, slots, self));
    RESULT r = korb_m_str_succ(c, slots + 1, KORB_REF_AT(&slots[0]), a);   /* succ'd string */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return korb_sym_case_intern(c, slots, r.value);
}
static RESULT korb_m_str_swapcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
/* The Symbol's name as a String (its length and encoding kept), into slots[0]. */
static RESULT korb_sym_case_src(CTX *c, korb_value *slots, korb_ref self) {
    const uint32_t id = SYM2ID(KORB_REF_GET(self));
    slots[0] = UNWRAP(korb_str_new(c, slots, korb_sym_name(c->vm, id), c->vm->sym_lens[id]));
    KORB_STR_ENC_SET(slots[0], c->vm->sym_encs[id]);
    return RESULT_OK(slots[0]);
}
static RESULT korb_sym_case_intern(CTX *c, korb_value *slots, const korb_value str) {
    slots[1] = str;   /* root the new string across the (alloc'ing) intern */
    const KorbString *const rs = VAL2STR(slots[1]);
    return RESULT_OK(ID2SYM(korb_intern_enc(c->vm, korb_str_ptr(rs), rs->len, KORB_STR_ENC(slots[1]))));
}
/* Symbol case mapping: the String op (0=upcase 1=downcase 2=capitalize) on the
 * name, with the same options, re-interned. */
static RESULT korb_sym_case(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int op) {
    const RESULT o = korb_str_case_opts(c, slots, a, op);
    if (UNLIKELY(o.state != KORB_NORMAL)) return o;
    CHECK(korb_sym_case_src(c, slots, self));
    const RESULT r = korb_str_transform(c, slots + 1, KORB_REF_AT(&slots[0]), op, (int)FIX2LONG(o.value));
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return korb_sym_case_intern(c, slots, r.value);
}
static RESULT korb_m_sym_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    korb_value o = KORB_SLICE_GET(a, 0);
    if (!SYMBOL_P(o)) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX(korb_sym_name_cmp(c->vm, SYM2ID(KORB_REF_GET(self)), SYM2ID(o))));
}
/* relational op on Symbols by name. op: 0='<' 1='<=' 2='>' 3='>=' */
static RESULT korb_m_sym_rel(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int op) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!SYMBOL_P(o))) return korb_raise_cmperr(c, slots, 0, KORB_REF_GET(self), o, false);
    const int r = korb_sym_name_cmp(c->vm, SYM2ID(KORB_REF_GET(self)), SYM2ID(o));
    bool t = op == 0 ? r < 0 : op == 1 ? r <= 0 : op == 2 ? r > 0 : r >= 0;
    return RESULT_OK(t ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_sym_lt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_sym_rel(c, slots, self, a, 0); }
static RESULT korb_m_sym_le(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_sym_rel(c, slots, self, a, 1); }
static RESULT korb_m_sym_gt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_sym_rel(c, slots, self, a, 2); }
static RESULT korb_m_sym_ge(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_m_sym_rel(c, slots, self, a, 3); }
static RESULT korb_m_sym_casecmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {   /* String#casecmp of the names (nil for incompatible encodings) */
    korb_value o = KORB_SLICE_GET(a, 0);
    if (!SYMBOL_P(o)) return RESULT_OK(KORB_NIL);
    const uint32_t ia = SYM2ID(KORB_REF_GET(self)), ib = SYM2ID(o);
    slots[0] = korb_fstr_get(c, slots + 1, korb_sym_name(c->vm, ia), c->vm->sym_lens[ia], c->vm->sym_encs[ia]);
    slots[1] = korb_fstr_get(c, slots + 2, korb_sym_name(c->vm, ib), c->vm->sym_lens[ib], c->vm->sym_encs[ib]);
    return korb_m_str_casecmp(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(slots + 1, 1));
}
static RESULT korb_m_sym_casecmp_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (!SYMBOL_P(o)) return RESULT_OK(KORB_NIL);
    const uint32_t ia = SYM2ID(KORB_REF_GET(self)), ib = SYM2ID(o);
    slots[0] = korb_fstr_get(c, slots + 1, korb_sym_name(c->vm, ia), c->vm->sym_lens[ia], c->vm->sym_encs[ia]);
    slots[1] = korb_fstr_get(c, slots + 2, korb_sym_name(c->vm, ib), c->vm->sym_lens[ib], c->vm->sym_encs[ib]);
    if (!korb_casecmp_compatible(c, slots[0], slots[1])) return RESULT_OK(KORB_NIL);
    if (UNLIKELY(korb_casecmp_xform_p(c, slots[0]) || korb_casecmp_xform_p(c, slots[1])))
        return korb_casecmp_fold_eq(c, slots + 2, slots[0], slots[1]);
    const int mode = korb_casecmp_fold_mode(c, slots[0], slots[1]);
    const KorbString *s = VAL2STR(slots[0]), *t = VAL2STR(slots[1]);
    char *fa, *fb; uint32_t la, lb;
    korb_case_transform_buf(c->vm, KORB_STR_ENC(slots[0]), korb_str_ptr(s), s->len, 1, mode, &fa, &la);
    korb_case_transform_buf(c->vm, KORB_STR_ENC(slots[1]), korb_str_ptr(t), t->len, 1, mode, &fb, &lb);
    const bool eq = (la == lb) && memcmp(fa, fb, la) == 0;
    free(fa); free(fb);
    return RESULT_OK(eq ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_sym_between(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value lo = KORB_SLICE_GET(a, 0), hi = KORB_SLICE_GET(a, 1);
    (void)lo; (void)hi;
    return korb_num_between(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), KORB_SLICE_GET(a, 1));
}
static RESULT korb_m_cmpbl_clamp(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (set.c) */
static RESULT korb_m_sym_clamp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value lo, hi;
    if (UNLIKELY(KORB_CLAMP_SLOW_P(a))) return korb_clamp_slow(c, slots, self, a);
    if (KORB_SLICE_LEN(a) == 1) {
        if (UNLIKELY(!KORB_RANGE_P(KORB_SLICE_GET(a, 0))))            /* clamp(x) single non-Range → TypeError */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Range)", korb_type_name(KORB_SLICE_GET(a, 0)));
        const KorbRange *r = VAL2RANGE(KORB_SLICE_GET(a, 0)); if (UNLIKELY(r->exclude_end && r->rend != KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "cannot clamp with an exclusive range"); lo = r->rbegin; hi = r->rend;
    } else if (KORB_SLICE_LEN(a) == 2) { lo = KORB_SLICE_GET(a, 0); hi = KORB_SLICE_GET(a, 1); }
    else return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2)", (unsigned)KORB_SLICE_LEN(a));
    if (UNLIKELY((lo != KORB_NIL && !SYMBOL_P(lo)) || (hi != KORB_NIL && !SYMBOL_P(hi))))
        return korb_m_cmpbl_clamp(c, slots, self, a);        /* non-Symbol bounds: Comparable's comparison error */
    const uint32_t sid = SYM2ID(KORB_REF_GET(self));
    if (UNLIKELY(lo != KORB_NIL && hi != KORB_NIL && korb_sym_name_cmp(c->vm, SYM2ID(lo), SYM2ID(hi)) > 0))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "min argument must be less than or equal to max argument");
    if (lo != KORB_NIL && SYMBOL_P(lo) && korb_sym_name_cmp(c->vm, sid, SYM2ID(lo)) < 0) return RESULT_OK(lo);
    if (hi != KORB_NIL && SYMBOL_P(hi) && korb_sym_name_cmp(c->vm, sid, SYM2ID(hi)) > 0) return RESULT_OK(hi);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_sym_upcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a)     { return korb_sym_case(c, slots, self, a, 0); }
static RESULT korb_m_sym_downcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_sym_case(c, slots, self, a, 1); }
static RESULT korb_m_sym_capitalize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_sym_case(c, slots, self, a, 2); }
static RESULT korb_m_sym_swapcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_sym_case_src(c, slots, self));
    const RESULT r = korb_m_str_swapcase(c, slots + 1, KORB_REF_AT(&slots[0]), a);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    return korb_sym_case_intern(c, slots, r.value);
}
/* the Symbol's name as a String in the Symbol's own encoding (NUL-safe length) */
static RESULT korb_sym_name_str(CTX *c, korb_value *slots, korb_value sym) {
    const uint32_t id = SYM2ID(sym);
    RESULT r = korb_str_new(c, slots, korb_sym_name(c->vm, id), c->vm->sym_lens[id]);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, c->vm->sym_encs[id]);
    return r;
}
static bool korb_ascii_bytes_p(const char *const restrict p, const uint32_t n) {
    for (uint32_t i = 0; i < n; i++) if ((unsigned char)p[i] >= 0x80) return false;
    return true;
}
/* Symbol#start_with? / end_with? without the name String (railsbench: 95k an iteration): when the name and every
 * argument are ASCII-only Strings in ASCII-compatible encodings, no encoding error or char boundary can differ from
 * the String method's, so bytes decide.  Anything else (Regexp, #to_str, non-ASCII) takes the String method. */
static int korb_sym_affix_fast(CTX *c, const korb_value sym, const korb_slice a, const bool at_end) {
    const uint32_t id = SYM2ID(sym);
    const char *const nm = korb_sym_name(c->vm, id); const uint32_t nl = c->vm->sym_lens[id];
    if (!korb_enc_ascii_compat_idx(c->vm, c->vm->sym_encs[id]) || !korb_ascii_bytes_p(nm, nl)) return -1;
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        const korb_value pv = KORB_SLICE_GET(a, i);
        if (!KORB_STRING_P(pv) || !korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(pv))) return -1;
        const KorbString *const p = VAL2STR(pv);
        if (!korb_ascii_bytes_p(korb_str_ptr(p), p->len)) return -1;
    }
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        const KorbString *const p = VAL2STR(KORB_SLICE_GET(a, i));
        if (p->len <= nl && memcmp(nm + (at_end ? nl - p->len : 0), korb_str_ptr(p), p->len) == 0) return 1;
    }
    return 0;
}
static RESULT korb_m_sym_start_with(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const int f = korb_sym_affix_fast(c, KORB_REF_GET(self), a, false);
    if (f >= 0) return RESULT_OK(f ? KORB_TRUE : KORB_FALSE);
    slots[0] = UNWRAP(korb_sym_name_str(c, slots, KORB_REF_GET(self)));
    korb_sym_str_unbroken(slots[0], a);
    return korb_m_str_start_with(c, slots + 1, KORB_REF_AT(&slots[0]), a);
}
static RESULT korb_m_sym_end_with(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const int f = korb_sym_affix_fast(c, KORB_REF_GET(self), a, true);
    if (f >= 0) return RESULT_OK(f ? KORB_TRUE : KORB_FALSE);
    slots[0] = UNWRAP(korb_sym_name_str(c, slots, KORB_REF_GET(self)));
    return korb_m_str_end_with(c, slots + 1, KORB_REF_AT(&slots[0]), a);
}
/* StringValue(slots[0]): TRUE when it is now a String, FALSE when it has no #to_str, or the raise (an exception from #to_str, a wrong-typed answer). */
static RESULT korb_str_search_coerce(CTX *c, korb_value *slots) {
    return korb_coerce_to_str(c, slots, &slots[0]);
}
static RESULT korb_m_str_byteindex(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    /* CRuby order: start offset is converted and range-checked BEFORE the
     * pattern is type-checked ("".byteindex(1, -1) → nil, no TypeError). */
    korb_sword_t start = 0;
    if (KORB_SLICE_LEN(a) >= 2) {
        korb_value ov = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(!korb_to_index(ov, &start))) {
            RESULT cr = korb_coerce_to_int(c, slots + 1, &ov);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(ov, &start)) {
                if (KORB_BIGNUM_P(ov) && korb_big_over_long(ov)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
                return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
            }
        }
        const korb_sword_t slen = (korb_sword_t)VAL2STR(KORB_REF_GET(self))->len;
        if (start < 0) start += slen;
        if (start < 0 || start > slen) {                 /* a Regexp that could not run still clears $~ */
            if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0))) korb_re_set_lastmatch(c, KORB_NIL);
            return RESULT_OK(KORB_NIL);
        }
        if (!korb_str_char_head_p(c->vm, KORB_REF_GET(self), (uint32_t)start))
            return korb_raise(c, slots + 1, KORB_E_INDEX, 0, "offset %lld does not land on character boundary", (long long)start);
    }
    if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0)))         /* byteindex(regexp[, start_byte]) */
        return korb_re_str_index(c, slots, self, KORB_SLICE_GET(a, 0), (long)start, true);
    slots[0] = KORB_SLICE_GET(a, 0);                 /* search (coerce via #to_str) */
    { const RESULT cr = korb_str_search_coerce(c, slots);
      if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
      if (cr.value == KORB_FALSE)
          return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0))); }
    { uint32_t ce;                                    /* incompatible encodings: CompatibilityError, not a miss */
      if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), slots[0], &ce)))
          return korb_raise_enc_compat(c, slots + 1, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(slots[0])); }
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *n = VAL2STR(slots[0]);   /* read after dispatch */
    uint32_t off = (uint32_t)start;
    int32_t b = korb_byte_find(korb_str_ptr(s) + off, s->len - off, korb_str_ptr(n), n->len);
    while (b >= 0 && UNLIKELY(!korb_str_char_head_p(c->vm, KORB_REF_GET(self), off + (uint32_t)b))) {   /* not a character head: keep looking */
        off += (uint32_t)b + 1;
        b = korb_byte_find(korb_str_ptr(s) + off, s->len - off, korb_str_ptr(n), n->len);
    }
    return RESULT_OK(b < 0 ? KORB_NIL : LONG2FIX(off + (uint32_t)b));
}
static RESULT korb_m_str_byterindex(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    korb_sword_t stop = 0; bool have_stop = false;
    if (KORB_SLICE_LEN(a) >= 2) {                    /* stop offset first (CRuby order) */
        korb_value ov = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(!korb_to_index(ov, &stop))) {
            RESULT cr = korb_coerce_to_int(c, slots + 1, &ov);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(ov, &stop)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
        }
        const korb_sword_t slen = (korb_sword_t)VAL2STR(KORB_REF_GET(self))->len;
        if (stop < 0) stop += slen;
        if (stop < 0) {
            if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0))) korb_re_set_lastmatch(c, KORB_NIL);
            return RESULT_OK(KORB_NIL);
        }
        if (stop < slen && !korb_str_char_head_p(c->vm, KORB_REF_GET(self), (uint32_t)stop))   /* any encoding (CRuby str_ensure_byte_pos) */
            return korb_raise(c, slots + 1, KORB_E_INDEX, 0, "offset %lld does not land on character boundary", (long long)stop);
        have_stop = true;
    }
    if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0)))         /* byterindex(regexp[, stop_byte]) */
        return korb_re_str_rindex(c, slots, self, KORB_SLICE_GET(a, 0), (long)stop, true, have_stop);
    slots[0] = KORB_SLICE_GET(a, 0);                 /* search (coerce via #to_str) */
    { const RESULT cr = korb_str_search_coerce(c, slots);
      if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
      if (cr.value == KORB_FALSE)
          return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0))); }
    { uint32_t ce;                                    /* incompatible encodings: CompatibilityError, not a miss */
      if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), slots[0], &ce)))
          return korb_raise_enc_compat(c, slots + 1, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(slots[0])); }
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *n = VAL2STR(slots[0]);   /* read after dispatch */
    if (n->len > s->len) return RESULT_OK(KORB_NIL);
    int32_t hi = (int32_t)(s->len - n->len);
    if (have_stop && stop < hi) hi = (int32_t)stop;
    for (int32_t i = hi; i >= 0; i--)
        if (memcmp(korb_str_ptr(s) + i, korb_str_ptr(n), n->len) == 0) return RESULT_OK(LONG2FIX(i));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_str_chr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    if (s->len == 0) return korb_str_slice_new(c, slots, self, 0, 0);   /* "" in the receiver's encoding */
    const uint32_t cl = korb_str_char_bytes(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), (const unsigned char *)korb_str_ptr(s), 0, s->len);
    return korb_str_slice_new(c, slots, self, 0, cl);
}
/* String#ord — codepoint of the first character (UTF-8); empty → ArgumentError. */
static RESULT korb_m_str_ord(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value v = KORB_REF_GET(self);
    const KorbString *s = VAL2STR(v);
    if (UNLIKELY(s->len == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "empty string");
    const uint32_t enc = KORB_STR_ENC(v);
    const unsigned char *d = (const unsigned char *)korb_str_ptr(s);
    /* A multi-byte encoding koruby can step: CRuby reports the character's own
     * bytes read big-endian for the legacy charsets (EUC-JP "あ" is 0xA4A2), and
     * the Unicode scalar for the UTF-16/32 families. */
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && korb_enc_char_steppable(c->vm, enc)) {
        const korb_mb_t trans = korb_enc_mb_of(c->vm, enc);
        if (trans != 0 && korb_mb_len(trans, d, 0, s->len) <= 0)
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, enc));
        uint32_t cl = 0;
        const uint32_t cp = korb_enc_codepoint_at(c->vm, enc, d, 0, s->len, &cl);
        if (trans == 0 && UNLIKELY(!korb_enc_bytes_valid(c->vm, enc, (const char *)d, cl)))   /* rb_enc_codepoint_len: the first character must be a whole one */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, enc));
        return RESULT_OK(LONG2FIX((korb_sword_t)cp));
    }
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && !korb_str_bytes_ascii(v)) {
        const char *const nm = korb_enc_name_of(c->vm, enc);
        if (!strcasecmp(nm, "UTF-16") || !strcasecmp(nm, "UTF-32")) return RESULT_OK(LONG2FIX(d[0]));   /* a dummy: bytes are characters */
        return korb_str_enc_notimpl(c, slots, v);
    }
    if (UNLIKELY(enc == KORB_ENC_USASCII && d[0] >= 0x80)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in US-ASCII");
    if (KORB_ENC_SB(c->vm, enc)) return RESULT_OK(LONG2FIX(d[0]));   /* single-byte: the first byte */
    if (UNLIKELY(enc == KORB_ENC_UTF8 && korb_utf8_seq_len(d, 0, s->len) == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in UTF-8");
    unsigned char c0 = d[0]; uint32_t cp, n;
    if (c0 < 0x80)             { cp = c0;        n = 1; }
    else if ((c0 & 0xE0) == 0xC0) { cp = c0 & 0x1F; n = 2; }
    else if ((c0 & 0xF0) == 0xE0) { cp = c0 & 0x0F; n = 3; }
    else if ((c0 & 0xF8) == 0xF0) { cp = c0 & 0x07; n = 4; }
    else                       { cp = c0;        n = 1; }   /* invalid lead → raw byte */
    for (uint32_t k = 1; k < n && k < s->len; k++) cp = (cp << 6) | (d[k] & 0x3F);
    return RESULT_OK(LONG2FIX((korb_sword_t)cp));
}
static RESULT korb_m_str_rindex(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0))) {       /* rindex(regexp[, stop_char]) */
        long stop = 0; bool have_stop = false;
        if (KORB_SLICE_LEN(a) >= 2) {                 /* an explicit nil offset is a TypeError, not "absent" */
            korb_sword_t st;
            if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 1), &st))) {
                korb_value ov = KORB_SLICE_GET(a, 1); RESULT cr = korb_coerce_to_int(c, slots, &ov);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(ov, &st)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
            }
            stop = (long)st; have_stop = true;
        }
        return korb_re_str_rindex(c, slots, self, KORB_SLICE_GET(a, 0), stop, false, have_stop);
    }
    korb_value sv = KORB_SLICE_GET(a, 0);
    /* the position arg (2-arg form) is validated BEFORE the pattern: an out-of-
     * range stop returns nil even for a non-String pattern (CRuby order). */
    bool have_stop = false; int32_t stopb = 0;
    if (KORB_SLICE_LEN(a) >= 2) {
        korb_sword_t stop;
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 1), &stop))) {   /* coerce start via #to_int */
            korb_value sv = KORB_SLICE_GET(a, 1);
            RESULT cr = korb_coerce_to_int(c, slots, &sv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(sv, &stop)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
        }
        const uint32_t ncp = korb_str_bchars(c, KORB_REF_GET(self), VAL2STR(KORB_REF_GET(self))->len);
        if (stop < 0) stop += ncp;
        if (stop < 0) return RESULT_OK(KORB_NIL);
        stopb = (int32_t)korb_str_cbyte(c, KORB_REF_GET(self), stop);   /* byte offset survives a later GC move */
        have_stop = true;
        sv = KORB_SLICE_GET(a, 0);                     /* re-read: the #to_int above ran Ruby */
    }
    if (UNLIKELY(!KORB_STRING_P(sv))) {               /* StringValue: #to_str, else TypeError (never #to_int) */
        slots[0] = sv;
        const RESULT cr = korb_coerce_to_str(c, slots, &slots[0]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, slots[0]));
        sv = slots[0];
    }
    { uint32_t ce;                                    /* incompatible encodings: CompatibilityError, not a miss */
      if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sv, &ce)))
          return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sv)); }
    slots[0] = sv;
    if (UNLIKELY(!korb_str_ascii_only_p(c->vm, sv)) && korb_str_broken_sep_p(c, slots + 1, sv)) return RESULT_OK(KORB_NIL);   /* a broken needle (CRuby) */
    sv = slots[0];
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *n = VAL2STR(sv);
    if (n->len > s->len) return RESULT_OK(KORB_NIL);
    int32_t hi = (int32_t)(s->len - n->len);          /* last byte where a match can begin */
    if (have_stop && stopb < hi) hi = stopb;
    for (int32_t i = hi; i >= 0; i--)
        if (memcmp(korb_str_ptr(s) + i, korb_str_ptr(n), n->len) == 0 &&
            korb_str_char_head_p(c->vm, KORB_REF_GET(self), (uint32_t)i))   /* not from inside a character */
            return RESULT_OK(LONG2FIX(korb_str_bchars(c, KORB_REF_GET(self), (uint32_t)i)));
    return RESULT_OK(KORB_NIL);
}
/* String#dump — like #inspect but ASCII-only: multibyte chars become \uHHHH /
 * \u{...}, raw high bytes \xHH, `#` is escaped before {,$,@.  Non-ASCII-
 * compatible encodings (UTF-16/32) dump as bytes + .force_encoding("NAME"). */
static RESULT korb_m_str_dump(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    const char *fe_suffix = NULL;                       /* .force_encoding("NAME") for non-ASCII-compat */
    bool bytes_only = (enc == KORB_ENC_BINARY);
    char fe_name[64];
    if (enc >= KORB_ENC_OTHER_MIN) {
        /* CRuby appends .force_encoding for any non-ASCII-compatible encoding.
         * The header registry keeps the name as first written ("utf-16be"), so
         * ask the Encoding object for the canonical spelling. */
        if (!korb_enc_ascii_compat_idx(c->vm, enc)) {
            fe_suffix = korb_enc_name_of(c->vm, enc);
            slots[0] = KORB_REF_GET(self);
            RESULT er = korb_send(c, slots + 1, korb_intern_lit(c->vm, "encoding", 8), 0, 0);
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
            slots[0] = er.value;
            RESULT nr = korb_send(c, slots + 1, korb_intern_lit(c->vm, "name", 4), 0, 0);
            if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
            if (KORB_STRING_P(nr.value)) {
                uint32_t l = VAL2STR(nr.value)->len;
                if (l >= sizeof fe_name) l = sizeof fe_name - 1;
                memcpy(fe_name, korb_str_ptr(VAL2STR(nr.value)), l);
                fe_name[l] = '\0';
                fe_suffix = fe_name;
            }
        }
        bytes_only = true;                               /* single/multi-byte "other": dump raw bytes as \xHH */
    }
    const KorbString *const s0 = VAL2STR(KORB_REF_GET(self));
    size_t cap = (size_t)s0->len * 6 + 64, olen = 0;
    char *out = malloc(cap);
    if (!out) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
    #define DUMP_PUT(...) do { if (olen + 16 > cap) { cap *= 2; char *nb = realloc(out, cap); if (!nb) { free(out); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); } out = nb; } olen += (size_t)snprintf(out + olen, cap - olen, __VA_ARGS__); } while (0)
    /* two bytes without snprintf: nearly every character of a dump is plain */
    #define DUMP_2(a_, b_) do { if (olen + 16 > cap) DUMP_PUT("%c%c", (a_), (b_)); else { out[olen++] = (char)(a_); out[olen++] = (char)(b_); } } while (0)
    DUMP_PUT("\"");
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s0);
    const uint32_t n = s0->len;
    for (uint32_t i = 0; i < n; ) {
        const unsigned char b = p[i];
        if (b == '"' || b == '\\') { DUMP_2('\\', b); i++; continue; }
        if (b == '#' && i + 1 < n && (p[i+1] == '{' || p[i+1] == '$' || p[i+1] == '@')) { DUMP_2('\\', '#'); i++; continue; }
        switch (b) {
            case '\n': DUMP_2('\\', 'n'); i++; continue;   case '\t': DUMP_2('\\', 't'); i++; continue;
            case '\r': DUMP_2('\\', 'r'); i++; continue;   case 7:    DUMP_2('\\', 'a'); i++; continue;
            case 8:    DUMP_2('\\', 'b'); i++; continue;   case 11:   DUMP_2('\\', 'v'); i++; continue;
            case 12:   DUMP_2('\\', 'f'); i++; continue;   case 27:   DUMP_2('\\', 'e'); i++; continue;
        }
        if (b < 0x20 || b == 0x7F) { DUMP_PUT("\\x%02X", b); i++; continue; }
        if (b < 0x80) {
            if (olen + 16 > cap) DUMP_PUT("%c", b); else out[olen++] = (char)b;
            i++; continue;
        }
        if (!bytes_only && enc == KORB_ENC_UTF8) {       /* multibyte char → \uHHHH / \u{...} */
            const uint32_t l = korb_utf8_seq_len(p, i, n);
            if (l >= 2) {
                uint32_t cp = (uint32_t)(b & (0x7F >> l));
                for (uint32_t k = 1; k < l; k++) cp = (cp << 6) | (p[i + k] & 0x3F);
                if (cp > 0xFFFF) DUMP_PUT("\\u{%X}", cp); else DUMP_PUT("\\u%04X", cp);
                i += l; continue;
            }
        }
        DUMP_PUT("\\x%02X", b); i++;                     /* raw / invalid high byte */
    }
    DUMP_PUT("\"");
    if (fe_suffix) DUMP_PUT(".dup.force_encoding(\"%s\")", fe_suffix);   /* Ruby 4.1: .dup keeps it unfrozen */
    #undef DUMP_2
    #undef DUMP_PUT
    RESULT r = korb_str_new(c, slots, out, (uint32_t)olen);
    free(out);
    /* the dump keeps self's encoding, except that a non-ASCII-compatible one is
     * fully escaped and so comes back as ASCII-8BIT (measured on CRuby master) */
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, fe_suffix ? KORB_ENC_BINARY : enc);
    return r;
}
/* Plausible-encoding-name check for undump's .force_encoding suffix.  dump only
 * emits real registry names, which all fall in these families. */
static bool korb_enc_known_name_p(const char *n) {
    static const char *const exact[] = { "UTF-8", "UTF8", "US-ASCII", "ASCII", "ASCII-8BIT", "BINARY",
        "Shift_JIS", "SJIS", "TIS-620", "KOI8-R", "KOI8-U", "GBK", "GB2312", "GB18030", "ANSI_X3.4-1968", NULL };
    static const char *const pref[] = { "UTF-16", "UTF-32", "UTF8-", "ISO-8859-", "ISO-2022-", "Windows-",
        "windows-", "CP", "IBM", "mac", "EUC-", "eucJP", "Big5", "stateless-ISO-2022-JP", "Emacs-Mule", NULL };
    for (uint32_t i = 0; exact[i]; i++) if (strcasecmp(n, exact[i]) == 0) return true;
    for (uint32_t i = 0; pref[i]; i++) if (strncasecmp(n, pref[i], strlen(pref[i])) == 0) return true;
    return false;
}
/* String#undump — inverse of #dump: parse a "..."-wrapped, escaped literal back
 * to the original bytes.  Optional `.force_encoding("NAME")` suffix sets the
 * result encoding; otherwise the result keeps self's encoding. */
static RESULT korb_m_str_undump(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (enc >= KORB_ENC_OTHER_MIN) {                            /* a non-ASCII-compatible self cannot be undumped */
        const char *const en = korb_enc_name_of(c->vm, enc);
        if (!korb_enc_ascii_compat(c->vm, enc)) {
            char msg[96];
            snprintf(msg, sizeof msg, "ASCII incompatible encoding: %s", en);
            return korb_raise_enc_compat_msg(c, slots, msg);
        }
    }
    #define UNDUMP_FAIL(...) do { free(out); return korb_raise(c, slots, KORB_E_RUNTIME, 0, __VA_ARGS__); } while (0)
    unsigned char *out = malloc(s->len ? s->len : 1);
    if (!out) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
    if (s->len < 2 || korb_str_ptr(s)[0] != '"')
        UNDUMP_FAIL("invalid dumped string; not wrapped with '\"' nor '\"...\".force_encoding(\"...\")' form");
    uint32_t olen = 0, i = 1; bool closed = false, seen_u = false, seen_bin = false;   /* \u / a non-ASCII \x seen */
    #define KORB_HEXV(x) ((x) >= '0' && (x) <= '9' ? (x) - '0' : (x) >= 'A' && (x) <= 'F' ? (x) - 'A' + 10 : (x) >= 'a' && (x) <= 'f' ? (x) - 'a' + 10 : -1)
    while (i < s->len) {
        const int ch = (unsigned char)korb_str_ptr(s)[i];
        if (ch == '"') { closed = true; i++; break; }
        if (ch == 0)     UNDUMP_FAIL("string contains null byte");
        if (ch >= 0x80)  UNDUMP_FAIL("non-ASCII character detected");
        if (ch != '\\') { out[olen++] = (unsigned char)ch; i++; continue; }
        if (++i >= s->len) UNDUMP_FAIL("invalid escape");        /* trailing backslash */
        const int e = (unsigned char)korb_str_ptr(s)[i++];
        switch (e) {
            case 'n': out[olen++] = '\n'; break;   case 't': out[olen++] = '\t'; break;
            case 'r': out[olen++] = '\r'; break;   case 'a': out[olen++] = 7;    break;
            case 'b': out[olen++] = 8;    break;   case 'v': out[olen++] = 11;   break;
            case 'f': out[olen++] = 12;   break;   case 'e': out[olen++] = 27;   break;
            case '"': out[olen++] = '"';  break;   case '\\': out[olen++] = '\\'; break;
            case '#': out[olen++] = '#';  break;
            case 'x': {                            /* \xHH: exactly two hex digits */
                const int hi = i < s->len ? KORB_HEXV((unsigned char)korb_str_ptr(s)[i]) : -1;
                const int lo = i + 1 < s->len ? KORB_HEXV((unsigned char)korb_str_ptr(s)[i + 1]) : -1;
                if (hi < 0 || lo < 0) UNDUMP_FAIL("invalid hex escape");
                i += 2;
                const int v = hi * 16 + lo;
                if (v >= 0x80) { if (seen_u) UNDUMP_FAIL("hex escape and Unicode escape are mixed"); seen_bin = true; }
                out[olen++] = (unsigned char)v; break;
            }
            case 'u': {                            /* \uHHHH or \u{H.. H..} (blank-separated) → UTF-8; the result is UTF-8 */
                if (seen_bin) UNDUMP_FAIL("hex escape and Unicode escape are mixed");
                seen_u = true;
                if (i >= s->len) UNDUMP_FAIL("invalid Unicode escape");
                const bool brace = korb_str_ptr(s)[i] == '{';
                if (brace) i++;
                for (;;) {
                    if (brace) {
                        if (i >= s->len) UNDUMP_FAIL("unterminated Unicode escape");
                        const char bc = korb_str_ptr(s)[i];
                        if (bc == '}') { i++; break; }
                        if (bc == ' ' || bc == '\t' || bc == '\n' || bc == '\v' || bc == '\f' || bc == '\r') { i++; continue; }
                    }
                    uint32_t cp = 0; int nd = 0;
                    while (i < s->len && nd < (brace ? 7 : 4)) {
                        const int hv = KORB_HEXV((unsigned char)korb_str_ptr(s)[i]);
                        if (hv < 0) break;
                        cp = cp * 16 + (uint32_t)hv; i++; nd++;
                    }
                    if (brace ? (nd == 0 || nd > 6) : nd != 4) UNDUMP_FAIL("invalid Unicode escape");
                    if (cp > 0x10FFFF) UNDUMP_FAIL("invalid Unicode codepoint (too large)");
                    if (cp >= 0xD800 && cp <= 0xDFFF) UNDUMP_FAIL("invalid Unicode codepoint");
                    if (cp < 0x80) out[olen++] = (unsigned char)cp;
                    else if (cp < 0x800) { out[olen++] = (unsigned char)(0xC0 | (cp >> 6)); out[olen++] = (unsigned char)(0x80 | (cp & 0x3F)); }
                    else if (cp < 0x10000) { out[olen++] = (unsigned char)(0xE0 | (cp >> 12)); out[olen++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F)); out[olen++] = (unsigned char)(0x80 | (cp & 0x3F)); }
                    else { out[olen++] = (unsigned char)(0xF0 | (cp >> 18)); out[olen++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F)); out[olen++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F)); out[olen++] = (unsigned char)(0x80 | (cp & 0x3F)); }
                    if (!brace) break;
                }
                break;
            }
            default: out[olen++] = '\\'; out[olen++] = (unsigned char)e; break;   /* not one #dump makes (\s, \0, \c): kept as written (CRuby) */
        }
    }
    #undef KORB_HEXV
    if (!closed) UNDUMP_FAIL("unterminated dumped string");
    if (seen_u) enc = KORB_ENC_UTF8;
    if (i < s->len) {                                           /* only a `.force_encoding("NAME")` suffix may follow */
        static const char pre[] = ".force_encoding(\"";
        if (s->len - i > 4 && memcmp(korb_str_ptr(s) + i, ".dup", 4) == 0) i += 4;   /* 4.1 dumps `.dup.force_encoding` */
        const char *const rest = korb_str_ptr(s) + i;
        const uint32_t rlen = s->len - i;
        if (rlen <= sizeof pre - 1 || strncmp(rest, pre, sizeof pre - 1) != 0)   /* the form first, as CRuby */
            UNDUMP_FAIL("invalid dumped string; not wrapped with '\"' nor '\"...\".force_encoding(\"...\")' form");
        if (seen_u) UNDUMP_FAIL("dumped string contained Unicode escape but used force_encoding");
        if (rlen < sizeof pre - 1 + 2 || rest[rlen - 2] != '"' || rest[rlen - 1] != ')')
            UNDUMP_FAIL("invalid dumped string; not wrapped with '\"' nor '\"...\".force_encoding(\"...\")' form");
        char ename[64];
        const uint32_t elen = rlen - (uint32_t)(sizeof pre - 1) - 2;
        if (elen == 0) UNDUMP_FAIL("dumped string has unknown encoding name");
        if (elen >= sizeof ename)
            UNDUMP_FAIL("invalid dumped string; not wrapped with '\"' nor '\"...\".force_encoding(\"...\")' form");
        memcpy(ename, rest + sizeof pre - 1, elen); ename[elen] = '\0';
        if (!korb_enc_known_name_p(ename)) UNDUMP_FAIL("dumped string has unknown encoding name");
        enc = korb_enc_index_pub(c->vm, ename);
    }
    KorbString *r = korb_str_alloc(c, slots, olen);   /* may move; out is libc-stable */
    memcpy(korb_str_ptr_w(r), out, olen); free(out);
    korb_str_ptr_w(r)[olen] = '\0'; korb_str_set_len(r, olen);
    KORB_STR_ENC_SET((korb_value)r, enc);
    return RESULT_OK((korb_value)r);
    #undef UNDUMP_FAIL
}
static RESULT korb_m_str_swapcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    RESULT oo = korb_str_case_opts(c, slots, a, 3); if (UNLIKELY(oo.state != KORB_NORMAL)) return oo;
    return korb_str_transform(c, slots, self, 3, (int)FIX2LONG(oo.value));
}
/* n pad characters, whole characters of pb cycled from its start (each side starts over): their bytes, and writing them */
static size_t korb_str_pad_bytes(const CTX *c, const uint32_t penc, const char *const pb, const uint32_t pl, const uint32_t n) {
    if (pl == 1) return n;
    size_t b = 0; uint32_t po = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t cl = korb_str_char_bytes(c->vm, penc, (const unsigned char *)pb, po, pl);
        b += cl; po += cl; if (po >= pl) po = 0;
    }
    return b;
}
static char *korb_str_pad_fill(const CTX *c, const uint32_t penc, const char *const restrict pb, const uint32_t pl, const uint32_t n, char *restrict out) {
    if (pl == 1) { memset(out, pb[0], n); return out + n; }
    uint32_t po = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t cl = korb_str_char_bytes(c->vm, penc, (const unsigned char *)pb, po, pl);
        memcpy(out, pb + po, cl); out += cl; po += cl; if (po >= pl) po = 0;
    }
    return out;
}
/* ljust(0)/rjust(1)/center(2) — the result's length first, then one String written in place (as rb_str_justify: an
 * open_memstream per call faulted in a fresh page each time, railsbench's Base64.urlsafe_decode64) */
static RESULT korb_str_pad(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int mode) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", (unsigned)KORB_SLICE_LEN(a));
    korb_value wv = KORB_SLICE_GET(a, 0);
    { RESULT cr = korb_coerce_to_int(c, slots, &wv); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }   /* width #to_int */
    korb_sword_t width;
    if (UNLIKELY(!korb_to_index(wv, &width))) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 0));
    korb_value padv = (KORB_SLICE_LEN(a) >= 2) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    if (KORB_SLICE_LEN(a) >= 2 && !KORB_STRING_P(padv)) {  /* padstr #to_str (an explicit nil is a TypeError, not the default) */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(padv) && korb_responds_to_coerce_p(c, slots, &padv, to_str)) {
            slots[0] = padv;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            padv = sr.value;
        }
        if (UNLIKELY(!KORB_STRING_P(padv)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 1)));
    }
    slots[0] = padv;                                      /* root pad across self alloc */
    uint32_t renc = KORB_STR_ENC(KORB_REF_GET(self));
    if (padv != KORB_NIL &&                               /* result carries the union of both encodings */
        UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), padv, &renc)))
        return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(padv));
    const KorbString *padstr = (padv != KORB_NIL) ? VAL2STR(padv) : NULL;
    if (padstr && padstr->len == 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "zero width padding");
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    const uint32_t ncp = korb_str_bchars(c, KORB_REF_GET(self), s->len);
    if (width <= (korb_sword_t)ncp) return korb_str_slice_new(c, slots, self, 0, s->len);
    const uint64_t total_pad = (uint64_t)width - ncp;
    if (UNLIKELY(total_pad > KORB_STR_CAPA_MAX)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "argument too big");
    const uint32_t left = mode == 1 ? (uint32_t)total_pad : mode == 2 ? (uint32_t)total_pad / 2 : 0;
    const uint32_t right = (uint32_t)total_pad - left;
    const char *pb = padstr ? korb_str_ptr(padstr) : " ";
    uint32_t pl = padstr ? padstr->len : 1;
    uint32_t penc = padstr ? KORB_STR_ENC(padv) : KORB_ENC_USASCII;
    char sp[4] = { ' ', 0, 0, 0 };
    if (!padstr) {                                        /* the default " " is written in self's encoding (UTF-16LE: 20 00) */
        bool be = false;
        const uint32_t unit = korb_enc_fixed_unit(c->vm, renc, &be);
        if (unit == 2 || unit == 4) {
            memset(sp, 0, sizeof sp);
            sp[be ? unit - 1 : 0] = ' ';
            pb = sp; pl = unit; penc = renc;
        }
    }
    const size_t lb = korb_str_pad_bytes(c, penc, pb, pl, left), rb = korb_str_pad_bytes(c, penc, pb, pl, right);
    if (UNLIKELY(lb + s->len + rb > KORB_STR_CAPA_MAX)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "argument too big");
    const uint32_t olen = (uint32_t)(lb + s->len + rb);
    KorbString *const r = korb_str_alloc(c, slots + 1, olen);   /* may move self and the pad (slots[0]) */
    s = VAL2STR(KORB_REF_GET(self));
    if (padstr) pb = korb_str_ptr(VAL2STR(slots[0]));
    char *p = korb_str_pad_fill(c, penc, pb, pl, left, korb_str_ptr_w(r));
    memcpy(p, korb_str_ptr(s), s->len);
    korb_str_pad_fill(c, penc, pb, pl, right, p + s->len);
    KORB_STR_ENC_SET((korb_value)r, renc);
    return RESULT_OK((korb_value)r);
}
static RESULT korb_m_str_ljust(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_str_pad(c, slots, self, a, 0); }
static RESULT korb_m_str_rjust(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_str_pad(c, slots, self, a, 1); }
static RESULT korb_m_str_center(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_pad(c, slots, self, a, 2); }

/* Enumerator Enumerable methods that aren't intrinsic to Enumerator: force the
 * (eager) value array and delegate to the Array version.  Here at the end of the
 * last builtin include so every korb_m_ary_* (array / range / array_int_ext /
 * array_ext) is in scope.  These all return fresh values (hash / array /
 * enumerator / index), never the receiver, so plain delegation is correct. */
#define ENUM_DELEGATE_BLK(name, aryfn)                                                       \
static RESULT korb_m_enum_##name(CTX *c, korb_value *slots, korb_ref self, korb_slice a,         \
                                 NODE *block, korb_value *def_env, korb_value *cself) {                 \
    RESULT av = korb_m_enum_to_a(c, slots, self, a);                                          \
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;                                         \
    slots[0] = av.value;                                                                      \
    return aryfn(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);            \
}
#define ENUM_DELEGATE_BLK_L(name, aryfn)   /* …but a lambda goes to Enumerable's */ \
ENUM_DELEGATE_BLK(name##_ary, aryfn) \
static RESULT korb_m_enum_##name(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { \
    if (korb_enum_lambda_via_p(SELF_ENUM, block, def_env, cself)) return korb_range_via_enum(c, slots, self, #name, a, block, def_env, cself); \
    return korb_m_enum_##name##_ary(c, slots, self, a, block, def_env, cself); \
}
ENUM_DELEGATE_BLK_L(group_by,  korb_m_ary_group_by)
ENUM_DELEGATE_BLK_L(partition, korb_m_ary_partition)
#undef ENUM_DELEGATE_BLK_L
ENUM_DELEGATE_BLK(minmax,      korb_m_ary_minmax)
static RESULT korb_m_ary_zip_en(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    return korb_m_ary_zip_core(c, slots, self, a, block, def_env, cself, true);
}
ENUM_DELEGATE_BLK(zip,         korb_m_ary_zip_en)
#undef ENUM_DELEGATE_BLK
static RESULT korb_m_enum_find_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                                     NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK_OPT1(c, slots, KORB_SLICE_LEN(a));   /* Enumerable#find_index says "expected 1" */
    if (KORB_SLICE_LEN(a) == 0 && korb_enum_lambda_via_p(SELF_ENUM, block, def_env, cself)) return korb_range_via_enum(c, slots, self, "find_index", a, block, def_env, cself);
    RESULT av = korb_m_enum_to_a(c, slots, self, a);
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    if (block != NULL && KORB_SLICE_LEN(a) == 0 && UNLIKELY(korb_enum_has_multi(slots[0]))) {   /* a multi-value yield: the block gets the values spread */
        for (uint32_t i = 0; i < VAL2ARY(slots[0])->len; i++) {
            const RESULT r = korb_enum_yield_el(c, slots + 1, block, def_env, cself, korb_ary_ptr(VAL2ARY(slots[0]))[i]);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (KORB_TRUTHY(r.value)) return RESULT_OK(LONG2FIX(i));
        }
        return RESULT_OK(KORB_NIL);
    }
    return korb_m_ary_find_index(c, slots + 1, KORB_REF_AT(&slots[0]), a, block, def_env, cself);
}
static RESULT korb_m_enum_tally(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    RESULT av = korb_m_enum_to_a(c, slots, self, a);
    if (UNLIKELY(av.state != KORB_NORMAL)) return av;
    slots[0] = av.value;
    return korb_m_ary_tally(c, slots + 1, KORB_REF_AT(&slots[0]), a);
}

static void
