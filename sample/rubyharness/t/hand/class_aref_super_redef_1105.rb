# Array.[] / Hash.[] / Set.[] are ordinary singleton methods (2026-11-05): a prepended module's `super` and a subclass's
# `def self.[]` + `super` reach them, while redefining Hash.[] itself leaves nothing for `super` (NoMethodError, as CRuby)
# — koruby used to fall back to the builtin there.
module P
  def [](*a) = [:p, super]
end
Set.singleton_class.prepend(P)
p Set[1, 2]
class SubA < Array
  def self.[](*a) = [:sub, super]
end
p SubA[1], SubA[1][1].class
class SubH < Hash; end
p SubH[[[1, 2]]], SubH[1, 2].class
class Hash
  class << self
    alias_method :orig_aref, :[]
    def [](*a) = (super rescue $!.class)
  end
end
p Hash[1, 2]
p Hash.orig_aref(1, 2)
p Array.method(:[]).owner, Hash.respond_to?(:[])
p begin; Hash.orig_aref(1); rescue ArgumentError => e; e.message; end
