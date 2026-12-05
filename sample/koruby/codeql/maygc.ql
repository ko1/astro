/**
 * @name may-gc functions (transitive callers of korb_alloc)
 * @description Sanity query: infer the GC-effect of every function by the
 *              transitive closure of direct calls to the single GC seed
 *              korb_alloc.  Validates the DB + call-graph before the real
 *              borrow-lifetime check.
 * @kind problem
 * @problem.severity recommendation
 * @id koruby/may-gc
 */
import cpp
import nogc

predicate calls(Function f, Function g) {
  exists(FunctionCall c | c.getEnclosingFunction() = f and c.getTarget() = g)
}

predicate mayGc(Function f) { mayGcFnNogc(f) }   /* nogc.qll */

from Function f
where mayGc(f)
select f, "may-gc: reaches korb_alloc / aro_gc_collect or an indirect call not known not to GC (nogc.qll)"
