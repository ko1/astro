/**
 * @name Any korb_value held in a local across a may-GC call
 * @description value_after_gc.ql only follows a korb_value that a may-GC call
 *              PRODUCED.  The far more common shape is a korb_value merely TAKEN OUT
 *              of somewhere — a slot, a parameter, a struct field — and then
 *              used after a collection.  Moving GC updates the slot, not the
 *              copy in the local, so the local is stale.  This widens the source
 *              to any non-constant korb_value expression.
 *              2026-10-21: also `const korb_value` locals and uses through an
 *              if-merge (phi); a call handed `&v` counts as a re-read.
 * @kind problem
 * @problem.severity error
 * @id koruby/value-read-after-gc
 */
import gc_reach

/* `v = KORB_NOT_REF(v)` states the value is an immediate from here on: korb_not_ref
 * is a real function in the release build the database is extracted from. */
predicate seed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  isValueType(v.getType()) and
  exists(Expr src | src = def.getDefiningValue(v) and not src.isConstant() and not notRefCall(src) and not immediateExpr(src)) and
  start = def.getDefinition()
}

from SsaDefinition def, StackVariable v, VariableAccess use, int dl
where Stale<seed/3>::stale(def, v, use) and dl = def.getLocation().getStartLine()
select use, use.getFile().getBaseName() + ":" + use.getLocation().getStartLine() + " def@" + dl.toString() + " in " + use.getEnclosingFunction().getName() +
  "  korb_value '" + v.getName() + "' read into a local, a may-GC call ran, used here — stale under moving GC"
