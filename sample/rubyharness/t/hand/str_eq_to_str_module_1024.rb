# String#== asks any object answering #to_str — a Module included (ActiveSupport's DeprecatedConstantProxy forwards
# respond_to? and == to the String it stands for); koruby only asked plain objects.
class Prox < Module
  def initialize(t) = @t = t
  instance_methods.each { |m| undef_method m unless /^__|^object_id$/.match?(m) }
  def respond_to?(*a) = @t.respond_to?(*a)
  private def method_missing(...) = @t.__send__(...)
end
pr = Prox.new("foo bar")
p "foo bar" == pr, "foo bar".eql?(pr), pr == "foo bar"
o = Object.new
def o.respond_to?(m, *) = m == :to_str
def o.==(x) = x == "z"
p "z" == o
a = [1]; def a.respond_to?(m, *) = m == :to_str || super; def a.==(x) = true; p "q" == a, "q" == [1], "q" == :q, "q" == 1
p "q" != a, "foo bar" != pr
