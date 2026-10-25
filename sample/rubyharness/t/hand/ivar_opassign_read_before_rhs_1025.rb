# `@x op= rhs` reads @x BEFORE rhs runs, even when rhs reassigns it (rdoc Formatter: @res += attributes(text))
class C
  def f = (@r = +"x"; @r)
  def go; @r = +""; @r += f; @r; end
  def go2; @r = 1; @r += (@r = 10); @r; end
end
p C.new.go, C.new.go2
$g = 1; $g += ($g = 10); p $g
x = 1; x += (x = 10); p x
class D; @@c = 1; def self.t = (@@c += (@@c = 10)); end; p D.t
a = [1]; a[0] += (a[0] = 10); p a
o = Struct.new(:v).new(1); o.v += (o.v = 10); p o.v
X = Struct.new(:v).new(1); X.v ||= 2; p X.v
h = {}; h[:k] ||= (h[:k] = 5; 6); p h
@i = nil; @i ||= (@i = 3; 4); p @i
@j = 1; @j &&= (@j = 3; 4); p @j
class E; @@c = 1; def self.t = (@@c += (@@c = 10)); end; p E.t
class F; def initialize = (@n = 0); def t = (k = 2; @n += 1; @n -= k; @n += @n; @n); end; p F.new.t
