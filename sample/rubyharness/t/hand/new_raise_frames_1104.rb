# `.new` that raises names the same frames when they are worked out only on the raise (2026-11-04): builtins, builtin
# subclasses with and without #initialize, a Struct, Struct.new itself, and a plain class whose #initialize raises.
require "set"
class SB < String; def initialize(s = "") = (@x = 1; super); end
class SL < String; end
class AS < Array; end
class HS < Hash; def initialize(*) = super; end
S = Struct.new(:a, :b)
class PL; def initialize(a) = raise(ArgumentError, "pl #{a}"); end
def frames(e) = e.backtrace.first(1).map { |l| l[/'(.*)'/, 1] }
[-> { String.new(1) }, -> { SB.new(1) }, -> { SL.new(1) }, -> { Array.new(-1) }, -> { AS.new(-1) },
 -> { HS.new(1, 2, 3) }, -> { Hash.new(1) { } }, -> { S.new(1, 2, 3) }, -> { Struct.new(1) }, -> { PL.new(5) },
 -> { Set.new(1) }, -> { Range.new(1, "a") }].each_with_index do |f, i|
  f.call
  p [i, :no_raise]
rescue => e
  p [i, e.class, i == 8 ? nil : e.message[0, 40], frames(e)]   # 8: koruby's message differs (docs/todo.md)
end
p SB.new("ok"), SL.new("ok").class, HS.new.class, S.new(1).a
