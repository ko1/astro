/**
 * @name No-GC NodeKind members and walk callbacks
 * @description Every function stored in NodeKind.hash_func / hopt_func / walk_func / specializer / dumper, and every function that
 *              becomes a node_walk_fn_t, must not GC: nogc.qll counts calls through them as no-GC.
 *              ok / BAD (may GC) / UNCHECKED (a value that is not a named function).
 * @kind problem
 * @id koruby/nogc-kind
 */
import cpp
import nogc

/** `e` becomes a no-GC member's or callback's value; `what` names where */
predicate nogcSource(Expr e, string what) {
  exists(ClassAggregateLiteral al, Field fd | nogcKindField(fd) and e = al.getAFieldExpr(fd) and what = "NodeKind." + fd.getName())
  or
  exists(AssignExpr a, FieldAccess fa | fa = a.getLValue() and nogcKindField(fa.getTarget()) and e = a.getRValue() and
    what = "NodeKind." + fa.getTarget().getName() + " (assigned)")
  or
  exists(Call c, int i | e = c.getArgument(i) and nogcFnType(c.getTarget().getParameter(i).getType()) and
    what = "node_walk_fn_t argument of " + c.getTarget().getName())
  or
  // through a pointer: walk_func(n, fn, a)
  exists(ExprCall c, int i | e = c.getArgument(i) and
    nogcFnType(calleeCore(c).getType().getUnspecifiedType().(FunctionPointerType).getParameterType(i)) and
    what = "node_walk_fn_t argument of an indirect call in " + c.getEnclosingFunction().getName())
  or
  exists(Variable v | nogcFnType(v.getType()) and e = v.getInitializer().getExpr() and what = "node_walk_fn_t " + v.getName())
  or
  exists(AssignExpr a | nogcFnType(a.getLValue().getType()) and e = a.getRValue() and what = "node_walk_fn_t (assigned)")
}

from Expr e, string what, string msg
where
  nogcSource(e, what) and
  (
    exists(Function f | f = e.getUnconverted().(FunctionAccess).getTarget() |
      if mayGcFnNogc(f) then msg = "BAD (may GC): " + f.getName() else msg = "ok: " + f.getName())
    or
    not e.getUnconverted() instanceof FunctionAccess and
    not e.getUnconverted().getValue() = "0" and
    // a parameter of the same type passed on (WALK_x(n, fn, a) handing fn down) carries an already checked value
    not nogcFnType(e.getUnconverted().(VariableAccess).getTarget().(Parameter).getType()) and
    msg = "UNCHECKED: " + e.toString()
  )
select e, what + " : " + msg
