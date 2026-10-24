# Hash#merge on a subclass instance answers that subclass WITH the receiver's ivars (CRuby's rb_hash_dup copies them):
# shrine's rack_file merges a hash-like param whose #[] reads an ivar
class HK < Hash
  def initialize(h) = (@x = h; super())
  attr_reader :x
end
a = HK.new(5); a[:k] = 1
m = a.merge(z: 2)
p m.class, m.x, m, a.dup.x, a.clone.x, a.select { true }.class, a.reject { false }.class, a.to_h.class, a.transform_values(&:itself).class
p a.merge(z: 2).instance_variables, a.dup.instance_variables
