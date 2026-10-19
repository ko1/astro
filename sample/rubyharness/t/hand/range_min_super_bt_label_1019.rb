# Range#min/max/minmax with a block go to super; raise sends a reopened Exception#backtrace;
# a backtrace label names the owner only when its name is permanent
p (1..5).max { |a, b| b <=> a }, (1..5).min { |a, b| b <=> a }, (1..5).minmax { |a, b| b <=> a }, (1..5).max(2) { |a, b| a <=> b }, (1..5).min(2) { |a, b| b <=> a }
p((1...5).max, (1..).min, ((..5).max rescue $!.class), ((1..).max { } rescue $!.message), ((..1).min { } rescue $!.message))

foo = Class.new
foo::Bar = Class.new
def (foo::Bar).baz = raise("x")
def foo.bar = raise("y")
class Perm; class Inner; def self.q = raise("z"); def r = raise("w"); end; end
m = Module.new; m.set_temporary_name("fake_name")
m.module_eval { def self.t = raise("v") }
[-> { foo::Bar.baz }, -> { foo.bar }, -> { Perm::Inner.q }, -> { Perm::Inner.new.r }, -> { m.t }].each do |f|
  begin; f.call; rescue => e; p e.backtrace_locations[0].label; end
end

pr = proc { |s| "abc" =~ /(b)/; eval("proc { $~ }", s).call }
p pr.call(binding)&.to_a

$exc = nil
class Exception
  alias __orig_bt_1019 backtrace
  undef backtrace
  def backtrace = ($exc = self; __orig_bt_1019)
end
begin; raise "hello"; rescue => e; p e.equal?($exc); end
class Exception; undef backtrace; def backtrace = raise(ArgumentError, "in bt"); end
begin; raise RuntimeError, "again"; rescue Exception => e; p [e.class, e.message]; end
class Exception; undef backtrace; alias backtrace __orig_bt_1019; end
module Enumerable; undef min; end
begin; (1..2).min {}; rescue NoMethodError => e; p e.message; end
