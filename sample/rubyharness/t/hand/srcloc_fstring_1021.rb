# The path in #source_location / caller_locations is frozen and the same object each time (CRuby's iseq path).
o = Object.new
o.instance_eval "def foo() end", "generated code"
o.instance_eval "def bar() end", "generated code"
a, b = o.method(:foo).source_location[0], o.method(:bar).source_location[0]
p a, a.frozen?, a.equal?(b)
def m = nil
p method(:m).source_location[0].equal?(method(:m).source_location[0]), proc {}.source_location[0].frozen?
l1 = caller_locations(0)[0].path; l2 = caller_locations(0)[0].path
p l1.frozen?, l1.equal?(l2), __FILE__.frozen?
class AR; attr_reader :x; end
p AR.instance_method(:x).source_location[0].frozen?
