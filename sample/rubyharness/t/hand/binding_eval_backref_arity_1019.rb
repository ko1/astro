# $~ written through another frame's binding (and a proc made in that eval) is that frame's; arity messages carry the counts
def s1(&b); "abc" =~ /(b)/; b.call($~); end
def t1; s1 { |m| $~ = m }; p [:t1, $1]; end
t1
def s3(&b); "abc" =~ /(b)/; pr = b.binding.eval("proc{|_|$~=_}"); pr.call($~); end
def t3; s3 { }; p [:t3, $1]; end
t3
def s4(&b); "abc" =~ /(c)/; b.binding.local_variable_set(:x, $~); b.binding.eval("$~ = x"); p [:s4, $1]; end
def t4; x = nil; "zz" =~ /(z)/; s4 { }; p [:t4, $1, x.class]; end
t4
def s6(&b); "abc" =~ /(a)/; b.binding.eval("$~"); end
def t6; "xyz" =~ /(y)/; p [:t6, s6 { }[1], $1]; end
t6
def t7; "q" =~ /(q)/; p [:t7, binding.eval("$1"), eval("$~[1]")]; end
t7

[-> { [].insert }, -> { (1..2).grep }, -> { "a".byteslice }, -> { "a".byteslice(1, 2, 3) }, -> { "a".ljust }, -> { "a".center(1, "a", 3) },
 -> { exec }, -> { spawn }, -> { system }, -> { Process.kill }, -> { Process.kill(:TERM) }, -> { IO.popen },
 -> { Module.send(:define_method, 1, 2, 3) }, -> { Module.new.freeze.send(:define_method, :a, 1, 2) },
 -> { Hash.new(1) {} }, -> { "".sub!(//) }, -> { "".sub! {} }].each do |f|
  begin; f.call; rescue ArgumentError, FrozenError => e; p [e.class, e.message]; end
end
