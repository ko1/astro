# define_method takes the default visibility of the scope that said private / protected: a Class.new block run
# inside a method, a block written in it, but not a method called from the class body (parslet's rule)
def t
  c = Class.new do
    public
    define_method(:foo) { :foo }
    protected
    define_method(:bar) { :bar }
    private
    define_method(:baz) { :baz }
  end
  p c.public_method_defined?(:foo), c.public_method_defined?(:bar), c.public_method_defined?(:baz)
end
t
class Parslet1019
  def self.rule(name, &b) = define_method(name, &b)
  private
  rule(:r1) { 1 }
  define_method(:r2) { 2 }
end
p Parslet1019.public_method_defined?(:r1), Parslet1019.private_method_defined?(:r2)
def t2
  Class.new { private; [1].each { define_method(:inblk) { 3 } } }
end
p t2.private_method_defined?(:inblk)
def t3
  m = Module.new do module_function; define_method(:foo) { :foo }; end
  p m.respond_to?(:foo), m.private_method_defined?(:foo), m.public_method_defined?(:foo)
end
t3
