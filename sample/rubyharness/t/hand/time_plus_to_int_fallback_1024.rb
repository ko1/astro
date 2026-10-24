# Time#+ / #- with a Numeric that has no #to_r: CRuby's num_exact falls back to #to_int (ActiveSupport's
# Duration::Scalar delegates only to_i / to_f / to_s; Numeric#to_int is to_i).  A String still has no exact value.
class Sc < Numeric
  def initialize(v) = @v = v
  def to_i = @v
end
class OnlyToI; def to_i = 3; end
t = Time.at(0).utc
p t + Sc.new(-1), t - Sc.new(2), (t + Sc.new(1.5) rescue [$!.class, $!.message])
p((t + OnlyToI.new rescue [$!.class, $!.message]), (t + "1" rescue [$!.class, $!.message]), (t - nil rescue [$!.class, $!.message]))
