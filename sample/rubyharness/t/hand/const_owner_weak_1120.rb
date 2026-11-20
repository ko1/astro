# Constants owned by a class live with the class: they survive GC while the owner is reachable, and a removed
# class's rows are reused without leaking into the next definition.
module Outer
  Inner = Class.new { def hi = :hi }
  LIST = ["a", "b"].map(&:upcase).freeze
  class Deep; VAL = Object.new; def self.val = VAL; end
  PRIV = [1, 2, 3]
  private_constant :PRIV
  def self.priv = PRIV
  OLD = 1
  deprecate_constant :OLD
end
keep = Outer::Deep.val
5.times { GC.start; Array.new(20_000) { "x" * 16 } }
p Outer::Inner.new.hi, Outer::LIST, Outer::Deep.val.equal?(keep), Outer.priv, Outer.constants.sort
begin; Outer::PRIV; rescue NameError => e; p e.class; end
$stderr = $stdout
p Outer::OLD
$stderr = STDERR

# anonymous owners
m = Module.new
m.const_set(:K, "kept".dup)
m.const_set(:C, Class.new { X = 1 rescue nil; def z = 9 })
3.times { GC.start }
p m.const_get(:K), m::C.new.z, m.constants.sort

# reload: remove the constant, define again, many times (rows of the dead class are tombstoned and reused)
seen = []
300.times do |i|
  Object.send(:remove_const, :ReloadK) if Object.const_defined?(:ReloadK)
  eval "class ReloadK; N = #{i}; TAG = 'v#{i}'.freeze; class In; M = #{i} * 2; end; def self.n = N; end"
  seen << [ReloadK.n, ReloadK::TAG, ReloadK::In::M] if i % 60 == 0
  GC.start if i % 50 == 0
end
p seen, ReloadK.n, ReloadK.constants.sort, defined?(ReloadK::Gone)
other = Module.new; other.const_set(:N, :other)
p other::N, ReloadK::N, Object.const_defined?(:N)
# a dying class with a constant naming itself / its sibling
200.times { k = Class.new; k.const_set(:SELF, k); k.const_set(:SIB, Class.new) }
GC.start
p :done
