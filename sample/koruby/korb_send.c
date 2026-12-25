/* koruby — korb_send.c: メソッド呼び出し（send / call / invoke / super）
 * korb_runtime.c の末尾で #include（同じ翻訳単位）。前方宣言は korb_runtime.c の側に並べてある。
 *
 * ==== 呼び出し早わかり解説 ====================================================================
 *
 * 用語
 *   send    受け手を書いた呼び出し `recv.m(...)`。ノードは node_send*。public だけ（private は self. のみ）。
 *   call    受け手を書かない呼び出し `m(...)`。ノードは node_call*。self に対して private も呼べる。
 *   invoke  呼び先が決まった後、フレームを作って本体に入ること（§6）。
 *   ic      サイトごとのインラインキャッシュ struct korb_inlcache（node.h）: (受け手のクラス, method_serial) → メソッド。
 *           ic->kind が INSTANCE / INSTANCE_VIS（private・protected）/ NEW / SEND（ほか node_caseeq の CASEEQ）。
 *           鍵は受け手の klass 語。クラスの受け手ならそのメタクラス（最初の send で作る）。
 *           ic->body は呼び先の入口 SD（単純メソッドの node_simple_entry、attr reader）、ic->ekey はそれがあるときの klass
 *           （無ければ KORB_IC_NONE）で、SD の当たりは ic->ekey と受け手の klass 語の比較 1 回。埋めるのは korb_ic_fill。
 *           ic->cfunc_ok は korb_send_alt の型札での当たり判定（組み込みの受け手のメソッド）。
 *   SD      ASTro の specialized dispatcher。ノードごとに C に焼いた評価関数（AOT）。インタプリタは node_dispatch.c。
 *
 * フレームの形（呼ぶ側が積む）
 *       [identity][link][EP][self][arg0 ... argN-1][locals ...]
 *        base[-4] base[-3] base[-2] base[-1] base[0]
 *   @framehdr の付いたノード（node_send / node_call ほか 15 種、koruby_gen.rb）は、引数を積む前にヘッダ 3 セルを
 *   空けて 0 を書く（link にはフレームリンク）。呼ばれる側はそのまま base = slots - argc で走り、self もコピーしない。
 *   C からの送信（korb_send / korb_send_impl_vis）は [recv, args] を詰めて積むので、入口で一度ずらしてヘッダを作る。
 *
 * 受け手ありの send（§1, §2, §4）。上ほど速い
 *   node_send（node.def。AOT ではサイトごとの SD）
 *    ├ 受け手の klass 語が ic->klass と一致し入口あり → korb_invoke_entry_ic（node.h, inline）→ 呼び先の入口 SD
 *    └ korb_send_alt（外れ側、全サイトで 1 つ）
 *        ├ 型札で当たり: 組み込みの受け手の Ruby メソッド → korb_send_entry_hit / C メソッド → korb_send_cfunc_hit
 *        ├ 多相（pmulti）の地点の 2〜4 個目のクラス: ic->more（entry 1〜3）→ korb_ptab_call。5 個目からは vm->ptab
 *        └ korb_send_cached: 鍵（受け手の klass 語）の比較 1 回のあと、ic の
 *            種類で呼び方を選ぶ（C メソッド、Klass.new = korb_new_with_init、省略可能引数 =
 *            korb_invoke_opt、define_method = korb_invoke_dm_simple、attr_writer、kw の既定値、private / protected =
 *            korb_send_ic_dispatch）
 *            └ korb_send_cached_full: refinement、send / public_send、クラスの受け手、外れたら探して ic を埋め直す
 *                └ korb_send_impl_vis（§4）: 何でも扱う遅い経路（method_missing、NoMethodError、可視性、
 *                    組み込みの特別扱い）。C からの korb_send / korb_send_vis もここに来る。
 *   AOT のインライン送信（enum korb_sdi、node.def の EVAL_node_send_inl_*）が外れたら korb_send_site → 上と同じ。
 *   kw: korb_send_kw。ブロック: korb_send_blk_ic(_x)、渡すだけの &blk は korb_send_blk_fwd、外れは korb_send_blk(_x)。
 *   &. と splat は korb_send_vis / korb_send_cached。
 *
 * 受け手なしの call（§3）
 *   node_call
 *    ├ self が普通のユーザーオブジェクトで ic が一致 → korb_invoke_entry_ic
 *    └ korb_call_cached: main のトップレベル def（cc）、特異クラス持ちの self、C メソッド、attr ほか
 *        └ korb_call_impl: method_missing / NoMethodError、send / __send__ / public_send は korb_call_send → §5
 *   kw: korb_call_kw（宣言順に並んだ kw は korb_invoke_kw_dense）。ブロック: korb_call_blk_ic / korb_call_blk /
 *   korb_call_blk_fwd。splat: korb_call。
 *
 * 振り分けと invoke（§5, §6）
 *   korb_dispatch_method: m->kind で BUILTIN / ATTR_R / ATTR_W / CFUNC / DM / ISEQ に分ける。
 *   ISEQ の invoke は呼び出しの形で選ぶ:
 *     korb_invoke_simple（node.h, inline）   必須引数だけ・ブロックを使わない
 *     korb_invoke_blk                         必須引数だけ・ブロックを使う
 *     korb_invoke_opt / korb_invoke_opt_blk   省略可能引数（既定値は呼ばれる側のスコープで評価）
 *     korb_invoke_kw_simple / _kw_viahash     キーワード（Hash を作らずに束縛 / **rest などは Hash 経由）
 *     korb_invoke_method                      どれでもない一般形（rest・post・**・&blk、Klass.new の initialize）
 *   入口 SD を持つ単純メソッドは、呼ぶ側の korb_invoke_entry_ic が identity を書いて入口に飛ぶだけ。
 *   戻りが NORMAL でない（例外・return・フレームの env が逃げた）ときは §7 の *_ret_cold に出る（速い道は 1 回の比較だけ）。
 *
 * super（§8）
 *   node_super* → korb_super（サイトのキャッシュ korb_supcache が当たれば korb_invoke_simple）→ korb_super_slow。
 *   次のメソッドは korb_super_find（self の MRO で定義クラスの次）。define_method の本体と、それが生き残った Proc
 *   からの super は korb_dm_body_frame_p / korb_dm_entry_on_chain で呼び元を決める。
 *
 * 残っている重なり
 *   - 当たりの近道は korb_send_alt（型札）と korb_send_cached（鍵）の 2 段。型札を鍵の比較に替えると Redmine が
 *     1.4〜2.3% 遅かった（ideas/rejected/koruby-cfunc-hit-by-klass-word.md）。
 * ============================================================================================ */

/* ====================================================================================================
 * 1. 受け手ありの send（node_send とその仲間）: 入口と当たりの近道
 * ==================================================================================================== */

/* a whole node_send out of line (sdi28): the AOT inline sends' (KORB_SDI_DEFX) plain-send fallback, one copy */
__attribute__((noinline)) RESULT
korb_send_site(CTX *c, korb_value *slots, uint32_t mid, int32_t self_off, uint32_t argv_cnt, struct korb_inlcache *ic)
{
    const uint32_t argc = argv_cnt - 1;
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (LIKELY(AROH_IS_GC_OBJECT(recv) && ic->ekey == korb_hdr_klass(recv)))
        return korb_invoke_entry_ic_c(c, slots, ic, argc);
    const korb_value caller_self = (self_off == INT32_MIN) ? KORB_UNDEF : slots[self_off];
    return korb_send_alt(c, slots, mid, slots[-(korb_sword_t)argv_cnt - 2], argc, ic, caller_self);
}

static inline bool korb_send_user_p(struct korb_vm *const vm, const korb_value klass, const uint32_t mid);   /* fwd */
/* `o.send(:m, ...)` / `__send__` whose (class, name) the site's KORB_IC_SEND holds, with korb_send_cached_full's guards */
static inline bool
korb_send_sym_hit_p(CTX *c, const korb_value *slots, uint32_t mid, uint32_t argc, const struct korb_inlcache *ic, korb_value key)
{
    struct korb_vm *const vm = c->vm;
    return ic->kind == KORB_IC_SEND && ic->klass == key && key != KORB_NIL && mid != vm->mid_public_send &&
           slots[-(korb_sword_t)argc] == ID2SYM(ic->smid) && LIKELY(c->refinements == KORB_NIL) &&
           !korb_send_user_p(vm, key, mid) && !(vm->send_undef_cnt != 0 && korb_method_undefed_p(vm, key, mid));
}
/* the name dropped (the args slide down one cell, the receiver and the window's header stay), then m: its entry when the
 * rest is its fixed arity, as a plain cached send would take it */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_sym_hit(CTX *c, korb_value *slots, korb_flink flink, uint32_t argc, const struct korb_inlcache *ic, korb_value recv)
{
    struct korb_method *const m = ic->m;
    korb_value *const a = slots - argc;
    switch (argc) {   /* not a memmove call for the usual one or two */
      case 1: break;
      case 2: a[0] = a[1]; break;
      case 3: a[0] = a[1]; a[1] = a[2]; break;
      default: for (uint32_t j = 0; j + 1 < argc; j++) a[j] = a[j + 1]; break;
    }
    korb_value *const ns = slots - 1;
    const uint32_t n = argc - 1;
    if (m->kind == KORB_METHOD_ISEQ && m->simple_entry != NULL && n == (uint32_t)m->params_cnt) {
        korb_id_set(ns - n, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
        NODE *const e = m->simple_entry;
        const RESULT r = (*e->head.dispatcher)(c, e, ns);
        if (LIKELY(r.state == KORB_NORMAL)) return r;
        return korb_call_ret_cold_s(c, r, ns, n, ic->smid);
    }
    if (m->kind == KORB_METHOD_ISEQ && m->is_simple)
        return korb_invoke_simple(c, ns, m, n, korb_flink_line(flink), ic->smid, recv, ic->def_class);
    return korb_dispatch_method(c, ns, m, ic->smid, korb_flink_line(flink), n, ic->def_class, NULL, NULL, NULL, KORB_FLINK_FRAMED(flink));
}
/* `Klass.new` of a plain user class on its NEW cache: korb_send_cached's NEW hit without its instance-kind tests and the
 * korb_class_new_kind call (railsbench: 150k an iteration) */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_new_hit(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                  struct korb_inlcache *ic, korb_value caller_self)
{
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (LIKELY(c->refinements == KORB_NIL && mid == c->vm->mid_new && ic->m != NULL && AROH_IS_GC_OBJECT(recv) &&
               korb_hdr_klass(recv) == ic->klass && KORB_CLASS_P(recv))) {
        const KorbClass *const k = VAL2CLASS(recv);
        if (LIKELY(k->new_kind == 1 && k->new_kind_serial == c->vm->method_serial))
            return korb_new_with_init(c, slots, flink, argc, ic->m, ic->def_class, recv, KORB_FLINK_FRAMED(flink));
    }
    return korb_send_cached(c, slots, mid, flink, argc, ic, caller_self);
}
/* node_send past its instance hit (sdi20): the receiver's class against the cache's — a C method, an immediate's Ruby
 * method with an entry — then the NEW cache, then korb_send_cached.  One copy for every site. */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_refno(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                struct korb_inlcache *ic, korb_value caller_self);   /* fwd */
static inline const struct korb_ic_ent *
korb_ic_more_at(const struct korb_ic_ent *more, korb_value klass, uint32_t mid, uint32_t argc);   /* fwd */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_ptab_call(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, struct korb_method *m, struct Node *body);   /* fwd */
/* korb_send_alt past entry 0 at a site with entries 1-3: them (before korb_send_cached's key), else the rest of korb_send_alt */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_more(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
               struct korb_inlcache *ic, korb_value caller_self)
{
    if (LIKELY(c->refinements == KORB_NIL)) {
        const korb_value recv = slots[-(korb_sword_t)argc - 1];
        const korb_value k = LIKELY(AROH_IS_GC_OBJECT(recv)) ? korb_hdr_klass(recv) : c->vm->sdi_cls[recv & 63u];
        const struct korb_ic_ent *const e = korb_ic_more_at(ic->more, k, mid, argc);
        if (e != NULL) return korb_ptab_call(c, slots, mid, flink, argc, e->m, e->body);
    }
    if (ic->kind == KORB_IC_NEW) return korb_send_new_hit(c, slots, mid, flink, argc, ic, caller_self);
    if (UNLIKELY(ic->kind == KORB_IC_REFNO)) return korb_send_refno(c, slots, mid, flink, argc, ic, caller_self);
    return korb_send_cached(c, slots, mid, flink, argc, ic, caller_self);
}
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_alt(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
              struct korb_inlcache *ic, korb_value caller_self)
{
    if (LIKELY(c->refinements == KORB_NIL) &&   /* refinements are lexical: only a refined scope's call can see one */
        ic->cfunc_ok) {
        const korb_value recv = slots[-(korb_sword_t)argc - 1];
        if (korb_recv_ic_hit(c->vm, recv, ic)) {
            if (ic->ekey != KORB_IC_NONE) return korb_send_entry_hit(c, slots, ic, argc, mid);   /* an immediate's Ruby method */
            return korb_send_cfunc_hit(c, slots, mid, flink, argc, ic->m);
        }
    }
    if (UNLIKELY(ic->more != NULL)) return korb_send_more(c, slots, mid, flink, argc, ic, caller_self);   /* out of line: keeps this frame */
    if (ic->kind == KORB_IC_NEW) return korb_send_new_hit(c, slots, mid, flink, argc, ic, caller_self);
    if (UNLIKELY(ic->kind == KORB_IC_REFNO)) return korb_send_refno(c, slots, mid, flink, argc, ic, caller_self);
    return korb_send_cached(c, slots, mid, flink, argc, ic, caller_self);
}

/* an immediate receiver's Ruby method hit (korb_send_alt's class test): korb_invoke_entry_ic out of line, so korb_send_alt's
 * C-method hit keeps its small frame */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_entry_hit(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argc, uint32_t mid)
{
    return korb_invoke_entry_ic_c(c, slots, ic, argc);
}

/* the C-method hit of korb_send_alt's class test (node_send's miss side): its own frame holds framed / saved /
 * flink / mid across the method.  6 arguments: no stack slot. */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_cfunc_hit(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, const struct korb_method *m)
{
    return korb_cfunc_call(c, slots, mid, flink, argc, m);
}

/* a site whose class changed twice to another method (pmulti): its other classes' (klass → method, entry) pairs live in
 * vm->ptab, looked at before korb_ic_same_method's lookup and the refill (railsbench: 130k refills an iteration on 63
 * two-class sites and 125k on 26 with more; a miss, refill and generic call cost ~410 instructions, mb poly2) */
static inline struct korb_ptab_ent *
korb_ptab_slot(const struct korb_vm *const vm, const struct korb_inlcache *const ic, const korb_value klass)
{
    const uint32_t h = ((uint32_t)((uintptr_t)ic >> 3) * 2654435761u) ^ ((uint32_t)((uintptr_t)klass >> 4) * 40503u);
    return &vm->ptab[h & (KORB_PTAB_N - 1)];
}
static inline const struct korb_ptab_ent *
korb_ptab_find(const CTX *const c, const struct korb_inlcache *const ic, const korb_value klass, const uint32_t mid, const uint32_t argc)
{
    const struct korb_vm *const vm = c->vm;
    if (vm->ptab == NULL || (vm->trace_mask & KORB_TRE_CFUNCS)) return NULL;
    const struct korb_ptab_ent *const e = korb_ptab_slot(vm, ic, klass);
    return (e->serial == vm->method_serial && e->ic == ic && e->klass == klass && e->mid == mid && e->argc == argc) ? e : NULL;
}
/* a pmulti site's entries 1-3 (ic->more): the first three other classes since the last flush, which is also what keeps
 * them current (as entry 0); the rest go to vm->ptab.  Filled only outside refinements, so a hit needs none in scope. */
static inline const struct korb_ic_ent *
korb_ic_more_at(const struct korb_ic_ent *const more, const korb_value klass, const uint32_t mid, const uint32_t argc)
{
    const uint64_t key = KORB_IC_ENT_KEY(mid, argc);
    for (uint32_t i = 0; i < KORB_IC_MORE; i++)
        if (more[i].klass == klass && more[i].key == key) return &more[i];
    return NULL;
}
static bool
korb_ic_more_put(struct korb_vm *const vm, struct korb_inlcache *const ic, const korb_value klass, struct korb_method *const m,
                 const korb_value def_class, const uint32_t mid, const uint32_t argc, struct Node *const body)
{
    if (ic->reg_next == KORB_IC_NOREG || ic->reg_next == NULL) return false;   /* only a listed cache is flushed */
    struct korb_ic_ent *more = ic->more;
    if (more == NULL) {
        if ((more = malloc(KORB_IC_MORE * sizeof *more)) == NULL) return false;
        for (uint32_t i = 0; i < KORB_IC_MORE; i++) more[i].klass = KORB_IC_NONE;
        ic->more = more;
    }
    for (uint32_t i = 0; i < KORB_IC_MORE; i++) {
        if (more[i].klass != KORB_IC_NONE) continue;
        more[i] = (struct korb_ic_ent){ .klass = klass, .key = KORB_IC_ENT_KEY(mid, argc), .m = m, .def_class = def_class, .body = body };
        return true;
    }
    return false;   /* full: kept as they are (a profile reads the first four classes) */
}
/* the pair a miss resolved, kept when a call can go straight to it (the entry for this argc, or a C method taking it)
 * as an instance cache hit would: in the site's own entries, then vm->ptab; marked looked, so a change of it flushes */
static bool
korb_ptab_put(CTX *const c, struct korb_inlcache *const ic, const korb_value klass, struct korb_method *const m,
              const korb_value def_class, const uint32_t mid, const uint32_t argc, const korb_value *const slots, const bool bare,
              struct Node **const body_out)
{
    struct korb_vm *const vm = c->vm;
    if (!KORB_CLASS_P(klass) || (m->visibility != 0 && !bare) || (vm->trace_mask & KORB_TRE_CFUNCS) ||
        (UNLIKELY(vm->refinements_active) && m->refine_set != KORB_NIL)) return false;
    struct Node *body = NULL;
    if (argc != 0 && korb_kwargs_hash_p(slots[-1])) {   /* a keywords site: no entry (korb_ic_kwsite) */
    } else if (m->simple_entry != NULL && argc == (uint32_t)m->params_cnt) body = m->simple_entry;
    else if (m->opt_entries != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt) body = m->opt_entries[argc - m->req_cnt];
    if (body == NULL && !(m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc) && !(bare && m->uses_block)))
        return false;
    *body_out = body;
    korb_mid_looked(vm, mid); korb_class_mark_looked(klass, mid);
    if (c->refinements == KORB_NIL && korb_ic_more_put(vm, ic, klass, m, def_class, mid, argc, body)) return true;
    if (vm->ptab == NULL && (vm->ptab = calloc(KORB_PTAB_N, sizeof *vm->ptab)) == NULL) return false;
    struct korb_ptab_ent *const e = korb_ptab_slot(vm, ic, klass);
    e->serial = vm->method_serial; e->ic = ic; e->klass = klass; e->m = m; e->def_class = def_class; e->body = body;
    e->mid = mid; e->argc = argc;
    return true;
}
static __attribute__((noinline, no_stack_protector)) RESULT
korb_ptab_call(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, struct korb_method *const m, struct Node *const body)
{
    if (body == NULL) return korb_cfunc_call(c, slots, mid, flink, argc, m);
    if (argc != 0) korb_kwargs_unmark_pos(c, slots, &slots[-1]);
    korb_id_set(slots - argc, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
    const RESULT r = (*body->head.dispatcher)(c, body, slots);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return korb_call_ret_cold_e(c, r, slots, argc);
}
/* a pmulti site's other class: its own entries, then vm->ptab */
static inline bool
korb_poly_find(const CTX *const c, const struct korb_inlcache *const ic, const korb_value klass, const uint32_t mid, const uint32_t argc,
               struct korb_method **const m_out, struct Node **const body_out)
{
    if (ic->more != NULL && LIKELY(c->refinements == KORB_NIL)) {
        const struct korb_ic_ent *const e = korb_ic_more_at(ic->more, klass, mid, argc);
        if (e != NULL) { *m_out = e->m; *body_out = e->body; return true; }
    }
    const struct korb_ptab_ent *const pe = korb_ptab_find(c, ic, klass, mid, argc);
    if (pe == NULL) return false;
    *m_out = pe->m; *body_out = pe->body;
    return true;
}

/* `key` is another class than a live instance cache's and reaches the cached method itself (a base class's method on the
 * instances of several subclasses): true from the second such change on, so the site keeps its key and calls the cached
 * entry instead of a refill at every alternation (railsbench: korb_send_cached_full + korb_ic_fill + korb_dispatch_method).
 * The first change refills as before: a site whose class changed for good gets its fast path back. */
static inline bool
korb_ic_same_method(CTX *c, struct korb_inlcache *ic, const korb_value key, const uint32_t mid)
{
    if (ic->kind != KORB_IC_INSTANCE || ic->klass == KORB_IC_NONE || ic->m == NULL || !KORB_CLASS_P(key)) return false;
    korb_value def = KORB_NIL;
    if (korb_mcache_find(c->vm, key, mid, &def) != ic->m || def != ic->def_class) return false;
    if (ic->cflip) return true;
    ic->cflip = 1;
    return false;
}

/* every cache hit node_send's SD and korb_send_alt's class test leave: one key compare, then the cached kind picks
 * the call; anything else is korb_send_cached_full's lookup and fill */
__attribute__((no_stack_protector)) RESULT
korb_send_cached(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                 struct korb_inlcache *ic, korb_value caller_self)
{
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    struct korb_method *const m = ic->m;
    if (m != NULL && (!korb_site_refined(c) || korb_refsite_plain_p(c, mid, m))) {
        korb_value key = korb_value_klass(c->vm, recv);
        /* writes the word; a class without its metaclass gets one in korb_send_cached_full */
        if (UNLIKELY(key == KORB_NIL) && AROH_IS_GC_OBJECT(recv) && !KORB_CLASS_P(recv)) key = korb_dispatch_class(c, recv);
        if (ic->pmulti && ic->klass != key && key != KORB_NIL) {   /* a polymorphic site's other class */
            struct korb_method *pm; struct Node *pb;
            if (korb_poly_find(c, ic, key, mid, argc, &pm, &pb)) return korb_ptab_call(c, slots, mid, flink, argc, pm, pb);
        }
        if ((ic->klass == key && key != KORB_NIL) || korb_ic_same_method(c, ic, key, mid)) {
            if (LIKELY(ic->kind == KORB_IC_INSTANCE)) {
                if (m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc))
                    return korb_cfunc_call(c, slots, mid, flink, argc, m);   /* inline: the hit most sends that get here take */
                if (ic->ekey != KORB_IC_NONE) return korb_invoke_entry_ic_c(c, slots, ic, argc);
                if (korb_opt_call_p(m, argc))                    /* `o.m(a)` of `def m(a, b = 1)` */
                    return korb_invoke_opt(c, slots, m, argc, korb_flink_line(flink), mid);
                if (m->kind == KORB_METHOD_DM && c->def_definee == KORB_NIL && korb_dm_simple_p(VAL2PROC(m->dm_proc)->iseq, argc))
                    return korb_invoke_dm_simple(c, slots, m, argc, mid, flink);   /* `define_method(:m) { |a| ... }` */
                if (m->kind == KORB_METHOD_ATTR_W && argc == 1)   /* psych's node.start_line = ...: 4 x 180k per load */
                    return korb_attr_write(c, slots, m, korb_flink_line(flink));
                /* `o.m(a)` of `def m(a, k: 1)`: no keywords to bind but the defaults (liquid's find_variable: 34k per iteration) */
                if (m->kind == KORB_METHOD_ISEQ && m->kw_info != NULL && korb_kw_fast_eligible(m) && !(argc != 0 && korb_kwargs_hash_p(slots[-1])))
                    return korb_invoke_kw_simple(c, slots, m, argc, NULL, 0, korb_flink_line(flink), mid, recv, ic->def_class);
                return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
            }
            if (ic->kind == KORB_IC_INSTANCE_VIS)   /* private / protected (InheritableOptions#_get: 33k an iteration) */
                return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
            if (korb_send_sym_hit_p(c, slots, mid, argc, ic, key)) return korb_send_sym_hit(c, slots, flink, argc, ic, recv);
            if (ic->kind == KORB_IC_NEW && mid == c->vm->mid_new && korb_class_new_kind(c, recv) == 1)   /* psych: 2M per load */
                return korb_new_with_init(c, slots, flink, argc, m, ic->def_class, recv, KORB_FLINK_FRAMED(flink));
        }
    }
    return korb_send_cached_full(c, slots, mid, flink, argc, ic, caller_self);
}

/* What to do after an instance-kind ic hit (korb_send_cached's other kinds, korb_send_cached_full's refined site). */
static inline RESULT
korb_send_ic_dispatch(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                 struct korb_inlcache *ic, korb_value recv, korb_value caller_self)
{
    const bool framed = KORB_FLINK_FRAMED(flink);
    if (LIKELY(ic->ekey != KORB_IC_NONE)) return korb_invoke_entry_ic_c(c, slots, ic, argc);
    const uint32_t line = korb_flink_line(flink);
    struct korb_method *const m = ic->m;
    if (UNLIKELY(ic->kind == KORB_IC_INSTANCE_VIS && caller_self != KORB_UNDEF)) {   /* cached private/protected — guard the cached entry (no re-lookup) */
        bool mm_handled = false;
        const RESULT vr = korb_check_call_vis(c, slots, m, mid, line, recv, (ic->nonself && m->visibility == 1) ? KORB_VIS_OUTSIDE : caller_self,
                                              ic->def_class, argc, &mm_handled, korb_flink_site_link(flink, slots - (korb_sword_t)argc - 3));
        if (mm_handled || vr.state != KORB_NORMAL) return vr;
    }
    if (LIKELY(m->kind == KORB_METHOD_ISEQ && m->is_simple))   /* hot path: inlines invoke_simple, skips dispatch_method PLT */
        return korb_invoke_simple(c, slots, m, argc, line, mid, recv, ic->def_class);
    if (m->kind == KORB_METHOD_ATTR_R) {                        /* attr/struct reader: inline ivar load, skip dispatch_method PLT */
        if (UNLIKELY(argc != 0)) return korb_raise_attr_arity(c, slots, line, argc);
        return RESULT_OK(korb_ivar_get(c, recv, ID2SYM(m->attr_ivar)));
    }
    if (m->kind == KORB_METHOD_CFUNC && LIKELY(m->params_cnt < 0 || (uint32_t)m->params_cnt == argc))
        return korb_cfunc_call(c, slots, mid, flink, argc, m);   /* builtin (Array#<</[], String#.., Proc#call) */
    return korb_dispatch_method(c, slots, m, mid, line, argc, ic->def_class, NULL, NULL, NULL, framed);
}

/* the same refinements: each file's `using X` builds its own Array of them (hexapdf: 2/3 of the same-set calls) */
static inline bool
korb_refine_set_eq(const korb_value a, const korb_value b)
{
    if (a == b) return true;
    if (!KORB_ARRAY_P(a) || !KORB_ARRAY_P(b)) return false;
    const KorbArray *const x = VAL2ARY(a), *const y = VAL2ARY(b);
    if (x->len != y->len) return false;
    const korb_value *const xp = korb_ary_ptr(x), *const yp = korb_ary_ptr(y);
    for (uint32_t i = 0; i < x->len; i++) if (xp[i] != yp[i]) return false;
    return true;
}
/* EXPERIMENT REFIC: a REFNO hit takes an instance hit's short calls; a Ruby method defined under the caller's own set swaps nothing */
static inline RESULT
korb_refno_call(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                const struct korb_inlcache *ic, korb_value recv)
{
    struct korb_method *const m = ic->m;
    const uint32_t line = korb_flink_line(flink);
    if (m->kind == KORB_METHOD_ISEQ) {   /* a plain one (no refine_set) needs the set swapped: korb_invoke_method */
        if ((m->entry_lazy & KORB_ELAZY_REFSIMPLE) && korb_refine_set_eq(m->refine_set, c->refinements) &&
            c->def_definee == KORB_NIL && c->cvar_cref == KORB_NIL) {
            korb_refine_push(c);   /* a GC root: a C local holding the set would go stale */
            const RESULT r = korb_invoke_simple(c, slots, m, argc, line, mid, recv, ic->def_class);
            korb_refine_pop(c);   /* the body may have run `using` (korb_invoke_method's reset); an equal set is kept as it is */
            return r;
        }
        /* EXPERIMENT RSWAP: a plain simple method (defined under no `using`) only needs the set off for its body:
         * hexapdf's layout files call the other files' methods this way, each through korb_invoke_method */
        if (m->is_simple && m->refine_set == KORB_NIL && c->def_definee == KORB_NIL && c->cvar_cref == KORB_NIL) {
            korb_refine_push(c); c->refinements = KORB_NIL;
            const RESULT r = korb_invoke_simple(c, slots, m, argc, line, mid, recv, ic->def_class);
            korb_refine_pop(c);
            return r;
        }
    } else if (m->kind == KORB_METHOD_ATTR_R) {
        if (UNLIKELY(argc != 0)) return korb_raise_attr_arity(c, slots, line, argc);
        return RESULT_OK(korb_ivar_get(c, recv, ID2SYM(m->attr_ivar)));
    } else if (m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
        return korb_cfunc_call(c, slots, mid, flink, argc, m);
    }
    return korb_dispatch_method(c, slots, m, mid, line, argc, ic->def_class, NULL, NULL, NULL, KORB_FLINK_FRAMED(flink));
}
/* EXPERIMENT REFSHORT: a refined site's REFNO hit straight from korb_send_alt (it went korb_send_cached → korb_send_cached_full
 * first: hexapdf's NumericRefinements scope, 12.5M sends an iteration) */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_refno(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                struct korb_inlcache *ic, korb_value caller_self)
{
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (LIKELY(c->vm->refinements_active && c->refinements != KORB_NIL && ic->klass == korb_value_klass(c->vm, recv)))
        return korb_refno_call(c, slots, mid, flink, argc, ic, recv);
    return korb_send_cached(c, slots, mid, flink, argc, ic, caller_self);
}
static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_cached_full(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc,
                      struct korb_inlcache *ic, korb_value caller_self)
{
    struct korb_vm *const vm = c->vm;
    const bool framed = KORB_FLINK_FRAMED(flink);   /* node_opt_ltlt stages flush: no header to mark */
    korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (UNLIKELY(vm->refinements_active) && c->refinements != KORB_NIL) {   /* refined receiver dispatch (only under `using`) */
        /* EXPERIMENT REFIC: the site's last answer for this class was "no refinement, public method m" (the tail below);
         * every def / using / refine flushes it (hexapdf: 12.5M sends an iteration under NumericRefinements, none cached) */
        if (ic->kind == KORB_IC_REFNO && ic->klass == korb_value_klass(vm, recv))
            return korb_refno_call(c, slots, mid, flink, argc, ic, recv);
        RESULT rr;
        const korb_value cs = ic->nonself && recv == caller_self ? korb_nonself_caller(c, recv, mid, caller_self) : caller_self;
        if (korb_refined_dispatch(c, slots, mid, korb_flink_line(flink), argc, recv, NULL, NULL, NULL, &rr, framed, cs)) return rr;
        recv = slots[-(korb_sword_t)argc - 1];          /* not handled: it may still have run Ruby (as in korb_send_impl) */
    }
    /* a class receiver's key is its metaclass, made at its first send (one with methods of its own has it already) */
    if (UNLIKELY(KORB_CLASS_P(recv)) && korb_hdr_klass(recv) == KORB_NIL) {
        CHECK(korb_obj_singleton(c, slots, recv));   /* the receiver stays rooted at its cell */
        recv = slots[-(korb_sword_t)argc - 1];
    }
    /* korb_send_cached's key; its hit is tested again only for a refined site korb_refined_dispatch left,
     * which korb_send_cached does not take */
    korb_value klass = korb_value_klass(vm, recv);
    if (klass != KORB_NIL && KORB_IC_INSTANCE_HIT(ic, klass))
        return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
    /* `obj.send(:m, ...)` / `obj.public_send(:m, ...)` on a plain receiver: drop the name
     * and dispatch here (the receiver stays at base[-1], so the window's header cells
     * still fit).  korb_send_impl re-staged the window and re-resolved per call; psych's
     * visitor does ~2M public_send per load.  public_send takes public methods only. */
    if (UNLIKELY(mid == vm->mid_send || mid == vm->mid___send__ || mid == vm->mid_public_send) &&
        klass != KORB_NIL && argc >= 1 && SYMBOL_P(slots[-(korb_sword_t)argc]) && c->refinements == KORB_NIL &&
        !korb_send_user_p(vm, klass, mid) && !(vm->send_undef_cnt != 0 && korb_method_undefed_p(c->vm, klass, mid))) {
        const uint32_t rmid = SYM2ID(slots[-(korb_sword_t)argc]);
        korb_value def_class = KORB_NIL;
        struct korb_method *m;
        if (ic->kind == KORB_IC_SEND && ic->klass == klass && ic->smid == rmid) {
            m = ic->m; def_class = ic->def_class;   /* the site's last (class, name): no table lookup */
        } else {
            m = korb_mcache_find(vm, klass, rmid, &def_class);
            if (m != NULL && (m->kind == KORB_METHOD_ISEQ || (m->kind == KORB_METHOD_CFUNC && !m->uses_block)) &&
                (mid != vm->mid_public_send || m->visibility == 0) &&
                rmid != vm->mid_send && rmid != vm->mid___send__ && rmid != vm->mid_public_send) {
                ic = korb_ic_fill_site(c, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_SEND, UINT32_MAX, mid, rmid);
            } else {
                m = NULL;
            }
        }
        if (m != NULL && UNLIKELY(mid == vm->mid_public_send) && framed) {   /* under its C frame, restaged above the window */
            korb_value *const pbase = slots - argc;
            slots[0] = 0; slots[2] = 0; slots[3] = recv;          /* the callee's header (identity / link / EP) and self */
            for (uint32_t j = 1; j < argc; j++) slots[3 + j] = pbase[j];
            const korb_flink_t saved = korb_cframe_enter(c, pbase, vm->public_send_m);
            slots[1] = c->cfunc_link;
            korb_value *const ns = slots + 3 + argc;
            const uint32_t line = korb_flink_line(flink);
            const RESULT r = (m->kind == KORB_METHOD_ISEQ && m->is_simple)
                ? korb_invoke_simple(c, ns, m, argc - 1, line, rmid, recv, def_class)
                : korb_dispatch_method(c, ns, m, rmid, line, argc - 1, def_class, NULL, NULL, NULL, true);
            korb_cframe_leave(c, saved);
            if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, vm->public_send_m);
            return r;
        }
        if (m != NULL) {
            for (uint32_t j = 0; j + 1 < argc; j++)   /* drop the name: args slide down one cell */
                slots[-(korb_sword_t)argc + j] = slots[-(korb_sword_t)argc + j + 1];
            if (m->kind == KORB_METHOD_ISEQ && m->is_simple)   /* refinements are off here (the guard above) */
                return korb_invoke_simple(c, slots - 1, m, argc - 1, korb_flink_line(flink), rmid, recv, def_class);
            return korb_dispatch_method(c, slots - 1, m, rmid, korb_flink_line(flink), argc - 1, def_class, NULL, NULL, NULL, framed);
        }
    }
    /* EXPERIMENT NEWKIND: the class's kind once for both `new` tests below (a String / Array / Hash paid a second call) */
    const uint8_t nk = mid == vm->mid_new && KORB_CLASS_P(recv) && !(vm->trace_mask & KORB_TRE_CFUNCS) ? korb_class_new_kind(c, recv) : 0;
    /* `Klass.new` of a plain user class: alloc + cached initialize, skipping korb_send_impl's long mid_new cascade */
    if (nk == 1) {
        struct korb_method *init;
        korb_value idef;
        if (LIKELY(ic->kind == KORB_IC_NEW && ic->klass == klass)) {
            init = ic->m; idef = ic->def_class;
        } else {
            idef = KORB_NIL;
            init = korb_class_find_method(recv, vm->mid_initialize, &idef);
            ic = korb_ic_fill_site(c, ic, korb_ic_serial(c, vm->mid_initialize), klass, init, idef, KORB_IC_NEW, argc, mid, 0);
            korb_new_entry_install(vm, ic, recv, klass, init, argc);   /* EXPERIMENT NEWFAST */
            korb_ic_kwsite(ic, slots, argc);
            korb_mid_looked(vm, mid);
        }
        return korb_new_with_init(c, slots, flink, argc, init, idef, recv, framed);
    }
    /* the send/__send__/public_send family left above needs korb_send_impl's special handling */
    if (UNLIKELY(mid == vm->mid_send || mid == vm->mid___send__ || mid == vm->mid_public_send))
        { korb_flink_stage(c, flink, slots - (korb_sword_t)argc - 3); return korb_send_impl(c, slots, mid, korb_flink_line(flink), argc, NULL, NULL, NULL); }
    if (klass == KORB_NIL) {                             /* a klass word not written yet: found (and written) here */
        klass = korb_dispatch_class(c, recv);
        if (KORB_IC_INSTANCE_HIT(ic, klass))
            return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
    }
    korb_value def_class = KORB_NIL;
    struct korb_method *const m =
        KORB_CLASS_P(klass) ? korb_mcache_find(vm, klass, mid, &def_class) : NULL;
    if (UNLIKELY(m == NULL) && KORB_CLASS_P(recv)) {   /* Fiber.yield / Struct & co. have no entry: korb_send_impl's own cases */
        /* EXPERIMENT NEWFAST: a plain Struct class's new: the site's entry from the next call on (this one goes korb_send_impl) */
        if (nk == 2 && c->refinements == KORB_NIL && VAL2CLASS(recv)->new_init != NULL) {
            struct korb_method *const init = VAL2CLASS(recv)->new_init;
            ic = korb_ic_fill_site(c, ic, korb_ic_serial(c, vm->mid_initialize), klass, init, KORB_NIL, KORB_IC_NEW, argc, mid, 0);
            korb_new_entry_install(vm, ic, recv, klass, init, argc);
            korb_ic_kwsite(ic, slots, argc);
            korb_mid_looked(vm, mid);
        }
        korb_flink_stage(c, flink, slots - (korb_sword_t)argc - 3); return korb_send_impl(c, slots, mid, korb_flink_line(flink), argc, NULL, NULL, NULL);
    }
    if (UNLIKELY(m == NULL))   /* NoMethodError (rare) or a top-level def — korb_send_impl_vis formats/raises/guards */
        { korb_flink_stage(c, flink, slots - (korb_sword_t)argc - 3); return korb_send_impl_vis(c, slots, mid, korb_flink_line(flink), argc, NULL, NULL, NULL, caller_self); }
    if (UNLIKELY(m->visibility != 0) && !ic->selfrecv) {   /* private/protected: cache as _VIS (resolved) — node_send's inline fast path won't match it, so it always routes here to be guarded (EXPERIMENT SELFPRIV: `self.m` always passes) */
        ic = korb_ic_fill_site(c, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE_VIS, argc, mid, 0);
        if (caller_self != KORB_UNDEF) {
            bool mm_handled = false;
            const RESULT vr = korb_check_call_vis(c, slots, m, mid, korb_flink_line(flink), recv,
                                                          (ic->nonself && m->visibility == 1) ? KORB_VIS_OUTSIDE : caller_self, def_class, argc, &mm_handled,
                                                          korb_flink_site_link(flink, slots - (korb_sword_t)argc - 3));
            if (mm_handled || vr.state != KORB_NORMAL) return vr;
        }
        return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL, framed);
    }
    if (ic->kind == KORB_IC_INSTANCE && ic->klass != KORB_IC_NONE && ic->klass != klass && ic->m != m &&
        (!korb_site_refined(c) || korb_refsite_plain_p(c, mid, m))) {   /* another class, another method (REFSITE: a refined site's only if plain) */
        struct Node *pb;
        if (ic->pmulti && korb_ptab_put(c, ic, klass, m, def_class, mid, argc, slots, false, &pb))
            return korb_ptab_call(c, slots, mid, flink, argc, m, pb);   /* the cache keeps its class */
        ic->pmulti = 1;   /* the first such change refills: a site whose class changed for good gets its fast path back */
    }
    const bool refsite = korb_site_refined(c);
    if (UNLIKELY(refsite) && !korb_refsite_plain_p(c, mid, m)) {   /* EXPERIMENT REFIC: a kind no other hit test takes; no entry, no SDI mark */
        korb_ic_fill(vm, ic, 1, klass, m, def_class, KORB_IC_REFNO, argc, mid);
        return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL, framed);
    }
    ic = korb_ic_fill_site(c, ic, refsite ? vm->method_serial : korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, argc, mid, 0);
    korb_ic_kwsite(ic, slots, argc);   /* the 9th fill site, missed at first: it wrote shared caches with another key */
    (void)ic;
    return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL, framed);
}

static RESULT
korb_check_call_vis_blk(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid,
                        uint32_t line, korb_value recv, korb_value caller_self, korb_value def_class,
                        uint32_t argc, bool *mm_handled, korb_value link,
                        NODE *block, korb_value *def_env, korb_value *captured_self)
{
    bool viol;
    if (caller_self == KORB_VIS_OUTSIDE) {             /* Symbol#to_proc: no private / protected at all */
        viol = true;
    } else if (m->visibility == 1) {                   /* private */
        viol = recv != caller_self;
    } else {                                           /* protected (visibility == 2) */
        const korb_value owner = KORB_CLASS_P(def_class) ? def_class : korb_dispatch_class(c, recv);
        viol = !korb_class_has_ancestor(korb_dispatch_class(c, caller_self), owner);
    }
    if (LIKELY(!viol)) return RESULT_OK(KORB_NIL);
    /* CRuby routes a visibility violation through method_missing when the
     * receiver has a user-defined one, block included (recv at slots[-argc-1],
     * args at slots[-argc..]; hashie's `mash.test { }` reaches Kernel#test). */
    const korb_value cls = korb_dispatch_class(c, recv);
    if (KORB_CLASS_P(cls)) {
        const uint32_t mm_mid = c->vm->mid_method_missing;
        korb_value mm_def = KORB_NIL;
        struct korb_method *const mm = korb_mcache_find(c->vm, cls, mm_mid, &mm_def);
        if (mm && !(mm->kind == KORB_METHOD_CFUNC && mm->rfn == korb_m_obj_method_missing)) {   /* user-defined only, not the default raiser */
            /* stage [identity | link | EP | self | :name | args...]: #method_missing
             * stands in for the call that missed, so it takes that call's link */
            slots[0] = 0;
            slots[1] = link;
            slots[2] = 0;
            slots[3] = recv;
            slots[4] = ID2SYM(mid);
            c->mm_vcall_mid = 0; c->mm_fcall_mid = 0;      /* `recv.priv` is not a bare-name miss */
            c->mm_super_mid = 0; c->mm_vis_mid = mid; c->mm_vis = m->visibility;
            for (uint32_t j = 0; j < argc; j++) slots[5 + j] = slots[-(korb_sword_t)argc + (korb_sword_t)j];
            *mm_handled = true;
            return korb_dispatch_method(c, slots + argc + 5, mm, mm_mid, line, argc + 1, mm_def, block, def_env, captured_self, true);
        }
    }
    slots[0] = recv;                                   /* root across the raise + ivar_set allocs */
    char rdbuf[224];
    const char *const rd = korb_nomethod_recv_desc(c, slots + 2, slots[0], rdbuf, sizeof rdbuf);
    RESULT r = korb_raise(c, slots + 1, KORB_E_NOMETHOD, line, "%s method '%s' called for %s",
                          m->visibility == 1 ? "private" : "protected",
                          korb_sym_name(c->vm, mid), rd);
    if (LIKELY(KORB_EXC_P(r.value))) {                 /* attach #name / #receiver metadata */
        slots[1] = r.value;
        korb_ref eref = KORB_REF_AT(&slots[1]);
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(c->vm, "@__name", 7)), ID2SYM(mid));
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(c->vm, "@__has_recv", 11)), KORB_TRUE);
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(c->vm, "@__receiver", 11)), slots[0]);
        const RESULT ar = korb_ary_new(c, slots + 2, argc);   /* @__args = the args of the refused call */
        if (LIKELY(ar.state == KORB_NORMAL)) {
            slots[2] = ar.value;
            const korb_ref argsref = KORB_REF_AT(&slots[2]);
            for (uint32_t j = 0; j < argc; j++)
                korb_ary_push_val(c, slots + 3, argsref, slots[-(korb_sword_t)argc + (korb_sword_t)j]);
            korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(c->vm, "@__args", 7)), KORB_REF_GET(argsref));
        }
        r.value = KORB_REF_GET(eref);
    }
    return r;
}
static RESULT
korb_check_call_vis(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid,
                    uint32_t line, korb_value recv, korb_value caller_self, korb_value def_class,
                    uint32_t argc, bool *mm_handled, korb_value link)
{
    return korb_check_call_vis_blk(c, slots, m, mid, line, recv, caller_self, def_class, argc, mm_handled, link, NULL, NULL, NULL);
}

/* The frames a builtin #initialize run from Class#new never pushed itself (CRuby: "Range#initialize",
 * then "String.new" for the classes with a `new` of their own), and the call site's line. */
struct korb_new_frames { const struct korb_method *init; enum korb_class base; bool factory; };
/* Read before the allocation and #initialize: the class itself may move. */
static struct korb_new_frames
korb_new_frames_of(CTX *c, const korb_value cls)
{
    struct korb_vm *const vm = c->vm;
    struct korb_new_frames f = { NULL, KORB_C_OBJECT, false };
    if (!KORB_CLASS_P(cls)) return f;
    korb_value idef = KORB_NIL;
    f.init = korb_find_method_c(vm, cls, vm->mid_initialize, &idef);
    f.base = korb_builtin_base_class(vm, cls);
    f.factory = cls == korb_const_get(vm, korb_intern_lit(vm, "Struct", 6));   /* Struct.new raises as itself */
    return f;
}
static __attribute__((noinline, cold)) void
korb_new_bt(CTX *c, const RESULT r, const struct korb_new_frames f, const uint32_t line)
{
    struct korb_vm *const vm = c->vm;
    if (r.state != KORB_RAISE || !KORB_EXC_P(r.value) || vm->bt_cnt != 0) return;   /* named already: a Ruby frame raised */
    KorbException *const e = VAL2EXC(r.value);
    if (!f.factory && f.init != NULL && f.init->kind != KORB_METHOD_ISEQ) korb_bt_unwind(c, e, line, vm->mid_initialize, f.init);
    e->line = line;
    const enum korb_class base = f.base;
    if (f.factory) korb_bt_push(vm, NULL, line, "Struct.new");
    else if (base == KORB_C_STRING || base == KORB_C_ARRAY || base == KORB_C_THREAD || base == KORB_C_PROC) {
        const korb_value bc = korb_builtin_class_obj(vm, base);
        char nb[160];
        const int n = snprintf(nb, sizeof nb, "%s.new", KORB_CLASS_P(bc) ? korb_sym_name(vm, VAL2CLASS(bc)->name_sym) : "?");
        korb_bt_push(vm, NULL, line, korb_sym_name(vm, korb_intern(vm, nb, (uint32_t)(n < (int)sizeof nb ? n : (int)sizeof nb - 1))));
    }
}
/* Klass.new of a plain user class once `initialize` is resolved: allocate, then the short
 * invoke the initialize's shape allows.  korb_send_cached's small entry calls it on a NEW hit. */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_new_with_init(CTX *c, korb_value *slots, korb_flink flink, uint32_t argc, struct korb_method *init,
                   korb_value idef, korb_value recv, bool framed)
{
    struct korb_vm *const vm = c->vm;
    const korb_value obj = UNWRAP(korb_obj_new(c, slots, recv));   /* may GC (bumps serial → next call re-resolves) */
    /* Object#initialize, no arguments: nothing runs (a traced one goes korb_dispatch_method for its c_call) */
    if (init && init->kind == KORB_METHOD_CFUNC && init->rfn == korb_m_lit_nil && argc == 0 && !(vm->trace_mask & KORB_TRE_CFUNCS))
        return RESULT_OK(obj);
    if (init) {
        korb_value *const base = slots - argc;
        if (LIKELY(init->is_simple && c->refinements == KORB_NIL)) {   /* fixed arity → the short invoke (keeps the caller's refinement set) */
            base[-1] = obj;                /* stage obj as self at the frame's bottom header */
            const RESULT ir = korb_invoke_simple(c, slots, init, argc, korb_flink_line(flink), vm->mid_initialize, obj, idef);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;   /* a raise, or return/throw/break aimed further out */
            return RESULT_OK(base[-1]);    /* the (possibly moved) obj */
        }
        base[-1] = obj;                    /* stage obj as self at recv_slot (slots[-argc-1]) */
        /* a fixed-arity initialize that is not is_simple for using a block (its zsuper: `def initialize(a) = (@a = a; super)`)
         * gets none from a blockless `new`: its entry, which zeroes the block cells, as korb_super's fast path
         * (korb_dispatch_method's generic bind took 2/3 of such a new); an optionals' one its argc's entry (railsbench 37k an
         * iteration went the generic bind) */
        NODE *const e = init->kind != KORB_METHOD_ISEQ || !framed || UNLIKELY(c->refinements != KORB_NIL) ? NULL
                      : init->simple_entry != NULL && argc == (uint32_t)init->params_cnt ? init->simple_entry
                      : init->opt_entries != NULL && argc >= init->req_cnt && argc <= (uint32_t)init->params_cnt ? init->opt_entries[argc - init->req_cnt]
                      : NULL;
        if (e != NULL) {
            if (argc != 0) korb_kwargs_unmark_pos(c, slots, &slots[-1]);   /* C's argv: the entry does not look */
            korb_id_set(base, (korb_value)((uintptr_t)init | KORB_FID_METHOD));
            const RESULT ir = (*e->head.dispatcher)(c, e, slots);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return korb_call_ret_cold(c, ir, flink, vm->mid_initialize, korb_id_get(base));
            return RESULT_OK(base[-1]);    /* the (possibly moved) obj */
        }
        if (korb_opt_call_p(init, argc) && LIKELY(c->refinements == KORB_NIL)) {   /* psych's Node#initialize: 1.9M per load */
            const RESULT ir = korb_invoke_opt(c, slots, init, argc, korb_flink_line(flink), vm->mid_initialize);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
            return RESULT_OK(base[-1]);
        }
        /* korb_dispatch_method handles CFUNC (e.g. Random#initialize) as well as
         * ISEQ; korb_invoke_method is ISEQ-only and would misread a CFUNC's
         * locals_cnt (SIGBUS). */
        const RESULT ir = korb_dispatch_method(c, slots, init, vm->mid_initialize, korb_flink_line(flink), argc,
                                               idef, NULL, NULL, NULL, framed);
        if (UNLIKELY(ir.state != KORB_NORMAL)) {         /* a raise, or return/throw/break aimed further out */
            if (ir.state == KORB_RAISE && init->kind != KORB_METHOD_ISEQ)   /* the class from the (rooted) instance */
                korb_new_bt(c, ir, korb_new_frames_of(c, korb_class_obj_of(c, base[-1])), korb_flink_line(flink));
            return ir;
        }
        return RESULT_OK(base[-1]);        /* the (possibly moved) obj */
    }
    if (UNLIKELY(argc != 0))
        return korb_raise(c, slots, KORB_E_ARGUMENT, korb_flink_line(flink),
                          "wrong number of arguments (given %u, expected 0)", argc);
    return RESULT_OK(obj);
}

/* Classify a class for `.new` (cached in cls->new_kind, stamped with the
 * method_serial: a `def self.new` — or a test double stubbing it — arrives after
 * the class exists and turns a plain class into a special one).  1 = plain user
 * class (generic alloc + initialize), 2 = special (Fiber / Struct factory /
 * Struct subclass / a builtin class or subclass / module) that needs
 * korb_send_impl's bespoke handling, 3 = String / Array / Hash or a subclass of one with no `new` of its own:
 * korb_send_new_cascade goes straight to their payload. */
static uint8_t korb_class_new_kind(CTX *const c, const korb_value cls) {
    struct korb_vm *const vm = c->vm;
    KorbClass *const k = VAL2CLASS(cls);
    if (LIKELY(k->new_kind != 0 && k->new_kind_serial == vm->method_serial)) return k->new_kind;
    uint8_t kind = 1;
    bool seq = false;   /* kind 3 unless a `new` of its own turns up below */
    if (k->is_module || k->is_singleton || k->uninit ||   /* a metaclass / Class.allocate's takes the slow path, which raises */
        k->members != KORB_NIL || cls == korb_builtin_class_obj(vm, KORB_C_FIBER) ||
        cls == korb_builtin_class_obj(vm, KORB_C_THREAD) ||
        cls == korb_builtin_class_obj(vm, KORB_C_MUTEX) || cls == korb_builtin_class_obj(vm, KORB_C_CONDVAR) ||
        cls == korb_const_get(vm, vm->name_struct) || cls == korb_const_get(vm, vm->name_module) ||
        cls == korb_builtin_class_obj(vm, KORB_C_CLASS)  ||   /* Class.new / Module.new → real class, not a generic object */
        cls == korb_builtin_class_obj(vm, KORB_C_ARRAY)  || cls == korb_builtin_class_obj(vm, KORB_C_HASH) ||
        cls == korb_builtin_class_obj(vm, KORB_C_SET)    || cls == korb_builtin_class_obj(vm, KORB_C_STRING) ||
        cls == korb_builtin_class_obj(vm, KORB_C_RANGE) ||   /* Range.new(begin,end[,excl]) → real Range, not a generic object */
        cls == korb_builtin_class_obj(vm, KORB_C_NIL)   || cls == korb_builtin_class_obj(vm, KORB_C_TRUE) ||
        cls == korb_builtin_class_obj(vm, KORB_C_FALSE) || cls == korb_builtin_class_obj(vm, KORB_C_INTEGER) ||
        cls == korb_builtin_class_obj(vm, KORB_C_FLOAT) || cls == korb_builtin_class_obj(vm, KORB_C_SYMBOL) ||
        cls == korb_builtin_class_obj(vm, KORB_C_RATIONAL) || cls == korb_builtin_class_obj(vm, KORB_C_COMPLEX)) {   /* immediate/#new-undefined classes → slow path raises NoMethodError */
        kind = 2;
        seq = !k->is_module && !k->is_singleton && !k->uninit && k->members == KORB_NIL &&
              (cls == korb_builtin_class_obj(vm, KORB_C_STRING) || cls == korb_builtin_class_obj(vm, KORB_C_ARRAY) ||
               cls == korb_builtin_class_obj(vm, KORB_C_HASH));
    } else if (korb_class_exc_etype(vm, cls) >= 0) {   /* exception class → KorbException, not a generic object */
        kind = 2;
    } else if (korb_class_le(cls, korb_const_get(vm, vm->name_module)) &&
               !korb_class_le(cls, korb_builtin_class_obj(vm, KORB_C_CLASS))) {
        kind = 2;                                      /* a Module subclass instantiates a real module */
    } else {
        const enum korb_class base = korb_builtin_base_class(vm, cls);
        if (base == KORB_C_STRING || base == KORB_C_ARRAY || base == KORB_C_HASH || base == KORB_C_SET ||
            base == KORB_C_PROC || base == KORB_C_FIBER || base == KORB_C_RANGE ||
            (base == KORB_C_ENUMERATOR && korb_user_enum_subclass_p(vm, cls)) ||
            base == KORB_C_THREAD || base == KORB_C_MUTEX || base == KORB_C_CONDVAR) {   /* subclass → real payload */
            kind = 2;
            seq = base == KORB_C_STRING || base == KORB_C_ARRAY || base == KORB_C_HASH;
        }
        else   /* a Struct-derived class with no members of its own (`class X < Struct`)
                * acts as a factory (X.new(...) → new struct class), not an instance */
            for (korb_value sc = cls; KORB_CLASS_P(sc); sc = VAL2CLASS(sc)->superclass)
                if (sc == korb_const_get(vm, vm->name_struct) || VAL2CLASS(sc)->alloc_plain == 7) { kind = 2; break; }   /* 7: Struct.dup (korb_class_dup) */
    }
    /* EXPERIMENT NEWFAST: a Struct class (not Data) whose new node_new_entry may run with its built-in #initialize */
    bool strct = kind == 2 && k->members != KORB_NIL && !k->is_data && !k->is_module && !k->is_singleton && !k->uninit;
    if ((kind == 1 || seq || strct) && (UNLIKELY(korb_new_undefined_p(c, cls)) || (UNLIKELY(vm->new_undef_cnt != 0) &&
                                                         korb_method_undefed_p(c->vm, korb_dispatch_class(c, cls), vm->mid_new))))
        kind = 2, seq = false, strct = false;          /* `undef_method :new` / no_new: the slow path raises */
    if (kind == 1 || seq || strct) {   /* a user/builtin `new` singleton method (def self.new / Time.new) overrides the default allocator → route to the smethod path */
        const korb_value sing = korb_dispatch_class(c, cls);
        korb_value mdef = KORB_NIL;
        if (KORB_CLASS_P(sing) && korb_class_find_method(sing, vm->mid_new, &mdef) != NULL)
            kind = 2, seq = false, strct = false;
    }
    if (seq) kind = 3;
    k->new_kind = kind;
    korb_mid_looked(vm, vm->mid_new);
    /* EXPERIMENT NEWFAST: node_new_entry runs this initialize while the stamp holds (a redefinition bumps the serial) */
    korb_value idef = KORB_NIL;
    struct korb_method *const ni = kind == 1 || strct ? korb_class_find_method(cls, vm->mid_initialize, &idef) : NULL;
    k->new_init = kind == 1 || (ni != NULL && ni->kind == KORB_METHOD_CFUNC && ni->rfn == korb_m_struct_initialize) ? ni : NULL;
    if (kind == 1 || strct) korb_mid_looked(vm, vm->mid_initialize);
    k->new_kind_serial = vm->method_serial;
    return kind;
}

/* the entry of initialize for a blockless call of argc positionals (korb_new_with_init's choice), or NULL */
static inline NODE *
korb_new_init_entry(const struct korb_method *const init, const uint32_t argc)
{
    if (init->kind != KORB_METHOD_ISEQ) return NULL;
    if (init->simple_entry != NULL && argc == (uint32_t)init->params_cnt) return init->simple_entry;
    if (init->opt_entries != NULL && argc >= init->req_cnt && argc <= (uint32_t)init->params_cnt) return init->opt_entries[argc - init->req_cnt];
    return NULL;
}
/* a Struct instance node_new_entry can fill: positional values, no more than the members, room for all of them */
static inline bool
korb_new_struct_ok(const KorbClass *const k, const korb_value *const slots, const uint32_t argc)
{
    const uint32_t n = VAL2ARY(k->members)->len;
    return k->struct_shape != 0 && k->struct_kwinit != 1 && argc <= n && k->ivar_hint >= n &&
           !(argc == 1 && korb_struct_kw_call_p(k->struct_kwinit, 1, slots[-1]));
}
/* EXPERIMENT NEWFAST: `Klass.new` from a site's instance hit on the class (ic->ekey = its metaclass, ic->body = a
 * node_new_entry, CRuby's opt_new): allocate and enter the class's initialize here.  base[-1] holds the class; the
 * class's new_init stamp stands for korb_send_new_hit's tests, so a changed class or initialize takes the slow path. */
static __attribute__((noinline, cold)) RESULT
korb_new_entry_slow(CTX *c, korb_value *slots, const uint32_t argc)
{
    korb_value *const base = slots - argc;
    korb_id_set(base, 0);   /* the header as the site staged it */
    struct korb_inlcache sic;
    return korb_send_cached_full(c, slots, c->vm->mid_new, base[-3], argc, korb_ic_scratch_init(&sic), KORB_UNDEF);
}
/* korb_m_struct_initialize's positional fill at once: the values, then the shape its korb_ivar_set calls reach.  Out of
 * korb_new_entry_run, whose third inlined allocator made gcc leave them all calls */
static __attribute__((noinline)) RESULT
korb_new_struct_fill(CTX *c, korb_value *slots, const uint32_t argc, const uint32_t shape)
{
    korb_value *const base = slots - argc;
    const korb_value ov = korb_obj_alloc_plain(c, slots, &base[-1]);
    KorbObject *const o = VAL2OBJ(ov);
    korb_field_value *const d = korb_obj_iv(o);
    for (uint32_t i = 0; i < argc; i++) KORB_FIELD_STORE(c, o, &d[i], base[i]);   /* the rest stay nil */
    o->shape_id = shape;
    return RESULT_OK(ov);
}
RESULT
korb_new_entry_run(CTX *c, korb_value *slots, const uint32_t argc)
{
    struct korb_vm *const vm = c->vm;
    korb_value *const base = slots - argc;
    const KorbClass *const k = VAL2CLASS(base[-1]);
    struct korb_method *const init = k->new_init;
    if (LIKELY(k->new_kind_serial == vm->method_serial && init != NULL && c->refinements == KORB_NIL && !(vm->trace_mask & KORB_TRE_CFUNCS)) &&
        LIKELY(vm->cext == NULL || !korb_cext_has_alloc(c, base[-1]))) {
        NODE *const e = korb_new_init_entry(init, argc);
        if (LIKELY(e != NULL)) {
            base[-1] = korb_obj_alloc_plain(c, slots, &base[-1]);
            korb_id_set(base, (korb_value)((uintptr_t)init | KORB_FID_METHOD));   /* the cache's may be an older initialize */
            const RESULT r = (*e->head.dispatcher)(c, e, slots);
            if (LIKELY(r.state == KORB_NORMAL)) return RESULT_OK(base[-1]);   /* the (possibly moved) object */
            return r;
        }
        if (argc == 0 && init->kind == KORB_METHOD_CFUNC && init->rfn == korb_m_lit_nil)
            return RESULT_OK(korb_obj_alloc_plain(c, slots, &base[-1]));   /* Object#initialize: nothing runs */
        if (init->kind == KORB_METHOD_CFUNC && init->rfn == korb_m_struct_initialize && korb_new_struct_ok(k, slots, argc))
            return korb_new_struct_fill(c, slots, argc, k->struct_shape);
    }
    return korb_new_entry_slow(c, slots, argc);
}
/* a NEW fill (klass = the class's metaclass) whose initialize node_new_entry can run: the entry the site's instance hit takes */
static void
korb_new_entry_install(struct korb_vm *const vm, struct korb_inlcache *const ic, const korb_value cls, const korb_value klass,
                       const struct korb_method *const init, const uint32_t argc)
{
    if (ic->klass != klass || klass == KORB_NIL || init == NULL || VAL2CLASS(cls)->new_init != init ||
        argc >= sizeof vm->new_entries / sizeof vm->new_entries[0]) return;
    const bool strct = init->kind == KORB_METHOD_CFUNC && init->rfn == korb_m_struct_initialize;
    if (!(korb_new_init_entry(init, argc) != NULL ||
          (argc == 0 && init->kind == KORB_METHOD_CFUNC && init->rfn == korb_m_lit_nil && !(vm->trace_mask & KORB_TRE_CFUNCS)) || strct))
        return;
    if (strct) {   /* members are fixed: the full shape once, and every instance's values allocated with it */
        KorbClass *const k = VAL2CLASS(cls);
        const KorbArray *const mem = VAL2ARY(k->members);
        if (mem->len > 255 || argc > mem->len || k->struct_kwinit == 1) return;   /* those always take korb_send_impl */
        if (k->struct_shape == 0) {
            uint32_t sh = 1;   /* the root (korb_obj_new) */
            for (uint32_t i = 0; i < mem->len; i++) sh = korb_shape_transition(vm, sh, SYM2ID(korb_member_ivar_sym(vm, korb_ary_ptr(mem)[i])));
            k->struct_shape = sh;
        }
        if (k->ivar_hint < mem->len) k->ivar_hint = (uint8_t)mem->len;
    }
    if (vm->new_entries[argc] == NULL) vm->new_entries[argc] = ALLOC_node_new_entry(vm->node_arena, argc);
    ic->body = vm->new_entries[argc]; ic->ekey = klass; ic->ckey = KORB_IC_NONE;   /* an entry now: not the C method's own call */
    korb_dc_body_set(vm, ic);
}

/* `obj.x = v` of attr_writer :x, as korb_dispatch_method's ATTR_W arm (three calls nearer) */
static __attribute__((noinline)) RESULT
korb_attr_write(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t line)
{
    korb_value *const recv_slot = &slots[-2];
    KORB_CHECK_FROZEN_AT(c, slots, *recv_slot, line);
    CHECK(korb_ivar_set(c, slots, KORB_REF_AT(recv_slot), ID2SYM(m->attr_ivar), slots[-1]));
    return RESULT_OK(slots[-1]);
}

/* korb_dispatch_method's define_method case for korb_dm_simple_p's shape, called without a block, from an instance
 * cache hit: korb_send_ic_dispatch and the dispatch switch were 30% of such a call (mb66 d1). */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_invoke_dm_simple(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc, uint32_t mid, korb_flink flink)
{
    const KorbProc *const p = VAL2PROC(m->dm_proc);
    const struct korb_method *const dm_saved = c->dm_entry;
    c->dm_entry = m;
    korb_value *const dmbase = &slots[-(korb_sword_t)argc];
    const bool framed = KORB_FLINK_FRAMED(flink);
    const korb_flink_t dm_link_saved = framed ? korb_cframe_enter(c, dmbase, m) : 0;
    RESULT r = korb_dm_yield_simple(c, slots, p->iseq, p->env, dmbase, argc, &slots[-(korb_sword_t)argc - 1]);
    if (framed) korb_cframe_leave(c, dm_link_saved);
    c->dm_entry = dm_saved;
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    if (r.state == KORB_BREAK && c->break_blk == NULL) { r.state = KORB_NORMAL; c->return_target = NULL; return r; }   /* as korb_dispatch_method */
    if (r.state == KORB_RETURN && (c->return_target == NULL || c->return_target >= slots)) { r.state = KORB_NORMAL; c->return_target = NULL; return r; }
    /* a return aimed below: a proc of a live outer method's, handed in (`foo(mp { return :x })`), keeps unwinding */
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), korb_flink_line(flink), mid, m);
    return r;
}

/* the body once, with a cref of the caller's (a `def` / class variable scope) parked on the cref stack, as there */
static __attribute__((noinline, cold)) RESULT
korb_dm_entry_body_cref(CTX *c, NODE *const block, korb_value *const top)
{
    korb_cref_push(c); c->def_definee = KORB_NIL; c->cvar_cref = KORB_NIL;
    const RESULT r = (*block->head.dispatcher)(c, block, top);
    korb_cref_pop(c);
    return r;
}
static inline __attribute__((always_inline)) RESULT
korb_dm_entry_body(CTX *c, NODE *const block, korb_value *const top)
{
    if (LIKELY(c->def_definee == KORB_NIL) && LIKELY(c->cvar_cref == KORB_NIL)) return (*block->head.dispatcher)(c, block, top);
    return korb_dm_entry_body_cref(c, block, top);
}

/* node_dm_entry's slow exit: korb_dm_yield_simple's tails, then the method identity back for the site's cold tail (a
 * define_method'd frame is skipped in the backtrace, the block pushed itself).  c->dm_entry is still the method: every
 * entry under it put it back. */
__attribute__((noinline, cold)) RESULT
korb_dm_entry_exit(CTX *c, korb_value *const base, const struct korb_method *const dm_saved, RESULT r)
{
    const struct korb_method *const m = c->dm_entry;
    NODE *const block = (NODE *)(uintptr_t)(korb_id_get(base) & ~(korb_value)7u);
    korb_value *const top = base + korb_entry_locals_cnt(block);
    while (r.state == KORB_REDO) r = korb_dm_entry_body(c, block, top);   /* same bindings, run again */
    c->dm_entry = dm_saved;
    if (r.state == KORB_NEXT) r.state = KORB_NORMAL;
    else if (r.state != KORB_NORMAL) r = korb_block_leave_cold(c, r, block, base, true);
    if (korb_frame_escaped(base)) r = korb_close_ret(c, top, base, r);
    if (r.state == KORB_BREAK && c->break_blk == NULL) { r.state = KORB_NORMAL; c->return_target = NULL; }
    else if (r.state == KORB_RETURN && (c->return_target == NULL || c->return_target >= base)) { r.state = KORB_NORMAL; c->return_target = NULL; }
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));   /* the identity the site staged (ic->fid) */
    return r;
}

/* node_dm_entry with something rare at its entry (an interrupt, a cref to park): korb_dispatch_method's define_method
 * case for korb_dm_simple_p's shape, on the frame a send site's entry hit staged.  A RAISE goes back as is: the site's
 * cold tail adds this frame.  EXPERIMENT DMFRAME: the body's block frame is the site's frame itself (no C window, no copy). */
__attribute__((noinline, cold)) RESULT
korb_dm_entry_slow(CTX *c, NODE *n, korb_value *slots)
{
    const uint32_t argc = n->u.node_dm_entry.params_cnt;
    korb_value *const base = slots - argc;
    const struct korb_method *const m = (const struct korb_method *)(uintptr_t)(korb_id_get(base) & ~(korb_value)7u);
    NODE *const block = n->u.node_dm_entry.block;
    const uint32_t blocals = n->u.node_dm_entry.locals_cnt;
    korb_value *const top = base + blocals;
    korb_id_set(base, (korb_value)(uintptr_t)block + KORB_FID_BLOCK);
    base[KORB_EP_OFF] = VAL2PROC(m->dm_proc)->env;
    if (blocals > argc) korb_block_nil_locals(&base[argc], blocals - argc);
    if (UNLIKELY(c->interrupt_flag)) {
        const RESULT ir = korb_interrupts(c, top);
        if (UNLIKELY(ir.state != KORB_NORMAL)) { korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD)); return ir; }
    }
    const struct korb_method *const dm_saved = c->dm_entry;
    c->dm_entry = m;
    const RESULT r = korb_dm_entry_body(c, block, top);
    if (LIKELY(r.state == KORB_NORMAL) && LIKELY(!korb_frame_escaped(base))) { c->dm_entry = dm_saved; return r; }
    return korb_dm_entry_exit(c, base, dm_saved, r);
}

/* a resolved simple method's own entry, from a frame staged with its header ([identity, link, EP, self, args]):
 * what an entry hit at a send site does, for the generic send's mcache hit */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_entry_direct(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t argc, uint32_t mid)
{
    if (argc != 0) korb_kwargs_unmark_pos(c, slots, &slots[-1]);   /* C's argv: the entry does not look */
    korb_id_set(slots - argc, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
    const RESULT r = (*m->simple_entry->head.dispatcher)(c, m->simple_entry, slots);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return korb_call_ret_cold(c, r, slots[-(korb_sword_t)argc - 3], mid, korb_id_get(slots - argc));
}

bool
korb_deopt_cfunc_cached(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                        struct korb_inlcache *ic, RESULT *out)
{
    struct korb_vm *const vm = c->vm;
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (!AROH_IS_GC_OBJECT(recv) || !KORB_PLAIN_BUILTIN(recv) || korb_site_refined(c)) return false;
    const enum korb_obj_type t = KORB_OBJ_TYPE(recv);
    if (t != KORB_OBJ_STRING && t != KORB_OBJ_ARRAY && t != KORB_OBJ_HASH) return false;
    const korb_value klass = korb_builtin_class_obj(vm, t == KORB_OBJ_STRING ? KORB_C_STRING
                                                   : t == KORB_OBJ_ARRAY ? KORB_C_ARRAY : KORB_C_HASH);
    return korb_cfunc_ic_call(c, slots, mid, line, argc, ic, klass, out);
}

/* The same deopt for any other non-class receiver and any public method — a Ruby `def []`
 * (Rack::Headers, OrderedOptions) or a C one on Thread / MatchData / a builtin subclass —
 * through the node's inline cache.  korb_send looked the method up on every call (railsbench:
 * 260k uncached `[]` per iteration).  The window is relocated as korb_send_impl_vis does
 * (recv/args moved up three cells under a fresh header), then the method is dispatched. */
bool
korb_deopt_send_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                   struct korb_inlcache *ic, RESULT *out)
{
    struct korb_vm *const vm = c->vm;
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (korb_site_refined(c)) return false;
    /* a class receiver (`Klass[k]`, a user `def self.[]`: railsbench 95k per iteration) keys on its metaclass, or before
     * it has one on the ancestor's it dispatches through; Array[] / Hash[] / Set[] have no table entry and miss */
    const korb_value key = korb_dispatch_class(c, recv);
    if (!KORB_CLASS_P(key)) return false;
    struct korb_method *m;
    korb_value def;
    if (ic->kind == KORB_IC_INSTANCE && ic->klass == key) {
        m = ic->m; def = ic->def_class;
    } else {
        def = KORB_NIL;
        m = korb_mcache_find(vm, key, mid, &def);
        if (m == NULL || m->visibility != 0) return false;
        korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), key, m, def, KORB_IC_INSTANCE, UINT32_MAX, mid);
    }
    if (m == NULL || m->visibility != 0) return false;
    if (m->kind == KORB_METHOD_CFUNC && !m->uses_block && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
        korb_value *const cbase = &slots[-(korb_sword_t)argc];   /* a C method needs no frame header: as korb_cfunc_ic_call */
        c->carry_base = NULL;
        const RESULT r = m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
        *out = r;
        return true;
    }
    for (uint32_t j = argc + 1; j-- > 0;)                /* [recv, args] up past a fresh header: no overlap */
        slots[3 + j] = slots[-(korb_sword_t)argc - 1 + j];
    slots[0] = 0;                                         /* callee base[-4] (identity) */
    slots[1] = c->carry_base ? korb_flink_from_base(c, c->carry_base, c->carry_line_bits, &slots[1])
                             : korb_flink_cur_cframe(c, &slots[1]);
    c->carry_base = NULL;
    slots[2] = 0;                                         /* callee base[-2] (EP) */
    korb_value *const top = slots + argc + 4;
    /* a simple method's own entry, as a send-site hit does */
    if (m->simple_entry != NULL && m->kind == KORB_METHOD_ISEQ && argc == (uint32_t)m->params_cnt && LIKELY(c->refinements == KORB_NIL)) {
        if (argc != 0) korb_kwargs_unmark_pos(c, top, &top[-1]);   /* C's argv: the entry does not look */
        korb_id_set(top - argc, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
        const RESULT r = (*m->simple_entry->head.dispatcher)(c, m->simple_entry, top);
        *out = LIKELY(r.state == KORB_NORMAL) ? r : korb_call_ret_cold(c, r, top[-(korb_sword_t)argc - 3], mid, korb_id_get(top - argc));
        return true;
    }
    *out = korb_dispatch_method(c, top, m, mid, line, argc, def, NULL, NULL, NULL, true);
    return true;
}

/* ====================================================================================================
 * 2. 受け手ありの send: キーワード・ブロック付き
 * ==================================================================================================== */

static inline bool korb_kw_dense_call_p(const CTX *c, const struct korb_method *m, const struct korb_kw_info *kw,
                                        uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc);   /* fwd */
/* `m(pos..., k: v...)` to a Ruby method: the keywords bound straight from the call site's cells (no kwargs Hash)
 * when the callee's shape allows, else through one (korb_invoke_kw_viahash) */
static inline __attribute__((always_inline)) RESULT
korb_kw_iseq_call(CTX *c, korb_value *slots, struct korb_method *m, uint32_t pos_argc, const uint32_t *kw_syms,
                  uint32_t kw_argc, uint32_t line, uint32_t mid, korb_value self, korb_value def_class)
{
    const struct korb_kw_info *const mkw = (const struct korb_kw_info *)m->kw_info;
    if (UNLIKELY(kw_argc > 0 && mkw != NULL && mkw->kwrest_slot == -3))   /* `**nil`: keyword syntax is refused outright */
        return korb_raise(c, slots - (pos_argc + kw_argc), KORB_E_ARGUMENT, line, "no keywords accepted");
    if (LIKELY(korb_kw_fast_eligible(m) && kw_argc <= 64)) {
        if (korb_kw_dense_call_p(c, m, mkw, pos_argc, kw_syms, kw_argc))
            return korb_invoke_kw_dense(c, slots, m, pos_argc + kw_argc, line, mid);
        return korb_invoke_kw_simple(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, self, def_class);
    }
    return korb_invoke_kw_viahash(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, self, def_class);
}
/* the call site's literal keywords as one kwargs Hash in base[pos_argc] (cur: scratch above them) */
static RESULT
korb_kw_hashify(CTX *c, korb_value *cur, korb_value *base, uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc)
{
    cur[0] = UNWRAP(korb_hash_new(c, cur, kw_argc));
    const korb_ref h = KORB_REF_AT(&cur[0]);
    for (uint32_t p = 0; p < kw_argc; p++) {
        cur[1] = ID2SYM(kw_syms[p]); cur[2] = base[pos_argc + p];
        CHECK(korb_hash_set(c, cur + 3, h, KORB_REF_AT(&cur[1]), cur[2]));
    }
    base[pos_argc] = KORB_REF_GET(h);
    ((AroObjectHeader *)(uintptr_t)base[pos_argc])->flags |= KORB_FL_KWARGS;   /* written as keywords */
    return RESULT_OK(KORB_NIL);
}

/* the site's part of korb_kw_dense_call_p, which decides once per fill whether m's dense entry takes the call */
static inline bool
korb_kw_site_dense_p(CTX *c, struct korb_method *m, uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc)
{
    const struct korb_kw_info *const kw = (const struct korb_kw_info *)m->kw_info;
    if ((m->kw_entry == NULL && !(m->entry_lazy & 2u)) || pos_argc != (uint32_t)m->params_cnt || kw_argc != kw->count) return false;
    for (uint32_t j = 0; j < kw_argc; j++) if (kw_syms[j] != kw->entries[j].mid) return false;
    return korb_kw_entry_of(c, m) != NULL;
}
/* `recv.m(pos..., k: v...)` (literal symbol keys): the receiver form of korb_call_kw.
 * A public Ruby method found through the site's cache binds the keywords straight
 * to slots; everything else (private / protected, C methods, misses, refined
 * sites, the send family) builds the kwargs Hash and takes the cached send.  The
 * Hash was built on every call before (a kwargs call was 15x YJIT). */
korb_method_fn korb_kw1_twin(struct korb_vm *vm, const struct korb_method *m, uint32_t kw);   /* builtins/array_ext.c (EXPERIMENT KWTWIN) */
RESULT
korb_send_kw(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, struct korb_inlcache *ic,
             uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc, korb_value caller_self)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t line = korb_flink_line(flink);
    korb_value *const base = slots - (pos_argc + kw_argc);
    const korb_value recv = base[-1];
    if (LIKELY(!korb_site_refined(c) && !KORB_CLASS_P(recv) &&
               mid != vm->mid_send && mid != vm->mid___send__ && mid != vm->mid_public_send)) {
        korb_value klass = korb_value_klass(vm, recv);
        if (UNLIKELY(klass == KORB_NIL)) klass = korb_dispatch_class(c, recv);   /* a klass word not written yet */
        if (LIKELY(KORB_CLASS_P(klass))) {
            struct korb_method *m;
            korb_value def_class;
            if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->klass == klass)) {
                m = ic->m; def_class = ic->def_class;
            } else {
                def_class = KORB_NIL;
                m = korb_mcache_find(vm, klass, mid, &def_class);
                /* only what this path takes: the fallback's korb_send_cached shares the ic, and reads
                 * an INSTANCE hit as a public, present method */
                if (m != NULL && m->kind == KORB_METHOD_ISEQ && m->visibility == 0) {
                    korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, UINT32_MAX, mid);   /* argc differs: no plain entry */
                    if (ic->klass == klass && korb_kw_site_dense_p(c, m, pos_argc, kw_syms, kw_argc)) { ic->body = m->kw_entry; ic->ekey = KORB_KW_EKEY(klass); korb_dc_body_set(c->vm, ic); }   /* node_send_kw's */
                }
            }
            if (m != NULL && m->kind == KORB_METHOD_ISEQ && m->visibility == 0)
                return korb_kw_iseq_call(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, recv, def_class);
        }
    }
    /* `Klass.new(k: v)` of a plain class whose cached Ruby #initialize binds keywords directly: allocate and
     * bind them as `o.initialize(k: v)` would, without the kwargs Hash (railsbench's ActiveModel-style
     * constructors; the Hash, the generic invoke and its lookups cost 300 instructions over CRuby) */
    if (KORB_CLASS_P(recv) && mid == vm->mid_new && ic->kind == KORB_IC_NEW &&
        ic->klass == korb_hdr_klass(recv) && ic->m != NULL && !korb_site_refined(c) && korb_class_new_kind(c, recv) == 1) {
        struct korb_method *const init = ic->m;
        const struct korb_kw_info *const ikw = (const struct korb_kw_info *)init->kw_info;
        if (init->kind == KORB_METHOD_ISEQ && ikw != NULL && ikw->kwrest_slot != -3 && korb_kw_fast_eligible(init) && kw_argc <= 64) {
            const korb_value obj = UNWRAP(korb_obj_new(c, slots, recv));   /* the arguments below slots stay rooted */
            base[-1] = obj;
            const RESULT ir = korb_kw_dense_call_p(c, init, ikw, pos_argc, kw_syms, kw_argc)
                ? korb_invoke_kw_dense(c, slots, init, pos_argc + kw_argc, line, vm->mid_initialize)
                : korb_invoke_kw_simple(c, slots, init, pos_argc, kw_syms, kw_argc, line, vm->mid_initialize, obj, ic->def_class);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
            return RESULT_OK(base[-1]);   /* the (possibly moved) obj */
        }
    }
    /* EXPERIMENT KWTWIN: a cached C method whose one keyword has a positional twin (String#unpack1 offset:, Array#pack
     * buffer:) takes the value where the site staged it — no kwargs Hash (the hit is korb_send_alt's class test) */
    if (kw_argc == 1 && pos_argc == 1 && LIKELY(c->refinements == KORB_NIL) && ic->cfunc_ok == 1 && ic->ekey == KORB_IC_NONE &&
        korb_recv_ic_hit(vm, recv, ic)) {
        const struct korb_method *const cm = ic->m;
        const korb_method_fn tw = korb_kw1_twin(vm, cm, kw_syms[0]);
        if (tw != NULL) {
            const bool framed = KORB_FLINK_FRAMED(flink);
            const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, base, cm) : 0;
            const RESULT r = tw(c, slots, KORB_REF_AT(&base[-1]), KORB_SLICE_MAKE(base, 2));
            if (LIKELY(framed)) korb_cframe_leave(c, saved);
            if (LIKELY(r.state == KORB_NORMAL)) return r;
            return korb_call_ret_cold(c, r, flink, mid, (korb_value)((uintptr_t)cm | KORB_FID_CFUNC));
        }
    }
    slots[0] = caller_self;                          /* parked: the Hash moves it (a protected call's check reads it) */
    CHECK(korb_kw_hashify(c, slots + 1, base, pos_argc, kw_syms, kw_argc));
    const korb_value cs = slots[0];                  /* before the callee window, which may reuse the cell */
    const RESULT r = korb_send_cached(c, base + pos_argc + 1, mid, flink, pos_argc + 1, ic, cs);
    korb_kwargs_unmark(base[pos_argc]);              /* the call's mark ends here: a C method may have kept the Hash */
    return r;
}

RESULT
korb_send_blk_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                 uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
                 korb_value caller_self, struct korb_inlcache *ic)
{
    return korb_send_blk_ic_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, ic, true);
}

/* `recv.m(args, &blk)` where blk is the method's own block parameter, never read otherwise: the trio the
 * method received goes on as is (CRuby's block param proxy) — no Proc, no escaped env.  Its break is not
 * this call's (node_send_blkfwd). */
RESULT
korb_send_blk_fwd(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                  uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
                  korb_value caller_self, struct korb_inlcache *ic)
{
    return korb_send_blk_ic_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, ic, false);
}

/* what korb_blk_ic_invoke can call.  A `&blk` site (passed on as is, or through its Proc) shares its cache with its calls
 * without a block, which fill it with any kind (attr_reader, define_method, a function of Kernel) or none (method_missing) */
static inline bool
korb_blk_ic_method_p(const struct korb_method *const m)
{
    return m != NULL && (m->kind == KORB_METHOD_ISEQ || (m->kind == KORB_METHOD_CFUNC && m->uses_block));
}
static inline struct korb_method *korb_blk_ic_find(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
    korb_value klass, NODE *block, korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic, bool own, bool any_vis,
    korb_value *def_class);
static inline RESULT korb_blk_ic_invoke(CTX *c, korb_value *slots, struct korb_method *m, korb_value def_class, uint32_t mid, uint32_t line,
    uint32_t argc, korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self, bool own);
static RESULT korb_send_blk_miss(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block,
    korb_value *def_env, korb_value *captured_self, korb_flink flink, korb_value caller_self, struct korb_inlcache *ic, bool own);
/* a literal `&:sym` block (parse.c kp_symbol_block) */
static inline bool korb_symproc_block_p(const NODE *const block) {
    return block != NULL && block != KORB_BLK_CPROC && block->head.kind == &kind_node_entry && block->u.node_entry.symproc_mid != 0;
}
/* the flag is up and C sees a user #to_proc on Symbol (a refinement's, or one put back, is not asked) */
static bool korb_symproc_redef_p(CTX *c, const NODE *const block) {
    if (!korb_symproc_block_p(block)) return false;
    const struct korb_method *const m = korb_find_method_c(c->vm, korb_builtin_class_obj(c->vm, KORB_C_SYMBOL), korb_intern_lit(c->vm, "to_proc", 7), NULL);
    return m == NULL || (m->kind != KORB_METHOD_CFUNC && m->kind != KORB_METHOD_BUILTIN && !m->core);
}
/* `&:sym` once Symbol#to_proc is reopened: CRuby asks it at the call (vm_caller_setup_arg_block).
 * The call is restaged above a cell that roots the Proc, then made as `&proc` is. */
static __attribute__((noinline, cold)) RESULT
korb_symproc_redef_call(CTX *c, korb_value *slots, const uint32_t mid, const uint32_t line, const uint32_t argc,
                        const NODE *const block, const korb_value caller_self, const bool fcall)
{
    korb_value *const top = slots + argc + 2;
    slots[0] = ID2SYM(block->u.node_entry.symproc_mid);
    for (uint32_t i = 0; i <= argc; i++) slots[1 + i] = slots[-(korb_sword_t)argc - 1 + i];
    const RESULT pr = korb_blockarg_to_proc(c, top, &slots[0], line);
    if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
    NODE *iseq = VAL2PROC(slots[0])->iseq;
    if (iseq == NULL) iseq = KORB_BLK_CPROC;
    return fcall ? korb_call_impl(c, top, mid, line, argc, slots[1], iseq, KORB_BLK_FWD, &slots[0], NULL)
                 : korb_send_impl_vis(c, top, mid, line, argc, iseq, KORB_BLK_FWD, &slots[0], caller_self);
}
static inline __attribute__((always_inline)) RESULT
korb_send_blk_ic_x(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                   uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
                   korb_value caller_self, struct korb_inlcache *ic, const bool own)
{
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    const korb_value key = korb_value_klass(c->vm, recv);
    /* the miss path fills only what this invokes (a public ISEQ / block-taking C method; no class receiver, no send) */
    if (LIKELY(ic->klass == key && ic->kind == KORB_IC_INSTANCE && key != KORB_NIL && flink != 0) && LIKELY(!korb_site_refined(c)) &&
        LIKELY(korb_blk_ic_method_p(ic->m)))
        return korb_blk_ic_invoke(c, slots, ic->m, ic->def_class, mid, line, argc, recv, block, def_env, captured_self, own);
    return korb_send_blk_miss(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, ic, own);
}
/* the caller_self of a call whose receiver is self at run time but was not written `self`: a private method is refused */
__attribute__((noinline, cold)) korb_value
korb_nonself_caller(CTX *c, korb_value recv, uint32_t mid, korb_value caller_self)
{
    const korb_value klass = korb_dispatch_class(c, recv);
    korb_value def_class = KORB_NIL;
    const struct korb_method *m = NULL;
    if (UNLIKELY(c->vm->refinements_active) && c->refinements != KORB_NIL && KORB_CLASS_P(klass)) m = korb_refined_find(c, klass, mid, &def_class);
    if (m == NULL && KORB_CLASS_P(klass)) m = korb_mcache_find(c->vm, klass, mid, &def_class);
    return m != NULL && m->visibility == 1 ? KORB_VIS_OUTSIDE : caller_self;
}
/* an operator node's deopt send (KP_DEOPT staged its link) */
__attribute__((noinline)) RESULT
korb_send_op(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_flink flink)
{
    return korb_send_vis(c, slots, mid, line, argc, korb_op_caller(c, slots[-(korb_sword_t)argc - 1], mid, flink, korb_carry_self(c)));
}
static __attribute__((noinline)) RESULT
korb_send_blk_miss(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                   uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
                   korb_value caller_self, struct korb_inlcache *ic, const bool own)
{
    struct korb_vm *const vm = c->vm;
    korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (LIKELY(flink != 0 && !korb_site_refined(c) && !KORB_CLASS_P(recv) &&
               mid != vm->mid_send && mid != vm->mid___send__ && mid != vm->mid_public_send)) {
        korb_value klass = korb_value_klass(vm, recv);
        if (UNLIKELY(klass == KORB_NIL)) klass = korb_dispatch_class(c, recv);   /* a klass word not written yet */
        korb_value def_class;
        struct korb_method *const m = KORB_CLASS_P(klass)
            ? korb_blk_ic_find(c, slots, mid, line, argc, klass, block, def_env, captured_self, ic, own, false, &def_class) : NULL;
        /* the @framehdr window already holds the link at base[-3] (koruby_gen): no carry to stage */
        if (m != NULL)
            return korb_blk_ic_invoke(c, slots, m, def_class, mid, line, argc, slots[-(korb_sword_t)argc - 1], block, def_env,
                                      captured_self, own);
    }
    recv = slots[-(korb_sword_t)argc - 1];
    if (UNLIKELY(ic->nonself && recv == caller_self)) caller_self = korb_nonself_caller(c, recv, mid, caller_self);
    return korb_send_blk_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, own);
}

/* A block-taking C method (Array#each, Hash#each_pair, fetch { }): korb_dispatch_method's CFUNC arm
 * without its switch; a wrong arity raises there. */
static inline __attribute__((always_inline)) RESULT
korb_blk_cfunc_call(CTX *c, korb_value *slots, struct korb_method *const m, uint32_t mid, uint32_t line,
                    uint32_t argc, korb_value def_class, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    if (UNLIKELY(!(m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)))
        return korb_dispatch_method(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self, true);
    korb_value *const cbase = &slots[-(korb_sword_t)argc];
    const korb_flink_t saved = korb_cframe_enter(c, cbase, m);
    const RESULT r = m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), block, def_env, captured_self);
    korb_cframe_leave(c, saved);
    if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    return r;
}

/* A block call's cache for klass: the method this path invokes (filled on a miss), else NULL: a private one unless
 * any_vis, a C method that takes no block, none, or C methods traced (the full path fires them).  own = false: `&blk` passing the method's own block on, which CRuby fills on the site's first call (usually
 * one without a block) and never warns after.  The unused-block warning may GC: the caller re-reads the receiver. */
static inline __attribute__((always_inline)) struct korb_method *
korb_blk_ic_find(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value klass, NODE *block,
                 korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic, const bool own, const bool any_vis,
                 korb_value *def_class)
{
    if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->klass == klass) && LIKELY(korb_blk_ic_method_p(ic->m))) { *def_class = ic->def_class; return ic->m; }
    if (UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS)) return NULL;
    if (UNLIKELY(c->vm->sym_to_proc_redef) && own && korb_symproc_redef_p(c, block)) return NULL;   /* never cached: the full path asks #to_proc */
    *def_class = KORB_NIL;
    struct korb_method *const m = korb_mcache_find(c->vm, klass, mid, def_class);
    if (!korb_blk_ic_method_p(m) || !(any_vis || m->visibility == 0)) return NULL;
    /* no plain entry for a site that has the block entry's hit (own).  A passed-on block's site has none, and its
     * call without a block takes the plain one (node_send_blkfwd / node_call_blkfwd) */
    korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), klass, m, *def_class, KORB_IC_INSTANCE, own ? UINT32_MAX : argc, mid);
    if (!own) korb_ic_kwsite(ic, slots, argc);   /* `m(k: v, &blk)`: no entry, as any site that stages keywords */
    if (ic->klass == klass && (m->blk_entry != NULL || (m->entry_lazy & 1u)) && argc == (uint32_t)m->params_cnt && own &&
        !(argc != 0 && korb_kwargs_hash_p(slots[-1]))) {   /* node_send_blk / node_call_blk: korb_invoke_blk_entry_ic, which does not end a keywords mark */
        ic->body = korb_blk_entry_of(c, m); ic->ekey = klass;
        korb_dc_body_set(c->vm, ic);
    }
    /* EXPERIMENT BLKSITE: korb_send_blk_site / korb_call_blk_site call it themselves */
    if (ic->klass == klass && m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc) && own)
        ic->cfunc_ok = KORB_IC_BLK_CFUNC;
    if (UNLIKELY(m->kind == KORB_METHOD_ISEQ && m->blk_unused) && (block != NULL || captured_self != NULL || !own))
        korb_unused_block_warn(c, slots, m, mid, line, argc, (!own || block == NULL || def_env == KORB_BLK_FWD) ? KORB_UB_BLOCKARG : 0u,
                               own && korb_blk_passed(block, def_env, captured_self), def_class);
    return m;
}
/* the method korb_blk_ic_find found, with the block: an ISEQ without korb_dispatch_method's switch */
static inline __attribute__((always_inline)) RESULT
korb_blk_ic_invoke(CTX *c, korb_value *slots, struct korb_method *const m, korb_value def_class, uint32_t mid, uint32_t line,
                   uint32_t argc, korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self, const bool own)
{
    RESULT r = m->kind != KORB_METHOD_ISEQ
        ? korb_blk_cfunc_call(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self)
        : (m->is_simple && LIKELY(c->refinements == KORB_NIL))   /* korb_invoke_simple keeps the caller's set (m has none: korb_class_def_method) */
        ? korb_invoke_simple(c, slots, m, argc, line, mid, self, def_class)
        : (m->simple_blk && argc == (uint32_t)m->params_cnt && LIKELY(c->refinements == KORB_NIL))
        ? korb_invoke_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self))
        : (korb_opt_blk_call_p(m, argc) && LIKELY(c->refinements == KORB_NIL))   /* `fetch(k, d = NULL) { }`: Concurrent::Map, 32k an iteration */
        ? korb_invoke_opt_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self))
        : korb_invoke_method(c, slots, m, argc, line, mid, self, def_class, block, def_env, KORB_CSELF_VAL(captured_self));
    if (own && r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) r.state = KORB_NORMAL;   /* `break [v]` in the block = the call's value */
    if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
        return korb_raise_break_lje(c, slots, r.value);
    return r;
}

/* korb_invoke_blk_entry_ic's other outcomes: korb_blk_ic_invoke's break rule, then a plain call's (the raise's line rides the link) */
static __attribute__((noinline, cold)) RESULT
korb_blk_entry_ret_cold(CTX *c, RESULT r, korb_value *slots, uint32_t argc, uint32_t mid, const NODE *block,
                        korb_value *def_env, korb_value *captured_self)
{
    if (r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) { r.state = KORB_NORMAL; return r; }
    if (r.state == KORB_BREAK && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
        return korb_raise_break_lje(c, slots, r.value);
    return korb_call_ret_cold_s(c, r, slots, argc, mid);
}

/* ---- EXPERIMENT BLKSITE: a block site's operands read back from its node (the cache is the node's own field, as
 * korb_call_site_miss), so the SD passes 4 arguments and keeps none live across its entry call ---- */
#define KORB_SEND_BLK_OF(ic) (&((const NODE *)(const void *)((const char *)(ic) - offsetof(NODE, u.node_send_blk.ic)))->u.node_send_blk)
#define KORB_CALL_BLK_OF(ic) (&((const NODE *)(const void *)((const char *)(ic) - offsetof(NODE, u.node_call_blk.ic)))->u.node_call_blk)
#define KORB_SITE_DEF_ENV(slots, s) ((korb_value *)((uintptr_t)&(slots)[(s)->def_env_off] | 1u))

__attribute__((noinline, cold)) RESULT
korb_blk_entry_ret_cold_send(CTX *c, RESULT r, korb_value *slots, const struct korb_inlcache *ic)
{
    const struct node_send_blk_struct *const s = KORB_SEND_BLK_OF(ic);
    return korb_blk_entry_ret_cold(c, r, slots, s->argv_cnt - 1, s->mid, s->block, KORB_SITE_DEF_ENV(slots, s), &slots[s->self_off]);
}
__attribute__((noinline, cold)) RESULT
korb_blk_entry_ret_cold_call(CTX *c, RESULT r, korb_value *slots, const struct korb_inlcache *ic)
{
    const struct node_call_blk_struct *const s = KORB_CALL_BLK_OF(ic);
    return korb_blk_entry_ret_cold(c, r, slots, s->argv_cnt - 1, s->mid, s->block, KORB_SITE_DEF_ENV(slots, s),
                                   &slots[-(korb_sword_t)s->argv_cnt]);
}

/* korb_blk_ic_invoke's outcomes for a C method: the raise's frame, then the break rule */
static __attribute__((noinline, cold)) RESULT
korb_blk_cfunc_ret_cold(CTX *c, RESULT r, korb_value *slots, uint32_t argc, uint32_t mid, const struct korb_method *m,
                        const NODE *block, korb_value *def_env, korb_value *captured_self)
{
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value))
        korb_bt_unwind(c, VAL2EXC(r.value), korb_flink_line(slots[-(korb_sword_t)argc - 3]), mid, (struct korb_method *)m);
    if (r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) r.state = KORB_NORMAL;
    if (r.state == KORB_BREAK && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
        return korb_raise_break_lje(c, slots, r.value);
    return r;
}
/* a block-taking C method the site's cache holds for its argc (KORB_IC_BLK_CFUNC): korb_blk_cfunc_call without
 * korb_send_blk_ic's 11 arguments and stack protector in front (90 of a C block call's instructions) */
static inline __attribute__((always_inline)) RESULT
korb_blk_site_cfunc(CTX *c, korb_value *slots, const struct korb_method *const m, uint32_t argc, uint32_t mid,
                    NODE *block, korb_value *def_env, korb_value *captured_self)
{
    korb_value *const cbase = &slots[-(korb_sword_t)argc];
    const korb_flink_t saved = korb_cframe_enter(c, cbase, m);
    const RESULT r = m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), block, def_env, captured_self);
    korb_cframe_leave(c, saved);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return korb_blk_cfunc_ret_cold(c, r, slots, argc, mid, m, block, def_env, captured_self);
}
static __attribute__((noinline)) RESULT
korb_send_blk_site_slow(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt)
{
    const struct node_send_blk_struct *const s = KORB_SEND_BLK_OF(ic);
    const korb_flink flink = slots[-(korb_sword_t)argv_cnt - 2];   /* the @framehdr window's link cell = the site's flink */
    return korb_send_blk_ic_x(c, slots, s->mid, korb_flink_line(flink), argv_cnt - 1, s->block, KORB_SITE_DEF_ENV(slots, s),
                              &slots[s->self_off], flink, slots[s->self_off], ic, true);
}
__attribute__((no_stack_protector)) RESULT
korb_send_blk_site(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt)
{
    if (LIKELY(ic->cfunc_ok == KORB_IC_BLK_CFUNC) && LIKELY(korb_recv_ic_hit(c->vm, slots[-(korb_sword_t)argv_cnt], ic)) &&
        LIKELY(!korb_site_refined(c))) {
        const struct node_send_blk_struct *const s = KORB_SEND_BLK_OF(ic);
        return korb_blk_site_cfunc(c, slots, ic->m, argv_cnt - 1, s->mid, s->block, KORB_SITE_DEF_ENV(slots, s), &slots[s->self_off]);
    }
    return korb_send_blk_site_slow(c, slots, ic, argv_cnt);
}
/* ---- inline block iterators (node.def KORB_BLKI_DEF): korb_send_blk_site's hit, the C method's frame and korb_yseq_init
 * in one call a loop.  false: the plain send (another method, a refined site, a block korb_yseq would not bind, no stack). */
/* an empty or other class's cache: korb_send_blk_miss's fill without the call (a loop that runs once must hit too) */
static __attribute__((noinline, cold)) void
korb_blk_inl_fill(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt)
{
    const struct node_send_blk_struct *const s = KORB_SEND_BLK_OF(ic);
    const korb_value recv = slots[-(korb_sword_t)argv_cnt];
    const korb_flink flink = slots[-(korb_sword_t)argv_cnt - 2];
    if (flink == 0 || korb_site_refined(c) || KORB_CLASS_P(recv)) return;
    const korb_value klass = korb_value_klass(c->vm, recv);
    if (!KORB_CLASS_P(klass)) return;
    korb_value def_class;
    (void)korb_blk_ic_find(c, slots, s->mid, korb_flink_line(flink), argv_cnt - 1, klass, s->block, KORB_SITE_DEF_ENV(slots, s),
                           &slots[s->self_off], ic, true, false, &def_class);
}
bool
korb_blk_inl_enter(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt, unsigned k, NODE *block,
                   korb_value *def_env, const uint32_t blocals, struct korb_blk_inl *st)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(ic->cfunc_ok != KORB_IC_BLK_CFUNC) || UNLIKELY(!korb_recv_ic_hit(vm, slots[-(korb_sword_t)argv_cnt], ic)))
        korb_blk_inl_fill(c, slots, ic, argv_cnt);
    if (UNLIKELY(ic->cfunc_ok != KORB_IC_BLK_CFUNC) || UNLIKELY(!korb_recv_ic_hit(vm, slots[-(korb_sword_t)argv_cnt], ic)) ||
        UNLIKELY(korb_site_refined(c)))
        return false;
    const struct korb_method *const m = ic->m;
    if (UNLIKELY((korb_method_fn)(uintptr_t)m->rbfn != vm->sdi_fn[k][0])) return false;   /* redefined, aliased, another class's */
    if (UNLIKELY(!block->head.flags.yield_simple)) {   /* as korb_yseq_init: vetted once */
        if (!korb_block_shape_simple(block) || (UNLIKELY(vm->refine_cross_cnt != 0) && korb_refine_cross_p(vm, block))) return false;
        block->head.flags.yield_simple = true;
    }
    korb_value *const bf = slots + 3;
    char cstack_probe;
    korb_value *const resv = bf + 1 + blocals + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit)) return false;   /* the builtin raises */
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    st->m = m;
    st->saved = korb_cframe_enter(c, &slots[-(korb_sword_t)(argv_cnt - 1)], m);
    st->link = korb_block_flink(c, block, (korb_value)(uintptr_t)def_env, bf - 2, c->carry_base);
    return true;
}
/* korb_yseq_run's tail for a block that did not just return: redo, next, break / raise, an escaped frame, an interrupt */
__attribute__((noinline, cold)) RESULT
korb_blk_inl_tail(CTX *c, korb_value *slots, NODE *block, korb_value *bf, uint32_t blocals, RESULT r)
{
    while (UNLIKELY(r.state == KORB_REDO)) r = (*block->head.dispatcher)(c, block, bf + 1 + blocals);
    if (r.state == KORB_NEXT) r.state = KORB_NORMAL;
    else if (UNLIKELY(r.state != KORB_NORMAL)) r = korb_block_leave_cold(c, r, block, bf + 1, false);
    if (UNLIKELY(korb_frame_escaped(bf + 1))) r = korb_close_ret(c, bf + 1 + blocals, bf + 1, r);
    return korb_block_preempt(c, slots, r);
}
/* korb_blk_site_cfunc's tail when the loop ends early */
__attribute__((noinline, cold)) RESULT
korb_blk_inl_leave_cold(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argv_cnt,
                        const struct korb_blk_inl *st, RESULT r)
{
    const struct node_send_blk_struct *const s = KORB_SEND_BLK_OF(ic);
    korb_cframe_leave(c, st->saved);
    return korb_blk_cfunc_ret_cold(c, r, slots, argv_cnt - 1, s->mid, st->m, s->block, KORB_SITE_DEF_ENV(slots, s), &slots[s->self_off]);
}

RESULT
korb_send_blk(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
              uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
              korb_value caller_self)
{
    return korb_send_blk_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, true);
}

/* `own`: this site wrote the block, so a `break` from it ends this call.  A block the method received
 * and passes on as is (node_send_blkfwd) belongs to whoever wrote it: its break passes through. */
static RESULT
korb_send_blk_x(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_flink flink,
                korb_value caller_self, const bool own)
{
    if (UNLIKELY(c->vm->sym_to_proc_redef) && own && korb_symproc_redef_p(c, block))
        return korb_symproc_redef_call(c, slots, mid, line, argc, block, caller_self, false);
    /* `flink` is the site's baked link when its window has a header cell (the
     * distance is measured from that cell); a splat site passes 0 and staged its
     * link itself.  Staging from the baked value is a subtract, not a walk. */
    if (flink != 0) korb_flink_stage(c, flink, slots - (korb_sword_t)argc - 3);
    c->blk_site = own ? 1u : 2u;                     /* the unused-block warning in korb_dispatch_method */
    RESULT r = korb_send_impl_vis(c, slots, mid, line, argc, block, def_env, captured_self, caller_self);
    c->blk_site = 0;
    if (own && r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) r.state = KORB_NORMAL;   /* `break [v]` in the block = call's value (only if this site gave the block) */
    if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3))) return korb_raise_break_lje(c, slots, r.value);
    return r;
}

/* ====================================================================================================
 * 3. 受け手なしの呼び出し（node_call とその仲間、self は別渡し）
 * ==================================================================================================== */

static RESULT korb_call_nomethod(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, korb_value self,
                                 korb_value key, const NODE *site);   /* fwd */
static void korb_selfsend_install(struct korb_vm *vm, struct korb_inlcache *ic, uint32_t mid, uint32_t argc, korb_value self, korb_value key);   /* fwd */
/* fixed: the site's argc never changes (node_call), so its cache may hold an entry made for that argc */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_call_cached_in(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, struct korb_inlcache *ic,
                    uint32_t argc, korb_value self, const NODE *site, const bool fixed)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(korb_site_refined(c))) {   /* refined implicit-self call (only under `using`) */
        /* EXPERIMENT REFIC, as korb_send_cached_full's: what korb_call_impl does with self's own Ruby method / reader
         * (hexapdf: `style` 1.9M an iteration) */
        if (ic->kind == KORB_IC_REFNO && ic->klass == korb_value_klass(vm, self)) {
            struct korb_method *const rm = ic->m;
            if (rm->kind == KORB_METHOD_ISEQ)
                return korb_invoke_method(c, slots, rm, argc, korb_flink_line(flink), mid, self, ic->def_class, NULL, NULL, KORB_NIL);
            if (LIKELY(argc == 0)) return RESULT_OK(korb_ivar_get(c, self, ID2SYM(rm->attr_ivar)));
        }
        RESULT rr;
        if (korb_refined_call(c, slots, mid, korb_flink_line(flink), argc, self, &rr)) return rr;
        if (KORB_OBJECT_P(self) && !(vm->trace_mask & KORB_TRE_CFUNCS)) {   /* this call goes the long way; the next one hits */
            const korb_value key = korb_dispatch_class(c, self);
            korb_value rdef = KORB_NIL;
            struct korb_method *const um = KORB_CLASS_P(key) ? korb_mcache_find(vm, key, mid, &rdef) : NULL;
            if (um != NULL && (um->kind == KORB_METHOD_ISEQ || um->kind == KORB_METHOD_ATTR_R))
                korb_ic_fill(vm, ic, 1, key, um, rdef, KORB_IC_REFNO, argc, mid);
        }
        return korb_call_impl(c, slots, mid, korb_flink_line(flink), argc, self, NULL, NULL, NULL, site);
    }
    /* the key korb_send_cached uses: self's klass word (main's: its singleton, a class's: its metaclass) */
    korb_value key = korb_value_klass(vm, self);
    if (UNLIKELY(key == KORB_NIL) && AROH_IS_GC_OBJECT(self)) key = korb_dispatch_class(c, self);   /* writes the word */
    struct korb_method *m;
    korb_value def_class;
    if (LIKELY(ic->klass == key && key != KORB_NIL && ic->kind == KORB_IC_INSTANCE)) {
        if (LIKELY(ic->ekey != KORB_IC_NONE)) return korb_invoke_entry_ic_c(c, slots, ic, argc);
        m = ic->m; def_class = ic->def_class;
    } else {
        if (UNLIKELY(KORB_CLASS_P(self)) && korb_hdr_klass(self) == KORB_NIL) {   /* as korb_send_cached_full: its metaclass */
            CHECK(korb_obj_singleton(c, slots, self));   /* self is staged at base[-1] */
            self = slots[-(korb_sword_t)argc - 1];
            key = korb_hdr_klass(self);
        }
        if (UNLIKELY(!KORB_CLASS_P(key) || (vm->trace_mask & KORB_TRE_CFUNCS)))   /* C methods traced: korb_call_impl reaches korb_dispatch_method */
            return korb_call_impl(c, slots, mid, korb_flink_line(flink), argc, self, NULL, NULL, NULL, site);
        if (ic->pmulti) {   /* a polymorphic site's other class, as korb_send_cached */
            struct korb_method *pm; struct Node *pb;
            if (korb_poly_find(c, ic, key, mid, argc, &pm, &pb)) return korb_ptab_call(c, slots, mid, flink, argc, pm, pb);
        }
        if (korb_ic_same_method(c, ic, key, mid)) {   /* another class reaching the cached method: keep the key */
            if (LIKELY(ic->ekey != KORB_IC_NONE)) return korb_invoke_entry_ic_c(c, slots, ic, argc);
            m = ic->m; def_class = ic->def_class;
        } else {
            def_class = KORB_NIL;
            m = korb_mcache_find(vm, key, mid, &def_class);
            if (m != NULL && ic->kind == KORB_IC_INSTANCE && ic->klass != KORB_IC_NONE && ic->klass != key && ic->m != m) {
                struct Node *pb;
                if (ic->pmulti && korb_ptab_put(c, ic, key, m, def_class, mid, argc, slots, true, &pb))
                    return korb_ptab_call(c, slots, mid, flink, argc, m, pb);
                ic->pmulti = 1;
            }
            ic = korb_ic_fill_site(c, ic, korb_ic_serial_mc(c), key, m, def_class, KORB_IC_INSTANCE, argc, mid, 0);   /* a miss is cached too */
            if (fixed && m == NULL) korb_selfsend_install(vm, ic, mid, argc, self, key);
            korb_ic_kwsite(ic, slots, argc);
        }
    }
    if (UNLIKELY(m == NULL))   /* `send(:name, ...)` on self, then method_missing / NoMethodError, include on main */
        return korb_call_nomethod(c, slots, mid, flink, argc, self, key, site);
    /* korb_invoke_simple keeps the caller's refinement set: only when it has none (an is_simple callee has none) */
    if (LIKELY(m->kind == KORB_METHOD_ISEQ && m->is_simple) && LIKELY(c->refinements == KORB_NIL))
        return korb_invoke_simple(c, slots, m, argc, korb_flink_line(flink), mid, self, def_class);
    /* an inherited builtin called bare (`itself`, `freeze`, `respond_to?`): self is staged at base[-1] as a receiver */
    if (m->kind == KORB_METHOD_CFUNC && !m->uses_block && LIKELY(m->params_cnt < 0 || (uint32_t)m->params_cnt == argc))
        return korb_cfunc_call(c, slots, mid, flink, argc, m);
    RESULT r;
    if (korb_invoke_self(c, slots, m, argc, korb_flink_line(flink), mid, self, def_class, &r))
        return r;   /* attr / non-simple ISEQ (liquid-il's RuntimeHelpers.lookup / ip / to_num) */
    /* class_attribute's `__class_attr_x` readers called bare (railsbench: 80k an iteration): korb_send_cached's
     * define_method shortcut, once korb_dispatch_method has marked the body a lambda, with no cref or refinements to push */
    if (m->kind == KORB_METHOD_DM && c->def_definee == KORB_NIL && c->cvar_cref == KORB_NIL && LIKELY(c->refinements == KORB_NIL)) {
        const KorbProc *const p = VAL2PROC(m->dm_proc);
        if (p->refine_set == KORB_NIL && p->iseq != NULL && p->iseq != KORB_BLK_CPROC && p->iseq->head.flags.lambda_lit &&
            korb_dm_simple_p(p->iseq, argc))
            return korb_invoke_dm_simple(c, slots, m, argc, mid, flink);
    }
    /* a define_method'd method (class_attribute's readers) or a global builtin (`__clock_gettime`) called bare:
     * korb_call_impl re-resolved them with a respond_to? walk and a full send (railsbench: ~60k an iteration) */
    if ((m->kind == KORB_METHOD_DM || m->kind == KORB_METHOD_BUILTIN) && LIKELY(c->refinements == KORB_NIL))
        return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL, KORB_FLINK_FRAMED(flink));
    return korb_call_impl(c, slots, mid, korb_flink_line(flink), argc, self, NULL, NULL, NULL, site);
}

__attribute__((no_stack_protector)) RESULT
korb_call_cached(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, struct korb_inlcache *ic,
                 uint32_t argc, korb_value self, const NODE *site)
{
    return korb_call_cached_in(c, slots, mid, flink, ic, argc, self, site, false);
}

/* node_call's miss — for a C method its every call: the cache is the node's own field, so the node and the rest of its
 * operands are read back from it and the SD keeps none live; korb_call_cached's body inline, so one call deep */
__attribute__((no_stack_protector)) RESULT
korb_call_site_miss(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt)
{
    const NODE *const n = (const NODE *)(const void *)((const char *)ic - offsetof(NODE, u.node_call.ic));
    return korb_call_cached_in(c, slots, n->u.node_call.mid, slots[-(korb_sword_t)argv_cnt - 2], ic, argv_cnt - 1,
                               slots[-(korb_sword_t)argv_cnt], n, true);
}

__attribute__((no_stack_protector)) RESULT
korb_call_kw(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
             struct korb_inlcache *ic, uint32_t pos_argc, const uint32_t *kw_syms,
             uint32_t kw_argc, korb_value self)
{
    struct korb_vm *const vm = c->vm;
    struct korb_method *m = NULL; korb_value def_class = KORB_NIL;
    const korb_value key = korb_dispatch_class(c, self);   /* as korb_call_cached: self's klass word */
    if (LIKELY(!korb_site_refined(c) && KORB_CLASS_P(key))) {   /* a refined site: the kwargs Hash and korb_call */
        if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->klass == key)) {
            m = ic->m; def_class = ic->def_class;
        } else {
            m = korb_mcache_find(vm, key, mid, &def_class);
            /* kwargs 経路は simple entry を使わない (argc の意味が違う)。
             * 決して一致しない値を渡して高速路の設置だけ抑える。  miss も覚える */
            korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), key, m, def_class, KORB_IC_INSTANCE, UINT32_MAX, mid);
            if (ic->klass == key && m != NULL && m->kind == KORB_METHOD_ISEQ && korb_kw_site_dense_p(c, m, pos_argc, kw_syms, kw_argc)) {
                ic->body = m->kw_entry; ic->ekey = KORB_KW_EKEY(key);   /* node_call_kw's */
                korb_dc_body_set(c->vm, ic);
            }
        }
    }
    if (LIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ))
        return korb_kw_iseq_call(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, self, def_class);
    /* unresolved / CFUNC / ATTR → materialize a kwargs Hash and use the normal path. */
    korb_value *const base = slots - (pos_argc + kw_argc);
    CHECK(korb_kw_hashify(c, slots, base, pos_argc, kw_syms, kw_argc));
    /* `self` (the by-value param) may have moved during the Hash build above — it
     * is staged at base[-1] (a scanned slot), so re-read the forwarded receiver. */
    const RESULT r = korb_call(c, base + pos_argc + 1, mid, line, pos_argc + 1, base[-1]);
    korb_kwargs_unmark(base[pos_argc]);              /* the call's mark ends here: a C method may have kept the Hash */
    return r;
}

/* Every keyword given, in declared order, to a method whose keyword slots follow its positionals
 * (`o.m(i, k: 2)` of `def m(x, k: 1)`): the call site already staged each value in its slot, so
 * there is nothing to bind (korb_invoke_kw_simple_body copied through a 64-cell buffer and zeroed
 * with memset: call_kw 4.6x YJIT).  What korb_invoke_kw_simple scopes (definee, refinements) and
 * $~ go its way. */
static inline bool
korb_kw_dense_call_p(const CTX *c, const struct korb_method *m, const struct korb_kw_info *kw,
                     uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc)
{
    if (pos_argc != (uint32_t)m->params_cnt || pos_argc != m->req_cnt || kw_argc != kw->count || m->uses_backref ||
        c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL || c->refinements != KORB_NIL || m->refine_set != KORB_NIL)
        return false;
    for (uint32_t j = 0; j < kw_argc; j++)
        if (kw_syms[j] != kw->entries[j].mid || kw->entries[j].slot != pos_argc + j) return false;
    return true;
}

static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_kw_dense(CTX *c, korb_value *slots, struct korb_method *m, uint32_t n, uint32_t line, uint32_t mid)
{
    korb_value *const base = slots - n;
    korb_ep_set(base, 0);
    const uint32_t locals_cnt = m->locals_cnt;
    char cstack_probe;
    korb_value *const resv = base + locals_cnt + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit))
        return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    for (uint32_t i = n; i < locals_cnt; i++) base[i] = 0;
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
    NODE *const body = m->body;
    RESULT r = (*body->head.dispatcher)(c, body, base + locals_cnt);
    if (r.state == KORB_RETURN) {
        if (c->return_target == NULL || c->return_target == base) { r.state = KORB_NORMAL; c->return_target = NULL; }
    }
    else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* `m(args) { }` / `m(args, &blk)` on a user instance through the site's cache: what korb_send_blk_ic does for a
 * receiver send, minus the visibility test (an implicit call may reach a private method).  korb_call_blk looked the
 * method up on every call (railsbench: 12% of the mcache probes an iteration, acct53). */
RESULT
korb_call_blk_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                 korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic)
{
    if (LIKELY(!korb_site_refined(c))) {
        const korb_value key = korb_dispatch_class(c, self);   /* as korb_call_cached */
        korb_value def_class;
        struct korb_method *const m = (!KORB_CLASS_P(self) && KORB_CLASS_P(key))   /* a class self: korb_call_blk */
            ? korb_blk_ic_find(c, slots, mid, line, argc, key, block, def_env, captured_self, ic, true, true, &def_class) : NULL;   /* private too: an implicit self */
        if (m != NULL)
            return korb_blk_ic_invoke(c, slots, m, def_class, mid, line, argc, slots[-(korb_sword_t)argc - 1], block, def_env,
                                      captured_self, true);
    }
    return korb_call_blk(c, slots, mid, line, argc, self, block, def_env, captured_self);
}

/* EXPERIMENT BLKSITE: node_call_blk past its entry hit (korb_send_blk_site's, self the receiver) */
static __attribute__((noinline)) RESULT
korb_call_blk_site_slow(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt)
{
    const struct node_call_blk_struct *const s = KORB_CALL_BLK_OF(ic);
    korb_value *const self_cell = &slots[-(korb_sword_t)argv_cnt];
    return korb_call_blk_ic(c, slots, s->mid, korb_flink_line(slots[-(korb_sword_t)argv_cnt - 2]), argv_cnt - 1, *self_cell, s->block,
                            KORB_SITE_DEF_ENV(slots, s), self_cell, ic);
}
__attribute__((no_stack_protector)) RESULT
korb_call_blk_site(CTX *c, korb_value *slots, struct korb_inlcache *ic, uint32_t argv_cnt)
{
    korb_value *const self_cell = &slots[-(korb_sword_t)argv_cnt];
    if (LIKELY(ic->cfunc_ok == KORB_IC_BLK_CFUNC) && LIKELY(korb_recv_ic_hit(c->vm, *self_cell, ic)) && LIKELY(!korb_site_refined(c))) {
        const struct node_call_blk_struct *const s = KORB_CALL_BLK_OF(ic);
        return korb_blk_site_cfunc(c, slots, ic->m, argv_cnt - 1, s->mid, s->block, KORB_SITE_DEF_ENV(slots, s), self_cell);
    }
    return korb_call_blk_site_slow(c, slots, ic, argv_cnt);
}

RESULT
korb_call_blk(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
              korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    if (UNLIKELY(c->vm->sym_to_proc_redef) && korb_symproc_redef_p(c, block))
        return korb_symproc_redef_call(c, slots, mid, line, argc, block, KORB_NIL, true);
    RESULT r = korb_call_impl(c, slots, mid, line, argc, self, block, def_env, captured_self, NULL);
    /* `break [v]` in the block = this call's value — but only if the break came
     * from the block *this* call site handed over (a break from a block merely
     * forwarded through here belongs to an outer call). */
    if (r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) r.state = KORB_NORMAL;
    if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3))) return korb_raise_break_lje(c, slots, r.value);
    return r;
}

/* korb_call_blk for a block the method received and passes on as is (node_call_blkfwd): its break is
 * not this call's. */
RESULT
korb_call_blk_fwd(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                  korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    RESULT r = korb_call_impl(c, slots, mid, line, argc, self, block, def_env, captured_self, NULL);
    if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
        return korb_raise_break_lje(c, slots, r.value);
    return r;
}

/* korb_call_blk_fwd through the site's cache, as korb_call_blk_ic: korb_call_impl looked the method up on every call */
RESULT
korb_call_blk_fwd_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value self, NODE *block,
                     korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic)
{
    if (LIKELY(!korb_site_refined(c))) {
        const korb_value key = korb_dispatch_class(c, self);
        korb_value def_class;
        struct korb_method *const m = (!KORB_CLASS_P(self) && KORB_CLASS_P(key))
            ? korb_blk_ic_find(c, slots, mid, line, argc, key, block, def_env, captured_self, ic, false, true, &def_class) : NULL;
        if (m != NULL)
            return korb_blk_ic_invoke(c, slots, m, def_class, mid, line, argc, slots[-(korb_sword_t)argc - 1], block, def_env,
                                      captured_self, false);
    }
    return korb_call_blk_fwd(c, slots, mid, line, argc, self, block, def_env, captured_self);
}

RESULT
korb_call(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value self)
{
    return korb_call_impl(c, slots, mid, line, argc, self, NULL, NULL, NULL, NULL);
}

static RESULT korb_dispatch_attr_traced(CTX *c, korb_value *slots, korb_value *sc, const struct korb_method *m, uint32_t line,
                                        uint32_t argc, korb_value *recv_slot);   /* fwd */
static RESULT korb_builtin_call_traced(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line, uint32_t argc, bool framed);   /* fwd */
static RESULT
korb_call_impl(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
               korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self,
               const NODE *site)
{
    struct korb_vm *const vm = c->vm;

    /* implicit-self send / __send__ / public_send → re-dispatch with self as the
     * receiver (korb_send_impl shifts arg0 = the target method name).  A class
     * that defines its own #send wins, exactly as on the receiver path — the
     * universal forms are in no method table, so any hit is a real definition
     * (concurrent-ruby's Agent#send! calls its own `send { }`). */
    if (UNLIKELY(mid == vm->mid_send || mid == vm->mid___send__ || mid == vm->mid_public_send) &&
        !korb_send_user_p(vm, korb_dispatch_class(c, self), mid) &&
        !(UNLIKELY(vm->send_undef_cnt != 0) && korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), mid))) {
        if (UNLIKELY(argc == 0))
            return mid == vm->mid_public_send ? korb_public_send_arg_raise(c, slots, argc, line)
                                              : korb_raise(c, slots, KORB_E_ARGUMENT, line, "no method name given");
        return korb_call_send(c, slots, mid, line, argc, self, block, def_env, captured_self);
    }

    /* implicit self-call on a user instance or main → dispatch through its class chain (main's: its singleton,
     * as korb_call_cached keys it); a miss falls through to the global function table */
    if (KORB_OBJECT_P(self)) {
        korb_value def_class = KORB_NIL;
        struct korb_method *um = korb_mcache_find(vm, korb_dispatch_class(c, self), mid, &def_class);
        if (um) {
            if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) && (um->kind == KORB_METHOD_ATTR_R || um->kind == KORB_METHOD_ATTR_W)) {
                slots[0] = self;                       /* traced: the receiver, rooted for the hooks */
                return korb_dispatch_attr_traced(c, slots, slots + 1, um, line, argc, &slots[0]);
            }
            if (um->kind == KORB_METHOD_ATTR_R) {
                if (UNLIKELY(argc != 0)) return korb_raise_attr_arity(c, slots, line, argc);
                return RESULT_OK(korb_ivar_get(c, self, ID2SYM(um->attr_ivar)));
            }
            if (um->kind == KORB_METHOD_ATTR_W) {
                if (UNLIKELY(argc != 1))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line,
                                      "wrong number of arguments (given %u, expected 1)", argc);
                slots[0] = self;                       /* root self for the set */
                korb_value v = slots[-(korb_sword_t)argc];
                CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(um->attr_ivar), v));
                return RESULT_OK(slots[-(korb_sword_t)argc]);
            }
            if (um->kind == KORB_METHOD_ISEQ) {
                if (UNLIKELY(block != NULL || captured_self != NULL) && um->blk_unused) {
                    korb_unused_block_warn(c, slots, um, mid, line, argc, (block == NULL || def_env == KORB_BLK_FWD) ? KORB_UB_BLOCKARG : 0u,
                                           korb_blk_passed(block, def_env, captured_self), &def_class);
                    self = slots[-(korb_sword_t)argc - 1];   /* the warning may GC */
                }
                if (LIKELY(um->is_simple && c->refinements == KORB_NIL))   /* korb_invoke_simple keeps the caller's set */
                    return korb_invoke_simple(c, slots, um, argc, line, mid, self, def_class);
                if (um->simple_blk && argc == (uint32_t)um->params_cnt && LIKELY(c->refinements == KORB_NIL)) {
                    slots[-(korb_sword_t)argc - 1] = self;
                    return korb_invoke_blk(c, slots, um, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self));
                }
                if (korb_opt_blk_call_p(um, argc) && LIKELY(c->refinements == KORB_NIL)) {
                    slots[-(korb_sword_t)argc - 1] = self;
                    return korb_invoke_opt_blk(c, slots, um, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self));
                }
                return korb_invoke_method(c, slots, um, argc, line, mid, self, def_class, block, def_env, KORB_CSELF_VAL(captured_self));
            }
            /* CFUNC (inherited builtin, e.g. implicit `freeze`) → re-dispatch as send */
            for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
            slots[0] = self;
            korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the call site's frame, past the restage */
            return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
        }
    }

    /* implicit self-call where self is a builtin / overridden builtin / class,
     * e.g. `upcase` inside a String-subclass method = `self.upcase`.  If self
     * responds to mid via its class-object MRO, re-dispatch as a send (recv at
     * slots[0], args above).  Otherwise fall through to the global function
     * table (p/puts/top-level defs). */
    /* main's `include` is a singleton method there (CRuby), so it wins over any
     * #include an included module gave Object (RSpec::Matchers has one) */
    if (UNLIKELY(mid == vm->mid_include && argc >= 1 && KORB_OBJECT_P(self) && KORB_OBJ_MAIN_P(self)))
        return korb_do_include(c, slots, korb_builtin_class_obj(vm, KORB_C_OBJECT), KORB_SLICE_MAKE(slots - argc, argc));
    /* main.ruby2_keywords flags top-level defs: Object's Module#ruby2_keywords */
    if (UNLIKELY(mid == vm->mid_ruby2_keywords && KORB_OBJECT_P(self) && KORB_OBJ_MAIN_P(self))) {
        for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
        slots[0] = korb_builtin_class_obj(vm, KORB_C_OBJECT);
        korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);
        return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
    }
    /* a builtin or class self (`upcase` inside a String-subclass method = `self.upcase`): its class answers, Kernel's
     * functions among them (an object's chain was searched above) */
    if (!KORB_OBJECT_P(self) && korb_responds_to(c, self, mid)) {
        for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
        slots[0] = self;                            /* recv below the args */
        korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the call site's frame, past the restage */
        return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
    }

    /* `include Mod...` inside a class/module body (self is the class), or at the
     * top level (self is main) where it includes into Object. */
    if (UNLIKELY(mid == vm->mid_include) && argc >= 1 &&
        (KORB_CLASS_P(self) || (KORB_OBJECT_P(self) && KORB_OBJ_MAIN_P(self)))) {
        const korb_value target = KORB_CLASS_P(self) ? self
                                : KORB_CLASS_P(c->eval_cref) ? c->eval_cref   /* load(file, true): the wrapper */
                                : korb_builtin_class_obj(vm, KORB_C_OBJECT);
        return korb_do_include(c, slots, target, KORB_SLICE_MAKE(slots - argc, argc));
    }
    /* `prepend Mod...` inside a class/module body (self is the class) */
    if (UNLIKELY(mid == vm->mid_prepend) && KORB_CLASS_P(self) && argc >= 1) {
        return korb_do_prepend(c, slots, self, KORB_SLICE_MAKE(slots - argc, argc));
    }

    /* A receiverless call runs the method_missing protocol too (CRuby):
     * refinements → the normal MRO → #method_missing → the default
     * raiser below.  Only a USER-defined one counts; the builtin default
     * is the raise that follows. */
    if (LIKELY(mid != vm->mid_method_missing)) {
        const korb_value dcls = korb_dispatch_class(c, self);
        korb_value mm_def = KORB_NIL;
        struct korb_method *const mm =
            KORB_CLASS_P(dcls) ? korb_mcache_find(vm, dcls, vm->mid_method_missing, &mm_def) : NULL;
        if (mm != NULL && !(mm->kind == KORB_METHOD_CFUNC && mm->rfn == korb_m_obj_method_missing)) {
            for (uint32_t j = 0; j < argc; j++) slots[2 + j] = slots[-(korb_sword_t)argc + j];
            slots[0] = self;                       /* recv, then :name, then the args */
            slots[1] = ID2SYM(mid);
            c->mm_vcall_mid = (site != NULL && site->head.flags.is_vcall) ? mid : 0;   /* `super` from a user mm lands on the default raiser */
            c->mm_fcall_mid = mid; c->mm_vis_mid = 0; c->mm_super_mid = 0;
            korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the call site's frame, past the restage */
            return korb_send_impl(c, slots + 2 + argc, vm->mid_method_missing, line,
                                  argc + 1, block, def_env, captured_self);
        }
    }
    if (UNLIKELY(mid == vm->mid_method_missing)) {   /* an undef'd #method_missing called by hand: CRuby's rb_method_missing */
        if (argc == 0) return korb_raise(c, slots + 1, KORB_E_ARGUMENT, line, "no method name given");
        if (SYMBOL_P(slots[-(korb_sword_t)argc])) mid = (uint32_t)SYM2ID(slots[-(korb_sword_t)argc]);   /* names the method it was given */
    }
    slots[0] = self;                               /* root receiver across raise + ivar_set */
    char rdbuf2[256];
    const char *const rd2 = korb_nomethod_recv_desc(c, slots + 2, slots[0], rdbuf2, sizeof rdbuf2);
    /* `zork` (no receiver, no parens, no args) misses as NameError, not
     * NoMethodError.  Only the parser can tell them apart, so it marks
     * the call node; the mark is read here and nowhere else. */
    const bool vcall = site != NULL && site->head.flags.is_vcall;
    RESULT nmr = vcall
        ? korb_raise(c, slots + 1, KORB_E_NAME, line,
                     "undefined local variable or method '%s' for %s", korb_sym_msg_name(vm, mid), rd2)
        : korb_raise(c, slots + 1, KORB_E_NOMETHOD, line,
                     "undefined method '%s' for %s", korb_sym_msg_name(vm, mid), rd2);
    if (LIKELY(KORB_EXC_P(nmr.value))) {
        slots[1] = nmr.value;
        korb_ref eref = KORB_REF_AT(&slots[1]);
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__name", 7)), ID2SYM(mid));
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__has_recv", 11)), KORB_TRUE);
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__receiver", 11)), slots[0]);
        /* NoMethodError#private_call? — this path IS the receiverless one,
         * the only shape CRuby reports true for (did_you_mean only offers
         * private methods and reserved words like `yield` when it is). */
        korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__priv_call", 12)), KORB_TRUE);
        if (vcall) {                               /* NameError#local_variables: the caller's names (did_you_mean) */
            uint32_t lv[256];
            const korb_value *const fb = korb_link_base(c, slots - argc - 3);
            const uint32_t ln = fb ? korb_frame_local_names(c, (korb_value *)(uintptr_t)fb, lv, 256) : 0;
            RESULT lr = korb_ary_new(c, slots + 2, ln);
            if (LIKELY(lr.state == KORB_NORMAL)) {
                slots[2] = lr.value;
                for (uint32_t j = 0; j < ln; j++) korb_ary_push_val(c, slots + 3, KORB_REF_AT(&slots[2]), ID2SYM(lv[j]));
                korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(vm, "@__lvars", 8)), slots[2]);
            }
        }
        RESULT ar = korb_ary_new(c, slots + 2, argc);   /* @__args = the args passed to the missing method */
        if (LIKELY(ar.state == KORB_NORMAL)) {
            slots[2] = ar.value;
            korb_ref argsref = KORB_REF_AT(&slots[2]);
            for (uint32_t j = 0; j < argc; j++)
                korb_ary_push_val(c, slots + 3, argsref, slots[-(korb_sword_t)argc + j]);
            korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(vm, "@__args", 7)), KORB_REF_GET(argsref));
        }
        nmr.value = KORB_REF_GET(eref);
    }
    return nmr;
}

/* Implicit-self send / __send__ / public_send, out of line so the send-only
 * code does not grow korb_call_impl.
 * Fast path: `send(:sym, args...)` on a user instance whose class resolves :sym
 * to a simple ISEQ method (no user #send override, see the cached check in
 * korb_send_impl).  send/__send__ bypass visibility, so this is exactly
 * korb_send_impl's user-instance dispatch minus two arg copies and the
 * send-name re-dispatch (optcarrot's CPU issues 3 sends per emulated
 * instruction).  public_send keeps the visibility-checking path. */
static __attribute__((noinline)) RESULT
korb_call_send(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
               korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    struct korb_vm *const vm = c->vm;
    if (LIKELY(mid != vm->mid_public_send && SYMBOL_P(slots[-(korb_sword_t)argc]) &&
               KORB_OBJECT_P(self) && !KORB_OBJ_MAIN_P(self) &&
               !korb_site_refined(c))) {
        const korb_value klass = korb_dispatch_class(c, self);
        if (LIKELY(!korb_send_user_p(vm, klass, mid))) {
            const uint32_t rmid = SYM2ID(slots[-(korb_sword_t)argc]);
            korb_value def_class = KORB_NIL;
            struct korb_method *const m = korb_mcache_find(vm, klass, rmid, &def_class);
            if (LIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ && m->is_simple)) {
                for (uint32_t j = 0; j + 1 < argc; j++)   /* drop the name: args slide down one cell */
                    slots[-(korb_sword_t)argc + j] = slots[-(korb_sword_t)argc + j + 1];
                return korb_invoke_simple(c, slots - 1, m, argc - 1, line, rmid, self, def_class);
            }
        }
    }
    for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
    slots[0] = self;                            /* recv below the args */
    korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the call site's frame, past the restage */
    return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
}

/* A bare call whose name the class does not define.  `send(:name, args...)` / `__send__` on self is one (the universal
 * forms are in no method table): korb_call_send's fast path without korb_call_impl in front, into the method's entry as
 * korb_send_sym_hit (optcarrot: 20k a frame, 300 instructions each through korb_call_impl + korb_call_send). */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_call_nomethod(CTX *c, korb_value *slots, uint32_t mid, korb_flink flink, uint32_t argc, korb_value self,
                   korb_value key, const NODE *site)
{
    struct korb_vm *const vm = c->vm;
    if ((mid == vm->mid_send || mid == vm->mid___send__) && argc != 0 && KORB_OBJECT_P(self) && !KORB_OBJ_MAIN_P(self)) {
        const korb_value name = slots[-(korb_sword_t)argc];
        if (LIKELY(SYMBOL_P(name)) && LIKELY(!korb_send_user_p(vm, key, mid)) &&
            !(UNLIKELY(vm->send_undef_cnt != 0) && korb_method_undefed_p(vm, key, mid))) {
            const uint32_t rmid = (uint32_t)SYM2ID(name), n = argc - 1;
            korb_value def_class = KORB_NIL;
            struct korb_method *const m = korb_mcache_find(vm, key, rmid, &def_class);
            if (LIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ && m->simple_entry != NULL && n == (uint32_t)m->params_cnt)) {
                korb_value *const a = slots - argc;   /* drop the name: the args slide down one cell */
                switch (argc) {   /* not a memmove call for the usual few */
                  case 1: break;
                  case 2: a[0] = a[1]; break;
                  case 3: a[0] = a[1]; a[1] = a[2]; break;
                  default: for (uint32_t j = 0; j < n; j++) a[j] = a[j + 1]; break;
                }
                korb_value *const ns = slots - 1;
                if (n != 0) korb_kwargs_unmark_pos(c, ns, &ns[-1]);
                korb_id_set(a, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
                NODE *const e = m->simple_entry;
                const RESULT r = (*e->head.dispatcher)(c, e, ns);
                if (LIKELY(r.state == KORB_NORMAL)) return r;
                return korb_call_ret_cold_s(c, r, ns, n, rmid);
            }
        }
    }
    return korb_call_impl(c, slots, mid, korb_flink_line(flink), argc, self, NULL, NULL, NULL, site);
}

/* node_selfsend_entry: the site's cache matched self's class word (no `send` of its own up the chain, or the fill would
 * not have installed this), so what is left of korb_call_nomethod is the name's lookup.  The callee's base is the send's. */
static __attribute__((noinline, cold)) RESULT
korb_selfsend_entry_slow(CTX *c, korb_value *slots, const uint32_t argc, const uint32_t mid)
{
    korb_value *const base = slots - argc;
    korb_id_set(base, 0);   /* the header as the site staged it */
    const RESULT r = korb_call_impl(c, slots, mid, korb_flink_line(base[-3]), argc, base[-1], NULL, NULL, NULL, NULL);
    if (r.state != KORB_NORMAL) korb_id_set(base, KORB_FID_UNWOUND);   /* korb_call_impl named this site: its cold tail must not again */
    return r;
}
__attribute__((no_stack_protector)) RESULT
korb_selfsend_entry_run(CTX *c, korb_value *slots, const uint32_t argc, const uint32_t mid)
{
    struct korb_vm *const vm = c->vm;
    korb_value *const a = slots - argc;
    const korb_value name = a[0];
    if (LIKELY(SYMBOL_P(name)) && LIKELY(vm->send_undef_cnt == 0)) {
        korb_value def_class = KORB_NIL;
        const struct korb_method *const m = korb_mcache_find(vm, korb_hdr_klass(a[-1]), (uint32_t)SYM2ID(name), &def_class);
        if (LIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ && m->simple_entry != NULL && argc - 1 == (uint32_t)m->params_cnt)) {
            switch (argc) {   /* drop the name; not a memmove call for the usual few */
              case 1: break;
              case 2: a[0] = a[1]; break;
              case 3: a[0] = a[1]; a[1] = a[2]; break;
              default: for (uint32_t j = 0; j + 1 < argc; j++) a[j] = a[j + 1]; break;
            }
            korb_id_set(a, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
            NODE *const e = m->simple_entry;
            return (*e->head.dispatcher)(c, e, slots - 1);   /* the site's cold tail reads this frame's identity and link */
        }
    }
    return korb_selfsend_entry_slow(c, slots, argc, mid);
}
static void
korb_selfsend_install(struct korb_vm *const vm, struct korb_inlcache *const ic, const uint32_t mid, const uint32_t argc,
                      const korb_value self, const korb_value key)
{
    if (!(mid == vm->mid_send || mid == vm->mid___send__) || argc == 0 || argc >= sizeof vm->send_entries[0] / sizeof vm->send_entries[0][0] ||
        ic->klass != key || !KORB_OBJECT_P(self) || KORB_OBJ_MAIN_P(self) || korb_hdr_klass(self) != key ||
        korb_send_user_p(vm, key, mid) || (vm->send_undef_cnt != 0 && korb_method_undefed_p(vm, key, mid))) return;
    NODE **const e = &vm->send_entries[mid == vm->mid___send__][argc];
    if (*e == NULL) *e = ALLOC_node_selfsend_entry(vm->node_arena, argc, mid);
    ic->body = *e; ic->ekey = key; ic->ckey = KORB_IC_NONE;
    korb_dc_body_set(vm, ic);
}

/* Invoke a resolved user-instance method with EXPLICIT self (implicit-call
 * layout: args at slots[-argc..], self separate — NOT staged below).  Handles
 * the less-common ATTR + non-simple ISEQ kinds; the hot ISEQ-simple case is
 * handled inline by korb_call_cached.  Returns false for CFUNC (caller falls to
 * korb_call_impl). */
static bool
korb_invoke_self(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc,
                 uint32_t line, uint32_t mid, korb_value self, korb_value def_class, RESULT *out)
{
    if (UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS) && (m->kind == KORB_METHOD_ATTR_R || m->kind == KORB_METHOD_ATTR_W)) {
        slots[0] = self;                                 /* the receiver, rooted for the hooks */
        *out = korb_dispatch_attr_traced(c, slots, slots + 1, m, line, argc, &slots[0]);
        return true;
    }
    switch (m->kind) {
      case KORB_METHOD_ATTR_R:
        *out = UNLIKELY(argc != 0) ? korb_raise_attr_arity(c, slots, line, argc)
                                   : RESULT_OK(korb_ivar_get(c, self, ID2SYM(m->attr_ivar)));
        return true;
      case KORB_METHOD_ATTR_W:
        if (UNLIKELY(argc != 1)) {
            *out = korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 1)", argc);
            return true;
        }
        if (UNLIKELY(AROH_IS_GC_OBJECT(self) && (((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_FROZEN))) {
            if (KORB_ARRAY_P(self) && (((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_ARY_COW))
                (void)korb_raise_frozen(c, slots, self);   /* ARYSHARE: takes its own payload, no raise, no collection */
            else {
                *out = korb_raise(c, slots, KORB_E_FROZEN, line, "can't modify frozen %s", korb_type_name(self));
                return true;
            }
        }
        slots[0] = self;
        { korb_value v = slots[-(korb_sword_t)argc];
          RESULT chk = korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(m->attr_ivar), v);
          if (UNLIKELY(chk.state != KORB_NORMAL)) { *out = chk; return true; } }
        *out = RESULT_OK(slots[-(korb_sword_t)argc]);
        return true;
      case KORB_METHOD_ISEQ:   /* non-simple (rest/opt/post/kw/block) */
        if (m->simple_blk && argc == (uint32_t)m->params_cnt && LIKELY(c->refinements == KORB_NIL)) {   /* uses the block, called without one */
            slots[-(korb_sword_t)argc - 1] = self;
            *out = korb_invoke_blk(c, slots, m, argc, line, mid, NULL, NULL, KORB_NIL);
            return true;
        }
        if (korb_opt_blk_call_p(m, argc) && LIKELY(c->refinements == KORB_NIL)) {
            slots[-(korb_sword_t)argc - 1] = self;
            *out = korb_invoke_opt_blk(c, slots, m, argc, line, mid, NULL, NULL, KORB_NIL);
            return true;
        }
        *out = korb_invoke_method(c, slots, m, argc, line, mid, self, def_class, NULL, NULL, KORB_NIL);
        return true;
      default:                 /* CFUNC (inherited builtin via implicit self) */
        return false;
    }
}

/* A send at this site sees refinements.  Sites are lexical and c->refinements is the
 * running scope's set, so a per-call check is enough: one `using` anywhere (net-imap's)
 * no longer turns the site caches off everywhere (lobsters). */
static inline bool korb_site_refined(const CTX *c) {
    return UNLIKELY(c->vm->refinements_active) && c->refinements != KORB_NIL;
}
/* EXPERIMENT REFSITE: a refined site may still take the plain caches for `mid` and `m` when no refinement defines the
 * name and m runs no Ruby body under the caller's set (a Ruby method needs korb_invoke_method's swap): hexapdf's
 * NumericRefinements files sent every Array / Hash / Integer C method through REFNO */
static inline bool korb_refsite_plain_p(const CTX *c, const uint32_t mid, const struct korb_method *const m) {
    const struct korb_vm *const vm = c->vm;
    return m != NULL && (mid >= vm->mid_refined_cap || !vm->mid_refined[mid]) &&
           (m->kind == KORB_METHOD_CFUNC || m->kind == KORB_METHOD_ATTR_R || m->kind == KORB_METHOD_ATTR_W);
}

/* Same, for an implicit-self call (args at slots[-argc..], self passed apart). */
static __attribute__((noinline)) bool
korb_refined_call(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                  korb_value self, RESULT *out)
{
    if (c->refinements == KORB_NIL) return false;
    korb_value rdef = KORB_NIL;
    struct korb_method *const m = korb_refined_find(c, korb_dispatch_class(c, self), mid, &rdef);
    if (m != NULL && UNLIKELY(m->kind == KORB_METHOD_UNDEF)) { *out = korb_raise_refined_undef(c, slots, self, mid, line); return true; }
    if (m == NULL || m->kind != KORB_METHOD_ISEQ) return false;
    m->is_simple = 0; m->simple_entry = NULL; m->opt_entries = NULL; m->blk_entry = NULL; m->kw_entry = NULL; m->kwd_entry = NULL; m->rest_entries = NULL; m->entry_lazy = 0;   /* the callee needs its own refinement set */
    *out = korb_invoke_method(c, slots, m, argc, line, mid, self, rdef, NULL, NULL, KORB_NIL);
    return true;
}

static __attribute__((noinline)) bool
korb_refined_dispatch(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                      korb_value recv, NODE *block, korb_value *def_env, korb_value *captured_self, RESULT *out,
                      bool framed, korb_value caller_self)
{
    if (c->refinements == KORB_NIL) return false;
    korb_value rdef = KORB_NIL;
    struct korb_method *const m = korb_refined_find(c, korb_dispatch_class(c, recv), mid, &rdef);
    if (m == NULL) return false;
    if (UNLIKELY(m->kind == KORB_METHOD_UNDEF)) { *out = korb_raise_refined_undef(c, slots, recv, mid, line); return true; }
    if (UNLIKELY(m->visibility != 0 && caller_self != KORB_UNDEF)) {   /* `42.m` of a refined private method */
        bool mm_handled = false;
        const korb_value tgt = korb_refinement_target(c->vm, rdef);   /* protected: the caller is_a? the REFINED class */
        const RESULT vr = korb_check_call_vis(c, slots, m, mid, line, recv, caller_self, KORB_CLASS_P(tgt) ? tgt : rdef, argc, &mm_handled, 0);
        if (mm_handled || vr.state != KORB_NORMAL) { *out = vr; return true; }
    }
    *out = korb_dispatch_method(c, slots, m, mid, line, argc, rdef, block, def_env, captured_self, framed);
    return true;
}

/* Per-call-site cached implicit-self call (no block).  Monomorphic user-instance
 * sites shortcut to korb_invoke_simple directly (inlines), skipping korb_call_impl's
 * prologue + send/__send__ probe + mcache hash.  Everything else (main/global via
 * cc, builtin self, CFUNC, method_missing) falls to korb_call_impl; those sites
 * don't fill `ic`. */
static __attribute__((noinline, cold)) RESULT
korb_raise_refined_undef(CTX *c, korb_value *slots, korb_value recv, uint32_t mid, uint32_t line)
{
    char rd[256];
    slots[0] = recv;
    const char *const desc = korb_nomethod_recv_desc(c, slots + 1, slots[0], rd, sizeof rd);
    return korb_raise(c, slots + 1, KORB_E_NOMETHOD, line, "undefined method '%s' for %s", korb_sym_msg_name(c->vm, mid), desc);
}

/* ====================================================================================================
 * 4. 汎用の send（C からの送信と、キャッシュの外れた先）
 * ==================================================================================================== */

RESULT
korb_send(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc)
{
    return korb_send_impl(c, slots, mid, line, argc, NULL, NULL, NULL);
}

/* `recv.m(*a)` / `recv&.m(...)`: no block, but an explicit receiver, so the
 * caller's self decides whether a private/protected method is reachable. */
RESULT
korb_send_vis(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, korb_value caller_self)
{
    return korb_send_impl_vis(c, slots, mid, line, argc, NULL, NULL, NULL, caller_self);
}

/* fwd (defined with korb_send_cached): the private/protected guard itself. */
static RESULT korb_check_call_vis(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid,
                                  uint32_t line, korb_value recv, korb_value caller_self, korb_value def_class,
                                  uint32_t argc, bool *mm_handled, korb_value link);
static RESULT korb_check_call_vis_blk(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid,
                                      uint32_t line, korb_value recv, korb_value caller_self, korb_value def_class,
                                      uint32_t argc, bool *mm_handled, korb_value link,
                                      NODE *block, korb_value *def_env, korb_value *captured_self);
/* The block / splat / safe-nav sends land here rather than in korb_send_cached,
 * so the guard has to run at this layer too — on the resolved method, so a
 * public send pays one predictable branch and no second lookup. */
#define KORB_SEND_VIS_GUARD(m_, dc_) do {                                                     \
    if (UNLIKELY((m_)->visibility != 0 && caller_self != KORB_UNDEF)) {                        \
        bool mm_handled_ = false;                                                             \
        const RESULT vr_ = korb_check_call_vis_blk(c, slots, (m_), mid, line, self, caller_self, \
                                                   (dc_), argc, &mm_handled_, 0,               \
                                                   block, def_env, captured_self);             \
        if (mm_handled_ || vr_.state != KORB_NORMAL) return vr_;                               \
    } } while (0)

static RESULT korb_send_entry_direct(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t argc, uint32_t mid);   /* fwd */
/* After #initialize: a raise, or a `return` / `throw` / `break` aimed further
 * out, propagates; a `break v` from the block given to .new makes .new return v. */
#define KORB_NEW_INIT_CHECK(ir, blk, env) do {                                        \
        if (UNLIKELY((ir).state != KORB_NORMAL)) {                                    \
            if ((ir).state != KORB_BREAK) return (ir);                                \
            if ((blk) == NULL || !korb_break_owned(c, (blk), (env))) return (ir);  \
            return RESULT_OK((ir).value);                                          \
        }                                                                             \
    } while (0)

/* Hash.new / Hash#initialize keywords: only capacity:, which CRuby NUM2LONGs and then ignores.
 * *kwslot holds the keywords Hash (a caller slot, so it survives a #to_int). */
RESULT
korb_hash_init_kw_check(CTX *c, korb_value *slots, korb_value *kwslot, const uint32_t line)
{
    struct korb_vm *const vm = c->vm;
    const korb_value cap_sym = ID2SYM(korb_intern_lit(vm, "capacity", 8));
    for (uint32_t ki = 0; ki < VAL2HASH(*kwslot)->len; ki++) {
        const korb_value key = korb_hash_pairs(VAL2HASH(*kwslot))[2 * ki];
        if (key != cap_sym)
            return korb_raise(c, slots, KORB_E_ARGUMENT, line, "unknown keyword: %s",
                              SYMBOL_P(key) ? KORB_INSPECT_TMP(c, key) : korb_type_name(key));
        slots[0] = korb_hash_pairs(VAL2HASH(*kwslot))[2 * ki + 1];
        CHECK(korb_coerce_to_int_pub(c, slots + 1, &slots[0]));
        if (UNLIKELY(korb_big_over_long(slots[0]))) return korb_raise(c, slots, KORB_E_RANGE, line, "bignum too big to convert into 'long'");
        if (UNLIKELY(!FIXNUM_P(slots[0]) && !KORB_FLOAT_P(slots[0]) && korb_class_of(slots[0]) != KORB_C_INTEGER))   /* what #to_int left that is no number */
            return korb_raise(c, slots, KORB_E_TYPE, line, "no implicit conversion of %s into Integer", korb_coerce_name(c, slots[0]));
    }
    return RESULT_OK(KORB_NIL);
}
static RESULT korb_new_traced(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block,
                              korb_value *def_env, korb_value *captured_self, korb_value caller_self);   /* fwd */
/* `new` undef'd on the metaclass of cls or of an ancestor (Integer / Rational ...; 2: on it alone, Data) */
static bool
korb_class_no_new_p(const korb_value cls)
{
    for (korb_value k = cls; KORB_CLASS_P(k); k = VAL2CLASS(k)->superclass) if (VAL2CLASS(k)->no_new == 1 || (VAL2CLASS(k)->no_new == 2 && k == cls)) return true;
    return false;
}
/* `sc.new` of a singleton class: the NoMethodError of an undef'd `new` (Binding) first, Proc.new's missing block, else the TypeError (CRuby) */
RESULT
korb_singleton_new_raise(CTX *c, korb_value *slots, const korb_value self, NODE *const block, const uint32_t line)
{
    struct korb_vm *const vm = c->vm;
    korb_value rk = VAL2CLASS(self)->superclass;   /* the object's class */
    while (KORB_CLASS_P(rk) && VAL2CLASS(rk)->is_singleton) rk = VAL2CLASS(rk)->superclass;
    if (korb_class_no_new_p(rk) || (KORB_CLASS_P(rk) && vm->new_undef_cnt != 0 && korb_method_undefed_p(vm, korb_dispatch_class(c, rk), vm->mid_new))) {
        char cnm[192]; korb_desc_inspect(c, self, cnm, sizeof cnm);
        return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method 'new' for class %s", cnm);
    }
    if (block == NULL && korb_builtin_base_class(vm, self) == KORB_C_PROC)
        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "tried to create Proc object without a block");
    return korb_raise(c, slots, KORB_E_TYPE, line, "can't create instance of singleton class");
}
/* Class#new: korb_send_impl_vis's cascade for builtin-backed and plain classes (every path returns). */
static RESULT
korb_send_new_cascade(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block, korb_value *def_env,
                      korb_value *captured_self, korb_value *const recv_slot, const korb_value self)
{
    struct korb_vm *const vm = c->vm;
    if (LIKELY(korb_class_new_kind(c, self) == 3)) {   /* String / Array / Hash or a subclass: none of the tests before the payload apply */
        vm->super_new_skip = KORB_NIL;                    /* consumed, as the `self.new` test below does (railsbench: class_le + const_index 28 M an iteration) */
        goto seq_payload;
    }
    {
        const bool itself = vm->super_new_skip == KORB_TRUE;   /* korb_m_class_new_alias: an undef'd / overridden `new` does not matter (the prelude's `alias __new new; undef new`) */
        if (UNLIKELY(itself ? korb_class_no_new_p(self) : korb_new_undefined_p(c, self))) {   /* undefined up the chain, no `self.new` answers (Rational / Complex / BigDecimal) */
            char cnm[192]; if (VAL2CLASS(self)->name_sym) korb_class_qname_into(c, self, cnm, sizeof cnm); else korb_desc_inspect(c, self, cnm, sizeof cnm);
            return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method 'new' for class %s", cnm);
        }
        if (UNLIKELY(VAL2CLASS(self)->is_singleton))   /* a metaclass has no instances (CRuby) */
            return korb_singleton_new_raise(c, slots, self, block, line);
        /* A user-defined `def self.new` (e.g. the Thread stub) overrides the built-in
         * allocator: dispatch it with the args + block.  The non-block path resolves
         * this in node_send_cached; this shared path (block / send) must too.  A
         * MODULE can carry one too (listen's `module Listen::Thread` does), so the
         * "not instantiable" raise below only applies once this misses. */
        {
            const korb_value sing = korb_dispatch_class(c, self);
            korb_value sdef = KORB_NIL;
            struct korb_method *snew =
                KORB_CLASS_P(sing) ? korb_find_method_c(vm, sing, vm->mid_new, &sdef) : NULL;
            /* super from inside a `def self.new` (marker set by the super path):
             * skip every override at or BELOW the defining singleton, not just
             * that one — `class Lazy < Task` where both define `self.new` would
             * otherwise find Lazy's again and spin (dry-monads). */
            /* the marker belongs to THIS `new` only: consume it before #initialize
             * runs, or a nested `new` of another class that shares the override
             * (rom's Memoizable::ClassInterface on Relation and Schema) skips it too */
            const korb_value skip = vm->super_new_skip;
            vm->super_new_skip = KORB_NIL;
            if (snew && skip != KORB_NIL) {
                /* `super` from a user `new`: skip every `new` at or BEFORE the
                 * defining class in the receiver's singleton MRO, not just that
                 * class.  An `extend`ed module's `new` sits earlier in the MRO
                 * and is a sibling of the defining class, not its descendant —
                 * re-dispatching to it is an infinite recursion
                 * (concurrent-ruby's Synchronization::SafeInitialization). */
                if (skip == KORB_TRUE || korb_super_new_skip_p(c, self, sdef, skip)) snew = NULL;   /* KORB_TRUE: korb_m_class_new_alias, Class#new itself */
            }
            /* A user `def self.new` (ISEQ), a builtin singleton `new` (CFUNC —
             * Regexp/Time/File/Dir) or a `define_method(:new, ...)` singleton (DM)
             * all override the default allocator; the direct path resolves this in
             * node_send_cached, this shared (send/block) path must too. */
            /* Class.new is Class's own singleton method: a Class#new (instance method) override never sees it (CRuby) */
            if (UNLIKELY(snew != NULL && self == korb_builtin_class_obj(vm, KORB_C_CLASS) && KORB_CLASS_P(sdef) && !VAL2CLASS(sdef)->is_singleton)) snew = NULL;
            if (snew && (snew->kind == KORB_METHOD_ISEQ || snew->kind == KORB_METHOD_CFUNC ||
                         snew->kind == KORB_METHOD_DM))
                return korb_dispatch_method(c, slots, snew, mid, line, argc, sdef, block, def_env, captured_self, true);
        }
        if (UNLIKELY(vm->new_undef_cnt != 0) && !itself &&   /* `undef_method :new` hides the default allocator too */
            korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), vm->mid_new)) {
            char unm[192]; korb_class_qname_into(c, self, unm, sizeof unm);
            return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method 'new' for %s %s",
                              VAL2CLASS(self)->is_module ? "module" : "class", unm);
        }
        if (UNLIKELY(VAL2CLASS(self)->is_module)) {   /* a module is not instantiable: Module has no ::new */
            /* … but a miss: its own #method_missing takes it (ActiveSupport's DeprecatedConstantProxy is a Module) */
            korb_value mm_def = KORB_NIL;
            const korb_value dcls = korb_dispatch_class(c, self);
            struct korb_method *const mm = KORB_CLASS_P(dcls) ? korb_mcache_find(vm, dcls, vm->mid_method_missing, &mm_def) : NULL;
            if (mm != NULL && !(mm->kind == KORB_METHOD_CFUNC && mm->rfn == korb_m_obj_method_missing)) {
                slots[0] = 0;                                  /* stage [identity | link | EP | self | :name | args...] */
                slots[1] = korb_flink_carry(c, slots - (korb_sword_t)argc - 3);
                slots[2] = 0;
                slots[3] = self;
                slots[4] = ID2SYM(mid);
                c->mm_vcall_mid = 0; c->mm_vis_mid = 0; c->mm_fcall_mid = 0; c->mm_super_mid = 0;
                for (uint32_t j = 0; j < argc; j++) slots[5 + j] = slots[-(korb_sword_t)argc + (korb_sword_t)j];
                return korb_dispatch_method(c, slots + argc + 5, mm, vm->mid_method_missing, line, argc + 1, mm_def, block, def_env, captured_self, true);
            }
            char mnb[192];
            slots[0] = self;                                  /* the description may run #name */
            const char *const mdesc = korb_nomethod_recv_desc(c, slots + 1, slots[0], mnb, sizeof mnb);   /* "module X" (a long path is not cut) */
            return korb_raise(c, slots + 1, KORB_E_NOMETHOD, line, "undefined method 'new' for %s", mdesc);
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_FIBER)) {
            const RESULT fr = korb_fiber_new(c, slots, block, def_env, captured_self);
            if (LIKELY(fr.state == KORB_NORMAL)) VAL2FIBER(fr.value)->rep->init_done = 1;   /* a plain Fiber.new is initialized */
            if (LIKELY(fr.state == KORB_NORMAL) && argc >= 1) {   /* Fiber.new(storage: h) { … } */
                const korb_value opts = slots[-(korb_sword_t)argc];
                if (KORB_HASH_P(opts)) {
                    CHECK(korb_fiber_check_opts(c, slots + 1, opts));
                    const int32_t bi = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(vm, "blocking", 8)));
                    if (bi >= 0 && KORB_TRUTHY(korb_hash_pairs(VAL2HASH(opts))[2 * bi + 1]))
                        VAL2FIBER(fr.value)->rep->blocking = 1;
                    const int32_t si = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(vm, "storage", 7)));
                    if (si >= 0) {
                        const korb_value sv = korb_hash_pairs(VAL2HASH(opts))[2 * si + 1];
                        slots[0] = fr.value;                 /* park across the dup's allocs */
                        slots[1] = sv;
                        return korb_fiber_apply_storage(c, slots + 2, fr.value, sv);
                    }
                }
            }
            return fr;
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_THREAD)) {
            korb_value tidef = KORB_NIL;
            const struct korb_method *const tinit = korb_find_method_c(vm, self, vm->mid_initialize, &tidef);
            if (tinit == NULL || tinit->kind != KORB_METHOD_ISEQ)   /* else a prepended / reopened #initialize: below */
                return korb_thread_s_new(c, slots, KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc), block, def_env, captured_self);
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_MUTEX))   return korb_mutex_s_new(c, slots);
        if (self == korb_builtin_class_obj(vm, KORB_C_CONDVAR)) return korb_condvar_s_new(c, slots);
        const korb_value c_module = korb_const_get(vm, vm->name_module);   /* one lookup: each is a constant-table probe */
        if (self == korb_builtin_class_obj(vm, KORB_C_CLASS) || self == c_module ||
            (KORB_CLASS_P(self) && korb_class_le(self, c_module) &&
             !korb_class_le(self, korb_builtin_class_obj(vm, KORB_C_CLASS)))) {   /* Class.new([super]) / Module.new / a Module subclass */
            const bool is_mod = self != korb_builtin_class_obj(vm, KORB_C_CLASS) &&
                                !korb_class_le(self, korb_builtin_class_obj(vm, KORB_C_CLASS));
            const bool recv_is_subclass = (self != korb_builtin_class_obj(vm, KORB_C_CLASS) &&
                                           self != c_module);

            if (UNLIKELY(!recv_is_subclass && argc > (is_mod ? 0 : 1)))   /* Class#initialize 0..1, Module#initialize 0 */
                return korb_raise_argc(c, slots, (uint32_t)argc, 0, is_mod ? 0 : 1);
            slots[0] = (!is_mod && argc >= 1) ? slots[-(korb_sword_t)argc] : korb_builtin_class_obj(vm, KORB_C_OBJECT);   /* super (rooted) */
            if (UNLIKELY(!is_mod && (!KORB_CLASS_P(slots[0]) || VAL2CLASS(slots[0])->is_module || VAL2CLASS(slots[0])->is_singleton)))
                { char rdb[224];   /* a Module or a metaclass is not a valid superclass */
                  if (KORB_CLASS_P(slots[0]) && VAL2CLASS(slots[0])->is_module)   /* CRuby names the CLASS of the value */
                      return korb_raise(c, slots, KORB_E_TYPE, line, "superclass must be an instance of Class (given an instance of Module)");
                  if (KORB_CLASS_P(slots[0]))                                    /* a metaclass (rb_check_inheritable) */
                      return korb_raise(c, slots, KORB_E_TYPE, line, "can't make subclass of singleton class");
                  return korb_raise(c, slots, KORB_E_TYPE, line, "superclass must be an instance of Class (given %s)", korb_super_desc(c, slots + 1, slots[0], rdb, sizeof rdb)); }
            /* Only Class is un-subclassable.  `Class.new(Module)` IS legal — its
             * instances are Modules (rspec-mocks builds its prepended module
             * that way), the same shape the literal `class X < Module` takes. */
            if (UNLIKELY(!is_mod && VAL2CLASS(slots[0])->uninit))
                return korb_raise(c, slots, KORB_E_TYPE, line, "can't inherit uninitialized class");
            if (UNLIKELY(!is_mod && slots[0] == korb_builtin_class_obj(vm, KORB_C_CLASS)))
                return korb_raise(c, slots, KORB_E_TYPE, line, "can't make subclass of Class");
            slots[1] = UNWRAP(korb_class_new(c, slots + 1, 0, is_mod ? KORB_NIL : slots[0]));   /* anonymous (name_sym 0) */
            if (is_mod) VAL2CLASS(slots[1])->is_module = 1;
            if (recv_is_subclass) {                          /* a Module/Class SUBCLASS reports itself as #class */
                korb_klass_override_set(c, slots[1], *recv_slot);   /* rooted receiver slot: self may have moved */
                /* A Ruby-defined #initialize anywhere in the MRO wins over the default
                 * allocator (CRuby's Module.new always dispatches it).  rspec-mocks'
                 * `class ClassVerifyingDouble < Module` gets its #initialize from an
                 * included module, so an owner==receiver test misses it. */
                const struct korb_method *const im = korb_find_method_c(vm, *recv_slot, vm->mid_initialize, NULL);
                if (im != NULL && (im->kind == KORB_METHOD_ISEQ || im->kind == KORB_METHOD_DM)) {
                    slots[2] = slots[1];                      /* the new module/class (rooted across the dispatch) */
                    slots[3] = slots[2];                      /* receiver */
                    for (uint32_t i = 0; i < argc; i++) slots[4 + i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
                    korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the .new call's frame, past the restage */
                    RESULT ir = korb_send_impl(c, slots + 4 + argc, vm->mid_initialize, line, argc, block, def_env, captured_self);
                    if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                    return RESULT_OK(slots[2]);
                }
            }
            if (!is_mod) {                                  /* fire superclass.inherited(new_class) before the body block */
                CHECK(korb_register_subclass(c, slots + 4, slots[0], slots[1]));   /* record in super's subclass list */
                const uint32_t inh = korb_intern_lit(vm, "inherited", 9);
                {                                           /* no responds_to guard: an undef'd inherited is a NoMethodError (CRuby) */
                    slots[2] = slots[0]; slots[3] = slots[1];
                    korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the hook's caller is the .new call site */
                    RESULT hr = korb_send_impl(c, slots + 4, inh, line, 1, NULL, NULL, NULL);
                    if (UNLIKELY(hr.state != KORB_NORMAL)) return hr;
                }
            }
            if (block != NULL) {                            /* body block: def's land on the new class/module */
                korb_cref_push(c);                            /* a class body, not an instance_eval */
                korb_refine_push(c);                          /* `using` in the body ends with it */
                /* CRuby runs the body as `mod.module_eval(&blk)`: the new class is
                 * both self AND the default definee.  Naming the definee outright
                 * is what makes a FORWARDED proc (`Class.new(Base, &blk)`) work —
                 * korb_block_yield keeps a forwarded proc's own self, so relying
                 * on self alone put the `def` nowhere (minitest builds its fake
                 * test classes exactly this way). */
                c->def_definee = slots[1];
                slots[2] = slots[1];                        /* CRuby passes the new class/module to the block */
                RESULT br;
                korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the body links to the .new call site, not an outer `each` */
                if (def_env == KORB_BLK_FWD && block != KORB_BLK_CPROC) {
                    slots[3] = VAL2PROC(KORB_CSELF_VAL(captured_self))->env;   /* keep ITS closure env, rebind self */
                    br = korb_block_yield(c, slots + 4, block, (korb_value *)(uintptr_t)slots[3], &slots[2], 1, &slots[1]);
                } else {
                    br = korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, &slots[1]);
                }
                korb_cref_pop(c);
                korb_refine_pop(c);
                VAL2CLASS(slots[1])->cur_visibility = 0;     /* the body's bare `private` dies with it: a later
                                                              * define_method/attr on the class is public (CRuby
                                                              * keeps the default on the cref, koruby on the class) */
                if (br.state == KORB_BREAK) return korb_break_owned(c, block, def_env) ? RESULT_OK(br.value) : br;   /* Module.new { break v } is v */
                if (UNLIKELY(br.state != KORB_NORMAL)) return br;
            }
            return RESULT_OK(slots[1]);
        }
        if (VAL2CLASS(self)->members == KORB_NIL) {
            /* Struct.new(*members) OR a Struct-derived factory class with no
             * members of its own (`class Apple < Struct; end; Apple.new("C", :x)`
             * → Apple::C < Apple).  A real struct class has members set, so it
             * falls through to instance creation. */
            const korb_value c_struct = korb_const_get(vm, vm->name_struct);
            bool struct_factory = self == c_struct;
            for (korb_value sc = self; !struct_factory && KORB_CLASS_P(sc); sc = VAL2CLASS(sc)->superclass)
                if (sc == c_struct || VAL2CLASS(sc)->alloc_plain == 7) struct_factory = true;   /* 7: Struct.dup */
            if (struct_factory)
                return korb_struct_define(c, slots, KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc), block, def_env, captured_self, self);   /* → new struct class */
        }
        /* Struct/Data members are inherited (korb_class_new shares the member list
         * onto subclasses), so the receiver class itself carries them. */
        if (VAL2CLASS(self)->members != KORB_NIL) {        /* StructSubclass.new(*vals) / .new(member: v) → init */
            const bool is_data = VAL2CLASS(*recv_slot)->is_data;
            /* keywords with positional values, or more values than members (CRuby rb_data_s_new) */
            if (is_data && argc > 1 && korb_kwargs_hash_p(slots[-1]))
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0)", argc);
            if (is_data && !(argc == 1 && korb_kwargs_hash_p(slots[-1])) && argc > VAL2ARY(VAL2CLASS(*recv_slot)->members)->len)
                return korb_raise_argc(c, slots, argc, 0, VAL2ARY(VAL2CLASS(*recv_slot)->members)->len);   /* rb_error_arity: "expected 0" when no members */
            if (is_data) {                                 /* user-overridden Data#initialize (ISEQ) → allocate + dispatch it */
                korb_value didef = KORB_NIL;
                struct korb_method *const duinit = korb_find_method_c(vm, *recv_slot, vm->mid_initialize, &didef);
                if (duinit && duinit->kind == KORB_METHOD_ISEQ) {   /* the default is a CFUNC, so ISEQ ⇒ a real override */
                    const uint32_t nmem = VAL2ARY(VAL2CLASS(*recv_slot)->members)->len;
                    const bool kw_form = argc == 1 && korb_kwargs_hash_p(slots[-(korb_sword_t)argc]);   /* a positional Hash is member x's value (rb_data_s_new) */
                    /* Data.new always calls #initialize with KEYWORDS: map exact-count
                     * positional args to a member-keyed Hash so an override's **kw sees them.
                     * Build the kwargs Hash BEFORE allocating the instance (the instance
                     * lives in a slot right up to the invoke, no alloc after it). */
                    if (!kw_form && argc <= nmem && argc > 0) {   /* the first argc members (the rest: the override's missing keyword) */
                        slots[0] = UNWRAP(korb_hash_new(c, slots, nmem));   /* kwargs hash (rooted) */
                        korb_ref kh = KORB_REF_AT(&slots[0]);
                        for (uint32_t i = 0; i < argc; i++) {
                            slots[1] = korb_ary_ptr(VAL2ARY(VAL2CLASS(*recv_slot)->members))[i];   /* member sym (re-read; rooted) */
                            slots[2] = slots[-(korb_sword_t)argc + (korb_sword_t)i];                       /* positional value (re-read from args region) */
                            CHECK(korb_hash_set(c, slots + 3, kh, KORB_REF_AT(&slots[1]), slots[2]));
                        }
                        ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_KWARGS;   /* written as keywords, so **kw collects it */
                        slots[1] = UNWRAP(korb_obj_new(c, slots + 1, *recv_slot));   /* instance (allocated last, rooted) */
                        /* This #initialize frame sits ABOVE the window korb_send_impl laid out, so
                         * the cells below it are live caller slots, not a header.  Stage one:
                         * korb_invoke_method fills only the identity and self, and a stale even
                         * korb_value left in the EP cell is read back as an open KorbEnv. */
                        slots[2] = 0;                                  /* base[-4] (identity) */
                        slots[3] = korb_flink_carry(c, slots - (korb_sword_t)argc - 3);   /* base[-3]: the site's own link */
                        slots[4] = 0;                                  /* base[-2] (EP)       */
                        slots[5] = slots[1];                                  /* base[-1] (self)     */
                        korb_value *const ibase = slots + 6;
                        ibase[0] = slots[0];               /* the single kwargs Hash → override's **kw */
                        RESULT ir = korb_invoke_method(c, ibase + 1, duinit, 1, line, vm->mid_initialize, slots[1], didef, block, def_env, KORB_CSELF_VAL(captured_self));
                        KORB_NEW_INIT_CHECK(ir, block, def_env);
                        return RESULT_OK(slots[1]);
                    }
                    slots[0] = UNWRAP(korb_obj_new(c, slots, *recv_slot));   /* the instance (rooted) */
                    /* This #initialize frame sits ABOVE the window korb_send_impl laid out, so
                     * the cells below it are live caller slots, not a header.  Stage one:
                     * korb_invoke_method fills only the identity and self, and a stale even
                     * korb_value left in the EP cell is read back as an open KorbEnv. */
                    slots[1] = 0;                                  /* base[-4] (identity) */
                    slots[2] = korb_flink_carry(c, slots - (korb_sword_t)argc - 3);   /* base[-3]: the site's own link */
                    slots[3] = 0;                                  /* base[-2] (EP)       */
                    slots[4] = slots[0];                                  /* base[-1] (self)     */
                    korb_value *const ibase = slots + 5;
                    for (uint32_t i = 0; i < argc; i++) ibase[i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];   /* forward args (post-alloc, GC-safe) */
                    RESULT ir = korb_invoke_method(c, ibase + argc, duinit, argc, line, vm->mid_initialize, slots[0], didef, block, def_env, KORB_CSELF_VAL(captured_self));
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    return RESULT_OK(slots[0]);            /* re-read the (possibly moved) instance */
                }
            } else {                                       /* Struct: dispatch a user-overridden #initialize (ISEQ); default is the CFUNC */
                korb_value sudef = KORB_NIL;
                struct korb_method *const suinit = korb_find_method_c(vm, *recv_slot, vm->mid_initialize, &sudef);
                if (suinit && suinit->kind == KORB_METHOD_ISEQ) {   /* a real override (the built-in korb_m_struct_initialize is a CFUNC) */
                    slots[0] = UNWRAP(korb_obj_new(c, slots, *recv_slot));   /* the instance (rooted) */
                    /* This #initialize frame sits ABOVE the window korb_send_impl laid out, so
                     * the cells below it are live caller slots, not a header.  Stage one:
                     * korb_invoke_method fills only the identity and self, and a stale even
                     * korb_value left in the EP cell is read back as an open KorbEnv. */
                    slots[1] = 0;                                  /* base[-4] (identity) */
                    slots[2] = korb_flink_carry(c, slots - (korb_sword_t)argc - 3);   /* base[-3]: the site's own link */
                    slots[3] = 0;                                  /* base[-2] (EP)       */
                    slots[4] = slots[0];                                  /* base[-1] (self)     */
                    korb_value *const ibase = slots + 5;
                    for (uint32_t i = 0; i < argc; i++) ibase[i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];   /* forward args (post-alloc, GC-safe) */
                    RESULT ir = korb_invoke_method(c, ibase + argc, suinit, argc, line, vm->mid_initialize, slots[0], sudef, block, def_env, KORB_CSELF_VAL(captured_self));
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    return RESULT_OK(slots[0]);            /* members set by the override's super(...) → korb_m_struct_initialize */
                }
            }
            if (is_data && argc == 1 && korb_kwargs_hash_p(slots[-(korb_sword_t)argc])) {   /* normalize String keyword keys → Symbols (dup String/Symbol → last wins) */
                const KorbHash *const h0 = VAL2HASH(slots[-(korb_sword_t)argc]);
                bool has_str = false;
                for (uint32_t j = 0; j < h0->len; j++)
                    if (!SYMBOL_P(korb_hash_pairs(h0)[2 * j])) { has_str = true; break; }
                if (has_str) {
                    slots[0] = slots[-(korb_sword_t)argc];
                    slots[1] = UNWRAP(korb_hash_new(c, slots + 1, VAL2HASH(slots[0])->len));
                    for (uint32_t j = 0; j < VAL2HASH(slots[0])->len; j++) {
                        korb_value k = korb_hash_pairs(VAL2HASH(slots[0]))[2 * j];
                        if (!SYMBOL_P(k) && !KORB_STRING_P(k)) {      /* a key names a member via #to_str (CRuby) */
                            slots[4] = k;
                            if (UNLIKELY(!korb_responds_to(c, k, korb_intern_lit(vm, "to_str", 6))))
                                return korb_raise_not_sym(c, slots, k);
                            const char *const knm = korb_coerce_name(c, k);   /* interned: outlives the dispatch */
                            const RESULT kr = korb_send(c, slots + 5, korb_intern_lit(vm, "to_str", 6), 0, 0);
                            if (UNLIKELY(kr.state != KORB_NORMAL)) return kr;
                            if (UNLIKELY(!KORB_STRING_P(kr.value)))
                                return korb_raise(c, slots, KORB_E_TYPE, line, "can't convert %s into String (%s#to_str gives %s)",
                                                  knm, knm, korb_coerce_name(c, kr.value));
                            k = kr.value;
                        }
                        slots[2] = KORB_STRING_P(k) ? ID2SYM(korb_intern_enc(vm, korb_str_ptr(VAL2STR(k)), VAL2STR(k)->len, KORB_STR_ENC(k))) : k;
                        if (KORB_STRING_P(k)) {                    /* a String key naming no member: CRuby shows it as a String */
                            const KorbArray *const mm = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                            bool member = false;
                            for (uint32_t m2 = 0; m2 < mm->len; m2++) if (korb_ary_ptr(mm)[m2] == slots[2]) { member = true; break; }
                            if (!member) {
                                char kb[512];                      /* CRuby reports the unset members before an unknown key */
                                if (korb_data_kw_error(c, mm, VAL2HASH(slots[0]), kb, sizeof kb, true) && strncmp(kb, "missing", 7) == 0)
                                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "%s", kb);
                                char ib[256]; korb_desc_inspect(c, k, ib, sizeof ib);
                                return korb_raise(c, slots, KORB_E_ARGUMENT, line, "unknown keyword: %s", ib);
                            }
                        }
                        slots[3] = korb_hash_pairs(VAL2HASH(slots[0]))[2 * j + 1];
                        CHECK(korb_hash_set(c, slots + 5, KORB_REF_AT(&slots[1]), KORB_REF_AT(&slots[2]), slots[3]));
                    }
                    ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_KWARGS;   /* still keywords */
                    slots[-(korb_sword_t)argc] = slots[1];
                }
            }
            /* Data kwargs: a single Hash of all-symbol keys is taken as keyword form,
             * so validate it against the members (unknown / missing keyword). */
            if (is_data && argc == 1 && korb_kwargs_hash_p(slots[-(korb_sword_t)argc])) {
                const KorbHash *const h = VAL2HASH(slots[-(korb_sword_t)argc]);
                bool all_sym = h->len > 0;
                for (uint32_t j = 0; j < h->len; j++) if (!SYMBOL_P(korb_hash_pairs(h)[2 * j])) { all_sym = false; break; }
                if (all_sym) {   /* every missing member first, then every unknown key (CRuby) */
                    char kb[512];
                    if (korb_data_kw_error(c, VAL2ARY(VAL2CLASS(*recv_slot)->members), h, kb, sizeof kb, true))
                        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "%s", kb);
                }
            }
            if (UNLIKELY(is_data && argc >= 2 && korb_kwargs_hash_p(slots[-1])))   /* rb_data_s_new: keywords with positionals → arity 0 (the hash counts) */
                return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0)", argc);
            /* Data.new accepts positional OR keyword; the keyword form is a single
             * Hash the call site tagged as keywords (KORB_FL_KWARGS). */
            if (is_data && !(argc == 1 && korb_kwargs_hash_p(slots[-(korb_sword_t)argc])) &&
                argc != VAL2ARY(VAL2CLASS(*recv_slot)->members)->len) {
                const KorbArray *const mm = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                if (argc < mm->len) {                          /* positional shortfall → the unfilled members are missing keywords */
                    char buf[512]; int off = snprintf(buf, sizeof buf, "missing keyword%s:", (mm->len - argc) > 1 ? "s" : "");
                    for (uint32_t i = argc; i < mm->len && off < (int)sizeof buf; i++)
                        off += snprintf(buf + off, sizeof buf - off, "%s %s", i > argc ? "," : "", KORB_INSPECT_TMP(c, korb_ary_ptr(mm)[i]));
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "%s", buf);
                }
                return mm->len == 0 ? korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0)", argc)
                                    : korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0..%u)", argc, mm->len);
            }
            if (!is_data) {                                /* too many positional values → ArgumentError */
                const KorbArray *const mm = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                const bool kw = korb_struct_kw_call_p(VAL2CLASS(*recv_slot)->struct_kwinit, argc,
                                                      argc >= 1 ? slots[-(korb_sword_t)argc] : KORB_NIL);
                if (UNLIKELY(!kw && argc > mm->len)) {
                    if (VAL2CLASS(*recv_slot)->struct_kwinit == 1)   /* keyword_init: true takes no positionals */
                        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0)", argc);
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "struct size differs");
                }
            }
            korb_value obj = UNWRAP(korb_obj_new(c, slots, *recv_slot));
            slots[0] = obj;
            const bool kwinit = is_data
                ? (argc == 1 && korb_kwargs_hash_p(slots[-(korb_sword_t)argc]))
                : korb_struct_kw_call_p(VAL2CLASS(*recv_slot)->struct_kwinit, argc,
                                        argc >= 1 ? slots[-(korb_sword_t)argc] : KORB_NIL);
            /* keyword_init: true takes keywords ONLY — positional values are an
             * arity error (CRuby), not a silent member-by-position fill. */
            if (UNLIKELY(!is_data && VAL2CLASS(*recv_slot)->struct_kwinit == 1 && !kwinit && argc > 0))
                return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0)", argc);
            if (kwinit) {                                  /* reject keyword arguments that aren't members */
                const KorbHash *const kh = VAL2HASH(slots[-(korb_sword_t)argc]);
                const KorbArray *const mem0 = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                char ukbuf[256]; int uklen = 0, ukn = 0;
                ukbuf[0] = '\0';
                for (uint32_t hi = 0; hi < kh->len; hi++) {
                    const korb_value key = korb_hash_pairs(kh)[2 * hi];
                    bool found = false;
                    for (uint32_t mi = 0; mi < mem0->len; mi++) if (korb_ary_ptr(mem0)[mi] == key) { found = true; break; }
                    if (found || uklen >= (int)sizeof(ukbuf) - 64) { if (!found) ukn++; continue; }
                    if (SYMBOL_P(key))                      /* Struct names them bare, Data with the colon */
                        uklen += snprintf(ukbuf + uklen, sizeof(ukbuf) - (size_t)uklen, "%s%s%s", ukn++ ? ", " : "",
                                          is_data ? ":" : "", korb_sym_name(vm, SYM2ID(key)));
                    else if (KORB_STRING_P(key))            /* a String key is reported quoted (CRuby) */
                        uklen += snprintf(ukbuf + uklen, sizeof(ukbuf) - (size_t)uklen, "%s\"%.*s\"", ukn++ ? ", " : "",
                                          (int)VAL2STR(key)->len, korb_str_ptr(VAL2STR(key)));
                    else
                        uklen += snprintf(ukbuf + uklen, sizeof(ukbuf) - (size_t)uklen, "%s%s", ukn++ ? ", " : "", korb_type_name(key));
                }
                if (UNLIKELY(ukn > 0)) {
                    if (!is_data) {                            /* a String key may name a member: the cold side decides */
                        const RESULT sr = korb_struct_kw_rekey(c, slots + 1, &slots[-(korb_sword_t)argc], KORB_REF_AT(&slots[0]), line);
                        if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                        if (sr.value == KORB_TRUE) ukn = 0;
                    }
                    if (ukn > 0) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "unknown keyword%s: %s",
                                                   (!is_data || ukn > 1) ? "s" : "", ukbuf);
                }
            }
            for (uint32_t i = 0; ; i++) {
                const KorbArray *mem = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                if (i >= mem->len) break;
                korb_value iv = korb_member_ivar_sym(vm, korb_ary_ptr(mem)[i]);
                if (kwinit) {                              /* keyword_init: pull member by name from the kwargs hash */
                    int32_t hi = korb_hash_find(VAL2HASH(slots[-(korb_sword_t)argc]), korb_ary_ptr(mem)[i]);
                    slots[1] = hi >= 0 ? korb_hash_pairs(VAL2HASH(slots[-(korb_sword_t)argc]))[2*hi+1] : KORB_NIL;
                } else {
                    slots[1] = (i < argc) ? slots[-(korb_sword_t)argc + (korb_sword_t)i] : KORB_NIL;
                }
                CHECK(korb_ivar_set(c, slots + 2, KORB_REF_AT(&slots[0]), iv, slots[1]));
            }
            if (is_data && AROH_IS_GC_OBJECT(slots[0]))   /* Data instances are frozen (CRuby) */
                ((AroObjectHeader *)(uintptr_t)slots[0])->flags |= KORB_FL_FROZEN;
            return RESULT_OK(slots[0]);
        }
      seq_payload:   /* korb_class_new_kind 3 from the top */
        if (self == korb_builtin_class_obj(vm, KORB_C_ARRAY)) {       /* Array.new(n[,v]) / Array.new(n){|i|} / Array.new(ary) */
            if (UNLIKELY(argc >= 3)) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0..2)", argc);
            if (argc == 1) {                               /* Array.new(ary) / #to_ary-able → a copy */
                korb_value av = slots[-(korb_sword_t)argc];
                if (!KORB_ARRAY_P(av) && KORB_OBJECT_P(av)) {   /* #to_ary; nil → fall through to the size form */
                    const RESULT r = korb_coerce_to_ary_x(c, slots, &av, true);
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                }
                if (KORB_ARRAY_P(av)) {
                    slots[0] = av;
                    const uint32_t m = VAL2ARY(slots[0])->len;
                    slots[1] = UNWRAP(korb_ary_new(c, slots + 1, m));
                    korb_ref cdst = KORB_REF_AT(&slots[1]);
                    for (uint32_t i = 0; i < m; i++) CHECK(korb_ary_push_val(c, slots + 2, cdst, korb_ary_ptr(VAL2ARY(slots[0]))[i]));
                    return RESULT_OK(KORB_REF_GET(cdst));
                }
            }
            korb_sword_t n = 0;
            if (argc >= 1) {
                korb_value nv = slots[-(korb_sword_t)argc];
                if (UNLIKELY(!korb_to_index(nv, &n))) {
                    if (KORB_BIGNUM_P(nv)) {                 /* a real Integer, just too large for an array size */
                        return korb_raise_no_int(c, slots, nv);   /* NUM2LONG's RangeError, also for a negative one */
                    }
                    RESULT cr = korb_coerce_to_int(c, slots, &nv);   /* else coerce the size via #to_int */
                    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                    if (!korb_to_index(nv, &n)) return korb_raise_no_int(c, slots, nv);
                }
                if (UNLIKELY(n < 0)) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "negative array size");
                if (UNLIKELY(n > (korb_sword_t)UINT32_MAX)) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "array size too big");   /* koruby's array length is 32-bit */
            }
            /* same rb_warn pair as Array#initialize (the fast path skips it) */
            if (UNLIKELY(block != NULL && argc != 1))
                CHECK(korb_warn_caller_r(c, slots, slots - argc + KORB_FLINK_OFF, argc == 0 ? "given block not used" : "block supersedes default value argument"));
            slots[0] = UNWRAP(korb_ary_new(c, slots, (uint32_t)n));
            korb_ref dst = KORB_REF_AT(&slots[0]);
            for (korb_sword_t i = 0; i < n; i++) {
                if (block != NULL) {
                    korb_value iv = LONG2FIX(i);
                    RESULT r = korb_block_yield(c, slots + 1, block, def_env, &iv, 1, captured_self);
                    if (UNLIKELY(r.state != KORB_NORMAL)) return r;
                    CHECK(korb_ary_push_val(c, slots + 1, dst, r.value));
                } else {
                    CHECK(korb_ary_push_val(c, slots + 1, dst, argc >= 2 ? slots[-(korb_sword_t)argc + 1] : KORB_NIL));
                }
            }
            return RESULT_OK(KORB_REF_GET(dst));
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_PROC)) {         /* Proc.new { } → a real Proc (not a generic Object) */
            if (UNLIKELY(block == NULL))
                return korb_raise(c, slots, KORB_E_ARGUMENT, line, "tried to create Proc object without a block");
            /* `Proc.new(&p)` / `Proc.new(&method)` — the block is a forwarded Proc
             * (def_env is the FWD sentinel, captured_self holds it): return it as-is. */
            if (def_env == KORB_BLK_FWD)
                return RESULT_OK(KORB_CSELF_VAL(captured_self));
            /* block-arg def_env arrives tagged (base|1); korb_make_proc wants the raw base. */
            RESULT pr = korb_block_to_proc(c, slots, block, def_env, captured_self);
            if (LIKELY(pr.state == KORB_NORMAL) && KORB_PROC_P(pr.value) && !VAL2PROC(pr.value)->is_lambda)
                VAL2PROC(pr.value)->brk_orphan = 1;             /* its break target, Proc.new, has returned */
            return pr;
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_ENUMERATOR) && block != NULL) {   /* Enumerator.new([size]) { |y| ... } — deferred generator */
            if (UNLIKELY(argc > 1)) return korb_raise_argc(c, slots, argc, 0, 1);
            if (argc >= 1) CHECK(korb_enum_size_arg(c, slots, &slots[-(korb_sword_t)argc]));
            slots[0] = UNWRAP(korb_block_to_proc(c, slots, block, def_env, captured_self));
            const korb_value gsize = (argc >= 1) ? slots[-(korb_sword_t)argc] : KORB_NIL;   /* optional leading size arg — re-read after proc alloc (may be a heap callable) */
            return korb_enum_gen_new(c, slots + 1, slots[0], gsize);   /* store the block + known/callable size; terminals drive it (bounded) */
        }
        if (KORB_CLASS_P(vm->lazy_class) && *recv_slot == vm->lazy_class && block != NULL) {   /* Enumerator::Lazy.new(obj[, size]) { |y, *vals| ... } */
            const korb_value lsize = (argc >= 2) ? slots[-(korb_sword_t)argc + 1] : KORB_NIL;   /* size = 2nd arg */
            slots[0] = UNWRAP(korb_block_to_proc(c, slots, block, def_env, captured_self));
            RESULT lr = korb_lazy_gen_new(c, slots + 1, slots[0], false);   /* a lazy generator; the size tests never drive it */
            if (LIKELY(lr.state == KORB_NORMAL) && KORB_ENUM_P(lr.value)) VAL2ENUM(lr.value)->size = FIXNUM_P(lsize) ? lsize : KORB_NIL;
            return lr;
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_HASH)) {         /* Hash.new([default][, capacity:]) / Hash.new { |h,k| } */
            uint32_t hargc = argc;
            if (hargc >= 1 && KORB_HASH_P(slots[-1]) &&
                (((const AroObjectHeader *)(uintptr_t)slots[-1])->flags & KORB_FL_KWARGS)) {
                CHECK(korb_hash_init_kw_check(c, slots, &slots[-1], line));   /* only capacity: (a sizing hint koruby has no use for) */
                hargc--;
            }
            if (hargc > 1) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %d, expected 0..1)", (int)hargc);
            if (block != NULL && hargc >= 1) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given 1, expected 0)");
            slots[0] = UNWRAP(korb_hash_new(c, slots, 4));
            if (block != NULL) {                            /* default_proc: called on [] miss with (hash, key) */
                if (def_env == KORB_BLK_FWD) slots[1] = KORB_CSELF_VAL(captured_self);   /* Hash.new(&pr) → keep pr's identity, don't re-wrap */
                else {
                    slots[1] = UNWRAP(korb_make_proc(c, slots + 1, block, def_env, KORB_CSELF_VAL(captured_self), 0));
                    VAL2PROC(slots[1])->brk_orphan = 1;   /* runs after Hash.new returned: a break has no target */
                }
                CHECK(korb_hash_dp_arity_check(c, slots + 2, slots[1]));
                ARO_STORE(c, VAL2HASH(slots[0]), (korb_value *)(uintptr_t)&VAL2HASH(slots[0])->default_proc, slots[1]);
            } else if (hargc >= 1) {
                ARO_STORE(c, VAL2HASH(slots[0]), (korb_value *)(uintptr_t)&VAL2HASH(slots[0])->default_val, slots[-(korb_sword_t)argc]);
            }
            return RESULT_OK(slots[0]);
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_SET)) {          /* Set.new([enum]) { |o| … } */
            const korb_value arg = argc >= 1 ? slots[-(korb_sword_t)argc] : KORB_NIL;
            if (argc < 1 || arg == KORB_NIL) {              /* Set.new / Set.new(nil) → empty */
                slots[0] = UNWRAP(korb_ary_new(c, slots, 0)); return korb_set_new(c, slots + 1, slots[0]);
            }
            korb_value src = korb_set_elems_of(arg);
            if (src == KORB_NIL) {
                /* CRuby drives the argument with #each_entry when it has one and
                 * #each otherwise; #to_a is only a shortcut for what we can see. */
                const uint32_t m_ee = korb_intern_lit(vm, "each_entry", 10);
                const uint32_t m_each = korb_intern_lit(vm, "each", 4);
                const uint32_t m_toa = korb_intern_lit(vm, "to_a", 4);
                const bool has_ee = korb_responds_to(c, arg, m_ee);
                if (UNLIKELY(!has_ee && !korb_responds_to(c, arg, m_each)))   /* #to_a alone is not enumerable */
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "value must be enumerable");
                slots[0] = arg;
                const uint32_t drive = has_ee ? m_ee : (korb_responds_to(c, arg, m_toa) ? m_toa : m_each);
                if (drive == m_toa) {
                    RESULT ar = korb_send_impl(c, slots + 1, m_toa, line, 0, NULL, NULL, NULL);
                    if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
                    if (UNLIKELY(!KORB_ARRAY_P(ar.value))) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "value must be enumerable");
                    src = ar.value;
                } else {   /* collect what the iterator yields via Enumerator */
                    slots[1] = ID2SYM(drive);
                    RESULT er = korb_send_impl(c, slots + 2, korb_intern_lit(vm, "to_enum", 7), line, 1, NULL, NULL, NULL);
                    if (UNLIKELY(er.state != KORB_NORMAL)) return er;
                    slots[0] = er.value;
                    RESULT ar = korb_send_impl(c, slots + 1, m_toa, line, 0, NULL, NULL, NULL);
                    if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
                    if (UNLIKELY(!KORB_ARRAY_P(ar.value))) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "value must be enumerable");
                    src = ar.value;
                }
            }
            slots[0] = src;                                 /* rooted src array */
            if (block != NULL) {                            /* Set.new(enum){ |o| … } → map each element */
                korb_ref sref = KORB_REF_AT(&slots[0]);
                slots[1] = UNWRAP(korb_ary_new(c, slots + 2, VAL2ARY(src)->len));
                korb_ref dst = KORB_REF_AT(&slots[1]);
                for (uint32_t i = 0; i < VAL2ARY(KORB_REF_GET(sref))->len; i++) {
                    slots[2] = korb_ary_ptr(VAL2ARY(KORB_REF_GET(sref)))[i];
                    RESULT yr = korb_block_yield(c, slots + 3, block, def_env, &slots[2], 1, captured_self);
                    if (UNLIKELY(yr.state != KORB_NORMAL)) return yr;
                    slots[2] = yr.value;
                    RESULT pr = korb_ary_push_val(c, slots + 3, dst, slots[2]);
                    if (UNLIKELY(pr.state != KORB_NORMAL)) return pr;
                }
                slots[0] = KORB_REF_GET(dst);
            }
            return korb_set_from_array(c, slots + 1, KORB_REF_AT(&slots[0]));
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_STRING)) {       /* String.new([str]) */
            if (argc == 1 && KORB_STRING_P(slots[-1])) {        /* kwargs (encoding:, capacity:) go through #initialize */
                slots[0] = slots[-1];                           /* root source across the alloc */
                uint32_t len = VAL2STR(slots[0])->len;
                KorbString *r = korb_str_alloc(c, slots + 1, len);
                memcpy(korb_str_ptr_w(r), korb_str_ptr(VAL2STR(slots[0])), len);   /* re-read src (moved) */
                KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(slots[0]));   /* String.new(str) keeps str's encoding */
                return RESULT_OK((korb_value)r);
            }
            if (argc == 0) {                            /* String.new → ASCII-8BIT (CRuby: no source literal) */
                RESULT nr = korb_str_new(c, slots, "", 0);
                if (LIKELY(nr.state == KORB_NORMAL)) KORB_STR_ENC_SET(nr.value, KORB_ENC_BINARY);
                return nr;
            }
            /* non-String source (#to_str-able) or kwargs-only: alloc empty, run
             * #initialize (which #to_str-coerces + replaces).  Instance rooted at
             * slots[1], args below base — same layout as the subclass path. */
            slots[0] = *recv_slot;                              /* root recv (String class) */
            slots[1] = UNWRAP(korb_str_new(c, slots + 1, "", 0));   /* instance (rooted) */
            KORB_STR_ENC_SET(slots[1], KORB_ENC_BINARY);      /* as String.allocate: String.new(capacity: n) stays ASCII-8BIT */
            RESULT ir = korb_m_str_initialize(c, slots + 2, KORB_REF_AT(&slots[1]),
                                              KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc));
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;   /* a raise, or return/throw/break aimed further out */
            return RESULT_OK(slots[1]);
        }
        /* subclass of a constructible builtin (String/Array/Hash/Set): build that
         * payload, tag it with the subclass via the override table, run the
         * subclass's initialize if it defines one (else builtin-construct args). */
        {
            enum korb_class base = korb_builtin_base_class(vm, self);
            /* subclass of Proc / Fiber: build the real payload via its constructor
             * (which consumes the block), then tag it with the subclass class. */
            if (base == KORB_C_THREAD) {                       /* Thread subclass: 実 rep + user #initialize */
                slots[0] = *recv_slot;                         /* subclass (root) */
                slots[1] = UNWRAP(korb_thread_alloc_handle(c, slots + 2));   /* 未初期化 thread */
                if (slots[0] != korb_builtin_class_obj(vm, KORB_C_THREAD)) korb_klass_override_set(c, slots[1], slots[0]);
                korb_value tidef = KORB_NIL;
                struct korb_method *const tinit = korb_find_method_c(vm, slots[0], vm->mid_initialize, &tidef);
                if (tinit != NULL && tinit->kind == KORB_METHOD_ISEQ) {
                    /* user #initialize(args…) — super は Thread class obj 上の cfn (init_body) に届く。
                     * invoke_method が [self|args] を組み直し recv slot に instance を書く
                     * (String subclass path と同型) */
                    korb_value *const ibase = slots - argc;
                    RESULT ir = korb_invoke_method(c, slots, tinit, argc, line, vm->mid_initialize,
                                                   slots[1], tidef, block, def_env, KORB_CSELF_VAL(captured_self));
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    if (UNLIKELY(VAL2THREAD(ibase[-1])->rep->blk == KORB_NIL)) {   /* initialize が super を呼ばなかった */
                        char cn[256]; korb_class_desc_into(c, korb_class_obj_of(c, ibase[-1]), cn, sizeof cn);
                        char msg[320]; snprintf(msg, sizeof msg, "uninitialized thread - check '%s#initialize'", cn);
                        return korb_raise_thread_error(c, slots, msg);
                    }
                    return RESULT_OK(ibase[-1]);
                }
                RESULT ir = korb_thread_init_body(c, slots + 2, KORB_REF_AT(&slots[1]),
                                                  KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc), block, def_env, captured_self);
                KORB_NEW_INIT_CHECK(ir, block, def_env);
                return RESULT_OK(slots[1]);
            }
            if (base == KORB_C_ENUMERATOR && korb_user_enum_subclass_p(vm, *recv_slot)) {   /* allocate's KorbEnumerator + #initialize(args) { } */
                slots[0] = *recv_slot;
                slots[1] = UNWRAP(korb_m_class_allocate(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(slots, 0)));
                korb_value *const st = slots + 2;                   /* [inst, args...] staged for the send */
                st[0] = slots[1];
                for (uint32_t i = 0; i < argc; i++) st[1 + i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
                CHECK(korb_send_impl(c, st + 1 + argc, vm->mid_initialize, line, argc, block, def_env, captured_self));
                return RESULT_OK(slots[1]);
            }
            if (base == KORB_C_MUTEX || base == KORB_C_CONDVAR) {   /* the real payload, then the subclass's #initialize(args) { } */
                slots[0] = *recv_slot;
                slots[1] = UNWRAP(base == KORB_C_MUTEX ? korb_mutex_s_new(c, slots + 2) : korb_condvar_s_new(c, slots + 2));
                korb_klass_override_set(c, slots[1], slots[0]);
                korb_value *const st = slots + 2;                   /* [inst, args...] staged for the send */
                st[0] = slots[1];
                for (uint32_t i = 0; i < argc; i++) st[1 + i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
                CHECK(korb_send_impl(c, st + 1 + argc, vm->mid_initialize, line, argc, block, def_env, captured_self));
                return RESULT_OK(slots[1]);
            }
            if (base == KORB_C_FIBER) {   /* allocate (rep NULL) + #initialize(args) { }, as CRuby: a subclass's initialize may call super with its own block, or not at all */
                slots[0] = *recv_slot;
                slots[1] = UNWRAP(korb_m_class_allocate(c, slots + 2, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(slots, 0)));
                korb_value *const st = slots + 2;                   /* [inst, args...] staged for the send */
                st[0] = slots[1];
                for (uint32_t i = 0; i < argc; i++) st[1 + i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
                CHECK(korb_send_impl(c, st + 1 + argc, vm->mid_initialize, line, argc, block, def_env, captured_self));
                return RESULT_OK(slots[1]);
            }
            if (base == KORB_C_PROC) {
                if (UNLIKELY(block == NULL))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line,
                                      "tried to create Proc object without a block");
                slots[0] = *recv_slot;                         /* root the subclass (recv) */
                if (base == KORB_C_PROC && def_env == KORB_BLK_FWD) {
                    /* `Sub.new(&p)`: CRuby hands back p itself when its class already
                     * matches, else a re-classed copy (proc_new). */
                    slots[1] = KORB_CSELF_VAL(captured_self);  /* the forwarded Proc */
                    if (korb_class_obj_of(c, slots[1]) != slots[0]) {
                        const RESULT dr = korb_send(c, slots + 2, korb_intern_lit(vm, "dup", 3), 0, 0);
                        if (UNLIKELY(dr.state != KORB_NORMAL)) return dr;
                        slots[1] = dr.value;
                        korb_klass_override_set(c, slots[1], slots[0]);
                    }
                } else {
                    const korb_value inst = UNWRAP(korb_make_proc(c, slots + 1, block, def_env, KORB_CSELF_VAL(captured_self), 0));
                    slots[1] = inst;                           /* root instance across the override set */
                    korb_klass_override_set(c, slots[1], slots[0]);   /* override class = the subclass */
                }
                {   /* a user `initialize` on the subclass still runs (CRuby): the
                     * object already exists, so this is a plain dispatch. */
                    korb_value idef = KORB_NIL;
                    const struct korb_method *const uinit =
                        korb_find_method_c(vm, slots[0], vm->mid_initialize, &idef);
                    if (uinit && uinit->kind == KORB_METHOD_ISEQ) {
                        slots[2] = slots[1];                   /* recv = the new instance */
                        for (uint32_t k = 0; k < argc; k++) slots[3 + k] = slots[-(korb_sword_t)argc + (korb_sword_t)k];
                        korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the .new call's frame, past the restage */
                        RESULT ir = korb_send_impl(c, slots + 3 + argc, vm->mid_initialize, line, argc,
                                                   block, def_env, captured_self);
                        if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                    }
                }
                return RESULT_OK(slots[1]);
            }
            /* Range.new(begin, end, exclude_end=false), and a Range subclass without its own #initialize: a real
             * Range payload, the subclass recorded in the override table (as String/Array subclasses) */
            if (base == KORB_C_RANGE && korb_range_default_init_p(c, self)) {
                if (UNLIKELY(argc < 2 || argc > 3))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 2..3)", argc);
                korb_value *const abase = &slots[-(korb_sword_t)argc];
                const uint32_t excl = (argc >= 3 && KORB_TRUTHY(abase[2])) ? 1u : 0u;
                if (self == korb_builtin_class_obj(vm, KORB_C_RANGE))
                    return korb_range_new(c, slots, KORB_REF_AT(&abase[0]), abase[1], excl);
                slots[0] = self;                                    /* root the subclass across the alloc */
                slots[1] = UNWRAP(korb_range_new(c, slots + 1, KORB_REF_AT(&abase[0]), abase[1], excl));
                ((AroObjectHeader *)(uintptr_t)slots[1])->flags &= ~(uint32_t)KORB_FL_FROZEN;   /* only Range itself makes frozen instances */
                korb_klass_override_set(c, slots[1], slots[0]);     /* both rooted; set does not GC */
                return RESULT_OK(slots[1]);
            }
            /* Range subclass with its OWN #initialize: build the real (still
             * empty) Range payload so the `super(b, e)` inside it has something
             * to fill. */
            if (base == KORB_C_RANGE) {
                korb_value idef = KORB_NIL;
                struct korb_method *const uinit = korb_find_method_c(vm, *recv_slot, vm->mid_initialize, &idef);
                if (uinit != NULL && uinit->kind == KORB_METHOD_ISEQ) {
                    slots[0] = *recv_slot;                     /* root the subclass */
                    slots[1] = KORB_NIL;
                    RESULT rr = korb_range_new(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_NIL, 0);
                    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
                    slots[1] = rr.value;
                    ((AroObjectHeader *)(uintptr_t)slots[1])->flags = (((AroObjectHeader *)(uintptr_t)slots[1])->flags & ~(uint32_t)KORB_FL_FROZEN) | KORB_FL_RANGE_UNINIT;   /* #initialize writes it */
                    korb_klass_override_set(c, slots[1], slots[0]);
                    korb_value *const ibase = slots - argc;
                    RESULT ir = korb_invoke_method(c, slots, uinit, argc, line, vm->mid_initialize,
                                                   slots[1], idef, block, def_env, KORB_CSELF_VAL(captured_self));
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    return RESULT_OK(ibase[-1]);   /* a Range SUBCLASS is not frozen (CRuby) */
                }
            }
            if (base == KORB_C_STRING || base == KORB_C_ARRAY || base == KORB_C_HASH || base == KORB_C_SET) {
                uint32_t imid = vm->mid_initialize;
                korb_value idef = KORB_NIL;
                struct korb_method *uinit = korb_mcache_find(vm, *recv_slot, imid, &idef);
                /* a builtin CFUNC initialize (e.g. Array#initialize for send) is
                 * not a user override — only ISEQ bodies customize construction. */
                if (uinit && uinit->kind != KORB_METHOD_ISEQ) uinit = NULL;
                slots[0] = *recv_slot;                         /* root the subclass (recv) */
                korb_value inst;
                if (base == KORB_C_ARRAY)      inst = UNWRAP(korb_ary_new(c, slots + 1, 0));
                else if (base == KORB_C_HASH)  inst = UNWRAP(korb_hash_new(c, slots + 1, 4));
                else if (base == KORB_C_SET) { slots[1] = UNWRAP(korb_ary_new(c, slots + 1, 0)); inst = UNWRAP(korb_set_new(c, slots + 2, slots[1])); }
                else {                                          /* String: copy a string arg unless initialize overrides */
                    if (!uinit && argc >= 1 && KORB_STRING_P(slots[-(korb_sword_t)argc])) {
                        slots[1] = slots[-(korb_sword_t)argc];
                        uint32_t len = VAL2STR(slots[1])->len;
                        KorbString *r = korb_str_alloc(c, slots + 2, len);
                        memcpy(korb_str_ptr_w(r), korb_str_ptr(VAL2STR(slots[1])), len);
                        KORB_STR_ENC_SET((korb_value)r, KORB_STR_ENC(slots[1]));   /* copy keeps the source's encoding */
                        inst = (korb_value)r;
                    } else {
                        inst = UNWRAP(korb_str_new(c, slots + 1, "", 0));
                        /* no source string → ASCII-8BIT, as String.new (a user
                         * #initialize that replaces content overrides this). */
                        KORB_STR_ENC_SET(inst, KORB_ENC_BINARY);
                    }
                }
                slots[1] = inst;                               /* root instance */
                korb_klass_override_set(c, slots[1], slots[0]);   /* override class = the subclass */
                if (!uinit && base == KORB_C_ARRAY && (argc >= 1 || block != NULL)) {
                    /* no ISEQ override → run the builtin Array#initialize so the args
                     * (size+default / array-copy / block) populate the subclass instance. */
                    RESULT ir = korb_m_ary_initialize(c, slots + 2, KORB_REF_AT(&slots[1]),
                                                      KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc), block, def_env, captured_self);
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    return RESULT_OK(slots[1]);
                }
                if (!uinit && base == KORB_C_HASH && (argc >= 1 || block != NULL)) {   /* Hash subclass: default value / default_proc */
                    if (block != NULL && argc >= 1)   /* same rule as Hash.new: one or the other, not both */
                        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0)", argc);
                    if (block != NULL) {
                        if (def_env == KORB_BLK_FWD) slots[2] = KORB_CSELF_VAL(captured_self);   /* new(&pr): pr itself, as Hash.new */
                        else {
                            slots[2] = UNWRAP(korb_make_proc(c, slots + 2, block, def_env, KORB_CSELF_VAL(captured_self), 0));
                            VAL2PROC(slots[2])->brk_orphan = 1;   /* as Hash.new */
                        }
                        CHECK(korb_hash_dp_arity_check(c, slots + 3, slots[2]));
                        ARO_STORE(c, VAL2HASH(slots[1]), (korb_value *)(uintptr_t)&VAL2HASH(slots[1])->default_proc, slots[2]);
                    } else {
                        ARO_STORE(c, VAL2HASH(slots[1]), (korb_value *)(uintptr_t)&VAL2HASH(slots[1])->default_val, slots[-(korb_sword_t)argc]);
                    }
                    return RESULT_OK(slots[1]);
                }
                if (!uinit && base == KORB_C_STRING && argc >= 1 && !(argc == 1 && KORB_STRING_P(slots[-(korb_sword_t)argc]))) {
                    /* a #to_str source, encoding: / capacity:, or a TypeError: String#initialize, as String.new */
                    RESULT ir = korb_m_str_initialize(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc));
                    if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                    return RESULT_OK(slots[1]);
                }
                if (!uinit && base == KORB_C_SET && (argc >= 1 || block != NULL)) {   /* Set subclass: Set#initialize (its #add may be the subclass's) */
                    RESULT ir = korb_m_set_initialize(c, slots + 2, KORB_REF_AT(&slots[1]),
                                                      KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc), block, def_env, captured_self);
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    return RESULT_OK(slots[1]);
                }
                if (uinit) {
                    korb_value *ibase = slots - argc;
                    /* korb_new_with_init's entry for a blockless new (SafeBuffer#initialize(str = ""), HWIA / InheritableOptions:
                     * railsbench 37k an iteration went the generic bind); slots[0..1] are the entry's locals, the instance stays in
                     * the frame's self cell */
                    NODE *const e = block != NULL || UNLIKELY(c->refinements != KORB_NIL) || (vm->refinements_active && uinit->refine_set != KORB_NIL) ? NULL
                                  : uinit->simple_entry != NULL && argc == (uint32_t)uinit->params_cnt ? uinit->simple_entry
                                  : uinit->opt_entries != NULL && argc >= uinit->req_cnt && argc <= (uint32_t)uinit->params_cnt ? uinit->opt_entries[argc - uinit->req_cnt]
                                  : NULL;
                    if (e != NULL) {
                        if (argc != 0) korb_kwargs_unmark_pos(c, slots + 2, &slots[-1]);   /* C's argv: the entry does not look */
                        ibase[-1] = slots[1];
                        korb_id_set(ibase, (korb_value)((uintptr_t)uinit | KORB_FID_METHOD));
                        const RESULT er = (*e->head.dispatcher)(c, e, slots);
                        if (UNLIKELY(er.state != KORB_NORMAL)) return korb_call_ret_cold(c, er, korb_flink_make(line, 0), imid, korb_id_get(ibase));
                        return RESULT_OK(ibase[-1]);   /* the (possibly moved) instance */
                    }
                    RESULT ir = korb_invoke_method(c, slots, uinit, argc, line, imid, slots[1], idef, block, def_env, KORB_CSELF_VAL(captured_self));
                    KORB_NEW_INIT_CHECK(ir, block, def_env);
                    return RESULT_OK(ibase[-1]);   /* the (possibly moved) instance */
                }
                return RESULT_OK(slots[1]);
            }
        }
        /* exception class → a KorbException (not a generic object): etype from
         * its MRO, optional string message, user-subclass tagged for #class /
         * rescue.  A user-defined ISEQ #initialize runs (its `super(msg)` reaches
         * korb_m_exc_initialize); otherwise arg0 string is the message. */
        const int et = korb_class_exc_etype(vm, *recv_slot);
        if (et >= 0) {
            slots[0] = *recv_slot;                                  /* root the class across allocs */
            KorbException *const e = korb_alloc(c, slots + 1, sizeof(KorbException), KORB_OBJ_EXCEPTION);
            e->etype = (unsigned)et;
            e->line = line;
            slots[1] = (korb_value)e;                                    /* root the exception */
            if (VAL2CLASS(slots[0])->exc_etype < 0)                 /* user subclass → tag instance */
                korb_exc_class_set(c, VAL2EXC(slots[1]), slots[0]);
            else
                korb_klass_word_sync(c, slots[1]);
            korb_value eidef = KORB_NIL;
            struct korb_method *const euinit = korb_find_method_c(vm, slots[0], vm->mid_initialize, &eidef);
            if (euinit && euinit->kind == KORB_METHOD_ISEQ) {
                /* This #initialize frame sits ABOVE the window korb_send_impl laid out, so
                 * the cells below it are live caller slots, not a header.  Stage one:
                 * korb_invoke_method fills only the identity and self, and a stale even
                 * korb_value left in the EP cell is read back as an open KorbEnv. */
                slots[2] = 0;                                  /* base[-4] (identity) */
                slots[3] = korb_flink_carry(c, slots - (korb_sword_t)argc - 3);   /* base[-3]: the site's own link */
                slots[4] = 0;                                  /* base[-2] (EP)       */
                slots[5] = slots[1];                                  /* base[-1] (self)     */
                korb_value *const ibase = slots + 6;
                for (uint32_t i = 0; i < argc; i++) ibase[i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
                RESULT ir = korb_invoke_method(c, ibase + argc, euinit, argc, line, vm->mid_initialize, slots[1], eidef, block, def_env, KORB_CSELF_VAL(captured_self));
                KORB_NEW_INIT_CHECK(ir, block, def_env);
                return RESULT_OK(slots[1]);                          /* exception identity (mutated in place) */
            }
            if (euinit && euinit->kind == KORB_METHOD_DM) {   /* define_method'd (sorbet's sig wrapper): sent like a call */
                slots[2] = slots[1];
                for (uint32_t i = 0; i < argc; i++) slots[3 + i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
                RESULT ir = korb_send_impl(c, slots + 3 + argc, vm->mid_initialize, line, argc, block, def_env, captured_self);
                KORB_NEW_INIT_CHECK(ir, block, def_env);
                return RESULT_OK(slots[1]);
            }
            if (UNLIKELY(argc > 1))
                return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0..1)", argc);
            if (argc >= 1)                                 /* default: arg0 is the message (any object; #to_s'd lazily) */
                ARO_STORE(c, VAL2EXC(slots[1]), &VAL2EXC(slots[1])->msg, slots[-(korb_sword_t)argc]);
            return RESULT_OK(slots[1]);
        }

        uint32_t init_mid = vm->mid_initialize;
        if (UNLIKELY(KORB_CLASS_P(*recv_slot) && VAL2CLASS(*recv_slot)->uninit))   /* Class.allocate's */
            return korb_raise(c, slots, KORB_E_TYPE, line, "can't instantiate uninitialized class");
        korb_value obj = UNWRAP(korb_obj_new(c, slots, *recv_slot));   /* klass=class (rooted) */
        /* find initialize AFTER the alloc-GC, re-reading the class from the
         * rooted recv slot (the pre-alloc class pointer would be stale). */
        korb_value init_def = KORB_NIL;
        struct korb_method *init = korb_mcache_find(vm, *recv_slot, init_mid, &init_def);
        if (init) {
            korb_value *base = slots - argc;
            base[-1] = obj;                    /* stage obj as self at the frame's bottom header */
            /* korb_dispatch_method handles a CFUNC initialize (e.g. the default
             * Object#initialize, or a builtin) as well as ISEQ; korb_invoke_method
             * is ISEQ-only and would misread a CFUNC's locals_cnt (SIGBUS) — this
             * is the `Klass.new(...) { block }` path, so a block may be present. */
            RESULT ir = korb_dispatch_method(c, slots, init, init_mid, line, argc, init_def, block, def_env, captured_self, true);
            KORB_NEW_INIT_CHECK(ir, block, def_env);
            return RESULT_OK(base[-1]);        /* the (possibly moved) obj */
        }
        if (UNLIKELY(argc != 0))
            return korb_raise(c, slots, KORB_E_ARGUMENT, line,
                              "wrong number of arguments (given %u, expected 0)", argc);
        return RESULT_OK(obj);
    }
}


/* Array.[] / Hash.[] / Set.[] on self or a subclass of it; the args are at slots[-argc..-1]. */
static RESULT
korb_class_aref(CTX *c, korb_value *slots, const uint32_t argc, const korb_value self)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t line = 0;
    if (self == korb_builtin_class_obj(vm, KORB_C_SET)) {       /* Set[a, b, ...] */
        korb_value *const base = &slots[-(korb_sword_t)argc];
        slots[0] = UNWRAP(korb_ary_new(c, slots, argc));
        korb_ref arr = KORB_REF_AT(&slots[0]);
        for (uint32_t i = 0; i < argc; i++) CHECK(korb_ary_push_val(c, slots + 1, arr, base[i]));
        return korb_set_from_array(c, slots + 1, arr);
    }
    else if (self == korb_builtin_class_obj(vm, KORB_C_ARRAY) ||
             self == korb_builtin_class_obj(vm, KORB_C_HASH)) {
        korb_value *const base = &slots[-(korb_sword_t)argc];
        if (self == korb_builtin_class_obj(vm, KORB_C_ARRAY)) {   /* Array[a, b, ...] → [a, b, ...] */
            slots[0] = UNWRAP(korb_ary_new(c, slots, argc));
            korb_ref dst = KORB_REF_AT(&slots[0]);
            for (uint32_t i = 0; i < argc; i++) CHECK(korb_ary_push_val(c, slots + 1, dst, base[i]));
            return RESULT_OK(KORB_REF_GET(dst));
        }
        /* Hash[k,v,k,v,...] | Hash[[[k,v],...]] | Hash[{...}] */
        slots[0] = UNWRAP(korb_hash_new(c, slots, argc));
        korb_ref dst = KORB_REF_AT(&slots[0]);
        if (argc == 1 && !KORB_HASH_P(base[0]) && !KORB_ARRAY_P(base[0]) && KORB_OBJECT_P(base[0]) &&
            korb_responds_to_coerce(c, slots + 2, base[0], korb_intern_lit(vm, "to_hash", 7))) {  /* Hash[obj] → obj.to_hash (tried before to_ary) */
            slots[1] = base[0];
            RESULT hr = korb_send_impl(c, slots + 2, korb_intern_lit(vm, "to_hash", 7), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(hr.state != KORB_NORMAL)) return hr;
            if (KORB_HASH_P(hr.value)) base[0] = hr.value;
            else if (UNLIKELY(hr.value != KORB_NIL))
                return korb_raise(c, slots, KORB_E_TYPE, line, "can't convert %s into Hash (%s#to_hash gives %s)",
                                  korb_coerce_name(c, base[0]), korb_coerce_name(c, base[0]), korb_coerce_name(c, hr.value));
        }
        if (argc == 1 && !KORB_HASH_P(base[0]) && !KORB_ARRAY_P(base[0]) && KORB_OBJECT_P(base[0]) &&
            korb_responds_to_coerce(c, slots + 2, base[0], korb_intern_lit(vm, "to_ary", 6))) {  /* Hash[obj] → obj.to_ary */
            slots[1] = base[0];
            RESULT ar = korb_send_impl(c, slots + 2, korb_intern_lit(vm, "to_ary", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
            if (KORB_ARRAY_P(ar.value)) base[0] = ar.value;
            else if (UNLIKELY(ar.value != KORB_NIL))
                return korb_raise(c, slots, KORB_E_TYPE, line, "can't convert %s into Array (%s#to_ary gives %s)",
                                  korb_coerce_name(c, base[0]), korb_coerce_name(c, base[0]), korb_coerce_name(c, ar.value));
        }
        if (argc == 1 && KORB_HASH_P(base[0])) {                          /* copy an existing Hash */
            const uint32_t n = VAL2HASH(base[0])->len;
            for (uint32_t i = 0; i < n; i++) {
                const KorbHash *src = VAL2HASH(base[0]);                   /* re-read: base[0] rooted, may move */
                slots[1] = korb_hash_pairs(src)[2*i];                         /* key + val into rooted slots */
                slots[2] = korb_hash_pairs(src)[2*i+1];
                CHECK(korb_hash_set(c, slots + 3, dst, KORB_REF_AT(&slots[1]), slots[2]));
            }
            return RESULT_OK(KORB_REF_GET(dst));
        }
        if (argc == 1 && KORB_ARRAY_P(base[0])) {                         /* array of [k,v] pairs */
            const uint32_t n = VAL2ARY(base[0])->len;
            for (uint32_t i = 0; i < n && i < VAL2ARY(base[0])->len; i++) {   /* a #to_ary may shrink the array */
                korb_value pr = korb_ary_ptr(VAL2ARY(base[0]))[i];        /* re-read */
                if (UNLIKELY(!KORB_ARRAY_P(pr) && KORB_OBJECT_P(pr))) {      /* rb_check_array_type: a wrong-typed #to_ary answer is its own TypeError */
                    korb_value ev = pr;
                    slots[1] = pr;
                    const RESULT cr = korb_coerce_to_ary_x(c, slots + 1, &ev, true);
                    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                    pr = cr.value == KORB_TRUE ? ev : slots[1];             /* the Array, or the (moved) element when it has no usable #to_ary */
                }
                if (UNLIKELY(!KORB_ARRAY_P(pr)))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong element type %s at %u (expected array)", korb_coerce_name(c, pr), i);
                if (UNLIKELY(VAL2ARY(pr)->len < 1 || VAL2ARY(pr)->len > 2))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "invalid number of elements (%u for 1..2)", VAL2ARY(pr)->len);
                slots[1] = korb_ary_ptr(VAL2ARY(pr))[0];                   /* key (rooted) */
                slots[2] = VAL2ARY(pr)->len >= 2 ? korb_ary_ptr(VAL2ARY(pr))[1] : KORB_NIL;
                CHECK(korb_hash_set(c, slots + 3, dst, KORB_REF_AT(&slots[1]), slots[2]));
            }
            return RESULT_OK(KORB_REF_GET(dst));
        }
        if (UNLIKELY(argc & 1u)) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "odd number of arguments for Hash");
        for (uint32_t i = 0; i < argc; i += 2)
            CHECK(korb_hash_set(c, slots + 1, dst, KORB_REF_AT(&base[i]), base[i+1]));
        return RESULT_OK(KORB_REF_GET(dst));
    }
    else if (korb_builtin_base_class(vm, self) == KORB_C_ARRAY) {
        /* SubArray[a, b, ...] — Array's [] class-constructor on a subclass → a
         * subclass instance holding the elements (the exact-Array case is handled above). */
        slots[0] = self;                                   /* root the subclass across allocs */
        korb_value *const abase = &slots[-(korb_sword_t)argc];
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, argc));
        korb_ref dst = KORB_REF_AT(&slots[1]);
        for (uint32_t i = 0; i < argc; i++) CHECK(korb_ary_push_val(c, slots + 2, dst, abase[i]));
        korb_klass_override_set(c, slots[1], slots[0]);
        return RESULT_OK(slots[1]);
    }
    else if (korb_builtin_base_class(vm, self) == KORB_C_SET) {
        /* SubSet[a, b, ...].  CRuby's Set.[] is Ruby (`def self.[](*ary) = new(ary)`),
         * so a subclass's own #initialize runs — concurrent-ruby's Set wrapper sets
         * its monitor there and every later call asserts on it. */
        korb_value *const abase = &slots[-(korb_sword_t)argc];
        slots[0] = self;                                   /* root the subclass */
        slots[1] = UNWRAP(korb_ary_new(c, slots + 1, argc));
        korb_ref arr = KORB_REF_AT(&slots[1]);
        for (uint32_t i = 0; i < argc; i++) CHECK(korb_ary_push_val(c, slots + 2, arr, abase[i]));
        slots[2] = slots[0];                               /* receiver */
        slots[3] = KORB_REF_GET(arr);                     /* the single argument */
        return korb_send_impl(c, slots + 4, korb_intern_lit(vm, "new", 3), line, 1, NULL, NULL, NULL);
    }
    else if (korb_builtin_base_class(vm, self) == KORB_C_HASH) {
        /* SubHash[k,v,...] | SubHash[[[k,v],...]] | SubHash[{...}] → subclass instance. */
        slots[0] = self;                                   /* root the subclass */
        korb_value *const abase = &slots[-(korb_sword_t)argc];
        slots[1] = UNWRAP(korb_hash_new(c, slots + 1, argc));
        korb_ref dst = KORB_REF_AT(&slots[1]);
        if (argc == 1 && !KORB_HASH_P(abase[0]) && !KORB_ARRAY_P(abase[0]) && KORB_OBJECT_P(abase[0])) {
            const uint32_t to_hash = korb_intern_lit(vm, "to_hash", 7), to_ary = korb_intern_lit(vm, "to_ary", 6);
            const uint32_t conv = korb_responds_to_coerce(c, slots + 3, abase[0], to_hash) ? to_hash
                                : korb_responds_to_coerce(c, slots + 3, abase[0], to_ary)  ? to_ary : 0;
            if (conv) {                                    /* SubHash[obj] → obj.to_hash, else obj.to_ary */
                slots[2] = abase[0];
                const RESULT cr = korb_send_impl(c, slots + 3, conv, 0, 0, NULL, NULL, NULL);
                if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                if (KORB_HASH_P(cr.value) || KORB_ARRAY_P(cr.value)) abase[0] = cr.value;
                else if (UNLIKELY(cr.value != KORB_NIL))
                    return korb_raise(c, slots, KORB_E_TYPE, line, "can't convert %s into %s (%s#%s gives %s)", korb_coerce_name(c, abase[0]),
                                      conv == to_hash ? "Hash" : "Array", korb_coerce_name(c, abase[0]), conv == to_hash ? "to_hash" : "to_ary", korb_coerce_name(c, cr.value));
            }
        }
        if (argc == 1 && KORB_HASH_P(abase[0])) {          /* copy an existing Hash */
            const uint32_t n = VAL2HASH(abase[0])->len;
            for (uint32_t i = 0; i < n; i++) {
                const KorbHash *src = VAL2HASH(abase[0]);
                slots[2] = korb_hash_pairs(src)[2*i]; slots[3] = korb_hash_pairs(src)[2*i+1];
                CHECK(korb_hash_set(c, slots + 4, dst, KORB_REF_AT(&slots[2]), slots[3]));
            }
        } else if (argc == 1 && KORB_ARRAY_P(abase[0])) {  /* array of [k,v] pairs */
            const uint32_t n = VAL2ARY(abase[0])->len;
            for (uint32_t i = 0; i < n && i < VAL2ARY(abase[0])->len; i++) {   /* a #to_ary may shrink the array */
                korb_value pr = korb_ary_ptr(VAL2ARY(abase[0]))[i];
                if (UNLIKELY(!KORB_ARRAY_P(pr) && KORB_OBJECT_P(pr))) {
                    korb_value ev = pr;
                    slots[2] = pr;
                    const RESULT cr = korb_coerce_to_ary_x(c, slots + 2, &ev, true);
                    if (UNLIKELY(cr.state != KORB_NORMAL)) return cr;
                    pr = cr.value == KORB_TRUE ? ev : slots[2];
                }
                if (UNLIKELY(!KORB_ARRAY_P(pr))) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong element type %s at %u (expected array)", korb_coerce_name(c, pr), i);
                if (UNLIKELY(VAL2ARY(pr)->len < 1 || VAL2ARY(pr)->len > 2))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "invalid number of elements (%u for 1..2)", VAL2ARY(pr)->len);
                slots[2] = korb_ary_ptr(VAL2ARY(pr))[0];
                slots[3] = VAL2ARY(pr)->len >= 2 ? korb_ary_ptr(VAL2ARY(pr))[1] : KORB_NIL;
                CHECK(korb_hash_set(c, slots + 4, dst, KORB_REF_AT(&slots[2]), slots[3]));
            }
        } else {
            if (UNLIKELY(argc & 1u)) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "odd number of arguments for Hash");
            for (uint32_t i = 0; i < argc; i += 2) CHECK(korb_hash_set(c, slots + 2, dst, KORB_REF_AT(&abase[i]), abase[i+1]));
        }
        korb_klass_override_set(c, slots[1], slots[0]);
        return RESULT_OK(slots[1]);
    }
    return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method '[]' for %s", korb_coerce_name(c, self));
}

/* Array.[] / Hash.[] / Set.[] as real table entries, so respond_to? / #method / singleton_methods see them (grape asks
 * `type.respond_to?(:[])` of Set); a user `def self.[]` and its `super` find them like any method. */
static RESULT
korb_m_builtin_class_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    const uint32_t argc = KORB_SLICE_LEN(a);
    for (uint32_t i = 0; i < argc; i++) slots[i] = KORB_SLICE_GET(a, i);
    return korb_class_aref(c, slots + argc, argc, KORB_REF_GET(self));
}

/* `Klass.new` from outside with Klass's own `new` private / protected: *out = its NoMethodError (or method_missing's answer) */
static __attribute__((noinline)) bool
korb_new_vis_refused(CTX *c, korb_value *slots, const uint32_t line, const uint32_t argc, const korb_value self,
                     NODE *block, korb_value *def_env, korb_value *captured_self, const korb_value caller_self, RESULT *out)
{
    const korb_value ncls = korb_dispatch_class(c, self);
    korb_value ndef = KORB_NIL;
    const struct korb_method *const nm = KORB_CLASS_P(ncls) ? korb_mcache_find(c->vm, ncls, c->vm->mid_new, &ndef) : NULL;
    if (LIKELY(nm == NULL || nm->visibility == 0)) return false;
    bool handled = false;
    *out = korb_check_call_vis_blk(c, slots, nm, c->vm->mid_new, line, self, caller_self, ndef, argc, &handled, 0, block, def_env, captured_self);
    return handled || out->state != KORB_NORMAL;
}
static RESULT
korb_send_impl_vis(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                   NODE *block, korb_value *def_env, korb_value *captured_self, const korb_value caller_self)
{
    struct korb_vm *const vm = c->vm;
    /* Internal C dispatch stages [recv, args] flush against the caller's cursor
     * (no @framehdr gap).  A user-method callee built off these args needs its
     * KORB_FRAME_HDR meta cells (identity/link/EP at base[-4..-2]) zeroed below
     * the receiver, so relocate the [recv,args] block up to a fresh region with
     * the gap.  recv lands at slots[3] (= new base[-1]); slots[0..2] become the
     * header.  Cheap (argc small) and only on this slow dispatch path — the
     * @framehdr fast path inlines korb_invoke_simple and never gets here. */
    /* a C method sending from C (Hash#eql? on nested hashes) reserves no frame: reserve like one, for the callee's scratch too */
    if (UNLIKELY(slots + 4 + argc + KORB_FRAME_SLACK > c->slots_high_water)) c->slots_high_water = slots + 4 + argc + KORB_FRAME_SLACK;
    memmove(slots + 3, slots - (korb_sword_t)argc - 1, ((size_t)argc + 1) * sizeof(korb_value));
    slots[0] = 0;                                       /* callee base[-4] (identity) */
    /* base[-3] is the callee's frame link (node.h): only what the caller handed
     * on (c->carry_base).  The cell below a flush [recv, args] window is NOT
     * read: a C caller's window has whatever it had there, and an odd korb_value
     * would walk as a link.  No carry = the chain ends here. */
    slots[1] = c->carry_base ? korb_flink_from_base(c, c->carry_base, c->carry_line_bits, &slots[1])
                             : korb_flink_cur_cframe(c, &slots[1]);   /* C called back into Ruby */
    c->carry_base = NULL;                                /* single use */
    slots[2] = 0;                                       /* callee base[-2] (EP) */
    slots += (korb_sword_t)argc + 4;                        /* new cursor: recv at slots[-argc-1], gap below */
    korb_value *const recv_slot = &slots[-(korb_sword_t)argc - 1];
    korb_value self = *recv_slot;

    /* send / __send__ / public_send: redispatch by the symbol/string name in arg0.
     * Shift recv into arg0's slot so [recv | arg1..] forms an argc-1 call.
     * A class may define its own #send (UDPSocket#send is a real method, not
     * the reflective one), and that must win — the universal forms are not
     * registered in any method table, so any hit here is a real definition. */
    if (UNLIKELY(mid == vm->mid_send || mid == vm->mid___send__ || mid == vm->mid_public_send) &&
        !korb_send_user_p(vm, korb_dispatch_class(c, self), mid) &&
        !(UNLIKELY(vm->send_undef_cnt != 0) && korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), mid))) {
        if (UNLIKELY(argc == 0))
            return mid == vm->mid_public_send ? korb_public_send_arg_raise(c, slots, argc, line)
                                              : korb_raise(c, slots, KORB_E_ARGUMENT, line, "no method name given");
        {
            korb_value name = slots[-(korb_sword_t)argc];           /* arg0 */
            const bool sym_name = SYMBOL_P(name);
            bool str_known = false;   /* a flag, not `name`: a #to_str coercion below may move the object */
            uint32_t rmid;
            if (sym_name) rmid = SYM2ID(name);
            else if (KORB_STRING_P(name)) {
                /* before interning: CRuby's rb_check_id; a miss is a private call only for a name that already exists */
                str_known = korb_sym_find(vm, korb_str_ptr(VAL2STR(name)), VAL2STR(name)->len) != UINT32_MAX;
                const RESULT ir = korb_str_check_id(c, slots, name, line);   /* malformed bytes: EncodingError (rb_check_id) */
                if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;
                rmid = SYM2ID(ir.value);
            }
            else {                                          /* coerce a #to_str name (scratch above the args; args/self are GC-rooted below) */
                const uint32_t to_str = korb_intern_lit(vm, "to_str", 6);
                if (UNLIKELY(!(KORB_OBJECT_P(name) && korb_responds_to_coerce_p(c, slots, &name, to_str))))
                    return mid == vm->mid_public_send ? korb_public_send_arg_raise(c, slots, argc, line)
                                                      : korb_raise_line_fill(c, korb_raise_not_sym(c, slots, slots[-(korb_sword_t)argc]), line);
                slots[0] = name;
                RESULT sr = korb_send_impl(c, slots + 1, to_str, line, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(sr.value == KORB_NIL))          /* nil: CRuby inspects the name ("#<X> is not a symbol nor a string") */
                    return korb_raise_line_fill(c, korb_raise_not_sym(c, slots + 1, slots[0]), line);
                if (UNLIKELY(!KORB_STRING_P(sr.value)))      /* #to_str answered the wrong type: CRuby names the converter */
                    return korb_raise_conv_mismatch(c, slots + 1, slots[-(korb_sword_t)argc], sr.value, "String", "to_str");
                slots[0] = sr.value;                        /* root the coerced String while interning */
                rmid = korb_intern_enc(vm, korb_str_ptr(VAL2STR(slots[0])), VAL2STR(slots[0])->len, KORB_STR_ENC(slots[0]));
                self = *recv_slot;                          /* re-read: the #to_str dispatch may have GC-moved self */
            }
            if (mid == vm->mid_public_send) {              /* public_send refuses private/protected methods */
                const korb_value dcls = korb_dispatch_class(c, self);
                korb_value mdef = KORB_NIL;
                const struct korb_method *me = KORB_CLASS_P(dcls) ? korb_class_find_method(dcls, rmid, &mdef) : NULL;
                if (UNLIKELY(vm->refinements_active) && c->refinements != KORB_NIL && KORB_CLASS_P(dcls)) {
                    const struct korb_method *const rm = korb_refined_find(c, dcls, rmid, &mdef);   /* a refined private one too */
                    if (rm != NULL && rm->kind != KORB_METHOD_UNDEF) me = rm;
                }
                if (me != NULL && me->visibility != 0 &&
                    !(me->kind == KORB_METHOD_CFUNC && me->rfn == korb_m_obj_method_missing)) {   /* a violation: a user #method_missing takes it, block too (CRuby); the default one, called by hand, is its own ArgumentError */
                    slots[-(korb_sword_t)argc] = self;     /* recv → arg0 slot, as the plain call below stages it */
                    bool mmh = false;
                    const RESULT vr = korb_check_call_vis_blk(c, slots, me, rmid, line, self, KORB_VIS_OUTSIDE, mdef, argc - 1, &mmh, 0,
                                                              block, def_env, captured_self);
                    return mmh ? vr : korb_public_send_framed(c, vr, line);
                }
            }
            if (mid == vm->mid_public_send) {              /* under its C frame: [recv, args] restaged above this window */
                korb_value *const base = slots - argc;
                slots[0] = self;
                for (uint32_t i = 1; i < argc; i++) slots[i] = base[i];
                c->carry_base = NULL;
                const korb_flink_t saved = korb_cframe_enter(c, base, vm->public_send_m);
                const RESULT r = korb_send_impl(c, slots + argc, rmid, line, argc - 1, block, def_env, captured_self);
                korb_cframe_leave(c, saved);
                if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, vm->public_send_m);
                return r;
            }
            slots[-(korb_sword_t)argc] = self;                 /* recv → arg0 slot; args shift down by one */
            korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the re-stage below shifts the cell out of reach */
            return korb_send_impl_vis(c, slots, rmid, line, argc - 1, block, def_env, captured_self,
                                      sym_name || str_known ? self : KORB_UNDEF);   /* a Symbol / already-interned String name: a call on self, a miss is a private call (CRuby); a never-interned String or a #to_str one is not */
        }
    }

    if (UNLIKELY(vm->refinements_active) && c->refinements != KORB_NIL) {   /* refined dispatch (also covers send/__send__/public_send, which re-enter here) */
        RESULT rr;
        if (korb_refined_dispatch(c, slots, mid, line, argc, self, block, def_env, captured_self, &rr, true, caller_self)) return rr;
        self = *recv_slot;   /* Defensive, NOT a fix for a live bug: every `return false` inside
                              * korb_refined_dispatch sits BEFORE its only allocating call
                              * (korb_dispatch_method), so today the fall-through path cannot
                              * collect and `self` cannot be stale.  value_read_after_gc.ql
                              * flags it anyway — an intraprocedural CFG cannot see that the
                              * allocating path always returns — and KORB_STALE_CHECK under
                              * ASTRO_GC_STRESS=1 confirms it never goes stale.  Kept because
                              * it costs nothing on a cold path and stops the hazard from
                              * appearing if korb_refined_dispatch ever grows an allocating
                              * early return.  See docs/done.md 2026-09-07. */
    }

    /* user instance → dispatch through its class chain (miss falls to Object). */
    if (KORB_OBJECT_P(self) && !KORB_OBJ_MAIN_P(self)) {
        korb_value def_class = KORB_NIL;
        struct korb_method *um = korb_mcache_find(vm, korb_dispatch_class(c, self), mid, &def_class);
        if (um) {
            KORB_SEND_VIS_GUARD(um, def_class);
            /* a simple method without a block (a user ==, &:sym's callee): its own entry, as a cached send hit,
             * not korb_dispatch_method's kind cascade */
            if (block == NULL && um->kind == KORB_METHOD_ISEQ && um->is_simple && um->simple_entry != NULL &&
                argc == (uint32_t)um->params_cnt && LIKELY(c->refinements == KORB_NIL))
                return korb_send_entry_direct(c, slots, um, argc, mid);
            return korb_dispatch_method(c, slots, um, mid, line, argc, def_class, block, def_env, captured_self, true);
        }
    }
    /* class receiver → Klass.new (allocate + initialize). */
    else if (KORB_CLASS_P(self) && VAL2CLASS(self)->is_module &&
             VAL2CLASS(self)->name_sym == korb_intern_lit(vm, "Kernel", 6) &&
             /* …unless something is defined ON the Kernel module object itself:
              * `def Kernel.foo`, or an rspec `allow(Kernel).to receive(:exec)`.
              * Only its OWN singleton table counts — the MRO above it reaches
              * Kernel's instance methods and would disable the shortcut. */
             korb_class_own_method(korb_dispatch_class(c, self), mid) == NULL) {   /* Kernel.Integer / .Float / .puts ... */
        /* a Module-level method first (to_s / name / ancestors: Kernel is a
         * Module), then a Kernel-own instance method used module_function style */
        korb_value dc = KORB_NIL;
        struct korb_method *m2 = NULL;
        const korb_value meta = korb_dispatch_class(c, self);
        if (KORB_CLASS_P(meta)) m2 = korb_find_method_c(vm, meta, mid, &dc);
        if (!m2) { dc = KORB_NIL; m2 = korb_mcache_find(vm, self, mid, &dc); }
        if (m2) return korb_dispatch_method(c, slots, m2, mid, line, argc, dc, block, def_env, captured_self, true);
        return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method '%s' for module Kernel", korb_sym_msg_name(vm, mid));
    }
    else if (KORB_CLASS_P(self) && mid == vm->mid_new) {
        if (caller_self != KORB_UNDEF && korb_class_new_kind(c, self) == 2) {   /* 2: it may have a `new` of its own, and a private one (private_class_method :new) */
            RESULT vr;
            if (UNLIKELY(korb_new_vis_refused(c, slots, line, argc, self, block, def_env, captured_self, caller_self, &vr))) return vr;
        }
        /* CRuby's opt_new gave way; `Class.new` is a C singleton method there, always traced */
        if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) && (vm->class_new_redefined || self == korb_builtin_class_obj(vm, KORB_C_CLASS))) {
            if (!c->new_traced) return korb_new_traced(c, slots, mid, line, argc, block, def_env, captured_self, KORB_UNDEF);   /* visibility is checked above */
            c->new_traced = false;
        }
        const RESULT nr = korb_send_new_cascade(c, slots, mid, line, argc, block, def_env, captured_self, recv_slot, self);
        if (UNLIKELY(nr.state == KORB_RAISE)) {   /* the frames only a raise needs: the slot may hold the instance by now */
            const korb_value rv = *recv_slot;
            korb_new_bt(c, nr, korb_new_frames_of(c, KORB_CLASS_P(rv) ? rv : korb_class_obj_of(c, rv)), line);
        }
        return nr;
    }

    /* Unified receiver dispatch for builtins, overridden/extended builtins,
     * exceptions and `main`: resolve `mid` through the receiver's class-object
     * MRO (which holds the native builtin methods as CFUNC entries, plus any
     * reopened/redefined user methods and included modules) via the method
     * cache, then invoke.  One path → drop-in reopen semantics. */
    const korb_value start_cls = korb_dispatch_class(c, self);
    korb_value def_class = KORB_NIL;
    struct korb_method *const m =
        KORB_CLASS_P(start_cls) ? korb_mcache_find(vm, start_cls, mid, &def_class) : NULL;
    if (UNLIKELY(m == NULL)) {
        /* user-defined method_missing(name, *args) catches the miss. */
        if (KORB_CLASS_P(start_cls)) {
            const uint32_t mm_mid = vm->mid_method_missing;
            korb_value mm_def = KORB_NIL;
            struct korb_method *const mm = korb_mcache_find(vm, start_cls, mm_mid, &mm_def);
            if (mm) {                                          /* stage [identity | link | EP | self | :name | args...] */
                slots[0] = 0;                                  /* base[-4] (identity) */
                /* base[-3]: #method_missing stands in for the call that missed,
                 * so it takes that call's own link — the cell stays live below. */
                slots[1] = korb_flink_carry(c, slots - (korb_sword_t)argc - 3);
                slots[2] = 0;                                  /* base[-2] (EP)       */
                slots[3] = self;                               /* base[-1] (self)  */
                slots[4] = ID2SYM(mid);                        /* arg0 = missing method name */
                c->mm_vcall_mid = 0; c->mm_vis_mid = 0; c->mm_super_mid = 0;       /* a receiver'd miss: a `super` here is a NoMethodError */
                c->mm_fcall_mid = caller_self == self ? mid : 0;   /* `self.foo` is a private call */
                for (uint32_t j = 0; j < argc; j++) slots[5 + j] = slots[-(korb_sword_t)argc + (korb_sword_t)j];
                return korb_dispatch_method(c, slots + argc + 5, mm, mm_mid, line, argc + 1, mm_def, block, def_env, captured_self, true);
            }
        }
        if (UNLIKELY(mid == vm->mid_method_missing)) {     /* an undef'd #method_missing called by hand: CRuby's rb_method_missing */
            if (argc == 0) return korb_raise(c, slots + 1, KORB_E_ARGUMENT, line, "no method name given");
            if (SYMBOL_P(slots[-(korb_sword_t)argc])) mid = (uint32_t)SYM2ID(slots[-(korb_sword_t)argc]);   /* names the method it was given */
        }
        const bool self_call = caller_self == self;       /* `self.foo`: #private_call? */
        slots[0] = self;                                   /* root receiver across the raise + ivar_set allocs */
        char rdbuf[256];
        const char *const rd = korb_nomethod_recv_desc(c, slots + 2, slots[0], rdbuf, sizeof rdbuf);
        RESULT r = korb_raise(c, slots + 1, KORB_E_NOMETHOD, line,
                              "undefined method '%s' for %s",
                              korb_sym_msg_name(vm, mid), rd);
        if (LIKELY(KORB_EXC_P(r.value))) {                 /* attach #name / #receiver metadata */
            slots[1] = r.value;
            korb_ref eref = KORB_REF_AT(&slots[1]);
            korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__name", 7)), ID2SYM(mid));
            korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__has_recv", 11)), KORB_TRUE);
            korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__receiver", 11)), slots[0]);
            RESULT ar = korb_ary_new(c, slots + 2, argc);   /* @__args = the args passed to the missing method */
            if (LIKELY(ar.state == KORB_NORMAL)) {
                slots[2] = ar.value;
                korb_ref argsref = KORB_REF_AT(&slots[2]);
                for (uint32_t j = 0; j < argc; j++)
                    korb_ary_push_val(c, slots + 3, argsref, slots[-(korb_sword_t)argc + j]);
                korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(vm, "@__args", 7)), KORB_REF_GET(argsref));
            }
            if (self_call)
                korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__priv_call", 12)), KORB_TRUE);
            r.value = KORB_REF_GET(eref);
        }
        return r;
    }
    KORB_SEND_VIS_GUARD(m, def_class);
    return korb_dispatch_method(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self, true);
}
#undef KORB_SEND_VIS_GUARD

/* Out of line: the 2 KB MRO buffer would otherwise sit in every korb_send_impl_vis
 * frame, and that frame is on the C stack once per Ruby call through this path. */
static __attribute__((noinline, cold)) bool
korb_super_new_skip_p(CTX *c, korb_value self, korb_value sdef, const korb_value skip)
{
    KORB_MRO_PEEK(smro, sn, korb_dispatch_class(c, self));   /* no allocation below: raw class pointers are fine */
    int si = -1, sdi = -1;
    for (int i = 0; i < sn; i++) {
        if (si < 0 && smro[i] == sdef) si = i;
        if (sdi < 0 && smro[i] == skip) sdi = i;
    }
    return sdef == skip || (si >= 0 && sdi >= 0 && si <= sdi) || korb_class_has_ancestor(sdef, skip);
}

/* public_send's own argument errors come from a 'Kernel#public_send' frame (CRuby: a
 * real C method; send / __send__ are optimized away and show none).  koruby's
 * public_send is in no method table, so the frame is named here. */
static RESULT korb_public_send_framed(CTX *c, const RESULT r, uint32_t line) {
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) {
        korb_bt_push(c->vm, NULL, line, "Kernel#public_send");   /* a C frame: borrows the caller's file */
        VAL2EXC(r.value)->line = line;
    }
    return r;
}

__attribute__((cold, noinline)) static RESULT
korb_public_send_arg_raise(CTX *c, korb_value *slots, uint32_t argc, uint32_t line)
{
    return korb_public_send_framed(c, argc == 0 ? korb_raise(c, slots, KORB_E_ARGUMENT, line, "no method name given")
                                                : korb_raise_line_fill(c, korb_raise_not_sym(c, slots, slots[-(korb_sword_t)argc]), line), line);
}

static inline bool
korb_send_user_p(struct korb_vm *const vm, const korb_value klass, const uint32_t mid)
{
    if (UNLIKELY(!KORB_CLASS_P(klass))) return false;
    const KorbClass *const k = VAL2CLASS(klass);
    const uint8_t bits = LIKELY((k->send_user & 0x80) && k->send_serial == vm->method_serial) ? k->send_user : korb_send_user_fill(vm, klass);
    return bits & (mid == vm->mid_send ? 1u : mid == vm->mid___send__ ? 2u : 4u);
}

/* korb_send_user_defined for the three universal forms, answered from bits on the
 * class (valid while method_serial holds): optcarrot sends every opcode through `send`. */
static __attribute__((noinline)) uint8_t
korb_send_user_fill(struct korb_vm *const vm, const korb_value klass)
{
    const uint32_t mids[3] = { vm->mid_send, vm->mid___send__, vm->mid_public_send };
    uint8_t bits = 0x80;
    for (int i = 0; i < 3; i++) if (korb_send_user_defined(vm, klass, mids[i]) != NULL) bits |= (uint8_t)(1u << i);
    /* #send / #public_send are Kernel's: a BasicObject descendant has only #__send__, so they miss like any name */
    if (vm->kernel_mod != KORB_NIL && !korb_class_has_ancestor(klass, vm->kernel_mod)) {
        bool kcopy = false;
        KORB_MRO_PEEK(kmro, kn, klass);
        for (int i = 0; i < kn && !kcopy; i++) kcopy = KORB_CLASS_P(kmro[i]) && VAL2CLASS(kmro[i])->kernel_copy;
        if (!kcopy) bits |= 1u | 4u;
    }
    KorbClass *const k = VAL2CLASS(klass);
    k->send_user = bits; k->send_serial = vm->method_serial;
    return bits;
}

/* Cached "does the receiver's class define its own send/__send__/public_send?"
 * — the reflective forms live in no method table, so a hit is a real user
 * definition.  Uncached, this walk scanned Object/Kernel's whole table on every
 * `send` (25% of optcarrot's AOT time). */
static inline struct korb_method *
korb_send_user_defined(struct korb_vm *vm, korb_value klass, uint32_t mid)
{
    if (UNLIKELY(!KORB_CLASS_P(klass))) return NULL;
    korb_value def = KORB_NIL;
    return korb_mcache_find(vm, klass, mid, &def);
}

/* rb_check_inheritable's "(given an instance of X)": nil / true / false are named by their class too */
static const char *
korb_super_desc(CTX *c, korb_value *slots, korb_value v, char *buf, size_t bsz)
{
    if (v == KORB_NIL)   return "an instance of NilClass";
    if (v == KORB_TRUE)  return "an instance of TrueClass";
    if (v == KORB_FALSE) return "an instance of FalseClass";
    return korb_recv_desc(c, slots, v, buf, bsz);
}

/* ... and the method a define_method(&:sym / &meth) defined: the block given at
 * the call goes on to the captured send (`o.mm { }` → meth.call { }). */
static RESULT korb_cproc_call_blk(CTX *c, korb_value *restrict slots, korb_value procv,
                                  const korb_value *restrict argv, uint32_t argc,
                                  NODE *block, korb_value *def_env, korb_value *cself) {
    const KorbProc *const p = VAL2PROC(procv);
    const uint32_t mid = p->sym_mid;
    if (p->meth != 0) {                                  /* Method#to_proc: Method#call on the captured definition */
        for (int32_t i = (int32_t)argc - 1; i >= 0; i--) slots[1 + i] = argv[i];
        slots[0] = p->meth;
        return korb_m_meth_call(c, slots + 1 + argc, KORB_REF_AT(&slots[0]), KORB_SLICE_MAKE(&slots[1], argc), block, def_env, cself);
    }
    if (p->self != KORB_NIL) {                           /* bound receiver: recv.mid(args...) */
        const korb_value recv = p->self;
        for (int32_t i = (int32_t)argc - 1; i >= 0; i--) slots[1 + i] = argv[i];
        slots[0] = recv;
        return korb_send_impl(c, slots + 1 + argc, mid, 0, argc, block, def_env, cself);
    }
    if (UNLIKELY(argc < 1)) {                            /* Symbol#to_proc: args[0].mid(args[1..]) */
        c->carry_base = NULL;                            /* the yield's link dies with it */
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no receiver given");   /* CRuby's Symbol#to_proc */
    }
    for (int32_t i = (int32_t)argc - 1; i >= 0; i--) slots[i] = argv[i];
    if (UNLIKELY(p->refine_set != KORB_NIL)) {           /* the refinements where `&:sym` was written */
        const korb_value set = p->refine_set;
        korb_refine_push(c);
        c->refinements = set;
        const RESULT r = korb_send_impl_vis(c, slots + argc, mid, 0, argc - 1, block, def_env, cself, KORB_VIS_OUTSIDE);
        korb_refine_pop(c);
        return r;
    }
    return korb_send_impl_vis(c, slots + argc, mid, 0, argc - 1, block, def_env, cself, KORB_VIS_OUTSIDE);   /* public only */
}

/* ====================================================================================================
 * 5. メソッドの種類で振り分ける（ISEQ / C メソッド / attr / define_method）
 * ==================================================================================================== */

/* `X.new` while :c_call / :c_return are traced: Class#new's events around the generic branch (re-entered once) */
static __attribute__((noinline, cold)) RESULT
korb_new_traced(CTX *c, korb_value *slots, const uint32_t mid, const uint32_t line, const uint32_t argc, NODE *block,
                korb_value *def_env, korb_value *captured_self, const korb_value caller_self)
{
    const korb_value *const link = &slots[-(korb_sword_t)argc] - 3;
    slots[0] = caller_self;                              /* parked: the hook runs Ruby */
    CHECK(korb_trace_class_new(c, slots + 1, KORB_TRE_C_CALL, link, slots[-(korb_sword_t)argc - 1], KORB_NIL));
    c->new_traced = true;
    RESULT r = korb_send_impl_vis(c, slots, mid, line, argc, block, def_env, captured_self, slots[0]);
    c->new_traced = false;
    slots[0] = r.value;                                  /* rooted across the hook */
    const RESULT tr = korb_trace_class_new(c, slots + 1, KORB_TRE_C_RETURN, link, slots[-(korb_sword_t)argc - 1],
                                           r.state == KORB_NORMAL ? slots[0] : KORB_NIL);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    r.value = slots[0];
    return r;
}

/* a prelude method that is C in CRuby (Enumerator#next) while :c_call / :c_return are traced: the events around it */
static __attribute__((noinline, cold)) RESULT
korb_clike_traced(CTX *c, korb_value *slots, struct korb_method *const m, const uint32_t mid, const uint32_t line, const uint32_t argc,
                  const korb_value def_class, NODE *block, korb_value *def_env, korb_value *captured_self, const bool framed)
{
    const korb_value *const link = &slots[-(korb_sword_t)argc] - 3;
    slots[0] = def_class;                                /* parked: the hook runs Ruby */
    CHECK(korb_trace_cfunc(c, slots + 1, KORB_TRE_C_CALL, m, link, slots[-(korb_sword_t)argc - 1], KORB_NIL));
    c->clike_traced = m;
    RESULT r = korb_dispatch_method(c, slots, m, mid, line, argc, slots[0], block, def_env, captured_self, framed);
    slots[0] = r.value;                                  /* rooted across the hook */
    const RESULT tr = korb_trace_cfunc(c, slots + 1, KORB_TRE_C_RETURN, m, link, slots[-(korb_sword_t)argc - 1],
                                       r.state == KORB_NORMAL ? slots[0] : KORB_NIL);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    r.value = slots[0];
    return r;
}

/* a define_method'd method while :call / :return are traced: the events around its (b_call'ing) body */
static __attribute__((noinline, cold)) RESULT
korb_dm_traced(CTX *c, korb_value *slots, struct korb_method *const m, const uint32_t mid, const uint32_t line, const uint32_t argc,
               const korb_value def_class, NODE *block, korb_value *def_env, korb_value *captured_self, const bool framed)
{
    const korb_value *const link = &slots[-(korb_sword_t)argc] - 3;
    uint32_t fs = 0, ln = 0;
    const KorbProc *const p = VAL2PROC(m->dm_proc);
    if (p->iseq == NULL || p->iseq == KORB_BLK_CPROC || !korb_get_srcloc(c->vm, p->iseq, &fs, &ln)) fs = 0;
    slots[0] = def_class;                                /* parked: the hook runs Ruby */
    CHECK(korb_trace_bmethod(c, slots + 1, KORB_TRE_CALL, m, link, slots[-(korb_sword_t)argc - 1], KORB_NIL, fs, ln));
    c->dm_traced = m;
    RESULT r = korb_dispatch_method(c, slots, m, mid, line, argc, slots[0], block, def_env, captured_self, framed);
    slots[0] = r.value;                                  /* rooted across the hook */
    const RESULT tr = korb_trace_bmethod(c, slots + 1, KORB_TRE_RETURN, m, link, slots[-(korb_sword_t)argc - 1],
                                         r.state == KORB_NORMAL ? slots[0] : KORB_NIL, fs, ln);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    r.value = slots[0];
    return r;
}

/* :call / :return for `super` into a define_method'd method (its body is run without korb_dispatch_method).
 * The receiver is parked in sc[0]; the hook runs above sc[2]. */
static __attribute__((noinline, cold)) RESULT
korb_super_dm_trace(CTX *c, korb_value *sc, const uint32_t ev, struct korb_method *const m, const korb_value *const link, const korb_value val)
{
    uint32_t fs = 0, ln = 0;
    const KorbProc *const p = VAL2PROC(m->dm_proc);
    if (!korb_get_srcloc(c->vm, p->iseq, &fs, &ln)) fs = 0;
    return korb_trace_bmethod(c, sc + 3, ev, m, link, sc[0], val, fs, ln);   /* sc[0..2]: receiver, captured_self, value */
}

/* :raise for the exception `*excp` a C method called through `link` raised, unless it fired already */
static __attribute__((noinline, cold)) RESULT
korb_trace_c_raise(CTX *c, korb_value *slots, const korb_value *const link, korb_value *const excp,
                   const struct korb_method *const m, const korb_value self)
{
    if (!(c->vm->trace_mask & KORB_TRE_RAISE) || !KORB_EXC_P(*excp) || VAL2EXC(*excp)->raise_traced) return RESULT_OK(KORB_NIL);
    VAL2EXC(*excp)->raise_traced = 1;
    uint32_t rfile = 0, rline = 0;
    (void)korb_caller_pos(c, (korb_value *)(uintptr_t)link, &rfile, &rline);
    korb_value *const fb = korb_link_base(c, link);
    if (fb != NULL && VAL2EXC(*excp)->backtrace == KORB_NIL) {   /* CRuby's is set at the raise */
        slots[0] = *excp;
        (void)korb_capture_backtrace(c, slots, fb);
        *excp = slots[0];
    }
    if (m != NULL && !korb_trace_rb_core_p(c, m))   /* CRuby: in the C method's frame (its method_id / defined_class) */
        return korb_trace_bmethod(c, slots, KORB_TRE_RAISE, m, link, self, *excp, 0, 0);
    return korb_trace_event_at(c, slots, KORB_TRE_RAISE, fb, fb ? fb[-1] : KORB_NIL, *excp, rline);
}

/* a global C function (Kernel#String / #format) while :c_call / :c_return are traced; `base` is its argument window */
static __attribute__((noinline, cold)) RESULT
korb_builtin_call_traced(CTX *c, korb_value *slots, const struct korb_method *const m, const uint32_t mid, const uint32_t line,
                         const uint32_t argc, const bool framed)
{
    korb_value *const base = &slots[-(korb_sword_t)argc];
    const korb_value *const link = base - 3;
    CHECK(korb_trace_cfunc(c, slots, KORB_TRE_C_CALL, m, link, base[-1], KORB_NIL));
    const bool raise_ev = m->bfn == korb_bi_raise && (c->vm->trace_mask & KORB_TRE_RAISE);
    c->raise_defer = raise_ev;
    const korb_flink_t saved = framed ? korb_cframe_enter(c, base, m) : 0;
    RESULT r = m->bfn(c, slots, KORB_SLICE_MAKE(base, argc));
    if (framed) korb_cframe_leave(c, saved);
    c->raise_defer = false;
    if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    slots[0] = r.value;                                  /* rooted across the hook */
    if (UNLIKELY(r.state == KORB_RAISE) && !raise_ev) CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0], m, base[-1]));
    CHECK(korb_trace_cfunc(c, slots + 1, KORB_TRE_C_RETURN, m, link, base[-1], r.state == KORB_NORMAL ? slots[0] : KORB_NIL));
    if (raise_ev && r.state == KORB_RAISE && KORB_EXC_P(slots[0])) {   /* CRuby: c_return :raise, then :raise */
        VAL2EXC(slots[0])->raise_traced = 0;
        CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0], NULL, KORB_NIL));
    }
    r.value = slots[0];
    return r;
}

/* korb_dispatch_method's C arm while :c_call / :c_return are traced: the events around the call (c_return also when
 * it raises, with nil, as CRuby's unwinding fires it).  The frame is always entered: the hook's caller is the C method. */
static __attribute__((noinline, cold)) RESULT
korb_dispatch_cfunc_traced(CTX *c, korb_value *slots, const struct korb_method *const m, const uint32_t mid, const uint32_t line,
                           const uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, const bool framed)
{
    (void)framed;
    korb_value *const cbase = &slots[-(korb_sword_t)argc];
    const korb_value *link = cbase - 3;
    if (c->carry_base != NULL) {                         /* a node's deopt send: the frame it staged */
        slots[0] = korb_flink_from_base(c, c->carry_base, c->carry_line_bits, &slots[0]);
        c->carry_base = NULL;
        link = slots++;
    }
    CHECK(korb_trace_cfunc(c, slots, KORB_TRE_C_CALL, m, link, cbase[-1], KORB_NIL));
    const bool rbc = korb_trace_rb_core_p(c, m);         /* its :return fires in its frame, a c_return after it */
    const korb_flink_t saved = korb_cframe_enter(c, cbase, m);
    RESULT r = m->uses_block ? m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), block, def_env, captured_self)
                             : m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
    slots[0] = r.value;                                  /* rooted across the hook */
    const bool mm = m->mid == c->vm->mid_method_missing;   /* its NoMethodError's :raise follows the c_return */
    if (rbc) {
        const RESULT tr = korb_trace_cfunc(c, slots + 1, KORB_TRE_C_RETURN, m, link, cbase[-1], r.state == KORB_NORMAL ? slots[0] : KORB_NIL);
        if (UNLIKELY(tr.state != KORB_NORMAL)) { korb_cframe_leave(c, saved); return tr; }
    }
    korb_cframe_leave(c, saved);
    if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(slots[0])) korb_bt_unwind(c, VAL2EXC(slots[0]), line, mid, m);   /* the :return hook may have moved it */
    if (!rbc) {
        if (UNLIKELY(r.state == KORB_RAISE) && !mm) CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0], m, cbase[-1]));
        const RESULT tr = korb_trace_cfunc(c, slots + 1, KORB_TRE_C_RETURN, m, link, cbase[-1], r.state == KORB_NORMAL ? slots[0] : KORB_NIL);
        if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    }
    if (UNLIKELY(r.state == KORB_RAISE) && mm) CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0], NULL, KORB_NIL));
    r.value = slots[0];
    return r;
}

/* an attr_reader / attr_writer while traced: a C method to CRuby (:c_call / :c_return around it) */
static __attribute__((noinline, cold)) RESULT
korb_dispatch_attr_traced(CTX *c, korb_value *const slots, korb_value *const sc, const struct korb_method *const m,
                          const uint32_t line, const uint32_t argc, korb_value *const recv_slot)
{
    /* slots: the call's window (the argument below it); sc: free scratch; recv_slot: the rooted receiver */
    const korb_value *const link = &slots[-(korb_sword_t)argc - 3];
    CHECK(korb_trace_cfunc(c, sc, KORB_TRE_C_CALL, m, link, *recv_slot, KORB_NIL));
    RESULT r;
    if (m->kind == KORB_METHOD_ATTR_R) {
        r = UNLIKELY(argc != 0) ? korb_raise_attr_arity(c, sc, line, argc) : RESULT_OK(korb_ivar_get(c, *recv_slot, ID2SYM(m->attr_ivar)));
    } else if (UNLIKELY(argc != 1)) {
        r = korb_raise(c, sc, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 1)", argc);
    } else {
        KORB_CHECK_FROZEN_AT(c, sc, *recv_slot, line);
        CHECK(korb_ivar_set(c, sc, KORB_REF_AT(recv_slot), ID2SYM(m->attr_ivar), slots[-(korb_sword_t)argc]));
        r = RESULT_OK(slots[-(korb_sword_t)argc]);
    }
    sc[0] = r.value;
    const RESULT tr = korb_trace_cfunc(c, sc + 1, KORB_TRE_C_RETURN, m, link, *recv_slot, r.state == KORB_NORMAL ? sc[0] : KORB_NIL);
    if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    r.value = sc[0];
    return r;
}

static __attribute__((no_stack_protector)) RESULT
korb_dispatch_method(CTX *c, korb_value *slots, struct korb_method *m, uint32_t mid,
                     uint32_t line, uint32_t argc, korb_value def_class,
                     NODE *block, korb_value *def_env, korb_value *captured_self, bool framed)
{
    korb_value *const recv_slot = &slots[-(korb_sword_t)argc - 1];
    korb_value self = *recv_slot;
    switch (m->kind) {
      case KORB_METHOD_BUILTIN: {   /* global C function reached via send / method_missing / Kernel.x */
        if (UNLIKELY(m->params_cnt >= 0 && (uint32_t)m->params_cnt != argc))
            return korb_raise_arity(c, slots, m, mid, line, "wrong number of arguments (given %u, expected %d)", argc, m->params_cnt);
        korb_value *const bbase = &slots[-(korb_sword_t)argc];
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS)) {
            const korb_value *const cb_saved = c->bi_caller_base;
            const uint32_t cl_saved = c->bi_caller_line;
            c->bi_caller_base = NULL; c->bi_caller_line = 0;
            const RESULT r = korb_builtin_call_traced(c, slots, m, mid, line, argc, framed);
            c->bi_caller_base = cb_saved; c->bi_caller_line = cl_saved;
            return r;
        }
        const korb_flink_t bsaved = framed ? korb_cframe_enter(c, bbase, m) : 0;
        const korb_value *const cb_saved = c->bi_caller_base;
        const uint32_t cl_saved = c->bi_caller_line;
        c->bi_caller_base = NULL; c->bi_caller_line = 0;   /* this path has the link cell; don't inherit a `super`'s frame */
        RESULT r = m->bfn(c, slots, KORB_SLICE_MAKE(bbase, argc));
        c->bi_caller_base = cb_saved; c->bi_caller_line = cl_saved;
        if (framed) korb_cframe_leave(c, bsaved);
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
        return r;
      }
      case KORB_METHOD_ATTR_R:
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS)) return korb_dispatch_attr_traced(c, slots, slots, m, line, argc, recv_slot);
        if (UNLIKELY(argc != 0)) return korb_raise_attr_arity(c, slots, line, argc);
        return RESULT_OK(korb_ivar_get(c, self, ID2SYM(m->attr_ivar)));
      case KORB_METHOD_ATTR_W: {
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS)) return korb_dispatch_attr_traced(c, slots, slots, m, line, argc, recv_slot);
        if (UNLIKELY(argc != 1))
            return korb_raise(c, slots, KORB_E_ARGUMENT, line,
                              "wrong number of arguments (given %u, expected 1)", argc);
        KORB_CHECK_FROZEN_AT(c, slots, *recv_slot, line);
        const korb_value v = slots[-(korb_sword_t)argc];
        CHECK(korb_ivar_set(c, slots, KORB_REF_AT(recv_slot), ID2SYM(m->attr_ivar), v));
        return RESULT_OK(slots[-(korb_sword_t)argc]);
      }
      case KORB_METHOD_CFUNC: {
        c->blk_site = 0;                               /* not for the Ruby calls this C method makes */
        if (UNLIKELY(m->params_cnt >= 0 && (uint32_t)m->params_cnt != argc))
            return korb_raise_arity(c, slots, m, mid, line,
                                    "wrong number of arguments (given %u, expected %d)", argc, m->params_cnt);
        const korb_ref recv = KORB_REF_AT(recv_slot);
        const korb_slice args = KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc);
        /* The window is the frame CRuby shows for this C method ("Array#each",
         * "Kernel#respond_to?") — what a block it runs, or a Ruby method it calls
         * back into, links to.  See korb_cframe_enter. */
        korb_value *const cbase = &slots[-(korb_sword_t)argc];
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS))
            return korb_dispatch_cfunc_traced(c, slots, m, mid, line, argc, block, def_env, captured_self, framed);
        const korb_flink_t saved = framed ? korb_cframe_enter(c, cbase, m) : 0;
        RESULT r = m->uses_block ? m->rbfn(c, slots, recv, args, block, def_env, captured_self)
                                 : m->rfn(c, slots, recv, args);
        if (framed) korb_cframe_leave(c, saved);
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
        return r;
      }
      case KORB_METHOD_DM: {   /* define_method: run the (env-pre-closed) Proc body with self = receiver */
        if (UNLIKELY(c->vm->trace_mask & (KORB_TRE_CALL | KORB_TRE_RETURN))) {
            if (c->dm_traced != m && !c->trace_in_hook)
                return korb_dm_traced(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self, framed);
            c->dm_traced = NULL;                     /* its :call fired: this is the body's run */
        }
        const KorbProc *const p = VAL2PROC(m->dm_proc);
        /* a define_method'd method enforces arity like a method regardless of
         * whether the source was a block, lambda or plain proc (CRuby converts
         * proc arity to method arity).  Positional-only; skip when keywords are
         * declared (a trailing kw Hash would skew the count). */
        {
            const RESULT ar = korb_dm_call_check(c, slots, p->iseq, argc, line, block != NULL);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return korb_dm_arity_frame(c, slots, m, ar, line);
        }
        /* A Method#to_proc / Symbol#to_proc body (KORB_BLK_CPROC) has no node_entry:
         * it dispatches a send instead, and needs the PROC (not the receiver) as
         * its "captured self".  korb_block_yield's CPROC branch reads that from
         * captured_self, so route this case directly — passing recv_slot there
         * would dereference the receiver as a Proc.
         * (`define_method(:m, &SomeClass.method(:c))`, as ruby/spec's
         * TimeSpecs::MethodHolder does.) */
        if (UNLIKELY(p->iseq == NULL || p->iseq == KORB_BLK_CPROC)) {   /* iseq==NULL: Symbol/Method#to_proc */
            slots[0] = m->dm_proc;                       /* root the proc; args live below at slots[-argc] */
            return korb_cproc_call_blk(c, slots + 1, slots[0], &slots[-(korb_sword_t)argc], argc, block, def_env, captured_self);
        }
        /* Forward the method's own block into the body's `|&b|` — a
         * define_method'd method takes a block like any other. */
        const struct korb_method *const dm_saved = c->dm_entry;
        c->dm_entry = m;                             /* a `super` in the body resolves through this */
        /* like any method body, this one has its own default definee (a nested
         * `def` uses the block's lexical def-class) — an enclosing
         * instance_eval's must not leak in (cf. korb_invoke_method) */
        /* Park it on the cref stack, never in a C local: the body below runs
         * Ruby, and a moving GC relocates the definee class — restoring a bare
         * korb_value afterwards installs a stale pointer, and the next `def` in the
         * enclosing class_eval/module_exec body lands in freed memory. */
        const bool dm_cref = UNLIKELY(c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL);
        if (dm_cref) { korb_cref_push(c); c->def_definee = KORB_NIL; c->cvar_cref = KORB_NIL; }
        /* the body IS this method's frame as far as a backtrace is concerned:
         * mark the arg window so the block frame links to it (as for a
         * block-taking builtin above) */
        korb_value *const dmbase = &slots[-(korb_sword_t)argc];
        const korb_flink_t dm_link_saved = framed ? korb_cframe_enter(c, dmbase, m) : 0;
        /* the body runs under the refinements of where the block was written
         * (minitest's `it` blocks under a `using` file), not the caller's */
        const bool dm_refine = UNLIKELY(c->vm->refinements_active) && p->refine_set != KORB_NIL &&
                               p->refine_set != c->refinements;
        if (dm_refine) { korb_refine_push(c); c->refinements = p->refine_set; }
        if (UNLIKELY(!p->iseq->head.flags.lambda_lit) && p->iseq->head.kind == &kind_node_entry) {
            p->iseq->head.flags.lambda_lit = 1;      /* a define_method body is a lambda: its `return`s stop here */
            c->vm->lambda_lit_any = true;
        }
        RESULT r = (block == NULL && !dm_refine && korb_dm_simple_p(p->iseq, argc))
                 ? korb_dm_yield_simple(c, slots, p->iseq, p->env, &slots[-(korb_sword_t)argc], argc, recv_slot)
                 : korb_block_yield_full(c, slots, p->iseq, (korb_value *)(uintptr_t)p->env,
                                         &slots[-(korb_sword_t)argc], argc, recv_slot,
                                         block, def_env, captured_self, 2);   /* captured_self = receiver slot; 2 = method-shaped binding */
        if (dm_refine) korb_refine_pop(c);
        if (framed) korb_cframe_leave(c, dm_link_saved);
        if (dm_cref) korb_cref_pop(c);
        c->dm_entry = dm_saved;
        /* A define_method body behaves like a lambda: `return`, `break` and
         * `next` all just leave the method with that value (a bare `break` in a
         * plain block would unwind past it and end the program).  A `return`
         * aimed at a LIVE outer method is not ours, though -- it came from a
         * block the caller handed in and has to keep unwinding (rspec's
         * `RSpec.describe` is define_method'd and its spec returns out of the
         * group block). */
        /* the body's own `break` only: one a block claimed (a block given to this method and forwarded by
         * `super(&block)`) unwinds to the site that wrote it — swallowed here it left break_blk stale, and the
         * next `break` anywhere looked foreign and escaped to the top (sequel's async_thread_pool) */
        if (r.state == KORB_BREAK && c->break_blk == NULL) { r.state = KORB_NORMAL; c->return_target = NULL; }
        else if (r.state == KORB_RETURN) {
            /* ... unless it came from a block or proc of an outer method (handed in by
             * the caller, or as an argument) and is aimed at that method: it keeps
             * unwinding (rspec's `RSpec.describe` is define_method'd, and a spec
             * returns out of the group block it passes). */
            /* ours: written in the body (aimed at its frame or a block inside it, above `slots`) */
            if (c->return_target == NULL || c->return_target >= slots) { r.state = KORB_NORMAL; c->return_target = NULL; }
        }
        else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value))   /* a non-exception RAISE payload (e.g. thread kill) carries no line */
            korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
        return r;
      }
      default: /* KORB_METHOD_ISEQ */
        if (UNLIKELY(m->c_like) && UNLIKELY(c->vm->trace_mask & KORB_TRE_CFUNCS)) {
            if (c->clike_traced != m && !c->trace_in_hook)
                return korb_clike_traced(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self, framed);
            c->clike_traced = NULL;                  /* its :c_call fired: this is the body's run */
        }
        if (UNLIKELY(c->blk_site != 0)) {              /* korb_send_blk_x's call (a class receiver, a send): once, for this callee */
            const uint8_t bs = c->blk_site;
            c->blk_site = 0;
            if (m->blk_unused) {
                korb_unused_block_warn(c, slots, m, mid, line, argc, (bs == 2 || block == NULL || def_env == KORB_BLK_FWD) ? KORB_UB_BLOCKARG : 0u,
                                       bs == 1 && korb_blk_passed(block, def_env, captured_self), &def_class);
                self = *recv_slot;                     /* the warning may GC */
            }
        }
        if (LIKELY(m->is_simple)) {
            /* korb_invoke_simple keeps the caller's refinement set: a refined caller takes korb_invoke_method (m has none) */
            if (LIKELY(c->refinements == KORB_NIL))
                return korb_invoke_simple(c, slots, m, argc, line, mid, self, def_class);
        }
        if (m->simple_blk && argc == (uint32_t)m->params_cnt && LIKELY(c->refinements == KORB_NIL)) {   /* `def m(x) ... yield / block_given?`, with or without a block */
            slots[-(korb_sword_t)argc - 1] = self;
            return korb_invoke_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self));
        }
        if (korb_opt_blk_call_p(m, argc) && LIKELY(c->refinements == KORB_NIL)) {   /* `def m(a, b = 1)`, any block */
            slots[-(korb_sword_t)argc - 1] = self;
            return korb_invoke_opt_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self));
        }
        return korb_invoke_method(c, slots, m, argc, line, mid, self, def_class,
                                  block, def_env, KORB_CSELF_VAL(captured_self));
    }
}

static inline bool korb_blk_passed(const NODE *block, const korb_value *def_env, const korb_value *cself) {
    (void)def_env;
    return block != NULL || (cself != NULL && KORB_PROC_P(*cself));
}

/* CRuby's "the block passed to 'm' ... may be ignored": once per (method, receiver class, call shape), as CRuby's
 * shared call caches give it.  Only the lookup paths reach here, not a filled inline cache. */
__attribute__((noinline, cold)) void
korb_unused_block_warn(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                       uint32_t argc, uint32_t shape, bool passed, korb_value *keep)
{
    struct korb_vm *const vm = c->vm;
    if (m->core || m->hidden) return;
    const uint32_t omid = m->orig_mid ? m->orig_mid : mid;
    const bool name_used = omid < vm->ub_mid_cap && vm->ub_mid_used[omid];   /* duck typing: some `m` uses it (CRuby's relaxed check) */
    if (name_used && !korb_warn_strict_unused_block_p(vm)) return;
    const korb_value self = slots[-(korb_sword_t)argc - 1];
    const korb_value klass = korb_dispatch_class(c, self);
    uint64_t key = (uint64_t)(uintptr_t)m->body * 0xff51afd7ed558ccdull;
    key ^= ((uint64_t)(KORB_CLASS_P(klass) ? VAL2CLASS(klass)->serial : 0u) << 32 | mid) * 0xc4ceb9fe1a85ec53ull;   /* serial: the class moves */
    key ^= ((uint64_t)argc << 2 | shape) * 0x9e3779b97f4a7c15ull;
    if (korb_ub_seen(vm, key)) return;
    if (!passed) return;          /* `m(&blk)` with blk nil: CRuby's cache is filled now, without a warning, for good */
    const korb_value verbose = korb_const_get(vm, korb_intern_lit(vm, "$VERBOSE", 8));
    if (verbose != KORB_TRUE && !(verbose != KORB_NIL && korb_warn_strict_unused_block_p(vm))) return;
    uint32_t dfs = 0, dln = 0, cfs = 0, cln = 0;
    const char *const label = korb_bt_label(c, mid, m);
    const char *const cfile = korb_caller_pos(c, &slots[-(korb_sword_t)argc - 3], &cfs, &cln) ? korb_sym_name(vm, cfs) : korb_bt_cur_file(vm);
    korb_value *const ws = keep ? slots + 1 : slots;   /* keep: the caller's value parked across the warning (it runs Ruby) */
    if (keep) slots[0] = *keep;
    if (korb_srcloc_find(vm, m->body, &dfs, &dln))
        korb_warn_at(c, ws, cfile, line ? line : cln, "the block passed to '%s' defined at %s:%u may be ignored", label, korb_sym_name(vm, dfs), dln);
    else
        korb_warn_at(c, ws, cfile, line ? line : cln, "the block may be ignored because '%s' does not use a block", label);
    if (keep) *keep = slots[0];
}

void korb_ub_mid_used_note(struct korb_vm *const vm, const uint32_t mid) {
    if (mid >= vm->ub_mid_cap) {
        uint32_t ncap = vm->ub_mid_cap ? vm->ub_mid_cap : 256;
        while (ncap <= mid) ncap *= 2;
        uint8_t *const nt = realloc(vm->ub_mid_used, ncap);
        if (!nt) { fprintf(stderr, "koruby: out of memory (unused-block names)\n"); abort(); }
        memset(nt + vm->ub_mid_cap, 0, ncap - vm->ub_mid_cap);
        vm->ub_mid_used = nt; vm->ub_mid_cap = ncap;
    }
    vm->ub_mid_used[mid] = 1;
}

/* ====================================================================================================
 * 6. フレームを作って本体へ（invoke）
 * ==================================================================================================== */

/* A parameter default that did not complete normally: it ran in the method's frame, so a `return` in it
 * (`def clone(opts = nil || (return self))`: sequel) returns from the method and a raise unwinds through it,
 * as the body's own end does. */
static RESULT
korb_param_default_exit(CTX *c, korb_value *base, uint32_t locals_cnt, RESULT r, uint32_t line, uint32_t mid,
                        const struct korb_method *m)
{
    if (r.state == KORB_RETURN) {
        if (c->return_target == NULL || c->return_target == base) { r.state = KORB_NORMAL; c->return_target = NULL; }
    }
    else if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* A method with more than 64 keyword parameters: the keyword-given bits past the first 64 (hi) are a C local of
 * these cold functions (each owns them from the scan to the last default), so the invoke frames stay as small as before. */
static __attribute__((noinline, cold)) RESULT
korb_kw_bind_wide_hash(CTX *const c, korb_value *const slots, korb_value *const base,
                       const struct korb_method *const m, const uint32_t mid, const uint32_t line,
                       const korb_value kwhash)
{
    const struct korb_kw_info *const kw = (const struct korb_kw_info *)m->kw_info;
    const uint32_t locals_cnt = m->locals_cnt;
    uint64_t present = 0;
    for (uint32_t j = 0; j < kw->count; j++) {                  /* pass 1: present keywords (no alloc) */
        const int32_t idx = (kwhash != KORB_NIL) ? korb_hash_find(VAL2HASH(kwhash), ID2SYM(kw->entries[j].mid)) : -1;
        if (idx >= 0) { base[kw->entries[j].slot] = korb_hash_pairs(VAL2HASH(kwhash))[2*idx+1]; if (j < 64) present |= (1ull << j); }
    }
    uint64_t hi[KORB_KW_HI_WORDS];
    korb_kw_hi_from_hash(kw, kwhash, hi);
    for (uint32_t j = 0; j < kw->count; j++) {                  /* missing required */
        if (!(j < 64 ? (present & (1ull << j)) != 0 : KORB_KW_HI_GET(hi, j)) && !kw->entries[j].deflt)
            return korb_raise_missing_kw(c, slots, m, mid, line, kw, present, hi);
    }
    if (kw->kwrest_slot == -1 && kwhash != KORB_NIL)            /* no **rest: every key must be declared */
        CHECK(korb_check_unknown_kw(c, slots, m, mid, line, kwhash, kw));
    korb_kw_static_fill(kw, base, present, hi);
    for (uint32_t j = 0; j < kw->count; j++) {                  /* pass 2: defaults (kwhash is done with) */
        if (j < 64 ? (present & (1ull << j)) != 0 : KORB_KW_HI_GET(hi, j)) continue;
        RESULT dr = korb_eval_param_default(c, kw->entries[j].deflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[kw->entries[j].slot] = dr.value;
    }
    return RESULT_OK(KORB_NIL);
}

/* korb_invoke_kw_simple_body's tail for count > 64: missing / unknown checks, then the positional and keyword defaults. */
static __attribute__((noinline, cold)) RESULT
korb_kw_bind_wide_syms(CTX *const c, korb_value *const slots, korb_value *const base, const uint32_t locals_cnt, const uint32_t pos_argc,
                       const struct korb_method *const m, const uint32_t mid, const uint32_t line,
                       const struct korb_kw_info *const kw, const uint32_t *const kw_syms, const uint32_t kw_argc, const uint64_t present)
{
    uint64_t hi[KORB_KW_HI_WORDS];
    korb_kw_hi_from_syms(kw, kw_syms, kw_argc, hi);
    for (uint32_t j = 0; j < kw->count; j++) {
        if (!(j < 64 ? (present & (1ull << j)) != 0 : KORB_KW_HI_GET(hi, j)) && !kw->entries[j].deflt)
            return korb_raise_missing_kw(c, slots, m, mid, line, kw, present, hi);
    }
    for (uint32_t p = 0; p < kw_argc; p++) {                /* unknown keywords (no **rest here) */
        bool declared = false;
        for (uint32_t j = 0; j < kw->count; j++) if (kw_syms[p] == kw->entries[j].mid) { declared = true; break; }
        if (UNLIKELY(!declared)) return korb_raise_unknown_kw_syms(c, slots, m, mid, line, kw, kw_syms, kw_argc);
    }
    if (pos_argc < (uint32_t)m->params_cnt) korb_kw_static_fill(kw, base, present, hi);
    for (uint32_t pi = pos_argc; pi < (uint32_t)m->params_cnt; pi++) {
        NODE *const dflt = m->opt_defaults[pi - m->req_cnt];
        RESULT dr = korb_eval_param_default(c, dflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[pi] = dr.value;
    }
    korb_kw_static_fill(kw, base, present, hi);
    for (uint32_t j = 0; j < kw->count; j++) {               /* keyword defaults */
        if (j < 64 ? (present & (1ull << j)) != 0 : KORB_KW_HI_GET(hi, j)) continue;
        RESULT dr = korb_eval_param_default(c, kw->entries[j].deflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[kw->entries[j].slot] = dr.value;
    }
    return RESULT_OK(KORB_NIL);
}

static __attribute__((no_stack_protector)) RESULT
korb_invoke_method(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc,
                   uint32_t line, uint32_t mid, korb_value self, korb_value def_class,
                   NODE *block, korb_value *def_env, korb_value captured_self)
{
    struct korb_vm *const vm = c->vm;
    const struct korb_kw_info *const kw = (const struct korb_kw_info *)m->kw_info;
    korb_value *const base = slots - argc;
    /* keyword params but no keywords passed (liquid's find_variable(name) of
     * def find_variable(key, raise_on_not_found: true), 60k per iteration): the hash-free
     * keyword path binds the defaults; the general one below scanned for a kwargs Hash first */
    if (kw != NULL && block == NULL && korb_kw_fast_eligible(m) && !(argc != 0 && korb_kwargs_hash_p(base[argc - 1]))) {
        base[-1] = self;
        return korb_invoke_kw_simple(c, slots, m, argc, NULL, 0, line, mid, self, def_class);
    }
    korb_ep_set(base, 0);
    /* a method with keyword params consumes a trailing Hash arg as kwargs. */
    uint32_t pos_argc = argc;
    korb_value kwhash = KORB_NIL;
    bool fwd_kw = false;   /* `...` took the keywords: they ride at the end of its rest */
    /* Only a Hash the call site wrote as keywords binds to keyword params; a plain
     * trailing Hash argument is positional (Ruby 3).  `**nil` (-3): never. */
    if (UNLIKELY(kw != NULL && kw->kwrest_slot == -3 && argc >= 1 && korb_kwargs_hash_p(base[argc - 1])))
        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "no keywords accepted");
    /* `&nil` — block-less sites take korb_invoke_simple, so only this path can see one. */
    if (UNLIKELY(block != NULL && m->no_block))
        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "no block accepted");
    if (kw && kw->kwrest_slot != -3 && argc >= 1 && korb_kwargs_hash_p(base[argc - 1]))
        { kwhash = base[argc - 1]; pos_argc = argc - 1; }
    else if (argc >= 1 && UNLIKELY(korb_kwargs_hash_p(base[argc - 1]))) {
        /* Not consumed as keywords.  A ruby2_keywords method keeps the fact on the
         * Hash (persistently) so re-splatting it is keywords again; the call-scoped
         * mark ends here either way.  Any other method gets an unmarked COPY of a
         * marked Hash (CRuby), so the caller's stays marked and distinct. */
        korb_kwargs_unmark(base[argc - 1]);               /* the original too, before it is swapped for a copy */
        if (m->ruby2_kw) korb_r2k_set(base[argc - 1]);
        else if (korb_r2k_hash_p(base[argc - 1])) {
            slots[0] = self; slots[1] = captured_self;     /* bare C-locals: park them across the copy's allocs */
            CHECK(korb_r2k_unmarked_copy(c, slots + 2, &base[argc - 1]));
            self = slots[0]; captured_self = slots[1];
        }
        if (m->ruby2_kw & KORB_R2K_FWD) { fwd_kw = true; pos_argc = argc - 1; }   /* `...` accepts keywords (CRuby) */
    }
    const uint32_t min_pos = m->req_cnt + m->post_cnt;   /* posts are required too */
    const uint32_t max_pos = (uint32_t)m->params_cnt + m->post_cnt;   /* req+opt fixed slots + posts */
    if (UNLIKELY(pos_argc < min_pos || (m->rest_slot < 0 && pos_argc > max_pos)))
        return korb_raise_arity_count(c, slots, m, mid, line, kw, pos_argc, min_pos, max_pos);
    const uint32_t locals_cnt = m->locals_cnt;
    char cstack_probe;
    korb_value *const resv = base + locals_cnt + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit)) {
        return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
    }
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    /* *rest: collect surplus positionals BEFORE memset / writing the self+def_class
     * frame-top cells, which would clobber high arg slots when argc is large.
     * A trailing kwhash sits at base[pos_argc] (= base[argc-1]); rest scratch
     * starts at base+argc to skip it, so kwhash stays rooted across these allocs. */
    korb_value rest_arr = KORB_NIL; bool have_rest = false;
    korb_value postbuf[32]; const uint32_t npost = m->post_cnt;
    korb_value *pb = postbuf;
    if (UNLIKELY(npost > 32)) {   /* cold: the posts wait above the frame (no GC between capture and write-back) */
        pb = base + (locals_cnt > argc ? locals_cnt : argc) + KORB_FRAME_SLACK;
        if (pb + npost > c->slots_limit) return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
        if (pb + npost > c->slots_high_water) c->slots_high_water = pb + npost;
    }
    const uint32_t avail = pos_argc - npost;           /* positionals available for front + rest */
    if (m->rest_slot >= 0) {
        /* posts (last npost positionals) split off the tail; rest takes the middle. */
        uint32_t surplus = (avail > (uint32_t)m->params_cnt) ? avail - (uint32_t)m->params_cnt : 0;
        korb_value *cur = base + argc;                       /* scratch above all staged args (incl. kwhash) */
        /* `self` (and the block's captured_self) are bare C-locals not yet stored
         * in the frame; the rest-array allocs below GC under STRESS and would
         * leave them stale.  Park them at the foot of the rest scratch (scanned,
         * since the allocs publish a higher cursor) and re-read afterwards. */
        const bool park_block = (block != NULL && m->uses_block);
        cur[0] = self;
        if (park_block) cur[1] = captured_self;
        korb_value *const rcur = cur + (park_block ? 2 : 1);
        rcur[0] = UNWRAP(korb_ary_new(c, rcur, surplus ? surplus : 4));
        korb_ref arr = KORB_REF_AT(&rcur[0]);
        for (uint32_t i = 0; i < surplus; i++)
            CHECK(korb_ary_push_val(c, rcur + 1, arr, base[(uint32_t)m->params_cnt + i]));
        if (fwd_kw) CHECK(korb_ary_push_val(c, rcur + 1, arr, base[pos_argc]));
        rest_arr = KORB_REF_GET(arr); have_rest = true;   /* C-local; no alloc until stored below */
        self = cur[0];                                  /* re-read: rest allocs may have moved it */
        if (park_block) captured_self = cur[1];
        for (uint32_t i = 0; i < npost; i++) pb[i] = base[avail + i];   /* capture posts (no alloc until written) */
        if (kw && kwhash != KORB_NIL) kwhash = base[pos_argc];   /* re-read GC-updated kwhash (rest allocs moved it) */
        for (uint32_t i = (uint32_t)m->params_cnt; i < pos_argc; i++) base[i] = 0;   /* clear surplus + post-source slots */
    } else if (npost > 0) {
        /* no rest: posts are the last npost args (required-after-optional). No alloc
         * here, so capture directly; the front (req+opt) keeps base[0..avail). */
        for (uint32_t i = 0; i < npost; i++) pb[i] = base[avail + i];
    }
    if (locals_cnt > pos_argc) memset(base + pos_argc, 0, (locals_cnt - pos_argc) * sizeof(korb_value));
    if (have_rest) base[m->rest_slot] = rest_arr;        /* after memset (rest_slot may be >= pos_argc when no surplus) */
    /* posts follow the rest slot, or the optionals (locals[params_cnt..]) when no rest. */
    const int32_t post_base = (m->rest_slot >= 0) ? m->rest_slot + 1 : m->params_cnt;
    for (uint32_t i = 0; i < npost; i++) base[post_base + i] = pb[i];
    base[-1] = self;                                     /* self at base[-1] (bottom header); needed for Klass.new where base[-1]=class != obj */
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));   /* identity (tagged -> GC skips); super reads owner, __method__ reads mid */
    (void)def_class;
    if (block != NULL && m->uses_block) {
        base[locals_cnt - 3] = (korb_value)((uintptr_t)block | 1u);
        base[locals_cnt - 2] = (korb_value)(uintptr_t)def_env;   /* raw PREV (odd slots / clean KorbEnv) */
        base[locals_cnt - 1] = captured_self;
    }
    if (kw && kw->kwrest_slot >= 0) base[kw->kwrest_slot] = kwhash;   /* root kwhash across the GC below (kwrest slot is never a positional/keyword slot) */
    /* No **kwrest: there is no frame slot free for the Hash (every local either
     * is a parameter the defaults below may fill, or is nil-visible to them), so
     * park it on the context.  Saved/restored, so a default that calls another
     * keyword method nests. */
    /* The OUTER park cannot ride in a C local across the defaults below: they
     * run Ruby, and a moving collection would leave the restore writing a stale
     * Hash back (same rule as the cref pair -- hence the shared stack). */
    /* Snapshot what the rest of this invocation reads out of the entry.  A
     * default expression may redefine this very method, and korb_class_def_method
     * reuses the entry in place — the call in flight must still finish as the OLD
     * definition (CRuby).  These are all malloc'd AST/table pointers, never GC
     * objects, so holding them in C locals is safe.  (`kw` and `locals_cnt` are
     * already snapshotted above; m->refine_set is read late on purpose — it IS a
     * korb_value and must not be held across the defaults' GC points.) */
    NODE *const body = m->body;
    struct Node **const opt_defaults = m->opt_defaults;
    const uint32_t opt_req_cnt = m->req_cnt, opt_params_cnt = (uint32_t)m->params_cnt;
    /* only an optional's default runs Ruby (and can GC) before the keywords are read */
    const bool kw_parked = kw != NULL && kw->kwrest_slot < 0 && kwhash != KORB_NIL && avail < opt_params_cnt;
    if (UNLIKELY(kw_parked)) { korb_cref_push(c); c->kwargs_park = kwhash; }
    /* fill missing optional params by evaluating their defaults in method scope
     * (cursor = body cursor; defaults may reference earlier params + self). */
    RESULT opt_err = RESULT_OK(KORB_NIL);
    if (kw != NULL && avail < opt_params_cnt) korb_kw_static_fill(kw, base, 0, NULL);   /* the given ones overwrite these below */
    for (uint32_t pi = avail; pi < opt_params_cnt; pi++) {   /* optionals past the provided front get defaults */
        NODE *const dflt = opt_defaults[pi - opt_req_cnt];
        RESULT dr = korb_eval_param_default(c, dflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) { opt_err = dr; break; }
        base[pi] = dr.value;              /* below cursor → rooted for later defaults/body */
    }
    /* unpark before any exit, so a raising default cannot leave an outer
     * invocation's parked Hash overwritten */
    if (UNLIKELY(kw_parked)) { kwhash = c->kwargs_park; korb_cref_pop(c); }
    if (UNLIKELY(opt_err.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, opt_err, line, mid, m);
    if (kw) {
        if (kw->kwrest_slot >= 0) kwhash = base[kw->kwrest_slot];   /* re-read (GC during opt-fill) */
        if (kwhash != KORB_NIL) korb_kwargs_unmark(kwhash);         /* consumed: the call-scoped mark ends here */
        if (UNLIKELY(kw->count > 64)) {                             /* the hi bits live in the cold function's frame, not this one */
            CHECK(korb_kw_bind_wide_hash(c, slots, base, m, mid, line, kwhash));
        } else {
        uint64_t present = 0;
        for (uint32_t j = 0; j < kw->count; j++) {                  /* pass 1: present keywords (no alloc) */
            int32_t idx = (kwhash != KORB_NIL) ? korb_hash_find(VAL2HASH(kwhash), ID2SYM(kw->entries[j].mid)) : -1;
            if (idx >= 0) { base[kw->entries[j].slot] = korb_hash_pairs(VAL2HASH(kwhash))[2*idx+1]; present |= (1ull << j); }
        }
        /* CRuby settles the argument ERRORS before running any default: a missing
         * required keyword wins over an unknown one, and neither lets a default's
         * side effect happen first.  Doing the scans here also keeps `kwhash` off
         * the far side of the dispatches below, where it would go stale. */
        for (uint32_t j = 0; j < kw->count; j++) {                  /* missing required */
            if (!(present & (1ull << j)) && !kw->entries[j].deflt)
                return korb_raise_missing_kw_lo(c, slots, m, mid, line, kw, present);
        }
        if (kw->kwrest_slot == -1 && kwhash != KORB_NIL &&          /* no **rest: every key must be declared */
            (uint32_t)__builtin_popcountll(present) != VAL2HASH(kwhash)->len)   /* all found: none unknown */
            CHECK(korb_check_unknown_kw(c, slots, m, mid, line, kwhash, kw));
        korb_kw_static_fill(kw, base, present, NULL);
        for (uint32_t j = 0; j < kw->count; j++) {                  /* pass 2: defaults (kwhash is done with) */
            if (present & (1ull << j)) continue;
            RESULT dr = korb_eval_param_default(c, kw->entries[j].deflt, base + locals_cnt);
            if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
            base[kw->entries[j].slot] = dr.value;
        }
        }
        if (kw->kwrest_slot >= 0) {                                 /* collect undeclared keys into **rest */
            korb_value *cur = base + locals_cnt;
            cur[0] = UNWRAP(korb_hash_new(c, cur, 4));              /* new kwrest hash at cur[0] */
            korb_ref kr = KORB_REF_AT(&cur[0]);
            korb_value kh = base[kw->kwrest_slot];
            const bool kh_special = kh != KORB_NIL && UNLIKELY(korb_hash_special_p(kh));   /* its identity / class / default carry over */
            if (UNLIKELY(kh_special) && (VAL2HASH(kh)->head.flags & KORB_FL_CMP_BY_ID)) ((AroObjectHeader *)(uintptr_t)cur[0])->flags |= KORB_FL_CMP_BY_ID;
            if (kh != KORB_NIL) {
                uint32_t hn = VAL2HASH(kh)->len;
                for (uint32_t i = 0; i < hn; i++) {
                    korb_value key = korb_hash_pairs(VAL2HASH(base[kw->kwrest_slot]))[2*i];
                    bool declared = false;
                    for (uint32_t j = 0; j < kw->count; j++) if (key == ID2SYM(kw->entries[j].mid)) { declared = true; break; }
                    if (declared) continue;
                    cur[1] = key;
                    korb_value val = korb_hash_pairs(VAL2HASH(base[kw->kwrest_slot]))[2*i+1];
                    CHECK(korb_hash_set(c, cur + 2, kr, KORB_REF_AT(&cur[1]), val));
                }
            }
            if (UNLIKELY(kh_special)) CHECK(korb_kwrest_inherit(c, cur + 2, &cur[0], base[kw->kwrest_slot]));
            base[kw->kwrest_slot] = KORB_REF_GET(kr);
        }
    }
    /* a method body has its own default definee (its class), so an enclosing
     * instance_eval's must not leak into it */
    const bool cref_scope = UNLIKELY(c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL);
    /* refinements are lexical: the callee sees the set active where it was
     * DEFINED, never the caller's (docs/refinements.md). */
    const bool refine_on = UNLIKELY(vm->refinements_active);
    const bool refine_scope = refine_on && c->refinements != m->refine_set;   /* same set: nothing to swap */
    if (cref_scope) {
        if (UNLIKELY(block != NULL && block != KORB_BLK_CPROC && block->head.kind == &kind_node_entry && block->head.flags.has_def) &&
            c->def_definee != KORB_NIL)
            CHECK(korb_note_blk_definee(c, base + locals_cnt, block));   /* a `def` in it keeps the eval's definee */
        korb_cref_push(c); c->def_definee = KORB_NIL; c->cvar_cref = KORB_NIL;
    }
    if (refine_scope) {
        korb_refine_push(c); c->refinements = m->refine_set;
        /* its yields run under the block's own (lexical) set: off the fast path */
        if (block != NULL && block != KORB_BLK_CPROC && block->head.kind == &kind_node_entry) korb_refine_cross_mark(vm, block);
    }
    const bool bref_scope = UNLIKELY(m->uses_backref != 0);   /* $~ is per method frame */
    if (bref_scope) { korb_value *const bcell = korb_re_tilde_cell(c); korb_bref_push(c, *bcell, base, (m->uses_backref & 2u) != 0); *bcell = KORB_NIL; }
    RESULT r = (*body->head.dispatcher)(c, body, base + locals_cnt);
    if (bref_scope) *korb_re_tilde_cell(c) = korb_bref_pop(c);
    if (cref_scope) korb_cref_pop(c);
    if (refine_scope) korb_refine_pop(c);
    else if (UNLIKELY(c->refinements != (refine_on ? m->refine_set : KORB_NIL)))   /* the body ran `using` */
        c->refinements = refine_on ? m->refine_set : KORB_NIL;
    if (r.state == KORB_RETURN) {
        /* Consume only a return targeted at this method (NULL = nearest-method,
         * the common case) — a block's `return` aimed at an outer method passes
         * through unchanged. */
        if (c->return_target == NULL || c->return_target == base) {
            r.state = KORB_NORMAL;
            c->return_target = NULL;
        }
    }
    else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* korb_invoke_simple for a fixed-arity method that takes the block (`def m(x) = yield(x)`): the
 * block trio goes into the frame's top three cells as korb_invoke_method lays them.  The general
 * invoke was 28% of a block call (call_block: 5.4x YJIT).  Anything korb_invoke_method does beyond
 * that (an instance_eval'd definee, $~, a keywords-marked last argument) goes its way. */
static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_blk(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc, uint32_t line, uint32_t mid,
                NODE *block, korb_value *def_env, korb_value captured_self)
{
    korb_value *const base = slots - argc;
    if (UNLIKELY(c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL || m->uses_backref ||
                 (argc != 0 && korb_kwargs_hash_p(base[argc - 1]))))
        return korb_invoke_method(c, slots, m, argc, line, mid, base[-1], KORB_NIL, block, def_env, captured_self);
    korb_ep_set(base, 0);
    const uint32_t locals_cnt = m->locals_cnt;
    char cstack_probe;
    korb_value *const resv = base + locals_cnt + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit))
        return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    for (uint32_t i = argc; i < locals_cnt - 3; i++) base[i] = 0;
    if (block != NULL) {
        base[locals_cnt - 3] = (korb_value)((uintptr_t)block | 1u);
        base[locals_cnt - 2] = (korb_value)(uintptr_t)def_env;
        base[locals_cnt - 1] = captured_self;
    } else {   /* called without a block (`block_given?` false): the cells stay 0, as korb_invoke_method leaves them */
        base[locals_cnt - 3] = 0; base[locals_cnt - 2] = 0; base[locals_cnt - 1] = 0;
    }
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
    NODE *const body = m->body;
    RESULT r = (*body->head.dispatcher)(c, body, base + locals_cnt);
    if (r.state == KORB_RETURN) {
        if (c->return_target == NULL || c->return_target == base) { r.state = KORB_NORMAL; c->return_target = NULL; }
    }
    else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

static inline bool korb_opt_call_p(const struct korb_method *m, uint32_t argc) {   /* korb_invoke_opt keeps the caller's refinement set */
    return m->kind == KORB_METHOD_ISEQ && m->refine_set == KORB_NIL && m->opt_defaults != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt &&
           m->kw_info == NULL && m->rest_slot < 0 && m->post_cnt == 0 && !m->uses_block && !m->no_block;
}

/* korb_opt_call_p, the block allowed (korb_invoke_opt_blk lays it) */
static inline bool korb_opt_blk_call_p(const struct korb_method *m, uint32_t argc) {
    return m->kind == KORB_METHOD_ISEQ && m->refine_set == KORB_NIL && m->opt_defaults != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt &&
           m->kw_info == NULL && m->rest_slot < 0 && m->post_cnt == 0 && !m->no_block;
}

/* korb_invoke_simple for a method with optional parameters (no keywords / rest / post / block)
 * called without all of them: the missing defaults are evaluated in the method's scope, the
 * rest as korb_invoke_simple.  korb_invoke_method's generality (and the 4 calls in front of it)
 * cost 6x YJIT's argc-specific entry (yjit_survey.md §3).  The caller checked the shape and
 * req_cnt <= argc < params_cnt; an instance_eval'd definee goes the general way. */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_invoke_opt(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc, uint32_t line, uint32_t mid)
{
    return korb_invoke_opt_blk(c, slots, m, argc, line, mid, NULL, NULL, KORB_NIL);
}

/* korb_invoke_opt for a method that also takes the block (`def m(a, b = 1) = yield(...)`), with or without one */
static RESULT
korb_invoke_opt_blk(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc, uint32_t line, uint32_t mid,
                    NODE *block, korb_value *def_env, korb_value captured_self)
{
    if (UNLIKELY(c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL || m->uses_backref))
        return korb_invoke_method(c, slots, m, argc, line, mid, slots[-(korb_sword_t)argc - 1], KORB_NIL, block, def_env, captured_self);
    korb_value *const base = slots - argc;
    if (argc != 0 && UNLIKELY(korb_kwargs_hash_p(base[argc - 1]))) {   /* fixed positional: the call-site kwargs mark stops here */
        slots[0] = captured_self;                          /* the copy allocates: park the C-local */
        korb_kwargs_unmark_pos_cold(c, slots + 1, &base[argc - 1]);
        captured_self = slots[0];
    }
    korb_ep_set(base, 0);
    const uint32_t locals_cnt = m->locals_cnt;
    char cstack_probe;
    korb_value *const resv = base + locals_cnt + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit))
        return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    for (uint32_t i = argc; i < locals_cnt; i++) base[i] = 0;
    if (block != NULL && m->uses_block) {   /* before the defaults: one may yield or ask block_given? */
        base[locals_cnt - 3] = (korb_value)((uintptr_t)block | 1u);
        base[locals_cnt - 2] = (korb_value)(uintptr_t)def_env;
        base[locals_cnt - 1] = captured_self;
    }
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
    NODE *const body = m->body;
    struct Node **const dflts = m->opt_defaults;
    const uint32_t req = m->req_cnt, np = (uint32_t)m->params_cnt;
    for (uint32_t pi = argc; pi < np; pi++) {      /* defaults may read earlier params and self */
        const RESULT dr = korb_eval_param_default(c, dflts[pi - req], base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[pi] = dr.value;
    }
    RESULT r = (*body->head.dispatcher)(c, body, base + locals_cnt);
    if (r.state == KORB_RETURN) {
        if (c->return_target == NULL || c->return_target == base) { r.state = KORB_NORMAL; c->return_target = NULL; }
    }
    else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* True if `m` can take the hash-free keyword fast path: an ISEQ with keyword
 * params but no **kwrest / *rest / post params (the box(x:,y:,z:) shape). */
static inline bool korb_kw_fast_eligible(const struct korb_method *m) {
    const struct korb_kw_info *kw = (const struct korb_kw_info *)m->kw_info;
    return m->kind == KORB_METHOD_ISEQ && kw != NULL && kw->kwrest_slot == -1 &&
           m->rest_slot < 0 && m->post_cnt == 0;   /* -2 = anonymous ** (accept-all) → use the hash path so extras are discarded, not rejected */
}

/* The cref / refinement scoping korb_invoke does, around the keyword fast path
 * (a refined call inside a kwargs method called from a file without `using`). */
static RESULT
korb_invoke_kw_simple(CTX *c, korb_value *slots, struct korb_method *m, uint32_t pos_argc,
                      const uint32_t *kw_syms, uint32_t kw_argc, uint32_t line, uint32_t mid,
                      korb_value self, korb_value def_class)
{
    const bool cref_scope = UNLIKELY(c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL);
    const bool refine_on = UNLIKELY(c->vm->refinements_active);
    const bool refine_scope = refine_on && c->refinements != m->refine_set;
    if (LIKELY(!cref_scope && !refine_on))
        return korb_invoke_kw_simple_body(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, self, def_class);
    if (cref_scope) { korb_cref_push(c); c->def_definee = KORB_NIL; c->cvar_cref = KORB_NIL; }
    if (refine_scope) { korb_refine_push(c); c->refinements = m->refine_set; }
    const RESULT r = korb_invoke_kw_simple_body(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, self, def_class);
    if (cref_scope) korb_cref_pop(c);
    if (refine_scope) korb_refine_pop(c);
    else if (UNLIKELY(c->refinements != (refine_on ? m->refine_set : KORB_NIL)))   /* the body ran `using` */
        c->refinements = refine_on ? m->refine_set : KORB_NIL;
    return r;
}

/* Hash-free keyword invoke (eligibility checked by korb_kw_fast_eligible).
 * Positionals at base[0..pos_argc); keyword VALUES at base[pos_argc..+kw_argc)
 * with names kw_syms[].  Binds keywords straight to their param slots — no
 * kwargs Hash is built.  GC discipline: the present keyword values are copied
 * into their (rooted) frame slots BEFORE any default expression runs, so the
 * stack-captured kwbuf is dead before the first GC. */
static __attribute__((no_stack_protector)) RESULT
korb_invoke_kw_simple_body(CTX *c, korb_value *slots, struct korb_method *m, uint32_t pos_argc,
                           const uint32_t *kw_syms, uint32_t kw_argc, uint32_t line, uint32_t mid,
                           korb_value self, korb_value def_class)
{
    const struct korb_kw_info *const kw = (const struct korb_kw_info *)m->kw_info;
    NODE *const body = m->body;                              /* a default may redefine the method: this call keeps its body */
    const bool bref_scope = UNLIKELY(m->uses_backref != 0);   /* $~ is per method frame */
    korb_value *const base = slots - (pos_argc + kw_argc);
    (void)def_class;
    if (UNLIKELY(pos_argc < m->req_cnt || pos_argc > (uint32_t)m->params_cnt))
        return korb_raise_arity_count(c, slots, m, mid, line, kw, pos_argc, m->req_cnt, (uint32_t)m->params_cnt);
    const uint32_t locals_cnt = m->locals_cnt;
    char cstack_probe;
    korb_value *const resv = base + locals_cnt + KORB_FRAME_SLACK;
    if (UNLIKELY(resv > c->slots_limit || &cstack_probe < c->cstack_limit))
        return korb_raise(c, slots, KORB_E_SYSSTACK, line, "stack level too deep");
    if (UNLIKELY(resv > c->slots_high_water)) c->slots_high_water = resv;
    korb_value kwbuf[64];
    if (UNLIKELY(kw_argc > 64)) return korb_raise(c, slots, KORB_E_NOTIMPL, line, "too many keyword arguments");
    for (uint32_t p = 0; p < kw_argc; p++) kwbuf[p] = base[pos_argc + p];   /* capture before memset */
    if (locals_cnt > pos_argc) memset(base + pos_argc, 0, (locals_cnt - pos_argc) * sizeof(korb_value));
    korb_ep_set(base, 0);
    korb_id_set(base, (korb_value)((uintptr_t)m | KORB_FID_METHOD));   /* frame identity */
    (void)self;                                          /* self already at base[-1] (staged receiver, bottom header) */
    /* fast path: all keywords supplied in declared order (the common call shape,
     * e.g. box(x:,y:,z:) on def box(x:,y:,z:)) — direct positional bind, no scan,
     * no missing/unknown checks (every param present, every arg consumed). */
    if (LIKELY(kw_argc == kw->count)) {
        bool ordered = true;
        for (uint32_t j = 0; j < kw_argc; j++) if (kw_syms[j] != kw->entries[j].mid) { ordered = false; break; }
        if (LIKELY(ordered)) {
            for (uint32_t j = 0; j < kw_argc; j++) base[kw->entries[j].slot] = kwbuf[j];
            for (uint32_t pi = pos_argc; pi < (uint32_t)m->params_cnt; pi++) {   /* optional positional defaults */
                NODE *const dflt = m->opt_defaults[pi - m->req_cnt];
                RESULT dr = korb_eval_param_default(c, dflt, base + locals_cnt);
                if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
                base[pi] = dr.value;
            }
            goto run_body;
        }
    }
    /* the keywords given are the declared ones in declared order with gaps, each gap has a default (`k(a: x)` of
     * `def k(a:, b: 1)`): one merge pass binds them, the defaults after (no scans, no missing / unknown checks) */
    if (kw_argc < kw->count && kw->count <= 64) {
        uint32_t p = 0; uint64_t gaps = 0; bool ok = true;
        for (uint32_t j = 0; j < kw->count; j++) {
            if (p < kw_argc && kw_syms[p] == kw->entries[j].mid) base[kw->entries[j].slot] = kwbuf[p++];
            else if (kw->entries[j].deflt != NULL) gaps |= 1ull << j;
            else { ok = false; break; }
        }
        if (LIKELY(ok && p == kw_argc)) {
            if (pos_argc < (uint32_t)m->params_cnt) korb_kw_static_fill(kw, base, ~gaps, NULL);
            for (uint32_t pi = pos_argc; pi < (uint32_t)m->params_cnt; pi++) {   /* optional positional defaults */
                const RESULT dr = korb_eval_param_default(c, m->opt_defaults[pi - m->req_cnt], base + locals_cnt);
                if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
                base[pi] = dr.value;
            }
            korb_kw_static_fill(kw, base, ~gaps, NULL);
            for (uint32_t j = 0; j < kw->count; j++) {
                if (!(gaps & (1ull << j))) continue;
                const RESULT dr = korb_eval_param_default(c, kw->entries[j].deflt, base + locals_cnt);
                if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
                base[kw->entries[j].slot] = dr.value;
            }
            goto run_body;
        }
        /* not that shape: the slots it wrote are rebound below (pure copies) or the call raises */
    }
    /* bind present keywords now (pure copies, no GC) → kwbuf dead afterwards */
    uint64_t present = 0;
    if (kw_argc == kw->pc_n && kw_argc != 0) {   /* EXPERIMENT KWPERM: the shape checked last time: bind by its map, no scans */
        uint32_t p = 0;
        while (p < kw_argc && kw_syms[p] == kw->pc_sym[p]) p++;
        if (LIKELY(p == kw_argc)) {
            for (p = 0; p < kw_argc; p++) base[kw->entries[kw->pc_j[p]].slot] = kwbuf[p];
            present = kw->pc_present;
            goto kw_bound;
        }
    }
    for (uint32_t j = 0; j < kw->count; j++) {
        for (uint32_t p = 0; p < kw_argc; p++)
            if (kw_syms[p] == kw->entries[j].mid) { base[kw->entries[j].slot] = kwbuf[p]; if (j < 64) present |= (1ull << j); break; }
    }
    /* CRuby settles the argument ERRORS before any default runs, and a missing
     * required keyword wins over an unknown one. */
    if (UNLIKELY(kw->count > 64)) {                         /* the hi bits live in the cold function's frame, not this one */
        CHECK(korb_kw_bind_wide_syms(c, slots, base, locals_cnt, pos_argc, m, mid, line, kw, kw_syms, kw_argc, present));
        goto run_body;
    }
    for (uint32_t j = 0; j < kw->count; j++) {
        if (!(present & (1ull << j)) && !kw->entries[j].deflt)
            return korb_raise_missing_kw_lo(c, slots, m, mid, line, kw, present);
    }
    for (uint32_t p = 0; p < kw_argc; p++) {                /* unknown keywords (no **rest here) */
        bool declared = false;
        for (uint32_t j = 0; j < kw->count; j++) if (kw_syms[p] == kw->entries[j].mid) { declared = true; break; }
        if (UNLIKELY(!declared)) return korb_raise_unknown_kw_syms(c, slots, m, mid, line, kw, kw_syms, kw_argc);
    }
    /* EXPERIMENT KWPERM: remember this shape (every name declared once, nothing missing) */
    if (kw_argc != 0 && kw_argc <= KORB_KWPERM_MAX && kw->count <= 64 && (uint32_t)__builtin_popcountll(present) == kw_argc) {
        struct korb_kw_info *const kwc = (struct korb_kw_info *)(uintptr_t)kw;   /* a cache in the immortal table, as mixed_defaults */
        kwc->pc_n = 0;
        for (uint32_t p = 0; p < kw_argc; p++) {
            kwc->pc_sym[p] = kw_syms[p];
            for (uint32_t j = 0; j < kw->count; j++) if (kw_syms[p] == kw->entries[j].mid) { kwc->pc_j[p] = (uint8_t)j; break; }
        }
        kwc->pc_present = present;
        kwc->pc_n = (uint8_t)kw_argc;
    }
  kw_bound:
    /* optional positional defaults (after the provided positionals) */
    if (pos_argc < (uint32_t)m->params_cnt) korb_kw_static_fill(kw, base, present, NULL);
    for (uint32_t pi = pos_argc; pi < (uint32_t)m->params_cnt; pi++) {
        NODE *const dflt = m->opt_defaults[pi - m->req_cnt];
        RESULT dr = korb_eval_param_default(c, dflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[pi] = dr.value;
    }
    korb_kw_static_fill(kw, base, present, NULL);
    for (uint32_t j = 0; j < kw->count; j++) {               /* keyword defaults */
        if (present & (1ull << j)) continue;
        RESULT dr = korb_eval_param_default(c, kw->entries[j].deflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[kw->entries[j].slot] = dr.value;
    }
  run_body:;
    if (bref_scope) { korb_value *const bcell = korb_re_tilde_cell(c); korb_bref_push(c, *bcell, base, (m->uses_backref & 2u) != 0); *bcell = KORB_NIL; }
    RESULT r = (*body->head.dispatcher)(c, body, base + locals_cnt);
    if (bref_scope) *korb_re_tilde_cell(c) = korb_bref_pop(c);
    if (r.state == KORB_RETURN) { if (c->return_target == NULL || c->return_target == base) { r.state = KORB_NORMAL; c->return_target = NULL; } }
    else if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (UNLIKELY(korb_frame_escaped(base))) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* Build a kwargs Hash from stacked (kw_syms[p], base[pos_argc+p]) pairs at
 * base[pos_argc], then dispatch m via korb_invoke_method as a trailing-hash
 * call — the fallback for callees the fast path can't take (**rest / no kw
 * params / rest+kw).  base is slots-(pos_argc+kw_argc). */
static RESULT
korb_invoke_kw_viahash(CTX *c, korb_value *slots, struct korb_method *m, uint32_t pos_argc,
                       const uint32_t *kw_syms, uint32_t kw_argc, uint32_t line, uint32_t mid,
                       korb_value self, korb_value def_class)
{
    korb_value *const base = slots - (pos_argc + kw_argc);
    korb_value *const cur = slots;                              /* scratch above the staged args */
    /* park: building the kwargs Hash below allocates (so it can move both), and
     * `self` / `def_class` are bare C locals the GC does not scan. */
    cur[0] = self;
    cur[1] = def_class;
    cur[2] = UNWRAP(korb_hash_new(c, cur + 2, kw_argc));
    korb_ref h = KORB_REF_AT(&cur[2]);
    for (uint32_t p = 0; p < kw_argc; p++) {
        cur[3] = ID2SYM(kw_syms[p]);
        cur[4] = base[pos_argc + p];                      /* re-read each iter (hash_set may GC) */
        CHECK(korb_hash_set(c, cur + 5, h, KORB_REF_AT(&cur[3]), cur[4]));
    }
    base[pos_argc] = KORB_REF_GET(h);                    /* trailing hash replaces the kw region head */
    ((AroObjectHeader *)(uintptr_t)base[pos_argc])->flags |= KORB_FL_KWARGS;   /* written as keywords */
    const korb_value rself = cur[0], rdef = cur[1];            /* read back before the frame overlaps cur */
    return korb_invoke_method(c, base + pos_argc + 1, m, pos_argc + 1, line, mid, rself, rdef, NULL, NULL, KORB_NIL);
}

/* A define_method'd method enforces arity like a method whatever the source was
 * (CRuby converts proc arity to method arity); `|&nil|` refuses a block.
 * Positional-only: skip when keywords are declared (a trailing kw Hash skews the
 * count).  Shared by the ordinary dispatch and by `super` into such a body. */
static RESULT
korb_dm_call_check(CTX *const c, korb_value *const slots, const NODE *const iseq,
                   const uint32_t argc, const uint32_t line, const bool has_block)
{
    if (iseq == NULL || iseq == KORB_BLK_CPROC || iseq->head.kind != &kind_node_entry) return RESULT_OK(KORB_NIL);
    if (UNLIKELY(has_block) && korb_pi_no_block(iseq->u.node_entry.param_info))
        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "no block accepted");
    /* with keywords the keyword Hash (marked at the call site) is not a positional */
    const uint32_t npos = (iseq->u.node_entry.kw_info != NULL && argc >= 1 && korb_kwargs_hash_p(slots[-1])) ? argc - 1 : argc;
    const uint32_t pc = iseq->u.node_entry.params_cnt;
    const bool has_rest = iseq->u.node_entry.rest_slot >= 0 || iseq->u.node_entry.rest_slot == -2;   /* -2: anonymous `*` */
    const bool variable = (iseq->u.node_entry.opt_defaults != NULL) || has_rest;
    const uint32_t req = variable ? iseq->u.node_entry.req_cnt + iseq->u.node_entry.post_cnt : pc;   /* posts are required too */
    if (UNLIKELY(npos < req || (!has_rest && npos > pc))) {
        char exp[32];
        korb_format_expected_arity(exp, sizeof exp, has_rest, req, pc);
        char *const rk = korb_req_kw_suffix(c->vm, (const struct korb_kw_info *)iseq->u.node_entry.kw_info);
        const RESULT r = korb_raise(c, slots, KORB_E_ARGUMENT, line,
                                   "wrong number of arguments (given %u, expected %s%s)", npos, exp, rk ? rk : "");
        free(rk);
        return r;
    }
    return RESULT_OK(KORB_NIL);
}

/* Out of line so their message buffers are not in the frame of every call that
 * binds arguments (that frame is on the C stack once per Ruby-level call). */
static __attribute__((noinline, cold)) RESULT
korb_raise_arity_count(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                       const struct korb_kw_info *kw, uint32_t pos_argc, uint32_t min_pos, uint32_t max_pos)
{
    char exp[32];
    korb_format_expected_arity(exp, sizeof exp, m->rest_slot >= 0, min_pos, max_pos);
    char *const rk = korb_req_kw_suffix(c->vm, kw);
    const RESULT r = korb_raise_arity(c, slots, m, mid, line,
                                     "wrong number of arguments (given %u, expected %s%s)", pos_argc, exp, rk ? rk : "");
    free(rk);
    return r;
}


static __attribute__((noinline)) RESULT
korb_check_unknown_kw(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                      korb_value kwhash, const struct korb_kw_info *kw)
{
    const KorbHash *const kh = VAL2HASH(kwhash);
    for (uint32_t i = 0; i < kh->len; i++) {
        const korb_value key = korb_hash_pairs(kh)[2 * i];
        bool declared = false;
        for (uint32_t j = 0; j < kw->count; j++) if (key == ID2SYM(kw->entries[j].mid)) { declared = true; break; }
        if (UNLIKELY(!declared))
            return korb_raise_unknown_kw_hash(c, slots, m, mid, line, kh, kw, i);
    }
    return RESULT_OK(KORB_NIL);
}

/* CRuby names every undeclared keyword at once */
static __attribute__((noinline, cold)) RESULT
korb_raise_unknown_kw_syms(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                           const struct korb_kw_info *kw, const uint32_t *kw_syms, uint32_t kw_argc)
{
    char *list = NULL;
    size_t len = 0;
    FILE *const stream = open_memstream(&list, &len);
    if (!stream) abort();
    uint32_t ukn = 0;
    for (uint32_t p = 0; p < kw_argc; p++) {
        bool declared = false;
        for (uint32_t j = 0; j < kw->count; j++) if (kw_syms[p] == kw->entries[j].mid) { declared = true; break; }
        if (declared) continue;
        if (ukn++) fputs(", ", stream);
        korb_fprint_inspect(c, stream, ID2SYM(kw_syms[p]));
    }
    if (fclose(stream) != 0) abort();
    return korb_raise_kw_list(c, slots, m, mid, line, "unknown", ukn, list);
}

/* ====================================================================================================
 * 7. 戻りの冷たい尾（例外・RETURN・逃げたフレーム）
 * ==================================================================================================== */

/* Cold tail of korb_invoke_simple / _ic: a non-NORMAL return, or a frame whose
 * env escaped.  Out of line so the hot path is one state test and `line` / `mid`
 * need not survive the dispatch call in callee-saved registers. */
RESULT
korb_invoke_ret_cold(CTX *c, korb_value *base, uint32_t locals_cnt, RESULT r, uint32_t line, uint32_t mid)
{
    if (r.state == KORB_RETURN) {
        if (c->return_target == NULL || c->return_target == base) {
            r.state = KORB_NORMAL;
            c->return_target = NULL;
        }
    }
    else if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) {
        /* the frame we are leaving still holds its identity */
        const korb_value ec = korb_id_get(base);
        korb_bt_unwind(c, VAL2EXC(r.value), line, mid,
                       ((uintptr_t)ec & 7u) == KORB_FID_METHOD ? (const struct korb_method *)(uintptr_t)(ec & ~(korb_value)7u) : NULL);
    }
    if (korb_frame_escaped(base)) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* 呼び出し側に残る冷たい尾: 例外にこのサイトの行番号を積むだけ。base も
 * locals_cnt も要らないので、dispatch をまたいで生存する値が無くなる。 */
/* a callee's link cell can hold a pointer form (C called back into Ruby): its bits are an address, not a line */
static uint32_t
korb_flink_site_line(const CTX *const c, const korb_flink flink)
{
    return !(flink & 2u) ? korb_flink_line(flink)
         : (flink & 4u) ? 0u : korb_flink_line_at(korb_flink_ptr(flink), c->slots, c->slots_limit);
}
RESULT
korb_call_ret_cold(CTX *c, RESULT r, korb_flink flink, uint32_t mid, korb_value fid)
{
    if (fid == KORB_FID_UNWOUND) return r;   /* named already, or never entered */
    const uint32_t line = korb_flink_site_line(c, flink);
    /* Nothing but line/mid/fid survives the dispatch by design.  `fid` is the
     * callee frame's identity word, which the caller already wrote into base[-4]
     * (or, for a C method, the entry it ran) — without it the label lost its
     * owner and the position fell back to the CALL SITE's line, so the same
     * method raised from a different line the second time it was called. */
    const struct korb_method *m = NULL;
    if ((fid & 7u) == KORB_FID_METHOD || (fid & 7u) == KORB_FID_CFUNC)
        m = (const struct korb_method *)(uintptr_t)(fid & ~(korb_value)7u);
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    return r;
}

__attribute__((noinline, cold)) RESULT
korb_call_ret_cold_s(CTX *c, RESULT r, const korb_value *slots, uint32_t argc, uint32_t mid)
{
    return korb_call_ret_cold(c, r, slots[-(korb_sword_t)argc - 3], mid, korb_id_get(slots - argc));
}

__attribute__((noinline, cold)) RESULT
korb_call_ret_cold_e(CTX *c, RESULT r, const korb_value *slots, uint32_t argc)
{
    const korb_value fid = korb_id_get(slots - argc);
    if (fid == KORB_FID_UNWOUND) return r;
    const uint32_t mid = (fid & 7u) == KORB_FID_METHOD ? ((const struct korb_method *)(uintptr_t)(fid & ~(korb_value)7u))->mid : 0;
    return korb_call_ret_cold(c, r, slots[-(korb_sword_t)argc - 3], mid, fid);
}

/* node_simple_entry の冷たい尾 (callee 側): 自分宛の RETURN を消費し、開いた env を
 * 閉じる。呼び出し元の line / mid は要らない。 */
RESULT
korb_entry_ret_cold(CTX *c, korb_value *base, uint32_t locals_cnt, RESULT r)
{
    if (r.state == KORB_RETURN && (c->return_target == NULL || c->return_target == base)) {
        r.state = KORB_NORMAL;
        c->return_target = NULL;
    }
    if (korb_frame_escaped(base)) r = korb_close_ret(c, base + locals_cnt, base, r);
    return r;
}

/* node_simple_entry's slow exit (sdi28): a RETURN to consume, then an escaped frame or a RAISE */
__attribute__((noinline)) RESULT
korb_entry_exit(CTX *c, korb_value *const top, uint32_t locals_cnt, RESULT r)
{
    korb_value *const base = top - locals_cnt;
    /* 明示 return は珍しくない (`return x if ...`): 自分宛の RETURN はここで消費し、
     * 関数呼び出しに落とすのは RAISE / 他フレーム宛 / env クローズだけにする */
    if (r.state == KORB_RETURN && (c->return_target == NULL || c->return_target == base)) {
        r.state = KORB_NORMAL; c->return_target = NULL;
    }
    if (LIKELY(r.state == KORB_NORMAL && !korb_frame_escaped(base))) return r;
    return korb_entry_ret_cold(c, base, locals_cnt, r);
}

__attribute__((noinline, cold)) RESULT
korb_entry_overflow(CTX *c, korb_value *slots)
{
    return korb_raise(c, slots, KORB_E_SYSSTACK, 0, "stack level too deep");
}
/* a raise with no line before the frame at base ran anything (stack overflow, an interrupt at its entry): CRuby has not
 * pushed that frame, so the raise is at its call site and the site's cold tail does not name it */
static RESULT
korb_entry_raise_at_site(const CTX *const c, const RESULT r, korb_value *const base)
{
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value) && VAL2EXC(r.value)->line == 0) {
        VAL2EXC(r.value)->line = korb_flink_site_line(c, base[-3]);
        korb_id_set(base, KORB_FID_UNWOUND);
    }
    return r;
}
__attribute__((noinline, cold)) RESULT
korb_entry_overflow_at(CTX *c, korb_value *slots, const uint32_t params_cnt)
{
    return korb_entry_raise_at_site(c, korb_raise(c, slots, KORB_E_SYSSTACK, 0, "stack level too deep"), slots - params_cnt);
}
__attribute__((noinline, cold)) RESULT
korb_entry_interrupts(CTX *c, korb_value *slots, const uint32_t live_cnt)
{
    const RESULT r = korb_interrupts(c, slots);
    return LIKELY(r.state == KORB_NORMAL) ? r : korb_entry_raise_at_site(c, r, slots - live_cnt);
}
__attribute__((noinline, cold)) RESULT
korb_invoke_simple_polled(CTX *c, korb_value *slots, struct korb_method *m, const uint32_t argc, const uint32_t line, const uint32_t mid)
{
    return korb_invoke_simple_impl(c, slots, m, argc, line, mid, KORB_NIL, KORB_NIL, true);
}

/* ====================================================================================================
 * 8. super
 * ==================================================================================================== */

/* `super` whose site cache answers for self's klass word (the key korb_super_slow fills: its dispatch class, a builtin
 * subclass's override class too) with a simple method, a block-taking one given a block, or a C method: the restage and the
 * short invoke, without korb_super_slow's frame and its kind cascade (a hit paid ~260 instructions there, mb66 sp; YJIT 101
 * for the whole call; railsbench's ActiveSupport::SafeBuffer / HashWithIndifferentAccess supers into String / Hash and the
 * block-forwarding zsupers took it every time).  Anything else takes korb_super_slow, which fills the cache. */
__attribute__((no_stack_protector)) RESULT
korb_super(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
           korb_value entry_cell, korb_value self, NODE *block, korb_value *def_env, korb_value captured_self,
           const korb_value *frame_base, struct korb_supcache *const sc)
{
    struct korb_vm *const vm = c->vm;
    if (LIKELY(sc != NULL) && ((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD && LIKELY(mid != vm->mid_dm_super) &&
        AROH_IS_GC_OBJECT(self) &&
        sc->serial == vm->method_serial && sc->klass == korb_hdr_klass(self) && sc->klass != KORB_NIL &&
        sc->cur == (const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u) && sc->m != NULL &&
        LIKELY(c->refinements == KORB_NIL)) {
        struct korb_method *const m = sc->m;
        if (m->kind == KORB_METHOD_CFUNC) {
            if (LIKELY(m->params_cnt < 0 || (uint32_t)m->params_cnt == argc) &&
                LIKELY(!(vm->trace_mask & (KORB_TRE_C_CALL | KORB_TRE_C_RETURN))))
                return korb_super_cfunc(c, slots, m, argc, line, mid, self, block, def_env, captured_self);
            return korb_super_slow(c, slots, mid, line, argc, entry_cell, self, block, def_env, captured_self, frame_base, sc);
        }
        const bool blk = block != NULL && m->uses_block && m->simple_blk && argc == (uint32_t)m->params_cnt;   /* korb_invoke_blk's */
        if (m->kind != KORB_METHOD_ISEQ ||
            !(m->is_simple || blk || ((m->simple_entry != NULL || m->opt_entries != NULL) && (block == NULL || !m->uses_block))))
            return korb_super_slow(c, slots, mid, line, argc, entry_cell, self, block, def_env, captured_self, frame_base, sc);
        for (uint32_t j = 0; j < argc; j++) slots[4 + j] = slots[-(korb_sword_t)argc + j];
        slots[0] = 0;
        slots[1] = korb_flink_from_base(c, frame_base, korb_flink_line_bits(line), &slots[1]);
        slots[2] = 0;
        slots[3] = self;
        korb_value *const cur = slots + 4 + argc;
        /* the method's own entry SD (constants folded), as a cached send: its simple entry, or the optionals' entry
         * for this argc; a block-using method only when no block rides along (the entry zeroes the block cells) */
        NODE *const e = blk ? NULL   /* the entries zero the block cells */
                      : (m->simple_entry != NULL && argc == (uint32_t)m->params_cnt) ? m->simple_entry
                      : (m->opt_entries != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt) ? m->opt_entries[argc - m->req_cnt]
                      : NULL;
        if (e != NULL) {
            if (argc != 0) korb_kwargs_unmark_pos(c, cur, &cur[-1]);   /* C's argv: the entry does not look */
            korb_id_set(cur - argc, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
            const RESULT r = (*e->head.dispatcher)(c, e, cur);
            if (LIKELY(r.state == KORB_NORMAL)) return r;
            return korb_call_ret_cold(c, r, slots[1], mid, korb_id_get(cur - argc));
        }
        if (m->is_simple) return korb_invoke_simple(c, cur, m, argc, line, mid, self, sc->def_class);
        if (blk) return korb_invoke_blk(c, cur, m, argc, line, mid, block, def_env, captured_self);
        return korb_invoke_method(c, cur, m, argc, line, mid, self, sc->def_class, block, def_env, captured_self);
    }
    return korb_super_slow(c, slots, mid, line, argc, entry_cell, self, block, def_env, captured_self, frame_base, sc);
}

static const korb_value *korb_dm_body_base_of(CTX *c, const korb_value *frame_base);

static __attribute__((noinline)) RESULT
korb_super_slow(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
                korb_value entry_cell, korb_value self, NODE *block, korb_value *def_env, korb_value captured_self,
                const korb_value *frame_base, struct korb_supcache *const sc)
{
    bool in_block = false;                        /* a block's self need not be the method's (instance_eval) */
    if (UNLIKELY(mid == c->vm->mid_dm_super)) {   /* `super` in a define_method body */
        const struct korb_method *const dm = c->dm_entry != NULL ? c->dm_entry
                                           : frame_base != NULL ? korb_dm_entry_on_chain(c, self, frame_base) : NULL;
        if (UNLIKELY(dm == NULL))
            return korb_raise(c, slots, KORB_E_NOMETHOD, line, "super called outside of method");
        /* An ALIAS of a define_method'd method carries the alias name in `mid`;
         * `super` must search for the name the body was DEFINED under (CRuby
         * uses the entry's original id), so use orig_mid.  A plain entry has
         * orig_mid == mid. */
        mid = dm->orig_mid ? dm->orig_mid : dm->mid;
        entry_cell = (korb_value)((uintptr_t)dm | 1u);
        in_block = true;                              /* the body is a block: an instance_eval inside rebinds self */
    } else if (UNLIKELY(!(((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD))) {
        in_block = true;
        const bool in_dm_body = korb_dm_body_frame_p(c, entry_cell, frame_base);
        if (in_dm_body) {
            mid = c->dm_entry->orig_mid ? c->dm_entry->orig_mid : c->dm_entry->mid;
            entry_cell = (korb_value)((uintptr_t)c->dm_entry | 1u);
        } else {
            /* `super` inside a block: search above the block's home method, found by
             * the lexical walk.  Not the name's current resolution on the receiver —
             * a method reached by `super` would find itself again. */
            const korb_value home = frame_base ? korb_home_method_id(c, frame_base) : KORB_NIL;
            if (home != KORB_NIL) entry_cell = home;
            else {
                korb_value odef = KORB_NIL;
                const struct korb_method *const own = korb_class_find_method(korb_dispatch_class(c, self), mid, &odef);
                if (own != NULL) entry_cell = (korb_value)((uintptr_t)own | 1u);
            }
        }
    }
    korb_value found_def = KORB_NIL;
    struct korb_method *m;
    if (sc != NULL && LIKELY(((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD)) {
        /* the site's own answer first: mid is a function of the site and the entry (the define_method / block
         * cases above derive it from entry_cell), so the key is (self's class, entry) and no hash or entry load */
        const struct korb_method *const cur = (const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u);
        const korb_value dk = korb_dispatch_class(c, self);
        if (LIKELY(sc->serial == c->vm->method_serial && sc->klass == dk && sc->cur == cur)) {
            m = sc->m; found_def = sc->def_class;
        } else {
            m = korb_super_find(c, mid, entry_cell, self, &found_def);
            if (sc->serial == 0) korb_supcache_register(c->vm, sc);   /* first fill: a quarantine release clears it */
            sc->serial = c->vm->method_serial; sc->klass = dk; sc->cur = cur; sc->m = m; sc->def_class = found_def;
            /* korb_super's entry arm for this argc, for the SDs to call; not from a block / define_method body (the
             * identity cell there is not the method's) */
            NODE *const e = (in_block || m == NULL || m->kind != KORB_METHOD_ISEQ) ? NULL
                          : (m->simple_entry != NULL && argc == (uint32_t)m->params_cnt) ? m->simple_entry
                          : (m->opt_entries != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt) ? m->opt_entries[argc - m->req_cnt]
                          : NULL;
            /* tracing C calls (korb_bi_trace_hooks flushes, so a refill sees it) leaves the C method to korb_super_slow's hooks */
            const bool cfn = !in_block && m != NULL && m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc) &&
                             !(c->vm->trace_mask & KORB_TRE_CFUNCS);
            sc->e = e; sc->cfn = cfn; sc->flink = korb_flink_from_base(c, frame_base, korb_flink_line_bits(line), &slots[1]);
            sc->ecell[0] = e != NULL || cfn ? entry_cell : 0; sc->ecell[1] = (e != NULL || cfn) && !m->uses_block ? entry_cell : 0;
        }
    } else m = korb_super_find(c, mid, entry_cell, self, &found_def);
    const korb_value def_class = (((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD)
        ? ((const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u))->owner : KORB_NIL;
    korb_value expected = KORB_NIL;                     /* `obj.instance_eval { super }`: the class self must be of */
    if (UNLIKELY(in_block) && KORB_CLASS_P(def_class) && !VAL2CLASS(def_class)->is_singleton && !korb_obj_kind_of_p(c, self, def_class)) {
        if (!VAL2CLASS(def_class)->is_module) expected = def_class;
        else {
            /* a module's method and self lacks the module: search from the class it was called through (CRuby's
             * iclass), and self must be of the class `super` lands in (CRuby [Bug #22562]) */
            const korb_value *home = frame_base ? korb_block_home_base(c->vm, frame_base) : NULL;
            if (home == NULL) home = korb_dm_body_base_of(c, frame_base);   /* instance_eval inside a define_method body */
            if (home != NULL) m = korb_super_find(c, mid, entry_cell, home[-1], &found_def);
            if (m != NULL && KORB_CLASS_P(m->owner)) {
                const korb_value rt = UNLIKELY(c->vm->refinements_active) ? korb_refinement_target(c->vm, m->owner) : KORB_NIL;
                expected = KORB_CLASS_P(rt) ? rt : m->owner;
                if (VAL2CLASS(expected)->is_module || korb_obj_kind_of_p(c, self, expected)) expected = KORB_NIL;
            }
        }
    }
    if (UNLIKELY(KORB_CLASS_P(expected))) {
        const uint32_t mid_to_s = korb_intern_lit(c->vm, "to_s", 4);   /* the classes' own #to_s, as CRuby's PRIsVALUE */
        slots[1] = expected;
        slots[0] = korb_class_obj_of(c, self);
        slots[3] = slots[0]; slots[2] = UNWRAP(korb_send(c, slots + 4, mid_to_s, 0, 0));
        slots[3] = slots[1]; slots[3] = UNWRAP(korb_send(c, slots + 4, mid_to_s, 0, 0));
        if (!KORB_STRING_P(slots[2]) || !KORB_STRING_P(slots[3])) return korb_raise(c, slots + 4, KORB_E_TYPE, line, "self has wrong type to call super in this context");
        return korb_raise(c, slots + 4, KORB_E_TYPE, line, "self has wrong type to call super in this context: %.*s (expected %.*s)",
                          (int)VAL2STR(slots[2])->len, korb_str_ptr(VAL2STR(slots[2])), (int)VAL2STR(slots[3])->len, korb_str_ptr(VAL2STR(slots[3])));
    }
    if (m == NULL && mid == c->vm->mid_new && KORB_CLASS_P(self)) {
        /* super from a user `def Klass.new`: the default allocator is a dispatch
         * special-case with no table entry, so route the super straight into a
         * plain `self.__korb_default_new(args)` — a hidden singleton the
         * dispatcher never intercepts is not needed; korb_send_impl's mid_new
         * cascade IS the default allocator, and it only runs when the class has
         * no user `new` in its dispatch chain.  Sidestep by sending :new to a
         * throwaway subclass?  No — simplest correct: call korb_send_impl with
         * the caller's own def-singleton temporarily hidden is intrusive.
         * Instead mark re-entry: stash the defining singleton so the smethod
         * override check skips it once. */
        slots[0] = captured_self;                      /* park in a scanned slot for the cself ptr */
        slots[1] = self;                               /* recv below the shifted args */
        for (uint32_t i = 0; i < argc; i++) slots[2 + i] = slots[-(korb_sword_t)argc + (korb_sword_t)i];
        c->vm->super_new_skip = def_class;             /* consumed by korb_send_impl's def self.new check */
        c->carry_base = frame_base; c->carry_line_bits = korb_flink_line_bits(line);   /* the frame this `super` is in (the restage loses the cell) */
        /* the block rides along: `def self.new(*a, &b) = super` must reach #initialize */
        RESULT r = korb_send_impl(c, slots + 2 + argc, mid, line, argc, block, def_env, &slots[0]);
        c->vm->super_new_skip = KORB_NIL;
        return r;
    }
    if (UNLIKELY(m == NULL)) {
        struct korb_vm *const vm = c->vm;
        /* BasicObject#send / #__send__ have no method-table entry (korb_send_impl
         * special-cases them), so a module that overrides one and calls `super`
         * must do the reflective redispatch here. */
        if ((mid == vm->mid_send || mid == vm->mid___send__) && argc >= 1) {
            const korb_value name = slots[-(korb_sword_t)argc];
            uint32_t rmid;
            if (SYMBOL_P(name)) rmid = SYM2ID(name);
            else if (KORB_STRING_P(name)) rmid = korb_intern_enc(vm, korb_str_ptr(VAL2STR(name)), VAL2STR(name)->len, KORB_STR_ENC(name));
            else return korb_raise_not_sym(c, slots, name);
            for (uint32_t j = 1; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
            slots[0] = captured_self;                      /* park in a scanned slot for the cself ptr */
            slots[1] = self;                               /* recv below the shifted args */
            c->carry_base = frame_base; c->carry_line_bits = korb_flink_line_bits(line);   /* the frame this `super` is in (the restage loses the cell) */
            return korb_send_impl(c, slots + argc + 1, rmid, line, argc - 1, block, def_env, &slots[0]);
        }
        /* Nothing above def_class: CRuby runs the #method_missing protocol (the
         * default one is what raises NoMethodError), so a user-defined
         * #method_missing sees it — that is how `super` past an undef'd method
         * lands there. */
        if (UNLIKELY((mid == vm->mid_send || mid == vm->mid___send__) && argc == 0))
            return korb_raise(c, slots, KORB_E_ARGUMENT, line, "no method name given");
        const korb_value dcls = korb_dispatch_class(c, self);
        korb_value mm_def = KORB_NIL;
        struct korb_method *const mm =
            KORB_CLASS_P(dcls) ? korb_mcache_find(vm, dcls, vm->mid_method_missing, &mm_def) : NULL;
        if (mm != NULL && !(mm->kind == KORB_METHOD_CFUNC && mm->rfn == korb_m_obj_method_missing)) {
            for (uint32_t j = 0; j < argc; j++) slots[3 + j] = slots[-(korb_sword_t)argc + j];
            slots[0] = captured_self;                      /* park in a scanned slot for the cself ptr */
            slots[1] = self;                               /* recv, then :name, then the args */
            slots[2] = ID2SYM(mid);
            c->mm_vcall_mid = 0; c->mm_fcall_mid = 0;      /* `super` is never a bare-name miss */
            c->mm_vis_mid = 0; c->mm_super_mid = mid;      /* the default raiser words it "super: no superclass method" */
            c->carry_base = frame_base; c->carry_line_bits = korb_flink_line_bits(line);   /* the frame this `super` is in (the restage loses the cell) */
            return korb_send_impl(c, slots + 3 + argc, vm->mid_method_missing, line,
                                  argc + 1, block, def_env, &slots[0]);
        }
        { char rdb[128];
          slots[0] = self;                                 /* root across the raise + ivar_set allocs */
          RESULT r = korb_raise(c, slots + 1, KORB_E_NOMETHOD, line, "super: no superclass method '%s' for %s",
                                korb_sym_name(vm, mid),
                                self == vm->top_self ? "main" : korb_recv_desc(c, slots + 1, self, rdb, sizeof rdb));   /* the real main only (name_err_mesg_to_str) */
          if (LIKELY(KORB_EXC_P(r.value))) {               /* NoMethodError#name / #receiver */
              slots[1] = r.value;
              const korb_ref eref = KORB_REF_AT(&slots[1]);
              korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__name", 7)), ID2SYM(mid));
              korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__has_recv", 11)), KORB_TRUE);
              korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__receiver", 11)), slots[0]);
              RESULT ar = korb_ary_new(c, slots + 2, argc);   /* NoMethodError#args */
              if (LIKELY(ar.state == KORB_NORMAL)) {
                  slots[2] = ar.value;
                  const korb_ref aref = KORB_REF_AT(&slots[2]);
                  for (uint32_t j = 0; j < argc; j++) korb_ary_push_val(c, slots + 3, aref, slots[-(korb_sword_t)argc + (korb_sword_t)j]);
                  korb_exc_ivar_set(c, slots + 3, eref, ID2SYM(korb_intern_lit(vm, "@__args", 7)), KORB_REF_GET(aref));
              }
              r.value = KORB_REF_GET(eref);
          }
          return r; }
    }
    if (m->kind == KORB_METHOD_ATTR_R) {
        if (UNLIKELY(argc != 0)) return korb_raise_attr_arity(c, slots, line, argc);
        return RESULT_OK(korb_ivar_get(c, self, ID2SYM(m->attr_ivar)));
    }
    if (m->kind == KORB_METHOD_ATTR_W) {          /* `super` into an inherited attr_writer */
        if (UNLIKELY(argc != 1))
            return korb_raise(c, slots, KORB_E_ARGUMENT, line,
                              "wrong number of arguments (given %u, expected 1)", argc);
        slots[0] = self;                          /* rooted: the ivar store can GC */
        KORB_CHECK_FROZEN_AT(c, slots + 1, slots[0], line);
        CHECK(korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(m->attr_ivar),
                            slots[-(korb_sword_t)argc]));
        return RESULT_OK(slots[-(korb_sword_t)argc]);
    }
    if (m->kind == KORB_METHOD_BUILTIN) {         /* super into a global C fn (Kernel#abort, #raise, …) */
        if (UNLIKELY(m->params_cnt >= 0 && (uint32_t)m->params_cnt != argc))
            return korb_raise_arity(c, slots, m, mid, line,
                                    "wrong number of arguments (given %u, expected %d)", argc, m->params_cnt);
        korb_value *const bbase = &slots[-(korb_sword_t)argc];
        const korb_flink_t bsaved = korb_cframe_enter(c, bbase, m);
        /* This dispatch reserves no header cells, so the callee cannot be handed
         * a link in its window; the frame the `super` is in travels in CTX. */
        const korb_value *const cb_saved = c->bi_caller_base;
        const uint32_t cl_saved = c->bi_caller_line;
        c->bi_caller_base = frame_base; c->bi_caller_line = line;
        RESULT r = m->bfn(c, slots, KORB_SLICE_MAKE(bbase, argc));
        c->bi_caller_base = cb_saved; c->bi_caller_line = cl_saved;
        korb_cframe_leave(c, bsaved);
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
        return r;
    }
    if (m->kind == KORB_METHOD_CFUNC) {           /* super into a builtin (e.g. Exception#initialize) */
        if (UNLIKELY(m->params_cnt >= 0 && (uint32_t)m->params_cnt != argc))
            return korb_raise_arity(c, slots, m, mid, line,
                                    "wrong number of arguments (given %u, expected %d)", argc, m->params_cnt);
        if (LIKELY(!(c->vm->trace_mask & (KORB_TRE_C_CALL | KORB_TRE_C_RETURN))))
            return korb_super_cfunc(c, slots, m, argc, line, mid, self, block, def_env, captured_self);
        slots[0] = self;                          /* receiver in scratch (rooted below the rfn cursor) */
        slots[1] = captured_self;                 /* park in scanned slot for rbfn cself ptr */
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_C_CALL)) CHECK(korb_trace_cfunc(c, slots + 2, KORB_TRE_C_CALL, m, &slots[-(korb_sword_t)argc - 3], slots[0], KORB_NIL));
        const korb_ref recv = KORB_REF_AT(&slots[0]);
        const korb_slice args = KORB_SLICE_MAKE(&slots[-(korb_sword_t)argc], argc);
        RESULT r;
        if (m->uses_block) {
            r = m->rbfn(c, slots + 2, recv, args, block, def_env, &slots[1]);
        }
        else r = m->rfn(c, slots + 1, recv, args);
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);   /* the C frame, at the `super` line */
        if (UNLIKELY(c->vm->trace_mask & KORB_TRE_C_RETURN)) {
            slots[1] = r.value;
            CHECK(korb_trace_cfunc(c, slots + 2, KORB_TRE_C_RETURN, m, &slots[-(korb_sword_t)argc - 3], slots[0], r.state == KORB_NORMAL ? slots[1] : KORB_NIL));
            r.value = slots[1];
        }
        return r;
    }
    if (m->kind == KORB_METHOD_DM) {              /* super into a define_method'd method → run its Proc body */
        CHECK(korb_dm_call_check(c, slots, VAL2PROC(m->dm_proc)->iseq, argc, line, block != NULL));
        const KorbProc *const p = VAL2PROC(m->dm_proc);   /* after the check: it may GC */
        if (UNLIKELY(p->iseq == NULL || p->iseq == KORB_BLK_CPROC)) {   /* define_method(&:sym) / (&meth): a send, no frame */
            slots[0] = m->dm_proc;                /* root the proc; args live below at slots[-argc] */
            slots[1] = captured_self;             /* parked: the forwarded block's cself pointer */
            return korb_cproc_call_blk(c, slots + 2, slots[0], &slots[-(korb_sword_t)argc], argc, block, def_env, &slots[1]);
        }
        const bool tr_dm = UNLIKELY(c->vm->trace_mask & (KORB_TRE_CALL | KORB_TRE_RETURN)) && !c->trace_in_hook;
        slots[0] = self;                          /* captured_self = receiver (rooted scanned slot) */
        slots[1] = captured_self;                 /* park for the forwarded block's cself pointer */
        if (UNLIKELY(tr_dm)) CHECK(korb_super_dm_trace(c, slots, KORB_TRE_CALL, m, &slots[-(korb_sword_t)argc - 3], KORB_NIL));
        const struct korb_method *const dm_saved = c->dm_entry;
        c->dm_entry = m;                          /* chained super out of this body */
        /* the refinements where the block was written (rspec's `let` memo calls it by super from its own file) */
        const KorbProc *const bp = VAL2PROC(m->dm_proc);   /* re-read: the :call hook may GC */
        const bool dm_refine = UNLIKELY(c->vm->refinements_active) && bp->refine_set != KORB_NIL &&
                               bp->refine_set != c->refinements;
        if (dm_refine) { korb_refine_push(c); c->refinements = bp->refine_set; }
        /* The block rides along and the body binds its args method-shaped, as
         * the ordinary DM dispatch does — `super(*a) { }` into a
         * define_method'd parent must reach its `&blk` (rspec-core redefines
         * `it` that way over its own define_method'd one). */
        RESULT r = korb_block_yield_full(c, slots + 2, bp->iseq, (korb_value *)(uintptr_t)bp->env,
                                         &slots[-(korb_sword_t)argc], argc, &slots[0],
                                         block, def_env, &slots[1], 2);
        if (dm_refine) korb_refine_pop(c);
        c->dm_entry = dm_saved;
        if (r.state == KORB_RETURN) { r.state = KORB_NORMAL; c->return_target = NULL; }   /* return-from-method */
        if (UNLIKELY(tr_dm)) {
            slots[2] = r.value;                   /* rooted across the hook (slots[0] is still the receiver) */
            const RESULT tr = korb_super_dm_trace(c, slots, KORB_TRE_RETURN, m, &slots[-(korb_sword_t)argc - 3],
                                                  r.state == KORB_NORMAL ? slots[2] : KORB_NIL);
            if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
            r.value = slots[2];
        }
        return r;
    }
    /* restage [identity, link, EP, self, args] above the cursor so the callee frame
     * has its KORB_FRAME_HDR meta cells zeroed with self at base[-1]; super's args
     * sit at slots[-argc..-1], self is separate. */
    for (uint32_t j = 0; j < argc; j++) slots[4 + j] = slots[-(korb_sword_t)argc + j];
    slots[0] = 0;                                 /* base[-4] (identity; korb_invoke_* fills it) */
    /* base[-3]: the frame link.  The restage is ours, not a call site's, so the
     * link is built from the frame this `super` is in — without it a backtrace
     * would stop at the super'd method. */
    slots[1] = korb_flink_from_base(c, frame_base, korb_flink_line_bits(line), &slots[1]);
    slots[2] = 0;                                 /* base[-2] (EP)    */
    slots[3] = self;                              /* base[-1]         */
    /* the short invokes, as a cached send takes them (psych's ToRuby#accept → super: 2M per load) */
    korb_value *const cur = slots + 4 + argc;
    if (LIKELY(c->refinements == KORB_NIL)) {
        if (m->is_simple) return korb_invoke_simple(c, cur, m, argc, line, mid, self, found_def);
        if (m->simple_blk && argc == (uint32_t)m->params_cnt)   /* with or without a block */
            return korb_invoke_blk(c, cur, m, argc, line, mid, block, def_env, captured_self);
        if (korb_opt_blk_call_p(m, argc)) return korb_invoke_opt_blk(c, cur, m, argc, line, mid, block, def_env, captured_self);
    }
    return korb_invoke_method(c, cur, m, argc, line, mid, self, found_def, block, def_env, captured_self);
}

struct korb_method *
korb_super_find(CTX *c, uint32_t mid, korb_value entry_cell, korb_value self, korb_value *out_def_class)
{
    const struct korb_method *const cur =
        (((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD) ? (const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u) : NULL;
    /* No refinement check: the answer depends on (self's class, cur, mid) only —
     * super from a refinement method skips every refinement — and `using` bumps the
     * serial.  Bypassing the cache under any `using` (net-imap's) walked the MRO on
     * every super in lobsters. */
    if (cur == NULL || !KORB_CLASS_P(cur->super_owner != KORB_NIL ? cur->super_owner : cur->owner))
        return korb_super_find_slow(c, mid, entry_cell, self, out_def_class);
    struct korb_vm *const vm = c->vm;
    const korb_value dk = korb_dispatch_class(c, self);
    const uint32_t h = (uint32_t)(((uintptr_t)dk >> 4) ^ ((uintptr_t)cur >> 4) ^ (mid * 0x9E3779B1u)) & (KORB_SCACHE_N - 1u);
    struct korb_scache_ent *const e = &vm->scache[h];
    const uint64_t epoch = vm->method_serial - vm->gc_serial_bumps;   /* GCs forward the entries, so they do not count */
    if (e->serial == epoch && e->klass == dk && e->cur == cur && e->mid == mid) {
        if (out_def_class) *out_def_class = e->def_class;
        return e->m;
    }
    korb_value found = KORB_NIL;
    struct korb_method *const m = korb_super_find_slow(c, mid, entry_cell, self, &found);
    e->serial = vm->method_serial - vm->gc_serial_bumps; e->klass = dk; e->cur = cur; e->mid = mid; e->m = m; e->def_class = found;
    korb_mid_looked(vm, mid);
    korb_class_mark_looked(dk, mid);                      /* a later def of `mid` must bump the serial */
    if (out_def_class) *out_def_class = found;
    return m;
}

/* Resolve what `super` would call from the frame whose entry cell is
 * `entry_cell`, without calling it: the MRO successor of the defining class.
 * NULL when there is none (what `defined?(super)` reports as nil).  Shared by
 * korb_super and node_defined_super so the two can never disagree. */
static struct korb_method *
korb_super_find_slow(CTX *c, uint32_t mid, korb_value entry_cell, korb_value self, korb_value *out_def_class)
{
    const struct korb_method *const cur =
        (((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD) ? (const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u) : NULL;
    korb_value def_class = cur ? (cur->super_owner != KORB_NIL ? cur->super_owner : cur->owner) : KORB_NIL;
    /* an alias made in a refinement: its super goes on from the refinement (the refined class, inclusive) */
    if (UNLIKELY(c->vm->refinements_active) && cur != NULL && cur->super_owner != KORB_NIL &&
        KORB_CLASS_P(cur->owner) && KORB_CLASS_P(korb_refinement_target(c->vm, cur->owner))) def_class = cur->owner;
    if (out_def_class) *out_def_class = def_class;
    korb_value found_def = KORB_NIL;
    struct korb_method *m = NULL;
    /* Refinements active where the super is written (cur's scope) apply to each class the search passes
     * (CRuby's refined method entries); a refinement method's own super goes on to the next refinement of
     * its target, then the target itself, at the occurrence it ran as. */
    const korb_value act = (cur != NULL && UNLIKELY(c->vm->refinements_active)) ? cur->refine_set : KORB_NIL;
    const korb_value rtarget = UNLIKELY(c->vm->refinements_active) && KORB_CLASS_P(def_class)
        ? korb_refinement_target(c->vm, def_class) : KORB_NIL;
    if (KORB_CLASS_P(rtarget)) {
        m = korb_refined_exact(c->vm, act, rtarget, mid, def_class, cur, &found_def);
        if (m != NULL) {
            if (cur->mro_occ) m = korb_method_occ(c->vm, m, cur->occ_key, cur->occ_k);
            if (out_def_class) *out_def_class = found_def;
            return m;
        }
    }
    const korb_value walk_from = KORB_CLASS_P(rtarget) ? rtarget : def_class;
    /* Walk self's linearized MRO and resume the search strictly after def_class.
     * This is what makes `super` from a PREPENDED module reach the class itself
     * (MRO [M, C, ...]); for plain inheritance / include it is equivalent to the
     * def_class.included-then-superclass walk.  From a refinement: at its target, inclusive. */
    if (KORB_CLASS_P(walk_from)) {
        const korb_value dk = korb_dispatch_class(c, self);
        KORB_MRO_OF(mro, n, dk);
        /* the occurrence this frame runs as: its copy's, else the first */
        int di = (cur != NULL && cur->mro_occ) ? korb_occ_index(dk, mro, n, walk_from, cur->occ_key, cur->occ_k) : -1;
        if (di < 0) di = korb_occ_index(dk, mro, n, walk_from, 0, 0);
        if (di < 0 && KORB_CLASS_P(rtarget)) {           /* the target is not self's ancestor any more */
            /* a refined module's method bound onto an object without it: the refinement's superclass is the module */
            m = korb_class_find_method(VAL2CLASS(rtarget)->is_module ? rtarget : korb_dispatch_class(c, self), mid, &found_def);
            if (out_def_class) *out_def_class = found_def;
            return m;
        }
        int from = di + 1;
        if (di >= 0 && KORB_CLASS_P(rtarget)) {          /* the target's own lookup: its prepended modules first */
            KORB_MRO_OF(tm, tn, rtarget);
            int p = 0;
            while (p < tn && tm[p] != rtarget) p++;
            from = (p < tn && di - p >= 0) ? di - p : di;
        }
        if (di >= 0) {
            int fi = -1;
            for (int i = from; i < n && m == NULL; i++) {
                if (KORB_ARRAY_P(act) && !(KORB_CLASS_P(rtarget) && i == di)) {
                    m = korb_refined_exact(c->vm, act, mro[i], mid, KORB_NIL, cur, &found_def);
                    if (m != NULL) { fi = i; break; }
                }
                const KorbClass *const mk = VAL2CLASS(mro[i]);
                const int32_t q = korb_mtab_slot(mk, mid);   /* the class's index, not a scan of its table (Rails classes hold hundreds) */
                if (q >= 0) { m = mk->methods[q]; found_def = mro[i]; fi = i; }
            }
            if (m != NULL) {                              /* found in a module that also sits earlier */
                /* a visibility clone (`private :m` over an inherited m) runs its owner's body as the copy after it */
                const korb_value own = (m->vis_clone && KORB_CLASS_P(m->owner) && m->owner != mro[fi]) ? m->owner : mro[fi];
                int oi = fi;
                while (oi < n && mro[oi] != own) oi++;
                m = korb_occ_at(c->vm, dk, mro, n, oi, m);
            }
        } else {
            /* def_class not in self's class MRO (e.g. an extended/singleton or a
             * builtin super): fall back to def_class.included then superclass. */
            korb_value inc = VAL2CLASS(def_class)->included;
            if (inc != KORB_NIL) {
                const KorbArray *arr = VAL2ARY(inc);
                for (int32_t j = (int32_t)arr->len - 1; j >= 0 && m == NULL; j--) {
                    korb_value mod = korb_ary_ptr(arr)[j];
                    if (!KORB_CLASS_P(mod)) continue;
                    const KorbClass *const mk = VAL2CLASS(mod);
                    const int32_t q = korb_mtab_slot(mk, mid);
                    if (q >= 0) { m = mk->methods[q]; found_def = mod; }
                }
            }
            if (m == NULL) m = korb_class_find_method(VAL2CLASS(def_class)->superclass, mid, &found_def);
            /* a module's method bound onto a hierarchy that lacks the module: super starts from the
             * receiver's own class (CRuby) */
            if (m == NULL && VAL2CLASS(def_class)->is_module) {
                m = korb_class_find_method(korb_dispatch_class(c, self), mid, &found_def);
                if (m == cur) m = NULL;
            }
        }
    }
    if (m != NULL && m->kind == KORB_METHOD_UNDEF) { m = NULL; found_def = KORB_NIL; }   /* undef tombstone */
    if (out_def_class) *out_def_class = found_def;   /* the class the method came from (super's def_class) */
    return m;
}

/* The identity cell (tagged korb_method *) of the method a block frame was
 * written in, through live frames or returned envs; nil if none. */
static korb_value
korb_home_method_id(CTX *c, const korb_value *const frame_base)
{
    const korb_value *const lo = c->slots;
    const korb_value *limit = frame_base;
    korb_value prev = korb_bt_outer_handle(korb_ep_get(frame_base), frame_base);
    for (int guard = 0; guard < 64; guard++) {
        korb_value id;
        if (prev & 1u) {                          /* the defining frame is still live */
            const korb_value *const dbase = (const korb_value *)(uintptr_t)(prev & ~(korb_value)1u);
            if (dbase < lo || dbase >= limit) break;
            limit = dbase;
            id = korb_id_get(dbase);
            prev = korb_bt_outer_handle(korb_ep_get(dbase), dbase);
        } else if (KORB_ENV_P(prev)) {            /* it returned; the env keeps its identity */
            const void *const home = VAL2ENV(prev)->home;   /* recorded while every level was live: past it the link may dangle */
            if (home != NULL && korb_bt_known_method(c->vm, (uintptr_t)home)) return (korb_value)((uintptr_t)home | KORB_FID_METHOD);
            id = VAL2ENV(prev)->id;
            prev = VAL2ENV(prev)->prev;
        } else break;
        if (((uintptr_t)id & 7u) == KORB_FID_METHOD) return id;
        if (((uintptr_t)id & 7u) != KORB_FID_BLOCK || korb_block_bodied_p(c->vm, (uintptr_t)(id & ~(korb_value)7u))) break;
    }
    return KORB_NIL;
}

/* A block that BECAME a method body: `define_method(:x, &blk)` where blk was
 * written inside some other method bakes THAT method's name (the parser cannot
 * know the block's fate), but at run time the body IS this entry.  The frame's
 * block identity naming the entry's own proc is what says so — rspec's
 * define_user_override builds its matchers this way. */
bool
korb_dm_body_frame_p(CTX *c, korb_value entry_cell, const korb_value *frame_base)
{
    bool in_dm_body = false;
    if (UNLIKELY(c->dm_entry != NULL && KORB_PROC_P(c->dm_entry->dm_proc) &&
                 VAL2PROC(c->dm_entry->dm_proc)->iseq != NULL && frame_base != NULL)) {
        /* The body's own frame, or any block WRITTEN inside it: the same
         * lexical walk the backtrace uses for "block in Foo#bar" reaches that
         * frame's identity.  (rspec's `match` block sits two blocks deep
         * inside the define_method'd body.) */
        const korb_value want = (korb_value)((uintptr_t)VAL2PROC(c->dm_entry->dm_proc)->iseq | (korb_value)KORB_FID_BLOCK);
        in_dm_body = (entry_cell == want);
        const korb_value *const lo = c->slots;
        const korb_value *limit = frame_base;
        korb_value prev = korb_bt_outer_handle(korb_ep_get(frame_base), frame_base);
        for (int guard = 0; !in_dm_body && guard < 32; guard++) {
            korb_value id;
            if (prev & 1u) {                          /* the defining frame is still live */
                const korb_value *const dbase = (const korb_value *)(uintptr_t)(prev & ~(korb_value)1u);
                if (dbase < lo || dbase >= limit) break;
                limit = dbase;
                id = korb_id_get(dbase);
                prev = korb_bt_outer_handle(korb_ep_get(dbase), dbase);
            } else if (KORB_ENV_P(prev)) {            /* it returned; the env keeps its identity */
                id = VAL2ENV(prev)->id;
                prev = VAL2ENV(prev)->prev;
            } else break;
            if (id == want) in_dm_body = true;
        }
    }
    return in_dm_body;
}

/* The live frame of c->dm_entry's body that `frame_base` (a block inside it) was written in; NULL when gone.  Error path only. */
static const korb_value *
korb_dm_body_base_of(CTX *c, const korb_value *frame_base)
{
    if (c->dm_entry == NULL || !KORB_PROC_P(c->dm_entry->dm_proc) || VAL2PROC(c->dm_entry->dm_proc)->iseq == NULL || frame_base == NULL) return NULL;
    const korb_value want = (korb_value)((uintptr_t)VAL2PROC(c->dm_entry->dm_proc)->iseq | (korb_value)KORB_FID_BLOCK);
    const korb_value *const lo = c->slots;
    const korb_value *limit = frame_base;
    korb_value prev = korb_bt_outer_handle(korb_ep_get(frame_base), frame_base);
    for (int guard = 0; guard < 32 && (prev & 1u); guard++) {
        const korb_value *const dbase = (const korb_value *)(uintptr_t)(prev & ~(korb_value)1u);
        if (dbase < lo || dbase >= limit) break;
        if (korb_id_get(dbase) == want) return dbase;
        limit = dbase;
        prev = korb_bt_outer_handle(korb_ep_get(dbase), dbase);
    }
    return NULL;
}

/* `super` in a proc that outlived its define_method'd body: the entry in self's MRO
 * whose body proc is a block on the lexical chain (c->dm_entry is gone by then). */
static const struct korb_method *
korb_dm_entry_on_chain(CTX *c, korb_value self, const korb_value *const frame_base)
{
    KORB_MRO_OF(mro, n, korb_dispatch_class(c, self));
    const korb_value *const lo = c->slots;
    const korb_value *limit = frame_base;
    korb_value id = korb_id_get(frame_base);
    korb_value prev = korb_bt_outer_handle(korb_ep_get(frame_base), frame_base);
    for (int guard = 0; guard < 64 && ((uintptr_t)id & 7u) == KORB_FID_BLOCK; guard++) {
        for (int i = 0; i < n; i++) {
            const KorbClass *const k = VAL2CLASS(mro[i]);
            for (uint32_t j = 0; j < k->method_cnt; j++) {
                const struct korb_method *const m = k->methods[j];
                if (m->kind == KORB_METHOD_DM && KORB_PROC_P(m->dm_proc) && VAL2PROC(m->dm_proc)->iseq != NULL &&
                    id == ((korb_value)(uintptr_t)VAL2PROC(m->dm_proc)->iseq | (korb_value)KORB_FID_BLOCK)) return m;
            }
        }
        if (prev & 1u) {
            const korb_value *const dbase = (const korb_value *)(uintptr_t)(prev & ~(korb_value)1u);
            if (dbase < lo || dbase >= limit) break;
            limit = dbase;
            id = korb_id_get(dbase);
            prev = korb_bt_outer_handle(korb_ep_get(dbase), dbase);
        } else if (KORB_ENV_P(prev)) {
            id = VAL2ENV(prev)->id;
            prev = VAL2ENV(prev)->prev;
        } else break;
    }
    return NULL;
}

/* ====================================================================================================
 * 9. ブロックの break 先
 * ==================================================================================================== */

static inline bool korb_break_orphan_p(const CTX *c, korb_value *const def_env, korb_value *const captured_self, const korb_value *from) {
    if (def_env != KORB_BLK_FWD || captured_self == NULL || !KORB_PROC_P(*captured_self)) return false;
    if (c->break_blk != NULL && c->break_blk != VAL2PROC(*captured_self)->iseq) return false;   /* another block's break passing through */
    return korb_proc_break_orphan(c, VAL2PROC(*captured_self), from);
}

/* Is a &b Proc's break target — the method that received the literal block —
 * gone?  Another thread / fiber, or that frame no longer on the chain from `from`
 * (the frame calling the Proc).  No `from` to walk from: assume it lives. */
static bool korb_proc_break_orphan(const CTX *c, const KorbProc *p, const korb_value *from) {
    if (p->brk_orphan) return true;
    if (!p->brk_own) return false;
    if (p->brk_ctx != korb_exec_ctx_key(c->vm)) return true;
    if (p->brk_base == NULL || from == NULL) return false;
    return !korb_frame_on_chain(c, from, p->brk_base) || korb_id_get(p->brk_base) != p->brk_id;
}
