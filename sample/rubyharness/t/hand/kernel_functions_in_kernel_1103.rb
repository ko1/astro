# Kernel's functions are found only through Kernel's own table (2026-11-03: the VM's global function table was also
# consulted after a miss, so a BasicObject saw them and a remove_method on Kernel did not take). vs ruby.
class B < BasicObject; def t = defined?(puts); def u = (format("x") rescue ::Kernel.p(:no_format)); def method_missing(m, *) = [:mm, m]; end
p B.new.t, B.new.u
p defined?(puts), defined?(no_such_fn), respond_to?(:puts, true), respond_to?(:puts), Object.private_method_defined?(:format)
p Kernel.private_instance_methods(false).include?(:puts), Kernel.respond_to?(:puts), Kernel.method(:format).owner.inspect.sub(/0x\h+/, "")
p method(:p).owner, Kernel.instance_method(:rand).owner, [1].map { format("%02d", _1) }
module Kernel; remove_method :rand; end
p((Object.new.rand(5) rescue $!.class), (rand(5) rescue $!.class), (Kernel.rand(1) rescue $!.class))
module Kernel; remove_method :format; end
p((Object.new.send(:format, "%d", 1) rescue $!.class), Object.private_method_defined?(:format), defined?(format))
p respond_to?(:format, true), Kernel.private_instance_methods(false).include?(:format), (format("y") rescue $!.class)
module Kernel; def format(*) = :mine; end
p format("z"), Object.new.send(:format), (sprintf("%d", 3) rescue $!.class)
class C; def go = [puts.class, (Integer("4") rescue $!.class), loop { break 5 }]; end
p C.new.go
