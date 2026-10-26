class RS
  def load(src) = instance_eval(src, "rules.rb")
end
rs = RS.new
pr = rs.load(<<~R)
  X_RE = /x/
  proc { X_RE }
R
p((pr.call rescue $!))
class RS
  def run(pr) = pr.call
end
p((rs.run(pr) rescue $!))
pr2 = rs.instance_eval { Y = 1 rescue nil; proc { 1 } }
module M2
  class RS
    def initialize; @rules = []; end
    def rule(&b) = @rules << b
    def load(src) = instance_eval(src, "rules.rb")
    def run = @rules.map { |r| r.call }
  end
end
rs = M2::RS.new
rs.load(<<~R)
  X_RE = /x/
  rule do
    X_RE
  end
  p [:sc, singleton_class.const_defined?(:X_RE, false)]
R
p rs.run
p M2::RS.const_defined?(:X_RE)
p Object.const_defined?(:X_RE)
