# File.utime with a Time keeps its nanoseconds (koruby went through Float: overcommit restores mtimes and compares)
require "tmpdir"
Dir.mktmpdir do |d|
  f = File.join(d, "a"); File.write(f, "x")
  t = File.mtime(f)
  sleep 0.01; File.write(f, "y")
  File.utime(t, t, f)
  t2 = File.mtime(f)
  p t == t2, t.nsec == t2.nsec
  t3 = Time.at(1_700_000_000, 123_456_789, :nsec)
  File.utime(t3, t3, f); p File.mtime(f).nsec, File.atime(f).nsec
  File.utime(1_700_000_000.5, 1_700_000_000.25, f); p File.mtime(f).nsec, File.mtime(f).to_r
end
