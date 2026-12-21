/* ENV — a hash-like view of the process environment (getenv/setenv/environ).
 * Defined as a module (like Math) whose singleton methods back `ENV[...]`.
 * Included into korb_runtime.c after math.c, so it shares its static helpers
 * (korb_def_modfunc_vis, korb_str_cstr_len, UNWRAP/CHECK, ...). */

extern char **environ;

/* arg → a NUL-terminated env name, coercing with #to_str.  The (possibly
 * coerced) String is parked in slots[park] so the borrowed pointer stays valid
 * across the rest of the caller. */
static bool korb_env_coerce_at(CTX *c, korb_value *slots, const uint32_t park, korb_value v, RESULT *err) {
    if (UNLIKELY(!KORB_STRING_P(v))) {
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        slots[park] = v;
        const bool asked = AROH_IS_GC_OBJECT(v) && korb_responds_to_coerce_p(c, slots + park + 1, &slots[park], to_str);
        v = slots[park];
        if (asked) {
            const RESULT r = korb_send(c, slots + park + 1, to_str, 0, 0);
            if (UNLIKELY(r.state != KORB_NORMAL)) { *err = r; return false; }
            if (UNLIKELY(!KORB_STRING_P(r.value))) { *err = korb_raise_conv_mismatch(c, slots + park + 1, slots[park], r.value, "String", "to_str"); return false; }
            v = r.value;
        }
        if (UNLIKELY(!KORB_STRING_P(v))) {
            *err = korb_raise(c, slots + park, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, v));
            return false;
        }
    }
    slots[park] = v;                                  /* root: the pointer taken later borrows its bytes */
    return true;
}
/* the String parked in slots[park] → its NUL-terminated bytes, or NULL with *err raised */
ARO_BORROW static const char *korb_env_check_at(CTX *c, korb_value *slots, const uint32_t park, RESULT *err) {
    const korb_value v = slots[park];
    if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(v)))) {   /* UTF-16 / ISO-2022-JP: not an OS string */
        *err = korb_raise(c, slots + park + 1, KORB_E_ARGUMENT, 0, "bad environment variable %s: ASCII incompatible encoding: %s",
                          park == 1 ? "value" : "name", korb_enc_name_of(c->vm, KORB_STR_ENC(v)));
        return NULL;
    }
    if (UNLIKELY(memchr(korb_str_ptr(VAL2STR(v)), '\0', VAL2STR(v)->len) != NULL)) {   /* park 1 is the value of ENV[]= */
        *err = korb_raise(c, slots + park + 1, KORB_E_ARGUMENT, 0, "bad environment variable %s: contains null byte", park == 1 ? "value" : "name");
        return NULL;
    }
    err->state = KORB_NORMAL;
    uint32_t len; return korb_str_cstr_len(slots[park], &len);
}
ARO_BORROW static const char *korb_env_name_at(CTX *c, korb_value *slots, const uint32_t park, const korb_value v, RESULT *err) {
    if (!korb_env_coerce_at(c, slots, park, v, err)) return NULL;
    return korb_env_check_at(c, slots, park, err);
}
ARO_BORROW static const char *korb_env_name(CTX *c, korb_value *slots, korb_value v, RESULT *err) {
    return korb_env_name_at(c, slots, 0, v, err);
}

/* ENV.key / ENV.rassoc: a value with a NUL byte matches nothing (CRuby nil, not ArgumentError) */
ARO_BORROW static const char *korb_env_value_arg(CTX *c, korb_value *slots, korb_value v, RESULT *err) {
    if (!korb_env_coerce_at(c, slots, 0, v, err)) return NULL;
    if (UNLIKELY(memchr(korb_str_ptr(VAL2STR(slots[0])), '\0', VAL2STR(slots[0])->len) != NULL)) { *err = RESULT_OK(KORB_NIL); return NULL; }
    return korb_env_check_at(c, slots, 0, err);
}
/* Every name and value here crossed the OS boundary: CRuby tags them with the
 * locale encoding and converts them to Encoding.default_internal when set.
 * The bytes are copied before any of that runs, so the caller's environ /
 * getenv pointer is not held across it.  sp[0..] is scratch and holds the
 * result. */
static RESULT korb_env_str_new(CTX *c, korb_value *sp, const char *p, uint32_t len) {
    const RESULT r = korb_ext_str_new(c, sp, p, len, c->vm->enc_locale);
    if (LIKELY(r.state == KORB_NORMAL) && KORB_STRING_P(r.value))
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |= KORB_FL_FROZEN;   /* CRuby: every ENV name / value is frozen */
    return r;
}
/* ENV.freeze — CRuby refuses */
static RESULT korb_m_env_freeze(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    return korb_raise(c, slots, KORB_E_TYPE, 0, "cannot freeze ENV");
}

/* ENV[name] → the value String, or nil. */
static RESULT korb_m_env_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT err; const char *name = korb_env_name(c, slots, KORB_SLICE_GET(a, 0), &err);
    if (!name) return err;
    const char *v = getenv(name);
    if (!v) return RESULT_OK(KORB_NIL);
    const RESULT r = korb_env_str_new(c, slots + 1, v, (uint32_t)strlen(v));
    if (LIKELY(r.state == KORB_NORMAL))
        ((AroObjectHeader *)(uintptr_t)r.value)->flags |= KORB_FL_FROZEN;   /* CRuby: ENV values are frozen */
    return r;
}

/* ENV[name] = value / ENV.store(name, value) — nil value deletes.  Returns value. */
static RESULT korb_m_env_aset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT err;
    if (!korb_env_coerce_at(c, slots, 0, KORB_SLICE_GET(a, 0), &err)) return err;
    const korb_value val = KORB_SLICE_GET(a, 1);
    c->vm->tz_known = 0;   /* TZ may change: the next local Time re-reads it */
    if (val == KORB_NIL) {   /* a nil value deletes, even for a bad name (CRuby) */
        const char *const name = korb_env_check_at(c, slots, 0, &err);
        if (!name) return err;
        unsetenv(name);
        return RESULT_OK(KORB_NIL);
    }
    if (!korb_env_coerce_at(c, slots, 1, val, &err)) return err;   /* CRuby: the value's type before the name's contents */
    if (!korb_env_check_at(c, slots, 0, &err)) return err;
    const char *const v = korb_env_check_at(c, slots, 1, &err);   /* the value's contents before setenv's EINVAL for the name */
    if (!v) return err;
    const char *const name = korb_str_cstr_len(slots[0], &(uint32_t){0});
    if (UNLIKELY(name[0] == '\0' || strchr(name, '=') != NULL)) {
        char fn[3900];
        snprintf(fn, sizeof fn, "setenv(%s)", name);   /* CRuby: rb_sys_fail_sprintf, "<strerror> - setenv(NAME)" */
        return korb_raise_errno(c, slots + 2, EINVAL, fn, NULL);
    }
    setenv(name, v, 1);
    return RESULT_OK(slots[1]);
}

/* ENV.key?(name) and its aliases. */
static RESULT korb_m_env_key_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT err; const char *name = korb_env_name(c, slots, KORB_SLICE_GET(a, 0), &err);
    if (!name) return err;
    return RESULT_OK(getenv(name) ? KORB_TRUE : KORB_FALSE);
}

/* ENV.fetch(name[, default]) { |name| ... } — value, else block/default, else KeyError. */
static RESULT korb_m_env_fetch(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                               struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)self;
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    RESULT err; const char *name = korb_env_name(c, slots, KORB_SLICE_GET(a, 0), &err);
    if (!name) return err;
    const char *v = getenv(name);
    if (v) return korb_env_str_new(c, slots, v, (uint32_t)strlen(v));
    if (block != NULL) {
        if (KORB_SLICE_LEN(a) >= 2) CHECK(korb_warn_caller_r(c, slots + 1, a.p + KORB_FLINK_OFF, "block supersedes default value argument"));
        slots[0] = KORB_SLICE_GET(a, 0); korb_kwargs_unmark(slots[0]);
        return korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
    }
    if (KORB_SLICE_LEN(a) >= 2) return RESULT_OK(KORB_SLICE_GET(a, 1));
    char msg[512]; snprintf(msg, sizeof msg, "key not found: \"%s\"", name);   /* KeyError w/ #receiver = ENV, #key */
    return korb_raise_key(c, slots, korb_const_get(c->vm, korb_intern_lit(c->vm, "ENV", 3)), KORB_SLICE_GET(a, 0), msg);
}

/* split environ entry "K=V" — returns key len via *klen, value pointer via *val. */
static const char *korb_env_split(const char *e, uint32_t *klen, const char **val) {
    const char *eq = strchr(e, '=');
    if (!eq) { *klen = (uint32_t)strlen(e); *val = e + strlen(e); return e; }
    *klen = (uint32_t)(eq - e); *val = eq + 1; return e;
}

/* ENV.keys / ENV.values (want_val selects). */
static RESULT korb_env_collect(CTX *c, korb_value *slots, bool want_val) {
    slots[0] = UNWRAP(korb_ary_new(c, slots, 16));
    korb_ref arr = KORB_REF_AT(&slots[0]);
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        slots[1] = want_val ? UNWRAP(korb_env_str_new(c, slots + 1, val, (uint32_t)strlen(val)))
                            : UNWRAP(korb_env_str_new(c, slots + 1, key, klen));
        CHECK(korb_ary_push_val(c, slots + 2, arr, slots[1]));
    }
    return RESULT_OK(KORB_REF_GET(arr));
}
static RESULT korb_m_env_keys(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { (void)self; (void)a; return korb_env_collect(c, slots, false); }
static RESULT korb_m_env_values(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)self; (void)a; return korb_env_collect(c, slots, true); }

/* ENV.to_h → { "K" => "V", ... }. */
static RESULT korb_m_env_to_h(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, 16));
    korb_ref h = KORB_REF_AT(&slots[0]);
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, key, klen));
        slots[2] = UNWRAP(korb_env_str_new(c, slots + 2, val, (uint32_t)strlen(val)));
        CHECK(korb_hash_set(c, slots + 3, h, KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(KORB_REF_GET(h));
}
/* ENV.to_h { |k, v| [k2, v2] } → a Hash built from the block's returned pairs. */
static RESULT korb_m_env_to_h_blk(CTX *c, korb_value *slots, korb_ref self, korb_slice a, struct Node *block, korb_value *def_env, korb_value *cself) {
    if (block == NULL) return korb_m_env_to_h(c, slots, self, a);
    slots[0] = UNWRAP(korb_hash_new(c, slots, 16));
    korb_ref h = KORB_REF_AT(&slots[0]);
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, key, klen));
        slots[2] = UNWRAP(korb_env_str_new(c, slots + 2, val, (uint32_t)strlen(val)));
        RESULT r = korb_block_yield(c, slots + 3, block, def_env, &slots[1], 2, cself);   /* yield(k, v) as separate args */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[1] = r.value;                              /* the returned pair (rooted) */
        if (!KORB_ARRAY_P(slots[1])) {                   /* coerce via #to_ary only (not #to_a) */
            korb_value pv = slots[1];
            if (KORB_OBJECT_P(pv) && korb_responds_to_coerce_p(c, slots + 3, &pv, korb_intern_lit(c->vm, "to_ary", 6))) {
                slots[3] = pv;
                RESULT ar = korb_send_impl(c, slots + 4, korb_intern_lit(c->vm, "to_ary", 6), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
                slots[1] = ar.value;
            }
            if (UNLIKELY(!KORB_ARRAY_P(slots[1]))) return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong element type %s (expected array)", korb_coerce_name(c, slots[1]));
        }
        if (UNLIKELY(VAL2ARY(slots[1])->len != 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "element has wrong array length (expected 2, was %u)", VAL2ARY(slots[1])->len);
        slots[2] = korb_ary_ptr(VAL2ARY(slots[1]))[0]; slots[3] = korb_ary_ptr(VAL2ARY(slots[1]))[1];
        CHECK(korb_hash_set(c, slots + 4, h, KORB_REF_AT(&slots[2]), slots[3]));
    }
    return RESULT_OK(KORB_REF_GET(h));
}

/* ENV.each / ENV.each_pair { |k, v| ... } → ENV. */
static RESULT korb_m_env_each(CTX *c, korb_value *slots, korb_ref self, korb_slice a,
                              struct Node *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) return RESULT_OK(KORB_REF_GET(self));   /* (no Enumerator yet) */
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        slots[0] = UNWRAP(korb_env_str_new(c, slots, key, klen));
        slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, val, (uint32_t)strlen(val)));
        slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));   /* yields one [k, v] (rb_assoc_new); |k, v| destructures it */
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
        CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
        CHECK(korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, captured_self));
    }
    return RESULT_OK(KORB_REF_GET(self));
}

/* ENV.delete(name) → the removed value String, or nil. */
static RESULT korb_m_env_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT err; const char *name = korb_env_name_at(c, slots, 2, KORB_SLICE_GET(a, 0), &err);   /* parked in slots[2]: the result String is allocated in slots[0] */
    if (!name) return err;
    const char *const v = getenv(name);
    if (!v) return RESULT_OK(KORB_NIL);
    slots[0] = UNWRAP(korb_env_str_new(c, slots + 4, v, (uint32_t)strlen(v)));   /* scratch above the parked name */
    name = korb_str_cstr_len(slots[2], &(uint32_t){0});   /* re-borrow: the allocation may have moved the name */
    unsetenv(name); c->vm->tz_known = 0;
    return RESULT_OK(slots[0]);
}

static RESULT korb_m_env_size(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)self; (void)a;
    korb_sword_t n = 0; for (char **e = environ; *e; e++) n++;
    return RESULT_OK(LONG2FIX(n));
}
static RESULT korb_m_env_empty_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)self; (void)a;
    return RESULT_OK((environ && *environ) ? KORB_FALSE : KORB_TRUE);
}

/* ENV.value?(v) / has_value?(v). */
static RESULT korb_m_env_value_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value vv = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(vv)) return RESULT_OK(KORB_FALSE);
    uint32_t wlen; const char *want = korb_str_cstr_len(vv, &wlen);
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; korb_env_split(*e, &klen, &val);
        if (strlen(val) == wlen && memcmp(val, want, wlen) == 0) return RESULT_OK(KORB_TRUE);
    }
    (void)slots; return RESULT_OK(KORB_FALSE);
}

/* ENV.to_s / ENV.inspect. */
static RESULT korb_m_env_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a; return korb_str_new(c, slots, "ENV", 3);
}
/* CRuby's ENV is a plain Object (with singleton methods), so ENV.class is Object,
 * not the internal module used here for method dispatch. */
static RESULT korb_m_env_class(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)self; (void)a;
    return RESULT_OK(korb_builtin_class_obj(c->vm, KORB_C_OBJECT));
}

/* ARGV is tagged default_external and converted to default_internal; $0 gets the locale (CRuby);
 * which is known only once the prelude and -E have run, so main re-tags them here. */
void korb_argv_recode(CTX *c) {
    korb_value *slots = c->slots;
    const uint32_t loc = c->vm->enc_locale;
    for (uint32_t i = 0; ; i++) {
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "ARGV", 4));
        if (!KORB_ARRAY_P(slots[0]) || i >= VAL2ARY(slots[0])->len) break;
        slots[1] = korb_ary_ptr(VAL2ARY(slots[0]))[i];
        if (!KORB_STRING_P(slots[1])) continue;
        if (UNLIKELY(korb_ext_str_conv(c, slots + 1, c->vm->enc_external).state != KORB_NORMAL)) return;
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "ARGV", 4));
        korb_ary_store_at(c, slots[0], i, slots[1]);
    }
    const korb_value z = korb_const_get(c->vm, korb_intern_lit(c->vm, "$0", 2));
    if (KORB_STRING_P(z)) KORB_STR_ENC_SET(z, loc == KORB_ENC_USASCII && !korb_str_ascii_only_p(c->vm, z) ? KORB_ENC_BINARY : loc);
}

/* Define the top-level ARGV array (the script's command-line arguments) and $0.
 * Called from main once the args are known. */
void korb_define_argv(CTX *c, int n, char *const *args, const char *prog) {
    korb_value *slots = c->slots;
    slots[0] = korb_ary_new(c, slots, (uint32_t)(n > 0 ? n : 1)).value;
    korb_ref arr = KORB_REF_AT(&slots[0]);
    for (int k = 0; k < n; k++) {
        slots[1] = korb_str_new(c, slots + 1, args[k], (uint32_t)strlen(args[k])).value;
        (void)korb_ary_push_val(c, slots + 2, arr, slots[1]);
    }
    korb_const_define(c, korb_intern_lit(c->vm, "ARGV", 4), KORB_REF_GET(arr));
    if (prog) {   /* $0 / $PROGRAM_NAME (globals share the const table with a '$' name) */
        slots[1] = korb_str_new(c, slots + 1, prog, (uint32_t)strlen(prog)).value;
        ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_FROZEN;   /* frozen, as CRuby's */
        korb_const_define(c, korb_intern_lit(c->vm, "$0", 2), slots[1]);
        korb_const_define(c, korb_intern_lit(c->vm, "$PROGRAM_NAME", 13), slots[1]);
    }
    korb_const_define(c, korb_intern_lit(c->vm, "$$", 2), LONG2FIX((korb_sword_t)getpid()));   /* process id */
    /* $LOAD_PATH / $: — the require search path (one Array shared by both names). */
    slots[1] = korb_ary_new(c, slots + 1, 0).value;
    /* bundled pure-Ruby stdlib: `require 'delegate'` etc. resolve to koruby's
     * own lib/ regardless of CWD (compiled-in absolute src dir). */
    /* prism/lib は CRuby の default gem "prism" と同じ位置づけ: Prism の Ruby API
     * 一式が載り、lib/ripper.rb がその Translation::Ripper を使う。ruby_prism/ は同じものを
     * Ruby::Prism にした版（CRuby の lib/ruby/prism*、tools/gen_ruby_prism.rb が作る）。 */
    {
        static const char *const dirs[] = { KORUBY_LIB_DIR, KORUBY_SRC_DIR "/prism/lib", KORUBY_SRC_DIR "/ruby_prism" };
        for (uint32_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
            slots[2] = korb_str_new(c, slots + 2, dirs[i], (uint32_t)strlen(dirs[i])).value;
            korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[1]), slots[2]);
        }
    }
    korb_const_define(c, korb_intern_lit(c->vm, "$LOAD_PATH", 10), slots[1]);
    korb_const_define(c, korb_intern_lit(c->vm, "$:", 2), slots[1]);
    slots[1] = korb_ary_new(c, slots + 1, 0).value;                                    /* $" / $LOADED_FEATURES */
    korb_const_define(c, korb_intern_lit(c->vm, "$\"", 2), slots[1]);
    korb_const_define(c, korb_intern_lit(c->vm, "$LOADED_FEATURES", 16), slots[1]);
}

/* ENV.select/filter (sel=true) / reject (sel=false) { |k,v| } → a Hash of the
 * (non-)matching pairs.  Iterates a snapshot so the block may mutate ENV. */
static RESULT korb_m_env_selrej(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool sel) {
    (void)a;
    if (block == NULL) return RESULT_OK(KORB_REF_GET(self));
    slots[0] = UNWRAP(korb_hash_new(c, slots, 16));           /* result */
    slots[1] = UNWRAP(korb_m_env_to_h(c, slots + 1, self, KORB_SLICE_MAKE(NULL, 0)));   /* snapshot */
    for (uint32_t i = 0; ; i++) {
        const KorbHash *snap = VAL2HASH(slots[1]);
        if (i >= snap->len) break;
        slots[2] = korb_hash_pairs(snap)[2 * i];
        slots[3] = korb_hash_pairs(snap)[2 * i + 1];
        RESULT yr = korb_block_yield(c, slots + 4, block, def_env, &slots[2], 2, cself);
        if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
        if (KORB_TRUTHY(yr.value) == sel) CHECK(korb_hash_set(c, slots + 4, KORB_REF_AT(&slots[0]), KORB_REF_AT(&slots[2]), slots[3]));
    }
    return RESULT_OK(slots[0]);
}
static RESULT korb_m_env_select(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_env_selrej(c, slots, self, a, block, def_env, cself, true); }
static RESULT korb_m_env_reject(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_env_selrej(c, slots, self, a, block, def_env, cself, false); }
/* ENV.keep_if/select! (keep=true) / delete_if/reject! (keep=false) — mutating.
 * bang variants return nil when nothing changed. */
static RESULT korb_m_env_keepdel(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool keep, bool bang) {
    (void)a;
    if (block == NULL) return RESULT_OK(KORB_REF_GET(self));
    slots[0] = UNWRAP(korb_m_env_to_h(c, slots, self, KORB_SLICE_MAKE(NULL, 0)));       /* snapshot */
    bool changed = false;
    for (uint32_t i = 0; ; i++) {
        const KorbHash *snap = VAL2HASH(slots[0]);
        if (i >= snap->len) break;
        slots[1] = korb_hash_pairs(snap)[2 * i];
        slots[2] = korb_hash_pairs(snap)[2 * i + 1];
        RESULT yr = korb_block_yield(c, slots + 3, block, def_env, &slots[1], 2, cself);
        if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
        const bool remove = keep ? !KORB_TRUTHY(yr.value) : KORB_TRUTHY(yr.value);
        if (remove) {
            RESULT er; const char *name = korb_env_name(c, slots + 3, slots[1], &er);
            if (!name) return er;
            char nm[1024]; size_t nl = strlen(name); if (nl >= sizeof nm) nl = sizeof nm - 1;
            memcpy(nm, name, nl); nm[nl] = '\0';
            unsetenv(nm); changed = true; c->vm->tz_known = 0;
        }
    }
    if (bang) return RESULT_OK(changed ? KORB_REF_GET(self) : KORB_NIL);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_env_keep_if(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_m_env_keepdel(c, slots, self, a, block, def_env, cself, true, false); }
static RESULT korb_m_env_delete_if(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_env_keepdel(c, slots, self, a, block, def_env, cself, false, false); }
static RESULT korb_m_env_select_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_env_keepdel(c, slots, self, a, block, def_env, cself, true, true); }
static RESULT korb_m_env_reject_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_env_keepdel(c, slots, self, a, block, def_env, cself, false, true); }
/* ENV.merge!/update(*hashes) [{ |key, old, new| }] → set each pair, block resolves
 * conflicts for existing keys; returns ENV. */
static RESULT korb_m_env_merge_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    for (uint32_t k = 0; k < KORB_SLICE_LEN(a); k++) {
        slots[0] = KORB_SLICE_GET(a, k);
        if (UNLIKELY(!KORB_HASH_P(slots[0]))) {
            const RESULT cr = korb_coerce_to_hash(c, slots, &slots[0]);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (UNLIKELY(cr.value != KORB_TRUE)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Hash", korb_coerce_name(c, slots[0]));
        }
        for (uint32_t i = 0; ; i++) {
            const KorbHash *h = VAL2HASH(slots[0]);
            if (i >= h->len) break;
            slots[1] = korb_hash_pairs(h)[2 * i];       /* key   (rooted) */
            slots[2] = korb_hash_pairs(h)[2 * i + 1];   /* value (rooted) */
            if (block != NULL) {                    /* conflict → yield(key, old, new) when the key already exists */
                RESULT er; const char *name = korb_env_name(c, slots + 3, slots[1], &er);
                if (!name) return er;
                const char *old = getenv(name);
                if (old != NULL) {
                    slots[3] = UNWRAP(korb_env_str_new(c, slots + 4, old, (uint32_t)strlen(old)));
                    RESULT yr = korb_block_yield3(c, slots + 4, block, def_env, slots[1], slots[3], slots[2], cself);
                    if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
                    slots[2] = yr.value;
                }
            }
            CHECK(korb_m_env_aset(c, slots + 3, self, KORB_SLICE_MAKE(&slots[1], 2)));
        }
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* ENV.each_key { |k| } / each_value { |v| } → ENV (want_key selects which). */
static RESULT korb_m_env_each_kv(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself, bool want_key) {
    (void)a;
    if (block == NULL) return RESULT_OK(KORB_REF_GET(self));
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        slots[0] = want_key ? UNWRAP(korb_env_str_new(c, slots, key, klen))
                            : UNWRAP(korb_env_str_new(c, slots, val, (uint32_t)strlen(val)));
        CHECK(korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_env_each_key(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_m_env_each_kv(c, slots, self, a, block, def_env, cself, true); }
static RESULT korb_m_env_each_value(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_m_env_each_kv(c, slots, self, a, block, def_env, cself, false); }
/* ENV.key(value) → the first key whose value == value, or nil. */
static RESULT korb_m_env_key(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT err; const char *want = korb_env_value_arg(c, slots, KORB_SLICE_GET(a, 0), &err);   /* #to_str coercion; parks in slots[0] */
    if (!want) return err;
    const size_t wl = strlen(want);
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        if (strlen(val) == wl && memcmp(val, want, wl) == 0)
            return korb_env_str_new(c, slots + 1, key, klen);
    }
    return RESULT_OK(KORB_NIL);
}
/* ENV.assoc(key) → [key, value] or nil. */
static RESULT korb_m_env_assoc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    RESULT er; const char *name0 = korb_env_name(c, slots, KORB_SLICE_GET(a, 0), &er);
    if (!name0) return er;
    char nm[1024]; size_t nl = strlen(name0); if (nl >= sizeof nm) nl = sizeof nm - 1; memcpy(nm, name0, nl); nm[nl] = '\0';
    const char *v = getenv(nm);
    if (!v) return RESULT_OK(KORB_NIL);
    slots[0] = UNWRAP(korb_env_str_new(c, slots, nm, (uint32_t)nl));
    slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, v, (uint32_t)strlen(v)));
    slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 2));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[0]));
    CHECK(korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), slots[1]));
    return RESULT_OK(slots[2]);
}
/* ENV.rassoc(value) → [key, value] of the first entry with that value, or nil. */
static RESULT korb_m_env_rassoc(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    const korb_value want = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(want) && !(AROH_IS_GC_OBJECT(want) && korb_responds_to(c, want, korb_intern_lit(c->vm, "to_str", 6))))
        return RESULT_OK(KORB_NIL);                       /* not String-like → nil, never TypeError (CRuby) */
    RESULT err; const char *ws = korb_env_value_arg(c, slots, want, &err);   /* #to_str coercion; parks in slots[0] */
    if (!ws) return err;
    const size_t wl = strlen(ws);
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        if (strlen(val) == wl && memcmp(val, ws, wl) == 0) {
            slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, key, klen));
            slots[2] = UNWRAP(korb_env_str_new(c, slots + 2, val, (uint32_t)strlen(val)));
            slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 2));
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[1]));
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[3]), slots[2]));
            return RESULT_OK(slots[3]);
        }
    }
    return RESULT_OK(KORB_NIL);
}
/* ENV.invert → { value => key } Hash. */
static RESULT korb_m_env_invert(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self; (void)a;
    slots[0] = UNWRAP(korb_hash_new(c, slots, 16));
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, val, (uint32_t)strlen(val)));   /* new key = value */
        slots[2] = UNWRAP(korb_env_str_new(c, slots + 2, key, klen));                    /* new value = key */
        CHECK(korb_hash_set(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[0]);
}
/* ENV.values_at(*keys) → [ENV[k], ...] (nil for missing). */
static RESULT korb_m_env_values_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = UNWRAP(korb_ary_new(c, slots, KORB_SLICE_LEN(a)));
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        korb_value one = KORB_SLICE_GET(a, i);
        RESULT r = korb_m_env_aref(c, slots + 1, self, KORB_SLICE_MAKE(&one, 1));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        slots[1] = r.value;
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), slots[1]));
    }
    return RESULT_OK(slots[0]);
}
/* ENV.slice(*keys) → { k => ENV[k] } for present keys. */
static RESULT korb_m_env_slice(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[0] = UNWRAP(korb_hash_new(c, slots, KORB_SLICE_LEN(a)));
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        slots[1] = KORB_SLICE_GET(a, i);              /* the key, in a scanned slot: the lookup allocates */
        RESULT r = korb_m_env_aref(c, slots + 2, self, KORB_SLICE_MAKE(&slots[1], 1));
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (r.value == KORB_NIL) continue;
        slots[2] = r.value;
        CHECK(korb_hash_set(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[0]);
}
/* ENV.except(*keys) → to_h minus the given keys. */
static RESULT korb_m_env_except(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)self;
    slots[0] = UNWRAP(korb_hash_new(c, slots, 16));
    for (char **e = environ; *e; e++) {
        uint32_t klen; const char *val; const char *key = korb_env_split(*e, &klen, &val);
        bool excluded = false;                              /* skip keys named in the args */
        for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
            const korb_value one = KORB_SLICE_GET(a, i);
            if (KORB_STRING_P(one) && VAL2STR(one)->len == klen && memcmp(korb_str_ptr(VAL2STR(one)), key, klen) == 0) { excluded = true; break; }
        }
        if (excluded) continue;
        slots[1] = UNWRAP(korb_env_str_new(c, slots + 1, key, klen));
        slots[2] = UNWRAP(korb_env_str_new(c, slots + 2, val, (uint32_t)strlen(val)));
        CHECK(korb_hash_set(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_REF_AT(&slots[1]), slots[2]));
    }
    return RESULT_OK(slots[0]);
}
/* ENV.clear → remove every variable, returns ENV. */
static RESULT korb_m_env_clear(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    slots[0] = UNWRAP(korb_m_env_to_h(c, slots, self, KORB_SLICE_MAKE(NULL, 0)));   /* snapshot the keys */
    const KorbHash *snap = VAL2HASH(slots[0]);
    for (uint32_t i = 0; i < snap->len; i++) {
        const korb_value key = korb_hash_pairs(snap)[2 * i];
        if (!KORB_STRING_P(key)) continue;
        char nm[1024]; uint32_t kl; const char *kc = korb_str_cstr_len(key, &kl); if (kl >= sizeof nm) kl = sizeof nm - 1;
        memcpy(nm, kc, kl); nm[kl] = '\0'; unsetenv(nm); c->vm->tz_known = 0;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* ENV.replace(hash) → clear ENV, then set every pair from hash; returns ENV. */
static RESULT korb_m_env_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value hv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_HASH_P(hv))) {
        const RESULT cr = korb_coerce_to_hash(c, slots, &hv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(cr.value != KORB_TRUE)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Hash", korb_coerce_name(c, hv));
    }
    slots[0] = hv;                                           /* root the source hash (the clear allocates) */
    { RESULT cr = korb_m_env_clear(c, slots + 1, self, KORB_SLICE_MAKE(NULL, 0)); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    for (uint32_t i = 0; ; i++) {
        const KorbHash *h = VAL2HASH(slots[0]);
        if (i >= h->len) break;
        slots[1] = korb_hash_pairs(h)[2 * i];
        slots[2] = korb_hash_pairs(h)[2 * i + 1];
        CHECK(korb_m_env_aset(c, slots + 3, self, KORB_SLICE_MAKE(&slots[1], 2)));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
void korb_init_env(CTX *c, korb_value *slots) {
    struct korb_vm *const vm = c->vm;
    slots[0] = (korb_class_new(c, slots, korb_intern_lit(vm, "ENV", 3), KORB_NIL)).value;
    VAL2CLASS(slots[0])->is_module = 1;
    VAL2CLASS(slots[0])->ivar_isolated = 1;              /* CRuby's ENV is shareable */
    korb_const_define(c, korb_intern_lit(vm, "ENV", 3), slots[0]);
    const korb_value env_sing = korb_obj_singleton(c, slots + 1, slots[0]).value;
#define ENVR(nm, fn, ar)  korb_class_def_cfn(c, env_sing, nm, korb_m_env_##fn, ar)
#define ENVB(nm, fn, ar)  korb_class_def_cfn_blk(c, env_sing, nm, korb_m_env_##fn, ar)
    ENVR("[]", aref, 1);         ENVR("aref", aref, 1);
    ENVR("freeze", freeze, 0);
    ENVR("[]=", aset, 2);        ENVR("store", aset, 2);
    ENVR("key?", key_p, 1);      ENVR("has_key?", key_p, 1);
    ENVR("include?", key_p, 1);  ENVR("member?", key_p, 1);
    ENVB("fetch", fetch, -1);
    ENVR("keys", keys, 0);       ENVR("values", values, 0);
    ENVB("to_h", to_h_blk, 0);   ENVR("to_hash", to_h, 0);
    ENVB("each", each, 0);       ENVB("each_pair", each, 0);
    ENVR("delete", delete, 1);
    ENVB("merge!", merge_bang, -1);   ENVB("update", merge_bang, -1);
    /* the block-less forms return an Enumerator (prelude wrappers below) */
    ENVB("__select", select, 0);
    ENVB("__reject", reject, 0);
    ENVB("keep_if", keep_if, 0);      ENVB("delete_if", delete_if, 0);
    ENVB("__select!", select_bang, 0);
    ENVB("__reject!", reject_bang, 0);
    ENVR("assoc", assoc, 1);          ENVR("rassoc", rassoc, 1);
    ENVR("invert", invert, 0);        ENVR("values_at", values_at, -1);
    ENVR("slice", slice, -1);         ENVR("except", except, -1);
    ENVR("clear", clear, 0);      ENVR("replace", replace, 1);
    ENVB("each_key", each_key, 0);    ENVB("each_value", each_value, 0);
    ENVR("key", key, 1);
    ENVR("size", size, 0);       ENVR("length", size, 0);
    ENVR("empty?", empty_p, 0);
    ENVR("value?", value_p, 1);  ENVR("has_value?", value_p, 1);
    ENVR("to_s", to_s, 0);       ENVR("inspect", to_s, 0);
    ENVR("class", class, 0);
#undef ENVR
#undef ENVB
}
