/**
 * @name korb_value written back through &v, then held across a may-GC call
 * @description value_read_after_gc.ql seeds at a definition with a value; a call handed
 *              `&v` ends that hold (the callee re-roots and writes back) but starts none,
 *              so the written-back copy was never followed.  It is a bare local like any
 *              other: a may-GC call after it leaves it stale (Time.at, a28dfa568:
 *              korb_responds_to_coerce_p(&v), #to_r sent, then &v handed on, read first).
 * @kind problem
 * @problem.severity error
 * @id koruby/addr-value-after-gc
 */
import gc_reach

predicate addrCall(Call c, StackVariable v) {
  c.getAnArgument().(AddressOfExpr).getOperand() = v.getAnAccess()
}

/* A method lookup's `out_def` (the defining class) and korb_cvar_owner_top's `front_out`
 * (a class): classes live in the pin space and do not move (copy / copy_gen,
 * ARO_GC_HAS_PIN_SPACE; docs/gc_frame_slots.md §6). */
predicate pinnedOut(Call c, StackVariable v) {
  exists(int i | c.getArgument(i).(AddressOfExpr).getOperand() = v.getAnAccess() and
    c.getTarget().getParameter(i).getName() = ["out_def", "front_out"])
}

/** ends a hold: a new value assigned or initialized, or handed by address again (that call reads it first: a use) */
predicate ends(StackVariable v, ControlFlowNode n) {
  exists(Assignment a | a = n and a.getLValue() = v.getAnAccess())
  or
  n = v.getInitializer().getExpr()
  or
  addrCall(n, v)
}

/** a collection at n by a call other than c0 (c0's own collection ran before it wrote &v back; a tested call's
 * collection sits on its branch, gc_outcome.qll) */
bindingset[c0]
predicate gcNotOf(ControlFlowNode n, Call c0) { exists(Call g | n = gcPoint(g) and g != c0) }

predicate reach(Call c0, StackVariable v, ControlFlowNode n, boolean sawGc) {
  addrCall(c0, v) and isValueType(v.getType()) and not pinnedOut(c0, v) and
  n = c0.getASuccessor() and (if gcNotOf(n, c0) then sawGc = true else sawGc = false)
  or
  exists(ControlFlowNode prev, boolean s0 |
    reach(c0, v, prev, s0) and not ends(v, prev) and
    n = prev.getASuccessor() and (if gcNotOf(n, c0) then sawGc = true else sawGc = s0))
}

/** the callee reads `*p` (or has no body to tell): a pure out-parameter is not a use */
predicate readsPointee(Function f, int i) {
  not exists(f.getBlock()) and i in [0 .. 31]
  or
  exists(PointerDereferenceExpr d | d.getOperand().(VariableAccess).getTarget() = f.getParameter(i) |
    not exists(Assignment a | a.getLValue() = d))
  or
  exists(ArrayExpr ae | ae.getArrayBase().(VariableAccess).getTarget() = f.getParameter(i) |
    not exists(Assignment a | a.getLValue() = ae))
  or
  /* handed on to another callee that reads it */
  exists(FunctionCall fc, int j | fc.getEnclosingFunction() = f and
    fc.getArgument(j).(VariableAccess).getTarget() = f.getParameter(i) and readsPointee(fc.getTarget(), j))
}

predicate isUse(VariableAccess use) {
  not exists(Assignment a | a.getLValue() = use) and
  (
    not use.getParent() instanceof AddressOfExpr
    or
    exists(Call c, int i | c.getArgument(i) = use.getParent() |
      readsPointee(c.getTarget(), i) or not exists(c.getTarget()))
  )
}

from Call c0, StackVariable v, VariableAccess use
where
  reach(c0, v, use, true) and use.getTarget() = v and isUse(use) and
  not use.getFile().getAbsolutePath().matches("/usr/%")
select use, use.getFile().getBaseName() + ":" + use.getLocation().getStartLine() + " written back@" + c0.getLocation().getStartLine().toString() +
  " in " + use.getEnclosingFunction().getName() + "  korb_value '" + v.getName() + "' written back through &" + v.getName() +
  ", a may-GC call ran, used here — stale under moving GC"
