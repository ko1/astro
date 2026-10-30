/**
 * @name Write barrier against a payload buffer
 * @description The holder handed to aro_gc_store / aro_gc_store_bulk (ARO_STORE /
 *              ARO_STORE_BULK) is the object a generational GC re-scans when it is
 *              remembered.  A VALUE_ARRAY (KorbArrayItems) is never scanned by itself —
 *              its owner (Array / Hash / Object / Env) walks the live prefix — and a
 *              STR_BUF has no edges, so a barrier against either is lost: the young
 *              value stored there is not seen by the next minor GC.  Pass the owner.
 *              Also flags a call to a function that returns such a buffer (the
 *              korb_ary_owner / korb_hash_owner shape before 2026-10-29).
 * @kind problem
 * @problem.severity error
 * @id koruby/wb-holder-buffer
 */
import cpp

Expr stripCasts(Expr e) {
  if e.getUnconverted() instanceof Cast
  then result = stripCasts(e.getUnconverted().(Cast).getExpr())
  else result = e.getUnconverted()
}

predicate bufferType(Type t) {
  t.getUnspecifiedType().(PointerType).getBaseType().getUnspecifiedType().getName() =
    ["KorbArrayItems", "KorbStrBuf"]
}

predicate bufferExpr(Expr e) {
  bufferType(stripCasts(e).getType())
  or
  exists(FunctionCall fc, ReturnStmt r |
    fc = stripCasts(e) and r.getEnclosingFunction() = fc.getTarget() and bufferExpr(r.getExpr())
  )
}

from FunctionCall c
where
  c.getTarget().getName() = ["aro_gc_store", "aro_gc_store_bulk"] and
  bufferExpr(c.getArgument(1)) and
  not c.getFile().getAbsolutePath().matches("/usr/%")
select c, "write-barrier holder is a payload buffer that the GC scans only through its owner — barrier the owner"
