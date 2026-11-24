# op-assign（o.a += 1・o.a ||= 1・o[k] += 1・o[k] ||= 1）の private の検査は、受け手が字面の self の時だけ通る（o = self でも NoMethodError）。protected・method_missing は従来どおり（11/24）
class C
  def initialize
    @v = 1
    @h = {}
  end

  def t(&b)
    b.call
  rescue NoMethodError => e
    [e.class, e.message[0, 40]]
  end

  def t1 = t { o = self; o.foo += 1 }
  def t2 = t { self.foo += 1 }
  def t3 = t { o = self; o[0] ||= 5 }
  def t4 = t { self[0] ||= 5 }
  def t5 = t { o = self; o.foo ||= 1 }
  def t6 = t { o = self; o[1] = 0; o[1] += 1 }
  def t7 = t { self[1] = 0; self[1] += 1 }
  def t8 = t { o = self; o.foo &&= 3 }

  private

  def foo
    @v
  end

  def foo=(x)
    @v = x
  end

  def [](k)
    @h[k]
  end

  def []=(k, v)
    @h[k] = v
  end
end
c = C.new
p c.t1, c.t2, c.t3, c.t4, c.t5, c.t6, c.t7, c.t8
p(begin; c.foo += 1; rescue NoMethodError => e; e.class; end)
class P
  def initialize = (@h = {1 => 1}; @v = 1)
  def bump(o) = (o[1] += 1; o.v += 1; o[2] ||= 9; o.v ||= 0; [o.h, o.vv])
  def h = @h
  def vv = @v
  protected
  def [](k) = @h[k]
  def []=(k, v)
    @h[k] = v
  end
  def v = @v
  def v=(x)
    @v = x
  end
end
p P.new.bump(P.new)
p(begin; P.new[1] += 1; rescue NoMethodError => e; e.message[0, 30]; end)
class MM
  def method_missing(n, *a) = (n == :[] ? 1 : (n == :[]= ? a : super))
  def respond_to_missing?(*) = true
end
m = MM.new
p(m[0] += 1)
h = Hash.new(0); h[:a] += 1; p h
a = [1, 2]; a[0] += 5; a[5] ||= 3; p a
s = Struct.new(:x).new(1); s.x += 1; s.x ||= 9; p s.x
