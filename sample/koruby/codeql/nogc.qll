/**
 * The may-GC closure every GC query shares (2026-12-02, trials/2026-12-02-koruby-gc-lean-model).
 * A function may GC when it reaches korb_alloc / aro_gc_collect, or an indirect call that is not known not to:
 * - a call through `x.fn` of a 1-member struct `T { fn }` built only by ARO_NOGC_FN(T, f) (nogc_fn.ql checks f) /
 *   ARO_NOGC_TRUST(T, p) (runtime/aro_gc_effect.h),
 * - a call through NodeKind's generated hash / walk / specializer / dumper members or a node_walk_fn_t
 *   (nogc_kind.ql checks every function stored there),
 * - `_Generic(...)(...)` / `(a, f)(...)`, which name their callee (a direct call).
 * Before, only direct calls were followed, so a function whose only way to a GC is an indirect call (EVAL, a
 * block call) counted as not GCing.
 */
import cpp

/** T of an ARO_NOGC_FN / ARO_NOGC_TRUST expansion */
predicate nogcType(Struct t) {
  exists(MacroInvocation mi |
    mi.getMacroName() = ["ARO_NOGC_FN", "ARO_NOGC_TRUST"] and
    mi.getExpr().getUnspecifiedType() = t)
}

/** the `fn` member of a no-GC callback type */
predicate nogcField(Field fd) { nogcType(fd.getDeclaringType()) and fd.getName() = "fn" }

/** NodeKind's members astrogen fills with its generated hash / walk / specializer / dumper functions (each checked by nogc_kind.ql) */
predicate nogcKindField(Field fd) {
  fd.getDeclaringType().hasName("NodeKind") and fd.getName() = ["hash_func", "hopt_func", "walk_func", "specializer", "dumper"]
}

/** `t` is (a const of) the typedef `name` */
predicate namesType(Type t, string name) {
  t.(TypedefType).hasName(name) or namesType(t.(SpecifiedType).getBaseType(), name)
}

/** the walk callback type: every function that becomes one is checked by nogc_kind.ql */
predicate nogcFnType(Type t) { namesType(t, "node_walk_fn_t") }

/** the callee with a leading `*` taken off: `(*f)(...)` calls f */
Expr calleeCore(ExprCall c) {
  result = c.getExpr().getUnconverted().(PointerDereferenceExpr).getOperand().getUnconverted()
  or
  not c.getExpr().getUnconverted() instanceof PointerDereferenceExpr and result = c.getExpr().getUnconverted()
}

/** an indirect call that does not GC: through `x.fn` of a no-GC callback type, a NodeKind hash / walk member,
 * or a node_walk_fn_t value */
predicate nogcCall(Call c) {
  not exists(c.getTarget()) and
  (
    exists(FieldAccess fa | fa = calleeCore(c) and (nogcField(fa.getTarget()) or nogcKindField(fa.getTarget())))
    or
    nogcFnType(calleeCore(c).getType())
  )
}

/** the function a callee expression names after all: `_Generic(x, ...: f)` or `(a, f)` */
Function calleeFn(Expr e) {
  result = e.getUnconverted().(FunctionAccess).getTarget()
  or
  result = calleeFn(e.getUnconverted().(CommaExpr).getRightOperand())
}

/** an indirect call whose callee is not a known function nor a no-GC callback */
predicate opaqueCall(Call ic) {
  not exists(ic.getTarget()) and not nogcCall(ic) and not exists(calleeFn(ic.(ExprCall).getExpr()))
}

predicate directCalls(Function f, Function g) {
  exists(FunctionCall c | c.getEnclosingFunction() = f and c.getTarget() = g)
  or
  exists(ExprCall c | c.getEnclosingFunction() = f and calleeFn(c.getExpr()) = g)
}

/** may-GC: reaches korb_alloc / aro_gc_collect, or holds an indirect call that is not a no-GC one */
predicate mayGcFnNogc(Function f) {
  f.hasName("korb_alloc") or f.hasName("aro_gc_collect")
  or
  exists(Call ic | ic.getEnclosingFunction() = f and opaqueCall(ic))
  or
  exists(Function g | mayGcFnNogc(g) and directCalls(f, g))
}

/** the call may GC: its callee may, or it is an opaque indirect call */
predicate mayGcCall(Call c) {
  mayGcFnNogc(c.getTarget()) or mayGcFnNogc(calleeFn(c.(ExprCall).getExpr())) or opaqueCall(c)
}
