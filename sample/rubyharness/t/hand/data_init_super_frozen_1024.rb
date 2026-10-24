# Data#initialize freezes the instance, so a Data.define block whose #initialize calls super is frozen too (ruby-git)
D = Data.define(:a, :b) do
  def initialize(a:, b: 2)
    super
  end
end
x = D.new(a: 1)
p x, x.frozen?
E = Data.define(:a)
p E.new(a: 1).frozen?
F = Data.define(:a) do
  def initialize(a:) = super(a: a * 2)
end
p F.new(a: 1).frozen?, F.new(a: 1).a
G = Data.define(:a) do
  def initialize(a:)
    super
    @extra = 1
  end
end
begin; G.new(a: 1); rescue => e; p e.class; end
p D.new(a: 1).with(b: 5).frozen?
