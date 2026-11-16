require 'date'

# Date#strftime / DateTime#strftime: the directives koruby runs in C and the ones it leaves to the Ruby port
dates = [
  Date.new(2026, 11, 15), Date.new(1, 1, 1), Date.new(999, 12, 31), Date.new(10000, 2, 29), Date.new(-1, 3, 4),
  Date.new(0, 1, 1), Date.new(1582, 10, 4), Date.new(1582, 10, 15), Date.new(2024, 2, 29).freeze,
  DateTime.new(2026, 11, 15, 3, 4, 5), DateTime.new(2026, 1, 2, 0, 0, 0, "+09:00"), DateTime.new(1999, 12, 31, 23, 59, 59, "-03:30"),
  DateTime.new(2026, 7, 8, 12, 0, 0, "+05:45"), DateTime.new(2026, 7, 8, 13, 30, 15, Rational(-1, 86400)),
  DateTime.new(2026, 7, 8, 11, 59, 59, Rational(3723, 86400)), DateTime.new(2001, 2, 3, 4, 5, 6.789, "+00:00"),
  DateTime.new(-4712, 1, 1, 0, 0, 0), DateTime.new(2026, 11, 15, 3, 4, 5).freeze,
]
fmts = [
  "%Y-%m-%d", "T%H:%M:%S%:z", "%Y-%m-%dT%H:%M:%S%:z", "%a, %-d %b %Y %T %z", "%a, %d %b %Y %T GMT", "%a %b %e %H:%M:%S %Y",
  "%A %B %C %c %D %d %e %F %H %I %k %l %M %m %n %P %p %R %r %S %T %t %w %X %x %Y %y %z %:z %::z %%",
  "%:::z %::::z %:", "%", "%%%", "plain", "%j %U %W %u %V %G %g %s %Q %L %N %Z %+ %v %h",
  "%10Y|%-m|%_d|%^a|%#b|%05H|%3N|%010z|%-z|%_z|%^B|%#p|%#Z|%Ec|%Od|%E!|%O!|%!|%5%|%5n|",
  "%B %d, %Y %H:%M", "%b %d", "%e %B %Y", "%Y%m%d%H%M%S", "%H:%M:%S.%L", "é%Yé", "%Yあ%m",
  "a" * 1100, "%Y" * 300, "%c" * 50, "%F %T " * 60,
]
dates.each do |d|
  fmts.each do |f|
    r = begin
      s = d.strftime(f)
      [s, s.encoding, s.frozen?]
    rescue => e
      [e.class, e.message[0, 60]]
    end
    p [d.class, d.jd, f[0, 40], r]
  end
  p [d.to_s, d.iso8601, d.xmlschema, d.rfc3339, d.rfc2822, d.httpdate, d.asctime, d.ctime, d.jisx0301, d.inspect]
  p [d.to_s.encoding, d.iso8601.encoding, d.strftime.encoding, d.strftime("%F".encode("US-ASCII")).encoding, d.strftime("%F".b).encoding]
  p [d.iso8601(3), d.rfc3339(9), d.jisx0301(2)] if d.is_a?(DateTime)
end

# the result is a fresh String each time
d = DateTime.new(2026, 11, 15, 3, 4, 5)
a = d.strftime("%F"); b = d.strftime("%F")
a << "x"
p [a, b, a.equal?(b)]
f = "%Y-%m".dup
s = d.strftime(f); f << "-%d"
p [s, d.strftime(f), f]

# a subclass, and overridden accessors (CRuby's C strftime reads the fields, not the methods)
class MyDT < DateTime
  def year = 1234
  def mon = 5
  def mday = 6
  def wday = 0
  def hour = 7
end
m = MyDT.new(2026, 11, 15, 3, 4, 5)
p [m.strftime("%Y-%m-%d %a %H"), m.iso8601, m.to_s]

# format conversions and errors
o = Object.new
def o.to_str = "%Y/%m"
p d.strftime(o)
[nil, 1, :sym].each { |x| p((d.strftime(x) rescue [$!.class, $!.message])) }
p((d.strftime("%Y".encode("UTF-16LE")) rescue [$!.class, $!.message]))
p d.strftime("%Y\0%m\0\0%d")
p d.strftime("")
p Date.new(2026, 11, 15).strftime("%H:%M:%S %z %:z")
p (Date.new(2026, 11, 15) + Rational(1, 2)).strftime("%F %T")
p Date.new(123456789, 1, 1).strftime("%Y %C %y %F %c")
p Date.new(-123456789, 1, 1).strftime("%Y %C %y %F")
p DateTime.now.strftime("%F").size
