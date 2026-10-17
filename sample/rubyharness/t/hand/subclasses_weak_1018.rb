# weak Class#subclasses under GC (2026-10-18)
class Base; def m = :base; private def pm = :pm; end
keep = []
200.times { |i| k = Class.new(Base); keep << k if i % 10 == 0; Class.new(k) if i % 20 == 0 }
GC.start; GC.start
p Base.subclasses.size >= keep.size, keep.all? { |k| Base.subclasses.include?(k) }
class Sub < Base; public :pm; end
class Base; private def pm = :pm2; end
p Sub.new.pm
st = Struct.new(:a); 50.times { Struct.new(:b) }; GC.start
p Struct.subclasses.include?(st), st.new(1).a
d = Data.define(:x); 20.times { Data.define(:y) }; GC.start
p Data.subclasses.include?(d)
c1 = Class.new(Base); c2 = c1.dup; GC.start; p Base.subclasses.include?(c1), Base.subclasses.include?(c2)
x = nil; 1000.times { x = Class.new(Base) }; GC.start; p Base.subclasses.include?(x), Base.subclasses.size <= 1000
p Integer.subclasses, Numeric.subclasses.sort_by(&:to_s), StandardError.subclasses.include?(ArgumentError)
