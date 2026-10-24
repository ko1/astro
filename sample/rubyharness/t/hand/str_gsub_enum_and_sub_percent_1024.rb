# gsub / gsub! without a block is enum_for(:gsub, pat): running it with a block substitutes, so `.with_index { }`
# answers the replaced String; and a String subclass's own #% is called by `s % args` (ActiveSupport's SafeBuffer
# escapes there).  koruby built the enumerator from the matches and ran String#% directly.
p "aaa".gsub!(/a/).with_index { |m, i| i }, "abc".gsub(/./).with_index { |m, i| "#{m}#{i}" }
e = "aaa".gsub(/a/); p e.inspect, e.size, e.to_a, e.next
s = "xyz"; e3 = s.gsub!(/q/); p e3.class, e3.to_a, e3.each { |m| m }, s
p "a-b".gsub("-").with_index { |m, i| "+" }, "hello".gsub(/l/).map { |m| m.upcase }
class SB < String; def %(a) = "SB(#{super})"; end
class SC < String; end
p SB.new("x %s") % 1, SC.new("y %d") % 2, (SC.new("y %d") % 2).class, "z %s" % 3
t = +"w %s"; def t.%(a) = "SING"; p t % 1
