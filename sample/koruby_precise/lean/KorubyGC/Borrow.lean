/-
  借用（`ARO_BORROW`）: 動く buffer の中を指す生のポインタを、GC をまたいで読まない。関数をまたぐ。

  - 対象: codeql/borrow_after_gc.ql（関数の中）と codeql/borrow_into_gc_call.ql（借用を「GC の後で読む」
    引数に渡さない）。後者は引数ごとの要約 `readsAfterGc(f, i)` を呼び出しの鎖で閉じる。
  - 値は `nil`（文字列リテラル・スタックの写しなど、動かない所）か `bor e`（GC の世代 `e` に得た借用）。
    GC は敵で、起きれば世代が進み、前の世代の借用はすべて無効になる（起きないこともある）。
  - 要約 `Sum`（`mg f` = f は GC を起こしうる、`rag f i` = f は i 番目の引数を GC の後で読みうる）は与える。
    検査器 `chkL` は各関数の本体を 1 度ずつ見て、要約が閉じていること（GC の後の引数の使用には `rag`、
    GC を起こす文には `mg`）と、関数の中の規則を確かめる。CodeQL の最小不動点は閉じた要約の 1 つ。
  - 主定理 `main_sound`: 検査を通る program は、どの GC の起き方でも古い借用を読まない。
  - 負の対照 `gap`: 呼び出し先が引数をローカルに写してから GC の後に読む形。写しを追わない検査器
    （2026-12-02 までの borrow_into_gc_call.ql、`fc := false`）は通すが、壊れる実行があり、
    したがって写しを追う検査器はどの要約でも通さない（`gap_rejected`、主定理から）。
  - 範囲外: 分岐とループ（RootingCF の手で足せる）、引数の評価順（unsequenced_gc_arg.ql）、
    借用の構造体・大域への逃げ（borrow_escape.ql）、`korb_io_wr_p` の設計上の例外（信頼の境界）。
-/
namespace KorubyGC.Borrow

/-! ## 構文と意味 -/

inductive Val where
  | nil
  | bor (e : Nat)
  deriving DecidableEq, Repr

inductive Stmt where
  | derive (x : Nat)                 -- x = korb_str_ptr(...)（ARO_BORROW の accessor）
  | lit (x : Nat)                    -- x = "lit" / スタックの写し
  | copy (x y : Nat)                 -- x = y（ポインタのローカル・オフセット・キャスト）
  | read (x : Nat)                   -- *x
  | test (x : Nat)                   -- x == NULL など: 中身は読まない
  | gc                               -- GC を起こしうる呼び出し
  | call (g : Nat) (xs : List Nat)   -- g(xs...)
  deriving Repr

structure Fn where
  nparams : Nat
  body : List Stmt

abbrev Prog := List Fn
def Prog.fn (p : Prog) (g : Nat) : Fn := p.getD g ⟨0, []⟩

abbrev Env := Nat → Val
def upd (env : Env) (x : Nat) (v : Val) : Env := fun z => if z = x then v else env z

/-- 呼び出し先の初めの環境: 引数は仮引数へ、残りのローカルは nil。 -/
def argEnv (n : Nat) (env : Env) (xs : List Nat) : Env :=
  fun z => if z < n then (match xs[z]? with | some y => env y | none => .nil) else .nil

inductive Res where
  | ok (ep : Nat) (env : Env)
  | fault

/-- `ep` は今の GC の世代。 -/
inductive Exec (p : Prog) : Nat → Env → List Stmt → Res → Prop where
  | nil {ep env} : Exec p ep env [] (.ok ep env)
  | derive {ep env x ss r} : Exec p ep (upd env x (.bor ep)) ss r → Exec p ep env (.derive x :: ss) r
  | lit {ep env x ss r} : Exec p ep (upd env x .nil) ss r → Exec p ep env (.lit x :: ss) r
  | copy {ep env x y ss r} : Exec p ep (upd env x (env y)) ss r → Exec p ep env (.copy x y :: ss) r
  | readOk {ep env x ss r} : (∀ e, env x = .bor e → e = ep) → Exec p ep env ss r →
      Exec p ep env (.read x :: ss) r
  | readFault {ep env x ss e} : env x = .bor e → e ≠ ep → Exec p ep env (.read x :: ss) .fault
  | test {ep env x ss r} : Exec p ep env ss r → Exec p ep env (.test x :: ss) r
  | gcStay {ep env ss r} : Exec p ep env ss r → Exec p ep env (.gc :: ss) r
  | gcMove {ep env ss r} : Exec p (ep + 1) env ss r → Exec p ep env (.gc :: ss) r
  | callOk {ep env g xs ss r ep' env'} :
      Exec p ep (argEnv (p.fn g).nparams env xs) (p.fn g).body (.ok ep' env') →
      Exec p ep' env ss r → Exec p ep env (.call g xs :: ss) r
  | callFault {ep env g xs ss} :
      Exec p ep (argEnv (p.fn g).nparams env xs) (p.fn g).body .fault → Exec p ep env (.call g xs :: ss) .fault

/-! ## 検査器 -/

/-- ローカルが持つもの: 動かない値・借用（`g` = 作ってから GC 点を過ぎた）・i 番目の引数の受け取った値。 -/
inductive Tag where
  | lit
  | der (g : Bool)
  | par (i : Nat)
  deriving DecidableEq, Repr

structure Abs where
  gcd : Bool          -- 関数に入ってから GC 点を過ぎた
  tag : Nat → Tag

def Abs.set (a : Abs) (x : Nat) (t : Tag) : Abs := { a with tag := fun z => if z = x then t else a.tag z }

def havoc (a : Abs) : Abs :=
  { gcd := true, tag := fun z => match a.tag z with | .der _ => .der true | t => t }

structure Sum where
  mg  : Nat → Bool
  rag : Nat → Nat → Bool

/-- 読む: 古いかもしれない借用は読まない（borrow_after_gc）。GC の後に引数を読むなら `rag f i`。 -/
def readOK (s : Sum) (f : Nat) (a : Abs) : Tag → Bool
  | .lit => true
  | .der g => !g
  | .par i => !a.gcd || s.rag f i

/-- 引数に渡す（`r` = 呼び出し先がその位置を GC の後で読む）: 借用は `r` でない位置にだけ渡す
    （borrow_into_gc_call）。受け取った引数を渡すなら、GC の前で `r` でないか、さもなくば `rag f i`。 -/
def argOK (s : Sum) (f : Nat) (a : Abs) (r : Bool) : Tag → Bool
  | .lit => true
  | .der g => !g && !r
  | .par i => (!a.gcd && !r) || s.rag f i

def argsOK (s : Sum) (f g : Nat) (a : Abs) (xs : List Nat) : Bool :=
  (List.range xs.length).all fun j => argOK s f a (s.rag g j) (a.tag (xs.getD j 0))

/-- `fc` = ローカルへの写しで引数を追う（false は 2026-12-02 までのクエリ: 写しは追わない値になる）。 -/
def step (fc : Bool) (s : Sum) (f : Nat) (a : Abs) : Stmt → Option Abs
  | .derive x => some (a.set x (.der false))
  | .lit x => some (a.set x .lit)
  | .copy x y => some (a.set x (if fc then a.tag y else match a.tag y with | .par _ => .lit | t => t))
  | .read x => if readOK s f a (a.tag x) then some a else none
  | .test _ => some a
  | .gc => if s.mg f then some (havoc a) else none
  | .call g xs =>
      if argsOK s f g a xs then
        (if s.mg g then (if s.mg f then some (havoc a) else none) else some a)
      else none

def chkL (fc : Bool) (s : Sum) (f : Nat) (a : Abs) : List Stmt → Bool
  | [] => true
  | st :: ss => match step fc s f a st with
    | none => false
    | some a' => chkL fc s f a' ss

def initAbs (n : Nat) : Abs := { gcd := false, tag := fun z => if z < n then .par z else .lit }

def progOK (fc : Bool) (s : Sum) (p : Prog) : Bool :=
  (List.range p.length).all fun g => chkL fc s g (initAbs (p.fn g).nparams) (p.fn g).body

/-! ## 健全性 -/

/-- 関数の枠の中の対応: `e0` は入ったときの世代、`args` は受け取った値（= 初めの環境）。 -/
def Rel (e0 : Nat) (args : Env) (a : Abs) (ep : Nat) (env : Env) : Prop :=
  (a.gcd = false → ep = e0) ∧
  ∀ x, match a.tag x with
    | .lit => env x = .nil
    | .der false => env x = .bor ep
    | .der true => True
    | .par i => env x = args i

/-- 受け取った値は動かない値か、入ったときに有効で、GC の後には読まれない位置の借用。 -/
def ArgsGood (s : Sum) (f e0 : Nat) (args : Env) : Prop :=
  ∀ i, args i = .nil ∨ (args i = .bor e0 ∧ s.rag f i = false)

theorem progOK_fn {fc s p} (h : progOK fc s p = true) (g : Nat) :
    chkL fc s g (initAbs (p.fn g).nparams) (p.fn g).body = true := by
  by_cases hg : g < p.length
  · unfold progOK at h
    rw [List.all_eq_true] at h
    exact h g (List.mem_range.mpr hg)
  · have : p.fn g = ⟨0, []⟩ := by
      simp only [Prog.fn, List.getD]
      rw [List.getElem?_eq_none (by omega)]
      rfl
    rw [this]; rfl

theorem Rel_set {e0 args a ep env x t v}
    (h : Rel e0 args a ep env)
    (hv : match t with
      | .lit => v = .nil | .der false => v = .bor ep | .der true => True | .par i => v = args i) :
    Rel e0 args (a.set x t) ep (upd env x v) := by
  refine ⟨h.1, fun z => ?_⟩
  simp only [Abs.set, upd]
  by_cases hz : z = x
  · simp only [hz, ite_true]; exact hv
  · simp only [hz, ite_false]; exact h.2 z

theorem Rel_havoc {e0 args a ep env ep'} (h : Rel e0 args a ep env) :
    Rel e0 args (havoc a) ep' env := by
  refine ⟨fun h' => by simp [havoc] at h', fun z => ?_⟩
  have hz := h.2 z
  simp only [havoc]
  cases ht : a.tag z with
  | lit => simp only [ht] at hz; exact hz
  | der g => trivial
  | par i => simp only [ht] at hz; exact hz

/-- 読んでも古い借用ではない。 -/
theorem read_safe {s f e0 args a ep env x} (hr : readOK s f a (a.tag x) = true)
    (hR : Rel e0 args a ep env) (hA : ArgsGood s f e0 args) : ∀ e, env x = .bor e → e = ep := by
  intro e he
  have hz := hR.2 x
  cases ht : a.tag x with
  | lit => simp only [ht] at hz; rw [hz] at he; cases he
  | der g =>
    cases g with
    | true => simp [ht, readOK] at hr
    | false => simp only [ht] at hz; rw [hz] at he; cases he; rfl
  | par i =>
    simp only [ht] at hz
    rw [hz] at he
    simp only [ht, readOK, Bool.or_eq_true, Bool.not_eq_true'] at hr
    rcases hA i with hn | ⟨hb, hrag⟩
    · rw [hn] at he; cases he
    · rcases hr with hg | hrg
      · rw [hb] at he; cases he; exact (hR.1 hg).symm
      · rw [hrg] at hrag; cases hrag

/-- 渡した値は、呼び出し先の `ArgsGood` を満たす。 -/
theorem args_good {s f g e0 args a ep env xs} (hc : argsOK s f g a xs = true)
    (hR : Rel e0 args a ep env) (hA : ArgsGood s f e0 args) (n : Nat) :
    ArgsGood s g ep (argEnv n env xs) := by
  intro i
  simp only [argEnv]
  by_cases hi : i < n
  · simp only [hi, ite_true]
    cases hx : xs[i]? with
    | none => exact Or.inl rfl
    | some y =>
      simp only
      have hlt : i < xs.length := by
        rcases List.getElem?_eq_some_iff.mp hx with ⟨h, _⟩; exact h
      have hy : xs.getD i 0 = y := by simp [List.getD, hx]
      unfold argsOK at hc
      rw [List.all_eq_true] at hc
      have hi' := hc i (List.mem_range.mpr hlt)
      rw [hy] at hi'
      have hz := hR.2 y
      cases ht : a.tag y with
      | lit => simp only [ht] at hz; exact Or.inl hz
      | der d =>
        cases d with
        | true => simp [ht, argOK] at hi'
        | false =>
          simp only [ht] at hz
          simp only [ht, argOK, Bool.not_false, Bool.true_and, Bool.not_eq_true'] at hi'
          exact Or.inr ⟨hz, hi'⟩
      | par k =>
        simp only [ht] at hz
        rw [hz]
        simp only [ht, argOK, Bool.or_eq_true, Bool.and_eq_true, Bool.not_eq_true'] at hi'
        rcases hA k with hn | ⟨hb, hrag⟩
        · exact Or.inl hn
        · rcases hi' with ⟨hg, hr⟩ | hrk
          · exact Or.inr ⟨by rw [hb, hR.1 hg], hr⟩
          · rw [hrk] at hrag; cases hrag
  · simp [hi]

theorem Rel_init (n : Nat) (args : Env) (e0 : Nat) (hargs : ∀ z, n ≤ z → args z = .nil) :
    Rel e0 args (initAbs n) e0 args := by
  refine ⟨fun _ => rfl, fun z => ?_⟩
  simp only [initAbs]
  by_cases hz : z < n
  · simp only [hz, ite_true]
  · simp only [hz, ite_false]; exact hargs z (by omega)

theorem argEnv_out (n : Nat) (env : Env) (xs : List Nat) : ∀ z, n ≤ z → argEnv n env xs z = .nil := by
  intro z hz
  simp only [argEnv]
  simp only [show ¬ z < n by omega, ite_false]

theorem chkL_cons {fc s f a st ss} (h : chkL fc s f a (st :: ss) = true) :
    ∃ a', step fc s f a st = some a' ∧ chkL fc s f a' ss = true := by
  simp only [chkL] at h
  cases hs : step fc s f a st with
  | none => rw [hs] at h; cases h
  | some a' => rw [hs] at h; exact ⟨a', rfl, h⟩

theorem step_read {fc s f a x a'} (h : step fc s f a (.read x) = some a') :
    readOK s f a (a.tag x) = true ∧ a' = a := by
  simp only [step] at h
  split at h
  · rename_i hr; cases h; exact ⟨hr, rfl⟩
  · cases h

theorem step_gc {fc s f a a'} (h : step fc s f a .gc = some a') : s.mg f = true ∧ a' = havoc a := by
  simp only [step] at h
  split at h
  · rename_i hm; cases h; exact ⟨hm, rfl⟩
  · cases h

theorem step_call {fc s f a g xs a'} (h : step fc s f a (.call g xs) = some a') :
    argsOK s f g a xs = true ∧
      ((s.mg g = true ∧ s.mg f = true ∧ a' = havoc a) ∨ (s.mg g = false ∧ a' = a)) := by
  simp only [step] at h
  split at h
  · rename_i hc
    refine ⟨hc, ?_⟩
    split at h
    · rename_i hg
      split at h
      · rename_i hf; cases h; exact Or.inl ⟨hg, hf, rfl⟩
      · cases h
    · rename_i hg; cases h; exact Or.inr ⟨by simpa using hg, rfl⟩
  · cases h

/-- 主定理（関数の本体）: 検査を通る本体は fault せず、`mg f` でなければ世代を進めない。 -/
theorem exec_sound {s p} (hp : progOK true s p = true) {ep env ss r} (hx : Exec p ep env ss r) :
    ∀ f a e0 args, chkL true s f a ss = true → Rel e0 args a ep env → ArgsGood s f e0 args →
      (r = .fault → False) ∧ (∀ ep' env', r = .ok ep' env' → s.mg f = false → ep' = ep) := by
  induction hx with
  | nil =>
    intro f a e0 args _ _ _
    exact ⟨fun h => (nomatch h), fun _ _ h _ => by cases h; rfl⟩
  | @derive ep env x ss r _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc⟩ := chkL_cons hc
    simp only [step] at hs; cases hs
    exact ih f _ e0 args hc (Rel_set hR rfl) hA
  | @lit ep env x ss r _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc⟩ := chkL_cons hc
    simp only [step] at hs; cases hs
    exact ih f _ e0 args hc (Rel_set hR rfl) hA
  | @copy ep env x y ss r _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc⟩ := chkL_cons hc
    simp only [step, ite_true] at hs; cases hs
    refine ih f _ e0 args hc (Rel_set hR ?_) hA
    have hz := hR.2 y
    cases ht : a.tag y with
    | lit => simp only [ht] at hz; exact hz
    | der d => cases d <;> simp only [ht] at hz ⊢ <;> first | exact hz | trivial
    | par i => simp only [ht] at hz; exact hz
  | @readOk ep env x ss r _ _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc'⟩ := chkL_cons hc
    obtain ⟨_, he⟩ := step_read hs
    rw [he] at hc'
    exact ih f a e0 args hc' hR hA
  | @readFault ep env x ss e he hne =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, _⟩ := chkL_cons hc
    obtain ⟨hr, _⟩ := step_read hs
    exact absurd (read_safe hr hR hA e he) hne
  | @test ep env x ss r _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc⟩ := chkL_cons hc
    simp only [step] at hs; cases hs
    exact ih f a e0 args hc hR hA
  | @gcStay ep env ss r _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc⟩ := chkL_cons hc
    obtain ⟨hm, rfl⟩ := step_gc hs
    refine ⟨(ih f _ e0 args hc (Rel_havoc hR) hA).1, fun _ _ _ h => ?_⟩
    rw [hm] at h; cases h
  | @gcMove ep env ss r _ ih =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc⟩ := chkL_cons hc
    obtain ⟨hm, rfl⟩ := step_gc hs
    refine ⟨(ih f _ e0 args hc (Rel_havoc hR) hA).1, fun _ _ _ h => ?_⟩
    rw [hm] at h; cases h
  | @callOk ep env g xs ss r ep1 env1 _ _ ihb ihk =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, hc'⟩ := chkL_cons hc
    obtain ⟨hargs, ⟨_, hmf, he⟩ | ⟨hmg, he⟩⟩ := step_call hs <;> rw [he] at hc'
    · refine ⟨(ihk f _ e0 args hc' (Rel_havoc hR) hA).1, fun _ _ _ h => ?_⟩
      rw [hmf] at h; cases h
    · have hb := ihb g _ ep _ (progOK_fn hp g)
        (Rel_init _ _ ep (argEnv_out _ env xs)) (args_good hargs hR hA _)
      have he' : ep1 = ep := hb.2 ep1 env1 rfl hmg
      subst he'
      exact ihk f a e0 args hc' hR hA
  | @callFault ep env g xs ss _ ihb =>
    intro f a e0 args hc hR hA
    obtain ⟨a', hs, _⟩ := chkL_cons hc
    obtain ⟨hargs, _⟩ := step_call hs
    have hb := ihb g _ ep _ (progOK_fn hp g)
      (Rel_init _ _ ep (argEnv_out _ env xs)) (args_good hargs hR hA _)
    exact ⟨hb.1, fun _ _ h => (nomatch h)⟩

/-- 入口（関数 0、引数なし）から走らせて、どの GC の起き方でも古い借用を読まない。 -/
theorem main_sound {s p ep r} (hp : progOK true s p = true)
    (hx : Exec p ep (fun _ => .nil) (p.fn 0).body r) : r = .fault → False := by
  have hc := progOK_fn hp 0
  refine (exec_sound hp hx 0 (initAbs (p.fn 0).nparams) ep (fun _ => .nil) hc ?_ ?_).1
  · exact Rel_init _ _ ep (fun _ _ => rfl)
  · intro i; exact Or.inl rfl

/-! ## 負の対照: 写しを追わない検査器の穴（2026-12-02 に CodeQL で確かめた形） -/

/-- 0: `alias_then_alloc(c, s, sb_data(str))`、1: `q = bytes; korb_alloc(...); sink(q[0]);`
    （codeql/test/borrow_arg_cases.c の case_gap_alias）。 -/
def gap : Prog :=
  [ ⟨0, [.derive 0, .call 1 [0]]⟩,
    ⟨1, [.copy 1 0, .gc, .read 1]⟩ ]

def gapSum : Sum := { mg := fun _ => true, rag := fun _ _ => false }

/-- 写しを追わない検査器は通す。 -/
example : progOK false gapSum gap = true := by decide

/-- 実際に壊れる: 借用を渡し、呼び出し先で GC が buffer を動かしてから、写しを通して読む。 -/
theorem gap_faults : Exec gap 0 (fun _ => .nil) (gap.fn 0).body .fault := by
  refine .derive (.callFault ?_)
  refine .copy (.gcMove (.readFault (e := 0) ?_ (by decide)))
  rfl

/-- 写しを追う検査器は、どの要約でも通さない（主定理から）。 -/
theorem gap_rejected (s : Sum) : progOK true s gap = false := by
  cases h : progOK true s gap with
  | false => rfl
  | true => exact absurd rfl (main_sound h gap_faults)

/-- 正の例: 呼び出し先が GC の後に借用を作り直す（case_ok_refind の形）と、GC の後は引数を
    NULL 検査だけする（case_ok_test_only の形）。 -/
def okProg : Prog :=
  [ ⟨0, [.derive 0, .call 1 [0], .derive 0, .call 2 [0]]⟩,
    ⟨1, [.gc, .derive 1, .read 1]⟩,
    ⟨1, [.read 0, .gc, .test 0]⟩ ]

def okSum : Sum := { mg := fun _ => true, rag := fun _ _ => false }

example : progOK true okSum okProg = true := by decide

example {ep r} (hx : Exec okProg ep (fun _ => .nil) (okProg.fn 0).body r) : r = .fault → False :=
  main_sound (s := okSum) (by decide) hx

end KorubyGC.Borrow
