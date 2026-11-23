# 凍ったオブジェクト・クラスへの def の FrozenError / TypeError の位置は def の行（koruby は endless の def・ブロックの中・空の本体・eval の中で行が 0 だった）
r = (1..3)
begin
  def r.===(x) = true
rescue => e
  p e.class, e.message, e.backtrace.first
end
s = "x".freeze
begin; def s.foo; end; rescue => e; p [e.class, e.backtrace.first]; end
begin; s.singleton_class.define_method(:bar) {}; rescue => e; p [e.class, e.backtrace.first]; end
begin; s.instance_eval { def baz; end }; rescue => e; p [e.class, e.backtrace.first]; end
s = "y".freeze
begin
  def s.multi
    1
    2
  end
rescue => e; p [e.class, e.backtrace.first]; end
begin; [1].each { def s.blk(a) =
  a }; rescue => e; p [e.class, e.backtrace.first]; end
r = (1..2)
begin; r.instance_eval("def x = 1"); rescue => e; p [e.class, e.backtrace.first]; end
class KzFC; freeze; end
begin
  class KzFC
    def m
    end
  end
rescue => e; p e.class, e.backtrace.first; end
