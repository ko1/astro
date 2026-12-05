/**
 * @name SCAN_EDGES reads through an edge it has just visited
 * @description After ARO_GC_VISIT_EDGE / ARO_GC_VISIT_EDGE_PTR on `&X->f`, the slot holds the
 *              target's new address — but whether the target's contents are already there
 *              depends on the collector: a Cheney forward has copied them, a sliding
 *              compactor (mark_compact) updates every pointer before it moves anything.  A
 *              scan that goes on to read the target (an owner walking its payload buffer)
 *              must take the address from ARO_GC_INTERIOR_AT(fn, old, X->f), not X->f —
 *              directly or through an accessor (korb_ary_ptr(X) reads X->items_priv).
 *              2026-10-29: mark_compact walked the elements of each Array / Hash / Object /
 *              Env at the post-slide address before the slide (82 WCRASH in the corpus).
 * @kind problem
 * @problem.severity error
 * @id koruby/scan-interior-after-visit
 */
import cpp

/** inside an invocation of `name`, its own tokens or an argument */
predicate inMacro(Expr e, string name) {
  exists(MacroInvocation mi | mi.getMacroName() = name |
    e = mi.getAnExpandedElement() or e.getParent+() = mi.getAnExpandedElement()
  )
}

/** `&X->f` handed to an edge visitor */
predicate visit(AddressOfExpr ao, Variable x, Field f) {
  (
    /* ARO_GC_VISIT_EDGE_PTR: fn(ctx, (void **)&X->f) */
    exists(FunctionCall c | c.getArgument(1).getUnconverted() = ao |
      c.getNumberOfArguments() = 2 and
      c.getTarget().getParameter(1).getType().getUnspecifiedType().(PointerType).getBaseType().getUnspecifiedType() instanceof VoidPointerType
    )
    or
    /* ARO_GC_VISIT_EDGE: _aro_vs = (ARO_VALUE *)&X->f, then fn(ctx, &_aro_raw) and the write-back */
    exists(Variable vs | vs.getName() = "_aro_vs" and stripCasts(vs.getInitializer().getExpr()) = ao)
  ) and
  exists(PointerFieldAccess fa | fa = ao.getOperand() |
    f = fa.getTarget() and x = fa.getQualifier().(VariableAccess).getTarget()
  )
}

Expr stripCasts(Expr e) {
  if e.getUnconverted() instanceof Cast
  then result = stripCasts(e.getUnconverted().(Cast).getExpr())
  else result = e.getUnconverted()
}

predicate derefUse(Expr e) {
  exists(Expr p | p = e.getParent() |
    p instanceof PointerDereferenceExpr or
    p.(ArrayExpr).getArrayBase() = e or
    p.(PointerFieldAccess).getQualifier() = e or
    p instanceof PointerArithmeticOperation or
    p instanceof Call or
    (p instanceof Cast or p instanceof ParenthesisExpr) and derefUse(p)
  )
}

/** `fn` reads `f` off its parameter `i` (itself or through a callee) */
predicate readsField(Function fn, Field f, int i) {
  exists(PointerFieldAccess fa | fa.getEnclosingFunction() = fn and fa.getTarget() = f |
    fa.getQualifier().(VariableAccess).getTarget() = fn.getParameter(i)
  )
  or
  exists(FunctionCall c, int j | c.getEnclosingFunction() = fn and readsField(c.getTarget(), f, j) |
    c.getArgument(j).getUnconverted().(VariableAccess).getTarget() = fn.getParameter(i)
  )
}

/** a read of `f` off `x` that uses it as an address, or a call that does */
predicate reread(Expr r, Variable x, Field f) {
  exists(PointerFieldAccess fa | fa = r |
    fa.getTarget() = f and fa.getQualifier().(VariableAccess).getTarget() = x and derefUse(fa)
  )
  or
  exists(FunctionCall c, int i | c = r |
    c.getArgument(i).getUnconverted().(VariableAccess).getTarget() = x and readsField(c.getTarget(), f, i)
  )
}

from AddressOfExpr ao, Variable x, Field f, Expr r
where
  visit(ao, x, f) and
  reread(r, x, f) and
  r.getEnclosingFunction() = ao.getEnclosingFunction() and
  ao.getASuccessor+() = r and
  r.getEnclosingStmt().getParentStmt*() = x.getParentScope() and   /* the same expansion, not the next loop turn's */
  not inMacro(r, "ARO_GC_INTERIOR_AT") and
  not r.getFile().getAbsolutePath().matches("/usr/%")
select r, "reads " + x.getName() + "->" + f.getName() + " after visiting it — take the address from ARO_GC_INTERIOR_AT"
