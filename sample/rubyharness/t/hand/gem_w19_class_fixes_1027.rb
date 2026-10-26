# w19 gem suites (2026-10-27): csl / citeproc (defs in Struct.new / Class.new blocks from a `class << self` method,
# Struct#map / #select), solargraph (Ripper.new lineno), caxlsx (the dummy UTF-16)
def quiet = yield
class Node
  class << self
    def attr_struct(*attrs)
      Struct.new(*attrs) {
        class << self; attr_reader :keys; end
        quiet do
          def initialize(h = {}) = super(h[:a])
        end
        def merge(o) = :merge
        alias merge! merge
      }
    end
    def mk = Class.new { quiet { def ini = 1 } }
    def a1 = quiet { def in_sing = 1 }
  end
end
s = Node.attr_struct(:a)
p s.instance_methods(false).sort, s.new(a: 7).a
p Node.mk.instance_methods(false)
Node.a1
p Node.singleton_class.instance_methods(false).sort

S = Struct.new(:a, :b) do
  def each(&b) = block_given? ? ([:x].each(&b); self) : to_enum
end
st = S.new(1, 2)
p st.map { _1 }, st.collect { |x| x }, st.select { true }, st.filter(&:odd?), st.to_a, st.select.size
p Struct.instance_methods(false).sort

require "ripper"
class CommentLines < Ripper::SexpBuilderPP
  def on_comment(*a) = (super; (@lines ||= []) << lineno)
  attr_reader :lines
end
src = "##\n# one\nclass Foo; end\n"
[0, 1, 10].each { |l| c = CommentLines.new(src, "(x)", l); c.parse; p c.lines }

u = "abc".encode("utf-16")
p u[1..-1], u.length, u[0], u.reverse.bytes, u.chars.size, u.valid_encoding?, (u.upcase rescue $!.class)
u7 = "a+-".force_encoding("UTF-7")
p u7.length, u7[1]
