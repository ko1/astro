/**
 * @name RESULT local's .value read after a may-GC call
 * @description The other stale-value rules seed scalar locals.  `RESULT r = f(..); g(..); use(r.value)` keeps
 *              the korb_value inside a C-stack struct, which the GC does not fix either.  Seeds a RESULT local
 *              at each definition; `r.value = slots[i]` re-reads it, and f's own collection (before r exists)
 *              does not count.  Reports reads of `.value` only (a `return r;` hands the RESULT on as a whole).
 * @kind problem
 * @problem.severity error
 * @id koruby/result-value-after-gc
 */
import gc_reach

predicate seed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  isResultType(v.getType()) and
  exists(Expr src | src = def.getDefiningValue(v) and not src.isConstant()) and
  start = def.getDefinition()
}

from SsaDefinition def, StackVariable v, VariableAccess use, DotFieldAccess fa, int dl
where
  Stale<seed/3>::stale(def, v, use) and fa.getQualifier() = use and fa.getTarget().getName() = "value" and
  not exists(Assignment a | a.getLValue() = fa) and dl = def.getLocation().getStartLine()
select fa, use.getFile().getBaseName() + ":" + use.getLocation().getStartLine() + " def@" + dl.toString() + " in " +
  use.getEnclosingFunction().getName() + "  RESULT '" + v.getName() + "' read after a may-GC call (.value) — stale under moving GC"
