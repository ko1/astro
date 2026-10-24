# Data has no #to_a (Array(data) is [data]: ruby-git merges a Git::BranchInfo through Array(branch)), and neither Struct
# nor Data lists the #instance_variables koruby keeps its members behind
D = Data.define(:a, :b)
d = D.new(a: 1, b: 2)
p d.respond_to?(:to_a), d.respond_to?(:to_ary), d.respond_to?(:deconstruct)
p Array(d).size, [*d].size, [d].flatten.size
S = Struct.new(:a, :b)
s = S.new(1, 2)
p s.respond_to?(:to_a), Array(s), [*s]
p (D.instance_methods(false) + D.superclass.instance_methods(false)).sort
