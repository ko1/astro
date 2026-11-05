# A `using` in a string eval'd with a binding ends with that eval (2026-11-05): koruby switched to the binding's refinements
# only when it had some, so a `using` there stayed active in the caller — and since 11/04 the short invokes do not restore it,
# so it reached unrelated code (test/unit's summary `sum + n` returned "overridden" after test_refinement).
module IntegerPlusExt
  refine Integer do
    def +(other) = "overridden"
  end
end
module Sandbox
  BINDING = binding
end
def eval_using(mod, s) = eval("using #{mod}; #{s}", Sandbox::BINDING)
def plain_sum(a) = a.inject(0) { |sum, n| sum + n }
p eval_using(IntegerPlusExt, "1 + 2")
p 1 + 2, plain_sum([1, 2])
p eval("1 + 2", Sandbox::BINDING)
p eval("using IntegerPlusExt; 1 + 2", binding)
# not yet: CRuby keeps that `using` for the rest of this top level too (docs/todo.md)
