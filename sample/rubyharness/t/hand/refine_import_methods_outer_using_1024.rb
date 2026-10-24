# Refinement#import_methods: the imported bodies run in the refine block's scope, which includes a `using` active
# where `refine` was called (CRuby takes the caller's cref) — koruby kept only the refinement's own set
# (action_policy's ModuleNamespace: `using StringConstantize` in an `unless`, then `refine(Module) { import_methods Ext }`)
module SC; refine(String) { def sc = "SC(#{self})" }; end
module MN
  unless "".respond_to?(:sc)
    using SC
  end
  module Ext
    def ns = name.sc
    def own = ns2
  end
  refine(Module) do
    import_methods Ext
    def ns2 = "ns2"
  end
end
using MN
p Comparable.ns, Comparable.own
p MN.refinements.map { |r| r.instance_variables }, MN.instance_variables, SC.instance_variables
module Plain; def pl = "x".upcase; end
module MP; refine(Integer) { import_methods Plain }; end
using MP
p 1.pl
