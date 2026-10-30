/**
 * @name Weak walk reads an object's contents at an address the GC may not have filled
 * @description AROH_WEAK_WALK (korb_weak_walk) runs inside the collection.  The address
 *              aro_gc_finalize_check answers is where a live object will be, but a sliding
 *              compactor walks before it slides, so the contents are still at the old one.
 *              A field read off a GC object there must start from
 *              aro_gc_finalize_contents(c, old) — and fields read off that object are then
 *              current as well.  2026-10-29: korb_subclasses_sweep renamed the owners first and
 *              read `->subclasses` at the new address (mark_compact SEGV).
 * @kind problem
 * @problem.severity error
 * @id koruby/weak-walk-contents
 */
import cpp

predicate calls(Function f, Function g) {
  exists(FunctionCall c | c.getEnclosingFunction() = f and c.getTarget() = g)
}

/** the walk's own sweeps (AROH_WEAK_WALK's two entries and the *_sweep / *weak* they call), not whatever those reach */
predicate weakFn(Function f) {
  f.hasName(["korb_weak_walk", "korb_cext_weak_walk"])
  or
  exists(Function g | weakFn(g) and calls(g, f) and f.getName().regexpMatch(".*(_sweep|weak).*"))
}

/** a GC object: its first field is the AroObjectHeader */
predicate gcStruct(Struct s) {
  s.getCanonicalMember(0).(Field).getType().getUnspecifiedType().getName() = "AroObjectHeader"
}

Expr stripCasts(Expr e) {
  if e.getUnconverted() instanceof Cast
  then result = stripCasts(e.getUnconverted().(Cast).getExpr())
  else result = e.getUnconverted()
}

/** derived from aro_gc_finalize_contents, through field reads, element reads, accessors and locals */
predicate fromContents(Expr e0) {
  exists(Expr e | e = stripCasts(e0) |
    e.(FunctionCall).getTarget().hasName("aro_gc_finalize_contents")
    or
    fromContents(e.(FieldAccess).getQualifier())
    or
    fromContents(e.(ArrayExpr).getArrayBase())
    or
    exists(FunctionCall c | c = e and c.getTarget().getName().matches("korb\\_%") and fromContents(c.getAnArgument()))
    or
    exists(LocalScopeVariable v | v = e.(VariableAccess).getTarget() |
      fromContents(v.getInitializer().getExpr())
      or
      exists(AssignExpr a | a.getLValue().(VariableAccess).getTarget() = v | fromContents(a.getRValue()))
    )
  )
}

from PointerFieldAccess fa, Struct s
where
  weakFn(fa.getEnclosingFunction()) and
  s = fa.getQualifier().getFullyConverted().getUnspecifiedType().(PointerType).getBaseType().getUnspecifiedType() and
  gcStruct(s) and
  not fromContents(fa.getQualifier()) and
  not fa.getFile().getAbsolutePath().matches("/usr/%")
select fa, "weak walk reads " + s.getName() + "::" + fa.getTarget().getName() +
  " off an address not from aro_gc_finalize_contents"
