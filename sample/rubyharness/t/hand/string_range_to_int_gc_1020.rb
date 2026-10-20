# String#[] / slice! / []= with Range bounds whose #to_int runs a GC, and split with $; set (the warning runs Ruby)
o = Object.new; def o.to_int = (GC.start; 2)
s = +"hello world" * 3
p s[o..], s[..o], s[...o], s.slice(o..), (t = s.dup; t.slice!(o..)), t, (u = s.dup; u[..o] = "X"; u)
$VERBOSE = nil; $; = " "; p "a b c".split; $; = nil
