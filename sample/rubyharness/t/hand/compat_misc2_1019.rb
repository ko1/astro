# system's exit 127 is a status (only a failed exec is nil), Rational arity and a Numeric's #to_r,
# a frozen ThreadGroup
require "tmpdir"
Dir.mktmpdir do |d|
  File.write("#{d}/x.cmd", "exit 127\n"); File.chmod(0755, "#{d}/x.cmd")
  p system("#{d}/x.cmd"), $?.exitstatus
  p (system("#{d}/x.cmd", exception: true) rescue $!.class)
end
p system("nonexistent_cmd_1019"), system("nonexistent_cmd_1019 2>/dev/null"), system("exit 127")
p (system("nonexistent_cmd_1019", exception: true) rescue $!.class)
p (Rational() rescue $!), (Rational(1, 2, 3) rescue $!)
cls = Class.new(Numeric) { def /(y) = 42; def to_r = 1r; def to_int = 1 }
p Rational(cls.new, 2)
g = ThreadGroup.new
t0 = Thread.new { 1 }
r = Thread.new {
  g.add(Thread.current); g.freeze
  [(Thread.new { 1 }.join rescue $!), (g.add(t0) rescue $!), (ThreadGroup.new.add(Thread.current) rescue $!)]
}.value
p r.map { |x| x.is_a?(Exception) ? [x.class, x.message] : x.class }
t0.join
