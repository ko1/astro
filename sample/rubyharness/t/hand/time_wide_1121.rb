# Time past libc's range: a year or a second count of any size (CRuby folds the calendar by 400-year cycles)
ENV["TZ"] = "America/New_York"
[2**31 - 1, 2**31, 10**12, -(2**31), -(10**12), 2**64, 1 << 100, -(1 << 100), 5.67e9].each do |y|
  t = Time.utc(y, 3, 4, 5, 6, 7)
  p [y, t.year, t.month, t.day, t.hour, t.min, t.sec, t.wday, t.yday, t.to_i]
  p t.to_s, t.inspect, t.to_a, t.strftime("%Y %C %y %G %j %A %s"), t.strftime("<%30Y>")
  p Time.at(t.to_i).utc == t, (t + 86400 * 365).year, (t - 1).sec, t - (t - 3.5), t <=> t + 1, t.eql?(Time.at(t.to_r).utc)
  p t.getlocal("+09:00").to_a[0, 6], t.round.to_i == t.to_i, Marshal.load(Marshal.dump(t)) == t
  l = Time.local(y, 7, 1, 12)
  p [l.year, l.hour, l.utc_offset, l.zone, l.dst?, l.to_i == Time.local(y, 7, 1, 12).to_i]
end
p Time.at(2**62).utc.year, Time.at(-(2**62)).utc.to_a, Time.at(10**22).strftime("%s %024s")
p Time.at(2**64 + Rational(1, 3)).utc.subsec, Time.at(10**30).year
p Time.new(2**33, 1, 1, 0, 0, 0, "+09:00").to_a, Time.new(-(2**40), 12, 31, 23, 59, 59, "-05:00").year
p (Time.utc(2**70, 2, 29) == Time.utc(2**70, 3, 1)), Time.utc(2**70 + 100, 2, 29).month
p Time.utc(2**64).instance_variables
# %C / %G / %g and the E / O modifiers around year ends (glibc did not pad %C of years 1..999)
f = "%Y-%m-%d %G %g %C %V %y %-C %_5C %EC %EY %Ey %Oy %OH %Ec"
(-1000..3000).step(37) { |y| [[1, 1], [1, 4], [12, 29], [12, 31]].each { |m, d| puts Time.utc(y, m, d, 13, 4, 5).strftime(f) } }
