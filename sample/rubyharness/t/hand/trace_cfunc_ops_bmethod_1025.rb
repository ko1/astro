# :c_call / :c_return for global functions (String/format/rand), for operators a node computes in place (== ! != +)
# and from them with the caller's frame; :call / :return around a define_method'd method; none for Proc#call
ev = []
tp = TracePoint.new(:c_call, :c_return) { |t| ev << [t.event, t.method_id, t.defined_class, (t.event == :c_return ? t.return_value : nil)] }
tp.enable { String(1); format("%d", 1); rand(1); Rational(1, 2) }
ev.each { p _1 }
a = 1
class K; define_method(:bmethod) { |x = 1| x }; end
k = K.new
[-> { k.bmethod }, -> { ! a != (+a == -a) }, -> { ! Object }, -> { 0 == 0 ? 1 : 2 }].each do |l|
  ev = []
  tp = TracePoint.new(:call, :c_call, :return, :c_return) { |t| ev << [t.event, t.method_id] }
  tp.enable { l.() }
  p ev
end
def m
  a = 1
  tp = TracePoint.new(:c_call) { |t| p [t.method_id, t.lineno, caller_locations.map(&:lineno).first(4)] if %i[! ==].include?(t.method_id) }
  tp.enable {
    ! a
    ! Object
    a == 2
  }
  tp.enable { x = ! a }
end
m
class Foo; def !; caller_locations.map(&:lineno).first(3); end; def -@; caller_locations.map(&:lineno).first(3); end; end
def m2(f) = [1].map { [!f, -f] }
p m2(Foo.new)
p 1 + 2, !nil, -3   # back to the fast paths once untraced
