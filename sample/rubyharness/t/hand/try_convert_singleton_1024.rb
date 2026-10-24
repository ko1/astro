# Array / Integer / String / Hash.try_convert are real singleton methods: respond_to?, a subclass inherits them, and
# `def self.try_convert(*) = super` in a subclass reaches them (hashie; koruby answered them in the send fallback only)
p Hash.try_convert({a: 1}), Hash.respond_to?(:try_convert)
class H2 < Hash
  class << self
    def try_convert(*) = super
    def [](*) = super
  end
end
p H2.try_convert({b: 2}), H2[c: 3].class
class A2 < Array; def self.try_convert(*) = super; end
p A2.try_convert([1])
class S2 < String; def self.try_convert(*) = super; end
p S2.try_convert("s")
p Hash.method(:try_convert).owner, Array.method(:try_convert).owner
o = Object.new; def o.to_ary = [1]; def o.to_str = "s"; def o.to_int = 3; def o.to_hash = {a: 1}
p Array.try_convert(o), String.try_convert(o), Integer.try_convert(o), Hash.try_convert(o)
p Array.try_convert(1), String.try_convert(:s), Integer.try_convert(1.5), Hash.try_convert([])
b = Object.new; def b.to_ary = 1
begin; Array.try_convert(b); rescue => e; p [e.class, e.message]; end
n = Object.new; def n.to_str = nil
p String.try_convert(n)
p [Array, String, Integer, Hash].map { _1.method(:try_convert).arity }
p Hash.singleton_methods.include?(:try_convert)
class SubH < Hash; end
p SubH.try_convert({k: 1})
