# NoMethodError#private_call? through a user method_missing's super, and the
# backtrace line of a super into a C method that raises.
obj = Object.new
def obj.method_missing(*) = super
[-> { obj.foo(1, 2) }, -> { obj.instance_eval { foo(1, 2) } }, -> { obj.instance_eval { self.foo } },
 -> { Object.new.instance_eval { self.bar } }].each do |f|
  f.call
rescue NoMethodError => e
  p [e.name, e.private_call?, e.args]
end
bt = ->(e) { e.backtrace.first(2).map { _1.sub(/\A.*?:(\d+):/, 'L\1:') } }
class MMX
  def method_missing(n, *a)
    super
  end
end
begin; MMX.new.zz; rescue => e; p bt[e]; end
begin; MMX.new.instance_eval { zz }; rescue NameError => e; p e.class, bt[e]; end
class HX < Hash
  def fetch(k) = super
end
begin; HX.new.fetch(:a); rescue => e; p bt[e]; end
class SX < String
  def each_line(*a, &b) = super
end
begin; SX.new("a\nb").each_line(1) {}; rescue => e; p bt[e]; end
