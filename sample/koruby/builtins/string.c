/* koruby — string.c: builtin methods, #included into korb_runtime.c's TU
 * (inherits its includes + korb_runtime.h macros).  Split from korb_runtime.c. */
/* ---- String methods ------------------------------------------------------ */

static RESULT korb_m_str_len(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(LONG2FIX(SELF_STR->len)); }
static RESULT korb_m_str_empty(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; KORB_CINL_STR_EMPTY(KORB_CINL_FN) }
static RESULT korb_m_str_self(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { (void)c;(void)slots;(void)a; return RESULT_OK(KORB_REF_GET(self)); }
static bool korb_exact_class_p(CTX *c, korb_value v, int cls);   /* fwd (array.c) */
/* String#to_s — self, but a SUBCLASS instance converts to a plain String (CRuby). */
static RESULT korb_m_str_to_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_CINL_STR_TO_S(KORB_CINL_FN)
    const korb_value v = KORB_REF_GET(self);
    if (LIKELY(korb_exact_class_p(c, v, KORB_C_STRING))) return RESULT_OK(v);
    /* korb_str_new allocates, so the receiver's buffer can MOVE under it: copy
     * the bytes out first (the pattern String#-@ uses). */
    const uint32_t len = VAL2STR(v)->len;
    char *const bytes = malloc(len ? len : 1);
    if (!bytes) abort();
    memcpy(bytes, korb_str_ptr(VAL2STR(v)), len);
    RESULT r = korb_str_new(c, slots, bytes, len);
    free(bytes);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_STR_ENC(KORB_REF_GET(self)));
    return r;
}
static inline bool korb_str_is_frozen(korb_value v) {
    return AROH_IS_GC_OBJECT(v) && (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_FROZEN);
}
/* an in-place change to the bytes: frozen check, and a buffer a MatchData reads is left to it */
#define KORB_STR_MODIFY(c, slots, self) do { KORB_CHECK_FROZEN((c), (slots), KORB_REF_GET(self)); \
    CHECK(korb_str_md_cow((c), (slots), (self))); } while (0)
static RESULT korb_str_enc_notimpl(CTX *c, korb_value *slots, korb_value v);                               /* fwd */
/* All bytes 7-bit?  A multi-byte "other" encoding still indexes byte-wise while
 * the content is pure ASCII, so such a string needs no per-encoding hook. */
static bool korb_str_bytes_ascii(korb_value v) {
    KorbString *const s = VAL2STR(v);
    const uint32_t cr = KORB_STR_CR(s);   /* cached only for an ASCII-compatible encoding: non-7bit there is a high byte */
    if (cr != KORB_STR_CR_UNKNOWN) return cr == KORB_STR_CR_7BIT;
    const bool a = korb_7bit_prefix((const unsigned char *)korb_str_ptr(s), s->len) == s->len;
    if (a && KORB_STR_ENC(v) <= KORB_ENC_BINARY) KORB_STR_CR_SET(s, KORB_STR_CR_7BIT);   /* UTF-8 / US-ASCII / BINARY: ASCII-compatible */
    return a;
}
static inline uint32_t korb_str_char_bytes(const struct korb_vm *vm, uint32_t enc, const unsigned char *p, uint32_t i, uint32_t n);   /* fwd */
static RESULT korb_str_dummy_check(CTX *c, korb_value *slots, korb_value sv);   /* fwd */
static bool korb_enc_char_steppable(const struct korb_vm *vm, uint32_t enc);   /* fwd */
static uint32_t korb_enc_charcount(const struct korb_vm *vm, uint32_t enc, const char *b, uint32_t len);   /* fwd */
static uint32_t korb_enc_byteoff(const struct korb_vm *vm, uint32_t enc, const char *b, uint32_t len, uint32_t ci);   /* fwd */
static uint32_t korb_enc_char_bytes_other(const struct korb_vm *vm, uint32_t enc, const unsigned char *p, uint32_t i, uint32_t n);   /* fwd */
/* Is this encoding one byte per character?  The multi-byte families are the
 * short list, so they are the ones named here; everything else (ISO-8859-x,
 * KOI8-x, Windows-125x, IBM/CP 8-bit code pages, TIS-620, macRoman, …) is a
 * single-byte, ASCII-compatible encoding as far as character indexing goes. */
static bool korb_enc_name_single_byte(const char *name) {
    if (strncasecmp(name, "ISO-2022-JP", 11) == 0 || strncasecmp(name, "CP5022", 6) == 0) return true;   /* dummy: ASCII-8BIT's characters */
    if (korb_mb_by_name(name) != 0) return false;  /* CP949, CP936, PCK, MacJapan …: CRuby's byte-structure table */
    static const char *const multi[] = {
        "UTF-16", "UTF16", "UTF-32", "UTF32", "UTF-7", "UTF7", "EUC",
        "Shift_JIS", "SJIS", "Windows-31J", "CP932", "CP51932",
        "Big5", "GB", "ISO-2022", "stateless-ISO-2022", "Emacs-Mule",
        "UTF8", "CESU",                          /* UTF8-MAC / UTF8-KDDI / ... are UTF-8 underneath */
    };
    if (strcasecmp(name, "GB1988") == 0) return true;   /* ISO 646 Chinese: "GB" but one byte */
    if (strcasecmp(name, "UTF-16") == 0 || strcasecmp(name, "UTF-32") == 0 || strcasecmp(name, "UTF-7") == 0)
        return true;                                    /* dummy (no byte order): byte by byte, as CRuby */
    for (size_t i = 0; i < sizeof multi / sizeof multi[0]; i++)
        if (strncasecmp(name, multi[i], strlen(multi[i])) == 0) return false;
    return true;
}
/* CRuby's Encoding.aliases (generated from 4.1.0dev): an alias must share its
 * encoding's header index, or byte-identical Strings compare unequal. */
static const struct { const char *alias, *real; } korb_enc_alias_tbl[] = {
    { "646", "US-ASCII" }, { "ANSI_X3.4-1968", "US-ASCII" }, { "ASCII", "US-ASCII" },
    { "BINARY", "ASCII-8BIT" }, { "Big5-HKSCS:2008", "Big5-HKSCS" }, { "CP1250", "Windows-1250" },
    { "CP1251", "Windows-1251" }, { "CP1252", "Windows-1252" }, { "CP1253", "Windows-1253" },
    { "CP1254", "Windows-1254" }, { "CP1255", "Windows-1255" }, { "CP1256", "Windows-1256" },
    { "CP1257", "Windows-1257" }, { "CP1258", "Windows-1258" }, { "CP437", "IBM437" },
    { "CP65000", "UTF-7" }, { "CP65001", "UTF-8" }, { "CP720", "IBM720" },
    { "CP737", "IBM737" }, { "CP775", "IBM775" }, { "CP857", "IBM857" },
    { "CP860", "IBM860" }, { "CP861", "IBM861" }, { "CP862", "IBM862" },
    { "CP863", "IBM863" }, { "CP864", "IBM864" }, { "CP865", "IBM865" },
    { "CP866", "IBM866" }, { "CP869", "IBM869" }, { "CP874", "Windows-874" },
    { "CP878", "KOI8-R" }, { "CP932", "Windows-31J" }, { "CP936", "GBK" },
    { "EUC-CN", "GB2312" }, { "EUC-JISX0213", "EUC-JIS-2004" }, { "IBM850", "CP850" },
    { "ISO2022-JP", "ISO-2022-JP" }, { "ISO2022-JP2", "ISO-2022-JP-2" }, { "ISO8859-1", "ISO-8859-1" },
    { "ISO8859-10", "ISO-8859-10" }, { "ISO8859-11", "ISO-8859-11" }, { "ISO8859-13", "ISO-8859-13" },
    { "ISO8859-14", "ISO-8859-14" }, { "ISO8859-15", "ISO-8859-15" }, { "ISO8859-16", "ISO-8859-16" },
    { "ISO8859-2", "ISO-8859-2" }, { "ISO8859-3", "ISO-8859-3" }, { "ISO8859-4", "ISO-8859-4" },
    { "ISO8859-5", "ISO-8859-5" }, { "ISO8859-6", "ISO-8859-6" }, { "ISO8859-7", "ISO-8859-7" },
    { "ISO8859-8", "ISO-8859-8" }, { "ISO8859-9", "ISO-8859-9" }, { "MacJapan", "MacJapanese" },
    { "PCK", "Windows-31J" }, { "SJIS", "Windows-31J" }, { "UCS-2BE", "UTF-16BE" },
    { "UCS-4BE", "UTF-32BE" }, { "UCS-4LE", "UTF-32LE" }, { "UTF-8-HFS", "UTF8-MAC" },
    { "UTF-8-MAC", "UTF8-MAC" }, { "csWindows31J", "Windows-31J" }, { "ebcdic-cp-us", "IBM037" },
    { "euc-jp-ms", "eucJP-ms" }, { "eucCN", "GB2312" }, { "eucJP", "EUC-JP" },
    { "eucKR", "EUC-KR" }, { "eucTW", "EUC-TW" },
};
/* CRuby's Encoding.list names, so a name registered from "utf-32le" still reads as "UTF-32LE" */
static const char *const korb_enc_std_names[] = {
    "ASCII-8BIT", "UTF-8", "US-ASCII", "UTF-16BE", "UTF-16LE", "UTF-32BE", "UTF-32LE", "UTF-16",
    "UTF-32", "UTF8-MAC", "EUC-JP", "Windows-31J", "Big5", "Big5-HKSCS", "Big5-UAO", "CESU-8",
    "CP949", "Emacs-Mule", "EUC-KR", "EUC-TW", "GB18030", "GBK", "ISO-8859-1", "ISO-8859-2",
    "ISO-8859-3", "ISO-8859-4", "ISO-8859-5", "ISO-8859-6", "ISO-8859-7", "ISO-8859-8", "ISO-8859-9", "ISO-8859-10",
    "ISO-8859-11", "ISO-8859-13", "ISO-8859-14", "ISO-8859-15", "ISO-8859-16", "KOI8-R", "KOI8-U", "Shift_JIS",
    "Windows-1250", "Windows-1251", "Windows-1252", "Windows-1253", "Windows-1254", "Windows-1257", "IBM437", "IBM720",
    "IBM737", "IBM775", "CP850", "IBM852", "CP852", "IBM855", "CP855", "IBM857",
    "IBM860", "IBM861", "IBM862", "IBM863", "IBM864", "IBM865", "IBM866", "IBM869",
    "Windows-1258", "GB1988", "macCentEuro", "macCroatian", "macCyrillic", "macGreek", "macIceland", "macRoman",
    "macRomania", "macThai", "macTurkish", "macUkraine", "CP950", "CP951", "IBM037", "stateless-ISO-2022-JP",
    "eucJP-ms", "CP51932", "EUC-JIS-2004", "GB2312", "GB12345", "ISO-2022-JP", "ISO-2022-JP-2", "CP50220",
    "CP50221", "Windows-1256", "Windows-1255", "TIS-620", "Windows-874", "MacJapanese", "UTF-7", "UTF8-DoCoMo",
    "SJIS-DoCoMo", "UTF8-KDDI", "SJIS-KDDI", "ISO-2022-JP-KDDI", "stateless-ISO-2022-JP-KDDI", "UTF8-SoftBank", "SJIS-SoftBank",
};
/* A name already in the registry: registered names are canonical (fixed points of korb_enc_canon_name), so this
 * answers as the canonical scan would, without its ~170 strcasecmp per call (force_encoding asked on every call). */
static uint32_t korb_enc_index_registered(const struct korb_vm *const vm, const char *const name) {
    for (uint32_t i = KORB_ENC_OTHER_MIN; i < KORB_STR_ENC_MAX; i++)
        if (vm->str_enc_names[i] != 0 && strcasecmp(korb_sym_name(vm, vm->str_enc_names[i]), name) == 0) return i;
    return UINT32_MAX;
}
static const char *korb_enc_canon_name(const char *const name) {
    for (size_t i = 0; i < sizeof korb_enc_alias_tbl / sizeof korb_enc_alias_tbl[0]; i++)
        if (strcasecmp(name, korb_enc_alias_tbl[i].alias) == 0) return korb_enc_alias_tbl[i].real;
    for (size_t i = 0; i < sizeof korb_enc_std_names / sizeof korb_enc_std_names[0]; i++)
        if (strcasecmp(name, korb_enc_std_names[i]) == 0) return korb_enc_std_names[i];
    return name;
}
/* Map an encoding name to a header index: 0 UTF-8 / 1 US-ASCII / 2 ASCII-8BIT
 * directly; any other name is registered in vm->str_enc_names[3..] and its
 * slot index returned (character ops on it will raise until hooks exist). */
static uint32_t korb_enc_index_for_name(struct korb_vm *vm, const char *name) {
    /* Ruby matches encoding names case-insensitively ("binary" == "BINARY"), and
     * getting this wrong is silent: the name lands in the "other" registry and
     * the string reports some unrelated encoding. */
    if (strcmp(name, "UTF-8") == 0) return KORB_ENC_UTF8;         /* the common spelling first (transcode / force_encoding ask per call) */
    if (strcasecmp(name, "ASCII-8BIT") == 0 || strcasecmp(name, "BINARY") == 0) return KORB_ENC_BINARY;
    if (strcasecmp(name, "US-ASCII") == 0 || strcasecmp(name, "ASCII") == 0 || strcasecmp(name, "ANSI_X3.4-1968") == 0) return KORB_ENC_USASCII;
    if (strcasecmp(name, "UTF-8") == 0 || strcasecmp(name, "UTF8") == 0) return KORB_ENC_UTF8;
    { const uint32_t r = korb_enc_index_registered(vm, name); if (r != UINT32_MAX) return r; }
    name = korb_enc_canon_name(name);
    if (strcasecmp(name, "UTF-8") == 0) return KORB_ENC_UTF8;   /* CP65001 */
    const uint32_t sym = korb_intern(vm, name, (uint32_t)strlen(name));
    for (uint32_t i = KORB_ENC_OTHER_MIN; i < KORB_STR_ENC_MAX; i++)
        if (vm->str_enc_names[i] != 0 &&
            (vm->str_enc_names[i] == sym || strcasecmp(korb_sym_name(vm, vm->str_enc_names[i]), name) == 0)) return i;
    /* ASCII-compatible ones from the bottom, the others from KORB_ENC_NONASCII_MIN: the index alone tells which */
    const bool compat = korb_enc_name_ascii_compat(name);
    const uint32_t lo = compat ? KORB_ENC_OTHER_MIN : KORB_ENC_NONASCII_MIN, hi = compat ? KORB_ENC_NONASCII_MIN : KORB_STR_ENC_MAX;
    for (uint32_t i = lo; i < hi - 1; i++) if (vm->str_enc_names[i] == 0) {
        vm->str_enc_names[i] = sym;
        vm->str_enc_sb[i] = korb_enc_name_single_byte(name);   /* byte == character */
        vm->str_enc_mb[i] = korb_mb_by_name(name);
        return i;
    }
    /* Range full: its last slot is an overflow slot that takes the latest name
     * (and its byte/character nature).  Older strings in it are misreported, but
     * one about to be used is judged as its own encoding, not some other slot's. */
    const uint32_t ov = hi - 1;
    vm->str_enc_names[ov] = sym;
    vm->str_enc_sb[ov] = korb_enc_name_single_byte(name);
    vm->str_enc_mb[ov] = korb_mb_by_name(name);
    return ov;
}
/* Look up only: the index a name already has, or UINT32_MAX.  force_encoding
 * uses it to skip re-validating a name the registry has already seen. */
static uint32_t korb_enc_index_known(const struct korb_vm *vm, const char *name) {
    if (strcmp(name, "UTF-8") == 0) return KORB_ENC_UTF8;         /* the spelling nearly every caller uses, before the case-folding scan */
    if (strcasecmp(name, "ASCII-8BIT") == 0 || strcasecmp(name, "BINARY") == 0) return KORB_ENC_BINARY;
    if (strcasecmp(name, "US-ASCII") == 0 || strcasecmp(name, "ASCII") == 0 || strcasecmp(name, "ANSI_X3.4-1968") == 0) return KORB_ENC_USASCII;
    if (strcasecmp(name, "UTF-8") == 0) return KORB_ENC_UTF8;   /* "UTF8" is NOT a CRuby alias: let find() reject it */
    { const uint32_t r = korb_enc_index_registered(vm, name); if (r != UINT32_MAX) return r; }
    name = korb_enc_canon_name(name);
    if (strcasecmp(name, "UTF-8") == 0) return KORB_ENC_UTF8;        /* CP65001 */
    if (strcasecmp(name, "US-ASCII") == 0) return KORB_ENC_USASCII;  /* 646 */
    for (uint32_t i = KORB_ENC_OTHER_MIN; i < KORB_STR_ENC_MAX; i++)
        if (vm->str_enc_names[i] != 0 && strcasecmp(korb_sym_name(vm, vm->str_enc_names[i]), name) == 0) return i;
    return UINT32_MAX;
}
/* Register (or look up) an encoding name → its header index.  Exported for
 * parse.c, which needs the file's `# encoding:` name as a tag. */
uint32_t korb_enc_index_pub(struct korb_vm *vm, const char *name) { return korb_enc_index_for_name(vm, name); }

/* String#__encoding_tag → the header encoding index (0..7). */
static RESULT korb_m_str_enc_tag(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    return RESULT_OK(LONG2FIX((korb_sword_t)KORB_STR_ENC(KORB_REF_GET(self))));
}
/* String#__encoding_name → the encoding-name String for an "other" index (nil
 * for the three core encodings, which the prelude maps to constants). */
static RESULT korb_m_str_enc_name(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t idx = KORB_STR_ENC(KORB_REF_GET(self));
    if (idx < KORB_ENC_OTHER_MIN || idx >= KORB_STR_ENC_MAX || c->vm->str_enc_names[idx] == 0) return RESULT_OK(KORB_NIL);
    const char *nm = korb_sym_name(c->vm, c->vm->str_enc_names[idx]);
    return korb_str_new(c, slots, nm, (uint32_t)strlen(nm));
}
/* String#__enc_same?(to) → true when `to` (an Encoding, or a name String) is a name the registry already
 * maps to this string's encoding index: #encode / #encode! with nothing to convert return before the
 * prelude resolves both sides through Encoding.find (railsbench: 6.5 encode! a request, 39k instructions
 * each).  Anything else — aliases, unknown names, #to_str objects — is false and takes the full path. */
static RESULT korb_m_str_enc_same_p(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    korb_value to = KORB_SLICE_GET(a, 0);
    if (KORB_OBJECT_P(to)) to = korb_ivar_get(c, to, ID2SYM(korb_intern_lit(c->vm, "@name", 5)));   /* an Encoding */
    if (!KORB_STRING_P(to)) return RESULT_OK(KORB_FALSE);
    const KorbString *const ts = VAL2STR(to);
    char nbuf[64];
    if (ts->len == 0 || ts->len >= sizeof nbuf || memchr(korb_str_ptr(ts), '\0', ts->len) != NULL) return RESULT_OK(KORB_FALSE);   /* a NUL is an error for the full path to raise */
    memcpy(nbuf, korb_str_ptr(ts), ts->len); nbuf[ts->len] = '\0';
    const uint32_t idx = korb_enc_index_known(c->vm, nbuf);
    return RESULT_OK(idx != UINT32_MAX && idx == KORB_STR_ENC(KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE);
}
/* String#__set_encoding_tag(n) → set the encoding index in place, return self. */
static RESULT korb_m_str_set_enc_tag(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* chilled → warn and carry on, frozen → raise */
    const korb_value s = KORB_REF_GET(self);           /* after it: the warning may GC */
    const uint32_t n = FIXNUM_P(KORB_SLICE_GET(a, 0)) ? (uint32_t)FIX2LONG(KORB_SLICE_GET(a, 0)) : 0;
    KORB_STR_ENC_SET(s, n);
    return RESULT_OK(s);
}
/* String#force_encoding(enc) — set the encoding in place (enc is a name String or
 * an Encoding), return self.  Frozen-checked. */
static RESULT korb_m_str_force_encoding(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value s = KORB_REF_GET(self);
    KORB_CHECK_FROZEN(c, slots, s);          /* chilled → warn and carry on, frozen → raise */
    korb_value enc = KORB_SLICE_GET(a, 0);
    if (KORB_OBJECT_P(enc) && korb_obj_real_klass(enc) == korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8))) {
        /* EXPERIMENT FENC: an Encoding itself (rb_to_encoding asks no #to_str) under a core name: no probe, no name copy */
        const korb_value nm = korb_ivar_get(c, enc, ID2SYM(korb_intern_lit(c->vm, "@name", 5)));
        if (LIKELY(KORB_STRING_P(nm))) {
            const KorbString *const ns = VAL2STR(nm);
            const char *const np = korb_str_ptr(ns);
            uint32_t idx = UINT32_MAX;
            if (ns->len == 5 && memcmp(np, "UTF-8", 5) == 0) idx = KORB_ENC_UTF8;
            else if (ns->len == 10 && memcmp(np, "ASCII-8BIT", 10) == 0) idx = KORB_ENC_BINARY;
            else if (ns->len == 8 && memcmp(np, "US-ASCII", 8) == 0) idx = KORB_ENC_USASCII;
            if (LIKELY(idx != UINT32_MAX)) { KORB_STR_ENC_SET(KORB_REF_GET(self), idx); return RESULT_OK(KORB_REF_GET(self)); }
        }
    }
    char nbuf[64] = {0};
    korb_value shown = KORB_UNDEF;              /* the object a #to_str answered for: CRuby's "unknown encoding name" names it, not its String */
    if (!KORB_STRING_P(enc) && KORB_OBJECT_P(enc)) {   /* EXPERIMENT FENCOBJ: an Encoding is taken as one before any #to_str probe (CRuby's rb_to_encoding) */
        const korb_value encm = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
        if (KORB_CLASS_P(encm) && korb_obj_real_klass(enc) == encm) {
            const korb_value nm = korb_ivar_get(c, enc, ID2SYM(korb_intern_lit(c->vm, "@name", 5)));
            if (KORB_STRING_P(nm)) enc = nm;
        }
    }
    if (!KORB_STRING_P(enc)) {                 /* a #to_str-coercible object, or an Encoding (read @name) */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(enc) && korb_responds_to_coerce_p(c, slots, &enc, to_str)) {   /* Encoding has no #to_str → skipped */
            slots[0] = enc;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (!KORB_STRING_P(sr.value)) return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
            enc = sr.value; shown = KORB_SLICE_GET(a, 0);
        } else {
            const korb_value encm = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
            const bool is_enc = KORB_OBJECT_P(enc) && (!KORB_CLASS_P(encm) || korb_obj_real_klass(enc) == encm);   /* any other @name holder is not one */
            const korb_value nm = is_enc ? korb_ivar_get(c, enc, ID2SYM(korb_intern_lit(c->vm, "@name", 5))) : KORB_NIL;
            if (!KORB_STRING_P(nm)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, enc));
            enc = nm;
        }
    }
    { const KorbString *es = VAL2STR(enc);
      if (UNLIKELY(memchr(korb_str_ptr(es), '\0', es->len) != NULL))
          return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid encoding name (NUL byte)");
      uint32_t l = es->len < sizeof nbuf - 1 ? es->len : (uint32_t)sizeof nbuf - 1;
      memcpy(nbuf, korb_str_ptr(es), l); }
    /* A name no registry knows is an ArgumentError in CRuby, and an alias has to
     * land on the canonical encoding — both answers live in Encoding.find
     * (prelude).  Ask it once per distinct name; a name already in the registry
     * was validated when it got there. */
    const uint32_t known = korb_enc_index_known(c->vm, nbuf);
    if (LIKELY(known != UINT32_MAX)) { KORB_STR_ENC_SET(KORB_REF_GET(self), known); return RESULT_OK(KORB_REF_GET(self)); }   /* = korb_enc_index_for_name's answer */
    {
        const korb_value encm = korb_const_get(c->vm, korb_intern_lit(c->vm, "Encoding", 8));
        if (KORB_CLASS_P(encm)) {                     /* nil while the prelude itself is loading */
            slots[0] = encm; slots[1] = enc;
            if (UNLIKELY(shown != KORB_UNDEF)) slots[2] = shown;
            RESULT fr = UNLIKELY(shown != KORB_UNDEF) ? korb_send_impl(c, slots + 3, korb_intern_lit(c->vm, "__find_shown", 12), 0, 2, NULL, NULL, NULL)
                                                      : korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "find", 4), 0, 1, NULL, NULL, NULL);
            if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
            slots[0] = fr.value;                      /* root across the ivar read */
            const korb_value nm = korb_ivar_get(c, slots[0], ID2SYM(korb_intern_lit(c->vm, "@name", 5)));
            if (KORB_STRING_P(nm)) {
                const KorbString *const cs = VAL2STR(nm);
                const uint32_t l = cs->len < sizeof nbuf - 1 ? cs->len : (uint32_t)sizeof nbuf - 1;
                memset(nbuf, 0, sizeof nbuf);
                memcpy(nbuf, korb_str_ptr(cs), l);
            }
            slots[0] = 0; slots[1] = 0;
        }
    }
    KORB_STR_ENC_SET(KORB_REF_GET(self), korb_enc_index_for_name(c->vm, nbuf));
    return RESULT_OK(KORB_REF_GET(self));
}
/* Length of the valid UTF-8 sequence starting at p[i] (i<n), or 0 if the bytes
 * there are not a valid sequence (incomplete / bad continuation / overlong /
 * out-of-range / surrogate). */
static uint32_t korb_utf8_seq_len(const unsigned char *p, uint32_t i, uint32_t n) {
    const unsigned char b = p[i];
    if (b < 0x80) return 1;
    uint32_t need; unsigned char lo = 0x80, hi = 0xBF;
    if ((b & 0xE0) == 0xC0)      { need = 1; if (b < 0xC2) return 0; }   /* reject overlong */
    else if ((b & 0xF0) == 0xE0) { need = 2; if (b == 0xE0) lo = 0xA0; if (b == 0xED) hi = 0x9F; }
    else if ((b & 0xF8) == 0xF0) { need = 3; if (b == 0xF0) lo = 0x90; if (b == 0xF4) hi = 0x8F; if (b > 0xF4) return 0; }
    else return 0;
    if (i + 1 + need > n) return 0;
    if (p[i + 1] < lo || p[i + 1] > hi) return 0;          /* 2nd byte carries the range narrowing */
    if (need >= 2 && (p[i + 2] & 0xC0) != 0x80) return 0;
    if (need == 3 && (p[i + 3] & 0xC0) != 0x80) return 0;
    return need + 1;
}
static bool korb_str_utf8_valid(const KorbString *s) {
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    const uint32_t n = s->len;
    uint32_t i = 0;
    while (i < n) {
        if (p[i] < 0x80) {                                  /* ASCII runs dominate: 8 bytes a step */
            while (n - i >= 8) {
                uint64_t w; memcpy(&w, p + i, 8);
                if (w & 0x8080808080808080ULL) break;
                i += 8;
            }
            while (i < n && p[i] < 0x80) i++;
            continue;
        }
        const uint32_t l = korb_utf8_seq_len(p, i, n);
        if (!l) return false;
        i += l;
    }
    return true;
}
/* The multi-byte rules of the encoding at this index (enc_mb.h), set when the index is registered: every regexp match asks. */
static korb_mb_t korb_enc_mb_of(const struct korb_vm *vm, uint32_t enc) {
    return enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX ? 0 : vm->str_enc_mb[enc];
}
/* Broken by the multi-byte rules `trans`.  Kept as the coderange: the regexp entry asks on every match. */
static bool korb_str_trans_broken(const struct korb_vm *const vm, const korb_value sv, const korb_mb_t trans) {
    const uint32_t cr = korb_str_cr_scan(vm, sv);
    if (cr != KORB_STR_CR_UNKNOWN) return cr == KORB_STR_CR_BROKEN;
    const KorbString *const s = VAL2STR(sv);   /* ASCII-incompatible: not cached */
    return !korb_mb_valid(trans, (const unsigned char *)korb_str_ptr(s), s->len);
}
/* A multi-byte legacy encoding (EUC-JP, Shift_JIS, ...) whose bytes are broken: a regexp search raises on it. */
static bool korb_str_mb_broken_p(const struct korb_vm *const vm, const korb_value sv) {
    if (LIKELY(KORB_STR_ENC(sv) < KORB_ENC_OTHER_MIN)) return false;
    const korb_mb_t trans = korb_enc_mb_of(vm, KORB_STR_ENC(sv));
    return trans != 0 && korb_str_trans_broken(vm, sv, trans);
}
/* An ASCII-incompatible (UTF-16 / 32) string with broken units: split's mustnot_broken */
static bool __attribute__((cold, noinline)) korb_str_wide_broken_p(const struct korb_vm *const vm, const korb_value sv) {
    const uint32_t enc = KORB_STR_ENC(sv);
    return !korb_enc_ascii_compat_idx(vm, enc) && !korb_str_enc_valid(vm, VAL2STR(sv), enc);
}
/* String#valid_encoding? — true for ASCII-8BIT/US-ASCII-tagged (every byte legal)
 * and for a well-formed sequence in the string's own encoding. */
static RESULT korb_m_str_valid_encoding(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots; (void)a;
    const korb_value v = KORB_REF_GET(self);
    const uint32_t enc = KORB_STR_ENC(v);
    if (enc == KORB_ENC_BINARY) return RESULT_OK(KORB_TRUE);   /* every byte legal */
    if (enc == KORB_ENC_UTF8) return RESULT_OK(korb_str_cr_scan(c->vm, v) != KORB_STR_CR_BROKEN ? KORB_TRUE : KORB_FALSE);   /* kept */
    if (enc == KORB_ENC_USASCII) { const KorbString *s = VAL2STR(v);
        for (uint32_t i = 0; i < s->len; i++) if ((unsigned char)korb_str_ptr(s)[i] >= 0x80) return RESULT_OK(KORB_FALSE);
        return RESULT_OK(KORB_TRUE); }
    if (enc >= KORB_ENC_OTHER_MIN) {   /* "other": CRuby's byte structure, else the transcoder's tables */
        const KorbString *const s = VAL2STR(v);
        const korb_mb_t trans = korb_enc_mb_of(c->vm, enc);
        if (trans != 0) return RESULT_OK(korb_str_trans_broken(c->vm, v, trans) ? KORB_FALSE : KORB_TRUE);
        return RESULT_OK(korb_enc_bytes_valid(c->vm, enc, korb_str_ptr(s), s->len) ? KORB_TRUE : KORB_FALSE);
    }
    return RESULT_OK(korb_str_utf8_valid(VAL2STR(v)) ? KORB_TRUE : KORB_FALSE);
}
/* String#scrub([repl]) { |bad| } — replace each maximal invalid sub-sequence
 * with `repl`, the block's result, or the default (U+FFFD for UTF-8, "?" for
 * US-ASCII).  Always returns a fresh plain String in self's encoding. */
static bool korb_str_enc_valid(const struct korb_vm *vm, const KorbString *s, uint32_t enc) {
    if (enc == KORB_ENC_USASCII) {
        for (uint32_t i = 0; i < s->len; i++)
            if ((unsigned char)korb_str_ptr(s)[i] >= 0x80) return false;
        return true;
    }
    if (enc >= KORB_ENC_OTHER_MIN) {
        const korb_mb_t trans = korb_enc_mb_of(vm, enc);
        if (trans == 0) return korb_enc_bytes_valid(vm, enc, korb_str_ptr(s), s->len);   /* as #valid_encoding? */
        return korb_mb_valid(trans, (const unsigned char *)korb_str_ptr(s), s->len);
    }
    if (enc == KORB_ENC_BINARY) return true;
    return korb_str_utf8_valid(s);
}
/* str_compat_and_valid: a replacement must be well formed and in self's encoding (7-bit is fine for an
 * ASCII-compatible one).  slots[0] holds the replacement; slots[1..] is scratch. */
static RESULT korb_scrub_repl_check(CTX *c, korb_value *slots, const uint32_t enc, const bool wide) {
    const KorbString *const rs = VAL2STR(slots[0]);
    const uint32_t renc = KORB_STR_ENC(slots[0]);
    if (UNLIKELY(!korb_str_enc_valid(c->vm, rs, renc))) {
        const RESULT ir = korb_send(c, slots + 1, korb_intern_lit(c->vm, "inspect", 7), 0, 0);
        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
        const KorbString *const is = VAL2STR(ir.value);
        return korb_raise(c, slots + 1, KORB_E_ARGUMENT, 0, "replacement must be valid byte sequence '%.*s'",
                          (int)(is->len < 200 ? is->len : 200), korb_str_ptr(is));
    }
    const bool b7 = korb_enc_ascii_compat_idx(c->vm, renc) && korb_str_bytes_ascii_p(korb_str_ptr(rs), rs->len);
    if (UNLIKELY(b7 ? wide : renc != enc)) return korb_raise_enc_compat(c, slots + 1, enc, renc);
    return RESULT_OK(slots[0]);
}
static RESULT korb_m_str_scrub(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    const bool us_ascii = (enc == KORB_ENC_USASCII);   /* US-ASCII: high bytes are invalid */
    const korb_mb_t trans = korb_enc_mb_of(c->vm, enc);   /* a legacy multi-byte encoding */
    if (UNLIKELY(block != NULL && KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "both of block and replacement given");
    const uint32_t len0 = VAL2STR(KORB_REF_GET(self))->len;   /* the block must not change it (str_mod_check) */
    if (korb_str_enc_valid(c->vm, VAL2STR(KORB_REF_GET(self)), enc)) {
        /* valid (or unvalidatable) → a fresh plain String copy; the replacement
         * is NOT validated in this case (CRuby checks it only when used). */
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));
        KorbString *r = korb_str_alloc(c, slots, s->len);
        const KorbString *const s2 = VAL2STR(KORB_REF_GET(self));   /* re-read after alloc */
        memcpy(korb_str_ptr_w(r), korb_str_ptr(s2), s2->len);
        KORB_STR_ENC_SET((korb_value)r, enc);
        return RESULT_OK((korb_value)r);
    }
    /* UTF-16 / UTF-32: a character is one or two code units, so a bad sequence is whole units */
    const char *const ename = korb_enc_name_of(c->vm, enc);
    const uint32_t wunit = (!strcmp(ename, "UTF-16LE") || !strcmp(ename, "UTF-16BE")) ? 2u
                         : (!strcmp(ename, "UTF-32LE") || !strcmp(ename, "UTF-32BE")) ? 4u : 0u;
    const bool wbe = wunit && ename[6] == 'B';
    const char *rep; uint32_t replen;
    if (wunit == 2) { rep = wbe ? "\xFF\xFD" : "\xFD\xFF"; replen = 2; }                       /* U+FFFD */
    else if (wunit == 4) { rep = wbe ? "\x00\x00\xFF\xFD" : "\xFD\xFF\x00\x00"; replen = 4; }
    else if (us_ascii || trans != 0) { rep = "?"; replen = 1; }
    else          { rep = "\xEF\xBF\xBD"; replen = 3; }   /* U+FFFD */
    const bool use_arg = KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL;
    if (use_arg) {
        if (UNLIKELY(!KORB_STRING_P(KORB_SLICE_GET(a, 0))))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        slots[0] = KORB_SLICE_GET(a, 0);
        CHECK(korb_scrub_repl_check(c, slots, enc, wunit != 0));
        const KorbString *const rs = VAL2STR(slots[0]);
        replen = rs->len; rep = NULL;   /* read from slots[0] at each emit: no allocation runs in the non-block loop */
    }
    const bool use_blk = !use_arg && block != NULL;
    size_t cap = VAL2STR(KORB_REF_GET(self))->len + 4, len = 0;
    char *out = malloc(cap);
    if (!out) return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory");
    #define SCRUB_PUT(ptr, l) do { if (len + (l) + 1 > cap) { cap = (len + (l) + 1) * 2; char *nb = realloc(out, cap); if (!nb) { free(out); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "out of memory"); } out = nb; } memcpy(out + len, (ptr), (l)); len += (l); } while (0)
    uint32_t i = 0;
    while (i < VAL2STR(KORB_REF_GET(self))->len) {   /* re-read every iteration: block calls may GC-move the buffer */
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));
        const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
        const uint32_t n = s->len;
        uint32_t l, bad_end;
        if (wunit) {                                     /* one bad code unit (or the truncated tail) at a time */
            if (i + wunit > n) { l = 0; bad_end = n; }
            else {
                uint32_t cu = 0;
                for (uint32_t k = 0; k < wunit; k++) cu |= (uint32_t)p[i + (wbe ? k : wunit - 1 - k)] << (8 * (wunit - 1 - k));
                if (wunit == 4) l = (cu <= 0x10FFFFu && (cu < 0xD800u || cu > 0xDFFFu)) ? 4u : 0u;
                else if (cu >= 0xD800u && cu <= 0xDBFFu) {   /* a high surrogate needs its low one */
                    const uint32_t lo = i + 4 <= n ? (wbe ? ((uint32_t)p[i + 2] << 8 | p[i + 3]) : ((uint32_t)p[i + 3] << 8 | p[i + 2])) : 0u;
                    l = (lo >= 0xDC00u && lo <= 0xDFFFu) ? 4u : 0u;
                } else l = (cu >= 0xDC00u && cu <= 0xDFFFu) ? 0u : 2u;
                bad_end = i + wunit;
            }
            if (l) { SCRUB_PUT(p + i, l); i += l; continue; }
        } else {
        const int32_t tl = trans != 0 ? korb_mb_len(trans, p, i, n) : 0;
        l = trans != 0 ? (tl > 0 ? (uint32_t)tl : 0u)
                         : us_ascii ? (p[i] < 0x80 ? 1u : 0u) : korb_utf8_seq_len(p, i, n);
        if (l) { SCRUB_PUT(p + i, l); i += l; continue; }
        /* one replacement per maximal invalid sequence (US-ASCII: per byte) */
        bad_end = trans != 0 ? i + (uint32_t)-tl : i + 1;
        if (trans == 0 && !us_ascii && p[i] >= 0xC2 && p[i] <= 0xF4) {   /* the valid prefix of a truncated character */
            const unsigned char lo = p[i] == 0xE0 ? 0xA0 : p[i] == 0xF0 ? 0x90 : 0x80;
            const unsigned char hi = p[i] == 0xED ? 0x9F : p[i] == 0xF4 ? 0x8F : 0xBF;
            const uint32_t need = p[i] < 0xE0 ? 2u : p[i] < 0xF0 ? 3u : 4u;
            while (bad_end < n && bad_end - i < need &&
                   (bad_end == i + 1 ? (p[bad_end] >= lo && p[bad_end] <= hi) : (p[bad_end] & 0xC0) == 0x80)) bad_end++;
        }
        }
        if (use_blk) {                                   /* block form: the bad bytes (in self's encoding) → replacement String */
            char badbuf[64];                             /* stack copy: korb_str_new allocs first → p would be stale */
            const uint32_t badlen = bad_end - i < sizeof badbuf ? bad_end - i : (uint32_t)sizeof badbuf;
            memcpy(badbuf, p + i, badlen);
            slots[0] = UNWRAP(korb_str_new(c, slots, badbuf, badlen));
            KORB_STR_ENC_SET(slots[0], enc);
            RESULT br = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self);
            if (UNLIKELY(br.state != KORB_NORMAL)) { free(out); return br; }
            if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len != len0)) { free(out); return korb_raise(c, slots, KORB_E_RUNTIME, 0, "string modified"); }
            if (UNLIKELY(!KORB_STRING_P(br.value))) {
                free(out);
                return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, br.value));
            }
            slots[0] = br.value;
            const RESULT cr = korb_scrub_repl_check(c, slots, enc, wunit != 0);
            if (UNLIKELY(cr.state != KORB_NORMAL)) { free(out); return cr; }
            const KorbString *const bs = VAL2STR(slots[0]);
            SCRUB_PUT(korb_str_ptr(bs), bs->len);
        } else {
            SCRUB_PUT(use_arg ? korb_str_ptr(VAL2STR(slots[0])) : rep, replen);
        }
        i = bad_end;
    }
    #undef SCRUB_PUT
    RESULT r = korb_str_new(c, slots, out, (uint32_t)len);
    free(out);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, enc);
    return r;
}
/* String#b — a duplicate tagged ASCII-8BIT. */
static RESULT korb_m_str_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    uint32_t len = SELF_STR->len;
    KorbString *r = korb_str_alloc(c, slots, len);
    memcpy(korb_str_ptr_w(r), korb_str_ptr(SELF_STR), len);   /* SELF_STR re-read after alloc */
    KORB_STR_ENC_SET((korb_value)r, KORB_ENC_BINARY);
    return RESULT_OK((korb_value)r);
}
/* String#-@ → a frozen string (self if already frozen, else a frozen copy). */
/* A chilled literal is not frozen as far as Ruby is concerned, so -@ / +@ must
 * hand back a DIFFERENT object for it, exactly as they do for a mutable String. */
static bool korb_str_chilled_p(korb_value v) {
    return KORB_STRING_P(v) && (((const AroObjectHeader *)(uintptr_t)v)->flags & KORB_FL_CHILLED) != 0;
}
/* prelude-internal: StringIO treats a chilled literal as read-only for the encoding (CRuby). */
static RESULT korb_m_str_chilled_q(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)c; (void)slots; (void)a;
    return RESULT_OK(korb_str_chilled_p(KORB_REF_GET(self)) ? KORB_TRUE : KORB_FALSE);
}
/* String#-@ / #dedup: the interned (fstring-pool) String for these bytes, as
 * CRuby's rb_fstring.  A bare frozen receiver becomes the pool entry itself. */
static RESULT korb_m_str_uminus(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    struct korb_vm *const vm = c->vm;
    const korb_value sv = KORB_REF_GET(self);
    const KorbString *const s = VAL2STR(sv);
    const uint32_t enc = KORB_STR_ENC(sv), len = s->len;
    const bool frozen = korb_str_is_frozen(sv) && !korb_str_chilled_p(sv);
    const bool bare = korb_exact_class_p(c, sv, KORB_C_STRING) &&
                      !(((const AroObjectHeader *)(uintptr_t)sv)->flags & KORB_FL_HAS_IVARS);
    if (!bare) {                                        /* ivars / subclass: never interned (CRuby returns str) */
        if (frozen) return RESULT_OK(sv);
        slots[0] = sv;
        RESULT r = korb_send(c, slots + 1, korb_intern_lit(vm, "dup", 3), 0, 0);   /* a frozen private copy, same class */
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (AROH_IS_GC_OBJECT(r.value)) {
            AroObjectHeader *const h = (AroObjectHeader *)(uintptr_t)r.value;
            h->flags = (uint16_t)((h->flags & ~(KORB_FL_CHILLED | KORB_FL_CHILLED_SYM)) | KORB_FL_FROZEN);
        }
        return r;
    }
    { const korb_value hit = korb_fstr_find(vm, korb_str_ptr(s), len, enc); if (hit) return RESULT_OK(hit); }
    /* CRuby adopts a frozen receiver when no literal anywhere has its bytes (every literal's content is an fstring
     * from compile time on): `"lit".dup.freeze` then `-it` gives the literal's entry, `-("x#{rand}".freeze)` itself */
    if (frozen && !korb_lit_maybe(vm, korb_str_ptr(s), len)) {
        korb_fstr_adopt(vm, sv);
        return RESULT_OK(sv);
    }
    char *const bytes = malloc(len ? len : 1);          /* stable across the pool's alloc (self may move) */
    if (!bytes) abort();
    memcpy(bytes, korb_str_ptr(s), len);
    const korb_value r = korb_fstr_get(c, slots, bytes, len, enc);
    free(bytes);
    return RESULT_OK(r);
}
static RESULT korb_m_obj_dup(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (int_float_ext.c) */
/* String#dup (CRuby rb_str_dup_m): a bare String copies its bytes and encoding; a subclass, a singleton,
 * generic ivars or a finalizer take Kernel#dup's path (#initialize_dup runs only there, as in CRuby). */
static RESULT korb_m_str_dup(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const korb_value v = KORB_REF_GET(self);
    if (UNLIKELY((((const AroObjectHeader *)(uintptr_t)v)->flags & (KORB_FL_HAS_KLASS | KORB_FL_HAS_IVARS)) || c->vm->finalizers_active))
        return korb_m_obj_dup(c, slots, self, a);
    const uint32_t len = VAL2STR(v)->len;
    KorbString *const r = korb_str_alloc(c, slots, len);
    const korb_value s = KORB_REF_GET(self);                 /* re-read after alloc/GC */
    memcpy(korb_str_ptr_w(r), korb_str_ptr(VAL2STR(s)), len);
    KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(s));
    return RESULT_OK((korb_value)r);
}
/* String#+@ → a mutable string (self if already mutable, else an unfrozen copy).  The copy is the
 * built-in dup's, not a #dup send: CRuby's str_uplus calls rb_str_dup (railsbench: 16k sends an iteration). */
static RESULT korb_m_str_plus_at(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    if (!korb_str_is_frozen(KORB_REF_GET(self))) return RESULT_OK(KORB_REF_GET(self));
    slots[0] = KORB_REF_GET(self);
    RESULT r = korb_m_obj_dup(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(slots + 1, 0));
    if (LIKELY(r.state == KORB_NORMAL) && AROH_IS_GC_OBJECT(r.value))         /* the copy is plainly mutable */
        ((AroObjectHeader *)(uintptr_t)r.value)->flags &= (uint16_t)~(KORB_FL_CHILLED | KORB_FL_CHILLED_SYM | KORB_FL_FROZEN);
    return r;
}
/* String#to_sym — the Symbol keeps self's encoding (an ASCII-only name normalises
 * to US-ASCII inside korb_intern_enc), and malformed bytes are refused. */
static RESULT korb_raise_sym_enc_at(CTX *c, korb_value *slots, korb_value sv, const uint32_t line) {
    const KorbString *const s = VAL2STR(sv);
    const uint32_t enc = KORB_STR_ENC(sv);
    {
        const char *const d = korb_str_ptr(s);
        char esc[128];
        uint32_t o = 0;
        for (uint32_t i = 0; i < s->len && o + 5 < sizeof esc; i++) {   /* CRuby quotes the name inspect-style */
            const unsigned char b = (unsigned char)d[i];
            if (b >= 0x20 && b < 0x7f && b != '"' && b != '\\') esc[o++] = (char)b;
            else o += (uint32_t)snprintf(esc + o, sizeof esc - o, "\\x%02X", b);
        }
        esc[o] = '\0';
        char msg[192];
        snprintf(msg, sizeof msg, "invalid symbol in encoding %s :\"%s\"", korb_enc_name_of(c->vm, enc), esc);
        slots[0] = korb_const_get(c->vm, korb_intern_lit(c->vm, "EncodingError", 13));
        return korb_raise_as(c, slots + 1, slots[0], line, "%s", msg);
    }
}
RESULT korb_raise_sym_enc(CTX *c, korb_value *slots, korb_value sv) { return korb_raise_sym_enc_at(c, slots, sv, 0); }
/* The String's Symbol (EncodingError for invalid bytes).  node_dsym calls it directly: `:"a#{x}"` is not a #to_sym send. */
RESULT korb_str_intern_sym(CTX *c, korb_value *slots, const korb_value sv, const uint32_t line) {
    const KorbString *const s = VAL2STR(sv);
    const uint32_t enc = KORB_STR_ENC(sv);
    /* CRuby checks coderange only for ASCII-compatible encodings (sym_check_asciionly), so broken UTF-16/32 interns */
    if (UNLIKELY(!korb_str_enc_valid(c->vm, s, enc) && korb_enc_ascii_compat_idx(c->vm, enc) && enc != KORB_ENC_USASCII))   /* US-ASCII: interned as is (CRuby) */
        return korb_raise_sym_enc_at(c, slots, sv, line);
    return RESULT_OK(ID2SYM(korb_intern_enc(c->vm, korb_str_ptr(s), s->len, enc)));
}
static RESULT korb_m_str_to_sym(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    return korb_str_intern_sym(c, slots, KORB_REF_GET(self), 0);
}
/* Validate case-mapping options (the mapping itself stays ASCII-only).  op:
 * 0=upcase 1=downcase 2=capitalize 3=swapcase.  Accepts () | :ascii | :turkic |
 * :lithuanian | :fold (downcase only) | {:turkic,:lithuanian}; else ArgumentError. */
static RESULT korb_str_case_opts(CTX *c, korb_value *slots, korb_slice a, int op) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (n == 0) return RESULT_OK(KORB_NIL);
    struct korb_vm *const vm = c->vm;
    const uint32_t s_ascii = korb_intern_lit(vm, "ascii", 5), s_turkic = korb_intern_lit(vm, "turkic", 6),
                   s_lith = korb_intern_lit(vm, "lithuanian", 10), s_fold = korb_intern_lit(vm, "fold", 4);
    uint32_t id[2] = {0, 0};
    if (UNLIKELY(n > 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too many options");
    for (uint32_t i = 0; i < n; i++) {
        const korb_value v = KORB_SLICE_GET(a, i);
        if (UNLIKELY(!SYMBOL_P(v)) && i == 0) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid option");
        id[i] = SYMBOL_P(v) ? SYM2ID(v) : 0;           /* a non-Symbol second option is "invalid second option" below */
    }
    if (id[0] == s_turkic || id[0] == s_lith) {        /* the order rb_check_case_options reads them in */
        if (n == 2 && id[1] != (id[0] == s_turkic ? s_lith : s_turkic))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid second option");
    } else if (UNLIKELY(n == 2)) {
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "too many options");
    } else if (id[0] == s_fold) {
        if (UNLIKELY(op != 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "option :fold only allowed for downcasing");
    } else if (UNLIKELY(id[0] != s_ascii)) {
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid option");
    }
    /* 1 = :ascii (restrict to a-z/A-Z), 2 = :fold (case folding), 3 = :turkic
     * (dotless i), 0 = the default full mapping.  :lithuanian falls back to the
     * default (its extra dot-above rules need combining-class data). */
    if (id[0] == s_ascii) return RESULT_OK(LONG2FIX(1));
    if (id[0] == s_fold)  return RESULT_OK(LONG2FIX(2));
    if (id[0] == s_turkic || id[1] == s_turkic) return RESULT_OK(LONG2FIX(3));
    return RESULT_OK(LONG2FIX(0));
}
#include "unicode_case.h"

/* Simple (1:1) case mapping from the generated tables; ASCII stays branch-only. */
static uint32_t korb_case_cp(uint32_t cp, int to_upper) {
    if (cp < 0x80) {
        if (to_upper) return (cp >= 'a' && cp <= 'z') ? cp - 32 : cp;
        return (cp >= 'A' && cp <= 'Z') ? cp + 32 : cp;
    }
    const struct korb_case_pair *const tbl = to_upper ? korb_case_up : korb_case_down;
    uint32_t lo = 0, hi = (to_upper ? KORB_CASE_UP_N : KORB_CASE_DOWN_N);
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (tbl[mid].from < cp) lo = mid + 1;
        else if (tbl[mid].from > cp) hi = mid;
        else return tbl[mid].to;
    }
    return cp;
}

/* Multi-character mapping (ß → SS, ǰ → J̌, fold forms), or NULL. */
static const char *korb_case_multi(uint32_t cp, const struct korb_case_multi *tbl, uint32_t n) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (tbl[mid].from < cp) lo = mid + 1;
        else if (tbl[mid].from > cp) hi = mid;
        else return tbl[mid].to;
    }
    return NULL;
}

/* Encode cp as UTF-8 into dst; returns the byte count. */
static uint32_t korb_utf8_put(char *dst, uint32_t cp) {
    if (cp < 0x80)    { dst[0] = (char)cp; return 1; }
    if (cp < 0x800)   { dst[0] = (char)(0xC0 | (cp >> 6));  dst[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { dst[0] = (char)(0xE0 | (cp >> 12)); dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
                        dst[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    dst[0] = (char)(0xF0 | (cp >> 18)); dst[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    dst[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); dst[3] = (char)(0x80 | (cp & 0x3F)); return 4;
}

/* UTF-8-aware case transform.  op: 0=upcase 1=downcase 2=capitalize 3=swapcase
 * 4=casefold.  Writes into a malloc'd buffer (the result can be LONGER than the
 * source: "ß".upcase is "SS"), which the caller frees.  *out_len gets the byte
 * length; the return value says whether anything changed. */
static bool korb_case_transform_buf(const struct korb_vm *vm, uint32_t enc,
                                    const char *src, uint32_t len, int op, int mode,
                                    char **out, uint32_t *out_len) {
    const bool ascii_only = (mode == 1);
    /* EUC-JP / Shift_JIS / Windows-31J carry no case repertoire outside ASCII,
     * and a Shift_JIS trail byte can be an ASCII letter — step characters there
     * and leave anything wider than one byte (or >= 0x80) alone. */
    const bool stepped = enc != KORB_ENC_UTF8 && !KORB_ENC_SB(vm, enc) && korb_enc_ascii_compat_idx(vm, enc);
    const bool turkic = (mode == 3);
    const bool single_byte = enc != KORB_ENC_UTF8 && KORB_ENC_SB(vm, enc);
    if (mode == 2 && op == 1) op = 4;                   /* downcase(:fold) */
    /* worst case is 3x (a 1-byte cp mapping to a 3-byte one, or ß → SS), +1 NUL */
    char *const dst = malloc((size_t)len * 3 + 4);
    if (!dst) abort();
    bool changed = false;
    uint32_t i = 0, ci = 0, w = 0;
    while (i < len) {
        const unsigned char b = (unsigned char)src[i];
        uint32_t clen;
        if (UNLIKELY(stepped)) {
            clen = korb_str_char_bytes(vm, enc, (const unsigned char *)src, i, len);
            if (!clen) clen = 1;
            if (clen > 1 || b >= 0x80) { memcpy(dst + w, src + i, clen); w += clen; i += clen; ci++; continue; }
        } else if (single_byte) {
            clen = 1;                                   /* ASCII-8BIT, Latin-1 & co.: every byte is a character */
        } else {
            clen = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
            if (i + clen > len) clen = 1;
        }
        if (ascii_only && b >= 0x80) { memcpy(dst + w, src + i, clen); w += clen; i += clen; ci++; continue; }   /* any non-ASCII byte is left alone */
        uint32_t cp;
        switch (clen) {
          case 1:  cp = b; break;
          case 2:  cp = ((uint32_t)(b & 0x1F) << 6) | ((unsigned char)src[i+1] & 0x3F); break;
          case 3:  cp = ((uint32_t)(b & 0x0F) << 12) | (((unsigned char)src[i+1] & 0x3F) << 6)
                        | ((unsigned char)src[i+2] & 0x3F); break;
          default: cp = ((uint32_t)(b & 0x07) << 18) | (((unsigned char)src[i+1] & 0x3F) << 12)
                        | (((unsigned char)src[i+2] & 0x3F) << 6) | ((unsigned char)src[i+3] & 0x3F); break;
        }
        const char *const tw = op == 2 && ci == 0 ? korb_case_multi(cp, korb_case_title, KORB_CASE_TITLE_N)   /* ǳ → ǲ */
                             : op == 3 ? korb_case_multi(cp, korb_case_swap, KORB_CASE_SWAP_N) : NULL;           /* ǲ → dZ */
        if (UNLIKELY(tw != NULL)) {
            const uint32_t tl = (uint32_t)strlen(tw);
            if (tl != clen || memcmp(tw, src + i, clen) != 0) changed = true;
            memcpy(dst + w, tw, tl); w += tl;
            i += clen; ci++;
            continue;
        }
        int to_upper;
        if (op == 0) to_upper = 1;
        else if (op == 1 || op == 4) to_upper = 0;
        else if (op == 2) to_upper = (ci == 0) ? 1 : 0;                 /* capitalize */
        else {                                                          /* swapcase */
            if (korb_case_cp(cp, 0) != cp ||
                korb_case_multi(cp, korb_case_down_multi, KORB_CASE_DOWN_MULTI_N)) to_upper = 0;
            else if (korb_case_cp(cp, 1) != cp ||
                     korb_case_multi(cp, korb_case_up_multi, KORB_CASE_UP_MULTI_N)) to_upper = 1;
            else { memcpy(dst + w, src + i, clen); w += clen; i += clen; ci++; continue; }
        }
        if (turkic) {                                   /* Turkic dotted/dotless i */
            if (to_upper && cp == 'i')  { w += korb_utf8_put(dst + w, 0x130); changed = true; i += clen; ci++; continue; }
            if (!to_upper && cp == 'I') { w += korb_utf8_put(dst + w, 0x131); changed = true; i += clen; ci++; continue; }
            if (!to_upper && cp == 0x130) { dst[w++] = 'i'; changed = true; i += clen; ci++; continue; }
        }
        const char *multi = NULL;
        if (op == 4) multi = korb_case_multi(cp, korb_case_fold_multi, KORB_CASE_FOLD_MULTI_N);
        if (multi == NULL)
            multi = to_upper ? korb_case_multi(cp, korb_case_up_multi, KORB_CASE_UP_MULTI_N)
                             : korb_case_multi(cp, korb_case_down_multi, KORB_CASE_DOWN_MULTI_N);
        if (multi != NULL) {
            uint32_t ml = (uint32_t)strlen(multi);
            if (op == 2 && ci == 0) {
                /* capitalize keeps only the FIRST character of a multi-char
                 * upcase in upper case ("ß".capitalize is "Ss", not "SS") */
                char *tail; uint32_t tlen;
                const unsigned char m0 = (unsigned char)multi[0];
                const uint32_t flen = m0 < 0x80 ? 1u : m0 >= 0xF0 ? 4u : m0 >= 0xE0 ? 3u : 2u;
                memcpy(dst + w, multi, flen); w += flen;
                /* mode 0: the tail comes from the special-casing table, so :turkic does not touch it ("ﬃ" → "Ffi", not "Ffı") */
                korb_case_transform_buf(vm, KORB_ENC_UTF8, multi + flen, ml - flen, 1, 0, &tail, &tlen);
                memcpy(dst + w, tail, tlen); w += tlen;
                free(tail);
            } else {
                memcpy(dst + w, multi, ml); w += ml;
            }
            changed = true;
            i += clen; ci++;
            continue;
        }
        const uint32_t m = korb_case_cp(cp, to_upper);
        w += korb_utf8_put(dst + w, m);
        if (m != cp) changed = true;
        i += clen; ci++;
    }
    dst[w] = '\0';
    *out = dst;
    *out_len = w;
    return changed;
}

/* korb_case_transform_buf decodes UTF-8, so a string in a non-ASCII-compatible
 * encoding (UTF-16/32) has to go through UTF-8 and back.  sp[0..] is scratch;
 * the mapped copy is returned, or KORB_NIL when the round trip is unavailable. */
static RESULT korb_tc_convert(CTX *c, korb_value *slots, korb_value src, const char *fromb, const char *tob, bool *ok);   /* fwd (transcode.c) */
static RESULT korb_str_case_wide(CTX *c, korb_value *sp, korb_ref self, int op, int mode) {
    const char *const ename = korb_enc_name_of(c->vm, KORB_STR_ENC(KORB_REF_GET(self)));
    bool ok = false;
    sp[0] = UNWRAP(korb_tc_convert(c, sp, KORB_REF_GET(self), ename, "UTF-8", &ok));
    char *buf; uint32_t blen;
    if (!ok) {
        if (!KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)))) return RESULT_OK(KORB_NIL);
        goto per_char;                                  /* a byte with no Unicode mapping (Windows-1252 0x81) */
    }
    { const KorbString *const u = VAL2STR(sp[0]);
      korb_case_transform_buf(c->vm, KORB_ENC_UTF8, korb_str_ptr(u), u->len, op, mode, &buf, &blen); }
    const RESULT nr = korb_str_new(c, sp + 1, buf, blen);
    free(buf);
    if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
    sp[0] = nr.value;
    KORB_STR_ENC_SET(sp[0], KORB_ENC_UTF8);
    sp[0] = UNWRAP(korb_tc_convert(c, sp + 1, sp[0], "UTF-8", ename, &ok));
    if (ok || !KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)))) return RESULT_OK(ok ? sp[0] : KORB_NIL);
  per_char:;
    /* a single-byte string whose mapped form leaves its repertoire (Latin-1 "µ".upcase is U+039C):
     * map character by character, keeping one that does not come back (CRuby's tables have no such pair) */
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    const uint32_t len = VAL2STR(KORB_REF_GET(self))->len;
    unsigned char *const src = malloc(len ? len : 1);
    unsigned char *const out = malloc((size_t)len * 3 + 1);
    if (!src || !out) abort();
    memcpy(src, korb_str_ptr(VAL2STR(KORB_REF_GET(self))), len);
    uint32_t w = 0;
    RESULT err = RESULT_OK(KORB_NIL);
    for (uint32_t i = 0; i < len && err.state == KORB_NORMAL; i++) {
        const int cop = op == 2 ? (i == 0 ? 0 : 1) : op;    /* capitalize: the first up, the rest down */
        sp[0] = UNWRAP(korb_str_new(c, sp + 1, (const char *)src + i, 1));
        KORB_STR_ENC_SET(sp[0], enc);
        bool k1 = false, k2 = false;
        RESULT r1 = korb_tc_convert(c, sp + 1, sp[0], ename, "UTF-8", &k1);
        if (r1.state != KORB_NORMAL) { err = r1; break; }
        if (k1) {
            const KorbString *const u = VAL2STR(r1.value);
            korb_case_transform_buf(c->vm, KORB_ENC_UTF8, korb_str_ptr(u), u->len, cop, mode, &buf, &blen);
            const RESULT mr = korb_str_new(c, sp + 1, buf, blen);
            free(buf);
            if (mr.state != KORB_NORMAL) { err = mr; break; }
            sp[1] = mr.value;
            KORB_STR_ENC_SET(sp[1], KORB_ENC_UTF8);
            RESULT r2 = korb_tc_convert(c, sp + 2, sp[1], "UTF-8", ename, &k2);
            if (r2.state != KORB_NORMAL) { err = r2; break; }
            if (!k2) {                                  /* "İ".downcase is "i" + U+0307: its first character (CRuby's table) */
                const KorbString *const m1 = VAL2STR(sp[1]);
                const unsigned char m0 = m1->len ? (unsigned char)korb_str_ptr(m1)[0] : 0;
                const uint32_t fl = m0 < 0x80 ? 1u : m0 >= 0xF0 ? 4u : m0 >= 0xE0 ? 3u : 2u;
                if (m1->len == fl + 2 && (unsigned char)korb_str_ptr(m1)[fl] == 0xCC &&
                    (unsigned char)korb_str_ptr(m1)[fl + 1] == 0x87) {   /* only a trailing U+0307 is dropped */
                    char head[4];                         /* copied out: korb_str_new allocates before it reads */
                    memcpy(head, korb_str_ptr(m1), fl);
                    const RESULT fr1 = korb_str_new(c, sp + 2, head, fl);
                    if (fr1.state != KORB_NORMAL) { err = fr1; break; }
                    sp[2] = fr1.value;
                    KORB_STR_ENC_SET(sp[2], KORB_ENC_UTF8);
                    r2 = korb_tc_convert(c, sp + 3, sp[2], "UTF-8", ename, &k2);
                    if (r2.state != KORB_NORMAL) { err = r2; break; }
                }
            }
            if (k2) { const KorbString *const m = VAL2STR(r2.value); memcpy(out + w, korb_str_ptr(m), m->len); w += m->len; continue; }
        }
        out[w++] = src[i];
    }
    free(src);
    if (err.state != KORB_NORMAL) { free(out); return err; }
    const RESULT fr = korb_str_new(c, sp, (const char *)out, w);
    free(out);
    if (fr.state == KORB_NORMAL) KORB_STR_ENC_SET(fr.value, enc);
    return fr;
}

/* transform-into-new-string helper (op: 0=upcase 1=downcase 2=capitalize 3=swapcase, else reverse) */
/* CRuby refuses to case-map a string whose bytes are not well formed in its own
 * encoding ("input string invalid").  ASCII-8BIT is exempt: every byte is legal
 * there and only the ASCII range is mapped. */
static bool korb_str_case_invalid(CTX *c, korb_value v)
{
    const uint32_t enc = KORB_STR_ENC(v);
    /* Only a MULTI-byte encoding can be broken in a way CRuby refuses: in a
     * single-byte one (ASCII-8BIT, US-ASCII, Latin-1) every byte stands on its
     * own, and an out-of-repertoire byte is simply left alone. */
    if (KORB_ENC_SB(c->vm, enc)) return false;
    const KorbString *const s = VAL2STR(v);
    return !korb_str_enc_valid(c->vm, s, enc);         /* as #valid_encoding? (an unmapped EUC-JP code is still valid) */
}
/* count / delete: tr_setup_table's codepoint loop also refuses a US-ASCII string with a high byte (is_broken_string) */
static bool __attribute__((cold, noinline)) korb_str_tr_invalid(CTX *c, korb_value v)
{
    if (KORB_STR_ENC(v) == KORB_ENC_USASCII) return !korb_str_bytes_ascii(v);
    return korb_str_case_invalid(c, v);
}
/* The single-byte encodings CRuby case-maps beyond ASCII (Onigmo's ISO-8859 / Windows-125x case tables);
 * KOI8-R, the IBM / mac pages, Windows-1255 ... map ASCII only. */
static bool korb_sb_enc_cases_p(const struct korb_vm *vm, const uint32_t enc) {
    static const char *const names[] = { "ISO-8859-1", "ISO-8859-2", "ISO-8859-3", "ISO-8859-4", "ISO-8859-5", "ISO-8859-7",
        "ISO-8859-9", "ISO-8859-10", "ISO-8859-13", "ISO-8859-14", "ISO-8859-15", "ISO-8859-16",
        "Windows-1250", "Windows-1251", "Windows-1252", "Windows-1253", "Windows-1254", "Windows-1257", NULL };
    const char *const n = korb_enc_name_of(vm, enc);
    for (size_t i = 0; names[i]; i++) if (strcmp(n, names[i]) == 0) return true;
    return false;
}
static RESULT korb_str_transform(CTX *c, korb_value *slots, korb_ref self, int op, int mode) {
    CHECK(korb_str_dummy_check(c, slots, KORB_REF_GET(self)));   /* rb_str_check_dummy_enc */
    if (op >= 0 && op <= 3 && UNLIKELY(korb_str_case_invalid(c, KORB_REF_GET(self))) &&
        !(mode == 1 && op != 3 && KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8))   /* UTF-8 :ascii up/down/capitalize map bytes, broken or not (swapcase still refuses, as CRuby) */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "input string invalid");
    /* ASCII-8BIT / US-ASCII hold no multi-byte characters and no accented
     * repertoire: CRuby maps only the ASCII range and leaves high bytes alone. */
    if (op >= 0 && op <= 3 && mode != 1) {             /* … and so do the single-byte pages CRuby has no case table for */
        const uint32_t e_ = KORB_STR_ENC(KORB_REF_GET(self));
        if (e_ == KORB_ENC_BINARY || e_ == KORB_ENC_USASCII ||
            (KORB_ENC_SB(c->vm, e_) && e_ != KORB_ENC_BINARY && e_ != KORB_ENC_USASCII && !korb_sb_enc_cases_p(c->vm, e_)))
            mode = 1;
    }
    uint32_t len = SELF_STR->len;
    KorbString *r = korb_str_alloc(c, slots, len);
    const KorbString *s = SELF_STR;   /* re-read after alloc (GC may have moved it) */
    KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC((korb_value)s));   /* preserve encoding */
    if (op >= 0 && op <= 4) {                       /* the mapped form may be longer, so build it first */
        const uint32_t ce_ = KORB_STR_ENC(KORB_REF_GET(self));
        if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, ce_) ||   /* Latin-1 & co.: case-map through UTF-8 and back */
                     (KORB_ENC_SB(c->vm, ce_) && ce_ != KORB_ENC_BINARY && ce_ != KORB_ENC_USASCII && mode != 1 &&
                      !korb_str_bytes_ascii(KORB_REF_GET(self))))) {
            const RESULT wr = korb_str_case_wide(c, slots, self, op, mode);
            if (UNLIKELY(wr.state != KORB_NORMAL) || wr.value != KORB_NIL) return wr;
            s = SELF_STR;                           /* declined, possibly after allocating */
        }
        char *buf; uint32_t blen;
        korb_case_transform_buf(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), korb_str_ptr(s), len, op, mode, &buf, &blen);
        RESULT nr = korb_str_new(c, slots, buf, blen);
        free(buf);
        if (LIKELY(nr.state == KORB_NORMAL))
            KORB_STR_ENC_SET(nr.value, KORB_STR_ENC(KORB_REF_GET(self)));
        return nr;
    }
    for (uint32_t i = 0; i < len; i++) korb_str_ptr_w(r)[i] = korb_str_ptr(s)[len - 1 - i];   /* reverse */
    return RESULT_OK((korb_value)r);
}
static RESULT korb_m_str_upcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a)     { RESULT o = korb_str_case_opts(c, slots, a, 0); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform(c, slots, self, 0, (int)FIX2LONG(o.value)); }
static RESULT korb_m_str_downcase(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { RESULT o = korb_str_case_opts(c, slots, a, 1); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform(c, slots, self, 1, (int)FIX2LONG(o.value)); }
static RESULT korb_m_str_capitalize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { RESULT o = korb_str_case_opts(c, slots, a, 2); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform(c, slots, self, 2, (int)FIX2LONG(o.value)); }
/* String#reverse — reverse CHARACTERS (UTF-8 sequences kept intact), not bytes. */
static RESULT korb_m_str_reverse(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && !korb_enc_char_steppable(c->vm, enc)
        && !korb_str_bytes_ascii(KORB_REF_GET(self))) return korb_str_enc_notimpl(c, slots, KORB_REF_GET(self));
    uint32_t len = SELF_STR->len;
    KorbString *r = korb_str_alloc(c, slots, len);
    char *const sd = korb_str_data(KORB_REF_GET(self));  /* borrow: no alloc below */
    char *const rd = korb_str_data_w((korb_value)r);
    KORB_STR_ENC_SET((korb_value)r, enc);                     /* preserve encoding */
    uint32_t wi = len, i = 0;
    while (i < len) {
        const uint32_t clen = korb_str_char_bytes(c->vm, enc, (const unsigned char *)sd, i, len);   /* char-aware */
        wi -= clen;
        memcpy(rd + wi, sd + i, clen);
        i += clen;
    }
    return RESULT_OK((korb_value)r);
}

/* byte-substring search: index of needle in hay[0..hlen), or -1 (empty matches at 0).
 * memchr picks the candidate starts — a memcmp per byte left index/include?/split
 * scanning one byte at a time. */
static int32_t
korb_byte_find(const char *const hay, const uint32_t hlen, const char *const needle, const uint32_t nlen)
{
    if (nlen == 0) return 0;
    if (nlen > hlen) return -1;
    const char *const last = hay + (hlen - nlen);
    const int c0 = (unsigned char)needle[0];
    for (const char *p = hay; p <= last; ) {
        const char *const q = (const char *)memchr(p, c0, (size_t)(last - p) + 1);
        if (q == NULL) return -1;
        if (nlen == 1 || memcmp(q + 1, needle + 1, nlen - 1) == 0) return (int32_t)(q - hay);
        p = q + 1;
    }
    return -1;
}

static inline bool korb_is_ws(unsigned char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}
/* The code unit (1, 2 or 4 bytes) at p[i]. */
static inline uint32_t korb_split_unit(const char *const restrict p, const uint32_t i, const uint32_t u, const bool be) {
    const unsigned char *const q = (const unsigned char *)p + i;
    if (u == 1) return q[0];
    if (u == 2) return be ? ((uint32_t)q[0] << 8 | q[1]) : ((uint32_t)q[1] << 8 | q[0]);
    return be ? ((uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3])
              : ((uint32_t)q[3] << 24 | (uint32_t)q[2] << 16 | (uint32_t)q[1] << 8 | q[0]);
}
static inline bool korb_split_ws_at(const char *const restrict p, const uint32_t i, const uint32_t n, const uint32_t u, const bool be) {
    if (i + u > n) return false;
    const uint32_t v = korb_split_unit(p, i, u, be);
    return v < 0x80 && korb_is_ws((unsigned char)v);
}

/* Length of the leading all-ASCII run within the first `n` bytes.  Word-at-a-time:
 * over that run a character index IS the byte index, so every character walk can
 * skip it. */
/* All of the first `n` bytes ASCII?  Kept separate from korb_ascii_prefix: with
 * no index to carry out, gcc vectorises this loop. */
static inline bool
korb_ascii_span(const unsigned char *const p, const uint32_t n)
{
    uint64_t acc = 0;
    uint32_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + i, 8); acc |= w; }
    for (; i < n; i++) acc |= p[i];
    return (acc & 0x8080808080808080ULL) == 0;
}
static inline uint32_t
korb_ascii_prefix(const unsigned char *const p, const uint32_t n)
{
    uint32_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        memcpy(&w, p + i, 8);
        if (w & 0x8080808080808080ULL) break;
    }
    for (; i < n; i++) if (p[i] & 0x80u) break;
    return i;
}

/* VALID UTF-8 only (the coderange says so): a character is a non-continuation byte, counted 8 at a time
 * (CRuby's count_utf8_lead_bytes_with_word / str_utf8_nth) */
static inline uint32_t korb_utf8_leads_word(uint64_t d) {
    d = ((d >> 6) | (~d >> 7)) & 0x0101010101010101ULL;   /* byte bit 0: bit 6 set or bit 7 clear */
    d += d >> 8; d += d >> 16; d += d >> 32;              /* the byte sum (no -mpopcnt: popcountll is a libgcc call) */
    return (uint32_t)(d & 0xF);
}
static uint32_t korb_utf8_count_valid(const unsigned char *const p, const uint32_t n) {
    uint32_t i = 0, k = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + i, 8); k += korb_utf8_leads_word(w); }
    for (; i < n; i++) k += (p[i] & 0xC0) != 0x80;
    return k;
}
/* the byte offset nth characters after the character at off (clamped to len) */
static uint32_t korb_utf8_step_valid(const unsigned char *const p, const uint32_t len, uint32_t off, uint32_t nth) {
    while (nth >= 8 && off + 8 <= len) {   /* a word holds at most 8 heads: none of them is the one sought */
        uint64_t w; memcpy(&w, p + off, 8);
        nth -= korb_utf8_leads_word(w); off += 8;
    }
    for (; off < len; off++)
        if ((p[off] & 0xC0) != 0x80) { if (nth == 0) break; nth--; }
    return off;
}
/* nth characters on from byte off by what the coderange (read as it is now) knows; korb_enc_step_fwd otherwise */
static uint32_t korb_enc_step_fwd(const struct korb_vm *vm, uint32_t enc, const char *b, uint32_t len, uint32_t off, uint32_t n);   /* fwd */
static uint32_t korb_str_step_cr(const struct korb_vm *const vm, const KorbString *const s, const uint32_t enc, const uint32_t off, const uint32_t n) {
    const uint32_t cr = KORB_STR_CR(s);
    if (cr == KORB_STR_CR_7BIT) return (s->len - (off < s->len ? off : s->len) > n) ? off + n : s->len;
    if (cr == KORB_STR_CR_VALID && enc == KORB_ENC_UTF8) return korb_utf8_step_valid((const unsigned char *)korb_str_ptr(s), s->len, off, n);
    return korb_enc_step_fwd(vm, enc, korb_str_ptr(s), s->len, off, n);
}
/* count UTF-8 codepoints in the first nbytes bytes (lead bytes only) */
static uint32_t
korb_utf8_count(const char *b, uint32_t nbytes)
{
    /* A broken sequence counts one character PER BYTE (CRuby): the lead byte is
     * only a character with all its continuation bytes present. */
    /* All-ASCII is the common case and the answer is the byte count; the
     * word-at-a-time test replaces a per-character decode of the whole buffer
     * (81% of crack's 2.4MB JSON conversion was spent right here). */
    if (korb_ascii_span((const unsigned char *)b, nbytes)) return nbytes;
    const uint32_t asc = korb_ascii_prefix((const unsigned char *)b, nbytes);
    uint32_t n = asc, i = asc;
    while (i < nbytes) {
        const unsigned char c0 = (unsigned char)b[i];
        if (LIKELY(c0 < 0x80)) { n++; i++; continue; }
        const uint32_t need = (c0 & 0xE0) == 0xC0 ? 2 : (c0 & 0xF0) == 0xE0 ? 3 : (c0 & 0xF8) == 0xF0 ? 4 : 0;
        if (need == 0 || i + need > nbytes) { n++; i++; continue; }
        bool ok = true;
        for (uint32_t k = 1; k < need; k++) if (((unsigned char)b[i + k] & 0xC0) != 0x80) { ok = false; break; }
        if (ok) {   /* reject overlongs, surrogates and > U+10FFFF, like CRuby */
            const unsigned char c1 = (unsigned char)b[i + 1];
            if (need == 2)      ok = c0 >= 0xC2;
            else if (need == 3) ok = !(c0 == 0xE0 && c1 < 0xA0) && !(c0 == 0xED && c1 >= 0xA0);
            else                ok = c0 <= 0xF4 && !(c0 == 0xF0 && c1 < 0x90) && !(c0 == 0xF4 && c1 > 0x8F);
        }
        n++;
        i += ok ? need : 1;
    }
    return n;
}
/* korb_utf8_count that also tells the coderange (one pass: the length and the mark together) */
static uint32_t
korb_utf8_count_cr(const char *b, uint32_t nbytes, uint32_t *const cr)
{
    *cr = KORB_STR_CR_7BIT;
    /* A broken sequence counts one character PER BYTE (CRuby): the lead byte is
     * only a character with all its continuation bytes present. */
    /* All-ASCII is the common case and the answer is the byte count; the
     * word-at-a-time test replaces a per-character decode of the whole buffer
     * (81% of crack's 2.4MB JSON conversion was spent right here). */
    if (korb_ascii_span((const unsigned char *)b, nbytes)) return nbytes;
    *cr = KORB_STR_CR_VALID;
    const uint32_t asc = korb_ascii_prefix((const unsigned char *)b, nbytes);
    uint32_t n = asc, i = asc;
    while (i < nbytes) {
        const unsigned char c0 = (unsigned char)b[i];
        if (LIKELY(c0 < 0x80)) { n++; i++; continue; }
        const uint32_t need = (c0 & 0xE0) == 0xC0 ? 2 : (c0 & 0xF0) == 0xE0 ? 3 : (c0 & 0xF8) == 0xF0 ? 4 : 0;
        if (need == 0 || i + need > nbytes) { n++; i++; *cr = KORB_STR_CR_BROKEN; continue; }
        bool ok = true;
        for (uint32_t k = 1; k < need; k++) if (((unsigned char)b[i + k] & 0xC0) != 0x80) { ok = false; break; }
        if (ok) {   /* reject overlongs, surrogates and > U+10FFFF, like CRuby */
            const unsigned char c1 = (unsigned char)b[i + 1];
            if (need == 2)      ok = c0 >= 0xC2;
            else if (need == 3) ok = !(c0 == 0xE0 && c1 < 0xA0) && !(c0 == 0xED && c1 >= 0xA0);
            else                ok = c0 <= 0xF4 && !(c0 == 0xF0 && c1 < 0x90) && !(c0 == 0xF4 && c1 > 0x8F);
        }
        n++;
        if (!ok) *cr = KORB_STR_CR_BROKEN;
        i += ok ? need : 1;
    }
    return n;
}
/* raise NotImplementedError for a character-level op on an unhooked "other"
 * encoding (the per-encoding hooks are future work). */
static RESULT korb_str_enc_notimpl(CTX *c, korb_value *slots, korb_value v) {
    const uint32_t idx = KORB_STR_ENC(v);
    const char *nm = (idx >= KORB_ENC_OTHER_MIN && idx < KORB_STR_ENC_MAX && c->vm->str_enc_names[idx])
                       ? korb_sym_name(c->vm, c->vm->str_enc_names[idx]) : "this";
    return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "character operations on %s strings are not yet supported", nm);
}
/* byte length of the character at byte offset i (per encoding).  Inlined — it is
 * called per character in the reverse / each_char loops. */
static inline uint32_t korb_str_char_bytes(const struct korb_vm *vm, uint32_t enc, const unsigned char *p, uint32_t i, uint32_t n) {
    if (KORB_ENC_SB(vm, enc)) return 1;
    if (UNLIKELY(enc != KORB_ENC_UTF8)) {                /* UTF-16/32BE/LE, Shift_JIS */
        const uint32_t o = korb_enc_char_bytes_other(vm, enc, p, i, n);
        if (o) return o;                                 /* 0 = no rule → UTF-8 stepping below */
    }
    if (LIKELY(p[i] < 0x80)) return 1;                   /* ASCII: no validation needed */
    /* a broken sequence is one character PER BYTE in CRuby (rb_enc_mbclen), so
     * the lead byte only spans its width when the continuation bytes are there */
    const uint32_t clen = korb_utf8_seq_len(p, i, n);
    return clen ? clen : 1;
}
/* Character width of a byte-order-tagged Unicode encoding (UTF-16BE/LE → 2,
 * UTF-32BE/LE → 4), 0 otherwise; *be gets the byte order.  A bare "UTF-16" /
 * "UTF-32" is a *dummy* encoding in Ruby and steps byte by byte, so it is
 * deliberately not matched here. */
static uint32_t korb_enc_fixed_unit(const struct korb_vm *vm, uint32_t enc, bool *be) {
    if (enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX || vm->str_enc_names[enc] == 0) return 0;
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[enc]);
    const size_t n = strlen(nm);
    if (n < 3) return 0;
    const char *const tail = nm + n - 2;
    if (strcasecmp(tail, "BE") != 0 && strcasecmp(tail, "LE") != 0) return 0;
    uint32_t unit = 0;
    if (strncasecmp(nm, "UTF-16", 6) == 0 || strncasecmp(nm, "UTF16", 5) == 0) unit = 2;
    else if (strncasecmp(nm, "UTF-32", 6) == 0 || strncasecmp(nm, "UTF32", 5) == 0) unit = 4;
    if (unit) *be = (strcasecmp(tail, "LE") != 0);
    return unit;
}
/* ASCII-compatible = one byte per ASCII character, mapping to itself.  The
 * UTF-16/32 families, UTF-7 and the stateful ISO-2022 / CP502xx encodings
 * are not (mirrors Encoding#ascii_compatible? in prelude/encoding.rb). */
static bool korb_enc_ascii_compat(const struct korb_vm *vm, uint32_t enc) { return korb_enc_ascii_compat_idx(vm, enc); }
/* CRuby raises this before parsing a number out of a non-ASCII-compatible
 * String (#to_i / #to_f / #to_r / #to_c / #undump). */
static RESULT korb_str_need_ascii_compat(CTX *c, korb_value *slots, korb_value v) {
    const uint32_t enc = KORB_STR_ENC(v);
    if (LIKELY(korb_enc_ascii_compat(c->vm, enc))) return RESULT_OK(KORB_NIL);
    char msg[96];
    snprintf(msg, sizeof msg, "ASCII incompatible encoding: %s", korb_enc_name_of(c->vm, enc));
    return korb_raise_enc_compat_msg(c, slots, msg);
}
/* Shift_JIS and its variants (two-byte lead ranges, single-byte katakana). */
static bool korb_enc_is_sjis(const struct korb_vm *vm, uint32_t enc) {
    if (enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX || vm->str_enc_names[enc] == 0) return false;
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[enc]);
    return strncasecmp(nm, "Shift_JIS", 9) == 0 || strncasecmp(nm, "SJIS", 4) == 0 ||
           strcasecmp(nm, "Windows-31J") == 0 || strcasecmp(nm, "CP932") == 0;
}
/* EUC-JP and its variants: 0x8E + 1 (half-width katakana), 0x8F + 2 (JIS X 0212),
 * 0xA1..0xFE + 1 (the two-byte planes). */
static bool korb_enc_is_euc(const struct korb_vm *vm, uint32_t enc) {
    if (enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX || vm->str_enc_names[enc] == 0) return false;
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[enc]);
    return strncasecmp(nm, "EUC-JP", 6) == 0 || strcasecmp(nm, "eucJP-ms") == 0 ||
           strcasecmp(nm, "CP51932") == 0 || strcasecmp(nm, "EUC-JIS-2004") == 0;
}
static uint32_t korb_utf8_decode(const char *p, uint32_t avail, uint32_t *clen);   /* fwd (below) */
/* A dummy encoding (ISO-2022-JP, UTF-7, UTF-16 / UTF-32 without an order …) has no characters to case-map or
 * strip: CRuby raises (rb_str_check_dummy_enc).  The names match Encoding#dummy? in prelude/encoding.rb. */
static RESULT korb_str_dummy_check(CTX *c, korb_value *slots, korb_value sv) {
    const struct korb_vm *const vm = c->vm;
    const uint32_t enc = KORB_STR_ENC(sv);
    if (LIKELY(enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX || vm->str_enc_names[enc] == 0)) return RESULT_OK(KORB_NIL);
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[enc]);
    if (strcasecmp(nm, "UTF-16") == 0 || strcasecmp(nm, "UTF-32") == 0 || strcasecmp(nm, "UTF-7") == 0 ||
        strncasecmp(nm, "ISO-2022", 8) == 0 || strncasecmp(nm, "CP502", 5) == 0 || strcasecmp(nm, "IBM037") == 0)
    {
        char msg[160];
        snprintf(msg, sizeof msg, "incompatible encoding with this operation: %s", nm);
        return korb_raise_enc_compat_msg(c, slots, msg);
    }
    return RESULT_OK(KORB_NIL);
}
/* UTF8-MAC, UTF8-DoCoMo / KDDI / SoftBank, CESU-8: UTF-8 byte sequences, their
 * own codepoints (the carrier emoji live in the private use area) */
static bool korb_enc_is_utf8_family(const struct korb_vm *vm, uint32_t enc) {
    if (enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX || vm->str_enc_names[enc] == 0) return false;
    const char *const nm = korb_sym_name(vm, vm->str_enc_names[enc]);
    return strncasecmp(nm, "UTF8-", 5) == 0 || strcasecmp(nm, "CESU-8") == 0;
}
/* Can koruby step characters in this encoding without a per-encoding hook? */
static bool korb_enc_char_steppable(const struct korb_vm *vm, uint32_t enc) {
    bool be;
    return korb_enc_mb_of(vm, enc) != 0 || korb_enc_fixed_unit(vm, enc, &be) != 0 || korb_enc_is_utf8_family(vm, enc);
}
/* Byte length of the character at `i` for the non-UTF-8 multi-byte encodings
 * koruby knows.  Returns 0 when the encoding has no stepping rule. */
static uint32_t korb_enc_char_bytes_other(const struct korb_vm *vm, uint32_t enc,
                                          const unsigned char *p, uint32_t i, uint32_t n) {
    const korb_mb_t mb = korb_enc_mb_of(vm, enc);   /* Shift_JIS, EUC-JP, GBK, Big5, ...: a bad trail byte leaves the lead one character (rb_enc_mbclen) */
    if (mb) return korb_mb_adv(mb, p, i, n);
    bool be = true;
    const uint32_t u = korb_enc_fixed_unit(vm, enc, &be);
    if (u == 4) return (i + 4 <= n) ? 4 : n - i;
    if (u == 2) {
        if (i + 2 > n) return n - i;                 /* a lone trailing byte is one character */
        const uint32_t hi = be ? ((uint32_t)p[i] << 8 | p[i+1]) : ((uint32_t)p[i+1] << 8 | p[i]);
        if (hi >= 0xD800 && hi <= 0xDBFF && i + 4 <= n) {
            const uint32_t lo = be ? ((uint32_t)p[i+2] << 8 | p[i+3]) : ((uint32_t)p[i+3] << 8 | p[i+2]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) return 4;   /* surrogate pair = one character */
        }
        return 2;
    }
    if (korb_enc_is_utf8_family(vm, enc)) {
        if (i + 6 <= n && p[i] == 0xED && (p[i+1] & 0xF0) == 0xA0 && p[i+3] == 0xED && (p[i+4] & 0xF0) == 0xB0)
            return 6;                                /* CESU-8 surrogate pair: one character */
        const unsigned char b0 = p[i];   /* a broken sequence is one character per byte, never past n */
        const uint32_t need = b0 < 0x80 ? 1 : (b0 >= 0xC2 && b0 <= 0xDF) ? 2 : (b0 & 0xF0) == 0xE0 ? 3 : (b0 >= 0xF0 && b0 <= 0xF4 && strcasecmp(korb_sym_name(vm, vm->str_enc_names[enc]), "CESU-8") != 0) ? 4 : 1;
        if (need == 1 || i + need > n) return 1;
        for (uint32_t k = 1; k < need; k++) if ((p[i + k] & 0xC0) != 0x80) return 1;
        if ((b0 == 0xE0 && p[i + 1] < 0xA0) || (b0 == 0xF0 && p[i + 1] < 0x90) || (b0 == 0xF4 && p[i + 1] > 0x8F)) return 1;
        if (b0 == 0xED && p[i + 1] >= 0xA0) return 1;   /* a lone surrogate (a pair is the 6 above) */
        return need;
    }
    return 0;
}
/* Character count in `enc` — the generic counterpart of korb_utf8_count. */
static uint32_t korb_enc_charcount(const struct korb_vm *vm, uint32_t enc, const char *b, uint32_t len) {
    if (KORB_ENC_SB(vm, enc)) return len;
    if (LIKELY(enc == KORB_ENC_UTF8)) return korb_utf8_count(b, len);
    const unsigned char *const p = (const unsigned char *)b;
    uint32_t i = 0, n = 0;
    const korb_mb_t mb = korb_enc_mb_of(vm, enc);
    if (mb) { while (i < len) { i += korb_mb_adv(mb, p, i, len); n++; } return n; }
    while (i < len) { i += korb_str_char_bytes(vm, enc, p, i, len); n++; }
    return n;
}
/* Codepoint of the character at byte offset `o`; *clen gets its byte length.
 * The legacy multi-byte charsets report their OWN bytes read big-endian (CRuby:
 * EUC-JP "あ" is 0xA4A2), the Unicode families their scalar value. */
static uint32_t korb_enc_codepoint_at(const struct korb_vm *vm, uint32_t enc,
                                      const unsigned char *p, uint32_t o, uint32_t len, uint32_t *clen)
{
    const uint32_t cl = korb_str_char_bytes(vm, enc, p, o, len);
    *clen = cl;
    bool be = true;
    const uint32_t unit = korb_enc_fixed_unit(vm, enc, &be);
    if (unit == 2) {                                   /* UTF-16: a surrogate pair is one scalar */
        const uint32_t hi = (o + 2 <= len) ? (be ? ((uint32_t)p[o] << 8 | p[o+1]) : ((uint32_t)p[o+1] << 8 | p[o])) : p[o];
        if (cl == 4) {
            const uint32_t lo = be ? ((uint32_t)p[o+2] << 8 | p[o+3]) : ((uint32_t)p[o+3] << 8 | p[o+2]);
            return 0x10000u + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
        }
        return hi;
    }
    if (korb_enc_is_utf8_family(vm, enc)) {
        if (cl == 6) {                               /* CESU-8 surrogate pair */
            const uint32_t hi = ((p[o] & 0x0Fu) << 12) | ((p[o+1] & 0x3Fu) << 6) | (p[o+2] & 0x3Fu);
            const uint32_t lo = ((p[o+3] & 0x0Fu) << 12) | ((p[o+4] & 0x3Fu) << 6) | (p[o+5] & 0x3Fu);
            return 0x10000u + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
        }
        uint32_t ul = 1; return korb_utf8_decode((const char *)p + o, len - o, &ul);
    }
    uint32_t v = 0;
    if (unit == 4) { for (uint32_t i = 0; i < 4 && o + i < len; i++) v = (v << 8) | p[o + (be ? i : 3 - i)]; return v; }
    for (uint32_t i = 0; i < cl; i++) v = (v << 8) | p[o + i];
    return v;
}
/* Advance `n` characters from byte offset `off` (clamped to len).  Resumable so a
 * caller that already knows one anchor never rewalks the prefix. */
static uint32_t korb_utf8_step_fwd(const char *const b, const uint32_t len, uint32_t off, uint32_t n) {
    if (UNLIKELY(off >= len)) return len;
    const unsigned char *const p = (const unsigned char *)b;
    const uint32_t rest = len - off;
    const uint32_t want = rest < n ? rest : n;                 /* over an ASCII run a char index IS a byte index */
    const uint32_t asc = korb_ascii_span(p + off, want) ? want : korb_ascii_prefix(p + off, want);
    off += asc; n -= asc;
    while (off < len && n > 0) {
        const uint32_t l = korb_utf8_seq_len(p, off, len);
        off += l ? l : 1;   /* a broken sequence is one character PER BYTE, as korb_utf8_count counts it */
        n--;
    }
    return off;
}
static uint32_t korb_enc_step_fwd(const struct korb_vm *const vm, const uint32_t enc, const char *const b,
                                  const uint32_t len, uint32_t off, uint32_t n) {
    if (UNLIKELY(off >= len)) return len;
    if (KORB_ENC_SB(vm, enc)) return (len - off > n) ? off + n : len;
    if (LIKELY(enc == KORB_ENC_UTF8)) return korb_utf8_step_fwd(b, len, off, n);
    const unsigned char *const p = (const unsigned char *)b;
    const korb_mb_t mb = korb_enc_mb_of(vm, enc);
    if (mb) { while (off < len && n > 0) { off += korb_mb_adv(mb, p, off, len); n--; } return off; }
    while (off < len && n > 0) { off += korb_str_char_bytes(vm, enc, p, off, len); n--; }
    return off;
}
/* Character index → byte offset in `enc` (clamped to [0, len]). */
static uint32_t korb_enc_byteoff(const struct korb_vm *vm, uint32_t enc, const char *b, uint32_t len, uint32_t ci) {
    return korb_enc_step_fwd(vm, enc, b, len, 0, ci);
}
/* Is byte offset `off` the head of a character?  0 and len always are.  Decided
 * for UTF-8 and the UTF-16/32 families; other multi-byte encodings answer true
 * (no per-encoding hook yet).  CRuby's rb_enc_right_char_head == p test. */
static bool korb_str_char_head_p(const struct korb_vm *vm, korb_value sv, uint32_t off) {
    const KorbString *const s = VAL2STR(sv);
    if (off == 0 || off >= s->len) return true;
    const uint32_t enc = KORB_STR_ENC(sv);
    if (KORB_ENC_SB(vm, enc)) return true;
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    if (enc == KORB_ENC_UTF8) {   /* Onigmo's right_adjust_char_head: back to a non-continuation byte, then that character's length */
        if ((p[off] & 0xC0) != 0x80) return true;
        uint32_t h = off;
        while (h > 0 && (p[h] & 0xC0) == 0x80) h--;
        const unsigned char b = p[h];
        uint32_t len = (b & 0xC0) == 0x80 || b < 0x80 ? 1 : b <= 0xDF ? 2 : b <= 0xEF ? 3 : b <= 0xF7 ? 4 : b <= 0xFB ? 5 : b <= 0xFD ? 6 : 1;
        uint32_t k = 1;                                   /* an invalid / cut-short sequence is one byte (mbclen_approximate) */
        while (k < len && h + k < s->len && (p[h + k] & 0xC0) == 0x80) k++;
        if (k < len) len = (h + k < s->len) ? 1 : k;
        return h + len == off;
    }
    bool be = true;
    const uint32_t unit = korb_enc_fixed_unit(vm, enc, &be);
    if (unit == 0) {   /* Shift_JIS / EUC / GB…: a trail byte can look like a lead, so walk from the start */
        uint32_t pos = 0;
        while (pos < off) {
            const uint32_t cl = korb_str_char_bytes(vm, enc, p, pos, s->len);
            pos += cl ? cl : 1;
        }
        return pos == off;
    }
    if (off % unit != 0) return false;
    if (unit == 2) {                     /* UTF-16: never split a surrogate pair */
        const uint32_t hi = be ? ((uint32_t)p[off - 2] << 8 | p[off - 1])
                               : ((uint32_t)p[off - 1] << 8 | p[off - 2]);
        if (hi >= 0xD800 && hi <= 0xDBFF) return false;
    }
    return true;
}
/* The ASCII codepoint of the fixed-width character at byte offset `o`, or -1 if
 * it is not a 7-bit one (CRuby rb_enc_ascget). */
static int korb_fixed_ascget(const unsigned char *p, uint32_t o, uint32_t unit, bool be) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < unit; i++) v = (v << 8) | p[o + (be ? i : unit - 1 - i)];
    return v < 0x80 ? (int)v : -1;
}
/* Byte count of a trailing universal line ending ("\r\n", "\n" or "\r"), 0 if
 * none.  Encoding-aware, so UTF-16/32 strings chomp their encoded newline
 * rather than a raw \n byte (CRuby smart_chomp). */
static uint32_t korb_str_trailing_nl(const struct korb_vm *vm, korb_value sv) {
    const KorbString *const s = VAL2STR(sv);
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    const uint32_t len = s->len;
    bool be = true;
    const uint32_t u = korb_enc_fixed_unit(vm, KORB_STR_ENC(sv), &be);
    if (u == 0) {
        if (len >= 2 && p[len - 2] == '\r' && p[len - 1] == '\n') return 2;
        if (len >= 1 && (p[len - 1] == '\n' || p[len - 1] == '\r')) return 1;
        return 0;
    }
    if (len < u || len % u != 0) return 0;
    const int last = korb_fixed_ascget(p, len - u, u, be);
    if (last == '\n') {
        if (len >= 2 * u && korb_fixed_ascget(p, len - 2 * u, u, be) == '\r') return 2 * u;
        return u;
    }
    return last == '\r' ? u : 0;
}
/* GB18030 left_adjust_char_head: Onigmo enc/gb18030.c's backward state machine, ported as is (a cut-short 4-byte character
 * is one unit for String#chop, which a forward walk cannot reproduce) */
enum { KGB_C1, KGB_C2, KGB_C4, KGB_CM };
static int korb_gb18030_class(const unsigned char b) {
    if (b >= 0x81 && b <= 0xFE) return KGB_CM;
    if (b >= 0x30 && b <= 0x39) return KGB_C4;
    if ((b >= 0x40 && b <= 0x7E) || b == 0x80) return KGB_C2;
    return KGB_C1;
}
static bool korb_enc_is_gb18030(const struct korb_vm *vm, uint32_t enc) {
    if (enc < KORB_ENC_OTHER_MIN || enc >= KORB_STR_ENC_MAX || vm->str_enc_names[enc] == 0) return false;
    return strcasecmp(korb_sym_name(vm, vm->str_enc_names[enc]), "GB18030") == 0;
}
enum korb_gb_state {
  KGB_S_START,
  KGB_S_one_C2,
  KGB_S_one_C4,
  KGB_S_one_CM,

  KGB_S_odd_CM_one_CX,
  KGB_S_even_CM_one_CX,

  /* CMC4 : pair of "KGB_CM KGB_C4" */
  KGB_S_one_CMC4,
  KGB_S_odd_CMC4,
  KGB_S_one_C4_odd_CMC4,
  KGB_S_even_CMC4,
  KGB_S_one_C4_even_CMC4,

  KGB_S_odd_CM_odd_CMC4,
  KGB_S_even_CM_odd_CMC4,

  KGB_S_odd_CM_even_CMC4,
  KGB_S_even_CM_even_CMC4,

  /* C4CM : pair of "KGB_C4 KGB_CM" */
  KGB_S_odd_C4CM,
  KGB_S_one_CM_odd_C4CM,
  KGB_S_even_C4CM,
  KGB_S_one_CM_even_C4CM,

  KGB_S_even_CM_odd_C4CM,
  KGB_S_odd_CM_odd_C4CM,
  KGB_S_even_CM_even_C4CM,
  KGB_S_odd_CM_even_C4CM
};

static const unsigned char *korb_gb18030_left_adjust_char_head(const unsigned char *start, const unsigned char *s, const unsigned char *end)
{
  const unsigned char *p;
  enum korb_gb_state state = KGB_S_START;

  if (s >= end) return (const unsigned char *)s;
  for (p = s; p >= start; p--) {
    switch (state) {
    case KGB_S_START:
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
	return (const unsigned char *)s;
      case KGB_C2:
	state = KGB_S_one_C2; /* KGB_C2 */
	break;
      case KGB_C4:
	state = KGB_S_one_C4; /* KGB_C4 */
	break;
      case KGB_CM:
	state = KGB_S_one_CM; /* KGB_CM */
	break;
      }
      break;
    case KGB_S_one_C2: /* KGB_C2 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)s;
      case KGB_CM:
	state = KGB_S_odd_CM_one_CX; /* KGB_CM KGB_C2 */
	break;
      }
      break;
    case KGB_S_one_C4: /* KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)s;
      case KGB_CM:
	state = KGB_S_one_CMC4;
	break;
      }
      break;
    case KGB_S_one_CM: /* KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
	return (const unsigned char *)s;
      case KGB_C4:
	state = KGB_S_odd_C4CM;
	break;
      case KGB_CM:
	state = KGB_S_odd_CM_one_CX; /* KGB_CM KGB_CM */
	break;
      }
      break;

    case KGB_S_odd_CM_one_CX: /* KGB_CM KGB_C2 */ /* KGB_CM KGB_CM */ /* KGB_CM KGB_CM KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 1);
      case KGB_CM:
	state = KGB_S_even_CM_one_CX;
	break;
      }
      break;
    case KGB_S_even_CM_one_CX: /* KGB_CM KGB_CM KGB_C2 */ /* KGB_CM KGB_CM KGB_CM */ /* KGB_CM KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)s;
      case KGB_CM:
	state = KGB_S_odd_CM_one_CX;
	break;
      }
      break;

    case KGB_S_one_CMC4: /* KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
	return (const unsigned char *)(s - 1);
      case KGB_C4:
	state = KGB_S_one_C4_odd_CMC4; /* KGB_C4 KGB_CM KGB_C4 */
	break;
      case KGB_CM:
	state = KGB_S_even_CM_one_CX; /* KGB_CM KGB_CM KGB_C4 */
	break;
      }
      break;
    case KGB_S_odd_CMC4: /* KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
	return (const unsigned char *)(s - 1);
      case KGB_C4:
	state = KGB_S_one_C4_odd_CMC4;
	break;
      case KGB_CM:
	state = KGB_S_odd_CM_odd_CMC4;
	break;
      }
      break;
    case KGB_S_one_C4_odd_CMC4: /* KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 1);
      case KGB_CM:
	state = KGB_S_even_CMC4; /* KGB_CM KGB_C4 KGB_CM KGB_C4 */
	break;
      }
      break;
    case KGB_S_even_CMC4: /* KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
	return (const unsigned char *)(s - 3);
      case KGB_C4:
	state = KGB_S_one_C4_even_CMC4;
	break;
      case KGB_CM:
	state = KGB_S_odd_CM_even_CMC4;
	break;
      }
      break;
    case KGB_S_one_C4_even_CMC4: /* KGB_C4 KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 3);
      case KGB_CM:
	state = KGB_S_odd_CMC4;
	break;
      }
      break;

    case KGB_S_odd_CM_odd_CMC4: /* KGB_CM KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 3);
      case KGB_CM:
	state = KGB_S_even_CM_odd_CMC4;
	break;
      }
      break;
    case KGB_S_even_CM_odd_CMC4: /* KGB_CM KGB_CM KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 1);
      case KGB_CM:
	state = KGB_S_odd_CM_odd_CMC4;
	break;
      }
      break;

    case KGB_S_odd_CM_even_CMC4: /* KGB_CM KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 1);
      case KGB_CM:
	state = KGB_S_even_CM_even_CMC4;
	break;
      }
      break;
    case KGB_S_even_CM_even_CMC4: /* KGB_CM KGB_CM KGB_CM KGB_C4 KGB_CM KGB_C4 */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 3);
      case KGB_CM:
	state = KGB_S_odd_CM_even_CMC4;
	break;
      }
      break;

    case KGB_S_odd_C4CM: /* KGB_C4 KGB_CM */  /* KGB_C4 KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM*/
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)s;
      case KGB_CM:
	state = KGB_S_one_CM_odd_C4CM; /* KGB_CM KGB_C4 KGB_CM */
	break;
      }
      break;
    case KGB_S_one_CM_odd_C4CM: /* KGB_CM KGB_C4 KGB_CM */ /* KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
	return (const unsigned char *)(s - 2); /* |KGB_CM KGB_C4 KGB_CM */
      case KGB_C4:
	state = KGB_S_even_C4CM;
	break;
      case KGB_CM:
	state = KGB_S_even_CM_odd_C4CM;
	break;
      }
      break;
    case KGB_S_even_C4CM: /* KGB_C4 KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 2);  /* KGB_C4|KGB_CM KGB_C4 KGB_CM */
      case KGB_CM:
	state = KGB_S_one_CM_even_C4CM;
	break;
      }
      break;
    case KGB_S_one_CM_even_C4CM: /* KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
	return (const unsigned char *)(s - 0);  /*|KGB_CM KGB_C4 KGB_CM KGB_C4|KGB_CM */
      case KGB_C4:
	state = KGB_S_odd_C4CM;
	break;
      case KGB_CM:
	state = KGB_S_even_CM_even_C4CM;
	break;
      }
      break;

    case KGB_S_even_CM_odd_C4CM: /* KGB_CM KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 0); /* |KGB_CM KGB_CM|KGB_C4|KGB_CM */
      case KGB_CM:
	state = KGB_S_odd_CM_odd_C4CM;
	break;
      }
      break;
    case KGB_S_odd_CM_odd_C4CM: /* KGB_CM KGB_CM KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 2); /* |KGB_CM KGB_CM|KGB_CM KGB_C4 KGB_CM */
      case KGB_CM:
	state = KGB_S_even_CM_odd_C4CM;
	break;
      }
      break;

    case KGB_S_even_CM_even_C4CM: /* KGB_CM KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 2); /* |KGB_CM KGB_CM|KGB_C4|KGB_CM KGB_C4 KGB_CM */
      case KGB_CM:
	state = KGB_S_odd_CM_even_C4CM;
	break;
      }
      break;
    case KGB_S_odd_CM_even_C4CM: /* KGB_CM KGB_CM KGB_CM KGB_C4 KGB_CM KGB_C4 KGB_CM */
      switch (korb_gb18030_class(*p)) {
      case KGB_C1:
      case KGB_C2:
      case KGB_C4:
	return (const unsigned char *)(s - 0);  /* |KGB_CM KGB_CM|KGB_CM KGB_C4 KGB_CM KGB_C4|KGB_CM */
      case KGB_CM:
	state = KGB_S_even_CM_even_C4CM;
	break;
      }
      break;
    }
  }
  switch (state) {
  case KGB_S_START:             return (const unsigned char *)(s - 0);
  case KGB_S_one_C2:            return (const unsigned char *)(s - 0);
  case KGB_S_one_C4:            return (const unsigned char *)(s - 0);
  case KGB_S_one_CM:            return (const unsigned char *)(s - 0);

  case KGB_S_odd_CM_one_CX:     return (const unsigned char *)(s - 1);
  case KGB_S_even_CM_one_CX:    return (const unsigned char *)(s - 0);

  case KGB_S_one_CMC4:          return (const unsigned char *)(s - 1);
  case KGB_S_odd_CMC4:          return (const unsigned char *)(s - 1);
  case KGB_S_one_C4_odd_CMC4:   return (const unsigned char *)(s - 1);
  case KGB_S_even_CMC4:         return (const unsigned char *)(s - 3);
  case KGB_S_one_C4_even_CMC4:  return (const unsigned char *)(s - 3);

  case KGB_S_odd_CM_odd_CMC4:   return (const unsigned char *)(s - 3);
  case KGB_S_even_CM_odd_CMC4:  return (const unsigned char *)(s - 1);

  case KGB_S_odd_CM_even_CMC4:  return (const unsigned char *)(s - 1);
  case KGB_S_even_CM_even_CMC4: return (const unsigned char *)(s - 3);

  case KGB_S_odd_C4CM:          return (const unsigned char *)(s - 0);
  case KGB_S_one_CM_odd_C4CM:   return (const unsigned char *)(s - 2);
  case KGB_S_even_C4CM:         return (const unsigned char *)(s - 2);
  case KGB_S_one_CM_even_C4CM:  return (const unsigned char *)(s - 0);

  case KGB_S_even_CM_odd_C4CM:  return (const unsigned char *)(s - 0);
  case KGB_S_odd_CM_odd_C4CM:   return (const unsigned char *)(s - 2);
  case KGB_S_even_CM_even_C4CM: return (const unsigned char *)(s - 2);
  case KGB_S_odd_CM_even_C4CM:  return (const unsigned char *)(s - 0);
  }

  return (const unsigned char *)s;  /* never come here. (escape warning) */
}

/* Byte count of the last character (for #chop), \r\n counted as one. */
static uint32_t korb_str_last_char_bytes(const struct korb_vm *vm, korb_value sv) {
    const KorbString *const s = VAL2STR(sv);
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    const uint32_t len = s->len;
    if (len == 0) return 0;
    const uint32_t nl = korb_str_trailing_nl(vm, sv);
    if (nl > 1) return nl;                          /* "\r\n" (or its encoded form) */
    bool be = true;
    const uint32_t u = korb_enc_fixed_unit(vm, KORB_STR_ENC(sv), &be);
    if (u == 2 && len % 2 == 0 && len >= 4) {          /* a UTF-16 surrogate pair is one character */
        const uint32_t lo = be ? ((uint32_t)p[len - 2] << 8 | p[len - 1]) : ((uint32_t)p[len - 1] << 8 | p[len - 2]);
        const uint32_t hi = be ? ((uint32_t)p[len - 4] << 8 | p[len - 3]) : ((uint32_t)p[len - 3] << 8 | p[len - 4]);
        if (lo >= 0xDC00 && lo <= 0xDFFF && hi >= 0xD800 && hi <= 0xDBFF) return 4;
    }
    if (u != 0) return (len % u == 0) ? u : 1;
    const uint32_t enc = KORB_STR_ENC(sv);
    if (KORB_ENC_SB(vm, enc)) return 1;
    if (korb_enc_is_gb18030(vm, enc))
        return len - (uint32_t)(korb_gb18030_left_adjust_char_head(p, p + len - 1, p + len) - p);
    if (enc != KORB_ENC_UTF8 && korb_enc_char_steppable(vm, enc)) {
        uint32_t i = 0, last = 0;                   /* EUC-JP / Shift_JIS have no reverse rule: walk forward */
        while (i < len) { last = i; i += korb_str_char_bytes(vm, enc, p, i, len); }
        return len - last;
    }
    uint32_t n = len - 1;                           /* back up over one UTF-8 codepoint */
    while (n > 0 && (p[n] & 0xC0) == 0x80) n--;
    return len - n;
}


/* alloc a fresh String = self->buf->data[start, start+len); re-reads self after the
 * alloc-GC (source may have moved) — THE safe substring primitive. */
static RESULT
korb_str_slice_new(CTX *c, korb_value *slots, korb_ref sref, uint32_t start, uint32_t len)
{
    KorbString *r = korb_str_alloc(c, slots, len);
    const KorbString *s = VAL2STR(KORB_REF_GET(sref));   /* re-read: GC may have moved it */
    memcpy(korb_str_ptr_w(r), korb_str_ptr(s) + start, len);
    KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(KORB_REF_GET(sref)));   /* a slice keeps the source encoding */
    if (KORB_STR_CR(s) == KORB_STR_CR_7BIT) KORB_STR_CR_SET(r, KORB_STR_CR_7BIT);   /* and a 7bit source's mark */
    return RESULT_OK((korb_value)r);
}

/* ---- mutable String operations (in place; header never moves) ------------ */

static uint32_t korb_utf8_encode(uint32_t cp, char *out) {
    if (cp < 0x80)    { out[0] = (char)cp; return 1; }
    if (cp < 0x800)   { out[0] = (char)(0xC0|(cp>>6)); out[1] = (char)(0x80|(cp&0x3F)); return 2; }
    if (cp < 0x10000) { out[0] = (char)(0xE0|(cp>>12)); out[1] = (char)(0x80|((cp>>6)&0x3F)); out[2] = (char)(0x80|(cp&0x3F)); return 3; }
    out[0] = (char)(0xF0|(cp>>18)); out[1] = (char)(0x80|((cp>>12)&0x3F)); out[2] = (char)(0x80|((cp>>6)&0x3F)); out[3] = (char)(0x80|(cp&0x3F)); return 4;
}
/* append other (a rooted String) onto self in place */
static RESULT korb_str_append_str(CTX *c, korb_value *slots, korb_ref self, korb_ref other) {
    uint32_t on = VAL2STR(KORB_REF_GET(other))->len;
    KorbString *s = korb_str_ensure(c, slots, self, VAL2STR(KORB_REF_GET(self))->len + on);
    const KorbString *o = VAL2STR(KORB_REF_GET(other));   /* re-read after grow */
    memcpy(korb_str_ptr_w(s) + s->len, korb_str_ptr(o), on);
    korb_str_set_len(s, s->len + (on)); korb_str_ptr_w(s)[s->len] = '\0';
    return RESULT_OK(KORB_REF_GET(self));
}
/* append one element (String or Integer codepoint) onto self */
/* self << other (String): both must share an encoding, which self then adopts. */
static RESULT korb_str_append_negotiated(CTX *c, korb_value *slots, korb_ref self, korb_ref other) {
    uint32_t renc;
    if (!korb_str_enc_combine(c->vm, KORB_REF_GET(self), KORB_REF_GET(other), &renc))
        return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)),
                                     KORB_STR_ENC(KORB_REF_GET(other)));
    const RESULT r = korb_str_append_str(c, slots, self, other);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(KORB_REF_GET(self), renc);
    return r;
}
/* append one element (String or Integer codepoint) onto self */
static RESULT korb_str_append_one(CTX *c, korb_value *slots, korb_ref self, korb_ref oref) {
    korb_value o = KORB_REF_GET(oref);
    if (KORB_STRING_P(o)) return korb_str_append_negotiated(c, slots, self, oref);
    if (FIXNUM_P(o)) {
        korb_sword_t cp = FIX2LONG(o);
        const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
        if (enc == KORB_ENC_USASCII || enc == KORB_ENC_BINARY) {   /* append ONE byte, no UTF-8 encoding */
            /* a US-ASCII string that takes a high byte becomes BINARY (CRuby) */
            if (enc == KORB_ENC_USASCII && cp >= 128 && cp <= 255) {
                const char b = (char)(uint8_t)cp;
                const RESULT r = korb_str_cat(c, slots, self, &b, 1);
                if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(KORB_REF_GET(self), KORB_ENC_BINARY);
                return r;
            }
            const korb_sword_t hi = (enc == KORB_ENC_BINARY) ? 255 : 127;
            if (cp < 0 || cp > hi) return korb_raise(c, slots, KORB_E_RANGE, 0, "%ld out of char range", (long)cp);
            char b = (char)(uint8_t)cp;
            return korb_str_cat(c, slots, self, &b, 1);
        }
        if (enc != KORB_ENC_UTF8) {              /* every other encoding: Integer#chr(enc) (rb_enc_uint_chr's bytes and RangeErrors) */
            unsigned char mb[8]; uint32_t n;
            const RESULT er = korb_chr_bytes(c, slots, cp, enc, mb, &n);
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
            return korb_str_cat(c, slots, self, (const char *)mb, n);
        }
        if (UNLIKELY((uint64_t)cp > 0x10FFFF || (uint64_t)cp - 0xD800u < 0x800u)) {   /* out of range, or a surrogate: no character */
            unsigned char mb[8]; uint32_t n;
            const RESULT er = korb_chr_bytes(c, slots, cp, UINT32_MAX, mb, &n);
            if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        }
        char buf[4]; uint32_t n = korb_utf8_encode((uint32_t)cp, buf);   /* stable C buffer */
        return korb_str_cat(c, slots, self, buf, n);
    }
    if (KORB_BIGNUM_P(o))   /* a Bignum codepoint is always out of char range (0..0x10FFFF) */
        return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum out of char range");
    { const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);   /* coerce a #to_str object → String */
      if (KORB_OBJECT_P(o) && korb_responds_to_coerce_p(c, slots, &o, to_str)) {
          slots[0] = o;                                          /* receiver, rooted across dispatch */
          const RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
          if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
          if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
          if (LIKELY(KORB_STRING_P(sr.value))) {
              korb_ref sref = SLOTS_PUSH(slots, sr.value);      /* coerced String (self stays rooted) */
              return korb_str_append_negotiated(c, slots, self, sref);
          }
          o = slots[0];                                          /* nil: the send may have moved it */
      }
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, o));
}
/* node_opt_ltlt's `str << str` (both plain Strings, String#<< not reopened): String#<< without the send */
RESULT korb_str_shl_str(CTX *c, korb_value *slots, korb_ref self, korb_ref arg) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    {   /* EXPERIMENT STRSHL2: a 7-bit piece onto another ASCII-compatible encoding keeps self's (rb_enc_compatible) — copied
         * in place.  erubi: `_buf = ::String.new` is BINARY and every piece UTF-8, so no `<<` took STRSHL's same-encoding path */
        KorbString *const s = VAL2STR(KORB_REF_GET(self));
        const korb_value ov = KORB_REF_GET(arg);
        const KorbString *const o = VAL2STR(ov);
        const uint32_t n = o->len;
        if (KORB_STR_ENC((korb_value)s) <= KORB_ENC_BINARY && KORB_STR_ENC(ov) <= KORB_ENC_BINARY &&   /* UTF-8 / US-ASCII / BINARY */
            (korb_value)s != ov && s->len + n <= KORB_STR_CAPA(s) && korb_str_ascii_only_p(c->vm, ov)) {
            char *const d = korb_str_ptr_keep(s) + s->len;   /* a 7-bit piece: self's coderange stays */
            memcpy(d, korb_str_ptr(o), n);
            korb_str_len_keep(s, s->len + n); d[n] = '\0';
            return RESULT_OK((korb_value)s);
        }
    }
    CHECK(korb_str_append_one(c, slots, self, arg));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_ltlt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    CHECK(korb_str_append_one(c, slots, self, KORB_SLICE_REF(a, 0)));
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_concat(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    const uint32_t self_len0 = VAL2STR(KORB_REF_GET(self))->len;   /* original bytes: concat(self,...) appends these, not the growing self */
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        if (UNLIKELY(KORB_SLICE_GET(a, j) == KORB_REF_GET(self))) {   /* self-arg → append the original bytes only */
            KorbString *s = korb_str_ensure(c, slots, self, VAL2STR(KORB_REF_GET(self))->len + self_len0);
            const KorbString *o = VAL2STR(KORB_REF_GET(self));        /* re-read after grow (s == o) */
            memcpy(korb_str_ptr_w(s) + s->len, korb_str_ptr(o), self_len0);    /* dest past src by >= self_len0 → no overlap */
            korb_str_set_len(s, s->len + (self_len0)); korb_str_ptr_w(s)[s->len] = '\0';
        }
        else CHECK(korb_str_append_one(c, slots, self, KORB_SLICE_REF(a, j)));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* String#initialize([str], encoding:, capacity:) — private.  With no positional
 * string, leave self as-is (String.new / capacity:/encoding:-only forms); with a
 * string (or #to_str-able) source, replace self's content with it (like #replace).
 * Returns self.  A trailing kwargs Hash (encoding:/capacity:) is ignored. */
static RESULT korb_m_str_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
static uint32_t korb_enc_index_for_name(struct korb_vm *vm, const char *name);   /* fwd */
static RESULT korb_m_str_force_encoding(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd */
/* String.new(..., encoding: enc): retag self (rb_to_encoding: nil / Integer → TypeError, an unknown name → ArgumentError) */
static RESULT korb_str_init_encoding(CTX *c, korb_value *slots, korb_ref self, korb_value kw) {
    const int32_t hi = korb_hash_find(VAL2HASH(kw), ID2SYM(korb_intern_lit(c->vm, "encoding", 8)));
    if (hi < 0) return RESULT_OK(KORB_NIL);
    slots[0] = korb_hash_pairs(VAL2HASH(kw))[2 * hi + 1];
    CHECK(korb_m_str_force_encoding(c, slots + 1, self, KORB_SLICE_MAKE(&slots[0], 1)));
    return RESULT_OK(KORB_NIL);
}
/* capacity: n → a buffer of n bytes now (CRuby); NUM2LONG raises for a non-Integer / a Bignum */
static RESULT korb_str_init_capacity(CTX *c, korb_value *slots, korb_ref self, korb_value kw) {
    const int32_t hi = korb_hash_find(VAL2HASH(kw), ID2SYM(korb_intern_lit(c->vm, "capacity", 8)));
    if (hi < 0) return RESULT_OK(KORB_NIL);
    const korb_value cv = korb_hash_pairs(VAL2HASH(kw))[2 * hi + 1];
    if (UNLIKELY(!FIXNUM_P(cv))) { korb_sword_t l; CHECK(korb_num2long(c, slots, cv, &l)); return RESULT_OK(KORB_NIL); }
    if (FIX2LONG(cv) <= 0 || FIX2LONG(cv) > (korb_sword_t)KORB_STR_CAPA_MAX) return RESULT_OK(KORB_NIL);
    (void)korb_str_ensure(c, slots, self, (uint32_t)FIX2LONG(cv));
    return RESULT_OK(KORB_NIL);
}
/* only encoding: / capacity: (rb_get_kwargs) */
static RESULT korb_str_init_check_kw(CTX *c, korb_value *slots, korb_value kw) {
    const KorbHash *const h = VAL2HASH(kw);
    const korb_value ke = ID2SYM(korb_intern_lit(c->vm, "encoding", 8)), kc = ID2SYM(korb_intern_lit(c->vm, "capacity", 8));
    for (uint32_t i = 0; i < h->len; i++) {
        const korb_value k = korb_hash_pairs(h)[2 * i];
        if (UNLIKELY(k != ke && k != kc && k != KORB_UNDEF)) {
            if (SYMBOL_P(k)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 1, expected 0)");
        }
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_str_initialize(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t na = KORB_SLICE_LEN(a);
    if (na == 0) return RESULT_OK(KORB_REF_GET(self));
    const korb_value last = KORB_SLICE_GET(a, na - 1);
    const bool has_kw = KORB_HASH_P(last) && (((const AroObjectHeader *)(uintptr_t)last)->flags & KORB_FL_KWARGS);   /* a braced Hash is the source: TypeError below */
    const uint32_t npos = na - (has_kw ? 1u : 0u);
    if (UNLIKELY(npos > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", npos);
    if (has_kw) CHECK(korb_str_init_check_kw(c, slots, last));
    if (npos == 0) {                                   /* kwargs-only (encoding:/capacity:) */
        if (VAL2HASH(KORB_SLICE_GET(a, 0))->len > 0) KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
        const KorbHash *const kh = VAL2HASH(KORB_SLICE_GET(a, 0));   /* after it: a chilled receiver warns (may GC) */
        if (korb_hash_find(kh, ID2SYM(korb_intern_lit(c->vm, "capacity", 8))) >= 0)
            korb_str_set_len(VAL2STR(KORB_REF_GET(self)), 0);     /* a capacity without a source empties the string (CRuby), the encoding stays */
        CHECK(korb_str_init_encoding(c, slots, self, KORB_SLICE_GET(a, 0)));
        CHECK(korb_str_init_capacity(c, slots, self, KORB_SLICE_GET(a, 0)));
        return RESULT_OK(KORB_REF_GET(self));
    }
    RESULT r = korb_m_str_replace(c, slots, self, a);   /* replace content from the string source (#replace reads only arg0) */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (has_kw) {
        CHECK(korb_str_init_encoding(c, slots, self, KORB_SLICE_GET(a, na - 1)));
        CHECK(korb_str_init_capacity(c, slots, self, KORB_SLICE_GET(a, na - 1)));
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_replace(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    korb_value o = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(o))) {                 /* coerce other via #to_str */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(o) && korb_responds_to_coerce_p(c, slots, &o, to_str)) {
            slots[0] = KORB_REF_GET(self); slots[1] = o;   /* root self + receiver across the dispatch */
            RESULT sr = korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");
            KORB_CHECK_FROZEN(c, slots + 2, slots[0]);   /* #to_str ran Ruby: it may have frozen self */
            if (LIKELY(KORB_STRING_P(sr.value))) { KORB_REF_SET(KORB_SLICE_REF(a, 0), sr.value); o = sr.value; self = KORB_REF_AT(&slots[0]); }
            else o = slots[1];                       /* nil: the send may have moved it */
        }
        if (UNLIKELY(!KORB_STRING_P(o))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    if (o == KORB_REF_GET(self)) return RESULT_OK(KORB_REF_GET(self));   /* s.replace(s) is a no-op (clear-then-append would empty it) */
    const uint32_t oenc = KORB_STR_ENC(o);             /* self takes other's encoding (CRuby), invalidity included */
    korb_str_set_len(VAL2STR(KORB_REF_GET(self)), 0);             /* clear, then append other */
    /* Append at slots+2: the #to_str branch parks `self` at slots[0], so the grow's
     * korb_alloc must not use slots[0]/[1] as scratch (that would stale `self`). */
    KORB_STR_ENC_SET(KORB_REF_GET(self), oenc);       /* set before the append: it combines encodings */
    return korb_str_append_str(c, slots + 2, self, KORB_SLICE_REF(a, 0));
}
static RESULT korb_m_str_prepend(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    /* coerce each arg to a String (via #to_str) into a rooted array, so the grow
     * below has them all pinned across any dispatch-induced GC. */
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, KORB_SLICE_LEN(a)));
    korb_ref arr = KORB_REF_AT(&slots[0]);
    uint32_t renc = KORB_STR_ENC(KORB_REF_GET(self));   /* the union of the encodings, as CRuby's rb_enc_check leaves it */
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        slots[1] = KORB_SLICE_GET(a, j);
        if (UNLIKELY(!KORB_STRING_P(slots[1]))) {
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            if (KORB_OBJECT_P(slots[1]) && korb_responds_to_coerce(c, slots + 2, slots[1], to_str)) {
                RESULT sr = korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");
                slots[1] = sr.value;
            }
            if (!KORB_STRING_P(slots[1])) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, j)));
        }
        if (UNLIKELY(KORB_STR_ENC(slots[1]) != KORB_STR_ENC(KORB_REF_GET(self)))) {   /* rb_enc_check (cold: encodings differ) */
            uint32_t ne;
            if (!korb_str_enc_combine(c->vm, KORB_REF_GET(self), slots[1], &ne)) return korb_raise_enc_compat(c, slots + 2, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(slots[1]));
            renc = ne;
        }
        CHECK(korb_ary_push_val(c, slots + 2, arr, slots[1]));
    }
    uint32_t pn = 0;
    { const KorbArray *ca = VAL2ARY(slots[0]); for (uint32_t j = 0; j < ca->len; j++) pn += VAL2STR(korb_ary_ptr(ca)[j])->len; }
    uint32_t slen = VAL2STR(KORB_REF_GET(self))->len;
    korb_str_ensure(c, slots + 1, self, slen + pn);              /* single grow; args pinned in arr */
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    memmove(korb_str_ptr_w(s) + pn, korb_str_ptr(s), slen);
    uint32_t off = 0;
    const KorbArray *ca = VAL2ARY(slots[0]);
    for (uint32_t j = 0; j < ca->len; j++) {
        const KorbString *o = VAL2STR(korb_ary_ptr(ca)[j]);
        memcpy(korb_str_ptr_w(s) + off, korb_str_ptr(o), o->len); off += o->len;
    }
    korb_str_set_len(s, slen + pn); korb_str_ptr_w(s)[s->len] = '\0';
    if (UNLIKELY(renc != KORB_STR_ENC(KORB_REF_GET(self)))) KORB_STR_ENC_SET(KORB_REF_GET(self), renc);
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_clear(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    (void)c;(void)slots;(void)a;
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    korb_str_set_len(s, 0); korb_str_ptr_w(s)[0] = '\0';
    return RESULT_OK(KORB_REF_GET(self));
}
/* in-place case/reverse (op: 0 upcase 1 downcase 2 capitalize 3 swapcase 4 reverse);
 * returns self if changed, else nil (Ruby bang convention) — reverse! always self. */
static RESULT korb_str_transform_bang(CTX *c, korb_value *slots, korb_ref self, int op, int mode) {
    CHECK(korb_str_dummy_check(c, slots, KORB_REF_GET(self)));   /* rb_str_check_dummy_enc */
    KORB_STR_MODIFY(c, slots, self);     /* bang mutators check frozen upfront */
    if (op >= 0 && op <= 3 && UNLIKELY(korb_str_case_invalid(c, KORB_REF_GET(self))) &&
        !(mode == 1 && op != 3 && KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8))   /* UTF-8 :ascii up/down/capitalize map bytes, broken or not (swapcase still refuses, as CRuby) */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "input string invalid");
    /* ASCII-8BIT / US-ASCII hold no multi-byte characters and no accented
     * repertoire: CRuby maps only the ASCII range and leaves high bytes alone. */
    if (op >= 0 && op <= 3 && mode != 1) {             /* … and so do the single-byte pages CRuby has no case table for */
        const uint32_t e_ = KORB_STR_ENC(KORB_REF_GET(self));
        if (e_ == KORB_ENC_BINARY || e_ == KORB_ENC_USASCII ||
            (KORB_ENC_SB(c->vm, e_) && e_ != KORB_ENC_BINARY && e_ != KORB_ENC_USASCII && !korb_sb_enc_cases_p(c->vm, e_)))
            mode = 1;
    }
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t len = s->len; bool changed = false;
    if (op == 4) {                                     /* reverse! (UTF-8 char-aware) */
        char *tmp = malloc(len ? len : 1);
        if (!tmp) abort();
        const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
        uint32_t wi = len, i = 0;
        while (i < len) {                              /* same char stepping as #reverse */
            const uint32_t clen = korb_str_char_bytes(c->vm, enc, (const unsigned char *)korb_str_ptr(s), i, len);
            wi -= clen; memcpy(tmp + wi, korb_str_ptr(s) + i, clen); i += clen;
        }
        memcpy(korb_str_ptr_w(s), tmp, len); free(tmp);
        return RESULT_OK(KORB_REF_GET(self));
    }
    const uint32_t be_ = KORB_STR_ENC(KORB_REF_GET(self));
    if (UNLIKELY(!korb_enc_ascii_compat_idx(c->vm, be_) ||   /* Latin-1 & co. too, as #upcase: the byte mapper would write UTF-8 */
                 (KORB_ENC_SB(c->vm, be_) && be_ != KORB_ENC_BINARY && be_ != KORB_ENC_USASCII && mode != 1 &&
                  !korb_str_bytes_ascii(KORB_REF_GET(self))))) {
        const RESULT wr = korb_str_case_wide(c, slots, self, op, mode);
        if (UNLIKELY(wr.state != KORB_NORMAL)) return wr;
        if (wr.value != KORB_NIL) {
            slots[0] = wr.value;                       /* rooted: the splice below allocates */
            s = VAL2STR(KORB_REF_GET(self));
            const KorbString *const m = VAL2STR(slots[0]);
            if (m->len == s->len && memcmp(korb_str_ptr(m), korb_str_ptr(s), m->len) == 0)
                return RESULT_OK(KORB_NIL);
            korb_str_set_len(s, 0);
            CHECK(korb_str_append_str(c, slots + 1, self, KORB_REF_AT(&slots[0])));
            return RESULT_OK(KORB_REF_GET(self));
        }
        s = VAL2STR(KORB_REF_GET(self));               /* the wide attempt allocates */
    }
    /* the mapped bytes can be longer ("ß".upcase! is "SS"), so build into a
     * scratch buffer and splice the result back in */
    char *buf; uint32_t blen;
    changed = korb_case_transform_buf(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), korb_str_ptr(s), len, op, mode, &buf, &blen);
    if (!changed) { free(buf); return RESULT_OK(KORB_NIL); }
    if (blen <= len) {
        s = VAL2STR(KORB_REF_GET(self));
        memcpy(korb_str_ptr_w(s), buf, blen);
        korb_str_set_len(s, blen);
        korb_str_ptr_w(s)[blen] = '\0';
        free(buf);
        return RESULT_OK(KORB_REF_GET(self));
    }
    slots[0] = UNWRAP(korb_str_new(c, slots, buf, blen));   /* may GC: self is a rooted ref */
    free(buf);
    s = VAL2STR(KORB_REF_GET(self));
    korb_str_set_len(s, 0);
    RESULT ar = korb_str_append_str(c, slots + 1, self, KORB_REF_AT(&slots[0]));
    if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_upcase_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a)     { RESULT o = korb_str_case_opts(c, slots, a, 0); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform_bang(c, slots, self, 0, (int)FIX2LONG(o.value)); }
static RESULT korb_m_str_downcase_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { RESULT o = korb_str_case_opts(c, slots, a, 1); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform_bang(c, slots, self, 1, (int)FIX2LONG(o.value)); }
static RESULT korb_m_str_capitalize_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { RESULT o = korb_str_case_opts(c, slots, a, 2); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform_bang(c, slots, self, 2, (int)FIX2LONG(o.value)); }
static RESULT korb_m_str_swapcase_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { RESULT o = korb_str_case_opts(c, slots, a, 3); if (UNLIKELY(o.state != KORB_NORMAL)) return o; return korb_str_transform_bang(c, slots, self, 3, (int)FIX2LONG(o.value)); }
static RESULT korb_m_str_reverse_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a)    { (void)a; return korb_str_transform_bang(c, slots, self, 4, 0); }

/* Replace self bytes [bs,be) with replref (a rooted String); do_repl=false deletes. */
static RESULT korb_str_splice(CTX *c, korb_value *slots, korb_ref self, uint32_t bs, uint32_t be, korb_ref replref, bool do_repl) {
    uint32_t renc = KORB_STR_ENC(KORB_REF_GET(self));
    if (do_repl && !korb_str_enc_combine(c->vm, KORB_REF_GET(self), KORB_REF_GET(replref), &renc))
        return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)),
                                     KORB_STR_ENC(KORB_REF_GET(replref)));   /* the splice adopts a shared encoding */
    uint32_t rn = do_repl ? VAL2STR(KORB_REF_GET(replref))->len : 0;
    uint32_t slen = VAL2STR(KORB_REF_GET(self))->len;
    uint32_t newlen = slen - (be - bs) + rn;
    KorbString *s = korb_str_ensure(c, slots, self, newlen);   /* alloc; self+repl rooted */
    s = VAL2STR(KORB_REF_GET(self));
    /* 7bit with a 7bit piece stays 7bit: s[i] = x in a loop must not rescan the string each time */
    const uint32_t cr = KORB_STR_CR(s) == KORB_STR_CR_7BIT && (!do_repl || korb_str_cr_scan(c->vm, KORB_REF_GET(replref)) == KORB_STR_CR_7BIT)
                      ? KORB_STR_CR_7BIT : KORB_STR_CR_UNKNOWN;
    s = VAL2STR(KORB_REF_GET(self));
    memmove(korb_str_ptr_w(s) + bs + rn, korb_str_ptr(s) + be, slen - be);
    if (rn) { const KorbString *r = VAL2STR(KORB_REF_GET(replref)); memcpy(korb_str_ptr_w(s) + bs, korb_str_ptr(r), rn); }
    korb_str_set_len(s, newlen); korb_str_ptr_w(s)[newlen] = '\0';
    KORB_STR_ENC_SET(KORB_REF_GET(self), renc);
    KORB_STR_CR_SET(s, cr);
    return RESULT_OK(KORB_REF_GET(self));
}
/* Compute byte span [*bs,*be) for a string index target. idx + optional len arg
 * (len_v = KORB_NIL if absent). *found=false ⇒ no match / out of range. */
/* If *v isn't already an integer but responds to #to_int, replace it with the
 * coerced value (may GC — call before reading the receiver string). */
/* CRuby's conversion_mismatch: a #to_X that ANSWERS WITH THE WRONG TYPE is an
 * error of its own, named after the method that misbehaved — distinct from the
 * receiver simply not having #to_X, which is the caller's "no implicit
 * conversion of X into Y".  `recv` must be read after the dispatch (it moves).
 * Kernel#Integer is the exception: a wrong-typed #to_int there is not fatal
 * (it goes on to #to_str / #to_i), so it passes raise_mismatch = false. */
static RESULT korb_raise_conv_mismatch(CTX *c, korb_value *slots, korb_value recv, korb_value got,
                                       const char *const target, const char *const meth) {
    const char *const rn = korb_coerce_name(c, recv);   /* interned / literal: no GC hazard */
    const char *const gn = got == KORB_NIL ? "nil" : got == KORB_TRUE ? "true" : got == KORB_FALSE ? "false" : korb_coerce_name(c, got);   /* the answer is named as inspect does for nil / true / false */
    return korb_raise(c, slots, KORB_E_TYPE, 0, "can't convert %s into %s (%s#%s gives %s)",
                      rn, target, rn, meth, gn);
}
/* raise_mismatch = false leaves a wrong-typed #to_int as a plain FALSE, for the
 * one caller that goes on to another protocol (Kernel#Integer tries #to_str and
 * #to_i next: Integer(obj) is 42 when #to_int misbehaves but #to_str gives "42"). */
static RESULT korb_coerce_to_int_x(CTX *c, korb_value *slots, korb_value *v, bool raise_mismatch) {
    korb_sword_t tmp;
    if (korb_to_index(*v, &tmp)) return RESULT_OK(KORB_TRUE);
    /* a Bignum IS an Integer, just past the index range — the caller's RangeError,
     * never a conversion mismatch, and nothing to ask #to_int about. */
    if (KORB_BIGNUM_P(*v)) return RESULT_OK(KORB_FALSE);
    if (raise_mismatch && KORB_COMPLEX_P(*v) && VAL2CPX(*v)->im != LONG2FIX(0))   /* Numeric#to_int is #to_i: an imaginary part is a RangeError (an exact 0 goes on to #to_int) */
        return korb_raise_complex_conv(c, slots, *v, "Integer");
    if (raise_mismatch && KORB_FLOAT_P(*v)) {          /* rb_num2long reads a Float itself: RangeError, not Float#to_int's FloatDomainError */
        const double d = korb_float_val(*v);
        if (UNLIKELY(!(d >= -9223372036854775808.0 && d < 9223372036854775808.0))) {
            char b[40];
            korb_float_range_str(d, b, sizeof b);
            return korb_raise(c, slots, KORB_E_RANGE, 0, "float %s out of range of integer", b);
        }
    }
    slots[0] = *v;                                    /* root the receiver across respond_to?/to_int dispatch */
    if (!korb_responds_to_coerce(c, slots + 1, slots[0], korb_intern_lit(c->vm, "to_int", 6))) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }
    *v = slots[0];                                    /* the probe may have moved it */
    return korb_coerce_to_int_asked(c, slots, v, raise_mismatch);
}
/* the part after #respond_to? said yes (Kernel#Integer has asked already: CRuby asks once) */
static RESULT korb_coerce_to_int_asked(CTX *c, korb_value *slots, korb_value *v, bool raise_mismatch) {
    korb_sword_t tmp;
    const uint32_t to_int = korb_intern_lit(c->vm, "to_int", 6);
    slots[0] = *v;
    RESULT r = korb_send_impl(c, slots + 1, to_int, 0, 0, NULL, NULL, NULL);   /* receiver at slots[0] */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (raise_mismatch && UNLIKELY(KORB_FLOAT_P(r.value)))   /* #to_int answered a Float: rb_to_integer wants an Integer */
        return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "Integer", "to_int");
    if (!korb_to_index(r.value, &tmp)) {
        if (raise_mismatch && !KORB_BIGNUM_P(r.value))   /* an out-of-range Integer answer is not a type mismatch */
            return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "Integer", "to_int");
        *v = r.value; return RESULT_OK(KORB_FALSE);
    }
    *v = r.value;
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_coerce_to_int(CTX *c, korb_value *slots, korb_value *v) { return korb_coerce_to_int_x(c, slots, v, true); }
/* rb_to_int (Integer#[] / digits): a Float goes through Float#to_int (FloatDomainError / Bignum), not NUM2LONG's RangeError */
static RESULT korb_coerce_to_int_rb(CTX *c, korb_value *slots, korb_value *v) {
    if (KORB_FLOAT_P(*v)) return korb_coerce_to_int_asked(c, slots, v, true);
    return korb_coerce_to_int(c, slots, v);
}
/* If *v isn't an Array, try #to_ary; returns TRUE (with *v the Array) or FALSE (leaves *v). */
/* nil_ok mirrors rb_check_array_type (CRuby's "check" family): a #to_ary that
 * answers nil means "not an Array", not a type error, and the caller falls back
 * (IO#puts prints #to_s; Array.new reads the argument as a size).  Every other
 * caller follows rb_convert_type, where a nil answer IS the error. */
static RESULT korb_coerce_to_ary_x(CTX *c, korb_value *slots, korb_value *v, bool nil_ok) {
    if (KORB_ARRAY_P(*v)) return RESULT_OK(KORB_TRUE);
    const uint32_t to_ary = korb_intern_lit(c->vm, "to_ary", 6);
    if (nil_ok) {                                     /* rb_check_array_type: a #method_missing may answer too */
        const RESULT cr = korb_check_funcall(c, slots, v, to_ary);   /* roots the receiver at slots[0] */
        if (UNLIKELY(cr.state != KORB_NORMAL) || cr.value == KORB_FALSE) return cr;
        if (KORB_ARRAY_P(*v)) return RESULT_OK(KORB_TRUE);
        const korb_value got = *v;
        *v = slots[0];                                /* the (moved) receiver */
        if (got == KORB_NIL) return RESULT_OK(KORB_FALSE);
        return korb_raise_conv_mismatch(c, slots + 1, slots[0], got, "Array", "to_ary");
    }
    slots[0] = *v;
    {   /* a user #respond_to? is asked as rb_check_funcall does (its arity, the deprecated 1-parameter warning) */
        RESULT err;
        const int ur = korb_user_respond_to(c, slots + 1, &slots[0], to_ary, &err);
        if (UNLIKELY(err.state != KORB_NORMAL)) return err;
        if (ur == 0 || (ur < 0 && !korb_responds_to_coerce(c, slots + 1, slots[0], to_ary))) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }
        if (ur == 1 && !korb_responds_to(c, slots[0], to_ary)) {   /* a yes with no #to_ary: only a user #method_missing can answer (check_funcall_missing) */
            const struct korb_method *const mm = korb_class_find_method(korb_dispatch_class(c, slots[0]), c->vm->mid_method_missing, NULL);
            if (mm == NULL || (mm->kind == KORB_METHOD_CFUNC && mm->rfn == korb_m_obj_method_missing)) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }
        }
    }
    RESULT r = korb_send_impl(c, slots + 1, to_ary, 0, 0, NULL, NULL, NULL);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (!KORB_ARRAY_P(r.value)) {
        if (nil_ok && r.value == KORB_NIL) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }   /* the (moved) receiver */
        return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "Array", "to_ary");
    }
    *v = r.value;
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_coerce_to_ary(CTX *c, korb_value *slots, korb_value *v) { return korb_coerce_to_ary_x(c, slots, v, false); }
/* If *v isn't a String, try #to_str; returns TRUE (with *v the String) or FALSE (leaves *v). */
static RESULT korb_coerce_to_str(CTX *c, korb_value *slots, korb_value *v) {
    if (KORB_STRING_P(*v)) return RESULT_OK(KORB_TRUE);
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    slots[0] = *v;                                    /* root the receiver across respond_to?/to_str dispatch */
    if (!korb_responds_to_coerce(c, slots + 1, slots[0], to_str)) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }
    *v = slots[0];
    return korb_coerce_to_str_asked(c, slots, v);
}
/* the part after #respond_to? said yes (Kernel#String has asked already) */
static RESULT korb_coerce_to_str_asked(CTX *c, korb_value *slots, korb_value *v) {
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    slots[0] = *v;
    RESULT r = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);   /* receiver at slots[0] */
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (!KORB_STRING_P(r.value))
        return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "String", "to_str");
    *v = r.value;
    return RESULT_OK(KORB_TRUE);
}
/* If *v isn't a Hash, try #to_hash; TRUE (with *v the Hash), FALSE (no #to_hash,
 * *v left), or the mismatch raise. */
static RESULT korb_coerce_to_hash_x(CTX *c, korb_value *slots, korb_value *v, bool nil_ok) {
    if (KORB_HASH_P(*v)) return RESULT_OK(KORB_TRUE);
    const uint32_t to_hash = korb_intern_lit(c->vm, "to_hash", 7);
    slots[0] = *v;
    if (!korb_responds_to_coerce(c, slots + 1, slots[0], to_hash)) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }
    RESULT r = korb_send_impl(c, slots + 1, to_hash, 0, 0, NULL, NULL, NULL);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (!KORB_HASH_P(r.value)) {
        if (nil_ok && r.value == KORB_NIL) { *v = slots[0]; return RESULT_OK(KORB_FALSE); }   /* Kernel#Hash keeps its own wording */
        return korb_raise_conv_mismatch(c, slots + 1, slots[0], r.value, "Hash", "to_hash");
    }
    *v = r.value;
    return RESULT_OK(KORB_TRUE);
}
static RESULT korb_coerce_to_hash(CTX *c, korb_value *slots, korb_value *v) { return korb_coerce_to_hash_x(c, slots, v, false); }
static RESULT korb_str_idx_conv(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out);   /* fwd: index→long, Bignum too big → RangeError */
/* Character count of the whole string — an O(n) walk, so the span code pulls it
 * only when a negative or open bound actually needs it. */
static uint32_t korb_span_ncp(CTX *const c, const KorbString *const s, const uint32_t enc, uint32_t *const cache) {
    if (*cache == UINT32_MAX)
        *cache = KORB_STR_CR(s) == KORB_STR_CR_7BIT ? s->len
               : enc == KORB_ENC_UTF8 && KORB_STR_CR(s) == KORB_STR_CR_VALID ? korb_utf8_count_valid((const unsigned char *)korb_str_ptr(s), s->len)
               : korb_enc_charcount(c->vm, enc, korb_str_ptr(s), s->len);
    return *cache;
}
static bool korb_str_broken_sep_p(CTX *c, korb_value *slots, korb_value sv);   /* fwd */
/* rb_str_index: the byte offset of `sub` at a character boundary of self, -1 = none; incompatible encodings raise */
static RESULT korb_str_index_str(CTX *c, korb_value *slots, korb_ref self, const korb_value sub0, int32_t *at) {
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    const bool plain = korb_str_ascii_only_p(c->vm, sub0) && KORB_STR_ENC(sub0) == enc;
    if (UNLIKELY(!plain)) {
        uint32_t ce;
        if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sub0, &ce)))
            return korb_raise_enc_compat(c, slots, enc, KORB_STR_ENC(sub0));
    }
    slots[0] = sub0;
    if (UNLIKELY(!plain) && !korb_str_ascii_only_p(c->vm, sub0) && korb_str_broken_sep_p(c, slots + 1, sub0)) { *at = -1; return RESULT_OK(KORB_NIL); }
    const KorbString *const s = VAL2STR(KORB_REF_GET(self)), *const n = VAL2STR(slots[0]);
    uint32_t boff = 0;
    int32_t b = korb_byte_find(korb_str_ptr(s), s->len, korb_str_ptr(n), n->len);
    while (b >= 0 && UNLIKELY(!korb_str_char_head_p(c->vm, KORB_REF_GET(self), boff + (uint32_t)b))) {   /* a hit inside a character is no hit */
        boff += (uint32_t)b + 1;
        b = korb_byte_find(korb_str_ptr(s) + boff, s->len - boff, korb_str_ptr(n), n->len);
    }
    *at = b >= 0 ? (int32_t)(boff + (uint32_t)b) : -1;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_str_target_span(CTX *c, korb_value *slots, korb_ref self, korb_value idx, korb_value len_v, bool *found, uint32_t *bs, uint32_t *be, bool write) {
    if (KORB_REGEXP_P(idx))                            /* str[re] / str[re, capture] → matched byte span (sets $~) */
        return korb_re_str_span(c, slots, self, idx, len_v, found, bs, be, write);
    if (!KORB_STRING_P(idx) && !KORB_RANGE_P(idx)) {   /* coerce a non-String/Range index via #to_int (before reading self) */
        slots[0] = idx;                                /* the original, rooted for the message */
        slots[1] = len_v;
        RESULT cr = korb_coerce_to_int(c, slots + 2, &idx);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE) return korb_raise_no_int(c, slots + 2, slots[0]);   /* no #to_int, or it gave a non-Integer */
        len_v = slots[1];
    }
    const bool has_len = (len_v != KORB_NIL);
    if (len_v != KORB_NIL) {
        slots[0] = len_v; slots[1] = idx;              /* both rooted across the #to_int */
        RESULT cr = korb_coerce_to_int(c, slots + 2, &len_v);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE) return korb_raise_no_int(c, slots + 2, slots[0]);
        idx = slots[1];
    }
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && !korb_enc_char_steppable(c->vm, enc)
        && !korb_str_bytes_ascii(KORB_REF_GET(self))) return korb_str_enc_notimpl(c, slots, KORB_REF_GET(self));
    uint32_t ncp_cache = UINT32_MAX;
    *found = true;
    if (KORB_STRING_P(idx)) {                          /* substring target */
        slots[0] = idx;
        int32_t at;
        CHECK(korb_str_index_str(c, slots + 1, self, idx, &at));
        const KorbString *const sub = VAL2STR(slots[0]);
        if (at < 0) {
            *found = false;
            if (write) return korb_raise(c, slots, KORB_E_INDEX, 0, "string not matched");
            return RESULT_OK(KORB_NIL);
        }
        *bs = (uint32_t)at; *be = (uint32_t)at + sub->len;
        return RESULT_OK(KORB_NIL);
    }
    korb_sword_t st, ln, st_raw = 0;
    if (KORB_RANGE_P(idx)) {
        slots[0] = idx;                                 /* the bounds' #to_int may GC: re-derive the Range and self after each */
        const KorbRange *r = VAL2RANGE(idx);
        const bool beginless = (r->rbegin == KORB_NIL);
        const bool endless   = (r->rend   == KORB_NIL);
        korb_sword_t b, e;
        if (beginless) b = 0;
        else { RESULT cr = korb_str_idx_conv(c, slots + 1, r->rbegin, &b); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
        r = VAL2RANGE(slots[0]); s = VAL2STR(KORB_REF_GET(self));
        if (endless) e = (korb_sword_t)korb_span_ncp(c, s, enc, &ncp_cache);
        else { RESULT cr = korb_str_idx_conv(c, slots + 1, r->rend, &e); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
        r = VAL2RANGE(slots[0]); s = VAL2STR(KORB_REF_GET(self)); idx = slots[0];
        const korb_sword_t b_raw = b;
        if (b < 0) b += korb_span_ncp(c, s, enc, &ncp_cache);
        if (write && (b < 0 || b > (korb_sword_t)korb_span_ncp(c, s, enc, &ncp_cache))) {     /* []= : an out-of-range Range begin is a RangeError (not IndexError) */
            char lo[24] = "", hi[24] = "";               /* the range as written, CRuby's message shape ("-9..1 out of range") */
            if (!beginless) snprintf(lo, sizeof lo, "%ld", (long)b_raw);
            if (!endless)   snprintf(hi, sizeof hi, "%ld", (long)e);
            return korb_raise(c, slots, KORB_E_RANGE, 0, "%s%s%s out of range", lo, r->exclude_end ? "..." : "..", hi);
        }
        if (!endless && e < 0) e += korb_span_ncp(c, s, enc, &ncp_cache);
        {   const korb_sword_t ncp = (korb_sword_t)korb_span_ncp(c, s, enc, &ncp_cache);
            if (e > ncp) e = ncp;                       /* a huge end: e - b + 1 would wrap (0..2**63-1) */
        }
        st = b; ln = (b < 0) ? 0 : ((endless || r->exclude_end) ? e - 1 : e) - b + 1; if (ln < 0) ln = 0;   /* b < 0: nil below, and e - b may wrap */
    } else {
        if (UNLIKELY(!korb_to_index(idx, &st))) return korb_raise_no_int(c, slots, idx);
        st_raw = st;                                                 /* the index as written, for the error message */
        if (st < 0) st += korb_span_ncp(c, s, enc, &ncp_cache);
        if (len_v != KORB_NIL) {
            if (UNLIKELY(!korb_to_index(len_v, &ln))) return korb_raise_no_int(c, slots, len_v);
        } else ln = 1;
    }
    const bool single = (!has_len && !KORB_RANGE_P(idx));   /* str[i]: one char, nil at end (read only) */
    /* Resolve the start byte first: ncp <= s->len, so a start that lands before
     * the last byte already satisfies every bound below and the O(n) character
     * count is never needed. */
    if (LIKELY(st >= 0 && ln >= 0 && st <= (korb_sword_t)s->len)) {
        (void)korb_str_cr_scan(c->vm, KORB_REF_GET(self));
        const uint32_t bs0 = korb_str_step_cr(c->vm, s, enc, 0, (uint32_t)st);
        if (LIKELY(bs0 < s->len)) {
            if (ln > (korb_sword_t)s->len) ln = (korb_sword_t)s->len;   /* stepping clamps at len anyway */
            *bs = bs0;
            *be = korb_str_step_cr(c->vm, s, enc, bs0, (uint32_t)ln);
            return RESULT_OK(KORB_NIL);
        }
    }
    const uint32_t ncp = korb_span_ncp(c, s, enc, &ncp_cache);
    if (st < 0 || st > (korb_sword_t)ncp || ln < 0 || (single && !write && st == (korb_sword_t)ncp)) {
        *found = false;
        if (write && ln < 0) return korb_raise(c, slots, KORB_E_INDEX, 0, "negative length %ld", (long)ln);
        if (write && !KORB_RANGE_P(idx)) return korb_raise(c, slots, KORB_E_INDEX, 0, "index %ld out of string", (long)st_raw);
        return RESULT_OK(KORB_NIL);
    }
    if (single && write && st == (korb_sword_t)ncp) ln = 0;              /* str[len]=x → append (empty span at end) */
    if (ln > (korb_sword_t)ncp) ln = (korb_sword_t)ncp;                  /* before st + ln, which would overflow */
    if (st + ln > (korb_sword_t)ncp) ln = (korb_sword_t)ncp - st;
    *bs = korb_enc_byteoff(c->vm, enc, korb_str_ptr(s), s->len, (uint32_t)st);
    *be = korb_enc_byteoff(c->vm, enc, korb_str_ptr(s), s->len, (uint32_t)(st + ln));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_str_aset(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t fl = ((const AroObjectHeader *)(uintptr_t)KORB_REF_GET(self))->flags;
    if (KORB_SLICE_LEN(a) == 3) {   /* rb_str_aset_m: (Regexp, capture) or NUM2LONG both; a Range / String start or a nil length is a TypeError */
        const korb_value i0 = KORB_SLICE_GET(a, 0), l0 = KORB_SLICE_GET(a, 1);
        const korb_value bad = (!KORB_REGEXP_P(i0) && (i0 == KORB_NIL || KORB_STRING_P(i0) || KORB_RANGE_P(i0))) ? i0 : l0 == KORB_NIL ? l0 : KORB_UNDEF;
        if (UNLIKELY(bad != KORB_UNDEF)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer", korb_coerce_name(c, bad));
    }
    if (UNLIKELY((fl & KORB_FL_FROZEN) && !(fl & KORB_FL_CHILLED)) && KORB_SLICE_LEN(a) >= 2 && KORB_SLICE_LEN(a) <= 3) {
        bool ff; uint32_t fbs, fbe;   /* CRuby locates the target first: a bad range / index is RangeError / IndexError, not FrozenError */
        const RESULT fsp = korb_str_target_span(c, slots, self, KORB_SLICE_GET(a, 0), KORB_SLICE_LEN(a) == 3 ? KORB_SLICE_GET(a, 1) : KORB_NIL, &ff, &fbs, &fbe, true);
        if (UNLIKELY(fsp.state != KORB_NORMAL)) return fsp;
        if (!ff) return korb_raise(c, slots, KORB_E_INDEX, 0, "index out of string");
    }
    KORB_STR_MODIFY(c, slots, self);
    uint32_t na = KORB_SLICE_LEN(a);
    if (UNLIKELY(na < 2 || na > 3)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2..3)", na);
    korb_value idx = KORB_SLICE_GET(a, 0);
    korb_value len_v = (na == 3) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    /* Which comes first, locating the target or converting the replacement?
     * CRuby resolves a Regexp/String/Range target up front (a miss there raises
     * without ever asking the replacement for #to_str) and only the plain index
     * path converts first. */
    /* rb_str_update: an Integer start with a length >= 0 checks the encodings before the index */
    const bool span_first = (!FIXNUM_P(idx) && !KORB_FLOAT_P(idx)) || (len_v != KORB_NIL && !(FIXNUM_P(len_v) && FIX2LONG(len_v) >= 0));
    bool found; uint32_t bs = 0, be = 0;
    if (span_first) {
        RESULT sp = korb_str_target_span(c, slots, self, idx, len_v, &found, &bs, &be, true);
        if (UNLIKELY(sp.state != KORB_NORMAL)) return sp;
    }
    slots[0] = KORB_SLICE_GET(a, na - 1);             /* replacement — #to_str it (may run Ruby → keep it rooted here) */
    if (UNLIKELY(!KORB_STRING_P(slots[0]))) {          /* #to_str (a wrong-typed one raises) */
        korb_value repl = slots[0];
        const RESULT cr = korb_coerce_to_str(c, slots + 1, &repl);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        slots[0] = repl;
        if (cr.value != KORB_TRUE) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, repl));
    }
    if (!span_first) {
        idx = KORB_SLICE_GET(a, 0);                    /* #to_str may have moved them */
        len_v = (na == 3) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
        uint32_t ce;                                   /* an incompatible replacement before the index (CRuby) */
        if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), slots[0], &ce)))
            return korb_raise_enc_compat(c, slots + 1, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(slots[0]));
        RESULT sp = korb_str_target_span(c, slots + 1, self, idx, len_v, &found, &bs, &be, true);   /* slots+1: preserve repl in slots[0] */
        if (UNLIKELY(sp.state != KORB_NORMAL)) return sp;
    } else {                                           /* #to_str could have shortened self meanwhile */
        const uint32_t slen = VAL2STR(KORB_REF_GET(self))->len;
        if (UNLIKELY(KORB_REGEXP_P(KORB_SLICE_GET(a, 0)) && found && be > slen))   /* rb_str_subpat_set */
            return korb_raise(c, slots + 1, KORB_E_RUNTIME, 0, "string modified");
        if (bs > slen) bs = slen;
        if (be > slen) be = slen;
    }
    if (!found) return korb_raise(c, slots, KORB_E_INDEX, 0, "index out of string");
    CHECK(korb_str_splice(c, slots + 1, self, bs, be, KORB_REF_AT(&slots[0]), true));   /* bs/be are byte offsets (GC-stable) */
    return RESULT_OK(KORB_SLICE_GET(a, na - 1));   /* `a[i]=v` evaluates to v (original RHS, not the coerced string) */
}
static RESULT korb_m_str_slice_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t na = KORB_SLICE_LEN(a);
    if (UNLIKELY(na < 1 || na > 2)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", na);
    KORB_STR_MODIFY(c, slots, self);
    const bool re_idx = KORB_REGEXP_P(KORB_SLICE_GET(a, 0));   /* decided before the span call allocates */
    if (re_idx) CHECK(korb_re_check_subject(c, slots, KORB_REF_GET(self)));
    korb_value idx = KORB_SLICE_GET(a, 0);
    korb_value len_v = (na >= 2) ? KORB_SLICE_GET(a, 1) : KORB_NIL;
    bool found; uint32_t bs = 0, be = 0;
    RESULT sp = korb_str_target_span(c, slots, self, idx, len_v, &found, &bs, &be, false);
    if (UNLIKELY(sp.state != KORB_NORMAL)) return sp;
    if (!found) return RESULT_OK(KORB_NIL);
    {   /* an index's #to_int may have shortened the string: the span meets the current text (CRuby) */
        const uint32_t cur = VAL2STR(KORB_REF_GET(self))->len;
        if (UNLIKELY(bs > cur)) return RESULT_OK(KORB_NIL);
        if (UNLIKELY(be > cur)) be = cur;
    }
    if (re_idx) CHECK(korb_str_md_cow(c, slots, self));   /* $~ (just set) keeps the pre-slice text */
    slots[0] = UNWRAP(korb_str_slice_new(c, slots, self, bs, be - bs));   /* removed part */
    if (KORB_STRING_P(KORB_SLICE_GET(a, 0))) KORB_STR_ENC_SET(slots[0], KORB_STR_ENC(KORB_SLICE_GET(a, 0)));   /* a copy of the argument (rb_str_aref) */
    CHECK(korb_str_splice(c, slots + 1, self, bs, be, self, false));      /* delete it */
    return RESULT_OK(slots[0]);
}
/* in-place whitespace strip (mode: 0 both, 1 left, 2 right). self if changed else nil. */
static bool korb_str_sets_match_cp(korb_slice a, uint32_t cp, bool bytes);
static inline uint32_t korb_str_dec1(const char *p, uint32_t avail, uint32_t *clen, bool bytes);
static RESULT korb_str_sets_prepare(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static uint32_t korb_utf8_dec1(const char *p, uint32_t avail, uint32_t *clen);
/* Decode the codepoint ending at byte `end` (start of it in *cs); a broken tail is one raw byte. */
static uint32_t korb_utf8_dec_last(const char *p, uint32_t start, uint32_t end, uint32_t *cs) {
    uint32_t b = end - 1;
    while (b > start && end - b < 4 && ((unsigned char)p[b] & 0xC0) == 0x80) b--;
    uint32_t cl; const uint32_t cp = korb_utf8_dec1(p + b, end - b, &cl);
    if (b + cl != end) { *cs = end - 1; return (unsigned char)p[end - 1]; }
    *cs = b; return cp;
}
/* strip's trimmed-span scan (mode 0 both / 1 left / 2 right): whitespace, or
 * with selector args the codepoints matched by every set. */
static void korb_str_strip_span(const struct korb_vm *vm, uint32_t enc, const KorbString *s, korb_slice a, int mode, uint32_t *lo_out, uint32_t *hi_out) {
    const char *const d = korb_str_ptr(s);
    uint32_t lo = 0, hi = s->len;
    const bool has_set = KORB_SLICE_LEN(a) >= 1;
    bool be_;
    const uint32_t unit = korb_enc_fixed_unit(vm, enc, &be_);
    if (UNLIKELY(unit != 0)) {   /* UTF-16/32: a NUL byte inside a code unit is not a NUL character */
        uint32_t first_keep = hi, last_keep_end = 0;
        for (uint32_t i = 0; i < hi; ) {
            uint32_t cl; const uint32_t cp = korb_enc_codepoint_at(vm, enc, (const unsigned char *)d, i, hi, &cl);
            if (!cl) cl = unit;
            const bool trim = has_set ? korb_str_sets_match_cp(a, cp, false)
                                      : (cp < 0x80 && (korb_is_ws((unsigned char)cp) || cp == 0));
            if (!trim) { if (first_keep == hi) first_keep = i; last_keep_end = i + cl; }
            i += cl;
        }
        if (first_keep == hi) { *lo_out = (mode == 1) ? hi : 0; *hi_out = (mode == 1) ? hi : 0; return; }   /* everything trimmable: empty */
        *lo_out = (mode != 2) ? first_keep : 0;
        *hi_out = (mode != 1) ? last_keep_end : hi;
        return;
    }
    const bool bytes = KORB_ENC_SB(vm, enc);
    if (mode != 2)
        while (lo < hi) {
            uint32_t cl = 1;
            const uint32_t cp = has_set ? korb_str_dec1(d + lo, hi - lo, &cl, bytes) : (unsigned char)d[lo];
            if (has_set ? korb_str_sets_match_cp(a, cp, bytes) : (korb_is_ws((unsigned char)cp) || cp == 0)) lo += cl; else break;
        }
    if (mode != 1)
        while (hi > lo) {
            uint32_t cs = hi - 1;
            const uint32_t cp = !has_set || bytes ? (unsigned char)d[hi - 1] : korb_utf8_dec_last(d, lo, hi, &cs);
            if (has_set ? korb_str_sets_match_cp(a, cp, bytes) : (korb_is_ws((unsigned char)cp) || cp == 0)) hi = cs; else break;
        }
    *lo_out = lo; *hi_out = hi;
}
/* strip's encoding checks (mode 0 strip / 1 lstrip / 2 rstrip).  CRuby decodes
 * from the left in #lstrip, so an invalid codepoint at the first non-space
 * position is an ArgumentError; #rstrip rejects any broken string outright with
 * an Encoding::CompatibilityError. */
static RESULT korb_str_strip_enc_check(CTX *c, korb_value *slots, korb_value v, int mode) {
    const uint32_t enc = KORB_STR_ENC(v);
    const korb_mb_t trans = enc >= KORB_ENC_OTHER_MIN ? korb_enc_mb_of(c->vm, enc) : 0;   /* EUC-JP, Shift_JIS … */
    bool be32 = true;
    const uint32_t wu = enc >= KORB_ENC_OTHER_MIN ? korb_enc_fixed_unit(c->vm, enc, &be32) : 0;
    if (wu != 0) {   /* UTF-32: a unit above U+10FFFF / a surrogate / a partial tail is broken; UTF-16: a lone or truncated surrogate / an odd tail */
        const KorbString *const s32 = VAL2STR(v);
        const unsigned char *const q = (const unsigned char *)korb_str_ptr(s32);
        const uint32_t n32 = s32->len;
        uint32_t bad = n32, i = 0;                          /* offset of the first broken unit; len = none */
        if (wu == 4) {
            for (; i + 4 <= n32; i += 4) {
                const uint32_t u = be32 ? ((uint32_t)q[i] << 24 | q[i + 1] << 16 | q[i + 2] << 8 | q[i + 3])
                                        : ((uint32_t)q[i + 3] << 24 | q[i + 2] << 16 | q[i + 1] << 8 | q[i]);
                if (u > 0x10FFFF || (u >= 0xD800 && u <= 0xDFFF)) { bad = i; break; }
            }
        } else {
            while (i + 2 <= n32) {
                const uint32_t u = be32 ? ((uint32_t)q[i] << 8 | q[i + 1]) : ((uint32_t)q[i + 1] << 8 | q[i]);
                if (u >= 0xD800 && u <= 0xDBFF) {
                    const uint32_t lo = i + 4 <= n32 ? (be32 ? ((uint32_t)q[i + 2] << 8 | q[i + 3]) : ((uint32_t)q[i + 3] << 8 | q[i + 2])) : 0;
                    if (lo >= 0xDC00 && lo <= 0xDFFF) { i += 4; continue; }
                    bad = i; break;
                }
                if (u >= 0xDC00 && u <= 0xDFFF) { bad = i; break; }
                i += 2;
            }
        }
        if (bad == n32 && i < n32) bad = i;                 /* the partial tail */
        if (bad == n32) return RESULT_OK(KORB_NIL);
        char m32[96];
        snprintf(m32, sizeof m32, "invalid byte sequence in %s", korb_enc_name_of(c->vm, enc));
        if (mode != 2) {                                    /* lstrip reaches the broken unit only through leading spaces */
            uint32_t j = 0;
            while (j < bad && j + wu <= n32 && (wu == 4 ? (be32 ? (q[j] | q[j + 1] | q[j + 2]) == 0 && q[j + 3] <= ' '
                                                                 : (q[j + 1] | q[j + 2] | q[j + 3]) == 0 && q[j] <= ' ')
                                                         : (be32 ? q[j] == 0 && q[j + 1] <= ' ' : q[j + 1] == 0 && q[j] <= ' '))) j += wu;
            if (j >= bad) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "%s", m32);
        }
        if (mode != 1) return korb_raise_enc_compat_msg(c, slots, m32);
        return RESULT_OK(KORB_NIL);
    }
    if (enc == KORB_ENC_USASCII && mode != 1) {              /* a byte >= 0x80 is broken in US-ASCII: rstrip / strip refuse it */
        const KorbString *const as = VAL2STR(v);
        const unsigned char *const ap = (const unsigned char *)korb_str_ptr(as);
        for (uint32_t i = 0; i < as->len; i++)
            if (ap[i] >= 0x80) return korb_raise_enc_compat_msg(c, slots, "invalid byte sequence in US-ASCII");
        return RESULT_OK(KORB_NIL);
    }
    if (enc != KORB_ENC_UTF8 && trans == 0) return RESULT_OK(KORB_NIL);
    const KorbString *const s = VAL2STR(v);
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    if (trans ? korb_mb_valid(trans, p, s->len) : korb_str_utf8_valid(s)) return RESULT_OK(KORB_NIL);
    char msg[96];
    snprintf(msg, sizeof msg, "invalid byte sequence in %s", korb_enc_name_of(c->vm, enc));
    if (mode != 2) {
        uint32_t i = 0;
        while (i < s->len && p[i] <= ' ') i++;         /* leading ASCII spaces */
        if (i < s->len && (trans ? korb_mb_len(trans, p, i, s->len) <= 0 : korb_utf8_seq_len(p, i, s->len) == 0))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "%s", msg);
    }
    if (mode != 1) return korb_raise_enc_compat_msg(c, slots, msg);
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_str_strip_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int mode) {
    if (mode != 1) CHECK(korb_str_dummy_check(c, slots, KORB_REF_GET(self)));   /* rstrip_offset's rb_str_check_dummy_enc (lstrip has none) */
    KORB_STR_MODIFY(c, slots, self);
    if (KORB_SLICE_LEN(a) == 0) CHECK(korb_str_strip_enc_check(c, slots, KORB_REF_GET(self), mode));
    else CHECK(korb_str_sets_prepare(c, slots, self, a));
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t lo, hi;
    korb_str_strip_span(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), s, a, mode, &lo, &hi);
    if (lo == 0 && hi == s->len) return RESULT_OK(KORB_NIL);   /* unchanged */
    uint32_t nlen = hi - lo;
    if (lo) memmove(korb_str_ptr_w(s), korb_str_ptr(s) + lo, nlen);
    korb_str_set_len(s, nlen); korb_str_ptr_w(s)[nlen] = '\0';
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_strip_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_str_strip_bang(c, slots, self, a, 0); }
static RESULT korb_m_str_lstrip_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_strip_bang(c, slots, self, a, 1); }
static RESULT korb_m_str_rstrip_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_strip_bang(c, slots, self, a, 2); }
/* a broken separator never matches (CRuby's chompped_length: is_broken_string(rs)) */
static bool korb_str_broken_sep_p(CTX *c, korb_value *slots, korb_value sv) {
    slots[0] = sv;
    const RESULT r = korb_m_str_valid_encoding(c, slots + 1, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(NULL, 0));
    return r.state == KORB_NORMAL && r.value == KORB_FALSE;
}
/* CRuby's chompped_length for chomp(sep) / chomp!(sep): the kept byte length in *out. */
static RESULT korb_str_chomp_sep_len(CTX *c, korb_value *slots, korb_ref self, korb_value sv, uint32_t *const out) {
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t len = s->len;
    const KorbString *sep = VAL2STR(sv);
    /* chompped_length: "" and a lone newline in the separator's own encoding
     * work in the receiver's encoding, before any rb_enc_check */
    bool sbe = true;
    const uint32_t su = korb_enc_fixed_unit(c->vm, KORB_STR_ENC(sv), &sbe);
    const bool nl_sep = su ? (sep->len == su && korb_fixed_ascget((const unsigned char *)korb_str_ptr(sep), 0, su, sbe) == '\n')
                           : (sep->len == 1 && korb_str_ptr(sep)[0] == '\n');
    if (len == 0 || (sep->len > len && sep->len != 0)) {   /* rslen > len comes first, even for a newline (CRuby) */ *out = len; return RESULT_OK(KORB_NIL); }
    if (!nl_sep && sep->len != 0) {
        uint32_t ce;                              /* rb_enc_check(str, rs) */
        if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sv, &ce)))
            return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sv));
        s = VAL2STR(KORB_REF_GET(self)); sep = VAL2STR(sv);
    }
    bool be = true;
    const uint32_t u = korb_enc_fixed_unit(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), &be);
    if (nl_sep) {                                 /* the universal line ending: \r\n, \n, or \r */
        len -= korb_str_trailing_nl(c->vm, KORB_REF_GET(self));
    } else if (sep->len == 0 && u) {              /* "" in UTF-16/32: whole trailing \n / \r\n units */
        const unsigned char *const sp = (const unsigned char *)korb_str_ptr(s);
        while (len >= u && len % u == 0 && korb_fixed_ascget(sp, len - u, u, be) == '\n') {
            len -= u;
            if (len >= u && korb_fixed_ascget(sp, len - u, u, be) == '\r') len -= u;
        }
    } else if (sep->len == 0) {                   /* "" → each trailing \n with the \r before it */
        while (len >= 1 && korb_str_ptr(s)[len-1] == '\n') { len--; if (len >= 1 && korb_str_ptr(s)[len-1] == '\r') len--; }
    } else if (len >= sep->len && memcmp(korb_str_ptr(s) + len - sep->len, korb_str_ptr(sep), sep->len) == 0 &&
               korb_str_char_head_p(c->vm, KORB_REF_GET(self), len - sep->len) &&
               !korb_str_broken_sep_p(c, slots, sv)) {
        len -= sep->len;                          /* one trailing occurrence, not from inside a character (CRuby) */
    }
    *out = len;
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_m_str_chomp_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    if (VAL2STR(KORB_REF_GET(self))->len == 0) return RESULT_OK(KORB_NIL);   /* empty → nil, before any sep check (CRuby) */
    if (KORB_SLICE_LEN(a) >= 1 && KORB_SLICE_GET(a, 0) != KORB_NIL &&
        !KORB_STRING_P(KORB_SLICE_GET(a, 0))) {      /* coerce the separator via #to_str */
        korb_value sv0 = KORB_SLICE_GET(a, 0);
        if (UNLIKELY(!korb_responds_to_coerce_p(c, slots, &sv0, korb_intern_lit(c->vm, "to_str", 6))))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, sv0));
        slots[0] = sv0;
        RESULT sr = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
        if (UNLIKELY(!KORB_STRING_P(sr.value)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        KORB_REF_SET(KORB_SLICE_REF(a, 0), sr.value);   /* the slice cell is rooted; keep the coerced String there */
    }
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t n = s->len;
    if (KORB_SLICE_LEN(a) >= 1) {                    /* chomp!(sep) */
        korb_value sv = KORB_SLICE_GET(a, 0);
        if (sv == KORB_NIL) return RESULT_OK(KORB_NIL);   /* nil sep → no-op → nil */
        CHECK(korb_str_chomp_sep_len(c, slots + 1, self, sv, &n));
        s = VAL2STR(KORB_REF_GET(self));
        if (n == s->len) return RESULT_OK(KORB_NIL);
        KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* again: the separator's #to_str may have frozen it */
        s = VAL2STR(KORB_REF_GET(self));                  /* a chilled warning may GC */
        korb_str_set_len(s, n); korb_str_ptr_w(s)[n] = '\0';
        return RESULT_OK(KORB_REF_GET(self));
    }
    {   /* no arg → $/ (usually "\n"; nil → no-op; custom → that separator) */
        const korb_value rs = korb_const_get(c->vm, korb_intern_lit(c->vm, "$/", 2));
        if (rs == KORB_NIL) return RESULT_OK(KORB_NIL);
        if (KORB_STRING_P(rs) && !(VAL2STR(rs)->len == 1 && korb_str_ptr(VAL2STR(rs))[0] == '\n')) {
            const KorbString *sep = VAL2STR(rs);
            s = VAL2STR(KORB_REF_GET(self));
            if (sep->len == 0) { while (n >= 1 && korb_str_ptr(s)[n-1] == '\n') { if (n >= 2 && korb_str_ptr(s)[n-2] == '\r') n--; n--; } }
            else if (n >= sep->len && memcmp(korb_str_ptr(s) + n - sep->len, korb_str_ptr(sep), sep->len) == 0) n -= sep->len;
            if (n == s->len) return RESULT_OK(KORB_NIL);
            korb_str_set_len(s, n); korb_str_ptr_w(s)[n] = '\0';
            return RESULT_OK(KORB_REF_GET(self));
        }
    }
    { const uint32_t nl = korb_str_trailing_nl(c->vm, KORB_REF_GET(self));
      if (nl == 0) return RESULT_OK(KORB_NIL);
      n -= nl; }
    korb_str_set_len(s, n); korb_str_ptr_w(s)[n] = '\0';
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_chop_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    KORB_STR_MODIFY(c, slots, self);     /* chop! checks frozen upfront (even for "") */
    KorbString *s = VAL2STR(KORB_REF_GET(self));
    if (s->len == 0) return RESULT_OK(KORB_NIL);
    const uint32_t n = s->len - korb_str_last_char_bytes(c->vm, KORB_REF_GET(self));
    korb_str_set_len(s, n); korb_str_ptr_w(s)[n] = '\0';
    return RESULT_OK(KORB_REF_GET(self));
}

/* One byte of a tr/charset spec: a leading backslash escapes the next byte, so
 * " \-'" is the three chars ' ', '-', '\'' (CRuby's trnext). */
static unsigned char korb_charset_next_byte(const char *set, uint32_t n, uint32_t *i) {
    if (set[*i] == '\\' && *i + 1 < n) (*i)++;
    return (unsigned char)set[(*i)++];
}
/* Decode one UTF-8 codepoint, but treat an invalid lead / truncated / bad
 * continuation as a single raw byte (so byte-range sets like "\x00-\xFF" and
 * binary strings work).  Sets *clen (>=1). */
static uint32_t korb_utf8_dec1(const char *p, uint32_t avail, uint32_t *clen) {
    const unsigned char b0 = (unsigned char)p[0];
    if (b0 < 0x80) { *clen = 1; return b0; }
    const int len = (b0 & 0xE0) == 0xC0 ? 2 : (b0 & 0xF0) == 0xE0 ? 3 : (b0 & 0xF8) == 0xF0 ? 4 : 1;
    if (len == 1 || (uint32_t)len > avail) { *clen = 1; return b0; }
    for (int k = 1; k < len; k++) if (((unsigned char)p[k] & 0xC0) != 0x80) { *clen = 1; return b0; }
    uint32_t cp = b0 & (0x7Fu >> len);
    for (int k = 1; k < len; k++) cp = (cp << 6) | ((unsigned char)p[k] & 0x3F);
    *clen = (uint32_t)len; return cp;
}
/* Codepoint-aware charset match: parse the set as UTF-8 codepoints, honouring
 * `a-b` ranges and a leading `^` complement (a lone "^" is literal). */
/* korb_charset_next_byte's codepoint twin: skip an escaping backslash, decode. */
static uint32_t korb_charset_next_cp(const char *set, uint32_t n, uint32_t *i, const bool bytes) {
    if (bytes) return korb_charset_next_byte(set, n, i);   /* a single-byte receiver: the set is bytes too */
    if (set[*i] == '\\' && *i + 1 < n) (*i)++;
    uint32_t cl; const uint32_t cp = korb_utf8_dec1(set + *i, n - *i, &cl);
    *i += cl;
    return cp;
}
/* One character of a receiver: a byte in a single-byte encoding (binary /
 * US-ASCII / Latin-1…), else a UTF-8 codepoint. */
static inline uint32_t korb_str_dec1(const char *p, uint32_t avail, uint32_t *clen, const bool bytes) {
    if (bytes) { *clen = 1; return (unsigned char)p[0]; }
    return korb_utf8_dec1(p, avail, clen);
}
static bool korb_charset_match_cp(const char *set, uint32_t n, uint32_t cp, const bool bytes) {
    bool neg = false; uint32_t i = 0;
    if (n > 1 && set[0] == '^') { neg = true; i = 1; }
    bool in = false;
    while (i < n) {
        const uint32_t lo = korb_charset_next_cp(set, n, &i, bytes);
        if (i < n && set[i] == '-' && i + 1 < n) {   /* lo-hi range */
            i++;
            const uint32_t hi = korb_charset_next_cp(set, n, &i, bytes);
            if (lo <= cp && cp <= hi) in = true;
        } else if (lo == cp) in = true;
    }
    return neg ? !in : in;
}
/* All set args must match (intersection), by codepoint. */
static bool korb_str_sets_match_cp(korb_slice a, uint32_t cp, const bool bytes) {
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        const korb_value sv = KORB_SLICE_GET(a, j);
        if (!KORB_STRING_P(sv)) continue;
        const KorbString *set = VAL2STR(sv);
        if (!korb_charset_match_cp(korb_str_ptr(set), set->len, cp, bytes)) return false;
    }
    return true;
}
/* Coerce every set arg to a String via #to_str (in place), TypeError otherwise. */
static RESULT korb_str_sets_coerce(CTX *c, korb_value *slots, korb_slice a) {
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        korb_value sv = KORB_SLICE_GET(a, j);
        if (KORB_STRING_P(sv)) continue;
        if (KORB_OBJECT_P(sv) && korb_responds_to_coerce_p(c, slots, &sv, to_str)) {
            slots[0] = sv;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            if (KORB_STRING_P(sr.value)) { KORB_REF_SET(KORB_SLICE_REF(a, j), sr.value); continue; }
        }
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, j)));
    }
    return RESULT_OK(KORB_NIL);
}
/* A charset spec with a descending range "b-a" (b > a) is invalid in Ruby.
 * Returns the offending pair via lo and hi (else false). Skips a leading '^'. */
static bool korb_charset_bad_range(const char *set, uint32_t n, unsigned char *lo, unsigned char *hi) {
    uint32_t i = 0;
    if (n > 1 && set[0] == '^') i = 1;
    while (i < n) {
        const unsigned char a = korb_charset_next_byte(set, n, &i);
        if (i < n && set[i] == '-' && i + 1 < n) {
            i++;
            const unsigned char b = korb_charset_next_byte(set, n, &i);
            if (a > b) { *lo = a; *hi = b; return true; }
        }
    }
    return false;
}
static bool korb_charset_bad_range_cp(const char *s, uint32_t n, uint32_t *lo_out, uint32_t *hi_out, const bool bytes);   /* fwd */
static RESULT korb_raise_tr_range(CTX *c, korb_value *slots, const uint32_t lo, const uint32_t hi);   /* fwd */
/* Raise ArgumentError if any set arg in `a` has a descending range. */
static RESULT korb_str_sets_validate(CTX *c, korb_value *slots, korb_slice a) {
    unsigned char lo, hi;
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        const korb_value sv = KORB_SLICE_GET(a, j);
        if (!KORB_STRING_P(sv)) continue;
        /* CRuby decodes the set char by char, so malformed bytes are an error */
        if (UNLIKELY(KORB_STR_ENC(sv) == KORB_ENC_UTF8 && !korb_str_utf8_valid(VAL2STR(sv))))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in UTF-8");
        if (KORB_STR_ENC(sv) == KORB_ENC_UTF8) {   /* codepoint ranges (a multibyte "ん-ち") */
            uint32_t clo, chi;
            if (korb_charset_bad_range_cp(korb_str_ptr(VAL2STR(sv)), VAL2STR(sv)->len, &clo, &chi, false))
                return korb_raise_tr_range(c, slots, clo, chi);
        } else if (korb_charset_bad_range(korb_str_ptr(VAL2STR(sv)), VAL2STR(sv)->len, &lo, &hi))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid range \"%c-%c\" in string transliteration", lo, hi);
    }
    return RESULT_OK(KORB_NIL);
}
/* Selector-arg prologue shared by strip/lstrip/rstrip: #to_str each set,
 * reject an encoding-incompatible set, validate the ranges. */
static RESULT korb_str_sets_prepare(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_str_sets_coerce(c, slots, a));
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        const korb_value sv = KORB_SLICE_GET(a, j);
        uint32_t ce;
        if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sv, &ce)))
            return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sv));
    }
    return korb_str_sets_validate(c, slots, a);
}
/* delete_prefix/suffix (mode 0/1); in_place → bang (self if changed else nil). */
static RESULT korb_str_delfix(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int mode, bool in_place) {
    if (in_place) KORB_STR_MODIFY(c, slots, self);   /* delete_prefix!/suffix! check frozen upfront */
    korb_value pv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(pv))) {                  /* coerce arg via #to_str */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(pv) && korb_responds_to_coerce_p(c, slots, &pv, to_str)) {
            slots[0] = pv;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            /* StringValue: a nil from #to_str is a mismatch too */
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            pv = sr.value;
        }
        if (!KORB_STRING_P(pv)) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    if (UNLIKELY(KORB_STR_ENC(pv) != KORB_STR_ENC(KORB_REF_GET(self)))) {   /* rb_enc_check (cold: encodings differ) */
        uint32_t ne;
        /* CRuby skips the check for a broken affix (the suffix: always; the prefix: when both are ASCII-compatible) */
        const bool skip = !korb_str_enc_valid(c->vm, VAL2STR(pv), KORB_STR_ENC(pv)) &&
            (mode == 1 || (korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(pv)) && korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_REF_GET(self)))));
        if (!skip && !korb_str_enc_combine(c->vm, KORB_REF_GET(self), pv, &ne)) return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(pv));
    }
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *p = VAL2STR(pv);
    uint32_t bs = 0, be = s->len; bool match = false;
    /* an empty affix deletes nothing (bang → nil); the cut must land on a
     * character boundary, so a partial multi-byte sequence never matches */
    if (p->len > 0 && p->len <= s->len) {
        const uint32_t cut = (mode == 0) ? p->len : s->len - p->len;
        const bool same = (mode == 0) ? memcmp(korb_str_ptr(s), korb_str_ptr(p), p->len) == 0
                                      : memcmp(korb_str_ptr(s) + cut, korb_str_ptr(p), p->len) == 0;
        /* CRuby: a broken suffix never matches; a broken prefix only in a broken String; both then stop on a character boundary */
        const bool pbroken = same && !korb_str_enc_valid(c->vm, p, KORB_STR_ENC(pv));
        const bool ok = same && (!pbroken || (mode == 0 && !korb_str_enc_valid(c->vm, s, KORB_STR_ENC(KORB_REF_GET(self)))));
        if (ok && korb_str_char_head_p(c->vm, KORB_REF_GET(self), cut)) {
            if (mode == 0) bs = cut; else be = cut;
            match = true;
        }
    }
    if (!in_place) return korb_str_slice_new(c, slots, self, bs, be - bs);
    if (!match) return RESULT_OK(KORB_NIL);
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));   /* again: the argument's #to_str may have frozen it (CRuby's str_modify) */
    KorbString *m = VAL2STR(KORB_REF_GET(self));
    uint32_t nlen = be - bs;
    if (bs) memmove(korb_str_ptr_w(m), korb_str_ptr(m) + bs, nlen);
    korb_str_set_len(m, nlen); korb_str_ptr_w(m)[nlen] = '\0';
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_delete_prefix(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_str_delfix(c, slots, self, a, 0, false); }
static RESULT korb_m_str_delete_suffix(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { return korb_str_delfix(c, slots, self, a, 1, false); }
static RESULT korb_m_str_delete_prefix_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_delfix(c, slots, self, a, 0, true); }
static RESULT korb_m_str_delete_suffix_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_delfix(c, slots, self, a, 1, true); }
static RESULT korb_m_str_between(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value lo = KORB_SLICE_GET(a, 0), hi = KORB_SLICE_GET(a, 1);
    (void)lo; (void)hi;
    return korb_num_between(c, slots, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), KORB_SLICE_GET(a, 1));
}
static RESULT korb_m_str_clamp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value lo, hi;
    if (UNLIKELY(KORB_CLAMP_SLOW_P(a))) return korb_clamp_slow(c, slots, self, a);
    if (KORB_SLICE_LEN(a) == 1) {
        if (UNLIKELY(!KORB_RANGE_P(KORB_SLICE_GET(a, 0))))            /* clamp(x) single non-Range → TypeError */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Range)", korb_type_name(KORB_SLICE_GET(a, 0)));
        const KorbRange *r = VAL2RANGE(KORB_SLICE_GET(a, 0)); if (UNLIKELY(r->exclude_end && r->rend != KORB_NIL)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "cannot clamp with an exclusive range"); lo = r->rbegin; hi = r->rend;
    } else if (KORB_SLICE_LEN(a) == 2) { lo = KORB_SLICE_GET(a, 0); hi = KORB_SLICE_GET(a, 1); }
    else return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2)", (unsigned)KORB_SLICE_LEN(a));
    korb_value s = KORB_REF_GET(self);
    if (UNLIKELY(lo != KORB_NIL && hi != KORB_NIL && !(KORB_STRING_P(lo) && KORB_STRING_P(hi))))
        return korb_m_cmpbl_clamp(c, slots, self, a);   /* min <=> max comes first, and blames the two bounds */
    if (UNLIKELY(KORB_STRING_P(lo) && KORB_STRING_P(hi) && korb_cmp_values(lo, hi) > 0))   /* Comparable#clamp checks the bounds first */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "min argument must be less than or equal to max argument");
    if (lo != KORB_NIL) {                              /* nil bound = unbounded that side */
        if (UNLIKELY(!KORB_STRING_P(lo))) return korb_raise_cmperr(c, slots, 0, s, lo, false);
        if (korb_cmp_values(s, lo) < 0) return RESULT_OK(lo);
    }
    if (hi != KORB_NIL) {
        if (UNLIKELY(!KORB_STRING_P(hi))) return korb_raise_cmperr(c, slots, 0, s, hi, false);
        if (korb_cmp_values(s, hi) > 0) return RESULT_OK(hi);
    }
    return RESULT_OK(s);
}
/* delete: remove chars present in ALL set args. (in_place → delete!) */
static RESULT korb_str_delete_into(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool in_place) {
    /* CRuby's rb_str_delete_bang returns first for an empty receiver: no arity check, no #to_str, not even the
     * frozen check ("".freeze.delete!("a") is nil).  Otherwise the sets are converted before the frozen check. */
    if (VAL2STR(KORB_REF_GET(self))->len == 0)
        return in_place ? RESULT_OK(KORB_NIL) : korb_str_slice_new(c, slots, self, 0, 0);
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    CHECK(korb_str_sets_prepare(c, slots, self, a));   /* #to_str, encoding compatibility, ranges */
    if (in_place) KORB_STR_MODIFY(c, slots, self);
    if (UNLIKELY(korb_str_tr_invalid(c, KORB_REF_GET(self))))   /* CRuby's codepoint loop */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, KORB_STR_ENC(KORB_REF_GET(self))));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t n = s->len;
    KorbString *r = korb_str_alloc(c, slots, n);
    s = VAL2STR(KORB_REF_GET(self));                   /* re-read after alloc */
    uint32_t w = 0;
    const bool bytes = KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)));
    for (uint32_t i = 0; i < n; ) {                     /* iterate by character */
        uint32_t cl; const uint32_t cp = korb_str_dec1(korb_str_ptr(s) + i, n - i, &cl, bytes);
        if (cl == 0) cl = 1;
        if (!korb_str_sets_match_cp(a, cp, bytes)) { memcpy(korb_str_ptr_w(r) + w, korb_str_ptr(s) + i, cl); w += cl; }
        i += cl;
    }
    korb_str_set_len(r, w); korb_str_ptr_w(r)[w] = '\0';
    if (!in_place) { KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(KORB_REF_GET(self))); return RESULT_OK((korb_value)r); }
    bool changed = (w != n);
    slots[0] = (korb_value)r;
    KorbString *s2 = korb_str_ensure(c, slots + 1, self, w);
    r = VAL2STR(slots[0]);
    memcpy(korb_str_ptr_w(s2), korb_str_ptr(r), w);
    korb_str_set_len(s2, w); korb_str_ptr_w(s2)[w] = '\0';
    return RESULT_OK(changed ? KORB_REF_GET(self) : KORB_NIL);
}
/* tr / delete / count / squeeze / tr_s scan ASCII-compatible bytes; a UTF-16/32 receiver with String
 * operands runs as its UTF-8 form in prelude (String#__korb_wide_tr). */
/* a non-ASCII String in EUC-JP / Shift_JIS / GBK …: the byte path would match a trail byte ("\x81\x41" holds an "A") */
static bool korb_str_mb_table_p(const struct korb_vm *vm, korb_value v) {
    bool be;
    const uint32_t e = KORB_STR_ENC(v);
    return UNLIKELY(e >= KORB_ENC_OTHER_MIN) && !KORB_ENC_SB(vm, e) && korb_enc_fixed_unit(vm, e, &be) == 0 && !korb_str_ascii_only_p(vm, v);
}
static bool korb_str_wide_tr_p(const struct korb_vm *vm, korb_value sv, korb_slice a) {
    const uint32_t enc = KORB_STR_ENC(sv); bool be;
    bool mb = false;
    uint32_t hi_enc = UINT32_MAX - 1;                   /* two non-ASCII encodings: the prelude raises; MAX-1 = self not looked at */
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        const korb_value av = KORB_SLICE_GET(a, i);
        if (!KORB_STRING_P(av)) return false;
        mb |= korb_str_mb_table_p(vm, av);
        if (UNLIKELY(!korb_str_ascii_only_p(vm, av))) {
            if (!korb_str_enc_valid(vm, VAL2STR(av), KORB_STR_ENC(av))) return true;   /* a broken set: ArgumentError */
            if (hi_enc == UINT32_MAX - 1) hi_enc = korb_str_ascii_only_p(vm, sv) ? UINT32_MAX : enc;
            if (hi_enc == UINT32_MAX) hi_enc = KORB_STR_ENC(av);
            else if (hi_enc != KORB_STR_ENC(av)) return true;
        }
    }
    if (LIKELY(enc < KORB_ENC_OTHER_MIN)) return mb;
    if (korb_enc_fixed_unit(vm, enc, &be) != 0) return true;
    /* a non-ASCII argument onto an "other" receiver: the byte path would write it back as UTF-8 */
    return mb || hi_enc != UINT32_MAX - 1 || korb_str_mb_table_p(vm, sv);
}
static RESULT korb_str_wide_tr(CTX *c, korb_value *slots, korb_ref self, korb_slice a, const char *const name) {
    const uint32_t n = KORB_SLICE_LEN(a);
    slots[0] = KORB_REF_GET(self);
    slots[1] = ID2SYM(korb_intern(c->vm, name, (uint32_t)strlen(name)));
    for (uint32_t i = 0; i < n; i++) slots[2 + i] = KORB_SLICE_GET(a, i);
    return korb_send_impl(c, slots + 2 + n, korb_intern_lit(c->vm, "__korb_wide_tr", 14), 0, n + 1, NULL, NULL, NULL);
}
#define KORB_STR_WIDE_TR(name) do { \
    if (UNLIKELY(korb_str_wide_tr_p(c->vm, KORB_REF_GET(self), a))) return korb_str_wide_tr(c, slots, self, a, (name)); } while (0)
static RESULT korb_m_str_delete(CTX *c, korb_value *slots, korb_ref self, korb_slice a)   { KORB_STR_WIDE_TR("delete"); return korb_str_delete_into(c, slots, self, a, false); }
static RESULT korb_m_str_delete_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { KORB_STR_WIDE_TR("delete!"); return korb_str_delete_into(c, slots, self, a, true); }
/* expand a tr spec (byte level) — `a-z` ranges into individual bytes. */
static uint32_t korb_tr_expand(const char *s, uint32_t n, unsigned char *out, uint32_t cap) {
    uint32_t k = 0, i = 0;
    while (i < n && k < cap) {
        const unsigned char lo = korb_charset_next_byte(s, n, &i);
        if (i < n && s[i] == '-' && i + 1 < n) {
            const uint32_t save = i;
            i++;
            const unsigned char hi = korb_charset_next_byte(s, n, &i);
            if (lo <= hi) { for (int ch = lo; ch <= (int)hi && k < cap; ch++) out[k++] = (unsigned char)ch; }
            else { out[k++] = lo; i = save; }             /* descending: not a range (the caller already rejected it) */
        } else out[k++] = lo;
    }
    return k;
}
/* Codepoint-level tr set expansion: `a-z` ranges into individual codepoints,
 * multibyte chars preserved.  Skips a leading '^' if `skip_caret`. */
static uint32_t korb_tr_expand_cp(const char *s, uint32_t n, uint32_t *out, uint32_t cap, const bool bytes) {
    uint32_t k = 0, i = 0;
    while (i < n && k < cap) {
        const uint32_t lo = korb_charset_next_cp(s, n, &i, bytes);
        if (i < n && s[i] == '-' && i + 1 < n) {             /* lo-hi range */
            i++;
            const uint32_t hi = korb_charset_next_cp(s, n, &i, bytes);
            for (uint32_t ch = lo; ch <= hi && k < cap; ch++) out[k++] = ch;
        } else out[k++] = lo;
    }
    return k;
}
/* True if a tr set has a descending codepoint range; reports lo/hi. */
static bool korb_charset_bad_range_cp(const char *s, uint32_t n, uint32_t *lo_out, uint32_t *hi_out, const bool bytes) {
    uint32_t i = 0;
    if (n > 1 && s[0] == '^') i = 1;
    while (i < n) {
        const uint32_t lo = korb_charset_next_cp(s, n, &i, bytes);
        if (i < n && s[i] == '-' && i + 1 < n) {
            i++;
            const uint32_t hi = korb_charset_next_cp(s, n, &i, bytes);
            if (lo > hi) { *lo_out = lo; *hi_out = hi; return true; }
        }
    }
    return false;
}
/* CRuby names the range only when both ends are ASCII */
static RESULT korb_raise_tr_range(CTX *c, korb_value *slots, const uint32_t lo, const uint32_t hi) {
    if (lo < 128 && hi < 128) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid range \"%c-%c\" in string transliteration", (int)lo, (int)hi);
    return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid range in string transliteration");
}
/* String#tr(from, to) — byte-level translate; `^` negation, ranges, to-empty
 * deletes, to-shorter repeats its last char.  (UTF-8 chars beyond ASCII pass.) */
/* tr/tr_s: both sets must be encoding-compatible with self (CompatibilityError). */
static RESULT korb_str_tr_enc_check(CTX *c, korb_value *slots, korb_value self, korb_value fv, korb_value tv) {
    uint32_t ce;
    /* the whole tr/tr_s/delete/squeeze/count family refuses a broken receiver */
    if (UNLIKELY(KORB_STR_ENC(self) == KORB_ENC_UTF8 && !korb_str_utf8_valid(VAL2STR(self))))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in UTF-8");
    if (UNLIKELY(!korb_str_enc_combine(c->vm, self, fv, &ce))) return korb_raise_enc_compat(c, slots, KORB_STR_ENC(self), KORB_STR_ENC(fv));
    if (UNLIKELY(!korb_str_enc_combine(c->vm, self, tv, &ce))) return korb_raise_enc_compat(c, slots, KORB_STR_ENC(self), KORB_STR_ENC(tv));
    return RESULT_OK(KORB_NIL);
}
/* --- Ruby 4.1 String#tr(hash) -------------------------------------------
 * Each single-codepoint key is replaced by its value (any length; "" deletes).
 * Unlike the two-set form there are no ranges and no `^`, and the result takes
 * the COMBINED encoding of the receiver and every key and value.
 *
 * CRuby 4.1.0dev (2026-09-11) gets the empty-hash case wrong — `"x".tr({})`
 * answers nil and `tr!` empties the receiver — and fails its own tr_spec on it
 * (4 failures).  This follows the spec, which is the contract.
 *
 * Non-ASCII-compatible encodings (UTF-16/32) go through UTF-8 and back, the
 * same round trip korb_str_case_wide uses. */
static RESULT korb_tc_convert(CTX *c, korb_value *slots, korb_value src, const char *fromb, const char *tob, bool *ok);   /* fwd (transcode.c) */

/* Every key must be exactly one character.  Checked on the UTF-8 forms, so a
 * UTF-16 key is measured after the round trip, not on its raw bytes. */
static RESULT korb_tr_hash_keys_ok(CTX *c, korb_value *slots, const KorbArray *pairs)
{
    for (uint32_t k = 0; k < pairs->len / 2; k++) {
        const KorbString *const ks = VAL2STR(korb_ary_ptr(pairs)[2 * k]);
        uint32_t cl = 0;
        if (ks->len) (void)korb_utf8_dec1(korb_str_ptr(ks), ks->len, &cl);
        if (UNLIKELY(ks->len == 0 || cl != ks->len))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "keys must be of size 1");
    }
    return RESULT_OK(KORB_NIL);
}

/* Scan `sv` (UTF-8 bytes) replacing each char that equals one of `n` keys.
 * keys/vals are flat in `pairs` ([k0,v0,k1,v1,…], all UTF-8 Strings).
 * *changed reports whether anything was replaced.  No GC: writes to `ms`. */
static void korb_tr_hash_scan(FILE *ms, const KorbString *s, const KorbArray *pairs, bool *changed)
{
    const uint32_t n = pairs->len / 2;
    for (uint32_t i = 0; i < s->len; ) {
        uint32_t cl; (void)korb_utf8_dec1(korb_str_ptr(s) + i, s->len - i, &cl);
        const char *const cp_bytes = korb_str_ptr(s) + i;
        uint32_t hit = n;
        for (uint32_t k = 0; k < n; k++) {
            const KorbString *const ks = VAL2STR(korb_ary_ptr(pairs)[2 * k]);
            if (ks->len == cl && memcmp(korb_str_ptr(ks), cp_bytes, cl) == 0) { hit = k; break; }
        }
        if (hit == n) { fwrite(cp_bytes, 1, cl, ms); i += cl; continue; }
        const KorbString *const vs = VAL2STR(korb_ary_ptr(pairs)[2 * hit + 1]);
        if (vs->len) fwrite(korb_str_ptr(vs), 1, vs->len, ms);
        *changed = true;
        i += cl;
    }
}

/* *out = the translated String (encoding already set).  *changed says whether
 * any character was replaced, which is what tr! reports. */
static RESULT korb_str_tr_hash(CTX *c, korb_value *slots, korb_ref self, korb_value hv, korb_value *out, bool *changed)
{
    struct korb_vm *const vm = c->vm;
    *changed = false;
    slots[0] = hv;                                        /* root the hash across the coercions */
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 8));     /* flat [k0,v0,…], all coerced */
    korb_ref pairs = KORB_REF_AT(&slots[1]);
    uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    slots[4] = KORB_REF_GET(self);                       /* representative of the running encoding */
    for (uint32_t i = 0; ; i++) {
        if (i >= VAL2HASH(slots[0])->len) break;          /* re-read: a #to_str below runs Ruby */
        for (uint32_t half = 0; half < 2; half++) {
            slots[2] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * i + half];
            if (!KORB_STRING_P(slots[2])) {               /* #to_str, else TypeError (CRuby wording) */
                korb_value cv = slots[2];
                const RESULT cr = korb_coerce_to_str(c, slots + 5, &cv);   /* above slots[4]: the callee's frame must not clobber it */
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (UNLIKELY(cr.value != KORB_TRUE))
                    return korb_raise(c, slots + 5, KORB_E_TYPE, 0, "no implicit conversion of %s into String",
                                      korb_coerce_name(c, cv));
                slots[2] = cv;
            }
            /* every key and value joins the result encoding; slots[4] carries a
             * string IN the running combination so the fold is associative */
            uint32_t ce;
            if (UNLIKELY(!korb_str_enc_combine(vm, slots[4], slots[2], &ce)))
                return korb_raise_enc_compat(c, slots + 5, KORB_STR_ENC(slots[4]), KORB_STR_ENC(slots[2]));
            if (ce != KORB_STR_ENC(slots[4])) slots[4] = slots[2];   /* the wider side becomes the representative */
            enc = ce;
            CHECK(korb_ary_push_val(c, slots + 5, pairs, slots[2]));
        }
    }
    /* a broken receiver is an error even when the hash is empty (CRuby's own
     * implementation short-circuits here and misses it; the spec does not) */
    if (UNLIKELY(KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8 &&
                 !korb_str_utf8_valid(VAL2STR(KORB_REF_GET(self)))))
        return korb_raise(c, slots + 2, KORB_E_ARGUMENT, 0, "invalid byte sequence in UTF-8");
    const bool wide = !korb_enc_ascii_compat_idx(vm, KORB_STR_ENC(KORB_REF_GET(self)));
    if (wide) {                                           /* UTF-16/32: work in UTF-8 and convert back */
        const char *const ename = korb_enc_name_of(vm, KORB_STR_ENC(KORB_REF_GET(self)));
        bool ok = false;
        slots[2] = UNWRAP(korb_tc_convert(c, slots + 2, KORB_REF_GET(self), ename, "UTF-8", &ok));
        if (!ok) return korb_raise(c, slots + 3, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", ename);
        korb_ref u8self = KORB_REF_AT(&slots[2]);
        slots[3] = UNWRAP(korb_ary_new(c, slots + 3, 8));
        korb_ref u8pairs = KORB_REF_AT(&slots[3]);
        for (uint32_t k = 0; ; k++) {
            if (k >= VAL2ARY(KORB_REF_GET(pairs))->len) break;
            slots[5] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(pairs)))[k];
            slots[5] = UNWRAP(korb_tc_convert(c, slots + 5, slots[5], korb_enc_name_of(vm, KORB_STR_ENC(slots[5])), "UTF-8", &ok));
            if (!ok) return korb_raise(c, slots + 6, KORB_E_ARGUMENT, 0, "invalid byte sequence");
            CHECK(korb_ary_push_val(c, slots + 6, u8pairs, slots[5]));
        }
        char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
        if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
        CHECK(korb_tr_hash_keys_ok(c, slots + 6, VAL2ARY(KORB_REF_GET(u8pairs))));   /* on the UTF-8 forms */
        korb_tr_hash_scan(ms, VAL2STR(KORB_REF_GET(u8self)), VAL2ARY(KORB_REF_GET(u8pairs)), changed);
        fclose(ms);
        RESULT nr = korb_str_new(c, slots + 5, buf ? buf : "", (uint32_t)sz);
        free(buf);
        if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
        slots[5] = nr.value; KORB_STR_ENC_SET(slots[5], KORB_ENC_UTF8);
        slots[5] = UNWRAP(korb_tc_convert(c, slots + 6, slots[5], "UTF-8", korb_enc_name_of(vm, enc), &ok));
        if (!ok) return korb_raise(c, slots + 6, KORB_E_ARGUMENT, 0, "invalid byte sequence");
        *out = slots[5];
        return RESULT_OK(*out);
    }
    CHECK(korb_tr_hash_keys_ok(c, slots + 2, VAL2ARY(KORB_REF_GET(pairs))));
    char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
    if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    korb_tr_hash_scan(ms, VAL2STR(KORB_REF_GET(self)), VAL2ARY(KORB_REF_GET(pairs)), changed);
    fclose(ms);
    RESULT nr = korb_str_new(c, slots + 2, buf ? buf : "", (uint32_t)sz);
    free(buf);
    if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
    KORB_STR_ENC_SET(nr.value, enc);
    *out = nr.value;
    return RESULT_OK(*out);
}

static RESULT korb_m_str_tr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t na = KORB_SLICE_LEN(a);
    if (UNLIKELY(na != 1 && na != 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", na);
    KORB_STR_WIDE_TR("tr");
    if (na == 1) {                                       /* Ruby 4.1 hash form */
        if (UNLIKELY(!KORB_HASH_P(KORB_SLICE_GET(a, 0))))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Hash)",
                              korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        korb_value out = KORB_NIL; bool changed = false;
        CHECK(korb_str_tr_hash(c, slots, self, KORB_SLICE_GET(a, 0), &out, &changed));
        return RESULT_OK(out);
    }
    if (UNLIKELY(KORB_HASH_P(KORB_SLICE_GET(a, 0))))    /* a Hash with a 2nd arg is the two-set form */
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of Hash into String");
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    slots[0] = KORB_SLICE_GET(a, 0);                    /* from_str (coerce via #to_str) */
    if (!KORB_STRING_P(slots[0]) && KORB_OBJECT_P(slots[0]) && korb_responds_to_coerce(c, slots + 1, slots[0], to_str)) {
        RESULT r = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");
        slots[0] = r.value;
    }
    slots[1] = KORB_SLICE_GET(a, 1);                    /* to_str (staged after from's coercion) */
    if (!KORB_STRING_P(slots[1]) && KORB_OBJECT_P(slots[1]) && korb_responds_to_coerce(c, slots + 2, slots[1], to_str)) {
        RESULT r = korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], r.value, "String", "to_str");
        slots[1] = r.value;
    }
    if (UNLIKELY(!KORB_STRING_P(slots[0]) || !KORB_STRING_P(slots[1])))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_STRING_P(slots[0]) ? slots[1] : slots[0]));
    CHECK(korb_str_tr_enc_check(c, slots + 2, KORB_REF_GET(self), slots[0], slots[1]));
    const korb_value fv = slots[0], tv = slots[1];
    const KorbString *fs = VAL2STR(fv), *ts = VAL2STR(tv);
    bool bytes = KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)));   /* binary / Latin-1: tr works on bytes */
    uint32_t res_enc = KORB_STR_ENC(KORB_REF_GET(self));
    { uint32_t ce;   /* a 7-bit receiver takes the replacement's encoding ("a".force_encoding("US-ASCII").tr("a", "é") is UTF-8) */
      if (korb_str_enc_combine(c->vm, KORB_REF_GET(self), tv, &ce) && ce != res_enc) { res_enc = ce; bytes = KORB_ENC_SB(c->vm, ce); } }
    { uint32_t rlo, rhi;
      if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len != 0 &&   /* tr_trans returns before it reads the sets of an empty receiver */
                   (korb_charset_bad_range_cp(korb_str_ptr(fs), fs->len, &rlo, &rhi, bytes) || korb_charset_bad_range_cp(korb_str_ptr(ts), ts->len, &rlo, &rhi, bytes))))
          return korb_raise_tr_range(c, slots, rlo, rhi); }
    bool neg = fs->len > 1 && korb_str_ptr(fs)[0] == '^';   /* a lone "^" is the literal char, not a complement */
    uint32_t fromx[1024], tox[1024];
    uint32_t fn = korb_tr_expand_cp(korb_str_ptr(fs) + (neg ? 1 : 0), fs->len - (neg ? 1u : 0u), fromx, 1024, bytes);
    uint32_t tn = korb_tr_expand_cp(korb_str_ptr(ts), ts->len, tox, 1024, bytes);
    const KorbString *s = VAL2STR(KORB_REF_GET(self));      /* no GC during the scan */
    /* each input char (>= 1 byte) becomes at most one 4-byte char: no stdio stream needed (it was fwrite per char) */
    char sbuf[1024];
    const size_t cap = (size_t)s->len * 4u + 1u;
    char *const buf = cap <= sizeof sbuf ? sbuf : malloc(cap);
    if (!buf) { fprintf(stderr, "koruby: oom (tr)\n"); abort(); }
    size_t sz = 0;
    bool hit = false;                                       /* no char replaced: the encoding stays the receiver's */
    for (uint32_t i = 0; i < s->len; ) {
        uint32_t cl; const uint32_t cp = korb_str_dec1(korb_str_ptr(s) + i, s->len - i, &cl, bytes);
        int idx = -1;
        for (uint32_t k = 0; k < fn; k++) if (fromx[k] == cp) { idx = (int)k; break; }
        bool match = neg ? (idx < 0) : (idx >= 0);
        if (!match) { memcpy(buf + sz, korb_str_ptr(s) + i, cl); sz += cl; i += cl; continue; }   /* pass through verbatim */
        i += cl; hit = true;
        if (tn == 0) continue;                              /* delete */
        const uint32_t out_cp = neg ? tox[tn - 1] : tox[(uint32_t)idx < tn ? (uint32_t)idx : tn - 1];
        if (bytes) buf[sz++] = (char)(out_cp & 0xFFu);
        else sz += korb_utf8_encode(out_cp, buf + sz);
    }
    RESULT r = korb_str_new(c, slots, buf, (uint32_t)sz);
    if (buf != sbuf) free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, hit ? res_enc : KORB_STR_ENC(KORB_REF_GET(self)));
    return r;
}
/* tr_s: like tr, but runs of *translated* chars that map to the same output are
 * squeezed to one.  Pre-existing runs (untranslated) are left intact. */
static RESULT korb_m_str_tr_s(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_WIDE_TR("tr_s");
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    slots[0] = KORB_SLICE_GET(a, 0);                    /* from_str (coerce via #to_str) */
    if (!KORB_STRING_P(slots[0]) && KORB_OBJECT_P(slots[0]) && korb_responds_to_coerce(c, slots + 1, slots[0], to_str)) {
        RESULT r = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");
        slots[0] = r.value;
    }
    slots[1] = KORB_SLICE_GET(a, 1);                    /* to_str (staged after from's coercion) */
    if (!KORB_STRING_P(slots[1]) && KORB_OBJECT_P(slots[1]) && korb_responds_to_coerce(c, slots + 2, slots[1], to_str)) {
        RESULT r = korb_send_impl(c, slots + 2, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], r.value, "String", "to_str");
        slots[1] = r.value;
    }
    if (UNLIKELY(!KORB_STRING_P(slots[0]) || !KORB_STRING_P(slots[1])))
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_STRING_P(slots[0]) ? slots[1] : slots[0]));
    CHECK(korb_str_tr_enc_check(c, slots + 2, KORB_REF_GET(self), slots[0], slots[1]));
    const korb_value fv = slots[0], tv = slots[1];
    const KorbString *fs = VAL2STR(fv), *ts = VAL2STR(tv);
    const bool bytes = KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)));   /* binary / Latin-1: tr works on bytes */
    { uint32_t rlo, rhi;
      if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len != 0 &&   /* tr_trans returns before it reads the sets of an empty receiver */
                   (korb_charset_bad_range_cp(korb_str_ptr(fs), fs->len, &rlo, &rhi, bytes) || korb_charset_bad_range_cp(korb_str_ptr(ts), ts->len, &rlo, &rhi, bytes))))
          return korb_raise_tr_range(c, slots, rlo, rhi); }
    bool neg = fs->len > 1 && korb_str_ptr(fs)[0] == '^';   /* a lone "^" is the literal char, not a complement */
    uint32_t fromx[1024], tox[1024];
    uint32_t fn = korb_tr_expand_cp(korb_str_ptr(fs) + (neg ? 1 : 0), fs->len - (neg ? 1u : 0u), fromx, 1024, bytes);
    uint32_t tn = korb_tr_expand_cp(korb_str_ptr(ts), ts->len, tox, 1024, bytes);
    char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
    if (!ms) { fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    const KorbString *s = VAL2STR(KORB_REF_GET(self));      /* no GC during the scan */
    bool prev_tr = false; int64_t prev_out = -1;
    for (uint32_t i = 0; i < s->len; ) {
        uint32_t cl; const uint32_t cp = korb_str_dec1(korb_str_ptr(s) + i, s->len - i, &cl, bytes);
        int idx = -1;
        for (uint32_t k = 0; k < fn; k++) if (fromx[k] == cp) { idx = (int)k; break; }
        bool match = neg ? (idx < 0) : (idx >= 0);
        if (!match) { fwrite(korb_str_ptr(s) + i, 1, cl, ms); i += cl; prev_tr = false; prev_out = -1; continue; }
        i += cl;
        if (tn == 0) { prev_tr = false; prev_out = -1; continue; }   /* delete */
        const uint32_t outc = neg ? tox[tn - 1] : tox[(uint32_t)idx < tn ? (uint32_t)idx : tn - 1];
        if (prev_tr && prev_out == (int64_t)outc) continue;          /* squeeze translated run */
        if (bytes) fputc((int)(outc & 0xFFu), ms);
        else { char enc[4]; fwrite(enc, 1, korb_utf8_encode(outc, enc), ms); }
        prev_tr = true; prev_out = (int64_t)outc;
    }
    fclose(ms);
    RESULT r = korb_str_new(c, slots, buf, (uint32_t)sz);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_STR_ENC(KORB_REF_GET(self)));
    return r;
}
/* gsub/sub with a literal String pattern + String|Hash replacement (no regex/block). */
/* Expand a String-pattern gsub/sub replacement's backrefs.  A literal-string
 * match has no capture groups, so only \0/\& (the match), \` (pre), \' (post)
 * and \\ are meaningful; \1..\9 and \+ expand to empty. */
static void korb_str_gsub_emit(FILE *ms, const char *rep, uint32_t rn, const char *src, uint32_t ms0, uint32_t me0, uint32_t sn) {
    for (uint32_t k = 0; k < rn; k++) {
        if (rep[k] == '\\' && k + 1 < rn) {
            const char nx = rep[k + 1];
            if (nx == '0' || nx == '&') { fwrite(src + ms0, 1, me0 - ms0, ms); k++; continue; }
            if (nx == '`')  { fwrite(src, 1, ms0, ms); k++; continue; }
            if (nx == '\'') { fwrite(src + me0, 1, sn - me0, ms); k++; continue; }
            if (nx == '\\') { fputc('\\', ms); k++; continue; }
            if ((nx >= '1' && nx <= '9') || nx == '+') { k++; continue; }   /* no captures → empty */
        }
        fputc(rep[k], ms);
    }
}
static RESULT korb_str_gsub_into(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool global, bool in_place, NODE *block, korb_value *def_env, korb_value *cself) {
    {   /* gsub: 1..2; sub: 2 without a block (rb_check_arity) */
        const uint32_t n = KORB_SLICE_LEN(a), lo = (global || block != NULL) ? 1 : 2;
        if (UNLIKELY(n < lo || n > 2))
            return lo == 2 ? korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 2)", n)
                           : korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", n);
    }
    if (in_place) KORB_STR_MODIFY(c, slots, self);   /* gsub!/sub! on a frozen string → FrozenError, even when nothing matches */
    korb_value pv = KORB_SLICE_GET(a, 0);
    if (KORB_REGEXP_P(pv)) {                            /* regex pattern → astrogre engine (builtins/regexp.c) */
        CHECK(korb_re_check_subject(c, slots, KORB_REF_GET(self)));   /* a regexp search over a broken subject raises (a String pattern doesn't) */
        pv = KORB_SLICE_GET(a, 0);
        NODE *const eff_block = (KORB_SLICE_LEN(a) >= 2) ? NULL : block;   /* a replacement arg wins over a block */
        return korb_re_str_gsub(c, slots, self, a, pv, global, in_place, eff_block, def_env, cself);
    }
    if (UNLIKELY(!KORB_STRING_P(pv))) {                /* coerce a non-String/Regexp pattern via #to_str */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(pv) && korb_responds_to_coerce_p(c, slots, &pv, to_str)) {
            slots[0] = pv;                             /* recv for the #to_str dispatch (self stays the caller's rooted korb_ref) */
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (sr.value == KORB_NIL) return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, slots[0]));   /* CRuby: nil from #to_str means "not a pattern" */
            if (!KORB_STRING_P(sr.value)) return korb_raise_conv_mismatch(c, slots + 1, slots[0], sr.value, "String", "to_str");
            pv = sr.value;                             /* the coerced String pattern; downstream roots it like the literal-String path */
        } else return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, pv));
    }
    if (UNLIKELY(!korb_str_enc_valid(c->vm, VAL2STR(pv), KORB_STR_ENC(pv)))) {   /* get_pat_quoted: a broken String pattern is a RegexpError */
        char ebuf[160]; size_t o = 0;
        const KorbString *const ps = VAL2STR(pv);
        const bool ac = korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(pv));
        for (uint32_t i = 0; i < ps->len && o + 5 < sizeof ebuf; i++) {
            const unsigned char ch = (unsigned char)korb_str_ptr(ps)[i];
            if (ac && ch >= 0x20 && ch < 0x7f) ebuf[o++] = (char)ch;
            else o += (size_t)snprintf(ebuf + o, sizeof ebuf - o, "\\x%02X", ch);
        }
        ebuf[o] = '\0';
        return korb_raise(c, slots, KORB_E_REGEXP, 0, "invalid multibyte character: /%s/", ebuf);
    }
    if (UNLIKELY(VAL2STR(pv)->len == 0 && KORB_STR_ENC(pv) != KORB_STR_ENC(KORB_REF_GET(self)) &&
                 korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_REF_GET(self))))) {   /* an empty pattern is compatible with any receiver */
        RESULT er = korb_str_new(c, slots, "", 0);
        if (UNLIKELY(er.state != KORB_NORMAL)) return er;
        KORB_STR_ENC_SET(er.value, KORB_STR_ENC(KORB_REF_GET(self)));
        pv = er.value;
        KORB_REF_SET(KORB_SLICE_REF(a, 0), pv);
    } else if (UNLIKELY(VAL2STR(pv)->len == 0 && !korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_REF_GET(self))))) {
        return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_ENC_UTF8);   /* the quoted empty pattern is UTF-8 */
    }
    if (UNLIKELY(KORB_STR_ENC(pv) != KORB_STR_ENC(KORB_REF_GET(self)))) {   /* rb_enc_check(str, pat): cold, only when the encodings differ */
        uint32_t ne;
        if (!korb_str_enc_combine(c->vm, KORB_REF_GET(self), pv, &ne)) return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(pv));
    }
    /* String pattern → route through the engine as an escaped literal Regexp so
     * $~ / MatchData / block-$~ behave exactly as CRuby.  Falls back to the byte
     * path below when the regex engine can't be loaded, or when the subject is in
     * a non-ASCII-compatible encoding the byte-oriented matcher cannot read. */
    bool wide_be;
    if (korb_re_load(c->vm).fn != NULL && (korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_REF_GET(self))) ||
                                           (KORB_STR_ENC(pv) == KORB_STR_ENC(KORB_REF_GET(self)) &&
                                            (KORB_SLICE_LEN(a) < 2 || !KORB_STRING_P(KORB_SLICE_GET(a, 1)) ||
                                             KORB_STR_ENC(KORB_SLICE_GET(a, 1)) == KORB_STR_ENC(KORB_REF_GET(self))) &&   /* an ASCII UTF-8 replacement stays on the byte path (its \0 expands to the wide match) */
                                            korb_enc_fixed_unit(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), &wide_be) != 0))) {   /* UTF-16/32 pattern in the receiver's own encoding: the engine reads code units */
        korb_value litre; RESULT cr = korb_re_literal_regexp(c, slots, pv, &litre);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        NODE *const eff_block = (KORB_SLICE_LEN(a) >= 2) ? NULL : block;   /* a replacement arg wins over a block */
        return korb_re_str_gsub(c, slots, self, a, litre, global, in_place, eff_block, def_env, cself);
    }
    if (block != NULL && KORB_SLICE_LEN(a) < 2) {    /* gsub(pat) { |match| ... } — block yields (a replacement arg wins over a block) */
        const KorbString *ps = VAL2STR(pv);
        const uint32_t pn = ps->len; char *const pat = malloc(pn ? pn : 1); memcpy(pat, korb_str_ptr(ps), pn);
        const KorbString *s0 = VAL2STR(KORB_REF_GET(self));
        const uint32_t sn = s0->len; char *const src = malloc(sn ? sn : 1); memcpy(src, korb_str_ptr(s0), sn);  /* stable across block GC */
        char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
        uint32_t i = 0; bool replaced = false;
        while (i < sn || (pn == 0 && i == sn && (global || !replaced))) {
            /* pn==0 (empty pattern) matches at every position, incl. the end. */
            const bool hit = pn == 0 ? (global || !replaced)
                                     : (i + pn <= sn && memcmp(src + i, pat, pn) == 0 && (global || !replaced));
            if (hit) {
                RESULT mr = korb_str_new(c, slots, src + i, pn);   /* the match (src/pat/ms libc-stable) */
                if (UNLIKELY(mr.state != KORB_NORMAL)) { free(pat); free(src); fclose(ms); free(buf); return mr; }
                slots[0] = mr.value;
                RESULT yr = korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself);
                if (UNLIKELY(yr.state != KORB_NORMAL)) { free(pat); free(src); fclose(ms); free(buf); return yr; }
                slots[0] = yr.value;
                if (KORB_STRING_P(slots[0])) { const KorbString *r = VAL2STR(slots[0]); fwrite(korb_str_ptr(r), 1, r->len, ms); }
                else korb_fprint_to_s(c, ms, slots[0]);
                replaced = true;
                if (pn == 0) { if (i < sn) fputc(src[i], ms); i++; }   /* empty match: still advance one char */
                else i += pn;
            } else { if (i < sn) fputc(src[i], ms);
                     i++; }
        }
        free(pat); free(src); fclose(ms);
        RESULT nr = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
        free(buf);
        if (LIKELY(nr.state == KORB_NORMAL)) KORB_STR_ENC_SET(nr.value, KORB_STR_ENC(KORB_REF_GET(self)));
        if (!in_place) return nr;
        if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
        slots[0] = nr.value;
        const KorbString *res = VAL2STR(slots[0]); const uint32_t w = res->len;
        KorbString *s2 = korb_str_ensure(c, slots + 1, self, w); res = VAL2STR(slots[0]);
        memcpy(korb_str_ptr_w(s2), korb_str_ptr(res), w); korb_str_set_len(s2, w); korb_str_ptr_w(s2)[w] = '\0';
        return RESULT_OK(replaced ? KORB_REF_GET(self) : KORB_NIL);
    }
    if (UNLIKELY(KORB_SLICE_LEN(a) < 2))
        return korb_raise(c, slots, KORB_E_NOTIMPL, 0, "String#gsub/sub without a replacement (Enumerator) is not supported");
    korb_value rv = KORB_SLICE_GET(a, 1);
    if (UNLIKELY(!KORB_STRING_P(rv) && !KORB_HASH_P(rv))) {   /* CRuby asks the replacement for #to_str */
        slots[0] = pv;                                 /* park the pattern: the probe below runs Ruby */
        RESULT cr = KORB_OBJECT_P(rv) ? korb_coerce_to_hash_x(c, slots + 1, &rv, true) : RESULT_OK(KORB_FALSE);   /* rb_check_hash_type first */
        if (LIKELY(cr.state == KORB_NORMAL) && cr.value != KORB_TRUE) cr = korb_coerce_to_str(c, slots + 1, &rv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        pv = slots[0];                                 /* re-read (the dispatch may have moved it) */
        if (UNLIKELY(cr.value != KORB_TRUE))
            return korb_raise(c, slots + 1, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, rv));
    }
    /* snapshot pattern + replacement bytes into stable C buffers (survive grows) */
    const KorbString *ps = VAL2STR(pv);
    uint32_t pn = ps->len; char *pat = malloc(pn ? pn : 1); memcpy(pat, korb_str_ptr(ps), pn);
    char *rep; uint32_t rn; bool rep_backref = false;
    if (KORB_STRING_P(rv)) {
        const KorbString *rs = VAL2STR(rv);
        rn = rs->len; rep = malloc(rn ? rn : 1); memcpy(rep, korb_str_ptr(rs), rn);
        rep_backref = memchr(rep, '\\', rn) != NULL;  /* expand \0/\&/\`/\'/\\ per match (CRuby does this for String patterns too) */
    } else if (KORB_HASH_P(rv)) {                     /* hash: matched substring → hash[match].to_s ("" if absent) */
        int32_t idx = korb_hash_find(VAL2HASH(rv), pv);   /* literal pattern → key is the whole match */
        if (idx < 0) { rn = 0; rep = malloc(1); }
        else {
            korb_value val = korb_hash_pairs(VAL2HASH(rv))[2 * idx + 1];
            char *b = NULL; size_t z = 0; FILE *m = open_memstream(&b, &z);
            if (m) { korb_fprint_to_s(c, m, val); fclose(m); }
            rn = (uint32_t)z; rep = malloc(rn ? rn : 1); if (rn) memcpy(rep, b, rn); free(b);
        }
    } else {
        free(pat);
        return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, rv));
    }
    /* build result into a C buffer (no GC during the scan) */
    char *buf = NULL; size_t sz = 0; FILE *ms = open_memstream(&buf, &sz);
    if (!ms) { free(pat); free(rep); fprintf(stderr, "koruby: open_memstream failed\n"); abort(); }
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t i = 0, sn = s->len; bool replaced = false;
    while (i < sn || (pn == 0 && i == sn && (global || !replaced))) {
        const bool hit = pn == 0 ? (global || !replaced)
                                 : (i + pn <= sn && memcmp(korb_str_ptr(s) + i, pat, pn) == 0 && (global || !replaced));
        if (hit) {
            if (rep_backref) korb_str_gsub_emit(ms, rep, rn, korb_str_ptr(s), i, i + pn, sn);
            else fwrite(rep, 1, rn, ms);
            replaced = true;
            if (pn == 0) { if (i < sn) fputc(korb_str_ptr(s)[i], ms); i++; }   /* empty match: emit the replacement then advance a char */
            else i += pn;
        } else {
            if (i < sn) fputc(korb_str_ptr(s)[i], ms);
            i++;
        }
    }
    fclose(ms); free(pat); free(rep);
    RESULT nr = korb_str_new(c, slots, buf ? buf : "", (uint32_t)sz);
    free(buf);
    if (LIKELY(nr.state == KORB_NORMAL)) KORB_STR_ENC_SET(nr.value, KORB_STR_ENC(KORB_REF_GET(self)));
    if (!in_place) return nr;
    if (UNLIKELY(nr.state != KORB_NORMAL)) return nr;
    slots[0] = nr.value;
    const KorbString *res = VAL2STR(slots[0]);
    uint32_t w = res->len;
    KorbString *s2 = korb_str_ensure(c, slots + 1, self, w);
    res = VAL2STR(slots[0]);
    memcpy(korb_str_ptr_w(s2), korb_str_ptr(res), w);
    korb_str_set_len(s2, w); korb_str_ptr_w(s2)[w] = '\0';
    return RESULT_OK(replaced ? KORB_REF_GET(self) : KORB_NIL);
}
static RESULT korb_m_str_gsub(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)   { return korb_str_gsub_into(c, slots, self, a, true, false, block, def_env, cself); }
static RESULT korb_m_str_sub(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)    { return korb_str_gsub_into(c, slots, self, a, false, false, block, def_env, cself); }
static RESULT korb_m_str_gsub_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) { return korb_str_gsub_into(c, slots, self, a, true, true, block, def_env, cself); }
static RESULT korb_m_str_sub_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself)  { return korb_str_gsub_into(c, slots, self, a, false, true, block, def_env, cself); }
static RESULT korb_m_str_ascii_only(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;(void)a;
    /* a non-ASCII-compatible encoding is never ASCII-only, whatever the bytes */
    if (!korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(KORB_REF_GET(self)))) return RESULT_OK(KORB_FALSE);
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    uint32_t i = 0;
    for (; i + 8 <= s->len; i += 8) {   /* a word at a time, as korb_str_ascii_only_p */
        uint64_t w; memcpy(&w, p + i, 8);
        if (w & 0x8080808080808080ull) return RESULT_OK(KORB_FALSE);
    }
    for (; i < s->len; i++)
        if (p[i] >= 0x80) return RESULT_OK(KORB_FALSE);
    return RESULT_OK(KORB_TRUE);
}
/* partition/rpartition with a Regexp separator: first (or last) match wins;
 * sets $~ like Regexp#match. */
static RESULT korb_str_partition_re(CTX *c, korb_value *slots, korb_ref self, korb_value re, bool reverse) {
    slots[0] = re;                                     /* root the regexp */
    KORB_RE_MATCH(m); KORB_RE_MATCH(last); last.matched = 0;
    size_t start = 0;
    CHECK(korb_re_check_subject(c, slots + 1, KORB_REF_GET(self)));
    for (;;) {
        RESULT rr = korb_re_run(c, slots + 1, slots[0], KORB_REF_GET(self), start, &m);
        if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
        if (rr.value != KORB_TRUE || !m.matched) break;
        korb_re_match_copy(&last, &m); last.matched = 1;
        if (!reverse) break;
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));   /* one char on: later overlapping matches must win */
        start = (size_t)m.starts[0] + ((size_t)m.starts[0] < s->len
              ? korb_str_char_bytes(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), (const unsigned char *)korb_str_ptr(s), (uint32_t)m.starts[0], s->len) : 1);
        if (start > s->len) break;
    }
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 3));
    korb_ref dst = KORB_REF_AT(&slots[1]);
    if (!last.matched) {                               /* [self,"",""] / ["","",self] (fresh copies) */
        korb_re_set_lastmatch(c, KORB_NIL);
        slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, VAL2STR(KORB_REF_GET(self))->len));
        slots[3] = UNWRAP(korb_str_new(c, slots + 3, "", 0));
        CHECK(korb_ary_push_val(c, slots + 4, dst, reverse ? slots[3] : slots[2]));
        CHECK(korb_ary_push_val(c, slots + 4, dst, slots[3]));
        CHECK(korb_ary_push_val(c, slots + 4, dst, reverse ? slots[2] : slots[3]));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    {   /* $~ */
        RESULT mr = korb_re_build_md(c, slots + 2, KORB_REF_GET(self), slots[0], &last);
        if (UNLIKELY(mr.state != KORB_NORMAL)) return mr;
        korb_re_set_lastmatch(c, mr.value);
    }
    const uint32_t b = (uint32_t)last.starts[0], e = (uint32_t)last.ends[0];
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, b));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, b, e - b));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, e, VAL2STR(KORB_REF_GET(self))->len - e));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    return RESULT_OK(KORB_REF_GET(dst));
}
/* rpartition(sep) → [before, sep, after] split at the LAST occurrence of sep. */
/* partition / rpartition with no match: [self, "", ""] / ["", "", self] */
static RESULT korb_str_partition_miss(CTX *c, korb_value *slots, korb_ref self, const bool rev) {
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 3));
    const korb_ref dst = KORB_REF_AT(&slots[1]);
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, 0));   /* "" in self's encoding */
    slots[3] = UNWRAP(korb_str_slice_new(c, slots + 3, self, 0, VAL2STR(KORB_REF_GET(self))->len));
    CHECK(korb_ary_push_val(c, slots + 4, dst, rev ? slots[2] : slots[3]));
    CHECK(korb_ary_push_val(c, slots + 4, dst, slots[2]));
    CHECK(korb_ary_push_val(c, slots + 4, dst, rev ? slots[3] : slots[2]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_str_rpartition(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0)))
        return korb_str_partition_re(c, slots, self, KORB_SLICE_GET(a, 0), true);
    korb_value sv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(sv))) {                /* coerce a non-String separator via #to_str */
        slots[0] = sv;
        if (KORB_OBJECT_P(sv) && korb_responds_to_coerce_p(c, slots, &sv, korb_intern_lit(c->vm, "to_str", 6))) {
            RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (UNLIKELY(!KORB_STRING_P(r.value) && r.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");
            sv = r.value;
        }
        if (UNLIKELY(!KORB_STRING_P(sv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, slots[0]));
    }
    slots[0] = sv;                                     /* the (possibly coerced) separator, kept for the result */
    { uint32_t ce;
      if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sv, &ce)))
          return korb_raise_enc_compat(c, slots + 1, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sv)); }
    if (UNLIKELY(!korb_str_ascii_only_p(c->vm, slots[0])) && korb_str_broken_sep_p(c, slots + 1, slots[0]))   /* never matches (rb_str_rindex) */
        return korb_str_partition_miss(c, slots, self, true);
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *sep = VAL2STR(slots[0]);
    int32_t at = -1;
    if (sep->len == 0) at = (int32_t)s->len;
    else for (int32_t i = (int32_t)s->len - (int32_t)sep->len; i >= 0; i--)
        if (memcmp(korb_str_ptr(s) + i, korb_str_ptr(sep), sep->len) == 0 &&
            LIKELY(korb_str_char_head_p(c->vm, KORB_REF_GET(self), (uint32_t)i))) { at = i; break; }   /* not inside a character */
    uint32_t pre_e, post_s;
    if (at < 0) { pre_e = 0; post_s = 0; }            /* not found → ["","",self] */
    else { pre_e = (uint32_t)at; post_s = (uint32_t)at + sep->len; }
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 3));
    korb_ref dst = KORB_REF_AT(&slots[1]);
    if (at < 0) {
        slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, 0));   /* "" in self's encoding */
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, VAL2STR(KORB_REF_GET(self))->len));   /* fresh copy, plain String */
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, pre_e));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));   /* the (coerced) separator */
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, post_s, VAL2STR(KORB_REF_GET(self))->len - post_s));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_str_partition(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0)))
        return korb_str_partition_re(c, slots, self, KORB_SLICE_GET(a, 0), false);
    korb_value sv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(sv))) {                /* coerce a non-String separator via #to_str */
        slots[0] = sv;
        if (KORB_OBJECT_P(sv) && korb_responds_to_coerce_p(c, slots, &sv, korb_intern_lit(c->vm, "to_str", 6))) {
            RESULT r = korb_send_impl(c, slots + 1, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (UNLIKELY(!KORB_STRING_P(r.value) && r.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");
            sv = r.value;
        }
        if (UNLIKELY(!KORB_STRING_P(sv))) return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, slots[0]));
    }
    slots[0] = sv;                                     /* the (possibly coerced) separator, kept for the result */
    int32_t at;
    CHECK(korb_str_index_str(c, slots + 1, self, sv, &at));   /* encodings checked, a hit inside a character skipped */
    uint32_t post_s = (at < 0) ? 0 : (uint32_t)at + VAL2STR(slots[0])->len;
    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 3));
    korb_ref dst = KORB_REF_AT(&slots[1]);
    if (at < 0) {                                     /* not found → [self-copy,"",""] */
        slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, VAL2STR(KORB_REF_GET(self))->len));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, 0));   /* "" in self's encoding */
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, (uint32_t)at));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[0]));   /* the (coerced) separator */
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, post_s, VAL2STR(KORB_REF_GET(self))->len - post_s));
    CHECK(korb_ary_push_val(c, slots + 3, dst, slots[2]));
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_str_to_f(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    CHECK(korb_str_need_ascii_compat(c, slots, KORB_REF_GET(self)));
    const KorbString *const s = VAL2STR(KORB_REF_GET(self));
    const char *const d = korb_str_ptr(s);
    const uint32_t len = s->len;
    char buf[320]; uint32_t j = 0, i = 0;
    #define KORB_DIG(ch) ((ch) >= '0' && (ch) <= '9')
    #define KORB_PUT(ch) do { if (j < sizeof(buf) - 1) buf[j++] = (ch); } while (0)
    while (i < len && korb_is_ws((unsigned char)d[i])) i++;
    if (i < len && (d[i] == '+' || d[i] == '-')) { KORB_PUT(d[i]); i++; }
    bool any_digit = false;
    while (i < len) {                                 /* integer part (underscore only between digits) */
        if (KORB_DIG(d[i])) { KORB_PUT(d[i]); i++; any_digit = true; }
        else if (d[i] == '_' && any_digit && i + 1 < len && KORB_DIG(d[i + 1])) i++;
        else break;
    }
    if (i < len && d[i] == '.' && i + 1 < len &&
        (KORB_DIG(d[i + 1]) || (any_digit && (d[i + 1] == 'e' || d[i + 1] == 'E')))) {   /* fractional, or "1.e-2" */
        KORB_PUT('.'); i++;
        while (i < len) {
            if (KORB_DIG(d[i])) { KORB_PUT(d[i]); i++; any_digit = true; }
            else if (d[i] == '_' && i + 1 < len && KORB_DIG(d[i + 1]) && KORB_DIG(d[i - 1])) i++;
            else break;
        }
    }
    if (any_digit && i < len && (d[i] == 'e' || d[i] == 'E')) {          /* exponent (drop if no digits follow) */
        const uint32_t save_j = j;
        KORB_PUT(d[i]); i++;
        if (i < len && (d[i] == '+' || d[i] == '-')) { KORB_PUT(d[i]); i++; }
        bool exp_digit = false;
        while (i < len) {
            if (KORB_DIG(d[i])) { KORB_PUT(d[i]); i++; exp_digit = true; }
            else if (d[i] == '_' && exp_digit && i + 1 < len && KORB_DIG(d[i + 1])) i++;
            else break;
        }
        if (!exp_digit) j = save_j;                   /* "1e" with no exponent → strip the 'e' */
    }
    buf[j] = '\0';
    #undef KORB_DIG
    #undef KORB_PUT
    return korb_float_new(c, slots, any_digit ? strtod(buf, NULL) : 0.0);
}
static RESULT korb_m_str_count(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) == 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given 0, expected 1+)");
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments");
    KORB_STR_WIDE_TR("count");
    CHECK(korb_str_sets_prepare(c, slots, self, a));   /* #to_str, encoding compatibility, ranges */
    if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len != 0 && korb_str_tr_invalid(c, KORB_REF_GET(self))))   /* CRuby's codepoint loop */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, KORB_STR_ENC(KORB_REF_GET(self))));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    korb_sword_t cnt = 0;
    const bool bytes = KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)));
    for (uint32_t i = 0; i < s->len; ) {                  /* iterate by character */
        uint32_t cl; const uint32_t cp = korb_str_dec1(korb_str_ptr(s) + i, s->len - i, &cl, bytes);
        if (korb_str_sets_match_cp(a, cp, bytes)) cnt++;
        i += cl ? cl : 1;
    }
    return RESULT_OK(LONG2FIX(cnt));
}
static RESULT korb_m_str_sum(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);
    int bits = 16;
    if (KORB_SLICE_LEN(a) >= 1) CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 0), &bits));   /* NUM2INT */
    const KorbString *s = VAL2STR(KORB_REF_GET(self));        /* re-read: the coercion may have moved self */
    korb_sword_t sum = 0;
    for (uint32_t i = 0; i < s->len; i++) sum += (unsigned char)korb_str_ptr(s)[i];
    if (bits > 0 && bits < 64) sum &= ((korb_sword_t)1 << bits) - 1;
    return RESULT_OK(LONG2FIX(sum));
}
/* squeeze: collapse runs of identical chars (only those in the sets, if given). */
static RESULT korb_str_squeeze_into(CTX *c, korb_value *slots, korb_ref self, korb_slice a, bool in_place) {
    /* CRuby's rb_str_squeeze_bang: the sets (#to_str, encoding compatibility), then the frozen check, then an empty
     * receiver gives nil ("".squeeze(1) is a TypeError) */
    CHECK(korb_str_sets_prepare(c, slots, self, a));   /* #to_str, encoding compatibility, ranges */
    if (in_place) KORB_STR_MODIFY(c, slots, self);
    if (VAL2STR(KORB_REF_GET(self))->len == 0)
        return in_place ? RESULT_OK(KORB_NIL) : korb_str_slice_new(c, slots, self, 0, 0);
    if (UNLIKELY(korb_str_case_invalid(c, KORB_REF_GET(self))))   /* CRuby's codepoint loop */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, KORB_STR_ENC(KORB_REF_GET(self))));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    uint32_t n = s->len;
    bool has_set = KORB_SLICE_LEN(a) > 0;
    /* build squeezed bytes into the dst string */
    KorbString *r = korb_str_alloc(c, slots, n);          /* capacity n (worst case) */
    s = VAL2STR(KORB_REF_GET(self));                      /* re-read after alloc */
    uint32_t w = 0; int64_t prev = -1;
    const bool bytes = KORB_ENC_SB(c->vm, KORB_STR_ENC(KORB_REF_GET(self)));
    for (uint32_t i = 0; i < n; ) {                        /* iterate by character */
        uint32_t cl; const uint32_t cp = korb_str_dec1(korb_str_ptr(s) + i, n - i, &cl, bytes);
        if (cl == 0) cl = 1;
        bool squeezable = !has_set || korb_str_sets_match_cp(a, cp, bytes);
        if (!(squeezable && (int64_t)cp == prev)) { memcpy(korb_str_ptr_w(r) + w, korb_str_ptr(s) + i, cl); w += cl; }
        prev = squeezable ? (int64_t)cp : -1;
        i += cl;
    }
    korb_str_set_len(r, w); korb_str_ptr_w(r)[w] = '\0';
    if (!in_place) { KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(KORB_REF_GET(self))); return RESULT_OK((korb_value)r); }
    /* copy back into self */
    slots[0] = (korb_value)r;
    bool changed = (w != n);
    KorbString *s2 = korb_str_ensure(c, slots + 1, self, w);
    r = VAL2STR(slots[0]);
    memcpy(korb_str_ptr_w(s2), korb_str_ptr(r), w);
    korb_str_set_len(s2, w); korb_str_ptr_w(s2)[w] = '\0';
    return RESULT_OK(changed ? KORB_REF_GET(self) : KORB_NIL);
}
static RESULT korb_m_str_squeeze(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { KORB_STR_WIDE_TR("squeeze"); return korb_str_squeeze_into(c, slots, self, a, false); }
static RESULT korb_m_str_squeeze_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { KORB_STR_WIDE_TR("squeeze!"); return korb_str_squeeze_into(c, slots, self, a, true); }
/* append_as_bytes(*objs): append each Integer as a byte (low 8 bits) / String bytes. */
static RESULT korb_m_str_append_as_bytes(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_CHECK_FROZEN(c, slots, KORB_REF_GET(self));
    for (uint32_t j = 0; j < KORB_SLICE_LEN(a); j++) {
        korb_value o = KORB_SLICE_GET(a, j);
        if (FIXNUM_P(o)) {
            char b = (char)(FIX2LONG(o) & 0xFF);
            CHECK(korb_str_cat(c, slots, self, &b, 1));
        } else if (KORB_BIGNUM_P(o)) {                   /* a Bignum contributes its least significant byte too */
            korb_mp_t z; korb_to_mpz(o, z);
            const korb_mp_ui_t lo = korb_mp_get_ui(z);
            const bool neg = korb_mp_sgn(z) < 0;
            korb_mp_clear(z);
            char b = (char)((neg ? (unsigned long)(-(long)(lo & 0xFF)) : lo) & 0xFF);
            CHECK(korb_str_cat(c, slots, self, &b, 1));
        } else if (KORB_STRING_P(o)) {
            CHECK(korb_str_append_str(c, slots, self, KORB_SLICE_REF(a, j)));
        } else {
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected String or Integer)", korb_coerce_name(c, o));
        }
    }
    return RESULT_OK(KORB_REF_GET(self));
}

static RESULT korb_m_str_include(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value sv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(sv))) {                  /* coerce the needle via #to_str */
        RESULT cr = korb_coerce_to_str(c, slots, &sv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    { uint32_t ce;
      if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sv, &ce)))
          return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sv)); }
    const KorbString *s = VAL2STR(KORB_REF_GET(self)), *n = VAL2STR(sv);
    if (UNLIKELY(!korb_str_ascii_only_p(c->vm, sv)) && korb_str_broken_sep_p(c, slots, sv)) return RESULT_OK(KORB_FALSE);   /* a broken needle never matches (CRuby) */
    s = VAL2STR(KORB_REF_GET(self)); n = VAL2STR(sv);
    uint32_t boff = 0;
    int32_t b = korb_byte_find(korb_str_ptr(s), s->len, korb_str_ptr(n), n->len);
    while (b >= 0 && UNLIKELY(!korb_str_char_head_p(c->vm, KORB_REF_GET(self), boff + (uint32_t)b))) {   /* a hit inside a character is no hit */
        boff += (uint32_t)b + 1;
        b = korb_byte_find(korb_str_ptr(s) + boff, s->len - boff, korb_str_ptr(n), n->len);
    }
    return RESULT_OK(b >= 0 ? KORB_TRUE : KORB_FALSE);
}

static RESULT korb_m_str_start_with(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        korb_value pv = KORB_SLICE_GET(a, i);
        if (KORB_REGEXP_P(pv)) {                          /* Regexp prefix: matches iff it anchors at byte 0 */
            KORB_RE_MATCH(m);
            slots[1] = pv;
            CHECK(korb_re_check_subject(c, slots + 2, KORB_REF_GET(self)));
            RESULT rr = korb_re_run(c, slots + 2, slots[1], KORB_REF_GET(self), 0, &m);
            if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
            if (rr.value == KORB_TRUE && m.matched && m.starts[0] == 0) {
                slots[0] = KORB_REF_GET(self);
                korb_value md = UNWRAP(korb_re_build_md(c, slots + 2, slots[0], slots[1], &m));
                korb_re_set_lastmatch(c, md);            /* start_with? sets $~ on a true match */
                return RESULT_OK(KORB_TRUE);
            }
            korb_re_set_lastmatch(c, KORB_NIL);          /* a Regexp prefix that did not anchor clears $~ */
            continue;                                    /* try the next arg */
        }
        if (UNLIKELY(!KORB_STRING_P(pv))) {              /* coerce a prefix via #to_str */
            RESULT cr = korb_coerce_to_str(c, slots, &pv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, i)));
        }
        { uint32_t ce;
          if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), pv, &ce)))
              return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(pv)); }
        const KorbString *s = VAL2STR(KORB_REF_GET(self));   /* re-read after possible dispatch */
        const KorbString *p = VAL2STR(pv);
        /* the prefix must end on a character boundary of self (CRuby) */
        if (p->len <= s->len && korb_str_char_head_p(c->vm, KORB_REF_GET(self), p->len) &&
            memcmp(korb_str_ptr(s), korb_str_ptr(p), p->len) == 0) return RESULT_OK(KORB_TRUE);
    }
    return RESULT_OK(KORB_FALSE);
}

static RESULT korb_m_str_end_with(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    for (uint32_t i = 0; i < KORB_SLICE_LEN(a); i++) {
        korb_value pv = KORB_SLICE_GET(a, i);
        if (UNLIKELY(!KORB_STRING_P(pv))) {              /* coerce a suffix via #to_str */
            RESULT cr = korb_coerce_to_str(c, slots, &pv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (cr.value != KORB_TRUE) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, i)));
        }
        { uint32_t ce;
          if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), pv, &ce)))
              return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(pv)); }
        const KorbString *s = VAL2STR(KORB_REF_GET(self));   /* re-read after possible dispatch */
        const KorbString *p = VAL2STR(pv);
        /* the suffix must start on a character boundary of self (CRuby) */
        if (p->len <= s->len && korb_str_char_head_p(c->vm, KORB_REF_GET(self), s->len - p->len) &&
            memcmp(korb_str_ptr(s) + s->len - p->len, korb_str_ptr(p), p->len) == 0) return RESULT_OK(KORB_TRUE);
    }
    return RESULT_OK(KORB_FALSE);
}

/* char index <-> byte offset, honouring the encoding.  A single-byte encoding
 * (BINARY / US-ASCII / …) indexes by BYTE, so the UTF-8 walk would mis-count
 * every 0x80+ byte — String#index on binary data came back short by the number
 * of continuation-looking bytes before the hit (rubyzip's central directory). */
static uint32_t korb_str_bchars(CTX *c, korb_value v, uint32_t boff) {
    const uint32_t cr = korb_str_cr_scan(c->vm, v);
    if (cr == KORB_STR_CR_7BIT) return boff;
    if (cr == KORB_STR_CR_VALID && KORB_STR_ENC(v) == KORB_ENC_UTF8) return korb_utf8_count_valid((const unsigned char *)korb_str_ptr(VAL2STR(v)), boff);
    return korb_enc_charcount(c->vm, KORB_STR_ENC(v), korb_str_ptr(VAL2STR(v)), boff);
}
static uint32_t korb_str_cbyte(CTX *c, korb_value v, korb_sword_t cidx) {
    const KorbString *const s = VAL2STR(v);
    if (cidx < 0) return 0;
    if (cidx >= (korb_sword_t)s->len) return s->len;   /* a char index never exceeds the byte count */
    (void)korb_str_cr_scan(c->vm, v);
    return korb_str_step_cr(c->vm, s, KORB_STR_ENC(v), 0, (uint32_t)cidx);
}

static RESULT korb_m_str_index(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    uint32_t boff = 0;
    if (KORB_REGEXP_P(KORB_SLICE_GET(a, 0))) {       /* index(regexp[, start]) → char index of the match (builtins/regexp.c) */
        long startc = 0;
        if (KORB_SLICE_LEN(a) >= 2) {
            korb_value ov = KORB_SLICE_GET(a, 1);
            korb_sword_t st = 0;
            if (!korb_to_index(ov, &st)) {             /* #to_int coercion; else TypeError */
                RESULT cr = korb_coerce_to_int(c, slots, &ov);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (!korb_to_index(ov, &st))
                    return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
            }
            startc = (long)st;
        }
        return korb_re_str_index(c, slots, self, KORB_SLICE_GET(a, 0), startc, false);
    }
    if (KORB_SLICE_LEN(a) >= 2) {                    /* index(substr, start): range-check start first */
        korb_sword_t start;
        if (UNLIKELY(!korb_to_index(KORB_SLICE_GET(a, 1), &start))) {   /* coerce start via #to_int */
            korb_value sv = KORB_SLICE_GET(a, 1);
            RESULT cr = korb_coerce_to_int(c, slots, &sv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(sv, &start)) return korb_raise_no_int(c, slots, KORB_SLICE_GET(a, 1));
        }
        const uint32_t ncp = korb_str_bchars(c, KORB_REF_GET(self), VAL2STR(KORB_REF_GET(self))->len);
        if (start < 0) start += ncp;
        if (start < 0 || start > (korb_sword_t)ncp) return RESULT_OK(KORB_NIL);   /* out of range → nil (needle not coerced) */
        boff = korb_str_cbyte(c, KORB_REF_GET(self), start);
    }
    korb_value sv = KORB_SLICE_GET(a, 0);
    if (UNLIKELY(!KORB_STRING_P(sv))) {               /* coerce via #to_str, else TypeError (never #to_int) */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (!korb_responds_to_coerce_p(c, slots, &sv, to_str))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, sv));
        slots[0] = sv;
        RESULT cr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (UNLIKELY(!KORB_STRING_P(cr.value))) return korb_raise_conv_mismatch(c, slots + 1, slots[0], cr.value, "String", "to_str");
        sv = cr.value;
    }
    { uint32_t ce;                                    /* incompatible encodings: CompatibilityError, not a miss */
      if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sv, &ce)))
          return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sv)); }
    slots[0] = sv;
    if (UNLIKELY(!korb_str_ascii_only_p(c->vm, sv)) && korb_str_broken_sep_p(c, slots + 1, sv)) return RESULT_OK(KORB_NIL);   /* a broken needle (CRuby) */
    sv = slots[0];
    const KorbString *const s = VAL2STR(KORB_REF_GET(self)), *n = VAL2STR(sv);   /* re-read s after coercion's GC */
    int32_t b = korb_byte_find(korb_str_ptr(s) + boff, s->len - boff, korb_str_ptr(n), n->len);
    while (b >= 0 && UNLIKELY(!korb_str_char_head_p(c->vm, KORB_REF_GET(self), boff + (uint32_t)b))) {   /* a hit inside a character is no hit (UTF-16 "\0>" …) */
        boff += (uint32_t)b + 1;
        b = korb_byte_find(korb_str_ptr(s) + boff, s->len - boff, korb_str_ptr(n), n->len);
    }
    if (b < 0) return RESULT_OK(KORB_NIL);
    return RESULT_OK(LONG2FIX(korb_str_bchars(c, KORB_REF_GET(self), boff + (uint32_t)b)));   /* char index */
}

static RESULT korb_m_str_to_i(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 1);   /* rb_str_to_i: arity before the radix */
    CHECK(korb_str_need_ascii_compat(c, slots, KORB_REF_GET(self)));
    int base = 10;
    bool have_base = false;
    if (KORB_SLICE_LEN(a) >= 1) {                    /* to_i(base): base 0 = auto-detect prefix */
        CHECK(korb_num2int(c, slots, KORB_SLICE_GET(a, 0), &base));   /* NUM2INT: #to_int, then the int range */
        have_base = true;
    }
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    const char *const d = korb_str_ptr(s); uint32_t i = 0, end = s->len;
    while (i < end && korb_is_ws((unsigned char)d[i])) i++;
    korb_sword_t sign = 1;
    if (i < end && (d[i] == '+' || d[i] == '-')) { if (d[i] == '-') sign = -1; i++; }
    /* Radix is validated for a truly-EMPTY string or when there's content to
     * parse; a non-empty whitespace/sign-only string returns 0 without checking
     * (CRuby quirk: ""..to_i(1) raises, but "  ".to_i(1) → 0). */
    if (UNLIKELY(have_base && (base < 0 || (base != 0 && (base < 2 || base > 36) && (end == 0 || i < end)))))   /* a negative radix is always invalid (rb_str_to_i) */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid radix %d", base);
    if (i >= end) return RESULT_OK(LONG2FIX(0));      /* blank / sign-only (non-empty) → 0 */
    if (i + 1 < end && d[i] == '0') {                /* base prefix */
        const char p = d[i + 1] | 0x20;
        const int pb = p == 'x' ? 16 : p == 'b' ? 2 : p == 'o' ? 8 : p == 'd' ? 10 : 0;
        if (pb && (base == 0 || base == pb)) { base = pb; i += 2; }
        else if (base == 0) base = 8;                /* leading 0 → octal */
    }
    if (base == 0) base = 10;
    korb_sword_t n = 0; bool any = false, prev_us = false;
    bool big = false; korb_mp_t z;
    for (; i < end; i++) {
        const char ch = d[i];
        if (ch == '_') { if (!any || prev_us) break; prev_us = true; continue; }
        prev_us = false;
        int dig;
        if (ch >= '0' && ch <= '9') dig = ch - '0';
        else if ((ch | 0x20) >= 'a' && (ch | 0x20) <= 'z') dig = (ch | 0x20) - 'a' + 10;
        else break;
        if (dig >= base) break;
        any = true;
        if (big) { korb_mp_mul_ui(z, z, (unsigned long)base); korb_mp_add_ui(z, z, (unsigned long)dig); continue; }
        korb_sword_t nn;
        if (UNLIKELY(__builtin_mul_overflow(n, (korb_sword_t)base, &nn) || __builtin_add_overflow(nn, (korb_sword_t)dig, &nn))) {
            /* overflow: the rest of the digits in one conversion (digit-by-digit is quadratic), z = n * base^k + rest */
            char *const buf = malloc((size_t)(end - i) + 1);
            if (!buf) { fprintf(stderr, "koruby: out of memory (to_i)\n"); abort(); }
            uint32_t k = 0;
            for (; i < end; i++) {
                const char ch2 = d[i];
                if (ch2 == '_') { if (prev_us) break; prev_us = true; continue; }
                int dg;
                if (ch2 >= '0' && ch2 <= '9') dg = ch2 - '0';
                else if ((ch2 | 0x20) >= 'a' && (ch2 | 0x20) <= 'z') dg = (ch2 | 0x20) - 'a' + 10;
                else break;
                if (dg >= base) break;
                prev_us = false;
                buf[k++] = ch2;
            }
            buf[k] = 0;
            korb_mp_t rest, pw; korb_mp_init_set_str(rest, buf, base); free(buf);
            korb_mp_init(pw); korb_mp_ui_pow_ui(pw, (unsigned long)base, k);
            korb_mp_init_set_si(z, n); korb_mp_mul(z, z, pw); korb_mp_add(z, z, rest);
            korb_mp_clear(rest); korb_mp_clear(pw);
            big = true; break;
        }
        n = nn;
    }
    if (big) {
        if (sign < 0) korb_mp_neg(z, z);
        RESULT r = korb_big_from_mpz(c, slots, z);       /* normalizes back to Fixnum if it fits */
        korb_mp_clear(z);
        return r;
    }
    {
        const korb_sword_t v = sign * n;
        if (UNLIKELY(!FIXABLE(v))) {   /* fixnum-overflow but int64-fit (e.g. 2^62) → Bignum */
            korb_mp_t z2; korb_mp_init_set_si(z2, (korb_mp_si_t)v);
            RESULT r = korb_big_from_mpz(c, slots, z2);
            korb_mp_clear(z2);
            return r;
        }
        return RESULT_OK(LONG2FIX(v));
    }
}

/* Lenient radix parse for String#hex / #oct: skip ws + sign, optional base
 * prefix (0x/0b/0o/0d — overrides `base` when `any_prefix`, else only the
 * prefix matching `base`), then digits up to the first invalid char (`_`
 * separators allowed between digits).  Returns 0 when nothing parses; a value past a Fixnum continues
 * in a Bignum ("20010db8...".hex is a 128-bit IPv6 address). */
static RESULT korb_str_radix_v(CTX *c, korb_value *slots, const char *const s, const uint32_t len, int base, const bool any_prefix) {
    uint32_t i = 0;
    while (i < len && isspace((unsigned char)s[i])) i++;
    bool neg = false;
    if (i < len && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
    if (i + 1 < len && s[i] == '0') {
        const char p = s[i + 1] | 0x20;
        const int pb = p == 'x' ? 16 : p == 'b' ? 2 : p == 'o' ? 8 : p == 'd' ? 10 : 0;
        if (pb && (any_prefix || pb == base)) { base = pb; i += 2; }
    }
    korb_sword_t acc = 0; bool any = false, prev_us = false, big = false;
    korb_mp_t z; KorbDigits dg = { 0 };
    for (; i < len; i++) {
        const char ch = s[i];
        if (ch == '_') { if (!any || prev_us) break; prev_us = true; continue; }
        prev_us = false;
        int d;
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if ((ch | 0x20) >= 'a' && (ch | 0x20) <= 'z') d = (ch | 0x20) - 'a' + 10;
        else break;
        if (d >= base) break;
        if (!big) {
            korb_sword_t t;
            if (!__builtin_mul_overflow(acc, (korb_sword_t)base, &t) && !__builtin_add_overflow(t, (korb_sword_t)d, &t)) { acc = t; any = true; continue; }
            big = true;
        }
        korb_digits_push(&dg, ch);
        any = true;
    }
    if (!big) {
        const korb_sword_t v = neg ? -acc : acc;
        if (LIKELY(FIXABLE(v))) return RESULT_OK(LONG2FIX(v));
    }
    korb_digits_finish_si(z, acc, &dg, base);
    if (neg) korb_mp_neg(z, z);
    const RESULT r = korb_big_from_mpz(c, slots, z);
    korb_mp_clear(z);
    return r;
}
/* rb_must_asciicompat: hex / oct read the bytes as ASCII digits */
static RESULT korb_str_must_asciicompat(CTX *c, korb_value *slots, const korb_value sv) {
    if (LIKELY(korb_enc_ascii_compat_idx(c->vm, KORB_STR_ENC(sv)))) return RESULT_OK(KORB_NIL);
    char msg[96];
    snprintf(msg, sizeof msg, "ASCII incompatible encoding: %s", korb_enc_name_of(c->vm, KORB_STR_ENC(sv)));
    return korb_raise_enc_compat_msg(c, slots, msg);
}
static RESULT korb_m_str_hex(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; CHECK(korb_str_must_asciicompat(c, slots, KORB_REF_GET(self)));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    return korb_str_radix_v(c, slots, korb_str_ptr(s), s->len, 16, false);
}
static RESULT korb_m_str_oct(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; CHECK(korb_str_must_asciicompat(c, slots, KORB_REF_GET(self)));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    return korb_str_radix_v(c, slots, korb_str_ptr(s), s->len, 8, true);
}

/* String#to_r — lenient parse of [ws][sign]int['/'int | '.'frac]; non-numeric → (0/1). */
/* Digits with single '_' separators into z (z = z*10 + d); true if any. */
static bool korb_to_r_digits(const char *const d, const uint32_t len, uint32_t *const pi, korb_mp_ptr z, uint32_t *const ndig) {
    uint32_t i = *pi; bool any = false;
    KorbDigits dg = { 0 };
    while (i < len && isdigit((unsigned char)d[i])) {
        korb_digits_push(&dg, d[i]);
        any = true; if (ndig) (*ndig)++; i++;
        if (i + 1 < len && d[i] == '_' && isdigit((unsigned char)d[i + 1])) i++;
    }
    *pi = i;
    if (any) {                                           /* z = z * 10^k + the run, in one conversion */
        const uint32_t k = dg.n;
        korb_mp_t run; korb_digits_finish_si(run, 0, &dg, 10);
        korb_mp_t pw; korb_mp_init(pw); korb_mp_ui_pow_ui(pw, 10, (unsigned long)k);
        korb_mp_mul(z, z, pw); korb_mp_add(z, z, run);
        korb_mp_clear(pw); korb_mp_clear(run);
    }
    return any;
}
/* A decimal exponent as rational.c sees it; saturates far beyond Fixnum, where parse_rat gives up. */
typedef __int128 korb_exp10_t;
#define KORB_EXP10_SAT ((korb_exp10_t)1 << 100)
static inline void korb_exp10_digit(korb_exp10_t *const x, const int d) { if (*x < KORB_EXP10_SAT) *x = *x * 10 + d; }
enum { KORB_EXP10_OK, KORB_EXP10_ZERO, KORB_EXP10_INF, KORB_EXP10_BIG };
/* parse_rat's num * 10**x: beyond Fixnum it is a Float (0.0 / Infinity); else Integer#**'s size limit. */
static int korb_apply_exp10(const korb_exp10_t x, korb_mp_ptr num, korb_mp_ptr den) {
    if (x == 0) return KORB_EXP10_OK;
    const korb_exp10_t ax = x < 0 ? -x : x;
    if (ax > (korb_exp10_t)FIXNUM_MAX) return x > 0 ? KORB_EXP10_INF : KORB_EXP10_ZERO;
    if (ax * 4 > ((korb_exp10_t)1 << 30)) return KORB_EXP10_BIG;   /* korb_int_pow's limit for 10**n */
    korb_mp_t p; korb_mp_init(p); korb_mp_ui_pow_ui(p, 10, (unsigned long)ax);
    if (x > 0) korb_mp_mul(num, num, p); else korb_mp_mul(den, den, p);
    korb_mp_clear(p);
    return KORB_EXP10_OK;
}
/* An unsigned decimal [digits][.digits][e[sign]digits | r] as num/den * 10**exp (rational.c read_num). */
static bool korb_to_r_decimal(const char *const d, const uint32_t len, uint32_t *const pi, korb_mp_ptr num, korb_mp_ptr den, korb_exp10_t *const exp) {
    uint32_t i = *pi;
    korb_mp_set_ui(num, 0); korb_mp_set_ui(den, 1); *exp = 0;
    bool any = korb_to_r_digits(d, len, &i, num, NULL);
    if (i + 1 < len && d[i] == '.' && isdigit((unsigned char)d[i + 1])) {   /* "5." stops at the dot */
        i++;
        uint32_t nf = 0;
        any |= korb_to_r_digits(d, len, &i, num, &nf);
        korb_mp_t p; korb_mp_init(p); korb_mp_ui_pow_ui(p, 10, nf); korb_mp_mul(den, den, p); korb_mp_clear(p);
    }
    if (!any) return false;
    if (i < len && (d[i] == 'r' || d[i] == 'R')) i++;
    else if (i < len && (d[i] == 'e' || d[i] == 'E')) {
        uint32_t j = i + 1; bool eneg = false;
        if (j < len && (d[j] == '+' || d[j] == '-')) { eneg = d[j] == '-'; j++; }
        if (j < len && isdigit((unsigned char)d[j])) {
            korb_exp10_t e = 0;
            while (j < len && isdigit((unsigned char)d[j])) {
                korb_exp10_digit(&e, d[j] - '0');
                j++;
                if (j + 1 < len && d[j] == '_' && isdigit((unsigned char)d[j + 1])) j++;
            }
            *exp = eneg ? -e : e;
            i = j;
        }
    }
    *pi = i;
    return true;
}
/* String#to_r — lenient: [ws][sign]decimal['/' decimal]; nothing numeric → (0/1). */
static RESULT korb_m_str_to_r(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    CHECK(korb_str_need_ascii_compat(c, slots, KORB_REF_GET(self)));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    const char *const d = korb_str_ptr(s); const uint32_t len = s->len; uint32_t i = 0;
    while (i < len && isspace((unsigned char)d[i])) i++;
    bool neg = false;
    if (i < len && (d[i] == '+' || d[i] == '-')) { neg = d[i] == '-'; i++; }
    korb_mp_t n1, d1; korb_mp_init(n1); korb_mp_init(d1);
    korb_exp10_t x;
    if (!korb_to_r_decimal(d, len, &i, n1, d1, &x)) { korb_mp_clear(n1); korb_mp_clear(d1); return korb_rat_new(c, slots, 0, 1); }
    if (i < len && d[i] == '/') {                            /* a denominator: itself a decimal (1/2.5, 1/3e2) */
        uint32_t j = i + 1;
        korb_mp_t n2, d2; korb_mp_init(n2); korb_mp_init(d2);
        korb_exp10_t x2;
        if (korb_to_r_decimal(d, len, &j, n2, d2, &x2)) { korb_mp_mul(n1, n1, d2); korb_mp_mul(d1, d1, n2); x -= x2; }
        korb_mp_clear(n2); korb_mp_clear(d2);
    }
    const int ek = korb_mp_sgn(d1) == 0 ? KORB_EXP10_OK : korb_apply_exp10(x, n1, d1);
    if (UNLIKELY(ek != KORB_EXP10_OK)) {
        korb_mp_clear(n1); korb_mp_clear(d1);
        if (ek == KORB_EXP10_ZERO) return korb_float_new(c, slots, neg ? -0.0 : 0.0);   /* CRuby answers a Float here */
        if (ek == KORB_EXP10_INF) return korb_raise(c, slots, KORB_E_FLOAT_DOMAIN, 0, "Infinity");
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "exponent is too large");
    }
    if (neg) korb_mp_neg(n1, n1);
    /* no GC above: the parse only touched libc memory; korb_rat_new_v reduces and raises on a zero denominator */
    const RESULT nr = korb_big_from_mpz(c, slots, n1); korb_mp_clear(n1);
    if (UNLIKELY(nr.state != KORB_NORMAL)) { korb_mp_clear(d1); return nr; }
    slots[0] = nr.value;
    const RESULT dr = korb_big_from_mpz(c, slots + 1, d1); korb_mp_clear(d1);
    if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
    slots[1] = dr.value;
    return korb_rat_new_v(c, slots + 2, slots[0], slots[1]);
}
/* parse one base-10 number (int or decimal float) at d[*pi]; store its korb_value into
 * *outslot (rooted there), advance *pi, return true.  false if no digits. */
/* Parse one Complex number-part (int / float / rational) at d[*pi] for
 * String#to_c: a leading sign, digit-group underscores, a decimal point,
 * scientific notation (e/E), and an integer `p/q` rational.  Sets *outslot +
 * advances *pi on success. */
/* 1 = parsed, 0 = no number here, -1 = raised (the exception is in *outslot: "3/0") */
static int korb_str_parse_c_num(CTX *c, korb_value *outslot, const char *d, uint32_t len, uint32_t *pi) {
    uint32_t i = *pi;
    char *const buf = malloc((size_t)(len - i) + 2);   /* the number's text, as long as the input */
    if (!buf) { fprintf(stderr, "koruby: out of memory (to_c)\n"); abort(); }
    uint32_t bi = 0; bool digit = false, isf = false;
    if (i < len && (d[i] == '+' || d[i] == '-')) buf[bi++] = d[i++];
    /* a single '_' between digits is a separator; "__" or a trailing '_' ends the number */
    #define KORB_C_DIGITS() do { \
        while (i < len && isdigit((unsigned char)d[i])) { buf[bi++] = d[i]; digit = true; i++; \
            if (i + 1 < len && d[i] == '_' && isdigit((unsigned char)d[i+1])) i++; } \
    } while (0)
    KORB_C_DIGITS();
    if (i + 1 < len && d[i] == '.' && isdigit((unsigned char)d[i+1])) {   /* decimal fraction */
        isf = true; buf[bi++] = '.'; i++;
        KORB_C_DIGITS();
    }
    if (!digit) { free(buf); return 0; }
    if (i < len && (d[i] == 'e' || d[i] == 'E')) {                        /* scientific notation */
        uint32_t j = i + 1; if (j < len && (d[j] == '+' || d[j] == '-')) j++;
        if (j < len && isdigit((unsigned char)d[j])) {
            isf = true; buf[bi++] = 'e'; i++;
            if (i < len && (d[i] == '+' || d[i] == '-')) { buf[bi++] = d[i]; i++; }
            KORB_C_DIGITS();
        } else if (j > i + 1) { isf = true; i = len; }                    /* "1e+" / "1e-": CRuby reads a Float and stops there */
    }
    #undef KORB_C_DIGITS
    buf[bi] = '\0';
    if (i + 1 < len && d[i] == '/' && isdigit((unsigned char)d[i+1])) {   /* p/q rational; a decimal / exponent numerator is read exactly ("1.5/2" is 3/4) */
        uint32_t j = i + 1; char *const db = malloc((size_t)(len - j) + 1); uint32_t dbi = 0;
        if (!db) { fprintf(stderr, "koruby: out of memory (to_c)\n"); abort(); }
        while (j < len && (isdigit((unsigned char)d[j]) || d[j] == '_')) { if (d[j] != '_') db[dbi++] = d[j]; j++; }
        db[dbi] = '\0';
        long fr = 0, ex = 0; bool in_frac = false, in_exp = false; int esg = 1;   /* the numerator's text: mantissa digits, fraction length, exponent */
        char *const mb = malloc((size_t)strlen(buf) + 2); uint32_t mi = 0; const char *q = buf;
        if (!mb) { fprintf(stderr, "koruby: out of memory (to_c)\n"); abort(); }
        if (*q == '-') mb[mi++] = *q++; else if (*q == '+') q++;
        for (; *q; q++) {
            if (*q == '.') in_frac = true;
            else if (*q == 'e') in_exp = true;
            else if (in_exp && (*q == '-' || *q == '+')) esg = *q == '-' ? -1 : 1;
            else if (in_exp) { if (ex < 100000000L) ex = ex * 10 + (*q - '0'); }
            else { mb[mi++] = *q; if (in_frac) fr++; }
        }
        mb[mi] = '\0';
        const long k = esg * ex - fr;                        /* value = mantissa * 10**k */
        if (k > 100000 || k < -100000) { free(mb); free(db); *pi = j; i = j; *outslot = korb_float_new(c, outslot, strtod(buf, NULL)).value; free(buf); return 1; }
        const size_t zk = (size_t)(k >= 0 ? k : -k);
        char *const nb = malloc(strlen(mb) + (k >= 0 ? zk : 0) + 1), *const dd = malloc(strlen(db) + (k < 0 ? zk : 0) + 1);
        if (!nb || !dd) { fprintf(stderr, "koruby: out of memory (to_c)\n"); abort(); }
        strcpy(nb, mb); strcpy(dd, db);
        if (k >= 0) memset(nb + strlen(mb), '0', zk), nb[strlen(mb) + zk] = '\0';
        else memset(dd + strlen(db), '0', zk), dd[strlen(db) + zk] = '\0';
        i = j; *pi = i;
        korb_mp_t zn, zd; korb_mp_init_set_str(zn, nb, 10); korb_mp_init_set_str(zd, dd, 10);
        free(nb); free(dd); free(mb); free(db); free(buf);
        outslot[0] = korb_big_from_mpz(c, outslot, zn).value; korb_mp_clear(zn);
        outslot[1] = korb_big_from_mpz(c, outslot + 1, zd).value; korb_mp_clear(zd);
        const RESULT rr = korb_rat_new_v(c, outslot + 2, outslot[0], outslot[1]);   /* a zero denominator raises (CRuby) */
        *outslot = rr.value;
        return rr.state == KORB_NORMAL ? 1 : -1;
    }
    *pi = i;
    if (isf) *outslot = korb_float_new(c, outslot, strtod(buf, NULL)).value;
    else {                                                   /* an Integer of any size */
        korb_mp_t z; korb_mp_init_set_str(z, buf[0] == '+' ? buf + 1 : buf, 10);
        *outslot = korb_big_from_mpz(c, outslot, z).value; korb_mp_clear(z);
    }
    free(buf);
    return 1;
}
/* String#to_c — real[±imag(i|j)] / pure "Ni" / bare "±i" / polar "m@a"; a
 * non-numeric string → (0+0i). */
static RESULT korb_str_to_c_buf(CTX *c, korb_value *slots, const char *const d, const uint32_t len);
static RESULT korb_m_str_to_c(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    CHECK(korb_str_need_ascii_compat(c, slots, KORB_REF_GET(self)));
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    const uint32_t len = s->len;
    /* a copy: parsing allocates (Float/Rational/Complex) and a moving GC would leave a pointer into the String stale */
    char sbuf[512];
    char *const d = len < sizeof sbuf ? sbuf : malloc(len);
    if (!d) { fprintf(stderr, "koruby: out of memory (to_c)\n"); abort(); }
    memcpy(d, korb_str_ptr(s), len);
    const RESULT r = korb_str_to_c_buf(c, slots, d, len);
    if (d != sbuf) free(d);
    return r;
}
static RESULT korb_str_to_c_buf(CTX *c, korb_value *slots, const char *const d, const uint32_t len) {
    uint32_t i = 0;
    slots[0] = LONG2FIX(0); slots[1] = LONG2FIX(0);
    while (i < len && isspace((unsigned char)d[i])) i++;
    #define IMAG_UNIT(ch) (((ch) | 0x20) == 'i' || ((ch) | 0x20) == 'j')
    const int p0 = korb_str_parse_c_num(c, &slots[2], d, len, &i);
    if (UNLIKELY(p0 < 0)) return RESULT_RAISE_(slots[2]);
    if (p0 == 0) {                                          /* no leading number: bare ±i */
        uint32_t j = i; korb_sword_t sg = 1;
        if (j < len && (d[j] == '+' || d[j] == '-')) { if (d[j] == '-') sg = -1; j++; }
        if (j < len && IMAG_UNIT(d[j])) slots[1] = LONG2FIX(sg);
        return korb_cpx_new(c, slots + 2, slots[0], slots[1]);
    }
    if (i < len && d[i] == '@') {                            /* polar form: modulus @ argument */
        i++;
        const int p1 = korb_str_parse_c_num(c, &slots[3], d, len, &i);
        if (UNLIKELY(p1 < 0)) return RESULT_RAISE_(slots[3]);
        if (p1 > 0) {
            double m = 0, arg = 0; korb_num_to_d(slots[2], &m); korb_num_to_d(slots[3], &arg);
            if (arg == 0.0) { slots[0] = slots[2]; slots[1] = korb_float_new(c, slots + 4, 0.0).value; }   /* "m@0": the modulus as given, imag 0.0 */
            else {
                slots[0] = korb_float_new(c, slots + 4, m * cos(arg)).value;
                slots[1] = korb_float_new(c, slots + 4, m * sin(arg)).value;
            }
        }
        return korb_cpx_new(c, slots + 2, slots[0], slots[1]);
    }
    if (i < len && IMAG_UNIT(d[i])) {                        /* "Ni" → pure imaginary */
        slots[1] = slots[2];
    } else {
        slots[0] = slots[2];                                /* real part */
        if (i < len && (d[i] == '+' || d[i] == '-')) {      /* ±imag suffix */
            const uint32_t save = i;
            const korb_sword_t sg = (d[i] == '-') ? -1 : 1;
            if (i + 1 < len && IMAG_UNIT(d[i+1])) slots[1] = LONG2FIX(sg);       /* "a±i" → imag ±1 */
            else {
                const int p2 = korb_str_parse_c_num(c, &slots[3], d, len, &i);
                if (UNLIKELY(p2 < 0)) return RESULT_RAISE_(slots[3]);
                if (p2 > 0 && i < len && IMAG_UNIT(d[i])) slots[1] = slots[3];
                else i = save;
            }
        }
    }
    return korb_cpx_new(c, slots + 2, slots[0], slots[1]);
    #undef IMAG_UNIT
}

/* trim: mode 0=both 1=left 2=right */
/* mode: 0=both 1=left 2=right. With a charset arg (Ruby 4.0), strip those chars
 * (delete/count-style set with ranges + ^) instead of whitespace. */
static RESULT korb_str_strip(CTX *c, korb_value *slots, korb_ref self, korb_slice a, int mode) {
    if (mode != 1) CHECK(korb_str_dummy_check(c, slots, KORB_REF_GET(self)));   /* rstrip_offset's rb_str_check_dummy_enc (lstrip has none) */
    if (KORB_SLICE_LEN(a) == 0) CHECK(korb_str_strip_enc_check(c, slots, KORB_REF_GET(self), mode));
    else CHECK(korb_str_sets_prepare(c, slots, self, a));
    uint32_t start, end;
    korb_str_strip_span(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), VAL2STR(KORB_REF_GET(self)), a, mode, &start, &end);
    return korb_str_slice_new(c, slots, self, start, end - start);
}
static RESULT korb_m_str_strip(CTX *c, korb_value *slots, korb_ref self, korb_slice a)  { return korb_str_strip(c, slots, self, a, 0); }
static RESULT korb_m_str_lstrip(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_strip(c, slots, self, a, 1); }
static RESULT korb_m_str_rstrip(CTX *c, korb_value *slots, korb_ref self, korb_slice a) { return korb_str_strip(c, slots, self, a, 2); }

static RESULT korb_m_str_chomp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", (unsigned)KORB_SLICE_LEN(a));
    if (KORB_SLICE_LEN(a) >= 1) {                    /* chomp(sep) */
        korb_value sv = KORB_SLICE_GET(a, 0);
        if (sv == KORB_NIL) return korb_str_slice_new(c, slots, self, 0, VAL2STR(KORB_REF_GET(self))->len);   /* nil sep → unchanged copy */
        if (UNLIKELY(!KORB_STRING_P(sv))) {           /* coerce a non-String separator via #to_str */
            slots[0] = KORB_REF_GET(self);           /* root self across the dispatch */
            slots[1] = sv;
            if (KORB_OBJECT_P(sv) && korb_responds_to_coerce(c, slots + 2, slots[1], korb_intern_lit(c->vm, "to_str", 6))) {
                RESULT sr = korb_send_impl(c, slots + 2, korb_intern_lit(c->vm, "to_str", 6), 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 2, (slots + 2)[-1], sr.value, "String", "to_str");
                slots[1] = sr.value;
            }
            if (UNLIKELY(!KORB_STRING_P(slots[1]))) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
            self = KORB_REF_AT(&slots[0]); sv = slots[1];   /* self re-rooted; sv now the coerced String */
        }
        uint32_t len;
        CHECK(korb_str_chomp_sep_len(c, slots + 2, self, sv, &len));
        return korb_str_slice_new(c, slots + 2, self, 0, len);   /* slots[0]=self, slots[1]=sep may be live */
    }
    {   /* no arg → $/ (usually "\n"; nil → unchanged copy; custom → that separator) */
        const korb_value rs = korb_const_get(c->vm, korb_intern_lit(c->vm, "$/", 2));
        if (rs == KORB_NIL) return korb_str_slice_new(c, slots, self, 0, VAL2STR(KORB_REF_GET(self))->len);
        if (KORB_STRING_P(rs) && !(VAL2STR(rs)->len == 1 && korb_str_ptr(VAL2STR(rs))[0] == '\n')) {
            const KorbString *sep = VAL2STR(rs);
            const KorbString *s2 = VAL2STR(KORB_REF_GET(self));
            uint32_t len2 = s2->len;
            if (sep->len == 0) {
                while (len2 >= 2 && korb_str_ptr(s2)[len2-2] == '\r' && korb_str_ptr(s2)[len2-1] == '\n') len2 -= 2;
                while (len2 >= 1 && korb_str_ptr(s2)[len2-1] == '\n') len2 -= 1;
            } else if (len2 >= sep->len && memcmp(korb_str_ptr(s2) + len2 - sep->len, korb_str_ptr(sep), sep->len) == 0)
                len2 -= sep->len;
            return korb_str_slice_new(c, slots, self, 0, len2);
        }
    }
    const uint32_t len = VAL2STR(KORB_REF_GET(self))->len - korb_str_trailing_nl(c->vm, KORB_REF_GET(self));
    return korb_str_slice_new(c, slots, self, 0, len);
}

static RESULT korb_m_str_chop(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t len = VAL2STR(KORB_REF_GET(self))->len - korb_str_last_char_bytes(c->vm, KORB_REF_GET(self));
    return korb_str_slice_new(c, slots, self, 0, len);
}

/* String#split(sep=nil): nil/" " → whitespace runs; string sep → that literal
 * (trailing empty fields dropped). */
/* with a block, yield each field then return self; otherwise return the array. */
static RESULT korb_split_finish(CTX *c, korb_value *slots, korb_ref self, korb_ref dst, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block == NULL) return RESULT_OK(KORB_REF_GET(dst));
    const uint32_t len0 = VAL2STR(KORB_REF_GET(self))->len;
    for (uint32_t i = 0; ; i++) {
        const KorbArray *d = VAL2ARY(KORB_REF_GET(dst));
        if (i >= d->len) break;
        korb_value e = korb_ary_ptr(d)[i];
        RESULT r = korb_block_yield(c, slots, block, def_env, &e, 1, cself);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len != len0))   /* CRuby's str_mod_check after each field */
            return korb_raise(c, slots, KORB_E_RUNTIME, 0, "string modified");
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* Warning[:deprecated] (korb_warn itself handles $VERBOSE == nil). */
static bool korb_warn_deprecated_p(struct korb_vm *vm) {
    const korb_value wm = korb_const_get(vm, korb_intern_lit(vm, "Warning", 7));
    if (!KORB_CLASS_P(wm)) return false;
    const uint32_t ci = korb_const_index_owned(vm, korb_intern_lit(vm, "CATEGORIES__", 12), wm);
    if (ci == UINT32_MAX || !KORB_HASH_P(vm->const_vals[ci])) return false;
    const int32_t hi = korb_hash_find(VAL2HASH(vm->const_vals[ci]), ID2SYM(korb_intern_lit(vm, "deprecated", 10)));
    return hi >= 0 && KORB_TRUTHY(korb_hash_pairs(VAL2HASH(vm->const_vals[ci]))[2 * hi + 1]);
}
static RESULT korb_m_str_split(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 0, 2);
    korb_value sepv = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_NIL;
    if (sepv == KORB_NIL) {                                  /* default: $; (deprecated; warns when set) */
        const uint32_t fs = korb_const_index(c->vm, korb_intern_lit(c->vm, "$;", 2));
        if (fs != UINT32_MAX && c->vm->const_vals[fs] != KORB_NIL) {
            if (korb_warn_deprecated_p(c->vm)) CHECK(korb_warn_caller_r(c, slots, a.p + KORB_FLINK_OFF, "$; is set to non-nil value"));
            sepv = c->vm->const_vals[fs];                    /* after the warning: it runs Ruby (may GC) */
        }
    }
    {   /* an invalid self can't be split (CRuby) */
        const korb_value sv = KORB_REF_GET(self);         /* the separator first (rb_str_split_m's mustnot_broken) */
        if (UNLIKELY(KORB_STRING_P(sepv) && !korb_str_enc_valid(c->vm, VAL2STR(sepv), KORB_STR_ENC(sepv))))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, KORB_STR_ENC(sepv)));
        if (UNLIKELY(KORB_STR_ENC(sv) == KORB_ENC_UTF8 && !korb_str_utf8_valid(VAL2STR(sv))))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in UTF-8");
        if (UNLIKELY(korb_str_mb_broken_p(c->vm, sv) || (KORB_STR_ENC(sv) == KORB_ENC_USASCII && !korb_str_bytes_ascii(sv)) ||
                     (KORB_STR_ENC(sv) >= KORB_ENC_OTHER_MIN && korb_str_wide_broken_p(c->vm, sv))))
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, KORB_STR_ENC(sv)));
    }
    /* limit: 0/omitted = unlimited + drop trailing empties; <0 = unlimited keep;
     * >0 = at most `limit` fields (last = remainder).  limit==1 → [self] verbatim. */
    korb_sword_t limit = 0;
    if (KORB_SLICE_LEN(a) >= 2) {
        korb_value lv = KORB_SLICE_GET(a, 1);
        if (UNLIKELY(lv == KORB_NIL))                        /* an explicit nil limit is a TypeError */
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of nil into Integer");
        if (!korb_to_index(lv, &limit)) {                    /* coerce a non-Integer limit via #to_int */
            const bool big = KORB_BIGNUM_P(lv);
            RESULT cr = korb_coerce_to_int(c, slots, &lv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            if (!korb_to_index(lv, &limit))                  /* Bignum → RangeError; anything else → TypeError */
                return big ? korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'")
                           : korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into Integer",
                                        korb_coerce_name(c, KORB_SLICE_GET(a, 1)));
        }
    }
    if (limit > INT32_MAX || limit < INT32_MIN)
        return korb_raise(c, slots, KORB_E_RANGE, 0, "integer %ld too %s to convert to 'int'", (long)limit, limit > 0 ? "big" : "small");
    {                                                         /* re-read: the limit's #to_int may have moved the separator */
        sepv = KORB_SLICE_LEN(a) >= 1 ? KORB_SLICE_GET(a, 0) : KORB_NIL;
        if (sepv == KORB_NIL) {
            const uint32_t fs = korb_const_index(c->vm, korb_intern_lit(c->vm, "$;", 2));
            if (fs != UINT32_MAX) sepv = c->vm->const_vals[fs];
        }
    }
    if (limit == 1) {                                         /* whole string (sep untouched); empty → [] */
        const uint32_t slen = VAL2STR(KORB_REF_GET(self))->len;
        korb_ref d1 = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 1)));
        if (slen > 0) CHECK(korb_ary_push_val(c, slots + 1, d1, UNWRAP(korb_str_slice_new(c, slots + 1, self, 0, slen))));
        return korb_split_finish(c, slots + 1, self, d1, block, def_env, cself);
    }
    if (KORB_REGEXP_P(sepv)) {                                /* regex separator → astrogre (builtins/regexp.c) */
        RESULT sr = korb_re_str_split(c, slots, self, sepv, (long)limit);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        slots[0] = sr.value;
        return korb_split_finish(c, slots + 1, self, KORB_REF_AT(&slots[0]), block, def_env, cself);
    }
    bool ws = (sepv == KORB_NIL);
    if (!ws) {
        if (UNLIKELY(!KORB_STRING_P(sepv))) {                /* coerce a non-String pattern via #to_str */
            const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
            if (KORB_OBJECT_P(sepv) && korb_responds_to_coerce_p(c, slots, &sepv, to_str)) {
                slots[0] = sepv;                             /* root receiver across the dispatch */
                RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
                if (LIKELY(KORB_STRING_P(sr.value))) { KORB_REF_SET(KORB_SLICE_REF(a, 0), sr.value); sepv = sr.value; }
                else sepv = slots[0];                        /* the send may have moved it */
            }
            if (UNLIKELY(!KORB_STRING_P(sepv)))
                return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Regexp)", korb_coerce_name(c, sepv));
        }
        {   /* receiver and separator must share an encoding (CRuby's rb_enc_check) */
            uint32_t renc;
            if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), sepv, &renc)))
                return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(sepv));
        }
        const KorbString *sp = VAL2STR(sepv);
        if (sp->len == 1 && korb_str_ptr(sp)[0] == ' ') ws = true;   /* " " behaves as whitespace */
        bool sbe = true;
        const uint32_t su = korb_enc_fixed_unit(c->vm, KORB_STR_ENC(sepv), &sbe);
        if (su != 0 && sp->len == su && korb_split_unit(korb_str_ptr(sp), 0, su, sbe) == ' ') ws = true;   /* " " in UTF-16/32 */
    }
    bool wbe = true;
    const uint32_t wu0 = ws ? korb_enc_fixed_unit(c->vm, KORB_STR_ENC(KORB_REF_GET(self)), &wbe) : 0;
    const uint32_t wu = wu0 ? wu0 : 1;                    /* awk mode steps code units of a UTF-16/32 receiver */
    korb_ref sepref = {0};
    if (!ws)                                              /* root sep in a slot ($; has no arg slot to live in) */
        sepref = SLOTS_PUSH(slots, sepv);
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    if (VAL2STR(KORB_REF_GET(self))->len == 0)            /* CRuby: empty string always splits to [] */
        return korb_split_finish(c, slots + 1, self, dst, block, def_env, cself);
    if (!ws && VAL2STR(KORB_REF_GET(sepref))->len == 0) {  /* empty pattern → split into characters */
        uint32_t cpos = 0;
        for (;;) {
            const KorbString *s = VAL2STR(KORB_REF_GET(self));
            if (cpos >= s->len) break;
            bool last_field = (limit > 0 && VAL2ARY(KORB_REF_GET(dst))->len == (uint32_t)limit - 1);
            if (last_field) { CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, cpos, s->len - cpos)))); break; }
            uint32_t cl = korb_str_char_bytes(c->vm, KORB_STR_ENC(KORB_REF_GET(self)),
                                              (const unsigned char *)korb_str_ptr(s), cpos, s->len);
            if (!cl) cl = 1;                               /* one character (a broken sequence is one byte) */
            CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, cpos, cl))));
            cpos += cl;
        }
        if (limit < 0 || (limit > 0 && VAL2ARY(KORB_REF_GET(dst))->len < (uint32_t)limit))   /* a non-zero limit keeps the trailing "" (CRuby) */
            CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, 0, 0))));
        return korb_split_finish(c, slots + 1, self, dst, block, def_env, cself);
    }
    uint32_t pos = 0;
    for (;;) {
        const KorbString *s = VAL2STR(KORB_REF_GET(self));   /* re-read each iter */
        uint32_t slen = s->len;
        bool last_field = (limit > 0 && VAL2ARY(KORB_REF_GET(dst))->len == (uint32_t)limit - 1);
        if (ws) {
            uint32_t ws_start = pos;
            while (pos < slen && korb_split_ws_at(korb_str_ptr(s), pos, slen, wu, wbe)) pos += wu;
            if (last_field) {   /* positive limit: remainder (incl. any trailing ws) is the last field, even if empty */
                CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, pos, slen - pos)))); break;
            }
            if (pos >= slen) {  /* end reached; a non-zero limit (+ or -) keeps one trailing "" after trailing ws (even when no field came first) */
                if (limit != 0 && pos > ws_start)
                    CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_new(c, slots + 1, "", 0))));
                break;
            }
            uint32_t start = pos;
            while (pos < slen && !korb_split_ws_at(korb_str_ptr(s), pos, slen, wu, wbe)) pos += wu;
            if (pos > slen) pos = slen;                    /* a truncated last unit */
            CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, start, pos - start))));
            if (pos >= slen) break;                        /* a field ending at EOS is CRuby's remainder: no extra "" at the limit */
        } else {
            const KorbString *sep = VAL2STR(KORB_REF_GET(sepref));
            uint32_t seplen = sep->len;
            uint32_t from = pos, end = 0;
            int32_t found;
            for (;;) {   /* a hit inside a character is skipped (CRuby's rb_enc_right_char_head test) */
                found = (!last_field && from <= slen) ? korb_byte_find(korb_str_ptr(s) + from, slen - from, korb_str_ptr(sep), seplen) : -1;
                if (found < 0) break;
                end = from + (uint32_t)found;
                if (LIKELY(korb_str_char_head_p(c->vm, KORB_REF_GET(self), end))) break;
                from = end + 1;
            }
            if (found < 0) {
                CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, pos, slen - pos))));
                break;
            }
            CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, pos, end - pos))));
            pos = end + (seplen ? seplen : 1);
        }
    }
    if (!ws && limit == 0) {   /* CRuby drops trailing empty fields only when limit is 0/omitted */
        KorbArray *d = VAL2ARY(KORB_REF_GET(dst));
        while (d->len > 0 && KORB_STRING_P(korb_ary_ptr(d)[d->len-1]) && VAL2STR(korb_ary_ptr(d)[d->len-1])->len == 0) {
            ARO_STORE(c, korb_ary_owner(d), &korb_ary_ptr(d)[--d->len], KORB_NIL);
        }
    }
    return korb_split_finish(c, slots + 1, self, dst, block, def_env, cself);
}

static RESULT korb_m_str_charlen(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const korb_value v = KORB_REF_GET(self);
    const KorbString *const s = VAL2STR(v);
    const uint32_t enc = KORB_STR_ENC(v);
    if (LIKELY(enc == KORB_ENC_UTF8)) {
        const uint32_t cr = KORB_STR_CR(s);
        if (cr == KORB_STR_CR_7BIT) return RESULT_OK(LONG2FIX((korb_sword_t)s->len));
        if (cr == KORB_STR_CR_VALID) return RESULT_OK(LONG2FIX((korb_sword_t)korb_utf8_count_valid((const unsigned char *)korb_str_ptr(s), s->len)));
        if (cr == KORB_STR_CR_BROKEN) return RESULT_OK(LONG2FIX((korb_sword_t)korb_utf8_count(korb_str_ptr(s), s->len)));
        uint32_t ncr;
        const uint32_t n = korb_utf8_count_cr(korb_str_ptr(s), s->len, &ncr);   /* the count and the mark in one pass */
        KORB_STR_CR_SET(VAL2STR(v), ncr);
        return RESULT_OK(LONG2FIX((korb_sword_t)n));
    }
    if (KORB_ENC_SB(c->vm, enc)) return RESULT_OK(LONG2FIX((korb_sword_t)s->len));
    /* the ASCII shortcut is only valid for ASCII-compatible encodings: in
     * UTF-16/32 four ASCII-range bytes are one character, not four */
    if (!korb_enc_char_steppable(c->vm, enc)) {
        if (korb_str_bytes_ascii(v)) return RESULT_OK(LONG2FIX((korb_sword_t)s->len));
        return korb_str_enc_notimpl(c, slots, v);
    }
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    korb_sword_t n = 0;
    for (uint32_t i = 0; i < s->len; n++) {
        const uint32_t l = korb_str_char_bytes(c->vm, enc, p, i, s->len);
        i += l ? l : 1;
    }
    return RESULT_OK(LONG2FIX(n));
}

static RESULT korb_m_str_chars(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && !korb_enc_char_steppable(c->vm, enc)
        && !korb_str_bytes_ascii(KORB_REF_GET(self))) return korb_str_enc_notimpl(c, slots, KORB_REF_GET(self));
    const bool single = KORB_ENC_SB(c->vm, enc);
    const bool other = korb_enc_char_steppable(c->vm, enc);
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    uint32_t pos = 0;
    for (;;) {
        const KorbString *s = VAL2STR(KORB_REF_GET(self));
        if (pos >= s->len) break;
        uint32_t cl = 1;                                  /* single-byte enc: 1 byte = 1 char */
        if (other) cl = korb_str_char_bytes(c->vm, enc, (const unsigned char *)korb_str_ptr(s), pos, s->len);
        else if (!single) { cl = korb_utf8_seq_len((const unsigned char *)korb_str_ptr(s), pos, s->len); if (!cl) cl = 1; }
        if (!cl) cl = 1;
        CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, pos, cl))));
        pos += cl;
    }
    return RESULT_OK(KORB_REF_GET(dst));
}

/* CRuby's encoding index order: ASCII-8BIT 0, UTF-8 1, US-ASCII 2 (koruby's own indexes are UTF-8 0, US-ASCII 1, BINARY 2) */
static inline uint32_t korb_enc_cr_rank(const uint32_t e) { return e == KORB_ENC_BINARY ? 0 : e == KORB_ENC_UTF8 ? 1 : e == KORB_ENC_USASCII ? 2 : e; }
static RESULT korb_m_str_cmp(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(o)) {                              /* coerce via #to_str, else incomparable */
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(o) && korb_responds_to_coerce_p(c, slots, &o, to_str)) {
            slots[0] = o;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value) && sr.value != KORB_NIL)) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            o = sr.value;
        }
        if (!KORB_STRING_P(o)) {
            /* not a String and no #to_str: fall back to -(other <=> self), sign-normalized
             * (CRuby rb_invcmp) — e.g. an object that defines #<=> but not #to_str. */
            const korb_value ov = KORB_SLICE_GET(a, 0);
            const uint32_t cmp = korb_intern_lit(c->vm, "<=>", 3);
            if (KORB_OBJECT_P(ov) && korb_responds_to(c, ov, cmp)) {
                AroObjectHeader *const oh = (AroObjectHeader *)(uintptr_t)ov;
                if (oh->flags & KORB_FL_JOIN_VISITING)       /* ov <=> self already in flight → mutual inverse-compare, CRuby returns nil */
                    return RESULT_OK(KORB_NIL);
                slots[0] = ov;
                slots[1] = KORB_REF_GET(self);
                oh->flags |= KORB_FL_JOIN_VISITING;
                RESULT ir = korb_send_impl(c, slots + 2, cmp, 0, 1, NULL, NULL, NULL);   /* ov <=> self */
                ((AroObjectHeader *)(uintptr_t)slots[0])->flags &= ~KORB_FL_JOIN_VISITING;   /* re-read: dispatch may have moved ov */
                if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                if (ir.value == KORB_NIL) return RESULT_OK(KORB_NIL);
                double d;
                if (korb_num_to_d(ir.value, &d)) return RESULT_OK(LONG2FIX(d > 0 ? -1 : (d < 0 ? 1 : 0)));   /* negate the sign */
                /* rb_cmpint on anything else: ask `> 0`, then `< 0` */
                slots[0] = ir.value;
                for (int k = 0; k < 2; k++) {
                    slots[1 + k] = slots[0]; slots[2 + k] = LONG2FIX(0);
                    const RESULT gr = korb_send(c, slots + 3 + k, korb_intern_lit(c->vm, k ? "<" : ">", 1), 0, 1);
                    if (UNLIKELY(gr.state != KORB_NORMAL)) return gr;
                    if (KORB_TRUTHY(gr.value)) return RESULT_OK(LONG2FIX(k ? 1 : -1));
                }
                return RESULT_OK(LONG2FIX(0));
            }
            return RESULT_OK(KORB_NIL);
        }
    }
    const int r = korb_cmp_values(KORB_REF_GET(self), o);
    /* CRuby rb_str_cmp: byte-equal but incomparable encodings still order by
     * encoding index (that is what makes String#== / #=== report false). */
    if (UNLIKELY(r == 0 && KORB_STR_ENC(KORB_REF_GET(self)) != KORB_STR_ENC(o) &&
                 !korb_str_comparable(c->vm, KORB_REF_GET(self), o)))
        return RESULT_OK(LONG2FIX(korb_enc_cr_rank(KORB_STR_ENC(KORB_REF_GET(self))) > korb_enc_cr_rank(KORB_STR_ENC(o)) ? 1 : -1));
    return RESULT_OK(LONG2FIX(r));
}

/* String#eql? — same bytes AND comparable encodings.  Kept out of korb_value_eq
 * (the Hash key path) on purpose: that one has no vm, so it cannot ask whether
 * an encoding is ASCII-compatible, and making it able to would cost the index
 * scan.  Here CTX gives us the vm for free. */
static RESULT korb_m_str_eql(CTX *c, korb_value *slots, korb_ref self, korb_slice a);   /* fwd (just below) */
/* String#== — a real method, not Comparable#==: the inherited one answers via
 * #<=>, which for a non-String other runs the REVERSE comparison and so lets an
 * unrelated object's #<=> raise (diff-lcs compares a Change against the action
 * Strings through Array#include?). */
static RESULT korb_m_str_eq_pub(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    korb_value o = KORB_SLICE_GET(a, 0);
    if (KORB_STRING_P(o)) return korb_m_str_eql(c, slots, self, a);
    if (!AROH_IS_GC_OBJECT(o)) return RESULT_OK(KORB_FALSE);   /* a Module answering #to_str too (ActiveSupport's DeprecatedConstantProxy) */
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    if (korb_respond_to_p(c, slots, &o, to_str)) {
        slots[0] = o;                                  /* a #to_str object answers for itself (CRuby) */
        slots[1] = KORB_REF_GET(self);
        const RESULT r = korb_send(c, slots + 2, c->vm->mid_eq, 0, 1);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        return RESULT_OK(KORB_TRUTHY(r.value) ? KORB_TRUE : KORB_FALSE);   /* rb_equal: the ANSWER, not what #== returned */
    }
    return RESULT_OK(KORB_FALSE);
}
static RESULT korb_m_str_eql(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)slots;
    const korb_value o = KORB_SLICE_GET(a, 0);
    if (!KORB_STRING_P(o)) return RESULT_OK(KORB_FALSE);
    const korb_value s = KORB_REF_GET(self);
    const KorbString *const x = VAL2STR(s), *const y = VAL2STR(o);
    if (x->len != y->len || memcmp(korb_str_ptr(x), korb_str_ptr(y), x->len) != 0)
        return RESULT_OK(KORB_FALSE);
    return RESULT_OK(korb_str_comparable(c->vm, s, o) ? KORB_TRUE : KORB_FALSE);
}

/* String#[] — int index, (int,len), Range, or substring match.  Indices are
 * codepoints; results are fresh strings (or nil). */
/* Index/length → korb_sword_t for String#[]: an Integer (Bignum) too big for a long
 * is a RangeError; a genuinely non-Integer value is a TypeError. */
static RESULT korb_str_idx_conv(CTX *c, korb_value *slots, korb_value v, korb_sword_t *out) {
    if (LIKELY(korb_to_index(v, out))) return RESULT_OK(KORB_NIL);
    if (KORB_BIGNUM_P(v)) {
        if (!korb_mp_fits_slong_p(VAL2BIG(v)->z)) return korb_raise(c, slots, KORB_E_RANGE, 0, "bignum too big to convert into 'long'");
        *out = korb_big_to_d(v) < 0 ? -((korb_sword_t)1 << 40) : ((korb_sword_t)1 << 40);   /* beyond any string; sign is what matters */
        return RESULT_OK(KORB_NIL);
    }
    korb_value cv = v;                             /* re-read by the coercion (v is stale after it) */
    if (KORB_OBJECT_P(v)) {                        /* #to_int-convertible index (Range bounds etc.) */
        RESULT cr = korb_coerce_to_int(c, slots, &cv);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (korb_to_index(cv, out)) return RESULT_OK(KORB_NIL);
    }
    return korb_raise_no_int(c, slots, cv);
}
/* CRuby's rb_range_values: an object answering #begin, #end and #exclude_end? indexes like a Range
 * (tried before #to_int).  The equivalent Range, or KORB_NIL. */
static RESULT korb_duck_range(CTX *c, korb_value *slots, const korb_value v) {
    if (!KORB_OBJECT_P(v)) return RESULT_OK(KORB_NIL);
    static const char *const names[3] = { "begin", "end", "exclude_end?" };
    slots[0] = v;
    for (int k = 0; k < 3; k++) {   /* rb_check_funcall each in turn: #respond_to? (an override sees it), then the call */
        slots[4] = slots[0];
        slots[1 + k] = slots[0];
        const RESULT cr = korb_check_funcall(c, slots + 5, &slots[1 + k], korb_intern_lit(c->vm, names[k], (uint32_t)strlen(names[k])));
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        if (cr.value == KORB_FALSE) return RESULT_OK(KORB_NIL);
        slots[0] = slots[4];
    }
    return korb_range_new(c, slots + 4, KORB_REF_AT(&slots[1]), slots[2], KORB_TRUTHY(slots[3]) ? 1u : 0u);
}

static RESULT korb_m_str_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(KORB_SLICE_LEN(a) < 1 || KORB_SLICE_LEN(a) > 2))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 1..2)", KORB_SLICE_LEN(a));
    korb_value i0 = KORB_SLICE_GET(a, 0);
    if (KORB_REGEXP_P(i0))                              /* s[regexp] / s[regexp, group] → matched text (builtins/regexp.c) */
        return korb_re_str_aref(c, slots, self, i0, KORB_SLICE_LEN(a) >= 2 ? KORB_SLICE_GET(a, 1) : KORB_UNDEF);
    if (UNLIKELY(KORB_SLICE_LEN(a) >= 2 && (KORB_STRING_P(i0) || KORB_RANGE_P(i0))))   /* the (start, len) form needs an Integer index, not a String/Range */
        return korb_raise_no_int(c, slots, i0);
    if (KORB_SLICE_LEN(a) == 1 && !KORB_STRING_P(i0) && !KORB_RANGE_P(i0) && !FIXNUM_P(i0)) {   /* s[duck_range] */
        slots[0] = UNWRAP(korb_duck_range(c, slots, i0));
        if (slots[0] != KORB_NIL) return korb_m_str_aref(c, slots + 1, self, KORB_SLICE_MAKE(slots, 1));
        i0 = KORB_SLICE_GET(a, 0);
    }
    if (!KORB_STRING_P(i0) && !KORB_RANGE_P(i0)) {     /* coerce a non-String/Range index via #to_int (before reading self) */
        RESULT cr = korb_coerce_to_int(c, slots, &i0);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
    }
    const KorbString *s = SELF_STR;
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && !korb_enc_char_steppable(c->vm, enc)
        && !korb_str_bytes_ascii(KORB_REF_GET(self))) return korb_str_enc_notimpl(c, slots, KORB_REF_GET(self));
    uint32_t ncp_cache = UINT32_MAX;
    (void)korb_str_cr_scan(c->vm, KORB_REF_GET(self));   /* 7bit: a character index is a byte index (read live: a #to_int below may write self) */
    #define XENC (KORB_STR_CR(s) == KORB_STR_CR_7BIT ? KORB_ENC_BINARY : enc)
    #define BOFF(ci) korb_str_step_cr(c->vm, s, enc, 0, (uint32_t)(ci))
    #define STEP(off, n) korb_str_step_cr(c->vm, s, enc, (off), (uint32_t)(n))

    if (KORB_STRING_P(i0)) {                       /* s[substr] → copy of substr if present */
        int32_t at;
        CHECK(korb_str_index_str(c, slots, self, i0, &at));
        if (at < 0) return RESULT_OK(KORB_NIL);
        return korb_str_slice_new(c, slots, KORB_SLICE_REF(a, 0), 0, VAL2STR(KORB_SLICE_GET(a, 0))->len);
    }
    if (KORB_RANGE_P(i0)) {
        const KorbRange *r = VAL2RANGE(i0);
        const bool beginless = (r->rbegin == KORB_NIL);   /* s[..e] → from 0 */
        const bool endless   = (r->rend   == KORB_NIL);   /* s[b..] → to the end */
        korb_sword_t b, e;                                     /* Float/to_int bounds coerce via korb_to_index */
        if (beginless) b = 0;
        else { RESULT cr = korb_str_idx_conv(c, slots, r->rbegin, &b); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
        r = VAL2RANGE(KORB_SLICE_GET(a, 0)); s = VAL2STR(KORB_REF_GET(self));   /* #to_int may have GC'd */
        if (endless) e = (korb_sword_t)korb_span_ncp(c, s, XENC, &ncp_cache);
        else { RESULT cr = korb_str_idx_conv(c, slots, r->rend, &e); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
        r = VAL2RANGE(KORB_SLICE_GET(a, 0)); s = VAL2STR(KORB_REF_GET(self)); i0 = KORB_SLICE_GET(a, 0);
        if (b < 0) b += korb_span_ncp(c, s, XENC, &ncp_cache);
        if (!endless && e < 0) e += korb_span_ncp(c, s, XENC, &ncp_cache);
        if (b < 0) return RESULT_OK(KORB_NIL);
        if (e > (korb_sword_t)s->len) e = (korb_sword_t)s->len;   /* past the end either way (chars <= bytes); no overflow below */
        else if (e < -1) e = -1;
        korb_sword_t last = (endless || r->exclude_end) ? e - 1 : e;
        korb_sword_t cnt = last - b + 1;
        if (cnt < 0) cnt = 0;
        if (cnt > (korb_sword_t)s->len) cnt = (korb_sword_t)s->len;   /* stepping clamps at len anyway */
        uint32_t bs = s->len, es = s->len;
        if (b <= (korb_sword_t)s->len) bs = BOFF(b);
        if (bs < s->len) es = STEP(bs, cnt);
        else if (b > (korb_sword_t)korb_span_ncp(c, s, XENC, &ncp_cache)) return RESULT_OK(KORB_NIL);
                                                                      /* b == ncp → "" at the end */
        return korb_str_slice_new(c, slots, self, bs, es - bs);
    }
    korb_sword_t i;
    { RESULT cr = korb_str_idx_conv(c, slots, i0, &i); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    s = SELF_STR;                                   /* #to_int on the index may have moved it */
    if (i < 0) i += korb_span_ncp(c, s, XENC, &ncp_cache);

    if (KORB_SLICE_LEN(a) >= 2) {                  /* s[start, len] */
        korb_value lv = KORB_SLICE_GET(a, 1);
        korb_sword_t len;
        if (UNLIKELY(!korb_to_index(lv, &len))) {   /* coerce length via #to_int */
            RESULT cr = korb_coerce_to_int(c, slots, &lv);
            if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
            { RESULT icr = korb_str_idx_conv(c, slots, lv, &len); if (UNLIKELY(icr.state != KORB_NORMAL)) return icr; }
            s = SELF_STR;                           /* re-read after dispatch */
        }
        if (len < 0 || i < 0) return RESULT_OK(KORB_NIL);
        if (len > (korb_sword_t)s->len) len = (korb_sword_t)s->len;
        uint32_t bs = s->len, es = s->len;
        if (i <= (korb_sword_t)s->len) bs = BOFF(i);
        if (bs < s->len) es = STEP(bs, len);
        else if (i > (korb_sword_t)korb_span_ncp(c, s, XENC, &ncp_cache)) return RESULT_OK(KORB_NIL);
                                                                      /* i == ncp → "" at the end */
        return korb_str_slice_new(c, slots, self, bs, es - bs);
    }
    if (i < 0 || i > (korb_sword_t)s->len) return RESULT_OK(KORB_NIL);   /* single codepoint */
    const uint32_t bs = BOFF(i);
    if (bs >= s->len) return RESULT_OK(KORB_NIL);                        /* i >= ncp */
    const uint32_t es = STEP(bs, 1);
    return korb_str_slice_new(c, slots, self, bs, es - bs);
    #undef STEP
    #undef BOFF
    #undef XENC
}

static uint32_t korb_utf8_decode(const char *p, uint32_t avail, uint32_t *clen) {
    unsigned char b0 = (unsigned char)p[0]; uint32_t cp, cl;
    if (b0 < 0x80)        { *clen = 1; return b0; }
    else if ((b0 & 0xE0) == 0xC0) { cp = b0 & 0x1F; cl = 2; }
    else if ((b0 & 0xF0) == 0xE0) { cp = b0 & 0x0F; cl = 3; }
    else                  { cp = b0 & 0x07; cl = 4; }
    for (uint32_t k = 1; k < cl && k < avail; k++) cp = (cp << 6) | ((unsigned char)p[k] & 0x3F);
    *clen = cl; return cp;
}
/* forward decls: each_* without a block returns an Enumerator over the sibling
 * array (defined later in this TU). */
static RESULT korb_m_str_chars(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_str_codepoints(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_str_codepoints_enum(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_str_bytes(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_m_str_lines(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static RESULT korb_enum_new(CTX *c, korb_value *slots, korb_value vals, korb_value desc);          /* enumerator.c (included later) */
static RESULT korb_enum_desc(CTX *c, korb_value *slots, korb_value recv, const char *meth);
static RESULT korb_enum_desc_args(CTX *c, korb_value *slots, korb_value recv, const char *meth, korb_slice args);   /* enumerator.c */
/* build an Enumerator over `arr_fn(self)` labelled `name`. */
static RESULT korb_enum_each_like(CTX *c, const RESULT er, const korb_value recv);   /* fwd (enumerator.c) */
static RESULT korb_str_each_enum(CTX *c, korb_value *slots, korb_ref self,
                                 RESULT (*arr_fn)(CTX *, korb_value *, korb_ref, korb_slice), const char *name, korb_slice a) {
    (void)arr_fn;   /* CRuby checks the arguments (each_line) when the Enumerator runs, and reads the string then */
    const uint32_t argc = KORB_SLICE_LEN(a);
    slots[0] = KORB_REF_GET(self); slots[1] = ID2SYM(korb_intern(c->vm, name, (uint32_t)strlen(name)));
    for (uint32_t i = 0; i < argc; i++) slots[2 + i] = KORB_SLICE_GET(a, i);
    return korb_send(c, slots + 2 + argc, korb_intern_lit(c->vm, "__str_enum", 10), 0, 1 + argc);
}
static RESULT korb_m_str_each_codepoint(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) {
        const korb_value v = KORB_REF_GET(self);
        if (UNLIKELY(!korb_str_enc_valid(c->vm, VAL2STR(v), KORB_STR_ENC(v)) && KORB_STR_ENC(v) != KORB_ENC_USASCII)) {   /* made fine, raises when run (CRuby) */
            slots[0] = v; slots[1] = ID2SYM(korb_intern_lit(c->vm, "each_codepoint", 14));
            return korb_send(c, slots + 2, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1);
        }
        return korb_str_each_enum(c, slots, self, korb_m_str_codepoints_enum, "each_codepoint", a);
    }
    {   /* with a block CRuby validates the whole string before yielding */
        const korb_value v = KORB_REF_GET(self);
        const uint32_t enc = KORB_STR_ENC(v);
        if (UNLIKELY(!korb_str_enc_valid(c->vm, VAL2STR(v), enc) && enc != KORB_ENC_USASCII))   /* US-ASCII: the bytes */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, enc));
    }
    const uint32_t cenc = KORB_STR_ENC(KORB_REF_GET(self));
    const bool sb = KORB_ENC_SB(c->vm, cenc);   /* one byte = one codepoint */
    for (uint32_t pos = 0; ; ) {
        const KorbString *s = SELF_STR;
        if (pos >= s->len) break;
        uint32_t cl = 1, cp = (unsigned char)korb_str_ptr(s)[pos];
        if (!sb) {                              /* UTF-16/32, EUC-JP, ... as #codepoints does */
            if (LIKELY(cenc == KORB_ENC_UTF8)) cp = korb_utf8_decode(korb_str_ptr(s) + pos, s->len - pos, &cl);
            else cp = korb_enc_codepoint_at(c->vm, cenc, (const unsigned char *)korb_str_ptr(s), pos, s->len, &cl);
        }
        korb_value cv = LONG2FIX(cp);
        RESULT r = korb_block_yield(c, slots, block, def_env, &cv, 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        pos += cl;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* String#succ: increment rightmost alphanumeric run with carry; if none, byte++
 * on the last char. Carry out of the leftmost alnum prepends '1'/'a'/'A'. */
/* Byte length of the well-formed UTF-8 character at p, 0 when it is not one. */
static uint32_t korb_utf8_valid_len(const unsigned char *const p, const uint32_t avail) {
    const unsigned char c0 = p[0];
    if (c0 < 0x80) return 1;
    const uint32_t need = (c0 & 0xE0) == 0xC0 ? 2 : (c0 & 0xF0) == 0xE0 ? 3 : (c0 & 0xF8) == 0xF0 ? 4 : 0;
    if (need == 0 || need > avail) return 0;
    for (uint32_t k = 1; k < need; k++) if ((p[k] & 0xC0) != 0x80) return 0;
    const unsigned char c1 = p[1];
    if (need == 2) return c0 >= 0xC2 ? 2 : 0;
    if (need == 3) return (!(c0 == 0xE0 && c1 < 0xA0) && !(c0 == 0xED && c1 >= 0xA0)) ? 3 : 0;
    return (c0 <= 0xF4 && !(c0 == 0xF0 && c1 < 0x90) && !(c0 == 0xF4 && c1 > 0x8F)) ? 4 : 0;
}
/* ---- String#succ on UTF-8: CRuby's str_succ / enc_succ_alnum_char, with Onigmo's Unicode alpha / digit */
#include "unicode_alnum.h"
static bool korb_uc_range_has(const uint32_t (*const t)[2], const uint32_t n, const uint32_t cp) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        const uint32_t m = lo + (hi - lo) / 2;
        if (cp < t[m][0]) hi = m; else if (cp > t[m][1]) lo = m + 1; else return true;
    }
    return false;
}
static int korb_u8_ctype(const uint32_t cp) {          /* 1 digit, 2 alpha, 0 neither (DIGIT is asked first) */
    if (cp < 0x80) return (cp >= '0' && cp <= '9') ? 1 : ((cp | 0x20) >= 'a' && (cp | 0x20) <= 'z') ? 2 : 0;
    if (korb_uc_range_has(korb_uc_digit, sizeof korb_uc_digit / sizeof korb_uc_digit[0], cp)) return 1;
    return korb_uc_range_has(korb_uc_alpha, sizeof korb_uc_alpha / sizeof korb_uc_alpha[0], cp) ? 2 : 0;
}
enum { KORB_NB_NOT = 0, KORB_NB_FOUND, KORB_NB_WRAPPED };
static const uint32_t korb_u8_lo[5] = { 0, 0x00, 0x80, 0x800, 0x10000 }, korb_u8_hi[5] = { 0, 0x7F, 0x7FF, 0xFFFF, 0x10FFFF };
/* enc_succ_char / enc_pred_char: the neighbour of the same byte length (surrogates skipped), wrapping at the ends */
static int korb_u8_succ_cp(uint32_t *const cp, const uint32_t len) {
    uint32_t v = *cp + 1;
    if (v >= 0xD800 && v <= 0xDFFF) v = 0xE000;
    if (v > korb_u8_hi[len]) { *cp = korb_u8_lo[len]; return KORB_NB_WRAPPED; }
    *cp = v; return KORB_NB_FOUND;
}
static int korb_u8_pred_cp(uint32_t *const cp, const uint32_t len) {
    if (*cp <= korb_u8_lo[len]) return KORB_NB_WRAPPED;
    uint32_t v = *cp - 1;
    if (v >= 0xD800 && v <= 0xDFFF) v = 0xD7FF;
    *cp = v; return KORB_NB_FOUND;
}
static int korb_u8_succ_alnum(uint32_t *const cp, const uint32_t len, uint32_t *const carry) {
    const int ct = korb_u8_ctype(*cp);
    if (ct == 0) return KORB_NB_NOT;
    const uint32_t save = *cp;
    for (int t = 0; t <= 1; t++)                       /* max_gaps = 1: skips U+03A2 between the Greek capitals */
        if (korb_u8_succ_cp(cp, len) == KORB_NB_FOUND && korb_u8_ctype(*cp) == ct) return KORB_NB_FOUND;
    *cp = save;
    uint32_t range = 1;                                /* wrap to the first of this run of the same kind */
    for (;;) {
        const uint32_t s2 = *cp;
        if (korb_u8_pred_cp(cp, len) != KORB_NB_FOUND || korb_u8_ctype(*cp) != ct) { *cp = s2; break; }
        range++;
    }
    if (range == 1) return KORB_NB_NOT;
    *carry = *cp;
    if (ct == 1) korb_u8_succ_cp(carry, len);          /* a digit run carries its "1" */
    return KORB_NB_WRAPPED;
}
static RESULT korb_u8_str_succ(CTX *c, korb_value *slots, korb_ref self) {
    const KorbString *const s0 = VAL2STR(KORB_REF_GET(self));
    const uint32_t n = s0->len;
    char *const buf = malloc((size_t)n * 2 + 8);       /* n bytes, then up to 4 of carry */
    uint32_t *const st = malloc(sizeof(uint32_t) * (2 * (size_t)n + 1));
    if (!buf || !st) abort();
    memcpy(buf, korb_str_ptr(s0), n);
    uint32_t *const ln = st + n, nch = 0;
    for (uint32_t i = 0; i < n; ) {                    /* characters; a broken byte is a 1-byte non-character */
        const uint32_t l = korb_utf8_valid_len((const unsigned char *)buf + i, n - i);
        st[nch] = i; ln[nch++] = l; i += l ? l : 1;
    }
    char carry[4] = { 1, 0, 0, 0 }; uint32_t carry_len = 1, carry_pos = 0;
    int neighbor = KORB_NB_FOUND; int32_t last_alnum = -1; bool found = false, done = false;
    for (uint32_t k = nch; k-- > 0 && !done; ) {
        if (neighbor == KORB_NB_NOT && last_alnum >= 0) {   /* a run of letters and one of digits do not carry into each other */
            const unsigned char la = (unsigned char)buf[st[last_alnum]], b = (unsigned char)buf[st[k]];
            const bool la_al = (la | 0x20) >= 'a' && (la | 0x20) <= 'z', la_dg = la >= '0' && la <= '9';
            const bool b_al = (b | 0x20) >= 'a' && (b | 0x20) <= 'z', b_dg = b >= '0' && b <= '9';
            if (la_al ? b_dg : la_dg ? b_al : false) break;
        }
        if (ln[k] == 0) continue;
        uint32_t cl, cp = korb_utf8_decode(buf + st[k], ln[k], &cl), cy = 0;
        neighbor = korb_u8_succ_alnum(&cp, ln[k], &cy);
        if (neighbor == KORB_NB_NOT) continue;
        (void)korb_utf8_encode(cp, buf + st[k]);
        if (neighbor == KORB_NB_FOUND) { done = true; break; }
        last_alnum = (int32_t)k; found = true;
        carry_pos = st[k]; carry_len = korb_utf8_encode(cy, carry);
    }
    if (!done && !found) {                              /* no alnum: step the last character itself, carrying left */
        for (uint32_t k = nch; k-- > 0; ) {
            if (ln[k] == 0) continue;
            uint32_t cl, cp = korb_utf8_decode(buf + st[k], ln[k], &cl);
            const int r = korb_u8_succ_cp(&cp, ln[k]);
            (void)korb_utf8_encode(cp, buf + st[k]);
            if (r == KORB_NB_FOUND) { done = true; break; }
            carry_pos = st[k];
        }
    }
    uint32_t outn = n;
    if (!done) {                                        /* insert the carry */
        memmove(buf + carry_pos + carry_len, buf + carry_pos, n - carry_pos);
        memcpy(buf + carry_pos, carry, carry_len);
        outn = n + carry_len;
    }
    free(st);
    const RESULT r = korb_str_new(c, slots, buf, outn);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_STR_ENC(KORB_REF_GET(self)));
    return r;
}
static RESULT korb_tc_convert(CTX *c, korb_value *slots, korb_value src, const char *fromb, const char *tob, bool *ok);   /* transcode.c */
/* ---- String#succ outside UTF-8: CRuby's str_succ / enc_succ_alnum_char / enc_succ_char / enc_pred_char,
 * with the encoding's precise_mbclen, left_adjust_char_head and ctype */
enum { KES_SB, KES_ASCII, KES_MB, KES_W2, KES_W4, KES_U8 };
struct korb_esucc {
    int kind;
    korb_mb_t mb;
    bool be, cesu;
    const uint32_t *heads; uint32_t nheads;      /* KES_MB: the character heads, scanned forward */
    uint8_t sbct[256];                           /* KES_SB: ctype by byte (0 none, 1 digit, 2 alpha) */
};
#include "enc_sb_alpha.h"
static void korb_enc_sb_ctype_fill(const struct korb_vm *const vm, const uint32_t enc, uint8_t *const tbl) {
    const char *const nm = korb_enc_name_of(vm, enc);
    for (size_t i = 0; i < sizeof korb_enc_sb_alpha_tab / sizeof korb_enc_sb_alpha_tab[0]; i++) {
        if (strcasecmp(nm, korb_enc_sb_alpha_tab[i].name) != 0) continue;
        for (uint32_t k = 0; k < 0x80; k++) tbl[0x80 + k] = (korb_enc_sb_alpha_tab[i].alpha[k / 8] >> (k % 8)) & 1 ? 2 : 0;
        return;
    }
}
static uint32_t korb_es_u16(const struct korb_esucc *const e, const unsigned char *const p) {
    return e->be ? ((uint32_t)p[0] << 8 | p[1]) : ((uint32_t)p[1] << 8 | p[0]);
}
static uint32_t korb_es_u32(const struct korb_esucc *const e, const unsigned char *const p) {
    return e->be ? ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3])
                 : ((uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]);
}
/* Onigmo's UTF-8 / CESU-8 state tables: > 0 a character, 0 more bytes needed, -1 invalid */
static int korb_es_u8_precise(const bool cesu, const unsigned char *const p, const uint32_t len) {
    const unsigned char b0 = p[0];
    if (b0 < 0x80) return 1;
    uint32_t need; unsigned char lo1 = 0x80, hi1 = 0xBF;
    if (b0 >= 0xC2 && b0 <= 0xDF) need = 2;
    else if (b0 >= 0xE0 && b0 <= 0xEF) { need = 3; if (b0 == 0xE0) lo1 = 0xA0; else if (b0 == 0xED) hi1 = cesu ? 0xAF : 0x9F; }
    else if (!cesu && b0 >= 0xF0 && b0 <= 0xF4) { need = 4; if (b0 == 0xF0) lo1 = 0x90; else if (b0 == 0xF4) hi1 = 0x8F; }
    else return -1;
    for (uint32_t k = 1; k < need; k++) {
        if (k >= len) return 0;
        if (p[k] < (k == 1 ? lo1 : 0x80) || p[k] > (k == 1 ? hi1 : 0xBF)) return -1;
    }
    if (!(cesu && b0 == 0xED && p[1] >= 0xA0)) return (int)need;
    static const unsigned char lo[3] = { 0xED, 0xB0, 0x80 }, hi[3] = { 0xED, 0xBF, 0xBF };   /* a high surrogate takes a low one */
    for (uint32_t k = 3; k < 6; k++) {
        if (k >= len) return 0;
        if (p[k] < lo[k - 3] || p[k] > hi[k - 3]) return -1;
    }
    return 6;
}
static int korb_es_precise(const struct korb_esucc *const e, const unsigned char *const p, const uint32_t len) {
    if (len == 0) return 0;
    switch (e->kind) {
    case KES_SB: return 1;
    case KES_ASCII: return p[0] < 0x80 ? 1 : -1;
    case KES_MB: return korb_mb_precise(e->mb, p, len);
    case KES_W2: {
        if (len < 2) return 0;
        const uint32_t hi = korb_es_u16(e, p);
        if (hi >= 0xDC00 && hi <= 0xDFFF) return -1;
        if (hi < 0xD800 || hi > 0xDBFF) return 2;
        if (len < 4) return 0;
        const uint32_t lo = korb_es_u16(e, p + 2);
        return (lo >= 0xDC00 && lo <= 0xDFFF) ? 4 : -1;
    }
    case KES_W4: {
        if (len < 4) return 0;
        const uint32_t v = korb_es_u32(e, p);
        return (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) ? -1 : 4;
    }
    default: return korb_es_u8_precise(e->cesu, p, len);
    }
}
/* the scalar of a well-formed character of a Unicode encoding */
static uint32_t korb_es_scalar(const struct korb_esucc *const e, const unsigned char *const p, const uint32_t len) {
    if (e->kind == KES_W2) {
        const uint32_t hi = korb_es_u16(e, p);
        return len == 4 ? 0x10000u + ((hi - 0xD800u) << 10) + (korb_es_u16(e, p + 2) - 0xDC00u) : hi;
    }
    if (e->kind == KES_W4) return korb_es_u32(e, p);
    if (len == 6) {
        const uint32_t hi = 0xD000u | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3Fu), lo = 0xD000u | ((uint32_t)(p[4] & 0x3F) << 6) | (p[5] & 0x3Fu);
        return 0x10000u + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
    }
    uint32_t cl;
    return korb_utf8_decode((const char *)p, len, &cl);
}
static int korb_es_ctype(const struct korb_esucc *const e, const unsigned char *const p, const uint32_t len) {
    switch (e->kind) {
    case KES_SB: return e->sbct[p[0]];
    case KES_ASCII: case KES_MB: return len == 1 && p[0] < 0x80 ? korb_u8_ctype(p[0]) : 0;   /* a multi-byte character is no alnum (Onigmo) */
    default: return korb_u8_ctype(korb_es_scalar(e, p, len));
    }
}
/* UTF-16 / UTF-32: rb_enc_code_to_mbclen and rb_enc_mbcput */
static int korb_es_code_len(const struct korb_esucc *const e, const uint32_t v) {
    if (e->kind == KES_W4) return 4;
    return v > 0x10FFFF ? -1 : v > 0xFFFF ? 4 : 2;
}
static void korb_es_put16(const struct korb_esucc *const e, const uint32_t v, unsigned char *const p) {
    if (e->be) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; } else { p[1] = (unsigned char)(v >> 8); p[0] = (unsigned char)v; }
}
static void korb_es_put(const struct korb_esucc *const e, const uint32_t v, unsigned char *const p) {
    if (e->kind == KES_W4) {
        for (int k = 0; k < 4; k++) p[e->be ? k : 3 - k] = (unsigned char)(v >> (24 - 8 * k));
    } else if (v > 0xFFFF) {
        korb_es_put16(e, 0xD800u + ((v - 0x10000u) >> 10), p);
        korb_es_put16(e, 0xDC00u + ((v - 0x10000u) & 0x3FFu), p + 2);
    } else korb_es_put16(e, v, p);
}
/* enc_succ_char (dir 1) / enc_pred_char (dir -1) */
static int korb_es_step(const struct korb_esucc *const e, unsigned char *const p, const uint32_t len, const int dir) {
    if (e->kind == KES_W2 || e->kind == KES_W4) {
        if (korb_es_precise(e, p, len) <= 0) return KORB_NB_NOT;
        uint32_t v = korb_es_scalar(e, p, len);
        if (dir < 0 && v == 0) return KORB_NB_NOT;
        v = dir > 0 ? v + 1 : v - 1;
        const int l = korb_es_code_len(e, v);
        if (l != (int)len) return KORB_NB_WRAPPED;
        korb_es_put(e, v, p);
        return korb_es_precise(e, p, len) > 0 ? KORB_NB_FOUND : KORB_NB_NOT;
    }
    const unsigned char edge = dir > 0 ? 0xff : 0x00, fill = dir > 0 ? 0x00 : 0xff;
    for (;;) {
        int i;
        for (i = (int)len - 1; i >= 0 && p[i] == edge; i--) p[i] = fill;
        if (i < 0) return KORB_NB_WRAPPED;
        p[i] = (unsigned char)(p[i] + dir);
        const int l = korb_es_precise(e, p, len);
        if (l > 0) {
            if ((uint32_t)l == len) return KORB_NB_FOUND;
            memset(p + l, edge, len - (uint32_t)l);
        }
        if (l < 0 && i < (int)len - 1) {
            uint32_t len2;
            for (len2 = len - 1; len2 > 0; len2--) if (korb_es_precise(e, p, len2) >= 0) break;
            memset(p + len2 + 1, edge, len - (len2 + 1));
        }
    }
}
static int korb_es_succ_alnum(const struct korb_esucc *const e, unsigned char *const p, const uint32_t len, unsigned char *const carry) {
    const int ct = korb_es_ctype(e, p, len);
    if (ct == 0) return KORB_NB_NOT;
    unsigned char save[8];
    memcpy(save, p, len);
    for (int t = 0; t <= 1; t++)                       /* max_gaps = 1 */
        if (korb_es_step(e, p, len, 1) == KORB_NB_FOUND && korb_es_ctype(e, p, len) == ct) return KORB_NB_FOUND;
    memcpy(p, save, len);
    uint32_t range = 1;                                /* wrap to the first of this run of the same kind */
    for (;;) {
        memcpy(save, p, len);
        if (korb_es_step(e, p, len, -1) != KORB_NB_FOUND || korb_es_ctype(e, p, len) != ct) { memcpy(p, save, len); break; }
        range++;
    }
    if (range == 1) return KORB_NB_NOT;
    memcpy(carry, p, len);
    if (ct == 1) (void)korb_es_step(e, carry, len, 1);   /* a digit run carries its "1" */
    return KORB_NB_WRAPPED;
}
/* rb_enc_prev_char: the head of the character before s, -1 at the start */
static int64_t korb_es_prev(const struct korb_esucc *const e, const unsigned char *const b, const uint32_t n, const int64_t s) {
    if (s <= 0) return -1;
    int64_t p = s - 1;
    switch (e->kind) {
    case KES_MB: {
        uint32_t lo = 0, hi = e->nheads;               /* the last head below s */
        while (lo < hi) { const uint32_t m = lo + (hi - lo) / 2; if ((int64_t)e->heads[m] < s) lo = m + 1; else hi = m; }
        return lo ? (int64_t)e->heads[lo - 1] : -1;
    }
    case KES_W2: {
        if (p % 2 == 1) p--;
        const unsigned char second = e->be ? b[p] : (p + 1 < (int64_t)n ? b[p + 1] : 0);
        const unsigned char first = p >= 2 ? (e->be ? b[p - 2] : b[p - 1]) : 0;
        if ((second & 0xFC) == 0xDC && p > 1 && (first & 0xFC) == 0xD8) p -= 2;
        return p;
    }
    case KES_W4: return p - p % 4;
    case KES_U8:
        while (p > 0 && (b[p] & 0xC0) == 0x80) p--;
        if (e->cesu && b[p] == 0xED && p + 1 < (int64_t)n && (b[p + 1] & 0xF0) == 0xB0 && p >= 3 && b[p - 3] == 0xED && (b[p - 2] & 0xF0) == 0xA0) p -= 3;
        return p;
    default: return p;
    }
}
static __attribute__((noinline, cold)) RESULT korb_enc_str_succ(CTX *c, korb_value *slots, korb_ref self) {
    const struct korb_vm *const vm = c->vm;
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    const KorbString *const s0 = VAL2STR(KORB_REF_GET(self));
    const uint32_t n = s0->len;
    unsigned char *const buf = malloc((size_t)n + 8);   /* the carry takes at most 6 bytes in front */
    uint32_t *const heads = malloc(sizeof(uint32_t) * ((size_t)n + 1));
    if (!buf || !heads) abort();
    memcpy(buf, korb_str_ptr(s0), n);
    struct korb_esucc e = { .kind = KES_SB, .heads = heads };
    bool be = true;
    const uint32_t unit = korb_enc_fixed_unit(vm, enc, &be);
    e.be = be;
    if (enc == KORB_ENC_USASCII) e.kind = KES_ASCII;
    else if (unit == 2) e.kind = KES_W2;
    else if (unit == 4) e.kind = KES_W4;
    else if (korb_enc_is_utf8_family(vm, enc)) { e.kind = KES_U8; e.cesu = strcasecmp(korb_enc_name_of(vm, enc), "CESU-8") == 0; }
    else if (!KORB_ENC_SB(vm, enc) && (e.mb = korb_enc_mb_of(vm, enc)) != 0) {
        e.kind = KES_MB;
        for (uint32_t i = 0; i < n; ) { heads[e.nheads++] = i; i += korb_mb_adv(e.mb, buf, i, n); }
    }
    if (e.kind == KES_SB) {
        for (uint32_t k = 0; k < 0x80; k++) e.sbct[k] = (uint8_t)korb_u8_ctype(k);
        memset(e.sbct + 0x80, 0, 0x80);
        if (enc != KORB_ENC_BINARY && korb_enc_ascii_compat(vm, enc)) korb_enc_sb_ctype_fill(vm, enc, e.sbct);   /* a dummy has ASCII's */
    }
    unsigned char carry[8] = { 1 };
    uint32_t carry_len = 1, carry_pos = 0;
    int neighbor = KORB_NB_FOUND;
    int64_t last_alnum = -1, s = n;
    bool found = false, done = false;
    while (!done && (s = korb_es_prev(&e, buf, n, s)) >= 0) {
        if (neighbor == KORB_NB_NOT && last_alnum >= 0) {   /* a run of letters and one of digits do not carry into each other */
            const int lt = buf[last_alnum] < 0x80 ? korb_u8_ctype(buf[last_alnum]) : 0, ct = buf[s] < 0x80 ? korb_u8_ctype(buf[s]) : 0;   /* ISALPHA / ISDIGIT */
            if (lt == 2 ? ct == 1 : lt == 1 ? ct == 2 : false) break;
        }
        const int l = korb_es_precise(&e, buf + s, n - (uint32_t)s);
        if (l <= 0) continue;
        neighbor = korb_es_succ_alnum(&e, buf + s, (uint32_t)l, carry);
        if (neighbor == KORB_NB_NOT) continue;
        if (neighbor == KORB_NB_FOUND) { done = true; break; }
        last_alnum = s; found = true;
        carry_pos = (uint32_t)s; carry_len = (uint32_t)l;
    }
    if (!done && !found) {                              /* no alnum: step the characters themselves, carrying left */
        s = n;
        while ((s = korb_es_prev(&e, buf, n, s)) >= 0) {
            const int l = korb_es_precise(&e, buf + s, n - (uint32_t)s);
            if (l <= 0) continue;
            unsigned char tmp[8];
            memcpy(tmp, buf + s, (uint32_t)l);
            const int r = korb_es_step(&e, tmp, (uint32_t)l, 1);
            if (r != KORB_NB_NOT) memcpy(buf + s, tmp, (uint32_t)l);
            if (r == KORB_NB_FOUND) { done = true; break; }
            if (korb_es_precise(&e, buf + s, (uint32_t)l) != l) (void)korb_es_step(&e, buf + s, (uint32_t)l, 1);   /* wrapped to \0…: the next valid one */
            if (!korb_enc_ascii_compat(vm, enc)) { memcpy(carry, buf + s, (uint32_t)l); carry_len = (uint32_t)l; }
            carry_pos = (uint32_t)s;
        }
    }
    uint32_t outn = n;
    if (!done) {
        memmove(buf + carry_pos + carry_len, buf + carry_pos, n - carry_pos);
        memcpy(buf + carry_pos, carry, carry_len);
        outn = n + carry_len;
    }
    free(heads);
    const RESULT r = korb_str_new(c, slots, (const char *)buf, outn);
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, enc);
    return r;
}
static RESULT korb_m_str_succ(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    const KorbString *s0 = VAL2STR(KORB_REF_GET(self));
    uint32_t n = s0->len;
    if (n == 0) return korb_str_slice_new(c, slots, self, 0, 0);   /* "" in the receiver's encoding */
    if (UNLIKELY(KORB_STR_ENC(KORB_REF_GET(self)) >= KORB_ENC_OTHER_MIN)
        && (!korb_str_bytes_ascii(KORB_REF_GET(self)) || !korb_enc_ascii_compat(c->vm, KORB_STR_ENC(KORB_REF_GET(self)))))
        return korb_enc_str_succ(c, slots, self);
    /* non-ASCII UTF-8: CRuby's Unicode-aware rule (7-bit strings keep the byte loop below, which agrees and is faster) */
    if (KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8 && !korb_str_bytes_ascii(KORB_REF_GET(self)))
        return korb_u8_str_succ(c, slots, self);
    char *buf = malloc(n + 2); memcpy(buf, korb_str_ptr(s0), n);
    bool has_alnum = false;
    for (uint32_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)buf[i];
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) { has_alnum = true; break; }
    }
    char carry_ch = 0;
    uint32_t insert_pos = 0;     /* where a carry-out digit is inserted (just before the leftmost carried alnum) */
    bool has_invalid = false;                     /* the char-level rule below only for broken UTF-8 (CRuby's full
                                                   * rb_str_succ also uses Unicode alnum, not ported: todo) */
    if (!has_alnum && KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8)
        for (uint32_t i = 0; i < n && !has_invalid; ) {
            const uint32_t cl = korb_utf8_valid_len((const unsigned char *)buf + i, n - i);
            if (cl) i += cl; else has_invalid = true;
        }
    if (!has_alnum && (has_invalid || KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_UTF8)) {   /* character-wise for any UTF-8 */
        /* CRuby's enc_succ_char: the rightmost valid character steps within its
         * own byte length, wrapping to the smallest one and carrying left; invalid
         * bytes stay as they are; no valid character left → "\x01" in front. */
        static const uint32_t lo_cp[5] = { 0, 0x00, 0x80, 0x800, 0x10000 }, hi_cp[5] = { 0, 0x7F, 0x7FF, 0xFFFF, 0x10FFFF };
        uint32_t *const starts = malloc(sizeof(uint32_t) * 2 * n), *const lens = starts + n, nch = 0;
        if (!starts) abort();
        for (uint32_t i = 0; i < n; ) {
            uint32_t cl = korb_utf8_valid_len((const unsigned char *)buf + i, n - i);
            if (cl) { starts[nch] = i; lens[nch++] = cl; i += cl; } else i++;
        }
        bool carry = true;
        for (uint32_t k = nch; k-- > 0 && carry; ) {
            uint32_t cl = 1, cp = korb_utf8_decode(buf + starts[k], lens[k], &cl);
            cp++;
            if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xE000;
            carry = cp > hi_cp[lens[k]];
            if (carry) cp = lo_cp[lens[k]];
            char enc8[4]; (void)korb_utf8_encode(cp, enc8);
            memcpy(buf + starts[k], enc8, lens[k]);
        }
        free(starts);
        if (carry) carry_ch = 0x01;              /* inserted at 0 below */
    } else if (!has_alnum) {
        const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
        if (UNLIKELY(enc == KORB_ENC_USASCII ? !korb_str_bytes_ascii(KORB_REF_GET(self)) : enc >= KORB_ENC_OTHER_MIN && !KORB_ENC_SB(c->vm, enc))) {
            free(buf);                                  /* bytes over 0x7F are no characters of US-ASCII; "\x7F" of EUC-JP wraps */
            return korb_enc_str_succ(c, slots, self);
        }
        const unsigned char top =KORB_STR_ENC(KORB_REF_GET(self)) == KORB_ENC_USASCII ? 0x7F : 0xFF;   /* US-ASCII ends at 0x7F */
        for (int i = (int)n - 1; i >= 0; i--) {
            unsigned char ch = (unsigned char)buf[i];
            if (ch == top) { buf[i] = 0x00; if (i == 0) carry_ch = 0x01; }
            else { buf[i] = (char)(ch + 1); break; }
        }
    } else {
        int i = (int)n - 1;
        for (;;) {
            unsigned char ch = (unsigned char)buf[i];
            bool carried = false;
            if (ch >= '0' && ch <= '9')      { if (ch == '9') { buf[i] = '0'; carry_ch = '1'; carried = true; } else buf[i] = (char)(ch + 1); }
            else if (ch >= 'a' && ch <= 'z') { if (ch == 'z') { buf[i] = 'a'; carry_ch = 'a'; carried = true; } else buf[i] = (char)(ch + 1); }
            else if (ch >= 'A' && ch <= 'Z') { if (ch == 'Z') { buf[i] = 'A'; carry_ch = 'A'; carried = true; } else buf[i] = (char)(ch + 1); }
            else { i--; if (i < 0) break; else continue; }
            if (!carried) break;
            int j = i - 1;
            bool skipped = false;                            /* crossed a non-alnum on the way left */
            while (j >= 0) {
                unsigned char cj = (unsigned char)buf[j];
                if ((cj>='0'&&cj<='9')||(cj>='a'&&cj<='z')||(cj>='A'&&cj<='Z')) break;
                skipped = true; j--;
            }
            if (j < 0) { insert_pos = (uint32_t)i; break; }   /* carry out → insert before leftmost alnum */
            /* A carry crosses a separator only into the SAME kind of character:
             * `"Collision_9".succ` is `"Collision_10"`, not `"Collisioo_0"`
             * (CRuby stops at the letter/digit change and grows the run). */
            if (skipped && ((buf[i] >= '0' && buf[i] <= '9') != (buf[j] >= '0' && buf[j] <= '9'))) {
                insert_pos = (uint32_t)i; break;
            }
            i = j; carry_ch = 0;
        }
    }
    RESULT r;
    if (carry_ch) {                                 /* insert carry digit at insert_pos (0 for the byte path) */
        char *out = malloc(n + 1);
        memcpy(out, buf, insert_pos);
        out[insert_pos] = carry_ch;
        memcpy(out + insert_pos + 1, buf + insert_pos, n - insert_pos);
        r = korb_str_new(c, slots, out, n + 1); free(out);
    } else {
        r = korb_str_new(c, slots, buf, n);
    }
    free(buf);
    if (LIKELY(r.state == KORB_NORMAL)) KORB_STR_ENC_SET(r.value, KORB_STR_ENC(KORB_REF_GET(self)));   /* succ preserves encoding */
    return r;
}
/* In-place mutate self from a computed new-string `newr`.  nil_if_unchanged:
 * return nil when the content is identical (tr!/sub! style); else return self
 * (succ! style).  The new string is rooted across the rewrite. */
static RESULT korb_str_bang_from(CTX *c, korb_value *slots, korb_ref self, RESULT newr, bool nil_if_unchanged) {
    if (UNLIKELY(newr.state != KORB_NORMAL)) return newr;
    slots[0] = newr.value;
    const KorbString *ns = VAL2STR(slots[0]), *os = VAL2STR(KORB_REF_GET(self));
    if (nil_if_unchanged && ns->len == os->len &&
        (ns->len == 0 || memcmp(korb_str_ptr(ns), korb_str_ptr(os), ns->len) == 0))
        return RESULT_OK(KORB_NIL);
    korb_str_set_len(VAL2STR(KORB_REF_GET(self)), 0);
    return korb_str_append_str(c, slots + 1, self, KORB_REF_AT(&slots[0]));
}
static RESULT korb_m_str_succ_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    KORB_STR_MODIFY(c, slots, self);
    return korb_str_bang_from(c, slots, self, korb_m_str_succ(c, slots, self, a), false);
}
/* tr!/tr_s! return nil only when NO source char matched the from-set; a
 * translation that maps chars to themselves (e.g. "a".tr!("a","a")) still
 * counts as a change and returns self.  So detect "any match" rather than
 * comparing the byte content before/after. */
static bool korb_str_tr_matched(korb_ref self, korb_value fv) {
    if (!KORB_STRING_P(fv)) return false;
    const KorbString *fs = VAL2STR(fv);
    bool neg = fs->len > 1 && korb_str_ptr(fs)[0] == '^';   /* a lone "^" is the literal char, not a complement */
    unsigned char fromx[512];
    uint32_t fn = korb_tr_expand(korb_str_ptr(fs) + (neg ? 1 : 0), fs->len - (neg ? 1u : 0u), fromx, 512);
    const KorbString *s = VAL2STR(KORB_REF_GET(self));
    for (uint32_t i = 0; i < s->len; i++) {
        unsigned char ch = (unsigned char)korb_str_ptr(s)[i];
        int idx = -1;
        for (uint32_t k = 0; k < fn; k++) if (fromx[k] == ch) { idx = (int)k; break; }
        if (neg ? (idx < 0) : (idx >= 0)) return true;
    }
    return false;
}
/* tr! / tr_s! (two sets): convert a #to_str `from` once here so the "did anything match" test sees the String. */
static RESULT korb_tr_bang_two(CTX *c, korb_value *slots, korb_ref self, korb_slice a, RESULT (*const fn)(CTX *, korb_value *, korb_ref, korb_slice)) {
    korb_slice ea = a;
    const korb_value f0 = KORB_SLICE_GET(a, 0);
    if (KORB_SLICE_LEN(a) == 2 && !KORB_STRING_P(f0) && KORB_OBJECT_P(f0) && !KORB_HASH_P(f0)) {
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        slots[0] = f0;                                    /* the receiver sits at base[-1] of the calls below */
        if (korb_responds_to_coerce(c, slots + 1, slots[0], to_str)) {
            const RESULT r = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            if (UNLIKELY(!KORB_STRING_P(r.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], r.value, "String", "to_str");
            slots[0] = r.value;
        }
        slots[1] = KORB_SLICE_GET(a, 1);
        ea = KORB_SLICE_MAKE(&slots[0], 2);
        const bool matched = korb_str_tr_matched(self, slots[0]);
        const RESULT tr = korb_str_bang_from(c, slots + 2, self, fn(c, slots + 2, self, ea), false);
        if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
        return RESULT_OK(matched ? KORB_REF_GET(self) : KORB_NIL);
    }
    const bool matched = korb_str_tr_matched(self, f0);
    const RESULT tr = korb_str_bang_from(c, slots, self, fn(c, slots, self, ea), false);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    return RESULT_OK(matched ? KORB_REF_GET(self) : KORB_NIL);
}
static RESULT korb_m_str_tr_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len == 0 && KORB_SLICE_LEN(a) == 2)) {   /* tr_trans: args checked, then nil before the frozen check */
        CHECK(korb_m_str_tr(c, slots, self, a));
        return RESULT_OK(KORB_NIL);
    }
    KORB_STR_MODIFY(c, slots, self);
    KORB_STR_WIDE_TR("tr!");
    if (KORB_SLICE_LEN(a) == 1) {                       /* Ruby 4.1 hash form */
        if (UNLIKELY(!KORB_HASH_P(KORB_SLICE_GET(a, 0))))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "wrong argument type %s (expected Hash)",
                              korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
        korb_value out = KORB_NIL; bool changed = false;
        CHECK(korb_str_tr_hash(c, slots, self, KORB_SLICE_GET(a, 0), &out, &changed));
        if (!changed) return RESULT_OK(KORB_NIL);        /* CRuby leaves the receiver alone */
        const uint32_t renc = KORB_STR_ENC(out);         /* the combined encoding travels with the bytes */
        RESULT r = korb_str_bang_from(c, slots, self, RESULT_OK(out), false);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        KORB_STR_ENC_SET(KORB_REF_GET(self), renc);
        return RESULT_OK(KORB_REF_GET(self));
    }
    return korb_tr_bang_two(c, slots, self, a, korb_m_str_tr);
}
static RESULT korb_m_str_tr_s_bang(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (UNLIKELY(VAL2STR(KORB_REF_GET(self))->len == 0 && KORB_SLICE_LEN(a) == 2)) {   /* tr_trans: args checked, then nil before the frozen check */
        CHECK(korb_m_str_tr_s(c, slots, self, a));
        return RESULT_OK(KORB_NIL);
    }
    KORB_STR_MODIFY(c, slots, self);
    KORB_STR_WIDE_TR("tr_s!");
    return korb_tr_bang_two(c, slots, self, a, korb_m_str_tr_s);
}
/* the enumerator form must not raise at construction, so the check is a flag */
static RESULT korb_str_codepoints_impl(CTX *c, korb_value *slots, korb_ref self, bool check) {
    if (check) {                                      /* CRuby scans before yielding anything */
        const korb_value v = KORB_REF_GET(self);
        const uint32_t enc = KORB_STR_ENC(v);
        if (!korb_str_enc_valid(c->vm, VAL2STR(v), enc) && enc != KORB_ENC_USASCII)   /* US-ASCII: single_byte_optimizable, the bytes */
            return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid byte sequence in %s", korb_enc_name_of(c->vm, enc));
    }
    const uint32_t cenc = KORB_STR_ENC(KORB_REF_GET(self));
    const bool sb = KORB_ENC_SB(c->vm, cenc);   /* one byte = one codepoint */
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    for (uint32_t pos = 0; ; ) {
        const KorbString *s = VAL2STR(KORB_REF_GET(self));
        if (pos >= s->len) break;
        uint32_t cl = 1, cp = (unsigned char)korb_str_ptr(s)[pos];
        if (!sb) {
            if (LIKELY(cenc == KORB_ENC_UTF8)) cp = korb_utf8_decode(korb_str_ptr(s) + pos, s->len - pos, &cl);
            else cp = korb_enc_codepoint_at(c->vm, cenc, (const unsigned char *)korb_str_ptr(s), pos, s->len, &cl);
        }
        CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX(cp)));
        pos += cl;
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_str_codepoints(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_str_codepoints_impl(c, slots, self, true);
}
static RESULT korb_m_str_codepoints_enum(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_str_codepoints_impl(c, slots, self, false);
}
static RESULT korb_m_str_each_byte(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) return korb_str_each_enum(c, slots, self, korb_m_str_bytes, "each_byte", a);
    for (uint32_t pos = 0; ; pos++) {
        const KorbString *s = SELF_STR;
        if (pos >= s->len) break;
        korb_value bv = LONG2FIX((unsigned char)korb_str_ptr(s)[pos]);
        RESULT r = korb_block_yield(c, slots, block, def_env, &bv, 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_bytes(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a;
    uint32_t n = SELF_STR->len;
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, n)));
    for (uint32_t i = 0; i < n; i++)                  /* re-read self each push (buf may move) */
        CHECK(korb_ary_push_val(c, slots + 1, dst, LONG2FIX((unsigned char)korb_str_ptr(SELF_STR)[i])));
    return RESULT_OK(KORB_REF_GET(dst));
}
/* length of the line starting at pos, including the trailing '\n' if present. */
/* length of the line at `pos`, including the trailing separator `sep` (seplen
 * bytes; default "\n").  seplen 0 (paragraph "") falls back to "\n\n"-ish — we
 * approximate with "\n" runs; corpus only uses single-char seps and default. */
static uint32_t korb_str_line_len(const KorbString *s, uint32_t pos, const char *sep, uint32_t seplen) {
    if (seplen == 0) seplen = 1, sep = "\n";   /* treat "" like \n for our purposes */
    uint32_t e = pos;
    while (e < s->len) {
        if (e + seplen <= s->len && memcmp(korb_str_ptr(s) + e, sep, seplen) == 0) { e += seplen; break; }
        e++;
    }
    return e - pos;
}
/* One line/paragraph starting at pos.  Returns the yielded byte length (chomped if
 * requested); *adv = bytes to advance to the next start.  In paragraph mode
 * (seplen==0) a paragraph ends after the first "\n\n"; extra trailing newlines of
 * that run are skipped (advanced past) but not yielded. */
static uint32_t korb_str_line_span(const KorbString *s, uint32_t pos, const char *sep, uint32_t seplen, bool chomp, bool universal, uint32_t *adv) {
    if (seplen == 0) {                                     /* paragraph mode */
        const char *const d = korb_str_ptr(s);
        /* a line terminator is "\n" or "\r\n"; a paragraph ends after the
         * SECOND consecutive one, and the rest of the blank run is skipped. */
        #define KORB_TERM_END(k) ((d[(k)] == '\r' && (k) + 1 < s->len && d[(k) + 1] == '\n') ? (k) + 2                                   : (d[(k)] == '\n' ? (k) + 1 : 0))
        uint32_t end = 0;
        for (uint32_t i = pos; i < s->len; ) {
            const uint32_t t1 = KORB_TERM_END(i);
            if (t1 == 0) { i++; continue; }
            const uint32_t t2 = (t1 < s->len) ? KORB_TERM_END(t1) : 0;
            if (t2 != 0) { end = t2; break; }
            i = t1;
        }
        if (end == 0) { *adv = s->len - pos; return *adv; } /* last paragraph: rest of string (no run to chomp) */
        uint32_t rune = end;
        for (uint32_t t; rune < s->len && (t = KORB_TERM_END(rune)) != 0; ) rune = t;
        *adv = rune - pos;
        uint32_t yl = end - pos;
        if (chomp) while (yl > 0 && (d[pos + yl - 1] == '\n' || d[pos + yl - 1] == '\r')) yl--;
        #undef KORB_TERM_END
        return yl;
    }
    const uint32_t ll = korb_str_line_len(s, pos, sep, seplen);
    *adv = ll;
    if (chomp && ll >= seplen && memcmp(korb_str_ptr(s) + pos + ll - seplen, sep, seplen) == 0) {
        uint32_t yl = ll - seplen;                         /* with the default separator, chomp strips \r\n as a unit */
        if (universal && yl > 0 && korb_str_ptr(s)[pos + yl - 1] == '\r') yl--;
        return yl;
    }
    return ll;
}
/* no explicit separator and $/ == nil → the whole string is one line. */
/* the trailing Hash is chomp: only when passed as keywords; a braced or splatted Hash is positional */
static inline uint32_t korb_line_kw_p(const korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    return n >= 1 && korb_kwargs_hash_p(KORB_SLICE_GET(a, n - 1));
}
static bool __attribute__((noinline)) korb_line_sep_is_nil(CTX *c, korb_slice a) {   /* out of line as before w82a: keeps each_line / lines small */
    if (KORB_SLICE_LEN(a) > korb_line_kw_p(a))
        return KORB_SLICE_GET(a, 0) == KORB_NIL;
    return korb_const_get(c->vm, korb_intern_lit(c->vm, "$/", 2)) == KORB_NIL;
}
/* lines/each_line `chomp:` keyword (trailing Hash). */
static bool korb_line_chomp(CTX *c, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    if (korb_line_kw_p(a)) {
        const int32_t idx = korb_hash_find(VAL2HASH(KORB_SLICE_GET(a, n - 1)), ID2SYM(korb_intern_lit(c->vm, "chomp", 5)));
        if (idx >= 0) return KORB_TRUTHY(korb_hash_pairs(VAL2HASH(KORB_SLICE_GET(a, n - 1)))[2 * idx + 1]);
    }
    return false;
}
/* Coerce a non-String / non-nil line separator via #to_str (in place in `a`);
 * a Symbol or other non-convertible value → TypeError.  A trailing Hash is the
 * chomp: kwarg, not a separator, so it is left alone. */
/* an explicit String separator must be encoding-compatible with the receiver (rb_enc_check) */
static RESULT korb_line_sep_enc_check(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (KORB_SLICE_LEN(a) < 1 || !KORB_STRING_P(KORB_SLICE_GET(a, 0))) return RESULT_OK(KORB_NIL);
    uint32_t ce;
    if (UNLIKELY(!korb_str_enc_combine(c->vm, KORB_REF_GET(self), KORB_SLICE_GET(a, 0), &ce)))
        return korb_raise_enc_compat(c, slots, KORB_STR_ENC(KORB_REF_GET(self)), KORB_STR_ENC(KORB_SLICE_GET(a, 0)));
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_line_kw_check(CTX *c, korb_value *slots, korb_slice a) {
    if (korb_line_kw_p(a)) {   /* the keywords: only chomp: */
        const KorbHash *const hh = VAL2HASH(KORB_SLICE_GET(a, KORB_SLICE_LEN(a) - 1));
        const uint32_t cid = korb_intern_lit(c->vm, "chomp", 5);
        for (uint32_t i = 0; i < hh->len; i++) {
            const korb_value k = korb_hash_pairs(hh)[2 * i];
            if (SYMBOL_P(k) && SYM2ID(k) != cid) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "unknown keyword: %s", KORB_INSPECT_TMP(c, k));
        }
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_line_coerce_sep(CTX *c, korb_value *slots, korb_slice a) {
    if (KORB_SLICE_LEN(a) < 1) return RESULT_OK(KORB_NIL);
    CHECK(korb_line_kw_check(c, slots, a));
    if (KORB_SLICE_LEN(a) == korb_line_kw_p(a)) return RESULT_OK(KORB_NIL);
    korb_value s0 = KORB_SLICE_GET(a, 0);
    if (s0 == KORB_NIL || KORB_STRING_P(s0)) return RESULT_OK(KORB_NIL);
    const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
    if (KORB_OBJECT_P(s0) && korb_responds_to_coerce_p(c, slots, &s0, to_str)) {
        slots[0] = s0;                                   /* root receiver across the dispatch */
        RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
        if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
        if (LIKELY(KORB_STRING_P(sr.value))) { KORB_REF_SET(KORB_SLICE_REF(a, 0), sr.value); return RESULT_OK(KORB_NIL); }
        s0 = slots[0];                                   /* nil: the send may have moved it */
    }
    return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, s0));
}
/* CRuby converts the DEFAULT separator into the receiver's encoding before
 * searching (rb_str_enumerate_lines).  With a non-ASCII-compatible encoding that
 * turns "\n" into a sequence that does not occur in the subject — the dummy
 * UTF-16/32 forms even carry a BOM — and it is where an encoding with no
 * converter (UTF-7) reports Encoding::ConverterNotFoundError. */
/* The separator as a private String in slots[0] (the caller's may be mutated by the block), converted to an
 * ASCII-incompatible receiver's encoding when it came from $/ or the default; slots[1] keeps the source String
 * (KORB_NIL for the default) for the "string modified" check. */
/* $/ == rb_default_rs: CRuby's setter swaps in the default for any $/ equal to "\n" (rb_str_equal) */
static bool korb_line_default_rs_p(const struct korb_vm *vm, const korb_value rs) {
    const KorbString *const s = VAL2STR(rs);
    return s->len == 1 && korb_str_ptr(s)[0] == '\n' && korb_enc_ascii_compat(vm, KORB_STR_ENC(rs));
}
static RESULT korb_line_sep_str_slow(CTX *c, korb_value *slots, korb_ref self, korb_slice a);
static bool korb_line_sep_nl_p(const KorbString *const sep);
static RESULT korb_line_sep_str(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    slots[1] = KORB_NIL;
    if (KORB_SLICE_LEN(a) >= 1 && KORB_STRING_P(KORB_SLICE_GET(a, 0))) slots[1] = KORB_SLICE_GET(a, 0);
    else if (KORB_SLICE_LEN(a) == korb_line_kw_p(a)) {   /* no explicit sep → $/ */
        const korb_value rs = korb_const_get(c->vm, korb_intern_lit(c->vm, "$/", 2));
        if (KORB_STRING_P(rs)) slots[1] = rs;
    }
    if (slots[1] != KORB_NIL) slots[0] = UNWRAP(korb_str_slice_new(c, slots + 2, KORB_REF_AT(&slots[1]), 0, VAL2STR(slots[1])->len));
    else slots[0] = UNWRAP(korb_str_new(c, slots + 2, "\n", 1));
    if (LIKELY(korb_enc_ascii_compat(c->vm, KORB_STR_ENC(KORB_REF_GET(self))))
        && LIKELY(slots[1] == KORB_NIL || korb_line_sep_nl_p(VAL2STR(slots[1])))) return RESULT_OK(KORB_NIL);
    return korb_line_sep_str_slow(c, slots, self, a);
}
/* korb_line_sep_str past its common exits: a user's $/ is checked, the default converted for UTF-16 / 32 */
static RESULT __attribute__((noinline, cold)) korb_line_sep_str_slow(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (KORB_SLICE_LEN(a) >= 1 && KORB_STRING_P(KORB_SLICE_GET(a, 0))) return RESULT_OK(KORB_NIL);   /* checked by korb_line_sep_enc_check */
    if (slots[1] != KORB_NIL && !korb_line_default_rs_p(c->vm, slots[1])) {   /* a user's $/ is checked, not converted (rs != rb_default_rs) */
        uint32_t ce;
        if (VAL2STR(KORB_REF_GET(self))->len > 0 && !korb_str_enc_combine(c->vm, KORB_REF_GET(self), slots[1], &ce))
            return korb_raise_enc_compat(c, slots + 2, enc, KORB_STR_ENC(slots[1]));
        return RESULT_OK(KORB_NIL);
    }
    if (korb_enc_ascii_compat(c->vm, enc)) return RESULT_OK(KORB_NIL);
    const char *const en = korb_enc_name_of(c->vm, enc);
    slots[2] = slots[0];                                                          /* receiver */
    slots[3] = UNWRAP(korb_str_new(c, slots + 3, en, (uint32_t)strlen(en)));     /* argument */
    const RESULT r = korb_send(c, slots + 4, korb_intern_lit(c->vm, "encode", 6), 0, 1);
    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
    if (KORB_STRING_P(r.value)) slots[0] = r.value;
    return RESULT_OK(KORB_NIL);
}
/* String#lines / #each_line take no limit, unlike IO#each_line */
static RESULT __attribute__((noinline)) korb_str_lines_argc(CTX *c, korb_value *slots, korb_slice a) {
    const uint32_t n = KORB_SLICE_LEN(a);
    const uint32_t pos = n - korb_line_kw_p(a);
    if (UNLIKELY(pos > 1)) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..1)", pos);
    return RESULT_OK(KORB_NIL);
}
/* CRuby's enumerate_lines: a separator hit inside a character restarts the line at the next
 * character head, dropping the bytes before it.  true = skip to *np without yielding. */
/* korb_str_char_head_p with the characters counted from `base` (Onigmo's right_char_head(start, s)):
 * a legacy multi-byte encoding has no self-synchronising lead byte. */
static bool korb_str_char_head_from(const struct korb_vm *vm, korb_value sv, uint32_t base, uint32_t off) {
    const uint32_t enc = KORB_STR_ENC(sv);
    bool be = true;
    if (base == 0 || enc == KORB_ENC_UTF8 || KORB_ENC_SB(vm, enc) || korb_enc_fixed_unit(vm, enc, &be) != 0)
        return korb_str_char_head_p(vm, sv, off);
    const KorbString *const s = VAL2STR(sv);
    const unsigned char *const p = (const unsigned char *)korb_str_ptr(s);
    uint32_t pos = base;
    while (pos < off) {
        const uint32_t cl = korb_str_char_bytes(vm, enc, p, pos, s->len);
        pos += cl ? cl : 1;
    }
    return pos == off;
}
static bool korb_line_midchar_skip(const struct korb_vm *vm, korb_value sv, uint32_t pos, uint32_t ll,
                                   const char *const sep, const uint32_t seplen, uint32_t *const np) {
    const KorbString *const s = VAL2STR(sv);
    if (seplen == 0 || ll < seplen || KORB_ENC_SB(vm, KORB_STR_ENC(sv))) return false;
    if (KORB_STR_ENC(sv) == KORB_ENC_UTF8 && ((unsigned char)sep[0] & 0xC0) != 0x80) return false;   /* can't land mid-character */
    const uint32_t h = pos + ll - seplen;
    if (memcmp(korb_str_ptr(s) + h, sep, seplen) != 0 || korb_str_char_head_from(vm, sv, pos, h)) return false;
    uint32_t n = h + 1;
    while (n < s->len && !korb_str_char_head_from(vm, sv, pos, n)) n++;
    *np = n;
    return true;
}
static bool korb_line_sep_nl_p(const KorbString *const sep) { return sep->len == 1 && korb_str_ptr(sep)[0] == '\n'; }
static uint32_t korb_para_unit(const unsigned char *const d, const uint32_t k, const uint32_t w, const bool be) {
    uint32_t u = 0;
    for (uint32_t i = 0; i < w; i++) u |= (uint32_t)d[k + i] << (8 * (be ? w - 1 - i : i));
    return u;
}
/* end of a "\n" / "\r\n" at k counted in w-byte units, 0 if none */
static uint32_t korb_para_term(const unsigned char *const d, const uint32_t len, const uint32_t k, const uint32_t w, const bool be) {
    if (k + w > len) return 0;
    const uint32_t u = korb_para_unit(d, k, w, be);
    if (u == '\n') return k + w;
    if (u == '\r' && k + 2 * w <= len && korb_para_unit(d, k + w, w, be) == '\n') return k + 2 * w;
    return 0;
}
/* Paragraph mode, and chomp with a "\n" of the receiver's encoding (rsnewline: "\r\n" chomped as a unit), for UTF-16 /
 * UTF-32: CRuby compares characters, not bytes.  Cold: chosen once at the entry.  block == NULL → push to dst. */
static RESULT __attribute__((noinline, cold))
korb_str_para_wide(CTX *c, korb_value *slots, const korb_ref src, const bool chomp, const bool nl, NODE *const block,
                   korb_value *const def_env, korb_value *const cself, const korb_ref dst) {
    bool be = true;
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(src));
    const uint32_t w = korb_enc_fixed_unit(c->vm, enc, &be);
    for (uint32_t pos = 0; ; ) {
        const KorbString *const s = VAL2STR(KORB_REF_GET(src));   /* re-read: the yield may move it */
        if (pos >= s->len) break;
        const unsigned char *const d = (const unsigned char *)korb_str_ptr(s);
        uint32_t end = 0;
        for (uint32_t i = pos; nl && i < s->len; ) {   /* one line, to its "\n" */
            if (i + w <= s->len && korb_para_unit(d, i, w, be) == '\n') { end = i + w; break; }
            const uint32_t cl = korb_str_char_bytes(c->vm, enc, d, i, s->len); i += cl ? cl : 1;
        }
        for (uint32_t i = pos; !nl && i < s->len; ) {
            const uint32_t t1 = korb_para_term(d, s->len, i, w, be);
            if (t1 == 0) { const uint32_t cl = korb_str_char_bytes(c->vm, enc, d, i, s->len); i += cl ? cl : 1; continue; }
            const uint32_t t2 = korb_para_term(d, s->len, t1, w, be);
            if (t2 != 0) { end = t2; break; }
            i = t1;
        }
        uint32_t adv, yl;
        if (end == 0) adv = yl = s->len - pos;   /* last line / paragraph: the rest, not chomped */
        else if (nl) {
            adv = yl = end - pos;
            if (chomp) { yl -= w; if (yl >= w && korb_para_unit(d, pos + yl - w, w, be) == '\r') yl -= w; }
        }
        else {
            uint32_t rune = end;
            for (uint32_t t; (t = korb_para_term(d, s->len, rune, w, be)) != 0; ) rune = t;
            adv = rune - pos;
            yl = end - pos;
            while (chomp && yl >= w && (korb_para_unit(d, pos + yl - w, w, be) == '\n' || korb_para_unit(d, pos + yl - w, w, be) == '\r')) yl -= w;
        }
        slots[0] = UNWRAP(korb_str_slice_new(c, slots, src, pos, yl));
        if (block != NULL) {
            CHECK(korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, cself));
        }
        else CHECK(korb_ary_push_val(c, slots + 1, dst, slots[0]));
        pos += adv;
    }
    return RESULT_OK(KORB_NIL);
}
/* the entry's one cheap test for korb_para_wide_mode */
static inline bool korb_para_wide_maybe(const korb_value sep, const bool chomp) {
    const uint32_t n = VAL2STR(sep)->len;
    return UNLIKELY(n == 0) || UNLIKELY(chomp && n >= 2);
}
/* 0 the byte loop, 1 paragraph, 2 chomp on a "\n" not converted from the default $/ — on a UTF-16 / UTF-32 receiver */
static int __attribute__((noinline, cold)) korb_para_wide_mode(CTX *c, const korb_slice a, const korb_value str, const korb_value sep) {
    const struct korb_vm *const vm = c->vm;
    const KorbString *const sp = VAL2STR(sep);
    if (sp->len != 0 && !(KORB_SLICE_LEN(a) >= 1 && KORB_STRING_P(KORB_SLICE_GET(a, 0)))) {
        const korb_value rs = korb_const_get(c->vm, korb_intern_lit(c->vm, "$/", 2));
        if (!KORB_STRING_P(rs) || korb_line_default_rs_p(vm, rs)) return 0;   /* converted from the default */
    }
    bool be = true;
    const uint32_t w = korb_enc_ascii_compat(vm, KORB_STR_ENC(str)) ? 0 : korb_enc_fixed_unit(vm, KORB_STR_ENC(str), &be);
    if (w == 0) return 0;
    if (sp->len == 0) return 1;
    return sp->len == w && korb_para_unit((const unsigned char *)korb_str_ptr(sp), 0, w, be) == '\n' ? 2 : 0;
}
static RESULT korb_m_str_each_line(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    if (block == NULL) return korb_str_each_enum(c, slots, self, korb_m_str_lines, "each_line", a);
    CHECK(korb_str_lines_argc(c, slots, a));
    if (SELF_STR->len > 0)
        { RESULT cr = korb_line_coerce_sep(c, slots, a); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    else { CHECK(korb_line_kw_check(c, slots, a)); }   /* the keywords are read even for an empty receiver */
        CHECK(korb_line_sep_enc_check(c, slots, self, a));
    if (korb_line_sep_is_nil(c, a)) {   /* nil separator (or $/ == nil) → yield the whole string once */
        slots[0] = UNWRAP(korb_str_slice_new(c, slots, self, 0, SELF_STR->len));
        CHECK(korb_block_yield(c, slots + 1, block, def_env, &slots[0], 1, captured_self));
        return RESULT_OK(KORB_REF_GET(self));
    }
    CHECK(korb_line_sep_str(c, slots, self, a));     /* slots[0] the separator, slots[1] its source */
    const bool chomp = korb_line_chomp(c, a);
    if (UNLIKELY(VAL2STR(slots[0])->len == 0)) slots[1] = KORB_NIL;   /* paragraph mode checks only self (CRuby) */
    const uint32_t srclen = slots[1] != KORB_NIL ? VAL2STR(slots[1])->len : 0;
    const bool universal = korb_line_sep_nl_p(VAL2STR(slots[0]));   /* rsnewline: "\n" as 1 byte (a converted UTF-16 default is not) → \r\n chomped as a unit */
    /* iterate over a snapshot (CRuby: rb_str_new_frozen): the block may mutate self */
    slots[2] = UNWRAP(korb_str_slice_new(c, slots + 2, self, 0, SELF_STR->len));
    const korb_ref snap = KORB_REF_AT(&slots[2]);
    if (korb_para_wide_maybe(slots[0], chomp)) {
        const int wm = korb_para_wide_mode(c, a, KORB_REF_GET(snap), slots[0]);
        if (wm != 0) {
            CHECK(korb_str_para_wide(c, slots + 3, snap, chomp, wm == 2, block, def_env, captured_self, snap));
            return RESULT_OK(KORB_REF_GET(self));
        }
    }
    uint32_t pos = 0;
    for (;;) {
        const KorbString *s = VAL2STR(KORB_REF_GET(snap)), *const sep = VAL2STR(slots[0]);
        if (pos >= s->len) break;
        uint32_t ll; uint32_t yl = korb_str_line_span(s, pos, korb_str_ptr(sep), sep->len, chomp, universal, &ll);
        if (UNLIKELY(korb_line_midchar_skip(c->vm, KORB_REF_GET(snap), pos, ll, korb_str_ptr(sep), sep->len, &pos))) continue;
        slots[3] = UNWRAP(korb_str_slice_new(c, slots + 3, snap, pos, yl));   /* root the line (chomped if requested) */
        RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[3], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        if (UNLIKELY(slots[1] != KORB_NIL && VAL2STR(slots[1])->len != srclen))   /* str_mod_check(rs) */
            return korb_raise(c, slots + 4, KORB_E_RUNTIME, 0, "string modified");
        pos += ll;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
static RESULT korb_m_str_lines(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    CHECK(korb_str_lines_argc(c, slots, a));
    if (SELF_STR->len > 0)   /* an empty string short-circuits to [] without validating the separator (CRuby) */
        { RESULT cr = korb_line_coerce_sep(c, slots, a); if (UNLIKELY(cr.state != KORB_NORMAL)) return cr; }
    else { CHECK(korb_line_kw_check(c, slots, a)); }   /* the keywords are read even for an empty receiver */
        CHECK(korb_line_sep_enc_check(c, slots, self, a));
    if (korb_line_sep_is_nil(c, a)) {   /* nil sep (or $/ == nil) → whole string as one line */
        korb_ref d = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 1)));
        CHECK(korb_ary_push_val(c, slots + 1, d, UNWRAP(korb_str_slice_new(c, slots + 1, self, 0, VAL2STR(KORB_REF_GET(self))->len))));
        return RESULT_OK(KORB_REF_GET(d));
    }
    CHECK(korb_line_sep_str(c, slots, self, a));     /* slots[0] the separator */
    const korb_ref sepr = KORB_REF_AT(&slots[0]);
    slots++;
    const bool chomp = korb_line_chomp(c, a);
    const bool universal = korb_line_sep_nl_p(VAL2STR(KORB_REF_GET(sepr)));   /* see each_line */
    korb_ref dst = SLOTS_PUSH(slots, UNWRAP(korb_ary_new(c, slots, 4)));
    if (korb_para_wide_maybe(KORB_REF_GET(sepr), chomp)) {
        const int wm = korb_para_wide_mode(c, a, KORB_REF_GET(self), KORB_REF_GET(sepr));
        if (wm != 0) {
            CHECK(korb_str_para_wide(c, slots, self, chomp, wm == 2, NULL, NULL, NULL, dst));
            return RESULT_OK(KORB_REF_GET(dst));
        }
    }
    uint32_t pos = 0;
    for (;;) {
        const KorbString *s = SELF_STR, *const sep = VAL2STR(KORB_REF_GET(sepr));
        if (pos >= s->len) break;
        uint32_t ll; uint32_t yl = korb_str_line_span(s, pos, korb_str_ptr(sep), sep->len, chomp, universal, &ll);
        if (UNLIKELY(korb_line_midchar_skip(c->vm, KORB_REF_GET(self), pos, ll, korb_str_ptr(sep), sep->len, &pos))) continue;
        CHECK(korb_ary_push_val(c, slots + 1, dst, UNWRAP(korb_str_slice_new(c, slots + 1, self, pos, yl))));
        pos += ll;
    }
    return RESULT_OK(KORB_REF_GET(dst));
}
static RESULT korb_m_str_each_char(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *captured_self) {
    (void)a;
    if (block == NULL) return korb_str_each_enum(c, slots, self, korb_m_str_chars, "each_char", a);
    const uint32_t enc = KORB_STR_ENC(KORB_REF_GET(self));
    if (UNLIKELY(KORB_ENC_NEEDS_HOOK(c->vm, enc)) && !korb_enc_char_steppable(c->vm, enc)
        && !korb_str_bytes_ascii(KORB_REF_GET(self))) return korb_str_enc_notimpl(c, slots, KORB_REF_GET(self));
    const bool plain = (enc == KORB_ENC_UTF8);
    uint32_t pos = 0;
    slots[0] = UNWRAP(korb_str_slice_new(c, slots, self, 0, SELF_STR->len));   /* iterate a snapshot: the block may grow self (CRuby: rb_str_new_frozen) */
    const korb_ref snap = KORB_REF_AT(&slots[0]);
    for (;;) {
        const KorbString *s = VAL2STR(KORB_REF_GET(snap));
        if (pos >= s->len) break;
        uint32_t cl = plain ? korb_utf8_seq_len((const unsigned char *)korb_str_ptr(s), pos, s->len)
                            : korb_str_char_bytes(c->vm, enc, (const unsigned char *)korb_str_ptr(s), pos, s->len);
        if (!cl) cl = 1;
        slots[1] = UNWRAP(korb_str_slice_new(c, slots + 1, snap, pos, cl));   /* root the char; the scratch must not reach the snapshot in slots[0] */
        RESULT r = korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, captured_self);
        if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        pos += cl;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* upto(other[, exclusive]) — yield self, self.succ, ... up to other (String
 * range semantics: stop when current > other or its length exceeds other's). */
/* compare two ASCII digit strings as numbers (leading zeros ignored) */
static int korb_dec_cmp(const char *a, uint32_t al, const char *b, uint32_t bl) {
    while (al > 1 && *a == '0') { a++; al--; }
    while (bl > 1 && *b == '0') { b++; bl--; }
    if (al != bl) return al < bl ? -1 : 1;
    const int r = memcmp(a, b, al);
    return r < 0 ? -1 : r > 0 ? 1 : 0;
}
static RESULT korb_m_str_upto(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    KORB_ARGC_CHECK(c, slots, KORB_SLICE_LEN(a), 1, 2);
    if (UNLIKELY(block == NULL)) {          /* RETURN_ENUMERATOR before any check on the end (a non-String end fails at iteration) */
        const uint32_t n = KORB_SLICE_LEN(a);
        slots[0] = KORB_REF_GET(self);
        slots[1] = ID2SYM(korb_intern_lit(c->vm, "upto", 4));
        for (uint32_t i = 0; i < n; i++) slots[2 + i] = KORB_SLICE_GET(a, i);
        return korb_send(c, slots + 2 + n, korb_intern_lit(c->vm, "__to_enum_sized", 15), 0, 1 + n);
    }
    const bool excl = KORB_SLICE_LEN(a) >= 2 && KORB_TRUTHY(KORB_SLICE_GET(a, 1));
    slots[0] = KORB_REF_GET(self);          /* cur (rooted) */
    slots[1] = KORB_SLICE_GET(a, 0);        /* end (rooted) */
    if (!KORB_STRING_P(slots[1])) {          /* StringValue(end): #to_str; a nil or other non-String answer is korb_raise_conv_mismatch */
        const RESULT cr = korb_coerce_to_str(c, slots + 2, &slots[1]);
        if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
        slots[0] = KORB_REF_GET(self);  /* re-read after dispatch */
        if (cr.value != KORB_TRUE)
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String", korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    uint32_t ce;
    if (UNLIKELY(!korb_str_enc_combine(c->vm, slots[0], slots[1], &ce)))
        return korb_raise_enc_compat(c, slots + 2, KORB_STR_ENC(slots[0]), KORB_STR_ENC(slots[1]));
    if (block == NULL) slots[2] = UNWRAP(korb_ary_new(c, slots + 2, 8));   /* collect for the Enumerator */
    /* single-byte begin AND end → iterate by byte value (CRuby fast path:
     * "9".upto("A") = 9 : ; < = > ? @ A, NOT succ which would carry "9"→"10"). */
    if (VAL2STR(slots[0])->len == 1 && VAL2STR(slots[1])->len == 1) {
        const int b = (unsigned char)korb_str_ptr(VAL2STR(slots[0]))[0];
        const int e = (unsigned char)korb_str_ptr(VAL2STR(slots[1]))[0];
        for (int ch = b; ch <= e; ch++) {
            if (excl && ch == e) break;
            const char cc = (char)ch;
            slots[3] = UNWRAP(korb_str_new(c, slots + 3, &cc, 1));
            KORB_STR_ENC_SET(slots[3], ce);
            if (block) {
                RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[3], 1, cself);
                if (UNLIKELY(r.state != KORB_NORMAL)) return r;
            } else {
                CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[2]), slots[3]));
            }
        }
        goto done;
    }
    /* both edges all ASCII digits → iterate as Integers, zero-padded to the
     * width of the receiver ("8".upto("11") = 8 9 10 11, not succ semantics). */
    {
        const KorbString *const bs = VAL2STR(slots[0]), *const es = VAL2STR(slots[1]);
        bool digits = bs->len > 0 && es->len > 0;
        for (uint32_t i = 0; digits && i < bs->len; i++)
            digits = korb_str_ptr(bs)[i] >= '0' && korb_str_ptr(bs)[i] <= '9';
        for (uint32_t i = 0; digits && i < es->len; i++)
            digits = korb_str_ptr(es)[i] >= '0' && korb_str_ptr(es)[i] <= '9';
        if (digits && (bs->len >= 19 || es->len >= 19)) {   /* beyond long long: the same loop on decimal strings (CRuby: Bignum, "%.*d") */
            slots[0] = UNWRAP(korb_str_dup_pub(c, slots + 3, &slots[0]));
            for (;;) {
                const int dc = korb_dec_cmp(korb_str_ptr(VAL2STR(slots[0])), VAL2STR(slots[0])->len, korb_str_ptr(VAL2STR(slots[1])), VAL2STR(slots[1])->len);
                if (dc > 0 || (excl && dc == 0)) break;
                const uint32_t curlen = VAL2STR(slots[0])->len;
                KorbString *o = korb_str_alloc(c, slots + 3, curlen);   /* the yielded copy */
                memcpy(korb_str_ptr_w(o), korb_str_ptr(VAL2STR(slots[0])), curlen);
                slots[3] = (korb_value)o;
                KORB_STR_ENC_SET(slots[3], KORB_ENC_USASCII);
                bool nines = true;
                for (uint32_t i = 0; nines && i < curlen; i++) nines = korb_str_ptr(VAL2STR(slots[0]))[i] == '9';
                const uint32_t nlen = nines ? curlen + 1 : curlen;
                KorbString *n = korb_str_alloc(c, slots + 4, nlen);   /* the successor, before the yield */
                char *const nd = korb_str_ptr_w(n);
                const char *const od = korb_str_ptr(VAL2STR(slots[0]));
                if (nines) {
                    nd[0] = '1';
                    memset(nd + 1, '0', curlen);
                } else {
                    memcpy(nd, od, curlen);
                    uint32_t i = curlen;
                    while (nd[i - 1] == '9') nd[--i] = '0';
                    nd[i - 1]++;
                }
                slots[0] = (korb_value)n;
                if (block) {
                    RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[3], 1, cself);
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                } else {
                    CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[2]), slots[3]));
                }
            }
            goto done;
        }
        if (digits) {
            const int width = (int)bs->len;
            long long bi = 0, ei = 0;
            for (uint32_t i = 0; i < bs->len; i++) bi = bi * 10 + (korb_str_ptr(bs)[i] - '0');
            for (uint32_t i = 0; i < es->len; i++) ei = ei * 10 + (korb_str_ptr(es)[i] - '0');
            for (; bi <= ei; bi++) {
                if (excl && bi == ei) break;
                char nbuf[32];
                const int nl = snprintf(nbuf, sizeof nbuf, "%.*lld", width, bi);
                slots[3] = UNWRAP(korb_str_new(c, slots + 3, nbuf, (uint32_t)nl));
                KORB_STR_ENC_SET(slots[3], KORB_ENC_USASCII);
                if (block) {
                    RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[3], 1, cself);
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                } else {
                    CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[2]), slots[3]));
                }
            }
            goto done;
        }
    }
    {   /* rb_str_upto_each: the edges are compared once, then succ runs to the end */
        const int cmp0 = korb_cmp_values(slots[0], slots[1]);
        if (cmp0 > 0 || (excl && cmp0 == 0) || VAL2STR(slots[1])->len == 0) goto done;   /* "": succ(end) is the start */
        slots[3] = UNWRAP(korb_m_str_succ(c, slots + 3, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(NULL, 0)));
        if (korb_str_eq_bytes(VAL2STR(slots[0]), VAL2STR(slots[3]), slots[0], slots[3])) goto done;   /* beg == end.succ ("aa".."z"): the loop stops before the first yield */
    }
    slots[0] = UNWRAP(korb_str_dup_pub(c, slots + 3, &slots[0]));   /* the block gets a copy, never self (rb_str_dup(beg)) */
    for (int guard = 0; guard < 100000000; guard++) {
        const uint32_t curlen = VAL2STR(slots[0])->len, endlen = VAL2STR(slots[1])->len;
        if (guard > 0 && (curlen > endlen || curlen == 0)) break;          /* succ grew past end length (checked after a step) */
        const int cmp = korb_cmp_values(slots[0], slots[1]) == 0 && curlen == endlen ? 0 : 1;   /* only "reached the end" matters */
        if (excl && cmp == 0) break;
        /* the successor is taken BEFORE the yield (rb_str_upto_each): a block that rewrites the yielded
         * String does not steer the iteration */
        slots[3] = cmp == 0 ? KORB_NIL : UNWRAP(korb_m_str_succ(c, slots + 3, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(NULL, 0)));
        if (block) {
            RESULT r = korb_block_yield(c, slots + 4, block, def_env, &slots[0], 1, cself);
            if (UNLIKELY(r.state != KORB_NORMAL)) return r;
        } else {
            CHECK(korb_ary_push_val(c, slots + 4, KORB_REF_AT(&slots[2]), slots[0]));
        }
        if (slots[3] == KORB_NIL) break;                                   /* inclusive end reached */
        slots[0] = slots[3];
    }
done:
    if (block == NULL) {
        slots[3] = UNWRAP(korb_enum_desc_args(c, slots + 3, KORB_REF_GET(self), "upto", a));
        const RESULT er = korb_enum_new(c, slots + 4, slots[2], slots[3]);
        if (LIKELY(er.state == KORB_NORMAL)) VAL2ENUM(er.value)->size_unknown = 1;   /* CRuby: #size is nil */
        return er;
    }
    return RESULT_OK(KORB_REF_GET(self));
}
/* crypt(salt) — POSIX crypt(3) one-way hash (libc).  The golden oracle is the
 * host CRuby, which uses the same libc crypt, so results match bit-for-bit. */
static RESULT korb_m_str_crypt(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    if (KORB_SLICE_LEN(a) < 1) return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of nil into String");
    if (!KORB_STRING_P(KORB_SLICE_GET(a, 0))) {         /* coerce the salt via #to_str */
        korb_value sv = KORB_SLICE_GET(a, 0);
        const uint32_t to_str = korb_intern_lit(c->vm, "to_str", 6);
        if (KORB_OBJECT_P(sv) && korb_responds_to_coerce_p(c, slots, &sv, to_str)) {
            slots[0] = sv;
            RESULT sr = korb_send_impl(c, slots + 1, to_str, 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
            if (UNLIKELY(!KORB_STRING_P(sr.value))) return korb_raise_conv_mismatch(c, slots + 1, (slots + 1)[-1], sr.value, "String", "to_str");
            if (KORB_STRING_P(sr.value)) KORB_REF_SET(KORB_SLICE_REF(a, 0), sr.value);
        }
        if (!KORB_STRING_P(KORB_SLICE_GET(a, 0)))
            return korb_raise(c, slots, KORB_E_TYPE, 0, "no implicit conversion of %s into String",
                              korb_coerce_name(c, KORB_SLICE_GET(a, 0)));
    }
    const KorbString *key = SELF_STR, *salt = VAL2STR(KORB_SLICE_GET(a, 0));
    /* CRuby rejects a NUL in either operand and a salt shorter than two
     * (non-NUL) characters before calling crypt(3). */
    if (memchr(korb_str_ptr(key), '\0', key->len) != NULL)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string contains null byte");
    if (salt->len < 2 || memchr(korb_str_ptr(salt), '\0', 2) != NULL)
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "salt too short (need >=2 bytes)");
    char kb[4096], sb[512];
    if (key->len >= sizeof(kb) || salt->len >= sizeof(sb))
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "string too long for crypt");
    memcpy(kb, korb_str_ptr(key), key->len); kb[key->len] = '\0';
    memcpy(sb, korb_str_ptr(salt), salt->len); sb[salt->len] = '\0';
    const char *r = crypt(kb, sb);
    if (!r) return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "invalid salt");
    const RESULT cr = korb_str_new(c, slots, r, (uint32_t)strlen(r));
    if (LIKELY(cr.state == KORB_NORMAL)) KORB_STR_ENC_SET(cr.value, KORB_ENC_BINARY);   /* ASCII-8BIT, as CRuby's */
    return cr;
}
/* bytes/chars/lines/codepoints WITH a block behave like each_* (yield, return
 * self); without a block they return the array. */
static RESULT korb_m_str_bytes_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block) return korb_m_str_each_byte(c, slots, self, a, block, def_env, cself);
    return korb_m_str_bytes(c, slots, self, a);
}
/* ---- extended grapheme clusters (UAX #29) --------------------------------- */
/* The regexp engine's segmentation (`\X`), so String#grapheme_clusters and /\X/
 * agree (the approximation here missed Extend marks such as U+3099: reline). */
#include "../../astrogre/unicode_grapheme.h"
/* Byte length of the extended grapheme cluster starting at p[i] (i < n). */
static uint32_t korb_utf8_grapheme_len(const char *p, uint32_t i, uint32_t n) {
    return (uint32_t)(agre_grapheme_end((const uint8_t *)p, n, i) - i);
}
/* String#grapheme_clusters / #each_grapheme_cluster.  A non-UTF-8 encoding has
 * no cluster table here, so it falls back to per-character iteration. */
static RESULT korb_str_graphemes(CTX *c, korb_value *slots, korb_ref self, NODE *block, korb_value *def_env, korb_value *cself) {
    if (KORB_STR_ENC(KORB_REF_GET(self)) != KORB_ENC_UTF8)
        return block ? korb_m_str_each_char(c, slots, self, KORB_SLICE_MAKE(NULL, 0), block, def_env, cself)
                     : korb_m_str_chars(c, slots, self, KORB_SLICE_MAKE(NULL, 0));
    slots[0] = block ? KORB_NIL : UNWRAP(korb_ary_new(c, slots, 8));   /* the result Array (rooted) */
    uint32_t pos = 0;
    while (pos < VAL2STR(KORB_REF_GET(self))->len) {   /* re-read: a block call may move it */
        const KorbString *const s = VAL2STR(KORB_REF_GET(self));
        {   /* a character cut short by the end of the string stops it (Onigmo's \X fails there) */
            const unsigned char *const u = (const unsigned char *)korb_str_ptr(s);
            const uint32_t need = u[pos] >= 0xF5 ? 1 : u[pos] >= 0xF0 ? 4 : u[pos] >= 0xE0 ? 3 : u[pos] >= 0xC2 ? 2 : 1;
            if (UNLIKELY(pos + need > s->len)) {   /* only a valid prefix (RFC 3629 second-byte ranges) */
                const unsigned char b0 = u[pos];
                const unsigned char lo = b0 == 0xE0 ? 0xA0 : b0 == 0xF0 ? 0x90 : 0x80, hi = b0 == 0xED ? 0x9F : b0 == 0xF4 ? 0x8F : 0xBF;
                uint32_t k = pos + 1;
                if (k < s->len && (u[k] < lo || u[k] > hi)) k = 0;
                else while (k < s->len && (u[k] & 0xC0) == 0x80) k++;
                if (k == s->len) break;
            }
        }
        uint32_t gl = korb_utf8_grapheme_len(korb_str_ptr(s), pos, s->len);
        for (uint32_t q = pos; q < pos + gl; ) {   /* the segmenter decodes leniently: an ill-formed byte is a cluster alone (CRuby) */
            const unsigned char *const u = (const unsigned char *)korb_str_ptr(s) + q;
            const uint32_t cl = u[0] < 0x80 ? 1 : korb_utf8_valid_len(u, s->len - q);
            if (UNLIKELY(cl == 0)) { gl = q == pos ? 1 : q - pos; break; }
            q += cl;
        }
        slots[1] = UNWRAP(korb_str_slice_new(c, slots + 1, self, pos, gl));
        if (block) { CHECK(korb_block_yield(c, slots + 2, block, def_env, &slots[1], 1, cself)); }
        else       { CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), slots[1])); }
        pos += gl;
    }
    return RESULT_OK(block ? KORB_REF_GET(self) : slots[0]);
}
static RESULT korb_m_str_graphemes_arr(CTX *c, korb_value *slots, korb_ref self, korb_slice a) {
    (void)a; return korb_str_graphemes(c, slots, self, NULL, NULL, NULL);
}
static RESULT korb_m_str_graphemes_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    (void)a; return korb_str_graphemes(c, slots, self, block, def_env, cself);
}
static RESULT korb_m_str_each_grapheme_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block == NULL) return korb_str_each_enum(c, slots, self, korb_m_str_graphemes_arr, "each_grapheme_cluster", a);
    return korb_str_graphemes(c, slots, self, block, def_env, cself);
}
static RESULT korb_m_str_chars_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block) return korb_m_str_each_char(c, slots, self, a, block, def_env, cself);
    return korb_m_str_chars(c, slots, self, a);
}
static RESULT korb_m_str_lines_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block) return korb_m_str_each_line(c, slots, self, a, block, def_env, cself);
    return korb_m_str_lines(c, slots, self, a);
}
static RESULT korb_m_str_codepoints_b(CTX *c, korb_value *slots, korb_ref self, korb_slice a, NODE *block, korb_value *def_env, korb_value *cself) {
    if (block) return korb_m_str_each_codepoint(c, slots, self, a, block, def_env, cself);
    return korb_m_str_codepoints(c, slots, self, a);
}

