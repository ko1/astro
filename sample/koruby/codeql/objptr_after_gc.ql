/**
 * @name Object pointer (VAL2*) held across a may-GC call
 * @description `KorbRange *r = VAL2RANGE(v)` is a raw pointer to a moving object: the
 *              copy of the object moves, the pointer does not (2026-10-20 String#[] /
 *              slice SEGV: r->rend read after the begin's #to_int).
 * @kind problem
 * @problem.severity error
 * @id koruby/objptr-after-gc
 */
import gc_reach

predicate seed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  v.getType().getUnspecifiedType() instanceof PointerType and
  exists(Expr src, MacroInvocation mi |
    src = def.getDefiningValue(v) and (mi.getMacroName().matches("VAL2%") or mi.getMacroName().matches("SELF_%")) and
    mi.getExpr() = src.getUnconverted()) and
  start = def.getDefinition()
}

from SsaDefinition def, StackVariable v, VariableAccess use, int dl
where Stale<seed/3>::stale(def, v, use) and dl = def.getLocation().getStartLine()
select use, use.getFile().getBaseName() + ":" + use.getLocation().getStartLine() + " def@" + dl.toString() + " in " + use.getEnclosingFunction().getName() +
  "  object pointer '" + v.getName() + "' taken by VAL2*, a may-GC call ran, used here — stale under moving GC"
