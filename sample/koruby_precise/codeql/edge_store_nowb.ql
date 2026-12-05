/**
 * @name Plain store into an ARO_GC_EDGE field
 * @description A field of a GC object declared with ARO_GC_EDGE holds a GC edge: a generational GC re-scans an old object
 *              only when a write barrier remembered it, so a store goes through ARO_STORE (aro_gc_store).
 *              A plain `o->f = v` hides v from the next minor GC when o is old.  A constant (nil, a Fixnum
 *              literal) is no young object and needs no barrier.  The audit build (ARO_GC_WB_AUDIT) makes these
 *              fields const for the compiler; this keeps the release-build tree honest without it.
 * @kind problem
 * @problem.severity error
 * @id koruby/edge-store-nowb
 */
import cpp

/** f is declared with ARO_GC_EDGE on its declarator line */
predicate edgeField(Field f) {
  exists(MacroInvocation mi |
    mi.getMacroName() = "ARO_GC_EDGE" and mi.getFile() = f.getFile() and
    mi.getLocation().getStartLine() = f.getLocation().getStartLine())
}

/** a GC object: its first member is the AroObjectHeader (a VM table outside the heap is scanned as a root every
 * collection and needs no barrier: korb_vm's privconsts / korb_privconst) */
predicate gcStruct(Struct s) {
  s.getCanonicalMember(0).(Field).getType().getUnspecifiedType().getName() = "AroObjectHeader"
}

from Assignment a, FieldAccess fa
where
  fa = a.getLValue() and edgeField(fa.getTarget()) and gcStruct(fa.getTarget().getDeclaringType()) and
  not a.getRValue().isConstant() and
  not a.getFile().getAbsolutePath().matches("/usr/%")
select a, a.getFile().getBaseName() + ":" + a.getLocation().getStartLine() + " in " + a.getEnclosingFunction().getName() +
  "  ARO_GC_EDGE field '" + fa.getTarget().getName() + "' of " + fa.getTarget().getDeclaringType().getName() +
  " stored without a write barrier (ARO_STORE)"
