/**
 * @name Why a stale-after-GC row fires: the may-GC calls between its definition and its use
 * @description Triage aid for value_read_after_gc / objptr_after_gc / param_after_gc (not in the gate).
 *              For each row, every may-GC call that lies on a path def -> call -> use with no re-read of
 *              the variable.  The seeds are copies of the three queries' (keep them in step).
 * @kind table
 * @id koruby/explain-stale
 */
import gc_reach

predicate vragSeed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  isValueType(v.getType()) and
  exists(Expr src | src = def.getDefiningValue(v) and not src.isConstant() and not notRefCall(src) and not immediateExpr(src)) and
  start = def.getDefinition()
}

predicate objSeed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  v.getType().getUnspecifiedType() instanceof PointerType and
  exists(Expr src, MacroInvocation mi |
    src = def.getDefiningValue(v) and (mi.getMacroName().matches("VAL2%") or mi.getMacroName().matches("SELF_%")) and
    mi.getExpr() = src.getUnconverted()) and
  start = def.getDefinition()
}

predicate paramSeed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  v instanceof Parameter and isValueType(v.getType()) and
  def.definedByParameter(v) and start = v.(Parameter).getFunction().getEntryPoint()
}

predicate anySeed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  vragSeed(def, v, start) or objSeed(def, v, start) or paramSeed(def, v, start)
}

module S = Stale<anySeed/3>;

/** n is reachable from the may-GC call g with no re-read of v in between */
predicate fromGc(StackVariable v, Call g, ControlFlowNode n) {
  exists(SsaDefinition def, ControlFlowNode p |
    S::reach(def, v, g, _) and mayGcNode(g) and not S::redef(v, g) and p = g and n = p.getASuccessor())
  or
  exists(ControlFlowNode p | fromGc(v, g, p) and not S::redef(v, p) and n = p.getASuccessor())
}

from SsaDefinition def, StackVariable v, VariableAccess use, Call g, string gname
where S::stale(def, v, use) and S::reach(def, v, g, _) and mayGcNode(g) and fromGc(v, g, use) and
  g.getEnclosingFunction() = use.getEnclosingFunction() and
  (if exists(g.getTarget()) then gname = g.getTarget().getName() else gname = "<indirect>")
select use.getFile().getBaseName() + ":" + use.getLocation().getStartLine(), use.getEnclosingFunction().getName(), v.getName(),
  def.getLocation().getStartLine(), g.getLocation().getStartLine(), gname
