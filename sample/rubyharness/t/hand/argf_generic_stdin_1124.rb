# $stdin が IO でないとき（StringIO・自前のオブジェクト）、ARGF の each_line / readline / readlines / gets はその $stdin の同名メソッドへ渡す（CRuby の ARGF_GENERIC_INPUT_P と argf_forward）。closed? / eof? を持たなくてよい（11/24）
require "stringio"
class FakeIn
  attr_reader :calls
  def initialize(s) = (@io = StringIO.new(s); @calls = [])
  def gets(*a, **k) = (@calls << [:gets, a, k]; @io.gets(*a, **k))
  def readline(*a, **k) = (@calls << [:readline, a, k]; @io.readline(*a, **k))
  def each_line(*a, **k, &b) = (@calls << [:each_line, a, k]; @io.each_line(*a, **k, &b); self)
  def readlines(*a, **k) = (@calls << [:readlines, a, k]; @io.readlines(*a, **k))
end
saved = $stdin
begin
  $stdin = FakeIn.new("a\nb\n"); l = []; ARGF.class.new.each_line("\n", 1, chomp: true) { |x| l << x }; p l, $stdin.calls
  $stdin = FakeIn.new("a\nb\n"); p ARGF.class.new.readlines(chomp: true), $stdin.calls
  $stdin = FakeIn.new("a\nb\n"); g = ARGF.class.new; p g.readline, g.gets, g.gets, g.lineno, $stdin.calls.map(&:first)
  $stdin = StringIO.new("x\n"); g = ARGF.class.new; p g.readline, (g.readline rescue $!.class)
ensure
  $stdin = saved
end
