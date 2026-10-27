# activesupport / syntax_tree (2026-10-27, 7): GC.stat(:total_allocated_objects) counts allocations
# (Notifications::Event#allocations), and Ripper's position at the empty params of `def m` without parentheses
# and at every on_rescue of a chain (CRuby reduces them on the token after)
a = GC.stat(:total_allocated_objects)
100.times { Object.new }
b = GC.stat[:total_allocated_objects]
p [a.is_a?(Integer), b - a >= 100, GC.stat({})[:total_allocated_objects] >= b]

require "ripper"
class KzPos < Ripper
  def on_params(*a) = ($kz << [:params, lineno, column]; super)
  def on_rescue(*a) = ($kz << [:rescue, lineno, column]; super)
end
class KzPosScan < KzPos
  def on_comment(*a) = ($kz << [:comment, lineno, column]; super)
  def on_kw(*a) = ($kz << [:kw, a[0], lineno, column]; super)
end
["def method # comment\nend\n", "def m; end", "def m\n  1\nend\n", "def self.m # c\nend\n", "def m = 1\n", "def m\t;end",
 "begin\nrescue First\nrescue Second, Third\nrescue *Fourth\nend\n",
 "begin\nrescue A\nrescue B\nelse\n 1\nensure\n 2\nend\n",
 "def m\n x\nrescue A\n y\nrescue B\nend\n",
 "begin\n begin\n rescue X\n rescue Y\n end\nrescue A\nrescue B\nend\n"].each do |s|
  [KzPos, KzPosScan].each do |k|
    $kz = []
    k.new(s).parse
    p $kz
  end
end
