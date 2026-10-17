# Time: test/ruby/test_time{,_tz}.rb differences (2026-10-17)
ENV["TZ"]="America/Los_Angeles"
p Time.new(2007,11,4,1,30,0,:dst).to_s, Time.new(2007,11,4,1,30,0,:std).to_s, Time.new(2007,11,4,1,30,0).to_s
ENV["TZ"]="Asia/Tokyo"
p Time.new(1951,9,8,23,59,59,:dst).to_s, Time.new(1951,9,8,23,59,59,:std).to_s
p (Time.new(2000,1,1,0,0,0,:foo) rescue $!)
ENV["TZ"]="America/Managua"
[[1992,9,23,23,30],[1996,12,31,23,30]].each { |a| puts [Time.local(*a), Time.local(0,a[4],a[3],a[2],a[1],a[0],nil,nil,false,nil), Time.local(0,a[4],a[3],a[2],a[1],a[0],nil,nil,true,nil)].join(" | ") }
ENV["TZ"]="America/Los_Angeles"
a=[2007,11,4,1,30]; puts [Time.local(*a), Time.local(0,a[4],a[3],a[2],a[1],a[0],nil,nil,false,nil), Time.local(0,a[4],a[3],a[2],a[1],a[0],nil,nil,true,nil)].join(" | ")
ENV["TZ"]="Europe/London"
a=[1947,8,10,1,30]; puts [Time.local(*a), Time.local(0,a[4],a[3],a[2],a[1],a[0],nil,nil,false,nil), Time.local(0,a[4],a[3],a[2],a[1],a[0],nil,nil,true,nil)].join(" | ")
class TZ
  attr_reader :name
  def initialize(name, abbr, offset, abbr2 = nil, offset2 = nil) = (@name, @abbr, @offset, @abbr2, @offset2 = name, abbr, offset, abbr2, offset2)
  def dst?(t)
    return false unless @offset2
    return nil if Integer === t
    (4..9) === t.mon
  end
  def offset(t) = (dst?(t) ? @offset2 : @offset)
  def local_to_utc(t) = t - offset(t)
  def utc_to_local(t) = t + offset(t)
  def abbr(t) = dst?(t) ? @abbr2 : @abbr
  def inspect = "#<TZ: #@name #@abbr #@offset>"
end
tz = TZ.new("LA", "PST", -8*3600, "PDT", -7*3600)
t = Time.new(2018, 6, 22, 12, 0, 0, tz)
p t.dst?, t.to_a, t.utc_offset
t = Time.new(2024, 1, 1, 23, 59, 59.9r, tz)
p t.utc_offset, t.dst?
t = Time.new(2024, 7, 1, 23, 59, 59.9r, tz)
p t.utc_offset, t.dst?
ENV["TZ"]="Asia/Tokyo"
t = Time.mktime(2001, 10, 1, 2, 0, 0)
p t.strftime("%#P"), t.strftime("%^P"), t.strftime("%#p"), t.strftime("%4^p"), t.strftime("%10#p"), t.strftime("%5-p")
t = Time.new(2000,1,1,0,0,0,"+09:00")
p t.strftime("%:::z"), t.strftime("%10:::z"), t.strftime("%_10:::z"), t.strftime("%-10:::z"), t.strftime("%:y"), t.strftime("%::::z")
t = Time.new(2000,1,1,0,0,0,"+05:30"); p t.strftime("%:::z"), t.strftime("%10:::z")
t = Time.new(2000,1,1,0,0,0,"-05:30:15"); p t.strftime("%:::z"), t.strftime("%12:::z")
t = Time.utc(-1,1,4); p t.strftime("%Y"), t.strftime("%G"), t.strftime("%6G"), Time.utc(2005,1,1).strftime("%G")
p Time.now.asctime.encoding, Time.now.ctime.encoding

t = Time.utc(2000,1,1)
p t.strftime("foo\0bar\0%H\0%M\0%S"), t.strftime("\0"), t.strftime("a\0"), t.strftime("foo"*1000).size, t.strftime("%-z"), t.getlocal("+00:00").strftime("%-z")
%w[abc% %:10z %::::z %:y %4^p %-4^p %^4p %E %Ey %Oy %10E %%%].each { |f| p [f, (Time.utc(2000).strftime(f) rescue $!)] }
require 'delegate'
t0 = Time.utc(2000,1,1)
p t0 + SimpleDelegator.new(1), t0 + SimpleDelegator.new(1.0), t0 + SimpleDelegator.new(Rational(1,1)), t0 - SimpleDelegator.new(1)
p((t0 + nil rescue $!), (t0 + "1" rescue $!), (t0 + SimpleDelegator.new("1") rescue $!))
d1 = SimpleDelegator.new(t1 = Time.utc(2000)); d2 = SimpleDelegator.new(Time.utc(2001))
p d1 <=> d2, t1 <=> d2, d2 <=> t1
t = Time.utc(2000)
%w[-0230 +0900 -023040 +091035 -02:3040 +02:30 +02:30:40 +0230:40 +02: +02:3 +0 +023 +02:30: +2].each { |o| p [o, (t.getlocal(o).to_a[0,6] rescue $!.class)] }
t = Time.utc(2000); p((t.send(:initialize, 2013, 3, 14) rescue $!), t)
class MyT < Time; def initialize(*a) = super; end; p MyT.new(2000,1,2).class, Time.allocate.send(:initialize, 2000).year rescue p $!
