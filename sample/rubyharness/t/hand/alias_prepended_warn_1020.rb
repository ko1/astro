# aliasing a method of a module prepended to the class warns (deprecated, Ruby 4.1); Module.nesting reached
# reflectively answers []; a non-module Etc makes require "etc" name its class
Warning[:deprecated] = true
module M
  def foo = :foo
end
class C
  prepend M
  alias bar foo
  alias_method :baz, :foo
  def own = 1
  alias own2 own
end
module N; def q = 1; end
module M; prepend N; end
class D; prepend M; alias q2 q; end
p C.new.bar, C.new.baz
p Module.method(:nesting).call, Fiber.new(&Module.method(:nesting)).resume
Etc = (class C🗿; self; end).new
begin; require "etc"; rescue TypeError => e; p e.message; end
