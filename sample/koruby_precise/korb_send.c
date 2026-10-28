/* koruby_precise — korb_send.c: メソッド呼び出し（send / call / invoke / super）
 * korb_runtime.c の末尾で #include（同じ翻訳単位）。前方宣言は korb_runtime.c の側に並べてある。
 *
 * ==== 呼び出し早わかり解説 ====================================================================
 *
 * 用語
 *   send    受け手を書いた呼び出し `recv.m(...)`。ノードは node_send*。public だけ（private は self. のみ）。
 *   call    受け手を書かない呼び出し `m(...)`。ノードは node_call*。self に対して private も呼べる。
 *   invoke  呼び先が決まった後、フレームを作って本体に入ること（§6）。
 *   ic      サイトごとのインラインキャッシュ struct korb_inlcache（node.h）: (受け手のクラス, method_serial) → メソッド。
 *           ic->kind が INSTANCE / INSTANCE_VIS（private・protected）/ SMETHOD（クラスが受け手）/ NEW / SEND。
 *           ic->dispatch は呼び先の入口 SD（単純メソッドの node_simple_entry、attr reader）。埋めるのは korb_ic_fill。
 *           ic->cfunc_ok は korb_send_alt の型札での当たり判定（組み込みの受け手の C メソッド、クラスの単純メソッド）。
 *   cc      受け手なし呼び出しのキャッシュ struct korb_callcache（main のトップレベル def 用）。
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
 *    ├ 普通のユーザーオブジェクトで ic->klass が一致 → korb_invoke_entry_ic（node.h, inline）→ 呼び先の入口 SD
 *    └ korb_send_alt（外れ側、全サイトで 1 つ）
 *        ├ 型札で当たり: クラスの単純メソッド → korb_send_simple_hit / 組み込みの受け手の Ruby メソッド →
 *        │              korb_send_entry_hit / 組み込みの受け手の C メソッド → korb_send_cfunc_hit
 *        ├ 特異クラス持ち・組み込みのサブクラスで入口あり → korb_send_klass_hit
 *        └ korb_send_cached: 形ごとの当たり（組み込みの C メソッド、クラスメソッド、Klass.new = korb_new_with_init、
 *            省略可能引数 = korb_invoke_opt、define_method = korb_invoke_dm_simple、attr_writer、kw の既定値、
 *            private / protected = korb_send_ic_dispatch）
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
 *        └ korb_call_impl: 探索（korb_method_lookup）、send / __send__ / public_send は korb_call_send → §5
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
 * 見つけた重なり（この移動では中身を変えていない。整理するならここから）
 *   - C メソッドを呼ぶ並び（korb_cframe_enter → rfn / rbfn → korb_cframe_leave → korb_call_ret_cold）が
 *     korb_send_cached の中に 3 回、korb_send_cfunc_hit と korb_send_cached_full にもある。
 *   - 受け手からキャッシュのクラスを求める処理が korb_send_builtin_klass（node.h）、korb_send_cached、
 *     korb_send_cached_full、korb_call_cached に分かれている。
 *   - 当たりの近道が korb_send_alt / korb_send_cached / korb_send_cached_full の 3 段にあり、同じ種類の当たり
 *     （例: 組み込みの受け手の C メソッド）を複数の段で試している。
 * ============================================================================================ */

/* ====================================================================================================
 * 1. 受け手ありの send（node_send とその仲間）: 入口と当たりの近道
 * ==================================================================================================== */

/* a whole node_send out of line (sdi28): the AOT inline sends' (KORB_SDI_DEFX) plain-send fallback, one copy */
__attribute__((noinline)) RESULT
korb_send_site(CTX *c, korb_value *slots, uint32_t mid, int32_t self_off, uint32_t argv_cnt, struct korb_inlcache *ic,
               struct korb_inlcache *site_ic)
{
    const uint32_t argc = argv_cnt - 1;
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (LIKELY(KORB_OBJECT_P(recv) &&
               !(((const AroObjectHeader *)(uintptr_t)recv)->flags & KORB_FL_HAS_KLASS) &&
               ic->klass == VAL2OBJ(recv)->klass && ic->serial == c->vm->method_serial && ic->dispatch))
        return korb_invoke_entry_ic(c, slots, ic, argc, mid);
    const korb_value caller_self = (self_off == INT32_MIN) ? KORB_UNDEF : slots[self_off];
    return korb_send_alt(c, slots, mid, slots[-(korb_sword_t)argv_cnt - 2], argc, ic, caller_self, site_ic);
}

/* node_send past its instance hit (sdi20): acct46's tag hits — a builtin receiver's C method, a class receiver's
 * simple public method — then korb_send_cached.  One copy for every site. */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_alt(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc,
              struct korb_inlcache *ic, korb_value caller_self, struct korb_inlcache *site_ic)
{
    if (LIKELY(c->vm->send_inl) && LIKELY(ic->serial == c->vm->method_serial) && LIKELY(!c->vm->refinements_active) &&
        ic->cfunc_ok) {
        const korb_value recv = slots[-(korb_sword_t)argc - 1];
        if (ic->cfunc_ok >= 0xFE ? recv == ic->klass : korb_recv_tag_is(recv, ic->cfunc_ok)) {
            if (ic->cfunc_ok == 0xFE) return korb_send_simple_hit(c, slots, mid, flink, argc, ic);
            if (ic->dispatch != NULL) return korb_send_entry_hit(c, slots, ic, argc, mid);   /* a builtin's Ruby method */
            return korb_send_cfunc_hit(c, slots, mid, flink, argc, ic->m);
        }
    }
    if (ic->dispatch != NULL && ic->cfunc_ok == 0) return korb_send_klass_hit(c, slots, mid, flink, argc, ic, caller_self, site_ic);
    return korb_send_cached(c, slots, mid, flink, argc, ic, caller_self, site_ic);
}

/* the class receiver's simple public ISEQ hit, reached from the SD's own check: korb_invoke_simple with its frame here */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_simple_hit(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc, const struct korb_inlcache *ic)
{
    const struct korb_method *const m = ic->m;
    if (m->simple_entry != NULL && argc == (uint32_t)m->params_cnt) {   /* the method's own entry SD (constants folded), as an instance hit */
        korb_id_set(slots - argc, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
        const RESULT r = (*m->simple_entry->head.dispatcher)(c, m->simple_entry, slots);
        if (LIKELY(r.state == KORB_NORMAL)) return r;
        return korb_call_ret_cold(c, r, flink, mid, korb_id_get(slots - argc));
    }
    return korb_invoke_simple(c, slots, ic->m, argc, korb_flink_line(flink), mid, slots[-(korb_sword_t)argc - 1], ic->def_class);
}

/* a builtin receiver's Ruby method hit (korb_send_alt's tag test): korb_invoke_entry_ic out of line, so korb_send_alt's
 * C-method hit keeps its small frame */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_entry_hit(CTX *c, korb_value *slots, const struct korb_inlcache *ic, uint32_t argc, uint32_t mid)
{
    return korb_invoke_entry_ic(c, slots, ic, argc, mid);
}

/* A class / module receiver's cached public simple method (liquid-il's `_H.oa(...)`, 1.2M per
 * iteration) goes straight to its body: in korb_send_cached_full the hit was tested only after
 * the instance / send-family cascade, inside a frame big enough to cost more than the call. */
/* EXPERIMENT acct46: the C-method hit, reached from the SD's own check (node_send): its own frame holds framed /
 * saved / flink / mid across the method.  6 arguments: no stack slot. */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_cfunc_hit(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc, const struct korb_method *m)
{
    korb_value *const cbase = &slots[-(korb_sword_t)argc];
    const bool framed = KORB_FLINK_FRAMED(flink);
    const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, cbase, m) : 0;
    const RESULT r = m->uses_block
        ? m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), NULL, NULL, NULL)
        : m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
    if (LIKELY(framed)) korb_cframe_leave(c, saved);
    if (LIKELY(r.state == KORB_NORMAL)) return r;
    return korb_call_ret_cold(c, r, flink, mid, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
}

/* korb_send_alt's miss with an entry in the cache: a receiver with a singleton class or a builtin subclass's
 * (ActiveSupport::Logger, HashWithIndifferentAccess) whose dispatch class is the cached one goes straight to the entry,
 * without korb_send_cached's cascade; anything else takes korb_send_cached */
__attribute__((noinline, no_stack_protector)) RESULT
korb_send_klass_hit(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc,
                    struct korb_inlcache *ic, korb_value caller_self, struct korb_inlcache *site_ic)
{
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (AROH_IS_GC_OBJECT(recv) && (((const AroObjectHeader *)(uintptr_t)recv)->flags & KORB_FL_HAS_KLASS) &&
        ic->kind == KORB_IC_INSTANCE && ic->serial == c->vm->method_serial && LIKELY(!c->vm->refinements_active) &&
        LIKELY(c->vm->send_inl) && korb_dispatch_class(c, recv) == ic->klass)
        return korb_invoke_entry_ic(c, slots, ic, argc, mid);
    return korb_send_cached(c, slots, mid, flink, argc, ic, caller_self, site_ic);
}

__attribute__((no_stack_protector)) RESULT
korb_send_cached(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc,
                 struct korb_inlcache *ic, korb_value caller_self, struct korb_inlcache *site_ic)
{
    const korb_value recv = slots[-(korb_sword_t)argc - 1];
    /* a builtin receiver (String / Array / Hash / Integer / nil ...) whose instance cache holds a C method: call it
     * before the class-receiver / new / user-object cases below, which it would only fall through (Hash#delete:
     * this function was 22% of the call) */
    if (LIKELY(ic->kind == KORB_IC_INSTANCE) && ic->serial == c->vm->method_serial && ic->m != NULL) {
        const struct korb_method *const m = ic->m;
        if (m->kind == KORB_METHOD_CFUNC && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc) &&
            ic->klass != KORB_NIL && ic->klass == korb_send_builtin_klass(c->vm, recv) && !korb_site_refined(c)) {
            korb_value *const cbase = &slots[-(korb_sword_t)argc];
            const bool framed = KORB_FLINK_FRAMED(flink);
            const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, cbase, m) : 0;
            const RESULT r = m->uses_block   /* a block-taking builtin (Hash#delete / #fetch): called without one */
                ? m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), NULL, NULL, NULL)
                : m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
            if (LIKELY(framed)) korb_cframe_leave(c, saved);
            if (LIKELY(r.state == KORB_NORMAL)) return r;
            return korb_call_ret_cold(c, r, flink, mid, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
        }
    }
    if (KORB_CLASS_P(recv) && LIKELY(ic->kind == KORB_IC_SMETHOD && ic->serial == c->vm->method_serial && ic->klass == recv)) {
        struct korb_method *const m = ic->m;
        if (LIKELY(m->kind == KORB_METHOD_ISEQ && m->is_simple && m->visibility == 0 && !c->vm->refinements_active))
            return korb_send_simple_hit(c, slots, mid, flink, argc, ic);
        if (m->kind == KORB_METHOD_ATTR_R && argc == 0 && m->visibility == 0 && !c->vm->refinements_active)   /* class << self; attr_reader */
            return RESULT_OK(korb_ivar_get(c, recv, ID2SYM(m->attr_ivar)));
        /* a class's public C method (Thread.current, Time.now, ...: railsbench 525k per iteration went through
         * korb_send_cached_full and korb_dispatch_method): call it here, as the full send's instance hit does */
        if (m->kind == KORB_METHOD_CFUNC && !m->uses_block && m->visibility == 0 && !c->vm->refinements_active &&
            (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
            korb_value *const cbase = &slots[-(korb_sword_t)argc];
            const bool framed = KORB_FLINK_FRAMED(flink);
            const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, cbase, m) : 0;
            const RESULT r = m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
            if (LIKELY(framed)) korb_cframe_leave(c, saved);
            if (LIKELY(r.state == KORB_NORMAL)) return r;
            return korb_call_ret_cold(c, r, flink, mid, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
        }
        /* any other public kind (an ISEQ with optional / keyword params or `super`, a define_method'd one):
         * what korb_send_cached_full's SMETHOD hit does, without its cascade (railsbench: ERB::Util's
         * prepended html_escape 41k, Process.clock_gettime 18k an iteration went there) */
        if (m->visibility == 0 && !c->vm->refinements_active)
            return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, ic->def_class, NULL, NULL, NULL,
                                        KORB_FLINK_FRAMED(flink));
    } else if (KORB_CLASS_P(recv) && ic->kind == KORB_IC_NEW && ic->serial == c->vm->method_serial && ic->klass == recv &&
               mid == c->vm->mid_new && !c->vm->refinements_active && korb_class_new_kind(c, recv) == 1) {   /* psych: 2M per load */
        return korb_new_with_init(c, slots, flink, argc, ic->m, ic->def_class, recv, KORB_FLINK_FRAMED(flink));
    } else if (KORB_OBJECT_P(recv) && !(((const AroObjectHeader *)(uintptr_t)recv)->flags & KORB_FL_HAS_KLASS) &&
               ic->kind == KORB_IC_INSTANCE && ic->serial == c->vm->method_serial && ic->klass == VAL2OBJ(recv)->klass &&
               ic->m != NULL && !c->vm->refinements_active) {
        struct korb_method *const m = ic->m;
        if (korb_opt_call_p(m, argc))                    /* `o.m(a)` of `def m(a, b = 1)` */
            return korb_invoke_opt(c, slots, m, argc, korb_flink_line(flink), mid);
        if (m->kind == KORB_METHOD_DM && c->def_definee == KORB_NIL && korb_dm_simple_p(VAL2PROC(m->dm_proc)->iseq, argc))
            return korb_invoke_dm_simple(c, slots, m, argc, mid, flink);   /* `define_method(:m) { |a| ... }` */
        if (m->kind == KORB_METHOD_ATTR_W && argc == 1)   /* psych's node.start_line = ...: 4 x 180k per load */
            return korb_attr_write(c, slots, m, korb_flink_line(flink));
        /* `o.m(a)` of `def m(a, k: 1)`: no keywords to bind but the defaults (liquid's find_variable: 34k per iteration) */
        if (m->kind == KORB_METHOD_ISEQ && m->kw_info != NULL && korb_kw_fast_eligible(m) && !(argc != 0 && korb_kwargs_hash_p(slots[-1])))
            return korb_invoke_kw_simple(c, slots, m, argc, NULL, 0, korb_flink_line(flink), mid, recv, ic->def_class);
    }
    if (!KORB_CLASS_P(recv) && (ic->kind == KORB_IC_INSTANCE || ic->kind == KORB_IC_INSTANCE_VIS) &&
        ic->serial == c->vm->method_serial && ic->m != NULL && ic->klass != KORB_NIL && !korb_site_refined(c)) {
        /* any other receiver with a public instance hit: a plain builtin (Proc#call, String#to_liquid: 75k per
         * iteration in liquid), a builtin subclass's or singleton-classed object, Thread (`Thread.current[:k]`) —
         * korb_send_cached_full would find the same class after its class-receiver / send-family cascade */
        korb_value kl = korb_send_builtin_klass(c->vm, recv);
        if (kl == KORB_NIL && AROH_IS_GC_OBJECT(recv))
            kl = (KORB_OBJECT_P(recv) && !(((const AroObjectHeader *)(uintptr_t)recv)->flags & KORB_FL_HAS_KLASS))
                     ? VAL2OBJ(recv)->klass : korb_dispatch_class(c, recv);
        if (ic->klass == kl) {
            if (ic->dispatch != NULL) return korb_invoke_entry_ic(c, slots, ic, argc, mid);
            struct korb_method *const m = ic->m;
            if (m->kind == KORB_METHOD_CFUNC && ic->kind == KORB_IC_INSTANCE && (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
                korb_value *const cbase = &slots[-(korb_sword_t)argc];
                const bool framed = KORB_FLINK_FRAMED(flink);
                const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, cbase, m) : 0;
                const RESULT r = m->uses_block ? m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), NULL, NULL, NULL)
                                               : m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
                if (LIKELY(framed)) korb_cframe_leave(c, saved);
                if (LIKELY(r.state == KORB_NORMAL)) return r;
                return korb_call_ret_cold(c, r, flink, mid, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
            }
            /* any other kind, and a private / protected one (InheritableOptions#_get: 33k an iteration): the
             * instance hit korb_send_cached_full would reach after its cascade */
            return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
        }
    }
    return korb_send_cached_full(c, slots, mid, flink, argc, ic, caller_self, site_ic);
}

/* What to do after an instance-kind ic hit (the check itself is
 * KORB_IC_INSTANCE_HIT).  Split out so korb_send_cached can test the cache both
 * before and after the class-receiver / send-family cascade. */
static inline RESULT
korb_send_ic_dispatch(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc,
                 struct korb_inlcache *ic, korb_value recv, korb_value caller_self)
{
    const bool framed = KORB_FLINK_FRAMED(flink);
    if (LIKELY(ic->dispatch)) return korb_invoke_entry_ic(c, slots, ic, argc, mid);
    const uint32_t line = korb_flink_line(flink);
    struct korb_method *const m = ic->m;
    if (UNLIKELY(ic->kind == KORB_IC_INSTANCE_VIS && caller_self != KORB_UNDEF)) {   /* cached private/protected — guard the cached entry (no re-lookup) */
        bool mm_handled = false;
        const RESULT vr = korb_check_call_vis(c, slots, m, mid, line, recv, caller_self, ic->def_class, argc, &mm_handled,
                                              korb_flink_site_link(flink, slots - (korb_sword_t)argc - 3));
        if (mm_handled || vr.state != KORB_NORMAL) return vr;
    }
    if (LIKELY(m->kind == KORB_METHOD_ISEQ && m->is_simple))   /* hot path: inlines invoke_simple, skips dispatch_method PLT */
        return korb_invoke_simple(c, slots, m, argc, line, mid, recv, ic->def_class);
    if (m->kind == KORB_METHOD_ATTR_R) {                        /* attr/struct reader: inline ivar load, skip dispatch_method PLT */
        if (UNLIKELY(argc != 0)) return korb_raise_attr_arity(c, slots, line, argc);
        return RESULT_OK(korb_ivar_get(c, recv, ID2SYM(m->attr_ivar)));
    }
    if (m->kind == KORB_METHOD_CFUNC &&                         /* builtin (Array#<</[], String#.., Proc#call) — inline the CFUNC call, skip dispatch_method */
        LIKELY(m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
        korb_value *const cbase = &slots[-(korb_sword_t)argc];
        const korb_flink_t saved = framed ? korb_cframe_enter(c, cbase, m) : 0;
        RESULT r = m->uses_block ? m->rbfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc), NULL, NULL, NULL)   /* no block at this site */
                                 : m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
        if (framed) korb_cframe_leave(c, saved);
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
        return r;
    }
    return korb_dispatch_method(c, slots, m, mid, line, argc, ic->def_class, NULL, NULL, NULL, framed);
}

static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_cached_full(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, uint32_t argc,
                      struct korb_inlcache *ic, korb_value caller_self, struct korb_inlcache *site_ic)
{
    struct korb_vm *const vm = c->vm;
    const bool framed = KORB_FLINK_FRAMED(flink);   /* node_shl stages flush: no header to mark */
    korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (UNLIKELY(vm->refinements_active) && c->refinements != KORB_NIL) {   /* refined receiver dispatch (only under `using`) */
        RESULT rr;
        if (korb_refined_dispatch(c, slots, mid, korb_flink_line(flink), argc, recv, NULL, NULL, NULL, &rr, framed, caller_self)) return rr;
        recv = slots[-(korb_sword_t)argc - 1];          /* not handled: it may still have run Ruby (as in korb_send_impl) */
    }
    /* Receiver → class for the common shapes (plain user instance, fixnum, flonum,
     * plain Array/String/Hash) and the ic check come first: a hot builtin send
     * pays only this before the cached cfunc call, not the class-receiver /
     * send-family cascade below. */
    korb_value klass = KORB_NIL;
    if (LIKELY(KORB_OBJECT_P(recv) &&
               !(((const AroObjectHeader *)(uintptr_t)recv)->flags & KORB_FL_HAS_KLASS))) {
        klass = VAL2OBJ(recv)->klass;                        /* NIL for main → korb_dispatch_class below */
    } else if (FIXNUM_P(recv)) {
        klass = korb_builtin_class_obj(vm, KORB_C_INTEGER);
    } else if (FLONUM_P(recv)) {
        klass = korb_builtin_class_obj(vm, KORB_C_FLOAT);
    } else if (AROH_IS_GC_OBJECT(recv) &&
               !(((const AroObjectHeader *)(uintptr_t)recv)->flags & KORB_FL_HAS_KLASS) &&
               (KORB_OBJ_TYPE(recv) == KORB_OBJ_ARRAY || KORB_OBJ_TYPE(recv) == KORB_OBJ_STRING ||
                KORB_OBJ_TYPE(recv) == KORB_OBJ_HASH)) {
        klass = korb_builtin_class_obj(vm, KORB_OBJ_TYPE(recv) == KORB_OBJ_ARRAY ? KORB_C_ARRAY
                                         : KORB_OBJ_TYPE(recv) == KORB_OBJ_STRING ? KORB_C_STRING : KORB_C_HASH);
    }
    if (LIKELY(klass != KORB_NIL && ic->kind == KORB_IC_INSTANCE &&
               ic->serial == vm->method_serial && ic->klass == klass)) {
        /* public instance hit: entry dispatch or the cfunc call inline (no extra
         * call level — that is what a builtin-receiver send pays here per call) */
        if (LIKELY(ic->dispatch)) return korb_invoke_entry_ic(c, slots, ic, argc, mid);
        const struct korb_method *const m = ic->m;
        if (LIKELY(m->kind == KORB_METHOD_CFUNC && !m->uses_block &&
                   (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc))) {
            korb_value *const cbase = &slots[-(korb_sword_t)argc];
            const korb_flink_t saved = LIKELY(framed) ? korb_cframe_enter(c, cbase, m) : 0;
            const RESULT r = m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
            if (LIKELY(framed)) korb_cframe_leave(c, saved);
            if (LIKELY(r.state == KORB_NORMAL)) return r;
            return korb_call_ret_cold(c, r, korb_flink_line(flink), mid, (korb_value)((uintptr_t)m | KORB_FID_CFUNC));
        }
        return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
    }
    if (klass != KORB_NIL && KORB_IC_INSTANCE_HIT(ic, vm, klass))   /* INSTANCE_VIS (private/protected, guarded) */
        return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
    /* `obj.send(:m, ...)` / `obj.public_send(:m, ...)` on a plain receiver: drop the name
     * and dispatch here (the receiver stays at base[-1], so the window's header cells
     * still fit).  korb_send_impl re-staged the window and re-resolved per call; psych's
     * visitor does ~2M public_send per load.  public_send takes public methods only. */
    if (UNLIKELY(mid == vm->mid_send || mid == vm->mid___send__ || mid == vm->mid_public_send) &&
        klass != KORB_NIL && argc >= 1 && SYMBOL_P(slots[-(korb_sword_t)argc]) && !vm->refinements_active &&
        !korb_send_user_p(vm, klass, mid) && !(vm->send_undef_cnt != 0 && korb_method_undefed_p(c->vm, klass, mid))) {
        const uint32_t rmid = SYM2ID(slots[-(korb_sword_t)argc]);
        korb_value def_class = KORB_NIL;
        struct korb_method *m;
        if (ic->kind == KORB_IC_SEND && ic->serial == vm->method_serial && ic->klass == klass && ic->smid == rmid) {
            m = ic->m; def_class = ic->def_class;   /* the site's last (class, name): no table lookup */
        } else {
            m = korb_mcache_find(vm, klass, rmid, &def_class);
            if (m != NULL && (m->kind == KORB_METHOD_ISEQ || (m->kind == KORB_METHOD_CFUNC && !m->uses_block)) &&
                (mid != vm->mid_public_send || m->visibility == 0) &&
                rmid != vm->mid_send && rmid != vm->mid___send__ && rmid != vm->mid_public_send) {
                ic = korb_ic_fill_site(c, site_ic, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_SEND, UINT32_MAX, mid, rmid);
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
    /* class receivers (Klass.new / Fiber.yield / Struct / class methods) and the
     * send/__send__/public_send family need korb_send_impl's special handling. */
    if (UNLIKELY(KORB_CLASS_P(recv) ||
                 mid == vm->mid_send || mid == vm->mid___send__ || mid == vm->mid_public_send)) {
        /* hot path: Klass.new of a plain user class → alloc + cached initialize,
         * skipping korb_send_impl's long mid_new special-case cascade and the
         * uncached korb_class_find_method(initialize) it does on every call. */
        if (mid == vm->mid_new && KORB_CLASS_P(recv) && !(vm->trace_mask & KORB_TRE_CFUNCS) && korb_class_new_kind(c, recv) == 1) {
            struct korb_method *init;
            korb_value idef;
            if (LIKELY(ic->kind == KORB_IC_NEW && ic->serial == vm->method_serial && ic->klass == recv)) {
                init = ic->m; idef = ic->def_class;
            } else {
                idef = KORB_NIL;
                init = korb_class_find_method(recv, vm->mid_initialize, &idef);
                ic = korb_ic_fill_site(c, site_ic, ic, UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) ? 0u : korb_ic_serial(c, vm->mid_initialize),
                                       recv, init, idef, KORB_IC_NEW, argc, mid, 0);
                korb_mid_looked(vm, mid);
            }
            return korb_new_with_init(c, slots, flink, argc, init, idef, recv, framed);
        }
        /* class/module singleton-method call (e.g. Math.sqrt, a user class
         * method) — cache the resolved method keyed on the receiver class,
         * skipping korb_send_impl's special-case cascade + mcache hash.  yield
         * keeps its builtin special case (Fiber.yield); a `[]` found in a table is
         * always a user `def self.[]` (Array[] / Hash[] / Set[] have no entry and
         * miss below); the send family and .new were handled above. */
        if (LIKELY(KORB_CLASS_P(recv) && mid != vm->mid_yield)) {
            if (LIKELY(ic->kind == KORB_IC_SMETHOD && ic->serial == vm->method_serial && ic->klass == recv)) {
                if (UNLIKELY(ic->m->visibility != 0 && caller_self != KORB_UNDEF)) {   /* private_class_method guard */
                    bool mm_handled = false;
                    const RESULT vr = korb_check_call_vis(c, slots, ic->m, mid, korb_flink_line(flink), recv, caller_self, ic->def_class, argc, &mm_handled,
                                                          korb_flink_site_link(flink, slots - (korb_sword_t)argc - 3));
                    if (mm_handled || vr.state != KORB_NORMAL) return vr;
                }
                return korb_dispatch_method(c, slots, ic->m, mid, korb_flink_line(flink), argc, ic->def_class, NULL, NULL, NULL, framed);
            }
            const korb_value start_cls = korb_dispatch_class(c, recv);
            korb_value def_class = KORB_NIL;
            struct korb_method *const m =
                KORB_CLASS_P(start_cls) ? korb_mcache_find(vm, start_cls, mid, &def_class) : NULL;
            if (LIKELY(m != NULL)) {
                if (UNLIKELY(m->visibility != 0 && caller_self != KORB_UNDEF)) {   /* private_class_method guard */
                    bool mm_handled = false;
                    const RESULT vr = korb_check_call_vis(c, slots, m, mid, korb_flink_line(flink), recv, caller_self, def_class, argc, &mm_handled,
                                                          korb_flink_site_link(flink, slots - (korb_sword_t)argc - 3));
                    if (mm_handled || vr.state != KORB_NORMAL) return vr;
                }
                ic = korb_ic_fill_site(c, site_ic, ic, korb_ic_serial(c, mid), recv, m, def_class, KORB_IC_SMETHOD, argc, mid, 0);
                return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL, framed);
            }
            /* miss (method_missing / NoMethodError) → korb_send_impl formats it */
        }
        { korb_flink_stage(c, flink, slots - (korb_sword_t)argc - 3); return korb_send_impl(c, slots, mid, korb_flink_line(flink), argc, NULL, NULL, NULL); }
    }

    if (klass == KORB_NIL) {                             /* main / singleton override / exception / … */
        klass = korb_dispatch_class(c, recv);
        if (KORB_IC_INSTANCE_HIT(ic, vm, klass))
            return korb_send_ic_dispatch(c, slots, mid, flink, argc, ic, recv, caller_self);
    }
    korb_value def_class = KORB_NIL;
    struct korb_method *const m =
        KORB_CLASS_P(klass) ? korb_mcache_find(vm, klass, mid, &def_class) : NULL;
    if (UNLIKELY(m == NULL))   /* NoMethodError (rare) or a top-level def — korb_send_impl_vis formats/raises/guards */
        { korb_flink_stage(c, flink, slots - (korb_sword_t)argc - 3); return korb_send_impl_vis(c, slots, mid, korb_flink_line(flink), argc, NULL, NULL, NULL, caller_self); }
    if (UNLIKELY(m->visibility != 0)) {   /* private/protected: cache as _VIS (resolved) — node_send's inline fast path won't match it, so it always routes here to be guarded */
        ic = korb_ic_fill_site(c, site_ic, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE_VIS, argc, mid, 0);
        if (caller_self != KORB_UNDEF) {
            bool mm_handled = false;
            const RESULT vr = korb_check_call_vis(c, slots, m, mid, korb_flink_line(flink), recv, caller_self, def_class, argc, &mm_handled,
                                                          korb_flink_site_link(flink, slots - (korb_sword_t)argc - 3));
            if (mm_handled || vr.state != KORB_NORMAL) return vr;
        }
        return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL, framed);
    }
    ic = korb_ic_fill_site(c, site_ic, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, argc, mid, 0);   /* the 9th fill site, missed at first: it wrote shared caches with another key */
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
        const uint32_t mm_mid = korb_intern_lit(c->vm, "method_missing", 14);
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
            c->mm_vis_mid = mid; c->mm_vis = m->visibility;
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
korb_new_with_init(CTX *c, korb_value *slots, korb_value flink, uint32_t argc, struct korb_method *init,
                   korb_value idef, korb_value recv, bool framed)
{
    struct korb_vm *const vm = c->vm;
    const korb_value obj = UNWRAP(korb_obj_new(c, slots, recv));   /* may GC (bumps serial → next call re-resolves) */
    if (init) {
        korb_value *const base = slots - argc;
        if (LIKELY(init->is_simple)) {     /* fixed-arity initialize → streamlined invoke (skips kw/opt/rest handling) */
            base[-1] = obj;                /* stage obj as self at the frame's bottom header */
            const RESULT ir = korb_invoke_simple(c, slots, init, argc, korb_flink_line(flink), vm->mid_initialize, obj, idef);
            if (UNLIKELY(ir.state != KORB_NORMAL)) return ir;   /* a raise, or return/throw/break aimed further out */
            return RESULT_OK(base[-1]);    /* the (possibly moved) obj */
        }
        base[-1] = obj;                    /* stage obj as self at recv_slot (slots[-argc-1]) */
        if (korb_opt_call_p(init, argc) && LIKELY(!vm->refinements_active)) {   /* psych's Node#initialize: 1.9M per load */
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
 * korb_send_impl's bespoke handling. */
static uint8_t korb_class_new_kind(CTX *const c, const korb_value cls) {
    struct korb_vm *const vm = c->vm;
    KorbClass *const k = VAL2CLASS(cls);
    if (LIKELY(k->new_kind != 0 && k->new_kind_serial == vm->method_serial)) return k->new_kind;
    uint8_t kind = 1;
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
            base == KORB_C_THREAD || base == KORB_C_MUTEX || base == KORB_C_CONDVAR) kind = 2;   /* subclass → real payload */
        else   /* a Struct-derived class with no members of its own (`class X < Struct`)
                * acts as a factory (X.new(...) → new struct class), not an instance */
            for (korb_value sc = cls; KORB_CLASS_P(sc); sc = VAL2CLASS(sc)->superclass)
                if (sc == korb_const_get(vm, vm->name_struct)) { kind = 2; break; }
    }
    if (kind == 1 && (UNLIKELY(korb_new_undefined_p(c, cls)) || (UNLIKELY(vm->new_undef_cnt != 0) &&
                                                         korb_method_undefed_p(c->vm, korb_dispatch_class(c, cls), vm->mid_new))))
        kind = 2;                                      /* `undef_method :new` / no_new: the slow path raises */
    if (kind == 1) {   /* a user/builtin `new` singleton method (def self.new / Time.new) overrides the default allocator → route to the smethod path */
        const korb_value sing = korb_dispatch_class(c, cls);
        korb_value mdef = KORB_NIL;
        if (KORB_CLASS_P(sing) && korb_class_find_method(sing, vm->mid_new, &mdef) != NULL)
            kind = 2;
    }
    k->new_kind = kind;
    korb_mid_looked(vm, vm->mid_new);
    k->new_kind_serial = vm->method_serial;
    return kind;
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
korb_invoke_dm_simple(CTX *c, korb_value *slots, struct korb_method *m, uint32_t argc, uint32_t mid, korb_value flink)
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
    if ((r.state == KORB_BREAK && c->break_blk == NULL) || r.state == KORB_RETURN) { r.state = KORB_NORMAL; c->return_target = NULL; return r; }   /* no caller block: as korb_dispatch_method */
    if (r.state == KORB_RAISE && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), korb_flink_line(flink), mid, m);
    return r;
}

/* a resolved simple method's own entry, from a frame staged with its header ([identity, link, EP, self, args]):
 * what korb_send_simple_hit does for a cache hit, for the generic send's mcache hit */
static __attribute__((noinline, no_stack_protector)) RESULT
korb_send_entry_direct(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t argc, uint32_t mid)
{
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
    /* a class receiver (`Klass[k]`, a user `def self.[]`: railsbench 95k per iteration) keys the cache on
     * the class itself, as korb_send_cached does; Array[] / Hash[] / Set[] have no table entry and miss */
    const bool cls = KORB_CLASS_P(recv);
    const enum korb_ic_kind kind = cls ? KORB_IC_SMETHOD : KORB_IC_INSTANCE;
    const korb_value key = cls ? recv : (KORB_OBJECT_P(recv) && VAL2OBJ(recv)->klass != KORB_NIL) ? korb_obj_dispatch_klass(vm, recv)
                                                                                                   : korb_dispatch_class(c, recv);
    if (!KORB_CLASS_P(key)) return false;
    struct korb_method *m;
    korb_value def;
    if (ic->kind == kind && ic->serial == vm->method_serial && ic->klass == key) {
        m = ic->m; def = ic->def_class;
    } else {
        const korb_value start = cls ? korb_dispatch_class(c, recv) : key;
        if (!KORB_CLASS_P(start)) return false;
        def = KORB_NIL;
        m = korb_mcache_find(vm, start, mid, &def);
        if (m == NULL || m->visibility != 0) return false;
        korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), key, m, def, kind, UINT32_MAX);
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
    /* a simple method's own entry, as a send-site hit does (not through the ic: an SMETHOD key equals the
     * class's instances' klass, which the SD fast paths compare without the kind) */
    if (m->simple_entry != NULL && m->kind == KORB_METHOD_ISEQ && argc == (uint32_t)m->params_cnt && LIKELY(!vm->refinements_active)) {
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

/* `recv.m(pos..., k: v...)` (literal symbol keys): the receiver form of korb_call_kw.
 * A public Ruby method found through the site's cache binds the keywords straight
 * to slots; everything else (private / protected, C methods, misses, refined
 * sites, the send family) builds the kwargs Hash and takes the cached send.  The
 * Hash was built on every call before (a kwargs call was 15x YJIT). */
RESULT
korb_send_kw(CTX *c, korb_value *slots, uint32_t mid, korb_value flink, struct korb_inlcache *ic,
             uint32_t pos_argc, const uint32_t *kw_syms, uint32_t kw_argc, korb_value caller_self)
{
    struct korb_vm *const vm = c->vm;
    const uint32_t line = korb_flink_line(flink);
    korb_value *const base = slots - (pos_argc + kw_argc);
    const korb_value recv = base[-1];
    if (LIKELY(!korb_site_refined(c) && !KORB_CLASS_P(recv) &&
               mid != vm->mid_send && mid != vm->mid___send__ && mid != vm->mid_public_send)) {
        const korb_value klass = KORB_OBJECT_P(recv) ? korb_obj_dispatch_klass(vm, recv) : korb_dispatch_class(c, recv);
        if (LIKELY(KORB_CLASS_P(klass))) {
            struct korb_method *m;
            korb_value def_class;
            if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->serial == vm->method_serial && ic->klass == klass)) {
                m = ic->m; def_class = ic->def_class;
            } else {
                def_class = KORB_NIL;
                m = korb_mcache_find(vm, klass, mid, &def_class);
                /* only what this path takes: the fallback's korb_send_cached shares the ic, and reads
                 * an INSTANCE hit as a public, present method */
                if (m != NULL && m->kind == KORB_METHOD_ISEQ && m->visibility == 0)
                    korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, UINT32_MAX);   /* argc differs: no entry fast path */
            }
            if (m != NULL && m->kind == KORB_METHOD_ISEQ && m->visibility == 0) {
                const struct korb_kw_info *const mkw = (const struct korb_kw_info *)m->kw_info;
                if (UNLIKELY(mkw != NULL && mkw->kwrest_slot == -3))   /* `**nil`: keyword syntax is refused outright */
                    return korb_raise(c, base, KORB_E_ARGUMENT, line, "no keywords accepted");
                if (LIKELY(korb_kw_fast_eligible(m) && kw_argc <= 64)) {
                    if (korb_kw_dense_call_p(c, m, mkw, pos_argc, kw_syms, kw_argc))
                        return korb_invoke_kw_dense(c, slots, m, pos_argc + kw_argc, line, mid);
                    return korb_invoke_kw_simple(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, recv, def_class);
                }
                return korb_invoke_kw_viahash(c, slots, m, pos_argc, kw_syms, kw_argc, line, mid, recv, def_class);
            }
        }
    }
    /* `Klass.new(k: v)` of a plain class whose cached Ruby #initialize binds keywords directly: allocate and
     * bind them as `o.initialize(k: v)` would, without the kwargs Hash (railsbench's ActiveModel-style
     * constructors; the Hash, the generic invoke and its lookups cost 300 instructions over CRuby) */
    if (KORB_CLASS_P(recv) && mid == vm->mid_new && ic->kind == KORB_IC_NEW && ic->serial == vm->method_serial &&
        ic->klass == recv && ic->m != NULL && !korb_site_refined(c) && korb_class_new_kind(c, recv) == 1) {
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
    korb_value *const cur = slots;                   /* materialize the kwargs Hash (as korb_call_kw) */
    cur[0] = caller_self;                            /* parked: the Hash moves it (a protected call's check reads it) */
    cur[1] = UNWRAP(korb_hash_new(c, cur + 1, kw_argc));
    korb_ref h = KORB_REF_AT(&cur[1]);
    for (uint32_t p = 0; p < kw_argc; p++) {
        cur[2] = ID2SYM(kw_syms[p]); cur[3] = base[pos_argc + p];
        CHECK(korb_hash_set(c, cur + 4, h, KORB_REF_AT(&cur[2]), cur[3]));
    }
    base[pos_argc] = KORB_REF_GET(h);
    ((AroObjectHeader *)(uintptr_t)base[pos_argc])->flags |= KORB_FL_KWARGS;   /* written as keywords */
    const korb_value cs = cur[0];                    /* before the callee window, which may reuse the cell */
    return korb_send_cached(c, base + pos_argc + 1, mid, flink, pos_argc + 1, ic, cs, NULL);
}

RESULT
korb_send_blk_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                 uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_value flink,
                 korb_value caller_self, struct korb_inlcache *ic)
{
    return korb_send_blk_ic_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, ic, true);
}

/* `recv.m(args, &blk)` where blk is the method's own block parameter, never read otherwise: the trio the
 * method received goes on as is (CRuby's block param proxy) — no Proc, no escaped env.  Its break is not
 * this call's (node_send_blkfwd). */
RESULT
korb_send_blk_fwd(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                  uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_value flink,
                  korb_value caller_self, struct korb_inlcache *ic)
{
    return korb_send_blk_ic_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, ic, false);
}

static inline __attribute__((always_inline)) RESULT
korb_send_blk_ic_x(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                   uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_value flink,
                   korb_value caller_self, struct korb_inlcache *ic, const bool own)
{
    struct korb_vm *const vm = c->vm;
    korb_value recv = slots[-(korb_sword_t)argc - 1];
    if (LIKELY(flink != 0 && !korb_site_refined(c) && !KORB_CLASS_P(recv) &&
               mid != vm->mid_send && mid != vm->mid___send__ && mid != vm->mid_public_send)) {
        korb_value klass = KORB_OBJECT_P(recv) ? korb_obj_dispatch_klass(vm, recv) : korb_send_builtin_klass(vm, recv);
        if (UNLIKELY(klass == KORB_NIL)) klass = korb_dispatch_class(c, recv);   /* a singleton / subclass / other builtin */
        if (LIKELY(KORB_CLASS_P(klass))) {
            struct korb_method *m;
            korb_value def_class;
            if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->serial == vm->method_serial && ic->klass == klass)) {
                m = ic->m; def_class = ic->def_class;
            } else {
                if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS))   /* C methods traced: korb_dispatch_method fires them */
                    return korb_send_blk_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, own);
                def_class = KORB_NIL;
                m = korb_mcache_find(vm, klass, mid, &def_class);
                korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, UINT32_MAX);   /* no entry fast path: a block call never takes it */
                if (UNLIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ && m->blk_unused) && (block != NULL || captured_self != NULL || !own)) {
                    korb_unused_block_warn(c, slots, m, mid, line, argc, (!own || block == NULL || def_env == KORB_BLK_FWD) ? KORB_UB_BLOCKARG : 0u,
                                           own && korb_blk_passed(block, def_env, captured_self), &def_class);
                    recv = slots[-(korb_sword_t)argc - 1];   /* the warning may GC */
                }
                /* !own (`&blk` passing the method's own block on): CRuby fills that cache on the site's first call,
                 * usually one without a block, and never warns after; so never here (a false warning breaks the
                 * "no warnings" checks of test suites) */
            }
            if (m != NULL && m->visibility == 0 &&
                (m->kind == KORB_METHOD_ISEQ || (m->kind == KORB_METHOD_CFUNC && m->uses_block))) {
                /* the @framehdr window already holds the link at base[-3] (koruby_gen): no carry to stage,
                 * which only the full send's re-staged window consumes.  An ISEQ skips korb_dispatch_method's
                 * switch (its ISEQ arm, one call level less on every block call). */
                RESULT r = m->kind != KORB_METHOD_ISEQ
                    ? korb_blk_cfunc_call(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self)
                    : (m->is_simple && LIKELY(!vm->refinements_active))
                    ? korb_invoke_simple(c, slots, m, argc, line, mid, recv, def_class)
                    : (m->simple_blk && argc == (uint32_t)m->params_cnt && LIKELY(!vm->refinements_active))
                    ? korb_invoke_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self))
                    : korb_invoke_method(c, slots, m, argc, line, mid, recv, def_class, block, def_env, KORB_CSELF_VAL(captured_self));
                if (own && r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) r.state = KORB_NORMAL;
                if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
                    return korb_raise_break_lje(c, slots, r.value);
                return r;
            }
        }
    }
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

RESULT
korb_send_blk(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
              uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_value flink,
              korb_value caller_self)
{
    return korb_send_blk_x(c, slots, mid, line, argc, block, def_env, captured_self, flink, caller_self, true);
}

/* `own`: this site wrote the block, so a `break` from it ends this call.  A block the method received
 * and passes on as is (node_send_blkfwd) belongs to whoever wrote it: its break passes through. */
static RESULT
korb_send_blk_x(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                uint32_t argc, NODE *block, korb_value *def_env, korb_value *captured_self, korb_value flink,
                korb_value caller_self, const bool own)
{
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

__attribute__((no_stack_protector)) RESULT
korb_call_cached(CTX *c, korb_value *slots, uint32_t mid, korb_value flink,
                 struct korb_callcache *cc, struct korb_inlcache *ic,
                 uint32_t argc, korb_value self, const NODE *site, struct korb_inlcache *site_ic)
{
    struct korb_vm *const vm = c->vm;
    if (UNLIKELY(vm->refinements_active) && c->refinements != KORB_NIL) {   /* refined implicit-self call (only under `using`) */
        RESULT rr;
        if (korb_refined_call(c, slots, mid, korb_flink_line(flink), argc, self, &rr)) return rr;
    }
    /* main's top-level def (fib): its singleton class is cached in top_sclass, so skip the dispatch-class lookup */
    if (self == vm->top_self && vm->top_sclass != 0 && ic->serial == vm->method_serial && ic->klass == vm->top_sclass &&
        ic->m == NULL && ic->kind == KORB_IC_INSTANCE && cc->serial == vm->method_serial && cc->dispatch)
        return korb_invoke_entry_cc(c, slots, cc, argc, mid);
    if (LIKELY(KORB_OBJECT_P(self))) {
        /* A receiverless call still dispatches through the object's SINGLETON
         * class when it has one (`def obj.m` / `obj.extend`), so key the cache on
         * the dispatch class, not on the stored ->klass. */
        const korb_value klass = UNLIKELY(((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_HAS_KLASS)
                          ? korb_dispatch_class(c, self) : VAL2OBJ(self)->klass;
        if (LIKELY(klass != KORB_NIL)) {              /* user-instance self-call (inline cache) */
            struct korb_method *m;
            korb_value def_class;
            /* kind: a class self fills this site keyed on itself (SMETHOD), equal to its instances' klass */
            if (LIKELY(ic->serial == vm->method_serial && ic->klass == klass && ic->kind == KORB_IC_INSTANCE)) {
                if (LIKELY(ic->dispatch)) return korb_invoke_entry_ic(c, slots, ic, argc, mid);
                m = ic->m; def_class = ic->def_class;
            } else {
                if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS))   /* C methods traced: korb_call_impl reaches korb_dispatch_method */
                    return korb_call_impl(c, slots, mid, korb_flink_line(slots[-(korb_sword_t)argc - 3]), cc, argc, slots[-(korb_sword_t)argc - 1], NULL, NULL, NULL, site);   /* the window's cells: link, self */
                def_class = KORB_NIL;
                m = korb_mcache_find(vm, klass, mid, &def_class);
                /* a miss on a class that reaches Object (and did not undef mid) is answered by the
                 * global table, as for main: mark it so the cc fast path below applies */
                if (m == NULL && korb_kernel_reachable_p(c, klass) && !korb_method_undefed_p(c->vm, klass, mid))
                    def_class = KORB_TRUE;
                ic = korb_ic_fill_site(c, site_ic, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, argc, mid, 0);   /* a miss is cached too */
            }
            if (UNLIKELY(m == NULL)) {
                /* main has a singleton class (to_s / inspect, as CRuby): a top-level def
                 * misses there and lives in the global table — its cached fast path.  So does
                 * an object's top-level def call (30k_ifelse: every call went through korb_call_impl). */
                if ((VAL2OBJ(self)->klass == KORB_NIL || def_class == KORB_TRUE) && LIKELY(cc->serial == vm->method_serial)) {
                    if (cc->dispatch) return korb_invoke_entry_cc(c, slots, cc, argc, mid);
                    /* a cached non-simple ISEQ (optional / rest params): korb_call_impl's own
                     * last step, without the send / include / prepend checks before it —
                     * a filled cc->m means this site already got past them */
                    if (cc->m != NULL && cc->m->kind == KORB_METHOD_ISEQ && !cc->m->is_simple && !vm->refinements_active)
                        return korb_invoke_method(c, slots, cc->m, argc, korb_flink_line(flink), mid, self, KORB_NIL,
                                                  NULL, NULL, KORB_NIL);
                }
                return korb_call_impl(c, slots, mid, korb_flink_line(flink), cc, argc, self, NULL, NULL, NULL, site);
            }
            if (LIKELY(m->kind == KORB_METHOD_ISEQ && m->is_simple)) {  /* hot path: inlines */
                if (LIKELY(!vm->refinements_active))
                    return korb_invoke_simple(c, slots, m, argc, korb_flink_line(flink), mid, self, def_class);
                m->is_simple = 0; m->simple_entry = NULL; m->opt_entries = NULL;                     /* see korb_dispatch_method */
            }
            if (m->kind == KORB_METHOD_CFUNC && !m->uses_block && site != NULL &&
                LIKELY(m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {
                /* an inherited builtin called bare (`itself`, `freeze`, `respond_to?`): node_call
                 * stages self as the receiver at base[-1], as node_send does, so call it the way
                 * korb_send_ic_dispatch does instead of re-dispatching as a full send */
                korb_value *const cbase = &slots[-(korb_sword_t)argc];
                const bool framed = KORB_FLINK_FRAMED(flink);
                const korb_flink_t saved = framed ? korb_cframe_enter(c, cbase, m) : 0;
                RESULT r = m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
                if (framed) korb_cframe_leave(c, saved);
                if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), korb_flink_line(flink), mid, m);
                return r;
            }
            RESULT r;
            if (korb_invoke_self(c, slots, m, argc, korb_flink_line(flink), mid, self, def_class, &r))
                return r;   /* ATTR / non-simple ISEQ */
            if ((m->kind == KORB_METHOD_DM || m->kind == KORB_METHOD_BUILTIN) && site != NULL && LIKELY(!vm->refinements_active))   /* define_method'd / global builtin */
                return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL,
                                            KORB_FLINK_FRAMED(flink));
            /* CFUNC → fall through to korb_call_impl */
        } else if (LIKELY(cc->serial == vm->method_serial && cc->dispatch)) {
            /* top-level (main, klass-less) call of a cached simple ISEQ global
             * function (fib / ackermann / inc) — skip korb_call_impl's maze.
             * No send-variant guard needed: send/__send__/public_send sites are
             * intercepted in korb_call_impl (line ~2901) before cc->m is ever
             * filled, so a non-NULL simple-ISEQ cc->m is never a send variant. */
            return korb_invoke_entry_cc(c, slots, cc, argc, mid);
        }
    } else if (!korb_site_refined(c)) {
        /* builtin self: a prelude String / Array / Hash method calling its helpers
         * (`case __encoding_tag` in String#encoding) re-resolved every call in
         * korb_call_impl (erubi-rails: ~800k per iteration). */
        /* a class / module self (a module method calling its siblings) keys the cache on itself, as a
         * class-method call does: finding its metaclass is a side-table lookup per call */
        const bool cls_self = KORB_CLASS_P(self);
        const bool hit = cls_self ? (ic->kind == KORB_IC_SMETHOD && ic->serial == vm->method_serial && ic->klass == self) : false;
        if (!cls_self && ic->kind == KORB_IC_INSTANCE && ic->serial == vm->method_serial && ic->cfunc_ok != 0 &&
            ic->cfunc_ok < 0xFE && korb_recv_tag_is(self, ic->cfunc_ok) && site != NULL) {
            /* a builtin self's cached C method or Ruby method with an entry (empty? in a String method): the tag
             * test, without korb_dispatch_class */
            if (ic->dispatch != NULL) return korb_invoke_entry_ic(c, slots, ic, argc, mid);
            if (!ic->m->uses_block) {
                const struct korb_method *const cm = ic->m;
                korb_value *const cbase = &slots[-(korb_sword_t)argc];
                const bool framed = KORB_FLINK_FRAMED(flink);
                const korb_flink_t saved = framed ? korb_cframe_enter(c, cbase, cm) : 0;
                RESULT r = cm->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
                if (framed) korb_cframe_leave(c, saved);
                if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), korb_flink_line(flink), mid, cm);
                return r;
            }
        }
        const korb_value klass = hit ? self : korb_dispatch_class(c, self);
        if (LIKELY(KORB_CLASS_P(klass))) {
            struct korb_method *m;
            korb_value def_class = KORB_NIL;
            if (hit) {
                m = ic->m; def_class = ic->def_class;
            } else if (!cls_self && LIKELY(ic->kind == KORB_IC_INSTANCE && ic->serial == vm->method_serial && ic->klass == klass)) {
                m = ic->m; def_class = ic->def_class;
            } else {
                if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS))   /* C methods traced: korb_call_impl reaches korb_dispatch_method */
                    return korb_call_impl(c, slots, mid, korb_flink_line(slots[-(korb_sword_t)argc - 3]), cc, argc, slots[-(korb_sword_t)argc - 1], NULL, NULL, NULL, site);   /* the window's cells: link, self */
                m = korb_mcache_find(vm, klass, mid, &def_class);
                ic = korb_ic_fill_site(c, site_ic, ic, korb_ic_serial_mc(c), cls_self ? self : klass, m, def_class, cls_self ? KORB_IC_SMETHOD : KORB_IC_INSTANCE, argc, mid, 0);
            }
            /* korb_invoke_simple keeps the caller's refinement set: only for a callee with none */
            if (m != NULL && m->kind == KORB_METHOD_ISEQ && m->is_simple && (LIKELY(!vm->refinements_active) || m->refine_set == KORB_NIL))
                return korb_invoke_simple(c, slots, m, argc, korb_flink_line(flink), mid, self, def_class);
            if (m != NULL && m->kind == KORB_METHOD_CFUNC && !m->uses_block && site != NULL &&
                (m->params_cnt < 0 || (uint32_t)m->params_cnt == argc)) {   /* as the user-instance case above */
                korb_value *const cbase = &slots[-(korb_sword_t)argc];
                const bool framed = KORB_FLINK_FRAMED(flink);
                const korb_flink_t saved = framed ? korb_cframe_enter(c, cbase, m) : 0;
                RESULT r = m->rfn(c, slots, KORB_REF_AT(&cbase[-1]), KORB_SLICE_MAKE(cbase, argc));
                if (framed) korb_cframe_leave(c, saved);
                if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), korb_flink_line(flink), mid, m);
                return r;
            }
            /* attr / non-simple ISEQ (optional / keyword / rest params): a module's own
             * helpers (liquid-il's RuntimeHelpers.lookup / ip / to_num) re-resolved per call */
            RESULT r;
            if (m != NULL && korb_invoke_self(c, slots, m, argc, korb_flink_line(flink), mid, self, def_class, &r))
                return r;
            /* a define_method'd class method (class_attribute's readers) or a global builtin
             * (`__clock_gettime` in Process.clock_gettime) called bare: korb_call_impl re-resolved
             * them with a respond_to? walk and a full send (railsbench: ~60k an iteration) */
            if (m != NULL && (m->kind == KORB_METHOD_DM || m->kind == KORB_METHOD_BUILTIN) && site != NULL && LIKELY(!vm->refinements_active))
                return korb_dispatch_method(c, slots, m, mid, korb_flink_line(flink), argc, def_class, NULL, NULL, NULL,
                                            KORB_FLINK_FRAMED(flink));
        }
    }
    return korb_call_impl(c, slots, mid, korb_flink_line(flink), cc, argc, self, NULL, NULL, NULL, site);
}

__attribute__((no_stack_protector)) RESULT
korb_call_kw(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, struct korb_callcache *cc,
             struct korb_inlcache *ic, uint32_t pos_argc, const uint32_t *kw_syms,
             uint32_t kw_argc, korb_value self)
{
    struct korb_vm *const vm = c->vm;
    struct korb_method *m = NULL; korb_value def_class = KORB_NIL;
    if (LIKELY(KORB_OBJECT_P(self))) {
        /* the singleton class when there is one (a stubbed private method), as korb_call_cached */
        const korb_value klass = UNLIKELY(((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_HAS_KLASS)
                          ? korb_dispatch_class(c, self) : VAL2OBJ(self)->klass;
        if (LIKELY(klass != KORB_NIL)) {                 /* user-instance self-call */
            if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->serial == vm->method_serial && ic->klass == klass)) {
                m = ic->m; def_class = ic->def_class;
            } else {
                m = korb_mcache_find(vm, klass, mid, &def_class);
                /* kwargs 経路は simple entry を使わない (argc の意味が違う)。
                 * 決して一致しない値を渡して高速路の設置だけ抑える。  miss も覚える (main の特異クラス) */
                korb_ic_fill(c->vm, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, UINT32_MAX);
            }
        }
        /* main has a singleton class (to_s / inspect): a top-level def misses there and
         * lives in the global table, as for main without one */
        if (m == NULL && VAL2OBJ(self)->klass == KORB_NIL) {   /* main / top-level global function */
            if (LIKELY(cc->serial == vm->method_serial && cc->m != NULL)) m = cc->m;
            else {
                m = korb_method_lookup(vm, mid);
                if (m && !korb_kernel_reachable_p(c, korb_dispatch_class(c, self))) m = NULL;   /* BasicObject gets no Kernel globals */
                if (m && korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), mid)) m = NULL;   /* undef_method hides the global */
                if (m) korb_cc_fill(cc, UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) && KORB_TRACE_C_KIND_P(m) ? 0 : korb_ic_serial(c, mid), m, UINT32_MAX);
            }
        }
    }
    if (LIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ)) {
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
    /* unresolved / CFUNC / ATTR → materialize a kwargs Hash and use the normal path. */
    korb_value *const base = slots - (pos_argc + kw_argc);
    korb_value *const cur = slots;
    cur[0] = UNWRAP(korb_hash_new(c, cur, kw_argc));
    korb_ref h = KORB_REF_AT(&cur[0]);
    for (uint32_t p = 0; p < kw_argc; p++) {
        cur[1] = ID2SYM(kw_syms[p]); cur[2] = base[pos_argc + p];
        CHECK(korb_hash_set(c, cur + 3, h, KORB_REF_AT(&cur[1]), cur[2]));
    }
    base[pos_argc] = KORB_REF_GET(h);
    ((AroObjectHeader *)(uintptr_t)base[pos_argc])->flags |= KORB_FL_KWARGS;   /* written as keywords */
    /* `self` (the by-value param) may have moved during the Hash build above — it
     * is staged at base[-1] (a scanned slot), so re-read the forwarded receiver. */
    return korb_call(c, base + pos_argc + 1, mid, line, cc, pos_argc + 1, base[-1]);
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
        c->def_definee != KORB_NIL || c->cvar_cref != KORB_NIL || c->vm->refinements_active)
        return false;
    for (uint32_t j = 0; j < kw_argc; j++)
        if (kw_syms[j] != kw->entries[j].mid || kw->entries[j].slot != pos_argc + j) return false;
    return true;
}

static inline __attribute__((always_inline, no_stack_protector)) RESULT
korb_invoke_kw_dense(CTX *c, korb_value *slots, struct korb_method *m, uint32_t n, uint32_t line, uint32_t mid)
{
    korb_value *const base = slots - n;
    KORB_AUDIT_EP(base, mid);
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
korb_call_blk_ic(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, struct korb_callcache *cc, uint32_t argc,
                 korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self, struct korb_inlcache *ic)
{
    struct korb_vm *const vm = c->vm;
    if (LIKELY(KORB_OBJECT_P(self) && !vm->refinements_active)) {
        const korb_value klass = UNLIKELY(((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_HAS_KLASS)
                               ? korb_dispatch_class(c, self) : VAL2OBJ(self)->klass;
        if (LIKELY(klass != KORB_NIL)) {
            struct korb_method *m;
            korb_value def_class;
            if (LIKELY(ic->kind == KORB_IC_INSTANCE && ic->serial == vm->method_serial && ic->klass == klass)) {
                m = ic->m; def_class = ic->def_class;
            } else {
                if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS))   /* C methods traced: korb_dispatch_method fires them */
                    return korb_call_blk(c, slots, mid, line, cc, argc, self, block, def_env, captured_self);
                def_class = KORB_NIL;
                m = korb_mcache_find(vm, klass, mid, &def_class);
                korb_ic_fill(vm, ic, korb_ic_serial_mc(c), klass, m, def_class, KORB_IC_INSTANCE, UINT32_MAX);   /* a miss is cached too */
                if (UNLIKELY(m != NULL && m->kind == KORB_METHOD_ISEQ && m->blk_unused) && (block != NULL || captured_self != NULL)) {
                    korb_unused_block_warn(c, slots, m, mid, line, argc, (block == NULL || def_env == KORB_BLK_FWD) ? KORB_UB_BLOCKARG : 0u,
                                           korb_blk_passed(block, def_env, captured_self), &def_class);
                    self = slots[-(korb_sword_t)argc - 1];   /* the warning may GC */
                }
            }
            if (m != NULL && (m->kind == KORB_METHOD_ISEQ || (m->kind == KORB_METHOD_CFUNC && m->uses_block))) {
                RESULT r = m->kind != KORB_METHOD_ISEQ
                    ? korb_blk_cfunc_call(c, slots, m, mid, line, argc, def_class, block, def_env, captured_self)
                    : m->is_simple
                    ? korb_invoke_simple(c, slots, m, argc, line, mid, self, def_class)
                    : (m->simple_blk && argc == (uint32_t)m->params_cnt)
                    ? korb_invoke_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self))
                    : korb_invoke_method(c, slots, m, argc, line, mid, self, def_class, block, def_env, KORB_CSELF_VAL(captured_self));
                if (r.state == KORB_BREAK && korb_break_owned(c, block, def_env)) r.state = KORB_NORMAL;
                if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
                    return korb_raise_break_lje(c, slots, r.value);
                return r;
            }
        }
    }
    return korb_call_blk(c, slots, mid, line, cc, argc, self, block, def_env, captured_self);
}

RESULT
korb_call_blk(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
              struct korb_callcache *cc, uint32_t argc,
              korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    RESULT r = korb_call_impl(c, slots, mid, line, cc, argc, self, block, def_env, captured_self, NULL);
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
korb_call_blk_fwd(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
                  struct korb_callcache *cc, uint32_t argc,
                  korb_value self, NODE *block, korb_value *def_env, korb_value *captured_self)
{
    RESULT r = korb_call_impl(c, slots, mid, line, cc, argc, self, block, def_env, captured_self, NULL);
    if (UNLIKELY(r.state == KORB_BREAK) && korb_break_orphan_p(c, def_env, captured_self, korb_link_base(c, slots - (korb_sword_t)argc - 3)))
        return korb_raise_break_lje(c, slots, r.value);
    return r;
}

RESULT
korb_call(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
          struct korb_callcache *cc, uint32_t argc, korb_value self)
{
    return korb_call_impl(c, slots, mid, line, cc, argc, self, NULL, NULL, NULL, NULL);
}

static RESULT korb_dispatch_attr_traced(CTX *c, korb_value *slots, korb_value *sc, const struct korb_method *m, uint32_t line,
                                        uint32_t argc, korb_value *recv_slot);   /* fwd */
static RESULT korb_builtin_call_traced(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line, uint32_t argc, bool framed);   /* fwd */
static RESULT
korb_call_impl(CTX *c, korb_value *slots, uint32_t mid, uint32_t line,
               struct korb_callcache *cc, uint32_t argc,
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
        !korb_send_user_p(vm, KORB_OBJECT_P(self) && VAL2OBJ(self)->klass != KORB_NIL ? korb_obj_dispatch_klass(vm, self)
                                                                                    : korb_dispatch_class(c, self), mid) &&
        !(UNLIKELY(vm->send_undef_cnt != 0) && korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), mid))) {
        if (UNLIKELY(argc == 0))
            return mid == vm->mid_public_send ? korb_public_send_arg_raise(c, slots, argc, line)
                                              : korb_raise(c, slots, KORB_E_ARGUMENT, line, "no method name given");
        return korb_call_send(c, slots, mid, line, argc, self, block, def_env, captured_self);
    }

    /* implicit self-call on a user instance → dispatch through its class chain
     * (a miss falls through to the global function table). */
    if (KORB_OBJECT_P(self) && VAL2OBJ(self)->klass != KORB_NIL) {
        korb_value def_class = KORB_NIL;
        struct korb_method *um = korb_mcache_find(vm, korb_obj_dispatch_klass(vm, self), mid, &def_class);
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
                if (LIKELY(um->is_simple))
                    return korb_invoke_simple(c, slots, um, argc, line, mid, self, def_class);
                if (um->simple_blk && argc == (uint32_t)um->params_cnt && LIKELY(!vm->refinements_active)) {
                    slots[-(korb_sword_t)argc - 1] = self;
                    return korb_invoke_blk(c, slots, um, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self));
                }
                if (korb_opt_blk_call_p(um, argc) && LIKELY(!vm->refinements_active)) {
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
     * table (p/puts/top-level defs).  `main` (klass=nil) is excluded so
     * top-level keeps using globals. */
    /* main's `include` is a singleton method there (CRuby), so it wins over any
     * #include an included module gave Object (RSpec::Matchers has one) */
    if (UNLIKELY(mid == vm->mid_include && argc >= 1 && KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL))
        return korb_do_include(c, slots, korb_builtin_class_obj(vm, KORB_C_OBJECT), KORB_SLICE_MAKE(slots - argc, argc));
    /* main.ruby2_keywords flags top-level defs: Object's Module#ruby2_keywords */
    if (UNLIKELY(mid == vm->mid_ruby2_keywords && KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL)) {
        for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
        slots[0] = korb_builtin_class_obj(vm, KORB_C_OBJECT);
        korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);
        return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
    }
    /* main + block, with a top-level def already cached for this site: the responds_to
     * probe below (for Kernel's loop / tap) was answered when the cc was filled, and a new
     * Kernel method would have bumped the serial since */
    if (block != NULL && KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL &&
        cc->serial == vm->method_serial && cc->m != NULL && cc->m->kind == KORB_METHOD_ISEQ &&
        !vm->refinements_active) {
        struct korb_method *const gm = cc->m;
        if (LIKELY(gm->is_simple)) return korb_invoke_simple(c, slots, gm, argc, line, mid, self, KORB_NIL);
        return korb_invoke_method(c, slots, gm, argc, line, mid, self, KORB_NIL,
                                  block, def_env, KORB_CSELF_VAL(captured_self));
    }
    if ((AROH_IS_GC_OBJECT(self) &&
         (!(KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL) || block != NULL))
        || !AROH_IS_GC_OBJECT(self)) {
        /* `main` (klass=nil) normally keeps globals, but a block-bearing call
         * (e.g. top-level `loop do … end`, `tap { }`) must reach the Object
         * method — top-level user defs are globals and won't respond here.  An
         * immediate self (Integer/Symbol/Float/nil/true/false) always re-dispatches
         * a bare call on its own class (there is no "main" case for immediates);
         * korb_responds_to below still lets true globals fall through. */
        if (korb_responds_to(c, self, mid)) {
            for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
            slots[0] = self;                            /* recv below the args */
            korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);   /* the call site's frame, past the restage */
            return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
        }
    }

    /* `include Mod...` inside a class/module body (self is the class), or at the
     * top level (self is main) where it includes into Object. */
    if (UNLIKELY(mid == vm->mid_include) && argc >= 1 &&
        (KORB_CLASS_P(self) || (KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL))) {
        const korb_value target = KORB_CLASS_P(self) ? self
                                : KORB_CLASS_P(c->eval_cref) ? c->eval_cref   /* load(file, true): the wrapper */
                                : korb_builtin_class_obj(vm, KORB_C_OBJECT);
        return korb_do_include(c, slots, target, KORB_SLICE_MAKE(slots - argc, argc));
    }
    /* `prepend Mod...` inside a class/module body (self is the class) */
    if (UNLIKELY(mid == vm->mid_prepend) && KORB_CLASS_P(self) && argc >= 1) {
        return korb_do_prepend(c, slots, self, KORB_SLICE_MAKE(slots - argc, argc));
    }

    struct korb_method *m = cc->m;
    if (UNLIKELY(cc->serial != vm->method_serial)) {
        m = korb_method_lookup(vm, mid);
        /* Kernel's global functions are Object's PRIVATE methods, so a receiver
         * whose chain skips Object must miss into #method_missing instead —
         * builder's XmlBase (< BasicObject) turns `raise` / `p` into XML tags
         * that way, and relies on `raise` NOT raising. */
        if (UNLIKELY(m != NULL && !korb_kernel_reachable_p(c, korb_dispatch_class(c, self)))) m = NULL;
        if (UNLIKELY(m != NULL && korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), mid))) m = NULL;   /* undef_method hides the global */
        if (UNLIKELY(m == NULL)) {
            /* `main` (klass=nil): no global def by this name — fall back to
             * Object/Kernel methods (to_s, inspect, class, freeze, ...) so the
             * top-level self behaves like a real Object instance. */
            if (KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL &&
                korb_responds_to(c, self, mid)) {
                for (uint32_t j = 0; j < argc; j++) slots[1 + j] = slots[-(korb_sword_t)argc + j];
                slots[0] = self;
                korb_flink_hand_on(c, slots - (korb_sword_t)argc - 3);
                return korb_send_impl(c, slots + 1 + argc, mid, line, argc, block, def_env, captured_self);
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
                    c->mm_fcall_mid = mid; c->mm_vis_mid = 0;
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
            const char *const rd2 = (KORB_OBJECT_P(slots[0]) && VAL2OBJ(slots[0])->klass == KORB_NIL)
                                        ? "main" : korb_nomethod_recv_desc(c, slots + 2, slots[0], rdbuf2, sizeof rdbuf2);
            /* `zork` (no receiver, no parens, no args) misses as NameError, not
             * NoMethodError.  Only the parser can tell them apart, so it marks
             * the call node; the mark is read here and nowhere else. */
            const bool vcall = site != NULL && site->head.flags.is_vcall;
            RESULT nmr = vcall
                ? korb_raise(c, slots + 1, KORB_E_NAME, line,
                             "undefined local variable or method '%s' for %s", korb_sym_name(vm, mid), rd2)
                : korb_raise(c, slots + 1, KORB_E_NOMETHOD, line,
                             "undefined method '%s' for %s", korb_sym_name(vm, mid), rd2);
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
        korb_cc_fill(cc, UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) && KORB_TRACE_C_KIND_P(m) ? 0 : korb_ic_serial(c, mid), m, argc);
        if (UNLIKELY(m->kind == KORB_METHOD_ISEQ && m->blk_unused) && (block != NULL || captured_self != NULL)) {
            korb_unused_block_warn(c, slots, m, mid, line, argc, (block == NULL || def_env == KORB_BLK_FWD) ? KORB_UB_BLOCKARG : 0u,
                                   korb_blk_passed(block, def_env, captured_self), NULL);
            self = slots[-(korb_sword_t)argc - 1];   /* the warning may GC */
        }
    }

    korb_value *const base = slots - argc;     /* staged args = parameter window */

    if (m->kind == KORB_METHOD_BUILTIN) {
        if (UNLIKELY(m->params_cnt >= 0 && (uint32_t)m->params_cnt != argc)) {
            return korb_raise_arity(c, slots, m, m->mid, line,
                                    "wrong number of arguments (given %u, expected %d)",
                                    argc, m->params_cnt);
        }
        if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS)) return korb_builtin_call_traced(c, slots, m, m->mid, line, argc, true);
        const korb_flink_t bsaved = korb_cframe_enter(c, base, m);   /* the frame `puts` shows as */
        RESULT r = m->bfn(c, slots, KORB_SLICE_MAKE(base, argc));
        korb_cframe_leave(c, bsaved);
        if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, m->mid, m);
        return r;
    }

    /* ISEQ global function: no defining class (super in a global fn has none). */
    if (LIKELY(m->is_simple)) {
        if (LIKELY(!vm->refinements_active))
            return korb_invoke_simple(c, slots, m, argc, line, mid, self, KORB_NIL);
        m->is_simple = 0; m->simple_entry = NULL; m->opt_entries = NULL;                          /* see korb_dispatch_method */
    }
    return korb_invoke_method(c, slots, m, argc, line, mid, self, KORB_NIL,
                              block, def_env, KORB_CSELF_VAL(captured_self));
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
               KORB_OBJECT_P(self) && VAL2OBJ(self)->klass != KORB_NIL &&
               !korb_site_refined(c))) {
        const korb_value klass = korb_obj_dispatch_klass(vm, self);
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
            *out = korb_raise(c, slots, KORB_E_FROZEN, line, "can't modify frozen %s", korb_type_name(self));
            return true;
        }
        slots[0] = self;
        { korb_value v = slots[-(korb_sword_t)argc];
          RESULT chk = korb_ivar_set(c, slots + 1, KORB_REF_AT(&slots[0]), ID2SYM(m->attr_ivar), v);
          if (UNLIKELY(chk.state != KORB_NORMAL)) { *out = chk; return true; } }
        *out = RESULT_OK(slots[-(korb_sword_t)argc]);
        return true;
      case KORB_METHOD_ISEQ:   /* non-simple (rest/opt/post/kw/block) */
        if (m->simple_blk && argc == (uint32_t)m->params_cnt && LIKELY(!c->vm->refinements_active)) {   /* uses the block, called without one */
            slots[-(korb_sword_t)argc - 1] = self;
            *out = korb_invoke_blk(c, slots, m, argc, line, mid, NULL, NULL, KORB_NIL);
            return true;
        }
        if (korb_opt_blk_call_p(m, argc) && LIKELY(!c->vm->refinements_active)) {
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
    m->is_simple = 0; m->simple_entry = NULL; m->opt_entries = NULL;                       /* the callee needs its own refinement set */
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
    return korb_raise(c, slots + 1, KORB_E_NOMETHOD, line, "undefined method '%s' for %s", korb_sym_name(c->vm, mid), desc);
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

static RESULT korb_new_traced(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block,
                              korb_value *def_env, korb_value *captured_self, korb_value caller_self);   /* fwd */
/* Class#new: korb_send_impl_vis's cascade for builtin-backed and plain classes (every path returns). */
static RESULT
korb_send_new_cascade(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc, NODE *block, korb_value *def_env,
                      korb_value *captured_self, korb_value *const recv_slot, const korb_value self)
{
    struct korb_vm *const vm = c->vm;
    {
        if (UNLIKELY(VAL2CLASS(self)->is_singleton))   /* a metaclass has no instances (CRuby) */
            return korb_raise(c, slots, KORB_E_TYPE, line, "can't create instance of singleton class");
        if (UNLIKELY(korb_new_undefined_p(c, self))) {   /* undefined up the chain, no `self.new` answers */
            char cnm[192]; if (VAL2CLASS(self)->name_sym) korb_class_qname_into(c, self, cnm, sizeof cnm); else korb_desc_inspect(c, self, cnm, sizeof cnm);
            return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method 'new' for class %s", cnm);
        }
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
                if (korb_super_new_skip_p(c, self, sdef, skip)) snew = NULL;
            }
            /* A user `def self.new` (ISEQ), a builtin singleton `new` (CFUNC —
             * Regexp/Time/File/Dir) or a `define_method(:new, ...)` singleton (DM)
             * all override the default allocator; the direct path resolves this in
             * node_send_cached, this shared (send/block) path must too. */
            if (snew && (snew->kind == KORB_METHOD_ISEQ || snew->kind == KORB_METHOD_CFUNC ||
                         snew->kind == KORB_METHOD_DM))
                return korb_dispatch_method(c, slots, snew, mid, line, argc, sdef, block, def_env, captured_self, true);
        }
        if (UNLIKELY(vm->new_undef_cnt != 0) &&       /* `undef_method :new` hides the default allocator too */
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
                c->mm_vcall_mid = 0; c->mm_vis_mid = 0; c->mm_fcall_mid = 0;
                for (uint32_t j = 0; j < argc; j++) slots[5 + j] = slots[-(korb_sword_t)argc + (korb_sword_t)j];
                return korb_dispatch_method(c, slots + argc + 5, mm, vm->mid_method_missing, line, argc + 1, mm_def, block, def_env, captured_self, true);
            }
            char mnm[192]; korb_class_qname_into(c, self, mnm, sizeof mnm);
            return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method 'new' for module %s", mnm);
        }
        if (UNLIKELY(korb_new_undefined_p(c, self))) {  /* #new is undefined (built via Rational()/Complex()/BigDecimal()) */
            char cnm[192]; if (VAL2CLASS(self)->name_sym) korb_class_qname_into(c, self, cnm, sizeof cnm); else korb_desc_inspect(c, self, cnm, sizeof cnm);
            return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method 'new' for class %s", cnm);
        }
        if (self == korb_builtin_class_obj(vm, KORB_C_FIBER)) {
            const RESULT fr = korb_fiber_new(c, slots, block, def_env, captured_self);
            if (LIKELY(fr.state == KORB_NORMAL) && argc >= 1) {   /* Fiber.new(storage: h) { … } */
                const korb_value opts = slots[-(korb_sword_t)argc];
                if (KORB_HASH_P(opts)) {
                    const int32_t bi = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(vm, "blocking", 8)));
                    if (bi >= 0 && KORB_TRUTHY(korb_hash_pairs(VAL2HASH(opts))[2 * bi + 1]))
                        VAL2FIBER(fr.value)->rep->blocking = 1;
                    const int32_t si = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(vm, "storage", 7)));
                    if (si >= 0) {
                        const korb_value sv = korb_hash_pairs(VAL2HASH(opts))[2 * si + 1];
                        slots[0] = fr.value;                 /* park across the checks' allocs */
                        CHECK(korb_fiber_check_storage(c, slots + 1, sv));
                        if (sv != KORB_NIL) VAL2FIBER(slots[0])->rep->storage = sv;   /* nil → keep the inherited copy */
                        return RESULT_OK(slots[0]);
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
        if (self == korb_builtin_class_obj(vm, KORB_C_CLASS) || self == korb_const_get(vm, vm->name_module) ||
            (KORB_CLASS_P(self) && korb_class_le(self, korb_const_get(vm, vm->name_module)) &&
             !korb_class_le(self, korb_builtin_class_obj(vm, KORB_C_CLASS)))) {   /* Class.new([super]) / Module.new / a Module subclass */
            const bool is_mod = self != korb_builtin_class_obj(vm, KORB_C_CLASS) &&
                                !korb_class_le(self, korb_builtin_class_obj(vm, KORB_C_CLASS));
            const bool recv_is_subclass = (self != korb_builtin_class_obj(vm, KORB_C_CLASS) &&
                                           self != korb_const_get(vm, vm->name_module));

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
                if (korb_responds_to(c, slots[0], inh)) {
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
            bool struct_factory = self == korb_const_get(vm, vm->name_struct);
            for (korb_value sc = self; !struct_factory && KORB_CLASS_P(sc); sc = VAL2CLASS(sc)->superclass)
                if (sc == korb_const_get(vm, vm->name_struct)) struct_factory = true;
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
                return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "wrong number of arguments (given %u, expected 0..%u)",
                                  argc, VAL2ARY(VAL2CLASS(*recv_slot)->members)->len);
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
                    if (korb_data_kw_error(vm, VAL2ARY(VAL2CLASS(*recv_slot)->members), h, kb, sizeof kb, true))
                        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "%s", kb);
                }
            }
            /* Data.new accepts positional OR keyword; the keyword form is a single
             * Hash the call site tagged as keywords (KORB_FL_KWARGS). */
            if (is_data && !(argc == 1 && korb_kwargs_hash_p(slots[-(korb_sword_t)argc])) &&
                argc != VAL2ARY(VAL2CLASS(*recv_slot)->members)->len) {
                const KorbArray *const mm = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                if (argc < mm->len) {                          /* positional shortfall → the unfilled members are missing keywords */
                    char buf[512]; int off = snprintf(buf, sizeof buf, "missing keyword%s:", (mm->len - argc) > 1 ? "s" : "");
                    for (uint32_t i = argc; i < mm->len && off < (int)sizeof buf; i++)
                        off += snprintf(buf + off, sizeof buf - off, "%s :%s", i > argc ? "," : "", korb_sym_name(vm, SYM2ID(korb_ary_ptr(mm)[i])));
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "%s", buf);
                }
                return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 0..%u)", argc, mm->len);
            }
            if (!is_data) {                                /* too many positional values → ArgumentError */
                const KorbArray *const mm = VAL2ARY(VAL2CLASS(*recv_slot)->members);
                const bool kw = korb_struct_kw_call_p(VAL2CLASS(*recv_slot)->struct_kwinit, argc,
                                                      argc >= 1 ? slots[-(korb_sword_t)argc] : KORB_NIL);
                if (UNLIKELY(!kw && argc > mm->len))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line, "struct size differs");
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
                if (ukn > 0) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "unknown keyword%s: %s",
                                               (!is_data || ukn > 1) ? "s" : "", ukbuf);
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
                        if (korb_mp_sgn(VAL2BIG(nv)->z) < 0) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "negative array size");
                        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "array size too big");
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
                korb_warn_caller(c, slots, slots - argc + KORB_FLINK_OFF, argc == 0 ? "given block not used" : "block supersedes default value argument");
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
                const KorbHash *const kw = VAL2HASH(slots[-1]);       /* only capacity: (a sizing hint koruby has no use for) */
                const korb_value cap_sym = ID2SYM(korb_intern_lit(vm, "capacity", 8));
                for (uint32_t ki = 0; ki < kw->len; ki++) {
                    const korb_value key = korb_hash_pairs(kw)[2 * ki];
                    if (key != cap_sym)
                        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "unknown keyword: %s%s",
                                          SYMBOL_P(key) ? ":" : "", SYMBOL_P(key) ? korb_sym_name(vm, SYM2ID(key)) : korb_type_name(key));
                }
                hargc--;
            }
            if (hargc > 1) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %d, expected 0..1)", (int)hargc);
            if (block != NULL && hargc >= 1) return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given 1, expected 0)");
            slots[0] = UNWRAP(korb_hash_new(c, slots, 4));
            if (block != NULL) {                            /* default_proc: called on [] miss with (hash, key) */
                if (def_env == KORB_BLK_FWD) slots[1] = KORB_CSELF_VAL(captured_self);   /* Hash.new(&pr) → keep pr's identity, don't re-wrap */
                else slots[1] = UNWRAP(korb_make_proc(c, slots + 1, block, def_env, KORB_CSELF_VAL(captured_self), 0));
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
                if (UNLIKELY(!has_ee && !korb_responds_to(c, arg, m_toa) && !korb_responds_to(c, arg, m_each)))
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
                memcpy(korb_str_ptr(r), korb_str_ptr(VAL2STR(slots[0])), len);   /* re-read src (moved) */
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
            if (base == KORB_C_PROC || base == KORB_C_FIBER) {
                if (UNLIKELY(block == NULL))
                    return korb_raise(c, slots, KORB_E_ARGUMENT, line,
                                      base == KORB_C_FIBER ? "tried to create a Fiber without a block"
                                                           : "tried to create Proc object without a block");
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
                    const korb_value inst = (base == KORB_C_FIBER)
                        ? UNWRAP(korb_fiber_new(c, slots + 1, block, def_env, captured_self))
                        : UNWRAP(korb_make_proc(c, slots + 1, block, def_env, KORB_CSELF_VAL(captured_self), 0));
                    slots[1] = inst;                           /* root instance across the override set */
                    korb_klass_override_set(c, slots[1], slots[0]);   /* override class = the subclass */
                }
                if (base == KORB_C_FIBER && argc >= 1) {       /* Fiber.new(storage: h) { … } */
                    const korb_value opts = slots[-(korb_sword_t)argc];
                    if (KORB_HASH_P(opts)) {
                        const int32_t si = korb_hash_find(VAL2HASH(opts), ID2SYM(korb_intern_lit(vm, "storage", 7)));
                        if (si >= 0) {
                            const korb_value sv = korb_hash_pairs(VAL2HASH(opts))[2 * si + 1];
                            if (UNLIKELY(sv != KORB_NIL && !KORB_HASH_P(sv)))
                                return korb_raise(c, slots + 2, KORB_E_TYPE, line, "storage must be a hash");
                            VAL2FIBER(slots[1])->rep->storage = sv;
                        }
                    }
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
            /* Range subclass with its OWN #initialize: build the real (still
             * empty) Range payload so the `super(b, e)` inside it has something
             * to fill.  A subclass without one took the Range.new path above. */
            if (base == KORB_C_RANGE) {
                korb_value idef = KORB_NIL;
                struct korb_method *const uinit = korb_find_method_c(vm, *recv_slot, vm->mid_initialize, &idef);
                if (uinit != NULL && uinit->kind == KORB_METHOD_ISEQ) {
                    slots[0] = *recv_slot;                     /* root the subclass */
                    slots[1] = KORB_NIL;
                    RESULT rr = korb_range_new(c, slots + 2, KORB_REF_AT(&slots[1]), KORB_NIL, 0);
                    if (UNLIKELY(rr.state != KORB_NORMAL)) return rr;
                    slots[1] = rr.value;
                    ((AroObjectHeader *)(uintptr_t)slots[1])->flags &= ~(uint32_t)KORB_FL_FROZEN;   /* #initialize writes it */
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
                        memcpy(korb_str_ptr(r), korb_str_ptr(VAL2STR(slots[1])), len);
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
                        slots[2] = UNWRAP(korb_make_proc(c, slots + 2, block, def_env, KORB_CSELF_VAL(captured_self), 0));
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
                ARO_STORE(c, VAL2EXC(slots[1]), &VAL2EXC(slots[1])->exc_class, slots[0]);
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


/* Array.[] / Hash.[] / Set.[] as real table entries, so respond_to? / #method / singleton_methods see them (grape asks
 * `type.respond_to?(:[])` of Set).  The work stays in korb_send_impl_vis's class-[] cascade, reached as `super`
 * reaches it: the receiver's own `[]` (this entry) is skipped once. */
static RESULT
korb_m_builtin_class_aref(CTX *c, korb_value *slots, korb_ref self, korb_slice a)
{
    const uint32_t argc = KORB_SLICE_LEN(a);
    slots[0] = KORB_REF_GET(self);
    for (uint32_t i = 0; i < argc; i++) slots[1 + i] = KORB_SLICE_GET(a, i);
    c->vm->super_aref_skip = true;
    const RESULT r = korb_send_impl(c, slots + 1 + argc, c->vm->mid_aref, 0, argc, NULL, NULL, NULL);
    c->vm->super_aref_skip = false;
    return r;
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
        !korb_send_user_p(vm, KORB_OBJECT_P(self) && VAL2OBJ(self)->klass != KORB_NIL ? korb_obj_dispatch_klass(vm, self)
                                                                                    : korb_dispatch_class(c, self), mid) &&
        !(UNLIKELY(vm->send_undef_cnt != 0) && korb_method_undefed_p(c->vm, korb_dispatch_class(c, self), mid))) {
        if (UNLIKELY(argc == 0))
            return mid == vm->mid_public_send ? korb_public_send_arg_raise(c, slots, argc, line)
                                              : korb_raise(c, slots, KORB_E_ARGUMENT, line, "no method name given");
        {
            korb_value name = slots[-(korb_sword_t)argc];           /* arg0 */
            uint32_t rmid;
            if (SYMBOL_P(name)) rmid = SYM2ID(name);
            else if (KORB_STRING_P(name)) rmid = korb_intern_enc(vm, korb_str_ptr(VAL2STR(name)), VAL2STR(name)->len, KORB_STR_ENC(name));
            else {                                          /* coerce a #to_str name (scratch above the args; args/self are GC-rooted below) */
                const uint32_t to_str = korb_intern_lit(vm, "to_str", 6);
                if (UNLIKELY(!(KORB_OBJECT_P(name) && korb_responds_to_coerce_p(c, slots, &name, to_str))))
                    return mid == vm->mid_public_send ? korb_public_send_arg_raise(c, slots, argc, line)
                                                      : korb_raise_not_sym(c, slots, slots[-(korb_sword_t)argc]);
                slots[0] = name;
                RESULT sr = korb_send_impl(c, slots + 1, to_str, line, 0, NULL, NULL, NULL);
                if (UNLIKELY(sr.state != KORB_NORMAL)) return sr;
                if (UNLIKELY(!KORB_STRING_P(sr.value)))
                    return korb_raise_not_sym(c, slots, slots[-(korb_sword_t)argc]);
                slots[0] = sr.value;                        /* root the coerced String while interning */
                rmid = korb_intern_enc(vm, korb_str_ptr(VAL2STR(slots[0])), VAL2STR(slots[0])->len, KORB_STR_ENC(slots[0]));
                self = *recv_slot;                          /* re-read: the #to_str dispatch may have GC-moved self */
            }
            /* public_send cannot reach top-level defs: CRuby exposes them as
             * private Object methods (send/__send__ bypass privacy, public_send
             * does not). */
            if (mid == vm->mid_public_send &&
                KORB_OBJECT_P(self) && VAL2OBJ(self)->klass == KORB_NIL &&
                !korb_responds_to(c, self, rmid) && korb_method_lookup(vm, rmid) != NULL)
                return korb_public_send_framed(c, korb_raise(c, slots, KORB_E_NOMETHOD, line,
                                  "private method '%s' called for main", korb_sym_name(vm, rmid)), line);
            if (mid == vm->mid_public_send) {              /* public_send refuses private/protected methods */
                const korb_value dcls = korb_dispatch_class(c, self);
                korb_value mdef = KORB_NIL;
                const struct korb_method *me = KORB_CLASS_P(dcls) ? korb_class_find_method(dcls, rmid, &mdef) : NULL;
                if (UNLIKELY(vm->refinements_active) && c->refinements != KORB_NIL && KORB_CLASS_P(dcls)) {
                    const struct korb_method *const rm = korb_refined_find(c, dcls, rmid, &mdef);   /* a refined private one too */
                    if (rm != NULL && rm->kind != KORB_METHOD_UNDEF) me = rm;
                }
                if (me == NULL && korb_kernel_reachable_p(c, dcls)) me = korb_toplevel_def(vm, rmid);
                if (me != NULL && me->visibility != 0) {   /* a violation: a user #method_missing takes it, block too (CRuby) */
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
            return korb_send_impl(c, slots, rmid, line, argc - 1, block, def_env, captured_self);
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
    if (KORB_OBJECT_P(self) && VAL2OBJ(self)->klass != KORB_NIL) {
        korb_value def_class = KORB_NIL;
        struct korb_method *um = korb_mcache_find(vm, korb_obj_dispatch_klass(vm, self), mid, &def_class);
        if (um) {
            KORB_SEND_VIS_GUARD(um, def_class);
            /* a simple method without a block (a user ==, &:sym's callee): its own entry, as a cached send hit,
             * not korb_dispatch_method's kind cascade */
            if (block == NULL && um->kind == KORB_METHOD_ISEQ && um->is_simple && um->simple_entry != NULL &&
                argc == (uint32_t)um->params_cnt && LIKELY(!vm->refinements_active))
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
             korb_class_own_method(korb_dispatch_class(c, self), mid) == NULL) {   /* Kernel.Integer / .Float / .puts ... → the global function */
        struct korb_method *gm = korb_method_lookup(vm, mid);
        if (gm) {
            korb_value *const base = slots - argc;
            if (gm->kind == KORB_METHOD_BUILTIN) {                            /* global C builtin (Integer/Float/p/...) */
                if (UNLIKELY(gm->params_cnt >= 0 && (uint32_t)gm->params_cnt != argc))
                    return korb_raise_arity(c, slots, gm, mid, line, "wrong number of arguments (given %u, expected %d)", argc, gm->params_cnt);
                if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS)) return korb_builtin_call_traced(c, slots, gm, mid, line, argc, true);
                const korb_flink_t bsaved = korb_cframe_enter(c, base, gm);
                RESULT r = gm->bfn(c, slots, KORB_SLICE_MAKE(base, argc));
                korb_cframe_leave(c, bsaved);
                if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, gm);
                return r;
            }
            if (gm->kind == KORB_METHOD_ISEQ)                                 /* global ISEQ (top-level def) */
                return gm->is_simple ? korb_invoke_simple(c, slots, gm, argc, line, mid, self, KORB_NIL)
                                     : korb_invoke_method(c, slots, gm, argc, line, mid, self, KORB_NIL, block, def_env, KORB_CSELF_VAL(captured_self));
        }
        /* else a Module-level method first (to_s / name / ancestors: Kernel is a
         * Module), then a Kernel-own instance method used module_function style */
        korb_value dc = KORB_NIL;
        struct korb_method *m2 = NULL;
        const korb_value meta = korb_dispatch_class(c, self);
        if (KORB_CLASS_P(meta)) m2 = korb_find_method_c(vm, meta, mid, &dc);
        if (!m2) { dc = KORB_NIL; m2 = korb_mcache_find(vm, self, mid, &dc); }
        if (m2) return korb_dispatch_method(c, slots, m2, mid, line, argc, dc, block, def_env, captured_self, true);
        return korb_raise(c, slots, KORB_E_NOMETHOD, line, "undefined method '%s' for Kernel", korb_sym_name(vm, mid));
    }
    /* A user `def self.[]` on a builtin subclass wins over the builtin class
     * constructors below (Rack::Headers defines one and its whole key
     * normalization hangs off it).  The builtin classes have no table entry for
     * `[]`, so a hit here is always a user definition. */
    else if (KORB_CLASS_P(self) && mid == vm->mid_aref &&
             !(UNLIKELY(vm->super_aref_skip) && !(vm->super_aref_skip = false)) &&   /* consumed once */
             ({ const korb_value _sing = korb_dispatch_class(c, self);
                KORB_CLASS_P(_sing) && korb_find_method_c(vm, _sing, mid, NULL) != NULL; })) {
        korb_value dc = KORB_NIL;
        const korb_value sing = korb_dispatch_class(c, self);
        struct korb_method *const um = korb_find_method_c(vm, sing, mid, &dc);
        return korb_dispatch_method(c, slots, um, mid, line, argc, dc, block, def_env, captured_self, true);
    }
    else if (KORB_CLASS_P(self) && mid == vm->mid_aref &&
             self == korb_builtin_class_obj(vm, KORB_C_SET)) {       /* Set[a, b, ...] */
        korb_value *const base = &slots[-(korb_sword_t)argc];
        slots[0] = UNWRAP(korb_ary_new(c, slots, argc));
        korb_ref arr = KORB_REF_AT(&slots[0]);
        for (uint32_t i = 0; i < argc; i++) CHECK(korb_ary_push_val(c, slots + 1, arr, base[i]));
        return korb_set_from_array(c, slots + 1, arr);
    }
    else if (KORB_CLASS_P(self) && mid == vm->mid_aref &&
             (self == korb_builtin_class_obj(vm, KORB_C_ARRAY) ||
              self == korb_builtin_class_obj(vm, KORB_C_HASH))) {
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
        }
        if (argc == 1 && !KORB_HASH_P(base[0]) && !KORB_ARRAY_P(base[0]) && KORB_OBJECT_P(base[0]) &&
            korb_responds_to_coerce(c, slots + 2, base[0], korb_intern_lit(vm, "to_ary", 6))) {  /* Hash[obj] → obj.to_ary */
            slots[1] = base[0];
            RESULT ar = korb_send_impl(c, slots + 2, korb_intern_lit(vm, "to_ary", 6), 0, 0, NULL, NULL, NULL);
            if (UNLIKELY(ar.state != KORB_NORMAL)) return ar;
            if (KORB_ARRAY_P(ar.value)) base[0] = ar.value;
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
            for (uint32_t i = 0; i < n; i++) {
                const korb_value pr = korb_ary_ptr(VAL2ARY(base[0]))[i];        /* re-read */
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
    else if (KORB_CLASS_P(self) && mid == vm->mid_aref && korb_builtin_base_class(vm, self) == KORB_C_ARRAY) {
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
    else if (KORB_CLASS_P(self) && mid == vm->mid_aref && korb_builtin_base_class(vm, self) == KORB_C_SET) {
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
    else if (KORB_CLASS_P(self) && mid == vm->mid_aref && korb_builtin_base_class(vm, self) == KORB_C_HASH) {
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
            for (uint32_t i = 0; i < n; i++) {
                const korb_value pr = korb_ary_ptr(VAL2ARY(abase[0]))[i];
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
    else if (KORB_CLASS_P(self) && mid == vm->mid_new &&
             korb_builtin_base_class(vm, self) == KORB_C_RANGE &&
             korb_range_default_init_p(c, self) &&
             /* a `def self.new` / stub ON the class itself wins over the C fast
              * path (the generic `new` branch below checks this; this one sits
              * in front of it and has to as well) — except when a `super` from
              * inside that very `new` is deliberately skipping it, which is how
              * `class R < Range; def self.new(a,b) = super(a,b,false); end` gets
              * back to the real allocator. */
             (vm->super_new_skip != KORB_NIL ||
              korb_class_own_method(korb_dispatch_class(c, self), mid) == NULL)) {
        /* Range.new(begin, end, exclude_end=false) — also for Range subclasses
         * with no #initialize of their own (a real Range payload is built and
         * the subclass identity is recorded in the override table, the same
         * scheme String/Array subclasses use).  A subclass that defines its own
         * #initialize falls through to the generic-object path instead. */
        if (UNLIKELY(argc < 2 || argc > 3))
            return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected 2..3)", argc);
        korb_value *const base = &slots[-(korb_sword_t)argc];
        const uint32_t excl = (argc >= 3 && KORB_TRUTHY(base[2])) ? 1u : 0u;
        const struct korb_new_frames nf = korb_new_frames_of(c, self);   /* "bad value for range" is raised in Range#initialize */
        if (self == korb_builtin_class_obj(vm, KORB_C_RANGE)) {
            const RESULT rr = korb_range_new(c, slots, KORB_REF_AT(&base[0]), base[1], excl);
            if (UNLIKELY(rr.state == KORB_RAISE)) korb_new_bt(c, rr, nf, line);
            return rr;
        }
        slots[0] = self;                                    /* root the subclass across the alloc */
        const RESULT rr = korb_range_new(c, slots + 1, KORB_REF_AT(&base[0]), base[1], excl);
        if (UNLIKELY(rr.state != KORB_NORMAL)) { if (rr.state == KORB_RAISE) korb_new_bt(c, rr, nf, line); return rr; }
        slots[1] = rr.value;
        ((AroObjectHeader *)(uintptr_t)slots[1])->flags &= ~(uint32_t)KORB_FL_FROZEN;   /* only Range itself makes frozen instances */
        ((AroObjectHeader *)(uintptr_t)slots[1])->flags |= KORB_FL_HAS_KLASS;
        korb_klass_override_set(c, slots[1], slots[0]);     /* both rooted; set does not GC */
        return RESULT_OK(slots[1]);
    }
    else if (KORB_CLASS_P(self) && mid == vm->mid_new) {
        if (UNLIKELY(vm->trace_mask & KORB_TRE_CFUNCS) && vm->class_new_redefined) {   /* CRuby's opt_new gave way */
            if (!c->new_traced) return korb_new_traced(c, slots, mid, line, argc, block, def_env, captured_self, KORB_UNDEF);   /* the branch reads no caller_self */
            c->new_traced = false;
        }
        const struct korb_new_frames nf = korb_new_frames_of(c, self);
        const RESULT nr = korb_send_new_cascade(c, slots, mid, line, argc, block, def_env, captured_self, recv_slot, self);
        if (UNLIKELY(nr.state == KORB_RAISE)) korb_new_bt(c, nr, nf, line);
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
        /* `main` (klass-less): top-level defs live in the global function table,
         * which CRuby exposes as private Object methods reachable via send. */
        /* Kernel builtins (raise/puts/p/format/loop/...) and top-level defs are
         * private Object methods in CRuby, so an implicit-self call reaches them
         * from ANY object (not just the toplevel main).  Try the global table
         * before method_missing. */
        if (korb_kernel_reachable_p(c, start_cls) &&   /* BasicObject gets no Kernel globals */
            (vm->undef_cnt == 0 || !korb_method_undefed_p(c->vm, start_cls, mid))) {   /* an undef_method in the chain hides it (mocha) */
            struct korb_method *const gm = korb_method_lookup(vm, mid);
            if (gm) {
                KORB_SEND_VIS_GUARD(gm, KORB_NIL);     /* a top-level def is private: `obj.tl` is refused */
                return korb_dispatch_method(c, slots, gm, mid, line, argc, KORB_NIL, block, def_env, captured_self, true);
            }
        }
        /* user-defined method_missing(name, *args) catches the miss. */
        if (KORB_CLASS_P(start_cls)) {
            const uint32_t mm_mid = korb_intern_lit(vm, "method_missing", 14);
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
                c->mm_vcall_mid = 0; c->mm_vis_mid = 0;       /* a receiver'd miss: a `super` here is a NoMethodError */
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
                              korb_sym_name(vm, mid), rd);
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
    korb_value smro[256];                                 /* no allocation below: raw class pointers are fine */
    const int sn = korb_linearize_mro(korb_dispatch_class(c, self), smro, 256);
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
        return korb_raise(c, slots, KORB_E_ARGUMENT, 0, "no receiver is available");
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

/* :raise for the exception `*excp` a C method called through `link` raised, unless it fired already */
static __attribute__((noinline, cold)) RESULT
korb_trace_c_raise(CTX *c, korb_value *slots, const korb_value *const link, korb_value *const excp)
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
    if (UNLIKELY(r.state == KORB_RAISE) && !raise_ev) CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0]));
    CHECK(korb_trace_cfunc(c, slots + 1, KORB_TRE_C_RETURN, m, link, base[-1], r.state == KORB_NORMAL ? slots[0] : KORB_NIL));
    if (raise_ev && r.state == KORB_RAISE && KORB_EXC_P(slots[0])) {   /* CRuby: c_return :raise, then :raise */
        VAL2EXC(slots[0])->raise_traced = 0;
        CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0]));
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
    if (UNLIKELY(r.state == KORB_RAISE) && KORB_EXC_P(r.value)) korb_bt_unwind(c, VAL2EXC(r.value), line, mid, m);
    if (!rbc) {
        if (UNLIKELY(r.state == KORB_RAISE) && !mm) CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0]));
        const RESULT tr = korb_trace_cfunc(c, slots + 1, KORB_TRE_C_RETURN, m, link, cbase[-1], r.state == KORB_NORMAL ? slots[0] : KORB_NIL);
        if (UNLIKELY(tr.state != KORB_NORMAL)) return tr;
    }
    if (UNLIKELY(r.state == KORB_RAISE) && mm) CHECK(korb_trace_c_raise(c, slots + 1, link, &slots[0]));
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
            /* korb_invoke_simple cannot install the callee's refinement set, so
             * once refinements are live a simple method is demoted on first call
             * and takes korb_invoke_method from then on. */
            if (LIKELY(!c->vm->refinements_active))
                return korb_invoke_simple(c, slots, m, argc, line, mid, self, def_class);
            m->is_simple = 0;
            if (m->refine_set != KORB_NIL) { m->simple_entry = NULL; m->opt_entries = NULL; }   /* no cache takes its entry */
        }
        if (m->simple_blk && argc == (uint32_t)m->params_cnt && LIKELY(!c->vm->refinements_active)) {   /* `def m(x) ... yield / block_given?`, with or without a block */
            slots[-(korb_sword_t)argc - 1] = self;
            return korb_invoke_blk(c, slots, m, argc, line, mid, block, def_env, KORB_CSELF_VAL(captured_self));
        }
        if (korb_opt_blk_call_p(m, argc) && LIKELY(!c->vm->refinements_active)) {   /* `def m(a, b = 1)`, any block */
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
        if (!nt) { fprintf(stderr, "koruby_precise: out of memory (unused-block names)\n"); abort(); }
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
    KORB_AUDIT_EP(base, mid);
    /* a method with keyword params consumes a trailing Hash arg as kwargs. */
    uint32_t pos_argc = argc;
    korb_value kwhash = KORB_NIL;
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
    if (UNLIKELY(npost > 32)) return korb_raise(c, slots, KORB_E_NOTIMPL, line, "too many post parameters");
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
        rest_arr = KORB_REF_GET(arr); have_rest = true;   /* C-local; no alloc until stored below */
        self = cur[0];                                  /* re-read: rest allocs may have moved it */
        if (park_block) captured_self = cur[1];
        for (uint32_t i = 0; i < npost; i++) postbuf[i] = base[avail + i];   /* capture posts (no alloc until written) */
        if (kw && kwhash != KORB_NIL) kwhash = base[pos_argc];   /* re-read GC-updated kwhash (rest allocs moved it) */
        for (uint32_t i = (uint32_t)m->params_cnt; i < pos_argc; i++) base[i] = 0;   /* clear surplus + post-source slots */
    } else if (npost > 0) {
        /* no rest: posts are the last npost args (required-after-optional). No alloc
         * here, so capture directly; the front (req+opt) keeps base[0..avail). */
        for (uint32_t i = 0; i < npost; i++) postbuf[i] = base[avail + i];
    }
    if (locals_cnt > pos_argc) memset(base + pos_argc, 0, (locals_cnt - pos_argc) * sizeof(korb_value));
    if (have_rest) base[m->rest_slot] = rest_arr;        /* after memset (rest_slot may be >= pos_argc when no surplus) */
    /* posts follow the rest slot, or the optionals (locals[params_cnt..]) when no rest. */
    const int32_t post_base = (m->rest_slot >= 0) ? m->rest_slot + 1 : m->params_cnt;
    for (uint32_t i = 0; i < npost; i++) base[post_base + i] = postbuf[i];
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
    if (kw != NULL && avail < opt_params_cnt) korb_kw_static_fill(kw, base, 0);   /* the given ones overwrite these below */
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
        uint64_t present = 0;
        for (uint32_t j = 0; j < kw->count; j++) {                  /* pass 1: present keywords (no alloc) */
            int32_t idx = (kwhash != KORB_NIL) ? korb_hash_find(VAL2HASH(kwhash), ID2SYM(kw->entries[j].mid)) : -1;
            if (idx >= 0) { base[kw->entries[j].slot] = korb_hash_pairs(VAL2HASH(kwhash))[2*idx+1]; if (j < 64) present |= (1ull << j); }
        }
        /* CRuby settles the argument ERRORS before running any default: a missing
         * required keyword wins over an unknown one, and neither lets a default's
         * side effect happen first.  Doing the scans here also keeps `kwhash` off
         * the far side of the dispatches below, where it would go stale. */
        for (uint32_t j = 0; j < kw->count; j++)                    /* missing required */
            if (!(j < 64 && (present & (1ull << j))) && !kw->entries[j].deflt)
                return korb_raise_missing_kw(c, slots, m, mid, line, kw, present);
        if (kw->kwrest_slot == -1 && kwhash != KORB_NIL &&          /* no **rest: every key must be declared */
            (kw->count > 64 || (uint32_t)__builtin_popcountll(present) != VAL2HASH(kwhash)->len))   /* all found: none unknown */
            CHECK(korb_check_unknown_kw(c, slots, m, mid, line, kwhash, kw));
        korb_kw_static_fill(kw, base, present);
        for (uint32_t j = 0; j < kw->count; j++) {                  /* pass 2: defaults (kwhash is done with) */
            if (j < 64 && (present & (1ull << j))) continue;
            RESULT dr = korb_eval_param_default(c, kw->entries[j].deflt, base + locals_cnt);
            if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
            base[kw->entries[j].slot] = dr.value;
        }
        if (kw->kwrest_slot >= 0) {                                 /* collect undeclared keys into **rest */
            korb_value *cur = base + locals_cnt;
            cur[0] = UNWRAP(korb_hash_new(c, cur, 4));              /* new kwrest hash at cur[0] */
            korb_ref kr = KORB_REF_AT(&cur[0]);
            korb_value kh = base[kw->kwrest_slot];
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
    KORB_AUDIT_EP(base, mid);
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

static inline bool korb_opt_call_p(const struct korb_method *m, uint32_t argc) {
    return m->kind == KORB_METHOD_ISEQ && m->opt_defaults != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt &&
           m->kw_info == NULL && m->rest_slot < 0 && m->post_cnt == 0 && !m->uses_block && !m->no_block;
}

/* korb_opt_call_p, the block allowed (korb_invoke_opt_blk lays it) */
static inline bool korb_opt_blk_call_p(const struct korb_method *m, uint32_t argc) {
    return m->kind == KORB_METHOD_ISEQ && m->opt_defaults != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt &&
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
    KORB_AUDIT_EP(base, mid);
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
            if (pos_argc < (uint32_t)m->params_cnt) korb_kw_static_fill(kw, base, ~gaps);
            for (uint32_t pi = pos_argc; pi < (uint32_t)m->params_cnt; pi++) {   /* optional positional defaults */
                const RESULT dr = korb_eval_param_default(c, m->opt_defaults[pi - m->req_cnt], base + locals_cnt);
                if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
                base[pi] = dr.value;
            }
            korb_kw_static_fill(kw, base, ~gaps);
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
    for (uint32_t j = 0; j < kw->count; j++) {
        for (uint32_t p = 0; p < kw_argc; p++)
            if (kw_syms[p] == kw->entries[j].mid) { base[kw->entries[j].slot] = kwbuf[p]; if (j < 64) present |= (1ull << j); break; }
    }
    /* CRuby settles the argument ERRORS before any default runs, and a missing
     * required keyword wins over an unknown one. */
    for (uint32_t j = 0; j < kw->count; j++)
        if (!(j < 64 && (present & (1ull << j))) && !kw->entries[j].deflt)
            return korb_raise_missing_kw(c, slots, m, mid, line, kw, present);
    for (uint32_t p = 0; p < kw_argc; p++) {                /* unknown keywords (no **rest here) */
        bool declared = false;
        for (uint32_t j = 0; j < kw->count; j++) if (kw_syms[p] == kw->entries[j].mid) { declared = true; break; }
        if (UNLIKELY(!declared)) return korb_raise_unknown_kw_syms(c, slots, m, mid, line, kw, kw_syms, kw_argc);
    }
    /* optional positional defaults (after the provided positionals) */
    if (pos_argc < (uint32_t)m->params_cnt) korb_kw_static_fill(kw, base, present);
    for (uint32_t pi = pos_argc; pi < (uint32_t)m->params_cnt; pi++) {
        NODE *const dflt = m->opt_defaults[pi - m->req_cnt];
        RESULT dr = korb_eval_param_default(c, dflt, base + locals_cnt);
        if (UNLIKELY(dr.state != KORB_NORMAL)) return korb_param_default_exit(c, base, locals_cnt, dr, line, mid, m);
        base[pi] = dr.value;
    }
    korb_kw_static_fill(kw, base, present);
    for (uint32_t j = 0; j < kw->count; j++) {               /* keyword defaults */
        if (j < 64 && (present & (1ull << j))) continue;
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
    const uint32_t req = variable ? iseq->u.node_entry.req_cnt : pc;
    if (UNLIKELY(npos < req || (!has_rest && npos > pc))) {
        char exp[32];
        if (has_rest)       snprintf(exp, sizeof exp, "%u+", req);
        else if (req == pc) snprintf(exp, sizeof exp, "%u", req);
        else                snprintf(exp, sizeof exp, "%u..%u", req, pc);
        return korb_raise(c, slots, KORB_E_ARGUMENT, line, "wrong number of arguments (given %u, expected %s)", npos, exp);
    }
    return RESULT_OK(KORB_NIL);
}

/* Out of line so their message buffers are not in the frame of every call that
 * binds arguments (that frame is on the C stack once per Ruby-level call). */
static __attribute__((noinline, cold)) RESULT
korb_raise_arity_count(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                       const struct korb_kw_info *kw, uint32_t pos_argc, uint32_t min_pos, uint32_t max_pos)
{
    char rk[256];
    korb_req_kw_suffix(c->vm, kw, rk, sizeof rk);
    if (m->rest_slot >= 0)
        return korb_raise_arity(c, slots, m, mid, line,
                                "wrong number of arguments (given %u, expected %u+%s)", pos_argc, min_pos, rk);
    if (min_pos == max_pos)
        return korb_raise_arity(c, slots, m, mid, line,
                                "wrong number of arguments (given %u, expected %u%s)", pos_argc, max_pos, rk);
    return korb_raise_arity(c, slots, m, mid, line,
                            "wrong number of arguments (given %u, expected %u..%u%s)", pos_argc, min_pos, max_pos, rk);
}

static __attribute__((noinline)) RESULT
korb_check_unknown_kw(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                      korb_value kwhash, const struct korb_kw_info *kw)
{
    char ukb[512];
    const uint32_t ukn = korb_unknown_kw_list(c, VAL2HASH(kwhash), kw, ukb, sizeof ukb);
    if (UNLIKELY(ukn != 0))
        return korb_raise_arity(c, slots, m, mid, line, "unknown keyword%s: %s", ukn > 1 ? "s" : "", ukb);
    return RESULT_OK(KORB_NIL);
}

/* CRuby names every undeclared keyword at once */
static __attribute__((noinline, cold)) RESULT
korb_raise_unknown_kw_syms(CTX *c, korb_value *slots, const struct korb_method *m, uint32_t mid, uint32_t line,
                           const struct korb_kw_info *kw, const uint32_t *kw_syms, uint32_t kw_argc)
{
    char ukb[512]; int uko = 0; uint32_t ukn = 0;
    for (uint32_t p = 0; p < kw_argc; p++) {
        bool declared = false;
        for (uint32_t j = 0; j < kw->count; j++) if (kw_syms[p] == kw->entries[j].mid) { declared = true; break; }
        if (declared) continue;
        if (uko < (int)sizeof ukb - 1)
            uko += snprintf(ukb + uko, sizeof ukb - uko, "%s:%s", ukn ? ", " : "", korb_sym_name(c->vm, kw_syms[p]));
        ukn++;
    }
    return korb_raise_arity(c, slots, m, mid, line, "unknown keyword%s: %s", ukn > 1 ? "s" : "", ukb);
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
RESULT
korb_call_ret_cold(CTX *c, RESULT r, korb_value flink, uint32_t mid, korb_value fid)
{
    const uint32_t line = korb_flink_line(flink);   /* decoded once here, not in every inlined tail */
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
korb_entry_exit(CTX *c, korb_value *base, uint32_t locals_cnt, RESULT r)
{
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

/* ====================================================================================================
 * 8. super
 * ==================================================================================================== */

/* `super` whose site cache answers for a plain instance with a simple method: the restage and korb_invoke_simple,
 * without korb_super_slow's frame and its kind cascade (a hit paid ~260 instructions there, mb66 sp; YJIT 101 for
 * the whole call).  Anything else takes korb_super_slow, which fills the cache. */
__attribute__((no_stack_protector)) RESULT
korb_super(CTX *c, korb_value *slots, uint32_t mid, uint32_t line, uint32_t argc,
           korb_value entry_cell, korb_value self, NODE *block, korb_value *def_env, korb_value captured_self,
           const korb_value *frame_base, struct korb_supcache *const sc)
{
    struct korb_vm *const vm = c->vm;
    if (LIKELY(sc != NULL) && ((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD && LIKELY(mid != vm->mid_dm_super) &&
        KORB_OBJECT_P(self) && !(((const AroObjectHeader *)(uintptr_t)self)->flags & KORB_FL_HAS_KLASS) &&
        sc->serial == vm->method_serial && sc->klass == VAL2OBJ(self)->klass &&
        sc->cur == (const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u) && sc->m != NULL &&
        sc->m->kind == KORB_METHOD_ISEQ && LIKELY(!vm->refinements_active) &&
        (sc->m->is_simple || ((sc->m->simple_entry != NULL || sc->m->opt_entries != NULL) && (block == NULL || !sc->m->uses_block)))) {
        struct korb_method *const m = sc->m;
        for (uint32_t j = 0; j < argc; j++) slots[4 + j] = slots[-(korb_sword_t)argc + j];
        slots[0] = 0;
        slots[1] = korb_flink_from_base(c, frame_base, korb_flink_line_bits(line), &slots[1]);
        slots[2] = 0;
        slots[3] = self;
        korb_value *const cur = slots + 4 + argc;
        /* the method's own entry SD (constants folded), as a cached send: its simple entry, or the optionals' entry
         * for this argc; a block-using method only when no block rides along (the entry zeroes the block cells) */
        NODE *const e = (m->simple_entry != NULL && argc == (uint32_t)m->params_cnt) ? m->simple_entry
                      : (m->opt_entries != NULL && argc >= m->req_cnt && argc <= (uint32_t)m->params_cnt) ? m->opt_entries[argc - m->req_cnt]
                      : NULL;
        if (e != NULL) {
            korb_id_set(cur - argc, (korb_value)((uintptr_t)m | KORB_FID_METHOD));
            const RESULT r = (*e->head.dispatcher)(c, e, cur);
            if (LIKELY(r.state == KORB_NORMAL)) return r;
            return korb_call_ret_cold(c, r, slots[1], mid, korb_id_get(cur - argc));
        }
        if (m->is_simple) return korb_invoke_simple(c, cur, m, argc, line, mid, self, sc->def_class);
        return korb_invoke_method(c, cur, m, argc, line, mid, self, sc->def_class, block, def_env, captured_self);
    }
    return korb_super_slow(c, slots, mid, line, argc, entry_cell, self, block, def_env, captured_self, frame_base, sc);
}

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
            sc->serial = c->vm->method_serial; sc->klass = dk; sc->cur = cur; sc->m = m; sc->def_class = found_def;
        }
    } else m = korb_super_find(c, mid, entry_cell, self, &found_def);
    const korb_value def_class = (((uintptr_t)entry_cell & 7u) == KORB_FID_METHOD)
        ? ((const struct korb_method *)((uintptr_t)entry_cell & ~(uintptr_t)7u))->owner : KORB_NIL;
    korb_value expected = KORB_NIL;                     /* `obj.instance_eval { super }`: the class self must be of */
    if (UNLIKELY(in_block) && KORB_CLASS_P(def_class) && !VAL2CLASS(def_class)->is_singleton && !korb_obj_kind_of_p(c, self, def_class)) {
        if (!VAL2CLASS(def_class)->is_module) expected = def_class;
        else {                                            /* a module's method: the class it was called through (CRuby's iclass) */
            const korb_value *const home = frame_base ? korb_block_home_base(c->vm, frame_base) : NULL;
            if (home != NULL) expected = korb_class_obj_of(c, home[-1]);
            if (KORB_CLASS_P(expected) && korb_obj_kind_of_p(c, self, expected)) expected = KORB_NIL;   /* a refinement's: self is the refined class's */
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
        if (mid == vm->mid_aref && KORB_CLASS_P(self)) {   /* the builtin Array.[] / Hash.[] / Set.[] has no table entry */
            const enum korb_class bb = korb_builtin_base_class(vm, self);
            if (bb == KORB_C_ARRAY || bb == KORB_C_HASH || bb == KORB_C_SET) {
                for (uint32_t j = 0; j < argc; j++) slots[2 + j] = slots[-(korb_sword_t)argc + j];
                slots[0] = captured_self;                  /* park in a scanned slot for the cself ptr */
                slots[1] = self;
                vm->super_aref_skip = true;                /* the user's own `[]` is skipped once */
                c->carry_base = frame_base; c->carry_line_bits = korb_flink_line_bits(line);
                const RESULT r = korb_send_impl(c, slots + 2 + argc, mid, line, argc, block, def_env, &slots[0]);
                vm->super_aref_skip = false;
                return r;
            }
        }
        /* Nothing above def_class: CRuby runs the #method_missing protocol (the
         * default one is what raises NoMethodError), so a user-defined
         * #method_missing sees it — that is how `super` past an undef'd method
         * lands there. */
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
            c->mm_vis_mid = 0;
            c->carry_base = frame_base; c->carry_line_bits = korb_flink_line_bits(line);   /* the frame this `super` is in (the restage loses the cell) */
            return korb_send_impl(c, slots + 3 + argc, vm->mid_method_missing, line,
                                  argc + 1, block, def_env, &slots[0]);
        }
        { char rdb[128];
          slots[0] = self;                                 /* root across the raise + ivar_set allocs */
          RESULT r = korb_raise(c, slots + 1, KORB_E_NOMETHOD, line, "super: no superclass method '%s' for %s",
                                korb_sym_name(vm, mid), korb_recv_desc(c, slots + 1, self, rdb, sizeof rdb));
          if (LIKELY(KORB_EXC_P(r.value))) {               /* NoMethodError#name / #receiver */
              slots[1] = r.value;
              const korb_ref eref = KORB_REF_AT(&slots[1]);
              korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__name", 7)), ID2SYM(mid));
              korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__has_recv", 11)), KORB_TRUE);
              korb_exc_ivar_set(c, slots + 2, eref, ID2SYM(korb_intern_lit(vm, "@__receiver", 11)), slots[0]);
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
        slots[0] = self;                          /* captured_self = receiver (rooted scanned slot) */
        slots[1] = captured_self;                 /* park for the forwarded block's cself pointer */
        const struct korb_method *const dm_saved = c->dm_entry;
        c->dm_entry = m;                          /* chained super out of this body */
        /* the refinements where the block was written (rspec's `let` memo calls it by super from its own file) */
        const bool dm_refine = UNLIKELY(c->vm->refinements_active) && p->refine_set != KORB_NIL &&
                               p->refine_set != c->refinements;
        if (dm_refine) { korb_refine_push(c); c->refinements = p->refine_set; }
        /* The block rides along and the body binds its args method-shaped, as
         * the ordinary DM dispatch does — `super(*a) { }` into a
         * define_method'd parent must reach its `&blk` (rspec-core redefines
         * `it` that way over its own define_method'd one). */
        RESULT r = korb_block_yield_full(c, slots + 2, p->iseq, (korb_value *)(uintptr_t)p->env,
                                         &slots[-(korb_sword_t)argc], argc, &slots[0],
                                         block, def_env, &slots[1], 2);
        if (dm_refine) korb_refine_pop(c);
        c->dm_entry = dm_saved;
        if (r.state == KORB_RETURN) { r.state = KORB_NORMAL; c->return_target = NULL; }   /* return-from-method */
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
    if (LIKELY(!c->vm->refinements_active)) {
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
    const korb_value def_class = cur ? (cur->super_owner != KORB_NIL ? cur->super_owner : cur->owner) : KORB_NIL;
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
            if (cur->mro_occ) m = korb_method_occ(c->vm, m, cur->mro_occ);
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
        korb_value mro[256];
        const int n = korb_linearize_mro(korb_dispatch_class(c, self), mro, 256);
        int di = -1;
        for (int i = 0, seen = 0; i < n; i++)            /* the occurrence this frame runs as */
            if (mro[i] == walk_from) { di = i; if (seen++ == (int)(cur ? cur->mro_occ : 0)) break; }
        if (di < 0 && KORB_CLASS_P(rtarget)) {           /* the target is not self's ancestor any more */
            /* a refined module's method bound onto an object without it: the refinement's superclass is the module */
            m = korb_class_find_method(VAL2CLASS(rtarget)->is_module ? rtarget : korb_dispatch_class(c, self), mid, &found_def);
            if (out_def_class) *out_def_class = found_def;
            return m;
        }
        int from = di + 1;
        if (di >= 0 && KORB_CLASS_P(rtarget)) {          /* the target's own lookup: its prepended modules first */
            korb_value tm[256];
            const int tn = korb_linearize_mro(rtarget, tm, 256);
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
                uint32_t occ = 0;
                for (int i = 0; i < fi; i++) occ += (mro[i] == own);
                if (UNLIKELY(occ != 0)) m = korb_method_occ(c->vm, m, occ);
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

/* `super` in a proc that outlived its define_method'd body: the entry in self's MRO
 * whose body proc is a block on the lexical chain (c->dm_entry is gone by then). */
static const struct korb_method *
korb_dm_entry_on_chain(CTX *c, korb_value self, const korb_value *const frame_base)
{
    korb_value mro[256];
    const int n = korb_linearize_mro(korb_dispatch_class(c, self), mro, 256);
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
