# a def in `class << obj` reads / writes @@x of the class lexically around it (CRuby skips the singleton cref): the top level raises,
# `class B; class << A; def m = @@b` is B's @@b, not a CV module obj extended
def t(tag) = (puts "#{tag}: #{(yield).inspect}" rescue puts("#{tag}: #{$!.class}: #{$!.message[0, 60]}"))
# 1. class << obj @@x
module CVM; @@cv = :mod; end
h = Object.new; h.extend(CVM)
class << h; def s = @@cv; end
t(:cvar_sclass) { h.s }
class KzB; @@b = :b; end
class KzA; end
class KzB; class << KzA; def sb = @@b; end; end
t(:cvar_sclass_outer) { KzA.sb }
class KzB2; @@b = 1; end
O2 = Object.new
class KzB2; class << O2; def r = @@b; def w(v) = (@@b = v); def d = defined?(@@b); def blk = [1].map { @@b }; end; end
t(:r) { O2.r }; t(:w) { O2.w(5); KzB2.class_variable_get(:@@b) }; t(:d) { O2.d }; t(:blk) { O2.blk }
class KzC2; @@z = :c; class << self; def zz = @@z; end; end
t(:self_sclass) { KzC2.zz }
module KzM2; @@m = :m; class << Object.new; def mm = @@m; end; end
x = Object.new
class << x; def top = defined?(@@nope); end
t(:top_defined) { x.top }
