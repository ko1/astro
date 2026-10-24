# bit ops past the fixnum path, run-once nodes (alias / undef / $@ / big literals), String#freeze redefined, x::C = v, @@v in a block, return in blocks, aref
def t
  yield
rescue Exception => e
  p [e.class, e.message]
end
p [6 & 3, 6 | 3, 6 ^ 3, -9 >> 1, 1 >> 70, -1 >> 70, 1 >> -2, 2**70 & 2**69, 2**70 | 1, (2**70) ^ 3, (2**70) >> 60]
p [true & false, true | false, nil ^ true, [1, 2] & [2], [1] | [3]]
t { 1 & nil }
t { 1 | "x" }
t { 1.5 & 1 }
t { Object.new >> 1 }
class Integer; alias __o_and &; def &(o) = :redef; end
p 1 & 1
class Integer; alias & __o_and; end
p 1 & 1
class K
  def a = 1
  alias b a
  undef a
  m = :b
end
p K.new.b, K.new.respond_to?(:a)
class K2; def x = 1; def y = 2; undef x, y; end
p K2.instance_methods(false)
begin; raise "e"; rescue; p $@.class; $@ = ["x:1"]; p $!.backtrace; end
t { $@ = ["y"] }
t { $stdin2 = 1; eval("$0 = 1") }
p 123456789012345678901234567890, 2.times.map { 99999999999999999999999 }.uniq, 123456789012345678901r / 7
p "lit".freeze.frozen?
class String; alias __fr freeze; def freeze = (:redef_freeze); end
p "lit".freeze
class String; alias freeze __fr; end
p "lit".freeze.frozen?
module NS; end
NS::C1 = 5
p NS::C1
t { x = 3; x::C = 1 }
class CV
  @@v = 0
  def self.bump = [1].each { @@v += 1 }
  def self.v = @@v
end
CV.bump; p CV.v
def ret_in_class
  [1].each { return :from_block }
  :no
end
p ret_in_class
l = -> { return :lam }
p l.call
a = [1, 2, 3]; h = {k: 1}
p [a[0], a[-1], a[5], h[:k], h[:z], a[1, 2]]
