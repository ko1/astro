# a def in a block written in `class << obj` (inside a method) reads that singleton's constants (test_class Bug #10943)
class SBDC
  def t
    objs = []
    2.times {
      objs << obj = Object.new
      class << obj
        1.times {
          class X; CONST = 1; def foo; CONST; end; end
          def x; X; end
          def k; X::CONST; end
        }
        def y; X; end
      end
    }
    p objs[0].x == objs[0].y, objs[0].x != objs[1].x, objs[0].k, objs[0].x.new.foo
    p objs[0].x.name.start_with?("#<Class:")
  end
end
SBDC.new.t
# the same at the top level and in a `class << self` of a named class
o = Object.new
class << o
  1.times { Z = 5; def z; Z; end }
end
p o.z
class SBDC
  class << self
    W = 7
    [1].each { def w; W; end }
  end
end
p SBDC.w
