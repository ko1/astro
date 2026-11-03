# Receiverless calls from every kind of self (2026-11-03: korb_call_cached keys on self's klass word, or the class
# itself for a class self, as korb_send_cached; main is a plain object whose word is its singleton). vs ruby.
def top(a = 1) = [:top, a]
def topkw(a, k: 2) = [a, k]
def self.msing = :msing
p top, top(5), topkw(1), topkw(1, k: 3), msing
class C
  def initialize = @v = 1
  def go = [top, topkw(1, k: 4), helper, (bo rescue $!.class), itself.class, frozen?]
  def helper = :helper
  private def bo = :private_ok
  def self.cgo = [top, chelp, topkw(2), name]
  def self.chelp = :chelp
end
p C.new.go, C.cgo
class String; def sgo = [top, size, shelp, topkw(3, k: 5)]; def shelp = :shelp; end
class SS < String; def shelp = :ss_shelp; end
p "ab".sgo, SS.new("abc").sgo, (+"x").tap { def _1.shelp = :sing }.sgo
class Integer; def igo = [top, succ, topkw(self)]; end
p 3.igo, (2**70).igo.size
module M; def self.mgo = [top, mh]; def self.mh = :mh; end
p M.mgo
class B < BasicObject; def go = (top rescue ::Kernel.p($!.class)); def method_missing(m, *) = [:mm, m]; end
p B.new.go
class Object; def objdef = :objdef; end
p [C.new, "s", 1, C, M].map { _1.instance_eval { objdef } }
class D; def go = top; undef_method :top rescue p $!.class; end
p (D.new.go rescue $!.class)
o = Object.new; def o.go = [top, x2]; def o.x2 = :x2
p o.go, o.go
class C; def helper = :helper2; end
p C.new.go[2]
def top(a = 1) = [:top2, a]
p C.new.go[0], C.cgo[0], "q".sgo[0], 1.igo[0], top
module R; refine(C) { def helper = :refined }; end
using R
class C; def go2 = helper; end
p C.new.go2, C.new.go[2]
