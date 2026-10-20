# puts / print to a reassigned $stdout: one #write per argument, write(str, "\n") for puts (rb_io_writev), print passes the object itself
$VERBOSE = nil
c = String.new
def c.write(s) = (self << s; STDOUT.print("[w1 #{s.inspect}]"); s.size)
o = $stdout; $stdout = c; puts "hey"; print "a", "b"; $stdout = o
p c
d = Object.new
def d.write(*a) = (STDOUT.print("[wv #{a.inspect}]"); 1)
o = $stdout; $stdout = d; puts "hey", "x"; $stdout = o
puts
def c.write(*a) = (STDOUT.print("[w #{a.inspect}]"); self << a.join; 1)
o = $stdout; $stdout = c
$, = nil
print "a", 1, nil
$\ = "!"; print "x"; $\ = nil
print
$stdout = o
puts; p c
a = []
e = a.each_with_object(a)
a << e
p e
