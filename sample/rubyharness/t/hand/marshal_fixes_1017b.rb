# Marshal.load type checks (Struct shape, _load / marshal_load, Rational/Complex arity), 1.8 regexp escapes, limit, IO argument (2026-10-17)
p Marshal.load("\004\b/\fa\\u3042\000"), Marshal.load("\004\b/\b\\\\u\000"), Marshal.load("\004\b/\a\\u\000"), Marshal.load(Marshal.dump(/a\u3042/)), Marshal.load(Marshal.dump(/a\\d/)), Marshal.load("\004\b/\a\\d\000")
p((Marshal.load("\x04\bI/\x06u\x00\a:\x06EF:\t@fooi/") rescue $!.class))
p((Marshal.dump("あ", 1) rescue $!), (Marshal.dump([[[]]], 2) rescue $!), Marshal.load(Marshal.dump([[[]]], 3)))
p((Marshal.dump("foo", Object.new) rescue $!), (Marshal.load(Object.new) rescue $!), (Marshal.load(nil) rescue $!))
p((Marshal.dump("x", -1)).size, (Marshal.dump([1, [2]], 1) rescue $!))
module TM; end
TM.const_set :S1, Struct.new(:a); d = Marshal.dump(TM::S1.new(1)); TM.send(:remove_const, :S1); TM.const_set :S1, Class.new
p((Marshal.load(d) rescue $!))
TM.send(:remove_const, :S1); TM.const_set :S1, Struct.new(:a, :b); p((Marshal.load(d) rescue $!))
TM.send(:remove_const, :S1); TM.const_set :S1, Struct.new(:z); p((Marshal.load(d) rescue $!))
p((Marshal.load("\x04\bS:\nRange\b:\x06a0:\x06b0:\x06c0") rescue $!))
class TU < Time; class << self; undef _load; end; end; p((Marshal.load(Marshal.dump(TU.now)) rescue $!))
p((Marshal.load("\x04\bU:\rRational[\x06i\x00") rescue $!), (Marshal.load("\x04\bU:\fComplex[\x05") rescue $!), Marshal.load("\x04\bU:\rRational[\ai\x06i\a"))
module TM; class TC; end; module TMo; end; end
D = Data.define(:x); p Marshal.load(Marshal.dump(D.new(x: 3)))
