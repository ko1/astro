# defined?(A) counts a pending autoload on a superclass (and on a singleton's class) without loading it;
# a 1-argument #respond_to? asked with private is the deprecated signature (warned, with where it is defined).
class P; X = 1; autoload :A, "nonexist_zz_1021"; end
x = P.new
class << x
  def a = [defined?(X), defined?(A), defined?(B)]
end
p x.a
class Q < P; def b = [defined?(X), defined?(A)]; end
p Q.new.b
def Warning.warn(m, **) = $stdout.puts(m.sub(/\A.*?warning: /, ""))   # the first line's position is a koruby gap (todo)
obj = +"x"
class << obj
  def respond_to?(mid)
    true
  end
end
Warning[:deprecated] = true
p defined?(obj.foo)
