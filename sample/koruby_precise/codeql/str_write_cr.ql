/**
 * @name String bytes or length written without dropping the coderange
 * @description A String's coderange (7bit / valid / broken, cached in capa_enc) is only right while nothing
 *              wrote its bytes or length since it was computed.  Bytes are written through korb_str_ptr_w /
 *              korb_str_data_w (which drop it) or korb_str_ptr_keep (the writer sets it itself), and the length
 *              through korb_str_set_len / korb_str_len_keep.  Flags a write through a pointer from the read
 *              accessors korb_str_ptr / korb_str_data — a store, ++/--, the destination of memcpy & co., or an
 *              argument the callee writes through (followed into the callee, transitively) — and a direct store
 *              to KorbString::len.
 * @kind problem
 * @problem.severity error
 * @id koruby/str-write-cr
 */
import cpp
import semmle.code.cpp.dataflow.new.DataFlow

class ReadAccessorCall extends FunctionCall {
  ReadAccessorCall() { this.getTarget().getName() = ["korb_str_ptr", "korb_str_data"] }
}

/** e is (an offset into / a cast of) a pointer that flows locally from `src` */
predicate derived(Expr e, DataFlow::Node src) {
  exists(DataFlow::Node n | DataFlow::localFlow(src, n) | n.asExpr() = e)
  or
  derived(e.(Cast).getExpr(), src)
  or
  derived(e.(PointerArithmeticOperation).getAnOperand(), src)
  or
  derived(e.(ArrayExpr).getArrayBase(), src)
  or
  derived(e.(AddressOfExpr).getOperand(), src)
  or
  derived(e.(ConditionalExpr).getThen(), src)
  or
  derived(e.(ConditionalExpr).getElse(), src)
  or
  exists(Expr m | derived(m, src) and not m = src.asExpr() and
    (m instanceof PointerArithmeticOperation or m instanceof Cast or m instanceof AddressOfExpr or m instanceof ConditionalExpr) and
    DataFlow::localFlow(DataFlow::exprNode(m), DataFlow::exprNode(e)) and not e = m)
}

string memWriter() {
  result = ["memcpy", "memmove", "memset", "strcpy", "strncpy", "strcat", "__builtin_memcpy", "__builtin_memmove",
            "__builtin_memset", "snprintf", "sprintf", "vsnprintf", "vsprintf", "strftime"]
}

/** the expression `w` writes through a pointer derived from `src` */
predicate writesVia(Expr w, DataFlow::Node src) {
  exists(Assignment a | a = w |
    derived(a.getLValue().(PointerDereferenceExpr).getOperand(), src) or
    derived(a.getLValue().(ArrayExpr).getArrayBase(), src))
  or
  exists(CrementOperation c | c = w |
    derived(c.getOperand().(PointerDereferenceExpr).getOperand(), src) or
    derived(c.getOperand().(ArrayExpr).getArrayBase(), src))
  or
  exists(FunctionCall fc, int i | fc = w and derived(fc.getArgument(i), src) |
    fc.getTarget().getName() = memWriter() and i = 0
    or
    fc.getTarget().getName() = ["read", "fread", "pread", "recv", "recvfrom", "getline", "fgets"] and i = [0, 1]
    or
    not fc.getTarget().getName() = memWriter() and
    (writesParam(fc.getTarget(), i) or externalNonConst(fc.getTarget(), i))
  )
}

/** f writes through its parameter i (directly or by handing it on) */
predicate writesParam(Function f, int i) {
  f.hasDefinition() and
  exists(Parameter p, Expr w | p = f.getParameter(i) and w.getEnclosingFunction() = f |
    writesVia(w, DataFlow::parameterNode(p))
  )
}

/** a library function (no body here) taking a non-const char / void pointer at i */
predicate externalNonConst(Function f, int i) {
  not f.hasDefinition() and
  not f.getName() = ["korb_str_ptr_w", "korb_str_data_w", "korb_str_ptr_keep", "free", "realloc"] and
  exists(PointerType pt | pt = f.getParameter(i).getType().getUnderlyingType() |
    not pt.getBaseType().isConst() and
    (pt.getBaseType().getUnspecifiedType() instanceof CharType or pt.getBaseType().getUnspecifiedType() instanceof VoidType)
  )
}

from Expr w, string what
where
  not w.getFile().getAbsolutePath().matches("/usr/%") and
  (
    exists(ReadAccessorCall src | writesVia(w, DataFlow::exprNode(src))) and
    what = "a write through a korb_str_ptr / korb_str_data pointer"
    or
    exists(Assignment a, FieldAccess fa | a = w and fa = a.getLValue() |
      fa.getTarget().getName() = "len" and fa.getTarget().getDeclaringType().getName() = "KorbString" and
      not a.getEnclosingFunction().getName() = ["korb_str_set_len", "korb_str_len_keep", "korb_str_alloc", "korb_str_alloc_capa"]
    ) and what = "a store to KorbString::len"
    or
    exists(CrementOperation c, FieldAccess fa | c = w and fa = c.getOperand() |
      fa.getTarget().getName() = "len" and fa.getTarget().getDeclaringType().getName() = "KorbString"
    ) and what = "a store to KorbString::len"
  )
select w, "coderange kept across " + what + " — write through korb_str_ptr_w / korb_str_set_len (" +
  w.getFile().getRelativePath() + ":" + w.getLocation().getStartLine().toString() + ":" + w.getEnclosingFunction().getName() + ")"
