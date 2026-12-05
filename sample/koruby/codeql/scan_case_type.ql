/**
 * @name SCAN_EDGES case reads the object as another type
 * @description In a switch over the object type tag (KORB_OBJ_<X>), the code a case reaches
 *              — its own block and whatever it falls through to — must view the scanned
 *              object as Korb<X>.  `case KORB_OBJ_FIBER: case KORB_OBJ_THREAD:` read a
 *              KorbFiberRep as a korb_thread (2026-10-29: immix aborted on a fiber's stack
 *              pointer taken for an edge; copy ignored it because it only forwards heap
 *              addresses).
 * @kind problem
 * @problem.severity error
 * @id koruby/scan-case-type
 */
import cpp

bindingset[s]
string norm(string s) { result = s.toLowerCase().replaceAll("_", "") }

/** the struct a type tag's object is: KORB_OBJ_STR_BUF ↔ KorbStrBuf, … */
bindingset[tag, st]
predicate tagType(string tag, string st) {
  tag = "KORB_OBJ_VALUE_ARRAY" and st = "KorbArrayItems"
  or
  norm(tag.suffix(9)) = norm(st.suffix(4))
}

Expr stripCasts(Expr e) {
  if e.getUnconverted() instanceof Cast
  then result = stripCasts(e.getUnconverted().(Cast).getExpr())
  else result = e.getUnconverted()
}

predicate inBody(ControlFlowNode n, SwitchStmt s) {
  n.(Expr).getEnclosingStmt().getParentStmt*() = s.getStmt()
  or
  n.(Stmt).getParentStmt*() = s.getStmt()
  or
  n.(Initializer).getExpr().getEnclosingStmt().getParentStmt*() = s.getStmt()   /* `T *x = …;` in the case */
}

/** reached from the case label without leaving the switch body (a loop around it does not count) */
predicate reach(SwitchCase sc, ControlFlowNode n) {
  n = sc
  or
  exists(ControlFlowNode p | reach(sc, p) and n = p.getASuccessor() and inBody(n, sc.getSwitchStmt()))
}

/** the object `s` switches on: `v` in `switch (v->flags & …)`, or the `p` that `v = (AroObjectHeader *)(p)` came from */
predicate subject(SwitchStmt s, Variable v) {
  exists(PointerFieldAccess fa | fa.getParent*() = s.getExpr() and fa.getTarget().getName() = "flags" |
    v = stripCasts(fa.getQualifier()).(VariableAccess).getTarget()
    or
    v = stripCasts(stripCasts(fa.getQualifier()).(VariableAccess).getTarget().getInitializer().getExpr()).(VariableAccess).getTarget()
  )
}

from SwitchCase sc, EnumConstant ec, Cast cast, Struct st
where
  ec = sc.getExpr().getUnconverted().(EnumConstantAccess).getTarget() and
  ec.getName().matches("KORB_OBJ_%") and
  st = cast.getType().getUnspecifiedType().(PointerType).getBaseType().getUnspecifiedType() and
  st.getName().matches("Korb%") and
  subject(sc.getSwitchStmt(), stripCasts(cast.getExpr()).(VariableAccess).getTarget()) and   /* the switched-on object itself */
  reach(sc, stripCasts(cast.getExpr())) and   /* a conversion is no CFG node: its operand is */
  not tagType(ec.getName(), st.getName()) and
  not cast.getFile().getAbsolutePath().matches("/usr/%")
select cast, "case " + ec.getName() + " reaches a view of the object as " + st.getName()
