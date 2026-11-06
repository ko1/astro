class A; end
class B < A; end
class C < B; end
class X; end
module M; end
module N; end

def cs(o)
  case o
  when C then :c
  when B then :b
  when M then :m
  when A then :a
  else :other
  end
end

def isa(o, k) = o.is_a?(k)
def kof(o, k) = o.kind_of?(k)

objs = [A.new, B.new, C.new, X.new, 1, "s", nil, :sym]
3.times do
  p objs.map { |o| cs(o) }
  p objs.map { |o| [isa(o, A), isa(o, B), isa(o, C), isa(o, X), isa(o, M), kof(o, Comparable)] }
end

# a module included after the answers were taken
x = X.new
p [cs(x), isa(x, M), isa(x, N)]
X.include M
p [cs(x), isa(x, M), isa(x, N)]
X.include N
p [cs(x), isa(x, M), isa(x, N)]

# a singleton / extend
s = A.new
p [cs(s), isa(s, M)]
s.extend M
p [cs(s), isa(s, M)]

# alternating targets at one is_a? site
r = []
6.times { |i| r << isa(C.new, [A, X, B, C, Object, BasicObject][i]) }
p r

# a class whose === is redefined
class D < A; end
p cs(D.new)
class << A
  def ===(o) = o == :special
end
p [cs(:special), cs(B.new), cs(D.new)]
class << A
  remove_method :===
end
p [cs(:special), cs(B.new), cs(D.new)]

# classes created and dropped across GCs
r = []
200.times do |i|
  k = Class.new(i.even? ? B : X)
  o = k.new
  r << [cs(o), isa(o, A), isa(o, k)]
  GC.start if i % 50 == 0
end
p r.tally

# is_a? with non-class arguments
[nil, 1, "A"].each do |a|
  begin
    A.new.is_a?(a)
  rescue TypeError => e
    p [:te, e.message]
  end
end
