r = []
tp = TracePoint.new(:c_call) { |t| r << t.method_id }
tp.enable { -'a' }
p r
a = -"lit"; b = -"lit"; c = "lit".freeze
p a.equal?(b), a.equal?(c), a.frozen?
p (-"x").equal?("x".freeze)
s = "dyn"; p (-s).frozen?, (-s).equal?(-"dyn")
class String; def -@ = "redef"; end
p(-"q")
