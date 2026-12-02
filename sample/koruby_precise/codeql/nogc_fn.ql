/**
 * @name no-GC callback built from a may-GC function
 * @description ARO_NOGC_FN(T, f) must be given a function name f that cannot GC
 *              (mayGcFnNogc).  Lists every ARO_NOGC_FN / ARO_NOGC_TRUST site with
 *              its verdict, and every store into a no-GC `fn` outside them that is
 *              not a null pointer.
 * @kind problem
 * @id koruby/nogc-fn
 */
import cpp
import nogc

Expr stripCasts(Expr e) {
  if e instanceof Cast then result = stripCasts(e.(Cast).getExpr()) else result = e
}

/** the value stored into `.fn` by a wrap site */
Expr wrapArg(MacroInvocation mi) {
  result = stripCasts(mi.getExpr().(ClassAggregateLiteral).getAFieldExpr(_).getUnconverted())
}

from Element site, string msg
where
  exists(MacroInvocation mi | site = mi.getExpr() |
    mi.getMacroName() = "ARO_NOGC_FN" and
    (
      exists(Function f | wrapArg(mi).(FunctionAccess).getTarget() = f |
        if mayGcFnNogc(f) then msg = "BAD: " + f.getName() + " may GC" else msg = "ok: " + f.getName())
      or
      not wrapArg(mi) instanceof FunctionAccess and msg = "BAD: not a function name: " + wrapArg(mi).toString()
    )
    or
    mi.getMacroName() = "ARO_NOGC_TRUST" and msg = "trusted: " + wrapArg(mi).toString()
  )
  or
  exists(Assignment a, FieldAccess fa | site = a |
    fa = a.getLValue() and nogcField(fa.getTarget()) and
    not a.isInMacroExpansion() and
    not a.getRValue().getValue() = "0" and
    msg = "BAD: store into " + fa.getTarget().getDeclaringType().getName() + ".fn outside ARO_NOGC_FN")
select site, msg
