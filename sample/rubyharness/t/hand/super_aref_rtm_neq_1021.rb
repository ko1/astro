# Kernel#Array asks a user respond_to_missing?; super from a user `def self.[]` reaches the builtin Array/Hash/Set.[];
# BasicObject#!= sends == without the caller's refinements.
o = Object.new
def o.respond_to_missing?(m, p = false) = m == :to_ary || super
def o.method_missing(m, *a) = m == :to_ary ? [1, 2] : super
p Array(o)
class Hd < Hash; def self.[](*a) = super(*a); end
p((Hd[a: 1] rescue [$!.class, $!.message]))
class Ad < Array; def self.[](*a) = super(*a); end
p((Ad[1, 2] rescue [$!.class, $!.message]))
class Hd < Hash; def self.[](*a) = super(*a).tap { _1[:extra] = 1 }; end
h = Hd[a: 1]; p h, h.class
class Ad < Array; def self.[](*a) = super(*a.map { _1 * 2 }); end
x = Ad[1, 2]; p x, x.class
class Sd < Set; def self.[](*a) = super(*a, :z); end
s = Sd[1]; p s.to_a, s.class
class Ad2 < Array; def self.[](*a) = a.size > 2 ? super : Ad2[*a, 0]; end
p Ad2[1]
module R; refine(Object) { def ==(o) = :refined }; end
module R2; refine(Object) { def !=(o) = :neq_refined }; end
using R
a = Object.new; b = Object.new
p a == b, a != b, a.!=(b)
using R2
p a != b
o = Object.new; def o.respond_to_missing?(m, p = false) = false; p Array(o).size
