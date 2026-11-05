# `o.send(:m, ...)` through the site's (class, name) cache (2026-11-05): a redefinition of m, of #send itself, a private m,
# an undef, another receiver class and another name at the same site all have to be seen by the next call.
class S
  def m(x) = [:m, x]
  def n(x) = [:n, x]
  private def pm(x) = [:pm, x]
end
class S2 < S
  def m(x) = [:s2, x]
end
def call(o, name, x) = o.send(name, x)
def call_m(o, x) = o.send(:m, x)
def call_pub(o, x) = o.public_send(:m, x)
s = S.new
p 3.times.map { |i| call_m(s, i) }
p call_m(S2.new, 1), call_m(s, 2)
p call(s, :n, 1), call(s, :m, 2), call(s, :pm, 3)
class S; def m(x) = [:redef, x]; end
p call_m(s, 3), call_pub(s, 4)
class S; private :m; end
p call_m(s, 5), (call_pub(s, 6) rescue $!.class)
class S; public :m; def send(*a) = [:own_send, *a]; end
p call_m(s, 7)
class S; remove_method :send; end
p call_m(s, 8)
class S; undef_method :m; end
p [(call_m(s, 9) rescue $!.class), call_m(S2.new, 10)]
p 1.send(:+, 2), "ab".send(:upcase), [3, 1].send(:sort)
def deep_send(n) = n == 0 ? :bottom : send(:deep_send, n - 1)
p deep_send(300)
begin
  s.send(:n)
rescue ArgumentError => e
  p e.message, e.backtrace_locations.first(2).map(&:label)
end
