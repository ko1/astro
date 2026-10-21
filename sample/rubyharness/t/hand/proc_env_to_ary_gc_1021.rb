# A closed env (proc / define_method body) is passed by its heap address: a #to_ary that collects while the
# argument is converted (auto-splat, |(a, b)|) must not leave the frame on the old env (x read as the Object).
def mk
  x = "captured" * 3
  proc { |a, b| [a, b, x] }
end
pr = mk
o = Object.new
def o.to_ary = (GC.start; [1, 2])
p pr.call(o)
p pr.call(o)
class K
  def self.mk
    x = "cap" * 4
    define_method(:m) { |(a, b)| [a, b, x] }
  end
  mk
end
p K.new.m(o), K.new.m(o)
def mk2
  y = "yy" * 5
  proc { |(a, b)| [a, b, y] }
end
pr = mk2
p pr.call(o), pr.(o), pr.lambda?
l = lambda { |(a, b)| [a, b] }; p l.call(o)
