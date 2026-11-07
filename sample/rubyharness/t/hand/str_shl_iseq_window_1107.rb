# node_shl's String path has no header cells below its window: a Ruby `<<` reached there must be restaged,
# or its frame header lands on the caller's live locals (c and r below)
class String
  def <<(x) = concat(x.upcase)
end
def t
  a = 1; b = 2; c = 3; d = 4
  r = +"r"
  r << "w"
  [a, b, c, d, r]
end
p t
p t

# the same through a refinement (String#<< itself untouched elsewhere)
module LoudShl
  refine String do
    def <<(x) = super(x.upcase)
    def concat(x) = super(x.upcase)
  end
end
using LoudShl
def c1 = (r = +"r"; r << "w"; r)
def c2 = (r = +"r"; r.<<("w"); r)
def c3 = (r = +"r"; r.concat("w"); r)
def c4 = (r = +"r"; r.send(:<<, "w"); r)
p c1, c2, c3, c4
