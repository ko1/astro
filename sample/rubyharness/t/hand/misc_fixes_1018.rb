# 0 ** -big, Integer#[] empty range, fnmatch NUL, const_set FrozenError receiver, trace_var reentrancy, Set subclass add (2026-10-18)
def t = (yield rescue $!)
p t { 0 ** -(1<<66) }, t { 0 ** Rational(-2,3) }, 0 ** (1<<66), 0 ** 0, t { 0 ** -1 }, 0 ** 0.5
obj = Object.new.freeze
e = (def obj.foo; end rescue $!); p e.message.sub(/0x\h+/, ""), e.receiver.equal?(obj), e.receiver.equal?(obj.singleton_class)
e = (obj.singleton_class.const_set(:A, 2) rescue $!); p e.message.gsub(/0x\h+/, ""), e.receiver.equal?(obj.singleton_class)
$x = 1
trace_var :$x, proc { $x *= 2 }
$x = 5
p $x
untrace_var :$x
$y = 0; trace_var :$x, proc { $y = $x }; $x = 7; p $y
untrace_var :$x
trace_var(:$x, proc { raise "boom" }); p((begin; $x = 1; rescue => e; e; end)); untrace_var :$x
c = Class.new(Set) { def add(o); super; super(o + 1); end }
p c.new([1]).to_a, Set.new([3, 1]).to_a, c.new([1]) { |x| x * 10 }.to_a
p (-16)[-66...-66], (-16)[-66..-66], 5[-3...-3], 5[0...0], 5[0...1], 5[1..0], (File.fnmatch("a\0z", "a") rescue $!), (File.fnmatch("a", "a\0") rescue $!)
