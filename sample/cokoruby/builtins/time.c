/* koruby — time.c: a Time class backed by a double epoch (seconds since
 * 1970).  #included into korb_runtime.c's TU.  Covers the common surface: Time.now
 * / at / utc / gm / local / mktime / new, component accessors, arithmetic,
 * comparison, strftime, to_s. Leap seconds are ignored (POSIX time_t semantics). */
#include <time.h>

/* @__t holds Float epoch seconds, wrapped in an Array when @__subns is present. */
static bool korb_time_rb_respond_to(CTX *c, korb_value *const vp, const uint32_t mid);   /* fwd */
static uint32_t korb_time_iv(struct korb_vm *vm, int k) {
    static const char *const nm[3] = { "@__t", "@__ns", "@__subns" };
    if (UNLIKELY(vm->time_iv[k] == 0)) vm->time_iv[k] = korb_intern(vm, nm[k], (uint32_t)strlen(nm[k]));
    return vm->time_iv[k];
}
static korb_value korb_time_t_sym(struct korb_vm *vm) { return ID2SYM(korb_time_iv(vm, 0)); }
static korb_value korb_time_utc_sym(struct korb_vm *vm) { return ID2SYM(korb_intern_lit(vm, "@__utc", 6)); }
static korb_value korb_time_off_sym(struct korb_vm *vm) { return ID2SYM(korb_intern_lit(vm, "@__off", 6)); }

/* If this Time was built with an explicit numeric utc_offset, its value (seconds);
 * false for a plain local/UTC time. */
static bool korb_time_off_val(const korb_value v, korb_sword_t *out) {
    if (FIXNUM_P(v)) { *out = FIX2LONG(v); return true; }
    if (KORB_RATIONAL_P(v)) { *out = FIX2LONG(VAL2RAT(v)->num) / FIX2LONG(VAL2RAT(v)->den); return true; }   /* a fractional one, truncated */
    return false;
}
static bool korb_time_fixed_off(CTX *c, korb_value t, korb_sword_t *out) {
    return korb_time_off_val(korb_ivar_get(c, t, korb_time_off_sym(c->vm)), out);
}
/* Parse a utc_offset argument → seconds: Integer/Float, "±HH[:MM[:SS]]" (colons
 * optional), "UTC"/"Z". Returns false if not parseable here.  *utcish reports
 * the forms CRuby treats as UTC itself rather than as a zero offset — "UTC",
 * "Z" and "-00:00" (but not "+00:00", and not a numeric 0). */
static bool korb_parse_tz_offset(korb_value v, korb_sword_t *out, bool *utcish) {
    if (utcish) *utcish = false;
    if (FIXNUM_P(v))     { *out = FIX2LONG(v);                 return true; }
    if (KORB_FLOAT_P(v)) { *out = (korb_sword_t)korb_float_val(v); return true; }
    if (KORB_BIGNUM_P(v)) {                                /* far past +-86400: the caller's range check raises "utc_offset out of range" */
        korb_mp_t z; korb_to_mpz(v, z);
        *out = korb_mp_sgn(z) < 0 ? -86400 : 86400;
        korb_mp_clear(z);
        return true;
    }
    if (KORB_STRING_P(v)) {
        const KorbString *const s = VAL2STR(v);
        const char *const p = korb_str_ptr(s); const uint32_t n = s->len;
        if ((n == 1 && p[0] == 'Z') || (n == 3 && !strncasecmp(p, "UTC", 3))) { *out = 0; if (utcish) *utcish = true; return true; }
        if (n == 1) {   /* military zone letters: A..I = +1..+9, K..M = +10..+12,
                         * N..Y = -1..-12 (J is deliberately unassigned) */
            const char z = p[0];
            if (z >= 'A' && z <= 'I') { *out = (korb_sword_t)(z - 'A' + 1) * 3600; return true; }
            if (z >= 'K' && z <= 'M') { *out = (korb_sword_t)(z - 'K' + 10) * 3600; return true; }
            if (z >= 'N' && z <= 'Y') { *out = -(korb_sword_t)(z - 'N' + 1) * 3600; return true; }
            return false;
        }
        if (n >= 3 && (p[0] == '+' || p[0] == '-')) {
            const int sign = (p[0] == '-') ? -1 : 1;
            int hh = 0, mm = 0, ss = 0; uint32_t i = 1;
            if (i + 2 > n || !isdigit((unsigned char)p[i]) || !isdigit((unsigned char)p[i+1])) return false;
            hh = (p[i]-'0')*10 + (p[i+1]-'0'); i += 2;
            const bool colons = (i < n && p[i] == ':');   /* ±HH:MM[:SS] or ±HHMM[SS], not mixed */
            int *const fld[2] = { &mm, &ss };
            for (int f = 0; f < 2 && i < n; f++) {
                if (colons) { if (p[i] != ':') return false; i++; }
                if (i + 2 > n || !isdigit((unsigned char)p[i]) || !isdigit((unsigned char)p[i+1])) return false;
                *fld[f] = (p[i]-'0')*10 + (p[i+1]-'0'); i += 2;
            }
            if (i != n) return false;                  /* trailing junk */
            if (mm > 59 || ss > 59) return false;      /* "+02:60" is not an offset */
            *out = sign * (hh * 3600 + mm * 60 + ss);
            if (utcish && sign < 0 && *out == 0) *utcish = true;   /* "-00:00" means UTC, "+00:00" does not */
            return true;
        }
    }
    return false;
}

/* ASCII-compatible = one byte per ASCII character.  Only the UTF-16/32, UTF-7
 * and the stateful ISO-2022 / CP502xx families are not. */
static bool korb_str_ascii_compat(const struct korb_vm *vm, korb_value sv) {
    const uint32_t idx = KORB_STR_ENC(sv);
    if (idx < KORB_ENC_OTHER_MIN || idx >= KORB_STR_ENC_MAX || vm->str_enc_names[idx] == 0) return true;
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[idx]);
    return !(strncasecmp(nm, "UTF-16", 6) == 0 || strncasecmp(nm, "UTF-32", 6) == 0 ||
             strcasecmp(nm, "UTF-7") == 0 || strncasecmp(nm, "ISO-2022", 8) == 0 ||
             strncasecmp(nm, "CP502", 5) == 0);
}

/* CRuby's utc_offset ArgumentError, which quotes the offending value. */
static RESULT korb_raise_bad_utc_offset(CTX *c, korb_value v) {
    char *ib = NULL; size_t il = 0;
    FILE *ms = open_memstream(&ib, &il);
    if (ms) { korb_fprint_to_s(c, ms, v); fclose(ms); }
    RESULT r = korb_raise(c, KORB_E_ARGUMENT, 0,
                          "\"+HH:MM\", \"-HH:MM\", \"UTC\" or \"A\"..\"I\",\"K\"..\"Z\" expected for utc_offset: %s",
                          ib ? ib : "");
    free(ib);
    return r;
}

/* @__tz: the timezone object a Time was built with (CRuby's timezone protocol),
 * kept so #zone can hand it back.  @__off still holds the offset it resolved to,
 * so every renderer keeps working off the numeric offset alone. */
static korb_value korb_time_tz_sym(struct korb_vm *vm) { return ID2SYM(korb_intern_lit(vm, "@__tz", 5)); }

static RESULT korb_time_make(CTX *c, korb_value cls, double epoch, bool utc);
static bool korb_obj_is_numeric(CTX *c, korb_value v);

static RESULT korb_m_time_to_r(CTX *c, korb_value self, korb_slice a);
static __int128 korb_time_sec128(CTX *c, korb_value t);
static bool korb_int_to_i128(korb_value v, __int128 *const out);
static long korb_time_nsec_of(CTX *c, korb_value t);
static korb_value korb_time_subns_sym(struct korb_vm *vm);
static korb_value korb_time_offx_sym(struct korb_vm *vm);
static RESULT korb_time_set_wide(CTX *c, korb_value t, __int128 sec);
/* COKORUBY-LEGACY(m3): slots-as-data:KORB_SLICE_MAKE;left:_SLICE_MAKE(slots, 0))), | at_arith(c, slots[to_utc ? 2  */


static RESULT
korb_tz_exact_offset(CTX *c, korb_value reply, const korb_value offset,
                     const __int128 base, const bool to_utc, korb_sword_t *const off)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = offset;
    slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_m_time_to_r(c, reply, KORB_SLICE_MAKE(slots, 0))));
    if (slots[0] != KORB_NIL)
        slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_rat_arith(c, slots[1], slots[0], 0)));
    slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_int_from_i128(c, base)));
    slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 3), korb_rat_arith(c, slots[to_utc ? 2 : 1], slots[to_utc ? 1 : 2], 1)));
    const korb_ref exact = KORB_REF_AT(&slots[1]);
    if (korb_rat_cmp(KORB_REF_GET(exact), LONG2FIX(-86400)) <= 0 ||
        korb_rat_cmp(KORB_REF_GET(exact), LONG2FIX(86400)) >= 0)
        return (KORB_PUBLISH(c, slots + 3), korb_raise(c, KORB_E_ARGUMENT, 0, "utc_offset out of range"));
    const korb_slice empty = KORB_SLICE_MAKE(slots, 0);
    const korb_value whole = UNWRAP(to_utc ? (KORB_PUBLISH(c, slots + 3), korb_m_rat_ceil(c, KORB_REF_GET(exact), empty))
                                         : (KORB_PUBLISH(c, slots + 3), korb_m_rat_floor(c, KORB_REF_GET(exact), empty)));
    *off = FIX2LONG(whole);
    return RESULT_OK(VAL2RAT(KORB_REF_GET(exact))->den == LONG2FIX(1) ? KORB_NIL : KORB_REF_GET(exact));
}

/* Return the exact offset only when the wall-clock shift is fractional. */
static RESULT
korb_tz_convert(CTX *c, const korb_value zone, const __int128 base,
                const bool to_utc, korb_sword_t *const off, bool *const handled)
{
    korb_value sv[2];
    *handled = false;
    if (!KORB_OBJECT_P(zone)) return RESULT_OK(KORB_NIL);
    const uint32_t mid = korb_intern(c->vm, to_utc ? "local_to_utc" : "utc_to_local", 12);
    if (!korb_responds_to(c, zone, mid)) return RESULT_OK(KORB_NIL);
    sv[0] = zone;
    sv[1] = UNWRAP(korb_time_make(c, korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4)),
                                     (double)base, true));
    CHECK(korb_time_set_wide(c, sv[1], base));
    sv[0] = UNWRAP(korb_send(c, sv[0], mid, 0, 1, &sv[1]));
    const korb_value reply = sv[0];
    __int128 got;
    if (KORB_OBJECT_P(reply) && korb_ivar_get(c, reply, korb_time_t_sym(c->vm)) != KORB_NIL) {
        korb_sword_t foff = 0;
        const korb_value ox = to_utc ? KORB_NIL : korb_ivar_get(c, reply, korb_time_offx_sym(c->vm));
        if (!to_utc) korb_time_fixed_off(c, reply, &foff);
        if (ox != KORB_NIL || korb_time_nsec_of(c, reply) != 0 ||
            KORB_RATIONAL_P(korb_ivar_get(c, reply, korb_time_subns_sym(c->vm)))) {
            *handled = true;
            return korb_tz_exact_offset(c, sv[0],
                                        ox != KORB_NIL ? ox : LONG2FIX(foff), base, to_utc, off);
        }
        got = korb_time_sec128(c, reply) + foff;
    } else {
        const uint32_t to_i = korb_intern_lit(c->vm, "to_i", 4);
        if (!to_utc && !korb_responds_to(c, reply, to_i))
            CHECK(korb_send(c, sv[0], korb_intern_lit(c->vm, "year", 4), 0, 0, NULL));
        const korb_value integer = UNWRAP(korb_send(c, sv[0], to_i, 0, 0, NULL));
        if (!korb_int_to_i128(integer, &got))
            return korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number", korb_coerce_name(c, sv[0]));
    }
    const __int128 delta = to_utc ? base - got : got - base;
    if (delta <= -86400 || delta >= 86400)
        return korb_raise(c, KORB_E_ARGUMENT, 0, "utc_offset out of range");
    *off = (korb_sword_t)delta;
    *handled = true;
    return RESULT_OK(KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* A Rational utc_offset: seconds truncated toward zero into *off, plus the exact
 * value in *offx when it is not whole (CRuby's #utc_offset hands back the
 * Rational itself).  *got reports whether it reduced to a usable offset. */
static RESULT
korb_tz_offset_of_rational(CTX *c, korb_value r, korb_sword_t *off, korb_value *offx, bool *got)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = r;
    const RESULT tr = korb_send_sp(c, slots + 1, korb_intern_lit(c->vm, "to_i", 4), 0, 0);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    *got = korb_parse_tz_offset(tr.value, off, NULL);
    double d = 0;
    if (*got && korb_num_to_d(r, &d) && d != (double)*off) *offx = r;
    return RESULT_OK(KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* Resolve a zone argument — Time.new's 7th positional, `in:`, getlocal's
 * argument — to a utc_offset in seconds.  Accepts the numeric/String forms
 * directly, then #to_int / #to_str / #to_r, then the timezone-object protocol
 * (`base`/`to_utc` are only used for that).
 *
 * The two object-valued results stay in the caller's slots so they survive the
 * allocation of the Time itself: on return slots[0] is the timezone object (nil
 * if the zone was a plain offset) and slots[1] the exact Numeric offset (nil
 * unless it is a fractional number of seconds).  The caller must therefore build
 * its Time from slots+2 and hand those two slots to korb_time_set_zone.
 * *utcish is set for the "UTC"/"Z"/"-00:00" forms, which mark the Time as UTC. */
static RESULT
korb_time_zone_arg(CTX *c, korb_value zv, korb_value recv, double base, bool to_utc, korb_sword_t *off, bool *utcish)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = KORB_NIL;                                   /* timezone object */
    slots[1] = KORB_NIL;                                   /* exact offset     */
    *utcish = false;
    if (KORB_STRING_P(zv) && memchr(korb_str_ptr(VAL2STR(zv)), '\0', VAL2STR(zv)->len))   /* StringValueCStr comes first (CRuby) */
        return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_ARGUMENT, 0, "string contains null byte"));
    if (KORB_STRING_P(zv) && !korb_str_ascii_compat(c->vm, zv))
        return (KORB_PUBLISH(c, slots + 2), korb_raise_bad_utc_offset(c, zv));   /* utc_offset_arg: a non-ASCII-compatible string is just an invalid offset (CRuby) */
    if (KORB_FLOAT_P(zv) && korb_float_val(zv) != trunc(korb_float_val(zv))) {   /* 7245.5: exact, as its Rational (CRuby) */
        slots[2] = zv;
        const RESULT fr = korb_send_sp(c, slots + 3, korb_intern_lit(c->vm, "to_r", 4), 0, 0);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        zv = fr.value;
    }
    if (korb_parse_tz_offset(zv, off, utcish)) goto range;
    /* a String offset has to match the format outright — no coercion (and in
     * particular not String#to_r, which happily turns "J" into 0).  A name that
     * is not an offset is handed to Time.find_timezone when the program defines
     * it (CRuby's timezone-name hook), else it is an error. */
    if (KORB_STRING_P(zv)) {
        const korb_value timec = KORB_CLASS_P(recv) ? recv : korb_class_obj_of(c, recv);
        const uint32_t ftz = korb_intern_lit(c->vm, "find_timezone", 13);
        slots[2] = zv;                                     /* parked for the message: the hook may GC */
        if (KORB_CLASS_P(timec) && korb_responds_to(c, timec, ftz)) {
            slots[3] = timec; slots[4] = zv;
            const RESULT tr = korb_send_sp(c, slots + 5, ftz, 0, 1);
            if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
            if (tr.value != KORB_NIL && tr.value != KORB_FALSE) {
                slots[3] = tr.value;                        /* the timezone object */
                bool handled = false;
                slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 4), korb_tz_convert(c, slots[3], (__int128)floor(base), to_utc, off, &handled)));
                if (handled) { slots[0] = slots[3]; return RESULT_OK(KORB_NIL); }
            }
        }
        return (KORB_PUBLISH(c, slots + 3), korb_raise_bad_utc_offset(c, slots[2]));
    }
    {
        slots[2] = zv;                                     /* park: every path below dispatches (a GC point) */
        const korb_ref zr = KORB_REF_AT(&slots[2]);
        static const struct { const char *nm; uint32_t len; } conv[] = { { "to_r", 4 }, { "to_int", 6 }, { "to_str", 6 } };
        bool got = false;
        if (KORB_RATIONAL_P(zv)) CHECK((KORB_PUBLISH(c, slots + 3), korb_tz_offset_of_rational(c, KORB_REF_GET(zr), off, &slots[1], &got)));
        for (size_t ci = 0; ci < sizeof conv / sizeof conv[0] && !got; ci++) {
            const uint32_t mid = korb_intern(c->vm, conv[ci].nm, conv[ci].len);
            /* CRuby's num_exact: #to_r wins, except on a String-ish object */
            if (conv[ci].len == 4 && korb_responds_to(c, KORB_REF_GET(zr), korb_intern_lit(c->vm, "to_str", 6))) continue;
            if (conv[ci].len == 4 && !korb_responds_to(c, KORB_REF_GET(zr), korb_intern_lit(c->vm, "to_int", 6))) continue;   /* num_exact: a #to_r without #to_int is no number (String, Time ...) */
            if (!korb_responds_to(c, KORB_REF_GET(zr), mid)) continue;
            slots[3] = KORB_REF_GET(zr);
            const RESULT ir = korb_send_sp(c, slots + 4, mid, 0, 0);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
            if (KORB_RATIONAL_P(ir.value)) {
                slots[3] = ir.value;
                CHECK((KORB_PUBLISH(c, slots + 4), korb_tz_offset_of_rational(c, slots[3], off, &slots[1], &got)));
            } else {
                got = korb_parse_tz_offset(ir.value, off, NULL);
            }
        }
        if (!got) {
            bool handled = false;
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 3), korb_tz_convert(c, KORB_REF_GET(zr), (__int128)floor(base), to_utc, off, &handled)));
            if (handled) { slots[0] = KORB_REF_GET(zr); return RESULT_OK(KORB_NIL); }
            return (KORB_PUBLISH(c, slots + 3), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number",
                              korb_coerce_name(c, KORB_REF_GET(zr))));
        }
    }
range:
    if (*off <= -86400 || *off >= 86400)
        return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_ARGUMENT, 0, "utc_offset out of range"));
    return RESULT_OK(KORB_NIL);
}

/* @__offx: the exact (non-whole-second) utc_offset, when there is one. */
static korb_value korb_time_offx_sym(struct korb_vm *vm) { return ID2SYM(korb_intern_lit(vm, "@__offx", 7)); }
/* COKORUBY-LEGACY(m3): cursor-io */


/* Stamp the resolved zone onto a freshly built Time.  Every argument is a rooted
 * slot: korb_ivar_set can grow the ivar table, i.e. it is a GC point. */
static RESULT korb_time_set_zone(CTX *c, korb_value t, korb_sword_t off, korb_value tzobj, korb_value offx)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value ox = offx;             /* a fractional offset is kept whole: korb_time_tm reads it with the same load */
    const bool xs = KORB_RATIONAL_P(ox) && tzobj == KORB_NIL &&
                    FIXNUM_P(VAL2RAT(ox)->num) && FIXNUM_P(VAL2RAT(ox)->den);
    CHECK((KORB_PUBLISH(c, slots), korb_ivar_set(c, t, korb_time_off_sym(c->vm), xs ? ox : LONG2FIX(off))));
    if (tzobj != KORB_NIL)
        CHECK((KORB_PUBLISH(c, slots), korb_ivar_set(c, t, korb_time_tz_sym(c->vm), tzobj)));
    if (offx != KORB_NIL)
        CHECK((KORB_PUBLISH(c, slots), korb_ivar_set(c, t, korb_time_offx_sym(c->vm), offx)));
    return RESULT_OK(t);
}

static __attribute__((noinline, cold)) double korb_time_epoch_nonfloat(const korb_value v) {
    if (KORB_ARRAY_P(v)) return korb_float_val(korb_ary_ptr(VAL2ARY(v))[0]);
    double d = 0;
    korb_num_to_d(v, &d);
    return d;
}
static double korb_time_epoch(CTX *c, korb_value t) {
    const korb_value v = korb_ivar_get(c, t, korb_time_t_sym(c->vm));
    return LIKELY(KORB_FLOAT_P(v)) ? korb_float_val(v) : korb_time_epoch_nonfloat(v);
}
static bool korb_time_is_utc(CTX *c, korb_value t) {
    return korb_ivar_get(c, t, korb_time_utc_sym(c->vm)) == KORB_TRUE;
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* Build a Time instance for `cls` (Time or a subclass) with the given epoch. */
static RESULT korb_time_make(CTX *c, korb_value cls, double epoch, bool utc) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_obj_new(c, cls)));               /* the Time object (rooted) */
    korb_ref tref = KORB_REF_AT(&slots[0]);
    slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_float_new(c, epoch)));       /* @__t (may GC; obj re-read via tref) */
    CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, KORB_REF_GET(tref), korb_time_t_sym(c->vm), slots[1])));
    CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, KORB_REF_GET(tref), korb_time_utc_sym(c->vm), utc ? KORB_TRUE : KORB_FALSE)));
    return RESULT_OK(KORB_REF_GET(tref));
}
/* @__ns: the exact nanosecond sub-second (0..999_999_999), set at construction
 * when it is known precisely — the double @__t epoch cannot hold sub-second
 * precision for present-day timestamps, so sub-second accessors read this. */
static korb_value korb_time_ns_sym(struct korb_vm *vm) { return ID2SYM(korb_time_iv(vm, 1)); }
static long korb_time_nsec_of(CTX *c, korb_value t) {
    const korb_value nv = korb_ivar_get(c, t, korb_time_ns_sym(c->vm));
    if (FIXNUM_P(nv)) return (long long)FIX2LONG(nv);
    const double e = korb_time_epoch(c, t);            /* fallback: reconstruct from the (lossy) epoch */
    long ns = (long)llround((e - floor(e)) * 1e9);     /* floor, not truncate: -1.5 is -2 + 0.5 */
    return ns < 0 ? 0 : ns > 999999999 ? 999999999 : ns;
}
static void korb_time_nsec_digits(char out[static 10], const long nsec) {
    const long rem = nsec % 1000000000L;
    snprintf(out, 10, "%09ld", rem < 0 ? rem + 1000000000L : rem);
}
/* Whole (floored) seconds, recovered exactly.  floor(@__t) is not enough: a
 * present-day X.999999999 has no room in the double and rounds to X+1, so take
 * the exact sub-second back out first. */
#define KORB_TIME_WIDE 9007199254740992.0           /* 2**53: whole seconds past it live in @__s */
static korb_value korb_time_wsec_sym(struct korb_vm *vm) { return ID2SYM(korb_intern_lit(vm, "@__s", 4)); }
#define KORB_TIME_I128_LIM ((__int128)1 << 126)
/* z as 128 bits; false past 2**126 (z is left as it was) */
static bool korb_mpz_to_i128(korb_mp_t z0, __int128 *const out) {
    korb_mp_t z, h; korb_mp_init_set(z, z0);
    const bool ok = korb_mp_sizeinbase(z, 2) <= 126;
    if (ok) {
        korb_mp_init(h); korb_mp_fdiv_q_2exp(h, z, 64);             /* floor: z = h * 2**64 + l, 0 <= l < 2**64 */
        const int64_t hi = (int64_t)korb_mp_get_si(h);
        korb_mp_mul_2exp(h, h, 64); korb_mp_sub(z, z, h);
        *out = (__int128)hi * ((__int128)1 << 64) + (__int128)(uint64_t)korb_mp_get_ui(z);
        korb_mp_clear(h);
    }
    korb_mp_clear(z);
    return ok;
}
/* an Integer as 128 bits; false for a non-Integer or one past 2**126 */
static bool korb_int_to_i128(const korb_value v, __int128 *const out) {
    if (FIXNUM_P(v)) { *out = FIX2LONG(v); return true; }
    if (!KORB_BIGNUM_P(v)) return false;
    korb_mp_t z; korb_to_mpz(v, z);
    const bool ok = korb_mpz_to_i128(z, out);
    korb_mp_clear(z);
    return ok;
}
/* Whole (floored) seconds, exact (clamped at 2**126).  floor(@__t) is not enough: a present-day X.999999999 has no
 * room in the double and rounds to X+1, so take the exact sub-second back out first. */
static __attribute__((noinline, cold)) __int128
korb_time_sec128_wide(CTX *c, const korb_value t, const double e) {
    __int128 s;
    if (korb_int_to_i128(korb_ivar_get(c, t, korb_time_wsec_sym(c->vm)), &s)) return s;
    return e < 0 ? -KORB_TIME_I128_LIM : KORB_TIME_I128_LIM;
}
static inline __int128 korb_time_sec128_ns(const double e, const long ns) {
    return (__int128)llround(e - (double)ns / 1e9);
}
static __int128 korb_time_sec128(CTX *c, korb_value t) {
    const double e = korb_time_epoch(c, t);
    if (UNLIKELY(fabs(e) >= KORB_TIME_WIDE)) return korb_time_sec128_wide(c, t, e);
    return korb_time_sec128_ns(e, korb_time_nsec_of(c, t));
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* a new Time's exact seconds when the double cannot hold them */
static RESULT korb_time_set_wide(CTX *c, korb_value t, const __int128 sec) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (LIKELY(sec > -(__int128)KORB_TIME_WIDE && sec < (__int128)KORB_TIME_WIDE - 1)) return RESULT_OK(KORB_NIL);
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_int_from_i128(c, sec)));
    return (KORB_PUBLISH(c, slots + 1), korb_ivar_set(c, t, korb_time_wsec_sym(c->vm), slots[0]));
}

/* ---- the calendar past libc's range ---------------------------------------
 * Where libc gives up (a year past int) an instant is moved by whole 400-year cycles into a window libc handles:
 * 2400.. after the epoch (the zone's current rule applies there), 1000.. before (LMT).  CRuby does the same. */
#define KORB_T_CYC   ((__int128)12622780800)             /* 400 Gregorian years in seconds */
#define KORB_T_W_FUT ((__int128)13569465600)             /* 2400-01-01 00:00 UTC */
#define KORB_T_W_PST ((__int128)-30610224000)            /* 1000-01-01 00:00 UTC */
/* broken-down time of the instant s; the real year is tm_year + 1900 + 400 * *cyc */
static void korb_tm128(const __int128 s, const bool local, struct tm *const out, __int128 *const cyc) {
    *cyc = 0;
    if (LIKELY(s >= INT64_MIN && s <= INT64_MAX)) {
        const time_t ts = (time_t)s;
        if (LIKELY((local ? localtime_r(&ts, out) : gmtime_r(&ts, out)) != NULL)) return;
    }
    const __int128 w = s > 0 ? KORB_T_W_FUT : KORB_T_W_PST;
    __int128 k = (s - w) / KORB_T_CYC;
    if ((s - w) % KORB_T_CYC < 0) k--;
    const time_t ts = (time_t)(s - k * KORB_T_CYC);
    if (local) localtime_r(&ts, out); else gmtime_r(&ts, out);
    *cyc = k;
}
/* the instant of the wall clock year-comp[1..5], read as UTC or as local time: the year comes in whole, the rest
 * as korb_time_validate passed it.  fold: a repeated local hour resolves to the earlier with dst_hint 1, else
 * the later (CRuby's Time.local); a skipped one moves on as mktime does. */
static __int128 korb_time_civil(const __int128 year, const korb_sword_t *const comp, const bool utc, const bool fold, const int dst_hint) {
    __int128 k = 0, y = year;
    for (int pass = 0; pass < 2; pass++) {               /* libc first; past it, the window korb_tm128 folds into */
        if (pass == 1) {
            const __int128 base = year > 0 ? 2400 : 1000;
            __int128 m = (year - base) % 400;
            if (m < 0) m += 400;
            y = base + m; k = (year - y) / 400;
        } else if (year - 1900 < INT_MIN || year - 1900 > INT_MAX) continue;
        struct tm tm; memset(&tm, 0, sizeof tm);
        tm.tm_year = (int)(y - 1900); tm.tm_mon = (int)comp[1] - 1; tm.tm_mday = (int)comp[2];
    tm.tm_hour = (int)comp[3]; tm.tm_min = (int)comp[4]; tm.tm_sec = (int)comp[5];
        tm.tm_isdst = -1;
        struct tm tw = tm;
        errno = 0;
        time_t e = utc ? timegm(&tm) : mktime(&tm);      /* (mktime itself re-reads TZ) */
        if (pass == 0 && e == (time_t)-1 && errno != 0) continue;   /* EOVERFLOW: fold */
        if (!utc && fold) {   /* a repeated wall-clock hour: isdst=true picks the earlier, anything else the later (CRuby) */
            const time_t wall = timegm(&tw);
            bool found = false; time_t best = e;
            for (int j = -1; j <= 1; j++) {
                struct tm lt; const time_t probe = e + (time_t)j * 6 * 3600;
                if (!localtime_r(&probe, &lt)) continue;
                const time_t cand = wall - (time_t)lt.tm_gmtoff;
                struct tm ct;
                if (!localtime_r(&cand, &ct) || ct.tm_gmtoff != lt.tm_gmtoff) continue;
                if (!found || (dst_hint == 1 ? cand < best : cand > best)) best = cand;
                found = true;
            }
            if (found) e = best;
        }
        return (__int128)e + k * KORB_T_CYC;
    }
    return 0;                                            /* unreachable: the window always converts */
}

/* ---- the part below one nanosecond ---------------------------------------
 * CRuby keeps a Time as an exact rational; koruby keeps whole ns (@__ns) and,
 * only when there is one, the exact rest as @__subns = Rational in (0, 1) ns. */
static korb_value korb_time_subns_sym(struct korb_vm *vm) { return ID2SYM(korb_time_iv(vm, 2)); }
static __int128 korb_gcd128(__int128 a, __int128 b) { while (b) { const __int128 t = a % b; a = b; b = t; } return a < 0 ? -a : a; }
/* v * mul as an exact count of ns: the floor in *tot, the rest as rn/rd in [0, 1).
 * Fixnum, a Rational of Fixnums, or a Float's exact binary value (CRuby converts
 * it with rb_flo_to_r). A zero rd requests a multiprecision split. */
static bool korb_exact_ns(korb_value v, int64_t mul, __int128 *tot, int64_t *rn, int64_t *rd) {
    *rn = 0; *rd = 1;
    if (FIXNUM_P(v)) { *tot = (__int128)FIX2LONG(v) * mul; return true; }
    if (KORB_BIGNUM_P(v)) {                                  /* Time.at(1, 2**70, :nsec): the double fallback overflowed int64 */
        __int128 x;
        if (!korb_int_to_i128(v, &x) || x > ((__int128)1 << 118) / mul || x < -((__int128)1 << 118) / mul) return false;
        *tot = x * mul; return true;
    }
    __int128 num, den;
    if (KORB_RATIONAL_P(v)) {
        const korb_value nv = VAL2RAT(v)->num, dv = VAL2RAT(v)->den;
        if (!FIXNUM_P(nv) || !FIXNUM_P(dv)) {           /* Bignum parts (a Time#to_r difference): through mpz */
            korb_mp_t n, d, q, r;
            korb_to_mpz(nv, n); korb_to_mpz(dv, d); korb_mp_init(q); korb_mp_init(r);
            korb_mp_mul_ui(n, n, (unsigned long)mul);
            korb_mp_fdiv_qr(q, r, n, d);
            bool ok = korb_mp_sgn(d) > 0;
            if (ok) ok = korb_mp_fits_slong_p(q) ? (*tot = korb_mp_get_si(q), true) : korb_mpz_to_i128(q, tot);   /* a bignum count of seconds: 128 bits */
            if (ok && korb_mp_sgn(r) != 0) {
                korb_mp_gcd(q, r, d); korb_mp_divexact(r, r, q); korb_mp_divexact(d, d, q);
                if (korb_mp_fits_slong_p(d)) { *rn = korb_mp_get_si(r); *rd = korb_mp_get_si(d); }
                else *rd = 0;
            }
            korb_mp_clear(n); korb_mp_clear(d); korb_mp_clear(q); korb_mp_clear(r);
            return ok;
        }
        if (FIX2LONG(dv) <= 0) return false;
        num = (__int128)FIX2LONG(nv) * mul; den = FIX2LONG(dv);
    } else if (KORB_FLOAT_P(v)) {
        const double d = korb_float_val(v);
        if (!isfinite(d) || fabs(d) > 9.2e18) return false;
        if (d == 0) { *tot = 0; return true; }
        int e; int64_t im = (int64_t)ldexp(frexp(d, &e), 53); e -= 53;   /* d == im * 2**e */
        while (e < 0 && (im & 1) == 0) { im >>= 1; e++; }
        if (e >= 0) { *tot = (__int128)im * ((__int128)1 << e) * mul; return true; }
        if (-e > 61) {
            *rd = 0;
            *tot = (__int128)floorl((long double)d * (long double)mul);
            return true;
        }
        num = (__int128)im * mul; den = (__int128)1 << -e;
    } else return false;
    __int128 q = num / den, r = num % den;
    if (r < 0) { q -= 1; r += den; }                     /* floor */
    *tot = q;
    if (r != 0) { const __int128 g = korb_gcd128(r, den); *rn = (int64_t)(r / g); *rd = (int64_t)(den / g); }
    return true;
}
static korb_value korb_time_subns(CTX *const c, const korb_value t)
{
    return korb_ivar_get(c, t, ID2SYM(c->vm->time_iv[2]));
}

static void korb_time_mq_set(korb_mq_ptr const q, const korb_value v)
{
    if (KORB_FLOAT_P(v)) {
        korb_mq_set_d(q, korb_float_val(v));
        return;
    }
    korb_value num, den;
    if (!korb_as_rat_v(v, &num, &den)) { num = LONG2FIX(0); den = LONG2FIX(1); }
    korb_mp_t n, d;
    korb_to_mpz(num, n);
    korb_to_mpz(den, d);
    korb_mq_set_num(q, n);
    korb_mq_set_den(q, d);
    korb_mp_clear(n);
    korb_mp_clear(d);
}

static RESULT korb_time_rest(CTX *const c, korb_mp_t rem, korb_mp_t den)
{
    if (korb_mp_sgn(rem) == 0) {
        korb_mp_clear(rem);
        korb_mp_clear(den);
        return RESULT_OK(KORB_NIL);
    }
    korb_mp_t gcd;
    korb_mp_init(gcd);
    korb_mp_gcd(gcd, rem, den);
    korb_mp_divexact(rem, rem, gcd);
    korb_mp_divexact(den, den, gcd);
    korb_mp_clear(gcd);
    return korb_rat_from_reduced_mpz(c, rem, den);
}
/* COKORUBY-LEGACY(m3): cursor-io */


static __attribute__((noinline, cold)) RESULT
korb_time_split_mp(CTX *const c, const korb_value v,
                   const long unit, const korb_value rest, const int sign,
                   __int128 *const sec, long *const nsec, bool *const fits)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    korb_mq_t q;
    korb_mq_init(q);
    korb_time_mq_set(q, v);
    korb_mp_ptr const num = korb_mq_numref(q);
    korb_mp_ptr const den = korb_mq_denref(q);
    korb_mp_mul_ui(num, num, (unsigned long)unit);
    if (sign < 0) korb_mp_neg(num, num);
    if (rest != KORB_NIL) {
        korb_mq_t frac;
        korb_mq_init(frac);
        korb_time_mq_set(frac, rest);
        korb_mq_canonicalize(q);
        korb_mq_add(q, q, frac);
        korb_mq_clear(frac);
    }
    korb_mp_t whole, rem, divisor;
    korb_mp_init(whole);
    korb_mp_init(rem);
    korb_mp_init(divisor);
    korb_mp_mul_ui(divisor, den, 1000000000u);
    korb_mp_fdiv_qr(whole, rem, num, divisor);
    *fits = korb_mpz_to_i128(whole, sec);
    korb_mp_fdiv_qr(whole, rem, rem, den);
    *nsec = (long)korb_mp_get_si(whole);
    korb_mp_clear(divisor);
    korb_mp_init_set(divisor, den);
    korb_mp_clear(whole);
    korb_mq_clear(q);
    return (KORB_PUBLISH(c, slots), korb_time_rest(c, rem, divisor));
}
/* COKORUBY-LEGACY(m3): calls-core:korb_ary_new_vals;left:new_vals(c, slots + 1, 1)),;cursor-io */


static __attribute__((noinline, cold)) RESULT
korb_time_store_rest(CTX *const c, const korb_value t, const korb_value rest)
{
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (rest == KORB_NIL) return RESULT_OK(KORB_NIL);
    CHECK((KORB_PUBLISH(c, slots), korb_ivar_set(c, t, korb_time_subns_sym(c->vm), rest)));
    const korb_value sym = korb_time_t_sym(c->vm);
    slots[0] = korb_ivar_get(c, t, sym);
    if (KORB_ARRAY_P(slots[0])) return RESULT_OK(KORB_NIL);
    /* Only fractional epochs are wrapped, so readers can dispatch after one lookup. */
    slots[0] = UNWRAP(korb_ary_new_vals(c, slots + 1, 1));
    return (KORB_PUBLISH(c, slots + 1), korb_ivar_set(c, t, sym, slots[0]));
}

/* The fraction digits of "HH:MM:SS.fff…" beyond the ninth, as rn/rd nanoseconds
 * (at most 18 of them; `prec` >= 0 keeps only that many digits in all). */
static void korb_time_str_subns(const char *const p, const uint32_t n, const long prec, int64_t *const rn, int64_t *const rd) {
    *rn = 0; *rd = 1;
    uint32_t colons = 0, i = 0;
    for (; i < n; i++) { if (p[i] == ':') colons++; else if (p[i] == '.' && colons >= 2) break; }
    if (i >= n) return;
    uint32_t d = 0;
    for (uint32_t j = i + 1; j < n && p[j] >= '0' && p[j] <= '9'; j++, d++) {
        if (prec >= 0 && d >= (uint32_t)prec) break;
        if (d >= 9 && d < 27) { *rn = *rn * 10 + (p[j] - '0'); *rd *= 10; }
    }
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_time_set_subns(CTX *c, korb_value t, int64_t rn, int64_t rd) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (rn == 0 || rd == 0) return RESULT_OK(KORB_NIL);
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_rat_new(c, rn, rd)));
    return (KORB_PUBLISH(c, slots + 1), korb_time_store_rest(c, t, slots[0]));
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* korb_time_make + an exact nanosecond sub-second (computed from the small
 * fractional part, not the large epoch, so `Rational(100,1000)` → 100_000_000). */
static RESULT korb_time_make_ns(CTX *c, korb_value cls, double sec_int, long nsec, bool utc) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    /* a new local Time takes TZ as it is now (glibc's localtime_r reads it only once);
     * derived ones (korb_time_derive) keep rendering in the zone they were made in */
    if (!utc && UNLIKELY(!c->vm->tz_known)) { tzset(); c->vm->tz_known = 1; }
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_time_make(c, cls, sec_int + (double)nsec / 1e9, utc)));
    CHECK((KORB_PUBLISH(c, slots + 1), korb_ivar_set(c, slots[0], korb_time_ns_sym(c->vm), LONG2FIX((korb_sword_t)nsec))));
    return RESULT_OK(slots[0]);
}

/* A fractional utc_offset's part below `off` (which is truncated toward zero),
 * in ns; false when the offset is whole or not an exact ns count. */
static bool korb_time_offx_frac(const korb_value ox, korb_sword_t off, int64_t *frac_ns) {
    __int128 tot; int64_t rn, rd;
    if (!korb_exact_ns(ox, 1000000000, &tot, &rn, &rd) || rd == 0 || rn != 0) return false;
    *frac_ns = (int64_t)(tot - (__int128)off * 1000000000);
    return true;
}

/* broken-down time for a Time value (UTC or local per its flag); the year is tm_year + 1900 + 400 * *cyc */
static void korb_time_tmx(CTX *c, korb_value t, struct tm *out, __int128 *const cyc) {
    korb_sword_t off;
    const korb_value ov = korb_ivar_get(c, t, korb_time_off_sym(c->vm));
    if (korb_time_off_val(ov, &off)) {              /* fixed-offset time: wall clock = UTC(epoch + off) */
        __int128 ws = korb_time_sec128(c, t) + off;      /* floored: a plain cast rounds a pre-1970 stamp toward zero */
        int64_t fr;
        if (UNLIKELY(!FIXNUM_P(ov)) && korb_time_offx_frac(ov, off, &fr)) {   /* Rational(7201, 2): the wall clock moves by the half second too */
            const int64_t ns = (int64_t)korb_time_nsec_of(c, t) + fr;
            ws += ns >= 0 ? ns / 1000000000 : -((999999999 - ns) / 1000000000);
        }
        korb_tm128(ws, false, out, cyc);
        out->tm_gmtoff = off; out->tm_isdst = 0;
        return;
    }
    /* No tzset() here: like CRuby, a local Time renders in the zone it was built
       (or explicitly converted) in, so the zone is picked up at those points —
       localtime_r deliberately does not re-read TZ. */
    korb_tm128(korb_time_sec128(c, t), !korb_time_is_utc(c, t), out, cyc);
}
static void korb_time_tm(CTX *c, korb_value t, struct tm *out) { __int128 cyc; korb_time_tmx(c, t, out, &cyc); }
/* the year of a broken-down time from korb_time_tmx */
static __int128 korb_tm_year(const struct tm *const tm, const __int128 cyc) { return (__int128)tm->tm_year + 1900 + 400 * cyc; }

/* ---- Time.<class methods> ------------------------------------------------- */
/* The wall clock with its real resolution.  time(2) truncates to whole seconds,
 * which makes Time#usec/#nsec always 0 and breaks every "has at least
 * microsecond precision" / elapsed-time check. */
static void korb_time_now_parts(double *sec_int, long *nsec) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    *sec_int = (double)ts.tv_sec;
    *nsec = (long)ts.tv_nsec;
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* Time.now(in: zone) — same `in:` keyword as Time.new (offset or timezone object). */
static RESULT korb_m_time_now(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const uint32_t n = KORB_SLICE_LEN(a);
    korb_value in_zv = KORB_NIL;
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) {
        const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, n - 1));
        const int32_t ix = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "in", 2)));
        if (ix >= 0) in_zv = korb_hash_pairs(h)[2 * ix + 1];
        if (UNLIKELY(h->len > (ix >= 0 ? 1u : 0u))) {                 /* any other key is unknown (CRuby lists them all) */
            char kn[256]; int off = 0; uint32_t un = 0;
            kn[0] = '\0';
            for (uint32_t i = 0; i < h->len; i++) {
                const korb_value key = korb_hash_pairs(h)[2 * i];
                if ((int32_t)i == ix) continue;
                if (off < (int)sizeof kn - 1)
                    off += snprintf(kn + off, sizeof kn - (size_t)off, "%s%s", un ? ", " : "",
                                    SYMBOL_P(key) ? KORB_INSPECT_TMP(c, key) : korb_coerce_name(c, key));
                un++;
            }
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, un == 1 ? "unknown keyword: %s" : "unknown keywords: %s", kn));
        }
    } else if (UNLIKELY(n >= 1)) {
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", n));
    }
    double sec; long ns; korb_time_now_parts(&sec, &ns);
    if (in_zv == KORB_NIL) return (KORB_PUBLISH(c, slots), korb_time_make_ns(c, self, sec, ns, false));
    korb_sword_t in_off; bool utcish;                            /* slots[0]=zone obj, slots[1]=exact offset */
    CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, in_zv, self, sec, false, &in_off, &utcish)));
    slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make_ns(c, self, sec, ns, utcish)));
    return (KORB_PUBLISH(c, slots + 3), korb_time_set_zone(c, slots[2], in_off, slots[0], slots[1]));
}
/* Is `v` a Numeric (by class ancestry — used to gate the #to_r coercion)? */
static bool korb_obj_is_numeric(CTX *c, korb_value v) {
    if (!KORB_OBJECT_P(v)) return false;
    const korb_value num = korb_const_get(c->vm, korb_intern_lit(c->vm, "Numeric", 7));
    return KORB_CLASS_P(num) && korb_class_has_ancestor(korb_dispatch_class(c, v), num);
}

/* Split a numeric epoch into whole seconds + nanoseconds.  A Rational is split
 * with integer math (num/den), because a double cannot hold "seconds since 1970"
 * to nanosecond precision — Time.at(t.to_r) must round-trip. */
static bool korb_epoch_parts(korb_value v, int64_t *sec, long *nsec) {
    if (FIXNUM_P(v)) { *sec = (int64_t)FIX2LONG(v); *nsec = 0; return true; }
    if (KORB_BIGNUM_P(v)) {                               /* exact when it fits int64 (a double rounds 2**63-1 up) */
        korb_mp_t z; korb_to_mpz(v, z);
        const bool fits = korb_mp_fits_slong_p(z);
        if (fits) *sec = (int64_t)korb_mp_get_si(z);
        korb_mp_clear(z);
        if (fits) { *nsec = 0; return true; }
    }
    if (KORB_RATIONAL_P(v)) {
        const korb_value nv = VAL2RAT(v)->num, dv = VAL2RAT(v)->den;
        if (FIXNUM_P(nv) && FIXNUM_P(dv) && FIX2LONG(dv) != 0) {
            const __int128 num = (__int128)FIX2LONG(nv), den = (__int128)FIX2LONG(dv);
            __int128 q = num / den, r = num % den;
            if (r < 0) { q -= 1; r += den; }                  /* floor division */
            *sec = (int64_t)q;
            *nsec = (long)((r * 1000000000 + den / 2) / den); /* round to nearest ns */
            if (*nsec >= 1000000000) { *sec += 1; *nsec -= 1000000000; }
            return true;
        }
    }
    double d;
    if (!korb_num_to_d(v, &d)) return false;
    *sec = (int64_t)floor(d);
    *nsec = (long)((d - floor(d)) * 1e9 + 0.5);
    if (*nsec >= 1000000000) { *sec += 1; *nsec -= 1000000000; }
    return true;
}
/* korb_epoch_parts, keeping the part below one ns in rn / rd (CRuby floors the ns) */
static bool korb_epoch_parts_x(korb_value v, int64_t *sec, long *nsec, int64_t *rn, int64_t *rd) {
    __int128 tot;
    if (korb_exact_ns(v, 1000000000, &tot, rn, rd) && tot / 1000000000 < INT64_MAX / 2 && tot / 1000000000 > INT64_MIN / 2) {
        __int128 q = tot / 1000000000, r = tot % 1000000000;
        if (r < 0) { q -= 1; r += 1000000000; }
        *sec = (int64_t)q; *nsec = (long)r;
        return true;
    }
    *rn = 0; *rd = 1;
    return korb_epoch_parts(v, sec, nsec);
}
/* The `in:` keyword read afresh from the trailing Hash: a zone String / object moves with the GC. */
static korb_value korb_time_kw_in(CTX *c, const korb_slice a)
{
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n == 0 || !KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) return KORB_NIL;
    const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, n - 1));
    const int32_t ix = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "in", 2)));
    return ix >= 0 ? korb_hash_pairs(h)[2 * ix + 1] : KORB_NIL;
}
/* korb_epoch_parts_x with the seconds as 128 bits: a Bignum past int64 is exact too */
static bool korb_epoch_parts_w(korb_value v, __int128 *sec, long *nsec, int64_t *rn, int64_t *rd) {
    if (KORB_BIGNUM_P(v) && korb_int_to_i128(v, sec)) { *nsec = 0; *rn = 0; *rd = 1; return true; }
    if (KORB_RATIONAL_P(v) && (!FIXNUM_P(VAL2RAT(v)->num) || !FIXNUM_P(VAL2RAT(v)->den))) {   /* floor(n/d) s + the rest in ns, exactly */
        korb_mp_t n, d, q, rm;
        korb_to_mpz(VAL2RAT(v)->num, n); korb_to_mpz(VAL2RAT(v)->den, d); korb_mp_init(q); korb_mp_init(rm);
        bool ok = korb_mp_sgn(d) > 0;
        if (ok) { korb_mp_fdiv_qr(q, rm, n, d); ok = korb_mpz_to_i128(q, sec); }
        if (ok) {
            korb_mp_mul_ui(rm, rm, 1000000000u); korb_mp_fdiv_qr(q, rm, rm, d);   /* q: the ns, rm / d: below one ns */
            *nsec = (long)korb_mp_get_si(q); *rn = 0; *rd = 1;
            if (korb_mp_sgn(rm) != 0) {
                korb_mp_gcd(q, rm, d); korb_mp_divexact(rm, rm, q); korb_mp_divexact(d, d, q);
                if (korb_mp_fits_slong_p(d)) { *rn = korb_mp_get_si(rm); *rd = korb_mp_get_si(d); }
                else *rd = 0;
            }
        }
        korb_mp_clear(n); korb_mp_clear(d); korb_mp_clear(q); korb_mp_clear(rm);
        if (ok) return true;
    }
    if (KORB_FLOAT_P(v)) {                /* past int64 a Float is a whole number: exact in 128 bits */
        const double d = korb_float_val(v);
        if (isfinite(d) && fabs(d) > 9.2e18 && fabs(d) < 1e29) { *sec = (__int128)d; *nsec = 0; *rn = 0; *rd = 1; return true; }
    }
    int64_t s64 = 0;
    if (!korb_epoch_parts_x(v, &s64, nsec, rn, rd)) return false;
    *sec = s64;
    return true;
}
static RESULT korb_time_num_exact(CTX *c, const korb_value cand);   /* fwd (below Time#+) */
/* COKORUBY-LEGACY(m3): left: KORB_NIL) *slots++ = rest, | oted_rest ? slots[-1] : KORB_;cursor-io */
static RESULT korb_m_time_at(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    __int128 sec = 0; long nsec = 0;
    int64_t rn = 0, rd = 1;                                        /* below one ns (@__subns) */
    korb_value source = KORB_NIL;
    korb_value rest = KORB_NIL;
    bool src_utc = false;
    uint32_t alen = KORB_SLICE_LEN(a);
    const bool has_kw = alen >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, alen - 1)) &&
                        korb_kwargs_hash_p(KORB_SLICE_GET(a, alen - 1));
    {   /* positional count: 1..3 (a trailing keyword Hash is not one); the only keyword is in: */
        if (has_kw) alen--;
        if (UNLIKELY(alen < 1 || alen > 3))
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..3)", (unsigned)alen));
        if (has_kw) {
            const korb_value in_sym = ID2SYM(korb_intern_lit(c->vm, "in", 2));
            char *ub = NULL; size_t ul = 0; unsigned nbad = 0;
            FILE *const ums = open_memstream(&ub, &ul);
            for (uint32_t k = 0; ums != NULL; k++) {      /* re-read the Hash each time: an inspect may run Ruby */
                const KorbHash *const kh = VAL2HASH(KORB_SLICE_GET(a, alen));
                if (k >= kh->len) break;
                const korb_value kk = korb_hash_pairs(kh)[2 * k];
                if (kk == in_sym) continue;
                if (nbad++) fputs(", ", ums);
                korb_fprint_inspect(c, ums, kk);
            }
            if (ums != NULL) fclose(ums);
            if (nbad > 0) {
                const RESULT er = (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "unknown keyword%s: %s", nbad > 1 ? "s" : "", ub ? ub : ""));
                free(ub);
                return er;
            }
            free(ub);
        }
    }
    korb_value v = KORB_SLICE_GET(a, 0);
    if (KORB_FLOAT_P(v) && !isfinite(korb_float_val(v)))   /* CRuby: FloatDomainError */
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(korb_float_val(v)) ? "NaN" : (korb_float_val(v) < 0 ? "-Infinity" : "Infinity")));
    const bool first_is_time = KORB_OBJECT_P(v) && korb_ivar_get(c, v, korb_time_t_sym(c->vm)) != KORB_NIL;
    if (first_is_time) {
        sec = korb_time_sec128(c, v);                             /* Time.at(time) — keep its zone */
        nsec = korb_time_nsec_of(c, v);
        rest = korb_time_subns(c, v);
        src_utc = korb_time_is_utc(c, v);
    } else if (LIKELY(korb_epoch_parts_w(v, &sec, &nsec, &rn, &rd))) {
        if (LIKELY(alen == 1 && !has_kw && rn == 0 && rd != 0)) {
            /* The split is already normalized when there is no second argument. */
            slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_time_make_ns(c, self, (double)sec, nsec, false)));
            CHECK((KORB_PUBLISH(c, slots + 1), korb_time_set_wide(c, slots[0], sec)));
            return RESULT_OK(slots[0]);
        }
    } else {                                                       /* try #to_r, then #to_int, else TypeError */
        bool got = false, asked_to_r = false;
        /* CRuby only takes #to_r from a Numeric (a bare object with #to_r is a
         * TypeError), so check the class before asking.  A Complex is one too
         * (its #to_r names the RangeError). */
        if ((korb_obj_is_numeric(c, v) || KORB_COMPLEX_P(v)) && (KORB_PUBLISH(c, slots), korb_responds_to_coerce_p(c, &v, korb_intern_lit(c->vm, "to_r", 4)))) {
            slots[0] = v;
            RESULT rr = korb_send_impl_sp(c, slots + 1, korb_intern_lit(c->vm, "to_r", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
            v = slots[0];                                  /* the send may have moved it */
            got = (KORB_INTEGER_P(rr.value) || KORB_RATIONAL_P(rr.value)) && korb_epoch_parts_w(rr.value, &sec, &nsec, &rn, &rd);   /* num_exact: a Float / String #to_r is no exact number */
            source = rr.value;
            asked_to_r = true;                             /* a #to_r that answers wrongly is the end: no #to_int fallback */
        }
        else if (KORB_OBJECT_P(v) && (KORB_PUBLISH(c, slots), korb_responds_to_coerce_p(c, &v, korb_intern_lit(c->vm, "to_r", 4)))) {   /* num_exact: #to_r, then rb_respond_to(#to_int) decides */
            slots[0] = v;
            const RESULT rr = korb_send_impl_sp(c, slots + 1, korb_intern_lit(c->vm, "to_r", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
            slots[1] = rr.value;
            const bool numlike = (KORB_PUBLISH(c, slots + 2), korb_time_rb_respond_to(c, &slots[0], korb_intern_lit(c->vm, "to_int", 6)));
            v = slots[0];
            asked_to_r = true;                             /* without a public #to_int: not a number, no #to_int fallback */
            if (numlike) {
                got = (KORB_INTEGER_P(slots[1]) || KORB_RATIONAL_P(slots[1])) && korb_epoch_parts_w(slots[1], &sec, &nsec, &rn, &rd);
                source = slots[1];
            }
        }
        if (!got && !asked_to_r && (KORB_PUBLISH(c, slots), korb_responds_to_coerce_p(c, &v, korb_intern_lit(c->vm, "to_int", 6)))) {
            slots[0] = v;
            RESULT ir = korb_send_impl_sp(c, slots + 1, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
            v = slots[0];                                  /* the send may have moved it */
            got = korb_epoch_parts_w(ir.value, &sec, &nsec, &rn, &rd);
            source = ir.value;
        }
        if (!got) {   /* name the real class (korb_type_name says "Object" for any instance) */
            char cls[192];
            const korb_value bad = KORB_SLICE_GET(a, 0);
            const korb_value k = KORB_OBJECT_P(bad) ? korb_obj_real_klass(bad) : KORB_NIL;
            snprintf(cls, sizeof cls, "%s", (bad == KORB_NIL || bad == KORB_TRUE || bad == KORB_FALSE) ? korb_coerce_name(c, bad) : korb_type_name(bad));   /* before the #to_s dispatch below */
            if (KORB_CLASS_P(k)) {                       /* PRIsVALUE of rb_obj_class: the class's (overridable) #to_s */
                slots[0] = k;
                const RESULT tr = korb_send_sp(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0);
                if (tr.state == KORB_NORMAL && KORB_STRING_P(tr.value))
                    snprintf(cls, sizeof cls, "%.*s", (int)VAL2STR(tr.value)->len, korb_str_ptr(VAL2STR(tr.value)));
            }
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number", cls));
        }
    }
    if (UNLIKELY(rd == 0)) {
        bool fits;
        rest = UNWRAP((KORB_PUBLISH(c, slots), korb_time_split_mp(c, source == KORB_NIL ? v : source,
                                         1000000000, KORB_NIL, 1, &sec, &nsec, &fits)));
        if (!fits) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "time out of range"));
    } else if (rn != 0) {
        rest = UNWRAP((KORB_PUBLISH(c, slots), korb_rat_new(c, rn, rd)));
    }
    if (rest != KORB_NIL) *slots++ = rest;
    const bool rooted_rest = rest != KORB_NIL;
    const bool has_zone = has_kw && korb_time_kw_in(c, a) != KORB_NIL;
    if (alen >= 2) {                                             /* Time.at(sec, subsec[, unit]) */
        if (first_is_time)                                       /* Time.at(time, subsec) is a TypeError */
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't convert Time into an exact number"));
        korb_value sv2 = KORB_SLICE_GET(a, 1);
        double subv;
        if (!korb_num_to_d(sv2, &subv)) {                        /* num_exact: #to_r (with a public #to_int), then #to_int */
            const RESULT er = (KORB_PUBLISH(c, slots), korb_time_num_exact(c, KORB_SLICE_GET(a, 1)));
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
            if (er.value == KORB_UNDEF || !korb_num_to_d(er.value, &subv))   /* nil / String / non-Numeric → TypeError */
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number",
                                  korb_coerce_name(c, KORB_SLICE_GET(a, 1))));
            sv2 = er.value;
        }
        if (KORB_FLOAT_P(KORB_SLICE_GET(a, 1)) && !isfinite(subv))   /* re-read: sv2 is stale after the coercion's Ruby calls */
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_FLOAT_DOMAIN, 0, "%s", isnan(subv) ? "NaN" : (subv < 0 ? "-Infinity" : "Infinity")));
        double per_ns = 1000.0;                                  /* default unit = :microsecond */
        int64_t per_ns_i = 1000;
        if (alen >= 3) {                                     /* nil is not "unset": CRuby rejects it too */
            const korb_value u = KORB_SLICE_GET(a, 2);
            /* CRuby only accepts a Symbol here — no #to_sym / String coercion */
            if (UNLIKELY(!SYMBOL_P(u))) {                        /* PRIsVALUE: the value's #to_s (nil is "") */
                char us[192] = "";
                slots[0] = u;
                const RESULT tr = korb_send_sp(c, slots + 1, korb_intern_lit(c->vm, "to_s", 4), 0, 0);
                if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
                if (KORB_STRING_P(tr.value)) snprintf(us, sizeof us, "%.*s", (int)VAL2STR(tr.value)->len, korb_str_ptr(VAL2STR(tr.value)));
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "unexpected unit: %s", us));
            }
            const char *un = korb_sym_name(c->vm, SYM2ID(u));
            if (!strcmp(un, "millisecond")) { per_ns = 1e6; per_ns_i = 1000000; }
            else if (!strcmp(un, "microsecond") || !strcmp(un, "usec")) { per_ns = 1000.0; per_ns_i = 1000; }
            else if (!strcmp(un, "nanosecond") || !strcmp(un, "nsec")) { per_ns = 1.0; per_ns_i = 1; }
            else return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "unexpected unit: %s", un));
        }
        __int128 t2; int64_t n2, d2;
        if (korb_exact_ns(sv2, per_ns_i, &t2, &n2, &d2) && t2 > -((__int128)1 << 120) && t2 < ((__int128)1 << 120)) {
            if (d2 == 0 || n2 != 0) {
                bool fits;
                __int128 ds;
                long dn;
                rest = UNWRAP((KORB_PUBLISH(c, slots), korb_time_split_mp(c, sv2, per_ns_i,
                                                 rooted_rest ? slots[-1] : KORB_NIL, 1, &ds, &dn, &fits)));
                if (!fits) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "time out of range"));
                if (rooted_rest) slots[-1] = rest;
                else if (rest != KORB_NIL) *slots++ = rest;
                sec += ds;
                nsec += dn;
            } else {
                sec += t2 / 1000000000;
                nsec += (long)(t2 % 1000000000);
            }
        } else if (KORB_BIGNUM_P(sv2) && korb_int_to_i128(sv2, &t2) && t2 < ((__int128)1 << 120) && t2 > -((__int128)1 << 120)) {
            const int64_t per = 1000000000 / per_ns_i;           /* a huge subsec: split it in its own unit, no ns overflow */
            __int128 q = t2 / per, r = t2 % per;
            if (r < 0) { q -= 1; r += per; }
            sec += q; nsec += (long)(r * per_ns_i);
        } else nsec += (long)(subv * per_ns);
    }
    sec += nsec / 1000000000; nsec %= 1000000000;                /* carry overflow into seconds */
    if (nsec < 0) { nsec += 1000000000; sec -= 1; }             /* a negative subsec borrows: ns stays in [0, 1e9) */
    const bool has_rest = rest != KORB_NIL;
    if (!has_zone) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_time_make_ns(c, self, (double)sec, nsec, src_utc)));
        if (has_rest) CHECK((KORB_PUBLISH(c, slots + 1), korb_time_store_rest(c, slots[0], slots[-1])));
        CHECK((KORB_PUBLISH(c, slots + 1), korb_time_set_wide(c, slots[0], sec)));
        if (first_is_time && !src_utc) {                         /* Time.at(time) keeps a fixed offset / zone object */
            const korb_value zs[3] = { korb_time_off_sym(c->vm), korb_time_tz_sym(c->vm), korb_time_offx_sym(c->vm) };
            for (int k = 0; k < 3; k++) {
                const korb_value iv = korb_ivar_get(c, KORB_SLICE_GET(a, 0), zs[k]);
                if (iv != KORB_NIL) CHECK((KORB_PUBLISH(c, slots + 1), korb_ivar_set(c, slots[0], zs[k], iv)));
            }
        }
        return RESULT_OK(slots[0]);
    }
    korb_sword_t off; bool utcish;                                   /* Time.at(x, in: zone) */
    CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, korb_time_kw_in(c, a), self, (double)sec, false, &off, &utcish)));   /* the coercions above may GC */
    slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make_ns(c, self, (double)sec, nsec, utcish)));
    if (has_rest) CHECK((KORB_PUBLISH(c, slots + 3), korb_time_store_rest(c, slots[2], slots[-1])));
    CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_wide(c, slots[2], sec)));
    return (KORB_PUBLISH(c, slots + 3), korb_time_set_zone(c, slots[2], off, slots[0], slots[1]));
}
/* shared: build from (year, mon=1, day=1, hour=0, min=0, sec=0) components. */
/* A Time component String: a month may be exactly a 3-letter English name (any
 * case); anything else is Integer(str, 10) (CRuby's month_arg / obj2int). */
RESULT korb_raise_bad_integer(CTX *c, korb_value str);   /* fwd */
bool korb_str_to_int(CTX *c, const char *s, uint32_t len, int base, korb_value *out);   /* fwd */
static RESULT korb_time_str_comp(CTX *c, korb_value str, bool is_month, korb_sword_t *out) {
    korb_value sv[1];
    static const char *const mon[12] = { "jan","feb","mar","apr","may","jun",
                                         "jul","aug","sep","oct","nov","dec" };
    const KorbString *const cs = VAL2STR(str);
    const char *const s = korb_str_ptr(cs);
    if (is_month && cs->len == 3) {
        char lo[3];
        for (int k = 0; k < 3; k++) lo[k] = (char)tolower((unsigned char)s[k]);
        for (int m = 0; m < 12; m++)
            if (lo[0] == mon[m][0] && lo[1] == mon[m][1] && lo[2] == mon[m][2]) { *out = m + 1; return RESULT_OK(KORB_TRUE); }
    }
    sv[0] = str;
    korb_value v;
    if (!korb_str_to_int(c, s, cs->len, 10, &v)) return korb_raise_bad_integer(c, sv[0]);
    if (!FIXNUM_P(v)) return korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
    *out = FIX2LONG(v);
    return RESULT_OK(KORB_TRUE);
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* mon..sec as CRuby's time_arg reads them: obj2ubits' bit width, then validate_vtm's ranges */
static RESULT korb_time_validate(CTX *c, const korb_sword_t *const comp) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    static const unsigned bits[6] = { 0, 4, 5, 5, 6, 6 };
    static const char *const names[6] = { "year", "mon", "mday", "hour", "min", "sec" };
    for (int i = 1; i < 6; i++) {
        if (comp[i] > INT32_MAX) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "integer %ld too big to convert to 'int'", (long)comp[i]));
        if (comp[i] < INT32_MIN) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "integer %ld too small to convert to 'int'", (long)comp[i]));
        const unsigned rv = (unsigned)(int)comp[i];
        if ((rv & ((1u << bits[i]) - 1)) != rv) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "argument out of range"));
    }
    const korb_sword_t lo[6] = { 0, 1, 1, 0, 0, 0 }, hi[6] = { 0, 12, 31, 24, comp[3] == 24 ? 0 : 59, comp[3] == 24 ? 0 : 60 };
    for (int i = 1; i < 6; i++)
        if (comp[i] < lo[i] || comp[i] > hi[i]) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "%s out of range", names[i]));
    return RESULT_OK(KORB_NIL);
}
/* a Float component as NUM2INT reads it: past a long it names the float */
static RESULT korb_time_float_comp(CTX *c, const double d, korb_sword_t *const out) {
    if (!(d > -9223372036854775808.0 && d < 9223372036854775808.0)) {
        char fb[40]; korb_float_range_str(d, fb, sizeof fb);
        return korb_raise(c, KORB_E_RANGE, 0, "float %s out of range of integer", fb);
    }
    *out = (korb_sword_t)d;
    return RESULT_OK(KORB_NIL);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* dst_hint: -1 none, else the isdst a repeated wall-clock hour resolves to */
/* The year..sec components as Time.utc / Time.new read them (#to_int, String, Float, Rational seconds), shared by
 * the plain and the `in:` / positional-zone paths.  slots[0] is the caller's (a rooted class); `defs` = argument count. */
static RESULT korb_time_read_parts(CTX *c, const korb_slice a, const korb_sword_t defs, const bool cstyle,
                                   korb_sword_t *const comp, __int128 *const yearp, bool *const year_widep, double *const subsecp,
                                   long *const exact_nsp, int64_t *const srnp, int64_t *const srdp) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    static const uint32_t cidx[6] = { 5, 4, 3, 2, 1, 0 };
    __int128 year = *yearp; bool year_wide = *year_widep; double subsec = *subsecp;
    long exact_ns = *exact_nsp; int64_t srn = *srnp, srd = *srdp;
    korb_value rest = KORB_NIL;
    for (korb_sword_t i = 0; i < 6 && i < defs; i++) {
        korb_value cv = KORB_SLICE_GET(a, cstyle ? cidx[i] : (uint32_t)i);
        if (i == 5 && KORB_OBJECT_P(cv) && korb_responds_to(c, cv, korb_intern_lit(c->vm, "to_r", 4))) {
            /* CRuby's num_exact: a #to_r answer counts only from something that also has #to_int */
            slots[1] = cv;
            const RESULT rr = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "to_r", 4), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
            const bool num = korb_responds_to(c, slots[1], korb_intern_lit(c->vm, "to_int", 6));
            if (num && FIXNUM_P(rr.value)) { comp[5] = FIX2LONG(rr.value); continue; }
            if (!num || !KORB_RATIONAL_P(rr.value))
                return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number", korb_coerce_name(c, slots[1])));
            cv = rr.value;
        }
        if (i == 5 && !FIXNUM_P(cv) && (KORB_FLOAT_P(cv) || KORB_RATIONAL_P(cv))) {  /* fractional seconds */
            __int128 tt; int64_t xn, xd;
            if (korb_exact_ns(cv, 1000000000, &tt, &xn, &xd) && tt >= 0 && tt < (__int128)61 * 1000000000) {
                if (UNLIKELY(xd == 0)) {
                    __int128 seconds;
                    bool fits;
                    rest = UNWRAP((KORB_PUBLISH(c, slots + 1), korb_time_split_mp(c, cv, 1000000000, KORB_NIL,
                                                     1, &seconds, &exact_ns, &fits)));
                    if (!fits) return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_RANGE, 0, "time out of range"));
                    comp[5] = (korb_sword_t)seconds;
                } else {
                    comp[5] = (korb_sword_t)(tt / 1000000000);
                    exact_ns = (long)(tt % 1000000000);
                    srn = xn;
                    srd = xd;
                }
            } else { double sv = 0; if (korb_num_to_d(cv, &sv)) {
                if (!(sv > -9223372036854775808.0 && sv < 9223372036854775808.0))   /* divmod makes a Bignum */
                    return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'"));
                comp[5] = (korb_sword_t)sv; subsec = sv - (double)comp[5]; } }
            continue;
        }
        if (cv == KORB_NIL) {                                /* nil year is a TypeError; later nils keep the default */
            if (i == 0) return (KORB_PUBLISH(c, slots + 1), korb_raise_no_int(c, cv));
            continue;
        }
        if (FIXNUM_P(cv)) { comp[i] = FIX2LONG(cv); continue; }
        if (KORB_FLOAT_P(cv)) { CHECK((KORB_PUBLISH(c, slots + 1), korb_time_float_comp(c, korb_float_val(cv), &comp[i]))); continue; }
        if (i == 0 && KORB_BIGNUM_P(cv)) {
            if (!korb_int_to_i128(cv, &year)) return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_RANGE, 0, "year too big"));
            year_wide = true; continue;
        }
        if (i > 0 && KORB_BIGNUM_P(cv)) return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'"));
        if (!KORB_STRING_P(cv)) {                            /* coerce: #to_int, else #to_str → parse */
            slots[1] = cv;
            const bool ask_int = (KORB_PUBLISH(c, slots + 2), korb_responds_to_coerce_p(c, &slots[1], korb_intern_lit(c->vm, "to_int", 6)));
            cv = slots[1];
            if (ask_int) {
                RESULT r = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "to_int", 6), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                if (FIXNUM_P(r.value)) { comp[i] = FIX2LONG(r.value); continue; }
                if (KORB_FLOAT_P(r.value)) return (KORB_PUBLISH(c, slots + 2), korb_raise_conv_mismatch(c, slots[1], r.value, "Integer", "to_int"));
                if (i == 0 && KORB_BIGNUM_P(r.value)) {
                    if (!korb_int_to_i128(r.value, &year)) return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_RANGE, 0, "year too big"));
                    year_wide = true; continue;
                }
                if (i > 0 && KORB_BIGNUM_P(r.value)) return (KORB_PUBLISH(c, slots + 1), korb_raise(c, KORB_E_RANGE, 0, "bignum too big to convert into 'long'"));
                cv = slots[1];                               /* re-read: the send can move it */
            }
            slots[1] = cv;
            const bool ask_str = (KORB_PUBLISH(c, slots + 2), korb_responds_to_coerce_p(c, &slots[1], korb_intern_lit(c->vm, "to_str", 6)));
            cv = slots[1];
            if (ask_str) {
                RESULT r = korb_send_impl_sp(c, slots + 2, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                if (UNLIKELY(!KORB_STRING_P(r.value) && r.value != KORB_NIL)) return (KORB_PUBLISH(c, slots + 2), korb_raise_conv_mismatch(c, (slots + 2)[-1], r.value, "String", "to_str"));
                if (KORB_STRING_P(r.value)) cv = r.value;
                else return (KORB_PUBLISH(c, slots + 1), korb_raise_no_int(c, KORB_SLICE_GET(a, cstyle ? cidx[i] : (uint32_t)i)));
            } else return (KORB_PUBLISH(c, slots + 1), korb_raise_no_int(c, cv));
        }
        if (KORB_STRING_P(cv)) {                             /* String component → parse (month accepts names) */
            CHECK((KORB_PUBLISH(c, slots + 1), korb_time_str_comp(c, cv, i == 1, &comp[i])));
        }
    }
    *yearp = year; *year_widep = year_wide; *subsecp = subsec; *exact_nsp = exact_ns; *srnp = srn; *srdp = srd;
    return RESULT_OK(rest);
}
/* COKORUBY-LEGACY(m3): cursor-io */


static RESULT korb_time_from_parts(CTX *c, korb_value cls, korb_slice a, bool utc, int dst_hint) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    korb_sword_t comp[6] = { 1970, 1, 1, 0, 0, 0 };
    __int128 year = 0; bool year_wide = false;           /* a Bignum year (comp[0] unused then) */
    double subsec = 0.0;                                     /* fractional seconds (Float/Rational sec arg) */
    long exact_ns = -1; int64_t srn = 0, srd = 1;            /* …exactly, when it converts (below one ns in srn/srd) */
    const korb_sword_t defs = (korb_sword_t)KORB_SLICE_LEN(a);
    /* The 10-argument form is C's struct tm order (sec, min, hour, mday, month,
     * year, wday, yday, isdst, tz) — the last four are ignored, like CRuby. */
    const bool cstyle = (defs == 10);
    slots[0] = cls;                                          /* root cls across #to_int/#to_str dispatch */
    slots[1] = UNWRAP((KORB_PUBLISH(c, slots), korb_time_read_parts(c, a, defs, cstyle, comp, &year, &year_wide,
                                                &subsec, &exact_ns, &srn, &srd)));
    if (defs >= 7 && !cstyle) {                              /* Time.utc/local 7th arg = microseconds */
        korb_value uv = KORB_SLICE_GET(a, 6);
        if (UNLIKELY(KORB_STRING_P(uv))) {                   /* obj2subsecx: a String is a decimal Integer */
            char ub[64];                                      /* a C copy: the parse may allocate (a Bignum) */
            const KorbString *const us_s = VAL2STR(uv);
            const uint32_t ul = us_s->len < sizeof ub ? us_s->len : (uint32_t)sizeof ub - 1;
            memcpy(ub, korb_str_ptr(us_s), ul);
            korb_value iv;
            if (us_s->len >= sizeof ub || !(KORB_PUBLISH(c, slots + 2), korb_str_to_int(c, ub, ul, 10, &iv)))
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "invalid value for Integer(): \"%.*s\"", (int)ul, ub));
            uv = iv;
        }
        double us = 0;
        if (FIXNUM_P(uv)) us = (double)FIX2LONG(uv);
        else if (KORB_FLOAT_P(uv)) us = korb_float_val(uv);
        else korb_num_to_d(uv, &us);
        __int128 tt; int64_t xn, xd;
        const bool exact = korb_exact_ns(uv, 1000, &tt, &xn, &xd);   /* a Rational just below 1_000_000 rounds up as a double */
        if (UNLIKELY(exact ? (tt < 0 || tt >= 1000000000) : (us < 0 || us >= 1000000)))   /* usec must fit one second */
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "subsecx out of range"));
        subsec = us / 1e6;                                   /* an explicit usec REPLACES the seconds fraction */
        slots[1] = KORB_NIL;
        if (exact && UNLIKELY(xd == 0)) {
            __int128 seconds;
            bool fits;
            slots[1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_split_mp(c, uv, 1000, KORB_NIL,
                                                 1, &seconds, &exact_ns, &fits)));
            if (!fits || seconds != 0)
                return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_ARGUMENT, 0, "subsecx out of range"));
            srn = 0;
        } else if (exact) { exact_ns = (long)tt; srn = xn; srd = xd; }
        else { exact_ns = -1; srn = 0; srd = 1; }
    }
    /* CRuby raises ArgumentError for out-of-range components (no mktime rollover). */
    CHECK((KORB_PUBLISH(c, slots + 2), korb_time_validate(c, comp)));
    if (!year_wide) year = comp[0];
    if (cstyle) dst_hint = KORB_TRUTHY(KORB_SLICE_GET(a, 8)) ? 1 : 0;   /* isdst (arg 8) */
    const __int128 e = korb_time_civil(year, comp, utc, true, dst_hint);
    /* exact nsec from the small fractional part (accurate), not the large epoch. */
    long nsec = exact_ns >= 0 ? exact_ns : (long)(subsec * 1e9 + 0.5);
    if (nsec < 0) nsec = 0; else if (nsec > 999999999) nsec = 999999999;
    slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make_ns(c, slots[0], (double)e, nsec, utc)));
    CHECK((KORB_PUBLISH(c, slots + 3), korb_time_store_rest(c, slots[2], slots[1])));
    CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_subns(c, slots[2], srn, srd)));
    CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_wide(c, slots[2], e)));
    return RESULT_OK(slots[2]);
}
static RESULT korb_m_time_utc(CTX *c, korb_value self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0 || KORB_SLICE_LEN(a) == 9 || KORB_SLICE_LEN(a) > 10))   /* 1..8, or the 10-argument form */
        return korb_raise_argc(c, KORB_SLICE_LEN(a), 1, 8);
    return korb_time_from_parts(c, self, a, true, -1);
}
static RESULT korb_m_time_local(CTX *c, korb_value self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0 || KORB_SLICE_LEN(a) == 9 || KORB_SLICE_LEN(a) > 10))
        return korb_raise_argc(c, KORB_SLICE_LEN(a), 1, 8);
    return korb_time_from_parts(c, self, a, false, -1);
}
/* `can't parse: <inspect>` — the catch-all for a string that is not a timestamp. */
static int kiso_cant(char *emsg, size_t emax, const char *s, uint32_t len) {
    size_t o = (size_t)snprintf(emsg, emax, "can't parse: \"");
    for (uint32_t i = 0; i < len && o + 5 < emax; i++) {
        const char ch = s[i];
        const char *esc = (ch == '\n') ? "\\n" : (ch == '\t') ? "\\t" : (ch == '\r') ? "\\r"
                        : (ch == '"') ? "\\\"" : (ch == '\\') ? "\\\\" : NULL;
        if (esc) { emsg[o++] = esc[0]; emsg[o++] = esc[1]; }
        else emsg[o++] = ch;
    }
    if (o + 2 < emax) { emsg[o++] = '"'; emsg[o] = '\0'; } else emsg[emax - 1] = '\0';
    return 2;
}

/* exactly two digits, CRuby's two_digits() including its error wording */
static bool kiso_two(const char *s, uint32_t len, uint32_t *ip, korb_sword_t *dst,
                     const char *name, char *emsg, size_t emax) {
    const uint32_t i = *ip, rem = len - i;
    if (rem < 2 || !isdigit((unsigned char)s[i]) || !isdigit((unsigned char)s[i+1]) ||
        (rem > 2 && isdigit((unsigned char)s[i+2]))) {
        char sep[16] = "";
        if (i > 0 && (s[i-1] == '-' || s[i-1] == ':')) snprintf(sep, sizeof sep, " after '%c'", s[i-1]);
        snprintf(emsg, emax, "two digits %s is expected%s: %.*s", name, sep,
                 (int)((rem > 10 ? 10 : rem) + 1), s + i - 1);
        return false;
    }
    *dst = (s[i] - '0') * 10 + (s[i+1] - '0'); *ip = i + 2; return true;
}

/* Parse a Ruby 3.2+ Time.new(String) ISO-8601-like value, following CRuby's
 * time_init_parse: once a separator is missing the rest of the string is the
 * zone token, which the caller resolves (offset / name / timezone object).
 * Returns 0 on success, 1 when there is no time part and no zone ("no time
 * information"), 2 with emsg filled on malformed input.  comp[6] = Y,Mon,D,H,
 * Min,S; *nsec = the fraction truncated to nanoseconds (at most `prec` digits
 * are read when prec >= 0); zoff and zlen delimit the zone token. */
static int korb_time_iso_parse(const char *s, uint32_t len, korb_sword_t comp[6], long *nsec,
                               uint32_t *zoff, uint32_t *zlen, long prec, char *emsg, size_t emax) {
    comp[0] = 1970; comp[1] = 1; comp[2] = 1; comp[3] = 0; comp[4] = 0; comp[5] = 0;
    *nsec = 0; *zoff = 0; *zlen = 0;
    if (len > 0 && (isspace((unsigned char)s[0]) || isspace((unsigned char)s[len-1])))
        return kiso_cant(emsg, emax, s, len);
    uint32_t i = 0;
    korb_sword_t ysign = 1;
    if (i < len && (s[i] == '+' || s[i] == '-')) { if (s[i] == '-') ysign = -1; i++; }
    const uint32_t d0 = i;
    korb_sword_t y = 0;
    while (i < len && isdigit((unsigned char)s[i])) { y = y * 10 + (s[i] - '0'); i++; }
    if (i == d0) return kiso_cant(emsg, emax, s, len);
    if (i - d0 < 4) { snprintf(emsg, emax, "year must be 4 or more digits: %.*s", (int)i, s); return 2; }   /* the sign shows too (CRuby) */
    comp[0] = ysign * y;
    if (i == len) return 0;                              /* a bare year is a valid time */
    bool have_time = false;
    do {
        if (i >= len || s[i] != '-') break;
        i++; if (!kiso_two(s, len, &i, &comp[1], "mon", emsg, emax)) return 2;
        if (i >= len || s[i] != '-') break;
        i++; if (!kiso_two(s, len, &i, &comp[2], "mday", emsg, emax)) return 2;
        if (i >= len || (s[i] != ' ' && s[i] != 'T')) break;
        const uint32_t tp = i + 1;                       /* start of the time part, for messages */
        if (tp >= len || !isdigit((unsigned char)s[tp])) break;
        i = tp;
        #define KISO_NOFRAC(nm) do { if (i < len && s[i] == '.') { \
            snprintf(emsg, emax, "fraction " nm " is not supported: %.*s", (int)(i + 1 - tp), s + tp); return 2; } } while (0)
        #define KISO_COLON(nm) do { if (i >= len || s[i] != ':') { \
            snprintf(emsg, emax, "missing " nm " part: %.*s", (int)((i < len ? i + 1 : len) - tp), s + tp); return 2; } i++; } while (0)
        if (!kiso_two(s, len, &i, &comp[3], "hour", emsg, emax)) return 2;
        KISO_NOFRAC("hour"); KISO_COLON("min");
        if (!kiso_two(s, len, &i, &comp[4], "min", emsg, emax)) return 2;
        KISO_NOFRAC("min"); KISO_COLON("sec");
        if (!kiso_two(s, len, &i, &comp[5], "sec", emsg, emax)) return 2;
        have_time = true;
        if (i < len && s[i] == '.') {
            i++;
            const uint32_t cap = (prec < 0 || prec > 9) ? 9u : (uint32_t)prec;
            uint32_t nd = 0; long ns = 0;
            while (nd < cap && i + nd < len && isdigit((unsigned char)s[i + nd])) { ns = ns * 10 + (s[i + nd] - '0'); nd++; }
            if (nd == 0) {
                snprintf(emsg, emax, "subsecond expected after dot: %.*s", (int)(i - tp + (i < len ? 1 : 0)), s + tp);
                return 2;
            }
            for (uint32_t k = nd; k < 9; k++) ns *= 10;
            *nsec = ns; i += nd;
            while (i < len && isdigit((unsigned char)s[i])) i++;   /* digits past the precision */
        }
        #undef KISO_NOFRAC
        #undef KISO_COLON
    } while (0);
    while (i < len && isspace((unsigned char)s[i])) i++;
    const uint32_t zs = i;
    while (i < len && !isspace((unsigned char)s[i])) i++;
    const uint32_t ze = i;
    while (i < len && isspace((unsigned char)s[i])) i++;
    if (i < len) { snprintf(emsg, emax, "can't parse at: %.*s", (int)(len - i), s + i); return 2; }
    if (ze > zs) { *zoff = zs; *zlen = ze - zs; }
    else if (!have_time) return 1;
    return 0;
}

/* Time#initialize — `super` from a Time subclass's own #initialize (Time.new on
 * a plain Time never reaches it).  A Time's whole state is ivars, so build a
 * plain one the normal way and adopt its ivars. */
static RESULT korb_m_time_initialize(CTX *c, korb_value self, korb_slice a);
static RESULT korb_m_time_init_copy(CTX *c, korb_value self, korb_slice a);
/* COKORUBY-LEGACY(m3): left: *slots++ = rest, |  slots[-1] = UNWRA;cursor-io */


static RESULT korb_m_time_new(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (UNLIKELY(korb_sub_overrides_init_p(c, self,
                                           korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4))))) {
        slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_obj_new(c, self)));   /* a Time is all ivars */
        return (KORB_PUBLISH(c, slots + 1), korb_sub_new_init(c, slots[0], a, NULL, NULL, NULL));
    }
    uint32_t n = KORB_SLICE_LEN(a);
    korb_value prec_v = KORB_NIL;
    bool prec_given = false;                               /* precision: absent = 9 digits, nil = all */
    /* A trailing Hash is keyword arguments (in:, precision:); Time.new never
     * takes a positional Hash.  Extract `in:` (a fixed zone offset) and drop the
     * hash from the positional count. */
    korb_value in_zv = KORB_NIL;
    if (n >= 1 && KORB_HASH_P(KORB_SLICE_GET(a, n - 1))) {
        /* the ABI cannot tell kwargs from a trailing positional Hash, so only a
         * hash that carries a keyword we know is treated as one */
        const KorbHash *const h = VAL2HASH(KORB_SLICE_GET(a, n - 1));
        const int32_t ix = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "in", 2)));
        if (ix >= 0) in_zv = korb_hash_pairs(h)[2 * ix + 1];
        const int32_t px = korb_hash_find(h, ID2SYM(korb_intern_lit(c->vm, "precision", 9)));
        if (px >= 0) { prec_v = korb_hash_pairs(h)[2 * px + 1]; prec_given = true; }
        if (ix >= 0 || px >= 0) n--;
    }
    const bool has_in = (in_zv != KORB_NIL);
    if (UNLIKELY(n > 7)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..7)", (unsigned)n));
    if (n == 0 && !has_in) {
        double sec; long ns; korb_time_now_parts(&sec, &ns);
        return (KORB_PUBLISH(c, slots), korb_time_make_ns(c, self, sec, ns, false));
    }
    if (n == 0) {                                            /* Time.new(in: zone) → now in that zone */
        double sec; long ns; korb_time_now_parts(&sec, &ns);
        korb_sword_t in_off; bool utcish;
        CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, in_zv, self, sec, false, &in_off, &utcish)));
        slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make_ns(c, self, sec, ns, utcish)));
        return (KORB_PUBLISH(c, slots + 3), korb_time_set_zone(c, slots[2], in_off, slots[0], slots[1]));
    }
    /* Time.new(String): a single String argument is an ISO-8601-like timestamp. */
    if (n == 1 && KORB_STRING_P(KORB_SLICE_GET(a, 0))) {
        slots[4] = KORB_SLICE_GET(a, 0);                  /* park: the coercion below dispatches */
        if (!korb_str_ascii_compat(c->vm, slots[4]))
            return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "time string should have ASCII compatible encoding"));
        long prec = prec_given ? -1 : 9;                   /* sub-second digits to keep; -1 = all */
        if (prec_v != KORB_NIL) {
            slots[5] = prec_v;
            if (!FIXNUM_P(slots[5])) {                     /* Integer only — #to_int, not #to_i */
                const uint32_t toi = korb_intern_lit(c->vm, "to_int", 6);
                if (!korb_responds_to(c, slots[5], toi))
                    return (KORB_PUBLISH(c, slots + 6), korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer",
                                      korb_coerce_name(c, slots[5])));
                slots[6] = slots[5];
                slots[5] = UNWRAP(korb_send_sp(c, slots + 7, toi, 0, 0));
            }
            prec = FIXNUM_P(slots[5]) ? (long long)FIX2LONG(slots[5]) : 9;
            if (prec < 0) prec = -1;                       /* negative: every digit, like nil (CRuby) */
        }
        korb_sword_t comp[6]; long nsec; uint32_t zs, zl; char emsg[256];
        {
            const KorbString *const str = VAL2STR(slots[4]);
            if (UNLIKELY(memchr(korb_str_ptr(str), '\0', str->len) != NULL))   /* StringValueCStr */
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "string contains null byte"));
            const int pr = korb_time_iso_parse(korb_str_ptr(str), str->len, comp, &nsec,
                                               &zs, &zl, prec, emsg, sizeof emsg);
            if (pr == 1) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "no time information"));
            if (pr != 0) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "%s", emsg));
        }
        static const char *const cname[6] = { "year", "mon", "mday", "hour", "min", "sec" };
        static const korb_sword_t clo[6] = { 0, 1, 1, 0, 0, 0 }, chi[6] = { 0, 12, 31, 24, 59, 60 };
        for (uint32_t k = 1; k < 6; k++)
            if (comp[k] < clo[k] || comp[k] > chi[k])
                return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "%s out of range", cname[k]));
        /* a zone token in the string wins over `in:` (CRuby); both go through the
         * regular zone resolution (offset / military letter / timezone object). */
        slots[0] = slots[1] = KORB_NIL;                    /* zone obj / exact offset */
        if (zl > 0) slots[5] = UNWRAP((KORB_PUBLISH(c, slots + 6), korb_str_slice_new(c, slots[4], zs, zl)));
        else slots[5] = korb_time_kw_in(c, a);             /* not in_zv: the precision's #to_int may GC */
        const bool eff_has = (slots[5] != KORB_NIL);
        korb_sword_t eff_off = 0; bool utcish = false;
        const __int128 wall = korb_time_civil(comp[0], comp, true, false, -1);
        /* digits past the nanosecond: the exact remainder (0.123456789876 → subsec 30864197469/250000000000);
         * read before korb_time_zone_arg / korb_time_make_ns, whose scratch covers slots[4] */
        int64_t rn = 0, rd = 1;
        korb_time_str_subns(korb_str_ptr(VAL2STR(slots[4])), VAL2STR(slots[4])->len, prec, &rn, &rd);
        if (eff_has) CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, slots[5], self, (double)wall, true, &eff_off, &utcish)));
        const __int128 e = eff_has ? wall - eff_off : korb_time_civil(comp[0], comp, false, false, -1);
        slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make_ns(c, self, (double)e, nsec, utcish)));
        CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_subns(c, slots[2], rn, rd)));
        CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_wide(c, slots[2], e)));
        if (eff_has) return (KORB_PUBLISH(c, slots + 3), korb_time_set_zone(c, slots[2], eff_off, slots[0], slots[1]));
        return RESULT_OK(slots[2]);
    }
    /* Time.new(y,m,d,h,min,s, utc_offset): the 7th arg (or `in:`) fixes the zone
     * offset; the components are wall-clock in that offset, epoch = timegm - off. */
    int dst_hint = -1;                                       /* a 7th :dst / :std picks the side of a repeated hour (CRuby) */
    if (n >= 7 && SYMBOL_P(KORB_SLICE_GET(a, 6))) {
        const korb_value z = KORB_SLICE_GET(a, 6);
        if (z == ID2SYM(korb_intern_lit(c->vm, "dst", 3))) dst_hint = 1;
        else if (z == ID2SYM(korb_intern_lit(c->vm, "std", 3))) dst_hint = 0;
    }
    const bool pos_off = (n >= 7 && KORB_SLICE_GET(a, 6) != KORB_NIL && dst_hint < 0);
    if (pos_off && has_in) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "timezone argument given as positional and keyword arguments"));
    if (pos_off || has_in) {
        korb_sword_t comp[6] = { 1970, 1, 1, 0, 0, 0 };
        __int128 year = 0; bool year_wide = false;
        double subsec = 0.0;                                 /* Float / Rational seconds keep their fraction */
        long exact_ns = -1; int64_t srn = 0, srd = 1;
        const korb_value rest = UNWRAP((KORB_PUBLISH(c, slots), korb_time_read_parts(c, a, (korb_sword_t)n, false, comp,
                                                            &year, &year_wide, &subsec, &exact_ns, &srn, &srd)));
        const bool has_rest = rest != KORB_NIL;
        *slots++ = rest;
        CHECK((KORB_PUBLISH(c, slots), korb_time_validate(c, comp)));
        if (!year_wide) year = comp[0];
        /* the components are wall clock in the given zone: `wall` is them read as
         * if UTC, which is both what a timezone object is handed and what a fixed
         * offset is subtracted from */
        const __int128 wall = korb_time_civil(year, comp, true, false, -1);
        korb_sword_t off; bool utcish;
        CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, pos_off ? KORB_SLICE_GET(a, 6) : korb_time_kw_in(c, a), self, (double)wall, true, &off, &utcish)));
        long nsec = exact_ns >= 0 ? exact_ns : (long)(subsec * 1e9 + 0.5);
        if (nsec < 0) nsec = 0; else if (nsec > 999999999) nsec = 999999999;
        __int128 e = wall - off;
        if (slots[1] != KORB_NIL) {
            __int128 ds;
            long dn;
            bool fits;
            if (!has_rest && srn != 0)
                slots[-1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_rat_new(c, srn, srd)));
            slots[-1] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_split_mp(c, slots[1], 1000000000,
                                                  slots[-1], -1, &ds, &dn, &fits)));
            if (!fits) return (KORB_PUBLISH(c, slots + 2), korb_raise(c, KORB_E_RANGE, 0, "time out of range"));
            dn += nsec;
            e = wall + ds + dn / 1000000000;
            nsec = dn % 1000000000;
            srn = 0;
        }
        const bool exact_rest = has_rest || slots[1] != KORB_NIL;
        slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make_ns(c, self, (double)e, nsec, utcish)));
        if (exact_rest) CHECK((KORB_PUBLISH(c, slots + 3), korb_time_store_rest(c, slots[2], slots[-1])));
        CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_subns(c, slots[2], srn, srd)));
        CHECK((KORB_PUBLISH(c, slots + 3), korb_time_set_wide(c, slots[2], e)));
        return (KORB_PUBLISH(c, slots + 3), korb_time_set_zone(c, slots[2], off, slots[0], slots[1]));
    }
    /* Plain local Time.new(y,m,...).  Reached only when no trailing kwargs Hash is
     * present (a Hash carrying `in:` took the offset path above), so `a` holds
     * exactly the positional components.  A 7th (nil zone) is not Time.local's usec. */
    return (KORB_PUBLISH(c, slots), korb_time_from_parts(c, self, n == 7 ? KORB_SLICE_MAKE(a.p, 6) : a, false, dst_hint));
}

/* ---- Time#<instance methods> ---------------------------------------------- */
static RESULT korb_time_refresh_zone(CTX *, korb_value, korb_value);

static RESULT korb_time_ensure_zone_calendar(CTX *const c, const korb_value self)
{
    const korb_value t = self;
    const korb_value exact = korb_ivar_get(c, t, korb_time_offx_sym(c->vm));
    if (!KORB_RATIONAL_P(exact)) return RESULT_OK(KORB_NIL);
    const korb_value zone = korb_ivar_get(c, t, korb_time_tz_sym(c->vm));
    const korb_value off = korb_ivar_get(c, t, korb_time_off_sym(c->vm));
    if (KORB_OBJECT_P(zone) && FIXNUM_P(off) && korb_rat_cmp(off, exact) > 0)
        return korb_time_refresh_zone(c, self, zone);
    return RESULT_OK(KORB_NIL);
}

static RESULT korb_m_time_to_i(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    /* seconds since the epoch, FLOORED (a pre-1970 stamp truncates the wrong way
     * with a plain cast: Time.at(-1.5).to_i is -2, not -1) */
    return korb_int_from_i128(c, korb_time_sec128(c, self));
}
static __attribute__((noinline, cold)) RESULT
korb_time_to_f_exact(CTX *const c, const korb_value self)
{
    const korb_value exact = UNWRAP(korb_m_time_to_r(c, self, KORB_SLICE_MAKE(NULL, 0)));
    double value;
    korb_num2dbl_conv(exact, &value);
    return korb_float_new(c, value);
}

static RESULT korb_m_time_to_f(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    const korb_value v = korb_ivar_get(c, self, korb_time_t_sym(c->vm));
    if (LIKELY(FLONUM_P(v))) return RESULT_OK(v);
    if (UNLIKELY(KORB_ARRAY_P(v))) return korb_time_to_f_exact(c, self);
    return korb_float_new(c, KORB_FLOAT_P(v) ? korb_float_val(v) : korb_time_epoch_nonfloat(v));
}
#define TIME_COMPONENT(name, field, adj) \
    static RESULT korb_m_time_##name(CTX *c, korb_value self, korb_slice a) { \
        (void)a; struct tm tm; korb_time_tm(c, self, &tm); \
        return RESULT_OK(LONG2FIX(tm.field + (adj))); }
static RESULT korb_m_time_year(CTX *c, korb_value self, korb_slice a) {
    (void)a; struct tm tm; __int128 cyc; korb_time_tmx(c, self, &tm, &cyc);
    return korb_int_from_i128(c, korb_tm_year(&tm, cyc));
}
TIME_COMPONENT(mon,   tm_mon,  1)
TIME_COMPONENT(mday,  tm_mday, 0)
TIME_COMPONENT(hour,  tm_hour, 0)
TIME_COMPONENT(min,   tm_min,  0)
TIME_COMPONENT(sec,   tm_sec,  0)
static RESULT korb_m_time_wday(CTX *const c, const korb_value self, const korb_slice a)
{
    (void)a;
    CHECK(korb_time_ensure_zone_calendar(c, self));
    struct tm tm;
    korb_time_tm(c, self, &tm);
    return RESULT_OK(LONG2FIX(tm.tm_wday));
}
static RESULT korb_m_time_yday(CTX *const c, const korb_value self, const korb_slice a)
{
    (void)a;
    CHECK(korb_time_ensure_zone_calendar(c, self));
    struct tm tm;
    korb_time_tm(c, self, &tm);
    return RESULT_OK(LONG2FIX(tm.tm_yday + 1));
}
static RESULT korb_m_time_usec(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    return RESULT_OK(LONG2FIX(korb_time_nsec_of(c, self) / 1000));   /* microseconds (truncated) */
}
/* Time#nsec / #tv_nsec — the nanosecond part (0..999_999_999). */
static RESULT korb_m_time_nsec(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    return RESULT_OK(LONG2FIX(korb_time_nsec_of(c, self)));
}
/* Time#subsec → the fractional second as a Rational (nsec/1e9), or 0. */
/* base + @__subns / 10**9 (Rational arithmetic, which may need Bignums) */
static RESULT korb_time_add_subns(CTX *const c, const korb_value self, const korb_value base) {
    korb_value sv[1];
    const korb_value rest = korb_time_subns(c, self);
    if (rest == KORB_NIL) return RESULT_OK(base);
    sv[0] = base;
    const korb_value subsec = UNWRAP(korb_rat_arith(c, rest, LONG2FIX(1000000000), 3));
    return korb_rat_arith(c, sv[0], subsec, 0);
}
static RESULT korb_m_time_subsec(CTX *c, korb_value self, korb_slice a) {
    (void)a; const long ns = korb_time_nsec_of(c, self);
    const korb_value base = ns == 0 ? LONG2FIX(0) : UNWRAP(korb_rat_new(c, ns, 1000000000));
    return korb_time_add_subns(c, self, base);
}
/* Time#to_r → the epoch as a Rational: seconds + nsec/1e9. */
static RESULT korb_m_time_to_r(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[2];
    (void)a; const korb_value t = self;
    const __int128 sec = korb_time_sec128(c, t);           /* floored: -1.5 is -2 + 1/2 */
    korb_value base;
    if (LIKELY(sec > -9000000000LL && sec < 9000000000LL))
        base = UNWRAP(korb_rat_new(c, (korb_sword_t)(sec * 1000000000 + korb_time_nsec_of(c, t)), 1000000000));
    else {                                                 /* sec + nsec/10**9 in Integer / Rational arithmetic */
        const long ns = korb_time_nsec_of(c, t);
        sv[0] = UNWRAP(korb_int_from_i128(c, sec));
        if (ns == 0) {                                     /* still a Rational (n/1), as the near-epoch path answers */
            base = UNWRAP(korb_rat_new_v(c, sv[0], LONG2FIX(1)));
        } else {
            sv[1] = UNWRAP(korb_rat_new(c, ns, 1000000000));
            base = UNWRAP(korb_send(c, sv[0], korb_intern_lit(c->vm, "+", 1), 0, 1, &sv[1]));
        }
    }
    return korb_time_add_subns(c, self, base);
}
static RESULT korb_m_time_utc_q(CTX *c, korb_value self, korb_slice a) {
    (void)a; return RESULT_OK(korb_time_is_utc(c, self) ? KORB_TRUE : KORB_FALSE);
}
/* COKORUBY-LEGACY(m3): cursor-io */

/* getlocal / localtime: with no argument the process time zone renders the
 * instant; with a utc_offset ("+09:00" or seconds) the result carries that fixed
 * offset instead, the same representation Time.new(..., utc_offset) produces. */
/* Carry the source's exact nanoseconds to a Time built for the SAME instant
 * (zone changes only) — the double epoch alone would round them. */
static RESULT korb_time_copy_nsec(CTX *c, korb_value src, korb_value dst) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    slots[0] = korb_ivar_get(c, src, korb_time_subns_sym(c->vm));   /* rooted: the first set may move src */
    slots[1] = korb_ivar_get(c, src, korb_time_wsec_sym(c->vm));
    const korb_value ns = korb_ivar_get(c, src, korb_time_ns_sym(c->vm));
    if (ns != KORB_NIL) CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, dst, korb_time_ns_sym(c->vm), ns)));
    if (slots[0] != KORB_NIL) CHECK((KORB_PUBLISH(c, slots + 2), korb_time_store_rest(c, dst, slots[0])));
    if (slots[1] != KORB_NIL) CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, dst, korb_time_wsec_sym(c->vm), slots[1])));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_time_getutc(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[1];
    (void)a; const korb_value t = self;
    sv[0] = UNWRAP(korb_time_make(c, korb_class_obj_of(c, t), korb_time_epoch(c, t), true));
    CHECK(korb_time_copy_nsec(c, self, sv[0]));
    return RESULT_OK(sv[0]);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_time_getlocal(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    const korb_value t = self;
    const double e = korb_time_epoch(c, t);
    const korb_value cls = korb_class_obj_of(c, t);
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) {
        korb_sword_t off; bool utcish;
        CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, KORB_SLICE_GET(a, 0), self, e, false, &off, &utcish)));
        /* re-read the class: resolving the zone dispatches, i.e. it can move objects */
        slots[2] = UNWRAP((KORB_PUBLISH(c, slots + 2), korb_time_make(c, korb_class_obj_of(c, self), e, utcish)));
        CHECK((KORB_PUBLISH(c, slots + 3), korb_time_copy_nsec(c, self, slots[2])));
        return (KORB_PUBLISH(c, slots + 3), korb_time_set_zone(c, slots[2], off, slots[0], slots[1]));
    }
    tzset();                                  /* #getlocal with no zone means TZ as it is now */
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_time_make(c, cls, e, false)));
    CHECK((KORB_PUBLISH(c, slots + 1), korb_time_copy_nsec(c, self, slots[0])));
    return RESULT_OK(slots[0]);
}
/* A Time derived from another (arithmetic, round/floor/ceil): `cls`'s instance
 * (KORB_NIL = the source's own class) with the source's UTC flag and zone.
 * CRuby keeps the utc_offset across `t + 10`, so the zone ivars are carried
 * over; each is re-read right before its (GC-point) set. */
static RESULT korb_time_derive(CTX *c, korb_value src, double epoch, korb_value cls)
{
    korb_value sv[1];
    if (cls == KORB_NIL) cls = korb_class_obj_of(c, src);
    const double src_epoch = korb_time_epoch(c, src);
    sv[0] = UNWRAP(korb_time_make(c, cls, epoch, korb_time_is_utc(c, src)));
    const korb_value nt = sv[0];
    /* A whole-second shift (or none — #getlocal / #getutc) leaves the sub-second
     * part untouched, so carry the exact nanoseconds over instead of letting
     * them be re-derived from the double epoch (which rounds). */
    if (epoch - src_epoch == floor(epoch - src_epoch)) {
        const korb_value ns = korb_ivar_get(c, src, korb_time_ns_sym(c->vm));
        if (ns != KORB_NIL) CHECK(korb_ivar_set(c, nt, korb_time_ns_sym(c->vm), ns));
    }
    const korb_value zsym[3] = { korb_time_off_sym(c->vm), korb_time_tz_sym(c->vm), korb_time_offx_sym(c->vm) };
    for (uint32_t i = 0; i < 3; i++) {
        const korb_value v = korb_ivar_get(c, src, zsym[i]);
        if (v != KORB_NIL) CHECK(korb_ivar_set(c, nt, zsym[i], v));
    }
    return RESULT_OK(nt);
}
/* COKORUBY-LEGACY(m3): cursor-io */


/* Time#localtime([zone]) / #gmtime / #utc — unlike the get* variants these
 * convert the receiver in place and return it.  Frozen is only an error when the
 * zone would actually change (CRuby lets a no-op through). */
static RESULT korb_m_time_localtime_bang(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    do { KORB_PUBLISH(c, slots); KORB_ARGC_CHECK(c, KORB_SLICE_LEN(a), 0, 1); } while (0);
    const bool have_arg = KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL;
    korb_sword_t off = 0; bool utcish = false;
    if (have_arg) {
        const double e = korb_time_epoch(c, self);
        CHECK((KORB_PUBLISH(c, slots), korb_time_zone_arg(c, KORB_SLICE_GET(a, 0), self, e, false, &off, &utcish)));
    }
    /* already in that zone → no change, so a frozen receiver is fine */
    korb_sword_t cur; const bool had = korb_time_fixed_off(c, self, &cur);
    const bool was_utc = korb_time_is_utc(c, self);
    if (have_arg ? (had && cur == off && was_utc == utcish)
                 : (!had && !was_utc)) return RESULT_OK(self);
    if (!have_arg && KORB_OBJECT_P(korb_ivar_get(c, self, korb_time_tz_sym(c->vm))))
        return RESULT_OK(self);
    do { KORB_PUBLISH(c, slots + 2); KORB_CHECK_FROZEN(c, self); } while (0);
    const korb_ref t = KORB_REF_AT(&self);   /* cokoruby: self is a C local; nothing moves */
    CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, KORB_REF_GET(t), korb_time_utc_sym(c->vm), utcish ? KORB_TRUE : KORB_FALSE)));
    if (have_arg) return (KORB_PUBLISH(c, slots + 2), korb_time_set_zone(c, KORB_REF_GET(t), off, slots[0], slots[1]));
    /* no argument: back to the process time zone — drop any fixed offset */
    tzset();                                    /* adopt TZ as it is *now* (see korb_time_make) */
    CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, KORB_REF_GET(t), korb_time_off_sym(c->vm), KORB_NIL)));
    CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, KORB_REF_GET(t), korb_time_tz_sym(c->vm), KORB_NIL)));
    CHECK((KORB_PUBLISH(c, slots + 2), korb_ivar_set(c, KORB_REF_GET(t), korb_time_offx_sym(c->vm), KORB_NIL)));
    return RESULT_OK(KORB_REF_GET(t));
}
/* Time#utc / #gmtime — convert the receiver to UTC in place. */
static RESULT korb_m_time_utc_bang(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    if (korb_time_is_utc(c, self)) return RESULT_OK(self);
    KORB_CHECK_FROZEN(c, self);
    CHECK(korb_ivar_set(c, self, korb_time_utc_sym(c->vm), KORB_TRUE));
    CHECK(korb_ivar_set(c, self, korb_time_off_sym(c->vm), KORB_NIL));
    CHECK(korb_ivar_set(c, self, korb_time_tz_sym(c->vm), KORB_NIL));
    CHECK(korb_ivar_set(c, self, korb_time_offx_sym(c->vm), KORB_NIL));
    return RESULT_OK(self);
}

/* Split an addend into whole seconds + nanoseconds, exactly.  A Float is read
 * as its true binary value (0.7 is 0.699999999999999956, so 699_999_999 ns) and
 * a Rational keeps its exact fraction, which is what CRuby's Time arithmetic
 * does; both floor toward -infinity so the ns part stays in 0..999_999_999. */
static bool korb_time_split_delta(CTX *c, korb_value o, korb_sword_t *sec, korb_sword_t *ns, int sign) {
    if (FIXNUM_P(o)) { *sec = sign * FIX2LONG(o); *ns = 0; return true; }
    if (KORB_RATIONAL_P(o) && (!FIXNUM_P(VAL2RAT(o)->num) || !FIXNUM_P(VAL2RAT(o)->den))) {   /* Bignum parts: exact through mpz */
        __int128 tt; int64_t xn, xd;
        if (!korb_exact_ns(o, 1000000000, &tt, &xn, &xd)) return false;
        if (sign < 0) tt = -tt - (xn != 0);
        __int128 q = tt / 1000000000, r = tt % 1000000000;
        if (r < 0) { q -= 1; r += 1000000000; }
        if (q < INT64_MIN || q > INT64_MAX) return false;
        *sec = (korb_sword_t)q; *ns = (korb_sword_t)r;
        return true;
    }
    if (KORB_RATIONAL_P(o)) {
        const korb_value nv = VAL2RAT(o)->num, dv = VAL2RAT(o)->den;
        if (!FIXNUM_P(nv) || !FIXNUM_P(dv)) return false;
        const korb_sword_t n = sign * FIX2LONG(nv), d = FIX2LONG(dv);
        korb_sword_t q = n / d, r = n % d;
        if (r < 0) { q -= 1; r += d; }                 /* floor division */
        *sec = q;
        *ns = (korb_sword_t)((__int128)r * 1000000000 / d);
        return true;
    }
    double dd = 0;
    if (!korb_num_to_d(o, &dd)) return false;   /* the caller retries via #to_r */
    if (!isfinite(dd)) return false;
    dd *= sign;                                        /* negate BEFORE flooring */
    const double fl = floor(dd);
    if (fl < -9.2e18 || fl > 9.2e18) return false;
    *sec = (korb_sword_t)fl;
    /* long double keeps enough bits that 0.7 stays 0.6999999999999999556 and
     * truncates to 699_999_999 ns, as CRuby's exact Rational conversion does. */
    *ns = (korb_sword_t)(((long double)dd - (long double)fl) * 1000000000.0L);
    if (*ns > 999999999) *ns = 999999999;
    return true;
}

static __attribute__((noinline, cold)) bool korb_time_wide_float_delta(const korb_value v) {
    return KORB_FLOAT_P(v) && fabs(korb_float_val(v)) < 0x1p126;
}

/* An addend must fit the whole-second representation. */
static bool korb_time_delta_ok(CTX *c, korb_value o) {
    korb_sword_t s, n;
    if (korb_time_split_delta(c, o, &s, &n, 1)) return true;
    __int128 dt; int64_t rn, rd;
    if (KORB_BIGNUM_P(o) || KORB_RATIONAL_P(o))
        return korb_exact_ns(o, 1000000000, &dt, &rn, &rd);
    return korb_time_wide_float_delta(o);
}

static __attribute__((noinline, cold)) RESULT
korb_time_refresh_zone(CTX *c, korb_value t, const korb_value tz)
{
    korb_value sv[1];
    const __int128 sec = korb_time_sec128(c, t);
    korb_sword_t off = 0;
    bool handled = false;
    sv[0] = UNWRAP(korb_tz_convert(c, tz, sec, false, &off, &handled));
    if (handled) {
        const korb_value off_sym = korb_time_off_sym(c->vm), sym = korb_time_offx_sym(c->vm);
        KorbObject *const obj = VAL2OBJ(t);
        if (UNLIKELY(obj->head.flags & KORB_FL_FROZEN)) {
            /* Calendar refresh can replace the two cached offsets of a frozen Time. */
            const int32_t oi = korb_shape_index(c->vm, obj->shape_id, SYM2ID(off_sym));
            const int32_t xi = korb_shape_index(c->vm, obj->shape_id, SYM2ID(sym));
            if (oi >= 0 && xi >= 0) {
                korb_ivar_store_at(c, obj, (uint32_t)oi, LONG2FIX(off));
                korb_ivar_store_at(c, obj, (uint32_t)xi, sv[0]);
            }
            return RESULT_OK(KORB_NIL);
        }
        CHECK(korb_ivar_set(c, t, off_sym, LONG2FIX(off)));
        if (sv[0] != KORB_NIL || korb_ivar_get(c, t, sym) != KORB_NIL)
            CHECK(korb_ivar_set(c, t, sym, sv[0]));
    }
    return RESULT_OK(KORB_NIL);
}

static RESULT korb_time_shift_result(CTX *const c, korb_value *slots, const korb_ref self,
                                     const __int128 wsec, const long nsec, const korb_value rest)
{
    const double epoch = (double)wsec + (double)nsec / 1e9;
    const bool has_rest = rest != KORB_NIL;
    if (has_rest) *slots++ = rest;
    slots[0] = UNWRAP((KORB_PUBLISH(c, slots), korb_time_derive(c, KORB_REF_GET(self), epoch,
                                       korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4)))));
    CHECK((KORB_PUBLISH(c, slots + 1), korb_ivar_set(c, slots[0], korb_time_ns_sym(c->vm), LONG2FIX(nsec))));
    if (has_rest) CHECK((KORB_PUBLISH(c, slots + 1), korb_time_store_rest(c, slots[0], slots[-1])));
    CHECK((KORB_PUBLISH(c, slots + 1), korb_time_set_wide(c, slots[0], wsec)));
    const korb_value tz = korb_ivar_get(c, slots[0], korb_time_tz_sym(c->vm));
    if (UNLIKELY(KORB_OBJECT_P(tz)) && !korb_time_is_utc(c, slots[0]))
        CHECK((KORB_PUBLISH(c, slots + 1), korb_time_refresh_zone(c, slots[0], tz)));
    return RESULT_OK(slots[0]);
}

static __attribute__((noinline, cold)) RESULT
korb_time_shift_exact(CTX *const c, korb_value *const slots, const korb_ref self,
                      const korb_value delta, const int sign, const korb_value rest)
{
    const korb_value t = KORB_REF_GET(self);
    const __int128 sec = korb_time_sec128(c, t);
    const long nsec = korb_time_nsec_of(c, t);
    __int128 ds;
    long dn;
    bool fits;
    const korb_value fraction = UNWRAP((KORB_PUBLISH(c, slots), korb_time_split_mp(c, delta, 1000000000,
                                                         rest, sign, &ds, &dn, &fits)));
    if (!fits) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_RANGE, 0, "time out of range"));
    dn += nsec;
    return korb_time_shift_result(c, slots, self, sec + ds + dn / 1000000000,
                                  dn % 1000000000, fraction);
}

/* self ± delta with the sub-second part carried exactly. */
static RESULT korb_time_shift(CTX *c, korb_value *slots, korb_ref self, korb_value o, int sign) {
    korb_sword_t dsec = 0, dns = 0;
    const bool split_ok = korb_time_split_delta(c, o, &dsec, &dns, sign);
    const korb_value t = KORB_REF_GET(self);
    __int128 dt;
    int64_t dn_ = 0, dd_ = 1;
    korb_sword_t nsec;
    __int128 wsec = 0;                                   /* exact whole seconds, when known */
    const bool exact = korb_exact_ns(o, 1000000000, &dt, &dn_, &dd_);
    const korb_value rest = korb_time_subns(c, t);
    if (UNLIKELY(rest != KORB_NIL || dn_ != 0 || dd_ == 0))
        return korb_time_shift_exact(c, slots, self, o, sign, rest);
    if (exact && dt > -((__int128)1 << 100) && dt < ((__int128)1 << 100)) {
        if (sign < 0) dt = -dt;
        __int128 dq = dt / 1000000000, dr = dt % 1000000000;
        if (dr < 0) { dq -= 1; dr += 1000000000; }
        const __int128 ns2 = (__int128)korb_time_nsec_of(c, t) + dr;   /* in [0, 2e9) */
        wsec = korb_time_sec128(c, t) + dq + ns2 / 1000000000;
        nsec = (korb_sword_t)(ns2 % 1000000000);
    } else if (UNLIKELY(!split_ok)) {
        return korb_time_shift_exact(c, slots, self, o, sign, rest);
    } else {
        const double src = korb_time_epoch(c, t);
        const korb_value nsv = korb_ivar_get(c, t, korb_time_ns_sym(c->vm));
        korb_sword_t sns = FIXNUM_P(nsv) ? FIX2LONG(nsv)
                                         : (korb_sword_t)((src - floor(src)) * 1000000000.0 + 0.5);
        nsec = sns + dns;
        korb_sword_t carry = 0;
        while (nsec < 0)          { nsec += 1000000000; carry -= 1; }
        while (nsec > 999999999)  { nsec -= 1000000000; carry += 1; }
        wsec = korb_time_sec128(c, t) + dsec + carry;
    }
    return korb_time_shift_result(c, slots, self, wsec, nsec, KORB_NIL);
}
/* rb_respond_to (include_all = false): an overridden #respond_to? / #respond_to_missing? is asked with one argument */
static bool korb_ary_respond_to_pub(CTX *c, korb_value *selfp, uint32_t mid);   /* fwd (array.c) */
static bool korb_time_rb_respond_to(CTX *c, korb_value *const vp, const uint32_t mid) {
    return korb_respond_to_p(c, vp, mid);   /* public only: a private #to_int does not make a number */
}
/* CRuby's num_exact for Time#+ / #-: #to_r (rb_check_funcall) counts only from an object that also answers #to_int
 * (rb_respond_to), else #to_int itself.  The exact number, or KORB_UNDEF.  slots needs >= 4 free cells. */
static RESULT korb_time_num_exact(CTX *c, const korb_value cand) {
    korb_value sv[2];
    const uint32_t to_r = korb_intern_lit(c->vm, "to_r", 4), to_int = korb_intern_lit(c->vm, "to_int", 6);
    sv[0] = cand;
    if (korb_responds_to_coerce_p(c, &sv[0], to_r)) {
        const RESULT rr = korb_send_impl(c, sv[0], to_r, 0, 0, NULL, NULL, NULL, NULL);
        if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
        sv[1] = rr.value;
        const bool exact = KORB_INTEGER_P(sv[1]) || KORB_RATIONAL_P(sv[1]);
        if (korb_time_rb_respond_to(c, &sv[0], to_int) && exact && korb_time_delta_ok(c, sv[1])) return RESULT_OK(sv[1]);
        return RESULT_OK(KORB_UNDEF);                   /* #to_r answered: no #to_int fallback (num_exact) */
    }
    if (korb_time_rb_respond_to(c, &sv[0], to_int)) {
        const RESULT ir = korb_send_impl(c, sv[0], to_int, 0, 0, NULL, NULL, NULL, NULL);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        if (KORB_INTEGER_P(ir.value)) return RESULT_OK(ir.value);
    }
    return RESULT_OK(KORB_UNDEF);
}
/* COKORUBY-LEGACY(m3): calls-core:korb_time_shift;left:me_shift(c, slots + 1, self,  | me_shift(c, slots, self, o, + */

static RESULT korb_m_time_plus(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(KORB_OBJECT_P(o) && korb_ivar_get(c, o, korb_time_t_sym(c->vm)) != KORB_NIL))
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "time + time?"));   /* Time + Time is invalid */
    if (UNLIKELY(!korb_time_delta_ok(c, o))) {
        const RESULT er = (KORB_PUBLISH(c, slots), korb_time_num_exact(c, o));
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        if (er.value != KORB_UNDEF) {
            slots[0] = er.value;
            return korb_time_shift(c, slots + 1, KORB_REF_AT(&self), slots[0], +1);
        }
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number", korb_coerce_name(c, KORB_SLICE_GET(a, 0))));   /* String / non-Numeric */
    }
    return korb_time_shift(c, slots, KORB_REF_AT(&self), o, +1);
}
static __attribute__((noinline, cold)) RESULT
korb_time_minus_exact(CTX *const c, const korb_value self, const korb_value other)
{
    korb_value sv[2];
    sv[0] = other;
    sv[1] = UNWRAP(korb_m_time_to_r(c, self, KORB_SLICE_MAKE(NULL, 0)));
    sv[0] = UNWRAP(korb_m_time_to_r(c, sv[0], KORB_SLICE_MAKE(NULL, 0)));
    const korb_value exact = UNWRAP(korb_rat_arith(c, sv[1], sv[0], 1));
    const korb_value den = VAL2RAT(exact)->den;
    double value;
    /* CRuby converts integer nanoseconds before scaling when the two rests cancel. */
    if (FIXNUM_P(den) && 1000000000 % FIX2LONG(den) == 0) {
        const korb_value ns = UNWRAP(korb_int_arith(c, VAL2RAT(exact)->num,
                                                    LONG2FIX(1000000000 / FIX2LONG(den)), 2, 0));
        korb_num_to_d(ns, &value);
        value /= 1e9;
    } else {
        korb_num2dbl_conv(exact, &value);
    }
    return korb_float_new(c, value);
}
/* COKORUBY-LEGACY(m3): calls-core:korb_time_shift;left:me_shift(c, slots + 1, self,  | me_shift(c, slots, self, o, - */


static RESULT korb_m_time_minus(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    const korb_value t = self;
    const korb_value o = KORB_SLICE_GET(a, 0);
    const korb_value ov = KORB_OBJECT_P(o) ? korb_ivar_get(c, o, korb_time_t_sym(c->vm)) : KORB_NIL;
    if (ov != KORB_NIL) {  /* Time - Time → seconds (Float) */
        const korb_value tv = korb_ivar_get(c, t, korb_time_t_sym(c->vm));
        const bool tf = KORB_FLOAT_P(tv), of = KORB_FLOAT_P(ov);
        if (UNLIKELY((!tf && KORB_ARRAY_P(tv)) || (!of && KORB_ARRAY_P(ov))))
            return (KORB_PUBLISH(c, slots), korb_time_minus_exact(c, self, o));
        const double te = LIKELY(tf) ? korb_float_val(tv) : korb_time_epoch_nonfloat(tv);
        const double oe = LIKELY(of) ? korb_float_val(ov) : korb_time_epoch_nonfloat(ov);
        const long tn = korb_time_nsec_of(c, t), on = korb_time_nsec_of(c, o);
        const __int128 ts = LIKELY(fabs(te) < KORB_TIME_WIDE) ? korb_time_sec128_ns(te, tn)
                                                            : korb_time_sec128_wide(c, t, te);
        const __int128 os = LIKELY(fabs(oe) < KORB_TIME_WIDE) ? korb_time_sec128_ns(oe, on)
                                                            : korb_time_sec128_wide(c, o, oe);
        const __int128 dsec = ts - os;
        const int64_t dns = (int64_t)tn - on;
        /* CRuby converts the integer nanoseconds to Float before dividing. */
        if (dsec > -9000000000LL && dsec < 9000000000LL)
            return (KORB_PUBLISH(c, slots), korb_float_new(c, (double)((int64_t)dsec * 1000000000 + dns) / 1e9));
        if (dsec > -((__int128)1 << 96) && dsec < ((__int128)1 << 96))
            return (KORB_PUBLISH(c, slots), korb_float_new(c, (double)(dsec * 1000000000 + dns) / 1e9));
        return (KORB_PUBLISH(c, slots), korb_float_new(c, (double)dsec + (double)dns / 1e9));
    }
    if (UNLIKELY(!korb_time_delta_ok(c, o))) {
        /* a Numeric that is not one of ours converts through #to_r; a String or
         * a plain object has no exact value (CRuby: TypeError) */
        const RESULT er = (KORB_PUBLISH(c, slots), korb_time_num_exact(c, o));
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        if (er.value != KORB_UNDEF) {
            slots[0] = er.value;
            return korb_time_shift(c, slots + 1, KORB_REF_AT(&self), slots[0], -1);
        }
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "can't convert %s into an exact number", korb_coerce_name(c, KORB_SLICE_GET(a, 0))));   /* the probes may GC */
    }
    return korb_time_shift(c, slots, KORB_REF_AT(&self), o, -1);
}
/* Time#<=> with a non-Time: CRuby asks the OTHER object (`other <=> self`) and
 * inverts its sign — that is how a Time-like duck type compares. */
/* Time.allocate on either side of ==, eql?, <=> raises TypeError (cold: only reached when an operand lacks @__t) */
static __attribute__((noinline, cold)) RESULT
korb_time_uninit_chk(CTX *const c, const korb_value self, const korb_value o)
{
    const korb_value tsym = korb_time_t_sym(c->vm);
    if (korb_ivar_get(c, self, tsym) == KORB_NIL)
        return korb_raise(c, KORB_E_TYPE, 0, "uninitialized %s", korb_coerce_name(c, self));
    if (KORB_OBJECT_P(o) && korb_ivar_get(c, o, tsym) == KORB_NIL &&
        korb_kind_of_p(c, o, korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4))))
        return korb_raise(c, KORB_E_TYPE, 0, "uninitialized %s", korb_coerce_name(c, o));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_time_cmp_other(CTX *c, korb_value self, korb_value o) {
    korb_value sv[3];
    const uint32_t cmp = korb_intern_lit(c->vm, "<=>", 3);
    sv[0] = o;
    if (!korb_responds_to_coerce_p(c, &sv[0], cmp)) return RESULT_OK(KORB_NIL);   /* a delegator via respond_to_missing?; an Integer's <=> runs the coerce probe on self, as CRuby's rb_invcmp does */
    sv[1] = self;
    RESULT r = korb_send(c, sv[0], cmp, 0, 1, &sv[1]);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (r.value == KORB_NIL) return RESULT_OK(KORB_NIL);
    sv[0] = r.value;                               /* park below the cursor: the > dispatch runs Ruby */
    sv[1] = sv[0]; sv[2] = LONG2FIX(0);      /* (other <=> self) > 0 → self is smaller */
    RESULT gt = korb_send(c, sv[1], korb_intern_lit(c->vm, ">", 1), 0, 1, &sv[2]);
    if (UNLIKELY(gt.state != KORB_NORMAL)) return gt;
    if (KORB_TRUTHY(gt.value)) return RESULT_OK(LONG2FIX(-1));
    sv[1] = sv[0]; sv[2] = LONG2FIX(0);      /* re-read the parked comparison result */
    RESULT lt = korb_send(c, sv[1], korb_intern_lit(c->vm, "<", 1), 0, 1, &sv[2]);
    if (UNLIKELY(lt.state != KORB_NORMAL)) return lt;
    if (KORB_TRUTHY(lt.value)) return RESULT_OK(LONG2FIX(1));
    return RESULT_OK(LONG2FIX(0));
}
static int korb_time_subns_cmp(CTX *const c, const korb_value x, const korb_value y) {
    const korb_value l = korb_time_subns(c, x), r = korb_time_subns(c, y);
    if (l == r) return 0;
    if (l == KORB_NIL) return -1;
    if (r == KORB_NIL) return 1;
    return korb_rat_cmp(l, r);
}
static RESULT korb_m_time_cmp(CTX *c, korb_value self, korb_slice a) {
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_OBJECT_P(o) || korb_ivar_get(c, o, korb_time_t_sym(c->vm)) == KORB_NIL) {
        CHECK(korb_time_uninit_chk(c, self, o));
        return korb_time_cmp_other(c, self, o);
    }
    if (UNLIKELY(korb_ivar_get(c, self, korb_time_t_sym(c->vm)) == KORB_NIL)) CHECK(korb_time_uninit_chk(c, self, o));
    const double x = korb_time_epoch(c, self), y = korb_time_epoch(c, o);
    if (x != y && fabs(x - y) > 1.0) return RESULT_OK(LONG2FIX(x < y ? -1 : 1));
    {   /* within a second the double may round X.999999999 up to X+1: the exact whole seconds decide */
        const __int128 xs = korb_time_sec128(c, self), ys = korb_time_sec128(c, o);
        if (xs != ys) return RESULT_OK(LONG2FIX(xs < ys ? -1 : 1));
    }
    const long xn = korb_time_nsec_of(c, self), yn = korb_time_nsec_of(c, o);
    if (xn != yn) return RESULT_OK(LONG2FIX(xn < yn ? -1 : 1));
    return RESULT_OK(LONG2FIX(korb_time_subns_cmp(c, self, o)));
}
static RESULT korb_m_time_eql(CTX *c, korb_value self, korb_slice a) {
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_OBJECT_P(o) || korb_ivar_get(c, o, korb_time_t_sym(c->vm)) == KORB_NIL) {
        CHECK(korb_time_uninit_chk(c, self, o));
        return RESULT_OK(KORB_FALSE);
    }
    if (UNLIKELY(korb_ivar_get(c, self, korb_time_t_sym(c->vm)) == KORB_NIL)) CHECK(korb_time_uninit_chk(c, self, o));
    /* the epoch double loses sub-second bits for present-day stamps, so the
     * exact @__ns decides ties */
    if (korb_time_epoch(c, self) != korb_time_epoch(c, o)) return RESULT_OK(KORB_FALSE);
    if (UNLIKELY(fabs(korb_time_epoch(c, o)) >= KORB_TIME_WIDE) && korb_time_sec128(c, self) != korb_time_sec128(c, o))
        return RESULT_OK(KORB_FALSE);
    return RESULT_OK(korb_time_nsec_of(c, self) == korb_time_nsec_of(c, o) &&
                     korb_time_subns_cmp(c, self, o) == 0 ? KORB_TRUE : KORB_FALSE);
}
/* Time#== is Comparable's: a non-Time is equal when `<=>` (asked of it, inverted) says 0 — ActiveSupport's
 * TimeWithZone; an exception from it propagates (CRuby) */
static RESULT korb_m_time_eq_plain(CTX *, korb_value, korb_slice);

static __attribute__((noinline, cold)) RESULT
korb_time_eq_subclass(CTX *const c, const korb_value self,
                      const korb_slice a, const korb_value klass)
{
    const korb_value t = self, o = KORB_SLICE_GET(a, 0);
    if (t == o) return RESULT_OK(KORB_TRUE);
    const uint32_t mid = korb_intern_lit(c->vm, "<=>", 3);
    const struct korb_method *const cmp = korb_class_find_method(klass, mid, NULL);
    if (cmp != NULL && cmp->kind == KORB_METHOD_CFUNC && korb_method_cfn(cmp) == (void (*)(void))korb_m_time_cmp)
        return korb_m_time_eq_plain(c, self, a);
    return korb_m_cmpbl_eq(c, self, a);
}

static RESULT korb_m_time_eq_plain(CTX *c, korb_value self, korb_slice a) {
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_OBJECT_P(o) || korb_ivar_get(c, o, korb_time_t_sym(c->vm)) == KORB_NIL) {
        CHECK(korb_time_uninit_chk(c, self, o));
        if (!AROH_IS_GC_OBJECT(o)) return RESULT_OK(KORB_FALSE);   /* an immediate has no <=> with a Time */
        const RESULT r = korb_time_cmp_other(c, self, o);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (FIXNUM_P(r.value)) return RESULT_OK(r.value == LONG2FIX(0) ? KORB_TRUE : KORB_FALSE);
        if (KORB_FLOAT_P(r.value)) return RESULT_OK(korb_float_val(r.value) == 0.0 ? KORB_TRUE : KORB_FALSE);
        return RESULT_OK(KORB_FALSE);
    }
    return korb_m_time_eql(c, self, a);
}
static RESULT korb_m_time_eq(CTX *const c, const korb_value self, const korb_slice a) {
    const korb_value klass = korb_hdr_klass(self);
    /* Among Time receivers, only Time itself directly inherits Object. */
    const struct korb_vm *const vm = c->vm;
    if (UNLIKELY(VAL2CLASS(klass)->superclass != vm->const_vals[vm->class_obj_idx[KORB_C_OBJECT]]))
        return korb_time_eq_subclass(c, self, a, klass);
    return korb_m_time_eq_plain(c, self, a);
}
/* %Y as CRuby writes it: at least 4 digits after the sign by default (-0001,
 * 0005), else the width counts the sign; '0' pads after it, '_' before, '-' not
 * at all.  libc's %Y does not pad (year 5 → "5"). */
static void korb_i128_str(__int128 v, char *buf, size_t sz);
static void korb_year_str(char *buf, size_t sz, __int128 y, int width, char pad, bool dash) {
    char d[48]; korb_i128_str(y < 0 ? -y : y, d, sizeof d); const int nl = (int)strlen(d);
    const int body = nl + (y < 0 ? 1 : 0);
    const int wd = dash ? 0 : (width >= 0 ? width : (y < 0 ? 5 : 4));
    const char pc = pad ? pad : '0';
    size_t o = 0;
    for (int k = body; pc == ' ' && k < wd && o + 1 < sz; k++) buf[o++] = ' ';
    if (y < 0 && o + 1 < sz) buf[o++] = '-';
    for (int k = body; pc == '0' && k < wd && o + 1 < sz; k++) buf[o++] = '0';
    for (int k = 0; k < nl && o + 1 < sz; k++) buf[o++] = d[k];
    buf[o] = '\0';
}
/* the ISO 8601 week-based year of the date in tm (its calendar year y): the year of that week's Thursday */
static __int128 korb_iso_year(const struct tm *const tm, const __int128 y) {
    const int thu = tm->tm_yday - (tm->tm_wday + 6) % 7 + 3;
    const bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    return thu < 0 ? y - 1 : thu >= (leap ? 366 : 365) ? y + 1 : y;
}
/* strftime(3) with each %Y replaced by korb_year_str's */
static size_t korb_strftime_y(char *out, size_t sz, const char *fmt, const struct tm *tm, const __int128 cyc) {
    char f2[128], yb[48]; size_t o = 0;
    korb_year_str(yb, sizeof yb, korb_tm_year(tm, cyc), -1, 0, false);
    for (const char *p = fmt; *p && o + 1 < sizeof f2; p++) {
        if (p[0] == '%' && p[1] == 'Y') { for (const char *q = yb; *q && o + 1 < sizeof f2; q++) f2[o++] = *q; p++; }
        else f2[o++] = *p;
    }
    f2[o] = '\0';
    return strftime(out, sz, f2, tm);
}
static void korb_time_fraction_digits(char *const out, const size_t len, const korb_value rest)
{
    if (rest == KORB_NIL) {
        memset(out, '0', len);
        return;
    }
    korb_mp_t num, den, digit;
    korb_to_mpz(VAL2RAT(rest)->num, num);
    korb_to_mpz(VAL2RAT(rest)->den, den);
    korb_mp_init(digit);
    for (size_t i = 0; i < len; ++i) {
        korb_mp_mul_ui(num, num, 10);
        korb_mp_fdiv_qr(digit, num, num, den);
        out[i] = (char)('0' + korb_mp_get_ui(digit));
    }
    korb_mp_clear(num);
    korb_mp_clear(den);
    korb_mp_clear(digit);
}

static RESULT korb_m_time_strftime(CTX *c, korb_value self, korb_slice a) {
    korb_value sv_[3];
    if (UNLIKELY(!KORB_STRING_P(KORB_SLICE_GET(a, 0)))) {        /* StringValue: #to_str, else TypeError */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        sv_[0] = KORB_SLICE_GET(a, 0);
        if (!(KORB_OBJECT_P(sv_[0]) && korb_responds_to_coerce_p(c, &sv_[0], to_str)))
            return korb_raise(c, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        const RESULT sr = korb_send_impl(c, sv_[0], to_str, 0, 0, NULL, NULL, NULL, NULL);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, sv_[0], sr.value, "String", "to_str");
        KORB_SLICE_SET(a, 0, sr.value);
    }
    if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_SLICE_GET(a, 0)))))
        return korb_raise(c, KORB_E_ARGUMENT, 0, "format should have ASCII compatible encoding");
    struct tm tm; __int128 cyc; korb_time_tmx(c, self, &tm, &cyc);
    const bool is_utc = korb_time_is_utc(c, self);
    if (is_utc) tm.tm_zone = "UTC";                          /* CRuby reports "UTC" (%Z), not libc's "GMT" */
    /* A Time built from a timezone object names itself through #abbr (a String
     * zone is its own name); %Z prints that instead of libc's abbreviation. */
    char zbuf[64]; uint32_t zblen = 0; bool has_zname = false;
    uint32_t res_enc = KORB_STR_ENC(KORB_SLICE_GET(a, 0));   /* the result is in the format's encoding */
    sv_[0] = korb_ivar_get(c, self, korb_time_tz_sym(c->vm));
    if (sv_[0] != KORB_NIL) {
        if (!KORB_STRING_P(sv_[0])) {
            const uint32_t ab = korb_intern_lit(c->vm, "abbr", 4);
            if (korb_responds_to(c, sv_[0], ab)) {
                {   /* #abbr is the user's code: the format is read from a copy taken before it (CRuby keeps its own) */
                    sv_[1] = KORB_SLICE_GET(a, 0);   /* copied from a slot: the allocation may move the source (not korb_str_new on borrowed bytes) */
                    sv_[1] = UNWRAP(korb_str_dup_pub(c, &sv_[1]));
                    KORB_STR_ENC_SET(sv_[1], KORB_STR_ENC(KORB_SLICE_GET(a, 0)));
                    KORB_SLICE_SET(a, 0, sv_[1]);
                }
                sv_[1] = sv_[0]; sv_[2] = self;
                const RESULT zr = korb_send(c, sv_[1], ab, 0, 1, &sv_[2]);
                if (UNLIKELY(zr.state != KORB_NORMAL)) return zr;
                sv_[0] = zr.value;
                if (UNLIKELY(sv_[0] != KORB_NIL && !KORB_STRING_P(sv_[0]))) {   /* CRuby: rb_obj_as_string ("5" for an Integer abbr) */
                    sv_[1] = sv_[0];
                    const RESULT tr = korb_send(c, sv_[1], korb_intern_lit(c->vm, "to_s", 4), 0, 0, NULL);
                    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
                    sv_[0] = tr.value;
                }
            } else sv_[0] = KORB_NIL;
        }
        if (KORB_STRING_P(sv_[0]) && !korb_str_ascii_only_p(c->vm, sv_[0]) &&
            KORB_STR_ENC(sv_[0]) != KORB_STR_ENC(KORB_SLICE_GET(a, 0))) {
            /* CRuby (observed): only a %Z that is reached matters.  If the output before it is ASCII, the result
             * takes the zone name's encoding (later format bytes are copied raw); otherwise the name is
             * transcoded into the format's encoding. */
            const char *const fp = korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0)));
            const uint32_t fl0 = VAL2STR(KORB_SLICE_GET(a, 0))->len;
            bool zseen = false, ascii_before = true;
            for (uint32_t k = 0; k < fl0 && !zseen; k++) {
                if ((unsigned char)fp[k] >= 0x80) ascii_before = false;
                if (fp[k] != '%') continue;
                uint32_t m = k + 1;
                while (m < fl0 && strchr("-_0123456789^#", fp[m])) m++;
                if (m < fl0 && fp[m] == 'Z') zseen = true;
                else k = m < fl0 ? m : k;   /* skip the directive (%% included) */
            }
            /* rb_enc_compatible only adopts an ASCII-compatible zone encoding (not UTF-16); a binary format takes the bytes raw */
            const uint32_t fenc = KORB_STR_ENC(KORB_SLICE_GET(a, 0));
            if (zseen && ascii_before && korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(sv_[0]))) res_enc = KORB_STR_ENC(sv_[0]);
            else if (zseen && fenc != KORB_ENC_BINARY) {
                const char *const en = korb_enc_name_of(c->vm, KORB_STR_ENC(KORB_SLICE_GET(a, 0)));
                sv_[1] = sv_[0];
                sv_[2] = UNWRAP(korb_str_new(c, en, (uint32_t)strlen(en)));
                const RESULT er = korb_send(c, sv_[1], korb_intern_lit(c->vm, "__strftime_zone_conv", 20), 0, 1, &sv_[2]);
                if (UNLIKELY(er.state != KORB_NORMAL)) return er;
                sv_[0] = er.value;
            }
        }
        if (KORB_STRING_P(sv_[0])) {
            uint32_t zl = VAL2STR(sv_[0])->len;
            if (zl >= sizeof zbuf) zl = sizeof zbuf - 1;
            memcpy(zbuf, korb_str_ptr(VAL2STR(sv_[0])), zl); zbuf[zl] = 0; zblen = zl;
            has_zname = true;
        }
    }
    /* A bare numeric offset has no zone name at all: CRuby's %Z is "" there,
     * where libc would print "GMT". */
    { korb_sword_t fixoff;
      if (!has_zname && !is_utc && korb_time_fixed_off(c, self, &fixoff)) { zbuf[0] = '\0'; has_zname = true; } }
    /* Nanosecond part, for the Ruby-only %L / %N sub-second directives. */
    const long nsec = korb_time_nsec_of(c, self);
    long gmtoff = tm.tm_gmtoff;
    {   /* a fractional utc_offset prints rounded to the second (CRuby): 3664.5 → +01:01:05 */
        const korb_value ox = korb_ivar_get(c, self, korb_time_offx_sym(c->vm));
        if (KORB_RATIONAL_P(ox) && FIXNUM_P(VAL2RAT(ox)->num) && FIXNUM_P(VAL2RAT(ox)->den))
            gmtoff = lround((double)FIX2LONG(VAL2RAT(ox)->num) / (double)FIX2LONG(VAL2RAT(ox)->den));
    }
    /* Pre-expand the directives libc strftime does not know (%L, %[w]N, %:z /
     * %::z, %v); everything else is copied verbatim for the strftime call. */
    /* The output may be as wide as the widths ask, up to CRuby's limit of 1 MiB per format byte (else ERANGE). */
    const uint32_t fl = VAL2STR(KORB_SLICE_GET(a, 0))->len;   /* the argument cell is rooted: read after the #abbr call */
    if (fl == 0 && korb_const_get(c->vm, korb_intern_lit(c->vm, "$VERBOSE", 8)) == KORB_TRUE)
        CHECK(korb_warn_caller_r(c, a.p + KORB_FLINK_OFF, "strftime called with empty format string"));
    uint64_t wsum = 0;   /* 64-bit: size_t is 32 bits on wasm32 */
    for (uint32_t i = 0; i < fl; ) {   /* CRuby's directive grammar: only a width that is really padded counts */
        const char *const fp = korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0)));
        if (fp[i++] != '%') continue;
        bool left = false;
        uint64_t w = 0;
        for (; i < fl; ) {
            const char ch = fp[i];
            if (ch == '-') { left = true; w = 0; i++; }
            else if (ch == '_' || ch == '^' || ch == '#') i++;
            else if (ch == ':') {
                uint32_t k = 1;
                while (k <= 3 && i + k < fl && fp[i + k] == ':') k++;
                if (i + k < fl && fp[i + k] == 'z' && k <= 3) { i += k; break; }
                i++; w = 0; break;   /* a colon not before z: literal */
            }
            else if (ch >= '0' && ch <= '9') {
                uint64_t v = 0; uint32_t k = i;
                while (k < fl && fp[k] >= '0' && fp[k] <= '9') { if (v <= (uint64_t)INT_MAX) v = v * 10 + (uint64_t)(fp[k] - '0'); k++; }
                if (v > (uint64_t)INT_MAX) { i++; w = 0; goto next_dir; }   /* not a width: literal from the first digit on */
                w = v; i = k; break;
            }
            else break;
        }
        if (i < fl) {
            const char sc = fp[i++];
            /* with `-`, only the composites and %N %L %z %Z still pad (CRuby FMT / FILL_PADDING skip it) */
            if (!left || strchr("cxXDFTRrv+NLz", sc)) wsum += w;
        }
      next_dir: ;
    }
    const uint64_t limit = (uint64_t)(fl ? fl : 1) * ((uint64_t)1 << 20);
    if (UNLIKELY(wsum > limit)) {
        char fb[256]; const uint32_t n0 = fl < sizeof fb - 1 ? fl : (uint32_t)sizeof fb - 1;
        memcpy(fb, korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0))), n0); fb[n0] = 0;
        return korb_raise_errno(c, ERANGE, NULL, fb);
    }
    const size_t ecap = (size_t)fl * 8 + (size_t)wsum + 1024;
    char *const fmt = malloc((size_t)fl + 1), *const efmt = malloc(ecap);
    if (!fmt || !efmt) { fprintf(stderr, "koruby: out of memory (strftime)\n"); abort(); }
    memcpy(fmt, korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0))), fl); fmt[fl] = 0;
    size_t o = 0;
    for (uint32_t i = 0; i < fl && o + 32 < ecap; i++) {
        if (fmt[i] != '%') { efmt[o++] = fmt[i]; continue; }
        const uint32_t start = i;
        i++;
        bool f_dash = false, f_under = false, f_upper = false, f_swap = false;
        char f_pad = 0;
        while (i < fl && strchr("-_0^#", fmt[i])) {           /* flags */
            switch (fmt[i]) {
              case '-': f_dash = true; break;
              case '_': f_under = true; f_pad = ' '; break;
              case '0': f_pad = '0'; break;     /* the LAST of _ / 0 decides the pad char */
              case '^': f_upper = true; break;
              default:  f_swap = true; break;
            }
            i++;
        }
        int width = -1;
        { int64_t w = 0; bool any = false; const uint32_t d0 = i;
          while (i < fl && isdigit((unsigned char)fmt[i])) { if (w <= INT_MAX) w = w*10 + (fmt[i]-'0'); any = true; i++; }
          if (w > INT_MAX) {   /* CRuby: over INT_MAX is not a width; "%" + flags + the first digit are literal, the rest is read afresh */
              for (uint32_t k = start; k <= d0 && o + 2 < ecap; k++) { if (fmt[k] == '%') efmt[o++] = '%'; efmt[o++] = fmt[k]; }
              i = d0; continue;
          }
          if (any) width = (int)w; }
        const uint32_t colon_at = i;
        int ncolon = 0; while (i < fl && fmt[i] == ':') { ncolon++; i++; }   /* %:z colons, right before the z */
        if (ncolon > 0 && (ncolon > 3 || i >= fl || fmt[i] != 'z')) i = colon_at;   /* copied up to the first colon */
        (void)f_swap; (void)f_upper;
        if (i >= fl && ncolon == 0) {                        /* a lone `%` at the end (CRuby) */
            free(fmt); free(efmt);
            return korb_raise(c, KORB_E_ARGUMENT, 0, "invalid format: %.*s", (int)VAL2STR(KORB_SLICE_GET(a, 0))->len,
                              korb_str_ptr(VAL2STR(KORB_SLICE_GET(a, 0))));
        }
        char spec = fmt[i];
        const bool eo_bad = (spec == 'E' && !(i + 1 < fl && strchr("cCxXyY", fmt[i + 1]))) ||
                            (spec == 'O' && !(i + 1 < fl && strchr("deHkIlmMSuUVwWy", fmt[i + 1])));
        if ((width >= 0 && strchr("-_0^#", spec)) || spec == ':' || eo_bad ||
            !strchr("aAbBcCdDeEFgGhHIjklLmMnNOpPrRsStTuUvVwWxXyYzZ%", spec)) {   /* %+ is not a Time directive (copied verbatim) */
            /* a flag after the width, a colon not before z: copied verbatim, the rest read afresh (CRuby) */
            for (uint32_t k = start; k <= i && o + 2 < ecap; k++) { if (fmt[k] == '%') efmt[o++] = '%'; efmt[o++] = fmt[k]; }
            continue;
        }
        if (spec == 'E' || spec == 'O') spec = fmt[++i];   /* a valid modifier: the conversion as without it */
        if (spec == 'N' || spec == 'L') {                    /* fractional seconds */
            char nb[10]; korb_time_nsec_digits(nb, nsec);
            int wd = width >= 0 ? width : (spec == 'L' ? 3 : 9);
            for (int k = 0; k < wd && k < 9 && o + 1 < ecap; ++k) efmt[o++] = nb[k];
            if (wd > 9 && o + 1 < ecap) {
                const size_t count = (size_t)(wd - 9) < ecap - o - 1 ? (size_t)(wd - 9) : ecap - o - 1;
                korb_time_fraction_digits(efmt + o, count, korb_time_subns(c, self));
                o += count;
            }
        } else if (spec == 's') {                            /* epoch seconds: libc would read a UTC tm as local time */
            const __int128 sv = korb_time_sec128(c, self);
            char nb[48];
            korb_i128_str(sv < 0 ? -sv : sv, nb, sizeof nb); const int nl = (int)strlen(nb);
            const int body = nl + (sv < 0 ? 1 : 0), wd = f_dash ? 0 : width;
            const char pad = f_pad ? f_pad : '0';
            for (int k = body; pad == ' ' && k < wd && o + 1 < ecap; k++) efmt[o++] = ' ';
            if (sv < 0 && o + 1 < ecap) efmt[o++] = '-';
            for (int k = body; pad == '0' && k < wd && o + 1 < ecap; k++) efmt[o++] = '0';
            for (int k = 0; k < nl && o + 1 < ecap; k++) efmt[o++] = nb[k];
        } else if (spec == 'z') {                            /* %z / %:z / %::z, with Ruby's flags + width */
            const long ao = gmtoff < 0 ? -gmtoff : gmtoff;
            const int hh = (int)(ao/3600), mm = (int)((ao%3600)/60), ss = (int)(ao%60);
            /* RFC 3339 "unknown local offset": `%-z` on a UTC time is -0000. */
            const char sign = (gmtoff < 0 || (f_dash && is_utc)) ? '-' : '+';
            /* A width is absorbed by the HOUR field (CRuby): `%-10z` → -000000000,
             * while `_` keeps the hour minimal and pads with blanks before the
             * sign (`%-_10z` → "      -000"). */
            const int nc = (ncolon == 3) ? (ss ? 2 : mm ? 1 : 0) : ncolon;   /* %:::z: as many fields as needed */
            const int rest = ncolon == 3 ? 3 * nc : (nc >= 2) ? 6 : (nc == 1 ? 3 : 2);   /* chars after the hour */
            int hw = 2;
            if (f_under) {   /* the hour is blank-padded to two digits: ` -930`, `%_6z` → `  -930` */
                hw = 1;
                if (width < 3 + rest) width = 3 + rest;
            } else if (width >= 0) { hw = width - 1 - rest; if (hw < 2) hw = 2; }
            char hb[16], tb[16];
            const int hn = snprintf(hb, sizeof hb, "%d", hh);
            const int tn = nc >= 2 ? snprintf(tb, sizeof tb, ":%02d:%02d", mm, ss)
                         : nc == 1 ? snprintf(tb, sizeof tb, ":%02d", mm)
                         : ncolon == 3 ? (tb[0] = 0, 0) : snprintf(tb, sizeof tb, "%02d", mm);
            const int hz = hw > hn ? hw - hn : 0;           /* the hour's leading zeros */
            const int blen = hz + hn + tn;
            const int pad = (width > blen + 1) ? width - blen - 1 : 0;
            if (o + (size_t)(1 + pad + blen) + 32 < ecap) {
                if (f_under) { for (int k = 0; k < pad; k++) efmt[o++] = ' '; efmt[o++] = sign; }
                else { efmt[o++] = sign; for (int k = 0; k < pad; k++) efmt[o++] = '0'; }
                for (int k = 0; k < hz; k++) efmt[o++] = '0';
                memcpy(efmt + o, hb, (size_t)hn); o += (size_t)hn;
                memcpy(efmt + o, tb, (size_t)tn); o += (size_t)tn;
            }
        } else if (spec == 'Z' && has_zname) {               /* the timezone object's own name */
            for (uint32_t zi = 0; zi < zblen && o + 1 < ecap; zi++) efmt[o++] = zbuf[zi];
        } else if (spec == 'v') {                            /* VMS date: " 3-FEB-2001" */
            for (const char *p = "%e-%^b-"; *p && o + 1 < ecap; p++) efmt[o++] = *p;
            char yb[48]; korb_year_str(yb, sizeof yb, korb_tm_year(&tm, cyc), 4, 0, false);   /* width 4 with the sign */
            for (const char *p = yb; *p && o + 1 < ecap; p++) efmt[o++] = *p;
        } else if ((spec == 'F' || spec == 'c') && width < 0) {   /* composites that contain %Y */
            char yb[48]; korb_year_str(yb, sizeof yb, korb_tm_year(&tm, cyc), -1, 0, false);
            const char *const pre = spec == 'F' ? "" : f_upper ? "%^a %^b %e %H:%M:%S " : "%a %b %e %H:%M:%S ";
            const char *const post = spec == 'F' ? "-%m-%d" : "";
            for (const char *p = pre; *p && o + 1 < ecap; p++) efmt[o++] = *p;
            for (const char *p = yb; *p && o + 1 < ecap; p++) efmt[o++] = *p;
            for (const char *p = post; *p && o + 1 < ecap; p++) efmt[o++] = *p;
        } else if (spec == 'C' || (spec == 'g' && (cyc != 0 || tm.tm_year > INT_MAX - 1900 || tm.tm_year < INT_MIN + 1900))) {
            /* the century (glibc does not pad it); the ISO year's last two digits of a year libc cannot add 1900 to */
            const __int128 y = spec == 'C' ? korb_tm_year(&tm, cyc) : korb_iso_year(&tm, korb_tm_year(&tm, cyc));
            __int128 q = y / 100, m = y % 100;
            if (m < 0) { q--; m += 100; }
            korb_year_str(efmt + o, ecap - o, spec == 'C' ? q : m, width >= 0 ? width : 2, f_pad, f_dash);
            o += strlen(efmt + o);
        } else if (spec == 'Y' || spec == 'G') {
            __int128 y = korb_tm_year(&tm, cyc);
            if (spec == 'G') y = korb_iso_year(&tm, y);
            korb_year_str(efmt + o, ecap - o, y, width, f_pad, f_dash);   /* a width may be wide (%3000Y) */
            o += strlen(efmt + o);
        } else if (spec == 'P' && (f_swap || f_upper)) {     /* glibc ignores `#` / `^` on %P: they make it AM / PM */
            if (o + 8 < ecap) {
                efmt[o++] = '%';
                if (f_dash) efmt[o++] = '-'; else if (f_pad == ' ') efmt[o++] = '_'; else if (f_pad == '0') efmt[o++] = '0';
                if (width >= 0 && !f_dash) o += (uint32_t)snprintf(efmt + o, ecap - o, "%d", width);
                efmt[o++] = 'p';
            }
        } else {
            /* Re-emit with only the EFFECTIVE flags: `-` (no padding) wins over
             * any pad flag, otherwise the last of `_` / `0` decides.  glibc
             * applies repeated flags differently from Ruby, so normalising here
             * is what makes "%0-^5h" and "%_010h" agree with CRuby. */
            if (o + 8 < ecap) {
                efmt[o++] = '%';
                /* a composite (%c %x ...) pads to the width even under `-` (CRuby's STRFTIME), with the pad flag or blanks */
                const bool dash_pad = f_dash && width >= 0 && strchr("cxXDFTRrv+", fmt[i]) != NULL;
                if (f_dash && !dash_pad) efmt[o++] = '-';
                else if (f_pad == ' ' || (dash_pad && f_pad == 0)) efmt[o++] = '_';
                else if (f_pad == '0') efmt[o++] = '0';
                if (f_upper) efmt[o++] = '^';
                if (f_swap)  efmt[o++] = '#';
                /* `-` means no padding at all, so the width must not reach glibc
                 * (which pads anyway when a width is present). */
                /* Ruby pads the year forms to 4 digits by default; glibc does not. */
                int w = width;
                if (w < 0 && !f_dash && f_pad != ' ' && (fmt[i] == 'Y' || fmt[i] == 'G')) w = 4;
                if (w >= 0 && (!f_dash || dash_pad)) o += (uint32_t)snprintf(efmt + o, ecap - o, "%d", w);
                if (o + 1 < ecap) efmt[o++] = fmt[i];
            }
        }
    }
    efmt[o] = 0;
    free(fmt);
    /* strftime(3) answers 0 both for "did not fit" and for an empty result: grow until it fits or the limit.
     * It stops at a NUL, so each NUL-separated piece goes separately and the NULs are put back between. */
    size_t ocap = o * 4 + 1024, n = 0;
    char *out = NULL;
    for (size_t pos = 0; pos <= o; ) {
        const size_t pl = strlen(efmt + pos);
        size_t pn = 0;
        for (;;) {
            if (ocap < n + 2) ocap = n + 1024;
            char *const nb = realloc(out, ocap);
            if (!nb) { fprintf(stderr, "koruby: out of memory (strftime)\n"); abort(); }
            out = nb;
            pn = pl ? strftime(out + n, ocap - n - 1, efmt + pos, &tm) : 0;
            if (pn > 0 || pl == 0 || ocap > limit + 1024 + n) break;
            ocap *= 2;
        }
        n += pn;
        pos += pl + 1;
        if (pos <= o) out[n++] = '\0';
    }
    free(efmt);
    RESULT r = korb_str_new(c, out, (uint32_t)n);
    free(out);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, res_enc);
    return r;
}
/* asctime / ctime → the fixed C-locale "Www Mmm dd hh:mm:ss yyyy" form (day
 * space-padded to width 2, no trailing newline).  ctime is the local-time view. */
static RESULT korb_m_time_asctime(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    struct tm tm; __int128 cyc; korb_time_tmx(c, self, &tm, &cyc);
    char out[96];
    const size_t n = korb_strftime_y(out, sizeof out, "%a %b %e %H:%M:%S %Y", &tm, cyc);
    const RESULT r = korb_str_new(c, out, (uint32_t)n);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
    return r;
}
/* Time#inspect — like #to_s but with the sub-second part (trailing zeros
 * stripped), which is how CRuby distinguishes the two. */
static void korb_i128_str(__int128 v, char *buf, size_t sz) {   /* v >= 0 */
    char t[48]; int i = 0;
    do { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; } while (v != 0 && i < (int)sizeof t);
    size_t o = 0;
    while (i > 0 && o + 1 < sz) buf[o++] = t[--i];
    buf[o] = '\0';
}
static RESULT korb_m_time_inspect(CTX *c, korb_value self, korb_slice a) {
    (void)a; struct tm tm; __int128 cyc; korb_time_tmx(c, self, &tm, &cyc);
    const bool utc = korb_time_is_utc(c, self);
    const long ns = korb_time_nsec_of(c, self);
    const korb_value rest = korb_time_subns(c, self);
    char buf[192];
    char *out = buf;
    size_t cap = sizeof buf;
    size_t n = korb_strftime_y(out, cap, "%Y-%m-%d %H:%M:%S", &tm, cyc);
    if (rest != KORB_NIL) {
        korb_mp_t num, den, gcd;
        korb_to_mpz(VAL2RAT(rest)->num, num);
        korb_to_mpz(VAL2RAT(rest)->den, den);
        korb_mp_init(gcd);
        korb_mp_mul_ui(gcd, den, (unsigned long)ns);
        korb_mp_add(num, num, gcd);
        korb_mp_mul_ui(den, den, 1000000000u);
        korb_mp_gcd(gcd, num, den);
        korb_mp_divexact(num, num, gcd);
        korb_mp_divexact(den, den, gcd);
        const size_t num_len = korb_mp_sizeinbase(num, 10) + 1;
        const size_t den_len = korb_mp_sizeinbase(den, 10) + 1;
        cap += num_len + den_len;
        out = malloc(cap);
        if (out == NULL) abort();
        memcpy(out, buf, n);
        out[n++] = ' ';
        korb_mp_get_str(out + n, 10, num);
        n += strlen(out + n);
        out[n++] = '/';
        korb_mp_get_str(out + n, 10, den);
        n += strlen(out + n);
        korb_mp_clear(num);
        korb_mp_clear(den);
        korb_mp_clear(gcd);
    } else if (ns != 0) {
        char frac[10];
        korb_time_nsec_digits(frac, ns);
        size_t fl = 9;
        while (fl > 1 && frac[fl - 1] == '0') fl--;
        n += (size_t)snprintf(out + n, cap - n, ".%.*s", (int)fl, frac);
    }
    if (utc) n += (size_t)snprintf(out + n, cap - n, " UTC");
    else {                                              /* CRuby: the offset rounded, seconds only when there are any */
        long o = (long)tm.tm_gmtoff;
        const korb_value ox = korb_ivar_get(c, self, korb_time_offx_sym(c->vm));
        double od;
        if (ox != KORB_NIL && korb_num_to_d(ox, &od)) o = lround(od);
        const char sign = o < 0 ? '-' : '+';
        if (o < 0) o = -o;
        n += (size_t)snprintf(out + n, cap - n, " %c%02ld%02ld", sign, o / 3600, o / 60 % 60);
        if (o % 60) n += (size_t)snprintf(out + n, cap - n, "%02ld", o % 60);
    }
    const RESULT r = korb_str_new(c, out, (uint32_t)n);
    if (out != buf) free(out);
    if (r.state == KORB_NORMAL) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
    return r;
}

static RESULT korb_m_time_to_s(CTX *c, korb_value self, korb_slice a) {
    (void)a; struct tm tm; __int128 cyc; korb_time_tmx(c, self, &tm, &cyc);
    char out[96];
    const size_t n = korb_strftime_y(out, sizeof out, korb_time_is_utc(c, self) ? "%Y-%m-%d %H:%M:%S UTC" : "%Y-%m-%d %H:%M:%S %z", &tm, cyc);
    const RESULT r = korb_str_new(c, out, (uint32_t)n);
    if (r.state == KORB_NORMAL) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
    return r;
}

/* day-of-week predicates. */
/* COKORUBY-TODO(m3): macro: left */
#define TIME_WEEKDAY(name, day) \
    static RESULT korb_m_time_##name(CTX *const c, const korb_value self, const korb_slice a) { \
        const korb_value current = UNWRAP(korb_m_time_wday(c, self, a)); \
        return RESULT_OK(current == LONG2FIX(day) ? KORB_TRUE : KORB_FALSE); \
    }
TIME_WEEKDAY(sunday, 0)
TIME_WEEKDAY(monday, 1)
TIME_WEEKDAY(tuesday, 2)
TIME_WEEKDAY(wednesday, 3)
TIME_WEEKDAY(thursday, 4)
TIME_WEEKDAY(friday, 5)
TIME_WEEKDAY(saturday, 6)
#undef TIME_WEEKDAY
static RESULT korb_m_time_zone(CTX *c, korb_value self, korb_slice a);
static RESULT korb_m_time_dst_p(CTX *c, korb_value self, korb_slice a);
/* Time#to_a → [sec, min, hour, mday, mon, year, wday, yday, isdst, zone]. */
static RESULT korb_m_time_to_a(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[2];
    (void)a;
    CHECK(korb_time_ensure_zone_calendar(c, self));
    struct tm tm; __int128 cyc; korb_time_tmx(c, self, &tm, &cyc);   /* tm is a stable C struct across the allocs below */
    const bool utc = korb_time_is_utc(c, self);
    sv[0] = UNWRAP(korb_ary_new(c, 10));
    korb_value arr = sv[0];
    const korb_sword_t vals[8] = { tm.tm_sec, tm.tm_min, tm.tm_hour, tm.tm_mday, tm.tm_mon + 1,
                               0, tm.tm_wday, tm.tm_yday + 1 };
    for (int i = 0; i < 8; i++) {
        sv[1] = i == 5 ? UNWRAP(korb_int_from_i128(c, korb_tm_year(&tm, cyc))) : LONG2FIX(vals[i]);
        CHECK(korb_ary_push_val(c, arr, sv[1]));
    }
    (void)utc;
    sv[1] = UNWRAP(korb_m_time_dst_p(c, self, KORB_SLICE_MAKE(NULL, 0)));   /* a timezone object answers both */
    CHECK(korb_ary_push_val(c, arr, sv[1]));
    sv[1] = UNWRAP(korb_m_time_zone(c, self, KORB_SLICE_MAKE(NULL, 0)));
    CHECK(korb_ary_push_val(c, arr, sv[1]));
    return RESULT_OK(arr);
}

static RESULT korb_m_time_zone(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    const korb_value tz = korb_ivar_get(c, self, korb_time_tz_sym(c->vm));
    if (tz != KORB_NIL) return RESULT_OK(tz);                /* built from a timezone object */
    korb_sword_t off;
    if (korb_time_fixed_off(c, self, &off) && !korb_time_is_utc(c, self))
        return RESULT_OK(KORB_NIL);                          /* a bare numeric offset has no zone name */
    struct tm tm; korb_time_tm(c, self, &tm);
    const char *z = korb_time_is_utc(c, self) ? "UTC" : (tm.tm_zone ? tm.tm_zone : "");
    const RESULT r = korb_str_new(c, z, (uint32_t)strlen(z));
    /* CRuby's zone_str: an ASCII-only abbreviation is a US-ASCII String */
    if (LIKELY(r.state == KORB_NORMAL)) {
        bool ascii = true;
        for (const char *p = z; *p; p++) if ((unsigned char)*p >= 0x80) { ascii = false; break; }
        if (ascii) KORB_STR_ENC_SET(r.value, KORB_ENC_USASCII);
    }
    return r;
}
/* Time#dst? / #isdst — only a zone-derived local time can be in DST; a UTC or
 * fixed-offset Time never is. */
static RESULT korb_m_time_dst_p(CTX *c, korb_value self, korb_slice a) {
    korb_value sv_[2];
    (void)a;
    const korb_value sv = self;
    sv_[0] = korb_ivar_get(c, sv, korb_time_tz_sym(c->vm));
    if (sv_[0] != KORB_NIL) {                              /* a timezone object: its #dst?(time), if it has one (CRuby) */
        const uint32_t mid = korb_intern_lit(c->vm, "dst?", 4);
        if (!korb_responds_to(c, sv_[0], mid)) return RESULT_OK(KORB_FALSE);
        sv_[1] = self;
        const korb_value r = UNWRAP(korb_send(c, sv_[0], mid, 0, 1, &sv_[1]));
        return RESULT_OK(KORB_TRUTHY(r) ? KORB_TRUE : KORB_FALSE);
    }
    korb_sword_t off;
    if (korb_time_is_utc(c, sv) || korb_time_fixed_off(c, sv, &off)) return RESULT_OK(KORB_FALSE);
    struct tm tm; korb_time_tm(c, sv, &tm);
    return RESULT_OK(tm.tm_isdst > 0 ? KORB_TRUE : KORB_FALSE);
}
static RESULT korb_m_time_utc_offset(CTX *c, korb_value self, korb_slice a) {
    (void)a;
    const korb_value ox = korb_ivar_get(c, self, korb_time_offx_sym(c->vm));
    if (ox != KORB_NIL) return RESULT_OK(ox);                /* exact (fractional) offset */
    korb_sword_t off;
    if (korb_time_fixed_off(c, self, &off)) return RESULT_OK(LONG2FIX(off));   /* explicit utc_offset */
    struct tm tm; korb_time_tm(c, self, &tm);
    return RESULT_OK(LONG2FIX(korb_time_is_utc(c, self) ? 0 : (korb_sword_t)tm.tm_gmtoff));
}
static __attribute__((noinline, cold)) RESULT
korb_time_round_exact(CTX *const c, korb_value *const slots, const korb_ref self,
                      __int128 sec, long ns, const unsigned long digits, const korb_value rest)
{
    korb_mp_t num, den, scale, rem, rounded;
    korb_to_mpz(VAL2RAT(rest)->num, num);
    korb_to_mpz(VAL2RAT(rest)->den, den);
    korb_mp_init(scale);
    korb_mp_init(rem);
    korb_mp_init(rounded);
    const unsigned long bits = korb_mp_sizeinbase(den, 2);
    if (digits >= bits) {
        korb_mp_ui_pow_ui(scale, 10, bits);
        korb_mp_fdiv_qr(rounded, rem, scale, den);
        if (korb_mp_sgn(rem) == 0) {
            korb_mp_clear(rem);
            korb_mp_clear(rounded);
            korb_mp_clear(num);
            korb_mp_clear(den);
            korb_mp_clear(scale);
            return korb_time_shift_result(c, slots, self, sec, ns, rest);
        }
    }
    if (digits > (1UL << 28)) {
        korb_mp_clear(num);
        korb_mp_clear(den);
        korb_mp_clear(scale);
        korb_mp_clear(rem);
        korb_mp_clear(rounded);
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "exponent is too large"));
    }
    korb_mp_ui_pow_ui(scale, 10, digits);
    korb_mp_mul(num, num, scale);
    korb_mp_fdiv_qr(rounded, rem, num, den);
    korb_mp_mul_ui(rem, rem, 2);
    if (korb_mp_cmp(rem, den) >= 0) korb_mp_add_ui(rounded, rounded, 1);
    korb_mp_clear(num);
    korb_mp_clear(den);
    korb_mp_clear(rem);
    if (korb_mp_cmp(rounded, scale) == 0) {
        ++ns;
        korb_mp_set_ui(rounded, 0);
    }
    const korb_value fraction = UNWRAP((KORB_PUBLISH(c, slots), korb_time_rest(c, rounded, scale)));
    return korb_time_shift_result(c, slots, self, sec + ns / 1000000000, ns % 1000000000, fraction);
}
/* COKORUBY-LEGACY(m3): calls-core:korb_time_round_exact;calls-core:korb_time_shift_result;left:nd_exact(c, slots, self, sec, | t_result(c, slots, self, sec, */


static RESULT korb_m_time_round(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    korb_sword_t ndl = 0;
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %ld, expected 0..1)", (long)KORB_SLICE_LEN(a)));
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL) CHECK((KORB_PUBLISH(c, slots), korb_num2long(c, KORB_SLICE_GET(a, 0), &ndl)));   /* ndigits_denominator: NUM2LONG */
    if (UNLIKELY(ndl < 0)) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "negative ndigits given"));
    if (UNLIKELY(ndl > (1L << 32))) return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_ARGUMENT, 0, "exponent is too large"));   /* 10**ndl past rb_big_pow's BIGLEN_LIMIT (from the source; boundary not run) */
    const long nd = ndl;
    /* round the exact nanosecond sub-second, not `e * 10**nd`: for a present-day
     * epoch the double has no sub-microsecond bits left to round. */
    korb_sword_t ns = korb_time_nsec_of(c, self), carry = 0;
    if (nd < 9) {
        korb_sword_t scale = 1;
        for (int i = nd < 0 ? 0 : nd; i < 9; i++) scale *= 10;
        ns = ((ns + scale / 2) / scale) * scale;        /* the part below one ns cannot tip it (ns + scale/2 is whole) */
        if (ns > 999999999) { ns -= 1000000000; carry = 1; }
    }
    const __int128 sec = korb_time_sec128(c, self) + carry;
    if (nd >= 9) {
        const korb_value rest = korb_time_subns(c, self);
        if (rest != KORB_NIL) return korb_time_round_exact(c, slots, KORB_REF_AT(&self), sec, ns, ndl - 9, rest);
    }
    return korb_time_shift_result(c, slots, KORB_REF_AT(&self), sec, ns, KORB_NIL);
}

void korb_init_time(CTX *c) {
    korb_value sv[2];
    struct korb_vm *const vm = c->vm;
    sv[0] = (korb_class_new(c, korb_intern_lit(vm, "Time", 4), korb_builtin_class_obj(vm, KORB_C_OBJECT))).value;
    korb_const_define(c, korb_intern_lit(vm, "Time", 4), sv[0]);
    (void)korb_time_subns_sym(vm);
    sv[1] = korb_obj_singleton(c, sv[0]).value;   /* class methods on Time's singleton */
    korb_class_def_cfn(c, sv[1], "now",     korb_m_time_now,   -1);
    korb_class_def_cfn(c, sv[1], "at",      korb_m_time_at,    -1);
    korb_class_def_cfn(c, sv[1], "utc",     korb_m_time_utc,   -1);
    korb_class_def_cfn(c, sv[1], "gm",      korb_m_time_utc,   -1);
    korb_class_def_cfn(c, sv[1], "local",   korb_m_time_local, -1);
    korb_class_def_cfn(c, sv[1], "mktime",  korb_m_time_local, -1);
    korb_class_def_cfn(c, sv[1], "new",     korb_m_time_new,   -1);
    const korb_value t = sv[0];
    korb_class_def_cfn(c, t, "initialize", korb_m_time_initialize, -1);
    { struct korb_method *const mi = korb_class_own_method(t, korb_intern_lit(vm, "initialize", 10));
      if (mi) mi->visibility = 1; }                    /* #initialize is private */
    korb_class_def_cfn(c, t, "initialize_copy", korb_m_time_init_copy, 1);
    { struct korb_method *const mi = korb_class_own_method(t, korb_intern_lit(vm, "initialize_copy", 15));
      if (mi) mi->visibility = 1; }
    korb_class_def_cfn(c, t, "to_i",  korb_m_time_to_i,  0);
    korb_class_def_cfn(c, t, "to_f",  korb_m_time_to_f,  0);
    korb_class_def_cfn(c, t, "year",  korb_m_time_year,  0);
    korb_class_def_cfn(c, t, "month", korb_m_time_mon,   0);
    korb_class_def_cfn(c, t, "mon",   korb_m_time_mon,   0);
    korb_class_def_cfn(c, t, "day",   korb_m_time_mday,  0);
    korb_class_def_cfn(c, t, "mday",  korb_m_time_mday,  0);
    korb_class_def_cfn(c, t, "hour",  korb_m_time_hour,  0);
    korb_class_def_cfn(c, t, "min",   korb_m_time_min,   0);
    korb_class_def_cfn(c, t, "sec",   korb_m_time_sec,   0);
    korb_class_def_cfn(c, t, "wday",  korb_m_time_wday,  0);
    korb_class_def_cfn(c, t, "yday",  korb_m_time_yday,  0);
    korb_class_def_cfn(c, t, "usec",  korb_m_time_usec,  0);
    korb_class_def_cfn(c, t, "tv_usec", korb_m_time_usec, 0);
    korb_class_def_cfn(c, t, "nsec",  korb_m_time_nsec,  0);
    korb_class_def_cfn(c, t, "tv_nsec", korb_m_time_nsec, 0);
    korb_class_def_cfn(c, t, "subsec", korb_m_time_subsec, 0);
    korb_class_def_cfn(c, t, "to_r",  korb_m_time_to_r,  0);
    korb_class_def_cfn(c, t, "tv_sec", korb_m_time_to_i, 0);
    korb_class_def_cfn(c, t, "to_a",  korb_m_time_to_a,  0);
    korb_class_def_cfn(c, t, "zone",       korb_m_time_zone,       0);
    korb_class_def_cfn(c, t, "dst?",       korb_m_time_dst_p,      0);
    korb_class_def_cfn(c, t, "isdst",      korb_m_time_dst_p,      0);
    korb_class_def_cfn(c, t, "utc_offset", korb_m_time_utc_offset, 0);
    korb_class_def_cfn(c, t, "gmt_offset", korb_m_time_utc_offset, 0);
    korb_class_def_cfn(c, t, "gmtoff",     korb_m_time_utc_offset, 0);
    korb_class_def_cfn(c, t, "getutc",     korb_m_time_getutc,     0);
    korb_class_def_cfn(c, t, "getgm",      korb_m_time_getutc,     0);
    korb_class_def_cfn(c, t, "getlocal",   korb_m_time_getlocal,   -1);
    korb_class_def_cfn(c, t, "round",      korb_m_time_round,      -1);
    korb_class_def_cfn(c, t, "sunday?",    korb_m_time_sunday,    0);
    korb_class_def_cfn(c, t, "monday?",    korb_m_time_monday,    0);
    korb_class_def_cfn(c, t, "tuesday?",   korb_m_time_tuesday,   0);
    korb_class_def_cfn(c, t, "wednesday?", korb_m_time_wednesday, 0);
    korb_class_def_cfn(c, t, "thursday?",  korb_m_time_thursday,  0);
    korb_class_def_cfn(c, t, "friday?",    korb_m_time_friday,    0);
    korb_class_def_cfn(c, t, "saturday?",  korb_m_time_saturday,  0);
    korb_class_def_cfn(c, t, "utc?",  korb_m_time_utc_q, 0);
    korb_class_def_cfn(c, t, "gmt?",  korb_m_time_utc_q, 0);
    korb_class_def_cfn(c, t, "getutc",   korb_m_time_getutc,   0);
    korb_class_def_cfn(c, t, "getgm",    korb_m_time_getutc,   0);
    korb_class_def_cfn(c, t, "getlocal", korb_m_time_getlocal, -1);
    korb_class_def_cfn(c, t, "utc",       korb_m_time_utc_bang,       0);   /* these convert in place */
    korb_class_def_cfn(c, t, "gmtime",    korb_m_time_utc_bang,       0);
    korb_class_def_cfn(c, t, "localtime", korb_m_time_localtime_bang, -1);
    korb_class_def_cfn(c, t, "+",   korb_m_time_plus,  1);
    korb_class_def_cfn(c, t, "-",   korb_m_time_minus, 1);
    korb_class_def_cfn(c, t, "<=>", korb_m_time_cmp,   1);
    korb_class_def_cfn(c, t, "==",  korb_m_time_eq,    1);
    korb_class_def_cfn(c, t, "eql?", korb_m_time_eql,  1);
    korb_class_def_cfn(c, t, "strftime", korb_m_time_strftime, 1);
    korb_class_def_cfn(c, t, "asctime",  korb_m_time_asctime, 0);
    korb_class_def_cfn(c, t, "ctime",    korb_m_time_asctime, 0);
    korb_class_def_cfn(c, t, "to_s",     korb_m_time_to_s, 0);
    korb_class_def_cfn(c, t, "inspect",  korb_m_time_inspect, 0);
    /* Comparable derives < <= > >= between/clamp from Time#<=>. */
    const korb_value comp = korb_const_get(vm, korb_intern_lit(vm, "Comparable", 10));
    if (KORB_CLASS_P(comp)) { sv[1] = comp; (void)korb_do_include(c, sv[0], KORB_SLICE_MAKE(&sv[1], 1)); }
}

/* dup / clone copy the ivars (the instant) first, so the same instant is the copy itself; another one on an
 * initialized Time is CRuby's TypeError, an allocated Time takes it */
static RESULT korb_m_time_init_copy(CTX *c, korb_value self, korb_slice a) {
    korb_value sv[1];
    static const char *const nm[8] = { "@__t", "@__s", "@__ns", "@__subns", "@__utc", "@__off", "@__offx", "@__tz" };
    if (self == KORB_SLICE_GET(a, 0)) return RESULT_OK(self);
    KORB_CHECK_FROZEN(c, self);
    if (!KORB_OBJECT_P(KORB_SLICE_GET(a, 0)) || !KORB_OBJECT_P(self) ||
        korb_obj_real_klass(self) != korb_obj_real_klass(KORB_SLICE_GET(a, 0)))
        return korb_raise(c, KORB_E_TYPE, 0, "initialize_copy should take same class object");
    const bool fresh = !korb_ivar_defined(c, self, korb_time_t_sym(c->vm));
    for (int i = 0; i < 8; i++) {
        const korb_value sym = ID2SYM(korb_intern(c->vm, nm[i], (uint32_t)strlen(nm[i])));
        const korb_value ov = KORB_SLICE_GET(a, 0);
        if (!fresh) {
            if (korb_ivar_get(c, self, sym) != korb_ivar_get(c, ov, sym)) return korb_raise(c, KORB_E_TYPE, 0, "already initialized Time");
        } else if (korb_ivar_defined(c, ov, sym)) {
            sv[0] = korb_ivar_get(c, ov, sym);
            CHECK(korb_ivar_set(c, self, sym, sv[0]));
        }
    }
    return RESULT_OK(self);
}
/* COKORUBY-LEGACY(m3): cursor-io */

static RESULT korb_m_time_initialize(CTX *c, korb_value self, korb_slice a) {
    KORB_LEGACY_ENTRY(c);
    korb_value *slots = c->slots_top;   /* cokoruby: koruby body, value stack as scratch */
    if (KORB_OBJECT_P(self) && korb_ivar_get(c, self, korb_time_t_sym(c->vm)) != KORB_NIL)
        return (KORB_PUBLISH(c, slots), korb_raise(c, KORB_E_TYPE, 0, "already initialized %s", korb_coerce_name(c, self)));
    slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "Time", 4));   /* Time, not the subclass: that re-enters here */
    const RESULT tr = (KORB_PUBLISH(c, slots + 1), korb_m_time_new(c, slots[0], a));
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    slots[1] = tr.value;
    return (KORB_PUBLISH(c, slots + 2), korb_adopt_ivars(c, self, slots[1]));
}
