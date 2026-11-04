# Refinements stay lexical on every short call path (2026-11-04): a method defined under `using` sees the refinement
# however it is reached (a cached site, a C-sent #hash / #==, super, #initialize from .new, a block call, optional
# args, send), and a method defined outside sees none even when a refined scope calls it.
module R; refine(Integer) { def tag = :refined }; end
class Integer; def tag = :plain; end
class Plain
  def t(x) = x.tag
  def opt(x, y = 1) = [x.tag, y.tag]
  def blk(x) = yield(x.tag)
  def hash = 1.tag == :plain ? 7 : 8
  def ==(o) = 1.tag == :plain
  def initialize(x = 1) = @t = x.tag
  attr_reader :t0
  def it = @t
end
module UseR
  using R
  class Ref
    def t(x) = x.tag
    def opt(x, y = 1) = [x.tag, y.tag]
    def blk(x) = yield(x.tag)
    def hash = 1.tag == :refined ? 7 : 8
    def ==(o) = 1.tag == :refined
    def initialize(x = 1) = @t = x.tag
    def it = @t
  end
  class Sub < Plain; def t(x) = [super, x.tag]; end
  def self.from_refined(o) = [o.t(1), o.opt(1), o.blk(1) { |v| v }, o.it, 1.tag]
end
def from_plain(o) = [o.t(1), o.opt(1), o.blk(1) { |v| v }, o.it, 1.tag]
3.times do
  p from_plain(Plain.new), from_plain(UseR::Ref.new)
  p UseR.from_refined(Plain.new), UseR.from_refined(UseR::Ref.new)
  p [Plain.new].hash == [Plain.new].hash, [UseR::Ref.new] == [UseR::Ref.new], [Plain.new] == [Plain.new]
  p UseR::Sub.new.t(2), Plain.new.send(:t, 3), UseR::Ref.new.send(:t, 3), UseR::Ref.new.public_send(:opt, 4)
  p [1, 2].map { |i| UseR::Ref.new(i).it }, [1, 2].map { |i| Plain.new(i).it }
end
