/**
 * @name korb_value parameter used after a may-GC call
 * @description The gap parked_param_after_gc leaves: a parameter the function never
 *              roots, read after a call that can collect (2026-10-21 korb_open_args_hash:
 *              the options Hash `h` walked again after an encoding's #to_s, SEGV).
 *              value_param.ql tried this with its own reach and never finished; the
 *              shared Stale<seed> walks from the function's entry.
 * @kind problem
 * @problem.severity error
 * @id koruby/param-after-gc
 */
import gc_reach

predicate seed(SsaDefinition def, StackVariable v, ControlFlowNode start) {
  v instanceof Parameter and isValueType(v.getType()) and
  def.definedByParameter(v) and start = v.(Parameter).getFunction().getEntryPoint()
}

from SsaDefinition def, StackVariable v, VariableAccess use
where Stale<seed/3>::stale(def, v, use)
select use, use.getFile().getBaseName() + ":" + use.getLocation().getStartLine() + " in " + use.getEnclosingFunction().getName() +
  "  korb_value parameter '" + v.getName() + "' used after a may-GC call without being re-read"
