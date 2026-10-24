# A pattern's #deconstruct / #deconstruct_keys guard is `respond_to?(sym)`: a delegator that answers through
# #respond_to_missing? + #method_missing matches (dry-validation's Values; koruby looked at the method table only)
class Deleg
  def initialize(d) = @d = d
  def respond_to_missing?(m, priv = false) = @d.respond_to?(m, priv) || super
  def method_missing(m, ...) = @d.respond_to?(m) ? @d.public_send(m, ...) : super
end
case Deleg.new({email: "a@b"})
in {email:} then p email
end
case Deleg.new([1, 2])
in [a, b] then p [a, b]
end
r = begin
  case Deleg.new(3)
  in {x:} then :no
  end
rescue NoMatchingPatternError => e
  e.class
end
p r
class Asked
  def respond_to_missing?(m, priv) = (p [:rtm, m, priv]; false)
end
x = (Asked.new in {k:})
p x
