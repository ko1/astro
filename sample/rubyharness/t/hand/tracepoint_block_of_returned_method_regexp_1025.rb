# a TracePoint block made in a method that returned, using a Regexp ($~ scope), run from a C return event (tracer's
# ivar tracer crashed walking the stale frame of that method once other calls had reused its stack)
class T
  def initialize = (@tp = setup)
  def setup = TracePoint.new(:a_return) { |tp| next if tp.path.to_s.match?(/zzz/); $hits << tp.method_id if tp.method_id == :bar= }
  def start = (@tp.enable; self)
  def stop = @tp.disable
end
def churn(n, a = 1, b = 2, c = 3, d = 4) = n == 0 ? [a, b, c, d].sum : churn(n - 1, a + 1, b * 2, c, d)
class Foo; attr_accessor :bar; end
$hits = []
t = T.new
churn(20)
t.start
Foo.new.bar = 1
t.stop
p $hits
