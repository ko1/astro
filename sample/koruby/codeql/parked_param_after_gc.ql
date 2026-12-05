/**
 * @name korb_value parameter parked in a slot but used after a may-GC call
 * @description value_read_after_gc does not seed parameters (value_param.ql, which
 *              does, never finished on the real DB).  The narrow seed here: a
 *              parameter the function itself stores into a slot — it knows the
 *              value must be rooted — and later uses bare (2026-10-20 `"s" == obj`
 *              SEGV: l / rhs read after the respond_to? probe).
 * @kind problem
 * @problem.severity error
 * @id koruby/parked-param-after-gc
 */
import gc_reach

predicate seed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  v instanceof Parameter and isValueType(v.getType()) and
  exists(AssignExpr ae |
    (ae.getLValue() instanceof ArrayExpr or ae.getLValue() instanceof PointerDereferenceExpr) and
    ae.getRValue().getUnconverted() = def.getAUse(v) and start = ae)
}

from SsaDefinition def, StackVariable v, VariableAccess use, int dl
where Stale<seed/3>::stale(def, v, use) and dl = def.getLocation().getStartLine()
select use, use.getFile().getBaseName() + ":" + use.getLocation().getStartLine() + " def@" + dl.toString() + " in " + use.getEnclosingFunction().getName() +
  "  korb_value parameter '" + v.getName() + "' parked in a slot, a may-GC call ran, the stale copy used here"
