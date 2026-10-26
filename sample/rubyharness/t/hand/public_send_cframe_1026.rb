class V
  def m(a, b) = 1
  def run
    public_send(:m, 1, 2, **{foo: 1})
  rescue ArgumentError => e
    puts e.message
    e.backtrace_locations[0, 3].each { |l| p [l.path, l.lineno, l.label] }
  end
end
V.new.run
class W
  def m(a, b) = 1
  def run
    m(1, 2, **{foo: 1})
  rescue ArgumentError => e
    puts e.message
    e.backtrace_locations[0, 3].each { |l| p [l.path, l.lineno, l.label] }
  end
end
W.new.run
class V; def m = caller_locations(0, 3).map(&:label); end
v = V.new
p v.public_send(:m)
p v.public_send("m")
p [1].map { v.public_send(:m) }
