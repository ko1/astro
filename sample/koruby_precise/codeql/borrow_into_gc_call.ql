/**
 * @name Borrowed bytes passed to a call that reads them after it may collect
 * @description The gap borrow_after_gc leaves: a raw pointer into a movable buffer (an ARO_BORROW accessor's
 *              result, e.g. korb_str_ptr) handed to a function that allocates before it reads that argument —
 *              korb_str_new(c, s, korb_str_ptr(t), n) copies from where t's bytes were before the collection.
 *              2026-10-22: korb_bi_print passed `$,`'s bytes to korb_out_emit → korb_str_new (GC STRESS SEGV).
 *              2026-12-02: the callee's parameter is also followed through pointer locals copied from it
 *              (missed until the Lean model lean/KorubyGC/Borrow.lean; koruby had no such site).
 * @kind problem
 * @problem.severity error
 * @id koruby/borrow-into-gc-call
 */
import gc_reach

/** `f` is declared with the ARO_BORROW marker on its declarator line. */
predicate isBorrowAccessor(Function f) {
  exists(MacroInvocation mi, FunctionDeclarationEntry fde |
    mi.getMacroName() = "ARO_BORROW" and
    fde = f.getADeclarationEntry() and
    mi.getFile() = fde.getFile() and
    mi.getLocation().getStartLine() = fde.getLocation().getStartLine()
  )
}

class BorrowExpr extends Expr {
  BorrowExpr() {
    this.(FieldAccess).getTarget().getName() = ["data", "data_priv"] and
    this.(FieldAccess).getTarget().getDeclaringType().getName() = ["KorbStrBuf", "KorbArrayItems"]
    or
    isBorrowAccessor(this.(FunctionCall).getTarget())
  }
}

/** The pointer value of `b` reaches `e` by conversions, pointer arithmetic or a pointer local (as borrow_after_gc). */
predicate borrowFlowsTo(Expr e, BorrowExpr b) {
  e = b
  or
  borrowFlowsTo(e.(Conversion).getExpr(), b)
  or
  borrowFlowsTo(e.(PointerArithmeticOperation).getAnOperand(), b)
  or
  borrowFlowsTo(e.(AddressOfExpr).getOperand().(ArrayExpr).getArrayBase(), b)
  or
  exists(SsaDefinition d2, StackVariable v2 |
    e = d2.getAUse(v2) and
    v2.getUnspecifiedType() instanceof PointerType and
    borrowFlowsTo(d2.getDefiningValue(v2), b)
  )
}

/** `n` in `f` is reached from f's entry; `saw` = a may-GC call completed on the way. */
predicate reachG(Function f, ControlFlowNode n, boolean saw) {
  n = f.getEntryPoint() and saw = false
  or
  exists(ControlFlowNode prev, boolean s0 |
    reachG(f, prev, s0) and
    n = prev.getASuccessor() and
    (if mayGcNode(prev) then saw = true else saw = s0)
  )
}

/** An access that only tests the pointer (`p && …`, `if (p)`, `p == NULL`): the bytes are not read. */
predicate testOnly(VariableAccess a) {
  exists(Expr e | e = a.getFullyConverted() |
    e.getParent() instanceof LogicalAndExpr or e.getParent() instanceof LogicalOrExpr or
    e.getParent() instanceof NotExpr or e.getParent() instanceof ComparisonOperation or
    e = any(IfStmt s).getCondition() or e = any(ConditionalExpr x).getCondition() or
    e = any(Loop l).getCondition()
  )
}

/** A read of parameter p's incoming value (SSA: a re-find `p = …` starts a new, fresh value). */
predicate incoming(VariableAccess a, Parameter p) {
  exists(SsaDefinition d | d.definedByParameter(p) and a = d.getAUse(p))
}

/** `e` holds parameter p's incoming pointer value (the parameter itself, converted, or offset). */
predicate paramFlows(Expr e, Parameter p) {
  incoming(e, p)
  or
  paramFlows(e.(Conversion).getExpr(), p)
  or
  paramFlows(e.(PointerArithmeticOperation).getAnOperand(), p)
  or
  exists(SsaDefinition d2, StackVariable v2 |
    e = d2.getAUse(v2) and
    not v2 instanceof Parameter and
    v2.getUnspecifiedType() instanceof PointerType and
    paramFlows(d2.getDefiningValue(v2), p)
  )
}

/** A read of p's incoming value: p itself or a pointer local copied from it. */
predicate paramUse(VariableAccess a, Parameter p) { paramFlows(a, p) }

/**
 * Functions whose may-GC point cannot come before the read on any real path, which the CFG walk cannot see:
 * korb_io_wr_p parks only on a non-blocking fd with a CTX, and copies p into the write buffer first
 * ("`p` is dead from here on"); every other path cannot park.  korb_io_wr / korb_io_wr_checked reach p only through it.
 */
predicate readsBeforeGcByDesign(Function f) { f.hasName("korb_io_wr_p") }

/** f's pointer parameter i is read after a may-GC call in f, or handed on to a call that does so. */
predicate readsAfterGc(Function f, int i) {
  not readsBeforeGcByDesign(f) and
  exists(Parameter p |
    p = f.getParameter(i) and
    p.getUnspecifiedType() instanceof PointerType and
    (
      exists(VariableAccess use | paramUse(use, p) and not testOnly(use) and reachG(f, use, true))
      or
      exists(FunctionCall fc, int j |
        fc.getEnclosingFunction() = f and
        paramFlows(fc.getArgument(j), p) and
        readsAfterGc(fc.getTarget(), j)
      )
    )
  )
}

from FunctionCall fc, int i, BorrowExpr b
where
  readsAfterGc(fc.getTarget(), i) and
  borrowFlowsTo(fc.getArgument(i), b) and
  not fc.getFile().getAbsolutePath().matches("/usr/%")
select fc.getArgument(i),
  fc.getFile().getBaseName() + ":" + fc.getLocation().getStartLine() + " in " + fc.getEnclosingFunction().getName() +
    "  borrowed bytes passed to " + fc.getTarget().getName() + " (argument " + i +
    "), which reads them after a may-GC call"
