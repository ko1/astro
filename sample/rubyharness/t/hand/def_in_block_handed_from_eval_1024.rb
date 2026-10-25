# A `def` in a block that an instance_eval / class_eval body handed to a method lands on that eval's definee, whether
# the method yields it at once or keeps it as a Proc called later (mdl's RuleSet: rules.rb instance_eval'd, each
# rule's check block defines its helper).  koruby lost the definee inside the method.
class Rule
  def initialize(&) = instance_eval(&)
  def check(&b) = (b ? @check = b : @check)
  def now = yield
end
class RS
  def rule(&) = (@r = Rule.new(&))
  attr_reader :r
  def load(src) = instance_eval(src, "rules.rb")
end
rs = RS.new
rs.load(<<~RUBY)
  rule do
    check do |x|
      def helper(v) = v * 2
      helper(x)
    end
    now { def now_def = :n }
  end
RUBY
p rs.r.check.call(21), rs.r.singleton_methods.sort, Rule.instance_methods(false).sort
p rs.r.now_def, (Object.new.helper(1) rescue $!.class)
k = Class.new
k.class_eval { [1].each { def from_each = :e } }
p k.new.from_each
o = Object.new
o.instance_eval { [1].each { def in_each = :ie } }
p o.singleton_methods.sort
