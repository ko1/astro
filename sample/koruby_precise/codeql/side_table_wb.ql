/**
 * @name Side-table edge written without the class's write barrier
 * @description A class's SCAN_EDGES also walks memory outside its payload: the method
 *              entries (owner / super_owner / dm_proc / refine_set / def_cref), the
 *              resolved-method table (korb_cmc entries) and the MRO cache (mro_c).  A
 *              generational GC re-scans an old class only when it is remembered, so such
 *              a write needs KORB_SIDE_WB(class) (ARO_WB_HOLDER) or must follow
 *              korb_class_method_slot (which barriers for its caller); KORB_SIDE_ROOTED()
 *              marks a write into an entry no class owns (vm->methods, vm->orphans: roots) —
 *              with no may-GC call
 *              between the barrier and the write, which would let a minor GC clear the
 *              remembered bit first.
 * @kind problem
 * @problem.severity error
 * @id koruby/side-table-wb
 */
import cpp
import gc_reach

/** a store that adds or replaces a side-table edge */
predicate sideWrite(Assignment a) {
  exists(FieldAccess fa | fa = a.getLValue() |
    (
      fa.getTarget().getDeclaringType().getName() = "korb_method" and
      fa.getTarget().getName() = ["owner", "super_owner", "dm_proc", "refine_set", "def_cref"]
      or
      fa.getTarget().getDeclaringType().getName() = "korb_cmc_ent" and fa.getTarget().getName() = "def_class"
      or
      fa.getTarget().getDeclaringType().getName() = "KorbClass" and
      fa.getTarget().getName() = ["mro_c", "cmc", "methods"]
    ) and
    not (fa instanceof DotFieldAccess and fa.getQualifier().(VariableAccess).getTarget() instanceof LocalScopeVariable) and   /* a struct on the C stack */
    not a.getRValue().isConstant()
  )
  or
  /* a whole entry: `*sm = tmp`, `t->e[i] = (struct korb_cmc_ent){…}` */
  a.getLValue().getUnspecifiedType().getName() = ["korb_method", "korb_cmc_ent"] and
  not a.getLValue().(VariableAccess).getTarget() instanceof LocalScopeVariable
  or
  /* `k->methods[n] = m`: publishes an entry and its edges */
  exists(ArrayExpr ae, FieldAccess fa | ae = a.getLValue() and fa = ae.getArrayBase() |
    fa.getTarget().getDeclaringType().getName() = "KorbClass" and fa.getTarget().getName() = "methods"
  )
  or
  threadRepWrite(a)
}

/* An ended thread rep's edges are scanned through its Thread object (SCAN_EDGES of
 * KORB_OBJ_THREAD), so a write to one needs KORB_THREAD_REP_WB (0f6d4e751: Thread#[]= on
 * an ended thread created its table through `&t->tls` with no barrier). */
predicate threadEdgeField(Field f) {
  f.getDeclaringType().getName() = "korb_thread" and
  f.getName() = ["args", "blk", "captured_self", "result", "exc", "tls", "tvars", "tl_gv", "name",
                 "pending_ints", "tgroup", "int_masks"]
}

predicate threadEdgeLoc(Expr e) {
  threadEdgeField(e.(FieldAccess).getTarget())
  or
  threadEdgeField(e.(ArrayExpr).getArrayBase().(FieldAccess).getTarget())
}

predicate threadRepWrite(Assignment a) {
  threadEdgeLoc(a.getLValue()) and not a.getRValue().isConstant()
  or
  /* through a pointer parameter some caller binds to `&t->field` */
  exists(Parameter p, int i, Call c |
    a.getLValue().(PointerDereferenceExpr).getOperand().(VariableAccess).getTarget() = p and
    p = a.getEnclosingFunction().getParameter(i) and c.getTarget() = a.getEnclosingFunction() and
    threadEdgeLoc(c.getArgument(i).(AddressOfExpr).getOperand()) and
    not a.getRValue().isConstant())
}

/** ARO_WB_HOLDER / KORB_SIDE_WB: the barrier alone */
predicate holderBarrier(FunctionCall c) {
  c.getTarget().getName() = "aro_gc_store_bulk" and c.getArgument(4).getValue() = "0"
}

/** a callee that hands out an entry already barriered for the caller's stores (it ends with the barrier) */
predicate barrierFn(Function f) {
  f.getName() = "korb_class_method_slot"
  or
  exists(FunctionCall c | holderBarrier(c) and c.getEnclosingFunction() = f |
    forall(ReturnStmt r | r.getEnclosingFunction() = f | c.getASuccessor+() = r)
  )
}

predicate barrier(ControlFlowNode n) {
  holderBarrier(n)
  or
  barrierFn(n.(FunctionCall).getTarget())
  or
  exists(MacroInvocation mi | mi.getMacroName() = "KORB_SIDE_ROOTED" and n = mi.getExpr())
}

/** reached from a barrier without passing a may-GC call */
predicate fromBarrier(ControlFlowNode n) {
  exists(ControlFlowNode b | barrier(b) and n = b.getASuccessor() and not mayGcNode(n))
  or
  exists(ControlFlowNode p | fromBarrier(p) and n = p.getASuccessor() and not mayGcNode(n) and not barrier(p))
}

/** reaches a barrier without passing a may-GC call */
predicate toBarrier(ControlFlowNode n) {
  exists(ControlFlowNode s | s = n.getASuccessor() | barrier(s) or (toBarrier(s) and not mayGcNode(s)))
}

from Assignment a
where
  sideWrite(a) and
  not a.getFile().getAbsolutePath().matches("/usr/%") and
  not fromBarrier(a) and
  not toBarrier(a)
select a, "side-table edge written in " + a.getEnclosingFunction().getName() +
  " with no class write barrier around it (KORB_SIDE_WB, or korb_class_method_slot before it)"
