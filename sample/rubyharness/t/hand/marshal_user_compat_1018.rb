# Marshal: a String / Array subclass or a Struct with its own #marshal_dump / #_dump is dumped by that (CRuby's w_object).
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, 'XX')}"; end
class Bug7627 < Struct.new(:bar); attr_accessor :foo; def marshal_dump = 'dump'; def marshal_load(*); end; end
t(:struct_mdump) { o = Bug7627.new; o.foo = 'x'; l = Marshal.load(Marshal.dump(o)); [l == o, l.foo, Marshal.dump(o)] }
class SDump < String; def _dump(lv) = "D" + self; def self._load(s) = new(s[1..]); end
t(:str_udump) { [Marshal.dump(SDump.new("ab")), Marshal.load(Marshal.dump(SDump.new("ab"))).class] }
class AM < Array; def marshal_dump = [:m] + to_a; def marshal_load(a) = replace(a[1..]); end
t(:ary_mdump) { m = Marshal.dump(AM[1, 2]); [m, Marshal.load(m), Marshal.load(m).class] }
t(:plain) { [Marshal.dump("a"), Marshal.dump([1]), Marshal.dump({a: 1}), Marshal.dump(1..2), Marshal.dump(Struct.new(:a).tap { |k| Object.const_set(:SK1, k) }.new(1))] }
