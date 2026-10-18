# try_convert from a builtin subclass, undump's form check first, Time.at keeps an offset,
# Time marshal of years outside 1900..1900+0xffff, Thread#fetch's KeyError, Symbol#=~ / #match
class S2 < String; end
class A2 < Array; end
class H2 < Hash; end
p S2.try_convert("a"), A2.try_convert([1]), H2.try_convert({}), S2.try_convert(1)
p (('"\\u{007F}".xxxxxx').undump rescue $!), (('"\\u{007F}".force_encoding("UTF-8")').undump rescue $!)
t1 = Time.new(2011, 11, 8, 0, 42, 25, 9 * 3600)
p Time.at(t1).to_s, Time.at(Marshal.load(Marshal.dump(t1))).to_s, Time.at(Time.new(2000, 1, 1, 0, 0, 0, "+05:00")).utc_offset
[Time.utc(1890, 1, 2, 3, 4, 5.5r), Time.utc(1, 2, 3), Time.utc(1899, 12, 31, 23, 59, 59)].each do |t|
  m = Marshal.dump(t); p m, Marshal.load(m)
end
t4 = Time.at(0, 123456789, :nsec).utc
p Marshal.dump(t4), Marshal.load(Marshal.dump(t4)).nsec
data = "\x04\bIu:\tTime\r\xEFF\x1C\x80\x00\x00\x00\x00\x06:\voffset"
p Marshal.load(data + "T").utc_offset, Marshal.load(data + "\"\x0ebadoffset").utc_offset
th = Thread.new { Thread.current[:a] = 1; sleep }
Thread.pass until th.stop?
begin; th.fetch(:qux); rescue KeyError => e; p e.message, e.key, e.receiver.equal?(th); end
th.kill.join
o = Object.new
def o.=~(x) = x + "bar"
p (:foo =~ o), (:foo =~ "foo" rescue $!), (:foo =~ /o/)
r = Class.new(Regexp) { def match(x, y, z) = x + y + z }.new('foo')
p :foo.match(r, "bar", "baz")
x = nil; :foo.match(r, "bar", "baz") { |y| x = y }; p x
