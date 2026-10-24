# Range#overlap? with non-Integer endpoints compares them by #<=>: two Time ranges (ActiveSupport's range_ext test;
# koruby's C compare knew only its own types and called Times incomparable)
a = Time.utc(2005, 12, 10, 15, 30)..Time.utc(2005, 12, 10, 17, 30)
b = Time.utc(2005, 12, 10, 17, 00)..Time.utc(2005, 12, 10, 18, 00)
c = Time.utc(2005, 12, 10, 17, 30)..Time.utc(2005, 12, 10, 19, 00)
p a.overlap?(b), b.overlap?(a), a.overlap?(c), (a.begin...a.end).overlap?(c), a.overlap?(Time.utc(2006)..)
V = Struct.new(:v) { include Comparable; def <=>(o) = v <=> o.v }
p (V.new(1)..V.new(5)).overlap?(V.new(5)..V.new(9)), (V.new(1)...V.new(5)).overlap?(V.new(5)..V.new(9))
p (1.0..2.0).overlap?(2..3), ("a".."c").overlap?("b".."d"), (1..).overlap?("a"..), (3..1).overlap?(1..3)
