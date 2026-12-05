/** Shared may-GC reachability for the stale-after-GC queries. */
import cpp
import semmle.code.cpp.controlflow.SSA
import nogc
import gc_outcome
import semmle.code.cpp.controlflow.Dominance

predicate calls(Function f, Function g) {
  exists(FunctionCall c | c.getEnclosingFunction() = f and c.getTarget() = g)
}

predicate mayGcFn(Function f) { mayGcFnNogc(f) }   /* nogc.qll */

/** a collection is visible from n on (gc_outcome.qll: a tested call to a function that collects only when it
 * raises counts on its abnormal branch only) */
predicate mayGcNode(ControlFlowNode n) { gcNode(n) }

/** korb_value, also `const korb_value` (missed before 2026-10-21). */
predicate isValueType(Type t) {
  t.getName() = "korb_value" or t.(SpecifiedType).getBaseType().getName() = "korb_value"
}

predicate notRefCall(Expr e) {
  exists(FunctionCall fc | fc = e.getAChild*() and fc.getTarget().hasName("korb_not_ref"))
}

/** an immediate by construction (a Symbol, a Fixnum, a special constant, or a choice of those): it never moves */
predicate immediateExpr(Expr e) {
  exists(MacroInvocation mi | mi.getExpr() = e.getUnconverted() |
    mi.getMacroName() = ["ID2SYM", "LONG2FIX", "INT2FIX", "KORB_SPECIAL"])
  or
  exists(ConditionalExpr ce | ce = e.getUnconverted() |
    (immediateExpr(ce.getThen()) or ce.getThen().isConstant()) and
    (immediateExpr(ce.getElse()) or ce.getElse().isConstant()))
}

/** location a lies inside location b */
bindingset[a, b]
predicate within(Location a, Location b) {
  a.getFile() = b.getFile() and
  (a.getStartLine() > b.getStartLine() or a.getStartLine() = b.getStartLine() and a.getStartColumn() >= b.getStartColumn()) and
  (a.getEndLine() < b.getEndLine() or a.getEndLine() = b.getEndLine() and a.getEndColumn() <= b.getEndColumn())
}

/** the tag macros: they read the bits of the value, never the object */
predicate tagMacro(string name) {
  name = ["FIXNUM_P", "SYMBOL_P", "FLONUM_P", "KORB_SPECIAL_P", "AROH_IS_GC_OBJECT", "KORB_TRUTHY", "FIX2LONG", "SYM2ID"]
}

/** a use that reads only the value's tag bits (or compares it with a constant): a stale copy gives the same answer */
predicate tagOnlyUse(VariableAccess use) {
  exists(MacroInvocation mi | tagMacro(mi.getMacroName()) and mi.getAnExpandedElement() = use and
    not exists(Call c | mi.getAnExpandedElement() = c and c.getAnArgument().getAChild*() = use))
  or
  exists(EqualityOperation eq | eq.getAnOperand().getUnconverted() = use and eq.getAnOperand().isConstant())
}

/** inner, when b, says va's value does not move: an immediate, a constant, or a class (the pin space,
 * copy / copy_gen: README "pinned classes") */
predicate fixedInner(Expr inner, VariableAccess va, boolean b) {
  exists(MacroInvocation mi | mi.getExpr() = inner and mi.getAnExpandedElement() = va |
    mi.getMacroName() = ["FIXNUM_P", "SYMBOL_P", "FLONUM_P", "KORB_SPECIAL_P", "KORB_CLASS_P"] and b = true
    or
    mi.getMacroName() = "AROH_IS_GC_OBJECT" and b = false)
  or
  exists(EqualityOperation eq | eq = inner and eq.getAnOperand().getUnconverted() = va and eq.getAnOperand().isConstant() |
    eq instanceof EQExpr and b = true or eq instanceof NEExpr and b = false)
  or
  /* `if (KORB_CLASS_P(v))` unwrapped: the branch comes off the type compare, the right operand of the macro's && */
  exists(MacroInvocation mi | mi.getMacroName() = "KORB_CLASS_P" and mi.getAnExpandedElement() = va and
    inner = mi.getExpr().(LogicalAndExpr).getRightOperand().getUnconverted() and b = true)
}

/** branch node g sends control on its b edge only when va's value does not move */
predicate fixedTest(Expr g, VariableAccess va, boolean b) {
  exists(Expr inner, boolean pol, boolean b0 | testOf(g, inner, pol) and fixedInner(inner, va, b0) |
    if pol = true then b = b0 else b = b0.booleanNot())
}

/** succ starts the block a test of va sends control to when the value does not move */
pragma[nomagic]
predicate immediateEdge(VariableAccess va, ControlFlowNode succ) {
  exists(Expr g, boolean b | fixedTest(g, va, b) |
    (b = true and succ = g.getATrueSuccessor() or b = false and succ = g.getAFalseSuccessor()) and
    strictcount(succ.getAPredecessor()) = 1)
}

/** the edge g -> n is taken only when the test g found v an immediate or a constant
 * (the else of `if (opts != KORB_NIL) opts = reread;`) */
predicate immediateEdgeOf(StackVariable v, ControlFlowNode g, ControlFlowNode n) {
  exists(VariableAccess va, boolean b | va.getTarget() = v and fixedTest(g, va, b) |
    b = true and n = g.getATrueSuccessor() or b = false and n = g.getAFalseSuccessor())
}

/** every path to n passes a test of definition d of v that found it an immediate */
pragma[nomagic]
predicate immediateDominated(SsaDefinition d, StackVariable v, ControlFlowNode n) {
  exists(VariableAccess va, ControlFlowNode succ | va = d.getAUse(v) and immediateEdge(va, succ) |
    bbDominates(succ.getBasicBlock(), n.getBasicBlock()))
}

/** use reads the same definition that a test, on the path to it, found to be an immediate */
predicate immediateGuarded(SsaDefinition d, StackVariable v, VariableAccess use) {
  use = d.getAUse(v) and immediateDominated(d, v, use)
}

/** Seeds: (definition, variable, the CFG node the hold starts at). */
signature predicate seedSig(SsaDefinition def, StackVariable v, ControlFlowNode start);

module Stale<seedSig/3 seed> {
  /** `d` is `def` or a phi that merges it (a use after an `if` reads the phi). */
  predicate flowsTo(SsaDefinition def, StackVariable v, SsaDefinition d) {
    seed(def, v, _) and d = def
    or
    exists(SsaDefinition m | flowsTo(def, v, m) and m = d.getAPhiInput(v))
  }

  /** a new definition, or a call handed `&v` (the callee roots and writes it back) */
  predicate redef(StackVariable v, ControlFlowNode n) {
    exists(SsaDefinition d2 | d2.getDefinition() = n and exists(d2.getDefiningValue(v)))
    or
    exists(Call c | c = n | c.getAnArgument().(AddressOfExpr).getOperand() = v.getAnAccess())
    or
    /* a RESULT's value re-read in place: `r.value = slots[0]` */
    exists(Assignment a, DotFieldAccess fa | a = n and fa = a.getLValue() |
      fa.getQualifier() = v.getAnAccess() and fa.getTarget().getName() = "value")
  }

  /** a collection the value itself comes out of: `v = c ? f() : g()` has its SSA definition at the `?:`,
   * which the CFG puts before the branches */
  predicate inDefValue(SsaDefinition def, StackVariable v, ControlFlowNode n) {
    seed(def, v, _) and n.getEnclosingElement*() = def.getDefiningValue(v)   /* also through UNWRAP's ({ ... }) */
    or
    exists(Expr dv | seed(def, v, _) and dv = def.getDefiningValue(v) and dv.getAChild*() instanceof StmtExpr and
      n.(Call).getEnclosingFunction() = dv.getEnclosingFunction() and within(n.getLocation(), dv.getLocation()))
  }

  /** at n the value is known to be an immediate or a constant (`if (x == KORB_NIL && f())`): it cannot go stale there */
  predicate immediateAt(SsaDefinition def, StackVariable v, ControlFlowNode n) {
    exists(SsaDefinition d | flowsTo(def, v, d) and mayGcNode(n) and immediateDominated(d, v, n))
  }

  /** the defining call's own collection: it ran before the value existed (gc_outcome.qll may put it on the
   * call's abnormal branch, after the definition: `RESULT r = f(); if (r.state != KORB_NORMAL) { .. r.value .. }`) */
  predicate ownCallGc(SsaDefinition def, StackVariable v, ControlFlowNode n) {
    seed(def, v, _) and n = gcPoint(def.getDefiningValue(v).getUnconverted())
  }

  /** a collection that cannot leave this value stale (a small set: kept apart from the cross product) */
  pragma[nomagic]
  predicate gcExempt(SsaDefinition def, StackVariable v, ControlFlowNode n) {
    mayGcNode(n) and (inDefValue(def, v, n) or immediateAt(def, v, n) or ownCallGc(def, v, n))
  }

  predicate reach(SsaDefinition def, StackVariable v, ControlFlowNode n, boolean sawGc) {
    exists(ControlFlowNode start | seed(def, v, start) |
      n = start.getASuccessor() and
      (if mayGcNode(n) and not gcExempt(def, v, n) then sawGc = true else sawGc = false))
    or
    exists(ControlFlowNode prev, boolean s0 |
      reach(def, v, prev, s0) and
      not redef(v, prev) and
      n = prev.getASuccessor() and
      not immediateEdgeOf(v, prev, n) and
      (if mayGcNode(n) and not gcExempt(def, v, n) then sawGc = true else sawGc = s0)
    )
  }

  predicate stale(SsaDefinition def, StackVariable v, VariableAccess use) {
    exists(SsaDefinition d | flowsTo(def, v, d) and use = d.getAUse(v) and not immediateGuarded(d, v, use)) and
    not tagOnlyUse(use) and
    not use.getFullyConverted().getType().getUnspecifiedType() instanceof VoidType and   /* `(void)self;`: not a use */
    not use.getFile().getAbsolutePath().matches("/usr/%") and
    reach(def, v, use, true)
  }
}
