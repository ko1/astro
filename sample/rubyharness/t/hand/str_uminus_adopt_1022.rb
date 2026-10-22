# String#-@ adopts a bare frozen receiver as the pool entry when no string literal anywhere has its bytes
# (CRuby makes every literal's content an fstring at compile time), and returns the literal's entry otherwise.
d = "this string is unique and frozen #{rand}".freeze
p d.equal?(-d), d.equal?(-d.dup)
s1 = ("foobar" * 3).freeze; s2 = ("foobar" * 3).freeze
p s1.equal?(s2), s1.equal?(-s1), s1.equal?(-s2)
x = "lit".dup.freeze
p (-x).equal?(x), (-x).equal?("lit".freeze)
y = ("ab" + "c").freeze
p (-y).equal?(y)
z = -"abc"
p z.equal?(-y)
class S < String; end
w = S.new("qq#{1}").freeze
p (-w).equal?(w), (-w).class
