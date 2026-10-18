# _load sees the payload in its encoding, ivars are read before a child marshal_dump changes them, _dump recursion is a RuntimeError
class C; def initialize(s) = @s = s; attr_reader :s; def _dump(l) = @s; def self._load(s) = new(s); end
s1 = "\xa4\xa4".force_encoding("euc-jp")
m = Marshal.dump(C.new(s1)); p m, Marshal.load(m).s.encoding
class B15968
  attr_accessor :bar, :baz
  def initialize; self.bar = Bar.new(self); end
  class Bar
    attr_accessor :foo
    def initialize(foo) = self.foo = foo
    def marshal_dump; self.foo.baz = :problem; {foo: self.foo}; end
    def marshal_load(d) = self.foo = d[:foo]
  end
end
o = B15968.new; o.baz = :x
p Marshal.dump(o), Marshal.load(Marshal.dump(o)).baz
t = Time.utc(0); t.instance_eval { @v = t }
p (Marshal.dump(t) rescue [$!.class, $!.message[0, 60]])
