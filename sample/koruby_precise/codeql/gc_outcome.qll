/**
 * Where a collection can be seen by the code after a call (2026-12-04, trials/2026-12-04-codeql-triage).
 * Many may-GC functions allocate only to build the exception they return (`if (frozen) return korb_raise_frozen(..)`),
 * and their callers test the RESULT and return at once (`if (UNLIKELY(r.state != KORB_NORMAL)) return r;`, UNWRAP,
 * CHECK).  On the path that goes on, no collection ran.  normalGc(f): f can collect and still return normally;
 * a tested call to a function that cannot is a collection only on its abnormal branch.
 */
import cpp
import nogc
import semmle.code.cpp.controlflow.SSA
import semmle.code.cpp.controlflow.Dominance

/** `LIKELY(e)` / `UNLIKELY(e)` / `!!e` taken off */
Expr stripExpect(Expr e) {
  exists(Expr u | u = e.getUnconverted() |
    if u.(FunctionCall).getTarget().hasName("__builtin_expect")
    then result = stripExpect(u.(FunctionCall).getArgument(0))
    else if u instanceof NotExpr and u.(NotExpr).getOperand().getUnconverted() instanceof NotExpr
    then result = stripExpect(u.(NotExpr).getOperand().getUnconverted().(NotExpr).getOperand())
    else result = u)
}

/** a term of a `||` chain */
Expr orTerm(Expr e) {
  result = e.(LogicalOrExpr).getAnOperand().getUnconverted() or result = orTerm(e.(LogicalOrExpr).getAnOperand().getUnconverted())
}

predicate isNormalConst(Expr e) {
  e.getUnconverted().(EnumConstantAccess).getTarget().hasName("KORB_NORMAL")
}

/** `if (r.state != KORB_NORMAL) abn` / `if (r.state == KORB_NORMAL) .. else abn` with nothing else in the test */
predicate stateTest(IfStmt i, Variable r, Stmt abn) {
  exists(EqualityOperation eq, FieldAccess fa |
    (eq = stripExpect(i.getCondition()) or
     /* `if (r.state != KORB_NORMAL || r.value != KORB_NIL) return r;`: the code past it still has a NORMAL r */
     eq instanceof NEExpr and eq = orTerm(stripExpect(i.getCondition()))) and
    fa = eq.getAnOperand().getUnconverted() and fa.getTarget().hasName("state") and
    fa.getQualifier().getUnconverted().(VariableAccess).getTarget() = r and
    isNormalConst(eq.getAnOperand()) and
    (eq instanceof NEExpr and abn = i.getThen() or eq instanceof EQExpr and abn = i.getElse()))
}

/** the statement that holds call c as `RESULT r = c;` or `r = c;` */
predicate heldIn(Call c, Variable r, Stmt s) {
  exists(DeclStmt d | d = s and d.getADeclaration() = r and r.getInitializer().getExpr().getUnconverted() = c)
  or
  exists(AssignExpr ae | s.(ExprStmt).getExpr() = ae and ae.getRValue().getUnconverted() = c and
    ae.getLValue().(VariableAccess).getTarget() = r)
}

/** c's RESULT is tested by the very next statement; abn runs only when it is not KORB_NORMAL */
predicate testedCall(Call c, Stmt abn) {
  exists(Variable r, Stmt s, IfStmt i | heldIn(c, r, s) and i = s.getFollowingStmt() and stateTest(i, r, abn))
}

predicate returnedCall(Call c) { exists(ReturnStmt rs | rs.getExpr().getUnconverted() = c) }

/** the RESULT type (a typedef of a struct) */
predicate isResultType(Type t) { t.getUnspecifiedType().(Struct).getName() = "korb_result" or namesType(t, "RESULT") }

/** f can return a KORB_NORMAL RESULT (or does not return a RESULT at all) */
predicate mayReturnNormal(Function f) {
  not isResultType(f.getType())
  or
  not exists(f.getBlock())
  or
  exists(ReturnStmt rs | rs.getEnclosingFunction() = f and not inAbnormalBranch(rs) and mayBeNormal(rs.getExpr()))
}

/** the expressions a RESULT return can take its value from (keeps mayBeNormal off the rest of the DB) */
predicate retSource(Expr u) {
  exists(ReturnStmt rs | isResultType(rs.getEnclosingFunction().getType()) and u = rs.getExpr().getUnconverted())
  or
  exists(Expr p | retSource(p) | u = p.(ConditionalExpr).getThen().getUnconverted() or u = p.(ConditionalExpr).getElse().getUnconverted())
  or
  exists(VariableAccess va, SsaDefinition d, StackVariable r |
    retSource(va) and r = va.getTarget() and d.getAUse(r) = va and u = ssaInput(d, r).getUnconverted())
}

/** the defining values that reach SSA definition d (through phis) */
Expr ssaInput(SsaDefinition d, StackVariable r) {
  result = d.getDefiningValue(r) or result = ssaInput(d.getAPhiInput(r), r)
}

/** e can evaluate to a KORB_NORMAL RESULT */
predicate mayBeNormal(Expr e) {
  exists(Expr u | u = e.getUnconverted() and retSource(u) |
    if exists(MacroInvocation mi | mi.getExpr() = u and mi.getMacroName() = ["RESULT_RAISE_", "RESULT_RETURN_", "RESULT_NEXT_", "RESULT_BREAK_"])
    then none()
    else if u instanceof Call
    then (not exists(u.(Call).getTarget()) or mayReturnNormal(u.(Call).getTarget()))
    else if u instanceof VariableAccess and u.(VariableAccess).getTarget() instanceof StackVariable
    then exists(SsaDefinition d, StackVariable r | r = u.(VariableAccess).getTarget() and d.getAUse(r) = u and ssaMayBeNormal(d, r))
    else if u instanceof ConditionalExpr
    then (mayBeNormal(u.(ConditionalExpr).getThen()) or mayBeNormal(u.(ConditionalExpr).getElse()))
    else any())
}

/** the SSA definitions a returned variable can take its value from */
predicate retDef(SsaDefinition d, StackVariable r) {
  exists(VariableAccess va | retSource(va) and r = va.getTarget() and d.getAUse(r) = va)
  or
  exists(SsaDefinition p | retDef(p, r) and d = p.getAPhiInput(r))
}

predicate ssaMayBeNormal(SsaDefinition d, StackVariable r) {
  retDef(d, r) and
  ssaMayBeNormal0(d, r)
}

predicate ssaMayBeNormal0(SsaDefinition d, StackVariable r) {
  retDef(d, r) and mayBeNormal(d.getDefiningValue(r))
  or
  retDef(d, r) and not exists(d.getDefiningValue(r)) and not d.isPhiNode(r)
  or
  retDef(d, r) and ssaMayBeNormal0(d.getAPhiInput(r), r)
}

/** `return r;` on the abnormal branch of a test of r */
predicate inAbnormalBranch(ReturnStmt rs) {
  exists(IfStmt i, Variable r, Stmt abn | stateTest(i, r, abn) and rs.getParentStmt*() = abn and
    rs.getExpr().getUnconverted().(VariableAccess).getTarget() = r)
}

/** a return that hands back a non-KORB_NORMAL RESULT whatever the path */
predicate abnormalReturn(ReturnStmt rs) {
  isResultType(rs.getEnclosingFunction().getType()) and
  (inAbnormalBranch(rs) or not mayBeNormal(rs.getExpr()))
}

/** n can reach the function's normal exit without passing an abnormal return */
predicate exitsNormally(ControlFlowNode n) {
  n instanceof Function
  or
  exists(ControlFlowNode s | exitsNormally(s) and s = n.getASuccessor() and not inAbnormalReturn(n))
}

/** the return statement or a part of its value (an allocation for the exception's message) */
predicate inAbnormalReturn(ControlFlowNode n) {
  abnormalReturn(n) or abnormalReturn(n.(Expr).getEnclosingStmt())
}

/** `cs->disabled = true` ... `cs->disabled = was` (AroGcCommonState): an allocation between them cannot collect
 * (korb_ary_unshare, which a frozen-check guard calls with raw pointers in hand) */
predicate gcOffRegion(Call c) {
  exists(AssignExpr on, AssignExpr off |
    on.getLValue().(FieldAccess).getTarget().hasName("disabled") and on.getRValue().getValue() = "1" and
    off.getLValue().(FieldAccess).getTarget().hasName("disabled") and off != on and
    on.getEnclosingFunction() = c.getEnclosingFunction() and off.getEnclosingFunction() = c.getEnclosingFunction() and
    dominates(on, c) and postDominates(off, c))
}

/** inner is what branch node g tests, true when g is pol (through LIKELY / UNLIKELY and `!`) */
predicate testOf(Expr g, Expr inner, boolean pol) {
  (exists(g.getATrueSuccessor()) or exists(g.getAFalseSuccessor())) and inner = g.getUnconverted() and pol = true
  or
  exists(Expr o, boolean p0 | testOf(g, o, p0) |
    o.(FunctionCall).getTarget().hasName("__builtin_expect") and inner = o.(FunctionCall).getArgument(0).getUnconverted() and pol = p0
    or
    inner = o.(NotExpr).getOperand().getUnconverted() and pol = p0.booleanNot())
}

/** `p` / `p != NULL` / `p == NULL` as what branch node g tests: g's b edge is taken only when p is non-null */
predicate nonNullTest(Expr g, Parameter p, boolean b) {
  exists(Expr inner, boolean pol, boolean b0 | testOf(g, inner, pol) |
    (inner.(VariableAccess).getTarget() = p and b0 = true
     or
     exists(EqualityOperation eq | eq = inner and eq.getAnOperand().getUnconverted().(VariableAccess).getTarget() = p and
       eq.getAnOperand().getValue() = "0" | eq instanceof NEExpr and b0 = true or eq instanceof EQExpr and b0 = false)) and
    (if pol = true then b = b0 else b = b0.booleanNot()))
}

/** node n of p's function runs only when p is non-null */
predicate nonNullHere(Parameter p, ControlFlowNode n) {
  exists(Expr g, boolean b, ControlFlowNode succ | nonNullTest(g, p, b) and
    (b = true and succ = g.getATrueSuccessor() or b = false and succ = g.getAFalseSuccessor()) and
    strictcount(succ.getAPredecessor()) = 1 and bbDominates(succ.getBasicBlock(), n.getBasicBlock()))
}

/** call c hands p on as its argument j (`slots`, `slots + 1`) */
predicate passesParam(Call c, Parameter p, int j) {
  derivedFrom(c.getArgument(j).getUnconverted(), p)
}

/** a is p, p + k, or `p ? <from p> : NULL` (NULL whenever p is) */
predicate derivedFrom(Expr a, Parameter p) {
  a.(VariableAccess).getTarget() = p
  or
  a.(PointerArithmeticOperation).getAnOperand().getUnconverted().(VariableAccess).getTarget() = p
  or
  exists(LocalVariable l | a.(VariableAccess).getTarget() = l and l.isConst() and   /* `korb_value *const bs = slots ? slots + 1 : NULL` */
    derivedFrom(l.getInitializer().getExpr().getUnconverted(), p))
  or
  exists(ConditionalExpr ce | ce = a |
    ce.getCondition().getUnconverted().(VariableAccess).getTarget() = p and
    derivedFrom(ce.getThen().getUnconverted(), p) and ce.getElse().getValue() = "0")
}

/** argument j of c is a literal NULL pointer */
predicate nullArg(Call c, int j) {
  c.getArgument(j).getValue() = "0" and c.getTarget().getParameter(j).getType().getUnspecifiedType() instanceof PointerType
}

/** under context i of c's function (-1: none; k: parameter k is NULL), argument j of c is NULL */
predicate ctxArg(Call c, int i, int j) {
  nullArg(c, j) and (i = -1 or i = ctxParam(c.getEnclosingFunction()))
  or
  exists(Parameter p | p = c.getEnclosingFunction().getParameter(i) and i = ctxParam(c.getEnclosingFunction()) and passesParam(c, p, j))
}

/** the pointer parameters a context can name */
int ctxParam(Function f) { f.getParameter(result).getType().getUnspecifiedType() instanceof PointerType }

/** the one NULL argument a call's context is taken from (the first: conservative when there are more) */
int firstCtx(Call c, int i) { result = min(int j | ctxArg(c, i, j)) }

/** f can collect when its parameter i is NULL (i = -1: in any case); the closure of nogc.qll, with a call
 * that passes NULL followed in that context: the slots-less printers (korb_fprint_to_s passes NULL slots,
 * and every dispatch in them is under `if (slots)`) */
predicate mayGcCtx(Function f, int i) {
  (i = -1 or i = ctxParam(f)) and
  exists(Call c | c.getEnclosingFunction() = f and not gcOffRegion(c) and
    (i = -1 or not nonNullHere(f.getParameter(i), c)) |
    c.getTarget().hasName(["korb_alloc", "aro_gc_collect"]) or opaqueCall(c)
    or
    exists(Function g | g = c.getTarget() or g = calleeFn(c.(ExprCall).getExpr()) |
      if exists(firstCtx(c, i)) then mayGcCtx(g, firstCtx(c, i)) else mayGcCtx(g, -1)))
}

/** c passes a literal NULL for a parameter without which its callee cannot collect */
predicate nullSafeCall(Call c) {
  exists(Function g | g = c.getTarget() and exists(g.getBlock()) and mayGcFnNogc(g) and
    exists(firstCtx(c, -1)) and not mayGcCtx(g, firstCtx(c, -1)))
}

/** the CFG node from which a collection by call c is visible */
ControlFlowNode gcPoint(Call c) {
  not gcOffRegion(c) and not nullSafeCall(c) and
  result = gcPoint0(c)
}

ControlFlowNode gcPoint0(Call c) {
  (c.getTarget().hasName(["korb_alloc", "aro_gc_collect"]) or opaqueCall(c) or normalGc(c.getTarget()) or
   normalGc(calleeFn(c.(ExprCall).getExpr()))) and not boolTested(c, _) and result = c
  or
  mayGcCallCtx(c) and not testedCall(c, _) and not returnedCall(c) and not boolTested(c, _) and result = c
  or
  mayGcCallCtx(c) and testedCall(c, result)
  or
  /* `if (f(...)) return ...;` with f collecting only on its way to `return true` (korb_refined_dispatch, kcx_send_fast) */
  mayGcCallCtx(c) and boolTested(c, result)
  or
  mayGcCallCtx(c) and boolTested(c, _) and falseAfterGc(c.getTarget()) and result = c
}

/** `if (c) then` / `if (!c) .. else then`: abn is the branch taken when c is true (nothing else in the test) */
predicate boolTested(Call c, Stmt abn) {
  exists(IfStmt i, Expr inner, boolean pol | testOfCond(i.getCondition(), inner, pol) and inner = c |
    pol = true and abn = i.getThen() or pol = false and abn = i.getElse())
}

/** testOf restricted to an if's whole condition */
predicate testOfCond(Expr cond, Expr inner, boolean pol) {
  inner = cond.getUnconverted() and pol = true
  or
  exists(Expr o, boolean p0 | testOfCond(cond, o, p0) |
    o.(FunctionCall).getTarget().hasName("__builtin_expect") and inner = o.(FunctionCall).getArgument(0).getUnconverted() and pol = p0
    or
    inner = o.(NotExpr).getOperand().getUnconverted() and pol = p0.booleanNot())
}

/** a return that can hand back false / 0 (anything but a non-zero constant) */
predicate falsyReturn(ReturnStmt rs) {
  exists(rs.getExpr()) and not (rs.getExpr().isConstant() and rs.getExpr().getValue() != "0")
}

/** n can reach a falsy return */
predicate reachesFalsy(ControlFlowNode n) {
  falsyReturn(n) or exists(ControlFlowNode s | s = n.getASuccessor() and reachesFalsy(s))
}

/** f can collect and then return false (so a caller's `if (f()) return` does not cover the collection) */
predicate falseAfterGc(Function f) {
  exists(Call c, ControlFlowNode p | c.getEnclosingFunction() = f and p = gcPoint(c) and reachesFalsy(p))
}

/** mayGcCall, with the callee taken in the context of the NULL c passes it (mayGcCtx) */
predicate mayGcCallCtx(Call c) {
  opaqueCall(c) or c.getTarget().hasName(["korb_alloc", "aro_gc_collect"])
  or
  exists(Function g | g = c.getTarget() or g = calleeFn(c.(ExprCall).getExpr()) |
    if exists(firstCtx(c, -1)) then mayGcCtx(g, firstCtx(c, -1)) else mayGcCtx(g, -1))
}

/** f can collect and then return normally */
predicate normalGc(Function f) {
  exists(Call c, ControlFlowNode p | c.getEnclosingFunction() = f and p = gcPoint(c) and exitsNormally(p))
}

/** a node the stale-after-GC queries count as a collection */
predicate gcNode(ControlFlowNode n) { n = gcPoint(_) }
