# `public :a` on an inherited method (CRuby's ZSUPER entry) follows later redefinitions, includes, prepends, removals
class A
  private def a = :a
end
class B < A
  public :a
end
p B.new.a
class A
  private def a = :a2
end
p B.new.a
module M
  def a = :m
end
A.prepend(M)
p B.new.a
M.send(:remove_method, :a)
p B.new.a

class C
  private def c = :c
end
class D < C
end
module R
  refine D do
    public :c
  end
end
using R
p D.new.c
module N
  def c = :n
end
C.include(N)
p D.new.c
class C
  def c = :c3
end
p D.new.c
C.send(:remove_method, :c)
p D.new.c
p B.public_instance_methods(false).include?(:a), B.private_instance_methods(false).include?(:a)
begin
  Module.new { refine(String, &Proc.new {}) }
rescue ArgumentError => e
  p e.message
end
c = Class.new { def foo = :ok; def bar = :ng; private :foo }
d = Class.new(c) { public :foo; alias bar foo }
p d.new.bar
