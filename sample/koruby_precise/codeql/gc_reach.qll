/** Shared may-GC reachability for the stale-after-GC queries. */
import cpp
import semmle.code.cpp.controlflow.SSA

predicate calls(Function f, Function g) {
  exists(FunctionCall c | c.getEnclosingFunction() = f and c.getTarget() = g)
}

predicate mayGcFn(Function f) {
  f.hasName("korb_alloc") or f.hasName("aro_gc_collect")   /* GC.start, korb_gc_for_fd */
  or
  exists(Function g | mayGcFn(g) and calls(f, g))
}

predicate mayGcNode(ControlFlowNode n) {
  exists(Call c | c = n | mayGcFn(c.getTarget()) or not exists(c.getTarget()))
}

/** korb_value, also `const korb_value` (missed before 2026-10-21). */
predicate isValueType(Type t) {
  t.getName() = "korb_value" or t.(SpecifiedType).getBaseType().getName() = "korb_value"
}

predicate notRefCall(Expr e) {
  exists(FunctionCall fc | fc = e.getAChild*() and fc.getTarget().hasName("korb_not_ref"))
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
  }

  predicate reach(SsaDefinition def, StackVariable v, ControlFlowNode n, boolean sawGc) {
    exists(ControlFlowNode start | seed(def, v, start) |
      n = start.getASuccessor() and
      (if mayGcNode(n) then sawGc = true else sawGc = false))
    or
    exists(ControlFlowNode prev, boolean s0 |
      reach(def, v, prev, s0) and
      not redef(v, prev) and
      n = prev.getASuccessor() and
      (if mayGcNode(n) then sawGc = true else sawGc = s0)
    )
  }

  predicate stale(SsaDefinition def, StackVariable v, VariableAccess use) {
    exists(SsaDefinition d | flowsTo(def, v, d) and use = d.getAUse(v)) and
    not use.getFile().getAbsolutePath().matches("/usr/%") and
    reach(def, v, use, true)
  }
}
