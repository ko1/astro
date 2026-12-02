/-
  Rooting に分岐とループを足す（命令の意味 `Step` と 1 命令の検査 `step?` は Rooting.lean のもの）。

  - 分岐の条件は、1 回の実行の中で変わらない旗（`env c`）。C の `const bool kw_parked` のように、同じ旗で
    2 回分岐すれば同じ側に進む。ループは任意の回数回る。
  - 検査器 `checkS env` は経路を区別する（旗ごとに検査する）。ループは不動点を探す（前と後の共通部分を取り、
    それ以上弱くならなくなれば止める）。状態は有限のリスト（`AbsL`）で持ち、1 命令の検査は Rooting の
    `step?` と同じ（`stepL_abs`）。
  - 主定理 `exec_sound`: 検査を通るなら、その旗の下のどの実行も fault しない。
  - CodeQL のクエリは合流で値を混ぜる（経路を区別しない、`checkPI`）。`korb_invoke_method` の `kwhash`
    （codeql/run.sh の value-read の 8 件）の形を `kw` に置き、`checkPI` は弾くが `checkS` はどちらの旗でも通し、
    したがってどの実行も fault しないことを示す（`kw_safe`）。
-/
import KorubyGC.Rooting

namespace KorubyGC.RootingCF
open KorubyGC.Rooting

/-! ## 構文と意味 -/

inductive Stmt where
  | skip
  | ins  (i : Instr)
  | seq  (p q : Stmt)
  | ite  (c : Nat) (p q : Stmt)   -- if (env c) p else q
  | loop (p : Stmt)               -- while (...) p（回数は任意）

inductive Exec (env : Nat → Bool) : St → Stmt → Out → Prop where
  | skip (s : St) : Exec env s .skip (.ok s)
  | ins {s : St} {i : Instr} {o : Out} : Step s i o → Exec env s (.ins i) o
  | seqOk {s s1 : St} {p q : Stmt} {o : Out} :
      Exec env s p (.ok s1) → Exec env s1 q o → Exec env s (.seq p q) o
  | seqFault {s : St} {p q : Stmt} : Exec env s p .fault → Exec env s (.seq p q) .fault
  | iteT {s : St} {c : Nat} {p q : Stmt} {o : Out} : env c = true → Exec env s p o → Exec env s (.ite c p q) o
  | iteF {s : St} {c : Nat} {p q : Stmt} {o : Out} : env c = false → Exec env s q o → Exec env s (.ite c p q) o
  | loopDone (s : St) (p : Stmt) : Exec env s (.loop p) (.ok s)
  | loopOk {s s1 : St} {p : Stmt} {o : Out} :
      Exec env s p (.ok s1) → Exec env s1 (.loop p) o → Exec env s (.loop p) o
  | loopFault {s : St} {p : Stmt} : Exec env s p .fault → Exec env s (.loop p) .fault

/-! ## 検査器（状態は有限のリスト） -/

structure AbsL where
  fresh : List Nat   -- 最後の GC 点より後に得た値を持つ C ローカル
  safe  : List Nat   -- 有効な値を持つ slot
  top   : Nat

def AbsL.abs (a : AbsL) : Abs :=
  { fresh := fun x => decide (x ∈ a.fresh), safe := fun i => decide (i ∈ a.safe), top := a.top }

def stepL? (a : AbsL) : Instr → Option AbsL
  | .alloc x       => some { fresh := [x], safe := a.safe.filter (· < a.top), top := a.top }
  | .call .maygc b => if a.top ≤ b then some { fresh := [], safe := a.safe.filter (· < a.top), top := a.top } else none
  | .call .nogc b  => if a.top ≤ b then some { a with safe := a.safe.filter (· < b) } else none
  | .push x    => if x ∈ a.fresh then some { a with safe := a.top :: a.safe, top := a.top + 1 } else none
  | .put i x   => if x ∈ a.fresh then some { a with safe := i :: a.safe } else none
  | .get x i   => some { a with fresh := if i ∈ a.safe then x :: a.fresh else a.fresh.filter (· ≠ x) }
  | .use x     => if x ∈ a.fresh then some a else none
  | .save x    => some { a with fresh := x :: a.fresh }
  | .restore x => if x ∈ a.fresh then some a else none
  | .imm x _   => some { a with fresh := x :: a.fresh }

/-- a の知っていることは、すべて b も知っている（b が成り立てば a も成り立つ）。 -/
def sub (a b : AbsL) : Bool :=
  a.top == b.top && a.fresh.all (· ∈ b.fresh) && a.safe.all (· ∈ b.safe)

def meet (a b : AbsL) : AbsL :=
  { fresh := a.fresh.filter (· ∈ b.fresh), safe := a.safe.filter (· ∈ b.safe), top := a.top }

/-- ループの不動点: f a が a より弱ければ共通部分で回り直す。燃料が尽きたら諦める。 -/
def loopFix (f : AbsL → Option AbsL) : Nat → AbsL → Option AbsL
  | 0,     _ => none
  | n + 1, a => match f a with
    | none   => none
    | some b => if sub a b then some a else loopFix f n (meet a b)

def fuel (a : AbsL) : Nat := a.fresh.length + a.safe.length + 1

/-- 経路を区別する検査器（旗ごと）。 -/
def checkS (env : Nat → Bool) : AbsL → Stmt → Option AbsL
  | a, .skip       => some a
  | a, .ins i      => stepL? a i
  | a, .seq p q    => match checkS env a p with
    | none    => none
    | some a1 => checkS env a1 q
  | a, .ite c p q  => if env c then checkS env a p else checkS env a q
  | a, .loop p     => loopFix (fun x => checkS env x p) (fuel a) a

/-- 経路を区別しない検査器（CodeQL のクエリの近似）: 分岐の両側を検査して合流で共通部分を取る。 -/
def checkPI : AbsL → Stmt → Option AbsL
  | a, .skip       => some a
  | a, .ins i      => stepL? a i
  | a, .seq p q    => match checkPI a p with
    | none    => none
    | some a1 => checkPI a1 q
  | a, .ite _ p q  => match checkPI a p, checkPI a q with
    | some b1, some b2 => if b1.top = b2.top then some (meet b1 b2) else none
    | _, _ => none
  | a, .loop p     => loopFix (fun x => checkPI x p) (fuel a) a

/-! ## 健全性 -/

theorem abs_eq {x y : Abs} (h1 : x.fresh = y.fresh) (h2 : x.safe = y.safe) (h3 : x.top = y.top) : x = y := by
  cases x; cases y; simp_all

/-- 残りの等式（`some X = some (b.abs)`）を、欄ごとに関数の外延性で閉じる。 -/
macro "absfin" : tactic => `(tactic| (
  congr 1; apply abs_eq <;> (try funext y) <;>
    (try simp [AbsL.abs, upd, gcPoint, List.mem_filter, List.mem_cons]) <;>
    (try rw [Bool.eq_iff_iff]) <;> (try split) <;>
    (try simp only [Bool.and_eq_true, Bool.or_eq_true, decide_eq_true_iff]) <;> (try simp_all) <;>
    (try (intro _; exact decide_eq_true_iff)) <;> (try (split <;> simp_all))))

theorem stepL_abs (a b : AbsL) (i : Instr) (h : stepL? a i = some b) : step? a.abs i = some b.abs := by
  cases i with
  | alloc x =>
    simp only [stepL?, Option.some.injEq] at h; subst h
    simp only [step?]; absfin
  | call e bb =>
    cases e with
    | maygc =>
      simp only [stepL?] at h; split at h
      · next hb =>
        simp only [Option.some.injEq] at h; subst h
        have : a.abs.top ≤ bb := hb
        simp only [step?, this, ite_true]; absfin
      · simp at h
    | nogc =>
      simp only [stepL?] at h; split at h
      · next hb =>
        simp only [Option.some.injEq] at h; subst h
        have : a.abs.top ≤ bb := hb
        simp only [step?, this, ite_true]; absfin
      · simp at h
  | push x =>
    simp only [stepL?] at h; split at h
    · next hx =>
      simp only [Option.some.injEq] at h; subst h
      have : a.abs.fresh x = true := by simp [AbsL.abs, hx]
      simp only [step?, this, ite_true]
      congr 1; apply abs_eq
      · rfl
      · funext y; simp only [AbsL.abs, upd]
        by_cases hy : y = a.top <;> simp [hy]
      · rfl
    · simp at h
  | put i x =>
    simp only [stepL?] at h; split at h
    · next hx =>
      simp only [Option.some.injEq] at h; subst h
      have : a.abs.fresh x = true := by simp [AbsL.abs, hx]
      simp only [step?, this, ite_true]; absfin
    · simp at h
  | get x i =>
    simp only [stepL?, Option.some.injEq] at h; subst h
    simp only [step?]
    congr 1; apply abs_eq
    · funext y; simp only [AbsL.abs, upd]
      by_cases hi : i ∈ a.safe <;> by_cases hy : y = x <;> simp [hi, hy, List.mem_filter]
    · rfl
    · rfl
  | use x =>
    simp only [stepL?] at h; split at h
    · next hx =>
      simp only [Option.some.injEq] at h; subst h
      have : a.abs.fresh x = true := by simp [AbsL.abs, hx]
      simp [step?, this]
    · simp at h
  | save x =>
    simp only [stepL?, Option.some.injEq] at h; subst h
    simp only [step?]; absfin
  | restore x =>
    simp only [stepL?] at h; split at h
    · next hx =>
      simp only [Option.some.injEq] at h; subst h
      have : a.abs.fresh x = true := by simp [AbsL.abs, hx]
      simp [step?, this]
    · simp at h
  | imm x n =>
    simp only [stepL?, Option.some.injEq] at h; subst h
    simp only [step?]; absfin

theorem agree_sub (a b : AbsL) (s : St) (hs : sub a b = true) (h : Agree b.abs s) : Agree a.abs s := by
  simp only [sub, Bool.and_eq_true, beq_iff_eq, List.all_eq_true, decide_eq_true_eq] at hs
  obtain ⟨⟨ht, hf⟩, hsf⟩ := hs
  exact ⟨by have := h.top; simp only [AbsL.abs] at this ⊢; omega,
         fun x hx => h.fresh x (by simp [AbsL.abs] at hx ⊢; exact hf x hx),
         fun i hi => h.safe i (by simp [AbsL.abs] at hi ⊢; exact hsf i hi),
         h.roots⟩

theorem sub_meet (a b : AbsL) : sub (meet a b) a = true := by
  simp only [sub, meet, Bool.and_eq_true, beq_iff_eq, List.all_eq_true, decide_eq_true_eq, List.mem_filter]
  exact ⟨⟨trivial, fun x hx => hx.1⟩, fun x hx => hx.1⟩

theorem sub_trans (a b c : AbsL) (h1 : sub a b = true) (h2 : sub b c = true) : sub a c = true := by
  simp only [sub, Bool.and_eq_true, beq_iff_eq, List.all_eq_true, decide_eq_true_eq] at *
  exact ⟨⟨h1.1.1.trans h2.1.1, fun x hx => h2.1.2 x (h1.1.2 x hx)⟩, fun x hx => h2.2 x (h1.2 x hx)⟩

theorem sub_refl (a : AbsL) : sub a a = true := by simp [sub]

/-- loopFix が返すのは、入口より強い（sub）不変条件で、本体を 1 回通しても弱くならないもの。 -/
theorem loopFix_spec (f : AbsL → Option AbsL) : ∀ (n : Nat) (a r : AbsL), loopFix f n a = some r →
    sub r a = true ∧ ∃ b, f r = some b ∧ sub r b = true := by
  intro n
  induction n with
  | zero => intro a r h; simp [loopFix] at h
  | succ n ih =>
    intro a r h
    simp only [loopFix] at h
    cases hf : f a with
    | none => simp [hf] at h
    | some b =>
      simp only [hf] at h
      split at h
      · next hs => simp only [Option.some.injEq] at h; subst h; exact ⟨sub_refl _, b, hf, hs⟩
      · obtain ⟨h1, h2⟩ := ih _ _ h
        exact ⟨sub_trans _ _ _ h1 (sub_meet a b), h2⟩

theorem loopFix_stable (f : AbsL → Option AbsL) (n : Nat) (a b : AbsL)
    (hf : f a = some b) (hs : sub a b = true) : loopFix f (n + 1) a = some a := by
  simp [loopFix, hf, hs]

/-- 主定理: 経路を区別する検査を通るなら、その旗の下のどの実行も fault せず、出口で検査器の状態と合う。 -/
theorem exec_sound (env : Nat → Bool) {s : St} {p : Stmt} {o : Out} (he : Exec env s p o) :
    ∀ (a b : AbsL), Agree a.abs s → checkS env a p = some b → ∃ s', o = .ok s' ∧ Agree b.abs s' := by
  induction he with
  | skip s => intro a b h hc; simp only [checkS, Option.some.injEq] at hc; subst hc; exact ⟨_, rfl, h⟩
  | ins hs =>
    intro a b h hc
    exact step_sound _ _ _ _ _ h (stepL_abs _ _ _ hc) hs
  | seqOk _ _ ih1 ih2 =>
    intro a b h hc
    simp only [checkS] at hc
    split at hc
    · simp at hc
    · next a1 h1 =>
      obtain ⟨s1, ho, h1'⟩ := ih1 a a1 h h1
      cases ho
      exact ih2 a1 b h1' hc
  | seqFault _ ih =>
    intro a b h hc
    simp only [checkS] at hc
    split at hc
    · simp at hc
    · next a1 h1 => obtain ⟨_, ho, _⟩ := ih a a1 h h1; cases ho
  | iteT hc' _ ih => intro a b h hc; simp only [checkS, hc', ite_true] at hc; exact ih a b h hc
  | iteF hc' _ ih => intro a b h hc; simp only [checkS, hc'] at hc; exact ih a b h hc
  | loopDone s p =>
    intro a b h hc
    simp only [checkS] at hc
    obtain ⟨hsub, _⟩ := loopFix_spec _ _ _ _ hc
    exact ⟨_, rfl, agree_sub _ _ _ hsub h⟩
  | @loopOk _ _ p _ _ _ ih1 ih2 =>
    intro a b h hc
    simp only [checkS] at hc
    obtain ⟨hsub, b', hb', hsub'⟩ := loopFix_spec _ _ _ _ hc
    obtain ⟨s1, ho, h1⟩ := ih1 b b' (agree_sub _ _ _ hsub h) hb'
    cases ho
    have hstable : checkS env b (.loop p) = some b := by
      simp only [checkS, fuel]; exact loopFix_stable _ _ _ _ hb' hsub'
    exact ih2 b b (agree_sub _ _ _ hsub' h1) hstable
  | loopFault _ ih =>
    intro a b h hc
    simp only [checkS] at hc
    obtain ⟨hsub, b', hb', _⟩ := loopFix_spec _ _ _ _ hc
    obtain ⟨_, ho, _⟩ := ih b b' (agree_sub _ _ _ hsub h) hb'
    cases ho

theorem exec_no_fault (env : Nat → Bool) (a b : AbsL) (s : St) (p : Stmt) (o : Out)
    (h : Agree a.abs s) (hc : checkS env a p = some b) (he : Exec env s p o) : o ≠ .fault := by
  obtain ⟨_, ho, _⟩ := exec_sound env he a b h hc
  subst ho; simp

/-! ## 例 -/

def a0L : AbsL := { fresh := [], safe := [], top := 0 }
theorem agree0L : Agree a0L.abs s0 := ⟨rfl, by simp [a0L, AbsL.abs], by simp [a0L, AbsL.abs], rfl⟩

def seqs : List Stmt → Stmt
  | []      => .skip
  | p :: ps => .seq p (seqs ps)

/-- `korb_invoke_method` の kwhash（korb_send.c）: 旗 0 = kw_parked（既定値の式を走らせ、kwhash を
    `c->kwargs_park` に預ける）。預けたときだけ GC が起きうる呼び出しがあり、そのときは預け先から読み直す。 -/
def kw : Stmt := seqs [
  .ins (.alloc 0),                          -- kwhash
  .ite 0 (.ins (.restore 0)) .skip,         -- if (kw_parked) c->kwargs_park = kwhash
  .ite 0 (.ins (.call .maygc 0)) .skip,     -- 既定値の式（Ruby を走らせる）
  .ite 0 (.ins (.save 0)) .skip,            -- if (kw_parked) kwhash = c->kwargs_park
  .ins (.use 0)]                            -- korb_hash_find(VAL2HASH(kwhash), ...)

/-- 経路を区別しない検査（CodeQL）は弾く…… -/
example : checkPI a0L kw = none := by decide
/-- ……経路を区別すれば、どちらの旗でも通る。 -/
theorem kw_checked (env : Nat → Bool) : (checkS env a0L kw).isSome = true := by
  cases h : env 0 <;> simp [checkS, kw, seqs, stepL?, h, a0L] <;> decide
/-- したがって kwhash の形は、どの実行でも fault しない。 -/
theorem kw_safe (env : Nat → Bool) (o : Out) (he : Exec env s0 kw o) : o ≠ .fault := by
  have h := kw_checked env
  cases hc : checkS env a0L kw with
  | none => simp [hc] at h
  | some b => exact exec_no_fault env a0L b s0 kw o agree0L hc he

/-- ループ: 値を C ローカルに持ったまま、確保するループを回す（loopFix は 0 を落とす）。 -/
def badLoop : Stmt := seqs [.ins (.alloc 0), .loop (.ins (.alloc 1)), .ins (.use 0)]
example : checkS (fun _ => false) a0L badLoop = none := by decide
/-- 1 回回ると GC が 0 を動かし、古い番地を読む。 -/
example : Exec (fun _ => false) s0 badLoop .fault :=
  .seqOk (.ins (Step.alloc s0 0 0 none (by simp [gcOK])))
    (.seqOk (.loopOk (.ins (Step.alloc _ 1 150 (some (moveGC _)) (by unfold gcOK; rfl)))
                     (.loopDone _ _))
      (.seqFault (.ins (Step.useFault _ 0 rfl))))

/-- 正しい形: slot に置き、ループの中でも後でも読み直す。 -/
def goodLoop : Stmt := seqs [.ins (.alloc 0), .ins (.push 0),
  .loop (seqs [.ins (.alloc 1), .ins (.get 0 0), .ins (.use 0)]),
  .ins (.get 0 0), .ins (.use 0)]
example : (checkS (fun _ => false) a0L goodLoop).isSome = true := by decide

end KorubyGC.RootingCF
