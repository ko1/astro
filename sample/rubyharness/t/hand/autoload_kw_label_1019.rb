# autoload in an included module counts for const_defined?; a block's keyword error is raised in the block's
# frame; a block written in an eval is labelled after where the eval runs
a = Module.new { autoload :X, "/nonexistent/al_foo.rb" }
b = Module.new { include a }
p a.autoload?(:X), b.autoload?(:X), b.autoload?(:X, false), b.const_defined?(:X), b.const_defined?(:X, false)
class Sup1019; autoload :Z, "/nonexistent/al_z.rb"; end
class Sub1019 < Sup1019; end
p Sub1019.autoload?(:Z), Sub1019.autoload?(:Z, false), Sub1019.const_defined?(:Z)
def m(a:) = a
e = (m(b: 1) rescue $!); p e.message, e.backtrace.first(2).map { |l| l.sub(/\A.*?:/, "") }
bl = proc { |a:| a }
e = (bl.call(a: 0, b: 1) rescue $!); p e.message, e.backtrace.first(2).map { |l| l.sub(/\A.*?:/, "") }
e = (bl.call rescue $!); p e.message, e.backtrace.first(2).map { |l| l.sub(/\A.*?:/, "") }
b2 = eval("proc {|a:| a}", nil, "xyzzy", 7)
e = (b2.call(a: 0, b: 1) rescue $!); p e.backtrace_locations[0].path, e.backtrace.first
b3 = eval("proc { raise \"x\" }", nil, "xyzzy", 7); p((b3.call rescue $!.backtrace.first))
def m2 = eval("proc { raise \"y\" }"); p((m2.call rescue $!.backtrace.first.sub(/\A.*?:\d+:/, "")))
class K1019; def k = eval("proc { raise \"w\" }"); end
p((K1019.new.k.call rescue $!.backtrace.first.sub(/\A.*?:\d+:/, "")))
p((eval("[1].each { [2].each { raise \"z\" } }") rescue $!.backtrace.first(3).map { |l| l.sub(/\A.*?:\d+:/, "") }))
