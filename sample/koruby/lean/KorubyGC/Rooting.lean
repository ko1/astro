/-
  koruby の moving GC の rooting 規則の最小モデル（Lean 4 core のみ、Mathlib なし）。

  モデルの対象（docs/gc_frame_slots.md §2 の 3 不変条件）:
  - 根は slots[0, top) と CTX の 1 語（ctx）。C のローカルは根ではない。
  - GC は根を relocate し、根でない場所（C のローカル・top 以上の slot）は直さない。
    GC 後に有効な番地の集合は任意（敵対的）: 根の relocate 先が有効であることだけを仮定。
  - 呼び出しは「呼ばれた側の作業領域の始まり b」を受け取り、b 以上の slot を任意に壊してよい。
  - 呼び出しには効果の印（maygc / nogc）が付く。nogc の印の呼び出しは GC を起こさない
    （＝印が正直である）ことを意味論の側で仮定する。その仮定を C で満たすのが、関数ポインタの
    型（GC が起きうる / 起きない）と、ポインタを渡す所での型検査（2026-12-02 の user 案）。
    C の側の実装: runtime/aro_gc_effect.h の ARO_NOGC_FN / ARO_NOGC_TRUST、codeql/nogc.qll・nogc_fn.ql・
    nogc_kind.ql（codeql/README.md §13）。

  証明すること:
  - `check` を通る命令列は、どの GC の起き方・どの壊し方でも、古い番地を
    deref せず（use）、根に古い番地を書かず（push / put / restore）、GC が古い根を走査しない。
  負の対照:
  - 実際に踏んだ 3 つの落とし穴の形が `check` に拒否され、かつ具体的な実行で fault に至る。
  - 印が嘘（GC が起きる関数を nogc と印）だと、`check` を通るのに fault する実行がある。
-/

namespace KorubyGC.Rooting

def upd {α : Type} (f : Nat → α) (k : Nat) (v : α) : Nat → α :=
  fun j => if j = k then v else f j

inductive Val where
  | imm (n : Nat)
  | ref (a : Nat)

def Val.ok (valid : Nat → Bool) : Val → Bool
  | .imm _ => true
  | .ref a => valid a

def reloc (f : Nat → Nat) : Val → Val
  | .imm n => .imm n
  | .ref a => .ref (f a)

structure St where
  valid  : Nat → Bool
  slots  : Nat → Val
  top    : Nat
  locals : Nat → Val
  ctx    : Val

def St.rootsOk (s : St) : Bool :=
  (List.range s.top).all (fun i => (s.slots i).ok s.valid) && s.ctx.ok s.valid

/-- 1 回の GC: 根の relocate 先 f と、GC 後に有効な番地。 -/
structure GC (s : St) where
  f      : Nat → Nat
  valid' : Nat → Bool
  maps   : ∀ a, s.valid a = true → valid' (f a) = true

def St.afterGC (s : St) (g : GC s) : St :=
  { s with valid := g.valid'
           slots := fun i => if i < s.top then reloc g.f (s.slots i) else s.slots i
           ctx   := reloc g.f s.ctx }

def St.gcOpt (s : St) : Option (GC s) → St
  | none   => s
  | some g => s.afterGC g

inductive Eff where
  | maygc
  | nogc

inductive Instr where
  | alloc   (x : Nat)            -- x := 新しい object（確保は GC が起きうる）
  | call    (e : Eff) (b : Nat)  -- 作業領域 slots[b..] を渡す呼び出し
  | push    (x : Nat)            -- SLOTS_PUSH
  | put     (i x : Nat)          -- slots[i] = x（カーソルは動かさない）
  | get     (x i : Nat)          -- x = slots[i]（KORB_REF_GET）
  | use     (x : Nat)            -- x の object を読む（deref）
  | save    (x : Nat)            -- x = c->field
  | restore (x : Nat)            -- c->field = x
  | imm     (x n : Nat)          -- x = 即値

inductive Out where
  | ok (s : St)
  | fault

def gcOK (s : St) : Option (GC s) → Prop
  | none   => True
  | some _ => s.rootsOk = true

/-- nogc の印の呼び出しは GC を起こさない（印が正直）。 -/
def effOK (s : St) : Eff → Option (GC s) → Prop
  | .nogc,  some _ => False
  | _,      _      => True

inductive Step : St → Instr → Out → Prop where
  | alloc (s : St) (x a : Nat) (g : Option (GC s)) : gcOK s g →
      Step s (.alloc x) (.ok { s.gcOpt g with valid  := upd (s.gcOpt g).valid a true,
                                              locals := upd (s.gcOpt g).locals x (.ref a) })
  | allocGCFault (s : St) (x : Nat) (g : GC s) : s.rootsOk = false → Step s (.alloc x) .fault
  | call (s : St) (e : Eff) (b : Nat) (g : Option (GC s)) (junk : Nat → Val) :
      s.top ≤ b → effOK s e g → gcOK s g →
      Step s (.call e b) (.ok { s.gcOpt g with
        slots := fun j => if j < b then (s.gcOpt g).slots j else junk j })
  | callOverlap (s : St) (e : Eff) (b : Nat) : b < s.top → Step s (.call e b) .fault
  | callGCFault (s : St) (b : Nat) (g : GC s) : s.rootsOk = false → Step s (.call .maygc b) .fault
  | push (s : St) (x : Nat) : (s.locals x).ok s.valid = true →
      Step s (.push x) (.ok { s with slots := upd s.slots s.top (s.locals x), top := s.top + 1 })
  | pushFault (s : St) (x : Nat) : (s.locals x).ok s.valid = false → Step s (.push x) .fault
  | put (s : St) (i x : Nat) : (s.locals x).ok s.valid = true →
      Step s (.put i x) (.ok { s with slots := upd s.slots i (s.locals x) })
  | putFault (s : St) (i x : Nat) : (s.locals x).ok s.valid = false → Step s (.put i x) .fault
  | get (s : St) (x i : Nat) :
      Step s (.get x i) (.ok { s with locals := upd s.locals x (s.slots i) })
  | use (s : St) (x : Nat) : (s.locals x).ok s.valid = true → Step s (.use x) (.ok s)
  | useFault (s : St) (x : Nat) : (s.locals x).ok s.valid = false → Step s (.use x) .fault
  | save (s : St) (x : Nat) : Step s (.save x) (.ok { s with locals := upd s.locals x s.ctx })
  | restore (s : St) (x : Nat) : (s.locals x).ok s.valid = true →
      Step s (.restore x) (.ok { s with ctx := s.locals x })
  | restoreFault (s : St) (x : Nat) : (s.locals x).ok s.valid = false → Step s (.restore x) .fault
  | imm (s : St) (x n : Nat) : Step s (.imm x n) (.ok { s with locals := upd s.locals x (.imm n) })

inductive Run : St → List Instr → Out → Prop where
  | nil (s : St) : Run s [] (.ok s)
  | consOk {s s' : St} {i : Instr} {is : List Instr} {o : Out} :
      Step s i (.ok s') → Run s' is o → Run s (i :: is) o
  | consFault {s : St} {i : Instr} {is : List Instr} :
      Step s i .fault → Run s (i :: is) .fault

/-! ## 検査器（CodeQL のクエリ群が近似しているもの） -/

structure Abs where
  fresh : Nat → Bool   -- C ローカル x は「最後の GC 点より後に得た」値
  safe  : Nat → Bool   -- slot i は有効な値を持つ
  top   : Nat

def gcPoint (a : Abs) : Abs :=
  { a with fresh := fun _ => false, safe := fun i => a.safe i && decide (i < a.top) }

def step? (a : Abs) : Instr → Option Abs
  | .alloc x   => let a' := gcPoint a; some { a' with fresh := upd a'.fresh x true }
  | .call .maygc b => if a.top ≤ b then some (gcPoint a) else none
  | .call .nogc b  => if a.top ≤ b then some { a with safe := fun i => a.safe i && decide (i < b) } else none
  | .push x    => if a.fresh x then some { a with safe := upd a.safe a.top true, top := a.top + 1 } else none
  | .put i x   => if a.fresh x then some { a with safe := upd a.safe i true } else none
  | .get x i   => some { a with fresh := upd a.fresh x (a.safe i) }
  | .use x     => if a.fresh x then some a else none
  | .save x    => some { a with fresh := upd a.fresh x true }
  | .restore x => if a.fresh x then some a else none
  | .imm x _   => some { a with fresh := upd a.fresh x true }

def check (a : Abs) : List Instr → Option Abs
  | []      => some a
  | i :: is => match step? a i with
    | none    => none
    | some a' => check a' is

/-! ## 健全性 -/

structure Agree (a : Abs) (s : St) : Prop where
  top   : a.top = s.top
  fresh : ∀ x, a.fresh x = true → (s.locals x).ok s.valid = true
  safe  : ∀ i, a.safe i = true → (s.slots i).ok s.valid = true
  roots : s.rootsOk = true

theorem rootsOk_iff (s : St) :
    s.rootsOk = true ↔ (∀ i, i < s.top → (s.slots i).ok s.valid = true) ∧ s.ctx.ok s.valid = true := by
  simp [St.rootsOk, List.all_eq_true, List.mem_range]

theorem reloc_ok (s : St) (g : GC s) (v : Val) (h : v.ok s.valid = true) :
    (reloc g.f v).ok g.valid' = true := by
  cases v with
  | imm n => rfl
  | ref a => exact g.maps a h

theorem ok_upd (valid : Nat → Bool) (a : Nat) (v : Val) (h : v.ok valid = true) :
    v.ok (upd valid a true) = true := by
  cases v with
  | imm n => rfl
  | ref b =>
    simp only [Val.ok, upd] at *
    by_cases hb : b = a <;> simp [hb, h]

theorem gc_ok (a : Abs) (s : St) (h : Agree a s) (g : Option (GC s)) :
    (s.gcOpt g).rootsOk = true ∧ (s.gcOpt g).top = s.top ∧
    (∀ i, a.safe i = true → i < s.top → ((s.gcOpt g).slots i).ok (s.gcOpt g).valid = true) := by
  cases g with
  | none => exact ⟨h.roots, rfl, fun i hi _ => h.safe i hi⟩
  | some g =>
    have hr := (rootsOk_iff s).1 h.roots
    refine ⟨?_, rfl, ?_⟩
    · apply (rootsOk_iff _).2
      refine ⟨fun i hi => ?_, ?_⟩
      · simp only [St.gcOpt, St.afterGC] at hi ⊢
        simp only [hi, ite_true]
        exact reloc_ok s g _ (hr.1 i hi)
      · exact reloc_ok s g _ hr.2
    · intro i _ hi
      simp only [St.gcOpt, St.afterGC, hi, ite_true]
      exact reloc_ok s g _ (hr.1 i hi)

theorem step_sound (a a' : Abs) (s : St) (ins : Instr) (o : Out)
    (h : Agree a s) (hc : step? a ins = some a') (hs : Step s ins o) :
    ∃ s', o = .ok s' ∧ Agree a' s' := by
  have hr := (rootsOk_iff s).1 h.roots
  cases hs with
  | alloc x addr g hg =>
    simp only [step?, gcPoint, Option.some.injEq] at hc; subst hc
    obtain ⟨hr1, ht1, hs1⟩ := gc_ok a s h g
    have hr1' := (rootsOk_iff _).1 hr1
    refine ⟨_, rfl, ⟨?_, ?_, ?_, ?_⟩⟩
    · simp [ht1, h.top]
    · intro y hy
      simp only [upd] at hy ⊢
      by_cases hyx : y = x
      · simp [hyx, Val.ok, upd]
      · simp [hyx] at hy
    · intro i hi
      simp only [Bool.and_eq_true, decide_eq_true_eq] at hi
      exact ok_upd _ _ _ (hs1 i hi.1 (h.top ▸ hi.2))
    · apply (rootsOk_iff _).2
      exact ⟨fun i hi => ok_upd _ _ _ (hr1'.1 i hi), ok_upd _ _ _ hr1'.2⟩
  | allocGCFault _ _ hf => simp [h.roots] at hf
  | call e b g junk hb he hg =>
    obtain ⟨hr1, ht1, hs1⟩ := gc_ok a s h g
    have hr1' := (rootsOk_iff _).1 hr1
    have roots' : ({ s.gcOpt g with slots := fun j => if j < b then (s.gcOpt g).slots j else junk j } : St).rootsOk = true := by
      apply (rootsOk_iff _).2
      refine ⟨fun i hi => ?_, hr1'.2⟩
      have hib : i < b := Nat.lt_of_lt_of_le hi (ht1 ▸ hb)
      simp only [hib, ite_true]
      exact hr1'.1 i hi
    cases e with
    | maygc =>
      simp only [step?, h.top, hb, ite_true, gcPoint, Option.some.injEq] at hc; subst hc
      refine ⟨_, rfl, ⟨?_, ?_, ?_, roots'⟩⟩
      · simp [ht1]
      · intro y hy; simp at hy
      · intro i hi
        simp only [Bool.and_eq_true, decide_eq_true_eq] at hi
        have hib : i < b := Nat.lt_of_lt_of_le (h.top ▸ hi.2) hb
        simp only [hib, ite_true]
        exact hs1 i hi.1 (h.top ▸ hi.2)
    | nogc =>
      cases g with
      | some _ => exact absurd he id
      | none =>
        simp only [step?, h.top, hb, ite_true, Option.some.injEq] at hc; subst hc
        refine ⟨_, rfl, ⟨rfl, h.fresh, ?_, roots'⟩⟩
        intro i hi
        simp only [Bool.and_eq_true, decide_eq_true_eq] at hi
        simp only [St.gcOpt, hi.2, ite_true]
        exact h.safe i hi.1
  | callOverlap e b hb =>
    cases e <;> simp [step?, h.top] at hc <;> omega
  | callGCFault _ _ hf => simp [h.roots] at hf
  | push x hx =>
    simp only [step?] at hc
    split at hc
    · next hf =>
      simp only [Option.some.injEq] at hc; subst hc
      refine ⟨_, rfl, ⟨by simp [h.top], h.fresh, ?_, ?_⟩⟩
      · intro i hi
        simp only [upd] at hi ⊢
        by_cases hit : i = a.top
        · simp [hit, h.top] at hi ⊢; exact hx
        · simp [hit, h.top ▸ hit] at hi ⊢; exact h.safe i hi
      · apply (rootsOk_iff _).2
        refine ⟨fun i hi => ?_, hr.2⟩
        have hi' : i < s.top + 1 := hi
        simp only [upd]
        by_cases hit : i = s.top
        · simp [hit]; exact hx
        · simp [hit]; exact hr.1 i (by omega)
    · simp at hc
  | pushFault x hx =>
    simp only [step?] at hc; split at hc
    · next hf => simp [h.fresh x hf] at hx
    · simp at hc
  | put i x hx =>
    simp only [step?] at hc; split at hc
    · simp only [Option.some.injEq] at hc; subst hc
      refine ⟨_, rfl, ⟨h.top, h.fresh, ?_, ?_⟩⟩
      · intro j hj
        simp only [upd] at hj ⊢
        by_cases hji : j = i
        · simp [hji]; exact hx
        · simp [hji] at hj ⊢; exact h.safe j hj
      · apply (rootsOk_iff _).2
        refine ⟨fun j hj => ?_, hr.2⟩
        simp only [upd]
        by_cases hji : j = i
        · simp [hji]; exact hx
        · simp [hji]; exact hr.1 j hj
    · simp at hc
  | putFault i x hx =>
    simp only [step?] at hc; split at hc
    · next hf => simp [h.fresh x hf] at hx
    · simp at hc
  | get x i =>
    simp only [step?, Option.some.injEq] at hc; subst hc
    refine ⟨_, rfl, ⟨h.top, ?_, h.safe, h.roots⟩⟩
    intro y hy
    simp only [upd] at hy ⊢
    by_cases hyx : y = x
    · simp [hyx] at hy ⊢; exact h.safe i hy
    · simp [hyx] at hy ⊢; exact h.fresh y hy
  | use x _ =>
    simp only [step?] at hc; split at hc
    · simp only [Option.some.injEq] at hc; subst hc; exact ⟨_, rfl, h⟩
    · simp at hc
  | useFault x hx =>
    simp only [step?] at hc; split at hc
    · next hf => simp [h.fresh x hf] at hx
    · simp at hc
  | save x =>
    simp only [step?, Option.some.injEq] at hc; subst hc
    refine ⟨_, rfl, ⟨h.top, ?_, h.safe, h.roots⟩⟩
    intro y hy
    simp only [upd] at hy ⊢
    by_cases hyx : y = x
    · simp [hyx]; exact hr.2
    · simp [hyx] at hy ⊢; exact h.fresh y hy
  | restore x hx =>
    simp only [step?] at hc; split at hc
    · simp only [Option.some.injEq] at hc; subst hc
      refine ⟨_, rfl, ⟨h.top, h.fresh, h.safe, ?_⟩⟩
      exact (rootsOk_iff _).2 ⟨hr.1, hx⟩
    · simp at hc
  | restoreFault x hx =>
    simp only [step?] at hc; split at hc
    · next hf => simp [h.fresh x hf] at hx
    · simp at hc
  | imm x n =>
    simp only [step?, Option.some.injEq] at hc; subst hc
    refine ⟨_, rfl, ⟨h.top, ?_, h.safe, h.roots⟩⟩
    intro y hy
    simp only [upd] at hy ⊢
    by_cases hyx : y = x
    · simp [hyx, Val.ok]
    · simp [hyx] at hy ⊢; exact h.fresh y hy

/-- 主定理: 検査を通る命令列は、どの実行でも fault しない。 -/
theorem run_sound (p : List Instr) : ∀ (a a' : Abs) (s : St) (o : Out),
    Agree a s → check a p = some a' → Run s p o → o ≠ .fault := by
  induction p with
  | nil => intro a a' s o _ _ hr; cases hr; simp
  | cons i is ih =>
    intro a a' s o h hc hr
    simp only [check] at hc
    cases h1 : step? a i with
    | none => simp [h1] at hc
    | some a1 =>
      simp only [h1] at hc
      cases hr with
      | consOk hs hrest =>
        obtain ⟨s1, ho, h1'⟩ := step_sound a a1 s i _ h h1 hs
        cases ho
        exact ih a1 a' _ o h1' hc hrest
      | consFault hs =>
        obtain ⟨_, ho, _⟩ := step_sound a a1 s i _ h h1 hs
        cases ho

/-! ## 負の対照: 実際に踏んだ形は検査に拒否され、かつ fault する実行がある -/

def s0 : St := { valid := fun _ => false, slots := fun _ => .imm 0, top := 0,
                 locals := fun _ => .imm 0, ctx := .imm 0 }
def a0 : Abs := { fresh := fun _ => false, safe := fun _ => false, top := 0 }

theorem agree0 : Agree a0 s0 := ⟨rfl, by simp [a0], by simp [a0], rfl⟩

/-- コピー GC: 全部を to-space（番地 + 100）へ動かし、from-space は無効。 -/
def moveGC (s : St) : GC s :=
  { f := (· + 100), valid' := fun b => decide (100 ≤ b), maps := by intro a _; simp }

/-- (1) GC が起きうる呼び出しをまたいで、素の値を C ローカルに持つ（§8 の 2026-06・2026-11 の型）。 -/
def bad1 : List Instr := [.alloc 0, .call .maygc 0, .use 0]
example : check a0 bad1 = none := rfl
example : Run s0 bad1 .fault :=
  .consOk (Step.alloc s0 0 0 none (by simp [gcOK]))
    (.consOk (Step.call _ .maygc 0 (some (moveGC _)) (fun _ => .imm 0) (Nat.le_refl 0) (by simp [effOK]) (by unfold gcOK; rfl))
      (.consFault (Step.useFault _ 0 rfl)))
/-- 正しい形: slot に置いて、呼び出しの後で読み直す。 -/
def good1 : List Instr := [.alloc 0, .push 0, .call .maygc 1, .get 0 0, .use 0]
example : (check a0 good1).isSome = true := rfl

/-- (2) slots[0] に値を置いたまま、slots をそのまま渡す（§8 の 2026-10）。 -/
def bad2 : List Instr := [.alloc 0, .put 0 0, .call .maygc 0, .get 1 0, .use 1]
example : check a0 bad2 = none := rfl
example : Run s0 bad2 .fault :=
  .consOk (Step.alloc s0 0 0 none (by simp [gcOK]))
    (.consOk (Step.put _ 0 0 rfl)
      (.consOk (Step.call _ .maygc 0 none (fun _ => .ref 999) (Nat.le_refl 0) (by simp [effOK]) (by simp [gcOK]))
        (.consOk (Step.get _ 1 0)
          (.consFault (Step.useFault _ 1 rfl)))))
/-- 正しい形: push してカーソルの上（slots + 1）を渡す。 -/
def good2 : List Instr := [.alloc 0, .push 0, .call .maygc 1, .get 1 0, .use 1]
example : (check a0 good2).isSome = true := rfl

/-- (3) CTX の欄を C ローカルに退避し、本体（GC が起きうる）の後で書き戻す（§2 の 3 つ目）。 -/
def bad3 : List Instr := [.alloc 0, .restore 0, .save 1, .alloc 2, .restore 2, .call .maygc 0, .restore 1]
example : check a0 bad3 = none := rfl
example : Run s0 bad3 .fault :=
  .consOk (Step.alloc s0 0 0 none (by simp [gcOK]))
    (.consOk (Step.restore _ 0 rfl)
      (.consOk (Step.save _ 1)
        (.consOk (Step.alloc _ 2 1 none (by simp [gcOK]))
          (.consOk (Step.restore _ 2 rfl)
            (.consOk (Step.call _ .maygc 0 (some (moveGC _)) (fun _ => .imm 0) (Nat.le_refl 0)
                        (by simp [effOK]) (by unfold gcOK; rfl))
              (.consFault (Step.restoreFault _ 1 rfl)))))))

/-- (4) 印が嘘: GC が起きる関数を nogc と印すと、検査は通るが…… -/
def lie : List Instr := [.alloc 0, .call .nogc 0, .use 0]
example : (check a0 lie).isSome = true := rfl
/-- ……意味論の側では、nogc の呼び出しで GC は起こせない（`effOK`）。
    つまり健全性は「印が正直」という仮定に乗っている。C で GC を起こす関数を nogc の
    関数ポインタに入れると、この仮定が破れる。それを防ぐのが、ポインタを渡す所での型検査。 -/
example (g : GC s0) : ¬ effOK s0 .nogc (some g) := id

end KorubyGC.Rooting
