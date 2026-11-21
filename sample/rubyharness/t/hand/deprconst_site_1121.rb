Warning[:deprecated] = true
module M; Y = 1; Z = 2; deprecate_constant :Y, :Z; end
3.times { M::Y }
M::Y
def f = M::Y
f; f
module M; p Y; 2.times { p Z }; end
p M.const_get(:Y)
class C; include M; end
2.times { C::Y }
M::Y
module N; Y = 1; deprecate_constant :Y; end
N.send(:remove_const, :Y)
N.const_set(:Y, 2)
2.times { N::Y }
p N::Y
Warning[:deprecated] = false
M::Y
