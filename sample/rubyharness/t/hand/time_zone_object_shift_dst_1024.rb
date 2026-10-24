# Time#+ / #- on a Time with a timezone object take the zone's offset at the NEW instant (CRuby asks #utc_to_local
# again): 01:00 EDT + 1h is 01:00 EST on a DST end.  koruby kept the old offset (ActiveSupport's Time#change / advance).
# a minimal timezone object (the Time "zone" protocol): EDT until 2005-10-30 06:00 UTC, then EST
class Zn
  CUT = Time.utc(2005, 10, 30, 6)
  def name = "Zn"
  def utc_to_local(t) = t + (t.to_i < CUT.to_i ? -14400 : -18000)
  def local_to_utc(t)
    u = Time.utc(t.year, t.month, t.day, t.hour, t.min, t.sec)
    e = u + 14400
    e.to_i < CUT.to_i ? e : u + 18000
  end
  def abbr(t) = t.utc_offset == -14400 ? "EDT" : "EST"
  def dst?(t) = t.utc_offset == -14400
end
z = Zn.new
a = Time.new(2005, 10, 30, 1, 0, 0, z)
p a, a.utc_offset
b = a + 3600
p b, b.utc_offset, b.zone.class
c = Time.new(2005, 10, 30, 2, 0, 0, z) - 3600
p c, c.utc_offset
p (a - 7200).utc_offset, a.getlocal.class
