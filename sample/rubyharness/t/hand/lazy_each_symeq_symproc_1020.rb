# obj.lazy.each(*args) hands the arguments to obj's #each; Lazy#flat_map's kept #each block answers the value;
# a reopened Symbol#== decides `:a == :a` too; `&:sym` keeps the refinements where it was written
class Step1020
  include Enumerable
  attr_reader :args
  def initialize(enum) = (@enum = enum)
  def each(*args) = (@args = args; @enum.each { |v| yield v })
end
a = Step1020.new(1..3)
p a.lazy.each(4).first, a.args
p a.lazy.each(5).map { _1 * 2 }.first(2), a.args
r = []
p a.lazy.each(6) { r << _1 }, r, a.args

enum = Object.new
class << enum
  include Enumerable
  attr_reader :block
  def force = true
  def each(&b) = (@block = b)
end
yielded = []
[enum].lazy.flat_map { |x| yielded << x; x }.each { |x| }
p enum.block.call(42), yielded.size

class T1020
  class C; end
  def call_it(&b) = b.call(C.new)
  using Module.new { refine(C) { def hoge = :hoge } }
  def t = call_it(&:hoge)
  def t2 = [C.new].map(&:hoge)
end
p T1020.new.t, T1020.new.t2

class Symbol
  alias __eq_1020 ==
  remove_method :==
  def ==(o) = "foo"
end
p(:a == :a, (x = :a; x == :b), [:a].include?(:a))
class Symbol; remove_method :==; alias == __eq_1020; end
p :a == :a
