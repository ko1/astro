# a block used only in a default argument (rspec-core's register_ordering) is not 'may be ignored'
$VERBOSE = true
class O
  def reg(name, s = Proc.new { |l| yield l }) = s
  def kw(a: block_given?) = a
  def plain(x) = x
end
p O.new.reg(:a) { |l| l * 2 }.call(3)
p O.new.kw { }
p O.new.plain(1) { }
