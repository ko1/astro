# String#succ on non-ASCII UTF-8 as CRuby's str_succ (Unicode alpha / digit runs wrap and carry, "み".succ is "む");
# upto takes the successor before yielding (and yields a copy); byteindex/byterindex with an unusable
# Regexp clear $~; an ivar assigned in a method on a chilled literal sticks.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
t(:byteindex_gv) { "x" =~ /x/; "foobarbaz".byteindex("bar"); $~ }
t(:byterindex_gv) { "x" =~ /x/; "foobarbaz".byterindex("bar"); $~ }
t(:index_gv) { "x" =~ /x/; "foobarbaz".index("bar"); $~ }
t(:rindex_gv) { "x" =~ /x/; "foobarbaz".rindex("bar"); $~ }
t(:bi_nil) { "x" =~ /x/; "foobarbaz".byteindex("zzz"); $~ }
t(:chilled_ivar) { String.class_eval { def setivar!; @ivar = 42; @ivar; end }; s = eval('"chilled"'); r = s.setivar!; String.undef_method(:setivar!); r }
t(:upto_replace) { f = "ぁ"; l = "ん"; cnt = 0; r = f.upto(l) { |s| cnt += 1; s.replace(l) }; [r, cnt] }
%W[ぁ み ゟ ߿ ࠀ ￿ \u{10ffff} \u{1f600} ퟿ ÿ ★ ☆☆ * ** 　 Ā é üÿ aÿ zzÿ Àÿ].each do |s|
  r = s.succ
  puts "#{s.dump} -> #{r.dump} #{r.valid_encoding?}"
end
s = "ぁ"; a = []; 100.times { a << s; s = s.succ }; puts a.join.dump
p ["\xff".force_encoding("UTF-8").succ.dump, "a\xffb".force_encoding("UTF-8").succ.dump, "\xe3\x81".force_encoding("UTF-8").succ.dump]
chars = %w[a z A Z 0 9 m 5 - _ . * \  é ÿ ā ż ζ Ω я ぁ ん ゖ ア ヺ 漢 ９ ０ ٩ ⅳ 😀 ߿ ࠀ] + ["ゖ", "ｚ"]
r = Random.new(12345)
out = []
600.times do
  s = Array.new(r.rand(1..5)) { chars[r.rand(chars.size)] }.join
  out << "#{s.dump}=#{s.succ.dump}"
end
%w[az zz a9 Zz 1.9 a-9 Collision_9 -9 *** 1.2.9 Az-zz zz99 a\ zz abc123def999 9 Zz9 a_z_9 .z. 1_9_9].each { |s| out << "#{s.dump}=#{s.succ.dump}" }
out << "\xff\xffa".force_encoding("UTF-8").succ.dump << "a\xe3\x81".force_encoding("UTF-8").succ.dump
puts out
