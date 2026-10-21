/**
 * @name C-local korb_value array handed to a may-GC callee
 * @description The GC does not scan the C stack: a `korb_value a[N]` local holds bare copies, and a callee
 *              that allocates before it reads a[i] reads a stale value (2026-10-21 Psych::SyntaxError SEGV:
 *              yaml_bridge.c passed e[6] to korb_yaml_ev, which allocated the event array first).
 *              Build the values in slots and pass &slots[k] instead.
 * @kind problem
 * @problem.severity error
 * @id koruby/local-value-array
 */
import gc_reach

from LocalVariable v, FunctionCall call, VariableAccess a, ArrayType at
where at = v.getType() and isValueType(at.getBaseType()) and   /* not getUnspecifiedType: it resolves the typedef away */
  a.getTarget() = v and call.getAnArgument().getUnconverted().getAChild*() = a and mayGcFn(call.getTarget()) and
  /* these copy their argv into rooted cells before anything can collect */
  not call.getTarget().getName() = ["korb_yseq_call", "korb_symproc_yield"]
select call, call.getFile().getBaseName() + ":" + call.getLocation().getStartLine() + " in " + call.getEnclosingFunction().getName() +
  "  local korb_value array '" + v.getName() + "' handed to may-GC " + call.getTarget().getName() + " — not scanned by the GC"
