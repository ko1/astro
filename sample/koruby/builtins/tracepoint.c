/* TracePoint events (#included into korb_runtime.c).  Nothing here runs until a TracePoint is enabled: the
 * parser's records (node.h, struct korb_trace_rec) sit unread, and no dispatch path tests a flag.  Enabling
 * one with a swapped event (KORB_TRE_SWAP) puts every node of user code back on its interpreter dispatcher —
 * a fused SD would run a recorded statement without asking it — and each recorded node on
 * korb_trace_dispatch, then drops the method caches (and AOT direct calls) that hold the old entry
 * dispatchers.  Disabling the last one restores what was there.  The other events fire from their own (cold)
 * places, gated on vm->trace_mask. */

static RESULT korb_binding_at_frame(CTX *c, korb_value *slots, korb_value *fbase, korb_value self, uint32_t bfile, uint32_t bline);   /* fwd */

struct korb_trace_rec *
korb_trace_rec_new(struct korb_vm *const vm, struct Node *const n, const uint8_t kind)
{
    if (vm->tr_free_n) {
        const uint32_t i = vm->tr_free[--vm->tr_free_n];
        struct korb_trace_rec *const r = &vm->tr_chunk[i / KORB_TR_CHUNK][i % KORB_TR_CHUNK];
        memset(r, 0, sizeof *r);
        r->n = n; r->kind = kind;
        n->head.line = (int32_t)(i + 1);
        return r;
    }
    if (vm->tr_n == vm->tr_nchunk * KORB_TR_CHUNK) {
        struct korb_trace_rec **const nc = realloc(vm->tr_chunk, sizeof(*nc) * (vm->tr_nchunk + 1));
        struct korb_trace_rec *const ch = nc ? calloc(KORB_TR_CHUNK, sizeof(*ch)) : NULL;
        if (!ch) { fprintf(stderr, "koruby: out of memory (trace records)\n"); abort(); }
        nc[vm->tr_nchunk++] = ch;
        vm->tr_chunk = nc;
    }
    struct korb_trace_rec *const r = &vm->tr_chunk[vm->tr_n / KORB_TR_CHUNK][vm->tr_n % KORB_TR_CHUNK];   /* calloc'd, used once */
    r->n = n; r->kind = kind;
    n->head.line = (int32_t)++vm->tr_n;
    return r;
}

static const struct korb_trace_rec *
korb_trace_rec_of(const struct korb_vm *const vm, const struct Node *const n)
{
    if (n->head.line <= 0 || (uint32_t)n->head.line > vm->tr_n) return NULL;
    const uint32_t i = (uint32_t)n->head.line - 1;
    const struct korb_trace_rec *const r = &vm->tr_chunk[i / KORB_TR_CHUNK][i % KORB_TR_CHUNK];
    return r->n == n ? r : NULL;
}

/* Node units are dying (korb_node_gc_purge): their records stay (parse baked the indices) but name no node,
 * and their saved dispatchers are forgotten. */
static void
korb_trace_purge_dead(struct korb_vm *const vm)
{
    for (uint32_t i = 0; i < vm->tr_n; i++) {
        struct korb_trace_rec *const r = &vm->tr_chunk[i / KORB_TR_CHUNK][i % KORB_TR_CHUNK];
        if (!korb_node_dead_p(vm->node_arena, r->n)) continue;
        r->n = korb_node_dead_dummy(vm->node_arena);
        if (vm->tr_free_n == vm->tr_free_cap) {
            vm->tr_free_cap = vm->tr_free_cap ? vm->tr_free_cap * 2 : 256;
            vm->tr_free = realloc(vm->tr_free, sizeof(uint32_t) * vm->tr_free_cap);
            if (!vm->tr_free) abort();
        }
        vm->tr_free[vm->tr_free_n++] = i;
    }
    uint32_t w = 0;
    for (uint32_t i = 0; i < vm->tr_saved_n; i++)
        if (!korb_node_dead_p(vm->node_arena, vm->tr_saved[i].n)) vm->tr_saved[w++] = vm->tr_saved[i];
    vm->tr_saved_n = w;
}

/* ---- the swap ----------------------------------------------------------------------------------------- */

struct korb_trace_walk { struct korb_vm *vm; struct Node **seen; uint32_t cap, n; };

static bool
korb_trace_seen(struct korb_trace_walk *const w, struct Node *const n)
{
    if (w->n * 2 >= w->cap) {
        const uint32_t ncap = w->cap ? w->cap * 2 : 4096;
        struct Node **const nt = calloc(ncap, sizeof *nt);
        if (!nt) { fprintf(stderr, "koruby: out of memory (trace walk)\n"); abort(); }
        for (uint32_t i = 0; i < w->cap; i++) {
            if (w->seen[i] == NULL) continue;
            uint32_t j = (uint32_t)((uintptr_t)w->seen[i] >> 4) * 2654435761u & (ncap - 1);
            while (nt[j] != NULL) j = (j + 1) & (ncap - 1);
            nt[j] = w->seen[i];
        }
        free(w->seen);
        w->seen = nt; w->cap = ncap;
    }
    uint32_t j = (uint32_t)((uintptr_t)n >> 4) * 2654435761u & (w->cap - 1);
    for (; w->seen[j] != NULL; j = (j + 1) & (w->cap - 1)) if (w->seen[j] == n) return true;
    w->seen[j] = n; w->n++;
    return false;
}

static void
korb_trace_save(struct korb_vm *const vm, struct Node *const n)
{
    if (vm->tr_saved_n == vm->tr_saved_cap) {
        vm->tr_saved_cap = vm->tr_saved_cap ? vm->tr_saved_cap * 2 : 1024;
        vm->tr_saved = realloc(vm->tr_saved, sizeof(*vm->tr_saved) * vm->tr_saved_cap);
        if (!vm->tr_saved) { fprintf(stderr, "koruby: out of memory (trace saves)\n"); abort(); }
    }
    vm->tr_saved[vm->tr_saved_n].n = n;
    vm->tr_saved[vm->tr_saved_n].d = (void *)n->head.dispatcher;
    vm->tr_saved_n++;
}

static bool
korb_trace_visit(struct Node *const n, void *const a)
{
    struct korb_trace_walk *const w = a;
    if (korb_trace_seen(w, n)) return false;
    const node_dispatcher_func_t d = korb_trace_rec_of(w->vm, n) ? korb_trace_dispatch : n->head.kind->default_dispatcher;
    if (n->head.dispatcher != d) { korb_trace_save(w->vm, n); n->head.dispatcher = d; }
    return true;
}

/* The AOT direct calls bound to an entry's SD: unbound so the next call reads the entry again (they may bind
 * anew afterwards, to whatever the entry holds then). */
static void
korb_dc_unbind_all(struct korb_vm *const vm)
{
    for (uint32_t i = 0; i < vm->dc_cap; i++) {
        struct korb_dc_ent *const e = &vm->dc_tab[i];
        if (e->ic != NULL) korb_dc_unbind(e);   /* the entry stays keyed by its ic (dc_n counts entries), its slots free */
    }
}

static void
korb_trace_walk_from(struct korb_vm *const vm, const uint32_t from)
{
    struct korb_trace_walk w = { vm, NULL, 0, 0 };
    for (uint32_t i = from; i < vm->tr_n; i++) {
        struct Node *const n = vm->tr_chunk[i / KORB_TR_CHUNK][i % KORB_TR_CHUNK].n;
        korb_node_walk(n, korb_trace_visit, &w);
    }
    /* the define_method entries of `$~` blocks (korb_dm_bref_of) are above the recorded body, their SDs have it inside */
    for (uint32_t i = 0; i < vm->optent_cap; i++) {
        const struct korb_optent *const oe = &vm->optent_tab[i];
        korb_node_walk(oe->dmb, korb_trace_visit, &w);
        if (oe->dm != NULL && korb_dm_over_bref_p(oe->dm)) korb_node_walk(oe->dm, korb_trace_visit, &w);
    }
    free(w.seen);
}

static void
korb_trace_swap(struct korb_vm *const vm, const bool on)
{
    if (on == vm->trace_swapped) return;
    if (on) {
        korb_trace_walk_from(vm, 0);
        vm->trace_swapped = true;
    } else {
        for (uint32_t i = vm->tr_saved_n; i-- > 0; ) vm->tr_saved[i].n->head.dispatcher = (node_dispatcher_func_t)vm->tr_saved[i].d;
        vm->tr_saved_n = 0;
        vm->trace_swapped = false;
    }
    korb_caches_flush(vm);          /* the caches hold entry dispatchers */
    korb_dc_unbind_all(vm);
}

void
korb_trace_new_code(struct korb_vm *const vm, struct Node *const root)
{
    struct korb_trace_walk w = { vm, NULL, 0, 0 };
    korb_node_walk(root, korb_trace_visit, &w);
    free(w.seen);
}

/* ---- firing --------------------------------------------------------------------------------------------- */

/* The keys `enable(target:)` matches a frame by: its own (a method's body, a block's entry), then those of the
 * blocks and the method it is written in (a target covers the blocks inside it).  The live chain only. */
static uint32_t
korb_trace_frame_keys(const CTX *const c, const korb_value *const base, korb_value *const out, const uint32_t max)
{
    const struct korb_vm *const vm = c->vm;
    uint32_t n = 0;
    korb_value id = korb_id_get(base);
    korb_value h = korb_ep_get(base);
    if (h != 0 && (h & 7u) == 0 && !VAL2ENV(h)->closed && VAL2ENV(h)->loc == base) h = VAL2ENV(h)->prev;   /* its own env */
    while (n < max) {
        const uintptr_t p = (uintptr_t)(id & ~(korb_value)7u);
        if ((id & 7u) == KORB_FID_METHOD) {
            if (korb_bt_known_method(vm, p)) out[n++] = LONG2FIX((long)(uintptr_t)((const struct korb_method *)p)->body);
            break;
        }
        if ((id & 7u) != KORB_FID_BLOCK) break;
        out[n++] = LONG2FIX((long)p);
        if (h == 0) break;
        korb_value next;
        if (h & 1u) {
            const korb_value *const fb = (const korb_value *)(uintptr_t)(h & ~(uintptr_t)1u);
            if (fb <= c->slots || fb >= base) break;   /* only a live frame below this one (the cell may hold another value) */
            id = korb_id_get(fb);
            next = korb_ep_get(fb);
            if (next != 0 && (next & 7u) == 0 && !VAL2ENV(next)->closed && VAL2ENV(next)->loc == fb) next = VAL2ENV(next)->prev;
        } else {
            id = VAL2ENV(h)->id;
            next = VAL2ENV(h)->prev;
        }
        h = next;
    }
    return n;
}

/* TracePoint.__fire(event index, [event index, file, lineno, self, method_id, callee_id, defined_class, frame,
 * value, params]): the event's attributes in sc[1..10] (sc[0] TracePoint), one Array for all the TracePoints */
static RESULT
korb_trace_send_fire(CTX *c, korb_value *const sc)
{
    sc[11] = UNWRAP(korb_ary_new(c, sc + 12, 10));
    for (int i = 1; i <= 10; i++) CHECK(korb_ary_push_val(c, sc + 12, KORB_REF_AT(&sc[11]), sc[i]));
    sc[2] = sc[11];
    return korb_send(c, sc + 3, korb_intern_lit(c->vm, "__fire", 6), 0, 2);
}

/* A block's parameters as Proc#parameters gives them (`lam`: a lambda's are required) */
static RESULT
korb_trace_block_params(CTX *c, korb_value *const sc, const struct Node *const entry, const bool lam)
{
    static const char *const knames[] = { "req", "opt", "rest", "keyreq", "key", "keyrest", "block", "nokey", "noblock" };
    const struct korb_param_info *const pi = entry->head.kind == &kind_node_entry ? (const struct korb_param_info *)entry->u.node_entry.param_info : NULL;
    const uint32_t n = pi ? pi->n : 0;
    sc[0] = UNWRAP(korb_ary_new(c, sc + 1, n ? n : 1));
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t kind = pi->e[i].kind;
        const char *const kn = (kind == 0 && !lam) ? "opt" : knames[kind];
        sc[1] = UNWRAP(korb_ary_new(c, sc + 2, 2));
        CHECK(korb_ary_push_val(c, sc + 2, KORB_REF_AT(&sc[1]), ID2SYM(korb_intern(c->vm, kn, (uint32_t)strlen(kn)))));
        if (pi->e[i].name) CHECK(korb_ary_push_val(c, sc + 2, KORB_REF_AT(&sc[1]), ID2SYM(pi->e[i].name)));
        CHECK(korb_ary_push_val(c, sc + 2, KORB_REF_AT(&sc[0]), sc[1]));
    }
    return RESULT_OK(sc[0]);
}

/* TracePoint.__fire (korb_trace_send_fire) for the frame at `base` (NULL: none — a thread's begin / end).  `file` (a symbol id) and `frame` (base) are handles the
 * readers turn into the path / binding / target keys on demand.  `sc` is free cells to stage in; `self` and `val`
 * are read off the cells they are passed in (rooted). */
static RESULT
korb_trace_fire_frame(CTX *c, korb_value *const sc, const uint32_t ev, korb_value *const base,
                      const korb_value *const self_cell, const uint32_t file, const uint32_t line, const korb_value *const val_cell)
{
    struct korb_vm *const vm = c->vm;
    if (c->trace_in_hook) return RESULT_OK(KORB_NIL);
    const struct korb_method *const hm = base ? korb_frame_home_method_thru_eval(c, base) : NULL;
    sc[0] = korb_const_get(vm, korb_intern_lit(vm, "TracePoint", 10));
    sc[1] = LONG2FIX((long)__builtin_ctz(ev));
    sc[2] = file ? LONG2FIX((long)file) : KORB_NIL;
    sc[3] = LONG2FIX((long)line);
    sc[4] = *self_cell;
    sc[5] = hm ? ID2SYM(hm->orig_mid ? hm->orig_mid : hm->mid) : KORB_NIL;
    sc[6] = hm ? ID2SYM(hm->mid) : KORB_NIL;
    sc[7] = hm ? (KORB_CLASS_P(hm->owner) ? hm->owner : korb_object_class(vm)) : KORB_NIL;
    sc[8] = base ? LONG2FIX((long)(uintptr_t)base) : KORB_NIL;
    sc[9] = val_cell ? *val_cell : KORB_NIL;
    sc[10] = KORB_NIL;
    if (base) {
        const korb_value id = korb_id_get(base);
        if ((ev & (KORB_TRE_B_CALL | KORB_TRE_B_RETURN)) && (id & 7u) == KORB_FID_BLOCK) {
            const struct Node *const e = (const struct Node *)(uintptr_t)(id & ~(korb_value)7u);
            sc[10] = UNWRAP(korb_trace_block_params(c, sc + 11, e, e->head.flags.lambda_lit));
        }
    }
    c->trace_in_hook = true;
    if (base) korb_flink_stage_at(c, base, line);   /* the hook's caller is the traced frame, at the event's line */
    const RESULT fr = korb_trace_send_fire(c, sc);
    c->trace_in_hook = false;
    return fr;
}

/* :script_compiled carrying the eval's Binding itself in the frame cell (TracePoint#binding returns it) */
static RESULT
korb_trace_fire_compiled(CTX *c, korb_value *const sc, const uint32_t file, const uint32_t line,
                         const korb_value *const bind_cell, const korb_value *const src_cell, const korb_value *const self_cell)
{
    struct korb_vm *const vm = c->vm;
    if (c->trace_in_hook) return RESULT_OK(KORB_NIL);
    sc[0] = korb_const_get(vm, korb_intern_lit(vm, "TracePoint", 10));
    sc[1] = LONG2FIX((long)__builtin_ctz(KORB_TRE_SCRIPT_COMPILED));
    sc[2] = file ? LONG2FIX((long)file) : KORB_NIL;
    sc[3] = LONG2FIX((long)line);
    sc[4] = *self_cell;
    sc[5] = sc[6] = sc[7] = KORB_NIL;
    sc[8] = *bind_cell;
    sc[9] = *src_cell;
    sc[10] = KORB_NIL;
    c->trace_in_hook = true;
    const RESULT fr = korb_trace_send_fire(c, sc);
    c->trace_in_hook = false;
    return fr;
}

/* CRuby 4.1 defines these core methods in Ruby (<internal:…>): their calls are :call / :return there, never
 * :c_call / :c_return (from CRuby master's methods whose source_location is <internal:…>, 2026-10-23, updated for 868587dd18 on 11-24; strcmp order) */
static const char *const korb_trace_rb_core[] = {
    "Array#each_index", "Array#fetch_values", "Array#first", "Array#last",
    "Array#pack", "Array#sample", "Array#shuffle", "Array#shuffle!",
    "Binding#irb", "Dir#initialize", "Dir.[]", "Dir.glob",
    "Dir.open", "Float#-@", "Float#abs", "Float#magnitude",
    "Float#negative?", "Float#positive?", "Float#to_f", "Float#zero?",
    "GC#garbage_collect", "GC.config", "GC.count", "GC.disable",
    "GC.enable", "GC.latest_gc_info", "GC.measure_total_time", "GC.measure_total_time=",
    "GC.start", "GC.stat", "GC.stat_heap", "GC.stress",
    "GC.stress=", "GC.total_time", "Hash#initialize", "IO#read_nonblock",
    "IO#readline", "IO#write_nonblock", "Integer#+@", "Integer#-@",
    "Integer#abs", "Integer#bit_length", "Integer#ceildiv", "Integer#denominator",
    "Integer#even?", "Integer#integer?", "Integer#magnitude", "Integer#numerator",
    "Integer#odd?", "Integer#ord", "Integer#size", "Integer#times",
    "Integer#to_i", "Integer#to_int", "Integer#upto", "Integer#zero?",
    "Integer#~", "Kernel#Float", "Kernel#Integer", "Kernel#Pathname",
    "Kernel#class", "Kernel#clone", "Kernel#frozen?", "Kernel#loop",
    "Kernel#pp", "Kernel#require", "Kernel#tap", "Kernel#then",
    "Kernel#warn", "Kernel#yield_self", "Kernel.Float", "Kernel.Integer",
    "Kernel.Pathname", "Kernel.loop", "Kernel.warn", "Marshal.load",
    "Marshal.restore", "Method#syntax_tree", "NilClass#rationalize", "NilClass#to_c",
    "NilClass#to_f", "NilClass#to_i", "NilClass#to_r", "Numeric#+@",
    "Numeric#conj", "Numeric#conjugate", "Numeric#dup", "Numeric#finite?",
    "Numeric#imag", "Numeric#imaginary", "Numeric#infinite?", "Numeric#integer?",
    "Numeric#real", "Numeric#real?", "ObjectSpace#garbage_collect", "ObjectSpace.garbage_collect",
    "Pathname#+", "Pathname#/", "Pathname#==", "Pathname#===",
    "Pathname#ascend", "Pathname#atime", "Pathname#basename", "Pathname#binread",
    "Pathname#binwrite", "Pathname#birthtime", "Pathname#blockdev?", "Pathname#chardev?",
    "Pathname#children", "Pathname#chmod", "Pathname#chown", "Pathname#cleanpath",
    "Pathname#cleanpath_aggressive", "Pathname#cleanpath_conservative", "Pathname#ctime", "Pathname#delete",
    "Pathname#descend", "Pathname#directory?", "Pathname#dirname", "Pathname#each_child",
    "Pathname#each_entry", "Pathname#each_filename", "Pathname#each_line", "Pathname#empty?",
    "Pathname#entries", "Pathname#eql?", "Pathname#executable?", "Pathname#executable_real?",
    "Pathname#exist?", "Pathname#expand_path", "Pathname#extname", "Pathname#file?",
    "Pathname#fnmatch", "Pathname#fnmatch?", "Pathname#freeze", "Pathname#ftype",
    "Pathname#glob", "Pathname#grpowned?", "Pathname#hash", "Pathname#initialize",
    "Pathname#inspect", "Pathname#join", "Pathname#lchmod", "Pathname#lchown",
    "Pathname#lstat", "Pathname#lutime", "Pathname#make_link", "Pathname#make_symlink",
    "Pathname#mkdir", "Pathname#mkpath", "Pathname#mountpoint?", "Pathname#mtime",
    "Pathname#open", "Pathname#opendir", "Pathname#owned?", "Pathname#parent",
    "Pathname#path", "Pathname#pipe?", "Pathname#plus", "Pathname#prepend_prefix",
    "Pathname#read", "Pathname#readable?", "Pathname#readable_real?", "Pathname#readlines",
    "Pathname#readlink", "Pathname#realdirpath", "Pathname#realpath", "Pathname#relative?",
    "Pathname#relative_path_from", "Pathname#rename", "Pathname#rmdir", "Pathname#setgid?",
    "Pathname#setuid?", "Pathname#size", "Pathname#size?", "Pathname#socket?",
    "Pathname#split", "Pathname#stat", "Pathname#sticky?", "Pathname#symlink?",
    "Pathname#sysopen", "Pathname#to_path", "Pathname#to_s", "Pathname#truncate",
    "Pathname#unlink", "Pathname#utime", "Pathname#world_readable?", "Pathname#world_writable?",
    "Pathname#writable?", "Pathname#writable_real?", "Pathname#write", "Pathname#zero?",
    "Pathname.getwd", "Pathname.glob", "Pathname.pwd", "Proc#syntax_tree",
    "Ractor#<<", "Ractor#[]", "Ractor#[]=", "Ractor#alive?",
    "Ractor#close", "Ractor#default_port", "Ractor#inspect", "Ractor#join",
    "Ractor#monitor", "Ractor#name", "Ractor#receive", "Ractor#recv",
    "Ractor#send", "Ractor#to_s", "Ractor#unmonitor", "Ractor#value",
    "Ractor.[]", "Ractor.[]=", "Ractor._require", "Ractor.count",
    "Ractor.current", "Ractor.main", "Ractor.main?", "Ractor.make_shareable",
    "Ractor.new", "Ractor.receive", "Ractor.recv", "Ractor.select",
    "Ractor.shareable?", "Ractor.shareable_lambda", "Ractor.shareable_proc", "Ractor.store_if_absent",
    "Ractor::Port#<<", "Ractor::Port#close", "Ractor::Port#closed?", "Ractor::Port#inspect",
    "Ractor::Port#receive", "Ractor::Port#send", "Ractor::RemoteError#ractor", "RubyVM::AbstractSyntaxTree.node_id_for_backtrace_location",
    "RubyVM::AbstractSyntaxTree.of", "RubyVM::AbstractSyntaxTree.parse", "RubyVM::AbstractSyntaxTree.parse_file", "RubyVM::AbstractSyntaxTree::Location#first_column",
    "RubyVM::AbstractSyntaxTree::Location#first_lineno", "RubyVM::AbstractSyntaxTree::Location#inspect", "RubyVM::AbstractSyntaxTree::Location#last_column", "RubyVM::AbstractSyntaxTree::Location#last_lineno",
    "RubyVM::AbstractSyntaxTree::Node#all_tokens", "RubyVM::AbstractSyntaxTree::Node#children", "RubyVM::AbstractSyntaxTree::Node#first_column", "RubyVM::AbstractSyntaxTree::Node#first_lineno",
    "RubyVM::AbstractSyntaxTree::Node#inspect", "RubyVM::AbstractSyntaxTree::Node#last_column", "RubyVM::AbstractSyntaxTree::Node#last_lineno", "RubyVM::AbstractSyntaxTree::Node#locations",
    "RubyVM::AbstractSyntaxTree::Node#node_id", "RubyVM::AbstractSyntaxTree::Node#script_lines", "RubyVM::AbstractSyntaxTree::Node#source", "RubyVM::AbstractSyntaxTree::Node#tokens",
    "RubyVM::AbstractSyntaxTree::Node#type", "RubyVM::InstructionSequence#syntax_tree", "RubyVM::YJIT.code_gc", "RubyVM::YJIT.disasm",
    "RubyVM::YJIT.dump_exit_locations", "RubyVM::YJIT.enable", "RubyVM::YJIT.enabled?", "RubyVM::YJIT.exit_locations",
    "RubyVM::YJIT.insns_compiled", "RubyVM::YJIT.log", "RubyVM::YJIT.log_enabled?", "RubyVM::YJIT.max_compile_time_ns",
    "RubyVM::YJIT.max_compile_time_ns=", "RubyVM::YJIT.reset_stats!", "RubyVM::YJIT.runtime_stats", "RubyVM::YJIT.simulate_oom!",
    "RubyVM::YJIT.stats_enabled?", "RubyVM::YJIT.stats_string", "RubyVM::YJIT.total_compile_time_ns", "RubyVM::YJIT.trace_exit_locations_enabled?",
    "RubyVM::ZJIT.assert_compiles", "RubyVM::ZJIT.enable", "RubyVM::ZJIT.enabled?", "RubyVM::ZJIT.induce_breakpoint!",
    "RubyVM::ZJIT.induce_compile_failure!", "RubyVM::ZJIT.induce_side_exit!", "RubyVM::ZJIT.max_compile_time_ns", "RubyVM::ZJIT.max_compile_time_ns=",
    "RubyVM::ZJIT.reset_stats!", "RubyVM::ZJIT.stats", "RubyVM::ZJIT.stats_enabled?", "RubyVM::ZJIT.stats_string",
    "RubyVM::ZJIT.total_compile_time_ns", "RubyVM::ZJIT.trace_exit_locations_enabled?", "String#ascii_only?", "String#initialize",
    "String#unpack", "String#unpack1", "String#valid_encoding?", "Symbol#empty?",
    "Symbol#id2name", "Symbol#intern", "Symbol#name", "Symbol#to_s",
    "Symbol#to_sym", "Thread::Backtrace::Location#syntax_tree", "Thread::ConditionVariable#broadcast", "Thread::ConditionVariable#initialize",
    "Thread::ConditionVariable#marshal_dump", "Thread::ConditionVariable#signal", "Thread::ConditionVariable#wait", "Thread::Monitor#enter",
    "Thread::Monitor#exit", "Thread::Monitor#mon_check_owner", "Thread::Monitor#mon_enter", "Thread::Monitor#mon_exit",
    "Thread::Monitor#mon_locked?", "Thread::Monitor#mon_owned?", "Thread::Monitor#mon_synchronize", "Thread::Monitor#mon_try_enter",
    "Thread::Monitor#new_cond", "Thread::Monitor#synchronize", "Thread::Monitor#try_enter", "Thread::Monitor#try_mon_enter",
    "Thread::Monitor#wait_for_cond", "Thread::Monitor::ConditionVariable#broadcast", "Thread::Monitor::ConditionVariable#initialize", "Thread::Monitor::ConditionVariable#signal",
    "Thread::Monitor::ConditionVariable#wait", "Thread::Monitor::ConditionVariable#wait_until", "Thread::Monitor::ConditionVariable#wait_while", "Thread::Mutex#initialize",
    "Thread::Mutex#lock", "Thread::Mutex#locked?", "Thread::Mutex#owned?", "Thread::Mutex#sleep",
    "Thread::Mutex#synchronize", "Thread::Mutex#try_lock", "Thread::Mutex#unlock", "Thread::Queue#<<",
    "Thread::Queue#clear", "Thread::Queue#close", "Thread::Queue#closed?", "Thread::Queue#deq",
    "Thread::Queue#empty?", "Thread::Queue#enq", "Thread::Queue#freeze", "Thread::Queue#initialize",
    "Thread::Queue#length", "Thread::Queue#marshal_dump", "Thread::Queue#num_waiting", "Thread::Queue#pop",
    "Thread::Queue#push", "Thread::Queue#shift", "Thread::Queue#size", "Thread::SizedQueue#<<",
    "Thread::SizedQueue#clear", "Thread::SizedQueue#close", "Thread::SizedQueue#deq", "Thread::SizedQueue#enq",
    "Thread::SizedQueue#initialize", "Thread::SizedQueue#max", "Thread::SizedQueue#max=", "Thread::SizedQueue#num_waiting",
    "Thread::SizedQueue#pop", "Thread::SizedQueue#push", "Thread::SizedQueue#shift", "Time#initialize",
    "Time.at", "Time.now", "TracePoint#binding", "TracePoint#callee_id",
    "TracePoint#defined_class", "TracePoint#disable", "TracePoint#enable", "TracePoint#enabled?",
    "TracePoint#eval_script", "TracePoint#event", "TracePoint#inspect", "TracePoint#instruction_sequence",
    "TracePoint#lineno", "TracePoint#method_id", "TracePoint#parameters", "TracePoint#path",
    "TracePoint#raised_exception", "TracePoint#return_value", "TracePoint#self", "TracePoint.allow_reentry",
    "TracePoint.new", "TracePoint.stat", "TracePoint.trace", "UnboundMethod#syntax_tree",
};
static int korb_trace_cmp_name(const void *a, const void *b) { return strcmp((const char *)a, *(const char *const *)b); }
/* "Owner#name" / "Owner.name" of m is in korb_trace_rb_core */
static korb_value korb_trace_owner(struct korb_vm *const vm, const struct korb_method *const m) {
    return m->kind == KORB_METHOD_BUILTIN ? korb_const_get(vm, korb_intern_lit(vm, "Kernel", 6)) : m->owner;
}
bool
korb_trace_rb_core_p(CTX *c, const struct korb_method *const m)
{
    korb_value k = korb_trace_owner(c->vm, m);
    if (!KORB_CLASS_P(k)) return false;
    const bool single = VAL2CLASS(k)->is_singleton;
    if (single) k = korb_singleton_attached_vm(c->vm, k);
    if (!KORB_CLASS_P(k)) return false;
    char *qb = NULL; size_t qz = 0;
    FILE *const qf = open_memstream(&qb, &qz);
    if (qf == NULL) return false;
    korb_fprint_class_qname(c, qf, k);
    fprintf(qf, "%c%s", single ? '.' : '#', korb_sym_name(c->vm, m->mid));
    fclose(qf);
    const bool hit = qb && bsearch(qb, korb_trace_rb_core, sizeof korb_trace_rb_core / sizeof korb_trace_rb_core[0],
                                   sizeof korb_trace_rb_core[0], korb_trace_cmp_name) != NULL;
    free(qb);
    return hit;
}

/* :c_call / :c_return of C method `m` (korb_dispatch_method's traced arm): the position is the caller's (`link`, its
 * link cell), the method and class are m's, and there is no binding (CRuby gives nil for a C method). */
static RESULT korb_trace_meth(CTX *c, korb_value *sc, uint32_t ev, const struct korb_method *m, const korb_value *link,
                              korb_value self, korb_value val, uint32_t at_file, uint32_t at_line, korb_value owner);
RESULT
korb_trace_cfunc(CTX *c, korb_value *const sc, const uint32_t ev, const struct korb_method *const m, const korb_value *const link,
                 const korb_value self, const korb_value val)
{
    return korb_trace_meth(c, sc, ev, m, link, self, val, 0, 0, KORB_UNDEF);
}
/* :c_call / :c_return of Class#new, which has no method table entry */
RESULT
korb_trace_class_new(CTX *c, korb_value *const sc, const uint32_t ev, const korb_value *const link, const korb_value self,
                     const korb_value val)
{
    static struct korb_method new_m;
    new_m.mid = c->vm->mid_new; new_m.kind = KORB_METHOD_CFUNC; new_m.owner = KORB_NIL;
    const korb_value cls = korb_builtin_class_obj(c->vm, KORB_C_CLASS);
    /* `Class.new` is CRuby's singleton method: its owner is #<Class:Class> */
    const korb_value sing = self == cls ? korb_dispatch_class(c, self) : KORB_NIL;
    return korb_trace_meth(c, sc, ev, &new_m, link, self, val, 0, 0, KORB_CLASS_P(sing) ? sing : cls);
}
/* :call / :return of a define_method'd method: at its block (`file`, `line`), the hook's caller the calling frame */
RESULT
korb_trace_bmethod(CTX *c, korb_value *const sc, const uint32_t ev, const struct korb_method *const m, const korb_value *const link,
                   const korb_value self, const korb_value val, const uint32_t file, const uint32_t line)
{
    return korb_trace_meth(c, sc, ev, m, link, self, val, file, line, KORB_UNDEF);
}
static RESULT
korb_trace_meth(CTX *c, korb_value *const sc, const uint32_t ev, const struct korb_method *const m, const korb_value *const link,
                const korb_value self, const korb_value val, const uint32_t at_file, const uint32_t at_line, const korb_value owner)
{
    struct korb_vm *const vm = c->vm;
    if (c->trace_in_hook) return RESULT_OK(KORB_NIL);
    if (m->kind == KORB_METHOD_CFUNC && m->uses_block && m->rbfn == korb_m_proc_call) return RESULT_OK(KORB_NIL);   /* an optimized call to CRuby */
    sc[4] = self;                                 /* rooted before anything that may allocate */
    sc[9] = val;
    sc[7] = owner != KORB_UNDEF ? owner : KORB_CLASS_P(korb_trace_owner(vm, m)) ? korb_trace_owner(vm, m) : korb_object_class(vm);
    uint32_t fev = ev;   /* a method CRuby writes in Ruby gives :call / :return there */
    if ((ev == KORB_TRE_C_CALL || ev == KORB_TRE_C_RETURN) && korb_trace_rb_core_p(c, m)) fev = ev == KORB_TRE_C_CALL ? KORB_TRE_CALL : KORB_TRE_RETURN;
    if (!(vm->trace_mask & fev)) return RESULT_OK(KORB_NIL);
    KORB_CFUNC_SIGS_ENSURE(c, sc + 12);            /* the c_like marks below (above the event cells) */
    korb_value *const base = korb_link_base(c, link);
    {   /* a call made by the prelude's stand-in for a C method (TracePoint#enable's own bookkeeping) is not the program's;
         * through the C methods between (Array#include? calling #==) */
        korb_value *fb = base;
        for (int k = 0; k < 4 && fb != NULL && (korb_id_get(fb) & 7u) == KORB_FID_CFUNC; k++) fb = korb_link_base(c, fb - 3);
        const struct korb_method *const hm = fb ? korb_frame_home_method_thru_eval(c, fb) : NULL;
        /* up through the prelude's own frames to the program's: inside one that is C in CRuby, nothing is the program's */
        for (korb_value *ub = fb; ub != NULL && hm != NULL && hm->core; ) {
            const struct korb_method *const um = korb_frame_home_method_thru_eval(c, ub);
            if (um == NULL || !um->core) break;
            if (um->c_like || um->hidden) return RESULT_OK(KORB_NIL);
            ub = korb_link_base(c, ub - 3);
            for (int k = 0; k < 4 && ub != NULL && (korb_id_get(ub) & 7u) == KORB_FID_CFUNC; k++) ub = korb_link_base(c, ub - 3);
        }
        if (hm != NULL && hm->core) {
            korb_value ow = hm->owner;
            if (KORB_CLASS_P(ow) && VAL2CLASS(ow)->is_singleton) ow = korb_singleton_attached_vm(vm, ow);
            if (hm->c_like || hm->hidden || ow == korb_const_get(vm, korb_intern_lit(vm, "TracePoint", 10)) ||
                hm->mid == korb_intern_lit(vm, "set_trace_func", 14) || hm->mid == korb_intern_lit(vm, "add_trace_func", 14) ||
                hm->mid == korb_intern_lit(vm, "__add_trace_func", 16))   /* the trace-func plumbing (C in CRuby) */
                return RESULT_OK(KORB_NIL);
        }
    }
    uint32_t fs = 0, ln = 0;
    if (!korb_caller_pos(c, link, &fs, &ln)) { fs = 0; ln = 0; }
    const uint32_t cln = ln;                         /* the calling frame's line: where the hook is called from */
    if (at_file != 0) { fs = at_file; ln = at_line; }
    sc[0] = korb_const_get(vm, korb_intern_lit(vm, "TracePoint", 10));
    sc[1] = LONG2FIX((long)__builtin_ctz(fev));
    sc[2] = fs ? LONG2FIX((long)fs) : KORB_NIL;
    sc[3] = LONG2FIX((long)ln);
    sc[5] = ID2SYM(m->orig_mid ? m->orig_mid : m->mid);
    sc[6] = ID2SYM(m->mid);
    sc[8] = KORB_NIL;                              /* no frame: no binding, no target keys */
    sc[10] = KORB_NIL;
    c->trace_in_hook = true;
    if (base) korb_flink_stage_at(c, base, cln);   /* the hook's caller is the calling frame, at the call's line */
    const RESULT fr = korb_trace_send_fire(c, sc);
    c->trace_in_hook = false;
    return fr;
}

/* … for a recorded node: `cur` is its cursor (the frame cells are read off it) */
static RESULT
korb_trace_fire(CTX *c, const korb_value *const cur, korb_value *const sc, const uint32_t ev,
                const struct korb_trace_rec *const r, const uint32_t line, const korb_value *const val_cell)
{
    korb_value *const base = (korb_value *)(uintptr_t)&cur[r->id_off] - KORB_ID_OFF;
    return korb_trace_fire_frame(c, sc, ev, base, &base[-1], r->file, line, val_cell);
}

/* The events with no node of their own (raise / rescue / thread begin and end / script_compiled), from their
 * cold paths: `base` the frame they happen in (or NULL), `line` 0 = that frame's current position unknown */
RESULT
korb_trace_event(CTX *c, korb_value *const sc, const uint32_t ev, korb_value *const base, const korb_value self,
                 const korb_value val)
{
    return korb_trace_event_at(c, sc, ev, base, self, val, 0);
}
RESULT
korb_trace_event_at(CTX *c, korb_value *const sc, const uint32_t ev, korb_value *const base, const korb_value self,
                    const korb_value val, uint32_t line)
{
    if (!(c->vm->trace_mask & ev) || c->trace_in_hook) return RESULT_OK(KORB_NIL);
    sc[0] = self; sc[1] = val;
    uint32_t file = 0;
    if (base && korb_frames_snapshot_at(c, c->slots, c->slots_limit, base, 0, NULL) != 0) {
        const struct korb_frame_rec *const fr = &c->vm->fscratch[0];
        const char *const f = fr->file ? fr->file : korb_bt_cur_file(c->vm);
        file = korb_intern(c->vm, f, (uint32_t)strlen(f));
        if (line == 0) line = fr->line;
    }
    return korb_trace_fire_frame(c, sc + 2, ev, base, &sc[0], file, line, &sc[1]);
}

RESULT
korb_trace_dispatch(CTX *c, struct Node *n, korb_value *slots)
{
    struct korb_vm *const vm = c->vm;
    const node_dispatcher_func_t d = n->head.kind->default_dispatcher;
    const struct korb_trace_rec *const r = korb_trace_rec_of(vm, n);
    if (UNLIKELY(r == NULL || c->trace_in_hook || !vm->trace_swapped)) return d(c, n, slots);
    const uint32_t mask = vm->trace_mask;
    uint32_t open = 0, close = 0;
    if (r->kind & KORB_TR_CALL) { open = KORB_TRE_CALL; close = KORB_TRE_RETURN; }
    else if (r->kind & KORB_TR_BCALL) { open = KORB_TRE_B_CALL; close = KORB_TRE_B_RETURN; }
    else if (r->kind & KORB_TR_CLASS) { open = KORB_TRE_CLASS; close = KORB_TRE_END; }
    if (r->kind & KORB_TR_LINE) c->trace_ret_line = 0;
    if (open & mask) CHECK(korb_trace_fire(c, slots, slots, open, r, r->body_line, NULL));
    if ((r->kind & KORB_TR_LINE) && (vm->trace_mask & KORB_TRE_LINE)) CHECK(korb_trace_fire(c, slots, slots, KORB_TRE_LINE, r, r->line, NULL));
    const struct korb_trace_rec *const prev_rec = c->trace_cur_rec;
    korb_value *const prev_base = c->trace_cur_base;
    c->trace_cur_rec = r; c->trace_cur_base = (korb_value *)(uintptr_t)&slots[r->id_off] - KORB_ID_OFF;   /* a body too (`def m = expr`) */
    RESULT res = d(c, n, slots);
    c->trace_cur_rec = prev_rec; c->trace_cur_base = prev_base;
    if ((r->kind & KORB_TR_LINE) && res.state == KORB_RETURN && c->trace_ret_line == 0) c->trace_ret_line = r->line;   /* the `return`'s line */
    if (close & vm->trace_mask && vm->trace_swapped) {
        const uint32_t line = (res.state == KORB_RETURN && c->trace_ret_line) ? c->trace_ret_line : r->end_line;
        c->trace_ret_line = 0;
        slots[0] = res.value;                         /* rooted across the hook */
        slots[1] = res.state == KORB_RAISE ? KORB_NIL : res.value;
        const RESULT fr = korb_trace_fire(c, slots, slots + 2, close, r, line, &slots[1]);
        if (UNLIKELY(fr.state != KORB_NORMAL)) return fr;
        res.value = slots[0];
    }
    return res;
}

/* __trace_hooks(mask) (prelude TracePoint): the union of the enabled TracePoints' events */
static RESULT
korb_bi_trace_hooks(CTX *c, korb_value *slots, korb_slice a)
{
    const uint32_t mask = (uint32_t)FIX2LONG(KORB_SLICE_GET(a, 0));
    if (mask & KORB_TRE_CFUNCS) KORB_CFUNC_SIGS_ENSURE(c, slots);   /* the c_like marks: those prelude methods are C methods */
    if ((c->vm->trace_mask ^ mask) & KORB_TRE_CFUNCS) { korb_caches_flush(c->vm); korb_dc_unbind_all(c->vm); }   /* C entries leave / rejoin the caches */
    c->vm->trace_mask = mask;
    korb_trace_force_ops(c->vm, (mask & KORB_TRE_CFUNCS) != 0);
    korb_trace_swap(c->vm, (mask & KORB_TRE_SWAP) != 0);
    return RESULT_OK(KORB_NIL);
}

/* Method / UnboundMethod / Proc #__trace_key: what korb_trace_frame_key gives the frames it runs */
static RESULT
korb_m_tp_target_key(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    (void)slots; (void)a;
    const korb_value v = KORB_REF_GET(self);
    if (KORB_PROC_P(v)) {
        const KorbProc *const p = VAL2PROC(v);
        return RESULT_OK(p->iseq != NULL && p->iseq != KORB_BLK_CPROC ? LONG2FIX((long)(uintptr_t)p->iseq) : KORB_NIL);
    }
    const KorbMethod *const mo = VAL2METH(v);
    const struct korb_method *m = mo->entry;
    if (m == NULL) {
        const korb_value k = KORB_CLASS_P(mo->owner) ? mo->owner : korb_dispatch_class(c, mo->recv);
        m = KORB_CLASS_P(k) ? korb_class_find_method(k, mo->mid, NULL) : NULL;
    }
    return RESULT_OK(m != NULL && m->kind == KORB_METHOD_ISEQ ? LONG2FIX((long)(uintptr_t)m->body) : KORB_NIL);
}

/* An event's frame handle (TracePoint.__fire's `frame`): the base, while it is a live frame of this thread's stack */
static korb_value *
korb_trace_handle_base(const CTX *const c, const korb_value h)
{
    if (!FIXNUM_P(h)) return NULL;
    korb_value *const base = (korb_value *)(uintptr_t)FIX2LONG(h);
    return base > c->slots && base < c->slots_limit ? base : NULL;
}
/* __trace_binding(frame, self) / __trace_keys(frame) / __trace_path(file): TracePoint#binding, the keys
 * enable(target:) matches, #path — made only when asked */
static RESULT
korb_bi_trace_binding(CTX *c, korb_value *slots, korb_slice a)
{
    korb_value *const base = korb_trace_handle_base(c, KORB_SLICE_GET(a, 0));
    if (base == NULL) return RESULT_OK(KORB_NIL);
    slots[0] = KORB_SLICE_GET(a, 1);
    return korb_binding_at_frame(c, slots + 1, base, slots[0], 0, 0);
}
static RESULT
korb_bi_trace_keys(CTX *c, korb_value *slots, korb_slice a)
{
    korb_value *const base = korb_trace_handle_base(c, KORB_SLICE_GET(a, 0));
    if (base == NULL) return RESULT_OK(KORB_NIL);
    korb_value keys[16];
    const uint32_t nk = korb_trace_frame_keys(c, base, keys, 16);
    slots[0] = UNWRAP(korb_ary_new(c, slots + 1, nk));
    for (uint32_t i = 0; i < nk; i++) CHECK(korb_ary_push_val(c, slots + 1, KORB_REF_AT(&slots[0]), keys[i]));
    return RESULT_OK(slots[0]);
}
static RESULT
korb_bi_trace_path(CTX *c, korb_value *slots, korb_slice a)
{
    const korb_value f = KORB_SLICE_GET(a, 0);
    if (!FIXNUM_P(f)) return RESULT_OK(KORB_NIL);
    const char *const path = korb_sym_name(c->vm, (uint32_t)FIX2LONG(f));
    return korb_str_new(c, slots, path, (uint32_t)strlen(path));
}

/* __trace_reentry(flag): TracePoint.allow_reentry lets events through inside a hook; answers the old state */
static RESULT
korb_bi_trace_reentry(CTX *c, korb_value *slots, korb_slice a)
{
    (void)slots;
    const bool prev = c->trace_in_hook;
    c->trace_in_hook = KORB_TRUTHY(KORB_SLICE_GET(a, 0));
    return RESULT_OK(prev ? KORB_TRUE : KORB_FALSE);
}

/* ---- ObjectSpace.trace_object_allocations ----------------------------------------------------------------- */

/* aro_gc_alloc_raw's hook (every allocation goes there while tracing: see korb_alloc_trace_set).  Inside the
 * allocator: no allocation here (the table is libc). */
static void
korb_alloc_trace_hook(void *const ctx, void *const payload)
{
    CTX *const c = ctx;
    struct korb_vm *const vm = c->vm;
    const struct korb_trace_rec *const r = c->trace_cur_rec;
    if (r == NULL) return;                                /* not under user code */
    const struct korb_method *m = NULL;
    const korb_value *const cf = (c->cfunc_link & 1u) ? korb_flink_ptr(c->cfunc_link) : NULL;
    if (cf != NULL && cf > c->trace_cur_base && (korb_id_get(cf) & 7u) == KORB_FID_CFUNC)
        m = (const struct korb_method *)(uintptr_t)(korb_id_get(cf) & ~(korb_value)7u);   /* a C method running for the statement */
    else if (c->trace_cur_base != NULL)
        m = korb_frame_home_method_thru_eval(c, c->trace_cur_base);
    if (vm->alloc_n == vm->alloc_cap) {
        vm->alloc_cap = vm->alloc_cap ? vm->alloc_cap * 2 : 1024;
        vm->alloc_recs = realloc(vm->alloc_recs, sizeof(*vm->alloc_recs) * vm->alloc_cap);
        if (!vm->alloc_recs) { fprintf(stderr, "koruby: out of memory (allocation records)\n"); abort(); }
    }
    vm->alloc_recs[vm->alloc_n] = (struct korb_alloc_rec){ r->file, r->line ? r->line : r->body_line, m, ARO_GC_COMMON(c)->stats.gc_count };
    korb_wtab_put(&vm->alloc_tab, (korb_value)(uintptr_t)payload, LONG2FIX((long)vm->alloc_n));
    vm->alloc_n++;
}

static void
korb_alloc_trace_set(CTX *const c, const bool on)
{
    struct korb_vm *const vm = c->vm;
    AroGcCommonState *const g = ARO_GC_COMMON(c);
    aro_gc_request_cancel(c);   /* a pending request would otherwise pass for STRESS here */
    if (on) {
        vm->alloc_saved_stress = g->stress; vm->alloc_saved_iv = g->stress_interval;
        if (!g->stress) { g->stress = true; g->stress_interval = UINT64_MAX; }   /* every allocation to the hook, none collects */
        g->alloc_hook = korb_alloc_trace_hook;
        vm->trace_mask |= KORB_TRE_ALLOC;
    } else {
        g->alloc_hook = NULL;
        g->stress = vm->alloc_saved_stress; g->stress_interval = vm->alloc_saved_iv;
        vm->trace_mask &= ~KORB_TRE_ALLOC;
    }
    korb_trace_swap(vm, (vm->trace_mask & KORB_TRE_SWAP) != 0);
}

/* __alloc_trace(op[, obj]): 0 start / 1 stop (nested; answers the depth left) / 2 clear /
 * 3 obj's [file, line, class path, method id, generation] or nil */
static RESULT
korb_bi_alloc_trace(CTX *c, korb_value *slots, korb_slice a)
{
    struct korb_vm *const vm = c->vm;
    switch (FIX2LONG(KORB_SLICE_GET(a, 0))) {
      case 0:
        if (vm->alloc_depth++ == 0) korb_alloc_trace_set(c, true);
        return RESULT_OK(LONG2FIX((long)vm->alloc_depth));
      case 1:
        if (vm->alloc_depth > 0 && --vm->alloc_depth == 0) korb_alloc_trace_set(c, false);
        return RESULT_OK(LONG2FIX((long)vm->alloc_depth));
      case 2:
        vm->alloc_tab.cnt = 0;
        if (vm->alloc_tab.idx) memset(vm->alloc_tab.idx, 0, sizeof(uint32_t) * ((size_t)vm->alloc_tab.idx_mask + 1));
        vm->alloc_n = 0;
        return RESULT_OK(KORB_NIL);
      default: {
        const korb_value obj = KORB_SLICE_GET(a, 1);
        if (!AROH_IS_GC_OBJECT(obj)) return RESULT_OK(KORB_NIL);
        const int32_t i = korb_wtab_find(&vm->alloc_tab, obj);
        if (i < 0) return RESULT_OK(KORB_NIL);
        const struct korb_alloc_rec ar = vm->alloc_recs[FIX2LONG(vm->alloc_tab.val[i])];
        slots[0] = UNWRAP(korb_ary_new(c, slots + 1, 5));
        const char *const f = korb_sym_name(vm, ar.file);
        slots[1] = UNWRAP(korb_str_new(c, slots + 2, f, (uint32_t)strlen(f)));
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), slots[1]));
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), LONG2FIX((long)ar.line)));
        const korb_value owner = ar.m && KORB_CLASS_P(ar.m->owner) && !VAL2CLASS(ar.m->owner)->is_singleton ? ar.m->owner : KORB_NIL;
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), owner));   /* the prelude names it (Module#name) */
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), ar.m ? ID2SYM(ar.m->orig_mid ? ar.m->orig_mid : ar.m->mid) : KORB_NIL));
        CHECK(korb_ary_push_val(c, slots + 2, KORB_REF_AT(&slots[0]), LONG2FIX((long)ar.gen)));
        return RESULT_OK(slots[0]);
      }
    }
}
