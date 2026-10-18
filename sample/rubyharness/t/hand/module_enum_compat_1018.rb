# Module: private_constant with no argument (-w), module_function with no argument inside a method, a frozen
# module's private_class_method, A::B const_get not reaching Object for an inner segment, deprecated constants read
# lexically and through a subclass, const_set with a UTF-16 name.  Enumerator: a Bignum size, Product with an empty
# factor, Chain without external iteration, with_index past a Fixnum.  Thread: the subclass named in the message.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, 'XX')}"; end
def Warning.warn(msg, category: nil) = puts("warn: #{category.inspect} #{msg.sub(/\A.*?warning: /, '').gsub(/0x\h+/, 'XX')}")
$-w = true
class PCX; private_constant; end
$-w = false
t(:mf_in_method) { Module.new { def self.foo = module_function; foo }; :ok }
m = Module.new.freeze
t(:frozen_pcm) { m.private_class_method :baz }
module Outer; class Inner; end; end
t(:inner_seg) { Object.const_get("Outer::String") }
t(:first_seg) { [Outer.const_get("String"), Object.const_get("Outer::Inner")] }
c = Class.new; c.const_set(:FOO, "foo"); c.deprecate_constant(:FOO)
Warning[:deprecated] = true
t(:dep_eval) { c.class_eval("FOO") }
t(:dep_sub) { Class.new(c)::FOO }
Warning[:deprecated] = false
t(:utf16_name) { begin; Class.new.const_set("X\u{3042}".encode("utf-16le"), 1); rescue NameError => e; e.class; end }
t(:big_size) { Enumerator.new(1 << 70) {}.size }
t(:product0) { [Enumerator::Product.new([], 1..).size, Enumerator::Product.new([1], 1..).size] }
t(:chain_ext) { ([1].to_enum + [2].to_enum).methods & %i[feed next next_values peek peek_values] }
t(:wi_big) { [1, 2].each.with_index(1 << 62).to_a }
t(:thread_sub) { k = Class.new(Thread) { def initialize; end }; Object.const_set(:ThrSub, k); ThrSub.new {} }
